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

#include "camera-device-interface.h"
#include "camera-device.h"
#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/data-model/Decode.h>
#include <app/data-model/Encode.h>
#include <lib/core/TLV.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/KeyValueStoreManager.h>
#include <zone-manager.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ZoneManagement;
using namespace chip::app::Clusters::ZoneManagement::Attributes;
using chip::DeviceLayer::PersistedStorage::KeyValueStoreMgr;
using chip::Protocols::InteractionModel::Status;

namespace {

constexpr size_t kMaxZonesSerializedSize    = 4096;
constexpr size_t kMaxTriggersSerializedSize = 1024;

StorageKeyName ZonesStorageKey(EndpointId endpointId)
{
    return StorageKeyName::Formatted("cam/zm/%x/zones", endpointId);
}

StorageKeyName TriggersStorageKey(EndpointId endpointId)
{
    return StorageKeyName::Formatted("cam/zm/%x/trigs", endpointId);
}

} // namespace

EndpointId ZoneManager::GetEndpointId() const
{
    auto * server = GetZoneMgmtServer();
    if (server != nullptr && !server->GetPaths().empty())
    {
        return server->GetPaths()[0].mEndpointId;
    }
    return kInvalidEndpointId;
}

CHIP_ERROR ZoneManager::SaveZones() const
{
    const EndpointId endpointId = GetEndpointId();
    VerifyOrReturnError(endpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);

    const StorageKeyName key = ZonesStorageKey(endpointId);
    if (mTwoDCartZones.empty())
    {
        CHIP_ERROR err = KeyValueStoreMgr().Delete(key.KeyName());
        return (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND) ? CHIP_NO_ERROR : err;
    }

    uint8_t buffer[kMaxZonesSerializedSize];
    TLV::TLVWriter writer;
    writer.Init(buffer);

    TLV::TLVType arrayType;
    ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType));

    for (const auto & storedZone : mTwoDCartZones)
    {
        ZoneInformationStorage zoneInfo;
        zoneInfo.Set(storedZone.zoneId, ZoneTypeEnum::kTwoDCARTZone, ZoneSourceEnum::kUser, MakeOptional(storedZone.zone),
                     storedZone.nodeId, storedZone.endpointId);
        ReturnErrorOnFailure(DataModel::Encode(writer, TLV::AnonymousTag(), zoneInfo));
    }

    ReturnErrorOnFailure(writer.EndContainer(arrayType));
    ReturnErrorOnFailure(writer.Finalize());

    return KeyValueStoreMgr().Put(key.KeyName(), buffer, writer.GetLengthWritten());
}

CHIP_ERROR ZoneManager::SaveTriggers() const
{
    const EndpointId endpointId = GetEndpointId();
    VerifyOrReturnError(endpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);

    const StorageKeyName key = TriggersStorageKey(endpointId);
    if (mTriggers.empty())
    {
        CHIP_ERROR err = KeyValueStoreMgr().Delete(key.KeyName());
        return (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND) ? CHIP_NO_ERROR : err;
    }

    uint8_t buffer[kMaxTriggersSerializedSize];
    TLV::TLVWriter writer;
    writer.Init(buffer);

    TLV::TLVType arrayType;
    ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType));

    for (const auto & trigger : mTriggers)
    {
        ReturnErrorOnFailure(DataModel::Encode(writer, TLV::AnonymousTag(), trigger));
    }

    ReturnErrorOnFailure(writer.EndContainer(arrayType));
    ReturnErrorOnFailure(writer.Finalize());

    return KeyValueStoreMgr().Put(key.KeyName(), buffer, writer.GetLengthWritten());
}

void ZoneManager::SetCameraDevice(CameraDeviceInterface * aCameraDevice)
{
    mCameraDevice = aCameraDevice;
}

Protocols::InteractionModel::Status ZoneManager::CreateTwoDCartesianZone(const TwoDCartesianZoneStorage & zone,
                                                                         uint16_t & outZoneID)
{
    return CreateTwoDCartesianZone(zone, NullOptional, NullOptional, outZoneID);
}

