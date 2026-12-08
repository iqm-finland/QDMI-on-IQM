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
from typing import Any
from unittest.mock import Mock
from uuid import UUID

import pytest
from mqt.core.mlir import CompiledProgram
from mqt.core.qdmi import CustomProperty, CustomSessionParameter, builtin_driver
from qiskit.circuit import QuantumCircuit
from qiskit.compiler import transpile
from qiskit.quantum_info import SparsePauliOp

from iqm.qdmi import qiskit as iqm_qiskit
from iqm.qdmi.qiskit import IQMBackend

ENVIRONMENT_TOKENS_FILE = Path("/opt/iqm/environment-tokens.json")
EXPLICIT_TOKENS_FILE = Path("/opt/iqm/explicit-tokens.json")


def _stub_backend_construction(monkeypatch: pytest.MonkeyPatch) -> dict[str, Any]:
    """Stub backend construction so environment-resolution tests stay hermetic.

    Returns:
        Captured constructor state from the fake device registry and backend base class.
    """
    captured: dict[str, Any] = {}
    fake_device = object()

    def fake_open_device(device_id: str, **session: str | Path | None) -> object:
        captured["opened_id"] = device_id
        captured["session"] = session
        return fake_device

    def fake_qdmi_backend_init(_self: IQMBackend, device: object, **metadata: object) -> None:
        captured["device"] = device
        captured["metadata"] = metadata

    monkeypatch.setattr(builtin_driver, "open_device", fake_open_device)
    monkeypatch.setattr("mqt.core.plugins.qiskit.backend.open_device", fake_open_device)
    monkeypatch.setattr(iqm_qiskit.QDMIBackend, "__init__", fake_qdmi_backend_init)
    return captured


@pytest.mark.parametrize("unset", [None, ""])
def test_iqm_backend_uses_environment_defaults(monkeypatch: pytest.MonkeyPatch, unset: str | None) -> None:
    """The backend should forward the canonical IQM environment variables."""
    captured = _stub_backend_construction(monkeypatch)
    monkeypatch.setenv("IQM_SERVER_URL", "https://canonical.example")
    monkeypatch.setenv("IQM_BASE_URL", "https://legacy.example")
    monkeypatch.setenv("IQM_TOKEN", "environment-token")
    monkeypatch.setenv("IQM_TOKENS_FILE", str(ENVIRONMENT_TOKENS_FILE))
    monkeypatch.setenv("IQM_QC_ID", "environment-qc-id")
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "canonical-qc-alias")
    monkeypatch.setenv("IQM_QC_ALIAS", "legacy-qc-alias")
    environment_token = "environment-token"  # ruff:ignore[hardcoded-password-string]

    IQMBackend(base_url=unset, token=unset, tokens_file=unset, qc_id=unset, qc_alias=unset)

    assert captured["device"] is not None
    assert captured["opened_id"] == iqm_qiskit.IQM_QDMI_DEVICE_ID
    assert captured["session"] == {
        "base_url": "https://canonical.example",
        "token": environment_token,
        "auth_file": ENVIRONMENT_TOKENS_FILE,
        "custom_parameters": {
            CustomSessionParameter.CUSTOM1: "environment-qc-id",
            CustomSessionParameter.CUSTOM2: "canonical-qc-alias",
            CustomSessionParameter.CUSTOM4: None,
        },
        "request_timeout_ms": None,
    }


def test_iqm_backend_supports_legacy_environment_aliases(monkeypatch: pytest.MonkeyPatch) -> None:
    """The former routing variables should remain supported aliases."""
    captured = _stub_backend_construction(monkeypatch)
    monkeypatch.setenv("IQM_SERVER_URL", "")
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "")
    monkeypatch.setenv("IQM_BASE_URL", "https://legacy.example")
    monkeypatch.setenv("IQM_QC_ALIAS", "legacy-qc-alias")

    IQMBackend()

    assert captured["session"]["base_url"] == "https://legacy.example"
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM2] == "legacy-qc-alias"


