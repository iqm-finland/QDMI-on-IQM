# CUDA-Q

Use `set_target("iqm.emerald.mock")` from MQT Core 4.3 to select the Emerald
mock on IQM Resonance. Then call `cudaq.sample` to run your kernel.

## Install

Check
[CUDA-Q platform support](https://mqt.readthedocs.io/projects/core/latest/qdmi/cudaq.html#install)
before installing the extra.

```console
uv pip install "iqm-qdmi[cudaq]"
```

Set `IQM_TOKEN` or `IQM_TOKENS_FILE` as described under
[authentication methods](configuration.md#authentication-methods). The Emerald
mock runs on IQM Resonance and requires an account.

## Sample a kernel

This example sends 100 shots to the Emerald mock. The kernel flips one qubit and
measures it. On an ideal simulator, all 100 shots give `1`.

```python
import cudaq
from mqt.core.plugins.cudaq import set_target


@cudaq.kernel
def flip():
    q = cudaq.qubit()
    x(q)
    mz(q)


set_target("iqm.emerald.mock")
counts = cudaq.sample(flip, shots_count=100)
print(dict(counts.items()))
```

## Configure the job

To use hardware, replace `iqm.emerald.mock` with `iqm.emerald`. Check your
allocation before submitting. See the
[IQM catalogue](device_catalog.md#device-catalogue) for other hardware and mock
IDs.

With the standard wheel, pass an
[open IQM device](configuration.md#reuse-a-session) to `set_target`. For
example, to run during a reserved timeslot with a specific calibration, supply
its UUID as `calibration_id`.

```python
from iqm.qdmi import job_parameters, open_device

device = open_device("iqm.emerald", calibration_set_id=calibration_id)
parameters = job_parameters(run_request_options={"use_timeslot": True})
set_target(device, job_parameters=parameters)
```

Omit `calibration_set_id` to use the default calibration. Omit `use_timeslot`
unless you have a reservation. The native target accepts the same
[run-request options](usage.md#submitting-jobs) with a device ID, for example
`set_target("iqm.emerald", job_parameters=parameters)`. To pin a calibration on
the native target, set it in the device manifest.

## Set a request timeout

With the standard wheel, set `request_timeout_ms` when you
[open the device](configuration.md#reuse-a-session) or pass it in
[`session_parameters`](https://mqt.readthedocs.io/projects/core/latest/qdmi/cudaq.html#set-session-and-job-parameters)
when selecting a device by ID. The native target reads the timeout from the
device manifest.
