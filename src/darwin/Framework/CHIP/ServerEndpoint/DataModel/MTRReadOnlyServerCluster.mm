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

#import "MTRReadOnlyServerCluster.h"

#include <clusters/shared/GlobalIds.h>
#include <protocols/interaction_model/StatusCode.h>

using namespace chip;
using namespace chip::app;

MTRReadOnlyServerCluster::MTRReadOnlyServerCluster(EndpointId endpointId, ClusterId clusterId, uint16_t clusterRevision,
    NSArray<MTRServerAttribute *> * attributes)
    : DefaultServerCluster({ endpointId, clusterId })
    , mClusterRevision(clusterRevision)
    , mAttributes(attributes)
{
}

CHIP_ERROR MTRReadOnlyServerCluster::Attributes(const ConcreteClusterPath & path,
    ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    auto globalAttributes = DefaultServerCluster::GlobalAttributes();
    ReturnErrorOnFailure(builder.EnsureAppendCapacity(mAttributes.AttributeEntryCount() + globalAttributes.size()));
    ReturnErrorOnFailure(mAttributes.AppendAttributeEntries(builder));
    return builder.AppendElements(globalAttributes);
}

DataModel::ActionReturnStatus MTRReadOnlyServerCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
    AttributeValueEncoder & encoder)
{
    if (auto result = mAttributes.Read(request.path.mAttributeId, encoder); result.has_value()) {
        return *result;
    }

    switch (request.path.mAttributeId) {
    case Clusters::Globals::Attributes::FeatureMap::Id:
        return encoder.Encode(static_cast<uint32_t>(0));
    case Clusters::Globals::Attributes::ClusterRevision::Id:
        return encoder.Encode(mClusterRevision);
    default:
        return Protocols::InteractionModel::Status::UnsupportedAttribute;
    }
}

void MTRReadOnlyServerCluster::AttributeValueChanged(AttributeId attributeId)
{
    NotifyAttributeChanged(attributeId);
}
