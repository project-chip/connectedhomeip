/*
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <app/clusters/media-playback-server/MediaPlaybackCluster.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/MediaPlayback/Attributes.h>
#include <clusters/MediaPlayback/Commands.h>
#include <clusters/MediaPlayback/Metadata.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <string>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::MediaPlayback;
using namespace chip::Testing;

using Protocols::InteractionModel::ClusterStatusCode;
using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kTestEndpointId = 1;

using PlaybackResponder = CommandResponseHelper<Commands::PlaybackResponse::Type>;

class MockMediaPlaybackDelegate : public MediaPlayback::Delegate
{
public:
    enum class Reply
    {
        kResponse,
        kStatus,
        kNothing,
    };

    PlaybackStateEnum HandleGetCurrentState() override { return currentState; }
    uint64_t HandleGetStartTime() override { return startTime; }
    uint64_t HandleGetDuration() override { return duration; }
    CHIP_ERROR HandleGetSampledPosition(AttributeValueEncoder & encoder) override { return encoder.Encode(sampledPosition); }
    float HandleGetPlaybackSpeed() override { return playbackSpeed; }
    uint64_t HandleGetSeekRangeStart() override { return seekRangeStart; }
    uint64_t HandleGetSeekRangeEnd() override { return seekRangeEnd; }
    CHIP_ERROR HandleGetActiveAudioTrack(AttributeValueEncoder & encoder) override { return encoder.Encode(activeAudioTrack); }
    CHIP_ERROR HandleGetAvailableAudioTracks(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (const auto & track : availableAudioTracks)
            {
                ReturnErrorOnFailure(listEncoder.Encode(track));
            }
            return CHIP_NO_ERROR;
        });
    }
    CHIP_ERROR HandleGetActiveTextTrack(AttributeValueEncoder & encoder) override { return encoder.Encode(activeTextTrack); }
    CHIP_ERROR HandleGetAvailableTextTracks(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (const auto & track : availableTextTracks)
            {
                ReturnErrorOnFailure(listEncoder.Encode(track));
            }
            return CHIP_NO_ERROR;
        });
    }

    void HandlePlay(PlaybackResponder & helper) override { Answer(helper, Commands::Play::Id); }
    void HandlePause(PlaybackResponder & helper) override { Answer(helper, Commands::Pause::Id); }
    void HandleStop(PlaybackResponder & helper) override { Answer(helper, Commands::Stop::Id); }
    void HandleFastForward(PlaybackResponder & helper, const Optional<bool> & audioAdvanceUnmuted) override
    {
        lastAudioAdvanceUnmuted = audioAdvanceUnmuted;
        Answer(helper, Commands::FastForward::Id);
    }
    void HandlePrevious(PlaybackResponder & helper) override { Answer(helper, Commands::Previous::Id); }
    void HandleRewind(PlaybackResponder & helper, const Optional<bool> & audioAdvanceUnmuted) override
    {
        lastAudioAdvanceUnmuted = audioAdvanceUnmuted;
        Answer(helper, Commands::Rewind::Id);
    }
    void HandleSkipBackward(PlaybackResponder & helper, const uint64_t & deltaPositionMilliseconds) override
    {
        lastPosition = deltaPositionMilliseconds;
        Answer(helper, Commands::SkipBackward::Id);
    }
    void HandleSkipForward(PlaybackResponder & helper, const uint64_t & deltaPositionMilliseconds) override
    {
        lastPosition = deltaPositionMilliseconds;
        Answer(helper, Commands::SkipForward::Id);
    }
    void HandleSeek(PlaybackResponder & helper, const uint64_t & positionMilliseconds) override
    {
        lastPosition = positionMilliseconds;
        Answer(helper, Commands::Seek::Id);
    }
    void HandleNext(PlaybackResponder & helper) override { Answer(helper, Commands::Next::Id); }
    void HandleStartOver(PlaybackResponder & helper) override { Answer(helper, Commands::StartOver::Id); }

    bool HandleActivateAudioTrack(const CharSpan & trackId, const uint8_t & audioOutputIndex) override
    {
        lastCommandId        = Commands::ActivateAudioTrack::Id;
        lastTrackIdMatched   = trackId.data_equal(expectedTrackId);
        lastAudioOutputIndex = audioOutputIndex;
        return trackCommandResult;
    }
    bool HandleActivateTextTrack(const CharSpan & trackId) override
    {
        lastCommandId      = Commands::ActivateTextTrack::Id;
        lastTrackIdMatched = trackId.data_equal(expectedTrackId);
        return trackCommandResult;
    }
    bool HandleDeactivateTextTrack() override
    {
        lastCommandId = Commands::DeactivateTextTrack::Id;
        return trackCommandResult;
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        lastFeatureMapEndpoint = endpoint;
        return featureMap;
    }

    PlaybackStateEnum currentState = PlaybackStateEnum::kPaused;
    uint64_t startTime             = 11;
    uint64_t duration              = 22;
    float playbackSpeed            = 1.5f;
    uint64_t seekRangeStart        = 33;
    uint64_t seekRangeEnd          = 44;
    Structs::PlaybackPositionStruct::Type sampledPosition{ .updatedAt = 55, .position = DataModel::MakeNullable<uint64_t>(66) };
    Structs::TrackStruct::Type activeAudioTrack{ .id = "audio-1"_span };
    Structs::TrackStruct::Type activeTextTrack{ .id = "text-1"_span };
    std::vector<Structs::TrackStruct::Type> availableAudioTracks{ { .id = "audio-1"_span }, { .id = "audio-2"_span } };
    std::vector<Structs::TrackStruct::Type> availableTextTracks{ { .id = "text-1"_span } };
    uint32_t featureMap = 0;

    Reply reply                       = Reply::kResponse;
    Status failureStatus              = Status::Failure;
    bool trackCommandResult           = true;
    CharSpan expectedTrackId          = "track-7"_span;
    CommandId lastCommandId           = kInvalidCommandId;
    Optional<bool> lastAudioAdvanceUnmuted;
    uint64_t lastPosition             = 0;
    bool lastTrackIdMatched           = false;
    uint8_t lastAudioOutputIndex      = 0;
    EndpointId lastFeatureMapEndpoint = kInvalidEndpointId;

private:
    void Answer(PlaybackResponder & helper, CommandId commandId)
    {
        lastCommandId = commandId;
        switch (reply)
        {
        case Reply::kResponse: {
            Commands::PlaybackResponse::Type response;
            response.status = StatusEnum::kSuccess;
            EXPECT_SUCCESS(helper.Success(response));
            break;
        }
        case Reply::kStatus:
            EXPECT_SUCCESS(helper.Failure(failureStatus));
            break;
        case Reply::kNothing:
            break;
        }
    }
};

struct TestMediaPlaybackCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    template <typename Request>
    void ExpectPlaybackResponseFromMatchingHandler(const Request & request)
    {
        auto result = mClusterTester.Invoke(request);
        ASSERT_TRUE(result.response.has_value());
        EXPECT_EQ(result.response->status, StatusEnum::kSuccess);
        EXPECT_EQ(mDelegate.lastCommandId, Request::GetCommandId());
    }

    MockMediaPlaybackDelegate mDelegate;
    MediaPlaybackCluster mCluster{ kTestEndpointId, mDelegate,
                                   MediaPlaybackCluster::OptionalAttributeSet(MediaPlaybackCluster::OptionalAttributeSet::All()),
                                   MediaPlaybackCluster::OptionalCommandSet(MediaPlaybackCluster::OptionalCommandSet::All()) };
    ClusterTester mClusterTester{ mCluster };
};

TEST_F(TestMediaPlaybackCluster, AttributeListWithoutOptionalAttributes)
{
    MediaPlaybackCluster cluster(kTestEndpointId, mDelegate, MediaPlaybackCluster::OptionalAttributeSet(),
                                 MediaPlaybackCluster::OptionalCommandSet());

    EXPECT_TRUE(IsAttributesListEqualTo(cluster, { Attributes::CurrentState::kMetadataEntry }));
}

// AvailableCommands and ContentInfo are provisional and only listed when enabled.
TEST_F(TestMediaPlaybackCluster, AttributeListWithSomeOptionalAttributes)
{
    MediaPlaybackCluster cluster(kTestEndpointId, mDelegate,
                                 MediaPlaybackCluster::OptionalAttributeSet()
                                     .Set<Attributes::StartTime::Id>()
                                     .Set<Attributes::AvailableTextTracks::Id>()
                                     .Set<Attributes::ContentInfo::Id>(),
                                 MediaPlaybackCluster::OptionalCommandSet());

    EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                        { Attributes::CurrentState::kMetadataEntry, Attributes::StartTime::kMetadataEntry,
                                          Attributes::AvailableTextTracks::kMetadataEntry, Attributes::ContentInfo::kMetadataEntry }));
}

TEST_F(TestMediaPlaybackCluster, AttributeListWithAllOptionalAttributes)
{
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        {
                                            Attributes::CurrentState::kMetadataEntry,
                                            Attributes::StartTime::kMetadataEntry,
                                            Attributes::Duration::kMetadataEntry,
                                            Attributes::SampledPosition::kMetadataEntry,
                                            Attributes::PlaybackSpeed::kMetadataEntry,
                                            Attributes::SeekRangeEnd::kMetadataEntry,
                                            Attributes::SeekRangeStart::kMetadataEntry,
                                            Attributes::ActiveAudioTrack::kMetadataEntry,
                                            Attributes::AvailableAudioTracks::kMetadataEntry,
                                            Attributes::ActiveTextTrack::kMetadataEntry,
                                            Attributes::AvailableTextTracks::kMetadataEntry,
                                            Attributes::AvailableCommands::kMetadataEntry,
                                            Attributes::ContentInfo::kMetadataEntry,
                                        }));
}

TEST_F(TestMediaPlaybackCluster, AcceptedCommandsWithoutOptionalCommands)
{
    MediaPlaybackCluster cluster(kTestEndpointId, mDelegate, MediaPlaybackCluster::OptionalAttributeSet(),
                                 MediaPlaybackCluster::OptionalCommandSet());

    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(
        cluster, { Commands::Play::kMetadataEntry, Commands::Pause::kMetadataEntry, Commands::Stop::kMetadataEntry }));
}

TEST_F(TestMediaPlaybackCluster, AcceptedCommandsWithSomeOptionalCommands)
{
    MediaPlaybackCluster cluster(
        kTestEndpointId, mDelegate, MediaPlaybackCluster::OptionalAttributeSet(),
        MediaPlaybackCluster::OptionalCommandSet().Set<Commands::Next::Id>().Set<Commands::DeactivateTextTrack::Id>());

    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                              { Commands::Play::kMetadataEntry, Commands::Pause::kMetadataEntry,
                                                Commands::Stop::kMetadataEntry, Commands::Next::kMetadataEntry,
                                                Commands::DeactivateTextTrack::kMetadataEntry }));
}

TEST_F(TestMediaPlaybackCluster, AcceptedCommandsWithAllOptionalCommands)
{
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster,
                                              {
                                                  Commands::Play::kMetadataEntry,
                                                  Commands::Pause::kMetadataEntry,
                                                  Commands::Stop::kMetadataEntry,
                                                  Commands::StartOver::kMetadataEntry,
                                                  Commands::Previous::kMetadataEntry,
                                                  Commands::Next::kMetadataEntry,
                                                  Commands::Rewind::kMetadataEntry,
                                                  Commands::FastForward::kMetadataEntry,
                                                  Commands::SkipForward::kMetadataEntry,
                                                  Commands::SkipBackward::kMetadataEntry,
                                                  Commands::Seek::kMetadataEntry,
                                                  Commands::ActivateAudioTrack::kMetadataEntry,
                                                  Commands::ActivateTextTrack::kMetadataEntry,
                                                  Commands::DeactivateTextTrack::kMetadataEntry,
                                              }));
}

TEST_F(TestMediaPlaybackCluster, GeneratedCommands)
{
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::PlaybackResponse::Id }));
}

TEST_F(TestMediaPlaybackCluster, ReadClusterRevision)
{
    uint16_t clusterRevision = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision));
    EXPECT_EQ(clusterRevision, MediaPlayback::kRevision);
}

TEST_F(TestMediaPlaybackCluster, ReadFeatureMapFromDelegate)
{
    mDelegate.featureMap = to_underlying(Feature::kAdvancedSeek) | to_underlying(Feature::kTextTracks);

    uint32_t featureMap = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap, mDelegate.featureMap);
    EXPECT_EQ(mDelegate.lastFeatureMapEndpoint, kTestEndpointId);
}

TEST_F(TestMediaPlaybackCluster, ReadScalarAttributesFromDelegate)
{
    Attributes::CurrentState::TypeInfo::DecodableType currentState{};
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::CurrentState::Id, currentState));
    EXPECT_EQ(currentState, mDelegate.currentState);

    Attributes::StartTime::TypeInfo::DecodableType startTime;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::StartTime::Id, startTime));
    EXPECT_EQ(startTime, DataModel::MakeNullable(mDelegate.startTime));

    Attributes::Duration::TypeInfo::DecodableType duration;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Duration::Id, duration));
    EXPECT_EQ(duration, DataModel::MakeNullable(mDelegate.duration));

    Attributes::PlaybackSpeed::TypeInfo::DecodableType playbackSpeed = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::PlaybackSpeed::Id, playbackSpeed));
    EXPECT_EQ(playbackSpeed, mDelegate.playbackSpeed);

    Attributes::SeekRangeStart::TypeInfo::DecodableType seekRangeStart;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::SeekRangeStart::Id, seekRangeStart));
    EXPECT_EQ(seekRangeStart, DataModel::MakeNullable(mDelegate.seekRangeStart));

    Attributes::SeekRangeEnd::TypeInfo::DecodableType seekRangeEnd;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::SeekRangeEnd::Id, seekRangeEnd));
    EXPECT_EQ(seekRangeEnd, DataModel::MakeNullable(mDelegate.seekRangeEnd));
}

TEST_F(TestMediaPlaybackCluster, ReadSampledPositionFromDelegate)
{
    Attributes::SampledPosition::TypeInfo::DecodableType sampledPosition;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::SampledPosition::Id, sampledPosition));
    ASSERT_FALSE(sampledPosition.IsNull());
    EXPECT_EQ(sampledPosition.Value().updatedAt, mDelegate.sampledPosition.updatedAt);
    EXPECT_EQ(sampledPosition.Value().position, mDelegate.sampledPosition.position);
}

TEST_F(TestMediaPlaybackCluster, ReadTrackAttributesFromDelegate)
{
    Attributes::ActiveAudioTrack::TypeInfo::DecodableType activeAudioTrack;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ActiveAudioTrack::Id, activeAudioTrack));
    ASSERT_FALSE(activeAudioTrack.IsNull());
    EXPECT_TRUE(activeAudioTrack.Value().id.data_equal("audio-1"_span));

    Attributes::ActiveTextTrack::TypeInfo::DecodableType activeTextTrack;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ActiveTextTrack::Id, activeTextTrack));
    ASSERT_FALSE(activeTextTrack.IsNull());
    EXPECT_TRUE(activeTextTrack.Value().id.data_equal("text-1"_span));

    Attributes::AvailableAudioTracks::TypeInfo::DecodableType availableAudioTracks;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AvailableAudioTracks::Id, availableAudioTracks));
    ASSERT_FALSE(availableAudioTracks.IsNull());
    std::vector<std::string> audioTrackIds;
    auto audioIt = availableAudioTracks.Value().begin();
    while (audioIt.Next())
    {
        audioTrackIds.emplace_back(audioIt.GetValue().id.data(), audioIt.GetValue().id.size());
    }
    ASSERT_SUCCESS(audioIt.GetStatus());
    EXPECT_EQ(audioTrackIds, (std::vector<std::string>{ "audio-1", "audio-2" }));

    Attributes::AvailableTextTracks::TypeInfo::DecodableType availableTextTracks;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AvailableTextTracks::Id, availableTextTracks));
    ASSERT_FALSE(availableTextTracks.IsNull());
    std::vector<std::string> textTrackIds;
    auto textIt = availableTextTracks.Value().begin();
    while (textIt.Next())
    {
        textTrackIds.emplace_back(textIt.GetValue().id.data(), textIt.GetValue().id.size());
    }
    ASSERT_SUCCESS(textIt.GetStatus());
    EXPECT_EQ(textTrackIds, (std::vector<std::string>{ "text-1" }));
}

// The mock keeps the default HandleGetAvailableCommands / HandleGetContentInfo.
TEST_F(TestMediaPlaybackCluster, ReadDefaultAvailableCommandsAndContentInfo)
{
    Attributes::AvailableCommands::TypeInfo::DecodableType availableCommands;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AvailableCommands::Id, availableCommands));
    ASSERT_FALSE(availableCommands.IsNull());
    size_t count = 0;
    ASSERT_SUCCESS(availableCommands.Value().ComputeSize(&count));
    EXPECT_EQ(count, 0u);

    Attributes::ContentInfo::TypeInfo::DecodableType contentInfo;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ContentInfo::Id, contentInfo));
    EXPECT_TRUE(contentInfo.IsNull());
}

TEST_F(TestMediaPlaybackCluster, PlaybackCommandsWithoutFieldsReachMatchingHandler)
{
    ExpectPlaybackResponseFromMatchingHandler(Commands::Play::Type());
    ExpectPlaybackResponseFromMatchingHandler(Commands::Pause::Type());
    ExpectPlaybackResponseFromMatchingHandler(Commands::Stop::Type());
    ExpectPlaybackResponseFromMatchingHandler(Commands::StartOver::Type());
    ExpectPlaybackResponseFromMatchingHandler(Commands::Previous::Type());
    ExpectPlaybackResponseFromMatchingHandler(Commands::Next::Type());
}

TEST_F(TestMediaPlaybackCluster, PlaybackCommandFieldsAreForwarded)
{
    Commands::FastForward::Type fastForward;
    fastForward.audioAdvanceUnmuted = MakeOptional(true);
    ExpectPlaybackResponseFromMatchingHandler(fastForward);
    EXPECT_EQ(mDelegate.lastAudioAdvanceUnmuted, MakeOptional(true));

    Commands::Rewind::Type rewind;
    rewind.audioAdvanceUnmuted = MakeOptional(false);
    ExpectPlaybackResponseFromMatchingHandler(rewind);
    EXPECT_EQ(mDelegate.lastAudioAdvanceUnmuted, MakeOptional(false));

    Commands::SkipForward::Type skipForward;
    skipForward.deltaPositionMilliseconds = 1000;
    ExpectPlaybackResponseFromMatchingHandler(skipForward);
    EXPECT_EQ(mDelegate.lastPosition, 1000u);

    Commands::SkipBackward::Type skipBackward;
    skipBackward.deltaPositionMilliseconds = 2000;
    ExpectPlaybackResponseFromMatchingHandler(skipBackward);
    EXPECT_EQ(mDelegate.lastPosition, 2000u);

    Commands::Seek::Type seek;
    seek.position = 3000;
    ExpectPlaybackResponseFromMatchingHandler(seek);
    EXPECT_EQ(mDelegate.lastPosition, 3000u);
}

TEST_F(TestMediaPlaybackCluster, PlaybackCommandReturnsDelegateStatus)
{
    mDelegate.reply         = MockMediaPlaybackDelegate::Reply::kStatus;
    mDelegate.failureStatus = Status::InvalidInState;

    auto result = mClusterTester.Invoke(Commands::Pause::Type());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_EQ(mClusterTester.GetCommandHandler().GetStatuses().size(), 1u);
}

// If the delegate doesn't answer, the cluster must still send exactly one status.
TEST_F(TestMediaPlaybackCluster, PlaybackCommandWithoutDelegateAnswerReturnsFailure)
{
    mDelegate.reply = MockMediaPlaybackDelegate::Reply::kNothing;

    auto result = mClusterTester.Invoke(Commands::Play::Type());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasStatus());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::Play::Id);
}

TEST_F(TestMediaPlaybackCluster, ActivateAudioTrackForwardsFields)
{
    Commands::ActivateAudioTrack::Type request;
    request.trackID          = mDelegate.expectedTrackId;
    request.audioOutputIndex = 3;

    auto result = mClusterTester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::ActivateAudioTrack::Id);
    EXPECT_TRUE(mDelegate.lastTrackIdMatched);
    EXPECT_EQ(mDelegate.lastAudioOutputIndex, 3u);
}

TEST_F(TestMediaPlaybackCluster, ActivateTextTrackForwardsTrackId)
{
    Commands::ActivateTextTrack::Type request;
    request.trackID = mDelegate.expectedTrackId;

    auto result = mClusterTester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::ActivateTextTrack::Id);
    EXPECT_TRUE(mDelegate.lastTrackIdMatched);
}

TEST_F(TestMediaPlaybackCluster, TrackCommandsRejectedByDelegateReturnInvalidInState)
{
    mDelegate.trackCommandResult = false;

    Commands::ActivateAudioTrack::Type activateAudio;
    activateAudio.trackID = mDelegate.expectedTrackId;
    EXPECT_EQ(mClusterTester.Invoke(activateAudio).GetStatusCode(), ClusterStatusCode(Status::InvalidInState));

    Commands::ActivateTextTrack::Type activateText;
    activateText.trackID = mDelegate.expectedTrackId;
    EXPECT_EQ(mClusterTester.Invoke(activateText).GetStatusCode(), ClusterStatusCode(Status::InvalidInState));

    EXPECT_EQ(mClusterTester.Invoke(Commands::DeactivateTextTrack::Type()).GetStatusCode(),
              ClusterStatusCode(Status::InvalidInState));
    EXPECT_EQ(mDelegate.lastCommandId, Commands::DeactivateTextTrack::Id);
}

} // namespace
