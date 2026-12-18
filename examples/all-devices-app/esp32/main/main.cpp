/*
 *
 *    Copyright (c) 2025-2026 Project CHIP Authors
 *    All rights reserved.
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *        http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#include "AppDeviceFactory.h"
#include "DeviceTypeSelection.h"
#include <ESP32DimmableLight.h>
#include <app/InteractionModelEngine.h>
#include <app/TestEventTriggerDelegate.h>
#include <app/persistence/DefaultAttributePersistenceProvider.h>
#include <app/server/Dnssd.h>
#include <app/server/Server.h>
#include <binding-handler/BindingHandler.h>
#include <credentials/DeviceAttestationCredsProvider.h>
#include <credentials/examples/DeviceAttestationCredsExample.h>
#include <device-factory/DeviceFactory.h>
#include <device/api/allocator/ConsecutiveEndpointIdAllocator.h>
#include <device/api/allocator/DynamicEndpointIdAllocator.h>
#include <device/capabilities/identify/LoggingIdentifyDelegate.h>
#include <device/types/root-node/WifiRootNode.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <platform/DiagnosticDataProvider.h>
#if CONFIG_ENABLE_ESP32_BLE_CONTROLLER && CONFIG_BT_NIMBLE_ENABLED
#include <platform/CHIPDeviceLayer.h>
#include <platform/internal/BLEManager.h>
#endif
#include <platform/ESP32/ESP32Config.h>
#include <platform/ESP32/ESP32Utils.h>
#include <platform/ESP32/NetworkCommissioningDriver.h>
#include <platform/PlatformManager.h>
#include <setup_payload/OnboardingCodesUtil.h>

#include <app_config/enabled_devices.h>

#include <cctype>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#if CONFIG_HAVE_DISPLAY
#include "DeviceDisplay.h"
#endif // CONFIG_HAVE_DISPLAY

#if CONFIG_DISPLAY_LVGL
#include "DeviceScreenRegistry.h"
#endif // CONFIG_DISPLAY_LVGL

#if CONFIG_ENABLE_CHIP_SHELL
#include <DeviceShellCommands.h>
#include <lib/shell/commands/WiFi.h>
#include <shell_extension/launch.h>
#endif

#ifdef CONFIG_USE_BLE_ONLY_FOR_COMMISSIONING
#include <platform/internal/BLEManager.h>
#endif

#if CONFIG_ENABLE_OTA_REQUESTOR
#include <ota/OTAHelper.h>
#endif

#if CONFIG_ENABLE_ESP32_FACTORY_DATA_PROVIDER
#include <platform/ESP32/ESP32FactoryDataProvider.h>
#endif // CONFIG_ENABLE_ESP32_FACTORY_DATA_PROVIDER

#if CONFIG_ENABLE_ESP32_DEVICE_INFO_PROVIDER
#include <platform/ESP32/ESP32DeviceInfoProvider.h>
#else
#include <DeviceInfoProviderImpl.h>
#endif // CONFIG_ENABLE_ESP32_DEVICE_INFO_PROVIDER

using namespace chip;
using namespace chip::app;
using namespace chip::DeviceLayer;
using namespace chip::Credentials;
using chip::DeviceLayer::Internal::ESP32Config;

static const char TAG[] = "all-devices-app";

// NVS key for storing the device type across reboots
static const ESP32Config::Key kConfigKey_DeviceType{ ESP32Config::kConfigNamespace_ChipConfig, "dev-type" };

#if CONFIG_ENABLE_ESP32_BLE_CONTROLLER && CONFIG_BT_NIMBLE_ENABLED && ALL_DEVICES_ENABLE_COMMISSIONING_PROXY
// A commissioning proxy advertises as a BLE peripheral so it can be commissioned, then
// needs the central role to reach the devices it proxies for. The ESP32 BLE role is
// fixed when the host starts, so the switch is this stored flag plus a restart. A factory
// reset clears the namespace, so the proxy advertises again afterwards.
static const ESP32Config::Key kConfigKey_ProxyBleCentral{ ESP32Config::kConfigNamespace_ChipConfig, "cp-central" };
static constexpr const char kCommissioningProxyDeviceType[] = "commissioning-proxy";
#endif
// The device type this boot runs as. Written on the CHIP thread (the stored type, then any
// fallback InitServer settles on) and read by the display task, so every write goes through
// SetActiveDeviceType and every cross-thread read through GetActiveDeviceType.
// gDeviceTypeMutex guards gDeviceType alone and is a leaf lock: nothing is acquired under it.
static std::mutex gDeviceTypeMutex;
static std::string gDeviceType;
static const size_t kMaxDeviceTypeLength = 64;

static void SetActiveDeviceType(std::string deviceType)
{
    std::lock_guard<std::mutex> guard(gDeviceTypeMutex);
    gDeviceType = std::move(deviceType);
}

#include "DeviceFactoryPlatformOverride.h"

#if CONFIG_DEVICE_TYPE_ESP_MOSAICO
#include "MosaicoUsbConsole.h"
#endif

namespace {

std::string KebabCaseToTitleCase(const std::string & input)
{
    std::string output  = input;
    bool capitalizeNext = true;
    for (char & c : output)
    {
        if (c == '-')
        {
            c              = ' ';
            capitalizeNext = true;
        }
        else if (capitalizeNext)
        {
            c              = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            capitalizeNext = false;
        }
    }
    return output;
}

// Use the singleton - platform event handlers report to GetInstance()
DeviceLayer::NetworkCommissioning::ESPWiFiDriver & sWiFiDriver = DeviceLayer::NetworkCommissioning::ESPWiFiDriver::GetInstance();

#if CONFIG_ENABLE_ESP32_FACTORY_DATA_PROVIDER
DeviceLayer::ESP32FactoryDataProvider sFactoryDataProvider;
#endif // CONFIG_ENABLE_ESP32_FACTORY_DATA_PROVIDER

#if CONFIG_ENABLE_ESP32_DEVICE_INFO_PROVIDER
DeviceLayer::ESP32DeviceInfoProvider gExampleDeviceInfoProvider;
#else
DeviceLayer::DeviceInfoProviderImpl gExampleDeviceInfoProvider;
#endif // CONFIG_ENABLE_ESP32_DEVICE_INFO_PROVIDER

chip::app::DefaultAttributePersistenceProvider gAttributePersistenceProvider;
Credentials::GroupDataProviderImpl gGroupDataProvider;
LoggingIdentifyDelegate gIdentifyDelegate;
BindingHandler gBindingHandler;
chip::app::CodeDrivenDataModelProvider * gDataModelProvider = nullptr;
std::unique_ptr<RootNode> gRootNode;
std::vector<std::unique_ptr<DeviceInterface>> gConstructedDevices;
DefaultTimerDelegate gTimerDelegate;

#if CONFIG_ENABLE_ESP32_BLE_CONTROLLER && CONFIG_BT_NIMBLE_ENABLED && ALL_DEVICES_ENABLE_COMMISSIONING_PROXY
bool StoredDeviceTypeIsCommissioningProxy()
{
    char storedDeviceType[kMaxDeviceTypeLength] = { 0 };
    size_t storedLen                            = 0;
    CHIP_ERROR err = ESP32Config::ReadConfigValueStr(kConfigKey_DeviceType, storedDeviceType, sizeof(storedDeviceType), storedLen);
    return err == CHIP_NO_ERROR && strcmp(storedDeviceType, kCommissioningProxyDeviceType) == 0;
}

/// Whether this boot has to bring BLE up as a central: the proxy was commissioned on an
/// earlier boot and asked for the switch. Only honoured while the stored device type is
/// still the proxy, so switching to another device type restores advertising.
bool ProxyBleCentralRequested()
{
    bool central = false;
    VerifyOrReturnValue(ESP32Config::ReadConfigValue(kConfigKey_ProxyBleCentral, central) == CHIP_NO_ERROR, false);
    return central && StoredDeviceTypeIsCommissioningProxy();
}

void RestartProxyAsBleCentral(System::Layer *, void *)
{
    ESP_LOGI(TAG, "Restarting the commissioning proxy in BLE central mode");
    esp_restart();
}

void RestartProxyAsBleCentralIfNeeded()
{
    VerifyOrReturn(GetActiveDeviceType() == kCommissioningProxyDeviceType);
    VerifyOrReturn(!DeviceLayer::Internal::BLEMgrImpl().IsCentral());

    CHIP_ERROR err = ESP32Config::WriteConfigValue(kConfigKey_ProxyBleCentral, true);
    VerifyOrReturn(err == CHIP_NO_ERROR,
                   ESP_LOGE(TAG, "Failed to store the BLE central request: %" CHIP_ERROR_FORMAT, err.Format()));

    // The commissioner still has to receive the CommissioningComplete response and close
    // its session before the proxy goes away.
    LogErrorOnFailure(DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds32(5), RestartProxyAsBleCentral, nullptr));
}
#endif // CONFIG_ENABLE_ESP32_BLE_CONTROLLER && CONFIG_BT_NIMBLE_ENABLED && ALL_DEVICES_ENABLE_COMMISSIONING_PROXY

void DeInitBLEIfCommissioned()
{
#ifdef CONFIG_USE_BLE_ONLY_FOR_COMMISSIONING
    static bool bleAlreadyShutdown = false;
    if (chip::Server::GetInstance().GetFabricTable().FabricCount() > 0 && !bleAlreadyShutdown)
    {
        bleAlreadyShutdown = true;
        chip::DeviceLayer::Internal::BLEMgr().Shutdown();
    }
#endif
}

void DeviceEventHandler(const DeviceLayer::ChipDeviceEvent * event, intptr_t arg)
{
    switch (event->Type)
    {
    case DeviceLayer::DeviceEventType::kBLEDeinitialized:
        ESP_LOGI(TAG, "BLE is deinitialized");
        break;

    case DeviceLayer::DeviceEventType::kInternetConnectivityChange:
        if (event->InternetConnectivityChange.IPv4 == DeviceLayer::kConnectivity_Established)
        {
            ESP_LOGI(TAG, "IPv4 Server ready...");
            chip::app::DnssdServer::Instance().StartServer();
        }
        else if (event->InternetConnectivityChange.IPv4 == DeviceLayer::kConnectivity_Lost)
        {
            ESP_LOGE(TAG, "Lost IPv4 connectivity...");
        }
        if (event->InternetConnectivityChange.IPv6 == DeviceLayer::kConnectivity_Established)
        {
            ESP_LOGI(TAG, "IPv6 Server ready...");
            chip::app::DnssdServer::Instance().StartServer();
        }
        else if (event->InternetConnectivityChange.IPv6 == DeviceLayer::kConnectivity_Lost)
        {
            ESP_LOGE(TAG, "Lost IPv6 connectivity...");
        }
        break;

    case DeviceLayer::DeviceEventType::kCHIPoBLEConnectionEstablished:
        ESP_LOGI(TAG, "CHIPoBLE connection established");
        break;

    case DeviceLayer::DeviceEventType::kCHIPoBLEConnectionClosed:
        ESP_LOGI(TAG, "CHIPoBLE disconnected");
        break;

    case DeviceLayer::DeviceEventType::kDnssdInitialized:
#if CONFIG_ENABLE_OTA_REQUESTOR
        OTAHelpers::Instance().InitOTARequestor();
#endif
        break;

    case DeviceLayer::DeviceEventType::kCommissioningComplete:
        ESP_LOGI(TAG, "Commissioning complete");
        DeInitBLEIfCommissioned();
#if CONFIG_ENABLE_ESP32_BLE_CONTROLLER && CONFIG_BT_NIMBLE_ENABLED && ALL_DEVICES_ENABLE_COMMISSIONING_PROXY
        RestartProxyAsBleCentralIfNeeded();
#endif
        break;

    case DeviceLayer::DeviceEventType::kInterfaceIpAddressChanged:
        if ((event->InterfaceIpAddressChanged.Type == DeviceLayer::InterfaceIpChangeType::kIpV4_Assigned) ||
            (event->InterfaceIpAddressChanged.Type == DeviceLayer::InterfaceIpChangeType::kIpV6_Assigned))
        {
            // MDNS server restart on any ip assignment: if link local ipv6 is configured, that
            // will not trigger a 'internet connectivity change' as there is no internet
            // connectivity. MDNS still wants to refresh its listening interfaces to include the
            // newly selected address.
            chip::app::DnssdServer::Instance().StartServer();
        }
        break;

    default:
        break;
    }

    ESP_LOGI(TAG, "Current free heap: Internal: %u/%u External: %u/%u",
             static_cast<unsigned int>(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)),
             static_cast<unsigned int>(heap_caps_get_total_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)),
             static_cast<unsigned int>(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM)),
             static_cast<unsigned int>(heap_caps_get_total_size(MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM)));
}

chip::app::DataModel::Provider * PopulateCodeDrivenDataModelProvider(PersistentStorageDelegate * delegate,
                                                                     TestEventTriggerDelegate * testEventTriggerDelegate)
{
    // Initialize the attribute persistence provider with the storage delegate
    CHIP_ERROR err = gAttributePersistenceProvider.Init(delegate);
    if (err != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "Failed to init attribute persistence provider: %" CHIP_ERROR_FORMAT, err.Format());
        return nullptr;
    }

    static chip::app::CodeDrivenDataModelProvider dataModelProvider =
        chip::app::CodeDrivenDataModelProvider(*delegate, gAttributePersistenceProvider);

    gDataModelProvider = &dataModelProvider;

#if CONFIG_DISPLAY_LVGL
    // Device screens record where each endpoint sits in the endpoint tree; give them the
    // provider before the first device registers.
    chip::app::DeviceScreenRegistry::Instance().SetEndpointSource(&dataModelProvider);
#endif

    DeviceLayer::DeviceInstanceInfoProvider * provider = DeviceLayer::GetDeviceInstanceInfoProvider();
    if (provider == nullptr)
    {
        ESP_LOGE(TAG, "Failed to get DeviceInstanceInfoProvider.");
        return nullptr;
    }

    gRootNode = std::make_unique<WifiRootNode>(
        RootNode::Context {
            .commissioningWindowManager     = Server::GetInstance().GetCommissioningWindowManager(),   //
                .configurationManager       = DeviceLayer::ConfigurationMgr(),                         //
                .deviceControlServer        = DeviceLayer::DeviceControlServer::DeviceControlSvr(),    //
                .fabricTable                = Server::GetInstance().GetFabricTable(),                  //
                .accessControl              = Server::GetInstance().GetAccessControl(),                //
                .persistentStorage          = Server::GetInstance().GetPersistentStorage(),            //
                .failSafeContext            = Server::GetInstance().GetFailSafeContext(),              //
                .deviceInstanceInfoProvider = *provider,                                               //
                .platformManager            = DeviceLayer::PlatformMgr(),                              //
                .groupDataProvider          = gGroupDataProvider,                                      //
                .sessionManager             = Server::GetInstance().GetSecureSessionManager(),         //
                .dnssdServer                = DnssdServer::Instance(),                                 //
                .deviceLoadStatusProvider   = *InteractionModelEngine::GetInstance(),                  //
                .diagnosticDataProvider     = DeviceLayer::GetDiagnosticDataProvider(),                //
                .testEventTriggerDelegate   = testEventTriggerDelegate,                                //
                .dacProvider                = *Credentials::GetDeviceAttestationCredentialsProvider(), //
                .eventManagement            = EventManagement::GetInstance(),                          //
                .timerDelegate              = gTimerDelegate,                                          //
                .minGuaranteedSubscriptionsPerFabric =
                    InteractionModelEngine::GetInstance()->GetMinGuaranteedSubscriptionsPerFabric(), //
#if CHIP_CONFIG_TERMS_AND_CONDITIONS_REQUIRED
                .termsAndConditionsProvider = TermsAndConditionsManager::GetInstance(),
#endif // CHIP_CONFIG_TERMS_AND_CONDITIONS_REQUIRED
        },
        WifiFeature::Context{
            .wifiDriver = sWiFiDriver,
        });

    ConsecutiveEndpointIdAllocator rootAllocator(kRootEndpointId);
    err = gRootNode->Register(rootAllocator, dataModelProvider);
    if (err != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "Failed to register root node device: %" CHIP_ERROR_FORMAT, err.Format());
        return nullptr;
    }

    AppDeviceFactory::GetInstance().Init(AppDeviceFactory::Context{
        .groupDataProvider        = gGroupDataProvider,
        .fabricTable              = Server::GetInstance().GetFabricTable(),
        .timerDelegate            = gTimerDelegate,
        .storageDelegate          = *delegate,
        .diagnosticDataProvider   = DeviceLayer::GetDiagnosticDataProvider(),
        .platformManager          = DeviceLayer::PlatformMgr(),
        .failSafeContext          = Server::GetInstance().GetFailSafeContext(),
        .breadcrumbTracker        = gRootNode->GeneralCommissioning(),
        .bindingTable             = Clusters::Binding::Table::GetInstance(),
        .bindingManager           = Clusters::Binding::Manager::GetInstance(),
        .bindingHandler           = gBindingHandler,
        .testEventTriggerDelegate = *testEventTriggerDelegate,
        .identifyDelegate         = gIdentifyDelegate,
        .deviceInfoProvider       = gExampleDeviceInfoProvider,
    });

    auto & deviceFactory = AppDeviceFactory::GetInstance();
    gConstructedDevices.clear();

    DynamicEndpointIdAllocator endpointIdAllocator;
    constexpr size_t kMinFreeInternalHeap = 24 * 1024;

    if (gDeviceType == "*" || gDeviceType == "aggregator")
    {
        if (deviceFactory.IsValidDevice("aggregator") && deviceFactory.IsValidDevice("bridged-node"))
        {
            auto aggregator = deviceFactory.Create("aggregator");
            if (aggregator.device == nullptr)
            {
                ESP_LOGE(TAG, "Failed to create aggregator");
                return nullptr;
            }
            EndpointId aggregatorEp = endpointIdAllocator.Allocate();
            endpointIdAllocator.ForceNext(aggregatorEp);
            ESP_LOGI(TAG, "Registering aggregator on endpoint %u", aggregatorEp);
            err = aggregator.Register(endpointIdAllocator, dataModelProvider, EndpointComposition::WithParent(kInvalidEndpointId));
            if (err != CHIP_NO_ERROR)
            {
                ESP_LOGE(TAG, "Failed to register aggregator on endpoint %u: %" CHIP_ERROR_FORMAT, aggregatorEp, err.Format());
                return nullptr;
            }
            gConstructedDevices.push_back(std::move(aggregator.device));

            unsigned int createdCount = 0;
            unsigned int skippedCount = 0;

            for (const auto & deviceType : deviceFactory.SupportedDeviceTypes())
            {
                if (deviceType == "aggregator" || deviceType == "bridged-node")
                {
                    continue;
                }

                size_t freeInternalHeap = heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
                if (freeInternalHeap < kMinFreeInternalHeap)
                {
                    ESP_LOGW(TAG, "Not creating '%s': low internal heap (%u bytes free, threshold %u bytes)", deviceType.c_str(),
                             static_cast<unsigned int>(freeInternalHeap), static_cast<unsigned int>(kMinFreeInternalHeap));
                    skippedCount++;
                    continue;
                }

                auto bridgedNode = deviceFactory.Create("bridged-node", KebabCaseToTitleCase(deviceType));
                if (bridgedNode.device == nullptr)
                {
                    ESP_LOGE(TAG, "Failed to create bridged-node for '%s'", deviceType.c_str());
                    skippedCount++;
                    continue;
                }
                EndpointId bnEp = endpointIdAllocator.Allocate();
                endpointIdAllocator.ForceNext(bnEp);
                ESP_LOGI(TAG, "Registering bridged-node for '%s' on endpoint %u (parent %u)", deviceType.c_str(), bnEp,
                         aggregatorEp);
                err = bridgedNode.Register(endpointIdAllocator, dataModelProvider, EndpointComposition::WithParent(aggregatorEp));
                if (err != CHIP_NO_ERROR)
                {
                    ESP_LOGE(TAG, "Failed to register bridged-node for '%s' on endpoint %u: %" CHIP_ERROR_FORMAT,
                             deviceType.c_str(), bnEp, err.Format());
                    skippedCount++;
                    continue;
                }

                auto device = deviceFactory.Create(deviceType);
                if (device.device == nullptr)
                {
                    ESP_LOGE(TAG, "Failed to create device '%s'", deviceType.c_str());
                    bridgedNode.device->Unregister(dataModelProvider);
                    skippedCount++;
                    continue;
                }
                ESP_LOGI(TAG, "Registering device '%s' with parent %u", deviceType.c_str(), bnEp);
                err = device.Register(endpointIdAllocator, dataModelProvider, EndpointComposition::WithParent(bnEp));
                if (err != CHIP_NO_ERROR)
                {
                    ESP_LOGE(TAG, "Failed to register device '%s' with parent %u: %" CHIP_ERROR_FORMAT, deviceType.c_str(), bnEp,
                             err.Format());
                    bridgedNode.device->Unregister(dataModelProvider);
                    skippedCount++;
                    continue;
                }

                gConstructedDevices.push_back(std::move(bridgedNode.device));
                gConstructedDevices.push_back(std::move(device.device));
                createdCount++;
            }
            ESP_LOGI(TAG,
                     "Aggregator initialization complete: %u bridged devices created, %u devices skipped (remaining internal heap: "
                     "%u bytes)",
                     createdCount, skippedCount,
                     static_cast<unsigned int>(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)));
        }
        else
        {
            std::string defaultDevName;
            for (const auto & dev : deviceFactory.SupportedDeviceTypes())
            {
                if (dev != "aggregator" && dev != "bridged-node")
                {
                    defaultDevName = dev;
                    break;
                }
            }
            if (defaultDevName.empty())
            {
                defaultDevName = deviceFactory.GetDefaultDevice();
            }
            SetActiveDeviceType(defaultDevName);
            auto defaultDevice = deviceFactory.Create(defaultDevName);
            if (defaultDevice.device == nullptr)
            {
                ESP_LOGE(TAG, "Failed to create default device %s", defaultDevName.c_str());
                return nullptr;
            }
            endpointIdAllocator.ForceNext(CONFIG_ALL_DEVICES_ENDPOINT);
            ESP_LOGI(TAG, "Registering default device '%s' on endpoint %u", defaultDevName.c_str(),
                     static_cast<unsigned int>(CONFIG_ALL_DEVICES_ENDPOINT));
            err = defaultDevice.Register(endpointIdAllocator, dataModelProvider);
            if (err != CHIP_NO_ERROR)
            {
                ESP_LOGE(TAG, "Failed to register default device '%s': %" CHIP_ERROR_FORMAT, defaultDevName.c_str(), err.Format());
                return nullptr;
            }
            gConstructedDevices.push_back(std::move(defaultDevice.device));
        }
    }
    else
    {
        if (gDeviceType.empty() || !deviceFactory.IsValidDevice(gDeviceType))
        {
            std::string fallback;
            for (const auto & dev : deviceFactory.SupportedDeviceTypes())
            {
                if (dev != "aggregator" && dev != "bridged-node")
                {
                    fallback = dev;
                    break;
                }
            }
            if (fallback.empty())
            {
                fallback = deviceFactory.GetDefaultDevice();
            }
            SetActiveDeviceType(std::move(fallback));
        }
        auto device = deviceFactory.Create(gDeviceType);
        if (device.device == nullptr)
        {
            ESP_LOGE(TAG, "Failed to create device of type: %s", gDeviceType.c_str());
            return nullptr;
        }

        endpointIdAllocator.ForceNext(CONFIG_ALL_DEVICES_ENDPOINT);
        ESP_LOGI(TAG, "Registering device '%s' on endpoint %u", gDeviceType.c_str(),
                 static_cast<unsigned int>(CONFIG_ALL_DEVICES_ENDPOINT));
        err = device.Register(endpointIdAllocator, dataModelProvider);
        if (err != CHIP_NO_ERROR)
        {
            ESP_LOGE(TAG, "Failed to register device '%s': %" CHIP_ERROR_FORMAT, gDeviceType.c_str(), err.Format());
            return nullptr;
        }

        gConstructedDevices.push_back(std::move(device.device));
    }

    return &dataModelProvider;
}

void InitServer(intptr_t context)
{
    static chip::CommonCaseDeviceServerInitParams initParams;
    CHIP_ERROR err = initParams.InitializeStaticResourcesBeforeServerInit();
    if (err != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "InitializeStaticResourcesBeforeServerInit() failed: %" CHIP_ERROR_FORMAT, err.Format());
        return;
    }

    // Initialize the test event trigger delegate
    static SimpleTestEventTriggerDelegate sTestEventTriggerDelegate;
    initParams.testEventTriggerDelegate = &sTestEventTriggerDelegate;

#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT
    // Override dimmable-light with ESP32 hardware implementation that drives a real LED
    AppDeviceFactory::GetInstance().RegisterCreator("dimmable-light", [&]() {
        return AppDeviceFactory::MakeDevice<ESP32DimmableLight>(ESP32DimmableLight::Context{
            .groupDataProvider = gGroupDataProvider,
            .fabricTable       = Server::GetInstance().GetFabricTable(),
            .timerDelegate     = gTimerDelegate,
            .identifyDelegate  = gIdentifyDelegate,
        });
    });
#endif

    RegisterDeviceFactoryOverrides(gTimerDelegate, initParams.persistentStorageDelegate);

    initParams.groupDataProvider = &gGroupDataProvider;
    gGroupDataProvider.SetStorageDelegate(initParams.persistentStorageDelegate);
    gGroupDataProvider.SetSessionKeystore(initParams.sessionKeystore);
    SuccessOrDie(gGroupDataProvider.Init());
    Credentials::SetGroupDataProvider(&gGroupDataProvider);

    initParams.dataModelProvider =
        PopulateCodeDrivenDataModelProvider(initParams.persistentStorageDelegate, initParams.testEventTriggerDelegate);
    initParams.operationalServicePort        = CHIP_PORT;
    initParams.userDirectedCommissioningPort = CHIP_UDC_PORT;

    if (initParams.dataModelProvider == nullptr)
    {
        ESP_LOGE(TAG, "Failed to populate data model provider");
        return;
    }

    // Save device type to NVS only after successful device creation
    err = ESP32Config::WriteConfigValueStr(kConfigKey_DeviceType, gDeviceType.c_str());
    if (err != CHIP_NO_ERROR)
    {
        ESP_LOGW(TAG, "Failed to save device type to NVS: %" CHIP_ERROR_FORMAT, err.Format());
    }
    else
    {
        ESP_LOGI(TAG, "Device type '%s' saved to NVS", gDeviceType.c_str());
    }

    err = Server::GetInstance().Init(initParams);
    if (err != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "Server init failed: %" CHIP_ERROR_FORMAT, err.Format());
        return;
    }

    {
        auto & server = Server::GetInstance();
        if (CHIP_ERROR bindingErr =
                gBindingHandler.Init(Clusters::Binding::Manager::GetInstance(),
                                     { &server.GetFabricTable(), server.GetCASESessionManager(), &server.GetPersistentStorage() },
                                     server.GetExchangeManager());
            bindingErr != CHIP_NO_ERROR)
        {
            ESP_LOGE(TAG, "BindingHandler::Init() failed: %" CHIP_ERROR_FORMAT, bindingErr.Format());
        }
    }

#if CONFIG_HAVE_DISPLAY
    InitDisplayDataModelListener();
#endif

#if CHIP_DEVICE_CONFIG_ENABLE_WIFI && CONFIG_ENABLE_CHIP_SHELL
    chip::Shell::SetWiFiDriver(&sWiFiDriver);
#endif
}

} // namespace

void InitServerWithDeviceType(std::string deviceType)
{
    SetActiveDeviceType(std::move(deviceType));

    // Init the server
    SuccessOrDie(PlatformMgr().ScheduleWork(InitServer, reinterpret_cast<intptr_t>(nullptr)));
}

std::string GetActiveDeviceType()
{
    std::lock_guard<std::mutex> guard(gDeviceTypeMutex);
    return gDeviceType;
}

CHIP_ERROR SetDeviceTypeAndRestart(const std::string & deviceType)
{
    ESP_LOGI(TAG, "Saving device type '%s' to NVS and restarting...", deviceType.c_str());
    CHIP_ERROR err = ESP32Config::WriteConfigValueStr(kConfigKey_DeviceType, deviceType.c_str());
    if (err != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "Failed to save device type to NVS: %" CHIP_ERROR_FORMAT, err.Format());
        return err;
    }

#if CONFIG_HAVE_DISPLAY
    ShowRestartingMessage();
#endif

    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return CHIP_NO_ERROR;
}

extern "C" void app_main()
{
#if CONFIG_DEVICE_TYPE_ESP_MOSAICO
    ESP_ERROR_CHECK_WITHOUT_ABORT(InitMosaicoUsbConsole());
#endif

    // Initialize the ESP NVS layer.
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs_flash_init() failed: %s", esp_err_to_name(err));
        return;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_event_loop_create_default() failed: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, "chip-esp32-all-devices-app starting");
    ESP_LOGI(TAG, "==================================================");

#if CHIP_DEVICE_CONFIG_ENABLE_WIFI
    if (DeviceLayer::Internal::ESP32Utils::InitWiFiStack() != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "Failed to initialize WiFi stack");
        return;
    }
#endif // CHIP_DEVICE_CONFIG_ENABLE_WIFI

    DeviceLayer::SetDeviceInfoProvider(&gExampleDeviceInfoProvider);

    CHIP_ERROR error = chip::Platform::MemoryInit();
    if (error != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "Platform::MemoryInit() failed: %" CHIP_ERROR_FORMAT, error.Format());
        return;
    }

#if CONFIG_ENABLE_ESP32_BLE_CONTROLLER && CONFIG_BT_NIMBLE_ENABLED && ALL_DEVICES_ENABLE_COMMISSIONING_PROXY
    // Has to precede InitChipStack(), which starts the BLE host with the role fixed.
    if (ProxyBleCentralRequested())
    {
        ESP_LOGI(TAG, "Starting BLE as a central for the commissioning proxy");
        SuccessOrDie(DeviceLayer::Internal::BLEMgrImpl().ConfigureBle(0, /* aIsCentral = */ true));
    }
