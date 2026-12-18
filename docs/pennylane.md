---
file_format: mystnb
kernelspec:
  name: python3
language_info:
  name: python
---

# PennyLane

The {py:class}`iqm.qdmi.pennylane.IQMDevice` adapter uses MQT Core for
compilation, submission, and measurement results.

## Install

The PennyLane 2 beta requires a standard CPython 3.12–3.14 build on a
[platform supported by MQT Core](https://mqt.readthedocs.io/projects/core/latest/qdmi/pennylane_device.html#install).

```console
uv pip install "iqm-qdmi[pennylane2]"
```

For PennyLane Classic, install `iqm-qdmi[pennylane]` and use
`import pennylane as qp`. Both SDKs use the same device names. If both are
installed, import the SDK you want before loading the device. Restart the Python
process to switch SDKs.

## Configure a device

Select a device from the
[installed catalogue](usage.md#using-the-device-with-mqt-core):

```{code-cell} ipython3
import pennylane2 as qp
```

```{code-cell} ipython3
:tags: [skip-execution]

device = qp.device("iqm.qdmi", device_id="iqm.emerald.mock", wires=2)
```

Pass `backend="emerald:mock"` or a quantum computer UUID to select the backend.
Authentication defaults to `IQM_TOKEN` or `IQM_TOKENS_FILE`. Pass `token`,
`tokens_file`, or `calibration_set_id` to configure the session explicitly.
`iqm.default` also reads the endpoint and quantum computer environment variables
listed in the [Qiskit guide](qiskit.md); named devices use their manifest
settings.

Pass the same `run_request_options` mapping as in Qiskit when creating the
device.

```python
device = qp.device(
    "iqm.qdmi",
    wires=2,
    run_request_options={"active_reset_cycles": 2},
)
```

See the [IQM run-request options](qiskit.md#iqm-run-request-options).

## Run a QNode

```{code-cell} ipython3
:tags: [skip-execution]

@qp.qnode(device, shots=1000)
def bell():
    qp.Hadamard(0)
    qp.CNOT([0, 1])
    return qp.sample(wires=[0, 1])


samples = bell()
```

## Supported scope

MQT Core compiles circuits for the selected device, including routing through
computational resonators. Execution uses finite shots. See the
[MQT Core PennyLane guide](https://mqt.readthedocs.io/projects/core/latest/qdmi/pennylane_device.html)
for supported operations, measurements, and optional Catalyst integration.
