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

"""Command line interface for the IQM QDMI device library."""

import argparse
import importlib.metadata
import sys

from . import IQM_QDMI_CATALOG_PATH, IQM_QDMI_CMAKE_DIR, IQM_QDMI_INCLUDE_DIR, IQM_QDMI_LIBRARY_PATH


def main() -> None:
    """Print the selected installed path or package version."""
    parser = argparse.ArgumentParser(prog="iqm-qdmi", description=__doc__)
    if sys.version_info >= (3, 14):
        parser.suggest_on_error = True
    options = parser.add_mutually_exclusive_group()
    options.add_argument("--version", action="version", version=importlib.metadata.version("iqm-qdmi"))
    for option, path, resource in (
        ("include_dir", IQM_QDMI_INCLUDE_DIR, "C and C++ headers"),
        ("cmake_dir", IQM_QDMI_CMAKE_DIR, "CMake package directory"),
        ("lib_path", IQM_QDMI_LIBRARY_PATH, "native device library"),
        ("catalog_path", IQM_QDMI_CATALOG_PATH, "device catalogue"),
    ):
        options.add_argument(f"--{option}", dest="path", action="store_const", const=path, help=resource)
    args = parser.parse_args()
    if args.path is None:
        parser.print_help()
    else:
        print(args.path)


if __name__ == "__main__":
    main()
