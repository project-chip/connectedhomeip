/*
 *    Copyright (c) 2025 Project CHIP Authors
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

#include "commodity-tariff-server.h"
#include "CommodityTariffConsts.h"

#include <algorithm>
#include <app/AttributeAccessInterface.h>
#include <app/AttributeAccessInterfaceRegistry.h>
#include <app/CommandHandlerInterfaceRegistry.h>
#include <app/ConcreteAttributePath.h>
#include <app/InteractionModelEngine.h>
#include <cstdint>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::CommodityTariff;
using namespace chip::app::Clusters::CommodityTariff::Structs;
using namespace chip::app::Clusters::CommodityTariff::Attributes;
using namespace CommodityTariffConsts;
using namespace chip::app::CommodityTariffContainers;

using chip::Protocols::InteractionModel::Status;

namespace chip {
namespace app {
namespace Clusters {
namespace CommodityTariff {

void Delegate::TariffDataUpdate(uint32_t aNowTimestamp)
{

    TariffUpdateCtx UpdCtx = {
        .blockMode = static_cast<BlockModeEnum>(0),
        .TariffStartTimestamp =
            static_cast<StartDateDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kStartDate)).GetNewValue(),
        .mFeature              = mFeature,
        .TariffUpdateTimestamp = aNowTimestamp
    };
    CHIP_ERROR err = CHIP_NO_ERROR;
    if (CHIP_NO_ERROR != (err = TariffDataUpd_Init(UpdCtx)))
    {
        ChipLogError(AppServer, "EGW-CTC: New tariff data rejected due to internal inconsistencies");
    }
    else if (CHIP_NO_ERROR != (err = TariffDataUpd_CrossValidator(UpdCtx)))
    {
        ChipLogError(AppServer, "EGW-CTC: New tariff data rejected due to some cross-fields inconsistencies");
    }
    else
    {
        if (!UpdCtx.TariffStartTimestamp.IsNull() && (UpdCtx.TariffStartTimestamp.Value() > UpdCtx.TariffUpdateTimestamp))
        {
            DelayedTariffUpdateIsActive = true;
            return;
        }
    }
    TariffDataUpd_Finish(err == CHIP_NO_ERROR);
}

CHIP_ERROR Delegate::TariffDataUpd_Init(TariffUpdateCtx & UpdCtx)
{
    for (uint8_t iter = 0; iter < CommodityTariffAttrTypeEnum::kAttrMax; iter++)
    {
        CommodityTariffAttrTypeEnum attr = static_cast<CommodityTariffAttrTypeEnum>(iter);
        auto & mgmtObj                   = GetMgmtObj(attr);
        ReturnErrorOnFailure(mgmtObj.UpdateBegin(&UpdCtx));
    }
    return CHIP_NO_ERROR;
}

struct ThresholdsPerFeatureValidationContext
{
    struct FeatureEntry
    {
        int64_t thresholdVal;
        BitMask<Feature> featureVal;

        bool operator==(const FeatureEntry & other) const
        {
            return (this->thresholdVal == other.thresholdVal) && (this->featureVal == other.featureVal);
        }

        bool haveJointFeatures(const FeatureEntry & other) const
        {
            auto is_have = (this->thresholdVal == other.thresholdVal) && ((this->featureVal.Raw() & other.featureVal.Raw()) != 0);

            ChipLogError(AppServer, "Duplicated threshold value among TCs for the 0x%" PRIx32 " feature in the same tariff period",
                         other.featureVal.Raw());

            return is_have;
        }
    };

    CommodityTariffContainers::CTC_UnorderedSet<FeatureEntry, CommodityTariffConsts::kTariffComponentsAttrMaxLength>
        featuresPerThreshold;

    CHIP_ERROR AddThreshold(uint32_t feature, int64_t threshold)
    {
        FeatureEntry entry = { .thresholdVal = threshold, .featureVal = BitMask<Feature>(feature) };

        for (const auto & existingEntry : featuresPerThreshold)
        {
            VerifyOrReturnError(!entry.haveJointFeatures(existingEntry), CHIP_ERROR_DUPLICATE_KEY_ID);
        }

        VerifyOrReturnError(featuresPerThreshold.insert(entry), CHIP_ERROR_BUFFER_TOO_SMALL);

        return CHIP_NO_ERROR;
    }
};

// Private helper function to build an ID set using CTC_UnorderedSet
template <typename ListType, typename MemberPtr>
static CommodityTariffContainers::CTC_UnorderedSet<uint32_t, CommodityTariffConsts::kDefaultListAttrMaxLength>
BuildIdSetFromList(const ListType & list, MemberPtr member)
{
    CommodityTariffContainers::CTC_UnorderedSet<uint32_t, CommodityTariffConsts::kDefaultListAttrMaxLength> idSet;
    for (const auto & entry : list)
    {
        idSet.insert(entry.*member);
    }
    return idSet;
}

CHIP_ERROR Delegate::TariffDataUpd_CrossValidator(TariffUpdateCtx & UpdCtx)
{
    bool DayEntriesData_is_available = false;

    // Validate required management objects
    VerifyOrReturnLogError(GetMgmtObj(CommodityTariffAttrTypeEnum::kTariffInfo).IsValid(), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnLogError(GetMgmtObj(CommodityTariffAttrTypeEnum::kDayEntries).IsValid(), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnLogError(GetMgmtObj(CommodityTariffAttrTypeEnum::kTariffComponents).IsValid(), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnLogError(GetMgmtObj(CommodityTariffAttrTypeEnum::kTariffPeriods).IsValid(), CHIP_ERROR_INVALID_ARGUMENT);

    if (GetMgmtObj(CommodityTariffAttrTypeEnum::kStartDate).HasNewValue())
    {
        UpdCtx.TariffStartTimestamp =
            static_cast<StartDateDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kStartDate)).GetNewValue().Value();
    }

    const auto & dayEntries =
        static_cast<DayEntriesDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kDayEntries)).GetNewValue().Value();
    const auto & dayPatterns =
        static_cast<DayPatternsDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kDayPatterns)).GetNewValue().Value();
    const auto & tariffComponents =
        static_cast<TariffComponentsDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kTariffComponents)).GetNewValue().Value();
    const auto & tariffPeriods =
        static_cast<TariffPeriodsDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kTariffPeriods)).GetNewValue().Value();

    // Build ID sets for O(1) lookups
    const auto dayEntryIdSet        = BuildIdSetFromList(dayEntries, &DayEntryStruct::Type::dayEntryID);
    const auto tariffComponentIdSet = BuildIdSetFromList(tariffComponents, &TariffComponentStruct::Type::tariffComponentID);
    const auto dayPatternIdSet      = BuildIdSetFromList(dayPatterns, &DayPatternStruct::Type::dayPatternID);

    const auto validateIdsInSet = [](const auto & idSet, const auto & idsToValidate) -> CHIP_ERROR {
        for (uint32_t id : idsToValidate)
        {
            VerifyOrReturnLogError(idSet.contains(id), CHIP_ERROR_KEY_NOT_FOUND);
        }
        return CHIP_NO_ERROR;
    };

    // Validate references from TariffPeriods
    ReturnLogErrorOnFailure(validateIdsInSet(dayEntryIdSet, UpdCtx.RefsToDayEntryIDsFromTariffPeriods));
    ReturnLogErrorOnFailure(validateIdsInSet(tariffComponentIdSet, UpdCtx.RefsToTariffComponentIDsFromTariffPeriods));

    // Validate DayPatterns references
    if (GetMgmtObj(CommodityTariffAttrTypeEnum::kDayPatterns).IsValid())
    {
        ReturnLogErrorOnFailure(validateIdsInSet(dayEntryIdSet, UpdCtx.RefsToDayEntryIDsFromDays));
    }

    // Validate IndividualDays references
    if (GetMgmtObj(CommodityTariffAttrTypeEnum::kIndividualDays).IsValid() &&
        GetMgmtObj(CommodityTariffAttrTypeEnum::kIndividualDays).HasNewValue())
    {
        ReturnLogErrorOnFailure(validateIdsInSet(dayEntryIdSet, UpdCtx.RefsToDayEntryIDsFromDays));
        DayEntriesData_is_available = true;
    }

    // Validate CalendarPeriods references
    if (GetMgmtObj(CommodityTariffAttrTypeEnum::kCalendarPeriods).IsValid() &&
        GetMgmtObj(CommodityTariffAttrTypeEnum::kCalendarPeriods).HasNewValue())
    {
        ReturnLogErrorOnFailure(validateIdsInSet(dayPatternIdSet, UpdCtx.RefsToDayPatternIDsFromCalendarPeriods));
        DayEntriesData_is_available = true;
    }

    VerifyOrReturnLogError(DayEntriesData_is_available, CHIP_ERROR_INVALID_DATA_LIST);

    // Create lookup maps with const correctness
    CTC_UnorderedMap<uint32_t, const Structs::DayEntryStruct::Type *, CommodityTariffConsts::kDayEntriesAttrMaxLength>
        dayEntriesMap;
    CTC_UnorderedMap<uint32_t, const Structs::TariffComponentStruct::Type *, CommodityTariffConsts::kTariffComponentsAttrMaxLength>
        tariffComponentsMap;

    // Populate maps for O(1) lookup
    for (const auto & entry : dayEntries)
    {
        dayEntriesMap.insert(entry.dayEntryID, &entry);
    }

    for (const auto & component : tariffComponents)
    {
        tariffComponentsMap.insert(component.tariffComponentID, &component);
    }

    struct DeStartDurationPair
    {
        uint16_t startTime;
        uint16_t duration;

        bool operator==(const DeStartDurationPair & other) const
        {
            return startTime == other.startTime && duration == other.duration;
        }
    };

    for (const auto & period : tariffPeriods)
    {
        const auto & deIDs = period.dayEntryIDs;
        const auto & tcIDs = period.tariffComponentIDs;

        // Validate Day Entries
        CTC_UnorderedSet<DeStartDurationPair, CommodityTariffConsts::kDayEntriesAttrMaxLength> seenStartDurationPairs;

        for (const uint32_t deID : deIDs)
        {
            // Check if DE exists in original context
            VerifyOrReturnLogError(dayEntryIdSet.contains(deID), CHIP_ERROR_KEY_NOT_FOUND);

            const auto it = dayEntriesMap.find(deID);
            VerifyOrReturnLogError(it != dayEntriesMap.end(), CHIP_ERROR_KEY_NOT_FOUND);

            const auto dayEntry = dayEntriesMap[deID];

            DeStartDurationPair pair;
            pair.startTime = dayEntry->startTime;
            pair.duration =
                dayEntry->duration.HasValue() ? dayEntry->duration.Value() : CommodityTariffConsts::kDayEntryDurationLimit;

            VerifyOrReturnLogError(seenStartDurationPairs.insert(pair), CHIP_ERROR_DUPLICATE_KEY_ID);
        }

        // Validate Tariff Components
        ThresholdsPerFeatureValidationContext validationCtx;

        for (const uint32_t tcID : tcIDs)
        {
            // O(1) existence check using set
            VerifyOrReturnLogError(tariffComponentIdSet.contains(tcID), CHIP_ERROR_KEY_NOT_FOUND);

            VerifyOrReturnLogError(UpdCtx.TariffComponentKeyIDsFeatureMap.find(tcID) !=
                                       UpdCtx.TariffComponentKeyIDsFeatureMap.end(),
                                   CHIP_ERROR_KEY_NOT_FOUND);

            const auto it = tariffComponentsMap.find(tcID);
            VerifyOrReturnLogError(it != tariffComponentsMap.end(), CHIP_ERROR_KEY_NOT_FOUND);

            const auto tariffComponent = it->second;
            const uint32_t featureID   = UpdCtx.TariffComponentKeyIDsFeatureMap[tcID];

            // Skip validation for null thresholds, predicted components, or invalid feature IDs
            if (tariffComponent->threshold.IsNull() || tariffComponent->predicted.ValueOr(false) || featureID == 0)
            {
                continue;
            }

            const int64_t thresholdValue = tariffComponent->threshold.Value();
            ReturnLogErrorOnFailure(validationCtx.AddThreshold(featureID, thresholdValue));
        }
    }

    return CHIP_NO_ERROR;
}

void Delegate::TariffDataUpd_Finish(bool is_success)
{
    AttributeId updatedAttrIds[CommodityTariffAttrTypeEnum::kAttrMax];
    size_t updatedCount = 0;

    for (uint8_t iter = 0; iter < CommodityTariffAttrTypeEnum::kAttrMax; iter++)
    {
        CommodityTariffAttrTypeEnum attr = static_cast<CommodityTariffAttrTypeEnum>(iter);
        auto & mgmtObj                   = GetMgmtObj(attr);
        if (mgmtObj.UpdateFinish(is_success))
        {
            updatedAttrIds[updatedCount++] = mgmtObj.GetAttrId();
        }
    }

    if (mTariffDataUpdatedCb != nullptr && updatedCount > 0)
    {
        ChipLogProgress(NotSpecified, "EGW-CTC: Tariff data applied");
        mTariffDataUpdatedCb(false, updatedAttrIds, updatedCount);
    }
    else
    {
        ChipLogProgress(NotSpecified, "EGW-CTC: Tariff data does not change");
    }
}

void Delegate::TryToActivateDelayedTariff(uint32_t now)
{
    if (!DelayedTariffUpdateIsActive)
    {
        return;
    }

    if (now >= static_cast<StartDateDataClass &>(GetMgmtObj(CommodityTariffAttrTypeEnum::kStartDate)).GetNewValue().Value())
    {
        TariffDataUpd_Finish(true);
        DelayedTariffUpdateIsActive = false;
    }
}

void Delegate::CleanupTariffData()
{
    AttributeId updatedAttrIds[CommodityTariffAttrTypeEnum::kAttrMax];
    size_t updatedCount = 0;

    for (uint8_t iter = 0; iter < CommodityTariffAttrTypeEnum::kAttrMax; iter++)
    {
        CommodityTariffAttrTypeEnum attr = static_cast<CommodityTariffAttrTypeEnum>(iter);
        auto & mgmtObj                   = GetMgmtObj(attr);
        if (mgmtObj.Cleanup())
        {
            if (updatedCount < CommodityTariffAttrTypeEnum::kAttrMax)
            {
                updatedAttrIds[updatedCount++] = mgmtObj.GetAttrId();
            }
            else
            {
                ChipLogError(NotSpecified, "EGW-CTC: Too many cleaned up attributes");
                break;
            }
        }
    }

    if (mTariffDataUpdatedCb != nullptr && updatedCount > 0)
    {
        mTariffDataUpdatedCb(true, updatedAttrIds, updatedCount);
    }
}

CHIP_ERROR Instance::Init()
{
    ReturnErrorOnFailure(CommandHandlerInterfaceRegistry::Instance().RegisterCommandHandler(this));
    VerifyOrReturnError(AttributeAccessInterfaceRegistry::Instance().Register(this), CHIP_ERROR_INCORRECT_STATE);

    return CHIP_NO_ERROR;
}

void Instance::Shutdown()
{
    TEMPORARY_RETURN_IGNORED CommandHandlerInterfaceRegistry::Instance().UnregisterCommandHandler(this);
    AttributeAccessInterfaceRegistry::Instance().Unregister(this);
}

bool Instance::HasFeature(Feature aFeature) const
{
    return mFeature.Has(aFeature);
}

// AttributeAccessInterface
CHIP_ERROR Instance::Read(const ConcreteReadAttributePath & aPath, AttributeValueEncoder & aEncoder)
{
    switch (aPath.mAttributeId)
    {
    // Simple attributes (non-list)
    case TariffInfo::Id:
        return aEncoder.Encode(mDelegate.GetTariffInfo());
    case TariffUnit::Id:
        return aEncoder.Encode(mDelegate.GetTariffUnit());
    case StartDate::Id:
        return aEncoder.Encode(mDelegate.GetStartDate());
    case CurrentDay::Id:
        return aEncoder.Encode(GetCurrentDay());
    case NextDay::Id:
        return aEncoder.Encode(GetNextDay());
    case CurrentDayEntry::Id:
        return aEncoder.Encode(GetCurrentDayEntry());
    case CurrentDayEntryDate::Id:
        return aEncoder.Encode(GetCurrentDayEntryDate());
    case NextDayEntry::Id:
        return aEncoder.Encode(GetNextDayEntry());
    case NextDayEntryDate::Id:
        return aEncoder.Encode(GetNextDayEntryDate());
    case DefaultRandomizationOffset::Id:
        if (!HasFeature(Feature::kRandomization))
        {
            return CHIP_IM_GLOBAL_STATUS(UnsupportedAttribute);
        }
        return aEncoder.Encode(mDelegate.GetDefaultRandomizationOffset());
    case DefaultRandomizationType::Id:
        if (!HasFeature(Feature::kRandomization))
        {
            return CHIP_IM_GLOBAL_STATUS(UnsupportedAttribute);
        }
        return aEncoder.Encode(mDelegate.GetDefaultRandomizationType());
    case FeatureMap::Id:
        return aEncoder.Encode(mFeature);

    // List attributes (using proper chunking)
    case DayEntries::Id: {
        const auto & entries = mDelegate.GetDayEntries();
        if (entries.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&entries](const auto & encoder) {
            for (const auto & entry : entries.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(entry));
            }
            return CHIP_NO_ERROR;
        });
    }
    case DayPatterns::Id: {
        const auto & patterns = mDelegate.GetDayPatterns();
        if (patterns.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&patterns](const auto & encoder) {
            for (const auto & pattern : patterns.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(pattern));
            }
            return CHIP_NO_ERROR;
        });
    }
    case CalendarPeriods::Id: {
        const auto & periods = mDelegate.GetCalendarPeriods();
        if (periods.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&periods](const auto & encoder) {
            for (const auto & period : periods.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(period));
            }
            return CHIP_NO_ERROR;
        });
    }
    case IndividualDays::Id: {
        const auto & days = mDelegate.GetIndividualDays();
        if (days.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&days](const auto & encoder) {
            for (const auto & day : days.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(day));
            }
            return CHIP_NO_ERROR;
        });
    }
    case TariffComponents::Id: {
        const auto & components = mDelegate.GetTariffComponents();
        if (components.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&components](const auto & encoder) {
            for (const auto & component : components.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(component));
            }
            return CHIP_NO_ERROR;
        });
    }
    case TariffPeriods::Id: {
        const auto & periods = mDelegate.GetTariffPeriods();
        if (periods.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&periods](const auto & encoder) {
            for (const auto & period : periods.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(period));
            }
            return CHIP_NO_ERROR;
        });
    }
    case CurrentTariffComponents::Id: {
        const auto & components = GetCurrentTariffComponents();
        if (components.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&components](const auto & encoder) {
            for (const auto & component : components.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(component));
            }
            return CHIP_NO_ERROR;
        });
    }
    case NextTariffComponents::Id: {
        const auto & components = GetNextTariffComponents();
        if (components.IsNull())
        {
            return aEncoder.EncodeNull();
        }
        return aEncoder.EncodeList([&components](const auto & encoder) {
            for (const auto & component : components.Value())
            {
                ReturnErrorOnFailure(encoder.Encode(component));
            }
            return CHIP_NO_ERROR;
        });
    }
    }

    return CHIP_NO_ERROR;
}

template <typename T>
CHIP_ERROR Instance::SetValue(T & currValue, T & newValue, uint32_t attrId)
{
    bool hasChanged = false;

    if (currValue.IsNull() || newValue.IsNull())
    {
        hasChanged = currValue.IsNull() != newValue.IsNull();
    }
    else
    {
        hasChanged = (currValue.Value() != newValue.Value());
    }

    if (hasChanged)
    {
        currValue = newValue;
        AttributeUpdCb(attrId);
    }

    return CHIP_NO_ERROR;
}

void Instance::InvokeCommand(HandlerContext & handlerContext)
{
    using namespace Commands;

    switch (handlerContext.mRequestPath.mCommandId)
    {
    case GetTariffComponent::Id:
        HandleCommand<GetTariffComponent::DecodableType>(
            handlerContext, [this](HandlerContext & ctx, const auto & commandData) { HandleGetTariffComponent(ctx, commandData); });
        return;
    case GetDayEntry::Id:
        HandleCommand<GetDayEntry::DecodableType>(
            handlerContext, [this](HandlerContext & ctx, const auto & commandData) { HandleGetDayEntry(ctx, commandData); });
        return;
    }
}

void Instance::ResetCurrentAttributes()
{
    mCurrentDay.SetNull();
    mNextDay.SetNull();
    mCurrentDayEntry.SetNull();
    mNextDayEntry.SetNull();
    mCurrentDayEntryDate.SetNull();
    mNextDayEntryDate.SetNull();

    mCurrentTariffComponents_MgmtObj.Cleanup();
    mNextTariffComponents_MgmtObj.Cleanup();
}

void Instance::TariffDataUpdatedCb(bool is_erased, const AttributeId * aUpdatedAttrIds, size_t aCount)
{
    // Process each updated attribute
    for (size_t i = 0; i < aCount; i++)
    {
        AttributeUpdCb(aUpdatedAttrIds[i]);
    }

    DeinitCurrentAttrs();

    // Check if essential tariff data is available
    if (mDelegate.GetTariffUnit().IsNull() || mDelegate.GetStartDate().IsNull() || mDelegate.GetTariffInfo().IsNull() ||
        mDelegate.GetDayEntries().IsNull() || mDelegate.GetTariffPeriods().IsNull() || mDelegate.GetTariffComponents().IsNull())
    {
        ChipLogError(AppServer, "Seems the new tariff is unavailable - skip the current/next attrs init");
        return;
    }

    if (!is_erased)
    {
        InitCurrentAttrs();
    }
}

namespace Utils {

using CurrentTariffAttrsCtx = CommodityTariff::Instance::CurrentTariffAttrsCtx;

static constexpr uint32_t kNotFoundPattern = UINT32_MAX;

template <typename T>
uint32_t GetIdFromEntry(const T & aEntry)
{
    return kNotFoundPattern;
}

template <>
uint32_t GetIdFromEntry<Structs::DayEntryStruct::Type>(const Structs::DayEntryStruct::Type & aEntry)
{
    return aEntry.dayEntryID;
}

template <>
uint32_t GetIdFromEntry<Structs::DayPatternStruct::Type>(const Structs::DayPatternStruct::Type & aEntry)
{
    return aEntry.dayPatternID;
}

template <>
uint32_t GetIdFromEntry<Structs::TariffComponentStruct::Type>(const Structs::TariffComponentStruct::Type & aEntry)
{
    return aEntry.tariffComponentID;
}

template <typename T>
const T * GetListEntryById(const DataModel::List<const T> & aList, uint32_t aId)
{
    for (size_t i = 0; i < aList.size(); ++i)
    {
        const T & item  = aList[i];
        uint32_t itemId = GetIdFromEntry(item);

        if (itemId == aId) // Replace 'id' with the actual field name
        {
            return &item;
        }
    }
    return nullptr;
}

DayPatternDayOfWeekBitmap GetDayOfWeek(uint32_t matterTimestamp_s)
{
    // Convert Matter time to Unix epoch
    time_t unixTime = static_cast<time_t>(matterTimestamp_s + kChipEpochSecondsSinceUnixEpoch);

    struct tm utcTimeStruct;
    struct tm * utcTime = gmtime_r(&unixTime, &utcTimeStruct);

    return static_cast<DayPatternDayOfWeekBitmap>(1 << utcTime->tm_wday);
}

uint32_t ToLocalTime(Delegate & aDelegate, uint32_t timestamp)
{
    return timestamp + static_cast<uint32_t>(aDelegate.GetUtcOffset(timestamp));
}

// Returns the UTC timestamp at which the local day containing the given UTC timestamp starts.
uint32_t GetDayStart(Delegate & aDelegate, uint32_t timestamp)
{
    const uint32_t localTime     = ToLocalTime(aDelegate, timestamp);
    const uint32_t localMidnight = localTime - (localTime % kSecondsPerDay);
    const uint32_t estimate      = localMidnight - (localTime - timestamp);

    // The offset can change during the day or at midnight. If local midnight occurs twice, the larger offset gives the first one.
    const int32_t offset = std::max(aDelegate.GetUtcOffset(estimate - 1), aDelegate.GetUtcOffset(estimate));
    return localMidnight - static_cast<uint32_t>(offset);
}

uint32_t GetNextDayStart(Delegate & aDelegate, uint32_t dayStart)
{
    // Days last 23 to 25 hours, so this time is always within the next day.
    constexpr uint32_t kSecondsToNextDay = 36 * kSecondsPerHour;
    return GetDayStart(aDelegate, dayStart + kSecondsToNextDay);
}

Structs::DayStruct::Type FindDay(CurrentTariffAttrsCtx & aCtx, uint32_t timestamp)
{
    Structs::DayStruct::Type defaultDay = { .date        = 0,
                                            .dayType     = DayTypeEnum::kUnknownEnumValue,
                                            .dayEntryIDs = DataModel::List<const uint32_t>() };
    const uint32_t DayStartTS           = GetDayStart(*aCtx.mTariffProvider, timestamp);
    const uint32_t NextDayStartTS       = GetNextDayStart(*aCtx.mTariffProvider, DayStartTS);

    // First check IndividualDays
    if (!aCtx.mTariffProvider->GetIndividualDays().IsNull())
    {
        for (const auto & day : aCtx.mTariffProvider->GetIndividualDays().Value())
        {
            if ((day.date >= DayStartTS) && (day.date < NextDayStartTS))
            {
                return day;
            }
        }
    }

    if (!aCtx.mTariffProvider->GetCalendarPeriods().IsNull())
    {
        const Structs::CalendarPeriodStruct::Type * period = nullptr;
        bool first_item                                    = true;

        for (const auto & entry : aCtx.mTariffProvider->GetCalendarPeriods().Value())
        {
            if (first_item && aCtx.mTariffProvider->GetStartDate().Value() == 0 &&
                (entry.startDate.IsNull() || entry.startDate.Value() == 0))
            {
                period     = &entry; // Use this entry as fallback
                first_item = false;
                continue; // Keep looking for a better match
            }

            // Check if entry matches our target day
            const auto entryStart = entry.startDate.Value();
            if (entryStart >= DayStartTS && entryStart < NextDayStartTS)
            {
                period = &entry; // Found perfect match
                break;           // No need to continue searching
            }
        }

        if (period != nullptr)
        {
            for (const auto & patternID : period->dayPatternIDs)
            {
                auto * pattern =
                    GetListEntryById<Structs::DayPatternStruct::Type>(aCtx.mTariffProvider->GetDayPatterns().Value(), patternID);
                if ((pattern != nullptr) && pattern->daysOfWeek.Has(GetDayOfWeek(ToLocalTime(*aCtx.mTariffProvider, timestamp))))
                {
                    defaultDay.date        = DayStartTS;
                    defaultDay.dayType     = DayTypeEnum::kStandard;
                    defaultDay.dayEntryIDs = pattern->dayEntryIDs;
                    break;
                }
            }
        }
    }

    return defaultDay;
}

bool DayIsValid(Structs::DayStruct::Type * aDay)
{
    if ((aDay->date == 0) || (aDay->dayType == DayTypeEnum::kUnknownEnumValue))
    {
        return false;
    }
    return true;
}

std::pair<const Structs::DayEntryStruct::Type *, const Structs::DayEntryStruct::Type *>
FindDayEntry(CurrentTariffAttrsCtx & aCtx, const DataModel::List<const uint32_t> & dayEntryIDs, uint16_t minutesSinceMidnight,
             uint16_t * newCurrentDayEntryMinutesRemain)
{
    const Structs::DayEntryStruct::Type * currentPtr = nullptr;
    const Structs::DayEntryStruct::Type * nextPtr    = nullptr;
    *newCurrentDayEntryMinutesRemain                 = 0;

    for (size_t i = 0; i < dayEntryIDs.size(); i++)
    {
        nextPtr    = nullptr;
        currentPtr = GetListEntryById<Structs::DayEntryStruct::Type>(aCtx.mTariffProvider->GetDayEntries().Value(), dayEntryIDs[i]);
        if (currentPtr == nullptr)
        {
            continue;
        }

        if (i + 1 < dayEntryIDs.size())
        {
            nextPtr =
                GetListEntryById<Structs::DayEntryStruct::Type>(aCtx.mTariffProvider->GetDayEntries().Value(), dayEntryIDs[i + 1]);
        }
        else
        {
            nextPtr = nullptr;
        }

        // Default: Current entry lasts until end of day
        uint16_t duration = (kDayEntryDurationLimit - currentPtr->startTime);

        if (currentPtr->duration.HasValue())
        {
            duration = currentPtr->duration.Value();
        }
        else if (nextPtr != nullptr && nextPtr->startTime < kDayEntryDurationLimit)
        {
            if (nextPtr->startTime <= currentPtr->startTime)
            {
                // Next entry is on the following day
                duration = static_cast<uint16_t>((kDayEntryDurationLimit - currentPtr->startTime) + nextPtr->startTime);
            }
            else
            {
                // Next entry is on the same day
                duration = nextPtr->startTime - currentPtr->startTime;
            }
        }

        // Check if current entry matches the current time
        if (currentPtr->startTime <= minutesSinceMidnight && (currentPtr->startTime + duration) > minutesSinceMidnight)
        {
            *newCurrentDayEntryMinutesRemain = static_cast<uint16_t>(duration - (minutesSinceMidnight - currentPtr->startTime));
            break;
        }
    }

    return { currentPtr, nextPtr };
}

const Structs::TariffPeriodStruct::Type * FindTariffPeriodByDayEntryId(CurrentTariffAttrsCtx & aCtx, uint32_t dayEntryID)
{
    for (const auto & period : aCtx.mTariffProvider->GetTariffPeriods().Value())
    {
        for (const auto & entryID : period.dayEntryIDs)
        {
            if (entryID == dayEntryID)
            {
                return &period;
            }
        }
    }

    return nullptr;
}

template <size_t ReturnCapacity = CommodityTariffConsts::kTariffPeriodsAttrMaxLength>
CTC_UnorderedSet<const Structs::TariffPeriodStruct::Type *, ReturnCapacity>
FindTariffPeriodsByTariffComponentId(CurrentTariffAttrsCtx & aCtx, uint32_t componentID)
{
    const auto & tariffPeriods = aCtx.mTariffProvider->GetTariffPeriods().Value();
    CTC_UnorderedSet<const Structs::TariffPeriodStruct::Type *, ReturnCapacity> matchingPeriods;

    for (const auto & period : tariffPeriods)
    {
        if (std::find(period.tariffComponentIDs.begin(), period.tariffComponentIDs.end(), componentID) !=
            period.tariffComponentIDs.end())
        {
            matchingPeriods.insert(&period);
        }
    }

    return matchingPeriods;
}

CHIP_ERROR UpdateTariffComponentAttrsDayEntryById(Instance * aInstance, CurrentTariffAttrsCtx & aCtx, uint32_t dayEntryID,
                                                  TariffComponentsDataClass & mgmtObj)
{
    const Structs::TariffPeriodStruct::Type * period = FindTariffPeriodByDayEntryId(aCtx, dayEntryID);

    // Use a fixed-size array with maximum expected components
    Platform::ScopedMemoryBufferWithSize<Structs::TariffComponentStruct::Type> tempBuffer;
    Platform::ScopedMemoryBufferWithSize<char> tempLabelBuffers[kTariffPeriodItemMaxIDs];

    if (period == nullptr)
    {
        return CHIP_ERROR_NOT_FOUND;
    }
    const DataModel::List<const uint32_t> & componentIDs = period->tariffComponentIDs;
    const size_t componentCount                          = componentIDs.size();

    // Validate component count with VerifyOrReturnError
    VerifyOrReturnError(componentCount > 0 && componentCount <= kTariffPeriodItemMaxIDs, CHIP_ERROR_INVALID_LIST_LENGTH);

    // Allocate memory for the component array
    VerifyOrReturnError(tempBuffer.Calloc(componentCount), CHIP_ERROR_NO_MEMORY);

    for (size_t i = 0; i < componentIDs.size(); i++)
    {
        Structs::TariffComponentStruct::Type entry;
        auto current = GetListEntryById<Structs::TariffComponentStruct::Type>(aCtx.mTariffProvider->GetTariffComponents().Value(),
                                                                              componentIDs[i]);
        VerifyOrReturnError(current != nullptr, CHIP_ERROR_NOT_FOUND);

        entry = *current;
        if (current->label.HasValue())
        {
            DataModel::Nullable<chip::CharSpan> tmpNullLabel;
            tmpNullLabel.SetNull();
            if (!current->label.Value().IsNull())
            {
                chip::CharSpan srcLabelSpan = current->label.Value().Value();
                tempLabelBuffers[i].CopyFromSpan(srcLabelSpan);
                tmpNullLabel.SetNonNull(chip::CharSpan(tempLabelBuffers[i].Get(), srcLabelSpan.size()));
            }
            entry.label = MakeOptional(tmpNullLabel);
        }
        tempBuffer[i] = entry;
    }

    ReturnErrorOnFailure(
        mgmtObj.SetNewValue(MakeNullable(DataModel::List<Structs::TariffComponentStruct::Type>(tempBuffer.Get(), componentCount))));

    ReturnErrorOnFailure(mgmtObj.UpdateBegin(nullptr));

    if (mgmtObj.UpdateFinish(true)) // Success path
    {
        aInstance->AttributeUpdCb(mgmtObj.GetAttrId());
    }

    return CHIP_NO_ERROR;
}
} // namespace Utils

using CurrentTariffAttrsCtx = CommodityTariff::Instance::CurrentTariffAttrsCtx;

static void AttrsCtxInit(Delegate & aTariffProvider, CurrentTariffAttrsCtx & aCtx)
{
    aCtx.mTariffProvider = &aTariffProvider;
}

static void AttrsCtxDeinit(CurrentTariffAttrsCtx & aCtx)
{
    aCtx.mTariffProvider = nullptr;
}

void Instance::InitCurrentAttrs()
{
    AttrsCtxInit(mDelegate, mServerTariffAttrsCtx);
    CHIP_ERROR err = UpdateCurrentAttrs();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Failed to initialize current attributes: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

void Instance::TariffTimeAttrsSync()
{
    CHIP_ERROR err = UpdateCurrentAttrs();
    if ((err != CHIP_NO_ERROR) && (err != CHIP_ERROR_NOT_FOUND))
    {
        ChipLogError(AppServer, "Failed to sync tariff time attributes: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

CHIP_ERROR Instance::UpdateCurrentAttrs()
{
    uint32_t matterEpochNow_s;
    CHIP_ERROR err = System::Clock::GetClock_MatterEpochS(matterEpochNow_s);

    if (CHIP_NO_ERROR != err)
    {
        ChipLogError(AppServer, "Unable to get valid time value");
        return CHIP_ERROR_INVALID_TIME;
    }

    if (mServerTariffAttrsCtx.mTariffProvider == nullptr)
    {
        ChipLogError(AppServer, "The tariff is not available");
        return CHIP_ERROR_NOT_FOUND;
    }

    // Update day information
    ReturnErrorOnFailure(UpdateDayInformation(matterEpochNow_s));

    // Update day entry information
    ReturnErrorOnFailure(UpdateDayEntryInformation(matterEpochNow_s));

    return CHIP_NO_ERROR;
}

CHIP_ERROR Instance::UpdateDayInformation(uint32_t matterEpochNow_s)
{
    DataModel::Nullable<Structs::DayStruct::Type> currentDay;
    DataModel::Nullable<Structs::DayStruct::Type> nextDay;

    currentDay.SetNonNull(Utils::FindDay(mServerTariffAttrsCtx, matterEpochNow_s));

    // Find current day
    if (!Utils::DayIsValid(&currentDay.Value()))
    {
        ChipLogError(AppServer, "The mCurrentDay data is invalid");
        return CHIP_ERROR_INTERNAL;
    }

    auto DayIsDifferentFromCurrent = [](const auto & newDay, const auto & currDay) -> bool {
        if (newDay.IsNull() != currDay.IsNull())
            return true;
        if (newDay.IsNull())
            return false;
        return newDay.Value().date != currDay.Value().date;
    };

    if (DayIsDifferentFromCurrent(currentDay, mCurrentDay))
    {
        ChipLogDetail(AppServer, "UpdateCurrentAttrs: current day date: %u", currentDay.Value().date);
        ReturnErrorOnFailure(SetCurrentDay(currentDay));
    }

    nextDay.SetNonNull(
        Utils::FindDay(mServerTariffAttrsCtx, Utils::GetNextDayStart(mDelegate, Utils::GetDayStart(mDelegate, matterEpochNow_s))));

    if (Utils::DayIsValid(&nextDay.Value()) && DayIsDifferentFromCurrent(nextDay, mNextDay))
    {
        ChipLogDetail(AppServer, "UpdateCurrentAttrs: next day date: %u", nextDay.Value().date);
        ReturnErrorOnFailure(SetNextDay(nextDay));
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR Instance::UpdateDayEntryInformation(uint32_t matterEpochNow_s)
{
    if (mCurrentDay.IsNull())
    {
        return CHIP_ERROR_INTERNAL;
    }

    const uint32_t dayStart                  = Utils::GetDayStart(mDelegate, matterEpochNow_s);
    const uint32_t nextDayStart              = Utils::GetNextDayStart(mDelegate, dayStart);
    const uint32_t minutesInDay              = (nextDayStart - dayStart) / 60;
    const uint16_t minutesSinceMidnight      = static_cast<uint16_t>((matterEpochNow_s - dayStart) / 60);
    uint16_t newCurrentDayEntryMinutesRemain = 0;
    auto & currentDayEntryIDs                = mCurrentDay.Value().dayEntryIDs;

    auto [newCurrentDayEntry, newNextDayEntry] =
        Utils::FindDayEntry(mServerTariffAttrsCtx, currentDayEntryIDs, minutesSinceMidnight, &newCurrentDayEntryMinutesRemain);

    // StartTime can be up to 1499 minutes, but the day can be as short as 23 hours.
    if (newNextDayEntry != nullptr && newNextDayEntry->startTime > newCurrentDayEntry->startTime &&
        newNextDayEntry->startTime >= minutesInDay)
    {
        newNextDayEntry = nullptr;
    }

    // mNextDay keeps its previous value when the next day is unknown, so check its date.
    const bool isNextEntryOnNextDay = newNextDayEntry == nullptr && !mNextDay.IsNull() && mNextDay.Value().date >= nextDayStart &&
        !mNextDay.Value().dayEntryIDs.empty();
    if (isNextEntryOnNextDay)
    {
        newNextDayEntry = Utils::GetListEntryById<Structs::DayEntryStruct::Type>(mDelegate.GetDayEntries().Value(),
                                                                                 mNextDay.Value().dayEntryIDs[0]);
    }

    DataModel::Nullable<Structs::DayEntryStruct::Type> updDayEntry;
    DataModel::Nullable<uint32_t> updDayEntryDate;

    auto DayEntryIsDifferent = [](const auto * newEntry, const auto & currEntry) -> bool {
        if (newEntry == nullptr)
        {
            return !currEntry.IsNull();
        }
        if (currEntry.IsNull())
        {
            return true;
        }
        return currEntry.Value() != *newEntry;
    };

    auto DateIsDifferent = [](const auto & newDate, const auto & currDate) -> bool {
        if (newDate.IsNull() && currDate.IsNull())
        {
            return false;
        }
        if (newDate.IsNull() || currDate.IsNull())
        {
            return true;
        }
        return currDate.Value() != newDate.Value();
    };

    // Calculate current day entry and date
    if (newCurrentDayEntry != nullptr)
    {
        updDayEntry.SetNonNull(*newCurrentDayEntry);
        updDayEntryDate.SetNonNull(mCurrentDay.Value().date + (newCurrentDayEntry->startTime * 60));
    }
    // else both remain null

    // Handle current day entry - check if entry OR date changed
    if (DayEntryIsDifferent(newCurrentDayEntry, mCurrentDayEntry) || DateIsDifferent(updDayEntryDate, mCurrentDayEntryDate))
    {
        if (newCurrentDayEntry != nullptr)
        {
            ReturnErrorOnFailure(Utils::UpdateTariffComponentAttrsDayEntryById(
                this, mServerTariffAttrsCtx, newCurrentDayEntry->dayEntryID, mCurrentTariffComponents_MgmtObj));
            ChipLogDetail(AppServer, "UpdateCurrentAttrs: current day entry: %u", updDayEntry.Value().dayEntryID);
        }
        else
        {
            ChipLogDetail(AppServer, "UpdateCurrentAttrs: clearing current day entry");
        }

        ReturnErrorOnFailure(SetCurrentDayEntry(updDayEntry));
        ReturnErrorOnFailure(SetCurrentDayEntryDate(updDayEntryDate));
    }

    updDayEntry.SetNull();
    updDayEntryDate.SetNull();

    // Calculate next day entry and date
    if (newNextDayEntry != nullptr)
    {
        updDayEntry.SetNonNull(*newNextDayEntry);
        if (isNextEntryOnNextDay)
        {
            updDayEntryDate.SetNonNull(nextDayStart + (newNextDayEntry->startTime * 60));
        }
        else if (!mCurrentDayEntryDate.IsNull())
        {
            updDayEntryDate.SetNonNull(mCurrentDayEntryDate.Value() + newCurrentDayEntryMinutesRemain * 60);
        }
    }
    // else both remain null

    // Handle next day entry - check if entry OR date changed
    if (DayEntryIsDifferent(newNextDayEntry, mNextDayEntry) || DateIsDifferent(updDayEntryDate, mNextDayEntryDate))
    {
        if (newNextDayEntry != nullptr)
        {
            ReturnErrorOnFailure(Utils::UpdateTariffComponentAttrsDayEntryById(
                this, mServerTariffAttrsCtx, newNextDayEntry->dayEntryID, mNextTariffComponents_MgmtObj));
            ChipLogDetail(AppServer, "UpdateCurrentAttrs: next day entry: %u", updDayEntry.Value().dayEntryID);
        }
        else
        {
            ChipLogDetail(AppServer, "UpdateCurrentAttrs: clearing next day entry");
        }

        ReturnErrorOnFailure(SetNextDayEntry(updDayEntry));
        ReturnErrorOnFailure(SetNextDayEntryDate(updDayEntryDate));
    }

    return CHIP_NO_ERROR;
}

void Instance::DeinitCurrentAttrs()
{
    AttrsCtxDeinit(mServerTariffAttrsCtx);
    ResetCurrentAttributes();
}

void Instance::HandleGetTariffComponent(HandlerContext & ctx, const Commands::GetTariffComponent::DecodableType & commandData)
{
    Commands::GetTariffComponentResponse::Type response;
    Status status = Status::Failure;

    if (mServerTariffAttrsCtx.mTariffProvider == nullptr)
    {
        ChipLogError(AppServer, "The tariff is not available");
    }
    else
    {
        status         = Status::NotFound;
        auto component = Utils::GetListEntryById<Structs::TariffComponentStruct::Type>(
            mServerTariffAttrsCtx.mTariffProvider->GetTariffComponents().Value(), commandData.tariffComponentID);

        if (component != nullptr)
        {
            std::array<uint32_t, CommodityTariffConsts::kDayEntriesAttrMaxLength> deIDsArray;
            size_t deIDsCount = 0;
            std::array<char, kDefaultStringValuesMaxBufLength> labelBuffer;
            size_t labelLength = 0;

            auto matchingPeriods =
                Utils::FindTariffPeriodsByTariffComponentId(mServerTariffAttrsCtx, commandData.tariffComponentID);

            if (!matchingPeriods.empty())
            {
                bool firstLabel = true;

                for (const auto * period : matchingPeriods)
                {
                    if (!period->label.IsNull())
                    {
                        const auto & periodLabel       = period->label.Value();
                        const size_t periodLabelLength = periodLabel.size();

                        // Add separator if not the first label
                        if (!firstLabel)
                        {
                            if (labelLength + 2 < CommodityTariffConsts::kDefaultStringValuesMaxBufLength) // Space for "; "
                            {
                                labelBuffer[labelLength++] = ';';
                                labelBuffer[labelLength++] = ' ';
                            }
                            else
                            {
                                ChipLogError(AppServer, "Label buffer full, truncating");
                                break;
                            }
                        }

                        // Copy period label to buffer
                        size_t copyLength =
                            std::min(periodLabelLength, CommodityTariffConsts::kDefaultStringValuesMaxBufLength - labelLength);
                        if (copyLength > 0)
                        {
                            memcpy(labelBuffer.data() + labelLength, periodLabel.data(), copyLength);
                            labelLength += copyLength;
                        }

                        firstLabel = false;

                        if (labelLength >= CommodityTariffConsts::kDefaultStringValuesMaxBufLength)
                        {
                            ChipLogError(AppServer, "Label buffer full, truncating");
                            break;
                        }
                    }

                    if (!period->dayEntryIDs.empty())
                    {
                        for (const auto & deID : period->dayEntryIDs)
                        {
                            if (deIDsCount >= CommodityTariffConsts::kDayEntriesAttrMaxLength)
                            {
                                ChipLogError(AppServer, "Day entry ID buffer full, truncating");
                                break;
                            }
                            deIDsArray[deIDsCount++] = deID;
                        }
                    }
                }
            }

            std::sort(deIDsArray.begin(), std::next(deIDsArray.begin(), static_cast<std::ptrdiff_t>(deIDsCount)));

            response.label.SetNull();
            response.dayEntryIDs = DataModel::List<uint32_t>();

            if (labelLength > 0)
            {
                response.label.SetNonNull(chip::CharSpan(labelBuffer.data(), labelLength));
            }

            if (deIDsCount > 0)
            {
                response.dayEntryIDs = DataModel::List<uint32_t>(deIDsArray.data(), deIDsCount);
            }

            response.tariffComponent = *component;
            status                   = Status::Success;

            ctx.mCommandHandler.AddResponse(ctx.mRequestPath, response);
        }
    }

    if (status != Status::Success)
    {
        ctx.mCommandHandler.AddStatus(ctx.mRequestPath, status);
        return;
    }
}

void Instance::HandleGetDayEntry(HandlerContext & ctx, const Commands::GetDayEntry::DecodableType & commandData)
{
    Commands::GetDayEntryResponse::Type response;
    Status status = Status::Failure;

    if (mServerTariffAttrsCtx.mTariffProvider == nullptr)
    {
        ChipLogError(AppServer, "The tariff is not available");
    }
    else
    {
        status     = Status::NotFound;
        auto entry = Utils::GetListEntryById<Structs::DayEntryStruct::Type>(
            mServerTariffAttrsCtx.mTariffProvider->GetDayEntries().Value(), commandData.dayEntryID);

        if (entry != nullptr)
        {
            response.dayEntry = *entry;
            status            = Status::Success;
        }
    }

    if (status != Status::Success)
    {
        ctx.mCommandHandler.AddStatus(ctx.mRequestPath, status);
        return;
    }

    ctx.mCommandHandler.AddResponse(ctx.mRequestPath, response);
}

CommodityTariffAttrsDataMgmt::CTC_BaseDataClassBase & Delegate::GetMgmtObj(CommodityTariffAttrTypeEnum aType)
{
    switch (aType)
    {
    case CommodityTariffAttrTypeEnum::kTariffUnit:
        return mTariffUnit_MgmtObj;
    case CommodityTariffAttrTypeEnum::kStartDate:
        return mStartDate_MgmtObj;
    case CommodityTariffAttrTypeEnum::kDefaultRandomizationOffset:
        return mDefaultRandomizationOffset_MgmtObj;
    case CommodityTariffAttrTypeEnum::kDefaultRandomizationType:
        return mDefaultRandomizationType_MgmtObj;
    case CommodityTariffAttrTypeEnum::kTariffInfo:
        return mTariffInfo_MgmtObj;
    case CommodityTariffAttrTypeEnum::kDayEntries:
        return mDayEntries_MgmtObj;
    case CommodityTariffAttrTypeEnum::kDayPatterns:
        return mDayPatterns_MgmtObj;
    case CommodityTariffAttrTypeEnum::kTariffComponents:
        return mTariffComponents_MgmtObj;
    case CommodityTariffAttrTypeEnum::kTariffPeriods:
        return mTariffPeriods_MgmtObj;
    case CommodityTariffAttrTypeEnum::kIndividualDays:
        return mIndividualDays_MgmtObj;
    case CommodityTariffAttrTypeEnum::kCalendarPeriods:
        return mCalendarPeriods_MgmtObj;
    default:
        VerifyOrDieWithMsg(false, AppServer, "Unknown management attribute type");
        return mTariffUnit_MgmtObj; // return something to satisfy compiler
    }
}

} // namespace CommodityTariff
} // namespace Clusters
} // namespace app
} // namespace chip
