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

"""Regression tests for the discovery example."""

from __future__ import annotations

import importlib
import json
import logging
import sys
from pathlib import Path
from typing import TYPE_CHECKING
from unittest.mock import Mock

import pytest
import requests
from mqt.core.qdmi import Device, builtin_driver

from iqm.qdmi import IQM_QDMI_DEVICE_ID

if TYPE_CHECKING:
    from types import ModuleType

EXAMPLE_VALUE = "example-token"


@pytest.fixture
def discovery(monkeypatch: pytest.MonkeyPatch) -> ModuleType:
    """Return the example with isolated credentials and proxy settings."""
    for name in (
        "IQM_TOKEN",
        "IQM_TOKENS_FILE",
        "IQM_SERVER_URL",
        "IQM_BASE_URL",
        "HTTP_PROXY",
        "http_proxy",
        "all_proxy",
        "ALL_PROXY",
    ):
        monkeypatch.delenv(name, raising=False)
    monkeypatch.syspath_prepend(str(Path(__file__).resolve().parents[2] / "examples"))
    return importlib.import_module("discover_backends")


@pytest.fixture
def send(monkeypatch: pytest.MonkeyPatch) -> Mock:
    """Return a mock that captures prepared requests before they reach the network."""
    response = Mock(status_code=200)
    response.json.return_value = {"quantum_computers": [{"id": "qc-1", "alias": "QC 1"}]}
    send = Mock(return_value=response)
    monkeypatch.setattr(requests.Session, "send", send)
    return send


def test_base_url_precedence(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch) -> None:
    """The discovery URL follows the IQM backend's environment precedence."""
    assert discovery.resolve_base_url(None).geturl() == "https://resonance.iqm.tech"
    monkeypatch.setenv("IQM_BASE_URL", "https://alias.example")
    assert discovery.resolve_base_url(None).geturl() == "https://alias.example"
    monkeypatch.setenv("IQM_SERVER_URL", "https://server.example")
    assert discovery.resolve_base_url(None).geturl() == "https://server.example"
    assert discovery.resolve_base_url("https://explicit.example").geturl() == "https://explicit.example"


def test_empty_explicit_base_url_is_rejected(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch) -> None:
    """Do not route credentials to a fallback server when --base-url is empty."""
    monkeypatch.setenv("IQM_SERVER_URL", "https://server.example")
    with pytest.raises(ValueError, match="HTTP or HTTPS scheme and a hostname"):
        discovery.resolve_base_url("")


def test_credentials(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch) -> None:
    """Resolve one authentication source and reject conflicting sources."""
    assert discovery.resolve_credentials(None, None) == (None, None)
    monkeypatch.setenv("IQM_TOKEN", "environment-token")
    assert discovery.resolve_credentials(None, None) == ("environment-token", None)
    assert discovery.resolve_credentials("explicit-token", None) == ("explicit-token", None)
    monkeypatch.setenv("IQM_TOKENS_FILE", "tokens.json")
    assert discovery.resolve_credentials("explicit-token", None) == ("explicit-token", None)
    assert discovery.resolve_credentials(None, "explicit.json") == (None, "explicit.json")
    with pytest.raises(ValueError, match="Provide only one"):
        discovery.resolve_credentials("explicit-token", "explicit.json")
    with pytest.raises(ValueError, match="Provide only one"):
        discovery.resolve_credentials(None, None)
    monkeypatch.delenv("IQM_TOKEN")
    assert discovery.resolve_credentials(None, None) == (None, "tokens.json")


@pytest.mark.parametrize(
    ("token", "tokens_file"),
    [("", None), (None, "")],
)
def test_empty_explicit_credentials_are_rejected(
    discovery: ModuleType, token: str | None, tokens_file: str | None
) -> None:
    """Do not silently fall back to environment credentials for empty options."""
    with pytest.raises(ValueError, match="Authentication options must not be empty"):
        discovery.resolve_credentials(token, tokens_file)


@pytest.mark.parametrize("name", ["IQM_TOKEN", "IQM_TOKENS_FILE"])
def test_empty_environment_credentials_are_rejected(
    discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, name: str
) -> None:
    """Reject empty environment credentials instead of treating them as unset."""
    monkeypatch.setenv(name, "")
    with pytest.raises(ValueError, match="must not be empty"):
        discovery.resolve_credentials(None, None)


