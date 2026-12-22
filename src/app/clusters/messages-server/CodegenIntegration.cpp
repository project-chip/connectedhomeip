/**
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

#include <app/clusters/messages-server/CodegenIntegration.h>

#include <app/EventLogging.h>
#include <app/static-cluster-config/Messages.h>
#include <app/util/attribute-storage.h>
#include <app/util/config.h>
#include <app/util/endpoint-config-api.h>
#include <clusters/Messages/Events.h>
#include <data-model-providers/codegen/ClusterIntegration.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceConfig.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Messages;

namespace {

constexpr size_t kMessagesFixedClusterCount = Messages::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kMessagesMaxClusterCount   = kMessagesFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;

static_assert(kMessagesFixedClusterCount == MATTER_DM_MESSAGES_CLUSTER_SERVER_ENDPOINT_COUNT,
              "Messages static cluster config must match ZAP server endpoint count");
static_assert(kMessagesMaxClusterCount < kEmberInvalidEndpointIndex, "Messages cluster table size error");

/// Forwards each call to the SetDefaultDelegate value. That value can be set after the cluster
/// is created, so the wrapper checks it on every call.
class IntegrationDelegateWrapper final : public Messages::Delegate
{
public:
    /// Records `endpointId` so that a later SetCluster for the same endpoint keeps `wrapped`.
    void SetWrapped(EndpointId endpointId, Messages::Delegate * wrapped)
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

    CHIP_ERROR HandlePresentMessagesRequest(
        const ByteSpan & messageId, const MessagePriorityEnum & priority, const BitMask<MessageControlBitmap> & messageControl,
        const DataModel::Nullable<uint32_t> & startTime, const DataModel::Nullable<uint64_t> & duration,
        const CharSpan & messageText,
        const Optional<DataModel::DecodableList<Structs::MessageResponseOptionStruct::Type>> & responses,
        const Optional<CharSpan> & languageCode, const Optional<CharSpan> & messageUri, FabricIndex fabricIndex) override
    {
        VerifyOrReturnError(HasWrapped(), CHIP_IM_GLOBAL_STATUS(NotFound));
        return mWrapped->HandlePresentMessagesRequest(messageId, priority, messageControl, startTime, duration, messageText,
                                                      responses, languageCode, messageUri, fabricIndex);
    }

    CHIP_ERROR HandleCancelMessagesRequest(const DataModel::DecodableList<ByteSpan> & messageIds) override
    {
        VerifyOrReturnError(HasWrapped(), CHIP_ERROR_INCORRECT_STATE);
        return mWrapped->HandleCancelMessagesRequest(messageIds);
    }

    CHIP_ERROR HandleGetMessages(AttributeValueEncoder & encoder) override
    {
        VerifyOrReturnError(HasWrapped(), encoder.EncodeEmptyList());
        return mWrapped->HandleGetMessages(encoder);
    }

    CHIP_ERROR HandleGetActiveMessageIds(AttributeValueEncoder & encoder) override
    {
        VerifyOrReturnError(HasWrapped(), encoder.EncodeEmptyList());
        return mWrapped->HandleGetActiveMessageIds(encoder);
    }

    CHIP_ERROR HandleGetSupportedLanguageCodes(AttributeValueEncoder & encoder) override
    {
        VerifyOrReturnError(HasWrapped(), encoder.EncodeEmptyList());
        return mWrapped->HandleGetSupportedLanguageCodes(encoder);
    }

    CHIP_ERROR HandleGetSupportedMimeTypes(AttributeValueEncoder & encoder) override
    {
        VerifyOrReturnError(HasWrapped(), encoder.EncodeEmptyList());
        return mWrapped->HandleGetSupportedMimeTypes(encoder);
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        VerifyOrReturnValue(mWrapped != nullptr, mDefaultFeatureMap);
        return mWrapped->GetFeatureMap(endpoint);
    }

private:
    bool HasWrapped() const
    {
        if (mWrapped == nullptr)
        {
            ChipLogProgress(Zcl, "Messages cluster has no delegate set for endpoint:%u", static_cast<unsigned>(mEndpointId));
            return false;
        }
        return true;
    }

    Messages::Delegate * mWrapped = nullptr;
    EndpointId mEndpointId        = kInvalidEndpointId;
    uint32_t mDefaultFeatureMap   = 0;
};

struct ClusterWithDelegate
{
    IntegrationDelegateWrapper integrationDelegateWrapper;
    LazyRegisteredServerCluster<MessagesCluster> server;
};

ClusterWithDelegate gClusters[kMessagesMaxClusterCount];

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

void MatterMessagesClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = Messages::Id,
            .fixedClusterInstanceCount = kMessagesFixedClusterCount,
            .maxClusterInstanceCount   = kMessagesMaxClusterCount,
            .fetchFeatureMap           = true,
            .fetchOptionalAttributes   = false,
        },
        integrationDelegate);
}

void MatterMessagesClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = Messages::Id,
            .fixedClusterInstanceCount = kMessagesFixedClusterCount,
            .maxClusterInstanceCount   = kMessagesMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterMessagesPluginServerInitCallback() {}

void MatterMessagesPluginServerShutdownCallback() {}

namespace chip {
namespace app {
namespace Clusters {
namespace Messages {

// The delegate is kept in gClusters, not in the cluster, so it survives the cluster being recreated.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t index = emberAfGetClusterServerEndpointIndex(endpoint, Messages::Id, MATTER_DM_MESSAGES_CLUSTER_SERVER_ENDPOINT_COUNT);
    if (index >= kMessagesMaxClusterCount)
    {
        ChipLogError(Zcl, "Messages cluster on endpoint %u not found", static_cast<unsigned>(endpoint));
        return;
    }

    gClusters[index].integrationDelegateWrapper.SetWrapped(endpoint, delegate);
}

MessagesCluster * FindClusterOnEndpoint(EndpointId endpoint)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * serverCluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpoint,
            .clusterId                 = Messages::Id,
            .fixedClusterInstanceCount = kMessagesFixedClusterCount,
            .maxClusterInstanceCount   = kMessagesMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<MessagesCluster *>(serverCluster);
}

// These record events in the event log directly and do not use the cluster instance, so an
// application can record an event while the endpoint is disabled.
CHIP_ERROR LogMessageNotPresentedEvent(EndpointId endpoint, const ByteSpan & messageId, bool removedFromQueue,
                                       FabricIndex fabricIndex)
{
    Events::MessageNotPresented::Type event;
    event.messageID        = messageId;
    event.removedFromQueue = removedFromQueue;
    event.fabricIndex      = fabricIndex;

    EventNumber eventNumber;
    CHIP_ERROR err = LogEvent(event, endpoint, eventNumber);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "LogMessageNotPresentedEvent: unable to send event: %" CHIP_ERROR_FORMAT " [endpointId=%d]", err.Format(),
                     endpoint);
    }
    return err;
}

CHIP_ERROR LogMessageQueuedEvent(EndpointId endpoint, const ByteSpan & messageId)
{
    Events::MessageQueued::Type event;
    event.messageID = messageId;

    EventNumber eventNumber;
    CHIP_ERROR err = LogEvent(event, endpoint, eventNumber);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "LogMessageQueuedEvent: unable to send event: %" CHIP_ERROR_FORMAT " [endpointId=%d]", err.Format(),
                     endpoint);
    }
    return err;
}

CHIP_ERROR LogMessagePresentedEvent(EndpointId endpoint, const ByteSpan & messageId)
{
    Events::MessagePresented::Type event;
    event.messageID = messageId;

    EventNumber eventNumber;
    CHIP_ERROR err = LogEvent(event, endpoint, eventNumber);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "LogMessagePresentedEvent: unable to send event: %" CHIP_ERROR_FORMAT " [endpointId=%d]", err.Format(),
                     endpoint);
    }
    return err;
}

CHIP_ERROR LogMessageCompleteEvent(EndpointId endpoint, const ByteSpan & messageId,
                                   const Optional<DataModel::Nullable<uint32_t>> & responseId,
                                   const Optional<DataModel::Nullable<CharSpan>> & reply,
                                   const DataModel::Nullable<FutureMessagePreferenceEnum> & futureMessagesPreference)
{
    Events::MessageComplete::Type event;
    event.messageID                = messageId;
    event.responseID               = responseId;
    event.reply                    = reply;
    event.futureMessagesPreference = futureMessagesPreference;

    EventNumber eventNumber;
    CHIP_ERROR err = LogEvent(event, endpoint, eventNumber);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "LogMessageCompleteEvent: unable to send event: %" CHIP_ERROR_FORMAT " [endpointId=%d]", err.Format(),
                     endpoint);
    }
    return err;
}

} // namespace Messages
} // namespace Clusters
} // namespace app
} // namespace chip
