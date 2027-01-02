/**
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include "ThermostatClusterSchedules.h"
#include "ScheduleStructWithOwnedMembers.h"
#include "ThermostatCluster.h"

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
 * @brief Check if a schedule is valid.
 *
 * @param[in] schedule The schedule to check.
 *
 * @return true If the schedule is valid i.e the ScheduleHandle (if not null) fits within size constraints and the systemMode
 *         enum value is valid. Otherwise, return false.
 */
bool IsValidScheduleEntry(const ScheduleStructWithOwnedMembers & schedule)
{
    // Check that the schedule handle is not too long.
    if (!schedule.GetScheduleHandle().IsNull() && schedule.GetScheduleHandle().Value().size() > kScheduleHandleSize)
    {
        return false;
    }

    // Ensure we have a valid SystemMode for schedules (Auto, Heat, or Cool).
    switch (schedule.GetSystemMode())
    {
    case SystemModeEnum::kAuto:
    case SystemModeEnum::kCool:
    case SystemModeEnum::kHeat:
        return true;
    default:
        return false;
    }
}

/**
 * @brief Checks if the schedule is built-in
 *
 * @param[in] schedule The schedule to check.
 *
 * @return true If the schedule is built-in, false otherwise.
 */
bool IsBuiltIn(const ScheduleStructWithOwnedMembers & schedule)
{
    return schedule.GetBuiltIn().ValueOr(false);
}

/**
 * @brief Checks if the schedules are matching i.e the scheduleHandles are the same.
 *
 * @param[in] schedule The schedule to check.
 * @param[in] scheduleToMatch The schedule to match with.
 *
 * @return true If the schedules match, false otherwise. If both schedule handles are null, returns false
 */
bool ScheduleHandlesExistAndMatch(const ScheduleStructWithOwnedMembers & schedule,
                                  const ScheduleStructWithOwnedMembers & scheduleToMatch)
{
    return !schedule.GetScheduleHandle().IsNull() && !scheduleToMatch.GetScheduleHandle().IsNull() &&
        schedule.GetScheduleHandle().Value().data_equal(scheduleToMatch.GetScheduleHandle().Value());
}

/**
 * @brief Finds an entry in the pending schedules list that matches a schedule.
 *        The scheduleHandle of the two schedules must match.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] scheduleToMatch The schedule to match with.
 * @param[out] found true if a matching entry was found in the pending schedules list, false otherwise.
 *
 * @return CHIP_NO_ERROR if the pending schedules list was searched successfully (whether or not a match was found), or the
 *         CHIP_ERROR returned by the delegate if the search could not be completed.
 */
CHIP_ERROR MatchingPendingScheduleExists(ThermostatSchedules::Delegate & delegate,
                                         const ScheduleStructWithOwnedMembers & scheduleToMatch, bool & found)
{
    found = false;
    for (uint8_t i = 0; true; i++)
    {
        ScheduleStructWithOwnedMembers schedule;
        CHIP_ERROR err = delegate.GetPendingScheduleAtIndex(i, schedule);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "MatchingPendingScheduleExists: GetPendingScheduleAtIndex failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        if (ScheduleHandlesExistAndMatch(schedule, scheduleToMatch))
        {
            found = true;
            return CHIP_NO_ERROR;
        }
    }
}

/**
 * @brief Finds and returns an entry in the Schedules attribute list that matches
 *        a schedule, if such an entry exists. The scheduleHandle must not be null.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] scheduleHandle The schedule handle to match with.
 * @param[out] matchingSchedule The schedule in the Schedules attribute list that has the same ScheduleHandle as scheduleHandle.
 *             Only meaningful when the returned error is CHIP_NO_ERROR and found is true.
 * @param[out] found true if a matching entry was found in the schedules attribute list, false otherwise.
 *
 * @return CHIP_NO_ERROR if the schedules attribute list was searched successfully (whether or not a match was found), or the
 *         CHIP_ERROR returned by the delegate if the search could not be completed.
 */
CHIP_ERROR GetMatchingScheduleInSchedules(ThermostatSchedules::Delegate & delegate, const ByteSpan & scheduleHandle,
                                          ScheduleStructWithOwnedMembers & matchingSchedule, bool & found)
{
    found = false;
    for (uint8_t i = 0; true; i++)
    {
        CHIP_ERROR err = delegate.GetScheduleAtIndex(i, matchingSchedule);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "GetMatchingScheduleInSchedules: GetScheduleAtIndex failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        if (!matchingSchedule.GetScheduleHandle().IsNull() &&
            scheduleHandle.data_equal(matchingSchedule.GetScheduleHandle().Value()))
        {
            found = true;
            return CHIP_NO_ERROR;
        }
    }
}

