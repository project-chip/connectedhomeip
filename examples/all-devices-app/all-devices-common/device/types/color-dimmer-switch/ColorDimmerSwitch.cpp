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

#include "ColorDimmerSwitch.h"

#include <clusters/ColorControl/Commands.h>
#include <clusters/ColorControl/Ids.h>
#include <clusters/Identify/Ids.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OnOff/Ids.h>
#include <devices/Types.h>

using namespace chip::app::Clusters;

namespace chip::app {

namespace {
const ClusterId kClientClusters[] = { OnOff::Id, Identify::Id, LevelControl::Id, ColorControl::Id };
} // namespace

ColorDimmerSwitch::ColorDimmerSwitch(const Config & config) : DimmerSwitch(config, Device::Type::kColorDimmerSwitch) {}

CHIP_ERROR ColorDimmerSwitch::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    return out.ReferenceExisting(Span<const ClusterId>(kClientClusters));
}

CHIP_ERROR ColorDimmerSwitch::SendMoveToHueAndSaturation(uint8_t hue, uint8_t saturation, uint16_t transitionTime)
{
    return SendCommand(ColorControl::Commands::MoveToHueAndSaturation::Type{
        .hue            = hue,
        .saturation     = saturation,
        .transitionTime = transitionTime,
    });
}

CHIP_ERROR ColorDimmerSwitch::SendMoveToColor(uint16_t colorX, uint16_t colorY, uint16_t transitionTime)
{
    return SendCommand(ColorControl::Commands::MoveToColor::Type{
        .colorX         = colorX,
        .colorY         = colorY,
        .transitionTime = transitionTime,
    });
}

CHIP_ERROR ColorDimmerSwitch::SendMoveToColorTemperature(uint16_t colorTemperatureMireds, uint16_t transitionTime)
{
    return SendCommand(ColorControl::Commands::MoveToColorTemperature::Type{
        .colorTemperatureMireds = colorTemperatureMireds,
        .transitionTime         = transitionTime,
    });
}

CHIP_ERROR ColorDimmerSwitch::SendStopMoveStep()
{
    return SendCommand(ColorControl::Commands::StopMoveStep::Type{});
}

} // namespace chip::app
