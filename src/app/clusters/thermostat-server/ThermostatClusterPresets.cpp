/**
 *    Copyright (c) 2024-2025 Project CHIP Authors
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

#include "ThermostatClusterPresets.h"
#include "PresetStructWithOwnedMembers.h"
#include "ThermostatCluster.h"

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <lib/core/Optional.h>
#include <optional>
#include <platform/internal/CHIPDeviceLayerInternal.h>

using namespace chip::app::Clusters::Globals::Structs;
using namespace chip::app::Clusters::Thermostat::Attributes;
using namespace chip::app::Clusters::Thermostat::Structs;
using namespace chip::Protocols::InteractionModel;

namespace chip {
namespace app {
namespace Clusters {
namespace Thermostat {

namespace {

/**
 * @brief Check if a preset is valid.
 *
 * @param[in] preset The preset to check.
 *
 * @return true If the preset is valid i.e the PresetHandle (if not null) fits within size constraints and the presetScenario enum
 *         value is valid. Otherwise, return false.
 */
bool IsValidPresetEntry(const PresetStructWithOwnedMembers & preset)
{
    // Check that the preset handle is not too long.
    if (!preset.GetPresetHandle().IsNull() && preset.GetPresetHandle().Value().size() > kPresetHandleSize)
    {
        return false;
    }

    // Ensure we have a valid PresetScenario.
    return (preset.GetPresetScenario() != PresetScenarioEnum::kUnknownEnumValue);
}

/**
 * @brief Checks if the preset is built-in
 *
 * @param[in] preset The preset to check.
 *
 * @return true If the preset is built-in, false otherwise.
 */
bool IsBuiltIn(const PresetStructWithOwnedMembers & preset)
{
    return preset.GetBuiltIn().ValueOr(false);
}

/**
 * @brief Checks if the presets are matching i.e the presetHandles are the same.
 *
 * @param[in] preset The preset to check.
 * @param[in] presetToMatch The preset to match with.
 *
 * @return true If the presets match, false otherwise. If both preset handles are null, returns false
 */
bool PresetHandlesExistAndMatch(const PresetStructWithOwnedMembers & preset, const PresetStructWithOwnedMembers & presetToMatch)
{
    return !preset.GetPresetHandle().IsNull() && !presetToMatch.GetPresetHandle().IsNull() &&
        preset.GetPresetHandle().Value().data_equal(presetToMatch.GetPresetHandle().Value());
}

/**
 * @brief Finds an entry in the pending presets list that matches a preset.
 *        The presetHandle of the two presets must match.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] presetToMatch The preset to match with.
 * @param[out] found true if a matching entry was found in the pending presets list, false otherwise.
 *
 * @return CHIP_NO_ERROR if the pending presets list was searched successfully (whether or not a match was found), or the
 *         CHIP_ERROR returned by the delegate if the search could not be completed.
 */
CHIP_ERROR MatchingPendingPresetExists(ThermostatPresets::Delegate & delegate, const PresetStructWithOwnedMembers & presetToMatch,
                                       bool & found)
{
    found = false;
    for (uint8_t i = 0; true; i++)
    {
        PresetStructWithOwnedMembers preset;
        CHIP_ERROR err = delegate.GetPendingPresetAtIndex(i, preset);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "MatchingPendingPresetExists: GetPendingPresetAtIndex failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        if (PresetHandlesExistAndMatch(preset, presetToMatch))
        {
            found = true;
            return CHIP_NO_ERROR;
        }
    }
}

/**
 * @brief Finds and returns an entry in the Presets attribute list that matches
 *        a preset, if such an entry exists. The presetToMatch must have a preset handle.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] presetToMatch The preset to match with.
 * @param[out] matchingPreset The preset in the Presets attribute list that has the same PresetHandle as the presetToMatch. Only
 *                            valid if found is true.
 * @param[out] found true if a matching entry was found in the Presets attribute list, false otherwise.
 *
 * @return CHIP_NO_ERROR if the Presets attribute list was searched successfully (whether or not a match was found), or the
 *         CHIP_ERROR returned by the delegate if the search could not be completed.
 */
