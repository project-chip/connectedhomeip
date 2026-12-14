/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <app/clusters/energy-evse-server/MigrateEnergyEvseServerStorage.h>
#include <app/persistence/AttributePersistence.h>
#include <app/persistence/AttributePersistenceMigration.h>
#include <clusters/EnergyEvse/Attributes.h>
#include <clusters/EnergyEvse/ClusterId.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {
namespace Clusters {
namespace EnergyEvse {
namespace {

CHIP_ERROR MigrateUserMaximumChargeCurrent(EndpointId endpointId, SafeAttributePersistenceProvider & safeProvider,
                                           AttributePersistenceProvider & dstProvider, bool * migrationPending)
{
    if (migrationPending != nullptr)
    {
        *migrationPending = false;
    }

    const ConcreteAttributePath path(endpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id);
    uint8_t existingAttributeBuffer[sizeof(int64_t)] = {};
    MutableByteSpan existingAttributeSpan(existingAttributeBuffer);
    CHIP_ERROR destinationReadErr = dstProvider.ReadValue(path, existingAttributeSpan);
    if (destinationReadErr == CHIP_NO_ERROR || destinationReadErr == CHIP_ERROR_BUFFER_TOO_SMALL)
    {
        return CHIP_NO_ERROR;
    }
    if (destinationReadErr != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        if (migrationPending != nullptr)
        {
            *migrationPending = true;
        }
        ChipLogError(DataManagement,
                     "AttributeMigration: Error reading Attribute '" ChipLogFormatMEI "' from cluster '" ChipLogFormatMEI
                     "' (err=%" CHIP_ERROR_FORMAT ")",
                     ChipLogValueMEI(Attributes::UserMaximumChargeCurrent::Id), ChipLogValueMEI(EnergyEvse::Id),
                     destinationReadErr.Format());
        return destinationReadErr;
    }

    int64_t value  = 0;
    CHIP_ERROR err = safeProvider.ReadScalarValue(path, value);
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        return CHIP_NO_ERROR;
    }
    if (err != CHIP_NO_ERROR)
    {
        if (migrationPending != nullptr)
        {
            *migrationPending = true;
        }
        ChipLogError(DataManagement,
                     "AttributeMigration: Error reading SafeAttribute '" ChipLogFormatMEI "' from cluster '" ChipLogFormatMEI
                     "' (err=%" CHIP_ERROR_FORMAT ")",
                     ChipLogValueMEI(Attributes::UserMaximumChargeCurrent::Id), ChipLogValueMEI(EnergyEvse::Id), err.Format());
        return err;
    }

    AttributePersistence persistence(dstProvider);
    // Keep the legacy value until the destination write succeeds so failures remain retryable.
    err = persistence.StoreNativeEndianValue(path, value);
    if (err != CHIP_NO_ERROR)
    {
        if (migrationPending != nullptr)
        {
            *migrationPending = true;
        }
        ChipLogError(DataManagement,
                     "AttributeMigration: Error writing Attribute '" ChipLogFormatMEI "' from cluster '" ChipLogFormatMEI
                     "' (err=%" CHIP_ERROR_FORMAT ")",
                     ChipLogValueMEI(Attributes::UserMaximumChargeCurrent::Id), ChipLogValueMEI(EnergyEvse::Id), err.Format());
        return err;
    }

    err = safeProvider.SafeDeleteValue(path);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(DataManagement,
                     "AttributeMigration: Error deleting SafeAttribute '" ChipLogFormatMEI "' from cluster '" ChipLogFormatMEI
                     "' (err=%" CHIP_ERROR_FORMAT ")",
                     ChipLogValueMEI(Attributes::UserMaximumChargeCurrent::Id), ChipLogValueMEI(EnergyEvse::Id), err.Format());
    }
    return err;
}

} // namespace

CHIP_ERROR MigrateEnergyEvseServerStorage(EndpointId endpointId, SafeAttributePersistenceProvider & safeProvider,
                                          AttributePersistenceProvider & dstProvider,
                                          bool * userMaximumChargeCurrentMigrationPending)
{
    static constexpr AttrMigrationData attributesToUpdate[] = {
        { Attributes::ChargingEnabledUntil::Id, sizeof(uint32_t), true /* isScalar */ },
        { Attributes::DischargingEnabledUntil::Id, sizeof(uint32_t), true /* isScalar */ },
        { Attributes::MinimumChargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::MaximumChargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::MaximumDischargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::RandomizationDelayWindow::Id, sizeof(uint32_t), true /* isScalar */ },
        { Attributes::ApproximateEVEfficiency::Id, sizeof(uint16_t), true /* isScalar */ },
        { Attributes::SessionID::Id, sizeof(uint32_t), true /* isScalar */ },
    };
    static constexpr size_t kBufferSize = MaxAttrMigrationValueSize(attributesToUpdate);
    static_assert(kBufferSize > 0, "All migration attributes have zero valueSize");
    uint8_t attributeBuffer[kBufferSize] = {};
    MutableByteSpan buffer(attributeBuffer);

    CHIP_ERROR err = MigrateFromSafeToAttributePersistenceProvider(safeProvider, dstProvider, { endpointId, EnergyEvse::Id },
                                                                   Span(attributesToUpdate), buffer);
    CHIP_ERROR userMaximumChargeCurrentErr =
        MigrateUserMaximumChargeCurrent(endpointId, safeProvider, dstProvider, userMaximumChargeCurrentMigrationPending);

    return err == CHIP_NO_ERROR && userMaximumChargeCurrentErr == CHIP_NO_ERROR ? CHIP_NO_ERROR : CHIP_ERROR_HAD_FAILURES;
}

} // namespace EnergyEvse
} // namespace Clusters
} // namespace app
} // namespace chip
