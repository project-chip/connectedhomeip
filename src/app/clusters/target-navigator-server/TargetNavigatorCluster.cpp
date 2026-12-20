/*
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

#include <app/clusters/target-navigator-server/TargetNavigatorCluster.h>

#include <app/CommandResponseHelper.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/TargetNavigator/Commands.h>
#include <clusters/TargetNavigator/Ids.h>
#include <clusters/TargetNavigator/Metadata.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app::Clusters {

using Protocols::InteractionModel::Status;

TargetNavigatorCluster::TargetNavigatorCluster(EndpointId endpointId, TargetNavigator::Delegate & delegate, const Config & config) :
    DefaultServerCluster({ endpointId, TargetNavigator::Id }), mDelegate(delegate), mOptionalAttributes(config.optionalAttributes)
{}

DataModel::ActionReturnStatus TargetNavigatorCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                    AttributeValueEncoder & encoder)
{
    using namespace TargetNavigator::Attributes;

    switch (request.path.mAttributeId)
    {
    case ClusterRevision::Id:
        return encoder.Encode(TargetNavigator::kRevision);
    case FeatureMap::Id:
        return encoder.Encode<uint32_t>(0);
    case TargetList::Id:
        return mDelegate.HandleGetTargetList(encoder);
    case CurrentTarget::Id:
        return encoder.Encode(mDelegate.HandleGetCurrentTarget());
    default:
        return Status::UnsupportedAttribute;
    }
}

std::optional<DataModel::ActionReturnStatus> TargetNavigatorCluster::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                                   TLV::TLVReader & input_arguments,
                                                                                   CommandHandler * handler)
{
    using namespace TargetNavigator::Commands;

    switch (request.path.mCommandId)
    {
    case NavigateTarget::Id: {
        NavigateTarget::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        CommandResponseHelper<NavigateTargetResponse::Type> responder(handler, request.path);
        mDelegate.HandleNavigateTarget(responder, data.target, data.data.ValueOr(CharSpan()));
        if (responder.HasSentResponse())
        {
            return std::nullopt;
        }
        ChipLogError(Zcl, "TargetNavigator: NavigateTarget on endpoint %u was not answered by the delegate",
                     static_cast<unsigned>(request.path.mEndpointId));
        return Status::Failure;
    }
    default:
        return Status::UnsupportedCommand;
    }
}

CHIP_ERROR TargetNavigatorCluster::Attributes(const ConcreteClusterPath & path,
                                              ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    using namespace TargetNavigator::Attributes;

    static constexpr DataModel::AttributeEntry kOptionalAttributes[] = {
        CurrentTarget::kMetadataEntry,
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(kMandatoryMetadata), Span(kOptionalAttributes), mOptionalAttributes);
}

CHIP_ERROR TargetNavigatorCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                                    ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    static constexpr DataModel::AcceptedCommandEntry kAcceptedCommands[] = {
        TargetNavigator::Commands::NavigateTarget::kMetadataEntry,
    };
    return builder.ReferenceExisting(kAcceptedCommands);
}

CHIP_ERROR TargetNavigatorCluster::GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder)
{
    static constexpr CommandId kGeneratedCommands[] = {
        TargetNavigator::Commands::NavigateTargetResponse::Id,
    };
    return builder.ReferenceExisting(kGeneratedCommands);
}

} // namespace chip::app::Clusters
