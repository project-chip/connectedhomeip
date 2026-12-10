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

#include <app/clusters/channel-server/ChannelCluster.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/Channel/Attributes.h>
#include <clusters/Channel/Commands.h>
#include <clusters/Channel/Metadata.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <string>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Channel;
using namespace chip::Testing;

using Protocols::InteractionModel::ClusterStatusCode;
using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kTestEndpointId = 1;

constexpr uint32_t kAllFeatures = to_underlying(Feature::kChannelList) | to_underlying(Feature::kLineupInfo) |
    to_underlying(Feature::kElectronicGuide) | to_underlying(Feature::kRecordProgram);

class MockChannelDelegate : public Channel::Delegate
{
public:
    enum class Reply
    {
        kResponse,
        kStatus,
        kNothing,
    };

    CHIP_ERROR HandleGetChannelList(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (const auto & channel : channels)
            {
                ReturnErrorOnFailure(listEncoder.Encode(channel));
            }
            return CHIP_NO_ERROR;
        });
    }
    CHIP_ERROR HandleGetLineup(AttributeValueEncoder & encoder) override { return encoder.Encode(lineup); }
    CHIP_ERROR HandleGetCurrentChannel(AttributeValueEncoder & encoder) override { return encoder.Encode(channels[1]); }

    void HandleChangeChannel(CommandResponseHelper<Commands::ChangeChannelResponse::Type> & helper, const CharSpan & match) override
    {
        lastCommandId = Commands::ChangeChannel::Id;
        lastMatch.assign(match.data(), match.size());
        Commands::ChangeChannelResponse::Type response;
        response.status = StatusEnum::kSuccess;
        Answer(helper, response);
    }
    void HandleGetProgramGuide(CommandResponseHelper<Commands::ProgramGuideResponse::Type> & helper,
                               const Optional<uint32_t> & startTime, const Optional<uint32_t> & endTime,
                               const Optional<DataModel::DecodableList<ChannelInfo>> & channelList,
                               const Optional<PageToken> & pageToken, const Optional<BitMask<RecordingFlagBitmap>> & recordingFlag,
                               const Optional<DataModel::DecodableList<AdditionalInfo>> & externalIdList,
                               const Optional<ByteSpan> & data) override
    {
        lastCommandId = Commands::GetProgramGuide::Id;
        lastStartTime = startTime;
        lastEndTime   = endTime;
        Answer(helper, Commands::ProgramGuideResponse::Type());
    }

    bool HandleChangeChannelByNumber(const uint16_t & majorNumber, const uint16_t & minorNumber) override
    {
        lastCommandId   = Commands::ChangeChannelByNumber::Id;
        lastMajorNumber = majorNumber;
        lastMinorNumber = minorNumber;
        return commandResult;
    }
    bool HandleSkipChannel(const int16_t & count) override
    {
        lastCommandId = Commands::SkipChannel::Id;
        lastSkipCount = count;
        return commandResult;
    }
    bool HandleRecordProgram(const CharSpan & programIdentifier, bool shouldRecordSeries,
                             const DataModel::DecodableList<AdditionalInfo> & externalIdList, const ByteSpan & data) override
    {
        lastCommandId = Commands::RecordProgram::Id;
        lastProgramIdentifier.assign(programIdentifier.data(), programIdentifier.size());
        lastShouldRecordSeries = shouldRecordSeries;
        return commandResult;
    }
    bool HandleCancelRecordProgram(const CharSpan & programIdentifier, bool shouldRecordSeries,
                                   const DataModel::DecodableList<AdditionalInfo> & externalIdList, const ByteSpan & data) override
    {
        lastCommandId = Commands::CancelRecordProgram::Id;
        lastProgramIdentifier.assign(programIdentifier.data(), programIdentifier.size());
        lastShouldRecordSeries = shouldRecordSeries;
        return commandResult;
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        lastFeatureMapEndpoint = endpoint;
        return featureMap;
    }

    std::vector<Structs::ChannelInfoStruct::Type> channels{
        { .majorNumber = 6, .minorNumber = 0, .name = MakeOptional("ABC"_span) },
        { .majorNumber = 9, .minorNumber = 1, .name = MakeOptional("PBS"_span) },
    };
    Structs::LineupInfoStruct::Type lineup{ .operatorName = "Comcast"_span, .lineupInfoType = LineupInfoTypeEnum::kMso };
    uint32_t featureMap = kAllFeatures;

    Reply reply          = Reply::kResponse;
    Status failureStatus = Status::Failure;
    bool commandResult   = true;

    CommandId lastCommandId = kInvalidCommandId;
    std::string lastMatch;
    Optional<uint32_t> lastStartTime;
    Optional<uint32_t> lastEndTime;
    uint16_t lastMajorNumber = 0;
    uint16_t lastMinorNumber = 0;
    int16_t lastSkipCount    = 0;
    std::string lastProgramIdentifier;
    bool lastShouldRecordSeries       = false;
    EndpointId lastFeatureMapEndpoint = kInvalidEndpointId;

