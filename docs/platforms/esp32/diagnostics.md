# Using ESP32 Diagnostic Logs Provider

This document outlines how to integrate the ESP32 Diagnostic Logs Provider into
your Matter application.

## Configuration Options

Enable the following configuration options to use the ESP32 Diagnostic Logs
Provider:

```
CONFIG_CHIP_ENABLE_ESP_DIAGNOSTICS=y
```

This option enables the diagnostic logs storage functionality. By default, this
setting enables both traces and metrics.

If you want to enable only metrics or only traces, configure the following
options accordingly:

To enable only metrics:

```
CONFIG_CHIP_ENABLE_ESP_DIAGNOSTIC_TRACES=n
CONFIG_CHIP_ENABLE_ESP_DIAGNOSTIC_METRICS=y
```

To enable only traces:

```
CONFIG_CHIP_ENABLE_ESP_DIAGNOSTIC_TRACES=y
CONFIG_CHIP_ENABLE_ESP_DIAGNOSTIC_METRICS=n
```

After modifying the configuration options, make sure to perform a clean build to
ensure the changes are applied correctly:

```
idf.py fullclean
idf.py build
```

## Implementation Reference

The ESP32 diagnostic logs provider delegate implementation is available at:

```
examples/platform/esp32/diagnostics/diagnostic-logs-provider-delegate-impl.h
examples/platform/esp32/diagnostics/diagnostic-logs-provider-delegate-impl.cpp
```

These files contain the implementation of the `LogProvider` class which
implements the `DiagnosticLogsProviderDelegate` interface.

## Integration Steps

### 1. Include the Header File

Add the diagnostic logs provider delegate header to your application:

```cpp
#include <diagnostic-logs-provider-delegate-impl.h>
```

### 2. Define Buffer Storage

Define buffers to store and retrieve diagnostic data:

```cpp
static uint8_t retrievalBuffer[CONFIG_RETRIEVAL_BUFFER_SIZE]; // Buffer for retrieving diagnostics
static uint8_t endUserBuffer[CONFIG_END_USER_BUFFER_SIZE];    // Buffer for storing diagnostics

using namespace chip::app::Clusters::DiagnosticLogs;
```

The buffer sizes can be configured through Kconfig options:

-   `CONFIG_RETRIEVAL_BUFFER_SIZE`: Size of the buffer used for retrieving
    diagnostic data inside the diagnostic-logs-provider-delegate.
-   `CONFIG_END_USER_BUFFER_SIZE`: Size of the buffer used to store diagnostic
    data in esp32_diagnostics backend.

### 3. Initialize the Log Provider

Initialize the log provider with the configured buffers, before the Diagnostic
Logs cluster is registered:

```cpp
LogProvider::LogProviderInit providerInit = {
    .endUserBuffer       = endUserBuffer,
    .endUserBufferSize   = CONFIG_END_USER_BUFFER_SIZE,
    .retrievalBuffer     = retrievalBuffer,
    .retrievalBufferSize = CONFIG_RETRIEVAL_BUFFER_SIZE,
};
ReturnErrorOnFailure(LogProvider::GetInstance().Init(providerInit));
```

### 4. Hand the Log Provider to the Diagnostic Logs Cluster

In a code-driven application the cluster is created by the application, which
sets the log provider as its delegate. `examples/all-devices-app` does this by
composing its root node with `DiagnosticLogsFeature`:

```cpp
#include <device/types/root-node/features/DiagnosticLogsFeature.h>

auto rootNode = std::make_unique<RootNodeWith<WifiFeature, DiagnosticLogsFeature>>(
    rootNodeContext, wifiFeatureContext, DiagnosticLogsFeature::Context{ .logProvider = LogProvider::GetInstance() });
```

In an application generated from a ZAP file, enable the Diagnostic Logs cluster
on the root endpoint and set the delegate from the cluster initialization
callback:

```cpp
#include <app/clusters/diagnostic-logs-server/diagnostic-logs-server.h>

void emberAfDiagnosticLogsClusterInitCallback(chip::EndpointId endpoint)
{
    DiagnosticLogsServer::Instance().SetDiagnosticLogsProviderDelegate(endpoint, &LogProvider::GetInstance());
}
```

## Additional Configuration

### Crash Logs Support

To enable crash logs retrieval, configure the ESP32 core dump functionality:

```
CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y
CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF=y
```

## Example Integration

`examples/all-devices-app/esp32/` demonstrates the integration when built with
its `sdkconfig_diagnostic_logs.defaults` overlay. Its
[README](../../../examples/all-devices-app/esp32/README.md#diagnostic-logs)
describes how to build it and how to retrieve the logs through the Diagnostic
Logs cluster.

# Using ESP32 Insights Integration

This section describes how to integrate ESP Insights functionality for automatic
diagnostic data collection and cloud reporting.

## Configuration Options

Enable the following configuration options to use ESP Insights:

```
CONFIG_ESP_INSIGHTS_ENABLED=y
CONFIG_CHIP_ENABLE_ESP_DIAGNOSTICS=y
```

Both options are required:

-   `CONFIG_ESP_INSIGHTS_ENABLED`: Enables ESP Insights cloud integration
-   `CONFIG_CHIP_ENABLE_ESP_DIAGNOSTICS`: Enables diagnostic data collection

## Implementation Reference

The ESP32 Insights delegate implementation is available at:

```
examples/platform/esp32/diagnostics/insights/insights-delegate.h
examples/platform/esp32/diagnostics/insights/insights-delegate.cpp
```

These files contain the implementation of the `InsightsDelegate` class which
handles diagnostic data collection and transmission to ESP Insights.

## Insights Example Integration

The `examples/lighting-app/esp32/` demonstrates proper integration:

For more detailed information about insights integration refer to the README.md
file in each application folder.

## Important Notes

-   The diagnostic logs provider **must** be explicitly enabled through the
    `CONFIG_CHIP_ENABLE_ESP_DIAGNOSTICS` option
-   Buffer sizes should be adjusted based on your application's needs
-   The provider supports end-user support logs and crash logs (when configured)
