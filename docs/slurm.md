---
file_format: mystnb
kernelspec:
  name: python3
language_info:
  name: python
---

# IQM on Slurm

A Slurm job requests a device license and uses the QDMI Client Interface to
access that device. Slurm schedules the allocation; the IQM device
implementation handles authentication and quantum execution. The same job
environment can include device implementations from several vendors.

## Submit a Qiskit job

Activate your site's workload environment and set your IQM credentials before
submission. For example, `IQM_TOKENS_FILE` can name a credential file readable
at the same path on each quantum access node. Slurm exports the submission
environment to the job. See
[authentication](configuration.md#authentication-methods) for token renewal and
other credential sources.

Save this workload as `bell.py`. This example requests and opens the fixed
catalogue ID `iqm.emerald.mock`:

```{code-cell} ipython3
:tags: [skip-execution]

from qiskit import QuantumCircuit
from iqm.qdmi.qiskit import IQMBackend

backend = IQMBackend(device_id="iqm.emerald.mock")
circuit = QuantumCircuit(2)
circuit.h(0)
circuit.cx(0, 1)
circuit.measure_all()
result = backend.run(backend.compile(circuit), shots=100).result()
print(result.get_counts())
```

Request the Emerald Resonance mock's license on the site's quantum partition:

```bash
srun --partition=quantum --licenses=iqm.emerald.mock python bell.py
```

For requests with alternative devices, use the granted resource from Slurm's
allocation record to select the QDMI device. See
[device selection in MQSC Orchestrator](https://github.com/munich-quantum-software/orchestrator/blob/main/docs/deployment.md#from-allocation-to-device).
IQM and other device credentials can coexist in one job environment. Keep tokens
out of command arguments, Slurm configuration, and committed scripts.

You can also use the allocated device ID with [PennyLane](pennylane.md) or
[CUDA-Q](cudaq.md).

## Submit jobs with the Qiskit offloader

Use {py:mod}`~iqm.qdmi.offloader` to submit Qiskit jobs from a login node or a
notebook. Install [`iqm-qdmi[qiskit]`](qiskit.md#install) on both the submitting
and worker nodes. The offloader calls the
[Qiskit workers](qiskit.md#cli-scripts) through `srun`.

- {py:func}`~iqm.qdmi.offloader.sample` sends the circuit to `iqm-sampler` and
  returns joint counts across all classical registers in Qiskit's bit order.
- {py:func}`~iqm.qdmi.offloader.estimate` sends the ansatz and observable to
  `iqm-estimator` and returns the complete `VQEResult`.

For example, submit a Bell circuit to the simulator through Slurm.

```{code-cell} ipython3
:tags: [skip-execution]

from iqm.qdmi.offloader import sample
from qiskit import QuantumCircuit

qc = QuantumCircuit(2)
qc.h(0)
qc.cx(0, 1)
qc.measure_all()

counts = sample(qc, shots=512, simulator=True)
print("Counts:", counts)
```

Use `local=True` to run in the current process. In either mode, `simulator=True`
selects the simulator. To run on IQM, pass a computer UUID or alias as
`backend`, for example `sample(qc, backend="emerald:mock")`. If you omit it, the
worker uses the [backend defaults](configuration.md#select-a-backend).
Credentials come from the job environment.

### Share inputs and results

Set `IQM_JOBS_DIR` to a directory on a shared filesystem accessible from both
login and worker nodes. If unset or empty, it defaults to `~/.qdmi_jobs`. The
offloader writes the circuit in QPY format and pickles the observable for
estimation.

Use compatible Python and dependency versions on both nodes. The workers write
one base64-encoded pickled Qiskit result to stdout and diagnostics to stderr.
Only use trusted workers and inputs. Loading a pickle can execute arbitrary
code.

### Request Slurm resources

- **Partition.** Pass `partition="qc-nodes"` to `sample` or `estimate` to select
  a partition. Otherwise the offloader uses `IQM_SLURM_PARTITION` or, if unset
  or empty, `quantum`. It always passes `--partition` to `srun`, which takes
  precedence over `SLURM_PARTITION`.
- **Nodes.** The default is one node. Set `nodes` per job if the partition
  requires a larger allocation. The worker always uses one task (`--ntasks=1`).
- **License.** Pass `licenses` to request the site's Slurm license. The
  offloader forwards it unchanged to `srun`. Select the computer separately with
  `backend`.

## Prepare the cluster

Install the [provider package and your SDK](index.md#choose-your-sdk) on login
and quantum access nodes.

The driver discovers the package's catalogue, including `iqm.emerald`,
`iqm.garnet`, and their `.mock` variants. Native installations need a readable
catalogue and library on every quantum access node; retain the Python package
for the adapter. Quantum access nodes need outbound access to the IQM service.

[MQSC Orchestrator's deployment guide](https://github.com/munich-quantum-software/orchestrator/blob/main/docs/deployment.md#existing-clusters)
covers scheduler setup and device registration. Slurm controls local
allocations; IQM still controls remote access and scheduling.

Administrators can put shared non-secret settings in `/etc/mqt-core/qdmi.json`
and expose the workload environment through site defaults or a software module.
See [device configuration](configuration.md#select-a-backend) for quantum
computer IDs, aliases, and their precedence.
