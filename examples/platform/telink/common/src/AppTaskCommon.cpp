/*
 *
 *    Copyright (c) 2022-2026 Project CHIP Authors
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

#include "AppTaskCommon.h"
#include "AppTask.h"

#include "BLEManagerImpl.h"
#include "ButtonManager.h"
#include "FabricTableDelegate.h"
#include "LEDManager.h"
#include "PWMManager.h"

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
#include "ThreadUtil.h"
#if CONFIG_OPENTHREAD_SNTP_CLIENT
#include "ThreadTimeSync.h"
#endif
#include <lib/support/ThreadOperationalDataset.h>
#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
#include <platform/Zephyr/InetUtils.h>
#include <platform/telink/wifi/TelinkWiFiDriver.h>
#endif

#include <DeviceInfoProviderImpl.h>
#include <app/clusters/identify-server/identify-server.h>
#include <app/clusters/ota-requestor/OTATestEventTriggerHandler.h>
#include <app/persistence/AttributePersistenceProviderInstance.h>
#include <app/persistence/DefaultAttributePersistenceProvider.h>
#include <app/persistence/DeferredAttributePersistenceProvider.h>
#include <app/server/Server.h>
#include <app/util/endpoint-config-api.h>
#include <setup_payload/OnboardingCodesUtil.h>
#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
#include "AllDevicesServer.h"
#else
#include <app/util/attribute-storage.h>
#include <data-model-providers/codegen/Instance.h>
#endif

#if CONFIG_BOOTLOADER_MCUBOOT
#include <OTAUtil.h>
#endif

#ifdef CONFIG_MCUMGR_TRANSPORT_BT
#include <DFUOverSMP.h>
#endif

#if CONFIG_CHIP_OTA_REQUESTOR
#include <app/clusters/ota-requestor/OTARequestorInterface.h>
#endif

bool AppTaskCommon::sIsCommissioningFailed = false;

#include "Reboot.h"
#include <zephyr_pm_observer.h>

#if defined(CONFIG_PM) && !defined(CONFIG_CHIP_ENABLE_PM_DURING_BLE)
#include <zephyr/pm/policy.h>
#endif

#if defined(CONFIG_IEEE802154_TLX_OPTIMIZATION)
extern "C" {
bool isThreadCommissioned = false;
}
#endif // CONFIG_IEEE802154_TLX_OPTIMIZATION

using namespace chip::app;

LOG_MODULE_DECLARE(app, CONFIG_CHIP_APP_LOG_LEVEL);

namespace {
constexpr int kFactoryResetCalcTimeout = 3000;
constexpr int kFactoryResetTriggerCntr = 3;
constexpr int kAppEventQueueSize       = 10;

constexpr uint32_t kIdentifyBlinkRateMs         = 200;
constexpr uint32_t kIdentifyOkayOnRateMs        = 50;
constexpr uint32_t kIdentifyOkayOffRateMs       = 950;
constexpr uint32_t kIdentifyFinishOnRateMs      = 950;
constexpr uint32_t kIdentifyFinishOffRateMs     = 50;
constexpr uint32_t kIdentifyChannelChangeRateMs = 1000;
constexpr uint32_t kIdentifyBreatheRateMs       = 1000;

#if APP_SET_NETWORK_COMM_ENDPOINT_SEC
constexpr EndpointId kNetworkCommissioningEndpointSecondary = 0xFFFE;
#endif

K_MSGQ_DEFINE(sAppEventQueue, sizeof(AppEvent), kAppEventQueueSize, alignof(AppEvent));

k_timer sFactoryResetTimer;
uint8_t sFactoryResetCntr = 0;

bool sIsNetworkProvisioned = false;
bool sIsNetworkEnabled     = false;
bool sIsNetworkAttached    = false;
bool sHaveBLEConnections   = false;

DefaultAttributePersistenceProvider gSimpleAttributePersistence;

/**
 * @brief Set deferred attributes storage
 *
 * @see Define a custom attribute persister which makes actual write of the CurrentHue, CurrentSaturation, CurrentLevel attributes
 * value to the non-volatile storage only when it has remained constant for 500 ms. This is to reduce the flash wearout when the
 * attribute changes frequently as a result of MoveToLevel command. DeferredAttribute object describes a deferred attribute, but
 * also holds a buffer with a value to be written, so it must live so long as the DeferredAttributePersistenceProvider object.
 *
 * @param ATTRIBUTES_ARRAY_SIZE The lenght of the DeferredAttribute array
 * @param DEFERRED_STORAGE_TIME The deferred time(ms) to store attributes
 */

#if CONFIG_DEFERRED_ATTR_STORAGE

#define ATTRIBUTES_ARRAY_SIZE (3U)
#define DEFERRED_STORAGE_TIME (500U)

DeferredAttribute gPersisters[] = {

    DeferredAttribute(
        ConcreteAttributePath(kExampleEndpointId, Clusters::ColorControl::Id, Clusters::ColorControl::Attributes::CurrentHue::Id)),
    DeferredAttribute(ConcreteAttributePath(kExampleEndpointId, Clusters::ColorControl::Id,
                                            Clusters::ColorControl::Attributes::CurrentSaturation::Id)),
    DeferredAttribute(
        ConcreteAttributePath(kExampleEndpointId, Clusters::LevelControl::Id, Clusters::LevelControl::Attributes::CurrentLevel::Id))
};

// Deferred persistence will be auto-initialized as soon as the default persistence is initialized
DeferredAttributePersistenceProvider gDeferredAttributePersister(gSimpleAttributePersistence,
                                                                 Span<DeferredAttribute>(gPersisters, ATTRIBUTES_ARRAY_SIZE),
                                                                 System::Clock::Milliseconds32(DEFERRED_STORAGE_TIME));
#endif // CONFIG_DEFERRED_ATTR_STORAGE

