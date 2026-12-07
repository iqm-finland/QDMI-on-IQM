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

"""Named keyword arguments for this QDMI device."""

from typing import Final

__all__ = [
    "JOB_PARAMETER_RUN_REQUEST_OPTIONS",
    "SESSION_PARAMETER_CALIBRATION_SET_ID",
    "SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS",
    "SESSION_PARAMETER_QUANTUM_COMPUTER_ID",
    "SESSION_PARAMETER_REQUEST_TIMEOUT",
]

#: Quantum computer ID for the session.
SESSION_PARAMETER_QUANTUM_COMPUTER_ID: Final = "custom1"

#: Quantum computer alias for the session.
SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS: Final = "custom2"

#: Native ``uint64_t`` HTTP request timeout in milliseconds.
SESSION_PARAMETER_REQUEST_TIMEOUT: Final = "custom3"

#: Calibration set UUID for the session.
SESSION_PARAMETER_CALIBRATION_SET_ID: Final = "custom4"

#: JSON-encoded circuit run options.
JOB_PARAMETER_RUN_REQUEST_OPTIONS: Final = "custom1"
