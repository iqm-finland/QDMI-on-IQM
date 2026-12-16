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

"""Tests for the Slurm offloader module."""

from __future__ import annotations

import base64
import math
import pickle  # ruff:ignore[suspicious-pickle-import]
import re
import subprocess
from typing import TYPE_CHECKING

import pytest
from qiskit import QuantumCircuit
from qiskit.circuit import Parameter, ParameterVector
from qiskit.circuit.library import RealAmplitudes
from qiskit.primitives.containers import BitArray, DataBin, PrimitiveResult, SamplerPubResult
from qiskit.quantum_info import SparsePauliOp
from qiskit_algorithms import VQEResult

from iqm.qdmi import offloader
from iqm.qdmi._backends import build_backend  # ruff:ignore[import-private-name] Test simulator sizing.

if TYPE_CHECKING:
    from pathlib import Path

#: The stdout a worker produces for a sampling job returning a single `0` shot.
SAMPLE_STDOUT = base64.b64encode(
    pickle.dumps(PrimitiveResult([SamplerPubResult(DataBin(meas=BitArray.from_samples(["0"])), metadata={})]))
)

ESTIMATE_PARAMETER = Parameter("theta")
_ESTIMATE_RESULT = VQEResult()
_ESTIMATE_RESULT.optimal_parameters = {ESTIMATE_PARAMETER: 0.125}
#: The stdout a worker produces for an estimation job converging on `theta`.
ESTIMATE_STDOUT = base64.b64encode(pickle.dumps(_ESTIMATE_RESULT))


def test_empty_backend_rejected_before_offloading() -> None:
    """Reject empty selectors before creating a Slurm job."""
    with pytest.raises(ValueError, match="nonempty"):
        offloader.sample(QuantumCircuit(1), backend="")


def test_local_backend_selection(offline_service: str, monkeypatch: pytest.MonkeyPatch) -> None:
    """A local IQM job uses the requested backend even when the environment selects another."""
    monkeypatch.setenv("IQM_SERVER_URL", offline_service)
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "missing")
    circuit = QuantumCircuit(2)
    circuit.measure_all()
    assert sum(offloader.sample(circuit, local=True, backend="default", shots=4).values()) == 4


def test_sample_local_simulator() -> None:
    """Test sampling locally using the DDSIM simulator."""
    circuit = QuantumCircuit(2)
    circuit.h(0)
    circuit.cx(0, 1)
    circuit.measure_all()

    counts = offloader.sample(circuit, shots=128, local=True, simulator=True)
    assert sum(counts.values()) == 128
    assert set(counts) <= {"00", "11"}
    assert counts


def test_estimate_local_simulator() -> None:
    """Test estimation locally using the DDSIM simulator."""
    theta = Parameter("theta")
    ansatz = QuantumCircuit(1)
    ansatz.ry(theta, 0)
    operator = SparsePauliOp.from_list([("Z", 1.0)])

    result = offloader.estimate(ansatz, operator, maxiter=5, local=True, simulator=True)
    optimal_parameters = result.optimal_parameters
    assert optimal_parameters is not None
    params = list(optimal_parameters.values())
    assert len(params) == 1
    assert math.isfinite(float(params[0]))


@pytest.mark.filterwarnings("ignore:.*(RealAmplitudes|TwoLocal|NLocal|BlueprintCircuit).*:DeprecationWarning")
def test_estimate_local_simulator_with_wider_operator() -> None:
    """Allow VQE to resize a blueprint ansatz to the operator width."""
    ansatz = RealAmplitudes(1, reps=1, flatten=True)
    operator = SparsePauliOp.from_list([("ZZ", 1.0)])

    result = offloader.estimate(ansatz, operator, maxiter=2, local=True, simulator=True)

    assert result.optimal_circuit is not None
    assert result.optimal_circuit.num_qubits == 2


