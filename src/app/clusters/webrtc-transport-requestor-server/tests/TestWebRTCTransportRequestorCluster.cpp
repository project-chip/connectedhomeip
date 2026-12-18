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
#include <app/clusters/webrtc-transport-requestor-server/WebRTCTransportRequestorCluster.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <app/data-model-provider/tests/TestConstants.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/testing/AttributeTesting.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/FabricTestFixture.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/WebRTCTransportRequestor/Attributes.h>
#include <clusters/WebRTCTransportRequestor/Commands.h>
#include <clusters/WebRTCTransportRequestor/Enums.h>
#include <clusters/WebRTCTransportRequestor/Metadata.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <protocols/interaction_model/StatusCode.h>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::WebRTCTransportRequestor;
using namespace chip::Testing;

using chip::app::ClusterShutdownType;

using ICEServerDecodableStruct = Clusters::Globals::Structs::ICEServerStruct::DecodableType;
using WebRTCSessionStruct      = Clusters::Globals::Structs::WebRTCSessionStruct::Type;
using ICECandidateStruct       = Clusters::Globals::Structs::ICECandidateStruct::Type;
using StreamUsageEnum          = Clusters::Globals::StreamUsageEnum;
using WebRTCEndReasonEnum      = Clusters::Globals::WebRTCEndReasonEnum;

static constexpr EndpointId kTestEndpointId = 1;

// Minimal mock delegate for testing
class MockWebRTCTransportRequestorDelegate : public Delegate
{
public:
    CHIP_ERROR HandleOffer(const WebRTCSessionStruct & session, const OfferArgs & args) override { return CHIP_NO_ERROR; }

    CHIP_ERROR HandleAnswer(const WebRTCSessionStruct & session, const std::string & sdpAnswer) override { return CHIP_NO_ERROR; }

    CHIP_ERROR HandleICECandidates(const WebRTCSessionStruct & session, const std::vector<ICECandidateStruct> & candidates) override
    {
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR HandleEnd(const WebRTCSessionStruct & session, WebRTCEndReasonEnum reasonCode) override
    {
        endedSessionIds.push_back(session.id);
        return CHIP_NO_ERROR;
    }

    std::vector<uint16_t> endedSessionIds;
};

// initialize memory as ReadOnlyBufferBuilder may allocate
struct TestWebRTCTransportRequestorCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }
};

TEST_F(TestWebRTCTransportRequestorCluster, TestAttributes)
{
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);

    ASSERT_TRUE(IsAttributesListEqualTo(server, { WebRTCTransportRequestor::Attributes::CurrentSessions::kMetadataEntry }));
}

TEST_F(TestWebRTCTransportRequestorCluster, TestCommands)
{
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);

    ASSERT_TRUE(IsAcceptedCommandsListEqualTo(server,
                                              {
                                                  WebRTCTransportRequestor::Commands::Offer::kMetadataEntry,
                                                  WebRTCTransportRequestor::Commands::Answer::kMetadataEntry,
                                                  WebRTCTransportRequestor::Commands::ICECandidates::kMetadataEntry,
                                                  WebRTCTransportRequestor::Commands::End::kMetadataEntry,
                                              }));
}

TEST_F(TestWebRTCTransportRequestorCluster, TestCurrentSessionsAttribute)
{
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);

    // Initially, no sessions should exist
    auto sessions = server.GetCurrentSessions();
    EXPECT_TRUE(sessions.empty());

    // Add a test session
    WebRTCSessionStruct testSession;
    testSession.id          = 1;
    testSession.peerNodeID  = 1;
    testSession.fabricIndex = 1;
    testSession.streamUsage = StreamUsageEnum::kLiveView;

    auto result = server.UpsertSession(testSession);
    EXPECT_EQ(result, WebRTCTransportRequestorCluster::UpsertResultEnum::kInserted);

    // Verify session was added
    sessions = server.GetCurrentSessions();
    EXPECT_EQ(sessions.size(), 1u);
    EXPECT_EQ(sessions[0].id, 1);

    // Update the same session
    testSession.streamUsage = StreamUsageEnum::kRecording;
    result                  = server.UpsertSession(testSession);
    EXPECT_EQ(result, WebRTCTransportRequestorCluster::UpsertResultEnum::kUpdated);

    // Verify session was updated, not duplicated
    sessions = server.GetCurrentSessions();
    EXPECT_EQ(sessions.size(), 1u);
    EXPECT_EQ(sessions[0].streamUsage, StreamUsageEnum::kRecording);

    // Remove the session
    server.RemoveSession(1, testSession.peerNodeID, testSession.fabricIndex);
    sessions = server.GetCurrentSessions();
    EXPECT_TRUE(sessions.empty());
}

