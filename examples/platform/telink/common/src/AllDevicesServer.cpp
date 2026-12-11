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
#include "AllDevicesDeviceSupport.h"
#include "AppTaskCommon.h"
#include "FabricTableDelegate.h"
#if CONFIG_CHIP_OTA_REQUESTOR
#include "AllDevicesOTA.h"
#endif
#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/EventManagement.h>
#include <app/InteractionModelEngine.h>
#include <app/TestEventTriggerDelegate.h>
#include <app/icd/server/ICDServerConfig.h>
#include <app/persistence/DefaultAttributePersistenceProvider.h>
#include <binding-handler/BindingHandler.h>
#include <credentials/DeviceAttestationCredsProvider.h>
#include <credentials/GroupDataProvider.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <device-factory/DeviceFactory.h>
#include <device/api/Interface.h>
#include <device/api/allocator/ConsecutiveEndpointIdAllocator.h>
#include <device/api/allocator/EndpointIdAllocator.h>
#include <device/capabilities/identify/LoggingIdentifyDelegate.h>
#include <device/types/root-node/RootNode.h>
#include <device/types/root-node/RootNodeWith.h>
#if CHIP_CONFIG_ENABLE_ICD_SERVER
#include <device/types/root-node/features/IcdFeature.h>
#endif
#include <lib/support/CodeUtils.h>
#include <platform/DeviceControlServer.h>
#include <platform/DeviceInfoProvider.h>
#include <platform/DeviceInstanceInfoProvider.h>
#include <platform/DiagnosticDataProvider.h>
#include <platform/PlatformManager.h>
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
LoggingIdentifyDelegate gIdentifyDelegate;
DefaultTimerDelegate gTimerDelegate;
BindingHandler gBindingHandler;
std::unique_ptr<CodeDrivenDataModelProvider> gDataModelProvider;
std::unique_ptr<RootNode> gRootNodeDevice;
std::unique_ptr<DeviceInterface> gConstructedDevice;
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
        .groupDataProvider                   = *initParams.groupDataProvider,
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

template <typename... Features>
auto MakeRootNodeWithFeatures(CommonCaseDeviceServerInitParams & initParams, DeviceInstanceInfoProvider & deviceInfoProvider,
                              const typename Features::Context &... contexts)
{
#if CHIP_CONFIG_ENABLE_ICD_SERVER
    return std::make_unique<RootNodeWith<Features..., IcdFeature>>(MakeRootNodeContext(initParams, deviceInfoProvider), contexts...,
                                                                   IcdFeature::Context{ *initParams.sessionKeystore });
#else
    return std::make_unique<RootNodeWith<Features...>>(MakeRootNodeContext(initParams, deviceInfoProvider), contexts...);
#endif
}

