/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *    All rights reserved.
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

#include <app/clusters/meter-identification-server/MeterIdentificationCluster.h>
#include <app/server-cluster/ServerClusterInterfaceRegistry.h>
#include <lib/support/BitMask.h>

namespace chip::app::Clusters::MeterIdentification {

/// Owns a MeterIdentificationCluster and registers it with the codegen data model provider.
///
/// Kept for applications written before the cluster became code driven: the features come from the
/// constructor, not from the .zap file. ProtocolVersion is enabled if the .zap file includes it.
class Instance
{
public:
    Instance(EndpointId endpointId, BitMask<Feature> features) : mEndpointId(endpointId), mFeatures(features) {}
    ~Instance() { Shutdown(); }

    Instance(const Instance &)             = delete;
    Instance & operator=(const Instance &) = delete;

    /// Creates and registers the cluster. Call after the endpoint is initialized.
    CHIP_ERROR Init();
    /// Unregisters and destroys the cluster. Doing this more than once is a no-op.
    void Shutdown();

    /// False before Init() and after Shutdown().
    bool HasFeature(Feature feature) const;

    // Before Init() and after Shutdown(), getters return null and setters return CHIP_ERROR_INCORRECT_STATE.
    const DataModel::Nullable<MeterTypeEnum> & GetMeterType() const;
    const DataModel::Nullable<CharSpan> & GetPointOfDelivery() const;
    const DataModel::Nullable<CharSpan> & GetMeterSerialNumber() const;
    const DataModel::Nullable<CharSpan> & GetProtocolVersion() const;
    const DataModel::Nullable<Globals::Structs::PowerThresholdStruct::Type> & GetPowerThreshold() const;

    CHIP_ERROR SetMeterType(const DataModel::Nullable<MeterTypeEnum> & value);
    CHIP_ERROR SetPointOfDelivery(const DataModel::Nullable<CharSpan> & value);
    CHIP_ERROR SetMeterSerialNumber(const DataModel::Nullable<CharSpan> & value);
    CHIP_ERROR SetProtocolVersion(const DataModel::Nullable<CharSpan> & value);
    CHIP_ERROR SetPowerThreshold(const DataModel::Nullable<Globals::Structs::PowerThresholdStruct::Type> & value);

private:
    const EndpointId mEndpointId;
    const BitMask<Feature> mFeatures;
    LazyRegisteredServerCluster<MeterIdentificationCluster> mCluster;
};

} // namespace chip::app::Clusters::MeterIdentification
