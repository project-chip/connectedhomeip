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

#import "MTRDescriptorCluster.h"

#include <clusters/Descriptor/Enums.h>
#include <clusters/Descriptor/Metadata.h>
#include <clusters/shared/GlobalIds.h>
#include <lib/support/BitFlags.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

MTRDescriptorCluster::MTRDescriptorCluster(EndpointId endpointId, NSArray<MTRServerAttribute *> * attributes)
    : DescriptorCluster(endpointId, DescriptorCluster::OptionalAttributesSet(), Span<const DescriptorCluster::SemanticTag>())
    , mAttributes(attributes)
{
}

CHIP_ERROR MTRDescriptorCluster::Attributes(const ConcreteClusterPath & path,
    ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    Span<const DataModel::AttributeEntry> descriptorAttributes(Descriptor::Attributes::kMandatoryMetadata);
    auto globalAttributes = DefaultServerCluster::GlobalAttributes();
    ReturnErrorOnFailure(builder.EnsureAppendCapacity(descriptorAttributes.size() + mAttributes.AttributeEntryCount() + globalAttributes.size()));
    ReturnErrorOnFailure(builder.AppendElements(descriptorAttributes));
    ReturnErrorOnFailure(mAttributes.AppendAttributeEntries(builder));
    return builder.AppendElements(globalAttributes);
}

DataModel::ActionReturnStatus MTRDescriptorCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
    AttributeValueEncoder & encoder)
{
    if (auto result = mAttributes.Read(request.path.mAttributeId, encoder); result.has_value()) {
        return *result;
    }

    if (request.path.mAttributeId == Globals::Attributes::FeatureMap::Id) {
        BitFlags<Descriptor::Feature> features;
        features.Set(Descriptor::Feature::kTagList, mAttributes.Contains(Descriptor::Attributes::TagList::Id));
        return encoder.Encode(features);
    }

    return DescriptorCluster::ReadAttribute(request, encoder);
}

void MTRDescriptorCluster::AttributeValueChanged(AttributeId attributeId)
{
    NotifyAttributeChanged(attributeId);
}
