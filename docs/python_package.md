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

### Queue Length and Queue Position

The device reports how busy the quantum computer is, so a client can decide
whether to submit now or wait:

```{code-cell} ipython3
:tags: [skip-execution]

waiting = device.queue_length()  # jobs waiting, excluding those executing
```

`queue_length()` returns `None` when the IQM API does not supply a trustworthy
value. A queued job reports how many jobs are ahead of it; querying it refreshes
the job's status first:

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