/**
 * @brief Gets the maximum number of schedules allowed for a given system mode.
 *
 * @param[in]  delegate The delegate to use.
 * @param[in]  systemMode The systemMode to match with.
 * @param[out] count The maximum number of schedules for the specified systemMode.
 * @return CHIP_NO_ERROR if the maximum number was determined, or an error if not
 */
CHIP_ERROR MaximumScheduleTypeCount(ThermostatSchedules::Delegate & delegate, SystemModeEnum systemMode, size_t & count)
{
    count = 0;
    for (uint8_t i = 0; true; i++)
    {
        ScheduleTypeStruct::Type scheduleType;
        auto err = delegate.GetScheduleTypeAtIndex(i, scheduleType);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            // We exhausted the list trying to find the system mode
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            return err;
        }
        if (scheduleType.systemMode == systemMode)
        {
            count = scheduleType.numberOfSchedules;
            return CHIP_NO_ERROR;
        }
    }
    return CHIP_NO_ERROR;
}

/**
 * @brief Returns the count of schedule entries in the pending schedules list that have the matching scheduleHandle.
 * @param[in] delegate The delegate to use.
 * @param[in] scheduleHandleToMatch The schedule handle to match.
 * @param[out] count Count of the number of schedules found with the matching scheduleHandle. Only meaningful when the
 *             returned error is CHIP_NO_ERROR.
 *
 * @return CHIP_NO_ERROR if the pending schedules list was scanned to completion, or the CHIP_ERROR returned by the delegate
 *         if the scan could not be completed.
 */
CHIP_ERROR CountSchedulesInPendingListWithScheduleHandle(ThermostatSchedules::Delegate & delegate,
                                                         const ByteSpan & scheduleHandleToMatch, uint8_t & count)
{
    count = 0;
    for (uint8_t i = 0; true; i++)
    {
        ScheduleStructWithOwnedMembers schedule;
        auto err = delegate.GetPendingScheduleAtIndex(i, schedule);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl,
                         "CountSchedulesInPendingListWithScheduleHandle: GetPendingScheduleAtIndex failed with error "
                         "%" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        DataModel::Nullable<ByteSpan> scheduleHandle = schedule.GetScheduleHandle();
        if (!scheduleHandle.IsNull() && scheduleHandle.Value().data_equal(scheduleHandleToMatch))
        {
            count++;
        }
    }
}

/**
 * @brief Gets the scheduleTypeFeatures bitmap for the given system mode.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] systemMode The systemMode to match with.
 * @param[out] scheduleTypeFeatures The scheduleTypeFeatures bitmap for the matching scheduleType, or cleared if not found.
 *
 * @return CHIP_NO_ERROR if the scheduleType list was scanned to completion, or the CHIP_ERROR returned by the delegate
 *         if the scan could not be completed.
 */
CHIP_ERROR GetScheduleTypeFeatures(ThermostatSchedules::Delegate & delegate, SystemModeEnum systemMode,
                                   BitMask<ScheduleTypeFeaturesBitmap> & scheduleTypeFeatures)
{
    scheduleTypeFeatures.ClearAll();
    for (uint8_t i = 0; true; i++)
    {
        ScheduleTypeStruct::Type scheduleType;
        auto err = delegate.GetScheduleTypeAtIndex(i, scheduleType);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            // We exhausted the list trying to find the system mode
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            return err;
        }

        if (scheduleType.systemMode == systemMode)
        {
            scheduleTypeFeatures = scheduleType.scheduleTypeFeatures;
            return CHIP_NO_ERROR;
        }
    }
}

/**
 * @brief Validates the transitions of a schedule against specification constraints.
 *
 * @param[in] cluster The ThermostatClusterBase instance.
 * @param[in] schedule The schedule whose transitions are to be validated.
 * @param[in] scheduleTypeFeatures The ScheduleTypeFeaturesBitmap for the schedule's SystemMode.
 *
 * @return CHIP_NO_ERROR if all transitions are valid, or CHIP_IM_GLOBAL_STATUS(ConstraintError) if any constraint is violated.
 */
