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
 * @brief IQM-specific names for custom QDMI parameters, properties, and
 * results.
 */

#pragma once

#include "iqm_qdmi/constants.h" // IWYU pragma: export

/** @defgroup iqm_constants IQM-specific constants
 * @{
 */

/// NUL-terminated calibration set UUID to select during session initialization.
#define IQM_QDMI_DEVICE_SESSION_PARAMETER_CALIBRATION_SET_ID                   \
  QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4

/// NUL-terminated JSON object containing optional IQM circuit run-request
/// fields.
#define IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS                      \
  QDMI_DEVICE_JOB_PARAMETER_CUSTOM1

/// NUL-terminated UUID of the calibration set used by the session.
#define IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID QDMI_DEVICE_PROPERTY_CUSTOM1

/// NUL-terminated mqt.payload-capabilities.v1 JSON with directed feedback
/// routes as pairs of measurement and drive site indices.
#define IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES                          \
  QDMI_DEVICE_PROPERTY_CUSTOM3

/// NUL-terminated calibration set UUID reported for compilation. Until IQM
/// reports it, local jobs return the session pin and retrieved jobs return
/// QDMI_ERROR_NOTSUPPORTED.
#define IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID                        \
  QDMI_DEVICE_JOB_PROPERTY_CUSTOM1

/// NUL-terminated JSON array of the latest IQM server timeline events.
/// Reading the property does not refresh the job. Returns QDMI_ERROR_BADSTATE
/// before submission and QDMI_ERROR_NOTSUPPORTED for a missing snapshot after
/// submission or retrieval.
#define IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE QDMI_DEVICE_JOB_PROPERTY_CUSTOM2

/// NUL-terminated JSON array of server error messages, with request
/// credentials redacted. Returns QDMI_ERROR_NOTSUPPORTED when absent.
/// Available for submitted and retrieved circuit jobs without polling.
#define IQM_QDMI_DEVICE_JOB_PROPERTY_ERROR_MESSAGES                            \
  QDMI_DEVICE_JOB_PROPERTY_CUSTOM3

/// NUL-terminated UUID of the new calibration set produced by a calibration
/// job.
#define IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID QDMI_JOB_RESULT_CUSTOM1

/** @} */
