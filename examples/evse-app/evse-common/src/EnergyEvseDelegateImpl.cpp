/*
 *
 *    Copyright (c) 2023-2024 Project CHIP Authors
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

#include <EnergyEvseDelegateImpl.h>
#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/cluster-objects.h>
#include <app/clusters/energy-evse-server/CodegenIntegration.h>
#include <app/reporting/reporting.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::EnergyEvse;
using namespace chip::app::Clusters::EnergyEvse::Attributes;

using chip::Protocols::InteractionModel::Status;

void EnergyEvseDelegate::SetInstance(Instance * aInstance)
{
    mInstance = aInstance;
    mCluster  = (aInstance != nullptr) ? &aInstance->GetCluster() : nullptr;
}

/**
 * @brief   Called when EVSE cluster receives Disable command
 */
Status EnergyEvseDelegate::Disable()
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::Disable()");

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    const bool faultPresent = GetFaultState() != FaultStateEnum::kNoError;
    /* During a fault the SupplyState is DisabledError, so check the state that will be restored when it clears */
    const SupplyStateEnum effectiveSupplyState = faultPresent ? mSupplyStateBeforeFault : GetSupplyState();
    if (effectiveSupplyState == SupplyStateEnum::kDisabledDiagnostics)
    {
        ChipLogError(AppServer, "EVSE: cannot disable while diagnostics are active");
        return Status::Failure;
    }

    CancelActiveTimers();
    mPendingDemandDirection.reset();

    DataModel::Nullable<uint32_t> disableTime(0);
    /* Persist the zero deadlines explicitly (the attribute setters do not), as a deadline left in storage
     * would re-enable the EVSE on reboot */
    const CHIP_ERROR chargingDeadlineErr    = mCluster->Storage().WriteScalarValue(ChargingEnabledUntil::Id, disableTime);
    const CHIP_ERROR dischargingDeadlineErr = mCluster->Storage().WriteScalarValue(DischargingEnabledUntil::Id, disableTime);
    const bool deadlinesPersisted           = (chargingDeadlineErr == CHIP_NO_ERROR) && (dischargingDeadlineErr == CHIP_NO_ERROR);
    if (!deadlinesPersisted)
    {
        ChipLogError(AppServer,
                     "EVSE: failed to persist disabled deadlines (charging: %" CHIP_ERROR_FORMAT
                     ", discharging: %" CHIP_ERROR_FORMAT ")",
                     chargingDeadlineErr.Format(), dischargingDeadlineErr.Format());
    }

    /* update ChargingEnabledUntil & DischargingEnabledUntil to show 0 */
    LogErrorOnFailure(mCluster->SetChargingEnabledUntil(disableTime));
    LogErrorOnFailure(mCluster->SetDischargingEnabledUntil(disableTime));

    /* update MinimumChargeCurrent & MaximumChargeCurrent to 0 */
    LogErrorOnFailure(mCluster->Storage().WriteScalarValue(MinimumChargeCurrent::Id, int64_t(0)));
    LogErrorOnFailure(mCluster->SetMinimumChargeCurrent(0));

    /* Complete the in-memory shutdown regardless of storage errors, but report a deadline storage failure
     * to the caller because the disable would not survive a reboot */
    mMaximumChargingCurrentLimitFromCommand = 0;
    ComputeMaxChargeCurrentLimit();
    LogErrorOnFailure(mCluster->Storage().WriteScalarValue(MaximumChargeCurrent::Id, mMaximumChargingCurrentLimitFromCommand));

    /* update MaximumDischargeCurrent to 0 */
    mMaximumDischargingCurrentLimitFromCommand = 0;
    ComputeMaxDischargeCurrentLimit();
    LogErrorOnFailure(
        mCluster->Storage().WriteScalarValue(MaximumDischargeCurrent::Id, mMaximumDischargingCurrentLimitFromCommand));

    if (faultPresent)
    {
        // Preserve the requested disabled state until the fault clears.
        mSupplyStateBeforeFault = SupplyStateEnum::kDisabled;

        // A fault pauses a transfer rather than ending it, so the disable ends any transfer the fault paused
        if (mStateBeforeFault == StateEnum::kPluggedInCharging || mStateBeforeFault == StateEnum::kPluggedInDischarging)
        {
            SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped, mStateBeforeFault);
        }
        mStateBeforeFault = StateEnum::kUnknownEnumValue;
        if (mPendingConnectionState.has_value())
        {
            SchedulePendingConnectionRetry();
        }
        return deadlinesPersisted ? Status::Success : Status::Failure;
    }

    const Status status = HandleStateMachineEvent(EVSEStateMachineEvent::DisabledEvent);
    if (mPendingConnectionState.has_value())
    {
        SchedulePendingConnectionRetry();
    }
    return deadlinesPersisted ? status : Status::Failure;
}

/**
 * @brief   Called when EVSE cluster receives EnableCharging command
 *
 * @param chargingEnabledUntil (can be null to indefinite charging)
 * @param minimumChargeCurrent (in mA)
 * @param maximumChargeCurrent (in mA)
 */
Status EnergyEvseDelegate::EnableCharging(const DataModel::Nullable<uint32_t> & chargingEnabledUntil,
                                          const int64_t & minimumChargeCurrent, const int64_t & maximumChargeCurrent)
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::EnableCharging()");

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);
    const Status faultOrDiagnosticStatus = CheckFaultOrDiagnostic();
    if (faultOrDiagnosticStatus != Status::Success)
    {
        return faultOrDiagnosticStatus;
    }

    if (maximumChargeCurrent < kMinimumChargeCurrentLimit)
    {
        ChipLogError(AppServer, "Maximum Current outside limits");
        return Status::ConstraintError;
    }

    if (minimumChargeCurrent < kMinimumChargeCurrentLimit)
    {
        ChipLogError(AppServer, "Minimum Current outside limits");
        return Status::ConstraintError;
    }

    if (minimumChargeCurrent > maximumChargeCurrent)
    {
        ChipLogError(AppServer, "Minium Current > Maximum Current!");
        return Status::ConstraintError;
    }

    if (chargingEnabledUntil.IsNull())
    {
        /* Charging enabled indefinitely */
        ChipLogProgress(AppServer, "Charging enabled indefinitely");
    }
    else
    {
        /* check chargingEnabledUntil is in the future */
        ChipLogProgress(AppServer, "Charging enabled until: %lu", static_cast<long unsigned int>(chargingEnabledUntil.Value()));
    }

    /* If it looks ok, persist the command (the attribute setters do not), so a storage failure fails the command.
     * The deadline is first stored as disabled and written last, so a power loss or failure part way through
     * restores charging as disabled (with its limits cleared) on reboot, rather than pairing the new limits with
     * the previous deadline or vice versa. */
    EvseStorage * provider = &mCluster->Storage();
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(0)),
                               Status::Failure, AppServer, "Failed to persist charging command");
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(MinimumChargeCurrent::Id, minimumChargeCurrent), Status::Failure,
                               AppServer, "Failed to persist charging command minimum current");
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(MaximumChargeCurrent::Id, maximumChargeCurrent), Status::Failure,
                               AppServer, "Failed to persist charging command maximum current");
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(ChargingEnabledUntil::Id, chargingEnabledUntil), Status::Failure,
                               AppServer, "Failed to persist charging command deadline");
    mMaximumChargingCurrentLimitFromCommand = maximumChargeCurrent;

    LogErrorOnFailure(mCluster->SetChargingEnabledUntil(chargingEnabledUntil));
    LogErrorOnFailure(mCluster->SetMinimumChargeCurrent(minimumChargeCurrent));

    return HandleStateMachineEvent(EVSEStateMachineEvent::ChargingEnabledEvent);
}

/**
 * @brief   Called when EVSE cluster receives EnableDischarging command
 *
 * @param dischargingEnabledUntil (can be null to indefinite discharging)
 * @param maximumDischargeCurrent (in mA)
 */
Status EnergyEvseDelegate::EnableDischarging(const DataModel::Nullable<uint32_t> & dischargingEnabledUntil,
                                             const int64_t & maximumDischargeCurrent)
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::EnableDischarging() called.");

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);
    const Status faultOrDiagnosticStatus = CheckFaultOrDiagnostic();
    if (faultOrDiagnosticStatus != Status::Success)
    {
        return faultOrDiagnosticStatus;
    }

    if (maximumDischargeCurrent < kMinimumChargeCurrentLimit)
    {
        ChipLogError(AppServer, "Maximum Discharging Current outside limits - cannot be negative");
        return Status::ConstraintError;
    }

    if (dischargingEnabledUntil.IsNull())
    {
        /* Discharging enabled indefinitely */
        ChipLogProgress(AppServer, "Discharging enabled indefinitely");
    }
    else
    {
        ChipLogProgress(AppServer, "Discharging enabled until: %lu",
                        static_cast<long unsigned int>(dischargingEnabledUntil.Value()));
    }

    /* Persist the command as for EnableCharging: the deadline is first stored as disabled and written last, so a
     * power loss or failure part way through restores discharging as disabled on reboot */
    EvseStorage * provider = &mCluster->Storage();
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(0)),
                               Status::Failure, AppServer, "Failed to persist discharging command");
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(MaximumDischargeCurrent::Id, maximumDischargeCurrent), Status::Failure,
                               AppServer, "Failed to persist discharging command maximum current");
    ReturnValueAndLogOnFailure(provider->WriteScalarValue(DischargingEnabledUntil::Id, dischargingEnabledUntil), Status::Failure,
                               AppServer, "Failed to persist discharging command deadline");
    mMaximumDischargingCurrentLimitFromCommand = maximumDischargeCurrent;

    LogErrorOnFailure(mCluster->SetDischargingEnabledUntil(dischargingEnabledUntil));

    return HandleStateMachineEvent(EVSEStateMachineEvent::DischargingEnabledEvent);
}

/**
 * @brief    Helper function to get the earliest time from two Nullable<uint32_t> values
 *
 * If either time is null, it returns the other time. If both are non-null, it returns the earlier one.
 */
static DataModel::Nullable<uint32_t> GetEarliestTime(const DataModel::Nullable<uint32_t> & time1,
                                                     const DataModel::Nullable<uint32_t> & time2)
{
    if (time1.IsNull())
        return time2;
    if (time2.IsNull())
        return time1;
    return (time1.Value() < time2.Value()) ? time1 : time2;
}

/**
 * @brief    Helper function to check if a time value has expired
 *
 * @param timeValue The Nullable<uint32_t> time value to check
 * @param currentTime The current time in seconds since epoch
 * @return true if the time has expired, false otherwise
 */
static bool IsTimeExpired(const DataModel::Nullable<uint32_t> & timeValue, uint32_t currentTime)
{
    return !timeValue.IsNull() && (timeValue.Value() <= currentTime);
}
bool EnergyEvseDelegate::DeadlineNeedsClock(const DataModel::Nullable<uint32_t> & enabledUntil)
{
    return !enabledUntil.IsNull() && enabledUntil.Value() != 0;
}

EnergyEvseDelegate::DeadlineValidity EnergyEvseDelegate::EvaluateEnabledUntil(const DataModel::Nullable<uint32_t> & enabledUntil,
                                                                              std::optional<uint32_t> matterEpochSeconds)
{
    if (enabledUntil.IsNull())
    {
        return DeadlineValidity::kValid;
    }
    if (enabledUntil.Value() == 0)
    {
        return DeadlineValidity::kExpired;
    }
    if (!matterEpochSeconds.has_value())
    {
        return DeadlineValidity::kIndeterminate;
    }
    return (enabledUntil.Value() > *matterEpochSeconds) ? DeadlineValidity::kValid : DeadlineValidity::kExpired;
}

