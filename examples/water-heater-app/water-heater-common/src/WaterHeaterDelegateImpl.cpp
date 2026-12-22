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
#include <app/clusters/water-heater-management-server/water-heater-management-server.h>
#include <app/reporting/reporting.h>
#include <platform/CHIPDeviceLayer.h>

#include <WaterHeaterDelegateImpl.h>
#include <WaterHeaterManufacturer.h>
#include <water-heater-mode.h>

#include <algorithm>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::WaterHeaterManagement;

using Protocols::InteractionModel::Status;

WaterHeaterManagementDelegate::WaterHeaterManagementDelegate(EndpointId clustersEndpoint) :
    mpWaterHeaterMgmtInstance(nullptr), mpWaterHeaterManufacturer(nullptr), mTargetWaterTemperature(0), mWaterTemperature(0),
    mColdWaterTemperature(0), mBoostTargetTemperatureReached(false), mTankVolume(0), mEstimatedHeatRequired(0), mTankPercentage(0),
    mBoostState(BoostStateEnum::kInactive)
{}

void WaterHeaterManagementDelegate::SetWaterHeaterManagementInstance(WaterHeaterManagement::Instance & instance)
{
    mpWaterHeaterMgmtInstance = &instance;
}

void WaterHeaterManagementDelegate::SetWaterHeaterManufacturer(WaterHeaterManufacturer & WaterHeaterManufacturer)
{
    mpWaterHeaterManufacturer = &WaterHeaterManufacturer;
}

void WaterHeaterManagementDelegate::SetWaterTemperatureObserver(WaterTemperatureObserver * observer)
{
    mpWaterTemperatureObserver = observer;
}

/*********************************************************************************
 *
 * Methods implementing the WaterHeaterManagement::Delegate interace
 *
 *********************************************************************************/

BitMask<WaterHeaterHeatSourceBitmap> WaterHeaterManagementDelegate::GetHeaterTypes()
{
    return mHeaterTypes;
}

BitMask<WaterHeaterHeatSourceBitmap> WaterHeaterManagementDelegate::GetHeatDemand()
{
    return mHeatDemand;
}

uint16_t WaterHeaterManagementDelegate::GetTankVolume()
{
    return mTankVolume;
}

Energy_mWh WaterHeaterManagementDelegate::GetEstimatedHeatRequired()
{
    return mEstimatedHeatRequired;
}

Percent WaterHeaterManagementDelegate::GetTankPercentage()
{
    return mTankPercentage;
}

BoostStateEnum WaterHeaterManagementDelegate::GetBoostState()
{
    return mBoostState;
}

void WaterHeaterManagementDelegate::SetHeaterTypes(BitMask<WaterHeaterHeatSourceBitmap> heaterTypes)
{
    if (mHeaterTypes != heaterTypes)
    {
        mHeaterTypes = heaterTypes;

        MatterReportingAttributeChangeCallback(mEndpointId, WaterHeaterManagement::Id, Attributes::HeaterTypes::Id);
    }
}

void WaterHeaterManagementDelegate::SetHeatDemand(BitMask<WaterHeaterHeatSourceBitmap> heatDemand)
{
    if (mHeatDemand != heatDemand)
    {
        mHeatDemand = heatDemand;

        MatterReportingAttributeChangeCallback(mEndpointId, WaterHeaterManagement::Id, Attributes::HeatDemand::Id);

        if (mpWaterTemperatureObserver != nullptr)
        {
            mpWaterTemperatureObserver->OnHeatDemandChanged(mHeatDemand.Raw() != 0);
        }
    }
}

void WaterHeaterManagementDelegate::SetTankVolume(uint16_t tankVolume)
{
    if (mTankVolume != tankVolume)
    {
        mTankVolume = tankVolume;

        MatterReportingAttributeChangeCallback(mEndpointId, WaterHeaterManagement::Id, Attributes::TankVolume::Id);
    }
}

void WaterHeaterManagementDelegate::SetEstimatedHeatRequired(Energy_mWh estimatedHeatRequired)
{
    if (mEstimatedHeatRequired != estimatedHeatRequired)
    {
        mEstimatedHeatRequired = estimatedHeatRequired;

        MatterReportingAttributeChangeCallback(mEndpointId, WaterHeaterManagement::Id, Attributes::EstimatedHeatRequired::Id);
    }
}

void WaterHeaterManagementDelegate::SetTankPercentage(Percent tankPercentage)
{
    if (mpWaterHeaterMgmtInstance != nullptr && mpWaterHeaterMgmtInstance->HasFeature(Feature::kTankPercent))
    {
        if (mTankPercentage != tankPercentage)
        {
            mTankPercentage = tankPercentage;

            MatterReportingAttributeChangeCallback(mEndpointId, WaterHeaterManagement::Id, Attributes::TankPercentage::Id);
        }
    }
}

