/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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
#include <algorithm>
#include <map>
#include <optional>
#include <vector>

#include <pw_unit_test/framework.h>

#include <app-common/zap-generated/cluster-objects.h>
#include <app/CommandHandler.h>
#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/EventManagement.h>
#include <app/InteractionModelEngine.h>
#include <app/MessageDef/EventDataIB.h>
#include <app/MessageDef/EventReportIB.h>
#include <app/clusters/push-av-stream-transport-server/MigratePushAvStreamTransportServerStorage.h>
#include <app/clusters/push-av-stream-transport-server/PushAVStreamTransportCluster.h>
#include <app/clusters/tls-client-management-server/TLSClientManagementCluster.h>
#include <app/persistence/AttributePersistenceProvider.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/FabricTestFixture.h>
#include <app/server-cluster/testing/MockCommandHandler.h>
#include <app/tests/AppTestContext.h>
#include <credentials/FabricTable.h>
#include <lib/core/Optional.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/core/TLVDebug.h>
#include <lib/core/TLVUtilities.h>
#include <lib/support/CHIPCounter.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/ScopedMemoryBuffer.h>
#include <lib/support/Span.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/RAIIMockClock.h>

namespace chip {
namespace app {

using namespace Clusters;
using namespace Clusters::PushAvStreamTransport;

static uint8_t gDebugEventBuffer[120];
static uint8_t gInfoEventBuffer[1024];
static uint8_t gCritEventBuffer[120];
static CircularEventBuffer gCircularEventBuffer[3];

class MockEventLogging : public Testing::AppContext
{
public:
    MockEventLogging() : mClusterTester(mServer) {}

    void SetUp() override
    {
        const LogStorageResources logStorageResources[] = {
            { &gDebugEventBuffer[0], sizeof(gDebugEventBuffer), PriorityLevel::Debug },
            { &gInfoEventBuffer[0], sizeof(gInfoEventBuffer), PriorityLevel::Info },
            { &gCritEventBuffer[0], sizeof(gCritEventBuffer), PriorityLevel::Critical },
        };

        AppContext::SetUp();

        ASSERT_EQ(mEventCounter.Init(0), CHIP_NO_ERROR);

        EventManagement::CreateEventManagement(&GetExchangeManager(), std::size(logStorageResources), gCircularEventBuffer,
                                               logStorageResources, &mEventCounter);

        ASSERT_EQ(mFabricHelper.SetUpTestFabric(mFabricIndex), CHIP_NO_ERROR);
    }

    void TearDown() override
    {
        mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
        ASSERT_EQ(mFabricHelper.TearDownTestFabric(mFabricIndex), CHIP_NO_ERROR);
        EventManagement::DestroyEventManagement();
        AppContext::TearDown();
    }

protected:
    MonotonicallyIncreasingCounter<EventNumber> mEventCounter;
    // Connections are fabric-scoped, so the cluster is tested against a commissioned test fabric.
    FabricIndex mFabricIndex = 1;
    chip::Testing::TestServerClusterContext mFabricContext; // provides storage for the test fabric
    chip::Testing::FabricTestFixture mFabricHelper{ &mFabricContext.StorageDelegate() };
    Clusters::PushAvStreamTransportServer mServer{ 1, BitFlags<Clusters::PushAvStreamTransport::Feature>(1),
                                                   mFabricHelper.GetFabricTable() };
    chip::Testing::ClusterTester mClusterTester;
};

class MockEventLoggingNoPerZoneSensitivity : public Testing::AppContext
{
public:
    MockEventLoggingNoPerZoneSensitivity() : mClusterTester(mServer) {}

    void SetUp() override
    {
        const LogStorageResources logStorageResources[] = {
            { &gDebugEventBuffer[0], sizeof(gDebugEventBuffer), PriorityLevel::Debug },
            { &gInfoEventBuffer[0], sizeof(gInfoEventBuffer), PriorityLevel::Info },
            { &gCritEventBuffer[0], sizeof(gCritEventBuffer), PriorityLevel::Critical },
        };

        AppContext::SetUp();

        ASSERT_EQ(mEventCounter.Init(0), CHIP_NO_ERROR);

        EventManagement::CreateEventManagement(&GetExchangeManager(), std::size(logStorageResources), gCircularEventBuffer,
                                               logStorageResources, &mEventCounter);

        ASSERT_EQ(mFabricHelper.SetUpTestFabric(mFabricIndex), CHIP_NO_ERROR);
    }

    void TearDown() override
    {
        mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
        ASSERT_EQ(mFabricHelper.TearDownTestFabric(mFabricIndex), CHIP_NO_ERROR);
        EventManagement::DestroyEventManagement();
        AppContext::TearDown();
    }

protected:
    MonotonicallyIncreasingCounter<EventNumber> mEventCounter;
    FabricIndex mFabricIndex = 1;
    chip::Testing::TestServerClusterContext mFabricContext; // provides storage for the test fabric
    chip::Testing::FabricTestFixture mFabricHelper{ &mFabricContext.StorageDelegate() };
    Clusters::PushAvStreamTransportServer mServer{ 1, BitFlags<Clusters::PushAvStreamTransport::Feature>(),
                                                   mFabricHelper.GetFabricTable() };
    chip::Testing::ClusterTester mClusterTester;
};

} // namespace app
} // namespace chip

namespace chip {
namespace app {
namespace Clusters {
namespace PushAvStreamTransport {

using TransportZoneOptionsDecodableStruct              = Structs::TransportZoneOptionsStruct::DecodableType;
using TransportTriggerOptionsDecodableStruct           = Structs::TransportTriggerOptionsStruct::DecodableType;
using TransportMotionTriggerTimeControlDecodableStruct = Structs::TransportMotionTriggerTimeControlStruct::DecodableType;
using TransportOptionsDecodableStruct                  = Structs::TransportOptionsStruct::DecodableType;

using namespace Protocols::InteractionModel;

struct PushAvStream
{
    uint16_t id;
    TransportOptionsStruct transportOptions;
    TransportStatusEnum transportStatus;
    PushAvStreamTransportStatusEnum connectionStatus;
};
class TestPushAVStreamTransportDelegateImpl : public PushAvStreamTransportDelegate
{
public:
    Protocols::InteractionModel::Status AllocatePushTransport(const TransportOptionsStruct & transportOptions,
                                                              const uint16_t connectionID,
                                                              FabricIndex accessingFabricIndex) override
    {
        PushAvStream stream{ connectionID, transportOptions, TransportStatusEnum::kInactive,
                             PushAvStreamTransportStatusEnum::kIdle };

        /*Store the allocated stream persistently*/
        pushavStreams.push_back(stream);

        return Status::Success;
    }

    std::vector<uint16_t> deallocatedConnectionIds;

    Protocols::InteractionModel::Status DeallocatePushTransport(const uint16_t connectionID) override
    {
        pushavStreams.erase(std::remove_if(pushavStreams.begin(), pushavStreams.end(),
                                           [connectionID](const PushAvStream & stream) { return stream.id == connectionID; }),
                            pushavStreams.end());
        deallocatedConnectionIds.push_back(connectionID);
        ChipLogProgress(Zcl, "Deallocated Push AV Stream with ID: %d", connectionID);
        return Status::Success;
    }

    Protocols::InteractionModel::Status ModifyPushTransport(const uint16_t connectionID,
                                                            const TransportOptionsStorage transportOptions) override
    {
        for (PushAvStream & stream : pushavStreams)
        {
            if (stream.id == connectionID)
            {
                ChipLogProgress(Zcl, "Modified Push AV Stream with ID: %d", connectionID);
                return Status::Success;
            }
        }
        ChipLogError(Zcl, "Allocated Push AV Stream with ID: %d not found", connectionID);
        return Status::NotFound;
    }

    Protocols::InteractionModel::Status SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                           TransportStatusEnum transportStatus) override
    {
        for (PushAvStream & stream : pushavStreams)
        {
            for (uint16_t connectionID : connectionIDList)
            {
                if (stream.id == connectionID)
                {
                    stream.transportStatus = transportStatus;
                    ChipLogProgress(Zcl, "Set Transport Status for Push AV Stream with ID: %d", connectionID);
                }
            }
        }
        return Status::Success;
    }

    Protocols::InteractionModel::Status
    ManuallyTriggerTransport(const uint16_t connectionID, TriggerActivationReasonEnum activationReason,
                             const Optional<Structs::TransportMotionTriggerTimeControlStruct::DecodableType> & timeControl) override
    {
        // TODO: Validates the requested stream usage against the camera's resource management and stream priority policies.
        for (PushAvStream & stream : pushavStreams)
        {
            if (stream.id == connectionID)
            {
                stream.connectionStatus = PushAvStreamTransportStatusEnum::kBusy;
                ChipLogProgress(Zcl, "Transport triggered for Push AV Stream with ID: %d", connectionID);
            }
        }
        return Status::Success;
    }

    bool ValidateStreamUsage(StreamUsageEnum streamUsage) override { return true; }

    bool ValidateSegmentDuration(uint16_t segmentDuration, const Optional<DataModel::Nullable<uint16_t>> & videoStreamId) override
    {
        return true;
    }

    bool ValidateMaxPreRollLength(uint16_t maxPreRollLength, const DataModel::Nullable<uint16_t> & videoStreamId) override
    {
        return true;
    }

    Protocols::InteractionModel::Status
    ValidateBandwidthLimit(StreamUsageEnum streamUsage, const Optional<DataModel::Nullable<uint16_t>> & videoStreamId,
                           const Optional<DataModel::Nullable<uint16_t>> & audioStreamId) override
    {
        // TODO: Validates the requested stream usage against the camera's resource management.
        // Returning Status::Success to pass through checks in the Server Implementation.
        return Status::Success;
    }

    Protocols::InteractionModel::Status SelectVideoStream(StreamUsageEnum streamUsage, uint16_t & videoStreamId) override
    {
        // TODO: Select and Assign videoStreamID from the allocated videoStreams
        // Returning Status::Success to pass through checks in the Server Implementation.
        return Status::Success;
    }

    Protocols::InteractionModel::Status SelectAudioStream(StreamUsageEnum streamUsage, uint16_t & audioStreamId) override
    {
        // TODO: Select and Assign audioStreamID from the allocated audioStreams
        // Returning Status::Success to pass through checks in the Server Implementation.
        return Status::Success;
    }

    Protocols::InteractionModel::Status SetVideoStream(uint16_t videoStreamId) override
    {
        // TODO: Validate videoStreamID from the allocated videoStreams
        // Returning Status::Success to pass through checks in the Server Implementation.
        return Status::Success;
    }

    Protocols::InteractionModel::Status SetAudioStream(uint16_t audioStreamId) override
    {
        // TODO: Validate audioStreamID from the allocated audioStreams
        // Returning Status::Success to pass through checks in the Server Implementation.
        return Status::Success;
    }

    Protocols::InteractionModel::Status ValidateZoneId(uint16_t zoneId) override
    {
        // TODO: Validate zoneId from the allocated zones
        // Returning Status::Success to pass through checks in the Server Implementation.
        return Status::Success;
    }

    bool ValidateMotionZoneListSize(size_t zoneListSize) override
    {
        // TODO: Validate motion zone size
        // Returning true to pass through checks in the Server Implementation.
        return true;
    }

    PushAvStreamTransportStatusEnum GetTransportBusyStatus(const uint16_t connectionID) override
    {
        for (PushAvStream & stream : pushavStreams)
        {
            if (stream.id == connectionID)
            {
                return stream.connectionStatus;
            }
        }
        return PushAvStreamTransportStatusEnum::kUnknown;
    }

    CHIP_ERROR IsHardPrivacyModeActive(bool & isActive) override
    {
        isActive = false;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR IsSoftRecordingPrivacyModeActive(bool & isActive) override
    {
        isActive = false;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR IsSoftLivestreamPrivacyModeActive(bool & isActive) override
    {
        isActive = false;
        return CHIP_NO_ERROR;
    }

    void OnAttributeChanged(AttributeId attributeId) override
    {
        ChipLogProgress(Zcl, "Attribute changed for AttributeId = " ChipLogFormatMEI, ChipLogValueMEI(attributeId));
    }

    void Init() { ChipLogProgress(Zcl, "Push AV Stream Transport Initialized"); }

    CHIP_ERROR LoadCurrentConnections(std::vector<TransportConfigurationStorage> & currentConnections) override
    {
        ChipLogProgress(Zcl, "Push AV Current Connections loaded");
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR PersistentAttributesLoadedCallback() override
    {
        ChipLogProgress(Zcl, "Persistent attributes loaded");
        return CHIP_NO_ERROR;
    }

    void SetTLSCerts(Tls::CertificateTable::BufferedClientCert & clientCertEntry,
                     Tls::CertificateTable::BufferedRootCert & rootCertEntry) override
    {
        setTLSCertsCalls++;
    }

    int setTLSCertsCalls = 0;

    void SetPushAvStreamTransportServer(PushAvStreamTransportServer * server) override
    {
        // No-op implementation for tests
    }
    bool GetCMAFSessionNumber(const uint16_t connectionID, uint64_t & sessionNumber) override
    {
        // Mock implementation for tests - return a simple session number
        sessionNumber = static_cast<uint64_t>(connectionID) + 2000;
        return true;
    }

private:
    std::vector<Clusters::PushAvStreamTransport::PushAvStream> pushavStreams;
};

// Records SetTransportStatus calls and refuses deallocation, as a delegate does while a
// transport is uploading.
class BusyDeallocateDelegate : public TestPushAVStreamTransportDelegateImpl
{
public:
    Protocols::InteractionModel::Status DeallocatePushTransport(const uint16_t connectionID) override
    {
        return Protocols::InteractionModel::Status::Busy;
    }

    Protocols::InteractionModel::Status SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                           TransportStatusEnum transportStatus) override
    {
        mSetStatusCalls.emplace_back(connectionIDList, transportStatus);
        return TestPushAVStreamTransportDelegateImpl::SetTransportStatus(connectionIDList, transportStatus);
    }

    std::vector<std::pair<std::vector<uint16_t>, TransportStatusEnum>> mSetStatusCalls;
};

// Records ModifyPushTransport TLS endpoints, SetTransportStatus calls, and each connection's latest status.
class RecordingDelegate : public TestPushAVStreamTransportDelegateImpl
{
public:
    Protocols::InteractionModel::Status ModifyPushTransport(const uint16_t connectionID,
                                                            const TransportOptionsStorage transportOptions) override
    {
        modifiedTLSEndpointIDs.push_back(transportOptions.TLSEndpointID);
        return TestPushAVStreamTransportDelegateImpl::ModifyPushTransport(connectionID, transportOptions);
    }

    Protocols::InteractionModel::Status SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                           TransportStatusEnum transportStatus) override
    {
        for (uint16_t connectionID : connectionIDList)
        {
            statusByConnection[connectionID] = transportStatus;
        }
        setStatusCalls.push_back({ connectionIDList, transportStatus });
        return TestPushAVStreamTransportDelegateImpl::SetTransportStatus(connectionIDList, transportStatus);
    }

    struct SetStatusCall
    {
        std::vector<uint16_t> connectionIDs;
        TransportStatusEnum status;
    };

    std::vector<uint16_t> modifiedTLSEndpointIDs;
    std::map<uint16_t, TransportStatusEnum> statusByConnection;
    std::vector<SetStatusCall> setStatusCalls;
};

// Rejects activating any list that includes rejectedActivationID, as the camera app does for a connection whose restore
// failed.
class RejectingActivationDelegate : public RecordingDelegate
{
public:
    Protocols::InteractionModel::Status SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                           TransportStatusEnum transportStatus) override
    {
        if (rejectedActivationID.has_value() && transportStatus == TransportStatusEnum::kActive &&
            std::find(connectionIDList.begin(), connectionIDList.end(), *rejectedActivationID) != connectionIDList.end())
        {
            return Protocols::InteractionModel::Status::Failure;
        }
        return RecordingDelegate::SetTransportStatus(connectionIDList, transportStatus);
    }

    std::optional<uint16_t> rejectedActivationID;
};

class TestTLSClientManagementDelegate : public TLSClientManagementDelegate
{

public:
    CHIP_ERROR Init(PersistentStorageDelegate & storage) override { return CHIP_NO_ERROR; }

    CHIP_ERROR ForEachEndpoint(EndpointId matterEndpoint, FabricIndex fabric, LoadedEndpointCallback callback) override
    {
        return CHIP_NO_ERROR;
    }

    Protocols::InteractionModel::ClusterStatusCode
    ProvisionEndpoint(EndpointId matterEndpoint, FabricIndex fabric,
                      const TlsClientManagement::Commands::ProvisionEndpoint::DecodableType & provisionReq,
                      uint16_t & endpointID) override
    {
        return ClusterStatusCode(Status::Success);
    }

