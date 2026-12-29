/**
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

#import "MTRServerAttributesMatterState.h"

#import "MTRServerAttribute_Internal.h"
#import "NSDataSpanConversion.h"

#import <Matter/MTRServerAttribute.h>

#include <access/Privilege.h>
#include <app/data-model/PreEncodedValue.h>
#include <clusters/shared/GlobalIds.h>
#include <lib/support/CodeUtils.h>
#include <platform/LockTracker.h>

using namespace chip;
using namespace chip::app;

namespace {

Access::Privilege ReadPrivilegeFor(MTRAccessControlEntryPrivilege privilege)
{
    switch (privilege) {
    case MTRAccessControlEntryPrivilegeView:
        return Access::Privilege::kView;
    case MTRAccessControlEntryPrivilegeOperate:
        return Access::Privilege::kOperate;
    case MTRAccessControlEntryPrivilegeManage:
        return Access::Privilege::kManage;
    case MTRAccessControlEntryPrivilegeAdminister:
        return Access::Privilege::kAdminister;
    case MTRAccessControlEntryPrivilegeProxyView:
    default:
        break;
    }

    // ProxyView and unknown values require Administer, so that a wrong guess
    // denies access instead of granting it.
    return Access::Privilege::kAdminister;
}

} // anonymous namespace

MTRServerAttributesMatterState::MTRServerAttributesMatterState(NSArray<MTRServerAttribute *> * attributes)
    : mAttributes([attributes copy])
{
}

MTRServerAttribute * MTRServerAttributesMatterState::Find(AttributeId attributeId) const
{
    for (MTRServerAttribute * attribute in mAttributes) {
        if (attribute.attributeID.unsignedLongLongValue == attributeId) {
            return attribute;
        }
    }
    return nil;
}

bool MTRServerAttributesMatterState::Contains(AttributeId attributeId) const
{
    assertChipStackLockedByCurrentThread();

    return Find(attributeId) != nil;
}

size_t MTRServerAttributesMatterState::AttributeEntryCount() const
{
    assertChipStackLockedByCurrentThread();

    // AppendAttributeEntries leaves FeatureMap out, because clusters list it
    // with the other global attributes.
    return mAttributes.count - (Contains(Clusters::Globals::Attributes::FeatureMap::Id) ? 1 : 0);
}

CHIP_ERROR MTRServerAttributesMatterState::AppendAttributeEntries(ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) const
{
    assertChipStackLockedByCurrentThread();

    ReturnErrorOnFailure(builder.EnsureAppendCapacity(AttributeEntryCount()));
    for (MTRServerAttribute * attribute in mAttributes) {
        auto attributeId = static_cast<AttributeId>(attribute.attributeID.unsignedLongLongValue);
        // The global attributes the clusters append include FeatureMap, so
        // listing it here would duplicate it.
        if (attributeId == Clusters::Globals::Attributes::FeatureMap::Id) {
            continue;
        }
        BitFlags<DataModel::AttributeQualityFlags> qualities;
        qualities.Set(DataModel::AttributeQualityFlags::kListAttribute, [attribute.matterSerializedValue isKindOfClass:NSArray.class]);
        ReturnErrorOnFailure(builder.Append(
            DataModel::AttributeEntry(attributeId, qualities, ReadPrivilegeFor(attribute.requiredReadPrivilege), std::nullopt)));
    }
    return CHIP_NO_ERROR;
}

std::optional<CHIP_ERROR> MTRServerAttributesMatterState::Read(AttributeId attributeId, AttributeValueEncoder & encoder) const
{
    assertChipStackLockedByCurrentThread();

    MTRServerAttribute * attribute = Find(attributeId);
    VerifyOrReturnValue(attribute != nil, std::nullopt);

    id value = attribute.matterSerializedValue;
    VerifyOrReturnValue(value != nil, CHIP_ERROR_INCORRECT_STATE);

    if (![value isKindOfClass:NSArray.class]) {
        NSData * data = value;
        return encoder.Encode(DataModel::PreEncodedValue(AsByteSpan(data)));
    }

    NSArray<NSData *> * dataList = value;
    return encoder.EncodeList([dataList](const auto & itemEncoder) {
        for (NSData * item in dataList) {
            ReturnErrorOnFailure(itemEncoder.Encode(DataModel::PreEncodedValue(AsByteSpan(item))));
        }
        return CHIP_NO_ERROR;
    });
}
