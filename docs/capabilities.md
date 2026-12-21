# Capabilities and limitations

Choose a [computer or mock](device_catalog.md). Both use the IQM Server API.

| QDMI capability        | Behavior                                                                                                                                                                  |
| ---------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Metadata               | [Opening a session](configuration.md#session-initialization-details) loads the architecture. Query the status to check availability.                                      |
| Sites and operations   | The architecture can include computational resonators. Check the calibrated placements before choosing sites.                                                             |
| Calibration            | Pin a [calibration set](configuration.md#session-configuration) or use the default. Coherence times and gate fidelities depend on the data supplied by the server.        |
| Program formats        | [Submit](usage.md#submitting-jobs) IQM JSON or QIR Base Profile text. Calibration jobs use a [separate interface](usage.md#triggering-calibration-jobs).                  |
| Batching               | Circuits share a format, shot count, calibration, and job status. Read results by input index.                                                                            |
| Queue and reservations | Query queue position while queued, if the server provides it. Set `use_timeslot` to use a reserved timeslot.                                                              |
| Results                | Read [individual shots or counts](usage.md#retrieving-job-results). The device does not return statevectors.                                                              |
| Job retrieval          | Keep the [IQM circuit job ID](usage.md#retrieving-jobs-by-id). Reopening a job restores [server-reported compilation metadata](usage.md#submitting-jobs), when available. |
| Cancellation           | Freeing a handle leaves the remote job running. Request cancellation separately and [check the status](usage.md#waiting-for-jobs).                                        |

## Interpret the results

For IQM JSON, the first measured bit goes on the right. Measuring `QB2` then
`QB1` and getting 1 then 0 produces `01`. The order comes from the measurement
instructions and their qubit lists, independent of the site names.

See
[Run and recover a job](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#run-and-recover-a-job)
for the MQT Core calls to wait, check the status, and reopen an existing job.
