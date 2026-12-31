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

#include "iqm-qdmi-device/constants.h"
#include "iqm_qdmi/calibration.h"
#include "iqm_qdmi/conformance.hpp"
#include "iqm_qdmi/device.h"

#include "../../src/study_trace.hpp"
#include "http_client.hpp"
#include "http_stub.hpp"
#include "iqm_auth.hpp"
#include "logging.hpp"
#include "qdmi_client.hpp"

#include "cpr/connection_pool.h"
#include "cpr/cprtypes.h"
#include "cpr/response.h"
#include "cpr/timeout.h"
#include "gtest/gtest.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <new>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(IQM_QDMI_STATIC_DEFINE)
#error "Unit tests must not import QDMI symbols from a separate DLL"
#endif

namespace {

TEST(ProviderTimingTest, PreservesReportedTimeline) {
  const auto response = nlohmann::json::parse(R"({
    "status":"completed","timeline":[
      {"source":"scheduler","status":"queued","timestamp":"2026-01-01T10:00:00.123456+02:00","extra":1},
      {"status":"queued","timestamp":"2026-01-01T08:00:01Z"},
      {"status":"queued","timestamp":null}
    ]})");
  const auto record = iqm_study_trace::Provider_timing("test-id", response);
  EXPECT_EQ(record.at("remote_id"), "test-id");
  EXPECT_EQ(record.at("status"), "completed");
  EXPECT_EQ(record.at("timeline"), nlohmann::json::parse(R"([
    {"source":"scheduler","status":"queued","timestamp":"2026-01-01T10:00:00.123456+02:00"},
    {"status":"queued","timestamp":"2026-01-01T08:00:01Z"}
  ])"));
  EXPECT_TRUE(
      iqm_study_trace::Provider_timing("test-id", {{"status", "failed"}})
          .at("timeline")
          .empty());
}

int Set_program(IQM_QDMI_Device_Job job, const size_t size,
                const void *program) {
  return IQM_QDMI_device_job_set_programs(
      job, QDMI_PROGRAM_FORMAT_IQMJSON, 1, &size,
      program == nullptr ? nullptr : &program);
}

int Set_program(IQM_QDMI_Device_Job job, std::span<const char> program) {
  return Set_program(job, program.size(), program.data());
}

int Set_env_var_raw(const char *key, const char *value) {
#ifdef _WIN32
  return _putenv_s(key, value);
#else
  // NOLINTNEXTLINE(misc-include-cleaner)
  return setenv(key, value, 1);
#endif
}

int Unset_env_var_raw(const char *key) {
#ifdef _WIN32
  return _putenv_s(key, "");
#else
  // NOLINTNEXTLINE(misc-include-cleaner)
  return unsetenv(key);
#endif
}

#if GTEST_HAS_DEATH_TEST
TEST(StudyTraceDeathTest, RecordsQueryArgumentsWithoutSerializingBuffers) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  ASSERT_EXIT(
      {
        const auto path =
            std::filesystem::temp_directory_path() /
            ("iqm-arguments-" + std::to_string(iqm_study_trace::Now()));
        Set_env_var_raw("QDMI_STUDY_TRACE", path.string().c_str());
        constexpr std::string_view token = "example-private-token";
        IQM_QDMI_device_session_set_parameter(
            nullptr, QDMI_DEVICE_SESSION_PARAMETER_TOKEN, token.size() + 1,
            token.data());
        IQM_QDMI_device_session_query_device_property(
            nullptr, QDMI_DEVICE_PROPERTY_NAME, 0, nullptr, nullptr);
        iqm_study_trace::Span{"cpr::Session::Get"}.finish(
            200, "https://private/api/v1/jobs/private-job/artifacts/"
                 "measurement_counts?access=private");
        std::fclose(iqm_study_trace::Stream());
        std::ifstream input(path);
        nlohmann::json setter;
        nlohmann::json query;
        nlohmann::json request;
        input >> setter >> query >> request;
        input.close();
        std::filesystem::remove(path);
        EXPECT_EQ(
            setter.at("arguments"),
            (nlohmann::json{{"param", QDMI_DEVICE_SESSION_PARAMETER_TOKEN},
                            {"size", token.size() + 1}}));
        EXPECT_EQ(query.at("arguments"),
                  (nlohmann::json{{"prop", QDMI_DEVICE_PROPERTY_NAME},
                                  {"size", 0},
                                  {"sizeOnly", 1}}));
        EXPECT_EQ(setter.dump().find(token), std::string::npos);
        EXPECT_EQ(request.at("endpoint"),
                  "api/v1/jobs/%s/artifacts/measurement_counts");
        EXPECT_EQ(request.dump().find("private"), std::string::npos);
        EXPECT_STREQ(
            iqm_study_trace::Endpoint_template("https://host/new/private"),
            "unclassified");
        std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
      },
      ::testing::ExitedWithCode(0), "");
}
#endif

class ScopedEnvVar {
public:
  explicit ScopedEnvVar(std::string name) : name_(std::move(name)) {
    if (const char *original_value = std::getenv(name_.c_str());
        original_value != nullptr) {
      original_value_ = original_value;
      had_original_value_ = true;
    }
  }

  ~ScopedEnvVar() {
    if (had_original_value_) {
      Set_env_var_raw(name_.c_str(), original_value_.c_str());
    } else {
      Unset_env_var_raw(name_.c_str());
    }
  }

  ScopedEnvVar(const ScopedEnvVar &) = delete;
  ScopedEnvVar &operator=(const ScopedEnvVar &) = delete;
  ScopedEnvVar(ScopedEnvVar &&) = delete;
  ScopedEnvVar &operator=(ScopedEnvVar &&) = delete;

private:
  std::string name_;
  std::string original_value_;
  bool had_original_value_ = false;
};

class ScopedUnsetEnvVar {
public:
  explicit ScopedUnsetEnvVar(std::string name) : name_(std::move(name)) {
    if (const char *original_value = std::getenv(name_.c_str());
        original_value != nullptr) {
      original_value_ = original_value;
      had_original_value_ = true;
    }
    Unset_env_var_raw(name_.c_str());
  }

  ~ScopedUnsetEnvVar() {
    if (had_original_value_) {
      Set_env_var_raw(name_.c_str(), original_value_.c_str());
    } else {
      Unset_env_var_raw(name_.c_str());
    }
  }

  ScopedUnsetEnvVar(const ScopedUnsetEnvVar &) = delete;
  ScopedUnsetEnvVar &operator=(const ScopedUnsetEnvVar &) = delete;
  ScopedUnsetEnvVar(ScopedUnsetEnvVar &&) = delete;
  ScopedUnsetEnvVar &operator=(ScopedUnsetEnvVar &&) = delete;

private:
  std::string name_;
  std::string original_value_;
  bool had_original_value_ = false;
};

// ============================================================================
// TEST FIXTURES
// ============================================================================

class DeviceTest : public testing::Test {
protected:
  IQM_QDMI_Device_Session session = nullptr;

private:
  ScopedUnsetEnvVar server_url_env_{"IQM_SERVER_URL"};
  ScopedUnsetEnvVar base_url_env_{"IQM_BASE_URL"};
  ScopedUnsetEnvVar token_env_{"IQM_TOKEN"};
  ScopedUnsetEnvVar tokens_file_env_{"IQM_TOKENS_FILE"};
  ScopedUnsetEnvVar quantum_computer_env_{"IQM_QUANTUM_COMPUTER"};

protected:
  void SetUp() override {
    iqm::Logger::get_instance().set_level(iqm::LOG_LEVEL::DEBUG);
    ASSERT_EQ(IQM_QDMI_device_initialize(), QDMI_SUCCESS);
    ASSERT_EQ(IQM_QDMI_device_session_alloc(&session), QDMI_SUCCESS);
  }

  void TearDown() override {
    if (session != nullptr) {
      IQM_QDMI_device_session_free(session);
    }
    EXPECT_EQ(IQM_QDMI_device_finalize(), QDMI_SUCCESS);
  }
};

class DeviceIntegrationMockTest : public testing::Test {
protected:
  IQM_QDMI_Device_Session session = nullptr;
  iqm::test_support::HttpStub http_stub;

private:
  ScopedUnsetEnvVar server_url_env_{"IQM_SERVER_URL"};
  ScopedUnsetEnvVar base_url_env_{"IQM_BASE_URL"};
  ScopedUnsetEnvVar token_env_{"IQM_TOKEN"};
  ScopedUnsetEnvVar tokens_file_env_{"IQM_TOKENS_FILE"};
  ScopedUnsetEnvVar quantum_computer_env_{"IQM_QUANTUM_COMPUTER"};

protected:
  const std::string list_quantum_computers_response = R"({
      "quantum_computers": [
        {
          "id": "01966208-f3ec-73b7-890d-100000000000",
          "station_control_version": "47.3.1",
          "alias": "default",
          "display_name": "My quantum computer"
        },
        {
          "id": "01966208-f3ec-73b7-890d-100000000002",
          "alias": "01966208-f3ec-73b7-890d-100000000001"
        },
        {
          "id": "01966208-f3ec-73b7-890d-100000000001",
          "alias": "other"
        }
      ]
    })";
  const std::string get_static_quantum_architectures_response = R"([
      {
        "computational_resonators": [],
        "connectivity": [["QB1","QB2"]],
        "dut_label":"M160_W0_H01_Z99",
        "qubits":["QB1","QB2"]
      }
    ])";
  const std::string get_dynamic_quantum_architectures_response = R"(
      {
        "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
        "qubits": [
          "QB1",
          "QB2"
        ],
        "computational_resonators": [],
        "gates": {
          "cz": {
            "implementations": {
              "tgss": {
                "loci": [
                  [
                    "QB1",
                    "QB2"
                  ]
                ]
              }
            },
            "default_implementation": "tgss",
            "override_default_implementation": {}
          },
          "measure": {
            "implementations": {
              "constant": {
                "loci": [
                  ["QB1"],
                  ["QB2"]
                ]
              }
            },
            "default_implementation": "constant",
            "override_default_implementation": {}
          },
          "measure_fidelity": {
            "implementations": {
              "constant": {
                "loci": [
                  ["QB1"],
                  ["QB2"]
                ]
              }
            },
            "default_implementation": "constant",
            "override_default_implementation": {}
          },
          "prx": {
            "implementations": {
              "drag_gaussian": {
                "loci": [
                  ["QB1"],
                  ["QB2"]
                ]
              }
            },
            "default_implementation": "drag_gaussian",
            "override_default_implementation": {}
          },
          "prx_12": {
            "implementations": {
              "modulated_drag_crf": {
                "loci": [
                  ["QB1"],
                  ["QB2"]
                ]
              }
            },
            "default_implementation": "modulated_drag_crf",
            "override_default_implementation": {}
          },
          "cc_prx": {
            "implementations": {
              "prx_composite": {
                "loci": [
                  ["QB1"],
                  ["QB2"]
                ]
              }
            },
            "default_implementation": "prx_composite",
            "override_default_implementation": {}
          },
          "reset_wait": {
            "implementations": {
              "reset_wait": {
                "loci": [
                  ["QB1"],
                  ["QB2"]
                ]
              }
            },
            "default_implementation": "reset_wait",
            "override_default_implementation": {}
          }
        }
      }
    )";
  const std::string get_calibration_set_quality_metrics_response = R"(
      {
        "calibration_set": null,
        "created_timestamp": "2025-12-09T11:50:44.461266Z",
        "describes_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
        "dut_label": "M160_W0_H01_Z99",
        "end_timestamp": "2025-12-09T11:50:44.542799Z",
        "invalid": false,
        "observation_ids": null,
        "observation_set_id": "958461bd-77af-4510-881f-6d1ce639852f",
        "observation_set_type": "quality-metric-set",
        "observations": [
          {
            "created_timestamp": "2025-12-09T11:50:43.802455",
            "dut_field": "metrics.ssro.measure.constant.QB1.fidelity",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.802455",
            "observation_id": 59883,
            "uncertainty": null,
            "unit": "",
            "value": 0.96
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.802455",
            "dut_field": "metrics.ssro.measure.constant.QB1.error_0_to_1",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.802455",
            "observation_id": 59884,
            "uncertainty": null,
            "unit": "",
            "value": 0.02
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.802455",
            "dut_field": "metrics.ssro.measure.constant.QB1.error_1_to_0",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.802455",
            "observation_id": 59885,
            "uncertainty": null,
            "unit": "",
            "value": 0.02
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.802455",
            "dut_field": "metrics.ssro.measure.constant.QB2.fidelity",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.802455",
            "observation_id": 59886,
            "uncertainty": null,
            "unit": "",
            "value": 0.96
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.802455",
            "dut_field": "metrics.ssro.measure.constant.QB2.error_0_to_1",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.802455",
            "observation_id": 59887,
            "uncertainty": null,
            "unit": "",
            "value": 0.02
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.802455",
            "dut_field": "metrics.ssro.measure.constant.QB2.error_1_to_0",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.802455",
            "observation_id": 59888,
            "uncertainty": null,
            "unit": "",
            "value": 0.02
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.808725",
            "dut_field": "characterization.model.QB1.t1_time",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.808725",
            "observation_id": 60436,
            "uncertainty": null,
            "unit": "s",
            "value": 0.00002
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.808725",
            "dut_field": "characterization.model.QB1.t2_time",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.808725",
            "observation_id": 60438,
            "uncertainty": null,
            "unit": "s",
            "value": 0.00001
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.808725",
            "dut_field": "characterization.model.QB1.t2_echo_time",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.808725",
            "observation_id": 60439,
            "uncertainty": null,
            "unit": "s",
            "value": 0.000015
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.808725",
            "dut_field": "characterization.model.QB2.t1_time",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.808725",
            "observation_id": 60440,
            "uncertainty": null,
            "unit": "s",
            "value": 0.00002
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.809182",
            "dut_field": "characterization.model.QB2.t2_time",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.809182",
            "observation_id": 59994,
            "uncertainty": null,
            "unit": "s",
            "value": 0.00001
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.809182",
            "dut_field": "characterization.model.QB2.t2_echo_time",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.809182",
            "observation_id": 60002,
            "uncertainty": null,
            "unit": "s",
            "value": 0.000015
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.809338",
            "dut_field": "metrics.rb.prx.drag_gaussian.QB1.fidelity:par=d2",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.809338",
            "observation_id": 60293,
            "uncertainty": null,
            "unit": "",
            "value": 0.99
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.809338",
            "dut_field": "metrics.rb.prx.drag_gaussian.QB2.fidelity:par=d2",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.809338",
            "observation_id": 60303,
            "uncertainty": null,
            "unit": "",
            "value": 0.99
          },
          {
            "created_timestamp": "2025-12-09T11:50:43.804245",
            "dut_field": "metrics.irb.cz.tgss.QB1__QB2.fidelity:par=d2",
            "invalid": false,
            "modified_timestamp": "2025-12-09T11:50:43.804245",
            "observation_id": 60061,
            "uncertainty": null,
            "unit": "",
            "value": 0.97
          }
        ]
      }
    )";

  void SetUp() override {
    ASSERT_EQ(IQM_QDMI_device_initialize(), QDMI_SUCCESS);
    ASSERT_EQ(IQM_QDMI_device_session_alloc(&session), QDMI_SUCCESS);
    const std::string base_url = "https://localhost";
    ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                  session, QDMI_DEVICE_SESSION_PARAMETER_BASEURL,
                  base_url.size() + 1, base_url.c_str()),
              QDMI_SUCCESS);
  }

  void TearDown() override {
    if (session != nullptr) {
      IQM_QDMI_device_session_free(session);
    }
    EXPECT_EQ(IQM_QDMI_device_finalize(), QDMI_SUCCESS);
  }

  /**
   * @brief Queue the sequence of GET responses that a successful session
   * initialization requires: the quantum-computer listing, the static and
   * dynamic quantum architectures, and the calibration set quality metrics.
   */
  void queue_successful_initialization() {
    http_stub.queue_get(200, list_quantum_computers_response);
    http_stub.queue_get(200, get_static_quantum_architectures_response);
    http_stub.queue_get(200, get_dynamic_quantum_architectures_response);
    http_stub.queue_get(200, get_calibration_set_quality_metrics_response);
  }

  // Serve static discovery separately from the sequential response queue.
  void queue_alias_initialization(int status = 200) {
    auto &get = iqm::http::internal::Get_hooks().get;
    get = [this, status, scripted = get](const cpr::Url &url,
                                         const auto &...args) {
      if (!url.str().ends_with("/static-quantum-architectures")) {
        return scripted(url, args...);
      }
      cpr::Response response;
      response.status_code = status;
      response.text = get_static_quantum_architectures_response;
      return response;
    };
    http_stub.queue_get(status, get_dynamic_quantum_architectures_response);
    http_stub.queue_get(status, get_calibration_set_quality_metrics_response);
  }

  static constexpr auto PRX_CZ_MEASURE_QB1 = std::to_array(R"(
    {
      "name": "test_circuit",
      "instructions": [
        {
          "name": "prx",
          "locus": [
            "QB1"
          ],
          "args": {
            "angle": 1.5707963267948966,
            "phase": 4.71238898038469
          }
        },
        {
          "name": "cz",
          "locus": [
            "QB1",
            "QB2"
          ],
          "args": {}
        },
        {
          "name": "measure",
          "locus": [
            "QB1"
          ],
          "args": {
            "key": "meas_2_0_0"
          }
        }
      ],
      "metadata": {}
    }
  )");
  static constexpr auto MEASURE_QB2 = std::to_array(
      R"({"name":"second","instructions":[
    {"name":"measure","locus":["QB2"],"args":{"key":"c"}}]})");
};

class DeviceJobMockTest : public DeviceIntegrationMockTest {
protected:
  IQM_QDMI_Device_Job job = nullptr;

  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(DeviceIntegrationMockTest::SetUp());

    queue_successful_initialization();

    ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

    ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
              QDMI_SUCCESS);
  }

  void TearDown() override {
    if (job != nullptr) {
      IQM_QDMI_device_job_free(job);
    }
    DeviceIntegrationMockTest::TearDown();
  }
};

class DeviceIntegrationEnvMockTest : public DeviceIntegrationMockTest {
protected:
  void SetUp() override {
    ASSERT_EQ(IQM_QDMI_device_initialize(), QDMI_SUCCESS);
    ASSERT_EQ(IQM_QDMI_device_session_alloc(&session), QDMI_SUCCESS);
  }
};

// ============================================================================
// UNIT TESTS - Basic functionality without external dependencies
// ============================================================================

TEST_F(DeviceIntegrationEnvMockTest,
       SessionInitializationUsesBaseUrlFromEnvironment) {
  const ScopedEnvVar base_url_env("IQM_BASE_URL");
  ASSERT_EQ(Set_env_var_raw("IQM_BASE_URL", "https://environment.example"), 0);
  ASSERT_STREQ(std::getenv("IQM_BASE_URL"), "https://environment.example");

  queue_successful_initialization();

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  ASSERT_FALSE(http_stub.get_urls().empty());
  EXPECT_EQ(http_stub.get_urls().front(),
            "https://environment.example/api/v1/quantum-computers");
}

