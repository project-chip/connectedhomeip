/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#include <AppMainLoop.h>
#include <DeviceFactoryPlatformOverride.h>
#include <DeviceInstances.h>
#include <LinuxCommissionableDataProvider.h>
#include <PosixAudioManager.h>
#include <PosixDeviceFactory.h>
#include <TracingCommandLineArgument.h>
#if CHIP_CONFIG_TRANSPORT_TRACE_ENABLED
#include <TraceDecoder.h>
#include <TraceHandlers.h>
#endif
#include <app/DeviceLoadStatusProvider.h>
#include <app/InteractionModelEngine.h>
#include <app/TestEventTriggerDelegate.h>
#include <app/clusters/electrical-energy-measurement-server/EnergyReportingTestEventTriggerHandler.h>
#include <app/server-cluster/ServerClusterInterfaceRegistry.h>
#include <app/server/Dnssd.h>
#include <app/server/Server.h>
#include <providers/AllDevicesExampleDACProvider.h>
#include <providers/AllDevicesExampleDeviceInfoProviderImpl.h>
#include <providers/AllDevicesExampleDeviceInstanceInfoProviderImpl.h>

#include <app_options/AppOptions.h>
#include <app_options/DeviceTypeParser.h>

#include <binding-handler/BindingHandler.h>
#include <device-factory/DeviceFactory.h>
#include <device/api/SingleEndpoint.h>
#include <device/api/allocator/DynamicEndpointIdAllocator.h>
#include <oob-accessors/OOBAccessorHook.h>
#include <oob-accessors/OOBAccessorRegistry.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/CommissionableDataProvider.h>
#include <platform/DeviceInstanceInfoProvider.h>
#include <platform/DiagnosticDataProvider.h>
#include <platform/PlatformManager.h>
#include <posix/named_pipe/Dispatcher.h>
#include <posix/named_pipe/translators/BridgedDeviceTranslator.h>
#include <setup_payload/OnboardingCodesUtil.h>
#include <system/SystemLayer.h>

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
#include <platform/ThreadStackManager.h>
#endif
#if CHIP_SYSTEM_CONFIG_USE_OPENTHREAD_ENDPOINT
#include <inet/EndPointStateOpenThread.h>
#include <openthread-system.h>
#include <openthread/instance.h>
#endif

#include <BleInit.h>
#include <TermHandling.h>
#if PW_RPC_ENABLED
#include <Rpc.h>
#include <oob-accessors/pigweed/PigweedAttributeAccessor.h>
#include <pigweed/rpc_services/AccessInterceptorRegistry.h>
#endif // PW_RPC_ENABLED
#include <device/capabilities/identify/LoggingIdentifyDelegate.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::Platform;
using namespace chip::DeviceLayer;
using namespace chip::app::Clusters;
using namespace chip::ArgParser;

void ApplicationShutdown();

namespace {

AppMainLoopImplementation * gMainLoopImplementation = nullptr;
std::atomic<bool> gStopRequested{ false };

Credentials::GroupDataProviderImpl gGroupDataProvider;
DefaultTimerDelegate gTimerDelegate;
LoggingIdentifyDelegate gIdentifyDelegate;
BindingHandler gBindingHandler;
chip::app::PosixAudioManager gAudioManager;

// To hold SPAKE2+ verifier, discriminator, passcode
LinuxCommissionableDataProvider gCommissionableDataProvider;

void StopSignalHandler(int /* signal */)
{
    if (gStopRequested.exchange(true, std::memory_order_acq_rel))
    {
        return;
    }

    if (gMainLoopImplementation != nullptr)
    {
        gMainLoopImplementation->SignalSafeStopMainLoop();
    }
    else
    {
        Server::GetInstance().GenerateShutDownEvent();
        // Usage of VerifyOrDie in the nested lambda instead of SuccessOrDie is intentional:
        // The SuccessOrDie macro uses a `__err` assignment and some compilers complain about
        // variable shadowing.
        SuccessOrDie(SystemLayer().ScheduleLambda([]() { VerifyOrDie(PlatformMgr().StopEventLoopTask() == CHIP_NO_ERROR); }));
    }
}

void SetupNamedPipe(const char * namedPipePath)
{
    CHIP_ERROR err = NamedPipe::Dispatcher::Instance().Start(namedPipePath);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Failed to start named pipe at %s: %" CHIP_ERROR_FORMAT, namedPipePath, err.Format());
        LogErrorOnFailure(NamedPipe::Dispatcher::Instance().Stop());
    }
    LogErrorOnFailure(NamedPipe::Dispatcher::Instance().EnsureTranslatorRegistered<NamedPipe::BridgedDeviceTranslator>());
}