private:
    template <typename Helper, typename Response>
    void Answer(Helper & helper, const Response & response)
    {
        switch (reply)
        {
        case Reply::kResponse:
            EXPECT_SUCCESS(helper.Success(response));
            break;
        case Reply::kStatus:
            EXPECT_SUCCESS(helper.Failure(failureStatus));
            break;
        case Reply::kNothing:
            break;
        }
    }
};

struct TestChannelCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    MockChannelDelegate mDelegate;
    ChannelCluster mCluster{ kTestEndpointId, mDelegate,
                             ChannelCluster::Config{
                                 .optionalAttributes = ChannelCluster::OptionalAttributeSet().Set<Attributes::CurrentChannel::Id>(),
                             } };
    ClusterTester mClusterTester{ mCluster };
};

TEST_F(TestChannelCluster, AttributeListWithoutFeaturesOrOptionalAttributes)
{
    mDelegate.featureMap = 0;
    ChannelCluster cluster(kTestEndpointId, mDelegate);

    EXPECT_TRUE(IsAttributesListEqualTo(cluster, {}));
}

TEST_F(TestChannelCluster, AttributeListFollowsFeaturesAndOptionalAttributes)
{
    mDelegate.featureMap = to_underlying(Feature::kLineupInfo);
    EXPECT_TRUE(
        IsAttributesListEqualTo(mCluster, { Attributes::Lineup::kMetadataEntry, Attributes::CurrentChannel::kMetadataEntry }));

    mDelegate.featureMap = kAllFeatures;
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        { Attributes::ChannelList::kMetadataEntry, Attributes::Lineup::kMetadataEntry,
                                          Attributes::CurrentChannel::kMetadataEntry }));
}

TEST_F(TestChannelCluster, AcceptedCommandsWithoutFeatures)
{
    mDelegate.featureMap = 0;

    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(
        mCluster, { Commands::ChangeChannelByNumber::kMetadataEntry, Commands::SkipChannel::kMetadataEntry }));
}

TEST_F(TestChannelCluster, AcceptedCommandsWithAllFeatures)
{
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster,
                                              {
                                                  Commands::ChangeChannel::kMetadataEntry,
                                                  Commands::ChangeChannelByNumber::kMetadataEntry,
                                                  Commands::SkipChannel::kMetadataEntry,
                                                  Commands::GetProgramGuide::kMetadataEntry,
                                                  Commands::RecordProgram::kMetadataEntry,
                                                  Commands::CancelRecordProgram::kMetadataEntry,
                                              }));
}

// RecordProgram and CancelRecordProgram have conformance RP & EG, so RP alone does not enable them.
TEST_F(TestChannelCluster, RecordCommandsRequireElectronicGuide)
{
    mDelegate.featureMap = to_underlying(Feature::kRecordProgram);

    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(
        mCluster, { Commands::ChangeChannelByNumber::kMetadataEntry, Commands::SkipChannel::kMetadataEntry }));
}

TEST_F(TestChannelCluster, GeneratedCommandsFollowFeatures)
{
    mDelegate.featureMap = 0;
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, {}));

    mDelegate.featureMap = to_underlying(Feature::kLineupInfo);
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::ChangeChannelResponse::Id }));

    mDelegate.featureMap = to_underlying(Feature::kElectronicGuide);
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::ProgramGuideResponse::Id }));
}

TEST_F(TestChannelCluster, ReadClusterRevision)
{
    uint16_t clusterRevision = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision));
    EXPECT_EQ(clusterRevision, Channel::kRevision);
}

TEST_F(TestChannelCluster, ReadFeatureMapFromDelegate)
{
    mDelegate.featureMap = to_underlying(Feature::kChannelList) | to_underlying(Feature::kElectronicGuide);

    uint32_t featureMap = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap, mDelegate.featureMap);
    EXPECT_EQ(mDelegate.lastFeatureMapEndpoint, kTestEndpointId);
}

TEST_F(TestChannelCluster, ReadAttributesFromDelegate)
{
    Attributes::ChannelList::TypeInfo::DecodableType channelList;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ChannelList::Id, channelList));
    std::vector<uint16_t> majorNumbers;
    auto it = channelList.begin();
    while (it.Next())
    {
        majorNumbers.push_back(it.GetValue().majorNumber);
    }
    ASSERT_SUCCESS(it.GetStatus());
    EXPECT_EQ(majorNumbers, (std::vector<uint16_t>{ 6, 9 }));

    Attributes::Lineup::TypeInfo::DecodableType lineup;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Lineup::Id, lineup));
    ASSERT_FALSE(lineup.IsNull());
    EXPECT_TRUE(lineup.Value().operatorName.data_equal("Comcast"_span));
    EXPECT_EQ(lineup.Value().lineupInfoType, LineupInfoTypeEnum::kMso);

    Attributes::CurrentChannel::TypeInfo::DecodableType currentChannel;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::CurrentChannel::Id, currentChannel));
    ASSERT_FALSE(currentChannel.IsNull());
    EXPECT_EQ(currentChannel.Value().majorNumber, 9u);
    EXPECT_EQ(currentChannel.Value().minorNumber, 1u);
}