TEST_F(DeviceIntegrationEnvMockTest,
       SessionInitializationPrefersCanonicalServerUrlEnvironment) {
  const ScopedEnvVar server_url_env("IQM_SERVER_URL");
  const ScopedEnvVar base_url_env("IQM_BASE_URL");
  ASSERT_EQ(Set_env_var_raw("IQM_SERVER_URL", "https://canonical.example"), 0);
  ASSERT_EQ(Set_env_var_raw("IQM_BASE_URL", "https://legacy.example"), 0);

  queue_successful_initialization();

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  ASSERT_FALSE(http_stub.get_urls().empty());
  EXPECT_EQ(http_stub.get_urls().front(),
            "https://canonical.example/api/v1/quantum-computers");
}

TEST_F(DeviceIntegrationMockTest, RemovedSelectorsDoNotOverrideFirstBackend) {
  const ScopedEnvVar id("IQM_QC_ID");
  const ScopedEnvVar alias("IQM_QC_ALIAS");
  ASSERT_EQ(Set_env_var_raw("IQM_QC_ID", "missing"), 0);
  ASSERT_EQ(Set_env_var_raw("IQM_QC_ALIAS", "other"), 0);
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_EQ(QDMIClient{session}.get_name(), "default");
}

TEST_F(DeviceIntegrationMockTest, SessionSelectsBackendFromEnvironment) {
  ASSERT_EQ(Set_env_var_raw("IQM_QUANTUM_COMPUTER", "other"), 0);
  queue_alias_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_EQ(QDMIClient{session}.get_name(), "other");
  ASSERT_EQ(http_stub.get_urls().size(), 2U);
  EXPECT_TRUE(http_stub.get_urls().front().ends_with(
      "/other/default/dynamic-quantum-architecture"));
}

TEST_F(DeviceIntegrationMockTest, ExplicitBackendOverridesEnvironment) {
  ASSERT_EQ(Set_env_var_raw("IQM_QUANTUM_COMPUTER", "missing"), 0);
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND, sizeof("other"),
                "other"),
            QDMI_SUCCESS);
  queue_alias_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_EQ(QDMIClient{session}.get_name(), "other");
  http_stub.queue_get(200, R"({"queue_length": 7})");
  size_t count = 0;
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(count),
                &count, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(count, 7U);
  EXPECT_TRUE(
      http_stub.get_urls().back().ends_with("/other/queue-availability"));
}

TEST_F(DeviceIntegrationMockTest, LegacyAvailabilityResolvesIdOnce) {
  ASSERT_EQ(Set_env_var_raw("IQM_QUANTUM_COMPUTER", "other"), 0);
  queue_alias_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  http_stub.queue_get(404);
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, R"({"healthy":true})");
  http_stub.queue_get(200, R"({"queue_length":0,"available":[{}]})");
  QDMI_Device_Status status{};
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_IDLE);
  const auto &urls = http_stub.get_urls();
  ASSERT_EQ(urls.size(), 6U);
  EXPECT_TRUE(urls[2].ends_with("/other/health"));
  EXPECT_TRUE(
      urls[4].ends_with("/01966208-f3ec-73b7-890d-100000000001/health"));
  EXPECT_TRUE(urls[5].ends_with(
      "/01966208-f3ec-73b7-890d-100000000001/queue-availability"));
}

TEST_F(DeviceIntegrationMockTest, UnknownBackendDoesNotFallBack) {
  ASSERT_EQ(Set_env_var_raw("IQM_QUANTUM_COMPUTER", "default"), 0);
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND,
                sizeof("missing"), "missing"),
            QDMI_SUCCESS);
  queue_alias_initialization(404);
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
}

TEST_F(DeviceIntegrationMockTest,
       SessionInitializationPrefersExplicitBaseUrlOverEnvironment) {
  const ScopedEnvVar server_url_env("IQM_SERVER_URL");
  const ScopedEnvVar base_url_env("IQM_BASE_URL");
  ASSERT_EQ(Set_env_var_raw("IQM_SERVER_URL", "https://canonical.example"), 0);
  ASSERT_EQ(Set_env_var_raw("IQM_BASE_URL", "https://legacy.example"), 0);

  queue_successful_initialization();

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  ASSERT_FALSE(http_stub.get_urls().empty());
  EXPECT_EQ(http_stub.get_urls().front(),
            "https://localhost/api/v1/quantum-computers");
}

TEST_F(DeviceIntegrationMockTest,
       DeviceSessionReusesConnectionPoolAfterInitialization) {
  queue_successful_initialization();

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  http_stub.queue_get(200, R"({"queue_length": 0})");
  size_t queue_length = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(queue_length),
                &queue_length, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_length, 0U);

  const auto &connection_pools = http_stub.get_connection_pools();
  ASSERT_EQ(connection_pools.size(), 5U);
  EXPECT_TRUE(std::ranges::all_of(connection_pools, [&](const auto *pool) {
    return pool == connection_pools.front();
  }));
}

TEST_F(DeviceIntegrationMockTest, DeviceConformance) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  auto &get = iqm::http::internal::Get_hooks().get;
  get = [scripted_get = get](const cpr::Url &url, const auto &...args) {
    cpr::Response response;
    response.status_code = 200;
    response.url = url;
    if (url.str().ends_with("/health")) {
      response.text = R"({"healthy":true})";
    } else if (url.str().ends_with("/queue-availability")) {
      response.text = R"({"queue_length":0,"available":[{}]})";
    } else {
      return scripted_get(url, args...);
    }
    return response;
  };

  qdmi::conformance::check_device(session, QDMI_PROGRAM_FORMAT_IQMJSON,
                                  PRX_CZ_MEASURE_QB1, MEASURE_QB2);
}

TEST_F(DeviceIntegrationMockTest, StatusSnapshotReadsEachEndpointOnce) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  size_t health_calls = 0;
  size_t queue_calls = 0;
  int queue_response = 200;
  int health_response = 200;
  std::string health = R"({"healthy":true})";
  iqm::http::internal::Get_hooks().get = [&](const cpr::Url &url,
                                             const auto &...) {
    cpr::Response response;
    response.status_code = 200;
    if (url.str().ends_with("/health")) {
      ++health_calls;
      response.status_code = health_response;
      response.text = health;
    } else if (url.str().ends_with("/queue-availability")) {
      ++queue_calls;
      response.status_code = queue_response;
      response.text = R"({"queue_length":7})";
    }
    return response;
  };

  QDMI_Device_Status_Snapshot snapshot{};
  const auto query = [&](size_t size, void *value, size_t *size_ret) {
    return IQM_QDMI_device_session_query_device_property(
        session, QDMI_DEVICE_PROPERTY_STATUSSNAPSHOT, size, value, size_ret);
  };
  size_t bytes = 0;
  ASSERT_EQ(query(0, nullptr, &bytes), QDMI_SUCCESS);
  ASSERT_EQ(bytes, sizeof(snapshot));
  EXPECT_EQ(query(bytes - 1, &snapshot, nullptr), QDMI_ERROR_INVALIDARGUMENT);
  ASSERT_EQ(query(bytes, &snapshot, nullptr), QDMI_SUCCESS);
  EXPECT_EQ(health_calls, 1U);
  EXPECT_EQ(queue_calls, 1U);
  EXPECT_EQ(snapshot.has_status, 1);
  EXPECT_EQ(snapshot.status, QDMI_DEVICE_STATUS_BUSY);
  EXPECT_EQ(snapshot.has_queue_length, 1);
  EXPECT_EQ(snapshot.queue_length, 7U);

  queue_response = 404;
  ASSERT_EQ(query(bytes, &snapshot, nullptr), QDMI_SUCCESS);
  EXPECT_EQ(snapshot.status, QDMI_DEVICE_STATUS_IDLE);
  EXPECT_EQ(snapshot.has_queue_length, 0);
  health_response = 404;
  ASSERT_EQ(query(bytes, &snapshot, nullptr), QDMI_SUCCESS);
  EXPECT_EQ(snapshot.has_status, 0);
  EXPECT_EQ(snapshot.has_queue_length, 0);
  queue_response = 200;
  ASSERT_EQ(query(bytes, &snapshot, nullptr), QDMI_SUCCESS);
  EXPECT_EQ(snapshot.has_status, 0);
  EXPECT_EQ(snapshot.has_queue_length, 1);
  EXPECT_EQ(snapshot.queue_length, 7U);

  health_response = 200;
  health = R"({"operational_status":"online"})";
  EXPECT_EQ(query(bytes, &snapshot, nullptr), QDMI_ERROR_FATAL);
  health = R"({"operational_status":"maintenance"})";
  queue_response = 403;
  EXPECT_EQ(query(bytes, &snapshot, nullptr), QDMI_ERROR_PERMISSIONDENIED);
}

TEST_F(DeviceIntegrationMockTest, QueryQueueLength) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  http_stub.queue_get(200, R"({"queue_length": 7})");
  size_t queue_length = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(queue_length),
                &queue_length, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_length, 7U);
  ASSERT_FALSE(http_stub.get_urls().empty());
  EXPECT_EQ(http_stub.get_urls().back(),
            "https://localhost/api/v1/quantum-computers/"
            "01966208-f3ec-73b7-890d-100000000000/queue-availability");
}

TEST_F(DeviceIntegrationMockTest, QueueLengthIsOptional) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  size_t queue_length = 0;
  http_stub.queue_get(404);
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(queue_length),
                &queue_length, nullptr),
            QDMI_ERROR_NOTSUPPORTED);

  http_stub.queue_get(200, R"({"queue_length": -1})");
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(queue_length),
                &queue_length, nullptr),
            QDMI_ERROR_NOTSUPPORTED);

  http_stub.queue_get(200, R"({"queue_length": "unknown"})");
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(queue_length),
                &queue_length, nullptr),
            QDMI_ERROR_NOTSUPPORTED);
}

TEST_F(DeviceIntegrationMockTest, IdleDeviceWithAnEmptyQueue) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const auto requests_before = http_stub.get_urls().size();

  http_stub.queue_get(200, R"({"healthy": true})");
  http_stub.queue_get(
      200,
      R"({"queue_length": 0, "available": [{"start": "2026-08-14T09:00:00Z", "end": "2026-08-14T17:00:00Z"}]})");

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_IDLE);

  ASSERT_EQ(http_stub.get_urls().size(), requests_before + 2);
  EXPECT_EQ(http_stub.get_urls().at(requests_before),
            "https://localhost/api/v1/quantum-computers/"
            "01966208-f3ec-73b7-890d-100000000000/health");
  EXPECT_EQ(http_stub.get_urls().back(),
            "https://localhost/api/v1/quantum-computers/"
            "01966208-f3ec-73b7-890d-100000000000/queue-availability");
}

TEST_F(DeviceIntegrationMockTest, BusyDeviceWhileJobsAreQueued) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  http_stub.queue_get(200, R"({"healthy": true})");
  http_stub.queue_get(200, R"({"queue_length": 1})");

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_BUSY);
}

TEST_F(DeviceIntegrationMockTest, ResonanceHealthAndOperationalStatus) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const auto check = [this](const char *body, QDMI_Device_Status expected) {
    http_stub.queue_get(200, body);
    if (expected == QDMI_DEVICE_STATUS_IDLE) {
      http_stub.queue_get(200, R"({"queue_length":0,"available":[]})");
    }
    QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
    ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                  session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                  nullptr),
              QDMI_SUCCESS);
    EXPECT_EQ(status, expected);
  };
  check(R"({"operational_status":"maintenance"})",
        QDMI_DEVICE_STATUS_MAINTENANCE);
  check(R"({"operational_status":"offline"})", QDMI_DEVICE_STATUS_OFFLINE);
  check(R"({"operational_status":"online","health":{"healthy":false}})",
        QDMI_DEVICE_STATUS_MAINTENANCE);
  check(R"({"operational_status":"online","health":{"healthy":true}})",
        QDMI_DEVICE_STATUS_IDLE);
}

TEST_F(DeviceIntegrationMockTest, StatusFollowsTheQueueRatherThanSubmissions) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  IQM_QDMI_Device_Job job = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
            QDMI_SUCCESS);
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id": "job-123"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  // The job this session submitted has left the queue, so the device is idle
  // again even though the job was never observed reaching a terminal status.
  http_stub.queue_get(200, R"({"healthy": true})");
  http_stub.queue_get(200, R"({"queue_length": 0})");

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_IDLE);

  IQM_QDMI_device_job_free(job);
}

TEST_F(DeviceIntegrationMockTest, UnhealthyDeviceIsUnderMaintenance) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const auto requests_before = http_stub.get_urls().size();

  http_stub.queue_get(200, R"({"healthy": false})");

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_MAINTENANCE);
  // An unhealthy device is settled without asking about its queue.
  EXPECT_EQ(http_stub.get_urls().size(), requests_before + 1);
}

TEST_F(DeviceIntegrationMockTest, DeviceWithoutAvailabilityIsUnderMaintenance) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  http_stub.queue_get(200, R"({"healthy": true})");
  http_stub.queue_get(200, R"({"queue_length": 0, "available": []})");

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_MAINTENANCE);
}

TEST_F(DeviceIntegrationMockTest, FailedProbesDoNotAdmitWork) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  const auto query = [&] {
    return IQM_QDMI_device_session_query_device_property(
        session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status, nullptr);
  };
  http_stub.queue_get(404);
  EXPECT_EQ(query(), QDMI_ERROR_NOTSUPPORTED);
  http_stub.queue_get_connection_error();
  EXPECT_EQ(query(), QDMI_ERROR_FATAL);
  http_stub.queue_get(403);
  EXPECT_EQ(query(), QDMI_ERROR_PERMISSIONDENIED);
  http_stub.queue_get(200, R"({"healthy":"yes"})");
  EXPECT_EQ(query(), QDMI_ERROR_FATAL);
  http_stub.queue_get(200, R"({"operational_status":"online"})");
  EXPECT_EQ(query(), QDMI_ERROR_FATAL);
  http_stub.queue_get(200, R"({"healthy":true})");
  http_stub.queue_get(500);
  EXPECT_EQ(query(), QDMI_ERROR_FATAL);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_OFFLINE);

  size_t count = 42;
  http_stub.queue_get(403);
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUEUELENGTH, sizeof(count),
                &count, nullptr),
            QDMI_ERROR_PERMISSIONDENIED);
  EXPECT_EQ(count, 42U);
}

TEST_F(DeviceIntegrationMockTest, QueueWithoutALengthIsNotReportedAsIdle) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  http_stub.queue_get(200, R"({"healthy": true})");
  http_stub.queue_get(200, R"({"queue_length": "unknown"})");

  QDMI_Device_Status status = QDMI_DEVICE_STATUS_OFFLINE;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_STATUS, sizeof(status), &status,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_DEVICE_STATUS_BUSY);
}

TEST_F(DeviceIntegrationMockTest, QubitCountExcludesComputationalResonators) {
  // Three qubits coupled to one computational resonator.
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, R"([
      {
        "computational_resonators": ["CR1"],
        "connectivity": [["QB1","CR1"],["QB2","CR1"],["QB3","CR1"]],
        "dut_label":"M160_W0_H01_Z99",
        "qubits":["QB1","QB2","QB3"]
      }
    ])");
  http_stub.queue_get(200, R"({
      "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
      "qubits": ["QB1", "QB2", "QB3"],
      "computational_resonators": ["CR1"],
      "gates": {
        "measure": {
          "implementations": {
            "constant": {"loci": [["QB1"], ["QB2"], ["QB3"]]}
          },
          "default_implementation": "constant",
          "override_default_implementation": {}
        }
      }
    })");
  http_stub.queue_get(200, R"({"observations": []})");

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  size_t num_qubits = 0;
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUBITSNUM, sizeof(num_qubits),
                &num_qubits, nullptr),
            QDMI_SUCCESS);
  // Three qubits, not the four sites. Before the fix this reported 4.
  EXPECT_EQ(num_qubits, 3U);

  // The site list still covers qubits and resonators alike, which is what
  // QDMI expects of it.
  size_t sites_size = 0;
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_SITES, 0, nullptr, &sites_size),
            QDMI_SUCCESS);
  EXPECT_EQ(sites_size / sizeof(IQM_QDMI_Site), 4U);

  bool fully_connected = true;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_ISFULLYCONNECTED,
                sizeof(fully_connected), &fully_connected, nullptr),
            QDMI_SUCCESS);
  EXPECT_FALSE(fully_connected);
}

TEST_F(DeviceIntegrationMockTest, QubitCountMatchesSiteCountWithoutResonators) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  size_t num_qubits = 0;
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_QUBITSNUM, sizeof(num_qubits),
                &num_qubits, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(num_qubits, 2U);

  size_t sites_size = 0;
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_SITES, 0, nullptr, &sites_size),
            QDMI_SUCCESS);
  EXPECT_EQ(sites_size / sizeof(IQM_QDMI_Site), 2U);
}

TEST_F(DeviceTest, SessionParameterValidation) {
  // Test setting valid parameters
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BASEURL, 6, "value"),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_TOKEN, 6, "value"),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_AUTHFILE, 6, "value"),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_AUTHURL, 6, "value"),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_USERNAME, 6, "value"),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_PASSWORD, 6, "value"),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM1, 6, "value"),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM2, 6, "value"),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND, 0, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND, 1, ""),
            QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND, 5, "other"),
            QDMI_ERROR_INVALIDARGUMENT);
  const uint64_t timeout_milliseconds = 1'234;
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT,
                sizeof(timeout_milliseconds), &timeout_milliseconds),
            QDMI_SUCCESS);
  const auto maximum_timeout = static_cast<uint64_t>(
      std::numeric_limits<decltype(cpr::Timeout{0}.Milliseconds())>::max());
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT,
                sizeof(maximum_timeout), &maximum_timeout),
            QDMI_SUCCESS);
}

TEST_F(DeviceTest, SessionParameterUnsupportedParameters) {
  // Test unsupported custom parameters
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4, 6, "value"),
            QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM5, 6, "value"),
            QDMI_ERROR_NOTSUPPORTED);
}

TEST_F(DeviceTest, SessionParameterNullValueSupport) {
  // Test parameter support checking with null values
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_TOKEN, 0, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_AUTHFILE, 0, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(
      IQM_QDMI_device_session_set_parameter(
          session, QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT, 0, nullptr),
      QDMI_SUCCESS);
}

TEST_F(DeviceTest, SessionRequestTimeoutRejectsInvalidValues) {
  const uint64_t zero_timeout = 0;
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT,
                sizeof(zero_timeout), &zero_timeout),
            QDMI_ERROR_INVALIDARGUMENT);
  const uint32_t wrong_size = 10;
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT,
                sizeof(wrong_size), &wrong_size),
            QDMI_ERROR_INVALIDARGUMENT);
}

TEST_F(DeviceTest, SessionInitializationWithoutParameters) {
  // Test initialization without setting required parameters
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
}

