# Media Playback cluster

`MediaPlaybackCluster` is a code-driven server cluster. It forwards all
application-specific behavior to a `MediaPlayback::Delegate`:

| Request                      | Delegate method                                       |
| ---------------------------- | ----------------------------------------------------- |
| Read FeatureMap              | `GetFeatureMap(endpoint)`                             |
| Read any other attribute     | `HandleGet<Attribute>(...)`                           |
| Play, Pause, Stop, ..., Seek | `Handle<Command>(helper, ...)`                        |
| ActivateAudioTrack           | `HandleActivateAudioTrack(trackId, audioOutputIndex)` |
| ActivateTextTrack            | `HandleActivateTextTrack(trackId)`                    |
| DeactivateTextTrack          | `HandleDeactivateTextTrack()`                         |

The cluster has no attribute storage of its own. `ClusterRevision` is a constant
(`MediaPlayback::kRevision`); `Delegate::GetClusterRevision` has been removed.

The attribute list and accepted command list are fixed when the cluster is
created. `CurrentState` and the `Play`, `Pause` and `Stop` commands are always
present. All other attributes and commands are present only when enabled. This
includes the provisional `AvailableCommands` and `ContentInfo` attributes.

## Delegate contract

-   Playback command handlers must answer through `helper` before returning,
    either with `helper.Success(response)` or with `helper.Failure(status)`. If
    the delegate returns without answering, the cluster replies with a `Failure`
    status.
-   The track command handlers return `false` to make the cluster reply with an
    `InvalidInState` status.
-   `HandleGet*` methods that take an `AttributeValueEncoder` must encode a
    value, or null for nullable attributes. The default `HandleGetContentInfo`
    encodes null and the default `HandleGetAvailableCommands` encodes an empty
    list.
-   The cluster does not report attribute changes to subscribers. Call
    `MatterReportingAttributeChangeCallback` when a value returned by the
    delegate changes.
-   `GetFeatureMap` must not read the `FeatureMap` attribute of this cluster
    through the data model, because that read calls `GetFeatureMap` again. Use
    the generated `MediaPlayback::Attributes::FeatureMap::GetDefault()` accessor
    to read the value configured in ZAP.

## ZAP applications

Set the delegate with `SetDefaultDelegate()` from `CodegenIntegration.h` (also
available through the legacy `media-playback-server.h` include). The endpoint
must already be enabled, otherwise the call is ignored. The cluster is created
when the endpoint is enabled, so `emberAfMediaPlaybackClusterInitCallback()` is
a valid place for the call:

```cpp
#include <app/clusters/media-playback-server/media-playback-server.h>

chip::app::Clusters::MediaPlayback::SetDefaultDelegate(endpoint, &gMediaPlaybackManager);
```

The delegate is kept while the endpoint is disabled and enabled again, and is
cleared when the endpoint is permanently removed. The delegate must stay valid
until it is replaced or the endpoint is permanently removed.

The delegate for an endpoint is resolved on every request, in this order:

| Order | Delegate                                 | Applies to           |
| ----- | ---------------------------------------- | -------------------- |
| 1     | `ContentApp::GetMediaPlaybackDelegate()` | ContentApp endpoints |
| 2     | Value given to `SetDefaultDelegate()`    | All other endpoints  |

ContentApp endpoints only exist when `CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED`
is set. Without a delegate, `FeatureMap` reports the value configured in ZAP,
other attributes report an empty, null or zero value, playback commands return a
`Failure` status and track commands return an `InvalidInState` status.

The enabled optional attributes and commands are read from the endpoint's ZAP
configuration (or the dynamic endpoint declaration) when the cluster is created.

### Migrating from the Ember implementation

-   The cluster is listed in `CodeDrivenClusters`, so ZAP no longer generates
    `Get()` / `Set()` accessors for any Media Playback attribute. Only
    `GetDefault()` remains.
    -   Delegates that called
        `Attributes::FeatureMap::Get(endpoint, &featureMap)` should call
        `Attributes::FeatureMap::GetDefault(endpoint, featureMap)`.
    -   Delegates that kept values such as `CurrentState` or `PlaybackSpeed` in
        ZAP RAM must keep them in their own members, and call
        `MatterReportingAttributeChangeCallback` when they change.
    -   Overrides of `GetClusterRevision` must be removed: the method no longer
        exists, so an override marked `override` fails to compile.
-   `HandleDeactivateTextTrack` returning `false` now results in an
    `InvalidInState` status, as for the other track commands. It was ignored
    before.

## Applications that construct the cluster directly

Construct `MediaPlaybackCluster` with the endpoint, a delegate that outlives the
cluster, and the enabled optional attributes and commands, then register the
instance with the application's data model provider. No `CodegenIntegration`
code is needed. See the
[cluster development guide](../../../../docs/guides/writing_clusters.md) for the
registration and lifecycle model.
