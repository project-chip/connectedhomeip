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

#include <app/clusters/commodity-metering-server/CodegenIntegration.h>
#include <data-model-providers/codegen/CodegenDataModelProvider.h>
#include <lib/support/CodeUtils.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace chip::app::Clusters::CommodityMetering {

CHIP_ERROR Instance::Init()
{
    VerifyOrReturnError(!mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);

    mCluster.Create(mEndpointId);
    CHIP_ERROR err = CodegenDataModelProvider::Instance().Registry().Register(mCluster.Registration());
    if (err != CHIP_NO_ERROR)
    {
        mCluster.Destroy();
    }
    return err;
}

void Instance::Shutdown()
{
    VerifyOrReturn(mCluster.IsConstructed());
    if (mCluster.Registration().IsRegistered())
    {
        LogErrorOnFailure(CodegenDataModelProvider::Instance().Registry().Unregister(&mCluster.Cluster()));
    }
    mCluster.Destroy();
}

const DataModel::Nullable<DataModel::List<Structs::MeteredQuantityStruct::Type>> & Instance::GetMeteredQuantity() const
{
    static const DataModel::Nullable<DataModel::List<Structs::MeteredQuantityStruct::Type>> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetMeteredQuantity() : kNoValue;
}

const DataModel::Nullable<uint32_t> & Instance::GetMeteredQuantityTimestamp() const
{
    static const DataModel::Nullable<uint32_t> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetMeteredQuantityTimestamp() : kNoValue;
}

const DataModel::Nullable<Globals::TariffUnitEnum> & Instance::GetTariffUnit() const
{
    static const DataModel::Nullable<Globals::TariffUnitEnum> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetTariffUnit() : kNoValue;
}

const DataModel::Nullable<uint16_t> & Instance::GetMaximumMeteredQuantities() const
{
    static const DataModel::Nullable<uint16_t> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetMaximumMeteredQuantities() : kNoValue;
}

CHIP_ERROR Instance::SetMeteredQuantity(const DataModel::Nullable<DataModel::List<Structs::MeteredQuantityStruct::Type>> & value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetMeteredQuantity(value);
}

CHIP_ERROR Instance::SetMeteredQuantityTimestamp(DataModel::Nullable<uint32_t> value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetMeteredQuantityTimestamp(value);
}

CHIP_ERROR Instance::SetTariffUnit(DataModel::Nullable<Globals::TariffUnitEnum> value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetTariffUnit(value);
}

CHIP_ERROR Instance::SetMaximumMeteredQuantities(DataModel::Nullable<uint16_t> value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetMaximumMeteredQuantities(value);
}

} // namespace chip::app::Clusters::CommodityMetering

// Applications instantiate and register the cluster themselves, so codegen has nothing to do.
void MatterCommodityMeteringClusterInitCallback(EndpointId) {}
void MatterCommodityMeteringClusterShutdownCallback(EndpointId, MatterClusterShutdownType) {}

// Legacy callback stubs
void MatterCommodityMeteringPluginServerInitCallback() {}
void MatterCommodityMeteringPluginServerShutdownCallback() {}