chip::DeviceLayer::DeviceInfoProviderImpl gExampleDeviceInfoProvider;

#if CHIP_DEVICE_CONFIG_ENABLE_POST_COMMISSIONING_BLE_ADVERTISING
/**
 * Re-enables BLE advertising after commissioning (or on boot of an
 * already-commissioned device).
 *
 * Scheduled via PlatformMgr().ScheduleWork() when
 * CHIP_DEVICE_CONFIG_ENABLE_POST_COMMISSIONING_BLE_ADVERTISING is enabled.
 */
void EnablePostCommissioningBle(intptr_t)
{
    CHIP_ERROR err = ConnectivityMgr().SetBLEAdvertisingEnabled(true);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "Failed to enable post-commissioning BLE advertising: %" CHIP_ERROR_FORMAT, err.Format());
    }
}
#endif

#ifndef IDENTIFY_CLUSTER_DISABLED

void OnIdentifyTriggerEffect(Identify * identify)
{
    chip::EndpointId endpoint = identify->mCluster.Cluster().GetPaths()[0].mEndpointId;
    ChipLogProgress(Zcl, "OnIdentifyTriggerEffect for endpoint %u, effect: %u", endpoint,
                    static_cast<unsigned>(identify->mCurrentEffectIdentifier));
    AppTaskCommon::IdentifyEffectHandler(identify->mCurrentEffectIdentifier);
}

#ifndef TELINK_APP_IDENTIFY_ENDPOINTS
#define TELINK_APP_IDENTIFY_ENDPOINTS(X) X(kExampleEndpointId)
#endif

#define TELINK_IDENTIFY_INSTANCE(endpoint)                                                                                         \
    { endpoint, AppTask::IdentifyStartHandler, AppTask::IdentifyStopHandler,                                                       \
      Clusters::Identify::IdentifyTypeEnum::kVisibleIndicator, OnIdentifyTriggerEffect },

Identify sIdentifyInstances[] = { TELINK_APP_IDENTIFY_ENDPOINTS(TELINK_IDENTIFY_INSTANCE) };

#undef TELINK_IDENTIFY_INSTANCE

#endif

// NOTE! This key is for test/certification only and should not be available in production devices!
uint8_t sTestEventTriggerEnableKey[TestEventTriggerDelegate::kEnableKeyLength] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                                                                   0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };

class AppCallbacks : public AppDelegate
{
    bool isComissioningStarted;

public:
    void OnCommissioningSessionEstablishmentStarted() override { AppTaskCommon::sIsCommissioningFailed = false; }
    void OnCommissioningSessionStarted() override { isComissioningStarted = true; }
    void OnCommissioningSessionStopped() override { isComissioningStarted = false; }
    void OnCommissioningSessionEstablishmentError(CHIP_ERROR err) override
    {
        AppTaskCommon::sIsCommissioningFailed = true;
        isComissioningStarted                 = false;
    }
#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
    void OnCommissioningWindowClosed() override
    {
        if (!isComissioningStarted)
            chip::DeviceLayer::Internal::BLEMgr().Shutdown();
    }
#endif
};

AppCallbacks sCallbacks;
} // namespace

class PlatformMgrDelegate : public DeviceLayer::PlatformManagerDelegate
{
    // Disable openthread before reset to prevent writing to NVS
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    void OnShutDown() override
    {
        if (ThreadStackManagerImpl().IsThreadEnabled())
        {
            otInstanceFinalize(openthread_get_default_instance());
        }
    }
#endif // CHIP_DEVICE_CONFIG_ENABLE_THREAD
};

#if CONFIG_CHIP_LIB_SHELL
#include <zephyr/shell/shell.h>
#include <zephyr/sys/reboot.h>

static int cmd_telink_reboot(const struct shell * shell, size_t argc, char ** argv)
{
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);

    shell_print(shell, "Rebooting board");
    sys_reboot(SYS_REBOOT_WARM);

    return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub_telink, SHELL_CMD(reboot, NULL, "Reboot board command", cmd_telink_reboot),
                               SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(telink, &sub_telink, "Telink commands", NULL);
#endif // CONFIG_CHIP_LIB_SHELL

#ifdef CONFIG_CHIP_ENABLE_POWER_ON_FACTORY_RESET
void AppTaskCommon::PowerOnFactoryReset(void)
{
    LOG_INF("schedule factory reset");
    chip::Server::GetInstance().ScheduleFactoryReset();
}
#endif /* CONFIG_CHIP_ENABLE_POWER_ON_FACTORY_RESET */

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
static void PowerOnNetworkCheck(void)
{
    Thread::OperationalDataset curDataset;
    CHIP_ERROR err  = DeviceLayer::ThreadStackMgrImpl().GetThreadProvision(curDataset);
    bool hasDataset = (err == CHIP_NO_ERROR); // Check if stored OpenThread dataset

    uint8_t fabricNum = chip::Server::GetInstance().GetFabricTable().FabricCount();

    if (!hasDataset && fabricNum == 0)
    { // New device
        return;
    }
    else if (hasDataset && fabricNum > 0)
    { // Device successfully commissioned
        return;
    }
    else if (hasDataset && fabricNum == 0)
    {
        ChipLogProgress(DeviceLayer, "Thread dataset exists, but matter uncommissioned\n");
    }
    else
    {
        return;
    }
}
#endif

CHIP_ERROR AppTaskCommon::StartApp(void)
{
    CHIP_ERROR err = GetAppTask().Init();

    if (err != CHIP_NO_ERROR)
    {
        LOG_ERR("AppTask Init fail");
        return err;
    }

    AppEvent event = {};

#if !CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    StartThreadButtonEventHandler();
#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
    StartWiFiButtonEventHandler();
#endif
#endif /* CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE */

#ifdef CONFIG_BOOTLOADER_MCUBOOT
    if (!sIsNetworkProvisioned)
    {
        LOG_INF("Confirm image");
        OtaConfirmNewImage();
    }
#endif /* CONFIG_BOOTLOADER_MCUBOOT */

    while (true)
    {
        GetEvent(&event);
        DispatchEvent(&event);
    }
}

