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

#include <app/CommandResponseHelper.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/ContentLauncher/Attributes.h>
#include <clusters/ContentLauncher/Commands.h>
#include <clusters/ContentLauncher/Metadata.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app::Clusters {

using namespace ContentLauncher;
using Protocols::InteractionModel::Status;

namespace {

/// A delegate that returns without answering leaves the command without a response. The cluster
/// then answers Failure itself; otherwise the framework adds the status matching the delegate answer.
template <typename ResponseType>
std::optional<DataModel::ActionReturnStatus> StatusForUnansweredCommand(const CommandResponseHelper<ResponseType> & responder,
                                                                        const ConcreteCommandPath & path)
{
    if (responder.HasSentResponse())
    {
        return std::nullopt;
    }
    ChipLogError(Zcl, "ContentLauncher: command " ChipLogFormatMEI " on endpoint %u was not answered by the delegate",
                 ChipLogValueMEI(path.mCommandId), static_cast<unsigned>(path.mEndpointId));
    return Status::Failure;
}

} // namespace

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

std::optional<DataModel::ActionReturnStatus> ContentLaunchCluster::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                                 TLV::TLVReader & input_arguments,
                                                                                 CommandHandler * handler)
{
    switch (request.path.mCommandId)
    {
    case Commands::LaunchContent::Id: {
        Commands::LaunchContent::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));

        CommandResponseHelper<Commands::LauncherResponse::Type> responder(handler, request.path);
        // UseCurrentContext defaults to true per spec when omitted.
        mDelegate.HandleLaunchContent(responder, data.search.parameterList, data.autoPlay, data.data.ValueOr(CharSpan()),
                                      data.playbackPreferences, data.useCurrentContext.ValueOr(true));
        return StatusForUnansweredCommand(responder, request.path);
    }
    case Commands::LaunchURL::Id: {
        Commands::LaunchURL::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));

        CommandResponseHelper<Commands::LauncherResponse::Type> responder(handler, request.path);
        mDelegate.HandleLaunchUrlRequest(responder, data);
        return StatusForUnansweredCommand(responder, request.path);
    }
    case Commands::ContentReplicationRequest::Id: {
        Commands::ContentReplicationRequest::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));

        CommandResponseHelper<Commands::ContentReplicationResponse::Type> responder(handler, request.path);
        mDelegate.HandleContentReplicationRequest(responder);
        return StatusForUnansweredCommand(responder, request.path);
    }
    case Commands::PlayPreset::Id: {
        Commands::PlayPreset::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));

        // The delegate adds the status for this command itself.
        mDelegate.HandlePlayPreset(handler, request.path, data.presetID);
        return std::nullopt;
    }
    default:
        return Status::UnsupportedCommand;
    }
}

CHIP_ERROR ContentLaunchCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                                  ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    const BitFlags<Feature> features = Features();

    ReturnErrorOnFailure(builder.EnsureAppendCapacity(4));
    if (features.Has(Feature::kContentSearch))
    {
        ReturnErrorOnFailure(builder.Append(Commands::LaunchContent::kMetadataEntry));
    }
    if (features.Has(Feature::kURLPlayback))
    {
        ReturnErrorOnFailure(builder.Append(Commands::LaunchURL::kMetadataEntry));
    }
    if (features.Has(Feature::kContentReplication))
    {
        ReturnErrorOnFailure(builder.Append(Commands::ContentReplicationRequest::kMetadataEntry));
    }
    if (features.Has(Feature::kPresets))
    {
        ReturnErrorOnFailure(builder.Append(Commands::PlayPreset::kMetadataEntry));
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR ContentLaunchCluster::GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder)
{
    const BitFlags<Feature> features = Features();

    ReturnErrorOnFailure(builder.EnsureAppendCapacity(2));
    if (features.HasAny(Feature::kContentSearch, Feature::kURLPlayback))
    {
        ReturnErrorOnFailure(builder.Append(Commands::LauncherResponse::Id));
    }
    if (features.Has(Feature::kContentReplication))
    {
        ReturnErrorOnFailure(builder.Append(Commands::ContentReplicationResponse::Id));
    }
    return CHIP_NO_ERROR;
}

} // namespace chip::app::Clusters
