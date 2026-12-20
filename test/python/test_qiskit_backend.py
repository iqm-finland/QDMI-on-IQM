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

"""Tests for the Qiskit-facing IQM backend wrapper."""

from __future__ import annotations

import json
import os
from pathlib import Path
from unittest.mock import Mock
from uuid import UUID

import pytest
from mqt.core import ddsim
from mqt.core.mlir import CompiledProgram
from mqt.core.qdmi import CustomSessionParameter, builtin_driver
from qiskit.circuit import QuantumCircuit
from qiskit.compiler import transpile
from qiskit.quantum_info import SparsePauliOp

from iqm.qdmi import IQM_QDMI_CATALOG_PATH, IQM_QDMI_DEVICE_ID, open_device
from iqm.qdmi.qiskit import IQMBackend


@pytest.fixture
def driver(monkeypatch: pytest.MonkeyPatch) -> Mock:
    """Intercept device creation.

    Returns:
        The mock recording calls to the native driver.
    """
    driver = Mock()
    monkeypatch.setattr(builtin_driver, "open_device", driver)
    return driver


def test_catalogue_discovery() -> None:
    """Discover every packaged IQM device through MQT Core without opening a session."""
    devices = json.loads(IQM_QDMI_CATALOG_PATH.read_text())["qdmi"]["devices"]
    assert {device["id"] for device in devices} <= set(builtin_driver.registered_device_ids())


def test_open_device_session_precedence(monkeypatch: pytest.MonkeyPatch, driver: Mock) -> None:
    """Resolve explicit, canonical and legacy settings in priority order."""
    monkeypatch.setenv("IQM_SERVER_URL", "https://canonical.example")
    monkeypatch.setenv("IQM_BASE_URL", "https://legacy.example")
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "native-default")
    assert open_device(base_url="") is driver.return_value
    assert driver.call_args.kwargs["base_url"] == "https://canonical.example"
    assert driver.call_args.kwargs["custom_parameters"] is None

    monkeypatch.setenv("IQM_SERVER_URL", "")
    open_device()
    assert driver.call_args.kwargs["base_url"] == "https://legacy.example"

    calibration = UUID("f0fb4be5-e913-4a04-8c94-18d1bd842def")
    explicit = "explicit-token"
    open_device(
        base_url="https://explicit.example",
        token=explicit,
        tokens_file=Path("explicit.json"),
        backend="selected",
        calibration_set_id=calibration,
        request_timeout_ms=750,
    )
    driver.assert_called_with(
        IQM_QDMI_DEVICE_ID,
        base_url="https://explicit.example",
        token=explicit,
        auth_file=Path("explicit.json"),
        backend="selected",
        custom_parameters={CustomSessionParameter.CUSTOM4: str(calibration)},
        request_timeout_ms=750,
    )

    open_device("iqm.named")
    assert driver.call_args.kwargs["base_url"] is None
    assert driver.call_args.kwargs["custom_parameters"] is None

    monkeypatch.delenv("IQM_BASE_URL")
    open_device()
    assert driver.call_args.kwargs["base_url"] is None


def test_empty_backend_is_rejected(driver: Mock) -> None:
    """An explicit empty backend cannot fall back to a catalogue or environment default."""
    with pytest.raises(ValueError, match="nonempty"):
        open_device(backend="")
    driver.assert_not_called()


def test_backend_overrides_catalogue_and_environment(offline_service: str, monkeypatch: pytest.MonkeyPatch) -> None:
    """Resolve a UUID through the installed driver and the native IQM device."""
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "missing")
    device = open_device("iqm.garnet.mock", base_url=offline_service, backend="01966208-f3ec-73b7-890d-100000000000")
    assert device.name() == "default"


