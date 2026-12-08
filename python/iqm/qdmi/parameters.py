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

"""IQM-specific parameters whose values are MQT Core slot enums."""

from enum import Enum

from mqt.core.qdmi import CustomJobParameter, CustomSessionParameter

__all__ = ["JobParameter", "SessionParameter"]


class SessionParameter(Enum):
    """IQM-specific QDMI session parameters."""

    #: Quantum computer ID for the session.
    QUANTUM_COMPUTER_ID = CustomSessionParameter.CUSTOM1

    #: Quantum computer alias for the session.
    QUANTUM_COMPUTER_ALIAS = CustomSessionParameter.CUSTOM2

    #: Calibration set UUID for the session.
    CALIBRATION_SET_ID = CustomSessionParameter.CUSTOM4


class JobParameter(Enum):
    """IQM-specific QDMI job parameters."""

    #: JSON-encoded circuit run options.
    RUN_REQUEST_OPTIONS = CustomJobParameter.CUSTOM1