void WaterHeaterManagementDelegate::SetBoostState(BoostStateEnum boostState)
{
    if (mBoostState != boostState)
    {
        mBoostState = boostState;

        MatterReportingAttributeChangeCallback(mEndpointId, WaterHeaterManagement::Id, Attributes::BoostState::Id);

        // The active target temperature depends on the boost state, so the tank percentage has to follow it
        SetTankPercentage(CalculateTankPercentage());
    }
}

/**
 * @brief Handles the boost command
 *
 * Upon receipt, the Water Heater SHALL transition into the BOOST state, which SHALL cause the water in the tank (or
 * the TargetPercentage of the water, if included) to be heated towards the set point (or the TemporarySetpoint, if
 * included), which in turn may cause a call for heat, even if the mode is OFF, or is TIMED and it is during one of
 * the Off periods.
 */
Status WaterHeaterManagementDelegate::HandleBoost(uint32_t durationS, Optional<bool> oneShot, Optional<bool> emergencyBoost,
                                                  Optional<int16_t> temporarySetpoint, Optional<Percent> targetPercentage,
                                                  Optional<Percent> targetReheat)
{
    Status status = Status::Success;

    ChipLogProgress(AppServer, "HandleBoost");

    // Keep track of the boost command parameters
    mBoostOneShot           = oneShot;
    mBoostEmergencyBoost    = emergencyBoost;
    mBoostTemporarySetpoint = temporarySetpoint;
    mBoostTargetPercentage  = targetPercentage;
    mBoostTargetReheat      = targetReheat;

    mBoostTargetTemperatureReached = false;

    // If a timer is running, cancel it so we can start a new boost command with the new duration
    if (mBoostState == BoostStateEnum::kActive)
    {
        DeviceLayer::SystemLayer().CancelTimer(BoostTimerExpiry, this);
    }

    CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(System::Clock::Seconds32(durationS), BoostTimerExpiry, this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "HandleBoost: Unable to start a Boost timer: %" CHIP_ERROR_FORMAT, err.Format());

        // Not a lot we can do -> just set the boost state to inactive
        SetBoostState(BoostStateEnum::kInactive);

        return Status::Failure;
    }

    // Now running a boost command
    SetBoostState(BoostStateEnum::kActive);

    // A Boost replacing an active one leaves the state unchanged but may change the target temperature
    SetTankPercentage(CalculateTankPercentage());

    if (mpWaterHeaterManufacturer != nullptr)
    {
        status = mpWaterHeaterManufacturer->BoostCommandStarted(durationS, oneShot, emergencyBoost, temporarySetpoint,
                                                                targetPercentage, targetReheat);
    }
    else
    {
        status = Status::InvalidInState;
        ChipLogError(AppServer, "HandleBoost: mpWaterHeaterManufacturer == nullptr");
    }

    VerifyOrReturnValue(status == Status::Success, status);

    // Generate the BoostStarted event first: the heating evaluation may end a one-shot boost and generate BoostEnded
    err = GenerateBoostStartedEvent(durationS, oneShot, emergencyBoost, temporarySetpoint, targetPercentage, targetReheat);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "HandleBoost: Failed to generate BoostStarted event: %" CHIP_ERROR_FORMAT, err.Format());
    }

    // See if the heat needs to be turned on or off as a result of this boost command
    status = ChangeHeatingIfNecessary();
    VerifyOrReturnValue(status == Status::Success, status);

    return (err == CHIP_NO_ERROR) ? Status::Success : Status::Failure;
}

void WaterHeaterManagementDelegate::BoostTimerExpiry(System::Layer * systemLayer, void * delegate)
{
    WaterHeaterManagementDelegate * dg = static_cast<WaterHeaterManagementDelegate *>(delegate);

    dg->HandleBoostTimerExpiry();
}

/**
 * @brief Timer for handling the completion of a boost command
 */
