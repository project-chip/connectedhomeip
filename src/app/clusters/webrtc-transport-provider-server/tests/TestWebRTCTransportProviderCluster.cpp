/*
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
#include <pw_unit_test/framework.h>

#include <app/CommandHandler.h>
#include <app/clusters/webrtc-transport-provider-server/WebRTCTransportProviderCluster.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/FabricTestFixture.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/WebRTCTransportProvider/Attributes.h>
#include <clusters/WebRTCTransportProvider/Commands.h>
#include <clusters/WebRTCTransportProvider/Enums.h>
#include <clusters/WebRTCTransportProvider/Metadata.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <protocols/interaction_model/StatusCode.h>

#include <type_traits>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::WebRTCTransportProvider;
using namespace chip::Testing;

using chip::app::ClusterShutdownType;

using ICEServerDecodableStruct = Clusters::Globals::Structs::ICEServerStruct::DecodableType;
using WebRTCSessionStruct      = Clusters::Globals::Structs::WebRTCSessionStruct::Type;
using ICECandidateStruct       = Clusters::Globals::Structs::ICECandidateStruct::Type;
using StreamUsageEnum          = Clusters::Globals::StreamUsageEnum;
using WebRTCEndReasonEnum      = Clusters::Globals::WebRTCEndReasonEnum;

static constexpr EndpointId kTestEndpointId = 1;

// Mock delegate for testing WebRTCTransportProvider
class MockWebRTCTransportProviderDelegate : public Delegate
{
public:
    MockWebRTCTransportProviderDelegate() = default;

    bool populateStreamListsFromTempBuffers = false;
    bool overwriteStreamListsOnProvideOffer = true;
    std::vector<uint16_t> nextVideoStreams;
    std::vector<uint16_t> nextAudioStreams;
    std::unique_ptr<std::vector<uint16_t>> tempVideoBuffer;
    std::unique_ptr<std::vector<uint16_t>> tempAudioBuffer;

    void ReleaseTempBuffers()
    {
        tempVideoBuffer.reset();
        tempAudioBuffer.reset();
    }

    CHIP_ERROR HandleSolicitOffer(const OfferRequestArgs & args, WebRTCSessionStruct & outSession, bool & outDeferredOffer) override
    {
        outSession.id             = args.sessionId;
        outSession.peerNodeID     = args.peerNodeId;
        outSession.peerEndpointID = args.originatingEndpointId;
        outSession.streamUsage    = args.streamUsage;
        outSession.SetFabricIndex(args.fabricIndex);
        if (populateStreamListsFromTempBuffers)
        {
            tempVideoBuffer = std::make_unique<std::vector<uint16_t>>(nextVideoStreams);
            tempAudioBuffer = std::make_unique<std::vector<uint16_t>>(nextAudioStreams);
            if (!tempVideoBuffer->empty())
            {
                outSession.videoStreams.SetValue(DataModel::List<const uint16_t>(tempVideoBuffer->data(), tempVideoBuffer->size()));
            }
            if (!tempAudioBuffer->empty())
            {
                outSession.audioStreams.SetValue(DataModel::List<const uint16_t>(tempAudioBuffer->data(), tempAudioBuffer->size()));
            }
        }
        return CHIP_NO_ERROR;
    }

    // The stream lists of the last ProvideOffer passed to the delegate.
    Optional<std::vector<uint16_t>> lastOfferVideoStreams;
    Optional<std::vector<uint16_t>> lastOfferAudioStreams;

    CHIP_ERROR HandleProvideOffer(const ProvideOfferRequestArgs & args, WebRTCSessionStruct & outSession) override
    {
        lastOfferVideoStreams     = args.videoStreams;
        lastOfferAudioStreams     = args.audioStreams;
        outSession.id             = args.sessionId;
        outSession.peerNodeID     = args.peerNodeId;
        outSession.peerEndpointID = args.originatingEndpointId;
        outSession.streamUsage    = args.streamUsage;
        outSession.SetFabricIndex(args.fabricIndex);
        if (populateStreamListsFromTempBuffers && overwriteStreamListsOnProvideOffer)
        {
            tempVideoBuffer = std::make_unique<std::vector<uint16_t>>(nextVideoStreams);
            tempAudioBuffer = std::make_unique<std::vector<uint16_t>>(nextAudioStreams);
            if (!tempVideoBuffer->empty())
            {
                outSession.videoStreams.SetValue(DataModel::List<const uint16_t>(tempVideoBuffer->data(), tempVideoBuffer->size()));
            }
            else
            {
                outSession.videoStreams.ClearValue();
            }
            if (!tempAudioBuffer->empty())
            {
                outSession.audioStreams.SetValue(DataModel::List<const uint16_t>(tempAudioBuffer->data(), tempAudioBuffer->size()));
            }
            else
            {
                outSession.audioStreams.ClearValue();
            }
        }
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR HandleProvideAnswer(uint16_t sessionId, const std::string & sdpAnswer) override { return CHIP_NO_ERROR; }

    CHIP_ERROR HandleProvideICECandidates(uint16_t sessionId, const std::vector<ICECandidateStruct> & candidates) override
    {
        return CHIP_NO_ERROR;
    }

    std::vector<uint16_t> endedSessionIds;

    CHIP_ERROR HandleEndSession(uint16_t sessionId, WebRTCEndReasonEnum reasonCode) override
    {
        endedSessionIds.push_back(sessionId);
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR ValidateStreamUsage(StreamUsageEnum streamUsage, Optional<std::vector<uint16_t>> & videoStreams,
                                   Optional<std::vector<uint16_t>> & audioStreams) override
    {
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR ValidateVideoStreamID(uint16_t videoStreamId) override { return CHIP_NO_ERROR; }

    CHIP_ERROR ValidateAudioStreamID(uint16_t audioStreamId) override { return CHIP_NO_ERROR; }

    CHIP_ERROR ValidateVideoStreams(const std::vector<uint16_t> & videoStreams) override { return CHIP_NO_ERROR; }

    CHIP_ERROR ValidateAudioStreams(const std::vector<uint16_t> & audioStreams) override { return CHIP_NO_ERROR; }

    CHIP_ERROR IsStreamUsageSupported(Globals::StreamUsageEnum streamUsage) override { return CHIP_NO_ERROR; }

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

    bool HasAllocatedVideoStreams() override { return true; }

    bool HasAllocatedAudioStreams() override { return true; }

    CHIP_ERROR ValidateSFrameConfig(uint16_t cipherSuite, size_t baseKeyLength) override { return CHIP_NO_ERROR; }

    CHIP_ERROR IsUTCTimeNull(bool & isNull) override
    {
        isNull = false;
        return CHIP_NO_ERROR;
    }
};

// initialize memory as ReadOnlyBufferBuilder may allocate
struct TestWebRTCTransportProviderCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }
};

TEST_F(TestWebRTCTransportProviderCluster, TestAttributes)
{
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);

    ASSERT_TRUE(IsAttributesListEqualTo(server, { WebRTCTransportProvider::Attributes::CurrentSessions::kMetadataEntry }));
}

TEST_F(TestWebRTCTransportProviderCluster, TestCommands)
{
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);

    ASSERT_TRUE(IsAcceptedCommandsListEqualTo(server,
                                              {
                                                  WebRTCTransportProvider::Commands::SolicitOffer::kMetadataEntry,
                                                  WebRTCTransportProvider::Commands::ProvideOffer::kMetadataEntry,
                                                  WebRTCTransportProvider::Commands::ProvideAnswer::kMetadataEntry,
                                                  WebRTCTransportProvider::Commands::ProvideICECandidates::kMetadataEntry,
                                                  WebRTCTransportProvider::Commands::EndSession::kMetadataEntry,
                                              }));
}

TEST_F(TestWebRTCTransportProviderCluster, TestCurrentSessionsAttribute)
{
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);

    // Initially, no sessions should exist
    auto sessions = server.GetCurrentSessions();
    EXPECT_TRUE(sessions.empty());
}

TEST_F(TestWebRTCTransportProviderCluster, TestSessionManagement)
{
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);

    // Verify initial state
    auto sessions = server.GetCurrentSessions();
    EXPECT_TRUE(sessions.empty());

    // Test that RemoveSession on non-existent session is safe
    server.RemoveSession(999);
    sessions = server.GetCurrentSessions();
    EXPECT_TRUE(sessions.empty());
}

TEST_F(TestWebRTCTransportProviderCluster, TestReadCurrentSessionsAttribute)
{
    TestServerClusterContext context;
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    // Test reading empty sessions
    WebRTCTransportProvider::Attributes::CurrentSessions::TypeInfo::DecodableType sessions;
    auto status = tester.ReadAttribute(WebRTCTransportProvider::Attributes::CurrentSessions::Id, sessions);
    EXPECT_TRUE(status.IsSuccess());

    auto iter = sessions.begin();
    EXPECT_FALSE(iter.Next()); // Should be empty

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestWebRTCTransportProviderCluster, TestReadClusterRevisionAttribute)
{
    TestServerClusterContext context;
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    // Test reading cluster revision
    Globals::Attributes::ClusterRevision::TypeInfo::DecodableType clusterRevision = 0;
    auto status = tester.ReadAttribute(Globals::Attributes::ClusterRevision::Id, clusterRevision);
    EXPECT_TRUE(status.IsSuccess());
    EXPECT_EQ(clusterRevision, WebRTCTransportProvider::kRevision);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestWebRTCTransportProviderCluster, TestReadUnsupportedAttribute)
{
    TestServerClusterContext context;
    MockWebRTCTransportProviderDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    // Test reading unsupported attribute
    uint32_t dummyValue;
    auto status = tester.ReadAttribute(0xFFFF /* Invalid attribute ID */, dummyValue);
    EXPECT_FALSE(status.IsSuccess());
    EXPECT_EQ(status.GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::UnsupportedAttribute);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Removing a fabric ends only that fabric's sessions; other fabrics' sessions survive.
