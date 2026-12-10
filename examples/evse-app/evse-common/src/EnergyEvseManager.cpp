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

#include <EnergyEvseManager.h>
#include <app/SafeAttributePersistenceProvider.h>
#include <app/server/Server.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::EnergyEvse;

namespace {

// Preserve commands while time is unavailable; finite deadlines still require validation before transfer.
bool ShouldRestoreCommand(const chip::app::DataModel::Nullable<uint32_t> & enabledUntil)
{
    if (enabledUntil.IsNull())
    {
        return true;
    }

    if (enabledUntil.Value() == 0)
    {
        return false;
    }

    uint32_t matterEpochSeconds = 0;
    CHIP_ERROR err              = chip::System::Clock::GetClock_MatterEpochS(matterEpochSeconds);
    return err != CHIP_NO_ERROR || enabledUntil.Value() > matterEpochSeconds;
}

bool HasPendingLegacyScalar(chip::EndpointId endpointId, chip::AttributeId attributeId)
{
    auto * source = GetSafeAttributePersistenceProvider();
    if (source == nullptr)
    {
        return false;
    }

    uint8_t buffer[sizeof(int64_t)];
    chip::MutableByteSpan value(buffer);
    const CHIP_ERROR err = source->SafeReadValue(ConcreteAttributePath(endpointId, Id, attributeId), value);
    return err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
}

} // namespace