TEST_F(TestChannelCluster, ChangeChannelForwardsMatchAndReturnsResponse)
{
    Commands::ChangeChannel::Type request;
    request.match = "PBS"_span;

    auto result = mClusterTester.Invoke(request);
    ASSERT_TRUE(result.response.has_value());
    EXPECT_EQ(result.response->status, StatusEnum::kSuccess);
    EXPECT_EQ(mDelegate.lastCommandId, Commands::ChangeChannel::Id);
    EXPECT_EQ(mDelegate.lastMatch, "PBS");
}

TEST_F(TestChannelCluster, GetProgramGuideForwardsFieldsAndReturnsResponse)
{
    Commands::GetProgramGuide::Type request;
    request.startTime = MakeOptional(static_cast<uint32_t>(1000));
    request.endTime   = MakeOptional(static_cast<uint32_t>(2000));

    auto result = mClusterTester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::GetProgramGuide::Id);
    EXPECT_EQ(mDelegate.lastStartTime, MakeOptional(static_cast<uint32_t>(1000)));
    EXPECT_EQ(mDelegate.lastEndTime, MakeOptional(static_cast<uint32_t>(2000)));
}

TEST_F(TestChannelCluster, ResponseCommandReturnsDelegateStatus)
{
    mDelegate.reply         = MockChannelDelegate::Reply::kStatus;
    mDelegate.failureStatus = Status::InvalidCommand;

    Commands::ChangeChannel::Type request;
    request.match = "ABC"_span;

    auto result = mClusterTester.Invoke(request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_EQ(mClusterTester.GetCommandHandler().GetStatuses().size(), 1u);
}

// If the delegate doesn't answer, the cluster must still send exactly one status.
TEST_F(TestChannelCluster, ResponseCommandWithoutDelegateAnswerReturnsFailure)
{
    mDelegate.reply = MockChannelDelegate::Reply::kNothing;

    auto result = mClusterTester.Invoke(Commands::GetProgramGuide::Type());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasStatus());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::GetProgramGuide::Id);
}

TEST_F(TestChannelCluster, ChangeChannelByNumberForwardsNumbers)
{
    Commands::ChangeChannelByNumber::Type request;
    request.majorNumber = 11;
    request.minorNumber = 2;

    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::ChangeChannelByNumber::Id);
    EXPECT_EQ(mDelegate.lastMajorNumber, 11u);
    EXPECT_EQ(mDelegate.lastMinorNumber, 2u);
}

TEST_F(TestChannelCluster, SkipChannelForwardsCount)
{
    Commands::SkipChannel::Type request;
    request.count = -3;

    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::SkipChannel::Id);
    EXPECT_EQ(mDelegate.lastSkipCount, -3);
}

TEST_F(TestChannelCluster, RecordCommandsForwardFields)
{
    Commands::RecordProgram::Type record;
    record.programIdentifier  = "program-1"_span;
    record.shouldRecordSeries = true;

    EXPECT_TRUE(mClusterTester.Invoke(record).IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::RecordProgram::Id);
    EXPECT_EQ(mDelegate.lastProgramIdentifier, "program-1");
    EXPECT_TRUE(mDelegate.lastShouldRecordSeries);

    Commands::CancelRecordProgram::Type cancel;
    cancel.programIdentifier  = "program-2"_span;
    cancel.shouldRecordSeries = false;

    EXPECT_TRUE(mClusterTester.Invoke(cancel).IsSuccess());
    EXPECT_EQ(mDelegate.lastCommandId, Commands::CancelRecordProgram::Id);
    EXPECT_EQ(mDelegate.lastProgramIdentifier, "program-2");
    EXPECT_FALSE(mDelegate.lastShouldRecordSeries);
}

// The Ember implementation replied Failure when a status-only handler returned false; the migration keeps that.
TEST_F(TestChannelCluster, StatusCommandsRejectedByDelegateReturnFailure)
{
    mDelegate.commandResult = false;

    Commands::ChangeChannelByNumber::Type changeByNumber;
    EXPECT_EQ(mClusterTester.Invoke(changeByNumber).GetStatusCode(), ClusterStatusCode(Status::Failure));

    Commands::SkipChannel::Type skip;
    EXPECT_EQ(mClusterTester.Invoke(skip).GetStatusCode(), ClusterStatusCode(Status::Failure));

    Commands::RecordProgram::Type record;
    EXPECT_EQ(mClusterTester.Invoke(record).GetStatusCode(), ClusterStatusCode(Status::Failure));

    Commands::CancelRecordProgram::Type cancel;
    EXPECT_EQ(mClusterTester.Invoke(cancel).GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_EQ(mDelegate.lastCommandId, Commands::CancelRecordProgram::Id);
}

} // namespace
