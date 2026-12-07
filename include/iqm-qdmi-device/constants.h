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
 * @brief IQM-specific names for custom QDMI parameters, properties, formats,
 * and results.
 */

#pragma once

#include "iqm_qdmi/constants.h" // IWYU pragma: export

/** @defgroup iqm_constants IQM-specific constants
 * @{
 */

/// NUL-terminated IQM quantum computer ID used to select the session target.
#define IQM_QDMI_DEVICE_SESSION_PARAMETER_QUANTUM_COMPUTER_ID                  \
  QDMI_DEVICE_SESSION_PARAMETER_CUSTOM1

/// NUL-terminated IQM quantum computer alias used to select the session target.
#define IQM_QDMI_DEVICE_SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS               \
  QDMI_DEVICE_SESSION_PARAMETER_CUSTOM2

/// Positive uint64_t HTTP request timeout in milliseconds.
#define IQM_QDMI_DEVICE_SESSION_PARAMETER_REQUEST_TIMEOUT                      \
  QDMI_DEVICE_SESSION_PARAMETER_CUSTOM3

/// NUL-terminated calibration set UUID to select during session initialization.
#define IQM_QDMI_DEVICE_SESSION_PARAMETER_CALIBRATION_SET_ID                   \
  QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4

/// NUL-terminated JSON request to create an IQM iteration-mode reservation.
#define IQM_QDMI_PROGRAM_FORMAT_RESERVATION QDMI_PROGRAM_FORMAT_CUSTOM1

/// NUL-terminated JSON object containing optional IQM circuit run-request
/// fields.
#define IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS                      \
  QDMI_DEVICE_JOB_PARAMETER_CUSTOM1

/// NUL-terminated reservation UUID to attach to a circuit job.
#define IQM_QDMI_DEVICE_JOB_PARAMETER_RESERVATION_ID                           \
  QDMI_DEVICE_JOB_PARAMETER_CUSTOM2

/// NUL-terminated UUID of the calibration set used by the session.
#define IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID QDMI_DEVICE_PROPERTY_CUSTOM1

/// NUL-terminated calibration set UUID of the session that created the job.
#define IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID                        \
  QDMI_DEVICE_JOB_PROPERTY_CUSTOM1

/// NUL-terminated UUID of the new calibration set produced by a calibration
/// job.
#define IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID QDMI_JOB_RESULT_CUSTOM1

/** @} */
