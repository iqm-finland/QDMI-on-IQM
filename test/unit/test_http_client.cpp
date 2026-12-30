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

#include "iqm_qdmi/constants.h"

#include "http_client.hpp"
#include "http_stub.hpp"
#include "logging.hpp"

#include "cpr/bearer.h"
#include "cpr/connection_pool.h"
#include "cpr/cprtypes.h"
#include "cpr/error.h"
#include "cpr/response.h"
#include "gtest/gtest.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdlib.h> // NOLINT(modernize-deprecated-headers)
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

/// Set a test environment variable, or clear it for a null value.
int Set_env_var(const char *name, const char *value) {
#ifdef _WIN32
  return _putenv_s(name, value == nullptr ? "" : value);
#else
  return value == nullptr ? unsetenv(name) : setenv(name, value, 1);
#endif
}

/// Restore the caller's CA configuration after each test.
class CaBundleTest : public testing::Test {
protected:
  void SetUp() override {
    for (std::size_t i = 0; i < VARIABLES.size(); ++i) {
      if (const auto *value = std::getenv(VARIABLES[i]); value != nullptr) {
        previous_[i] = value;
      }
    }
    for (const auto *name : VARIABLES) {
      ASSERT_EQ(Set_env_var(name, nullptr), 0);
    }
  }

  void TearDown() override {
    for (std::size_t i = 0; i < VARIABLES.size(); ++i) {
      EXPECT_EQ(Set_env_var(VARIABLES[i],
                            previous_[i] ? previous_[i]->c_str() : nullptr),
                0);
    }
  }

private:
  static constexpr std::array VARIABLES{"CURL_CA_BUNDLE", "SSL_CERT_FILE"};
  std::array<std::optional<std::string>, VARIABLES.size()> previous_;
};

TEST_F(CaBundleTest, ExplicitBundleTakesPrecedenceEvenWhenMissing) {
  ASSERT_EQ(Set_env_var("SSL_CERT_FILE", "/ssl-ca.pem"), 0);
  ASSERT_EQ(Set_env_var("CURL_CA_BUNDLE", "/missing-curl-ca.pem"), 0);
  EXPECT_EQ(iqm::http::internal::Resolve_ca_bundle(), "/missing-curl-ca.pem");
}

TEST_F(CaBundleTest, UsesSslCertFileWhenCurlBundleIsUnsetOrEmpty) {
  ASSERT_EQ(Set_env_var("SSL_CERT_FILE", "/ssl-ca.pem"), 0);
  EXPECT_EQ(iqm::http::internal::Resolve_ca_bundle(), "/ssl-ca.pem");
  ASSERT_EQ(Set_env_var("CURL_CA_BUNDLE", ""), 0);
  EXPECT_EQ(iqm::http::internal::Resolve_ca_bundle(), "/ssl-ca.pem");
}

TEST_F(CaBundleTest, UsesPlatformTrustWhenOverridesAreUnsetOrEmpty) {
  const auto bundle = iqm::http::internal::Resolve_ca_bundle();
#ifdef __linux__
  ASSERT_FALSE(bundle.empty());
  EXPECT_TRUE(std::ifstream{bundle}.good());
#else
  EXPECT_TRUE(bundle.empty());
#endif
  ASSERT_EQ(Set_env_var("CURL_CA_BUNDLE", ""), 0);
  ASSERT_EQ(Set_env_var("SSL_CERT_FILE", ""), 0);
  EXPECT_EQ(iqm::http::internal::Resolve_ca_bundle(), bundle);
}

/**
 * @brief Captures logger output for assertions within a single test scope.
 */
class LoggerCapture {
public:
  /**
   * @brief Redirect logger output to an internal string stream.
   * @param level Level the logger runs at while the guard is alive.
   */
  explicit LoggerCapture(const iqm::LOG_LEVEL level = iqm::LOG_LEVEL::DEBUG)
      : logger_(&iqm::Logger::get_instance()),
        original_level_(logger_->get_level()) {
    logger_->set_level(level);
    logger_->set_output(log_stream_);
  }

  LoggerCapture(const LoggerCapture &) = delete;
  LoggerCapture &operator=(const LoggerCapture &) = delete;
  LoggerCapture(LoggerCapture &&) = delete;
  LoggerCapture &operator=(LoggerCapture &&) = delete;

