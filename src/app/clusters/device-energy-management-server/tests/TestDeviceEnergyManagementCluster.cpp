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

#include "DeviceEnergyManagementMockDelegate.h"
#include <app/clusters/device-energy-management-server/DeviceEnergyManagementCluster.h>
#include <app/clusters/device-energy-management-server/tests/DeviceEnergyManagementMockDelegate.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/DeviceEnergyManagement/Attributes.h>
#include <clusters/DeviceEnergyManagement/Commands.h>
#include <clusters/DeviceEnergyManagement/Events.h>
#include <clusters/DeviceEnergyManagement/Metadata.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <system/SystemClock.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::DeviceEnergyManagement;
using namespace chip::app::Clusters::DeviceEnergyManagement::Attributes;
using namespace chip::app::Clusters::DeviceEnergyManagement::Commands;
using namespace chip::Testing;

using chip::Testing::IsAcceptedCommandsListEqualTo;
using chip::Testing::IsAttributesListEqualTo;

namespace {

constexpr EndpointId kTestEndpointId = 1;

// Helper to check if real-time clock is available (required for time-based validations)
bool IsRealTimeClockAvailable()
{
    uint32_t epoch = 0;
    return chip::System::Clock::GetClock_MatterEpochS(epoch) == CHIP_NO_ERROR;
}

struct TestDeviceEnergyManagementCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void SetUp() override {}
};

// =============================================================================
// Feature Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestFeatures)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;

    // Test 1: No features - only mandatory attributes
    {
        BitMask<Feature> noFeatures;
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, noFeatures, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster, {}));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 2: PowerAdjustment feature - PowerAdjustmentCapability and OptOutState attributes
    {
        BitMask<Feature> features(Feature::kPowerAdjustment);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                PowerAdjustmentCapability::kMetadataEntry,
                                                OptOutState::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                                  {
                                                      PowerAdjustRequest::kMetadataEntry,
                                                      CancelPowerAdjustRequest::kMetadataEntry,
                                                  }));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 3: PowerForecastReporting feature - Forecast attribute
    {
        BitMask<Feature> features(Feature::kPowerForecastReporting);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                Forecast::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster, {}));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 4: StateForecastReporting feature - Forecast attribute
    {
        BitMask<Feature> features(Feature::kStateForecastReporting);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                Forecast::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster, {}));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 5: Pausable feature - PauseRequest and ResumeRequest commands, OptOutState attribute
    {
        BitMask<Feature> features(Feature::kPausable);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                OptOutState::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                                  {
                                                      PauseRequest::kMetadataEntry,
                                                      ResumeRequest::kMetadataEntry,
                                                  }));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 6: ForecastAdjustment feature - ModifyForecastRequest command, OptOutState attribute, CancelRequest command
    {
        BitMask<Feature> features(Feature::kForecastAdjustment);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                OptOutState::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                                  {
                                                      ModifyForecastRequest::kMetadataEntry,
                                                      CancelRequest::kMetadataEntry,
                                                  }));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 7: StartTimeAdjustment feature - StartTimeAdjustRequest command, OptOutState attribute, CancelRequest command
    {
        BitMask<Feature> features(Feature::kStartTimeAdjustment);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                OptOutState::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                                  {
                                                      StartTimeAdjustRequest::kMetadataEntry,
                                                      CancelRequest::kMetadataEntry,
                                                  }));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 8: ConstraintBasedAdjustment feature - RequestConstraintBasedForecast command, OptOutState attribute, CancelRequest
    {
        BitMask<Feature> features(Feature::kConstraintBasedAdjustment);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                OptOutState::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                                  {
                                                      RequestConstraintBasedForecast::kMetadataEntry,
                                                      CancelRequest::kMetadataEntry,
                                                  }));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }

    // Test 9: All features - all optional attributes, all commands
    {
        BitMask<Feature> allFeatures(Feature::kPowerAdjustment, Feature::kPowerForecastReporting, Feature::kStateForecastReporting,
                                     Feature::kStartTimeAdjustment, Feature::kPausable, Feature::kForecastAdjustment,
                                     Feature::kConstraintBasedAdjustment);
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, allFeatures, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                ESAType::kMetadataEntry,
                                                ESACanGenerate::kMetadataEntry,
                                                ESAState::kMetadataEntry,
                                                AbsMinPower::kMetadataEntry,
                                                AbsMaxPower::kMetadataEntry,
                                                PowerAdjustmentCapability::kMetadataEntry,
                                                Forecast::kMetadataEntry,
                                                OptOutState::kMetadataEntry,
                                            }));

        EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                                  {
                                                      PowerAdjustRequest::kMetadataEntry,
                                                      CancelPowerAdjustRequest::kMetadataEntry,
                                                      StartTimeAdjustRequest::kMetadataEntry,
                                                      PauseRequest::kMetadataEntry,
                                                      ResumeRequest::kMetadataEntry,
                                                      ModifyForecastRequest::kMetadataEntry,
                                                      RequestConstraintBasedForecast::kMetadataEntry,
                                                      CancelRequest::kMetadataEntry,
                                                  }));

        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }
}

