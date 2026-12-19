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

#include <app/clusters/target-navigator-server/CodegenIntegration.h>

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app/static-cluster-config/TargetNavigator.h>
#include <app/util/attribute-storage.h>
#include <app/util/config.h>
#include <data-model-providers/codegen/ClusterIntegration.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceConfig.h>

#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
#include <app/app-platform/ContentAppPlatform.h> // nogncheck
#endif                                           // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::TargetNavigator;

namespace {

constexpr size_t kTargetNavigatorFixedClusterCount = TargetNavigator::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kTargetNavigatorMaxClusterCount   = kTargetNavigatorFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;

static_assert(kTargetNavigatorFixedClusterCount == MATTER_DM_TARGET_NAVIGATOR_CLUSTER_SERVER_ENDPOINT_COUNT,
              "TargetNavigator static cluster config must match ZAP server endpoint count");
static_assert(kTargetNavigatorMaxClusterCount < kEmberInvalidEndpointIndex, "TargetNavigator cluster table size error");

// Default value of CurrentTarget in the cluster definition.
constexpr uint8_t kNoCurrentTarget = 0xFF;

/// Forwards each call to the ContentApp delegate on ContentApp endpoints, and to the
/// SetDefaultDelegate value otherwise. Both can be set after the cluster is created,
/// so the delegate is looked up on every call.
///
/// With no delegate, TargetList is empty, CurrentTarget has the default value configured in ZAP
/// (0xFF without a configured default) and NavigateTarget is left unanswered.
class IntegrationDelegateWrapper final : public TargetNavigator::Delegate
{
public:
    /// Records `endpointId` so that a later SetCluster for the same endpoint keeps `wrapped`.
    void SetWrapped(EndpointId endpointId, TargetNavigator::Delegate * wrapped)
    {
        mEndpointId = endpointId;
        mWrapped    = wrapped;
    }

    void SetCluster(EndpointId endpointId)
    {
        // A reused dynamic endpoint slot must not keep the old endpoint's delegate.
        if (endpointId != mEndpointId)
        {
            mWrapped = nullptr;
        }
        mEndpointId = endpointId;
    }

    CHIP_ERROR HandleGetTargetList(AttributeValueEncoder & encoder) override
    {
        TargetNavigator::Delegate * delegate = ResolveDelegate();
        return delegate != nullptr ? delegate->HandleGetTargetList(encoder) : encoder.EncodeEmptyList();
    }

    uint8_t HandleGetCurrentTarget() override
    {
        TargetNavigator::Delegate * delegate = ResolveDelegate();
        if (delegate != nullptr)
        {
            return delegate->HandleGetCurrentTarget();
        }
        uint8_t currentTarget;
        Attributes::CurrentTarget::GetDefaultOr(mEndpointId, currentTarget, kNoCurrentTarget);
        return currentTarget;
    }

    void HandleNavigateTarget(CommandResponseHelper<Commands::NavigateTargetResponse::Type> & helper, const uint64_t & target,
                              const CharSpan & data) override
    {
        if (TargetNavigator::Delegate * delegate = ResolveDelegate())
        {
            delegate->HandleNavigateTarget(helper, target, data);
        }
    }

private:
    TargetNavigator::Delegate * ResolveDelegate() const
    {
        TargetNavigator::Delegate * delegate = mWrapped;
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        AppPlatform::ContentApp * app = AppPlatform::ContentAppPlatform::GetInstance().GetContentApp(mEndpointId);
        if (app != nullptr)
        {
            delegate = app->GetTargetNavigatorDelegate();
        }
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        if (delegate == nullptr)
        {
            ChipLogProgress(Zcl, "Target Navigator has no delegate set for endpoint:%u", static_cast<unsigned>(mEndpointId));
        }
        return delegate;
    }

