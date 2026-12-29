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

#include <device/types/dimmer-switch/DimmerSwitch.h>

namespace chip::app {

/**
 * Color Dimmer Switch device type. The specification defines it as a superset of the Dimmer Switch:
 * it additionally sends Color Control commands to the peers in the binding table of its endpoint
 * (e.g. an Extended Color Light).
 *
 * The Send* methods follow the contract documented on OnOffLightSwitch. The Color Control commands
 * are sent with an empty OptionsMask and OptionsOverride, so the Options attribute of the peer
 * decides whether a command is executed while the peer is off.
 *
 * Every transition time is in tenths of a second.
 */
class ColorDimmerSwitch : public DimmerSwitch
{
public:
    explicit ColorDimmerSwitch(const Config & config);
    ~ColorDimmerSwitch() override = default;

    // Endpoint interface overrides
    CHIP_ERROR ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const override;

    CHIP_ERROR SendMoveToHueAndSaturation(uint8_t hue, uint8_t saturation, uint16_t transitionTime);
    /// @p colorX and @p colorY are CIE 1931 xy chromaticity coordinates scaled by 65536.
    CHIP_ERROR SendMoveToColor(uint16_t colorX, uint16_t colorY, uint16_t transitionTime);
    CHIP_ERROR SendMoveToColorTemperature(uint16_t colorTemperatureMireds, uint16_t transitionTime);
    CHIP_ERROR SendStopMoveStep();
};

} // namespace chip::app
