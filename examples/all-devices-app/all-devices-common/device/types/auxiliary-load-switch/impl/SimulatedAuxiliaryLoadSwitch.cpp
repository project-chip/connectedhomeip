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

#include "SimulatedAuxiliaryLoadSwitch.h"

#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app {

CHIP_ERROR SimulatedAuxiliaryLoadSwitch::SetSwitchClosed(bool closed)
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(BooleanStateCluster().GetStateValue() != closed, CHIP_NO_ERROR);

    ChipLogProgress(AppServer, "Auxiliary load switch on endpoint %u: %s", GetEndpointId(), closed ? "closed" : "open");
    BooleanStateCluster().SetStateValue(closed);
    return closed ? SendOn() : SendOff();
}

} // namespace chip::app