    CHIP_ERROR FindProvisionedEndpointByID(EndpointId matterEndpoint, FabricIndex fabric, uint16_t endpointID,
                                           LoadedEndpointCallback callback) override
    {
        return CHIP_NO_ERROR;
    }

    Protocols::InteractionModel::Status RemoveProvisionedEndpointByID(EndpointId matterEndpoint, FabricIndex fabric,
                                                                      uint16_t endpointID) override
    {
        return Status::Success;
    }

    CHIP_ERROR RootCertCanBeRemoved(EndpointId matterEndpoint, FabricIndex fabric, Tls::TLSCAID id) override
    {
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR ClientCertCanBeRemoved(EndpointId matterEndpoint, FabricIndex fabric, Tls::TLSCCDID id) override
    {
        return CHIP_NO_ERROR;
    }

    void RemoveFabric(FabricIndex fabric) override {}

    CHIP_ERROR MutateEndpointReferenceCount(EndpointId matterEndpoint, FabricIndex fabric, uint16_t endpointID,
                                            int8_t delta) override
    {
        VerifyOrReturnError(endpointID != kUnprovisionedTLSEndpointID, CHIP_ERROR_NOT_FOUND);
        referenceCounts[endpointID] += delta;
        return CHIP_NO_ERROR;
    }

    static constexpr uint16_t kUnprovisionedTLSEndpointID = 99;

    std::map<uint16_t, int> referenceCounts;
};

// Yields an endpoint whose ccdid is null. TlsClientManagement stores such an endpoint, since a null ccdid
// means the endpoint is used without a client certificate.
class TestTLSClientManagementDelegateNullClientCertId : public TestTLSClientManagementDelegate
{
public:
    CHIP_ERROR FindProvisionedEndpointByID(EndpointId matterEndpoint, FabricIndex fabric, uint16_t endpointID,
                                           LoadedEndpointCallback callback) override
    {
        TlsClientManagement::Structs::TLSEndpointStruct::DecodableType endpoint;
        endpoint.endpointID = endpointID;
        endpoint.caid       = 0;
        endpoint.ccdid.SetNull();
        return callback(endpoint);
    }
};

// Reports the ReferenceCount recorded in referenceCounts, as a delegate that persists the count does. The endpoint
// kNoClientCertTLSEndpointID is provisioned without a client certificate.
class TestTLSClientManagementDelegateReportingCounts : public TestTLSClientManagementDelegate
{
public:
    CHIP_ERROR FindProvisionedEndpointByID(EndpointId matterEndpoint, FabricIndex fabric, uint16_t endpointID,
                                           LoadedEndpointCallback callback) override
    {
        VerifyOrReturnError(endpointID != kUnprovisionedTLSEndpointID, CHIP_ERROR_NOT_FOUND);
        VerifyOrReturnError(!failingEndpointID.has_value() || endpointID != *failingEndpointID, CHIP_ERROR_READ_FAILED);
        TlsClientManagement::Structs::TLSEndpointStruct::DecodableType endpoint;
        endpoint.endpointID = endpointID;
        endpoint.caid       = 0;
        if (endpointID != kNoClientCertTLSEndpointID)
        {
            endpoint.ccdid.SetNonNull(1);
        }
        endpoint.referenceCount = static_cast<uint8_t>(referenceCounts[endpointID]);
        return callback(endpoint);
    }

    static constexpr uint16_t kNoClientCertTLSEndpointID = 98;

    // Loading this endpoint fails, as when its stored certificates cannot be read.
    std::optional<uint16_t> failingEndpointID;
};

class TestPushAVStreamTransportServerLogic : public ::testing::Test
{
public:
    TestPushAVStreamTransportServerLogic() : mClusterTester(mServer) {}

    static void SetUpTestSuite() { ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_EQ(mFabricHelper.SetUpTestFabric(mFabricIndex), CHIP_NO_ERROR); }
    void TearDown() override
    {
        mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
        ASSERT_EQ(mFabricHelper.TearDownTestFabric(mFabricIndex), CHIP_NO_ERROR);
    }

protected:
    // Connections are fabric-scoped, so the cluster is tested against a commissioned test fabric.
    FabricIndex mFabricIndex = 1;
    chip::Testing::TestServerClusterContext mFabricContext; // provides storage for the test fabric
    chip::Testing::FabricTestFixture mFabricHelper{ &mFabricContext.StorageDelegate() };
    PushAvStreamTransportServer mServer{ 1, BitFlags<Feature>(1), mFabricHelper.GetFabricTable() };
    chip::Testing::ClusterTester mClusterTester;
};

TEST_F(TestPushAVStreamTransportServerLogic, AllocatePushTransportRejectsEndpointWithNullClientCertificateId)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    triggerOptions.triggerType = TransportTriggerTypeEnum::kContinuous;

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateNullClientCertId tlsClientManagementDelegate;

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    // The endpoint carries no client certificate, so no transport is allocated and the command reports
    // InvalidTLSEndpoint rather than returning a response.
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 0);
    EXPECT_FALSE(commandHandler.HasResponse());
    ASSERT_TRUE(commandHandler.HasStatus());
    ASSERT_EQ(commandHandler.GetStatuses().size(), (size_t) 1);

    const auto & status = commandHandler.GetStatuses()[0].status;
    ASSERT_TRUE(status.GetClusterSpecificCode().has_value());
    EXPECT_EQ(status.GetClusterSpecificCode().value(), to_underlying(StatusCodeEnum::kInvalidTLSEndpoint));
}

// Removing a fabric deallocates only that fabric's connections; other fabrics' connections survive.
TEST_F(TestPushAVStreamTransportServerLogic, TestFabricRemovedDeallocatesConnections)
{
    chip::Testing::TestServerClusterContext context;
    chip::Testing::FabricTestFixture fabricHelper{ &context.StorageDelegate() };

    FabricIndex fabric1 = 1;
    ASSERT_EQ(fabricHelper.SetUpTestFabric(fabric1), CHIP_NO_ERROR);
    FabricIndex fabric2 = 2;
    ASSERT_EQ(fabricHelper.AddAdditionalTestFabric(fabric2), CHIP_NO_ERROR);

    PushAvStreamTransportServer server(1, BitFlags<Feature>(1), fabricHelper.GetFabricTable());
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    triggerOptions.triggerType = TransportTriggerTypeEnum::kContinuous;

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    server.GetLogic().SetDelegate(&mockDelegate);
    server.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    Testing::MockCommandHandler commandHandler;
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    commandHandler.SetFabricIndex(fabric1);
    EXPECT_EQ(server.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    commandHandler.SetFabricIndex(fabric2);
    EXPECT_EQ(server.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    ASSERT_EQ(server.GetLogic().mCurrentConnections.size(), (size_t) 2);
    uint16_t fabric1ConnectionID = server.GetLogic().mCurrentConnections[0].connectionID;
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 2);

    // Removing fabric1 fires OnFabricRemoved: fabric1's connection is deallocated, fabric2's remains.
    EXPECT_EQ(fabricHelper.GetFabricTable().Delete(fabric1), CHIP_NO_ERROR);

    ASSERT_EQ(mockDelegate.deallocatedConnectionIds.size(), (size_t) 1);
    EXPECT_EQ(mockDelegate.deallocatedConnectionIds[0], fabric1ConnectionID);

    ASSERT_EQ(server.GetLogic().mCurrentConnections.size(), (size_t) 1);
    EXPECT_EQ(server.GetLogic().mCurrentConnections[0].GetFabricIndex(), fabric2);

    // TLS Client Management deletes fabric1's TLS endpoints with the fabric, so the removed connection does not release
    // its reference. The mock counts per endpoint ID, which both fabrics use.
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 2);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
    ASSERT_EQ(fabricHelper.TearDownTestFabric(fabric2), CHIP_NO_ERROR);
}

// Persisting CurrentConnections to storage, with writes failing on demand.
class FailWritesAttributePersistenceProvider : public AttributePersistenceProvider
{
public:
    FailWritesAttributePersistenceProvider(AttributePersistenceProvider & backing) : mBacking(backing) {}

    void FailWrites(bool enabled) { mFailWrites = enabled; }

    CHIP_ERROR WriteValue(const ConcreteAttributePath & aPath, const ByteSpan & aValue) override
    {
        VerifyOrReturnError(!mFailWrites, CHIP_ERROR_WRITE_FAILED);
        return mBacking.WriteValue(aPath, aValue);
    }

    CHIP_ERROR ReadValue(const ConcreteAttributePath & aPath, MutableByteSpan & aValue) override
    {
        return mBacking.ReadValue(aPath, aValue);
    }

private:
    AttributePersistenceProvider & mBacking;
    bool mFailWrites = false;
};

// A storage failure while persisting a fabric removal keeps the connection evicted instead of
// restoring an entry whose fabric is gone, and a restart drops the stale entry from storage.
TEST_F(TestPushAVStreamTransportServerLogic, TestFabricRemovedKeepsConnectionEvictedOnStoreFailure)
{
    chip::Testing::TestServerClusterContext context;
    chip::Testing::FabricTestFixture fabricHelper{ &context.StorageDelegate() };

    FabricIndex fabric1 = 1;
    ASSERT_EQ(fabricHelper.SetUpTestFabric(fabric1), CHIP_NO_ERROR);

    FailWritesAttributePersistenceProvider failingProvider(context.AttributePersistenceProvider());
    app::ServerClusterContext failingContext{ context.Get().provider, context.Get().storage, failingProvider,
                                              context.Get().interactionContext };

    PushAvStreamTransportServer server(1, BitFlags<Feature>(1), fabricHelper.GetFabricTable());
    ASSERT_EQ(server.Startup(failingContext), CHIP_NO_ERROR);

    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    triggerOptions.triggerType = TransportTriggerTypeEnum::kContinuous;

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    server.GetLogic().SetDelegate(&mockDelegate);
    server.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    Testing::MockCommandHandler commandHandler;
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    commandHandler.SetFabricIndex(fabric1);
    EXPECT_EQ(server.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    ASSERT_EQ(server.GetLogic().mCurrentConnections.size(), (size_t) 1);

    failingProvider.FailWrites(true);

    EXPECT_EQ(fabricHelper.GetFabricTable().Delete(fabric1), CHIP_NO_ERROR);

    ASSERT_EQ(mockDelegate.deallocatedConnectionIds.size(), (size_t) 1);
    // The storage write fails, but the entry must stay evicted rather than being restored.
    EXPECT_EQ(server.GetLogic().mCurrentConnections.size(), (size_t) 0);

    // Simulate a restart with failing storage writes: the stale entry is loaded, dropped by the
    // filter, and stays evicted even though persisting the corrected list fails.
    failingProvider.FailWrites(true);
    server.Shutdown(ClusterShutdownType::kClusterShutdown);

    PushAvStreamTransportServer restartedServer(1, BitFlags<Feature>(1), fabricHelper.GetFabricTable());
    restartedServer.SetDelegate(&mockDelegate);
    restartedServer.SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    ASSERT_EQ(restartedServer.Startup(failingContext), CHIP_NO_ERROR);
    EXPECT_EQ(restartedServer.GetLogic().mCurrentConnections.size(), (size_t) 0);

    // With writes working again, a subsequent restart drops the stale entry still in storage and
    // corrects the persisted list.
    failingProvider.FailWrites(false);
    restartedServer.Shutdown(ClusterShutdownType::kClusterShutdown);
    ASSERT_EQ(restartedServer.Startup(failingContext), CHIP_NO_ERROR);
    EXPECT_EQ(restartedServer.GetLogic().mCurrentConnections.size(), (size_t) 0);

    restartedServer.Shutdown(ClusterShutdownType::kClusterShutdown);
    ASSERT_EQ(fabricHelper.TearDownTestFabric(fabric1), CHIP_NO_ERROR);
}

// A delegate that refuses deallocation (Busy) still gets its transports set inactive, and the
// removed fabric's entries are torn down.
TEST_F(TestPushAVStreamTransportServerLogic, TestFabricRemovedSetsTransportInactiveWhenDeallocateBusy)
{
    chip::Testing::TestServerClusterContext context;
    chip::Testing::FabricTestFixture fabricHelper{ &context.StorageDelegate() };

    FabricIndex fabric1 = 1;
    ASSERT_EQ(fabricHelper.SetUpTestFabric(fabric1), CHIP_NO_ERROR);

    BusyDeallocateDelegate busyDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    PushAvStreamTransportServer server(1, BitFlags<Feature>(1), fabricHelper.GetFabricTable());
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);
    server.GetLogic().SetDelegate(&busyDelegate);
    server.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    Testing::MockCommandHandler commandHandler;
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;

    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    triggerOptions.triggerType = TransportTriggerTypeEnum::kContinuous;

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    commandData.transportOptions = transportOptions;

    commandHandler.SetFabricIndex(fabric1);
    EXPECT_EQ(server.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    ASSERT_EQ(server.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t connectionID = server.GetLogic().mCurrentConnections[0].connectionID;

    EXPECT_EQ(fabricHelper.GetFabricTable().Delete(fabric1), CHIP_NO_ERROR);

    // The upload is stopped before deallocation is attempted.
    ASSERT_EQ(busyDelegate.mSetStatusCalls.size(), (size_t) 1);
    EXPECT_EQ(busyDelegate.mSetStatusCalls[0].second, TransportStatusEnum::kInactive);
    EXPECT_EQ(busyDelegate.mSetStatusCalls[0].first, std::vector<uint16_t>({ connectionID }));

    // The entry is removed even though the delegate returned Busy.
    EXPECT_EQ(server.GetLogic().mCurrentConnections.size(), (size_t) 0);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
    ASSERT_EQ(fabricHelper.TearDownTestFabric(fabric1), CHIP_NO_ERROR);
}

TEST_F(TestPushAVStreamTransportServerLogic, TransportsHoldReferenceOnTLSEndpoint)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    triggerOptions.triggerType = TransportTriggerTypeEnum::kContinuous;

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    Testing::MockCommandHandler allocateHandler;
    allocateHandler.SetFabricIndex(1);
    ConcreteCommandPath kAllocatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType allocateData;
    allocateData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(allocateHandler, kAllocatePath, allocateData), std::nullopt);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t connectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);

    ConcreteCommandPath kModifyPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::ModifyPushTransport::Id };

    // Moving the transport to an unprovisioned TLS endpoint is rejected and keeps the existing reference.
    {
        Testing::MockCommandHandler modifyHandler;
        modifyHandler.SetFabricIndex(1);
        Commands::ModifyPushTransport::DecodableType modifyData;
        modifyData.connectionID                   = connectionID;
        modifyData.transportOptions               = transportOptions;
        modifyData.transportOptions.TLSEndpointID = TestTLSClientManagementDelegate::kUnprovisionedTLSEndpointID;

        EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(modifyHandler, kModifyPath, modifyData), std::nullopt);
        const auto & status = modifyHandler.GetLastStatus().status;
        ASSERT_TRUE(status.GetClusterSpecificCode().has_value());
        EXPECT_EQ(status.GetClusterSpecificCode().value(), to_underlying(StatusCodeEnum::kInvalidTLSEndpoint));
        EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].GetTransportOptionsPtr()->TLSEndpointID, 1);
        EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);
    }

    // Moving the transport to another provisioned TLS endpoint moves the reference.
    {
        Testing::MockCommandHandler modifyHandler;
        modifyHandler.SetFabricIndex(1);
        Commands::ModifyPushTransport::DecodableType modifyData;
        modifyData.connectionID                   = connectionID;
        modifyData.transportOptions               = transportOptions;
        modifyData.transportOptions.TLSEndpointID = 2;

        EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(modifyHandler, kModifyPath, modifyData), std::nullopt);
        EXPECT_TRUE(modifyHandler.GetLastStatus().status.IsSuccess());
        EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].GetTransportOptionsPtr()->TLSEndpointID, 2);
        EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 0);
        EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[2], 1);
    }

    Testing::MockCommandHandler deallocateHandler;
    deallocateHandler.SetFabricIndex(1);
    ConcreteCommandPath kDeallocatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::DeallocatePushTransport::Id };
    Commands::DeallocatePushTransport::DecodableType deallocateData;
    deallocateData.connectionID = connectionID;

    EXPECT_EQ(mServer.GetLogic().HandleDeallocatePushTransport(deallocateHandler, kDeallocatePath, deallocateData), std::nullopt);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 0);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[2], 0);
}