Protocols::InteractionModel::Status ZoneManager::CreateTwoDCartesianZone(const TwoDCartesianZoneStorage & zone,
                                                                         const Optional<NodeId> & nodeId,
                                                                         const Optional<EndpointId> & endpointId,
                                                                         uint16_t & outZoneID)
{
    const uint16_t candidateZoneId = GetNewZoneId();
    if (zone.use == ZoneUseEnum::kPrivacy)
    {
        if (mCameraDevice == nullptr ||
            mCameraDevice->GetCameraHALInterface().SetPrivacyZone(candidateZoneId, zone) != CameraError::SUCCESS)
        {
            return Status::Failure;
        }
    }

    TwoDCartZone twoDCartZone;
    outZoneID               = candidateZoneId;
    twoDCartZone.zoneId     = outZoneID;
    twoDCartZone.zone       = zone;
    twoDCartZone.nodeId     = nodeId;
    twoDCartZone.endpointId = endpointId;

    mTwoDCartZones.push_back(twoDCartZone);

    CHIP_ERROR err = SaveZones();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to persist created zone %u: %" CHIP_ERROR_FORMAT, outZoneID, err.Format());
        mTwoDCartZones.pop_back();
        if (zone.use == ZoneUseEnum::kPrivacy && mCameraDevice != nullptr)
        {
            TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().RemovePrivacyZone(outZoneID);
        }
        return Status::Failure;
    }

    return Status::Success;
}

Protocols::InteractionModel::Status ZoneManager::UpdateTwoDCartesianZone(uint16_t zoneID, const TwoDCartesianZoneStorage & zone)
{
    return UpdateTwoDCartesianZone(zoneID, zone, NullOptional, NullOptional);
}

Protocols::InteractionModel::Status ZoneManager::UpdateTwoDCartesianZone(uint16_t zoneID, const TwoDCartesianZoneStorage & zone,
                                                                         const Optional<NodeId> & nodeId,
                                                                         const Optional<EndpointId> & endpointId)
{
    // Find an iterator to the item with the matching ID
    auto it = std::find_if(mTwoDCartZones.begin(), mTwoDCartZones.end(),
                           [zoneID](const TwoDCartZone & zone) { return zone.zoneId == zoneID; });

    // If an item with the zoneID was found
    if (it != mTwoDCartZones.end())
    {
        if (zone.use == ZoneUseEnum::kPrivacy)
        {
            if (mCameraDevice == nullptr ||
                mCameraDevice->GetCameraHALInterface().SetPrivacyZone(zoneID, zone) != CameraError::SUCCESS)
            {
                return Status::Failure;
            }
        }
        else if (it->zone.use == ZoneUseEnum::kPrivacy)
        {
            if (mCameraDevice == nullptr ||
                mCameraDevice->GetCameraHALInterface().RemovePrivacyZone(zoneID) != CameraError::SUCCESS)
            {
                return Status::Failure;
            }
        }

        const TwoDCartZone previousZone = *it;
        TwoDCartZone twoDCartZone;
        twoDCartZone.zoneId     = zoneID;
        twoDCartZone.zone       = zone;
        twoDCartZone.nodeId     = nodeId;
        twoDCartZone.endpointId = endpointId;
        *it                     = twoDCartZone; // Replace the found item with the newItem

        CHIP_ERROR err = SaveZones();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Failed to persist updated zone %u: %" CHIP_ERROR_FORMAT, zoneID, err.Format());
            *it = previousZone;
            if (mCameraDevice != nullptr)
            {
                if (previousZone.zone.use == ZoneUseEnum::kPrivacy)
                {
                    TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().SetPrivacyZone(zoneID, previousZone.zone);
                }
                else if (zone.use == ZoneUseEnum::kPrivacy)
                {
                    TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().RemovePrivacyZone(zoneID);
                }
            }
            return Status::Failure;
        }

        return Status::Success; // Indicate success
    }

    return Status::NotFound;
}

