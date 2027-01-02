/*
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

#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

#include <app/clusters/valve-configuration-and-control-server/ValveConfigurationAndControlCluster.h>
#include <app/clusters/valve-configuration-and-control-server/valve-configuration-and-control-delegate.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <app/server-cluster/testing/AttributeTesting.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/ValveConfigurationAndControl/Attributes.h>
#include <clusters/ValveConfigurationAndControl/Commands.h>
#include <clusters/ValveConfigurationAndControl/Events.h>
#include <clusters/ValveConfigurationAndControl/Metadata.h>
#include <lib/support/TimeUtils.h>
#include <system/RAIIMockClock.h>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ValveConfigurationAndControl;
using namespace chip::app::Clusters::ValveConfigurationAndControl::Attributes;
using namespace chip::Testing;
using namespace chip::Protocols::InteractionModel;

class DummyDelegate : public Delegate
{
public:
    DummyDelegate(){};
    ~DummyDelegate() override = default;

    DataModel::Nullable<Percent> HandleOpenValve(DataModel::Nullable<Percent> level) override
    {
        return DataModel::Nullable<Percent>();
    }

    CHIP_ERROR HandleCloseValve() override { return CHIP_NO_ERROR; }

    void HandleRemainingDurationTick(uint32_t duration) override {}
};

class InstantDelegate : public Delegate
{
public:
    InstantDelegate(){};
    ~InstantDelegate() override = default;

    DataModel::Nullable<Percent> HandleOpenValve(DataModel::Nullable<Percent> level) override
    {
        return DataModel::Nullable<Percent>(100);
    }

    CHIP_ERROR HandleCloseValve() override { return CHIP_NO_ERROR; }

    void HandleRemainingDurationTick(uint32_t duration) override {}
};
class DummyTimeSyncTracker : public TimeSyncTracker
{
public:
    bool IsValidUTCTime() override { return false; }
};
class ValidTimeSyncTracker : public TimeSyncTracker
{
public:
    bool IsValidUTCTime() override { return true; }
};

struct TestValveConfigurationAndControlCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    TestValveConfigurationAndControlCluster() {}

    TestServerClusterContext testContext;
    DummyDelegate delegate;
    InstantDelegate instantDelegate;
    DummyTimeSyncTracker timeSyncTracker;
};

// Base configuration with no features or optional attributes
TEST_F(TestValveConfigurationAndControlCluster, AttributeTestEmptyOptional)
{
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = {},
        .optionalAttributeSet = {},
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = nullptr,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);

    ASSERT_TRUE(
        IsAttributesListEqualTo(valveCluster,
                                { OpenDuration::kMetadataEntry, DefaultOpenDuration::kMetadataEntry,
                                  RemainingDuration::kMetadataEntry, CurrentState::kMetadataEntry, TargetState::kMetadataEntry }));
}

// With optional ValveFault attribute
TEST_F(TestValveConfigurationAndControlCluster, AttributeTestValveFault)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<ValveFault::Id>();
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = {},
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = nullptr,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);

    ASSERT_TRUE(IsAttributesListEqualTo(valveCluster,
                                        { OpenDuration::kMetadataEntry, DefaultOpenDuration::kMetadataEntry,
                                          RemainingDuration::kMetadataEntry, CurrentState::kMetadataEntry,
                                          TargetState::kMetadataEntry, ValveFault::kMetadataEntry }));
}

// With Level feature (adds CurrentLevel, TargetLevel, and LevelStep attributes)
TEST_F(TestValveConfigurationAndControlCluster, AttributeTestLevelStep)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<LevelStep::Id>();
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = nullptr,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);

    ASSERT_TRUE(
        IsAttributesListEqualTo(valveCluster,
                                { OpenDuration::kMetadataEntry, DefaultOpenDuration::kMetadataEntry,
                                  RemainingDuration::kMetadataEntry, CurrentState::kMetadataEntry, TargetState::kMetadataEntry,
                                  CurrentLevel::kMetadataEntry, TargetLevel::kMetadataEntry, LevelStep::kMetadataEntry }));
}

// With optional DefaultOpenLevel attribute enabled.
TEST_F(TestValveConfigurationAndControlCluster, AttributeTestDefaultOpenLevel)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<DefaultOpenLevel::Id>();
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = nullptr,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);

    ASSERT_TRUE(
        IsAttributesListEqualTo(valveCluster,
                                { OpenDuration::kMetadataEntry, DefaultOpenDuration::kMetadataEntry,
                                  RemainingDuration::kMetadataEntry, CurrentState::kMetadataEntry, TargetState::kMetadataEntry,
                                  CurrentLevel::kMetadataEntry, TargetLevel::kMetadataEntry, DefaultOpenLevel::kMetadataEntry }));
}

// With TimeSync feature (adds AutoCloseTime attribute)
TEST_F(TestValveConfigurationAndControlCluster, AttributeTestTimeSync)
{
    const BitFlags<Feature> features{ Feature::kTimeSync };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = {},
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = nullptr,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_TRUE(IsAttributesListEqualTo(valveCluster,
                                        {
                                            OpenDuration::kMetadataEntry,
                                            DefaultOpenDuration::kMetadataEntry,
                                            AutoCloseTime::kMetadataEntry,
                                            RemainingDuration::kMetadataEntry,
                                            CurrentState::kMetadataEntry,
                                            TargetState::kMetadataEntry,
                                        }));
}

// With all the optional and feature attributes enabled.
TEST_F(TestValveConfigurationAndControlCluster, AttributeTestAll)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<ValveFault::Id>().Set<DefaultOpenLevel::Id>().Set<LevelStep::Id>();
    const BitFlags<Feature> features{ Feature::kTimeSync, Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = nullptr,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_TRUE(
        IsAttributesListEqualTo(valveCluster,
                                { OpenDuration::kMetadataEntry, DefaultOpenDuration::kMetadataEntry, AutoCloseTime::kMetadataEntry,
                                  RemainingDuration::kMetadataEntry, CurrentState::kMetadataEntry, TargetState::kMetadataEntry,
                                  CurrentLevel::kMetadataEntry, TargetLevel::kMetadataEntry, DefaultOpenLevel::kMetadataEntry,
                                  ValveFault::kMetadataEntry, LevelStep::kMetadataEntry }));
}

// Reading mandatory attributes
TEST_F(TestValveConfigurationAndControlCluster, ReadAttributeTestMandatory)
{
    const BitFlags<Feature> features;
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    uint16_t revision{};
    ASSERT_EQ(tester.ReadAttribute(ClusterRevision::Id, revision), CHIP_NO_ERROR);
    EXPECT_EQ(revision, kRevision);

    uint32_t featureMap{};
    ASSERT_EQ(tester.ReadAttribute(FeatureMap::Id, featureMap), CHIP_NO_ERROR);
    EXPECT_EQ(featureMap, features.Raw());

    OpenDuration::TypeInfo::DecodableType openDuration;
    ASSERT_EQ(tester.ReadAttribute(OpenDuration::Id, openDuration), CHIP_NO_ERROR);
    EXPECT_EQ(openDuration, DataModel::NullNullable);

    DefaultOpenDuration::TypeInfo::DecodableType defaultOpenDuration;
    ASSERT_EQ(tester.ReadAttribute(DefaultOpenDuration::Id, defaultOpenDuration), CHIP_NO_ERROR);
    EXPECT_EQ(defaultOpenDuration, DataModel::NullNullable);

    RemainingDuration::TypeInfo::DecodableType remainingDuration;
    ASSERT_EQ(tester.ReadAttribute(RemainingDuration::Id, remainingDuration), CHIP_NO_ERROR);
    EXPECT_EQ(remainingDuration, DataModel::NullNullable);

    CurrentState::TypeInfo::DecodableType currentState;
    ASSERT_EQ(tester.ReadAttribute(CurrentState::Id, currentState), CHIP_NO_ERROR);
    EXPECT_EQ(currentState, DataModel::NullNullable);

    TargetState::TypeInfo::DecodableType targetState;
    ASSERT_EQ(tester.ReadAttribute(TargetState::Id, targetState), CHIP_NO_ERROR);
    EXPECT_EQ(targetState, DataModel::NullNullable);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Reading with optional DefaultOpenLevel attribute
TEST_F(TestValveConfigurationAndControlCluster, ReadAttributeTestDefaultOpenLevel)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<DefaultOpenLevel::Id>();
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    uint16_t revision{};
    ASSERT_EQ(tester.ReadAttribute(ClusterRevision::Id, revision), CHIP_NO_ERROR);
    EXPECT_EQ(revision, kRevision);

    Percent defaultOpenLevel{};
    ASSERT_EQ(tester.ReadAttribute(DefaultOpenLevel::Id, defaultOpenLevel), CHIP_NO_ERROR);
    EXPECT_EQ(defaultOpenLevel, ValveConfigurationAndControlCluster::kDefaultOpenLevel);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// DefaultOpenLevel is constrained to 1 to 100 by the spec. Percent decodes as a plain uint8, so the
// cluster is responsible for rejecting values outside that range.
TEST_F(TestValveConfigurationAndControlCluster, WriteAttributeTestDefaultOpenLevelOutOfRange)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<DefaultOpenLevel::Id>();
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    constexpr Percent kBelowMin = ValveConfigurationAndControlCluster::kMinLevelValuePercent - 1;
    constexpr Percent kAboveMax = ValveConfigurationAndControlCluster::kMaxLevelValuePercent + 1;
    EXPECT_EQ(tester.WriteAttribute(DefaultOpenLevel::Id, kBelowMin), Status::ConstraintError);
    EXPECT_EQ(tester.WriteAttribute(DefaultOpenLevel::Id, kAboveMax), Status::ConstraintError);

    // A rejected write must leave the attribute unchanged.
    Percent defaultOpenLevel{};
    ASSERT_EQ(tester.ReadAttribute(DefaultOpenLevel::Id, defaultOpenLevel), CHIP_NO_ERROR);
    EXPECT_EQ(defaultOpenLevel, ValveConfigurationAndControlCluster::kDefaultOpenLevel);

    // A value inside the range is still accepted.
    constexpr Percent kInRange = 50;
    ASSERT_EQ(tester.WriteAttribute(DefaultOpenLevel::Id, kInRange), CHIP_NO_ERROR);
    ASSERT_EQ(tester.ReadAttribute(DefaultOpenLevel::Id, defaultOpenLevel), CHIP_NO_ERROR);
    EXPECT_EQ(defaultOpenLevel, kInRange);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Reading with optional ValveFault attribute
TEST_F(TestValveConfigurationAndControlCluster, ReadAttributeTestValveFault)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<ValveFault::Id>();
    const BitFlags<Feature> features;
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    BitMask<ValveFaultBitmap> valveFault;
    ASSERT_EQ(tester.ReadAttribute(ValveFault::Id, valveFault), CHIP_NO_ERROR);
    EXPECT_EQ(valveFault.Raw(), 0u);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Reading with Level feature
TEST_F(TestValveConfigurationAndControlCluster, ReadAttributeTestLevel)
{
    ValveConfigurationAndControlCluster::OptionalAttributeSet optionalAttributeSet;
    optionalAttributeSet.Set<LevelStep::Id>();
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = optionalAttributeSet,
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    CurrentLevel::TypeInfo::DecodableType currentLevel;
    ASSERT_EQ(tester.ReadAttribute(CurrentLevel::Id, currentLevel), CHIP_NO_ERROR);
    EXPECT_EQ(currentLevel, DataModel::NullNullable);

    TargetLevel::TypeInfo::DecodableType targetLevel;
    ASSERT_EQ(tester.ReadAttribute(TargetLevel::Id, targetLevel), CHIP_NO_ERROR);
    EXPECT_EQ(targetLevel, DataModel::NullNullable);

    uint8_t levelStep{};
    ASSERT_EQ(tester.ReadAttribute(LevelStep::Id, levelStep), CHIP_NO_ERROR);
    EXPECT_EQ(levelStep, ValveConfigurationAndControlCluster::kDefaultLevelStep);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Reading with TimeSync feature
TEST_F(TestValveConfigurationAndControlCluster, ReadAttributeTestTimeSync)
{
    const BitFlags<Feature> features{ Feature::kTimeSync };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    AutoCloseTime::TypeInfo::DecodableType autoCloseTime;
    ASSERT_EQ(tester.ReadAttribute(AutoCloseTime::Id, autoCloseTime), CHIP_NO_ERROR);
    EXPECT_EQ(autoCloseTime, DataModel::NullNullable);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Regression test: RemainingDuration * kMicrosecondsPerSecond (1000000) must be computed in 64-bit.
// RemainingDuration is uint32_t and kMicrosecondsPerSecond is int, so the product is evaluated in
// 32-bit arithmetic and wraps for RemainingDuration > ~4294 s, corrupting AutoCloseTime.
TEST_F(TestValveConfigurationAndControlCluster, UpdateAutoCloseTimeNoIntegerOverflow)
{
    const BitFlags<Feature> features{ Feature::kTimeSync };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    // Open with a duration whose microsecond conversion exceeds UINT32_MAX (> ~4294 s).
    Commands::Open::Type request;
    request.openDuration = MakeOptional(DataModel::Nullable<uint32_t>(5000));
    ASSERT_TRUE(tester.Invoke(request).IsSuccess());

    RemainingDuration::TypeInfo::DecodableType remaining;
    ASSERT_EQ(tester.ReadAttribute(RemainingDuration::Id, remaining), CHIP_NO_ERROR);
    ASSERT_FALSE(remaining.IsNull());
    const uint32_t rd = remaining.Value();
    ASSERT_GT(rd, 4294u); // ensure a 32-bit product would overflow

    // Arbitrary chip-epoch timestamp (microseconds) standing in for "now"; not a unit conversion.
    constexpr uint64_t kEpochMicros = 1700000000000000ULL;
    valveCluster.UpdateAutoCloseTime(kEpochMicros);

    AutoCloseTime::TypeInfo::DecodableType autoCloseTime;
    ASSERT_EQ(tester.ReadAttribute(AutoCloseTime::Id, autoCloseTime), CHIP_NO_ERROR);
    ASSERT_FALSE(autoCloseTime.IsNull());

    const uint64_t expected = static_cast<uint64_t>(rd) * kMicrosecondsPerSecond + kEpochMicros;
    EXPECT_EQ(autoCloseTime.Value(), expected);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Regression test for the same 32-bit overflow on the Open path: SetAutoCloseTime() computes
// OpenDuration * kMicrosecondsPerSecond, which must be done in 64-bit. This path requires a
// synchronized UTC time, so the real-time clock is mocked to a fixed value.
TEST_F(TestValveConfigurationAndControlCluster, SetAutoCloseTimeNoIntegerOverflow)
{
    System::Clock::Internal::RAIIMockClock mockClock;
    // Fixed UTC time well after the CHIP epoch (~2023-11-14) so UnixEpochToChipEpochMicros succeeds.
    constexpr uint64_t kMockUnixMicros = 1700000000000000ULL;
    ASSERT_EQ(mockClock.SetClock_RealTime(System::Clock::Microseconds64(kMockUnixMicros)), CHIP_NO_ERROR);

    uint64_t chipEpochMicros = 0;
    ASSERT_TRUE(UnixEpochToChipEpochMicros(kMockUnixMicros, chipEpochMicros));

    ValidTimeSyncTracker validTracker;
    const BitFlags<Feature> features{ Feature::kTimeSync };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &validTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    // OpenDuration whose microsecond conversion exceeds UINT32_MAX (> ~4294 s).
    constexpr uint32_t kOpenDurationSeconds = 5000;
    Commands::Open::Type request;
    request.openDuration = MakeOptional(DataModel::Nullable<uint32_t>(kOpenDurationSeconds));
    ASSERT_TRUE(tester.Invoke(request).IsSuccess());

    AutoCloseTime::TypeInfo::DecodableType autoCloseTime;
    ASSERT_EQ(tester.ReadAttribute(AutoCloseTime::Id, autoCloseTime), CHIP_NO_ERROR);
    ASSERT_FALSE(autoCloseTime.IsNull());

    const uint64_t expected = static_cast<uint64_t>(kOpenDurationSeconds) * kMicrosecondsPerSecond + chipEpochMicros;
    EXPECT_EQ(autoCloseTime.Value(), expected);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestValveConfigurationAndControlCluster, OpenCommandFieldsValidation)
{
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = {},
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    // Validate "min 1" constraint in OpenDuration field.
    Commands::Open::Type request;
    request.openDuration = MakeOptional(DataModel::Nullable<uint32_t>(0));
    request.targetLevel  = MakeOptional(Percent(10));

    auto result = tester.Invoke(request);
    ASSERT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));

    // Validate "min 1" constraint in TargetLevel field.
    request.openDuration = Optional<uint32_t>::Missing();
    request.targetLevel  = MakeOptional(Percent(0));

    result = tester.Invoke(request);
    ASSERT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));

    // Validate "max 100" constraint in TargetLevel field.
    request.targetLevel = MakeOptional(Percent(101));

    result = tester.Invoke(request);
    ASSERT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));
}

// TargetLevel is constrained to 1 to 100 by the spec. Percent decodes as a plain uint8, so the
// cluster has to reject values above 100 in a Level Valve.
TEST_F(TestValveConfigurationAndControlCluster, OpenCommandTargetLevelOutOfRange)
{
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    Commands::Open::Type request;
    request.openDuration = Optional<uint32_t>::Missing();
    request.targetLevel  = MakeOptional(Percent(ValveConfigurationAndControlCluster::kMaxLevelValuePercent + 1));

    auto result = tester.Invoke(request);
    ASSERT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));

    // The rejected command must not change TargetLevel.
    TargetLevel::TypeInfo::DecodableType targetLevel;
    ASSERT_EQ(tester.ReadAttribute(TargetLevel::Id, targetLevel), CHIP_NO_ERROR);
    EXPECT_EQ(targetLevel, DataModel::NullNullable);

    // The maximum value is accepted.
    request.targetLevel = MakeOptional(Percent(ValveConfigurationAndControlCluster::kMaxLevelValuePercent));

    result = tester.Invoke(request);
    ASSERT_TRUE(result.IsSuccess());

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Test Open command in a no-Level Valve with a DummyDelegate (non instant change).
TEST_F(TestValveConfigurationAndControlCluster, OpenCommandWithoutFault)
{
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = {},
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &delegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    Commands::Open::Type request;
    request.openDuration = Optional<uint32_t>::Missing();
    request.targetLevel  = Optional<Percent>::Missing();

    auto result = tester.Invoke(request);
    ASSERT_TRUE(result.IsSuccess());

    // CurrentState should have changed to Transitioning
    CurrentState::TypeInfo::DecodableType currentState;
    EXPECT_EQ(tester.ReadAttribute(CurrentState::Id, currentState), CHIP_NO_ERROR);
    EXPECT_EQ(currentState, ValveStateEnum::kTransitioning);
    // TargetState should have changed to Open
    TargetState::TypeInfo::DecodableType targetState;
    EXPECT_EQ(tester.ReadAttribute(TargetState::Id, targetState), CHIP_NO_ERROR);
    EXPECT_EQ(targetState, ValveStateEnum::kOpen);
    // OpenDuration should be equal to DefaultOpenDuration since it wasn't provided in the command
    DefaultOpenDuration::TypeInfo::DecodableType defaultOpenDuration;
    EXPECT_EQ(tester.ReadAttribute(DefaultOpenDuration::Id, defaultOpenDuration), CHIP_NO_ERROR);
    OpenDuration::TypeInfo::DecodableType openDuration;
    EXPECT_EQ(tester.ReadAttribute(OpenDuration::Id, openDuration), CHIP_NO_ERROR);
    EXPECT_EQ(defaultOpenDuration, openDuration);
    // RemainingDuration should be set to the same value as OpenDuration if read after setting it.
    RemainingDuration::TypeInfo::DecodableType remainingDuration;
    EXPECT_EQ(tester.ReadAttribute(RemainingDuration::Id, remainingDuration), CHIP_NO_ERROR);
    EXPECT_EQ(remainingDuration, openDuration);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Test Close command in a Level Valve with an InstantDelegate (instant change).
TEST_F(TestValveConfigurationAndControlCluster, CloseCommandWithoutFault)
{
    const BitFlags<Feature> features{ Feature::kLevel };
    ValveConfigurationAndControlCluster::StartupConfiguration config{ DataModel::NullNullable,
                                                                      ValveConfigurationAndControlCluster::kDefaultOpenLevel,
                                                                      ValveConfigurationAndControlCluster::kDefaultLevelStep };
    ValveConfigurationAndControlCluster::ValveContext context = {
        .features             = features,
        .optionalAttributeSet = ValveConfigurationAndControlCluster::OptionalAttributeSet(),
        .config               = config,
        .tsTracker            = &timeSyncTracker,
        .delegate             = &instantDelegate,
    };
    ValveConfigurationAndControlCluster valveCluster(kRootEndpointId, context);
    ASSERT_EQ(valveCluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(valveCluster);

    // First we need to send an Open command to change the status
    Commands::Open::Type openRequest;
    openRequest.openDuration = Optional<uint32_t>::Missing();
    openRequest.targetLevel  = Optional<Percent>::Missing();

    auto result = tester.Invoke(openRequest);
    ASSERT_TRUE(result.IsSuccess());

    // CurrentState should have changed to Open
    CurrentState::TypeInfo::DecodableType currentState;
    EXPECT_EQ(tester.ReadAttribute(CurrentState::Id, currentState), CHIP_NO_ERROR);
    EXPECT_EQ(currentState, ValveStateEnum::kOpen);
    // TargetState should have changed to null
    TargetState::TypeInfo::DecodableType targetState;
    EXPECT_EQ(tester.ReadAttribute(TargetState::Id, targetState), CHIP_NO_ERROR);
    EXPECT_EQ(targetState, DataModel::NullNullable);
    // OpenDuration should be equal to DefaultOpenDuration since it wasn't provided in the command
    DefaultOpenDuration::TypeInfo::DecodableType defaultOpenDuration;
    EXPECT_EQ(tester.ReadAttribute(DefaultOpenDuration::Id, defaultOpenDuration), CHIP_NO_ERROR);
    OpenDuration::TypeInfo::DecodableType openDuration;
    EXPECT_EQ(tester.ReadAttribute(OpenDuration::Id, openDuration), CHIP_NO_ERROR);
    EXPECT_EQ(defaultOpenDuration, openDuration);
    // RemainingDuration should be set to the same value as OpenDuration if read after setting it.
    RemainingDuration::TypeInfo::DecodableType remainingDuration;
    EXPECT_EQ(tester.ReadAttribute(RemainingDuration::Id, remainingDuration), CHIP_NO_ERROR);
    EXPECT_EQ(remainingDuration, openDuration);

    // Then we send the Close command.
    Commands::Close::Type closeRequest;

    result = tester.Invoke(closeRequest);
    ASSERT_TRUE(result.IsSuccess());

    // CurrentState should have changed to Transitioning
    EXPECT_EQ(tester.ReadAttribute(CurrentState::Id, currentState), CHIP_NO_ERROR);
    EXPECT_EQ(currentState, ValveStateEnum::kTransitioning);
    // TargetState should have changed to Close
    EXPECT_EQ(tester.ReadAttribute(TargetState::Id, targetState), CHIP_NO_ERROR);
    EXPECT_EQ(targetState, ValveStateEnum::kClosed);
    // OpenDuration should be null
    EXPECT_EQ(tester.ReadAttribute(OpenDuration::Id, openDuration), CHIP_NO_ERROR);
    EXPECT_EQ(openDuration, DataModel::NullNullable);
    // RemainingDuration should be set to null.
    EXPECT_EQ(tester.ReadAttribute(RemainingDuration::Id, remainingDuration), CHIP_NO_ERROR);
    EXPECT_EQ(remainingDuration, DataModel::NullNullable);

    valveCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
