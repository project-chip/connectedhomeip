/**
 *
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

#include <app/clusters/content-launch-server/ContentLaunchCluster.h>

#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/ContentLauncher/Attributes.h>
#include <clusters/ContentLauncher/Metadata.h>

namespace chip::app::Clusters {

using namespace ContentLauncher;
using Protocols::InteractionModel::Status;

ContentLaunchCluster::ContentLaunchCluster(EndpointId endpointId, ContentLauncher::Delegate & delegate) :
    DefaultServerCluster({ endpointId, ContentLauncher::Id }), mDelegate(delegate)
{}

DataModel::ActionReturnStatus ContentLaunchCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                  AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case Attributes::AcceptHeader::Id:
        return mDelegate.HandleGetAcceptHeaderList(encoder);
    case Attributes::SupportedStreamingProtocols::Id:
        return encoder.Encode(mDelegate.HandleGetSupportedStreamingProtocols());
    case Attributes::Movable::Id:
        return encoder.Encode(mDelegate.HandleGetMovable());
    case Attributes::Presets::Id:
        return mDelegate.HandleGetPresets(encoder);
    case Attributes::FeatureMap::Id:
        return encoder.Encode(mDelegate.GetFeatureMap(mPath.mEndpointId));
    case Attributes::ClusterRevision::Id:
        return encoder.Encode(ContentLauncher::kRevision);
    default:
        return Status::UnsupportedAttribute;
    }
}

CHIP_ERROR ContentLaunchCluster::Attributes(const ConcreteClusterPath & path,
                                            ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    const BitFlags<Feature> features = Features();

    const AttributeListBuilder::OptionalAttributeEntry optionalAttributes[] = {
        { features.Has(Feature::kURLPlayback), Attributes::AcceptHeader::kMetadataEntry },
        { features.Has(Feature::kURLPlayback), Attributes::SupportedStreamingProtocols::kMetadataEntry },
        { features.Has(Feature::kContentReplication), Attributes::Movable::kMetadataEntry },
        { features.Has(Feature::kPresets), Attributes::Presets::kMetadataEntry },
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(Attributes::kMandatoryMetadata), Span(optionalAttributes));
}

} // namespace chip::app::Clusters
