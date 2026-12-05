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
  cpr::Session session;
  Apply_common_options(session, url, bearer_token, connection_pool, headers,
                       timeout);
  return session.Get();
}

cpr::Response Default_post(const cpr::Url &url,
                           const std::optional<cpr::Bearer> &bearer_token,
                           const cpr::ConnectionPool &connection_pool,
                           const cpr::Header &headers,
                           const std::string_view body,
                           const std::chrono::milliseconds timeout) {
  cpr::Session session;
  Apply_common_options(session, url, bearer_token, connection_pool, headers,
                       timeout);
  // The caller owns the body until this synchronous request returns.
  session.SetBodyView(cpr::BodyView{body});
  return session.Post();
}

void Default_sleep(const std::chrono::milliseconds delay) {
  std::this_thread::sleep_for(delay);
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
      seconds >= 0 && std::in_range<int>(seconds)) {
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
                       const cpr::Response &http_response) {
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
  budget = {
      // A negative count means the quota is overdrawn, which is exhausted.
      .remaining = std::max<std::int64_t>(0, *remaining),
      .limit = *limit,
      .observed_at = Get_hooks().now(),
  };
}

/// How long to hold back before spending more of a quota running low: the
/// seconds left of the window @p budget was read in, or zero or less when that
/// quota is unknown, healthy, or already replenished.
int Rate_limit_wait_seconds(const Rate_limit_budget &budget) {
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
cpr::Response Perform_with_retries(
    const cpr::Url &url, const std::chrono::milliseconds timeout,
    Rate_limit_budget *budget,
    const std::optional<std::chrono::steady_clock::time_point> deadline,
    Perform_attempt perform_attempt) {
  using std::chrono::milliseconds;
  const auto &hooks = Get_hooks();
  const auto start = hooks.now();
  const auto remaining_timeout = [&] {
    const auto now = hooks.now();
    if (!deadline.has_value()) {
      // Subtract elapsed milliseconds so even milliseconds::max() is valid.
      const auto elapsed =
          std::chrono::duration_cast<milliseconds>(now - start);
      return timeout - std::min(timeout, elapsed);
    }
    // With an absolute cutoff, only whole milliseconds that still fit may be
    // used.
    const auto elapsed = std::chrono::ceil<milliseconds>(now - start);
    if (elapsed >= timeout || now >= *deadline) {
      return milliseconds::zero();
    }
    return std::min(timeout - elapsed,
                    std::chrono::duration_cast<milliseconds>(*deadline - now));
  };

  // Waiting out the window costs a fraction of the 30-second block it avoids,
  // but it comes out of this request's own timeout: a caller that cannot spare
  // the wait goes out unthrottled and falls back on Retry-After.
  if (budget != nullptr) {
    if (const auto wait = Rate_limit_wait_seconds(*budget); wait > 0) {
      if (std::chrono::seconds{wait} < remaining_timeout()) {
        LOG_DEBUG("Request to URL '" + url.str() + "' is holding back for " +
                  std::to_string(wait) +
                  " second(s) to let the rate-limit window replenish");
        hooks.sleep(std::chrono::seconds{wait});
      } else {
        LOG_DEBUG("Request to URL '" + url.str() +
                  "' would wait out the rate-limit window, but that exceeds "
                  "the request timeout; proceeding without waiting");
      }
    }
  }

  for (uint8_t attempt = 0;; ++attempt) {
    const auto remaining = remaining_timeout();
    if (remaining <= std::chrono::milliseconds::zero()) {
      cpr::Response response;
      response.url = url;
      response.error.code = cpr::ErrorCode::OPERATION_TIMEDOUT;
      response.error.message = "Request and rate-limit retry deadline exceeded";
      return response;
    }

    auto http_response = perform_attempt(remaining);

    if (http_response.error) {
      return http_response;
    }

    if (budget != nullptr) {
      Record_rate_limit(*budget, http_response);
    }

    if (http_response.status_code != 429 || attempt == RATE_LIMIT_RETRY_COUNT) {
      return http_response;
    }

    const int delay_seconds = Retry_after_seconds(http_response);
    const auto retry_delay = std::chrono::seconds{delay_seconds};
    const auto retry_budget = remaining_timeout();
    if (retry_delay >= retry_budget) {
      LOG_DEBUG("Request to URL '" + url.str() +
                "' hit HTTP 429 rate limiting, but Retry-After exceeds the "
                "remaining request timeout; not retrying");
      return http_response;
    }

    LOG_DEBUG("Request to URL '" + url.str() +
              "' hit HTTP 429 rate limiting; retrying after " +
              std::to_string(delay_seconds) +
              " second(s) from the Retry-After header (attempt " +
              std::to_string(attempt + 1) + "/" +
              std::to_string(RATE_LIMIT_RETRY_COUNT) + ")");
    hooks.sleep(retry_delay);
  }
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

namespace {
/// Read a diagnostic field only when IQM supplied a string.
const std::string *String_field(const nlohmann::json &object, const char *key) {
  const auto field = object.find(key);
  return field == object.end() ? nullptr
                               : field->get_ptr<const std::string *>();
}

void Log_provider_messages(const nlohmann::json &body, const bool success) {
  if (body.is_discarded()) {
    LOG_DEBUG("Response is not valid JSON");
  }
  if (const auto messages = body.find("messages");
      messages != body.end() && messages->is_array() && !messages->empty()) {
    LOG_DEBUG("Response contains " + std::to_string(messages->size()) +
              (success ? " message(s):" : " additional message(s):"));
    for (const auto &entry : *messages) {
      if (const auto *message = String_field(entry, "message");
          message != nullptr && !message->empty()) {
        LOG_DEBUG("  - " + *message);
      }
    }
  }
}

const char *Http_error_category(const std::int64_t status) {
  switch (status / 100) {
  case 3:
    return "Unexpected Redirect";
  case 4:
    return "Client Error";
  case 5:
    return "Server Error";
  default:
    return "Unexpected Response Code";
  }
}

QDMI_STATUS Response_status(const cpr::Response &response,
                            const bool valid_payload) {
  if (response.error) {
    return response.error.code == cpr::ErrorCode::OPERATION_TIMEDOUT
               ? QDMI_ERROR_TIMEOUT
               : QDMI_ERROR_FATAL;
  }
  const auto response_code = response.status_code;
  if (response_code / 100 == 2) {
    return valid_payload ? QDMI_SUCCESS : QDMI_ERROR_FATAL;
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
} // namespace

QDMI_STATUS Handle_response(const cpr::Response &response,
                            const ERROR_LOG_POLICY error_log_policy,
                            const std::optional<cpr::Bearer> &bearer,
                            const std::string &validation_error) {
  const bool sanitized = error_log_policy == ERROR_LOG_POLICY::LOG_SANITIZED;
  const auto log = [error_log_policy](const std::string &message) {
    internal::Log_error(error_log_policy, message);
  };
  const auto log_text = [&](const std::string &text) {
    if (!sanitized) {
      return text;
    }
    const std::string_view secret = bearer ? bearer->GetToken() : "";
    if (!secret.empty() && text.find(secret) != std::string::npos) {
      return std::string{"[redacted]"};
    }
    return nlohmann::json(text).dump(-1, ' ', true,
                                     nlohmann::json::error_handler_t::replace);
  };

  const auto response_code = response.status_code;
  const auto status = Response_status(response, validation_error.empty());
  const bool success = status == QDMI_SUCCESS;
  if (response.error) {
    log("Request failed: " + log_text(response.error.message));
    if (!sanitized) {
      return status;
    }
  }
  if (success && sanitized) {
    return QDMI_SUCCESS;
  }
  const auto body = nlohmann::json::parse(response.text, nullptr, false);
  if (!sanitized && !response.text.empty()) {
    Log_provider_messages(body, success);
  }
  if (success) {
    LOG_INFO("Request successful (HTTP " + std::to_string(response_code) + ")");
    return QDMI_SUCCESS;
  }

  if (!validation_error.empty()) {
    log("Invalid HTTP " + std::to_string(response_code) +
        " response: " + log_text(validation_error));
  } else if (!response.error) {
    const std::string target =
        sanitized ? "Request" : "Request to URL '" + response.url.str() + "'";
    log(target + " failed with HTTP " + std::to_string(response_code) + " (" +
        Http_error_category(response_code) + ")");
  }

  const auto log_fields = [&](const nlohmann::json &entry, const char *prefix) {
    std::string detail;
    if (const auto *code = String_field(entry, "error_code")) {
      detail = "[" + log_text(*code) + "] ";
    }
    if (const auto *message = String_field(entry, "message")) {
      detail += log_text(*message);
    }
    if (const auto *id = String_field(entry, "request_id"); sanitized && id) {
      detail += " (request_id: " + log_text(*id) + ")";
    }
    if (!detail.empty()) {
      log(prefix + detail);
    }
    return !detail.empty();
  };
  const auto errors = body.find("errors");
  const bool has_errors =
      errors != body.end() && errors->is_array() && !errors->empty();
  const bool logged_fields =
      (sanitized || !has_errors) && log_fields(body, "Error: ");
  if (has_errors) {
    log("Response contains " + std::to_string(errors->size()) + " error(s):");
    for (const auto &entry : *errors) {
      log_fields(entry, "  - ");
    }
  }
  if (!has_errors && !logged_fields && !response.error &&
      !response.text.empty()) {
    const auto type = response.header.find("content-type");
    if (error_log_policy != ERROR_LOG_POLICY::LOG_AS_DEBUG) {
      log("Response carries no structured error: " +
          std::to_string(response.text.size()) + " byte(s) of " +
          (type == response.header.end() ? "an unnamed content type"
                                         : log_text(type->second)));
    }
    if (!sanitized) {
      LOG_DEBUG("Response: " + response.text);
    }
  }

  return status;
}

cpr::Response
Get(const cpr::Url &url, const std::optional<cpr::Bearer> &bearer_token,
    const cpr::ConnectionPool &connection_pool,
    const std::chrono::milliseconds timeout, Rate_limit_budget *rate_limit,
    const std::optional<std::chrono::steady_clock::time_point> deadline) {
  LOG_INFO("Performing GET request to " + url.str());
  const auto &hooks = internal::Get_hooks();
  return internal::Perform_with_retries(
      url, timeout, rate_limit, deadline, [&](const auto remaining) {
        return hooks.get(url, bearer_token, connection_pool, {}, remaining);
      });
}

cpr::Response
Post(const cpr::Url &url, const std::optional<cpr::Bearer> &bearer_token,
     const cpr::ConnectionPool &connection_pool, const std::string_view data,
     const std::chrono::milliseconds timeout, Rate_limit_budget *rate_limit,
     const std::optional<std::chrono::steady_clock::time_point> deadline) {
  LOG_INFO("Performing POST request to " + url.str());
  if (!data.empty()) {
    LOG_DEBUG(std::string{"POST data: "}.append(data));
  }
  const auto &hooks = internal::Get_hooks();
  const cpr::Header headers{{"Content-Type", "application/json"}};
  return internal::Perform_with_retries(
      url, timeout, rate_limit, deadline, [&](const auto remaining) {
        return hooks.post(url, bearer_token, connection_pool, headers, data,
                          remaining);
      });
}

} // namespace iqm::http