@pytest.mark.parametrize(
    "payload",
    [
        {},
        {"quantum_computers": {}},
        {"quantum_computers": [None]},
        {"quantum_computers": [{"id": "", "alias": "a"}]},
        {"quantum_computers": [{"id": "id\0suffix", "alias": "a"}]},
        {"quantum_computers": [{"id": "qc-1"}]},
        {"quantum_computers": [{"id": "qc-1", "alias": ""}]},
        {"quantum_computers": [{"id": "qc-1", "alias": 1}]},
    ],
)
def test_inventory_validation(discovery: ModuleType, send: Mock, payload: object) -> None:
    """Reject malformed inventories instead of selecting an unintended computer."""
    send.return_value.json.return_value = payload
    with pytest.raises((discovery.InvalidServerResponseError, ValueError), match="Expected"):
        discovery.list_quantum_computers(discovery.resolve_base_url(None), None)


def test_inventory_uses_driver_ca_bundle(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, send: Mock) -> None:
    """Use the native driver's CA bundle precedence."""
    server = discovery.resolve_base_url(None)
    monkeypatch.delenv("CURL_CA_BUNDLE", raising=False)
    monkeypatch.setenv("SSL_CERT_FILE", "private-ca.pem")
    monkeypatch.setenv("REQUESTS_CA_BUNDLE", "requests-ca.pem")
    discovery.list_quantum_computers(server, None)
    assert send.call_args.kwargs["verify"] == "private-ca.pem"
    monkeypatch.setenv("CURL_CA_BUNDLE", "curl-ca.pem")
    discovery.list_quantum_computers(server, None)
    assert send.call_args.kwargs["verify"] == "curl-ca.pem"
    monkeypatch.delenv("CURL_CA_BUNDLE")
    monkeypatch.delenv("SSL_CERT_FILE")
    monkeypatch.setattr(discovery.sys, "platform", "linux")
    monkeypatch.setattr(
        Path, "is_file", lambda self: self.as_posix() in {"/etc/ssl/cert.pem", "/etc/ssl/ca-bundle.pem"}
    )
    discovery.list_quantum_computers(server, None)
    assert send.call_args.kwargs["verify"] == "/etc/ssl/ca-bundle.pem"


def test_inventory_request(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, tmp_path: Path, send: Mock) -> None:
    """Check authentication, timeout, proxy support, redirects and response handling."""
    netrc = tmp_path / "netrc"
    netrc.write_text("machine server.example login user password netrc-token\n", encoding="utf-8")
    monkeypatch.setenv("NETRC", str(netrc))
    monkeypatch.delenv("https_proxy", raising=False)
    monkeypatch.delenv("no_proxy", raising=False)
    monkeypatch.setenv("HTTPS_PROXY", "http://proxy.example:8080")
    monkeypatch.setenv("NO_PROXY", "")
    server = discovery.resolve_base_url("https://server.example/prefix/")
    assert discovery.list_quantum_computers(server, EXAMPLE_VALUE) == [("qc-1", "QC 1")]
    send.assert_called_once()
    request = send.call_args.args[0]
    assert request.url == "https://server.example/prefix/api/v1/quantum-computers"
    assert request.headers["Authorization"] == "Bearer example-token"
    assert send.call_args.kwargs["timeout"] == 30
    assert send.call_args.kwargs["allow_redirects"] is False
    assert send.call_args.kwargs["proxies"]["https"] == "http://proxy.example:8080"
    send.return_value.raise_for_status.assert_called_once_with()
    send.return_value.raise_for_status.side_effect = requests.HTTPError("Unauthorized")
    with pytest.raises(requests.HTTPError):
        discovery.list_quantum_computers(server, None)
    assert "Authorization" not in send.call_args.args[0].headers


@pytest.mark.parametrize("offline_service", ["sparse_line"], indirect=True)
def test_offline_discovery(
    discovery: ModuleType, offline_service: str, monkeypatch: pytest.MonkeyPatch, caplog: pytest.LogCaptureFixture
) -> None:
    """Select by server ID through the installed driver, ignoring the environment selector."""
    monkeypatch.setenv("IQM_QUANTUM_COMPUTER", "missing")
    caplog.set_level(logging.INFO)
    discovery.run_discovery(base_url=offline_service, token=EXAMPLE_VALUE, tokens_file=None, min_qubits=3)
    assert "Selected 'default': 3 qubits" in caplog.text
    assert "Fully connected: False" in caplog.text
    assert "mean 2-qubit fidelity 0.9700" in caplog.text
    assert "mean T1" in caplog.text


