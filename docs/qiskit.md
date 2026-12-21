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

# Qiskit

Use `IQMBackend` to compile circuits for a calibrated IQM device and submit them
to IQM Resonance.

## Install

```console
uv pip install "iqm-qdmi[qiskit]"
```

## Select a backend

The Emerald mock runs on IQM Resonance.
[Configure authentication](configuration.md#authentication-methods) before
opening it. To use hardware, choose its ID from the
[installed catalogue](device_catalog.md#device-catalogue).

```{code-cell} ipython3
from iqm.qdmi.qiskit import IQMBackend
from qiskit.circuit import QuantumCircuit
```

```{code-cell} ipython3
:tags: [skip-execution]

backend = IQMBackend("iqm.emerald.mock")
```

If you have
[MQT Core session settings](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#set-session-parameters),
use `IQMBackend.from_device_id(device_id, session_parameters=settings)`. To
[reuse an open device](configuration.md#reuse-a-session), pass
`IQMBackend(device=device)` and omit the connection settings.

In both cases, `backend.device_id` identifies the open device. Use
`backend.calibration_set_id` to read the
[active calibration](#pinning-a-calibration).

Use `IQMBackend()` for the configurable `iqm.default` connection. For example,
`IQMBackend(backend="emerald:mock")` selects a quantum computer by alias. You
can also pass a UUID. See [Select a backend](configuration.md#select-a-backend)
for endpoint selection and [IQM on Slurm](slurm.md) for cluster access.

## Compile and execute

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

On an ideal simulator, you should see roughly 64 shots each for `00` and `11`.

MQT Core places qubits on sites with calibrated single-qubit gates and
measurement. For devices with direct qubit connectivity, you can also use
`transpile(qc, backend)` from Qiskit.

IQM JSON represents PRX rotation and phase angles in radians, using the `angle`
and `phase` fields, as specified by
[IQM Client](https://docs.iqm.tech/iqm-client/). Applications submitting IQM
JSON directly must use floating-point JSON numbers for PRX angles and phases,
including integral values such as `0.0`.

## Devices with computational resonators

For Sirius, select `IQMBackend("iqm.sirius.mock")` and use `backend.compile(qc)`
as above. MQT Core inserts MOVE operations to route two-qubit gates through
computational resonators.

Qiskit's `transpile` and primitives do not route two-qubit gates through
resonators. Use `backend.compile`, MQT Core's `compile_program` with
`submit_program`, or the
[PennyLane device](pennylane.md).
See the
[MQT Core compiler guide](https://mqt.readthedocs.io/projects/core/latest/mlir/target_compilation.html)
for compilation options and resonator routing.

## Measurement results

Ordered samples are included by default (`memory=True`). Use
`result.get_memory()` to access them, or pass `memory=False` to return counts
only.

Place each measurement after the last gate on that qubit. See
[MQT Core's Qiskit guide](https://mqt.readthedocs.io/projects/core/latest/qdmi/qdmi_backend.html#track-jobs)
for register ordering, shared classical bits, and result metadata.

Hand-written MOVE circuits use `Gate("move", 2, [])` from
{py:class}`qiskit.circuit.Gate` and `serialize_program`, preserving ordered
qubit/resonator loci.

## Circuit metadata

Circuit names and `QuantumCircuit.metadata` remain in the local Qiskit result
header. Arbitrary metadata is not sent to the IQM service. The shared compiler's
IQM payload uses its entry-point name, `main`, independently of the circuit
name.

## Use Qiskit primitives

Use `backend.sampler()` to collect individual shots and `backend.estimator()` to
estimate observables. Request a Qiskit circuit when compiling for a primitive.
The default `backend.compile` returns a program for `backend.run`. Use a device
with direct qubit connectivity, such as Emerald.

```{code-cell} ipython3
:tags: [skip-execution]

from mqt.core.mlir import OutputFormat

native = backend.compile(qc, output=OutputFormat.QISKIT)
result = backend.sampler().run([native], shots=128).result()[0]
print(result.join_data().get_counts())
```

See
[MQT Core's Qiskit guide](https://mqt.readthedocs.io/projects/core/latest/qdmi/qdmi_backend.html#use-qiskit-primitives)
for observable layouts and result handling.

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

The mapping on `run` replaces the backend default for all circuits in that job.
Pass `None` or `{}` to use server defaults. To use a reserved timeslot, pass
`run_request_options={"use_timeslot": True}`. See
[Submitting jobs](usage.md#submitting-jobs) for the available fields and
restrictions. Values must be JSON-compatible and numbers must be finite.

For example, configure a custom dynamical decoupling (DD) strategy, two active
reset cycles before execution, and a circuit duration limit relative to the
shortest relevant T2. On resonator-based devices, also choose the MOVE
validation and frame tracking modes.

```{code-cell} ipython3
:tags: [skip-execution]

options = {
    "dd_mode": "enabled",
    "dd_strategy": {
        "merge_contiguous_waits": True,
        "skip_leading_wait": True,
        "skip_trailing_wait": True,
        "gate_sequences": [[9, "XYXYYXYX", "asap"], [5, "XYXY", "asap"], [2, "XX", "center"]],
    },
    "active_reset_cycles": 2,
    "max_circuit_duration_over_t2": 1.0,
    "move_gate_validation": "strict",
    "move_gate_frame_tracking": "full",
}
compiled = backend.compile(qc)
result = backend.run([compiled, compiled], shots=128, run_request_options=options).result()
```

All circuits in a batch share the options. IQM validates and applies them during
server-side compilation. See the IQM
[`PostJobsRequest` model](https://docs.iqm.tech/iqm-station-control-client/api/iqm.station_control.interface.models.circuit.PostJobsRequest.html)
and
[`DDStrategy`](https://docs.iqm.tech/iqm-station-control-client/api/iqm.station_control.interface.models.circuit.DDStrategy.html)
for supported fields and values. MOVE settings are relevant only when circuits
use MOVE gates. Select reset, duration, and DD settings appropriate to the
device and experiment.

For sampling, pass the mapping as
`backend.sampler(run_options={"run_request_options": options})`. For estimation,
configure it with `backend.set_options(...)` before creating the estimator. For
other SDKs, see [PennyLane](pennylane.md) and [CUDA-Q](cudaq.md).

Execution requires the requested number of shots. Omit `heralding_mode` or use
`"none"`. The shot-discarding
[`"zeros"` mode](https://docs.iqm.tech/iqm-station-control-client/api/iqm.station_control.interface.models.circuit.HeraldingMode.html)
raises `CircuitValidationError` in `IQMBackend.run` before submission.

## CLI scripts

The
[Slurm offloader](slurm.md#submit-jobs-with-the-qiskit-offloader)
uses two Qiskit workers. You can also run them from the shell. Both support
`--help` with the base package. To execute a job, install
[`iqm-qdmi[qiskit]`](#install) and use only trusted input files.

{py:mod}`iqm-sampler <iqm.qdmi.sampler>` reads a circuit in Qiskit's QPY format.
Like local sampling, it uses MQT Core to
[compile the circuit](#use-qiskit-primitives) for the selected backend.

```console
iqm-sampler bell.qpy --shots 128 --backend emerald:mock
```

{py:mod}`iqm-estimator <iqm.qdmi.estimator>` runs the variational quantum
eigensolver (VQE) with a native ansatz and a pickled observable.

```console
iqm-estimator ansatz.qpy observable.pkl --maxiter 10 --backend emerald:mock
```

The estimator and `offloader.estimate` use Qiskit's
[default precision](#use-qiskit-primitives) of `1/64`, or 4,096 shots per
measurement circuit. Both workers require direct qubit connectivity for
two-qubit circuits and do not route through computational resonators.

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
