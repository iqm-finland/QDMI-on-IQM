# Configuration

## Authentication methods

Set `IQM_TOKEN` or point `IQM_TOKENS_FILE` at your token file. The
[Resonance mocks](device_catalog.md) also require an account. For the example
scripts, see
[Configure your environment](examples.md#configure-your-environment).

An explicit token or authentication file takes precedence over the environment.
Use `QDMI_DEVICE_SESSION_PARAMETER_TOKEN` or
`QDMI_DEVICE_SESSION_PARAMETER_AUTHFILE` in a native session.

## Select a backend

Use a [named catalogue entry](device_catalog.md) for a fixed Resonance endpoint
and backend. For a custom connection, use `iqm.default`. An explicit backend
overrides the catalogue preset. If neither selects a backend, the device reads
`IQM_QUANTUM_COMPUTER` and otherwise uses the first computer returned by the
server. An empty environment variable counts as unset. An explicitly empty
backend or unknown alias or UUID fails initialization.

For `iqm.default`, `iqm.qdmi.open_device()`, `IQMBackend()` and `IQMDevice()`
check `base_url`, then `IQM_SERVER_URL`, then `IQM_BASE_URL` before using the
catalogue URL.

`IQMBackend.from_device_id()`, MQT Core's generic adapters and CUDA-Q use the
packaged Resonance URL by default. For a custom endpoint,
[open the session once](#reuse-a-session) with `base_url` and pass the device to
each adapter, or set `base_url` in
[the session parameters](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#set-session-parameters).
The native CUDA-Q target reads the URL from the manifest.

## TLS certificates

Linux wheels use the host's CA trust store, discovering the standard CA bundle
on Debian/Ubuntu, RHEL, SUSE, and Alpine systems at runtime. Install your
distribution's `ca-certificates` package if it is missing. Other platforms keep
libcurl's native defaults.

For a private CA or a nonstandard bundle location, set `CURL_CA_BUNDLE` to a PEM
bundle before making requests. `SSL_CERT_FILE` is also supported when
`CURL_CA_BUNDLE` is unset or empty. Invalid explicit paths cause requests to
fail; certificate and hostname verification remain enabled. This applies to both
native and Python clients.

The selected bundle does not necessarily replace every other trust source.
Depending on the TLS backend and its configuration, the native CA store or a CA
directory may also be used. Keep those stores updated; do not rely on the bundle
alone to exclude certificates trusted by another store.

## Session configuration

### Reuse a session

[Authenticate](#authentication-methods) before opening the Emerald mock. The
timeout applies to each HTTP request. The
[run-request options](usage.md#submitting-jobs) below request two active reset
cycles per execution.

```python
from iqm.qdmi import job_parameters, open_device

device = open_device("iqm.emerald.mock", request_timeout_ms=30_000)
parameters = job_parameters(run_request_options={"active_reset_cycles": 2})
```

To get counts in program order for a gate circuit or
[a supported QIR program](https://mqt.readthedocs.io/projects/core/latest/mlir/mqt_compiler_collection.html#compile-a-qir-program),
call
[`sample(circuit, target=device, custom_parameters=parameters)`](https://mqt.readthedocs.io/projects/core/latest/mlir/target_compilation.html#python)
from `mqt.core.mlir`. You can also
[reuse `device` and `parameters`](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#reuse-a-device-across-sdks)
with MQT Core's generic Qiskit and PennyLane adapters and the standard CUDA-Q
wheel.

After submission, you can wait, check status, and retrieve results concurrently
for distinct jobs in one session. Use one worker per active job. Keep the
session alive and finish collection before making other session calls or freeing
the jobs. Use separate sessions for other concurrent requests.

### Native session parameters

The internal `QDMIClient` test helper configures a device session as shown
below. It calls the IQM QDMI Device interface directly and is not part of the
installed API. Each failed call throws; the helper frees the session on failure
and transfers ownership to the caller on success.

```{literalinclude} ../test/qdmi_client/qdmi_client.cpp
:language: cpp
:start-at: auto QDMIClient::get_iqm_session(
:end-before: auto QDMIClient::get_name()
```

Call `IQM_QDMI_device_session_set_parameter` after
`IQM_QDMI_device_session_alloc` and before `IQM_QDMI_device_session_init`.
Include `<iqm-qdmi-device/constants.h>` for IQM-specific names.

- **Base URL** (`QDMI_DEVICE_SESSION_PARAMETER_BASEURL`): The URL of the IQM
  server.
- **Backend** (`QDMI_DEVICE_SESSION_PARAMETER_BACKEND`): Optional nonempty
  quantum computer UUID or alias. Include the terminating null character in the
  size. In Python, pass `backend`.
- **HTTP Request Timeout** (`QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT`):
  Optional positive `uint64_t` duration in milliseconds applied to every HTTP
  request made by the session. If not set, each request uses the default
  one-hour timeout. The Python adapters accept the same duration as
  `request_timeout_ms`. When you select a device by ID in a generic adapter, use
  [MQT Core's session settings](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#set-session-parameters).
- **Calibration Set ID**
  (`IQM_QDMI_DEVICE_SESSION_PARAMETER_CALIBRATION_SET_ID`): Optional
  null-terminated canonical UUID string (lowercase hexadecimal). Set it before
  session initialization to select and pin the architecture, quality metrics,
  and execution calibration. Initialization fails if the server cannot supply
  the requested set.
- **Authentication Token** (`QDMI_DEVICE_SESSION_PARAMETER_TOKEN`): Bearer token
  for authentication. If not set, falls back to the `IQM_TOKEN` environment
  variable.
- **Tokens File** (`QDMI_DEVICE_SESSION_PARAMETER_AUTHFILE`): Path to a file
  containing authentication tokens. If not set, falls back to the
  `IQM_TOKENS_FILE` environment variable.

## Session initialization details

When you specify a URL-safe alias such as `emerald:mock`, the device requests
the static and calibrated architectures directly and can fetch them in parallel.
For a UUID or an alias requiring URL escaping, the device looks up the computer
in the server catalogue. With no selection, it uses the first entry.

Availability queries use the selected alias or the UUID obtained during
discovery. If the server requires a UUID, the device looks it up once and
retries the query.

The session caches the static architecture and the calibrated gates for the
requested or default calibration set. Jobs use that set's ID. When available,
the device also fetches T1 and T2 times and gate fidelities.

For the REST API endpoints called during each of these steps, see
[IQM API Usage in QDMI Device Implementation](contributing.md#iqm-api-usage-in-qdmi-device-implementation)
in the Contributing guide.
