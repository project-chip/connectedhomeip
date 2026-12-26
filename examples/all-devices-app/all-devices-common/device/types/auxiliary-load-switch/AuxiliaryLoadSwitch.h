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

#pragma once

#include <app/clusters/bindings/BindingCluster.h>
#include <app/clusters/boolean-state-server/BooleanStateCluster.h>
#include <binding-handler/BindingHandler.h>
#include <device/api/SingleEndpoint.h>

namespace chip::app {

/**
 * Auxiliary Load Switch device type (0x0520).
 *
 * Reports the switch state through Boolean State and sends On/Off commands to the peers bound to this endpoint.
 * The two are independent here: subclasses or the application decide when a state change sends a command.
 *
 * Dependencies must outlive the device. Call Send* from the Matter event loop or with the stack lock held.
 * Send* returns CHIP_ERROR_INCORRECT_STATE while unregistered. Otherwise BindingHandler::Dispatch applies:
 * success means the command was dispatched or queued; no matching binding is a successful no-op.
 */
class AuxiliaryLoadSwitch : public SingleEndpoint
{
public:
    struct Context
    {
        DeviceLayer::PlatformManager & platformManager;
        Clusters::Binding::Table & bindingTable;
        Clusters::Binding::Manager & bindingManager;
        BindingHandler & bindingHandler;
    };

    explicit AuxiliaryLoadSwitch(const Context & context);
    ~AuxiliaryLoadSwitch() override = default;

    using SingleEndpoint::Register;
    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override;
    void Unregister(CodeDrivenDataModelProvider & provider) override;
    CHIP_ERROR ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const override;

    CHIP_ERROR SendOn();
    CHIP_ERROR SendOff();

    /// Cluster accessors require successful registration.
    Clusters::BooleanStateCluster & BooleanStateCluster()
    {
        VerifyOrDie(mBooleanStateCluster.IsConstructed());
        return mBooleanStateCluster.Cluster();
    }
    Clusters::BindingCluster & BindingCluster()
    {
        VerifyOrDie(mBindingCluster.IsConstructed());
        return mBindingCluster.Cluster();
    }

private:
    const Context mContext;
    LazyRegisteredServerCluster<Clusters::BooleanStateCluster> mBooleanStateCluster;
    LazyRegisteredServerCluster<Clusters::BindingCluster> mBindingCluster;
};

} // namespace chip::app
