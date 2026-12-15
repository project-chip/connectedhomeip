/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#pragma once

#include <device-factory/DeviceFactory.h>

namespace chip {
namespace app {
namespace all_devices {

void RegisterLightingDevices(NoHooksDeviceFactory & deviceFactory, Credentials::GroupDataProvider & groupDataProvider,
                             FabricTable & fabricTable, TimerDelegate & timerDelegate,
                             Clusters::IdentifyDelegate & identifyDelegate);

#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
void InitLightingColor();
#endif

void HandleLightingAction();

} // namespace all_devices
} // namespace app
} // namespace chip
