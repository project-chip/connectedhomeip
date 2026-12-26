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

#include <app/clusters/content-launch-server/ContentLaunchCluster.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

#include <app/data-model-provider/tests/ReadTesting.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/ContentLauncher/Attributes.h>
#include <clusters/ContentLauncher/Commands.h>
#include <clusters/ContentLauncher/Enums.h>
#include <clusters/ContentLauncher/Metadata.h>
#include <clusters/ContentLauncher/Structs.h>
#include <lib/core/TLV.h>
#include <lib/support/Span.h>

#include <memory>
#include <string>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ContentLauncher;
using namespace chip::Testing;
using namespace chip::literals;

using Protocols::InteractionModel::ClusterStatusCode;
using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kTestEndpointId = 1;

constexpr uint32_t kAllFeatures = to_underlying(Feature::kContentSearch) | to_underlying(Feature::kURLPlayback) |
    to_underlying(Feature::kAdvancedSeek) | to_underlying(Feature::kTextTracks) | to_underlying(Feature::kAudioTracks) |
    to_underlying(Feature::kContentReplication) | to_underlying(Feature::kContentQueueing) | to_underlying(Feature::kPresets);

std::string ToString(CharSpan span)
{
    return std::string(span.data(), span.size());
}

struct Preset
{
    uint8_t id;
    std::string name;
};

struct RecordedParameter
{
    ParameterEnum type;
    std::string value;
};

/// Delegate that only implements the pure virtual methods, so that the base class defaults can be
/// exercised through the cluster.
class MinimalContentLauncherDelegate : public ContentLauncher::Delegate
{
public:
    void HandleLaunchContent(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                             const DataModel::DecodableList<Parameter> & parameterList, bool autoplay, const CharSpan & data,
                             const Optional<PlaybackPreferences> playbackPreferences, bool useCurrentContext) override
    {}

    void HandleLaunchUrl(CommandResponseHelper<Commands::LauncherResponse::Type> & helper, const CharSpan & contentUrl,
                         const CharSpan & displayString, const BrandingInformation & brandingInformation) override
    {}

    CHIP_ERROR HandleGetAcceptHeaderList(AttributeValueEncoder & encoder) override { return encoder.EncodeEmptyList(); }

    uint32_t HandleGetSupportedStreamingProtocols() override { return 0; }

    uint32_t GetFeatureMap(EndpointId endpoint) override { return kAllFeatures; }

    uint16_t GetClusterRevision(EndpointId endpoint) override { return kRevision; }
};

class MockContentLauncherDelegate : public ContentLauncher::Delegate
{
public:
    enum class Reply
    {
        kResponse,
        kStatus,
        kNothing,
    };

    void HandleLaunchContent(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                             const DataModel::DecodableList<Parameter> & parameterList, bool autoplay, const CharSpan & data,
                             const Optional<PlaybackPreferences> playbackPreferences, bool useCurrentContext) override
    {
        launchContentCount++;
        lastAutoplay          = autoplay;
        lastData              = ToString(data);
        lastUseCurrentContext = useCurrentContext;
        lastPlaybackPosition.ClearValue();
        if (playbackPreferences.HasValue())
        {
            lastPlaybackPosition.SetValue(playbackPreferences.Value().playbackPosition);
        }

        lastParameters.clear();
        auto iter = parameterList.begin();
        while (iter.Next())
        {
            lastParameters.push_back({ iter.GetValue().type, ToString(iter.GetValue().value) });
        }
        EXPECT_SUCCESS(iter.GetStatus());

        AnswerLauncherCommand(helper);
    }

    void HandleLaunchUrl(CommandResponseHelper<Commands::LauncherResponse::Type> & helper, const CharSpan & contentUrl,
                         const CharSpan & displayString, const BrandingInformation & brandingInformation) override
    {
        launchUrlCount++;
        lastContentUrl    = ToString(contentUrl);
        lastDisplayString = ToString(displayString);
        lastProviderName  = ToString(brandingInformation.providerName);

        AnswerLauncherCommand(helper);
    }