/**
 * @brief    Helper function to handle timer expiration when in enabled state
 *
 * @param matterEpochSeconds Current time in Matter epoch seconds
 * This function is called when the EVSE is in an enabled state
 * (either charging or discharging) and the timer expires.
 * It checks if the charging or discharging enabled times have expired
 * and updates the EVSE state accordingly.
 * If both charging and discharging have expired or are Zero, it disables the EVSE.
 * If only one has expired, it updates the state to the other enabled state.
 * If both are still valid, it does nothing.
 *
 * @return Status::Failure if the supply state could not be updated, so the caller can fail safe by disabling
 */
Status EnergyEvseDelegate::HandleEnabledStateExpiration(uint32_t matterEpochSeconds)
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    bool chargingExpired    = IsTimeExpired(GetChargingEnabledUntil(), matterEpochSeconds);
    bool dischargingExpired = IsTimeExpired(GetDischargingEnabledUntil(), matterEpochSeconds);

    if (chargingExpired && dischargingExpired)
    {
        // If both charging and discharging have expired, disable the EVSE
        return Disable();
    }

    const DataModel::Nullable<uint32_t> disableTime(0);
    if (chargingExpired)
    {
        // set to zero to indicate disabled (a failed write leaves an expired deadline, which also restores as disabled)
        LogErrorOnFailure(mCluster->Storage().WriteScalarValue(ChargingEnabledUntil::Id, disableTime));
        LogErrorOnFailure(mCluster->SetChargingEnabledUntil(disableTime));

        // update MinimumChargeCurrent & MaximumChargeCurrent to 0
        LogErrorOnFailure(mCluster->Storage().WriteScalarValue(MinimumChargeCurrent::Id, int64_t(0)));
        LogErrorOnFailure(mCluster->SetMinimumChargeCurrent(0));

        mMaximumChargingCurrentLimitFromCommand = 0;
        ComputeMaxChargeCurrentLimitWithClock(matterEpochSeconds);
        LogErrorOnFailure(mCluster->Storage().WriteScalarValue(MaximumChargeCurrent::Id, mMaximumChargingCurrentLimitFromCommand));

        // Change to discharging-only as discharging is still enabled
        ReturnValueAndLogOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kDischargingEnabled), Status::Failure, AppServer,
                                   "Failed to update SupplyState after charging expired");

        // Stop an active charging transfer (a discharging transfer is still allowed)
        if (GetState() == StateEnum::kPluggedInCharging)
        {
            SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped);
            const Status status = SetStateFromHardwareState(mHwState);
            VerifyOrReturnValue(status == Status::Success, status);
        }
    }

    if (dischargingExpired)
    {
        // set to zero to indicate disabled (a failed write leaves an expired deadline, which also restores as disabled)
        LogErrorOnFailure(mCluster->Storage().WriteScalarValue(DischargingEnabledUntil::Id, disableTime));
        LogErrorOnFailure(mCluster->SetDischargingEnabledUntil(disableTime));

        // update MaximumDischargeCurrent to 0
        mMaximumDischargingCurrentLimitFromCommand = 0;
        ComputeMaxDischargeCurrentLimitWithClock(matterEpochSeconds);
        LogErrorOnFailure(
            mCluster->Storage().WriteScalarValue(MaximumDischargeCurrent::Id, mMaximumDischargingCurrentLimitFromCommand));

        // Change to charging-only as charging is still enabled
        ReturnValueAndLogOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kChargingEnabled), Status::Failure, AppServer,
                                   "Failed to update SupplyState after discharging expired");

        // Stop an active discharging transfer. If the EV is still demanding, start charging as for any new
        // demand when ChargingEnabled (as HandleFaultCleared does); this is not a DEM PowerAdjustment switch,
        // so both events are reported. TODO: whether charging starts here should depend on the EVSE Mode.
        if (GetState() == StateEnum::kPluggedInDischarging)
        {
            SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped);
            if (mHwState != StateEnum::kPluggedInDemand)
            {
                return SetStateFromHardwareState(mHwState);
            }

            ComputeMaxChargeCurrentLimitWithClock(matterEpochSeconds);
            const Status status = SetStateFromHardwareState(StateEnum::kPluggedInCharging);
            VerifyOrReturnValue(status == Status::Success, status);
            SendEnergyTransferStartedEvent();
        }
    }

    return Status::Success;
}

/**
 * @brief    Routine to help schedule a timer callback to check if the EVSE should go disabled
 *
 * If the clock is sync'd we can work out when to call back to check when to disable the EVSE
 * automatically. If the clock isn't sync'd the we just set a timer to check once every 30s.
 *
 * We first check the SupplyState to check if it is EnabledCharging or EnabledDischarging
 * Then if the EnabledCharging/DischargingUntil is not Null, then we compute a delay to come
 * back and check.
 */
Status EnergyEvseDelegate::ScheduleCheckOnEnabledTimeout()
{
    return ScheduleCheckOnEnabledTimeoutInternal(std::nullopt, nullptr, nullptr);
}

Status EnergyEvseDelegate::ScheduleCheckOnEnabledTimeoutInternal(std::optional<uint32_t> observedTime,
                                                                 DeadlineValidity * outChargingValidity,
                                                                 DeadlineValidity * outDischargingValidity)
{
    auto setValidities = [outChargingValidity, outDischargingValidity](DeadlineValidity charging, DeadlineValidity discharging) {
        if (outChargingValidity != nullptr)
        {
            *outChargingValidity = charging;
        }
        if (outDischargingValidity != nullptr)
        {
            *outDischargingValidity = discharging;
        }
    };

    // Determine the relevant timeout based on current supply state
    DataModel::Nullable<uint32_t> enabledUntilTime;
    SupplyStateEnum currentSupplyState = GetSupplyState();
    switch (currentSupplyState)
    {
    case SupplyStateEnum::kChargingEnabled:
        enabledUntilTime = GetChargingEnabledUntil();
        break;
    case SupplyStateEnum::kDischargingEnabled:
        enabledUntilTime = GetDischargingEnabledUntil();
        break;
    case SupplyStateEnum::kEnabled:
        // For enabled state, use the earliest of charging or discharging timeout
        enabledUntilTime = GetEarliestTime(GetChargingEnabledUntil(), GetDischargingEnabledUntil());
        break;
    default:
        // In all other states the EVSE is disabled, no deadline timer needed
        if (mPendingConnectionState.has_value())
        {
            SchedulePendingConnectionRetry();
        }
        else
        {
            mTimerDelegate.CancelTimer(&mEnableDeadlineTimerContext);
        }
        setValidities(DeadlineValidity::kExpired, DeadlineValidity::kExpired);
        return Status::Success;
    }

    // Use one clock observation for both limit calculations and deadline scheduling so they never disagree.
    std::optional<uint32_t> matterEpochSeconds = observedTime;
    CHIP_ERROR clockErr                        = CHIP_NO_ERROR;
    if (!enabledUntilTime.IsNull() && !matterEpochSeconds.has_value())
    {
        uint32_t currentEpochSeconds = 0;
        clockErr                     = System::Clock::GetClock_MatterEpochS(currentEpochSeconds);
        if (clockErr == CHIP_NO_ERROR)
        {
            matterEpochSeconds = currentEpochSeconds;
        }
    }

    const DeadlineValidity chargingValidity    = ComputeMaxChargeCurrentLimitWithClock(matterEpochSeconds);
    const DeadlineValidity dischargingValidity = ComputeMaxDischargeCurrentLimitWithClock(matterEpochSeconds);
    setValidities(chargingValidity, dischargingValidity);

    if (enabledUntilTime.IsNull())
    {
        ChipLogDetail(AppServer, "EVSE is enabled indefinitely, no timer needed");
        if (mPendingConnectionState.has_value())
        {
            SchedulePendingConnectionRetry();
        }
        else
        {
            mTimerDelegate.CancelTimer(&mEnableDeadlineTimerContext);
        }
        return Status::Success;
    }

    if (!matterEpochSeconds.has_value())
    {
        if (clockErr != CHIP_ERROR_REAL_TIME_NOT_SYNCED)
        {
            ChipLogError(AppServer, "EVSE: unable to validate enable deadline: %" CHIP_ERROR_FORMAT, clockErr.Format());
        }
        // Preserve the command with zero effective current until time can be validated.
        VerifyOrReturnValue(ScheduleClockRevalidation() == Status::Success, Status::Failure,
                            ChipLogError(AppServer, "Failed to start EVSE check timer"));
        return Status::Success;
    }

    if (enabledUntilTime.Value() > *matterEpochSeconds)
    {
        // Timer hasn't expired yet - schedule future check
        uint32_t delta = enabledUntilTime.Value() - *matterEpochSeconds;
        if (mPendingConnectionState.has_value())
        {
            delta = std::min(delta, static_cast<uint32_t>(kPeriodicCheckIntervalRealTimeClockNotSynced_sec));
        }
        ChipLogDetail(AppServer, "Setting EVSE Enable check timer for %lu seconds", static_cast<unsigned long>(delta));
        VerifyOrReturnValue(StartEnableDeadlineTimer(System::Clock::Seconds32(delta)) == Status::Success, Status::Failure,
                            ChipLogError(AppServer, "Failed to start EVSE check timer"));
        return Status::Success;
    }

    // Time has expired - handle expiration based on current state
    ChipLogDetail(AppServer, "EVSE enable time expired, processing expiration");

    // Re-check supply state as it may have changed
    SupplyStateEnum currentState = GetSupplyState();
    if (currentState == SupplyStateEnum::kChargingEnabled || currentState == SupplyStateEnum::kDischargingEnabled)
    {
        setValidities(DeadlineValidity::kExpired, DeadlineValidity::kExpired);
        return Disable();
    }

    if (currentState == SupplyStateEnum::kEnabled)
    {
        // On failure the SupplyState is still kEnabled, so return rather than recursing on the same expired deadline
        const Status status = HandleEnabledStateExpiration(*matterEpochSeconds);
        VerifyOrReturnValue(status == Status::Success, status);

        // Call ourselves again now that one of our 2 timers has expired
        // The other timer expiry may need to be scheduled now
        return ScheduleCheckOnEnabledTimeoutInternal(matterEpochSeconds, outChargingValidity, outDischargingValidity);
    }

    return Status::Success;
}

/* An enable with a deadline must not outlive its deadline, so if the check cannot be scheduled fail safe by disabling */
Status EnergyEvseDelegate::ScheduleDeadlineCheckOrDisable()
{
    return ScheduleDeadlineCheckOrDisableInternal(nullptr, nullptr);
}

Status EnergyEvseDelegate::ScheduleDeadlineCheckOrDisableInternal(DeadlineValidity * outChargingValidity,
                                                                  DeadlineValidity * outDischargingValidity)
{
    if (ScheduleCheckOnEnabledTimeoutInternal(std::nullopt, outChargingValidity, outDischargingValidity) == Status::Success)
    {
        return Status::Success;
    }

    ChipLogError(AppServer, "EVSE: unable to schedule enable deadline check, disabling");
    Disable();
    if (outChargingValidity != nullptr)
    {
        *outChargingValidity = DeadlineValidity::kExpired;
    }
    if (outDischargingValidity != nullptr)
    {
        *outDischargingValidity = DeadlineValidity::kExpired;
    }
    return Status::Failure;
}

