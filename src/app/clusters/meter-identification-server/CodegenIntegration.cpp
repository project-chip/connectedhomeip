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

#include <app/clusters/meter-identification-server/CodegenIntegration.h>
#include <app/util/endpoint-config-api.h>
#include <data-model-providers/codegen/CodegenDataModelProvider.h>
#include <lib/support/CodeUtils.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace chip::app::Clusters::MeterIdentification {

CHIP_ERROR Instance::Init()
{
    VerifyOrReturnError(!mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);

    MeterIdentificationCluster::Config config;
    config.WithFeatures(mFeatures);
    if (emberAfContainsAttribute(mEndpointId, MeterIdentification::Id, Attributes::ProtocolVersion::Id))
    {
        config.WithProtocolVersion();
    }

    mCluster.Create(mEndpointId, config);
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
    LogErrorOnFailure(CodegenDataModelProvider::Instance().Registry().Unregister(&mCluster.Cluster()));
    mCluster.Destroy();
}

bool Instance::HasFeature(Feature feature) const
{
    return mCluster.IsConstructed() && mCluster.Cluster().HasFeature(feature);
}

const DataModel::Nullable<MeterTypeEnum> & Instance::GetMeterType() const
{
    static const DataModel::Nullable<MeterTypeEnum> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetMeterType() : kNoValue;
}

const DataModel::Nullable<CharSpan> & Instance::GetPointOfDelivery() const
{
    static const DataModel::Nullable<CharSpan> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetPointOfDelivery() : kNoValue;
}

const DataModel::Nullable<CharSpan> & Instance::GetMeterSerialNumber() const
{
    static const DataModel::Nullable<CharSpan> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetMeterSerialNumber() : kNoValue;
}

const DataModel::Nullable<CharSpan> & Instance::GetProtocolVersion() const
{
    static const DataModel::Nullable<CharSpan> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetProtocolVersion() : kNoValue;
}

const DataModel::Nullable<Globals::Structs::PowerThresholdStruct::Type> & Instance::GetPowerThreshold() const
{
    static const DataModel::Nullable<Globals::Structs::PowerThresholdStruct::Type> kNoValue;
    return mCluster.IsConstructed() ? mCluster.Cluster().GetPowerThreshold() : kNoValue;
}

CHIP_ERROR Instance::SetMeterType(const DataModel::Nullable<MeterTypeEnum> & value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetMeterType(value);
}

CHIP_ERROR Instance::SetPointOfDelivery(const DataModel::Nullable<CharSpan> & value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetPointOfDelivery(value);
}

CHIP_ERROR Instance::SetMeterSerialNumber(const DataModel::Nullable<CharSpan> & value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetMeterSerialNumber(value);
}

CHIP_ERROR Instance::SetProtocolVersion(const DataModel::Nullable<CharSpan> & value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetProtocolVersion(value);
}

CHIP_ERROR Instance::SetPowerThreshold(const DataModel::Nullable<Globals::Structs::PowerThresholdStruct::Type> & value)
{
    VerifyOrReturnError(mCluster.IsConstructed(), CHIP_ERROR_INCORRECT_STATE);
    return mCluster.Cluster().SetPowerThreshold(value);
}

} // namespace chip::app::Clusters::MeterIdentification

// Applications instantiate and register the cluster themselves, so codegen has nothing to do.
void MatterMeterIdentificationClusterInitCallback(EndpointId) {}
void MatterMeterIdentificationClusterShutdownCallback(EndpointId, MatterClusterShutdownType) {}

// Legacy callback stubs
void MatterMeterIdentificationPluginServerInitCallback() {}
void MatterMeterIdentificationPluginServerShutdownCallback() {}
