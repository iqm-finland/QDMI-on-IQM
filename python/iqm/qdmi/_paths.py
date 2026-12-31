# Copyright (c) 2025 - 2026 IQM Finland Oy
# All rights reserved.
#
# Licensed under the Apache License v2.0 with LLVM Exceptions (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations under
# the License.
#
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Install paths and the default device ID for the packaged IQM catalogue."""

import sys
from importlib.metadata import distribution
from pathlib import Path

_TARGET = "iqm-qdmi-device"


def library_path(data: Path, platform: str) -> Path:
    """Find the device library in the first installed platform directory.

    Returns:
        The unique IQM library path.

    Raises:
        FileNotFoundError: The directory contains no matching library.
        RuntimeError: More than one IQM library matches.
    """
    if platform == "win32":
        directory = data / "bin"
        pattern = f"*{_TARGET}.dll"
    else:
        directory = data / "lib"
        if not directory.exists():
            directory = data / "lib64"
        pattern = f"lib{_TARGET}*.dylib" if platform == "darwin" else f"lib{_TARGET}.so*"

    libraries = sorted(path for path in directory.glob(pattern) if path.is_file())
    if not libraries:
        msg = f"No IQM QDMI library found in: {directory}"
        raise FileNotFoundError(msg)
    if len(libraries) > 1:
        msg = f"Multiple IQM QDMI libraries found in {directory}: {', '.join(map(str, libraries))}"
        raise RuntimeError(msg)
    return libraries[0]


_headers = distribution("iqm-qdmi").locate_file("iqm/qdmi/data/include/iqm_qdmi")
IQM_QDMI_INCLUDE_DIR = Path(str(_headers)).resolve(strict=True).parent
_DATA = IQM_QDMI_INCLUDE_DIR.parent
IQM_QDMI_DEVICE_ID = "iqm.default"
IQM_QDMI_LIBRARY_PATH = library_path(_DATA, sys.platform)
IQM_QDMI_CATALOG_PATH = IQM_QDMI_LIBRARY_PATH.with_name(f"{_TARGET}.qdmi.json").resolve(strict=True)
IQM_QDMI_CMAKE_DIR = (_DATA / "share" / "cmake").resolve(strict=True)
