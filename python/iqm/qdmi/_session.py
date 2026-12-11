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

"""IQM session settings shared by the Python adapters."""

from __future__ import annotations

import os
from typing import TYPE_CHECKING, TypedDict
from uuid import UUID

from ._paths import IQM_QDMI_DEVICE_ID

if TYPE_CHECKING:
    from mqt.core.qdmi import Device


class SessionOptions(TypedDict, total=False):
    """Connection and calibration settings accepted by the IQM adapters."""

    base_url: str | None
    token: str | None
    tokens_file: str | os.PathLike[str] | None
    qc_id: str | None
    qc_alias: str | None
    calibration_set_id: str | UUID | None
    request_timeout_ms: int | None


def open_device(
    device_id: str = IQM_QDMI_DEVICE_ID,
    *,
    base_url: str | None = None,
    token: str | None = None,
    tokens_file: str | os.PathLike[str] | None = None,
    qc_id: str | None = None,
    qc_alias: str | None = None,
    calibration_set_id: str | UUID | None = None,
    request_timeout_ms: int | None = None,
) -> Device:
    """Open an IQM device session through MQT Core.

    The default device reads IQM environment settings for its endpoint and
    quantum computer. Named devices use their manifest settings by default.

    Args:
        device_id: Stable ID from the installed IQM catalogue.
        base_url: IQM service endpoint. For ``iqm.default``, overrides ``IQM_SERVER_URL`` and ``IQM_BASE_URL``.
        token: Authentication token. Defaults to ``IQM_TOKEN``.
        tokens_file: Authentication file. Defaults to ``IQM_TOKENS_FILE``.
        qc_id: Quantum computer ID. Defaults to ``IQM_QC_ID`` if no computer is selected.
        qc_alias: Computer alias. Defaults to ``IQM_QUANTUM_COMPUTER`` or ``IQM_QC_ALIAS`` if no computer is selected.
        calibration_set_id: Calibration UUID used by the session.
        request_timeout_ms: Timeout in milliseconds for each transport request.

    Returns:
        The opened QDMI device.
    """
    from mqt.core.qdmi import builtin_driver  # ruff:ignore[import-outside-top-level] MQT Core is optional.

    from .constants import SessionParameter  # ruff:ignore[import-outside-top-level] MQT Core is optional.

    calibration_id = str(UUID(str(calibration_set_id))) if calibration_set_id is not None else None
    # Only the endpoint needs to override a default in the packaged manifest.
    # The native device resolves authentication and computer selectors.
    if device_id == IQM_QDMI_DEVICE_ID:
        base_url = base_url or os.getenv("IQM_SERVER_URL") or os.getenv("IQM_BASE_URL")
    return builtin_driver.open_device(
        device_id,
        base_url=base_url or None,
        token=token or None,
        auth_file=tokens_file or None,
        custom_parameters={
            slot: value
            for slot, value in (
                (SessionParameter.QUANTUM_COMPUTER_ID, qc_id),
                (SessionParameter.QUANTUM_COMPUTER_ALIAS, qc_alias),
                (SessionParameter.CALIBRATION_SET_ID, calibration_id),
            )
            if value is not None and value
        },
        request_timeout_ms=request_timeout_ms,
    )