TEST_F(DeviceIntegrationMockTest, QdmiClientSessionAndOperations) {
  IQM_QDMI_device_session_free(session);
  session = nullptr;
  queue_successful_initialization();
  session = QDMIClient::get_iqm_session("https://localhost", "test-token",
                                        std::nullopt,
                                        "01966208-f3ec-73b7-890d-100000000000");

  const QDMIClient client{session};
  EXPECT_EQ(client.get_name(), "default");
  EXPECT_TRUE(
      std::ranges::is_permutation(client.get_supported_program_formats(),
                                  std::array{QDMI_PROGRAM_FORMAT_QIRBASESTRING,
                                             QDMI_PROGRAM_FORMAT_IQMJSON}));
  ASSERT_FALSE(http_stub.get_bearer_tokens().empty());
  ASSERT_TRUE(http_stub.get_bearer_tokens().front().has_value());
  EXPECT_STREQ(http_stub.get_bearer_tokens().front()->GetToken(), "test-token");
  const auto operations = client.get_operation_map();
  for (const auto *name : {"cz", "measure", "prx"}) {
    ASSERT_TRUE(operations.contains(name));
    EXPECT_EQ(client.get_operation_name(operations.at(name)), name);
  }
}

TEST_F(DeviceJobMockTest, QdmiClientSubmissionErrorsAndOwnership) {
  const QDMIClient client{session};
  EXPECT_THROW(IQM_QDMI_device_job_free(client.submit_job(
                   PRX_CZ_MEASURE_QB1.data(), QDMI_PROGRAM_FORMAT_MAX)),
               std::invalid_argument);

  http_stub.queue_post(403);
  EXPECT_THROW(IQM_QDMI_device_job_free(client.submit_job(
                   PRX_CZ_MEASURE_QB1.data(), QDMI_PROGRAM_FORMAT_IQMJSON)),
               std::runtime_error);

  IQM_QDMI_device_job_free(job);
  job = nullptr;
  http_stub.queue_post(201, R"({"id":"helper-job"})");
  job =
      client.submit_job(PRX_CZ_MEASURE_QB1.data(), QDMI_PROGRAM_FORMAT_IQMJSON,
                        3, R"({"dd_mode":"enabled"})");
  EXPECT_EQ(QDMIClient::get_job_id(job), "helper-job");
  ASSERT_FALSE(http_stub.post_bodies().empty());
  const auto request = nlohmann::json::parse(http_stub.post_bodies().back());
  EXPECT_EQ(request.at("circuits").size(), 1U);
  EXPECT_EQ(request.at("shots"), 3U);
  EXPECT_EQ(request.at("dd_mode"), "enabled");
}

TEST_F(DeviceJobMockTest, JobRetrievalValidatesArguments) {
  IQM_QDMI_Device_Job retrieved_job = job;
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                nullptr, "job-123", &retrieved_job),
            QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(retrieved_job, job);
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(session, nullptr,
                                                              &retrieved_job),
            QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(retrieved_job, job);
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(session, "",
                                                              &retrieved_job),
            QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(retrieved_job, job);
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", nullptr),
            QDMI_ERROR_INVALIDARGUMENT);
}

TEST_F(DeviceTest, JobRetrievalRequiresInitializedSession) {
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_BADSTATE);
  EXPECT_EQ(retrieved_job, nullptr);
}

// ============================================================================
// INTEGRATION MOCK TESTS - Full lifecycle with mocked dependencies
// ============================================================================

TEST_F(DeviceJobMockTest, MissingTimelineDependsOnJobState) {
  const auto query = [this] {
    return IQM_QDMI_device_job_query_property(
        job, IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE, 0, nullptr, nullptr);
  };
  EXPECT_EQ(query(), QDMI_ERROR_BADSTATE);
  http_stub.queue_post(200, R"({"id":"job-123"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  EXPECT_EQ(query(), QDMI_ERROR_NOTSUPPORTED);
  http_stub.queue_get(200, R"({"status":"ready"})");
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);
  EXPECT_EQ(query(), QDMI_ERROR_NOTSUPPORTED);
}

TEST_F(DeviceJobMockTest, TimelineUsesLatestServerSnapshotWithoutPolling) {
  constexpr auto property = IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE;
  http_stub.queue_post(200, R"({"id":"job-123","timeline":[]})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  const auto requests = http_stub.get_urls().size();
  size_t size = 0;
  ASSERT_EQ(
      IQM_QDMI_device_job_query_property(job, property, 0, nullptr, &size),
      QDMI_SUCCESS);
  EXPECT_EQ(size, sizeof("[]"));

  const auto events = nlohmann::json::parse(
      R"([{"status":"running","source":"a"},{"status":"running","source":"b"}])");
  http_stub.queue_get(200, R"({"status":"running","timeline":)" +
                               events.dump() + "}");
  QDMI_Job_Status status{};
  ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  http_stub.queue_get(200, R"({"status":"ready","timeline":null})");
  ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  ASSERT_EQ(
      IQM_QDMI_device_job_query_property(job, property, 0, nullptr, &size),
      QDMI_SUCCESS);
  std::string buffer(size, 'x');
  EXPECT_EQ(IQM_QDMI_device_job_query_property(job, property, size - 1,
                                               buffer.data(), nullptr),
            QDMI_ERROR_INVALIDARGUMENT);
  ASSERT_EQ(IQM_QDMI_device_job_query_property(job, property, size,
                                               buffer.data(), nullptr),
            QDMI_SUCCESS);
  ASSERT_EQ(buffer.back(), '\0');
  EXPECT_EQ(nlohmann::json::parse(buffer.c_str()), events);
  EXPECT_EQ(http_stub.get_urls().size(), requests + 2);
}

TEST_F(DeviceJobMockTest, CircuitCompilationMetadataDoesNotPoll) {
  constexpr auto property = IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID;
  constexpr auto errors = IQM_QDMI_DEVICE_JOB_PROPERTY_ERROR_MESSAGES;
  EXPECT_EQ(
      IQM_QDMI_device_job_query_property(job, errors, 0, nullptr, nullptr),
      QDMI_ERROR_NOTSUPPORTED);
  http_stub.queue_post(200, R"({"id":"job-123"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  std::array<char, 37> id{};
  EXPECT_EQ(IQM_QDMI_device_job_query_property(job, property, id.size(),
                                               id.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(id.data(), "f0fb4be5-e913-4a04-8c94-18d1bd842def");
  http_stub.queue_get(200, R"({"status":"compiled","compilation":{
    "calibration_set_id":"acefa3ca-57bd-4caa-a33e-9672d6e5eb63"}})");
  QDMI_Job_Status status{};
  ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  http_stub.queue_get(200, R"({"status":"failed","compilation":null,
    "errors":[{"message":"first"},{"message":"second\nline"},{}]})");
  ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_JOB_STATUS_FAILED);
  const auto requests = http_stub.get_urls().size();
  EXPECT_EQ(IQM_QDMI_device_job_query_property(job, property, id.size(),
                                               id.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(id.data(), "acefa3ca-57bd-4caa-a33e-9672d6e5eb63");
  size_t size = 0;
  ASSERT_EQ(IQM_QDMI_device_job_query_property(job, errors, 0, nullptr, &size),
            QDMI_SUCCESS);
  std::string buffer(size, 'x');
  EXPECT_EQ(IQM_QDMI_device_job_query_property(job, errors, size - 1,
                                               buffer.data(), nullptr),
            QDMI_ERROR_INVALIDARGUMENT);
  ASSERT_EQ(IQM_QDMI_device_job_query_property(job, errors, size, buffer.data(),
                                               nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(nlohmann::json::parse(buffer.c_str()),
            nlohmann::json::array({"first", "second\nline"}));
  EXPECT_EQ(http_stub.get_urls().size(), requests);
}

TEST_F(DeviceJobMockTest, RetrieveExistingJobById) {
  const std::string job_status_response =
      R"({"id": "job-123", "status": "ready", "type": "circuit", "timeline":[], "compilation":{"calibration_set_id":"acefa3ca-57bd-4caa-a33e-9672d6e5eb63"}, "errors":[]})";
  http_stub.queue_get(200, job_status_response);

  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  size_t id_size = 0;
  ASSERT_EQ(IQM_QDMI_device_job_query_property(retrieved_job,
                                               QDMI_DEVICE_JOB_PROPERTY_ID, 0,
                                               nullptr, &id_size),
            QDMI_SUCCESS);
  std::string id(id_size, '\0');
  ASSERT_EQ(IQM_QDMI_device_job_query_property(retrieved_job,
                                               QDMI_DEVICE_JOB_PROPERTY_ID,
                                               id.size(), id.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(id.c_str(), "job-123");

  size_t timeline_size = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE, 0,
                nullptr, &timeline_size),
            QDMI_SUCCESS);
  EXPECT_EQ(timeline_size, sizeof("[]"));

  std::array<char, 37> compilation_id{};
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID,
                compilation_id.size(), compilation_id.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(compilation_id.data(), "acefa3ca-57bd-4caa-a33e-9672d6e5eb63");
  size_t errors_size = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, IQM_QDMI_DEVICE_JOB_PROPERTY_ERROR_MESSAGES, 0,
                nullptr, &errors_size),
            QDMI_SUCCESS);
  EXPECT_EQ(errors_size, sizeof("[]"));

  QDMI_Program_Format program_format = QDMI_PROGRAM_FORMAT_IQMJSON;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, QDMI_DEVICE_JOB_PROPERTY_PROGRAMFORMAT,
                sizeof(program_format), &program_format, nullptr),
            QDMI_SUCCESS);

  EXPECT_EQ(IQM_QDMI_device_job_set_parameter(
                retrieved_job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, 0, nullptr),
            QDMI_ERROR_BADSTATE);
  EXPECT_EQ(IQM_QDMI_device_job_submit(retrieved_job), QDMI_ERROR_BADSTATE);

  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_JOB_STATUS_DONE);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, RetrievedQueuedJobReportsFreshQueuePosition) {
  http_stub.queue_get(
      200,
      R"({"id":"job-123","status":"waiting","type":"circuit","queue_position":9})");

  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  size_t size = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID,
                0, nullptr, &size),
            QDMI_ERROR_NOTSUPPORTED);
  http_stub.queue_get(
      200,
      R"({"id":"job-123","status":"waiting","type":"circuit","queue_position":4})");
  size_t queue_position = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_position, 4U);

  const auto &get_urls = http_stub.get_urls();
  ASSERT_GE(get_urls.size(), 2U);
  EXPECT_EQ(get_urls[get_urls.size() - 3],
            "https://localhost/api/v1/jobs/job-123");
  EXPECT_EQ(get_urls.back(), "https://localhost/api/v1/jobs/job-123");
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, RetrieveExistingJobRestoresRemoteStatus) {
  constexpr std::array status_cases{
      std::pair{"received", QDMI_JOB_STATUS_SUBMITTED},
      std::pair{"queued", QDMI_JOB_STATUS_QUEUED},
      std::pair{"aborted", QDMI_JOB_STATUS_CANCELED},
      std::pair{"failed", QDMI_JOB_STATUS_FAILED},
  };

  for (const auto &[native_status, qdmi_status] : status_cases) {
    const auto response = std::string{R"({"id":"job-123","status":")"} +
                          native_status + R"(","type":"circuit"})";
    http_stub.queue_get(200, response);
    IQM_QDMI_Device_Job retrieved_job = nullptr;
    http_stub.queue_get(
        200,
        R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
    ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                  session, "job-123", &retrieved_job),
              QDMI_SUCCESS);

    if (qdmi_status == QDMI_JOB_STATUS_SUBMITTED ||
        qdmi_status == QDMI_JOB_STATUS_QUEUED) {
      http_stub.queue_get(200, response);
    }
    QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
    ASSERT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
    EXPECT_EQ(status, qdmi_status);

    if (qdmi_status == QDMI_JOB_STATUS_SUBMITTED) {
      http_stub.queue_get(
          200, R"({"id":"job-123","status":"unknown","type":"circuit"})");
      EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status),
                QDMI_ERROR_FATAL);
    }
    IQM_QDMI_device_job_free(retrieved_job);
  }

  http_stub.queue_get(
      200, R"({"id":"job-123","status":"unknown","type":"circuit"})");
  IQM_QDMI_Device_Job retrieved_job = job;
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(retrieved_job, nullptr);
}

TEST_F(DeviceJobMockTest, RetrieveExistingJobPropagatesAccessErrors) {
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(404, R"({"message": "Job not found"})");
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "unknown", &retrieved_job),
            QDMI_ERROR_NOTFOUND);

  http_stub.queue_get(403, R"({"message": "Access denied"})");
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "private", &retrieved_job),
            QDMI_ERROR_PERMISSIONDENIED);
}

TEST_F(DeviceJobMockTest, RetrieveExistingJobRejectsMalformedResponses) {
  IQM_QDMI_Device_Job retrieved_job = job;
  http_stub.queue_get(200, "invalid json");
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(retrieved_job, nullptr);

  retrieved_job = job;
  http_stub.queue_get(200, R"({"id": "job-123", "type": "circuit"})");
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(retrieved_job, nullptr);
}

TEST_F(DeviceJobMockTest, RetrieveExistingJobContainsBoundaryExceptions) {
  IQM_QDMI_Device_Job retrieved_job = job;
  auto &get_hook = iqm::http::internal::Get_hooks().get;

  get_hook = [](const auto &, const auto &, const auto &, const auto &,
                const auto) -> cpr::Response {
    throw iqm::ClientAuthenticationError{"expired token"};
  };
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_PERMISSIONDENIED);
  EXPECT_EQ(retrieved_job, nullptr);

  retrieved_job = job;
  get_hook = [](const auto &, const auto &, const auto &, const auto &,
                const auto) -> cpr::Response { throw std::bad_alloc{}; };
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_OUTOFMEM);
  EXPECT_EQ(retrieved_job, nullptr);

  retrieved_job = job;
  get_hook = [](const auto &, const auto &, const auto &, const auto &,
                const auto) -> cpr::Response {
    throw std::runtime_error{"transport hook failed"};
  };
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(retrieved_job, nullptr);

  retrieved_job = job;
  get_hook = [](const auto &, const auto &, const auto &, const auto &,
                const auto) -> cpr::Response {
    // Exercise the C ABI's catch-all handler for non-standard exceptions.
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
    throw 42;
  };
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(retrieved_job, nullptr);
}

TEST_F(DeviceJobMockTest, RetrieveExistingJobRejectsUnsupportedJobTypes) {
  http_stub.queue_get(
      200,
      R"({"id": "calibration-123", "status": "ready", "type": "calibration"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  EXPECT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "calibration-123", &retrieved_job),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(retrieved_job, nullptr);
}

TEST_F(DeviceJobMockTest, RetrievedJobPreservesPermissionFailures) {
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  http_stub.queue_get(403, R"({"message": "Access denied"})");
  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status),
            QDMI_ERROR_PERMISSIONDENIED);

  http_stub.queue_post(403, R"({"message": "Access denied"})");
  EXPECT_EQ(IQM_QDMI_device_job_cancel(retrieved_job),
            QDMI_ERROR_PERMISSIONDENIED);

  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_JOB_STATUS_RUNNING);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, JobCheckPreservesStatusOnTransportFailure) {
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  http_stub.queue_get_connection_error();
  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status),
            QDMI_ERROR_FATAL);

  // An unreachable server says nothing about the job, so the next check has to
  // query the server again instead of short-circuiting on a terminal status.
  const auto requests_before_recheck = http_stub.get_urls().size();
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().size(), requests_before_recheck + 1);
  EXPECT_EQ(status, QDMI_JOB_STATUS_RUNNING);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, JobCheckPreservesStatusOnServerError) {
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "queued", "type": "circuit"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  http_stub.queue_get(502, R"({"message": "Bad gateway"})");
  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status),
            QDMI_ERROR_FATAL);

  const auto requests_before_recheck = http_stub.get_urls().size();
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "queued", "type": "circuit"})");
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().size(), requests_before_recheck + 1);
  EXPECT_EQ(status, QDMI_JOB_STATUS_QUEUED);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, CancelingAJobThatAlreadyFinishedIsAnInvalidArgument) {
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  // The server refuses to cancel a job that has already reached a terminal
  // status. The HTTP 403 it answers with is also what an authorization failure
  // looks like, so the error code is what tells them apart.
  http_stub.queue_post(403, R"({"error_code": "illegal_job_status",
                                "message": "Illegal job status"})");
  EXPECT_EQ(IQM_QDMI_device_job_cancel(retrieved_job),
            QDMI_ERROR_INVALIDARGUMENT);

  // The same refusal, reported through the errors array the API also uses.
  http_stub.queue_post(403, R"({"errors": [{"error_code": "illegal_job_status",
                                            "message": "Illegal job status"}]})");
  EXPECT_EQ(IQM_QDMI_device_job_cancel(retrieved_job),
            QDMI_ERROR_INVALIDARGUMENT);

  // The refusal does not say which terminal status the job reached, so the job
  // stays observable and the next check is what learns it.
  const auto requests_before_recheck = http_stub.get_urls().size();
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "completed", "type": "circuit"})");
  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().size(), requests_before_recheck + 1);
  EXPECT_EQ(status, QDMI_JOB_STATUS_DONE);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest,
       CancelRefusalWithAnUnreadableBodyKeepsItsHttpMapping) {
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  // Reading the error code must not change what a refusal means when there is
  // no error code to read. A body that is not JSON at all keeps the mapping the
  // HTTP status code alone would have produced.
  http_stub.queue_post(403, "<html>Forbidden</html>");
  EXPECT_EQ(IQM_QDMI_device_job_cancel(retrieved_job),
            QDMI_ERROR_PERMISSIONDENIED);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, JobCancelPreservesStatusOnServerError) {
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  http_stub.queue_get(
      200,
      R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "job-123", &retrieved_job),
            QDMI_SUCCESS);

  http_stub.queue_post(503, R"({"message": "Service unavailable"})");
  EXPECT_EQ(IQM_QDMI_device_job_cancel(retrieved_job), QDMI_ERROR_FATAL);

  // The cancellation request never reached the server, so the job is still
  // whatever it was before and must remain observable.
  const auto requests_before_recheck = http_stub.get_urls().size();
  http_stub.queue_get(
      200, R"({"id": "job-123", "status": "running", "type": "circuit"})");
  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().size(), requests_before_recheck + 1);
  EXPECT_EQ(status, QDMI_JOB_STATUS_RUNNING);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, DistinctJobsCanWaitOnTheSameSession) {
  IQM_QDMI_Device_Job other = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &other),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"first"})")
      .queue_post(200, R"({"id":"second"})");
  for (auto *handle : {job, other}) {
    ASSERT_EQ(Set_program(handle, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
    ASSERT_EQ(IQM_QDMI_device_job_submit(handle), QDMI_SUCCESS);
  }

  // Keep the first long poll open until the second request arrives.
  const auto caller = std::this_thread::get_id();
  std::promise<const cpr::ConnectionPool *> first;
  std::promise<void> release;
  auto started = first.get_future();
  auto resume = release.get_future();
  iqm::http::internal::Get_hooks().get =
      [&](const auto &, const auto &, const auto &pool, const auto &, auto) {
        if (std::this_thread::get_id() != caller) {
          first.set_value(&pool);
          EXPECT_EQ(resume.wait_for(std::chrono::seconds{5}),
                    std::future_status::ready);
        } else {
          EXPECT_NE(started.get(), &pool);
          release.set_value();
        }
        cpr::Response response;
        response.status_code = 200;
        response.text = R"({"status":"ready"})";
        return response;
      };
  auto waiting = std::async(
      std::launch::async, [this] { return IQM_QDMI_device_job_wait(job, 10); });
  ASSERT_EQ(started.wait_for(std::chrono::seconds{5}),
            std::future_status::ready);
  EXPECT_EQ(IQM_QDMI_device_job_wait(other, 10), QDMI_SUCCESS);
  EXPECT_EQ(waiting.get(), QDMI_SUCCESS);
  IQM_QDMI_device_job_free(other);
}

TEST_F(DeviceJobMockTest, JobWaitRenewsExpiredLongPollWithinDeadline) {
  http_stub.queue_post(200, R"({"id":"job-wait"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  // A server timeout is not a QDMI timeout. Sleeping here would consume
  // the entire remaining wait budget.
  http_stub
      .queue_get(200, R"({"status":"waiting"})",
                 {{"iqm-long-poll-timed-out", "true"}})
      .queue_get(200, R"({"status":"completed"})");
  const auto first = http_stub.get_urls().size();
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 1), QDMI_SUCCESS);
  ASSERT_EQ(http_stub.get_urls().size(), first + 2);
  EXPECT_EQ(http_stub.get_urls().at(first),
            "https://localhost/api/v1/jobs/"
            "job-wait?wait_until_terminal=true&timeout_seconds=1");
  EXPECT_EQ(http_stub.get_urls().back(), http_stub.get_urls().at(first));
}