// Options for a continuous CMAF transport that uses tlsEndpointID. The strings are literals, so the options stay valid.
static TransportOptionsDecodableStruct MakeContinuousTransportOptions(uint16_t tlsEndpointID)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(CharSpan::fromCharString("video"));

    ContainerOptionsStruct containerOptions;
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    TransportTriggerOptionsDecodableStruct triggerOptions;
    triggerOptions.triggerType = TransportTriggerTypeEnum::kContinuous;

    TransportOptionsDecodableStruct transportOptions;
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = tlsEndpointID;
    transportOptions.url              = CharSpan::fromCharString("https://192.168.1.100:554/stream/");
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    return transportOptions;
}

// Allocates a continuous CMAF transport for fabric 1 that uses tlsEndpointID.
static void AllocateTransportUsingTLSEndpoint(PushAvStreamTransportServer & server, uint16_t tlsEndpointID)
{
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = MakeContinuousTransportOptions(tlsEndpointID);

    Testing::MockCommandHandler handler;
    handler.SetFabricIndex(1);
    ConcreteCommandPath kAllocatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    EXPECT_EQ(server.GetLogic().HandleAllocatePushTransport(handler, kAllocatePath, commandData), std::nullopt);
    EXPECT_TRUE(handler.HasResponse());
}

// The expiry timer removes the transport through the same path as DeallocatePushTransport and releases the reference.
TEST_F(TestPushAVStreamTransportServerLogic, ExpiredTransportReleasesTLSEndpointReference)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);

    PushAvStreamTransportServerLogic::PushAVStreamTransportDeallocateCallbackContext context{
        &mServer.GetLogic(), mServer.GetLogic().mCurrentConnections[0].connectionID
    };
    PushAvStreamTransportServerLogic::PushAVStreamTransportDeallocateCallback(nullptr, &context);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 0);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 0);
}

// Runs the expiry timer with a mock clock.
class TestPushAVStreamTransportExpiryTime : public MockEventLogging
{
public:
    void SetUp() override
    {
        MockEventLogging::SetUp();
        DeviceLayer::SetSystemLayerForTesting(&GetSystemLayer());
        ASSERT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
        mServer.GetLogic().SetDelegate(&mDelegate);
        mServer.GetLogic().SetTLSClientManagementDelegate(&mTLSClientManagementDelegate);
    }

    void TearDown() override
    {
        MockEventLogging::TearDown();
        DeviceLayer::SetSystemLayerForTesting(nullptr);
    }

protected:
    static constexpr uint32_t kHour = 60 * 60;

    uint16_t Allocate(const Optional<uint32_t> & expiryTime)
    {
        Commands::AllocatePushTransport::DecodableType commandData;
        commandData.transportOptions            = MakeContinuousTransportOptions(1);
        commandData.transportOptions.expiryTime = expiryTime;

        Testing::MockCommandHandler handler;
        handler.SetFabricIndex(1);
        ConcreteCommandPath path{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
        EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(handler, path, commandData), std::nullopt);
        EXPECT_TRUE(handler.HasResponse());
        return mServer.GetLogic().mCurrentConnections.back().connectionID;
    }

    void Modify(uint16_t connectionID, const Optional<uint32_t> & expiryTime)
    {
        Commands::ModifyPushTransport::DecodableType commandData;
        commandData.connectionID                = connectionID;
        commandData.transportOptions            = MakeContinuousTransportOptions(1);
        commandData.transportOptions.expiryTime = expiryTime;

        Testing::MockCommandHandler handler;
        handler.SetFabricIndex(1);
        ConcreteCommandPath path{ 1, Clusters::PushAvStreamTransport::Id, Commands::ModifyPushTransport::Id };
        EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(handler, path, commandData), std::nullopt);
        EXPECT_TRUE(handler.GetLastStatus().status.IsSuccess());
    }

    void AdvanceSeconds(uint32_t seconds)
    {
        mClock.AdvanceMonotonic(System::Clock::Seconds32(seconds));
        GetIOContext().DriveIO();
    }

    size_t ConnectionCount() { return mServer.GetLogic().mCurrentConnections.size(); }

    // Refuses to deallocate an active transport, as a delegate does while the transport is uploading.
    class UploadingDelegate : public TestPushAVStreamTransportDelegateImpl
    {
    public:
        Protocols::InteractionModel::Status DeallocatePushTransport(const uint16_t connectionID) override
        {
            VerifyOrReturnValue(!mUploading && mCanDeallocate, Status::Busy);
            return TestPushAVStreamTransportDelegateImpl::DeallocatePushTransport(connectionID);
        }

        Protocols::InteractionModel::Status SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                               TransportStatusEnum transportStatus) override
        {
            VerifyOrReturnValue(mCanStopUpload, Status::Failure);
            mUploading = (transportStatus == TransportStatusEnum::kActive);
            return TestPushAVStreamTransportDelegateImpl::SetTransportStatus(connectionIDList, transportStatus);
        }

        bool mUploading     = false;
        bool mCanStopUpload = true;
        bool mCanDeallocate = true;
    };

    System::Clock::Internal::RAIIMockClock mClock;
    UploadingDelegate mDelegate;
    TestTLSClientManagementDelegate mTLSClientManagementDelegate;
};

TEST_F(TestPushAVStreamTransportExpiryTime, TransportExpires)
{
    Allocate(MakeOptional(kHour));
    Allocate(NullOptional);
    AdvanceSeconds(kHour - 1);
    EXPECT_EQ(ConnectionCount(), 2u);
    AdvanceSeconds(1);
    EXPECT_EQ(ConnectionCount(), 1u);
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 1u);
}

// An ExpiryTime above 2^32 milliseconds (about 49.7 days) must not wrap around.
TEST_F(TestPushAVStreamTransportExpiryTime, LongExpiryTime)
{
    constexpr uint32_t kDay = 24 * kHour;
    Allocate(MakeOptional(60 * kDay));
    for (uint32_t day = 1; day < 60; day++)
    {
        AdvanceSeconds(kDay);
        ASSERT_EQ(ConnectionCount(), 1u) << "day " << day;
    }
    AdvanceSeconds(kDay);
    EXPECT_EQ(ConnectionCount(), 0u);
}

TEST_F(TestPushAVStreamTransportExpiryTime, ModifyReplacesExpiryTime)
{
    // Shorter
    uint16_t connectionID = Allocate(MakeOptional(2 * kHour));
    Modify(connectionID, MakeOptional(kHour));
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 0u);

    // Longer
    connectionID = Allocate(MakeOptional(kHour));
    Modify(connectionID, MakeOptional(2 * kHour));
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 1u);
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 0u);

    // Added
    connectionID = Allocate(NullOptional);
    Modify(connectionID, MakeOptional(kHour));
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 0u);

    // Removed
    connectionID = Allocate(MakeOptional(kHour));
    Modify(connectionID, NullOptional);
    AdvanceSeconds(2 * kHour);
    EXPECT_EQ(ConnectionCount(), 1u);
}

TEST_F(TestPushAVStreamTransportExpiryTime, UploadingTransportExpires)
{
    Allocate(MakeOptional(kHour));
    mDelegate.mUploading = true;
    AdvanceSeconds(kHour);
    EXPECT_FALSE(mDelegate.mUploading);
    EXPECT_EQ(ConnectionCount(), 0u);

    // The delegate cannot stop the upload yet.
    Allocate(MakeOptional(kHour));
    mDelegate.mUploading     = true;
    mDelegate.mCanStopUpload = false;
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 1u);
    mDelegate.mCanStopUpload = true;
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 0u);

    // The upload is stopped, but the delegate cannot deallocate the transport yet.
    Allocate(MakeOptional(kHour));
    mServer.GetLogic().mCurrentConnections[0].transportStatus = TransportStatusEnum::kActive;

    mDelegate.mUploading     = true;
    mDelegate.mCanDeallocate = false;
    AdvanceSeconds(kHour);
    ASSERT_EQ(ConnectionCount(), 1u);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].transportStatus, TransportStatusEnum::kInactive);
    mDelegate.mCanDeallocate = true;
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 0u);
}

TEST_F(TestPushAVStreamTransportExpiryTime, RestoredTransportExpires)
{
    Allocate(MakeOptional(kHour));

    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
    AdvanceSeconds(kHour);
    ASSERT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    EXPECT_EQ(ConnectionCount(), 1u);
    AdvanceSeconds(kHour);
    EXPECT_EQ(ConnectionCount(), 0u);
}

// A transport whose connection cannot be stored is not allocated, so it must not keep its reference, and the delegate
// must release the transport it allocated.
TEST_F(TestPushAVStreamTransportServerLogic, FailedStoreOfNewTransportReleasesTLSEndpointReference)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    mClusterTester.GetTestContext().StorageDelegate().SetRejectWrites(true);

    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = MakeContinuousTransportOptions(1);
    Testing::MockCommandHandler handler;
    handler.SetFabricIndex(1);
    ConcreteCommandPath kAllocatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(handler, kAllocatePath, commandData), std::nullopt);

    EXPECT_FALSE(handler.HasResponse());
    ASSERT_TRUE(handler.HasStatus());
    EXPECT_FALSE(handler.GetLastStatus().status.IsSuccess());
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 0);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 0);
    EXPECT_EQ(mockDelegate.deallocatedConnectionIds.size(), (size_t) 1);
}

// A modification that cannot be stored leaves the stored transport unchanged, so the delegate must return the transport
// to its previous options and the certificates of its previous TLS endpoint.
TEST_F(TestPushAVStreamTransportServerLogic, FailedStoreOfModifiedTransportRestoresDelegateOptions)
{
    RecordingDelegate mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t connectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    EXPECT_EQ(mockDelegate.setTLSCertsCalls, 1);

    mClusterTester.GetTestContext().StorageDelegate().SetRejectWrites(true);

    Testing::MockCommandHandler modifyHandler;
    modifyHandler.SetFabricIndex(1);
    ConcreteCommandPath kModifyPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::ModifyPushTransport::Id };
    Commands::ModifyPushTransport::DecodableType modifyData;
    modifyData.connectionID     = connectionID;
    modifyData.transportOptions = MakeContinuousTransportOptions(2);
    EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(modifyHandler, kModifyPath, modifyData), std::nullopt);

    EXPECT_EQ(modifyHandler.GetLastStatus().status.GetStatus(), Status::Failure);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].GetTransportOptionsPtr()->TLSEndpointID, 1);
    EXPECT_EQ(mockDelegate.modifiedTLSEndpointIDs, (std::vector<uint16_t>{ 2, 1 }));
    EXPECT_EQ(mockDelegate.setTLSCertsCalls, 3);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[2], 0);
}

// The undo of a modification passes the delegate the previous options only with the previous TLS endpoint's certificates.
// If those cannot be loaded, the undo is not attempted, because the delegate would combine the previous options with the
// certificates of the endpoint the failed modification named.
TEST_F(TestPushAVStreamTransportServerLogic, FailedStoreOfModifiedTransportSkipsUndoWithoutPreviousCertificates)
{
    RecordingDelegate mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t connectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    mClusterTester.GetTestContext().StorageDelegate().SetRejectWrites(true);
    tlsClientManagementDelegate.failingEndpointID = 1;

    Testing::MockCommandHandler modifyHandler;
    modifyHandler.SetFabricIndex(1);
    ConcreteCommandPath kModifyPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::ModifyPushTransport::Id };
    Commands::ModifyPushTransport::DecodableType modifyData;
    modifyData.connectionID     = connectionID;
    modifyData.transportOptions = MakeContinuousTransportOptions(2);
    EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(modifyHandler, kModifyPath, modifyData), std::nullopt);

    EXPECT_EQ(modifyHandler.GetLastStatus().status.GetStatus(), Status::Failure);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].GetTransportOptionsPtr()->TLSEndpointID, 1);
    EXPECT_EQ(mockDelegate.modifiedTLSEndpointIDs, (std::vector<uint16_t>{ 2 }));
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[2], 0);
}

// A status change that cannot be stored leaves the stored statuses unchanged, so the delegate must set back only the
// transports whose status it changed.
TEST_F(TestPushAVStreamTransportServerLogic, FailedStoreOfTransportStatusRestoresDelegateStatus)
{
    RecordingDelegate mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 2);
    uint16_t activeID   = mServer.GetLogic().mCurrentConnections[0].connectionID;
    uint16_t inactiveID = mServer.GetLogic().mCurrentConnections[1].connectionID;

    ConcreteCommandPath kSetStatusPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::SetTransportStatus::Id };
    {
        Testing::MockCommandHandler handler;
        handler.SetFabricIndex(1);
        Commands::SetTransportStatus::DecodableType commandData;
        commandData.connectionID.SetNonNull(activeID);
        commandData.transportStatus = TransportStatusEnum::kActive;
        EXPECT_EQ(mServer.GetLogic().HandleSetTransportStatus(handler, kSetStatusPath, commandData), std::nullopt);
        EXPECT_TRUE(handler.GetLastStatus().status.IsSuccess());
    }

    mClusterTester.GetTestContext().StorageDelegate().SetRejectWrites(true);
    mockDelegate.setStatusCalls.clear();

    Testing::MockCommandHandler handler;
    handler.SetFabricIndex(1);
    Commands::SetTransportStatus::DecodableType commandData;
    commandData.connectionID.SetNull();
    commandData.transportStatus = TransportStatusEnum::kActive;
    EXPECT_EQ(mServer.GetLogic().HandleSetTransportStatus(handler, kSetStatusPath, commandData), std::nullopt);

    EXPECT_EQ(handler.GetLastStatus().status.GetStatus(), Status::Failure);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].transportStatus, TransportStatusEnum::kActive);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[1].transportStatus, TransportStatusEnum::kInactive);
    EXPECT_EQ(mockDelegate.statusByConnection[activeID], TransportStatusEnum::kActive);
    EXPECT_EQ(mockDelegate.statusByConnection[inactiveID], TransportStatusEnum::kInactive);
    ASSERT_EQ(mockDelegate.setStatusCalls.size(), (size_t) 2);
    EXPECT_EQ(mockDelegate.setStatusCalls[1].connectionIDs, (std::vector<uint16_t>{ inactiveID }));
    EXPECT_EQ(mockDelegate.setStatusCalls[1].status, TransportStatusEnum::kInactive);
}

// A connection the delegate cannot set back to Active must not keep the other connections from being set back when a
// status change cannot be stored.
TEST_F(TestPushAVStreamTransportServerLogic, FailedStoreOfTransportStatusRestoresEachConnectionOnItsOwn)
{
    RejectingActivationDelegate mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 2);
    uint16_t healthyID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    uint16_t brokenID  = mServer.GetLogic().mCurrentConnections[1].connectionID;

    ConcreteCommandPath kSetStatusPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::SetTransportStatus::Id };
    Commands::SetTransportStatus::DecodableType commandData;
    commandData.connectionID.SetNull();
    {
        Testing::MockCommandHandler handler;
        handler.SetFabricIndex(1);
        commandData.transportStatus = TransportStatusEnum::kActive;
        EXPECT_EQ(mServer.GetLogic().HandleSetTransportStatus(handler, kSetStatusPath, commandData), std::nullopt);
        EXPECT_TRUE(handler.GetLastStatus().status.IsSuccess());
    }

    mockDelegate.rejectedActivationID = brokenID;
    mClusterTester.GetTestContext().StorageDelegate().SetRejectWrites(true);

    Testing::MockCommandHandler handler;
    handler.SetFabricIndex(1);
    commandData.transportStatus = TransportStatusEnum::kInactive;
    EXPECT_EQ(mServer.GetLogic().HandleSetTransportStatus(handler, kSetStatusPath, commandData), std::nullopt);

    EXPECT_EQ(handler.GetLastStatus().status.GetStatus(), Status::Failure);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].transportStatus, TransportStatusEnum::kActive);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[1].transportStatus, TransportStatusEnum::kActive);
    EXPECT_EQ(mockDelegate.statusByConnection[healthyID], TransportStatusEnum::kActive);
    EXPECT_EQ(mockDelegate.statusByConnection[brokenID], TransportStatusEnum::kInactive);
}

// The two tests below cover upgrading from firmware that did not count push transports in the ReferenceCount of their
// TLS endpoint. That firmware persisted CurrentConnections, but the TLS endpoints those transports use kept a stored
// ReferenceCount of 0. The first boot of the upgraded firmware must give the restored transports their references, and
// later boots must not add them again.

TEST_F(TestPushAVStreamTransportServerLogic, UpgradeFromUncountedFirmware_RestoredTransportsTakeReferences)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    AllocateTransportUsingTLSEndpoint(mServer, 1);
    AllocateTransportUsingTLSEndpoint(mServer, 2);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 3);

    // Recreate the state the earlier firmware left behind: the transports are stored, but their TLS endpoints count no
    // references.
    tlsClientManagementDelegate.referenceCounts.clear();

    // First boot of the upgraded firmware: CurrentConnections is loaded from storage.
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 3);

    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 2);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[2], 1);
}

