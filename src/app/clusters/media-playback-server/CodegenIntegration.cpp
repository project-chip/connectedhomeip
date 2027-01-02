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

#include <app/clusters/media-playback-server/CodegenIntegration.h>

#include <app/static-cluster-config/MediaPlayback.h>
#include <app/util/attribute-storage.h>
#include <app/util/config.h>
#include <app/util/endpoint-config-api.h>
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
using namespace chip::app::Clusters::MediaPlayback;

namespace {

constexpr size_t kMediaPlaybackFixedClusterCount = MediaPlayback::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kMediaPlaybackMaxClusterCount   = kMediaPlaybackFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;

static_assert(kMediaPlaybackFixedClusterCount == MATTER_DM_MEDIA_PLAYBACK_CLUSTER_SERVER_ENDPOINT_COUNT,
              "MediaPlayback static cluster config must match ZAP server endpoint count");
static_assert(kMediaPlaybackMaxClusterCount < kEmberInvalidEndpointIndex, "MediaPlayback cluster table size error");

using PlaybackResponder = CommandResponseHelper<Commands::PlaybackResponse::Type>;

/// Forwards each call to the ContentApp delegate on ContentApp endpoints, and to the
/// SetDefaultDelegate value otherwise. Both can be set after the cluster is created,
/// so the delegate is looked up on every call.
class IntegrationDelegateWrapper final : public MediaPlayback::Delegate
{
public:
    /// Records `endpointId` so that a later SetCluster for the same endpoint keeps `wrapped`.
    void SetWrapped(EndpointId endpointId, MediaPlayback::Delegate * wrapped)
    {
        mEndpointId = endpointId;
        mWrapped    = wrapped;
    }

    void SetCluster(EndpointId endpointId, uint32_t defaultFeatureMap)
    {
        // A reused dynamic endpoint slot must not keep the old endpoint's delegate.
        if (endpointId != mEndpointId)
        {
            mWrapped = nullptr;
        }
        mEndpointId        = endpointId;
        mDefaultFeatureMap = defaultFeatureMap;
    }

    PlaybackStateEnum HandleGetCurrentState() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetCurrentState() : PlaybackStateEnum::kNotPlaying;
    }

    uint64_t HandleGetStartTime() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetStartTime() : 0;
    }

    uint64_t HandleGetDuration() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetDuration() : 0;
    }

    CHIP_ERROR HandleGetSampledPosition(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetSampledPosition(encoder) : encoder.EncodeNull();
    }

    float HandleGetPlaybackSpeed() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetPlaybackSpeed() : 0;
    }

    uint64_t HandleGetSeekRangeStart() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetSeekRangeStart() : 0;
    }

    uint64_t HandleGetSeekRangeEnd() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetSeekRangeEnd() : 0;
    }

    CHIP_ERROR HandleGetActiveAudioTrack(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetActiveAudioTrack(encoder) : encoder.EncodeNull();
    }

    CHIP_ERROR HandleGetAvailableAudioTracks(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetAvailableAudioTracks(encoder) : encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetActiveTextTrack(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetActiveTextTrack(encoder) : encoder.EncodeNull();
    }

    CHIP_ERROR HandleGetAvailableTextTracks(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetAvailableTextTracks(encoder) : encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetAvailableCommands(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetAvailableCommands(encoder) : encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetContentInfo(AttributeValueEncoder & encoder) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetContentInfo(encoder) : encoder.EncodeNull();
    }

    // With no delegate, `helper` is left unanswered and the cluster returns Failure.

    void HandlePlay(PlaybackResponder & helper) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandlePlay(helper);
        }
    }

    void HandlePause(PlaybackResponder & helper) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandlePause(helper);
        }
    }

    void HandleStop(PlaybackResponder & helper) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleStop(helper);
        }
    }

    void HandleFastForward(PlaybackResponder & helper, const Optional<bool> & audioAdvanceUnmuted) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleFastForward(helper, audioAdvanceUnmuted);
        }
    }

    void HandlePrevious(PlaybackResponder & helper) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandlePrevious(helper);
        }
    }

    void HandleRewind(PlaybackResponder & helper, const Optional<bool> & audioAdvanceUnmuted) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleRewind(helper, audioAdvanceUnmuted);
        }
    }

    void HandleSkipBackward(PlaybackResponder & helper, const uint64_t & deltaPositionMilliseconds) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleSkipBackward(helper, deltaPositionMilliseconds);
        }
    }

    void HandleSkipForward(PlaybackResponder & helper, const uint64_t & deltaPositionMilliseconds) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleSkipForward(helper, deltaPositionMilliseconds);
        }
    }

    void HandleSeek(PlaybackResponder & helper, const uint64_t & positionMilliseconds) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleSeek(helper, positionMilliseconds);
        }
    }

    void HandleNext(PlaybackResponder & helper) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleNext(helper);
        }
    }

    void HandleStartOver(PlaybackResponder & helper) override
    {
        if (MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleStartOver(helper);
        }
    }

    bool HandleActivateAudioTrack(const CharSpan & trackId, const uint8_t & audioOutputIndex) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr && delegate->HandleActivateAudioTrack(trackId, audioOutputIndex);
    }

    bool HandleActivateTextTrack(const CharSpan & trackId) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr && delegate->HandleActivateTextTrack(trackId);
    }

    bool HandleDeactivateTextTrack() override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr && delegate->HandleDeactivateTextTrack();
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        MediaPlayback::Delegate * delegate = ResolveDelegate(endpoint);
        VerifyOrReturnValue(delegate != nullptr, mDefaultFeatureMap);
        return delegate->GetFeatureMap(endpoint);
    }

