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
constexpr uint32_t kDayStart   = 851558400; // 2026-12-26 00:00:00 UTC, in Matter epoch seconds

constexpr uint32_t TimeOfDay(uint32_t hours, uint32_t minutes)
{
    return kDayStart + (hours * 60 + minutes) * 60;
}

class TestCommodityTariffCurrentAttrs : public ::testing::Test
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

    // Applies a tariff whose only day pattern contains the entries 1 and 2, in that order, on every day of the week.
    void ApplyTariff(uint16_t firstStartTime, uint16_t secondStartTime, uint32_t now)
    {
        SetTime(now);

        Structs::DayEntryStruct::Type dayEntries[2];
        dayEntries[0].dayEntryID = 1;
        dayEntries[0].startTime  = firstStartTime;
        dayEntries[1].dayEntryID = 2;
        dayEntries[1].startTime  = secondStartTime;

        const uint32_t dayEntryIDs[] = { 1, 2 };
        Structs::DayPatternStruct::Type dayPatterns[1];
        dayPatterns[0].dayPatternID = 1;
        dayPatterns[0].daysOfWeek   = BitMask<DayPatternDayOfWeekBitmap>(0x7F);
        dayPatterns[0].dayEntryIDs  = dayEntryIDs;

        const uint32_t dayPatternIDs[] = { 1 };
        Structs::CalendarPeriodStruct::Type calendarPeriods[1];
        calendarPeriods[0].dayPatternIDs = dayPatternIDs;

        Structs::TariffComponentStruct::Type tariffComponents[1];
        tariffComponents[0].tariffComponentID = 1;

        const uint32_t tariffComponentIDs[] = { 1 };
        Structs::TariffPeriodStruct::Type tariffPeriods[1];
        tariffPeriods[0].dayEntryIDs        = dayEntryIDs;
        tariffPeriods[0].tariffComponentIDs = tariffComponentIDs;

        SetNewValue(AttrType::kTariffInfo, Structs::TariffInformationStruct::Type());
        SetNewValue(AttrType::kTariffUnit, Clusters::Globals::TariffUnitEnum::kKWh);
        SetNewValue(AttrType::kStartDate, uint32_t{ 0 });
        SetNewValue(AttrType::kDayEntries, DataModel::List<Structs::DayEntryStruct::Type>(dayEntries));
        SetNewValue(AttrType::kDayPatterns, DataModel::List<Structs::DayPatternStruct::Type>(dayPatterns));
        SetNewValue(AttrType::kCalendarPeriods, DataModel::List<Structs::CalendarPeriodStruct::Type>(calendarPeriods));
        SetNewValue(AttrType::kTariffComponents, DataModel::List<Structs::TariffComponentStruct::Type>(tariffComponents));
        SetNewValue(AttrType::kTariffPeriods, DataModel::List<Structs::TariffPeriodStruct::Type>(tariffPeriods));
        mDelegate.TariffDataUpdate(now);
    }

    DataModel::Nullable<uint32_t> ReadDate(AttributeId attributeId)
    {
        DataModel::Nullable<uint32_t> value;
        Testing::ReadOperation read(kEndpoint, Id, attributeId);
        AttributeAccessInterface & accessInterface = mInstance;
        EXPECT_SUCCESS(accessInterface.Read(read.GetRequest().path, *read.StartEncoding()));
        EXPECT_SUCCESS(read.FinishEncoding());

        std::vector<Testing::DecodedAttributeData> decoded;
        EXPECT_SUCCESS(read.GetEncodedIBs().Decode(decoded));
        EXPECT_EQ(decoded.size(), 1u);
        if (decoded.size() == 1)
        {
            EXPECT_SUCCESS(DataModel::Decode(decoded[0].dataReader, value));
        }
        return value;
    }

    System::Clock::Internal::MockClock mMockClock;
    System::Clock::ClockBase * mRealClock = nullptr;
    Delegate mDelegate;
    Instance mInstance{ kEndpoint, mDelegate, Feature::kFriendlyCredit };
};

TEST_F(TestCommodityTariffCurrentAttrs, NextDayEntryDateIsConstantDuringCurrentEntry)
{
    ApplyTariff(15 * 60 + 22, 21 * 60, TimeOfDay(15, 22));

    for (uint32_t now : { TimeOfDay(15, 22), TimeOfDay(20, 9), TimeOfDay(20, 10), TimeOfDay(20, 59) })
    {
        SetTime(now);
        mInstance.TariffTimeAttrsSync();
        EXPECT_EQ(ReadDate(Attributes::CurrentDayEntryDate::Id), DataModel::MakeNullable(TimeOfDay(15, 22)));
        EXPECT_EQ(ReadDate(Attributes::NextDayEntryDate::Id), DataModel::MakeNullable(TimeOfDay(21, 0)));
    }
}

TEST_F(TestCommodityTariffCurrentAttrs, NextDayEntryDateIsOnFollowingDayWhenNextEntryStartsEarlier)
{
    ApplyTariff(22 * 60, 1 * 60, TimeOfDay(22, 30));

    EXPECT_EQ(ReadDate(Attributes::CurrentDayEntryDate::Id), DataModel::MakeNullable(TimeOfDay(22, 0)));
    EXPECT_EQ(ReadDate(Attributes::NextDayEntryDate::Id), DataModel::MakeNullable(TimeOfDay(25, 0)));
}

} // namespace