    void HandleContentReplicationRequest(CommandResponseHelper<Commands::ContentReplicationResponse::Type> & helper) override
    {
        contentReplicationCount++;

        switch (reply)
        {
        case Reply::kResponse: {
            Commands::ContentReplicationResponse::Type response;
            response.status          = replicationStatus;
            response.replicationInfo = MakeOptional(DataModel::NullNullable);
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

    void HandlePlayPreset(CommandHandler * commandObj, const ConcreteCommandPath & commandPath, uint16_t presetID) override
    {
        playPresetCount++;
        lastPresetId = presetID;

        if (reply != Reply::kNothing)
        {
            commandObj->AddStatus(commandPath, playPresetStatus);
        }
    }

    CHIP_ERROR HandleGetAcceptHeaderList(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (const std::string & entry : acceptHeaders)
            {
                ReturnErrorOnFailure(listEncoder.Encode(CharSpan::fromCharString(entry.c_str())));
            }
            return CHIP_NO_ERROR;
        });
    }

    uint32_t HandleGetSupportedStreamingProtocols() override { return streamingProtocols; }

    bool HandleGetMovable() override { return movable; }

    CHIP_ERROR HandleGetPresets(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (const Preset & preset : presets)
            {
                Structs::ContentPresetStruct::Type entry;
                entry.presetID   = preset.id;
                entry.presetName = CharSpan::fromCharString(preset.name.c_str());
                ReturnErrorOnFailure(listEncoder.Encode(entry));
            }
            return CHIP_NO_ERROR;
        });
    }

    uint32_t GetFeatureMap(EndpointId endpoint) override
    {
        lastFeatureMapEndpoint = endpoint;
        return featureMap;
    }

    // The cluster must report the SDK revision and never consult the delegate for it.
    uint16_t GetClusterRevision(EndpointId endpoint) override { return kRevision + 1; }

    // Attribute values
    uint32_t featureMap         = kAllFeatures;
    uint32_t streamingProtocols = 0;
    bool movable                = false;
    std::vector<std::string> acceptHeaders;
    std::vector<Preset> presets;
    EndpointId lastFeatureMapEndpoint = kInvalidEndpointId;

    // Command answers
    Reply reply                  = Reply::kResponse;
    StatusEnum launcherStatus    = StatusEnum::kSuccess;
    std::string launcherData     = "launched";
    StatusEnum replicationStatus = StatusEnum::kSuccess;
    Status failureStatus         = Status::Failure;
    ClusterStatusCode playPresetStatus{ Status::Success };

    // Recorded command arguments
    size_t launchContentCount = 0;
    bool lastAutoplay         = false;
    std::string lastData;
    bool lastUseCurrentContext = false;
    Optional<uint64_t> lastPlaybackPosition;
    std::vector<RecordedParameter> lastParameters;

    size_t launchUrlCount = 0;
    std::string lastContentUrl;
    std::string lastDisplayString;
    std::string lastProviderName;

    size_t contentReplicationCount = 0;

    size_t playPresetCount = 0;
    uint16_t lastPresetId  = 0xFFFF;