Protocols::InteractionModel::Status ZoneManager::RemoveZone(uint16_t zoneID)
{
    auto it = std::find_if(mTwoDCartZones.begin(), mTwoDCartZones.end(),
                           [zoneID](const TwoDCartZone & zone) { return zone.zoneId == zoneID; });
    if (it == mTwoDCartZones.end())
    {
        return Status::NotFound;
    }

    if (it->zone.use == ZoneUseEnum::kPrivacy)
    {
        if (mCameraDevice == nullptr || mCameraDevice->GetCameraHALInterface().RemovePrivacyZone(zoneID) != CameraError::SUCCESS)
        {
            return Status::Failure;
        }
    }

    const TwoDCartZone removedZone = *it;
    const size_t removedIndex      = static_cast<size_t>(std::distance(mTwoDCartZones.begin(), it));
    mTwoDCartZones.erase(it);

    CHIP_ERROR err = SaveZones();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to persist removal of zone %u: %" CHIP_ERROR_FORMAT, zoneID, err.Format());
        mTwoDCartZones.insert(mTwoDCartZones.begin() + static_cast<std::ptrdiff_t>(removedIndex), removedZone);
        if (removedZone.zone.use == ZoneUseEnum::kPrivacy && mCameraDevice != nullptr)
        {
            TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().SetPrivacyZone(zoneID, removedZone.zone);
        }
        return Status::Failure;
    }

    return Status::Success;
}

Protocols::InteractionModel::Status ZoneManager::CreateTrigger(const ZoneTriggerControlStruct & zoneTrigger)
{
    if (mCameraDevice == nullptr || mCameraDevice->GetCameraHALInterface().CreateZoneTrigger(zoneTrigger) != CameraError::SUCCESS)
    {
        return Status::Failure;
    }

    mTriggers.push_back(zoneTrigger);
    CHIP_ERROR err = SaveTriggers();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to persist created trigger for zone %u: %" CHIP_ERROR_FORMAT, zoneTrigger.zoneID,
                     err.Format());
        mTriggers.pop_back();
        TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().RemoveZoneTrigger(zoneTrigger.zoneID);
        return Status::Failure;
    }

    return Status::Success;
}

Protocols::InteractionModel::Status ZoneManager::UpdateTrigger(const ZoneTriggerControlStruct & zoneTrigger)
{
    auto it = std::find_if(mTriggers.begin(), mTriggers.end(),
                           [&](const ZoneTriggerControlStruct & t) { return t.zoneID == zoneTrigger.zoneID; });
    if (it == mTriggers.end())
    {
        return Status::NotFound;
    }

    if (mCameraDevice == nullptr || mCameraDevice->GetCameraHALInterface().UpdateZoneTrigger(zoneTrigger) != CameraError::SUCCESS)
    {
        return Status::Failure;
    }

    const ZoneTriggerControlStruct previousTrigger = *it;
    *it                                            = zoneTrigger;
    CHIP_ERROR err                                 = SaveTriggers();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to persist updated trigger for zone %u: %" CHIP_ERROR_FORMAT, zoneTrigger.zoneID,
                     err.Format());
        *it = previousTrigger;
        TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().UpdateZoneTrigger(previousTrigger);
        return Status::Failure;
    }

    return Status::Success;
}

Protocols::InteractionModel::Status ZoneManager::RemoveTrigger(uint16_t zoneID)
{
    auto it = std::find_if(mTriggers.begin(), mTriggers.end(),
                           [zoneID](const ZoneTriggerControlStruct & t) { return t.zoneID == zoneID; });
    if (it == mTriggers.end())
    {
        return Status::NotFound;
    }

    if (mCameraDevice == nullptr || mCameraDevice->GetCameraHALInterface().RemoveZoneTrigger(zoneID) != CameraError::SUCCESS)
    {
        return Status::Failure;
    }

    const ZoneTriggerControlStruct removedTrigger = *it;
    const size_t removedIndex                     = static_cast<size_t>(std::distance(mTriggers.begin(), it));
    mTriggers.erase(it);

    CHIP_ERROR err = SaveTriggers();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to persist removal of trigger for zone %u: %" CHIP_ERROR_FORMAT, zoneID, err.Format());
        mTriggers.insert(mTriggers.begin() + static_cast<std::ptrdiff_t>(removedIndex), removedTrigger);
        TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().CreateZoneTrigger(removedTrigger);
        return Status::Failure;
    }

    return Status::Success;
}

bool ZoneManager::IsValidAnalysisZone(uint16_t zoneId)
{
    // Find an iterator to the item with the matching ID
    auto it = std::find_if(mTwoDCartZones.begin(), mTwoDCartZones.end(),
                           [zoneId](const TwoDCartZone & zone) { return zone.zoneId == zoneId; });

    // If an item with the zoneID was found, ensure it is not a privacy zone
    if (it != mTwoDCartZones.end())
    {
        return (it->zone.use != ZoneUseEnum::kPrivacy);
    }
    return false;
}