#endif

    error = PlatformMgr().InitChipStack();
    if (error != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "PlatformMgr().InitChipStack() failed: %" CHIP_ERROR_FORMAT, error.Format());
        return;
    }

    // Register event handler to restart DNS-SD on connectivity change
    SuccessOrDie(PlatformMgr().AddEventHandler(DeviceEventHandler, 0));

#if CONFIG_ENABLE_ESP32_FACTORY_DATA_PROVIDER
    SetCommissionableDataProvider(&sFactoryDataProvider);
#if CONFIG_ENABLE_ESP32_DEVICE_INSTANCE_INFO_PROVIDER
    SetDeviceInstanceInfoProvider(&sFactoryDataProvider);
#endif
    SetDeviceAttestationCredentialsProvider(&sFactoryDataProvider);
#else
    SetDeviceAttestationCredentialsProvider(Examples::GetExampleDACProvider());
#endif // CONFIG_ENABLE_ESP32_FACTORY_DATA_PROVIDER

    // Print onboarding codes (QR code URL and manual code)
    PrintOnboardingCodes(chip::RendezvousInformationFlags(CONFIG_RENDEZVOUS_MODE));

    // Check if device type is stored in NVS from a previous boot before starting the
    // display so the initial Home screen renders the active device type.
    char storedDeviceType[kMaxDeviceTypeLength] = { 0 };
    size_t storedLen                            = 0;
    CHIP_ERROR nvsErr =
        ESP32Config::ReadConfigValueStr(kConfigKey_DeviceType, storedDeviceType, sizeof(storedDeviceType), storedLen);
    const char * initialDeviceType = (nvsErr == CHIP_NO_ERROR && storedLen > 0) ? storedDeviceType : "*";
    SetActiveDeviceType(initialDeviceType);

