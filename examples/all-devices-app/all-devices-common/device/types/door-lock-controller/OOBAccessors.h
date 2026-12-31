/*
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

#include <device/types/door-lock-controller/DoorLockController.h>
#include <oob-accessors/OOBAccessorRegistry.h>

namespace chip::app {

/**
 * Registers the OOB actions that make @p device send commands to its bound peers.
 *
 * Action names are "DoorLock" followed by the command name, e.g. "DoorLockUnlockDoor" sends Door Lock
 * UnlockDoor and "DoorLockAddGroup" sends Groups AddGroup. Every action takes a TLV anonymous structure:
 *
 * | Tag | Type      | Content                                                                         |
 * |-----|-----------|---------------------------------------------------------------------------------|
 * | 1   | uint16    | EndpointId. Actions for other endpoints are not handled.                        |
 * | 2   | structure | Optional. Command fields as in an InvokeRequest (tag = field ID). Omit if none. |
 *
 * Tag 2 is sent to the bound peers as-is: field values are validated by the receiving server.
 * Commands that require a timed invoke (e.g. LockDoor, SetUser) are sent to unicast bindings only.
 */
void RegisterOOBAccessors(DoorLockController & device, OOBAccessorRegistry & registry);

} // namespace chip::app
