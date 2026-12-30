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

#include <app/clusters/electrical-protection-alarm-server/ElectricalProtectionAlarmCluster.h>
#include <app/clusters/power-topology-server/PowerTopologyCluster.h>
#include <app/clusters/user-label-server/UserLabelCluster.h>
#include <credentials/FabricTable.h>
#include <device/api/SingleEndpoint.h>
#include <lib/support/BitMask.h>
#include <platform/DeviceInfoProvider.h>

namespace chip::app {

/// Residual Current Circuit Breaker device type (0x0519).
///
/// Registers the mandatory clusters: User Label, Power Topology with the
/// ElectricalCircuit feature, and Electrical Protection Alarm with the
/// ResidualCurrent feature. Subclasses add the optional clusters (Identify, On/Off
/// with the OffOnly feature, Electrical Alarm, Electrical Distribution) through
/// RegisterOptionalClusters().
class ResidualCurrentCircuitBreaker : public SingleEndpoint
{
public:
    using ElectricalProtectionAlarmClusterT = Clusters::ElectricalProtectionAlarm::ElectricalProtectionAlarmCluster;

    struct Context
    {
        FabricTable & fabricTable;
        DeviceLayer::DeviceInfoProvider & deviceInfoProvider;
        /// Holds the Power Topology ElectricalCircuitNodes entries.
        Clusters::PowerTopology::CircuitNodeStorage & circuitNodeStorage;
    };

    struct Delegates
    {
        Clusters::PowerTopology::Delegate & powerTopology;
    };

    struct Config
    {
        /// Electrical Protection Alarm configuration. The device type mandates
        /// ResidualCurrent: Register() always sets that feature and adds
        /// ResidualCurrentFault to the supported alarms. The mask is used as given, so it
        /// must contain ResidualCurrentFault for that alarm to be reported.
        ElectricalProtectionAlarmClusterT::StartupConfiguration electricalProtectionAlarm;
        /// Power Topology features. The device type mandates ElectricalCircuit, which
        /// Register() always sets in addition to these.
        BitMask<Clusters::PowerTopology::Feature> powerTopologyFeatures{ Clusters::PowerTopology::Feature::kTreeTopology };
    };

    ResidualCurrentCircuitBreaker(const Context & context, const Delegates & delegates, const Config & config);
    ~ResidualCurrentCircuitBreaker() override = default;

    using SingleEndpoint::Register;

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override;
    void Unregister(CodeDrivenDataModelProvider & provider) override;

    Clusters::UserLabelCluster & UserLabelCluster()
    {
        VerifyOrDie(mUserLabelCluster.IsConstructed());
        return mUserLabelCluster.Cluster();
    }

    Clusters::PowerTopology::PowerTopologyCluster & PowerTopologyCluster()
    {
        VerifyOrDie(mPowerTopologyCluster.IsConstructed());
        return mPowerTopologyCluster.Cluster();
    }

    ElectricalProtectionAlarmClusterT & ElectricalProtectionAlarmCluster()
    {
        VerifyOrDie(mElectricalProtectionAlarmCluster.IsConstructed());
        return mElectricalProtectionAlarmCluster.Cluster();
    }

protected:
    /// Adds the optional server clusters.
    virtual CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider)
    {
        return CHIP_NO_ERROR;
    }

    /// Removes what RegisterOptionalClusters() added. Called with the endpoint already
    /// removed, and also when registration failed part way, so each cluster must be
    /// checked with IsConstructed().
    virtual void UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider) {}

private:
    const Context mContext;
    const Delegates mDelegates;
    const Config mConfig;

    LazyRegisteredServerCluster<Clusters::UserLabelCluster> mUserLabelCluster;
    LazyRegisteredServerCluster<Clusters::PowerTopology::PowerTopologyCluster> mPowerTopologyCluster;
    LazyRegisteredServerCluster<ElectricalProtectionAlarmClusterT> mElectricalProtectionAlarmCluster;
};

} // namespace chip::app
