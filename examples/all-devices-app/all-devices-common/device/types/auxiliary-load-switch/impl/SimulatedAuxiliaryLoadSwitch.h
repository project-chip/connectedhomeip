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

#include <device/types/auxiliary-load-switch/AuxiliaryLoadSwitch.h>

namespace chip::app {

/// Auxiliary Load Switch whose bound loads follow the switch state.
class SimulatedAuxiliaryLoadSwitch : public AuxiliaryLoadSwitch
{
public:
    using AuxiliaryLoadSwitch::AuxiliaryLoadSwitch;

    /**
     * Sets StateValue and sends On (closed) or Off (open) to the bound peers.
     *
     * Does nothing if the switch is already in the requested state. StateValue keeps the new state when
     * sending fails, because it reports the switch and not the loads.
     *
     * @return CHIP_ERROR_INCORRECT_STATE while unregistered, otherwise the result of SendOn() or SendOff().
     */
    CHIP_ERROR SetSwitchClosed(bool closed);
};

} // namespace chip::app
