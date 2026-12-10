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
#include <cstdint>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {
namespace all_devices {

inline constexpr uint8_t kMaxLightLevel = 254;

inline void SetLightOutput(bool on, uint8_t level)
{
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
    // Match the legacy lighting and RGB output scaling.
    const uint32_t duty = on ? static_cast<uint32_t>(level) * 1000 / UINT8_MAX : 0U;
    auto & pwmManager = PwmManager::getInstance();
    ChipLogProgress(AppServer, "Light output: on=%u level=%u duty=%u", static_cast<unsigned>(on),
                    static_cast<unsigned>(level), static_cast<unsigned>(duty));
    pwmManager.setPwm(PwmManager::EAppPwm_Red, duty);
#else
    LedManager::getInstance().setLed(LedManager::EAppLed_App0, on && level != 0);
#endif
}
} // namespace all_devices
} // namespace app
} // namespace chip