void EnergyEvseDelegate::CancelActiveTimers()
{
    mTimerDelegate.CancelTimer(&mEnableDeadlineTimerContext);
}

Status EnergyEvseDelegate::StartEnableDeadlineTimer(System::Clock::Timeout timeout)
{
    mTimerDelegate.CancelTimer(&mEnableDeadlineTimerContext);
    ReturnValueAndLogOnFailure(mTimerDelegate.StartTimer(&mEnableDeadlineTimerContext, timeout), Status::Failure, AppServer,
                               "Failed to start EVSE check timer");
    mEnableDeadlineTimerDue = mTimerDelegate.GetCurrentMonotonicTimestamp() + timeout;
    return Status::Success;
}

Status EnergyEvseDelegate::ScheduleClockRevalidation()
{
    const auto supplyState = GetSupplyState();
    if (supplyState != SupplyStateEnum::kChargingEnabled && supplyState != SupplyStateEnum::kDischargingEnabled &&
        supplyState != SupplyStateEnum::kEnabled)
    {
        return Status::Success;
    }

    const auto interval = System::Clock::Seconds32(kPeriodicCheckIntervalRealTimeClockNotSynced_sec);
    if (mTimerDelegate.IsTimerActive(&mEnableDeadlineTimerContext) &&
        mEnableDeadlineTimerDue <= mTimerDelegate.GetCurrentMonotonicTimestamp() + interval)
    {
        return Status::Success;
    }
    return StartEnableDeadlineTimer(interval);
}

Status EnergyEvseDelegate::ScheduleClockRevalidationOrDisable()
{
    const Status status = ScheduleClockRevalidation();
    if (status != Status::Success)
    {
        // An enable with a finite deadline must not remain active after StartEnableDeadlineTimer cancelled its timer.
        ChipLogError(AppServer, "EVSE: unable to schedule clock revalidation, disabling");
        Disable();
    }
    return status;
}

void EnergyEvseDelegate::SchedulePendingConnectionRetry()
{
    const auto interval = System::Clock::Seconds32(kPeriodicCheckIntervalRealTimeClockNotSynced_sec);
    if (mTimerDelegate.IsTimerActive(&mEnableDeadlineTimerContext) &&
        mEnableDeadlineTimerDue <= mTimerDelegate.GetCurrentMonotonicTimestamp() + interval)
    {
        return;
    }
    if (StartEnableDeadlineTimer(interval) != Status::Success)
    {
        const auto supplyState = GetSupplyState();
        if (supplyState == SupplyStateEnum::kChargingEnabled || supplyState == SupplyStateEnum::kDischargingEnabled ||
            supplyState == SupplyStateEnum::kEnabled)
        {
            ChipLogError(AppServer, "EVSE: unable to schedule deferred connection retry while enabled, disabling");
            Disable();
        }
    }
}

void EnergyEvseDelegate::EnableDeadlineTimerContext::TimerFired()
{
    if (mDelegate.mPendingConnectionState.has_value())
    {
        const StateEnum pendingConnection = *mDelegate.mPendingConnectionState;
        if (mDelegate.HwSetState(pendingConnection) != Status::Success)
        {
            ChipLogError(AppServer, "EVSE: unable to complete deferred EV connection");
            if (mDelegate.ScheduleDeadlineCheckOrDisable() != Status::Success)
            {
                ChipLogError(AppServer, "EVSE: unable to process enable deadline");
            }
        }
        return;
    }

    const auto pendingDirection = mDelegate.mPendingDemandDirection;
    Status status;
    if (mDelegate.GetState() == StateEnum::kPluggedInDemand && pendingDirection.has_value())
    {
        status = mDelegate.HandleEVDemandEvent(*pendingDirection);
    }
    else
    {
        status = mDelegate.ScheduleDeadlineCheckOrDisable();
    }
    if (status != Status::Success)
    {
        ChipLogError(AppServer, "EVSE: unable to process enable deadline");
    }
}

/**
 * @brief    Called when EVSE cluster receives StartDiagnostics command
 *
 *  NOTE: Application code needs to call HwDiagnosticsComplete
 *  once diagnostics have been completed.
 */
Status EnergyEvseDelegate::StartDiagnostics()
{
    /* For EVSE manufacturers to customize */
    ChipLogProgress(AppServer, "EnergyEvseDelegate::StartDiagnostics()");

    if (GetSupplyState() != SupplyStateEnum::kDisabled)
    {
        ChipLogError(AppServer, "EVSE: cannot be put into diagnostics mode if it is not Disabled!");
        return Status::Failure;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    // Update the SupplyState - this will automatically callback the Application StateChanged callback
    LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kDisabledDiagnostics));

    return Status::Success;
}

/**
 * @brief    Called when EVSE cluster receives SetTargets command
 */
Status EnergyEvseDelegate::SetTargets(
    const DataModel::DecodableList<Structs::ChargingTargetScheduleStruct::DecodableType> & chargingTargetSchedules)
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::SetTargets()");

    EvseTargetsDelegate * targets = GetEvseTargetsDelegate();
    VerifyOrReturnError(targets != nullptr, Status::Failure);

    CHIP_ERROR err = targets->SetTargets(chargingTargetSchedules);
    if (err == CHIP_ERROR_NO_MEMORY)
    {
        return Status::ResourceExhausted;
    }
    VerifyOrReturnError(err == CHIP_NO_ERROR, StatusIB(err).mStatus);

    /* The Application needs to be told that the Targets have been updated
     * so it can potentially re-optimize the charging start time etc
     */
    NotifyApplicationChargingPreferencesChange();

    return Status::Success;
}

Status EnergyEvseDelegate::LoadTargets()
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::LoadTargets()");

    EvseTargetsDelegate * targets = GetEvseTargetsDelegate();
    VerifyOrReturnError(targets != nullptr, StatusIB(CHIP_ERROR_UNINITIALIZED).mStatus);

    CHIP_ERROR err = targets->LoadTargets();
    VerifyOrReturnError(err == CHIP_NO_ERROR, StatusIB(err).mStatus);

    return Status::Success;
}

Status EnergyEvseDelegate::GetTargets(DataModel::List<const Structs::ChargingTargetScheduleStruct::Type> & chargingTargetSchedules)
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::GetTargets()");

    EvseTargetsDelegate * targets = GetEvseTargetsDelegate();
    VerifyOrReturnError(targets != nullptr, StatusIB(CHIP_ERROR_UNINITIALIZED).mStatus);

    chargingTargetSchedules = targets->GetTargets();

    return Status::Success;
}

/**
 * @brief    Called when EVSE cluster receives ClearTargets command
 */
Status EnergyEvseDelegate::ClearTargets()
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::ClearTargets()");

    CHIP_ERROR err;

    EvseTargetsDelegate * targets = GetEvseTargetsDelegate();
    if (targets == nullptr)
    {
        return StatusIB(CHIP_ERROR_UNINITIALIZED).mStatus;
    }

    err = targets->ClearTargets();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Failed to clear Evse targets: %" CHIP_ERROR_FORMAT, err.Format());
        return Status::Failure;
    }

    /* The Application needs to be told that the Targets have been deleted
     * so it can potentially re-optimize the charging start time etc
     */
    NotifyApplicationChargingPreferencesChange();

    return Status::Success;
}

/* ---------------------------------------------------------------------------
 *  EVSE Hardware interface below
 */

/**
 * @brief    Called by EVSE Hardware to register a callback handler mechanism
 *
 *           This is normally called at start-up.
 *
 * @param    EVSECallbackFunct - function pointer to call
 * @param    intptr_t          - optional context to provide back to callback handler
 */
Status EnergyEvseDelegate::HwRegisterEvseCallbackHandler(EVSECallbackFunc handler, intptr_t arg)
{
    if (mCallbacks.handler != nullptr)
    {
        ChipLogError(AppServer, "Callback handler already initialized");
        return Status::Failure;
    }
    mCallbacks.handler = handler;
    mCallbacks.arg     = arg;

    return Status::Success;
}

/**
 * @brief    Called by EVSE Hardware to notify the delegate of the maximum
 *           current limit supported by the hardware (for charging).
 *
 *           This is normally called at start-up.
 *
 * @param    currentmA - Maximum current limit supported by the hardware
 */
Status EnergyEvseDelegate::HwSetMaxHardwareChargeCurrentLimit(int64_t currentmA)
{
    if (currentmA < kMinimumChargeCurrentLimit)
    {
        return Status::ConstraintError;
    }

    /* there is no attribute to store this so store in private variable */
    mMaxHardwareChargeCurrentLimit = currentmA;

    return ComputeMaxChargeCurrentLimit();
}

/**
 * @brief    Called by EVSE Hardware to notify the delegate of the maximum
 *           current limit supported by the hardware (for discharging).
 *
 *           This is normally called at start-up.
 *
 * @param    currentmA - Maximum current limit supported by the hardware for discharging
 */
Status EnergyEvseDelegate::HwSetMaxHardwareDischargeCurrentLimit(int64_t currentmA)
{
    if (currentmA < kMinimumChargeCurrentLimit)
    {
        return Status::ConstraintError;
    }

    /* there is no attribute to store this so store in private variable */
    mMaxHardwareDischargeCurrentLimit = currentmA;

    return ComputeMaxDischargeCurrentLimit();
}

/**
 * @brief    Called by EVSE Hardware to notify the delegate of the nominal
 *           mains voltage (in mV)
 *
 *           This is normally called at start-up.
 *
 * @param   voltage_mV - nominal mains voltage
 */
Status EnergyEvseDelegate::HwSetNominalMainsVoltage(int64_t voltage_mV)
{
    if (voltage_mV < kMinimumMainsVoltage_mV)
    {
        ChipLogError(AppServer, "Mains voltage looks too low - check value is in mV");
        return Status::ConstraintError;
    }

    mNominalMainsVoltage = voltage_mV;

    return Status::Success;
}

/**
 * @brief    Called by EVSE Hardware to notify the delegate of maximum electrician
 *           set current limit.
 *
 *           This is normally called at start-up when reading from DIP-switch
 *           settings.
 *
 * @param    currentmA - Maximum current limit specified by electrician
 */
Status EnergyEvseDelegate::HwSetCircuitCapacity(int64_t currentmA)
{
    if (currentmA < kMinimumChargeCurrentLimit)
    {
        return Status::ConstraintError;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    CHIP_ERROR err = mCluster->SetCircuitCapacity(currentmA);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Failed to set CircuitCapacity: %" CHIP_ERROR_FORMAT, err.Format());
        return Status::Failure;
    }

    if (mUserMaximumChargeCurrentNeedsInitialization)
    {
        err = InitializeUserMaximumChargeCurrent();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(AppServer, "Failed to initialize UserMaximumChargeCurrent: %" CHIP_ERROR_FORMAT, err.Format());
            return Status::Failure;
        }
    }

    // CircuitCapacity limits both directions
    ComputeMaxDischargeCurrentLimit();
    return ComputeMaxChargeCurrentLimit();
}

