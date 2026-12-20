# QDMI on IQM

**QDMI on IQM** is IQM’s official implementation of the
[Quantum Device Management Interface (QDMI)](https://github.com/Munich-Quantum-Software-Stack/qdmi).
The C++20 library uses the
[IQM Server API](https://resonance.iqm.tech/docs/api-reference) to query
calibrations, submit circuits, and retrieve results.

## Choose your SDK

Set `IQM_TOKEN` or `IQM_TOKENS_FILE` as described under
[authentication methods](usage.md#authentication-methods). The Emerald mock runs
on IQM Resonance and requires an account.

| SDK                       | What you can do                                                             |
| ------------------------- | --------------------------------------------------------------------------- |
| [Qiskit](qiskit.md)       | Compile for a calibrated backend and set IQM run-request options.           |
| [PennyLane](pennylane.md) | Run finite-shot QNodes, including on devices with computational resonators. |
| [CUDA-Q](cudaq.md)        | Sample a kernel on a Resonance mock or on hardware.                         |

To try your SDK locally without an account, follow the
[MQT Core 4.3 SDK guides](https://mqt.readthedocs.io/projects/core/latest/qdmi/index.html#sdk-adapters)
and run the Bell circuit on the DDSIM simulator.

## Where to start

| I want to…                                                       | Start here                                                 |
| :--------------------------------------------------------------- | :--------------------------------------------------------- |
| Run end-to-end example workloads (benchmarks, quantum chemistry) | [Examples](examples.md)                                    |
| Integrate the C++ library directly                               | [Usage Guide](usage.md)                                    |
| Integrate with **Slurm** on an HPC cluster                       | [IQM on Slurm](slurm.md)                                   |
| Install via **Spack** on an HPC cluster                          | [Spack Guide](spack_guide.md)                              |
| Understand the Python package and its entry points               | [Python Package](python_package.md)                        |
| Compare integration options for my HPC site                      | [Integration Scenarios Analysis](integration_scenarios.md) |
| Stand up IQM access on a Slurm cluster as an administrator       | [Administrator Guide](admin_guide.md)                      |
| Contribute to the project                                        | [Contributing](contributing.md)                            |

```{toctree}
:maxdepth: 1
:caption: User Guide

qiskit
pennylane
cudaq
Examples <examples>
Native device usage <usage>
iteration-mode
python_package
slurm

spack_guide

CHANGELOG
```

```{toctree}
:maxdepth: 1
:caption: Administrator Guide

integration_scenarios
admin_guide
```

```{toctree}
:maxdepth: 1
:caption: Developer Guide

dependencies
contributing
support
security
```

```{toctree}
:maxdepth: 1
:caption: API reference

C/C++ API reference <c-cpp-api>
Python API reference <python-api/iqm/qdmi/index>
```
