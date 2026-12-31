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
#include <app/persistence/AttributePersistenceMigration.h>
#include <clusters/EnergyEvse/Attributes.h>
#include <clusters/EnergyEvse/ClusterId.h>

namespace chip {
namespace app {
namespace Clusters {
namespace EnergyEvse {

CHIP_ERROR MigrateEnergyEvseServerStorage(EndpointId endpointId, SafeAttributePersistenceProvider & safeProvider,
                                          AttributePersistenceProvider & dstProvider)
{
    static constexpr AttrMigrationData attributesToUpdate[] = {
        { Attributes::ChargingEnabledUntil::Id, sizeof(uint32_t), true /* isScalar */ },
        { Attributes::DischargingEnabledUntil::Id, sizeof(uint32_t), true /* isScalar */ },
        { Attributes::MinimumChargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::MaximumChargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::MaximumDischargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::UserMaximumChargeCurrent::Id, sizeof(int64_t), true /* isScalar */ },
        { Attributes::RandomizationDelayWindow::Id, sizeof(uint32_t), true /* isScalar */ },
        { Attributes::ApproximateEVEfficiency::Id, sizeof(uint16_t), true /* isScalar */ },
        { Attributes::SessionID::Id, sizeof(uint32_t), true /* isScalar */ },
    };
    static constexpr size_t kBufferSize = MaxAttrMigrationValueSize(attributesToUpdate);
    static_assert(kBufferSize > 0, "All migration attributes have zero valueSize");
    uint8_t attributeBuffer[kBufferSize] = {};
    MutableByteSpan buffer(attributeBuffer);

    return MigrateFromSafeToAttributePersistenceProvider(safeProvider, dstProvider, { endpointId, EnergyEvse::Id },
                                                         Span(attributesToUpdate), buffer);
}

} // namespace EnergyEvse
} // namespace Clusters
} // namespace app
} // namespace chip
