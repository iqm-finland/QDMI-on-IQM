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

"""Sphinx configuration."""

from __future__ import annotations

import subprocess
from importlib.metadata import version as package_version
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from sphinx.application import Sphinx
    from sphinx.config import Config

project = "QDMI on IQM"
author = "IQM Finland Oy"
project_copyright = "2025 - 2026 IQM Finland Oy"
repository = "https://github.com/iqm-finland/QDMI-on-IQM/"
version = package_version("iqm-qdmi")
release = version.split("+", maxsplit=1)[0]
language = "en"
nitpicky = True

extensions = [
    "autoapi.extension",
    "myst_nb",
    "sphinx_copybutton",
    "sphinx_design",
    "sphinx.ext.intersphinx",
    "sphinx.ext.napoleon",
    "sphinx_llm.txt",
]

source_suffix = [".rst", ".md"]
exclude_patterns = [
    "_build",
    "_static/README.md",
    "**.ipynb_checkpoints",
    "**.jupyter_cache",
    "**.jupyter_execute",
    "Thumbs.db",
    ".DS_Store",
]

myst_enable_extensions = [
    "amsmath",
    "colon_fence",
    "deflist",
    "dollarmath",
    "substitution",
]
myst_heading_anchors = 3
myst_substitutions = {"version": version}

nb_execution_mode = "force"
nb_execution_raise_on_error = True
nb_execution_show_tb = True
nb_execution_timeout = 360

autoapi_dirs = ["../python/iqm"]
autoapi_root = "python-api"
autoapi_python_use_implicit_namespaces = True
autoapi_add_toctree_entry = False
autoapi_ignore = ["*/__main__.py", "*/_version.py"]
autoapi_options = ["members", "imported-members", "show-inheritance", "show-module-summary", "undoc-members"]

add_module_names = False
toc_object_entries_show_parents = "hide"
python_use_unqualified_type_names = True
napoleon_numpy_docstring = False

# The LLM text builder reads the AutoAPI sources after the HTML build.
autoapi_keep_files = True
llms_txt_suppress_unknown_node_warnings = ["abbreviation", "caption"]

intersphinx_mapping = {
    "python": ("https://docs.python.org/3", None),
    "mqt-core": ("https://mqt.readthedocs.io/projects/core/stable", None),
    "qiskit": ("https://quantum.cloud.ibm.com/docs/api/qiskit", None),
    "numpy": ("https://numpy.org/doc/stable/", None),
    "qiskit-algorithms": ("https://qiskit-community.github.io/qiskit-algorithms", None),
}

nitpick_ignore = [("py:class", "Ellipsis")]

html_theme = "furo"
html_static_path = ["_static"] if Path(__file__).with_name("_static").is_dir() else []
html_extra_path = ["../build/docs-api/doxygen"]
html_css_files = [
    "custom.css",
    "https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.0.0/css/fontawesome.min.css",
    "https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.0.0/css/solid.min.css",
    "https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.0.0/css/brands.min.css",
]
html_theme_options = {
    "source_repository": repository,
    "source_branch": "main",
    "source_directory": "docs/",
    "navigation_with_keys": True,
    "light_logo": "iqm_logo.svg",
    "dark_logo": "iqm_logo_dark.svg",
    "footer_icons": [
        {"name": "GitHub", "url": repository, "html": "", "class": "fa-brands fa-solid fa-github fa-2x"},
        {
            "name": "PyPI",
            "url": "https://pypi.org/project/iqm-qdmi/",
            "html": "",
            "class": "fa-brands fa-solid fa-python fa-2x",
        },
    ],
}

copybutton_prompt_text = r"(?:\(\.?venv\) )?(?:\[.*\] )?\$ "
copybutton_prompt_is_regexp = True
copybutton_line_continuation_character = "\\"


def build_native_api(_app: Sphinx, _config: Config) -> None:
    """Generate the Doxygen HTML copied into the Sphinx site."""
    root = Path(__file__).resolve().parents[1]
    build = root / "build" / "docs-api"
    configure = ["-S", str(root), "-B", str(build), "-DBUILD_QDMI_DEVICE_DOCS=ON"]
    generate = ["--build", str(build), "--target", "qdmi-device-docs"]
    for args in (configure, generate):
        subprocess.run(["cmake", *args], check=True)  # ruff: ignore[subprocess-without-shell-equals-true, start-process-with-partial-path]


def setup(app: Sphinx) -> None:
    """Build the native API before Sphinx copies the generated files."""
    app.connect("config-inited", build_native_api)
