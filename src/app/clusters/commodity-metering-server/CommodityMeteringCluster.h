/**
 *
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

#include <app/data-model-provider/MetadataTypes.h>
#include <app/data-model/Nullable.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <clusters/CommodityMetering/Attributes.h>
#include <clusters/CommodityMetering/Metadata.h>
#include <clusters/CommodityMetering/Structs.h>
#include <lib/core/CHIPError.h>

namespace chip::app::Clusters {

class CommodityMeteringCluster : public DefaultServerCluster
{
public:
    explicit CommodityMeteringCluster(EndpointId endpointId);
    ~CommodityMeteringCluster() override;

    // mMeteredQuantity owns heap-allocated buffers; copying would shallow-copy those pointers and double-free.
    CommodityMeteringCluster(const CommodityMeteringCluster &)             = delete;
    CommodityMeteringCluster & operator=(const CommodityMeteringCluster &) = delete;

    // --- ServerClusterInterface overrides ---
    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;
    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    /**
     * Gets the current metered quantity data.
     *
     * @warning Returned references are only valid until:
     *          - Next call to SetMeteredQuantity()
     *          - Cluster destruction
     *
     * @warning Not thread-safe - caller must ensure external synchronization
     *
     * @return Reference to internal state. Do not store long-term.
     */
    const DataModel::Nullable<DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>> & GetMeteredQuantity() const
    {
        return mMeteredQuantity;
    }
    const DataModel::Nullable<uint32_t> & GetMeteredQuantityTimestamp() const { return mMeteredQuantityTimestamp; }
    const DataModel::Nullable<Globals::TariffUnitEnum> & GetTariffUnit() const { return mTariffUnit; }
    const DataModel::Nullable<uint16_t> & GetMaximumMeteredQuantities() const { return mMaximumMeteredQuantities; }

    // Internal Application API to set attribute values
    CHIP_ERROR
    SetMeteredQuantity(const DataModel::Nullable<DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>> & value);
    CHIP_ERROR SetMeteredQuantityTimestamp(DataModel::Nullable<uint32_t> value);
    CHIP_ERROR SetTariffUnit(DataModel::Nullable<Globals::TariffUnitEnum> value);
    CHIP_ERROR SetMaximumMeteredQuantities(DataModel::Nullable<uint16_t> value);

private:
    DataModel::Nullable<DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>> mMeteredQuantity;
    DataModel::Nullable<uint32_t> mMeteredQuantityTimestamp;
    DataModel::Nullable<Globals::TariffUnitEnum> mTariffUnit;
    DataModel::Nullable<uint16_t> mMaximumMeteredQuantities;
};

} // namespace chip::app::Clusters
