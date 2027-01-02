# Target Navigator cluster

`TargetNavigatorCluster` is a code-driven server cluster. It forwards all
application-specific behavior to a `TargetNavigator::Delegate`:

| Request                                           | Delegate method                |
| ------------------------------------------------- | ------------------------------ |
| Read `TargetList`                                 | `HandleGetTargetList(encoder)` |
| Read `CurrentTarget`                              | `HandleGetCurrentTarget()`     |
| `NavigateTarget`                                  | `HandleNavigateTarget(helper)` |
| `ClusterRevision` (`TargetNavigator::kRevision`)  | None, constant                 |
| `FeatureMap` (0, the cluster defines no features) | None, constant                 |

The cluster has no attribute storage of its own. `CurrentTarget` is optional and
is present only if enabled in
`TargetNavigatorCluster::Config::optionalAttributes`.

## Delegate contract

-   `HandleGetTargetList` must encode a list.
-   `HandleNavigateTarget` must answer through `helper` before returning, either
    with `helper.Success(response)` or with `helper.Failure(status)`. If the
    delegate returns without answering, the cluster replies with a `Failure`
    status.
-   The delegate owns the attribute values, so the delegate (or the application)
    reports changes. Call `NotifyAttributeChanged` on the cluster when
    `TargetList` or `CurrentTarget` changes. Do not use
    `MatterReportingAttributeChangeCallback` instead: it does not increase the
    cluster data version, so a read with a data version filter can miss the new
    value.
-   The cluster does not generate the `TargetUpdated` event.

## ZAP applications

Set the delegate with `SetDefaultDelegate()` from `CodegenIntegration.h` (also
available through the legacy `target-navigator-server.h` include). The endpoint
must already be enabled, otherwise the call is ignored. The cluster is created
when the endpoint is enabled, so `emberAfTargetNavigatorClusterInitCallback()`
is a valid place for the call:

```cpp
#include <app/clusters/target-navigator-server/target-navigator-server.h>

chip::app::Clusters::TargetNavigator::SetDefaultDelegate(endpoint, &gTargetNavigatorManager);
```

The delegate is kept while the endpoint is disabled and enabled again, and is
cleared when the endpoint is permanently removed. The delegate must stay valid
until it is replaced or the endpoint is permanently removed.

The delegate for an endpoint is resolved on every request, in this order:

| Order | Delegate                                   | Applies to           |
| ----- | ------------------------------------------ | -------------------- |
| 1     | `ContentApp::GetTargetNavigatorDelegate()` | ContentApp endpoints |
| 2     | Value given to `SetDefaultDelegate()`      | All other endpoints  |

ContentApp endpoints only exist when `CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED`
is set. They never use the `SetDefaultDelegate()` value, even if
`GetTargetNavigatorDelegate()` returns null. Without a delegate, `TargetList` is
empty, `CurrentTarget` reports the default value configured in ZAP (`0xFF` if
none is configured) and `NavigateTarget` returns a `Failure` status.

`CurrentTarget` is present if it is enabled in the endpoint's ZAP configuration
(or the dynamic endpoint declaration) when the cluster is created.

### Migrating from the Ember implementation

-   `ClusterRevision` is now the constant `TargetNavigator::kRevision`, and
    `Delegate::GetClusterRevision` has been removed. Overrides of
    `GetClusterRevision` must be removed: an override marked `override` fails to
    compile.
-   The cluster is listed in `CodeDrivenClusters`, so ZAP no longer generates
    `Get()` / `Set()` accessors for the Target Navigator attributes. Only
    `GetDefault()` remains.
-   `MatterTargetNavigatorClusterServerAttributeChangedCallback` has been
    removed. ZAP never registered the callback, so it was not called.

## Applications that construct the cluster directly

Construct `TargetNavigatorCluster` with the endpoint, a delegate that outlives
the cluster, and whether `CurrentTarget` is enabled, then register the instance
with the application's data model provider. No `CodegenIntegration` code is
needed. See the
[cluster development guide](../../../../docs/guides/writing_clusters.md) for the
registration and lifecycle model.
