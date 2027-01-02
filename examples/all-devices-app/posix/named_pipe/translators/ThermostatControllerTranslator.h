/*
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

#pragma once

#include <posix/named_pipe/CommandTranslator.h>

namespace chip::app::NamedPipe {

/**
 * Translates named-pipe JSON into the Thermostat Controller OOB actions, which send commands to the
 * peers bound to the controller endpoint. Keys are the Matter field names of the command, byte strings
 * are hex, and null encodes a null field. Absent keys are not sent, so the bound server rejects a
 * missing mandatory field:
 *
 *   {"Name": "ThermostatSetpointRaiseLower", "EndpointId": 1, "Mode": 0, "Amount": 10}
 *   {"Name": "ThermostatAddGroup", "EndpointId": 1, "GroupID": 257, "GroupName": "Upstairs"}
 *   {"Name": "ThermostatSetWeeklySchedule", "EndpointId": 1, "NumberOfTransitionsForSequence": 1,
 *    "DayOfWeekForSequence": 1, "ModeForSequence": 1,
 *    "Transitions": [{"TransitionTime": 360, "HeatSetpoint": 2000, "CoolSetpoint": null}]}
 *   {"Name": "ThermostatRemoveAllGroups", "EndpointId": 1}
 */
class ThermostatControllerTranslator : public CommandTranslator
{
public:
    static Span<const CharSpan> GetActionNames()
    {
        static constexpr CharSpan kNames[] = {
            // Thermostat
            "ThermostatSetpointRaiseLower"_span,
            "ThermostatSetWeeklySchedule"_span,
            "ThermostatGetWeeklySchedule"_span,
            "ThermostatClearWeeklySchedule"_span,
            "ThermostatSetActiveScheduleRequest"_span,
            "ThermostatSetActivePresetRequest"_span,
            "ThermostatAddThermostatSuggestion"_span,
            "ThermostatRemoveThermostatSuggestion"_span,
            "ThermostatAtomicRequest"_span,
            // Identify
            "ThermostatIdentify"_span,
            "ThermostatTriggerEffect"_span,
            // Groups
            "ThermostatAddGroup"_span,
            "ThermostatViewGroup"_span,
            "ThermostatGetGroupMembership"_span,
            "ThermostatRemoveGroup"_span,
            "ThermostatRemoveAllGroups"_span,
            "ThermostatAddGroupIfIdentifying"_span,
            // Scenes Management
            "ThermostatAddScene"_span,
            "ThermostatViewScene"_span,
            "ThermostatRemoveScene"_span,
            "ThermostatRemoveAllScenes"_span,
            "ThermostatStoreScene"_span,
            "ThermostatRecallScene"_span,
            "ThermostatGetSceneMembership"_span,
            "ThermostatCopyScene"_span,
        };
        return Span<const CharSpan>(kNames);
    }

    CHIP_ERROR TranslateAndExecute(EndpointId endpointId, const Json::Value & json, OOBAccessorRegistry & registry) const override;
};

} // namespace chip::app::NamedPipe