@pytest.mark.parametrize("min_qubits", [10, 11])
def test_selection_and_failed_properties(
    discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, caplog: pytest.LogCaptureFixture, min_qubits: int
) -> None:
    """Use explicit IDs, skip failed counts and keep stable ties despite missing optional properties."""
    inventory = [(f"id-{name}", name) for name in ("broken", "small", "large", "tied")]
    monkeypatch.setattr(discovery, "list_quantum_computers", Mock(return_value=inventory))
    broken = Mock(spec=Device)
    broken.qubits_num.side_effect = RuntimeError("Property unavailable")
    devices = [broken]
    for size in (6, 10, 10):
        device = Mock(spec=Device)
        device.qubits_num.return_value = size
        device.status.return_value = Device.Status.BUSY
        device.is_fully_connected.return_value = False
        device.operations.return_value = []
        device.regular_sites.return_value = []
        devices.append(device)
    devices[2].status.side_effect = RuntimeError(EXAMPLE_VALUE)
    devices[2].operations.side_effect = ValueError(EXAMPLE_VALUE)
    opened = Mock(side_effect=devices)
    monkeypatch.setattr(builtin_driver, "open_device", opened)
    caplog.set_level(logging.INFO)
    if min_qubits == 10:
        discovery.run_discovery(base_url=None, token=EXAMPLE_VALUE, tokens_file=None, min_qubits=min_qubits)
        assert "Selected 'large': 10 qubits" in caplog.text
        assert "Selected 'tied'" not in caplog.text
    else:
        with pytest.raises(SystemExit, match="largest available: 10"):
            discovery.run_discovery(base_url=None, token=EXAMPLE_VALUE, tokens_file=None, min_qubits=min_qubits)
    assert "Skipping 'broken'" in caplog.text
    assert "Status: unavailable" in caplog.text
    assert "Gate fidelity: unavailable" in caplog.text
    assert EXAMPLE_VALUE not in caplog.text
    devices[2].regular_sites.assert_called_once_with()
    assert [call.kwargs["backend"] for call in opened.call_args_list] == [backend for backend, _ in inventory]
    for call in opened.call_args_list:
        assert call.args == (IQM_QDMI_DEVICE_ID,)
        assert call.kwargs["token"] == EXAMPLE_VALUE
        assert call.kwargs["auth_file"] is None
        assert call.kwargs["request_timeout_ms"] == 30000


