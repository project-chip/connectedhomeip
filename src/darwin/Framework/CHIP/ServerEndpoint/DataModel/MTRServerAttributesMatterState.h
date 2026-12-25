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

#pragma once

#import <Foundation/Foundation.h>

#include <app/AttributeValueEncoder.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/ReadOnlyBuffer.h>

#include <optional>

@class MTRServerAttribute;

/**
 * The Matter-queue view of one cluster's MTRServerAttributes.  The list of
 * attributes is fixed at construction.
 *
 * Constructed off the Matter queue.  Every other call, except destruction,
 * happens on the Matter queue.
 */
class MTRServerAttributesMatterState {
public:
    explicit MTRServerAttributesMatterState(NSArray<MTRServerAttribute *> * attributes);

    bool Contains(chip::AttributeId attributeId) const;

    /**
     * The number of entries AppendAttributeEntries appends.
     */
    size_t AttributeEntryCount() const;

    /**
     * Appends an entry for every attribute except FeatureMap, in the order the
     * attributes were given at construction.  FeatureMap is left out because
     * clusters list it with the other global attributes.
     *
     * An entry is marked as a list attribute exactly when the attribute's
     * current matterSerializedValue is a list, since MTRServerAttribute has no
     * declared type.
     */
    CHIP_ERROR AppendAttributeEntries(chip::ReadOnlyBufferBuilder<chip::app::DataModel::AttributeEntry> & builder) const;

    /**
     * Returns std::nullopt when attributeId is not one of these attributes.
     */
    std::optional<CHIP_ERROR> Read(chip::AttributeId attributeId, chip::app::AttributeValueEncoder & encoder) const;

private:
    MTRServerAttribute * Find(chip::AttributeId attributeId) const;

    NSArray<MTRServerAttribute *> * mAttributes;
};
