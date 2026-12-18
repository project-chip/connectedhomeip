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

#include <pw_unit_test/framework.h>

#include <optional>

#include <app/clusters/humidistat-server/HumidistatCluster.h>
#include <app/persistence/AttributePersistence.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/Humidistat/Commands.h>
#include <clusters/Humidistat/Metadata.h>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Humidistat;
using namespace chip::app::Clusters::Humidistat::Attributes;
using namespace chip::Protocols::InteractionModel;
using namespace chip::Testing;

using CSC = ClusterStatusCode;

struct TestHumidistatCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }

    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestServerClusterContext testContext;
};

constexpr EndpointId kTestEndpointId = 1;

TEST_F(TestHumidistatCluster, AttributeList)
{
    // Dehumidifier-only mode feature, no optional attributes enabled - only required attributes should be present.
    {
        HumidistatCluster cluster(kTestEndpointId, BitFlags<Feature>{ Feature::kDehumidifier }, {});

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                            }));
    }

    // Supports only Humidifier mode with sensor - only attributes relevant to that mode should be present, including optional
    // TargetSetpoint.
    {
        const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor, Feature::kColdMist };

        HumidistatCluster::OptionalAttributeSet optionalAttrs;
        optionalAttrs.Set<TargetSetpoint::Id>();

        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs);

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                UserSetpoint::kMetadataEntry,
                                                MinSetpoint::kMetadataEntry,
                                                MaxSetpoint::kMetadataEntry,
                                                Step::kMetadataEntry,
                                                TargetSetpoint::kMetadataEntry,
                                                MistType::kMetadataEntry,
                                            }));
    }

    // Support sensor without humidifier - only attributes relevant to sensor should be present, no MistType.
    {
        const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };

        HumidistatCluster::OptionalAttributeSet optionalAttrs;
        optionalAttrs.Set<TargetSetpoint::Id>();

        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs);

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                UserSetpoint::kMetadataEntry,
                                                MinSetpoint::kMetadataEntry,
                                                MaxSetpoint::kMetadataEntry,
                                                Step::kMetadataEntry,
                                                TargetSetpoint::kMetadataEntry,
                                            }));
    }

    // Support optimal with sensor - only attributes relevant to optimal should be present, including optional TargetSetpoint.
    {
        const BitFlags<Feature> features{ Feature::kOptimal, Feature::kSensor, Feature::kDehumidifier };

        HumidistatCluster::OptionalAttributeSet optionalAttrs;
        optionalAttrs.Set<TargetSetpoint::Id>();

        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs);

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                UserSetpoint::kMetadataEntry,
                                                MinSetpoint::kMetadataEntry,
                                                MaxSetpoint::kMetadataEntry,
                                                Step::kMetadataEntry,
                                                TargetSetpoint::kMetadataEntry,
                                                Optimal::kMetadataEntry,
                                            }));
    }

    // Support sensor alone without optional TargetSetpoint - only attributes relevant to sensor should be present, excluding
    // optional TargetSetpoint.
    {
        const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };

        HumidistatCluster cluster(kTestEndpointId, features, {});

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                UserSetpoint::kMetadataEntry,
                                                MinSetpoint::kMetadataEntry,
                                                MaxSetpoint::kMetadataEntry,
                                                Step::kMetadataEntry,
                                            }));
    }

    // Support continuous feature - only attributes relevant to continuous should be present.
    {
        const BitFlags<Feature> features{ Feature::kContinuous, Feature::kDehumidifier };

        HumidistatCluster::OptionalAttributeSet optionalAttrs;

        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs);

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                Continuous::kMetadataEntry,
                                            }));
    }

    // Support condensate pump feature - only condensate pump attributes should be added.
    {
        const BitFlags<Feature> features{ Feature::kDehumidifier, Feature::kCondPump };

        HumidistatCluster cluster(kTestEndpointId, features, {});

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                CondPumpEnabled::kMetadataEntry,
                                                CondRunCount::kMetadataEntry,
                                            }));
    }

    // Support sleep alone - only attributes relevant to sleep should be present.
    {
        const BitFlags<Feature> features{ Feature::kDehumidifier };

        HumidistatCluster::OptionalAttributeSet optionalAttrs;
        optionalAttrs.Set<Sleep::Id>();

        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs);

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                Sleep::kMetadataEntry,
                                            }));
    }

    // All features enabled, all optional attributes enabled - all attributes should be present.

    {
        const BitFlags<Feature> features{ Feature::kSensor, Feature::kHumidifier, Feature::kContinuous, Feature::kOptimal,
                                          Feature::kColdMist };

        HumidistatCluster::OptionalAttributeSet optionalAttrs;
        optionalAttrs.Set<Sleep::Id>().Set<TargetSetpoint::Id>();

        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs);

        ASSERT_TRUE(IsAttributesListEqualTo(cluster,
                                            {
                                                SupportedModes::kMetadataEntry,
                                                HumidistatMode::kMetadataEntry,
                                                HumidistatSystemState::kMetadataEntry,
                                                UserSetpoint::kMetadataEntry,
                                                MinSetpoint::kMetadataEntry,
                                                MaxSetpoint::kMetadataEntry,
                                                Step::kMetadataEntry,
                                                TargetSetpoint::kMetadataEntry,
                                                MistType::kMetadataEntry,
                                                Continuous::kMetadataEntry,
                                                Sleep::kMetadataEntry,
                                                Optimal::kMetadataEntry,
                                            }));
    }
}

