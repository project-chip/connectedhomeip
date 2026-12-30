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
 * Translates named-pipe JSON into the Control Bridge OOB actions, which send commands to the peers
 * bound to the controller endpoint. Keys are the Matter field names of the command, and null encodes
 * a null field. A missing mandatory key or an unknown key fails with CHIP_ERROR_INVALID_ARGUMENT:
 *
 *   {"Name": "ControlBridgeOn", "EndpointId": 1}
 *   {"Name": "ControlBridgeMoveToHueAndSaturation", "EndpointId": 1, "Hue": 120, "Saturation": 254,
 *    "TransitionTime": 10, "OptionsMask": 0, "OptionsOverride": 0}
 *   {"Name": "ControlBridgeAddGroup", "EndpointId": 1, "GroupID": 257, "GroupName": "Kitchen"}
 */
class ControlBridgeTranslator : public CommandTranslator
{
public:
    static Span<const CharSpan> GetActionNames()
    {
        static constexpr CharSpan kNames[] = {
            // Identify
            "ControlBridgeIdentify"_span,
            "ControlBridgeTriggerEffect"_span,
            // Groups
            "ControlBridgeAddGroup"_span,
            "ControlBridgeViewGroup"_span,
            "ControlBridgeGetGroupMembership"_span,
            "ControlBridgeRemoveGroup"_span,
            "ControlBridgeRemoveAllGroups"_span,
            "ControlBridgeAddGroupIfIdentifying"_span,
            // On/Off
            "ControlBridgeOff"_span,
            "ControlBridgeOn"_span,
            "ControlBridgeToggle"_span,
            "ControlBridgeOffWithEffect"_span,
            "ControlBridgeOnWithRecallGlobalScene"_span,
            "ControlBridgeOnWithTimedOff"_span,
            // Level Control
            "ControlBridgeMoveToLevel"_span,
            "ControlBridgeMove"_span,
            "ControlBridgeStep"_span,
            "ControlBridgeStop"_span,
            "ControlBridgeMoveToLevelWithOnOff"_span,
            "ControlBridgeMoveWithOnOff"_span,
            "ControlBridgeStepWithOnOff"_span,
            "ControlBridgeStopWithOnOff"_span,
            "ControlBridgeMoveToClosestFrequency"_span,
            // Scenes Management
            "ControlBridgeAddScene"_span,
            "ControlBridgeViewScene"_span,
            "ControlBridgeRemoveScene"_span,
            "ControlBridgeRemoveAllScenes"_span,
            "ControlBridgeStoreScene"_span,
            "ControlBridgeRecallScene"_span,
            "ControlBridgeGetSceneMembership"_span,
            "ControlBridgeCopyScene"_span,
            // Color Control
            "ControlBridgeMoveToHue"_span,
            "ControlBridgeMoveHue"_span,
            "ControlBridgeStepHue"_span,
            "ControlBridgeMoveToSaturation"_span,
            "ControlBridgeMoveSaturation"_span,
            "ControlBridgeStepSaturation"_span,
            "ControlBridgeMoveToHueAndSaturation"_span,
            "ControlBridgeMoveToColor"_span,
            "ControlBridgeMoveColor"_span,
            "ControlBridgeStepColor"_span,
            "ControlBridgeMoveToColorTemperature"_span,
            "ControlBridgeEnhancedMoveToHue"_span,
            "ControlBridgeEnhancedMoveHue"_span,
            "ControlBridgeEnhancedStepHue"_span,
            "ControlBridgeEnhancedMoveToHueAndSaturation"_span,
            "ControlBridgeColorLoopSet"_span,
            "ControlBridgeStopMoveStep"_span,
            "ControlBridgeMoveColorTemperature"_span,
            "ControlBridgeStepColorTemperature"_span,
        };
        return Span<const CharSpan>(kNames);
    }

    CHIP_ERROR TranslateAndExecute(EndpointId endpointId, const Json::Value & json, OOBAccessorRegistry & registry) const override;
};

} // namespace chip::app::NamedPipe
