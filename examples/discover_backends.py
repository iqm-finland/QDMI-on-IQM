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
# requires-python = ">=3.11.5"
# dependencies = [
#   "iqm-qdmi",
#   "mqt-core @ git+https://github.com/munich-quantum-toolkit/core.git@0a281afb65902a5fd9d93759329d48d945a525d8",
#   "requests>=2.31",
# ]
# [tool.uv.sources]
# iqm-qdmi = { path = ".." }
# ///

"""Discover IQM quantum computers and select the largest with enough qubits.

The IQM Server lists the available computers. QDMI reports their properties
without submitting jobs. Use --backend sim to try DDSIM offline.
"""

from __future__ import annotations

import argparse
import ipaddress
import json
import logging
import os
import sys
from pathlib import Path
from statistics import fmean
from typing import TYPE_CHECKING
from urllib.parse import SplitResult, urlsplit

import requests
from mqt.core import ddsim

from iqm.qdmi import open_device

if TYPE_CHECKING:
    from collections.abc import Callable

    from mqt.core.qdmi import Device

log = logging.getLogger(__name__)

_REQUEST_TIMEOUT = 30


class InvalidServerResponseError(TypeError):
    """The IQM Server returned an unexpected inventory format."""


class _PreserveAuthorizationHeader(requests.auth.AuthBase):
    """Keep Requests from replacing the IQM credentials with netrc credentials."""

    def __call__(self, request: requests.PreparedRequest) -> requests.PreparedRequest:
        return request


def resolve_base_url(base_url: str | None) -> SplitResult:
    """Resolve and validate the endpoint before logging it or sending credentials.

    Returns:
        The explicit URL, environment URL, or Resonance endpoint.

    Raises:
        ValueError: If the URL is malformed or contains credentials, a query, or a fragment.
    """
    if base_url is None:
        base_url = os.getenv("IQM_SERVER_URL") or os.getenv("IQM_BASE_URL") or "https://resonance.iqm.tech"
    if "\\" in base_url or not base_url.isprintable() or any(char.isspace() for char in base_url):
        msg = "The server URL must be a valid HTTP or HTTPS URL."
        raise ValueError(msg)
    try:
        server = urlsplit(base_url.rstrip("/"))
        port = server.port
    except ValueError as exc:
        msg = "The server URL must be a valid HTTP or HTTPS URL."
        raise ValueError(msg) from exc
    if server.scheme not in {"http", "https"} or not server.hostname:
        msg = "The server URL must include an HTTP or HTTPS scheme and a hostname."
        raise ValueError(msg)
    if port == 0:
        msg = "The server URL must use a valid port."
        raise ValueError(msg)
    if server.username is not None:
        msg = "Credentials in server URLs are not supported. Use --token or --tokens-file."
        raise ValueError(msg)
    if "?" in base_url or "#" in base_url:
        msg = "The server URL must not include a query or fragment."
        raise ValueError(msg)
    return server


def resolve_credentials(token: str | None, tokens_file: str | None) -> tuple[str | None, str | None]:
    """Resolve the same authentication source for inventory and device queries.

    Returns:
        A token or tokens-file path, with the other source unset.

    Raises:
        ValueError: If a supplied option is empty or both sources are configured.
    """
    if "" in {token, tokens_file}:
        msg = "Authentication options must not be empty."
        raise ValueError(msg)
    if token is None and tokens_file is None:
        token, tokens_file = os.getenv("IQM_TOKEN"), os.getenv("IQM_TOKENS_FILE")
        if not token and not tokens_file and "" in {token, tokens_file}:
            msg = "IQM_TOKEN and IQM_TOKENS_FILE must not be empty when used."
            raise ValueError(msg)
    if token and tokens_file:
        msg = "Provide only one of --token/$IQM_TOKEN or --tokens-file/$IQM_TOKENS_FILE."
        raise ValueError(msg)
    return token or None, tokens_file or None


def _ca_bundle() -> str | None:
    """Return the CA bundle used by the native IQM client, if configured."""
    if bundle := os.getenv("CURL_CA_BUNDLE") or os.getenv("SSL_CERT_FILE"):
        return bundle
    if sys.platform.startswith("linux"):
        for path in (
            "/etc/ssl/certs/ca-certificates.crt",
            "/etc/pki/tls/certs/ca-bundle.crt",
            "/etc/ssl/ca-bundle.pem",
            "/etc/ssl/cert.pem",
        ):
            if Path(path).is_file():
                return path
    return None


