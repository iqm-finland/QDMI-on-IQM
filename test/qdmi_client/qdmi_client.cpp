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

/// @file
/// Test helper for the IQM QDMI Device interface.

#include "qdmi_client.hpp"

#include "iqm-qdmi-device/constants.h"
#include "iqm_qdmi/device.h"

#include <array>
#include <cstddef>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
/// @brief Frees a device session, for use as a `std::unique_ptr` deleter.
struct Session_deleter {
  void operator()(IQM_QDMI_Device_Session session) const noexcept {
    IQM_QDMI_device_session_free(session);
  }
};

/// A device session that frees itself when it goes out of scope.
using Owned_session =
    std::unique_ptr<std::remove_pointer_t<IQM_QDMI_Device_Session>,
                    Session_deleter>;
} // namespace

auto QDMIClient::throw_if_error(const int status, const std::string &message)
    -> void {
  if (status == QDMI_SUCCESS) {
    return;
  }

  if (status == QDMI_WARN_GENERAL) {
    std::cerr << message << '\n';
    return;
  }

  if (status == QDMI_ERROR_INVALIDARGUMENT) {
    throw std::invalid_argument(message);
  }
  throw std::runtime_error(message);
}

auto QDMIClient::get_iqm_session(const std::string &base_url,
                                 const std::optional<std::string> &token,
                                 const std::optional<std::string> &tokens_file,
                                 const std::optional<std::string> &qc_id,
                                 const std::optional<std::string> &qc_alias)
    -> IQM_QDMI_Device_Session {
  IQM_QDMI_Device_Session raw_session = nullptr;
  auto ret = IQM_QDMI_device_session_alloc(&raw_session);
  throw_if_error(ret, "Failed to allocate IQM QDMI device session.");
  // Every step below reports failure by throwing, and the caller has no handle
  // to free until this function returns one.
  Owned_session session{raw_session};

  // Set the session parameters
  ret = IQM_QDMI_device_session_set_parameter(
      session.get(), QDMI_DEVICE_SESSION_PARAMETER_BASEURL, base_url.size() + 1,
      base_url.c_str());
  throw_if_error(ret, "Failed to set the base URL for the device session.");

  if (token.has_value()) {
    ret = IQM_QDMI_device_session_set_parameter(
        session.get(), QDMI_DEVICE_SESSION_PARAMETER_TOKEN, token->size() + 1,
        token->c_str());
    throw_if_error(ret, "Failed to set the token for the device session.");
  }

  if (tokens_file.has_value()) {
    ret = IQM_QDMI_device_session_set_parameter(
        session.get(), QDMI_DEVICE_SESSION_PARAMETER_AUTHFILE,
        tokens_file->size() + 1, tokens_file->c_str());
    throw_if_error(ret,
                   "Failed to set the tokens file for the device session.");
  }

  if (qc_id.has_value()) {
    ret = IQM_QDMI_device_session_set_parameter(
        session.get(), IQM_QDMI_DEVICE_SESSION_PARAMETER_QUANTUM_COMPUTER_ID,
        qc_id->size() + 1, qc_id->c_str());
    throw_if_error(
        ret, "Failed to set the quantum computer ID for the device session.");
  }

  if (qc_alias.has_value()) {
    ret = IQM_QDMI_device_session_set_parameter(
        session.get(), IQM_QDMI_DEVICE_SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS,
        qc_alias->size() + 1, qc_alias->c_str());
    throw_if_error(
        ret,
        "Failed to set the quantum computer alias for the device session.");
  }

  ret = IQM_QDMI_device_session_init(session.get());
  throw_if_error(ret, "Failed to initialize the device session.");

  return session.release();
}

auto QDMIClient::get_name() const -> std::string {
  size_t size = 0;
  const int ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_NAME, 0, nullptr, &size);
  throw_if_error(ret, "Failed to query the device name size");
  std::string name(size - 1, '\0');
  const int ret2 = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_NAME, size, name.data(), nullptr);
  throw_if_error(ret2, "Failed to query the device name");
  return name;
}