void WaterHeaterManagementDelegate::HandleBoostTimerExpiry()
{
    ChipLogError(AppServer, "HandleBoostTimerExpiry");

    // The PowerAdjustment is no longer in progress
    SetBoostState(BoostStateEnum::kInactive);

    if (mpWaterHeaterManufacturer != nullptr)
    {
        mpWaterHeaterManufacturer->BoostCommandFinished();
    }
    else
    {
        ChipLogError(AppServer, "HandleBoostTimerExpiry: mpWaterHeaterManufacturer == nullptr");
    }

    // Note ChangeHeatingIfNecessary can generate a BoostEnded event but only if the boost state is kActive
    // which it cannot be when called from here.
    ChangeHeatingIfNecessary();

    CHIP_ERROR err = GenerateBoostEndedEvent();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "HandleBoostTimerExpiry: Failed to generate BoostEnded event: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

/**
 * @brief Cancels a boost command
 *
 * Upon receipt, the Water Heater SHALL transition back from the BOOST state to the previous mode (e.g. OFF, MANUAL or TIMED).
 */
Status WaterHeaterManagementDelegate::HandleCancelBoost()
{
    ChipLogProgress(AppServer, "HandleCancelBoost");

    if (mBoostState == BoostStateEnum::kActive)
    {
        SetBoostState(BoostStateEnum::kInactive);
        mBoostEmergencyBoost.ClearValue();

        DeviceLayer::SystemLayer().CancelTimer(BoostTimerExpiry, this);

        VerifyOrReturnValue(mpWaterHeaterManufacturer != nullptr, Status::InvalidInState);

        Status status = mpWaterHeaterManufacturer->BoostCommandCancelled();
        VerifyOrReturnValue(status == Status::Success, status);

        // Note ChangeHeatingIfNecessary can generate a BoostEnded event but only if the boost state is kActive
        // which it cannot be when called from here.
        status = ChangeHeatingIfNecessary();
        VerifyOrReturnValue(status == Status::Success, status);

        CHIP_ERROR err = GenerateBoostEndedEvent();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(AppServer, "HandleCancelBoost: Failed to generate BoostEnded event: %" CHIP_ERROR_FORMAT, err.Format());

            return Status::Failure;
        }
    }

    return Status::Success;
}

/*********************************************************************************
 *
 * WaterHeaterManagementDelegate specific methods
 *
 *********************************************************************************/

int16_t WaterHeaterManagementDelegate::GetActiveTargetWaterTemperature() const
{
    // Determine the target temperature. If a boost command is in progress and has a mBoostTemporarySetpoint value use that as the
    // target temperature.
    // Note, in practise the actual heating is likely to be controlled by the thermostat's occupiedHeatingSetpoint most of the
    // time, and the TemporarySetpoint (if not null) would be overiding the thermostat's occupiedHeatingSetpoint.
    // mTargetWaterTemperature is the thermostat's occupiedHeatingSetpoint.
    int16_t targetTemperature = (mBoostState == BoostStateEnum::kActive && mBoostTemporarySetpoint.HasValue())
        ? mBoostTemporarySetpoint.Value()
        : mTargetWaterTemperature;

    return targetTemperature;
}

uint8_t WaterHeaterManagementDelegate::CalculateTankPercentage() const
{
    int32_t tankPercentage;
    int32_t divisor = static_cast<int32_t>(GetActiveTargetWaterTemperature()) - static_cast<int32_t>(mColdWaterTemperature);

    tankPercentage = 100;
    if (divisor > 0)
    {
        tankPercentage = 100 * (static_cast<int32_t>(mWaterTemperature) - static_cast<int32_t>(mColdWaterTemperature)) / divisor;
    }

    tankPercentage = std::min(tankPercentage, static_cast<int32_t>(100));
    tankPercentage = std::max(tankPercentage, static_cast<int32_t>(0));

    return static_cast<uint8_t>(tankPercentage);
}

void WaterHeaterManagementDelegate::SetColdWaterTemperature(int16_t coldWaterTemperature)
{
    mColdWaterTemperature = coldWaterTemperature;
}

void WaterHeaterManagementDelegate::SetWaterTemperature(int16_t waterTemperature)
{
    mWaterTemperature = waterTemperature;

    if (mpWaterTemperatureObserver != nullptr)
    {
        mpWaterTemperatureObserver->OnWaterTemperatureChanged(mWaterTemperature);
    }

    if (mpWaterHeaterMgmtInstance != nullptr && mpWaterHeaterMgmtInstance->HasFeature(Feature::kTankPercent))
    {
        // Recalculate the tankPercentage as the waterTemperature has changed
        SetTankPercentage(CalculateTankPercentage());
    }

    // See if the heat needs to be turned on or off
    ChangeHeatingIfNecessary();
}

void WaterHeaterManagementDelegate::SetTargetWaterTemperature(int16_t targetWaterTemperature)
{
    mTargetWaterTemperature = targetWaterTemperature;

    if (mpWaterTemperatureObserver != nullptr)
    {
        mpWaterTemperatureObserver->OnTargetWaterTemperatureChanged(mTargetWaterTemperature);
    }

    if (mpWaterHeaterMgmtInstance != nullptr && mpWaterHeaterMgmtInstance->HasFeature(Feature::kTankPercent))
    {
        // Recalculate the tankPercentage as the target temperature has changed
        SetTankPercentage(CalculateTankPercentage());
    }

    // See if the heat needs to be turned on or off
    ChangeHeatingIfNecessary();
}

