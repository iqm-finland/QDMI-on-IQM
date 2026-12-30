# Native device usage

Use the [C/C++ API](c-cpp-api.md) to inspect a calibration, submit a circuit,
and retrieve the results. For supported inputs and outputs, see
[Capabilities and limitations](capabilities.md).

(prebuilt-c-device)=
(authentication-methods)=
(tls-certificates)=
(session-configuration)=
(session-initialization-details)=
## Configuring the QDMI Device

[Install the library](installation.md#prebuilt-c-device), then
[configure authentication](configuration.md#authentication-methods) and
[session parameters](configuration.md#session-configuration).
For private certificate authorities, see
[TLS certificates](configuration.md#tls-certificates).

## Using the Device with MQT Core

[Choose a device ID](device_catalog.md) or
[deploy the driver and device](installation.md#mqt-core-integration) with your
application.

### Migrating backend selection

See the
[backend selection migration table](device_catalog.md#migrating-backend-selection).

## Running Jobs via Slurm

See [IQM on Slurm](slurm.md) for cluster jobs.

## Understanding Quantum Architecture and Calibration Sets

The IQM Server API distinguishes between two types of quantum architecture:

### Static Quantum Architecture

The **static quantum architecture** defines the physical layout of the quantum
computer:

- **Qubits**: The set of available qubits (e.g., "QB1", "QB2", "QB3", etc.)
- **Connectivity**: The coupling map showing which qubits are connected and can
  interact

This information is fixed for a given quantum computer and fetched once during
session initialization.

### Dynamic Quantum Architecture

The **dynamic quantum architecture** defines the calibrated operations available
on the quantum computer:

- **Calibrated Gates**: The set of gates that are currently calibrated and ready
  to use
- **Gate Implementations**: The specific implementations of each gate (e.g.,
  "phased_rx" for prx)
- **Calibration Set ID**: A unique identifier for the current calibration data

The dynamic architecture is tied to a specific **calibration set**. Each time
the quantum computer is calibrated, a new calibration set is created with
updated gate implementations and quality metrics.

### Calibration Sets

A **calibration set** represents a snapshot of the quantum computer's
calibration data at a specific point in time. It includes:

- The set of calibrated gates and their implementations
- Quality metrics for qubits (T1, T2 coherence times)
- Quality metrics for operations (gate fidelities)

Without a selector, session initialization resolves the server's default
calibration set. Every session retains its resolved architecture and metrics for
its lifetime. A calibration job returns a new set ID; open a new session with
that ID before compiling and running circuits against the new set.

Each local circuit job uses the session calibration for submission. Query
`IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID` for this null-terminated UUID
string. Once the server reports the calibration used for compilation, the job
returns that UUID. A retrieved job only reports the UUID from the server. Its
current session can use a different calibration.

## Querying Device Information

The QDMI device allows you to query various information about the quantum
computing hardware, such as the available qubits, operations, and their
properties. Architecture and calibration information is fetched during session
initialization and kept in memory for efficient querying. Dynamic properties,
such as queue length, are fetched when queried.

The following properties about the device can be queried via the
`IQM_QDMI_device_session_query_device_property` function:

- `QDMI_DEVICE_PROPERTY_NAME`: The name/alias of the quantum computer.
- `QDMI_DEVICE_PROPERTY_VERSION`: The version of the IQM QDMI device
  implementation.
- `QDMI_DEVICE_PROPERTY_LIBRARYVERSION`: The version of the QDMI library.
- `QDMI_DEVICE_PROPERTY_STATUS`: The current status of the device (e.g., idle,
  busy). It is derived from what the IQM Server reports about the quantum
  computer at the time of the query — its health, the availability of its queue,
  and the number of queued jobs — so it accounts for jobs submitted outside of
  QDMI as well. Resonance reports maintenance explicitly and nests the health
  reading under `health`. An unhealthy device also reports maintenance. On older
  servers without an explicit operational status, an empty list of queue windows
  indicates maintenance. An online mock can accept jobs without any
  pay-as-you-go windows.
- `QDMI_DEVICE_PROPERTY_QUEUELENGTH`: The current number of jobs waiting in the
  selected quantum computer's queue, if the IQM backend exposes queue
  availability.
- `QDMI_DEVICE_PROPERTY_QUBITSNUM`: The number of qubits available on the
  device.
- `QDMI_DEVICE_PROPERTY_SITES`: The list of available sites on the device.
- `QDMI_DEVICE_PROPERTY_OPERATIONS`: The list of available calibrated operations
  on the device.
- `QDMI_DEVICE_PROPERTY_COUPLINGMAP`: The coupling map between sites on the
  device.
- `QDMI_DEVICE_PROPERTY_ISFULLYCONNECTED`: Reports `false` when the coupling map
  has fewer entries than ordered pairs. Clients can query the coupling map
  directly when this property is unavailable.
- `IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID`: The current calibration set ID
  used by the session.

**Note:** Sites and qubits are not the same quantity. On devices with
computational resonators, the site list also contains these resonators, so it is
longer than the qubit count. Allocate registers from
`QDMI_DEVICE_PROPERTY_QUBITSNUM` and address hardware through the site list.

The following properties about every site (qubit) can be queried via the
`IQM_QDMI_device_session_query_site_property` function:

- `QDMI_SITE_PROPERTY_NAME`: The name of the qubit (e.g., "QB1", "QB2").
- `QDMI_SITE_PROPERTY_INDEX`: The index of the qubit.
- `QDMI_SITE_PROPERTY_T1`: The T1 coherence time of the qubit in microseconds
  (if available).
- `QDMI_SITE_PROPERTY_T2`: The T2 coherence time of the qubit in microseconds
  (if available).

The following properties about every operation can be queried via the
`IQM_QDMI_device_session_query_operation_property` function:

- `QDMI_OPERATION_PROPERTY_NAME`: The name of the operation (e.g., "prx", "cz",
  "measure").
- `QDMI_OPERATION_PROPERTY_QUBITSNUM`: The number of qubits the operation acts
  on.
- `QDMI_OPERATION_PROPERTY_PARAMETERSNUM`: The number of parameters the
  operation has.
- `QDMI_OPERATION_PROPERTY_SITES`: The ordered placements of the default
  calibrated gate implementation.
- `QDMI_OPERATION_PROPERTY_ISAPPLICABLEEVERYWHERE`: Reports whether a one-site
  gate is available on every site or whether the reported tuples rule out
  universal applicability for a multi-site gate. Both applicability and
  connectivity include computational resonators among the sites.
- `QDMI_OPERATION_PROPERTY_FIDELITY`: The fidelity of the operation (if
  available, may be qubit-specific).

**Note:** The available operations are determined by the current calibration
set. Quality metrics (T1, T2, fidelities) are fetched from the server's
calibration set quality metrics endpoint if available. The QDMI device does not
support querying operation durations, as this information is not provided by the
IQM Server API.

## Submitting jobs

Set one or more programs in a common format with
`IQM_QDMI_device_job_set_programs`. Set the shared shot count with
`QDMI_DEVICE_JOB_PARAMETER_SHOTSNUM`; it must be positive and defaults to one.
The device adds the session calibration set ID.

Optional IQM `CircuitJobDefinition` fields go in a JSON object with exactly one
trailing NUL byte in `IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS`:

```cpp
const std::string options = R"({"dd_mode":"enabled","active_reset_cycles":2})";
const auto status = IQM_QDMI_device_job_set_parameter(
    job, IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS, options.size() + 1,
    options.c_str());
```

Check `status` before submitting the job. The object applies to every program in
the job and replaces any previously set object. Omit it or set `{}` to use
server defaults. The device validates the JSON object and reserves `circuits`,
`shots`, and `calibration_set_id` for the programs, shot count, and session
configuration. The IQM service defines the supported optional fields and values
in its
[`PostJobsRequest` model](https://docs.iqm.tech/iqm-station-control-client/api/iqm.station_control.interface.models.circuit.PostJobsRequest.html).
Set `"use_timeslot": true` in the options to submit the circuit job to the
reserved timeslot queue. Omit the option or set it to `false` for the on-demand
queue. Calibration jobs use a separate request format.

Execution requires the requested number of shots. Omit `heralding_mode` or use
`"none"`. Setting the shot-discarding `"zeros"` mode returns
`QDMI_ERROR_NOTSUPPORTED`; rejected options leave the job's current settings
intact.

After submission, `QDMI_DEVICE_JOB_PROPERTY_QUEUEPOSITION` reports the number of
jobs ahead while the job is queued. Each queue position query refreshes the job
status and queue position from the IQM server. The query returns
`QDMI_ERROR_BADSTATE` when the refreshed job is not queued and
`QDMI_ERROR_NOTSUPPORTED` when the server does not provide a trustworthy queue
position.

Query `IQM_QDMI_DEVICE_JOB_PROPERTY_TIMELINE` for the latest server timeline as
a NUL-terminated JSON array. Submission, status checks and retrieval by ID
capture the timeline when IQM supplies one. Reading the property makes no HTTP
request. Before submission, the query returns `QDMI_ERROR_BADSTATE`. For a
submitted or retrieved job, it returns `QDMI_ERROR_NOTSUPPORTED` if the server
has yet to provide a timeline. A later status check can supply one. An empty
array (`[]`) is a valid snapshot.

Use `IQM_QDMI_DEVICE_JOB_PROPERTY_ERROR_MESSAGES` to read the server's error
messages as a NUL-terminated JSON array. Messages containing the request's
bearer token are redacted. A status check updates the cached messages and
compilation calibration, including for retrieved jobs. Unavailable metadata
returns `QDMI_ERROR_NOTSUPPORTED`.

The QDMI device currently supports the following program formats:

- **QIR Base Profile Strings** (`QDMI_PROGRAM_FORMAT_QIRBASESTRING`): QIR base
  profile programs as strings.
- **IQM JSON** (`QDMI_PROGRAM_FORMAT_IQMJSON`): IQM's native JSON circuit
  format.

Pass QIR and JSON programs as strings with exactly one trailing NUL byte. The
program-list setter copies all programs before returning. They share the format,
shots per circuit, and other job parameters, and are submitted together in one
IQM job. Programs and results are indexed in input order, starting at zero; use
`IQM_QDMI_device_job_get_program` to read a stored program. IQM exposes one
outcome for the entire job; `IQM_QDMI_device_job_get_program_status` returns
`QDMI_ERROR_NOTSUPPORTED` for individual outcomes.

The number of programs is available through
`QDMI_DEVICE_JOB_PROPERTY_PROGRAMSNUM`.

### Native delay

IQM JSON allows a delay between operations. The instruction's `duration`
argument is a nonnegative time in seconds. For example, a delay of 40 ns on one
physical qubit is expressed as

```json
{"name": "delay", "locus": ["QB1"], "args": {"duration": 4e-8}}
```

The device exposes delay as a single-qubit operation with one parameter. When
IQM's dynamic architecture does not list a calibrated delay gate, the device
reports it on the registered qubit sites. The duration is a minimum waiting
time. The server compiler rounds the delay to hardware granularity, and
scheduling constraints can lengthen it. Duration and fidelity metrics for
individual delays are not available through QDMI. See the
[IQM delay documentation](https://docs.iqm.tech/iqm-client/api/iqm.iqm_client.models.html#delay).

### In-circuit reset

Use `reset` to return a qubit to the ground state during a circuit.

```json
{"name": "reset", "locus": ["QB1"], "args": {}}
```

The device reports the reset placements supplied by IQM. When the dynamic
architecture omits `reset`, the device looks for single-qubit placements shared
by the default implementations of `measure`, `cc_prx` and `prx`. IQM's
[conditional reset](https://docs.iqm.tech/iqm-client/api/iqm.iqm_client.models.html#reset)
uses the measurement to condition a drive on the same qubit. The station checks
feedback availability during compilation. The device reports no timing or
fidelity estimate for this composite operation.

A `reset_wait` calibration alone only provides passive relaxation. The
`active_reset_cycles` job option controls preparation before the circuit.

### Native classical feedback

IQM JSON allows a measurement to supply a feedback bit for a subsequent `cc_prx`
operation. A circuit can use the same measurement for multiple conditional
operations. Measurement feedback keys must be unique within the circuit. Every
conditional operation references a preceding measurement and names one of its
measured qubits. QDMI-on-IQM checks these references before submission. IQM
checks the available routes and hardware-specific constraints when compiling the
circuit.

The optional `IQM_QDMI_DEVICE_PROPERTY_PAYLOAD_CAPABILITIES` property
(`QDMI_DEVICE_PROPERTY_CUSTOM3`) returns a NUL-terminated UTF-8 JSON document
using MQT Core's `mqt.payload-capabilities.v1` convention. The top-level
`feedback_routes` array contains pairs of `QDMI_SITE_PROPERTY_INDEX` values in
measurement-to-drive order. Each pair appears once. Self-feedback and reverse
routes require their own entries. The device advertises `forward-branching` only
when at least one route is available. In IQM JSON a `cc_prx` applies a PRX when
one measured bit is set.

The first query joins the session's calibrated measurements and conditional
drives with the station's probe lines and accepted readout channels. The device
caches the result for this session. Query
`IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID` for the calibration in use. An
absent `feedback_routes` field means wiring is unknown. This includes stations
with multiple chip designs when the session cannot identify which one applies.
An empty array means no routes were found. IQM still checks timing and
simultaneous use of feedback signals.

If all qubit drives report the same sampling rate, the optional `dt` field gives
the duration of one sample in seconds. A 2 GHz drive has `dt = 5e-10`. The pulse
compiler rounds delays up to supported instruction durations. The calibration
time unit is independent of this sample period.

See the [Python feedback example](python_package.md#native-classical-feedback).

## Retrieving jobs by ID

Use `IQM_QDMI_device_session_retrieve_device_job_by_id` with the job ID returned
for an IQM circuit job by `QDMI_DEVICE_JOB_PROPERTY_ID` to obtain a new local
handle for an existing IQM circuit job:

```cpp
IQM_QDMI_Device_Job retrieved_job = nullptr;
const int ret = IQM_QDMI_device_session_retrieve_device_job_by_id(
    session, job_id.c_str(), &retrieved_job);
```

The device validates the ID with the IQM Server using the current session
credentials and initializes the handle with the remote job's current status.
Retrieving does not clone or submit the job. Parameters cannot be changed and
the retrieved handle cannot be submitted again. Freeing it only releases the
local handle; it does not cancel or delete the remote job. Check or wait for
completion before retrieving results. Retrieval reads the IQM job payload to
restore the program count and shots per circuit. JSON circuit payloads also
identify the IQM JSON format; other historical format metadata and original
program bytes are not reconstructed. Their property queries return
`QDMI_ERROR_NOTSUPPORTED`.

## Retrieving Job Results

After a job completes execution, you can retrieve the measurement results in
different formats. The IQM QDMI device supports retrieving results as histogram
counts or as individual shot measurements.

### Result Formats

The following result formats are supported:

- **`QDMI_JOB_RESULT_HIST_KEYS`**: Returns the bitstring keys from the
  measurement histogram as a comma-separated string.
- **`QDMI_JOB_RESULT_HIST_VALUES`**: Returns the corresponding count values as
  an array of `size_t`.
- **`QDMI_JOB_RESULT_SHOTS`**: Returns individual shot measurements as a
  comma-separated string of bitstrings.

### Retrieving Histogram Results

Histogram results provide aggregated measurement counts for each unique outcome.
This is the most common format for analyzing quantum circuit results.

```cpp
// Wait for job completion
IQM_QDMI_device_job_wait(job, 0);

// Get histogram keys (bitstrings)
size_t keys_size = 0;
IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                0, nullptr, &keys_size);
std::vector<char> keys_buffer(keys_size);
IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_KEYS,
                                keys_size, keys_buffer.data(), nullptr);
std::string keys(keys_buffer.data());
// keys contains: "00,01,10,11" (example)

// Get histogram values (counts)
size_t values_size = 0;
IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_VALUES,
                                0, nullptr, &values_size);
std::vector<size_t> values(values_size / sizeof(size_t));
IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_HIST_VALUES,
                                values_size, values.data(), nullptr);
// values contains: {25, 15, 18, 6} (example counts for each key)
```

The histogram keys are returned as a comma-separated string, and the values are
returned as an array of counts. The keys and values are in the same order, so
after parsing the keys string by splitting on commas, the i-th parsed key
corresponds to `values[i]`.

Example of parsing the keys string:

```cpp
// Parse keys string into individual bitstrings
std::vector<std::string> key_list;
std::stringstream ss(keys);
std::string token;
while (std::getline(ss, token, ',')) {
  key_list.push_back(token);
}

// Now key_list[i] corresponds to values[i]
for (size_t i = 0; i < key_list.size(); ++i) {
  std::cout << "Outcome " << key_list[i] << ": " << values[i] << " times\n";
}
```

### Retrieving Individual Shot Measurements

Individual shot measurements provide the raw measurement outcome for each
execution of the circuit. This is useful for analyzing shot-to-shot correlations
or performing custom post-processing.

```cpp
// Wait for job completion
IQM_QDMI_device_job_wait(job, 0);

// Get individual shots
size_t shots_size = 0;
IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                0, nullptr, &shots_size);
std::vector<char> shots_buffer(shots_size);
IQM_QDMI_device_job_get_results(job, 0, QDMI_JOB_RESULT_SHOTS,
                                shots_size, shots_buffer.data(), nullptr);
std::string shots(shots_buffer.data());
// shots contains: "00,10,01,11,00,10,..." (one bitstring per shot)
```

Each bitstring in the result represents the measurement outcome for one shot.
The bitstrings are ordered chronologically (shot 1, shot 2, shot 3, etc.).

For IQM JSON, output bits follow measurement-instruction order, then each
instruction's `locus` order. Bit zero appears on the right, and leading zeros
are retained. For example, measuring `locus: ["QB2", "QB1"]` with backend
columns `[1, 0]` produces `"01"`. This order applies to shots and histogram
keys, including circuit batches and jobs retrieved by ID. Measurement keys
identify columns; their spelling and physical site names do not determine output
positions.

### Unsupported Result Formats

The following QDMI standard result formats (see `QDMI_JOB_RESULT_T`) are
**not supported** by the IQM QDMI device because IQM quantum computers return
measurement data, not state vectors or probability distributions:

- `QDMI_JOB_RESULT_STATEVECTOR_DENSE`
- `QDMI_JOB_RESULT_STATEVECTOR_SPARSE_KEYS` /
  `QDMI_JOB_RESULT_STATEVECTOR_SPARSE_VALUES`
- `QDMI_JOB_RESULT_PROBABILITIES_DENSE`
- `QDMI_JOB_RESULT_PROBABILITIES_SPARSE_KEYS` /
  `QDMI_JOB_RESULT_PROBABILITIES_SPARSE_VALUES`

Attempting to retrieve these formats will return `QDMI_ERROR_NOTSUPPORTED`.

## Triggering Calibration Jobs

<!-- Doxygen creates this page in the HTML output directory. -->
<!-- rumdl-disable MD057 -->
See the [calibration extension](cpp/calibration_8h.html){.external} for the C
API.
<!-- rumdl-enable MD057 -->

Use `IQM_QDMI_device_job_submit_calibration` from `iqm_qdmi/calibration.h`. The
extension returns `QDMI_ERROR_NOTSUPPORTED` if the server does not support
calibration jobs, as checked during session initialization.

Create a regular IQM job and use `IQM_QDMI_device_job_set_programs` to set one
`QDMI_PROGRAM_FORMAT_IQMJSON` program containing the calibration configuration
as a NUL-terminated JSON string according to the IQM Server API. Call the
extension instead of `IQM_QDMI_device_job_submit`. The extension ignores the
program format, shot count, and circuit-specific parameters. After submission,
program-format and shot-count queries return `QDMI_ERROR_NOTSUPPORTED`. The
usual job check, wait, cancel, and free functions remain available.

After the calibration job completes, read its new calibration set ID with
`IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID`. The session continues to use its
original calibration and cached device properties. To use the new set,
initialize a new session with its ID through
`IQM_QDMI_DEVICE_SESSION_PARAMETER_CALIBRATION_SET_ID`.

The caller supplies a buffer for the resulting UUID (37 bytes including the
terminating NUL):

```cpp
#include "iqm-qdmi-device/constants.h"
#include "iqm_qdmi/calibration.h"

int calibrate(IQM_QDMI_Device_Session session, const char *config,
              size_t config_size, char *calibration_id, size_t id_size) {
  IQM_QDMI_Device_Job job = nullptr;
  auto status = IQM_QDMI_device_session_create_device_job(session, &job);
  if (status != QDMI_SUCCESS) {
    return status;
  }
  constexpr auto format = QDMI_PROGRAM_FORMAT_IQMJSON;
  const void *program = config;
  status = IQM_QDMI_device_job_set_programs(job, format, 1, &config_size,
                                        &program);
  if (status == QDMI_SUCCESS) {
    status = IQM_QDMI_device_job_submit_calibration(job);
  }
  if (status == QDMI_SUCCESS) {
    status = IQM_QDMI_device_job_wait(job, 0);
  }
  if (status == QDMI_SUCCESS) {
    status = IQM_QDMI_device_job_get_results(
        job, 0, IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID, id_size, calibration_id,
        nullptr);
  }
  IQM_QDMI_device_job_free(job);
  return status;
}
```

**Note:** Calibration jobs use different API endpoints than regular circuit
jobs:

- Submit: `/cocos/api/v4/calibration/runs` (calibration job endpoint)
- Status: `/cocos/api/v4/calibration/runs/<job_id>/status` (calibration job
  status endpoint)
- Abort: `/cocos/api/v4/calibration/runs/<job_id>/abort` (calibration job abort
  endpoint)

## Retrieving error logs

If a submitted job fails, the QDMI device will automatically log detailed error
information to help diagnose the problem. All errors are logged as ERROR level
messages, and any informational messages are logged as DEBUG level messages.

When you check a job's status using `IQM_QDMI_device_job_check()` and the job
has failed, all errors and messages will be automatically logged:

```cpp
auto *job = client.submit_job(TEST_PROGRAM, QDMI_PROGRAM_FORMAT_QIRBASESTRING);
IQM_QDMI_device_job_wait(job, 0);

QDMI_Job_Status status;
IQM_QDMI_device_job_check(job, &status);
// All errors and messages have already been logged automatically
// Check your log output for details about the failure
```

## Logging

The project provides a simple logging mechanism to help you debug your
application. You can control the logging level by setting the `IQM_LOG_LEVEL`
environment variable. The following logging levels are available:

- `NONE`: No logging.
- `ERROR`: Log only errors.
- `INFO`: Log errors and info messages.
- `DEBUG`: Log errors, info, and debug messages.

By default, the logging level is set to `ERROR`. Any other value disables
logging entirely. Messages at disabled levels are not constructed.

Logs are written to standard error. Set `IQM_LOG_LEVEL` before starting the
application; the logger reads it once, on first use.

HTTP failures report the status and available provider error codes, messages and
request IDs. Unstructured responses report the body size and content type.
Transport failures report the CPR error name. Provider diagnostics escape
control characters and redact fields that contain an exact match for the
request's bearer token. Raw bodies and request URLs stay out of HTTP logs at
every level.

:::{note}
`IQM_CPP_API_LOG_LEVEL` is a deprecated alias for `IQM_LOG_LEVEL`. It is only
read when `IQM_LOG_LEVEL` is unset or empty, and using it logs a notice at
`ERROR` level. It will be removed in a future release.
:::

## Waiting for jobs

`IQM_QDMI_device_job_wait` uses the IQM Server API's long-polling support for
circuit jobs. The server returns as soon as the job finishes, fails or is
canceled. Each request asks the server to wait up to ten seconds. If the server
reports that this interval expired, the device updates the job metadata and
immediately renews the request within the remaining wait budget.

The device reserves one second of the configured request timeout for transport.
For request timeouts below two seconds, calibration jobs and servers that ignore
the long-poll parameters, it waits one second between status checks.
`IQM_QDMI_device_job_check` and queue position queries always request the
current status without waiting for completion.

## Retrying reads

The device can retry a read of device metadata, a job payload or results once if
it cannot connect, receives an empty or truncated reply, encounters a receive
error or gets HTTP 502, 503 or 504. The 100 ms delay and retry count toward the
request timeout. The device skips the retry if the response includes
`Retry-After` or the remaining time is 100 ms or less.

This retry does not apply to status checks, long polls, submissions or
cancellations. HTTP 429 responses follow the rate limits below.

## Rate limiting

The [IQM Server API](https://resonance.iqm.tech/docs/api-reference) meters
requests per account. Resonance currently allows 3,000 units per rolling
ten-second window and blocks requests for 30 seconds if the quota is exceeded. A
job status request costs 10 units, including a long poll. Submission costs 100
units plus 100 per 10 MiB of payload. Limits and costs can change.

Every successful response reports `RateLimit-Limit` and `RateLimit-Remaining`. A
session follows what its own requests were told and waits out the rest of the
window once the remaining quota falls below ten percent of the limit, which is
far cheaper than the block it avoids. Set `IQM_RATE_LIMIT_THRESHOLD_PERCENT` to
another whole percentage to move that point, or to `0` to take the block
instead. The wait comes out of the timeout of the request that triggered it; a
request with less time than that left proceeds without waiting. Other clients
using the same account spend from the same quota, so the device still honors the
`Retry-After` header of an HTTP 429 response.