def test_iqm_backend_reuses_open_device() -> None:
    """Reuse the given handle and reject conflicting session selectors."""
    device = ddsim.open_device(1)
    backend = IQMBackend(device=device, run_request_options={"active_reset_cycles": 2})
    assert backend.device is device
    assert backend.device_id == device.id
    with pytest.raises(ValueError, match="different device ID"):
        IQMBackend("iqm.emerald", device=device)
    with pytest.raises(ValueError, match="session"):
        IQMBackend(device=device, token="")
    assert backend.options.run_request_options == {"active_reset_cycles": 2}
    with pytest.raises(RuntimeError, match="did not report"):
        _ = backend.calibration_set_id
    with pytest.raises(ValueError, match="already-open device"):
        IQMBackend(device=device, backend="garnet")


def test_iqm_backend_propagates_disabled_device(driver: Mock) -> None:
    """A disabled stable ID cannot fall back to the packaged device."""
    driver.side_effect = RuntimeError("disabled by configuration")
    with pytest.raises(RuntimeError, match="disabled by configuration"):
        IQMBackend(device_id="iqm.named")
    assert driver.call_args.args == ("iqm.named",)


def _skip_without_iqm_access() -> None:
    """Skip live tests when IQM credentials are unavailable."""
    if not any(os.getenv(name) for name in ("IQM_TOKEN", "IQM_TOKENS_FILE")):
        pytest.skip(
            "Either IQM_TOKEN or IQM_TOKENS_FILE environment variable must be set to run live IQM backend tests."
        )


@pytest.fixture
def backend() -> IQMBackend:
    """Returns the IQM backend."""
    _skip_without_iqm_access()
    return IQMBackend()


@pytest.fixture
def circuit() -> QuantumCircuit:
    """Returns a simple Bell state circuit."""
    circuit = QuantumCircuit(2)
    circuit.h(0)
    circuit.cx(0, 1)
    return circuit


@pytest.mark.live
def test_iqm_backend(circuit: QuantumCircuit, backend: IQMBackend) -> None:
    """Test the execution of a simple Bell state circuit."""
    circuit.measure_all()
    transpiled_circuit = transpile(circuit, backend=backend)
    job = backend.run(transpiled_circuit, shots=8)
    counts = job.result().get_counts()
    assert sum(counts.values()) == 8


@pytest.mark.live
def test_iqm_backend_sampler(circuit: QuantumCircuit, backend: IQMBackend) -> None:
    """The bound sampler should execute a simple circuit on the live IQM backend."""
    circuit.measure_all()
    transpiled_circuit = transpile(circuit, backend=backend)
    job = backend.sampler().run([(transpiled_circuit,)], shots=8)
    counts = job.result()[0].data["meas"].get_counts()
    assert sum(counts.values()) == 8


@pytest.mark.live
def test_iqm_backend_estimator(circuit: QuantumCircuit, backend: IQMBackend) -> None:
    """The bound estimator should execute a simple observable on the live IQM backend."""
    observable = SparsePauliOp("Z" * backend.num_qubits)
    transpiled_circuit = transpile(circuit, backend=backend)
    job = backend.estimator(default_precision=1 / 8).run([(transpiled_circuit, observable)])
    result = job.result()[0]
    expectation_value = float(result.data["evs"][()])
    standard_deviation = float(result.data["stds"][()])

    assert -1.0 <= expectation_value <= 1.0
    assert standard_deviation >= 0.0
    assert result.metadata["shots"] == 64


@pytest.mark.parametrize("calibration_id", ["", "../default"])
def test_iqm_backend_rejects_invalid_calibration(driver: Mock, calibration_id: str) -> None:
    """Reject an invalid selector before opening a device."""
    with pytest.raises(ValueError, match="UUID"):
        IQMBackend(calibration_set_id=calibration_id)
    driver.assert_not_called()


@pytest.mark.live
def test_native_compilation_on_mock(circuit: QuantumCircuit, backend: IQMBackend) -> None:
    """Compile and execute against the explicitly selected Resonance mock."""
    circuit.measure_all()
    program = backend.compile(circuit)
    assert isinstance(program, CompiledProgram)
    instructions = json.loads(program.payload)["instructions"]
    if any((site.name() or "").startswith("CR") for site in backend.device.sites()):
        assert any(instruction["name"] == "move" for instruction in instructions)
    result = backend.run(program, shots=8).result()
    assert sum(result.get_counts().values()) == 8
    assert len(result.get_memory()) == 8
