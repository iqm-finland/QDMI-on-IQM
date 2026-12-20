# Troubleshooting

## I can't find the device

Compare the path from `iqm-qdmi --catalog_path` with the entry for `iqm-qdmi` in
[MQT Core's list of installed manifests](https://mqt.readthedocs.io/projects/core/latest/qdmi/configuration.html#installed-device-manifests).

If the paths differ, run `python -m iqm.qdmi --catalog_path` with the
interpreter that runs your application. If the package is missing,
[install it](installation.md#python-package) in that environment.

If the paths match but the device ID is missing, check for
[configuration overrides](https://mqt.readthedocs.io/projects/core/latest/qdmi/configuration.html#discovery-and-precedence).
Start a new process after changing the configuration.

## I can't open a session

Check [authentication](configuration.md#authentication-methods) even for a
Resonance mock. If you use `iqm.default`, check the endpoint and backend alias.

## My job timed out

A [request timeout](configuration.md#reuse-a-session) limits one HTTP request.
If a long poll times out, the job may still be running. Keep the
[IQM job ID](usage.md#retrieving-jobs-by-id). For failed jobs, inspect the
[error log](usage.md#retrieving-error-logs).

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
