# Content Launcher cluster

`ContentLaunchCluster` is a code-driven server cluster. It forwards all
application-specific behavior to a `ContentLauncher::Delegate`:

| Request                           | Delegate method                           |
| --------------------------------- | ----------------------------------------- |
| Read AcceptHeader                 | `HandleGetAcceptHeaderList(encoder)`      |
| Read SupportedStreamingProtocols  | `HandleGetSupportedStreamingProtocols()`  |
| Read Movable                      | `HandleGetMovable()`                      |
| Read Presets                      | `HandleGetPresets(encoder)`               |
| Read FeatureMap                   | `GetFeatureMap(endpoint)`                 |
| LaunchContent command             | `HandleLaunchContent(helper, ...)`        |
| LaunchURL command                 | `HandleLaunchUrlRequest(helper, request)` |
| ContentReplicationRequest command | `HandleContentReplicationRequest(helper)` |
| PlayPreset command                | `HandlePlayPreset(handler, path, id)`     |

The cluster has no attribute storage. `ClusterRevision` is a constant.

## Feature map

`GetFeatureMap` decides which attributes and commands the cluster exposes. The
value is read on every FeatureMap read and on every attribute-list and
command-list query, so it must stay constant while the cluster exists.

| Feature              | Attributes                                | Commands                  |
| -------------------- | ----------------------------------------- | ------------------------- |
| `URLPlayback`        | AcceptHeader, SupportedStreamingProtocols | LaunchURL                 |
| `ContentSearch`      |                                           | LaunchContent             |
| `ContentReplication` | Movable                                   | ContentReplicationRequest |
| `Presets`            | Presets                                   | PlayPreset                |

Attributes and commands enabled in ZAP but not covered by the feature map are
not exposed. Commands of a disabled feature are rejected by the data model with
`UnsupportedCommand` before the delegate is involved.

## Delegate contract

-   `HandleLaunchContent`, `HandleLaunchUrlRequest` (or the three-field
    `HandleLaunchUrl` it forwards to by default) and
    `HandleContentReplicationRequest` must answer through `helper` before
    returning, either with `helper.Success(response)` or with
    `helper.Failure(status)`. If the delegate returns without answering, the
    cluster replies with a `Failure` status.
-   `HandlePlayPreset` must add exactly one status to the `CommandHandler` for
    the given path. The cluster does not add one on its behalf.
-   `GetFeatureMap` must not read the `FeatureMap` attribute of this cluster
    through the data model, because that read calls `GetFeatureMap` again. Use
    the generated `ContentLauncher::Attributes::FeatureMap::GetDefault()`
    accessor to read the value configured in ZAP.
-   `HandleGetPresets` must encode 1 to 255 entries with unique `PresetID` and
    unique `PresetName` values when the `Presets` feature is set. The default
    (empty list) is only valid without the feature.
-   The delegate owns the attribute values. After changing one, call the
    matching `ContentLaunchCluster::NotifyAcceptHeaderChanged()`,
    `NotifySupportedStreamingProtocolsChanged()`, `NotifyMovableChanged()` or
    `NotifyPresetsChanged()` so that the cluster data version is increased and
    subscribers are notified. Like every data model call, these must run on the
    CHIP event loop; perform the value update and the notification together
    there so that a read cannot observe the new value with the old data version.

## ZAP applications

Set the delegate with `SetDefaultDelegate()` from `CodegenIntegration.h` (also
available through the legacy `content-launch-server.h` include). The endpoint
must already be enabled, otherwise the call is ignored. The cluster is created
when the endpoint is enabled, so `emberAfContentLauncherClusterInitCallback()`
is a valid place for the call:

```cpp
#include <app/clusters/content-launch-server/content-launch-server.h>

chip::app::Clusters::ContentLauncher::SetDefaultDelegate(endpoint, &gContentLauncherManager);
```

The delegate is kept while the endpoint is disabled and enabled again, and is
cleared when the endpoint is permanently removed. The delegate must stay valid
until it is replaced or the endpoint is permanently removed.

The delegate for an endpoint is resolved on every request, in this order:

| Order | Delegate                                   | Applies to           |
| ----- | ------------------------------------------ | -------------------- |
| 1     | `ContentApp::GetContentLauncherDelegate()` | ContentApp endpoints |
| 2     | Value given to `SetDefaultDelegate()`      | All other endpoints  |

ContentApp endpoints only exist when `CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED`
is set. Without a delegate, `FeatureMap` reports the value configured in ZAP,
list attributes are empty, `SupportedStreamingProtocols` is 0, `Movable` is
false and every command returns a `Failure` status.

Use `FindClusterOnEndpoint()` to reach the cluster instance, for example to call
`NotifyMovableChanged()`.

### Migrating from the Ember implementation

-   The cluster is listed in `CodeDrivenClusters`, so ZAP no longer generates
    `ContentLauncher::Attributes::*::Get()` / `Set()` accessors. Delegates that
    called `Attributes::FeatureMap::Get(endpoint, &featureMap)` should call
    `Attributes::FeatureMap::GetDefault(endpoint, featureMap)` instead.
-   `Delegate::GetClusterRevision` was removed. The cluster reports the SDK
    revision (`ContentLauncher::kRevision`).
-   Report attribute changes with the `Notify*Changed()` methods of the cluster
    returned by `FindClusterOnEndpoint(endpoint)` instead of
    `MatterReportingAttributeChangeCallback`, which does not increase the data
    version of a code-driven cluster.
-   The attribute and command lists follow the delegate feature map; the
    per-attribute and per-command settings in the `.zap` file are not consulted.
-   Without a delegate, every command returns `Failure`. The Ember
    implementation returned `UnsupportedCommand` for `ContentReplicationRequest`
    and `PlayPreset` in that case.
-   `LaunchContent` without the `UseCurrentContext` field reaches
    `HandleLaunchContent` with `useCurrentContext` set to `true`, the default
    given by the specification. The Ember implementation passed `false`.

## Applications that construct the cluster directly

Construct `ContentLaunchCluster` with the endpoint and a delegate that outlives
the cluster, then register the instance with the application's data model
provider. No `CodegenIntegration` code is needed. See the
[cluster development guide](../../../../docs/guides/writing_clusters.md) for the
registration and lifecycle model.
