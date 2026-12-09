/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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
#include "AllDevicesServer.h"
#include "AllDevicesLight.h"
#include "AllDevicesTemperatureSensor.h"
#include "AllDevicesWindowCovering.h"
#include "AppTaskCommon.h"
#include "FabricTableDelegate.h"
#if CONFIG_CHIP_OTA_REQUESTOR
#include "AllDevicesOTA.h"
#include <device/types/root-node/RootNodeWith.h>
#endif
#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/EventManagement.h>
#include <app/InteractionModelEngine.h>
#include <app/TestEventTriggerDelegate.h>
#include <app/persistence/DefaultAttributePersistenceProvider.h>
#include <binding-handler/BindingHandler.h>
#include <credentials/DeviceAttestationCredsProvider.h>
#include <credentials/GroupDataProviderImpl.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <device-factory/DeviceFactory.h>
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT || ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || \
    ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include "AllDevicesLighting.h"
#endif
#if ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR
#include "AllDevicesAirQualitySensor.h"
#endif
#if ALL_DEVICES_ENABLE_THERMOSTAT
#include "AllDevicesThermostat.h"
#endif
#include <device/api/Interface.h>
#include <device/api/allocator/ConsecutiveEndpointIdAllocator.h>
#include <device/api/allocator/EndpointIdAllocator.h>
#include <device/capabilities/identify/LoggingIdentifyDelegate.h>
#include <device/types/root-node/RootNode.h>
#if ALL_DEVICES_ENABLE_SMOKE_CO_ALARM
#include <device/types/smoke-co-alarm/SmokeCoAlarm.h>
#endif
#include <platform/DeviceControlServer.h>
#include <platform/DeviceInfoProvider.h>
#include <platform/DeviceInstanceInfoProvider.h>
#include <platform/DiagnosticDataProvider.h>
#include <setup_payload/OnboardingCodesUtil.h>
#if CHIP_DEVICE_CONFIG_ENABLE_WIFI
#include <device/types/root-node/WifiRootNode.h>
#include <platform/telink/wifi/TelinkWiFiDriver.h>
#endif
#if CHIP_ENABLE_OPENTHREAD
#include <device/types/root-node/ThreadRootNode.h>
#include <platform/NetworkCommissioning.h>
#endif

using namespace chip;
using namespace chip::app;
using namespace chip::DeviceLayer;