TEST_F(DeviceJobMockTest, JobWaitFallsBackWhenServerIgnoresLongPoll) {
  http_stub.queue_post(200, R"({"id":"job-legacy"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  http_stub.queue_get(200, R"({"status":"running"})")
      .queue_get(200, R"({"status":"ready"})");
  const auto first = http_stub.get_urls().size();
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().at(first),
            "https://localhost/api/v1/jobs/"
            "job-legacy?wait_until_terminal=true&timeout_seconds=10");
  EXPECT_EQ(http_stub.get_urls().back(),
            "https://localhost/api/v1/jobs/job-legacy");
}

TEST_F(DeviceJobMockTest,
       JobWaitRemainsRetryableAfterTransportFailureAndTimeout) {
  http_stub.queue_post(200, R"({"id": "job-flaky"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  http_stub.queue_get_connection_error();
  EXPECT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_ERROR_FATAL);

  const auto requests_before_timeout = http_stub.get_urls().size();
  http_stub.queue_get(200, R"({"status": "running"})");
  EXPECT_EQ(IQM_QDMI_device_job_wait(job, 1), QDMI_ERROR_TIMEOUT);
  EXPECT_EQ(http_stub.get_urls().size(), requests_before_timeout + 1);

  // Waiting again has to resume polling the still-running job.
  const auto requests_before_second_wait = http_stub.get_urls().size();
  http_stub.queue_get(200, R"({"status": "ready"})");
  EXPECT_EQ(IQM_QDMI_device_job_wait(job, 1), QDMI_SUCCESS);
  EXPECT_GT(http_stub.get_timeouts().back().count(), 0);
  EXPECT_LE(http_stub.get_timeouts().back(), std::chrono::seconds{1});
  EXPECT_EQ(http_stub.get_urls().size(), requests_before_second_wait + 1);

  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  EXPECT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_JOB_STATUS_DONE);
}

TEST_F(DeviceJobMockTest, HistogramKeysOfDifferingLength) {
  http_stub.queue_post(200, R"({"id": "job-123"})");
  http_stub.queue_get(200, R"({"status": "ready"})");
  // The keys are stored in a std::map, which orders the shorter one first, so
  // sizing the buffer from the first key under-counts what the writes need.
  http_stub.queue_get(
      200, R"([{"measurement_keys": ["m"], "counts": {"00": 5, "111": 3}}])");

  constexpr auto program = "legacy QIR";
  const void *data = program;
  const size_t size = strlen(program) + 1;
  ASSERT_EQ(IQM_QDMI_device_job_set_programs(
                job, QDMI_PROGRAM_FORMAT_QIRBASESTRING, 1, &size, &data),
            QDMI_SUCCESS);
  constexpr size_t shots = 8;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  size_t hist_keys_size = 0;
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                            0, nullptr, &hist_keys_size),
            QDMI_SUCCESS);
  // "00" + ',' + "111" + '\0'
  EXPECT_EQ(hist_keys_size, 7U);

  // Allocate exactly what the API asked for.
  std::vector<char> hist_keys(hist_keys_size);
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                            hist_keys_size, hist_keys.data(),
                                            nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(hist_keys.data(), "00,111");
}

TEST_F(DeviceJobMockTest, SubmissionUsesServerDefaultsWhenOptionsUnset) {
  http_stub.queue_post(200, R"({"id":"defaults-job"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(http_stub.post_bodies().size(), 1U);
  const auto request = nlohmann::json::parse(http_stub.post_bodies().front());
  EXPECT_EQ(request.size(), 3U);
  EXPECT_TRUE(request.at("circuits").is_array());
  EXPECT_EQ(request.at("shots"), 1);
  EXPECT_TRUE(request.contains("calibration_set_id"));
}

#if GTEST_HAS_DEATH_TEST
/// Drives the mocked job fixture by hand, so that tracing can be switched on
/// before the fixture makes its first device call.
class TracedJobRun : public DeviceJobMockTest {
  void TestBody() override {
    // Read the trace while it is still open: only flushed records are there.
    const auto read_events = [this] {
      nlohmann::json attempt;
      std::vector<std::string> events;
      std::ifstream input(std::getenv("QDMI_STUDY_TRACE"));
      for (std::string line; std::getline(input, line);) {
        const auto record = nlohmann::json::parse(line, nullptr, false);
        EXPECT_TRUE(record.is_object()) << line;
        const auto &event = events.emplace_back(record.value("event", ""));
        if (event.starts_with("fetch_") || event == "session_init") {
          EXPECT_EQ(record.at("session"), iqm_study_trace::Handle(session));
        }
        if (event == "http_attempt") {
          attempt = record;
        } else if (event == "http_transfer") {
          EXPECT_EQ(record.at("thread"), attempt.at("thread"));
          EXPECT_EQ(record.at("attempt_start_ns"), attempt.at("start_ns"));
          EXPECT_GE(record.at("start_ns"), attempt.at("end_ns"));
          EXPECT_EQ(record.at("server_date"), "");
        }
      }
      return events;
    };

    http_stub.queue_post(200, R"({"id":"flushed-job"})");
    ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
    ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
    auto events = read_events();
    EXPECT_EQ(std::ranges::count(events, "accepted"), 1);
    // Discovery, two architectures, calibration metrics and submission.
    EXPECT_EQ(std::ranges::count(events, "http_transfer"), 5);
    EXPECT_EQ(std::ranges::count(events, "fetch_architectures"), 1);
    // The flush follows the outermost span of the call.
    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events.back(), "job_submit");

    QDMI_Job_Status status{};
    http_stub.queue_get(200, R"({"status":"queued"})");
    ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
    EXPECT_EQ(read_events(), events) << "a pending poll must not flush";

    http_stub.queue_get(200, R"({"status":"completed"})");
    ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
    events = read_events();
    EXPECT_EQ(std::ranges::count(events, "provider_timing"), 1);
    EXPECT_EQ(events.back(), "job_check");

    http_stub.queue_get(
        200, R"([{"measurement_keys":["meas_2_0_0"],"counts":{"0":1}}])");
    size_t size = 0;
    ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                              0, nullptr, &size),
              QDMI_SUCCESS);
    std::vector<char> keys(size);
    ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                              size, keys.data(), nullptr),
              QDMI_SUCCESS);
    IQM_QDMI_device_job_free(std::exchange(job, nullptr));
    events = read_events();
    EXPECT_EQ(std::ranges::count(events, "job_get_results"), 2);
    EXPECT_EQ(std::ranges::count(events, "decode_result_artifact"), 1);
    EXPECT_EQ(events.back(), "job_free");
  }

public:
  void run() {
    SetUp();
    if (!HasFatalFailure()) {
      TestBody();
    }
    TearDown();
  }
};

TEST(StudyTraceDeathTest, KeepsAcceptedAndTerminalRecordsBeforeExit) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  ASSERT_EXIT(
      {
        const auto path =
            std::filesystem::temp_directory_path() /
            ("iqm-flush-" + std::to_string(iqm_study_trace::Now()));
        Set_env_var_raw("QDMI_STUDY_TRACE", path.string().c_str());
        TracedJobRun run;
        run.run();
        std::fclose(iqm_study_trace::Stream());
        std::filesystem::remove(path);
        std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
      },
      ::testing::ExitedWithCode(0), "");
}
#endif

TEST_F(DeviceJobMockTest, MultiProgramResultsPreserveInputOrderAndRetrieval) {
  const auto wire_path = std::filesystem::temp_directory_path() /
                         ("iqm-wire-" + std::to_string(iqm_study_trace::Now()));
  const ScopedEnvVar capture_wire("QDMI_STUDY_WIRE_PROGRAMS");
  Set_env_var_raw("QDMI_STUDY_WIRE_PROGRAMS", wire_path.string().c_str());
  constexpr auto format = QDMI_PROGRAM_FORMAT_IQMJSON;
  constexpr auto first = R"({"name":"first","instructions":[
    {"name":"measure","locus":["QB2"],"args":{"key":"b"}},
    {"name":"measure","locus":["QB1"],"args":{"key":"a"}}]})";
  const std::array<const void *, 2> programs{
      first,
      MEASURE_QB2.data(),
  };
  const std::array sizes{
      strlen(first) + 1,
      MEASURE_QB2.size(),
  };
  ASSERT_EQ(IQM_QDMI_device_job_set_programs(job, format, programs.size(),
                                             sizes.data(), programs.data()),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_TRUE(http_stub.post_bodies().empty());
  constexpr size_t shots = 3;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"multi-job"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(http_stub.post_bodies().size(), 1U);
  const auto request = nlohmann::json::parse(http_stub.post_bodies().front());
  ASSERT_EQ(request.at("circuits").size(), 2U);
  EXPECT_EQ(request.at("circuits").at(0).at("name"), "first");
  EXPECT_EQ(request.at("circuits").at(1).at("name"), "second");
  EXPECT_EQ(request.at("shots"), shots);
  std::ifstream input(wire_path);
  std::string line;
  ASSERT_TRUE(std::getline(input, line));
  EXPECT_EQ(line, http_stub.post_bodies().front());
  EXPECT_FALSE(std::getline(input, line));
  input.close();
  std::filesystem::remove(wire_path);

  http_stub.queue_get(200, R"({"type":"circuit","status":"waiting"})");
  http_stub.queue_get(200, request.dump());
  IQM_QDMI_Device_Job retrieved_job = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                session, "multi-job", &retrieved_job),
            QDMI_SUCCESS);
  ASSERT_FALSE(http_stub.get_urls().empty());
  EXPECT_TRUE(http_stub.get_urls().back().ends_with("/multi-job/payload"));
  size_t num_programs = 0;
  ASSERT_EQ(IQM_QDMI_device_job_query_property(
                retrieved_job, QDMI_DEVICE_JOB_PROPERTY_PROGRAMSNUM,
                sizeof(num_programs), &num_programs, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(num_programs, 2U);
  QDMI_Job_Status program_status{};
  EXPECT_EQ(
      IQM_QDMI_device_job_get_program_status(retrieved_job, 0, &program_status),
      QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_job_get_program_status(retrieved_job, 0, nullptr),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(
      IQM_QDMI_device_job_get_program(retrieved_job, 1, 0, nullptr, nullptr),
      QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_job_get_results(
                retrieved_job, 0, QDMI_JOB_RESULT_SHOTS, 0, nullptr, nullptr),
            QDMI_ERROR_BADSTATE);
  EXPECT_EQ(IQM_QDMI_device_job_get_results(
                retrieved_job, 2, QDMI_JOB_RESULT_SHOTS, 0, nullptr, nullptr),
            QDMI_ERROR_OUTOFRANGE);
  http_stub.queue_get(200, R"({"status":"ready"})");
  ASSERT_EQ(IQM_QDMI_device_job_wait(retrieved_job, 0), QDMI_SUCCESS);
  const auto gets_before_results = http_stub.get_urls().size();
  http_stub.queue_get(200, R"([
    {"measurement_keys":["b","a"],"counts":{"01":2,"10":1}},
    {"measurement_keys":["c"],"counts":{"1":2}}
  ])");
  http_stub.queue_get(200, R"([
    {"a":[[1],[0],[1]],"b":[[0],[1],[0]]},
    {"c":[[1],[1]]}
  ])");
  for (const auto index : {1U, 0U}) {
    size_t size = 0;
    ASSERT_EQ(IQM_QDMI_device_job_get_results(retrieved_job, index,
                                              QDMI_JOB_RESULT_SHOTS, 0, nullptr,
                                              &size),
              QDMI_SUCCESS);
    std::string samples(size, '\0');
    ASSERT_EQ(IQM_QDMI_device_job_get_results(
                  retrieved_job, index, QDMI_JOB_RESULT_SHOTS, samples.size(),
                  samples.data(), nullptr),
              QDMI_SUCCESS);
    EXPECT_STREQ(samples.c_str(), index == 0 ? "10,01,10" : "1,1");
    ASSERT_EQ(IQM_QDMI_device_job_get_results(retrieved_job, index,
                                              QDMI_JOB_RESULT_HIST_KEYS, 0,
                                              nullptr, &size),
              QDMI_SUCCESS);
    std::string keys(size, '\0');
    ASSERT_EQ(IQM_QDMI_device_job_get_results(
                  retrieved_job, index, QDMI_JOB_RESULT_HIST_KEYS, keys.size(),
                  keys.data(), nullptr),
              QDMI_SUCCESS);
    EXPECT_STREQ(keys.c_str(), index == 0 ? "01,10" : "1");
    std::array<size_t, 2> counts{};
    ASSERT_EQ(IQM_QDMI_device_job_get_results(
                  retrieved_job, index, QDMI_JOB_RESULT_HIST_VALUES,
                  sizeof(counts), counts.data(), &size),
              QDMI_SUCCESS);
    EXPECT_EQ(size, index == 0 ? sizeof(counts) : sizeof(counts[0]));
    EXPECT_EQ(counts[0], index == 0 ? 1U : 2U);
    if (index == 0) {
      EXPECT_EQ(counts[1], 2U);
    }
  }
  EXPECT_EQ(http_stub.get_urls().size(), gets_before_results + 2);
  IQM_QDMI_device_job_free(retrieved_job);
}

TEST_F(DeviceJobMockTest, RunRequestOptionsReplaceAtomically) {
  constexpr auto initial = R"({"active_reset_cycles":2})";
  constexpr auto options =
      R"({"use_timeslot":true,"heralding_mode":"none","dd_mode":"enabled","qubit_mapping":[{"logical_name":"alice","physical_name":"QB1"}],"future_server_field":{"nested":[1,true]}})";
  for (const auto *value : {initial, options}) {
    ASSERT_EQ(
        IQM_QDMI_device_job_set_parameter(
            job, QDMI_DEVICE_JOB_PARAMETER_CUSTOM1, strlen(value) + 1, value),
        QDMI_SUCCESS);
  }
  const std::vector<std::string> invalid_options = {
      std::string{"{}\0junk", 7},
      "[1]",
      "{invalid",
      R"({"circuits":[]})",
      R"({"shots":2})",
      R"({"calibration_set_id":null})",
      R"({"duration":1e400})",
      R"({"use_timeslot":"true"})",
  };
  for (const auto &invalid : invalid_options) {
    EXPECT_EQ(IQM_QDMI_device_job_set_parameter(
                  job, QDMI_DEVICE_JOB_PARAMETER_CUSTOM1, invalid.size() + 1,
                  invalid.c_str()),
              QDMI_ERROR_INVALIDARGUMENT)
        << invalid;
  }
  constexpr auto unterminated = std::to_array<char>({'{', '}'});
  EXPECT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_CUSTOM1, unterminated.size(),
                unterminated.data()),
            QDMI_ERROR_INVALIDARGUMENT);
  constexpr auto heralded = R"({"heralding_mode":"zeros"})";
  EXPECT_EQ(IQM_QDMI_device_job_set_parameter(job,
                                              QDMI_DEVICE_JOB_PARAMETER_CUSTOM1,
                                              strlen(heralded) + 1, heralded),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_TRUE(http_stub.post_bodies().empty());
  constexpr auto second = R"({"name":"second","instructions":[]})";
  const std::array<const void *, 2> programs{PRX_CZ_MEASURE_QB1.data(), second};
  const std::array sizes{PRX_CZ_MEASURE_QB1.size(), strlen(second) + 1};
  ASSERT_EQ(IQM_QDMI_device_job_set_programs(job, QDMI_PROGRAM_FORMAT_IQMJSON,
                                             programs.size(), sizes.data(),
                                             programs.data()),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"options-job"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  auto expected = nlohmann::json::parse(options);
  expected.erase("use_timeslot");
  expected["circuits"] = {
      nlohmann::json::parse(PRX_CZ_MEASURE_QB1.data()),
      nlohmann::json::parse(second),
  };
  expected["shots"] = 1;
  expected["calibration_set_id"] = "f0fb4be5-e913-4a04-8c94-18d1bd842def";
  ASSERT_EQ(http_stub.post_urls().size(), 1U);
  EXPECT_TRUE(http_stub.post_urls().front().ends_with(
      "/default/circuit?use_timeslot=true"));
  ASSERT_FALSE(http_stub.post_bodies().empty());
  EXPECT_EQ(nlohmann::json::parse(http_stub.post_bodies().front()), expected);
}

TEST_F(DeviceJobMockTest, ExplicitlySelectOnDemandQueue) {
  constexpr auto options = std::to_array(R"({"use_timeslot":false})");
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(job,
                                              QDMI_DEVICE_JOB_PARAMETER_CUSTOM1,
                                              options.size(), options.data()),
            QDMI_SUCCESS);
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"on-demand"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(http_stub.post_urls().size(), 1U);
  EXPECT_TRUE(http_stub.post_urls().front().ends_with("/default/circuit"));
  EXPECT_FALSE(nlohmann::json::parse(http_stub.post_bodies().front())
                   .contains("use_timeslot"));
}