TEST_F(TestWebRTCTransportProviderCluster, TestFabricRemovedTearsDownSessions)
{
    TestServerClusterContext context;
    FabricTestFixture fabricHelper{ &context.StorageDelegate() };

    FabricIndex fabric1 = kTestFabricIndex;
    ASSERT_EQ(fabricHelper.SetUpTestFabric(fabric1), CHIP_NO_ERROR);
    FabricIndex fabric2 = static_cast<FabricIndex>(kTestFabricIndex + 1);
    ASSERT_EQ(fabricHelper.AddAdditionalTestFabric(fabric2), CHIP_NO_ERROR);

    MockWebRTCTransportProviderDelegate mockDelegate;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricHelper.GetFabricTable());
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    Commands::SolicitOffer::Type solicitRequest;
    solicitRequest.streamUsage   = StreamUsageEnum::kLiveView;
    solicitRequest.videoStreamID = Optional<DataModel::Nullable<uint16_t>>(1);

    tester.SetFabricIndex(fabric1);
    auto result = tester.Invoke(Commands::SolicitOffer::Id, solicitRequest);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_EQ(server.GetCurrentSessions().size(), 1u);
    uint16_t session1 = server.GetCurrentSessions()[0].id;

    tester.SetFabricIndex(fabric2);
    auto result2 = tester.Invoke(Commands::SolicitOffer::Id, solicitRequest);
    ASSERT_TRUE(result2.IsSuccess());
    ASSERT_EQ(server.GetCurrentSessions().size(), 2u);
    uint16_t session2 = server.GetCurrentSessions()[1].id;

    // Removing fabric1 fires OnFabricRemoved: fabric1's session ends, fabric2's remains.
    EXPECT_EQ(fabricHelper.GetFabricTable().Delete(fabric1), CHIP_NO_ERROR);

    ASSERT_EQ(mockDelegate.endedSessionIds.size(), 1u);
    EXPECT_EQ(mockDelegate.endedSessionIds[0], session1);

    ASSERT_EQ(server.GetCurrentSessions().size(), 1u);
    EXPECT_EQ(server.GetCurrentSessions()[0].id, session2);
    EXPECT_EQ(server.GetCurrentSessions()[0].GetFabricIndex(), fabric2);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
    ASSERT_EQ(fabricHelper.TearDownTestFabric(fabric2), CHIP_NO_ERROR);
}

