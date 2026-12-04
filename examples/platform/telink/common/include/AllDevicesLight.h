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

#include "LEDManager.h"
#include "PWMManager.h"
#include <device/capabilities/dimmable-load/impl/LoggingDimmableDelegate.h>
#include <device/capabilities/on-off-load/impl/LoggingOnOffDelegate.h>
#include <device/types/dimmable-light/DimmableLight.h>
#include <device/types/on-off-light/OnOffLight.h>

#include <cstdint>

namespace chip {
namespace app {
namespace all_devices {

inline constexpr uint8_t kMaxLightLevel = 254;

inline void SetLightOutput(bool on, uint8_t level)
{
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
    PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Red, on ? static_cast<uint32_t>(level) * 1000 / kMaxLightLevel : 0U);
#else
    LedManager::getInstance().setLed(LedManager::EAppLed_App0, on && level != 0);
#endif
}

class TelinkOnOffLight : private LoggingOnOffDelegate, public OnOffLight
{
public:
    explicit TelinkOnOffLight(const Context & context) : OnOffLight(*this, *this, context.identifyDelegate, context) {}

private:
    void OnOffStartup(bool on) override
    {
        LoggingOnOffDelegate::OnOffStartup(on);
        SetLightOutput(on, kMaxLightLevel);
    }

    void OnOnOffChanged(bool on) override
    {
        LoggingOnOffDelegate::OnOnOffChanged(on);
        SetLightOutput(on, kMaxLightLevel);
    }
};

class TelinkDimmableLight : private LoggingDimmableDelegate, public DimmableLight
{
public:
    TelinkDimmableLight(const Context & context, const Config & config) :
        DimmableLight(context,
                      Delegates{
                          .onOff        = *this,
                          .levelControl = *this,
                          .effect       = *this,
                          .identify     = context.identifyDelegate,
                      },
                      config)
    {}

private:
    void OnOffStartup(bool on) override
    {
        LoggingOnOffDelegate::OnOffStartup(on);
        mOn = on;
        SetLightOutput(mOn, mLevel);
    }

    void OnOnOffChanged(bool on) override
    {
        LoggingOnOffDelegate::OnOnOffChanged(on);
        mOn = on;
        SetLightOutput(mOn, mLevel);
    }

    void OnLevelChanged(uint8_t level) override
    {
        LoggingDimmableDelegate::OnLevelChanged(level);
        mLevel = level;
        SetLightOutput(mOn, mLevel);
    }

    bool mOn       = false;
    uint8_t mLevel = 0;
};

} // namespace all_devices
} // namespace app
} // namespace chip
