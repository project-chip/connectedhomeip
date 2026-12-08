/**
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

#include <lib/core/StringBuilderAdapters.h>
#include <pw_unit_test/framework.h>

#include <app/clusters/closure-dimension-server/ClosureDimensionCluster.h>
#include <app/clusters/closure-dimension-server/ClosureDimensionClusterDelegate.h>
#include <app/clusters/closure-dimension-server/GenericDimensionState.h>
#include <app/server-cluster/ServerClusterInterfaceRegistry.h>
#include <app/server-cluster/testing/AttributeTesting.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/ClosureDimension/Attributes.h>
#include <clusters/ClosureDimension/Commands.h>
#include <clusters/ClosureDimension/Metadata.h>
#include <lib/support/CHIPMem.h>
#include <platform/CHIPDeviceLayer.h>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::ClosureDimension;
using namespace chip::app::Clusters;
using namespace chip::Testing;

using Status = chip::Protocols::InteractionModel::Status;

namespace {

class MockDelegate : public ClosureDimensionClusterDelegate
{
public:
    ~MockDelegate() override = default;

    Status HandleSetTarget(const Optional<Percent100ths> & position, const Optional<bool> & latch,
                           const Optional<Globals::ThreeLevelAutoEnum> & speed) override
    {
        ++setTargetCalls;
        lastSetTargetPosition = position;
        lastSetTargetLatch    = latch;
        lastSetTargetSpeed    = speed;
        return setTargetStatus;
    }

    Status HandleStep(const StepDirectionEnum & direction, const uint16_t & numberOfSteps,
                      const Optional<Globals::ThreeLevelAutoEnum> & speed) override
    {
        ++stepCalls;
        lastStepDirection     = direction;
        lastStepNumberOfSteps = numberOfSteps;
        lastStepSpeed         = speed;
        return stepStatus;
    }

    void Reset()
    {
        setTargetCalls        = 0;
        stepCalls             = 0;
        setTargetStatus       = Status::Success;
        stepStatus            = Status::Success;
        lastSetTargetPosition = NullOptional;
        lastSetTargetLatch    = NullOptional;
        lastSetTargetSpeed    = NullOptional;
        lastStepDirection     = StepDirectionEnum::kUnknownEnumValue;
        lastStepNumberOfSteps = 0;
        lastStepSpeed         = NullOptional;
    }

    Status setTargetStatus = Status::Success;
    Status stepStatus      = Status::Success;
    int setTargetCalls     = 0;
    int stepCalls          = 0;

    Optional<Percent100ths> lastSetTargetPosition;
    Optional<bool> lastSetTargetLatch;
    Optional<Globals::ThreeLevelAutoEnum> lastSetTargetSpeed;

    StepDirectionEnum lastStepDirection = StepDirectionEnum::kUnknownEnumValue;
    uint16_t lastStepNumberOfSteps      = 0;
    Optional<Globals::ThreeLevelAutoEnum> lastStepSpeed;
};

DataModel::Nullable<GenericDimensionStateStruct> PositionState(Percent100ths position)
{
    return DataModel::Nullable<GenericDimensionStateStruct>(
        GenericDimensionStateStruct(Optional(DataModel::MakeNullable(position)), NullOptional, NullOptional));
}

DataModel::Nullable<GenericDimensionStateStruct> PositionLatchSpeedState(Percent100ths position, bool latched,
                                                                         Optional<Globals::ThreeLevelAutoEnum> speed)
{
    return DataModel::Nullable<GenericDimensionStateStruct>(GenericDimensionStateStruct(
        Optional(DataModel::MakeNullable(position)), Optional(DataModel::MakeNullable(latched)), speed));
}

BitFlags<LatchControlModesBitmap> AllLatchModes()
{
    BitFlags<LatchControlModesBitmap> modes;
    modes.Set(LatchControlModesBitmap::kRemoteLatching).Set(LatchControlModesBitmap::kRemoteUnlatching);
    return modes;
}

class TestClosureDimensionCluster : public ::testing::Test
{
public:
    TestClosureDimensionCluster() :
        mCluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000)),
        mClusterTester(mCluster)
    {}

    static void SetUpTestSuite() { ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }

    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override
    {
        ASSERT_EQ(mCluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
        ASSERT_EQ(mCluster.SetCurrentState(PositionState(5000)), CHIP_NO_ERROR);
    }

    void TearDown() override
    {
        mCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        mockDelegate.Reset();
    }

    MockDelegate mockDelegate;
    const EndpointId kTestEndpointId = 1;
    ClosureDimensionCluster mCluster;
    ClusterTester mClusterTester;
};

} // namespace

TEST_F(TestClosureDimensionCluster, TestInvalidPositioningConfiguration)
{
    struct Configuration
    {
        Percent100ths resolution;
        Percent100ths stepValue;
    };
    const Configuration configurations[] = {
        { 0, 1 },     { 1, 0 },     { 0, 0 },     { 10001, 10001 }, { 1, 10001 },
        { 100, 150 }, { 65535, 1 }, { 1, 65535 }, { 65535, 65535 }, { 10000, 1 },
    };

    for (const auto & configuration : configurations)
    {
        for (bool useBuilder : { false, true })
        {
            ClosureDimensionCluster::Config config(kTestEndpointId, mockDelegate);
            if (useBuilder)
            {
                config.WithPositioning(configuration.resolution, configuration.stepValue);
            }
            else
            {
                config.mFeatureMap.Set(Feature::kPositioning);
                config.mResolution = configuration.resolution;
                config.mStepValue  = configuration.stepValue;
            }
            ClosureDimensionCluster cluster(config);
            ClusterTester tester(cluster);
            EXPECT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_ERROR_INVALID_ARGUMENT);
            Percent100ths resolution = 0;
            Percent100ths stepValue  = 0;
            EXPECT_EQ(tester.ReadAttribute(Attributes::Resolution::Id, resolution), CHIP_ERROR_INVALID_ARGUMENT);
            EXPECT_EQ(tester.ReadAttribute(Attributes::StepValue::Id, stepValue), CHIP_ERROR_INVALID_ARGUMENT);
            cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        }
    }
}

TEST_F(TestClosureDimensionCluster, TestPositioningConfigurationBoundaries)
{
    const Percent100ths configurations[][2] = {
        { 1, 1 }, { 1, 10000 }, { 2, 2 }, { 3, 3 }, { 3, 9999 }, { 100, 1000 }, { 2500, 10000 }, { 9999, 9999 }, { 10000, 10000 },
    };
    for (const auto & configuration : configurations)
    {
        for (bool limitation : { false, true })
        {
            const Percent100ths resolution = configuration[0];
            const Percent100ths stepValue  = configuration[1];
            ClosureDimensionCluster::Config config(kTestEndpointId, mockDelegate);
            config.WithPositioning(resolution, stepValue);
            if (limitation)
            {
                config.WithLimitation({ 0, static_cast<Percent100ths>((10000 / resolution) * resolution) });
            }
            ClosureDimensionCluster cluster(config);
            ClusterTester tester(cluster);
            ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
            Percent100ths readResolution = 0;
            Percent100ths readStepValue  = 0;
            EXPECT_EQ(tester.ReadAttribute(Attributes::Resolution::Id, readResolution), CHIP_NO_ERROR);
            EXPECT_EQ(tester.ReadAttribute(Attributes::StepValue::Id, readStepValue), CHIP_NO_ERROR);
            EXPECT_EQ(readResolution, resolution);
            EXPECT_EQ(readStepValue, stepValue);
            EXPECT_EQ(cluster.SetCurrentState(PositionState(0)), CHIP_NO_ERROR);
            EXPECT_EQ(cluster.SetTargetState(PositionState(resolution)), CHIP_NO_ERROR);
            if (resolution > 1)
            {
                EXPECT_EQ(cluster.SetTargetState(PositionState(static_cast<Percent100ths>(resolution - 1))),
                          CHIP_ERROR_INVALID_ARGUMENT);
            }
            Commands::SetTarget::Type target;
            target.position.SetValue(static_cast<Percent100ths>((resolution + 1) / 2));
            EXPECT_TRUE(tester.Invoke(target).IsSuccess());
            ASSERT_FALSE(cluster.GetTargetState().IsNull());
            EXPECT_EQ(cluster.GetTargetState().Value().position.Value().Value(), resolution);
            Commands::Step::Type step;
            step.direction     = StepDirectionEnum::kIncrease;
            step.numberOfSteps = 1;
            EXPECT_TRUE(tester.Invoke(step).IsSuccess());
            EXPECT_EQ(cluster.GetTargetState().Value().position.Value().Value(), stepValue);
            step.direction = StepDirectionEnum::kDecrease;
            EXPECT_TRUE(tester.Invoke(step).IsSuccess());
            EXPECT_EQ(cluster.GetTargetState().Value().position.Value().Value(), 0);
            if (limitation)
            {
                EXPECT_EQ(cluster.SetLimitRange({ 0, resolution }), CHIP_NO_ERROR);
                if (resolution > 1)
                {
                    EXPECT_EQ(cluster.SetLimitRange({ 0, static_cast<Percent100ths>(resolution - 1) }),
                              CHIP_ERROR_INVALID_ARGUMENT);
                }
            }
            cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        }
    }
}

TEST_F(TestClosureDimensionCluster, TestInactivePositioningConfiguration)
{
    const Percent100ths unusedPositioningValues[] = { 0, 10001, 65535 };
    for (Percent100ths value : unusedPositioningValues)
    {
        ClosureDimensionCluster::Config config(kTestEndpointId, mockDelegate);
        config.WithMotionLatching(AllLatchModes());
        config.mResolution = value;
        config.mStepValue  = value;
        ClosureDimensionCluster cluster(config);
        ClusterTester tester(cluster);
        ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
        std::vector<DataModel::AttributeEntry> expected(Attributes::kMandatoryMetadata.begin(),
                                                        Attributes::kMandatoryMetadata.end());
        expected.push_back(Attributes::LatchControlModes::kMetadataEntry);
        EXPECT_TRUE(IsAttributesListEqualTo(cluster, expected));
        EXPECT_EQ(cluster.SetTargetState(PositionState(1)), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
        EXPECT_EQ(cluster.SetLimitRange({ 0, 10000 }), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
        EXPECT_EQ(cluster.SetCurrentState(DataModel::MakeNullable(
                      GenericDimensionStateStruct(NullOptional, Optional(DataModel::MakeNullable(false)), NullOptional))),
                  CHIP_NO_ERROR);
        Commands::SetTarget::Type request;
        request.latch.SetValue(true);
        EXPECT_TRUE(tester.Invoke(request).IsSuccess());
        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    }
}

TEST_F(TestClosureDimensionCluster, TestInvalidPositioningRegistryReadback)
{
    for (bool contextFirst : { false, true })
    {
        ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(0, 1));
        ClusterTester tester(cluster);
        ServerClusterRegistration registration(cluster);
        ServerClusterInterfaceRegistry registry;
        if (contextFirst)
        {
            ASSERT_EQ(registry.SetContext(ServerClusterContext{ tester.GetServerClusterContext() }), CHIP_NO_ERROR);
        }
        ASSERT_EQ(registry.Register(registration), CHIP_NO_ERROR);
        if (!contextFirst)
        {
            EXPECT_EQ(registry.SetContext(ServerClusterContext{ tester.GetServerClusterContext() }), CHIP_ERROR_HAD_FAILURES);
        }
        EXPECT_EQ(registry.Get({ kTestEndpointId, ClosureDimension::Id }), &cluster);
        Percent100ths value = 0;
        EXPECT_EQ(tester.ReadAttribute(Attributes::Resolution::Id, value), CHIP_ERROR_INVALID_ARGUMENT);
        EXPECT_EQ(tester.ReadAttribute(Attributes::StepValue::Id, value), CHIP_ERROR_INVALID_ARGUMENT);
        registry.ClearContext();
        EXPECT_EQ(registry.Unregister(&cluster), CHIP_NO_ERROR);
    }
}

TEST_F(TestClosureDimensionCluster, TestInvalidPositioningOperations)
{
    enum class RegistrationMode
    {
        kDirect,
        kContextFirst,
        kRegistrationFirst,
    };
    for (auto mode : { RegistrationMode::kDirect, RegistrationMode::kContextFirst, RegistrationMode::kRegistrationFirst })
    {
        mockDelegate.Reset();
        ClosureDimensionCluster cluster(
            ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                .WithPositioning(100, 150)
                .WithUnit(ClosureUnitEnum::kMillimeter, DataModel::MakeNullable(Structs::UnitRangeStruct::Type{ 0, 1000 }))
                .WithLimitation({ 0, 10000 }));
        ClusterTester tester(cluster);
        ServerClusterRegistration registration(cluster);
        ServerClusterInterfaceRegistry registry;
        if (mode == RegistrationMode::kDirect)
        {
            auto context = tester.GetServerClusterContext();
            EXPECT_EQ(cluster.Startup(context), CHIP_ERROR_INVALID_ARGUMENT);
        }
        else
        {
            if (mode == RegistrationMode::kContextFirst)
            {
                ASSERT_EQ(registry.SetContext(ServerClusterContext{ tester.GetServerClusterContext() }), CHIP_NO_ERROR);
            }
            ASSERT_EQ(registry.Register(registration), CHIP_NO_ERROR);
            if (mode == RegistrationMode::kRegistrationFirst)
            {
                EXPECT_EQ(registry.SetContext(ServerClusterContext{ tester.GetServerClusterContext() }), CHIP_ERROR_HAD_FAILURES);
            }
            EXPECT_EQ(registry.Get({ kTestEndpointId, ClosureDimension::Id }), &cluster);
        }

        Commands::SetTarget::Type target;
        target.position.SetValue(100);
        EXPECT_EQ(tester.Invoke(target).status, CHIP_ERROR_INVALID_ARGUMENT);
        Commands::GroupedSetTarget::Type groupedTarget;
        groupedTarget.position.SetValue(100);
        EXPECT_EQ(tester.Invoke(groupedTarget).status, CHIP_ERROR_INVALID_ARGUMENT);
        Commands::Step::Type step;
        step.direction     = StepDirectionEnum::kIncrease;
        step.numberOfSteps = 1;
        EXPECT_EQ(tester.Invoke(step).status, CHIP_ERROR_INVALID_ARGUMENT);
        Commands::GroupedStep::Type groupedStep;
        groupedStep.direction     = StepDirectionEnum::kIncrease;
        groupedStep.numberOfSteps = 1;
        EXPECT_EQ(tester.Invoke(groupedStep).status, CHIP_ERROR_INVALID_ARGUMENT);

        EXPECT_EQ(cluster.SetCurrentState(PositionState(100)), CHIP_ERROR_INVALID_ARGUMENT);
        EXPECT_EQ(cluster.SetTargetState(PositionState(100)), CHIP_ERROR_INVALID_ARGUMENT);
        EXPECT_EQ(cluster.SetUnitRange(DataModel::MakeNullable(Structs::UnitRangeStruct::Type{ 100, 900 })),
                  CHIP_ERROR_INVALID_ARGUMENT);
        EXPECT_EQ(cluster.SetLimitRange({ 100, 9000 }), CHIP_ERROR_INVALID_ARGUMENT);
        EXPECT_TRUE(cluster.GetCurrentState().IsNull());
        EXPECT_TRUE(cluster.GetTargetState().IsNull());
        ASSERT_FALSE(cluster.GetUnitRange().IsNull());
        EXPECT_EQ(cluster.GetUnitRange().Value().min, 0);
        EXPECT_EQ(cluster.GetUnitRange().Value().max, 1000);
        EXPECT_EQ(cluster.GetLimitRange().min, 0);
        EXPECT_EQ(cluster.GetLimitRange().max, 10000);
        EXPECT_EQ(mockDelegate.setTargetCalls, 0);
        EXPECT_EQ(mockDelegate.stepCalls, 0);

        if (mode == RegistrationMode::kDirect)
        {
            cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        }
        else
        {
            registry.ClearContext();
            EXPECT_EQ(registry.Unregister(&cluster), CHIP_NO_ERROR);
        }
    }
}

TEST_F(TestClosureDimensionCluster, TestAttributesList)
{
    std::vector<DataModel::AttributeEntry> expectedAttributes(ClosureDimension::Attributes::kMandatoryMetadata.begin(),
                                                              ClosureDimension::Attributes::kMandatoryMetadata.end());
    // Add resolution and step value attributes as Positioning feature is added by default.
    expectedAttributes.push_back(ClosureDimension::Attributes::Resolution::kMetadataEntry);
    expectedAttributes.push_back(ClosureDimension::Attributes::StepValue::kMetadataEntry);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster, expectedAttributes));

    ClosureDimensionCluster latchCluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                             .WithPositioning(100, 1000)
                                             .WithMotionLatching(BitFlags<LatchControlModesBitmap>()));
    expectedAttributes.push_back(ClosureDimension::Attributes::LatchControlModes::kMetadataEntry);
    EXPECT_TRUE(IsAttributesListEqualTo(latchCluster, expectedAttributes));

    ClosureDimensionCluster unitCluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
            .WithPositioning(100, 1000)
            .WithUnit(ClosureUnitEnum::kMillimeter, DataModel::Nullable<Structs::UnitRangeStruct::Type>()));
    std::vector<DataModel::AttributeEntry> unitExpected(ClosureDimension::Attributes::kMandatoryMetadata.begin(),
                                                        ClosureDimension::Attributes::kMandatoryMetadata.end());
    unitExpected.push_back(ClosureDimension::Attributes::Resolution::kMetadataEntry);
    unitExpected.push_back(ClosureDimension::Attributes::StepValue::kMetadataEntry);
    unitExpected.push_back(ClosureDimension::Attributes::Unit::kMetadataEntry);
    unitExpected.push_back(ClosureDimension::Attributes::UnitRange::kMetadataEntry);
    EXPECT_TRUE(IsAttributesListEqualTo(unitCluster, unitExpected));
}

TEST_F(TestClosureDimensionCluster, TestMandatoryAcceptedCommands)
{
    // Step and grouped commands are added by default as Positioning feature is available by default.
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(mCluster,
                                              {
                                                  ClosureDimension::Commands::SetTarget::kMetadataEntry,
                                                  ClosureDimension::Commands::Step::kMetadataEntry,
                                                  ClosureDimension::Commands::GroupedSetTarget::kMetadataEntry,
                                                  ClosureDimension::Commands::GroupedStep::kMetadataEntry,
                                              }));
}

TEST_F(TestClosureDimensionCluster, TestAcceptedCommandsSetTargetOnlyWithoutPositioning)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithMotionLatching(BitFlags<LatchControlModesBitmap>()));
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                              {
                                                  ClosureDimension::Commands::SetTarget::kMetadataEntry,
                                                  ClosureDimension::Commands::GroupedSetTarget::kMetadataEntry,
                                              }));
}

TEST_F(TestClosureDimensionCluster, TestAccessFeatureMapAndAcceptedCommands)
{
    ClosureDimensionCluster accessCluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithAccess());
    ClusterTester tester(accessCluster);
    BitFlags<Feature> featureMap;
    EXPECT_EQ(tester.ReadAttribute(Attributes::FeatureMap::Id, featureMap), CHIP_NO_ERROR);
    EXPECT_EQ(featureMap, BitFlags<Feature>(Feature::kPositioning).Set(Feature::kAccess));

    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(accessCluster,
                                              {
                                                  ClosureDimension::Commands::SetTarget::kMetadataEntry,
                                                  ClosureDimension::Commands::Step::kMetadataEntry,
                                              }));
}

TEST_F(TestClosureDimensionCluster, TestConformanceAccess)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithAccess());
    EXPECT_EQ(cluster.GetFeatureMap(), BitFlags<Feature>(Feature::kPositioning).Set(Feature::kAccess));
}

TEST_F(TestClosureDimensionCluster, TestReadClusterRevision)
{
    uint16_t clusterRevision = 0;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision), CHIP_NO_ERROR);
    EXPECT_EQ(clusterRevision, kRevision);
}

TEST_F(TestClosureDimensionCluster, TestReadFeatureMap)
{
    BitFlags<Feature> featureMap;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap), CHIP_NO_ERROR);
    BitFlags<Feature> expected;
    expected.Set(Feature::kPositioning);
    EXPECT_EQ(featureMap, expected);
}

TEST_F(TestClosureDimensionCluster, TestSetCurrentStateFeatureValidation)
{
    EXPECT_EQ(mCluster.SetCurrentState(PositionState(5100)), CHIP_NO_ERROR);
    EXPECT_EQ(mCluster.GetCurrentState(), PositionState(5100));

    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithSpeed());
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    DataModel::Nullable<GenericDimensionStateStruct> withSpeed(GenericDimensionStateStruct(
        Optional(DataModel::MakeNullable<Percent100ths>(5000)), NullOptional, Optional(Globals::ThreeLevelAutoEnum::kLow)));
    EXPECT_EQ(cluster.SetCurrentState(withSpeed), CHIP_NO_ERROR);

    mockDelegate.Reset();
    DataModel::Nullable<GenericDimensionStateStruct> invalidSpeed(
        GenericDimensionStateStruct(Optional(DataModel::MakeNullable<Percent100ths>(5000)), NullOptional,
                                    Optional(Globals::ThreeLevelAutoEnum::kUnknownEnumValue)));
    EXPECT_EQ(cluster.SetCurrentState(invalidSpeed), CHIP_ERROR_INVALID_ARGUMENT);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestSetTargetStateFeatureValidation)
{
    EXPECT_EQ(mCluster.SetTargetState(PositionState(6000)), CHIP_NO_ERROR);
    EXPECT_EQ(mCluster.GetTargetState(), PositionState(6000));

    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithSpeed());
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    DataModel::Nullable<GenericDimensionStateStruct> withSpeed(GenericDimensionStateStruct(
        Optional(DataModel::MakeNullable<Percent100ths>(5000)), NullOptional, Optional(Globals::ThreeLevelAutoEnum::kHigh)));
    EXPECT_EQ(cluster.SetTargetState(withSpeed), CHIP_NO_ERROR);

    mockDelegate.Reset();
    DataModel::Nullable<GenericDimensionStateStruct> invalidSpeed(
        GenericDimensionStateStruct(Optional(DataModel::MakeNullable<Percent100ths>(5000)), NullOptional,
                                    Optional(Globals::ThreeLevelAutoEnum::kUnknownEnumValue)));
    EXPECT_EQ(cluster.SetTargetState(invalidSpeed), CHIP_ERROR_INVALID_ARGUMENT);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestResolutionAndStepValueFromConfig)
{
    // Verify resolution and stepValue set via Config at construction
    EXPECT_EQ(mCluster.GetResolution(), static_cast<Percent100ths>(100));
    EXPECT_EQ(mCluster.GetStepValue(), static_cast<Percent100ths>(1000));

    // Verify different values via Config (minimum valid value is 1)
    ClosureDimensionCluster clusterMin(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(1, 1));
    EXPECT_EQ(clusterMin.GetResolution(), static_cast<Percent100ths>(1));
    EXPECT_EQ(clusterMin.GetStepValue(), static_cast<Percent100ths>(1));

    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(200, 2000));
    EXPECT_EQ(cluster.GetResolution(), static_cast<Percent100ths>(200));
    EXPECT_EQ(cluster.GetStepValue(), static_cast<Percent100ths>(2000));
}

TEST_F(TestClosureDimensionCluster, TestUnitFromConfigAndUnitRangeSetter)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
            .WithPositioning(100, 1000)
            .WithUnit(ClosureUnitEnum::kMillimeter, DataModel::Nullable<Structs::UnitRangeStruct::Type>()));
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_EQ(cluster.GetUnit(), ClosureUnitEnum::kMillimeter);

    Structs::UnitRangeStruct::Type range{ .min = 0, .max = 1000 };
    EXPECT_EQ(cluster.SetUnitRange(DataModel::MakeNullable(range)), CHIP_NO_ERROR);
    EXPECT_FALSE(cluster.GetUnitRange().IsNull());
    EXPECT_EQ(cluster.GetUnitRange().Value().min, 0);
    EXPECT_EQ(cluster.GetUnitRange().Value().max, 1000);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestSetLimitRange)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithLimitation(Structs::RangePercent100thsStruct::Type{}));
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    Structs::RangePercent100thsStruct::Type lr{ .min = static_cast<Percent100ths>(0), .max = static_cast<Percent100ths>(10000) };
    EXPECT_EQ(cluster.SetLimitRange(lr), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetLimitRange().min, lr.min);
    EXPECT_EQ(cluster.GetLimitRange().max, lr.max);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestLatchControlModesFromConfig)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithMotionLatching(AllLatchModes()));
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_EQ(cluster.GetLatchControlModes(), AllLatchModes());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestTranslationDirectionInit)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithTranslation(TranslationDirectionEnum::kUpward));
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetTranslationDirection(), TranslationDirectionEnum::kUpward);
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestRotationAxisAndOverflowFromConfig)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithRotation(RotationAxisEnum::kCenteredVertical, OverflowEnum::kTopInside));
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetRotationAxis(), RotationAxisEnum::kCenteredVertical);
    EXPECT_EQ(cluster.GetOverflow(), OverflowEnum::kTopInside);
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestModulationTypeInit)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithModulation(ModulationTypeEnum::kOpacity));
    ASSERT_EQ(cluster.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetModulationType(), ModulationTypeEnum::kOpacity);
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetNoArguments)
{
    ClosureDimension::Commands::SetTarget::Type request;
    EXPECT_EQ(mClusterTester.Invoke(request).status, Status::InvalidCommand);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetSuccess)
{
    ClosureDimension::Commands::SetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(5200));
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.setTargetCalls, 1);
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    EXPECT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(5200));
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetConstraintError)
{
    ClosureDimension::Commands::SetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(10001));
    EXPECT_EQ(mClusterTester.Invoke(request).status, Status::ConstraintError);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetDelegateFailure)
{
    mockDelegate.setTargetStatus = Status::Busy;
    ClosureDimension::Commands::SetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(5300));
    EXPECT_EQ(mClusterTester.Invoke(request).status, Status::Failure);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetInvalidInStateWhenLatched)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithMotionLatching(AllLatchModes()));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionLatchSpeedState(5000, true, NullOptional)), CHIP_NO_ERROR);

    ClosureDimension::Commands::SetTarget::Type requestWithoutLatch;
    requestWithoutLatch.position.SetValue(static_cast<Percent100ths>(4000));
    EXPECT_EQ(tester.Invoke(requestWithoutLatch).status, Status::InvalidInState);

    ClosureDimension::Commands::SetTarget::Type requestWithLatchFalse;
    requestWithLatchFalse.position.SetValue(static_cast<Percent100ths>(4000));
    requestWithLatchFalse.latch.SetValue(false);
    EXPECT_TRUE(tester.Invoke(requestWithLatchFalse).IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleStepUnsupportedWithoutPositioning)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithMotionLatching(BitFlags<LatchControlModesBitmap>()));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 1;
    EXPECT_EQ(tester.Invoke(request).status, Status::UnsupportedCommand);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleStepConstraintError)
{
    // An out-of-range wire value is mapped to kUnknownEnumValue by the decoder; sending literal
    // kUnknownEnumValue is rejected by the encoder, so use an undefined value instead.
    ClosureDimension::Commands::Step::Type requestUnknownDirection;
    requestUnknownDirection.direction     = static_cast<StepDirectionEnum>(99);
    requestUnknownDirection.numberOfSteps = 1;
    EXPECT_EQ(mClusterTester.Invoke(requestUnknownDirection).status, Status::ConstraintError);

    ClosureDimension::Commands::Step::Type requestZeroSteps;
    requestZeroSteps.direction     = StepDirectionEnum::kIncrease;
    requestZeroSteps.numberOfSteps = 0;
    EXPECT_EQ(mClusterTester.Invoke(requestZeroSteps).status, Status::ConstraintError);
}

TEST_F(TestClosureDimensionCluster, TestHandleStepSuccess)
{
    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 2;
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.stepCalls, 1);
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    EXPECT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(7000)); // 5000 + 2 * 1000
}

TEST_F(TestClosureDimensionCluster, TestHandleStepWhenLatchedInvalidInState)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithMotionLatching(BitFlags<LatchControlModesBitmap>()));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionLatchSpeedState(5000, true, NullOptional)), CHIP_NO_ERROR);

    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 1;
    EXPECT_EQ(tester.Invoke(request).status, Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleStepDelegateFailure)
{
    mockDelegate.stepStatus = Status::Busy;
    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kDecrease;
    request.numberOfSteps = 1;
    EXPECT_EQ(mClusterTester.Invoke(request).status, Status::Failure);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetLatchOnlySuccess)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithMotionLatching(AllLatchModes()));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionLatchSpeedState(5000, false, NullOptional)), CHIP_NO_ERROR);

    ClosureDimension::Commands::SetTarget::Type request;
    request.latch.SetValue(true);
    EXPECT_TRUE(tester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.setTargetCalls, 1);
    DataModel::Nullable<GenericDimensionStateStruct> ts = cluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    ASSERT_TRUE(ts.Value().latch.HasValue());
    ASSERT_FALSE(ts.Value().latch.Value().IsNull());
    EXPECT_TRUE(ts.Value().latch.Value().Value());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetLatchTrueWithoutRemoteLatching)
{
    // Only RemoteUnlatching is allowed; latch=true should be rejected with InvalidInState.
    BitFlags<LatchControlModesBitmap> unlatching;
    unlatching.Set(LatchControlModesBitmap::kRemoteUnlatching);
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithMotionLatching(unlatching));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionLatchSpeedState(5000, false, NullOptional)), CHIP_NO_ERROR);

    ClosureDimension::Commands::SetTarget::Type request;
    request.latch.SetValue(true);
    EXPECT_EQ(tester.Invoke(request).status, Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetSpeedConstraintError)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithSpeed());
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionState(5000)), CHIP_NO_ERROR);

    // Literal kUnknownEnumValue is rejected at the encoder, so send an undefined wire value
    // that the decoder will map to kUnknownEnumValue.
    ClosureDimension::Commands::SetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(5000));
    request.speed.SetValue(static_cast<Globals::ThreeLevelAutoEnum>(99));
    EXPECT_EQ(tester.Invoke(request).status, Status::ConstraintError);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetPositionRoundedToResolution)
{
    // mCluster has Resolution = 100 (set via Config). 5150 should round to 5200.
    ClosureDimension::Commands::SetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(5150));
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());

    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(5200));
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetMaxPositionRoundsWithoutLimitation)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(3, 3));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionState(0)), CHIP_NO_ERROR);

    ClosureDimension::Commands::SetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(10000));
    EXPECT_TRUE(tester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.setTargetCalls, 1);
    EXPECT_EQ(mockDelegate.stepCalls, 0);
    ASSERT_TRUE(mockDelegate.lastSetTargetPosition.HasValue());
    EXPECT_EQ(mockDelegate.lastSetTargetPosition.Value(), static_cast<Percent100ths>(9999));
    EXPECT_FALSE(mockDelegate.lastSetTargetLatch.HasValue());
    EXPECT_FALSE(mockDelegate.lastSetTargetSpeed.HasValue());

    const DataModel::Nullable<GenericDimensionStateStruct> targetState = cluster.GetTargetState();
    ASSERT_FALSE(targetState.IsNull());
    ASSERT_TRUE(targetState.Value().position.HasValue());
    ASSERT_FALSE(targetState.Value().position.Value().IsNull());
    EXPECT_EQ(targetState.Value().position.Value().Value(), static_cast<Percent100ths>(9999));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_EQ(mockDelegate.setTargetCalls, 1);
    EXPECT_EQ(mockDelegate.stepCalls, 0);
}

TEST_F(TestClosureDimensionCluster, TestHandleSetTargetPositionClampedByLimitRange)
{
    ClosureDimensionCluster cluster(ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate)
                                        .WithPositioning(100, 1000)
                                        .WithLimitation(Structs::RangePercent100thsStruct::Type{}));
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    Structs::RangePercent100thsStruct::Type lr{ .min = static_cast<Percent100ths>(2000), .max = static_cast<Percent100ths>(5000) };
    ASSERT_EQ(cluster.SetLimitRange(lr), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionState(3000)), CHIP_NO_ERROR);

    // Position above max should clamp to LimitRange.max
    ClosureDimension::Commands::SetTarget::Type aboveMax;
    aboveMax.position.SetValue(static_cast<Percent100ths>(9000));
    EXPECT_TRUE(tester.Invoke(aboveMax).IsSuccess());
    {
        DataModel::Nullable<GenericDimensionStateStruct> ts = cluster.GetTargetState();
        ASSERT_FALSE(ts.IsNull());
        EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(5000));
    }

    // Position below min should clamp to LimitRange.min
    ClosureDimension::Commands::SetTarget::Type belowMin;
    belowMin.position.SetValue(static_cast<Percent100ths>(500));
    EXPECT_TRUE(tester.Invoke(belowMin).IsSuccess());
    {
        DataModel::Nullable<GenericDimensionStateStruct> ts = cluster.GetTargetState();
        ASSERT_FALSE(ts.IsNull());
        EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(2000));
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestHandleStepDecreaseSuccess)
{
    // SetUp: currentPosition=5000, stepValue=1000. Decrease by 2 steps -> 3000.
    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kDecrease;
    request.numberOfSteps = 2;
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.stepCalls, 1);
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(3000));
}

TEST_F(TestClosureDimensionCluster, TestHandleStepDecreaseClampsToZero)
{
    // Starting at 500, stepValue=1000. Decreasing by 1 would underflow; must clamp to 0.
    ASSERT_EQ(mCluster.SetCurrentState(PositionState(500)), CHIP_NO_ERROR);

    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kDecrease;
    request.numberOfSteps = 1;
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(0));
}

TEST_F(TestClosureDimensionCluster, TestHandleStepIncreaseClampsToMax)
{
    // Starting at 9500, stepValue=1000. Increasing by 1 would exceed max (10000); must clamp.
    ASSERT_EQ(mCluster.SetCurrentState(PositionState(9500)), CHIP_NO_ERROR);

    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 1;
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(10000));
}

TEST_F(TestClosureDimensionCluster, TestHandleStepSpeedConstraintError)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithSpeed());
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionState(5000)), CHIP_NO_ERROR);

    // Undefined wire value is decoded back to kUnknownEnumValue on the cluster side.
    ClosureDimension::Commands::Step::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 1;
    request.speed.SetValue(static_cast<Globals::ThreeLevelAutoEnum>(99));
    EXPECT_EQ(tester.Invoke(request).status, Status::ConstraintError);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestInvokeGroupedSetTargetSuccess)
{
    ClosureDimension::Commands::GroupedSetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(5200));
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.setTargetCalls, 1);
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(5200));
}

TEST_F(TestClosureDimensionCluster, TestInvokeGroupedStepSuccess)
{
    ClosureDimension::Commands::GroupedStep::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 2;
    EXPECT_TRUE(mClusterTester.Invoke(request).IsSuccess());
    EXPECT_EQ(mockDelegate.stepCalls, 1);
    DataModel::Nullable<GenericDimensionStateStruct> ts = mCluster.GetTargetState();
    ASSERT_FALSE(ts.IsNull());
    EXPECT_EQ(ts.Value().position.Value().Value(), static_cast<Percent100ths>(7000));
}

TEST_F(TestClosureDimensionCluster, TestInvokeGroupedSetTargetUnsupportedWithAccess)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithAccess());
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionState(5000)), CHIP_NO_ERROR);

    ClosureDimension::Commands::GroupedSetTarget::Type request;
    request.position.SetValue(static_cast<Percent100ths>(5200));
    EXPECT_EQ(tester.Invoke(request).status, Status::UnsupportedCommand);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestClosureDimensionCluster, TestInvokeGroupedStepUnsupportedWithAccess)
{
    ClosureDimensionCluster cluster(
        ClosureDimensionCluster::Config(kTestEndpointId, mockDelegate).WithPositioning(100, 1000).WithAccess());
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetCurrentState(PositionState(5000)), CHIP_NO_ERROR);

    ClosureDimension::Commands::GroupedStep::Type request;
    request.direction     = StepDirectionEnum::kIncrease;
    request.numberOfSteps = 1;
    EXPECT_EQ(tester.Invoke(request).status, Status::UnsupportedCommand);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}