CHIP_ERROR GetMatchingPresetInPresets(ThermostatPresets::Delegate & delegate, const DataModel::Nullable<ByteSpan> & presetHandle,
                                      PresetStructWithOwnedMembers & matchingPreset, bool & found)
{
    found = false;
    VerifyOrReturnValue(!presetHandle.IsNull(), CHIP_NO_ERROR);

    for (uint8_t i = 0; true; i++)
    {
        CHIP_ERROR err = delegate.GetPresetAtIndex(i, matchingPreset);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "GetMatchingPresetInPresets: GetPresetAtIndex failed with error %" CHIP_ERROR_FORMAT, err.Format());
            return err;
        }

        if (!matchingPreset.GetPresetHandle().IsNull() && presetHandle.Value().data_equal(matchingPreset.GetPresetHandle().Value()))
        {
            found = true;
            return CHIP_NO_ERROR;
        }
    }
}

/**
 * @brief Gets the maximum number of presets allowed for a given preset scenario.
 *
 * @param[in]  delegate The delegate to use.
 * @param[in]  presetScenario The presetScenario to match with.
 * @param[out] count The maximum number of presets for the specified presetScenario
 * @return CHIP_NO_ERROR if the maximum number was determined, or an error if not
 */
CHIP_ERROR MaximumPresetScenarioCount(ThermostatPresets::Delegate & delegate, PresetScenarioEnum presetScenario, size_t & count)
{
    count = 0;
    for (uint8_t i = 0; true; i++)
    {
        PresetTypeStruct::Type presetType;
        auto err = delegate.GetPresetTypeAtIndex(i, presetType);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            return err;
        }
        if (presetType.presetScenario == presetScenario)
        {
            count = presetType.numberOfPresets;
            return CHIP_NO_ERROR;
        }
    }
    return CHIP_NO_ERROR;
}

/**
 * @brief Returns the count of preset entries in the pending presets list that have the matching presetHandle.
 * @param[in] delegate The delegate to use.
 * @param[in] presetHandleToMatch The preset handle to match.
 * @param[out] count Count of the number of presets found with the matching presetHandle. Only meaningful when the
 *             returned error is CHIP_NO_ERROR.
 *
 * @return CHIP_NO_ERROR if the pending presets list was scanned to completion, or the CHIP_ERROR returned by the delegate
 *         if the scan could not be completed.
 */
CHIP_ERROR CountPresetsInPendingListWithPresetHandle(ThermostatPresets::Delegate & delegate, const ByteSpan & presetHandleToMatch,
                                                     uint8_t & count)
{
    count = 0;
    for (uint8_t i = 0; true; i++)
    {
        PresetStructWithOwnedMembers preset;
        auto err = delegate.GetPendingPresetAtIndex(i, preset);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl,
                         "CountPresetsInPendingListWithPresetHandle: GetPendingPresetAtIndex failed with error "
                         "%" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        DataModel::Nullable<ByteSpan> presetHandle = preset.GetPresetHandle();
        if (!presetHandle.IsNull() && presetHandle.Value().data_equal(presetHandleToMatch))
        {
            count++;
        }
    }
}

/**
 * @brief Checks if the presetType for the given preset scenario supports name in the presetTypeFeatures bitmap.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] presetScenario The presetScenario to match with.
 *
 * @return true if the presetType for the given preset scenario supports name, false otherwise.
 */
bool PresetTypeSupportsNames(ThermostatPresets::Delegate & delegate, PresetScenarioEnum scenario)
{
    for (uint8_t i = 0; true; i++)
    {
        PresetTypeStruct::Type presetType;
        auto err = delegate.GetPresetTypeAtIndex(i, presetType);
        if (err != CHIP_NO_ERROR)
        {
            return false;
        }

        if (presetType.presetScenario == scenario)
        {
            return (presetType.presetTypeFeatures.Has(PresetTypeFeaturesBitmap::kSupportsNames));
        }
    }
    return false;
}

} // namespace

