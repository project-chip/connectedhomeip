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
#include <lib/support/TimeUtils.h>
#include <system/RAIIMockClock.h>
#include <system/SystemClock.h>

#include <limits>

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

/** @brief Count start-time delegate calls while retaining the existing mock's forecast updates. */
class StartTimeAdjustmentDelegate : public DeviceEnergyManagementMockDelegate
{
public:
    /** @brief Record a call and apply the requested start time to the mock forecast. */
    Protocols::InteractionModel::Status StartTimeAdjustRequest(uint32_t requestedStartTime, AdjustmentCauseEnum cause) override
    {
        startTimeAdjustCalls++;
        return DeviceEnergyManagementMockDelegate::StartTimeAdjustRequest(requestedStartTime, cause);
    }

    uint32_t startTimeAdjustCalls = 0;
};

/** @brief Allow start-time tests to simulate an unavailable real-time clock. */
class StartTimeAdjustmentClock : public System::Clock::Internal::RAIIMockClock
{
public:
    /** @brief Return the configured failure, or read the controlled real-time value. */
    CHIP_ERROR GetClock_RealTimeMS(System::Clock::Milliseconds64 & currentTime) override
    {
        ReturnErrorOnFailure(realTimeStatus);
        return RAIIMockClock::GetClock_RealTimeMS(currentTime);
    }

    CHIP_ERROR realTimeStatus = CHIP_NO_ERROR;
};

struct TestStartTimeAdjustment : public TestDeviceEnergyManagementCluster
{
    static constexpr uint32_t kNow = 1000;

    /** @brief Start a cluster with an unstarted forecast, a stale earliest start, and a controlled clock. */
    void SetUp() override
    {
        SetMatterTime(kNow);
        slot.minDuration       = 100;
        slot.maxDuration       = 100;
        slot.defaultDuration   = 100;
        slot.remainingSlotTime = 100;
        slot.nominalPower.SetValue(1000);
        auto & forecast     = delegate.GetForecastMutable().Value();
        forecast.startTime  = kNow + 100;
        forecast.endTime    = kNow + 200;
        forecast.isPausable = false;
        forecast.slots      = DataModel::List<const Structs::SlotStruct::Type>(&slot, 1);
        forecast.activeSlotNumber.SetNull();
        forecast.earliestStartTime.SetValue(DataModel::MakeNullable(0U));
        forecast.latestEndTime.SetValue(kNow + 1000);
        forecast.forecastUpdateReason = ForecastUpdateReasonEnum::kInternalOptimization;
        ASSERT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);
    }

    /** @brief Shut down the cluster before its context and delegate are destroyed. */
    void TearDown() override { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    /** @brief Set the clock from Matter epoch seconds without changing the host's clock. */
    void SetMatterTime(uint32_t matterEpoch)
    {
        clock.mRealTime = System::Clock::Microseconds64((static_cast<uint64_t>(matterEpoch) + kChipEpochSecondsSinceUnixEpoch) *
                                                        kMicrosecondsPerSecond);
    }

    /** @brief Check the rejection status, absence of delegate calls, and unchanged forecast read over TLV. */
    void ExpectRejectedStartTime(
        uint32_t requestedStartTime,
        Protocols::InteractionModel::Status expectedStatus = Protocols::InteractionModel::Status::ConstraintError)
    {
        const auto originalForecast = delegate.GetForecast().Value();
        const auto originalCalls    = delegate.startTimeAdjustCalls;
        const auto originalDirty    = context.ChangeListener().DirtyList().size();
        Commands::StartTimeAdjustRequest::Type command;
        command.requestedStartTime = requestedStartTime;
        command.cause              = AdjustmentCauseEnum::kGridOptimization;

        EXPECT_EQ(tester.Invoke(Commands::StartTimeAdjustRequest::Id, command).GetStatusCode(),
                  Protocols::InteractionModel::ClusterStatusCode(expectedStatus));
        EXPECT_EQ(delegate.startTimeAdjustCalls, originalCalls);
        EXPECT_EQ(context.ChangeListener().DirtyList().size(), originalDirty);

        DataModel::Nullable<Structs::ForecastStruct::DecodableType> observed;
        ASSERT_TRUE(tester.ReadAttribute(Forecast::Id, observed).IsSuccess());
        ASSERT_FALSE(observed.IsNull());
        const auto & forecast = observed.Value();
        EXPECT_EQ(forecast.forecastID, originalForecast.forecastID);
        EXPECT_EQ(forecast.startTime, originalForecast.startTime);
        EXPECT_EQ(forecast.endTime, originalForecast.endTime);
        EXPECT_EQ(forecast.forecastUpdateReason, originalForecast.forecastUpdateReason);
        EXPECT_EQ(forecast.isPausable, originalForecast.isPausable);
        EXPECT_EQ(forecast.activeSlotNumber, originalForecast.activeSlotNumber);
        EXPECT_EQ(forecast.earliestStartTime, originalForecast.earliestStartTime);
        EXPECT_EQ(forecast.latestEndTime, originalForecast.latestEndTime);
    }

    /** @brief Check that a valid request reaches the delegate and updates the encoded forecast consistently. */
    void ExpectAcceptedStartTime(uint32_t requestedStartTime)
    {
        const auto originalForecast = delegate.GetForecast().Value();
        const auto originalCalls    = delegate.startTimeAdjustCalls;
        Commands::StartTimeAdjustRequest::Type command;
        command.requestedStartTime = requestedStartTime;
        command.cause              = AdjustmentCauseEnum::kGridOptimization;

        EXPECT_EQ(tester.Invoke(Commands::StartTimeAdjustRequest::Id, command).GetStatusCode(),
                  Protocols::InteractionModel::ClusterStatusCode(Protocols::InteractionModel::Status::Success));
        EXPECT_EQ(delegate.startTimeAdjustCalls, originalCalls + 1);

        DataModel::Nullable<Structs::ForecastStruct::DecodableType> observed;
        ASSERT_TRUE(tester.ReadAttribute(Forecast::Id, observed).IsSuccess());
        ASSERT_FALSE(observed.IsNull());
        EXPECT_EQ(observed.Value().forecastID, originalForecast.forecastID + 1);
        EXPECT_EQ(observed.Value().startTime, requestedStartTime);
        EXPECT_EQ(observed.Value().endTime, requestedStartTime + (originalForecast.endTime - originalForecast.startTime));
        EXPECT_EQ(observed.Value().forecastUpdateReason, ForecastUpdateReasonEnum::kGridOptimization);
    }

    StartTimeAdjustmentClock clock;
    TestServerClusterContext context;
    Structs::SlotStruct::Type slot;
    StartTimeAdjustmentDelegate delegate;
    DeviceEnergyManagementCluster cluster{ DeviceEnergyManagementCluster::Config(
        kTestEndpointId, BitMask<Feature>(Feature::kStartTimeAdjustment, Feature::kPowerForecastReporting), delegate) };
    ClusterTester tester{ cluster };
};