CHIP_ERROR ZoneManager::LoadZones(std::vector<ZoneInformationStorage> & aZones)
{
    aZones.clear();
    mTwoDCartZones.clear();
    if (mCameraDevice != nullptr)
    {
        if (mCameraDevice->GetCameraHALInterface().ClearPrivacyZones() != CameraError::SUCCESS)
        {
            return CHIP_ERROR_INTERNAL;
        }
    }

    const EndpointId endpointId = GetEndpointId();
    VerifyOrReturnError(endpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);

    uint8_t buffer[kMaxZonesSerializedSize];
    size_t readBytes = 0;
    CHIP_ERROR err   = KeyValueStoreMgr().Get(ZonesStorageKey(endpointId).KeyName(), buffer, sizeof(buffer), &readBytes);
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(err);

    TLV::TLVReader reader;
    reader.Init(buffer, readBytes);
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Array, TLV::AnonymousTag()));

    TLV::TLVType arrayType;
    ReturnErrorOnFailure(reader.EnterContainer(arrayType));

    while ((err = reader.Next()) == CHIP_NO_ERROR)
    {
        Structs::ZoneInformationStruct::DecodableType decodedZone;
        ReturnErrorOnFailure(DataModel::Decode(reader, decodedZone));

        if (decodedZone.zoneType != ZoneTypeEnum::kTwoDCARTZone || !decodedZone.twoDCartesianZone.HasValue())
        {
            continue;
        }

        const auto & decodedTwoD = decodedZone.twoDCartesianZone.Value();
        std::vector<TwoDCartesianVertexStruct> vertices;
        auto vertexIter = decodedTwoD.vertices.begin();
        while (vertexIter.Next())
        {
            vertices.push_back(vertexIter.GetValue());
        }
        ReturnErrorOnFailure(vertexIter.GetStatus());

        TwoDCartZone storedZone;
        storedZone.zoneId = decodedZone.zoneID;
        storedZone.zone.Set(decodedTwoD.name, decodedTwoD.use, vertices, decodedTwoD.color);
        storedZone.nodeId     = decodedZone.nodeID;
        storedZone.endpointId = decodedZone.endpointID;

        if (storedZone.zone.use == ZoneUseEnum::kPrivacy)
        {
            if (mCameraDevice == nullptr ||
                mCameraDevice->GetCameraHALInterface().SetPrivacyZone(storedZone.zoneId, storedZone.zone) != CameraError::SUCCESS)
            {
                return CHIP_ERROR_INTERNAL;
            }
        }

        mTwoDCartZones.push_back(storedZone);

        ZoneInformationStorage zoneInfo;
        zoneInfo.Set(storedZone.zoneId, ZoneTypeEnum::kTwoDCARTZone, ZoneSourceEnum::kUser, MakeOptional(storedZone.zone),
                     storedZone.nodeId, storedZone.endpointId);
        aZones.push_back(zoneInfo);
    }

    VerifyOrReturnError(err == CHIP_ERROR_END_OF_TLV, err);
    ReturnErrorOnFailure(reader.ExitContainer(arrayType));
    ReturnErrorOnFailure(reader.VerifyEndOfContainer());

    ChipLogProgress(Camera, "Loaded %u persisted zones", static_cast<unsigned int>(mTwoDCartZones.size()));
    return CHIP_NO_ERROR;
}

CHIP_ERROR ZoneManager::LoadTriggers(std::vector<ZoneTriggerControlStruct> & aTriggers)
{
    aTriggers.clear();
    mTriggers.clear();

    const EndpointId endpointId = GetEndpointId();
    VerifyOrReturnError(endpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);

    uint8_t buffer[kMaxTriggersSerializedSize];
    size_t readBytes = 0;
    CHIP_ERROR err   = KeyValueStoreMgr().Get(TriggersStorageKey(endpointId).KeyName(), buffer, sizeof(buffer), &readBytes);
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(err);

    TLV::TLVReader reader;
    reader.Init(buffer, readBytes);
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Array, TLV::AnonymousTag()));

    TLV::TLVType arrayType;
    ReturnErrorOnFailure(reader.EnterContainer(arrayType));

    while ((err = reader.Next()) == CHIP_NO_ERROR)
    {
        Structs::ZoneTriggerControlStruct::DecodableType decodedTrigger;
        ReturnErrorOnFailure(DataModel::Decode(reader, decodedTrigger));

        if (mCameraDevice != nullptr &&
            mCameraDevice->GetCameraHALInterface().CreateZoneTrigger(decodedTrigger) != CameraError::SUCCESS)
        {
            return CHIP_ERROR_INTERNAL;
        }

        mTriggers.push_back(decodedTrigger);
        aTriggers.push_back(decodedTrigger);
    }

    VerifyOrReturnError(err == CHIP_ERROR_END_OF_TLV, err);
    ReturnErrorOnFailure(reader.ExitContainer(arrayType));
    ReturnErrorOnFailure(reader.VerifyEndOfContainer());

    ChipLogProgress(Camera, "Loaded %u persisted zone triggers", static_cast<unsigned int>(mTriggers.size()));
    return CHIP_NO_ERROR;
}

