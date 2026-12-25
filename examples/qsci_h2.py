#!/usr/bin/env -S uv run --script --quiet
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

# /// script
# requires-python = ">=3.11,<3.14"
# dependencies = [
#   "iqm-qdmi[qiskit]",
#   "qiskit!=2.6.0", # https://github.com/Qiskit/qiskit/issues/17213
#   "ffsim[qiskit]>=0.0.87",
# ]
#
# [tool.uv.sources]
# iqm-qdmi = { path = ".." }
#
# [tool.ty.analysis]
# allowed-unresolved-imports = ["ffsim.**", "pyscf.**"]
# ///

"""Run QSCI on the H2 molecule using the QDMI-on-IQM stack."""

from __future__ import annotations

import argparse
import logging
import sys
from dataclasses import replace
from typing import TYPE_CHECKING

import ffsim
import numpy as np
from ffsim.qiskit import PrepareHartreeFockJW, jordan_wigner
from mqt.core.plugins.qiskit import DDSIMBackend
from pyscf import gto, scf
from qiskit import ClassicalRegister, QuantumCircuit
from qiskit.circuit.library import evolved_operator_ansatz
from qiskit.compiler import transpile
from qiskit_algorithms.minimum_eigensolvers.vqe import VQE
from qiskit_algorithms.optimizers.l_bfgs_b import L_BFGS_B

from iqm.qdmi.qiskit import IQMBackend

if TYPE_CHECKING:
    from qiskit.quantum_info import SparsePauliOp

log = logging.getLogger(__name__)

ATOM = "H 0 0 0; H 0 0 1;"
BASIS = "sto-3g"
EXPECTED_ENERGY = -1.101150


def build_h2_problem() -> tuple[QuantumCircuit, SparsePauliOp, float]:
    """Build the four-qubit H2 problem.

    Returns:
        The UCCSD circuit, electronic Hamiltonian and nuclear repulsion energy.
    """
    molecule = gto.M(atom=ATOM, basis=BASIS, verbose=0)
    data = ffsim.MolecularData.from_scf(scf.RHF(molecule).run())
    electronic = replace(data.hamiltonian, constant=0.0)
    observable = jordan_wigner(ffsim.fermion_operator(electronic))

    # H2 in STO-3G has two spin-conserving singles and one double excitation.
    alpha = ffsim.FermionOperator({(ffsim.cre_a(1), ffsim.des_a(0)): 1})
    beta = ffsim.FermionOperator({(ffsim.cre_b(1), ffsim.des_b(0)): 1})
    double = ffsim.FermionOperator({(ffsim.cre_a(1), ffsim.cre_b(1), ffsim.des_a(0), ffsim.des_b(0)): 1})
    generators = [jordan_wigner(1j * (op.adjoint() - op)) for op in (alpha, beta, double)]
    ansatz = QuantumCircuit(2 * data.norb)
    ansatz.append(PrepareHartreeFockJW(data.norb, data.nelec), ansatz.qubits)
    ansatz.compose(evolved_operator_ansatz(generators), inplace=True)
    return ansatz, observable, data.core_energy


