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

"""Calibrated Qiskit targets and physical IQM submission indices."""

from __future__ import annotations

import json
from typing import TYPE_CHECKING, Any

import pytest
from mqt.core.mlir import CompiledProgram
from qiskit import QuantumCircuit
from qiskit.circuit import Delay, Parameter

if TYPE_CHECKING:
    from iqm.qdmi.qiskit import IQMBackend


@pytest.mark.parametrize(
    ("offline_service", "calibrated"),
    [(None, True), ("missing_prx", False), ("missing_measure", False)],
    indirect=["offline_service"],
)
def test_compile_calibrated_qubits(offline_backend: IQMBackend, *, calibrated: bool) -> None:
    """Placement uses only sites with both PRX and measurement calibration."""
    assert ((0,) in offline_backend.target["measure"]) is calibrated
    delay = offline_backend.target.operation_from_name("delay")
    assert isinstance(delay, Delay)
    assert isinstance(delay.duration, Parameter)
    assert offline_backend.target.instruction_supported("delay", (0,)) is calibrated
    assert offline_backend.target.instruction_supported("delay", (1,))
    assert offline_backend.target.dt is None
    assert offline_backend.target_environment.target.supports_operation("delay", 1, 1)
    usable = set(offline_backend.target["r"]) & set(offline_backend.target["measure"])
    assert usable
    for site in ((0,), (1,)):
        assert offline_backend.target.instruction_supported("reset", site) == (site in usable)
    circuit = QuantumCircuit(1, 1)
    circuit.h(0)
    circuit.measure(0, 0)
    compiled = offline_backend.compile(circuit)
    assert isinstance(compiled, CompiledProgram)
    instructions = json.loads(compiled.payload)["instructions"]
    expected = {f"QB{site[0] + 1}" for site in usable}
    assert {site for instruction in instructions for site in instruction["locus"]} <= expected


@pytest.mark.parametrize("offline_service", ["sparse_line"], indirect=True)
def test_compile_and_submit_sparse_target(
    offline_backend: IQMBackend, offline_submissions: list[dict[str, Any]]
) -> None:
    """Compile and run with ordered CZ placements covering the coupling graph."""
    expected_edges = {(0, 1), (1, 2)}
    assert set(offline_backend.target["cz"]) == expected_edges
    # QB3 has both PRX and readout but lacks conditional PRX.
    assert set(offline_backend.target["reset"]) == {(0,), (1,)}

    circuit = QuantumCircuit(3, 3)
    circuit.h(0)
    circuit.cx(0, 2)
    circuit.measure(range(3), range(3))
    compiled = offline_backend.compile(circuit)
    assert isinstance(compiled, CompiledProgram)
    instructions = json.loads(compiled.payload)["instructions"]
    used_edges = {tuple(instruction["locus"]) for instruction in instructions if instruction["name"] == "cz"}
    assert used_edges
    assert used_edges <= {(f"QB{a + 1}", f"QB{b + 1}") for a, b in expected_edges}

    job = offline_backend.run(compiled, shots=4, memory=False)
    (submission,) = offline_submissions
    assert submission["circuits"][0]["instructions"] == instructions
    ((outcome, shots),) = job.result().get_counts().items()
    assert outcome in {"100", "010", "001"}
    assert shots == 4


@pytest.mark.parametrize("offline_service", ["extra_operations"], indirect=True)
def test_target_accepts_iqm_extra_operations(offline_backend: IQMBackend) -> None:
    """Extra native operations do not prevent constructing the shared MQT Core target."""
    assert {"prx_12", "measure_012", "r", "measure"} <= offline_backend.target.operation_names
