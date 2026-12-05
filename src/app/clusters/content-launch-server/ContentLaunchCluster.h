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

#include <app/clusters/content-launch-server/content-launch-delegate.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <clusters/ContentLauncher/Enums.h>
#include <clusters/ContentLauncher/Ids.h>
#include <lib/support/BitFlags.h>

namespace chip::app::Clusters {

/// Server implementation of the Content Launcher cluster.
///
/// The cluster has no attribute storage. Attribute values, FeatureMap and command handling are
/// forwarded to the delegate on every request. The attribute and command lists are derived from
/// the FeatureMap returned by the delegate.
class ContentLaunchCluster : public DefaultServerCluster
{
public:
    /// The delegate must outlive this cluster instance.
    ContentLaunchCluster(EndpointId endpointId, ContentLauncher::Delegate & delegate);

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               TLV::TLVReader & input_arguments, CommandHandler * handler) override;

    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;

    CHIP_ERROR GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder) override;

    /// The delegate owns the attribute values below. The application calls the matching method after
    /// changing a value so that the cluster data version is increased and subscribers are notified.
    void NotifyAcceptHeaderChanged() { NotifyAttributeChanged(ContentLauncher::Attributes::AcceptHeader::Id); }
    void NotifySupportedStreamingProtocolsChanged()
    {
        NotifyAttributeChanged(ContentLauncher::Attributes::SupportedStreamingProtocols::Id);
    }
    void NotifyMovableChanged() { NotifyAttributeChanged(ContentLauncher::Attributes::Movable::Id); }
    void NotifyPresetsChanged() { NotifyAttributeChanged(ContentLauncher::Attributes::Presets::Id); }

private:
    BitFlags<ContentLauncher::Feature> Features() const
    {
        return BitFlags<ContentLauncher::Feature>(mDelegate.GetFeatureMap(mPath.mEndpointId));
    }

    ContentLauncher::Delegate & mDelegate;
};

} // namespace chip::app::Clusters
