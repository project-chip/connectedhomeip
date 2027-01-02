/*
 *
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

#include <app/clusters/commodity-tariff-server/commodity-tariff-server.h>
#include <app/data-model-provider/tests/ReadTesting.h>
#include <app/data-model/Decode.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/TimeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <system/SystemClock.h>

#include <vector>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::CommodityTariff;

using AttrType = Delegate::CommodityTariffAttrTypeEnum;

constexpr EndpointId kEndpoint = 1;

constexpr int32_t kHour = kSecondsPerHour;

// Midnight UTC, in Matter epoch seconds.
constexpr uint32_t kDec26    = 851558400;                     // Saturday 2026-12-26
constexpr uint32_t kDstStart = kDec26 - 272 * kSecondsPerDay; // Sunday 2026-03-29
constexpr uint32_t kDstEnd   = kDec26 - 62 * kSecondsPerDay;  // Sunday 2026-10-25

constexpr uint32_t At(uint32_t day, int32_t hours, int32_t minutes = 0)
{
    return day + static_cast<uint32_t>((hours * 60 + minutes) * 60);
}

class MeterDelegate : public Delegate
{
public:
    int32_t GetUtcOffset(uint32_t aTimestamp) override
    {
        const bool isDst = mHasDst && aTimestamp >= At(kDstStart, 1) && aTimestamp < At(kDstEnd, 1);
        return mStandardOffset + (isDst ? kHour : 0);
    }

    int32_t mStandardOffset = 0;
    bool mHasDst            = false; // Uses the European Union rules: changes at 01:00 UTC
};

class TestCommodityTariffTimeZone : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

protected:
    void SetUp() override
    {
        mRealClock = &System::SystemClock();
        System::Clock::Internal::SetSystemClockForTesting(&mMockClock);
    }
    void TearDown() override { System::Clock::Internal::SetSystemClockForTesting(mRealClock); }

    void SyncAt(uint32_t matterEpoch)
    {
        SetTime(matterEpoch);
        mInstance.TariffTimeAttrsSync();
    }

    void SetTime(uint32_t matterEpoch)
    {
        ASSERT_SUCCESS(
            mMockClock.SetClock_RealTime(System::Clock::Seconds64(uint64_t{ matterEpoch } + kChipEpochSecondsSinceUnixEpoch)));
    }

    template <typename T>
    void SetNewValue(AttrType type, const T & value)
    {
        const auto nullable = DataModel::MakeNullable(value);
        ASSERT_SUCCESS(mDelegate.GetMgmtObj(type).SetNewValueFromVoid(&nullable));
    }

    // Applies a tariff with these days:
    // - Monday to Saturday: entry 1 from midnight, entry 2 from secondStartTime
    // - Sunday, if hasSundayPattern: entry 3 from midnight, entry 4 from secondStartTime
    // - holidayDate, if not 0: entry 5 from midnight
    void ApplyTariff(uint16_t secondStartTime, uint32_t now, uint32_t holidayDate = 0, bool hasSundayPattern = true)
    {
        SetTime(now);

        const uint32_t dayEntryIDs[]  = { 1, 2, 3, 4, 5 };
        const uint16_t startTimes[]   = { 0, secondStartTime, 0, secondStartTime, 0 };
        const uint32_t componentIDs[] = { 1, 2, 3, 4, 5 };
        const CharSpan labels[]       = { "1"_span, "2"_span, "3"_span, "4"_span, "5"_span };
        Structs::DayEntryStruct::Type dayEntries[5];
        Structs::TariffComponentStruct::Type tariffComponents[5];
        Structs::TariffPeriodStruct::Type tariffPeriods[5];
        for (size_t i = 0; i < 5; i++)
        {
            dayEntries[i].dayEntryID              = dayEntryIDs[i];
            dayEntries[i].startTime               = startTimes[i];
            tariffComponents[i].tariffComponentID = componentIDs[i];
            tariffComponents[i].label             = MakeOptional(DataModel::MakeNullable(labels[i]));
            tariffPeriods[i].dayEntryIDs          = DataModel::List<const uint32_t>(&dayEntryIDs[i], 1);
            tariffPeriods[i].tariffComponentIDs   = DataModel::List<const uint32_t>(&componentIDs[i], 1);
        }

        const uint32_t dayPatternIDs[] = { 1, 2 };
        Structs::DayPatternStruct::Type dayPatterns[2];
        dayPatterns[0].dayPatternID = 1;
        dayPatterns[0].daysOfWeek   = BitMask<DayPatternDayOfWeekBitmap>(0x7E);
        dayPatterns[0].dayEntryIDs  = DataModel::List<const uint32_t>(&dayEntryIDs[0], 2);
        dayPatterns[1].dayPatternID = 2;
        dayPatterns[1].daysOfWeek   = DayPatternDayOfWeekBitmap::kSunday;
        dayPatterns[1].dayEntryIDs  = DataModel::List<const uint32_t>(&dayEntryIDs[2], 2);

        Structs::CalendarPeriodStruct::Type calendarPeriods[1];
        calendarPeriods[0].dayPatternIDs = DataModel::List<const uint32_t>(dayPatternIDs, hasSundayPattern ? 2 : 1);

        SetNewValue(AttrType::kTariffInfo, Structs::TariffInformationStruct::Type());
        SetNewValue(AttrType::kTariffUnit, Clusters::Globals::TariffUnitEnum::kKWh);
        SetNewValue(AttrType::kStartDate, uint32_t{ 0 });
        SetNewValue(AttrType::kDayEntries, DataModel::List<Structs::DayEntryStruct::Type>(dayEntries));
        SetNewValue(AttrType::kDayPatterns, DataModel::List<Structs::DayPatternStruct::Type>(dayPatterns));
        SetNewValue(AttrType::kCalendarPeriods, DataModel::List<Structs::CalendarPeriodStruct::Type>(calendarPeriods));
        SetNewValue(AttrType::kTariffComponents, DataModel::List<Structs::TariffComponentStruct::Type>(tariffComponents));
        SetNewValue(AttrType::kTariffPeriods, DataModel::List<Structs::TariffPeriodStruct::Type>(tariffPeriods));

        Structs::DayStruct::Type individualDays[1];
        if (holidayDate != 0)
        {
            individualDays[0].date        = holidayDate;
            individualDays[0].dayType     = DayTypeEnum::kHoliday;
            individualDays[0].dayEntryIDs = DataModel::List<const uint32_t>(&dayEntryIDs[4], 1);
            SetNewValue(AttrType::kIndividualDays, DataModel::List<Structs::DayStruct::Type>(individualDays));
        }
        mDelegate.TariffDataUpdate(now);
    }

    // Reads an attribute and passes its value to the callback. Fails the test if the value is null.
    template <typename T, typename Callback>
    void ReadValue(AttributeId attributeId, Callback callback)
    {
        Testing::ReadOperation read(kEndpoint, Id, attributeId);
        AttributeAccessInterface & accessInterface = mInstance;
        ASSERT_SUCCESS(accessInterface.Read(read.GetRequest().path, *read.StartEncoding()));
        ASSERT_SUCCESS(read.FinishEncoding());

        std::vector<Testing::DecodedAttributeData> decoded;
        ASSERT_SUCCESS(read.GetEncodedIBs().Decode(decoded));
        ASSERT_EQ(decoded.size(), 1u);

        DataModel::Nullable<T> value;
        ASSERT_SUCCESS(DataModel::Decode(decoded[0].dataReader, value));
        ASSERT_FALSE(value.IsNull());
        callback(value.Value());
    }

    uint32_t ReadDayDate(AttributeId attributeId)
    {
        uint32_t date = 0;
        ReadValue<Structs::DayStruct::DecodableType>(attributeId, [&](const auto & day) { date = day.date; });
        return date;
    }

    uint32_t ReadDayEntryID(AttributeId attributeId)
    {
        uint32_t id = 0;
        ReadValue<Structs::DayEntryStruct::DecodableType>(attributeId, [&](const auto & entry) { id = entry.dayEntryID; });
        return id;
    }

    uint32_t ReadCurrentDayEntryID() { return ReadDayEntryID(Attributes::CurrentDayEntry::Id); }

    // The tariff component of each entry has the same ID as the entry.
    void ExpectNextDayEntry(uint32_t id, uint32_t date)
    {
        EXPECT_EQ(ReadDayEntryID(Attributes::NextDayEntry::Id), id);
        ReadValue<uint32_t>(Attributes::NextDayEntryDate::Id, [&](uint32_t value) { EXPECT_EQ(value, date); });
        ReadValue<DataModel::DecodableList<Structs::TariffComponentStruct::DecodableType>>(
            Attributes::NextTariffComponents::Id, [&](const auto & components) {
                auto iter = components.begin();
                ASSERT_TRUE(iter.Next());
                EXPECT_EQ(iter.GetValue().tariffComponentID, id);
                EXPECT_FALSE(iter.Next());
                EXPECT_SUCCESS(iter.GetStatus());
            });
    }

    bool IsNull(AttributeId attributeId)
    {
        Testing::ReadOperation read(kEndpoint, Id, attributeId);
        AttributeAccessInterface & accessInterface = mInstance;
        EXPECT_SUCCESS(accessInterface.Read(read.GetRequest().path, *read.StartEncoding()));
        EXPECT_SUCCESS(read.FinishEncoding());

        std::vector<Testing::DecodedAttributeData> decoded;
        EXPECT_SUCCESS(read.GetEncodedIBs().Decode(decoded));
        return decoded.size() == 1 && decoded[0].dataReader.GetType() == TLV::kTLVType_Null;
    }

    uint32_t ReadCurrentDayEntryDate()
    {
        uint32_t date = 0;
        ReadValue<uint32_t>(Attributes::CurrentDayEntryDate::Id, [&](uint32_t value) { date = value; });
        return date;
    }

    System::Clock::Internal::MockClock mMockClock;
    System::Clock::ClockBase * mRealClock = nullptr;
    MeterDelegate mDelegate;
    Instance mInstance{ kEndpoint, mDelegate, Feature::kFriendlyCredit };
};

TEST_F(TestCommodityTariffTimeZone, DefaultUtcOffsetIsZero)
{
    Delegate delegate;
    EXPECT_EQ(delegate.GetUtcOffset(kDec26), 0);
}

TEST_F(TestCommodityTariffTimeZone, StartTimeCountsFromLocalMidnight)
{
    for (int32_t offsetHours : { -5, 0, 1, 14 })
    {
        mDelegate.mStandardOffset = offsetHours * kHour;
        const uint32_t midnight   = At(kDec26, -offsetHours);
        ApplyTariff(6 * 60, midnight);

        for (uint32_t now : { midnight, At(midnight, 5, 59) })
        {
            SyncAt(now);
            EXPECT_EQ(ReadCurrentDayEntryID(), 1u);
            EXPECT_EQ(ReadCurrentDayEntryDate(), midnight);
        }
        for (uint32_t now : { At(midnight, 6), At(midnight, 23, 59) })
        {
            SyncAt(now);
            EXPECT_EQ(ReadCurrentDayEntryID(), 2u);
            EXPECT_EQ(ReadCurrentDayEntryDate(), At(midnight, 6));
            EXPECT_EQ(ReadDayDate(Attributes::CurrentDay::Id), midnight);
            EXPECT_EQ(ReadDayDate(Attributes::NextDay::Id), At(midnight, 24));
        }
    }
}

TEST_F(TestCommodityTariffTimeZone, DayOfWeekChangesAtLocalMidnight)
{
    mDelegate.mStandardOffset = kHour;
    ApplyTariff(6 * 60, kDec26);

    SyncAt(At(kDec26, 22, 59));
    EXPECT_EQ(ReadCurrentDayEntryID(), 2u);
    SyncAt(At(kDec26, 23)); // Sunday 00:00 local time
    EXPECT_EQ(ReadCurrentDayEntryID(), 3u);
}

TEST_F(TestCommodityTariffTimeZone, IndividualDayAppliesToLocalDay)
{
    mDelegate.mStandardOffset = kHour;
    const uint32_t holiday    = At(kDec26, 23); // Sunday 00:00 local time
    ApplyTariff(6 * 60, kDec26, holiday);

    SyncAt(At(holiday, 0, -1));
    EXPECT_EQ(ReadCurrentDayEntryID(), 2u);
    SyncAt(holiday);
    EXPECT_EQ(ReadCurrentDayEntryID(), 5u);
    SyncAt(At(holiday, 23, 59));
    EXPECT_EQ(ReadCurrentDayEntryID(), 5u);
    SyncAt(At(holiday, 24));
    EXPECT_EQ(ReadCurrentDayEntryID(), 1u);
}

// On daylight saving time days, StartTime is the time elapsed since midnight, not the wall clock time
// (Matter Application Cluster Specification 1.5.1, section 9.12.5.10.2).
TEST_F(TestCommodityTariffTimeZone, DayWithSkippedHourLasts23Hours)
{
    mDelegate.mStandardOffset = kHour;
    mDelegate.mHasDst         = true;
    const uint32_t midnight   = At(kDstStart, -1);
    ApplyTariff(120, midnight); // 03:00 local time

    SyncAt(At(kDstStart, 0, 59));
    EXPECT_EQ(ReadCurrentDayEntryID(), 3u);
    for (uint32_t now : { At(kDstStart, 1), At(kDstStart, 21, 59) })
    {
        SyncAt(now);
        EXPECT_EQ(ReadCurrentDayEntryID(), 4u);
        EXPECT_EQ(ReadCurrentDayEntryDate(), At(kDstStart, 1));
        EXPECT_EQ(ReadDayDate(Attributes::CurrentDay::Id), midnight);
        EXPECT_EQ(ReadDayDate(Attributes::NextDay::Id), At(midnight, 23));
    }
    SyncAt(At(midnight, 23));
    EXPECT_EQ(ReadCurrentDayEntryID(), 1u);
}

TEST_F(TestCommodityTariffTimeZone, NextDayEntrySkipsEntriesAfterTheDayEnds)
{
    mDelegate.mStandardOffset = kHour;
    mDelegate.mHasDst         = true;
    const uint32_t midnight   = At(kDstStart, -1);

    // The day lasts 23 hours, so these entries never start.
    for (uint16_t startTime : { uint16_t{ 23 * 60 }, uint16_t{ 23 * 60 + 30 } })
    {
        ApplyTariff(startTime, midnight);
        SyncAt(midnight);
        EXPECT_EQ(ReadCurrentDayEntryID(), 3u);
        ExpectNextDayEntry(1, At(midnight, 23));
    }

    ApplyTariff(23 * 60 - 1, midnight);
    SyncAt(midnight);
    EXPECT_EQ(ReadDayEntryID(Attributes::NextDayEntry::Id), 4u);

    // The same start time is reached on a 24-hour day.
    ApplyTariff(23 * 60 + 30, At(midnight, 23));
    SyncAt(At(midnight, 23));
    EXPECT_EQ(ReadDayEntryID(Attributes::NextDayEntry::Id), 2u);
}

// NextDayEntry is the predicted next active entry, and is null only if it is not available
// (Matter Application Cluster Specification 1.5.1, section 9.12.6.12).
TEST_F(TestCommodityTariffTimeZone, LastEntryOfDayIsFollowedByFirstEntryOfNextDay)
{
    for (int32_t offsetHours : { -5, 0, 1 })
    {
        mDelegate.mStandardOffset = offsetHours * kHour;
        const uint32_t midnight   = At(kDec26, -offsetHours);
        ApplyTariff(6 * 60, midnight);

        SyncAt(At(midnight, 5, 59));
        EXPECT_EQ(ReadDayEntryID(Attributes::NextDayEntry::Id), 2u);
        for (uint32_t now : { At(midnight, 6), At(midnight, 23, 59) })
        {
            SyncAt(now);
            ExpectNextDayEntry(3, At(midnight, 24));
        }
        SyncAt(At(midnight, 24));
        EXPECT_EQ(ReadCurrentDayEntryID(), 3u);
        EXPECT_EQ(ReadCurrentDayEntryDate(), At(midnight, 24));
    }
}

TEST_F(TestCommodityTariffTimeZone, LastEntryOfDayIsFollowedByIndividualDay)
{
    ApplyTariff(6 * 60, kDec26, At(kDec26, 24));
    SyncAt(At(kDec26, 6));
    ExpectNextDayEntry(5, At(kDec26, 24));
}

TEST_F(TestCommodityTariffTimeZone, NextDayEntryIsNullIfNextDayIsUnknown)
{
    // Friday: the next day is known. Saturday: no day pattern applies to the next day.
    const uint32_t friday = kDec26 - kSecondsPerDay;
    ApplyTariff(6 * 60, friday, 0, /* hasSundayPattern = */ false);
    SyncAt(At(friday, 6));
    ExpectNextDayEntry(1, kDec26);

    SyncAt(At(kDec26, 6));
    EXPECT_EQ(ReadCurrentDayEntryID(), 2u);
    EXPECT_TRUE(IsNull(Attributes::NextDayEntry::Id));
    EXPECT_TRUE(IsNull(Attributes::NextDayEntryDate::Id));
}