  /**
   * @brief Restore the original logger output stream and level.
   */
  ~LoggerCapture() {
    logger_->set_output(std::cerr);
    logger_->set_level(original_level_);
  }

  /**
   * @brief Return the captured log output.
   * @return The current contents of the capture stream.
   */
  [[nodiscard]] std::string str() const { return log_stream_.str(); }

private:
  /// Logger singleton used for temporary output redirection.
  iqm::Logger *logger_;
  /// Original log level restored when the guard goes out of scope.
  iqm::LOG_LEVEL original_level_;
  /// Buffer that captures log output for test assertions.
  std::stringstream log_stream_;
};

/// Names the share of the quota below which requests hold back.
constexpr auto THRESHOLD_VARIABLE = "IQM_RATE_LIMIT_THRESHOLD_PERCENT";

/// The documented IQM Server API quota with @p remaining units left in it.
cpr::Header Quota_headers(const std::string &remaining) {
  return {{"RateLimit-Limit", "2000"}, {"RateLimit-Remaining", remaining}};
}

/// Fixture for the wait that precedes a request when the quota runs low: it
/// holds the session's quota and starts every test from the built-in
/// threshold, so a value the developer exports cannot change what a test means.
class RateLimitTest : public testing::Test {
protected:
  void SetUp() override {
    ASSERT_EQ(Set_env_var(THRESHOLD_VARIABLE, nullptr), 0);
  }

  /// Issue @p count requests on this session, spending its quota.
  void get(const int count,
           const std::chrono::milliseconds timeout = std::chrono::hours{1}) {
    for (int request = 0; request < count; ++request) {
      static_cast<void>(iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool_, timeout,
                                       &budget_));
    }
  }

  iqm::test_support::HttpStub http_stub_;
  cpr::ConnectionPool connection_pool_;
  iqm::http::Rate_limit_budget budget_;
};

TEST(HttpClientTest, SuccessMessagesAreEscapedAndRedacted) {
  const LoggerCapture capture;
  iqm::test_support::HttpStub http;
  http.queue_get(
      200, R"({"messages":[{"message":"one\ntwo"},{"message":"credential"}]})");
  const auto response =
      iqm::http::Get("https://example.test/jobs", cpr::Bearer{"credential"},
                     cpr::ConnectionPool{});
  const auto status = iqm::http::Handle_response(response);
  EXPECT_EQ(status, QDMI_SUCCESS);
  const auto logs = capture.str();
  EXPECT_NE(logs.find(R"(one\ntwo)"), std::string::npos);
  EXPECT_NE(logs.find("[redacted]"), std::string::npos);
  EXPECT_EQ(logs.find("credential"), std::string::npos);
}

TEST(HttpClientTest, FailedRequestsLogOnlySelectedFieldsAtEitherSeverity) {
  using enum iqm::http::ERROR_LOG_POLICY;
  for (const auto &[policy, level] : std::array{
           std::pair{LOG_AS_ERROR, iqm::LOG_LEVEL::ERROR},
           std::pair{LOG_AS_ERROR, iqm::LOG_LEVEL::DEBUG},
           std::pair{LOG_AS_DEBUG, iqm::LOG_LEVEL::DEBUG},
           std::pair{LOG_AS_DEBUG, iqm::LOG_LEVEL::ERROR},
       }) {
    const LoggerCapture capture{level};
    iqm::test_support::HttpStub http;
    const cpr::ConnectionPool pool;
    const cpr::Bearer token{"test-credential"};
    http.queue_get(429, R"({"message":"retry-only"})", {{"Retry-After", "1"}})
        .queue_get(
            401,
            R"({"errors":[{"error_code":"E401","message":"Rejected test-credential"},{"message":"one\ntwo"}],"request_id":"request-17","messages":[{"message":"private detail"}]})");
    const auto response = iqm::http::Get(
        "https://example.test/?url-secret", token, pool, std::chrono::hours{1},
        nullptr, iqm::http::RETRY_POLICY::RATE_LIMIT_ONLY, policy);
    EXPECT_EQ(iqm::http::Handle_response(response),
              QDMI_ERROR_PERMISSIONDENIED);
    const auto logs = capture.str();
    if (policy == LOG_AS_DEBUG && level == iqm::LOG_LEVEL::ERROR) {
      EXPECT_TRUE(logs.empty());
      continue;
    }
    EXPECT_NE(logs.find(policy == LOG_AS_ERROR
                            ? "ERROR Request failed with HTTP"
                            : "DEBUG Request failed with HTTP"),
              std::string::npos);
    for (const auto *expected : {
             R"(error_code: "E401", message: [redacted])",
             "request-17",
             R"(one\ntwo)",
         }) {
      EXPECT_NE(logs.find(expected), std::string::npos) << expected;
    }
    for (const auto *hidden : {
             "Response body:",
             "test-credential",
             "url-secret",
             "private detail",
             "retry-only",
             "one\ntwo",
         }) {
      EXPECT_EQ(logs.find(hidden), std::string::npos) << hidden;
    }
  }
}

