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
#include <app/clusters/electrical-protection-alarm-server/ElectricalProtectionAlarmCluster.h>
#include <app/clusters/identify-server/IdentifyCluster.h>
#include <app/clusters/on-off-server/OnOffCluster.h>
#include <app/clusters/power-topology-server/DefaultPowerTopologyCircuitNodeStorage.h>
#include <device/types/electrical-surge-protector/ElectricalSurgeProtector.h>
#include <lib/support/TimerDelegate.h>

namespace chip::app {

/// Electrical Surge Protector with Identify, On/Off (OffOnly), Electrical Distribution
/// and Electrical Protection Alarm (OverVoltage and SurgeProtection).
///
/// The On/Off attribute is the state of the protected output. A fault disconnects the
/// output, and only Reset() connects it again:
///
///   | Action                    | Alarm State          | OnOff     |
///   | ------------------------- | -------------------- | --------- |
///   | ActivateFault(alarm)      | alarm bit set        | false     |
///   | DeactivateFault(alarm)    | alarm bit cleared    | unchanged |
///   | Off command from a client | unchanged            | false     |
///   | Reset()                   | all bits cleared     | true      |
///
/// The Electrical Protection Alarm test event triggers used by the TC-EPALM tests
/// drive these actions: "set" and "clear" of the OverVoltage and VoltageSurge faults
/// map to ActivateFault() and DeactivateFault(), and "clear all" maps to Reset().
class SimulatedElectricalSurgeProtector : private Clusters::PowerTopology::DefaultCircuitNodeStorage,
                                          private Clusters::PowerTopology::Delegate,
                                          private Clusters::OnOffDelegate,
                                          public TestEventTriggerHandler,
                                          public ElectricalSurgeProtector
{
public:
    using ElectricalDistributionClusterT    = Clusters::ElectricalDistribution::ElectricalDistributionCluster;
    using ElectricalProtectionAlarmClusterT = Clusters::ElectricalProtectionAlarm::ElectricalProtectionAlarmCluster;
    using AlarmBitmap                       = Clusters::ElectricalProtectionAlarm::AlarmBitmap;

    struct Context
    {
        TimerDelegate & timerDelegate;
        TestEventTriggerDelegate & testEventTriggerDelegate;
        Clusters::IdentifyDelegate & identifyDelegate;
        FabricTable & fabricTable;
        DeviceLayer::DeviceInfoProvider & deviceInfoProvider;
    };

    explicit SimulatedElectricalSurgeProtector(const Context & context);
    ~SimulatedElectricalSurgeProtector() override = default;

    /// Sets the alarm in the Electrical Protection Alarm State and disconnects the output.
    /// Only kOverVoltageFault and kVoltageSurgeFault are supported; other alarms are ignored.
    CHIP_ERROR ActivateFault(AlarmBitmap alarm);

    /// Clears the alarm in the Electrical Protection Alarm State. The output stays disconnected.
    CHIP_ERROR DeactivateFault(AlarmBitmap alarm);

    /// Clears all alarms and connects the output, as the reset button on the device would.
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

    ElectricalProtectionAlarmClusterT & ElectricalProtectionAlarmCluster()
    {
        VerifyOrDie(mElectricalProtectionAlarmCluster.IsConstructed());
        return mElectricalProtectionAlarmCluster.Cluster();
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
    LazyRegisteredServerCluster<ElectricalProtectionAlarmClusterT> mElectricalProtectionAlarmCluster;
};

} // namespace chip::app
