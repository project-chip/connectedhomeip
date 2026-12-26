# Pump Configuration and Control Cluster

`PumpConfigurationAndControlCluster` is a code-driven implementation of the Pump
Configuration and Control cluster. It is based on `DefaultServerCluster` and
keeps all attribute values in the cluster object instead of the Ember attribute
store.

## Files

| File                                    | Purpose                                                                                     |
| --------------------------------------- | ------------------------------------------------------------------------------------------- |
| `PumpConfigurationAndControlCluster.h`  | Cluster class, `Config`, `FixedAttributes` and `OptionalAttributes`                         |
| `PumpConfigurationAndControlDelegate.h` | `Delegate` interface and `RemoteSensorType`                                                 |
| `CodegenIntegration.h/.cpp`             | Creates clusters from the ZAP configuration, `FindClusterOnEndpoint`, `ApplicationDelegate` |

## Attributes

| Attribute group                                  | Source of the value                                                                                                                                                                                                              |
| ------------------------------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| MaxPressure, MaxSpeed, MaxFlow, Min/Max\* limits | `Config::fixedAttributes`. Fixed, there are no setters. Out-of-range values and `Max* < Min*` in any limit pair are replaced with null.                                                                                          |
| OperationMode, ControlMode                       | Writable. Validated against the FeatureMap. Persisted.                                                                                                                                                                           |
| EffectiveOperationMode                           | Follows OperationMode, Local while LocalOverride is set or the local settings are active (see [Effective modes](#effective-modes)). Not persisted: it is rebuilt from the persisted OperationMode and live hardware local state. |
| EffectiveControlMode                             | Computed by the cluster, or set by the application when owned by the application (see [Effective modes](#effective-modes)). Application overrides set while EffectiveOperationMode matches OperationMode are persisted.          |
| LifetimeRunningHours, LifetimeEnergyConsumed     | Writable by clients and the application. Persisted. Rollover to 0 past the maximum value during runtime accumulation is handled by the application.                                                                              |
| PumpStatus, Capacity, Speed, Power               | Set by the application. Capacity rejects negative values. Capacity, Speed and Power use quieter reporting (`Q` quality): changes are reported at most once per second and on null transitions.                                   |

`LifetimeRunningHours` values stored in the 3-byte `int24u` format by earlier
implementations are loaded at startup and stored again in the current format.

Optional attributes are enabled with the `Config::optionalAttributes`.
`OptionalAttributes` is used instead of `OptionalAttributeSet` because the
ControlMode attribute ID (0x21) does not fit in its 32-bit mask.

The Min/Max limit attributes follow their conformance: an attribute is present
when its feature is enabled, or when the Automatic feature is enabled and its
bit is set in `Config::optionalAttributes`.

Setters of optional attributes that are not enabled return
`UnsupportedAttribute`.

When no ControlMode value is configured, or when the configured mode requires a
feature that is not enabled, the first supported mode in `ControlModeEnum` order
is used.

The spec requires at least one of the ConstantPressure, CompensatedPressure,
ConstantFlow, ConstantSpeed and ConstantTemperature features. Undefined bits in
`Config::features` (outside bits 0 to 6) are masked out with an error log, and
`Startup` logs an error when none of the required control mode features is
enabled.

## Delegate

A `Delegate` is required. It is passed by reference in `Config` and must outlive
the cluster.

| Method                  | Called when                                                                          |
| ----------------------- | ------------------------------------------------------------------------------------ |
| `GetRemoteSensorType`   | The effective modes are computed while EffectiveOperationMode is Normal              |
| `OnOperationModeMinMax` | EffectiveOperationMode changes to Minimum or Maximum                                 |
| `OnAttributeChanged`    | Any attribute value changed: client write, application setter or computed by cluster |

## Effective modes

| EffectiveOperationMode | EffectiveControlMode                                                                                                                                                                                                      | Delegate call           |
| ---------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------- |
| Normal                 | Remote sensor mode if `GetRemoteSensorType` reports a sensor, otherwise ControlMode. When no sensor is reported and ControlMode is Automatic or disabled, the application may override it with `SetEffectiveControlMode`. | `GetRemoteSensorType`   |
| Minimum, Maximum       | ConstantSpeed                                                                                                                                                                                                             | `OnOperationModeMinMax` |
| Local                  | ControlMode when entering Local. The application owns it and may override it with `SetEffectiveControlMode`; ControlMode writes do not overwrite it while EffectiveOperationMode is Local.                                | none                    |

EffectiveOperationMode is Local while the LocalOverride bit of PumpStatus is set
or the local settings are active (see [Local settings](#local-settings)), and
OperationMode otherwise. EffectiveControlMode is computed when
EffectiveOperationMode changes, when ControlMode changes outside Local effective
operation mode, and when the active remote sensor changes. The RemotePressure,
RemoteFlow and RemoteTemperature bits of PumpStatus are owned by the cluster
(ignored in `SetPumpStatus`) and updated with the same computation. A remote
sensor whose control mode feature is not enabled is ignored.

`SetEffectiveControlMode` returns `InvalidInState` when the cluster computes
EffectiveControlMode: in Minimum and Maximum effective operation mode, while a
remote sensor is active, and in Normal effective operation mode when ControlMode
is enabled and not Automatic.

`OnOperationModeMinMax` is called when EffectiveOperationMode changes to Minimum
or Maximum: when OperationMode changes outside Local, and when the pump leaves
Local. A ControlMode change while OperationMode is Minimum or Maximum does not
call it again, because ControlMode does not affect how the pump runs in these
modes.

### Local settings

The spec sets EffectiveOperationMode to Local while the pump is physically set
to run with its local settings. The application reports this with
`SetLocalSettingsActive(true)` (requires the LocalOperation feature). While it
is active:

-   EffectiveOperationMode is Local, remote sensor control is suspended and the
    application owns EffectiveControlMode.
-   OperationMode and ControlMode writes succeed and are persisted, but do not
    change the effective modes and do not call `OnOperationModeMinMax`.

`SetLocalSettingsActive(false)` applies the current OperationMode and
ControlMode, and calls `OnOperationModeMinMax` if OperationMode is Minimum or
Maximum. EffectiveOperationMode stays Local while LocalOverride is set or
OperationMode is Local.

`SetEffectiveOperationMode` is kept for applications that set the attribute
directly: Local activates the local settings, the current OperationMode
deactivates them, and other values return `InvalidInState`, because the spec
allows EffectiveOperationMode to differ from OperationMode only by being Local.
When OperationMode is Local, use `SetLocalSettingsActive` to deactivate the
local settings.

### LocalOverride

The LocalOverride bit of PumpStatus means that hardware, such as an external
STOP button or a local HMI, overrides the device control. As required by the
spec, while the application has this bit set with `SetPumpStatus`:

-   EffectiveOperationMode is Local.
-   All supported OperationMode writes return `FAILURE`, for client writes and
    for `SetOperationMode` (including writing the current value). Unsupported
    values return `CONSTRAINT_ERROR`.
-   `SetEffectiveOperationMode` returns `InvalidInState` for modes other than
    Local.
-   Remote sensor control is suspended (the Remote\* bits of PumpStatus are
    cleared), the application owns EffectiveControlMode, and ControlMode writes
    do not overwrite EffectiveControlMode.

When the bit is cleared, EffectiveOperationMode is set back to OperationMode,
EffectiveControlMode and the remote sensor bits of PumpStatus are recomputed,
and `OnOperationModeMinMax` is called if OperationMode is Minimum or Maximum. If
the local settings are still active, EffectiveOperationMode stays Local: the
pump is still physically set to run with its local settings.

The Local operation mode requires the LocalOperation feature. Without it,
`SetPumpStatus` returns `ConstraintError` when the LocalOverride bit is set.

Call `OnRemoteSensorChanged()` when the value returned by `GetRemoteSensorType`
changes. It only has an effect while the cluster is started,
EffectiveOperationMode is Normal, and the active remote sensor differs from the
one used for the last computation. It never changes EffectiveOperationMode,
never overwrites the EffectiveControlMode set by the application in Local mode
and never calls `OnOperationModeMinMax`.

At startup, effective modes are rebuilt from the restored OperationMode and
ControlMode:

-   EffectiveOperationMode is not persisted: it is set to Local if LocalOverride
    is already set or the local settings are active, otherwise to OperationMode.
    Set physical local state (`SetLocalSettingsActive`,
    `SetEffectiveOperationMode`) again after a restart.
-   In Normal effective operation mode, the delegate is asked for the remote
    sensor.
-   EffectiveControlMode restores a persisted application override set via
    `SetEffectiveControlMode` when EffectiveOperationMode matches OperationMode
    and the application owns EffectiveControlMode (OperationMode is Local, or
    Normal with no remote sensor and either ControlMode is Automatic or
    ControlMode is disabled). Otherwise, EffectiveControlMode is computed as
    described in the table above.
-   Cluster-computed updates clear any stored EffectiveControlMode override so
    stale overrides are not restored after a restart. Overrides set while in
    temporary hardware Local operation (LocalOverride or local settings active
    while OperationMode is not Local) are not persisted.
-   When ControlMode is disabled, a vendor-specific mode set via
    `SetEffectiveControlMode` in Normal mode (with no remote sensor) is
    persisted and restored after temporary transitions through Minimum, Maximum,
    Local, or a remote sensor, including across restarts.

Startup does not call `OnOperationModeMinMax` or `OnAttributeChanged`, because
the application and the Level Control cluster may not be ready yet.

## ZAP based applications

`CodegenIntegration.cpp` creates one cluster per endpoint from the ZAP
configuration:

-   FeatureMap and the enabled optional attributes come from ZAP.
-   The fixed attributes, OperationMode and ControlMode use the ZAP default
    values. Configure the hardware limits of the pump as ZAP defaults.
-   When ControlMode is not enabled, the EffectiveControlMode default is used as
    the control mode of the pump.
-   The cluster gets a delegate owned by the integration. When the pump enters
    Minimum or Maximum operation, it sets the Level Control CurrentLevel to
    MinLevel (at least 1) or MaxLevel on the same endpoint.

Applications can install an `ApplicationDelegate` to report a remote sensor and
to be told about attribute changes:

```cpp
class MyPumpDelegate : public PumpConfigurationAndControl::ApplicationDelegate
{
public:
    PumpConfigurationAndControl::RemoteSensorType GetRemoteSensorType(EndpointId endpointId) override;
    void OnAttributeChanged(EndpointId endpointId, AttributeId attributeId) override;
};

MyPumpDelegate gPumpDelegate;

// Before or after server initialization:
LogErrorOnFailure(PumpConfigurationAndControl::SetApplicationDelegate(endpointId, &gPumpDelegate));

// When the remote sensor connects or disconnects:
if (auto * pump = PumpConfigurationAndControl::FindClusterOnEndpoint(endpointId); pump != nullptr)
{
    pump->OnRemoteSensorChanged();
}
```

`SetApplicationDelegate` queries the remote sensor again if the cluster is
already started. If the new delegate reports the same remote sensor, nothing
changes: an EffectiveControlMode override set by the application is kept. The
`ApplicationDelegate` is preserved across temporary endpoint shutdowns and
removed when the endpoint is permanently removed.

## Migrating from the Ember implementation

The attributes are no longer stored by Ember, and the generated
`PumpConfigurationAndControl::Attributes::<Name>::Get/Set` functions in
`Accessors.h` are gone. `CodegenIntegration.h` declares functions with the same
signatures that forward to the cluster, so most application code only needs one
more include:

```cpp
#include <app/clusters/pump-configuration-and-control-server/CodegenIntegration.h>

// Unchanged application code:
PumpConfigurationAndControl::Attributes::PumpStatus::Set(endpointId, pumpStatus);
```

| Before                                                                  | After                                                                                                                                                                                                                                                                                                                                          |
| ----------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `Attributes::<Name>::Get/Set/SetNull` for non-fixed attributes          | Same call, with the `CodegenIntegration.h` include                                                                                                                                                                                                                                                                                             |
| `Attributes::Max*/Min*::Set` at runtime                                 | Not available. Use ZAP default values, or `Config::fixedAttributes`                                                                                                                                                                                                                                                                            |
| `Attributes::<Name>::Set(endpoint, value, MarkAttributeDirty)`          | Not available. The setters report changes                                                                                                                                                                                                                                                                                                      |
| `MatterReportingAttributeChangeCallback` after a setter                 | Not needed. The setters report changes                                                                                                                                                                                                                                                                                                         |
| `MatterPostAttributeChangeCallback` for this cluster                    | Not called. Use `ApplicationDelegate::OnAttributeChanged`                                                                                                                                                                                                                                                                                      |
| `Attributes::EffectiveOperationMode::Set` for a physical local override | Same call (validated against the FeatureMap). Local activates the local settings and the current OperationMode deactivates them; other values return `InvalidInState`. OperationMode writes while Local apply when the pump leaves Local. Not restored after a reboot. Prefer `SetLocalSettingsActive` (see [Local settings](#local-settings)) |
| `Attributes::EffectiveControlMode::Set`                                 | Same call (validated against the FeatureMap). Returns `InvalidInState` when the cluster computes EffectiveControlMode (see [Effective modes](#effective-modes)). Persisted across reboots when EffectiveOperationMode matches OperationMode                                                                                                    |
| `Attributes::ClusterRevision::Get`                                      | Not available. Use `PumpConfigurationAndControl::kRevision`                                                                                                                                                                                                                                                                                    |
| `LogEvent(PumpConfigurationAndControl::Events::X::Type{}, ...)`         | `GenerateAlarmEvent(PumpConfigurationAndControl::Events::X::Type{})`                                                                                                                                                                                                                                                                           |
| Remote sensor detection (not supported before)                          | `ApplicationDelegate::GetRemoteSensorType` and `OnRemoteSensorChanged`                                                                                                                                                                                                                                                                         |

The accessors return `UnsupportedEndpoint` if the endpoint has no cluster and
`UnsupportedAttribute` if the attribute is not enabled, as the generated
accessors did. Setters return the status of the cluster setter. For example,
`OperationMode::Set` returns ConstraintError for a mode whose feature is not
enabled. Code that needs more than these accessors can use the cluster directly
through `PumpConfigurationAndControl::FindClusterOnEndpoint(endpointId)`.
