# Installation

## Python package

Install the native library, headers, and device catalogue with Python 3.11.5 or
later.

```console
uv pip install iqm-qdmi
```

[Choose your SDK](index.md#choose-your-sdk) to install Qiskit, PennyLane, or
CUDA-Q. For cluster installations, see the [Spack guide](spack_guide.md).

For direct access to QDMI from Python, install `iqm-qdmi[mqt-core]`. Each SDK
extra already includes MQT Core.

## Check the installation

Run `iqm-qdmi --catalog_path` to locate the installed manifest. With MQT Core
4.3 installed in the same environment, you can also list
[configured devices](device_catalog.md) without credentials or network access.

```console
mqt-core compile --qdmi-list-devices
```

Look for `iqm.emerald.mock`. A listed ID tells you that the driver found a
definition. [Configure access](configuration.md) before opening a remote device.
If the ID is missing, see [Troubleshooting](troubleshooting.md).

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

The installed CMake target identifies its device manifest through
`QDMI_MANIFEST_NAME`. The manifest contains stable device IDs, session defaults,
the symbol prefix and relative library path. Use MQT Core to copy the device
library and manifest beside your executable. This integration requires CMake
3.28 or later.

The C++ example requires MQT Core installed from source, with its `Development`
component and a matching LLVM SDK. Follow the [MQT Core installation guide] for
the build and install steps.

```cmake
find_package(mqt-core 4.3 CONFIG REQUIRED COMPONENTS Development)
find_package(iqm-qdmi-device CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE MQT::CoreQDMI)
mqt_copy_qdmi_runtime(my_app iqm-qdmi-device)
```

The helper copies the MQT Core QDMI driver, device library, and manifest beside
the application. The driver resolves relative library paths from the manifest
directory.

Python discovers the installed catalogue automatically. For a native
installation outside the driver's search paths, set `MQT_CORE_QDMI_CONFIG_FILE`
to the catalogue path before opening a device.

```bash
export MQT_CORE_QDMI_CONFIG_FILE="$(iqm-qdmi --catalog_path)"
```

The same path is available as `iqm.qdmi.IQM_QDMI_CATALOG_PATH` in Python. See
[device discovery](https://mqt.readthedocs.io/projects/core/latest/qdmi/configuration.html#installed-device-manifests)
for details.

[MQT Core installation guide]: https://mqt.readthedocs.io/projects/core/latest/installation.html#integrating-mqt-core-into-your-project
[Releases page]: https://github.com/iqm-finland/QDMI-on-IQM/releases