/** @brief Reject past and current start times even when a concrete earliest start is stale or null. */
TEST_F(TestStartTimeAdjustment, RejectsPastAndCurrentStartTimes)
{
    const DataModel::Nullable<uint32_t> earliestStartTimes[] = { DataModel::MakeNullable(0U), DataModel::MakeNullable(kNow - 100),
                                                                 DataModel::NullNullable };
    for (const auto & earliestStartTime : earliestStartTimes)
    {
        delegate.GetForecastMutable().Value().earliestStartTime.SetValue(earliestStartTime);
        for (uint32_t requestedStartTime : { 0U, 42U, kNow - 1, kNow })
        {
            ExpectRejectedStartTime(requestedStartTime);
        }
    }
}

/** @brief Accept future requests for stale, future, and null earliest-start values. */
TEST_F(TestStartTimeAdjustment, AcceptsFutureStartTimes)
{
    ExpectAcceptedStartTime(kNow + 1);
    delegate.GetForecastMutable().Value().earliestStartTime.SetValue(DataModel::NullNullable);
    ExpectAcceptedStartTime(kNow + 1);
    delegate.GetForecastMutable().Value().earliestStartTime.SetValue(DataModel::MakeNullable(kNow + 100));
    ExpectAcceptedStartTime(kNow + 100);
}

/** @brief Preserve the existing inclusive forecast bounds while rejecting requests outside them. */
TEST_F(TestStartTimeAdjustment, ForecastWindowBoundaries)
{
    delegate.GetForecastMutable().Value().earliestStartTime.SetValue(DataModel::MakeNullable(kNow + 100));
    ExpectRejectedStartTime(kNow + 99);
    ExpectAcceptedStartTime(kNow + 100);
    ExpectAcceptedStartTime(kNow + 900);
    ExpectRejectedStartTime(kNow + 901);
    ExpectRejectedStartTime(kNow + 1001);
}

/** @brief Reject end-time arithmetic wraparound while accepting the largest representable valid end. */
TEST_F(TestStartTimeAdjustment, RejectsEndTimeOverflow)
{
    constexpr uint32_t kLatestEndTime = std::numeric_limits<uint32_t>::max() - 1;
    delegate.GetForecastMutable().Value().latestEndTime.SetValue(kLatestEndTime);
    ExpectRejectedStartTime(kLatestEndTime - 49);
    ExpectAcceptedStartTime(kLatestEndTime - 100);
}

/** @brief Reject every earliest-start variant without side effects when current time is unavailable. */
TEST_F(TestStartTimeAdjustment, RejectsUnavailableCurrentTime)
{
    clock.realTimeStatus                                     = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    const DataModel::Nullable<uint32_t> earliestStartTimes[] = { DataModel::MakeNullable(0U), DataModel::MakeNullable(kNow + 100),
                                                                 DataModel::NullNullable };
    for (const auto & earliestStartTime : earliestStartTimes)
    {
        delegate.GetForecastMutable().Value().earliestStartTime.SetValue(earliestStartTime);
        ExpectRejectedStartTime(kNow + 500, Protocols::InteractionModel::Status::Failure);
    }
}

/** @brief Re-read current time on successive requests while the advertised earliest start remains stale. */
TEST_F(TestStartTimeAdjustment, RechecksCurrentTimeAfterClockAdvances)
{
    ExpectAcceptedStartTime(kNow + 200);
    SetMatterTime(kNow + 50);
    ExpectRejectedStartTime(kNow + 49);
    ExpectRejectedStartTime(kNow + 50);
    ExpectAcceptedStartTime(kNow + 51);
}

/** @brief Exercise ordinary earliest-start and latest-end rejection with a controlled, available clock. */
TEST_F(TestDeviceEnergyManagementCluster, TestStartTimeAdjustRequest)
{
    System::Clock::Internal::RAIIMockClock clock;
    clock.mRealTime =
        System::Clock::Microseconds64((static_cast<uint64_t>(kChipEpochSecondsSinceUnixEpoch) + 899) * kMicrosecondsPerSecond);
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
