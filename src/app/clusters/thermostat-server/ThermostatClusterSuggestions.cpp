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
#include <platform/internal/CHIPDeviceLayerInternal.h>
#include <protocols/interaction_model/StatusCode.h>
#include <system/SystemClock.h>

#include <limits>

using namespace chip::app::Clusters::Globals::Structs;
using namespace chip::app::Clusters::Thermostat;
using namespace chip::app::Clusters::Thermostat::Attributes;
using namespace chip::app::Clusters::Thermostat::Structs;
using namespace chip::Protocols::InteractionModel;
using namespace chip::System::Clock;

namespace {

constexpr uint16_t kMinExpirationInMinutes = 30;
constexpr uint16_t kMaxExpirationInMinutes = 1440;

CHIP_ERROR RemoveExpiredSuggestions(chip::app::Clusters::Thermostat::ThermostatSuggestions::Delegate & delegate)
{
    uint32_t currentMatterEpochTimestampInSeconds = 0;
    CHIP_ERROR err = chip::System::Clock::GetClock_MatterEpochS(currentMatterEpochTimestampInSeconds);
    ReturnErrorOnFailure(err);

    size_t suggestionCount = delegate.GetNumberOfThermostatSuggestions();

    if (suggestionCount == 0)
    {
        return CHIP_NO_ERROR;
    }

    for (int i = static_cast<int>(suggestionCount - 1); i >= 0; i--)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        err = delegate.GetThermostatSuggestionAtIndex(static_cast<size_t>(i), suggestion);
        ReturnErrorOnFailure(err);

        if (suggestion.GetExpirationTime() <= Seconds32(currentMatterEpochTimestampInSeconds))
        {
            err = delegate.RemoveFromThermostatSuggestionsList(static_cast<size_t>(i));
            ReturnErrorOnFailure(err);
        }
    }
    return err;
}

/**
 * @brief Determines whether a preset handle still exists in the Presets attribute list.
 *
 * Unlike IsPresetHandlePresentInPresets(), which treats a GetPresetAtIndex() enumeration error the same as "not
 * found", this distinguishes the two so callers that take a destructive action (e.g. removing a stale thermostat
 * suggestion) on "not found" do not do so on a transient enumeration error.
 *
 * @param[in] delegate The Presets delegate to use.
 * @param[in] presetHandle The preset handle to look for.
 *
 * @return CHIP_NO_ERROR if a preset with this handle is present in the Presets attribute list.
 * @return CHIP_ERROR_NOT_FOUND if the Presets attribute list was enumerated successfully but no preset with this
 *         handle was found.
 * @return another CHIP_ERROR if the Presets attribute list could not be enumerated.
 */
CHIP_ERROR PresetHandleStillExists(chip::app::Clusters::Thermostat::ThermostatPresets::Delegate & delegate,
                                   const chip::ByteSpan & presetHandle)
{
    PresetStructWithOwnedMembers preset;
    for (uint8_t i = 0; true; i++)
    {
        CHIP_ERROR err = delegate.GetPresetAtIndex(i, preset);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_ERROR_NOT_FOUND;
        }
        ReturnErrorOnFailure(err);

        if (!preset.GetPresetHandle().IsNull() && preset.GetPresetHandle().Value().data_equal(presetHandle))
        {
            return CHIP_NO_ERROR;
        }
    }
}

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

/**
 * @brief Determines whether CurrentThermostatSuggestion actually changed between two snapshots of it.
 *
 * @param[in] before A snapshot of CurrentThermostatSuggestion taken before some operation.
 * @param[in] after A snapshot of CurrentThermostatSuggestion taken after that operation.
 *
 * @return true if the null-ness differs, or both are non-null but their UniqueID differs.
 */
bool CurrentSuggestionChanged(
    const chip::app::DataModel::Nullable<chip::app::Clusters::Thermostat::ThermostatSuggestionStructWithOwnedMembers> & before,
    const chip::app::DataModel::Nullable<chip::app::Clusters::Thermostat::ThermostatSuggestionStructWithOwnedMembers> & after)
{
    if (before.IsNull() != after.IsNull())
    {
        return true;
    }
    if (after.IsNull())
    {
        return false;
    }
    return before.Value().GetUniqueID() != after.Value().GetUniqueID();
}

} // anonymous namespace