std::optional<DataModel::ActionReturnStatus> ThermostatPresets::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                              AttributeValueEncoder & encoder)
{

    switch (request.path.mAttributeId)
    {
    case PresetTypes::Id: {
        return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
            for (uint8_t i = 0; true; i++)
            {
                PresetTypeStruct::Type presetType;
                auto err = mDelegate.GetPresetTypeAtIndex(i, presetType);
                if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                {
                    return CHIP_NO_ERROR;
                }
                ReturnErrorOnFailure(err);
                ReturnErrorOnFailure(enc.Encode(presetType));
            }
        });
    }
    case NumberOfPresets::Id:
        return encoder.Encode(mDelegate.GetNumberOfPresets());
    case Presets::Id: {
        auto & subjectDescriptor = encoder.GetSubjectDescriptor();
        if (mAtomicWriteSession.InAtomicWrite(subjectDescriptor, request.path.mAttributeId))
        {
            return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
                for (uint8_t i = 0; true; i++)
                {
                    PresetStructWithOwnedMembers preset;
                    auto err = mDelegate.GetPendingPresetAtIndex(i, preset);
                    if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                    {
                        return CHIP_NO_ERROR;
                    }
                    ReturnErrorOnFailure(err);
                    ReturnErrorOnFailure(enc.Encode(preset));
                }
            });
        }
        return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
            for (uint8_t i = 0; true; i++)
            {
                PresetStructWithOwnedMembers preset;
                auto err = mDelegate.GetPresetAtIndex(i, preset);
                if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                {
                    return CHIP_NO_ERROR;
                }
                ReturnErrorOnFailure(err);
                ReturnErrorOnFailure(enc.Encode(preset));
            }
        });
    }
    case ActivePresetHandle::Id: {
        uint8_t buffer[kPresetHandleSize];
        MutableByteSpan activePresetHandleSpan(buffer);
        auto activePresetHandle = DataModel::MakeNullable(activePresetHandleSpan);
        ReturnErrorOnFailure(mDelegate.GetActivePresetHandle(activePresetHandle));
        return encoder.Encode(activePresetHandle);
    }
    default:
        return std::nullopt;
    }
}

std::optional<DataModel::ActionReturnStatus> ThermostatPresets::WriteAttribute(const DataModel::WriteAttributeRequest & request,
                                                                               AttributeValueDecoder & decoder)
{
    if (request.path.mAttributeId != Presets::Id)
    {
        return std::nullopt;
    }

    auto & subjectDescriptor = decoder.GetSubjectDescriptor();

    // Presets are not editable, return INVALID_IN_STATE.
    VerifyOrReturnError(mAtomicWriteSession.InAtomicWrite(std::make_optional(request.path.mAttributeId)),
                        CHIP_IM_GLOBAL_STATUS(InvalidInState), ChipLogError(Zcl, "Presets are not editable"));

    // OK, we're in an atomic write, make sure the requesting node is the same one that started the atomic write,
    // otherwise return BUSY.
    if (!mAtomicWriteSession.InAtomicWrite(subjectDescriptor, request.path.mAttributeId))
    {
        ChipLogError(Zcl, "Another node is editing presets. Server is busy. Try again later");
        return CHIP_IM_GLOBAL_STATUS(Busy);
    }

    // If the list operation is replace all, clear the existing pending list, iterate over the new presets list
    // and add to the pending presets list.
    if (!request.path.IsListOperation() || request.path.mListOp == ConcreteDataAttributePath::ListOperation::ReplaceAll)
    {
        // Clear the pending presets list
        mDelegate.ClearPendingPresetList();
        Presets::TypeInfo::DecodableType newPresetsList;
        ReturnErrorOnFailure(decoder.Decode(newPresetsList));

        // Iterate over the presets and call the delegate to append to the list of pending presets.
        auto iter = newPresetsList.begin();
        while (iter.Next())
        {
            const PresetStruct::Type & preset = iter.GetValue();
            ReturnErrorOnFailure(AppendPendingPreset(preset));
        }
        return iter.GetStatus();
    }

    // If the list operation is AppendItem, call the delegate to append the item to the list of pending presets.
    if (request.path.mListOp == ConcreteDataAttributePath::ListOperation::AppendItem)
    {
        PresetStruct::Type preset;
        ReturnErrorOnFailure(decoder.Decode(preset));
        return AppendPendingPreset(preset);
    }
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

std::optional<DataModel::ActionReturnStatus> ThermostatPresets::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                              TLV::TLVReader & input_arguments,
                                                                              CommandHandler * handler)
{

    if (request.path.mCommandId == Commands::SetActivePresetRequest::Id)
    {
        Commands::SetActivePresetRequest::DecodableType request_data;
        ReturnErrorOnFailure(request_data.Decode(input_arguments));
        return SetActivePreset(request_data.presetHandle);
    }

    return std::nullopt;
}

