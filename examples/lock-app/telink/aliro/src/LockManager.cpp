/*
 *
 *    Copyright (c) 2023-2026 Project CHIP Authors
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

#include <LockManager.h>

#include <AliroDelegate.h>
#include <AliroStorage.h>
#include <AppTask.h>
#include <app/clusters/door-lock-server/door-lock-server.h>
#include <cstdio>
#include <cstring>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/SystemClock.h>

LOG_MODULE_DECLARE(app, CONFIG_CHIP_APP_LOG_LEVEL);

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::DoorLock;

LockManager LockManager::sLock;

namespace {

struct PersistedUserCredential
{
    uint16_t index;
    uint8_t type;
};

struct PersistedUser
{
    uint32_t version;
    uint32_t uniqueId;
    uint16_t credentialCount;
    uint8_t status;
    uint8_t type;
    uint8_t credentialRule;
    uint8_t createdBy;
    uint8_t lastModifiedBy;
    char name[DOOR_LOCK_MAX_USER_NAME_SIZE + 1];
    PersistedUserCredential credentials[APP_MAX_CREDENTIALS_PER_USER];
};

void UserStorageKey(char * key, size_t size, uint16_t index)
{
    snprintf(key, size, "aliro/user/%u", static_cast<unsigned>(index));
}

} // namespace

CHIP_ERROR LockManager::Init(DataModel::Nullable<DlLockState> state, StateChangeCallback callback)
{
    mStateChangeCallback = callback;
    mState               = !state.IsNull() && state.Value() == DlLockState::kLocked ? kState_LockCompleted : kState_UnlockCompleted;

    return CHIP_NO_ERROR;
}

CHIP_ERROR LockManager::RestoreUsers()
{
    for (uint16_t index = 1; index <= APP_MAX_USERS; ++index)
    {
        char key[24];
        UserStorageKey(key, sizeof(key), index);

        PersistedUser record = {};
        CHIP_ERROR err       = AliroStorage::Load(key, &record, sizeof(record));
        if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
        {
            continue;
        }
        ReturnErrorOnFailure(err);

        VerifyOrReturnError(
            record.version == AliroStorage::kRecordVersion && record.status != to_underlying(UserStatusEnum::kAvailable) &&
                record.credentialCount <= APP_MAX_CREDENTIALS_PER_USER && memchr(record.name, '\0', sizeof(record.name)) != nullptr,
            CHIP_ERROR_INVALID_ARGUMENT);

        UserSlot & slot       = mUsers[index - 1];
        const size_t nameSize = strlen(record.name);
        VerifyOrReturnError(nameSize < sizeof(slot.name), CHIP_ERROR_INVALID_ARGUMENT);
        memcpy(slot.name, record.name, nameSize + 1);
        slot.credentialCount = record.credentialCount;
        slot.uniqueId        = record.uniqueId;
        slot.status          = static_cast<UserStatusEnum>(record.status);
        slot.type            = static_cast<UserTypeEnum>(record.type);
        slot.credentialRule  = static_cast<CredentialRuleEnum>(record.credentialRule);
        slot.createdBy       = static_cast<FabricIndex>(record.createdBy);
        slot.lastModifiedBy  = static_cast<FabricIndex>(record.lastModifiedBy);

        for (size_t i = 0; i < record.credentialCount; ++i)
        {
            slot.credentials[i].credentialType  = static_cast<CredentialTypeEnum>(record.credentials[i].type);
            slot.credentials[i].credentialIndex = record.credentials[i].index;
        }
    }

    return CHIP_NO_ERROR;
}

bool LockManager::LockAction(int32_t appSource, Action_t action, OperationSource source, EndpointId endpointId)
{
    (void) appSource;
    return StartAction(action, source, endpointId, DataModel::NullNullable, DataModel::NullNullable);
}

bool LockManager::LockAction(int32_t appSource, Action_t action, OperationSource source, EndpointId endpointId,
                             OperationErrorEnum & err, const DataModel::Nullable<FabricIndex> & fabricIdx,
                             const DataModel::Nullable<NodeId> & nodeId, const Optional<ByteSpan> & pinCode)
{
    (void) appSource;
    (void) pinCode;
    err = OperationErrorEnum::kUnspecified;
    return StartAction(action, source, endpointId, fabricIdx, nodeId);
}

bool LockManager::StartAction(Action_t action, OperationSource source, EndpointId endpointId,
                              const DataModel::Nullable<FabricIndex> & fabricIdx, const DataModel::Nullable<NodeId> & nodeId)
{
    switch (action)
    {
    case LOCK_ACTION:
        if (mState == kState_LockCompleted)
        {
            return true;
        }
        mState = kState_LockInitiated;
        break;
    case UNLOCK_ACTION:
        if (mState == kState_UnlockCompleted)
        {
            return true;
        }
        mState = kState_UnlockInitiated;
        break;
    default:
        return false;
    }

    mActiveAction = { source, endpointId, fabricIdx, nodeId };

    if (mStateChangeCallback != nullptr)
    {
        mStateChangeCallback(mState);
    }
    // All callers that manipulate the Matter Door Lock state are dispatched to
    // the Matter event loop. Complete the simulated actuator operation there as
    // well; the former Zephyr timer -> AppEvent path crossed back to the main
    // thread and invoked a reference-taking handler through an incompatible
    // function-pointer type.
    DeviceLayer::SystemLayer().CancelTimer(ActuatorTimerEventHandler, this);
    CHIP_ERROR timerError = DeviceLayer::SystemLayer().StartTimer(
        System::Clock::Milliseconds32(LOCK_MANAGER_ACTUATOR_MOVEMENT_TIME_MS), ActuatorTimerEventHandler, this);
    if (timerError != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Failed to start lock actuator completion timer: %" CHIP_ERROR_FORMAT, timerError.Format());
        mState = kState_NotFulyLocked;
        if (mStateChangeCallback != nullptr)
        {
            mStateChangeCallback(mState);
        }
        return false;
    }
    return true;
}

void LockManager::ActuatorTimerEventHandler(System::Layer * layer, void * context)
{
    (void) layer;

    auto * lock = static_cast<LockManager *>(context);
    if (lock == nullptr)
    {
        return;
    }

    DlLockState target;
    State_t completedState;

    if (lock->mState == kState_LockInitiated)
    {
        target         = DlLockState::kLocked;
        completedState = kState_LockCompleted;
    }
    else if (lock->mState == kState_UnlockInitiated)
    {
        target         = DlLockState::kUnlocked;
        completedState = kState_UnlockCompleted;
    }
    else
    {
        return;
    }

    const auto active = lock->mActiveAction;

    if (!DoorLockServer::Instance().SetLockState(active.endpointId, target, active.source, DataModel::NullNullable,
                                                 DataModel::NullNullable, active.fabricIdx, active.nodeId))
    {
        ChipLogError(AppServer, "Failed to publish completed lock state");
        lock->mState = kState_NotFulyLocked;
    }
    else
    {
        lock->mState = completedState;
    }

    if (lock->mStateChangeCallback != nullptr)
    {
        lock->mStateChangeCallback(lock->mState);
    }
}

bool LockManager::GetUser(EndpointId endpointId, uint16_t userIndex, EmberAfPluginDoorLockUserInfo & user)
{
    (void) endpointId;
    if (userIndex == 0 || userIndex > APP_MAX_USERS)
    {
        return false;
    }

    const UserSlot & slot = mUsers[userIndex - 1];
    user.userStatus       = slot.status;
    if (slot.status == UserStatusEnum::kAvailable)
    {
        return true;
    }

    user.userName           = CharSpan(slot.name, strlen(slot.name));
    user.credentials        = Span<const CredentialStruct>(slot.credentials, slot.credentialCount);
    user.userUniqueId       = slot.uniqueId;
    user.userType           = slot.type;
    user.credentialRule     = slot.credentialRule;
    user.creationSource     = DlAssetSource::kMatterIM;
    user.createdBy          = slot.createdBy;
    user.modificationSource = DlAssetSource::kMatterIM;
    user.lastModifiedBy     = slot.lastModifiedBy;
    return true;
}

bool LockManager::SetUser(EndpointId endpointId, uint16_t userIndex, FabricIndex creator, FabricIndex modifier,
                          const CharSpan & userName, uint32_t uniqueId, UserStatusEnum userStatus, UserTypeEnum userType,
                          CredentialRuleEnum credentialRule, const CredentialStruct * credentials, size_t totalCredentials)
{
    (void) endpointId;
    if (userIndex == 0 || userIndex > APP_MAX_USERS || userName.size() > DOOR_LOCK_MAX_USER_NAME_SIZE ||
        userName.size() >= DOOR_LOCK_USER_NAME_BUFFER_SIZE || totalCredentials > APP_MAX_CREDENTIALS_PER_USER ||
        (totalCredentials != 0 && credentials == nullptr))
    {
        return false;
    }

    char key[24];
    UserStorageKey(key, sizeof(key), userIndex);

    UserSlot & slot = mUsers[userIndex - 1];
    if (userStatus == UserStatusEnum::kAvailable)
    {
        CHIP_ERROR err = AliroStorage::Remove(key);
        VerifyOrReturnValue(err == CHIP_NO_ERROR, false,
                            ChipLogError(Zcl, "Failed to delete Door Lock user: %" CHIP_ERROR_FORMAT, err.Format()));
        slot = UserSlot{};
        return true;
    }

    PersistedUser record   = {};
    record.version         = AliroStorage::kRecordVersion;
    record.uniqueId        = uniqueId;
    record.credentialCount = static_cast<uint16_t>(totalCredentials);
    record.status          = to_underlying(userStatus);
    record.type            = to_underlying(userType);
    record.credentialRule  = to_underlying(credentialRule);
    record.createdBy       = creator;
    record.lastModifiedBy  = modifier;
    if (!userName.empty())
    {
        memcpy(record.name, userName.data(), userName.size());
    }
    record.name[userName.size()] = '\0';

    for (size_t i = 0; i < totalCredentials; ++i)
    {
        record.credentials[i].type  = to_underlying(credentials[i].credentialType);
        record.credentials[i].index = credentials[i].credentialIndex;
    }

    CHIP_ERROR err = AliroStorage::Save(key, &record, sizeof(record));
    VerifyOrReturnValue(err == CHIP_NO_ERROR, false,
                        ChipLogError(Zcl, "Failed to save Door Lock user: %" CHIP_ERROR_FORMAT, err.Format()));

    slot = UserSlot{};
    memcpy(slot.name, record.name, userName.size() + 1);

    for (size_t i = 0; i < totalCredentials; ++i)
    {
        slot.credentials[i].credentialType  = static_cast<CredentialTypeEnum>(record.credentials[i].type);
        slot.credentials[i].credentialIndex = record.credentials[i].index;
    }

    slot.credentialCount = totalCredentials;
    slot.uniqueId        = uniqueId;
    slot.status          = userStatus;
    slot.type            = userType;
    slot.credentialRule  = credentialRule;
    slot.createdBy       = creator;
    slot.lastModifiedBy  = modifier;
    CHIP_ERROR startErr  = AliroDelegate::GetInstance().StartAliroTransports();
    if (startErr != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Door Lock user saved, Aliro transport start failed: %" CHIP_ERROR_FORMAT, startErr.Format());
    }

    return true;
}

bool LockManager::GetCredential(EndpointId endpointId, uint16_t credentialIndex, CredentialTypeEnum credentialType,
                                EmberAfPluginDoorLockCredentialInfo & credential)
{
    (void) endpointId;
    if (AliroDelegate::IsAliroCredentialType(credentialType))
    {
        return AliroDelegate::GetInstance().GetCredential(credentialIndex, credentialType, credential);
    }

    if (credentialType == CredentialTypeEnum::kProgrammingPIN && credentialIndex == 0)
    {
        credential.status = DlCredentialStatus::kAvailable;
        return true;
    }

    if (credentialType != CredentialTypeEnum::kPin || credentialIndex == 0 || credentialIndex > APP_MAX_PIN_CREDENTIALS)
    {
        return false;
    }

    const PinCredentialSlot & slot = mPinCredentials[credentialIndex - 1];
    credential.status              = slot.status;
    if (slot.status == DlCredentialStatus::kAvailable)
    {
        return true;
    }

    credential.credentialType     = CredentialTypeEnum::kPin;
    credential.credentialData     = ByteSpan(slot.data, slot.dataSize);
    credential.creationSource     = DlAssetSource::kMatterIM;
    credential.createdBy          = slot.createdBy;
    credential.modificationSource = DlAssetSource::kMatterIM;
    credential.lastModifiedBy     = slot.lastModifiedBy;
    return true;
}

bool LockManager::SetCredential(EndpointId endpointId, uint16_t credentialIndex, FabricIndex creator, FabricIndex modifier,
                                DlCredentialStatus credentialStatus, CredentialTypeEnum credentialType,
                                const ByteSpan & credentialData)
{
    (void) endpointId;
    if (AliroDelegate::IsAliroCredentialType(credentialType))
    {
        return AliroDelegate::GetInstance().SetCredential(credentialIndex, creator, modifier, credentialStatus, credentialType,
                                                          credentialData);
    }

    if (credentialType != CredentialTypeEnum::kPin || credentialIndex == 0 || credentialIndex > APP_MAX_PIN_CREDENTIALS ||
        credentialData.size() > sizeof(mPinCredentials[0].data))
    {
        return false;
    }

    PinCredentialSlot & slot = mPinCredentials[credentialIndex - 1];
    if (credentialStatus == DlCredentialStatus::kAvailable)
    {
        slot = PinCredentialSlot{};
        return true;
    }

    slot.status         = credentialStatus;
    slot.createdBy      = creator;
    slot.lastModifiedBy = modifier;
    slot.dataSize       = credentialData.size();
    memcpy(slot.data, credentialData.data(), credentialData.size());
    return true;
}

bool LockManager::ValidateAliroEndpointKey(const ByteSpan & key) const
{
    CredentialTypeEnum credentialType;
    uint16_t credentialIndex;

    VerifyOrReturnValue(AliroDelegate::GetInstance().FindEndpointKey(key, credentialType, credentialIndex), false);

    for (const auto & user : mUsers)
    {
        if (user.status != UserStatusEnum::kOccupiedEnabled)
        {
            continue;
        }

        for (size_t i = 0; i < user.credentialCount; ++i)
        {
            if (user.credentials[i].credentialType == credentialType && user.credentials[i].credentialIndex == credentialIndex)
            {
                return true;
            }
        }
    }

    return false;
}

bool LockManager::HasAliroAuthorizedEndpoint() const
{
    for (const auto & user : mUsers)
    {
        if (user.status != UserStatusEnum::kOccupiedEnabled)
        {
            continue;
        }

        for (size_t i = 0; i < user.credentialCount; ++i)
        {
            if (AliroDelegate::GetInstance().HasEndpointKey(user.credentials[i].credentialType,
                                                            user.credentials[i].credentialIndex))
            {
                return true;
            }
        }
    }

    return false;
}
