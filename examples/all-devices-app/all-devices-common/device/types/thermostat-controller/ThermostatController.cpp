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

#include "ThermostatController.h"

#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Ids.h>
#include <clusters/ScenesManagement/Ids.h>
#include <clusters/Thermostat/Ids.h>
#include <devices/Types.h>
#include <lib/support/CodeUtils.h>

#include <utility>

using namespace chip::app::Clusters;

namespace chip {
namespace app {

ThermostatController::ThermostatController(const Config & config) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kThermostatController, 1)), mConfig(config)
{}

CHIP_ERROR ThermostatController::Register(chip::EndpointId endpoint, CodeDrivenDataModelProvider & provider,
                                          EndpointComposition composition)
{
    VerifyOrReturnError(mEndpointId == kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    DeviceRegistrationTransaction transaction(*this, provider);

    ReturnErrorOnFailure(RegisterDescriptor(endpoint, provider, composition));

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

void ThermostatController::Unregister(CodeDrivenDataModelProvider & provider)
{
    UnregisterDescriptor(provider);
    if (mBindingCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mBindingCluster.Cluster()));
        mBindingCluster.Destroy();
    }
}

CHIP_ERROR ThermostatController::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    ReturnErrorOnFailure(out.EnsureAppendCapacity(4));
    ReturnErrorOnFailure(out.Append(Thermostat::Id));
    if (mConfig.withIdentifyClient)
    {
        ReturnErrorOnFailure(out.Append(Identify::Id));
    }
    if (mConfig.withGroupsClient)
    {
        ReturnErrorOnFailure(out.Append(Groups::Id));
    }
    if (mConfig.withScenesManagementClient)
    {
        ReturnErrorOnFailure(out.Append(ScenesManagement::Id));
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR ThermostatController::Dispatch(Platform::UniquePtr<BindingCommand> command)
{
    VerifyOrReturnError(mEndpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(command != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(IsEnabledClientCluster(command->GetClusterId()), CHIP_ERROR_INVALID_ARGUMENT);
    return mConfig.bindingHandler.Dispatch(mEndpointId, std::move(command));
}

bool ThermostatController::IsEnabledClientCluster(ClusterId clusterId) const
{
    switch (clusterId)
    {
    case Thermostat::Id:
        return true;
    case Identify::Id:
        return mConfig.withIdentifyClient;
    case Groups::Id:
        return mConfig.withGroupsClient;
    case ScenesManagement::Id:
        return mConfig.withScenesManagementClient;
    default:
        return false;
    }
}

} // namespace app
} // namespace chip
