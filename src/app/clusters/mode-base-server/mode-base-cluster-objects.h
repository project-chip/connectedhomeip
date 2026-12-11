/*
 *
 *    Copyright (c) 2023-2026 Project CHIP Authors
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

#include <app-common/zap-generated/cluster-objects.h>
#include <app/util/util.h>
#include <clusters/DeviceEnergyManagementMode/AttributeIds.h>
#include <clusters/DeviceEnergyManagementMode/Attributes.h>
#include <clusters/DeviceEnergyManagementMode/CommandIds.h>
#include <clusters/DeviceEnergyManagementMode/Commands.h>
#include <clusters/DeviceEnergyManagementMode/Enums.h>
#include <clusters/DeviceEnergyManagementMode/Metadata.h>
#include <clusters/DishwasherMode/Metadata.h>
#include <clusters/EnergyEvseMode/Metadata.h>
#include <clusters/LaundryWasherMode/Metadata.h>
#include <clusters/MicrowaveOvenMode/Metadata.h>
#include <clusters/OvenMode/Metadata.h>
#include <clusters/RefrigeratorAndTemperatureControlledCabinetMode/Metadata.h>
#include <clusters/RvcCleanMode/Metadata.h>
#include <clusters/RvcRunMode/Metadata.h>
#include <clusters/ThermostatMode/AttributeIds.h>
#include <clusters/ThermostatMode/Attributes.h>
#include <clusters/ThermostatMode/CommandIds.h>
#include <clusters/ThermostatMode/Commands.h>
#include <clusters/ThermostatMode/Enums.h>
#include <clusters/ThermostatMode/Metadata.h>
#include <clusters/WaterHeaterMode/Metadata.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/TypeTraits.h>

#include <utility>

namespace chip::app::Clusters::ModeBase {

struct ClusterEntry
{
    ClusterId id;
    uint32_t revision;
};

// Aliased Mode Base clusters defined in the specification
constexpr ClusterEntry kDeviceEnergyManagementMode = { DeviceEnergyManagementMode::Id, DeviceEnergyManagementMode::kRevision };
constexpr ClusterEntry kDishwasherMode             = { DishwasherMode::Id, DishwasherMode::kRevision };
constexpr ClusterEntry kEnergyEvseMode             = { EnergyEvseMode::Id, EnergyEvseMode::kRevision };
constexpr ClusterEntry kLaundryWasherMode          = { LaundryWasherMode::Id, LaundryWasherMode::kRevision };
constexpr ClusterEntry kMicrowaveOvenMode          = { MicrowaveOvenMode::Id, MicrowaveOvenMode::kRevision };
constexpr ClusterEntry kOvenMode                   = { OvenMode::Id, OvenMode::kRevision };
constexpr ClusterEntry kRefrigeratorAndTemperatureControlledCabinetMode = {
    RefrigeratorAndTemperatureControlledCabinetMode::Id, RefrigeratorAndTemperatureControlledCabinetMode::kRevision
};
constexpr ClusterEntry kRvcCleanMode    = { RvcCleanMode::Id, RvcCleanMode::kRevision };
constexpr ClusterEntry kRvcRunMode      = { RvcRunMode::Id, RvcRunMode::kRevision };
constexpr ClusterEntry kThermostatMode  = { ThermostatMode::Id, ThermostatMode::kRevision };
constexpr ClusterEntry kWaterHeaterMode = { WaterHeaterMode::Id, WaterHeaterMode::kRevision };

// All aliased clusters share mandatory attributes and commands (except MicrowaveOvenMode).
<<<<<<< HEAD
namespace Commands = ThermostatMode::Commands;
=======
// The CoreModes feature is only allowed on ThermostatMode.
namespace Commands {
namespace ChangeToMode          = DeviceEnergyManagementMode::Commands::ChangeToMode;
namespace ChangeToModeResponse  = DeviceEnergyManagementMode::Commands::ChangeToModeResponse;
namespace ChangeToModeByCoreTag = ThermostatMode::Commands::ChangeToModeByCoreTag;
} // namespace Commands
>>>>>>> d60ec3f (Regenerate mode base and derived cluster XML (#75857))

namespace Attributes {

namespace SupportedModes = DeviceEnergyManagementMode::Attributes::SupportedModes;
namespace CurrentMode    = DeviceEnergyManagementMode::Attributes::CurrentMode;

namespace StartUpMode {
static constexpr AttributeId Id = 0x00000002;
struct TypeInfo
{
    using Type             = DataModel::Nullable<uint8_t>;
    using DecodableType    = DataModel::Nullable<uint8_t>;
    using DecodableArgType = const DecodableType &;

    static constexpr AttributeId GetAttributeId() { return StartUpMode::Id; }
    static constexpr bool MustUseTimedWrite() { return false; }
};
inline constexpr DataModel::AttributeEntry kMetadataEntry(StartUpMode::Id, BitFlags<DataModel::AttributeQualityFlags>(),
                                                          Access::Privilege::kView, Access::Privilege::kOperate);
} // namespace StartUpMode

namespace OnMode {
static constexpr AttributeId Id = 0x00000003;
struct TypeInfo
{
    using Type             = DataModel::Nullable<uint8_t>;
    using DecodableType    = DataModel::Nullable<uint8_t>;
    using DecodableArgType = const DecodableType &;

    static constexpr AttributeId GetAttributeId() { return OnMode::Id; }
    static constexpr bool MustUseTimedWrite() { return false; }
};
inline constexpr DataModel::AttributeEntry kMetadataEntry(OnMode::Id, BitFlags<DataModel::AttributeQualityFlags>(),
                                                          Access::Privilege::kView, Access::Privilege::kOperate);
} // namespace OnMode

namespace CoreModeTags = ThermostatMode::Attributes::CoreModeTags;

constexpr std::array<DataModel::AttributeEntry, 2> kMandatoryMetadata = {
    SupportedModes::kMetadataEntry,
    CurrentMode::kMetadataEntry,
};

namespace GeneratedCommandList = DeviceEnergyManagementMode::Attributes::GeneratedCommandList;
namespace AcceptedCommandList  = DeviceEnergyManagementMode::Attributes::AcceptedCommandList;
namespace AttributeList        = DeviceEnergyManagementMode::Attributes::AttributeList;
namespace FeatureMap           = DeviceEnergyManagementMode::Attributes::FeatureMap;
namespace ClusterRevision      = DeviceEnergyManagementMode::Attributes::ClusterRevision;

} // namespace Attributes

// enums
// Enum for ModeTag
enum class ModeTag : uint16_t
{
    kAuto      = 0x0,
    kQuick     = 0x1,
    kQuiet     = 0x2,
    kLowNoise  = 0x3,
    kLowEnergy = 0x4,
    kVacation  = 0x5,
    kMin       = 0x6,
    kMax       = 0x7,
    kNight     = 0x8,
    kDay       = 0x9,
};

// Enum for StatusCode
enum class StatusCode : uint8_t
{
    kSuccess         = 0x0,
    kUnsupportedMode = 0x1,
    kGenericFailure  = 0x2,
    kInvalidInMode   = 0x3,
};

// Bitmap for Feature
enum class Feature : uint32_t
{
    kOnOff     = 0x1,
    kCoreModes = to_underlying(ThermostatMode::Feature::kCoreModes),
};

} // namespace chip::app::Clusters::ModeBase