CHIP_ERROR ValidateScheduleTransitions(ThermostatClusterBase & cluster, const ScheduleStructWithOwnedMembers & schedule,
                                       BitMask<ScheduleTypeFeaturesBitmap> scheduleTypeFeatures)
{
    const auto transitions = schedule.GetTransitions();
    if (transitions.empty())
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    static constexpr uint8_t kValidDaysMask =
        static_cast<uint8_t>(to_underlying(ScheduleDayOfWeekBitmap::kSunday) | to_underlying(ScheduleDayOfWeekBitmap::kMonday) |
                             to_underlying(ScheduleDayOfWeekBitmap::kTuesday) | to_underlying(ScheduleDayOfWeekBitmap::kWednesday) |
                             to_underlying(ScheduleDayOfWeekBitmap::kThursday) | to_underlying(ScheduleDayOfWeekBitmap::kFriday) |
                             to_underlying(ScheduleDayOfWeekBitmap::kSaturday));

    auto setpoints        = cluster.GetSetpoints();
    const auto heatLimits = setpoints.GetLimits(SystemModeEnum::kHeat);
    const auto coolLimits = setpoints.GetLimits(SystemModeEnum::kCool);

    for (size_t i = 0; i < transitions.size(); i++)
    {
        const auto & transition = transitions[i];

        // DayOfWeek must have at least one valid day bit set and must not have Vacation (kAway) or unknown bits set.
        if (transition.dayOfWeek.Raw() == 0 || (transition.dayOfWeek.Raw() & ~kValidDaysMask) != 0)
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }

        // TransitionTime constraint is 0..1439.
        if (transition.transitionTime > 1439)
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }

        // No two transitions in the same schedule may have the same TransitionTime and overlapping DayOfWeek bits.
        for (size_t prevIdx = 0; prevIdx < i; prevIdx++)
        {
            const auto & prevTransition = transitions[prevIdx];
            if (prevTransition.transitionTime == transition.transitionTime && prevTransition.dayOfWeek.HasAny(transition.dayOfWeek))
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        if (transition.presetHandle.HasValue())
        {
            if (!scheduleTypeFeatures.Has(ScheduleTypeFeaturesBitmap::kSupportsPresets))
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }

            bool presetPresent = false;
            ReturnErrorOnFailure(cluster.IsPresetHandlePresent(transition.presetHandle.Value(), presetPresent));
            if (!presetPresent)
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }

            // If PresetHandle is provided on a transition, SystemMode, CoolingSetpoint, and HeatingSetpoint SHALL NOT be provided.
            if (transition.systemMode.HasValue() || transition.coolingSetpoint.HasValue() || transition.heatingSetpoint.HasValue())
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        if (transition.systemMode.HasValue() || transition.coolingSetpoint.HasValue() || transition.heatingSetpoint.HasValue())
        {
            if (!scheduleTypeFeatures.Has(ScheduleTypeFeaturesBitmap::kSupportsSetpoints))
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        if (transition.systemMode.HasValue())
        {
            const SystemModeEnum transMode = transition.systemMode.Value();

            switch (transMode)
            {
            case SystemModeEnum::kOff:
                if (!scheduleTypeFeatures.Has(ScheduleTypeFeaturesBitmap::kSupportsOff))
                {
                    return CHIP_IM_GLOBAL_STATUS(ConstraintError);
                }
                break;
            case SystemModeEnum::kHeat:
                if (!cluster.Features().Has(Feature::kHeating))
                {
                    return CHIP_IM_GLOBAL_STATUS(ConstraintError);
                }
                break;
            case SystemModeEnum::kCool:
                if (!cluster.Features().Has(Feature::kCooling))
                {
                    return CHIP_IM_GLOBAL_STATUS(ConstraintError);
                }
                break;
            case SystemModeEnum::kAuto:
                if (!cluster.Features().Has(Feature::kAutoMode))
                {
                    return CHIP_IM_GLOBAL_STATUS(ConstraintError);
                }
                break;
            default:
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        const SystemModeEnum effectiveMode = transition.systemMode.ValueOr(schedule.GetSystemMode());
        const bool hasPreset               = transition.presetHandle.HasValue() || schedule.GetPresetHandle().HasValue();

        if (!hasPreset)
        {
            if ((effectiveMode == SystemModeEnum::kHeat || effectiveMode == SystemModeEnum::kAuto) &&
                !transition.heatingSetpoint.HasValue())
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
            if ((effectiveMode == SystemModeEnum::kCool || effectiveMode == SystemModeEnum::kAuto) &&
                !transition.coolingSetpoint.HasValue())
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        if (transition.heatingSetpoint.HasValue())
        {
            if ((effectiveMode != SystemModeEnum::kHeat && effectiveMode != SystemModeEnum::kAuto) ||
                !heatLimits.Valid(transition.heatingSetpoint.Value()))
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        if (transition.coolingSetpoint.HasValue())
        {
            if ((effectiveMode != SystemModeEnum::kCool && effectiveMode != SystemModeEnum::kAuto) ||
                !coolLimits.Valid(transition.coolingSetpoint.Value()))
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }

        if (transition.heatingSetpoint.HasValue() && transition.coolingSetpoint.HasValue())
        {
            if ((transition.coolingSetpoint.Value() - transition.heatingSetpoint.Value()) < setpoints.deadBand)
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }
    }

    return CHIP_NO_ERROR;
}

/**
 * @brief Checks that a schedule does not have more transitions on any single day than the NumberOfScheduleTransitionPerDay
 *        attribute allows.
 *
 * @param[in] delegate The delegate to use.
 * @param[in] schedule The schedule to check.
 *
 * @return CHIP_NO_ERROR if the schedule does not violate the per-day transition limit, or an IM status error if it does.
 */
CHIP_ERROR ValidateTransitionsPerDay(ThermostatSchedules::Delegate & delegate, const ScheduleStructWithOwnedMembers & schedule)
{
    auto perDayLimit = delegate.GetNumberOfScheduleTransitionsPerDay();
    if (perDayLimit.IsNull())
    {
        // No per-day limit is configured.
        return CHIP_NO_ERROR;
    }

    static constexpr ScheduleDayOfWeekBitmap kDays[] = {
        ScheduleDayOfWeekBitmap::kSunday,    ScheduleDayOfWeekBitmap::kMonday,   ScheduleDayOfWeekBitmap::kTuesday,
        ScheduleDayOfWeekBitmap::kWednesday, ScheduleDayOfWeekBitmap::kThursday, ScheduleDayOfWeekBitmap::kFriday,
        ScheduleDayOfWeekBitmap::kSaturday,  ScheduleDayOfWeekBitmap::kAway,
    };

    for (auto day : kDays)
    {
        size_t count = 0;
        for (const auto & transition : schedule.GetTransitions())
        {
            if (transition.dayOfWeek.Has(day))
            {
                count++;
            }
        }
        if (count > perDayLimit.Value())
        {
            return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
        }
    }
    return CHIP_NO_ERROR;
}

} // namespace

CHIP_ERROR ThermostatSchedules::Startup()
{
    for (uint8_t i = 0; true; i++)
    {
        ScheduleTypeStruct::Type scheduleType;
        CHIP_ERROR err = mDelegate.GetScheduleTypeAtIndex(i, scheduleType);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        ReturnErrorOnFailure(err);

        for (uint8_t j = 0; j < i; j++)
        {
            ScheduleTypeStruct::Type otherType;
            ReturnErrorOnFailure(mDelegate.GetScheduleTypeAtIndex(j, otherType));
            if (scheduleType.systemMode == otherType.systemMode)
            {
                ChipLogError(Zcl, "ScheduleTypes has more than one entry for SystemMode %u",
                             to_underlying(scheduleType.systemMode));
                return CHIP_ERROR_DUPLICATE_KEY_ID;
            }
        }
    }
}

std::optional<DataModel::ActionReturnStatus> ThermostatSchedules::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                                AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case ScheduleTypes::Id: {
        return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
            for (uint8_t i = 0; true; i++)
            {
                ScheduleTypeStruct::Type scheduleType;
                auto err = mDelegate.GetScheduleTypeAtIndex(i, scheduleType);
                if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                {
                    return CHIP_NO_ERROR;
                }
                ReturnErrorOnFailure(err);
                ReturnErrorOnFailure(enc.Encode(scheduleType));
            }
        });
    }
    case NumberOfSchedules::Id:
        return encoder.Encode(mDelegate.GetNumberOfSchedules());
    case NumberOfScheduleTransitions::Id:
        return encoder.Encode(mDelegate.GetNumberOfScheduleTransitions());
    case NumberOfScheduleTransitionPerDay::Id:
        return encoder.Encode(mDelegate.GetNumberOfScheduleTransitionsPerDay());
    case Schedules::Id: {
        auto & subjectDescriptor = encoder.GetSubjectDescriptor();
        if (mAtomicWriteSession.InAtomicWrite(subjectDescriptor, request.path.mAttributeId))
        {
            return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
                for (uint8_t i = 0; true; i++)
                {
                    ScheduleStructWithOwnedMembers schedule;
                    auto err = mDelegate.GetPendingScheduleAtIndex(i, schedule);
                    if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                    {
                        return CHIP_NO_ERROR;
                    }
                    ReturnErrorOnFailure(err);
                    ReturnErrorOnFailure(enc.Encode(schedule));
                }
            });
        }
        return encoder.EncodeList([this](const auto & enc) -> CHIP_ERROR {
            for (uint8_t i = 0; true; i++)
            {
                ScheduleStructWithOwnedMembers schedule;
                auto err = mDelegate.GetScheduleAtIndex(i, schedule);
                if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
                {
                    return CHIP_NO_ERROR;
                }
                ReturnErrorOnFailure(err);
                ReturnErrorOnFailure(enc.Encode(schedule));
            }
        });
    }
    case ActiveScheduleHandle::Id: {
        uint8_t buffer[kScheduleHandleSize];
        MutableByteSpan activeScheduleHandleSpan(buffer);
        auto activeScheduleHandle = DataModel::MakeNullable(activeScheduleHandleSpan);
        ReturnErrorOnFailure(mDelegate.GetActiveScheduleHandle(activeScheduleHandle));
        return encoder.Encode(activeScheduleHandle);
    }
    default:
        return std::nullopt;
    }
}

