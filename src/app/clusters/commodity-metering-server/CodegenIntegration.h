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

#pragma once

#include <app/clusters/commodity-metering-server/CommodityMeteringCluster.h>
#include <app/server-cluster/ServerClusterInterfaceRegistry.h>

namespace chip::app::Clusters::CommodityMetering {

/// Owns a CommodityMeteringCluster and registers it with the codegen data model provider.
///
/// Kept for applications written before the cluster became code driven.
class Instance
{
public:
    explicit Instance(EndpointId endpointId) : mEndpointId(endpointId) {}
    ~Instance() { Shutdown(); }

    Instance(const Instance &)             = delete;
    Instance & operator=(const Instance &) = delete;

    /// Creates and registers the cluster. Call after the endpoint is initialized.
    CHIP_ERROR Init();
    /// Unregisters and destroys the cluster. Doing this more than once is a no-op.
    void Shutdown();

    // Before Init() and after Shutdown(), getters return null and setters return CHIP_ERROR_INCORRECT_STATE.
    const DataModel::Nullable<DataModel::List<Structs::MeteredQuantityStruct::Type>> & GetMeteredQuantity() const;
    const DataModel::Nullable<uint32_t> & GetMeteredQuantityTimestamp() const;
    const DataModel::Nullable<Globals::TariffUnitEnum> & GetTariffUnit() const;
    const DataModel::Nullable<uint16_t> & GetMaximumMeteredQuantities() const;

    CHIP_ERROR SetMeteredQuantity(const DataModel::Nullable<DataModel::List<Structs::MeteredQuantityStruct::Type>> & value);
    CHIP_ERROR SetMeteredQuantityTimestamp(DataModel::Nullable<uint32_t> value);
    CHIP_ERROR SetTariffUnit(DataModel::Nullable<Globals::TariffUnitEnum> value);
    CHIP_ERROR SetMaximumMeteredQuantities(DataModel::Nullable<uint16_t> value);

private:
    const EndpointId mEndpointId;
    LazyRegisteredServerCluster<CommodityMeteringCluster> mCluster;
};

} // namespace chip::app::Clusters::CommodityMetering