CHIP_ERROR EnergyEvseManager::LoadPersistentValues()
{

    EvseStorage * aProvider = &GetCluster().Storage();
    CHIP_ERROR err;

    // Read command deadlines and limits before updating runtime attributes so failed or incomplete
    // restorations never leave nonzero limits or null deadlines in memory.
    DataModel::Nullable<uint32_t> tempChargingEnabledUntil;
    err                             = aProvider->ReadScalarValue(Attributes::ChargingEnabledUntil::Id, tempChargingEnabledUntil);
    bool chargingEnabledUntilStored = err == CHIP_NO_ERROR;
    if (err == CHIP_NO_ERROR)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded ChargingEnabledUntil from NVM");
    }
    else
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted ChargingEnabledUntil value");
    }

    DataModel::Nullable<uint32_t> tempDischargingEnabledUntil;
    err = aProvider->ReadScalarValue(Attributes::DischargingEnabledUntil::Id, tempDischargingEnabledUntil);
    bool dischargingEnabledUntilStored = err == CHIP_NO_ERROR;
    if (err == CHIP_NO_ERROR)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded DischargingEnabledUntil from NVM");
    }
    else
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted DischargingEnabledUntil value");
    }

    int64_t tempMinimumChargeCurrent = 0;
    err                              = aProvider->ReadScalarValue(Attributes::MinimumChargeCurrent::Id, tempMinimumChargeCurrent);
    const bool minimumChargeCurrentStored = err == CHIP_NO_ERROR && tempMinimumChargeCurrent >= kMinimumChargeCurrentLimit;
    if (minimumChargeCurrentStored)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded MinimumChargeCurrent from NVM");
    }
    else if (err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted MinimumChargeCurrent value");
    }

    // These keys hold the raw command limits, not the derived maximum-current
    // attributes. They are written only by the enable, disable, and expiry paths.
    int64_t maximumChargingCurrent = 0;
    err                            = aProvider->ReadScalarValue(Attributes::MaximumChargeCurrent::Id, maximumChargingCurrent);
    const bool maximumChargeCurrentStored = err == CHIP_NO_ERROR && maximumChargingCurrent >= kMinimumChargeCurrentLimit;
    if (!maximumChargeCurrentStored && err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted charging command current limit");
    }

    int64_t maximumDischargingCurrent = 0;
    err = aProvider->ReadScalarValue(Attributes::MaximumDischargeCurrent::Id, maximumDischargingCurrent);
    const bool maximumDischargeCurrentStored = err == CHIP_NO_ERROR && maximumDischargingCurrent >= kMinimumChargeCurrentLimit;
    if (!maximumDischargeCurrentStored && err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted discharging command current limit");
    }

    const bool chargingEnabled = chargingEnabledUntilStored && ShouldRestoreCommand(tempChargingEnabledUntil) &&
        minimumChargeCurrentStored && maximumChargeCurrentStored && tempMinimumChargeCurrent <= maximumChargingCurrent;
    const bool dischargingEnabled =
        dischargingEnabledUntilStored && ShouldRestoreCommand(tempDischargingEnabledUntil) && maximumDischargeCurrentStored;
    SupplyStateEnum supplyState = SupplyStateEnum::kDisabled;
    if (chargingEnabled && dischargingEnabled)
    {
        supplyState = SupplyStateEnum::kEnabled;
    }
    else if (chargingEnabled)
    {
        supplyState = SupplyStateEnum::kChargingEnabled;
    }
    else if (dischargingEnabled)
    {
        supplyState = SupplyStateEnum::kDischargingEnabled;
    }
    ReturnErrorOnFailure(SetSupplyState(supplyState));

    const chip::EndpointId endpointId = mDelegate->GetEndpointId();
    const DataModel::Nullable<uint32_t> disableTime(0);
    if (chargingEnabled)
    {
        LogErrorOnFailure(SetChargingEnabledUntil(tempChargingEnabledUntil));
        ReturnErrorOnFailure(SetMinimumChargeCurrent(tempMinimumChargeCurrent));
        mDelegate->mMaximumChargingCurrentLimitFromCommand = maximumChargingCurrent;
    }
    else
    {
        const bool chargingMigrationPending = HasPendingLegacyScalar(endpointId, Attributes::ChargingEnabledUntil::Id) ||
            HasPendingLegacyScalar(endpointId, Attributes::MinimumChargeCurrent::Id) ||
            HasPendingLegacyScalar(endpointId, Attributes::MaximumChargeCurrent::Id);
        // Repaired limits must not be paired with an old enabled deadline after a failed write,
        // unless legacy migration still holds uncopied keys that a later boot can complete.
        if (chargingEnabledUntilStored && !chargingMigrationPending)
        {
            const CHIP_ERROR deadlineError = aProvider->WriteScalarValue(Attributes::ChargingEnabledUntil::Id, disableTime);
            LogErrorOnFailure(deadlineError);
            if (deadlineError == CHIP_NO_ERROR)
            {
                LogErrorOnFailure(aProvider->WriteScalarValue(Attributes::MinimumChargeCurrent::Id, int64_t(0)));
                LogErrorOnFailure(aProvider->WriteScalarValue(Attributes::MaximumChargeCurrent::Id, int64_t(0)));
            }
        }
        LogErrorOnFailure(SetChargingEnabledUntil(disableTime));
        LogErrorOnFailure(SetMinimumChargeCurrent(0));
        mDelegate->mMaximumChargingCurrentLimitFromCommand = 0;
    }

    if (dischargingEnabled)
    {
        LogErrorOnFailure(SetDischargingEnabledUntil(tempDischargingEnabledUntil));
        mDelegate->mMaximumDischargingCurrentLimitFromCommand = maximumDischargingCurrent;
    }
    else
    {
        const bool dischargingMigrationPending = HasPendingLegacyScalar(endpointId, Attributes::DischargingEnabledUntil::Id) ||
            HasPendingLegacyScalar(endpointId, Attributes::MaximumDischargeCurrent::Id);
        if (dischargingEnabledUntilStored && !dischargingMigrationPending)
        {
            const CHIP_ERROR deadlineError = aProvider->WriteScalarValue(Attributes::DischargingEnabledUntil::Id, disableTime);
            LogErrorOnFailure(deadlineError);
            if (deadlineError == CHIP_NO_ERROR)
            {
                LogErrorOnFailure(aProvider->WriteScalarValue(Attributes::MaximumDischargeCurrent::Id, int64_t(0)));
            }
        }
        LogErrorOnFailure(SetDischargingEnabledUntil(disableTime));
        mDelegate->mMaximumDischargingCurrentLimitFromCommand = 0;
    }

    // Restore UserMaximumChargeCurrent value - via Instance (which owns the data)
    int64_t tempUserMaximumChargeCurrent;
    err = aProvider->ReadScalarValue(Attributes::UserMaximumChargeCurrent::Id, tempUserMaximumChargeCurrent);
    if (err == CHIP_NO_ERROR)
    {
        if (tempUserMaximumChargeCurrent >= 0)
        {
            ChipLogDetail(AppServer, "EVSE: successfully loaded UserMaximumChargeCurrent from NVM");
            ReturnErrorOnFailure(SetUserMaximumChargeCurrent(tempUserMaximumChargeCurrent));
            mDelegate->mUserMaximumChargeCurrentNeedsInitialization = false;
        }
        else
        {
            ChipLogError(AppServer, "EVSE: ignoring invalid persisted UserMaximumChargeCurrent");
            ReturnErrorOnFailure(mDelegate->InitializeUserMaximumChargeCurrent());
        }
    }
    else if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        if (HasPendingLegacyScalar(endpointId, Attributes::UserMaximumChargeCurrent::Id))
        {
            ChipLogError(AppServer, "EVSE: deferring UserMaximumChargeCurrent default while legacy migration is pending");
            mDelegate->mUserMaximumChargeCurrentNeedsInitialization = false;
        }
        else
        {
            ReturnErrorOnFailure(mDelegate->InitializeUserMaximumChargeCurrent());
        }
    }
    else
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted UserMaximumChargeCurrent value");
    }

    // Restore RandomizationDelayWindow value - via Instance (which owns the data)
    uint32_t tempRandomizationDelayWindow;
    err = aProvider->ReadScalarValue(Attributes::RandomizationDelayWindow::Id, tempRandomizationDelayWindow);
    if (err == CHIP_NO_ERROR)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded RandomizationDelayWindow from NVM");
        LogErrorOnFailure(SetRandomizationDelayWindow(tempRandomizationDelayWindow));
    }
    else
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted RandomizationDelayWindow value");
    }

    // Restore ApproximateEVEfficiency value - via Instance (which owns the data)
    DataModel::Nullable<uint16_t> tempApproxEVEfficiency;
    err = aProvider->ReadScalarValue(Attributes::ApproximateEVEfficiency::Id, tempApproxEVEfficiency);
    if (err == CHIP_NO_ERROR)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded ApproximateEVEfficiency from NVM");
        LogErrorOnFailure(SetApproximateEVEfficiency(tempApproxEVEfficiency));
    }
    else
    {
        ChipLogError(AppServer, "EVSE: Unable to restore persisted ApproximateEVEfficiency value");
    }

    // The restored command limits are only applied once the effective limits are recomputed
    mDelegate->ComputeMaxChargeCurrentLimit();
    mDelegate->ComputeMaxDischargeCurrentLimit();

    return CHIP_NO_ERROR; // It is ok to have no value loaded here
}

