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

#include "DimmerSwitch.h"

#include <clusters/Identify/Ids.h>
#include <clusters/LevelControl/Commands.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OnOff/Ids.h>
#include <devices/Types.h>

using namespace chip::app::Clusters;

namespace chip::app {

namespace {
const ClusterId kClientClusters[] = { OnOff::Id, Identify::Id, LevelControl::Id };
} // namespace

DimmerSwitch::DimmerSwitch(const Config & config) : DimmerSwitch(config, Device::Type::kDimmerSwitch) {}

DimmerSwitch::DimmerSwitch(const Config & config, const DataModel::DeviceTypeEntry & deviceType) :
    OnOffLightSwitch(config, deviceType)
{}

CHIP_ERROR DimmerSwitch::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    return out.ReferenceExisting(Span<const ClusterId>(kClientClusters));
}

CHIP_ERROR DimmerSwitch::SendMoveToLevel(uint8_t level, DataModel::Nullable<uint16_t> transitionTime)
{
    return SendCommand(LevelControl::Commands::MoveToLevel::Type{
        .level          = level,
        .transitionTime = transitionTime,
    });
}

CHIP_ERROR DimmerSwitch::SendMove(LevelControl::MoveModeEnum moveMode, DataModel::Nullable<uint8_t> rate)
{
    return SendCommand(LevelControl::Commands::Move::Type{
        .moveMode = moveMode,
        .rate     = rate,
    });
}

CHIP_ERROR DimmerSwitch::SendStep(LevelControl::StepModeEnum stepMode, uint8_t stepSize,
                                  DataModel::Nullable<uint16_t> transitionTime)
{
    return SendCommand(LevelControl::Commands::Step::Type{
        .stepMode       = stepMode,
        .stepSize       = stepSize,
        .transitionTime = transitionTime,
    });
}

CHIP_ERROR DimmerSwitch::SendStop()
{
    return SendCommand(LevelControl::Commands::Stop::Type{});
}

} // namespace chip::app
