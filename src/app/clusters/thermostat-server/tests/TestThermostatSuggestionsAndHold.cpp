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

#include "ThermostatTestCommon.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Commands.h>
#include <app/clusters/thermostat-server/ThermostatSuggestionStructWithOwnedMembers.h>
#include <clusters/Thermostat/Metadata.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Thermostat;
using namespace chip::app::Clusters::Thermostat::Attributes;
using namespace chip::app::Clusters::Thermostat::Commands;
using namespace chip::Protocols::InteractionModel;
using namespace chip::System::Clock;
using namespace chip::Testing;

namespace {

constexpr uint64_t kValidRealTimeMicroseconds = 1700000000ULL * 1000000ULL; // Post-2020 Unix timestamp

TEST(TestThermostatSuggestionStruct, TestStructOperations)
{
    ThermostatSuggestionStructWithOwnedMembers suggestion;
    suggestion.SetUniqueID(42);
    EXPECT_EQ(suggestion.GetUniqueID(), 42);

    uint8_t handleBytes[] = { 0x11, 0x22, 0x33, 0x44 };
    ByteSpan handle(handleBytes);
    EXPECT_EQ(suggestion.SetPresetHandle(handle), CHIP_NO_ERROR);
    EXPECT_TRUE(suggestion.GetPresetHandle().data_equal(handle));

    // Exceeding preset handle size
    uint8_t largeHandle[kThermostatSuggestionPresetHandleSize + 1];
    EXPECT_EQ(suggestion.SetPresetHandle(ByteSpan(largeHandle)), CHIP_ERROR_NO_MEMORY);

    suggestion.SetEffectiveTime(Seconds32(100));
    EXPECT_EQ(suggestion.GetEffectiveTime(), Seconds32(100));

    suggestion.SetExpirationTime(Seconds32(200));
    EXPECT_EQ(suggestion.GetExpirationTime(), Seconds32(200));

    // Copy constructor
    ThermostatSuggestionStructWithOwnedMembers copy(suggestion);
    EXPECT_EQ(copy.GetUniqueID(), 42);
    EXPECT_TRUE(copy.GetPresetHandle().data_equal(handle));
    EXPECT_EQ(copy.GetEffectiveTime(), Seconds32(100));
    EXPECT_EQ(copy.GetExpirationTime(), Seconds32(200));

    // Copy assignment
    ThermostatSuggestionStructWithOwnedMembers assigned;
    assigned = copy;
    EXPECT_EQ(assigned.GetUniqueID(), 42);
    EXPECT_TRUE(assigned.GetPresetHandle().data_equal(handle));

    // Assignment from base Struct
    Structs::ThermostatSuggestionStruct::Type baseStruct;
    baseStruct.uniqueID       = 99;
    baseStruct.presetHandle   = handle;
    baseStruct.effectiveTime  = 300;
    baseStruct.expirationTime = 400;

    assigned = baseStruct;
    EXPECT_EQ(assigned.GetUniqueID(), 99);
    EXPECT_EQ(assigned.GetEffectiveTime(), Seconds32(300));
    EXPECT_EQ(assigned.GetExpirationTime(), Seconds32(400));
}

TEST_F(ThermostatTestFixture, TestHoldAttributesReadWrite)
{
    mOptionalAttributes.TemperatureSetpointHold         = true;
    mOptionalAttributes.TemperatureSetpointHoldDuration = true;
    mOptionalAttributes.SetpointHoldExpiryTimestamp     = true;

    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling);
    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mHoldDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Read TemperatureSetpointHold
    TemperatureSetpointHoldEnum hold = TemperatureSetpointHoldEnum::kSetpointHoldOff;
    EXPECT_EQ(tester.ReadAttribute(TemperatureSetpointHold::Id, hold), Status::Success);
    EXPECT_EQ(hold, TemperatureSetpointHoldEnum::kSetpointHoldOff);

    // Write TemperatureSetpointHold
    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_EQ(mHoldDelegate.mHold, TemperatureSetpointHoldEnum::kSetpointHoldOn);
    EXPECT_TRUE(tester.IsAttributeDirty(TemperatureSetpointHold::Id));

