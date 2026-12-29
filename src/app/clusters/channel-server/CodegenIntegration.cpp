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

#include <app/clusters/channel-server/CodegenIntegration.h>

#include <app/static-cluster-config/Channel.h>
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
using namespace chip::app::Clusters::Channel;

namespace {

constexpr size_t kChannelFixedClusterCount = Channel::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kChannelMaxClusterCount   = kChannelFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;

static_assert(kChannelFixedClusterCount == MATTER_DM_CHANNEL_CLUSTER_SERVER_ENDPOINT_COUNT,
              "Channel static cluster config must match ZAP server endpoint count");
static_assert(kChannelMaxClusterCount < kEmberInvalidEndpointIndex, "Channel cluster table size error");

using ChangeChannelResponder = CommandResponseHelper<Commands::ChangeChannelResponse::Type>;
using ProgramGuideResponder  = CommandResponseHelper<Commands::ProgramGuideResponse::Type>;

/// Forwards each call to the ContentApp delegate on ContentApp endpoints, and to the
/// SetDefaultDelegate value otherwise. Both can be set after the cluster is created,
/// so the delegate is looked up on every call.
class IntegrationDelegateWrapper final : public Channel::Delegate
{
public:
    /// Records `endpointId` so that a later SetCluster for the same endpoint keeps `wrapped`.
    void SetWrapped(EndpointId endpointId, Channel::Delegate * wrapped)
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

    CHIP_ERROR HandleGetChannelList(AttributeValueEncoder & encoder) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetChannelList(encoder) : encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetLineup(AttributeValueEncoder & encoder) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetLineup(encoder) : encoder.EncodeNull();
    }

    CHIP_ERROR HandleGetCurrentChannel(AttributeValueEncoder & encoder) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr ? delegate->HandleGetCurrentChannel(encoder) : encoder.EncodeNull();
    }

    // With no delegate, `helper` is left unanswered and the cluster returns Failure.

    void HandleChangeChannel(ChangeChannelResponder & helper, const CharSpan & match) override
    {
        if (Channel::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleChangeChannel(helper, match);
        }
    }

    void HandleGetProgramGuide(ProgramGuideResponder & helper, const Optional<uint32_t> & startTime,
                               const Optional<uint32_t> & endTime,
                               const Optional<DataModel::DecodableList<ChannelInfo>> & channelList,
                               const Optional<PageToken> & pageToken, const Optional<BitMask<RecordingFlagBitmap>> & recordingFlag,
                               const Optional<DataModel::DecodableList<AdditionalInfo>> & externalIdList,
                               const Optional<ByteSpan> & data) override
    {
        if (Channel::Delegate * delegate = ResolveDelegate(mEndpointId))
        {
            delegate->HandleGetProgramGuide(helper, startTime, endTime, channelList, pageToken, recordingFlag, externalIdList,
                                            data);
        }
    }

    bool HandleChangeChannelByNumber(const uint16_t & majorNumber, const uint16_t & minorNumber) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr && delegate->HandleChangeChannelByNumber(majorNumber, minorNumber);
    }

    bool HandleSkipChannel(const int16_t & count) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr && delegate->HandleSkipChannel(count);
    }

    bool HandleRecordProgram(const CharSpan & programIdentifier, bool shouldRecordSeries,
                             const DataModel::DecodableList<AdditionalInfo> & externalIdList, const ByteSpan & data) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr && delegate->HandleRecordProgram(programIdentifier, shouldRecordSeries, externalIdList, data);
    }

    bool HandleCancelRecordProgram(const CharSpan & programIdentifier, bool shouldRecordSeries,
                                   const DataModel::DecodableList<AdditionalInfo> & externalIdList, const ByteSpan & data) override
    {
        Channel::Delegate * delegate = ResolveDelegate(mEndpointId);
        return delegate != nullptr &&
            delegate->HandleCancelRecordProgram(programIdentifier, shouldRecordSeries, externalIdList, data);
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        Channel::Delegate * delegate = ResolveDelegate(endpoint);
        VerifyOrReturnValue(delegate != nullptr, mDefaultFeatureMap);
        return delegate->GetFeatureMap(endpoint);
    }

private:
    Channel::Delegate * ResolveDelegate(EndpointId endpoint) const
    {
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        AppPlatform::ContentApp * app = AppPlatform::ContentAppPlatform::GetInstance().GetContentApp(endpoint);
        if (app != nullptr)
        {
            return LogIfNull(app->GetChannelDelegate(), endpoint);
        }
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
        return LogIfNull(mWrapped, endpoint);
    }

    static Channel::Delegate * LogIfNull(Channel::Delegate * delegate, EndpointId endpoint)
    {
        if (delegate == nullptr)
        {
            ChipLogProgress(Zcl, "Channel has no delegate set for endpoint:%u", static_cast<unsigned>(endpoint));
        }
        return delegate;
    }

    Channel::Delegate * mWrapped = nullptr;
    EndpointId mEndpointId       = kInvalidEndpointId;
    uint32_t mDefaultFeatureMap  = 0;
};

struct ClusterWithDelegate
{
    IntegrationDelegateWrapper integrationDelegateWrapper;
    LazyRegisteredServerCluster<ChannelCluster> server;
};

ClusterWithDelegate gClusters[kChannelMaxClusterCount];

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
                            ChannelCluster::Config{
                                .optionalAttributes = ChannelCluster::OptionalAttributeSet(optionalAttributeBits),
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

void MatterChannelClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = Channel::Id,
            .fixedClusterInstanceCount = kChannelFixedClusterCount,
            .maxClusterInstanceCount   = kChannelMaxClusterCount,
            .fetchFeatureMap           = true,
            .fetchOptionalAttributes   = true,
        },
        integrationDelegate);
}

void MatterChannelClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = Channel::Id,
            .fixedClusterInstanceCount = kChannelFixedClusterCount,
            .maxClusterInstanceCount   = kChannelMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterChannelPluginServerInitCallback() {}

void MatterChannelPluginServerShutdownCallback() {}

namespace chip {
namespace app {
namespace Clusters {
namespace Channel {

// The delegate is kept in gClusters, not in the cluster, so it survives the cluster being recreated.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t index = emberAfGetClusterServerEndpointIndex(endpoint, Channel::Id, MATTER_DM_CHANNEL_CLUSTER_SERVER_ENDPOINT_COUNT);
    if (index >= kChannelMaxClusterCount)
    {
        ChipLogError(Zcl, "Channel cluster on endpoint %u not found", static_cast<unsigned>(endpoint));
        return;
    }

    gClusters[index].integrationDelegateWrapper.SetWrapped(endpoint, delegate);
}

ChannelCluster * FindClusterOnEndpoint(EndpointId endpoint)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * serverCluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpoint,
            .clusterId                 = Channel::Id,
            .fixedClusterInstanceCount = kChannelFixedClusterCount,
            .maxClusterInstanceCount   = kChannelMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<ChannelCluster *>(serverCluster);
}

} // namespace Channel
} // namespace Clusters
} // namespace app
} // namespace chip