void RunApplication(AppMainLoopImplementation * mainLoop = nullptr)
{
    gStopRequested.store(false, std::memory_order_release);
    gMainLoopImplementation = mainLoop;

    static chip::CommonCaseDeviceServerInitParams initParams;
    SuccessOrDie(initParams.InitializeStaticResourcesBeforeServerInit());

    // Initialize the test event trigger delegate, and add a handler
    static SimpleTestEventTriggerDelegate sTestEventTriggerDelegate;
    SuccessOrDie(sTestEventTriggerDelegate.Init(ByteSpan(AppOptions::GetConfig().testEventTriggerEnableKey)));
    initParams.testEventTriggerDelegate = &sTestEventTriggerDelegate;

    RegisterDeviceFactoryOverrides(PosixDeviceFactory::GetInstance(), gTimerDelegate, Server::GetInstance().GetFabricTable(),
                                   initParams.persistentStorageDelegate, gAudioManager);

#if CHIP_CONFIG_ENABLE_GROUPCAST
    // TODO(#72056): Once groupcast is enabled by default, this should not be dependent on the app argument.
    if (AppOptions::GetConfig().enableGroupcast)
    {
        static chip::Access::Examples::GroupAuxiliaryAccessControlDelegateImpl groupAuxDelegate;
        SuccessOrDie(groupAuxDelegate.Initialize(&gGroupDataProvider, &Server::GetInstance().GetFabricTable()));
        initParams.groupAuxiliaryAccessControlDelegate = &groupAuxDelegate;
        gGroupDataProvider.SetGroupcastEnabled(true);
    }
#endif // CHIP_CONFIG_ENABLE_GROUPCAST

    gGroupDataProvider.SetStorageDelegate(initParams.persistentStorageDelegate);
    gGroupDataProvider.SetSessionKeystore(initParams.sessionKeystore);
    SuccessOrDie(gGroupDataProvider.Init());
    Credentials::SetGroupDataProvider(&gGroupDataProvider);

    DeviceLayer::DeviceInstanceInfoProvider * provider = DeviceLayer::GetDeviceInstanceInfoProvider();
    if (provider == nullptr)
    {
        ChipLogError(AppServer, "Failed to get the DeviceInstanceInfoProvider.");
        chipDie();
    }

    DeviceLayer::DeviceInfoProvider * deviceInfoProvider = DeviceLayer::GetDeviceInfoProvider();
    VerifyOrDie(deviceInfoProvider != nullptr);

    // Set the global DAC provider before server/cluster init so any integration path that
    // snapshots the provider during construction sees a valid implementation.
    static DeviceLayer::AllDevicesExampleDACProvider sDacProvider;
    SuccessOrDie(sDacProvider.Init(AppOptions::GetConfig().dacProvider));
    SetDeviceAttestationCredentialsProvider(&sDacProvider);

    static DeviceInstances devices({
        .storageDelegate                = *initParams.persistentStorageDelegate,                   //
            .commissioningWindowManager = Server::GetInstance().GetCommissioningWindowManager(),   //
            .configurationManager       = DeviceLayer::ConfigurationMgr(),                         //
            .deviceControlServer        = DeviceLayer::DeviceControlServer::DeviceControlSvr(),    //
            .fabricTable                = Server::GetInstance().GetFabricTable(),                  //
            .accessControl              = Server::GetInstance().GetAccessControl(),                //
            .failSafeContext            = Server::GetInstance().GetFailSafeContext(),              //
            .deviceInstanceInfoProvider = *provider,                                               //
            .deviceInfoProvider         = *deviceInfoProvider,                                     //
            .platformManager            = DeviceLayer::PlatformMgr(),                              //
            .groupDataProvider          = gGroupDataProvider,                                      //
            .sessionManager             = Server::GetInstance().GetSecureSessionManager(),         //
            .dnssdServer                = DnssdServer::Instance(),                                 //
            .deviceLoadStatusProvider   = *InteractionModelEngine::GetInstance(),                  //
            .diagnosticDataProvider     = DeviceLayer::GetDiagnosticDataProvider(),                //
            .testEventTriggerDelegate   = sTestEventTriggerDelegate,                               //
            .bindingTable               = Binding::Table::GetInstance(),                           //
            .bindingManager             = Binding::Manager::GetInstance(),                         //
            .bindingHandler             = gBindingHandler,                                         //
            .identifyDelegate           = gIdentifyDelegate,                                       //
            .dacProvider                = *Credentials::GetDeviceAttestationCredentialsProvider(), //
            .eventManagement            = EventManagement::GetInstance(),                          //
            .timerDelegate              = gTimerDelegate,                                          //
            .minGuaranteedSubscriptionsPerFabric =
                InteractionModelEngine::GetInstance()->GetMinGuaranteedSubscriptionsPerFabric(), //
            .enableWiFi   = AppOptions::GetConfig().IsWiFiEnabled(),                             //
            .emulateWiFi  = AppOptions::GetConfig().emulateWiFi,                                 //
            .enableThread = AppOptions::GetConfig().IsThreadEnabled(),                           //

#if CHIP_CONFIG_TERMS_AND_CONDITIONS_REQUIRED
            .termsAndConditionsProvider = TermsAndConditionsManager::GetInstance(),
#endif // CHIP_CONFIG_TERMS_AND_CONDITIONS_REQUIRED
    });

    SuccessOrDie(devices.Startup(AppOptions::GetDeviceTypeEntries()));

    if (AppOptions::GetDeviceTypeEntries().size() != devices.GetConstructedDevices().size())
    {
        ChipLogError(AppServer, "Failed to initialize some of the --device entries on command line. Cannot proceed.");
        chipDie();
    }

    // Set up named pipe command handlers against the registered devices.
    const std::string & namedPipePath = AppOptions::GetConfig().appPipePath;
    if (!namedPipePath.empty())
    {
        SetupNamedPipe(namedPipePath.c_str());
    }

    initParams.dataModelProvider      = &devices.DataModelProvider();
    initParams.groupDataProvider      = &gGroupDataProvider;
    initParams.operationalServicePort = AppOptions::GetConfig().port.value_or(CHIP_PORT);
    ChipLogProgress(AppServer, "Using operationalServicePort %u\n", initParams.operationalServicePort);
    initParams.userDirectedCommissioningPort = CHIP_UDC_PORT;

    if (AppOptions::GetConfig().interfaceId.has_value())
    {
        initParams.interfaceId =
            Inet::InterfaceId(static_cast<Inet::InterfaceId::PlatformType>(AppOptions::GetConfig().interfaceId.value()));
    }
    else
    {
        initParams.interfaceId = Inet::InterfaceId::Null();
    }

#if defined(ENABLE_TRACING) && ENABLE_TRACING
    chip::CommandLineApp::TracingSetup tracing_setup;
    for (const auto & trace_destination : AppOptions::GetConfig().traceTo)
    {
        tracing_setup.EnableTracingFor(trace_destination.c_str());
    }
#endif

#if CHIP_CONFIG_TRANSPORT_TRACE_ENABLED
    // Note: Transport tracing options are currently not supported via the custom AppOptions parser.
    // If transport tracing is required in the future, corresponding options should be added to AppOptions.
    // See examples/platform/linux/Options.cpp and examples/platform/linux/AppMain.cpp for examples
    // of how to parse transport tracing options from the command line.
#endif // CHIP_CONFIG_TRANSPORT_TRACE_ENABLED

#if PW_RPC_ENABLED
    static chip::app::PigweedAttributeAccessor sPwOobAccessor;
    chip::rpc::PigweedDebugAccessInterceptorRegistry::Instance().Register(&sPwOobAccessor);

    const uint16_t rpcServerPort = AppOptions::GetConfig().rpcServerPort.value_or(AppOptions::kDefaultRpcServerPort);
    chip::rpc::Init(rpcServerPort);
    ChipLogProgress(AppServer, "PW_RPC initialized on port %u.", rpcServerPort);
#else
    if (AppOptions::GetConfig().rpcServerPort.has_value())
    {
        ChipLogError(AppServer,
                     "--rpc-server-port was specified, but this binary was built without Pigweed RPC support. Ignoring it.");
    }
#endif // PW_RPC_ENABLED

#if CHIP_SYSTEM_CONFIG_USE_OPENTHREAD_ENDPOINT
    chip::Inet::EndPointStateOpenThread::OpenThreadEndpointInitParam nativeParams;
    nativeParams.lockCb                = []() { chip::DeviceLayer::ThreadStackMgr().LockThreadStack(); };
    nativeParams.unlockCb              = []() { chip::DeviceLayer::ThreadStackMgr().UnlockThreadStack(); };
    nativeParams.openThreadInstancePtr = chip::DeviceLayer::ThreadStackMgrImpl().OTInstance();
    initParams.endpointNativeParams    = static_cast<void *>(&nativeParams);
#endif

    // Init ZCL Data Model and CHIP App Server
    CHIP_ERROR err = Server::GetInstance().Init(initParams);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Server init failed: %" CHIP_ERROR_FORMAT, err.Format());
        chipDie();
    }

    {
        auto & server = Server::GetInstance();
        if (CHIP_ERROR bindingErr =
                gBindingHandler.Init(Binding::Manager::GetInstance(),
                                     { &server.GetFabricTable(), server.GetCASESessionManager(), &server.GetPersistentStorage() },
                                     server.GetExchangeManager());
            bindingErr != CHIP_NO_ERROR)
        {
            ChipLogError(AppServer, "BindingHandler::Init() failed: %" CHIP_ERROR_FORMAT, bindingErr.Format());
        }
    }

    // Now that the server has started and we are done with our startup logging,
    // log our discovery/onboarding information again so it's not lost in the
    // noise.
    ConfigurationMgr().LogDeviceConfig();

    chip::PayloadContents payload;

    payload.version = 0;
    payload.rendezvousInformation.SetValue(
#if CONFIG_NETWORK_LAYER_BLE
        RendezvousInformationFlag::kBLE
#elif CHIP_DEVICE_CONFIG_ENABLE_THREAD_MESHCOP
        // Thread MeshCoP (Mesh Commissioning Protocol) discovers and commissions uncommissioned
        // Thread devices directly via the Thread Border Router (OTBR) without BLE.
        RendezvousInformationFlag::kThread
#else
        RendezvousInformationFlag::kOnNetwork
#endif
    );

    if (GetCommissionableDataProvider()->GetSetupPasscode(payload.setUpPINCode) != CHIP_NO_ERROR)
    {
        payload.setUpPINCode = CHIP_DEVICE_CONFIG_USE_TEST_SETUP_PIN_CODE;
    }

    uint16_t discriminator = 0;
    SuccessOrDie(GetCommissionableDataProvider()->GetSetupDiscriminator(discriminator));
    payload.discriminator.SetLongValue(discriminator);

    SuccessOrDie(chip::DeviceLayer::GetDeviceInstanceInfoProvider()->GetVendorId(payload.vendorID));
    SuccessOrDie(chip::DeviceLayer::GetDeviceInstanceInfoProvider()->GetProductId(payload.productID));
    PrintOnboardingCodes(payload);

    chip::app::SetTerminateHandler(StopSignalHandler);

    // This message is used as a marker for when the application process has started.
    // See: scripts/tests/chiptest/test_definition.py
    // TODO: A cleaner and more generic mechanism needs to be developed as a follow-up.
    // Currently other places (OTA, TV) also scrape logs for information and a better way should be
    // possible.
    ChipLogProgress(DeviceLayer, "===== APP STATUS: Starting event loop =====");

    if (mainLoop != nullptr)
    {
        mainLoop->RunMainLoop();
    }
    else
    {
        DeviceLayer::PlatformMgr().RunEventLoop();
    }
    gMainLoopImplementation = nullptr;
    chip::app::ClearTerminateHandler();

    LogErrorOnFailure(NamedPipe::Dispatcher::Instance().Stop());
    gBindingHandler.Shutdown();
    devices.Shutdown();

    Server::GetInstance().Shutdown();
    DeviceLayer::PlatformMgr().Shutdown();