// =============================================================================
// Startup Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestStartupFailsWithMismatchedEndpointId)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> noFeatures;

    constexpr EndpointId kClusterEndpointId  = 1;
    constexpr EndpointId kDelegateEndpointId = 2;

    // Create cluster with one endpoint ID
    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kClusterEndpointId, noFeatures, mockDelegate));

    // Set delegate to a different endpoint ID
    mockDelegate.SetEndpointId(kDelegateEndpointId);

    // Startup should fail because endpoint IDs don't match
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_ERROR_INVALID_ARGUMENT);
}

TEST_F(TestDeviceEnergyManagementCluster, TestStartupSucceedsWithMatchingEndpointId)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> noFeatures;

    constexpr EndpointId kEndpointId = 1;

    // Create cluster with endpoint ID
    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kEndpointId, noFeatures, mockDelegate));

    // Delegate endpoint ID is set in constructor, so they should match
    EXPECT_EQ(mockDelegate.GetEndpointId(), kEndpointId);

    // Startup should succeed because endpoint IDs match
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// Attribute Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestMandatoryAttributes)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> noFeatures;

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, noFeatures, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);

    ESATypeEnum esaType = ESATypeEnum::kUnknownEnumValue;
    ASSERT_EQ(tester.ReadAttribute(ESAType::Id, esaType), CHIP_NO_ERROR);
    EXPECT_EQ(esaType, ESATypeEnum::kEvse);

    bool esaCanGenerate = false;
    ASSERT_EQ(tester.ReadAttribute(ESACanGenerate::Id, esaCanGenerate), CHIP_NO_ERROR);
    EXPECT_EQ(esaCanGenerate, false);

    ESAStateEnum esaState = ESAStateEnum::kUnknownEnumValue;
    ASSERT_EQ(tester.ReadAttribute(ESAState::Id, esaState), CHIP_NO_ERROR);
    EXPECT_EQ(esaState, ESAStateEnum::kOnline);

    int64_t absMinPower = 0;
    ASSERT_EQ(tester.ReadAttribute(AbsMinPower::Id, absMinPower), CHIP_NO_ERROR);
    EXPECT_EQ(absMinPower, DeviceEnergyManagementMockDelegate::kAbsMinPower);

    int64_t absMaxPower = 0;
    ASSERT_EQ(tester.ReadAttribute(AbsMaxPower::Id, absMaxPower), CHIP_NO_ERROR);
    EXPECT_EQ(absMaxPower, DeviceEnergyManagementMockDelegate::kAbsMaxPower);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// Feature Constraint Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestPowerAdjustmentAndPowerRangeAdjustmentAreMutuallyExclusive)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerAdjustment, Feature::kPowerRangeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    // Cluster initialization should fail when both features are enabled
    EXPECT_NE(cluster.Startup(context.Get()), CHIP_NO_ERROR);
}