std::optional<DataModel::ActionReturnStatus> ThermostatSchedules::WriteAttribute(const DataModel::WriteAttributeRequest & request,
                                                                                 AttributeValueDecoder & decoder)
{
    if (request.path.mAttributeId != Schedules::Id)
    {
        return std::nullopt;
    }

    auto & subjectDescriptor = decoder.GetSubjectDescriptor();

    // Schedules are only writable by the client with an open atomic write on Schedules, return INVALID_IN_STATE otherwise.
    VerifyOrReturnError(mAtomicWriteSession.InAtomicWrite(subjectDescriptor, request.path.mAttributeId),
                        CHIP_IM_GLOBAL_STATUS(InvalidInState),
                        ChipLogError(Zcl, "Schedules are not writable outside of an atomic write for this client"));

    // If the list operation is replace all, clear the existing pending list, iterate over the new schedules list
    // and add to the pending schedules list.
    if (!request.path.IsListOperation() || request.path.mListOp == ConcreteDataAttributePath::ListOperation::ReplaceAll)
    {
        // Clear the pending schedules list
        mDelegate.ClearPendingScheduleList();
        Schedules::TypeInfo::DecodableType newSchedulesList;
        ReturnErrorOnFailure(decoder.Decode(newSchedulesList));

        // Iterate over the schedules and call the delegate to append to the list of pending schedules.
        auto iter = newSchedulesList.begin();
        while (iter.Next())
        {
            const ScheduleStruct::DecodableType & schedule = iter.GetValue();
            ReturnErrorOnFailure(AppendPendingSchedule(schedule));
        }
        return iter.GetStatus();
    }

    // If the list operation is AppendItem, call the delegate to append the item to the list of pending schedules.
    if (request.path.mListOp == ConcreteDataAttributePath::ListOperation::AppendItem)
    {
        ScheduleStruct::DecodableType schedule;
        ReturnErrorOnFailure(decoder.Decode(schedule));
        return AppendPendingSchedule(schedule);
    }
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

std::optional<DataModel::ActionReturnStatus> ThermostatSchedules::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                                TLV::TLVReader & input_arguments,
                                                                                CommandHandler * handler)
{
    if (request.path.mCommandId == Commands::SetActiveScheduleRequest::Id)
    {
        Commands::SetActiveScheduleRequest::DecodableType request_data;
        ReturnErrorOnFailure(request_data.Decode(input_arguments));
        return SetActiveSchedule(DataModel::MakeNullable(request_data.scheduleHandle));
    }

    return std::nullopt;
}

