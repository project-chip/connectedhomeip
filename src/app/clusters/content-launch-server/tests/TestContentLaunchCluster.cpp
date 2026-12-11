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
#include <clusters/ContentLauncher/Enums.h>
#include <clusters/ContentLauncher/Metadata.h>
#include <clusters/ContentLauncher/Structs.h>
#include <lib/support/Span.h>

#include <memory>
#include <string>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ContentLauncher;
using namespace chip::Testing;

using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kTestEndpointId = 1;

constexpr uint32_t kAllFeatures = to_underlying(Feature::kContentSearch) | to_underlying(Feature::kURLPlayback) |
    to_underlying(Feature::kAdvancedSeek) | to_underlying(Feature::kTextTracks) | to_underlying(Feature::kAudioTracks) |
    to_underlying(Feature::kContentReplication) | to_underlying(Feature::kContentQueueing) | to_underlying(Feature::kPresets);

struct Preset
{
    uint8_t id;
    std::string name;
};

class MockContentLauncherDelegate : public ContentLauncher::Delegate
{
public:
    void HandleLaunchContent(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                             const DataModel::DecodableList<Parameter> & parameterList, bool autoplay, const CharSpan & data,
                             const Optional<PlaybackPreferences> playbackPreferences, bool useCurrentContext) override
    {}

    void HandleLaunchUrl(CommandResponseHelper<Commands::LauncherResponse::Type> & helper, const CharSpan & contentUrl,
                         const CharSpan & displayString, const BrandingInformation & brandingInformation) override
    {}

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

    uint32_t featureMap         = kAllFeatures;
    uint32_t streamingProtocols = 0;
    bool movable                = false;
    std::vector<std::string> acceptHeaders;
    std::vector<Preset> presets;
    EndpointId lastFeatureMapEndpoint = kInvalidEndpointId;
};

struct TestContentLaunchCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    DataVersion CurrentDataVersion() { return mCluster.GetDataVersion(mCluster.GetPaths()[0]); }

    MockContentLauncherDelegate mDelegate;
    ContentLaunchCluster mCluster{ kTestEndpointId, mDelegate };
    ClusterTester mClusterTester{ mCluster };
};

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
        decoded.emplace_back(iter.GetValue().data(), iter.GetValue().size());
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
        decoded.push_back({ entry.presetID, std::string(entry.presetName.data(), entry.presetName.size()) });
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

} // namespace