private:
    void AnswerLauncherCommand(CommandResponseHelper<Commands::LauncherResponse::Type> & helper)
    {
        switch (reply)
        {
        case Reply::kResponse: {
            Commands::LauncherResponse::Type response;
            response.status = launcherStatus;
            response.data   = MakeOptional(CharSpan::fromCharString(launcherData.c_str()));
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

struct TestContentLaunchCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    DataVersion CurrentDataVersion() { return mCluster.GetDataVersion(mCluster.GetPaths()[0]); }

    ClusterTester::InvokeResult<Commands::LauncherResponse::DecodableType> LaunchUrl(const Commands::LaunchURL::Type & request)
    {
        return mClusterTester.Invoke(request);
    }

    ClusterTester::InvokeResult<Commands::LauncherResponse::DecodableType> LaunchUrl(const char * url)
    {
        Commands::LaunchURL::Type request;
        request.contentURL = CharSpan::fromCharString(url);
        return LaunchUrl(request);
    }

    ClusterTester::InvokeResult<Commands::LauncherResponse::DecodableType>
    LaunchContent(const Commands::LaunchContent::Type & request)
    {
        return mClusterTester.Invoke(request);
    }

    ClusterTester::InvokeResult<Commands::ContentReplicationResponse::DecodableType> ContentReplicationRequest()
    {
        return mClusterTester.Invoke(Commands::ContentReplicationRequest::Type{});
    }

    ClusterTester::InvokeResult<DataModel::NullObjectType> PlayPreset(uint8_t presetId)
    {
        Commands::PlayPreset::Type request;
        request.presetID = presetId;
        return mClusterTester.Invoke(request);
    }

    MockContentLauncherDelegate mDelegate;
    ContentLaunchCluster mCluster{ kTestEndpointId, mDelegate };
    ClusterTester mClusterTester{ mCluster };
};

/// Same fixture, with a delegate that only implements the pure virtual methods.
struct TestContentLaunchClusterDelegateDefaults : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    MinimalContentLauncherDelegate mDelegate;
    ContentLaunchCluster mCluster{ kTestEndpointId, mDelegate };
    ClusterTester mClusterTester{ mCluster };
};

// ---------------------------------------------------------------------------------------------
// Attributes

TEST_F(TestContentLaunchCluster, AttributeListFollowsFeatureMap)
{
    mDelegate.featureMap = 0;
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster, std::vector<DataModel::AttributeEntry>{}));

    mDelegate.featureMap = to_underlying(Feature::kContentSearch);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster, std::vector<DataModel::AttributeEntry>{}));

    mDelegate.featureMap = to_underlying(Feature::kURLPlayback);
    EXPECT_TRUE(IsAttributesListEqualTo(
        mCluster, { Attributes::AcceptHeader::kMetadataEntry, Attributes::SupportedStreamingProtocols::kMetadataEntry }));

    mDelegate.featureMap = to_underlying(Feature::kContentReplication);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster, { Attributes::Movable::kMetadataEntry }));

    mDelegate.featureMap = to_underlying(Feature::kPresets);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster, { Attributes::Presets::kMetadataEntry }));

    mDelegate.featureMap = kAllFeatures;
    EXPECT_TRUE(
        IsAttributesListEqualTo(mCluster,
                                { Attributes::AcceptHeader::kMetadataEntry, Attributes::SupportedStreamingProtocols::kMetadataEntry,
                                  Attributes::Movable::kMetadataEntry, Attributes::Presets::kMetadataEntry }));
}

TEST_F(TestContentLaunchCluster, ReadClusterRevisionIsTheSdkRevision)
{
    uint16_t clusterRevision = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision));
    EXPECT_EQ(clusterRevision, ContentLauncher::kRevision);
}

TEST_F(TestContentLaunchCluster, ReadFeatureMapFromDelegate)
{
    const uint32_t kExpectedFeatureMaps[] = { 0, to_underlying(Feature::kURLPlayback), kAllFeatures };

    for (uint32_t expected : kExpectedFeatureMaps)
    {
        mDelegate.featureMap             = expected;
        mDelegate.lastFeatureMapEndpoint = kInvalidEndpointId;

        uint32_t featureMap = 0xFFFFFFFF;
        ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap));
        EXPECT_EQ(featureMap, expected);
        EXPECT_EQ(mDelegate.lastFeatureMapEndpoint, kTestEndpointId);
    }
}

TEST_F(TestContentLaunchCluster, DelegateHasFeatureUsesFeatureMap)
{
    mDelegate.featureMap = to_underlying(Feature::kPresets);

    EXPECT_TRUE(mDelegate.HasFeature(kTestEndpointId, Feature::kPresets));
    EXPECT_FALSE(mDelegate.HasFeature(kTestEndpointId, Feature::kContentSearch));
    EXPECT_FALSE(mDelegate.HasFeature(kTestEndpointId, Feature::kURLPlayback));
}

TEST_F(TestContentLaunchCluster, ReadAcceptHeaderFromDelegate)
{
    mDelegate.acceptHeaders = { "video/mp4", "application/dash+xml" };

    Attributes::AcceptHeader::TypeInfo::DecodableType acceptHeader;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AcceptHeader::Id, acceptHeader));

    std::vector<std::string> decoded;
    auto iter = acceptHeader.begin();
    while (iter.Next())
    {
        decoded.push_back(ToString(iter.GetValue()));
    }
    ASSERT_SUCCESS(iter.GetStatus());
    EXPECT_EQ(decoded, mDelegate.acceptHeaders);
}

