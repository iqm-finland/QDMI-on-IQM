/*
 * Copyright (c) 2025 - 2026 IQM Finland Oy
 * All rights reserved.
 *
 * Licensed under the Apache License v2.0 with LLVM Exceptions (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
 * License for the specific language governing permissions and limitations under
 * the License.
 *
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/** @file
 * @brief HTTP client used by the IQM QDMI device to talk to remote services.
 */

#include "http_client.hpp"

#include "iqm_qdmi/constants.h"

#include "../study_trace.hpp"
#include "logging.hpp"

#include "cpr/bearer.h"
#include "cpr/body_view.h"
#include "cpr/connection_pool.h"
#include "cpr/cprtypes.h"
#include "cpr/error.h"
#include "cpr/response.h"
#include "cpr/session.h"
#include "cpr/ssl_options.h"
#include "cpr/timeout.h"
#include "cpr/user_agent.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#ifdef __linux__
#include <array>
#include <fstream>
#endif

namespace iqm::http {
namespace internal {

std::string Resolve_ca_bundle() {
  for (const auto *variable : {"CURL_CA_BUNDLE", "SSL_CERT_FILE"}) {
    if (const auto *value = std::getenv(variable);
        value != nullptr && *value != '\0') {
      return value;
    }
  }

#ifdef __linux__
  constexpr std::array bundles{
      "/etc/ssl/certs/ca-certificates.crt",
      "/etc/pki/tls/certs/ca-bundle.crt",
      "/etc/ssl/ca-bundle.pem",
      "/etc/ssl/cert.pem",
  };
  for (const auto *bundle : bundles) {
    if (const std::ifstream file{bundle}; file.good()) {
      return bundle;
    }
  }
#endif
  return {};
}

namespace {

// CPR queries curl_version_info during construction. The bundled libcurl
// writes to a shared buffer there, even after global initialization.
cpr::Session Make_session() {
  static std::mutex mutex;
  const std::scoped_lock lock(mutex);
  return cpr::Session{};
}

void Apply_common_options(cpr::Session &session, const cpr::Url &url,
                          const std::optional<cpr::Bearer> &bearer_token,
                          const cpr::ConnectionPool &connection_pool,
                          const cpr::Header &headers,
                          const std::chrono::milliseconds timeout) {
  session.SetConnectionPool(connection_pool);
  session.SetUrl(url);
  session.SetHeader(headers);
  session.SetUserAgent(cpr::UserAgent{"QDMI-on-IQM"});
  using CprTimeoutRep = decltype(cpr::Timeout{timeout}.Milliseconds());
  session.SetTimeout(
      cpr::Timeout{Clamp_timeout_for_transport<CprTimeoutRep>(timeout)});
  if (const auto bundle = Resolve_ca_bundle(); !bundle.empty()) {
    session.SetSslOptions(cpr::Ssl(cpr::ssl::CaInfo{bundle}));
  }
  if (bearer_token.has_value()) {
    session.SetBearer(*bearer_token);
  }
}

cpr::Response Default_get(const cpr::Url &url,
                          const std::optional<cpr::Bearer> &bearer_token,
                          const cpr::ConnectionPool &connection_pool,
                          const cpr::Header &headers,
                          const std::chrono::milliseconds timeout) {
  auto session = Make_session();
  Apply_common_options(session, url, bearer_token, connection_pool, headers,
                       timeout);
  iqm_study_trace::Span trace{"cpr::Session::Get"};
  auto response = session.Get();
  trace.finish(response.status_code, url.str());
  return response;
}

cpr::Response Default_post(const cpr::Url &url,
                           const std::optional<cpr::Bearer> &bearer_token,
                           const cpr::ConnectionPool &connection_pool,
                           const cpr::Header &headers,
                           const std::string_view body,
                           const std::chrono::milliseconds timeout) {
  auto session = Make_session();
  Apply_common_options(session, url, bearer_token, connection_pool, headers,
                       timeout);
  // The caller owns the body until this synchronous request returns.
  session.SetBodyView(cpr::BodyView{body});
  iqm_study_trace::Span trace{"cpr::Session::Post"};
  auto response = session.Post();
  trace.finish(response.status_code, url.str());
  return response;
}

void Default_sleep(const int seconds) {
  std::this_thread::sleep_for(std::chrono::seconds(seconds));
}

std::chrono::steady_clock::time_point Default_now() {
  return std::chrono::steady_clock::now();
}

/// Number of times to retry after receiving HTTP 429. Each retry waits for the
/// server-provided Retry-After duration.
constexpr uint8_t RATE_LIMIT_RETRY_COUNT = 10;
/// Conservative fallback for malformed test servers or proxies that strip
/// Retry-After from HTTP 429 responses. IQM's documented block duration is 30s.
constexpr int DEFAULT_RATE_LIMIT_RETRY_AFTER_SECONDS = 30;
/// Length of the IQM Server API's rolling quota window. A quota observed now is
/// fully replenished this long after the observation.
constexpr int RATE_LIMIT_WINDOW_SECONDS = 10;
/// Share of the quota below which a request waits for the window to replenish.
constexpr std::int64_t DEFAULT_RATE_LIMIT_THRESHOLD_PERCENT = 10;
/// Names the threshold percentage. Zero turns the waiting off.
constexpr auto RATE_LIMIT_THRESHOLD_VARIABLE =
    "IQM_RATE_LIMIT_THRESHOLD_PERCENT";

int Retry_after_seconds(const cpr::Response &http_response) {
  const auto retry_after = http_response.header.find("Retry-After");
  if (retry_after == http_response.header.end()) {
    return DEFAULT_RATE_LIMIT_RETRY_AFTER_SECONDS;
  }

  errno = 0;
  char *end = nullptr;
  if (const auto seconds = std::strtol(retry_after->second.c_str(), &end, 10);
      end != retry_after->second.c_str() && *end == '\0' && errno != ERANGE &&
      seconds >= 0) {
    return static_cast<int>(seconds);
  }
  return DEFAULT_RATE_LIMIT_RETRY_AFTER_SECONDS;
}

/// Parse a decimal string that must denote a whole number. Callers apply their
/// own bounds; this rejects only what is no whole number at all, or one the
/// platform cannot represent.
std::optional<std::int64_t> Parse_number(const std::string &value) {
  const char *text = value.c_str();
  errno = 0;
  char *end = nullptr;
  const auto parsed = std::strtoll(text, &end, 10);
  if (end == text || *end != '\0' || errno == ERANGE) {
    return std::nullopt;
  }
  return parsed;
}

/// The percentage of the quota below which requests wait, or zero when the
/// waiting is turned off.
std::int64_t Threshold_percent() {
  const char *configured = std::getenv(RATE_LIMIT_THRESHOLD_VARIABLE);
  // Job schedulers and container runtimes routinely export a variable with an
  // empty value, which must not count as a threshold the caller asked for.
  if (configured == nullptr || *configured == '\0') {
    return DEFAULT_RATE_LIMIT_THRESHOLD_PERCENT;
  }
  const auto percent = Parse_number(configured);
  if (!percent.has_value() || *percent < 0 || *percent > 100) {
    LOG_DEBUG(std::string{RATE_LIMIT_THRESHOLD_VARIABLE} +
              " must be a whole percentage between 0 and 100; using " +
              std::to_string(DEFAULT_RATE_LIMIT_THRESHOLD_PERCENT));
    return DEFAULT_RATE_LIMIT_THRESHOLD_PERCENT;
  }
  return *percent;
}

/// Record the quota a successful response reports. A response that reports no
/// usable quota teaches nothing and leaves the previous reading in place.
void Record_rate_limit(Rate_limit_budget &budget,
                       const cpr::Response &http_response,
                       const std::chrono::steady_clock::time_point start) {
  if (http_response.status_code < 200 || http_response.status_code >= 300) {
    return;
  }
  const auto limit_header = http_response.header.find("RateLimit-Limit");
  const auto remaining_header =
      http_response.header.find("RateLimit-Remaining");
  if (limit_header == http_response.header.end() ||
      remaining_header == http_response.header.end()) {
    return;
  }
  const auto limit = Parse_number(limit_header->second);
  const auto remaining = Parse_number(remaining_header->second);
  if (!limit.has_value() || !remaining.has_value() || *limit <= 0) {
    return;
  }
  const std::scoped_lock lock(budget.mutex);
  // Overlapping responses can arrive out of order. A delayed response must
  // not lift a hold that another request just reported.
  if (budget.observed_at > start && budget.limit == *limit &&
      budget.remaining < *remaining) {
    return;
  }
  // A negative count means the quota is overdrawn, which is exhausted.
  budget.remaining = std::max<std::int64_t>(0, *remaining);
  budget.limit = *limit;
  budget.observed_at = Get_hooks().now();
}

/// How long to hold back before spending more of a quota running low: the
/// seconds left of the window @p budget was read in, or zero or less when that
/// quota is unknown, healthy, or already replenished.
int Rate_limit_wait_seconds(const Rate_limit_budget &budget) {
  const std::scoped_lock lock(budget.mutex);
  // Dividing first keeps the product inside the range for any limit a server
  // reports; the threshold is a heuristic, so the truncation is immaterial.
  const auto threshold = budget.limit / 100 * Threshold_percent();
  if (budget.remaining >= threshold) {
    return 0;
  }
  const auto replenished_at =
      budget.observed_at + std::chrono::seconds{RATE_LIMIT_WINDOW_SECONDS};
  return static_cast<int>(std::chrono::ceil<std::chrono::seconds>(
                              replenished_at - Get_hooks().now())
                              .count());
}

void Log_error(const ERROR_LOG_POLICY policy, const std::string &message) {
  if (policy == ERROR_LOG_POLICY::LOG_AS_DEBUG) {
    LOG_DEBUG(message);
    return;
  }
  LOG_ERROR(message);
}

/// Execute a hooked request, holding back when the session's quota is running
/// low and obeying Retry-After headers for HTTP 429 rate limiting.
template <typename Perform_attempt>
cpr::Response Perform_with_retries(const cpr::Url &url,
                                   const std::chrono::milliseconds timeout,
                                   Rate_limit_budget *budget,
                                   Perform_attempt perform_attempt) {
  const iqm_study_trace::Span trace{
      "iqm::http::internal::Perform_with_retries"};
  const auto &hooks = Get_hooks();
  const auto start = hooks.now();
  const auto remaining_timeout = [&] {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        hooks.now() - start);
    return elapsed >= timeout ? std::chrono::milliseconds::zero()
                              : timeout - elapsed;
  };

