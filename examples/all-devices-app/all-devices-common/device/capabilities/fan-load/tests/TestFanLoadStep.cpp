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

#include <device/types/fan/impl/LoggingFan.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/FanControl/Attributes.h>
#include <clusters/FanControl/Commands.h>
#include <clusters/FanControl/Enums.h>
#include <clusters/FanControl/Ids.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Ids.h>
#include <credentials/GroupDataProviderImpl.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/support/ReadOnlyBuffer.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::FanControl;
using namespace chip::Testing;

namespace {

constexpr EndpointId kEndpoint = 1;

bool HasServerCluster(CodeDrivenDataModelProvider & provider, EndpointId endpoint, ClusterId cluster)
{
    ReadOnlyBufferBuilder<DataModel::ServerClusterEntry> builder;
    if (provider.ServerClusters(endpoint, builder) != CHIP_NO_ERROR)
    {
        return false;
    }
    for (const auto & entry : builder.TakeBuffer())
    {
        if (entry.clusterId == cluster)
        {
            return true;
        }
    }
    return false;
}

// LoggingFan keeps FanLoad::Register/Unregister protected, so the test exposes them on a subclass.
class TestLoggingFan : public LoggingFan
{
public:
    using FanLoad::Register;
    using FanLoad::Unregister;
    using LoggingFan::LoggingFan;
};

// A fan with only the STEP feature: a two-level ladder with steps 0 and 100. The boundary
// semantics of LoggingFanDelegate::HandleStep's non-MultiSpeed path mirror the sequences
// TC_FAN_3_5 runs for a fan without MultiSpeed.
class TestFanLoadStep : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext())); }

    void TearDown() override { EXPECT_SUCCESS(mProvider.Shutdown()); }

    static bool Step(ClusterTester & tester, bool increase, bool wrap, bool lowestOff)
    {
        const Commands::Step::Type step{ .direction = increase ? StepDirectionEnum::kIncrease : StepDirectionEnum::kDecrease,
                                         .wrap      = chip::MakeOptional(wrap),
                                         .lowestOff = chip::MakeOptional(lowestOff) };
        return tester.Invoke(Commands::Step::Id, step).IsSuccess();
    }

protected:
    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
};

TEST_F(TestFanLoadStep, BoundarySemanticsWithoutMultiSpeed)
{
    TestLoggingFan fan(FanLoad::Context{
        .groupDataProvider   = mGroupDataProvider,
        .timerDelegate       = mTimerDelegate,
        .includeOnOffCluster = false,
        // Only the Step feature, so the non-MultiSpeed branch of HandleStep runs.
        .fanControl = FanLoad::FanControlConfig{ .step = true },
    });
    ASSERT_SUCCESS(fan.Register(kEndpoint, mProvider));
    auto & cluster = fan.FanControlCluster();
    ClusterTester tester(cluster);

    // Increase from Off lands on the top of the ladder.
    EXPECT_TRUE(Step(tester, /* increase */ true, /* wrap */ false, /* lowestOff */ false));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(100));

    // Increase at the top without wrap is a no-op.
    EXPECT_TRUE(Step(tester, true, false, false));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(100));

    // Decrease without LowestOff stays at 100: it is the lowest nonzero step of a two-level fan.
    EXPECT_TRUE(Step(tester, false, false, false));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(100));

    // ... and wrapping at that boundary still lands on 100.
    EXPECT_TRUE(Step(tester, false, true, false));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(100));

    // Increase at the top wraps to Off with LowestOff.
    EXPECT_TRUE(Step(tester, true, true, true));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(0));

    // Decrease from the top with LowestOff goes to Off, and steps at Off keep it there without wrap.
    EXPECT_TRUE(Step(tester, false, false, true));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(0));
    EXPECT_TRUE(Step(tester, false, false, true));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(0));

    // Decrease at Off with LowestOff wraps back to the top.
    EXPECT_TRUE(Step(tester, false, true, true));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(100));

    // A mid-range setting steps straight to the boundary in the requested direction.
    EXPECT_EQ(tester.WriteAttribute(Attributes::PercentSetting::Id, static_cast<uint8_t>(50)), CHIP_NO_ERROR);
    EXPECT_TRUE(Step(tester, false, false, true));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(0));

    EXPECT_EQ(tester.WriteAttribute(Attributes::PercentSetting::Id, static_cast<uint8_t>(50)), CHIP_NO_ERROR);
    EXPECT_TRUE(Step(tester, true, false, false));
    EXPECT_EQ(cluster.GetPercentSetting(), DataModel::MakeNullable<uint8_t>(100));

    fan.Unregister(mProvider);
}

TEST_F(TestFanLoadStep, OmitsGroupsClusterWhenDisabled)
{
    TestLoggingFan fan(FanLoad::Context{
        .groupDataProvider    = mGroupDataProvider,
        .timerDelegate        = mTimerDelegate,
        .includeOnOffCluster  = false,
        .includeGroupsCluster = false,
    });
    ASSERT_SUCCESS(fan.Register(kEndpoint, mProvider));

    EXPECT_EQ(fan.GroupsCluster(), nullptr);
    EXPECT_FALSE(HasServerCluster(mProvider, kEndpoint, Groups::Id));
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, FanControl::Id));
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, Identify::Id));

    fan.Unregister(mProvider);
    EXPECT_FALSE(HasServerCluster(mProvider, kEndpoint, FanControl::Id));
    EXPECT_FALSE(HasServerCluster(mProvider, kEndpoint, Identify::Id));
}

TEST_F(TestFanLoadStep, IncludesGroupsClusterByDefault)
{
    TestLoggingFan fan(FanLoad::Context{
        .groupDataProvider   = mGroupDataProvider,
        .timerDelegate       = mTimerDelegate,
        .includeOnOffCluster = false,
    });
    ASSERT_SUCCESS(fan.Register(kEndpoint, mProvider));

    EXPECT_NE(fan.GroupsCluster(), nullptr);
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, Groups::Id));
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, FanControl::Id));
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, Identify::Id));

    fan.Unregister(mProvider);
}

} // namespace