std::optional<Status> ThermostatSchedules::OnAtomicWriteBegin(AttributeId attributeId)
{
    if (attributeId == Schedules::Id)
    {
        mDelegate.InitializePendingSchedules();
        return Status::Success;
    }
    return std::nullopt;
}

std::optional<Status> ThermostatSchedules::OnAtomicWritePrecommit(AttributeId attributeId)
{
    if (attributeId == Schedules::Id)
    {
        return PrecommitSchedules();
    }
    return std::nullopt;
}

std::optional<Status> ThermostatSchedules::OnAtomicWriteCommit(AttributeId attributeId)
{
    if (attributeId == Schedules::Id)
    {
        ClusterStatusCode status(mDelegate.CommitPendingSchedules());
        if (status.IsSuccess())
        {
            mCluster.NotifyAttributeChanged(attributeId);
        }
        return status.GetStatus();
    }
    return std::nullopt;
}

std::optional<Status> ThermostatSchedules::OnAtomicWriteRollback(AttributeId attributeId)
{
    if (attributeId == Schedules::Id)
    {
        mDelegate.ClearPendingScheduleList();
        return Status::Success;
    }
    return std::nullopt;
}

std::optional<System::Clock::Milliseconds16> ThermostatSchedules::GetMaxAtomicWriteTimeout(AttributeId attributeId)
{
    return mDelegate.GetMaxAtomicWriteTimeout(attributeId);
}

/**
 * @brief Checks if the given schedule handle is present in the schedules attribute
 * @param[in] scheduleHandleToMatch The schedule handle to match with.
 * @param[out] found true if the given schedule handle is present in the schedules attribute list, false otherwise. Only
 *             meaningful when the returned error is CHIP_NO_ERROR.
 *
 * @return CHIP_NO_ERROR if the schedules attribute list was searched successfully (whether or not a match was found), or the
 *         CHIP_ERROR returned by the delegate if the search could not be completed.
 */
