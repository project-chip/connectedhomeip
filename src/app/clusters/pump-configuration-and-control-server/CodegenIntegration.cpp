/*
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
#include <app/clusters/pump-configuration-and-control-server/CodegenIntegration.h>

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app/static-cluster-config/PumpConfigurationAndControl.h>
#include <app/util/attribute-storage.h>
#include <app/util/config.h>
#include <app/util/endpoint-config-api.h>
#include <data-model-providers/codegen/ClusterIntegration.h>

#include <algorithm>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::PumpConfigurationAndControl;
using namespace chip::app::Clusters::PumpConfigurationAndControl::Attributes;

namespace {

using OptionalAttributes = PumpConfigurationAndControlCluster::OptionalAttributes;

constexpr size_t kPumpConfigurationAndControlFixedClusterCount =
    PumpConfigurationAndControl::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kPumpConfigurationAndControlMaxClusterCount =
    kPumpConfigurationAndControlFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;
constexpr size_t kPumpConfigurationAndControlTableSize = std::max<size_t>(1, kPumpConfigurationAndControlMaxClusterCount);

static_assert(kPumpConfigurationAndControlFixedClusterCount ==
                  MATTER_DM_PUMP_CONFIGURATION_AND_CONTROL_CLUSTER_SERVER_ENDPOINT_COUNT,
              "PumpConfigurationAndControl static cluster config must match ZAP server endpoint count");
static_assert(kPumpConfigurationAndControlMaxClusterCount < kEmberInvalidEndpointIndex,
              "PumpConfigurationAndControl cluster table size error");

/// Delegate of each cluster created from the ZAP configuration.
///
/// It forwards the remote sensor query and the attribute change notifications to the
/// ApplicationDelegate, if one is installed. When the pump enters Minimum or Maximum operation, it sets the
/// Level Control CurrentLevel on the same endpoint to MinLevel (at least 1) or MaxLevel.
class CodegenDelegate : public PumpConfigurationAndControl::Delegate
{
public:
    void SetApplicationDelegate(EndpointId endpointId, ApplicationDelegate * delegate)
    {
        mEndpointId          = endpointId;
        mApplicationDelegate = delegate;
    }

    EndpointId GetEndpointId() const { return mEndpointId; }

    void BindEndpoint(EndpointId endpointId)
    {
        // A dynamic endpoint slot may be reused by a different endpoint, which must not inherit the previous delegate.
        if (mEndpointId != endpointId)
        {
            mApplicationDelegate = nullptr;
            mEndpointId          = endpointId;
        }
    }

    void Reset()
    {
        mApplicationDelegate = nullptr;
        mEndpointId          = kInvalidEndpointId;
    }

    RemoteSensorType GetRemoteSensorType(EndpointId endpointId) override
    {
        VerifyOrReturnValue(mApplicationDelegate != nullptr, RemoteSensorType::kNoSensor);
        return mApplicationDelegate->GetRemoteSensorType(endpointId);
    }

    void OnOperationModeMinMax(EndpointId endpointId, OperationModeEnum operationMode) override
    {
#ifdef MATTER_DM_PLUGIN_LEVEL_CONTROL
        using Protocols::InteractionModel::Status;
        VerifyOrReturn(emberAfContainsServer(endpointId, LevelControl::Id));

        // MinLevel and MaxLevel are optional: use the Level Control defaults when they are absent.
        uint8_t level = 0;
        if (operationMode == OperationModeEnum::kMaximum)
        {
            if (LevelControl::Attributes::MaxLevel::Get(endpointId, &level) != Status::Success)
            {
                level = MATTER_DM_PLUGIN_LEVEL_CONTROL_MAXIMUM_LEVEL;
            }
        }
        else
        {
            if (LevelControl::Attributes::MinLevel::Get(endpointId, &level) != Status::Success)
            {
                level = MATTER_DM_PLUGIN_LEVEL_CONTROL_MINIMUM_LEVEL;
            }
            // A level of 0 stops the pump.
            if (level == 0)
            {
                level = 1;
            }
        }

        const Status status = LevelControl::Attributes::CurrentLevel::Set(endpointId, level);
        if (status != Status::Success)
        {
            ChipLogError(Zcl, "PCC: failed to set Level Control CurrentLevel on endpoint %u: 0x%02x", endpointId,
                         to_underlying(status));
        }
#endif // MATTER_DM_PLUGIN_LEVEL_CONTROL
    }

    void OnAttributeChanged(EndpointId endpointId, AttributeId attributeId) override
    {
        VerifyOrReturn(mApplicationDelegate != nullptr);
        mApplicationDelegate->OnAttributeChanged(endpointId, attributeId);
    }

private:
    ApplicationDelegate * mApplicationDelegate = nullptr;
    EndpointId mEndpointId                     = kInvalidEndpointId;
};

LazyRegisteredServerCluster<PumpConfigurationAndControlCluster> gServers[kPumpConfigurationAndControlTableSize];
CodegenDelegate gDelegates[kPumpConfigurationAndControlTableSize];

PumpConfigurationAndControlCluster::FixedAttributes ReadFixedAttributeDefaults(EndpointId endpointId)
{
    PumpConfigurationAndControlCluster::FixedAttributes fixed;
    MaxPressure::GetDefaultOr(endpointId, fixed.maxPressure, DataModel::NullNullable);
    MaxSpeed::GetDefaultOr(endpointId, fixed.maxSpeed, DataModel::NullNullable);
    MaxFlow::GetDefaultOr(endpointId, fixed.maxFlow, DataModel::NullNullable);
    MinConstPressure::GetDefaultOr(endpointId, fixed.minConstPressure, DataModel::NullNullable);
    MaxConstPressure::GetDefaultOr(endpointId, fixed.maxConstPressure, DataModel::NullNullable);
    MinCompPressure::GetDefaultOr(endpointId, fixed.minCompPressure, DataModel::NullNullable);
    MaxCompPressure::GetDefaultOr(endpointId, fixed.maxCompPressure, DataModel::NullNullable);
    MinConstSpeed::GetDefaultOr(endpointId, fixed.minConstSpeed, DataModel::NullNullable);
    MaxConstSpeed::GetDefaultOr(endpointId, fixed.maxConstSpeed, DataModel::NullNullable);
    MinConstFlow::GetDefaultOr(endpointId, fixed.minConstFlow, DataModel::NullNullable);
    MaxConstFlow::GetDefaultOr(endpointId, fixed.maxConstFlow, DataModel::NullNullable);
    MinConstTemp::GetDefaultOr(endpointId, fixed.minConstTemp, DataModel::NullNullable);
    MaxConstTemp::GetDefaultOr(endpointId, fixed.maxConstTemp, DataModel::NullNullable);
    return fixed;
}

BitMask<OptionalAttributes> ReadOptionalAttributes(EndpointId endpointId, uint32_t optionalAttributeBits)
{
    // OptionalAttributes uses (1u << AttributeId) for ids < 32 and bit 31 for ControlMode (0x21).
    BitMask<OptionalAttributes> attributes(optionalAttributeBits & ~to_underlying(OptionalAttributes::kControlMode));
    attributes.Set(OptionalAttributes::kControlMode,
                   emberAfContainsAttribute(endpointId, PumpConfigurationAndControl::Id, ControlMode::Id));
    return attributes;
}

std::optional<ControlModeEnum> ReadControlModeDefault(EndpointId endpointId, bool controlModeEnabled)
{
    ControlModeEnum controlMode;
    // Without a ControlMode attribute, the configured EffectiveControlMode default is the control
    // mode of the pump.
    const Protocols::InteractionModel::Status status = controlModeEnabled
        ? ControlMode::GetDefault(endpointId, controlMode)
        : EffectiveControlMode::GetDefault(endpointId, controlMode);
    VerifyOrReturnValue(status == Protocols::InteractionModel::Status::Success, std::nullopt);
    return controlMode;
}

class IntegrationDelegate : public CodegenClusterIntegration::Delegate
{
public:
    explicit IntegrationDelegate(MatterClusterShutdownType shutdownType = MatterClusterShutdownType::kClusterShutdown) :
        mShutdownType(shutdownType)
    {}

    ServerClusterRegistration & CreateRegistration(EndpointId endpointId, unsigned clusterInstanceIndex,
                                                   uint32_t optionalAttributeBits, uint32_t featureMap) override
    {
        CodegenDelegate & delegate = gDelegates[clusterInstanceIndex];
        delegate.BindEndpoint(endpointId);

        PumpConfigurationAndControlCluster::Config config(delegate);
        config.features           = BitFlags<Feature>(featureMap);
        config.optionalAttributes = ReadOptionalAttributes(endpointId, optionalAttributeBits);
        config.fixedAttributes    = ReadFixedAttributeDefaults(endpointId);
        config.controlMode = ReadControlModeDefault(endpointId, config.optionalAttributes.Has(OptionalAttributes::kControlMode));
        OperationMode::GetDefaultOr(endpointId, config.operationMode, OperationModeEnum::kNormal);

        gServers[clusterInstanceIndex].Create(endpointId, config);
        return gServers[clusterInstanceIndex].Registration();
    }

    ServerClusterInterface * FindRegistration(unsigned clusterInstanceIndex) override
    {
        VerifyOrReturnValue(gServers[clusterInstanceIndex].IsConstructed(), nullptr);
        return &gServers[clusterInstanceIndex].Cluster();
    }

    void ReleaseRegistration(unsigned clusterInstanceIndex) override
    {
        gServers[clusterInstanceIndex].Destroy();
        if (mShutdownType == MatterClusterShutdownType::kPermanentRemove)
        {
            gDelegates[clusterInstanceIndex].Reset();
        }
    }

private:
    const MatterClusterShutdownType mShutdownType;
};

/// Resolves fixed endpoints from StaticApplicationConfig so SetApplicationDelegate works before emberAfEndpointConfigure().
/// Falls back to bound dynamic slots in gDelegates so a delegate can be updated or cleared while a dynamic endpoint is disabled.
uint16_t FindClusterInstanceIndex(EndpointId endpointId)
{
    if constexpr (kPumpConfigurationAndControlFixedClusterCount > 0)
    {
        for (size_t i = 0; i < kPumpConfigurationAndControlFixedClusterCount; ++i)
        {
            if (PumpConfigurationAndControl::StaticApplicationConfig::kFixedClusterConfig[i].endpointNumber == endpointId)
            {
                return static_cast<uint16_t>(i);
            }
        }
    }

    const uint16_t index = emberAfGetClusterServerEndpointIndex(endpointId, PumpConfigurationAndControl::Id,
                                                                kPumpConfigurationAndControlFixedClusterCount);
    if (index < kPumpConfigurationAndControlMaxClusterCount)
    {
        return index;
    }

    if constexpr (kPumpConfigurationAndControlMaxClusterCount > kPumpConfigurationAndControlFixedClusterCount)
    {
        if (endpointId != kInvalidEndpointId)
        {
            for (size_t i = kPumpConfigurationAndControlFixedClusterCount; i < kPumpConfigurationAndControlMaxClusterCount; ++i)
            {
                if (gDelegates[i].GetEndpointId() == endpointId)
                {
                    return static_cast<uint16_t>(i);
                }
            }
        }
    }

    return kEmberInvalidEndpointIndex;
}

} // namespace

void MatterPumpConfigurationAndControlClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = PumpConfigurationAndControl::Id,
            .fixedClusterInstanceCount = kPumpConfigurationAndControlFixedClusterCount,
            .maxClusterInstanceCount   = kPumpConfigurationAndControlMaxClusterCount,
            .fetchFeatureMap           = true,
            .fetchOptionalAttributes   = true,
        },
        integrationDelegate);
}

void MatterPumpConfigurationAndControlClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = PumpConfigurationAndControl::Id,
            .fixedClusterInstanceCount = kPumpConfigurationAndControlFixedClusterCount,
            .maxClusterInstanceCount   = kPumpConfigurationAndControlMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterPumpConfigurationAndControlPluginServerInitCallback() {}
void MatterPumpConfigurationAndControlPluginServerShutdownCallback() {}

namespace chip::app::Clusters::PumpConfigurationAndControl {

PumpConfigurationAndControlCluster * FindClusterOnEndpoint(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * cluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpointId,
            .clusterId                 = PumpConfigurationAndControl::Id,
            .fixedClusterInstanceCount = kPumpConfigurationAndControlFixedClusterCount,
            .maxClusterInstanceCount   = kPumpConfigurationAndControlMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<PumpConfigurationAndControlCluster *>(cluster);
}

CHIP_ERROR SetApplicationDelegate(EndpointId endpointId, ApplicationDelegate * delegate)
{
    const uint16_t index = FindClusterInstanceIndex(endpointId);
    VerifyOrReturnError(index < kPumpConfigurationAndControlMaxClusterCount, CHIP_ERROR_NOT_FOUND);

    gDelegates[index].SetApplicationDelegate(endpointId, delegate);
    if (gServers[index].IsConstructed())
    {
        gServers[index].Cluster().OnRemoteSensorChanged();
    }
    return CHIP_NO_ERROR;
}

namespace {

using Protocols::InteractionModel::Status;

/// Passed as `optionalAttribute` by the accessors of mandatory attributes.
constexpr std::optional<OptionalAttributes> kMandatoryAttribute = std::nullopt;

/// Finds the cluster on `endpoint`. Returns UnsupportedAttribute if `optionalAttribute` has a value
/// that is not enabled on that cluster.
Status FindEnabledCluster(EndpointId endpoint, std::optional<OptionalAttributes> optionalAttribute,
                          PumpConfigurationAndControlCluster *& cluster)
{
    cluster = FindClusterOnEndpoint(endpoint);
    VerifyOrReturnValue(cluster != nullptr, Status::UnsupportedEndpoint);
    VerifyOrReturnValue(!optionalAttribute.has_value() || cluster->IsOptionalAttributeEnabled(*optionalAttribute),
                        Status::UnsupportedAttribute);
    return Status::Success;
}

template <typename T>
Status GetFixedAttribute(EndpointId endpoint, std::optional<OptionalAttributes> optionalAttribute, DataModel::Nullable<T> & value,
                         DataModel::Nullable<T> PumpConfigurationAndControlCluster::FixedAttributes::*member)
{
    PumpConfigurationAndControlCluster * cluster = nullptr;
    const Status status                          = FindEnabledCluster(endpoint, optionalAttribute, cluster);
    VerifyOrReturnValue(status == Status::Success, status);
    value = cluster->GetFixedAttributes().*member;
    return Status::Success;
}

template <typename T>
Status GetAttribute(EndpointId endpoint, std::optional<OptionalAttributes> optionalAttribute, T & value,
                    T (PumpConfigurationAndControlCluster::*getter)() const)
{
    PumpConfigurationAndControlCluster * cluster = nullptr;
    const Status status                          = FindEnabledCluster(endpoint, optionalAttribute, cluster);
    VerifyOrReturnValue(status == Status::Success, status);
    value = (cluster->*getter)();
    return Status::Success;
}

template <typename T>
Status GetAttribute(EndpointId endpoint, std::optional<OptionalAttributes> optionalAttribute, T * value,
                    T (PumpConfigurationAndControlCluster::*getter)() const)
{
    VerifyOrReturnValue(value != nullptr, Status::Failure);
    return GetAttribute(endpoint, optionalAttribute, *value, getter);
}

template <typename T>
Status SetAttribute(EndpointId endpoint, const T & value, CHIP_ERROR (PumpConfigurationAndControlCluster::*setter)(T))
{
    PumpConfigurationAndControlCluster * cluster = FindClusterOnEndpoint(endpoint);
    VerifyOrReturnValue(cluster != nullptr, Status::UnsupportedEndpoint);
    return Protocols::InteractionModel::ClusterStatusCode((cluster->*setter)(value)).GetStatus();
}

} // namespace

namespace Attributes {

namespace MaxPressure {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, kMandatoryAttribute, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::maxPressure);
}
} // namespace MaxPressure

namespace MaxSpeed {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetFixedAttribute(endpoint, kMandatoryAttribute, value, &PumpConfigurationAndControlCluster::FixedAttributes::maxSpeed);
}
} // namespace MaxSpeed

namespace MaxFlow {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetFixedAttribute(endpoint, kMandatoryAttribute, value, &PumpConfigurationAndControlCluster::FixedAttributes::maxFlow);
}
} // namespace MaxFlow

namespace MinConstPressure {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMinConstPressure, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::minConstPressure);
}
} // namespace MinConstPressure

namespace MaxConstPressure {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMaxConstPressure, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::maxConstPressure);
}
} // namespace MaxConstPressure

namespace MinCompPressure {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMinCompPressure, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::minCompPressure);
}
} // namespace MinCompPressure

namespace MaxCompPressure {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMaxCompPressure, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::maxCompPressure);
}
} // namespace MaxCompPressure

namespace MinConstSpeed {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMinConstSpeed, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::minConstSpeed);
}
} // namespace MinConstSpeed

namespace MaxConstSpeed {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMaxConstSpeed, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::maxConstSpeed);
}
} // namespace MaxConstSpeed

namespace MinConstFlow {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMinConstFlow, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::minConstFlow);
}
} // namespace MinConstFlow

namespace MaxConstFlow {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMaxConstFlow, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::maxConstFlow);
}
} // namespace MaxConstFlow

namespace MinConstTemp {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMinConstTemp, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::minConstTemp);
}
} // namespace MinConstTemp

namespace MaxConstTemp {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetFixedAttribute(endpoint, OptionalAttributes::kMaxConstTemp, value,
                             &PumpConfigurationAndControlCluster::FixedAttributes::maxConstTemp);
}
} // namespace MaxConstTemp

namespace Capacity {
Status Get(EndpointId endpoint, DataModel::Nullable<int16_t> & value)
{
    return GetAttribute(endpoint, kMandatoryAttribute, value, &PumpConfigurationAndControlCluster::GetCapacity);
}
Status Set(EndpointId endpoint, int16_t value)
{
    return Set(endpoint, DataModel::MakeNullable(value));
}
Status SetNull(EndpointId endpoint)
{
    return Set(endpoint, DataModel::Nullable<int16_t>());
}
Status Set(EndpointId endpoint, const DataModel::Nullable<int16_t> & value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetCapacity);
}
} // namespace Capacity

namespace Speed {
Status Get(EndpointId endpoint, DataModel::Nullable<uint16_t> & value)
{
    return GetAttribute(endpoint, OptionalAttributes::kSpeed, value, &PumpConfigurationAndControlCluster::GetSpeed);
}
Status Set(EndpointId endpoint, uint16_t value)
{
    return Set(endpoint, DataModel::MakeNullable(value));
}
Status SetNull(EndpointId endpoint)
{
    return Set(endpoint, DataModel::Nullable<uint16_t>());
}
Status Set(EndpointId endpoint, const DataModel::Nullable<uint16_t> & value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetSpeed);
}
} // namespace Speed

namespace LifetimeRunningHours {
Status Get(EndpointId endpoint, DataModel::Nullable<uint32_t> & value)
{
    return GetAttribute(endpoint, OptionalAttributes::kLifetimeRunningHours, value,
                        &PumpConfigurationAndControlCluster::GetLifetimeRunningHours);
}
Status Set(EndpointId endpoint, uint32_t value)
{
    return Set(endpoint, DataModel::MakeNullable(value));
}
Status SetNull(EndpointId endpoint)
{
    return Set(endpoint, DataModel::Nullable<uint32_t>());
}
Status Set(EndpointId endpoint, const DataModel::Nullable<uint32_t> & value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetLifetimeRunningHours);
}
} // namespace LifetimeRunningHours

namespace Power {
Status Get(EndpointId endpoint, DataModel::Nullable<uint32_t> & value)
{
    return GetAttribute(endpoint, OptionalAttributes::kPower, value, &PumpConfigurationAndControlCluster::GetPower);
}
Status Set(EndpointId endpoint, uint32_t value)
{
    return Set(endpoint, DataModel::MakeNullable(value));
}
Status SetNull(EndpointId endpoint)
{
    return Set(endpoint, DataModel::Nullable<uint32_t>());
}
Status Set(EndpointId endpoint, const DataModel::Nullable<uint32_t> & value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetPower);
}
} // namespace Power

namespace LifetimeEnergyConsumed {
Status Get(EndpointId endpoint, DataModel::Nullable<uint32_t> & value)
{
    return GetAttribute(endpoint, OptionalAttributes::kLifetimeEnergyConsumed, value,
                        &PumpConfigurationAndControlCluster::GetLifetimeEnergyConsumed);
}
Status Set(EndpointId endpoint, uint32_t value)
{
    return Set(endpoint, DataModel::MakeNullable(value));
}
Status SetNull(EndpointId endpoint)
{
    return Set(endpoint, DataModel::Nullable<uint32_t>());
}
Status Set(EndpointId endpoint, const DataModel::Nullable<uint32_t> & value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetLifetimeEnergyConsumed);
}
} // namespace LifetimeEnergyConsumed

namespace PumpStatus {
Status Get(EndpointId endpoint, BitMask<PumpStatusBitmap> * value)
{
    return GetAttribute(endpoint, OptionalAttributes::kPumpStatus, value, &PumpConfigurationAndControlCluster::GetPumpStatus);
}
Status Set(EndpointId endpoint, BitMask<PumpStatusBitmap> value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetPumpStatus);
}
} // namespace PumpStatus

namespace EffectiveOperationMode {
Status Get(EndpointId endpoint, OperationModeEnum * value)
{
    return GetAttribute(endpoint, kMandatoryAttribute, value, &PumpConfigurationAndControlCluster::GetEffectiveOperationMode);
}
Status Set(EndpointId endpoint, OperationModeEnum value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetEffectiveOperationMode);
}
} // namespace EffectiveOperationMode

namespace EffectiveControlMode {
Status Get(EndpointId endpoint, ControlModeEnum * value)
{
    return GetAttribute(endpoint, kMandatoryAttribute, value, &PumpConfigurationAndControlCluster::GetEffectiveControlMode);
}
Status Set(EndpointId endpoint, ControlModeEnum value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetEffectiveControlMode);
}
} // namespace EffectiveControlMode

namespace OperationMode {
Status Get(EndpointId endpoint, OperationModeEnum * value)
{
    return GetAttribute(endpoint, kMandatoryAttribute, value, &PumpConfigurationAndControlCluster::GetOperationMode);
}
Status Set(EndpointId endpoint, OperationModeEnum value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetOperationMode);
}
} // namespace OperationMode

namespace ControlMode {
Status Get(EndpointId endpoint, ControlModeEnum * value)
{
    return GetAttribute(endpoint, OptionalAttributes::kControlMode, value, &PumpConfigurationAndControlCluster::GetControlMode);
}
Status Set(EndpointId endpoint, ControlModeEnum value)
{
    return SetAttribute(endpoint, value, &PumpConfigurationAndControlCluster::SetControlMode);
}
} // namespace ControlMode

namespace FeatureMap {
Status Get(EndpointId endpoint, uint32_t * value)
{
    VerifyOrReturnValue(value != nullptr, Status::Failure);
    PumpConfigurationAndControlCluster * cluster = FindClusterOnEndpoint(endpoint);
    VerifyOrReturnValue(cluster != nullptr, Status::UnsupportedEndpoint);
    *value = cluster->GetFeatures().Raw();
    return Status::Success;
}
} // namespace FeatureMap

} // namespace Attributes

} // namespace chip::app::Clusters::PumpConfigurationAndControl
