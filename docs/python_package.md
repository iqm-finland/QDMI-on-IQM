---
file_format: mystnb
kernelspec:
  name: python3
language_info:
  name: python
  pygments_lexer: ipython3
mystnb:
  number_source_lines: true
---

# Python package

[Install `iqm-qdmi`](installation.md) in the environment where you run your
application.

## Command-line interface

The base package includes `iqm-qdmi`. You can check the installation without an
SDK, credentials or a device session.

```console
iqm-qdmi --version
iqm-qdmi --catalog_path
```

(quick-usage)=
## Installed paths

Use `iqm-qdmi` or `python -m iqm.qdmi` with one of these options.

| Option           | Python constant in `iqm.qdmi`              | What you get            |
| ---------------- | ------------------------------------------ | ----------------------- |
| `--catalog_path` | {py:data}`~iqm.qdmi.IQM_QDMI_CATALOG_PATH` | Device manifest         |
| `--lib_path`     | {py:data}`~iqm.qdmi.IQM_QDMI_LIBRARY_PATH` | Native library          |
| `--include_dir`  | {py:data}`~iqm.qdmi.IQM_QDMI_INCLUDE_DIR`  | C and C++ headers       |
| `--cmake_dir`    | {py:data}`~iqm.qdmi.IQM_QDMI_CMAKE_DIR`    | CMake package directory |

```{code-cell} ipython3
import importlib.metadata

from iqm.qdmi import IQM_QDMI_INCLUDE_DIR, IQM_QDMI_CMAKE_DIR, IQM_QDMI_LIBRARY_PATH

print("QDMI on IQM version:", importlib.metadata.version("iqm-qdmi"))
print(f"Include directory: {IQM_QDMI_INCLUDE_DIR}")
print(f"CMake directory: {IQM_QDMI_CMAKE_DIR}")
print(f"Library path: {IQM_QDMI_LIBRARY_PATH}")
```

## Framework integrations

