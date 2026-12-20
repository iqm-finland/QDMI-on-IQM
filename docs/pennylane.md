---
file_format: mystnb
kernelspec:
  name: python3
language_info:
  name: python
---

# PennyLane

Use the [catalogue ID](device_catalog.md) as the PennyLane device name. The IQM
plugin selects the corresponding Resonance backend.

## Install

For PennyLane 2, use CPython 3.12–3.14 without free threading. Check
[platform support](https://mqt.readthedocs.io/projects/core/latest/qdmi/pennylane_device.html#supported-platforms-and-pennylane-classic)
before installing the extra.

```console
uv pip install "iqm-qdmi[pennylane2]"
```

For PennyLane Classic, install `iqm-qdmi[pennylane]` and use
`import pennylane as qp`. Both versions use the same device names.

## Configure a device

Select a device from the
[installed catalogue](device_catalog.md#device-catalogue). The Emerald mock runs
on IQM Resonance and requires
[authentication](configuration.md#authentication-methods).

```{code-cell} ipython3
import pennylane2 as qp
```

```{code-cell} ipython3
:tags: [skip-execution]

device = qp.device("iqm.emerald.mock", wires=2)
```

To select a backend by alias or UUID, use `iqm.default` and pass
`backend="emerald:mock"` or the quantum computer UUID as `backend`.

Pass `token`, `tokens_file`, or `calibration_set_id` to configure the session
explicitly. See [backend selection](configuration.md#select-a-backend) for
endpoint and backend defaults.

Pass [IQM run-request options](usage.md#submitting-jobs) when creating the
device. For example, add `run_request_options={"active_reset_cycles": 2}` to
request two reset cycles for each execution.

To [reuse an open session](configuration.md#reuse-a-session), pass the QDMI
device to `qp.device("iqm.default", device=opened_device, wires=2)`. You can
also use its catalogue ID as the plugin name. Omit connection settings when
reusing a device.

For
[compilation options](https://mqt.readthedocs.io/projects/core/latest/qdmi/pennylane_device.html#compiler-options-and-compiled-programs)
or
[job parameters shared across SDKs](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#reuse-a-device-across-sdks),
use MQT Core's generic plugin,
`qp.device("mqt.qdmi", device=opened_device, wires=2)`.

## Run a QNode

```{code-cell} ipython3
:tags: [skip-execution]

@qp.qnode(device, shots=1000)
def bell():
    qp.Hadamard(0)
    qp.CNOT([0, 1])
    return qp.counts(wires=[0, 1])


print(bell())
```

On an ideal simulator, you should get roughly 500 shots each for `00` and `11`.

## Execution options

MQT Core compiles circuits for the selected device, including routing through
computational resonators. Execution uses finite shots. See the
[MQT Core PennyLane guide](https://mqt.readthedocs.io/projects/core/latest/qdmi/pennylane_device.html)
for supported operations, measurements, and optional Catalyst integration.