#ifdef CONFIG_MCUMGR_TRANSPORT_BT
/* Demonstration of the fail handling */
void HandleDFUFail(VerificationFailReason reason)
{
    LOG_INF("DFU image verification failed with reason: %d", reason);
}
#endif

void AppTaskCommon::PrintFirmwareInfo(void)
{
    LOG_INF("SW Version: %u, %s", CHIP_DEVICE_CONFIG_DEVICE_SOFTWARE_VERSION, CHIP_DEVICE_CONFIG_DEVICE_SOFTWARE_VERSION_STRING);

#if CONFIG_CHIP_APP_LOG_LEVEL > 3
    LOG_DBG("Matter revision: ");
    LOG_DBG("\t board: %s", CONFIG_BOARD);
    LOG_DBG("\t branch: %s %.8s%s %s", MATTER_BRANCH, MATTER_COMMIT_HASH, MATTER_LOCAL_STATUS, MATTER_COMMIT_DATE);
    LOG_DBG("\t remote: %s", MATTER_REMOTE_URL);
    LOG_DBG("\t build timestamp: %s", BUILD_TIMESTAMP);

    LOG_DBG("Zephyr revision: ");
    LOG_DBG("\t branch: %s %.8s%s %s", ZEPHYR_BRANCH, ZEPHYR_COMMIT_HASH, ZEPHYR_LOCAL_STATUS, ZEPHYR_COMMIT_DATE);
    LOG_DBG("\t remote: %s", ZEPHYR_REMOTE_URL);
    LOG_DBG("\t HAL commit: %.8s%s %s", TELINK_HAL_COMMIT_HASH, TELINK_HAL_LOCAL_STATUS, TELINK_HAL_COMMIT_DATE);

    LOG_DBG("OpenThread revision: ");
    LOG_DBG("\t path: %s", OPENTHREAD_PATH);
    LOG_DBG("\t remote: %s", OT_REMOTE_URL);
    if (strlen(OT_TAG) > 0)
    {
        LOG_DBG("\t tag: %s", OT_TAG);
    }
    LOG_DBG("\t branch: %s %.8s%s %s", OT_BRANCH, OT_COMMIT_HASH, OT_LOCAL_STATUS, OT_COMMIT_DATE);
#endif
}

/**
 * Initializes the common application parts.
 *
 * Initializes the Matter server and data model, then applies the BLE advertising
 * policy for an already-commissioned device in concurrent mode: auto re-advertise,
 * leave BLE idle, or defer to the post-commissioning BLE teardown.
 *
 * @return CHIP_NO_ERROR on success.
 */
