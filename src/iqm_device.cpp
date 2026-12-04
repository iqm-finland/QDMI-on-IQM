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
 * @brief QDMI Device Implementation for the IQM Server API.
 * @details For the documentation of the functions, see the official
 * documentation at https://munich-quantum-software-stack.github.io/QDMI.
 */

#include "iqm_qdmi/calibration.h"
#include "iqm_qdmi/device.h"

#include "http_client.hpp"
#include "iqm_api_config.hpp"
#include "iqm_auth.hpp"
#include "logging.hpp"

#include "cpr/bearer.h"
#include "cpr/connection_pool.h"
#include "cpr/error.h"
#include "cpr/response.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef __cplusplus
#include <cstddef>
#else
#include <stddef.h>
#endif

struct IQM_QDMI_Operation_impl_d;
struct IQM_QDMI_Site_impl_d;

namespace {
enum class IQM_QDMI_DEVICE_SESSION_STATUS : uint8_t { ALLOCATED, INITIALIZED };

/**
 * @brief Transport, configuration, and device data shared by a session and its
 * jobs.
 */
struct Session_state {
  /// Base URL of the device.
  std::string base_url_;

  /// Authentication parameters
  std::optional<std::string> token_ = std::nullopt;
  std::optional<std::string> tokens_file_ = std::nullopt;

  /// Authentication manager
  std::unique_ptr<iqm::TokenManager> token_manager_;

  /// API configuration
  std::unique_ptr<iqm::APIConfig> api_config_;

  /// Timeout applied to each HTTP request made by this session.
  std::chrono::milliseconds request_timeout_ = std::chrono::hours{1};
  bool request_timeout_explicit_ = false;

  /// HTTP connection cache shared by requests belonging to this session.
  std::unique_ptr<cpr::ConnectionPool> connection_pool_ =
      std::make_unique<cpr::ConnectionPool>();

  /// Rate-limit quota this session's requests last saw, so they can slow down
  /// before the account's quota runs out.
  iqm::http::Rate_limit_budget rate_limit_;

  /// Session status
  IQM_QDMI_DEVICE_SESSION_STATUS session_status_ =
      IQM_QDMI_DEVICE_SESSION_STATUS::ALLOCATED;

  /// @brief Number of qubits on the device.
  /// @details Distinct from @c sites_.size(), which also counts the
  ///          computational resonators.
  size_t num_qubits_ = 0;

  /// Quantum computer ID
  std::optional<std::string> quantum_computer_id_ = std::nullopt;

  /// Quantum computer alias
  std::optional<std::string> quantum_computer_alias_ = std::nullopt;

  /// Optional calibration selected before session initialization.
  std::optional<std::string> requested_calibration_set_id_;

  /// Calibration set id
  std::string calibration_set_id_;

  /// Supports calibration jobs
  bool supports_calibration_jobs_ = false;

  /// Sites of the device
  std::vector<std::unique_ptr<IQM_QDMI_Site_impl_d>> sites_;
  std::vector<IQM_QDMI_Site_impl_d *> sites_ptr_;
  std::unordered_map<std::string, IQM_QDMI_Site_impl_d *> sites_map_;

  /// Site connectivity
  std::vector<std::pair<IQM_QDMI_Site_impl_d *, IQM_QDMI_Site_impl_d *>>
      connectivity_;

  /// Operations of the device
  std::vector<std::unique_ptr<IQM_QDMI_Operation_impl_d>> operations_;
  std::vector<IQM_QDMI_Operation_impl_d *> operations_ptr_;
  std::unordered_map<std::string, IQM_QDMI_Operation_impl_d *> operations_map_;
  std::unordered_map<IQM_QDMI_Operation_impl_d *,
                     std::vector<std::vector<IQM_QDMI_Site_impl_d *>>>
      operations_sites_map_;
  std::unordered_map<IQM_QDMI_Operation_impl_d *,
                     std::unordered_map<IQM_QDMI_Site_impl_d *, double>>
      operations_single_qubit_fidelity_map_;

  /// Hash for an ordered pair of sites.
  struct Pair_hash {
    /**
     * @brief Combine the hashes of both elements of a pair.
     * @param p Pair to hash
     * @return Hash value that depends on the order of the two elements
     */
    template <class T1, class T2>
    size_t operator()(const std::pair<T1, T2> &p) const {
      const size_t hash1 = std::hash<T1>{}(p.first);
      const size_t hash2 = std::hash<T2>{}(p.second);
      // Golden-ratio mixing as in boost::hash_combine, sized to the hash
      // width. A plain XOR gives (a, b) and (b, a) the same hash, and the
      // two-qubit fidelity map holds both orderings of neighbouring sites, so
      // every such pair lands in one bucket. Key equality still tells them
      // apart; this only keeps the buckets from degenerating into lists.
      constexpr auto golden_ratio = static_cast<size_t>(
          sizeof(size_t) >= 8 ? 0x9e37'79b9'7f4a'7c15ULL : 0x9e37'79b9ULL);
      return hash1 ^ (hash2 + golden_ratio + (hash1 << 6U) + (hash1 >> 2U));
    }
  };

  std::unordered_map<IQM_QDMI_Operation_impl_d *,
                     std::unordered_map<std::pair<IQM_QDMI_Site_impl_d *,
                                                  IQM_QDMI_Site_impl_d *>,
                                        double, Pair_hash>>
      operations_two_qubit_fidelity_map_;
};
} // namespace

/// The caller and each outstanding job independently own the session state.
struct IQM_QDMI_Device_Session_impl_d {
  std::shared_ptr<Session_state> state_ = std::make_shared<Session_state>();
};

/**
 * @brief Implementation of the IQM_QDMI_Device_Job structure.
 */
struct IQM_QDMI_Device_Job_impl_d {
  /// The session this job belongs to.
  std::shared_ptr<Session_state> session_;
  /// The job ID as returned by the API.
  std::string job_id_;
  /// Whether this handle was opened for an existing remote job.
  bool retrieved_ = false;
  /// Whether the job was submitted through the calibration extension.
  bool calibration_ = false;
  /// The program format used for this job.
  QDMI_Program_Format program_format_ = QDMI_PROGRAM_FORMAT_IQMJSON;
  /// Programs in submission order, each including its text terminator.
  std::vector<std::string> programs_;
  /// Whether the format can be recovered from a retrieved job.
  bool format_known_ = true;
  /// The number of shots to execute for a quantum circuit job.
  std::optional<size_t> num_shots_;
  /// IQM iteration ID of the reservation this circuit runs in.
  std::optional<std::string> iteration_id_;
  /// Only the creating job may release the reservation on free.
  bool owns_iteration_ = false;
  /// Optional IQM run-request fields supplied through CUSTOM1.
  nlohmann::json run_request_options_ = nlohmann::json::object();
  /// Cached results for one circuit, independent of its siblings.
  struct Program_results {
    /// Native measurement keys and widths in instruction/locus order.
    std::optional<std::vector<std::pair<std::string, size_t>>> output_layout;
    std::map<std::string, size_t> counts;
    std::optional<std::vector<std::string>> measurement_keys;
    std::optional<std::vector<std::string>> shots;
  };
  std::vector<Program_results> results_;
  /// The new calibration set ID after a successful calibration.
  std::string new_calibration_set_id_;
  /// The status of the job.
  QDMI_Job_Status status_ = QDMI_JOB_STATUS_CREATED;
  /// The number of jobs ahead while this job is queued.
  std::optional<size_t> queue_position_ = std::nullopt;
};

/**
 * @brief Implementation of the IQM_QDMI_Device_Site structure.
 */
struct IQM_QDMI_Site_impl_d {
  std::string name_;
  size_t id_{};
  uint64_t t1_{};
  uint64_t t2_{};
};

/**
 * @brief Implementation of the IQM_QDMI_Device_Operation structure.
 */
struct IQM_QDMI_Operation_impl_d {
  std::string name_;
  std::string implementation_;
};

// NOLINTBEGIN(bugprone-macro-parentheses)
#define ADD_SINGLE_VALUE_PROPERTY(prop_name, prop_type, prop_value, prop,      \
                                  size, value, size_ret)                       \
  {                                                                            \
    if ((prop) == (prop_name)) {                                               \
      if ((value) != nullptr) {                                                \
        if ((size) < sizeof(prop_type)) {                                      \
          return QDMI_ERROR_INVALIDARGUMENT;                                   \
        }                                                                      \
        *static_cast<prop_type *>(value) = prop_value;                         \
      }                                                                        \
      if ((size_ret) != nullptr) {                                             \
        *size_ret = sizeof(prop_type);                                         \
      }                                                                        \
      return QDMI_SUCCESS;                                                     \
    }                                                                          \
  }

#define ADD_STRING_PROPERTY(prop_name, prop_value, prop, size, value,          \
                            size_ret)                                          \
  {                                                                            \
    if ((prop) == (prop_name)) {                                               \
      if ((value) != nullptr) {                                                \
        if ((size) < strlen(prop_value) + 1) {                                 \
          return QDMI_ERROR_INVALIDARGUMENT;                                   \
        }                                                                      \
        strncpy(static_cast<char *>(value), prop_value, size);                 \
        static_cast<char *>(value)[size - 1] = '\0';                           \
      }                                                                        \
      if ((size_ret) != nullptr) {                                             \
        *size_ret = strlen(prop_value) + 1;                                    \
      }                                                                        \
      return QDMI_SUCCESS;                                                     \
    }                                                                          \
  }

#define ADD_LIST_PROPERTY(prop_name, prop_type, prop_values, prop, size,       \
                          value, size_ret)                                     \
  {                                                                            \
    if ((prop) == (prop_name)) {                                               \
      if ((value) != nullptr) {                                                \
        if ((size) < (prop_values).size() * sizeof(prop_type)) {               \
          return QDMI_ERROR_INVALIDARGUMENT;                                   \
        }                                                                      \
        memcpy(static_cast<void *>(value),                                     \
               static_cast<const void *>((prop_values).data()),                \
               (prop_values).size() * sizeof(prop_type));                      \
      }                                                                        \
      if ((size_ret) != nullptr) {                                             \
        *size_ret = (prop_values).size() * sizeof(prop_type);                  \
      }                                                                        \
      return QDMI_SUCCESS;                                                     \
    }                                                                          \
  }

// NOLINTEND(bugprone-macro-parentheses)

int IQM_QDMI_device_initialize() { return QDMI_SUCCESS; }

int IQM_QDMI_device_finalize() { return QDMI_SUCCESS; }