TEST_F(TestContentLaunchCluster, ReadEmptyAcceptHeaderFromDelegate)
{
    Attributes::AcceptHeader::TypeInfo::DecodableType acceptHeader;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AcceptHeader::Id, acceptHeader));

    size_t count = 0;
    ASSERT_SUCCESS(acceptHeader.ComputeSize(&count));
    EXPECT_EQ(count, 0u);
}

TEST_F(TestContentLaunchCluster, ReadSupportedStreamingProtocolsFromDelegate)
{
    const uint32_t kDashAndHls = to_underlying(SupportedProtocolsBitmap::kDash) | to_underlying(SupportedProtocolsBitmap::kHls);

    for (uint32_t expected : { static_cast<uint32_t>(0), to_underlying(SupportedProtocolsBitmap::kHls), kDashAndHls })
    {
        mDelegate.streamingProtocols = expected;

        Attributes::SupportedStreamingProtocols::TypeInfo::DecodableType protocols;
        ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::SupportedStreamingProtocols::Id, protocols));
        EXPECT_EQ(protocols.Raw(), expected);
    }
}

TEST_F(TestContentLaunchCluster, ReadMovableFromDelegate)
{
    for (bool expected : { true, false })
    {
        mDelegate.movable = expected;

        bool movable = !expected;
        ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Movable::Id, movable));
        EXPECT_EQ(movable, expected);
    }
}

TEST_F(TestContentLaunchCluster, ReadPresetsFromDelegate)
{
    mDelegate.presets = { { 1, "News" }, { 7, "Sports" } };

    Attributes::Presets::TypeInfo::DecodableType presets;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Presets::Id, presets));

    std::vector<Preset> decoded;
    auto iter = presets.begin();
    while (iter.Next())
    {
        const Structs::ContentPresetStruct::DecodableType & entry = iter.GetValue();
        decoded.push_back({ entry.presetID, ToString(entry.presetName) });
    }
    ASSERT_SUCCESS(iter.GetStatus());

    ASSERT_EQ(decoded.size(), 2u);
    EXPECT_EQ(decoded[0].id, 1);
    EXPECT_EQ(decoded[0].name, "News");
    EXPECT_EQ(decoded[1].id, 7);
    EXPECT_EQ(decoded[1].name, "Sports");
}

// Attributes whose feature is not enabled are not part of the attribute list, so the data model rejects reads of them.
TEST_F(TestContentLaunchCluster, ReadAttributeOfDisabledFeatureIsUnsupported)
{
    mDelegate.featureMap = to_underlying(Feature::kContentSearch);

    Attributes::AcceptHeader::TypeInfo::DecodableType acceptHeader;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::AcceptHeader::Id, acceptHeader).GetStatusCode().GetStatus(),
              Status::UnsupportedAttribute);

    bool movable = false;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::Movable::Id, movable).GetStatusCode().GetStatus(),
              Status::UnsupportedAttribute);
}

// ReadAttribute is only called for attributes in the attribute list, so the `default:` branch is not reachable
// through ClusterTester. Exercise it directly with an attribute id the cluster does not define.
TEST_F(TestContentLaunchCluster, ReadUnknownAttributeReturnsUnsupportedAttribute)
{
    ReadOperation readOperation(kTestEndpointId, ContentLauncher::Id, 0xFFF0);
    const Access::SubjectDescriptor subjectDescriptor = mClusterTester.GetCommandHandler().GetSubjectDescriptor();
    readOperation.SetSubjectDescriptor(subjectDescriptor);

    std::unique_ptr<AttributeValueEncoder> encoder = readOperation.StartEncoding();
    DataModel::ActionReturnStatus status           = mCluster.ReadAttribute(readOperation.GetRequest(), *encoder);
    EXPECT_EQ(status.GetStatusCode().GetStatus(), Status::UnsupportedAttribute);
}

