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

"""Qiskit-facing integration for the IQM QDMI device library."""

from __future__ import annotations

from typing import TYPE_CHECKING

try:
    from mqt.core.plugins.qiskit.backend import QDMIBackend
except ImportError as e:
    msg = (
        "Failed to import Qiskit plugin. "
        "Ensure that `iqm-qdmi` is installed with the `qiskit` extra, e.g., via `uv pip install iqm-qdmi[qiskit]`."
    )
    raise ImportError(msg) from e

from . import job_parameters
from ._session import resolve_device
from .constants import DeviceProperty

if TYPE_CHECKING:
    from collections.abc import Mapping
    from typing import ClassVar, Unpack

    from mqt.core.plugins.qiskit.provider import QDMIProvider
    from mqt.core.qdmi import Device

    from . import SessionOptions

__all__ = ["IQMBackend"]


def __dir__() -> list[str]:
    return __all__


class IQMBackend(QDMIBackend):
    """Qiskit backend for the packaged IQM QDMI device library.

    This backend loads the shared library distributed with `iqm-qdmi` and
    exposes it through MQT Core's Qiskit-compatible QDMI backend.

    Args:
        device_id: Stable ID from the installed catalogue. Defaults to `iqm.default`.
        device: An open device. Omit session settings and use its ID if you supply one.
        provider: Optional Qiskit provider to associate with this backend.
        run_request_options: Default IQM request fields for each run.
        **session: Connection and calibration settings accepted by :func:`iqm.qdmi.open_device`.
    """

    _job_options: ClassVar[Mapping[str, object]] = {"run_request_options": None}
    _job_parameters = staticmethod(job_parameters)

    def __init__(
        self,
        device_id: str | None = None,
        *,
        device: Device | None = None,
        provider: QDMIProvider | None = None,
        run_request_options: Mapping[str, object] | None = None,
        **session: Unpack[SessionOptions],
    ) -> None:
        """Initialize the IQM Qiskit backend."""
        super().__init__(device=resolve_device(device_id, device, session), provider=provider)
        self.set_options(memory=True, run_request_options=run_request_options)

    @property
    def calibration_set_id(self) -> str:
        """Effective calibration UUID to share with execution clients.

        Raises:
            RuntimeError: If the device does not report a calibration UUID.
        """
        calibration_id = self.device.query_custom_property(DeviceProperty.CALIBRATION_SET_ID, str)
        if calibration_id is None:
            msg = "The IQM device did not report its calibration set ID."
            raise RuntimeError(msg)
        return calibration_id
