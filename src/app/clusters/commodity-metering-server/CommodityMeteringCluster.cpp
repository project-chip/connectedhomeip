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
#include "CommodityMeteringCluster.h"

#include <algorithm>
#include <cstdint>
#include <limits>

#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/CommodityMetering/Metadata.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Globals;
using namespace chip::app::Clusters::CommodityMetering;
using namespace chip::app::Clusters::CommodityMetering::Attributes;
using chip::Protocols::InteractionModel::Status;

namespace {

constexpr uint8_t kMaxTariffComponentIDsPerMeteredQuantityEntry = 128;
constexpr uint16_t kMaximumMeteredQuantitiesMinValue            = 1;

bool SpanEqual(const Span<const uint32_t> & a, const Span<const uint32_t> & b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end());
}

bool MeteredQuantityStructEqual(const CommodityMetering::Structs::MeteredQuantityStruct::Type & lhs,
                                const CommodityMetering::Structs::MeteredQuantityStruct::Type & rhs)
{
    return SpanEqual(lhs.tariffComponentIDs, rhs.tariffComponentIDs) && (lhs.quantity == rhs.quantity);
}

bool NullableListsEqual(const DataModel::Nullable<DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>> & a,
                        const DataModel::Nullable<DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>> & b)
{
    if (a.IsNull() || b.IsNull())
    {
        return a.IsNull() == b.IsNull();
    }

    if (a.Value().size() != b.Value().size())
    {
        return false;
    }

    for (size_t i = 0; i < a.Value().size(); i++)
    {
        if (!MeteredQuantityStructEqual(a.Value()[i], b.Value()[i]))
        {
            return false;
        }
    }
    return true;
}

template <typename T>
struct SpanCopier
{
    static CHIP_ERROR Copy(const Span<const T> & source, DataModel::List<const T> & destination,
                           size_t maxElements = std::numeric_limits<size_t>::max())
    {
        if (!destination.empty())
        {
            return CHIP_ERROR_IN_USE;
        }

        if (source.empty())
        {
            destination = DataModel::List<const T>();
            return CHIP_NO_ERROR;
        }

        size_t elementsToCopy = std::min(source.size(), maxElements);
        auto * buffer         = static_cast<T *>(Platform::MemoryCalloc(elementsToCopy, sizeof(T)));

        if (!buffer)
        {
            return CHIP_ERROR_NO_MEMORY;
        }

        std::copy(source.begin(), source.begin() + elementsToCopy, buffer);
        destination = DataModel::List<const T>(buffer, elementsToCopy);
        return CHIP_NO_ERROR;
    }
};

void CleanUpIDs(DataModel::List<const uint32_t> & IDs)
{
    if (!IDs.empty() && IDs.data())
    {
        Platform::MemoryFree(const_cast<uint32_t *>(IDs.data()));
        IDs = DataModel::List<const uint32_t>();
    }
}

void CleanupMeteredQuantityData(DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type> & aValue)
{
    if (aValue.data() != nullptr)
    {
        for (auto & item : aValue)
        {
            CleanUpIDs(item.tariffComponentIDs);
        }

        Platform::MemoryFree(aValue.data());
        aValue = DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>();
    }
}

CHIP_ERROR CopyMeteredQuantityEntry(const CommodityMetering::Structs::MeteredQuantityStruct::Type & src,
                                    CommodityMetering::Structs::MeteredQuantityStruct::Type & dest)
{
    dest.quantity = src.quantity;

    return SpanCopier<uint32_t>::Copy(src.tariffComponentIDs, dest.tariffComponentIDs,
                                      kMaxTariffComponentIDsPerMeteredQuantityEntry);
}

} // namespace