def test_iqm_backend_prefers_explicit_arguments_over_environment(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Explicit backend arguments should override inherited environment values."""
    captured = _stub_backend_construction(monkeypatch)
    monkeypatch.setenv("IQM_SERVER_URL", "https://canonical.example")
    monkeypatch.setenv("IQM_BASE_URL", "https://legacy.example")
    monkeypatch.setenv("IQM_TOKEN", "environment-token")
    monkeypatch.setenv("IQM_TOKENS_FILE", str(ENVIRONMENT_TOKENS_FILE))
    monkeypatch.setenv("IQM_QC_ID", "environment-qc-id")
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "canonical-qc-alias")
    monkeypatch.setenv("IQM_QC_ALIAS", "legacy-qc-alias")
    explicit_token = "explicit-token"  # ruff:ignore[hardcoded-password-string]

    IQMBackend(
        base_url="https://explicit.example",
        token=explicit_token,
        tokens_file=EXPLICIT_TOKENS_FILE,
        qc_id="explicit-qc-id",
        qc_alias="explicit-qc-alias",
        request_timeout_ms=750,
    )

    assert captured["session"] == {
        "base_url": "https://explicit.example",
        "token": explicit_token,
        "auth_file": EXPLICIT_TOKENS_FILE,
        "request_timeout_ms": 750,
        "custom_parameters": {
            CustomSessionParameter.CUSTOM1: "explicit-qc-id",
            CustomSessionParameter.CUSTOM2: "explicit-qc-alias",
            CustomSessionParameter.CUSTOM4: None,
        },
    }


def test_iqm_backend_uses_configured_registration(monkeypatch: pytest.MonkeyPatch) -> None:
    """The configured device definition takes precedence over the packaged default."""
    captured = _stub_backend_construction(monkeypatch)
    monkeypatch.delenv("IQM_SERVER_URL", raising=False)
    monkeypatch.delenv("IQM_BASE_URL", raising=False)

    IQMBackend()

    assert captured["opened_id"] == iqm_qiskit.IQM_QDMI_DEVICE_ID
    assert captured["session"]["base_url"] is None


@pytest.mark.parametrize(
    ("device_id", "qc_alias"),
    [("iqm.default", "garnet:mock"), ("iqm.garnet.mock", "")],
)
def test_iqm_backend_explicit_selection_ignores_environment(
    monkeypatch: pytest.MonkeyPatch, device_id: str, qc_alias: str
) -> None:
    """A named preset or explicit alias must not inherit another device's ID."""
    captured = _stub_backend_construction(monkeypatch)
    monkeypatch.setenv("IQM_QC_ID", "other-device")
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "other-alias")
    monkeypatch.setenv("IQM_SERVER_URL", "https://other.example")

    IQMBackend(device_id=device_id, qc_id="", qc_alias=qc_alias)

    assert captured["opened_id"] == device_id
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM1] is None
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM2] == (qc_alias or None)
    if device_id != "iqm.default":
        assert captured["session"]["base_url"] is None


def test_iqm_backend_selects_stable_id_by_keyword(monkeypatch: pytest.MonkeyPatch) -> None:
    """Device selection uses the IQM constructor's named stable-ID argument."""
    captured = _stub_backend_construction(monkeypatch)

    backend = IQMBackend(device_id="iqm.emerald.mock")

    assert isinstance(backend, IQMBackend)
    assert captured["opened_id"] == "iqm.emerald.mock"
    assert captured["metadata"]["device_id"] == "iqm.emerald.mock"
    with pytest.raises(ValueError, match="already-open device"):
        IQMBackend(device=captured["device"], qc_alias="garnet")


@pytest.mark.parametrize("unset", [None, ""])
def test_iqm_backend_reuses_open_device_with_unset_overrides(
    monkeypatch: pytest.MonkeyPatch, unset: str | None
) -> None:
    """Empty connection options leave the already-open device in use."""
    captured = _stub_backend_construction(monkeypatch)
    device = Mock()

    IQMBackend(device=device, base_url=unset, token=unset, tokens_file=unset, qc_id=unset, qc_alias=unset)

    assert captured["device"] is device
    assert "opened_id" not in captured