std::optional<Status> ThermostatPresets::OnAtomicWriteBegin(AttributeId attributeId)
{
    if (attributeId == Presets::Id)
    {
        mDelegate.InitializePendingPresets();
        return Status::Success;
    }
    return std::nullopt;
}

std::optional<Status> ThermostatPresets::OnAtomicWritePrecommit(AttributeId attributeId)
{
    if (attributeId == Presets::Id)
    {
        return PrecommitPresets();
    }
    return std::nullopt;
}

std::optional<Status> ThermostatPresets::OnAtomicWriteCommit(AttributeId attributeId)
{
    if (attributeId == Presets::Id)
    {
        ClusterStatusCode status(mDelegate.CommitPendingPresets());
        if (status.IsSuccess())
        {
            mCluster.NotifyAttributeChanged(attributeId);
        }
        return status.GetStatus();
    }
    return std::nullopt;
}

std::optional<Status> ThermostatPresets::OnAtomicWriteRollback(AttributeId attributeId)
{
    if (attributeId == Presets::Id)
    {
        mDelegate.ClearPendingPresetList();
        return Status::Success;
    }
    return std::nullopt;
}

std::optional<System::Clock::Milliseconds16> ThermostatPresets::GetMaxAtomicWriteTimeout(AttributeId attributeId)
{
    return mDelegate.GetMaxAtomicWriteTimeout(attributeId);
}

/**
 * @brief Checks if the given preset handle is present in the presets attribute
 * @param[in] presetHandleToMatch The preset handle to match with.
 * @param[out] found true if the given preset handle is present in the presets attribute list, false otherwise. Only
 *             meaningful when the returned error is CHIP_NO_ERROR.
 *
 * @return CHIP_NO_ERROR if the presets attribute list was searched successfully (whether or not a match was found), or the
 *         CHIP_ERROR returned by the delegate if the search could not be completed.
 */
CHIP_ERROR ThermostatPresets::IsPresetHandlePresentInPresets(const ByteSpan & presetHandleToMatch, bool & found)
{
    found = false;
    PresetStructWithOwnedMembers matchingPreset;
    for (uint8_t i = 0; true; i++)
    {
        CHIP_ERROR err = mDelegate.GetPresetAtIndex(i, matchingPreset);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }

        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "IsPresetHandlePresentInPresets: GetPresetAtIndex failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        if (!matchingPreset.GetPresetHandle().IsNull() && matchingPreset.GetPresetHandle().Value().data_equal(presetHandleToMatch))
        {
            found = true;
            return CHIP_NO_ERROR;
        }
    }
}

CHIP_ERROR ThermostatPresets::IsPresetHandlePresentInPresetsOrPending(const ByteSpan & presetHandleToMatch, bool & found)
{
    found = false;
    if (mAtomicWriteSession.InAtomicWrite(std::make_optional(Presets::Id)))
    {
        uint8_t count = 0;
        ReturnErrorOnFailure(CountPresetsInPendingListWithPresetHandle(mDelegate, presetHandleToMatch, count));
        found = (count > 0);
        return CHIP_NO_ERROR;
    }
    return IsPresetHandlePresentInPresets(presetHandleToMatch, found);
}