// =============================================================================
// PowerAdjustRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestPowerAdjustRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::PowerAdjustRequest::Type command;
    command.power    = 1000;
    command.duration = 60;
    command.cause    = AdjustmentCauseEnum::kLocalOptimization;

    // Power out of range - rejected
    command.power = DeviceEnergyManagementMockDelegate::kAbsMaxPower + 1000;
    EXPECT_FALSE(tester.Invoke(Commands::PowerAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // Valid power adjustment - succeeds
    command.power = 1000;
    EXPECT_TRUE(tester.Invoke(Commands::PowerAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPowerAdjustActive);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestDeviceEnergyManagementCluster, TestGeneratePowerAdjustEvents)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));

    Events::PowerAdjustEnd::Type endEvent;
    endEvent.cause     = CauseEnum::kUserOptOut;
    endEvent.duration  = 42;
    endEvent.energyUse = 1234;

    // No event is generated before Startup.
    cluster.GenerateEvent(Events::PowerAdjustStart::Type{});
    cluster.GenerateEvent(endEvent);
    EXPECT_FALSE(context.EventsGenerator().GetNextEvent().has_value());

    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    cluster.GenerateEvent(Events::PowerAdjustStart::Type{});
    auto startInfo = context.EventsGenerator().GetNextEvent();
    ASSERT_TRUE(startInfo.has_value());
    EXPECT_EQ(startInfo->eventOptions.mPath,
              ConcreteEventPath(kTestEndpointId, DeviceEnergyManagement::Id, Events::PowerAdjustStart::Id));

    cluster.GenerateEvent(endEvent);
    auto endInfo = context.EventsGenerator().GetNextEvent();
    ASSERT_TRUE(endInfo.has_value());
    EXPECT_EQ(endInfo->eventOptions.mPath,
              ConcreteEventPath(kTestEndpointId, DeviceEnergyManagement::Id, Events::PowerAdjustEnd::Id));
    Events::PowerAdjustEnd::DecodableType decoded;
    ASSERT_EQ(endInfo->GetEventData(decoded), CHIP_NO_ERROR);
    EXPECT_EQ(decoded.cause, CauseEnum::kUserOptOut);
    EXPECT_EQ(decoded.duration, 42u);
    EXPECT_EQ(decoded.energyUse, 1234);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);

    // No event is generated after Shutdown.
    cluster.GenerateEvent(Events::PowerAdjustStart::Type{});
    cluster.GenerateEvent(endEvent);
    EXPECT_FALSE(context.EventsGenerator().GetNextEvent().has_value());
}