auto QDMIClient::get_operation_map() const
    -> std::map<std::string, IQM_QDMI_Operation> {
  size_t ops_size = 0;
  int ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_OPERATIONS, 0, nullptr, &ops_size);
  throw_if_error(ret, "Failed to get the operations list size.");
  std::vector<IQM_QDMI_Operation> ops(ops_size / sizeof(IQM_QDMI_Operation));
  ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_OPERATIONS, ops_size,
      static_cast<void *>(ops.data()), nullptr);
  throw_if_error(ret, "Failed to retrieve operations.");
  std::map<std::string, IQM_QDMI_Operation> ops_map;
  for (const auto &op : ops) {
    ops_map.emplace(get_operation_name(op), op);
  }
  return ops_map;
}

auto QDMIClient::get_coupling_map() const
    -> std::vector<std::pair<IQM_QDMI_Site, IQM_QDMI_Site>> {
  size_t size = 0;
  int ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_COUPLINGMAP, 0, nullptr, &size);
  throw_if_error(ret, "Failed to query the coupling map size.");

  const auto coupling_map_size = size / sizeof(IQM_QDMI_Site);
  if (coupling_map_size % 2 != 0) {
    throw std::runtime_error("The coupling map needs to have an even number of "
                             "elements.");
  }

  // `std::vector` guarantees that the elements are contiguous in memory.
  std::vector<std::pair<IQM_QDMI_Site, IQM_QDMI_Site>> coupling_pairs(
      coupling_map_size / 2);
  ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_COUPLINGMAP, size,
      static_cast<void *>(coupling_pairs.data()), nullptr);
  throw_if_error(ret, "Failed to query the coupling map.");
  return coupling_pairs;
}

auto QDMIClient::get_sites() const -> std::vector<IQM_QDMI_Site> {
  size_t sites_size = 0;
  int ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_SITES, 0, nullptr, &sites_size);
  throw_if_error(ret, "Failed to get the sites list size.");
  std::vector<IQM_QDMI_Site> sites(sites_size / sizeof(IQM_QDMI_Site));
  ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_SITES, sites_size,
      static_cast<void *>(sites.data()), nullptr);
  throw_if_error(ret, "Failed to get the sites.");
  return sites;
}

auto QDMIClient::get_calibration_set_id() const -> std::string {
  size_t size = 0;
  const int ret = IQM_QDMI_device_session_query_device_property(
      session_, IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID, 0, nullptr, &size);
  throw_if_error(ret, "Failed to query the calibration set ID size");
  std::string calibration_set_id(size - 1, '\0');
  const int ret2 = IQM_QDMI_device_session_query_device_property(
      session_, IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID, size,
      calibration_set_id.data(), nullptr);
  throw_if_error(ret2, "Failed to query the calibration set ID");
  return calibration_set_id;
}

auto QDMIClient::get_site_name(IQM_QDMI_Site site) const -> std::string {
  size_t size = 0;
  const int ret = IQM_QDMI_device_session_query_site_property(
      session_, site, QDMI_SITE_PROPERTY_NAME, 0, nullptr, &size);
  throw_if_error(ret, "Failed to query the site name length");
  std::string custom(size - 1, '\0');
  const int ret2 = IQM_QDMI_device_session_query_site_property(
      session_, site, QDMI_SITE_PROPERTY_NAME, size, custom.data(), nullptr);
  throw_if_error(ret2, "Failed to query the site name");
  return custom;
}