CHIP_ERROR ThermostatSchedules::IsScheduleHandlePresentInSchedules(const ByteSpan & scheduleHandleToMatch, bool & found)
{
    found = false;
    ScheduleStructWithOwnedMembers matchingSchedule;
    for (uint8_t i = 0; true; i++)
    {
        CHIP_ERROR err = mDelegate.GetScheduleAtIndex(i, matchingSchedule);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }

        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "IsScheduleHandlePresentInSchedules: GetScheduleAtIndex failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return err;
        }

        if (!matchingSchedule.GetScheduleHandle().IsNull() &&
            matchingSchedule.GetScheduleHandle().Value().data_equal(scheduleHandleToMatch))
        {
            found = true;
            return CHIP_NO_ERROR;
        }
    }
}

CHIP_ERROR ThermostatSchedules::IsPresetHandleInUse(const ByteSpan & presetHandleToMatch, bool & inUse)
{
    inUse                    = false;
    const bool inAtomicWrite = mAtomicWriteSession.InAtomicWrite(std::make_optional(Schedules::Id));
    for (uint8_t i = 0; true; i++)
    {
        ScheduleStructWithOwnedMembers schedule;
        CHIP_ERROR err =
            inAtomicWrite ? mDelegate.GetPendingScheduleAtIndex(i, schedule) : mDelegate.GetScheduleAtIndex(i, schedule);
        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            return CHIP_NO_ERROR;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "IsPresetHandleInUse: failed to get schedule at index %u: %" CHIP_ERROR_FORMAT,
                         static_cast<unsigned>(i), err.Format());
            return err;
        }
        if (schedule.GetPresetHandle().HasValue() && schedule.GetPresetHandle().Value().data_equal(presetHandleToMatch))
        {
            inUse = true;
            return CHIP_NO_ERROR;
        }
        for (const auto & transition : schedule.GetTransitions())
        {
            if (transition.presetHandle.HasValue() && transition.presetHandle.Value().data_equal(presetHandleToMatch))
            {
                inUse = true;
                return CHIP_NO_ERROR;
            }
        }
    }
}

Status ThermostatSchedules::SetActiveSchedule(DataModel::Nullable<ByteSpan> scheduleHandle)
{
    // If the schedule handle passed in the command is not present in the Schedules attribute, return INVALID_COMMAND.
    // A real delegate error while searching must not be reported as InvalidCommand.
    if (!scheduleHandle.IsNull())
    {
        bool present   = false;
        CHIP_ERROR err = IsScheduleHandlePresentInSchedules(scheduleHandle.Value(), present);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "SetActiveSchedule: IsScheduleHandlePresentInSchedules failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return StatusIB(err).mStatus;
        }
        if (!present)
        {
            return Status::InvalidCommand;
        }
    }

    uint8_t buffer[kScheduleHandleSize];
    MutableByteSpan activeScheduleHandleSpan(buffer);
    auto activeScheduleHandle = DataModel::MakeNullable(activeScheduleHandleSpan);
    Optional<DataModel::Nullable<ByteSpan>> oldScheduleHandle;
    CHIP_ERROR err = mDelegate.GetActiveScheduleHandle(activeScheduleHandle);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to get ActiveScheduleHandle with error %" CHIP_ERROR_FORMAT, err.Format());
        return StatusIB(err).mStatus;
    }

    if (activeScheduleHandle.IsNull())
    {
        oldScheduleHandle.SetValue(DataModel::NullNullable);
    }
    else
    {
        oldScheduleHandle.SetValue(ByteSpan(activeScheduleHandle.Value()));
    }

    err = mDelegate.SetActiveScheduleHandle(scheduleHandle);

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "Failed to set ActiveScheduleHandle with error %" CHIP_ERROR_FORMAT, err.Format());
        return StatusIB(err).mStatus;
    }

    mCluster.NotifyAttributeChanged(ActiveScheduleHandle::Id);
    mCluster.GenerateActiveScheduleChangeEvent(oldScheduleHandle, scheduleHandle);

    return Status::Success;
}