namespace chip::app::Clusters {

CommodityMeteringCluster::CommodityMeteringCluster(EndpointId endpointId) :
    DefaultServerCluster(ConcreteClusterPath(endpointId, CommodityMetering::Id))
{}

CommodityMeteringCluster::~CommodityMeteringCluster()
{
    if (!mMeteredQuantity.IsNull())
    {
        CleanupMeteredQuantityData(mMeteredQuantity.Value());
    }
}

CHIP_ERROR CommodityMeteringCluster::SetMeteredQuantity(
    const DataModel::Nullable<DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>> & newValue)
{
    if (NullableListsEqual(newValue, mMeteredQuantity))
    {
        return CHIP_NO_ERROR;
    }

    if (newValue.IsNull())
    {
        if (!mMeteredQuantity.IsNull())
        {
            CleanupMeteredQuantityData(mMeteredQuantity.Value());
        }
        mMeteredQuantity.SetNull();
    }
    else
    {
        VerifyOrReturnError(!mMaximumMeteredQuantities.IsNull(), CHIP_ERROR_INCORRECT_STATE);

        size_t len = newValue.Value().size();
        VerifyOrReturnError(len <= mMaximumMeteredQuantities.Value(), CHIP_ERROR_INVALID_LIST_LENGTH);

        if (len == 0)
        {
            if (!mMeteredQuantity.IsNull())
            {
                CleanupMeteredQuantityData(mMeteredQuantity.Value());
            }
            mMeteredQuantity = MakeNullable(DataModel::List<CommodityMetering::Structs::MeteredQuantityStruct::Type>());
        }
        else
        {
            Platform::ScopedMemoryBuffer<CommodityMetering::Structs::MeteredQuantityStruct::Type> buffer;
            VerifyOrReturnError(buffer.Calloc(len).Get() != nullptr, CHIP_ERROR_NO_MEMORY);

            for (size_t idx = 0; idx < len; idx++)
            {
                CHIP_ERROR err = CopyMeteredQuantityEntry(newValue.Value()[idx], buffer[idx]);
                if (err != CHIP_NO_ERROR)
                {
                    for (size_t cleanupIdx = 0; cleanupIdx < idx; cleanupIdx++)
                    {
                        CleanUpIDs(buffer[cleanupIdx].tariffComponentIDs);
                    }
                    buffer.Free();
                    return err;
                }
            }

            if (!mMeteredQuantity.IsNull())
            {
                CleanupMeteredQuantityData(mMeteredQuantity.Value());
            }
            mMeteredQuantity = MakeNullable(DataModel::List(buffer.Release(), len));
        }
    }

    NotifyAttributeChanged(MeteredQuantity::Id);
    return CHIP_NO_ERROR;
}

CHIP_ERROR CommodityMeteringCluster::SetMeteredQuantityTimestamp(DataModel::Nullable<uint32_t> newValue)
{
    if (SetAttributeValue(mMeteredQuantityTimestamp, newValue, MeteredQuantityTimestamp::Id))
    {
        if (newValue.IsNull())
        {
            ChipLogDetail(AppServer, "MeteredQuantityTimestamp updated to Null");
        }
        else
        {
            ChipLogDetail(AppServer, "MeteredQuantityTimestamp updated to %lu", static_cast<unsigned long int>(newValue.Value()));
        }
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR CommodityMeteringCluster::SetTariffUnit(DataModel::Nullable<Globals::TariffUnitEnum> newValue)
{
    if (!newValue.IsNull())
    {
        VerifyOrReturnError(EnsureKnownEnumValue(newValue.Value()) != Globals::TariffUnitEnum::kUnknownEnumValue,
                            CHIP_IM_GLOBAL_STATUS(ConstraintError));
    }

    if (SetAttributeValue(mTariffUnit, newValue, TariffUnit::Id) && !mTariffUnit.IsNull())
    {
        ChipLogDetail(AppServer, "Endpoint: %d - mTariffUnit updated to %d", mPath.mEndpointId, to_underlying(mTariffUnit.Value()));
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR CommodityMeteringCluster::SetMaximumMeteredQuantities(DataModel::Nullable<uint16_t> newValue)
{
    if (!newValue.IsNull())
    {
        VerifyOrReturnError(newValue.Value() >= kMaximumMeteredQuantitiesMinValue, CHIP_ERROR_INVALID_ARGUMENT);
    }

    if (SetAttributeValue(mMaximumMeteredQuantities, newValue, MaximumMeteredQuantities::Id))
    {
        if (newValue.IsNull())
        {
            ChipLogDetail(AppServer, "MaximumMeteredQuantities updated to Null");
        }
        else
        {
            ChipLogDetail(AppServer, "MaximumMeteredQuantities updated to %lu", static_cast<unsigned long int>(newValue.Value()));
        }
    }
    return CHIP_NO_ERROR;
}

DataModel::ActionReturnStatus CommodityMeteringCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                      AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case ClusterRevision::Id:
        return encoder.Encode(CommodityMetering::kRevision);
    case FeatureMap::Id:
        return encoder.Encode(static_cast<uint32_t>(0));
    case MeteredQuantity::Id: {
        if (mMeteredQuantity.IsNull())
        {
            return encoder.EncodeNull();
        }
        auto & list = mMeteredQuantity.Value();
        return encoder.EncodeList([&list](const auto & listEncoder) {
            for (const auto & item : list)
            {
                ReturnErrorOnFailure(listEncoder.Encode(item));
            }
            return CHIP_NO_ERROR;
        });
    }
    case MeteredQuantityTimestamp::Id:
        return encoder.Encode(mMeteredQuantityTimestamp);
    case TariffUnit::Id:
        return encoder.Encode(mTariffUnit);
    case MaximumMeteredQuantities::Id:
        return encoder.Encode(mMaximumMeteredQuantities);
    default:
        return Status::UnsupportedAttribute;
    }
}

CHIP_ERROR CommodityMeteringCluster::Attributes(const ConcreteClusterPath & path,
                                                ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(kMandatoryMetadata), {});
}

} // namespace chip::app::Clusters