private:
    MediaPlayback::Delegate * ResolveDelegate(EndpointId endpoint) const
    {
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        AppPlatform::ContentApp * app = AppPlatform::ContentAppPlatform::GetInstance().GetContentApp(endpoint);
        if (app != nullptr)
        {
            return LogIfNull(app->GetMediaPlaybackDelegate(), endpoint);
        }
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        return LogIfNull(mWrapped, endpoint);
    }

    static MediaPlayback::Delegate * LogIfNull(MediaPlayback::Delegate * delegate, EndpointId endpoint)
    {
        if (delegate == nullptr)
        {
            ChipLogProgress(Zcl, "Media Playback has no delegate set for endpoint:%u", static_cast<unsigned>(endpoint));
        }
        return delegate;
    }

    MediaPlayback::Delegate * mWrapped = nullptr;
    EndpointId mEndpointId             = kInvalidEndpointId;
    uint32_t mDefaultFeatureMap        = 0;
};

struct ClusterWithDelegate
{
    IntegrationDelegateWrapper integrationDelegateWrapper;
    LazyRegisteredServerCluster<MediaPlaybackCluster> server;
};

ClusterWithDelegate gClusters[kMediaPlaybackMaxClusterCount];

MediaPlaybackCluster::OptionalCommandSet LoadOptionalCommands(EndpointId endpointId)
{
    uint32_t enabledCommands = 0;

    // Not null: CreateRegistration is only called for endpoints that have the cluster.
    const EmberAfCluster * cluster = emberAfFindServerCluster(endpointId, MediaPlayback::Id);
    if (cluster->acceptedCommandList != nullptr)
    {
        for (const CommandId * cmd = cluster->acceptedCommandList; *cmd != kInvalidCommandId; cmd++)
        {
            if (*cmd < 32)
            {
                enabledCommands |= 1u << *cmd;
            }
            else
            {
                ChipLogError(Zcl, "MediaPlayback: ignoring command " ChipLogFormatMEI " (>= 32)", ChipLogValueMEI(*cmd));
            }
        }
    }
    return MediaPlaybackCluster::OptionalCommandSet(enabledCommands);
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
        ClusterWithDelegate & entry = gClusters[clusterInstanceIndex];
        entry.integrationDelegateWrapper.SetCluster(endpointId, featureMap);
        entry.server.Create(endpointId, entry.integrationDelegateWrapper,
                            MediaPlaybackCluster::Config{
                                .optionalAttributes = MediaPlaybackCluster::OptionalAttributeSet(optionalAttributeBits),
                                .optionalCommands   = LoadOptionalCommands(endpointId),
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

void MatterMediaPlaybackClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = MediaPlayback::Id,
            .fixedClusterInstanceCount = kMediaPlaybackFixedClusterCount,
            .maxClusterInstanceCount   = kMediaPlaybackMaxClusterCount,
            .fetchFeatureMap           = true,
            .fetchOptionalAttributes   = true,
        },
        integrationDelegate);
}

void MatterMediaPlaybackClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = MediaPlayback::Id,
            .fixedClusterInstanceCount = kMediaPlaybackFixedClusterCount,
            .maxClusterInstanceCount   = kMediaPlaybackMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterMediaPlaybackPluginServerInitCallback() {}

void MatterMediaPlaybackPluginServerShutdownCallback() {}

namespace chip {
namespace app {
namespace Clusters {
namespace MediaPlayback {

// The delegate is kept in gClusters, not in the cluster, so it survives the cluster being recreated.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t index =
        emberAfGetClusterServerEndpointIndex(endpoint, MediaPlayback::Id, MATTER_DM_MEDIA_PLAYBACK_CLUSTER_SERVER_ENDPOINT_COUNT);
    if (index >= kMediaPlaybackMaxClusterCount)
    {
        ChipLogError(Zcl, "MediaPlayback cluster on endpoint %u not found", static_cast<unsigned>(endpoint));
        return;
    }

    gClusters[index].integrationDelegateWrapper.SetWrapped(endpoint, delegate);
}

MediaPlaybackCluster * FindClusterOnEndpoint(EndpointId endpoint)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * serverCluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpoint,
            .clusterId                 = MediaPlayback::Id,
            .fixedClusterInstanceCount = kMediaPlaybackFixedClusterCount,
            .maxClusterInstanceCount   = kMediaPlaybackMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<MediaPlaybackCluster *>(serverCluster);
}

} // namespace MediaPlayback
} // namespace Clusters
} // namespace app
} // namespace chip