TEST_F(TestWebRTCTransportRequestorCluster, TestSessionManagement)
{
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);

    // Test adding multiple sessions
    WebRTCSessionStruct session1;
    session1.id          = 1;
    session1.peerNodeID  = 0x1234ULL;
    session1.fabricIndex = 1;

    WebRTCSessionStruct session2;
    session2.id          = 2;
    session2.peerNodeID  = 0x5678ULL;
    session2.fabricIndex = 1;

    server.UpsertSession(session1);
    server.UpsertSession(session2);

    auto sessions = server.GetCurrentSessions();
    EXPECT_EQ(sessions.size(), 2u);

    // Remove specific session
    server.RemoveSession(1, session1.peerNodeID, session1.fabricIndex);
    sessions = server.GetCurrentSessions();
    EXPECT_EQ(sessions.size(), 1u);
    EXPECT_EQ(sessions[0].id, 2);

    // Remove non-existent session (should be no-op)
    server.RemoveSession(999, 0, 0);
    sessions = server.GetCurrentSessions();
    EXPECT_EQ(sessions.size(), 1u);
}

<<<<<<< HEAD
=======
TEST_F(TestWebRTCTransportRequestorCluster, TestUpsertSessionCopiesStreamLists)
{
    TestServerClusterContext context;
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    constexpr NodeId kPeerNodeId = 0x1234ULL;
    {
        uint16_t videoStreams[] = { 3, 4 };
        uint16_t audioStreams[] = { 5 };

        WebRTCSessionStruct session;
        session.id          = 1;
        session.peerNodeID  = kPeerNodeId;
        session.fabricIndex = 1;
        session.videoStreams.SetValue(DataModel::List<const uint16_t>(videoStreams));
        session.audioStreams.SetValue(DataModel::List<const uint16_t>(audioStreams));
        server.UpsertSession(session);

        // The cluster keeps its own copy, so changing the caller's lists does not change the stored session.
        videoStreams[0] = videoStreams[1] = audioStreams[0] = 0;
    }

    // Adding and removing sessions moves the stored sessions around; the lists must move with them.
    for (uint16_t id = 2; id <= 8; ++id)
    {
        WebRTCSessionStruct other;
        other.id          = id;
        other.peerNodeID  = kPeerNodeId;
        other.fabricIndex = 1;
        server.UpsertSession(other);
    }
    server.RemoveSession(2, kPeerNodeId, 1);

    auto sessions = server.GetCurrentSessions();
    ASSERT_EQ(sessions.size(), 7u);
    ASSERT_EQ(sessions[0].id, 1);
    ASSERT_TRUE(sessions[0].videoStreams.HasValue());
    ASSERT_EQ(sessions[0].videoStreams.Value().size(), 2u);
    EXPECT_EQ(sessions[0].videoStreams.Value()[0], 3);
    EXPECT_EQ(sessions[0].videoStreams.Value()[1], 4);
    ASSERT_TRUE(sessions[0].audioStreams.HasValue());
    ASSERT_EQ(sessions[0].audioStreams.Value().size(), 1u);
    EXPECT_EQ(sessions[0].audioStreams.Value()[0], 5);
    EXPECT_FALSE(sessions[1].videoStreams.HasValue());
    EXPECT_FALSE(sessions[1].audioStreams.HasValue());

    // The lists are also reported in the CurrentSessions attribute.
    ClusterTester tester(server);
    WebRTCTransportRequestor::Attributes::CurrentSessions::TypeInfo::DecodableType readSessions;
    ASSERT_TRUE(tester.ReadAttribute(WebRTCTransportRequestor::Attributes::CurrentSessions::Id, readSessions).IsSuccess());
    auto sessionIter = readSessions.begin();
    ASSERT_TRUE(sessionIter.Next());
    const auto & readSession = sessionIter.GetValue();
    EXPECT_EQ(readSession.id, 1);
    ASSERT_TRUE(readSession.videoStreams.HasValue());
    auto videoIter = readSession.videoStreams.Value().begin();
    ASSERT_TRUE(videoIter.Next());
    EXPECT_EQ(videoIter.GetValue(), 3);
    ASSERT_TRUE(videoIter.Next());
    EXPECT_EQ(videoIter.GetValue(), 4);
    EXPECT_FALSE(videoIter.Next());

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// An offered session for peer 0x1234 on fabric 1, with no streams or metadata set.
WebRTCTransportRequestorCluster::OfferedSession MakeTestOffer(uint16_t sessionId)
{
    WebRTCTransportRequestorCluster::OfferedSession offer;
    offer.sessionId      = sessionId;
    offer.peerNodeId     = 0x1234ULL;
    offer.fabricIndex    = 1;
    offer.peerEndpointId = 2;
    offer.streamUsage    = StreamUsageEnum::kLiveView;
    return offer;
}

TEST_F(TestWebRTCTransportRequestorCluster, TestMakeOfferedSessionFromStreamLists)
{
    const uint16_t videoStreams[] = { 3, 4 };
    const uint16_t audioStreams[] = { 5 };

    auto offer = MakeTestOffer(7);
    offer.requestedVideoStreams.SetValue(DataModel::List<const uint16_t>(videoStreams));
    offer.requestedAudioStreams.SetValue(DataModel::List<const uint16_t>(audioStreams));
    offer.requestedMetadataEnabled.SetValue(true);

    WebRTCSessionStorage session = WebRTCTransportRequestorCluster::MakeOfferedSession(offer);
    EXPECT_EQ(session.id, 7);
    EXPECT_EQ(session.peerNodeID, 0x1234ULL);
    EXPECT_EQ(session.GetFabricIndex(), 1);
    EXPECT_EQ(session.peerEndpointID, 2);
    EXPECT_EQ(session.streamUsage, StreamUsageEnum::kLiveView);
    EXPECT_TRUE(session.metadataEnabled);

    // The lists hold the requested streams, and the deprecated IDs their first entries.
    ASSERT_TRUE(session.videoStreams.HasValue());
    ASSERT_EQ(session.videoStreams.Value().size(), 2u);
    EXPECT_EQ(session.videoStreams.Value()[0], 3);
    EXPECT_EQ(session.videoStreams.Value()[1], 4);
    ASSERT_FALSE(session.videoStreamID.IsNull());
    EXPECT_EQ(session.videoStreamID.Value(), 3);
    ASSERT_TRUE(session.audioStreams.HasValue());
    ASSERT_EQ(session.audioStreams.Value().size(), 1u);
    EXPECT_EQ(session.audioStreams.Value()[0], 5);
    ASSERT_FALSE(session.audioStreamID.IsNull());
    EXPECT_EQ(session.audioStreamID.Value(), 5);
}

TEST_F(TestWebRTCTransportRequestorCluster, TestMakeOfferedSessionFromReportedStreamIDs)
{
    // A request with the deprecated single IDs gets them back in the response; the provider may have chosen the stream.
    auto offer = MakeTestOffer(7);
    offer.reportedVideoStreamID.SetValue(DataModel::MakeNullable(static_cast<uint16_t>(9)));
    offer.reportedAudioStreamID.SetValue(DataModel::NullNullable);

    WebRTCSessionStorage session = WebRTCTransportRequestorCluster::MakeOfferedSession(offer);
    ASSERT_TRUE(session.videoStreams.HasValue());
    ASSERT_EQ(session.videoStreams.Value().size(), 1u);
    EXPECT_EQ(session.videoStreams.Value()[0], 9);
    ASSERT_FALSE(session.videoStreamID.IsNull());
    EXPECT_EQ(session.videoStreamID.Value(), 9);
    EXPECT_FALSE(session.audioStreams.HasValue());
    EXPECT_TRUE(session.audioStreamID.IsNull());
    EXPECT_FALSE(session.metadataEnabled);
}

TEST_F(TestWebRTCTransportRequestorCluster, TestMakeOfferedSessionWithoutStreams)
{
    WebRTCSessionStorage session = WebRTCTransportRequestorCluster::MakeOfferedSession(MakeTestOffer(7));
    EXPECT_FALSE(session.videoStreams.HasValue());
    EXPECT_TRUE(session.videoStreamID.IsNull());
    EXPECT_FALSE(session.audioStreams.HasValue());
    EXPECT_TRUE(session.audioStreamID.IsNull());
}

TEST_F(TestWebRTCTransportRequestorCluster, TestRecordOfferedSessionKeepsSessionOnReOffer)
{
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);

    const uint16_t videoStreams[] = { 3 };
    auto offer                    = MakeTestOffer(7);
    offer.requestedVideoStreams.SetValue(DataModel::List<const uint16_t>(videoStreams));
    offer.requestedMetadataEnabled.SetValue(true);
    server.RecordOfferedSession(offer);

    // A re-offer carries no streams or metadata, and leaves the known session unchanged.
    auto reOffer      = MakeTestOffer(7);
    reOffer.isReOffer = true;
    server.RecordOfferedSession(reOffer);

    auto sessions = server.GetCurrentSessions();
    ASSERT_EQ(sessions.size(), 1u);
    ASSERT_TRUE(sessions[0].videoStreams.HasValue());
    ASSERT_EQ(sessions[0].videoStreams.Value().size(), 1u);
    EXPECT_EQ(sessions[0].videoStreams.Value()[0], 3);
    EXPECT_TRUE(sessions[0].metadataEnabled);

    // A re-offer of a session the requestor does not know is recorded.
    auto unknownReOffer      = MakeTestOffer(8);
    unknownReOffer.isReOffer = true;
    server.RecordOfferedSession(unknownReOffer);
    EXPECT_EQ(server.GetCurrentSessions().size(), 2u);
}