CHIP_ERROR ZoneManager::PersistentAttributesLoadedCallback()
{
    ChipLogProgress(Camera, "Persistent attributes loaded");

    if (mCameraDevice != nullptr && GetZoneMgmtServer() != nullptr)
    {
        TEMPORARY_RETURN_IGNORED mCameraDevice->GetCameraHALInterface().SetDetectionSensitivity(
            GetZoneMgmtServer()->GetSensitivity());
    }

    return CHIP_NO_ERROR;
}

void ZoneManager::OnAttributeChanged(AttributeId attributeId)
{
    ChipLogProgress(Camera, "Attribute changed for AttributeId = " ChipLogFormatMEI, ChipLogValueMEI(attributeId));

    switch (attributeId)
    {
    case Sensitivity::Id: {
        mCameraDevice->GetCameraHALInterface().SetDetectionSensitivity(GetZoneMgmtServer()->GetSensitivity());
        break;
    }
    default:
        ChipLogProgress(Camera, "Unknown Attribute with AttributeId = " ChipLogFormatMEI, ChipLogValueMEI(attributeId));
    }
}

void ZoneManager::OnZoneTriggerTimeout(chip::System::Layer * systemLayer, void * appState)
{
    ZoneManager * zoneManager = reinterpret_cast<ZoneManager *>(appState);
    VerifyOrReturn(zoneManager != nullptr, ChipLogError(Camera, "OnZoneTriggerTimeout: context is null"));

    for (auto trigCtxtIter = zoneManager->mTriggerContexts.begin(); trigCtxtIter != zoneManager->mTriggerContexts.end();)
    {
        if (trigCtxtIter->triggerState == TriggerState::InBlindDuration)
        {
            trigCtxtIter->remainingBlindDuration--;

            if (trigCtxtIter->remainingBlindDuration > 0)
            {
                trigCtxtIter++;
            }
            else
            {
                // Remove the trigger context after the expiry of the
                // blindDuration
                trigCtxtIter = zoneManager->mTriggerContexts.erase(trigCtxtIter);
            }

            continue;
        }

        // Advance time since initial trigger by the timer timeout period
        trigCtxtIter->timeSinceInitialTrigger += kTimerPeriod;

        if (trigCtxtIter->timeSinceInitialTrigger > trigCtxtIter->triggerDetectedDuration)
        {
            // Emit ZoneStopped with reason ActionStopped
            ChipLogProgress(Camera, "Generating ZoneStopped event for ZoneId = %u with reason:kActionStopped",
                            trigCtxtIter->triggerCtrl.zoneID);
            zoneManager->GetZoneMgmtServer()->GenerateZoneStoppedEvent(trigCtxtIter->triggerCtrl.zoneID,
                                                                       ZoneEventStoppedReasonEnum::kActionStopped);
            // Set the triggerState to BlindDuration
            trigCtxtIter->triggerState = TriggerState::InBlindDuration;
        }
        else if (trigCtxtIter->timeSinceInitialTrigger > trigCtxtIter->triggerCtrl.maxDuration)
        {
            // Emit ZoneStopped with reason Timeout
            ChipLogProgress(Camera, "Generating ZoneStopped event for ZoneId = %u with reason:kTimeout",
                            trigCtxtIter->triggerCtrl.zoneID);
            zoneManager->GetZoneMgmtServer()->GenerateZoneStoppedEvent(trigCtxtIter->triggerCtrl.zoneID,
                                                                       ZoneEventStoppedReasonEnum::kTimeout);
            // Set the triggerState to BlindDuration
            trigCtxtIter->triggerState = TriggerState::InBlindDuration;
        }
        else
        {
            trigCtxtIter++;
        }
    }
    if (!zoneManager->mTriggerContexts.empty())
    {
        // Start the timer again if there are active triggers
        TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds32(kTimerPeriod), OnZoneTriggerTimeout,
                                                                       zoneManager);
    }
}