auto QDMIClient::get_operation_name(const IQM_QDMI_Operation &op) const
    -> std::string {
  size_t name_length = 0;
  const int ret = IQM_QDMI_device_session_query_operation_property(
      session_, op, 0, nullptr, 0, nullptr, QDMI_OPERATION_PROPERTY_NAME, 0,
      nullptr, &name_length);
  throw_if_error(ret, "Failed to query the operation name length");
  std::string name(name_length - 1, '\0');
  const int ret2 = IQM_QDMI_device_session_query_operation_property(
      session_, op, 0, nullptr, 0, nullptr, QDMI_OPERATION_PROPERTY_NAME,
      name_length, name.data(), nullptr);
  throw_if_error(ret2, "Failed to query the operation name");
  return name;
}

auto QDMIClient::get_operation_operands_num(const IQM_QDMI_Operation &op) const
    -> size_t {
  size_t operands_num = 0;
  const int ret = IQM_QDMI_device_session_query_operation_property(
      session_, op, 0, nullptr, 0, nullptr, QDMI_OPERATION_PROPERTY_QUBITSNUM,
      sizeof(size_t), &operands_num, nullptr);
  throw_if_error(ret, "Failed to query the operand number for " +
                          get_operation_name(op));
  return operands_num;
}

auto QDMIClient::get_operation_sites(const IQM_QDMI_Operation &op) const
    -> std::vector<IQM_QDMI_Site> {
  size_t size = 0;
  int ret = IQM_QDMI_device_session_query_operation_property(
      session_, op, 0, nullptr, 0, nullptr, QDMI_OPERATION_PROPERTY_SITES, 0,
      nullptr, &size);
  throw_if_error(ret, "Failed to query the operation sites size for " +
                          get_operation_name(op));
  std::vector<IQM_QDMI_Site> sites(size / sizeof(IQM_QDMI_Site));
  ret = IQM_QDMI_device_session_query_operation_property(
      session_, op, 0, nullptr, 0, nullptr, QDMI_OPERATION_PROPERTY_SITES, size,
      static_cast<void *>(sites.data()), nullptr);
  throw_if_error(ret, "Failed to query the operation sites for " +
                          get_operation_name(op));
  return sites;
}

auto QDMIClient::get_supported_program_formats() const
    -> std::vector<QDMI_Program_Format> {
  size_t size = 0;
  int ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_SUPPORTEDPROGRAMFORMATS, 0, nullptr,
      &size);
  throw_if_error(ret, "Failed to query the supported program formats size.");
  std::vector<QDMI_Program_Format> formats(size / sizeof(QDMI_Program_Format));
  ret = IQM_QDMI_device_session_query_device_property(
      session_, QDMI_DEVICE_PROPERTY_SUPPORTEDPROGRAMFORMATS, size,
      static_cast<void *>(formats.data()), nullptr);
  throw_if_error(ret, "Failed to query the supported program formats.");
  return formats;
}

auto QDMIClient::create_job() const -> Job {
  IQM_QDMI_Device_Job job = nullptr;
  const auto ret = IQM_QDMI_device_session_create_device_job(session_, &job);
  throw_if_error(ret, "Failed to create a job");
  return Job{job, IQM_QDMI_device_job_free};
}

auto QDMIClient::prepare_job(const std::string &program,
                             const QDMI_Program_Format format,
                             const std::optional<size_t> num_shots) const
    -> Job {
  auto job = create_job();
  const size_t program_size = program.size() + 1;
  const void *program_data = program.c_str();
  auto ret = IQM_QDMI_device_job_set_programs(job.get(), format, 1,
                                              &program_size, &program_data);
  throw_if_error(ret, "Failed to set the program");
  if (num_shots.has_value()) {
    ret = IQM_QDMI_device_job_set_parameter(job.get(),
                                            QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM,
                                            sizeof(size_t), &*num_shots);
    throw_if_error(ret, "Failed to set the number of shots");
  }
  return job;
}