CHIP_ERROR EnergyEvseDelegate::InitializeUserMaximumChargeCurrent()
{
    VerifyOrReturnError(mCluster != nullptr, CHIP_ERROR_INCORRECT_STATE);

    /* CircuitCapacity is 0 until reported (HwSetCircuitCapacity rejects lower values than the minimum charge
     * current), so until then the default is left pending for HwSetCircuitCapacity to apply */
    const int64_t circuitCapacity = mCluster->GetCircuitCapacity();
    if (circuitCapacity == 0)
    {
        mUserMaximumChargeCurrentNeedsInitialization = true;
        return CHIP_NO_ERROR;
    }

    ChipLogProgress(AppServer, "EVSE: defaulting UserMaximumChargeCurrent to CircuitCapacity %ld mA",
                    static_cast<long>(circuitCapacity));
    ReturnErrorOnFailure(mCluster->SetUserMaximumChargeCurrent(circuitCapacity));
    mUserMaximumChargeCurrentNeedsInitialization = false;
    return CHIP_NO_ERROR;
}

/**
 * @brief    Called by EVSE Hardware to notify the delegate of the cable assembly
 *           current limit.
 *
 *           This is normally called when the EV is plugged into the EVSE and the
 *           PP voltage is measured by the EVSE. A pull-up resistor in the cable
 *           causes a voltage drop. Different current limits can be indicated
 *           using different resistors, which results in different voltages
 *           measured by the EVSE.
 *
 * @param    currentmA - Maximum current limit detected from Cable assembly
 */
Status EnergyEvseDelegate::HwSetCableAssemblyLimit(int64_t currentmA)
{
    if (currentmA < kMinimumChargeCurrentLimit)
    {
        return Status::ConstraintError;
    }

    /* there is no attribute to store this so store in private variable */
    mCableAssemblyCurrentLimit = currentmA;

    // The cable limits both directions
    ComputeMaxDischargeCurrentLimit();
    return ComputeMaxChargeCurrentLimit();
}

/**
 * @brief    Called by EVSE Hardware to indicate if EV is detected
 *
 * The only allowed states that the EVSE hardware can tell us about are:
 *  kNotPluggedIn
 *  kPluggedInNoDemand
 *  kPluggedInDemand
 *
 * The actual overall state is more complex and includes faults,
 * enable & disable charging or discharging etc.
 *
 * @param    StateEnum - the state of the EV being plugged in and asking for demand etc
 */
Status EnergyEvseDelegate::HwSetState(StateEnum newState)
{
    switch (newState)
    {
    case StateEnum::kNotPluggedIn:
        switch (mHwState)
        {
        case StateEnum::kNotPluggedIn:
            if (mPendingConnectionState.has_value())
            {
                mPendingConnectionState.reset();
                ScheduleDeadlineCheckOrDisable();
            }
            break;
        case StateEnum::kPluggedInNoDemand:
        case StateEnum::kPluggedInDemand:
            /* EVSE has been unplugged now */
            mPendingConnectionState.reset();
            mHwState = newState;
            HandleStateMachineEvent(EVSEStateMachineEvent::EVNotDetectedEvent);
            break;

        default:
            // invalid value for mHwState
            ChipLogError(AppServer, "HwSetState newstate(kNotPluggedIn) - Invalid value for mHwState");
            mHwState = newState; // set it to the new state anyway
            break;
        }
        break;

    case StateEnum::kPluggedInNoDemand:
        switch (mHwState)
        {
        case StateEnum::kNotPluggedIn: {
            /* EV was unplugged, now is plugged in */
            const bool hadPendingConnection = mPendingConnectionState.has_value();
            mPendingConnectionState.reset();
            mHwState            = newState;
            const Status status = HandleStateMachineEvent(EVSEStateMachineEvent::EVPluggedInEvent);
            if (status != Status::Success)
            {
                mHwState                = StateEnum::kNotPluggedIn;
                mPendingConnectionState = newState;
                SchedulePendingConnectionRetry();
                return status;
            }
            if (hadPendingConnection)
            {
                ScheduleDeadlineCheckOrDisable();
            }
            break;
        }
        case StateEnum::kPluggedInNoDemand:
            // No change
            break;
        case StateEnum::kPluggedInDemand:
            /* EV was plugged in and wanted demand, now doesn't want demand */
            mHwState = newState;
            HandleStateMachineEvent(EVSEStateMachineEvent::EVNoDemandEvent);
            break;
        default:
            // invalid value for mHwState
            ChipLogError(AppServer, "HwSetState newstate(kPluggedInNoDemand) - Invalid value for mHwState");
            mHwState = newState; // set it to the new state anyway
            break;
        }
        break;
    case StateEnum::kPluggedInDemand:
        switch (mHwState)
        {
        case StateEnum::kNotPluggedIn: {
            /* EV was unplugged, now is plugged in and wants demand */
            mPendingConnectionState.reset();
            mHwState            = newState;
            const Status status = HandleStateMachineEvent(EVSEStateMachineEvent::EVPluggedInEvent);
            if (status != Status::Success)
            {
                mHwState                = StateEnum::kNotPluggedIn;
                mPendingConnectionState = newState;
                SchedulePendingConnectionRetry();
                return status;
            }
            return HandleStateMachineEvent(EVSEStateMachineEvent::EVDemandEvent);
        }
        case StateEnum::kPluggedInNoDemand:
            /* EV was plugged in and didn't want demand, now does want demand */
            mHwState = newState;
            HandleStateMachineEvent(EVSEStateMachineEvent::EVDemandEvent);
            break;
        case StateEnum::kPluggedInDemand:
            // No change
            break;
        default:
            // invalid value for mHwState
            ChipLogError(AppServer, "HwSetState newstate(kPluggedInDemand) - Invalid value for mHwState");
            mHwState = newState; // set it to the new state anyway
            break;
        }
        break;

    default:
        /* All other states should be managed by the Delegate */
        ChipLogError(AppServer, "HwSetState received invalid enum from caller");
        return Status::Failure;
    }

    return Status::Success;
}

/**
 * @brief    Called by EVSE Hardware to indicate a fault
 *
 * @param    FaultStateEnum - the fault condition detected
 */
Status EnergyEvseDelegate::HwSetFault(FaultStateEnum newFaultState)
{
    ChipLogProgress(AppServer, "EnergyEvseDelegate::Fault()");

    if (GetFaultState() == newFaultState)
    {
        ChipLogError(AppServer, "No change in fault state, ignoring call");
        return Status::Failure;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    if (EnsureKnownEnumValue(newFaultState) == FaultStateEnum::kUnknownEnumValue)
    {
        ChipLogError(AppServer, "EVSE: invalid FaultState %u", static_cast<unsigned>(newFaultState));
        return Status::ConstraintError;
    }

    /** Before we do anything we log the fault
     * any change in FaultState reports previous fault and new fault
     * and the state prior to the fault being raised */
    SendFaultEvent(newFaultState);

    /* Update FaultState before notifying the state machine. */
    const CHIP_ERROR err = mCluster->SetFaultState(newFaultState);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "EVSE: failed to update FaultState: %" CHIP_ERROR_FORMAT, err.Format());
        return Status::Failure;
    }

    if (newFaultState == FaultStateEnum::kNoError)
    {
        /* Fault has been cleared */
        return HandleStateMachineEvent(EVSEStateMachineEvent::FaultCleared);
    }

    /* a new Fault has been raised */
    return HandleStateMachineEvent(EVSEStateMachineEvent::FaultRaised);
}

/**
 * @brief    Called by EVSE Hardware to Send a RFID event
 *
 * @param    ByteSpan RFID tag value (max 10 octets)
 */
Status EnergyEvseDelegate::HwSetRFID(ByteSpan uid)
{
    Events::Rfid::Type event{ .uid = uid };
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);
    ReturnValueOnFailure(mCluster->LogRfidEvent(event), Status::Failure);

    return Status::Success;
}

/**
 * @brief    Called by EVSE Hardware to share the VehicleID
 *
 * This routine will make a copy of the string so the callee doesn't
 * have to hold onto it forever.
 *
 * @param    CharSpan containing up to 32 chars.
 */
Status EnergyEvseDelegate::HwSetVehicleID(const CharSpan & newValue)
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    DataModel::Nullable<CharSpan> currentVehicleID = mCluster->GetVehicleID();

    if ((!currentVehicleID.IsNull() && newValue.data_equal(currentVehicleID.Value())) ||
        (currentVehicleID.IsNull() && newValue.empty()))
    {
        // No change in VehicleID, nothing to do
        return Status::Success;
    }

    if (newValue.size() > kMaxVehicleIDBufSize)
    {
        ChipLogError(AppServer, "HwSetVehicleID - input too long. Max size = %d", kMaxVehicleIDBufSize);
        return Status::Failure;
    }

    // If the input is empty, treat it as a request to clear the vehicle ID
    if (newValue.empty())
    {
        LogErrorOnFailure(mCluster->SetVehicleID(DataModel::NullNullable));
        ChipLogDetail(AppServer, "VehicleID cleared");
        return Status::Success;
    }

    memcpy(mVehicleIDBuf, newValue.data(), newValue.size());
    DataModel::Nullable<CharSpan> vehicleID = MakeNullable(CharSpan(mVehicleIDBuf, newValue.size()));
    LogErrorOnFailure(mCluster->SetVehicleID(vehicleID));

    ChipLogDetail(AppServer, "VehicleID updated %s", NullTerminated(vehicleID.Value()).c_str());

    return Status::Success;
}

/**
 * @brief Allows the caller to get a copy of the VehicleID into its own
 *        MutableCharSpan avoiding potential use-after-free if vehicleID
 *        was to change in the background
 */
CHIP_ERROR EnergyEvseDelegate::HwGetVehicleID(DataModel::Nullable<MutableCharSpan> & outValue)
{
    VerifyOrReturnError(mCluster != nullptr, CHIP_ERROR_INCORRECT_STATE);

    DataModel::Nullable<CharSpan> vehicleID = mCluster->GetVehicleID();

    if (vehicleID.IsNull())
    {
        outValue.SetNull();
        return CHIP_NO_ERROR;
    }

    if (outValue.IsNull())
    {
        // Defensive: outValue must be non-null to copy into it
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    return CopyCharSpanToMutableCharSpan(vehicleID.Value(), outValue.Value());
}

/**
 * @brief Called by EVSE Hardware to indicate that it has finished its diagnostics test
 */
Status EnergyEvseDelegate::HwDiagnosticsComplete()
{
    if (GetSupplyState() != SupplyStateEnum::kDisabledDiagnostics)
    {
        ChipLogError(AppServer, "Incorrect state to be completing diagnostics");
        return Status::Failure;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    /* Restore the SupplyState to Disabled (per spec) - client will need to
     * re-enable charging or discharging to get out of this state */
    LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kDisabled));

    return Status::Success;
}
/* ---------------------------------------------------------------------------
 * Functions below are private helper functions internal to the delegate
 */

/**
 * @brief   Main EVSE state machine
 *
 * This routine handles state transition events to determine behaviour
 *
 *
 */
