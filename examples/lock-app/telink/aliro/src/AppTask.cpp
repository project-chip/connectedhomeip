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

#include "AppTask.h"
#include "AliroDelegate.h"
#include "ButtonManager.h"
#include "LEDManager.h"
#include <LockManager.h>
#include <app-common/zap-generated/attributes/Accessors.h>
#include <app/data-model/Nullable.h>
#include <app/server/Server.h>
#include <errno.h>
#include <zephyr/sys/atomic.h>

#if CONFIG_ALIRO_TRANSPORT_BLE
#include <platform/Zephyr/BLEAdvertisingArbiter.h>
#include <system/SystemError.h>
#endif

LOG_MODULE_DECLARE(app, CONFIG_CHIP_APP_LOG_LEVEL);

using namespace ::chip::app::Clusters::DoorLock;
using namespace chip;
using namespace chip::app;
using namespace ::chip::DeviceLayer;
using namespace ::chip::DeviceLayer::Internal;

AppTask AppTask::sAppTask;

namespace {
using DoorLockFeature = chip::app::Clusters::DoorLock::Feature;

constexpr uint32_t FeatureBit(DoorLockFeature feature)
{
    return static_cast<uint32_t>(feature);
}

constexpr uint32_t kAliroLockFeatureMap = FeatureBit(DoorLockFeature::kUser) /* 0x0100 */
    | FeatureBit(DoorLockFeature::kAliroProvisioning)                        /* 0x2000 */
#if CONFIG_ALIRO_BLE_UWB_FLOW_SUPP
    | FeatureBit(DoorLockFeature::kAliroBLEUWB) /* 0x4000 */
#endif
    ;

#if CONFIG_CHIP_OTA_REQUESTOR
void OnOtaStateChanged(const ChipDeviceEvent * event, intptr_t)
{
    if (event->Type != DeviceEventType::kOtaStateChanged)
    {
        return;
    }

    LOG_INF("[OTA] State changed: %u", static_cast<unsigned>(event->OtaStateChanged.newState));

    switch (event->OtaStateChanged.newState)
    {
    case kOtaDownloadInProgress:
        LogErrorOnFailure(AliroDelegate::GetInstance().SetOtaActive(true));
        break;

    case kOtaDownloadComplete:
    case kOtaDownloadFailed:
    case kOtaDownloadAborted:
        LogErrorOnFailure(AliroDelegate::GetInstance().SetOtaActive(false));
        break;

    default:
        break;
    }
}
#endif

void ClearAliroStateAfterLastFabric(intptr_t)
{
    if (Server::GetInstance().GetFabricTable().FabricCount() != 0)
    {
        return;
    }

    bool success = true;

    CHIP_ERROR err = AliroDelegate::GetInstance().ClearAliroReaderConfig();
    if (err != CHIP_NO_ERROR)
    {
        LOG_ERR("[Aliro] Failed to clear reader config: %" CHIP_ERROR_FORMAT, err.Format());
        success = false;
    }

    for (uint16_t index = 1; index <= APP_MAX_USERS; ++index)
    {
        if (!LockMgr().SetUser(kExampleEndpointId, index, 0, 0, CharSpan{}, 0, UserStatusEnum::kAvailable,
                               UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle, nullptr, 0))
        {
            LOG_ERR("[Aliro] Failed to clear user %u", index);
            success = false;
        }
    }

    const struct
    {
        CredentialTypeEnum type;
        uint16_t count;
    } credentials[] = {
        { CredentialTypeEnum::kAliroCredentialIssuerKey, APP_MAX_ALIRO_ISSUER_KEYS },
        { CredentialTypeEnum::kAliroEvictableEndpointKey, APP_MAX_ALIRO_ENDPOINT_KEYS },
        { CredentialTypeEnum::kAliroNonEvictableEndpointKey, APP_MAX_ALIRO_ENDPOINT_KEYS },
        { CredentialTypeEnum::kPin, APP_MAX_PIN_CREDENTIALS },
    };

    for (const auto & credential : credentials)
    {
        for (uint16_t index = 1; index <= credential.count; ++index)
        {
            if (!LockMgr().SetCredential(kExampleEndpointId, index, 0, 0, DlCredentialStatus::kAvailable, credential.type,
                                         ByteSpan{}))
            {
                LOG_ERR("[Aliro] Failed to clear credential type=%u index=%u", static_cast<unsigned>(credential.type), index);
                success = false;
            }
        }
    }

    if (success)
    {
        LOG_INF("[Aliro] Reader configuration, users and credentials cleared");
    }
    else
    {
        LOG_ERR("[Aliro] Cleanup incomplete");
    }
}

void OnAliroFabricRemoved(EndpointId endpointId, FabricIndex fabricIndex)
{
    if (endpointId != kExampleEndpointId)
    {
        return;
    }

    const auto fabricCount = Server::GetInstance().GetFabricTable().FabricCount();

    LOG_INF("[Aliro] Fabric removed=%u, remaining=%u", static_cast<unsigned>(fabricIndex), static_cast<unsigned>(fabricCount));

    if (fabricCount == 0)
    {
        LogErrorOnFailure(PlatformMgr().ScheduleWork(ClearAliroStateAfterLastFabric, 0));
    }
}

constexpr atomic_val_t kNoPendingAliroAction = -1;
atomic_t sPendingAliroState                  = kNoPendingAliroAction;

void ApplyAliroLockState(intptr_t argument)
{
    if (Server::GetInstance().GetFabricTable().FabricCount() == 0)
    {
        LOG_WRN("[Aliro] Dropping pending action: no Matter fabrics");
        atomic_set(&sPendingAliroState, kNoPendingAliroAction);
        return;
    }

    const auto state = static_cast<telink_aliro_lock_state>(argument);
    LockManager::Action_t action;

    switch (state)
    {
    case TELINK_ALIRO_LOCK_STATE_SECURED:
        action = LockManager::LOCK_ACTION;
        break;
    case TELINK_ALIRO_LOCK_STATE_UNSECURED:
        action = LockManager::UNLOCK_ACTION;
        break;
    default:
        LOG_ERR("Invalid scheduled Aliro lock state: %u", static_cast<unsigned>(state));
        atomic_set(&sPendingAliroState, kNoPendingAliroAction);
        return;
    }

    LOG_INF("Applying authenticated Aliro action on Matter thread: %s",
            state == TELINK_ALIRO_LOCK_STATE_SECURED ? "SECURED" : "UNSECURED");

    if (!LockMgr().LockAction(AppEvent::kEventType_DeviceAction, action, LockManager::OperationSource::kAliro, kExampleEndpointId))
    {
        LOG_ERR("Aliro lock action failed");
    }

    atomic_set(&sPendingAliroState, kNoPendingAliroAction);
}

#if CONFIG_ALIRO_TRANSPORT_BLE

uint8_t sAliroServiceData[26];
constexpr uint8_t kAliroAdvertisingFlags[] = { BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR };

#if CONFIG_BT_EXT_ADV

struct bt_le_ext_adv * sAliroExtAdvertising;

#else

const bt_data kAliroAdvertisingData[] = {
    BT_DATA(BT_DATA_FLAGS, kAliroAdvertisingFlags, sizeof(kAliroAdvertisingFlags)),
    BT_DATA(BT_DATA_SVC_DATA16, sAliroServiceData, sizeof(sAliroServiceData)),
};

const bt_data kAliroScanResponseData[] = {
    BT_DATA(BT_DATA_UUID16_SOME, sAliroServiceData, 2),
    BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

static_assert(4 + 2 + sizeof(CONFIG_BT_DEVICE_NAME) - 1 <= 31, "Aliro scan response exceeds the 31-byte limit");

BLEAdvertisingArbiter::Request sAliroAdvertisingRequest = {};

#endif

int StartAliroAdvertising(uint8_t identity, const uint8_t * serviceData, size_t size)
{
    if (serviceData == nullptr || size != sizeof(sAliroServiceData))
    {
        return -EINVAL;
    }

    memcpy(sAliroServiceData, serviceData, size);

#if CONFIG_BT_EXT_ADV

    const bt_data advertisingData[] = {
        BT_DATA(BT_DATA_FLAGS, kAliroAdvertisingFlags, sizeof(kAliroAdvertisingFlags)),
        BT_DATA(BT_DATA_SVC_DATA16, sAliroServiceData, sizeof(sAliroServiceData)),
        BT_DATA(BT_DATA_UUID16_SOME, sAliroServiceData, 2),
        BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
    };

    bt_le_adv_param advertisingParameters = {};

    advertisingParameters.id           = identity;
    advertisingParameters.sid          = 0;
    advertisingParameters.options      = BT_LE_ADV_OPT_CONN | BT_LE_ADV_OPT_USE_IDENTITY | BT_LE_ADV_OPT_EXT_ADV;
    advertisingParameters.interval_min = BT_GAP_ADV_FAST_INT_MIN_2;
    advertisingParameters.interval_max = BT_GAP_ADV_FAST_INT_MAX_2;

    int err = bt_le_ext_adv_create(&advertisingParameters, nullptr, &sAliroExtAdvertising);
    if (err != 0)
    {
        return err;
    }

    err = bt_le_ext_adv_set_data(sAliroExtAdvertising, advertisingData, ARRAY_SIZE(advertisingData), nullptr, 0);
    if (err != 0)
    {
        (void) bt_le_ext_adv_delete(sAliroExtAdvertising);
        sAliroExtAdvertising = nullptr;
        return err;
    }

    bt_le_ext_adv_start_param startParameters = {};

    err = bt_le_ext_adv_start(sAliroExtAdvertising, &startParameters);
    if (err != 0)
    {
        (void) bt_le_ext_adv_delete(sAliroExtAdvertising);
        sAliroExtAdvertising = nullptr;
        return err;
    }

    LOG_INF("Aliro BLE advertising started");

    return 0;

#else

    sAliroAdvertisingRequest.priority         = UINT8_MAX;
    sAliroAdvertisingRequest.options          = BT_LE_ADV_OPT_CONN | BT_LE_ADV_OPT_USE_IDENTITY;
    sAliroAdvertisingRequest.minInterval      = BT_GAP_ADV_FAST_INT_MIN_2;
    sAliroAdvertisingRequest.maxInterval      = BT_GAP_ADV_FAST_INT_MAX_2;
    sAliroAdvertisingRequest.advertisingData  = Span<const bt_data>(kAliroAdvertisingData);
    sAliroAdvertisingRequest.scanResponseData = Span<const bt_data>(kAliroScanResponseData);
    sAliroAdvertisingRequest.identity         = identity;
    sAliroAdvertisingRequest.useIdentity      = true;
    sAliroAdvertisingRequest.onStarted        = [](int result) {
        if (result == 0)
        {
            LOG_INF("Aliro BLE advertising started");
        }
        else if (result != -ENOMEM)
        {
            LOG_ERR("Aliro BLE advertising request failed: %d", result);
        }
    };

    CHIP_ERROR err = BLEAdvertisingArbiter::InsertRequest(sAliroAdvertisingRequest);

    if (err == CHIP_NO_ERROR || err == System::MapErrorZephyr(-ENOMEM))
    {
        return 0;
    }

    BLEAdvertisingArbiter::CancelRequest(sAliroAdvertisingRequest);

    return -EIO;

#endif
}

int StopAliroAdvertising()
{
#if CONFIG_BT_EXT_ADV

    if (sAliroExtAdvertising == nullptr)
    {
        return 0;
    }

    int err = bt_le_ext_adv_stop(sAliroExtAdvertising);
    if (err != 0)
    {
        return err;
    }

    err = bt_le_ext_adv_delete(sAliroExtAdvertising);
    if (err != 0)
    {
        return err;
    }

    sAliroExtAdvertising = nullptr;

    return 0;

#else
    LOG_INF("Aliro adv request cancellation");
    BLEAdvertisingArbiter::CancelRequest(sAliroAdvertisingRequest);

    return 0;
#endif
}

#endif /* CONFIG_ALIRO_TRANSPORT_BLE */

} // namespace

CHIP_ERROR AppTask::Init(void)
{
    SetExampleButtonCallbacks(LockActionEventHandler);
    ReturnErrorOnFailure(InitCommonParts());

    chip::app::DataModel::Nullable<chip::app::Clusters::DoorLock::DlLockState> state;
    chip::EndpointId endpointId{ kExampleEndpointId };

    chip::DeviceLayer::PlatformMgr().LockChipStack();
    chip::app::Clusters::DoorLock::Attributes::LockState::Get(endpointId, state);

    auto status = Attributes::FeatureMap::Set(endpointId, kAliroLockFeatureMap);
    if (status != Protocols::InteractionModel::Status::Success)
    {
        LOG_ERR("Failed to update FeatureMap: 0x%02x", to_underlying(status));
    }

    chip::DeviceLayer::PlatformMgr().UnlockChipStack();

    CHIP_ERROR err = LockMgr().Init(state, LockStateChanged);

    if (err != CHIP_NO_ERROR)
    {
        LOG_ERR("LockMgr().Init() failed");
        return err;
    }

    LedManager::getInstance().setLed(LedManager::EAppLed_App0, LockMgr().IsLocked());

    ReturnErrorOnFailure(DoorLockServer::Instance().SetDelegate(kExampleEndpointId, &AliroDelegate::GetInstance()));

    telink_aliro_callbacks aliroCallbacks = {};
    aliroCallbacks.get_lock_state         = GetAliroLockState;
    aliroCallbacks.request_lock_state     = RequestAliroLockState;
    aliroCallbacks.authorize_endpoint     = AuthorizeAliroEndpoint;

    if (telink_aliro_init(&aliroCallbacks) != 0)
    {
        LOG_ERR("Aliro reader initialization failed");
        return CHIP_ERROR_INTERNAL;
    }

#if CONFIG_ALIRO_TRANSPORT_BLE
    const telink_aliro_ble_advertising_callbacks advertisingCallbacks = { StartAliroAdvertising, StopAliroAdvertising };

    if (telink_aliro_ble_init(&advertisingCallbacks) != 0)
    {
        return CHIP_ERROR_INTERNAL;
    }
#endif

    ReturnErrorOnFailure(LockMgr().RestoreUsers());
    ReturnErrorOnFailure(AliroDelegate::GetInstance().RestoreAliroState());
    ReturnErrorOnFailure(AliroDelegate::GetInstance().StartAliroTransports());

    DoorLockServer::Instance().SetOnFabricRemovedCustomCallback(OnAliroFabricRemoved);

#if CONFIG_CHIP_OTA_REQUESTOR
    ReturnErrorOnFailure(PlatformMgr().AddEventHandler(OnOtaStateChanged, 0));
#endif

    return CHIP_NO_ERROR;
}

int AppTask::GetAliroLockState(enum telink_aliro_lock_state * state, void * context)
{
    (void) context;

    if (state == nullptr)
    {
        return -EINVAL;
    }

    const atomic_val_t pending = atomic_get(&sPendingAliroState);
    if (pending != kNoPendingAliroAction)
    {
        *state = static_cast<telink_aliro_lock_state>(pending);
        return 0;
    }

    switch (LockMgr().getLockState())
    {
    case LockManager::kState_LockCompleted:
        *state = TELINK_ALIRO_LOCK_STATE_SECURED;
        break;
    case LockManager::kState_UnlockCompleted:
        *state = TELINK_ALIRO_LOCK_STATE_UNSECURED;
        break;
    case LockManager::kState_LockInitiated:
        *state = TELINK_ALIRO_LOCK_STATE_BUSY_SECURED;
        break;
    case LockManager::kState_UnlockInitiated:
        *state = TELINK_ALIRO_LOCK_STATE_BUSY_UNSECURED;
        break;
    default:
        *state = TELINK_ALIRO_LOCK_STATE_JAMMED;
        break;
    }

    return 0;
}

int AppTask::RequestAliroLockState(enum telink_aliro_lock_state state, void * context)
{
    (void) context;

    if (state != TELINK_ALIRO_LOCK_STATE_SECURED && state != TELINK_ALIRO_LOCK_STATE_UNSECURED)
    {
        return -ENOTSUP;
    }

    const atomic_val_t busy =
        state == TELINK_ALIRO_LOCK_STATE_SECURED ? TELINK_ALIRO_LOCK_STATE_BUSY_SECURED : TELINK_ALIRO_LOCK_STATE_BUSY_UNSECURED;
    if (!atomic_cas(&sPendingAliroState, kNoPendingAliroAction, busy))
    {
        return -EBUSY;
    }

    const CHIP_ERROR err = chip::DeviceLayer::PlatformMgr().ScheduleWork(ApplyAliroLockState, static_cast<intptr_t>(state));
    if (err != CHIP_NO_ERROR)
    {
        LOG_ERR("Failed to schedule Aliro lock action: %" CHIP_ERROR_FORMAT, err.Format());
        atomic_set(&sPendingAliroState, kNoPendingAliroAction);
        return -ENOBUFS;
    }

    return 0;
}

int AppTask::AuthorizeAliroEndpoint(const uint8_t * publicKey, size_t publicKeySize, void * context)
{
    (void) context;

    if (publicKey == nullptr)
    {
        return -EINVAL;
    }

    chip::DeviceLayer::PlatformMgr().LockChipStack();
    const bool authorized = LockMgr().ValidateAliroEndpointKey(chip::ByteSpan(publicKey, publicKeySize));
    chip::DeviceLayer::PlatformMgr().UnlockChipStack();

    ChipLogProgress(Zcl, "[Aliro] Authenticated endpoint %s", authorized ? "accepted" : "rejected");

    return authorized ? 0 : -EACCES;
}

void AppTask::AliroLockActionEventHandler(AppEvent * event)
{
    if (event == nullptr)
    {
        return;
    }

    ApplyAliroLockState(event->DeviceEvent.Action);
}

void AppTask::LockActionEventHandler(AppEvent * aEvent)
{
    (void) aEvent;

    CHIP_ERROR err = PlatformMgr().ScheduleWork(
        [](intptr_t) {
            switch (LockMgr().getLockState())
            {
            case LockManager::kState_NotFulyLocked:
            case LockManager::kState_LockCompleted:
                LockMgr().LockAction(AppEvent::kEventType_DeviceAction, LockManager::UNLOCK_ACTION,
                                     LockManager::OperationSource::kButton, kExampleEndpointId);
                break;
            case LockManager::kState_UnlockCompleted:
                LockMgr().LockAction(AppEvent::kEventType_DeviceAction, LockManager::LOCK_ACTION,
                                     LockManager::OperationSource::kButton, kExampleEndpointId);
                break;
            default:
                LOG_INF("Lock is in intermediate state, ignoring button");
                break;
            }
        },
        0);

    if (err != CHIP_NO_ERROR)
    {
        LOG_ERR("Failed to schedule button lock action: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

void AppTask::LockStateChanged(LockManager::State_t state)
{
    switch (state)
    {
    case LockManager::State_t::kState_LockInitiated:
        LOG_INF("Callback: Lock action initiated");
        LedManager::getInstance().setLed(LedManager::EAppLed_App0, 50, 50);
        break;
    case LockManager::State_t::kState_LockCompleted:
        LOG_INF("Callback: Lock action completed");
        LedManager::getInstance().setLed(LedManager::EAppLed_App0, true);
        break;
    case LockManager::State_t::kState_UnlockInitiated:
        LOG_INF("Callback: Unlock action initiated");
        LedManager::getInstance().setLed(LedManager::EAppLed_App0, 50, 50);
        break;
    case LockManager::State_t::kState_UnlockCompleted:
        LOG_INF("Callback: Unlock action completed");
        LedManager::getInstance().setLed(LedManager::EAppLed_App0, false);
        break;
    case LockManager::State_t::kState_NotFulyLocked:
        LOG_INF("Callback: Lock not fully locked. Unexpected state");
        LedManager::getInstance().setLed(LedManager::EAppLed_App0, 10, 90);
        break;
    }
}

void AppTask::LockJammedEventHandler(void)
{
    AppEvent event;

    event.Type               = AppEvent::kEventType_Button;
    event.ButtonEvent.Action = kButtonPushEvent;
    event.Handler            = LockJammedActionHandler;
    GetAppTask().PostEvent(&event);
}

void AppTask::LockJammedActionHandler(AppEvent * aEvent)
{
    LOG_INF("Sending a lock jammed event");

    /* Generating Door Lock Jammed event */
    DoorLockServer::Instance().SendLockAlarmEvent(kExampleEndpointId, AlarmCodeEnum::kLockJammed);
}

void AppTask::LinkButtons(ButtonManager & buttonManager)
{
    buttonManager.addCallback(FactoryResetButtonEventHandler, 0, true);
    buttonManager.addCallback(ExampleActionButtonEventHandler, 1, true);
    buttonManager.addCallback(LockJammedEventHandler, 2, true);
}

void AppTask::LinkLeds(LedManager & ledManager)
{
#if CONFIG_CHIP_ENABLE_APPLICATION_STATUS_LED
    ledManager.linkLed(LedManager::EAppLed_Status, 0);
    ledManager.linkLed(LedManager::EAppLed_App0, 1);
#else
    ledManager.linkLed(LedManager::EAppLed_App0, 0);
#endif // CONFIG_CHIP_ENABLE_APPLICATION_STATUS_LED
}