TEST(HttpClientTest, OpaqueErrorsLogOnlyResponseMetadata) {
  const LoggerCapture capture;
  iqm::test_support::HttpStub http;
  http.queue_post(502, "private body", {{"Content-Type", "text/html"}});
  const auto response =
      iqm::http::Post("https://example.test/?private-query", std::nullopt,
                      cpr::ConnectionPool{}, "private payload");
  EXPECT_EQ(iqm::http::Handle_response(response), QDMI_ERROR_FATAL);
  const auto logs = capture.str();
  EXPECT_NE(logs.find("failed with HTTP 502"), std::string::npos);
  EXPECT_NE(logs.find(R"(12 byte(s) of "text/html")"), std::string::npos);
  EXPECT_EQ(logs.find("private"), std::string::npos);
}

TEST(HttpClientTest, ReportsTransportTimeoutEvenAfterReceivingHeaders) {
  cpr::Response response;
  response.status_code = 200;
  response.error.code = cpr::ErrorCode::OPERATION_TIMEDOUT;
  EXPECT_EQ(iqm::http::Handle_response(response), QDMI_ERROR_TIMEOUT);
}

TEST(HttpClientTest, GetReturnsFatalWhenRequestFails) {
  const LoggerCapture logger_capture;
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get_connection_error();
  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool);
  EXPECT_EQ(iqm::http::Handle_response(response), QDMI_ERROR_FATAL);
  EXPECT_EQ(logger_capture.str().find("Failed to connect to host"),
            std::string::npos);
  EXPECT_NE(logger_capture.str().find(
                "Request failed with transport error COULDNT_CONNECT"),
            std::string::npos);
}

TEST(HttpClientTest, PostReturnsFatalWhenRequestFails) {
  const LoggerCapture logger_capture;
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_post_connection_error();
  const auto response = iqm::http::Post("https://example.test/jobs",
                                        std::nullopt, connection_pool, "{}");

  EXPECT_EQ(iqm::http::Handle_response(response), QDMI_ERROR_FATAL);
  EXPECT_NE(logger_capture.str().find(
                "Request failed with transport error COULDNT_CONNECT"),
            std::string::npos);
}

TEST(HttpClientTest, BearerTokenIsPassedToHooks) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(200).queue_get(200).queue_post(200);
  const auto bearer_token = cpr::Bearer{"test-token"};

  const auto get_response = iqm::http::Get("https://example.test/jobs",
                                           bearer_token, connection_pool);
  const auto probe_get_response = iqm::http::Get(
      "https://example.test/capability", bearer_token, connection_pool);
  const auto post_response = iqm::http::Post(
      "https://example.test/jobs", bearer_token, connection_pool, "{}");

  EXPECT_EQ(iqm::http::Handle_response(get_response), QDMI_SUCCESS);
  EXPECT_EQ(iqm::http::Handle_response(probe_get_response), QDMI_SUCCESS);
  EXPECT_EQ(iqm::http::Handle_response(post_response), QDMI_SUCCESS);

  ASSERT_EQ(http_stub.get_bearer_tokens().size(), 2U);
  ASSERT_TRUE(http_stub.get_bearer_tokens()[0].has_value());
  EXPECT_EQ(std::string{http_stub.get_bearer_tokens()[0]->GetToken()},
            "test-token");
  ASSERT_EQ(http_stub.post_bearer_tokens().size(), 1U);
  ASSERT_TRUE(http_stub.post_bearer_tokens()[0].has_value());
  EXPECT_EQ(std::string{http_stub.post_bearer_tokens()[0]->GetToken()},
            "test-token");
  EXPECT_EQ(http_stub.get_connection_pools(),
            (std::vector<const cpr::ConnectionPool *>{&connection_pool,
                                                      &connection_pool}));
  EXPECT_EQ(http_stub.post_connection_pools(),
            (std::vector<const cpr::ConnectionPool *>{&connection_pool}));
}