CHIP_ERROR ThermostatSchedules::AppendPendingSchedule(const ScheduleStruct::DecodableType & newSchedule)
{
    // Validate field sizes up front: ScheduleStructWithOwnedMembers::operator= silently logs-and-clears fields that
    // don't fit its owned buffers rather than failing, so an oversized field here would otherwise turn into a
    // silently-truncated (null/missing) field instead of the ConstraintError the spec calls for.
    if (!newSchedule.scheduleHandle.IsNull() && newSchedule.scheduleHandle.Value().size() > kScheduleHandleSize)
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }
    if (newSchedule.name.HasValue() && newSchedule.name.Value().size() > kScheduleNameSize)
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }
    if (newSchedule.presetHandle.HasValue() && newSchedule.presetHandle.Value().size() > kScheduleHandleSize)
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    // Count the incoming transitions before making an owned copy, since our owned storage has a fixed capacity, and
    // validate each transition's preset handle size for the same reason as above.
    size_t incomingTransitionsCount = 0;
    {
        auto transitionsIter = newSchedule.transitions.begin();
        while (transitionsIter.Next())
        {
            incomingTransitionsCount++;
            const auto & transition = transitionsIter.GetValue();
            if (transition.presetHandle.HasValue() && transition.presetHandle.Value().size() > kScheduleHandleSize)
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }
        ReturnErrorOnFailure(transitionsIter.GetStatus());
        if (incomingTransitionsCount > kScheduleTransitionsMax)
        {
            ChipLogError(Zcl, "Schedule transitions count %u exceeds max supported %u",
                         static_cast<unsigned>(incomingTransitionsCount), static_cast<unsigned>(kScheduleTransitionsMax));
            return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
        }
    }

    ScheduleStructWithOwnedMembers schedule = newSchedule;
    if (!IsValidScheduleEntry(schedule))
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    if (schedule.GetScheduleHandle().IsNull())
    {
        if (IsBuiltIn(schedule))
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }
        // Force to be false, if passed as null
        schedule.SetBuiltIn(false);
    }
    else
    {
        // Per spec we need to check that:
        // (a) There is an existing non-pending schedule with this handle.
        ScheduleStructWithOwnedMembers matchingSchedule;
        bool matchingScheduleFound = false;
        CHIP_ERROR matchErr = GetMatchingScheduleInSchedules(mDelegate, schedule.GetScheduleHandle().Value(), matchingSchedule,
                                                             matchingScheduleFound);
        if (matchErr != CHIP_NO_ERROR)
        {
            // A real delegate error must be propagated, not turned into NotFound.
            return matchErr;
        }
        if (!matchingScheduleFound)
        {
            return CHIP_IM_GLOBAL_STATUS(NotFound);
        }

        // (b) There is no existing pending schedule with this handle.
        uint8_t pendingCountWithHandle = 0;
        ReturnErrorOnFailure(
            CountSchedulesInPendingListWithScheduleHandle(mDelegate, schedule.GetScheduleHandle().Value(), pendingCountWithHandle));
        if (pendingCountWithHandle > 0)
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }

        const auto & scheduleBuiltIn         = schedule.GetBuiltIn();
        const auto & matchingScheduleBuiltIn = matchingSchedule.GetBuiltIn();
        // (c)/(d) The built-in fields do not have a mismatch.
        if (scheduleBuiltIn.IsNull())
        {
            if (matchingScheduleBuiltIn.IsNull())
            {
                // This really shouldn't happen; internal schedules should always have built-in set
                return CHIP_IM_GLOBAL_STATUS(InvalidInState);
            }
            schedule.SetBuiltIn(matchingScheduleBuiltIn.Value());
        }
        else
        {
            if (matchingScheduleBuiltIn.IsNull())
            {
                // This really shouldn't happen; internal schedules should always have built-in set
                return CHIP_IM_GLOBAL_STATUS(InvalidInState);
            }
            if (scheduleBuiltIn.Value() != matchingScheduleBuiltIn.Value())
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError);
            }
        }
    }

    size_t maximumScheduleCount     = mDelegate.GetNumberOfSchedules();
    size_t maximumScheduleTypeCount = 0;
    if (MaximumScheduleTypeCount(mDelegate, schedule.GetSystemMode(), maximumScheduleTypeCount) != CHIP_NO_ERROR)
    {
        return CHIP_IM_GLOBAL_STATUS(InvalidInState);
    }

    if (maximumScheduleTypeCount == 0)
    {
        // This is not a supported system mode for schedules
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    BitMask<ScheduleTypeFeaturesBitmap> scheduleTypeFeatures;
    if (GetScheduleTypeFeatures(mDelegate, schedule.GetSystemMode(), scheduleTypeFeatures) != CHIP_NO_ERROR)
    {
        return CHIP_IM_GLOBAL_STATUS(InvalidInState);
    }

    if (schedule.GetName().HasValue() && !scheduleTypeFeatures.Has(ScheduleTypeFeaturesBitmap::kSupportsNames))
    {
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    if (schedule.GetPresetHandle().HasValue())
    {
        if (!scheduleTypeFeatures.Has(ScheduleTypeFeaturesBitmap::kSupportsPresets))
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }

        bool presetPresent = false;
        ReturnErrorOnFailure(mCluster.IsPresetHandlePresent(schedule.GetPresetHandle().Value(), presetPresent));
        if (!presetPresent)
        {
            return CHIP_IM_GLOBAL_STATUS(ConstraintError);
        }
    }

    ReturnErrorOnFailure(ValidateScheduleTransitions(mCluster, schedule, scheduleTypeFeatures));
    ReturnErrorOnFailure(ValidateTransitionsPerDay(mDelegate, schedule));

    // Before adding this schedule to the pending schedules, if the expected length of the pending schedules' list
    // exceeds the total number of schedules/transitions supported, return RESOURCE_EXHAUSTED. Note that the schedule has not
    // been appended yet.

    // We're going to append this schedule, so let's assume a count as though it had already been inserted
    size_t scheduleCount         = 1;
    size_t scheduleTypeCount     = 1;
    size_t totalTransitionsCount = schedule.GetTransitions().size();
    for (uint8_t i = 0; true; i++)
    {
        ScheduleStructWithOwnedMembers otherSchedule;
        CHIP_ERROR err = mDelegate.GetPendingScheduleAtIndex(i, otherSchedule);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            break;
        }
        if (err != CHIP_NO_ERROR)
        {
            return CHIP_IM_GLOBAL_STATUS(InvalidInState);
        }
        scheduleCount++;
        totalTransitionsCount += otherSchedule.GetTransitions().size();
        if (schedule.GetSystemMode() == otherSchedule.GetSystemMode())
        {
            scheduleTypeCount++;
        }
    }

    if (scheduleCount > maximumScheduleCount)
    {
        ChipLogError(Zcl, "Schedule count exceeded %u: %u ", static_cast<unsigned>(maximumScheduleCount),
                     static_cast<unsigned>(scheduleCount));
        return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    }

    if (scheduleTypeCount > maximumScheduleTypeCount)
    {
        ChipLogError(Zcl, "Schedule type count exceeded %u: %u ", static_cast<unsigned>(maximumScheduleTypeCount),
                     static_cast<unsigned>(scheduleTypeCount));
        return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    }

    size_t maximumTransitionsCount = mDelegate.GetNumberOfScheduleTransitions();
    if (totalTransitionsCount > maximumTransitionsCount)
    {
        ChipLogError(Zcl, "Schedule transitions count exceeded %u: %u ", static_cast<unsigned>(maximumTransitionsCount),
                     static_cast<unsigned>(totalTransitionsCount));
        return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    }

    return mDelegate.AppendToPendingScheduleList(schedule);
}

