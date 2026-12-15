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

#include "OnOffSensor.h"

#include <app/clusters/bindings/BindingManager.h>
#include <app/clusters/bindings/binding-table.h>
#include <clusters/Identify/Commands.h>
#include <clusters/Identify/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <devices/Types.h>
#include <platform/PlatformManager.h>

using namespace chip::app::Clusters;

namespace chip::app {

namespace {
const ClusterId kClientClusters[] = { Identify::Id, OnOff::Id };
} // namespace

OnOffSensor::OnOffSensor(const Context & context, IdentifyDelegate & identifyDelegate) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kOnOffSensor, 1)), mContext(context),
    mIdentifyDelegate(identifyDelegate)
{}

CHIP_ERROR OnOffSensor::Register(chip::EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition)
{
    VerifyOrReturnError(mEndpointId == kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    DeviceRegistrationTransaction transaction(*this, provider);

    ReturnErrorOnFailure(RegisterDescriptor(endpoint, provider, composition));

    mIdentifyCluster.Create(IdentifyCluster::Config(endpoint, mContext.timerDelegate).WithDelegate(&mIdentifyDelegate));
    ReturnErrorOnFailure(provider.AddCluster(mIdentifyCluster.Registration()));

    mBindingCluster.Create(
        BindingCluster::Context{
            .bindingTable    = mContext.bindingTable,
            .bindingManager  = mContext.bindingManager,
            .platformManager = mContext.platformManager,
        },
        endpoint);
    ReturnErrorOnFailure(provider.AddCluster(mBindingCluster.Registration()));

    ReturnErrorOnFailure(RegisterOptionalClusters(endpoint, provider));
    ReturnErrorOnFailure(provider.AddEndpoint(mEndpointRegistration));
    transaction.Commit();
    return CHIP_NO_ERROR;
}

void OnOffSensor::Unregister(CodeDrivenDataModelProvider & provider)
{
    UnregisterDescriptor(provider);
    UnregisterOptionalClusters(provider);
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

CHIP_ERROR OnOffSensor::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    return out.ReferenceExisting(Span<const ClusterId>(kClientClusters));
}

template <typename CommandType>
CHIP_ERROR OnOffSensor::SendCommand(const CommandType & command, const BindingCommandOptions & options)
{
    VerifyOrReturnError(mEndpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    return mContext.bindingHandler.DispatchSimple(mEndpointId, command, options);
}

CHIP_ERROR OnOffSensor::SendOn(const BindingCommandOptions & options)
{
    return SendCommand(OnOff::Commands::On::Type{}, options);
}

CHIP_ERROR OnOffSensor::SendOff(const BindingCommandOptions & options)
{
    return SendCommand(OnOff::Commands::Off::Type{}, options);
}

CHIP_ERROR OnOffSensor::SendToggle(const BindingCommandOptions & options)
{
    return SendCommand(OnOff::Commands::Toggle::Type{}, options);
}

CHIP_ERROR OnOffSensor::SendIdentify(uint16_t identifyTimeSeconds, const BindingCommandOptions & options)
{
    return SendCommand(Identify::Commands::Identify::Type{ .identifyTime = identifyTimeSeconds }, options);
}

} // namespace chip::app