def test_sample_slurm_mock(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """Test sampling via Slurm offloading using a mocked subprocess."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = SAMPLE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setenv("IQM_BASE_URL", "https://resonance.example")
    monkeypatch.setenv("IQM_TOKENS_FILE", "tokens_path")
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    counts = offloader.sample(circuit, shots=7, local=False, simulator=True, backend="emerald:mock")

    assert counts == {"0": 1}
    assert "srun" in captured_command
    assert "iqm-sampler" in captured_command
    assert "--shots" in captured_command
    assert "7" in captured_command
    for argument in ("--base-url", "--tokens-file", "--token", "https://resonance.example", "tokens_path"):
        assert argument not in captured_command
    assert captured_command.index("--backend=emerald:mock") > captured_command.index("iqm-sampler")


def test_estimate_slurm_mock(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """Test estimation via Slurm offloading using a mocked subprocess."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = ESTIMATE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setenv("IQM_BASE_URL", "https://resonance.example")
    monkeypatch.setenv("IQM_TOKENS_FILE", "tokens_path")
    monkeypatch.setattr(subprocess, "run", fake_run)

    ansatz = QuantumCircuit(1)
    ansatz.ry(ESTIMATE_PARAMETER, 0)
    operator = SparsePauliOp.from_list([("Z", 1.0)])

    backend = "12345678-1234-1234-1234-123456789abc"
    result = offloader.estimate(ansatz, operator, maxiter=3, local=False, simulator=True, backend=backend)

    assert result.optimal_parameters == {ansatz.parameters[0]: 0.125}
    assert "srun" in captured_command
    assert "iqm-estimator" in captured_command
    assert "--maxiter" in captured_command
    assert "3" in captured_command
    for argument in ("--base-url", "--tokens-file", "--token", "https://resonance.example", "tokens_path"):
        assert argument not in captured_command
    assert captured_command.index(f"--backend={backend}") > captured_command.index("iqm-estimator")


def test_sample_slurm_forwards_licenses(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """The `licenses` kwarg is forwarded verbatim as `--licenses` on `srun`, ahead of the worker command."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = SAMPLE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    counts = offloader.sample(
        circuit, shots=7, local=False, simulator=True, backend="emerald:mock", licenses="iqm_qc_emerald_mock:1"
    )

    worker_index = captured_command.index("iqm-sampler")
    assert counts == {"0": 1}
    assert "--licenses=iqm_qc_emerald_mock:1" in captured_command
    assert captured_command.index("--licenses=iqm_qc_emerald_mock:1") < worker_index


def test_sample_slurm_omits_licenses_by_default(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """Without a `licenses` kwarg, `--licenses` is not added to the `srun` command."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = SAMPLE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    offloader.sample(circuit, shots=7, local=False, simulator=True)

    assert not any(arg.startswith("--licenses") for arg in captured_command)


def test_estimate_slurm_forwards_licenses(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """Mirrors `test_sample_slurm_forwards_licenses` for `estimate()`."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = ESTIMATE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    ansatz = QuantumCircuit(1)
    ansatz.ry(ESTIMATE_PARAMETER, 0)
    operator = SparsePauliOp.from_list([("Z", 1.0)])

    offloader.estimate(
        ansatz,
        operator,
        maxiter=3,
        local=False,
        simulator=True,
        backend="emerald:mock",
        licenses="iqm_qc_emerald_mock:1",
    )

    worker_index = captured_command.index("iqm-estimator")
    assert "--licenses=iqm_qc_emerald_mock:1" in captured_command
    assert captured_command.index("--licenses=iqm_qc_emerald_mock:1") < worker_index


@pytest.mark.parametrize(
    ("partition", "partition_env", "expected"),
    [
        (None, None, "--partition=quantum"),
        (None, "qc-nodes", "--partition=qc-nodes"),
        ("qc-nodes", "ignored", "--partition=qc-nodes"),
    ],
)
def test_sample_slurm_resolves_partition(
    monkeypatch: pytest.MonkeyPatch,
    tmp_path: Path,
    partition: str | None,
    partition_env: str | None,
    expected: str,
) -> None:
    """An explicit `partition` wins over `IQM_SLURM_PARTITION`, which wins over the `quantum` default."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = SAMPLE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    if partition_env is None:
        monkeypatch.delenv("IQM_SLURM_PARTITION", raising=False)
    else:
        monkeypatch.setenv("IQM_SLURM_PARTITION", partition_env)
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    offloader.sample(circuit, shots=7, local=False, simulator=True, partition=partition)

    assert expected in captured_command
    assert captured_command.index(expected) < captured_command.index("iqm-sampler")


def test_sample_slurm_requests_nodes(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """The `nodes` kwarg sizes the allocation while the worker stays a single task."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = SAMPLE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    # Both options only reach Slurm if they precede the worker on the command
    # line; after it they would be the worker's own arguments.
    offloader.sample(circuit, shots=7, local=False, simulator=True)
    worker_index = captured_command.index("iqm-sampler")
    assert captured_command.index("--nodes=1") < worker_index
    assert captured_command.index("--ntasks=1") < worker_index

    offloader.sample(circuit, shots=7, local=False, simulator=True, nodes=4)
    worker_index = captured_command.index("iqm-sampler")
    assert captured_command.index("--nodes=4") < worker_index
    assert captured_command.index("--ntasks=1") < worker_index


@pytest.mark.parametrize(
    ("partition", "partition_env", "expected"),
    [
        (None, None, "--partition=quantum"),
        (None, "qc-nodes", "--partition=qc-nodes"),
        ("qc-nodes", "ignored", "--partition=qc-nodes"),
    ],
)
def test_estimate_slurm_resolves_partition(
    monkeypatch: pytest.MonkeyPatch,
    tmp_path: Path,
    partition: str | None,
    partition_env: str | None,
    expected: str,
) -> None:
    """`estimate()` walks the same resolution order as `test_sample_slurm_resolves_partition`."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = ESTIMATE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    if partition_env is None:
        monkeypatch.delenv("IQM_SLURM_PARTITION", raising=False)
    else:
        monkeypatch.setenv("IQM_SLURM_PARTITION", partition_env)
    monkeypatch.setattr(subprocess, "run", fake_run)

    ansatz = QuantumCircuit(1)
    ansatz.ry(ESTIMATE_PARAMETER, 0)
    operator = SparsePauliOp.from_list([("Z", 1.0)])

    offloader.estimate(ansatz, operator, maxiter=3, local=False, simulator=True, partition=partition)

    assert expected in captured_command
    assert captured_command.index(expected) < captured_command.index("iqm-estimator")


def test_estimate_slurm_requests_nodes(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """Mirrors `test_sample_slurm_requests_nodes` for `estimate()`."""
    captured_command: list[str] = []

    class FakeCompletedProcess:
        returncode = 0
        stdout = ESTIMATE_STDOUT
        stderr = b""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        captured_command[:] = command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    ansatz = QuantumCircuit(1)
    ansatz.ry(ESTIMATE_PARAMETER, 0)
    operator = SparsePauliOp.from_list([("Z", 1.0)])

    offloader.estimate(ansatz, operator, maxiter=3, local=False, simulator=True)
    worker_index = captured_command.index("iqm-estimator")
    assert captured_command.index("--nodes=1") < worker_index
    assert captured_command.index("--ntasks=1") < worker_index

    offloader.estimate(ansatz, operator, maxiter=3, local=False, simulator=True, nodes=2)
    worker_index = captured_command.index("iqm-estimator")
    assert captured_command.index("--nodes=2") < worker_index
    assert captured_command.index("--ntasks=1") < worker_index


def test_sample_slurm_failure_keeps_job_dir_for_debugging(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """A failed Slurm job leaves its input files in place and reports where to find them."""

    class FakeCompletedProcess:
        returncode = 1
        stdout = b""
        stderr = b"srun: error: something went wrong"

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> FakeCompletedProcess:
        assert capture_output is True
        assert check is False
        assert timeout is None
        assert command
        return FakeCompletedProcess()

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    with pytest.raises(RuntimeError, match=re.escape(str(tmp_path))):
        offloader.sample(circuit, shots=7, local=False, simulator=True)

    # The job directory and its serialized circuit must survive the failure for debugging.
    job_dirs = list(tmp_path.iterdir())
    assert len(job_dirs) == 1
    assert (job_dirs[0] / "qc.qpy").exists()


def test_sample_slurm_timeout_raises_runtime_error(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """A Slurm job that exceeds the given timeout raises a clear RuntimeError, not a bare subprocess error."""

    def fake_run(
        command: list[str], *, capture_output: bool, check: bool, timeout: float | None
    ) -> subprocess.CompletedProcess[bytes]:
        assert capture_output is True
        assert check is False
        assert timeout == 5
        raise subprocess.TimeoutExpired(cmd=command, timeout=timeout)

    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", fake_run)

    circuit = QuantumCircuit(1)
    circuit.measure_all()

    with pytest.raises(RuntimeError, match="timed out"):
        offloader.sample(circuit, shots=7, local=False, simulator=True, timeout=5)


def test_extract_counts_raises_on_empty_result() -> None:
    """An empty primitive result raises a clear RuntimeError instead of a bare StopIteration."""
    with pytest.raises(RuntimeError, match="no pubs"):
        offloader.extract_counts(PrimitiveResult([]))


@pytest.mark.parametrize("stdout", [b"", b"\xff", b"not base64", base64.b64encode(b"not pickle")])
def test_invalid_pickled_result(monkeypatch: pytest.MonkeyPatch, tmp_path: Path, stdout: bytes) -> None:
    """Malformed worker output raises the public error type."""
    process = subprocess.CompletedProcess([], 0, stdout, b"")
    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", lambda *_args, **_kwargs: process)
    with pytest.raises(RuntimeError, match=r"No output|Error parsing"):
        offloader.estimate(QuantumCircuit(1), SparsePauliOp.from_list([("Z", 1.0)]), simulator=True)


def test_vqe_result_pickle_round_trip(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """A genuine VQE result retains its full state across the pickle transport."""
    theta = ParameterVector("theta", 2)
    ansatz = QuantumCircuit(2)
    ansatz.ry(theta[0], 0)
    ansatz.cx(0, 1)
    ansatz.ry(theta[1], 1)
    operator = SparsePauliOp.from_list([("ZZ", 1.0)])
    expected = offloader.estimate(ansatz, operator, maxiter=3, local=True, simulator=True)

    expected.optimizer_evals = 7
    encoded = base64.b64encode(pickle.dumps(expected)) + b"\n"
    process = subprocess.CompletedProcess([], 0, encoded, b"")
    monkeypatch.setenv("IQM_JOBS_DIR", str(tmp_path))
    monkeypatch.setattr(subprocess, "run", lambda *_args, **_kwargs: process)
    result = offloader.estimate(ansatz, operator, simulator=True)

    assert result.optimal_parameters == expected.optimal_parameters
    assert result.optimal_circuit == expected.optimal_circuit
    assert result.eigenvalue == expected.eigenvalue
    assert result.cost_function_evals == expected.cost_function_evals
    assert result.optimal_point == pytest.approx(expected.optimal_point)
    assert result.optimal_value == expected.optimal_value
    assert result.optimizer_time == pytest.approx(expected.optimizer_time)
    assert result.optimizer_evals == expected.optimizer_evals
    assert result.aux_operators_evaluated == expected.aux_operators_evaluated
    assert result.optimizer_result is not None
    assert expected.optimizer_result is not None
    assert result.optimizer_result.x == pytest.approx(expected.optimizer_result.x)
    assert result.optimizer_result.fun == expected.optimizer_result.fun
    assert result.optimizer_result.jac == pytest.approx(expected.optimizer_result.jac)
    assert result.optimizer_result.nfev == expected.optimizer_result.nfev
    assert result.optimizer_result.njev == expected.optimizer_result.njev
    assert result.optimizer_result.nit == expected.optimizer_result.nit


@pytest.mark.parametrize("num_qubits", [0, 2])
def test_simulator_backend_width(num_qubits: int) -> None:
    """Size simulator targets to the circuit, or use the default for zero qubits."""
    backend = build_backend(simulator=True, num_qubits=num_qubits)
    assert backend.num_qubits == (num_qubits or 65535)
