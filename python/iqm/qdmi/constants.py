# Copyright (c) 2025 - 2026 IQM Finland Oy
# All rights reserved.
#
# Licensed under the Apache License v2.0 with LLVM Exceptions (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations under
# the License.
#
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Aliases for IQM-specific QDMI values.

Parameter aliases name keyword arguments for MQT Core. Format, property, and
result aliases are MQT Core enum members.
"""

from typing import Final

from mqt.core.qdmi import CustomProperty

__all__ = [
    "DEVICE_PROPERTY_CALIBRATION_SET_ID",
    "JOB_PARAMETER_RUN_REQUEST_OPTIONS",
    "JOB_PROPERTY_CALIBRATION_SET_ID",
    "JOB_RESULT_CALIBRATION_SET_ID",
    "SESSION_PARAMETER_CALIBRATION_SET_ID",
    "SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS",
    "SESSION_PARAMETER_QUANTUM_COMPUTER_ID",
    "SESSION_PARAMETER_REQUEST_TIMEOUT",
]

#: Quantum computer ID for the session.
SESSION_PARAMETER_QUANTUM_COMPUTER_ID: Final = "custom1"

#: Quantum computer alias for the session.
SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS: Final = "custom2"

#: HTTP request timeout in milliseconds.
SESSION_PARAMETER_REQUEST_TIMEOUT: Final = "custom3"

#: Calibration set UUID for the session.
SESSION_PARAMETER_CALIBRATION_SET_ID: Final = "custom4"

#: JSON-encoded circuit run options.
JOB_PARAMETER_RUN_REQUEST_OPTIONS: Final = "custom1"

#: Calibration set UUID used by the session.
DEVICE_PROPERTY_CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1

#: Calibration set UUID used by the job.
JOB_PROPERTY_CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1

#: New calibration set UUID returned by a calibration job.
JOB_RESULT_CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1