TEST_F(TestContentLaunchCluster, NotifyChangedReportsOnlyTheGivenAttribute)
{
    struct Notifier
    {
        AttributeId attributeId;
        void (ContentLaunchCluster::*notify)();
    };
    const Notifier kNotifiers[] = {
        { Attributes::AcceptHeader::Id, &ContentLaunchCluster::NotifyAcceptHeaderChanged },
        { Attributes::SupportedStreamingProtocols::Id, &ContentLaunchCluster::NotifySupportedStreamingProtocolsChanged },
        { Attributes::Movable::Id, &ContentLaunchCluster::NotifyMovableChanged },
        { Attributes::Presets::Id, &ContentLaunchCluster::NotifyPresetsChanged },
    };

    for (const Notifier & notifier : kNotifiers)
    {
        mClusterTester.GetDirtyList().clear();
        const DataVersion initialVersion = CurrentDataVersion();

        (mCluster.*notifier.notify)();

        EXPECT_NE(CurrentDataVersion(), initialVersion);
        EXPECT_EQ(mClusterTester.GetDirtyList().size(), 1u);
        EXPECT_TRUE(mClusterTester.IsAttributeDirty(notifier.attributeId));
    }
}

TEST_F(TestContentLaunchClusterDelegateDefaults, DefaultMovableIsFalseAndPresetsIsEmpty)
{
    bool movable = true;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Movable::Id, movable));
    EXPECT_FALSE(movable);

    Attributes::Presets::TypeInfo::DecodableType presets;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Presets::Id, presets));
    size_t count = 1;
    ASSERT_SUCCESS(presets.ComputeSize(&count));
    EXPECT_EQ(count, 0u);
}

// ---------------------------------------------------------------------------------------------
// Command lists

TEST_F(TestContentLaunchCluster, CommandListsFollowFeatureMap)
{
    mDelegate.featureMap = 0;
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster, std::vector<DataModel::AcceptedCommandEntry>{}));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, std::vector<CommandId>{}));

    mDelegate.featureMap = to_underlying(Feature::kContentSearch);
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster, { Commands::LaunchContent::kMetadataEntry }));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::LauncherResponse::Id }));

    mDelegate.featureMap = to_underlying(Feature::kURLPlayback);
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster, { Commands::LaunchURL::kMetadataEntry }));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::LauncherResponse::Id }));

    mDelegate.featureMap = to_underlying(Feature::kContentSearch) | to_underlying(Feature::kURLPlayback);
    EXPECT_TRUE(
        IsAcceptedCommandsListEqualTo(mCluster, { Commands::LaunchContent::kMetadataEntry, Commands::LaunchURL::kMetadataEntry }));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::LauncherResponse::Id }));

    mDelegate.featureMap = to_underlying(Feature::kContentReplication);
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster, { Commands::ContentReplicationRequest::kMetadataEntry }));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::ContentReplicationResponse::Id }));

    mDelegate.featureMap = to_underlying(Feature::kPresets);
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster, { Commands::PlayPreset::kMetadataEntry }));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, std::vector<CommandId>{}));

    mDelegate.featureMap = kAllFeatures;
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster,
                                              { Commands::LaunchContent::kMetadataEntry, Commands::LaunchURL::kMetadataEntry,
                                                Commands::ContentReplicationRequest::kMetadataEntry,
                                                Commands::PlayPreset::kMetadataEntry }));
    EXPECT_TRUE(
        IsGeneratedCommandsListEqualTo(mCluster, { Commands::LauncherResponse::Id, Commands::ContentReplicationResponse::Id }));
}

// Commands whose feature is not enabled are not accepted, so the data model rejects them before the delegate is involved.
TEST_F(TestContentLaunchCluster, CommandOfDisabledFeatureIsUnsupported)
{
    mDelegate.featureMap = to_underlying(Feature::kContentSearch);

    EXPECT_EQ(LaunchUrl("https://example.com/content").GetStatusCode(), ClusterStatusCode(Status::UnsupportedCommand));
    EXPECT_EQ(ContentReplicationRequest().GetStatusCode(), ClusterStatusCode(Status::UnsupportedCommand));
    EXPECT_EQ(PlayPreset(1).GetStatusCode(), ClusterStatusCode(Status::UnsupportedCommand));

    EXPECT_EQ(mDelegate.launchUrlCount, 0u);
    EXPECT_EQ(mDelegate.contentReplicationCount, 0u);
    EXPECT_EQ(mDelegate.playPresetCount, 0u);
}

