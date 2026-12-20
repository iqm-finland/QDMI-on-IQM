<p align="center">
  <a href="https://www.iqm.tech">
   <picture>
     <source media="(prefers-color-scheme: dark)" srcset="https://github.com/iqm-finland/QDMI-on-IQM/raw/refs/heads/main/docs/_static/iqm_logo_dark.svg">
     <img src="https://github.com/iqm-finland/QDMI-on-IQM/raw/refs/heads/main/docs/_static/iqm_logo.svg" alt="IQM Logo" width="40%">
   </picture>
  </a>
</p>

# QDMI on IQM

[![PyPI](https://img.shields.io/pypi/v/iqm-qdmi?logo=pypi&style=flat-square)](https://pypi.org/project/iqm-qdmi/)
[![Apache 2.0 with LLVM exception](https://img.shields.io/static/v1?logo=Apache&label=License&message=Apache%202.0%20with%20LLVM%20exception&color=informational&style=flat-square)](https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE)
[![C++20](https://img.shields.io/static/v1?logo=cplusplus&label=C%2B%2B&message=20&color=informational&style=flat-square)](https://isocpp.org/)
[![CMake](https://img.shields.io/static/v1?logo=CMake&label=CMake&message=3.28%2B&color=informational&style=flat-square)](https://cmake.org/)
[![CI](https://img.shields.io/github/actions/workflow/status/iqm-finland/QDMI-on-IQM/CI.yml?branch=main&style=flat-square&logo=github&label=CI)](https://github.com/iqm-finland/QDMI-on-IQM/actions/workflows/CI.yml)
[![codecov](https://img.shields.io/codecov/c/github/iqm-finland/QDMI-on-IQM?style=flat-square&logo=codecov)](https://codecov.io/gh/iqm-finland/QDMI-on-IQM)

**QDMI on IQM** is IQM's official, production-ready implementation of the
[Quantum Device Management Interface (QDMI)](https://github.com/Munich-Quantum-Software-Stack/qdmi)—a
vendor-neutral C/C++ API for quantum hardware. It connects HPC schedulers,
middleware, and Python toolchains to IQM processors through a single, stable
interface, handling session management, calibration queries, and job lifecycle
transparently.

<p align="center">
  <a href="https://iqm-finland.github.io/QDMI-on-IQM/">
  <img width=30% src="https://img.shields.io/badge/documentation-blue?style=for-the-badge&logo=read%20the%20docs" alt="Documentation" />
  </a>
</p>

## Installation

The easiest way to get started is via the Python package, which ships
pre-compiled binaries for Linux, macOS, and Windows:

```console
uv pip install iqm-qdmi
```

For C++ projects, integrate the library via CMake's `FetchContent` or install it
through [Spack](https://iqm-finland.github.io/QDMI-on-IQM/spack_guide.html) on
HPC clusters.

The
[SDK guides](https://iqm-finland.github.io/QDMI-on-IQM/index.html#choose-your-sdk)
show how to install the dependencies for your SDK and select a device with
[MQT Core 4.3](https://mqt.readthedocs.io/projects/core/latest/qdmi/index.html).

## Where to start

| I want to…                                   | Start here                                                                                    |
| -------------------------------------------- | --------------------------------------------------------------------------------------------- |
| Install the Python package or native library | [Installation](https://iqm-finland.github.io/QDMI-on-IQM/installation.html)                   |
| Connect to IQM Resonance or a local server   | [Configuration](https://iqm-finland.github.io/QDMI-on-IQM/configuration.html)                 |
| Choose a backend                             | [Device catalogue](https://iqm-finland.github.io/QDMI-on-IQM/device_catalog.html)             |
| Run a circuit                                | [Qiskit](https://iqm-finland.github.io/QDMI-on-IQM/qiskit.html)                               |
| Run a QNode                                  | [PennyLane](https://iqm-finland.github.io/QDMI-on-IQM/pennylane.html)                         |
| Sample a kernel                              | [CUDA-Q](https://iqm-finland.github.io/QDMI-on-IQM/cudaq.html)                                |
| Check supported inputs and results           | [Capabilities and limitations](https://iqm-finland.github.io/QDMI-on-IQM/capabilities.html)   |
| Locate the installed files                   | [Python package](https://iqm-finland.github.io/QDMI-on-IQM/python_package.html)               |
| Submit a job and retrieve results            | [Native device usage](https://iqm-finland.github.io/QDMI-on-IQM/usage.html)                   |
| Diagnose a failure or recover a job          | [Troubleshooting](https://iqm-finland.github.io/QDMI-on-IQM/troubleshooting.html)             |
| Run a job on a cluster                       | [Slurm integration](https://iqm-finland.github.io/QDMI-on-IQM/slurm.html)                     |
| Run benchmark or chemistry workloads         | [Examples](https://iqm-finland.github.io/QDMI-on-IQM/examples.html)                           |
| Install with Spack                           | [Spack guide](https://iqm-finland.github.io/QDMI-on-IQM/spack_guide.html)                     |
| Compare options for an HPC site              | [Integration scenarios](https://iqm-finland.github.io/QDMI-on-IQM/integration_scenarios.html) |
| Set up cluster access                        | [Administrator guide](https://iqm-finland.github.io/QDMI-on-IQM/admin_guide.html)             |
| Build and test the provider                  | [Development and testing](https://iqm-finland.github.io/QDMI-on-IQM/development.html)         |
| Contribute a change                          | [Contributing](https://iqm-finland.github.io/QDMI-on-IQM/contributing.html)                   |

## Contributing

Contributions are welcome — bug reports, documentation improvements, and new
features alike. See the
[Contributing Guide](https://iqm-finland.github.io/QDMI-on-IQM/contributing.html)
for the development workflow, coding standards, and pull request process.

## License

This project is licensed under the **Apache License 2.0 with LLVM exception**.
See [LICENSE](https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE) for
the license text.