TEST_F(TestCommodityTariffTimeZone, DayWithRepeatedHourLasts25Hours)
{
    mDelegate.mStandardOffset = kHour;
    mDelegate.mHasDst         = true;
    const uint32_t midnight   = At(kDstEnd, -2);
    ApplyTariff(180, midnight); // Second occurrence of 02:00 local time

    SyncAt(At(kDstEnd, 0, 59));
    EXPECT_EQ(ReadCurrentDayEntryID(), 3u);
    for (uint32_t now : { At(kDstEnd, 1), At(kDstEnd, 22, 59) })
    {
        SyncAt(now);
        EXPECT_EQ(ReadCurrentDayEntryID(), 4u);
        EXPECT_EQ(ReadCurrentDayEntryDate(), At(kDstEnd, 1));
        EXPECT_EQ(ReadDayDate(Attributes::CurrentDay::Id), midnight);
        EXPECT_EQ(ReadDayDate(Attributes::NextDay::Id), At(midnight, 25));
    }
    SyncAt(At(midnight, 25));
    EXPECT_EQ(ReadCurrentDayEntryID(), 1u);
}

TEST_F(TestCommodityTariffTimeZone, OffsetChangesAtMidnight)
{
    mDelegate.mHasDst = true;

    // Azores: at 01:00 local time the clock goes back to 00:00, so midnight occurs twice.
    mDelegate.mStandardOffset = -kHour;
    ApplyTariff(120, At(kDstEnd, 0));
    for (uint32_t now : { At(kDstEnd, 0), At(kDstEnd, 1), At(kDstEnd, 24, 59) })
    {
        SyncAt(now);
        EXPECT_EQ(ReadDayDate(Attributes::CurrentDay::Id), At(kDstEnd, 0));
        EXPECT_EQ(ReadDayDate(Attributes::NextDay::Id), At(kDstEnd, 25));
    }

    // Eastern Greenland: at 23:00 local time the clock goes forward to 00:00.
    mDelegate.mStandardOffset = -2 * kHour;
    ApplyTariff(120, At(kDstStart, 1));
    for (uint32_t now : { At(kDstStart, 1), At(kDstStart, 24, 59) })
    {
        SyncAt(now);
        EXPECT_EQ(ReadDayDate(Attributes::CurrentDay::Id), At(kDstStart, 1));
        EXPECT_EQ(ReadDayDate(Attributes::NextDay::Id), At(kDstStart, 25));
    }
}

} // namespace
