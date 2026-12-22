/**
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

#include <app/clusters/application-basic-server/ApplicationBasicCluster.h>

#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/ApplicationBasic/Metadata.h>

#include <string>

namespace chip::app::Clusters {

namespace ApplicationBasic {

CHIP_ERROR Delegate::HandleGetApplication(app::AttributeValueEncoder & aEncoder)
{
    ApplicationBasicApplicationType application;
    application.catalogVendorID = mCatalogVendorApp.catalogVendorId;
    application.applicationID   = CharSpan::fromCharString(mCatalogVendorApp.applicationId);
    return aEncoder.Encode(application);
}

bool Delegate::Matches(const ApplicationBasicApplicationType & match)
{
    std::string appId(match.applicationID.data(), match.applicationID.size());
    CatalogVendorApp matchApp(match.catalogVendorID, appId.c_str());
    return mCatalogVendorApp.Matches(&matchApp);
}

} // namespace ApplicationBasic

ApplicationBasicCluster::ApplicationBasicCluster(EndpointId endpointId, ApplicationBasic::Delegate & delegate,
                                                 const Config & config) :
    DefaultServerCluster({ endpointId, ApplicationBasic::Id }),
    mDelegate(delegate), mOptionalAttributes(config.optionalAttributes)
{}

DataModel::ActionReturnStatus ApplicationBasicCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                     AttributeValueEncoder & encoder)
{
    using namespace ApplicationBasic::Attributes;

    switch (request.path.mAttributeId)
    {
    case ClusterRevision::Id:
        return encoder.Encode(ApplicationBasic::kRevision);
    case FeatureMap::Id:
        return encoder.Encode<uint32_t>(0);
    case VendorName::Id:
        return mDelegate.HandleGetVendorName(encoder);
    case VendorID::Id:
        return encoder.Encode(mDelegate.HandleGetVendorId());
    case ApplicationName::Id:
        return mDelegate.HandleGetApplicationName(encoder);
    case ProductID::Id:
        return encoder.Encode(mDelegate.HandleGetProductId());
    case Application::Id:
        return mDelegate.HandleGetApplication(encoder);
    case Status::Id:
        return encoder.Encode(mDelegate.HandleGetStatus());
    case ApplicationVersion::Id:
        return mDelegate.HandleGetApplicationVersion(encoder);
    case AllowedVendorList::Id:
        return mDelegate.HandleGetAllowedVendorList(encoder);
    default:
        return Protocols::InteractionModel::Status::UnsupportedAttribute;
    }
}

CHIP_ERROR ApplicationBasicCluster::Attributes(const ConcreteClusterPath & path,
                                               ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    using namespace ApplicationBasic::Attributes;

    static constexpr DataModel::AttributeEntry kOptionalAttributes[] = {
        VendorName::kMetadataEntry,
        VendorID::kMetadataEntry,
        ProductID::kMetadataEntry,
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(kMandatoryMetadata), Span(kOptionalAttributes), mOptionalAttributes);
}

} // namespace chip::app::Clusters
