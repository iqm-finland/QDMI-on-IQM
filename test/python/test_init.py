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

"""Tests for the Python distribution of the IQM QDMI device library."""

from __future__ import annotations

import ctypes
import json
import subprocess
import sys
from importlib.metadata import distribution
from pathlib import Path

import pytest

from iqm.qdmi import (
    IQM_QDMI_CATALOG_PATH,
    IQM_QDMI_CMAKE_DIR,
    IQM_QDMI_DEVICE_ID,
    IQM_QDMI_INCLUDE_DIR,
    IQM_QDMI_LIBRARY_PATH,
    IQM_QDMI_PREFIX,
)
from iqm.qdmi._paths import library_path  # ruff: ignore[import-private-name] Test foreign wheel layouts.


def test_qdmi_device_metadata() -> None:
    """Test the stable device metadata used by native and Python consumers."""
    assert IQM_QDMI_DEVICE_ID == "iqm.default"
    assert IQM_QDMI_PREFIX == "IQM"


def test_installed_headers_and_cmake() -> None:
    """Check the files used by C and CMake consumers."""
    assert IQM_QDMI_INCLUDE_DIR.name == "include"
    assert (IQM_QDMI_INCLUDE_DIR / "iqm_qdmi" / "device.h").is_file()
    assert IQM_QDMI_CMAKE_DIR.name == "cmake"
    package = IQM_QDMI_CMAKE_DIR / "iqm-qdmi-device"
    assert (package / "iqm-qdmi-device-config.cmake").is_file()


def test_windows_library(tmp_path: Path) -> None:
    """Ignore adjacent catalogue and symbol files when locating the DLL."""
    directory = tmp_path / "bin"
    directory.mkdir()
    (directory / "iqm-qdmi-device.qdmi.json").touch()
    (directory / "iqm-qdmi-device.pdb").touch()
    with pytest.raises(FileNotFoundError):
        library_path(tmp_path, "win32")
    dll = directory / "iqm-qdmi-device.dll"
    dll.touch()
    assert library_path(tmp_path, "win32") == dll


def test_lib64_fallback(tmp_path: Path) -> None:
    """Use lib64 only when lib is absent."""
    library = tmp_path / "lib64" / "libiqm-qdmi-device.so"
    library.parent.mkdir()
    library.touch()
    assert library_path(tmp_path, "linux") == library
    (tmp_path / "lib").mkdir()
    with pytest.raises(FileNotFoundError):
        library_path(tmp_path, "linux")


def test_ambiguous_libraries(tmp_path: Path) -> None:
    """Reject multiple IQM libraries instead of selecting one by directory order."""
    directory = tmp_path / "lib"
    directory.mkdir()
    (directory / "libiqm-qdmi-device.dylib").touch()
    (directory / "libiqm-qdmi-device.1.dylib").touch()
    with pytest.raises(RuntimeError, match="Multiple IQM QDMI libraries"):
        library_path(tmp_path, "darwin")


def test_installed_library_loads() -> None:
    """Load the exported library and resolve the device entry point."""
    assert IQM_QDMI_LIBRARY_PATH.is_file()
    assert "iqm-qdmi-device" in IQM_QDMI_LIBRARY_PATH.name
    library = ctypes.CDLL(str(IQM_QDMI_LIBRARY_PATH))
    assert callable(library.IQM_QDMI_device_initialize)


def test_paths_are_pathlib_objects() -> None:
    """Test that all path variables are pathlib.Path objects."""
    assert isinstance(IQM_QDMI_INCLUDE_DIR, Path)
    assert isinstance(IQM_QDMI_CMAKE_DIR, Path)
    assert isinstance(IQM_QDMI_LIBRARY_PATH, Path)
    assert isinstance(IQM_QDMI_CATALOG_PATH, Path)


def test_paths_are_absolute() -> None:
    """Test that all paths are absolute."""
    assert IQM_QDMI_INCLUDE_DIR.is_absolute()
    assert IQM_QDMI_CMAKE_DIR.is_absolute()
    assert IQM_QDMI_LIBRARY_PATH.is_absolute()
    assert IQM_QDMI_CATALOG_PATH.is_absolute()


def test_installed_manifest() -> None:
    """Verify the installed entry point and every packaged Resonance preset."""
    entries = [entry for entry in distribution("iqm-qdmi").entry_points if entry.group == "mqt.core.qdmi.manifests"]
    assert [(entry.name, entry.value) for entry in entries] == [("iqm", "iqm.qdmi")]
    manifest = IQM_QDMI_CATALOG_PATH
    devices = json.loads(manifest.read_text())["qdmi"]["devices"]
    aliases = {
        IQM_QDMI_DEVICE_ID: None,
        "iqm.garnet": "garnet",
        "iqm.garnet.mock": "garnet:mock",
        "iqm.emerald": "emerald",
        "iqm.emerald.mock": "emerald:mock",
        "iqm.sirius": "sirius",
        "iqm.sirius.mock": "sirius:mock",
    }
    assert len(devices) == len(aliases)
    assert {device["id"] for device in devices} == set(aliases)
    for device in devices:
        assert device["prefix"] == IQM_QDMI_PREFIX
        assert (manifest.parent / device["library"]).resolve() == IQM_QDMI_LIBRARY_PATH.resolve()
        assert device["session"]["base-url"] == "https://resonance.iqm.tech"
        assert device["session"].get("backend") == aliases[device["id"]]


def test_package_imports_without_mqt_core() -> None:
    """Keep the session and job helpers importable in a base installation."""
    subprocess.run(
        [
            sys.executable,
            "-c",
            "import sys; sys.modules['mqt'] = None; from iqm.qdmi import job_parameters, open_device",
        ],
        check=True,
    )