def main() -> None:
    """Runs QSCI on the H2 molecule."""
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s [%(levelname)s] %(message)s",
        datefmt="%Y-%m-%dT%H:%M:%S",
    )

    if sys.platform == "win32":
        sys.exit("QSCI requires PySCF, which is not supported on Windows.")

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=("iqm", "sim"), default="iqm")
    parser.add_argument("--shots", type=int, default=8192)
    parser.add_argument("--maxiter", type=int, default=30)
    parser.add_argument("--cutoff", type=int, default=10)
    args = parser.parse_args()
    if args.shots <= 0:
        parser.error("--shots must be positive")
    log.info(
        "Starting QSCI/H2 example (backend=%s, shots=%d, maxiter=%d, cutoff=%d)",
        args.backend,
        args.shots,
        args.maxiter,
        args.cutoff,
    )

    log.info("Setting up H2 problem (atom='%s', basis='%s')...", ATOM.strip(), BASIS)
    ansatz, observable, nuclear_repulsion = build_h2_problem()
    log.info("Mapped Hamiltonian to %d-term qubit observable.", len(observable))

    log.info("Initialising '%s' backend...", args.backend)
    backend = IQMBackend() if args.backend == "iqm" else DDSIMBackend(num_qubits=ansatz.num_qubits)
    log.info("Backend ready: '%s' | %d qubits", backend.name, backend.num_qubits)

    if backend.num_qubits < ansatz.num_qubits:
        sys.exit(
            f"Selected backend exposes {backend.num_qubits} qubits, but the QSCI example needs {ansatz.num_qubits}."
        )

    log.info("Transpiling UCCSD ansatz for '%s'...", backend.name)
    ansatz = transpile(ansatz, backend=backend)
    log.info(
        "Transpiled ansatz: %d qubits, %d gates, depth %d",
        ansatz.num_qubits,
        ansatz.size(),
        ansatz.depth(),
    )

    log.info("Running VQE (optimizer=L-BFGS-B, maxiter=%d, shots=%d)...", args.maxiter, args.shots)
    estimator = backend.estimator(default_precision=1 / np.sqrt(args.shots))
    vqe = VQE(estimator, ansatz, L_BFGS_B(maxiter=args.maxiter))
    result = vqe.compute_minimum_eigenvalue(operator=observable)
    optimal_parameters = result.optimal_parameters
    if optimal_parameters is None:
        sys.exit("VQE must return optimal parameters.")
    log.info(
        "VQE converged. Eigenvalue estimate: %.6f (function evaluations: %s)",
        result.eigenvalue,
        result.optimizer_evals,
    )

    log.info("Assigning optimal parameters and adding measurements to ansatz...")
    ansatz.assign_parameters(optimal_parameters, inplace=True)
    # Keep sampled bits in the same orbital order as the untranspiled Hamiltonian.
    meas = ClassicalRegister(observable.num_qubits, "meas")
    ansatz.add_register(meas)
    qubits = ansatz.layout.final_index_layout() if ansatz.layout is not None else range(observable.num_qubits)
    ansatz.measure(qubits, meas)

    log.info("Submitting sampling job to '%s' (%d shots)...", backend.name, args.shots)
    sampler = backend.sampler(default_shots=args.shots)
    job = sampler.run([(ansatz,)])
    counts = job.result()[0].data["meas"].get_counts()
    log.info("Job completed. Collected %d shots across %d distinct bitstrings.", sum(counts.values()), len(counts))

    log.info("Running QSCI post-processing (cutoff=%d)...", args.cutoff)
    eigval = postprocess_counts(observable, counts, cutoff=args.cutoff)
    qsci_energy = eigval + nuclear_repulsion
    energy_difference = abs(EXPECTED_ENERGY - qsci_energy)

    log.info("QSCI total energy: %.6f Ha", qsci_energy)
    log.info(
        "Absolute energy difference from expected (%.6f Ha): %.6f Ha",
        EXPECTED_ENERGY,
        energy_difference,
    )
    log.info("Done.")


def postprocess_counts(observable: SparsePauliOp, counts: dict[str, int], *, cutoff: int = 10) -> float:
    """Postprocess sampled bitstrings into a QSCI energy estimate.

    Args:
        observable: Electronic Hamiltonian in the computational basis.
        counts: Sampled computational-basis bitstring counts.
        cutoff: Maximum number of basis states to keep during reconstruction.

    Returns:
        The estimated ground-state electronic energy.

    Raises:
        ValueError: If no valid states are available after filtering the sampled counts.
    """
    if not counts:
        msg = "counts must not be empty"
        raise ValueError(msg)

    basis_states = list(counts.keys())
    basis_counts = list(counts.values())
    num_qubits = len(basis_states[0])
    sorted_indices = np.argsort(basis_counts)[::-1]

    selected_states = []
    for index in sorted_indices[: min(cutoff, len(basis_states)) * 2]:
        state = basis_states[index]
        if state.count("1") == num_qubits // 2 and (
            state[: num_qubits // 2].count("1") == state[num_qubits // 2 :].count("1")
        ):
            selected_states.append(int(state, 2))
        if len(selected_states) >= min(cutoff, len(basis_states)):
            break

    if not selected_states:
        msg = "no states selected after occupancy filtering"
        raise ValueError(msg)

    # The full four-qubit Hamiltonian is only 16 by 16.
    reduced = observable.to_matrix()[np.ix_(selected_states, selected_states)]
    return float(np.linalg.eigvalsh(reduced)[0])


if __name__ == "__main__":
    main()