  // Waiting out the window costs a fraction of the 30-second block it avoids,
  // but it comes out of this request's own timeout: a caller that cannot spare
  // the wait goes out unthrottled and falls back on Retry-After.
  if (budget != nullptr) {
    if (const auto wait = Rate_limit_wait_seconds(*budget); wait > 0) {
      if (std::chrono::seconds{wait} < timeout) {
        LOG_DEBUG("Request is holding back for " + std::to_string(wait) +
                  " second(s) to let the rate-limit window replenish");
        const iqm_study_trace::Span delay_trace{"http_rate_limit_sleep"};
        hooks.sleep(wait);
      } else {
        LOG_DEBUG(
            "Request would wait out the rate-limit window, but that exceeds "
            "the request timeout; proceeding without waiting");
      }
    }
  }

  for (uint8_t attempt = 0; attempt <= RATE_LIMIT_RETRY_COUNT; ++attempt) {
    const auto remaining = remaining_timeout();
    if (remaining <= std::chrono::milliseconds::zero()) {
      cpr::Response response;
      response.url = url;
      response.error =
          cpr::Error{static_cast<int>(cpr::ErrorCode::OPERATION_TIMEDOUT),
                     "Request and rate-limit retry deadline exceeded"};
      return response;
    }

    iqm_study_trace::Span attempt_trace{"http_attempt"};
    auto http_response = perform_attempt(remaining);
    attempt_trace.finish(http_response.status_code);
    if (iqm_study_trace::Stream() != nullptr) {
      const auto date = http_response.header.find("Date");
      iqm_study_trace::Transfer(
          attempt_trace.start(), static_cast<int>(http_response.status_code),
          static_cast<std::int64_t>(http_response.uploaded_bytes),
          static_cast<std::int64_t>(http_response.downloaded_bytes),
          date != http_response.header.end() ? std::string_view{date->second}
                                             : std::string_view{});
    }

    if (http_response.error) {
      return http_response;
    }

    if (budget != nullptr) {
      Record_rate_limit(*budget, http_response, start);
    }

    if (http_response.status_code != 429 || attempt == RATE_LIMIT_RETRY_COUNT) {
      return http_response;
    }

    const int delay_seconds = Retry_after_seconds(http_response);
    const auto retry_delay = std::chrono::seconds{delay_seconds};
    const auto retry_budget = remaining_timeout();
    if (retry_delay >= retry_budget) {
      LOG_DEBUG(
          "Request hit HTTP 429 rate limiting, but Retry-After exceeds the "
          "remaining request timeout; not retrying");
      return http_response;
    }

    LOG_DEBUG("Request hit HTTP 429 rate limiting; retrying after " +
              std::to_string(delay_seconds) +
              " second(s) from the Retry-After header (attempt " +
              std::to_string(attempt + 1) + "/" +
              std::to_string(RATE_LIMIT_RETRY_COUNT) + ")");
    const iqm_study_trace::Span delay_trace{"http_retry_sleep"};
    hooks.sleep(delay_seconds);
  }

