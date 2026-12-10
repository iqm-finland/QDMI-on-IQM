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

"""PennyLane adapter for the IQM QDMI device."""

from __future__ import annotations

from typing import TYPE_CHECKING

from mqt.core.plugins.pennylane.device import QDMIDevice

from . import IQM_QDMI_DEVICE_ID
from ._session import session_parameters

if TYPE_CHECKING:
    from collections.abc import Hashable, Sequence
    from typing import Unpack

    from mqt.core.typing import QDMIJobParameters

    from ._session import SessionOptions


class IQMDevice(QDMIDevice):
    """Execute PennyLane circuits on an IQM device through MQT Core.

    Args:
        device_id: Stable ID from the installed IQM catalogue.
        wires: PennyLane qubit labels or qubit count.
        base_url: IQM service endpoint.
        token: Authentication token; defaults to ``IQM_TOKEN``.
        tokens_file: Authentication file; defaults to ``IQM_TOKENS_FILE``.
        qc_id: Quantum computer identifier.
        qc_alias: Quantum computer alias.
        calibration_set_id: Calibration UUID used for compilation and execution.
        request_timeout_ms: Timeout in milliseconds for each transport request.
        job_parameters: QDMI job settings keyed by slot. To pass IQM run options,
            use :func:`iqm.qdmi.job_parameters`.

    Endpoint and computer environment defaults apply to ``iqm.default``.
    Named devices use their manifest settings unless explicitly overridden.
    """

    def __init__(
        self,
        device_id: str = IQM_QDMI_DEVICE_ID,
        wires: int | Sequence[Hashable] | None = None,
        *,
        job_parameters: QDMIJobParameters | None = None,
        **session: Unpack[SessionOptions],
    ) -> None:
        """Open an IQM session with the shared MQT Core execution device."""
        super().__init__(
            device_id,
            wires=wires,
            session_parameters=session_parameters(device_id, **session),
            job_parameters=job_parameters,
        )