def list_quantum_computers(server: SplitResult, bearer_token: str | None) -> list[tuple[str, str]]:
    """Fetch quantum computer IDs and aliases in IQM Server order.

    Returns:
        Pairs of ID and alias.

    Raises:
        InvalidServerResponseError: If the server omits the inventory array.
        ValueError: If transport is unsafe or an inventory entry is invalid.
    """
    hostname = server.hostname or ""
    try:
        loopback = ipaddress.ip_address(hostname).is_loopback
    except ValueError:
        loopback = hostname == "localhost"
    local_http = server.scheme == "http" and loopback
    if bearer_token and (not bearer_token.isascii() or not bearer_token.isprintable() or " " in bearer_token):
        msg = "The bearer token must contain only visible ASCII characters."
        raise ValueError(msg)
    if bearer_token and server.scheme == "http":
        if not loopback:
            msg = "Bearer tokens require HTTPS (HTTP is allowed for loopback URLs only)."
            raise ValueError(msg)
        if any(value for name, value in os.environ.items() if name.lower() in {"http_proxy", "all_proxy"}):
            msg = "Bearer tokens with loopback HTTP are not supported when HTTP_PROXY or ALL_PROXY is set."
            raise ValueError(msg)

    with requests.Session() as session:
        session.trust_env = not local_http
        response = session.get(
            f"{server.geturl()}/api/v1/quantum-computers",
            headers={"Authorization": f"Bearer {bearer_token}"} if bearer_token else {},
            timeout=_REQUEST_TIMEOUT,
            auth=_PreserveAuthorizationHeader(),
            allow_redirects=False,
            verify=_ca_bundle(),
        )
    if 300 <= response.status_code < 400:
        msg = "Redirects are not supported for the server inventory."
        raise ValueError(msg)
    response.raise_for_status()
    data = response.json()
    computers = data.get("quantum_computers") if isinstance(data, dict) else None
    if not isinstance(computers, list):
        msg = "Expected a quantum_computers array in the IQM Server response."
        raise InvalidServerResponseError(msg)
    inventory = []
    for qc in computers:
        if not isinstance(qc, dict) or not all(
            isinstance(qc.get(key), str) and qc[key] and "\0" not in qc[key] for key in ("id", "alias")
        ):
            msg = "Expected every quantum computer to have nonempty string ID and alias values."
            raise ValueError(msg)
        log.info("id=%r alias=%r display_name=%r", qc["id"], qc["alias"], qc.get("display_name"))
        inventory.append((qc["id"], qc["alias"]))
    return inventory


def calibration_summary(device: Device) -> str:
    """Summarize two-qubit gate fidelity from the device's public `Operation` API, if available.

    Returns:
        A short human-readable calibration-quality summary.
    """
    for op in device.operations():
        site_pairs = op.site_pairs()
        if not site_pairs:
            continue
        fidelities = [fidelity for pair in site_pairs if (fidelity := op.fidelity(sites=pair)) is not None]
        if fidelities:
            return f"{op.name()!r} mean 2-qubit fidelity {fmean(fidelities):.4f} over {len(fidelities)} pair(s)"
    return "no two-qubit gate fidelity exposed by the device"


def coherence_summary(device: Device) -> str:
    """Summarize per-site T1/T2 coherence times from the device's public `Site` API, if available.

    Returns:
        A short human-readable coherence-time summary.
    """
    sites = device.regular_sites()
    t1_values = [t1 for site in sites if (t1 := site.t1()) is not None]
    t2_values = [t2 for site in sites if (t2 := site.t2()) is not None]
    if not t1_values and not t2_values:
        return "no T1/T2 data exposed by the device"
    unit = device.duration_unit() or "device time units"
    parts = []
    if t1_values:
        parts.append(f"mean T1 {fmean(t1_values):.1f} {unit}")
    if t2_values:
        parts.append(f"mean T2 {fmean(t2_values):.1f} {unit}")
    return ", ".join(parts)


