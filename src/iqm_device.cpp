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

#include "iqm-qdmi-device/constants.h"
#include "iqm_qdmi/calibration.h"
#include "iqm_qdmi/device.h"

#include "http_client.hpp"
#include "iqm_api_config.hpp"
#include "iqm_auth.hpp"
#include "logging.hpp"
#include "study_trace.hpp"

#include "cpr/bearer.h"
#include "cpr/connection_pool.h"
#include "cpr/cprtypes.h"
#include "cpr/response.h"
#include "cpr/timeout.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <future>
#include <ios>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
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

struct Session_http {
  std::mutex mutex;
  std::list<cpr::ConnectionPool> idle;
  iqm::http::Rate_limit_budget quota;
  std::mutex availability;
  std::once_flag calibration_probe;
  bool supports_calibration_jobs = false;
};

} // namespace

/**
 * @brief Implementation of the IQM_QDMI_Device_Session structure.
 */
struct IQM_QDMI_Device_Session_impl_d {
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

  std::unique_ptr<Session_http> http_;

  /// Session status
  IQM_QDMI_DEVICE_SESSION_STATUS session_status_ =
      IQM_QDMI_DEVICE_SESSION_STATUS::ALLOCATED;

  /// @brief Number of qubits on the device.
  /// @details Distinct from @c sites_.size(), which also counts the
  ///          computational resonators.
  size_t num_qubits_ = 0;

  /// UUID or alias requested before discovery.
  std::optional<std::string> requested_backend_;

  /// Availability probes can resolve a UUID lazily on older servers.
  /// The alias is fixed before the session is published.
  std::string quantum_computer_id_;
  std::string quantum_computer_alias_;

  /// Optional calibration selected before session initialization.
  std::optional<std::string> requested_calibration_set_id_;

  /// Calibration set id
  std::string calibration_set_id_;

  /// Fetch station data only when a client requests payload capabilities.
  struct Feedback {
    std::once_flag discovery;
    std::set<size_t> measured;
    std::set<size_t> drives;
    std::string capabilities;
  };
  std::unique_ptr<Feedback> feedback_ = std::make_unique<Feedback>();

  /// Sites of the device
  std::unordered_map<IQM_QDMI_Site, std::unique_ptr<IQM_QDMI_Site_impl_d>>
      sites_;
  std::vector<IQM_QDMI_Site_impl_d *> sites_ptr_;
  std::unordered_map<std::string, IQM_QDMI_Site_impl_d *> sites_map_;

