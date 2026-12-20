# Installation

## Python package

The base package requires Python 3.11.5 or later. Choose
[Qiskit](qiskit.md#install), [PennyLane](pennylane.md#install), or
[CUDA-Q](cudaq.md#install) to check platform support and install your SDK, the
provider, and MQT Core 4.3 in one command.

For direct access to QDMI from Python, install the `mqt-core` extra.

```console
uv pip install "iqm-qdmi[mqt-core]"
```

If you only need the native library, headers, CMake files, and device catalogue,
install `iqm-qdmi` without extras. For cluster installations, see the
[Spack guide](spack_guide.md).

## Check the installation

Run `iqm-qdmi --catalog_path` to locate the installed
[device catalogue](device_catalog.md). This works with the base package.

With MQT Core 4.3 in the same environment, you can also list device IDs without
credentials or network access.

```console
mqt-core compile --qdmi-list-devices
```

If you see `iqm.emerald.mock`, the driver found the device definition.
[Configure access](configuration.md) before opening a remote session. If the ID
is missing, see [Troubleshooting](troubleshooting.md).

## Prebuilt C++ device

Download the `iqm-qdmi-device_*.tar.gz` archive for your operating system and
CPU from the [Releases page] and extract it. Set `CMAKE_PREFIX_PATH` to the
extracted `iqm-qdmi-device/` directory when configuring your project.

```cmake
find_package(iqm-qdmi-device CONFIG REQUIRED)
target_link_libraries(my-application PRIVATE iqm-qdmi-device)
```

On Windows, add the archive's `bin/` directory to `PATH` before running your
application. Linux archives require glibc 2.28 or newer, and macOS archives
require macOS 13.3 or newer.

## Build from source

Follow the [native build instructions](development.md#working-on-the-c-library)
to configure and test a checkout. Install the release build into a prefix you
can write to.

```console
cmake --install build/release --prefix /path/to/install
```

## MQT Core integration

To use MQT Core's C++ wrapper,
[build MQT Core from source](https://mqt.readthedocs.io/projects/core/latest/installation.html#integrating-mqt-core-into-your-project)
and install the `Development` component. For an existing executable target
`my_app`, copy the driver, device library, and manifest together.

```cmake
find_package(mqt-core 4.3 CONFIG REQUIRED COMPONENTS Development)
find_package(iqm-qdmi-device CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE MQT::CoreQDMI)
mqt_copy_qdmi_runtime(my_app iqm-qdmi-device)
```

The provider target identifies the manifest through `QDMI_MANIFEST_NAME`. Keep
the manifest beside the library when you move it. See
[native applications](https://mqt.readthedocs.io/projects/core/latest/qdmi/configuration.html#native-applications)
for driver discovery and runtime files.

Python discovers the installed catalogue automatically. For a native
installation outside the driver's search paths, set `MQT_CORE_QDMI_CONFIG_FILE`
to the catalogue path before opening a device.

```bash
export MQT_CORE_QDMI_CONFIG_FILE="$(iqm-qdmi --catalog_path)"
```

The same path is available as `iqm.qdmi.IQM_QDMI_CATALOG_PATH` in Python. See
[device discovery](https://mqt.readthedocs.io/projects/core/latest/qdmi/configuration.html#installed-device-manifests)
for details.

[Releases page]: https://github.com/iqm-finland/QDMI-on-IQM/releases