  cpr::Response response;
  response.url = url;
  response.error = cpr::Error{static_cast<int>(cpr::ErrorCode::UNKNOWN_ERROR),
                              "Rate-limit retry loop ended without a response"};
  return response;
}

} // namespace

Hooks &Get_hooks() {
  static Hooks hooks{
      .get = Default_get,
      .post = Default_post,
      .sleep = Default_sleep,
      .now = Default_now,
  };
  return hooks;
}

void Reset_hooks() {
  auto &[get, post, sleep, now] = Get_hooks();
  get = Default_get;
  post = Default_post;
  sleep = Default_sleep;
  now = Default_now;
}

} // namespace internal

std::string Diagnostic_text(const std::string &text,
                            const std::optional<cpr::Bearer> &bearer,
                            const bool quote) {
  const std::string_view token = bearer ? bearer->GetToken() : "";
  if (!token.empty() && text.find(token) != std::string::npos) {
    return "[redacted]";
  }
  if (!quote) {
    return text;
  }
  return nlohmann::json(text).dump(-1, ' ', true,
                                   nlohmann::json::error_handler_t::replace);
}

namespace {
void Log_response(const cpr::Response &response,
                  const std::optional<cpr::Bearer> &bearer,
                  const ERROR_LOG_POLICY policy) {
  const auto level = iqm::Logger::get_instance().get_level();
  if (Handle_response(response) == QDMI_SUCCESS) {
    LOG_INFO("Request successful (HTTP " +
             std::to_string(response.status_code) + ")");
    if (level < iqm::LOG_LEVEL::DEBUG || response.text.empty()) {
      return;
    }
    const auto body = nlohmann::json::parse(response.text, nullptr, false);
    if (const auto messages = body.find("messages");
        messages != body.end() && messages->is_array()) {
      for (const auto &entry : *messages) {
        if (const auto message = entry.find("message");
            message != entry.end() && message->is_string()) {
          LOG_DEBUG(
              "Message: " +
              Diagnostic_text(message->get_ref<const std::string &>(), bearer));
        }
      }
    }
    return;
  }

  const auto failure_level = policy == ERROR_LOG_POLICY::LOG_AS_DEBUG
                                 ? iqm::LOG_LEVEL::DEBUG
                                 : iqm::LOG_LEVEL::ERROR;
  if (level < failure_level) {
    return;
  }
  if (response.error) {
    internal::Log_error(policy, "Request failed with transport error " +
                                    std::to_string(response.error.code));
    return;
  }
  internal::Log_error(policy, "Request failed with HTTP " +
                                  std::to_string(response.status_code));
  if (response.text.empty()) {
    return;
  }
  const auto body = nlohmann::json::parse(response.text, nullptr, false);
  const auto log_fields = [&](const nlohmann::json &entry) {
    std::string detail;
    for (const auto *name : {"error_code", "message", "request_id"}) {
      if (const auto field = entry.find(name);
          field != entry.end() && field->is_string()) {
        if (!detail.empty()) {
          detail += ", ";
        }
        detail.append(name).append(": ").append(
            Diagnostic_text(field->get_ref<const std::string &>(), bearer));
      }
    }
    if (detail.empty()) {
      return false;
    }
    internal::Log_error(policy, detail);
    return true;
  };
  bool logged = log_fields(body);
  if (const auto errors = body.find("errors");
      errors != body.end() && errors->is_array()) {
    for (const auto &entry : *errors) {
      logged = log_fields(entry) || logged;
    }
  }
  if (logged) {
    return;
  }
  const auto type = response.header.find("content-type");
  internal::Log_error(
      policy, "Response body: " + std::to_string(response.text.size()) +
                  " byte(s)" +
                  (type == response.header.end()
                       ? std::string{}
                       : " of " + Diagnostic_text(type->second, bearer)));
}
} // namespace

