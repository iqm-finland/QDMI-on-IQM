<!-- Entries in each category are sorted by merge time, with the latest PRs appearing first. -->

# Changelog

All notable changes to this project will be documented in this file.

The format is based on a mixture of [Keep a Changelog] and [Common Changelog].
This project adheres to [Semantic Versioning], with the exception that minor
releases may include breaking changes.

## [Unreleased]

### Added

- ✨ Read device status and queue length together with one health and one queue
  availability request ([#437]) ([**@burgholzer**])
- ⚡ Wait for distinct IQM jobs and collect their results concurrently in one
  QDMI session ([#434]) ([**@burgholzer**])

### Changed

- ⚡ Skip the computer list for explicit IQM aliases and fetch independent
  device metadata in parallel ([#436]) ([**@burgholzer**])
- ⚡ Skip the CoCoS health check when opening a session and check support on the
  first calibration job ([#435]) ([**@burgholzer**])
- 📦 Replace Qiskit Nature with ffsim in the standalone H2 QSCI example ([#424])
  ([**@burgholzer**])

### Fixed

- 🐛 Report failed availability queries and malformed health readings as errors
  so schedulers can distinguish them from a busy device ([#437])
  ([**@burgholzer**])

- 🐛 Prevent a race when concurrent IQM requests initialize HTTP sessions
  ([#434]) ([**@burgholzer**])

## [1.7.0] - 2026-12-22

### Added

- ✨ Report single-qubit delays with a duration parameter, in-circuit reset on
  calibrated qubits, the drive sample period and calibrated feedback routes
  ([#414], [#415], [#419]) ([**@burgholzer**])
- ✨ Read the calibration set ID used for compilation and redacted server errors
  from circuit jobs, including jobs reopened by ID ([#412]) ([**@burgholzer**])
- ✨ Reuse an open QDMI device in PennyLane with `device=` ([#409])
  ([**@burgholzer**])
- 📦 Add the `cudaq` extra for CUDA-Q and the `mqt-core` extra for direct QDMI
  access ([#409]) ([**@burgholzer**])
- ✨ Support PennyLane 2 alongside PennyLane Classic ([#403])
  ([**@burgholzer**])
- ✨ Expose the IQM server timeline as a QDMI job property in C and Python
  ([#399]) ([**@burgholzer**])
- ✨ Expose typed aliases for custom QDMI values in Python. Use `open_device`
  and `job_parameters` to configure sessions and jobs ([#388]) ([**@marcelwa**],
  [**@burgholzer**])
- ✨ Report full connectivity and operation applicability through standard QDMI
  properties ([#379]) ([**@burgholzer**])
- ✨ Name IQM-specific QDMI parameters, properties, and results in
  `iqm-qdmi-device/constants.h` ([#384]) ([**@marcelwa**])
- 🧪 Run the shared QDMI device conformance tests with an offline fixture
  ([#313]) ([**@marcelwa**], [**@burgholzer**])
- ✨ Expose the installed device catalogue path with `iqm-qdmi --catalog_path`
  and `iqm.qdmi.IQM_QDMI_CATALOG_PATH` ([#368]) ([**@burgholzer**])
- 📦 Ship installable C++ archives for Linux, macOS, and Windows with GitHub
  Releases ([#270]) ([**@marcelwa**], [**@denialhaag**])

### Changed

- ♻️ Compile Qiskit circuits with MQT Core in both the local sampler and the
  Slurm worker ([#409]) ([**@burgholzer**])
- 💥 Use `iqm.default` in place of `iqm.qdmi` in PennyLane. Select a named
  device with `qp.device("iqm.emerald.mock", wires=2)` or pass its ID to
  `IQMDevice` ([#409]) ([**@burgholzer**])
- 💥 Reject conflicting device IDs and session settings when reusing an open
  device in Qiskit or PennyLane. Pass only `device=` to keep its settings
  ([#409]) ([**@burgholzer**])
- ⚡ Use IQM Server long polling to return circuit job results sooner with fewer
  status requests ([#400]) ([**@burgholzer**])
- 💥 Select the backend with the standard QDMI `BACKEND` session parameter. Pass
  a UUID or alias as `backend` in Python or `--backend` in the sampler and
  estimator. Replace `IQM_QC_ID` and `IQM_QC_ALIAS` with `IQM_QUANTUM_COMPUTER`
  ([#390]) ([**@marcelwa**], [**@burgholzer**])
- 💥 Set HTTP request timeouts in milliseconds. Use
  `QDMI_DEVICE_SESSION_PARAMETER_REQUESTTIMEOUT` with a `uint64_t` in C or
  `request_timeout_ms` in Python. This replaces the custom timeout parameter
  ([#386]) ([**@burgholzer**])
- ⬆️ Require MQT Core 4.3.0 or later for the Python integrations ([#386])
  ([**@burgholzer**])
- ⬆️ Update [munich-quantum-toolkit/workflows] to `v3.1.1` ([#270], [#420])
  ([**@marcelwa**], [**@denialhaag**])
- ⬆️ Require CMake 3.28 or newer for source builds ([#355])
  ([**@denialhaag**])

### Fixed

- 🐛 Report idle, busy and maintenance states correctly for Resonance devices
  and hosted mocks ([#418]) ([**@burgholzer**])
- 🐛 Reject invalid `cc_prx` measurement references and duplicate feedback keys
  before submitting IQM JSON circuits ([#413]) ([**@burgholzer**])
- 🐛 Reject site and operation queries on uninitialized sessions or with foreign
  handles. Report operation query failures through QDMI status codes ([#367])
  ([**@marcelwa**])
- 🐛 Submit circuit jobs to the reserved timeslot queue when `use_timeslot` is
  enabled ([#391]) ([**@burgholzer**])
- 🐛 Treat empty Python connection settings as unset so they do not override
  device selection or prevent reuse of an open device ([#377]) ([**@marcelwa**])
- 🔒 Redact bearer tokens in HTTP diagnostics and omit raw request URLs and
  bodies at every log level ([#383]) ([**@marcelwa**])
- 🐛 Report HTTP transport timeouts during session initialization and job status
  checks as `QDMI_ERROR_TIMEOUT` ([#380]) ([**@marcelwa**])
- 🐛 Return `QDMI_ERROR_BADSTATE` when submitting a job without a program
  ([#313]) ([**@marcelwa**], [**@burgholzer**])

## [1.6.1] - 2026-11-15

### Changed

- ⬆️ Update MQT Core to 4.2.1 ([#341]) ([**@marcelwa**], [**@burgholzer**])
- ⬆️ Require Python 3.11.5 or newer ([#341]) ([**@burgholzer**])
- ⚡️ Reduce simulator setup time for local and Slurm sampling and estimation
  ([#334]) ([**@marcelwa**])

## [1.6.0] - 2026-11-10

### Added

- ✨ Run PennyLane QNodes with `iqm.qdmi` using MQT Core compilation and
  execution. Install the `pennylane` extra ([#321]) ([**@burgholzer**])

### Changed

- ⬆️ Update MQT Core to 4.2.0 ([#333]) ([**@denialhaag**])
- ♻️ Use MQSC Orchestrator for Slurm deployment and monitoring ([#333])
  ([**@denialhaag**])
- 💥 Use MQT Core for IQM JSON serialization and classical-bit result ordering.
  Replace `qiskit_to_iqm_json` and its serializer entry point with MQT Core's
  `serialize_program` ([#321]) ([**@burgholzer**])
- 💥 Remove `physical_qubits`; native circuit qubit indices identify device
  sites, including gaps ([#321]) ([**@burgholzer**])
- 💥 Replace `MoveGate` with `Gate("move", 2, [])`. Compile circuits for devices
  with computational resonators with `backend.compile` before submission
  ([#321]) ([**@burgholzer**])
- ♻️ Keep Qiskit circuit metadata in local results instead of sending it to IQM
  ([#321]) ([**@burgholzer**])
- ⬆️ Update CPR to 1.15.1 and curl to 8.23.0 ([#311]) ([**@burgholzer**])
- ♻️ Follow HTTP 301, 302, and 303 redirects from POST requests with GET by
  default ([#311]) ([**@burgholzer**])
- ⚡️ Avoid copying submission bodies across synchronous requests and rate-limit
  retries ([#311]) ([**@burgholzer**])
- 📦 Link CPR statically; use Apple's system curl on macOS and static curl on
  Linux and Windows ([#311]) ([**@burgholzer**])
- ♻️ Use Windows Schannel and installed OpenSSL 3 on Linux with available system
  compression libraries ([#311]) ([**@burgholzer**])
- ✨ Return ordered Qiskit samples by default (`memory=True`) ([#306])
  ([**@burgholzer**])

### Fixed

- 🐛 Return site indices with the specified `size_t` payload on 32-bit systems
  ([#327]) ([**@marcelwa**])
- 📝 Fix README license links on PyPI ([#301]) ([**@marcelwa**],
  [**@burgholzer**])
- 📦 Include CPR, curl and JSON license texts in built packages ([#301], [#311])
  ([**@marcelwa**], [**@burgholzer**])
- ⚡️ Avoid the `Expect: 100-continue` wait on job submissions, removing a
  one-second upload stall observed with Resonance over HTTP/2 ([#311])
  ([**@burgholzer**])
- 🐛 Preserve IQM JSON measurement order in shots and histograms and normalize
  complete terminal Qiskit readout to classical-bit order ([#306], [#308])
  ([**@burgholzer**])
- 🐛 Exclude Qiskit 2.6.0 from the QSCI example to avoid its Linux PySCF loading
  failure ([#306]) ([**@burgholzer**])

## [1.5.0] - 2026-10-14

### Added

- 🧪 Run an authenticated eight-shot Qiskit job on the Emerald Resonance mock in
  the shared Slurm cluster ([#265]) ([**@flowerthrower**], [**@burgholzer**])
- ✨ Select and pin an IQM calibration before target construction through
  session `CUSTOM4` or `IQMBackend(calibration_set_id=...)`, expose its
  effective UUID, and keep every session on its initial calibration when a
  calibration job returns a new set ([#271]) ([**@burgholzer**],
  [**@marcelwa**])
- ✨ Catalogue stable IDs for Garnet, Emerald, Sirius, and their mocks, and open
  them through `IQMBackend(device_id=...)` ([#274]) ([**@burgholzer**])
- ✨ Expose calibration submission through the IQM-specific
  `IQM_QDMI_device_job_submit_calibration` function ([#266]) ([**@burgholzer**])
- ✨ Submit ordered circuit lists as one native IQM job with indexed results,
  recoverable program counts, and indexed program queries ([#277])
  ([**@burgholzer**])
- ✨ Forward optional IQM `CircuitJobDefinition` fields as one JSON object
  through a standard QDMI custom job parameter, exposed on `IQMBackend` through
  `run_request_options` in `set_options` and per-run overrides. Validate
  complete JSON buffers and reject `heralding_mode="zeros"` before submission
  because it may discard shots ([#272], [#293]) ([**@marcelwa**],
  [**@burgholzer**])
- ✨ Slow down before the IQM Server API rate limit blocks the account, waiting
  out the quota window instead of taking a 30-second block.
  `IQM_RATE_LIMIT_THRESHOLD_PERCENT` moves the threshold or turns it off
  ([#214]) ([**@marcelwa**])
- ✨ Accept `IQM_SERVER_URL` and `IQM_QUANTUM_COMPUTER` as the canonical
  environment variables for IQM Server and quantum computer selection, while
  keeping `IQM_BASE_URL` and `IQM_QC_ALIAS` as aliases ([#217])
  ([**@burgholzer**])
- ✨ Add `partition` and `nodes` keyword arguments to `iqm.qdmi.offloader`'s
  `sample`/`estimate`, with the partition also resolvable from
  `IQM_SLURM_PARTITION`, so a site whose quantum partition is not named
  `quantum` can use the offloader ([#202]) ([**@marcelwa**])

### Changed

- ⬆️ Update MQT Core to 4.1.1 ([#298], [#302]) ([**@burgholzer**],
  [**@denialhaag**])
- ⬆️ Update QDMI to 1.4.0 ([#298]) ([**@burgholzer**])
- ♻️ Use MQT Core's shared Slurm deployment and device-wheel discovery in one
  environment ([#265]) ([**@flowerthrower**], [**@burgholzer**])
- ✨ Discover the installed QDMI manifest without loading provider code and open
  independent sessions through the MQT Core QDMI driver. Explicit device
  selection takes precedence over environment defaults ([#274])
  ([**@burgholzer**])
- 👷 Enable testing on Python 3.15 ([#291]) ([**@denialhaag**])
- 💥 Drop the QDMI calibration advisory property. IQM schedules recalibration
  itself and does not require clients to trigger it ([#229], [#266])
  ([**@marcelwa**], [**@burgholzer**])
- 💥 Drop the QDMI pulse-support property while preserving surviving enum values
  for binary compatibility ([#266]) ([**@burgholzer**])
- 💥 Replace the removed program setter with `IQM_QDMI_device_job_set_programs`
  ([#277]) ([**@burgholzer**])
- 💥 Use native Qiskit primitives with MQT Core 4, preserving genuine shot order
  and using estimator precision `1/64` (4,096 shots per measurement circuit) by
  default ([#246], [#254]) ([**@marcelwa**], [**@denialhaag**])
- 💥 Drop support for x86 macOS and stop publishing the respective wheels
  ([#220]) ([**@denialhaag**])
- ⬆️ Raise the macOS deployment target to 13.3 ([#220])
  ([**@denialhaag**])
- 💥 Require Python 3.11 or newer ([#220]) ([**@denialhaag**])

### Removed

- 💥 Remove the IQM-specific SPANK plugin and its cluster configuration ([#265])
  ([**@flowerthrower**], [**@burgholzer**])

### Fixed

- 🐛 Show sampler and estimator CLI help without importing the optional Qiskit
  SDK ([#265]) ([**@flowerthrower**], [**@burgholzer**])
- 🐛 Pass the offloader's quantum computer selection to the IQM worker instead
  of a SPANK-specific `srun` option ([#265]) ([**@flowerthrower**],
  [**@burgholzer**])
- 🐛 Restrict `IQMBackend` targets to qubits with calibrated PRX and measurement
  operations, preserving physical site names during IQM JSON serialization
  ([#293]) ([**@burgholzer**])
- 🩹 Restrict Linux and macOS exports to the QDMI device ABI and IQM
  calibration, preventing host libcurl interference on Linux and hiding bundled
  dependencies on macOS ([#284]) ([**@marcelwa**])
- 🐛 Preserve circuit metadata in IQM JSON serialization, dropping it with a
  warning when it cannot be represented as JSON ([#273]) ([**@marcelwa**])
- 🩹 Serialize PRX rotation and phase angles in radians using the current IQM
  JSON fields ([#231]) ([**@burgholzer**])
- 🩹 Report backend job failure messages at the default log level ([#231])
  ([**@burgholzer**])
- 🩹 Preserve joint sampling counts across all classical registers in offloaded
  results ([#231]) ([**@burgholzer**])
- 🐛 Discover the host CA bundle in Linux wheels, fixing TLS on Debian/Ubuntu
  and SUSE, and honor `CURL_CA_BUNDLE` and `SSL_CERT_FILE` overrides ([#268])
  ([**@burgholzer**])
- 🩹 Skip disabled log message formatting and use original HTTP response bodies
  in debug output, including malformed JSON ([#260]) ([**@burgholzer**])
- 🐛 Link unit tests with MinGW on Windows by compiling consumers of the
  internal object library without DLL import decorations ([#242])
  ([**@marcelwa**])
- 🐛 Decode base64url JWT payloads, so an access token whose payload encodes to
  a `-` or `_` is no longer reported as expired ([#232]) ([**@marcelwa**])
- ⬆️ Require Qiskit 2.1 on all supported Python versions so the minimum
  environments install and run ([#218], [#220], [#246]) ([**@burgholzer**],
  [**@marcelwa**])

## [1.4.0] - 2026-08-25

### Added

- ✨ Take over the IQM JSON serialization and the `MoveGate` from MQT Core,
  which removed both in 3.9.1, and advertise the serializer through MQT Core's
  `mqt.core.qiskit.program_serializers` entry point group so any QDMI backend
  over an IQM device keeps submitting IQM JSON ([#189]) ([**@marcelwa**])
- ✨ Accept `IQM_LOG_LEVEL` as the environment variable that selects the log
  level, injected by the SPANK plugin through `iqm_log_level` and
  `--iqm-log-level`. `IQM_CPP_API_LOG_LEVEL` still works as a deprecated alias
  ([#206]) ([**@marcelwa**])
- ✅ Cover the device's queue length, a queued job's position, retrieval of an
  existing job by ID, and its advertised program formats through MQT Core's
  Python QDMI API ([#195]) ([**@marcelwa**])
- 👷 Add an `IQM_QDMI_SANITIZERS` CMake option for building with
  AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer, or
  MemorySanitizer, and run the C++ test suite under ASan and UBSan in CI
  ([#173]) ([**@marcelwa**])
- 🐍 Start building CPython 3.15 wheels ([#177]) ([**@denialhaag**])
- ✨ Expose current device queue length and queued job position through QDMI,
  refreshing IQM job status for every position query ([#172])
  ([**@burgholzer**])
- ✨ Add a `licenses` keyword argument to `iqm.qdmi.offloader`'s `sample`/
  `estimate`, forwarded as `--licenses` on `srun`, so callers can request the
  Slurm license a site administrator may require via the SPANK plugin's
  `iqm_require_license` option ([#162]) ([**@marcelwa**])
- ✨ Support retrieving existing IQM circuit jobs by ID ([#160])
  ([**@burgholzer**])

### Fixed

- 🔒️ Log raw HTTP error-response bodies at `DEBUG` instead of `ERROR`, keeping
  only their size and content type at the default log level ([#205])
  ([**@marcelwa**])
- 🐛 Keep authentication working past January 2038 by reading JWT expiry times
  as 64-bit values ([#205]) ([**@marcelwa**])
- 🐛 Survive a calibration set whose gate loci or coherence times have an
  unexpected shape, dropping the affected gate or metric instead of crashing or
  misreporting it ([#204]) ([**@marcelwa**])
- 🐛 Report a cancellation that the server refuses because the job already
  finished as `QDMI_ERROR_INVALIDARGUMENT` rather than
  `QDMI_ERROR_PERMISSIONDENIED`, which said the session was not allowed to use
  the job interface ([#199]) ([**@marcelwa**])
- 🐛 Report the status the quantum computer is actually in, instead of pinning a
  session to busy from its first job submission onwards ([#190])
  ([**@marcelwa**])
- 🐛 Keep a job checkable when a status or cancellation request fails, instead
  of permanently reporting a still-running job as failed ([#187])
  ([**@marcelwa**])
- 🐛 Fix a potential histogram buffer size mismatch ([#181]) ([**@marcelwa**])
- 🐛 Report the number of qubits without the computational resonators, which
  inflated `QDMI_DEVICE_PROPERTY_QUBITSNUM` on devices with computational
  resonators ([#182]) ([**@marcelwa**])
- 🐛 Contain exceptions so they do not escape the C interface ([#175], [#188])
  ([**@burgholzer**], [**@marcelwa**])
- 🐛 Serialize move-gate and active-reset options using the canonical IQM
  RunRequest field names ([#169]) ([**@burgholzer**])
- 🩹 Preserve exact program bytes across QDMI job parameter updates and property
  queries ([#159]) ([**@burgholzer**])
- 🩹 Keep IQM shot and histogram bitstrings in the measurement-key and qubit
  order specified by IQM's result metadata ([#158]) ([**@burgholzer**])

### Changed

- ⬆️ Update MQT Core to 3.9.0, moving to its `mqt.core.qdmi.driver` namespace
  and its explicit sampler and estimator shot and precision defaults ([#195])
  ([**@marcelwa**])
- ⬆️ Update QDMI to v1.3.3, and publish the device target's stable ID and symbol
  prefix through QDMI's `configure_qdmi_device_target` ([#195])
  ([**@marcelwa**])
- ⚡️ Reuse HTTP connections within each QDMI device session to reduce TCP/TLS
  setup during initialization and subsequent requests ([#163])
  ([**@burgholzer**])

## [1.3.0] - 2026-07-31

### Added

- ✨ Validate IQM backend and target-QC availability once per node for each
  Slurm job step before launching tasks ([#136]) ([**@burgholzer**])
- ✨ Export the stable IQM device ID and symbol prefix on the installed CMake
  target so MQT Core can synthesize relocatable manifests ([#140])
  ([**@burgholzer**])
- ✨ Add `iqm.qdmi.offloader` module exposing programmatic `sample` and
  `estimate` functions (including `qc_id`/`qc_alias` SPANK device-selection
  parameters) for Slurm job submissions ([#104], [#130], [#133])
  ([**@marcelwa**])
- ✨ Validate Slurm `--licenses` alignment with the targeted QC alias in the
  SPANK plugin, enabling admins to enforce Slurm-native concurrency limits on
  on-premise QCs ([#114], [#134]) ([**@marcelwa**], [**@burgholzer**])
- 📝 Add an integration scenarios analysis comparing IQM integration paths
  (direct C++/Python usage, Slurm + SPANK offloading, Spack install, and
  non-Slurm schedulers as forward-looking guidance) and an administrator guide
  walking through standing up IQM access on a Slurm cluster ([#147])
  ([**@marcelwa**])

### Changed

- ⚡️ Cache SPANK validation per node and job step, isolate it from daemon-only
  environment variables, bound each launch-time request to 30 seconds by
  default, emit task diagnostics once per node and step, and require Slurm 20.02
  or newer ([#136]) ([**@burgholzer**])
- ⬆️ Update `mqt-core` to version 3.8.0 and use its stable device registry with
  per-backend device sessions ([#140]) ([**@burgholzer**])
- ♻️ Further align C++ HTTP and authentication handling with [cpr] abstractions
  ([#122]) ([**@burgholzer**])

### Fixed

- 🩹 Preserve a configured `iqm.default` endpoint unless `IQMBackend` receives
  an explicit or environment-provided base URL ([#140]) ([**@burgholzer**])
- 🩹 Fix rate limit handling and retry logic for API requests ([#122])
  ([**@burgholzer**])

## [1.2.0] - 2026-07-09

### Added

- ✨ Expose the current calibration set ID as a device property via
  `QDMI_DEVICE_PROPERTY_CUSTOM1` ([#108]) ([**@burgholzer**])
- ✨ Add `iqm-sampler` and `iqm-estimator` CLI entrypoints leveraging
  `IQMBackend`'s primitives ([#92]) ([**@marcelwa**])
- ✨ Implement Slurm SPANK plugin for injecting IQM environment variables and
  session parameters into Slurm jobs ([#74], [#117]) ([**@marcelwa**])
- ✨ Support environment variable fallbacks (`IQM_BASE_URL`, `IQM_QC_ID`, and
  `IQM_QC_ALIAS`) for session initialization ([#74]) ([**@marcelwa**])

### Fixed

- 🩹 Ensure the QDMI device can handle devices with computational resonators
  ([#107]) ([**@burgholzer**])

### Changed

- ⬆️ Update `mqt-core` to version 3.7.0 ([#120]) ([**@denialhaag**])
- ⬆️ Update QDMI to version 1.3.2 ([#120]) ([**@denialhaag**])
- ♻️ Rewrite the C++ HTTP client to use [cpr] instead of direct `libcurl` calls
  ([#105]) ([**@marcelwa**])
- ♻️ Considerably simplify the internal HTTP client implementation ([#105])
  ([**@burgholzer**])

## [1.1.1] - 2026-06-01

### Fixed

- 🩹 Decouple MQT Core and Qiskit dependency resolution to avoid potential
  cyclic dependency issues ([#78]) ([**@marcelwa**])

## [1.1.0] - 2026-05-22

### Added

- ✨ Add end-to-end examples and documentation for running experiments on IQM
  hardware ([#53]) ([**@marcelwa**], [**@burgholzer**])
- 🚸 Add explicit retry logic to avoid hitting API rate limits ([#52], [#73])
  ([**@marcelwa**], [**@burgholzer**])
- ✨ Add Qiskit-compatible `IQMBackend` wrapper including Sampler and Estimator
  primitives ([#37]) ([**@marcelwa**], [**@burgholzer**])

### Changed

- ♻️ Consistently use `IQM_TOKEN` instead of `RESONANCE_API_KEY` for
  authentication ([#67]) ([**@marcelwa**])
- ♻️ Consistently enforce explicit authentication parameters to take precedence
  over environment variables ([#67]) ([**@marcelwa**])
- 📝 Restructure documentation for better clarity and navigation ([#53])
  ([**@burgholzer**])
- 📝 Update Spack package guide with latest release and installation
  instructions ([#53]) ([**@burgholzer**])
- 📝 Reduce redundancy across documentation ([#53]) ([**@burgholzer**])
- 🚚 Replace `meetiqm.com` with new `iqm.tech` domain in documentation and
  codebase ([#56]) ([**@iqmtjm**], [**@marcelwa**])
- 🚸 Demote warnings from missing calibration endpoints to debug level ([#51])
  ([**@marcelwa**])

## [1.0.1] - 2026-04-27

### Fixed

- 🐛 Fix CD workflow runner ([#49]) ([**@burgholzer**])

## [1.0.0] - 2026-04-27

Compatible with QDMI `v1.3.0`.

- 🎉 Initial release ([**@burgholzer**], [**@marcelwa**])

<!-- Version links -->

[Unreleased]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.7.0...HEAD
[1.7.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.6.1...v1.7.0
[1.6.1]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.6.0...v1.6.1
[1.6.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.5.0...v1.6.0
[1.5.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.4.0...v1.5.0
[1.4.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.3.0...v1.4.0
[1.3.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.2.0...v1.3.0
[1.2.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.1.1...v1.2.0
[1.1.1]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.1.0...v1.1.1
[1.1.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.0.1...v1.1.0
[1.0.1]: https://github.com/iqm-finland/QDMI-on-IQM/compare/v1.0.0...v1.0.1
[1.0.0]: https://github.com/iqm-finland/QDMI-on-IQM/compare/...v1.0.0

<!-- PR links (sorted by PR number in descending order) -->

[#437]: https://github.com/iqm-finland/QDMI-on-IQM/pull/437
[#436]: https://github.com/iqm-finland/QDMI-on-IQM/pull/436
[#435]: https://github.com/iqm-finland/QDMI-on-IQM/pull/435
[#434]: https://github.com/iqm-finland/QDMI-on-IQM/pull/434
[#424]: https://github.com/iqm-finland/QDMI-on-IQM/pull/424
[#420]: https://github.com/iqm-finland/QDMI-on-IQM/pull/420
[#419]: https://github.com/iqm-finland/QDMI-on-IQM/pull/419
[#418]: https://github.com/iqm-finland/QDMI-on-IQM/pull/418
[#415]: https://github.com/iqm-finland/QDMI-on-IQM/pull/415
[#414]: https://github.com/iqm-finland/QDMI-on-IQM/pull/414
[#413]: https://github.com/iqm-finland/QDMI-on-IQM/pull/413
[#412]: https://github.com/iqm-finland/QDMI-on-IQM/pull/412
[#409]: https://github.com/iqm-finland/QDMI-on-IQM/pull/409
[#403]: https://github.com/iqm-finland/QDMI-on-IQM/pull/403
[#400]: https://github.com/iqm-finland/QDMI-on-IQM/pull/400
[#399]: https://github.com/iqm-finland/QDMI-on-IQM/pull/399
[#391]: https://github.com/iqm-finland/QDMI-on-IQM/pull/391
[#390]: https://github.com/iqm-finland/QDMI-on-IQM/pull/390
[#388]: https://github.com/iqm-finland/QDMI-on-IQM/pull/388
[#386]: https://github.com/iqm-finland/QDMI-on-IQM/pull/386
[#384]: https://github.com/iqm-finland/QDMI-on-IQM/pull/384
[#383]: https://github.com/iqm-finland/QDMI-on-IQM/pull/383
[#380]: https://github.com/iqm-finland/QDMI-on-IQM/pull/380
[#379]: https://github.com/iqm-finland/QDMI-on-IQM/pull/379
[#377]: https://github.com/iqm-finland/QDMI-on-IQM/pull/377
[#368]: https://github.com/iqm-finland/QDMI-on-IQM/pull/368
[#367]: https://github.com/iqm-finland/QDMI-on-IQM/pull/367
[#355]: https://github.com/iqm-finland/QDMI-on-IQM/pull/355
[#341]: https://github.com/iqm-finland/QDMI-on-IQM/pull/341
[#334]: https://github.com/iqm-finland/QDMI-on-IQM/pull/334
[#333]: https://github.com/iqm-finland/QDMI-on-IQM/pull/333
[#327]: https://github.com/iqm-finland/QDMI-on-IQM/pull/327
[#321]: https://github.com/iqm-finland/QDMI-on-IQM/pull/321
[#313]: https://github.com/iqm-finland/QDMI-on-IQM/pull/313
[#311]: https://github.com/iqm-finland/QDMI-on-IQM/pull/311
[#308]: https://github.com/iqm-finland/QDMI-on-IQM/pull/308
[#306]: https://github.com/iqm-finland/QDMI-on-IQM/pull/306
[#302]: https://github.com/iqm-finland/QDMI-on-IQM/pull/302
[#301]: https://github.com/iqm-finland/QDMI-on-IQM/pull/301
[#298]: https://github.com/iqm-finland/QDMI-on-IQM/pull/298
[#293]: https://github.com/iqm-finland/QDMI-on-IQM/pull/293
[#291]: https://github.com/iqm-finland/QDMI-on-IQM/pull/291
[#284]: https://github.com/iqm-finland/QDMI-on-IQM/pull/284
[#277]: https://github.com/iqm-finland/QDMI-on-IQM/pull/277
[#274]: https://github.com/iqm-finland/QDMI-on-IQM/pull/274
[#273]: https://github.com/iqm-finland/QDMI-on-IQM/pull/273
[#272]: https://github.com/iqm-finland/QDMI-on-IQM/pull/272
[#271]: https://github.com/iqm-finland/QDMI-on-IQM/pull/271
[#270]: https://github.com/iqm-finland/QDMI-on-IQM/pull/270
[#268]: https://github.com/iqm-finland/QDMI-on-IQM/pull/268
[#266]: https://github.com/iqm-finland/QDMI-on-IQM/pull/266
[#265]: https://github.com/iqm-finland/QDMI-on-IQM/pull/265
[#260]: https://github.com/iqm-finland/QDMI-on-IQM/pull/260
[#254]: https://github.com/iqm-finland/QDMI-on-IQM/pull/254
[#246]: https://github.com/iqm-finland/QDMI-on-IQM/pull/246
[#242]: https://github.com/iqm-finland/QDMI-on-IQM/pull/242
[#232]: https://github.com/iqm-finland/QDMI-on-IQM/pull/232
[#231]: https://github.com/iqm-finland/QDMI-on-IQM/pull/231
[#229]: https://github.com/iqm-finland/QDMI-on-IQM/pull/229
[#220]: https://github.com/iqm-finland/QDMI-on-IQM/pull/220
[#218]: https://github.com/iqm-finland/QDMI-on-IQM/pull/218
[#217]: https://github.com/iqm-finland/QDMI-on-IQM/pull/217
[#214]: https://github.com/iqm-finland/QDMI-on-IQM/pull/214
[#206]: https://github.com/iqm-finland/QDMI-on-IQM/pull/206
[#205]: https://github.com/iqm-finland/QDMI-on-IQM/pull/205
[#204]: https://github.com/iqm-finland/QDMI-on-IQM/pull/204
[#202]: https://github.com/iqm-finland/QDMI-on-IQM/pull/202
[#199]: https://github.com/iqm-finland/QDMI-on-IQM/pull/199
[#195]: https://github.com/iqm-finland/QDMI-on-IQM/pull/195
[#190]: https://github.com/iqm-finland/QDMI-on-IQM/pull/190
[#189]: https://github.com/iqm-finland/QDMI-on-IQM/pull/189
[#188]: https://github.com/iqm-finland/QDMI-on-IQM/pull/188
[#187]: https://github.com/iqm-finland/QDMI-on-IQM/pull/187
[#182]: https://github.com/iqm-finland/QDMI-on-IQM/pull/182
[#181]: https://github.com/iqm-finland/QDMI-on-IQM/pull/181
[#177]: https://github.com/iqm-finland/QDMI-on-IQM/pull/177
[#175]: https://github.com/iqm-finland/QDMI-on-IQM/pull/175
[#173]: https://github.com/iqm-finland/QDMI-on-IQM/pull/173
[#172]: https://github.com/iqm-finland/QDMI-on-IQM/pull/172
[#169]: https://github.com/iqm-finland/QDMI-on-IQM/pull/169
[#163]: https://github.com/iqm-finland/QDMI-on-IQM/pull/163
[#162]: https://github.com/iqm-finland/QDMI-on-IQM/pull/162
[#160]: https://github.com/iqm-finland/QDMI-on-IQM/pull/160
[#159]: https://github.com/iqm-finland/QDMI-on-IQM/pull/159
[#158]: https://github.com/iqm-finland/QDMI-on-IQM/pull/158
[#147]: https://github.com/iqm-finland/QDMI-on-IQM/pull/147
[#140]: https://github.com/iqm-finland/QDMI-on-IQM/pull/140
[#136]: https://github.com/iqm-finland/QDMI-on-IQM/pull/136
[#134]: https://github.com/iqm-finland/QDMI-on-IQM/pull/134
[#133]: https://github.com/iqm-finland/QDMI-on-IQM/pull/133
[#130]: https://github.com/iqm-finland/QDMI-on-IQM/pull/130
[#122]: https://github.com/iqm-finland/QDMI-on-IQM/pull/122
[#120]: https://github.com/iqm-finland/QDMI-on-IQM/pull/120
[#117]: https://github.com/iqm-finland/QDMI-on-IQM/pull/117
[#114]: https://github.com/iqm-finland/QDMI-on-IQM/pull/114
[#108]: https://github.com/iqm-finland/QDMI-on-IQM/pull/108
[#107]: https://github.com/iqm-finland/QDMI-on-IQM/pull/107
[#105]: https://github.com/iqm-finland/QDMI-on-IQM/pull/105
[#104]: https://github.com/iqm-finland/QDMI-on-IQM/pull/104
[#92]: https://github.com/iqm-finland/QDMI-on-IQM/pull/92
[#78]: https://github.com/iqm-finland/QDMI-on-IQM/pull/78
[#74]: https://github.com/iqm-finland/QDMI-on-IQM/pull/74
[#73]: https://github.com/iqm-finland/QDMI-on-IQM/pull/73
[#67]: https://github.com/iqm-finland/QDMI-on-IQM/pull/67
[#56]: https://github.com/iqm-finland/QDMI-on-IQM/pull/56
[#53]: https://github.com/iqm-finland/QDMI-on-IQM/pull/53
[#52]: https://github.com/iqm-finland/QDMI-on-IQM/pull/52
[#51]: https://github.com/iqm-finland/QDMI-on-IQM/pull/51
[#49]: https://github.com/iqm-finland/QDMI-on-IQM/pull/49
[#37]: https://github.com/iqm-finland/QDMI-on-IQM/pull/37

<!-- Contributor -->

[**@burgholzer**]: https://github.com/burgholzer
[**@marcelwa**]: https://github.com/marcelwa
[**@iqmtjm**]: https://github.com/iqmtjm
[**@denialhaag**]: https://github.com/denialhaag
[**@flowerthrower**]: https://github.com/flowerthrower

<!-- General links -->

[cpr]: https://github.com/libcpr/cpr
[Keep a Changelog]: https://keepachangelog.com/en/1.1.0/
[Common Changelog]: https://common-changelog.org
[Semantic Versioning]: https://semver.org/spec/v2.0.0.html
[munich-quantum-toolkit/workflows]: https://github.com/munich-quantum-toolkit/workflows
