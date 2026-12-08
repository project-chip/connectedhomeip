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

#include <app/clusters/power-topology-server/PowerTopologyCluster.h>
#include <app/clusters/user-label-server/UserLabelCluster.h>
#include <credentials/FabricTable.h>
#include <device/api/SingleEndpoint.h>
#include <lib/support/BitMask.h>
#include <platform/DeviceInfoProvider.h>

namespace chip::app {

/// Electrical Surge Protector device type (0x0518).
///
/// Registers the mandatory clusters: User Label and Power Topology with the
/// ElectricalCircuit feature. Subclasses add the optional clusters (Identify,
/// On/Off, Electrical Alarm, Electrical Distribution, Electrical Protection Alarm)
/// through RegisterOptionalClusters().
class ElectricalSurgeProtector : public SingleEndpoint
{
public:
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
        /// Power Topology features. The device type mandates ElectricalCircuit, which
        /// Register() always sets in addition to these.
        BitMask<Clusters::PowerTopology::Feature> powerTopologyFeatures{ Clusters::PowerTopology::Feature::kTreeTopology };
    };

    ElectricalSurgeProtector(const Context & context, const Delegates & delegates, const Config & config);
    ~ElectricalSurgeProtector() override = default;

    using SingleEndpoint::Register;

    /// Fails with CHIP_ERROR_INCORRECT_STATE if RegisterOptionalClusters() did not
    /// add any of On/Off, Electrical Alarm or Electrical Protection Alarm.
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

protected:
    /// Adds the optional server clusters. The device type requires at least one of
    /// On/Off (with the OffOnly feature), Electrical Alarm and Electrical Protection
    /// Alarm (with the OverVoltage feature).
    virtual CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider) = 0;

    /// Removes what RegisterOptionalClusters() added. Called with the endpoint already
    /// removed, and also when registration failed part way, so each cluster must be
    /// checked with IsConstructed().
    virtual void UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider) = 0;

private:
    const Context mContext;
    const Delegates mDelegates;
    const Config mConfig;

    LazyRegisteredServerCluster<Clusters::UserLabelCluster> mUserLabelCluster;
    LazyRegisteredServerCluster<Clusters::PowerTopology::PowerTopologyCluster> mPowerTopologyCluster;
};

} // namespace chip::app