TEST(HttpClientTest, PostBorrowsBodyAcrossRetriesWithoutRequestingContinue) {
  for (const auto &payload : std::array{
           std::string{},
           std::string{"a\0b", 3},
           std::string((1024 * 1024) + 1, 'x'),
       }) {
    SCOPED_TRACE(payload.size());
    iqm::test_support::HttpStub http_stub;
    http_stub.queue_post(429, "", {{"Retry-After", "1"}}).queue_post(200);
    const cpr::ConnectionPool connection_pool;
    auto &post_hook = iqm::http::internal::Get_hooks().post;
    auto stub_post = post_hook;
    post_hook = [&](const auto &url, const auto &token, const auto &pool,
                    const auto &headers, const std::string_view body,
                    const auto timeout) {
      EXPECT_EQ(body.data(), payload.data());
      EXPECT_EQ(body, payload);
      return stub_post(url, token, pool, headers, body, timeout);
    };

    EXPECT_EQ(iqm::http::Post("https://example.test/jobs", std::nullopt,
                              connection_pool, payload)
                  .status_code,
              200);
    EXPECT_EQ(http_stub.post_bodies(),
              (std::vector<std::string>{payload, payload}));
    EXPECT_EQ(http_stub.sleep_durations(),
              std::vector<std::chrono::milliseconds>{std::chrono::seconds{1}});
  }
}

TEST(HttpClientTest, ExplicitTimeoutIsPassedToHooks) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(200).queue_post(200);
  constexpr auto timeout = std::chrono::milliseconds{1'234};

  const auto get_response = iqm::http::Get(
      "https://example.test/jobs", std::nullopt, connection_pool, timeout);
  const auto post_response =
      iqm::http::Post("https://example.test/jobs", std::nullopt,
                      connection_pool, "{}", timeout);

  EXPECT_EQ(iqm::http::Handle_response(get_response), QDMI_SUCCESS);
  EXPECT_EQ(iqm::http::Handle_response(post_response), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_timeouts(),
            std::vector<std::chrono::milliseconds>{timeout});
  EXPECT_EQ(http_stub.post_timeouts(),
            std::vector<std::chrono::milliseconds>{timeout});
}

TEST(HttpClientTest, TimeoutIsClampedToTransportRepresentation) {
  constexpr auto timeout = std::chrono::milliseconds::max();
  constexpr auto clamped =
      iqm::http::internal::Clamp_timeout_for_transport<std::int32_t>(timeout);
  EXPECT_EQ(clamped.count(), std::numeric_limits<std::int32_t>::max());
  EXPECT_EQ(
      iqm::http::internal::Clamp_timeout_for_transport<std::int64_t>(timeout),
      timeout);
}

TEST(HttpClientTest, SkipTransientRetryWhenTheDelayWouldExhaustTheTimeout) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  const auto timeout = std::chrono::milliseconds{250};
  auto &hooks = iqm::http::internal::Get_hooks();
  http_stub.queue_get(503);
  hooks.get = [&, get = hooks.get](const auto &...args) {
    http_stub.advance(std::chrono::milliseconds{150});
    return get(args...);
  };

  const auto response = iqm::http::Get(
      "https://example.test/results", std::nullopt, connection_pool, timeout,
      nullptr, iqm::http::RETRY_POLICY::TRANSIENT_READ);
  EXPECT_EQ(response.status_code, 503);
  EXPECT_EQ(http_stub.get_urls().size(), 1U);
  EXPECT_EQ(http_stub.sleep_call_count(), 0U);
}

