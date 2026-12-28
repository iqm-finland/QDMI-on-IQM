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

"""Regression tests for the standalone H2 example with its optional dependencies."""

from __future__ import annotations

from importlib import import_module

import numpy as np
import pytest
from qiskit.quantum_info import Statevector


def test_h2_excitations_and_selected_energy() -> None:
    """Check spin ordering and the one- and two-determinant total energies."""
    pytest.importorskip("ffsim")
    qsci = import_module("examples.qsci_h2")

    ansatz, observable, repulsion = qsci.build_h2_problem()
    for angles, state in zip([np.zeros(3), *np.eye(3) * np.pi / 2], ("0101", "0110", "1001", "1010"), strict=True):
        result = Statevector(ansatz.assign_parameters(angles))
        assert result.equiv(Statevector.from_label(state))

    counts = {"0000": 100, "0101": 80, "1010": 20}
    assert qsci.postprocess_counts(observable, counts, cutoff=1) + repulsion == pytest.approx(-1.066109)
    assert qsci.postprocess_counts(observable, counts, cutoff=2) + repulsion == pytest.approx(-1.101150)
