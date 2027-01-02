/*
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

#include <app/clusters/target-navigator-server/TargetNavigatorCluster.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/TargetNavigator/Attributes.h>
#include <clusters/TargetNavigator/Commands.h>
#include <clusters/TargetNavigator/Metadata.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <string>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::TargetNavigator;
using namespace chip::Testing;

using Protocols::InteractionModel::ClusterStatusCode;
using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kTestEndpointId = 1;

class MockTargetNavigatorDelegate : public TargetNavigator::Delegate
{
public:
    enum class Reply
    {
        kResponse,
        kStatus,
        kNothing,
    };

    CHIP_ERROR HandleGetTargetList(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            uint8_t identifier = 1;
            for (const std::string & name : targets)
            {
                Structs::TargetInfoStruct::Type target;
                target.identifier = identifier++;
                target.name       = CharSpan(name.data(), name.size());
                ReturnErrorOnFailure(listEncoder.Encode(target));
            }
            return CHIP_NO_ERROR;
        });
    }

    uint8_t HandleGetCurrentTarget() override { return currentTarget; }

    void HandleNavigateTarget(CommandResponseHelper<Commands::NavigateTargetResponse::Type> & helper, const uint64_t & target,
                              const CharSpan & data) override
    {
        navigateCalls++;
        lastTarget = target;
        lastData.assign(data.data(), data.size());

        switch (reply)
        {
        case Reply::kResponse: {
            Commands::NavigateTargetResponse::Type response;
            response.status = responseStatus;
            response.data   = MakeOptional("response data"_span);
            EXPECT_SUCCESS(helper.Success(response));
            break;
        }
        case Reply::kStatus:
            EXPECT_SUCCESS(helper.Failure(Status::InvalidCommand));
            break;
        case Reply::kNothing:
            break;
        }
    }

    std::vector<std::string> targets{ "home", "search" };
    uint8_t currentTarget = 1;

    Reply reply               = Reply::kResponse;
    StatusEnum responseStatus = StatusEnum::kSuccess;

    unsigned navigateCalls = 0;
    uint64_t lastTarget    = 0;
    std::string lastData;
};

struct TestTargetNavigatorCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    MockTargetNavigatorDelegate mDelegate;
    TargetNavigatorCluster mCluster{ kTestEndpointId, mDelegate,
                                     TargetNavigatorCluster::Config{
                                         .optionalAttributes =
                                             TargetNavigatorCluster::OptionalAttributeSet().Set<Attributes::CurrentTarget::Id>(),
                                     } };
    ClusterTester mClusterTester{ mCluster };
};

TEST_F(TestTargetNavigatorCluster, AttributeListWithoutCurrentTarget)
{
    TargetNavigatorCluster cluster(kTestEndpointId, mDelegate);

    EXPECT_TRUE(IsAttributesListEqualTo(cluster, { Attributes::TargetList::kMetadataEntry }));
}

TEST_F(TestTargetNavigatorCluster, AttributeListWithCurrentTarget)
{
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        {
                                            Attributes::TargetList::kMetadataEntry,
                                            Attributes::CurrentTarget::kMetadataEntry,
                                        }));
}

TEST_F(TestTargetNavigatorCluster, CommandLists)
{
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster, { Commands::NavigateTarget::kMetadataEntry }));
    EXPECT_TRUE(IsGeneratedCommandsListEqualTo(mCluster, { Commands::NavigateTargetResponse::Id }));
}

TEST_F(TestTargetNavigatorCluster, ReadGlobalAttributes)
{
    uint16_t clusterRevision = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision));
    EXPECT_EQ(clusterRevision, TargetNavigator::kRevision);

    uint32_t featureMap = 1;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap, 0u);
}

TEST_F(TestTargetNavigatorCluster, ReadTargetListFromDelegate)
{
    Attributes::TargetList::TypeInfo::DecodableType targetList;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::TargetList::Id, targetList));

    std::vector<uint8_t> identifiers;
    std::vector<std::string> names;
    auto it = targetList.begin();
    while (it.Next())
    {
        identifiers.push_back(it.GetValue().identifier);
        names.emplace_back(it.GetValue().name.data(), it.GetValue().name.size());
    }
    ASSERT_SUCCESS(it.GetStatus());
    EXPECT_EQ(identifiers, (std::vector<uint8_t>{ 1, 2 }));
    EXPECT_EQ(names, mDelegate.targets);
}

TEST_F(TestTargetNavigatorCluster, ReadEmptyTargetList)
{
    mDelegate.targets.clear();

    Attributes::TargetList::TypeInfo::DecodableType targetList;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::TargetList::Id, targetList));

    size_t count = 1;
    ASSERT_SUCCESS(targetList.ComputeSize(&count));
    EXPECT_EQ(count, 0u);
}

TEST_F(TestTargetNavigatorCluster, ReadCurrentTargetFromDelegate)
{
    uint8_t currentTarget = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::CurrentTarget::Id, currentTarget));
    EXPECT_EQ(currentTarget, 1u);

    mDelegate.currentTarget = 2;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::CurrentTarget::Id, currentTarget));
    EXPECT_EQ(currentTarget, 2u);
}

TEST_F(TestTargetNavigatorCluster, NavigateTargetForwardsFieldsAndReturnsResponse)
{
    mDelegate.responseStatus = StatusEnum::kTargetNotFound;

    Commands::NavigateTarget::Type request;
    request.target = 2;
    request.data   = MakeOptional("request data"_span);

    auto result = mClusterTester.Invoke(request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    EXPECT_EQ(result.response->status, StatusEnum::kTargetNotFound);
    ASSERT_TRUE(result.response->data.HasValue());
    EXPECT_TRUE(result.response->data.Value().data_equal("response data"_span));

    EXPECT_EQ(mDelegate.navigateCalls, 1u);
    EXPECT_EQ(mDelegate.lastTarget, 2u);
    EXPECT_EQ(mDelegate.lastData, "request data");
}

TEST_F(TestTargetNavigatorCluster, NavigateTargetWithoutDataPassesEmptySpan)
{
    Commands::NavigateTarget::Type request;
    request.target = 1;

    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mDelegate.navigateCalls, 1u);
    EXPECT_TRUE(mDelegate.lastData.empty());
}

TEST_F(TestTargetNavigatorCluster, NavigateTargetReturnsDelegateStatus)
{
    mDelegate.reply = MockTargetNavigatorDelegate::Reply::kStatus;

    Commands::NavigateTarget::Type request;
    request.target = 1;

    auto result = mClusterTester.Invoke(request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_EQ(mClusterTester.GetCommandHandler().GetStatuses().size(), 1u);
}

// If the delegate doesn't answer, the cluster must still send exactly one status.
TEST_F(TestTargetNavigatorCluster, NavigateTargetWithoutDelegateAnswerReturnsFailure)
{
    mDelegate.reply = MockTargetNavigatorDelegate::Reply::kNothing;

    Commands::NavigateTarget::Type request;
    request.target = 1;

    auto result = mClusterTester.Invoke(request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasResponse());
    EXPECT_FALSE(mClusterTester.GetCommandHandler().HasStatus());
    EXPECT_EQ(mDelegate.navigateCalls, 1u);
}

TEST_F(TestTargetNavigatorCluster, NotifyAttributeChangedReportsCurrentTarget)
{
    const ConcreteClusterPath path(kTestEndpointId, TargetNavigator::Id);
    const DataVersion initialVersion = mCluster.GetDataVersion(path);
    EXPECT_FALSE(mClusterTester.IsAttributeDirty(Attributes::CurrentTarget::Id));

    mDelegate.currentTarget = 2;
    mCluster.NotifyAttributeChanged(Attributes::CurrentTarget::Id);

    EXPECT_TRUE(mClusterTester.IsAttributeDirty(Attributes::CurrentTarget::Id));
    EXPECT_NE(mCluster.GetDataVersion(path), initialVersion);
}

} // namespace