TEST_F(DeviceJobMockTest, CircuitFeedbackPreservesMeasurementReferences) {
  // A feedback key is scoped to one measurement. Multiple conditional
  // gates can consume the measurement, including bits from different qubits.
  constexpr auto program = std::to_array(R"({"name":"feedback","instructions":[
    {"name":"measure","locus":["QB1","QB2"],"args":{"key":"before","feedback_key":"before"}},
    {"name":"cc_prx","locus":["QB1"],"args":{"angle":3.141592653589793,"phase":0.0,"feedback_key":"before","feedback_qubit":"QB1"}},
    {"name":"cc_prx","locus":["QB2"],"args":{"angle":3.141592653589793,"phase":0.0,"feedback_key":"before","feedback_qubit":"QB1"}},
    {"name":"cc_prx","locus":["QB1"],"args":{"angle":3.141592653589793,"phase":0.0,"feedback_key":"before","feedback_qubit":"QB2"}},
    {"name":"measure","locus":["QB1"],"args":{"key":"after"}}
  ]})");
  const std::array<const void *, 2> programs = {program.data(), program.data()};
  const std::array sizes = {program.size(), program.size()};
  // The same feedback key can appear in separate circuits in one batch.
  ASSERT_EQ(IQM_QDMI_device_job_set_programs(job, QDMI_PROGRAM_FORMAT_IQMJSON,
                                             programs.size(), sizes.data(),
                                             programs.data()),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"feedback"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(http_stub.post_bodies().size(), 1U);
  const auto submitted = nlohmann::json::parse(http_stub.post_bodies().front());
  EXPECT_EQ(submitted.at("circuits").at(0),
            nlohmann::json::parse(program.data()));
  EXPECT_EQ(submitted.at("circuits").at(1),
            nlohmann::json::parse(program.data()));
}

TEST_F(DeviceJobMockTest, RejectsInvalidCircuitFeedbackBeforeSubmitting) {
  const auto measurement = nlohmann::json::parse(
      R"({"name":"measure","locus":["QB1"],"args":{"key":"readout","feedback_key":"signal"}})");
  const auto control = nlohmann::json::parse(
      R"({"name":"cc_prx","locus":["QB2"],"args":{"angle":1.0,"phase":0.0,"feedback_key":"signal","feedback_qubit":"QB1"}})");
  auto wrong_key = control;
  wrong_key["args"]["feedback_key"] = "missing";
  auto wrong_qubit = control;
  wrong_qubit["args"]["feedback_qubit"] = "QB2";
  auto missing_qubit = control;
  missing_qubit["args"].erase("feedback_qubit");
  auto wrong_type = control;
  wrong_type["args"]["feedback_key"] = 1;
  auto duplicate_readout = measurement;
  duplicate_readout["args"]["feedback_key"] = "another_signal";
  auto duplicate = measurement;
  duplicate["args"]["key"] = "another_readout";
  for (const auto &instructions : {
           nlohmann::json::array({control, measurement}),
           nlohmann::json::array({measurement, wrong_key}),
           nlohmann::json::array({measurement, wrong_qubit}),
           nlohmann::json::array({measurement, missing_qubit}),
           nlohmann::json::array({measurement, wrong_type}),
           nlohmann::json::array({measurement, duplicate, control}),
           nlohmann::json::array({measurement, duplicate_readout, control}),
       }) {
    const nlohmann::json circuit{
        {"name", "invalid-feedback"},
        {"instructions", instructions},
    };
    const auto program = circuit.dump();
    ASSERT_EQ(Set_program(job, program.size() + 1, program.c_str()),
              QDMI_SUCCESS);
    EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_INVALIDARGUMENT);
    EXPECT_TRUE(http_stub.post_bodies().empty());
  }
  // An invalid circuit leaves the job writable.
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"valid"})");
  EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
}

TEST_F(DeviceJobMockTest, PreservesPrxArgumentTypes) {
  constexpr auto program = R"({"name":"numeric-arguments","instructions":[
    {"name":"prx","locus":["QB1"],"args":{"angle":1.0,"phase":0.0}},
    {"name":"prx","locus":["QB1"],"args":{"angle":-0.25,"phase":1.5}},
    {"name":"measure","locus":["QB1"],"args":{"key":"0"}}
  ]})";
  ASSERT_EQ(Set_program(job, strlen(program) + 1, program), QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"numeric-arguments"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(http_stub.post_bodies().size(), 1U);
  const auto submitted = nlohmann::json::parse(http_stub.post_bodies().front())
                             .at("circuits")
                             .at(0);
  ASSERT_EQ(submitted, nlohmann::json::parse(program));
  for (const auto index : {0U, 1U}) {
    const auto &args = submitted.at("instructions").at(index).at("args");
    EXPECT_TRUE(args.at("angle").is_number_float());
    EXPECT_TRUE(args.at("phase").is_number_float());
  }
  EXPECT_TRUE(
      submitted.at("instructions").at(2).at("args").at("key").is_string());
}

TEST_F(DeviceJobMockTest, ReplacingProgramUsesLatestValueForSubmission) {
  constexpr auto replacement_program =
      R"({"name":"replacement","instructions":[],"metadata":{}})";
  http_stub.queue_post(200, R"({"id": "job-replaced-program"})");

  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(
      Set_program(job, strlen(replacement_program) + 1, replacement_program),
      QDMI_SUCCESS);
  ASSERT_EQ(Set_program(job, 0, nullptr), QDMI_SUCCESS);

  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  EXPECT_EQ(Set_program(job, 0, nullptr), QDMI_ERROR_BADSTATE);
  ASSERT_EQ(http_stub.post_bodies().size(), 1U);
  const auto &request_body = http_stub.post_bodies().front();
  EXPECT_NE(request_body.find("replacement"), std::string::npos);
  EXPECT_EQ(request_body.find("test_circuit"), std::string::npos);
}

TEST_F(DeviceJobMockTest, RetrieveShotMeasurements) {
  const std::string job_submission_response = R"({"id": "job-456"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": ["meas_2_0_0", "meas_2_0_1"], "counts": {"00": 1, "01": 1, "10": 1, "11": 1}}])";
  const std::string job_measurements_response =
      R"([{"meas_2_0_0": [[0], [1], [0], [1]], "meas_2_0_1": [[0], [0], [1], [1]]}])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  // Job submission
  constexpr auto program = R"({"name":"two","instructions":[
    {"name":"measure","locus":["QB1"],"args":{"key":"meas_2_0_0"}},
    {"name":"measure","locus":["QB2"],"args":{"key":"meas_2_0_1"}}]})";
  ASSERT_EQ(Set_program(job, strlen(program) + 1, program), QDMI_SUCCESS);
  constexpr size_t shots = 4;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  // Wait for job completion
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  // Check shot results
  size_t shots_size{};
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_SUCCESS);
  ASSERT_GT(shots_size, 0);

  std::vector<char> shots_buffer(shots_size);
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                            shots_size, shots_buffer.data(),
                                            nullptr),
            QDMI_SUCCESS);

  // Verify the format: comma-separated bitstrings
  const std::string shots_data(shots_buffer.data());
  EXPECT_EQ(shots_data, "00,01,10,11");

  // Test buffer size validation - buffer too small should fail
  std::vector<char> small_buffer(shots_size - 1);
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                            small_buffer.size(),
                                            small_buffer.data(), nullptr),
            QDMI_ERROR_INVALIDARGUMENT);

  // This should NOT trigger another API call (only 3 GET responses were
  // queued above; an unscripted call would fail the test).
  size_t hist_keys_size{};
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                            0, nullptr, &hist_keys_size),
            QDMI_SUCCESS);
  ASSERT_GT(hist_keys_size, 0);

  std::vector<char> hist_keys_buffer(hist_keys_size);
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                            hist_keys_size,
                                            hist_keys_buffer.data(), nullptr),
            QDMI_SUCCESS);

  // Verify histogram was computed from shots
  const std::string hist_keys_data(hist_keys_buffer.data());
  // Should have all 4 unique bitstrings
  EXPECT_TRUE(hist_keys_data.find("00") != std::string::npos);
  EXPECT_TRUE(hist_keys_data.find("01") != std::string::npos);
  EXPECT_TRUE(hist_keys_data.find("10") != std::string::npos);
  EXPECT_TRUE(hist_keys_data.find("11") != std::string::npos);

  // Get histogram values (counts)
  size_t hist_values_size{};
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_VALUES,
                                            0, nullptr, &hist_values_size),
            QDMI_SUCCESS);
  std::vector<size_t> hist_values(hist_values_size / sizeof(size_t));
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_VALUES,
                                            hist_values_size,
                                            hist_values.data(), nullptr),
            QDMI_SUCCESS);

  // Each bitstring appears exactly once in our test data
  size_t total_count = 0;
  for (const auto count : hist_values) {
    EXPECT_EQ(count, 1);
    total_count += count;
  }
  EXPECT_EQ(total_count, 4); // 4 shots total
}

TEST_F(DeviceJobMockTest, CircuitOutputOrderMatchesCountsWithScrambledKeys) {
  const std::string job_submission_response = R"({"id": "job-ordered"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": ["a_result", "z_result"], "counts": {"010": 1, "101": 1}}])";
  const std::string job_measurements_response =
      R"([{"a_result": [[0, 1], [1, 0]], "z_result": [[0], [1]]}])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  constexpr auto program = R"({"name":"ordered","instructions":[
    {"name":"measure","locus":["QB2"],"args":{"key":"z_result"}},
    {"name":"measure","locus":["QB2","QB1"],"args":{"key":"a_result"}}]})";
  ASSERT_EQ(Set_program(job, strlen(program) + 1, program), QDMI_SUCCESS);
  constexpr size_t shots = 2;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  size_t hist_keys_size{};
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                            0, nullptr, &hist_keys_size),
            QDMI_SUCCESS);

  std::vector<char> hist_keys(hist_keys_size);
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                            hist_keys.size(), hist_keys.data(),
                                            nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(hist_keys.data(), "011,100");

  size_t shots_size{};
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_SUCCESS);
  std::vector<char> shots_buffer(shots_size);
  ASSERT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                            shots_size, shots_buffer.data(),
                                            nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(shots_buffer.data(), "100,011");
}

TEST_F(DeviceJobMockTest, RetrieveShotsBeforeCompletion) {
  const std::string job_submission_response = R"({"id": "job-789"})";

  http_stub.queue_post(200, job_submission_response);

  // Job submission
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 4;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  // Attempt to retrieve shots before job completion should fail
  size_t shots_size{};
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_ERROR_BADSTATE);
}

TEST_F(DeviceJobMockTest, RejectInvalidMeasurementFormat) {
  const std::string job_submission_response = R"({"id": "job-789"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": ["meas_2_0_0"], "counts": {"0": 1}}])";
  const std::string job_measurements_response = R"([{"meas_2_0_0": [[]]}])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 1;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  // Should fail when trying to retrieve results due to invalid format
  size_t shots_size{};
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_ERROR_FATAL);
}

TEST_F(DeviceJobMockTest, HandleInvalidQueuePositionTypes) {
  // Test that invalid queue_position types don't cause exceptions
  const std::string job_submission_response_string_queue =
      R"({"id": "job-123", "queue_position": "invalid"})";

  // Test with string queue_position - should succeed but ignore queue position
  http_stub.queue_post(200, job_submission_response_string_queue);
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 100;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
}

TEST_F(DeviceJobMockTest, SubmissionQueuePositionDoesNotSkipTheRefresh) {
  // The submission response already carries a queue position. QDMI requires the
  // property to refresh regardless, so the position the server reports at query
  // time is the one that must come back.
  http_stub.queue_post(
      200, R"({"id": "job-queue", "status": "waiting", "queue_position": 3})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  const auto gets_after_submission = http_stub.get_urls().size();

  http_stub.queue_get(200, R"({"status": "waiting", "queue_position": 1})");
  size_t queue_position = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_position, 1U);
  // The size delta is the assertion that matters: the stub never verifies that
  // a queued response was consumed, so a value check alone passes even when no
  // request was issued at all.
  EXPECT_EQ(http_stub.get_urls().size(), gets_after_submission + 1);
}

TEST_F(DeviceJobMockTest, QueryQueuePositionRefreshesJobStatus) {
  http_stub.queue_post(200, R"({"id": "job-queue"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  http_stub.queue_get(200, R"({"status": "waiting", "queue_position": 4})");
  size_t queue_position = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_position, 4U);

  http_stub.queue_get(200, R"({"status": "waiting", "queue_position": 2})");
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_position, 2U);

  const auto &get_urls = http_stub.get_urls();
  ASSERT_GE(get_urls.size(), 2U);
  EXPECT_EQ(get_urls[get_urls.size() - 2],
            "https://localhost/api/v1/jobs/job-queue");
  EXPECT_EQ(get_urls.back(), "https://localhost/api/v1/jobs/job-queue");
}

TEST_F(DeviceJobMockTest, QueuePositionRequiresQueuedJobAndKnownPosition) {
  size_t queue_position = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_ERROR_BADSTATE);

  http_stub.queue_post(200, R"({"id": "job-queue"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  http_stub.queue_get(200, R"({"status": "waiting"})");
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_ERROR_NOTSUPPORTED);

  http_stub.queue_get(200, R"({"status": "waiting", "queue_position": -1})");
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_ERROR_NOTSUPPORTED);

  http_stub.queue_get(200, R"({"status": "running", "queue_position": 3})");
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_ERROR_BADSTATE);
}

TEST_F(DeviceJobMockTest, RejectNonIntegerMeasurementValues) {
  const std::string job_submission_response = R"({"id": "job-999"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": ["meas_2_0_0"], "counts": {"0": 1}}])";
  // Invalid: the value is a string instead of an integer.
  const std::string job_measurements_response = R"([{"meas_2_0_0": [["1"]]}])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 1;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  // Should fail when trying to retrieve results due to non-integer value
  size_t shots_size{};
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_ERROR_FATAL);
}

TEST_F(DeviceJobMockTest, RejectNonBitMeasurementValues) {
  const std::string job_submission_response = R"({"id": "job-999"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": ["meas_2_0_0"], "counts": {"0": 1}}])";
  const std::string job_measurements_response = R"([{"meas_2_0_0": [[2]]}])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 1;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  size_t shots_size{};
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_ERROR_FATAL);
}

TEST_F(DeviceJobMockTest, RejectInconsistentMeasurementWidths) {
  const std::string job_submission_response = R"({"id": "job-width"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": ["meas_2_0_0"], "counts": {"0": 1, "1": 1}}])";
  const std::string job_measurements_response =
      R"([{"meas_2_0_0": [[0], [0, 1]]}])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 2;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  std::array<char, 8> buffer{};
  buffer.fill('x');
  const auto original_buffer = buffer;
  size_t shots_size = 123;
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                            buffer.size(), buffer.data(),
                                            &shots_size),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(shots_size, 123);
  EXPECT_EQ(buffer, original_buffer);

  // Consistent response widths must still match the submitted measurement.
  http_stub.queue_get(200, R"([{"meas_2_0_0": [[0, 1], [1, 0]]}])");
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                            buffer.size(), buffer.data(),
                                            &shots_size),
            QDMI_ERROR_FATAL);
  EXPECT_EQ(shots_size, 123);
  EXPECT_EQ(buffer, original_buffer);
}

TEST_F(DeviceJobMockTest, EmptyShotsReturnsNullTerminator) {
  const std::string job_submission_response = R"({"id": "job-empty"})";
  const std::string job_status_response = R"({"status": "ready"})";
  const std::string job_counts_response =
      R"([{"measurement_keys": [], "counts": {}}])";
  // Empty measurements array - no shots
  const std::string job_measurements_response = R"([])";

  http_stub.queue_post(200, job_submission_response);
  http_stub.queue_get(200, job_status_response);
  http_stub.queue_get(200, job_counts_response);
  http_stub.queue_get(200, job_measurements_response);

  constexpr auto program = R"({"name":"empty","instructions":[]})";
  ASSERT_EQ(Set_program(job, strlen(program) + 1, program), QDMI_SUCCESS);
  constexpr size_t shots = 1;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  // Should return size 1 (for null terminator) even with no shots
  size_t shots_size{};
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &shots_size),
            QDMI_SUCCESS);
  EXPECT_EQ(shots_size, 1);

  // Should write just a null terminator
  std::vector<char> buffer(1);
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 1,
                                            buffer.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(buffer[0], '\0');
  const std::string result(buffer.data());
  EXPECT_TRUE(result.empty());
}

constexpr auto TEST_CALIBRATION_CONFIG = R"(
    {
      "procedure_config": {
        "excluded_qubits": [],
        "excluded_pairs": [],
        "initial_calibration_point": null,
        "remove_gbc_prefixed_observations": true,
        "set_default": "always",
        "description": "QDMI test",
      },
      "builder_config": {
        "name": "iqm.cocos.app.MockGraphBuilder",
        "args": {},
      },
      "graph_config": {},
      "graph_definition": null,
    })";