TEST_F(TestPushAVStreamTransportServerLogic, UpgradeFromUncountedFirmware_LaterBootsKeepReferenceCounts)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);

    // Once the counts are correct, booting again (including attaching the TLS delegate again) adds nothing.
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);

    // Counts are only raised: references beyond this cluster's transports, held by other users of the endpoint, are kept.
    tlsClientManagementDelegate.referenceCounts[1] = 3;
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 3);
}

// Connections loaded from storage are not bounded by this build's CHIP_CONFIG_MAX_NUM_PUSH_TRANSPORTS, so the deficit can
// be larger than the INT8_MAX delta one MutateEndpointReferenceCount() call takes.
TEST_F(TestPushAVStreamTransportServerLogic, UpgradeFromUncountedFirmware_RaisesDeficitAboveInt8Max)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);

    constexpr size_t kConnectionCount             = INT8_MAX + 3;
    const TransportConfigurationStorage allocated = mServer.GetLogic().mCurrentConnections[0];
    for (size_t i = 1; i < kConnectionCount; ++i)
    {
        TransportConfigurationStorage connection = allocated;
        connection.connectionID                  = static_cast<uint16_t>(allocated.connectionID + i);
        mServer.GetLogic().mCurrentConnections.push_back(connection);
    }
    tlsClientManagementDelegate.referenceCounts.clear();

    // Setting the TLS delegate runs the same reconciliation as a boot.
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], static_cast<int>(kConnectionCount));
}

TEST_F(TestPushAVStreamTransportServerLogic, ModifyPushTransportChecksTLSEndpointAndReloadsCertificates)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateReportingCounts tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t connectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    EXPECT_EQ(mockDelegate.setTLSCertsCalls, 1);

    ConcreteCommandPath kModifyPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::ModifyPushTransport::Id };
    constexpr uint16_t kNoClientCertEndpoint = TestTLSClientManagementDelegateReportingCounts::kNoClientCertTLSEndpointID;

    // A TLS endpoint without a client certificate is rejected, as AllocatePushTransport rejects it, and nothing changes.
    {
        Testing::MockCommandHandler modifyHandler;
        modifyHandler.SetFabricIndex(1);
        Commands::ModifyPushTransport::DecodableType modifyData;
        modifyData.connectionID     = connectionID;
        modifyData.transportOptions = MakeContinuousTransportOptions(kNoClientCertEndpoint);

        EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(modifyHandler, kModifyPath, modifyData), std::nullopt);
        const auto & status = modifyHandler.GetLastStatus().status;
        ASSERT_TRUE(status.GetClusterSpecificCode().has_value());
        EXPECT_EQ(status.GetClusterSpecificCode().value(), to_underlying(StatusCodeEnum::kInvalidTLSEndpoint));
        EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].GetTransportOptionsPtr()->TLSEndpointID, 1);
        EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[1], 1);
        EXPECT_EQ(tlsClientManagementDelegate.referenceCounts[kNoClientCertEndpoint], 0);
    }

    // A valid TLS endpoint's certificates are passed to the delegate again, so the transport uses the new endpoint's.
    {
        Testing::MockCommandHandler modifyHandler;
        modifyHandler.SetFabricIndex(1);
        Commands::ModifyPushTransport::DecodableType modifyData;
        modifyData.connectionID     = connectionID;
        modifyData.transportOptions = MakeContinuousTransportOptions(2);

        EXPECT_EQ(mServer.GetLogic().HandleModifyPushTransport(modifyHandler, kModifyPath, modifyData), std::nullopt);
        EXPECT_TRUE(modifyHandler.GetLastStatus().status.IsSuccess());
        EXPECT_EQ(mockDelegate.setTLSCertsCalls, 2);
        EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].GetTransportOptionsPtr()->TLSEndpointID, 2);
    }
}

// Provisions any endpoint ID with a client certificate ID derived from it and records the lookups.
class TestTLSClientManagementDelegateRecordingLookups : public TestTLSClientManagementDelegate
{
public:
    struct Lookup
    {
        FabricIndex fabric;
        uint16_t endpointID;
    };

    CHIP_ERROR FindProvisionedEndpointByID(EndpointId matterEndpoint, FabricIndex fabric, uint16_t endpointID,
                                           LoadedEndpointCallback callback) override
    {
        mLookups.push_back({ fabric, endpointID });
        TlsClientManagement::Structs::TLSEndpointStruct::DecodableType endpoint;
        endpoint.endpointID = endpointID;
        endpoint.caid       = 0;
        endpoint.ccdid.SetNonNull(static_cast<uint16_t>(endpointID + 10));
        return callback(endpoint);
    }

    std::vector<Lookup> mLookups;
};

TEST_F(TestPushAVStreamTransportServerLogic, LoadTLSEndpointCertificatesRequiresTLSClientManagementDelegate)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;

    EXPECT_EQ(mServer.GetLogic().LoadTLSEndpointCertificates(1, 1), CHIP_ERROR_INCORRECT_STATE);

    mServer.GetLogic().SetDelegate(&mockDelegate);
    EXPECT_EQ(mServer.GetLogic().LoadTLSEndpointCertificates(1, 1), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(mockDelegate.setTLSCertsCalls, 0);
}

TEST_F(TestPushAVStreamTransportServerLogic, LoadTLSEndpointCertificatesRequiresDelegate)
{
    TestTLSClientManagementDelegateRecordingLookups tlsClientManagementDelegate;
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().LoadTLSEndpointCertificates(1, 1), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_TRUE(tlsClientManagementDelegate.mLookups.empty());
}

TEST_F(TestPushAVStreamTransportServerLogic, LoadTLSEndpointCertificatesLooksUpGivenFabricAndEndpoint)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateRecordingLookups tlsClientManagementDelegate;
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    ASSERT_SUCCESS(mServer.GetLogic().LoadTLSEndpointCertificates(2, 7));

    EXPECT_EQ(mockDelegate.setTLSCertsCalls, 1);
    ASSERT_EQ(tlsClientManagementDelegate.mLookups.size(), (size_t) 1);
    EXPECT_EQ(tlsClientManagementDelegate.mLookups[0].fabric, 2);
    EXPECT_EQ(tlsClientManagementDelegate.mLookups[0].endpointID, 7);
}

TEST_F(TestPushAVStreamTransportServerLogic, LoadTLSEndpointCertificatesRejectsEndpointWithNullClientCertificateId)
{
    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegateNullClientCertId tlsClientManagementDelegate;
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().LoadTLSEndpointCertificates(1, 1), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(mockDelegate.setTLSCertsCalls, 0);
}

TEST_F(TestPushAVStreamTransportServerLogic, TestTransportOptionsConstraints)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;

    std::string url = "https://192.168.1.100:554/stream/";
    TransportOptionsDecodableStruct transportOptions;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    Structs::TransportZoneOptionsStruct::Type zone2;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    PushAvStreamTransportServerLogic logic(1, BitFlags<Feature>(1));

    // Create CMAFContainerOptionsStruct object
    cmafContainerOptions.chunkDuration = 1000;
    cmafContainerOptions.metadataEnabled.ClearValue();

    // Create ContainerOptionsStruct object
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create a TransportMotionTriggerTimeControlStruct object
    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    triggerOptions.motionZones.ClearValue();

    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create TransportOptionsStruct object
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    // Invalid command because the motion zones are missing
    EXPECT_EQ(logic.ValidateIncomingTransportOptions(transportOptions), Status::InvalidCommand);

    // Create transport zone options structs
    zone1.zone.SetNonNull(1);
    zone1.sensitivity.SetValue(5);

    zone2.zone.SetNonNull(2);
    zone2.sensitivity.SetValue(10);

    // Encode them into a TLV buffer
    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err;

    err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t encodedLen = writer.GetLengthWritten();

    // Decode the TLV into a DecodableList
    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(encodedLen));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));

    // Upadate the trigger options in the transport options
    transportOptions.triggerOptions = triggerOptions;
    EXPECT_EQ(logic.ValidateIncomingTransportOptions(transportOptions),
              Status::ConstraintError); // ConstraintError because segmentDuration is not set

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);
    transportOptions.containerOptions = containerOptions;
    EXPECT_EQ(logic.ValidateIncomingTransportOptions(transportOptions), Status::Success);
}

