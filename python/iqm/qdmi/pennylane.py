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

from functools import partial
from typing import TYPE_CHECKING

from mqt.core.plugins.pennylane.device import QDMIDevice
from mqt.core.plugins.pennylane.exceptions import PennyLaneConfigurationError

from . import IQM_QDMI_DEVICE_ID, job_parameters, open_device

if TYPE_CHECKING:
    from collections.abc import Hashable, Mapping, Sequence
    from typing import Unpack

    from mqt.core.qdmi import Device

    from . import SessionOptions


class IQMDevice(QDMIDevice):
    """Execute PennyLane circuits on an IQM device through MQT Core.

    Args:
        device_id: Stable ID from the installed IQM catalogue.
        wires: PennyLane qubit labels or qubit count.
        device: An open IQM device. Its ID must match any selected catalogue entry.
        run_request_options: IQM request fields for each execution.
        **session: Connection and calibration settings accepted by :func:`iqm.qdmi.open_device`.
    """

    def __init__(
        self,
        device_id: str | None = None,
        wires: int | Sequence[Hashable] | None = None,
        *,
        device: Device | None = None,
        run_request_options: Mapping[str, object] | None = None,
        **session: Unpack[SessionOptions],
    ) -> None:
        """Open or reuse an IQM session and encode the execution options.

        Raises:
            PennyLaneConfigurationError: If the session or run options are invalid.
        """
        if device is not None and (
            (device_id is not None and device_id != device.id) or any(value is not None for value in session.values())
        ):
            msg = "An open device cannot be combined with a different device ID or session settings."
            raise PennyLaneConfigurationError(msg)
        try:
            parameters = job_parameters(run_request_options=run_request_options)
            if device is None:
                device = open_device(IQM_QDMI_DEVICE_ID if device_id is None else device_id, **session)
        except (IndexError, RuntimeError, TypeError, ValueError) as exc:
            raise PennyLaneConfigurationError(str(exc)) from exc
        super().__init__(device=device, wires=wires, job_parameters=parameters)


# PennyLane calls the entry point without passing the selected plugin name.
_emerald = partial(IQMDevice, "iqm.emerald")
_emerald_mock = partial(IQMDevice, "iqm.emerald.mock")
_garnet = partial(IQMDevice, "iqm.garnet")
_garnet_mock = partial(IQMDevice, "iqm.garnet.mock")
_sirius = partial(IQMDevice, "iqm.sirius")
_sirius_mock = partial(IQMDevice, "iqm.sirius.mock")
