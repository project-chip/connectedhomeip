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
#include <app/persistence/AttributePersistence.h>
#include <app/server/Server.h>
#include <platform/CHIPDeviceLayer.h>

#include <cstring>

using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::EnergyEvse;

namespace {

bool IsEnabledAtStartup(const chip::app::DataModel::Nullable<uint32_t> & enabledUntil)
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

} // namespace

CHIP_ERROR EnergyEvseManager::LoadPersistentValues()
{
    AttributePersistenceProvider * aProvider = GetCluster().GetAttributePersistenceProvider();
    if (aProvider == nullptr)
    {
        ChipLogError(AppServer, "GetAttributePersistenceProvider returned NULL");
        return CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE;
    }
    EndpointId aEndpointId = mDelegate->GetEndpointId();
    AttributePersistence persistence(*aProvider);

    // Restore ChargingEnabledUntil value - via Instance (which owns the data).
    // A fresh installation stays Disabled until an EnableCharging command is received.
    DataModel::Nullable<uint32_t> tempChargingEnabledUntil;
    bool chargingEnabledUntilStored =
        persistence.LoadNativeEndianValue(ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::ChargingEnabledUntil::Id),
                                          tempChargingEnabledUntil, DataModel::Nullable<uint32_t>());
    if (chargingEnabledUntilStored)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded ChargingEnabledUntil from NVM");
        LogErrorOnFailure(SetChargingEnabledUntil(tempChargingEnabledUntil));
    }

    // Restore DischargingEnabledUntil value - via Instance (which owns the data)
    DataModel::Nullable<uint32_t> tempDischargingEnabledUntil;
    bool dischargingEnabledUntilStored = persistence.LoadNativeEndianValue(
        ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::DischargingEnabledUntil::Id), tempDischargingEnabledUntil,
        DataModel::Nullable<uint32_t>());
    if (dischargingEnabledUntilStored)
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded DischargingEnabledUntil from NVM");
        LogErrorOnFailure(SetDischargingEnabledUntil(tempDischargingEnabledUntil));
    }

    const bool chargingEnabled    = chargingEnabledUntilStored && IsEnabledAtStartup(tempChargingEnabledUntil);
    const bool dischargingEnabled = dischargingEnabledUntilStored && IsEnabledAtStartup(tempDischargingEnabledUntil);
    if (chargingEnabled && dischargingEnabled)
    {
        ReturnErrorOnFailure(SetSupplyState(SupplyStateEnum::kEnabled));
    }
    else if (chargingEnabled)
    {
        ReturnErrorOnFailure(SetSupplyState(SupplyStateEnum::kChargingEnabled));
    }
    else if (dischargingEnabled)
    {
        ReturnErrorOnFailure(SetSupplyState(SupplyStateEnum::kDischargingEnabled));
    }

    int64_t tempMinimumChargeCurrent = 0;
    if (persistence.LoadNativeEndianValue(ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::MinimumChargeCurrent::Id),
                                          tempMinimumChargeCurrent, int64_t(0)))
    {
        ChipLogDetail(AppServer, "EVSE: successfully loaded MinimumChargeCurrent from NVM");
        ReturnErrorOnFailure(SetMinimumChargeCurrent(tempMinimumChargeCurrent));
    }

    // These keys hold the raw command limits, not the derived maximum-current
    // attributes. They are written only by the enable, disable, and expiry paths.
    int64_t maximumChargingCurrent = 0;
    if (persistence.LoadNativeEndianValue(ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::MaximumChargeCurrent::Id),
                                          maximumChargingCurrent, int64_t(0)))
    {
        VerifyOrReturnError(maximumChargingCurrent >= kMinimumChargeCurrentLimit, CHIP_ERROR_INVALID_ARGUMENT);
        mDelegate->mMaximumChargingCurrentLimitFromCommand = maximumChargingCurrent;
    }

    int64_t maximumDischargingCurrent = 0;
    if (persistence.LoadNativeEndianValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::MaximumDischargeCurrent::Id), maximumDischargingCurrent,
            int64_t(0)))
    {
        VerifyOrReturnError(maximumDischargingCurrent >= kMinimumChargeCurrentLimit, CHIP_ERROR_INVALID_ARGUMENT);
        mDelegate->mMaximumDischargingCurrentLimitFromCommand = maximumDischargingCurrent;
    }

    // A stored deadline that elapsed while the EVSE was off disables that mode, so clear its deadline and
    // current limits rather than restoring stale values.
    // A failed write leaves the expired deadline stored, which is restored as disabled again on the next boot.
    const DataModel::Nullable<uint32_t> disableTime(0);
    if (chargingEnabledUntilStored && !chargingEnabled)
    {
        LogErrorOnFailure(persistence.StoreNativeEndianValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::ChargingEnabledUntil::Id), disableTime));
        LogErrorOnFailure(SetChargingEnabledUntil(disableTime));
        LogErrorOnFailure(persistence.StoreNativeEndianValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::MinimumChargeCurrent::Id), int64_t(0)));
        LogErrorOnFailure(SetMinimumChargeCurrent(0));
        mDelegate->mMaximumChargingCurrentLimitFromCommand = 0;
        LogErrorOnFailure(persistence.StoreNativeEndianValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::MaximumChargeCurrent::Id), int64_t(0)));
    }
    if (dischargingEnabledUntilStored && !dischargingEnabled)
    {
        LogErrorOnFailure(persistence.StoreNativeEndianValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::DischargingEnabledUntil::Id), disableTime));
        LogErrorOnFailure(SetDischargingEnabledUntil(disableTime));
        mDelegate->mMaximumDischargingCurrentLimitFromCommand = 0;
        LogErrorOnFailure(persistence.StoreNativeEndianValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::MaximumDischargeCurrent::Id), int64_t(0)));
    }

    // UserMaximumChargeCurrent, RandomizationDelayWindow, and ApproximateEVEfficiency are restored by
    // EnergyEvseCluster::Startup(). A missing, wrong-size or negative UserMaximumChargeCurrent defaults to
    // CircuitCapacity. Other read errors keep the current value so a transient failure does not replace it.
    if (SupportsOptAttr(OptionalAttributes::kSupportsUserMaximumChargingCurrent))
    {
        uint8_t userMaximumBuffer[sizeof(int64_t)];
        MutableByteSpan userMaximumSpan(userMaximumBuffer);
        CHIP_ERROR err = aProvider->ReadValue(
            ConcreteAttributePath(aEndpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id), userMaximumSpan);
        int64_t storedUserMaximumChargeCurrent = -1;
        if (err == CHIP_NO_ERROR && userMaximumSpan.size() == sizeof(storedUserMaximumChargeCurrent))
        {
            memcpy(&storedUserMaximumChargeCurrent, userMaximumSpan.data(), sizeof(storedUserMaximumChargeCurrent));
        }

        if (err != CHIP_NO_ERROR && err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND && err != CHIP_ERROR_BUFFER_TOO_SMALL)
        {
            ChipLogError(AppServer, "EVSE: Unable to read persisted UserMaximumChargeCurrent: %" CHIP_ERROR_FORMAT, err.Format());
        }
        else if (storedUserMaximumChargeCurrent >= 0)
        {
            LogErrorOnFailure(SetUserMaximumChargeCurrent(storedUserMaximumChargeCurrent));
        }
        else
        {
            ReturnErrorOnFailure(mDelegate->InitializeUserMaximumChargeCurrent());
        }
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
