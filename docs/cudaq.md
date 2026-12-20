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

To select a calibration with the standard CUDA-Q wheel, pass its UUID as a
string when you open the session.

```python
from iqm.qdmi.constants import SessionParameter

set_target(
    "iqm.emerald",
    session_parameters={
        "custom_parameters": {SessionParameter.CALIBRATION_SET_ID: calibration_id},
    },
)
```

Leave out the override to let the device select a calibration. To request a
reserved timeslot, pass `job_custom1='{"use_timeslot":true}'` to `set_target`.
This argument takes [IQM run-request options](usage.md#submitting-jobs) as a
JSON string.

## Set a request timeout

With the standard CUDA-Q wheel, you can limit each request to 30 seconds.

```python
set_target("iqm.emerald.mock", session_parameters={"request_timeout_ms": 30_000})
```

With the native QDMI target, set the timeout in the device manifest. See
[CUDA-Q in MQT Core](https://mqt.readthedocs.io/projects/core/latest/qdmi/cudaq.html#set-session-and-job-parameters)
for session and job parameters.
