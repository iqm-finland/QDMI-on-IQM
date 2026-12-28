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

"""Native IQM sessions backed by a local HTTP fixture."""

from __future__ import annotations

import json
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from threading import Thread
from typing import TYPE_CHECKING, Any

import pytest

if TYPE_CHECKING:
    from collections.abc import Iterator

    from iqm.qdmi.qiskit import IQMBackend


@pytest.fixture
def offline_submissions() -> list[dict[str, Any]]:
    """Capture payloads received by the local IQM server.

    Returns:
        The submission list populated by the HTTP handler.
    """
    return []


@pytest.fixture
def offline_service(
    monkeypatch: pytest.MonkeyPatch,
    request: pytest.FixtureRequest,
    offline_submissions: list[dict[str, Any]],
) -> Iterator[str]:
    """Configure the default IQM session to use the loopback HTTP service.

    Yields:
        The URL of the local IQM service.
    """
    from typing_extensions import override  # ruff: ignore[import-outside-top-level]

    metadata = json.loads((Path(__file__).parent / "fixtures/initialization.json").read_text())
    variant = getattr(request, "param", None)
    if variant in {"missing_prx", "missing_measure"}:
        gates = ("prx", "prx_12") if variant == "missing_prx" else ("measure",)
        for gate in gates:
            for implementation in metadata[2]["gates"][gate]["implementations"].values():
                implementation["loci"] = [locus for locus in implementation["loci"] if "QB1" not in locus]
    if variant == "extra_operations":
        metadata[2]["gates"]["measure_012"] = metadata[2]["gates"]["measure"]
    if variant == "sparse_line":
        metadata[1][0]["qubits"].append("QB3")
        metadata[1][0]["connectivity"].append(["QB2", "QB3"])
        metadata[2]["qubits"].append("QB3")
        gates = metadata[2]["gates"]
        for name, locus in (("prx", ["QB3"]), ("measure", ["QB3"]), ("cz", ["QB2", "QB3"])):
            gate = gates[name]
            gate["implementations"][gate["default_implementation"]]["loci"].append(locus)
    calibration = metadata[2]["calibration_set_id"]
    selection = calibration if variant == "pinned_calibration" else "default"
    responses = {
        "/api/v1/quantum-computers": metadata[0],
        "/api/v1/quantum-computers/default/artifacts/static-quantum-architectures": metadata[1],
        f"/api/v1/calibration-sets/default/{selection}/dynamic-quantum-architecture": metadata[2],
        f"/api/v1/calibration-sets/default/{calibration}/metrics": metadata[3],
        "/cocos/health": metadata[4],
    }

    if variant == "missing_measure":
        # Garnet subset. QB1 and QB2 share PL-1 and both accept its readout.
        artifacts = "/api/v1/quantum-computers/default/artifacts"
        responses[f"{artifacts}/channel-properties"] = {
            f"{name}__drive.awg": {"fast_feedback_sources": ["PL-1__readout"]} for name in ("QB1", "QB2")
        }
        lines = [{"name": "PL-1", "connections": ["QB1", "QB2"]}]
        responses[f"{artifacts}/chip-design-records"] = [{"content": {"components": {"probe_line": lines}}}]

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            if self.path in responses:
                response = responses[self.path]
            elif self.path.partition("?")[0] == "/api/v1/jobs/offline-job":
                response = {
                    "status": "ready",
                    "timeline": [{"source": "iqm", "status": "created", "timestamp": "2026-01-01T00:00:00Z"}],
                    "compilation": {"calibration_set_id": calibration},
                }
                if variant == "failed_job":
                    response.update(
                        status="failed",
                        errors=[{"message": "Rejected offline credential"}, {"message": "A diagnostic\nmessage"}],
                    )
            elif self.path == "/api/v1/jobs/offline-job/payload":
                response = offline_submissions[-1]
            elif self.path in {
                "/api/v1/jobs/offline-job/artifacts/measurement_counts",
                "/api/v1/jobs/offline-job/artifacts/measurements",
            }:
                submission = offline_submissions[-1]
                response = []
                for circuit in submission["circuits"]:
                    # The service reports one on QB2 and zero on every other site.
                    bits = {
                        inst["args"]["key"]: "1" if inst["locus"] == ["QB2"] else "0"
                        for inst in circuit["instructions"]
                        if inst["name"] == "measure"
                    }
                    if self.path.endswith("/measurements"):
                        response.append({key: [[int(bit)]] * submission["shots"] for key, bit in bits.items()})
                        continue
                    response.append({
                        "measurement_keys": list(bits),
                        "counts": {"".join(bits.values()): submission["shots"]},
                    })
            else:
                self.send_error(500, "Unexpected request")
                return
            body = json.dumps(response).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self) -> None:
            offline_submissions.append(json.loads(self.rfile.read(int(self.headers["Content-Length"]))))
            body = json.dumps({"id": "offline-job"}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        @override
        def log_message(self, format: str, *args: object) -> None:
            pass

    monkeypatch.setenv("no_proxy", "127.0.0.1,localhost")
    with HTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            monkeypatch.setenv("IQM_TOKEN", "offline")
            monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "default")
            monkeypatch.delenv("IQM_TOKENS_FILE", raising=False)
            yield f"http://127.0.0.1:{server.server_port}"
        finally:
            server.shutdown()
            thread.join()


@pytest.fixture
def offline_backend(offline_service: str) -> IQMBackend:
    """Return a Qiskit backend connected to the local IQM service."""
    from iqm.qdmi.qiskit import IQMBackend  # ruff: ignore[import-outside-top-level]

    return IQMBackend.from_device_id("iqm.default", session_parameters={"base_url": offline_service})
