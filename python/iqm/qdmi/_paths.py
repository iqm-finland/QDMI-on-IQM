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

_headers = distribution("iqm-qdmi").locate_file("iqm/qdmi/data/include/iqm_qdmi")
IQM_QDMI_INCLUDE_DIR = Path(str(_headers)).resolve(strict=True).parent
_DATA = IQM_QDMI_INCLUDE_DIR.parent
_TARGET = "iqm-qdmi-device"

if sys.platform == "win32":
    _lib_dir = _DATA / "bin"
    _pattern = f"*{_TARGET}.dll"
else:
    _lib_dir = _DATA / "lib"
    if not _lib_dir.exists():
        _lib_dir = _DATA / "lib64"
    _pattern = f"lib{_TARGET}*.dylib" if sys.platform == "darwin" else f"lib{_TARGET}.so*"

IQM_QDMI_CATALOG_PATH = (_lib_dir / f"{_TARGET}.qdmi.json").resolve(strict=True)
IQM_QDMI_DEVICE_ID = "iqm.default"

_libraries = sorted(path for path in _lib_dir.glob(_pattern) if path.is_file())
if not _libraries:
    msg = f"No IQM QDMI library found in: {_lib_dir}"
    raise FileNotFoundError(msg)
if len(_libraries) > 1:
    msg = f"Multiple IQM QDMI libraries found in {_lib_dir}: {', '.join(map(str, _libraries))}"
    raise RuntimeError(msg)
IQM_QDMI_LIBRARY_PATH = _libraries[0]
IQM_QDMI_CMAKE_DIR = (_DATA / "share" / "cmake").resolve(strict=True)
