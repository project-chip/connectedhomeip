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
#include <lib/support/Defer.h>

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
constexpr uint32_t kSecondsPerMinuteForTest   = 60;

using NotFollowingReason         = BitMask<ThermostatSuggestionNotFollowingReasonBitmap>;
using NullableCurrentSuggestion  = DataModel::Nullable<Structs::ThermostatSuggestionStruct::DecodableType>;
using NullableNotFollowingReason = DataModel::Nullable<NotFollowingReason>;

const uint8_t kHandleA[] = { 'A', 'A' };
const uint8_t kHandleB[] = { 'B', 'B' };

PresetStructWithOwnedMembers MakePreset(ByteSpan handle)
{
    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    preset.SetBuiltIn(DataModel::MakeNullable(false));
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(handle)), CHIP_NO_ERROR);
    return preset;
}

// Moves the wall clock and the cluster's timer forward together, so a re-evaluation timer fires at the time it was set for.
void AdvanceTime(System::Clock::Internal::RAIIMockClock & clock, TimerDelegateMock & timers, uint32_t seconds)
{
    Microseconds64 now;
    EXPECT_EQ(clock.GetClock_RealTime(now), CHIP_NO_ERROR);
    EXPECT_EQ(clock.SetClock_RealTime(now + Seconds64(seconds)), CHIP_NO_ERROR);
    timers.AdvanceClock(Milliseconds32(seconds * 1000));
}

std::optional<uint8_t> AddSuggestion(ClusterTester & tester, ByteSpan handle, DataModel::Nullable<uint32_t> effectiveTime,
                                     uint16_t expirationInMinutes = 30)
{
    Commands::AddThermostatSuggestion::Type addCmd;
    addCmd.presetHandle        = handle;
    addCmd.effectiveTime       = effectiveTime;
    addCmd.expirationInMinutes = expirationInMinutes;
    auto result                = tester.Invoke(addCmd);
    if (!result.IsSuccess() || !result.response.has_value())
    {
        return std::nullopt;
    }
    return result.response.value().uniqueID;
}

uint32_t NowMatterEpochS()
{
    uint32_t now = 0;
    EXPECT_EQ(System::Clock::GetClock_MatterEpochS(now), CHIP_NO_ERROR);
    return now;
}

bool ActivePresetIs(MockPresetsDelegate & presets, ByteSpan handle)
{
    return !presets.mActivePresetHandle.IsNull() && presets.mActivePresetHandle.Value().data_equal(handle);
}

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
    DataModel::Nullable<uint32_t> timestamp = 0;
    EXPECT_EQ(tester.ReadAttribute(SetpointHoldExpiryTimestamp::Id, timestamp), Status::Success);
    EXPECT_EQ(timestamp.Value(), 0u);

    EXPECT_EQ(tester.WriteAttribute(SetpointHoldExpiryTimestamp::Id, DataModel::MakeNullable<uint32_t>(12345678)), Status::Success);
    EXPECT_EQ(mHoldDelegate.mExpiryTimestamp.Value(), 12345678u);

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
    DataModel::Nullable<Structs::ThermostatSuggestionStruct::DecodableType> current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    ASSERT_FALSE(current.IsNull());
    EXPECT_EQ(current.Value().uniqueID, uniqueID);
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

TEST_F(ThermostatTestFixture, TestFollowingSuggestionActivatesPresetAndGeneratesEvent)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions,
                               Feature::kEvents);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    // Shuts the cluster down even when an ASSERT ends the test early, so its timer does not outlive it.
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable).has_value());

    EXPECT_TRUE(ActivePresetIs(mPresetsDelegate, ByteSpan(kHandleA)));
    NullableNotFollowingReason reason;
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    EXPECT_TRUE(reason.IsNull());

    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        EXPECT_EQ(event.value().eventOptions.mPath.mEventId, Events::ActivePresetChange::Id);
    }
}

