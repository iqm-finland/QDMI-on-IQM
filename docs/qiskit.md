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

# Using Qiskit to Run Quantum Workloads on IQM Hardware via QDMI-on-IQM

The [`iqm-qdmi` Python package](python_package.md) includes a wrapper for the
[IQM QDMI Device library](usage.md) that integrates it with Qiskit. This wrapper
is implemented in the {py:mod}`iqm.qdmi.qiskit` submodule and is based on the
open-source, MIT-licensed MQT Core library. To use the wrapper, make sure to
install the `iqm-qdmi` package with the `qiskit` extra:

```console
uv pip install "iqm-qdmi[qiskit]"
```

Then, the {py:class}`~iqm.qdmi.qiskit.IQMBackend` class can be imported from
{py:mod}`iqm.qdmi.qiskit` and used with Qiskit's transpilation and execution
interfaces.

```{code-cell} ipython3
from iqm.qdmi.qiskit import IQMBackend
from qiskit.circuit import QuantumCircuit
```

```{code-cell} ipython3
:tags: [skip-execution]

backend = IQMBackend(device_id="iqm.emerald.mock")
```

```{code-cell} ipython3
qc = QuantumCircuit(2)
qc.h(0)
qc.cx(0, 1)
qc.measure_all()
```

```{code-cell} ipython3
:tags: [skip-execution]

result = backend.run(backend.compile(qc), shots=128).result()
print(result.get_counts())
```