Status ThermostatSchedules::PrecommitSchedules()
{
    CHIP_ERROR err = CHIP_NO_ERROR;

    // For each schedule in the schedules attribute, check that the matching schedule in the pending schedules list does not
    // violate any spec constraints.
    for (uint8_t i = 0; true; i++)
    {
        ScheduleStructWithOwnedMembers schedule;
        err = mDelegate.GetScheduleAtIndex(i, schedule);

        if (err == CHIP_ERROR_PROVIDER_LIST_EXHAUSTED)
        {
            break;
        }
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "PrecommitSchedules: GetScheduleAtIndex failed with error %" CHIP_ERROR_FORMAT, err.Format());
            return Status::InvalidInState;
        }

        bool found = false;
        err        = MatchingPendingScheduleExists(mDelegate, schedule, found);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl, "PrecommitSchedules: MatchingPendingScheduleExists failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return Status::InvalidInState;
        }

        // If a built in schedule in the Schedules attribute list is removed and not found in the pending schedules list,
        // return CONSTRAINT_ERROR.
        if (IsBuiltIn(schedule) && !found)
        {
            return Status::ConstraintError;
        }
    }

    // If there is an ActiveScheduleHandle set, find the schedule in the pending schedules list that matches the
    // ActiveScheduleHandle attribute. If a schedule is not found with the same scheduleHandle, return INVALID_IN_STATE. If
    // there is no ActiveScheduleHandle attribute set, continue with other checks.
    uint8_t buffer[kScheduleHandleSize];
    MutableByteSpan activeScheduleHandleSpan(buffer);
    auto activeScheduleHandle = DataModel::MakeNullable(activeScheduleHandleSpan);

    err = mDelegate.GetActiveScheduleHandle(activeScheduleHandle);

    if (err != CHIP_NO_ERROR)
    {
        return Status::InvalidInState;
    }

    if (!activeScheduleHandle.IsNull())
    {
        uint8_t count = 0;
        err           = CountSchedulesInPendingListWithScheduleHandle(mDelegate, activeScheduleHandle.Value(), count);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Zcl,
                         "PrecommitSchedules: CountSchedulesInPendingListWithScheduleHandle failed with error %" CHIP_ERROR_FORMAT,
                         err.Format());
            return Status::InvalidInState;
        }
        if (count == 0)
        {
            return Status::InvalidInState;
        }
    }

    return Status::Success;
}

CHIP_ERROR ThermostatSchedules::Attributes(const ConcreteClusterPath & path,
                                           ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    return builder.AppendElements({
        ScheduleTypes::kMetadataEntry,
        NumberOfSchedules::kMetadataEntry,
        NumberOfScheduleTransitions::kMetadataEntry,
        NumberOfScheduleTransitionPerDay::kMetadataEntry,
        ActiveScheduleHandle::kMetadataEntry,
        Schedules::kMetadataEntry,
    });
}

} // namespace Thermostat
} // namespace Clusters
} // namespace app
} // namespace chip
