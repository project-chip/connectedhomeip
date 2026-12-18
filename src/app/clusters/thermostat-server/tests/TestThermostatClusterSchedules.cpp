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
#include <app/clusters/thermostat-server/ScheduleStructWithOwnedMembers.h>
#include <clusters/Thermostat/Metadata.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Thermostat;
using namespace chip::app::Clusters::Thermostat::Attributes;
using namespace chip::app::Clusters::Thermostat::Commands;
using namespace chip::app::Clusters::Thermostat::Structs;
using namespace chip::Protocols::InteractionModel;
using namespace chip::Testing;
using chip::app::Clusters::Globals::AtomicRequestTypeEnum;

namespace {

constexpr uint8_t kTestMaxSchedules   = 2;
constexpr uint8_t kTestMaxTransitions = 4;
constexpr uint8_t kTestMaxPerDay      = 2;

ScheduleTransitionStruct::Type MakeScheduleTransition(uint16_t transitionTime, ScheduleDayOfWeekBitmap day)
{
    ScheduleTransitionStruct::Type transition;
    transition.transitionTime  = transitionTime;
    transition.dayOfWeek       = BitMask<ScheduleDayOfWeekBitmap>(day);
    transition.heatingSetpoint = MakeOptional(static_cast<int16_t>(2000));
    return transition;
}

DataModel::List<const ScheduleTransitionStruct::Type> DefaultScheduleTransitions()
{
    static const ScheduleTransitionStruct::Type kDefaultTransition = MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kMonday);
    return DataModel::List<const ScheduleTransitionStruct::Type>(&kDefaultTransition, 1);
}

ScheduleStruct::Type MakeSchedule(DataModel::Nullable<ByteSpan> handle, DataModel::Nullable<bool> builtIn, Optional<CharSpan> name,
                                  DataModel::List<const ScheduleTransitionStruct::Type> transitions)
{
    ScheduleStruct::Type schedule;
    schedule.scheduleHandle = handle;
    schedule.systemMode     = SystemModeEnum::kHeat;
    schedule.name           = name;
    schedule.presetHandle   = NullOptional;
    schedule.builtIn        = builtIn;
    schedule.transitions    = transitions.empty() ? DefaultScheduleTransitions() : transitions;
    return schedule;
}

// Builds an AtomicRequest payload of the given request type targeting the Schedules attribute.
Commands::AtomicRequest::Type MakeAtomicRequest(Globals::AtomicRequestTypeEnum requestType)
{
    static const AttributeId kAttrs[] = { Schedules::Id };
    Commands::AtomicRequest::Type request;
    request.requestType       = requestType;
    request.attributeRequests = DataModel::List<const AttributeId>(kAttrs);
    request.timeout           = MakeOptional(static_cast<uint16_t>(3000));
    return request;
}

struct ThermostatSchedulesTestFixture : public ThermostatTestFixture
{
    void SetUp() override
    {
        ThermostatTestFixture::SetUp();

        mSchedulesDelegate.mMaxSchedules                 = kTestMaxSchedules;
        mSchedulesDelegate.mMaxScheduleTransitions       = kTestMaxTransitions;
        mSchedulesDelegate.mMaxScheduleTransitionsPerDay = DataModel::MakeNullable(kTestMaxPerDay);
        mSchedulesDelegate.mScheduleTypes.push_back({
            .systemMode           = SystemModeEnum::kHeat,
            .numberOfSchedules    = kTestMaxSchedules,
            .scheduleTypeFeatures = static_cast<uint16_t>(to_underlying(ScheduleTypeFeaturesBitmap::kSupportsNames) |
                                                          to_underlying(ScheduleTypeFeaturesBitmap::kSupportsSetpoints)),
        });
    }

    BitFlags<Feature> Features() { return BitFlags<Feature>(Feature::kHeating, Feature::kMatterScheduleConfiguration); }
};

