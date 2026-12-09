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

from mqt.core.qdmi import CustomProperty, builtin_driver

from iqm.qdmi import (
    IQM_QDMI_CATALOG_PATH,
    IQM_QDMI_CMAKE_DIR,
    IQM_QDMI_DEVICE_ID,
    IQM_QDMI_INCLUDE_DIR,
    IQM_QDMI_LIBRARY_PATH,
    IQM_QDMI_PREFIX,
)
from iqm.qdmi.constants import JobResult


def test_qdmi_device_metadata() -> None:
    """Test the stable device metadata used by native and Python consumers."""
    assert IQM_QDMI_DEVICE_ID == "iqm.default"
    assert IQM_QDMI_PREFIX == "IQM"
    assert JobResult.CALIBRATION_SET_ID is CustomProperty.CUSTOM1


def test_include_dir_exists() -> None:
    """Test that IQM_QDMI_INCLUDE_DIR exists and is a directory."""
    assert IQM_QDMI_INCLUDE_DIR.exists()
    assert IQM_QDMI_INCLUDE_DIR.is_dir()
    assert "include" in str(IQM_QDMI_INCLUDE_DIR)


def test_include_dir_has_iqm_qdmi_headers() -> None:
    """Test that the include directory contains IQM QDMI headers."""
    iqm_qdmi_include = IQM_QDMI_INCLUDE_DIR / "iqm_qdmi"
    assert iqm_qdmi_include.exists()
    assert iqm_qdmi_include.is_dir()


def test_cmake_dir_exists() -> None:
    """Test that IQM_QDMI_CMAKE_DIR exists and is a directory."""
    assert IQM_QDMI_CMAKE_DIR.exists()
    assert IQM_QDMI_CMAKE_DIR.is_dir()
    assert "cmake" in str(IQM_QDMI_CMAKE_DIR)


def test_installed_library_loads() -> None:
    """Load the packaged device library and resolve its QDMI entry point."""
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
    """Publish each Resonance preset and discover it without opening devices."""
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
    assert set(aliases) <= set(builtin_driver.registered_device_ids())
    for device in devices:
        assert device["prefix"] == IQM_QDMI_PREFIX
        assert (manifest.parent / device["library"]).resolve() == IQM_QDMI_LIBRARY_PATH.resolve()
        assert device["session"]["base-url"] == "https://resonance.iqm.tech"
        assert device["session"].get("custom2") == aliases[device["id"]]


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