TEST_F(TestHumidistatCluster, AcceptedCommandList)
{
    HumidistatCluster cluster(kTestEndpointId, BitFlags<Feature>{ Feature::kDehumidifier }, {});

    ASSERT_TRUE(IsAcceptedCommandsListEqualTo(cluster,
                                              {
                                                  Commands::SetSettings::kMetadataEntry,
                                              }));
}

TEST_F(TestHumidistatCluster, ReadAttributes)
{
    HumidistatCluster::StartupConfiguration config;
    config.systemState    = HumidistatSystemStateEnum::kHumidifying;
    config.mode           = HumidistatModeEnum::kHumidifier;
    config.userSetpoint   = 45;
    config.minSetpoint    = 10;
    config.maxSetpoint    = 80;
    config.step           = 5;
    config.targetSetpoint = 50;
    config.mistType       = chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold, MistTypeBitmap::kMistWarm);
    config.continuous     = true;
    config.sleep          = true;
    config.optimal        = false;

    const BitFlags<Feature> features{ Feature::kSensor,  Feature::kHumidifier, Feature::kContinuous,
                                      Feature::kOptimal, Feature::kColdMist,   Feature::kWarmMist };

    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>().Set<TargetSetpoint::Id>();

    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    ClusterTester tester(cluster);

    Attributes::SupportedModes::TypeInfo::DecodableType supportedModes;
    ASSERT_EQ(tester.ReadAttribute(SupportedModes::Id, supportedModes), CHIP_NO_ERROR);
    auto modesIt = supportedModes.begin();
    ASSERT_TRUE(modesIt.Next());
    EXPECT_EQ(modesIt.GetValue(), HumidistatModeEnum::kHumidifier);
    EXPECT_FALSE(modesIt.Next());

    HumidistatModeEnum mode{};
    ASSERT_EQ(tester.ReadAttribute(HumidistatMode::Id, mode), CHIP_NO_ERROR);
    ASSERT_EQ(mode, HumidistatModeEnum::kHumidifier);

    HumidistatSystemStateEnum state{};
    ASSERT_EQ(tester.ReadAttribute(HumidistatSystemState::Id, state), CHIP_NO_ERROR);
    ASSERT_EQ(state, HumidistatSystemStateEnum::kHumidifying);

    chip::Percent userSetpoint{};
    ASSERT_EQ(tester.ReadAttribute(UserSetpoint::Id, userSetpoint), CHIP_NO_ERROR);
    ASSERT_EQ(userSetpoint, config.userSetpoint);

    chip::Percent minSetpoint{};
    ASSERT_EQ(tester.ReadAttribute(MinSetpoint::Id, minSetpoint), CHIP_NO_ERROR);
    ASSERT_EQ(minSetpoint, config.minSetpoint);

    chip::Percent maxSetpoint{};
    ASSERT_EQ(tester.ReadAttribute(MaxSetpoint::Id, maxSetpoint), CHIP_NO_ERROR);
    ASSERT_EQ(maxSetpoint, config.maxSetpoint);

    chip::Percent step{};
    ASSERT_EQ(tester.ReadAttribute(Step::Id, step), CHIP_NO_ERROR);
    ASSERT_EQ(step, config.step);

    chip::Percent targetSetpoint{};
    ASSERT_EQ(tester.ReadAttribute(TargetSetpoint::Id, targetSetpoint), CHIP_NO_ERROR);
    ASSERT_EQ(targetSetpoint, config.targetSetpoint);

    chip::BitMask<MistTypeBitmap> mistType;
    ASSERT_EQ(tester.ReadAttribute(MistType::Id, mistType), CHIP_NO_ERROR);
    ASSERT_EQ(mistType.Raw(), config.mistType.Raw());

    bool continuous = false;
    ASSERT_EQ(tester.ReadAttribute(Continuous::Id, continuous), CHIP_NO_ERROR);
    ASSERT_EQ(continuous, config.continuous);

    bool sleep = false;
    ASSERT_EQ(tester.ReadAttribute(Sleep::Id, sleep), CHIP_NO_ERROR);
    ASSERT_EQ(sleep, config.sleep);

    bool optimal = true;
    ASSERT_EQ(tester.ReadAttribute(Optimal::Id, optimal), CHIP_NO_ERROR);
    ASSERT_EQ(optimal, config.optimal);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsMode)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kSensor, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Set mode to Humidifier
    {
        Commands::SetSettings::Type request;
        request.humidistatMode.SetValue(HumidistatModeEnum::kHumidifier);
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier);
        EXPECT_TRUE(tester.IsAttributeDirty(HumidistatMode::Id));
    }

    tester.GetDirtyList().clear();

    // Set mode to Dehumidifier
    {
        Commands::SetSettings::Type request;
        request.humidistatMode.SetValue(HumidistatModeEnum::kDehumidifier);
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kDehumidifier);
        EXPECT_TRUE(tester.IsAttributeDirty(HumidistatMode::Id));
    }

    tester.GetDirtyList().clear();

    // Set mode to unsupported value (Auto not enabled) — expect ConstraintError
    {
        Commands::SetSettings::Type request;
        request.humidistatMode.SetValue(HumidistatModeEnum::kAuto);
        auto result = tester.Invoke(request);
        EXPECT_FALSE(result.IsSuccess());
        EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::ConstraintError)));
        EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kDehumidifier); // unchanged
    }

    tester.GetDirtyList().clear();

    // No-op: set same mode again — no dirty notification
    {
        Commands::SetSettings::Type request;
        request.humidistatMode.SetValue(HumidistatModeEnum::kDehumidifier);
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_FALSE(tester.IsAttributeDirty(HumidistatMode::Id));
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, WriteAttributes)
{
    HumidistatCluster::StartupConfiguration config;
    config.mode         = HumidistatModeEnum::kDehumidifier;
    config.minSetpoint  = 20;
    config.maxSetpoint  = 80;
    config.step         = 10;
    config.userSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kSensor,  Feature::kContinuous,
                                      Feature::kOptimal,    Feature::kColdMist,     Feature::kCondPump };

    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>();

    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_EQ(tester.WriteAttribute(HumidistatMode::Id, HumidistatModeEnum::kHumidifier), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(UserSetpoint::Id, static_cast<chip::Percent>(60)), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(UserSetpoint::Id, static_cast<chip::Percent>(81)),
              CHIP_IM_GLOBAL_STATUS(ConstraintError)); // out of range
    EXPECT_EQ(tester.WriteAttribute(UserSetpoint::Id, static_cast<chip::Percent>(19)),
              CHIP_IM_GLOBAL_STATUS(ConstraintError)); // out of range
    EXPECT_EQ(tester.WriteAttribute(MistType::Id, chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold)), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(Continuous::Id, true), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(Sleep::Id, true), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(Optimal::Id, true), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(CondPumpEnabled::Id, true), CHIP_NO_ERROR);

    EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(cluster.GetUserSetpoint(), 60);
    EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    EXPECT_TRUE(cluster.GetContinuous());
    EXPECT_TRUE(cluster.GetSleep());
    EXPECT_TRUE(cluster.GetOptimal());
    EXPECT_TRUE(cluster.GetCondPumpEnabled());
    EXPECT_EQ(cluster.GetCondRunCount(), 0);

    bool condPumpEnabled = false;
    ASSERT_EQ(tester.ReadAttribute(CondPumpEnabled::Id, condPumpEnabled), CHIP_NO_ERROR);
    EXPECT_TRUE(condPumpEnabled);

    uint16_t condRunCount = 0;
    ASSERT_EQ(tester.ReadAttribute(CondRunCount::Id, condRunCount), CHIP_NO_ERROR);
    EXPECT_EQ(condRunCount, 0);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsUserSetpoint)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint  = 20;
    config.maxSetpoint  = 80;
    config.step         = 10;
    config.userSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {}, config);
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);
    ClusterTester tester(cluster);

    // Set step-aligned value
    {
        Commands::SetSettings::Type request;
        request.userSetpoint.SetValue(60);
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_EQ(cluster.GetUserSetpoint(), 60);
    }

    tester.GetDirtyList().clear();

    // Snap-to-nearest: 53 rounds to 50 (closer to 50 than 60)
    {
        Commands::SetSettings::Type request;
        request.userSetpoint.SetValue(53);
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_EQ(cluster.GetUserSetpoint(), 50);
    }

    tester.GetDirtyList().clear();

    // Snap-to-nearest: 56 rounds to 60 (closer to 60 than 50)
    {
        Commands::SetSettings::Type request;
        request.userSetpoint.SetValue(56);
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_EQ(cluster.GetUserSetpoint(), 60);
    }

    tester.GetDirtyList().clear();

    // Out of range — expect ConstraintError
    {
        Commands::SetSettings::Type request;
        request.userSetpoint.SetValue(90);
        auto result = tester.Invoke(request);
        EXPECT_FALSE(result.IsSuccess());
        EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::ConstraintError)));
        EXPECT_EQ(cluster.GetUserSetpoint(), 60); // unchanged
    }

    // Below range — expect ConstraintError
    {
        Commands::SetSettings::Type request;
        request.userSetpoint.SetValue(10);
        auto result = tester.Invoke(request);
        EXPECT_FALSE(result.IsSuccess());
        EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::ConstraintError)));
        EXPECT_EQ(cluster.GetUserSetpoint(), 60); // unchanged
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SnapToNearestStepBelowMin)
{
    // Regression: value < mMinSetpoint caused unsigned wrap-around in offset calculation.
    // The constructor calls SnapToNearestStep on config.userSetpoint without a prior range check.
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint  = 20;
    config.maxSetpoint  = 80;
    config.step         = 5;
    config.userSetpoint = 10; // below minSetpoint — triggers wrap-around without the fix

    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {}, config);
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    // Without the fix, wrap-around produces a garbage snapped value far above maxSetpoint.
    EXPECT_EQ(cluster.GetUserSetpoint(), 20);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsUnsupportedFieldsIgnored)
{
    // Cluster with only mode support and NO optional features — optional fields must be silently ignored.
    HumidistatCluster cluster(kTestEndpointId, BitFlags<Feature>{ Feature::kDehumidifier }, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetSettings::Type request;
    request.mistType.SetValue(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold));
    request.continuous.SetValue(true);
    request.sleep.SetValue(true);
    request.optimal.SetValue(true);
    request.userSetpoint.SetValue(42);

    auto result = tester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());

    // Nothing should have changed since optional features are not enabled.
    EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kDehumidifier);
    EXPECT_FALSE(tester.IsAttributeDirty(MistType::Id));
    EXPECT_FALSE(tester.IsAttributeDirty(Continuous::Id));
    EXPECT_FALSE(tester.IsAttributeDirty(Sleep::Id));
    EXPECT_FALSE(tester.IsAttributeDirty(Optimal::Id));
    EXPECT_FALSE(tester.IsAttributeDirty(UserSetpoint::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsMultipleFields)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint  = 0;
    config.maxSetpoint  = 100;
    config.step         = 5;
    config.userSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor,   Feature::kContinuous,
                                      Feature::kOptimal,    Feature::kColdMist, Feature::kWarmMist };

    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>();

    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Set multiple fields in a single command
    {
        Commands::SetSettings::Type request;
        request.humidistatMode.SetValue(HumidistatModeEnum::kHumidifier);
        request.userSetpoint.SetValue(65);
        request.mistType.SetValue(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm));
        request.continuous.SetValue(true);
        request.sleep.SetValue(true);
        request.optimal.SetValue(true);

        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());

        EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier);
        EXPECT_EQ(cluster.GetUserSetpoint(), 65);
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm).Raw());
        EXPECT_TRUE(cluster.GetContinuous());
        EXPECT_TRUE(cluster.GetSleep());
        EXPECT_TRUE(cluster.GetOptimal());

        EXPECT_FALSE(tester.IsAttributeDirty(HumidistatMode::Id));
        EXPECT_TRUE(tester.IsAttributeDirty(UserSetpoint::Id));
        EXPECT_TRUE(tester.IsAttributeDirty(MistType::Id));
        EXPECT_TRUE(tester.IsAttributeDirty(Continuous::Id));
        EXPECT_TRUE(tester.IsAttributeDirty(Sleep::Id));
        EXPECT_TRUE(tester.IsAttributeDirty(Optimal::Id));
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsMistTypeValidation)
{
    // Cluster with HUM + ColdMist only (no WarmMist)
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Setting ColdMist should succeed when mode is Humidifier
    {
        Commands::SetSettings::Type request;
        request.humidistatMode.SetValue(HumidistatModeEnum::kHumidifier);
        request.mistType.SetValue(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold));
        auto result = tester.Invoke(request);
        EXPECT_TRUE(result.IsSuccess());
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    }

    tester.GetDirtyList().clear();

    // Setting WarmMist should fail with ConstraintError (feature not supported)
    {
        Commands::SetSettings::Type request;
        request.mistType.SetValue(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm));
        auto result = tester.Invoke(request);
        EXPECT_FALSE(result.IsSuccess());
        EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::ConstraintError)));
        // MistType unchanged
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    }

    // An empty MistType is outside the attribute's 1 to 3 constraint.
    {
        Commands::SetSettings::Type request;
        request.mistType.SetValue(chip::BitMask<MistTypeBitmap>());
        auto result = tester.Invoke(request);
        EXPECT_FALSE(result.IsSuccess());
        EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::ConstraintError)));
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetMistTypeRejectsEmptyValue)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.SetMode(HumidistatModeEnum::kHumidifier), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetMistType(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold)), CHIP_NO_ERROR);
    tester.GetDirtyList().clear();

    EXPECT_EQ(cluster.SetMistType(chip::BitMask<MistTypeBitmap>()), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    EXPECT_FALSE(tester.IsAttributeDirty(MistType::Id));

    ASSERT_EQ(cluster.SetMistType(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold)), CHIP_NO_ERROR);
    tester.GetDirtyList().clear();

    // Exercise the WriteAttribute path as well, not just the direct setter.
    EXPECT_EQ(tester.WriteAttribute(MistType::Id, chip::BitMask<MistTypeBitmap>()), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    EXPECT_FALSE(tester.IsAttributeDirty(MistType::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, EmptyStartupMistTypeDefaultsToSupportedFeature)
{
    {
        HumidistatCluster cluster(kTestEndpointId, { Feature::kHumidifier, Feature::kColdMist }, {});
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    }

    {
        HumidistatCluster cluster(kTestEndpointId, { Feature::kHumidifier, Feature::kWarmMist }, {});
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm).Raw());
    }
}

