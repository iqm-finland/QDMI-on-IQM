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

# Easy Integration with the `iqm-qdmi` Python Package

To ease the distribution and integration of the IQM QDMI Device library, we have
packaged it as a Python module available on PyPI under the name `iqm-qdmi`. This
package provides a convenient way to discover installation paths and metadata
that are useful when integrating the IQM QDMI Device into downstream build
systems, such as CMake-based projects or Python workflows.

## Install From PyPI

Use `uv` (or your Python package manager of choice) to install the package:

```console
uv pip install iqm-qdmi
```

## Quick Usage

The package itself makes the following variables available for import:

- {py:data}`~iqm.qdmi.IQM_QDMI_INCLUDE_DIR`: include directory for C/C++
  headers.
- {py:data}`~iqm.qdmi.IQM_QDMI_CMAKE_DIR`: CMake package directory for
  `find_package` integration.
- {py:data}`~iqm.qdmi.IQM_QDMI_LIBRARY_PATH`: full path to the shared library.

```{code-cell} ipython3
import importlib.metadata

from iqm.qdmi import IQM_QDMI_INCLUDE_DIR, IQM_QDMI_CMAKE_DIR, IQM_QDMI_LIBRARY_PATH

print("QDMI on IQM version:", importlib.metadata.version("iqm-qdmi"))
print(f"Include directory: {IQM_QDMI_INCLUDE_DIR}")
print(f"CMake directory: {IQM_QDMI_CMAKE_DIR}")
print(f"Library path: {IQM_QDMI_LIBRARY_PATH}")
```

## Command Line Interface

The above values can also be conveniently queried from the command line via the
`iqm-qdmi` entry point.

```{code-cell} ipython3
!iqm-qdmi --help
```

```{code-cell} ipython3
!iqm-qdmi --version
```

```{code-cell} ipython3
!iqm-qdmi --include_dir
```

```{code-cell} ipython3
!iqm-qdmi --cmake_dir
```

```{code-cell} ipython3
!iqm-qdmi --lib_path
```

## Sampler and Estimator CLI Utilities

If you install the package with the `qiskit` extra, the following additional
command-line scripts are exposed:

- `iqm-sampler` (see the {py:mod}`~iqm.qdmi.sampler` entry point module):
  Samples a serialized QPY circuit on the specified backend.
- `iqm-estimator` (see the {py:mod}`~iqm.qdmi.estimator` entry point module):
  Variational Quantum Eigensolver (VQE) parameter estimation for a serialized
  ansatz and observable.

The sampler and offloader transpile with Qiskit; the estimator expects a native
ansatz. They require direct qubit connectivity for two-qubit circuits and do not
route through computational resonators.

### `iqm-sampler` Usage

For example, to execute a QPY circuit file (`bell.qpy`):

```console
iqm-sampler bell.qpy --shots 128 --backend emerald:mock
```

### `iqm-estimator` Usage

To run a parameter estimation job:

```console
iqm-estimator ansatz.qpy observable.pkl --maxiter 10 --backend emerald:mock
```

