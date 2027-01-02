/*
 *
 *    Copyright (c) 2024 Project CHIP Authors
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

#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/MessageDef/StatusIB.h>
#include <app/clusters/thermostat-server/CodegenIntegration.h>
#include <app/clusters/water-heater-management-server/water-heater-management-server.h>
#include <app/persistence/AttributePersistence.h>
#include <app/server-cluster/ServerClusterContext.h>
#include <app/server/Server.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>

#include <DeviceEnergyManagementDelegateImpl.h>
#include <DeviceEnergyManagementManager.h>
#include <ElectricalSensorManager.h>
#include <EnergyManagementAppCmdLineOptions.h>
#include <WaterHeaterInstance.h>
#include <WaterHeaterMain.h>
#include <WaterHeaterManufacturer.h>
#include <device-energy-management-modes.h>
#include <water-heater-mode.h>

#include <DEMConfig.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/data-model/Nullable.h>
#include <lib/support/CodeUtils.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::DeviceEnergyManagement;
using namespace chip::app::Clusters::ElectricalPowerMeasurement;
using namespace chip::app::Clusters::ElectricalEnergyMeasurement;
using namespace chip::app::Clusters::WaterHeaterManagement;

namespace {

const ElectricalEnergyMeasurement::Structs::MeasurementAccuracyRangeStruct::Type kMeasurementAccuracyRanges[] = {
    { .rangeMin   = 0,
      .rangeMax   = 1'000'000'000'000'000, // 1 million Mwh
      .percentMax = MakeOptional(static_cast<chip::Percent100ths>(500)),
      .percentMin = MakeOptional(static_cast<chip::Percent100ths>(50)) }
};

const ElectricalEnergyMeasurement::Structs::MeasurementAccuracyStruct::Type kMeasurementAccuracy = {
    .measurementType  = ElectricalEnergyMeasurement::MeasurementTypeEnum::kElectricalEnergy,
    .measured         = true,
    .minMeasuredValue = 0,
    .maxMeasuredValue = 1'000'000'000'000'000, // 1 million Mwh
    .accuracyRanges   = DataModel::List<const ElectricalEnergyMeasurement::Structs::MeasurementAccuracyRangeStruct::Type>(
        kMeasurementAccuracyRanges)
};

// Common cluster instances
std::unique_ptr<DeviceEnergyManagementDelegate> gDEMDelegate;
std::unique_ptr<DeviceEnergyManagementManager> gDEMInstance;
std::unique_ptr<ElectricalSensorManager> gESManager;
bool gCommonClustersInitialized = false;

// Water Heater specific instances
std::unique_ptr<WaterHeaterManagementDelegate> gWaterHeaterMgmtDelegate;
std::unique_ptr<WaterHeaterManagementInstance> gWaterHeaterMgmtInstance;
std::unique_ptr<WaterHeaterManufacturer> gWaterHeaterManufacturer;

using WaterHeaterThermostatCluster =
    Thermostat::ThermostatCluster<Thermostat::Delegate, Thermostat::ThermostatHeatingSetpoints::Delegate>;

// Heating-only Thermostat on the water heater endpoint. LocalTemperature is the tank water temperature and
// OccupiedHeatingSetpoint is the tank's target temperature, kept in step with the Water Heater Management delegate.
class WaterHeaterThermostatDelegate : public Thermostat::Delegate,
                                      public Thermostat::ThermostatHeatingSetpoints::Delegate,
                                      public WaterTemperatureObserver,
                                      public WaterHeaterMode::ModeObserver
{
public:
    static constexpr Thermostat::temperature kAbsMinHeatSetpointLimit = 0;
    static constexpr Thermostat::temperature kAbsMaxHeatSetpointLimit = 10000;

    void SetEndpointId(EndpointId endpointId) { mEndpointId = endpointId; }
    Thermostat::temperature GetSetpoint() const { return mOccupiedHeatingSetpoint; }

    // Thermostat::Delegate and Thermostat::ThermostatHeatingSetpoints::Delegate
    CHIP_ERROR Startup(ServerClusterContext & context) override
    {
        mStorage = &context.attributeStorage;

        AttributePersistence persistence(*mStorage);
        persistence.LoadNativeEndianValue({ mEndpointId, Thermostat::Id, Thermostat::Attributes::OccupiedHeatingSetpoint::Id },
                                          mOccupiedHeatingSetpoint, mOccupiedHeatingSetpoint);
        persistence.LoadNativeEndianValue({ mEndpointId, Thermostat::Id, Thermostat::Attributes::SystemMode::Id }, mSystemMode,
                                          mSystemMode);

        if (gWaterHeaterMgmtDelegate)
        {
            gWaterHeaterMgmtDelegate->SetTargetWaterTemperature(mOccupiedHeatingSetpoint);
        }
        return CHIP_NO_ERROR;
    }

    void Shutdown(ClusterShutdownType) override { mStorage = nullptr; }

    FabricTable & GetFabricTable() const override { return Server::GetInstance().GetFabricTable(); }

    DataModel::Nullable<Thermostat::temperature> GetLocalTemperature() const override { return mLocalTemperature; }
    Protocols::InteractionModel::Status SetLocalTemperature(DataModel::Nullable<Thermostat::temperature> localTemperature,
                                                            bool & changed) override
    {
        changed           = (mLocalTemperature != localTemperature);
        mLocalTemperature = localTemperature;
        return Protocols::InteractionModel::Status::Success;
    }

    Thermostat::SystemModeEnum GetSystemMode() const override { return mSystemMode; }
    Protocols::InteractionModel::Status SetSystemMode(Thermostat::SystemModeEnum systemMode, bool & changed) override
    {
        using Protocols::InteractionModel::Status;

        changed = false;
        VerifyOrReturnValue(systemMode == Thermostat::SystemModeEnum::kOff || systemMode == Thermostat::SystemModeEnum::kHeat,
                            Status::ConstraintError);

        Status status = Status::Success;
        if (mReflectingWaterHeaterMode)
        {
            // The Water Heater Mode has already changed, so SystemMode follows it even if it cannot be stored
            LogErrorOnFailure(StatusIB(StoreSystemMode(systemMode)).ToChipError());
        }
        else
        {
            VerifyOrReturnValue(gWaterHeaterMgmtDelegate && WaterHeaterMode::Instance() != nullptr, Status::InvalidInState);

            // Stored before anything changes, so that a storage failure leaves the heater and SystemMode as they were
            Status storeStatus = StoreSystemMode(systemMode);
            VerifyOrReturnValue(storeStatus == Status::Success, storeStatus);

            uint8_t currentMode = WaterHeaterMode::Instance()->GetCurrentMode();
            uint8_t targetMode  = currentMode;
            if (systemMode == Thermostat::SystemModeEnum::kOff)
            {
                targetMode = WaterHeaterMode::kModeOff;
            }
            else if (currentMode == WaterHeaterMode::kModeOff)
            {
                targetMode = mLastHeatingMode;
            }

            if (targetMode != currentMode)
            {
                mApplyingSystemMode = true;
                status              = gWaterHeaterMgmtDelegate->SetWaterHeaterMode(targetMode);
                mApplyingSystemMode = false;

                if (status != Status::Success && WaterHeaterMode::Instance()->GetCurrentMode() != targetMode)
                {
                    LogErrorOnFailure(StatusIB(StoreSystemMode(mSystemMode)).ToChipError());
                    return status;
                }
            }
        }

        changed     = (mSystemMode != systemMode);
        mSystemMode = systemMode;

        // The Mode can be applied and the heating still fail, and the cluster does not report a failed write
        if (status != Status::Success && changed)
        {
            WaterHeaterThermostatCluster * cluster = Thermostat::FindClusterOnEndpoint<WaterHeaterThermostatCluster>(mEndpointId);
            if (cluster != nullptr)
            {
                cluster->NotifyAttributeChanged(Thermostat::Attributes::SystemMode::Id);
            }
        }
        return status;
    }

    Thermostat::ControlSequenceOfOperationEnum GetControlSequenceOfOperation() const override
    {
        return Thermostat::ControlSequenceOfOperationEnum::kHeatingOnly;
    }
    Protocols::InteractionModel::Status SetControlSequenceOfOperation(Thermostat::ControlSequenceOfOperationEnum sequence,
                                                                      bool & changed) override
    {
        changed = false;
        return sequence == Thermostat::ControlSequenceOfOperationEnum::kHeatingOnly
            ? Protocols::InteractionModel::Status::Success
            : Protocols::InteractionModel::Status::ConstraintError;
    }

    Protocols::InteractionModel::Status GetRunningMode(Thermostat::ThermostatRunningModeEnum &) const override
    {
        return Protocols::InteractionModel::Status::UnsupportedAttribute;
    }
    Protocols::InteractionModel::Status SetRunningMode(Thermostat::ThermostatRunningModeEnum, bool & changed) override
    {
        changed = false;
        return Protocols::InteractionModel::Status::UnsupportedAttribute;
    }
    Protocols::InteractionModel::Status GetRunningState(BitMask<Thermostat::RelayStateBitmap> & runningState) const override
    {
        runningState = mRunningState;
        return Protocols::InteractionModel::Status::Success;
    }
    Protocols::InteractionModel::Status SetRunningState(BitMask<Thermostat::RelayStateBitmap> runningState, bool & changed) override
    {
        changed       = (mRunningState != runningState);
        mRunningState = runningState;
        return Protocols::InteractionModel::Status::Success;
    }
    Protocols::InteractionModel::Status SetRemoteSensing(BitMask<Thermostat::RemoteSensingBitmap>, bool & changed) override
    {
        changed = false;
        return Protocols::InteractionModel::Status::UnsupportedAttribute;
    }

    // Thermostat::ThermostatHeatingSetpoints::Delegate
    Protocols::InteractionModel::Status GetOccupiedHeatingSetpoint(Thermostat::temperature & setpoint) const override
    {
        setpoint = mOccupiedHeatingSetpoint;
        return Protocols::InteractionModel::Status::Success;
    }
    Protocols::InteractionModel::Status SetOccupiedHeatingSetpoint(Thermostat::temperature setpoint, bool & changed) override
    {
        changed = false;
        VerifyOrReturnValue(StoreSetpoint(setpoint) == Protocols::InteractionModel::Status::Success,
                            Protocols::InteractionModel::Status::Failure);

        changed                  = (mOccupiedHeatingSetpoint != setpoint);
        mOccupiedHeatingSetpoint = setpoint;
        if (gWaterHeaterMgmtDelegate)
        {
            gWaterHeaterMgmtDelegate->SetTargetWaterTemperature(setpoint);
        }
        return Protocols::InteractionModel::Status::Success;
    }
    Protocols::InteractionModel::Status GetAbsMinHeatSetpointLimit(Thermostat::temperature & limit) const override
    {
        limit = kAbsMinHeatSetpointLimit;
        return Protocols::InteractionModel::Status::Success;
    }
    Protocols::InteractionModel::Status GetAbsMaxHeatSetpointLimit(Thermostat::temperature & limit) const override
    {
        limit = kAbsMaxHeatSetpointLimit;
        return Protocols::InteractionModel::Status::Success;
    }

    // WaterTemperatureObserver
    void OnWaterTemperatureChanged(int16_t waterTemperature) override
    {
        WaterHeaterThermostatCluster * cluster = Thermostat::FindClusterOnEndpoint<WaterHeaterThermostatCluster>(mEndpointId);
        if (cluster == nullptr)
        {
            mLocalTemperature = DataModel::MakeNullable(waterTemperature);
            return;
        }
        LogErrorOnFailure(StatusIB(cluster->SetLocalTemperature(DataModel::MakeNullable(waterTemperature))).ToChipError());
    }
    void OnTargetWaterTemperatureChanged(int16_t targetWaterTemperature) override
    {
        VerifyOrReturn(mOccupiedHeatingSetpoint != targetWaterTemperature);
        mOccupiedHeatingSetpoint = targetWaterTemperature;
        LogErrorOnFailure(StatusIB(StoreSetpoint(targetWaterTemperature)).ToChipError());

        WaterHeaterThermostatCluster * cluster = Thermostat::FindClusterOnEndpoint<WaterHeaterThermostatCluster>(mEndpointId);
        VerifyOrReturn(cluster != nullptr);
        cluster->NotifyAttributeChanged(Thermostat::Attributes::OccupiedHeatingSetpoint::Id);
    }
    void OnHeatDemandChanged(bool heating) override
    {
        BitMask<Thermostat::RelayStateBitmap> runningState;
        runningState.Set(Thermostat::RelayStateBitmap::kHeat, heating);

        WaterHeaterThermostatCluster * cluster = Thermostat::FindClusterOnEndpoint<WaterHeaterThermostatCluster>(mEndpointId);
        if (cluster == nullptr)
        {
            mRunningState = runningState;
            return;
        }
        LogErrorOnFailure(StatusIB(cluster->SetRunningState(runningState)).ToChipError());
    }

    // WaterHeaterMode::ModeObserver
    void OnWaterHeaterModeChanged(uint8_t mode) override
    {
        if (mode != WaterHeaterMode::kModeOff)
        {
            mLastHeatingMode = mode;
        }
        VerifyOrReturn(!mApplyingSystemMode);

        // The Mode cluster stores the new mode after this notification, so the heating is re-evaluated once it has.
        LogErrorOnFailure(DeviceLayer::SystemLayer().ScheduleLambda([] {
            if (gWaterHeaterMgmtDelegate)
            {
                LogErrorOnFailure(StatusIB(gWaterHeaterMgmtDelegate->ChangeHeatingIfNecessary()).ToChipError());
            }
        }));

        Thermostat::SystemModeEnum systemMode =
            (mode == WaterHeaterMode::kModeOff) ? Thermostat::SystemModeEnum::kOff : Thermostat::SystemModeEnum::kHeat;
        VerifyOrReturn(mSystemMode != systemMode);

        WaterHeaterThermostatCluster * cluster = Thermostat::FindClusterOnEndpoint<WaterHeaterThermostatCluster>(mEndpointId);
        if (cluster == nullptr)
        {
            mSystemMode = systemMode;
            LogErrorOnFailure(StatusIB(StoreSystemMode(systemMode)).ToChipError());
            return;
        }
        mReflectingWaterHeaterMode = true;
        LogErrorOnFailure(StatusIB(cluster->SetSystemMode(systemMode)).ToChipError());
        mReflectingWaterHeaterMode = false;
    }

private:
    EndpointId mEndpointId                                         = kInvalidEndpointId;
    DataModel::Nullable<Thermostat::temperature> mLocalTemperature = DataModel::NullNullable;
    Thermostat::SystemModeEnum mSystemMode                         = Thermostat::SystemModeEnum::kHeat;
    Thermostat::temperature mOccupiedHeatingSetpoint               = 6000;
    BitMask<Thermostat::RelayStateBitmap> mRunningState;
    AttributePersistenceProvider * mStorage = nullptr;
    uint8_t mLastHeatingMode                = WaterHeaterMode::kModeManual;
    bool mApplyingSystemMode                = false;
    bool mReflectingWaterHeaterMode         = false;

    Protocols::InteractionModel::Status StoreSetpoint(Thermostat::temperature setpoint)
    {
        using Protocols::InteractionModel::Status;
        VerifyOrReturnValue(mStorage != nullptr, Status::Success);
        CHIP_ERROR err = AttributePersistence(*mStorage).StoreNativeEndianValue(
            { mEndpointId, Thermostat::Id, Thermostat::Attributes::OccupiedHeatingSetpoint::Id }, setpoint);
        return err == CHIP_NO_ERROR ? Status::Success : Status::Failure;
    }

    Protocols::InteractionModel::Status StoreSystemMode(Thermostat::SystemModeEnum systemMode)
    {
        using Protocols::InteractionModel::Status;
        VerifyOrReturnValue(mStorage != nullptr, Status::Success);
        CHIP_ERROR err = AttributePersistence(*mStorage).StoreNativeEndianValue(
            { mEndpointId, Thermostat::Id, Thermostat::Attributes::SystemMode::Id }, systemMode);
        return err == CHIP_NO_ERROR ? Status::Success : Status::Failure;
    }
};

WaterHeaterThermostatDelegate gThermostatDelegate;

/*
 *  @brief  Creates a Delegate and Instance for Water Heater Management cluster
 *
 * The Instance is a container around the Delegate, so
 * create the Delegate first, then wrap it in the Instance
 * Then call the Instance->Init() to register the attribute and command handlers
 */