TEST_F(TestHumidistatCluster, PersistedMistTypeFallsBackWhenNoSupportedBitsRemain)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kWarmMist };
    TestServerClusterContext context;
    AttributePersistence persistence{ context.AttributePersistenceProvider() };

    ASSERT_EQ(persistence.StoreNativeEndianValue(ConcreteAttributePath(kTestEndpointId, Humidistat::Id, MistType::Id),
                                                 chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw()),
              CHIP_NO_ERROR);

    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm).Raw());
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsEmptyCommand)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Empty command with no fields set — should succeed with no changes
    Commands::SetSettings::Type request;
    auto result = tester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(tester.GetDirtyList().empty());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsModeFailStopsProcessing)
{
    // If Mode fails, subsequent fields should not be applied.
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint  = 0;
    config.maxSetpoint  = 100;
    config.step         = 1;
    config.userSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {}, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetSettings::Type request;
    request.humidistatMode.SetValue(HumidistatModeEnum::kAuto); // unsupported
    request.userSetpoint.SetValue(75);

    auto result = tester.Invoke(request);
    EXPECT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::ConstraintError)));
    EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier); // unchanged
    EXPECT_EQ(cluster.GetUserSetpoint(), 50);                      // unchanged — not processed

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsCanDisallowContinuousTrueIndependently)
{
    const BitFlags<Feature> features{ Feature::kContinuous, Feature::kHumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    cluster.SetSetSettingsAllowContinuous(false);

    Commands::SetSettings::Type request;
    request.continuous.SetValue(true);

    auto result = tester.Invoke(request);
    EXPECT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::InvalidInState)));
    EXPECT_FALSE(cluster.GetContinuous());
    EXPECT_FALSE(tester.IsAttributeDirty(Continuous::Id));

    // Policy now enforced in setter as well.
    EXPECT_EQ(cluster.SetContinuous(true), CHIP_IM_GLOBAL_STATUS(InvalidInState));
    EXPECT_FALSE(cluster.GetContinuous());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsCanDisallowSleepTrueIndependently)
{
    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>();

    HumidistatCluster cluster(kTestEndpointId, { Feature::kHumidifier, Feature::kColdMist }, optionalAttrs);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    cluster.SetSetSettingsAllowSleep(false);

    Commands::SetSettings::Type request;
    request.sleep.SetValue(true);

    auto result = tester.Invoke(request);
    EXPECT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::InvalidInState)));
    EXPECT_FALSE(cluster.GetSleep());
    EXPECT_FALSE(tester.IsAttributeDirty(Sleep::Id));

    // Policy now enforced in setter as well.
    EXPECT_EQ(cluster.SetSleep(true), CHIP_IM_GLOBAL_STATUS(InvalidInState));
    EXPECT_FALSE(cluster.GetSleep());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetSettingsCanDisallowOptimalTrueIndependently)
{
    const BitFlags<Feature> features{ Feature::kOptimal, Feature::kSensor, Feature::kHumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    cluster.SetSetSettingsAllowOptimal(false);

    Commands::SetSettings::Type request;
    request.optimal.SetValue(true);

    auto result = tester.Invoke(request);
    EXPECT_FALSE(result.IsSuccess());
    EXPECT_EQ(result.GetStatusCode(), std::make_optional(CSC(Status::InvalidInState)));
    EXPECT_FALSE(cluster.GetOptimal());
    EXPECT_FALSE(tester.IsAttributeDirty(Optimal::Id));

    // Policy now enforced in setter as well.
    EXPECT_EQ(cluster.SetOptimal(true), CHIP_IM_GLOBAL_STATUS(InvalidInState));
    EXPECT_FALSE(cluster.GetOptimal());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, TestPersistence)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kSensor,   Feature::kContinuous,
                                      Feature::kOptimal,    Feature::kColdMist, Feature::kWarmMist };

    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>();

    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint  = 0;
    config.maxSetpoint  = 100;
    config.step         = 5;
    config.userSetpoint = 50;

    TestServerClusterContext context;

    // 1. Start cluster, set non-default values for all non-volatile attributes.
    {
        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
        ASSERT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_EQ(cluster.SetMode(HumidistatModeEnum::kHumidifier), CHIP_NO_ERROR);
        EXPECT_EQ(cluster.SetSystemState(HumidistatSystemStateEnum::kHumidifying), CHIP_NO_ERROR);
        EXPECT_EQ(cluster.SetUserSetpoint(75), CHIP_NO_ERROR);
        EXPECT_EQ(cluster.SetMistType(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm)), CHIP_NO_ERROR);
        EXPECT_EQ(cluster.SetContinuous(true), CHIP_NO_ERROR);
        EXPECT_EQ(cluster.SetSleep(true), CHIP_NO_ERROR);
        EXPECT_EQ(cluster.SetOptimal(true), CHIP_NO_ERROR);
    }

    // 2. New cluster instance with same storage context — values should be loaded from persistence,
    //    overriding the default StartupConfiguration.
    {
        HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
        ASSERT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

        EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier);
        EXPECT_EQ(cluster.GetSystemState(), HumidistatSystemStateEnum::kHumidifying);
        EXPECT_EQ(cluster.GetUserSetpoint(), 75);
        EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm).Raw());
        EXPECT_TRUE(cluster.GetContinuous());
        EXPECT_TRUE(cluster.GetSleep());
        EXPECT_TRUE(cluster.GetOptimal());
    }
}

