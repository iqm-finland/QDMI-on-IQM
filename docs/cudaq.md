# CUDA-Q

Use `set_target("iqm.emerald.mock")` from MQT Core 4.3 to select the Emerald
mock on IQM Resonance. Then call `cudaq.sample` to run your kernel.

## Install

```console
uv pip install iqm-qdmi "mqt-core[cudaq]>=4.3"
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

The device selects a calibration when the session opens. To request a reserved
timeslot, pass `job_custom1='{"use_timeslot":true}'` to `set_target`. This
argument takes [IQM run-request options](usage.md#submitting-jobs) as a JSON
string.

For a per-request timeout, use MQT Core's
[session settings](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#set-session-parameters).
See
[CUDA-Q in MQT Core](https://mqt.readthedocs.io/projects/core/latest/qdmi/cudaq.html)
for supported platforms, measurement order, and the native QDMI target.