Follow MQT Core's
[compile-and-run guide](https://mqt.readthedocs.io/projects/core/latest/qdmi/qdmi_backend.html)
for native compilation and result handling. Qiskit's `transpile(qc, backend)`
supports devices with direct qubit connectivity. Devices with computational
resonators use MQT Core compilation. MQT Core places qubits only on sites with
calibrated single-qubit gates and measurement, using the device's site indices.

Select any stable ID from the
[installed catalogue](usage.md#using-the-device-with-mqt-core).
Pass `device_id` alongside any session overrides, such as
`IQMBackend(device_id="iqm.emerald.mock", token="…")`. Every backend opens an
independent device session. Pass an already-open handle with
`IQMBackend(device=...)` to reuse a device opened through MQT Core's driver; see
[IQM on Slurm](slurm.md).

`IQMBackend()` uses the configurable `iqm.default` connection. Explicit
arguments override environment defaults: `IQM_SERVER_URL`, `IQM_TOKEN`,
`IQM_TOKENS_FILE`, and `IQM_QUANTUM_COMPUTER`. The endpoint also accepts
`IQM_BASE_URL` when `IQM_SERVER_URL` is unset. Pass a UUID or alias with
`IQMBackend(backend="emerald:mock")` to select a quantum computer explicitly. An
empty backend is invalid. Empty environment variables count as unset. Pass
`None` for `calibration_set_id` to use the server default. A supplied
calibration set ID must be a UUID.

Named presets use their configured endpoint and quantum computer; routing
environment variables cannot redirect them. Authentication uses the token or
token-file defaults. Explicit arguments and driver configuration can override
manifest values.

Use `backend.reservation(...)` to run circuits and primitives on a reserved
quantum computer. To submit one run to an existing reservation, pass its UUID as
`backend.run(..., reservation_id=...)`. See
[Use a reservation from Python](iteration-mode.md#use-a-reservation-from-python)
for a complete example.

IQM JSON represents PRX rotation and phase angles in radians, using the `angle`
and `phase` fields, as specified by
[IQM Client](https://docs.iqm.tech/iqm-client/). Applications submitting IQM
JSON directly must use floating-point JSON numbers for PRX angles and phases,
including integral values such as `0.0`.

## Devices with computational resonators

MQT Core inserts MOVE operations to route two-qubit gates through computational
resonators:

```{code-cell} ipython3
:tags: [skip-execution]

from qiskit import QuantumCircuit
from iqm.qdmi.qiskit import IQMBackend

backend = IQMBackend(device_id="iqm.sirius.mock")
circuit = QuantumCircuit(2, 2)
circuit.h(0)
circuit.cx(0, 1)
circuit.measure([0, 1], [0, 1])
result = backend.run(backend.compile(circuit), shots=128).result()
```

Qiskit's `transpile` and primitives do not route two-qubit gates through
resonators. Use `backend.compile`, MQT Core's `compile_program` with
`submit_program`, or the
[PennyLane device](https://mqt.readthedocs.io/projects/core/latest/qdmi/pennylane_device.html).
See the
[MQT Core compiler guide](https://mqt.readthedocs.io/projects/core/latest/mlir/target_compilation.html)
for compilation options and resonator routing.

## Measurement results

Ordered samples are included by default (`memory=True`). Use
`result.get_memory()` to access them, or pass `memory=False` to return counts
only.

Each measured qubit's last gate must precede its measurement. MQT Core
reconstructs the circuit's classical-bit order from the measurement results; see
the compile-and-run guide linked above.

Hand-written MOVE circuits use `Gate("move", 2, [])` from
{py:class}`qiskit.circuit.Gate` and `serialize_program`, preserving ordered
qubit/resonator loci.

## Circuit Metadata

Circuit names and `QuantumCircuit.metadata` remain in the local Qiskit result
header. Arbitrary metadata is not sent to the IQM service. The shared compiler's
IQM payload uses its entry-point name, `main`, independently of the circuit
name.

## Sampler and Estimator Primitives

{py:class}`~iqm.qdmi.qiskit.IQMBackend` provides small helpers (see `sampler()`
and `estimator()`) for constructing
{py:class}`~qiskit.primitives.BackendSamplerV2` and
{py:class}`~qiskit.primitives.BackendEstimatorV2` primitives bound to the
backend instance.

```{code-cell} ipython3
:tags: [skip-execution]

from qiskit import transpile

native_qc = transpile(qc, backend)
sampler_job = backend.sampler().run([(native_qc,)], shots=128)
counts = sampler_job.result()[0].data["meas"].get_counts()
print(f"Counts: {counts}")
```

```{code-cell} ipython3
:tags: [skip-execution]

from qiskit.quantum_info import SparsePauliOp

native_qc.remove_final_measurements(inplace=True)
observable = SparsePauliOp("Z" * backend.num_qubits)

estimator_job = backend.estimator().run([(native_qc, observable)])
data = estimator_job.result()[0].data
print(f"Expectation values: {data['evs']}")
print(f"Standard deviations: {data['stds']}")
```

## IQM run-request options

Set defaults with `IQMBackend(run_request_options=...)` or update an existing
backend with `set_options`. The same keyword works on a single `run` call.

```{code-cell} ipython3
:tags: [skip-execution]

backend.set_options(run_request_options={"dd_mode": "enabled"})
job = backend.run(
    backend.compile(qc),
    shots=128,
    run_request_options={"dd_mode": "enabled", "active_reset_cycles": 2},
)
```

The mapping on `run` replaces the backend default for that run and applies to
every circuit in the job. Use `None` or `{}` to use server defaults. Set `shots`
on `run` and select `calibration_set_id` when constructing the backend;
`circuits`, `shots`, and `calibration_set_id` are reserved request fields.

Set `run_request_options={"use_timeslot": True}` to submit to the reserved
timeslot queue. Omit the option or set it to `False` for the on-demand queue.

Values must be JSON-compatible and numbers must be finite. The IQM service
defines the supported fields and values; consult your server's
[IQM `PostJobsRequest` model](https://docs.iqm.tech/iqm-station-control-client/api/iqm.station_control.interface.models.circuit.PostJobsRequest.html).
For sampling, pass the mapping as
`backend.sampler(run_options={"run_request_options": options})`. For estimation,
configure it with `backend.set_options(...)` before creating the estimator. This
interface is available through `IQMBackend` and its bound primitives.

Execution requires the requested number of shots. Omit `heralding_mode` or use
`"none"`. The shot-discarding
[`"zeros"` mode](https://docs.iqm.tech/iqm-station-control-client/api/iqm.station_control.interface.models.circuit.HeraldingMode.html)
raises `CircuitValidationError` in `IQMBackend.run` before submission.

## CLI Scripts

The package also exposes the `iqm-sampler` and `iqm-estimator` CLI scripts for
executing serialized circuits directly from the shell. For more details on these
utilities and their usage, see the [Python Package Guide](python_package.md).

## Pinning a calibration

Select the calibration before constructing the backend so that the Qiskit target
and submitted jobs use the same calibrated architecture and metrics:

```{code-cell} ipython3
:tags: [skip-execution]

backend = IQMBackend(
    backend="your-device",
    calibration_set_id="f0fb4be5-e913-4a04-8c94-18d1bd842def",
)
```

`backend.calibration_set_id` gives the effective UUID, including a resolved
server default. Share this UUID and the quantum computer identity with a
separate execution client, and pass the UUID to its `IQMBackend` constructor. An
externally compiled circuit does not carry its calibration UUID automatically.

Every backend keeps its calibration for its lifetime, including one resolved
from the server default. A calibration job returns a new UUID without changing
the existing backend. Construct a new backend with that UUID to compile and run
circuits against the new calibration.