TEST_F(TestPushAVStreamTransportServerLogic, TestValidateIncomingTransportOptions_StreamCountConstraint)
{
    // Test that ValidateIncomingTransportOptions rejects >16 video streams
    PushAvStreamTransportServerLogic logic(1, BitFlags<Feature>(1));

    // Create valid base transport options
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    // Create valid CMAF container options
    cmafContainerOptions.CMAFInterface   = CMAFInterfaceEnum::kInterface1;
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create valid trigger options
    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;
    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create empty motion zones (valid for this test)
    uint8_t tlvBuffer[512];
    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));
    TLV::TLVWriter containerWriter;
    CHIP_ERROR err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(writer.GetLengthWritten()));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;
    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));

    // Create valid transport options
    transportOptions.streamUsage      = StreamUsageEnum::kAnalysis;
    transportOptions.TLSEndpointID    = 1;
    std::string url                   = "https://192.168.1.100:554/stream/";
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    // Test 1: Create video streams with 17 entries (>kMaxVideoStreams=16)
    // Use std::vector<std::string> with reserve to keep CharSpan lifetimes stable
    constexpr size_t kNumTestStreams = 17;
    std::vector<std::string> videoStreamNames;
    std::vector<Structs::VideoStreamStruct::Type> videoStreams;
    videoStreamNames.reserve(kNumTestStreams);
    videoStreams.reserve(kNumTestStreams);
    for (size_t i = 0; i < kNumTestStreams; i++)
    {
        videoStreamNames.push_back("Stream" + std::to_string(i));
        Structs::VideoStreamStruct::Type videoStream;
        videoStream.videoStreamID   = static_cast<uint16_t>(i);
        videoStream.videoStreamName = CharSpan(videoStreamNames.back().data(), videoStreamNames.back().size());
        videoStreams.push_back(videoStream);
    }

    // Encode video streams into TLV
    uint8_t videoTlvBuffer[1024];
    TLV::TLVWriter videoWriter;
    videoWriter.Init(videoTlvBuffer, sizeof(videoTlvBuffer));
    TLV::TLVWriter videoArrayWriter;
    err = videoWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, videoArrayWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    for (const auto & vs : videoStreams)
    {
        err = DataModel::Encode(videoArrayWriter, TLV::AnonymousTag(), vs);
        EXPECT_EQ(err, CHIP_NO_ERROR);
    }

    err = videoWriter.CloseContainer(videoArrayWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    // Decode into DecodableList
    TLV::TLVReader videoReader;
    videoReader.Init(videoTlvBuffer, static_cast<uint32_t>(videoWriter.GetLengthWritten()));
    err = videoReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    DataModel::DecodableList<Structs::VideoStreamStruct::DecodableType> videoDecodableList;
    err = videoDecodableList.Decode(videoReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    transportOptions.videoStreams.SetValue(videoDecodableList);

    // Should return ConstraintError for >16 video streams
    EXPECT_EQ(logic.ValidateIncomingTransportOptions(transportOptions), Status::ConstraintError);

    // Test 2: Create audio streams with 17 entries (>kMaxAudioStreams=16)
    transportOptions.videoStreams.ClearValue();

    std::vector<std::string> audioStreamNames;
    std::vector<Structs::AudioStreamStruct::Type> audioStreams;
    audioStreamNames.reserve(kNumTestStreams);
    audioStreams.reserve(kNumTestStreams);
    for (size_t i = 0; i < kNumTestStreams; i++)
    {
        audioStreamNames.push_back("AudioStream" + std::to_string(i));
        Structs::AudioStreamStruct::Type audioStream;
        audioStream.audioStreamID   = static_cast<uint16_t>(i);
        audioStream.audioStreamName = CharSpan(audioStreamNames.back().data(), audioStreamNames.back().size());
        audioStreams.push_back(audioStream);
    }

    // Encode audio streams into TLV
    uint8_t audioTlvBuffer[1024];
    TLV::TLVWriter audioWriter;
    audioWriter.Init(audioTlvBuffer, sizeof(audioTlvBuffer));
    TLV::TLVWriter audioArrayWriter;
    err = audioWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, audioArrayWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    for (const auto & as : audioStreams)
    {
        err = DataModel::Encode(audioArrayWriter, TLV::AnonymousTag(), as);
        EXPECT_EQ(err, CHIP_NO_ERROR);
    }

    err = audioWriter.CloseContainer(audioArrayWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    // Decode into DecodableList
    TLV::TLVReader audioReader;
    audioReader.Init(audioTlvBuffer, static_cast<uint32_t>(audioWriter.GetLengthWritten()));
    err = audioReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    DataModel::DecodableList<Structs::AudioStreamStruct::DecodableType> audioDecodableList;
    err = audioDecodableList.Decode(audioReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    transportOptions.audioStreams.SetValue(audioDecodableList);

    // Should return ConstraintError for >16 audio streams
    EXPECT_EQ(logic.ValidateIncomingTransportOptions(transportOptions), Status::ConstraintError);
}

void PrintBufHex(const uint8_t * buf, size_t size)
{
    for (size_t i = 0; i < size; ++i)
    {
        printf("%02X ", buf[i]);

        if ((i + 1) % 16 == 0)
            printf("\n");
    }

    if (size % 16 != 0)
        printf("\n");
}

TEST_F(TestPushAVStreamTransportServerLogic, Test_AllocateTransport_AllocateTransportResponse_ReadAttribute_DeallocateTransport)
{
    /*
     * Test AllocatePushTransport
     */
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;

    std::string url = "https://192.168.1.100:554/stream/";
    TransportOptionsDecodableStruct transportOptions;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    Structs::TransportZoneOptionsStruct::Type zone2;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    // Create CMAFContainerOptionsStruct object
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    // Create ContainerOptionsStruct object
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create a TransportMotionTriggerTimeControlStruct object
    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    // Create transport zone options structs
    zone1.zone.SetNonNull(1);
    zone1.sensitivity.SetValue(5);

    zone2.zone.SetNonNull(2);
    zone2.sensitivity.SetValue(10);

    // Encode them into a TLV buffer
    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err;

    err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t encodedLen = writer.GetLengthWritten();

    // Decode the TLV into a DecodableList
    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(encodedLen));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));

    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create TransportOptionsStruct object
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    // Without a delegate, command is unsupported.
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    // Set the delegate to the server logic
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    /*
     * Test AllocatePushTransportResponse
     */

    // Check the response
    EXPECT_TRUE(commandHandler.HasResponse());
    EXPECT_EQ(commandHandler.GetResponseCount(), (size_t) 1);

    // Decode response using MockCommandHandler helper
    Commands::AllocatePushTransportResponse::DecodableType decodedResponse;
    err = commandHandler.DecodeResponse(decodedResponse);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    // Validate decoded fields
    EXPECT_EQ(decodedResponse.transportConfiguration.connectionID, allocatedConnectionID);
    EXPECT_EQ(decodedResponse.transportConfiguration.GetFabricIndex(), 1);
    EXPECT_EQ(decodedResponse.transportConfiguration.transportStatus, TransportStatusEnum::kInactive);

    EXPECT_TRUE(decodedResponse.transportConfiguration.transportOptions.HasValue());

    Structs::TransportOptionsStruct::DecodableType respTransportOptions =
        decodedResponse.transportConfiguration.transportOptions.Value();

    EXPECT_EQ(respTransportOptions.streamUsage, StreamUsageEnum::kAnalysis);
    EXPECT_EQ(respTransportOptions.videoStreamID, 1);
    EXPECT_EQ(respTransportOptions.audioStreamID, 2);
    EXPECT_EQ(respTransportOptions.TLSEndpointID, 1);
    std::string respUrlStr(respTransportOptions.url.data(), respTransportOptions.url.size());
    EXPECT_EQ(respUrlStr, "https://192.168.1.100:554/stream/");

    Structs::TransportTriggerOptionsStruct::DecodableType respTriggerOptions = respTransportOptions.triggerOptions;
    EXPECT_EQ(respTriggerOptions.triggerType, TransportTriggerTypeEnum::kMotion);
    EXPECT_TRUE(respTriggerOptions.motionZones.HasValue());
    EXPECT_FALSE(respTriggerOptions.motionZones.Value().IsNull());

    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> & motionZonesList =
        respTriggerOptions.motionZones.Value().Value();

    auto respMotionZonesIter = motionZonesList.begin();

    EXPECT_TRUE(respMotionZonesIter.Next());
    const auto & respDecodedZone1 = respMotionZonesIter.GetValue();
    EXPECT_TRUE(!respDecodedZone1.zone.IsNull());
    EXPECT_EQ(respDecodedZone1.zone.Value(), 1);
    EXPECT_TRUE(respDecodedZone1.sensitivity.HasValue());
    EXPECT_EQ(respDecodedZone1.sensitivity.Value(), 5);

    EXPECT_TRUE(respMotionZonesIter.Next());
    const auto & respDecodedZone2 = respMotionZonesIter.GetValue();
    EXPECT_TRUE(!respDecodedZone2.zone.IsNull());
    EXPECT_EQ(respDecodedZone2.zone.Value(), 2);
    EXPECT_TRUE(respDecodedZone2.sensitivity.HasValue());
    EXPECT_EQ(respDecodedZone2.sensitivity.Value(), 10);

    // Should be no more entries
    EXPECT_FALSE(respMotionZonesIter.Next());

    EXPECT_FALSE(respTriggerOptions.motionSensitivity.HasValue());
    EXPECT_TRUE(respTriggerOptions.maxPreRollLen.HasValue());
    EXPECT_EQ(respTriggerOptions.maxPreRollLen.Value(), 1000);

    EXPECT_TRUE(respTriggerOptions.motionTimeControl.HasValue());
    Structs::TransportMotionTriggerTimeControlStruct::DecodableType respMotionTimeControl =
        respTriggerOptions.motionTimeControl.Value();
    EXPECT_EQ(respMotionTimeControl.initialDuration, 5000);
    EXPECT_EQ(respMotionTimeControl.augmentationDuration, 2000);
    EXPECT_EQ(respMotionTimeControl.maxDuration, (uint32_t) 30000);
    EXPECT_EQ(respMotionTimeControl.blindDuration, 1000);

    EXPECT_EQ(respTransportOptions.ingestMethod, IngestMethodsEnum::kCMAFIngest);

    Structs::ContainerOptionsStruct::DecodableType respContainerOptions = respTransportOptions.containerOptions;
    EXPECT_EQ(respContainerOptions.containerType, ContainerFormatEnum::kCmaf);
    EXPECT_TRUE(respContainerOptions.CMAFContainerOptions.HasValue());
    Structs::CMAFContainerOptionsStruct::Type respCMAFContainerOptions = respContainerOptions.CMAFContainerOptions.Value();
    EXPECT_EQ(respCMAFContainerOptions.segmentDuration, 1000);
    EXPECT_EQ(respCMAFContainerOptions.chunkDuration, 500);
    std::string respTrackName(respCMAFContainerOptions.trackName.Value().data(), respCMAFContainerOptions.trackName.Value().size());
    EXPECT_EQ(respTrackName, "video");
    EXPECT_FALSE(respCMAFContainerOptions.metadataEnabled.HasValue());

    /*
     * Test ReadAttribute
     */
    // Test reading current connections through attribute reader
    uint8_t buf[1024];

    TLV::TLVWriter tlvWriter;
    tlvWriter.Init(buf);

    AttributeReportIBs::Builder builder;
    EXPECT_SUCCESS(builder.Init(&tlvWriter));

    ConcreteAttributePath path(1, Clusters::PushAvStreamTransport::Id,
                               Clusters::PushAvStreamTransport::Attributes::CurrentConnections::Id);

    Access::SubjectDescriptor subjectDescriptor;
    FabricIndex peerFabricIndex   = 1;
    subjectDescriptor.fabricIndex = peerFabricIndex;

    DataModel::ReadAttributeRequest request(path, subjectDescriptor);
    request.readFlags.Set(DataModel::ReadFlags::kFabricFiltered);
    DataVersion dataVersion(0);
    AttributeValueEncoder encoder(builder, subjectDescriptor, path, dataVersion, true);

    // Read the CurrentConnections attribute using the cluster's Read function
    DataModel::ActionReturnStatus status = mServer.ReadAttribute(request, encoder);
    EXPECT_TRUE(status.IsSuccess());

    TLV::TLVReader reader;
    reader.Init(buf);

    PrintBufHex(buf, tlvWriter.GetLengthWritten());

    TLV::TLVReader attrReportsReader;
    TLV::TLVReader attrReportReader;
    TLV::TLVReader attrDataReader;

    EXPECT_SUCCESS(reader.Next());
    EXPECT_SUCCESS(reader.OpenContainer(attrReportsReader));

    EXPECT_SUCCESS(attrReportsReader.Next());
    EXPECT_SUCCESS(attrReportsReader.OpenContainer(attrReportReader));

    EXPECT_SUCCESS(attrReportReader.Next());
    EXPECT_SUCCESS(attrReportReader.OpenContainer(attrDataReader));

    // We're now in the attribute data IB, skip to the desired tag, we want TagNum = 2
    EXPECT_SUCCESS(attrDataReader.Next());
    for (int i = 0; i < 3 && !(IsContextTag(attrDataReader.GetTag()) && TagNumFromTag(attrDataReader.GetTag()) == 2); ++i)
    {
        EXPECT_SUCCESS(attrDataReader.Next());
    }
    EXPECT_TRUE(IsContextTag(attrDataReader.GetTag()));
    EXPECT_EQ(TagNumFromTag(attrDataReader.GetTag()), 2u);

    Clusters::PushAvStreamTransport::Attributes::CurrentConnections::TypeInfo::DecodableType currentConnections;
    err = currentConnections.Decode(attrDataReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    auto iter = currentConnections.begin();
    EXPECT_TRUE(iter.Next());
    Structs::TransportConfigurationStruct::DecodableType readTransportConfiguration = iter.GetValue();
    EXPECT_EQ(readTransportConfiguration.connectionID, allocatedConnectionID);
    EXPECT_EQ(readTransportConfiguration.transportStatus, TransportStatusEnum::kInactive);
    EXPECT_TRUE(readTransportConfiguration.transportOptions.HasValue());
    Structs::TransportOptionsStruct::DecodableType readTransportOptions = readTransportConfiguration.transportOptions.Value();
    EXPECT_EQ(readTransportOptions.streamUsage, StreamUsageEnum::kAnalysis);
    EXPECT_EQ(readTransportOptions.videoStreamID, 1);
    EXPECT_EQ(readTransportOptions.audioStreamID, 2);
    EXPECT_EQ(readTransportOptions.TLSEndpointID, 1);

    std::string urlStr(readTransportOptions.url.data(), readTransportOptions.url.size());
    EXPECT_EQ(urlStr, "https://192.168.1.100:554/stream/");

    Structs::TransportTriggerOptionsStruct::DecodableType readTriggerOptions = readTransportOptions.triggerOptions;
    EXPECT_EQ(readTriggerOptions.triggerType, TransportTriggerTypeEnum::kMotion);
    EXPECT_TRUE(readTriggerOptions.motionZones.HasValue());
    EXPECT_FALSE(readTriggerOptions.motionZones.Value().IsNull());

    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> readMotionZonesList =
        readTriggerOptions.motionZones.Value().Value();

    auto readMotionZonesIter = readMotionZonesList.begin();

    EXPECT_TRUE(readMotionZonesIter.Next());
    const auto & decodedZone1 = readMotionZonesIter.GetValue();
    EXPECT_TRUE(!decodedZone1.zone.IsNull());
    EXPECT_EQ(decodedZone1.zone.Value(), 1);
    EXPECT_TRUE(decodedZone1.sensitivity.HasValue());
    EXPECT_EQ(decodedZone1.sensitivity.Value(), 5);

    EXPECT_TRUE(readMotionZonesIter.Next());
    const auto & decodedZone2 = readMotionZonesIter.GetValue();
    EXPECT_TRUE(!decodedZone2.zone.IsNull());
    EXPECT_EQ(decodedZone2.zone.Value(), 2);
    EXPECT_TRUE(decodedZone2.sensitivity.HasValue());
    EXPECT_EQ(decodedZone2.sensitivity.Value(), 10);

    // Should be no more entries
    EXPECT_FALSE(readMotionZonesIter.Next());

    EXPECT_FALSE(readTriggerOptions.motionSensitivity.HasValue());
    EXPECT_TRUE(readTriggerOptions.maxPreRollLen.HasValue());
    EXPECT_EQ(readTriggerOptions.maxPreRollLen.Value(), 1000);

    EXPECT_TRUE(readTriggerOptions.motionTimeControl.HasValue());
    Structs::TransportMotionTriggerTimeControlStruct::DecodableType readMotionTimeControl =
        readTriggerOptions.motionTimeControl.Value();
    EXPECT_EQ(readMotionTimeControl.initialDuration, 5000);
    EXPECT_EQ(readMotionTimeControl.augmentationDuration, 2000);
    EXPECT_EQ(readMotionTimeControl.maxDuration, (uint32_t) 30000);
    EXPECT_EQ(readMotionTimeControl.blindDuration, 1000);

    EXPECT_EQ(readTransportOptions.ingestMethod, IngestMethodsEnum::kCMAFIngest);

    Structs::ContainerOptionsStruct::DecodableType readContainerOptions = readTransportOptions.containerOptions;
    EXPECT_EQ(readContainerOptions.containerType, ContainerFormatEnum::kCmaf);
    EXPECT_TRUE(readContainerOptions.CMAFContainerOptions.HasValue());
    Structs::CMAFContainerOptionsStruct::Type readCMAFContainerOptions = readContainerOptions.CMAFContainerOptions.Value();
    EXPECT_EQ(readCMAFContainerOptions.segmentDuration, 1000);
    EXPECT_EQ(readCMAFContainerOptions.chunkDuration, 500);
    std::string readTrackName(readCMAFContainerOptions.trackName.Value().data(), readCMAFContainerOptions.trackName.Value().size());
    EXPECT_EQ(readTrackName, "video");
    EXPECT_FALSE(readCMAFContainerOptions.metadataEnabled.HasValue());

    /*
     * Test DeallocatePushTransport
     */
    Testing::MockCommandHandler deallocateCommandHandler;
    deallocateCommandHandler.SetFabricIndex(1);
    ConcreteCommandPath kDeallocateCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::DeallocatePushTransport::Id };
    Commands::DeallocatePushTransport::DecodableType deallocateCommandData;
    deallocateCommandData.connectionID = allocatedConnectionID;

    EXPECT_EQ(
        mServer.GetLogic().HandleDeallocatePushTransport(deallocateCommandHandler, kDeallocateCommandPath, deallocateCommandData),
        std::nullopt);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 0);
}

TEST_F(TestPushAVStreamTransportServerLogic, Test_AllocateTransport_Persistence_DeallocateTransport)
{
    /*
     * Test AllocatePushTransport and persistence of currentConnections list
     */
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;

    std::string url = "https://192.168.1.100:554/stream/";
    TransportOptionsDecodableStruct transportOptions;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    Structs::TransportZoneOptionsStruct::Type zone2;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    // Create CMAFContainerOptionsStruct object
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    // Create ContainerOptionsStruct object
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create a TransportMotionTriggerTimeControlStruct object
    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    // Create transport zone options structs
    zone1.zone.SetNonNull(1);
    zone1.sensitivity.SetValue(5);

    zone2.zone.SetNonNull(2);
    zone2.sensitivity.SetValue(10);

    // Encode them into a TLV buffer
    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err;

    err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t encodedLen = writer.GetLengthWritten();

    // Decode the TLV into a DecodableList
    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(encodedLen));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));

    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create TransportOptionsStruct object
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    // Without a delegate, command is unsupported.
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    // Set the delegate to the server logic
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    // Shutdown the Server
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    // CurrentConnections must be stored through the context attribute storage, not under the legacy SafeAttribute key.
    TestPersistentStorageDelegate & storage = mClusterTester.GetTestContext().StorageDelegate();
    EXPECT_TRUE(storage.HasKey(
        DefaultStorageKeyAllocator::AttributeValue(1, PushAvStreamTransport::Id, Attributes::CurrentConnections::Id).KeyName()));
    EXPECT_FALSE(storage.HasKey(
        DefaultStorageKeyAllocator::SafeAttributeValue(1, PushAvStreamTransport::Id, Attributes::CurrentConnections::Id)
            .KeyName()));

    // Start the Server back up
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
    // Validate persisted fields
    EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
    EXPECT_EQ(currentConnection.transportStatus, TransportStatusEnum::kInactive);

    EXPECT_TRUE(currentConnection.transportOptions.HasValue());

    Structs::TransportOptionsStruct::Type lTransportOptions = currentConnection.transportOptions.Value();
    EXPECT_EQ(lTransportOptions.streamUsage, StreamUsageEnum::kAnalysis);
    EXPECT_EQ(lTransportOptions.videoStreamID, 1);
    EXPECT_EQ(lTransportOptions.audioStreamID, 2);
    EXPECT_EQ(lTransportOptions.TLSEndpointID, 1);
    std::string respUrlStr(lTransportOptions.url.data(), lTransportOptions.url.size());
    EXPECT_EQ(respUrlStr, "https://192.168.1.100:554/stream/");

    Structs::TransportTriggerOptionsStruct::Type lTriggerOptions = lTransportOptions.triggerOptions;
    EXPECT_EQ(lTriggerOptions.triggerType, TransportTriggerTypeEnum::kMotion);
    EXPECT_TRUE(lTriggerOptions.motionZones.HasValue());
    EXPECT_FALSE(lTriggerOptions.motionZones.Value().IsNull());

    const auto & motionZonesList = lTriggerOptions.motionZones.Value().Value();

    size_t i = 0;
    for (const auto & zone : motionZonesList)
    {
        if (i == 0)
        {
            EXPECT_TRUE(!zone.zone.IsNull());
            EXPECT_EQ(zone.zone.Value(), 1);
            EXPECT_TRUE(zone.sensitivity.HasValue());
            EXPECT_EQ(zone.sensitivity.Value(), 5);
        }
        else if (i == 1)
        {
            EXPECT_TRUE(!zone.zone.IsNull());
            EXPECT_EQ(zone.zone.Value(), 2);
            EXPECT_TRUE(zone.sensitivity.HasValue());
            EXPECT_EQ(zone.sensitivity.Value(), 10);
        }
        i++;
    }
    EXPECT_EQ(static_cast<int>(i), 2);

    EXPECT_FALSE(lTriggerOptions.motionSensitivity.HasValue());
    EXPECT_TRUE(lTriggerOptions.maxPreRollLen.HasValue());
    EXPECT_EQ(lTriggerOptions.maxPreRollLen.Value(), 1000);

    EXPECT_TRUE(lTriggerOptions.motionTimeControl.HasValue());
    motionTimeControl = lTriggerOptions.motionTimeControl.Value();
    EXPECT_EQ(motionTimeControl.initialDuration, 5000);
    EXPECT_EQ(motionTimeControl.augmentationDuration, 2000);
    EXPECT_EQ(motionTimeControl.maxDuration, (uint32_t) 30000);
    EXPECT_EQ(motionTimeControl.blindDuration, 1000);

    EXPECT_EQ(lTransportOptions.ingestMethod, IngestMethodsEnum::kCMAFIngest);

    containerOptions = lTransportOptions.containerOptions;
    EXPECT_EQ(containerOptions.containerType, ContainerFormatEnum::kCmaf);
    EXPECT_TRUE(containerOptions.CMAFContainerOptions.HasValue());
    Structs::CMAFContainerOptionsStruct::Type lCMAFContainerOptions = containerOptions.CMAFContainerOptions.Value();
    EXPECT_EQ(lCMAFContainerOptions.segmentDuration, 1000);
    EXPECT_EQ(lCMAFContainerOptions.chunkDuration, 500);
    std::string lTrackName(lCMAFContainerOptions.trackName.Value().data(), lCMAFContainerOptions.trackName.Value().size());
    EXPECT_EQ(lTrackName, "video");
    EXPECT_FALSE(lCMAFContainerOptions.metadataEnabled.HasValue());

    /*
     * Test DeallocatePushTransport; This should remove from the in-memory
     * currentConnections list and the persisted store
     */
    Testing::MockCommandHandler deallocateCommandHandler;
    deallocateCommandHandler.SetFabricIndex(1);
    ConcreteCommandPath kDeallocateCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::DeallocatePushTransport::Id };
    Commands::DeallocatePushTransport::DecodableType deallocateCommandData;
    deallocateCommandData.connectionID = allocatedConnectionID;

    EXPECT_EQ(
        mServer.GetLogic().HandleDeallocatePushTransport(deallocateCommandHandler, kDeallocateCommandPath, deallocateCommandData),
        std::nullopt);

    // Restart the server once again to read currentConnections from persisted
    // storage
    // Shutdown the Server
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    // Start the Server back up
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    // The number of currentConnections in persisted storage should be 0.
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 0);
}