Status ThermostatPresets::SetActivePreset(DataModel::Nullable<ByteSpan> presetHandle)
{
    // If the preset handle passed in the command is not present in the Presets attribute, return INVALID_COMMAND.
    if (!presetHandle.IsNull())
    {
        bool present   = false;
        CHIP_ERROR err = IsPresetHandlePresentInPresets(presetHandle.Value(), present);
        if (err != CHIP_NO_ERROR)
        {
            // A real delegate error while searching must not be reported as InvalidCommand.
            ChipLogError(Zcl, "SetActivePreset: IsPresetHandlePresentInPresets failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return StatusIB(err).mStatus;
        }
        if (!present)
        {
            return Status::InvalidCommand;
        }
    }

    uint8_t buffer[kPresetHandleSize];
    MutableByteSpan activePresetHandleSpan(buffer);
    auto activePresetHandle = DataModel::MakeNullable(activePresetHandleSpan);
    Optional<DataModel::Nullable<ByteSpan>> oldPresetHandle;
    CHIP_ERROR err = mDelegate.GetActivePresetHandle(activePresetHandle);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to get ActivePresetHandle with error %" CHIP_ERROR_FORMAT, err.Format());
    }
    else
    {
        if (activePresetHandle.IsNull())
        {
            oldPresetHandle.SetValue(DataModel::NullNullable);
        }
        else
        {
            oldPresetHandle.SetValue(ByteSpan(activePresetHandle.Value()));
        }
    }

    err = mDelegate.SetActivePresetHandle(presetHandle);

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to set ActivePresetHandle with error %" CHIP_ERROR_FORMAT, err.Format());
        return StatusIB(err).mStatus;
    }

    return NotifyActivePresetHandleChanged(oldPresetHandle, presetHandle);
}

Status ThermostatPresets::NotifyActivePresetHandleChanged(Optional<DataModel::Nullable<ByteSpan>> previousPresetHandle,
                                                          DataModel::Nullable<ByteSpan> newPresetHandle)
{
    mCluster.NotifyAttributeChanged(ActivePresetHandle::Id);
    mCluster.GenerateActivePresetChangeEvent(previousPresetHandle, newPresetHandle);

    // Apply the preset's setpoints to the occupied setpoint range now that it's active. The active handle has
    // already changed at this point, so a failure here is reported to the caller but does not roll back the
    // handle: the preset's setpoints were already validated when the preset was added/committed, so this is not
    // expected to fail in practice.
    return ApplyActivePresetSetpoints(newPresetHandle);
}

Status ThermostatPresets::ApplyActivePresetSetpoints(DataModel::Nullable<ByteSpan> presetHandle)
{
    if (presetHandle.IsNull())
    {
        return Status::Success;
    }

    PresetStructWithOwnedMembers matchingPreset;
    bool found     = false;
    CHIP_ERROR err = GetMatchingPresetInPresets(mDelegate, presetHandle, matchingPreset, found);
    if (err != CHIP_NO_ERROR)
    {
        return StatusIB(err).mStatus;
    }
    if (!found)
    {
        return Status::Success;
    }

    auto status = mCluster.ApplyActiveSetpoints(matchingPreset.GetHeatingSetpoint(), matchingPreset.GetCoolingSetpoint());
    if (status != Status::Success)
    {
        ChipLogError(Zcl, "ApplyActivePresetSetpoints: failed to apply preset setpoints with status 0x%02x", to_underlying(status));
    }
    return status;
}