    TargetNavigator::Delegate * mWrapped = nullptr;
    EndpointId mEndpointId               = kInvalidEndpointId;
};

struct ClusterWithDelegate
{
    IntegrationDelegateWrapper integrationDelegateWrapper;
    LazyRegisteredServerCluster<TargetNavigatorCluster> server;
};

ClusterWithDelegate gClusters[kTargetNavigatorMaxClusterCount];

class IntegrationDelegate : public CodegenClusterIntegration::Delegate
{
public:
    explicit IntegrationDelegate(MatterClusterShutdownType shutdownType = MatterClusterShutdownType::kClusterShutdown) :
        mShutdownType(shutdownType)
    {}

    ServerClusterRegistration & CreateRegistration(EndpointId endpointId, unsigned clusterInstanceIndex,
                                                   uint32_t optionalAttributeBits, uint32_t featureMap) override
    {
        ClusterWithDelegate & entry = gClusters[clusterInstanceIndex];
        entry.integrationDelegateWrapper.SetCluster(endpointId);
        entry.server.Create(endpointId, entry.integrationDelegateWrapper,
                            TargetNavigatorCluster::Config{
                                .optionalAttributes = TargetNavigatorCluster::OptionalAttributeSet(optionalAttributeBits),
                            });
        return entry.server.Registration();
    }

    ServerClusterInterface * FindRegistration(unsigned clusterInstanceIndex) override
    {
        VerifyOrReturnValue(gClusters[clusterInstanceIndex].server.IsConstructed(), nullptr);
        return &gClusters[clusterInstanceIndex].server.Cluster();
    }

    void ReleaseRegistration(unsigned clusterInstanceIndex) override
    {
        gClusters[clusterInstanceIndex].server.Destroy();
        // The slot can now be reused by another dynamic endpoint.
        if (mShutdownType == MatterClusterShutdownType::kPermanentRemove)
        {
            gClusters[clusterInstanceIndex].integrationDelegateWrapper.SetWrapped(kInvalidEndpointId, nullptr);
        }
    }

private:
    const MatterClusterShutdownType mShutdownType;
};

} // namespace

void MatterTargetNavigatorClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = TargetNavigator::Id,
            .fixedClusterInstanceCount = kTargetNavigatorFixedClusterCount,
            .maxClusterInstanceCount   = kTargetNavigatorMaxClusterCount,
            .fetchFeatureMap           = false,
            .fetchOptionalAttributes   = true,
        },
        integrationDelegate);
}

void MatterTargetNavigatorClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = TargetNavigator::Id,
            .fixedClusterInstanceCount = kTargetNavigatorFixedClusterCount,
            .maxClusterInstanceCount   = kTargetNavigatorMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterTargetNavigatorPluginServerInitCallback() {}

void MatterTargetNavigatorPluginServerShutdownCallback() {}

namespace chip {
namespace app {
namespace Clusters {
namespace TargetNavigator {

// The delegate is kept in gClusters, not in the cluster, so it survives the cluster being recreated.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t index = emberAfGetClusterServerEndpointIndex(endpoint, TargetNavigator::Id,
                                                          MATTER_DM_TARGET_NAVIGATOR_CLUSTER_SERVER_ENDPOINT_COUNT);
    if (index >= kTargetNavigatorMaxClusterCount)
    {
        ChipLogError(Zcl, "Target Navigator cluster on endpoint %u not found", static_cast<unsigned>(endpoint));
        return;
    }

    gClusters[index].integrationDelegateWrapper.SetWrapped(endpoint, delegate);
}

TargetNavigatorCluster * FindClusterOnEndpoint(EndpointId endpoint)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * serverCluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpoint,
            .clusterId                 = TargetNavigator::Id,
            .fixedClusterInstanceCount = kTargetNavigatorFixedClusterCount,
            .maxClusterInstanceCount   = kTargetNavigatorMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<TargetNavigatorCluster *>(serverCluster);
}

} // namespace TargetNavigator
} // namespace Clusters
} // namespace app
} // namespace chip