Status EnergyEvseDelegate::HandleStateMachineEvent(EVSEStateMachineEvent event)
{
    switch (event)
    {
    case EVSEStateMachineEvent::EVPluggedInEvent:
        ChipLogDetail(AppServer, "EVSE: EV PluggedIn event");
        return HandleEVPluggedInEvent();
        break;
    case EVSEStateMachineEvent::EVNotDetectedEvent:
        ChipLogDetail(AppServer, "EVSE: EV NotDetected event");
        return HandleEVNotDetectedEvent();
        break;
    case EVSEStateMachineEvent::EVNoDemandEvent:
        ChipLogDetail(AppServer, "EVSE: EV NoDemand event");
        return HandleEVNoDemandEvent();
        break;
    case EVSEStateMachineEvent::EVDemandEvent:
        ChipLogDetail(AppServer, "EVSE: EV Demand event");
        return HandleEVDemandEvent();
        break;
    case EVSEStateMachineEvent::ChargingEnabledEvent:
        ChipLogDetail(AppServer, "EVSE: ChargingEnabled event");
        return HandleChargingEnabledEvent();
        break;
    case EVSEStateMachineEvent::DischargingEnabledEvent:
        ChipLogDetail(AppServer, "EVSE: DischargingEnabled event");
        return HandleDischargingEnabledEvent();
        break;
    case EVSEStateMachineEvent::DisabledEvent:
        ChipLogDetail(AppServer, "EVSE: Disabled event");
        return HandleDisabledEvent();
        break;
    case EVSEStateMachineEvent::FaultRaised:
        ChipLogDetail(AppServer, "EVSE: FaultRaised event");
        return HandleFaultRaised();
        break;
    case EVSEStateMachineEvent::FaultCleared:
        ChipLogDetail(AppServer, "EVSE: FaultCleared event");
        return HandleFaultCleared();
        break;
    default:
        return Status::Failure;
    }
    return Status::Success;
}

Status EnergyEvseDelegate::HandleEVPluggedInEvent()
{
    StateEnum currentState = GetState();
    if (currentState == StateEnum::kNotPluggedIn || currentState == StateEnum::kFault)
    {
        VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

        /* EV was not plugged in - start a new session */
        // TODO get energy meter readings - #35370
        ReturnValueAndLogOnFailure(mSession.StartSession(*mCluster, 0, 0), Status::Failure, AppServer,
                                   "Failed to start EVSE session");
        // Event generation can return an error after storing the event.
        // A logging failure must not reject a successfully started session.
        if (SendEVConnectedEvent() != Status::Success)
        {
            ChipLogError(AppServer, "EVSE: failed to log EVConnected event");
        }

        /* Any transfer state saved before a fault belongs to the previous session */
        mStateBeforeFault = StateEnum::kUnknownEnumValue;

        /* Set the state to either PluggedInNoDemand or PluggedInDemand as indicated by mHwState */
        return SetStateFromHardwareState(mHwState);
    }
    // else we are already plugged in - ignore
    return Status::Success;
}

Status EnergyEvseDelegate::HandleEVNotDetectedEvent()
{
    mPendingDemandDirection.reset();
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    /* During a fault State is Fault, and the transfer the fault paused (if any) is in mStateBeforeFault */
    const StateEnum transferState = (GetState() == StateEnum::kFault) ? mStateBeforeFault : GetState();
    if (transferState == StateEnum::kPluggedInCharging || transferState == StateEnum::kPluggedInDischarging)
    {
        /*
         * EV was transferring current - unusual to get to this case without
         * first having the state set to kPluggedInNoDemand or kPluggedInDemand
         */
        SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kOther, transferState);
    }
    mStateBeforeFault = StateEnum::kUnknownEnumValue;

    // TODO get energy meter readings - #35370
    mSession.StopSession(*mCluster, 0, 0);
    SendEVNotDetectedEvent();
    return SetStateFromHardwareState(StateEnum::kNotPluggedIn);
}

Status EnergyEvseDelegate::HandleEVNoDemandEvent()
{
    mPendingDemandDirection.reset();
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    /* During a fault State is Fault, and the transfer the fault paused (if any) is in mStateBeforeFault */
    const StateEnum transferState = (GetState() == StateEnum::kFault) ? mStateBeforeFault : GetState();
    if (transferState == StateEnum::kPluggedInCharging || transferState == StateEnum::kPluggedInDischarging)
    {
        /*
         * EV was transferring current - EV decided to stop
         */
        mSession.RecalculateSessionDuration(*mCluster);
        SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVStopped, transferState);
    }

    /* Any transfer paused by a fault has now ended, so a later demand starts a new transfer */
    mStateBeforeFault = StateEnum::kUnknownEnumValue;

    /* We must still be plugged in to get here - so no need to check if we are plugged in! */
    return SetStateFromHardwareState(StateEnum::kPluggedInNoDemand);
}
Status EnergyEvseDelegate::HandleEVDemandEvent()
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    // Select the requested direction before expiry can change SupplyState.
    switch (GetSupplyState())
    {
    case SupplyStateEnum::kChargingEnabled:
    case SupplyStateEnum::kEnabled:
        return HandleEVDemandEvent(ChargingDischargingType::kCharging);
    case SupplyStateEnum::kDischargingEnabled:
        return HandleEVDemandEvent(ChargingDischargingType::kDischarging);
    case SupplyStateEnum::kDisabled:
    case SupplyStateEnum::kDisabledError:
    case SupplyStateEnum::kDisabledDiagnostics: {
        mPendingDemandDirection.reset();
        const Status status = ScheduleDeadlineCheckOrDisable();
        VerifyOrReturnValue(status == Status::Success, status);
        return SetStateFromHardwareState(StateEnum::kPluggedInDemand);
    }
    case SupplyStateEnum::kUnknownEnumValue:
        ChipLogError(AppServer, "EVSE: HandleEVDemandEvent called in unexpected SupplyState");
        return Status::Failure;
    }
    return Status::Failure;
}

Status EnergyEvseDelegate::HandleEVDemandEvent(ChargingDischargingType requestedDirection)
{
    mPendingDemandDirection              = requestedDirection;
    DeadlineValidity chargingValidity    = DeadlineValidity::kExpired;
    DeadlineValidity dischargingValidity = DeadlineValidity::kExpired;
    const Status deadlineStatus          = ScheduleDeadlineCheckOrDisableInternal(&chargingValidity, &dischargingValidity);
    if (deadlineStatus != Status::Success)
    {
        mPendingDemandDirection.reset();
        return deadlineStatus;
    }

    const bool charging               = requestedDirection == ChargingDischargingType::kCharging;
    const SupplyStateEnum supplyState = GetSupplyState();
    const bool directionEnabled       = supplyState == SupplyStateEnum::kEnabled ||
        supplyState == (charging ? SupplyStateEnum::kChargingEnabled : SupplyStateEnum::kDischargingEnabled);
    const DeadlineValidity directionValidity = charging ? chargingValidity : dischargingValidity;
    if (!directionEnabled || directionValidity == DeadlineValidity::kExpired)
    {
        mPendingDemandDirection.reset();
        return SetStateFromHardwareState(StateEnum::kPluggedInDemand);
    }
    if (directionValidity == DeadlineValidity::kIndeterminate)
    {
        return SetStateFromHardwareState(StateEnum::kPluggedInDemand);
    }

    const Status status = SetStateFromHardwareState(charging ? StateEnum::kPluggedInCharging : StateEnum::kPluggedInDischarging);
    VerifyOrReturnValue(status == Status::Success, status);
    mPendingDemandDirection.reset();
    SendEnergyTransferStartedEvent();
    return Status::Success;
}

Status EnergyEvseDelegate::SetStateFromHardwareState(StateEnum newState)
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    // Hardware changes remain observable through session events, but State
    // must remain Fault until the current fault has been cleared.
    if (GetFaultState() != FaultStateEnum::kNoError)
    {
        return Status::Success;
    }

    CHIP_ERROR err = mCluster->SetState(newState);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "EVSE: failed to update State from hardware: %" CHIP_ERROR_FORMAT, err.Format());
        return Status::Failure;
    }

    return Status::Success;
}

Status EnergyEvseDelegate::CheckFaultOrDiagnostic()
{
    if (GetFaultState() != FaultStateEnum::kNoError)
    {
        ChipLogError(AppServer, "EVSE: Trying to handle command when fault is present");
        return Status::Failure;
    }

    if (GetSupplyState() == SupplyStateEnum::kDisabledDiagnostics)
    {
        ChipLogError(AppServer, "EVSE: Trying to handle command when in diagnostics mode");
        return Status::Failure;
    }
    return Status::Success;
}

Status EnergyEvseDelegate::HandleChargingEnabledEvent()
{
    /* Check there is no Fault or Diagnostics condition */
    Status status = CheckFaultOrDiagnostic();
    if (status != Status::Success)
    {
        return status;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    SupplyStateEnum currentSupplyState = GetSupplyState();
    switch (currentSupplyState)
    {
    case SupplyStateEnum::kDisabled:
        // it was kDisabled, then the state becomes kChargingEnabled
        LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kChargingEnabled));
        break;
    case SupplyStateEnum::kChargingEnabled:
        // No change
        break;
    case SupplyStateEnum::kDischargingEnabled:
        // If the SupplyState was already kDischargingEnabled the state becomes kEnabled
        LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kEnabled));
        break;
    case SupplyStateEnum::kDisabledError:
    case SupplyStateEnum::kDisabledDiagnostics:
        break;
    case SupplyStateEnum::kEnabled:
        // No change
        break;
    case SupplyStateEnum::kUnknownEnumValue:
        ChipLogError(AppServer, "EVSE: ChargingEnabledEvent called in unexpected SupplyState");
        return Status::Failure;
    }

    DeadlineValidity chargingValidity    = DeadlineValidity::kExpired;
    DeadlineValidity dischargingValidity = DeadlineValidity::kExpired;
    status                               = ScheduleDeadlineCheckOrDisableInternal(&chargingValidity, &dischargingValidity);
    VerifyOrReturnValue(status == Status::Success, status);

    StateEnum currentState = GetState();
    switch (currentState)
    {
    case StateEnum::kNotPluggedIn:
    case StateEnum::kPluggedInNoDemand:
        break;
    case StateEnum::kPluggedInDemand: {
        const SupplyStateEnum updatedSupplyState = GetSupplyState();
        const bool chargingEnabled =
            updatedSupplyState == SupplyStateEnum::kChargingEnabled || updatedSupplyState == SupplyStateEnum::kEnabled;
        const bool dischargingEnabled =
            updatedSupplyState == SupplyStateEnum::kDischargingEnabled || updatedSupplyState == SupplyStateEnum::kEnabled;
        if (chargingEnabled && chargingValidity == DeadlineValidity::kValid)
        {
            LogErrorOnFailure(mCluster->SetState(StateEnum::kPluggedInCharging));
            mPendingDemandDirection.reset();
            SendEnergyTransferStartedEvent();
        }
        else if (chargingEnabled && chargingValidity == DeadlineValidity::kIndeterminate)
        {
            mPendingDemandDirection = ChargingDischargingType::kCharging;
        }
        else if (mPendingDemandDirection == ChargingDischargingType::kDischarging && dischargingEnabled)
        {
            if (dischargingValidity == DeadlineValidity::kValid)
            {
                LogErrorOnFailure(mCluster->SetState(StateEnum::kPluggedInDischarging));
                mPendingDemandDirection.reset();
                SendEnergyTransferStartedEvent();
            }
        }
        else
        {
            mPendingDemandDirection.reset();
        }
        break;
    }
    case StateEnum::kPluggedInCharging:
    case StateEnum::kPluggedInDischarging:
        /* Switching from Discharging to Charging is controlled via PowerAdjust
           command from DEM - we don't do anything specific here
           and we do not send EnergyTransferStopped and StartedEvents when switching
           from Discharging to Charging and vice-versa. */
        break;
    default:
        break;
    }

    return Status::Success;
}
Status EnergyEvseDelegate::HandleDischargingEnabledEvent()
{
    /* Check there is no Fault or Diagnostics condition */
    Status status = CheckFaultOrDiagnostic();
    if (status != Status::Success)
    {
        return status;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    SupplyStateEnum currentSupplyState = GetSupplyState();
    switch (currentSupplyState)
    {
    case SupplyStateEnum::kDisabled:
        // it was kDisabled, then the state becomes kDischargingEnabled
        LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kDischargingEnabled));
        break;
    case SupplyStateEnum::kChargingEnabled:
        // If the SupplyState was already kChargingEnabled the state becomes kEnabled
        LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kEnabled));
        break;
    case SupplyStateEnum::kDischargingEnabled:
        // No change
        break;
    case SupplyStateEnum::kDisabledError:
    case SupplyStateEnum::kDisabledDiagnostics:
        break;
    case SupplyStateEnum::kEnabled:
        // No change
        break;
    case SupplyStateEnum::kUnknownEnumValue:
        ChipLogError(AppServer, "EVSE: DischargingEnabledEvent called in unexpected SupplyState");
        return Status::Failure;
    }

    StateEnum currentState = GetState();
    switch (currentState)
    {
    case StateEnum::kNotPluggedIn:
    case StateEnum::kPluggedInNoDemand:
        break;
    case StateEnum::kPluggedInDemand:
    case StateEnum::kPluggedInCharging:
        /* Discharging is controlled from DEM PowerAdjust command - we don't change state here or send events here */
        break;
    case StateEnum::kPluggedInDischarging:
    default:
        break;
    }

    if (GetState() == StateEnum::kPluggedInDemand && mPendingDemandDirection == ChargingDischargingType::kDischarging)
    {
        return HandleEVDemandEvent(ChargingDischargingType::kDischarging);
    }

    return ScheduleDeadlineCheckOrDisable();
}
Status EnergyEvseDelegate::HandleDisabledEvent()
{
    /* Check there is no Fault or Diagnostics condition */
    Status status = CheckFaultOrDiagnostic();
    if (status != Status::Success)
    {
        return status;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    /* update SupplyState to disabled */
    LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kDisabled));

    StateEnum currentState = GetState();
    switch (currentState)
    {
    case StateEnum::kNotPluggedIn:
    case StateEnum::kPluggedInNoDemand:
    case StateEnum::kPluggedInDemand:
        break;
    case StateEnum::kPluggedInCharging:
    case StateEnum::kPluggedInDischarging:
        SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped);
        LogErrorOnFailure(mCluster->SetState(mHwState));
        break;
    default:
        break;
    }

    return Status::Success;
}