[Choose your SDK](index.md#choose-your-sdk) to run a Qiskit circuit, execute a
PennyLane QNode, or sample a CUDA-Q kernel. For serialized Qiskit circuits, see
the [worker commands](qiskit.md#cli-scripts) and the
[Slurm offloader](slurm.md#submit-jobs-with-the-qiskit-offloader).

## Querying the Device Directly

Open a session with {py:func}`iqm.qdmi.open_device` or
[reuse an open device](configuration.md#reuse-a-session) to query its
properties.

```{code-cell} ipython3
:tags: [skip-execution]

from iqm.qdmi import open_device

device = open_device("iqm.emerald.mock")
print(device.status())
print(device.supported_program_formats())
```

Pass a catalogue ID as the first argument to use a named device. To call MQT
Core directly, pass the IQM slot names from `iqm.qdmi.constants`. Use
`SessionParameter` keys in
`builtin_driver.open_device(..., custom_parameters=...)` and `JobParameter` keys
in `device.submit_job(..., custom_parameters=...)`. For IQM run options,
{py:func}`iqm.qdmi.job_parameters` builds that mapping from keyword arguments.
For example, pass
`custom_parameters=job_parameters(run_request_options={"active_reset_cycles": 2})`.
Use `DeviceProperty`, `JobProperty`, and `JobResult` to query IQM values. For
example, call
`device.query_custom_property(DeviceProperty.CALIBRATION_SET_ID, str)`.

Set the standard HTTP timeout in milliseconds with `request_timeout_ms`. See
[session configuration](configuration.md#session-configuration).

### Native classical feedback

To inspect the available routes, query
`device.query_custom_property(DeviceProperty.PAYLOAD_CAPABILITIES, str)` and
read `feedback_routes` from the returned JSON. Each pair lists the measured site
index first and the driven site index second. This
[optional property](usage.md#native-classical-feedback) requires station
metadata. A CZ connection alone does not establish a feedback route.

Submit native IQM JSON when using mid-circuit measurements and conditional PRX
gates. This example measures `QB1`, conditionally rotates `QB3` by π when the
first measurement gives one, and then reads out `QB3`. Select a device and
physical qubits whose calibration and feedback routes support the circuit, such
as a compatible Garnet calibration.

```{code-cell} ipython3
:tags: [skip-execution]

import json
from math import pi

from iqm.qdmi import open_device
from mqt.core.qdmi import ProgramFormat

device = open_device("iqm.garnet.mock")
circuit = {
    "name": "feedback",
    "instructions": [
        {"name": "prx", "locus": ["QB1"], "args": {"angle": pi, "phase": 0.0}},
        {"name": "measure", "locus": ["QB1"], "args": {"key": "source", "feedback_key": "f"}},
        {
            "name": "cc_prx",
            "locus": ["QB3"],
            "args": {"angle": pi, "phase": 0.0, "feedback_qubit": "QB1", "feedback_key": "f"},
        },
        {"name": "measure", "locus": ["QB3"], "args": {"key": "target"}},
    ],
}
job = device.submit_job(json.dumps(circuit), ProgramFormat.IQM_JSON, num_shots=128)
job.wait()
print(job.get_counts())
```

The two measurement keys identify separate output positions. IQM validates
feedback routing and any hardware-specific signal limits during compilation. The
[IQM operation definitions](https://docs.iqm.tech/iqm-pulse/api/iqm.pulse.builder.CircuitOperation.html)
describe the native argument types and operation semantics.

### Job timeline

Read the
[IQM server timeline](https://docs.iqm.tech/iqm-client/integration_guide.html#job-timeline)
from an MQT Core QDMI job after waiting for completion. Reading it makes no
additional request. Each event records the source, execution step and server
timestamp. The timeline covers the entire job, including all circuits in a
batch.

```{code-cell} ipython3
:tags: [skip-execution]

import json

from iqm.qdmi.constants import JobProperty

job.wait()
timeline = job.query_custom_property(JobProperty.TIMELINE, str)
if timeline is not None:
    for event in json.loads(timeline):
        print(event["source"], event["status"], event["timestamp"])
```

For a running job, call `job.check()` first to refresh the snapshot. The
property returns `None` if the server has yet to provide a timeline. A later
check can make it available.

### Compilation calibration and job errors

Query the server-reported calibration UUID and a JSON array of error messages on
a circuit job after a status check or wait. These properties also work on jobs
reopened with `device.retrieve_job_by_id(job_id)`.

```{code-cell} ipython3
:tags: [skip-execution]

job.check()
calibration = job.query_custom_property(JobProperty.CALIBRATION_SET_ID, str)
errors = job.query_custom_property(JobProperty.ERROR_MESSAGES, str)
print(calibration)
if errors is not None:
    print(json.loads(errors))
```

Both queries use cached metadata. Until IQM reports the compilation UUID, a
local job returns its session pin and a reopened job returns `None`. The current
device calibration is available through `DeviceProperty.CALIBRATION_SET_ID`.
Messages containing the request's bearer token are redacted.

### Queue Length and Queue Position

With
[MQT Core's status snapshot API](https://github.com/munich-quantum-toolkit/core/pull/4226),
the device can request health and queue availability in parallel. It uses the
same queue reading to determine the status and the number of waiting jobs. Jobs
already executing do not count towards the queue length.

```{code-cell} ipython3
:tags: [skip-execution]

snapshot = device.status_snapshot()
print(snapshot.status, snapshot.queue_length)
```

The status is `None` if the server has no health endpoint. The queue length is
`None` when IQM supplies no reliable count. Failed requests and malformed health
readings raise an exception. Use `device.queue_length()` or `device.status()` if
you need just one value. Querying a job's queue position refreshes its status
and returns the number of jobs ahead of it.

```{code-cell} ipython3
:tags: [skip-execution]

ahead = job.queue_position  # None once the job is no longer queued
```

### Retrieving an Existing Job

A job outlives the session that submitted it. Given its ID, a later session can
pick it up again to poll, wait, cancel, or fetch results:

```{code-cell} ipython3
:tags: [skip-execution]

job = device.retrieve_job_by_id("d3416f0a-…")
print(job.check())
```

A retrieved job cannot be resubmitted, and its parameters cannot be changed.