TEST_F(DeviceJobMockTest,
       CalibrationSubmissionQueuePositionDoesNotSkipTheRefresh) {
  http_stub.queue_get(200);
  // The calibration path reads the submission response the same way the circuit
  // path does, so the position it reports must not stand in for the refresh
  // there either.
  ASSERT_EQ(Set_program(job, strlen(TEST_CALIBRATION_CONFIG) + 1,
                        TEST_CALIBRATION_CONFIG),
            QDMI_SUCCESS);

  http_stub.queue_post(
      200, R"({"id": "cal-queue", "status": "waiting", "queue_position": 6})");
  ASSERT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_SUCCESS);

  const auto gets_after_submission = http_stub.get_urls().size();

  http_stub.queue_get(200, R"({"status": "waiting", "queue_position": 5})");
  size_t queue_position = 0;
  EXPECT_EQ(IQM_QDMI_device_job_query_property(
                job, QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION,
                sizeof(queue_position), &queue_position, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(queue_position, 5U);
  EXPECT_EQ(http_stub.get_urls().size(), gets_after_submission + 1);
}

TEST_F(DeviceJobMockTest, CancelCalibration) {
  http_stub.queue_get(200);
  ASSERT_EQ(Set_program(job, strlen(TEST_CALIBRATION_CONFIG) + 1,
                        TEST_CALIBRATION_CONFIG),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id": "cal-cancel"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_SUCCESS);
  http_stub.queue_post(200);
  EXPECT_EQ(IQM_QDMI_device_job_cancel(job), QDMI_SUCCESS);
  ASSERT_FALSE(http_stub.post_urls().empty());
  EXPECT_TRUE(http_stub.post_urls().back().ends_with(
      "/calibration/runs/cal-cancel/abort"));
}

TEST_F(DeviceJobMockTest, FullLifecycleCalibration) {
  http_stub.queue_get(200);
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(nullptr),
            QDMI_ERROR_INVALIDARGUMENT);
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job),
            QDMI_ERROR_INVALIDARGUMENT);
  // Job submission
  auto ret = Set_program(job, strlen(TEST_CALIBRATION_CONFIG) + 1,
                         TEST_CALIBRATION_CONFIG);
  ASSERT_EQ(ret, QDMI_SUCCESS);

  const std::string job_submission_response = R"({"id": "job-123"})";
  http_stub.queue_post(200, job_submission_response);
  ret = IQM_QDMI_device_job_submit_calibration(job);
  ASSERT_EQ(ret, QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_ERROR_BADSTATE);
  ASSERT_FALSE(http_stub.post_urls().empty());
  EXPECT_TRUE(http_stub.post_urls().back().ends_with("/calibration/runs"));
  for (const auto property : {
           QDMI_DEVICE_JOB_PROPERTY_PROGRAMFORMAT,
           QDMI_DEVICE_JOB_PROPERTY_SHOTSNUM,
       }) {
    EXPECT_EQ(
        IQM_QDMI_device_job_query_property(job, property, 0, nullptr, nullptr),
        QDMI_ERROR_NOTSUPPORTED);
  }

  const std::string job_status_response = R"({"status": "ready"})";
  http_stub.queue_get(200, job_status_response);
  EXPECT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);
  ASSERT_FALSE(http_stub.get_urls().empty());
  EXPECT_TRUE(http_stub.get_urls().back().ends_with(
      "/calibration/runs/job-123/status"));

  const std::string job_results_response = R"({
    "status": "ready",
    "result": {
      "success": true,
      "calibration_set_id": "4286b859-30a7-4036-8c25-1e42ddd85c0e",
      "calibration_observations_tag": "qccsw_recal_2025-12-09T23:58:19.269193_cal",
      "calibration_error": null,
      "base_run_id": null
    },
    "start_time": "2025-12-09T23:57:54.199660",
    "end_time": "2025-12-09T23:58:24.465053",
    "run_config": {}
  })";
  http_stub.queue_get(200, job_results_response);

  size_t size = 0;
  ret = IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_CUSTOM1, 0,
                                        nullptr, &size);
  ASSERT_EQ(ret, QDMI_SUCCESS);
  std::string calibration_set_id(size - 1, '\0');
  ret = IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_CUSTOM1, size,
                                        calibration_set_id.data(), nullptr);
  ASSERT_EQ(ret, QDMI_SUCCESS);
  EXPECT_EQ(calibration_set_id, "4286b859-30a7-4036-8c25-1e42ddd85c0e");
  std::array<char, 37> session_calibration{};
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_CUSTOM1,
                session_calibration.size(), session_calibration.data(),
                nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(session_calibration.data(),
               "f0fb4be5-e913-4a04-8c94-18d1bd842def");
  EXPECT_EQ(http_stub.get_urls().size(), 7U);

  IQM_QDMI_Device_Job circuit_job = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &circuit_job),
            QDMI_SUCCESS);
  std::array<char, 37> job_calibration{};
  ASSERT_EQ(IQM_QDMI_device_job_query_property(
                circuit_job, QDMI_DEVICE_JOB_PROPERTY_CUSTOM1,
                job_calibration.size(), job_calibration.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(job_calibration.data(), session_calibration.data());
  ASSERT_EQ(Set_program(circuit_job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"post-calibration-circuit"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(circuit_job), QDMI_SUCCESS);
  EXPECT_EQ(nlohmann::json::parse(http_stub.post_bodies().back())
                .at("calibration_set_id"),
            "f0fb4be5-e913-4a04-8c94-18d1bd842def");
  IQM_QDMI_device_job_free(circuit_job);
}

// ============================================================================
// ERROR HANDLING AND EDGE CASE TESTS
// ============================================================================

TEST_F(DeviceIntegrationMockTest, HTTPTimeoutHandling) {

  // Test network timeout (HTTP 408 Request Timeout)
  http_stub.queue_get(408);

  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_TIMEOUT);
}

TEST_F(DeviceIntegrationMockTest,
       SessionRequestTimeoutAppliesToInitializationAndWait) {
  const uint64_t timeout_milliseconds = 1'234;
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT,
                sizeof(timeout_milliseconds), &timeout_milliseconds),
            QDMI_SUCCESS);
  queue_successful_initialization();

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_timeouts().size(), 4U);
  EXPECT_TRUE(
      std::ranges::all_of(http_stub.get_timeouts(), [](const auto timeout) {
        return timeout == std::chrono::milliseconds{1'234};
      }));

  // There is no room for a whole second of server wait plus transport.
  IQM_QDMI_Device_Job job = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id":"short"})");
  http_stub.queue_get(200, R"({"status":"completed"})");
  EXPECT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().back(), "https://localhost/api/v1/jobs/short");
  EXPECT_EQ(http_stub.get_timeouts().back(), std::chrono::milliseconds{1'234});
  IQM_QDMI_device_job_free(job);
}

TEST_F(DeviceIntegrationMockTest, HTTPAuthenticationFailure) {

  // Test authentication failure (HTTP 401 Unauthorized)
  http_stub.queue_get(401);

  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_PERMISSIONDENIED);
}

TEST_F(DeviceIntegrationMockTest, MalformedJSONResponse) {
  http_stub.queue_get(200, "invalid json");

  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);

  // Failed initialization leaves the session configurable and retryable.
  const std::string base_url = "https://retry.example.com";
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BASEURL,
                base_url.size() + 1, base_url.c_str()),
            QDMI_SUCCESS);
  queue_successful_initialization();
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
}

TEST_F(DeviceIntegrationMockTest, SessionInitializationContainsCxxExceptions) {
  auto &get_hook = iqm::http::internal::Get_hooks().get;
  auto original_get_hook = get_hook;
  const auto expect_mapped_exception = [&](const std::exception_ptr &exception,
                                           const int expected_status) {
    get_hook = [exception](const auto &, const auto &, const auto &,
                           const auto &, const auto) -> cpr::Response {
      std::rethrow_exception(exception);
    };
    EXPECT_EQ(IQM_QDMI_device_session_init(session), expected_status);
  };

  expect_mapped_exception(
      std::make_exception_ptr(iqm::ClientAuthenticationError{"denied"}),
      QDMI_ERROR_PERMISSIONDENIED);
  expect_mapped_exception(std::make_exception_ptr(std::bad_alloc{}),
                          QDMI_ERROR_OUTOFMEM);
  expect_mapped_exception(
      std::make_exception_ptr(std::runtime_error{"transport failure"}),
      QDMI_ERROR_FATAL);
  expect_mapped_exception(std::make_exception_ptr(42), QDMI_ERROR_FATAL);

  get_hook = std::move(original_get_hook);
  queue_successful_initialization();
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
}

TEST_F(DeviceJobMockTest, JobSubmissionFailure) {
  // Mock job submission failure (HTTP 500 Internal Server Error)
  http_stub.queue_post(500);

  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 100;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);

  // Job submission should fail
  EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_FATAL);
}

// ============================================================================
// SCHEMA DRIFT TESTS - well-formed responses that omit expected fields
// ============================================================================

TEST_F(DeviceIntegrationMockTest,
       SessionInitializationRejectsQuantumComputersWithoutIdentifiers) {
  const std::string qc_list_without_identifiers =
      R"({"quantum_computers":[{"display_name":"x"}]})";

  // No selection criteria: the first entry is used and must be identifiable.
  http_stub.queue_get(200, qc_list_without_identifiers);
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);

  // An alias that cannot be inserted into a URL path requires discovery.
  const std::string alias = "untrusted/path";
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND,
                alias.size() + 1, alias.c_str()),
            QDMI_SUCCESS);
  http_stub.queue_get(200, qc_list_without_identifiers);
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
}

TEST_F(DeviceIntegrationMockTest,
       SessionInitializationRejectsQuantumComputersWithoutAnAlias) {
  // Every endpoint the device reaches after the listing is addressed by alias,
  // so an entry that names an ID but no alias cannot be used.
  const std::string qc_list_without_aliases =
      R"({"quantum_computers":[{"id":"01966208-f3ec-73b7-890d-100000000000","display_name":"x"}]})";
  const auto requests_before = http_stub.get_urls().size();

  // No selection criteria: the first entry is used.
  http_stub.queue_get(200, qc_list_without_aliases);
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
  // Initialization stops at the listing instead of requesting an architecture
  // for an empty alias.
  EXPECT_EQ(http_stub.get_urls().size(), requests_before + 1);

  // Selection by ID: the matching entry still has to name its alias.
  const std::string backend = "01966208-f3ec-73b7-890d-100000000000";
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND,
                backend.size() + 1, backend.c_str()),
            QDMI_SUCCESS);
  http_stub.queue_get(200, qc_list_without_aliases);
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
  EXPECT_EQ(http_stub.get_urls().size(), requests_before + 2);
}

TEST_F(DeviceIntegrationMockTest, BackendIdTakesPrecedenceOverMatchingAlias) {
  constexpr auto id = std::to_array("01966208-f3ec-73b7-890d-100000000001");
  ASSERT_EQ(
      IQM_QDMI_device_session_set_parameter(
          session, QDMI_DEVICE_SESSION_PARAMETER_BACKEND, id.size(), id.data()),
      QDMI_SUCCESS);
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_EQ(QDMIClient{session}.get_name(), "other");
}

TEST_F(DeviceIntegrationMockTest,
       SessionInitializationRejectsIncompleteStaticArchitecture) {
  const auto expect_rejected = [this](const std::string &architecture) {
    http_stub.queue_get(200, list_quantum_computers_response);
    http_stub.queue_get(200, architecture);
    EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
  };

  expect_rejected(R"([{"connectivity":[["QB1","QB2"]]}])");
  expect_rejected(R"([{"qubits":["QB1","QB2"]}])");
  // A short connectivity edge is an out-of-range array subscript rather than a
  // missing key, and nlohmann does not assert on those at all.
  expect_rejected(R"([{"qubits":["QB1","QB2"],"connectivity":[["QB1"]]}])");
  expect_rejected(R"([{"qubits":["QB1","QB2"],"connectivity":[[]]}])");
  // A truncated body must not escape as a parse error either.
  expect_rejected(R"([{"qubits":["QB1")");
}

TEST_F(DeviceIntegrationMockTest,
       SessionInitializationRejectsIncompleteDynamicArchitecture) {
  const auto expect_rejected = [this](const std::string &architecture) {
    http_stub.queue_get(200, list_quantum_computers_response);
    http_stub.queue_get(200, get_static_quantum_architectures_response);
    http_stub.queue_get(200, architecture);
    EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
  };

  expect_rejected(R"({"gates":{}})");
  expect_rejected(R"({"calibration_set_id":"f0fb4be5"})");
  expect_rejected(
      R"({"calibration_set_id":"f0fb4be5","gates":{"cz":{"implementations":{}}}})");
  expect_rejected(R"({"calibration_set_id":)");
}

TEST_F(DeviceIntegrationMockTest,
       SessionInitializationRejectsIncompleteQualityMetrics) {
  const auto expect_rejected = [this](const std::string &metrics) {
    http_stub.queue_get(200, list_quantum_computers_response);
    http_stub.queue_get(200, get_static_quantum_architectures_response);
    http_stub.queue_get(200, get_dynamic_quantum_architectures_response);
    http_stub.queue_get(200, metrics);
    EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
  };

  expect_rejected(R"({"observation_set_type":"quality-metric-set"})");
  expect_rejected(R"({"observations":[{"value":0.96,"invalid":false}]})");
  expect_rejected(
      R"({"observations":[{"dut_field":"characterization.model.QB1.t1_time","invalid":false}]})");
  expect_rejected(R"({"observations":)");
}

TEST_F(DeviceIntegrationMockTest, QualityMetricObservationsMayOmitInvalidFlag) {
  // Observations are only skipped when they are explicitly marked invalid, so
  // a missing flag is tolerated instead of failing the initialization.
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, get_dynamic_quantum_architectures_response);
  http_stub.queue_get(
      200,
      R"({"observations":[{"dut_field":"characterization.model.QB1.t1_time","value":0.00002}]})");

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  std::vector<IQM_QDMI_Site> sites(2);
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_SITES,
                sites.size() * sizeof(IQM_QDMI_Site),
                static_cast<void *>(sites.data()), nullptr),
            QDMI_SUCCESS);
  uint64_t t1 = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_site_property(
                session, sites.front(), QDMI_SITE_PROPERTY_T1, sizeof(t1), &t1,
                nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(t1, 20U);
}

/// Redirects logger output into a buffer the test can inspect, and restores
/// the previous level and stream on destruction.
class ScopedLogCapture {
public:
  ScopedLogCapture()
      : previous_level_(iqm::Logger::get_instance().get_level()) {
    auto &logger = iqm::Logger::get_instance();
    logger.set_level(iqm::LOG_LEVEL::ERROR);
    logger.set_output(stream_);
  }

  ~ScopedLogCapture() {
    auto &logger = iqm::Logger::get_instance();
    logger.set_output(std::cerr);
    logger.set_level(previous_level_);
  }

  ScopedLogCapture(const ScopedLogCapture &) = delete;
  ScopedLogCapture &operator=(const ScopedLogCapture &) = delete;
  ScopedLogCapture(ScopedLogCapture &&) = delete;
  ScopedLogCapture &operator=(ScopedLogCapture &&) = delete;

  [[nodiscard]] std::string str() const { return stream_.str(); }

private:
  std::stringstream stream_;
  iqm::LOG_LEVEL previous_level_;
};

TEST_F(DeviceJobMockTest, MissingCocosHealthEndpointDisablesCalibrationJobs) {
  const ScopedLogCapture logs;
  http_stub.queue_get(404);

  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job),
            QDMI_ERROR_NOTSUPPORTED);
  ASSERT_EQ(http_stub.get_urls().size(), 5U);
  EXPECT_TRUE(http_stub.get_urls().back().ends_with("/cocos/health"));
  EXPECT_TRUE(http_stub.post_urls().empty());
  EXPECT_TRUE(logs.str().empty());
}
TEST_F(DeviceIntegrationMockTest,
       BackendFailureMessagesAreLoggedWhenRetrievingOrPolling) {
  constexpr auto token = std::to_array("mock-credential");
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_TOKEN, token.size(),
                token.data()),
            QDMI_SUCCESS);
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const auto *const failed_response = R"({"id":"job-123","status":"failed",
    "errors":[null,{}, {"message":42},
      {"message":"Could not send job to the QC"},{"message":"Rejected mock-credential"}]})";
  for (const auto poll : {false, true}) {
    const ScopedLogCapture log_capture;
    http_stub.queue_get(200, poll ? R"({"id":"job-123","status":"waiting"})"
                                  : failed_response);
    IQM_QDMI_Device_Job retrieved_job = nullptr;
    http_stub.queue_get(
        200,
        R"({"circuits":[{"name":"retrieved","instructions":[]}],"shots":3})");
    ASSERT_EQ(IQM_QDMI_device_session_retrieve_device_job_by_id(
                  session, "job-123", &retrieved_job),
              QDMI_SUCCESS);
    if (poll) {
      http_stub.queue_get(200, failed_response);
    }
    QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
    EXPECT_EQ(IQM_QDMI_device_job_check(retrieved_job, &status), QDMI_SUCCESS);
    EXPECT_EQ(status, QDMI_JOB_STATUS_FAILED);
    EXPECT_NE(log_capture.str().find(
                  R"(Job job-123 failed: "Could not send job to the QC")"),
              std::string::npos);
    EXPECT_NE(log_capture.str().find("[redacted]"), std::string::npos);
    EXPECT_EQ(log_capture.str().find(token.data()), std::string::npos);
    IQM_QDMI_device_job_free(retrieved_job);
  }
}

TEST_F(DeviceIntegrationMockTest, DebugLogsOmitResponseBodies) {
  const ScopedLogCapture logs;
  iqm::Logger::get_instance().set_level(iqm::LOG_LEVEL::DEBUG);
  queue_successful_initialization();

  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  for (const auto &body : {
           list_quantum_computers_response,
           get_static_quantum_architectures_response,
           get_dynamic_quantum_architectures_response,
           get_calibration_set_quality_metrics_response,
       }) {
    EXPECT_EQ(logs.str().find(body), std::string::npos);
  }
}

TEST_F(DeviceIntegrationMockTest, InvalidUtf8ResponseIsOmittedAtEveryLevel) {
  const std::string body = std::string{R"({"message":")"} + '\x96' + R"("})";
  for (const auto level : {iqm::LOG_LEVEL::ERROR, iqm::LOG_LEVEL::DEBUG}) {
    const ScopedLogCapture logs;
    iqm::Logger::get_instance().set_level(level);
    http_stub.queue_get(200, body);

    EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
    EXPECT_EQ(logs.str().find(body), std::string::npos);
  }
}

/// The site handles an initialized session reports, in device order.
std::vector<IQM_QDMI_Site> Query_sites(IQM_QDMI_Device_Session session) {
  size_t sites_size = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_SITES, 0, nullptr, &sites_size),
            QDMI_SUCCESS);
  std::vector<IQM_QDMI_Site> sites(sites_size / sizeof(IQM_QDMI_Site));
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_SITES, sites_size,
                static_cast<void *>(sites.data()), nullptr),
            QDMI_SUCCESS);
  return sites;
}

TEST_F(DeviceIntegrationMockTest, SiteIndicesFollowBackendOrder) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const auto sites = Query_sites(session);
  ASSERT_EQ(sites.size(), 2U);
  size_t index = ~size_t{0};
  EXPECT_EQ(IQM_QDMI_device_session_query_site_property(
                session, sites.back(), QDMI_SITE_PROPERTY_INDEX, sizeof(index),
                &index, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(index, 1U);
}

/// The operation an initialized session reports under @p name, or nullptr.
IQM_QDMI_Operation Query_operation(IQM_QDMI_Device_Session session,
                                   const std::string &name) {
  size_t operations_size = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_OPERATIONS, 0, nullptr,
                &operations_size),
            QDMI_SUCCESS);
  std::vector<IQM_QDMI_Operation> operations(operations_size /
                                             sizeof(IQM_QDMI_Operation));
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_OPERATIONS, operations_size,
                static_cast<void *>(operations.data()), nullptr),
            QDMI_SUCCESS);
  for (auto *const operation : operations) {
    size_t name_size = 0;
    EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                  session, operation, 0, nullptr, 0, nullptr,
                  QDMI_OPERATION_PROPERTY_NAME, 0, nullptr, &name_size),
              QDMI_SUCCESS);
    std::string operation_name(name_size, '\0');
    EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                  session, operation, 0, nullptr, 0, nullptr,
                  QDMI_OPERATION_PROPERTY_NAME, name_size,
                  operation_name.data(), nullptr),
              QDMI_SUCCESS);
    // The queried size includes the terminator that the property writes.
    operation_name.resize(name_size - 1);
    if (operation_name == name) {
      return operation;
    }
  }
  return nullptr;
}

