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

#include "ControlBridge.h"

#include <clusters/ColorControl/Ids.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Ids.h>
#include <clusters/IlluminanceMeasurement/Ids.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OccupancySensing/Ids.h>
#include <clusters/OnOff/Ids.h>
#include <clusters/ScenesManagement/Ids.h>
#include <devices/Types.h>

#include <utility>

using namespace chip::app::Clusters;

namespace chip::app {

namespace {
constexpr size_t kMaxClientClusters = 8;
} // namespace

ControlBridge::ControlBridge(const Config & config) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kControlBridge, 1)), mConfig(config)
{}

CHIP_ERROR ControlBridge::Register(chip::EndpointId endpoint, CodeDrivenDataModelProvider & provider,
                                   EndpointComposition composition)
{
    VerifyOrReturnError(mEndpointId == kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    DeviceRegistrationTransaction transaction(*this, provider);

    ReturnErrorOnFailure(RegisterDescriptor(endpoint, provider, composition));

    mIdentifyCluster.Create(IdentifyCluster::Config(endpoint, mConfig.timerDelegate));
    ReturnErrorOnFailure(provider.AddCluster(mIdentifyCluster.Registration()));

    mBindingCluster.Create(
        BindingCluster::Context{
            .bindingTable    = mConfig.bindingTable,
            .bindingManager  = mConfig.bindingManager,
            .platformManager = mConfig.platformManager,
        },
        endpoint);
    ReturnErrorOnFailure(provider.AddCluster(mBindingCluster.Registration()));

    ReturnErrorOnFailure(provider.AddEndpoint(mEndpointRegistration));

    transaction.Commit();
    return CHIP_NO_ERROR;
}

void ControlBridge::Unregister(CodeDrivenDataModelProvider & provider)
{
    UnregisterDescriptor(provider);
    if (mBindingCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mBindingCluster.Cluster()));
        mBindingCluster.Destroy();
    }
    if (mIdentifyCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mIdentifyCluster.Cluster()));
        mIdentifyCluster.Destroy();
    }
}

CHIP_ERROR ControlBridge::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    static constexpr ClusterId kCandidates[] = {
        Identify::Id,
        Groups::Id,
        OnOff::Id,
        LevelControl::Id,
        ScenesManagement::Id,
        ColorControl::Id,
        IlluminanceMeasurement::Id,
        OccupancySensing::Id,
    };
    static_assert(MATTER_ARRAY_SIZE(kCandidates) == kMaxClientClusters);

    ReturnErrorOnFailure(out.EnsureAppendCapacity(kMaxClientClusters));
    for (ClusterId clusterId : kCandidates)
    {
        if (IsEnabledClientCluster(clusterId))
        {
            ReturnErrorOnFailure(out.Append(clusterId));
        }
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR ControlBridge::Dispatch(Platform::UniquePtr<BindingCommand> command)
{
    VerifyOrReturnError(mEndpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(command != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(IsEnabledClientCluster(command->GetClusterId()), CHIP_ERROR_INVALID_ARGUMENT);
    return mConfig.bindingHandler.Dispatch(mEndpointId, std::move(command));
}

bool ControlBridge::IsEnabledClientCluster(ClusterId clusterId) const
{
    switch (clusterId)
    {
    case Identify::Id:
    case Groups::Id:
    case OnOff::Id:
    case LevelControl::Id:
    case ScenesManagement::Id:
    case ColorControl::Id:
        return true;
    case IlluminanceMeasurement::Id:
        return mConfig.withIlluminanceMeasurementClient;
    case OccupancySensing::Id:
        return mConfig.withOccupancySensingClient;
    default:
        return false;
    }
}

} // namespace chip::app
