/*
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

#include <app/clusters/energy-evse-server/MigrateEnergyEvseServerStorage.h>
#include <clusters/EnergyEvse/Attributes.h>
#include <clusters/EnergyEvse/ClusterId.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app::Clusters::EnergyEvse {
namespace {

template <typename T>
CHIP_ERROR CopyScalar(EndpointId endpointId, AttributeId attributeId, SafeAttributePersistenceProvider & source,
                      EvseStorage & destination)
{
    T value;
    ConcreteAttributePath path(endpointId, Id, attributeId);
    CHIP_ERROR err = destination.ReadScalarValue(attributeId, value);
    if (err == CHIP_NO_ERROR)
    {
        // Finish cleaning up a valid legacy key after a prior copy whose delete failed,
        // without overwriting the existing destination or deleting malformed legacy data.
        T sourceValue;
        err = source.ReadScalarValue(path, sourceValue);
        if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
        {
            return CHIP_NO_ERROR;
        }
        ReturnErrorOnFailure(err);
        return source.SafeDeleteValue(path);
    }
    VerifyOrReturnError(err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND, err);
    err = source.ReadScalarValue(path, value);
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(err);
    ReturnErrorOnFailure(destination.WriteScalarValue(attributeId, value));
    return source.SafeDeleteValue(path);
}

template <typename T>
void MigrateScalar(EndpointId endpointId, AttributeId attributeId, SafeAttributePersistenceProvider & source,
                   EvseStorage & destination, CHIP_ERROR & result)
{
    const CHIP_ERROR err = CopyScalar<T>(endpointId, attributeId, source, destination);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "EVSE: failed to migrate endpoint %u attribute " ChipLogFormatMEI ": %" CHIP_ERROR_FORMAT,
                     endpointId, ChipLogValueMEI(attributeId), err.Format());
        result = CHIP_ERROR_HAD_FAILURES;
    }
}

} // namespace

CHIP_ERROR MigrateEnergyEvseServerStorage(EndpointId endpointId, SafeAttributePersistenceProvider & source,
                                          EvseStorage & destination)
{
    CHIP_ERROR result = CHIP_NO_ERROR;
    MigrateScalar<uint32_t>(endpointId, Attributes::ChargingEnabledUntil::Id, source, destination, result);
    MigrateScalar<uint32_t>(endpointId, Attributes::DischargingEnabledUntil::Id, source, destination, result);
    MigrateScalar<int64_t>(endpointId, Attributes::MinimumChargeCurrent::Id, source, destination, result);
    MigrateScalar<int64_t>(endpointId, Attributes::MaximumChargeCurrent::Id, source, destination, result);
    MigrateScalar<int64_t>(endpointId, Attributes::MaximumDischargeCurrent::Id, source, destination, result);
    MigrateScalar<int64_t>(endpointId, Attributes::UserMaximumChargeCurrent::Id, source, destination, result);
    MigrateScalar<uint32_t>(endpointId, Attributes::RandomizationDelayWindow::Id, source, destination, result);
    MigrateScalar<uint16_t>(endpointId, Attributes::ApproximateEVEfficiency::Id, source, destination, result);
    MigrateScalar<uint32_t>(endpointId, Attributes::SessionID::Id, source, destination, result);
    return result;
}

} // namespace chip::app::Clusters::EnergyEvse