namespace chip {
namespace app {
namespace all_devices {
namespace {

constexpr const char * kDeviceTypeStorageKey = "all-devices/dev-type";
constexpr size_t kMaxDeviceTypeLength        = 64;

constexpr EndpointId kRootEndpointId   = 0;
constexpr EndpointId kDeviceEndpointId = 1;
CommonCaseDeviceServerInitParams * gInitParams = nullptr;

std::string gDeviceType;
bool gServerStarted = false;

DefaultAttributePersistenceProvider gAttributePersistenceProvider;
DefaultSafeAttributePersistenceProvider gSafeAttributePersistenceProvider;
Credentials::GroupDataProviderImpl gGroupDataProvider;
LoggingIdentifyDelegate gIdentifyDelegate;
DefaultTimerDelegate gTimerDelegate;
BindingHandler gBindingHandler;
std::unique_ptr<CodeDrivenDataModelProvider> gDataModelProvider;
std::unique_ptr<RootNode> gRootNodeDevice;
std::unique_ptr<DeviceInterface> gConstructedDevice;
BooleanStateSensor * gContactSensor = nullptr;
#if CONFIG_CHIP_OTA_REQUESTOR
Clusters::OTARequestorCluster * gOTARequestorCluster = nullptr;
#endif
#if CHIP_ENABLE_OPENTHREAD
DeviceLayer::NetworkCommissioning::GenericThreadDriver gThreadDriver;
#endif
RootNode::Context MakeRootNodeContext(CommonCaseDeviceServerInitParams & initParams,
                                      DeviceInstanceInfoProvider & deviceInfoProvider)
{
    return RootNode::Context{
        .commissioningWindowManager          = Server::GetInstance().GetCommissioningWindowManager(),
        .configurationManager                = ConfigurationMgr(),
        .deviceControlServer                 = DeviceControlServer::DeviceControlSvr(),
        .fabricTable                         = Server::GetInstance().GetFabricTable(),
        .accessControl                       = Server::GetInstance().GetAccessControl(),
        .persistentStorage                   = Server::GetInstance().GetPersistentStorage(),
        .failSafeContext                     = Server::GetInstance().GetFailSafeContext(),
        .deviceInstanceInfoProvider          = deviceInfoProvider,
        .platformManager                     = PlatformMgr(),
        .groupDataProvider                   = gGroupDataProvider,
        .sessionManager                      = Server::GetInstance().GetSecureSessionManager(),
        .dnssdServer                         = DnssdServer::Instance(),
        .deviceLoadStatusProvider            = *InteractionModelEngine::GetInstance(),
        .diagnosticDataProvider              = GetDiagnosticDataProvider(),
        .testEventTriggerDelegate            = initParams.testEventTriggerDelegate,
        .dacProvider                         = *Credentials::GetDeviceAttestationCredentialsProvider(),
        .eventManagement                     = EventManagement::GetInstance(),
        .timerDelegate                       = gTimerDelegate,
        .minGuaranteedSubscriptionsPerFabric = InteractionModelEngine::GetInstance()->GetMinGuaranteedSubscriptionsPerFabric(),
    };
}
CHIP_ERROR CreateAndRegisterRootNode(CommonCaseDeviceServerInitParams & initParams)
{
    DeviceInstanceInfoProvider * deviceInfoProvider = GetDeviceInstanceInfoProvider();
    VerifyOrReturnError(deviceInfoProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
#if CONFIG_CHIP_OTA_REQUESTOR
#if CHIP_DEVICE_CONFIG_ENABLE_WIFI
    using RootNodeType = RootNodeWith<WifiFeature, OtaFeature>;
    auto rootNode = std::make_unique<RootNodeType>(MakeRootNodeContext(initParams, *deviceInfoProvider),
                                                   WifiFeature::Context{
                                                       .wifiDriver = NetworkCommissioning::TelinkWiFiDriver::Instance(),
                                                   },
                                                   GetOTARequestorContext());
#elif CHIP_ENABLE_OPENTHREAD
    using RootNodeType = RootNodeWith<ThreadFeature, OtaFeature>;
    auto rootNode = std::make_unique<RootNodeType>(MakeRootNodeContext(initParams, *deviceInfoProvider),
                                                   ThreadFeature::Context{
                                                       .threadDriver = gThreadDriver,
                                                   },
                                                   GetOTARequestorContext());
#else
    using RootNodeType = RootNodeWith<OtaFeature>;
    auto rootNode = std::make_unique<RootNodeType>(MakeRootNodeContext(initParams, *deviceInfoProvider),
                                                   GetOTARequestorContext());
#endif
    auto * otaRootNode = rootNode.get();
    gRootNodeDevice = std::move(rootNode);
#else
#if CHIP_DEVICE_CONFIG_ENABLE_WIFI
    gRootNodeDevice = std::make_unique<WifiRootNode>(MakeRootNodeContext(initParams, *deviceInfoProvider),
                                                     WifiFeature::Context{
                                                         .wifiDriver = NetworkCommissioning::TelinkWiFiDriver::Instance(),
                                                     });
#elif CHIP_ENABLE_OPENTHREAD
    gRootNodeDevice = std::make_unique<ThreadRootNode>(MakeRootNodeContext(initParams, *deviceInfoProvider),
                                                       ThreadFeature::Context{
                                                           .threadDriver = gThreadDriver,
                                                       });
#else
    gRootNodeDevice = std::make_unique<RootNode>(MakeRootNodeContext(initParams, *deviceInfoProvider));
#endif
#endif
    VerifyOrReturnError(gRootNodeDevice != nullptr, CHIP_ERROR_NO_MEMORY);

    ConsecutiveEndpointIdAllocator rootAllocator(kRootEndpointId);
#if CONFIG_CHIP_OTA_REQUESTOR
    ReturnErrorOnFailure(gRootNodeDevice->Register(rootAllocator, *gDataModelProvider));
    gOTARequestorCluster = &otaRootNode->GetFeature<OtaFeature>().Cluster();
    return CHIP_NO_ERROR;
#else
    return gRootNodeDevice->Register(rootAllocator, *gDataModelProvider);
#endif
}

CHIP_ERROR PopulateAllDevicesDataModelProvider(CommonCaseDeviceServerInitParams & initParams)
{
    DeviceInfoProvider * deviceInfoProvider = GetDeviceInfoProvider();
    VerifyOrReturnError(deviceInfoProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(gAttributePersistenceProvider.Init(initParams.persistentStorageDelegate));
    ReturnErrorOnFailure(gSafeAttributePersistenceProvider.Init(initParams.persistentStorageDelegate));

    SetSafeAttributePersistenceProvider(&gSafeAttributePersistenceProvider);

    initParams.groupDataProvider = &gGroupDataProvider;
    gGroupDataProvider.SetStorageDelegate(initParams.persistentStorageDelegate);
    gGroupDataProvider.SetSessionKeystore(initParams.sessionKeystore);
    ReturnErrorOnFailure(gGroupDataProvider.Init());
    Credentials::SetGroupDataProvider(&gGroupDataProvider);

    gDataModelProvider =
        std::make_unique<CodeDrivenDataModelProvider>(*initParams.persistentStorageDelegate, gAttributePersistenceProvider);
    VerifyOrReturnError(gDataModelProvider != nullptr, CHIP_ERROR_NO_MEMORY);

    VerifyOrReturnError(initParams.testEventTriggerDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(CreateAndRegisterRootNode(initParams));
    NoHooksDeviceFactory::GetInstance().Init(NoHooksDeviceFactory::Context{
        .groupDataProvider        = gGroupDataProvider,
        .fabricTable              = Server::GetInstance().GetFabricTable(),
        .timerDelegate            = gTimerDelegate,
        .storageDelegate          = *initParams.persistentStorageDelegate,
        .diagnosticDataProvider   = DeviceLayer::GetDiagnosticDataProvider(),
        .platformManager          = DeviceLayer::PlatformMgr(),
        .failSafeContext          = Server::GetInstance().GetFailSafeContext(),
        .breadcrumbTracker        = gRootNodeDevice->GeneralCommissioning(),
        .bindingTable             = Clusters::Binding::Table::GetInstance(),
        .bindingManager           = Clusters::Binding::Manager::GetInstance(),
        .bindingHandler           = gBindingHandler,
        .testEventTriggerDelegate = *initParams.testEventTriggerDelegate,
        .identifyDelegate         = gIdentifyDelegate,
        .deviceInfoProvider       = *deviceInfoProvider,
    });
    VerifyOrReturnError(!gDeviceType.empty(), CHIP_ERROR_INVALID_ARGUMENT);

    auto & deviceFactory = NoHooksDeviceFactory::GetInstance();

#if ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR
    RegisterAirQualitySensors(deviceFactory, gTimerDelegate, gIdentifyDelegate);
#endif

#if ALL_DEVICES_ENABLE_THERMOSTAT
    RegisterThermostat(deviceFactory, Server::GetInstance().GetFabricTable(), gGroupDataProvider, gTimerDelegate);
#endif

#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT || ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || \
    ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    RegisterLightingDevices(deviceFactory, gGroupDataProvider, Server::GetInstance().GetFabricTable(), gTimerDelegate,
                            gIdentifyDelegate);
#endif

    if constexpr (ALL_DEVICES_ENABLE_CONTACT_SENSOR)
    {
        deviceFactory.RegisterCreator("contact-sensor", []() {
            auto created =
                NoHooksDeviceFactory::MakeDevice<BooleanStateSensor, DeviceRegistrationEntryOfConcreteType<BooleanStateSensor>>(
                    gTimerDelegate, Span<const DataModel::DeviceTypeEntry>(&Device::Type::kContactSensor, 1));
            gContactSensor = created.device.get();
            return DeviceRegistrationEntry(std::move(created));
        });
    }

    if constexpr (ALL_DEVICES_ENABLE_TEMPERATURE_SENSOR)
    {
        deviceFactory.RegisterCreator("temperature-sensor", []() {
            return NoHooksDeviceFactory::MakeDevice<TelinkTemperatureSensor>(gTimerDelegate);
        });
    }

    if constexpr (ALL_DEVICES_ENABLE_WINDOW_COVERING)
    {
        for (const auto & variant : WindowCoveringVariants())
        {
            deviceFactory.RegisterCreator(variant.name, [makeConfig = variant.makeConfig]() {
                return NoHooksDeviceFactory::MakeDevice<TelinkWindowCovering>(
                    WindowCovering::Context{ .timerDelegate = gTimerDelegate },
                    SimulatedWindowCovering::Context{ .groupDataProvider = gGroupDataProvider }, makeConfig());
            });
        }
    }

    if (!deviceFactory.IsValidDevice(gDeviceType))
    {
        ChipLogError(AppServer, "Invalid device type: %s", gDeviceType.c_str());
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    auto created = deviceFactory.Create(gDeviceType);
    VerifyOrReturnError(created.device != nullptr, CHIP_ERROR_NO_MEMORY);
    ConsecutiveEndpointIdAllocator allocator(kDeviceEndpointId);
    ReturnErrorOnFailure(created.Register(allocator, *gDataModelProvider));
    gConstructedDevice = std::move(created.device);

    initParams.dataModelProvider = gDataModelProvider.get();

    return CHIP_NO_ERROR;
}
CHIP_ERROR DoStartAllDevicesServer(const std::string & deviceType, bool persistDeviceType)
{
    VerifyOrReturnError(!gServerStarted, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(gInitParams != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(!deviceType.empty(), CHIP_ERROR_INVALID_ARGUMENT);

    gDeviceType = deviceType;

    ReturnErrorOnFailure(PopulateAllDevicesDataModelProvider(*gInitParams));
    ReturnErrorOnFailure(Server::GetInstance().Init(*gInitParams));
#if CONFIG_CHIP_OTA_REQUESTOR
    VerifyOrReturnError(gOTARequestorCluster != nullptr, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(InitOTARequestor(*gOTARequestorCluster));
#endif
    {
        auto & server = Server::GetInstance();
        LogErrorOnFailure(
            gBindingHandler.Init(Clusters::Binding::Manager::GetInstance(),
                                 { &server.GetFabricTable(), server.GetCASESessionManager(), &server.GetPersistentStorage() },
                                 server.GetExchangeManager()));
    }
    if (persistDeviceType)
    {
        ReturnErrorOnFailure(gInitParams->persistentStorageDelegate->SyncSetKeyValue(kDeviceTypeStorageKey, gDeviceType.data(),
                                                                                     static_cast<uint16_t>(gDeviceType.size())));
    }

    if constexpr (ALL_DEVICES_ENABLE_WINDOW_COVERING)
    {
        if (auto * windowCovering = TelinkWindowCovering::GetInstance(); windowCovering != nullptr)
        {
            windowCovering->UpdatePositionIndicators();
        }
    }

    if constexpr (ALL_DEVICES_ENABLE_CONTACT_SENSOR)
    {
        if (gContactSensor != nullptr)
        {
            SetLightOutput(gContactSensor->BooleanState().GetStateValue(), kMaxLightLevel / 2);
        }
    }

    gServerStarted = true;

    ConfigurationMgr().LogDeviceConfig();
    PrintOnboardingCodes(RendezvousInformationFlags(RendezvousInformationFlag::kBLE));

    AppFabricTableDelegate::Init();
    ChipLogProgress(AppServer, "All-devices server started with device type '%s'", gDeviceType.c_str());

    return CHIP_NO_ERROR;
}

} // namespace

bool IsServerStarted()
{
    return gServerStarted;
}

void HandleExampleAction(intptr_t)
{
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT_SWITCH
    if (gServerStarted && gDeviceType == "on-off-light-switch" && gConstructedDevice != nullptr)
    {
        auto * lightSwitch = static_cast<OnOffLightSwitch *>(gConstructedDevice.get());
        LogErrorOnFailure(lightSwitch->SendToggle());
        return;
    }
#endif
#if ALL_DEVICES_ENABLE_SMOKE_CO_ALARM
    if (gServerStarted && gDeviceType == "smoke-co-alarm" && gConstructedDevice != nullptr)
    {
        auto * smokeCoAlarm = static_cast<SmokeCoAlarm *>(gConstructedDevice.get());
        if (!smokeCoAlarm->GetSmokeCoAlarmCluster().RequestSelfTest())
        {
            ChipLogError(AppServer, "Manual self-test failed");
        }
        return;
    }
#endif
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT || ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || \
    ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    if (gServerStarted)
    {
        HandleLightingAction();
    }
#endif
#if ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR
    if (gServerStarted)
    {
        HandleAirQualitySensorAction();
    }
#endif
    if constexpr (ALL_DEVICES_ENABLE_CONTACT_SENSOR)
    {
        if (gServerStarted && gContactSensor != nullptr)
        {
            auto & booleanState = gContactSensor->BooleanState();
            booleanState.SetStateValue(!booleanState.GetStateValue());
            bool closed = booleanState.GetStateValue();
            SetLightOutput(closed, kMaxLightLevel / 2);
            ChipLogProgress(AppServer, "Contact state changed to %s", closed ? "CLOSED" : "OPEN");
        }
    }
}

CHIP_ERROR InitAllDevicesServer(CommonCaseDeviceServerInitParams & initParams)
{
    gInitParams = &initParams;

    char storedDeviceType[kMaxDeviceTypeLength] = {};
    uint16_t storedLen                          = sizeof(storedDeviceType);
    CHIP_ERROR storedErr =
        initParams.persistentStorageDelegate->SyncGetKeyValue(kDeviceTypeStorageKey, storedDeviceType, storedLen);

    if (storedErr == CHIP_NO_ERROR && storedLen > 0)
    {
        std::string deviceType(storedDeviceType, storedLen);

        ChipLogProgress(AppServer, "Found stored device type '%s', starting all-devices server", deviceType.c_str());

        return DoStartAllDevicesServer(deviceType, false /* persistDeviceType */);
    }

#ifdef ALL_DEVICES_DEFAULT_DEVICE
    if (NoHooksDeviceFactory::GetInstance().IsValidDevice(ALL_DEVICES_DEFAULT_DEVICE))
    {
        ChipLogProgress(AppServer, "Starting default device type '%s'", ALL_DEVICES_DEFAULT_DEVICE);
        return DoStartAllDevicesServer(ALL_DEVICES_DEFAULT_DEVICE, true /* persistDeviceType */);
    }
    ChipLogError(AppServer, "Default device type '%s' is not available", ALL_DEVICES_DEFAULT_DEVICE);
#endif
    ChipLogProgress(AppServer, "No stored device type found; use 'devtype set <device-type>' to select one");

    return CHIP_NO_ERROR;
}

CHIP_ERROR StartAllDevicesServer(const std::string & deviceType)
{
    return DoStartAllDevicesServer(deviceType, true /* persistDeviceType */);
}

} // namespace all_devices
} // namespace app
} // namespace chip
