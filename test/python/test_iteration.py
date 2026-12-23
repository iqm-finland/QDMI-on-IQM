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

"""Exercise Python iteration management and Qiskit attachment with the packaged device."""

from __future__ import annotations

import json
import logging
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from threading import Thread
from typing import TYPE_CHECKING
from unittest.mock import Mock, call

import pytest
from mqt.core.mlir import CompiledProgram, submit_program
from mqt.core.qdmi import Device, Job, ProgramFormat
from qiskit import QuantumCircuit
from typing_extensions import override

from iqm.qdmi import job_parameters
from iqm.qdmi.constants import ProgramFormat as IQMProgramFormat
from iqm.qdmi.iteration import reservation
from iqm.qdmi.qiskit import IQMBackend

if TYPE_CHECKING:
    from collections.abc import Iterator

ITERATION_ID = "12345678-1234-1234-1234-123456789abc"
ITERATIONS = "/api/v1/iterations"
ITERATION = f"{ITERATIONS}/{ITERATION_ID}"
CIRCUIT_JOBS = "/api/v1/jobs/default/circuit"


@pytest.fixture
def iteration_server(monkeypatch: pytest.MonkeyPatch) -> Iterator[tuple[str, list[str]]]:
    """Serve the reservation and device endpoints used by the Python clients.

    Yields:
        The server URL and ordered list of requests.
    """
    requests: list[str] = []
    jobs: dict[str, tuple[str, int]] = {}
    state = "waiting"
    inventory, architecture, calibration, metrics, health = json.loads(
        Path(__file__).with_name("fixtures").joinpath("initialization.json").read_text(encoding="utf-8")
    )

    class Handler(BaseHTTPRequestHandler):
        def _reply(self, status: int, value: object) -> None:
            body = json.dumps(value).encode()
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self) -> None:
            requests.append(f"GET {self.path}")
            if self.path == ITERATION:
                self._reply(200, {"id": ITERATION_ID, "status": state})
            elif self.path == "/api/v1/quantum-computers":
                self._reply(200, inventory)
            elif self.path.endswith("/artifacts/static-quantum-architectures"):
                self._reply(200, architecture)
            elif self.path.endswith("/dynamic-quantum-architecture"):
                self._reply(200, calibration)
            elif self.path.endswith("/metrics"):
                self._reply(200, metrics)
            elif self.path.endswith("/health"):
                self._reply(200, health)
            elif self.path.split("?", 1)[0] in jobs:
                self._reply(200, {"status": "ready"})
            elif self.path.rsplit("/artifacts/", 1)[0] in jobs:
                job_path, artifact = self.path.rsplit("/artifacts/", 1)
                key, shots = jobs[job_path]
                if artifact == "measurement_counts":
                    self._reply(200, [{"measurement_keys": [key], "counts": {"0": shots}}])
                else:
                    self._reply(200, [{key: [[0]] * shots}])
            else:
                self.send_error(404)

        def do_POST(self) -> None:
            nonlocal state
            requests.append(f"POST {self.path}")
            body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
            if self.path == ITERATIONS:
                request = json.loads(body)
                if request["max_duration_seconds"] != 60 or request["idle_timeout_seconds"] != 30:
                    self.send_error(400)
                    return
                self._reply(200, {"id": ITERATION_ID, "status": state})
            elif self.path == f"{ITERATION}/end":
                self._reply(202, {"id": ITERATION_ID, "status": state})
                state = "completed"
            elif self.path.split("?", 1)[0] == CIRCUIT_JOBS:
                payload = json.loads(body)
                if payload.get("dd_mode") != "disabled" or "use_timeslot" in payload:
                    self.send_error(400)
                    return
                job_id = f"job-{len(jobs) + 1}"
                key = payload["circuits"][0]["instructions"][-1]["args"]["key"]
                jobs[f"/api/v1/jobs/{job_id}"] = (key, payload["shots"])
                self._reply(200, {"id": job_id})
            else:
                self.send_error(404)

        @override
        def log_message(self, format: str, *args: object) -> None:
            """Suppress loopback test logs."""

    monkeypatch.setenv("no_proxy", "127.0.0.1,localhost")
    monkeypatch.delenv("IQM_TOKEN", raising=False)
    monkeypatch.delenv("IQM_TOKENS_FILE", raising=False)
    with HTTPServer(("127.0.0.1", 0), Handler) as server:
        worker = Thread(target=server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True)
        worker.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}", requests
        finally:
            server.shutdown()
            worker.join()