CHIP_ERROR ThermostatPresets::AppendPendingPreset(const PresetStruct::Type & newPreset)
{
    PresetStructWithOwnedMembers preset = newPreset;
    if (!IsValidPresetEntry(preset))
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    if (preset.GetPresetHandle().IsNull())
    {
        if (IsBuiltIn(preset))
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }
        // Force to be false, if passed as null
        preset.SetBuiltIn(false);
    }
    else
    {
        // Per spec we need to check that:
        // (a) There is an existing non-pending preset with this handle.
        PresetStructWithOwnedMembers matchingPreset;
        bool found = false;
        ReturnErrorOnFailure(GetMatchingPresetInPresets(mDelegate, preset.GetPresetHandle().Value(), matchingPreset, found));
        if (!found)
        {
            return CHIP_IM_GLOBAL_STATUS(NotFound);
        }

        // (b) There is no existing pending preset with this handle.
        uint8_t pendingCountWithHandle = 0;
        ReturnErrorOnFailure(
            CountPresetsInPendingListWithPresetHandle(mDelegate, preset.GetPresetHandle().Value(), pendingCountWithHandle));
        if (pendingCountWithHandle > 0)
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }

        const auto & presetBuiltIn         = preset.GetBuiltIn();
        const auto & matchingPresetBuiltIn = matchingPreset.GetBuiltIn();
        // (c)/(d) The built-in fields do not have a mismatch.
        if (presetBuiltIn.IsNull())
        {
            if (matchingPresetBuiltIn.IsNull())
            {
                // This really shouldn't happen; internal presets should alway have built-in set
                return CHIP_IM_GLOBAL_STATUS(InvalidInState);
            }
            preset.SetBuiltIn(matchingPresetBuiltIn.Value());
        }
        else
        {
            if (matchingPresetBuiltIn.IsNull())
            {
                // This really shouldn't happen; internal presets should alway have built-in set
                return CHIP_IM_GLOBAL_STATUS(InvalidInState);
            }
            if (presetBuiltIn.Value() != matchingPresetBuiltIn.Value())
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }
    }

    size_t maximumPresetCount         = mDelegate.GetNumberOfPresets();
    size_t maximumPresetScenarioCount = 0;
    if (MaximumPresetScenarioCount(mDelegate, preset.GetPresetScenario(), maximumPresetScenarioCount) != CHIP_NO_ERROR)
    {
        // This is not a supported preset scenario
        return CHIP_IM_GLOBAL_STATUS(InvalidInState);
    }

    if (maximumPresetScenarioCount == 0)
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    if (preset.GetName().HasValue() && !PresetTypeSupportsNames(mDelegate, preset.GetPresetScenario()))
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    // Before adding this preset to the pending presets, if the expected length of the pending presets' list
    // exceeds the total number of presets supported, return RESOURCE_EXHAUSTED. Note that the preset has not been appended yet.

    // We're going to append this preset, so let's assume a count as though it had already been inserted
    size_t presetCount         = 1;
    size_t presetScenarioCount = 1;
    for (uint8_t i = 0; true; i++)
    {
        PresetStructWithOwnedMembers otherPreset;
        CHIP_ERROR err = mDelegate.GetPendingPresetAtIndex(i, otherPreset);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            break;
        }
        if (err != CHIP_NO_ERROR)
        {
            return CHIP_IM_GLOBAL_STATUS(InvalidInState);
        }
        presetCount++;
        if (preset.GetPresetScenario() == otherPreset.GetPresetScenario())
        {
            presetScenarioCount++;
        }
    }

    if (presetCount > maximumPresetCount)
    {
        ChipLogError(Zcl, "Preset count exceeded %u: %u ", static_cast<unsigned>(maximumPresetCount),
                     static_cast<unsigned>(presetCount));
        return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    }

    if (presetScenarioCount > maximumPresetScenarioCount)
    {
        ChipLogError(Zcl, "Preset scenario count exceeded %u: %u ", static_cast<unsigned>(maximumPresetScenarioCount),
                     static_cast<unsigned>(presetScenarioCount));
        return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    }

    return mDelegate.AppendToPendingPresetList(preset);
}