QDMI_STATUS Handle_response(const cpr::Response &response) {
  if (response.error) {
    return response.error.code == cpr::ErrorCode::OPERATION_TIMEDOUT
               ? QDMI_ERROR_TIMEOUT
               : QDMI_ERROR_FATAL;
  }
  const auto response_code = response.status_code;
  if (response_code >= 200 && response_code < 300) {
    return QDMI_SUCCESS;
  }
  if (response_code == 401 || response_code == 403) {
    return QDMI_ERROR_PERMISSIONDENIED;
  }
  if (response_code == 404) {
    return QDMI_ERROR_NOTFOUND;
  }
  if (response_code == 408 || response_code == 504) {
    return QDMI_ERROR_TIMEOUT;
  }
  if (response_code == 400 || (response_code >= 402 && response_code < 500)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }

  return QDMI_ERROR_FATAL;
}

cpr::Response Get(const cpr::Url &url,
                  const std::optional<cpr::Bearer> &bearer_token,
                  const cpr::ConnectionPool &connection_pool,
                  const std::chrono::milliseconds timeout,
                  Rate_limit_budget *rate_limit,
                  const ERROR_LOG_POLICY policy) {
  const iqm_study_trace::Span trace{"http_get"};
  LOG_INFO("Performing GET request");
  const auto &hooks = internal::Get_hooks();
  auto response = internal::Perform_with_retries(
      url, timeout, rate_limit, [&](const auto remaining) {
        return hooks.get(url, bearer_token, connection_pool, {}, remaining);
      });
  Log_response(response, bearer_token, policy);
  return response;
}

cpr::Response
Post(const cpr::Url &url, const std::optional<cpr::Bearer> &bearer_token,
     const cpr::ConnectionPool &connection_pool, const std::string_view data,
     const std::chrono::milliseconds timeout, Rate_limit_budget *rate_limit) {
  const iqm_study_trace::Span trace{"http_post"};
  LOG_INFO("Performing POST request");
  const auto &hooks = internal::Get_hooks();
  const cpr::Header headers{{"Content-Type", "application/json"}};
  auto response = internal::Perform_with_retries(
      url, timeout, rate_limit, [&](const auto remaining) {
        return hooks.post(url, bearer_token, connection_pool, headers, data,
                          remaining);
      });
  Log_response(response, bearer_token, ERROR_LOG_POLICY::LOG_AS_ERROR);
  return response;
}

} // namespace iqm::http