void WaterHeaterManagementDelegate::DrawOffHotWater(Percent percentageReplaced, int16_t replacedWaterTemperature)
{
    // First calculate the new average water temperature
    mWaterTemperature = static_cast<int16_t>(
        (mWaterTemperature * (100 - percentageReplaced) + replacedWaterTemperature * percentageReplaced) / 100);

    if (mpWaterTemperatureObserver != nullptr)
    {
        mpWaterTemperatureObserver->OnWaterTemperatureChanged(mWaterTemperature);
    }

    // Replaces percentageReplaced% of the water in the tank with water of a temperature replacedWaterTemperature
    // Only supported if the kTankPercent feature is supported.
    if (mpWaterHeaterMgmtInstance != nullptr && mpWaterHeaterMgmtInstance->HasFeature(Feature::kTankPercent))
    {
        SetTankPercentage(CalculateTankPercentage());

        ChangeHeatingIfNecessary();
    }
}

bool WaterHeaterManagementDelegate::HasWaterTemperatureReachedTarget() const
{
    int16_t targetTemperature = GetActiveTargetWaterTemperature();

    if (mBoostState == BoostStateEnum::kActive)
    {
        if (mBoostTargetTemperatureReached && mBoostTargetReheat.HasValue())
        {
            // If the tank supports the TankPercent feature, and the heating by this Boost command has ceased because the
            // TargetPercentage of the water in the tank has been heated to the set point (or TemporarySetpoint if included),
            // mBoostTargetReheat indicates the percentage to which the hot water in the tank SHALL be allowed to fall before
            // again beginning to reheat it.
            //
            // For example if the TargetPercentage was 80%, and the TargetReheat was 40%, then after initial heating to 80% hot
            // water, the tank may have hot water drawn off until only 40% hot water remains. At this point the heater will begin to
            // heat back up to 80% of hot water. If this field and the OneShot field were both omitted, heating would begin again
            // after any water draw which reduced the TankPercentage below 80%.

            // If this field is included then the TargetPercentage field SHALL also be included, and the OneShot excluded.
            VerifyOrReturnValue(mTankPercentage >= mBoostTargetReheat.Value(), false);
        }
        else if (mBoostTargetPercentage.HasValue())
        {
            // If tank percentage is supported AND the targetPercentage.HasValue() then use target percentage to heat up.
            VerifyOrReturnValue(mTankPercentage >= mBoostTargetPercentage.Value(), false);
        }
        else
        {
            VerifyOrReturnValue(mWaterTemperature >= targetTemperature, false);
        }
    }
    else
    {
        // Just relying on mWaterTemperature to determine whether the temperature is at the target temperature
        VerifyOrReturnValue(mWaterTemperature >= targetTemperature, false);
    }

    // Must have reached the right temperature
    return true;
}

Status WaterHeaterManagementDelegate::ChangeHeatingIfNecessary()
{
    VerifyOrReturnError(mpWaterHeaterManufacturer != nullptr, Status::InvalidInState);

    HeatingOp heatingOp = HeatingOp::LeaveHeatingUnchanged;

    Status status = DetermineIfChangingHeatingState(heatingOp);

    VerifyOrReturnError(status == Status::Success, status);

    if (heatingOp == HeatingOp::TurnHeatingOn)
    {
        const bool emergencyBoost = IsEmergencyBoostActive();

        status = mpWaterHeaterManufacturer->TurnHeatingOn(emergencyBoost);
        if (status == Status::Success)
        {
            mEmergencyHeatingApplied = emergencyBoost;
        }
    }
    else if (heatingOp == HeatingOp::TurnHeatingOff)
    {
        // If running a boost command with the oneShot parameter and turning heat off, then must have
        // reached the boost command target temperature -> that's the boost command complete.
        Status boostCancelledStatus = Status::Success;

        if (mBoostState == BoostStateEnum::kActive && mBoostOneShot.HasValue() && mBoostOneShot.Value())
        {
            SetBoostState(BoostStateEnum::kInactive);

            DeviceLayer::SystemLayer().CancelTimer(BoostTimerExpiry, this);

            mBoostEmergencyBoost.ClearValue();

            boostCancelledStatus = mpWaterHeaterManufacturer->BoostCommandCancelled();

            CHIP_ERROR err = GenerateBoostEndedEvent();
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(AppServer, "ChangeHeatingIfNecessary: Failed to generate BoostEnded event: %" CHIP_ERROR_FORMAT,
                             err.Format());
            }

            // In Manual mode the heating is governed by the target temperature again once the boost is over, and the boost
            // target being reached says nothing about the target temperature, so decide again before turning the heating off.
            if (boostCancelledStatus == Status::Success && WaterHeaterMode::Instance() != nullptr &&
                WaterHeaterMode::Instance()->GetCurrentMode() == WaterHeaterMode::kModeManual)
            {
                HeatingOp heatingOpAfterBoost = HeatingOp::LeaveHeatingUnchanged;

                if (DetermineIfChangingHeatingState(heatingOpAfterBoost) == Status::Success &&
                    heatingOpAfterBoost != HeatingOp::TurnHeatingOff)
                {
                    return UpdateHeatingSources();
                }
            }
        }

        // Turn the heating off
        status = mpWaterHeaterManufacturer->TurnHeatingOff();

        if (boostCancelledStatus != Status::Success)
        {
            return boostCancelledStatus;
        }
    }
    else
    {
        status = UpdateHeatingSources();
    }

    return status;
}

