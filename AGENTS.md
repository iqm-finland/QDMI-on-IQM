# QDMI-on-IQM Agent Guide

Follow the [contribution guide](docs/contributing.md). Use
[development and testing](docs/development.md) for build and test commands and
[capabilities](docs/capabilities.md) for the supported device behavior.

## Scope and design

- Inspect the working tree and preserve unrelated changes. Keep reviews and
  audits read-only unless changes are requested. Complete authorized work
  through validation. If blocked, finish independent checks and report the gap.
- Trace a real caller through the QDMI API, IQM request and response, and result
  retrieval. Preserve released contracts and deliberate limits. Check whether a
  constraint comes only from a fixture or an unreleased design.
- Prevent unnecessary work at its source before adding a check, adapter or
  cache. Prefer existing C++20 and MQT Core facilities. Check that native and
  Python consumers can still use the device independently.
- After a substantial change, revisit the largest remaining cost or complexity.
  Test the strongest simpler alternative with a real caller. Continue within
  scope while a feasible check could materially change the decision.

## IQM contracts

- Preserve the QDMI C ABI, `IQM_` prefix and installed
  [device IDs](docs/device_catalog.md). Never let C++ exceptions cross the C
  boundary. Check handles, buffer sizes, size queries, status codes and resource
  lifetimes.
- In `src/iqm_device.cpp`, distinguish the session's calibration snapshot from
  the calibration IQM reports for a job. A retrieved job may have used a
  different calibration. Keep calibration jobs separate from circuit submission.
- Preserve the [batch contract](docs/usage.md#submitting-jobs). Programs share a
  format, shot count, calibration and job status. Return results by input index.
  For IQM JSON, the first measured bit goes on the right, regardless of site
  names. Reopening a job must not submit it again. Freeing a handle does not
  cancel remote work.
- Keep provider-specific adapters in `python/iqm/qdmi/`. Check installed
  discovery without optional frameworks. Keep shared QDMI behavior in MQT Core.
- Follow `.clang-format` and `.clang-tidy`. Use `///` for Doxygen at
  declarations, `//` for implementation comments and Google-style Python
  docstrings. Fix Ruff and ty findings at the source. Explain narrow exceptions.

## Offline validation

- Add or update tests for every code change. Extend an existing test first. Use
  local HTTP stubs in `test/unit/` and check Python behavior in `test/python/`.
  Derive expected results independently. Before removing a test, verify that the
  remaining assertions catch its regression.
- Run `cmake --preset release`, `cmake --build --preset release` and
  `ctest --preset release`. Use `-R DeviceConformance` for shared QDMI checks
  and `cmake -P test/install.cmake` for relocation and a standalone C consumer.
- Choose a Python session with `uvx nox --list`. Start with
  `uvx nox -s tests-3.14 -- -k <expression>`. Use `uvx nox -s tests minimums`
  for the matrix. Before opening or updating a PR, run the local examples with
  `uvx nox -s examples -- --backend sim`.
- For performance claims, compare end-to-end cost and output quality on the
  original workload, an independent case and one that could regress. Include the
  baseline and variation. Keep experiments outside the repository.
- Run `uvx nox -s lint` after each batch of changes. For C++ changes, match the
  [Clang checks](.github/workflows/CI.yml). Inspect the final diff and status,
  rerun affected checks after edits and distinguish local, hosted and live
  results.

## Live access

IQM mocks on Resonance use a live service. Run `test/integration/`, tests with
the `live` CTest label, `uvx nox -s live-tests`, live examples and Slurm
workflows only when the task explicitly requires them. Check authorization for
the specific backend and operation. Mock access does not authorize hardware or
calibration jobs. Never expose, print, store or commit tokens or token-file
contents.

## Documentation and contributions

- Explain the current behavior and rationale without prompts or review history.
  Update [examples](docs/examples.md) with example changes. Build with
  `uvx nox --non-interactive -s docs`. Mark cells that need credentials or Slurm
  with `:tags: [skip-execution]`.
- Document user-facing changes. In `CHANGELOG.md`, give each noteworthy change
  its own entry. Fold related follow-ups into that entry, retaining all PR and
  author links. End with `([#123]) ([**@username**])` without a period and
  define links at the bottom.
- Preserve component-specific license headers, SPDX identifiers and human
  credit. For AI-assisted commits, include
  `Assisted-by: [Model Name] via [Tool Name]`. Never credit AI as a co-author.
- Push or change GitHub content only within explicit authorization. Use the PR
  template when present. Start every agent-authored or agent-edited public body
  with `🤖 *AI text below* 🤖` on its first line, including reviews, comments
  and replies. Keep the disclosure out of titles. Preserve human-authored text.
  Describe AI assistance in the PR. Never attest to human review.
