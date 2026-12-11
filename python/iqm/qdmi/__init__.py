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

"""Python wrapper for exposing the IQM QDMI device library."""

from __future__ import annotations

import json
from collections.abc import Mapping
from typing import TYPE_CHECKING

from ._paths import (
    IQM_QDMI_CATALOG_PATH,
    IQM_QDMI_CMAKE_DIR,
    IQM_QDMI_DEVICE_ID,
    IQM_QDMI_INCLUDE_DIR,
    IQM_QDMI_LIBRARY_PATH,
)
from ._session import SessionOptions, open_device

if TYPE_CHECKING:
    from mqt.core.qdmi import CustomJobParameter
    from mqt.core.typing import QDMIJobParameters

__all__ = [
    "IQM_QDMI_CATALOG_PATH",
    "IQM_QDMI_CMAKE_DIR",
    "IQM_QDMI_DEVICE_ID",
    "IQM_QDMI_INCLUDE_DIR",
    "IQM_QDMI_LIBRARY_PATH",
    "IQM_QDMI_PREFIX",
    "SessionOptions",
    "job_parameters",
    "open_device",
]

IQM_QDMI_PREFIX = "IQM"


def __dir__() -> list[str]:
    return __all__


def job_parameters(*, run_request_options: Mapping[str, object] | None = None) -> QDMIJobParameters:
    """Build the custom parameters for an IQM job.

    Args:
        run_request_options: IQM run-request fields. ``None`` omits the slot.
            An empty mapping sends an empty JSON object.

    Returns:
        The encoded parameters for direct submission or an SDK adapter.

    Raises:
        TypeError: If the options are not a string-keyed mapping or use_timeslot is not a boolean.
        ValueError: If the fields override job data, contain invalid JSON values,
            or request shot-discarding heralding.
    """
    parameters: dict[CustomJobParameter, str] = {}
    if run_request_options is None:
        return parameters
    if not isinstance(run_request_options, Mapping):
        msg = "'run_request_options' must be a JSON object"
        raise TypeError(msg)
    options = dict(run_request_options)
    if not all(isinstance(key, str) for key in options):
        msg = "'run_request_options' keys must be strings"
        raise TypeError(msg)
    if "use_timeslot" in options and not isinstance(options["use_timeslot"], bool):
        msg = "'use_timeslot' must be a boolean"
        raise TypeError(msg)
    if reserved := [key for key in ("calibration_set_id", "circuits", "shots") if key in options]:
        msg = f"'run_request_options' cannot override {', '.join(reserved)}"
        raise ValueError(msg)
    if options.get("heralding_mode") == "zeros":
        msg = "IQM heralding_mode='zeros' is unsupported because it may discard shots."
        raise ValueError(msg)
    try:
        payload = json.dumps(options, allow_nan=False)
    except (TypeError, ValueError, OverflowError, RecursionError) as exc:
        msg = "'run_request_options' must contain finite JSON-compatible values"
        raise ValueError(msg) from exc

    from .constants import JobParameter  # ruff:ignore[import-outside-top-level] MQT Core is optional.

    parameters[JobParameter.RUN_REQUEST_OPTIONS] = payload
    return parameters
