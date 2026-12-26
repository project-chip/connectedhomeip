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

#include <app/TestEventTriggerDelegate.h>
#include <app/clusters/electrical-distribution-server/ElectricalDistributionCluster.h>
#include <app/clusters/identify-server/IdentifyCluster.h>
#include <app/clusters/on-off-server/OnOffCluster.h>
#include <app/clusters/power-topology-server/DefaultPowerTopologyCircuitNodeStorage.h>
#include <device/types/residual-current-circuit-breaker/ResidualCurrentCircuitBreaker.h>
#include <lib/support/TimerDelegate.h>

namespace chip::app {

/// Residual Current Circuit Breaker with Identify, On/Off (OffOnly), Electrical
/// Distribution and Electrical Protection Alarm (ResidualCurrent).
///
/// The On/Off attribute is the state of the protected circuit. A residual current
/// fault opens the breaker, and only Reset() closes it again:
///
///   | Action                    | ResidualCurrentFault | OnOff     |
///   | ------------------------- | -------------------- | --------- |
///   | ActivateFault()           | set                  | false     |
///   | DeactivateFault()         | cleared              | unchanged |
///   | Off command from a client | unchanged            | false     |
///   | Reset()                   | cleared              | true      |
///
/// The Electrical Protection Alarm test event triggers used by the TC-EPALM tests
/// drive these actions: "set" and "clear" of the ResidualCurrent fault map to
/// ActivateFault() and DeactivateFault(), and "clear all" maps to Reset().
class SimulatedResidualCurrentCircuitBreaker : private Clusters::PowerTopology::DefaultCircuitNodeStorage,
                                               private Clusters::PowerTopology::Delegate,
                                               private Clusters::OnOffDelegate,
                                               public TestEventTriggerHandler,
                                               public ResidualCurrentCircuitBreaker
{
public:
    using ElectricalDistributionClusterT = Clusters::ElectricalDistribution::ElectricalDistributionCluster;

    struct Context
    {
        TimerDelegate & timerDelegate;
        TestEventTriggerDelegate & testEventTriggerDelegate;
        Clusters::IdentifyDelegate & identifyDelegate;
        FabricTable & fabricTable;
        DeviceLayer::DeviceInfoProvider & deviceInfoProvider;
    };

    explicit SimulatedResidualCurrentCircuitBreaker(const Context & context);
    ~SimulatedResidualCurrentCircuitBreaker() override = default;

    /// Sets ResidualCurrentFault in the Electrical Protection Alarm State and opens the breaker.
    CHIP_ERROR ActivateFault();

    /// Clears ResidualCurrentFault in the Electrical Protection Alarm State. The breaker stays open.
    CHIP_ERROR DeactivateFault();

    /// Clears the alarm and closes the breaker, as the lever on the device would.
    CHIP_ERROR Reset();

    // TestEventTriggerHandler
    CHIP_ERROR HandleEventTrigger(uint64_t eventTrigger) override;

    Clusters::IdentifyCluster & IdentifyCluster()
    {
        VerifyOrDie(mIdentifyCluster.IsConstructed());
        return mIdentifyCluster.Cluster();
    }

    Clusters::OnOffCluster & OnOffCluster()
    {
        VerifyOrDie(mOnOffCluster.IsConstructed());
        return mOnOffCluster.Cluster();
    }

    ElectricalDistributionClusterT & ElectricalDistributionCluster()
    {
        VerifyOrDie(mElectricalDistributionCluster.IsConstructed());
        return mElectricalDistributionCluster.Cluster();
    }

protected:
    CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider) override;
    void UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider) override;

private:
    // PowerTopology::Delegate
    CHIP_ERROR GetAvailableEndpointAtIndex(size_t index, EndpointId & endpointId) override;
    CHIP_ERROR GetActiveEndpointAtIndex(size_t index, EndpointId & endpointId) override;

    // OnOffDelegate
    void OnOffStartup(bool on) override;
    void OnOnOffChanged(bool on) override;

    const Context mContext;

    LazyRegisteredServerCluster<Clusters::IdentifyCluster> mIdentifyCluster;
    LazyRegisteredServerCluster<Clusters::OnOffCluster> mOnOffCluster;
    LazyRegisteredServerCluster<ElectricalDistributionClusterT> mElectricalDistributionCluster;
};

} // namespace chip::app
