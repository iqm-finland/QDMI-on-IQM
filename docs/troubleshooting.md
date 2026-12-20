# Troubleshooting

## I can't find the device

[Check the installation](installation.md#check-the-installation) in the
environment where you run your application. If `iqm-qdmi --catalog_path` finds
the manifest but MQT Core omits the ID, check for
[configuration overrides](https://mqt.readthedocs.io/projects/core/latest/qdmi/configuration.html#discovery-and-precedence).
Start a new process after changing configuration.

## I can't open a session

Check [authentication](configuration.md#authentication-methods) even for a
Resonance mock. If you use `iqm.default`, check the endpoint and backend alias.

## My job timed out

Save the [IQM job ID](usage.md#retrieving-jobs-by-id). For failed jobs, inspect
the [error log](usage.md#retrieving-error-logs). A long poll can end while the
job is still running.

[Reopen the job](https://mqt.readthedocs.io/projects/core/latest/qdmi/driver.html#run-and-recover-a-job)
to check its status. If submission failed before you received an ID, check the
provider's job history before trying again. Submitting again could duplicate the
work.

## My counts look reversed

Check measurement order and the order of sites in each instruction. Compare a
shot with only one bit set against the
[result ordering example](capabilities.md#interpret-the-results).

## A query returns `QDMI_ERROR_NOTSUPPORTED`

Gate durations are unavailable. A missing fidelity can also mean the selected
calibration lacks that metric. Check the
[supported capabilities](capabilities.md) before relying on an optional
property.

## Report a problem

[Contact support](support.md) with the package versions, platform, and a minimal
example. Remove credentials, account identifiers, and private service responses.