CHIP_ERROR WaterHeaterManagementInit(EndpointId endpointId)
{
    CHIP_ERROR err;

    if (gWaterHeaterMgmtDelegate || gWaterHeaterMgmtInstance)
    {
        ChipLogError(AppServer, "WaterHeaterManager Instance or Delegate already exist.");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    gWaterHeaterMgmtDelegate = std::make_unique<WaterHeaterManagementDelegate>(endpointId);
    if (!gWaterHeaterMgmtDelegate)
    {
        ChipLogError(AppServer, "Failed to allocate memory for WaterHeaterManagementDelegate");
        return CHIP_ERROR_NO_MEMORY;
    }

    /* Manufacturer may optionally not support all features, commands & attributes */
    gWaterHeaterMgmtInstance = std::make_unique<WaterHeaterManagementInstance>(
        EndpointId(endpointId), *gWaterHeaterMgmtDelegate,
        BitMask<WaterHeaterManagement::Feature>(WaterHeaterManagement::Feature::kEnergyManagement,
                                                WaterHeaterManagement::Feature::kTankPercent));
    if (!gWaterHeaterMgmtInstance)
    {
        ChipLogError(AppServer, "Failed to allocate memory for WaterHeaterManagementInstance");
        gWaterHeaterMgmtDelegate.reset();
        return CHIP_ERROR_NO_MEMORY;
    }

    /* Register Attribute & Command handlers */
    err = gWaterHeaterMgmtInstance->Init();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "gWaterHeaterMgmtInstance->Init failed: %" CHIP_ERROR_FORMAT, err.Format());
        gWaterHeaterMgmtInstance.reset();
        gWaterHeaterMgmtDelegate.reset();
        return err;
    }

    gWaterHeaterMgmtDelegate->SetWaterHeaterManagementInstance(*gWaterHeaterMgmtInstance);
    gWaterHeaterMgmtDelegate->SetWaterTemperatureObserver(&gThermostatDelegate);
    gWaterHeaterMgmtDelegate->SetTargetWaterTemperature(gThermostatDelegate.GetSetpoint());
    gThermostatDelegate.OnWaterTemperatureChanged(gWaterHeaterMgmtDelegate->GetWaterTemperature());
    WaterHeaterMode::SetModeObserver(&gThermostatDelegate);
    if (WaterHeaterMode::Instance() != nullptr)
    {
        gThermostatDelegate.OnWaterHeaterModeChanged(WaterHeaterMode::Instance()->GetCurrentMode());
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR WaterHeaterManagementShutdown()
{
    /* Do this in the order Instance first, then delegate
     * Ensure we call the Instance->Shutdown to free attribute & command handlers first
     */
    if (gWaterHeaterMgmtInstance)
    {
        /* Deregister attribute & command handlers */
        gWaterHeaterMgmtInstance->Shutdown();
        gWaterHeaterMgmtInstance.reset();
    }

    if (gWaterHeaterMgmtDelegate)
    {
        gWaterHeaterMgmtDelegate.reset();
    }

    return CHIP_NO_ERROR;
}

/*
 *  @brief  Creates a WaterHeaterManufacturer class to hold the Water Heater Management cluster
 *
 * The Instance is a container around the Delegate, so
 * create the Delegate first, then wrap it in the Instance
 * Then call the Instance->Init() to register the attribute and command handlers
 */
CHIP_ERROR WaterHeaterManufacturerInit()
{
    CHIP_ERROR err;

    if (gWaterHeaterManufacturer)
    {
        ChipLogError(AppServer, "WaterHeaterManufacturer already exist.");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    /* Now create WaterHeaterManufacturer */
    gWaterHeaterManufacturer = std::make_unique<WaterHeaterManufacturer>(gWaterHeaterMgmtInstance.get());
    if (!gWaterHeaterManufacturer)
    {
        ChipLogError(AppServer, "Failed to allocate memory for WaterHeaterManufacturer");
        return CHIP_ERROR_NO_MEMORY;
    }

    /* Call Manufacturer specific init */
    err = gWaterHeaterManufacturer->Init();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Init failed on gWaterHeaterManufacturer");
        gWaterHeaterManufacturer.reset();
        return err;
    }

    // Let the Water Heater Management Delegate know about the WaterHeaterManufacturer object.
    gWaterHeaterMgmtDelegate->SetWaterHeaterManufacturer(*gWaterHeaterManufacturer);

    return CHIP_NO_ERROR;
}

CHIP_ERROR WaterHeaterManufacturerShutdown()
{
    if (gWaterHeaterManufacturer)
    {
        /* Shutdown the WaterHeaterManufacturer */
        TEMPORARY_RETURN_IGNORED gWaterHeaterManufacturer->Shutdown();
        gWaterHeaterManufacturer.reset();
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR EnergyManagementCommonClustersInit(chip::EndpointId endpointId)
{
    if (!gCommonClustersInitialized)
    {
        ReturnErrorOnFailure(DeviceEnergyManagementInit(endpointId, gDEMDelegate, gDEMInstance, GetFeatureMap()));

        // Initialize ElectricalSensorManager (owns both EPM and EEM)
        gESManager = std::make_unique<ElectricalSensorManager>();
        VerifyOrReturnError(gESManager != nullptr, CHIP_ERROR_INCORRECT_STATE);

        ElectricalSensorManager::EpmConfig epmConfig{
            .features = BitMask<ElectricalPowerMeasurement::Feature, uint32_t>(
                ElectricalPowerMeasurement::Feature::kDirectCurrent, ElectricalPowerMeasurement::Feature::kAlternatingCurrent,
                ElectricalPowerMeasurement::Feature::kPolyphasePower, ElectricalPowerMeasurement::Feature::kHarmonics,
                ElectricalPowerMeasurement::Feature::kPowerQuality),
            .optionalAttributes = BitMask<ElectricalPowerMeasurement::OptionalAttributes, uint32_t>(
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeRanges,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeVoltage,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeActiveCurrent,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeReactiveCurrent,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeApparentCurrent,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeReactivePower,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeApparentPower,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeRMSVoltage,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeRMSCurrent,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeRMSPower,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeFrequency,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributePowerFactor,
                ElectricalPowerMeasurement::OptionalAttributes::kOptionalAttributeNeutralCurrent),
        };

        ElectricalSensorManager::EemConfig eemConfig{
            .features = BitMask<ElectricalEnergyMeasurement::Feature, uint32_t>(
                ElectricalEnergyMeasurement::Feature::kImportedEnergy, ElectricalEnergyMeasurement::Feature::kExportedEnergy,
                ElectricalEnergyMeasurement::Feature::kCumulativeEnergy, ElectricalEnergyMeasurement::Feature::kPeriodicEnergy),
            .optionalAttributes = ElectricalEnergyMeasurementCluster::OptionalAttributesSet()
                                      .Set<ElectricalEnergyMeasurement::Attributes::CumulativeEnergyReset::Id>(),
            .accuracyStruct = kMeasurementAccuracy,
        };

        ElectricalSensorManager::PtConfig ptConfig{
            .features = BitMask<PowerTopology::Feature, uint32_t>(PowerTopology::Feature::kNodeTopology),
        };

        ReturnErrorOnFailure(gESManager->Init(endpointId, epmConfig, eemConfig, ptConfig));

        // Set CumulativeEnergyReset struct on the EEM cluster
        ElectricalEnergyMeasurement::Structs::CumulativeEnergyResetStruct::Type resetStruct = {
            .importedResetTimestamp = MakeOptional(MakeNullable(static_cast<uint32_t>(0))),
            .exportedResetTimestamp = MakeOptional(MakeNullable(static_cast<uint32_t>(0))),
            .importedResetSystime   = MakeOptional(MakeNullable(static_cast<uint64_t>(0))),
            .exportedResetSystime   = MakeOptional(MakeNullable(static_cast<uint64_t>(0))),
        };
        if (auto * eemCluster = gESManager->GetEEMCluster())
        {
            // We can ignore the error here as the only reason for error is if the feature is not supported
            // and the feature is enabled
            RETURN_SAFELY_IGNORED eemCluster->SetCumulativeEnergyReset(MakeNullable(resetStruct));
        }
    }

    VerifyOrReturnError(gDEMDelegate && gDEMInstance, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(gESManager != nullptr, CHIP_ERROR_INCORRECT_STATE);
    gCommonClustersInitialized = true;
    return CHIP_NO_ERROR;
}

} // namespace

void MatterThermostatClusterInitCallback(EndpointId endpointId)
{
    gThermostatDelegate.SetEndpointId(endpointId);
    Thermostat::ServerInit<WaterHeaterThermostatCluster>(endpointId, gThermostatDelegate, gThermostatDelegate);
}

void MatterThermostatClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    Thermostat::ServerShutdown<WaterHeaterThermostatCluster>(endpointId, shutdownType);
}

DeviceEnergyManagement::DeviceEnergyManagementDelegate * GetDEMDelegate()
{
    VerifyOrDieWithMsg(gDEMDelegate.get() != nullptr, AppServer, "DEM Delegate is null");
    return gDEMDelegate.get();
}

ElectricalSensorManager * GetESManager()
{
    return gESManager.get();
}

WaterHeaterManufacturer * WaterHeaterManagement::GetWaterHeaterManufacturer()
{
    return gWaterHeaterManufacturer.get();
}

void WaterHeaterApplicationInit()
{
    auto endpointId = GetEnergyDeviceEndpointId();
    VerifyOrDie(EnergyManagementCommonClustersInit(endpointId) == CHIP_NO_ERROR);

    // Initialize Water Heater specific clusters
    VerifyOrDie(WaterHeaterManagementInit(endpointId) == CHIP_NO_ERROR);
    VerifyOrDie(WaterHeaterManufacturerInit() == CHIP_NO_ERROR);

    /* For Device Energy Management we need the ESA to be Online and ready to accept commands */
    TEMPORARY_RETURN_IGNORED gDEMDelegate->SetESAState(ESAStateEnum::kOnline);
    TEMPORARY_RETURN_IGNORED gDEMDelegate->SetESAType(ESATypeEnum::kWaterHeating);
    gDEMDelegate->SetDEMManufacturerDelegate(*gWaterHeaterManufacturer.get());

    // Set the abs min and max power
    // Simulating a heat pump water heater with a max power of 5.6KW
    TEMPORARY_RETURN_IGNORED gDEMDelegate->SetAbsMinPower(0);       // 0KW
    TEMPORARY_RETURN_IGNORED gDEMDelegate->SetAbsMaxPower(5600000); // 5.6KW
}

void WaterHeaterApplicationShutdown()
{
    ChipLogDetail(AppServer, "Water Heater App: WaterHeaterShutdown()");

    /* Shutdown in reverse order that they were created */
    if (gESManager)
    {
        gESManager->Shutdown();
        gESManager.reset();
    }
    DeviceEnergyManagementShutdown(gDEMInstance, gDEMDelegate);

    // Shutdown Water Heater specific clusters
    TEMPORARY_RETURN_IGNORED WaterHeaterManufacturerShutdown();
    TEMPORARY_RETURN_IGNORED WaterHeaterManagementShutdown();

    DeviceEnergyManagementMode::Shutdown();
    WaterHeaterMode::Shutdown();
}

EndpointId GetIdentifyEndpointId()
{
    return GetEnergyDeviceEndpointId();
}
