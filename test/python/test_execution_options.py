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

"""IQM run-request option validation and submission tests."""

from __future__ import annotations

import json
from typing import Any

import pytest
from mqt.core.mlir import CompiledProgram, submit_program
from mqt.core.plugins.qiskit import CircuitValidationError
from mqt.core.qdmi import Job
from qiskit.circuit import QuantumCircuit

from iqm.qdmi import job_parameters
from iqm.qdmi.constants import JobParameter, JobProperty, JobResult
from iqm.qdmi.qiskit import IQMBackend


def test_reject_invalid_run_request_options(
    offline_backend: IQMBackend, offline_submissions: list[dict[str, Any]]
) -> None:
    """Reject malformed or reserved fields before creating a device job."""
    for value, error in (
        ([], "JSON object"),
        ({1: "value"}, "keys must be strings"),
        ({"use_timeslot": "true"}, "must be a boolean"),
        (
            {"shots": 2, "circuits": [], "calibration_set_id": "other"},
            "cannot override calibration_set_id, circuits, shots",
        ),
        ({"nested": object()}, "finite JSON"),
        ({"nested": float("nan")}, "finite JSON"),
        ({"heralding_mode": "zeros"}, "may discard shots"),
    ):
        with pytest.raises(CircuitValidationError, match=error):
            offline_backend.run(QuantumCircuit(1), run_request_options=value)
    assert not offline_submissions


def test_omitted_and_empty_run_options() -> None:
    """An explicit empty JSON object occupies the slot; omission leaves it unset."""
    assert job_parameters() == {}
    assert job_parameters(run_request_options={}) == {JobParameter.RUN_REQUEST_OPTIONS: "{}"}


def test_run_request_defaults_and_overrides(
    offline_backend: IQMBackend, offline_submissions: list[dict[str, Any]]
) -> None:
    """Forward one options object per native batch, preserving backend defaults."""
    defaults = {"dd_mode": "enabled", "future_server_field": {"nested": [1, True]}}
    circuit = QuantumCircuit(1, 1)
    circuit.measure(0, 0)
    cases: list[tuple[object, dict[str, Any], object]] = [
        (None, {}, None),
        ({"heralding_mode": "none"}, {}, {"heralding_mode": "none"}),
        (defaults, {"memory": False}, defaults),
        (defaults, {"run_request_options": {"active_reset_cycles": 2}}, {"active_reset_cycles": 2}),
        (defaults, {"run_request_options": None}, None),
        (defaults, {"run_request_options": {}}, {}),
    ]
    for default, overrides, expected in cases:
        offline_backend.set_options(run_request_options=default)
        offline_backend.run([circuit, circuit], shots=10, **overrides)
        assert len(offline_submissions) == 1
        submission = offline_submissions.pop()
        assert len(submission.pop("circuits")) == 2
        assert submission.pop("shots") == 10
        assert submission.pop("calibration_set_id") == offline_backend.calibration_set_id
        assert submission == (expected or {})
        assert offline_backend.options.run_request_options == default
        assert offline_backend.options.memory is True


def test_advanced_run_request_options(offline_backend: IQMBackend, offline_submissions: list[dict[str, Any]]) -> None:
    """Forward the documented compiler options unchanged for a circuit batch."""
    options = {
        "dd_mode": "enabled",
        "dd_strategy": {
            "merge_contiguous_waits": True,
            "skip_leading_wait": True,
            "skip_trailing_wait": True,
            "gate_sequences": [[9, "XYXYYXYX", "asap"], [5, "XYXY", "asap"], [2, "XX", "center"]],
        },
        "active_reset_cycles": 2,
        "max_circuit_duration_over_t2": 1.0,
        "move_gate_validation": "strict",
        "move_gate_frame_tracking": "full",
    }
    circuit = QuantumCircuit(2, 2)
    circuit.h(0)
    circuit.cx(0, 1)
    circuit.measure(0, 0)
    circuit.measure(1, 1)
    compiled = offline_backend.compile(circuit)
    result = offline_backend.run([compiled, compiled], shots=128, run_request_options=options).result()
    (submission,) = offline_submissions
    assert len(submission.pop("circuits")) == 2
    assert submission.pop("shots") == 128
    assert submission.pop("calibration_set_id") == offline_backend.calibration_set_id
    assert submission == options
    assert sum(result.get_counts(0).values()) == 128
    assert sum(result.get_counts(1).values()) == 128


@pytest.mark.parametrize("offline_service", ["pinned_calibration"], indirect=True)
def test_direct_submission_uses_the_selected_calibration(
    offline_service: str, offline_submissions: list[dict[str, Any]], monkeypatch: pytest.MonkeyPatch
) -> None:
    """Reuse an explicitly authenticated, calibrated session for compilation and submission."""
    monkeypatch.setenv("IQM_TOKENS_FILE", "unused.json")
    calibration_set_id = "f0fb4be5-e913-4a04-8c94-18d1bd842def"
    token = "offline"  # ruff:ignore[hardcoded-password-string]
    backend = IQMBackend(base_url=offline_service, token=token, calibration_set_id=calibration_set_id.upper())
    assert backend.calibration_set_id == calibration_set_id

    circuit = QuantumCircuit(1, 1)
    circuit.measure(0, 0)
    compiled = backend.compile(circuit)
    assert isinstance(compiled, CompiledProgram)
    job = submit_program(
        compiled,
        target=backend.device,
        num_shots=7,
        custom_parameters=job_parameters(run_request_options={"active_reset_cycles": 2}),
    )

    assert JobResult.CALIBRATION_SET_ID is JobProperty.CALIBRATION_SET_ID
    assert job.query_custom_property(JobProperty.CALIBRATION_SET_ID, str) == calibration_set_id
    assert job.query_custom_property(JobProperty.TIMELINE, str) is None
    assert job.wait()
    timeline = job.query_custom_property(JobProperty.TIMELINE, str)
    assert timeline is not None
    assert json.loads(timeline) == [{"source": "iqm", "status": "created", "timestamp": "2026-01-01T00:00:00Z"}]
    (submission,) = offline_submissions
    assert submission["calibration_set_id"] == calibration_set_id
    assert submission["active_reset_cycles"] == 2
    assert submission["shots"] == 7
    assert submission["circuits"][0]["instructions"] == json.loads(compiled.payload)["instructions"]


@pytest.mark.parametrize("offline_service", ["failed_job"], indirect=True)
def test_job_metadata_after_retrieval(offline_backend: IQMBackend) -> None:
    """Read compilation metadata and redacted errors from both handles."""
    circuit = QuantumCircuit(1, 1)
    circuit.measure(0, 0)
    job = submit_program(offline_backend.compile(circuit), target=offline_backend.device)
    assert job.query_custom_property(JobProperty.COMPILATION_CALIBRATION_SET_ID, str) is None
    assert job.query_custom_property(JobProperty.ERROR_MESSAGES, str) is None
    assert job.wait()
    assert job.check() == Job.Status.FAILED
    reopened = offline_backend.device.retrieve_job_by_id(job.id)
    assert reopened.query_custom_property(JobProperty.CALIBRATION_SET_ID, str) is None
    for handle in (job, reopened):
        assert handle.query_custom_property(JobProperty.COMPILATION_CALIBRATION_SET_ID, str) == (
            offline_backend.calibration_set_id
        )
        messages = handle.query_custom_property(JobProperty.ERROR_MESSAGES, str)
        assert messages is not None
        assert json.loads(messages) == ["[redacted]", "A diagnostic\nmessage"]