>>>>>>> ac3336d ([push-av-stream-transport] [webrtc] Tear down sessions when the creating fabric is removed. (#75317))
TEST_F(TestWebRTCTransportRequestorCluster, TestReadCurrentSessionsAttribute)
{
    TestServerClusterContext context;
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    // Test reading empty sessions
    WebRTCTransportRequestor::Attributes::CurrentSessions::TypeInfo::DecodableType sessions;
    auto status = tester.ReadAttribute(WebRTCTransportRequestor::Attributes::CurrentSessions::Id, sessions);
    EXPECT_TRUE(status.IsSuccess());

    auto iter = sessions.begin();
    EXPECT_FALSE(iter.Next()); // Should be empty

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestWebRTCTransportRequestorCluster, TestReadClusterRevisionAttribute)
{
    TestServerClusterContext context;
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    // Test reading cluster revision
    Globals::Attributes::ClusterRevision::TypeInfo::DecodableType clusterRevision = 0;
    auto status = tester.ReadAttribute(Globals::Attributes::ClusterRevision::Id, clusterRevision);
    EXPECT_TRUE(status.IsSuccess());
    EXPECT_EQ(clusterRevision, WebRTCTransportRequestor::kRevision);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestWebRTCTransportRequestorCluster, TestReadUnsupportedAttribute)
{
    TestServerClusterContext context;
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(server);

    // Test reading unsupported attribute
    uint32_t dummyValue;
    auto status = tester.ReadAttribute(0xFFFF /* Invalid attribute ID */, dummyValue);
    EXPECT_FALSE(status.IsSuccess());
    EXPECT_EQ(status.GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::UnsupportedAttribute);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// HandleOffer converts the wire ICEServers list into OfferArgs::iceServers
// (an Optional<std::vector>). Exercises an Offer carrying a non-empty
// ICEServers list and verifies it is handled successfully.
TEST_F(TestWebRTCTransportRequestorCluster, TestHandleOfferWithICEServers)
{
    TestServerClusterContext context;
    MockWebRTCTransportRequestorDelegate mockDelegate;
    FabricTable fabricTable;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricTable);
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    // Seed a session matching the ClusterTester's default subject so
    // FindSession() succeeds and HandleOffer reaches the ICEServers conversion.
    static constexpr uint16_t kSessionId = 42;
    WebRTCSessionStruct session;
    session.id          = kSessionId;
    session.peerNodeID  = Testing::kTestNodeId;
    session.fabricIndex = Testing::kTestFabricIndex;
    session.streamUsage = StreamUsageEnum::kLiveView;
    ASSERT_EQ(server.UpsertSession(session), WebRTCTransportRequestorCluster::UpsertResultEnum::kInserted);

    ClusterTester tester(server);

    // A single ICEServers entry exercises the conversion loop; its fields are
    // not inspected by the cluster.
    Globals::Structs::ICEServerStruct::Type iceServer;
    Commands::Offer::Type request;
    request.webRTCSessionID = kSessionId;
    request.sdp             = chip::CharSpan::fromCharString("v=0");
    request.ICEServers.SetValue(DataModel::List<const Globals::Structs::ICEServerStruct::Type>(&iceServer, 1));

    auto result = tester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Removing a fabric ends only that fabric's sessions; other fabrics' sessions survive.
TEST_F(TestWebRTCTransportRequestorCluster, TestFabricRemovedEndsSessions)
{
    TestServerClusterContext context;
    FabricTestFixture fabricHelper{ &context.StorageDelegate() };

    FabricIndex fabric1 = 1;
    ASSERT_EQ(fabricHelper.SetUpTestFabric(fabric1), CHIP_NO_ERROR);
    FabricIndex fabric2 = 2;
    ASSERT_EQ(fabricHelper.AddAdditionalTestFabric(fabric2), CHIP_NO_ERROR);

    MockWebRTCTransportRequestorDelegate mockDelegate;
    WebRTCTransportRequestorCluster server(kTestEndpointId, mockDelegate, fabricHelper.GetFabricTable());
    ASSERT_EQ(server.Startup(context.Get()), CHIP_NO_ERROR);

    WebRTCSessionStruct session1;
    session1.id          = 1;
    session1.peerNodeID  = 0x1234ULL;
    session1.fabricIndex = fabric1;
    session1.streamUsage = StreamUsageEnum::kLiveView;

    WebRTCSessionStruct session2;
    session2.id          = 2;
    session2.peerNodeID  = 0x5678ULL;
    session2.fabricIndex = fabric2;
    session2.streamUsage = StreamUsageEnum::kLiveView;

    ASSERT_EQ(server.UpsertSession(session1), WebRTCTransportRequestorCluster::UpsertResultEnum::kInserted);
    ASSERT_EQ(server.UpsertSession(session2), WebRTCTransportRequestorCluster::UpsertResultEnum::kInserted);

    // Removing fabric1 fires OnFabricRemoved: fabric1's session is ended, fabric2's remains.
    EXPECT_EQ(fabricHelper.GetFabricTable().Delete(fabric1), CHIP_NO_ERROR);

    ASSERT_EQ(mockDelegate.endedSessionIds.size(), (size_t) 1);
    EXPECT_EQ(mockDelegate.endedSessionIds[0], session1.id);

    auto sessions = server.GetCurrentSessions();
    EXPECT_EQ(sessions.size(), 1u);
    EXPECT_EQ(sessions[0].id, session2.id);
    EXPECT_EQ(sessions[0].GetFabricIndex(), fabric2);

    server.Shutdown(ClusterShutdownType::kClusterShutdown);
    ASSERT_EQ(fabricHelper.TearDownTestFabric(fabric2), CHIP_NO_ERROR);
}

} // namespace
