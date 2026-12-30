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

#include "../CommodityTariffDayLookup.h"

#include <lib/support/TimeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

using chip::kSecondsPerDay;

using namespace chip::app::Clusters::CommodityTariff;

namespace {

class TestCommodityTariffFindDay : public ::testing::Test
{
public:
    static void SetUpTestSuite() {}
    static void TearDownTestSuite() {}

protected:
    void SetUp() override { VerifyOrDie(chip::Platform::MemoryInit() == CHIP_NO_ERROR); }
    void TearDown() override { chip::Platform::MemoryShutdown(); }
};

// Commits a value for a Delegate-managed attribute through its public update pipeline, the
// same one Delegate::TariffDataUpdate() drives, so the class deep-copies the data into
// storage it owns instead of taking ownership of (and later freeing) the caller's own memory.
template <typename T>
void CommitValue(Delegate & delegate, Delegate::CommodityTariffAttrTypeEnum attrType, const T & value)
{
    auto & mgmt = delegate.GetMgmtObj(attrType);
    ASSERT_SUCCESS(mgmt.SetNewValueFromVoid(&value));
    ASSERT_SUCCESS(mgmt.UpdateBegin(nullptr));
    ASSERT_TRUE(mgmt.UpdateFinish(true));
}

// Reproduces https://github.com/project-chip/connectedhomeip/issues/75753: a tariff with a
// single, open-ended CalendarPeriod and a DayPattern covering every day of the week. The
// period's StartDate is not day-aligned (10:00 UTC), matching the issue's report.
TEST_F(TestCommodityTariffFindDay, SingleCalendarPeriodAppliesToEveryLaterDay)
{
    Delegate delegate;

    constexpr uint32_t kT0 = 1000 * kSecondsPerDay + 10 * 3600;
    CommitValue(delegate, Delegate::CommodityTariffAttrTypeEnum::kStartDate, chip::app::DataModel::MakeNullable(kT0));

    const uint32_t dayEntryIds[] = { 10, 20 };
    Structs::DayPatternStruct::Type dayPatterns[1];
    dayPatterns[0].dayPatternID = 1;
    dayPatterns[0].daysOfWeek   = static_cast<chip::BitMask<DayPatternDayOfWeekBitmap>>(0x7F); // every day
    dayPatterns[0].dayEntryIDs  = dayEntryIds;
    CommitValue(delegate, Delegate::CommodityTariffAttrTypeEnum::kDayPatterns,
                chip::app::DataModel::MakeNullable(chip::app::DataModel::List<Structs::DayPatternStruct::Type>(dayPatterns)));

    const uint32_t dayPatternIds[] = { 1 };
    Structs::CalendarPeriodStruct::Type calendarPeriods[1];
    calendarPeriods[0].startDate.SetNonNull(kT0);
    calendarPeriods[0].dayPatternIDs = dayPatternIds;
    CommitValue(
        delegate, Delegate::CommodityTariffAttrTypeEnum::kCalendarPeriods,
        chip::app::DataModel::MakeNullable(chip::app::DataModel::List<Structs::CalendarPeriodStruct::Type>(calendarPeriods)));

    Instance::CurrentTariffAttrsCtx ctx;
    ctx.mTariffProvider = &delegate;
    ctx.mEndpointId     = 1;

    const uint32_t t0DayStart = kT0 - (kT0 % kSecondsPerDay);

    // The period's own start day must still resolve (it did even before the fix for #75753).
    auto today = Utils::FindDay(ctx, t0DayStart + 1);
    EXPECT_TRUE(Utils::DayIsValid(&today));

    // Every later day must resolve too: this is what #75753 reported as broken.
    auto tomorrow = Utils::FindDay(ctx, t0DayStart + kSecondsPerDay + 1);
    EXPECT_TRUE(Utils::DayIsValid(&tomorrow));

    auto tenDaysLater = Utils::FindDay(ctx, t0DayStart + 10 * kSecondsPerDay + 1);
    EXPECT_TRUE(Utils::DayIsValid(&tenDaysLater));

    auto oneYearLater = Utils::FindDay(ctx, t0DayStart + 365 * kSecondsPerDay + 1);
    EXPECT_TRUE(Utils::DayIsValid(&oneYearLater));
}

// With two CalendarPeriods, the active one for a target day is the last whose StartDate is on
// or before that day: the loop over GetCalendarPeriods() has to stop at the second period
// instead of adopting it early for days that still belong to the first.
TEST_F(TestCommodityTariffFindDay, SecondCalendarPeriodOnlyAppliesFromItsOwnStartDay)
{
    Delegate delegate;

    constexpr uint32_t kT0 = 1000 * kSecondsPerDay + 10 * 3600;
    CommitValue(delegate, Delegate::CommodityTariffAttrTypeEnum::kStartDate, chip::app::DataModel::MakeNullable(kT0));

    const uint32_t firstPeriodDayEntryIds[]  = { 10, 20 };
    const uint32_t secondPeriodDayEntryIds[] = { 30, 40 };
    Structs::DayPatternStruct::Type dayPatterns[2];
    dayPatterns[0].dayPatternID = 1;
    dayPatterns[0].daysOfWeek   = static_cast<chip::BitMask<DayPatternDayOfWeekBitmap>>(0x7F); // every day
    dayPatterns[0].dayEntryIDs  = firstPeriodDayEntryIds;
    dayPatterns[1].dayPatternID = 2;
    dayPatterns[1].daysOfWeek   = static_cast<chip::BitMask<DayPatternDayOfWeekBitmap>>(0x7F); // every day
    dayPatterns[1].dayEntryIDs  = secondPeriodDayEntryIds;
    CommitValue(delegate, Delegate::CommodityTariffAttrTypeEnum::kDayPatterns,
                chip::app::DataModel::MakeNullable(chip::app::DataModel::List<Structs::DayPatternStruct::Type>(dayPatterns)));

    constexpr uint32_t kSecondPeriodStart   = kT0 + 5 * kSecondsPerDay + 3600;
    const uint32_t firstPeriodPatternIds[]  = { 1 };
    const uint32_t secondPeriodPatternIds[] = { 2 };
    Structs::CalendarPeriodStruct::Type calendarPeriods[2];
    calendarPeriods[0].startDate.SetNonNull(kT0);
    calendarPeriods[0].dayPatternIDs = firstPeriodPatternIds;
    calendarPeriods[1].startDate.SetNonNull(kSecondPeriodStart);
    calendarPeriods[1].dayPatternIDs = secondPeriodPatternIds;
    CommitValue(
        delegate, Delegate::CommodityTariffAttrTypeEnum::kCalendarPeriods,
        chip::app::DataModel::MakeNullable(chip::app::DataModel::List<Structs::CalendarPeriodStruct::Type>(calendarPeriods)));

    Instance::CurrentTariffAttrsCtx ctx;
    ctx.mTariffProvider = &delegate;
    ctx.mEndpointId     = 1;

    const uint32_t secondPeriodDayStart = kSecondPeriodStart - (kSecondPeriodStart % kSecondsPerDay);

    // Still the first period's day: must use its pattern, not adopt the second period early.
    auto dayBeforeSecondPeriod = Utils::FindDay(ctx, secondPeriodDayStart - kSecondsPerDay + 1);
    ASSERT_TRUE(Utils::DayIsValid(&dayBeforeSecondPeriod));
    ASSERT_EQ(dayBeforeSecondPeriod.dayEntryIDs.size(), 2u);
    EXPECT_EQ(dayBeforeSecondPeriod.dayEntryIDs[0], 10u);

    // From the second period's own start day onward, its pattern applies.
    auto onSecondPeriod = Utils::FindDay(ctx, secondPeriodDayStart + 1);
    ASSERT_TRUE(Utils::DayIsValid(&onSecondPeriod));
    ASSERT_EQ(onSecondPeriod.dayEntryIDs.size(), 2u);
    EXPECT_EQ(onSecondPeriod.dayEntryIDs[0], 30u);

    auto dayAfterSecondPeriodStart = Utils::FindDay(ctx, secondPeriodDayStart + kSecondsPerDay + 1);
    ASSERT_TRUE(Utils::DayIsValid(&dayAfterSecondPeriodStart));
    EXPECT_EQ(dayAfterSecondPeriodStart.date, secondPeriodDayStart + kSecondsPerDay);
    ASSERT_EQ(dayAfterSecondPeriodStart.dayEntryIDs.size(), 2u);
    EXPECT_EQ(dayAfterSecondPeriodStart.dayEntryIDs[0], 30u);
}

// A null StartDate is only allowed on the first CalendarPeriod, when the tariff's StartDate is 0.
TEST_F(TestCommodityTariffFindDay, NullStartDatePeriodAppliesUntilNextPeriod)
{
    Delegate delegate;

    CommitValue(delegate, Delegate::CommodityTariffAttrTypeEnum::kStartDate, chip::app::DataModel::MakeNullable<uint32_t>(0));

    const uint32_t firstPeriodDayEntryIds[]  = { 10 };
    const uint32_t secondPeriodDayEntryIds[] = { 30 };
    Structs::DayPatternStruct::Type dayPatterns[2];
    dayPatterns[0].dayPatternID = 1;
    dayPatterns[0].daysOfWeek   = static_cast<chip::BitMask<DayPatternDayOfWeekBitmap>>(0x7F); // every day
    dayPatterns[0].dayEntryIDs  = firstPeriodDayEntryIds;
    dayPatterns[1].dayPatternID = 2;
    dayPatterns[1].daysOfWeek   = static_cast<chip::BitMask<DayPatternDayOfWeekBitmap>>(0x7F); // every day
    dayPatterns[1].dayEntryIDs  = secondPeriodDayEntryIds;
    CommitValue(delegate, Delegate::CommodityTariffAttrTypeEnum::kDayPatterns,
                chip::app::DataModel::MakeNullable(chip::app::DataModel::List<Structs::DayPatternStruct::Type>(dayPatterns)));

    constexpr uint32_t kSecondPeriodStart   = 1000 * kSecondsPerDay;
    const uint32_t firstPeriodPatternIds[]  = { 1 };
    const uint32_t secondPeriodPatternIds[] = { 2 };
    Structs::CalendarPeriodStruct::Type calendarPeriods[2];
    calendarPeriods[0].startDate.SetNull();
    calendarPeriods[0].dayPatternIDs = firstPeriodPatternIds;
    calendarPeriods[1].startDate.SetNonNull(kSecondPeriodStart);
    calendarPeriods[1].dayPatternIDs = secondPeriodPatternIds;
    CommitValue(
        delegate, Delegate::CommodityTariffAttrTypeEnum::kCalendarPeriods,
        chip::app::DataModel::MakeNullable(chip::app::DataModel::List<Structs::CalendarPeriodStruct::Type>(calendarPeriods)));

    Instance::CurrentTariffAttrsCtx ctx;
    ctx.mTariffProvider = &delegate;
    ctx.mEndpointId     = 1;

    auto beforeSecondPeriod = Utils::FindDay(ctx, kSecondPeriodStart - 1);
    ASSERT_TRUE(Utils::DayIsValid(&beforeSecondPeriod));
    ASSERT_EQ(beforeSecondPeriod.dayEntryIDs.size(), 1u);
    EXPECT_EQ(beforeSecondPeriod.dayEntryIDs[0], 10u);

    auto afterSecondPeriodStart = Utils::FindDay(ctx, kSecondPeriodStart + kSecondsPerDay);
    ASSERT_TRUE(Utils::DayIsValid(&afterSecondPeriodStart));
    ASSERT_EQ(afterSecondPeriodStart.dayEntryIDs.size(), 1u);
    EXPECT_EQ(afterSecondPeriodStart.dayEntryIDs[0], 30u);
}

} // namespace
