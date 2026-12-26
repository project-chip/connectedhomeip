/*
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
#include <device/types/residual-current-circuit-breaker/ResidualCurrentCircuitBreaker.h>

#include <devices/Types.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app {

ResidualCurrentCircuitBreaker::ResidualCurrentCircuitBreaker(const Context & context, const Delegates & delegates,
                                                             const Config & config) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kResidualCurrentCircuitBreaker, 1)),
    mContext(context), mDelegates(delegates), mConfig(config)
{}

CHIP_ERROR ResidualCurrentCircuitBreaker::Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider,
                                                   EndpointComposition composition)
{
    VerifyOrReturnError(mEndpointId == kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    DeviceRegistrationTransaction transaction(*this, provider);

    ReturnErrorOnFailure(RegisterDescriptor(endpoint, provider, composition));

    mUserLabelCluster.Create(endpoint,
                             Clusters::UserLabelCluster::Context{ .deviceInfoProvider = mContext.deviceInfoProvider,
                                                                  .fabricTable        = mContext.fabricTable });
    ReturnErrorOnFailure(provider.AddCluster(mUserLabelCluster.Registration()));

    BitMask<Clusters::PowerTopology::Feature> powerTopologyFeatures = mConfig.powerTopologyFeatures;
    powerTopologyFeatures.Set(Clusters::PowerTopology::Feature::kElectricalCircuit);
    mPowerTopologyCluster.Create(Clusters::PowerTopology::PowerTopologyCluster::Config{
        .endpointId         = endpoint,
        .delegate           = mDelegates.powerTopology,
        .features           = powerTopologyFeatures,
        .fabricTable        = &mContext.fabricTable,
        .circuitNodeStorage = &mContext.circuitNodeStorage,
    });
    ReturnErrorOnFailure(provider.AddCluster(mPowerTopologyCluster.Registration()));

    ElectricalProtectionAlarmClusterT::StartupConfiguration alarmConfig = mConfig.electricalProtectionAlarm;
    alarmConfig.featureMap.Set(Clusters::ElectricalProtectionAlarm::Feature::kResidualCurrent);
    alarmConfig.supported.Set(Clusters::ElectricalProtectionAlarm::AlarmBitmap::kResidualCurrentFault);
    mElectricalProtectionAlarmCluster.Create(endpoint, alarmConfig);
    ReturnErrorOnFailure(provider.AddCluster(mElectricalProtectionAlarmCluster.Registration()));

    ReturnErrorOnFailure(RegisterOptionalClusters(endpoint, provider));

    ReturnErrorOnFailure(provider.AddEndpoint(mEndpointRegistration));

    transaction.Commit();
    return CHIP_NO_ERROR;
}

void ResidualCurrentCircuitBreaker::Unregister(CodeDrivenDataModelProvider & provider)
{
    UnregisterDescriptor(provider);

    UnregisterOptionalClusters(provider);

    if (mElectricalProtectionAlarmCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mElectricalProtectionAlarmCluster.Cluster()));
        mElectricalProtectionAlarmCluster.Destroy();
    }
    if (mPowerTopologyCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mPowerTopologyCluster.Cluster()));
        mPowerTopologyCluster.Destroy();
    }
    if (mUserLabelCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mUserLabelCluster.Cluster()));
        mUserLabelCluster.Destroy();
    }
}

} // namespace chip::app
