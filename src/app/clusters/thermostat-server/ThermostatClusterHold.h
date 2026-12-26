/**
 *    Copyright (c) 2025 Project CHIP Authors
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

#include "ThermostatClusterBase.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <app/AttributeValueDecoder.h>
#include <app/AttributeValueEncoder.h>
#include <app/ConcreteAttributePath.h>
#include <app/data-model-provider/ActionReturnStatus.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <app/data-model-provider/OperationTypes.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <lib/support/ReadOnlyBuffer.h>

namespace chip {
namespace app {
namespace Clusters {
namespace Thermostat {

class ThermostatHold
{
public:
    class Delegate
    {
    public:
        virtual ~Delegate() = default;

        virtual CHIP_ERROR Startup(ServerClusterContext & context);
        virtual void Shutdown(ClusterShutdownType type);

        virtual TemperatureSetpointHoldEnum GetTemperatureSetpointHold() const                 = 0;
        virtual Protocols::InteractionModel::Status SetTemperatureSetpointHold(TemperatureSetpointHoldEnum temperatureSetpointHold,
                                                                               bool & changed) = 0;

        virtual DataModel::Nullable<uint16_t> GetTemperatureSetpointHoldDuration() const = 0;
        virtual Protocols::InteractionModel::Status
        SetTemperatureSetpointHoldDuration(DataModel::Nullable<uint16_t> temperatureSetpointHoldDuration, bool & changed) = 0;

        virtual DataModel::Nullable<uint32_t> GetSetpointHoldExpiryTimestamp() const = 0;
        virtual Protocols::InteractionModel::Status
        SetSetpointHoldExpiryTimestamp(DataModel::Nullable<uint32_t> setpointHoldExpiryTimestamp, bool & changed) = 0;
    };

    CHIP_ERROR Startup(ServerClusterContext & context);
    void Shutdown(ClusterShutdownType type);

    ThermostatHold(ThermostatClusterBase & cluster, Delegate & delegate) : mCluster(cluster), mDelegate(delegate) {}

    std::optional<DataModel::ActionReturnStatus> ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                               AttributeValueEncoder & encoder);
    std::optional<DataModel::ActionReturnStatus> WriteAttribute(const DataModel::WriteAttributeRequest & request,
                                                                AttributeValueDecoder & decoder);

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder);

private:
    /**
     * @brief Sets SetpointHoldExpiryTimestamp, if supported, from the current hold state and duration.
     *
     * The value is null when the hold is off, has no duration, or when the current UTC time is unknown.
     * A failure is only logged: the hold or duration write that triggered the update is already committed.
     */
    void UpdateSetpointHoldExpiryTimestamp();

    ThermostatClusterBase & mCluster;
    Delegate & mDelegate;
};

} // namespace Thermostat
} // namespace Clusters
} // namespace app
} // namespace chip
