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

"""Backend selection for the offloader and its Slurm CLI workers."""

from __future__ import annotations

from typing import TYPE_CHECKING

from mqt.core.mlir import OutputFormat
from mqt.core.plugins.qiskit.backend import DDSIMBackend

from iqm.qdmi.qiskit import IQMBackend

if TYPE_CHECKING:
    from typing import Unpack

    from mqt.core.plugins.qiskit.backend import QDMIBackend
    from qiskit import QuantumCircuit
    from qiskit.primitives import PrimitiveResult, SamplerPubResult

    from . import SessionOptions


def build_backend(*, simulator: bool, num_qubits: int, **session: Unpack[SessionOptions]) -> QDMIBackend:
    """Select the execution backend for a local job or Slurm worker.

    Returns:
        A DDSIM backend sized for the circuit, or the requested IQM backend.
    """
    if simulator:
        return DDSIMBackend(num_qubits or None)
    return IQMBackend(**session)


def run_sampler(backend: QDMIBackend, circuit: QuantumCircuit, shots: int) -> PrimitiveResult[SamplerPubResult]:
    """Compile and sample a circuit in the same device session.

    Returns:
        The sampler result with the circuit's classical registers.
    """
    native = backend.compile(circuit, output=OutputFormat.QISKIT)
    return backend.sampler().run([native], shots=shots).result()