def _report(device: Device, label: str, query: Callable[[Device], object]) -> None:
    """Report one optional property without affecting backend selection."""
    try:
        value = query(device)
    except (RuntimeError, ValueError):
        value = None
    log.info("  %s: %s", label, value if value is not None else "unavailable")


def run_simulator(min_qubits: int) -> None:
    """Select local DDSIM if it meets the constraint, without contacting IQM."""
    device = ddsim.open_device()
    qubits = device.qubits_num()
    if qubits < min_qubits:
        sys.exit(f"Simulator exposes {qubits} qubits, fewer than --min-qubits={min_qubits}.")
    log.info("Selected backend: %r | %d qubits", device.name(), qubits)


def run_discovery(*, base_url: str | None, token: str | None, tokens_file: str | None, min_qubits: int) -> None:
    """Select the largest accessible quantum computer, keeping the first in a tie.

    Raises:
        ValueError: If credentials or the inventory are invalid.
    """
    server = resolve_base_url(base_url)
    token, tokens_file = resolve_credentials(token, tokens_file)
    bearer_token = token
    if tokens_file:
        data = json.loads(Path(tokens_file).read_text(encoding="utf-8"))
        bearer_token = data.get("access_token") if isinstance(data, dict) else None
        if not isinstance(bearer_token, str) or not bearer_token:
            msg = "The tokens file must contain a nonempty string access_token."
            raise ValueError(msg)
    inventory = list_quantum_computers(server, bearer_token)
    if not inventory:
        sys.exit("No quantum computers reported by the IQM Server.")

    best: tuple[str, int] | None = None
    for backend, alias in inventory:
        try:
            device = open_device(
                backend=backend,
                base_url=server.geturl(),
                token=token,
                tokens_file=tokens_file,
                request_timeout_ms=_REQUEST_TIMEOUT * 1000,
            )
            qubits = device.qubits_num()
        except (RuntimeError, ValueError) as exc:
            log.warning("Skipping %r: failed to query qubits (%s).", alias, type(exc).__name__)
            continue
        if best is None or qubits > best[1]:
            best = alias, qubits
        log.info("%r: %d qubits", alias, qubits)
        _report(device, "Status", lambda d: d.status().name)
        _report(device, "Fully connected", lambda d: d.is_fully_connected())
        _report(device, "Gate fidelity", calibration_summary)
        _report(device, "Coherence", coherence_summary)

    if best is None:
        sys.exit(f"Could not query properties for any of {len(inventory)} quantum computers.")
    alias, qubits = best
    if qubits < min_qubits:
        sys.exit(f"No discovered quantum computer meets --min-qubits={min_qubits} (largest available: {qubits}).")
    log.info("Selected %r: %d qubits", alias, qubits)


def main() -> None:
    """Discover available IQM quantum computers and select one matching a qubit-count constraint."""
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s [%(levelname)s] %(message)s",
        datefmt="%Y-%m-%dT%H:%M:%S",
    )

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=("iqm", "sim"), default="iqm")
    parser.add_argument("--min-qubits", type=int, default=5)
    parser.add_argument("--base-url", default=None, help="Defaults to $IQM_SERVER_URL, $IQM_BASE_URL, or Resonance.")
    parser.add_argument(
        "--token", default=None, help="Defaults to $IQM_TOKEN; command-line tokens may appear in process listings."
    )
    parser.add_argument("--tokens-file", default=None, help="Defaults to $IQM_TOKENS_FILE.")
    args = parser.parse_args()
    if args.min_qubits < 1:
        parser.error("--min-qubits must be positive.")

    log.info("Starting backend discovery example (backend=%s, min_qubits=%d)", args.backend, args.min_qubits)

    if args.backend == "sim":
        run_simulator(args.min_qubits)
        return

    try:
        run_discovery(
            base_url=args.base_url,
            token=args.token,
            tokens_file=args.tokens_file,
            min_qubits=args.min_qubits,
        )
    except (requests.RequestException, OSError, UnicodeError, json.JSONDecodeError) as exc:
        sys.exit(f"Discovery failed ({type(exc).__name__}). Check the server URL and authentication settings.")
    except (InvalidServerResponseError, ValueError) as exc:
        sys.exit(f"Discovery failed: {exc}")


if __name__ == "__main__":
    main()