CHIP_ERROR AppTaskCommon::InitCommonParts(void)
{
    PrintFirmwareInfo();

    pm_observer_init();

    InitLeds();
    UpdateStatusLED();

    InitPwms();

    InitButtons();

#ifdef CONFIG_TFLM_FEATURE
    mThreadStateChangedEventCaptured = false;
#endif

    // Initialize function button timer
    k_timer_init(&sFactoryResetTimer, &AppTask::FactoryResetTimerTimeoutCallback, nullptr);
    k_timer_user_data_set(&sFactoryResetTimer, this);

    // Initialize CHIP server
#if CONFIG_CHIP_FACTORY_DATA
    ReturnErrorOnFailure(mFactoryDataProvider.Init());
    SetDeviceInstanceInfoProvider(&mFactoryDataProvider);
    SetDeviceAttestationCredentialsProvider(&mFactoryDataProvider);
    SetCommissionableDataProvider(&mFactoryDataProvider);
    // Read EnableKey from the factory data.
    MutableByteSpan enableKey(sTestEventTriggerEnableKey);
    if (mFactoryDataProvider.GetEnableKey(enableKey) != CHIP_NO_ERROR)
    {
        LOG_ERR("GetEnableKey failed. Could not delegate test event trigger");
        memset(sTestEventTriggerEnableKey, 0, sizeof(sTestEventTriggerEnableKey));
    }
#else
    SetDeviceAttestationCredentialsProvider(Examples::GetExampleDACProvider());
#endif

    static CommonCaseDeviceServerInitParams initParams;
    static SimpleTestEventTriggerDelegate sTestEventTriggerDelegate{};
    VerifyOrDie(sTestEventTriggerDelegate.Init(ByteSpan(sTestEventTriggerEnableKey)) == CHIP_NO_ERROR);
#if CONFIG_CHIP_OTA_REQUESTOR
    static OTATestEventTriggerHandler sOtaTestEventTriggerHandler{};
    VerifyOrDie(sTestEventTriggerDelegate.AddHandler(&sOtaTestEventTriggerHandler) == CHIP_NO_ERROR);
#endif
    LogErrorOnFailure(initParams.InitializeStaticResourcesBeforeServerInit());

    VerifyOrDie(gSimpleAttributePersistence.Init(initParams.persistentStorageDelegate) == CHIP_NO_ERROR);

    /* Add deferred storage attribute for provider */
#if CONFIG_DEFERRED_ATTR_STORAGE
    app::SetAttributePersistenceProvider(&gDeferredAttributePersister);
#else
    app::SetAttributePersistenceProvider(&gSimpleAttributePersistence);
#endif

    gExampleDeviceInfoProvider.SetStorageDelegate(initParams.persistentStorageDelegate);
    chip::DeviceLayer::SetDeviceInfoProvider(&gExampleDeviceInfoProvider);

    initParams.appDelegate              = &sCallbacks;
    initParams.testEventTriggerDelegate = &sTestEventTriggerDelegate;

#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
    // all-devices owns data model provider setup because the concrete device
    // type is selected at runtime.
    ReturnErrorOnFailure(chip::app::all_devices::InitAllDevicesServer(initParams));
#else
    // ZAP/codegen applications use the generated data model.
    initParams.dataModelProvider = CodegenDataModelProviderInstance(initParams.persistentStorageDelegate);
    ReturnErrorOnFailure(chip::Server::GetInstance().Init(initParams));

#if CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION
    // Telink concurrent mode: apply the BLE advertising policy for an
    // already-commissioned device. The common Server::Init() disables BLE
    // advertising after boot.
    if (chip::Server::GetInstance().GetFabricTable().FabricCount() != 0)
    {
#if CHIP_DEVICE_CONFIG_ENABLE_POST_COMMISSIONING_BLE_ADVERTISING
        // Auto re-advertise after commissioning / on reboot (line-powered or
        // Channel Sounding). The BLE layer also re-enables advertising via the
        // kCommissioningComplete event; schedule here for the already-commissioned
        // boot path.
        LOG_INF("Fabric already commissioned. Enabling BLE advertisement for concurrent mode");
        LogErrorOnFailure(PlatformMgr().ScheduleWork(EnablePostCommissioningBle, 0));
#elif defined(CONFIG_CHIP_CONCURRENT_BLE_OFF_AFTER_COMMISSIONING)
        // Concurrent mode, BLE off after commissioning: do not re-advertise on
        // boot. The BLE manager tears the stack down once Thread attaches.
        LOG_INF("Fabric already commissioned. BLE will be torn down after Thread attach");
#else
        // Concurrent mode with idle BLE: keep BLE initialized but do not
        // auto-advertise. The user restarts advertising via the button.
        LOG_INF("Fabric already commissioned. BLE idle in concurrent mode");
#endif
    }
#endif // CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION

    ConfigurationMgr().LogDeviceConfig();
    PrintOnboardingCodes(chip::RendezvousInformationFlags(chip::RendezvousInformationFlag::kBLE));

    AppFabricTableDelegate::Init();
#endif // CONFIG_CHIP_TELINK_ALL_DEVICES_APP

#if APP_SET_NETWORK_COMM_ENDPOINT_SEC
    // We only have network commissioning on endpoint 0.
    // Set up a valid Network Commissioning cluster on endpoint 0 is done in
    // src/platform/OpenThread/GenericThreadStackManagerImpl_OpenThread.hpp
    emberAfEndpointEnableDisable(kNetworkCommissioningEndpointSecondary, false);
#endif

#ifdef CONFIG_MCUMGR_TRANSPORT_BT
    GetDFUOverSMP().Init();
    GetDFUOverSMP().SetFailCallback(HandleDFUFail);
#endif

    // We need to disable OpenThread to prevent writing to the NVS storage when factory reset occurs
    // The OpenThread thread is running during factory reset. The nvs_clear function is called during
    // factory reset, which makes the NVS storage innaccessible, but the OpenThread knows nothing
    // about this and tries to store the parameters to NVS. Because of this the OpenThread need to be
    // shut down before NVS. This delegate fixes the issue "Failed to store setting , ret -13",
    // which means that the NVS is already disabled.
    // For this the OnShutdown function is used
    PlatformMgr().SetDelegate(new PlatformMgrDelegate);

    // Add CHIP event handler and start CHIP thread.
    // Note that all the initialization code should happen prior to this point to avoid data races
    // between the main and the CHIP threads.
    LogErrorOnFailure(PlatformMgr().AddEventHandler(ChipEventHandler, 0));

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    // TODO: Defer this validation until chip::Server is fully initialized to avoid crashes
    PowerOnNetworkCheck();
#endif

    return CHIP_NO_ERROR;
}

void AppTaskCommon::IdentifyStartHandler(Identify * identify)
{
    AppEvent event            = {};
    chip::EndpointId endpoint = identify->mCluster.Cluster().GetPaths()[0].mEndpointId;

    event.Type               = AppEvent::kEventType_IdentifyStart;
    event.TimerEvent.Context = reinterpret_cast<void *>(static_cast<uintptr_t>(endpoint));
    event.Handler            = [](AppEvent * event) {
        chip::EndpointId ep = static_cast<chip::EndpointId>(reinterpret_cast<uintptr_t>(event->TimerEvent.Context));
        ChipLogProgress(Zcl, "OnIdentifyStart for endpoint %u", ep);

        PwmManager::getInstance().setPwmBlink(PwmManager::EAppPwm_Indication, kIdentifyBlinkRateMs, kIdentifyBlinkRateMs);
    };
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::IdentifyStopHandler(Identify * identify)
{
    AppEvent event            = {};
    chip::EndpointId endpoint = identify->mCluster.Cluster().GetPaths()[0].mEndpointId;

    event.Type               = AppEvent::kEventType_IdentifyStop;
    event.TimerEvent.Context = reinterpret_cast<void *>(static_cast<uintptr_t>(endpoint));
    event.Handler            = [](AppEvent * event) {
        chip::EndpointId ep = static_cast<chip::EndpointId>(reinterpret_cast<uintptr_t>(event->TimerEvent.Context));
        ChipLogProgress(Zcl, "OnIdentifyStop for endpoint %u", ep);

        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Indication, false);
    };
    GetAppTask().PostEvent(&event);
}

#ifdef CONFIG_CHIP_PW_RPC
void AppTaskCommon::ButtonEventHandler(ButtonId_t btnId, bool btnPressed)
{
    if (!btnPressed)
    {
        return;
    }

    switch (btnId)
    {
    case kButtonId_ExampleAction:
        ExampleActionButtonEventHandler();
        break;
    case kButtonId_FactoryReset:
        FactoryResetButtonEventHandler();
        break;
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    case kButtonId_StartThread:
        StartThreadButtonEventHandler();
        break;
#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
    case kButtonId_StartWiFi:
        StartWiFiButtonEventHandler();
        break;
#endif
    case kButtonId_StartBleAdv:
        ToggleBleAdvButtonEventHandler();
        break;
    }
}
#endif