int IQM_QDMI_device_session_alloc(IQM_QDMI_Device_Session *session) try {
  if (session == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  *session = nullptr;
  auto allocated = std::make_unique<IQM_QDMI_Device_Session_impl_d>();
  LOG_INFO("Allocated new device session");
  *session = allocated.release();
  return QDMI_SUCCESS;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

namespace {
std::optional<std::string> Get_nonempty_env_var(const char *name) {
  if (const char *value = std::getenv(name);
      value != nullptr && value[0] != '\0') {
    return std::string{value};
  }
  return std::nullopt;
}

void Apply_environment_session_defaults(Session_state *session) {
  auto env_base_url = Get_nonempty_env_var("IQM_SERVER_URL");
  if (!env_base_url.has_value()) {
    env_base_url = Get_nonempty_env_var("IQM_BASE_URL");
  }
  LOG_DEBUG(std::string("IQM_SERVER_URL/IQM_BASE_URL environment default is ") +
            (env_base_url.has_value() ? "set" : "unset"));
  if (session->base_url_.empty() && env_base_url.has_value()) {
    session->base_url_ = *env_base_url;
  }

  if (session->quantum_computer_id_.has_value() ||
      session->quantum_computer_alias_.has_value()) {
    return;
  }

  const auto env_qc_id = Get_nonempty_env_var("IQM_QC_ID");
  LOG_DEBUG(std::string("IQM_QC_ID environment default is ") +
            (env_qc_id.has_value() ? "set" : "unset"));
  if (env_qc_id.has_value()) {
    session->quantum_computer_id_ = env_qc_id;
  }

  auto env_qc_alias = Get_nonempty_env_var("IQM_QUANTUM_COMPUTER");
  if (!env_qc_alias.has_value()) {
    env_qc_alias = Get_nonempty_env_var("IQM_QC_ALIAS");
  }
  LOG_DEBUG(
      std::string("IQM_QUANTUM_COMPUTER/IQM_QC_ALIAS environment default is ") +
      (env_qc_alias.has_value() ? "set" : "unset"));
  if (env_qc_alias.has_value()) {
    session->quantum_computer_alias_ = std::move(env_qc_alias);
  }
}

int Process_static_quantum_architecture(Session_state *session) {
  LOG_INFO("Processing static quantum architecture");

  const auto qc_list_url =
      session->api_config_->url(iqm::API_ENDPOINT::GET_QUANTUM_COMPUTERS);
  const auto bearer_token = session->token_manager_->get_bearer_token();
  const auto qc_list_response =
      iqm::http::Get(qc_list_url, bearer_token, *session->connection_pool_,
                     session->request_timeout_, &session->rate_limit_);
  if (const auto status = iqm::http::Handle_response(qc_list_response);
      status != QDMI_SUCCESS) {
    return status;
  }
  LOG_DEBUG("Received quantum computers response: " + qc_list_response.text);
  const auto json_response = nlohmann::json::parse(
      qc_list_response.text, nullptr, false); // NOLINT(misc-include-cleaner)
  if (json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the quantum computers response");
    return QDMI_ERROR_FATAL;
  }

  // Extract the quantum_computers array from the response
  if (!json_response.contains("quantum_computers") ||
      !json_response["quantum_computers"].is_array() ||
      json_response["quantum_computers"].empty()) {
    LOG_ERROR("No quantum computers available or invalid response format");
    return QDMI_ERROR_FATAL;
  }

  const auto &json_qc_list = json_response["quantum_computers"];

  // Select quantum computer: use `quantum_computer_id_` or
  // `quantum_computer_alias_` if set, otherwise use first available
  if (session->quantum_computer_id_.has_value()) {
    const std::string &qc_id = session->quantum_computer_id_.value();
    // Search for the specified quantum computer by ID
    bool found = false;
    for (const auto &qc : json_qc_list) {
      if (qc.at("id").get<std::string>() == qc_id) {
        found = true;
        session->quantum_computer_alias_ = qc.at("alias").get<std::string>();
        break;
      }
    }
    if (!found) {
      LOG_ERROR("Quantum computer ID '" + qc_id + "' not found");
      return QDMI_ERROR_FATAL;
    }
  } else if (session->quantum_computer_alias_.has_value()) {
    const std::string &qc_alias = session->quantum_computer_alias_.value();
    // Search for the specified quantum computer by alias
    bool found = false;
    for (const auto &qc : json_qc_list) {
      if (qc.at("alias").get<std::string>() == qc_alias) {
        session->quantum_computer_id_ = qc.at("id").get<std::string>();
        found = true;
        break;
      }
    }
    if (!found) {
      LOG_ERROR("Quantum computer alias '" + qc_alias + "' not found");
      return QDMI_ERROR_FATAL;
    }
  } else {
    // Use first available quantum computer
    const auto &qc = json_qc_list[0];
    session->quantum_computer_id_ = qc.at("id").get<std::string>();
    session->quantum_computer_alias_ = qc.at("alias").get<std::string>();
  }
  LOG_INFO("Using quantum computer ID: " + *session->quantum_computer_id_);
  LOG_INFO("Using quantum computer alias: " +
           *session->quantum_computer_alias_);

  const auto arch_url = session->api_config_->url(
      iqm::API_ENDPOINT::GET_STATIC_QUANTUM_ARCHITECTURE,
      *session->quantum_computer_alias_);
  const auto arch_response =
      iqm::http::Get(arch_url, bearer_token, *session->connection_pool_,
                     session->request_timeout_, &session->rate_limit_);
  if (const auto status = iqm::http::Handle_response(arch_response);
      status != QDMI_SUCCESS) {
    return status;
  }
  LOG_DEBUG("Received quantum architecture response: " + arch_response.text);
  const auto arch_array = nlohmann::json::parse(
      arch_response.text, nullptr, false); // NOLINT(misc-include-cleaner)
  if (arch_array.is_discarded()) {
    LOG_ERROR("Failed to parse the static quantum architecture response");
    return QDMI_ERROR_FATAL;
  }

  // Extract first element from array (API returns array with single object)
  if (!arch_array.is_array() || arch_array.empty()) {
    LOG_ERROR("Invalid static quantum architecture response format");
    return QDMI_ERROR_FATAL;
  }
  const auto &architecture = arch_array[0];

  const auto &qubits = architecture.at("qubits");
  const auto num_qubits = qubits.size();
  session->num_qubits_ = num_qubits;
  LOG_INFO("Found " + std::to_string(num_qubits) + " qubits");

  std::vector<std::string> computational_resonators;
  if (architecture.contains("computational_resonators") &&
      architecture["computational_resonators"].is_array()) {
    const auto &resonators = architecture["computational_resonators"];
    computational_resonators.reserve(resonators.size());
    for (const auto &resonator : resonators) {
      computational_resonators.emplace_back(resonator.get<std::string>());
    }
  }
  LOG_INFO("Found " + std::to_string(computational_resonators.size()) +
           " computational resonators");

  const auto total_sites = num_qubits + computational_resonators.size();
  session->sites_.reserve(total_sites);
  session->sites_ptr_.reserve(total_sites);
  session->sites_map_.reserve(total_sites);

  const auto add_site = [&](const std::string &site_name, size_t site_index) {
    auto &site =
        session->sites_.emplace_back(std::make_unique<IQM_QDMI_Site_impl_d>());
    site->name_ = site_name;
    site->id_ = site_index;
    session->sites_ptr_.emplace_back(site.get());
    session->sites_map_[site->name_] = site.get();
  };

  for (size_t i = 0; i < num_qubits; ++i) {
    add_site(qubits.at(i).get<std::string>(), i);
  }
  for (size_t i = 0; i < computational_resonators.size(); ++i) {
    add_site(computational_resonators[i], num_qubits + i);
  }

  const auto &connectivity = architecture.at("connectivity");
  const auto num_edges = connectivity.size();
  LOG_INFO("Found " + std::to_string(num_edges) + " connectivity edges");
  session->connectivity_.reserve(num_edges * 2);
  for (const auto &edge : connectivity) {
    const auto site_name1 = edge.at(0).get<std::string>();
    const auto site_name2 = edge.at(1).get<std::string>();
    const auto site1_it = session->sites_map_.find(site_name1);
    const auto site2_it = session->sites_map_.find(site_name2);
    if (site1_it == session->sites_map_.end() ||
        site2_it == session->sites_map_.end()) {
      LOG_ERROR("Connectivity references unknown site: " + site_name1 +
                std::string(" - ").append(site_name2));
      return QDMI_ERROR_FATAL;
    }
    auto *site1 = site1_it->second;
    auto *site2 = site2_it->second;
    session->connectivity_.emplace_back(site1, site2);
    session->connectivity_.emplace_back(site2, site1);
  }
  return QDMI_SUCCESS;
}

/**
 * @brief Check that a gate's loci can be described through QDMI.
 *
 * The operation property interface reports a single arity for the whole gate
 * and flattens every locus into one site list, so loci that disagree on their
 * size cannot be sliced apart again by a caller, and a gate without loci has
 * no arity to report at all.
 *
 * @param gate_name The gate the loci belong to.
 * @param loci The loci taken from the dynamic quantum architecture.
 * @return True when every locus holds the same non-zero number of sites.
 */
bool Loci_are_describable(
    const std::string &gate_name,
    const std::vector<std::vector<IQM_QDMI_Site_impl_d *>> &loci) {
  if (loci.empty()) {
    LOG_ERROR("Gate '" + gate_name + "' reports no loci; skipping the gate");
    return false;
  }
  const auto arity = loci.front().size();
  if (arity == 0) {
    LOG_ERROR("Gate '" + gate_name +
              "' reports a locus without sites; skipping the gate");
    return false;
  }
  if (std::ranges::any_of(
          loci, [arity](const auto &locus) { return locus.size() != arity; })) {
    LOG_ERROR("Gate '" + gate_name +
              "' reports loci of differing sizes where " +
              std::to_string(arity) +
              " site(s) are expected throughout; skipping the gate");
    return false;
  }
  return true;
}

int Process_calibrated_gates(Session_state *session) {
  LOG_INFO("Processing calibrated gates");
  const auto bearer_token = session->token_manager_->get_bearer_token();
  const auto dyn_arch_url = session->api_config_->url(
      iqm::API_ENDPOINT::GET_DYNAMIC_QUANTUM_ARCHITECTURE,
      *session->quantum_computer_alias_, session->calibration_set_id_);
  const auto dyn_arch_response =
      iqm::http::Get(dyn_arch_url, bearer_token, *session->connection_pool_,
                     session->request_timeout_, &session->rate_limit_);
  if (const auto status = iqm::http::Handle_response(dyn_arch_response);
      status != QDMI_SUCCESS) {
    return status;
  }
  LOG_DEBUG("Received dynamic quantum architecture response: " +
            dyn_arch_response.text);
  const auto dynamic_architecture =
      nlohmann::json::parse(dyn_arch_response.text, nullptr, false);
  if (dynamic_architecture.is_discarded()) {
    LOG_ERROR("Failed to parse the dynamic quantum architecture response");
    return QDMI_ERROR_FATAL;
  }

  const auto resolved_id =
      dynamic_architecture.at("calibration_set_id").get<std::string>();
  if (resolved_id.empty() ||
      (session->requested_calibration_set_id_.has_value() &&
       resolved_id != *session->requested_calibration_set_id_)) {
    LOG_ERROR("Server returned a different calibration set than requested");
    return QDMI_ERROR_FATAL;
  }
  session->calibration_set_id_ = resolved_id;
  LOG_INFO("Using calibration set ID: " + session->calibration_set_id_);

  const auto &gates = dynamic_architecture.at("gates");
  session->operations_.reserve(gates.size());
  session->operations_map_.reserve(gates.size());
  for (const auto &[gate_name, gate_details] : gates.items()) {
    if (gate_name == "cc_prx" || gate_name == "reset_wait" ||
        gate_name == "measure_fidelity") {
      LOG_DEBUG("Skipping unsupported gate: " + gate_name);
      continue; // Skip unsupported gates
    }
    LOG_DEBUG("Processing gate: " + gate_name);

    const auto default_implementation =
        gate_details.at("default_implementation").get<std::string>();
    const auto &qubit_lists = gate_details.at("implementations")
                                  .at(default_implementation)
                                  .at("loci");

    std::vector<std::vector<IQM_QDMI_Site_impl_d *>> loci;
    loci.reserve(qubit_lists.size());
    for (const auto &qubit_list : qubit_lists) {
      auto &locus = loci.emplace_back();
      locus.reserve(qubit_list.size());
      for (const auto &qubit : qubit_list) {
        const auto site_name = qubit.get<std::string>();
        const auto site_it = session->sites_map_.find(site_name);
        if (site_it == session->sites_map_.end()) [[unlikely]] {
          std::string msg = "Operation '";
          msg += gate_name;
          msg += "' references unknown site '";
          msg += site_name;
          msg += '\'';
          LOG_ERROR(msg);
          return QDMI_ERROR_FATAL;
        }
        locus.emplace_back(site_it->second);
      }
    }

    // The operation is only registered once its loci can be reported, so that
    // the property interface never sees a gate it cannot describe.
    if (!Loci_are_describable(gate_name, loci)) {
      continue;
    }

    auto &operation = session->operations_.emplace_back(
        std::make_unique<IQM_QDMI_Operation_impl_d>());
    operation->name_ = gate_name;
    operation->implementation_ = default_implementation;
    session->operations_ptr_.emplace_back(operation.get());
    session->operations_map_[gate_name] = operation.get();
    session->operations_sites_map_[operation.get()] = std::move(loci);
  }
  return QDMI_SUCCESS;
}

/**
 * @brief Convert a coherence time reported in seconds to whole microseconds.
 * @param key The quality metric the value came from.
 * @param seconds The value the server reported for that metric.
 * @return The value in microseconds, or `std::nullopt` when it is negative,
 * not finite, or too large for a `uint64_t`.
 */
std::optional<uint64_t> Coherence_time_in_microseconds(const std::string &key,
                                                       double seconds) {
  const auto microseconds = seconds * 1e6;
  const auto upper_bound =
      static_cast<double>(std::numeric_limits<uint64_t>::max());
  // A value below one microsecond truncates to zero, which the site property
  // interface already uses to mean that no coherence time was reported.
  if (!std::isfinite(microseconds) || microseconds < 1.0 ||
      microseconds >= upper_bound) {
    LOG_ERROR("Metric '" + key +
              "' reports a value no coherence time can represent; ignoring it");
    return std::nullopt;
  }
  return static_cast<uint64_t>(microseconds);
}

/**
 * @brief Check that a gate's loci hold the number of sites the gate acts on.
 *
 * Every locus of a registered gate holds the same number of sites, so the
 * first one speaks for all of them.
 *
 * @param gate_name The gate the loci belong to.
 * @param loci The loci taken from the dynamic quantum architecture.
 * @param arity The number of sites the gate acts on.
 * @return True when the loci hold exactly @p arity sites each.
 */
bool Gate_has_arity(
    const std::string &gate_name,
    const std::vector<std::vector<IQM_QDMI_Site_impl_d *>> &loci,
    size_t arity) {
  if (!loci.empty() && loci.front().size() == arity) [[likely]] {
    return true;
  }
  LOG_ERROR("Gate '" + gate_name + "' reports loci of " +
            std::to_string(loci.empty() ? 0 : loci.front().size()) +
            " site(s) where " + std::to_string(arity) +
            " are expected; skipping its quality metrics");
  return false;
}

int Process_calibration_metrics(Session_state *session) {
  LOG_INFO(
      "Processing calibration set quality metrics for calibration set ID: " +
      session->calibration_set_id_);
  const auto calibration_url = session->api_config_->url(
      iqm::API_ENDPOINT::GET_CALIBRATION_SET_QUALITY_METRICS,
      *session->quantum_computer_alias_, session->calibration_set_id_);
  const auto bearer_token = session->token_manager_->get_bearer_token();
  const auto calibration_response =
      iqm::http::Get(calibration_url, bearer_token, *session->connection_pool_,
                     session->request_timeout_, &session->rate_limit_);
  if (const auto status = iqm::http::Handle_response(calibration_response);
      status != QDMI_SUCCESS) {
    return status;
  }
  LOG_DEBUG("Received calibration set quality metrics response: " +
            calibration_response.text);
  const auto calibration_json_response =
      nlohmann::json::parse(calibration_response.text, nullptr, false);
  if (calibration_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the calibration set quality metrics response");
    return QDMI_ERROR_FATAL;
  }

  const auto &observations = calibration_json_response.at("observations");
  auto metrics = std::unordered_map<std::string, double>{};
  for (const auto &observation : observations) {
    // Only observations that are explicitly marked invalid are skipped.
    if (observation.value("invalid", false)) {
      continue;
    }
    const auto &dut_field = observation.at("dut_field").get<std::string>();
    const auto value = observation.at("value").get<double>();
    metrics[dut_field] = value;
  }

  for (const auto &qubit : session->sites_) {
    const std::string t1_key =
        "characterization.model." + qubit->name_ + ".t1_time";
    if (const auto t1_value = metrics.find(t1_key); t1_value != metrics.end()) {
      if (const auto t1 =
              Coherence_time_in_microseconds(t1_key, t1_value->second)) {
        qubit->t1_ = *t1;
      }
    }
    const std::string t2_key =
        "characterization.model." + qubit->name_ + ".t2_time";
    if (const auto t2_value = metrics.find(t2_key); t2_value != metrics.end()) {
      if (const auto t2 =
              Coherence_time_in_microseconds(t2_key, t2_value->second)) {
        qubit->t2_ = *t2;
      }
    }
  }

  for (const auto &operation : session->operations_) {
    const auto &name = operation->name_;
    const auto &qubit_lists = session->operations_sites_map_[operation.get()];
    if (name == "measure") {
      if (!Gate_has_arity(name, qubit_lists, 1)) {
        continue;
      }
      auto &single_qubit_fidelity_map =
          session->operations_single_qubit_fidelity_map_[operation.get()];
      const std::string measure_key =
          "metrics.ssro.measure." + operation->implementation_ + ".";
      single_qubit_fidelity_map.reserve(qubit_lists.size());
      for (const auto &qubit_list : qubit_lists) {
        const auto &qubit = qubit_list[0];
        const auto measure_qubit_key = measure_key + qubit->name_ + ".fidelity";
        if (const auto metric = metrics.find(measure_qubit_key);
            metric != metrics.end()) {
          single_qubit_fidelity_map[qubit] = metric->second;
        }
      }
    }
    if (name == "prx") {
      if (!Gate_has_arity(name, qubit_lists, 1)) {
        continue;
      }
      auto &single_qubit_fidelity_map =
          session->operations_single_qubit_fidelity_map_[operation.get()];
      const std::string prx_key =
          "metrics.rb.prx." + operation->implementation_ + ".";
      single_qubit_fidelity_map.reserve(qubit_lists.size());
      for (const auto &qubit_list : qubit_lists) {
        const auto &qubit = qubit_list[0];
        const auto measure_qubit_key =
            prx_key + qubit->name_ + ".fidelity:par=d2";
        if (const auto metric = metrics.find(measure_qubit_key);
            metric != metrics.end()) {
          single_qubit_fidelity_map[qubit] = metric->second;
        }
      }
    }
    if (name == "cz") {
      if (!Gate_has_arity(name, qubit_lists, 2)) {
        continue;
      }
      auto &two_qubit_fidelity_map =
          session->operations_two_qubit_fidelity_map_[operation.get()];
      const std::string cz_key =
          "metrics.irb.cz." + operation->implementation_ + ".";
      two_qubit_fidelity_map.reserve(qubit_lists.size());
      for (const auto &qubit_list : qubit_lists) {
        const auto &qubit1 = qubit_list[0];
        const auto &qubit2 = qubit_list[1];
        const auto cz_qubit_key =
            cz_key + qubit1->name_ + "__" + qubit2->name_ + ".fidelity:par=d2";
        if (const auto metric = metrics.find(cz_qubit_key);
            metric != metrics.end()) {
          two_qubit_fidelity_map[std::make_pair(qubit1, qubit2)] =
              metric->second;
        }
      }
    }
  }
  return QDMI_SUCCESS;
}

int Initialize_device_session(Session_state *session) {
  LOG_INFO("Initializing device session");
  Apply_environment_session_defaults(session);
  if (session->base_url_.empty()) {
    LOG_ERROR("Base URL not set");
    return QDMI_ERROR_FATAL;
  }
  session->api_config_ = std::make_unique<iqm::APIConfig>(session->base_url_);

  session->token_manager_ = std::make_unique<iqm::TokenManager>(
      session->token_, session->tokens_file_);
  session->session_status_ = IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED;

  // Get the static quantum architecture via a GET request
  if (const auto ret = Process_static_quantum_architecture(session);
      ret != QDMI_SUCCESS) {
    return ret;
  }

  session->calibration_set_id_ =
      session->requested_calibration_set_id_.value_or("default");
  if (const auto ret = Process_calibrated_gates(session); ret != QDMI_SUCCESS) {
    return ret;
  }
  if (const auto ret = Process_calibration_metrics(session);
      ret != QDMI_SUCCESS) {
    return ret;
  }

  LOG_INFO("Checking whether calibration jobs are supported");
  const auto cocos_health_url =
      session->api_config_->url(iqm::API_ENDPOINT::COCOS_HEALTH);
  const auto cocos_health_response = iqm::http::Get(
      cocos_health_url, session->token_manager_->get_bearer_token(),
      *session->connection_pool_, session->request_timeout_,
      &session->rate_limit_);
  const auto status = iqm::http::Handle_response(
      cocos_health_response, iqm::http::ERROR_LOG_POLICY::LOG_AS_DEBUG);
  session->supports_calibration_jobs_ = (status == QDMI_SUCCESS);
  if (!session->supports_calibration_jobs_) {
    LOG_DEBUG("Calibration jobs are unavailable on this backend; "
              "optional COCOS health check failed");
  }

  LOG_INFO("Device session initialized successfully");
  return QDMI_SUCCESS;
}
} // namespace

int IQM_QDMI_device_session_init(IQM_QDMI_Device_Session handle) try {
  auto *session = handle == nullptr ? nullptr : handle->state_.get();
  if (session == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ == IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    LOG_ERROR("Session is already initialized");
    return QDMI_ERROR_BADSTATE;
  }

  auto initialized = Session_state{};
  initialized.base_url_ = session->base_url_;
  initialized.token_ = session->token_;
  initialized.tokens_file_ = session->tokens_file_;
  initialized.request_timeout_explicit_ = session->request_timeout_explicit_;
  initialized.request_timeout_ = session->request_timeout_;
  initialized.connection_pool_ =
      std::make_unique<cpr::ConnectionPool>(*session->connection_pool_);
  initialized.quantum_computer_id_ = session->quantum_computer_id_;
  initialized.quantum_computer_alias_ = session->quantum_computer_alias_;
  initialized.requested_calibration_set_id_ =
      session->requested_calibration_set_id_;
  if (const auto status = Initialize_device_session(&initialized);
      status != QDMI_SUCCESS) {
    return status;
  }

  static_assert(noexcept(*session = std::move(initialized)));
  *session = std::move(initialized);
  return QDMI_SUCCESS;
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

void IQM_QDMI_device_session_free(IQM_QDMI_Device_Session session) {
  if (session == nullptr) {
    return;
  }
  LOG_INFO("Freeing device session");
  delete session;
}

namespace {
bool Canonical_uuid(const std::string_view id) {
  if (id.size() != 36) {
    return false;
  }
  for (size_t i = 0; i < id.size(); ++i) {
    const char c = id[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') {
        return false;
      }
    } else if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) {
      return false;
    }
  }
  return true;
}

int Set_uuid(std::optional<std::string> &destination, const size_t size,
             const void *value) {
  if (value != nullptr) {
    const auto *text = static_cast<const char *>(value);
    if (size != 37 || text[36] != '\0' ||
        !Canonical_uuid(std::string_view{text, 36})) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    destination = std::string{text, 36};
  }
  return QDMI_SUCCESS;
}

std::optional<std::chrono::milliseconds>
Parse_request_timeout(const size_t size, const void *value) {
  uint64_t milliseconds = 0;
  if (size == sizeof(milliseconds)) {
    std::memcpy(&milliseconds, value, sizeof(milliseconds));
  } else {
    constexpr std::string_view prefix{"timeout_ms:"};
    const auto text = std::string_view{static_cast<const char *>(value), size};
    if (text.size() <= prefix.size() + 1 || !text.starts_with(prefix) ||
        text.back() != '\0' || text[prefix.size()] < '1' ||
        text[prefix.size()] > '9') {
      return std::nullopt;
    }
    const auto *end = text.data() + text.size() - 1;
    if (const auto parsed =
            std::from_chars(text.data() + prefix.size(), end, milliseconds);
        parsed.ec != std::errc{} || parsed.ptr != end) {
      return std::nullopt;
    }
  }
  if (milliseconds == 0 ||
      std::cmp_greater(milliseconds,
                       std::chrono::milliseconds::max().count())) {
    return std::nullopt;
  }
  return std::chrono::milliseconds{
      static_cast<std::chrono::milliseconds::rep>(milliseconds)};
}
} // namespace

int IQM_QDMI_device_session_set_parameter(IQM_QDMI_Device_Session handle,
                                          QDMI_Device_Session_Parameter param,
                                          const size_t size,
                                          const void *value) try {
  auto *session = handle == nullptr ? nullptr : handle->state_.get();
  if (session == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(param, QDMI_DEVICE_SESSION_PARAMETER)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::ALLOCATED) {
    LOG_ERROR("Setting session parameter in wrong state");
    return QDMI_ERROR_BADSTATE;
  }
  std::optional<std::string> *value_str = nullptr;
  switch (param) {
  case QDMI_DEVICE_SESSION_PARAMETER_BASEURL:
    if (value != nullptr) {
      session->base_url_ =
          std::string(static_cast<const char *>(value), size - 1);
    }
    return QDMI_SUCCESS;
  case QDMI_DEVICE_SESSION_PARAMETER_TOKEN:
    value_str = &session->token_;
    break;
  case QDMI_DEVICE_SESSION_PARAMETER_AUTHFILE:
    value_str = &session->tokens_file_;
    break;
  case QDMI_DEVICE_SESSION_PARAMETER_CUSTOM1:
    value_str = &session->quantum_computer_id_;
    break;
  case QDMI_DEVICE_SESSION_PARAMETER_CUSTOM2:
    value_str = &session->quantum_computer_alias_;
    break;
  case QDMI_DEVICE_SESSION_PARAMETER_CUSTOM3: {
    if (value == nullptr) {
      return QDMI_SUCCESS;
    }
    const auto timeout = Parse_request_timeout(size, value);
    if (!timeout.has_value()) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    session->request_timeout_ = *timeout;
    session->request_timeout_explicit_ = true;
    return QDMI_SUCCESS;
  }
  case QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4:
    return Set_uuid(session->requested_calibration_set_id_, size, value);
  default:
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (value != nullptr) {
    *value_str = std::string(static_cast<const char *>(value), size - 1);
  }
  return QDMI_SUCCESS;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

int IQM_QDMI_device_session_create_device_job(IQM_QDMI_Device_Session handle,
                                              IQM_QDMI_Device_Job *job) {
  const auto *session = handle == nullptr ? nullptr : handle->state_.get();
  if (session == nullptr || job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    LOG_ERROR("Creating job in wrong state");
    return QDMI_ERROR_BADSTATE;
  }

  *job = new IQM_QDMI_Device_Job_impl_d;
  (*job)->session_ = handle->state_;
  (*job)->status_ = QDMI_JOB_STATUS_CREATED;
  LOG_INFO("Created new device job");
  return QDMI_SUCCESS;
}

namespace {
using Job_wait_clock = std::chrono::steady_clock;
constexpr std::chrono::milliseconds ITERATION_TIMEOUT =
    std::chrono::seconds{30};

bool Is_reservation(IQM_QDMI_Device_Job job) {
  return job->program_format_ == QDMI_PROGRAM_FORMAT_CUSTOM2;
}

std::chrono::milliseconds Job_request_timeout(IQM_QDMI_Device_Job job) {
  if (!job->session_->request_timeout_explicit_ &&
      (Is_reservation(job) || job->iteration_id_.has_value())) {
    return ITERATION_TIMEOUT;
  }
  return job->session_->request_timeout_;
}

/// A create command requires max_duration_seconds (1 to 2700) and accepts an
/// optional idle_timeout_seconds (0 to the maximum duration). An end command
/// contains only "end" with the canonical reservation UUID.
bool Valid_reservation_program(const nlohmann::json &program) {
  if (!program.is_object()) {
    return false;
  }
  if (const auto end = program.find("end"); end != program.end()) {
    return program.size() == 1 && end->is_string() &&
           Canonical_uuid(end->get_ref<const std::string &>());
  }
  const auto duration = program.find("max_duration_seconds");
  if (duration == program.end() || !duration->is_number_unsigned() ||
      *duration < 1 || *duration > 2700) {
    return false;
  }
  const auto idle = program.find("idle_timeout_seconds");
  if (idle == program.end()) {
    return program.size() == 1;
  }
  return program.size() == 2 && idle->is_number_unsigned() &&
         *idle <= *duration;
}

bool IQM_QDMI_device_job_done(IQM_QDMI_Device_Job job) {
  assert(job != nullptr);
  return job->status_ == QDMI_JOB_STATUS_DONE ||
         job->status_ == QDMI_JOB_STATUS_CANCELED ||
         job->status_ == QDMI_JOB_STATUS_FAILED;
}

void Log_iteration_failure(const std::string &context,
                           const cpr::Response &response,
                           const std::optional<cpr::Bearer> &bearer,
                           const std::string &message = "",
                           const bool creation_uncertain = false) {
  const auto body = nlohmann::json::parse(response.text, nullptr, false);
  const auto secret = bearer.has_value() ? std::string_view{bearer->GetToken()}
                                         : std::string_view{};
  auto diagnostics = nlohmann::json{{"http_status", response.status_code}};
  const auto redact = [secret](const std::string &value) {
    return !secret.empty() && value.find(secret) != std::string::npos
               ? std::string{"[redacted]"}
               : value;
  };
  const auto copy_fields = [&redact](const nlohmann::json &source,
                                     nlohmann::json &destination) {
    for (const auto *key : {"error_code", "message", "request_id"}) {
      if (const auto field = source.find(key);
          field != source.end() && field->is_string()) {
        destination[key] = redact(field->get_ref<const std::string &>());
      }
    }
  };
  copy_fields(body, diagnostics);
  if (response.error) {
    diagnostics["message"] = redact(response.error.message);
  } else if (!body.is_object() && !response.text.empty()) {
    diagnostics["response_bytes"] = response.text.size();
    if (const auto type = response.header.find("content-type");
        type != response.header.end()) {
      diagnostics["content_type"] = redact(type->second);
    }
  }
  if (const auto errors = body.find("errors");
      errors != body.end() && errors->is_array()) {
    for (const auto &error : *errors) {
      auto fields = nlohmann::json::object();
      copy_fields(error, fields);
      if (!fields.empty()) {
        diagnostics["errors"].push_back(std::move(fields));
      }
    }
  }
  if (!message.empty()) {
    diagnostics["message"] = redact(message);
  }
  if (creation_uncertain) {
    diagnostics["creation_uncertain"] = true;
  }
  LOG_ERROR(context + ": " +
            diagnostics.dump(-1, ' ', true,
                             nlohmann::json::error_handler_t::replace));
}

/// Decode only verified reservation responses. Capture ownership before reading
/// state.
std::string Decode_iteration_response(IQM_QDMI_Device_Job job,
                                      const iqm::API_ENDPOINT endpoint,
                                      const cpr::Response &response) {
  const bool end_accepted = endpoint == iqm::API_ENDPOINT::END_ITERATION &&
                            response.status_code == 202;
  if (end_accepted && response.text.empty()) {
    // An acknowledgement carries no terminal state; check or wait to confirm.
    return {};
  }
  auto json = nlohmann::json::parse(response.text, nullptr, false);
  const auto id = json.find("id");
  if (id == json.end() || !id->is_string()) {
    return "Missing iteration ID";
  }
  auto &uuid = id->get_ref<std::string &>();
  for (auto &c : uuid) {
    if (c >= 'A' && c <= 'F') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  const bool create = endpoint == iqm::API_ENDPOINT::CREATE_ITERATION;
  if (!Canonical_uuid(uuid) || (!create && uuid != job->job_id_)) {
    return "Invalid or mismatching iteration ID";
  }
  if (create) {
    job->job_id_.swap(uuid);
    job->owns_iteration_ = true;
    job->status_ = QDMI_JOB_STATUS_SUBMITTED;
  }
  if (response.status_code != 200 && !end_accepted) {
    return "Unexpected HTTP success status";
  }
  // Even a partial transfer can carry a confirmed creation ID. Only a
  // complete response can settle the reservation's state.
  if (response.error) {
    return "Incomplete iteration response";
  }
  const auto state = json.find("status");
  if (state == json.end() || !state->is_string()) {
    return "Missing iteration state";
  }
  const auto &text = state->get_ref<const std::string &>();
  constexpr std::array statuses{
      std::pair{"waiting", QDMI_JOB_STATUS_QUEUED},
      std::pair{"active", QDMI_JOB_STATUS_RUNNING},
      std::pair{"completed", QDMI_JOB_STATUS_DONE},
      std::pair{"cancelled", QDMI_JOB_STATUS_CANCELED},
      std::pair{"failed", QDMI_JOB_STATUS_FAILED},
  };
  for (const auto &[name, status] : statuses) {
    if (text == name) {
      job->status_ = status;
      return {};
    }
  }
  return "Unknown iteration state: " + text;
}

/// Map provider and transport failures after logging the sanitized reason.
int Map_iteration_failure(const cpr::Response &response, const cpr::Url &url) {
  if (response.error.code == cpr::ErrorCode::OPERATION_TIMEDOUT) {
    return QDMI_ERROR_TIMEOUT;
  }
  if (response.status_code / 100 == 2 || response.error) {
    return QDMI_ERROR_FATAL;
  }
  // Map the HTTP status without logging untrusted response content.
  cpr::Response sanitized;
  sanitized.status_code = response.status_code;
  sanitized.url = url;
  return iqm::http::Handle_response(sanitized);
}

Job_wait_clock::time_point
Iteration_deadline(std::chrono::milliseconds timeout,
                   std::optional<Job_wait_clock::time_point> deadline) {
  const auto now = iqm::http::internal::Get_hooks().now();
  const auto available = std::chrono::duration_cast<std::chrono::milliseconds>(
      Job_wait_clock::time_point::max() - now);
  const auto request_deadline = now + std::min(timeout, available);
  return std::min(deadline.value_or(request_deadline), request_deadline);
}

/// Send one reservation operation using the owning session's credentials and
/// quota.
int Request_iteration(
    IQM_QDMI_Device_Job job, const iqm::API_ENDPOINT endpoint,
    const std::string &body = "",
    std::optional<Job_wait_clock::time_point> deadline = std::nullopt) {
  auto &session = *job->session_;
  const auto timeout =
      job->owns_iteration_ && endpoint == iqm::API_ENDPOINT::END_ITERATION
          ? std::min(Job_request_timeout(job), ITERATION_TIMEOUT)
          : Job_request_timeout(job);
  const auto limit = Iteration_deadline(timeout, deadline);
  const auto url = session.api_config_->url(endpoint, job->job_id_);
  const auto token = session.token_manager_->get_bearer_token();
  const bool create = endpoint == iqm::API_ENDPOINT::CREATE_ITERATION;
  const bool inspect = endpoint == iqm::API_ENDPOINT::GET_ITERATION;
  if (!inspect) {
    // A lost response can still mean the server accepted the operation.
    job->status_ = create ? QDMI_JOB_STATUS_FAILED : QDMI_JOB_STATUS_SUBMITTED;
  }
  const auto response =
      inspect ? iqm::http::Get(url, token, *session.connection_pool_, timeout,
                               limit, &session.rate_limit_)
              : iqm::http::Post(url, token, *session.connection_pool_, body,
                                timeout, limit, &session.rate_limit_);
  const bool success = response.status_code / 100 == 2;
  const auto error = success
                         ? Decode_iteration_response(job, endpoint, response)
                         : std::string{};
  if (success && !response.error && error.empty()) {
    return QDMI_SUCCESS;
  }
  Log_iteration_failure(
      job->job_id_.empty() ? "Reservation creation failed"
                           : "Reservation request failed for " + job->job_id_,
      response, token, error,
      create && job->job_id_.empty() &&
          (response.error || response.status_code / 100 != 4));
  return Map_iteration_failure(response, url);
}

int Set_job_status(IQM_QDMI_Device_Job job, const nlohmann::json &response) {
  const auto native_status = response.at("status").get<std::string>();
  if (native_status == "received") {
    job->status_ = QDMI_JOB_STATUS_SUBMITTED;
  } else if (native_status == "queued" || native_status == "waiting") {
    job->status_ = QDMI_JOB_STATUS_QUEUED;
  } else if (native_status == "validation_started" ||
             native_status == "validation_ended" ||
             native_status == "fetch_calibration_started" ||
             native_status == "fetch_calibration_ended" ||
             native_status == "compilation_started" ||
             native_status == "compilation_ended" ||
             native_status == "save_sweep_metadata_started" ||
             native_status == "save_sweep_metadata_ended" ||
             native_status == "pending execution" ||
             native_status == "pending_execution" ||
             native_status == "execution_started" ||
             native_status == "execution_ended" ||
             native_status == "post_processing_pending" ||
             native_status == "post_processing_started" ||
             native_status == "post_processing_ended" ||
             // Legacy job statuses
             native_status == "running" || native_status == "processing" ||
             native_status == "accepted" ||
             native_status == "pending compilation" ||
             native_status == "compiled") {
    job->status_ = QDMI_JOB_STATUS_RUNNING;
  } else if (native_status == "ready" || native_status == "completed") {
    job->status_ = QDMI_JOB_STATUS_DONE;
  } else if (native_status == "aborted" || native_status == "cancelled") {
    job->status_ = QDMI_JOB_STATUS_CANCELED;
  } else if (native_status == "failed") {
    job->status_ = QDMI_JOB_STATUS_FAILED;
    if (const auto errors = response.find("errors");
        errors != response.end() && errors->is_array()) {
      for (const auto &error : *errors) {
        if (const auto message = error.find("message");
            message != error.end() && message->is_string()) {
          LOG_ERROR("Job " + job->job_id_ +
                    " failed: " + message->get<std::string>());
        }
      }
    }
  } else {
    LOG_ERROR("Unknown job status: " + native_status);
    return QDMI_ERROR_FATAL;
  }
  return QDMI_SUCCESS;
}

/**
 * @brief Read the queue position that a submission response reports.
 * @param response The parsed submission response.
 * @return The reported position, or @c std::nullopt when the response carries
 *         none that can be trusted.
 */
std::optional<size_t>
Submission_queue_position(const nlohmann::json &response) {
  const auto position = response.find("queue_position");
  if (position == response.end() || !position->is_number_unsigned()) {
    return std::nullopt;
  }
  return position->get<size_t>();
}

/// Recover the native circuit's output positions without using physical IDs.
bool Set_output_layout(IQM_QDMI_Device_Job_impl_d::Program_results &result,
                       const nlohmann::json &circuit) {
  const auto &instructions = circuit.at("instructions");
  if (!instructions.is_array()) {
    return false;
  }
  std::vector<std::pair<std::string, size_t>> layout;
  for (const auto &instruction : instructions) {
    if (instruction.at("name") != "measure") {
      continue;
    }
    const auto key = instruction.at("args").at("key").get<std::string>();
    const auto &locus = instruction.at("locus");
    if (key.empty() || !locus.is_array() || locus.empty() ||
        std::ranges::any_of(
            layout, [&](const auto &field) { return field.first == key; })) {
      return false;
    }
    layout.emplace_back(key, locus.size());
  }
  result.output_layout = std::move(layout);
  return true;
}
} // namespace

int IQM_QDMI_device_session_retrieve_device_job_by_id(
    IQM_QDMI_Device_Session handle, const char *job_id,
    IQM_QDMI_Device_Job *job) {
  auto *session = handle == nullptr ? nullptr : handle->state_.get();
  if (session == nullptr || job_id == nullptr || job_id[0] == '\0' ||
      job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  *job = nullptr;
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    return QDMI_ERROR_BADSTATE;
  }

  try {
    const auto job_status_url =
        session->api_config_->url(iqm::API_ENDPOINT::GET_JOB_STATUS, job_id);
    const auto job_status_response = iqm::http::Get(
        job_status_url, session->token_manager_->get_bearer_token(),
        *session->connection_pool_, session->request_timeout_,
        &session->rate_limit_);
    auto retrieved_job = std::make_unique<IQM_QDMI_Device_Job_impl_d>();
    retrieved_job->session_ = handle->state_;
    retrieved_job->job_id_ = job_id;
    retrieved_job->retrieved_ = true;
    if (!job_status_response.error && job_status_response.status_code == 404 &&
        Canonical_uuid(job_id)) {
      retrieved_job->program_format_ = QDMI_PROGRAM_FORMAT_CUSTOM2;
      if (const auto status = Request_iteration(
              retrieved_job.get(), iqm::API_ENDPOINT::GET_ITERATION);
          status != QDMI_SUCCESS) {
        return status;
      }
      retrieved_job->results_.resize(1);
      *job = retrieved_job.release();
      return QDMI_SUCCESS;
    }
    if (const auto status = iqm::http::Handle_response(job_status_response);
        status != QDMI_SUCCESS) {
      return status;
    }

    const auto job_status_json =
        nlohmann::json::parse(job_status_response.text);
    if (job_status_json.value("type", "circuit") != "circuit") {
      return QDMI_ERROR_NOTSUPPORTED;
    }

    if (const auto status =
            Set_job_status(retrieved_job.get(), job_status_json);
        status != QDMI_SUCCESS) {
      return status;
    }
    const auto payload_response = iqm::http::Get(
        session->api_config_->url(iqm::API_ENDPOINT::GET_JOB_PAYLOAD, job_id),
        session->token_manager_->get_bearer_token(), *session->connection_pool_,
        session->request_timeout_, &session->rate_limit_);
    if (const auto status = iqm::http::Handle_response(payload_response);
        status != QDMI_SUCCESS) {
      return status;
    }
    const auto payload = nlohmann::json::parse(payload_response.text);
    const auto &circuits = payload.at("circuits");
    if (!circuits.is_array() || circuits.empty() ||
        !std::ranges::all_of(circuits, [](const auto &circuit) {
          return circuit.is_object() || circuit.is_string();
        })) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    retrieved_job->format_known_ = std::ranges::all_of(
        circuits, [](const auto &circuit) { return circuit.is_object(); });
    retrieved_job->results_.resize(circuits.size());
    for (size_t i = 0; i < circuits.size(); ++i) {
      if (circuits[i].is_object() &&
          !Set_output_layout(retrieved_job->results_[i], circuits[i])) {
        return QDMI_ERROR_FATAL;
      }
    }
    const auto &shots = payload.at("shots");
    if (!shots.is_number_unsigned() || shots == 0 ||
        shots > std::numeric_limits<size_t>::max()) {
      return QDMI_ERROR_FATAL;
    }
    retrieved_job->num_shots_ = shots.get<size_t>();
    LOG_INFO("Retrieved device job with ID: " + std::string{job_id});
    *job = retrieved_job.release();
    return QDMI_SUCCESS;
  } catch (const iqm::ClientAuthenticationError &) {
    return QDMI_ERROR_PERMISSIONDENIED;
  } catch (const std::bad_alloc &) {
    return QDMI_ERROR_OUTOFMEM;
  } catch (const std::exception &) {
    return QDMI_ERROR_FATAL;
  } catch (...) {
    return QDMI_ERROR_FATAL;
  }
}

void IQM_QDMI_device_job_free(IQM_QDMI_Device_Job job) {
  const std::unique_ptr<IQM_QDMI_Device_Job_impl_d> handle{job};
  if (job != nullptr && job->owns_iteration_ &&
      !IQM_QDMI_device_job_done(job)) {
    try {
      Request_iteration(job, iqm::API_ENDPOINT::END_ITERATION);
    } catch (...) {
      // Report the recoverable ID even when allocating the diagnostic failed.
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
      std::fprintf(stderr, "Failed to end reservation %s\n",
                   job->job_id_.c_str());
    }
  }
}

namespace {
/// Store optional run-request fields only after validating the whole object.
int Set_run_request_options(IQM_QDMI_Device_Job job, const size_t size,
                            const void *value) {
  try {
    const auto *text = static_cast<const char *>(value);
    if (text[size - 1] != '\0' ||
        std::memchr(text, '\0', size - 1) != nullptr) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    auto options = nlohmann::json::parse(text, text + size - 1, nullptr, false);
    if (!options.is_object() || options.contains("circuits") ||
        options.contains("shots") || options.contains("calibration_set_id")) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    if (options.contains("heralding_mode") &&
        options.at("heralding_mode") == "zeros") {
      LOG_ERROR("Heralding is unsupported because it may discard shots");
      return QDMI_ERROR_NOTSUPPORTED;
    }
    job->run_request_options_ = std::move(options);
    return QDMI_SUCCESS;
  } catch (const std::bad_alloc &) {
    return QDMI_ERROR_OUTOFMEM;
  }
}
} // namespace

int IQM_QDMI_device_job_set_parameter(IQM_QDMI_Device_Job job,
                                      const QDMI_Device_Job_Parameter param,
                                      const size_t size,
                                      const void *value) try {
  if (job == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(param, QDMI_DEVICE_JOB_PARAMETER)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->status_ != QDMI_JOB_STATUS_CREATED) {
    LOG_ERROR("Setting job parameter in wrong state");
    return QDMI_ERROR_BADSTATE;
  }
  if (Is_reservation(job)) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  switch (param) {
  case QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM:
    if (value != nullptr) {
      if (size != sizeof(size_t)) {
        return QDMI_ERROR_INVALIDARGUMENT;
      }
      const auto shots = *static_cast<const size_t *>(value);
      if (shots == 0) {
        return QDMI_ERROR_INVALIDARGUMENT;
      }
      job->num_shots_ = shots;
    }
    return QDMI_SUCCESS;
  case QDMI_DEVICE_JOB_PARAMETER_CUSTOM1:
    if (value != nullptr) {
      return Set_run_request_options(job, size, value);
    }
    return QDMI_SUCCESS;
  case QDMI_DEVICE_JOB_PARAMETER_CUSTOM2:
    return Set_uuid(job->iteration_id_, size, value);
  default:
    return QDMI_ERROR_NOTSUPPORTED;
  }
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

int IQM_QDMI_device_job_set_programs(IQM_QDMI_Device_Job job,
                                     const QDMI_Program_Format format,
                                     const size_t count, const size_t *sizes,
                                     const void *const *programs) try {
  if (job == nullptr || count == 0 ||
      (programs != nullptr && sizes == nullptr)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->status_ != QDMI_JOB_STATUS_CREATED) {
    return QDMI_ERROR_BADSTATE;
  }
  if (QDMI_IS_INVALID_ENUM_VALUE(format, QDMI_PROGRAM_FORMAT)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (format != QDMI_PROGRAM_FORMAT_IQMJSON &&
      format != QDMI_PROGRAM_FORMAT_QIRBASESTRING &&
      format != QDMI_PROGRAM_FORMAT_CUSTOM2) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (format == QDMI_PROGRAM_FORMAT_CUSTOM2) {
    if (count != 1) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    if (job->iteration_id_.has_value() || job->num_shots_.has_value() ||
        !job->run_request_options_.empty()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
  }
  if (programs == nullptr) {
    return QDMI_SUCCESS;
  }
  std::vector<std::string> copied_programs;
  copied_programs.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    if (programs[i] == nullptr || sizes[i] == 0) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    const auto *text = static_cast<const char *>(programs[i]);
    if (text[sizes[i] - 1] != '\0' ||
        std::memchr(text, '\0', sizes[i] - 1) != nullptr) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    copied_programs.emplace_back(text, sizes[i]);
  }
  if (format == QDMI_PROGRAM_FORMAT_CUSTOM2) {
    const auto &program = copied_programs.front();
    const auto json = nlohmann::json::parse(
        program.begin(), std::prev(program.end()), nullptr, false);
    if (!Valid_reservation_program(json)) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
  }
  std::vector<IQM_QDMI_Device_Job_impl_d::Program_results> results(count);
  job->programs_ = std::move(copied_programs);
  job->results_ = std::move(results);
  job->program_format_ = format;
  return QDMI_SUCCESS;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

int IQM_QDMI_device_job_get_program(IQM_QDMI_Device_Job job,
                                    const size_t program_index,
                                    const size_t size, void *data,
                                    size_t *size_ret) {
  if (job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->results_.empty()) {
    return QDMI_ERROR_BADSTATE;
  }
  if (program_index >= job->results_.size()) {
    return QDMI_ERROR_OUTOFRANGE;
  }
  if (job->retrieved_) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  const auto &program = job->programs_[program_index];
  if (data != nullptr) {
    if (size < program.size()) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    std::memcpy(data, program.data(), program.size());
  }
  if (size_ret != nullptr) {
    *size_ret = program.size();
  }
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_job_get_program_status(IQM_QDMI_Device_Job job,
                                           const size_t program_index,
                                           QDMI_Job_Status * /*status*/) {
  if (job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->results_.empty()) {
    return QDMI_ERROR_BADSTATE;
  }
  if (program_index >= job->results_.size()) {
    return QDMI_ERROR_OUTOFRANGE;
  }
  return QDMI_ERROR_NOTSUPPORTED;
}

int IQM_QDMI_device_job_query_property(IQM_QDMI_Device_Job job,
                                       QDMI_Device_Job_Property prop,
                                       const size_t size, void *value,
                                       size_t *size_ret) {
  if (job == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_DEVICE_JOB_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  ADD_STRING_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_ID, job->job_id_.c_str(), prop,
                      size, value, size_ret)
  if (prop == QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION) {
    QDMI_Job_Status status = QDMI_JOB_STATUS_CREATED;
    const auto result = IQM_QDMI_device_job_check(job, &status);
    if (result != QDMI_SUCCESS) {
      return result;
    }
    if (status != QDMI_JOB_STATUS_QUEUED) {
      return QDMI_ERROR_BADSTATE;
    }
    if (!job->queue_position_.has_value()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION, size_t,
                              *job->queue_position_, prop, size, value,
                              size_ret)
  }
  if ((prop == QDMI_DEVICE_JOB_PROPERTY_PROGRAMSNUM ||
       prop == QDMI_DEVICE_JOB_PROPERTY_PROGRAMFORMAT) &&
      job->results_.empty()) {
    return QDMI_ERROR_BADSTATE;
  }
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_PROGRAMSNUM, size_t,
                            job->results_.size(), prop, size, value, size_ret)
  if ((job->calibration_ || !job->format_known_) &&
      prop == QDMI_DEVICE_JOB_PROPERTY_PROGRAMFORMAT) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if ((job->calibration_ || Is_reservation(job)) &&
      prop == QDMI_DEVICE_JOB_PROPERTY_SHOTSNUM) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if ((job->retrieved_ || Is_reservation(job)) &&
      prop == QDMI_DEVICE_JOB_PROPERTY_CUSTOM1) {
    // A retrieved job may have used a different calibration than this session.
    return QDMI_ERROR_NOTSUPPORTED;
  }
  ADD_STRING_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_CUSTOM1,
                      job->session_->calibration_set_id_.c_str(), prop, size,
                      value, size_ret)
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_PROGRAMFORMAT,
                            QDMI_Program_Format, job->program_format_, prop,
                            size, value, size_ret)
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_SHOTSNUM, size_t,
                            job->num_shots_.value_or(1), prop, size, value,
                            size_ret)
  return QDMI_ERROR_NOTSUPPORTED;
}

namespace {
std::string_view Program_contents(const std::string &stored_program) {
  auto program = std::string_view{stored_program};
  if (program.ends_with('\0')) {
    program.remove_suffix(1);
  }
  return program;
}

int IQM_QDMI_device_job_submit_circuit(IQM_QDMI_Device_Job job) {
  LOG_INFO("Submitting circuit job");
  auto json_program = job->run_request_options_;
  json_program["circuits"] = nlohmann::json::array();
  for (size_t i = 0; i < job->programs_.size(); ++i) {
    const auto program = Program_contents(job->programs_[i]);
    if (job->program_format_ == QDMI_PROGRAM_FORMAT_IQMJSON) {
      auto circuit = nlohmann::json::parse(program.begin(), program.end());
      if (!Set_output_layout(job->results_[i], circuit)) {
        return QDMI_ERROR_INVALIDARGUMENT;
      }
      json_program["circuits"].push_back(std::move(circuit));
    } else {
      json_program["circuits"].emplace_back(std::string{program});
    }
  }
  json_program["calibration_set_id"] = job->session_->calibration_set_id_;
  json_program["shots"] = job->num_shots_.value_or(1);

  auto job_submission_url =
      job->session_->api_config_->url(iqm::API_ENDPOINT::SUBMIT_CIRCUIT_JOB,
                                      *job->session_->quantum_computer_alias_);
  const auto &iteration_id = job->iteration_id_;
  if (iteration_id.has_value()) {
    job_submission_url.append("?iteration_id=").append(*iteration_id);
  }
  const auto payload = json_program.dump();
  const auto token = job->session_->token_manager_->get_bearer_token();
  // A failed response can still represent an accepted remote job.
  job->status_ = QDMI_JOB_STATUS_FAILED;
  const auto job_submission_response = iqm::http::Post(
      job_submission_url, token, *job->session_->connection_pool_, payload,
      Job_request_timeout(job), &job->session_->rate_limit_,
      !iteration_id.has_value());
  if (iteration_id.has_value() &&
      (job_submission_response.error ||
       job_submission_response.status_code / 100 != 2)) {
    Log_iteration_failure("Iteration circuit submission failed",
                          job_submission_response, token);
    return Map_iteration_failure(job_submission_response, job_submission_url);
  }
  const auto status = iqm::http::Handle_response(job_submission_response);
  if (status != QDMI_SUCCESS) {
    job->status_ = QDMI_JOB_STATUS_FAILED;
    return QDMI_ERROR_FATAL;
  }
  LOG_DEBUG("Job submission response:\n" + job_submission_response.text);
  const auto job_submission_json_response =
      nlohmann::json::parse(job_submission_response.text, nullptr, false);
  if (job_submission_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the job submission response");
    return QDMI_ERROR_FATAL;
  }

  job->job_id_ = job_submission_json_response.at("id").get<std::string>();
  job->status_ = QDMI_JOB_STATUS_SUBMITTED;

  // Log queue position if available
  std::string log_message = "Submitted job with ID: " + job->job_id_;
  if (const auto queue_position =
          Submission_queue_position(job_submission_json_response);
      queue_position.has_value()) {
    log_message += " (queue position: " + std::to_string(*queue_position) + ")";
  }
  LOG_INFO(log_message);

  return QDMI_SUCCESS;
}

} // namespace

int IQM_QDMI_device_job_submit_calibration(IQM_QDMI_Device_Job job) try {
  if (job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->status_ != QDMI_JOB_STATUS_CREATED || job->session_ == nullptr) {
    return QDMI_ERROR_BADSTATE;
  }
  if (Is_reservation(job) || job->iteration_id_.has_value()) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (!job->session_->supports_calibration_jobs_) {
    LOG_DEBUG("Calibration jobs are not supported by this device");
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (job->programs_.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  LOG_INFO("Submitting calibration job");
  if (job->programs_.size() != 1) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  const auto program = Program_contents(job->programs_.front());
  const auto job_submission_url = job->session_->api_config_->url(
      iqm::API_ENDPOINT::SUBMIT_CALIBRATION_JOB);
  const auto token = job->session_->token_manager_->get_bearer_token();
  // A failed response can still represent an accepted remote job.
  job->status_ = QDMI_JOB_STATUS_FAILED;
  const auto job_submission_response = iqm::http::Post(
      job_submission_url, token, *job->session_->connection_pool_, program,
      Job_request_timeout(job), &job->session_->rate_limit_);
  const auto status = iqm::http::Handle_response(job_submission_response);
  if (status != QDMI_SUCCESS) {
    job->status_ = QDMI_JOB_STATUS_FAILED;
    return QDMI_ERROR_FATAL;
  }
  LOG_DEBUG("Calibration job submission response:\n" +
            job_submission_response.text);
  const auto job_submission_json_response =
      nlohmann::json::parse(job_submission_response.text, nullptr, false);
  if (job_submission_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the calibration job submission response");
    return QDMI_ERROR_FATAL;
  }

  job->job_id_ = job_submission_json_response.at("id").get<std::string>();
  job->calibration_ = true;
  job->status_ = QDMI_JOB_STATUS_SUBMITTED;

  // Log queue position if available
  std::string log_message =
      "Submitted calibration job with ID: " + job->job_id_;
  if (const auto queue_position =
          Submission_queue_position(job_submission_json_response);
      queue_position.has_value()) {
    log_message += " (queue position: " + std::to_string(*queue_position) + ")";
  }
  LOG_INFO(log_message);

  return QDMI_SUCCESS;
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

int IQM_QDMI_device_job_submit(IQM_QDMI_Device_Job job) try {
  if (job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->status_ != QDMI_JOB_STATUS_CREATED) {
    return QDMI_ERROR_BADSTATE;
  }
  if (job->session_ == nullptr) {
    return QDMI_ERROR_BADSTATE;
  }
  if (job->programs_.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (Is_reservation(job)) {
    auto program =
        nlohmann::json::parse(Program_contents(job->programs_.front()));
    if (const auto end = program.find("end"); end != program.end()) {
      job->job_id_ = end->get<std::string>();
      return Request_iteration(job, iqm::API_ENDPOINT::END_ITERATION);
    }
    if (program.contains("idle_timeout_seconds") &&
        program["idle_timeout_seconds"] == 0) {
      program.erase("idle_timeout_seconds");
    }
    program["qc"] = *job->session_->quantum_computer_id_;
    return Request_iteration(job, iqm::API_ENDPOINT::CREATE_ITERATION,
                             program.dump());
  }
  if (job->program_format_ == QDMI_PROGRAM_FORMAT_IQMJSON ||
      job->program_format_ == QDMI_PROGRAM_FORMAT_QIRBASESTRING) {
    return IQM_QDMI_device_job_submit_circuit(job);
  }
  return QDMI_ERROR_INVALIDARGUMENT; // Unreachable; just a safety check
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

namespace {
/**
 * @brief Whether a refused request reports that the job was in an illegal
 *        status for it.
 * @details The IQM Server refuses to cancel a job that has already reached a
 *          terminal status, and says so with an @c illegal_job_status error
 *          code alongside HTTP 403. That status code on its own is
 *          indistinguishable from an authorization failure, so the error code
 *          is what separates the two. It arrives either at the root of the
 *          response or inside an @c errors array.
 * @param response The raw response to a request that did not succeed.
 * @return @c true if the response reports an illegal job status.
 */
bool Reports_illegal_job_status(const cpr::Response &response) {
  const auto json = nlohmann::json::parse(response.text, nullptr, false);
  if (json.is_discarded()) {
    return false;
  }
  const auto reports_it = [](const nlohmann::json &error) {
    const auto code = error.find("error_code");
    return code != error.end() && code->is_string() &&
           code->get<std::string>() == "illegal_job_status";
  };
  if (const auto errors = json.find("errors");
      errors != json.end() && errors->is_array()) {
    return std::ranges::any_of(*errors, reports_it);
  }
  return reports_it(json);
}
} // namespace

int IQM_QDMI_device_job_cancel(IQM_QDMI_Device_Job job) try {
  if (job != nullptr && Is_reservation(job)) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (job == nullptr || job->status_ == QDMI_JOB_STATUS_DONE) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->job_id_.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  LOG_INFO("Canceling job with ID: " + job->job_id_);
  const auto job_abortion_url =
      job->calibration_
          ? job->session_->api_config_->url(
                iqm::API_ENDPOINT::ABORT_CALIBRATION_JOB, job->job_id_)
          : job->session_->api_config_->url(iqm::API_ENDPOINT::CANCEL_JOB,
                                            job->job_id_);
  const auto job_abortion_response = iqm::http::Post(
      job_abortion_url, job->session_->token_manager_->get_bearer_token(),
      *job->session_->connection_pool_, "", Job_request_timeout(job),
      &job->session_->rate_limit_);
  const auto status = iqm::http::Handle_response(job_abortion_response);
  if (status != QDMI_SUCCESS) {
    if (Reports_illegal_job_status(job_abortion_response)) {
      // The job already reached a terminal status, so it can no longer be
      // canceled. QDMI documents QDMI_ERROR_INVALIDARGUMENT for that, which is
      // also what the guard at the top of this function returns when the
      // device already knows the status locally. The refusal does not say
      // which terminal status the job reached, so leave that for the next
      // check to observe.
      LOG_DEBUG("Cancellation request for job with ID: " + job->job_id_ +
                " was refused because the job is no longer running");
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    // A cancellation request that never reached the server says nothing about
    // the job itself, which keeps running remotely. Leave the status untouched
    // so that the job stays observable and the request can be retried.
    LOG_DEBUG("Cancellation request for job with ID: " + job->job_id_ +
              " failed with status " + std::to_string(status) +
              "; keeping its status at " + std::to_string(job->status_));
    return status;
  }
  job->status_ = QDMI_JOB_STATUS_CANCELED;
  LOG_DEBUG("Job cancellation response:\n" + job_abortion_response.text);
  LOG_INFO("Job with ID: " + job->job_id_ + " canceled");
  return QDMI_SUCCESS;
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

namespace {
int Check_job(IQM_QDMI_Device_Job job, QDMI_Job_Status *status,
              const std::optional<Job_wait_clock::time_point> deadline) try {
  if (job == nullptr || status == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->job_id_.empty() || job->status_ == QDMI_JOB_STATUS_DONE ||
      job->status_ == QDMI_JOB_STATUS_CANCELED ||
      job->status_ == QDMI_JOB_STATUS_FAILED) {
    *status = job->status_;
    return QDMI_SUCCESS;
  }
  if (Is_reservation(job)) {
    const auto result =
        Request_iteration(job, iqm::API_ENDPOINT::GET_ITERATION, "", deadline);
    if (result == QDMI_SUCCESS) {
      *status = job->status_;
    }
    return result;
  }
  LOG_DEBUG("Checking status for job with ID: " + job->job_id_);
  const auto job_status_url =
      job->calibration_
          ? job->session_->api_config_->url(
                iqm::API_ENDPOINT::GET_CALIBRATION_JOB_STATUS, job->job_id_)
          : job->session_->api_config_->url(iqm::API_ENDPOINT::GET_JOB_STATUS,
                                            job->job_id_);
  auto &session = *job->session_;
  const auto token = session.token_manager_->get_bearer_token();
  const auto timeout = Job_request_timeout(job);
  const auto job_status_response =
      job->iteration_id_.has_value()
          ? iqm::http::Get(job_status_url, token, *session.connection_pool_,
                           timeout, Iteration_deadline(timeout, deadline),
                           &session.rate_limit_)
          : iqm::http::Get(job_status_url, token, *session.connection_pool_,
                           session.request_timeout_, &session.rate_limit_);
  if (job->iteration_id_.has_value() &&
      (job_status_response.error ||
       job_status_response.status_code / 100 != 2)) {
    Log_iteration_failure("Iteration circuit status failed",
                          job_status_response, token);
    return Map_iteration_failure(job_status_response, job_status_url);
  }
  const auto status_code = iqm::http::Handle_response(job_status_response);
  if (status_code != QDMI_SUCCESS) {
    // A failed status query says nothing about the job itself, which keeps
    // running remotely. Leave the status untouched so that a transient server
    // or transport failure does not permanently mark the job as failed.
    LOG_DEBUG("Status query for job with ID: " + job->job_id_ +
              " failed with status " + std::to_string(status_code) +
              "; keeping its status at " + std::to_string(job->status_));
    return status_code;
  }
  LOG_DEBUG("Job status response:\n" + job_status_response.text);
  const auto job_status_json_response =
      nlohmann::json::parse(job_status_response.text, nullptr, false);
  if (job_status_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the status response for job " + job->job_id_);
    return QDMI_ERROR_FATAL;
  }

  const auto job_status =
      job_status_json_response.at("status").get<std::string>();
  if (const auto update_status = Set_job_status(job, job_status_json_response);
      update_status != QDMI_SUCCESS) {
    return update_status;
  }
  job->queue_position_ = std::nullopt;
  if (job->status_ == QDMI_JOB_STATUS_QUEUED) {
    if (const auto position = job_status_json_response.find("queue_position");
        position != job_status_json_response.end() &&
        position->is_number_unsigned()) {
      job->queue_position_ = position->get<size_t>();
    }
  }
  *status = job->status_;
  LOG_DEBUG("Job status: " + std::to_string(job->status_) +
            " (native status: " + job_status + ")");
  return QDMI_SUCCESS;
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

} // namespace

int IQM_QDMI_device_job_check(IQM_QDMI_Device_Job job,
                              QDMI_Job_Status *status) {
  return Check_job(job, status, std::nullopt);
}

int IQM_QDMI_device_job_wait(IQM_QDMI_Device_Job job,
                             const size_t timeout) try {
  if (job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->job_id_.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (IQM_QDMI_device_job_done(job)) {
    return QDMI_SUCCESS;
  }
  LOG_INFO("Waiting for job " + job->job_id_ + " to complete");
  QDMI_Job_Status status = job->status_;
  using std::chrono::milliseconds;
  using std::chrono::seconds;
  const auto &clock = iqm::http::internal::Get_hooks();
  const bool iteration_job =
      Is_reservation(job) || job->iteration_id_.has_value();
  const auto max_delay = iteration_job ? seconds{5} : seconds{60};
  auto delay = seconds{1};
  std::optional<Job_wait_clock::time_point> deadline;
  if (timeout > 0) {
    const auto now = clock.now();
    const auto available = std::chrono::duration_cast<seconds>(
        Job_wait_clock::time_point::max() - now);
    deadline = std::cmp_greater(timeout, available.count())
                   ? Job_wait_clock::time_point::max()
                   : now + seconds{static_cast<seconds::rep>(timeout)};
  }
  while (!deadline.has_value() || clock.now() < *deadline) {
    const auto ret =
        Check_job(job, &status, iteration_job ? deadline : std::nullopt);
    if (ret != QDMI_SUCCESS) {
      return ret;
    }
    if (IQM_QDMI_device_job_done(job)) {
      LOG_INFO("Job " + job->job_id_ + " completed with status " +
               std::to_string(status));
      return QDMI_SUCCESS;
    }
    auto sleep = std::chrono::duration_cast<milliseconds>(delay);
    if (iteration_job && deadline.has_value()) {
      sleep = std::min(sleep, std::chrono::duration_cast<milliseconds>(
                                  *deadline - clock.now()));
      if (sleep <= milliseconds::zero()) {
        break;
      }
    }
    clock.sleep(sleep);
    delay = std::min(delay * 2, max_delay);
  }
  LOG_ERROR("Job " + job->job_id_ + " timed out");
  return QDMI_ERROR_TIMEOUT;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

namespace {
int IQM_QDMI_device_job_get_results_hist(IQM_QDMI_Device_Job job,
                                         const size_t program_index,
                                         const QDMI_Job_Result result,
                                         const size_t size, void *data,
                                         size_t *size_ret) {
  auto &program_result = job->results_.at(program_index);
  if (!program_result.measurement_keys.has_value()) {
    const auto response = iqm::http::Get(
        job->session_->api_config_->url(
            iqm::API_ENDPOINT::GET_JOB_ARTIFACT_MEASUREMENT_COUNTS,
            job->job_id_),
        job->session_->token_manager_->get_bearer_token(),
        *job->session_->connection_pool_, job->session_->request_timeout_,
        &job->session_->rate_limit_);
    if (const auto status = iqm::http::Handle_response(response);
        status != QDMI_SUCCESS) {
      return status;
    }
    const auto artifact = nlohmann::json::parse(response.text);
    if (!artifact.is_array() || artifact.size() != job->results_.size()) {
      return QDMI_ERROR_FATAL;
    }
    std::vector<IQM_QDMI_Device_Job_impl_d::Program_results> results;
    results.reserve(artifact.size());
    for (size_t i = 0; i < artifact.size(); ++i) {
      const auto &circuit = artifact[i];
      auto &entry = results.emplace_back();
      entry.measurement_keys =
          circuit.at("measurement_keys").get<std::vector<std::string>>();
      entry.counts = circuit.at("counts").get<std::map<std::string, size_t>>();
      if (const auto &layout = job->results_[i].output_layout; layout) {
        std::map<std::string, size_t> offsets;
        size_t width = 0;
        for (const auto &key : *entry.measurement_keys) {
          const auto field = std::ranges::find_if(
              *layout, [&](const auto &item) { return item.first == key; });
          if (field == layout->end() || !offsets.emplace(key, width).second) {
            return QDMI_ERROR_FATAL;
          }
          width += field->second;
        }
        if (offsets.size() != layout->size()) {
          return QDMI_ERROR_FATAL;
        }
        std::map<std::string, size_t> counts;
        for (const auto &[outcome, count] : entry.counts) {
          if (outcome.size() != width ||
              outcome.find_first_not_of("01") != std::string::npos) {
            return QDMI_ERROR_FATAL;
          }
          std::string normalized;
          normalized.reserve(width);
          for (const auto &[key, key_width] : *layout) {
            normalized.append(outcome, offsets.at(key), key_width);
          }
          std::ranges::reverse(normalized);
          counts.emplace(std::move(normalized), count);
        }
        entry.counts = std::move(counts);
        entry.measurement_keys->clear();
        for (const auto &[key, key_width] : *layout) {
          entry.measurement_keys->push_back(key);
        }
      }
    }
    /// Commit only complete, validated artifact data. Download failures leave
    /// the execution outcome unchanged and can be retried without resubmitting.
    for (size_t i = 0; i < results.size(); ++i) {
      job->results_[i].counts = std::move(results[i].counts);
      job->results_[i].measurement_keys =
          std::move(results[i].measurement_keys);
    }
  }
  if (result == QDMI_JOB_RESULT_HIST_KEYS) {
    if (program_result.counts.empty()) {
      constexpr size_t req_size = 1;
      if (size_ret != nullptr) {
        *size_ret = req_size;
      }
      if (data != nullptr) {
        if (size < req_size) {
          return QDMI_ERROR_INVALIDARGUMENT;
        }
        auto *data_ptr = static_cast<char *>(data);
        *data_ptr = '\0';
      }
    } else {
      // The keys are not guaranteed to share a length, so the buffer has to be
      // measured from all of them. One extra byte per key covers its
      // separator, the last of which becomes the null terminator.
      const size_t req_size = std::transform_reduce(
          program_result.counts.begin(), program_result.counts.end(),
          program_result.counts.size(), std::plus{},
          [](const auto &entry) -> size_t { return entry.first.length(); });
      if (size_ret != nullptr) {
        *size_ret = req_size;
      }
      if (data != nullptr) {
        if (size < req_size) {
          return QDMI_ERROR_INVALIDARGUMENT;
        }
        auto *data_ptr = static_cast<char *>(data);
        for (const auto &bitstring : program_result.counts | std::views::keys) {
          std::ranges::copy(bitstring, data_ptr);
          data_ptr += bitstring.length();
          *data_ptr++ = ',';
        }
        *(data_ptr - 1) = '\0'; // Replace last comma with null terminator
      }
    }
  } else {
    // case QDMI_JOB_RESULT_HIST_VALUES:
    const size_t req_size = program_result.counts.size() * sizeof(size_t);
    if (size_ret != nullptr) {
      *size_ret = req_size;
    }
    if (data != nullptr) {
      if (size < req_size) {
        return QDMI_ERROR_INVALIDARGUMENT;
      }
      std::ranges::copy(program_result.counts | std::views::values,
                        static_cast<size_t *>(data));
    }
  }
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_job_get_results_calibration_id(IQM_QDMI_Device_Job job,
                                                   const size_t size,
                                                   void *data,
                                                   size_t *size_ret) {
  // Fetch the remote results, if not already fetched
  if (job->new_calibration_set_id_.empty()) {
    LOG_INFO("Fetching calibration results for job " + job->job_id_);
    const auto job_calibration_url = job->session_->api_config_->url(
        iqm::API_ENDPOINT::GET_CALIBRATION_JOB_STATUS, job->job_id_);
    const auto job_calibration_response = iqm::http::Get(
        job_calibration_url, job->session_->token_manager_->get_bearer_token(),
        *job->session_->connection_pool_, job->session_->request_timeout_,
        &job->session_->rate_limit_);
    const auto status = iqm::http::Handle_response(job_calibration_response);
    if (status != QDMI_SUCCESS) {
      // Only mark the job as failed for truly fatal errors, but always
      // propagate the underlying status code to the caller.
      if (status == QDMI_ERROR_FATAL) {
        job->status_ = QDMI_JOB_STATUS_FAILED;
      }
      return status;
    }
    LOG_DEBUG("Calibration job status response:\n" +
              job_calibration_response.text);
    const auto job_calibration_json_response =
        nlohmann::json::parse(job_calibration_response.text, nullptr, false);
    if (job_calibration_json_response.is_discarded()) {
      LOG_ERROR("Failed to parse the calibration status response for job " +
                job->job_id_);
      return QDMI_ERROR_FATAL;
    }

    const auto &calibration_result = job_calibration_json_response.at("result");
    if (!calibration_result.value("success", false)) {
      LOG_ERROR("Calibration job failed");
      job->status_ = QDMI_JOB_STATUS_FAILED;
      return QDMI_ERROR_FATAL;
    }
    job->new_calibration_set_id_ =
        calibration_result.at("calibration_set_id").get<std::string>();
  }

  const size_t req_size = job->new_calibration_set_id_.length() + 1;
  if (size_ret != nullptr) {
    *size_ret = req_size;
  }
  if (data != nullptr) {
    if (size < req_size) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    auto *data_ptr = static_cast<char *>(data);
    strncpy(data_ptr, job->new_calibration_set_id_.c_str(), size);
    data_ptr[size - 1] = '\0'; // Ensure null-termination
  }
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_job_get_results_shots(IQM_QDMI_Device_Job job,
                                          const size_t program_index,
                                          const size_t size, void *data,
                                          size_t *size_ret) {
  auto &program_result = job->results_.at(program_index);
  if (!program_result.shots.has_value()) {
    if (const auto status = IQM_QDMI_device_job_get_results_hist(
            job, program_index, QDMI_JOB_RESULT_HIST_KEYS, 0, nullptr, nullptr);
        status != QDMI_SUCCESS) {
      return status;
    }
    const auto response = iqm::http::Get(
        job->session_->api_config_->url(
            iqm::API_ENDPOINT::GET_JOB_ARTIFACT_MEASUREMENTS, job->job_id_),
        job->session_->token_manager_->get_bearer_token(),
        *job->session_->connection_pool_, job->session_->request_timeout_,
        &job->session_->rate_limit_);
    if (const auto status = iqm::http::Handle_response(response);
        status != QDMI_SUCCESS) {
      return status;
    }
    const auto artifact = nlohmann::json::parse(response.text);
    if (!artifact.is_array() ||
        (!artifact.empty() && artifact.size() != job->results_.size())) {
      return QDMI_ERROR_FATAL;
    }
    if (artifact.empty() &&
        !std::ranges::all_of(job->results_, [](const auto &entry) {
          return entry.measurement_keys->empty();
        })) {
      return QDMI_ERROR_FATAL;
    }
    std::vector<std::vector<std::string>> results(job->results_.size());
    for (size_t i = 0; i < artifact.size(); ++i) {
      const auto &measurements = artifact[i];
      const auto &keys = *job->results_[i].measurement_keys;
      const auto &layout = job->results_[i].output_layout;
      if (!measurements.is_object() || measurements.empty() ||
          measurements.size() != keys.size()) {
        return QDMI_ERROR_FATAL;
      }
      auto &shots = results[i];
      /// Retrieved IQM jobs may retain fewer shots after heralding.
      shots.resize(job->retrieved_ ? measurements.at(keys.front()).size()
                                   : job->num_shots_.value_or(1));
      for (size_t key_index = 0; key_index < keys.size(); ++key_index) {
        const auto &key = keys[key_index];
        const auto &values = measurements.at(key);
        if (!values.is_array() || values.size() != shots.size()) {
          return QDMI_ERROR_FATAL;
        }
        size_t width = 0;
        for (size_t shot = 0; shot < shots.size(); ++shot) {
          const auto &bits = values[shot];
          if (!bits.is_array() || bits.empty() ||
              (shot != 0 && bits.size() != width) ||
              (layout && bits.size() != (*layout)[key_index].second)) {
            return QDMI_ERROR_FATAL;
          }
          width = bits.size();
          for (const auto &bit : bits) {
            if (!bit.is_number_integer() || (bit != 0 && bit != 1)) {
              return QDMI_ERROR_FATAL;
            }
            shots[shot] += bit == 0 ? '0' : '1';
          }
        }
      }
      if (layout) {
        for (auto &shot : shots) {
          std::ranges::reverse(shot);
        }
      }
    }
    for (size_t i = 0; i < results.size(); ++i) {
      job->results_[i].shots = std::move(results[i]);
    }
  }

  if (!program_result.shots.has_value() || program_result.shots->empty()) {
    LOG_INFO("No shot measurements for job " + job->job_id_);
    constexpr size_t req_size = 1;
    if (size_ret != nullptr) {
      *size_ret = req_size;
    }
    if (data != nullptr) {
      if (size < req_size) {
        return QDMI_ERROR_INVALIDARGUMENT;
      }
      auto *data_ptr = static_cast<char *>(data);
      *data_ptr = '\0';
    }
    return QDMI_SUCCESS;
  }

  // Calculate the exact serialized size, including separators and terminator.
  size_t req_size = 1;
  for (size_t shot_idx = 0; shot_idx < program_result.shots->size();
       ++shot_idx) {
    const auto &shot = (*program_result.shots)[shot_idx];
    const size_t separator_size = shot_idx == 0 ? 0 : 1;
    if (separator_size > std::numeric_limits<size_t>::max() - req_size ||
        shot.size() >
            std::numeric_limits<size_t>::max() - req_size - separator_size) {
      LOG_ERROR("Serialized shot results exceed the supported size for job " +
                job->job_id_);
      return QDMI_ERROR_FATAL;
    }
    req_size += separator_size + shot.size();
  }

  if (size_ret != nullptr) {
    *size_ret = req_size;
  }

  if (data != nullptr) {
    if (size < req_size) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }

    auto *data_ptr = static_cast<char *>(data);
    for (auto it = program_result.shots->begin();
         it != program_result.shots->end(); ++it) {
      data_ptr = std::copy(it->begin(), it->end(), data_ptr);
      if (std::next(it) != program_result.shots->end()) {
        *data_ptr++ = ','; // Add comma separator
      } else {
        *data_ptr++ = '\0'; // Add null terminator at the end
      }
    }
  }

  return QDMI_SUCCESS;
}
} // namespace

int IQM_QDMI_device_job_get_results(IQM_QDMI_Device_Job job,
                                    const size_t program_index,
                                    QDMI_Job_Result result, const size_t size,
                                    void *data, size_t *size_ret) try {
  if (job == nullptr || (data != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(result, QDMI_JOB_RESULT)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }

  if (Is_reservation(job)) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (program_index >= job->results_.size()) {
    return QDMI_ERROR_OUTOFRANGE;
  }

  switch (result) {
  case QDMI_JOB_RESULT_SHOTS:
    if (job->status_ != QDMI_JOB_STATUS_DONE) {
      return QDMI_ERROR_BADSTATE;
    }
    return IQM_QDMI_device_job_get_results_shots(job, program_index, size, data,
                                                 size_ret);
  case QDMI_JOB_RESULT_HIST_KEYS:
  case QDMI_JOB_RESULT_HIST_VALUES:
    if (job->status_ != QDMI_JOB_STATUS_DONE) {
      return QDMI_ERROR_BADSTATE;
    }
    return IQM_QDMI_device_job_get_results_hist(job, program_index, result,
                                                size, data, size_ret);
  case QDMI_JOB_RESULT_CUSTOM1:
    if (job->status_ != QDMI_JOB_STATUS_DONE) {
      return QDMI_ERROR_BADSTATE;
    }
    // Custom result 1 is reserved for the calibration set ID
    return IQM_QDMI_device_job_get_results_calibration_id(job, size, data,
                                                          size_ret);
  default:
    return QDMI_ERROR_NOTSUPPORTED;
  }
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

namespace {
constexpr std::array SUPPORTED_PROGRAM_FORMATS = {
    QDMI_PROGRAM_FORMAT_QIRBASESTRING,
    QDMI_PROGRAM_FORMAT_IQMJSON,
    QDMI_PROGRAM_FORMAT_CUSTOM2,
};

/// A device with at least this many queued jobs is reported as busy. The IQM
/// on-demand queue is FIFO and executes one job at a time, so a single queued
/// job already occupies the device.
constexpr size_t QUEUE_BUSY_THRESHOLD = 1;

/**
 * @brief Outcome of an optional probe against the IQM Server API.
 */
enum class PROBE_OUTCOME : uint8_t {
  ANSWERED,    ///< The backend answered and the payload was understood.
  UNSUPPORTED, ///< The backend does not expose the endpoint.
  UNAVAILABLE, ///< The backend could not be reached, or failed the request.
};

/**
 * @brief Payload of the queue availability endpoint.
 */
struct Queue_availability {
  /// Number of queued jobs, if the payload reported one.
  std::optional<size_t> queue_length = std::nullopt;
  /// Whether an availability window covers the queue, if the payload listed
  /// windows at all.
  std::optional<bool> is_available = std::nullopt;
};

/**
 * @brief Probe an optional per-quantum-computer endpoint.
 * @param session Initialized device session
 * @param endpoint Endpoint to request for this session's quantum computer
 * @return The parsed JSON body, paired with the outcome of the probe. The body
 *         is only meaningful for @c PROBE_OUTCOME::ANSWERED.
 */
std::pair<PROBE_OUTCOME, nlohmann::json>
Probe_quantum_computer(Session_state *session,
                       const iqm::API_ENDPOINT endpoint) {
  if (!session->quantum_computer_id_.has_value()) {
    return {PROBE_OUTCOME::UNSUPPORTED, {}};
  }

  const auto url =
      session->api_config_->url(endpoint, *session->quantum_computer_id_);
  const auto http_response =
      iqm::http::Get(url, session->token_manager_->get_bearer_token(),
                     *session->connection_pool_, session->request_timeout_,
                     &session->rate_limit_);
  switch (iqm::http::Handle_response(
      http_response, iqm::http::ERROR_LOG_POLICY::LOG_AS_DEBUG)) {
  case QDMI_SUCCESS:
    break;
  case QDMI_ERROR_NOTFOUND:
    // An IQM Server that predates this endpoint. Treat it as a missing signal
    // rather than as a device that is unusable.
    return {PROBE_OUTCOME::UNSUPPORTED, {}};
  default:
    return {PROBE_OUTCOME::UNAVAILABLE, {}};
  }

  auto response = nlohmann::json::parse(http_response.text, nullptr, false);
  if (response.is_discarded() || !response.is_object()) {
    LOG_DEBUG("Response is not a JSON object");
    return {PROBE_OUTCOME::UNAVAILABLE, {}};
  }
  return {PROBE_OUTCOME::ANSWERED, std::move(response)};
}

/**
 * @brief Ask the IQM Server whether the quantum computer is healthy.
 * @param session Initialized device session
 * @return Whether the quantum computer reported itself healthy, paired with the
 *         outcome of the probe.
 */
std::pair<PROBE_OUTCOME, bool> Get_device_health(Session_state *session) {
  const auto [outcome, response] = Probe_quantum_computer(
      session, iqm::API_ENDPOINT::GET_QUANTUM_COMPUTER_HEALTH);
  if (outcome != PROBE_OUTCOME::ANSWERED) {
    return {outcome, false};
  }
  const auto healthy = response.find("healthy");
  if (healthy == response.end() || !healthy->is_boolean()) {
    LOG_DEBUG("Health response does not contain a boolean healthy");
    return {PROBE_OUTCOME::UNAVAILABLE, false};
  }
  return {PROBE_OUTCOME::ANSWERED, healthy->get<bool>()};
}

/**
 * @brief Ask the IQM Server about the queue of the quantum computer.
 * @param session Initialized device session
 * @return The queue availability, paired with the outcome of the probe.
 */
std::pair<PROBE_OUTCOME, Queue_availability>
Get_queue_availability(Session_state *session) {
  const auto [outcome, response] = Probe_quantum_computer(
      session, iqm::API_ENDPOINT::GET_QUEUE_AVAILABILITY);
  if (outcome != PROBE_OUTCOME::ANSWERED) {
    return {outcome, {}};
  }

  Queue_availability availability{};
  const auto queue_length = response.find("queue_length");
  if (queue_length != response.end() && queue_length->is_number_unsigned()) {
    availability.queue_length = queue_length->get<size_t>();
  } else {
    LOG_DEBUG("Queue availability response does not contain a non-negative "
              "integer queue_length");
  }
  if (const auto available = response.find("available");
      available != response.end() && available->is_array()) {
    availability.is_available = !available->empty();
  }
  return {PROBE_OUTCOME::ANSWERED, availability};
}

std::optional<size_t> Get_queue_length(Session_state *session) {
  return Get_queue_availability(session).second.queue_length;
}

/**
 * @brief Derive the device status from what the IQM Server reports right now.
 * @details The status is deliberately not tracked locally: the quantum computer
 *          is shared, so jobs submitted outside this session occupy it just as
 *          much as jobs submitted through it.
 * @param session Initialized device session
 * @return The status to report through @c QDMI_DEVICE_PROPERTY_STATUS
 */
QDMI_Device_Status Get_device_status(Session_state *session) {
  const auto [health_outcome, healthy] = Get_device_health(session);
  if (health_outcome == PROBE_OUTCOME::ANSWERED && !healthy) {
    return QDMI_DEVICE_STATUS_MAINTENANCE;
  }
  if (health_outcome == PROBE_OUTCOME::UNAVAILABLE) {
    // Something is wrong with the backend, so claiming an idle device would
    // invite a submission that is bound to fail.
    return QDMI_DEVICE_STATUS_BUSY;
  }

  const auto [queue_outcome, availability] = Get_queue_availability(session);
  if (queue_outcome == PROBE_OUTCOME::UNAVAILABLE) {
    return QDMI_DEVICE_STATUS_BUSY;
  }
  if (queue_outcome == PROBE_OUTCOME::UNSUPPORTED) {
    // A healthy quantum computer that does not expose a queue.
    return QDMI_DEVICE_STATUS_IDLE;
  }
  if (availability.is_available.has_value() && !*availability.is_available) {
    return QDMI_DEVICE_STATUS_MAINTENANCE;
  }
  if (availability.queue_length.value_or(QUEUE_BUSY_THRESHOLD) >=
      QUEUE_BUSY_THRESHOLD) {
    return QDMI_DEVICE_STATUS_BUSY;
  }
  return QDMI_DEVICE_STATUS_IDLE;
}
} // namespace

int IQM_QDMI_device_session_query_device_property(
    IQM_QDMI_Device_Session handle, const QDMI_Device_Property prop,
    const size_t size, void *value, size_t *size_ret) try {
  auto *session = handle == nullptr ? nullptr : handle->state_.get();
  if (session == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_DEVICE_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    return QDMI_ERROR_BADSTATE;
  }
  if (prop == QDMI_DEVICE_PROPERTY_NAME) {
    if (!session->quantum_computer_alias_.has_value()) {
      return QDMI_ERROR_BADSTATE;
    }
    ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_NAME,
                        session->quantum_computer_alias_->c_str(), prop, size,
                        value, size_ret)
  }
  // NOLINTNEXTLINE(misc-include-cleaner)
  ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_VERSION, IQM_QDMI_DEVICE_VERSION,
                      prop, size, value, size_ret)
  // NOLINTNEXTLINE(misc-include-cleaner)
  ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_LIBRARYVERSION, QDMI_VERSION, prop,
                      size, value, size_ret)
  if (prop == QDMI_DEVICE_PROPERTY_STATUS) {
    const auto device_status = Get_device_status(session);
    ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_PROPERTY_STATUS, QDMI_Device_Status,
                              device_status, prop, size, value, size_ret)
  }
  if (prop == QDMI_DEVICE_PROPERTY_QUEUELENGTH) {
    const auto queue_length = Get_queue_length(session);
    if (!queue_length.has_value()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_PROPERTY_QUEUELENGTH, size_t,
                              *queue_length, prop, size, value, size_ret)
  }
  // The site list includes computational resonators, which are not qubits.
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_PROPERTY_QUBITSNUM, size_t,
                            session->num_qubits_, prop, size, value, size_ret)
  ADD_LIST_PROPERTY(QDMI_DEVICE_PROPERTY_SITES, IQM_QDMI_Site,
                    session->sites_ptr_, prop, size, value, size_ret)
  ADD_LIST_PROPERTY(QDMI_DEVICE_PROPERTY_OPERATIONS, IQM_QDMI_Operation,
                    session->operations_ptr_, prop, size, value, size_ret)
  ADD_LIST_PROPERTY(QDMI_DEVICE_PROPERTY_COUPLINGMAP,
                    (std::pair<IQM_QDMI_Site, IQM_QDMI_Site>{}),
                    session->connectivity_, prop, size, value, size_ret)
  ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_DURATIONUNIT, "us", prop, size,
                      value, size_ret)
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_PROPERTY_DURATIONSCALEFACTOR, double,
                            1.0, prop, size, value, size_ret)
  ADD_LIST_PROPERTY(QDMI_DEVICE_PROPERTY_SUPPORTEDPROGRAMFORMATS,
                    QDMI_Program_Format, SUPPORTED_PROGRAM_FORMATS, prop, size,
                    value, size_ret)
  // Custom device property 1 exposes the current calibration set ID.
  ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_CUSTOM1,
                      session->calibration_set_id_.c_str(), prop, size, value,
                      size_ret)
  return QDMI_ERROR_NOTSUPPORTED;
} catch (const iqm::ClientAuthenticationError &) {
  return QDMI_ERROR_PERMISSIONDENIED;
} catch (const std::bad_alloc &) {
  return QDMI_ERROR_OUTOFMEM;
} catch (...) {
  return QDMI_ERROR_FATAL;
}

int IQM_QDMI_device_session_query_site_property(IQM_QDMI_Device_Session session,
                                                IQM_QDMI_Site site,
                                                const QDMI_Site_Property prop,
                                                const size_t size, void *value,
                                                size_t *size_ret) {
  if (session == nullptr || site == nullptr ||
      (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_SITE_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  ADD_SINGLE_VALUE_PROPERTY(QDMI_SITE_PROPERTY_INDEX, size_t, site->id_, prop,
                            size, value, size_ret)
  if (site->t1_ > 0) {
    ADD_SINGLE_VALUE_PROPERTY(QDMI_SITE_PROPERTY_T1, uint64_t, site->t1_, prop,
                              size, value, size_ret)
  }
  if (site->t2_ > 0) {
    ADD_SINGLE_VALUE_PROPERTY(QDMI_SITE_PROPERTY_T2, uint64_t, site->t2_, prop,
                              size, value, size_ret)
  }
  ADD_STRING_PROPERTY(QDMI_SITE_PROPERTY_NAME, site->name_.c_str(), prop, size,
                      value, size_ret)
  return QDMI_ERROR_NOTSUPPORTED;
}

int IQM_QDMI_device_session_query_operation_property(
    IQM_QDMI_Device_Session handle, IQM_QDMI_Operation operation,
    const size_t num_sites, const IQM_QDMI_Site *sites, const size_t num_params,
    const double *params, const QDMI_Operation_Property prop, const size_t size,
    void *value, size_t *size_ret) {
  auto *session = handle == nullptr ? nullptr : handle->state_.get();
  if (session == nullptr || operation == nullptr ||
      (sites != nullptr && num_sites == 0) ||
      (params != nullptr && num_params == 0) ||
      (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_OPERATION_PROPERTY) ||
      !session->operations_sites_map_.contains(operation) ||
      session->operations_sites_map_.at(operation).empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  // General properties
  ADD_STRING_PROPERTY(QDMI_OPERATION_PROPERTY_NAME, operation->name_.c_str(),
                      prop, size, value, size_ret)

  const auto &available_sites_for_op =
      session->operations_sites_map_.at(operation);
  const auto num_op_sites = available_sites_for_op.front().size();
  ADD_SINGLE_VALUE_PROPERTY(QDMI_OPERATION_PROPERTY_QUBITSNUM, size_t,
                            num_op_sites, prop, size, value, size_ret)
  if (sites != nullptr && num_sites != num_op_sites) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }

  if (prop == QDMI_OPERATION_PROPERTY_SITES) {
    std::vector<IQM_QDMI_Site> sites_list;
    sites_list.reserve(num_op_sites * available_sites_for_op.size());
    for (const auto &site_group : available_sites_for_op) {
      sites_list.insert(sites_list.end(), site_group.begin(), site_group.end());
    }
    ADD_LIST_PROPERTY(QDMI_OPERATION_PROPERTY_SITES, IQM_QDMI_Site, sites_list,
                      prop, size, value, size_ret);
  }

  if (sites != nullptr) {
    // wrap the sites parameter in a vector
    auto sites_vec = std::vector<IQM_QDMI_Site>(sites, sites + num_sites);
    // need to find this vector in the list of available sites
    auto it = std::ranges::find(available_sites_for_op, sites_vec);
    // MOVE is directional and must stay ordered as [qubit, resonator].
    const bool is_directional = operation->name_ == "move";
    if (it == available_sites_for_op.end() && num_op_sites == 2 &&
        !is_directional) {
      // try with reversed sites
      std::ranges::reverse(sites_vec);
      it = std::ranges::find(available_sites_for_op, sites_vec);
    }
    if (it == available_sites_for_op.end()) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
  }
  size_t num_op_params = 0;
  if (operation->name_ == "prx") {
    num_op_params = 2;
  } else if (operation->name_ == "prx_12") {
    num_op_params = 1;
  }
  ADD_SINGLE_VALUE_PROPERTY(QDMI_OPERATION_PROPERTY_PARAMETERSNUM, size_t,
                            num_op_params, prop, size, value, size_ret)
  if (params != nullptr && num_params != num_op_params) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }

  if (num_op_sites == 1) {
    const auto it =
        session->operations_single_qubit_fidelity_map_.find(operation);
    if (it == session->operations_single_qubit_fidelity_map_.end()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    auto &single_qubit_fidelity_map = it->second;
    if (sites != nullptr) {
      const auto fid_it = single_qubit_fidelity_map.find(sites[0]);
      if (fid_it == single_qubit_fidelity_map.end()) {
        return QDMI_ERROR_NOTSUPPORTED;
      }
      ADD_SINGLE_VALUE_PROPERTY(QDMI_OPERATION_PROPERTY_FIDELITY, double,
                                fid_it->second, prop, size, value, size_ret)
    }
  }
  if (num_op_sites == 2) {
    const auto it = session->operations_two_qubit_fidelity_map_.find(operation);
    if (it == session->operations_two_qubit_fidelity_map_.end()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    auto &two_qubit_fidelity_map = it->second;
    if (sites != nullptr) {
      auto fid_it = two_qubit_fidelity_map.find({sites[0], sites[1]});
      if (fid_it == two_qubit_fidelity_map.end()) {
        fid_it = two_qubit_fidelity_map.find({sites[1], sites[0]});
      }
      if (fid_it == two_qubit_fidelity_map.end()) {
        return QDMI_ERROR_NOTSUPPORTED;
      }
      ADD_SINGLE_VALUE_PROPERTY(QDMI_OPERATION_PROPERTY_FIDELITY, double,
                                fid_it->second, prop, size, value, size_ret)
    }
  }

  return QDMI_ERROR_NOTSUPPORTED;
}