TEST_F(ThermostatTestFixture, TestQueuedSuggestionBecomesCurrentAtItsEffectiveTime)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    auto uniqueID = AddSuggestion(tester, ByteSpan(kHandleA), DataModel::MakeNullable(NowMatterEpochS() + 60));
    ASSERT_TRUE(uniqueID.has_value());

    NullableCurrentSuggestion current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    EXPECT_TRUE(current.IsNull());
    EXPECT_TRUE(mPresetsDelegate.mActivePresetHandle.IsNull());

    AdvanceTime(mockClock, mMockTimerDelegate, 60);

    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    ASSERT_FALSE(current.IsNull());
    EXPECT_EQ(std::make_optional(current.Value().uniqueID), uniqueID);
    EXPECT_TRUE(ActivePresetIs(mPresetsDelegate, ByteSpan(kHandleA)));
}

TEST_F(ThermostatTestFixture, TestExpiredSuggestionIsRemovedWhenTheTimerFires)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable, 30).has_value());
    ASSERT_EQ(mSuggestionsDelegate.mSuggestions.size(), 1u);

    AdvanceTime(mockClock, mMockTimerDelegate, 30 * kSecondsPerMinuteForTest);

    EXPECT_TRUE(mSuggestionsDelegate.mSuggestions.empty());
    NullableCurrentSuggestion current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    EXPECT_TRUE(current.IsNull());
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::ThermostatSuggestions::Id));
}

TEST_F(ThermostatTestFixture, TestAddSucceedsWhenTheFullListHasOnlyExpiredEntries)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    for (uint8_t i = 0; i < mSuggestionsDelegate.mMaxSuggestions; i++)
    {
        ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable, 30).has_value());
    }

    // The wall clock jumps past every ExpirationTime without the re-evaluation timer firing.
    Microseconds64 now;
    ASSERT_EQ(mockClock.GetClock_RealTime(now), CHIP_NO_ERROR);
    ASSERT_EQ(mockClock.SetClock_RealTime(now + Seconds64(31 * kSecondsPerMinuteForTest)), CHIP_NO_ERROR);

    EXPECT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable, 30).has_value());
    EXPECT_EQ(mSuggestionsDelegate.mSuggestions.size(), 1u);
}

TEST_F(ThermostatTestFixture, TestLosingTimeSynchronizationClearsTheCurrentSuggestion)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable).has_value());

    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(0)), CHIP_NO_ERROR);
    cluster.ReEvaluateThermostatSuggestions();

    NullableCurrentSuggestion current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    EXPECT_TRUE(current.IsNull());
    NullableNotFollowingReason reason;
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    EXPECT_TRUE(reason.IsNull());
}

TEST_F(ThermostatTestFixture, TestOngoingHoldStopsFollowingAndReleasingItResumes)
{
    mOptionalAttributes.TemperatureSetpointHold = true;
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mHoldDelegate, mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable).has_value());

    NullableCurrentSuggestion current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    EXPECT_FALSE(current.IsNull());
    NullableNotFollowingReason reason;
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    ASSERT_FALSE(reason.IsNull());
    EXPECT_EQ(reason.Value(), NotFollowingReason(ThermostatSuggestionNotFollowingReasonBitmap::kOngoingHold));
    EXPECT_TRUE(mPresetsDelegate.mActivePresetHandle.IsNull());

    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOff), Status::Success);

    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    EXPECT_TRUE(reason.IsNull());
    EXPECT_TRUE(ActivePresetIs(mPresetsDelegate, ByteSpan(kHandleA)));
}

