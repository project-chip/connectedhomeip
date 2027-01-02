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

#include <app/data-model/Nullable.h>
#include <clusters/LevelControl/Enums.h>
#include <device/types/on-off-light-switch/OnOffLightSwitch.h>

namespace chip::app {

/**
 * Dimmer Switch device type. The specification defines it as a superset of the On/Off Light Switch:
 * it additionally sends Level Control commands to the peers in the binding table of its endpoint
 * (e.g. a Dimmable Light).
 *
 * The Send* methods follow the contract documented on OnOffLightSwitch. The Level Control commands
 * are sent with an empty OptionsMask and OptionsOverride, so the Options attribute of the peer
 * decides whether a command is executed while the peer is off.
 */
class DimmerSwitch : public OnOffLightSwitch
{
public:
    explicit DimmerSwitch(const Config & config);
    ~DimmerSwitch() override = default;

    // Endpoint interface overrides
    CHIP_ERROR ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const override;

    /// @p transitionTime is in tenths of a second. Null means "as fast as the peer is able to".
    CHIP_ERROR SendMoveToLevel(uint8_t level, DataModel::Nullable<uint16_t> transitionTime);
    /// @p rate is in level units per second. Null means the default move rate of the peer.
    CHIP_ERROR SendMove(Clusters::LevelControl::MoveModeEnum moveMode, DataModel::Nullable<uint8_t> rate);
    /// @p transitionTime is in tenths of a second. Null means "as fast as the peer is able to".
    CHIP_ERROR SendStep(Clusters::LevelControl::StepModeEnum stepMode, uint8_t stepSize,
                        DataModel::Nullable<uint16_t> transitionTime);
    CHIP_ERROR SendStop();

protected:
    /// For device types that the specification defines as a superset of the Dimmer Switch.
    /// @p deviceType must outlive this object.
    DimmerSwitch(const Config & config, const DataModel::DeviceTypeEntry & deviceType);
};

} // namespace chip::app