// ---------------------------------------------------------------------------------------------
// LaunchContent

TEST_F(TestContentLaunchCluster, LaunchContentForwardsArgumentsAndReturnsDelegateResponse)
{
    Structs::ParameterStruct::Type parameters[] = {
        { ParameterEnum::kActor, "Gaby Hoffman"_span },
        { ParameterEnum::kGenre, "Drama"_span },
    };
    Structs::PlaybackPreferencesStruct::Type preferences;
    preferences.playbackPosition = 12345;

    Commands::LaunchContent::Type request;
    request.search.parameterList = DataModel::List<const Structs::ParameterStruct::Type>(parameters);
    request.autoPlay             = true;
    request.data.SetValue("app-data"_span);
    request.playbackPreferences.SetValue(preferences);
    request.useCurrentContext.SetValue(false);

    mDelegate.lastUseCurrentContext = true;
    mDelegate.launcherStatus        = StatusEnum::kAuthFailed;

    auto result = LaunchContent(request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    EXPECT_EQ(result.response->status, StatusEnum::kAuthFailed);
    ASSERT_TRUE(result.response->data.HasValue());
    EXPECT_EQ(ToString(result.response->data.Value()), "launched");

    EXPECT_EQ(mDelegate.launchContentCount, 1u);
    EXPECT_TRUE(mDelegate.lastAutoplay);
    EXPECT_EQ(mDelegate.lastData, "app-data");
    EXPECT_FALSE(mDelegate.lastUseCurrentContext);
    ASSERT_TRUE(mDelegate.lastPlaybackPosition.HasValue());
    EXPECT_EQ(mDelegate.lastPlaybackPosition.Value(), 12345u);
    ASSERT_EQ(mDelegate.lastParameters.size(), 2u);
    EXPECT_EQ(mDelegate.lastParameters[0].type, ParameterEnum::kActor);
    EXPECT_EQ(mDelegate.lastParameters[0].value, "Gaby Hoffman");
    EXPECT_EQ(mDelegate.lastParameters[1].type, ParameterEnum::kGenre);
    EXPECT_EQ(mDelegate.lastParameters[1].value, "Drama");
}

// Absent optional fields reach the delegate as an empty Data string, no PlaybackPreferences and UseCurrentContext true.
TEST_F(TestContentLaunchCluster, LaunchContentWithoutOptionalFields)
{
    Commands::LaunchContent::Type request;
    request.autoPlay = false;

    auto result = LaunchContent(request);
    ASSERT_TRUE(result.IsSuccess());

    EXPECT_EQ(mDelegate.launchContentCount, 1u);
    EXPECT_FALSE(mDelegate.lastAutoplay);
    EXPECT_TRUE(mDelegate.lastData.empty());
    EXPECT_TRUE(mDelegate.lastUseCurrentContext);
    EXPECT_FALSE(mDelegate.lastPlaybackPosition.HasValue());
    EXPECT_TRUE(mDelegate.lastParameters.empty());
}

TEST_F(TestContentLaunchCluster, LaunchContentReturnsDelegateStatus)
{
    mDelegate.reply         = MockContentLauncherDelegate::Reply::kStatus;
    mDelegate.failureStatus = Status::InvalidInState;

    auto result = LaunchContent(Commands::LaunchContent::Type{});
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_EQ(mClusterTester.GetCommandHandler().GetStatuses().size(), 1u);
}

// A delegate that returns without answering must still produce exactly one status for the command.
TEST_F(TestContentLaunchCluster, LaunchContentWithoutDelegateAnswerReturnsFailure)
{
    mDelegate.reply = MockContentLauncherDelegate::Reply::kNothing;

    auto result = LaunchContent(Commands::LaunchContent::Type{});
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasStatus());
    EXPECT_EQ(mDelegate.launchContentCount, 1u);
}

// ---------------------------------------------------------------------------------------------
// LaunchURL