def test_tokens_file(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    """Read the listing token and pass the same file to the native device session."""
    tokens_file = tmp_path / "tokens.json"
    tokens_file.write_text(json.dumps({"access_token": EXAMPLE_VALUE}), encoding="utf-8")
    listing = Mock(return_value=[("qc-1", "QC 1")])
    monkeypatch.setattr(discovery, "list_quantum_computers", listing)
    opened = Mock(side_effect=RuntimeError("Cannot open device"))
    monkeypatch.setattr(builtin_driver, "open_device", opened)
    with pytest.raises(SystemExit, match="Could not query properties for any of 1 quantum computers"):
        discovery.run_discovery(
            base_url="https://server.example", token=None, tokens_file=str(tokens_file), min_qubits=5
        )
    listing.assert_called_once_with(discovery.resolve_base_url("https://server.example"), EXAMPLE_VALUE)
    assert opened.call_args.kwargs["auth_file"] == str(tokens_file)
    assert opened.call_args.kwargs["token"] is None
    tokens_file.write_text(json.dumps({"access_token": 123}), encoding="utf-8")
    with pytest.raises(ValueError, match="nonempty string access_token"):
        discovery.run_discovery(base_url=None, token=None, tokens_file=str(tokens_file), min_qubits=5)
    assert listing.call_count == 1


def test_empty_inventory(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch) -> None:
    """Report an empty server inventory before opening devices."""
    monkeypatch.setattr(discovery, "list_quantum_computers", Mock(return_value=[]))
    opened = Mock()
    monkeypatch.setattr(builtin_driver, "open_device", opened)
    with pytest.raises(SystemExit, match="No quantum computers reported"):
        discovery.run_discovery(base_url=None, token=None, tokens_file=None, min_qubits=5)
    opened.assert_not_called()


def test_calibration_summaries(discovery: ModuleType) -> None:
    """Average only available calibration metrics and preserve missing data."""
    device = Mock(spec=Device)
    operation = Mock(spec=Device.Operation)
    operation.name.return_value = "cz"
    operation.site_pairs.return_value = [(1, 2), (2, 3), (3, 4)]
    operation.fidelity.side_effect = [0.9, None, 1.0]
    device.operations.return_value = [operation]
    assert discovery.calibration_summary(device) == "'cz' mean 2-qubit fidelity 0.9500 over 2 pair(s)"
    device.operations.return_value = []
    assert discovery.calibration_summary(device) == "no two-qubit gate fidelity exposed by the device"
    sites = [Mock(spec=Device.Site), Mock(spec=Device.Site)]
    sites[0].t1.return_value, sites[0].t2.return_value = 100, None
    sites[1].t1.return_value, sites[1].t2.return_value = None, 80
    device.regular_sites.return_value = sites
    device.duration_unit.return_value = "us"
    assert discovery.coherence_summary(device) == "mean T1 100.0 us, mean T2 80.0 us"
    device.regular_sites.return_value = []
    assert discovery.coherence_summary(device) == "no T1/T2 data exposed by the device"


def test_simulator(discovery: ModuleType, caplog: pytest.LogCaptureFixture) -> None:
    """Open real DDSIM directly without contacting the inventory endpoint."""
    caplog.set_level(logging.INFO)
    discovery.run_simulator(5)
    assert "Selected backend: 'MQT Core DDSIM QDMI Device'" in caplog.text
    with pytest.raises(SystemExit, match="fewer than"):
        discovery.run_simulator(sys.maxsize)


@pytest.mark.parametrize("min_qubits", ["0", "-1"])
def test_positive_minimum(
    discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str], min_qubits: str
) -> None:
    """Reject nonpositive constraints before opening a backend."""
    monkeypatch.setattr(sys, "argv", ["discover_backends.py", "--min-qubits", min_qubits])
    with pytest.raises(SystemExit) as exc_info:
        discovery.main()
    assert exc_info.value.code == 2
    assert "--min-qubits must be positive" in capsys.readouterr().err


def test_http_error_redacts_credentials(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, send: Mock) -> None:
    """Do not expose exception text containing authentication data."""
    monkeypatch.setenv("IQM_TOKEN", EXAMPLE_VALUE)
    monkeypatch.setattr(sys, "argv", ["discover_backends.py"])
    send.side_effect = requests.HTTPError(EXAMPLE_VALUE)
    with pytest.raises(SystemExit, match="Check the server URL") as exc_info:
        discovery.main()
    assert EXAMPLE_VALUE not in str(exc_info.value)


@pytest.mark.parametrize(
    ("base_url", "message"),
    [
        ("https://alice:password@example.com", "Credentials"),
        ("http://alice:password@example.com", "Credentials"),
        ("https://@example.com", "Credentials"),
        ("https://:password@example.com", "Credentials"),
        ("example.com", "scheme and a hostname"),
        ("ftp://example.com", "scheme and a hostname"),
        ("https://example.com:abc", "valid HTTP or HTTPS URL"),
        ("https://example.com:0", "valid port"),
        ("https://example.com:65536", "valid HTTP or HTTPS URL"),
        ("https://example.com/path with spaces", "valid HTTP or HTTPS URL"),
        (" https://example.com", "valid HTTP or HTTPS URL"),
        ("https://example.com\tpath", "valid HTTP or HTTPS URL"),
        ("https://example.com\npath", "valid HTTP or HTTPS URL"),
        ("https://example.com\x7fpath", "valid HTTP or HTTPS URL"),
        (r"https:\\example.com", "valid HTTP or HTTPS URL"),
        ("https://example.com?token=secret", "query or fragment"),
        ("https://example.com?", "query or fragment"),
        ("https://example.com#fragment", "query or fragment"),
        ("https://example.com#", "query or fragment"),
    ],
)
def test_invalid_endpoints(
    discovery: ModuleType, send: Mock, caplog: pytest.LogCaptureFixture, base_url: str, message: str
) -> None:
    """Reject malformed endpoints before logging or sending requests."""
    caplog.set_level(logging.INFO)
    with pytest.raises(ValueError, match=message) as exc_info:
        discovery.run_discovery(base_url=base_url, token=EXAMPLE_VALUE, tokens_file=None, min_qubits=5)
    send.assert_not_called()
    for secret in ("alice", "password", "secret", EXAMPLE_VALUE):
        assert secret not in caplog.text + str(exc_info.value)


