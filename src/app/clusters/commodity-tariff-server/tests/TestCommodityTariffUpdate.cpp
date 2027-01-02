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
#include <lib/support/CHIPMem.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::CommodityTariff;

using AttrType = Delegate::CommodityTariffAttrTypeEnum;

constexpr uint32_t kNow          = 851558400;
constexpr uint32_t kUnknownID    = 999;
constexpr size_t kMaxPeriodIDs   = CommodityTariffConsts::kTariffPeriodItemMaxIDs;
constexpr uint8_t kAllDaysMask   = CommodityTariffConsts::kFullWeekMask;
constexpr uint32_t kDayPatternID = 1;

// Builds a tariff with one day pattern, one calendar period and one tariff period. The tariff period references
// kMaxPeriodIDs day entries and kMaxPeriodIDs tariff components. Tests change one field to make the tariff invalid.
class TestCommodityTariffUpdate : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

protected:
    void SetUp() override
    {
        mDelegate.SetFeatures(Feature::kFriendlyCredit);

        for (size_t i = 0; i < kMaxPeriodIDs; i++)
        {
            const auto id = static_cast<uint32_t>(i + 1);

            mDayEntryIDs[i]           = id;
            mDayEntries[i].dayEntryID = id;
            mDayEntries[i].startTime  = static_cast<uint16_t>(i * 60);

            mTariffComponentIDs[i]                 = id;
            mTariffComponents[i].tariffComponentID = id;
            mTariffComponents[i].friendlyCredit    = MakeOptional(true);
            mTariffComponents[i].threshold         = DataModel::MakeNullable(static_cast<int64_t>(i));
        }

        mDayPatterns[0].dayPatternID = kDayPatternID;
        mDayPatterns[0].daysOfWeek   = BitMask<DayPatternDayOfWeekBitmap>(kAllDaysMask);
        mDayPatterns[0].dayEntryIDs  = mDayEntryIDs;

        mCalendarPeriods[0].dayPatternIDs = mDayPatternIDs;

        mTariffPeriods[0].dayEntryIDs        = mDayEntryIDs;
        mTariffPeriods[0].tariffComponentIDs = mTariffComponentIDs;
    }

    template <typename T>
    void SetNewValue(AttrType type, const T & value)
    {
        const auto nullable = DataModel::MakeNullable(value);
        ASSERT_SUCCESS(mDelegate.GetMgmtObj(type).SetNewValueFromVoid(&nullable));
    }

    // Returns true if the delegate accepts the tariff.
    bool ApplyTariff()
    {
        Structs::TariffInformationStruct::Type tariffInfo;
        tariffInfo.blockMode = DataModel::MakeNullable(BlockModeEnum::kCombined);

        SetNewValue(AttrType::kTariffInfo, tariffInfo);
        SetNewValue(AttrType::kTariffUnit, Clusters::Globals::TariffUnitEnum::kKWh);
        SetNewValue(AttrType::kStartDate, uint32_t{ 0 });
        SetNewValue(AttrType::kDayEntries, DataModel::List<Structs::DayEntryStruct::Type>(mDayEntries));
        SetNewValue(AttrType::kDayPatterns, DataModel::List<Structs::DayPatternStruct::Type>(mDayPatterns));
        SetNewValue(AttrType::kCalendarPeriods, DataModel::List<Structs::CalendarPeriodStruct::Type>(mCalendarPeriods));
        SetNewValue(AttrType::kTariffComponents, DataModel::List<Structs::TariffComponentStruct::Type>(mTariffComponents));
        SetNewValue(AttrType::kTariffPeriods, DataModel::List<Structs::TariffPeriodStruct::Type>(mTariffPeriods));
        mDelegate.TariffDataUpdate(kNow);

        return !mDelegate.GetTariffPeriods().IsNull();
    }

    uint32_t mDayEntryIDs[kMaxPeriodIDs];
    uint32_t mTariffComponentIDs[kMaxPeriodIDs];
    uint32_t mDayPatternIDs[1] = { kDayPatternID };

    Structs::DayEntryStruct::Type mDayEntries[kMaxPeriodIDs];
    Structs::DayPatternStruct::Type mDayPatterns[1];
    Structs::CalendarPeriodStruct::Type mCalendarPeriods[1];
    Structs::TariffComponentStruct::Type mTariffComponents[kMaxPeriodIDs];
    Structs::TariffPeriodStruct::Type mTariffPeriods[1];

    Delegate mDelegate;
};

TEST_F(TestCommodityTariffUpdate, AcceptsPeriodWithMaximumNumberOfIDs)
{
    EXPECT_TRUE(ApplyTariff());
}

TEST_F(TestCommodityTariffUpdate, RejectsUnknownDayEntryIDInTariffPeriod)
{
    const uint32_t dayEntryIDs[]  = { 1, kUnknownID };
    mTariffPeriods[0].dayEntryIDs = dayEntryIDs;
    EXPECT_FALSE(ApplyTariff());
}

TEST_F(TestCommodityTariffUpdate, RejectsUnknownDayEntryIDInDayPattern)
{
    const uint32_t dayEntryIDs[] = { 1, kUnknownID };
    mDayPatterns[0].dayEntryIDs  = dayEntryIDs;
    EXPECT_FALSE(ApplyTariff());
}

TEST_F(TestCommodityTariffUpdate, RejectsUnknownTariffComponentIDInTariffPeriod)
{
    mTariffComponentIDs[kMaxPeriodIDs - 1] = kUnknownID;
    EXPECT_FALSE(ApplyTariff());
}

TEST_F(TestCommodityTariffUpdate, RejectsUnknownDayPatternIDInCalendarPeriod)
{
    mDayPatternIDs[0] = kUnknownID;
    EXPECT_FALSE(ApplyTariff());
}

TEST_F(TestCommodityTariffUpdate, RejectsDayEntriesWithSameStartAndDurationInTariffPeriod)
{
    mDayEntries[kMaxPeriodIDs - 1].startTime = mDayEntries[0].startTime;
    EXPECT_FALSE(ApplyTariff());
}

TEST_F(TestCommodityTariffUpdate, RejectsComponentsWithSameFeatureAndThresholdInTariffPeriod)
{
    mTariffComponents[kMaxPeriodIDs - 1].threshold = mTariffComponents[0].threshold;
    EXPECT_FALSE(ApplyTariff());
}

} // namespace