TEST(HttpClientTest, RetrySleepCanExhaustTheDeadline) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(504);
  auto &hooks = iqm::http::internal::Get_hooks();
  hooks.sleep = [&, sleep = hooks.sleep](const auto delay) {
    sleep(delay);
    http_stub.advance(std::chrono::milliseconds{1});
  };

  const auto response =
      iqm::http::Get("https://example.test/results", std::nullopt,
                     connection_pool, std::chrono::milliseconds{101}, nullptr,
                     iqm::http::RETRY_POLICY::TRANSIENT_READ);
  EXPECT_EQ(iqm::http::Handle_response(response), QDMI_ERROR_TIMEOUT);
  EXPECT_EQ(http_stub.get_urls().size(), 1U);
  EXPECT_EQ(http_stub.sleep_call_count(), 1U);
}

TEST(HttpClientTest, RetriesTruncatedDownload) {
  const cpr::ConnectionPool connection_pool;
  for (const auto status : {200, 503}) {
    iqm::test_support::HttpStub http_stub;
    http_stub
        .queue_get(status, "pa", {{"Content-Length", "7"}},
                   cpr::ErrorCode::PARTIAL_FILE)
        .queue_get(200, "payload");
    const auto response =
        iqm::http::Get("https://example.test/results", std::nullopt,
                       connection_pool, std::chrono::seconds{1}, nullptr,
                       iqm::http::RETRY_POLICY::TRANSIENT_READ);
    EXPECT_EQ(iqm::http::Handle_response(response), QDMI_SUCCESS);
    EXPECT_EQ(response.text, "payload");
    EXPECT_EQ(http_stub.get_urls().size(), 2U);
  }
}

TEST(HttpClientTest, RetryOnlyTransientTransportFailures) {
  using enum cpr::ErrorCode;
  const cpr::ConnectionPool connection_pool;
  for (const auto &[code, attempts] : {
           std::pair{GOT_NOTHING, 2U},
           std::pair{RECV_ERROR, 2U},
           std::pair{OPERATION_TIMEDOUT, 1U},
           std::pair{PEER_FAILED_VERIFICATION, 1U},
       }) {
    iqm::test_support::HttpStub http_stub;
    http_stub.queue_get(0, {}, {}, code).queue_get(0, {}, {}, code);
    const auto response =
        iqm::http::Get("https://example.test/results", std::nullopt,
                       connection_pool, std::chrono::seconds{1}, nullptr,
                       iqm::http::RETRY_POLICY::TRANSIENT_READ);
    EXPECT_EQ(response.error.code, code);
    EXPECT_EQ(http_stub.get_urls().size(), attempts);
  }
}

TEST(HttpClientTest, InterruptedRateLimitResponseSkipsTransientRetry) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429, {}, {}, cpr::ErrorCode::RECV_ERROR);
  const auto response =
      iqm::http::Get("https://example.test/results", std::nullopt,
                     connection_pool, std::chrono::seconds{1}, nullptr,
                     iqm::http::RETRY_POLICY::TRANSIENT_READ);
  EXPECT_EQ(response.status_code, 429);
  EXPECT_EQ(http_stub.get_urls().size(), 1U);
  EXPECT_EQ(http_stub.sleep_call_count(), 0U);
}

TEST(HttpClientTest, TransientReadLeavesAllRateLimitRetriesAvailable) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(504);
  for (int i = 0; i < 10; ++i) {
    http_stub.queue_get(429, "", {{"Retry-After", "1"}});
  }
  http_stub.queue_get(200);

  const auto response =
      iqm::http::Get("https://example.test/results", std::nullopt,
                     connection_pool, std::chrono::seconds{11}, nullptr,
                     iqm::http::RETRY_POLICY::TRANSIENT_READ);
  EXPECT_EQ(response.status_code, 200);
  EXPECT_EQ(http_stub.sleep_call_count(), 11U);
  EXPECT_EQ(http_stub.get_timeouts().back(), std::chrono::milliseconds{900});
}

TEST(HttpClientTest, RetriesHttp429UsingRetryAfterUntilSuccess) {
  const LoggerCapture logger_capture;
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429, "", {{"Retry-After", "30"}}).queue_get(200);

  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool);
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_SUCCESS);
  EXPECT_EQ(response.status_code, 200);
  EXPECT_EQ(http_stub.sleep_call_count(), 1U);
  EXPECT_EQ(http_stub.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{30}});
  EXPECT_EQ(http_stub.get_connection_pools(),
            (std::vector<const cpr::ConnectionPool *>{&connection_pool,
                                                      &connection_pool}));

  const auto logs = logger_capture.str();
  EXPECT_NE(logs.find("hit HTTP 429 rate limiting; retrying after 30 second(s) "
                      "from the Retry-After header"),
            std::string::npos);
  EXPECT_NE(logs.find("Request successful (HTTP 200)"), std::string::npos);
}