Status ThermostatPresets::PrecommitPresets()
{

    CHIP_ERROR err = CHIP_NO_ERROR;

    // For each preset in the presets attribute, check that the matching preset in the pending presets list does not
    // violate any spec constraints.
    for (uint8_t i = 0; true; i++)
    {
        PresetStructWithOwnedMembers preset;
        err = mDelegate.GetPresetAtIndex(i, preset);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            break;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "PrecommitPresets: GetPresetAtIndex failed with error %" CHIP_ERROR_FORMAT, err.Format());
            return Status::InvalidInState;
        }

        bool found = false;
        err        = MatchingPendingPresetExists(mDelegate, preset, found);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "PrecommitPresets: MatchingPendingPresetExists failed with error %" CHIP_ERROR_FORMAT, err.Format());
            return Status::InvalidInState;
        }

        // If a built in preset in the Presets attribute list is removed and not found in the pending presets list, return
        // CONSTRAINT_ERROR.
        if (IsBuiltIn(preset) && !found)
        {
            return Status::ConstraintError;
        }

        // If a removed preset is referenced by any schedule or schedule transition, return INVALID_IN_STATE.
        if (!found && !preset.GetPresetHandle().IsNull())
        {
            bool inUse = false;
            err        = mCluster.IsPresetHandleInUseBySchedules(preset.GetPresetHandle().Value(), inUse);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(Zcl, "PrecommitPresets: IsPresetHandleInUseBySchedules failed with error %" CHIP_ERROR_FORMAT,
                             err.Format());
                return Status::InvalidInState;
            }
            if (inUse)
            {
                return Status::InvalidInState;
            }
        }
    }

    // If there is an ActivePresetHandle set, find the preset in the pending presets list that matches the ActivePresetHandle
    // attribute. If a preset is not found with the same presetHandle, return INVALID_IN_STATE. If there is no ActivePresetHandle
    // attribute set, continue with other checks.
    uint8_t buffer[kPresetHandleSize];
    MutableByteSpan activePresetHandleSpan(buffer);
    auto activePresetHandle = DataModel::MakeNullable(activePresetHandleSpan);

    err = mDelegate.GetActivePresetHandle(activePresetHandle);

    if (err != CHIP_NO_ERROR)
    {
        return Status::InvalidInState;
    }

    if (!activePresetHandle.IsNull())
    {
        uint8_t count = 0;
        err           = CountPresetsInPendingListWithPresetHandle(mDelegate, activePresetHandle.Value(), count);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "PrecommitPresets: CountPresetsInPendingListWithPresetHandle failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return Status::InvalidInState;
        }
        if (count == 0)
        {
            return Status::InvalidInState;
        }
    }

    auto setpoints  = mCluster.GetSetpoints();
    auto heatLimits = setpoints.GetLimits(SystemModeEnum::kHeat);
    auto coolLimits = setpoints.GetLimits(SystemModeEnum::kCool);

    // For each preset in the pending presets list, check that the preset does not violate any spec constraints.
    for (uint8_t i = 0; true; i++)
    {
        PresetStructWithOwnedMembers pendingPreset;
        err = mDelegate.GetPendingPresetAtIndex(i, pendingPreset);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            break;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "PrecommitPresets: GetPendingPresetAtIndex failed with error %" CHIP_ERROR_FORMAT, err.Format());
            return Status::InvalidInState;
        }

        // Enforce the Setpoint Limits for both the cooling and heating setpoints in the pending preset.
        // TODO: This code does not work, because it's modifying our temporary copy.
        Optional<int16_t> coolingSetpoint = pendingPreset.GetCoolingSetpoint();
        if (coolingSetpoint.HasValue())
        {
            pendingPreset.SetCoolingSetpoint(MakeOptional(coolLimits.Clamp(coolingSetpoint.Value())));
        }

        Optional<int16_t> heatingSetpoint = pendingPreset.GetHeatingSetpoint();
        if (heatingSetpoint.HasValue())
        {
            pendingPreset.SetHeatingSetpoint(MakeOptional(heatLimits.Clamp(heatingSetpoint.Value())));
        }
    }

    return Status::Success;
}

CHIP_ERROR ThermostatPresets::Attributes(const ConcreteClusterPath & path,
                                         ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    return builder.AppendElements({
        PresetTypes::kMetadataEntry,
        NumberOfPresets::kMetadataEntry,
        ActivePresetHandle::kMetadataEntry,
        Presets::kMetadataEntry,
    });
}

} // namespace Thermostat
} // namespace Clusters
} // namespace app
} // namespace chip