namespace chip {
namespace app {
namespace Clusters {
namespace Thermostat {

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
    case CurrentThermostatSuggestion::Id: {
        DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentThermostatSuggestion;
        mDelegate.GetCurrentThermostatSuggestion(currentThermostatSuggestion);
        return encoder.Encode(currentThermostatSuggestion);
    }
    case ThermostatSuggestionNotFollowingReason::Id:
        return encoder.Encode(mDelegate.GetThermostatSuggestionNotFollowingReason());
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

    // RemoveExpiredThermostatSuggestions() below nulls CurrentThermostatSuggestion, per
    // RemoveFromThermostatSuggestionsList()'s API contract, if it removes the current suggestion. Snapshot it here so
    // that transition is still reported, including when the expiration cleanup fails partway.
    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentBeforeExpirationCleanup;
    mDelegate.GetCurrentThermostatSuggestion(currentBeforeExpirationCleanup);

    if (!RemoveExpiredThermostatSuggestions())
    {
        NotifyIfCurrentSuggestionChanged(currentBeforeExpirationCleanup);
        return Status::Failure;
    }

    uint8_t uniqueID = 0;
    CHIP_ERROR err   = mDelegate.GetUniqueID(uniqueID);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to GetUniqueID at endpoint %u with error: %" CHIP_ERROR_FORMAT, commandPath.mEndpointId,
                     err.Format());
        ReEvaluateAndNotifyCurrentSuggestionChange(currentBeforeExpirationCleanup);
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
        ReEvaluateAndNotifyCurrentSuggestionChange(currentBeforeExpirationCleanup);
        return Status::Failure;
    }

    mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);

    // Re-evaluate the current thermostat suggestion.
    ReEvaluateAndNotifyCurrentSuggestionChange(currentBeforeExpirationCleanup);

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
    // RemoveFromThermostatSuggestionsList() below nulls CurrentThermostatSuggestion, per its API contract, if the
    // removed entry was current. Snapshot it here so that transition is still detected below even if nothing later
    // replaces it: ReEvaluateCurrentSuggestion()'s own before/after diff can't, since by the time it takes its
    // "before" snapshot the removal has already nulled the delegate's state.
    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentBeforeRemoval;
    mDelegate.GetCurrentThermostatSuggestion(currentBeforeRemoval);

    Status status = RemoveFromThermostatSuggestionsList(mDelegate, commandData.uniqueID);

    if (status != Status::Success)
    {
        ChipLogError(Zcl,
                     "Failed to RemoveFromThermostatSuggestionsList at endpoint %u with uniqueID: %u status:" ChipLogFormatIMStatus,
                     commandPath.mEndpointId, commandData.uniqueID, ChipLogValueIMStatus(status));
        return status;
    }

    mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);

    // Remove expired suggestions if any and re-evaluate the current thermostat suggestion.
    LogErrorOnFailure(RemoveExpiredSuggestions(mDelegate));
    ReEvaluateAndNotifyCurrentSuggestionChange(currentBeforeRemoval);

    return Status::Success;
}