TEST_F(DeviceIntegrationMockTest, DelayWithoutCalibrationUsesOnlyQubitSites) {
  auto static_arch =
      nlohmann::json::parse(get_static_quantum_architectures_response);
  static_arch[0]["computational_resonators"] = {"CR1"};
  auto dynamic_arch =
      nlohmann::json::parse(get_dynamic_quantum_architectures_response);
  dynamic_arch["computational_resonators"] = {"CR1"};
  // Delay is also available on a qubit without a calibrated PRX or measure.
  dynamic_arch["gates"].erase("prx");
  dynamic_arch["gates"].erase("measure");
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, static_arch.dump());
  http_stub.queue_get(200, dynamic_arch.dump());
  http_stub.queue_get(200, R"({"observations":[]})");
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  // Timing still needs channel properties. No probe lines are needed.
  http_stub.queue_get(404, "{}");
  const auto requests = http_stub.get_urls().size();
  size_t size = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                session, IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES, 0,
                nullptr, &size),
            QDMI_SUCCESS);
  EXPECT_EQ(http_stub.get_urls().size(), requests + 1U);
  const QDMIClient client{session};
  const auto sites = client.get_sites();
  ASSERT_EQ(sites.size(), 3U);
  auto *const delay = client.get_operation_map().at("delay");
  EXPECT_EQ(client.get_operation_operands_num(delay), 1U);
  EXPECT_EQ(client.get_operation_sites(delay),
            (std::vector{sites[0], sites[1]}));
  const double seconds = 40e-9;
  for (const auto property :
       {QDMI_OPERATION_PROPERTY_DURATION, QDMI_OPERATION_PROPERTY_FIDELITY}) {
    EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                  session, delay, 1, sites.data(), 1, &seconds, property, 0,
                  nullptr, nullptr),
              QDMI_ERROR_NOTSUPPORTED);
  }
  EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                session, delay, 1, sites.data() + 2, 1, &seconds,
                QDMI_OPERATION_PROPERTY_DURATION, 0, nullptr, nullptr),
            QDMI_ERROR_INVALIDARGUMENT);
}

TEST_F(DeviceIntegrationMockTest, ExplicitDelayPlacementsArePreserved) {
  auto dynamic_arch =
      nlohmann::json::parse(get_dynamic_quantum_architectures_response);
  dynamic_arch["gates"]["delay"] = {
      {"default_implementation", "wait"},
      {"implementations", {{"wait", {{"loci", {{"QB2"}}}}}}},
  };
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, dynamic_arch.dump());
  http_stub.queue_get(200, get_calibration_set_quality_metrics_response);
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  const QDMIClient client{session};
  auto *const delay = client.get_operation_map().at("delay");
  EXPECT_EQ(client.get_operation_sites(delay),
            std::vector{client.get_sites().at(1)});
}

TEST_F(DeviceIntegrationMockTest, ConditionalResetUsesCalibratedQubits) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const QDMIClient client{session};
  const auto operations = client.get_operation_map();
  EXPECT_FALSE(operations.contains("cc_prx"));
  EXPECT_FALSE(operations.contains("reset_wait"));
  EXPECT_FALSE(operations.contains("measure_fidelity"));
  auto *const reset = operations.at("reset");
  EXPECT_EQ(client.get_operation_operands_num(reset), 1U);
  const auto sites = client.get_sites();
  EXPECT_EQ(client.get_operation_sites(reset), sites);
  for (const auto property :
       {QDMI_OPERATION_PROPERTY_DURATION, QDMI_OPERATION_PROPERTY_FIDELITY}) {
    EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                  session, reset, 1, sites.data(), 0, nullptr, property, 0,
                  nullptr, nullptr),
              QDMI_ERROR_NOTSUPPORTED);
  }
}

TEST_F(DeviceIntegrationMockTest, MissingWiringLeavesFeedbackUnknown) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  http_stub.queue_get(404, "{}");
  const auto requests = http_stub.get_urls().size();
  for (int i = 0; i < 2; ++i) {
    size_t size = 0;
    EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                  session, IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES, 0,
                  nullptr, &size),
              QDMI_ERROR_NOTSUPPORTED);
  }
  EXPECT_EQ(http_stub.get_urls().size(), requests + 1U);
  EXPECT_TRUE(http_stub.get_urls().back().ends_with(
      "/default/artifacts/channel-properties"));
  EXPECT_NE(Query_operation(session, "reset"), nullptr);
}

TEST_F(DeviceIntegrationMockTest, SamplingRateSurvivesAmbiguousChipDesign) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  http_stub.queue_get(200, R"({
    "QB1__drive.awg":{"sampling_rate":2e9,"fast_feedback_sources":["PL-1__readout"]},
    "QB2__drive.awg":{"sampling_rate":2e9,"fast_feedback_sources":[]}})");
  http_stub.queue_get(200, R"([
    {"content":{"components":{"probe_line":[{"name":"PL-1","connections":["QB1"]}]}}},
    {"content":{"components":{"probe_line":[{"name":"PL-1","connections":["QB2"]}]}}}
  ])");
  std::array<char, 256> metadata{};
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES,
                metadata.size(), metadata.data(), nullptr),
            QDMI_SUCCESS);
  const auto payload = nlohmann::json::parse(metadata.data());
  EXPECT_EQ(payload.at("dt"), 5e-10);
  EXPECT_FALSE(payload.contains("feedback_routes"));
  EXPECT_TRUE(payload.at("capabilities").empty());
}

TEST_F(DeviceIntegrationMockTest, RelaxationAloneDoesNotProvideReset) {
  auto arch = nlohmann::json::parse(get_dynamic_quantum_architectures_response);
  arch["gates"].erase("cc_prx");
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, arch.dump());
  http_stub.queue_get(200, get_calibration_set_quality_metrics_response);
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_EQ(Query_operation(session, "reset"), nullptr);
  http_stub.queue_get(200, R"({
    "QB1__drive.awg":{"sampling_rate":2e9},
    "QB2__drive.awg":{"sampling_rate":2e9},
    "pqsc":{"sampling_rate":1e7}})");
  std::array<char, 256> metadata{};
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES,
                metadata.size(), metadata.data(), nullptr),
            QDMI_SUCCESS);
  const auto payload = nlohmann::json::parse(metadata.data());
  EXPECT_EQ(payload.at("dt"), 5e-10);
  EXPECT_EQ(payload.at("feedback_routes"), nlohmann::json::array());
  EXPECT_EQ(payload.at("capabilities"), nlohmann::json::array());
}

TEST_F(DeviceIntegrationMockTest, ExplicitResetPlacementsTakePrecedence) {
  auto arch = nlohmann::json::parse(get_dynamic_quantum_architectures_response);
  arch["gates"]["reset"] = {
      {"default_implementation", "conditional"},
      {"implementations", {{"conditional", {{"loci", {{"QB2"}}}}}}},
  };
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, arch.dump());
  http_stub.queue_get(200, get_calibration_set_quality_metrics_response);
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const QDMIClient client{session};
  auto *const reset = client.get_operation_map().at("reset");
  EXPECT_EQ(client.get_operation_sites(reset),
            std::vector{client.get_sites().at(1)});

  // Explicit reset leaves both conditional drive destinations available.
  http_stub.queue_get(200, R"({
    "QB1__drive.awg":{"sampling_rate":2e9,"fast_feedback_sources":["PL-1__readout","PL-1__readout"]},
    "QB2__drive.awg":{"sampling_rate":1e9,"fast_feedback_sources":["PL-1__readout"]}})");
  http_stub.queue_get(200, R"([{"content":{"components":{"probe_line":[
    {"name":"PL-1","connections":["QB1","QB2"]}]}}}])");
  const auto prop = IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES;
  size_t size = 0;
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(session, prop, 0,
                                                          nullptr, &size),
            QDMI_SUCCESS);
  std::vector<char> metadata(size);
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, prop, size, metadata.data(), nullptr),
            QDMI_SUCCESS);
  const auto payload = nlohmann::json::parse(metadata.data());
  EXPECT_FALSE(payload.contains("dt"));
  EXPECT_EQ(payload.at("feedback_routes").size(), 4U);
  EXPECT_TRUE(http_stub.get_urls().back().ends_with(
      "/default/artifacts/chip-design-records"));
}

TEST_F(DeviceIntegrationMockTest, PropertyQueriesRequireTheOwningSession) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  const auto sites = Query_sites(session);
  ASSERT_FALSE(sites.empty());
  auto *const operation = Query_operation(session, "prx");
  ASSERT_NE(operation, nullptr);
  EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                session, operation, sites.size(), sites.data(), 0, nullptr,
                QDMI_OPERATION_PROPERTY_NAME, 0, nullptr, nullptr),
            QDMI_SUCCESS);

  IQM_QDMI_Device_Session other = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_alloc(&other), QDMI_SUCCESS);
  const auto check_queries = [&](const int expected) {
    EXPECT_EQ(IQM_QDMI_device_session_query_site_property(
                  other, sites.front(), QDMI_SITE_PROPERTY_INDEX, 0, nullptr,
                  nullptr),
              expected);
    EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                  other, operation, 0, nullptr, 0, nullptr,
                  QDMI_OPERATION_PROPERTY_NAME, 0, nullptr, nullptr),
              expected);
  };
  check_queries(QDMI_ERROR_BADSTATE);
  const std::string base_url = "https://localhost";
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                other, QDMI_DEVICE_SESSION_PARAMETER_BASEURL,
                base_url.size() + 1, base_url.c_str()),
            QDMI_SUCCESS);
  queue_successful_initialization();
  EXPECT_EQ(IQM_QDMI_device_session_init(other), QDMI_SUCCESS);
  check_queries(QDMI_ERROR_INVALIDARGUMENT);
  auto *const other_operation = Query_operation(other, "prx");
  EXPECT_NE(other_operation, nullptr);
  EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                other, other_operation, 1, sites.data(), 0, nullptr,
                QDMI_OPERATION_PROPERTY_NAME, 0, nullptr, nullptr),
            QDMI_ERROR_INVALIDARGUMENT);
  IQM_QDMI_device_session_free(other);
}

/// The fidelity an initialized session reports for @p name on @p sites.
int Query_fidelity(IQM_QDMI_Device_Session session, const std::string &name,
                   const std::vector<IQM_QDMI_Site> &sites, double &fidelity) {
  auto *const operation = Query_operation(session, name);
  EXPECT_NE(operation, nullptr);
  return IQM_QDMI_device_session_query_operation_property(
      session, operation, sites.size(), sites.data(), 0, nullptr,
      QDMI_OPERATION_PROPERTY_FIDELITY, sizeof(fidelity), &fidelity, nullptr);
}

/// Quality metrics for QB1 covering the measure, prx, and cz gates.
constexpr auto SINGLE_QUBIT_QUALITY_METRICS = R"({
    "observations": [
      {
        "dut_field": "metrics.ssro.measure.constant.QB1.fidelity",
        "invalid": false,
        "value": 0.96
      },
      {
        "dut_field": "metrics.rb.prx.drag_gaussian.QB1.fidelity:par=d2",
        "invalid": false,
        "value": 0.99
      },
      {
        "dut_field": "metrics.irb.cz.tgss.QB1__QB2.fidelity:par=d2",
        "invalid": false,
        "value": 0.97
      }
    ]
  })";

TEST_F(DeviceIntegrationMockTest, TwoQubitGateLocusWithOneSiteIsSkipped) {
  const ScopedLogCapture log_capture;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, R"({
      "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
      "qubits": ["QB1", "QB2"],
      "computational_resonators": [],
      "gates": {
        "cz": {
          "implementations": {"tgss": {"loci": [["QB1"]]}},
          "default_implementation": "tgss",
          "override_default_implementation": {}
        },
        "prx": {
          "implementations": {
            "drag_gaussian": {"loci": [["QB1"], ["QB2"]]}
          },
          "default_implementation": "drag_gaussian",
          "override_default_implementation": {}
        }
      }
    })");
  http_stub.queue_get(200, SINGLE_QUBIT_QUALITY_METRICS);

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(log_capture.str().find("Gate 'cz' reports loci of 1 site(s)"),
            std::string::npos);

  // The well-formed gate in the same response keeps its fidelity.
  const auto sites = Query_sites(session);
  ASSERT_EQ(sites.size(), 2U);
  double fidelity = 0.0;
  EXPECT_EQ(Query_fidelity(session, "prx", {sites.front()}, fidelity),
            QDMI_SUCCESS);
  EXPECT_DOUBLE_EQ(fidelity, 0.99);
}

TEST_F(DeviceIntegrationMockTest, SingleQubitGateLocusWithTwoSitesIsSkipped) {
  const ScopedLogCapture log_capture;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, R"({
      "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
      "qubits": ["QB1", "QB2"],
      "computational_resonators": [],
      "gates": {
        "measure": {
          "implementations": {"constant": {"loci": [["QB1", "QB2"]]}},
          "default_implementation": "constant",
          "override_default_implementation": {}
        },
        "prx": {
          "implementations": {
            "drag_gaussian": {"loci": [["QB1"], ["QB2"]]}
          },
          "default_implementation": "drag_gaussian",
          "override_default_implementation": {}
        }
      }
    })");
  http_stub.queue_get(200, SINGLE_QUBIT_QUALITY_METRICS);

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(log_capture.str().find("Gate 'measure' reports loci of 2 site(s)"),
            std::string::npos);

  const auto sites = Query_sites(session);
  ASSERT_EQ(sites.size(), 2U);
  double fidelity = 0.0;
  EXPECT_EQ(Query_fidelity(session, "prx", {sites.front()}, fidelity),
            QDMI_SUCCESS);
  EXPECT_DOUBLE_EQ(fidelity, 0.99);
}

TEST_F(DeviceIntegrationMockTest, GateWithASiteLessLocusIsNotRegistered) {
  const ScopedLogCapture log_capture;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, R"({
      "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
      "qubits": ["QB1", "QB2"],
      "computational_resonators": [],
      "gates": {
        "measure": {
          "implementations": {"constant": {"loci": [["QB1"], ["QB2"]]}},
          "default_implementation": "constant",
          "override_default_implementation": {}
        },
        "prx": {
          "implementations": {"drag_gaussian": {"loci": [[]]}},
          "default_implementation": "drag_gaussian",
          "override_default_implementation": {}
        }
      }
    })");
  http_stub.queue_get(200, SINGLE_QUBIT_QUALITY_METRICS);

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(log_capture.str().find("Gate 'prx' reports a locus without sites"),
            std::string::npos);

  // The gate is gone rather than advertised with an arity of zero.
  EXPECT_EQ(Query_operation(session, "prx"), nullptr);

  const auto sites = Query_sites(session);
  ASSERT_EQ(sites.size(), 2U);
  double fidelity = 0.0;
  EXPECT_EQ(Query_fidelity(session, "measure", {sites.front()}, fidelity),
            QDMI_SUCCESS);
  EXPECT_DOUBLE_EQ(fidelity, 0.96);
}

/// The flattened site list an operation reports, and its declared arity.
struct Operation_sites {
  size_t arity;
  size_t total_sites;
};

Operation_sites Query_operation_sites(IQM_QDMI_Device_Session session,
                                      IQM_QDMI_Operation operation) {
  Operation_sites result{};
  EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                session, operation, 0, nullptr, 0, nullptr,
                QDMI_OPERATION_PROPERTY_QUBITSNUM, sizeof(result.arity),
                &result.arity, nullptr),
            QDMI_SUCCESS);
  size_t sites_size = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                session, operation, 0, nullptr, 0, nullptr,
                QDMI_OPERATION_PROPERTY_SITES, 0, nullptr, &sites_size),
            QDMI_SUCCESS);
  result.total_sites = sites_size / sizeof(IQM_QDMI_Site);
  return result;
}

TEST_F(DeviceIntegrationMockTest, TwoQubitFidelityIsFoundInEitherSiteOrder) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  auto *const cz = Query_operation(session, "cz");
  ASSERT_NE(cz, nullptr);
  bool applicable_everywhere = true;
  EXPECT_EQ(IQM_QDMI_device_session_query_operation_property(
                session, cz, 0, nullptr, 0, nullptr,
                QDMI_OPERATION_PROPERTY_ISAPPLICABLEEVERYWHERE,
                sizeof(applicable_everywhere), &applicable_everywhere, nullptr),
            QDMI_SUCCESS);
  EXPECT_FALSE(applicable_everywhere);

  const auto sites = Query_sites(session);
  ASSERT_GE(sites.size(), 2U);

  // The calibration set reports the CZ fidelity for the locus QB1__QB2 only,
  // and both site orders name the same physical gate.
  double fidelity = 0.0;
  EXPECT_EQ(Query_fidelity(session, "cz", {sites[0], sites[1]}, fidelity),
            QDMI_SUCCESS);
  EXPECT_DOUBLE_EQ(fidelity, 0.97);

  fidelity = 0.0;
  EXPECT_EQ(Query_fidelity(session, "cz", {sites[1], sites[0]}, fidelity),
            QDMI_SUCCESS);
  EXPECT_DOUBLE_EQ(fidelity, 0.97);
}

TEST_F(DeviceIntegrationMockTest, GateWithLociOfDifferingSizesIsNotRegistered) {
  const ScopedLogCapture log_capture;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, R"({
      "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
      "qubits": ["QB1", "QB2"],
      "computational_resonators": [],
      "gates": {
        "cz": {
          "implementations": {"tgss": {"loci": [["QB1", "QB2"], ["QB1"]]}},
          "default_implementation": "tgss",
          "override_default_implementation": {}
        },
        "prx": {
          "implementations": {
            "drag_gaussian": {"loci": [["QB1"], ["QB2"]]}
          },
          "default_implementation": "drag_gaussian",
          "override_default_implementation": {}
        }
      }
    })");
  http_stub.queue_get(200, SINGLE_QUBIT_QUALITY_METRICS);

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(log_capture.str().find("Gate 'cz' reports loci of differing sizes"),
            std::string::npos);

  // Reporting the gate would flatten three sites under an arity of two, which
  // no caller can slice back into loci.
  EXPECT_EQ(Query_operation(session, "cz"), nullptr);

  auto *const prx = Query_operation(session, "prx");
  ASSERT_NE(prx, nullptr);
  const auto sites = Query_operation_sites(session, prx);
  EXPECT_EQ(sites.arity, 1U);
  EXPECT_EQ(sites.total_sites, 2U);
}

TEST_F(DeviceIntegrationMockTest, GateWithoutAnyLocusIsNotRegistered) {
  const ScopedLogCapture log_capture;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, R"({
      "calibration_set_id": "f0fb4be5-e913-4a04-8c94-18d1bd842def",
      "qubits": ["QB1", "QB2"],
      "computational_resonators": [],
      "gates": {
        "prx": {
          "implementations": {"drag_gaussian": {"loci": []}},
          "default_implementation": "drag_gaussian",
          "override_default_implementation": {}
        },
        "measure": {
          "implementations": {"constant": {"loci": [["QB1"], ["QB2"]]}},
          "default_implementation": "constant",
          "override_default_implementation": {}
        }
      }
    })");
  http_stub.queue_get(200, SINGLE_QUBIT_QUALITY_METRICS);

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(log_capture.str().find("Gate 'prx' reports no loci"),
            std::string::npos);

  // Reporting the gate would leave the property interface without an arity to
  // read off its first locus.
  EXPECT_EQ(Query_operation(session, "prx"), nullptr);

  auto *const measure = Query_operation(session, "measure");
  ASSERT_NE(measure, nullptr);
  const auto sites = Query_operation_sites(session, measure);
  EXPECT_EQ(sites.arity, 1U);
  EXPECT_EQ(sites.total_sites, 2U);
}

