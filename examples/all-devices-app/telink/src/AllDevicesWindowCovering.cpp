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

#include "AllDevicesWindowCovering.h"
#include "AllDevicesLightOutput.h"

#include <device/types/window-covering/impl/SimulatedWindowCovering.h>
#include <lib/support/CodeUtils.h>

namespace chip {
namespace app {
namespace all_devices {

namespace {

class TelinkWindowCovering : public SimulatedWindowCovering
{
public:
    using SimulatedWindowCovering::SimulatedWindowCovering;

    ~TelinkWindowCovering() override
    {
        if (sInstance == this)
        {
            sInstance = nullptr;
        }
    }

    static TelinkWindowCovering * GetInstance() { return sInstance; }
    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(SimulatedWindowCovering::Register(endpoint, provider, composition));
        sInstance = this;
        UpdatePositionIndicators();
        return CHIP_NO_ERROR;
    }
    void Unregister(CodeDrivenDataModelProvider & provider) override
    {
        sInstance = nullptr;
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Red, false);
        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Green, false);
#else
        SetLightOutput(false, kMaxLightLevel);
#endif
        SimulatedWindowCovering::Unregister(provider);
    }
    CHIP_ERROR HandleMovement(Clusters::WindowCovering::WindowCoveringType type) override
    {
        CHIP_ERROR err = SimulatedWindowCovering::HandleMovement(type);
#if !CONFIG_PWM && !CONFIG_WS2812_STRIP_GPIO_TELINK
        SetLightOutput(err == CHIP_NO_ERROR && IsMoving(), kMaxLightLevel);
#endif
        return err;
    }
    CHIP_ERROR HandleStopMotion() override
    {
        CHIP_ERROR err = SimulatedWindowCovering::HandleStopMotion();
#if !CONFIG_PWM && !CONFIG_WS2812_STRIP_GPIO_TELINK
        SetLightOutput(false, kMaxLightLevel);
#endif
        return err;
    }
    void OnModeChanged(BitMask<Clusters::WindowCovering::Mode> newMode) override
    {
        SimulatedWindowCovering::OnModeChanged(newMode);
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
        UpdatePositionIndicators();
#else
        using Clusters::WindowCovering::Mode;
        if (newMode.HasAny(Mode::kCalibrationMode, Mode::kMaintenanceMode))
        {
            SetLightOutput(false, kMaxLightLevel);
        }
#endif
    }
    void TimerFired() override
    {
        SimulatedWindowCovering::TimerFired();
        UpdatePositionIndicators();
    }
    void UpdatePositionIndicators()
    {
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
        using Clusters::WindowCovering::Feature;
        auto & cluster      = WindowCoveringCluster();
        const auto features = cluster.GetFeatureMap();
        const auto lift     = features.Has(Feature::kPositionAwareLift) ? cluster.GetCurrentPositionLiftPercent100ths()
                                                                        : DataModel::Nullable<Percent100ths>();
        const auto tilt     = features.Has(Feature::kPositionAwareTilt) ? cluster.GetCurrentPositionTiltPercent100ths()
                                                                        : DataModel::Nullable<Percent100ths>();
        SetPositionOutput(PwmManager::EAppPwm_Red, lift.ValueOr(0));
        SetPositionOutput(PwmManager::EAppPwm_Green, tilt.ValueOr(0));
#else
        SetLightOutput(IsMoving(), kMaxLightLevel);
#endif
    }

private:
    bool IsMoving() { return WindowCoveringCluster().GetOperationalStatus().Raw() != 0; }
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
    static void SetPositionOutput(PwmManager::EAppPwm output, Percent100ths position)
    {
        const uint32_t brightness = static_cast<uint32_t>(position) * kMaxLightLevel / 10000;
        PwmManager::getInstance().setPwm(output, brightness * 1000 / 255);
    }
#endif

    inline static TelinkWindowCovering * sInstance = nullptr;
};

} // namespace

void RegisterWindowCoveringDevices(NoHooksDeviceFactory & deviceFactory, Credentials::GroupDataProvider & groupDataProvider,
                                   TimerDelegate & timerDelegate)
{
    for (const auto & variant : WindowCoveringVariants())
    {
        deviceFactory.RegisterCreator(variant.name, [&groupDataProvider, &timerDelegate, makeConfig = variant.makeConfig]() {
            return NoHooksDeviceFactory::MakeDevice<TelinkWindowCovering>(
                WindowCovering::Context{ .timerDelegate = timerDelegate },
                SimulatedWindowCovering::Context{ .groupDataProvider = groupDataProvider }, makeConfig());
        });
    }
}

void UpdateWindowCoveringIndicators()
{
    if (auto * windowCovering = TelinkWindowCovering::GetInstance(); windowCovering != nullptr)
    {
        windowCovering->UpdatePositionIndicators();
    }
}

} // namespace all_devices
} // namespace app
} // namespace chip