bool WaterHeaterManagementDelegate::IsEmergencyBoostActive() const
{
    return mBoostState == BoostStateEnum::kActive && mBoostEmergencyBoost.ValueOr(false);
}

Status WaterHeaterManagementDelegate::UpdateHeatingSources()
{
    const bool emergencyBoost = IsEmergencyBoostActive();

    VerifyOrReturnValue(mHeatDemand.Raw() != 0 && mEmergencyHeatingApplied != emergencyBoost, Status::Success);

    Status status = mpWaterHeaterManufacturer->TurnHeatingOn(emergencyBoost);
    if (status == Status::Success)
    {
        mEmergencyHeatingApplied = emergencyBoost;
    }

    return status;
}

Status WaterHeaterManagementDelegate::DetermineIfChangingHeatingState(HeatingOp & heatingOp)
{
    heatingOp = LeaveHeatingUnchanged;

    if (!HasWaterTemperatureReachedTarget())
    {
        VerifyOrReturnError(WaterHeaterMode::Instance() != nullptr, Status::InvalidInState);

        uint8_t mode = WaterHeaterMode::Instance()->GetCurrentMode();

        // The water in the tank is not at the target temperature. See if heating is currently off
        if (mHeatDemand.Raw() == 0)
        {
            // Need to track whether the water temperature has reached the target temperature for the boost
            // command when a oneShot option has been applied.
            if (mBoostState == BoostStateEnum::kActive)
            {
                mBoostTargetTemperatureReached = false;
            }

            // If a boost command is in progress or in manual mode, find a heating source and "turn it on".
            if (mBoostState == BoostStateEnum::kActive || mode == WaterHeaterMode::kModeManual)
            {
                heatingOp = HeatingOp::TurnHeatingOn;
            }
        }
        else if (mBoostState == BoostStateEnum::kInactive && mode == WaterHeaterMode::kModeOff)
        {
            // The water temperature is not at the target temperature but there is no boost command in progress and the mode is Off
            // so need to ensure the heating is turned off.
            ChipLogError(AppServer, "DetermineIfChangingHeatingState turning heating off due to no boost cmd and kModeOff");

            heatingOp = HeatingOp::TurnHeatingOff;
        }
    }
    else if (mHeatDemand.Raw() != 0)
    {
        // The water in the tank has reached the target temperature - need to turn the heating off
        heatingOp = HeatingOp::TurnHeatingOff;

        // If a boost command is in progress, record that the target temperature has been reached.
        mBoostTargetTemperatureReached = (mBoostState == BoostStateEnum::kActive);
    }

    return Status::Success;
}

Status WaterHeaterManagementDelegate::SetWaterHeaterMode(uint8_t modeValue)
{
    VerifyOrReturnError(WaterHeaterMode::Instance() != nullptr, Status::InvalidInState);

    if (!WaterHeaterMode::Instance()->IsSupportedMode(modeValue))
    {
        ChipLogError(AppServer, "SetWaterHeaterMode bad mode");
        return Status::ConstraintError;
    }

    Status status = WaterHeaterMode::Instance()->UpdateCurrentMode(modeValue);
    if (status != Status::Success)
    {
        ChipLogError(AppServer, "SetWaterHeaterMode updateMode failed 0x%02x", to_underlying(status));
        return status;
    }

    WaterHeaterMode::NotifyModeChanged(modeValue);

    return ChangeHeatingIfNecessary();
}