TEST_F(MockEventLogging, Test_AllocateTransport_ModifyTransport_FindTransport_FindTransportResponse)
{
    /*
     * Test AllocatePushTransport
     */
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;

    std::string url = "https://192.168.1.100:554/stream/";
    TransportOptionsDecodableStruct transportOptions;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    Structs::TransportZoneOptionsStruct::Type zone2;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    // Create CMAFContainerOptionsStruct object
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    // Create ContainerOptionsStruct object
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create a TransportMotionTriggerTimeControlStruct object
    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    // Create transport zone options structs
    zone1.zone.SetNonNull(1);
    zone1.sensitivity.SetValue(5);

    zone2.zone.SetNonNull(2);
    zone2.sensitivity.SetValue(10);

    // Encode them into a TLV buffer
    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err;

    err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t encodedLen = writer.GetLengthWritten();

    // Decode the TLV into a DecodableList
    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(encodedLen));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));

    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create TransportOptionsStruct object
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Set the delegate to the server logic
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    /*
     * Test ModifyPushTransport
     */

    // Create CMAFContainerOptionsStruct object
    cmafContainerOptions.segmentDuration = 30000;
    cmafContainerOptions.chunkDuration   = 1000;
    cmafContainerOptions.metadataEnabled.ClearValue();

    // Create ContainerOptionsStruct object
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create a TransportMotionTriggerTimeControlStruct object
    motionTimeControl.initialDuration      = 1000;
    motionTimeControl.augmentationDuration = 1000;
    motionTimeControl.maxDuration          = 10000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    // Create transport zone options structs
    zone1.zone.SetNonNull(7);
    zone1.sensitivity.SetValue(8);

    zone2.zone.SetNonNull(9);
    zone2.sensitivity.SetValue(6);

    // Encode them into a TLV buffer
    TLV::TLVWriter modifyTLVWriter;
    modifyTLVWriter.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter modifyContainerWriter;

    err = modifyTLVWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, modifyContainerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(modifyContainerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(modifyContainerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = modifyTLVWriter.CloseContainer(modifyContainerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t modifyEncodedLen = modifyTLVWriter.GetLengthWritten();

    // Decode the TLV into a DecodableList
    TLV::TLVReader modifyMotionZonesReader;
    modifyMotionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(modifyEncodedLen));
    err = modifyMotionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> modifyDecodedList;

    err = modifyDecodedList.Decode(modifyMotionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(modifyDecodedList));

    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create TransportOptionsStruct object
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(11);
    transportOptions.audioStreamID.SetValue(22);
    transportOptions.TLSEndpointID    = 1;
    url                               = "https://192.168.1.100:554/modify-stream/";
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    Testing::MockCommandHandler modifyCommandHandler;
    modifyCommandHandler.SetFabricIndex(1);

    ConcreteCommandPath kModifyCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::ModifyPushTransport::Id };
    Commands::ModifyPushTransport::DecodableType modifyCommandData;
    modifyCommandData.connectionID     = allocatedConnectionID;
    modifyCommandData.transportOptions = transportOptions;

    mServer.GetLogic().HandleModifyPushTransport(modifyCommandHandler, kModifyCommandPath, modifyCommandData);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);

    /*
     * Test FindPushTransport
     */

    Testing::MockCommandHandler findCommandHandler;
    findCommandHandler.SetFabricIndex(1);

    ConcreteCommandPath kFindCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::FindTransport::Id };
    Commands::FindTransport::DecodableType findCommandData;
    // As connectionID is static, the new allocated connectionID will be 2.
    findCommandData.connectionID.SetNonNull(allocatedConnectionID);

    mServer.GetLogic().HandleFindTransport(findCommandHandler, kFindCommandPath, findCommandData);

    // Check the response
    EXPECT_TRUE(findCommandHandler.HasResponse());
    EXPECT_EQ(findCommandHandler.GetResponseCount(), (size_t) 1);

    // Decode response using MockCommandHandler helper
    Commands::FindTransportResponse::DecodableType decodedResponse;
    err = findCommandHandler.DecodeResponse(decodedResponse);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    auto iter = decodedResponse.transportConfigurations.begin();

    EXPECT_TRUE(iter.Next());

    Structs::TransportConfigurationStruct::DecodableType readTransportConfiguration = iter.GetValue();
    EXPECT_EQ(readTransportConfiguration.connectionID, allocatedConnectionID);
    EXPECT_EQ(readTransportConfiguration.transportStatus, TransportStatusEnum::kInactive);

    EXPECT_TRUE(readTransportConfiguration.transportOptions.HasValue());
    Structs::TransportOptionsStruct::DecodableType findTransportOptions = readTransportConfiguration.transportOptions.Value();
    EXPECT_EQ(findTransportOptions.streamUsage, StreamUsageEnum::kAnalysis);
    EXPECT_EQ(findTransportOptions.videoStreamID, 11);
    EXPECT_EQ(findTransportOptions.audioStreamID, 22);
    EXPECT_EQ(findTransportOptions.TLSEndpointID, 1);

    std::string findUrlStr(findTransportOptions.url.data(), findTransportOptions.url.size());
    EXPECT_EQ(findUrlStr, "https://192.168.1.100:554/modify-stream/");

    Structs::TransportTriggerOptionsStruct::DecodableType findTriggerOptions = findTransportOptions.triggerOptions;
    EXPECT_EQ(findTriggerOptions.triggerType, TransportTriggerTypeEnum::kMotion);
    EXPECT_TRUE(findTriggerOptions.motionZones.HasValue());
    EXPECT_FALSE(findTriggerOptions.motionZones.Value().IsNull());

    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> findMotionZonesList =
        findTriggerOptions.motionZones.Value().Value();

    auto findMotionZonesIter = findMotionZonesList.begin();

    EXPECT_TRUE(findMotionZonesIter.Next());
    const auto & decodedZone1 = findMotionZonesIter.GetValue();
    EXPECT_TRUE(!decodedZone1.zone.IsNull());
    EXPECT_EQ(decodedZone1.zone.Value(), 7);
    EXPECT_TRUE(decodedZone1.sensitivity.HasValue());
    EXPECT_EQ(decodedZone1.sensitivity.Value(), 8);

    EXPECT_TRUE(findMotionZonesIter.Next());
    const auto & decodedZone2 = findMotionZonesIter.GetValue();
    EXPECT_TRUE(!decodedZone2.zone.IsNull());
    EXPECT_EQ(decodedZone2.zone.Value(), 9);
    EXPECT_TRUE(decodedZone2.sensitivity.HasValue());
    EXPECT_EQ(decodedZone2.sensitivity.Value(), 6);

    // Should be no more entries
    EXPECT_FALSE(findMotionZonesIter.Next());

    EXPECT_FALSE(findTriggerOptions.motionSensitivity.HasValue());
    EXPECT_TRUE(findTriggerOptions.maxPreRollLen.HasValue());
    EXPECT_EQ(findTriggerOptions.maxPreRollLen.Value(), 1000);

    EXPECT_TRUE(findTriggerOptions.motionTimeControl.HasValue());
    Structs::TransportMotionTriggerTimeControlStruct::DecodableType findMotionTimeControl =
        findTriggerOptions.motionTimeControl.Value();
    EXPECT_EQ(findMotionTimeControl.initialDuration, 1000);
    EXPECT_EQ(findMotionTimeControl.augmentationDuration, 1000);
    EXPECT_EQ(findMotionTimeControl.maxDuration, (uint32_t) 10000);
    EXPECT_EQ(findMotionTimeControl.blindDuration, 1000);

    EXPECT_EQ(findTransportOptions.ingestMethod, IngestMethodsEnum::kCMAFIngest);

    Structs::ContainerOptionsStruct::DecodableType findContainerOptions = findTransportOptions.containerOptions;
    EXPECT_EQ(findContainerOptions.containerType, ContainerFormatEnum::kCmaf);
    EXPECT_TRUE(findContainerOptions.CMAFContainerOptions.HasValue());
    Structs::CMAFContainerOptionsStruct::Type findCMAFContainerOptions = findContainerOptions.CMAFContainerOptions.Value();
    EXPECT_EQ(findCMAFContainerOptions.segmentDuration, 30000);
    EXPECT_EQ(findCMAFContainerOptions.chunkDuration, 1000);
    EXPECT_FALSE(findCMAFContainerOptions.metadataEnabled.HasValue());

    EXPECT_FALSE(iter.Next());
}

TEST_F(MockEventLogging, Test_AllocateTransport_SetTransportStatus_ManuallyTriggerTransport)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;

    std::string url = "https://192.168.1.100:554/stream/";
    TransportOptionsDecodableStruct transportOptions;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    Structs::TransportZoneOptionsStruct::Type zone2;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    // Create CMAFContainerOptionsStruct object
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    // Create ContainerOptionsStruct object
    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    // Create a TransportMotionTriggerTimeControlStruct object
    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    // Create transport zone options structs
    zone1.zone.SetNonNull(1);
    zone1.sensitivity.SetValue(5);

    zone2.zone.SetNonNull(2);
    zone2.sensitivity.SetValue(10);

    // Encode them into a TLV buffer
    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err;

    err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t encodedLen = writer.GetLengthWritten();

    // Decode the TLV into a DecodableList
    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(encodedLen));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));

    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    // Create TransportOptionsStruct object
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);

    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    /*
     * Test SetTransportStatus
     */

    Testing::MockCommandHandler setCommandHandler;
    setCommandHandler.SetFabricIndex(1);

    ConcreteCommandPath kSetCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::SetTransportStatus::Id };
    Commands::SetTransportStatus::DecodableType setCommandData;

    setCommandData.connectionID.SetNonNull(allocatedConnectionID);
    setCommandData.transportStatus = TransportStatusEnum::kActive;
    mServer.GetLogic().HandleSetTransportStatus(setCommandHandler, kSetCommandPath, setCommandData);

    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].transportStatus, TransportStatusEnum::kActive);

    Testing::MockCommandHandler triggerCommandHandler;
    triggerCommandHandler.SetFabricIndex(1);

    ConcreteCommandPath kTriggerCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::ManuallyTriggerTransport::Id };
    Commands::ManuallyTriggerTransport::DecodableType triggerCommandData;
    triggerCommandData.connectionID     = allocatedConnectionID;
    triggerCommandData.activationReason = TriggerActivationReasonEnum::kUserInitiated;

    mServer.GetLogic().HandleManuallyTriggerTransport(triggerCommandHandler, kTriggerCommandPath, triggerCommandData);
}