TEST_F(TestWebRTCTransportProviderCluster, TestCurrentSessionsOwnsStreamLists)
{
    TestServerClusterContext context;
    MockWebRTCTransportProviderDelegate mockDelegate;
    mockDelegate.populateStreamListsFromTempBuffers = true;

    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_SUCCESS(server.Startup(context.Get()));

    ClusterTester tester(server);

    mockDelegate.nextVideoStreams = { 10, 20 };
    mockDelegate.nextAudioStreams = { 30, 40 };

    Commands::SolicitOffer::Type solicitRequest;
    solicitRequest.streamUsage   = StreamUsageEnum::kLiveView;
    solicitRequest.videoStreamID = Optional<DataModel::Nullable<uint16_t>>(10);
    ASSERT_TRUE(tester.Invoke(Commands::SolicitOffer::Id, solicitRequest).IsSuccess());
    mockDelegate.ReleaseTempBuffers();

    mockDelegate.nextVideoStreams = { 50 };
    mockDelegate.nextAudioStreams = { 60, 70 };

    Commands::ProvideOffer::Type provideRequest;
    provideRequest.webRTCSessionID.SetNull();
    provideRequest.sdp           = "v=0"_span;
    provideRequest.streamUsage   = StreamUsageEnum::kLiveView;
    provideRequest.videoStreamID = Optional<DataModel::Nullable<uint16_t>>(50);
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, provideRequest).IsSuccess());
    mockDelegate.ReleaseTempBuffers();

    // Read CurrentSessions via attribute encoding after delegate temporary buffers are freed.
    WebRTCTransportProvider::Attributes::CurrentSessions::TypeInfo::DecodableType decodedSessions;
    ASSERT_TRUE(tester.ReadAttribute(WebRTCTransportProvider::Attributes::CurrentSessions::Id, decodedSessions).IsSuccess());

    auto decodeList = [](const DataModel::DecodableList<uint16_t> & list) {
        std::vector<uint16_t> values;
        auto iter = list.begin();
        while (iter.Next())
        {
            values.push_back(iter.GetValue());
        }
        EXPECT_SUCCESS(iter.GetStatus());
        return values;
    };

    std::vector<std::vector<uint16_t>> readVideos;
    std::vector<std::vector<uint16_t>> readAudios;
    auto iter = decodedSessions.begin();
    while (iter.Next())
    {
        const auto & session = iter.GetValue();
        ASSERT_TRUE(session.videoStreams.HasValue());
        ASSERT_TRUE(session.audioStreams.HasValue());
        readVideos.push_back(decodeList(session.videoStreams.Value()));
        readAudios.push_back(decodeList(session.audioStreams.Value()));
    }
    ASSERT_SUCCESS(iter.GetStatus());

    ASSERT_EQ(readVideos.size(), 2u);
    EXPECT_EQ(readVideos[0], (std::vector<uint16_t>{ 10, 20 }));
    EXPECT_EQ(readAudios[0], (std::vector<uint16_t>{ 30, 40 }));
    EXPECT_EQ(readVideos[1], (std::vector<uint16_t>{ 50 }));
    EXPECT_EQ(readAudios[1], (std::vector<uint16_t>{ 60, 70 }));

    // GetCurrentSessions() returns owned copies that stay valid after RemoveSession().
    auto snapshot = server.GetCurrentSessions();
    ASSERT_EQ(snapshot.size(), 2u);
    server.RemoveSession(snapshot[0].id);

    ASSERT_TRUE(snapshot[0].videoStreams.HasValue());
    ASSERT_TRUE(snapshot[0].audioStreams.HasValue());
    EXPECT_EQ(std::vector<uint16_t>(snapshot[0].videoStreams.Value().begin(), snapshot[0].videoStreams.Value().end()),
              (std::vector<uint16_t>{ 10, 20 }));
    EXPECT_EQ(std::vector<uint16_t>(snapshot[0].audioStreams.Value().begin(), snapshot[0].audioStreams.Value().end()),
              (std::vector<uint16_t>{ 30, 40 }));

    // Remaining session in the cluster stays valid after erase shifts elements.
    auto remaining = server.GetCurrentSessions();
    ASSERT_EQ(remaining.size(), 1u);
    ASSERT_TRUE(remaining[0].videoStreams.HasValue());
    EXPECT_EQ(std::vector<uint16_t>(remaining[0].videoStreams.Value().begin(), remaining[0].videoStreams.Value().end()),
              (std::vector<uint16_t>{ 50 }));

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestWebRTCTransportProviderCluster, TestReOfferPreservesAndUpdatesOwnedStreamLists)
{
    TestServerClusterContext context;
    MockWebRTCTransportProviderDelegate mockDelegate;
    mockDelegate.populateStreamListsFromTempBuffers = true;

    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_SUCCESS(server.Startup(context.Get()));

    ClusterTester tester(server);

    mockDelegate.nextVideoStreams = { 1, 2 };
    mockDelegate.nextAudioStreams = { 3 };

    Commands::ProvideOffer::Type provideRequest;
    provideRequest.webRTCSessionID.SetNull();
    provideRequest.sdp           = "v=0"_span;
    provideRequest.streamUsage   = StreamUsageEnum::kLiveView;
    provideRequest.videoStreamID = Optional<DataModel::Nullable<uint16_t>>(1);
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, provideRequest).IsSuccess());
    mockDelegate.ReleaseTempBuffers();

    ASSERT_EQ(server.GetCurrentSessions().size(), 1u);
    const uint16_t sessionId = server.GetCurrentSessions()[0].id;

    // Re-offer leaving outSession stream lists untouched exercises self-aliasing in UpsertSession.
    mockDelegate.overwriteStreamListsOnProvideOffer = false;
    provideRequest.webRTCSessionID.SetNonNull(sessionId);
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, provideRequest).IsSuccess());

    auto afterPreserve = server.GetCurrentSessions();
    ASSERT_EQ(afterPreserve.size(), 1u);
    ASSERT_TRUE(afterPreserve[0].videoStreams.HasValue());
    ASSERT_TRUE(afterPreserve[0].audioStreams.HasValue());
    EXPECT_EQ(std::vector<uint16_t>(afterPreserve[0].videoStreams.Value().begin(), afterPreserve[0].videoStreams.Value().end()),
              (std::vector<uint16_t>{ 1, 2 }));
    EXPECT_EQ(std::vector<uint16_t>(afterPreserve[0].audioStreams.Value().begin(), afterPreserve[0].audioStreams.Value().end()),
              (std::vector<uint16_t>{ 3 }));

    // Re-offer replacing stream lists updates owned storage cleanly.
    mockDelegate.overwriteStreamListsOnProvideOffer = true;
    mockDelegate.nextVideoStreams                   = { 8, 9 };
    mockDelegate.nextAudioStreams                   = {};
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, provideRequest).IsSuccess());
    mockDelegate.ReleaseTempBuffers();

    auto afterUpdate = server.GetCurrentSessions();
    ASSERT_EQ(afterUpdate.size(), 1u);
    ASSERT_TRUE(afterUpdate[0].videoStreams.HasValue());
    EXPECT_EQ(std::vector<uint16_t>(afterUpdate[0].videoStreams.Value().begin(), afterUpdate[0].videoStreams.Value().end()),
              (std::vector<uint16_t>{ 8, 9 }));
    EXPECT_FALSE(afterUpdate[0].audioStreams.HasValue());

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// A re-offer passes the delegate the streams it names through the VideoStreams/AudioStreams lists, as it does for the
// deprecated fields, and the session's current streams for a stream type it does not name. A delegate that received no streams
// would stop using, and stop counting a reference on, streams the session still uses.
TEST_F(TestWebRTCTransportProviderCluster, TestReOfferPassesStreamsToDelegate)
{
    TestServerClusterContext context;
    MockWebRTCTransportProviderDelegate mockDelegate;
    mockDelegate.populateStreamListsFromTempBuffers = true;

    FabricTable fabricTable;
    WebRTCTransportProviderCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_SUCCESS(server.Startup(context.Get()));

    ClusterTester tester(server);

    const uint16_t videoStream = 1;
    const uint16_t newVideo    = 2;
    const uint16_t audioStream = 3;

    mockDelegate.nextVideoStreams = { videoStream };
    mockDelegate.nextAudioStreams = { audioStream };
    Commands::ProvideOffer::Type offer;
    offer.webRTCSessionID.SetNull();
    offer.sdp         = "v=0"_span;
    offer.streamUsage = StreamUsageEnum::kLiveView;
    offer.videoStreams.SetValue(DataModel::List<const uint16_t>(&videoStream, 1));
    offer.audioStreams.SetValue(DataModel::List<const uint16_t>(&audioStream, 1));
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, offer).IsSuccess());
    ASSERT_EQ(server.GetCurrentSessions().size(), 1u);
    const uint16_t sessionId = server.GetCurrentSessions()[0].id;

    // A re-offer naming only new video streams passes them, and keeps the session's audio streams.
    mockDelegate.nextVideoStreams = { newVideo };
    Commands::ProvideOffer::Type reOffer;
    reOffer.webRTCSessionID.SetNonNull(sessionId);
    reOffer.sdp         = "v=0"_span;
    reOffer.streamUsage = StreamUsageEnum::kLiveView;
    reOffer.videoStreams.SetValue(DataModel::List<const uint16_t>(&newVideo, 1));
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, reOffer).IsSuccess());
    ASSERT_TRUE(mockDelegate.lastOfferVideoStreams.HasValue());
    ASSERT_TRUE(mockDelegate.lastOfferAudioStreams.HasValue());
    EXPECT_EQ(mockDelegate.lastOfferVideoStreams.Value(), (std::vector<uint16_t>{ newVideo }));
    EXPECT_EQ(mockDelegate.lastOfferAudioStreams.Value(), (std::vector<uint16_t>{ audioStream }));

    // A re-offer naming only audio streams passes them, and keeps the session's video streams.
    reOffer.videoStreams.ClearValue();
    reOffer.audioStreams.SetValue(DataModel::List<const uint16_t>(&audioStream, 1));
    ASSERT_TRUE(tester.Invoke(Commands::ProvideOffer::Id, reOffer).IsSuccess());
    ASSERT_TRUE(mockDelegate.lastOfferVideoStreams.HasValue());
    ASSERT_TRUE(mockDelegate.lastOfferAudioStreams.HasValue());
    EXPECT_EQ(mockDelegate.lastOfferVideoStreams.Value(), (std::vector<uint16_t>{ newVideo }));
    EXPECT_EQ(mockDelegate.lastOfferAudioStreams.Value(), (std::vector<uint16_t>{ audioStream }));

    mockDelegate.ReleaseTempBuffers();
    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestWebRTCTransportProviderCluster, TestWebRTCSessionStorageMoveOps)
{
    static_assert(std::is_nothrow_move_constructible_v<WebRTCSessionStorage>);
    static_assert(std::is_nothrow_move_assignable_v<WebRTCSessionStorage>);

    const uint16_t videoIds[] = { 10, 20 };
    const uint16_t audioIds[] = { 30 };

    WebRTCSessionStruct raw;
    raw.id          = 42;
    raw.streamUsage = StreamUsageEnum::kLiveView;
    raw.videoStreams.SetValue(DataModel::List<const uint16_t>(videoIds, 2));
    raw.audioStreams.SetValue(DataModel::List<const uint16_t>(audioIds, 1));

    WebRTCSessionStorage original(raw);
    ASSERT_TRUE(original.videoStreams.HasValue());
    ASSERT_TRUE(original.audioStreams.HasValue());
    const uint16_t * const originalVideoData = original.videoStreams.Value().data();
    const uint16_t * const originalAudioData = original.audioStreams.Value().data();

    WebRTCSessionStorage moveConstructed(std::move(original));
    EXPECT_FALSE(original.videoStreams.HasValue()); // NOLINT(bugprone-use-after-move)
    EXPECT_FALSE(original.audioStreams.HasValue()); // NOLINT(bugprone-use-after-move)
    ASSERT_TRUE(moveConstructed.videoStreams.HasValue());
    ASSERT_TRUE(moveConstructed.audioStreams.HasValue());
    EXPECT_EQ(moveConstructed.id, 42u);
    EXPECT_EQ(moveConstructed.videoStreams.Value().data(), originalVideoData);
    EXPECT_EQ(moveConstructed.audioStreams.Value().data(), originalAudioData);
    EXPECT_EQ(std::vector<uint16_t>(moveConstructed.videoStreams.Value().begin(), moveConstructed.videoStreams.Value().end()),
              (std::vector<uint16_t>{ 10, 20 }));
    EXPECT_EQ(std::vector<uint16_t>(moveConstructed.audioStreams.Value().begin(), moveConstructed.audioStreams.Value().end()),
              (std::vector<uint16_t>{ 30 }));

    WebRTCSessionStruct otherRaw;
    otherRaw.id = 99;
    WebRTCSessionStorage moveAssigned(otherRaw);
    moveAssigned = std::move(moveConstructed);
    EXPECT_FALSE(moveConstructed.videoStreams.HasValue()); // NOLINT(bugprone-use-after-move)
    EXPECT_FALSE(moveConstructed.audioStreams.HasValue()); // NOLINT(bugprone-use-after-move)
    ASSERT_TRUE(moveAssigned.videoStreams.HasValue());
    ASSERT_TRUE(moveAssigned.audioStreams.HasValue());
    EXPECT_EQ(moveAssigned.id, 42u);
    EXPECT_EQ(moveAssigned.videoStreams.Value().data(), originalVideoData);
    EXPECT_EQ(moveAssigned.audioStreams.Value().data(), originalAudioData);
    EXPECT_EQ(moveAssigned.videoStreams.Value().size(), 2u);
    EXPECT_EQ(moveAssigned.audioStreams.Value().size(), 1u);
    EXPECT_EQ(std::vector<uint16_t>(moveAssigned.videoStreams.Value().begin(), moveAssigned.videoStreams.Value().end()),
              (std::vector<uint16_t>{ 10, 20 }));
    EXPECT_EQ(std::vector<uint16_t>(moveAssigned.audioStreams.Value().begin(), moveAssigned.audioStreams.Value().end()),
              (std::vector<uint16_t>{ 30 }));

    // Self-move assignment via alias must leave storage intact.
    WebRTCSessionStorage & selfAlias = moveAssigned;
    moveAssigned                     = std::move(selfAlias);
    ASSERT_TRUE(moveAssigned.videoStreams.HasValue());
    ASSERT_TRUE(moveAssigned.audioStreams.HasValue());
    EXPECT_EQ(moveAssigned.id, 42u);
    EXPECT_EQ(moveAssigned.videoStreams.Value().data(), originalVideoData);
    EXPECT_EQ(moveAssigned.audioStreams.Value().data(), originalAudioData);
    EXPECT_EQ(moveAssigned.videoStreams.Value().size(), 2u);
    EXPECT_EQ(moveAssigned.audioStreams.Value().size(), 1u);

    // Move-assigning a session without stream lists over a populated one clears the lists.
    WebRTCSessionStruct emptyRaw;
    emptyRaw.id = 77;
    WebRTCSessionStorage emptySession(emptyRaw);
    moveAssigned = std::move(emptySession);
    EXPECT_EQ(moveAssigned.id, 77u);
    EXPECT_FALSE(moveAssigned.videoStreams.HasValue());
    EXPECT_FALSE(moveAssigned.audioStreams.HasValue());
}

} // namespace
