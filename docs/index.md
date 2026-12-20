# QDMI on IQM

**QDMI on IQM** is IQM’s official implementation of the
[Quantum Device Management Interface (QDMI)](https://github.com/Munich-Quantum-Software-Stack/qdmi).
The C++20 library uses the
[IQM Server API](https://resonance.iqm.tech/docs/api-reference) to query
calibrations, submit circuits, and retrieve results.

## Choose your SDK

Set `IQM_TOKEN` or `IQM_TOKENS_FILE` as described under
[authentication methods](configuration.md#authentication-methods). The Emerald
mock runs on IQM Resonance and requires an account.

| SDK                       | What you can do                                                             |
| ------------------------- | --------------------------------------------------------------------------- |
| [Qiskit](qiskit.md)       | Compile for a calibrated backend and set IQM run-request options.           |
| [PennyLane](pennylane.md) | Run finite-shot QNodes, including on devices with computational resonators. |
| [CUDA-Q](cudaq.md)        | Sample a kernel on a Resonance mock or on hardware.                         |

To try your SDK locally without an account, follow the
[MQT Core 4.3 SDK guides](https://mqt.readthedocs.io/projects/core/latest/qdmi/index.html#sdk-adapters)
and run the Bell circuit on the DDSIM simulator. If you already have an open IQM
device, you can [reuse its session](configuration.md#reuse-a-session) when
switching SDKs.

## Where to start

| I want to…                                   | Start here                                        |
| -------------------------------------------- | ------------------------------------------------- |
| Install the Python package or native library | [Installation](installation.md)                   |
| Connect to IQM Resonance or a local server   | [Configuration](configuration.md)                 |
| Choose a backend                             | [Device catalogue](device_catalog.md)             |
| Check supported inputs and results           | [Capabilities and limitations](capabilities.md)   |
| Locate the installed files                   | [Python package](python_package.md)               |
| Submit a job and retrieve results            | [Native device usage](usage.md)                   |
| Diagnose a failure or recover a job          | [Troubleshooting](troubleshooting.md)             |
| Run a job on a cluster                       | [Slurm integration](slurm.md)                     |
| Run benchmark or chemistry workloads         | [Examples](examples.md)                           |
| Install with Spack                           | [Spack guide](spack_guide.md)                     |
| Compare options for an HPC site              | [Integration scenarios](integration_scenarios.md) |
| Set up cluster access                        | [Administrator guide](admin_guide.md)             |
| Build and test the provider                  | [Development and testing](development.md)         |
| Contribute a change                          | [Contributing](contributing.md)                   |

<!-- rumdl-disable MD040 -->

```{toctree}
:maxdepth: 1
:caption: User Guide

installation
Configuration <configuration>
Device catalogue <device_catalog>
qiskit
pennylane
cudaq
python_package
Native device usage <usage>
capabilities
slurm
troubleshooting
Examples <examples>
spack_guide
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
Development and testing <development>
contributing
```

```{toctree}
:maxdepth: 1
:caption: API reference

C/C++ API reference <c-cpp-api>
Python API reference <python-api/iqm/qdmi/index>
```

```{toctree}
:maxdepth: 1
:caption: Project information

CHANGELOG
support
security
```

<!-- rumdl-enable MD040 -->