TEST(HttpClientTest, RetriesHttp429UsingCaseInsensitiveRetryAfterHeader) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429, "", {{"retry-after", "7"}}).queue_get(200);

  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool);
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_SUCCESS);
  EXPECT_EQ(http_stub.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{7}});
}

TEST(HttpClientTest, RateLimitRetryDoesNotOutliveRequestTimeout) {
  const LoggerCapture logger_capture;
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429, "", {{"Retry-After", "30"}}).queue_get(200);

  const auto response =
      iqm::http::Get("https://example.test/jobs", std::nullopt, connection_pool,
                     std::chrono::milliseconds{1'000});
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(response.status_code, 429);
  EXPECT_EQ(http_stub.sleep_call_count(), 0U);
  EXPECT_EQ(http_stub.get_timeouts(), std::vector<std::chrono::milliseconds>{
                                          std::chrono::milliseconds{1'000}});
  EXPECT_NE(logger_capture.str().find(
                "Retry-After exceeds the remaining request timeout"),
            std::string::npos);
}

TEST(HttpClientTest, MaximumRequestTimeoutDoesNotOverflowRetryBudget) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429, "", {{"Retry-After", "30"}}).queue_get(200);
  constexpr auto timeout = std::chrono::milliseconds::max();

  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool, timeout);
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_SUCCESS);
  ASSERT_EQ(http_stub.get_timeouts().size(), 2U);
  EXPECT_EQ(http_stub.get_timeouts().front(), timeout);
  EXPECT_GT(http_stub.get_timeouts().back(), std::chrono::milliseconds::zero());
  EXPECT_LE(http_stub.get_timeouts().back(), timeout);
  EXPECT_EQ(http_stub.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{30}});
}

TEST(HttpClientTest,
     RetriesHttp429WithConservativeFallbackForMissingRetryAfter) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429).queue_get(200);

  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool);
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_SUCCESS);
  EXPECT_EQ(http_stub.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{30}});
}

TEST(HttpClientTest,
     RetriesHttp429WithConservativeFallbackForMalformedRetryAfter) {
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  http_stub.queue_get(429, "", {{"Retry-After", "soon"}}).queue_get(200);

  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool);
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_SUCCESS);
  EXPECT_EQ(http_stub.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{30}});
}

TEST(HttpClientTest, RetriesExhaustedForHttp429ReturnsInvalidArgument) {
  const LoggerCapture logger_capture;
  iqm::test_support::HttpStub http_stub;
  const cpr::ConnectionPool connection_pool;
  for (int i = 0; i < 11; ++i) {
    http_stub.queue_get(429, "", {{"Retry-After", "1"}});
  }

  const auto response = iqm::http::Get("https://example.test/jobs",
                                       std::nullopt, connection_pool);
  const auto status = iqm::http::Handle_response(response);

  EXPECT_EQ(status, QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(response.status_code, 429);
  EXPECT_EQ(http_stub.sleep_call_count(), 10U);

  const auto logs = logger_capture.str();
  EXPECT_NE(logs.find("failed with HTTP 429"), std::string::npos);
}

TEST_F(RateLimitTest, WaitsForTheWindowWhenTheQuotaRunsLow) {
  const LoggerCapture logger_capture;
  http_stub_.queue_get(200, "", Quota_headers("50")).queue_get(200);

  get(1);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
  get(1);

  EXPECT_EQ(http_stub_.get_urls().size(), 2U);
  EXPECT_EQ(http_stub_.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{10}});
  // The wait comes out of the request's own timeout.
  ASSERT_FALSE(http_stub_.get_timeouts().empty());
  EXPECT_EQ(http_stub_.get_timeouts().back(),
            std::chrono::hours{1} - std::chrono::seconds{10});
  EXPECT_NE(logger_capture.str().find("is holding back for 10 second(s) to let "
                                      "the rate-limit window replenish"),
            std::string::npos);
}

