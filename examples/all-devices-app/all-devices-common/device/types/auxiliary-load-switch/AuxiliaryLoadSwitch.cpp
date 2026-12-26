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

#include "AuxiliaryLoadSwitch.h"

#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <devices/Types.h>
#include <lib/support/CodeUtils.h>

using namespace chip::app::Clusters;

namespace chip::app {

namespace {
const ClusterId kClientClusters[] = { OnOff::Id };
} // namespace

AuxiliaryLoadSwitch::AuxiliaryLoadSwitch(const Context & context) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kAuxiliaryLoadSwitch, 1)), mContext(context)
{}

CHIP_ERROR AuxiliaryLoadSwitch::Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider,
                                         EndpointComposition composition)
{
    VerifyOrReturnError(mEndpointId == kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    DeviceRegistrationTransaction transaction(*this, provider);

    ReturnErrorOnFailure(RegisterDescriptor(endpoint, provider, composition));

    mBooleanStateCluster.Create(endpoint);
    ReturnErrorOnFailure(provider.AddCluster(mBooleanStateCluster.Registration()));

    mBindingCluster.Create(
        BindingCluster::Context{
            .bindingTable    = mContext.bindingTable,
            .bindingManager  = mContext.bindingManager,
            .platformManager = mContext.platformManager,
        },
        endpoint);
    ReturnErrorOnFailure(provider.AddCluster(mBindingCluster.Registration()));

    ReturnErrorOnFailure(provider.AddEndpoint(mEndpointRegistration));
    transaction.Commit();
    return CHIP_NO_ERROR;
}

void AuxiliaryLoadSwitch::Unregister(CodeDrivenDataModelProvider & provider)
{
    UnregisterDescriptor(provider);
    if (mBindingCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mBindingCluster.Cluster()));
        mBindingCluster.Destroy();
    }
    if (mBooleanStateCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mBooleanStateCluster.Cluster()));
        mBooleanStateCluster.Destroy();
    }
}

CHIP_ERROR AuxiliaryLoadSwitch::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    return out.ReferenceExisting(Span<const ClusterId>(kClientClusters));
}

CHIP_ERROR AuxiliaryLoadSwitch::SendOn()
{
    VerifyOrReturnError(mEndpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    return mContext.bindingHandler.DispatchSimple(mEndpointId, OnOff::Commands::On::Type{});
}

CHIP_ERROR AuxiliaryLoadSwitch::SendOff()
{
    VerifyOrReturnError(mEndpointId != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    return mContext.bindingHandler.DispatchSimple(mEndpointId, OnOff::Commands::Off::Type{});
}

} // namespace chip::app