CHIP_ERROR EnergyEvseManager::Init()
{
    ReturnErrorOnFailure(Instance::Init());

    // The cluster is now registered, so every failure below must call Shutdown() to unregister it,
    // as the caller destroys this object on failure.

    // Set up the EnergyEvseTargetsStore and persistent storage delegate
    EnergyEvseDelegate * dg = GetDelegate();
    if (dg == nullptr)
    {
        ChipLogError(AppServer, "EVSE: no delegate");
        Shutdown();
        return CHIP_ERROR_UNINITIALIZED;
    }
    dg->SetInstance(this);

    EvseTargetsDelegate * targetsStore = dg->GetEvseTargetsDelegate();
    if (targetsStore == nullptr)
    {
        ChipLogError(AppServer, "EVSE: no targets delegate");
        Shutdown();
        return CHIP_ERROR_UNINITIALIZED;
    }

    ReturnErrorOnFailure(targetsStore->Init(&Server::GetInstance().GetPersistentStorage()), Shutdown());
    ReturnErrorOnFailure(LoadPersistentValues(), Shutdown());

    return CHIP_NO_ERROR;
}

void EnergyEvseManager::Shutdown()
{
    EnergyEvseDelegate * dg = GetDelegate();
    if (dg)
    {
        // A pending enable deadline timer would otherwise fire with no instance linked
        dg->CancelActiveTimers();
        dg->SetInstance(nullptr);
        EvseTargetsDelegate * targetsStore = dg->GetEvseTargetsDelegate();
        if (targetsStore)
        {
            targetsStore->Shutdown();
        }
    }
    Instance::Shutdown();
}
