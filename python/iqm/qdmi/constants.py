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

Parameter aliases name keyword arguments for MQT Core. Property and result
aliases are MQT Core enum members.
"""

from typing import Final

from mqt.core.qdmi import CustomProperty

from .parameters import JobParameter, SessionParameter

__all__ = ["DeviceProperty", "JobParameter", "JobProperty", "JobResult", "SessionParameter"]


class DeviceProperty:
    """IQM-specific QDMI device properties."""

    #: Calibration set UUID used by the session.
    CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1


class JobProperty:
    """IQM-specific QDMI job properties."""

    #: Calibration set UUID used by the job.
    CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1


class JobResult:
    """IQM-specific QDMI job results."""

    #: New calibration set UUID returned by a calibration job.
    CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1