def test_escaped_inventory(discovery: ModuleType, send: Mock, caplog: pytest.LogCaptureFixture) -> None:
    """Keep control characters in server-provided names out of log records."""
    send.return_value.json.return_value = {
        "quantum_computers": [{"id": "id\nforged", "alias": "alias\nforged", "display_name": "name\nforged"}]
    }
    caplog.set_level(logging.INFO)
    discovery.list_quantum_computers(discovery.resolve_base_url(None), None)
    assert "name\\nforged" in caplog.text
    assert "\nforged" not in caplog.text


@pytest.mark.parametrize("base_url", ["http://example.com", "http://192.0.2.1"])
def test_bearer_token_requires_tls(discovery: ModuleType, base_url: str, send: Mock) -> None:
    """Never send bearer credentials to a non-loopback HTTP endpoint."""
    with pytest.raises(ValueError, match="HTTPS"):
        discovery.list_quantum_computers(discovery.resolve_base_url(base_url), EXAMPLE_VALUE)
    send.assert_not_called()


@pytest.mark.parametrize("token", ["header\r\ninjected", "embedded space", "non-ascii-ä"])
def test_invalid_token(discovery: ModuleType, token: str, send: Mock) -> None:
    """Reject invalid bearer values before either client handles them."""
    with pytest.raises(ValueError, match="visible ASCII") as exc:
        discovery.list_quantum_computers(discovery.resolve_base_url(None), token)
    send.assert_not_called()
    assert token not in str(exc.value)


@pytest.mark.parametrize("host", ["127.0.0.1", "127.0.0.2", "[::1]", "LOCALHOST"])
def test_loopback_http_is_allowed(discovery: ModuleType, send: Mock, host: str) -> None:
    """Use direct connections for authenticated loopback HTTP."""
    server = discovery.resolve_base_url(f"http://{host}:5000")
    discovery.list_quantum_computers(server, EXAMPLE_VALUE)
    assert not send.call_args.kwargs["proxies"]
    assert send.call_args.args[0].headers["Authorization"] == "Bearer example-token"


@pytest.mark.parametrize("name", ["http_proxy", "HTTP_PROXY", "all_proxy", "ALL_PROXY"])
def test_loopback_proxy(discovery: ModuleType, send: Mock, monkeypatch: pytest.MonkeyPatch, name: str) -> None:
    """Prevent the native transport from sending bearer tokens through a proxy."""
    server = discovery.resolve_base_url("http://127.0.0.1:5000")
    monkeypatch.setenv(name, "http://proxy.example:8080")
    with pytest.raises(ValueError, match="HTTP_PROXY or ALL_PROXY is set"):
        discovery.list_quantum_computers(server, EXAMPLE_VALUE)
    send.assert_not_called()
    discovery.list_quantum_computers(server, None)
    assert not send.call_args.kwargs["proxies"]
    monkeypatch.setenv(name, "")
    discovery.list_quantum_computers(server, EXAMPLE_VALUE)
    assert send.call_count == 2


def test_validation_error_is_reported(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch) -> None:
    """Keep actionable, safe configuration errors visible to the user."""
    monkeypatch.setenv("IQM_TOKEN", EXAMPLE_VALUE)
    monkeypatch.setenv("IQM_TOKENS_FILE", "tokens.json")
    monkeypatch.setattr(sys, "argv", ["discover_backends.py"])
    with pytest.raises(SystemExit) as exc_info:
        discovery.main()
    assert "Provide only one" in str(exc_info.value)
    assert EXAMPLE_VALUE not in str(exc_info.value)


def test_redirect_error_is_reported(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch, send: Mock) -> None:
    """Show the user why an inventory redirect failed."""
    monkeypatch.setattr(sys, "argv", ["discover_backends.py"])
    send.return_value.status_code = 302
    with pytest.raises(SystemExit, match="Redirects are not supported"):
        discovery.main()
    send.return_value.json.assert_not_called()


def test_unexpected_type_error_is_not_hidden(discovery: ModuleType, monkeypatch: pytest.MonkeyPatch) -> None:
    """Let programming errors keep their traceback instead of looking like network failures."""
    monkeypatch.setattr(sys, "argv", ["discover_backends.py"])
    monkeypatch.setattr(discovery, "run_discovery", Mock(side_effect=TypeError("bug")))
    with pytest.raises(TypeError, match="bug"):
        discovery.main()