// =============================================================================
// CancelPowerAdjustRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestCancelPowerAdjustRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::CancelPowerAdjustRequest::Type cancelCommand;

    // Cancel without active adjustment - fails (InvalidInState)
    EXPECT_FALSE(tester.Invoke(Commands::CancelPowerAdjustRequest::Id, cancelCommand).IsSuccess());

    // Start a power adjustment first
    Commands::PowerAdjustRequest::Type powerAdjustCommand;
    powerAdjustCommand.power    = 1000;
    powerAdjustCommand.duration = 60;
    powerAdjustCommand.cause    = AdjustmentCauseEnum::kLocalOptimization;
    EXPECT_TRUE(tester.Invoke(Commands::PowerAdjustRequest::Id, powerAdjustCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPowerAdjustActive);

    // Cancel - succeeds
    EXPECT_TRUE(tester.Invoke(Commands::CancelPowerAdjustRequest::Id, cancelCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// PowerRangeAdjustRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestPowerRangeAdjustRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerRangeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::PowerRangeAdjustRequest::Type command;
    command.minPower = MakeOptional<int64_t>(500);
    command.maxPower = MakeOptional<int64_t>(1500);
    command.duration = 60;
    command.cause    = AdjustmentCauseEnum::kLocalOptimization;

    // Invalid cause (default case) - rejected, state remains Online
    command.cause = static_cast<AdjustmentCauseEnum>(99); // Invalid cause
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // Duration == 0 - rejected
    command.cause    = AdjustmentCauseEnum::kLocalOptimization;
    command.duration = 0;
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // Duration > 86400 - rejected
    command.duration = 86401;
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // Both MinPower and MaxPower null - rejected
    command.duration = 60; // Ensure valid Duration
    command.minPower.ClearValue();
    command.maxPower.ClearValue();
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // OptOut rejects LocalOptimization - rejected, state remains Online
    command.minPower = MakeOptional<int64_t>(500);
    command.maxPower = MakeOptional<int64_t>(1500);
    command.duration = 60;
    command.cause    = AdjustmentCauseEnum::kLocalOptimization;

    mockDelegate.SetOptOutState(OptOutStateEnum::kLocalOptOut);
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);
    mockDelegate.SetOptOutState(OptOutStateEnum::kNoOptOut);

    // MinPower < AbsMinPower - rejected
    command.minPower = MakeOptional(DeviceEnergyManagementMockDelegate::kAbsMinPower - 100);
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);
    command.minPower = MakeOptional<int64_t>(500);

    // MaxPower > AbsMaxPower - rejected
    command.maxPower = MakeOptional(DeviceEnergyManagementMockDelegate::kAbsMaxPower + 100);
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);
    command.maxPower = MakeOptional<int64_t>(1500);

    // MinPower > MaxPower - rejected
    command.minPower = MakeOptional<int64_t>(2000);
    command.maxPower = MakeOptional<int64_t>(1000);
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);
    command.minPower = MakeOptional<int64_t>(500);
    command.maxPower = MakeOptional<int64_t>(1500);

    // Valid request with GridOptimization cause - succeeds and state changes to PowerAdjustActive
    command.cause       = AdjustmentCauseEnum::kGridOptimization;
    uint32_t beforeCall = 0;
    bool timeAvailable  = IsRealTimeClockAvailable() && chip::System::Clock::GetClock_MatterEpochS(beforeCall) == CHIP_NO_ERROR;

    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPowerAdjustActive);

    // Verify PowerRangeAdjustment attribute is set correctly
    auto powerRangeAdjustment = DataModel::Nullable<Structs::PowerRangeAdjustStruct::Type>();
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    EXPECT_FALSE(powerRangeAdjustment.IsNull());
    EXPECT_EQ(powerRangeAdjustment.Value().minPower.Value(), 500);
    EXPECT_EQ(powerRangeAdjustment.Value().maxPower.Value(), 1500);
    // endTime = current_time + duration, so check it's approximately beforeCall + 60
    // Skip time validation if platform doesn't support real-time clock
    if (timeAvailable)
    {
        EXPECT_GE(powerRangeAdjustment.Value().endTime, beforeCall + 60);
        EXPECT_LE(powerRangeAdjustment.Value().endTime, beforeCall + 61);
    }

    // A request may specify only the upper bound.
    command.minPower.ClearValue();
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    EXPECT_FALSE(powerRangeAdjustment.IsNull());
    EXPECT_TRUE(powerRangeAdjustment.Value().minPower.IsNull());
    EXPECT_EQ(powerRangeAdjustment.Value().maxPower.Value(), 1500);

    // A request may specify only the lower bound.
    command.minPower = MakeOptional<int64_t>(500);
    command.maxPower.ClearValue();
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    EXPECT_FALSE(powerRangeAdjustment.IsNull());
    EXPECT_EQ(powerRangeAdjustment.Value().minPower.Value(), 500);
    EXPECT_TRUE(powerRangeAdjustment.Value().maxPower.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestDeviceEnergyManagementCluster, TestPowerRangeAdjustRequestWithDifferentDurations)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerRangeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::PowerRangeAdjustRequest::Type command;
    command.minPower = MakeOptional<int64_t>(500);
    command.maxPower = MakeOptional<int64_t>(1500);
    command.cause    = AdjustmentCauseEnum::kGridOptimization;

    // Get current time for endTime validation (endTime = current_time + duration)
    // Skip time-based checks if platform doesn't support real-time clock
    uint32_t startTimeS = 0;
    bool timeAvailable  = IsRealTimeClockAvailable() && chip::System::Clock::GetClock_MatterEpochS(startTimeS) == CHIP_NO_ERROR;

    // Test with short duration
    command.duration = 30;
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    auto powerRangeAdjustment = DataModel::Nullable<Structs::PowerRangeAdjustStruct::Type>();
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    // endTime should be approximately startTimeS + 30 (allow 1 second tolerance for test execution)
    if (timeAvailable)
    {
        EXPECT_GE(powerRangeAdjustment.Value().endTime, startTimeS + 30);
        EXPECT_LE(powerRangeAdjustment.Value().endTime, startTimeS + 31);
    }

    // Test with long duration
    uint32_t beforeSecondCall = 0;
    if (timeAvailable && chip::System::Clock::GetClock_MatterEpochS(beforeSecondCall) != CHIP_NO_ERROR)
    {
        timeAvailable = false;
    }
    command.duration = 3600;
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    // endTime should be approximately beforeSecondCall + 3600 (allow 1 second tolerance)
    if (timeAvailable)
    {
        EXPECT_GE(powerRangeAdjustment.Value().endTime, beforeSecondCall + 3600);
        EXPECT_LE(powerRangeAdjustment.Value().endTime, beforeSecondCall + 3601);
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestDeviceEnergyManagementCluster, TestPowerRangeAdjustRequestESAStateValidation)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerRangeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::PowerRangeAdjustRequest::Type command;
    command.minPower = MakeOptional<int64_t>(500);
    command.maxPower = MakeOptional<int64_t>(1500);
    command.duration = 60;
    command.cause    = AdjustmentCauseEnum::kLocalOptimization;

    // ESAState = Offline - rejected, state remains Offline
    EXPECT_EQ(mockDelegate.SetESAState(ESAStateEnum::kOffline), CHIP_NO_ERROR);
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOffline);

    // ESAState = Fault - rejected, state remains Fault
    EXPECT_EQ(mockDelegate.SetESAState(ESAStateEnum::kFault), CHIP_NO_ERROR);
    EXPECT_FALSE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kFault);

    // ESAState = Online - succeeds
    EXPECT_EQ(mockDelegate.SetESAState(ESAStateEnum::kOnline), CHIP_NO_ERROR);
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPowerAdjustActive);

    // While in PowerAdjustActive, another PRA with valid cause succeeds
    command.cause = AdjustmentCauseEnum::kGridOptimization;
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPowerAdjustActive);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// CancelPowerRangeAdjustRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestCancelPowerRangeAdjustRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPowerRangeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::CancelPowerRangeAdjustRequest::Type cancelCommand;

    // Cancel without active adjustment - fails (InvalidInState)
    EXPECT_FALSE(tester.Invoke(Commands::CancelPowerRangeAdjustRequest::Id, cancelCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // Start a power range adjustment first
    Commands::PowerRangeAdjustRequest::Type powerRangeCommand;
    powerRangeCommand.minPower = MakeOptional<int64_t>(500);
    powerRangeCommand.maxPower = MakeOptional<int64_t>(1500);
    powerRangeCommand.duration = 120;
    powerRangeCommand.cause    = AdjustmentCauseEnum::kLocalOptimization;
    EXPECT_TRUE(tester.Invoke(Commands::PowerRangeAdjustRequest::Id, powerRangeCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPowerAdjustActive);

    // Verify attribute is set
    auto powerRangeAdjustment = DataModel::Nullable<Structs::PowerRangeAdjustStruct::Type>();
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    EXPECT_FALSE(powerRangeAdjustment.IsNull());

    // Cancel - succeeds
    EXPECT_TRUE(tester.Invoke(Commands::CancelPowerRangeAdjustRequest::Id, cancelCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // Verify attribute is cleared
    ASSERT_EQ(tester.ReadAttribute(Attributes::PowerRangeAdjustment::Id, powerRangeAdjustment), CHIP_NO_ERROR);
    EXPECT_TRUE(powerRangeAdjustment.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestDeviceEnergyManagementCluster, TestStartTimeAdjustRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kStartTimeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::StartTimeAdjustRequest::Type command;
    command.cause = AdjustmentCauseEnum::kLocalOptimization;

    // Start time before earliestStartTime (900) - rejected
    command.requestedStartTime = 800;
    EXPECT_FALSE(tester.Invoke(Commands::StartTimeAdjustRequest::Id, command).IsSuccess());

    // Start time that would push end beyond latestEndTime (2100) - rejected
    // Forecast duration is 1000, so start at 1200 ends at 2200 > 2100
    command.requestedStartTime = 1200;
    EXPECT_FALSE(tester.Invoke(Commands::StartTimeAdjustRequest::Id, command).IsSuccess());

    // Valid start time within range - succeeds
    command.requestedStartTime = 1000;
    EXPECT_TRUE(tester.Invoke(Commands::StartTimeAdjustRequest::Id, command).IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// PauseRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestPauseRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPausable);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::PauseRequest::Type command;
    command.duration = 60;
    command.cause    = AdjustmentCauseEnum::kLocalOptimization;

    // Duration out of range - rejected
    command.duration = 4000; // Exceeds maxPauseDuration (3600)
    EXPECT_FALSE(tester.Invoke(Commands::PauseRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    // OptOut rejects matching cause
    command.duration = 60;
    mockDelegate.SetOptOutState(OptOutStateEnum::kLocalOptOut);
    EXPECT_FALSE(tester.Invoke(Commands::PauseRequest::Id, command).IsSuccess());
    mockDelegate.SetOptOutState(OptOutStateEnum::kNoOptOut);

    // Force set the ESA in an invalid state - rejected
    EXPECT_EQ(mockDelegate.SetESAState(ESAStateEnum::kFault), CHIP_NO_ERROR);
    EXPECT_FALSE(tester.Invoke(Commands::PauseRequest::Id, command).IsSuccess());

    // Valid pause - succeeds
    EXPECT_EQ(mockDelegate.SetESAState(ESAStateEnum::kOnline), CHIP_NO_ERROR);
    EXPECT_TRUE(tester.Invoke(Commands::PauseRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPaused);
    EXPECT_EQ(mockDelegate.GetForecast().Value().forecastUpdateReason, ForecastUpdateReasonEnum::kLocalOptimization);

    // Further pause while paused with valid duration - succeeds
    command.cause = AdjustmentCauseEnum::kGridOptimization;
    EXPECT_TRUE(tester.Invoke(Commands::PauseRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetForecast().Value().forecastUpdateReason, ForecastUpdateReasonEnum::kGridOptimization);

    // Further pause while paused with invalid duration - rejected but stays paused
    command.duration = 5000;
    EXPECT_FALSE(tester.Invoke(Commands::PauseRequest::Id, command).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPaused);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// ResumeRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestResumeRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kPausable);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::ResumeRequest::Type resumeCommand;

    // Resume without being paused - fails (InvalidInState)
    EXPECT_FALSE(tester.Invoke(Commands::ResumeRequest::Id, resumeCommand).IsSuccess());

    // Pause first
    Commands::PauseRequest::Type pauseCommand;
    pauseCommand.duration = 60;
    pauseCommand.cause    = AdjustmentCauseEnum::kLocalOptimization;
    EXPECT_TRUE(tester.Invoke(Commands::PauseRequest::Id, pauseCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kPaused);

    // Resume - succeeds
    EXPECT_TRUE(tester.Invoke(Commands::ResumeRequest::Id, resumeCommand).IsSuccess());
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// ModifyForecastRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestModifyForecastRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kForecastAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::ModifyForecastRequest::Type command;
    command.cause = AdjustmentCauseEnum::kLocalOptimization;

    // Wrong forecast ID - rejected
    command.forecastID = 9999;
    EXPECT_FALSE(tester.Invoke(Commands::ModifyForecastRequest::Id, command).IsSuccess());

    // Correct forecast ID - succeeds
    command.forecastID = mockDelegate.GetForecast().Value().forecastID;
    EXPECT_TRUE(tester.Invoke(Commands::ModifyForecastRequest::Id, command).IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// =============================================================================
// RequestConstraintBasedForecast Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestRequestConstraintBasedForecast)
{
    if (!IsRealTimeClockAvailable())
    {
        GTEST_SKIP() << "Real-time clock not available";
    }

    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kConstraintBasedAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    Commands::RequestConstraintBasedForecast::Type command;
    command.cause = AdjustmentCauseEnum::kLocalOptimization;

    ClusterTester tester(cluster);
    auto result = tester.Invoke(Commands::RequestConstraintBasedForecast::Id, command);
    EXPECT_TRUE(result.IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Each constraint of the list is checked, and not only the first one
TEST_F(TestDeviceEnergyManagementCluster, TestRequestConstraintBasedForecastChecksEachConstraint)
{
    uint32_t now = 0;
    if (chip::System::Clock::GetClock_MatterEpochS(now) != CHIP_NO_ERROR)
    {
        GTEST_SKIP() << "Real-time clock not available";
    }

    using Protocols::InteractionModel::Status;
    constexpr uint32_t kHour          = 3600;
    constexpr uint32_t kDay           = 24 * kHour;
    constexpr int64_t kMaxPower       = DeviceEnergyManagementMockDelegate::kAbsMaxPower;
    constexpr int64_t kMinPower       = DeviceEnergyManagementMockDelegate::kAbsMinPower;
    using ConstraintsStruct           = Structs::ConstraintsStruct::Type;
    const ConstraintsStruct kFirst    = { .startTime     = now + kHour,
                                          .duration      = kHour,
                                          .nominalPower  = MakeOptional<int64_t>(kMaxPower),
                                          .maximumEnergy = MakeOptional<int64_t>(1000),
                                          .loadControl   = MakeOptional<int8_t>(static_cast<int8_t>(0)) };
    const ConstraintsStruct kSecond   = { .startTime     = now + 2 * kHour, // starts when the first one ends
                                          .duration      = kDay,
                                          .nominalPower  = MakeOptional<int64_t>(kMinPower),
                                          .maximumEnergy = MakeOptional<int64_t>(1000),
                                          .loadControl   = MakeOptional<int8_t>(static_cast<int8_t>(100)) };
    const uint32_t originalForecastID = DeviceEnergyManagementMockDelegate().GetForecast().Value().forecastID;

    auto invoke = [&](BitMask<Feature> features, const ConstraintsStruct & first, const ConstraintsStruct & second) {
        features.Set(Feature::kConstraintBasedAdjustment);
        TestServerClusterContext context;
        DeviceEnergyManagementMockDelegate mockDelegate;
        DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
        EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        const ConstraintsStruct constraints[] = { first, second };
        Commands::RequestConstraintBasedForecast::Type command;
        command.cause       = AdjustmentCauseEnum::kLocalOptimization;
        command.constraints = constraints;

        ClusterTester tester(cluster);
        auto code = tester.Invoke(Commands::RequestConstraintBasedForecast::Id, command).GetStatusCode();
        EXPECT_TRUE(code.has_value());
        const Status status = code.has_value() ? code->GetStatus() : Status::Failure;
        // A rejected request does not reach the delegate
        EXPECT_EQ(mockDelegate.GetForecast().Value().forecastID != originalForecastID, status == Status::Success);
        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        return status;
    };

    const BitMask<Feature> kPower(Feature::kPowerForecastReporting);
    const BitMask<Feature> kState(Feature::kStateForecastReporting);

    EXPECT_EQ(invoke(kPower, kFirst, kSecond), Status::Success);
    EXPECT_EQ(invoke(kState, kFirst, kSecond), Status::Success);

    ConstraintsStruct bad = kSecond;
    bad.nominalPower      = MakeOptional<int64_t>(kMaxPower + 1);
    EXPECT_EQ(invoke(kPower, kFirst, bad), Status::ConstraintError);
    bad.nominalPower = MakeOptional<int64_t>(kMinPower - 1);
    EXPECT_EQ(invoke(kPower, kFirst, bad), Status::ConstraintError);
    bad.nominalPower = NullOptional;
    EXPECT_EQ(invoke(kPower, kFirst, bad), Status::InvalidCommand);

    bad               = kSecond;
    bad.maximumEnergy = NullOptional;
    EXPECT_EQ(invoke(kPower, kFirst, bad), Status::InvalidCommand);

    bad             = kSecond;
    bad.loadControl = MakeOptional<int8_t>(static_cast<int8_t>(101));
    EXPECT_EQ(invoke(kState, kFirst, bad), Status::ConstraintError);
    bad.loadControl = NullOptional;
    EXPECT_EQ(invoke(kState, kFirst, bad), Status::InvalidCommand);

    bad          = kSecond;
    bad.duration = kDay + 1;
    EXPECT_EQ(invoke(kPower, kFirst, bad), Status::ConstraintError);

    // Overlaps the first one by a second
    bad           = kSecond;
    bad.startTime = now + 2 * kHour - 1;
    EXPECT_EQ(invoke(kPower, kFirst, bad), Status::ConstraintError);

    // The end time of the first one does not fit into 32 bits
    ConstraintsStruct late = kFirst;
    late.startTime         = UINT32_MAX - 1;
    bad                    = kSecond;
    bad.startTime          = UINT32_MAX;
    EXPECT_EQ(invoke(kPower, late, bad), Status::ConstraintError);
}

// =============================================================================
// CancelRequest Command Tests
// =============================================================================

TEST_F(TestDeviceEnergyManagementCluster, TestCancelRequest)
{
    TestServerClusterContext context;
    DeviceEnergyManagementMockDelegate mockDelegate;
    BitMask<Feature> features(Feature::kStartTimeAdjustment);

    DeviceEnergyManagementCluster cluster(DeviceEnergyManagementCluster::Config(kTestEndpointId, features, mockDelegate));
    EXPECT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);
    Commands::CancelRequest::Type cancelCommand;

    // Mock starts with kLocalOptimization - cancel succeeds
    EXPECT_EQ(mockDelegate.GetForecast().Value().forecastUpdateReason, ForecastUpdateReasonEnum::kLocalOptimization);
    EXPECT_TRUE(tester.Invoke(Commands::CancelRequest::Id, cancelCommand).IsSuccess());
    // ESAState reset to Online, ForecastUpdateReason reset to InternalOptimization
    EXPECT_EQ(mockDelegate.GetESAState(), ESAStateEnum::kOnline);
    EXPECT_EQ(mockDelegate.GetForecast().Value().forecastUpdateReason, ForecastUpdateReasonEnum::kInternalOptimization);

    // Cancel when already InternalOptimization - fails (InvalidInState)
    EXPECT_FALSE(tester.Invoke(Commands::CancelRequest::Id, cancelCommand).IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
