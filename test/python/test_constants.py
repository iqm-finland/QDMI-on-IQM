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

"""Test IQM's named parameters and values against MQT Core."""

from __future__ import annotations

import subprocess
import sys
from enum import Enum
from typing import TYPE_CHECKING
from unittest.mock import Mock
from uuid import UUID

from mqt.core.qdmi import CustomJobParameter, CustomProperty, CustomSessionParameter, builtin_driver

from iqm.qdmi import IQM_QDMI_DEVICE_ID, constants, open_device
from iqm.qdmi.parameters import JobParameter, SessionParameter

if TYPE_CHECKING:
    import pytest


def test_package_imports_without_mqt_core() -> None:
    """Keep the base package importable without MQT Core."""
    subprocess.run(
        [
            sys.executable,
            "-c",
            ("import sys; sys.modules['mqt'] = None; from iqm.qdmi import open_device"),
        ],
        check=True,
    )


def test_open_device_accepts_named_iqm_keywords(monkeypatch: pytest.MonkeyPatch) -> None:
    """The IQM opener forwards named selectors and the standard timeout to the driver."""
    driver = Mock()
    monkeypatch.setattr(builtin_driver, "open_device", driver)
    monkeypatch.setenv("IQM_QC_ID", "environment-id")
    calibration_set_id = UUID("00000000-0000-0000-0000-000000000001")

    device = open_device(qc_alias="emerald", calibration_set_id=calibration_set_id, request_timeout_ms=250)

    assert device is driver.return_value
    assert driver.call_args.args == (IQM_QDMI_DEVICE_ID,)
    assert driver.call_args.kwargs["custom_parameters"] == {
        CustomSessionParameter.CUSTOM1: None,
        CustomSessionParameter.CUSTOM2: "emerald",
        CustomSessionParameter.CUSTOM4: str(calibration_set_id),
    }
    assert driver.call_args.kwargs["request_timeout_ms"] == 250


def test_custom_aliases() -> None:
    """Expose distinct IQM enum members with the original driver values."""
    assert issubclass(SessionParameter, Enum)
    assert issubclass(JobParameter, Enum)
    assert SessionParameter.QUANTUM_COMPUTER_ID.value is CustomSessionParameter.CUSTOM1
    assert SessionParameter.QUANTUM_COMPUTER_ALIAS.value is CustomSessionParameter.CUSTOM2
    assert SessionParameter.CALIBRATION_SET_ID.value is CustomSessionParameter.CUSTOM4
    assert JobParameter.RUN_REQUEST_OPTIONS.value is CustomJobParameter.CUSTOM1
    assert SessionParameter.QUANTUM_COMPUTER_ID != JobParameter.RUN_REQUEST_OPTIONS
    assert issubclass(constants.DeviceProperty, Enum)
    assert issubclass(constants.JobProperty, Enum)
    assert issubclass(constants.JobResult, Enum)
    assert constants.DeviceProperty.CALIBRATION_SET_ID.value is CustomProperty.CUSTOM1
    assert constants.JobProperty.CALIBRATION_SET_ID.value is CustomProperty.CUSTOM1
    assert constants.JobResult.CALIBRATION_SET_ID.value is CustomProperty.CUSTOM1
