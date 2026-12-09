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

"""Configuration and execution through the shared PennyLane adapter."""

from __future__ import annotations

from typing import TYPE_CHECKING, Any

import pennylane as qml

from iqm.qdmi.constants import JobParameter

if TYPE_CHECKING:
    from pennylane.measurements import CountsMP


def test_pennylane_entrypoint(offline_service: str, offline_submissions: list[dict[str, Any]]) -> None:
    """Submit a PennyLane circuit and IQM run options through the installed entry point."""
    device = qml.device(
        "iqm.qdmi",
        base_url=offline_service,
        wires=2,
        job_parameters={JobParameter.RUN_REQUEST_OPTIONS: '{"active_reset_cycles": 2}'},
    )

    @qml.qnode(device)
    def circuit() -> tuple[CountsMP, CountsMP]:
        qml.Hadamard(0)
        qml.PauliX(1)
        return qml.counts(wires=[0, 1]), qml.counts(wires=[1, 0])

    forward, reverse = qml.set_shots(circuit, shots=4)()
    ((outcome, shots),) = forward.items()
    assert outcome in {"01", "10"}
    assert shots == 4
    assert reverse == {outcome[::-1]: 4}
    (submission,) = offline_submissions
    assert submission["active_reset_cycles"] == 2
    assert submission["shots"] == 4
