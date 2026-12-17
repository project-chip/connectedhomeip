/*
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

#include <app/clusters/application-basic-server/application-basic-delegate.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/OptionalAttributeSet.h>
#include <clusters/ApplicationBasic/AttributeIds.h>

namespace chip::app::Clusters {

/// Application Basic cluster server. Every attribute read except the global attributes is passed to the delegate.
///
/// VendorName, VendorID and ProductID are present only if enabled in the constructor.
class ApplicationBasicCluster : public DefaultServerCluster
{
public:
    using OptionalAttributeSet =
        app::OptionalAttributeSet<ApplicationBasic::Attributes::VendorName::Id, ApplicationBasic::Attributes::VendorID::Id,
                                  ApplicationBasic::Attributes::ProductID::Id>;

    struct Config
    {
        OptionalAttributeSet optionalAttributes;
    };

    /// The delegate must outlive this cluster instance.
    ApplicationBasicCluster(EndpointId endpointId, ApplicationBasic::Delegate & delegate, const Config & config = {});

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    /// The delegate owns Status, so the delegate (or the application) calls this when Status changes.
    using DefaultServerCluster::NotifyAttributeChanged;

private:
    ApplicationBasic::Delegate & mDelegate;
    const OptionalAttributeSet mOptionalAttributes;
};

} // namespace chip::app::Clusters
