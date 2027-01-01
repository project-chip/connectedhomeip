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
 * Translates named-pipe JSON into the Pump Controller OOB actions, which send commands to the peers
 * bound to the controller endpoint. Keys are the Matter field names of the command, and null encodes
 * a null field. A missing mandatory key or an unknown key fails with CHIP_ERROR_INVALID_ARGUMENT:
 *
 *   {"Name": "PumpOn", "EndpointId": 1}
 *   {"Name": "PumpMoveToLevel", "EndpointId": 1, "Level": 128, "TransitionTime": null,
 *    "OptionsMask": 0, "OptionsOverride": 0}
 *   {"Name": "PumpAddGroup", "EndpointId": 1, "GroupID": 257, "GroupName": "Basement"}
 */
class PumpControllerTranslator : public CommandTranslator
{
public:
    static Span<const CharSpan> GetActionNames()
    {
        static constexpr CharSpan kNames[] = {
            // On/Off
            "PumpOff"_span,
            "PumpOn"_span,
            "PumpToggle"_span,
            "PumpOffWithEffect"_span,
            "PumpOnWithRecallGlobalScene"_span,
            "PumpOnWithTimedOff"_span,
            // Level Control
            "PumpMoveToLevel"_span,
            "PumpMove"_span,
            "PumpStep"_span,
            "PumpStop"_span,
            "PumpMoveToLevelWithOnOff"_span,
            "PumpMoveWithOnOff"_span,
            "PumpStepWithOnOff"_span,
            "PumpStopWithOnOff"_span,
            "PumpMoveToClosestFrequency"_span,
            // Identify
            "PumpIdentify"_span,
            "PumpTriggerEffect"_span,
            // Groups
            "PumpAddGroup"_span,
            "PumpViewGroup"_span,
            "PumpGetGroupMembership"_span,
            "PumpRemoveGroup"_span,
            "PumpRemoveAllGroups"_span,
            "PumpAddGroupIfIdentifying"_span,
            // Scenes Management
            "PumpAddScene"_span,
            "PumpViewScene"_span,
            "PumpRemoveScene"_span,
            "PumpRemoveAllScenes"_span,
            "PumpStoreScene"_span,
            "PumpRecallScene"_span,
            "PumpGetSceneMembership"_span,
            "PumpCopyScene"_span,
        };
        return Span<const CharSpan>(kNames);
    }

    CHIP_ERROR TranslateAndExecute(EndpointId endpointId, const Json::Value & json, OOBAccessorRegistry & registry) const override;
};

} // namespace chip::app::NamedPipe