bool ThermostatSuggestions::ReEvaluateCurrentSuggestion()
{
    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentSuggestionBeforeReevaluation;
    mDelegate.GetCurrentThermostatSuggestion(currentSuggestionBeforeReevaluation);

    uint8_t buffer[kPresetHandleSize];
    MutableByteSpan beforeReevaluationHandleSpan(buffer);
    auto beforeReevaluationHandle = DataModel::MakeNullable(beforeReevaluationHandleSpan);

    CHIP_ERROR err = mPresets.GetDelegate().GetActivePresetHandle(beforeReevaluationHandle);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to GetActivePresetHandle with error: %" CHIP_ERROR_FORMAT, err.Format());
        return false;
    }

    err = mDelegate.ReEvaluateCurrentSuggestion();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to ReEvaluateCurrentSuggestion with error: %" CHIP_ERROR_FORMAT, err.Format());
        return false;
    }

    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentSuggestionAfterReevaluation;
    mDelegate.GetCurrentThermostatSuggestion(currentSuggestionAfterReevaluation);

    bool suggestionChanged = currentSuggestionBeforeReevaluation.IsNull() != currentSuggestionAfterReevaluation.IsNull();
    if (!suggestionChanged && !currentSuggestionAfterReevaluation.IsNull())
    {
        suggestionChanged =
            currentSuggestionBeforeReevaluation.Value().GetUniqueID() != currentSuggestionAfterReevaluation.Value().GetUniqueID();
    }

    if (suggestionChanged)
    {
        // If the current thermostat suggestion changed, notify the attribute changed.
        mCluster.NotifyAttributeChanged(CurrentThermostatSuggestion::Id);
    }

    uint8_t afterReevaluationBuffer[kPresetHandleSize];
    MutableByteSpan afterReevaluationHandleSpan(afterReevaluationBuffer);
    auto afterReevaluationHandle = DataModel::MakeNullable(afterReevaluationHandleSpan);

    err = mPresets.GetDelegate().GetActivePresetHandle(afterReevaluationHandle);
    if (err != CHIP_NO_ERROR)
    {
        return suggestionChanged;
    }

    bool activePresetHandleChanged = !(beforeReevaluationHandle.IsNull() && afterReevaluationHandle.IsNull()) &&
        !(!beforeReevaluationHandle.IsNull() && !afterReevaluationHandle.IsNull() &&
          beforeReevaluationHandle.Value().data_equal(afterReevaluationHandle.Value()));
    if (activePresetHandleChanged)
    {
        // If the active preset handle changed, notify the attribute changed.
        mCluster.NotifyAttributeChanged(ActivePresetHandle::Id);
    }

    return suggestionChanged;
}

bool ThermostatSuggestions::RemoveThermostatSuggestionsForRemovedPresets()
{
    uint8_t numSuggestions = mDelegate.GetNumberOfThermostatSuggestions();

    // Caches, for each suggestion index, whether its preset is still present -- sized to the type's maximum
    // possible list length (uint8_t) rather than numSuggestions itself, to avoid a variable-length array. Populated
    // by the first pass below and consumed by the second, so the second pass never re-queries the Presets delegate
    // and cannot itself fail partway through a removal.
    bool presetStillExists[std::numeric_limits<uint8_t>::max()] = { false };

    // First pass: check every suggestion's preset for existence without mutating ThermostatSuggestions. If any
    // check fails, abort without removing the entries already checked. Only the current suggestion is removed on
    // abort, and only if its own preset cannot be confirmed, since CurrentThermostatSuggestion must not reference a
    // removed preset.
    for (uint8_t i = 0; i < numSuggestions; i++)
    {
        ThermostatSuggestionStructWithOwnedMembers suggestion;
        CHIP_ERROR err = mDelegate.GetThermostatSuggestionAtIndex(i, suggestion);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl,
                         "RemoveThermostatSuggestionsForRemovedPresets: GetThermostatSuggestionAtIndex failed with error "
                         "%" CHIP_ERROR_FORMAT,
                         err.Format());
            RemoveCurrentSuggestionIfPresetUnconfirmed();
            return false;
        }

        err = PresetHandleStillExists(mPresets.GetDelegate(), suggestion.GetPresetHandle());
        if (err == CHIP_NO_ERROR)
        {
            presetStillExists[i] = true;
        }
        else if (err == CHIP_ERROR_NOT_FOUND)
        {
            presetStillExists[i] = false;
        }
        else
        {
            ChipLogError(
                Zcl, "RemoveThermostatSuggestionsForRemovedPresets: PresetHandleStillExists failed with error %" CHIP_ERROR_FORMAT,
                err.Format());
            RemoveCurrentSuggestionIfPresetUnconfirmed();
            return false;
        }
    }

    bool didRemoveAnEntry = false;
    bool removalFailed    = false;

    // Second pass: every preset check above succeeded and is cached, so it's now safe to actually remove the stale
    // entries using the cached results, without any further Presets delegate lookups that could themselves fail
    // partway through. Walk backwards so removing an entry does not shift the indices of entries not yet visited. Keep
    // going after a failed removal: the current suggestion may be among the entries not yet visited.
    for (int i = static_cast<int>(numSuggestions) - 1; i >= 0; i--)
    {
        if (presetStillExists[static_cast<uint8_t>(i)])
        {
            continue;
        }

        CHIP_ERROR err = mDelegate.RemoveFromThermostatSuggestionsList(static_cast<size_t>(i));
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl,
                         "RemoveThermostatSuggestionsForRemovedPresets: RemoveFromThermostatSuggestionsList failed with error "
                         "%" CHIP_ERROR_FORMAT,
                         err.Format());
            removalFailed = true;
            continue;
        }
        didRemoveAnEntry = true;
    }

    if (didRemoveAnEntry)
    {
        mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);
    }

    // A removal-phase delegate error leaves stale entries still present, so this cascade did not complete per the
    // documented contract: report false even though some entries may already have been removed.
    return !removalFailed;
}