/**
 * @brief This handles the new fault
 *
 * Note that if multiple faults happen and this is called repeatedly, we only
 * save the previous SupplyState for the first fault. State is restored from
 * the current hardware state because it may change while a fault is active.
 */
Status EnergyEvseDelegate::HandleFaultRaised()
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    if (mSupplyStateBeforeFault == SupplyStateEnum::kUnknownEnumValue)
    {
        /* No existing fault */
        mSupplyStateBeforeFault = GetSupplyState();
        mStateBeforeFault       = GetState();
    }

    /* Update State & SupplyState */
    LogErrorOnFailure(mCluster->SetState(StateEnum::kFault));
    LogErrorOnFailure(mCluster->SetSupplyState(SupplyStateEnum::kDisabledError));

    return Status::Success;
}
Status EnergyEvseDelegate::HandleFaultCleared()
{
    if (mSupplyStateBeforeFault == SupplyStateEnum::kUnknownEnumValue)
    {
        ChipLogError(AppServer, "EVSE: Something wrong trying to clear fault");
        return Status::Failure;
    }

    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    const SupplyStateEnum supplyStateBeforeFault = mSupplyStateBeforeFault;
    const StateEnum stateBeforeFault             = mStateBeforeFault;

    /* Put back the sentinel to catch new faults if more are raised. */
    mSupplyStateBeforeFault = SupplyStateEnum::kUnknownEnumValue;
    mStateBeforeFault       = StateEnum::kUnknownEnumValue;

    CHIP_ERROR err = mCluster->SetSupplyState(supplyStateBeforeFault);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "EVSE: failed to restore SupplyState after clearing fault: %" CHIP_ERROR_FORMAT, err.Format());
        return Status::Failure;
    }

    /* A deadline may have passed while the fault was active (the check is not scheduled during a fault).
     * Process any expiry while State is still Fault, so no transfer is (re)started or stopped for an expired enable,
     * and schedule the check for any remaining deadline. */
    DeadlineValidity chargingValidity    = DeadlineValidity::kExpired;
    DeadlineValidity dischargingValidity = DeadlineValidity::kExpired;
    const Status scheduleStatus          = ScheduleDeadlineCheckOrDisableInternal(&chargingValidity, &dischargingValidity);

    // Reconstruct the state from the SupplyState after any expiry, using the transfer intent from before the fault.
    // Hardware demand alone does not imply that DEM requested a discharge transfer.
    const bool wasDischarging =
        stateBeforeFault == StateEnum::kPluggedInDischarging || mPendingDemandDirection == ChargingDischargingType::kDischarging;
    StateEnum stateToRestore = mHwState;
    if (mHwState == StateEnum::kPluggedInDemand)
    {
        switch (GetSupplyState())
        {
        case SupplyStateEnum::kChargingEnabled:
            if (chargingValidity == DeadlineValidity::kValid)
            {
                stateToRestore = StateEnum::kPluggedInCharging;
            }
            break;
        case SupplyStateEnum::kEnabled:
            if ((wasDischarging ? dischargingValidity : chargingValidity) == DeadlineValidity::kValid)
            {
                stateToRestore = wasDischarging ? StateEnum::kPluggedInDischarging : StateEnum::kPluggedInCharging;
            }
            break;
        case SupplyStateEnum::kDischargingEnabled:
            if (wasDischarging && dischargingValidity == DeadlineValidity::kValid)
            {
                stateToRestore = StateEnum::kPluggedInDischarging;
            }
            break;
        case SupplyStateEnum::kDisabled:
        case SupplyStateEnum::kDisabledError:
        case SupplyStateEnum::kDisabledDiagnostics:
            break;
        case SupplyStateEnum::kUnknownEnumValue:
            ChipLogError(AppServer, "EVSE: invalid SupplyState while clearing fault");
            return Status::Failure;
        }
    }

    /* The paused transfer ends if it does not resume, e.g. its deadline expired during the fault */
    if ((stateBeforeFault == StateEnum::kPluggedInCharging || stateBeforeFault == StateEnum::kPluggedInDischarging) &&
        stateToRestore != stateBeforeFault)
    {
        SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped, stateBeforeFault);
    }

    if (stateToRestore == StateEnum::kPluggedInDemand)
    {
        const auto supplyState = GetSupplyState();
        if (wasDischarging && (supplyState == SupplyStateEnum::kEnabled || supplyState == SupplyStateEnum::kDischargingEnabled))
        {
            mPendingDemandDirection = ChargingDischargingType::kDischarging;
        }
        else if (supplyState == SupplyStateEnum::kEnabled || supplyState == SupplyStateEnum::kChargingEnabled)
        {
            mPendingDemandDirection = ChargingDischargingType::kCharging;
        }
        else
        {
            mPendingDemandDirection.reset();
        }
    }
    else
    {
        mPendingDemandDirection.reset();
    }

    err = mCluster->SetState(stateToRestore);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "EVSE: failed to restore State after clearing fault: %" CHIP_ERROR_FORMAT, err.Format());
        return Status::Failure;
    }

    /* Report a transfer that starts on recovery, but not one that was interrupted by the fault and is resuming.
     * Charging after an interrupted discharge (e.g. the discharging deadline expired during the fault) is a new transfer. */
    if ((stateToRestore == StateEnum::kPluggedInCharging || stateToRestore == StateEnum::kPluggedInDischarging) &&
        stateToRestore != stateBeforeFault)
    {
        SendEnergyTransferStartedEvent();
    }

    return scheduleStatus;
}

/**
 *  @brief   Called to compute the safe charging current limit
 *
 * mActualChargingCurrentLimit is the minimum of:
 *   - MaxHardwareChargeCurrentLimit (of the hardware)
 *   - CircuitCapacity (set by the electrician - less than the hardware)
 *   - CableAssemblyLimit (detected when the cable is inserted)
 *   - MaximumChargeCurrent (from charging command)
 *   - UserMaximumChargeCurrent (could dynamically change)
 *
 */
Status EnergyEvseDelegate::ComputeMaxChargeCurrentLimit()
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    std::optional<uint32_t> matterEpochSeconds;
    if (DeadlineNeedsClock(GetChargingEnabledUntil()))
    {
        uint32_t currentEpochSeconds = 0;
        if (System::Clock::GetClock_MatterEpochS(currentEpochSeconds) == CHIP_NO_ERROR)
        {
            matterEpochSeconds = currentEpochSeconds;
        }
    }

    const DeadlineValidity deadlineValidity = ComputeMaxChargeCurrentLimitWithClock(matterEpochSeconds);
    return (deadlineValidity == DeadlineValidity::kIndeterminate) ? ScheduleClockRevalidationOrDisable() : Status::Success;
}

EnergyEvseDelegate::DeadlineValidity
EnergyEvseDelegate::ComputeMaxChargeCurrentLimitWithClock(std::optional<uint32_t> matterEpochSeconds)
{
    VerifyOrReturnValue(mCluster != nullptr, DeadlineValidity::kExpired);

    int64_t oldValue            = mActualChargingCurrentLimit;
    mActualChargingCurrentLimit = mMaxHardwareChargeCurrentLimit;
    mActualChargingCurrentLimit = std::min(mActualChargingCurrentLimit, mCluster->GetCircuitCapacity());
    mActualChargingCurrentLimit = std::min(mActualChargingCurrentLimit, mCableAssemblyCurrentLimit);
    mActualChargingCurrentLimit = std::min(mActualChargingCurrentLimit, mMaximumChargingCurrentLimitFromCommand);
    mActualChargingCurrentLimit = std::min(mActualChargingCurrentLimit, mCluster->GetUserMaximumChargeCurrent());

    const DeadlineValidity deadlineValidity = EvaluateEnabledUntil(GetChargingEnabledUntil(), matterEpochSeconds);
    if (deadlineValidity != DeadlineValidity::kValid)
    {
        mActualChargingCurrentLimit = 0;
    }
    int64_t newMaximumChargeCurrent = mActualChargingCurrentLimit;

    if (oldValue != newMaximumChargeCurrent)
    {
        ChipLogDetail(AppServer, "MaximumChargeCurrent updated to %ld", static_cast<long>(newMaximumChargeCurrent));
        LogErrorOnFailure(mCluster->SetMaximumChargeCurrent(newMaximumChargeCurrent));
        NotifyApplicationChargeCurrentLimitChange(newMaximumChargeCurrent);
    }
    return deadlineValidity;
}

/**
 *  @brief   Called to compute the safe discharging current limit
 *
 * mActualDischargingCurrentLimit is the minimum of:
 *   - MaxHardwareDischargeCurrentLimit (of the hardware)
 *   - CircuitCapacity (set by the electrician - less than the hardware)
 *   - CableAssemblyLimit (detected when the cable is inserted)
 *   - MaximumDischargeCurrent (from Enable Discharging command)
 */
Status EnergyEvseDelegate::ComputeMaxDischargeCurrentLimit()
{
    VerifyOrReturnValue(mCluster != nullptr, Status::Failure);

    std::optional<uint32_t> matterEpochSeconds;
    if (DeadlineNeedsClock(GetDischargingEnabledUntil()))
    {
        uint32_t currentEpochSeconds = 0;
        if (System::Clock::GetClock_MatterEpochS(currentEpochSeconds) == CHIP_NO_ERROR)
        {
            matterEpochSeconds = currentEpochSeconds;
        }
    }

    const DeadlineValidity deadlineValidity = ComputeMaxDischargeCurrentLimitWithClock(matterEpochSeconds);
    return (deadlineValidity == DeadlineValidity::kIndeterminate) ? ScheduleClockRevalidationOrDisable() : Status::Success;
}