#if CONFIG_HAVE_DISPLAY
    InitDeviceDisplay();
#endif // CONFIG_HAVE_DISPLAY

    error = PlatformMgr().StartEventLoopTask();
    if (error != CHIP_NO_ERROR)
    {
        ESP_LOGE(TAG, "PlatformMgr().StartEventLoopTask() failed: %" CHIP_ERROR_FORMAT, error.Format());
        return;
    }

#if CONFIG_ENABLE_CHIP_SHELL
    chip::LaunchShell();
    chip::Shell::DeviceCommands::GetInstance().Register();
#endif // CONFIG_ENABLE_CHIP_SHELL

    if (nvsErr == CHIP_NO_ERROR && storedLen > 0)
    {
        ESP_LOGI(TAG, "==================================================");
        ESP_LOGI(TAG, "Found stored device type: %s", storedDeviceType);
        ESP_LOGI(TAG, "Auto-initializing...");
        ESP_LOGI(TAG, "==================================================");
    }
    else
    {
        ESP_LOGI(TAG, "==================================================");
        ESP_LOGI(TAG, "No stored device type found, defaulting to all bridged devices (*)");
        ESP_LOGI(TAG, "Auto-initializing...");
        ESP_LOGI(TAG, "==================================================");
    }
    InitServerWithDeviceType(initialDeviceType);
}