The estimator CLI and `offloader.estimate` use Qiskit's default precision of
`1/64`, corresponding to 4,096 shots per measurement circuit. See the
[primitive options](qiskit.md#sampler-and-estimator-primitives).

## Programmatic Offloading with the `offloader` Module

For workflows running on a Slurm login node (such as Jupyter notebooks on a
gateway service), the package exposes the {py:mod}`~iqm.qdmi.offloader` module.
It allows you to programmatically submit quantum workloads to the Slurm quantum
queue.

The module provides two primary functions:

- {py:func}`~iqm.qdmi.offloader.sample`: Serializes the circuit to QPY and
  submits a Slurm job using `srun iqm-sampler`. The returned sampler result is
  converted to joint counts across all classical registers in Qiskit's bit
  order.
- {py:func}`~iqm.qdmi.offloader.estimate`: Serializes the ansatz and observable,
  submits a Slurm job using `srun iqm-estimator`, and returns the complete
  `VQEResult` produced by the worker.

Both worker CLIs reserve stdout for one base64-encoded pickle containing the
native Qiskit result; diagnostics belong on stderr. The offloader is intended
for controlled Slurm deployments with trusted workers and serialized inputs. Use
compatible Python and dependency environments on the submitting and worker
nodes. Result loading uses standard pickle without a restricted unpickler.

Both functions support `local=True` to execute in the submitting process instead
of Slurm, and `simulator=True` to select the simulator in either mode.

### Selecting the Slurm Partition

Both functions submit their `srun` jobs to a site-defined partition. Its name is
resolved in this order:

1. The `partition` keyword argument.
2. The `IQM_SLURM_PARTITION` environment variable, which lets an administrator
   set the site's name once for every user. An empty value counts as unset.
3. `quantum`.

```{code-cell} ipython3
:tags: [skip-execution]

counts = sample(qc, shots=512, partition="qc-nodes")
```

Slurm's own `SLURM_PARTITION` has no effect here, because the resolved name is
always passed as an explicit `--partition`, which takes precedence over it.

:::{important}
Use the
[MQSC Orchestrator](https://github.com/munich-quantum-software/orchestrator)
for scheduler setup, device selection, and job submission.
:::

### Sizing the Slurm Allocation

Both functions accept a `nodes` keyword argument, forwarded as `--nodes` and
defaulting to a single node. The worker itself always runs as one task
(`--ntasks=1`), so `nodes` only sizes the allocation for a site whose partition
demands more than one node; it does not distribute or parallelize the workload.

It has no environment fallback: the node count is a per-job resource request
rather than a site-wide constant.

### Shared Jobs Directory

When submitting Slurm workloads, a shared filesystem directory is required to
serialize inputs (QPY/pickle files) for execution on the compute nodes. The
directory path is resolved as follows:

1. Honoring the `IQM_JOBS_DIR` environment variable, if set.
2. Defaulting to a hidden `.qdmi_jobs` folder under the user's home directory
   (`~/.qdmi_jobs`).

Ensure that the jobs directory is located on a shared cluster filesystem
accessible by both the login node and all Slurm compute nodes.

### Selecting a Quantum Computer per Job

Pass a UUID or alias as `backend` to `sample` or `estimate` for local IQM
execution or Slurm. For example, `sample(qc, backend="emerald:mock")` forwards
`--backend=emerald:mock` to the sampler worker. If omitted, the worker uses the
[backend's environment defaults](qiskit.md). Credentials come from the job
environment. Request the Slurm license separately with `licenses`.

### Requesting a Slurm License

The optional `licenses` argument is forwarded to `srun` unchanged. The offloader
selects the quantum computer through its explicit arguments. Applications can
also open a catalogue ID with `qdmi_driver.open_device()` and pass that device
to `IQMBackend`, as shown in
[IQM on Slurm](slurm.md#submit-a-qiskit-job).

### Programmatic Sampling Example

```{code-cell} ipython3
:tags: [skip-execution]

from iqm.qdmi.offloader import sample
from qiskit import QuantumCircuit

qc = QuantumCircuit(2)
qc.h(0)
qc.cx(0, 1)
qc.measure_all()

# programmatically offload via Slurm
counts = sample(qc, shots=512, simulator=True)
print("Counts:", counts)
```

## Querying the Device Directly

Open a session with {py:func}`iqm.qdmi.open_device` and query the device.

```{code-cell} ipython3
:tags: [skip-execution]

from iqm.qdmi import open_device

device = open_device(token="…", backend="emerald")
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
[session configuration](usage.md#session-configuration).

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

For a running job, call `job.check()` first to refresh the snapshot. If no
timeline has arrived, querying the property raises `RuntimeError` while the job
is pending and returns `None` once the job reaches a terminal state.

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
