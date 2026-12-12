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

#include <app-common/zap-generated/cluster-objects.h>
#include <app/AttributeAccessInterfaceRegistry.h>
#include <app/AttributeValueEncoder.h>
#include <app/MessageDef/AttributeReportIBs.h>
#include <app/clusters/content-control-server/content-control-delegate.h>
#include <app/clusters/content-control-server/content-control-server.h>
#include <app/tests/test-ember-api.h>
#include <lib/support/CHIPMem.h>
#include <pw_unit_test/framework.h>

#include <string>
#include <vector>

void MatterContentControlPluginServerInitCallback();
void MatterContentControlPluginServerShutdownCallback();

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::ContentControl;

namespace {

constexpr EndpointId kTestEndpointId = 1;

CHIP_ERROR EncodeRatings(AttributeValueEncoder & aEncoder, const std::vector<CharSpan> & ratings)
{
    return aEncoder.EncodeList([&ratings](const auto & encoder) -> CHIP_ERROR {
        for (const CharSpan & rating : ratings)
        {
            Structs::RatingNameStruct::Type entry;
            entry.ratingName = rating;
            ReturnErrorOnFailure(encoder.Encode(entry));
        }
        return CHIP_NO_ERROR;
    });
}

class FakeContentControlDelegate : public Delegate
{
public:
    bool HandleGetEnabled() override { return true; }
    CHIP_ERROR HandleGetOnDemandRatings(AttributeValueEncoder & aEncoder) override
    {
        return EncodeRatings(aEncoder, mOnDemandRatings);
    }
    CharSpan HandleGetOnDemandRatingThreshold() override { return CharSpan(); }
    CHIP_ERROR HandleGetScheduledContentRatings(AttributeValueEncoder & aEncoder) override
    {
        return EncodeRatings(aEncoder, mScheduledContentRatings);
    }
    CharSpan HandleGetScheduledContentRatingThreshold() override { return CharSpan(); }
    uint32_t HandleGetScreenDailyTime() override { return 0; }
    uint32_t HandleGetRemainingScreenTime() override { return 0; }
    bool HandleGetBlockUnrated() override { return false; }

    void HandleUpdatePIN(CharSpan, CharSpan) override {}
    void HandleResetPIN(CommandResponseHelper<Commands::ResetPINResponse::Type> &) override {}
    void HandleEnable() override {}
    void HandleDisable() override {}
    void HandleAddBonusTime(Optional<CharSpan>, uint32_t) override {}
    void HandleSetScreenDailyTime(uint32_t) override {}
    void HandleBlockUnratedContent() override {}
    void HandleUnblockUnratedContent() override {}
    void HandleSetOnDemandRatingThreshold(CharSpan) override {}
    void HandleSetScheduledContentRatingThreshold(CharSpan) override {}

    uint32_t GetFeatureMap(EndpointId) override { return 0; }

    std::vector<CharSpan> mOnDemandRatings         = { "G"_span, "PG"_span };
    std::vector<CharSpan> mScheduledContentRatings = { "TV-Y"_span };
};

class TestContentControlCluster : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void SetUp() override
    {
        chip::Testing::numEndpoints = kTestEndpointId + 1;
        SetDefaultDelegate(kTestEndpointId, &mDelegate);
        MatterContentControlPluginServerInitCallback();
    }

    void TearDown() override
    {
        MatterContentControlPluginServerShutdownCallback();
        SetDefaultDelegate(kTestEndpointId, nullptr);
    }

protected:
    FakeContentControlDelegate mDelegate;
};

// Reads a list of RatingNameStruct through the cluster's registered AttributeAccessInterface and
// returns the rating names.
CHIP_ERROR ReadRatingNames(AttributeId attributeId, std::vector<std::string> & outNames)
{
    AttributeAccessInterface * attrAccess = AttributeAccessInterfaceRegistry::Instance().Get(kTestEndpointId, Id);
    VerifyOrReturnError(attrAccess != nullptr, CHIP_ERROR_NOT_FOUND);

    uint8_t buf[256];
    TLV::TLVWriter writer;
    writer.Init(buf);

    AttributeReportIBs::Builder builder;
    ReturnErrorOnFailure(builder.Init(&writer));

    ConcreteAttributePath path(kTestEndpointId, Id, attributeId);
    ConcreteReadAttributePath readPath(path);
    chip::DataVersion dataVersion(0);
    Access::SubjectDescriptor subjectDescriptor;
    AttributeValueEncoder encoder(builder, subjectDescriptor, path, dataVersion);

    ReturnErrorOnFailure(attrAccess->Read(readPath, encoder));
    VerifyOrReturnError(encoder.TriedEncode(), CHIP_ERROR_INCORRECT_STATE);
    builder.EndOfContainer();
    ReturnErrorOnFailure(writer.Finalize());

    TLV::TLVReader reader;
    reader.Init(buf, writer.GetLengthWritten());

    TLV::TLVReader attrReportsReader;
    TLV::TLVReader attrReportReader;
    TLV::TLVReader attrDataReader;

    ReturnErrorOnFailure(reader.Next());
    ReturnErrorOnFailure(reader.OpenContainer(attrReportsReader));
    ReturnErrorOnFailure(attrReportsReader.Next());
    ReturnErrorOnFailure(attrReportsReader.OpenContainer(attrReportReader));
    ReturnErrorOnFailure(attrReportReader.Next());
    ReturnErrorOnFailure(attrReportReader.OpenContainer(attrDataReader));

    // Skip to the Data tag (context tag 2) within AttributeDataIB.
    ReturnErrorOnFailure(attrDataReader.Next());
    while (!(TLV::IsContextTag(attrDataReader.GetTag()) && TLV::TagNumFromTag(attrDataReader.GetTag()) == 2))
    {
        ReturnErrorOnFailure(attrDataReader.Next());
    }

    DataModel::DecodableList<Structs::RatingNameStruct::DecodableType> ratings;
    ReturnErrorOnFailure(ratings.Decode(attrDataReader));

    outNames.clear();
    auto iter = ratings.begin();
    while (iter.Next())
    {
        const CharSpan & name = iter.GetValue().ratingName;
        outNames.emplace_back(name.data(), name.size());
    }
    return iter.GetStatus();
}

} // namespace

TEST_F(TestContentControlCluster, OnDemandRatingsAreReadAsAListFromTheDelegate)
{
    std::vector<std::string> names;
    ASSERT_EQ(ReadRatingNames(Attributes::OnDemandRatings::Id, names), CHIP_NO_ERROR);
    EXPECT_EQ(names, (std::vector<std::string>{ "G", "PG" }));
}

TEST_F(TestContentControlCluster, ScheduledContentRatingsAreReadAsAListFromTheDelegate)
{
    std::vector<std::string> names;
    ASSERT_EQ(ReadRatingNames(Attributes::ScheduledContentRatings::Id, names), CHIP_NO_ERROR);
    EXPECT_EQ(names, (std::vector<std::string>{ "TV-Y" }));
}

TEST_F(TestContentControlCluster, RatingsReadAsEmptyListsWithoutADelegate)
{
    SetDefaultDelegate(kTestEndpointId, nullptr);

    std::vector<std::string> names{ "stale" };
    ASSERT_EQ(ReadRatingNames(Attributes::OnDemandRatings::Id, names), CHIP_NO_ERROR);
    EXPECT_TRUE(names.empty());

    names = { "stale" };
    ASSERT_EQ(ReadRatingNames(Attributes::ScheduledContentRatings::Id, names), CHIP_NO_ERROR);
    EXPECT_TRUE(names.empty());
}
