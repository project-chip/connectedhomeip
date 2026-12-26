/*
 *
 *    Copyright (c) 2024-2025 Project CHIP Authors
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

#include "../include/thermostat-suggestions-delegate-impl.h"

#include <app-common/zap-generated/attributes/Accessors.h>
#include <lib/support/Span.h>
#include <lib/support/logging/CHIPLogging.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::Thermostat;
using namespace chip::app::Clusters::Thermostat::Structs;

// Suggestions Implementation

ThermostatSuggestionsDelegate::ThermostatSuggestionsDelegate(EndpointId, ThermostatPresetsDelegate &) :
    mMaxThermostatSuggestions(kMaxNumberOfThermostatSuggestions), mNextFreeIndexInThermostatSuggestionsList(0)
{}

uint8_t ThermostatSuggestionsDelegate::GetMaxThermostatSuggestions()
{
    return mMaxThermostatSuggestions;
}

uint8_t ThermostatSuggestionsDelegate::GetNumberOfThermostatSuggestions()
{
    return mNextFreeIndexInThermostatSuggestionsList;
}

CHIP_ERROR
ThermostatSuggestionsDelegate::GetThermostatSuggestionAtIndex(size_t index,
                                                              ThermostatSuggestionStructWithOwnedMembers & thermostatSuggestion)
{
    if (index < mNextFreeIndexInThermostatSuggestionsList)
    {
        thermostatSuggestion = mThermostatSuggestions[index];
        return CHIP_NO_ERROR;
    }
    return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
}

CHIP_ERROR
ThermostatSuggestionsDelegate::AppendToThermostatSuggestionsList(
    const Structs::ThermostatSuggestionStruct::Type & thermostatSuggestion)
{
    if (mNextFreeIndexInThermostatSuggestionsList < MATTER_ARRAY_SIZE(mThermostatSuggestions))
    {
        mThermostatSuggestions[mNextFreeIndexInThermostatSuggestionsList++] = thermostatSuggestion;
        return CHIP_NO_ERROR;
    }
    return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
}

CHIP_ERROR ThermostatSuggestionsDelegate::RemoveFromThermostatSuggestionsList(size_t indexToRemove)
{
    if (indexToRemove >= GetNumberOfThermostatSuggestions())
    {
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    // Shift elements to the left to fill the gap.
    for (size_t index = indexToRemove; index < static_cast<size_t>(mNextFreeIndexInThermostatSuggestionsList - 1); index++)
    {
        mThermostatSuggestions[index] = mThermostatSuggestions[index + 1];
    }
    mNextFreeIndexInThermostatSuggestionsList--;
    return CHIP_NO_ERROR;
}

bool ThermostatSuggestionsDelegate::HaveSuggestionWithID(uint8_t uniqueIDToFind)
{
    for (auto & suggestion : Span(mThermostatSuggestions, mNextFreeIndexInThermostatSuggestionsList))
    {
        if (uniqueIDToFind == suggestion.GetUniqueID())
        {
            return true;
        }
    }
    return false;
}

CHIP_ERROR ThermostatSuggestionsDelegate::GetUniqueID(uint8_t & uniqueID)
{
    uint8_t maxUniqueId = 0;

    for (auto & suggestion : Span(mThermostatSuggestions, mNextFreeIndexInThermostatSuggestionsList))
    {
        uint8_t existingUniqueID = suggestion.GetUniqueID();
        if (existingUniqueID > maxUniqueId)
        {
            maxUniqueId = existingUniqueID;
        }
    }

    uniqueID = maxUniqueId + 1;

    // If overflow occurs, check for next available uniqueID.
    if (uniqueID == 0)
    {
        while (HaveSuggestionWithID(uniqueID))
        {
            uniqueID++;
            if (uniqueID == UINT8_MAX)
            {
                return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
            }
        };
    }
    return CHIP_NO_ERROR;
}