TEST_F(MockEventLogging, Test_AllocateTransport_UpdateMotionZoneOptions)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url = "https://192.168.1.100:554/stream/";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    Structs::TransportZoneOptionsStruct::Type zone2;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    zone1.zone.SetNonNull(1);
    zone1.sensitivity.SetValue(5);

    zone2.zone.SetNonNull(2);
    zone2.sensitivity.SetValue(10);

    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone2);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    size_t encodedLen = writer.GetLengthWritten();

    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(encodedLen));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));
    triggerOptions.motionSensitivity.ClearValue();
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);

    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    /*
     * Test UpdateMotionZoneOptions: NotFound for invalid connectionID
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = 9999;
        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::NotFound);
    }

    /*
     * Test UpdateMotionZoneOptions: NotFound for different fabric
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(2);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::NotFound);
    }

    /*
     * Test UpdateMotionZoneOptions: Success with empty motion zones list
     */
    {
        uint8_t emptyTlvBuffer[32];
        TLV::TLVWriter emptyWriter;
        emptyWriter.Init(emptyTlvBuffer, sizeof(emptyTlvBuffer));

        TLV::TLVWriter emptyContainerWriter;
        CHIP_ERROR errEmpty = emptyWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, emptyContainerWriter);
        EXPECT_EQ(errEmpty, CHIP_NO_ERROR);

        errEmpty = emptyWriter.CloseContainer(emptyContainerWriter);
        EXPECT_EQ(errEmpty, CHIP_NO_ERROR);

        TLV::TLVReader emptyReader;
        emptyReader.Init(emptyTlvBuffer, static_cast<uint32_t>(emptyWriter.GetLengthWritten()));
        errEmpty = emptyReader.Next();
        EXPECT_EQ(errEmpty, CHIP_NO_ERROR);

        DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> zonesList;
        errEmpty = zonesList.Decode(emptyReader);
        EXPECT_EQ(errEmpty, CHIP_NO_ERROR);

        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionZones.SetNonNull(zonesList);

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_TRUE(updateHandler.GetLastStatus().status.IsSuccess());

        EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
        auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
        EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
        EXPECT_TRUE(currentConnection.transportOptions.HasValue());
        auto lTransportOptions = currentConnection.transportOptions.Value();
        auto lTriggerOptions   = lTransportOptions.triggerOptions;
        EXPECT_TRUE(lTriggerOptions.motionZones.HasValue());
        EXPECT_FALSE(lTriggerOptions.motionZones.Value().IsNull());
        EXPECT_EQ(lTriggerOptions.motionZones.Value().Value().size(), (size_t) 0);
    }

    /*
     * Test UpdateMotionZoneOptions: InvalidCommand when zone entry is missing sensitivity with PerZoneSensitivity feature
     */
    {
        uint8_t noSensTlvBuffer[256];
        Structs::TransportZoneOptionsStruct::Type noSensZone;
        DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> noSensDecodedList;

        noSensZone.zone.SetNonNull(4);
        noSensZone.sensitivity.ClearValue();

        TLV::TLVWriter noSensWriter;
        noSensWriter.Init(noSensTlvBuffer, sizeof(noSensTlvBuffer));

        TLV::TLVWriter noSensContainerWriter;
        EXPECT_EQ(noSensWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, noSensContainerWriter), CHIP_NO_ERROR);
        EXPECT_EQ(DataModel::Encode(noSensContainerWriter, TLV::AnonymousTag(), noSensZone), CHIP_NO_ERROR);
        EXPECT_EQ(noSensWriter.CloseContainer(noSensContainerWriter), CHIP_NO_ERROR);

        TLV::TLVReader noSensReader;
        noSensReader.Init(noSensTlvBuffer, static_cast<uint32_t>(noSensWriter.GetLengthWritten()));
        EXPECT_EQ(noSensReader.Next(), CHIP_NO_ERROR);
        EXPECT_EQ(noSensDecodedList.Decode(noSensReader), CHIP_NO_ERROR);

        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionZones.SetNonNull(noSensDecodedList);

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    /*
     * Test UpdateMotionZoneOptions: Success with updated non-empty motion zones list and sensitivity
     */
    {
        uint8_t updateTlvBuffer[256];
        Structs::TransportZoneOptionsStruct::Type updateZone;
        DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> updateDecodedList;

        updateZone.zone.SetNonNull(3);
        updateZone.sensitivity.SetValue(8);

        TLV::TLVWriter updateWriter;
        updateWriter.Init(updateTlvBuffer, sizeof(updateTlvBuffer));

        TLV::TLVWriter updateContainerWriter;
        CHIP_ERROR errUpdate = updateWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, updateContainerWriter);
        EXPECT_EQ(errUpdate, CHIP_NO_ERROR);

        errUpdate = DataModel::Encode(updateContainerWriter, TLV::AnonymousTag(), updateZone);
        EXPECT_EQ(errUpdate, CHIP_NO_ERROR);

        errUpdate = updateWriter.CloseContainer(updateContainerWriter);
        EXPECT_EQ(errUpdate, CHIP_NO_ERROR);

        TLV::TLVReader updateReader;
        updateReader.Init(updateTlvBuffer, static_cast<uint32_t>(updateWriter.GetLengthWritten()));
        errUpdate = updateReader.Next();
        EXPECT_EQ(errUpdate, CHIP_NO_ERROR);

        errUpdate = updateDecodedList.Decode(updateReader);
        EXPECT_EQ(errUpdate, CHIP_NO_ERROR);

        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionZones.SetNonNull(updateDecodedList);

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_TRUE(updateHandler.GetLastStatus().status.IsSuccess());

        auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
        EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
        EXPECT_TRUE(currentConnection.transportOptions.HasValue());
        auto lTransportOptions = currentConnection.transportOptions.Value();
        auto lTriggerOptions   = lTransportOptions.triggerOptions;

        EXPECT_TRUE(lTriggerOptions.motionZones.HasValue());
        EXPECT_FALSE(lTriggerOptions.motionZones.Value().IsNull());
        const auto & updatedZonesList = lTriggerOptions.motionZones.Value().Value();
        EXPECT_EQ(updatedZonesList.size(), (size_t) 1);
        EXPECT_FALSE(updatedZonesList[0].zone.IsNull());
        EXPECT_EQ(updatedZonesList[0].zone.Value(), 3);
        EXPECT_TRUE(updatedZonesList[0].sensitivity.HasValue());
        EXPECT_EQ(updatedZonesList[0].sensitivity.Value(), 8);
    }

    /*
     * Test UpdateMotionZoneOptions: InvalidCommand when motionSensitivity provided with PerZoneSensitivity feature
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionSensitivity.SetValue(DataModel::MakeNullable(static_cast<uint8_t>(7)));

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    /*
     * Test UpdateMotionZoneOptions: Success with null motion zones list
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionZones.SetNull();

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_TRUE(updateHandler.GetLastStatus().status.IsSuccess());

        auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
        EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
        EXPECT_TRUE(currentConnection.transportOptions.HasValue());
        auto lTransportOptions = currentConnection.transportOptions.Value();
        auto lTriggerOptions   = lTransportOptions.triggerOptions;

        EXPECT_TRUE(lTriggerOptions.motionZones.HasValue());
        EXPECT_TRUE(lTriggerOptions.motionZones.Value().IsNull());
    }
}

TEST_F(MockEventLoggingNoPerZoneSensitivity, Test_AllocateTransport_UpdateMotionZoneOptions_NoPerZoneSensitivity)
{
    CMAFContainerOptionsStruct cmafContainerOptions;
    ContainerOptionsStruct containerOptions;
    TransportMotionTriggerTimeControlDecodableStruct motionTimeControl;
    TransportTriggerOptionsDecodableStruct triggerOptions;
    TransportOptionsDecodableStruct transportOptions;

    std::string url = "https://192.168.1.100:554/stream/";

    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    std::string trackName                = "video";
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));
    cmafContainerOptions.metadataEnabled.ClearValue();

    containerOptions.containerType = ContainerFormatEnum::kCmaf;
    containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);

    motionTimeControl.initialDuration      = 5000;
    motionTimeControl.augmentationDuration = 2000;
    motionTimeControl.maxDuration          = 30000;
    motionTimeControl.blindDuration        = 1000;

    triggerOptions.triggerType = TransportTriggerTypeEnum::kMotion;

    uint8_t tlvBuffer[512];
    Structs::TransportZoneOptionsStruct::Type zone1;
    DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> decodedList;

    zone1.zone.SetNonNull(1);
    zone1.sensitivity.ClearValue();

    TLV::TLVWriter writer;
    writer.Init(tlvBuffer, sizeof(tlvBuffer));

    TLV::TLVWriter containerWriter;
    CHIP_ERROR err = writer.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = DataModel::Encode(containerWriter, TLV::AnonymousTag(), zone1);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = writer.CloseContainer(containerWriter);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    TLV::TLVReader motionZonesReader;
    motionZonesReader.Init(tlvBuffer, static_cast<uint32_t>(writer.GetLengthWritten()));
    err = motionZonesReader.Next();
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = decodedList.Decode(motionZonesReader);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    triggerOptions.motionZones.SetValue(DataModel::MakeNullable(decodedList));
    triggerOptions.motionSensitivity.SetValue(DataModel::MakeNullable(static_cast<uint8_t>(5)));
    triggerOptions.motionTimeControl.SetValue(motionTimeControl);
    triggerOptions.maxPreRollLen.SetValue(1000);

    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID    = 1;
    transportOptions.url              = Span(url.data(), url.size());
    transportOptions.triggerOptions   = triggerOptions;
    transportOptions.containerOptions = containerOptions;
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);

    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    /*
     * Test UpdateMotionZoneOptions: ConstraintError when motionSensitivity is 0 (out of range)
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionSensitivity.SetValue(DataModel::MakeNullable(static_cast<uint8_t>(0)));

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::ConstraintError);
    }

    /*
     * Test UpdateMotionZoneOptions: ConstraintError when motionSensitivity is 11 (out of range)
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionSensitivity.SetValue(DataModel::MakeNullable(static_cast<uint8_t>(11)));

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::ConstraintError);
    }

    /*
     * Test UpdateMotionZoneOptions: Success updating motionSensitivity to valid value (7)
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionSensitivity.SetValue(DataModel::MakeNullable(static_cast<uint8_t>(7)));

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_TRUE(updateHandler.GetLastStatus().status.IsSuccess());

        auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
        EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
        EXPECT_TRUE(currentConnection.transportOptions.HasValue());
        auto lTransportOptions = currentConnection.transportOptions.Value();
        auto lTriggerOptions   = lTransportOptions.triggerOptions;

        EXPECT_TRUE(lTriggerOptions.motionSensitivity.HasValue());
        EXPECT_FALSE(lTriggerOptions.motionSensitivity.Value().IsNull());
        EXPECT_EQ(lTriggerOptions.motionSensitivity.Value().Value(), 7);
    }

    /*
     * Test UpdateMotionZoneOptions: Success updating motionSensitivity to Null
     */
    {
        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionSensitivity.SetValue(DataModel::NullNullable);

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_TRUE(updateHandler.GetLastStatus().status.IsSuccess());

        auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
        EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
        EXPECT_TRUE(currentConnection.transportOptions.HasValue());
        auto lTransportOptions = currentConnection.transportOptions.Value();
        auto lTriggerOptions   = lTransportOptions.triggerOptions;

        EXPECT_TRUE(lTriggerOptions.motionSensitivity.HasValue());
        EXPECT_TRUE(lTriggerOptions.motionSensitivity.Value().IsNull());
    }

    /*
     * Test UpdateMotionZoneOptions: InvalidCommand when zone entry includes sensitivity without PerZoneSensitivity feature
     */
    {
        uint8_t sensTlvBuffer[256];
        Structs::TransportZoneOptionsStruct::Type sensZone;
        DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> sensDecodedList;

        sensZone.zone.SetNonNull(2);
        sensZone.sensitivity.SetValue(5);

        TLV::TLVWriter sensWriter;
        sensWriter.Init(sensTlvBuffer, sizeof(sensTlvBuffer));

        TLV::TLVWriter sensContainerWriter;
        EXPECT_EQ(sensWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, sensContainerWriter), CHIP_NO_ERROR);
        EXPECT_EQ(DataModel::Encode(sensContainerWriter, TLV::AnonymousTag(), sensZone), CHIP_NO_ERROR);
        EXPECT_EQ(sensWriter.CloseContainer(sensContainerWriter), CHIP_NO_ERROR);

        TLV::TLVReader sensReader;
        sensReader.Init(sensTlvBuffer, static_cast<uint32_t>(sensWriter.GetLengthWritten()));
        EXPECT_EQ(sensReader.Next(), CHIP_NO_ERROR);
        EXPECT_EQ(sensDecodedList.Decode(sensReader), CHIP_NO_ERROR);

        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionZones.SetNonNull(sensDecodedList);

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_EQ(updateHandler.GetLastStatus().status.GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    /*
     * Test UpdateMotionZoneOptions: Success updating motionZones without sensitivity when PerZoneSensitivity is disabled
     */
    {
        uint8_t updateTlvBuffer[256];
        Structs::TransportZoneOptionsStruct::Type updateZone;
        DataModel::DecodableList<Structs::TransportZoneOptionsStruct::DecodableType> updateDecodedList;

        updateZone.zone.SetNonNull(2);
        updateZone.sensitivity.ClearValue();

        TLV::TLVWriter updateWriter;
        updateWriter.Init(updateTlvBuffer, sizeof(updateTlvBuffer));

        TLV::TLVWriter updateContainerWriter;
        EXPECT_EQ(updateWriter.OpenContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, updateContainerWriter), CHIP_NO_ERROR);
        EXPECT_EQ(DataModel::Encode(updateContainerWriter, TLV::AnonymousTag(), updateZone), CHIP_NO_ERROR);
        EXPECT_EQ(updateWriter.CloseContainer(updateContainerWriter), CHIP_NO_ERROR);

        TLV::TLVReader updateReader;
        updateReader.Init(updateTlvBuffer, static_cast<uint32_t>(updateWriter.GetLengthWritten()));
        EXPECT_EQ(updateReader.Next(), CHIP_NO_ERROR);
        EXPECT_EQ(updateDecodedList.Decode(updateReader), CHIP_NO_ERROR);

        Testing::MockCommandHandler updateHandler;
        updateHandler.SetFabricIndex(1);
        ConcreteCommandPath kUpdatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::UpdateMotionZoneOptions::Id };
        Commands::UpdateMotionZoneOptions::DecodableType updateData;
        updateData.connectionID = allocatedConnectionID;
        updateData.motionZones.SetNonNull(updateDecodedList);

        mServer.GetLogic().HandleUpdateMotionZoneOptions(updateHandler, kUpdatePath, updateData);
        EXPECT_TRUE(updateHandler.HasStatus());
        EXPECT_TRUE(updateHandler.GetLastStatus().status.IsSuccess());

        auto currentConnection = mServer.GetLogic().mCurrentConnections[0];
        EXPECT_EQ(currentConnection.connectionID, allocatedConnectionID);
        EXPECT_TRUE(currentConnection.transportOptions.HasValue());
        auto lTransportOptions = currentConnection.transportOptions.Value();
        auto lTriggerOptions   = lTransportOptions.triggerOptions;

        EXPECT_TRUE(lTriggerOptions.motionZones.HasValue());
        EXPECT_FALSE(lTriggerOptions.motionZones.Value().IsNull());
        const auto & updatedZonesList = lTriggerOptions.motionZones.Value().Value();
        EXPECT_EQ(updatedZonesList.size(), (size_t) 1);
        EXPECT_FALSE(updatedZonesList[0].zone.IsNull());
        EXPECT_EQ(updatedZonesList[0].zone.Value(), 2);
        EXPECT_FALSE(updatedZonesList[0].sensitivity.HasValue());
    }
}

namespace {

ConcreteAttributePath CurrentConnectionsPath()
{
    return ConcreteAttributePath(1, PushAvStreamTransport::Id, Attributes::CurrentConnections::Id);
}

} // namespace

TEST_F(TestPushAVStreamTransportServerLogic, MigrationTest_LegacyValueIsMovedAndDeleted)
{
    TestPersistentStorageDelegate & storage   = mClusterTester.GetTestContext().StorageDelegate();
    AttributePersistenceProvider & dstStorage = mClusterTester.GetServerClusterContext().attributeStorage;
    DefaultSafeAttributePersistenceProvider safeStorage;
    ASSERT_EQ(safeStorage.Init(&storage), CHIP_NO_ERROR);

    const uint8_t kLegacyValue[] = { 0x16, 0x18 };
    ASSERT_EQ(safeStorage.SafeWriteValue(CurrentConnectionsPath(), ByteSpan(kLegacyValue)), CHIP_NO_ERROR);

    ASSERT_EQ(MigratePushAvStreamTransportServerStorage(1, safeStorage, dstStorage), CHIP_NO_ERROR);

    uint8_t readBuffer[sizeof(kLegacyValue) + 1] = {};
    MutableByteSpan readSpan(readBuffer);
    ASSERT_EQ(dstStorage.ReadValue(CurrentConnectionsPath(), readSpan), CHIP_NO_ERROR);
    EXPECT_TRUE(readSpan.data_equal(ByteSpan(kLegacyValue)));

    MutableByteSpan safeReadSpan(readBuffer);
    EXPECT_EQ(safeStorage.SafeReadValue(CurrentConnectionsPath(), safeReadSpan), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
}

TEST_F(TestPushAVStreamTransportServerLogic, MigrationTest_ExistingValueIsNotOverwritten)
{
    TestPersistentStorageDelegate & storage   = mClusterTester.GetTestContext().StorageDelegate();
    AttributePersistenceProvider & dstStorage = mClusterTester.GetServerClusterContext().attributeStorage;
    DefaultSafeAttributePersistenceProvider safeStorage;
    ASSERT_EQ(safeStorage.Init(&storage), CHIP_NO_ERROR);

    const uint8_t kLegacyValue[]  = { 0x16, 0x18 };
    const uint8_t kCurrentValue[] = { 0x16, 0x15, 0x18, 0x18 };
    ASSERT_EQ(safeStorage.SafeWriteValue(CurrentConnectionsPath(), ByteSpan(kLegacyValue)), CHIP_NO_ERROR);
    ASSERT_EQ(dstStorage.WriteValue(CurrentConnectionsPath(), ByteSpan(kCurrentValue)), CHIP_NO_ERROR);

    ASSERT_EQ(MigratePushAvStreamTransportServerStorage(1, safeStorage, dstStorage), CHIP_NO_ERROR);

    uint8_t readBuffer[sizeof(kCurrentValue) + 1] = {};
    MutableByteSpan readSpan(readBuffer);
    ASSERT_EQ(dstStorage.ReadValue(CurrentConnectionsPath(), readSpan), CHIP_NO_ERROR);
    EXPECT_TRUE(readSpan.data_equal(ByteSpan(kCurrentValue)));
}

TEST_F(TestPushAVStreamTransportServerLogic, MigrationTest_NoStoredValue)
{
    TestPersistentStorageDelegate & storage   = mClusterTester.GetTestContext().StorageDelegate();
    AttributePersistenceProvider & dstStorage = mClusterTester.GetServerClusterContext().attributeStorage;
    DefaultSafeAttributePersistenceProvider safeStorage;
    ASSERT_EQ(safeStorage.Init(&storage), CHIP_NO_ERROR);

    ASSERT_EQ(MigratePushAvStreamTransportServerStorage(1, safeStorage, dstStorage), CHIP_NO_ERROR);
    EXPECT_EQ(storage.GetNumKeys(), 0u);

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    EXPECT_TRUE(mServer.GetLogic().mCurrentConnections.empty());
}

TEST_F(TestPushAVStreamTransportServerLogic, MigrationTest_LegacyCurrentConnectionsAreLoaded)
{
    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    CMAFContainerOptionsStruct cmafContainerOptions;
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));

    TransportOptionsDecodableStruct transportOptions;
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID                  = 1;
    transportOptions.url                            = Span(url.data(), url.size());
    transportOptions.triggerOptions.triggerType     = TransportTriggerTypeEnum::kContinuous;
    transportOptions.containerOptions.containerType = ContainerFormatEnum::kCmaf;
    transportOptions.containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.GetLogic().SetDelegate(&mockDelegate);
    mServer.GetLogic().SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    // Rewrite the stored value under the legacy SafeAttribute key, as older firmware stored it.
    TestPersistentStorageDelegate & storage   = mClusterTester.GetTestContext().StorageDelegate();
    AttributePersistenceProvider & dstStorage = mClusterTester.GetServerClusterContext().attributeStorage;
    DefaultSafeAttributePersistenceProvider safeStorage;
    ASSERT_EQ(safeStorage.Init(&storage), CHIP_NO_ERROR);

    Platform::ScopedMemoryBuffer<uint8_t> buffer;
    ASSERT_TRUE(buffer.Alloc(kMaxCurrentConnectionsSerializedSize));
    MutableByteSpan storedValue(buffer.Get(), kMaxCurrentConnectionsSerializedSize);
    ASSERT_EQ(dstStorage.ReadValue(CurrentConnectionsPath(), storedValue), CHIP_NO_ERROR);
    ASSERT_EQ(safeStorage.SafeWriteValue(CurrentConnectionsPath(), storedValue), CHIP_NO_ERROR);
    ASSERT_EQ(
        storage.SyncDeleteKeyValue(
            DefaultStorageKeyAllocator::AttributeValue(1, PushAvStreamTransport::Id, Attributes::CurrentConnections::Id).KeyName()),
        CHIP_NO_ERROR);

    ASSERT_EQ(MigratePushAvStreamTransportServerStorage(1, safeStorage, dstStorage), CHIP_NO_ERROR);
    EXPECT_FALSE(storage.HasKey(
        DefaultStorageKeyAllocator::SafeAttributeValue(1, PushAvStreamTransport::Id, Attributes::CurrentConnections::Id)
            .KeyName()));

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), (size_t) 1);
    EXPECT_EQ(mServer.GetLogic().mCurrentConnections[0].connectionID, allocatedConnectionID);
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
}

namespace {

template <typename DecodableEventType>
CHIP_ERROR ReadLatestLoggedInfoEvent(EventHeader & outHeader, DecodableEventType & outEvent)
{
    TLV::TLVReader reader;
    CircularEventBufferWrapper bufWrapper;
    ReturnErrorOnFailure(EventManagement::GetInstance().GetEventReader(reader, PriorityLevel::Info, &bufWrapper));

    bool found = false;
    while (reader.Next() == CHIP_NO_ERROR)
    {
        TLV::TLVReader itemReader(reader);
        EventReportIB::Parser reportParser;
        ReturnErrorOnFailure(reportParser.Init(itemReader));

        EventDataIB::Parser dataParser;
        ReturnErrorOnFailure(reportParser.GetEventData(&dataParser));

        EventHeader header;
        ReturnErrorOnFailure(dataParser.DecodeEventHeader(header));
        if (header.mPath.mClusterId == Clusters::PushAvStreamTransport::Id &&
            header.mPath.mEventId == DecodableEventType::GetEventId())
        {
            TLV::TLVReader dataReader;
            ReturnErrorOnFailure(dataParser.GetData(&dataReader));
            DecodableEventType candidate;
            ReturnErrorOnFailure(DataModel::Decode(dataReader, candidate));
            outEvent  = candidate;
            outHeader = header;
            found     = true;
        }
    }

    return found ? CHIP_NO_ERROR : CHIP_ERROR_NOT_FOUND;
}

} // namespace

