---
file_format: mystnb
kernelspec:
  name: python3
language_info:
  name: python
---

# Device catalogue

The catalogue defines the following Resonance connections:

| System  | Hardware stable ID | Mock stable ID     |
| ------- | ------------------ | ------------------ |
| Garnet  | `iqm.garnet`       | `iqm.garnet.mock`  |
| Emerald | `iqm.emerald`      | `iqm.emerald.mock` |
| Sirius  | `iqm.sirius`       | `iqm.sirius.mock`  |

These definitions use `https://resonance.iqm.tech` and select the corresponding
alias, such as `emerald` or `emerald:mock`. Mocks also run on Resonance and use
its authentication. `iqm.default` remains available for custom connections and
environment-based selection.

List configured IDs offline. [Configure authentication](configuration.md) before
opening the Emerald mock.

```{code-cell} ipython3
from mqt.core.qdmi import builtin_driver as qdmi_driver

print(qdmi_driver.registered_device_ids())
```

```{code-cell} ipython3
:tags: [skip-execution]

device = qdmi_driver.open_device("iqm.emerald.mock", request_timeout_ms=30_000)
```

An explicit configuration augments built-in and installed device definitions and
overrides definitions with the same stable ID. See
[Choose your SDK](index.md#choose-your-sdk) for Qiskit, PennyLane, and CUDA-Q,
and the [Python package](python_package.md) for device queries.

## Migrating backend selection

Use the same UUID or alias with the new selector. For example, replace
`open_device(qc_alias="emerald:mock")` with
`open_device(backend="emerald:mock")`.

| Interface                     | Removed                           | Replacement                             |
| ----------------------------- | --------------------------------- | --------------------------------------- |
| QDMI session                  | `CUSTOM1` (ID), `CUSTOM2` (alias) | `QDMI_DEVICE_SESSION_PARAMETER_BACKEND` |
| Catalogue session             | `custom1`, `custom2`              | `backend`                               |
| Python adapters and offloader | `qc_id`, `qc_alias`               | `backend`                               |
| Sampler and estimator         | `--qc-id`, `--qc-alias`           | `--backend`                             |
| Environment                   | `IQM_QC_ID`, `IQM_QC_ALIAS`       | `IQM_QUANTUM_COMPUTER`                  |

Update existing environments before submitting jobs. The device ignores the
removed variables, so leaving them unchanged can select the first computer
returned by the server.