TEST_F(ThermostatTestFixture, TestRemovingAPresetRemovesTheSuggestionsThatUseIt)
{
    mOptionalAttributes.TemperatureSetpointHold = true;
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);

    Structs::PresetTypeStruct::Type presetType;
    presetType.presetScenario  = PresetScenarioEnum::kOccupied;
    presetType.numberOfPresets = 5;
    mPresetsDelegate.mPresetTypes.push_back(presetType);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleB)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mHoldDelegate, mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    // The hold keeps the entry current but its preset inactive, so the Presets commit may remove that preset.
    EXPECT_EQ(tester.WriteAttribute(TemperatureSetpointHold::Id, TemperatureSetpointHoldEnum::kSetpointHoldOn), Status::Success);
    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleB), DataModel::NullNullable).has_value());
    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleB), DataModel::MakeNullable(NowMatterEpochS() + 60)).has_value());
    ASSERT_EQ(mSuggestionsDelegate.mSuggestions.size(), 2u);

    Commands::AtomicRequest::Type req;
    req.requestType             = Globals::AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));
    ASSERT_TRUE(tester.Invoke(req).IsSuccess());

    Structs::PresetStruct::Type keep;
    keep.presetScenario = PresetScenarioEnum::kOccupied;
    keep.presetHandle   = DataModel::MakeNullable(ByteSpan(kHandleA));
    keep.builtIn        = DataModel::MakeNullable(false);
    std::vector<Structs::PresetStruct::Type> newPresets{ keep };
    auto listPayload = DataModel::List<const Structs::PresetStruct::Type>(newPresets.data(), newPresets.size());
    ASSERT_EQ(tester.WriteAttribute(Presets::Id, listPayload, ListWritingPattern::ReplaceAll), Status::Success);

    req.requestType = Globals::AtomicRequestTypeEnum::kCommitWrite;
    req.timeout     = NullOptional;
    auto result     = tester.Invoke(req);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }
    ASSERT_EQ(mPresetsDelegate.mPresets.size(), 1u);

    EXPECT_TRUE(mSuggestionsDelegate.mSuggestions.empty());
    NullableCurrentSuggestion current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    EXPECT_TRUE(current.IsNull());
}

TEST_F(ThermostatTestFixture, TestConflictingSuggestionsAreReported)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleB)));
    mSuggestionsDelegate.mReportConflict = true;

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable).has_value());
    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleB), DataModel::NullNullable).has_value());
    EXPECT_EQ(mSuggestionsDelegate.mLastCandidateCount, 2u);

    NullableCurrentSuggestion current;
    EXPECT_EQ(tester.ReadAttribute(CurrentThermostatSuggestion::Id, current), Status::Success);
    EXPECT_TRUE(current.IsNull());
    NullableNotFollowingReason reason;
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    ASSERT_FALSE(reason.IsNull());
    EXPECT_EQ(reason.Value(), NotFollowingReason(ThermostatSuggestionNotFollowingReasonBitmap::kConflictingSuggestions));
    EXPECT_TRUE(mPresetsDelegate.mActivePresetHandle.IsNull());
}

TEST_F(ThermostatTestFixture, TestManualPresetChangeOverridesTheSuggestionUntilItsPresetReturns)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSuggestions);
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleA)));
    mPresetsDelegate.mPresets.push_back(MakePreset(ByteSpan(kHandleB)));

    System::Clock::Internal::RAIIMockClock mockClock;
    ASSERT_EQ(mockClock.SetClock_RealTime(Microseconds64(kValidRealTimeMicroseconds)), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSuggestionsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::NullNullable).has_value());
    ASSERT_TRUE(ActivePresetIs(mPresetsDelegate, ByteSpan(kHandleA)));

    Commands::SetActivePresetRequest::Type setActive;
    setActive.presetHandle = DataModel::MakeNullable(ByteSpan(kHandleB));
    ASSERT_TRUE(tester.Invoke(setActive).IsSuccess());

    NullableNotFollowingReason reason;
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    ASSERT_FALSE(reason.IsNull());
    EXPECT_FALSE(reason.Value().HasAny());
    EXPECT_TRUE(ActivePresetIs(mPresetsDelegate, ByteSpan(kHandleB)));

    // A later re-evaluation, here from adding a suggestion that is not yet in effect, keeps the user's choice.
    ASSERT_TRUE(AddSuggestion(tester, ByteSpan(kHandleA), DataModel::MakeNullable(NowMatterEpochS() + 60)).has_value());
    EXPECT_TRUE(ActivePresetIs(mPresetsDelegate, ByteSpan(kHandleB)));
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    ASSERT_FALSE(reason.IsNull());
    EXPECT_FALSE(reason.Value().HasAny());

    setActive.presetHandle = DataModel::MakeNullable(ByteSpan(kHandleA));
    ASSERT_TRUE(tester.Invoke(setActive).IsSuccess());
    EXPECT_EQ(tester.ReadAttribute(ThermostatSuggestionNotFollowingReason::Id, reason), Status::Success);
    EXPECT_TRUE(reason.IsNull());
}

} // namespace
