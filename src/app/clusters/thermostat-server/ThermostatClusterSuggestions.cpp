/**
 *    Copyright (c) 2025 Project CHIP Authors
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

#include "ThermostatClusterSuggestions.h"
#include "ThermostatCluster.h"
#include "ThermostatSuggestionStructWithOwnedMembers.h"

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app/reporting/reporting.h>
#include <lib/support/ScopedMemoryBuffer.h>
#include <platform/internal/CHIPDeviceLayerInternal.h>
#include <protocols/interaction_model/StatusCode.h>
#include <system/SystemClock.h>

#include <algorithm>

using namespace chip::app::Clusters::Globals::Structs;
using namespace chip::app::Clusters::Thermostat;
using namespace chip::app::Clusters::Thermostat::Attributes;
using namespace chip::app::Clusters::Thermostat::Structs;
using namespace chip::Protocols::InteractionModel;
using namespace chip::System::Clock;

namespace {

constexpr uint16_t kMinExpirationInMinutes = 30;
constexpr uint16_t kMaxExpirationInMinutes = 1440;

using NotFollowingReason = chip::BitMask<ThermostatSuggestionNotFollowingReasonBitmap>;

Status RemoveFromThermostatSuggestionsList(chip::app::Clusters::Thermostat::ThermostatSuggestions::Delegate & delegate,
                                           uint8_t uniqueIDToRemove)
{
    size_t uniqueIDMatchedIndex = 0;
    CHIP_ERROR err              = CHIP_NO_ERROR;

    for (size_t index = 0; true; ++index)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        err = delegate.GetThermostatSuggestionAtIndex(index, suggestion);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return Status::NotFound;
        }
        VerifyOrReturnValue(err == CHIP_NO_ERROR, Status::Failure);

        if (suggestion.GetUniqueID() == uniqueIDToRemove)
        {
            uniqueIDMatchedIndex = index;
            break;
        }
    };

    err = delegate.RemoveFromThermostatSuggestionsList(uniqueIDMatchedIndex);
    VerifyOrReturnValue(err == CHIP_NO_ERROR, Status::Failure);
    return Status::Success;
}

bool IsSameSuggestion(const ThermostatSuggestionStructWithOwnedMembers & a, const ThermostatSuggestionStructWithOwnedMembers & b)
{
    return a.GetUniqueID() == b.GetUniqueID() && a.GetPresetHandle().data_equal(b.GetPresetHandle()) &&
        a.GetEffectiveTime() == b.GetEffectiveTime() && a.GetExpirationTime() == b.GetExpirationTime();
}

} // anonymous namespace

namespace chip {
namespace app {
namespace Clusters {
namespace Thermostat {

std::optional<size_t> ThermostatSuggestions::Delegate::ChooseCurrentThermostatSuggestion(Span<const size_t> candidateIndexes)
{
    std::optional<size_t> earliestIndex;
    Seconds32 earliestEffectiveTime;
    for (size_t index : candidateIndexes)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        if (GetThermostatSuggestionAtIndex(index, suggestion) != CHIP_NO_ERROR)
        {
            continue;
        }
        if (!earliestIndex.has_value() || suggestion.GetEffectiveTime() < earliestEffectiveTime)
        {
            earliestIndex         = index;
            earliestEffectiveTime = suggestion.GetEffectiveTime();
        }
    }
    return earliestIndex;
}

void ThermostatSuggestions::Startup()
{
    ReEvaluateCurrentSuggestion();
}

void ThermostatSuggestions::Shutdown()
{
    mTimerDelegate.CancelTimer(this);
}

std::optional<DataModel::ActionReturnStatus> ThermostatSuggestions::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                                  AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case MaxThermostatSuggestions::Id:
        return encoder.Encode(mDelegate.GetMaxThermostatSuggestions());
    case Attributes::ThermostatSuggestions::Id: {
        return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
            for (size_t i = 0; true; i++)
            {
                ThermostatSuggestionStructWithOwnedMembers thermostatSuggestion;
                auto err = mDelegate.GetThermostatSuggestionAtIndex(i, thermostatSuggestion);
                if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                {
                    return CHIP_NO_ERROR;
                }
                ReturnErrorOnFailure(err);
                ReturnErrorOnFailure(enc.Encode(thermostatSuggestion));
            }
        });
    }
    case CurrentThermostatSuggestion::Id:
        return encoder.Encode(mCurrentThermostatSuggestion);
    case ThermostatSuggestionNotFollowingReason::Id:
        return encoder.Encode(mNotFollowingReason);
    default:
        return std::nullopt;
    }
}

std::optional<DataModel::ActionReturnStatus> ThermostatSuggestions::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                                  TLV::TLVReader & input_arguments,
                                                                                  CommandHandler * handler, bool & handled)
{
    switch (request.path.mCommandId)
    {
    case Commands::AddThermostatSuggestion::Id: {
        Commands::AddThermostatSuggestion::DecodableType commandData;
        ReturnErrorOnFailure(commandData.Decode(input_arguments));
        return AddThermostatSuggestion(handler, request.path, commandData, handled);
    }
    case Commands::RemoveThermostatSuggestion::Id: {
        Commands::RemoveThermostatSuggestion::DecodableType commandData;
        ReturnErrorOnFailure(commandData.Decode(input_arguments));
        return RemoveThermostatSuggestion(handler, request.path, commandData);
    }
    default:
        return std::nullopt;
    }
}

std::optional<DataModel::ActionReturnStatus>
ThermostatSuggestions::AddThermostatSuggestion(CommandHandler * commandObj, const ConcreteCommandPath & commandPath,
                                               const Commands::AddThermostatSuggestion::DecodableType & commandData, bool & handled)
{
    if (commandData.presetHandle.size() > kThermostatSuggestionPresetHandleSize)
    {
        return Status::ConstraintError;
    }

    if (commandData.expirationInMinutes < kMinExpirationInMinutes || commandData.expirationInMinutes > kMaxExpirationInMinutes)
    {
        return Status::ConstraintError;
    }

    // If time is not synced, return INVALID_IN_STATE in the AddThermostatSuggestionResponse.
    uint32_t currentMatterEpochTimestampInSeconds = 0;
    if (chip::System::Clock::GetClock_MatterEpochS(currentMatterEpochTimestampInSeconds) != CHIP_NO_ERROR)
    {
        return Status::InvalidInState;
    }

    bool presetPresent = false;
    ReturnErrorOnFailure(mPresets.IsPresetHandlePresentInPresets(commandData.presetHandle, presetPresent));
    if (!presetPresent)
    {
        // If the preset handle doesn't exist in the Presets attribute, return NOT_FOUND.
        return Status::NotFound;
    }

    // Expired entries must not count against MaxThermostatSuggestions.
    CHIP_ERROR err = RemoveExpiredSuggestions(Seconds32(currentMatterEpochTimestampInSeconds));
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to RemoveExpiredSuggestions at endpoint %u with error: %" CHIP_ERROR_FORMAT,
                     commandPath.mEndpointId, err.Format());
        return Status::Failure;
    }

    // If the thermostat suggestions list is full, return RESOURCE_EXHAUSTED.
    if (mDelegate.GetNumberOfThermostatSuggestions() >= mDelegate.GetMaxThermostatSuggestions())
    {
        return Status::ResourceExhausted;
    }

    // If the effective time in UTC is greater than current time in UTC plus 24 hours, return INVALID_COMMAND.
    const uint32_t kSecondsInDay = 24 * 60 * 60;
    if (!commandData.effectiveTime.IsNull() &&
        (commandData.effectiveTime.Value() > currentMatterEpochTimestampInSeconds + kSecondsInDay))
    {
        return Status::InvalidCommand;
    }

    uint8_t uniqueID = 0;
    err              = mDelegate.GetUniqueID(uniqueID);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to GetUniqueID at endpoint %u with error: %" CHIP_ERROR_FORMAT, commandPath.mEndpointId,
                     err.Format());
        return Status::Failure;
    }

    Structs::ThermostatSuggestionStruct::Type thermostatSuggestion;
    thermostatSuggestion.uniqueID     = uniqueID;
    thermostatSuggestion.presetHandle = commandData.presetHandle;

    uint32_t effectiveTime              = commandData.effectiveTime.ValueOr(currentMatterEpochTimestampInSeconds);
    thermostatSuggestion.effectiveTime  = effectiveTime;
    thermostatSuggestion.expirationTime = effectiveTime + (commandData.expirationInMinutes * kSecondsPerMinute);

    err = mDelegate.AppendToThermostatSuggestionsList(thermostatSuggestion);

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to AppendToThermostatSuggestionsList at endpoint %u with error: %" CHIP_ERROR_FORMAT,
                     commandPath.mEndpointId, err.Format());
        return Status::Failure;
    }

    mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);

    ReEvaluateCurrentSuggestion();

    Commands::AddThermostatSuggestionResponse::Type response;
    response.uniqueID = uniqueID;
    commandObj->AddResponse(commandPath, response);
    handled = true;

    return std::nullopt;
}

std::optional<DataModel::ActionReturnStatus>
ThermostatSuggestions::RemoveThermostatSuggestion(CommandHandler * commandObj, const ConcreteCommandPath & commandPath,
                                                  const Commands::RemoveThermostatSuggestion::DecodableType & commandData)
{
    Status status = RemoveFromThermostatSuggestionsList(mDelegate, commandData.uniqueID);

    if (status != Status::Success)
    {
        ChipLogError(Zcl,
                     "Failed to RemoveFromThermostatSuggestionsList at endpoint %u with uniqueID: %u status:" ChipLogFormatIMStatus,
                     commandPath.mEndpointId, commandData.uniqueID, ChipLogValueIMStatus(status));
        return status;
    }

    mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);

    ReEvaluateCurrentSuggestion();

    return Status::Success;
}

void ThermostatSuggestions::ReEvaluateCurrentSuggestion()
{
    mTimerDelegate.CancelTimer(this);

    uint32_t nowInSeconds = 0;
    if (System::Clock::GetClock_MatterEpochS(nowInSeconds) != CHIP_NO_ERROR)
    {
        SetCurrentThermostatSuggestion(DataModel::NullNullable);
        SetNotFollowingReason(DataModel::NullNullable);
        return;
    }
    const Seconds32 now(nowInSeconds);

    CHIP_ERROR err = RemoveExpiredSuggestions(now);
    if (err != CHIP_NO_ERROR)
    {
        // Expired entries a failed removal left behind are skipped below.
        ChipLogError(Zcl, "Failed to remove expired thermostat suggestions: %" CHIP_ERROR_FORMAT, err.Format());
    }

    const size_t count = mDelegate.GetNumberOfThermostatSuggestions();
    Platform::ScopedMemoryBuffer<size_t> candidates;
    if (count > 0 && !candidates.Calloc(count))
    {
        ChipLogError(Zcl, "No memory to re-evaluate the current thermostat suggestion");
        SetCurrentThermostatSuggestion(DataModel::NullNullable);
        SetNotFollowingReason(DataModel::NullNullable);
        return;
    }

    size_t candidateCount = 0;
    std::optional<Seconds32> nextReEvaluation;
    auto considerForTimer = [&](Seconds32 time) {
        if (time > now && (!nextReEvaluation.has_value() || time < *nextReEvaluation))
        {
            nextReEvaluation = time;
        }
    };

    for (size_t index = 0; index < count; index++)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        err = mDelegate.GetThermostatSuggestionAtIndex(index, suggestion);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "Failed to read thermostat suggestion %u: %" CHIP_ERROR_FORMAT, static_cast<unsigned>(index),
                         err.Format());
            continue;
        }
        if (suggestion.GetExpirationTime() <= now)
        {
            continue;
        }
        if (suggestion.GetEffectiveTime() <= now)
        {
            candidates[candidateCount++] = index;
        }
        considerForTimer(suggestion.GetEffectiveTime());
        considerForTimer(suggestion.GetExpirationTime());
    }

    if (nextReEvaluation.has_value())
    {
        const Timeout timeout = std::chrono::duration_cast<Milliseconds32>(*nextReEvaluation - now);
        if (mTimerDelegate.StartTimer(this, timeout) != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "Failed to schedule the next thermostat suggestion re-evaluation");
        }
    }

    if (candidateCount == 0)
    {
        SetCurrentThermostatSuggestion(DataModel::NullNullable);
        SetNotFollowingReason(DataModel::NullNullable);
        return;
    }

    Span<const size_t> candidateSpan(candidates.Get(), candidateCount);
    std::optional<size_t> chosen = mDelegate.ChooseCurrentThermostatSuggestion(candidateSpan);
    if (chosen.has_value() && std::find(candidateSpan.begin(), candidateSpan.end(), *chosen) == candidateSpan.end())
    {
        ChipLogError(Zcl, "ChooseCurrentThermostatSuggestion returned index %u, which is not a candidate",
                     static_cast<unsigned>(*chosen));
        chosen = candidateSpan[0];
    }

    if (!chosen.has_value())
    {
        // Per the proposed spec errata, ConflictingSuggestions is reported with a null CurrentThermostatSuggestion.
        SetCurrentThermostatSuggestion(DataModel::NullNullable);
        SetNotFollowingReason(
            DataModel::MakeNullable(NotFollowingReason(ThermostatSuggestionNotFollowingReasonBitmap::kConflictingSuggestions)));
        return;
    }

    ThermostatSuggestionStructWithOwnedMembers current;
    err = mDelegate.GetThermostatSuggestionAtIndex(*chosen, current);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to read the chosen thermostat suggestion: %" CHIP_ERROR_FORMAT, err.Format());
        SetCurrentThermostatSuggestion(DataModel::NullNullable);
        SetNotFollowingReason(DataModel::NullNullable);
        return;
    }

    SetCurrentThermostatSuggestion(DataModel::MakeNullable(current));

    NotFollowingReason reasons = mDelegate.GetNotFollowingReasons(current);
    if (mCluster.IsSetpointHoldOn())
    {
        reasons.Set(ThermostatSuggestionNotFollowingReasonBitmap::kOngoingHold);
    }
    if (reasons.HasAny())
    {
        SetNotFollowingReason(DataModel::MakeNullable(reasons));
        return;
    }

    bool presetIsActive = false;
    err                 = IsActivePreset(current.GetPresetHandle(), presetIsActive);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to read ActivePresetHandle: %" CHIP_ERROR_FORMAT, err.Format());
        SetNotFollowingReason(DataModel::MakeNullable(NotFollowingReason()));
        return;
    }

    if (mOverriddenSuggestionUniqueID == current.GetUniqueID())
    {
        if (!presetIsActive)
        {
            SetNotFollowingReason(DataModel::MakeNullable(NotFollowingReason()));
            return;
        }
        mOverriddenSuggestionUniqueID.reset();
    }

    if (!presetIsActive)
    {
        Status status = mPresets.SetActivePreset(DataModel::MakeNullable(current.GetPresetHandle()));
        if (status != Status::Success)
        {
            ChipLogError(Zcl, "Failed to activate the preset of the current thermostat suggestion: " ChipLogFormatIMStatus,
                         ChipLogValueIMStatus(status));
            SetNotFollowingReason(DataModel::MakeNullable(NotFollowingReason()));
            return;
        }
    }

    SetNotFollowingReason(DataModel::NullNullable);
}

void ThermostatSuggestions::OnPresetsCommitted()
{
    bool removedAny = false;
    for (size_t index = mDelegate.GetNumberOfThermostatSuggestions(); index > 0; index--)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        if (mDelegate.GetThermostatSuggestionAtIndex(index - 1, suggestion) != CHIP_NO_ERROR)
        {
            continue;
        }

        bool presetPresent = false;
        CHIP_ERROR err     = mPresets.IsPresetHandlePresentInPresets(suggestion.GetPresetHandle(), presetPresent);
        if (err != CHIP_NO_ERROR || presetPresent)
        {
            continue;
        }

        err = mDelegate.RemoveFromThermostatSuggestionsList(index - 1);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "Failed to remove a thermostat suggestion for a removed preset: %" CHIP_ERROR_FORMAT, err.Format());
            continue;
        }
        removedAny = true;
    }

    if (removedAny)
    {
        mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);
    }

    ReEvaluateCurrentSuggestion();
}

void ThermostatSuggestions::OnActivePresetChangedExternally()
{
    if (mCurrentThermostatSuggestion.IsNull())
    {
        return;
    }

    bool presetIsActive = false;
    if (IsActivePreset(mCurrentThermostatSuggestion.Value().GetPresetHandle(), presetIsActive) != CHIP_NO_ERROR)
    {
        return;
    }

    if (presetIsActive)
    {
        mOverriddenSuggestionUniqueID.reset();
    }
    else
    {
        mOverriddenSuggestionUniqueID = mCurrentThermostatSuggestion.Value().GetUniqueID();
    }

    ReEvaluateCurrentSuggestion();
}

void ThermostatSuggestions::TimerFired()
{
    ReEvaluateCurrentSuggestion();
}

void ThermostatSuggestions::SetCurrentThermostatSuggestion(
    const DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> & suggestion)
{
    bool changed = suggestion.IsNull() != mCurrentThermostatSuggestion.IsNull();
    if (!changed && !suggestion.IsNull())
    {
        changed = !IsSameSuggestion(suggestion.Value(), mCurrentThermostatSuggestion.Value());
    }
    if (!changed)
    {
        return;
    }

    // An override ends when its entry stops being current.
    mOverriddenSuggestionUniqueID.reset();
    mCurrentThermostatSuggestion = suggestion;
    mCluster.NotifyAttributeChanged(CurrentThermostatSuggestion::Id);
}

void ThermostatSuggestions::SetNotFollowingReason(const DataModel::Nullable<NotFollowingReason> & reason)
{
    if (reason == mNotFollowingReason)
    {
        return;
    }
    mNotFollowingReason = reason;
    mCluster.NotifyAttributeChanged(ThermostatSuggestionNotFollowingReason::Id);
}

CHIP_ERROR ThermostatSuggestions::RemoveExpiredSuggestions(Seconds32 now)
{
    bool removedAny = false;
    CHIP_ERROR err  = CHIP_NO_ERROR;
    for (size_t index = mDelegate.GetNumberOfThermostatSuggestions(); index > 0; index--)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        err = mDelegate.GetThermostatSuggestionAtIndex(index - 1, suggestion);
        if (err != CHIP_NO_ERROR)
        {
            break;
        }
        if (suggestion.GetExpirationTime() <= now)
        {
            err = mDelegate.RemoveFromThermostatSuggestionsList(index - 1);
            if (err != CHIP_NO_ERROR)
            {
                break;
            }
            removedAny = true;
        }
    }

    if (removedAny)
    {
        mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);
    }
    return err;
}

CHIP_ERROR ThermostatSuggestions::IsActivePreset(const ByteSpan & presetHandle, bool & isActive)
{
    uint8_t buffer[kPresetHandleSize];
    MutableByteSpan activePresetHandleSpan(buffer);
    auto activePresetHandle = DataModel::MakeNullable(activePresetHandleSpan);
    ReturnErrorOnFailure(mPresets.GetDelegate().GetActivePresetHandle(activePresetHandle));
    isActive = !activePresetHandle.IsNull() && activePresetHandle.Value().data_equal(presetHandle);
    return CHIP_NO_ERROR;
}

CHIP_ERROR ThermostatSuggestions::Attributes(const ConcreteClusterPath & path,
                                             ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    return builder.AppendElements({
        MaxThermostatSuggestions::kMetadataEntry,
        Attributes::ThermostatSuggestions::kMetadataEntry,
        CurrentThermostatSuggestion::kMetadataEntry,
        ThermostatSuggestionNotFollowingReason::kMetadataEntry,
    });
}

} // namespace Thermostat
} // namespace Clusters
} // namespace app
} // namespace chip
