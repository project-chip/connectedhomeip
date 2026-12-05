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

#include "pw_unit_test/framework.h"

#include "../commodity-tariff-server.h"

using namespace chip::app::Clusters::CommodityTariff;

// Stub for the real implementation in src/platform/LockTracker.cpp, which this test does not
// link: commodity-tariff-server.cpp's other (untested) methods reference it, but FindDay()
// and DayIsValid() do not call into the lock tracker at all.
namespace chip {
namespace Platform {
namespace Internal {
void AssertChipStackLockedByCurrentThread(const char *, int) {}
} // namespace Internal
} // namespace Platform
} // namespace chip

// Utils::FindDay() and Utils::DayIsValid() have external linkage but no header
// declaration, since they are implementation details of commodity-tariff-server.cpp.
// Declare them here to link against the real definitions for white-box testing.
namespace chip {
namespace app {
namespace Clusters {
namespace CommodityTariff {
namespace Utils {
Structs::DayStruct::Type FindDay(Instance::CurrentTariffAttrsCtx & aCtx, uint32_t timestamp);
bool DayIsValid(Structs::DayStruct::Type * aDay);
} // namespace Utils
} // namespace CommodityTariff
} // namespace Clusters
} // namespace app
} // namespace chip

namespace {

constexpr uint32_t kSecondsPerDay = 86400;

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
    ASSERT_EQ(mgmt.SetNewValueFromVoid(&value), CHIP_NO_ERROR);
    ASSERT_EQ(mgmt.UpdateBegin(nullptr), CHIP_NO_ERROR);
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

} // namespace