CHIP_ERROR CreateAndRegisterRootNode(CommonCaseDeviceServerInitParams & initParams)
{
    DeviceInstanceInfoProvider * deviceInfoProvider = GetDeviceInstanceInfoProvider();
    VerifyOrReturnError(deviceInfoProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
#if CHIP_CONFIG_ENABLE_ICD_SERVER
    VerifyOrReturnError(initParams.sessionKeystore != nullptr, CHIP_ERROR_INCORRECT_STATE);
#endif
#if CONFIG_CHIP_OTA_REQUESTOR
#if CHIP_DEVICE_CONFIG_ENABLE_WIFI
    auto rootNode =
        MakeRootNodeWithFeatures<WifiFeature, OtaFeature>(initParams, *deviceInfoProvider,
                                                          WifiFeature::Context{
                                                              .wifiDriver = NetworkCommissioning::TelinkWiFiDriver::Instance(),
                                                          },
                                                          GetOTARequestorContext());
#elif CHIP_ENABLE_OPENTHREAD
    auto rootNode = MakeRootNodeWithFeatures<ThreadFeature, OtaFeature>(initParams, *deviceInfoProvider,
                                                                        ThreadFeature::Context{
                                                                            .threadDriver = gThreadDriver,
                                                                        },
                                                                        GetOTARequestorContext());
#else
    auto rootNode = MakeRootNodeWithFeatures<OtaFeature>(initParams, *deviceInfoProvider, GetOTARequestorContext());
#endif
    auto * otaRootNode = rootNode.get();
    gRootNodeDevice    = std::move(rootNode);
#else
#if CHIP_DEVICE_CONFIG_ENABLE_WIFI
    gRootNodeDevice = MakeRootNodeWithFeatures<WifiFeature>(initParams, *deviceInfoProvider,
                                                            WifiFeature::Context{
                                                                .wifiDriver = NetworkCommissioning::TelinkWiFiDriver::Instance(),
                                                            });
#elif CHIP_ENABLE_OPENTHREAD
    gRootNodeDevice = MakeRootNodeWithFeatures<ThreadFeature>(initParams, *deviceInfoProvider,
                                                              ThreadFeature::Context{
                                                                  .threadDriver = gThreadDriver,
                                                              });
#elif CHIP_CONFIG_ENABLE_ICD_SERVER
    gRootNodeDevice = MakeRootNodeWithFeatures<>(initParams, *deviceInfoProvider);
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

    VerifyOrReturnError(initParams.groupDataProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
    Credentials::SetGroupDataProvider(initParams.groupDataProvider);
    gDataModelProvider =
        std::make_unique<CodeDrivenDataModelProvider>(*initParams.persistentStorageDelegate, gAttributePersistenceProvider);
    VerifyOrReturnError(gDataModelProvider != nullptr, CHIP_ERROR_NO_MEMORY);
    VerifyOrReturnError(initParams.testEventTriggerDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(CreateAndRegisterRootNode(initParams));
    NoHooksDeviceFactory::GetInstance().Init(NoHooksDeviceFactory::Context{
        .groupDataProvider        = *initParams.groupDataProvider,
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
    RegisterTelinkDevices(deviceFactory, *initParams.groupDataProvider, Server::GetInstance().GetFabricTable(), gTimerDelegate,
                          gIdentifyDelegate);
    if (!deviceFactory.IsValidDevice(gDeviceType))
    {
        ChipLogError(AppServer, "Invalid device type: %s", gDeviceType.c_str());
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    auto created = deviceFactory.Create(gDeviceType);
    VerifyOrReturnError(created.device != nullptr, CHIP_ERROR_NO_MEMORY);
    ConsecutiveEndpointIdAllocator allocator(kDeviceEndpointId);
    ReturnErrorOnFailure(created.Register(allocator, *gDataModelProvider));
    gConstructedDevice           = std::move(created.device);
    initParams.dataModelProvider = gDataModelProvider.get();

    return CHIP_NO_ERROR;
}

CHIP_ERROR DoStartAllDevicesServer(const std::string & deviceType, bool persistDeviceType)
{
    VerifyOrReturnError(!gServerStarted, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(gInitParams != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(!deviceType.empty() && deviceType.size() <= kMaxDeviceTypeLength, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(NoHooksDeviceFactory::GetInstance().IsValidDevice(deviceType), CHIP_ERROR_INVALID_ARGUMENT);

    gDeviceType = deviceType;

    // Failed initialization cannot be safely retried.
    CHIP_ERROR err = PopulateAllDevicesDataModelProvider(*gInitParams);
    VerifyOrDieWithMsg(err == CHIP_NO_ERROR, AppServer, "Failed to populate all-devices data model: %" CHIP_ERROR_FORMAT,
                       err.Format());
    if (persistDeviceType)
    {
        err = gInitParams->persistentStorageDelegate->SyncSetKeyValue(kDeviceTypeStorageKey, deviceType.data(),
                                                                      static_cast<uint16_t>(deviceType.size()));
        VerifyOrDieWithMsg(err == CHIP_NO_ERROR, AppServer, "Failed to persist device type: %" CHIP_ERROR_FORMAT, err.Format());
    }

    err = Server::GetInstance().Init(*gInitParams);
    VerifyOrDieWithMsg(err == CHIP_NO_ERROR, AppServer, "Failed to initialize all-devices server: %" CHIP_ERROR_FORMAT,
                       err.Format());
#if CONFIG_CHIP_OTA_REQUESTOR
    VerifyOrDie(gOTARequestorCluster != nullptr);
    err = InitOTARequestor(*gOTARequestorCluster);
    VerifyOrDieWithMsg(err == CHIP_NO_ERROR, AppServer, "Failed to initialize OTA requestor: %" CHIP_ERROR_FORMAT, err.Format());
#endif
    {
        auto & server = Server::GetInstance();
        LogErrorOnFailure(
            gBindingHandler.Init(Clusters::Binding::Manager::GetInstance(),
                                 { &server.GetFabricTable(), server.GetCASESessionManager(), &server.GetPersistentStorage() },
                                 server.GetExchangeManager()));
    }
    InitTelinkDeviceHardware(gDeviceType, *gConstructedDevice);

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
    if (gServerStarted && gConstructedDevice != nullptr)
    {
        HandleTelinkDeviceAction(gDeviceType, *gConstructedDevice);
    }
}

CHIP_ERROR InitAllDevicesServer(CommonCaseDeviceServerInitParams & initParams)
{
    // The Matter event loop is already running.
    StackLock lock;
    VerifyOrReturnError(initParams.persistentStorageDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    char storedDeviceType[kMaxDeviceTypeLength] = {};
    uint16_t storedLen                          = sizeof(storedDeviceType);
    CHIP_ERROR storedErr =
        initParams.persistentStorageDelegate->SyncGetKeyValue(kDeviceTypeStorageKey, storedDeviceType, storedLen);

    if (storedErr == CHIP_NO_ERROR)
    {
        const std::string deviceType(storedDeviceType, storedLen);
        if (!NoHooksDeviceFactory::GetInstance().IsValidDevice(deviceType))
        {
            // Keep the endpoint layout consistent with stored data.
            ChipLogError(AppServer, "Stored device type '%s' is not available; erase persistent storage before changing devices",
                         deviceType.c_str());
            return CHIP_ERROR_INVALID_ARGUMENT;
        }
        gInitParams = &initParams;
        ChipLogProgress(AppServer, "Found stored device type '%s', starting all-devices server", deviceType.c_str());
        return DoStartAllDevicesServer(deviceType, false /* persistDeviceType */);
    }
    if (storedErr != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogError(AppServer, "Failed to read stored device type: %" CHIP_ERROR_FORMAT, storedErr.Format());
        return storedErr;
    }
    gInitParams = &initParams;

#ifdef ALL_DEVICES_DEFAULT_DEVICE
    if (NoHooksDeviceFactory::GetInstance().IsValidDevice(ALL_DEVICES_DEFAULT_DEVICE))
    {
        ChipLogProgress(AppServer, "Starting default device type '%s'", ALL_DEVICES_DEFAULT_DEVICE);
        CHIP_ERROR err = DoStartAllDevicesServer(ALL_DEVICES_DEFAULT_DEVICE, true /* persistDeviceType */);
        if (err != CHIP_NO_ERROR)
        {
            gInitParams = nullptr;
        }
        return err;
    }
    ChipLogError(AppServer, "Default device type '%s' is not available", ALL_DEVICES_DEFAULT_DEVICE);
#endif
#if CONFIG_CHIP_LIB_SHELL
    ChipLogProgress(AppServer, "No stored device type found; use 'devtype set <device-type>' to select one");
    return CHIP_NO_ERROR;
#else
    gInitParams = nullptr;
    ChipLogError(AppServer, "No valid device type is configured and the CHIP shell is disabled");
    return CHIP_ERROR_INVALID_ARGUMENT;
#endif
}

CHIP_ERROR StartAllDevicesServer(const std::string & deviceType)
{
    return DoStartAllDevicesServer(deviceType, true /* persistDeviceType */);
}

} // namespace all_devices
} // namespace app
} // namespace chip