TEST_F(TestHumidistatCluster, SetModeDoesNotAffectMistType)
{
    // Spec no longer relates MistType to Mode; changing Mode away from Humidifier SHALL NOT clear MistType.
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kColdMist, Feature::kSensor };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Set mode to Humidifier and set MistType
    ASSERT_EQ(cluster.SetMode(HumidistatModeEnum::kHumidifier), CHIP_NO_ERROR);
    ASSERT_EQ(cluster.SetMistType(chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold)), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());

    tester.GetDirtyList().clear();

    // Change mode away from Humidifier — MistType SHALL remain unchanged.
    ASSERT_EQ(cluster.SetMode(HumidistatModeEnum::kDehumidifier), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetMistType().Raw(), chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistCold).Raw());
    EXPECT_FALSE(tester.IsAttributeDirty(MistType::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, SetTargetSetpoint)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint    = 20;
    config.maxSetpoint    = 80;
    config.step           = 10;
    config.userSetpoint   = 50;
    config.targetSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };
    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<TargetSetpoint::Id>();
    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Set a valid in-range target setpoint
    EXPECT_EQ(cluster.SetTargetSetpoint(60), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetTargetSetpoint(), 60);
    EXPECT_TRUE(tester.IsAttributeDirty(TargetSetpoint::Id));

    tester.GetDirtyList().clear();

    // No-op: same value — no dirty notification
    EXPECT_EQ(cluster.SetTargetSetpoint(60), CHIP_NO_ERROR);
    EXPECT_FALSE(tester.IsAttributeDirty(TargetSetpoint::Id));

    // Out of range — expect ConstraintError
    EXPECT_EQ(cluster.SetTargetSetpoint(90), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(cluster.GetTargetSetpoint(), 60); // unchanged

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, UserSetpointSyncsTargetSetpointWhenSleepAndOptimalAreFalse)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint    = 20;
    config.maxSetpoint    = 80;
    config.step           = 10;
    config.userSetpoint   = 50;
    config.targetSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };
    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>().Set<TargetSetpoint::Id>();
    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    tester.GetDirtyList().clear();

    EXPECT_EQ(cluster.SetUserSetpoint(60), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetUserSetpoint(), 60);
    EXPECT_EQ(cluster.GetTargetSetpoint(), 60);
    EXPECT_TRUE(tester.IsAttributeDirty(UserSetpoint::Id));
    EXPECT_TRUE(tester.IsAttributeDirty(TargetSetpoint::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, UserSetpointDoesNotSyncHiddenTargetSetpoint)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint    = 20;
    config.maxSetpoint    = 80;
    config.step           = 10;
    config.userSetpoint   = 50;
    config.targetSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };
    HumidistatCluster cluster(kTestEndpointId, features, {}, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    tester.GetDirtyList().clear();

    EXPECT_EQ(cluster.SetUserSetpoint(60), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetUserSetpoint(), 60);
    EXPECT_EQ(cluster.GetTargetSetpoint(), 50);
    EXPECT_TRUE(tester.IsAttributeDirty(UserSetpoint::Id));
    EXPECT_FALSE(tester.IsAttributeDirty(TargetSetpoint::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, ClearingSleepSyncsTargetSetpointBackToUserSetpoint)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint    = 20;
    config.maxSetpoint    = 80;
    config.step           = 10;
    config.userSetpoint   = 50;
    config.targetSetpoint = 70;
    config.sleep          = true;

    const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };
    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>().Set<TargetSetpoint::Id>();
    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    tester.GetDirtyList().clear();

    EXPECT_EQ(cluster.SetSleep(false), CHIP_NO_ERROR);
    EXPECT_FALSE(cluster.GetSleep());
    EXPECT_EQ(cluster.GetTargetSetpoint(), cluster.GetUserSetpoint());
    EXPECT_TRUE(tester.IsAttributeDirty(Sleep::Id));
    EXPECT_TRUE(tester.IsAttributeDirty(TargetSetpoint::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

// Fake delegate for testing callback behavior
class FakeHumidistatDelegate : public HumidistatDelegate
{
public:
    void OnModeChanged(Humidistat::HumidistatModeEnum newMode) override
    {
        modeChangedCount++;
        lastMode = newMode;
    }

    void OnSystemStateChanged(Humidistat::HumidistatSystemStateEnum newSystemState) override
    {
        systemStateChangedCount++;
        lastSystemState = newSystemState;
    }

    void OnUserSetpointChanged(chip::Percent newUserSetpoint) override
    {
        userSetpointChangedCount++;
        lastUserSetpoint = newUserSetpoint;
    }

    void OnTargetSetpointChanged(chip::Percent newTargetSetpoint) override
    {
        targetSetpointChangedCount++;
        lastTargetSetpoint = newTargetSetpoint;
    }

    void OnMistTypeChanged(chip::BitMask<Humidistat::MistTypeBitmap> newMistType) override
    {
        mistTypeChangedCount++;
        lastMistType = newMistType;
    }

    void OnContinuousChanged(bool newContinuous) override
    {
        continuousChangedCount++;
        lastContinuous = newContinuous;
    }

    void OnSleepChanged(bool newSleep) override
    {
        sleepChangedCount++;
        lastSleep = newSleep;
    }

    void OnOptimalChanged(bool newOptimal) override
    {
        optimalChangedCount++;
        lastOptimal = newOptimal;
    }

    void OnCondPumpEnabledChanged(bool newCondPumpEnabled) override
    {
        condPumpEnabledChangedCount++;
        lastCondPumpEnabled = newCondPumpEnabled;
    }

    void OnCondRunCountChanged(uint16_t newCondRunCount) override
    {
        condRunCountChangedCount++;
        lastCondRunCount = newCondRunCount;
    }

    int modeChangedCount            = 0;
    int systemStateChangedCount     = 0;
    int userSetpointChangedCount    = 0;
    int targetSetpointChangedCount  = 0;
    int mistTypeChangedCount        = 0;
    int continuousChangedCount      = 0;
    int sleepChangedCount           = 0;
    int optimalChangedCount         = 0;
    int condPumpEnabledChangedCount = 0;
    int condRunCountChangedCount    = 0;

    std::optional<Humidistat::HumidistatModeEnum> lastMode;
    std::optional<Humidistat::HumidistatSystemStateEnum> lastSystemState;
    std::optional<chip::Percent> lastUserSetpoint;
    std::optional<chip::Percent> lastTargetSetpoint;
    std::optional<chip::BitMask<Humidistat::MistTypeBitmap>> lastMistType;
    std::optional<bool> lastContinuous;
    std::optional<bool> lastSleep;
    std::optional<bool> lastOptimal;
    std::optional<bool> lastCondPumpEnabled;
    std::optional<uint16_t> lastCondRunCount;
};

TEST_F(TestHumidistatCluster, DelegateCallback_OnModeChanged)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetMode(HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(delegate.modeChangedCount, 1);
    EXPECT_EQ(delegate.lastMode, std::optional<HumidistatModeEnum>(HumidistatModeEnum::kHumidifier));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnSystemStateChanged)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kColdMist, Feature::kWarmMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetSystemState(HumidistatSystemStateEnum::kHumidifying);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetSystemState(), HumidistatSystemStateEnum::kHumidifying);
    EXPECT_EQ(delegate.systemStateChangedCount, 1);
    EXPECT_EQ(delegate.lastSystemState, std::optional<HumidistatSystemStateEnum>(HumidistatSystemStateEnum::kHumidifying));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnUserSetpointChanged)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint  = 20;
    config.maxSetpoint  = 80;
    config.step         = 10;
    config.userSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };
    HumidistatCluster cluster(kTestEndpointId, features, {}, config);
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetUserSetpoint(60);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetUserSetpoint(), 60);
    EXPECT_EQ(delegate.userSetpointChangedCount, 1);
    EXPECT_EQ(delegate.lastUserSetpoint, std::optional<chip::Percent>(60));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnTargetSetpointChanged)
{
    HumidistatCluster::StartupConfiguration config;
    config.minSetpoint    = 20;
    config.maxSetpoint    = 80;
    config.step           = 10;
    config.userSetpoint   = 50;
    config.targetSetpoint = 50;

    const BitFlags<Feature> features{ Feature::kSensor, Feature::kDehumidifier };
    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<TargetSetpoint::Id>();
    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, config);
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetTargetSetpoint(70);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetTargetSetpoint(), 70);
    EXPECT_EQ(delegate.targetSetpointChangedCount, 1);
    EXPECT_EQ(delegate.lastTargetSetpoint, std::optional<chip::Percent>(70));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnMistTypeChanged)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kColdMist, Feature::kWarmMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ClusterTester tester(cluster);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    // SetMode to Humidifier first so MistType can be set
    ASSERT_EQ(cluster.SetMode(HumidistatModeEnum::kHumidifier), CHIP_NO_ERROR);

    const auto expectedMistType = chip::BitMask<MistTypeBitmap>(MistTypeBitmap::kMistWarm);

    CHIP_ERROR err = cluster.SetMistType(expectedMistType);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetMistType().Raw(), expectedMistType.Raw());
    EXPECT_EQ(delegate.mistTypeChangedCount, 1);
    if (!delegate.lastMistType.has_value())
    {
        ADD_FAILURE() << "Expected lastMistType to be set";
    }
    else
    {
        EXPECT_EQ(delegate.lastMistType->Raw(), expectedMistType.Raw());
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnContinuousChanged)
{
    const BitFlags<Feature> features{ Feature::kContinuous, Feature::kDehumidifier };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetContinuous(true);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_TRUE(cluster.GetContinuous());
    EXPECT_EQ(delegate.continuousChangedCount, 1);
    EXPECT_EQ(delegate.lastContinuous, std::optional<bool>(true));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnSleepChanged)
{
    const BitFlags<Feature> features{ Feature::kDehumidifier };
    HumidistatCluster::OptionalAttributeSet optionalAttrs;
    optionalAttrs.Set<Sleep::Id>();

    HumidistatCluster cluster(kTestEndpointId, features, optionalAttrs, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetSleep(true);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_TRUE(cluster.GetSleep());
    EXPECT_EQ(delegate.sleepChangedCount, 1);
    EXPECT_EQ(delegate.lastSleep, std::optional<bool>(true));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnOptimalChanged)
{
    const BitFlags<Feature> features{ Feature::kOptimal, Feature::kDehumidifier };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetOptimal(true);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_TRUE(cluster.GetOptimal());
    EXPECT_EQ(delegate.optimalChangedCount, 1);
    EXPECT_EQ(delegate.lastOptimal, std::optional<bool>(true));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_OnCondPumpChanged)
{
    const BitFlags<Feature> features{ Feature::kDehumidifier, Feature::kCondPump };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    CHIP_ERROR err = cluster.SetCondPumpEnabled(true);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_TRUE(cluster.GetCondPumpEnabled());
    EXPECT_EQ(cluster.GetCondRunCount(), 0);
    EXPECT_EQ(delegate.condPumpEnabledChangedCount, 1);
    EXPECT_EQ(delegate.lastCondPumpEnabled, std::optional<bool>(true));
    EXPECT_EQ(delegate.condRunCountChangedCount, 0);
    EXPECT_EQ(delegate.lastCondRunCount, std::nullopt);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, CondRunCountIsApplicationDriven)
{
    const BitFlags<Feature> features{ Feature::kDehumidifier, Feature::kCondPump };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    EXPECT_EQ(cluster.SetCondPumpEnabled(true), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetCondRunCount(), 0);

    EXPECT_EQ(cluster.IncrementCondRunCount(), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.IncrementCondRunCount(), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetCondRunCount(), 2);
    EXPECT_EQ(delegate.condRunCountChangedCount, 2);
    EXPECT_EQ(delegate.lastCondRunCount, std::optional<uint16_t>(2));

    EXPECT_EQ(cluster.ResetCondRunCount(), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetCondRunCount(), 0);
    EXPECT_EQ(delegate.condRunCountChangedCount, 3);
    EXPECT_EQ(delegate.lastCondRunCount, std::optional<uint16_t>(0));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_NullptrSafe)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    // No delegate set (implicitly nullptr) — should not crash
    CHIP_ERROR err = cluster.SetMode(HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetMode(), HumidistatModeEnum::kHumidifier);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_SetDelegateTwice)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate1;
    FakeHumidistatDelegate delegate2;

    // Set first delegate
    cluster.SetDelegate(&delegate1);

    // Replace delegate with second one
    cluster.SetDelegate(&delegate2);

    // Only delegate2 should be called
    CHIP_ERROR err = cluster.SetMode(HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(delegate1.modeChangedCount, 0);
    EXPECT_EQ(delegate2.modeChangedCount, 1);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestHumidistatCluster, DelegateCallback_NoCallOnNoChange)
{
    const BitFlags<Feature> features{ Feature::kHumidifier, Feature::kDehumidifier, Feature::kColdMist };
    HumidistatCluster cluster(kTestEndpointId, features, {});
    ASSERT_EQ(cluster.Startup(testContext.Get()), CHIP_NO_ERROR);

    FakeHumidistatDelegate delegate;
    cluster.SetDelegate(&delegate);

    // First call: value changes
    CHIP_ERROR err1 = cluster.SetMode(HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(err1, CHIP_NO_ERROR);

    // Second call: no change (no-op)
    CHIP_ERROR err2 = cluster.SetMode(HumidistatModeEnum::kHumidifier);
    EXPECT_EQ(err2, CHIP_NO_ERROR);
    EXPECT_EQ(delegate.modeChangedCount, 1);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