EnergyEvseDelegate::DeadlineValidity
EnergyEvseDelegate::ComputeMaxDischargeCurrentLimitWithClock(std::optional<uint32_t> matterEpochSeconds)
{
    VerifyOrReturnValue(mCluster != nullptr, DeadlineValidity::kExpired);

    int64_t oldValue               = mActualDischargingCurrentLimit;
    mActualDischargingCurrentLimit = mMaxHardwareDischargeCurrentLimit;
    mActualDischargingCurrentLimit = std::min(mActualDischargingCurrentLimit, mCluster->GetCircuitCapacity());
    mActualDischargingCurrentLimit = std::min(mActualDischargingCurrentLimit, mCableAssemblyCurrentLimit);
    mActualDischargingCurrentLimit = std::min(mActualDischargingCurrentLimit, mMaximumDischargingCurrentLimitFromCommand);

    const DeadlineValidity deadlineValidity = EvaluateEnabledUntil(GetDischargingEnabledUntil(), matterEpochSeconds);
    if (deadlineValidity != DeadlineValidity::kValid)
    {
        mActualDischargingCurrentLimit = 0;
    }
    int64_t newMaximumDischargeCurrent = mActualDischargingCurrentLimit;

    if (oldValue != newMaximumDischargeCurrent)
    {
        ChipLogDetail(AppServer, "MaximumDischargeCurrent updated to %ld", static_cast<long>(newMaximumDischargeCurrent));
        LogErrorOnFailure(mCluster->SetMaximumDischargeCurrent(newMaximumDischargeCurrent));
        NotifyApplicationDischargeCurrentLimitChange(newMaximumDischargeCurrent);
    }
    return deadlineValidity;
}

Status EnergyEvseDelegate::NotifyApplicationChargeCurrentLimitChange(int64_t maximumChargeCurrent)
{
    EVSECbInfo cbInfo;

    cbInfo.type                                 = EVSECallbackType::ChargeCurrentChanged;
    cbInfo.ChargingCurrent.maximumChargeCurrent = maximumChargeCurrent;

    if (mCallbacks.handler != nullptr)
    {
        mCallbacks.handler(&cbInfo, mCallbacks.arg);
    }

    return Status::Success;
}

Status EnergyEvseDelegate::NotifyApplicationDischargeCurrentLimitChange(int64_t maximumDischargeCurrent)
{
    EVSECbInfo cbInfo;

    cbInfo.type                                       = EVSECallbackType::DischargeCurrentChanged;
    cbInfo.DischargingCurrent.maximumDischargeCurrent = maximumDischargeCurrent;

    if (mCallbacks.handler != nullptr)
    {
        mCallbacks.handler(&cbInfo, mCallbacks.arg);
    }

    return Status::Success;
}

Status EnergyEvseDelegate::NotifyApplicationStateChange()
{
    EVSECbInfo cbInfo;

    cbInfo.type                    = EVSECallbackType::StateChanged;
    cbInfo.StateChange.state       = GetState();
    cbInfo.StateChange.supplyState = GetSupplyState();

    if (mCallbacks.handler != nullptr)
    {
        mCallbacks.handler(&cbInfo, mCallbacks.arg);
    }

    return Status::Success;
}

Status EnergyEvseDelegate::NotifyApplicationChargingPreferencesChange()
{
    EVSECbInfo cbInfo;

    cbInfo.type = EVSECallbackType::ChargingPreferencesChanged;

    if (mCallbacks.handler != nullptr)
    {
        mCallbacks.handler(&cbInfo, mCallbacks.arg);
    }

    return Status::Success;
}

Status EnergyEvseDelegate::GetEVSEEnergyMeterValue(ChargingDischargingType meterType, int64_t & aMeterValue)
{
    aMeterValue = 0;
    EVSECbInfo cbInfo;

    cbInfo.type = EVSECallbackType::EnergyMeterReadingRequested;

    cbInfo.EnergyMeterReadingRequest.meterType           = meterType;
    cbInfo.EnergyMeterReadingRequest.energyMeterValuePtr = &aMeterValue;

    if (mCallbacks.handler != nullptr)
    {
        mCallbacks.handler(&cbInfo, mCallbacks.arg);
    }

    return Status::Success;
}

Status EnergyEvseDelegate::SendEVConnectedEvent()
{
    Events::EVConnected::Type event;

    VerifyOrReturnError(mCluster != nullptr, Status::Failure, ChipLogError(AppServer, "Cluster is Null"));
    DataModel::Nullable<uint32_t> sessionID = mCluster->GetSessionID();
    VerifyOrReturnError(!sessionID.IsNull(), Status::Failure, ChipLogError(AppServer, "SessionID is Null"));

    event.sessionID = sessionID.Value();

    ReturnValueOnFailure(mCluster->LogEvConnectedEvent(event), Status::Failure);
    return Status::Success;
}

Status EnergyEvseDelegate::SendEVNotDetectedEvent()
{
    Events::EVNotDetected::Type event;

    VerifyOrReturnError(mCluster != nullptr, Status::Failure, ChipLogError(AppServer, "Cluster is Null"));
    DataModel::Nullable<uint32_t> sessionID = mCluster->GetSessionID();
    VerifyOrReturnError(!sessionID.IsNull(), Status::Failure, ChipLogError(AppServer, "SessionID is Null"));

    event.sessionID               = sessionID.Value();
    event.state                   = GetState();
    event.sessionDuration         = mCluster->GetSessionDuration().Value();
    event.sessionEnergyCharged    = mCluster->GetSessionEnergyCharged().Value();
    event.sessionEnergyDischarged = MakeOptional(mCluster->GetSessionEnergyDischarged().Value());

    ReturnValueOnFailure(mCluster->LogEvNotDetectedEvent(event), Status::Failure);
    return Status::Success;
}

Status EnergyEvseDelegate::SendEnergyTransferStartedEvent()
{
    Events::EnergyTransferStarted::Type event;

    VerifyOrReturnError(mCluster != nullptr, Status::Failure, ChipLogError(AppServer, "Cluster is Null"));
    DataModel::Nullable<uint32_t> sessionID = mCluster->GetSessionID();
    VerifyOrReturnError(!sessionID.IsNull(), Status::Failure, ChipLogError(AppServer, "SessionID is Null"));

    event.sessionID = sessionID.Value();
    event.state     = GetState();

    /* Sample the energy meter for charging */
    GetEVSEEnergyMeterValue(ChargingDischargingType::kCharging, mImportedMeterValueAtEnergyTransferStart);
    event.maximumCurrent = GetMaximumChargeCurrent();

    /* For V2X we may switch between charging and discharging, but we don't
     * keep sending EnergyTransferStarted events */
    if (mCluster->Features().Has(Feature::kV2x))
    {
        /* Sample the energy meter for discharging */
        GetEVSEEnergyMeterValue(ChargingDischargingType::kDischarging, mExportedMeterValueAtEnergyTransferStart);

        event.maximumDischargeCurrent.SetValue(GetMaximumDischargeCurrent());
    }
    else
    {
        mExportedMeterValueAtEnergyTransferStart = 0;
        event.maximumDischargeCurrent.ClearValue();
    }

    ReturnValueOnFailure(mCluster->LogEnergyTransferStartedEvent(event), Status::Failure);

    return Status::Success;
}
Status EnergyEvseDelegate::SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum reason)
{
    return SendEnergyTransferStoppedEvent(reason, GetState());
}

Status EnergyEvseDelegate::SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum reason, StateEnum stateBeforeStop)
{
    Events::EnergyTransferStopped::Type event;

    VerifyOrReturnError(mCluster != nullptr, Status::Failure, ChipLogError(AppServer, "Cluster is Null"));
    DataModel::Nullable<uint32_t> sessionID = mCluster->GetSessionID();
    VerifyOrReturnError(!sessionID.IsNull(), Status::Failure, ChipLogError(AppServer, "SessionID is Null"));

    event.sessionID       = sessionID.Value();
    event.state           = stateBeforeStop;
    event.reason          = reason;
    int64_t meterValueNow = 0;

    GetEVSEEnergyMeterValue(ChargingDischargingType::kCharging, meterValueNow);
    event.energyTransferred = meterValueNow - mImportedMeterValueAtEnergyTransferStart;

    if (mCluster->Features().Has(Feature::kV2x))
    {
        GetEVSEEnergyMeterValue(ChargingDischargingType::kDischarging, meterValueNow);
        event.energyDischarged.SetValue(mExportedMeterValueAtEnergyTransferStart - meterValueNow);
    }
    else
    {
        event.energyDischarged.ClearValue();
    }

    ReturnValueOnFailure(mCluster->LogEnergyTransferStoppedEvent(event), Status::Failure);
    return Status::Success;
}

Status EnergyEvseDelegate::SendFaultEvent(FaultStateEnum newFaultState)
{
    Events::Fault::Type event;

    VerifyOrReturnError(mCluster != nullptr, Status::Failure, ChipLogError(AppServer, "Cluster is Null"));
    event.sessionID               = mCluster->GetSessionID(); // Note here the event sessionID can be Null!
    event.state                   = GetState();               // This is the state prior to the fault being raised
    event.faultStatePreviousState = GetFaultState();
    event.faultStateCurrentState  = newFaultState;

    ReturnValueOnFailure(mCluster->LogFaultEvent(event), Status::Failure);
    return Status::Success;
}

/**
 * Attribute change callbacks - called by cluster after attribute is updated
 */

void EnergyEvseDelegate::OnStateChanged(StateEnum newValue)
{
    ChipLogDetail(AppServer, "State updated to %d", static_cast<int>(newValue));
    NotifyApplicationStateChange();
}

void EnergyEvseDelegate::OnSupplyStateChanged(SupplyStateEnum newValue)
{
    ChipLogDetail(AppServer, "SupplyState updated to %d", static_cast<int>(newValue));
    NotifyApplicationStateChange();
}

void EnergyEvseDelegate::OnFaultStateChanged(FaultStateEnum newValue)
{
    ChipLogDetail(AppServer, "FaultState updated to %d", static_cast<int>(newValue));
}

void EnergyEvseDelegate::OnChargingEnabledUntilChanged(DataModel::Nullable<uint32_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "ChargingEnabledUntil updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "ChargingEnabledUntil updated to %lu", static_cast<unsigned long int>(newValue.Value()));
    }
    /* Not persisted here: every caller of the setter persists the value explicitly so it can handle a storage failure */
}

void EnergyEvseDelegate::OnDischargingEnabledUntilChanged(DataModel::Nullable<uint32_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "DischargingEnabledUntil updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "DischargingEnabledUntil updated to %lu", static_cast<unsigned long int>(newValue.Value()));
    }
    /* Not persisted here: every caller of the setter persists the value explicitly so it can handle a storage failure */
}

void EnergyEvseDelegate::OnCircuitCapacityChanged(int64_t newValue)
{
    ChipLogDetail(AppServer, "CircuitCapacity updated to %ld", static_cast<long>(newValue));
}

void EnergyEvseDelegate::OnMinimumChargeCurrentChanged(int64_t newValue)
{
    ChipLogDetail(AppServer, "MinimumChargeCurrent updated to %ld", static_cast<long>(newValue));
    /* Not persisted here: every caller of the setter persists the value explicitly so it can handle a storage failure */
}

