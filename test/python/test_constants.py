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

"""Check the published aliases against the MQT Core values they name."""

from mqt.core.qdmi import CustomProperty

from iqm.qdmi import constants


def test_custom_aliases() -> None:
    """Keep the original keyword keys and enum members behind the names."""
    assert constants.SESSION_PARAMETER_QUANTUM_COMPUTER_ID == "custom1"
    assert constants.SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS == "custom2"
    assert constants.SESSION_PARAMETER_REQUEST_TIMEOUT == "custom3"
    assert constants.SESSION_PARAMETER_CALIBRATION_SET_ID == "custom4"
    assert constants.JOB_PARAMETER_RUN_REQUEST_OPTIONS == "custom1"
    assert constants.DEVICE_PROPERTY_CALIBRATION_SET_ID is CustomProperty.CUSTOM1
    assert constants.JOB_PROPERTY_CALIBRATION_SET_ID is CustomProperty.CUSTOM1
    assert constants.JOB_RESULT_CALIBRATION_SET_ID is CustomProperty.CUSTOM1