void AppTaskCommon::InitLeds()
{
    LedManager & ledManager = LedManager::getInstance();

    LinkLeds(ledManager);

    ledManager.linkBackend(LedPool::getInstance());
}

void AppTaskCommon::LinkLeds(LedManager & ledManager)
{
#if CONFIG_CHIP_ENABLE_APPLICATION_STATUS_LED
    ledManager.linkLed(LedManager::EAppLed_Status, 0);
#endif // CONFIG_CHIP_ENABLE_APPLICATION_STATUS_LED
}

void AppTaskCommon::InitPwms()
{
    PwmManager & pwmManager = PwmManager::getInstance();

    LinkPwms(pwmManager);

#if CONFIG_WS2812_STRIP_GPIO_TELINK
    pwmManager.linkBackend(Ws2812Strip::getInstance());
#elif CONFIG_PWM
    pwmManager.linkBackend(PwmPool::getInstance());
#else
    pwmManager.linkBackend(PwmDummy::getInstance());
#endif
}

void AppTaskCommon::LinkPwms(PwmManager & pwmManager)
{
#if CONFIG_BOARD_TLSR9118BDK40D_V1 && CONFIG_PWM // TLSR9118BDK40D_V1 EVK supports single LED PWM channel
    pwmManager.linkPwm(PwmManager::EAppPwm_Red, 0);
#elif CONFIG_WS2812_STRIP_GPIO_TELINK
    pwmManager.linkPwm(PwmManager::EAppPwm_Red, 0);
    pwmManager.linkPwm(PwmManager::EAppPwm_Green, 1);
    pwmManager.linkPwm(PwmManager::EAppPwm_Blue, 2);
#elif CONFIG_PWM
    pwmManager.linkPwm(PwmManager::EAppPwm_Indication, 0);
    pwmManager.linkPwm(PwmManager::EAppPwm_Red, 1);
    pwmManager.linkPwm(PwmManager::EAppPwm_Green, 2);
    pwmManager.linkPwm(PwmManager::EAppPwm_Blue, 3);
#endif
}

void AppTaskCommon::InitButtons(void)
{
    ButtonManager & buttonManager = ButtonManager::getInstance();

    LinkButtons(buttonManager);

#if CONFIG_CHIP_BUTTON_MANAGER_IRQ_MODE
    buttonManager.linkBackend(ButtonPool::getInstance());
#else
    buttonManager.linkBackend(ButtonMatrix::getInstance());
#endif // CONFIG_CHIP_BUTTON_MANAGER_IRQ_MODE
}

void AppTaskCommon::LinkButtons(ButtonManager & buttonManager)
{
    buttonManager.addCallback(FactoryResetButtonEventHandler, 0, true);
    buttonManager.addCallback(ExampleActionButtonEventHandler, 1, true);
#if CONFIG_TELINK_OTA_BUTTON_TEST
    buttonManager.addCallback(TestOTAButtonEventHandler, 2, true);
#else
    buttonManager.addCallback(ToggleBleAdvButtonEventHandler, 2, true);
#endif
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    buttonManager.addCallback(StartThreadButtonEventHandler, 3, true);
#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
    buttonManager.addCallback(StartWiFiButtonEventHandler, 3, true);
#endif
}

void AppTaskCommon::UpdateStatusLED()
{
    if (sIsNetworkProvisioned && sIsNetworkEnabled)
    {
        if (sIsNetworkAttached)
        {
            LedManager::getInstance().setLed(LedManager::EAppLed_Status, 950, 50);
        }
        else
        {
            LedManager::getInstance().setLed(LedManager::EAppLed_Status, 100, 100);
        }
    }
    else
    {
        LedManager::getInstance().setLed(LedManager::EAppLed_Status, 50, 950);
    }
}

void AppTaskCommon::IdentifyEffectHandler(Clusters::Identify::EffectIdentifierEnum aEffect)
{
    switch (aEffect)
    {
    case Clusters::Identify::EffectIdentifierEnum::kBlink:
        ChipLogProgress(Zcl, "Clusters::Identify::EffectIdentifierEnum::kBlink");
        PwmManager::getInstance().setPwmBlink(PwmManager::EAppPwm_Indication, kIdentifyBlinkRateMs, kIdentifyBlinkRateMs);
        break;
    case Clusters::Identify::EffectIdentifierEnum::kBreathe:
        ChipLogProgress(Zcl, "Clusters::Identify::EffectIdentifierEnum::kBreathe");
        PwmManager::getInstance().setPwmBreath(PwmManager::EAppPwm_Indication, kIdentifyBreatheRateMs);
        break;
    case Clusters::Identify::EffectIdentifierEnum::kOkay:
        ChipLogProgress(Zcl, "Clusters::Identify::EffectIdentifierEnum::kOkay");
        PwmManager::getInstance().setPwmBlink(PwmManager::EAppPwm_Indication, kIdentifyOkayOnRateMs, kIdentifyOkayOffRateMs);
        break;
    case Clusters::Identify::EffectIdentifierEnum::kChannelChange:
        ChipLogProgress(Zcl, "Clusters::Identify::EffectIdentifierEnum::kChannelChange");
        PwmManager::getInstance().setPwmBlink(PwmManager::EAppPwm_Indication, kIdentifyChannelChangeRateMs,
                                              kIdentifyChannelChangeRateMs);
        break;
    case Clusters::Identify::EffectIdentifierEnum::kFinishEffect:
        ChipLogProgress(Zcl, "Clusters::Identify::EffectIdentifierEnum::kFinishEffect");
        PwmManager::getInstance().setPwmBlink(PwmManager::EAppPwm_Indication, kIdentifyFinishOnRateMs, kIdentifyFinishOffRateMs);
        break;
    case Clusters::Identify::EffectIdentifierEnum::kStopEffect:
        ChipLogProgress(Zcl, "Clusters::Identify::EffectIdentifierEnum::kStopEffect");
        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Indication, false);
        break;
    default:
        ChipLogProgress(Zcl, "No identifier effect");
        return;
    }
}

