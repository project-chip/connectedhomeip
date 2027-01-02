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
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <zone-manager.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ZoneManagement;
using namespace chip::app::Clusters::ZoneManagement::Attributes;
using chip::Protocols::InteractionModel::Status;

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

        TwoDCartZone twoDCartZone;
        twoDCartZone.zoneId     = zoneID;
        twoDCartZone.zone       = zone;
        twoDCartZone.nodeId     = nodeId;
        twoDCartZone.endpointId = endpointId;
        *it                     = twoDCartZone; // Replace the found item with the newItem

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

    mTwoDCartZones.erase(it);

    return Status::Success;
}

Protocols::InteractionModel::Status ZoneManager::CreateTrigger(const ZoneTriggerControlStruct & zoneTrigger)
{
    if (mCameraDevice->GetCameraHALInterface().CreateZoneTrigger(zoneTrigger) == CameraError::SUCCESS)
    {
        return Status::Success;
    }

    return Status::Failure;
}

Protocols::InteractionModel::Status ZoneManager::UpdateTrigger(const ZoneTriggerControlStruct & zoneTrigger)
{
    if (mCameraDevice->GetCameraHALInterface().UpdateZoneTrigger(zoneTrigger) == CameraError::SUCCESS)
    {
        return Status::Success;
    }

    return Status::Failure;
}

Protocols::InteractionModel::Status ZoneManager::RemoveTrigger(uint16_t zoneID)
{
    if (mCameraDevice->GetCameraHALInterface().RemoveZoneTrigger(zoneID) == CameraError::SUCCESS)
    {
        auto it = std::remove_if(mTriggerContexts.begin(), mTriggerContexts.end(),
                                 [zoneID](const ZoneTriggerContext & trigCtxt) { return trigCtxt.triggerCtrl.zoneID == zoneID; });
        mTriggerContexts.erase(it, mTriggerContexts.end());
        if (mTriggerContexts.empty())
        {
            DeviceLayer::SystemLayer().CancelTimer(OnZoneTriggerTimeout, this);
        }
        return Status::Success;
    }

    return Status::Failure;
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
    // TODO: Persist user-defined zones in KVS so zones survive device reboots.
    aZones.clear();
    if (mCameraDevice != nullptr)
    {
        if (mCameraDevice->GetCameraHALInterface().ClearPrivacyZones() != CameraError::SUCCESS)
        {
            return CHIP_ERROR_INTERNAL;
        }
    }
    for (const auto & storedZone : mTwoDCartZones)
    {
        if (storedZone.zone.use == ZoneUseEnum::kPrivacy)
        {
            if (mCameraDevice == nullptr ||
                mCameraDevice->GetCameraHALInterface().SetPrivacyZone(storedZone.zoneId, storedZone.zone) != CameraError::SUCCESS)
            {
                return CHIP_ERROR_INTERNAL;
            }
        }

        ZoneInformationStorage zoneInfo;
        zoneInfo.Set(storedZone.zoneId, ZoneTypeEnum::kTwoDCARTZone, ZoneSourceEnum::kUser, MakeOptional(storedZone.zone),
                     storedZone.nodeId, storedZone.endpointId);
        aZones.push_back(zoneInfo);
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR ZoneManager::LoadTriggers(std::vector<ZoneTriggerControlStruct> & aTriggers)
{
    aTriggers.clear();

    return CHIP_NO_ERROR;
}

CHIP_ERROR ZoneManager::PersistentAttributesLoadedCallback()
{
    ChipLogProgress(Camera, "Persistent attributes loaded");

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

    const System::Clock::Timestamp now = System::SystemClock().GetMonotonicTimestamp();

    for (auto trigCtxtIter = zoneManager->mTriggerContexts.begin(); trigCtxtIter != zoneManager->mTriggerContexts.end();)
    {
        if (trigCtxtIter->triggerState == TriggerState::InBlindDuration)
        {
            if (now >= trigCtxtIter->blindDurationEndTime)
            {
                // Remove the trigger context after the expiry of the
                // blindDuration
                trigCtxtIter = zoneManager->mTriggerContexts.erase(trigCtxtIter);
            }
            else
            {
                trigCtxtIter++;
            }

            continue;
        }

        // Advance time since initial trigger by the timer timeout period
        trigCtxtIter->timeSinceInitialTrigger += kTimerPeriod;

        Optional<ZoneEventStoppedReasonEnum> stopReason;
        if (trigCtxtIter->timeSinceInitialTrigger > trigCtxtIter->triggerDetectedDuration)
        {
            stopReason.SetValue(ZoneEventStoppedReasonEnum::kActionStopped);
        }
        else if (trigCtxtIter->timeSinceInitialTrigger > trigCtxtIter->triggerCtrl.maxDuration)
        {
            stopReason.SetValue(ZoneEventStoppedReasonEnum::kTimeout);
        }

        if (stopReason.HasValue())
        {
            ChipLogProgress(Camera, "Generating ZoneStopped event for ZoneId = %u with reason:%s", trigCtxtIter->triggerCtrl.zoneID,
                            stopReason.Value() == ZoneEventStoppedReasonEnum::kActionStopped ? "kActionStopped" : "kTimeout");
            zoneManager->GetZoneMgmtServer()->GenerateZoneStoppedEvent(trigCtxtIter->triggerCtrl.zoneID, stopReason.Value());

            if (trigCtxtIter->triggerCtrl.blindDuration == 0)
            {
                trigCtxtIter = zoneManager->mTriggerContexts.erase(trigCtxtIter);
            }
            else
            {
                // Set the triggerState to BlindDuration
                trigCtxtIter->triggerState         = TriggerState::InBlindDuration;
                trigCtxtIter->blindDurationEndTime = now + System::Clock::Seconds32(trigCtxtIter->triggerCtrl.blindDuration);
                trigCtxtIter++;
            }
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

    // If a previous trigger's BlindDuration has already elapsed, retire the expired context immediately.
    if (foundTrigCtxt != mTriggerContexts.end() && foundTrigCtxt->triggerState == TriggerState::InBlindDuration &&
        System::SystemClock().GetMonotonicTimestamp() >= foundTrigCtxt->blindDurationEndTime)
    {
        mTriggerContexts.erase(foundTrigCtxt);
        foundTrigCtxt = mTriggerContexts.end();
    }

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
        trigCtxt.triggerCount                = 1;
        mTriggerContexts.push_back(trigCtxt);

        if (mTriggerContexts.size() == 1)
        {
            // Schedule the periodic timer
            TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds32(kTimerPeriod),
                                                                           OnZoneTriggerTimeout, this);
        }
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
