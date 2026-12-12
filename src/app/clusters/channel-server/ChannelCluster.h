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

#include <app/clusters/channel-server/channel-delegate.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/OptionalAttributeSet.h>
#include <clusters/Channel/AttributeIds.h>

namespace chip::app::Clusters {

/// Channel cluster server. Attribute reads and commands are passed to the delegate.
///
/// The attribute and command lists follow the delegate's FeatureMap, which is read on every call:
///   - ChannelList (CL), Lineup (LI), ChangeChannel (CL or LI), GetProgramGuide (EG),
///     RecordProgram and CancelRecordProgram (RP and EG).
///   - ChangeChannelByNumber and SkipChannel are always present.
///   - CurrentChannel is present only if enabled in the constructor.
class ChannelCluster : public DefaultServerCluster
{
public:
    using OptionalAttributeSet = app::OptionalAttributeSet<Channel::Attributes::CurrentChannel::Id>;

    struct Config
    {
        OptionalAttributeSet optionalAttributes;
    };

    /// The delegate must outlive this cluster instance.
    ChannelCluster(EndpointId endpointId, Channel::Delegate & delegate, const Config & config = {});

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               TLV::TLVReader & input_arguments, CommandHandler * handler) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;

    CHIP_ERROR GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder) override;

    /// The delegate owns the attribute values, so the delegate (or the application) calls this when a value changes.
    using DefaultServerCluster::NotifyAttributeChanged;

private:
    Channel::Delegate & mDelegate;
    const OptionalAttributeSet mOptionalAttributes;
};

} // namespace chip::app::Clusters