bool ThermostatSuggestions::RemoveExpiredThermostatSuggestions()
{
    uint8_t numSuggestionsBeforeRemoval = mDelegate.GetNumberOfThermostatSuggestions();

    CHIP_ERROR err = RemoveExpiredSuggestions(mDelegate);

    // RemoveExpiredSuggestions() may have removed one or more entries before failing on a later one, so the list
    // may have changed even though it is reporting an error: check and notify before handling the error below.
    if (mDelegate.GetNumberOfThermostatSuggestions() != numSuggestionsBeforeRemoval)
    {
        mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);
    }

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "RemoveExpiredThermostatSuggestions: RemoveExpiredSuggestions failed with error %" CHIP_ERROR_FORMAT,
                     err.Format());
        return false;
    }

    return true;
}

void ThermostatSuggestions::ReEvaluateAndNotifyCurrentSuggestionChange(
    const DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> & currentBefore)
{
    bool alreadyNotifiedCurrentSuggestion = ReEvaluateCurrentSuggestion();
    if (alreadyNotifiedCurrentSuggestion)
    {
        return;
    }

    NotifyIfCurrentSuggestionChanged(currentBefore);
}

void ThermostatSuggestions::NotifyIfCurrentSuggestionChanged(
    const DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> & currentBefore)
{
    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentAfter;
    mDelegate.GetCurrentThermostatSuggestion(currentAfter);
    if (CurrentSuggestionChanged(currentBefore, currentAfter))
    {
        mCluster.NotifyAttributeChanged(CurrentThermostatSuggestion::Id);
    }
}

void ThermostatSuggestions::RemoveCurrentSuggestionIfPresetUnconfirmed()
{
    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> current;
    mDelegate.GetCurrentThermostatSuggestion(current);
    VerifyOrReturn(!current.IsNull());
    VerifyOrReturn(PresetHandleStillExists(mPresets.GetDelegate(), current.Value().GetPresetHandle()) != CHIP_NO_ERROR);

    Status status = RemoveFromThermostatSuggestionsList(mDelegate, current.Value().GetUniqueID());
    if (status != Status::Success)
    {
        ChipLogError(Zcl, "RemoveCurrentSuggestionIfPresetUnconfirmed: removal failed with status " ChipLogFormatIMStatus,
                     ChipLogValueIMStatus(status));
        return;
    }
    mCluster.NotifyAttributeChanged(Attributes::ThermostatSuggestions::Id);
}

void ThermostatSuggestions::OnPresetsCommitted()
{
    // RemoveFromThermostatSuggestionsList() nulls CurrentThermostatSuggestion, per its API contract, when the
    // removed entry was current. Snapshot it here so that if a cascade below removes it and nothing later replaces
    // it, the true transition can still be detected and reported: ReEvaluateCurrentSuggestion()'s own before/after
    // diff can't, since by the time it takes its "before" snapshot the cascades have already nulled the delegate's
    // state.
    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> currentBeforeCleanup;
    mDelegate.GetCurrentThermostatSuggestion(currentBeforeCleanup);

    // Delegate::ReEvaluateCurrentSuggestion() requires every expired suggestion to already be removed, so the
    // expiration cascade must run before re-evaluating, in addition to the removed-preset cascade.
    if (!RemoveThermostatSuggestionsForRemovedPresets() || !RemoveExpiredThermostatSuggestions())
    {
        // A cascade did not complete because of a delegate error, leaving potentially-stale suggestions in place. Skip
        // re-evaluation: it could otherwise pick a suggestion whose preset no longer exists or that has expired.
        // The partial cleanup that ran before the failure may already have removed the current suggestion, though,
        // and that real transition must still be reported rather than silently dropped.
        NotifyIfCurrentSuggestionChanged(currentBeforeCleanup);
        return;
    }

    ReEvaluateAndNotifyCurrentSuggestionChange(currentBeforeCleanup);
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