void ZoneManager::OnZoneTriggeredEvent(uint16_t zoneId,
                                       chip::app::Clusters::ZoneManagement::ZoneEventTriggeredReasonEnum triggerReason)
{
    // Ensure that a trigger exists for the zoneId
    auto trigger = GetZoneMgmtServer()->GetTriggerForZone(zoneId);
    VerifyOrReturn(trigger.HasValue(), ChipLogError(Camera, "Trigger not found for ZoneId"));

    ChipLogProgress(Camera, "Zone activity detected for ZoneId = %u", zoneId);
    auto foundTrigCtxt = std::find_if(mTriggerContexts.begin(), mTriggerContexts.end(),
                                      [&](const ZoneTriggerContext & trigCtxt) { return trigCtxt.triggerCtrl.zoneID == zoneId; });

    // If an item with the zoneID was not found, then this is the first trigger
    if (foundTrigCtxt == mTriggerContexts.end())
    {
        // Generate the event for the initial trigger
        ChipLogProgress(Camera, "Generating ZoneTriggered event for ZoneId = %u", zoneId);
        GetZoneMgmtServer()->GenerateZoneTriggeredEvent(zoneId, triggerReason);

        ZoneTriggerContext trigCtxt;
        trigCtxt.triggerState = TriggerState::Triggered;
        // Set the TriggerDetectedDuration = InitialDuration
        trigCtxt.triggerDetectedDuration     = trigger.Value().initialDuration;
        trigCtxt.prevTriggerDetectedDuration = trigCtxt.triggerDetectedDuration;
        trigCtxt.triggerCtrl                 = trigger.Value();
        trigCtxt.remainingBlindDuration      = trigger.Value().blindDuration;
        trigCtxt.triggerCount                = 1;
        mTriggerContexts.push_back(trigCtxt);

        // Schedule the periodic timer
        TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds32(kTimerPeriod), OnZoneTriggerTimeout,
                                                                       this);
    }
    else
    {
        // Nothing to do for zone if it is in blindDuration
        VerifyOrReturn(foundTrigCtxt->triggerState != TriggerState::InBlindDuration,
                       ChipLogProgress(Camera, "Ignoring ZoneTriggered event for zone in BlindDuration"));

        // Zone has already been triggered at least once.
        foundTrigCtxt->triggerCount++;
        // Spec logic for advancing triggerDetectedDuration
        if (foundTrigCtxt->triggerCount <= 2 || foundTrigCtxt->timeSinceInitialTrigger > foundTrigCtxt->prevTriggerDetectedDuration)
        {
            ChipLogProgress(Camera, "Trigger detected: Advancing TriggerDetectedDuration for ZoneId = %u, count = %u", zoneId,
                            foundTrigCtxt->triggerCount);
            // First increase of triggerDetectedDuration or
            // timeSinceInitialTrigger is greater than previous
            // triggerDetectedDuration; Advance the triggerDetectedDuration
            foundTrigCtxt->prevTriggerDetectedDuration = foundTrigCtxt->triggerDetectedDuration;
            foundTrigCtxt->triggerDetectedDuration += foundTrigCtxt->triggerCtrl.augmentationDuration;
            ChipLogProgress(Camera, "prev = %u, current = %u", foundTrigCtxt->prevTriggerDetectedDuration,
                            foundTrigCtxt->triggerDetectedDuration);
        }
        else
        {
            ChipLogProgress(Camera, "Trigger detected for ZoneId = %u, but ignored. Count = %u", zoneId,
                            foundTrigCtxt->triggerCount);
        }
    }
}

void ZoneManager::OnZoneStoppedEvent(uint16_t zoneId, chip::app::Clusters::ZoneManagement::ZoneEventStoppedReasonEnum stopReason)
{
    ChipLogProgress(Camera, "Generating ZoneStopped event for ZoneId = %u", zoneId);
    GetZoneMgmtServer()->GenerateZoneStoppedEvent(zoneId, stopReason);
}