TEST_F(RateLimitTest, LateResponseCannotUndoConcurrentLowQuotaReading) {
  http_stub_.queue_get(200, "", Quota_headers("1500"))
      .queue_get(200, "", Quota_headers("50"))
      .queue_get(200);
  auto &hook = iqm::http::internal::Get_hooks().get;
  hook = [this, scripted = hook](const auto &...args) {
    auto response = scripted(args...);
    if (http_stub_.get_urls().size() == 1) {
      // Complete a second request before returning the first response.
      http_stub_.advance(std::chrono::milliseconds{1});
      get(1);
    }
    return response;
  };
  get(2);
  EXPECT_EQ(http_stub_.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{10}});
}

TEST_F(RateLimitTest, DoesNotWaitWhileTheQuotaIsHealthy) {
  // 200 units is exactly the default threshold of ten percent, which is not
  // yet low enough to hold anything back.
  http_stub_.queue_get(200, "", Quota_headers("200")).queue_get(200);

  get(2);

  EXPECT_EQ(http_stub_.get_urls().size(), 2U);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
}

TEST_F(RateLimitTest, DoesNotWaitWithoutUsableRateLimitHeaders) {
  http_stub_.queue_get(200)
      .queue_get(200, "", {{"RateLimit-Remaining", "50"}})
      .queue_get(
          200, "",
          {{"RateLimit-Limit", "2000"}, {"RateLimit-Remaining", "none left"}})
      .queue_get(200);

  get(4);

  EXPECT_EQ(http_stub_.get_urls().size(), 4U);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
}

TEST_F(RateLimitTest, IgnoresRateLimitHeadersOnAFailedResponse) {
  http_stub_.queue_get(500, "", Quota_headers("0")).queue_get(200);

  get(2);

  EXPECT_EQ(http_stub_.get_urls().size(), 2U);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
}

TEST_F(RateLimitTest, DoesNotWaitOnAQuotaReadingOlderThanTheWindow) {
  http_stub_.queue_get(200, "", Quota_headers("50")).queue_get(200);

  get(1);
  http_stub_.advance(std::chrono::seconds{10});
  get(1);

  EXPECT_EQ(http_stub_.get_urls().size(), 2U);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
}

TEST_F(RateLimitTest, DoesNotWaitLongerThanTheRequestTimeout) {
  const LoggerCapture logger_capture;
  http_stub_.queue_get(200, "", Quota_headers("50")).queue_get(200);

  get(1);
  get(1, std::chrono::seconds{5});

  EXPECT_EQ(http_stub_.get_urls().size(), 2U);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
  EXPECT_NE(logger_capture.str().find("exceeds the request timeout"),
            std::string::npos);
}

TEST_F(RateLimitTest, AZeroThresholdTurnsTheWaitingOff) {
  ASSERT_EQ(Set_env_var(THRESHOLD_VARIABLE, "0"), 0);
  // An overdrawn quota is the extreme the knob still has to let through.
  http_stub_.queue_get(200, "", Quota_headers("-5")).queue_get(200);

  get(2);

  EXPECT_EQ(http_stub_.get_urls().size(), 2U);
  EXPECT_EQ(http_stub_.sleep_call_count(), 0U);
}

TEST_F(RateLimitTest, AConfiguredThresholdMovesThePoint) {
  ASSERT_EQ(Set_env_var(THRESHOLD_VARIABLE, "50"), 0);
  // Healthy at the default threshold of ten percent, low at fifty.
  http_stub_.queue_get(200, "", Quota_headers("900")).queue_get(200);

  get(2);

  EXPECT_EQ(http_stub_.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{10}});
}

TEST_F(RateLimitTest, AMalformedThresholdFallsBackToTheDefault) {
  const LoggerCapture logger_capture;
  ASSERT_EQ(Set_env_var(THRESHOLD_VARIABLE, "101"), 0);
  http_stub_.queue_get(200, "", Quota_headers("50")).queue_get(200);

  get(2);

  EXPECT_EQ(http_stub_.sleep_durations(),
            std::vector<std::chrono::milliseconds>{std::chrono::seconds{10}});
  EXPECT_NE(logger_capture.str().find(
                "must be a whole percentage between 0 and 100; using 10"),
            std::string::npos);
}

} // namespace
