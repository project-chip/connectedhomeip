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

#pragma once

#include <app/SafeAttributePersistenceProvider.h>
#include <app/clusters/energy-evse-server/EvseStorage.h>

namespace chip::app::Clusters::EnergyEvse {

/// Migrates legacy scalar keys, preserving existing destination values.
/// Deletes a source key only after a successful destination write. Safe to retry after a failure.
/// The caller must bind destination to endpointId and hold the stack lock.
CHIP_ERROR MigrateEnergyEvseServerStorage(EndpointId endpointId, SafeAttributePersistenceProvider & source,
                                          EvseStorage & destination);

} // namespace chip::app::Clusters::EnergyEvse
