# Messages cluster

`MessagesCluster` is a code-driven server cluster. It checks the fields of each
command and forwards all application-specific behavior to a
`Messages::Delegate`, set with `SetDefaultDelegate()`.

## Migrating from the Ember implementation

The signatures of `SetDefaultDelegate()`, `Messages::Delegate` and the
`LogMessage...Event()` functions are unchanged. Applications need these changes:

-   `MatterReportingAttributeChangeCallback()` does not update the data version
    of this cluster. Call `NotifyAttributeChanged()` on the cluster instead.
    `FindClusterOnEndpoint()` returns `nullptr` when the endpoint is disabled or
    has no Messages cluster, so check the result:

    ```cpp
    MessagesCluster * cluster = Messages::FindClusterOnEndpoint(endpoint);
    VerifyOrReturn(cluster != nullptr);
    cluster->NotifyAttributeChanged(Messages::Attributes::Messages::Id);
    ```

-   The `LogMessage...Event()` functions are declared in `CodegenIntegration.h`,
    not in `messages-delegate.h`. Code that calls them must include
    `messages-server.h` or `CodegenIntegration.h`.
-   The `LogMessage...Event()` functions generate the event through the cluster
    instance. They return `CHIP_ERROR_NOT_FOUND` and generate no event when the
    endpoint is disabled or has no Messages cluster.
-   ZAP no longer generates `Messages::Attributes::FeatureMap::Get()` / `Set()`
    or `ClusterRevision::Get()` / `Set()`. `FeatureMap` comes from
    `Delegate::GetFeatureMap()`.
-   `messages-delegate.h` no longer includes `cluster-objects.h` or
    `CommandResponseHelper.h`. Code that relied on those includes must add them.
-   `SupportedLanguageCodes` and `SupportedMimeTypes` are listed based on the
    delegate's feature map, not on the attributes enabled in ZAP.
-   `Delegate::GetFeatureMap()` is called more often than before: also each time
    the attribute list of the cluster is built, which happens for most reads and
    reports. Remove logging from it and keep it cheap.
