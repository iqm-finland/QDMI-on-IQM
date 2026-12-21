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

"""Names for IQM-specific slots that can be passed directly to MQT Core."""

from typing import Final

from mqt.core.qdmi import CustomJobParameter, CustomProperty, CustomSessionParameter

__all__ = ["DeviceProperty", "JobParameter", "JobProperty", "JobResult", "SessionParameter"]


class SessionParameter:
    """IQM-specific QDMI session parameters."""

    #: Calibration set UUID for the session.
    CALIBRATION_SET_ID: Final = CustomSessionParameter.CUSTOM4


class JobParameter:
    """IQM-specific QDMI job parameters."""

    #: JSON-encoded circuit run options.
    RUN_REQUEST_OPTIONS: Final = CustomJobParameter.CUSTOM1


class DeviceProperty:
    """IQM-specific QDMI device properties."""

    #: Calibration set UUID used by the session.
    CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1


class JobProperty:
    """IQM-specific QDMI job properties."""

    #: Calibration set UUID of the session that created the job.
    CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1

    #: Latest IQM server timeline as a JSON array, without a network request.
    TIMELINE: Final = CustomProperty.CUSTOM2

    #: Calibration set UUID reported by the server's compilation metadata.
    COMPILATION_CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM3

    #: Latest server error messages as a JSON array, with request credentials redacted.
    ERROR_MESSAGES: Final = CustomProperty.CUSTOM4


class JobResult:
    """IQM-specific QDMI job results."""

    #: New calibration set UUID returned by a calibration job.
    CALIBRATION_SET_ID: Final = CustomProperty.CUSTOM1
