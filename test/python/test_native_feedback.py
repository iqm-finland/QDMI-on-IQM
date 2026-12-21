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

"""Native IQM JSON feedback through the Python QDMI client."""

from __future__ import annotations

import json
from math import pi
from typing import Any

import pytest
from mqt.core.qdmi import ProgramFormat

from iqm.qdmi import open_device


@pytest.mark.parametrize("offline_service", ["sparse_line"], indirect=True)
def test_native_feedback(offline_service: str, offline_submissions: list[dict[str, Any]]) -> None:
    """Submit the documented feedback circuit and retrieve both measurements."""
    device = open_device(base_url=offline_service)
    circuit = {
        "name": "feedback",
        "instructions": [
            {"name": "prx", "locus": ["QB1"], "args": {"angle": pi, "phase": 0.0}},
            {"name": "measure", "locus": ["QB1"], "args": {"key": "source", "feedback_key": "f"}},
            {
                "name": "cc_prx",
                "locus": ["QB3"],
                "args": {"angle": pi, "phase": 0.0, "feedback_qubit": "QB1", "feedback_key": "f"},
            },
            {"name": "measure", "locus": ["QB3"], "args": {"key": "target"}},
        ],
    }
    job = device.submit_job(json.dumps(circuit), ProgramFormat.IQM_JSON, num_shots=128)
    assert job.wait()
    assert job.get_counts() == {"00": 128}
    assert job.get_shots() == ["00"] * 128
    (submission,) = offline_submissions
    assert submission["circuits"] == [circuit]