def test_iqm_backend_leaves_empty_environment_values_unset(monkeypatch: pytest.MonkeyPatch) -> None:
    """Empty settings leave manifest values available to the driver."""
    captured = _stub_backend_construction(monkeypatch)
    for name in ("IQM_TOKEN", "IQM_TOKENS_FILE", "IQM_QC_ID", "IQM_QUANTUM_COMPUTER", "IQM_QC_ALIAS"):
        monkeypatch.setenv(name, "")

    IQMBackend()

    assert captured["session"]["token"] is None
    assert captured["session"]["auth_file"] is None
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM1] is None
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM2] is None


@pytest.mark.parametrize(
    ("base_url", "environment_base_url"),
    [
        pytest.param(None, "", id="empty-environment"),
        pytest.param("", None, id="empty-explicit"),
    ],
)
def test_iqm_backend_treats_empty_base_url_as_unset(
    monkeypatch: pytest.MonkeyPatch,
    base_url: str | None,
    environment_base_url: str | None,
) -> None:
    """An empty endpoint should not override the manifest default."""
    captured = _stub_backend_construction(monkeypatch)
    if environment_base_url is None:
        monkeypatch.delenv("IQM_SERVER_URL", raising=False)
    else:
        monkeypatch.setenv("IQM_SERVER_URL", environment_base_url)
    monkeypatch.delenv("IQM_BASE_URL", raising=False)

    IQMBackend(base_url=base_url)

    assert captured["session"]["base_url"] is None


def test_iqm_backend_propagates_disabled_device(monkeypatch: pytest.MonkeyPatch) -> None:
    """A disabled stable ID should not be re-enabled by the packaged fallback."""
    _stub_backend_construction(monkeypatch)

    def disabled_open(_device_id: str, **_session: str | Path | None) -> object:
        msg = "QDMI device ID 'iqm.default' is disabled by configuration"
        raise RuntimeError(msg)

    monkeypatch.setattr(iqm_qiskit, "open_device", disabled_open)

    with pytest.raises(RuntimeError, match="disabled by configuration"):
        IQMBackend()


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


def test_iqm_backend_selects_calibration_before_target_creation(monkeypatch: pytest.MonkeyPatch) -> None:
    """Select the session calibration before constructing the backend target."""
    captured = _stub_backend_construction(monkeypatch)
    calibration_id = "f0fb4be5-e913-4a04-8c94-18d1bd842def"
    IQMBackend(calibration_set_id=calibration_id.upper())
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM4] == calibration_id
    IQMBackend(calibration_set_id=UUID(calibration_id))
    assert captured["session"]["custom_parameters"][CustomSessionParameter.CUSTOM4] == calibration_id


@pytest.mark.parametrize("calibration_id", ["", "../default"])
def test_iqm_backend_rejects_invalid_calibration(monkeypatch: pytest.MonkeyPatch, calibration_id: str) -> None:
    """Reject an invalid selector before opening a device."""
    captured = _stub_backend_construction(monkeypatch)
    with pytest.raises(ValueError, match="UUID"):
        IQMBackend(calibration_set_id=calibration_id)
    assert "opened_id" not in captured


def test_iqm_backend_reports_effective_calibration(monkeypatch: pytest.MonkeyPatch) -> None:
    """Expose the resolved device calibration for cross-process submissions."""
    _stub_backend_construction(monkeypatch)
    backend = IQMBackend()
    device = Mock()
    device.query_custom_property.return_value = "f0fb4be5-e913-4a04-8c94-18d1bd842def"
    monkeypatch.setattr(IQMBackend, "device", property(lambda _: device))
    assert backend.calibration_set_id == "f0fb4be5-e913-4a04-8c94-18d1bd842def"
    device.query_custom_property.assert_called_once_with(CustomProperty.CUSTOM1, str)
    device.query_custom_property.return_value = None
    with pytest.raises(RuntimeError, match="did not report"):
        _ = backend.calibration_set_id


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