    // Invalid enum
    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, static_cast<TemperatureSetpointHoldEnum>(0xFF)),
              Status::InvalidValue);

    // Read & Write TemperatureSetpointHoldDuration
    DataModel::Nullable<uint16_t> duration = 0;
    EXPECT_EQ(tester.ReadAttribute(TemperatureSetpointHoldDuration::Id, duration), Status::Success);
    ASSERT_FALSE(duration.IsNull());
    EXPECT_EQ(duration.Value(), 60);

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHoldDuration::Id, DataModel::MakeNullable<uint16_t>(120)), Status::Success);
    EXPECT_EQ(mHoldDelegate.mDuration.Value(), 120);

    // Duration exceeding max (1440 min) -> InvalidValue
    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHoldDuration::Id, DataModel::MakeNullable<uint16_t>(1500)),
              Status::InvalidValue);

    // Read & Write SetpointHoldExpiryTimestamp
    mHoldDelegate.mExpiryTimestamp          = 1234u;
    DataModel::Nullable<uint32_t> timestamp = 0;
    EXPECT_EQ(tester.ReadAttribute(SetpointHoldExpiryTimestamp::Id, timestamp), Status::Success);
    EXPECT_EQ(timestamp, DataModel::MakeNullable<uint32_t>(1234));

    EXPECT_EQ(tester.WriteAttribute(SetpointHoldExpiryTimestamp::Id, DataModel::MakeNullable<uint32_t>(12345678)), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp.Value(), 12345678u);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestHoldExpiryTimestampFollowsHoldAndDuration)
{
    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);
    uint32_t now = 0;
    ASSERT_EQ(GetClock_MatterEpochS(now), CHIP_NO_ERROR);

    mOptionalAttributes.TemperatureSetpointHold         = true;
    mOptionalAttributes.TemperatureSetpointHoldDuration = true;
    mOptionalAttributes.SetpointHoldExpiryTimestamp     = true;
    mHoldDelegate.mDuration.SetNull();
    mHoldDelegate.mExpiryTimestamp.SetNull();

    ThermostatCluster cluster(kTestEndpointId, BitFlags<Feature>(Feature::kHeating, Feature::kCooling), MakeConfig(),
                              mThermostatDelegate, mHeatingDelegate, mCoolingDelegate, mHoldDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Each write starts with an empty dirty list, so that the checks below only see its own notifications.
    auto writeHold = [&](TemperatureSetpointHoldEnum hold) {
        tester.GetDirtyList().clear();
        return tester.WriteAttribute(TemperatureSetpointHold::Id, hold);
    };
    auto writeDuration = [&](DataModel::Nullable<uint16_t> duration) {
        tester.GetDirtyList().clear();
        return tester.WriteAttribute(TemperatureSetpointHoldDuration::Id, duration);
    };

    // Hold on without a duration: no known expiry.
    EXPECT_EQ(writeHold(TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_TRUE(mHoldDelegate.mExpiryTimestamp.IsNull());
    EXPECT_FALSE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    // Setting the duration while the hold is on.
    EXPECT_EQ(writeDuration(DataModel::MakeNullable<uint16_t>(30)), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp, DataModel::MakeNullable(now + 30 * 60));
    EXPECT_TRUE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    // Writing the same duration again restarts the hold period.
    mockClock.AdvanceRealTime(Milliseconds64(10000));
    EXPECT_EQ(writeDuration(DataModel::MakeNullable<uint16_t>(30)), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp, DataModel::MakeNullable(now + 10 + 30 * 60));
    EXPECT_TRUE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    // Writing hold on again also restarts the hold period.
    mockClock.AdvanceRealTime(Milliseconds64(10000));
    EXPECT_EQ(writeHold(TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp, DataModel::MakeNullable(now + 20 + 30 * 60));
    EXPECT_TRUE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    EXPECT_EQ(writeDuration(DataModel::NullNullable), Status::Success);
    EXPECT_TRUE(mHoldDelegate.mExpiryTimestamp.IsNull());
    EXPECT_TRUE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    // Setting the duration while the hold is off, then turning the hold on and off.
    EXPECT_EQ(writeHold(TemperatureSetpointHoldEnum::kSetpointHoldOff), Status::Success);
    EXPECT_EQ(writeDuration(DataModel::MakeNullable<uint16_t>(1440)), Status::Success);
    EXPECT_TRUE(mHoldDelegate.mExpiryTimestamp.IsNull());
    EXPECT_EQ(writeHold(TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp, DataModel::MakeNullable(now + 20 + 1440 * 60));
    EXPECT_TRUE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));
    EXPECT_EQ(writeHold(TemperatureSetpointHoldEnum::kSetpointHoldOff), Status::Success);
    EXPECT_TRUE(mHoldDelegate.mExpiryTimestamp.IsNull());
    EXPECT_TRUE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestHoldExpiryTimestampIsNullWhenTimeIsUnknown)
{
    class NotSyncedClock : public System::Clock::Internal::RAIIMockClock
    {
        CHIP_ERROR GetClock_RealTime(Microseconds64 &) override { return CHIP_ERROR_REAL_TIME_NOT_SYNCED; }
        CHIP_ERROR GetClock_RealTimeMS(Milliseconds64 &) override { return CHIP_ERROR_REAL_TIME_NOT_SYNCED; }
    };
    NotSyncedClock notSyncedClock;

    mOptionalAttributes.TemperatureSetpointHold         = true;
    mOptionalAttributes.TemperatureSetpointHoldDuration = true;
    mOptionalAttributes.SetpointHoldExpiryTimestamp     = true;
    mHoldDelegate.mExpiryTimestamp                      = 1234u;

    ThermostatCluster cluster(kTestEndpointId, BitFlags<Feature>(Feature::kHeating, Feature::kCooling), MakeConfig(),
                              mThermostatDelegate, mHeatingDelegate, mCoolingDelegate, mHoldDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_TRUE(mHoldDelegate.mExpiryTimestamp.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestHoldWritesSucceedWhenExpiryTimestampUpdateFails)
{
    mOptionalAttributes.TemperatureSetpointHold         = true;
    mOptionalAttributes.TemperatureSetpointHoldDuration = true;
    mOptionalAttributes.SetpointHoldExpiryTimestamp     = true;
    mHoldDelegate.mSetExpiryStatus                      = Status::Failure;

    ThermostatCluster cluster(kTestEndpointId, BitFlags<Feature>(Feature::kHeating, Feature::kCooling), MakeConfig(),
                              mThermostatDelegate, mHeatingDelegate, mCoolingDelegate, mHoldDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_EQ(mHoldDelegate.mHold, TemperatureSetpointHoldEnum::kSetpointHoldOn);
    EXPECT_TRUE(tester.IsAttributeDirty(TemperatureSetpointHold::Id));

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHoldDuration::Id, DataModel::MakeNullable<uint16_t>(30)), Status::Success);
    EXPECT_EQ(mHoldDelegate.mDuration, DataModel::MakeNullable<uint16_t>(30));
    EXPECT_TRUE(tester.IsAttributeDirty(TemperatureSetpointHoldDuration::Id));

    EXPECT_FALSE(tester.IsAttributeDirty(SetpointHoldExpiryTimestamp::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestHoldExpiryTimestampUntouchedWhenUnsupported)
{
    mOptionalAttributes.TemperatureSetpointHold = true;
    mHoldDelegate.mExpiryTimestamp              = 1234u;

    ThermostatCluster cluster(kTestEndpointId, BitFlags<Feature>(Feature::kHeating, Feature::kCooling), MakeConfig(),
                              mThermostatDelegate, mHeatingDelegate, mCoolingDelegate, mHoldDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp, DataModel::MakeNullable<uint32_t>(1234));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestOccupancyFeatureAndEvents)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kOccupancy, Feature::kEvents);
    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mOccupancyDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Read Occupancy
    BitMask<OccupancyBitmap> occ = {};
    EXPECT_EQ(tester.ReadAttribute(Occupancy::Id, occ), Status::Success);
    EXPECT_TRUE(occ.Has(OccupancyBitmap::kOccupied));
    EXPECT_TRUE(cluster.IsOccupied());

    // Update Occupancy via cluster SetOccupancy
    BitMask<OccupancyBitmap> unocc;
    EXPECT_EQ(cluster.SetOccupancy(unocc), Status::Success);
    EXPECT_FALSE(cluster.IsOccupied());
    EXPECT_TRUE(tester.IsAttributeDirty(Occupancy::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestSuggestionsAttributesAndAddRemoveCommands)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 1, 2, 3, 4 };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Set up mock clock with 0 timestamp (unsynced Matter epoch)
    System::Clock::Internal::RAIIMockClock mockClock;

    // Read MaxThermostatSuggestions
    uint8_t maxSuggestions = 0;
    EXPECT_EQ(tester.ReadAttribute(MaxThermostatSuggestions::Id, maxSuggestions), Status::Success);
    EXPECT_EQ(maxSuggestions, 5);

    // 1. Trying to add suggestion without synced clock -> InvalidInState
    Commands::AddThermostatSuggestion::Type addCmd;
    addCmd.presetHandle        = ByteSpan(handle);
    addCmd.expirationInMinutes = 60;
    addCmd.effectiveTime       = DataModel::NullNullable;

    auto result = tester.Invoke(addCmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidInState));

    // 2. Set synced mock clock
    EXPECT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    // 3. Expiration out of bounds (< 30 or > 1440) -> ConstraintError
    addCmd.expirationInMinutes = 10;
    result                     = tester.Invoke(addCmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));

    addCmd.expirationInMinutes = 2000;
    result                     = tester.Invoke(addCmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));

    // 4. Non-existent preset handle -> NotFound
    uint8_t unknownHandle[4]   = { 9, 9, 9, 9 };
    addCmd.presetHandle        = ByteSpan(unknownHandle);
    addCmd.expirationInMinutes = 60;
    result                     = tester.Invoke(addCmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::NotFound));

    // 5. Valid suggestion add -> Success
    addCmd.presetHandle = ByteSpan(handle);
    result              = tester.Invoke(addCmd);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    uint8_t uniqueID = 0;
    if (result.response.has_value())
    {
        uniqueID = result.response.value().uniqueID;
        EXPECT_GT(uniqueID, 0);
    }

    EXPECT_EQ(mSuggestionsDelegate.mSuggestions.size(), 1u);
    EXPECT_TRUE(mSuggestionsDelegate.mReEvaluateCalled);
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::ThermostatSuggestions::Id));

    // 6. Remove suggestion with matching uniqueID -> Success
    Commands::RemoveThermostatSuggestion::Type removeCmd;
    removeCmd.uniqueID = uniqueID;
    auto removeResult  = tester.Invoke(removeCmd);
    EXPECT_TRUE(removeResult.IsSuccess());
    EXPECT_EQ(mSuggestionsDelegate.mSuggestions.size(), 0u);

    // 7. Remove non-existent suggestion -> NotFound
    removeCmd.uniqueID = 0xFE;
    removeResult       = tester.Invoke(removeCmd);
    EXPECT_EQ(removeResult.GetStatusCode(), ClusterStatusCode(Status::NotFound));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
