# Contributing

Thank you for your interest in contributing to the IQM QDMI Device
implementation! This document outlines how to contribute and the development
guidelines.

We use GitHub to [host code](https://github.com/iqm-finland/QDMI-on-IQM), to
[track issues and feature requests](https://github.com/iqm-finland/QDMI-on-IQM/issues),
as well as accept
[pull requests](https://github.com/iqm-finland/QDMI-on-IQM/pulls). See
<https://docs.github.com/en/get-started/quickstart> for a general introduction
to working with GitHub and contributing to projects.

## Types of Contributions

Pick the path that fits your time and interests:

- 🐛 **Report bugs**: Use the _🐛 Bug report_ template at
  <https://github.com/iqm-finland/QDMI-on-IQM/issues>. Include steps to
  reproduce, expected vs. actual behavior, environment details, and a minimal
  example.

- 🛠️ **Fix bugs**: Browse
  [issues](https://github.com/iqm-finland/QDMI-on-IQM/issues), especially those
  labeled "bug", "help wanted", or "good first issue". Open a draft PR early to
  get feedback.

- 💡 **Propose features**: Use the _✨ Feature request_ template at
  <https://github.com/iqm-finland/QDMI-on-IQM/issues>. Describe the motivation,
  alternatives considered, and (optionally) a small API sketch.

- ✨ **Implement features**: Pick items labeled "feature" or "enhancement".
  Coordinate in the issue first if the change is substantial; start with a draft
  PR.

- 📝 **Improve documentation**: Add or refine docstrings, tutorials, and
  examples; fix typos; clarify explanations. Small documentation-only PRs are
  very welcome.

- ⚡️ **Performance and reliability**: Profile hot paths, add benchmarks, reduce
  allocations, deflake tests, and improve error messages.

- 📦 **Packaging and tooling**: Improve build configuration, CI workflows, and
  platform support. Incremental tooling fixes have a big impact.

- 🙌 **Community support**: Triage issues, reproduce reports, and answer
  questions in
  [Discussions](https://github.com/iqm-finland/QDMI-on-IQM/discussions).

## Guidelines

Please adhere to the following guidelines to help the project grow sustainably.

### Core Guidelines

- ["Commit early and push often"](https://www.worklytics.co/blog/commit-early-push-often).
- Write meaningful commit messages, preferably using
  [gitmoji](https://gitmoji.dev) for additional context.
- Focus on a single feature or bug at a time and only touch relevant files.
  Split multiple features into separate contributions.
- Add tests for new features to ensure they work as intended.
- Document new features. For user-facing changes, consider adding documentation
  updates to the relevant guides.
- Add tests for bug fixes to demonstrate the fix.
- Document your code thoroughly and ensure it is readable.
- Keep your code clean by removing debug statements, leftover comments, and
  unrelated code.
- Check your code for style and linting errors before committing.
- Follow the project's coding standards and conventions.
- Be open to feedback and willing to make necessary changes based on code
  reviews.

### Pull Request Workflow

- Create PRs early. Work-in-progress PRs are welcome; mark them as drafts on
  GitHub.
- Use a clear title, reference related issues by number, and describe the
  changes. Follow the PR template; only omit the issue reference if not
  applicable.
- CI runs on all supported platforms to build, test, format, and lint. All
  checks must pass before merging.
- When ready, convert the draft to a regular PR and request a review from a
  maintainer. If unsure, ask in PR comments. If you are a first-time
  contributor, mention a maintainer in a comment to request a review.
- If your PR gets a "Changes requested" review, address the feedback and push
  updates to the same branch. Do not close and reopen a new PR. Respond to
  comments to signal that you have addressed the feedback. Do not resolve review
  comments yourself; the reviewer will do so once satisfied.
- Re-request a review after pushing changes that address feedback.
- Do not squash commits locally; maintainers typically squash on merge. Avoid
  rebasing or force-pushing before reviews; you may rebase after addressing
  feedback if desired.

## Get Started 🎉

Ready to contribute? We value contributions from people with all levels of
experience. In particular, if this is your first PR, not everything has to be
perfect. We will guide you through the process.

## Installation

### Initial Setup

1. **Get the code**

   **External Contribution:**

   If you do not have write access to the
   [iqm-finland/QDMI-on-IQM](https://github.com/iqm-finland/QDMI-on-IQM)
   repository, fork the repository on GitHub (see
   <https://docs.github.com/en/get-started/quickstart/fork-a-repo>) and clone
   your fork locally.

   ```console
   git clone git@github.com:your_name_here/QDMI-on-IQM.git
   ```

   **Internal Contribution:**

   If you do have write access to the
   [iqm-finland/QDMI-on-IQM](https://github.com/iqm-finland/QDMI-on-IQM)
   repository, clone the repository locally.

   ```console
   git clone git@github.com:iqm-finland/QDMI-on-IQM.git
   ```

2. **Change into the project directory**

   ```console
   cd QDMI-on-IQM
   ```

3. **Create a branch for local development**

   ```console
   git checkout -b name-of-your-bugfix-or-feature
   ```

   Now you can make your changes locally.

4. **Install pre-commit hooks** (recommended)

   The project uses [pre-commit](https://pre-commit.com/) hooks for running
   linters and formatting tools on each commit. These checks can be run
   automatically on every commit via [prek](https://prek.j178.dev)
   (recommended).

   To set this up, install prek, e.g., via:

   **macOS and Linux:**

   ```console
   curl --proto '=https' --tlsv1.2 -LsSf https://github.com/j178/prek/releases/latest/download/prek-installer.sh | sh
   ```

   **Windows:**

   ```console
   powershell -ExecutionPolicy ByPass -c "irm https://github.com/j178/prek/releases/latest/download/prek-installer.ps1 | iex"
   ```

   **Using uv:**

   ```console
   uv tool install prek
   ```

   Then run:

   ```console
   prek install
   ```

## Working on the C++ Library

See [native builds and tests](development.md#working-on-the-c-library).

## Working on the Python Package

See [Python tests and examples](development.md#working-on-the-python-package).

## Working on the Documentation

See [building the guides locally](development.md#working-on-the-documentation).

## Releasing

Merge the stable version update, then run `CD.yml` on `main` from the Actions
tab, entering the project version, such as `1.6.0`. The workflow checks that it
matches `pyproject.toml`, builds the Python distributions and C++ archives, and
waits for approval through the `release` environment. After approval, it
attaches the archives and `SHA256SUMS` before publishing the GitHub release. The
release creates its version tag at the built commit and links to that tag's
changelog and the changes since the previous release. The workflow then
publishes the same Python distributions to PyPI.

After PyPI publication, the workflow opens a pull request for the next
development version if `main` still declares the released version. Review and
merge the changes to `CMakeLists.txt`, `pyproject.toml`, and `uv.lock`.

This step requires a GitHub App with write access to contents and pull requests
in this repository. Store its client ID and private key in the `APP_ID` and
`APP_PRIVATE_KEY` Actions secrets, respectively.

Retry failed jobs in the original workflow run to reuse its build artifacts. The
workflow leaves published GitHub releases unchanged on retries.

## Tips for Development

If something goes wrong, the CI pipeline will notify you. Here are some tips for
finding the cause of certain failures:

- If any of the **test checks** fail, this indicates build errors or test
  failures. Look through the respective logs on GitHub for any error or failure
  messages.

- If **codecov** checks fail, this means that your changes are not appropriately
  covered by tests or that the overall project coverage decreased too much.
  Ensure that you include tests for all your changes in the PR.

- If **cpp-linter** comments on your PR with a list of warnings, these have been
  raised by `clang-tidy` when checking the C++ part of your changes for warnings
  or style guideline violations. The individual messages frequently provide
  helpful suggestions on how to fix the warnings.

- If the **pre-commit.ci** check fails, some of the `pre-commit` checks failed
  and could not be fixed automatically by the pre-commit.ci bot. The individual
  log messages frequently provide helpful suggestions on how to fix the
  warnings.

- If the **documentation build** fails, the documentation could not be built
  properly. Inspect the corresponding log file for any errors.

## IQM API Usage in QDMI Device Implementation

This section describes how the unified IQM Server API, as defined in
`iqm_api_config.hpp` and `iqm_api_config.cpp`, is used to provide the
functionality of the QDMI device implementation in `iqm_device.cpp`.

### API Endpoints Used

The QDMI device implementation uses the following endpoints from the unified IQM
Server API:

**Quantum Computer Management:**

- `GET_QUANTUM_COMPUTERS`: Retrieves the list of available quantum computers
  with their IDs and aliases.
- `GET_QUEUE_AVAILABILITY`: Retrieves the current queue length for the selected
  quantum computer when the backend exposes it.
- `GET_STATIC_QUANTUM_ARCHITECTURE`: Fetches the static quantum architecture
  (qubits and connectivity) for a specific quantum computer.
- `GET_DYNAMIC_QUANTUM_ARCHITECTURE`: Obtains the set of calibrated gates and
  their implementations for a given calibration set.
- `GET_CALIBRATION_SET_QUALITY_METRICS`: Gets calibration metrics such as qubit
  T1/T2 times and gate fidelities.

**Job Management:**

- `SUBMIT_CIRCUIT_JOB`: Submits a quantum circuit job (QIR or IQM JSON format)
  for execution.
- `GET_JOB_STATUS`: Checks the status of a submitted job.
- `GET_JOB_PAYLOAD`: Recovers circuit count and shots when opening a job by ID.
- `GET_JOB_ARTIFACT_MEASUREMENT_COUNTS`: Retrieves the measurement results as
  aggregated histogram counts of a completed job.
- `GET_JOB_ARTIFACT_MEASUREMENTS`: Retrieves the individual shot measurement
  results of a completed job.
- `CANCEL_JOB`: Cancels a running job.

**Calibration Jobs (if supported):**

- `COCOS_HEALTH`: Health check endpoint to determine if calibration jobs are
  supported.
- `SUBMIT_CALIBRATION_JOB`: Submits a calibration job for execution.
- `GET_CALIBRATION_JOB_STATUS`: Checks the status of a calibration job.
- `ABORT_CALIBRATION_JOB`: Cancels a running calibration job.

### When API Calls Happen

**During Session Initialization (`IQM_QDMI_device_session_init`):**

These steps correspond to the initialization sequence described in the
[Usage Guide](configuration.md#session-initialization-details).

1. `GET_QUANTUM_COMPUTERS`: Fetches the list of available quantum computers.
2. The appropriate quantum computer is selected based on ID, alias, or first
   available.
3. `GET_STATIC_QUANTUM_ARCHITECTURE`: Retrieves the static architecture (qubits,
   connectivity).
4. `GET_DYNAMIC_QUANTUM_ARCHITECTURE`: Fetches calibrated gates for the selected
   calibration set, or resolves the default when none was selected.
5. `GET_CALIBRATION_SET_QUALITY_METRICS`: Retrieves quality metrics (T1, T2,
   fidelities) if available.
6. `COCOS_HEALTH`: Checks whether calibration jobs are supported.

**During Job Submission and Management:**

- `SUBMIT_CIRCUIT_JOB`: Called by `IQM_QDMI_device_job_submit`.
- `SUBMIT_CALIBRATION_JOB`: Called by the IQM extension
  `IQM_QDMI_device_job_submit_calibration`.
- `GET_JOB_STATUS` or `GET_CALIBRATION_JOB_STATUS`: Polled when
  `IQM_QDMI_device_job_check` or `IQM_QDMI_device_job_wait` is called.
- `GET_JOB_ARTIFACT_MEASUREMENT_COUNTS`: Fetched when histogram results are
  queried.
- `GET_JOB_ARTIFACT_MEASUREMENTS`: Fetched when individual shot results are
  queried.
- `CANCEL_JOB` or `ABORT_CALIBRATION_JOB`: Called when
  `IQM_QDMI_device_job_cancel` is invoked.

**When Queue Length Is Queried:**

- `GET_QUEUE_AVAILABILITY`: Called when `QDMI_DEVICE_PROPERTY_QUEUELENGTH` is
  queried. Backends that do not expose this optional endpoint are reported as
  not supporting the property.

**When Job Queue Position Is Queried:**

- `GET_JOB_STATUS` or `GET_CALIBRATION_JOB_STATUS`: Called for every
  `QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION` query. The refreshed status and queue
  position are cached together, and a value is returned only while the job is
  queued.

### API Configuration

The `APIConfig` class in `iqm_api_config.hpp` provides a centralized way to
build URLs for API endpoints. The base URL is set during session initialization,
and endpoints are constructed using string formatting with parameters like
quantum computer alias, calibration set ID, and job ID.

### Error Handling

- If an API call fails, the HTTP client returns an appropriate QDMI status code.
- Error messages are logged using the logging system.
- For calibration job endpoints, if the server doesn't support them (e.g.,
  `COCOS_HEALTH` check fails), the `supports_calibration_jobs_` flag is set to
  false, and calibration job submissions will return `QDMI_ERROR_NOTSUPPORTED`.

### API Response Expectations

The implementation expects JSON responses in specific formats:

- **Quantum Computers List**: Array of objects with `id` and `alias` fields.
- **Static Architecture**: Array with a single object containing `qubits` (array
  of strings) and `connectivity` (array of 2-element arrays).
- **Dynamic Architecture**: Object with `calibration_set_id` (string) and
  `gates` (nested objects with gate details).
- **Quality Metrics**: Object with `observations` array containing `dut_field`,
  `value`, and `invalid` fields.
- **Job Status**: Object with job status, errors, and messages.
- **Measurement Counts Artifact**: Array with one object per circuit containing
  `measurement_keys` (the concatenation order for result bitstrings) and
  `counts` (an object mapping bitstrings to count integers).
- **Measurements Artifact**: Array with one object per circuit where results
  have the shape `results[measurement_key][shot][qubit_index]`. A measurement
  key may cover one or more qubits; its result arrays have a constant width
  across shots and contain integer bits (0 or 1). For example,
  `[{"m_pair": [[0, 1], [1, 0]], "m_single": [[0], [1]]}]` represents two shots,
  with `m_pair` measuring two qubits and `m_single` one qubit. The
  `measurement_keys` metadata from the corresponding counts artifact determines
  how these per-key arrays are concatenated in the backend's histogram keys. For
  native IQM JSON, the provider matches these keys to the circuit's measurement
  instructions and their locus widths, then returns QDMI bitstrings in
  instruction/locus order with bit zero on the right.

For more details, see the implementation in `iqm_device.cpp` and the API
configuration in `iqm_api_config.hpp`/`.cpp`.

## Security

If you discover a security vulnerability, please follow the guidelines in our
[Security Policy](security.md) to report it responsibly.

## Questions?

If you have any questions about contributing, feel free to:

- Open an issue with the "question" label
- Start a discussion in
  [GitHub Discussions](https://github.com/iqm-finland/QDMI-on-IQM/discussions)
- Reach out to the maintainers directly

Thank you for contributing to the IQM QDMI Device implementation! 🎉
