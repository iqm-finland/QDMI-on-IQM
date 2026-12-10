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

"""Command line interface for sampling Qiskit circuits on IQM devices."""

from __future__ import annotations

import argparse
import base64
import pickle  # ruff:ignore[suspicious-pickle-import]
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from collections.abc import Sequence


def main(argv: Sequence[str] | None = None) -> None:
    """Execute the sampler CLI subcommand.

    Raises:
        ImportError: If execution requires an optional Qiskit dependency that is not installed.
    """
    parser = argparse.ArgumentParser(description="Sample a serialized QPY circuit.")
    parser.add_argument("circuit", type=str, help="Path to the QPY circuit file.")
    parser.add_argument("--shots", type=int, required=True, help="Number of shots to run the circuit.")
    parser.add_argument("--simulator", action="store_true", help="Use the simulator instead of the actual backend.")
    parser.add_argument("--base-url", type=str, dest="base_url", help="IQM server base URL.", default=None)
    parser.add_argument("--tokens-file", type=str, help="IQM tokens file for authentication.", default=None)
    parser.add_argument("--qc-id", type=str, dest="qc_id", help="Quantum computer ID to use.", default=None)
    parser.add_argument(
        "--qc-alias",
        type=str,
        dest="qc_alias",
        help="Quantum computer alias to use (e.g., 'emerald:mock').",
        default=None,
    )

    args = parser.parse_args(list(argv) if argv is not None else None)

    # Keep CLI help independent of optional SDK imports.
    try:
        from qiskit import qpy, transpile  # ruff:ignore[import-outside-top-level]

        from ._backends import TRANSPILE_OPTIMIZATION_LEVEL, build_backend  # ruff:ignore[import-outside-top-level]
    except ImportError as e:
        msg = (
            "Failed to import Qiskit plugin. "
            "Ensure that `iqm-qdmi` is installed with the `qiskit` extra, e.g., via `uv pip install iqm-qdmi[qiskit]`."
        )
        raise ImportError(msg) from e

    with Path(args.circuit).open("rb") as file_obj:
        circuit = qpy.load(file_obj)[0]

    backend = build_backend(
        simulator=args.simulator,
        num_qubits=circuit.num_qubits,
        base_url=args.base_url,
        tokens_file=args.tokens_file,
        qc_id=args.qc_id,
        qc_alias=args.qc_alias,
    )

    circuit_for_execution = transpile(circuit, backend, optimization_level=TRANSPILE_OPTIMIZATION_LEVEL)
    job = backend.sampler().run([(circuit_for_execution,)], shots=args.shots)
    pickled = pickle.dumps(job.result())
    print(base64.b64encode(pickled).decode("utf-8"))


if __name__ == "__main__":
    main()
