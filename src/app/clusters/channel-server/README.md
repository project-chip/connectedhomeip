# Channel cluster

`ChannelCluster` is a code-driven server cluster. It forwards all
application-specific behavior to a `Channel::Delegate`:

| Request                            | Delegate method                        |
| ---------------------------------- | -------------------------------------- |
| Read `FeatureMap`                  | `GetFeatureMap(endpoint)`              |
| Read any other attribute           | `HandleGet<Attribute>(encoder)`        |
| `ChangeChannel`, `GetProgramGuide` | `Handle<Command>(helper, ...)`         |
| All other commands                 | `Handle<Command>(...)`, returns `bool` |

The cluster has no attribute storage of its own. `ClusterRevision` is a constant
(`Channel::kRevision`); `Delegate::GetClusterRevision` has been removed.

The attribute list and command lists follow the `FeatureMap` returned by the
delegate:

| Attribute or command                   | Present when                                   |
| -------------------------------------- | ---------------------------------------------- |
| `ChangeChannelByNumber`, `SkipChannel` | Always                                         |
| `ChannelList`                          | `ChannelList` feature                          |
| `Lineup`                               | `LineupInfo` feature                           |
| `CurrentChannel`                       | Enabled when the cluster is created            |
| `ChangeChannel`                        | `ChannelList` or `LineupInfo` feature          |
| `GetProgramGuide`                      | `ElectronicGuide` feature                      |
| `RecordProgram`, `CancelRecordProgram` | `RecordProgram` and `ElectronicGuide` features |

## Delegate contract

-   `HandleChangeChannel` and `HandleGetProgramGuide` must answer through
    `helper` before returning, either with `helper.Success(response)` or with
    `helper.Failure(status)`. If the delegate returns without answering, the
    cluster replies with a `Failure` status.
-   The other command handlers return `false` to make the cluster reply with a
    `Failure` status.
-   `HandleGet*` methods must encode a value. `Lineup` and `CurrentChannel` can
    be null.
-   The cluster does not report attribute changes to subscribers. Call
    `MatterReportingAttributeChangeCallback` when a value returned by the
    delegate changes.
-   `GetFeatureMap` is called on every `FeatureMap` read and whenever the
    attribute or command lists are read. The cluster does not report changes of
    the returned value to subscribers, so the value should stay constant while
    the cluster exists.
-   `GetFeatureMap` must not read the `FeatureMap` attribute of this cluster
    through the data model, because that read calls `GetFeatureMap` again. Use
    the generated `Channel::Attributes::FeatureMap::GetDefault()` accessor to
    read the value configured in ZAP.

## ZAP applications

Set the delegate with `SetDefaultDelegate()` from `CodegenIntegration.h` (also
available through the legacy `channel-server.h` include). The endpoint must
already be enabled, otherwise the call is ignored. The cluster is created when
the endpoint is enabled, so `emberAfChannelClusterInitCallback()` is a valid
place for the call:

```cpp
#include <app/clusters/channel-server/channel-server.h>

chip::app::Clusters::Channel::SetDefaultDelegate(endpoint, &gChannelManager);
```

The delegate is kept while the endpoint is disabled and enabled again, and is
cleared when the endpoint is permanently removed. The delegate must stay valid
until it is replaced or the endpoint is permanently removed.

The delegate for an endpoint is resolved on every request, in this order:

| Order | Delegate                              | Applies to           |
| ----- | ------------------------------------- | -------------------- |
| 1     | `ContentApp::GetChannelDelegate()`    | ContentApp endpoints |
| 2     | Value given to `SetDefaultDelegate()` | All other endpoints  |

ContentApp endpoints only exist when `CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED`
is set. They never use the `SetDefaultDelegate()` value, even if
`GetChannelDelegate()` returns null. Without a delegate, `FeatureMap` reports
the value configured in ZAP, `ChannelList` is empty, `Lineup` and
`CurrentChannel` are null, and all accepted commands return a `Failure` status.

`CurrentChannel` is present if it is enabled in the endpoint's ZAP configuration
(or the dynamic endpoint declaration) when the cluster is created.

### Migrating from the Ember implementation

-   The cluster is listed in `CodeDrivenClusters`, so ZAP no longer generates
    `Get()` / `Set()` accessors for any Channel attribute. Only `GetDefault()`
    remains.
    -   Delegates that called
        `Attributes::FeatureMap::Get(endpoint, &featureMap)` should call
        `Attributes::FeatureMap::GetDefault(endpoint, featureMap)`.
    -   Overrides of `GetClusterRevision` must be removed: the method no longer
        exists, so an override marked `override` fails to compile.
-   The `FeatureMap` now decides which commands are accepted and whether
    `ChannelList` and `Lineup` are present. The ZAP configuration decided this
    before. For example, `GetProgramGuide` now returns `UnsupportedCommand`
    unless the delegate reports the `ElectronicGuide` feature. Check that
    `GetFeatureMap` returns every feature the application supports.

## Applications that construct the cluster directly

Construct `ChannelCluster` with the endpoint, a delegate that outlives the
cluster, and whether `CurrentChannel` is enabled, then register the instance
with the application's data model provider. No `CodegenIntegration` code is
needed. See the
[cluster development guide](../../../../docs/guides/writing_clusters.md) for the
registration and lifecycle model.
