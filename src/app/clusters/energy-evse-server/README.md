# Energy EVSE scalar storage

`EnergyEvseCluster::Config::storage` optionally selects an `EvseStorage` that
outlives the cluster. The default uses `ServerClusterContext::attributeStorage`
and scopes values to the cluster endpoint. Storage is available after `Startup`.
Calls require the Matter stack lock.

Scalar values use native byte order and `NumericAttributeTraits` null sentinels,
matching `AttributePersistence`. `CodegenEnergyEvseCluster` migrates the nine
legacy SafeAttribute scalar keys into the selected store before attribute
restoration. Migration preserves existing destination values and retains a
source value when its destination write fails. Migration logs failures, attempts
the remaining scalars, and allows cluster startup to continue. Malformed source
values are retained for diagnosis or repair.

Applications registering `EnergyEvseCluster` directly can invoke
`MigrateEnergyEvseServerStorage` before `Startup` when upgrading existing
devices while holding the Matter stack lock:

-   When using default storage
    (`EnergyEvseCluster::Config::storage == nullptr`), `cluster.Storage()`
    points to an internal `DefaultEvseStorage` whose
    `AttributePersistenceProvider` is not bound until `Startup`. Calling
    `ReadValue`/`WriteValue` on it before `Startup` returns
    `CHIP_ERROR_INCORRECT_STATE`, causing migration to skip copying legacy
    values. Initialize a temporary `DefaultEvseStorage` with the same
    `AttributePersistenceProvider` and endpoint ID that `Startup` will use, then
    pass it to `MigrateEnergyEvseServerStorage`:

    ```cpp
    if (auto * source = GetSafeAttributePersistenceProvider(); source != nullptr)
    {
        DefaultEvseStorage destination;
        destination.Init(attributeStorage, endpointId);
        LogErrorOnFailure(MigrateEnergyEvseServerStorage(endpointId, *source, destination));
    }
    ```

-   When using custom storage (`EnergyEvseCluster::Config::storage != nullptr`),
    pass the already-initialized custom `EvseStorage` directly to
    `MigrateEnergyEvseServerStorage` before `Startup`.

In both cases, migration logs errors (`CHIP_ERROR_HAD_FAILURES` if any scalar
fails), attempts the remaining keys, and allows cluster startup to continue.

The cluster restores settings and SessionID without invoking change callbacks or
rewriting storage. Settings and SessionID setters persist changes before
updating memory or notifying the delegate. Setters called before startup only
configure initial memory values; stored values take precedence at startup.

The example manager still restores enable deadlines and command limits and
recomputes physical current limits. Missing or invalid command limits keep the
affected charging or discharging direction disabled. The example command
handlers use `cluster.Storage()` to retain their ordered writes: disable a
deadline, store limits, then commit the enabled deadline. MaximumChargeCurrent
and MaximumDischargeCurrent storage holds raw command limits, so changes to
clamped reported currents must not overwrite those keys. This division keeps the
scalar storage change separate from the later physical state and command
migration.

Targets persistence remains unchanged in this step.

Finite saved commands are retained while real time is unavailable, but their
effective current remains zero until the deadline is validated. Demand
processing checks the deadline immediately, and the periodic check can resume
pending demand after time becomes available. A retry retains its requested
direction across deadline processing and never selects the other direction.
Current-limit updates that cannot validate a finite deadline keep the effective
current at zero and schedule a recheck within 30 seconds, preserving any earlier
check. Commands without a deadline do not require a clock.