void AppTaskCommon::ToggleBleAdvButtonEventHandler(void)
{
    AppEvent event;

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = ToggleBleAdvHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::ToggleBleAdvHandler(AppEvent * aEvent)
{
    LOG_INF("ToggleBleAdvHandler");

    // Disable manual Matter service BLE advertising after device provisioning.
    if (sIsNetworkProvisioned)
    {
#if CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION
        // Concurrent idle mode: toggle BLE advertising on demand so that
        // BLE (e.g. Channel Sounding) becomes accessible on button press.
        if (ConnectivityMgr().IsBLEAdvertisingEnabled())
        {
            LOG_INF("Disabling BLE adv");
            LogErrorOnFailure(ConnectivityMgr().SetBLEAdvertisingEnabled(false));
        }
        else
        {
            LOG_INF("Enabling BLE adv");
            LogErrorOnFailure(ConnectivityMgr().SetBLEAdvertisingEnabled(true));
        }
#else
        LOG_INF("Device already commissioned");
#endif
#if defined(CONFIG_CHIP_CONCURRENT_BLE_RESUME_AFTER_COMMISSIONING)
        // Post-commissioning teardown mode: the BLE stack was fully disabled
        // after commissioning for lowest power. Button press re-enables the
        // BLE stack and starts a connectable advertisement (e.g. OTA
        // transport); Thread keeps running and Matter commissioning data
        // is untouched. Stopping BLE again is left to the application.
        ::chip::DeviceLayer::StackLock stackLock;
        if (Internal::BLEMgrImpl().ResumeBleAfterTeardown())
        {
            return;
        }
        LOG_INF("BLE not resumed (still running or resume failed)");
#endif
        return;
    }

    if (ConnectivityMgr().IsBLEAdvertisingEnabled())
    {
        LOG_INF("BLE adv already enabled");
        return;
    }

    if (chip::Server::GetInstance().GetCommissioningWindowManager().OpenBasicCommissioningWindow() != CHIP_NO_ERROR)
    {
        LOG_ERR("OpenBasicCommissioningWindow fail");
    }
}

void AppTaskCommon::FactoryResetButtonEventHandler(void)
{
    AppEvent event;

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = FactoryResetHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::FactoryResetHandler(AppEvent * aEvent)
{
    if (sFactoryResetCntr == 0)
    {
        k_timer_start(&sFactoryResetTimer, K_MSEC(kFactoryResetCalcTimeout), K_NO_WAIT);
    }

    sFactoryResetCntr++;
    LOG_INF("Factory Reset TC: %d/%d", sFactoryResetCntr, kFactoryResetTriggerCntr);

    if (sFactoryResetCntr == kFactoryResetTriggerCntr)
    {
        k_timer_stop(&sFactoryResetTimer);
        sFactoryResetCntr = 0;

        chip::Server::GetInstance().ScheduleFactoryReset();
    }
}

void AppTaskCommon::FactoryResetTimerTimeoutCallback(k_timer * timer)
{
    if (!timer)
    {
        return;
    }

    AppEvent event;
    event.Type    = AppEvent::kEventType_Timer;
    event.Handler = FactoryResetTimerEventHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::FactoryResetTimerEventHandler(AppEvent * aEvent)
{
    if (aEvent->Type != AppEvent::kEventType_Timer)
    {
        return;
    }

    sFactoryResetCntr = 0;
    LOG_INF("Factory Reset TC is cleared");
}

#if CONFIG_TELINK_OTA_BUTTON_TEST
void AppTaskCommon::TestOTAButtonEventHandler(void)
{
    AppEvent event;

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = TestOTAHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::TestOTAHandler(AppEvent * aEvent)
{
    LOG_INF("TestOTAHandler");

    chip::DeviceLayer::OTAImageProcessorImpl imageProcessor;
    imageProcessor.Apply();
}
#endif

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
void AppTaskCommon::StartThreadButtonEventHandler(void)
{
    AppEvent event;

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = StartThreadHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::StartThreadHandler(AppEvent * aEvent)
{
    LOG_INF("StartThreadHandler");
    if (!sIsNetworkProvisioned)
    {
        LogErrorOnFailure(ThreadStackMgrImpl().SetThreadEnabled(true));
        StartDefaultThreadNetwork();
    }
    else
    {
        LOG_INF("Device already commissioned");
    }
}

#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
void AppTaskCommon::StartWiFiButtonEventHandler(void)
{
    AppEvent event;

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = StartWiFiHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::StartWiFiHandler(AppEvent * aEvent)
{
    LOG_INF("StartWiFiHandler");

    if (!strlen(CONFIG_DEFAULT_WIFI_SSID) || !strlen(CONFIG_DEFAULT_WIFI_PASSWORD))
    {
        LOG_ERR("default WiFi SSID/Password are not set");
    }

    if (!sIsNetworkProvisioned)
    {
        net_if_up(InetUtils::GetWiFiInterface());
        NetworkCommissioning::TelinkWiFiDriver().StartDefaultWiFiNetwork();
    }
    else
    {
        LOG_INF("Device already commissioned");
    }
}
#endif

void AppTaskCommon::ExampleActionButtonEventHandler(void)
{
    AppEvent event;

    if (!GetAppTask().ExampleActionEventHandler)
    {
        return;
    }

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = GetAppTask().ExampleActionEventHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::SetExampleButtonCallbacks(EventHandler aAction_CB)
{
    ExampleActionEventHandler = aAction_CB;
}

#ifdef CONFIG_TFLM_FEATURE
void AppTaskCommon::TriggerMicroSpeechCallback()
{
    AppEvent event;
    event.Type    = AppEvent::kEventType_Timer;
    event.Handler = TriggerMicroSpeechEventHandler;
    GetAppTask().PostEvent(&event);
}

void AppTaskCommon::TriggerMicroSpeechEventHandler(AppEvent * aEvent)
{
    LOG_INF("**************TriggerMicroSpeechEventHandler**************");
    AppTask::MicroSpeechProcessStart();
}
#endif

void AppTaskCommon::OtaEventsHandler(const ChipDeviceEvent * event)
{
    switch (event->OtaStateChanged.newState)
    {
    case DeviceLayer::kOtaDownloadInProgress:
        ChipLogProgress(DeviceLayer, "OTA image download in progress\n");
        break;
    case DeviceLayer::kOtaDownloadComplete:
        ChipLogProgress(DeviceLayer, "OTA image download complete\n");
        break;
    case DeviceLayer::kOtaDownloadFailed:
        ChipLogProgress(DeviceLayer, "OTA image download failed\n");
        break;
    case DeviceLayer::kOtaDownloadAborted:
        ChipLogProgress(DeviceLayer, "OTA image download aborted\n");
        break;
    case DeviceLayer::kOtaApplyInProgress:
        ChipLogProgress(DeviceLayer, "OTA image apply in progress\n");
        break;
    case DeviceLayer::kOtaApplyComplete:
        ChipLogProgress(DeviceLayer, "OTA image apply complete\n");
        break;
    case DeviceLayer::kOtaApplyFailed:
        ChipLogProgress(DeviceLayer, "OTA image apply failed\n");
        break;
    default:
        break;
    }
}

void AppTaskCommon::ChipEventHandler(const ChipDeviceEvent * event, intptr_t /* arg */)
{
    switch (event->Type)
    {
    case DeviceEventType::kCHIPoBLEAdvertisingChange:
        sHaveBLEConnections = ConnectivityMgr().NumBLEConnections() != 0;
        UpdateStatusLED();
        if (event->CHIPoBLEAdvertisingChange.Result == kActivity_Started)
        {
#if defined(CONFIG_PM) && !defined(CONFIG_CHIP_ENABLE_PM_DURING_BLE)
            pm_policy_state_lock_get(PM_STATE_SUSPEND_TO_IDLE, PM_ALL_SUBSTATES);
#endif

#ifdef CONFIG_CHIP_NFC_ONBOARDING_PAYLOAD
            if (event->CHIPoBLEAdvertisingChange.Result == kActivity_Started)
            {
                if (NFCOnboardingPayloadMgr().IsTagEmulationStarted())
                {
                    LOG_INF("NFC Tag emulation is already started");
                }
                else
                {
                    ShareQRCodeOverNFC(chip::RendezvousInformationFlags(chip::RendezvousInformationFlag::kBLE));
                }
            }
#endif
        }
#ifdef CONFIG_CHIP_NFC_ONBOARDING_PAYLOAD
        else if (event->CHIPoBLEAdvertisingChange.Result == kActivity_Stopped)
        {
            (void) NFCOnboardingPayloadMgr().StopTagEmulation();
        }
#endif
        break;
    case DeviceEventType::kCHIPoBLEConnectionClosed:
#if CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION
        // NOTE: Telink builds configure CONFIG_BT_MAX_CONN=1, so during
        // commissioning the single BLE connection slot is always the
        // commissioning connection. Any BLE disconnect while the fail-safe
        // is armed therefore corresponds to the commissioning connection.
        // If CONFIG_BT_MAX_CONN is ever raised, the disconnected connection
        // identifier must be plumbed through kCHIPoBLEConnectionClosed and
        // matched here before expiring the fail-safe.
        if (chip::Server::GetInstance().GetFailSafeContext().IsFailSafeArmed())
        {
            // Unexpected BLE disconnect during commissioning
            ChipLogDetail(DeviceLayer, "BLE disconnected during commissioning");
            chip::Server::GetInstance().GetFailSafeContext().ForceFailSafeTimerExpiry();
        }
        // Concurrent mode: do NOT call bt_disable() — BLE scheduler must stay
        // active for Telink TLX BLE+802.15.4 hardware coexistence.
#else
        if (ConnectivityMgr().GetBleLayer()->IsInitialized())
        {
            // Unexpected BLE disconnect during commissioning
            ChipLogDetail(DeviceLayer, "BLE disconnected during commissioning");
            chip::Server::GetInstance().GetFailSafeContext().ForceFailSafeTimerExpiry();
        }
        else
        {
            // Expected BLE disconnect, e.g. after commissioning is complete
            bt_disable();
#if defined(CONFIG_PM) && !defined(CONFIG_CHIP_ENABLE_PM_DURING_BLE)
            pm_policy_state_lock_put(PM_STATE_SUSPEND_TO_IDLE, PM_ALL_SUBSTATES);
#endif

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
            ChipLogProgress(DeviceLayer, "Switch to Thread");
            CHIP_ERROR error = ThreadStackMgrImpl().SetThreadEnabled(true);
            if (error != CHIP_NO_ERROR)
            {
                ChipLogError(DeviceLayer, "Failed to enable Thread: %" CHIP_ERROR_FORMAT, error.Format());
                return;
            }

            ChipDeviceEvent opEvent;
            opEvent.Type = DeviceEventType::kOperationalNetworkStarted;
            error        = PlatformMgr().PostEvent(&opEvent);
            if (error != CHIP_NO_ERROR)
            {
                ChipLogError(DeviceLayer, "PostEvent err: %" CHIP_ERROR_FORMAT, error.Format());
            }
#endif
        }
#endif // CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION
        break;
#if CHIP_DEVICE_CONFIG_ENABLE_POST_COMMISSIONING_BLE_ADVERTISING
    case DeviceEventType::kCommissioningComplete:
        LogErrorOnFailure(PlatformMgr().ScheduleWork(EnablePostCommissioningBle, 0));
        break;
#endif
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    case DeviceEventType::kDnssdInitialized:
#if CONFIG_CHIP_OTA_REQUESTOR
#ifndef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
        InitBasicOTARequestor();
#endif
        if (GetRequestorInstance() != nullptr &&
            GetRequestorInstance()->GetCurrentUpdateState() == Clusters::OtaSoftwareUpdateRequestor::OTAUpdateStateEnum::kIdle)
        {
#endif
#ifdef CONFIG_BOOTLOADER_MCUBOOT
            OtaConfirmNewImage();
#endif /* CONFIG_BOOTLOADER_MCUBOOT */
#if CONFIG_CHIP_OTA_REQUESTOR
        }
#endif
        break;
    case DeviceEventType::kThreadStateChange:
#if CONFIG_OPENTHREAD_SNTP_CLIENT
        if (ConnectivityMgr().IsThreadAttached())
        {
            ThreadTimeSync::getInstance().sync_dns("pool.ntp.org");
        }
#endif
        sIsNetworkProvisioned = ConnectivityMgr().IsThreadProvisioned();
        sIsNetworkEnabled     = ConnectivityMgr().IsThreadEnabled();
        sIsNetworkAttached    = ConnectivityMgr().IsThreadAttached();
#ifdef CONFIG_TFLM_FEATURE
        if (sIsNetworkProvisioned && sIsNetworkAttached)
        {
            if (GetAppTask().GetThreadStateChangedEventCapturedFlag() == false)
            {
                LOG_INF("**************TriggerMicroSpeechCallback invoked**************");
                GetAppTask().SetThreadStateChangedEventCapturedFlag();
                AppTaskCommon::TriggerMicroSpeechCallback();
            }
            else
            {
                LOG_INF("**************TriggerMicroSpeechCallback skipped**************");
            }
        }
#endif
#if defined CONFIG_IEEE802154_TLX_OPTIMIZATION
        otDeviceRole curRole;
        ThreadStackMgr().LockThreadStack();
        curRole = otThreadGetDeviceRole(openthread_get_default_instance());
        ThreadStackMgr().UnlockThreadStack();
        if (sIsNetworkAttached && curRole != OT_DEVICE_ROLE_DISABLED && curRole != OT_DEVICE_ROLE_DETACHED)
        {
            if (isThreadCommissioned == false)
                isThreadCommissioned = true;
        }
#endif /* CONFIG_IEEE802154_TLX_OPTIMIZATION */

#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
    case DeviceEventType::kWiFiConnectivityChange:
        sIsNetworkProvisioned = ConnectivityMgr().IsWiFiStationProvisioned();
        sIsNetworkEnabled     = ConnectivityMgr().IsWiFiStationEnabled();
        sIsNetworkAttached    = ConnectivityMgr().IsWiFiStationConnected();
#if CHIP_DEVICE_CONFIG_SUPPORTS_CONCURRENT_CONNECTION
        if (sIsNetworkProvisioned && (ConnectivityMgr().NumBLEConnections() == 0))
        {
            /* Disable BLE to ability to enter deep sleep mode once Wi-Fi is provisioned
            and there are no active BLE connections (BLE is only needed for commissioning) */
            bt_disable();
        }
#endif
#if CONFIG_CHIP_OTA_REQUESTOR && !defined(CONFIG_CHIP_TELINK_ALL_DEVICES_APP)
        if (event->WiFiConnectivityChange.Result == kConnectivity_Established)
        {
            InitBasicOTARequestor();
        }
#endif
#endif /* CHIP_DEVICE_CONFIG_ENABLE_THREAD */
#if CONFIG_CHIP_ENABLE_APPLICATION_STATUS_LED
        UpdateStatusLED();
#endif
        break;
    case DeviceEventType::kOtaStateChanged:
        AppTaskCommon::OtaEventsHandler(event);
        break;
    default:
        break;
    }
}

bool AppTaskCommon::PostEvent(AppEvent * aEvent)
{
    if (!aEvent)
    {
        return false;
    }
    if (k_msgq_put(&sAppEventQueue, aEvent, K_NO_WAIT) != 0)
    {
        LOG_INF("PostEvent fail");
        return false;
    }
    return true;
}

void AppTaskCommon::DispatchEvent(AppEvent * aEvent)
{
    if (!aEvent)
        return;
    if (aEvent->Handler)
    {
        aEvent->Handler(aEvent);
    }
    else
    {
        LOG_INF("Dropping event without handler");
    }
}

void AppTaskCommon::GetEvent(AppEvent * aEvent)
{
    k_msgq_get(&sAppEventQueue, aEvent, K_FOREVER);
}

// deep-sleep platform workaround
#if (CONFIG_PM && (CONFIG_SOC_SERIES_RISCV_TELINK_B9X_RETENTION || CONFIG_SOC_SERIES_RISCV_TELINK_TLX_RETENTION))
extern "C" bool __real_bt_is_ready(void);

extern "C" bool __wrap_bt_is_ready(void)
{
    if (pm_observer_deep_sleep_occurred())
    {
        ChipLogDetail(DeviceLayer, "BLE state in non-retention RAM corrupted after deep sleep retention. Rebooting...");
        Reboot(SoftwareRebootReason::kOther);
        return false;
    }
    return __real_bt_is_ready();
}

#endif