TEST_F(TestContentLaunchCluster, LaunchUrlForwardsArgumentsAndReturnsDelegateResponse)
{
    Structs::BrandingInformationStruct::Type branding;
    branding.providerName = "Provider"_span;

    Commands::LaunchURL::Type request;
    request.contentURL = "https://example.com/content"_span;
    request.displayString.SetValue("Now playing"_span);
    request.brandingInformation.SetValue(branding);
    request.queueType.SetValue(DataModel::MakeNullable(QueueTypeEnum::kNext));

    auto result = LaunchUrl(request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    EXPECT_EQ(result.response->status, StatusEnum::kSuccess);

    // A delegate that only implements the three-field HandleLaunchUrl still receives those fields.
    EXPECT_EQ(mDelegate.launchUrlCount, 1u);
    EXPECT_EQ(mDelegate.lastContentUrl, "https://example.com/content");
    EXPECT_EQ(mDelegate.lastDisplayString, "Now playing");
    EXPECT_EQ(mDelegate.lastProviderName, "Provider");
}

// Absent DisplayString and BrandingInformation are forwarded as empty values.
TEST_F(TestContentLaunchCluster, LaunchUrlWithoutOptionalFields)
{
    auto result = LaunchUrl("https://example.com/content");
    ASSERT_TRUE(result.IsSuccess());

    EXPECT_EQ(mDelegate.launchUrlCount, 1u);
    EXPECT_EQ(mDelegate.lastContentUrl, "https://example.com/content");
    EXPECT_TRUE(mDelegate.lastDisplayString.empty());
    EXPECT_TRUE(mDelegate.lastProviderName.empty());
}

// A delegate that supports ContentQueueing overrides HandleLaunchUrlRequest and sees the queueing fields;
// the three-field HandleLaunchUrl is not involved.
TEST_F(TestContentLaunchCluster, LaunchUrlRequestOverrideReceivesQueueingFields)
{
    class QueueingDelegate : public MockContentLauncherDelegate
    {
    public:
        void HandleLaunchUrlRequest(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                                    const Commands::LaunchURL::DecodableType & request) override
        {
            requestCount++;
            contentUrl      = ToString(request.contentURL);
            queueType       = request.queueType;
            offsetMillisecs = request.offsetMillisecs;
            EXPECT_SUCCESS(helper.Success());
        }

        size_t requestCount = 0;
        std::string contentUrl;
        Optional<DataModel::Nullable<QueueTypeEnum>> queueType;
        Optional<DataModel::Nullable<uint32_t>> offsetMillisecs;
    };

    QueueingDelegate delegate;
    ContentLaunchCluster cluster(kTestEndpointId, delegate);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));

    Commands::LaunchURL::Type request;
    request.contentURL = "https://example.com/content"_span;
    request.queueType.SetValue(DataModel::MakeNullable(QueueTypeEnum::kLast));
    request.offsetMillisecs.SetValue(DataModel::MakeNullable(static_cast<uint32_t>(5000)));

    auto result = tester.Invoke(request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Success));

    EXPECT_EQ(delegate.requestCount, 1u);
    EXPECT_EQ(delegate.launchUrlCount, 0u);
    EXPECT_EQ(delegate.contentUrl, "https://example.com/content");
    ASSERT_TRUE(delegate.queueType.HasValue());
    EXPECT_EQ(delegate.queueType.Value().Value(), QueueTypeEnum::kLast);
    ASSERT_TRUE(delegate.offsetMillisecs.HasValue());
    EXPECT_EQ(delegate.offsetMillisecs.Value().Value(), 5000u);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestContentLaunchCluster, LaunchUrlReturnsDelegateStatus)
{
    mDelegate.reply         = MockContentLauncherDelegate::Reply::kStatus;
    mDelegate.failureStatus = Status::ConstraintError;

    auto result = LaunchUrl("https://example.com/content");
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_EQ(mClusterTester.GetCommandHandler().GetStatuses().size(), 1u);
}

TEST_F(TestContentLaunchCluster, LaunchUrlWithoutDelegateAnswerReturnsFailure)
{
    mDelegate.reply = MockContentLauncherDelegate::Reply::kNothing;

    auto result = LaunchUrl("https://example.com/content");
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasStatus());
    EXPECT_EQ(mDelegate.launchUrlCount, 1u);
}