auto QDMIClient::submit_job(
    const std::string &program, const QDMI_Program_Format format,
    const size_t num_shots,
    const std::optional<std::string> &run_request_options) const
    -> IQM_QDMI_Device_Job {
  auto job = prepare_job(program, format, num_shots);
  if (run_request_options.has_value()) {
    const auto ret = IQM_QDMI_device_job_set_parameter(
        job.get(), IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS,
        run_request_options->size() + 1, run_request_options->c_str());
    throw_if_error(ret, "Failed to set the run-request options");
  }
  const auto ret = IQM_QDMI_device_job_submit(job.get());
  throw_if_error(ret, "Failed to submit the job");
  return job.release();
}

auto QDMIClient::get_job_id(IQM_QDMI_Device_Job job) -> std::string {
  size_t job_id_size = 0;
  const int ret = IQM_QDMI_device_job_query_property(
      job, QDMI_DEVICE_JOB_PROPERTY_ID, 0, nullptr, &job_id_size);
  throw_if_error(ret, "Failed to query the job ID size");
  std::string job_id(job_id_size - 1, '\0');
  const int ret2 = IQM_QDMI_device_job_query_property(
      job, QDMI_DEVICE_JOB_PROPERTY_ID, job_id_size, job_id.data(), nullptr);
  throw_if_error(ret2, "Failed to query the job ID");
  return job_id;
}

auto QDMIClient::get_reservation_id(IQM_QDMI_Device_Job job) -> std::string {
  std::array<char, 37> id{};
  throw_if_error(IQM_QDMI_device_job_query_property(
                     job, QDMI_DEVICE_JOB_PROPERTY_RESERVATIONID, id.size(),
                     id.data(), nullptr),
                 "Failed to query the reservation ID");
  return {id.data(), id.size() - 1};
}

auto QDMIClient::get_histogram(IQM_QDMI_Device_Job job)
    -> std::map<std::string, size_t> {
  size_t size = 0;
  const int ret = IQM_QDMI_device_job_get_results(
      job, 0, QDMI_JOB_RESULT_HIST_KEYS, 0, nullptr, &size);
  throw_if_error(ret, "Failed to query the histogram keys size");
  std::vector<char> key_buffer(size);
  const int ret2 = IQM_QDMI_device_job_get_results(
      job, 0, QDMI_JOB_RESULT_HIST_KEYS, size, key_buffer.data(), nullptr);
  throw_if_error(ret2, "Failed to query the histogram keys");
  const std::string key_list(key_buffer.data());
  std::vector<std::string> key_vec;
  std::string token;
  std::stringstream ss(key_list);
  while (std::getline(ss, token, ',')) {
    key_vec.emplace_back(token);
  }

  size_t val_size = 0;
  const int ret3 = IQM_QDMI_device_job_get_results(
      job, 0, QDMI_JOB_RESULT_HIST_VALUES, 0, nullptr, &val_size);
  throw_if_error(ret3, "Failed to query the histogram values size");
  std::vector<size_t> val_vec(key_vec.size());
  const int ret4 = IQM_QDMI_device_job_get_results(
      job, 0, QDMI_JOB_RESULT_HIST_VALUES, val_size, val_vec.data(), nullptr);
  throw_if_error(ret4, "Failed to query the histogram values");
  std::map<std::string, size_t> results;
  for (size_t i = 0; i < key_vec.size(); ++i) {
    results[key_vec[i]] = val_vec[i];
  }
  return results;
}
auto QDMIClient::get_calibration_set_id(IQM_QDMI_Device_Job job)
    -> std::string {
  size_t size = 0;
  const int ret = IQM_QDMI_device_job_get_results(
      job, 0, IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID, 0, nullptr, &size);
  throw_if_error(ret, "Failed to query the calibration set ID size");
  std::string calibration_set_id(size - 1, '\0');
  const int ret2 = IQM_QDMI_device_job_get_results(
      job, 0, IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID, size,
      calibration_set_id.data(), nullptr);
  throw_if_error(ret2, "Failed to query the calibration set ID");
  return calibration_set_id;
}