TEST_F(ThermostatSchedulesTestFixture, SchedulesAttributePresentWhenFeatureEnabled)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_TRUE(cluster.HasAttribute(Schedules::Id));
    EXPECT_TRUE(cluster.HasAttribute(ScheduleTypes::Id));
    EXPECT_TRUE(cluster.HasAttribute(NumberOfSchedules::Id));
    EXPECT_TRUE(cluster.HasAttribute(ActiveScheduleHandle::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, ReadNumberOfSchedulesAndTransitions)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    uint8_t numberOfSchedules = 0;
    EXPECT_EQ(tester.ReadAttribute(NumberOfSchedules::Id, numberOfSchedules), Status::Success);
    EXPECT_EQ(numberOfSchedules, kTestMaxSchedules);

    uint8_t numberOfTransitions = 0;
    EXPECT_EQ(tester.ReadAttribute(NumberOfScheduleTransitions::Id, numberOfTransitions), Status::Success);
    EXPECT_EQ(numberOfTransitions, kTestMaxTransitions);

    DataModel::Nullable<uint8_t> perDay;
    EXPECT_EQ(tester.ReadAttribute(NumberOfScheduleTransitionPerDay::Id, perDay), Status::Success);
    ASSERT_FALSE(perDay.IsNull());
    EXPECT_EQ(perDay.Value(), kTestMaxPerDay);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, ActiveScheduleHandleDefaultsToNull)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    DataModel::Nullable<ByteSpan> activeHandle;
    EXPECT_EQ(tester.ReadAttribute(ActiveScheduleHandle::Id, activeHandle), Status::Success);
    EXPECT_TRUE(activeHandle.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, SetActiveScheduleRequestWithUnknownHandleIsInvalidCommand)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetActiveScheduleRequest::Type request;
    const uint8_t handle[] = { 0x42 };
    request.scheduleHandle = ByteSpan(handle);

    auto result = tester.Invoke(request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, SetActiveScheduleRequestSucceedsAndGeneratesEvent)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId,
                              BitFlags<Feature>(Feature::kHeating, Feature::kMatterScheduleConfiguration, Feature::kEvents),
                              MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetActiveScheduleRequest::Type request;
    const uint8_t handle[] = { 0x01 };
    request.scheduleHandle = ByteSpan(handle);

    auto result = tester.Invoke(request);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(tester.IsAttributeDirty(ActiveScheduleHandle::Id));

    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        EXPECT_EQ(event.value().eventOptions.mPath.mEventId, Events::ActiveScheduleChange::Id);
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, SetActiveScheduleRequestWithActiveHandleGeneratesNoEvent)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId,
                              BitFlags<Feature>(Feature::kHeating, Feature::kMatterScheduleConfiguration, Feature::kEvents),
                              MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetActiveScheduleRequest::Type request;
    const uint8_t handle[] = { 0x01 };
    request.scheduleHandle = ByteSpan(handle);
    EXPECT_TRUE(tester.Invoke(request).IsSuccess());
    while (tester.GetNextGeneratedEvent().has_value())
    {
    }
    tester.GetDirtyList().clear();

    EXPECT_TRUE(tester.Invoke(request).IsSuccess());
    EXPECT_FALSE(tester.IsAttributeDirty(ActiveScheduleHandle::Id));
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, WriteToSchedulesOutsideAtomicWriteIsRejected)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    EXPECT_EQ(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll),
              Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, BeginWriteSeedsPendingSchedulesFromExistingList)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    auto beginResult = tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite));
    ASSERT_TRUE(beginResult.IsSuccess());

    ASSERT_EQ(mSchedulesDelegate.mPendingSchedules.size(), 1u);
    const auto & pending = mSchedulesDelegate.mPendingSchedules[0];
    EXPECT_EQ(pending.GetSystemMode(), SystemModeEnum::kHeat);
    ASSERT_FALSE(pending.GetScheduleHandle().IsNull());
    const uint8_t expectedHandle[] = { 0x01 };
    EXPECT_TRUE(pending.GetScheduleHandle().Value().data_equal(ByteSpan(expectedHandle)));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, PrecommitFailsWhenBuiltInScheduleIsRemoved)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Schedules::Id), Status::Success);
    // Simulate the client clearing the pending list without re-adding the built-in schedule.
    mSchedulesDelegate.ClearPendingScheduleList();

    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Schedules::Id), Status::ConstraintError);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, PrecommitSucceedsWhenBuiltInScheduleIsPreserved)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Schedules::Id), Status::Success);
    // OnAtomicWriteBegin's InitializePendingSchedules() already copied the built-in schedule into the pending
    // list, so it is preserved by default.
    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Schedules::Id), Status::Success);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleSucceedsAndAddsToPendingList)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_TRUE(writeStatus.IsSuccess());

    ASSERT_EQ(mSchedulesDelegate.mPendingSchedules.size(), 1u);
    // A null handle on input gets a handle auto-assigned by the delegate.
    EXPECT_FALSE(mSchedulesDelegate.mPendingSchedules[0].GetScheduleHandle().IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsOversizedHandle)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    uint8_t oversizedHandle[kScheduleHandleSize + 1] = {};
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::MakeNullable(ByteSpan(oversizedHandle)), DataModel::NullNullable,
                                                 NullOptional, DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsOversizedName)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    char oversizedName[kScheduleNameSize + 1];
    memset(oversizedName, 'a', sizeof(oversizedName));
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable,
                                                 MakeOptional(CharSpan(oversizedName, sizeof(oversizedName))),
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsWhenTotalTransitionsExceedMaximum)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // kTestMaxTransitions == 4; 5 transitions on 5 different days stays under the per-day limit (2) but exceeds
    // the delegate's total transition budget.
    ScheduleTransitionStruct::Type transitions[] = {
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kSunday),
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kMonday),
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kTuesday),
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kWednesday),
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kThursday),
    };
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ResourceExhausted));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsWhenPerDayTransitionLimitExceeded)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // kTestMaxPerDay == 2; 3 transitions on the same day exceeds the per-day limit.
    ScheduleTransitionStruct::Type transitions[] = {
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kMonday),
        MakeScheduleTransition(100, ScheduleDayOfWeekBitmap::kMonday),
        MakeScheduleTransition(200, ScheduleDayOfWeekBitmap::kMonday),
    };
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ResourceExhausted));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsUnknownScheduleHandle)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // Handle doesn't match any entry in the (empty) Schedules attribute list.
    const uint8_t unknownHandle[] = { 0xFF };
    ScheduleStruct::Type list[]   = { MakeSchedule(DataModel::MakeNullable(ByteSpan(unknownHandle)), DataModel::NullNullable,
                                                   NullOptional, DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(NotFound));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsBuiltInMismatch)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // The committed schedule 0x01 is built-in; claiming it is not is a constraint violation.
    const uint8_t handle[]      = { 0x01 };
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::MakeNullable(ByteSpan(handle)), DataModel::MakeNullable(false),
                                                 NullOptional, DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsDuplicatePendingHandle)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // Both list items reference the same existing schedule handle: ReplaceAll clears the pending list and then
    // appends the items one by one, so the first append succeeds and the second finds a pending entry with that
    // handle already there.
    const uint8_t handle[]      = { 0x01 };
    ScheduleStruct::Type item   = MakeSchedule(DataModel::MakeNullable(ByteSpan(handle)), DataModel::NullNullable, NullOptional,
                                               DataModel::List<const ScheduleTransitionStruct::Type>());
    ScheduleStruct::Type list[] = { item, item };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsWhenScheduleCountExceedsMaximum)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // kTestMaxSchedules == 2; a single ReplaceAll write with 3 new schedules exceeds it on the third entry.
    ScheduleStruct::Type newSchedule = MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                    DataModel::List<const ScheduleTransitionStruct::Type>());
    ScheduleStruct::Type list[]      = { newSchedule, newSchedule, newSchedule };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ResourceExhausted));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, FullAtomicWriteRoundTripAppendsAndCommitsNewSchedule)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    ASSERT_TRUE(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll)
                    .IsSuccess());

    auto commitResult = tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kCommitWrite));
    EXPECT_TRUE(commitResult.IsSuccess());

    ASSERT_EQ(mSchedulesDelegate.mSchedules.size(), 1u);
    EXPECT_FALSE(mSchedulesDelegate.mSchedules[0].GetScheduleHandle().IsNull());
    EXPECT_TRUE(tester.IsAttributeDirty(Schedules::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, RollbackWriteClearsPendingScheduleList)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());
    // BeginWrite's InitializePendingSchedules() seeded the pending list from the existing schedule.
    ASSERT_EQ(mSchedulesDelegate.mPendingSchedules.size(), 1u);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kRollbackWrite)).IsSuccess());

    EXPECT_TRUE(mSchedulesDelegate.mPendingSchedules.empty());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, ReadScheduleTypesReturnsConfiguredTypes)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ScheduleTypes::TypeInfo::DecodableType scheduleTypes;
    EXPECT_EQ(tester.ReadAttribute(ScheduleTypes::Id, scheduleTypes), Status::Success);

    auto iter = scheduleTypes.begin();
    ASSERT_TRUE(iter.Next());
    EXPECT_EQ(iter.GetValue().systemMode, SystemModeEnum::kHeat);
    EXPECT_FALSE(iter.Next());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, ReadSchedulesDuringAtomicWriteReturnsPendingList)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    ASSERT_TRUE(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll)
                    .IsSuccess());

    // The committed Schedules list is still empty; reading mid-session must surface the pending list instead.
    Schedules::TypeInfo::DecodableType schedules;
    EXPECT_EQ(tester.ReadAttribute(Schedules::Id, schedules), Status::Success);
    auto iter = schedules.begin();
    ASSERT_TRUE(iter.Next());
    EXPECT_FALSE(iter.Next());
    EXPECT_TRUE(mSchedulesDelegate.mSchedules.empty());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, WriteToSchedulesFromDifferentNodeDuringAtomicWriteIsInvalidInState)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    Access::SubjectDescriptor otherSubject;
    otherSubject.authMode    = Access::AuthMode::kCase;
    otherSubject.fabricIndex = Thermostat::kTestFabricIndex;
    otherSubject.subject     = Thermostat::kTestNodeId + 1;
    tester.SetSubjectDescriptor(otherSubject);

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    EXPECT_EQ(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll),
              CHIP_IM_GLOBAL_STATUS(InvalidInState));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendItemListOperationAppendsSingleSchedule)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // ClearAllThenAppendItems clears the pending list with a ReplaceAll-empty-list write, then appends this
    // schedule with an AppendItem write, exercising the AppendItem list-operation path.
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus            = tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list),
                                                        ListWritingPattern::ClearAllThenAppendItems);
    EXPECT_TRUE(writeStatus.IsSuccess());

    ASSERT_EQ(mSchedulesDelegate.mPendingSchedules.size(), 1u);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsOversizedPresetHandle)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    uint8_t oversizedPresetHandle[kScheduleHandleSize + 1] = {};
    ScheduleStruct::Type schedule = MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>());
    schedule.presetHandle         = MakeOptional(ByteSpan(oversizedPresetHandle));
    ScheduleStruct::Type list[]   = { schedule };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsOversizedTransitionPresetHandle)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    uint8_t oversizedHandle[kScheduleHandleSize + 1] = {};
    ScheduleTransitionStruct::Type transition        = MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kMonday);
    transition.presetHandle                          = MakeOptional(ByteSpan(oversizedHandle));
    ScheduleTransitionStruct::Type transitions[]     = { transition };
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsTooManyTransitionsHardCap)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // This hard cap (kScheduleTransitionsMax, the owned-storage capacity) is checked before the delegate's
    // configured per-schedule transition budget, so it fires regardless of day distribution.
    std::vector<ScheduleTransitionStruct::Type> transitions;
    for (unsigned i = 0; i < kScheduleTransitionsMax + 1; i++)
    {
        transitions.push_back(MakeScheduleTransition(static_cast<uint16_t>(i), ScheduleDayOfWeekBitmap::kMonday));
    }
    ScheduleStruct::Type list[] = { MakeSchedule(
        DataModel::NullNullable, DataModel::NullNullable, NullOptional,
        DataModel::List<const ScheduleTransitionStruct::Type>(transitions.data(), transitions.size())) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ResourceExhausted));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsInvalidSystemMode)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleStruct::Type schedule = MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>());
    schedule.systemMode           = static_cast<SystemModeEnum>(0xFF); // Not a known SystemModeEnum value.
    ScheduleStruct::Type list[]   = { schedule };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsBuiltInOnNewSchedule)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // A schedule with no handle is a new entry; claiming it is built-in is a constraint violation.
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::MakeNullable(true), NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsUnsupportedSystemMode)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // Only kHeat is registered in ScheduleTypes (see fixture SetUp); kCool has no configured schedule count.
    ScheduleStruct::Type schedule = MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>());
    schedule.systemMode           = SystemModeEnum::kCool;
    ScheduleStruct::Type list[]   = { schedule };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, ValidateTransitionsPerDaySkippedWhenNoLimitConfigured)
{
    mSchedulesDelegate.mMaxScheduleTransitionsPerDay = DataModel::NullNullable;

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // 3 transitions on the same day would exceed kTestMaxPerDay (2) if the per-day limit were enforced.
    ScheduleTransitionStruct::Type transitions[] = {
        MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kMonday),
        MakeScheduleTransition(100, ScheduleDayOfWeekBitmap::kMonday),
        MakeScheduleTransition(200, ScheduleDayOfWeekBitmap::kMonday),
    };
    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_TRUE(writeStatus.IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, PrecommitFailsWhenActiveScheduleHandleNotInPendingList)
{
    const uint8_t handle[] = { 0x05 };
    ASSERT_EQ(mSchedulesDelegate.SetActiveScheduleHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Schedules::Id), Status::Success);
    // No schedules exist, so the pending list seeded from the (empty) Schedules list does not contain the
    // previously-set ActiveScheduleHandle.
    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Schedules::Id), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, SetActiveScheduleRequestPropagatesDelegateSetError)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);
    mSchedulesDelegate.mSetActiveScheduleHandleError = CHIP_ERROR_INTERNAL;

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetActiveScheduleRequest::Type request;
    const uint8_t handle[] = { 0x01 };
    request.scheduleHandle = ByteSpan(handle);

    auto result = tester.Invoke(request);
    EXPECT_FALSE(result.IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, SetActiveScheduleRequestPropagatesDelegateGetError)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);
    mSchedulesDelegate.mGetActiveScheduleHandleError = CHIP_ERROR_INTERNAL;

    ThermostatCluster cluster(kTestEndpointId,
                              BitFlags<Feature>(Feature::kHeating, Feature::kMatterScheduleConfiguration, Feature::kEvents),
                              MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::SetActiveScheduleRequest::Type request;
    const uint8_t handle[] = { 0x01 };
    request.scheduleHandle = ByteSpan(handle);

    auto result = tester.Invoke(request);
    EXPECT_FALSE(result.IsSuccess());
    EXPECT_TRUE(mSchedulesDelegate.mActiveScheduleHandle.IsNull());
    EXPECT_FALSE(tester.IsAttributeDirty(ActiveScheduleHandle::Id));
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, CommitFailsWhenDelegateCommitReturnsError)
{
    mSchedulesDelegate.mCommitPendingSchedulesError = CHIP_ERROR_INTERNAL;

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Schedules::Id), Status::Success);
    ASSERT_EQ(cluster.OnAtomicWritePrecommit(Schedules::Id), Status::Success);
    EXPECT_NE(cluster.OnAtomicWriteCommit(Schedules::Id), Status::Success);
    EXPECT_FALSE(tester.IsAttributeDirty(Schedules::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, PrecommitFailsWhenGetScheduleAtIndexErrors)
{
    mSchedulesDelegate.mGetScheduleAtIndexError = CHIP_ERROR_INTERNAL;

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Schedules::Id), Status::Success);
    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Schedules::Id), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, PrecommitFailsWhenMatchingPendingScheduleLookupErrors)
{
    mSchedulesDelegate.SeedBuiltInSchedule(0x01);

    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Schedules::Id), Status::Success);
    // GetScheduleAtIndex still succeeds (there is one schedule to iterate); the nested lookup into the pending
    // list is what now fails. This exercises MatchingPendingScheduleExists propagating a real delegate error
    // instead of treating it as "not found".
    mSchedulesDelegate.mGetPendingScheduleAtIndexError = CHIP_ERROR_INTERNAL;
    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Schedules::Id), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleFailsWhenScheduleTypeLookupErrors)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());
    mSchedulesDelegate.mGetScheduleTypeAtIndexError = CHIP_ERROR_INTERNAL;

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(InvalidInState));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleReportsDelegateErrorFromNameSupportLookup)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    // Let MaximumScheduleTypeCount() succeed on the first scan of the (single-entry) schedule type list, then fail
    // the delegate for the second scan performed by ScheduleTypeSupportsNames(). A delegate failure here must be
    // reported as InvalidInState, not misclassified as the ConstraintError used when names are genuinely unsupported.
    mSchedulesDelegate.mGetScheduleTypeAtIndexError               = CHIP_ERROR_INTERNAL;
    mSchedulesDelegate.mGetScheduleTypeAtIndexErrorAfterCallCount = 1;

    ScheduleStruct::Type list[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, MakeOptional("name"_span),
                                                 DataModel::List<const ScheduleTransitionStruct::Type>()) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(InvalidInState));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsEmptyTransitions)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleStruct::Type schedule = MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>());
    schedule.transitions          = DataModel::List<const ScheduleTransitionStruct::Type>();
    ScheduleStruct::Type list[]   = { schedule };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsInvalidDayOfWeek)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleTransitionStruct::Type transition = MakeScheduleTransition(0, ScheduleDayOfWeekBitmap::kMonday);
    transition.dayOfWeek.Set(ScheduleDayOfWeekBitmap::kAway);
    ScheduleTransitionStruct::Type transitions[] = { transition };
    ScheduleStruct::Type list[]                  = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                                  DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsInvalidTransitionTime)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleTransitionStruct::Type transitions[] = { MakeScheduleTransition(1440, ScheduleDayOfWeekBitmap::kMonday) };
    ScheduleStruct::Type list[]                  = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                                  DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsDuplicateTransitions)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleTransitionStruct::Type t1 = MakeScheduleTransition(480, ScheduleDayOfWeekBitmap::kMonday);
    t1.dayOfWeek.Set(ScheduleDayOfWeekBitmap::kTuesday);
    ScheduleTransitionStruct::Type t2 = MakeScheduleTransition(480, ScheduleDayOfWeekBitmap::kTuesday);
    t2.dayOfWeek.Set(ScheduleDayOfWeekBitmap::kWednesday);
    ScheduleTransitionStruct::Type transitions[] = { t1, t2 };
    ScheduleStruct::Type list[]                  = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                                  DataModel::List<const ScheduleTransitionStruct::Type>(transitions)) };
    auto writeStatus =
        tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list), ListWritingPattern::ReplaceAll);
    EXPECT_EQ(writeStatus, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingScheduleRejectsMissingOrOutOfRangeSetpoint)
{
    ThermostatCluster cluster(kTestEndpointId, Features(), MakeConfig(), mThermostatDelegate, mHeatingDelegate, mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_TRUE(tester.Invoke(MakeAtomicRequest(AtomicRequestTypeEnum::kBeginWrite)).IsSuccess());

    ScheduleTransitionStruct::Type missingSetpoint = MakeScheduleTransition(360, ScheduleDayOfWeekBitmap::kMonday);
    missingSetpoint.heatingSetpoint                = NullOptional;
    ScheduleTransitionStruct::Type transitions1[]  = { missingSetpoint };
    ScheduleStruct::Type list1[]                   = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                                    DataModel::List<const ScheduleTransitionStruct::Type>(transitions1)) };
    EXPECT_EQ(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list1), ListWritingPattern::ReplaceAll),
              CHIP_IM_GLOBAL_STATUS(ConstraintError));

    ScheduleTransitionStruct::Type outOfRangeSetpoint = MakeScheduleTransition(360, ScheduleDayOfWeekBitmap::kMonday);
    outOfRangeSetpoint.heatingSetpoint                = MakeOptional(static_cast<int16_t>(5000));
    ScheduleTransitionStruct::Type transitions2[]     = { outOfRangeSetpoint };
    ScheduleStruct::Type list2[] = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                  DataModel::List<const ScheduleTransitionStruct::Type>(transitions2)) };
    EXPECT_EQ(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list2), ListWritingPattern::ReplaceAll),
              CHIP_IM_GLOBAL_STATUS(ConstraintError));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, AppendPendingSchedulePropagatesPresetLookupError)
{
    mSchedulesDelegate.mScheduleTypes[0].scheduleTypeFeatures.Set(ScheduleTypeFeaturesBitmap::kSupportsPresets);

    BitFlags<Feature> features(Feature::kHeating, Feature::kPresets, Feature::kMatterScheduleConfiguration);
    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mPresetsDelegate,
                              mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    static const AttributeId kAtomicAttrs[] = { Presets::Id, Schedules::Id };
    Commands::AtomicRequest::Type beginReq;
    beginReq.requestType       = AtomicRequestTypeEnum::kBeginWrite;
    beginReq.attributeRequests = DataModel::List<const AttributeId>(kAtomicAttrs);
    beginReq.timeout           = MakeOptional(static_cast<uint16_t>(3000));
    ASSERT_TRUE(tester.Invoke(beginReq).IsSuccess());

    mPresetsDelegate.mGetPendingPresetAtIndexError = CHIP_ERROR_INTERNAL;

    const uint8_t presetHandle[]  = { 0x01 };
    ScheduleStruct::Type schedule = MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                 DataModel::List<const ScheduleTransitionStruct::Type>());
    schedule.presetHandle         = MakeOptional(ByteSpan(presetHandle));
    ScheduleStruct::Type list1[]  = { schedule };
    EXPECT_EQ(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list1), ListWritingPattern::ReplaceAll),
              CHIP_ERROR_INTERNAL);

    ScheduleTransitionStruct::Type transition;
    transition.transitionTime                  = 360;
    transition.dayOfWeek                       = BitMask<ScheduleDayOfWeekBitmap>(ScheduleDayOfWeekBitmap::kMonday);
    transition.presetHandle                    = MakeOptional(ByteSpan(presetHandle));
    ScheduleTransitionStruct::Type transList[] = { transition };
    ScheduleStruct::Type list2[]               = { MakeSchedule(DataModel::NullNullable, DataModel::NullNullable, NullOptional,
                                                                DataModel::List<const ScheduleTransitionStruct::Type>(transList)) };
    EXPECT_EQ(tester.WriteAttribute(Schedules::Id, DataModel::List<ScheduleStruct::Type>(list2), ListWritingPattern::ReplaceAll),
              CHIP_ERROR_INTERNAL);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatSchedulesTestFixture, PrecommitPresetsFailsWhenScheduleInUseLookupErrors)
{
    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    const uint8_t presetHandle[] = { 0x01 };
    ASSERT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(presetHandle))), CHIP_NO_ERROR);
    preset.SetBuiltIn(DataModel::MakeNullable(false));
    preset.SetHeatingSetpoint(MakeOptional(static_cast<int16_t>(2000)));
    mPresetsDelegate.mPresets.push_back(preset);

    BitFlags<Feature> features(Feature::kHeating, Feature::kPresets, Feature::kMatterScheduleConfiguration);
    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mPresetsDelegate,
                              mSchedulesDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Presets::Id), Status::Success);
    mPresetsDelegate.ClearPendingPresetList();
    mSchedulesDelegate.mGetScheduleAtIndexError = CHIP_ERROR_INTERNAL;

    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Presets::Id), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