  /// Site connectivity
  std::vector<std::array<IQM_QDMI_Site, 2>> connectivity_;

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

/**
 * @brief Implementation of the IQM_QDMI_Device_Job structure.
 */
struct IQM_QDMI_Device_Job_impl_d {
  /// The session this job belongs to.
  IQM_QDMI_Device_Session session_ = nullptr;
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
  size_t num_shots_ = 1;
  /// Optional IQM run-request fields.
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
  /// Latest server timeline, serialized only when queried.
  nlohmann::json timeline_;
  std::string serialized_timeline_;
  /// Local session pin until IQM reports the calibration used for compilation.
  std::string calibration_set_id_;
  /// Latest server error messages, serialized as a JSON array.
  std::string error_messages_;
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
  std::optional<bool> is_applicable_everywhere_;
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

int IQM_QDMI_device_initialize() {
  const iqm_study_trace::Span trace{"device_initialize"};
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_finalize() {
  const iqm_study_trace::FlushScope flush_scope{true};
  const iqm_study_trace::Span trace{"device_finalize"};
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_session_alloc(IQM_QDMI_Device_Session *session) {
  const iqm_study_trace::Span trace{"session_alloc"};
  if (session == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  *session = new IQM_QDMI_Device_Session_impl_d();
  LOG_INFO("Allocated new device session");
  return QDMI_SUCCESS;
}

namespace {
/// Each active request needs its own libcurl connection cache. Keep this
/// object alive until CPR has destroyed the response and its curl handle.
class Request {
  Session_http &http_;
  std::list<cpr::ConnectionPool> active_;

public:
  const std::optional<cpr::Bearer> token;
  std::chrono::milliseconds timeout;

  explicit Request(IQM_QDMI_Device_Session session)
      : http_(*session->http_),
        token(session->token_manager_->get_bearer_token()),
        timeout(session->request_timeout_) {
    const std::scoped_lock lock(http_.mutex);
    if (http_.idle.empty()) {
      active_.emplace_back();
    } else {
      active_.splice(active_.begin(), http_.idle, http_.idle.begin());
    }
  }
  Request(const Request &) = delete;
  Request &operator=(const Request &) = delete;
  Request(Request &&) = delete;
  Request &operator=(Request &&) = delete;

  ~Request() {
    const std::scoped_lock lock(http_.mutex);
    http_.idle.splice(http_.idle.begin(), active_);
  }

  [[nodiscard]] cpr::Response
  get(const cpr::Url &url,
      const iqm::http::ERROR_LOG_POLICY policy =
          iqm::http::ERROR_LOG_POLICY::LOG_AS_ERROR) const {
    return iqm::http::Get(url, token, active_.front(), timeout, &http_.quota,
                          policy);
  }

  [[nodiscard]] cpr::Response post(const cpr::Url &url,
                                   std::string_view body) const {
    return iqm::http::Post(url, token, active_.front(), body, timeout,
                           &http_.quota);
  }
};

std::optional<std::string> Get_nonempty_env_var(const char *name) {
  if (const char *value = std::getenv(name);
      value != nullptr && value[0] != '\0') {
    return std::string{value};
  }
  return std::nullopt;
}

void Apply_environment_session_defaults(IQM_QDMI_Device_Session session) {
  auto env_base_url = Get_nonempty_env_var("IQM_SERVER_URL");
  if (!env_base_url.has_value()) {
    env_base_url = Get_nonempty_env_var("IQM_BASE_URL");
  }
  LOG_DEBUG(std::string("IQM_SERVER_URL/IQM_BASE_URL environment default is ") +
            (env_base_url.has_value() ? "set" : "unset"));
  if (session->base_url_.empty() && env_base_url.has_value()) {
    session->base_url_ = *env_base_url;
  }

  if (!session->requested_backend_) {
    session->requested_backend_ = Get_nonempty_env_var("IQM_QUANTUM_COMPUTER");
  }
}

// A list with fewer entries than ordered pairs cannot cover every pair.
bool Has_fewer_than_all_pairs(size_t num_sites, size_t num_entries) {
  return num_sites > 1 && num_entries / num_sites < num_sites - 1;
}

bool Canonical_uuid(std::string_view id);

bool Has_direct_alias(IQM_QDMI_Device_Session session) {
  const auto &backend = session->requested_backend_;
  return backend && !Canonical_uuid(*backend) && *backend != "." &&
         *backend != ".." &&
         backend->find_first_not_of(
             "abcdefghijklmnopqrstuvwxyz"
             "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:-") == std::string::npos;
}

int Resolve_quantum_computer(IQM_QDMI_Device_Session session) try {
  const auto qc_list_url =
      session->api_config_->url(iqm::API_ENDPOINT::GET_QUANTUM_COMPUTERS);
  const Request request{session};
  const auto qc_list_response = request.get(qc_list_url);
  if (const auto status = iqm::http::Handle_response(qc_list_response);
      status != QDMI_SUCCESS) {
    return status;
  }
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

  auto selected = json_qc_list.begin();
  if (const auto &backend = session->requested_backend_) {
    const auto find_backend = [&](const char *key) {
      return std::ranges::find_if(
          json_qc_list, [&](const auto &qc) { return qc.at(key) == *backend; });
    };
    selected = find_backend("id");
    if (selected == json_qc_list.end()) {
      selected = find_backend("alias");
    }
    if (selected == json_qc_list.end()) {
      LOG_ERROR("Requested quantum computer not found");
      return QDMI_ERROR_FATAL;
    }
  }
  if (session->quantum_computer_alias_.empty()) {
    session->quantum_computer_alias_ = selected->at("alias").get<std::string>();
  }
  const auto &id = selected->at("id").get_ref<const std::string &>();
  if (session->quantum_computer_alias_.empty() || id.empty()) {
    return QDMI_ERROR_FATAL;
  }
  session->quantum_computer_id_ = id;
  return QDMI_SUCCESS;
} catch (const nlohmann::json::exception &) {
  LOG_ERROR("Invalid quantum computer identifiers");
  return QDMI_ERROR_FATAL;
}

int Process_static_quantum_architecture(IQM_QDMI_Device_Session session) {
  const Request request{session};
  const auto arch_url = session->api_config_->url(
      iqm::API_ENDPOINT::GET_STATIC_QUANTUM_ARCHITECTURE,
      session->quantum_computer_alias_);
  const auto arch_response = request.get(arch_url);
  if (const auto status = iqm::http::Handle_response(arch_response);
      status != QDMI_SUCCESS) {
    if (status == QDMI_ERROR_NOTFOUND &&
        session->quantum_computer_id_.empty()) {
      LOG_ERROR("Requested quantum computer or architecture not found");
      return QDMI_ERROR_FATAL;
    }
    return status;
  }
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
    auto site = std::make_unique<IQM_QDMI_Site_impl_d>();
    site->name_ = site_name;
    site->id_ = site_index;
    session->sites_ptr_.emplace_back(site.get());
    session->sites_map_[site->name_] = site.get();
    session->sites_.emplace(site.get(), std::move(site));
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
    session->connectivity_.push_back({site1, site2});
    session->connectivity_.push_back({site2, site1});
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

std::optional<bool>
Operation_applicability(size_t num_sites,
                        const std::vector<std::vector<IQM_QDMI_Site>> &loci) {
  const auto arity = loci.front().size();
  if (arity == 1) {
    std::vector<bool> supported(num_sites);
    for (const auto &locus : loci) {
      supported[locus.front()->id_] = true;
    }
    return std::ranges::all_of(supported, std::identity{});
  }
  // With at least two operands, each ordered pair needs a supported tuple.
  if (arity <= num_sites && Has_fewer_than_all_pairs(num_sites, loci.size())) {
    return false;
  }
  return std::nullopt;
}

/// Register a gate only when its placements have a describable arity.
void Register_operation(IQM_QDMI_Device_Session session,
                        const std::string &name,
                        const std::string &implementation,
                        std::vector<std::vector<IQM_QDMI_Site>> loci) {
  if (!Loci_are_describable(name, loci)) {
    return;
  }
  auto &operation = session->operations_.emplace_back(
      std::make_unique<IQM_QDMI_Operation_impl_d>());
  operation->name_ = name;
  operation->implementation_ = implementation;
  operation->is_applicable_everywhere_ =
      Operation_applicability(session->sites_ptr_.size(), loci);
  session->operations_ptr_.emplace_back(operation.get());
  session->operations_map_[name] = operation.get();
  session->operations_sites_map_[operation.get()] = std::move(loci);
}

/// Record calibrated feedback endpoints and infer conditional reset where
/// the same qubit also has a PRX implementation.
void Register_feedback(
    IQM_QDMI_Device_Session session,
    const std::vector<std::vector<IQM_QDMI_Site>> &conditional,
    bool has_reset) {
  const auto measure = session->operations_map_.find("measure");
  if (measure == session->operations_map_.end()) {
    return;
  }
  const auto qubits = [session](const auto &loci) {
    std::set<size_t> sites;
    for (const auto &locus : loci) {
      if (locus.size() == 1 && locus.front()->id_ < session->num_qubits_) {
        sites.insert(locus.front()->id_);
      }
    }
    return sites;
  };
  auto &feedback = *session->feedback_;
  feedback.measured =
      qubits(session->operations_sites_map_.at(measure->second));
  feedback.drives = qubits(conditional);
  const auto prx = session->operations_map_.find("prx");
  if (has_reset || prx == session->operations_map_.end()) {
    return;
  }
  const auto driven = qubits(session->operations_sites_map_.at(prx->second));
  std::vector<std::vector<IQM_QDMI_Site>> loci;
  for (const auto site : feedback.drives) {
    if (feedback.measured.contains(site) && driven.contains(site)) {
      loci.push_back({session->sites_ptr_[site]});
    }
  }
  if (!loci.empty()) {
    Register_operation(session, "reset", "", std::move(loci));
  }
}

int Process_architectures(IQM_QDMI_Device_Session session) {
  std::future<int> sites;
  if (session->quantum_computer_id_.empty()) {
    sites = std::async(Process_static_quantum_architecture, session);
  } else if (const auto status = Process_static_quantum_architecture(session);
             status != QDMI_SUCCESS) {
    return status;
  }
  const auto dyn_arch_url = session->api_config_->url(
      iqm::API_ENDPOINT::GET_DYNAMIC_QUANTUM_ARCHITECTURE,
      session->quantum_computer_alias_, session->calibration_set_id_);
  const Request request{session};
  const auto dyn_arch_response = request.get(dyn_arch_url);
  if (sites.valid()) {
    if (const auto status = sites.get(); status != QDMI_SUCCESS) {
      return status;
    }
  }
  if (const auto status = iqm::http::Handle_response(dyn_arch_response);
      status != QDMI_SUCCESS) {
    return status;
  }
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
  session->operations_.reserve(gates.size() + 1);
  session->operations_map_.reserve(gates.size() + 1);
  std::vector<std::vector<IQM_QDMI_Site>> feedback_loci;
  for (const auto &[gate_name, gate_details] : gates.items()) {
    if (gate_name == "reset_wait" || gate_name == "measure_fidelity") {
      continue;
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

    if (gate_name == "cc_prx") {
      feedback_loci = std::move(loci);
      continue;
    }
    Register_operation(session, gate_name, default_implementation,
                       std::move(loci));
  }

  if (!feedback_loci.empty()) {
    Register_feedback(session, feedback_loci, gates.contains("reset"));
  }

  // Delay is an uncalibrated circuit operation on physical qubits.
  if (!gates.contains("delay") && session->num_qubits_ != 0) {
    std::vector<std::vector<IQM_QDMI_Site>> loci;
    loci.reserve(session->num_qubits_);
    for (size_t i = 0; i < session->num_qubits_; ++i) {
      loci.push_back({session->sites_ptr_[i]});
    }
    Register_operation(session, "delay", "", std::move(loci));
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

int Process_calibration_metrics(IQM_QDMI_Device_Session session) {
  LOG_INFO(
      "Processing calibration set quality metrics for calibration set ID: " +
      session->calibration_set_id_);
  const auto calibration_url = session->api_config_->url(
      iqm::API_ENDPOINT::GET_CALIBRATION_SET_QUALITY_METRICS,
      session->quantum_computer_alias_, session->calibration_set_id_);
  const Request request{session};
  const auto calibration_response = request.get(calibration_url);
  if (const auto status = iqm::http::Handle_response(calibration_response);
      status != QDMI_SUCCESS) {
    return status;
  }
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

  for (auto *const qubit : session->sites_ptr_) {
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

/// One device tick is a sample on every qubit drive. Trigger clocks and
/// instruction granularity do not determine the sample period.
std::optional<double> Drive_period(IQM_QDMI_Device_Session session,
                                   const nlohmann::json &channels) try {
  double rate = 0.;
  for (size_t i = 0; i < session->num_qubits_; ++i) {
    const auto &drive =
        channels.at(session->sites_ptr_[i]->name_ + "__drive.awg");
    const auto sample = drive.at("sampling_rate").get<double>();
    if (!(sample > 0.) || (i != 0 && sample != rate)) {
      return std::nullopt;
    }
    rate = sample;
  }
  if (rate > 0. && std::isfinite(1. / rate)) {
    return 1. / rate;
  }
  return std::nullopt;
} catch (const nlohmann::json::exception &) {
  return std::nullopt;
}

/// Join calibrated measurements to the readout channels of conditional drives.
std::optional<std::set<std::pair<size_t, size_t>>>
Feedback_routes(IQM_QDMI_Device_Session session, const nlohmann::json &channels,
                const nlohmann::json &design) try {
  // The station returns one record per DUT, with no guaranteed order.
  if (!design.is_array() || design.size() != 1) {
    return std::nullopt;
  }
  const auto &drives = session->feedback_->drives;
  const auto &measured = session->feedback_->measured;
  const auto &lines =
      design.front().at("content").at("components").at("probe_line");
  if (!lines.is_array()) {
    return std::nullopt;
  }
  std::unordered_map<std::string, std::vector<size_t>> sources;
  for (const auto &line : lines) {
    const auto [source, inserted] =
        sources.try_emplace(line.at("name").get<std::string>() + "__readout");
    if (!inserted) {
      return std::nullopt;
    }
    for (const auto &name :
         line.at("connections").get_ref<const nlohmann::json::array_t &>()) {
      const auto site =
          session->sites_map_.find(name.get_ref<const std::string &>());
      if (site != session->sites_map_.end() &&
          measured.contains(site->second->id_)) {
        source->second.push_back(site->second->id_);
      }
    }
  }
  std::set<std::pair<size_t, size_t>> routes;
  for (const auto drive : drives) {
    const auto &name = session->sites_ptr_[drive]->name_;
    const auto &inputs =
        channels.at(name + "__drive.awg").at("fast_feedback_sources");
    for (const auto &input :
         inputs.get_ref<const nlohmann::json::array_t &>()) {
      const auto line = sources.find(input.get_ref<const std::string &>());
      if (line == sources.end()) {
        return std::nullopt;
      }
      for (const auto source : line->second) {
        routes.emplace(source, drive);
      }
    }
  }
  return routes;
} catch (const nlohmann::json::exception &) {
  return std::nullopt;
}

std::string Payload_capabilities(IQM_QDMI_Device_Session session) {
  const auto artifact = [session](iqm::API_ENDPOINT endpoint) {
    const auto url =
        session->api_config_->url(endpoint, session->quantum_computer_alias_);
    const Request request{session};
    const auto response =
        request.get(url, iqm::http::ERROR_LOG_POLICY::LOG_AS_DEBUG);
    if (iqm::http::Handle_response(response) != QDMI_SUCCESS) {
      return nlohmann::json{};
    }
    return nlohmann::json::parse(response.text, nullptr, false);
  };
  std::future<nlohmann::json> design;
  if (!session->feedback_->drives.empty() &&
      !session->feedback_->measured.empty()) {
    const auto policy = Has_direct_alias(session)
                            ? std::launch::async | std::launch::deferred
                            : std::launch::deferred;
    design = std::async(policy, artifact,
                        iqm::API_ENDPOINT::GET_CHIP_DESIGN_RECORDS);
  }
  const auto channels = artifact(iqm::API_ENDPOINT::GET_CHANNEL_PROPERTIES);
  nlohmann::json metadata = {
      {"schema", "mqt.payload-capabilities.v1"},
      {"capabilities", nlohmann::json::array()},
  };
  if (auto dt = Drive_period(session, channels)) {
    metadata["dt"] = *dt;
  }
  if (!design.valid()) {
    metadata["feedback_routes"] = nlohmann::json::array();
    return metadata.dump();
  }
  if (!channels.is_object()) {
    return {};
  }
  const auto routes = Feedback_routes(session, channels, design.get());
  if (!routes) {
    return metadata.contains("dt") ? metadata.dump() : std::string{};
  }
  metadata["feedback_routes"] = *routes;
  if (!routes->empty()) {
    metadata["capabilities"].push_back({
        {"id", "forward-branching"},
        {
            "constraints",
            {
                {"max-control-flow-nesting-depth", 1},
                {"max-condition-width", 1},
                {"requires-register-equality", 1},
                {"unitary-only-branches", 1},
            },
        },
    });
  }
  return metadata.dump();
}

int Initialize_device_session(IQM_QDMI_Device_Session session,
                              IQM_QDMI_Device_Session handle) {
  const auto fetch = [handle, session](const char *event, auto process) {
    const iqm_study_trace::Span trace{event, handle};
    return process(session);
  };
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

  // An explicit alias can address the device directly. Keep discovery for
  // default selection, UUID precedence and aliases needing URL escaping.
  if (Has_direct_alias(session)) {
    session->quantum_computer_alias_ = *session->requested_backend_;
  } else if (const auto status = Resolve_quantum_computer(session);
             status != QDMI_SUCCESS) {
    return status;
  }
  session->calibration_set_id_ =
      session->requested_calibration_set_id_.value_or("default");
  if (const auto ret = fetch("fetch_architectures", Process_architectures);
      ret != QDMI_SUCCESS) {
    return ret;
  }
  if (const auto ret =
          fetch("fetch_calibration_metrics", Process_calibration_metrics);
      ret != QDMI_SUCCESS) {
    return ret;
  }

  LOG_INFO("Device session initialized successfully");
  return QDMI_SUCCESS;
}
} // namespace

int IQM_QDMI_device_session_init(IQM_QDMI_Device_Session session) try {
  const iqm_study_trace::Span trace{"session_init", session};
  if (session == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ == IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    LOG_ERROR("Session is already initialized");
    return QDMI_ERROR_BADSTATE;
  }

  auto initialized = IQM_QDMI_Device_Session_impl_d{};
  initialized.base_url_ = session->base_url_;
  initialized.token_ = session->token_;
  initialized.tokens_file_ = session->tokens_file_;
  initialized.request_timeout_ = session->request_timeout_;
  initialized.http_ = std::make_unique<Session_http>();
  initialized.requested_backend_ = session->requested_backend_;
  initialized.requested_calibration_set_id_ =
      session->requested_calibration_set_id_;
  if (const auto status = Initialize_device_session(&initialized, session);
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
  const iqm_study_trace::FlushScope flush_scope{true};
  const iqm_study_trace::Span trace{"session_free", session};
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
} // namespace

int IQM_QDMI_device_session_set_parameter(IQM_QDMI_Device_Session session,
                                          QDMI_Device_Session_Parameter param,
                                          const size_t size,
                                          const void *value) {
  const iqm_study_trace::Span trace("session_set_parameter", session, nullptr,
                                    -1,
                                    {
                                        {"param", param},
                                        {"size", size},
                                    });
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
  case QDMI_DEVICE_SESSION_PARAMETER_BACKEND: {
    if (value == nullptr) {
      return QDMI_SUCCESS;
    }
    const auto *text = static_cast<const char *>(value);
    const auto *end = static_cast<const char *>(std::memchr(text, '\0', size));
    if (end == nullptr || end == text) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    session->requested_backend_.emplace(text, end);
    return QDMI_SUCCESS;
  }
  case IQM_QDMI_DEVICE_SESSION_PARAMETER_CALIBRATION_SET_ID:
    return Set_uuid(session->requested_calibration_set_id_, size, value);
  case QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT: {
    if (value == nullptr) {
      return QDMI_SUCCESS;
    }
    if (size != sizeof(uint64_t)) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    uint64_t timeout_milliseconds = 0;
    std::memcpy(&timeout_milliseconds, value, sizeof(timeout_milliseconds));
    using TransportMillis = decltype(cpr::Timeout{0}.Milliseconds());
    if (timeout_milliseconds == 0 ||
        !std::in_range<TransportMillis>(timeout_milliseconds)) {
      return QDMI_ERROR_INVALIDARGUMENT;
    }
    session->request_timeout_ = std::chrono::milliseconds{
        static_cast<std::chrono::milliseconds::rep>(timeout_milliseconds)};
    return QDMI_SUCCESS;
  }
  default:
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (value != nullptr) {
    *value_str = std::string(static_cast<const char *>(value), size - 1);
  }
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_session_create_device_job(IQM_QDMI_Device_Session session,
                                              IQM_QDMI_Device_Job *job) {
  const iqm_study_trace::Span trace{"session_create_device_job", session};
  if (session == nullptr || job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    LOG_ERROR("Creating job in wrong state");
    return QDMI_ERROR_BADSTATE;
  }

  *job = new IQM_QDMI_Device_Job_impl_d;
  (*job)->session_ = session;
  (*job)->calibration_set_id_ = session->calibration_set_id_;
  (*job)->status_ = QDMI_JOB_STATUS_CREATED;
  LOG_INFO("Created new device job");
  return QDMI_SUCCESS;
}

namespace {
void Update_job_metadata(IQM_QDMI_Device_Job job, nlohmann::json &response,
                         const std::optional<cpr::Bearer> &token) {
  if (const auto timeline = response.find("timeline");
      timeline != response.end() && timeline->is_array()) {
    job->timeline_ = std::move(*timeline);
    job->serialized_timeline_.clear();
  }
  if (job->calibration_) {
    return;
  }
  if (const auto compilation = response.find("compilation");
      compilation != response.end() && compilation->is_object()) {
    if (const auto id = compilation->find("calibration_set_id");
        id != compilation->end() && id->is_string() &&
        Canonical_uuid(id->get_ref<const std::string &>())) {
      job->calibration_set_id_ = id->get<std::string>();
    }
  }
  if (const auto errors = response.find("errors");
      errors != response.end() && errors->is_array()) {
    auto messages = nlohmann::json::array();
    for (const auto &error : *errors) {
      if (const auto message = error.find("message");
          message != error.end() && message->is_string()) {
        messages.push_back(iqm::http::Diagnostic_text(
            message->get_ref<const std::string &>(), token, false));
        if (job->status_ == QDMI_JOB_STATUS_FAILED) {
          LOG_ERROR("Job " + job->job_id_ +
                    " failed: " + messages.back().dump(-1, ' ', true));
        }
      }
    }
    job->error_messages_ =
        messages.dump(-1, ' ', true, nlohmann::json::error_handler_t::replace);
  }
}

bool Is_job_done(IQM_QDMI_Device_Job job) {
  assert(job != nullptr);
  return job->status_ == QDMI_JOB_STATUS_DONE ||
         job->status_ == QDMI_JOB_STATUS_CANCELED ||
         job->status_ == QDMI_JOB_STATUS_FAILED;
}

int Set_job_status(IQM_QDMI_Device_Job job, nlohmann::json &response,
                   const std::optional<cpr::Bearer> &token) {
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
  } else {
    LOG_ERROR("Unknown job status: " +
              iqm::http::Diagnostic_text(native_status, token));
    return QDMI_ERROR_FATAL;
  }
  if (auto *output = iqm_study_trace::Stream();
      output != nullptr && Is_job_done(job)) {
    iqm_study_trace::Write_job_event(
        output, iqm_study_trace::Provider_timing(job->job_id_, response));
  }
  Update_job_metadata(job, response, token);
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

/// Collect output positions and validate feedback references in circuit order.
/// Reattaching only needs the readout of an already accepted circuit.
bool Set_output_layout(IQM_QDMI_Device_Job_impl_d::Program_results &result,
                       const nlohmann::json &circuit, bool validate_feedback) {
  const auto &instructions = circuit.at("instructions");
  if (!instructions.is_array()) {
    return false;
  }
  std::vector<std::pair<std::string, size_t>> layout;
  std::unordered_set<std::string_view> keys;
  std::unordered_map<std::string_view, const nlohmann::json *> sources;
  for (const auto &instruction : instructions) {
    const auto &name = instruction.at("name");
    if (name == "measure") {
      const auto &args = instruction.at("args");
      const auto &key = args.at("key").get_ref<const std::string &>();
      const auto &locus = instruction.at("locus");
      if (key.empty() || !locus.is_array() || locus.empty() ||
          !keys.insert(key).second) {
        return false;
      }
      layout.emplace_back(key, locus.size());
      if (validate_feedback) {
        const auto signal = args.find("feedback_key");
        if (signal != args.end() &&
            (!signal->is_string() ||
             !sources.emplace(signal->get_ref<const std::string &>(), &locus)
                  .second)) {
          LOG_ERROR("Measurement feedback keys must be unique strings within a "
                    "circuit");
          return false;
        }
      }
    } else if (validate_feedback && name == "cc_prx") {
      const auto args = instruction.find("args");
      if (args == instruction.end() || !args->is_object()) {
        LOG_ERROR("cc_prx requires feedback arguments");
        return false;
      }
      const auto key = args->find("feedback_key");
      const auto qubit = args->find("feedback_qubit");
      if (key == args->end() || !key->is_string() || qubit == args->end() ||
          !qubit->is_string()) {
        LOG_ERROR("cc_prx requires a string feedback_key and feedback_qubit");
        return false;
      }
      const auto source = sources.find(key->get_ref<const std::string &>());
      if (source == sources.end() ||
          std::ranges::find(*source->second, *qubit) == source->second->end()) {
        LOG_ERROR("cc_prx must refer to an earlier measurement containing the "
                  "feedback qubit");
        return false;
      }
    }
  }
  result.output_layout = std::move(layout);
  return true;
}
} // namespace

int IQM_QDMI_device_session_retrieve_device_job_by_id(
    IQM_QDMI_Device_Session session, const char *job_id,
    IQM_QDMI_Device_Job *job) {
  const iqm_study_trace::FlushScope flush_scope;
  const iqm_study_trace::Span trace{
      "session_retrieve_device_job_by_id",
      session,
  };
  if (session == nullptr || job_id == nullptr || job_id[0] == '\0' ||
      job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  *job = nullptr;
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    return QDMI_ERROR_BADSTATE;
  }

  try {
    auto retrieved_job = std::make_unique<IQM_QDMI_Device_Job_impl_d>();
    retrieved_job->session_ = session;
    retrieved_job->job_id_ = job_id;
    retrieved_job->retrieved_ = true;
    {
      const auto job_status_url =
          session->api_config_->url(iqm::API_ENDPOINT::GET_JOB_STATUS, job_id);
      const Request request{session};
      const auto job_status_response = request.get(job_status_url);
      if (const auto status = iqm::http::Handle_response(job_status_response);
          status != QDMI_SUCCESS) {
        return status;
      }

      auto job_status_json = nlohmann::json::parse(job_status_response.text);
      if (job_status_json.value("type", "circuit") != "circuit") {
        return QDMI_ERROR_NOTSUPPORTED;
      }

      if (const auto status = Set_job_status(retrieved_job.get(),
                                             job_status_json, request.token);
          status != QDMI_SUCCESS) {
        return status;
      }
    }
    const Request request{session};
    const auto payload_response = request.get(
        session->api_config_->url(iqm::API_ENDPOINT::GET_JOB_PAYLOAD, job_id));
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
          !Set_output_layout(retrieved_job->results_[i], circuits[i],
                             /*validate_feedback=*/false)) {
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
  const iqm_study_trace::FlushScope flush_scope{true};
  const iqm_study_trace::Span trace{"job_free", nullptr, job};
  LOG_INFO("Freeing device job");
  delete job;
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
    if (const auto it = options.find("use_timeslot");
        it != options.end() && !it->is_boolean()) {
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
                                      const size_t size, const void *value) {
  const iqm_study_trace::Span trace("job_set_parameter", nullptr, job, -1,
                                    {
                                        {"param", param},
                                        {"size", size},
                                    });
  if (job == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(param, QDMI_DEVICE_JOB_PARAMETER)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->status_ != QDMI_JOB_STATUS_CREATED) {
    LOG_ERROR("Setting job parameter in wrong state");
    return QDMI_ERROR_BADSTATE;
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
  case IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS:
    if (value != nullptr) {
      return Set_run_request_options(job, size, value);
    }
    return QDMI_SUCCESS;
  default:
    return QDMI_ERROR_NOTSUPPORTED;
  }
}

int IQM_QDMI_device_job_set_programs(IQM_QDMI_Device_Job job,
                                     const QDMI_Program_Format format,
                                     const size_t count, const size_t *sizes,
                                     const void *const *programs) try {
  const iqm_study_trace::Span trace("job_set_programs", nullptr, job, -1,
                                    {
                                        {"format", format},
                                        {"count", count},
                                    });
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
      format != QDMI_PROGRAM_FORMAT_QIRBASESTRING) {
    return QDMI_ERROR_NOTSUPPORTED;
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
  const iqm_study_trace::Span trace("job_get_program", nullptr, job, -1,
                                    {
                                        {"programIndex", program_index},
                                        {"size", size},
                                        {"sizeOnly", data == nullptr},
                                    });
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
  const iqm_study_trace::Span trace("job_get_program_status", nullptr, job, -1,
                                    {
                                        {"programIndex", program_index},
                                    });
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
  const iqm_study_trace::Span trace("job_query_property", nullptr, job, -1,
                                    {
                                        {"prop", prop},
                                        {"size", size},
                                        {"sizeOnly", value == nullptr},
                                    });
  if (job == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_DEVICE_JOB_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  ADD_STRING_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_ID, job->job_id_.c_str(), prop,
                      size, value, size_ret)
  if (prop == IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE) {
    if (job->job_id_.empty()) {
      return QDMI_ERROR_BADSTATE;
    }
    // Size and value queries share one serialization of the snapshot.
    if (job->serialized_timeline_.empty()) {
      if (job->timeline_.is_null()) {
        return QDMI_ERROR_NOTSUPPORTED;
      }
      try {
        job->serialized_timeline_ = job->timeline_.dump();
        job->timeline_ = nullptr;
      } catch (...) {
        return QDMI_ERROR_FATAL;
      }
    }
    ADD_STRING_PROPERTY(IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE,
                        job->serialized_timeline_.c_str(), prop, size, value,
                        size_ret)
  }
  if (prop == IQM_QDMI_DEVICE_JOB_PROPERTY_ERROR_MESSAGES) {
    if (job->error_messages_.empty()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    ADD_STRING_PROPERTY(IQM_QDMI_DEVICE_JOB_PROPERTY_ERROR_MESSAGES,
                        job->error_messages_.c_str(), prop, size, value,
                        size_ret)
  }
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
  if (job->calibration_ && prop == QDMI_DEVICE_JOB_PROPERTY_SHOTSNUM) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (job->calibration_set_id_.empty() &&
      prop == IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID) {
    // A retrieved job may have used a different calibration than this session.
    return QDMI_ERROR_NOTSUPPORTED;
  }
  ADD_STRING_PROPERTY(IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID,
                      job->calibration_set_id_.c_str(), prop, size, value,
                      size_ret)
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_PROGRAMFORMAT,
                            QDMI_Program_Format, job->program_format_, prop,
                            size, value, size_ret)
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_JOB_PROPERTY_SHOTSNUM, size_t,
                            job->num_shots_, prop, size, value, size_ret)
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

int Submit_circuit(IQM_QDMI_Device_Job job) {
  const iqm_study_trace::Span trace{"Submit_circuit", job->session_, job};
  LOG_INFO("Submitting circuit job");
  iqm_study_trace::Span payload_trace{"serialize_request", job->session_, job};
  auto json_program = job->run_request_options_;
  json_program["circuits"] = nlohmann::json::array();
  for (size_t i = 0; i < job->programs_.size(); ++i) {
    const auto program = Program_contents(job->programs_[i]);
    if (job->program_format_ == QDMI_PROGRAM_FORMAT_IQMJSON) {
      iqm_study_trace::Span parse_trace{"parse_input_circuit", job->session_,
                                        job, static_cast<std::ptrdiff_t>(i)};
      auto circuit = nlohmann::json::parse(program.begin(), program.end());
      parse_trace.finish();
      if (!Set_output_layout(job->results_[i], circuit,
                             /*validate_feedback=*/true)) {
        return QDMI_ERROR_INVALIDARGUMENT;
      }
      json_program["circuits"].push_back(std::move(circuit));
    } else {
      json_program["circuits"].emplace_back(std::string{program});
    }
  }
  json_program["calibration_set_id"] = job->session_->calibration_set_id_;
  json_program["shots"] = job->num_shots_;

  auto job_submission_url =
      job->session_->api_config_->url(iqm::API_ENDPOINT::SUBMIT_CIRCUIT_JOB,
                                      job->session_->quantum_computer_alias_);
  if (json_program.value("use_timeslot", false)) {
    job_submission_url += "?use_timeslot=true";
  }
  json_program.erase("use_timeslot");
  const auto payload = json_program.dump();
  payload_trace.finish(static_cast<std::int64_t>(payload.size()));
  if (const auto *path = std::getenv("QDMI_STUDY_WIRE_PROGRAMS");
      path != nullptr && *path != '\0') {
    // Keep each smoke-test request on one line across concurrent sessions.
    static std::mutex wire_mutex;
    const std::scoped_lock lock(wire_mutex);
    std::ofstream output(path, std::ios::app);
    output << payload << '\n';
    output.close();
    if (!output) {
      return QDMI_ERROR_FATAL;
    }
  }
  const Request request{job->session_};
  // A failed response can still represent an accepted remote job.
  job->status_ = QDMI_JOB_STATUS_FAILED;
  const auto job_submission_response =
      request.post(job_submission_url, payload);
  const auto status = iqm::http::Handle_response(job_submission_response);
  if (status != QDMI_SUCCESS) {
    job->status_ = QDMI_JOB_STATUS_FAILED;
    return QDMI_ERROR_FATAL;
  }
  auto job_submission_json_response =
      nlohmann::json::parse(job_submission_response.text, nullptr, false);
  if (job_submission_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the job submission response");
    return QDMI_ERROR_FATAL;
  }

  job->job_id_ = job_submission_json_response.at("id").get<std::string>();
  iqm_study_trace::Accepted(job->session_, job, job->job_id_);
  job->status_ = QDMI_JOB_STATUS_SUBMITTED;

  Update_job_metadata(job, job_submission_json_response, request.token);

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

bool Supports_calibration_jobs(IQM_QDMI_Device_Session session) {
  auto &http = *session->http_;
  std::call_once(http.calibration_probe, [&] {
    const Request request{session};
    const auto response =
        request.get(session->api_config_->url(iqm::API_ENDPOINT::COCOS_HEALTH),
                    iqm::http::ERROR_LOG_POLICY::LOG_AS_DEBUG);
    http.supports_calibration_jobs =
        iqm::http::Handle_response(response) == QDMI_SUCCESS;
  });
  return http.supports_calibration_jobs;
}

} // namespace

int IQM_QDMI_device_job_submit_calibration(IQM_QDMI_Device_Job job) try {
  const iqm_study_trace::FlushScope flush_scope;
  const iqm_study_trace::Span trace{"job_submit_calibration", nullptr, job};
  if (job == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (job->status_ != QDMI_JOB_STATUS_CREATED || job->session_ == nullptr) {
    return QDMI_ERROR_BADSTATE;
  }
  if (job->programs_.size() > 1 || !Supports_calibration_jobs(job->session_)) {
    return QDMI_ERROR_NOTSUPPORTED;
  }
  if (job->programs_.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  LOG_INFO("Submitting calibration job");
  const auto program = Program_contents(job->programs_.front());
  const auto job_submission_url = job->session_->api_config_->url(
      iqm::API_ENDPOINT::SUBMIT_CALIBRATION_JOB);
  const Request request{job->session_};
  // A failed response can still represent an accepted remote job.
  job->status_ = QDMI_JOB_STATUS_FAILED;
  const auto job_submission_response =
      request.post(job_submission_url, program);
  const auto status = iqm::http::Handle_response(job_submission_response);
  if (status != QDMI_SUCCESS) {
    job->status_ = QDMI_JOB_STATUS_FAILED;
    return QDMI_ERROR_FATAL;
  }
  const auto job_submission_json_response =
      nlohmann::json::parse(job_submission_response.text, nullptr, false);
  if (job_submission_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the calibration job submission response");
    return QDMI_ERROR_FATAL;
  }

  job->job_id_ = job_submission_json_response.at("id").get<std::string>();
  iqm_study_trace::Accepted(job->session_, job, job->job_id_);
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
  const iqm_study_trace::FlushScope flush_scope;
  const iqm_study_trace::Span trace{"job_submit", nullptr, job};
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
    return QDMI_ERROR_BADSTATE;
  }
  if (job->program_format_ == QDMI_PROGRAM_FORMAT_IQMJSON ||
      job->program_format_ == QDMI_PROGRAM_FORMAT_QIRBASESTRING) {
    return Submit_circuit(job);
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
  const iqm_study_trace::Span trace{"job_cancel", nullptr, job};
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
  const Request request{job->session_};
  const auto job_abortion_response = request.post(job_abortion_url, "");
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
using Wait_clock = std::chrono::steady_clock;

int Check_job(IQM_QDMI_Device_Job job, bool &long_poll,
              const std::optional<Wait_clock::time_point> deadline) try {
  const iqm_study_trace::Span trace{"Check_job", nullptr, job};
  LOG_DEBUG("Checking status for job with ID: " + job->job_id_);
  auto job_status_url =
      job->calibration_
          ? job->session_->api_config_->url(
                iqm::API_ENDPOINT::GET_CALIBRATION_JOB_STATUS, job->job_id_)
          : job->session_->api_config_->url(iqm::API_ENDPOINT::GET_JOB_STATUS,
                                            job->job_id_);
  Request request{job->session_};
  auto &timeout = request.timeout;
  if (deadline) {
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
        *deadline - Wait_clock::now());
    if (remaining <= std::chrono::milliseconds::zero()) {
      return QDMI_ERROR_TIMEOUT;
    }
    timeout = std::min(timeout, remaining);
  }
  if (long_poll) {
    using std::chrono::seconds;
    // Reserve one second for transport. The HTTP deadline bounds short waits.
    const auto budget =
        std::chrono::floor<seconds>(job->session_->request_timeout_) -
        seconds{1};
    const auto hold =
        std::min({seconds{10}, budget, std::chrono::ceil<seconds>(timeout)});
    long_poll = hold > seconds::zero();
    if (long_poll) {
      job_status_url += "?wait_until_terminal=true&timeout_seconds=" +
                        std::to_string(hold.count());
    }
  }
  const auto job_status_response = request.get(job_status_url);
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
  auto job_status_json_response =
      nlohmann::json::parse(job_status_response.text, nullptr, false);
  if (job_status_json_response.is_discarded()) {
    LOG_ERROR("Failed to parse the status response for job " + job->job_id_);
    return QDMI_ERROR_FATAL;
  }

  const auto job_status =
      job_status_json_response.at("status").get<std::string>();
  if (const auto update_status =
          Set_job_status(job, job_status_json_response, request.token);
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
  // Older servers ignore the query parameters and return immediately.
  if (long_poll) {
    const auto &headers = job_status_response.header;
    const auto expired = headers.find("IQM-Long-Poll-Timed-Out");
    long_poll = expired != headers.end() && expired->second == "true";
  }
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
  const iqm_study_trace::FlushScope flush_scope;
  const iqm_study_trace::Span trace{"job_check", nullptr, job};
  if (job == nullptr || status == nullptr) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (!job->job_id_.empty() && !Is_job_done(job)) {
    bool long_poll = false;
    if (const auto result = Check_job(job, long_poll, std::nullopt);
        result != QDMI_SUCCESS) {
      return result;
    }
  }
  *status = job->status_;
  return QDMI_SUCCESS;
}

int IQM_QDMI_device_job_wait(IQM_QDMI_Device_Job job, const size_t timeout) {
  const iqm_study_trace::FlushScope flush_scope;
  const iqm_study_trace::Span trace("job_wait", nullptr, job, -1,
                                    {
                                        {"timeout", timeout},
                                    });
  if (job == nullptr || job->job_id_.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  std::optional<Wait_clock::time_point> deadline;
  if (timeout != 0) {
    const auto now = Wait_clock::now();
    const auto maximum = std::chrono::duration_cast<std::chrono::seconds>(
                             Wait_clock::time_point::max() - now)
                             .count();
    deadline = now + std::chrono::seconds{
                         std::min(timeout, static_cast<size_t>(maximum))};
  }
  bool long_poll = !job->calibration_;
  while (!Is_job_done(job)) {
    if (const auto result = Check_job(job, long_poll, deadline);
        result != QDMI_SUCCESS) {
      return result;
    }
    if (!long_poll && !Is_job_done(job)) {
      const auto next = Wait_clock::now() + std::chrono::seconds{1};
      const iqm_study_trace::Span sleep_trace{"std::this_thread::sleep_until",
                                              job->session_, job};
      std::this_thread::sleep_until(deadline ? std::min(next, *deadline)
                                             : next);
    }
  }
  return QDMI_SUCCESS;
}

namespace {
int Get_histogram_results(IQM_QDMI_Device_Job job, const size_t program_index,
                          const QDMI_Job_Result result, const size_t size,
                          void *data, size_t *size_ret) {
  auto &program_result = job->results_.at(program_index);
  if (!program_result.measurement_keys.has_value()) {
    const Request request{job->session_};
    const auto response = request.get(job->session_->api_config_->url(
        iqm::API_ENDPOINT::GET_JOB_ARTIFACT_MEASUREMENT_COUNTS, job->job_id_));
    if (const auto status = iqm::http::Handle_response(response);
        status != QDMI_SUCCESS) {
      return status;
    }
    const iqm_study_trace::Span decode_trace{"decode_result_artifact",
                                             job->session_, job};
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

int Get_calibration_id_result(IQM_QDMI_Device_Job job, const size_t size,
                              void *data, size_t *size_ret) {
  // Fetch the remote results, if not already fetched
  if (job->new_calibration_set_id_.empty()) {
    LOG_INFO("Fetching calibration results for job " + job->job_id_);
    const auto job_calibration_url = job->session_->api_config_->url(
        iqm::API_ENDPOINT::GET_CALIBRATION_JOB_STATUS, job->job_id_);
    const Request request{job->session_};
    const auto job_calibration_response = request.get(job_calibration_url);
    const auto status = iqm::http::Handle_response(job_calibration_response);
    if (status != QDMI_SUCCESS) {
      // Only mark the job as failed for truly fatal errors, but always
      // propagate the underlying status code to the caller.
      if (status == QDMI_ERROR_FATAL) {
        job->status_ = QDMI_JOB_STATUS_FAILED;
      }
      return status;
    }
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

int Get_shot_results(IQM_QDMI_Device_Job job, const size_t program_index,
                     const size_t size, void *data, size_t *size_ret) {
  auto &program_result = job->results_.at(program_index);
  if (!program_result.shots.has_value()) {
    if (const auto status = Get_histogram_results(
            job, program_index, QDMI_JOB_RESULT_HIST_KEYS, 0, nullptr, nullptr);
        status != QDMI_SUCCESS) {
      return status;
    }
    const Request request{job->session_};
    const auto response = request.get(job->session_->api_config_->url(
        iqm::API_ENDPOINT::GET_JOB_ARTIFACT_MEASUREMENTS, job->job_id_));
    if (const auto status = iqm::http::Handle_response(response);
        status != QDMI_SUCCESS) {
      return status;
    }
    const iqm_study_trace::Span decode_trace{"decode_result_artifact",
                                             job->session_, job};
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
                                   : job->num_shots_);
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
  const iqm_study_trace::Span trace("job_get_results", nullptr, job, -1,
                                    {
                                        {"result", result},
                                        {"programIndex", program_index},
                                        {"size", size},
                                        {"sizeOnly", data == nullptr},
                                    });
  if (job == nullptr || (data != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(result, QDMI_JOB_RESULT)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }

  if (program_index >= job->results_.size()) {
    return QDMI_ERROR_OUTOFRANGE;
  }

  switch (result) {
  case QDMI_JOB_RESULT_SHOTS:
    if (job->status_ != QDMI_JOB_STATUS_DONE) {
      return QDMI_ERROR_BADSTATE;
    }
    return Get_shot_results(job, program_index, size, data, size_ret);
  case QDMI_JOB_RESULT_HIST_KEYS:
  case QDMI_JOB_RESULT_HIST_VALUES:
    if (job->status_ != QDMI_JOB_STATUS_DONE) {
      return QDMI_ERROR_BADSTATE;
    }
    return Get_histogram_results(job, program_index, result, size, data,
                                 size_ret);
  case IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID:
    if (job->status_ != QDMI_JOB_STATUS_DONE) {
      return QDMI_ERROR_BADSTATE;
    }
    return Get_calibration_id_result(job, size, data, size_ret);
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
Probe_quantum_computer(IQM_QDMI_Device_Session session,
                       const iqm::API_ENDPOINT endpoint) {
  const Request request{session};
  const auto probe = [&](const std::string &selector) {
    return request.get(session->api_config_->url(endpoint, selector),
                       iqm::http::ERROR_LOG_POLICY::LOG_AS_DEBUG);
  };
  // A resolved UUID never changes. Keep both probes outside the lock.
  std::unique_lock lock(session->http_->availability);
  const auto &id = session->quantum_computer_id_;
  const bool use_alias = id.empty();
  lock.unlock();
  auto http_response = probe(use_alias ? session->quantum_computer_alias_ : id);
  // Older availability endpoints can require the UUID.
  if (use_alias &&
      (http_response.status_code == 404 || http_response.status_code == 400 ||
       http_response.status_code == 422)) {
    lock.lock();
    if (id.empty() && Resolve_quantum_computer(session) != QDMI_SUCCESS) {
      return {PROBE_OUTCOME::UNAVAILABLE, {}};
    }
    lock.unlock();
    http_response = probe(id);
  }
  switch (iqm::http::Handle_response(http_response)) {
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
 * @brief Ask the IQM Server about the queue of the quantum computer.
 * @param session Initialized device session
 * @return The queue availability, paired with the outcome of the probe.
 */
std::pair<PROBE_OUTCOME, Queue_availability>
Get_queue_availability(IQM_QDMI_Device_Session session) {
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

std::optional<size_t> Get_queue_length(IQM_QDMI_Device_Session session) {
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
QDMI_Device_Status Get_device_status(IQM_QDMI_Device_Session session) {
  const auto [health_outcome, response] = Probe_quantum_computer(
      session, iqm::API_ENDPOINT::GET_QUANTUM_COMPUTER_HEALTH);
  if (health_outcome == PROBE_OUTCOME::UNAVAILABLE) {
    return QDMI_DEVICE_STATUS_BUSY;
  }
  const auto status = response.find("operational_status");
  const bool legacy = status == response.end();
  if (health_outcome == PROBE_OUTCOME::ANSWERED) {
    // Older servers return the health reading directly.
    const auto *reading = &response;
    if (!legacy) {
      if (*status == "maintenance") {
        return QDMI_DEVICE_STATUS_MAINTENANCE;
      }
      const auto health = response.find("health");
      if (*status != "online" || health == response.end()) {
        return QDMI_DEVICE_STATUS_BUSY;
      }
      reading = &*health;
    }
    const auto healthy = reading->find("healthy");
    if (healthy == reading->end() || !healthy->is_boolean()) {
      return QDMI_DEVICE_STATUS_BUSY;
    }
    if (!healthy->get<bool>()) {
      return QDMI_DEVICE_STATUS_MAINTENANCE;
    }
  }

  const auto [queue_outcome, availability] = Get_queue_availability(session);
  if (queue_outcome == PROBE_OUTCOME::UNAVAILABLE) {
    return QDMI_DEVICE_STATUS_BUSY;
  }
  if (queue_outcome == PROBE_OUTCOME::UNSUPPORTED) {
    // A healthy quantum computer that does not expose a queue.
    return QDMI_DEVICE_STATUS_IDLE;
  }
  // Resonance lists pay-as-you-go windows. Online mocks can have none.
  if (legacy && availability.is_available == false) {
    return QDMI_DEVICE_STATUS_MAINTENANCE;
  }
  if (availability.queue_length.value_or(QUEUE_BUSY_THRESHOLD) >=
      QUEUE_BUSY_THRESHOLD) {
    return QDMI_DEVICE_STATUS_BUSY;
  }
  return QDMI_DEVICE_STATUS_IDLE;
}

/// Translate the active exception from a property query into a QDMI status.
int Current_query_error() noexcept {
  try {
    throw;
  } catch (const iqm::ClientAuthenticationError &) {
    return QDMI_ERROR_PERMISSIONDENIED;
  } catch (const std::bad_alloc &) {
    return QDMI_ERROR_OUTOFMEM;
  } catch (...) {
    return QDMI_ERROR_FATAL;
  }
}
} // namespace

int IQM_QDMI_device_session_query_device_property(
    IQM_QDMI_Device_Session session, const QDMI_Device_Property prop,
    const size_t size, void *value, size_t *size_ret) try {
  const iqm_study_trace::Span trace("session_query_device_property", session,
                                    nullptr, -1,
                                    {
                                        {"prop", prop},
                                        {"size", size},
                                        {"sizeOnly", value == nullptr},
                                    });
  if (session == nullptr || (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_DEVICE_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    return QDMI_ERROR_BADSTATE;
  }
  ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_NAME,
                      session->quantum_computer_alias_.c_str(), prop, size,
                      value, size_ret)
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
  if (prop == QDMI_DEVICE_PROPERTY_ISFULLYCONNECTED &&
      Has_fewer_than_all_pairs(session->sites_ptr_.size(),
                               session->connectivity_.size())) {
    ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_PROPERTY_ISFULLYCONNECTED, bool,
                              false, prop, size, value, size_ret)
  }
  ADD_LIST_PROPERTY(QDMI_DEVICE_PROPERTY_COUPLINGMAP,
                    (std::array<IQM_QDMI_Site, 2>{}), session->connectivity_,
                    prop, size, value, size_ret)
  ADD_STRING_PROPERTY(QDMI_DEVICE_PROPERTY_DURATIONUNIT, "us", prop, size,
                      value, size_ret)
  ADD_SINGLE_VALUE_PROPERTY(QDMI_DEVICE_PROPERTY_DURATIONSCALEFACTOR, double,
                            1.0, prop, size, value, size_ret)
  ADD_LIST_PROPERTY(QDMI_DEVICE_PROPERTY_SUPPORTEDPROGRAMFORMATS,
                    QDMI_Program_Format, SUPPORTED_PROGRAM_FORMATS, prop, size,
                    value, size_ret)
  if (prop == IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES) {
    auto &feedback = *session->feedback_;
    std::call_once(feedback.discovery, [&] {
      feedback.capabilities = Payload_capabilities(session);
    });
    if (feedback.capabilities.empty()) {
      return QDMI_ERROR_NOTSUPPORTED;
    }
    ADD_STRING_PROPERTY(IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES,
                        feedback.capabilities.c_str(), prop, size, value,
                        size_ret)
  }
  ADD_STRING_PROPERTY(IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID,
                      session->calibration_set_id_.c_str(), prop, size, value,
                      size_ret)
  return QDMI_ERROR_NOTSUPPORTED;
} catch (...) {
  return Current_query_error();
}

int IQM_QDMI_device_session_query_site_property(IQM_QDMI_Device_Session session,
                                                IQM_QDMI_Site site,
                                                const QDMI_Site_Property prop,
                                                const size_t size, void *value,
                                                size_t *size_ret) {
  const iqm_study_trace::Span trace("session_query_site_property", session,
                                    nullptr, -1,
                                    {
                                        {"prop", prop},
                                        {"size", size},
                                        {"sizeOnly", value == nullptr},
                                    });
  if (session == nullptr || site == nullptr ||
      (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_SITE_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    return QDMI_ERROR_BADSTATE;
  }
  if (!session->sites_.contains(site)) {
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
    IQM_QDMI_Device_Session session, IQM_QDMI_Operation operation,
    const size_t num_sites, const IQM_QDMI_Site *sites, const size_t num_params,
    const double *params, const QDMI_Operation_Property prop, const size_t size,
    void *value, size_t *size_ret) try {
  const iqm_study_trace::Span trace("session_query_operation_property", session,
                                    nullptr, -1,
                                    {
                                        {"prop", prop},
                                        {"size", size},
                                        {"sizeOnly", value == nullptr},
                                        {"numSites", num_sites},
                                        {"numParams", num_params},
                                    });
  if (session == nullptr || operation == nullptr ||
      (sites != nullptr && num_sites == 0) ||
      (params != nullptr && num_params == 0) ||
      (value != nullptr && size == 0) ||
      QDMI_IS_INVALID_ENUM_VALUE(prop, QDMI_OPERATION_PROPERTY)) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  if (session->session_status_ != IQM_QDMI_DEVICE_SESSION_STATUS::INITIALIZED) {
    return QDMI_ERROR_BADSTATE;
  }
  const auto operation_it = session->operations_sites_map_.find(operation);
  if (operation_it == session->operations_sites_map_.end() ||
      operation_it->second.empty()) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  const auto &available_sites_for_op = operation_it->second;
  const auto num_op_sites = available_sites_for_op.front().size();
  if (sites != nullptr &&
      !std::all_of(sites, sites + num_sites, [session](const auto site) {
        return session->sites_.contains(site);
      })) {
    return QDMI_ERROR_INVALIDARGUMENT;
  }
  ADD_STRING_PROPERTY(QDMI_OPERATION_PROPERTY_NAME, operation->name_.c_str(),
                      prop, size, value, size_ret)

  if (operation->is_applicable_everywhere_) {
    ADD_SINGLE_VALUE_PROPERTY(QDMI_OPERATION_PROPERTY_ISAPPLICABLEEVERYWHERE,
                              bool, *operation->is_applicable_everywhere_, prop,
                              size, value, size_ret)
  }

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
  } else if (operation->name_ == "prx_12" || operation->name_ == "delay") {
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
} catch (...) {
  return Current_query_error();
}