#if defined(ENABLE_TRACING) && ENABLE_TRACING
    tracing_setup.StopTracing();
#endif

    ApplicationShutdown();
}

void EventHandler(const DeviceLayer::ChipDeviceEvent * event, intptr_t arg)
{
    (void) arg;
    if (event->Type == DeviceLayer::DeviceEventType::kCHIPoBLEConnectionEstablished)
    {
        ChipLogProgress(DeviceLayer, "Receive kCHIPoBLEConnectionEstablished");
    }
    else if ((event->Type == chip::DeviceLayer::DeviceEventType::kInternetConnectivityChange))
    {
        // Restart the server on connectivity change
        DnssdServer::Instance().StartServer();
    }
}

#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
// Apply "--wifipaf freq_list=" to the Wi-Fi PAF radio.  Without this the frequencies
// would only reach the CommissioningProxy cluster's advertised WiFiBand, leaving the
// publish, scan and connect paths on the compile-time default channel.
void ConfigureWiFiPaf(const std::vector<uint16_t> & freqList)
{
    if (freqList.empty())
    {
        return;
    }

    // A commissionable device advertises on the default publish channel and additionally
    // on the channels in this list. The proxy stops publishing once it is on a fabric.
    DeviceLayer::ConnectivityManager::WiFiPAFAdvertiseParam advertiseParam;
    advertiseParam.freq_list_len = static_cast<uint16_t>(freqList.size());
    advertiseParam.freq_list     = std::make_unique<uint16_t[]>(freqList.size());
    std::copy(freqList.begin(), freqList.end(), advertiseParam.freq_list.get());
    DeviceLayer::ConnectivityMgr().WiFiPAFSetParam(advertiseParam);

    // A subscribe instance is created on a single channel, and a commissioner should use
    // the default publish channel wherever it can, so only fall back to the first
    // frequency listed when the default is not among them.
    constexpr uint16_t kDefaultPublishChannel = CHIP_DEVICE_CONFIG_WIFIPAF_24G_DEFAUTL_CHNL;
    const bool defaultListed     = std::find(freqList.begin(), freqList.end(), kDefaultPublishChannel) != freqList.end();
    const uint16_t subscribeFreq = defaultListed ? kDefaultPublishChannel : freqList.front();
    DeviceLayer::ConnectivityMgr().WiFiPafSetApFreq(subscribeFreq);

    ChipLogProgress(AppServer, "Wi-Fi PAF: publishing on %u frequencies, subscribing on %u MHz",
                    static_cast<unsigned>(freqList.size()), subscribeFreq);
}
#endif // CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF

CHIP_ERROR InitCommissionableDataProvider(LinuxCommissionableDataProvider & provider, const AppOptions::AppConfig & config)
{
    auto discriminator = config.discriminator.value_or(static_cast<uint16_t>(CHIP_DEVICE_CONFIG_USE_TEST_SETUP_DISCRIMINATOR));

    const auto setupPasscode =
        MakeOptional(config.passcode.value_or(static_cast<uint32_t>(CHIP_DEVICE_CONFIG_USE_TEST_SETUP_PIN_CODE)));
    const uint32_t spake2pIterationCount = Crypto::kSpake2p_Min_PBKDF_Iterations;

    Optional<std::vector<uint8_t>> serializedSpake2pVerifier = NullOptional;
    Optional<std::vector<uint8_t>> spake2pSalt               = NullOptional;

    return provider.Init(          //
        serializedSpake2pVerifier, //
        spake2pSalt,               //
        spake2pIterationCount,     //
        setupPasscode,             //
        discriminator              //
    );
}

CHIP_ERROR Initialize(int argc, char * argv[])
{
    ChipLogProgress(AppServer, "Initializing...");
    ReturnErrorOnFailure(Platform::MemoryInit());

    static HelpOptions sHelpOptions(argv[0], "Usage: all-devices-app [options]", "1.0");
    static OptionSet * sAppOptionSets[] = { AppOptions::GetOptions(), &sHelpOptions, nullptr };
    if (!ArgParser::ParseArgs(argv[0], argc, argv, sAppOptionSets))
    {
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    ReturnErrorOnFailure(AppOptions::ValidateConfig());

    const auto & config = AppOptions::GetConfig();

    const char * kvsPath = config.kvsPath.empty() ? CHIP_CONFIG_KVS_PATH : config.kvsPath.c_str();
    ReturnErrorOnFailure(DeviceLayer::PersistedStorage::KeyValueStoreMgrImpl().Init(kvsPath));
    ReturnErrorOnFailure(DeviceLayer::PlatformMgr().InitChipStack());

    if (config.IsThreadEnabled())
    {
#if CHIP_SYSTEM_CONFIG_USE_OPENTHREAD_ENDPOINT
        const std::vector<std::string> & threadArgs = config.threadArgs;
        std::vector<char *> args;

        args.reserve(threadArgs.size() + 2);
        args.push_back(argv[0]);
        std::transform(threadArgs.begin(), threadArgs.end(), std::back_inserter(args),
                       [](const std::string & arg) { return const_cast<char *>(arg.data()); });
        args.push_back(nullptr); // argv[argc] must be a null pointer.
        otSysInit(static_cast<int>(args.size() - 1), args.data());
#endif

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
        ReturnErrorOnFailure(DeviceLayer::ThreadStackMgrImpl().InitThreadStack());
        ReturnErrorOnFailure(DeviceLayer::ThreadStackMgrImpl().StartThreadTask());
        ChipLogProgress(AppServer, "Thread initialized.");
#else
        ChipLogError(AppServer, "Thread support is not compiled in");
        return CHIP_ERROR_INVALID_ARGUMENT;
#endif
    }
#if CHIP_SYSTEM_CONFIG_USE_OPENTHREAD_ENDPOINT
    else
    {
        ChipLogError(AppServer, "--thread-arg is required when the OpenThread endpoint is enabled.");
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
#endif

    ReturnErrorOnFailure(InitCommissionableDataProvider(gCommissionableDataProvider, config));
    DeviceLayer::SetCommissionableDataProvider(&gCommissionableDataProvider);

    static AllDevicesExampleDeviceInfoProviderImpl sExampleDeviceInfoProvider;
    DeviceLayer::SetDeviceInfoProvider(&sExampleDeviceInfoProvider);

    auto vendorId  = config.vendorId.has_value() ? config.vendorId : std::nullopt;
    auto productId = config.productId.has_value() ? config.productId : std::nullopt;
    static AllDevicesExampleDeviceInstanceInfoProviderImpl sAppDeviceInstanceInfoProvider(
        DeviceLayer::GetDeviceInstanceInfoProvider(), vendorId, productId);
    DeviceLayer::SetDeviceInstanceInfoProvider(&sAppDeviceInstanceInfoProvider);

    ConfigurationMgr().LogDeviceConfig();

    ReturnErrorOnFailure(DeviceLayer::PlatformMgrImpl().AddEventHandler(EventHandler, 0));

#if CHIP_DEVICE_CONFIG_ENABLE_WPA && CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION
    // Non-concurrent builds are excluded: BLEManagerImpl starts management itself
    // once the BLE connection closes.
    //
    // Synchronous on purpose. The Wi-Fi PAF publish that follows starts management
    // itself if it is not up yet, and a second start while the first is still
    // completing deadlocks.
    if (config.enableWiFi && !config.emulateWiFi)
    {
        LogErrorOnFailure(DeviceLayer::ConnectivityMgrImpl().StartWiFiManagementSync());
    }
#endif

#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
    ConfigureWiFiPaf(config.wifipafFreqList);
#endif

    ReturnErrorOnFailure(chip::app::InitBle(AppOptions::GetConfig().bleController));

    return CHIP_NO_ERROR;
}

} // namespace

void ApplicationShutdown()
{
    gAudioManager.Shutdown();
}

int main(int argc, char * argv[])
{
    ChipLogProgress(AppServer, "Initializing");

    if (CHIP_ERROR err = Initialize(argc, argv); err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Initialize() failed: %" CHIP_ERROR_FORMAT, err.Format());
        chipDie();
    }

    ChipLogProgress(AppServer, "Hello from all-devices-app!");
    RunApplication();

    return 0;
}
