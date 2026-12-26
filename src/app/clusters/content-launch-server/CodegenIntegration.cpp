/**
 *
 *    Copyright (c) 2021-2026 Project CHIP Authors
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

#include <app/clusters/content-launch-server/CodegenIntegration.h>

#include <app/static-cluster-config/ContentLauncher.h>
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
using namespace chip::app::Clusters::ContentLauncher;
using chip::Protocols::InteractionModel::Status;

namespace {

constexpr size_t kContentLauncherFixedClusterCount = ContentLauncher::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kContentLauncherMaxClusterCount   = kContentLauncherFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;

static_assert(kContentLauncherFixedClusterCount == MATTER_DM_CONTENT_LAUNCHER_CLUSTER_SERVER_ENDPOINT_COUNT,
              "ContentLauncher static cluster config must match ZAP server endpoint count");
static_assert(kContentLauncherMaxClusterCount < kEmberInvalidEndpointIndex, "ContentLauncher cluster table size error");

/// Delegate given to each ContentLaunchCluster instance.
///
/// Applications set their delegate through SetDefaultDelegate after the cluster is created,
/// and ContentApp endpoints are registered with ContentAppPlatform only after the cluster is created.
/// The application delegate is therefore resolved on every call:
///
/// | Order | Delegate                                 | Applies to           |
/// |-------|------------------------------------------|----------------------|
/// | 1     | ContentApp::GetContentLauncherDelegate() | ContentApp endpoints |
/// | 2     | value given to SetDefaultDelegate        | other endpoints      |
///
/// Without a delegate, FeatureMap reports the ZAP default value, list attributes are empty,
/// SupportedStreamingProtocols is 0, Movable is false and every command returns a Failure status.
class IntegrationDelegateWrapper final : public ContentLauncher::Delegate
{
public:
    void SetWrapped(ContentLauncher::Delegate * wrapped) { mWrapped = wrapped; }

    void SetCluster(EndpointId endpointId, uint32_t defaultFeatureMap)
    {
        // A dynamic endpoint slot may be reused by a different endpoint, which must not get the previous delegate.
        if (endpointId != mEndpointId)
        {
            mWrapped = nullptr;
        }
        mEndpointId        = endpointId;
        mDefaultFeatureMap = defaultFeatureMap;
    }

    void HandleLaunchContent(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                             const DataModel::DecodableList<Parameter> & parameterList, bool autoplay, const CharSpan & data,
                             const Optional<PlaybackPreferences> playbackPreferences, bool useCurrentContext) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        if (delegate == nullptr)
        {
            LogErrorOnFailure(helper.Failure(Status::Failure));
            return;
        }
        delegate->HandleLaunchContent(helper, parameterList, autoplay, data, playbackPreferences, useCurrentContext);
    }

    void HandleLaunchUrl(CommandResponseHelper<Commands::LauncherResponse::Type> & helper, const CharSpan & contentUrl,
                         const CharSpan & displayString, const BrandingInformation & brandingInformation) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        if (delegate == nullptr)
        {
            LogErrorOnFailure(helper.Failure(Status::Failure));
            return;
        }
        delegate->HandleLaunchUrl(helper, contentUrl, displayString, brandingInformation);
    }

    void HandleLaunchUrlRequest(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                                const Commands::LaunchURL::DecodableType & request) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        if (delegate == nullptr)
        {
            LogErrorOnFailure(helper.Failure(Status::Failure));
            return;
        }
        delegate->HandleLaunchUrlRequest(helper, request);
    }

    void HandleContentReplicationRequest(CommandResponseHelper<Commands::ContentReplicationResponse::Type> & helper) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        if (delegate == nullptr)
        {
            LogErrorOnFailure(helper.Failure(Status::Failure));
            return;
        }
        delegate->HandleContentReplicationRequest(helper);
    }

    void HandlePlayPreset(CommandHandler * commandObj, const ConcreteCommandPath & commandPath, uint16_t presetID) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        if (delegate == nullptr)
        {
            commandObj->AddStatus(commandPath, Status::Failure);
            return;
        }
        delegate->HandlePlayPreset(commandObj, commandPath, presetID);
    }

    CHIP_ERROR HandleGetAcceptHeaderList(AttributeValueEncoder & aEncoder) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        VerifyOrReturnError(delegate != nullptr, aEncoder.EncodeEmptyList());
        return delegate->HandleGetAcceptHeaderList(aEncoder);
    }

    uint32_t HandleGetSupportedStreamingProtocols() override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        VerifyOrReturnValue(delegate != nullptr, 0);
        return delegate->HandleGetSupportedStreamingProtocols();
    }

    bool HandleGetMovable() override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        VerifyOrReturnValue(delegate != nullptr, false);
        return delegate->HandleGetMovable();
    }

    CHIP_ERROR HandleGetPresets(AttributeValueEncoder & aEncoder) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(mEndpointId);
        VerifyOrReturnError(delegate != nullptr, aEncoder.EncodeEmptyList());
        return delegate->HandleGetPresets(aEncoder);
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        ContentLauncher::Delegate * delegate = ResolveDelegate(endpoint);
        VerifyOrReturnValue(delegate != nullptr, mDefaultFeatureMap);
        return delegate->GetFeatureMap(endpoint);
    }

private:
    ContentLauncher::Delegate * ResolveDelegate(EndpointId endpoint) const
    {
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        AppPlatform::ContentApp * app = AppPlatform::ContentAppPlatform::GetInstance().GetContentApp(endpoint);
        if (app != nullptr)
        {
            return LogIfNull(app->GetContentLauncherDelegate(), endpoint);
        }
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        return LogIfNull(mWrapped, endpoint);
    }

    static ContentLauncher::Delegate * LogIfNull(ContentLauncher::Delegate * delegate, EndpointId endpoint)
    {
        if (delegate == nullptr)
        {
            ChipLogProgress(Zcl, "Content Launcher has no delegate set for endpoint:%u", static_cast<unsigned>(endpoint));
        }
        return delegate;
    }

    ContentLauncher::Delegate * mWrapped = nullptr;
    EndpointId mEndpointId               = kInvalidEndpointId;
    uint32_t mDefaultFeatureMap          = 0;
};

struct ClusterWithDelegate
{
    IntegrationDelegateWrapper integrationDelegateWrapper;
    LazyRegisteredServerCluster<ContentLaunchCluster> server;
};

ClusterWithDelegate gClusters[kContentLauncherMaxClusterCount];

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
        entry.integrationDelegateWrapper.SetCluster(endpointId, featureMap);
        entry.server.Create(endpointId, entry.integrationDelegateWrapper);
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
        // A permanently removed dynamic endpoint frees its slot for reuse by a different endpoint.
        if (mShutdownType == MatterClusterShutdownType::kPermanentRemove)
        {
            gClusters[clusterInstanceIndex].integrationDelegateWrapper.SetWrapped(nullptr);
        }
    }

private:
    const MatterClusterShutdownType mShutdownType;
};

} // namespace

void MatterContentLauncherClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = ContentLauncher::Id,
            .fixedClusterInstanceCount = kContentLauncherFixedClusterCount,
            .maxClusterInstanceCount   = kContentLauncherMaxClusterCount,
            .fetchFeatureMap           = true,
            .fetchOptionalAttributes   = false,
        },
        integrationDelegate);
}

void MatterContentLauncherClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = ContentLauncher::Id,
            .fixedClusterInstanceCount = kContentLauncherFixedClusterCount,
            .maxClusterInstanceCount   = kContentLauncherMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterContentLauncherPluginServerInitCallback() {}

void MatterContentLauncherPluginServerShutdownCallback() {}

namespace chip {
namespace app {
namespace Clusters {
namespace ContentLauncher {

// The delegate is stored next to the cluster slot instead of in the cluster, so the slot is resolved
// through ember metadata. The delegate survives the cluster being destroyed and created again.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t index = emberAfGetClusterServerEndpointIndex(endpoint, ContentLauncher::Id,
                                                          MATTER_DM_CONTENT_LAUNCHER_CLUSTER_SERVER_ENDPOINT_COUNT);
    if (index >= kContentLauncherMaxClusterCount)
    {
        ChipLogError(Zcl, "ContentLauncher cluster on endpoint %u not found", static_cast<unsigned>(endpoint));
        return;
    }

    gClusters[index].integrationDelegateWrapper.SetWrapped(delegate);
}

ContentLaunchCluster * FindClusterOnEndpoint(EndpointId endpoint)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * serverCluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpoint,
            .clusterId                 = ContentLauncher::Id,
            .fixedClusterInstanceCount = kContentLauncherFixedClusterCount,
            .maxClusterInstanceCount   = kContentLauncherMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<ContentLaunchCluster *>(serverCluster);
}

} // namespace ContentLauncher
} // namespace Clusters
} // namespace app
} // namespace chip
