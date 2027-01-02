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

#pragma once

#include "ThermostatClusterBase.h"
#include "ThermostatClusterPresets.h"
#include "ThermostatSuggestionStructWithOwnedMembers.h"

#include <app/AttributeValueEncoder.h>
#include <app/CommandHandler.h>
#include <app/ConcreteAttributePath.h>
#include <app/ConcreteCommandPath.h>
#include <app/data-model-provider/ActionReturnStatus.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <app/data-model-provider/OperationTypes.h>
#include <lib/support/ReadOnlyBuffer.h>
#include <lib/support/Span.h>
#include <lib/support/TimerDelegate.h>

#include <optional>

namespace chip {
namespace app {
namespace Clusters {
namespace Thermostat {

/** Owns CurrentThermostatSuggestion and its not-following reason; the delegate only stores the ThermostatSuggestions list. */
class ThermostatSuggestions : public TimerContext
{
public:
    class Delegate
    {
    public:
        virtual ~Delegate() = default;

        /**
         * @brief Get the MaxThermostatSuggestions attribute value.
         *
         * @return The max number of thermostat suggestions supported. Return 0 if not set.
         */
        virtual uint8_t GetMaxThermostatSuggestions() = 0;

        /**
         * @brief Get the number of suggestions in the ThermostatSuggestions attribute list.
         *
         * @return The number of entries in the ThermostatSuggestions attribute list. Return 0 if not set.
         */
        virtual uint8_t GetNumberOfThermostatSuggestions() = 0;

        /**
         * @brief Get the ThermostatSuggestion at a given index in the ThermostatSuggestions attribute.
         *
         * @param[in] index The index of the suggestion in the list.
         * @param[out] thermostatSuggestion The ThermostatSuggestionStructWithOwnedMembers struct that has the data from the
         * thermostat suggestion at the given index in the ThermostatSuggestions attribute list.
         * @return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED if the index is out of range for the ThermostatSuggestions list.
         */
        virtual CHIP_ERROR GetThermostatSuggestionAtIndex(size_t index,
                                                          ThermostatSuggestionStructWithOwnedMembers & thermostatSuggestion) = 0;

        /**
         * @brief Returns an unused unique ID for a thermostat suggestion.
         *
         * @param[out] an unique ID starting from 0 to UINT8_MAX.
         *
         * @return CHIP_NO_ERROR if a unique ID was found
         *         CHIP_ERROR_PROVIDER_LIST_EXHAUSTED if no uniqueID was found.
         */
        virtual CHIP_ERROR GetUniqueID(uint8_t & uniqueID) = 0;

        /**
         * @brief Appends a suggestion to the ThermostatSuggestions attribute list maintained by the delegate.
         *        The delegate must ensure it makes a copy of the provided thermostat suggestion and the data
         *        of its preset handle.  For example, it could create a ThermostatSuggestionStructWithOwnedMembers
         *        from the provided thermostat suggestion.
         *        Note: The caller of this API has the responsibility to mark the relevant attributes dirty.
         *
         * @param[in] thermostatSuggestion The thermostat suggestion to add to the list.
         *
         * @return CHIP_NO_ERROR if the thermostat suggestion was appended to the list successfully.
         * @return CHIP_ERROR if there was an error adding the thermostat suggestion to the list.
         */
        virtual CHIP_ERROR
        AppendToThermostatSuggestionsList(const Structs::ThermostatSuggestionStruct::Type & thermostatSuggestion) = 0;

        /**
         * @brief Removes a suggestion from the ThermostatSuggestions attribute list maintained by the delegate.
         *        This API must preserve the order of the thermostat suggestion entries that are not removed.
         *        Note: The caller of this API has the responsibility to mark the relevant attributes dirty.
         *
         * @param[in] index The index of the thermostat suggestion to remove from the list.
         *
         * @return CHIP_NO_ERROR if the thermostat suggestion was removed from the list successfully.
         * @return CHIP_ERROR if the thermostat suggestion was not found in the list.
         */
        virtual CHIP_ERROR RemoveFromThermostatSuggestionsList(size_t index) = 0;

        /** Picks one of candidateIndexes (entries in effect, never empty), or std::nullopt for ConflictingSuggestions. */
        virtual std::optional<size_t> ChooseCurrentThermostatSuggestion(Span<const size_t> candidateIndexes);

        /** Not-following reasons the cluster cannot observe, e.g. demand response; the cluster adds OngoingHold itself. */
        virtual BitMask<ThermostatSuggestionNotFollowingReasonBitmap>
        GetNotFollowingReasons(const ThermostatSuggestionStructWithOwnedMembers & currentSuggestion)
        {
            return {};
        }
    };

    ThermostatSuggestions() = delete;
    ThermostatSuggestions(ThermostatClusterBase & cluster, ThermostatPresets & presets, TimerDelegate & timerDelegate,
                          Delegate & delegate) :
        mCluster(cluster),
        mDelegate(delegate), mPresets(presets), mTimerDelegate(timerDelegate)
    {}

    /** Call after the presets are available. */
    void Startup();

    void Shutdown();

    std::optional<DataModel::ActionReturnStatus> ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                               AttributeValueEncoder & encoder);
    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder);
    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               TLV::TLVReader & input_arguments, CommandHandler * handler,
                                                               bool & handled);

    std::optional<DataModel::ActionReturnStatus>
    AddThermostatSuggestion(CommandHandler * commandObj, const ConcreteCommandPath & commandPath,
                            const Commands::AddThermostatSuggestion::DecodableType & commandData, bool & handled);

    std::optional<DataModel::ActionReturnStatus>
    RemoveThermostatSuggestion(CommandHandler * commandObj, const ConcreteCommandPath & commandPath,
                               const Commands::RemoveThermostatSuggestion::DecodableType & commandData);

    /** The spec's re-evaluation; call when state it depends on changes outside the cluster, e.g. time synchronization. */
    void ReEvaluateCurrentSuggestion();

    /** Call after a successful Presets commit; drops entries whose preset was removed. */
    void OnPresetsCommitted();

    /** Call when anything else changes ActivePresetHandle; moving off the current entry's preset overrides it. */
    void OnActivePresetChangedExternally();

    bool IsFollowingSuggestion() const { return !mCurrentThermostatSuggestion.IsNull() && mNotFollowingReason.IsNull(); }

    // TimerContext
    void TimerFired() override;

private:
    void SetCurrentThermostatSuggestion(const DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> & suggestion);
    void SetNotFollowingReason(const DataModel::Nullable<BitMask<ThermostatSuggestionNotFollowingReasonBitmap>> & reason);
    CHIP_ERROR RemoveExpiredSuggestions(System::Clock::Seconds32 now);
    CHIP_ERROR IsActivePreset(const ByteSpan & presetHandle, bool & isActive);

    ThermostatClusterBase & mCluster;
    Delegate & mDelegate;
    ThermostatPresets & mPresets;
    TimerDelegate & mTimerDelegate;

    DataModel::Nullable<ThermostatSuggestionStructWithOwnedMembers> mCurrentThermostatSuggestion;
    DataModel::Nullable<BitMask<ThermostatSuggestionNotFollowingReasonBitmap>> mNotFollowingReason;
    std::optional<uint8_t> mOverriddenSuggestionUniqueID;
};

} // namespace Thermostat
} // namespace Clusters
} // namespace app
} // namespace chip