TEST_F(DeviceIntegrationMockTest, CoherenceTimesOutsideUint64RangeAreIgnored) {
  const ScopedLogCapture log_capture;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, get_dynamic_quantum_architectures_response);
  http_stub.queue_get(200, R"({
      "observations": [
        {
          "dut_field": "characterization.model.QB1.t1_time",
          "invalid": false,
          "value": 2e111
        },
        {
          "dut_field": "characterization.model.QB1.t2_time",
          "invalid": false,
          "value": -0.00001
        },
        {
          "dut_field": "characterization.model.QB2.t1_time",
          "invalid": false,
          "value": 0.00002
        }
      ]
    })");

  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(log_capture.str().find("characterization.model.QB1.t1_time"),
            std::string::npos);
  EXPECT_NE(log_capture.str().find("characterization.model.QB1.t2_time"),
            std::string::npos);

  const auto sites = Query_sites(session);
  ASSERT_EQ(sites.size(), 2U);
  uint64_t coherence_time = 0;
  EXPECT_EQ(IQM_QDMI_device_session_query_site_property(
                session, sites.front(), QDMI_SITE_PROPERTY_T1,
                sizeof(coherence_time), &coherence_time, nullptr),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_session_query_site_property(
                session, sites.front(), QDMI_SITE_PROPERTY_T2,
                sizeof(coherence_time), &coherence_time, nullptr),
            QDMI_ERROR_NOTSUPPORTED);

  // A representable value on another site is still reported.
  EXPECT_EQ(IQM_QDMI_device_session_query_site_property(
                session, sites.back(), QDMI_SITE_PROPERTY_T1,
                sizeof(coherence_time), &coherence_time, nullptr),
            QDMI_SUCCESS);
  EXPECT_EQ(coherence_time, 20U);
}

TEST_F(DeviceIntegrationMockTest, QueueLengthQueryContainsCxxExceptions) {
  queue_successful_initialization();
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);

  auto &get_hook = iqm::http::internal::Get_hooks().get;
  const auto expect_mapped_exception = [&](const std::exception_ptr &exception,
                                           const int expected_status) {
    get_hook = [exception](const auto &, const auto &, const auto &,
                           const auto &, const auto) -> cpr::Response {
      std::rethrow_exception(exception);
    };
    size_t queue_length = 0;
    EXPECT_EQ(IQM_QDMI_device_session_query_device_property(
                  session, QDMI_DEVICE_PROPERTY_QUEUELENGTH,
                  sizeof(queue_length), &queue_length, nullptr),
              expected_status);
  };

  expect_mapped_exception(
      std::make_exception_ptr(iqm::ClientAuthenticationError{"denied"}),
      QDMI_ERROR_PERMISSIONDENIED);
  expect_mapped_exception(std::make_exception_ptr(std::bad_alloc{}),
                          QDMI_ERROR_OUTOFMEM);
  expect_mapped_exception(
      std::make_exception_ptr(std::runtime_error{"transport failure"}),
      QDMI_ERROR_FATAL);
  expect_mapped_exception(std::make_exception_ptr(42), QDMI_ERROR_FATAL);
}

TEST_F(DeviceJobMockTest, JobSubmissionRejectsResponsesWithoutJobId) {
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 100;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);

  for (const auto *response :
       {R"({"queue_position": 3})", R"({"id": 5})", R"({"id": )"}) {
    http_stub.queue_post(200, response);
    EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_FATAL);
    const auto submissions = http_stub.post_urls().size();
    EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_BADSTATE);
    EXPECT_EQ(http_stub.post_urls().size(), submissions);

    IQM_QDMI_device_job_free(job);
    job = nullptr;
    ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
              QDMI_SUCCESS);
    ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
    ASSERT_EQ(
        IQM_QDMI_device_job_set_parameter(
            job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
        QDMI_SUCCESS);
  }
}

TEST_F(DeviceJobMockTest, MalformedProgramSubmissionReturnsAnErrorCode) {
  const auto *const invalid_circuit = R"({"invalid": json})";
  ASSERT_EQ(Set_program(job, strlen(invalid_circuit) + 1, invalid_circuit),
            QDMI_SUCCESS);
  EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_FATAL);

  for (
      const auto *program : {
          R"({"instructions":{}})",
          R"({"instructions":[{"name":"measure","locus":[],"args":{"key":"m"}}]})",
          R"({"instructions":[{"name":"measure","locus":["QB1"],"args":{"key":""}}]})",
          R"({"instructions":[{"name":"measure","locus":["QB1"],"args":{"key":"m"}},
                               {"name":"measure","locus":["QB2"],"args":{"key":"m"}}]})",
      }) {
    ASSERT_EQ(Set_program(job, strlen(program) + 1, program), QDMI_SUCCESS);
    EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_INVALIDARGUMENT);
  }
  EXPECT_TRUE(http_stub.post_bodies().empty());
}

TEST_F(DeviceJobMockTest, JobStatusRejectsResponsesWithoutStatus) {
  http_stub.queue_post(200, R"({"id": "job-123"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  http_stub.queue_get(200, R"({"id": "job-123"})");
  EXPECT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_ERROR_FATAL);

  http_stub.queue_get(200, R"({"status": []})");
  EXPECT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_ERROR_FATAL);

  http_stub.queue_get(200, R"({"status": )");
  EXPECT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_ERROR_FATAL);

  // An unreadable status response does not decide the fate of the job.
  http_stub.queue_get(200, R"({"status": "ready"})");
  EXPECT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_JOB_STATUS_DONE);
}

TEST_F(DeviceJobMockTest, HistogramResultsRejectMalformedCountsResponses) {
  http_stub.queue_post(200, R"({"id": "job-123"})");
  http_stub.queue_get(200, R"({"status": "ready"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  const auto expect_rejected = [this](const std::string &counts) {
    http_stub.queue_get(200, counts);
    size_t size = 0;
    EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                              0, nullptr, &size),
              QDMI_ERROR_FATAL);
  };

  expect_rejected(R"([{"counts":{"0":1}}])");
  expect_rejected(R"([{"measurement_keys":["m"]}])");
  // Values of the wrong type must be reported rather than retyped.
  expect_rejected(R"([{"measurement_keys":[0],"counts":{"0":4}}])");
  expect_rejected(R"([{"measurement_keys":["m"],"counts":{"0":"many"}}])");
  expect_rejected(R"([{"measurement_keys":["m"],"counts":{"0":1}}])");
  expect_rejected(R"([{"measurement_keys":[],"counts":{}}])");
  expect_rejected(
      R"([{"measurement_keys":["meas_2_0_0","meas_2_0_0"],"counts":{"00":1}}])");
  expect_rejected(R"([{"measurement_keys":["meas_2_0_0"],"counts":{"00":1}}])");
  expect_rejected(R"([{"measurement_keys":["meas_2_0_0"],"counts":{"2":1}}])");
  // An empty array is an out-of-range subscript on the leading result object.
  expect_rejected(R"([])");
  expect_rejected(R"([{"measurement_keys":)");
}

TEST_F(DeviceJobMockTest, ShotResultsRejectMalformedMeasurementResponses) {
  http_stub.queue_post(200, R"({"id": "job-123"})");
  http_stub.queue_get(200, R"({"status": "ready"})");
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  constexpr size_t shots = 1;
  ASSERT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM, sizeof(shots), &shots),
            QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  http_stub.queue_get(
      200, R"([{"measurement_keys":["meas_2_0_0"],"counts":{"0":1}}])");
  http_stub.queue_get(200, R"([{"meas_2_0_0": [[0)");
  size_t size = 0;
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &size),
            QDMI_ERROR_FATAL);
  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  EXPECT_EQ(status, QDMI_JOB_STATUS_DONE);
  http_stub.queue_get(200, R"([{"meas_2_0_0":[[0]]}])");
  EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS, 0,
                                            nullptr, &size),
            QDMI_SUCCESS);
  EXPECT_EQ(size, 2U);
  EXPECT_EQ(http_stub.post_bodies().size(), 1U);
}

TEST_F(DeviceJobMockTest, JobEntryPointsContainCxxExceptions) {
  auto &hooks = iqm::http::internal::Get_hooks();
  auto stub_get = hooks.get;
  auto stub_post = hooks.post;
  const auto throw_from_transport = [&](const std::exception_ptr &exception) {
    hooks.get = [exception](const auto &, const auto &, const auto &,
                            const auto &, const auto) -> cpr::Response {
      std::rethrow_exception(exception);
    };
    hooks.post = [exception](const auto &, const auto &, const auto &,
                             const auto &, const auto &,
                             const auto) -> cpr::Response {
      std::rethrow_exception(exception);
    };
  };
  const auto restore_transport = [&] {
    hooks.get = stub_get;
    hooks.post = stub_post;
  };
  const std::array<std::pair<std::exception_ptr, int>, 4> mappings{
      {
          {
              std::make_exception_ptr(iqm::ClientAuthenticationError{"denied"}),
              QDMI_ERROR_PERMISSIONDENIED,
          },
          {std::make_exception_ptr(std::bad_alloc{}), QDMI_ERROR_OUTOFMEM},
          {
              std::make_exception_ptr(std::runtime_error{"transport failure"}),
              QDMI_ERROR_FATAL,
          },
          {std::make_exception_ptr(42), QDMI_ERROR_FATAL},
      },
  };

  http_stub.queue_get(200); // Calibration support
  ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  for (const auto &[exception, expected_status] : mappings) {
    throw_from_transport(exception);
    EXPECT_EQ(IQM_QDMI_device_job_submit(job), expected_status);
    EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_BADSTATE);

    IQM_QDMI_device_job_free(job);
    job = nullptr;
    ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
              QDMI_SUCCESS);
    ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
    hooks.get = stub_get; // Only the submission POST should throw.
    EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job), expected_status);
    EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_ERROR_BADSTATE);

    IQM_QDMI_device_job_free(job);
    job = nullptr;
    ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
              QDMI_SUCCESS);
    ASSERT_EQ(Set_program(job, PRX_CZ_MEASURE_QB1), QDMI_SUCCESS);
  }

  restore_transport();
  http_stub.queue_post(200, R"({"id": "job-123"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit(job), QDMI_SUCCESS);

  QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
  for (const auto &[exception, expected_status] : mappings) {
    throw_from_transport(exception);
    EXPECT_EQ(IQM_QDMI_device_job_check(job, &status), expected_status);
    EXPECT_EQ(IQM_QDMI_device_job_cancel(job), expected_status);
  }

  restore_transport();
  http_stub.queue_get(200, R"({"status": "ready"})");
  ASSERT_EQ(IQM_QDMI_device_job_check(job, &status), QDMI_SUCCESS);
  ASSERT_EQ(status, QDMI_JOB_STATUS_DONE);

  for (const auto &[exception, expected_status] : mappings) {
    throw_from_transport(exception);
    size_t size = 0;
    EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                              0, nullptr, &size),
              expected_status);
  }
  restore_transport();
}

TEST_F(DeviceJobMockTest, CalibrationResultsRejectMalformedStatusResponses) {
  http_stub.queue_get(200);
  ASSERT_EQ(Set_program(job, strlen(TEST_CALIBRATION_CONFIG) + 1,
                        TEST_CALIBRATION_CONFIG),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id": )");
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_ERROR_FATAL);
  const auto submissions = http_stub.post_urls().size();
  EXPECT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_ERROR_BADSTATE);
  EXPECT_EQ(http_stub.post_urls().size(), submissions);

  IQM_QDMI_device_job_free(job);
  job = nullptr;
  ASSERT_EQ(IQM_QDMI_device_session_create_device_job(session, &job),
            QDMI_SUCCESS);
  ASSERT_EQ(Set_program(job, strlen(TEST_CALIBRATION_CONFIG) + 1,
                        TEST_CALIBRATION_CONFIG),
            QDMI_SUCCESS);
  http_stub.queue_post(200, R"({"id": "job-123"})");
  ASSERT_EQ(IQM_QDMI_device_job_submit_calibration(job), QDMI_SUCCESS);
  http_stub.queue_get(200, R"({"status": "ready"})");
  ASSERT_EQ(IQM_QDMI_device_job_wait(job, 0), QDMI_SUCCESS);

  const auto expect_rejected = [this](const std::string &calibration_status) {
    http_stub.queue_get(200, calibration_status);
    size_t size = 0;
    EXPECT_EQ(IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_CUSTOM1,
                                              0, nullptr, &size),
              QDMI_ERROR_FATAL);
  };

  expect_rejected(R"({"status":"ready"})");
  expect_rejected(R"({"result":{"success":true}})");
  expect_rejected(R"({"result":)");
}

// ============================================================================
// JOB HANDLING TESTS
// ============================================================================

} // namespace

TEST_F(DeviceJobMockTest, MalformedCircuitHandling) {
  // Test with invalid JSON circuit
  const auto *const invalid_circuit = R"({"invalid": json})";
  EXPECT_EQ(Set_program(job, strlen(invalid_circuit) + 1, invalid_circuit),
            QDMI_SUCCESS);

  // Test with empty circuit
  const auto *const empty_circuit = "";
  EXPECT_EQ(Set_program(job, strlen(empty_circuit) + 1, empty_circuit),
            QDMI_SUCCESS);
}

TEST_F(DeviceJobMockTest, ProviderJobConfiguration) {
  EXPECT_EQ(IQM_QDMI_device_job_submit(job), QDMI_ERROR_BADSTATE);
  EXPECT_EQ(IQM_QDMI_device_job_set_parameter(
                job, QDMI_DEVICE_JOB_PARAMETER_CUSTOM2, 0, nullptr),
            QDMI_ERROR_NOTSUPPORTED);
  EXPECT_EQ(IQM_QDMI_device_job_cancel(job), QDMI_ERROR_INVALIDARGUMENT);

  for (const auto format :
       {QDMI_PROGRAM_FORMAT_QIRBASESTRING, QDMI_PROGRAM_FORMAT_IQMJSON}) {
    EXPECT_EQ(
        IQM_QDMI_device_job_set_programs(job, format, 1, nullptr, nullptr),
        QDMI_SUCCESS);
  }
  for (const auto format : {
           QDMI_PROGRAM_FORMAT_QASM2,
           QDMI_PROGRAM_FORMAT_QASM3,
           QDMI_PROGRAM_FORMAT_QIRBASEMODULE,
           QDMI_PROGRAM_FORMAT_QIRADAPTIVESTRING,
           QDMI_PROGRAM_FORMAT_QIRADAPTIVEMODULE,
           QDMI_PROGRAM_FORMAT_QPY,
           QDMI_PROGRAM_FORMAT_CUSTOM1,
           QDMI_PROGRAM_FORMAT_CUSTOM2,
           QDMI_PROGRAM_FORMAT_CUSTOM3,
           QDMI_PROGRAM_FORMAT_CUSTOM4,
           QDMI_PROGRAM_FORMAT_CUSTOM5,
       }) {
    EXPECT_EQ(
        IQM_QDMI_device_job_set_programs(job, format, 1, nullptr, nullptr),
        QDMI_ERROR_NOTSUPPORTED);
  }

  // Zero shots cannot form a valid IQM circuit request.
  constexpr size_t zero_shots = 0;
  EXPECT_EQ(
      IQM_QDMI_device_job_set_parameter(job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM,
                                        sizeof(zero_shots), &zero_shots),
      QDMI_ERROR_INVALIDARGUMENT);

  // Test with very large shots number
  constexpr size_t large_shots = 1000000;
  EXPECT_EQ(
      IQM_QDMI_device_job_set_parameter(job, QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM,
                                        sizeof(large_shots), &large_shots),
      QDMI_SUCCESS);
}

TEST_F(DeviceTest, CalibrationSelectorValidatesInput) {
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4, 0, nullptr),
            QDMI_SUCCESS);
  constexpr auto invalid = "../default";
  EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4,
                strlen(invalid) + 1, invalid),
            QDMI_ERROR_INVALIDARGUMENT);
  for (const auto *invalid_uuid : {
           "f0fb4be5/e913-4a04-8c94-18d1bd842def",
           "f0fb4be5-e913-4a04-8c94-18d1bd842dez",
           "F0FB4BE5-E913-4A04-8C94-18D1BD842DEF",
       }) {
    EXPECT_EQ(IQM_QDMI_device_session_set_parameter(
                  session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4,
                  strlen(invalid_uuid) + 1, invalid_uuid),
              QDMI_ERROR_INVALIDARGUMENT);
  }
  constexpr auto unterminated = "f0fb4be5-e913-4a04-8c94-18d1bd842defx";
  EXPECT_EQ(
      IQM_QDMI_device_session_set_parameter(
          session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4, 37, unterminated),
      QDMI_ERROR_INVALIDARGUMENT);
}

TEST_F(DeviceIntegrationMockTest,
       SelectedCalibrationLoadsArchitectureAndMetrics) {
  constexpr auto selected = "4286b859-30a7-4036-8c25-1e42ddd85c0e";
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4,
                strlen(selected) + 1, selected),
            QDMI_SUCCESS);
  auto architecture =
      nlohmann::json::parse(get_dynamic_quantum_architectures_response);
  architecture["calibration_set_id"] = selected;
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, architecture.dump());
  http_stub.queue_get(200, get_calibration_set_quality_metrics_response);
  ASSERT_EQ(IQM_QDMI_device_session_init(session), QDMI_SUCCESS);
  EXPECT_NE(http_stub.get_urls().at(2).find(selected), std::string::npos);
  EXPECT_NE(http_stub.get_urls().at(3).find(selected), std::string::npos);
  std::array<char, 37> result{};
  ASSERT_EQ(IQM_QDMI_device_session_query_device_property(
                session, QDMI_DEVICE_PROPERTY_CUSTOM1, result.size(),
                result.data(), nullptr),
            QDMI_SUCCESS);
  EXPECT_STREQ(result.data(), selected);
}

TEST_F(DeviceIntegrationMockTest, SelectedCalibrationRejectsMismatch) {
  constexpr auto selected = "4286b859-30a7-4036-8c25-1e42ddd85c0e";
  ASSERT_EQ(IQM_QDMI_device_session_set_parameter(
                session, QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4,
                strlen(selected) + 1, selected),
            QDMI_SUCCESS);
  http_stub.queue_get(200, list_quantum_computers_response);
  http_stub.queue_get(200, get_static_quantum_architectures_response);
  http_stub.queue_get(200, get_dynamic_quantum_architectures_response);
  EXPECT_EQ(IQM_QDMI_device_session_init(session), QDMI_ERROR_FATAL);
  EXPECT_EQ(http_stub.get_urls().size(), 3U);
}