void EnergyEvseDelegate::OnMaximumChargeCurrentChanged(int64_t newValue)
{
    ChipLogDetail(AppServer, "MaximumChargeCurrent updated to %ld", static_cast<long>(newValue));
}

void EnergyEvseDelegate::OnMaximumDischargeCurrentChanged(int64_t newValue)
{
    ChipLogDetail(AppServer, "MaximumDischargeCurrent updated to %ld", static_cast<long>(newValue));
}

void EnergyEvseDelegate::OnUserMaximumChargeCurrentChanged(int64_t newValue)
{
    ChipLogDetail(AppServer, "UserMaximumChargeCurrent updated to %ld", static_cast<long>(newValue));
    /* An explicit value (client write, restored or defaulted) replaces any pending default from CircuitCapacity */
    mUserMaximumChargeCurrentNeedsInitialization = false;
    ComputeMaxChargeCurrentLimit();
}

void EnergyEvseDelegate::OnRandomizationDelayWindowChanged(uint32_t newValue)
{
    ChipLogDetail(AppServer, "RandomizationDelayWindow updated to %lu", static_cast<unsigned long int>(newValue));
}

void EnergyEvseDelegate::OnNextChargeStartTimeChanged(DataModel::Nullable<uint32_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "NextChargeStartTime updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "NextChargeStartTime updated to %lu", static_cast<unsigned long int>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnNextChargeTargetTimeChanged(DataModel::Nullable<uint32_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "NextChargeTargetTime updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "NextChargeTargetTime updated to %lu", static_cast<unsigned long int>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnNextChargeRequiredEnergyChanged(DataModel::Nullable<int64_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "NextChargeRequiredEnergy updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "NextChargeRequiredEnergy updated to %ld", static_cast<long>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnNextChargeTargetSoCChanged(DataModel::Nullable<Percent> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "NextChargeTargetSoC updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "NextChargeTargetSoC updated to %d %%", newValue.Value());
    }
}

void EnergyEvseDelegate::OnApproximateEVEfficiencyChanged(DataModel::Nullable<uint16_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "ApproximateEVEfficiency updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "ApproximateEVEfficiency updated to %d", newValue.Value());
    }
}

void EnergyEvseDelegate::OnStateOfChargeChanged(DataModel::Nullable<Percent> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "StateOfCharge updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "StateOfCharge updated to %d", newValue.Value());
    }
}

void EnergyEvseDelegate::OnBatteryCapacityChanged(DataModel::Nullable<int64_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "BatteryCapacity updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "BatteryCapacity updated to %ld", static_cast<long>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnVehicleIDChanged(DataModel::Nullable<CharSpan> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "VehicleID updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "VehicleID updated to %.*s", static_cast<int>(newValue.Value().size()), newValue.Value().data());
    }
}

void EnergyEvseDelegate::OnSessionIDChanged(DataModel::Nullable<uint32_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "SessionID updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "SessionID updated to %lu", static_cast<unsigned long int>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnSessionDurationChanged(DataModel::Nullable<uint32_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "SessionDuration updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "SessionDuration updated to %lu", static_cast<unsigned long int>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnSessionEnergyChargedChanged(DataModel::Nullable<int64_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "SessionEnergyCharged updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "SessionEnergyCharged updated to %ld", static_cast<long>(newValue.Value()));
    }
}

void EnergyEvseDelegate::OnSessionEnergyDischargedChanged(DataModel::Nullable<int64_t> newValue)
{
    if (newValue.IsNull())
    {
        ChipLogDetail(AppServer, "SessionEnergyDischarged updated to Null");
    }
    else
    {
        ChipLogDetail(AppServer, "SessionEnergyDischarged updated to %ld", static_cast<long>(newValue.Value()));
    }
}

/**
 * @brief   Helper function to get know if the EV is plugged in based on state
 *          (regardless of if it is actually transferring energy)
 */
bool EnergyEvseDelegate::IsEvsePluggedIn()
{
    StateEnum currentState = GetState();
    return (currentState == StateEnum::kPluggedInCharging || currentState == StateEnum::kPluggedInDemand ||
            currentState == StateEnum::kPluggedInDischarging || currentState == StateEnum::kPluggedInNoDemand);
}

/**
 * @brief This function samples the start-time, and energy meter to hold the session info
 *
 * @param endpointId            - The endpoint to report the update on
 * @param chargingMeterValue    - The current value of the energy meter (charging) in mWh
 * @param dischargingMeterValue - The current value of the energy meter (discharging) in mWh
 */
CHIP_ERROR EvseSession::StartSession(EnergyEvseCluster & cluster, int64_t chargingMeterValue, int64_t dischargingMeterValue)
{
    /* Get Timestamp */
    uint32_t matterEpochSeconds = 0;
    ReturnErrorOnFailure(System::Clock::GetClock_MatterEpochS(matterEpochSeconds));

    // Compute next session ID
    DataModel::Nullable<uint32_t> currentSessionID = cluster.GetSessionID();
    if (currentSessionID.IsNull())
    {
        ReturnErrorOnFailure(cluster.SetSessionID(MakeNullable(static_cast<uint32_t>(0))));
    }
    else
    {
        ReturnErrorOnFailure(cluster.SetSessionID(MakeNullable(currentSessionID.Value() + 1)));
    }

    mStartTime                      = matterEpochSeconds;
    mSessionEnergyChargedAtStart    = chargingMeterValue;
    mSessionEnergyDischargedAtStart = dischargingMeterValue;

    // Reset session counters
    LogErrorOnFailure(cluster.SetSessionDuration(MakeNullable(static_cast<uint32_t>(0))));
    LogErrorOnFailure(cluster.SetSessionEnergyCharged(MakeNullable(static_cast<int64_t>(0))));
    LogErrorOnFailure(cluster.SetSessionEnergyDischarged(MakeNullable(static_cast<int64_t>(0))));

    // TODO persist mStartTime
    // TODO persist mSessionEnergyChargedAtStart
    // TODO persist mSessionEnergyDischargedAtStart
    return CHIP_NO_ERROR;
}

/**
 * @brief This function updates the session information at the unplugged event
 *
 * @param endpointId            - The endpoint to report the update on
 * @param chargingMeterValue    - The current value of the energy meter (charging) in mWh
 * @param dischargingMeterValue - The current value of the energy meter (discharging) in mWh
 */
void EvseSession::StopSession(EnergyEvseCluster & cluster, int64_t chargingMeterValue, int64_t dischargingMeterValue)
{
    RecalculateSessionDuration(cluster);
    UpdateEnergyCharged(cluster, chargingMeterValue);
    UpdateEnergyDischarged(cluster, dischargingMeterValue);
}

/*---------------------- EvseSession functions --------------------------*/

/**
 * @brief This function updates the session attrs to allow read attributes to return latest values
 *
 * @param endpointId            - The endpoint to report the update on
 */
void EvseSession::RecalculateSessionDuration(EnergyEvseCluster & cluster)
{
    uint32_t matterEpochSeconds = 0;
    CHIP_ERROR err              = System::Clock::GetClock_MatterEpochS(matterEpochSeconds);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "EVSE: Unable to get current time when updating session duration - err:%" CHIP_ERROR_FORMAT,
                     err.Format());
        return;
    }

    uint32_t duration = matterEpochSeconds - mStartTime;
    LogErrorOnFailure(cluster.SetSessionDuration(MakeNullable(duration)));
}

/**
 * @brief This function updates the EnergyCharged meter value
 *
 * @param endpointId            - The endpoint to report the update on
 * @param chargingMeterValue    - The value of the energy meter (charging) in mWh
 */
void EvseSession::UpdateEnergyCharged(EnergyEvseCluster & cluster, int64_t chargingMeterValue)
{
    LogErrorOnFailure(cluster.SetSessionEnergyCharged(MakeNullable(chargingMeterValue - mSessionEnergyChargedAtStart)));
}

/**
 * @brief This function updates the EnergyDischarged meter value
 *
 * @param endpointId            - The endpoint to report the update on
 * @param dischargingMeterValue - The value of the energy meter (discharging) in mWh
 */
void EvseSession::UpdateEnergyDischarged(EnergyEvseCluster & cluster, int64_t dischargingMeterValue)
{
    LogErrorOnFailure(cluster.SetSessionEnergyDischarged(MakeNullable(dischargingMeterValue - mSessionEnergyDischargedAtStart)));
}

// ------------------------------------------------------------------
// Local getters for internal delegate use - delegates to cluster instance
// ------------------------------------------------------------------

StateEnum EnergyEvseDelegate::GetState() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetState();
}

SupplyStateEnum EnergyEvseDelegate::GetSupplyState() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetSupplyState();
}

FaultStateEnum EnergyEvseDelegate::GetFaultState() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetFaultState();
}

DataModel::Nullable<uint32_t> EnergyEvseDelegate::GetChargingEnabledUntil() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetChargingEnabledUntil();
}

DataModel::Nullable<uint32_t> EnergyEvseDelegate::GetDischargingEnabledUntil() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetDischargingEnabledUntil();
}

int64_t EnergyEvseDelegate::GetCircuitCapacity() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetCircuitCapacity();
}

int64_t EnergyEvseDelegate::GetMinimumChargeCurrent() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetMinimumChargeCurrent();
}

int64_t EnergyEvseDelegate::GetMaximumChargeCurrent() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetMaximumChargeCurrent();
}

int64_t EnergyEvseDelegate::GetMaximumDischargeCurrent() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetMaximumDischargeCurrent();
}

int64_t EnergyEvseDelegate::GetUserMaximumChargeCurrent() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetUserMaximumChargeCurrent();
}

uint32_t EnergyEvseDelegate::GetRandomizationDelayWindow() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetRandomizationDelayWindow();
}

DataModel::Nullable<uint32_t> EnergyEvseDelegate::GetNextChargeStartTime() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetNextChargeStartTime();
}

DataModel::Nullable<uint32_t> EnergyEvseDelegate::GetNextChargeTargetTime() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetNextChargeTargetTime();
}

DataModel::Nullable<int64_t> EnergyEvseDelegate::GetNextChargeRequiredEnergy() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetNextChargeRequiredEnergy();
}

DataModel::Nullable<Percent> EnergyEvseDelegate::GetNextChargeTargetSoC() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetNextChargeTargetSoC();
}

DataModel::Nullable<uint16_t> EnergyEvseDelegate::GetApproximateEVEfficiency() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetApproximateEVEfficiency();
}

DataModel::Nullable<Percent> EnergyEvseDelegate::GetStateOfCharge() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetStateOfCharge();
}

DataModel::Nullable<int64_t> EnergyEvseDelegate::GetBatteryCapacity() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetBatteryCapacity();
}

DataModel::Nullable<CharSpan> EnergyEvseDelegate::GetVehicleID() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetVehicleID();
}

DataModel::Nullable<uint32_t> EnergyEvseDelegate::GetSessionID() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetSessionID();
}

DataModel::Nullable<uint32_t> EnergyEvseDelegate::GetSessionDuration() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetSessionDuration();
}

DataModel::Nullable<int64_t> EnergyEvseDelegate::GetSessionEnergyCharged() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetSessionEnergyCharged();
}

DataModel::Nullable<int64_t> EnergyEvseDelegate::GetSessionEnergyDischarged() const
{
    VerifyOrDie(mCluster != nullptr);
    return mCluster->GetSessionEnergyDischarged();
}