// ---------------------------------------------------------------------------------------------
// ContentReplicationRequest

TEST_F(TestContentLaunchCluster, ContentReplicationRequestReturnsDelegateResponse)
{
    mDelegate.replicationStatus = StatusEnum::kReplicationNotAllowed;

    auto result = ContentReplicationRequest();
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    EXPECT_EQ(result.response->status, StatusEnum::kReplicationNotAllowed);
    EXPECT_EQ(mDelegate.contentReplicationCount, 1u);
}

TEST_F(TestContentLaunchCluster, ContentReplicationRequestReturnsDelegateStatus)
{
    mDelegate.reply         = MockContentLauncherDelegate::Reply::kStatus;
    mDelegate.failureStatus = Status::Busy;

    auto result = ContentReplicationRequest();
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Busy));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
}

TEST_F(TestContentLaunchCluster, ContentReplicationRequestWithoutDelegateAnswerReturnsFailure)
{
    mDelegate.reply = MockContentLauncherDelegate::Reply::kNothing;

    auto result = ContentReplicationRequest();
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasStatus());
    EXPECT_EQ(mDelegate.contentReplicationCount, 1u);
}

TEST_F(TestContentLaunchCluster, ContentReplicationRequestRejectsMalformedPayload)
{
    uint8_t buffer[16];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    ASSERT_SUCCESS(writer.Put(TLV::AnonymousTag(), static_cast<uint32_t>(42)));
    ASSERT_SUCCESS(writer.Finalize());

    TLV::TLVReader reader;
    reader.Init(buffer, writer.GetLengthWritten());
    ASSERT_SUCCESS(reader.Next());

    const Access::SubjectDescriptor subjectDescriptor = mClusterTester.GetCommandHandler().GetSubjectDescriptor();
    const DataModel::InvokeRequest invokeRequest({ kTestEndpointId, ContentLauncher::Id, Commands::ContentReplicationRequest::Id },
                                                 subjectDescriptor);

    auto result = mCluster.InvokeCommand(invokeRequest, reader, &mClusterTester.GetCommandHandler());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->GetUnderlyingError(), CHIP_IM_GLOBAL_STATUS(InvalidCommand));
    EXPECT_EQ(mDelegate.contentReplicationCount, 0u);
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
}

// Without an override there is no content to replicate, so the request is refused and,
// per the spec, ReplicationInfo is null rather than an empty Success.
TEST_F(TestContentLaunchClusterDelegateDefaults, ContentReplicationRequestIsNotSupported)
{
    auto result = mClusterTester.Invoke(Commands::ContentReplicationRequest::Type{});
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    EXPECT_EQ(result.response->status, StatusEnum::kReplicationNotSupported);
    ASSERT_TRUE(result.response->replicationInfo.HasValue());
    EXPECT_TRUE(result.response->replicationInfo.Value().IsNull());
}

// ---------------------------------------------------------------------------------------------
// PlayPreset

TEST_F(TestContentLaunchCluster, PlayPresetForwardsPresetIdAndReturnsDelegateStatus)
{
    auto result = PlayPreset(7);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Success));
    EXPECT_EQ(mDelegate.playPresetCount, 1u);
    EXPECT_EQ(mDelegate.lastPresetId, 7u);

    mDelegate.playPresetStatus = ClusterStatusCode::ClusterSpecificFailure(StatusEnum::kPresetNotFound);

    result = PlayPreset(200);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode::ClusterSpecificFailure(StatusEnum::kPresetNotFound));
    EXPECT_EQ(mDelegate.playPresetCount, 2u);
    EXPECT_EQ(mDelegate.lastPresetId, 200u);
}

// The default Presets list is empty, so no PresetID can match.
TEST_F(TestContentLaunchClusterDelegateDefaults, PlayPresetIsNotFound)
{
    Commands::PlayPreset::Type request;
    request.presetID = 1;

    auto result = mClusterTester.Invoke(request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode::ClusterSpecificFailure(StatusEnum::kPresetNotFound));
}

} // namespace
