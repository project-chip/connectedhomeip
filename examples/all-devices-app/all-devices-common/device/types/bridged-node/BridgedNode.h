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

#include <app/clusters/bridged-device-basic-information-server/BridgedDeviceBasicInformationCluster.h>
#include <app/clusters/bridged-device-basic-information-server/BridgedDeviceBasicInformationDelegate.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <device/api/SingleEndpoint.h>
#include <lib/support/TimerDelegate.h>
#include <string>

namespace chip {
namespace app {

class BridgedNode : public SingleEndpoint
{
public:
    BridgedNode(TimerDelegate & timerDelegate, Clusters::BridgedDeviceBasicInformationDelegate & delegate, std::string uniqueId,
                std::string nodeLabel);
    ~BridgedNode() override = default;

    // This will override `composition.pattern` to `EndpointCompositionPattern::kFullFamily`
    CHIP_ERROR Register(chip::EndpointId endpoint, CodeDrivenDataModelProvider & provider,
                        EndpointComposition composition = {}) override;
    void Unregister(CodeDrivenDataModelProvider & provider) override;

    // Public getters for programmatic control
    Clusters::BridgedDeviceBasicInformationCluster & BridgedDeviceBasicInformationCluster()
    {
        return mBridgedDeviceBasicInformationCluster.Cluster();
    }

protected:
    TimerDelegate & mTimerDelegate;
    Clusters::BridgedDeviceBasicInformationDelegate & mDelegate;
    std::string mUniqueId;
    std::string mNodeLabel;
    LazyRegisteredServerCluster<Clusters::BridgedDeviceBasicInformationCluster> mBridgedDeviceBasicInformationCluster;
};

} // namespace app
} // namespace chip
