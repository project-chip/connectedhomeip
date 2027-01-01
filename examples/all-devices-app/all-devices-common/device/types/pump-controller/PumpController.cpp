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

#include "PumpController.h"

#include <clusters/FlowMeasurement/Ids.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Ids.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OnOff/Ids.h>
#include <clusters/PressureMeasurement/Ids.h>
#include <clusters/PumpConfigurationAndControl/Ids.h>
#include <clusters/ScenesManagement/Ids.h>
#include <clusters/TemperatureMeasurement/Ids.h>
#include <devices/Types.h>

#include <utility>

using namespace chip::app::Clusters;

namespace chip::app {

namespace {
constexpr size_t kMaxClientClusters = 9;
} // namespace

PumpController::PumpController(const Config & config) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kPumpController, 1)), mConfig(config)
{}

CHIP_ERROR PumpController::Register(chip::EndpointId endpoint, CodeDrivenDataModelProvider & provider,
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

void PumpController::Unregister(CodeDrivenDataModelProvider & provider)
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

CHIP_ERROR PumpController::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    static constexpr ClusterId kCandidates[] = {
        OnOff::Id,
        PumpConfigurationAndControl::Id,
        Identify::Id,
        Groups::Id,
        LevelControl::Id,
        ScenesManagement::Id,
        TemperatureMeasurement::Id,
        PressureMeasurement::Id,
        FlowMeasurement::Id,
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

CHIP_ERROR PumpController::Dispatch(Platform::UniquePtr<BindingCommand> command)
{
    VerifyOrReturnError(mEndpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(command != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(IsEnabledClientCluster(command->GetClusterId()), CHIP_ERROR_INVALID_ARGUMENT);
    return mConfig.bindingHandler.Dispatch(mEndpointId, std::move(command));
}

bool PumpController::IsEnabledClientCluster(ClusterId clusterId) const
{
    switch (clusterId)
    {
    case OnOff::Id:
    case PumpConfigurationAndControl::Id:
        return true;
    case Identify::Id:
        return mConfig.withIdentifyClient;
    case Groups::Id:
        return mConfig.withGroupsClient;
    case LevelControl::Id:
        return mConfig.withLevelControlClient;
    case ScenesManagement::Id:
        return mConfig.withScenesManagementClient;
    case TemperatureMeasurement::Id:
        return mConfig.withTemperatureMeasurementClient;
    case PressureMeasurement::Id:
        return mConfig.withPressureMeasurementClient;
    case FlowMeasurement::Id:
        return mConfig.withFlowMeasurementClient;
    default:
        return false;
    }
}

} // namespace chip::app
