# Application Basic cluster

`ApplicationBasicCluster` is a code-driven server cluster. It has no attribute
storage of its own and reads every attribute value from an
`ApplicationBasic::Delegate`:

| Attribute                                             | Delegate method                 |
| ----------------------------------------------------- | ------------------------------- |
| `VendorName`, `ApplicationName`, `ApplicationVersion` | `HandleGet<Attribute>(encoder)` |
| `Application`, `AllowedVendorList`                    | `HandleGet<Attribute>(encoder)` |
| `VendorID`, `ProductID`, `Status`                     | `HandleGet<Attribute>()`        |
| `ClusterRevision` (`ApplicationBasic::kRevision`)     | None, constant                  |
| `FeatureMap` (0, the cluster defines no features)     | None, constant                  |

`VendorName`, `VendorID` and `ProductID` are optional. They are present only if
enabled in `ApplicationBasicCluster::Config::optionalAttributes`.

## Delegate contract

-   The `HandleGet*` methods that take an encoder must encode a value.
-   `HandleGetApplication` and `HandleGetStatus` have default implementations
    that return the `CatalogVendorApp` given to the `Delegate` constructor and
    the value given to `SetApplicationStatus`.
-   The delegate owns the attribute values, so the delegate (or the application)
    reports changes to subscribers. `Status` is the only attribute that is not
    fixed. After `SetApplicationStatus` changes the value, call
    `NotifyAttributeChanged(ApplicationBasic::Attributes::Status::Id)` on the
    cluster. The sections below show how to get the cluster instance.

    Do not use `MatterReportingAttributeChangeCallback` for this: it does not
    increase the cluster data version, so a read with a data version filter can
    miss the new value.

## ZAP applications

Set the delegate with `SetDefaultDelegate()` from `CodegenIntegration.h` (also
available through the legacy `application-basic-server.h` include). The endpoint
must already be enabled, otherwise the call is ignored. The cluster is created
when the endpoint is enabled, so `emberAfApplicationBasicClusterInitCallback()`
is a valid place for the call:

```cpp
#include <app/clusters/application-basic-server/application-basic-server.h>

chip::app::Clusters::ApplicationBasic::SetDefaultDelegate(endpoint, &gApplicationBasicManager);
```

The delegate is kept while the endpoint is disabled and enabled again, and is
cleared when the endpoint is permanently removed. The delegate must stay valid
until it is replaced or the endpoint is permanently removed.

The delegate for an endpoint is resolved on every request, in this order:

| Order | Delegate                                    | Applies to           |
| ----- | ------------------------------------------- | -------------------- |
| 1     | `ContentApp::GetApplicationBasicDelegate()` | ContentApp endpoints |
| 2     | Value given to `SetDefaultDelegate()`       | All other endpoints  |

`GetDefaultDelegate()` returns the delegate resolved in the same order.

The optional attributes are the ones enabled for the endpoint in ZAP.

On an endpoint with no delegate, `VendorName`, `VendorID`, `ApplicationName`,
`ProductID`, `Status` and `ApplicationVersion` have the default value configured
in ZAP. Without a configured default, the strings are empty, the IDs are 0 and
`Status` is `Stopped`. `Application` is an empty struct and `AllowedVendorList`
is an empty list.

To report a `Status` change, look up the cluster with `FindClusterOnEndpoint()`
from `CodegenIntegration.h`. The lookup only finds clusters created from the ZAP
configuration:

```cpp
delegate->SetApplicationStatus(status);
if (auto * cluster = ApplicationBasic::FindClusterOnEndpoint(endpoint))
{
    cluster->NotifyAttributeChanged(ApplicationBasic::Attributes::Status::Id);
}
```

## Code-driven applications

Create the cluster with a delegate that outlives it and register it:

```cpp
#include <app/clusters/application-basic-server/ApplicationBasicCluster.h>
#include <app/server-cluster/ServerClusterInterfaceRegistry.h>
#include <data-model-providers/codegen/CodegenDataModelProvider.h>

RegisteredServerCluster<ApplicationBasicCluster> gCluster(endpointId, gDelegate);
CodegenDataModelProvider::Instance().Registry().Register(gCluster.Registration());
```

`FindClusterOnEndpoint()` does not find a cluster registered this way. Report a
`Status` change on the instance the application keeps:

```cpp
gDelegate.SetApplicationStatus(status);
gCluster.Cluster().NotifyAttributeChanged(ApplicationBasic::Attributes::Status::Id);
```

## Migrating from the Ember implementation

The public API (`SetDefaultDelegate`, `GetDefaultDelegate`, the `Delegate` class
and the `application-basic-server.h` include path) is unchanged.

All attributes are now served by the cluster, so ZAP no longer reserves RAM for
them. The generated `ApplicationBasic::Attributes::<Name>::Get` and `Set`
accessors have been removed.