TEST_F(MockEventLogging, NotifyTransportEventsReportResolvedSessionAndActivationReasonConformance)
{
    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    CMAFContainerOptionsStruct cmafContainerOptions;
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));

    TransportOptionsDecodableStruct transportOptions;
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID                  = 1;
    transportOptions.url                            = Span(url.data(), url.size());
    transportOptions.triggerOptions.triggerType     = TransportTriggerTypeEnum::kContinuous;
    transportOptions.containerOptions.containerType = ContainerFormatEnum::kCmaf;
    transportOptions.containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = transportOptions;

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.SetDelegate(&mockDelegate);
    mServer.SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, kCommandPath, commandData), std::nullopt);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), static_cast<size_t>(1));
    const uint16_t connectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    // 1. Without a supplied session number, NotifyTransportStarted uses delegate's GetCMAFSessionNumber() (connectionID + 2000)
    //    and retains ActivationReason when TriggerType == kCommand (rejecting missing ActivationReason for kCommand).
    EXPECT_EQ(mServer.NotifyTransportStarted(connectionID, TransportTriggerTypeEnum::kCommand, NullOptional),
              Status::ConstraintError);
    EXPECT_EQ(mServer.NotifyTransportStarted(connectionID, TransportTriggerTypeEnum::kCommand,
                                             MakeOptional(TriggerActivationReasonEnum::kUserInitiated)),
              Status::Success);
    {
        EventHeader header;
        Events::PushTransportBegin::DecodableType beginEvent;
        ASSERT_EQ(ReadLatestLoggedInfoEvent(header, beginEvent), CHIP_NO_ERROR);
        EXPECT_EQ(beginEvent.connectionID, connectionID);
        EXPECT_EQ(beginEvent.triggerType, TransportTriggerTypeEnum::kCommand);
        ASSERT_TRUE(beginEvent.activationReason.HasValue());
        EXPECT_EQ(beginEvent.activationReason.Value(), TriggerActivationReasonEnum::kUserInitiated);
        ASSERT_TRUE(beginEvent.containerType.HasValue());
        EXPECT_EQ(beginEvent.containerType.Value(), ContainerFormatEnum::kCmaf);
        ASSERT_TRUE(beginEvent.CMAFSessionNumber.HasValue());
        EXPECT_EQ(beginEvent.CMAFSessionNumber.Value(), static_cast<uint64_t>(connectionID) + 2000u);
    }

    // 2. With a supplied session number and TriggerType != kCommand, NotifyTransportStarted overrides the delegate's session
    //    number and omits ActivationReason per Matter spec conformance (TriggerType == Command).
    EXPECT_EQ(mServer.NotifyTransportStarted(connectionID, TransportTriggerTypeEnum::kMotion,
                                             MakeOptional(TriggerActivationReasonEnum::kAutomation),
                                             MakeOptional(static_cast<uint64_t>(7))),
              Status::Success);
    {
        EventHeader header;
        Events::PushTransportBegin::DecodableType beginEvent;
        ASSERT_EQ(ReadLatestLoggedInfoEvent(header, beginEvent), CHIP_NO_ERROR);
        EXPECT_EQ(beginEvent.connectionID, connectionID);
        EXPECT_EQ(beginEvent.triggerType, TransportTriggerTypeEnum::kMotion);
        EXPECT_FALSE(beginEvent.activationReason.HasValue());
        ASSERT_TRUE(beginEvent.CMAFSessionNumber.HasValue());
        EXPECT_EQ(beginEvent.CMAFSessionNumber.Value(), 7u);
    }

    // 3. NotifyTransportStopped uses delegate's session number when omitted, and the supplied session number when provided.
    EXPECT_EQ(mServer.NotifyTransportStopped(connectionID, TransportTriggerTypeEnum::kMotion), Status::Success);
    {
        EventHeader header;
        Events::PushTransportEnd::DecodableType endEvent;
        ASSERT_EQ(ReadLatestLoggedInfoEvent(header, endEvent), CHIP_NO_ERROR);
        EXPECT_EQ(endEvent.connectionID, connectionID);
        ASSERT_TRUE(endEvent.containerType.HasValue());
        EXPECT_EQ(endEvent.containerType.Value(), ContainerFormatEnum::kCmaf);
        ASSERT_TRUE(endEvent.CMAFSessionNumber.HasValue());
        EXPECT_EQ(endEvent.CMAFSessionNumber.Value(), static_cast<uint64_t>(connectionID) + 2000u);
    }

    EXPECT_EQ(
        mServer.NotifyTransportStopped(connectionID, TransportTriggerTypeEnum::kMotion, MakeOptional(static_cast<uint64_t>(7))),
        Status::Success);
    {
        EventHeader header;
        Events::PushTransportEnd::DecodableType endEvent;
        ASSERT_EQ(ReadLatestLoggedInfoEvent(header, endEvent), CHIP_NO_ERROR);
        EXPECT_EQ(endEvent.connectionID, connectionID);
        ASSERT_TRUE(endEvent.CMAFSessionNumber.HasValue());
        EXPECT_EQ(endEvent.CMAFSessionNumber.Value(), 7u);
    }
}

TEST_F(MockEventLogging, NotifyTransportStoppedAfterDeallocationEmitsSuppliedCMAFSessionNumber)
{
    std::string url       = "https://192.168.1.100:554/stream/";
    std::string trackName = "video";

    CMAFContainerOptionsStruct cmafContainerOptions;
    cmafContainerOptions.segmentDuration = 1000;
    cmafContainerOptions.chunkDuration   = 500;
    cmafContainerOptions.trackName.SetValue(Span(trackName.data(), trackName.size()));

    TransportOptionsDecodableStruct transportOptions;
    transportOptions.streamUsage = StreamUsageEnum::kAnalysis;
    transportOptions.videoStreamID.SetValue(1);
    transportOptions.audioStreamID.SetValue(2);
    transportOptions.TLSEndpointID              = 1;
    transportOptions.url                        = Span(url.data(), url.size());
    transportOptions.triggerOptions.triggerType = TransportTriggerTypeEnum::kCommand;
    transportOptions.triggerOptions.maxPreRollLen.SetValue(1000);
    transportOptions.containerOptions.containerType = ContainerFormatEnum::kCmaf;
    transportOptions.containerOptions.CMAFContainerOptions.SetValue(cmafContainerOptions);
    transportOptions.expiryTime.ClearValue();

    TestPushAVStreamTransportDelegateImpl mockDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);

    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    mServer.SetDelegate(&mockDelegate);
    mServer.SetTLSClientManagementDelegate(&tlsClientManagementDelegate);

    ConcreteCommandPath allocatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType allocateData;
    allocateData.transportOptions = transportOptions;
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, allocatePath, allocateData), std::nullopt);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), static_cast<size_t>(1));
    const uint16_t connectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;

    ConcreteCommandPath deallocatePath{ 1, Clusters::PushAvStreamTransport::Id, Commands::DeallocatePushTransport::Id };
    Commands::DeallocatePushTransport::DecodableType deallocateData;
    deallocateData.connectionID = connectionID;
    EXPECT_EQ(mServer.GetLogic().HandleDeallocatePushTransport(commandHandler, deallocatePath, deallocateData), std::nullopt);
    ASSERT_TRUE(mServer.GetLogic().mCurrentConnections.empty());

    // Without a supplied CMAFSessionNumber, unknown/removed connections still return NotFound.
    EXPECT_EQ(mServer.NotifyTransportStarted(connectionID, TransportTriggerTypeEnum::kCommand, NullOptional), Status::NotFound);
    EXPECT_EQ(mServer.NotifyTransportStopped(connectionID, TransportTriggerTypeEnum::kCommand), Status::NotFound);

    // When a stop notification queued before synchronous deallocation runs afterward with its recorded CMAFSessionNumber,
    // PushTransportEnd is still logged with that session number.
    EXPECT_EQ(
        mServer.NotifyTransportStopped(connectionID, TransportTriggerTypeEnum::kCommand, MakeOptional(static_cast<uint64_t>(3))),
        Status::Success);
    {
        EventHeader header;
        Events::PushTransportEnd::DecodableType endEvent;
        ASSERT_EQ(ReadLatestLoggedInfoEvent(header, endEvent), CHIP_NO_ERROR);
        EXPECT_EQ(endEvent.connectionID, connectionID);
        ASSERT_TRUE(endEvent.containerType.HasValue());
        EXPECT_EQ(endEvent.containerType.Value(), ContainerFormatEnum::kCmaf);
        ASSERT_TRUE(endEvent.CMAFSessionNumber.HasValue());
        EXPECT_EQ(endEvent.CMAFSessionNumber.Value(), 3u);
    }

    // A Command start notification queued before deallocation still requires ActivationReason.
    EXPECT_EQ(mServer.NotifyTransportStarted(connectionID, TransportTriggerTypeEnum::kCommand, NullOptional,
                                             MakeOptional(static_cast<uint64_t>(3))),
              Status::ConstraintError);

    // A start notification queued before the deallocation also runs afterward with its recorded CMAFSessionNumber.
    EXPECT_EQ(mServer.NotifyTransportStarted(connectionID, TransportTriggerTypeEnum::kCommand,
                                             MakeOptional(TriggerActivationReasonEnum::kUserInitiated),
                                             MakeOptional(static_cast<uint64_t>(3))),
              Status::Success);
    {
        EventHeader header;
        Events::PushTransportBegin::DecodableType beginEvent;
        ASSERT_EQ(ReadLatestLoggedInfoEvent(header, beginEvent), CHIP_NO_ERROR);
        EXPECT_EQ(beginEvent.connectionID, connectionID);
        EXPECT_EQ(beginEvent.triggerType, TransportTriggerTypeEnum::kCommand);
        ASSERT_TRUE(beginEvent.activationReason.HasValue());
        EXPECT_EQ(beginEvent.activationReason.Value(), TriggerActivationReasonEnum::kUserInitiated);
        ASSERT_TRUE(beginEvent.containerType.HasValue());
        EXPECT_EQ(beginEvent.containerType.Value(), ContainerFormatEnum::kCmaf);
        ASSERT_TRUE(beginEvent.CMAFSessionNumber.HasValue());
        EXPECT_EQ(beginEvent.CMAFSessionNumber.Value(), 3u);
    }
}

namespace {

class RecordingPersistenceDelegate : public TestPushAVStreamTransportDelegateImpl
{
public:
    void SetPushAvStreamTransportServer(PushAvStreamTransportServer * server) override { mServer = server; }

    CHIP_ERROR PersistentAttributesLoadedCallback() override
    {
        mLoadedCallbackCount++;
        if (mServer != nullptr)
        {
            mLoadedConnectionIds.clear();
            for (const auto & connection : mServer->GetLogic().mCurrentConnections)
            {
                mLoadedConnectionIds.push_back(connection.connectionID);
            }
        }
        return CHIP_NO_ERROR;
    }

    PushAvStreamTransportServer * mServer = nullptr;
    size_t mLoadedCallbackCount           = 0;
    std::vector<uint16_t> mLoadedConnectionIds;
};

} // namespace

TEST_F(TestPushAVStreamTransportServerLogic, TestStartupNotifiesDelegateWhenSetBeforeStartup)
{
    TestPushAVStreamTransportDelegateImpl setupDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    mServer.SetDelegate(&setupDelegate);
    mServer.SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    ASSERT_SUCCESS(mServer.Startup(mClusterTester.GetServerClusterContext()));

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(mFabricIndex);
    ConcreteCommandPath commandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = MakeContinuousTransportOptions(1);
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, commandPath, commandData), std::nullopt);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), 1u);
    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    PushAvStreamTransportServer restartedServer(1, BitFlags<Feature>(1), mFabricHelper.GetFabricTable());
    RecordingPersistenceDelegate delegate;
    restartedServer.SetDelegate(&delegate);
    EXPECT_EQ(delegate.mServer, &restartedServer);
    EXPECT_EQ(delegate.mLoadedCallbackCount, 0u);

    ASSERT_SUCCESS(restartedServer.Startup(mClusterTester.GetServerClusterContext()));
    auto shutdownRestarted = ScopeExit([&]() { restartedServer.Shutdown(ClusterShutdownType::kClusterShutdown); });
    EXPECT_EQ(delegate.mLoadedCallbackCount, 1u);
    ASSERT_EQ(delegate.mLoadedConnectionIds.size(), 1u);
    EXPECT_EQ(delegate.mLoadedConnectionIds[0], allocatedConnectionID);

    restartedServer.SetDelegate(&delegate);
    EXPECT_EQ(delegate.mLoadedCallbackCount, 1u);
}

TEST_F(TestPushAVStreamTransportServerLogic, TestSetDelegateAfterStartupNotifiesDelegateWithLoadedConnections)
{
    TestPushAVStreamTransportDelegateImpl setupDelegate;
    TestTLSClientManagementDelegate tlsClientManagementDelegate;
    mServer.SetDelegate(&setupDelegate);
    mServer.SetTLSClientManagementDelegate(&tlsClientManagementDelegate);
    ASSERT_SUCCESS(mServer.Startup(mClusterTester.GetServerClusterContext()));

    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(mFabricIndex);
    ConcreteCommandPath commandPath{ 1, Clusters::PushAvStreamTransport::Id, Commands::AllocatePushTransport::Id };
    Commands::AllocatePushTransport::DecodableType commandData;
    commandData.transportOptions = MakeContinuousTransportOptions(1);
    EXPECT_EQ(mServer.GetLogic().HandleAllocatePushTransport(commandHandler, commandPath, commandData), std::nullopt);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), 1u);
    uint16_t allocatedConnectionID = mServer.GetLogic().mCurrentConnections[0].connectionID;
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    PushAvStreamTransportServer restartedServer(1, BitFlags<Feature>(1), mFabricHelper.GetFabricTable());
    ASSERT_SUCCESS(restartedServer.Startup(mClusterTester.GetServerClusterContext()));
    auto shutdownRestarted = ScopeExit([&]() { restartedServer.Shutdown(ClusterShutdownType::kClusterShutdown); });
    ASSERT_EQ(restartedServer.GetLogic().mCurrentConnections.size(), 1u);

    RecordingPersistenceDelegate delegate;
    restartedServer.SetDelegate(&delegate);
    EXPECT_EQ(delegate.mServer, &restartedServer);
    EXPECT_EQ(delegate.mLoadedCallbackCount, 1u);
    ASSERT_EQ(delegate.mLoadedConnectionIds.size(), 1u);
    EXPECT_EQ(delegate.mLoadedConnectionIds[0], allocatedConnectionID);

    restartedServer.SetDelegate(&delegate);
    EXPECT_EQ(delegate.mLoadedCallbackCount, 1u);
}

TEST_F(TestPushAVStreamTransportServerLogic, TestSetTLSDelegateAfterStartupRaisesLowReferenceCounts)
{
    TestPushAVStreamTransportDelegateImpl setupDelegate;
    TestTLSClientManagementDelegateReportingCounts setupTlsDelegate;
    mServer.SetDelegate(&setupDelegate);
    mServer.SetTLSClientManagementDelegate(&setupTlsDelegate);
    ASSERT_SUCCESS(mServer.Startup(mClusterTester.GetServerClusterContext()));

    AllocateTransportUsingTLSEndpoint(mServer, 1);
    AllocateTransportUsingTLSEndpoint(mServer, 1);
    AllocateTransportUsingTLSEndpoint(mServer, 2);
    ASSERT_EQ(mServer.GetLogic().mCurrentConnections.size(), 3u);
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    PushAvStreamTransportServer restartedServer(1, BitFlags<Feature>(1), mFabricHelper.GetFabricTable());
    ASSERT_SUCCESS(restartedServer.Startup(mClusterTester.GetServerClusterContext()));
    auto shutdownRestarted = ScopeExit([&]() { restartedServer.Shutdown(ClusterShutdownType::kClusterShutdown); });
    ASSERT_EQ(restartedServer.GetLogic().mCurrentConnections.size(), 3u);

    TestTLSClientManagementDelegateReportingCounts restartedTlsDelegate;
    restartedTlsDelegate.referenceCounts[1] = 1;
    restartedTlsDelegate.referenceCounts[2] = 0;

    restartedServer.SetTLSClientManagementDelegate(&restartedTlsDelegate);
    EXPECT_EQ(restartedTlsDelegate.referenceCounts[1], 2);
    EXPECT_EQ(restartedTlsDelegate.referenceCounts[2], 1);
}

} // namespace PushAvStreamTransport
} // namespace Clusters
} // namespace app
} // namespace chip