def test_reserved_runs_and_primitives(iteration_server: tuple[str, list[str]]) -> None:
    """Exercise creation, per-job attachment and graceful end through the installed device."""
    base_url, requests = iteration_server
    backend = IQMBackend(base_url=base_url, backend="default")
    backend.set_options(run_request_options={"dd_mode": "disabled"})
    circuit = QuantumCircuit(1)
    circuit.measure_all()
    requests.clear()
    with backend.reservation(max_duration_seconds=60, idle_timeout_seconds=30) as reserved:
        assert requests == [f"POST {ITERATIONS}"]
        assert reserved.device is backend.device
        assert reserved.options.reservation_id == ITERATION_ID
        assert reserved.run(circuit, shots=2).result().get_counts() == {"0": 2}
        assert reserved.sampler().run([circuit], shots=3).result()[0].data["meas"].get_counts() == {"0": 3}
        assert backend.run(circuit, shots=1).result().get_counts() == {"0": 1}
        compiled = backend.compile(circuit)
        assert isinstance(compiled, CompiledProgram)
        job = submit_program(
            compiled,
            target=backend.device,
            num_shots=1,
            reservation_id=ITERATION_ID,
            custom_parameters=job_parameters(run_request_options={"dd_mode": "disabled", "use_timeslot": True}),
        )
        assert job.reservation_id == ITERATION_ID
        assert job.wait()

    attached = f"POST {CIRCUIT_JOBS}?iteration_id={ITERATION_ID}"
    assert [request for request in requests if request.startswith(f"POST {CIRCUIT_JOBS}")] == [
        attached,
        attached,
        f"POST {CIRCUIT_JOBS}",
        f"{attached}&use_timeslot=true",
    ]
    assert requests.count(f"POST {ITERATION}/end") == 1
    assert requests[-3:] == [f"GET {ITERATION}", f"POST {ITERATION}/end", f"GET {ITERATION}"]
    assert backend.options.reservation_id is None


def test_invalid_reservation_id(offline_backend: IQMBackend, offline_submissions: list[dict[str, object]]) -> None:
    """Reject a malformed IQM reservation UUID before circuit submission."""
    with pytest.raises(ValueError, match="reservation ID"):
        offline_backend.device.submit_job("{}", ProgramFormat.IQM_JSON, num_shots=1, reservation_id="invalid")
    assert not offline_submissions


def test_bare_device_reservation(caplog: pytest.LogCaptureFixture) -> None:
    """The MQT context creates, cancels and waits on the same job."""
    device = Mock(spec=Device)
    job = device.submit_job.return_value
    job.id = "retrieval-only"
    job.reservation_id = ITERATION_ID
    job.check.side_effect = [Job.Status.RUNNING, Job.Status.CANCELED]
    caplog.set_level(logging.INFO, logger="iqm.qdmi.iteration")
    with reservation(device, max_duration_seconds=60) as reservation_id:
        assert ITERATION_ID in caplog.text
        assert reservation_id == ITERATION_ID
        assert not job.method_calls
    device.submit_job.assert_called_once_with(json.dumps({"max_duration_seconds": 60}), IQMProgramFormat.RESERVATION)
    assert job.method_calls == [call.check(), call.cancel(), call.wait(300), call.check()]


def test_recovered_reservation(iteration_server: tuple[str, list[str]]) -> None:
    """A second session can end a reservation without the owner ending it again."""
    base_url, requests = iteration_server
    owner = IQMBackend(base_url=base_url, backend="default")
    recovery = IQMBackend(base_url=base_url, backend="default")
    with reservation(owner.device, max_duration_seconds=60, idle_timeout_seconds=30) as reservation_id:
        job = recovery.device.retrieve_job_by_id(reservation_id)
        assert job.reservation_id == reservation_id
        assert job.program_format == IQMProgramFormat.RESERVATION
        assert job.check() == Job.Status.QUEUED
        job.cancel()
        assert job.wait(300)
        assert job.check() == Job.Status.DONE
    assert requests.count(f"POST {ITERATION}/end") == 1


@pytest.mark.parametrize(("completed", "error"), [(False, TimeoutError), (True, RuntimeError)])
def test_cleanup_failure_keeps_id(*, completed: bool, error: type[Exception]) -> None:
    """Expose the reservation UUID on a timeout or failed terminal state."""
    device = Mock(spec=Device)
    job = device.submit_job.return_value
    job.reservation_id = ITERATION_ID
    job.wait.return_value = completed
    job.check.side_effect = [Job.Status.RUNNING, Job.Status.FAILED]
    with pytest.raises(error, match=ITERATION_ID), reservation(device, max_duration_seconds=60):
        pass


@pytest.mark.parametrize(
    ("cleanup_error", "detail"),
    [(RuntimeError("end refused"), "end refused"), (KeyboardInterrupt(), "KeyboardInterrupt")],
)
def test_failed_cleanup_preserves_workload_error(cleanup_error: BaseException, detail: str) -> None:
    """Keep the original error if waiting for graceful end fails or is interrupted."""
    device = Mock(spec=Device)
    job = device.submit_job.return_value
    job.reservation_id = ITERATION_ID
    job.check.return_value = Job.Status.RUNNING
    job.wait.side_effect = cleanup_error
    workload_error = ValueError("workload failed")
    with pytest.raises(ValueError, match="workload failed") as error, reservation(device, max_duration_seconds=60):
        Mock(side_effect=workload_error)()
    assert error.value is workload_error
    assert error.value.__notes__ == [f"Ending IQM reservation {ITERATION_ID}: {detail}"]
