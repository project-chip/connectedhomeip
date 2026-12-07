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

#include "AllDevicesLight.h"
#include <device/types/window-covering/impl/SimulatedWindowCovering.h>

namespace chip {
namespace app {
namespace all_devices {

class TelinkWindowCovering : public SimulatedWindowCovering
{
public:
    using SimulatedWindowCovering::SimulatedWindowCovering;

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(SimulatedWindowCovering::Register(endpoint, provider, composition));
        SetLightOutput(false, kMaxLightLevel);
        return CHIP_NO_ERROR;
    }

    void Unregister(CodeDrivenDataModelProvider & provider) override
    {
        SetLightOutput(false, kMaxLightLevel);
        SimulatedWindowCovering::Unregister(provider);
    }

    CHIP_ERROR HandleMovement(Clusters::WindowCovering::WindowCoveringType type) override
    {
        CHIP_ERROR err = SimulatedWindowCovering::HandleMovement(type);
        SetLightOutput(err == CHIP_NO_ERROR && IsMoving(), kMaxLightLevel);
        return err;
    }

    CHIP_ERROR HandleStopMotion() override
    {
        CHIP_ERROR err = SimulatedWindowCovering::HandleStopMotion();
        SetLightOutput(false, kMaxLightLevel);
        return err;
    }

    void OnModeChanged(BitMask<Clusters::WindowCovering::Mode> newMode) override
    {
        SimulatedWindowCovering::OnModeChanged(newMode);
        using Clusters::WindowCovering::Mode;
        if (newMode.HasAny(Mode::kCalibrationMode, Mode::kMaintenanceMode))
        {
            SetLightOutput(false, kMaxLightLevel);
        }
    }

    void TimerFired() override
    {
        SimulatedWindowCovering::TimerFired();
        SetLightOutput(IsMoving(), kMaxLightLevel);
    }

private:
    bool IsMoving()
    {
        return WindowCoveringCluster().GetOperationalStatus().Raw() != 0;
    }
};

} // namespace all_devices
} // namespace app
} // namespace chip
