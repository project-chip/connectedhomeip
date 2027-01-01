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
 * Translates named-pipe JSON into the Door Lock Controller OOB actions, which send commands to the
 * peers bound to the controller endpoint. Keys are the Matter field names of the command, byte strings
 * are hex, and null encodes a null field. A missing mandatory key or an unknown key fails with
 * CHIP_ERROR_INVALID_ARGUMENT:
 *
 *   {"Name": "DoorLockUnlockDoor", "EndpointId": 1, "PINCode": "31323334"}
 *   {"Name": "DoorLockSetUser", "EndpointId": 1, "OperationType": 0, "UserIndex": 1, "UserName": "Alice",
 *    "UserUniqueID": null, "UserStatus": null, "UserType": null, "CredentialRule": null}
 *   {"Name": "DoorLockSetCredential", "EndpointId": 1, "OperationType": 0,
 *    "Credential": {"CredentialType": 1, "CredentialIndex": 1}, "CredentialData": "31323334",
 *    "UserIndex": null, "UserStatus": null, "UserType": null}
 *   {"Name": "DoorLockAddGroup", "EndpointId": 1, "GroupID": 257, "GroupName": "Entrances"}
 */
class DoorLockControllerTranslator : public CommandTranslator
{
public:
    static Span<const CharSpan> GetActionNames()
    {
        static constexpr CharSpan kNames[] = {
            // Door Lock
            "DoorLockLockDoor"_span,
            "DoorLockUnlockDoor"_span,
            "DoorLockUnlockWithTimeout"_span,
            "DoorLockUnboltDoor"_span,
            "DoorLockSetWeekDaySchedule"_span,
            "DoorLockGetWeekDaySchedule"_span,
            "DoorLockClearWeekDaySchedule"_span,
            "DoorLockSetYearDaySchedule"_span,
            "DoorLockGetYearDaySchedule"_span,
            "DoorLockClearYearDaySchedule"_span,
            "DoorLockSetHolidaySchedule"_span,
            "DoorLockGetHolidaySchedule"_span,
            "DoorLockClearHolidaySchedule"_span,
            "DoorLockSetUser"_span,
            "DoorLockGetUser"_span,
            "DoorLockClearUser"_span,
            "DoorLockSetCredential"_span,
            "DoorLockGetCredentialStatus"_span,
            "DoorLockClearCredential"_span,
            "DoorLockSetAliroReaderConfig"_span,
            "DoorLockClearAliroReaderConfig"_span,
            // Groups
            "DoorLockAddGroup"_span,
            "DoorLockViewGroup"_span,
            "DoorLockGetGroupMembership"_span,
            "DoorLockRemoveGroup"_span,
            "DoorLockRemoveAllGroups"_span,
            "DoorLockAddGroupIfIdentifying"_span,
            // Scenes Management
            "DoorLockAddScene"_span,
            "DoorLockViewScene"_span,
            "DoorLockRemoveScene"_span,
            "DoorLockRemoveAllScenes"_span,
            "DoorLockStoreScene"_span,
            "DoorLockRecallScene"_span,
            "DoorLockGetSceneMembership"_span,
            "DoorLockCopyScene"_span,
        };
        return Span<const CharSpan>(kNames);
    }

    CHIP_ERROR TranslateAndExecute(EndpointId endpointId, const Json::Value & json, OOBAccessorRegistry & registry) const override;
};

} // namespace chip::app::NamedPipe
