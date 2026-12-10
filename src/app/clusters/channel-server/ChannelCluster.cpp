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

#include <app/clusters/channel-server/ChannelCluster.h>

#include <app/CommandResponseHelper.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/Channel/Attributes.h>
#include <clusters/Channel/Commands.h>
#include <clusters/Channel/Ids.h>
#include <clusters/Channel/Metadata.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app::Clusters {

using Protocols::InteractionModel::Status;

namespace {

std::optional<DataModel::ActionReturnStatus> ResponseCommandResult(bool responseSent, const ConcreteCommandPath & path)
{
    if (responseSent)
    {
        return std::nullopt;
    }
    ChipLogError(Zcl, "Channel: command " ChipLogFormatMEI " on endpoint %u was not answered by the delegate",
                 ChipLogValueMEI(path.mCommandId), static_cast<unsigned>(path.mEndpointId));
    return Status::Failure;
}

DataModel::ActionReturnStatus StatusCommandResult(bool accepted)
{
    return accepted ? Status::Success : Status::Failure;
}

} // namespace

bool Channel::Delegate::HasFeature(EndpointId endpoint, Feature feature)
{
    return BitFlags<Feature>(GetFeatureMap(endpoint)).Has(feature);
}

ChannelCluster::ChannelCluster(EndpointId endpointId, Channel::Delegate & delegate, const Config & config) :
    DefaultServerCluster({ endpointId, Channel::Id }), mDelegate(delegate), mOptionalAttributes(config.optionalAttributes)
{}

DataModel::ActionReturnStatus ChannelCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                            AttributeValueEncoder & encoder)
{
    using namespace Channel::Attributes;

    switch (request.path.mAttributeId)
    {
    case ClusterRevision::Id:
        return encoder.Encode(Channel::kRevision);
    case FeatureMap::Id:
        return encoder.Encode(mDelegate.GetFeatureMap(mPath.mEndpointId));
    case ChannelList::Id:
        return mDelegate.HandleGetChannelList(encoder);
    case Lineup::Id:
        return mDelegate.HandleGetLineup(encoder);
    case CurrentChannel::Id:
        return mDelegate.HandleGetCurrentChannel(encoder);
    default:
        return Status::UnsupportedAttribute;
    }
}

std::optional<DataModel::ActionReturnStatus> ChannelCluster::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                           TLV::TLVReader & input_arguments,
                                                                           CommandHandler * handler)
{
    using namespace Channel::Commands;

    switch (request.path.mCommandId)
    {
    case ChangeChannel::Id: {
        ChangeChannel::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        CommandResponseHelper<ChangeChannelResponse::Type> responder(handler, request.path);
        mDelegate.HandleChangeChannel(responder, data.match);
        return ResponseCommandResult(responder.HasSentResponse(), request.path);
    }
    case ChangeChannelByNumber::Id: {
        ChangeChannelByNumber::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        return StatusCommandResult(mDelegate.HandleChangeChannelByNumber(data.majorNumber, data.minorNumber));
    }
    case SkipChannel::Id: {
        SkipChannel::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        return StatusCommandResult(mDelegate.HandleSkipChannel(data.count));
    }
    case GetProgramGuide::Id: {
        GetProgramGuide::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        CommandResponseHelper<ProgramGuideResponse::Type> responder(handler, request.path);
        mDelegate.HandleGetProgramGuide(responder, data.startTime, data.endTime, data.channelList, data.pageToken,
                                        data.recordingFlag, data.externalIDList, data.data);
        return ResponseCommandResult(responder.HasSentResponse(), request.path);
    }
    case RecordProgram::Id: {
        RecordProgram::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        return StatusCommandResult(
            mDelegate.HandleRecordProgram(data.programIdentifier, data.shouldRecordSeries, data.externalIDList, data.data));
    }
    case CancelRecordProgram::Id: {
        CancelRecordProgram::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        return StatusCommandResult(
            mDelegate.HandleCancelRecordProgram(data.programIdentifier, data.shouldRecordSeries, data.externalIDList, data.data));
    }
    default:
        return Status::UnsupportedCommand;
    }
}

CHIP_ERROR ChannelCluster::Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    using namespace Channel::Attributes;

    const BitFlags<Channel::Feature> features(mDelegate.GetFeatureMap(path.mEndpointId));

    const AttributeListBuilder::OptionalAttributeEntry optionalAttributes[] = {
        { features.Has(Channel::Feature::kChannelList), ChannelList::kMetadataEntry },
        { features.Has(Channel::Feature::kLineupInfo), Lineup::kMetadataEntry },
        { mOptionalAttributes.IsSet(CurrentChannel::Id), CurrentChannel::kMetadataEntry },
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span<const DataModel::AttributeEntry>(), Span(optionalAttributes));
}

CHIP_ERROR ChannelCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                            ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    using namespace Channel::Commands;

    static constexpr DataModel::AcceptedCommandEntry kMandatoryCommands[] = {
        ChangeChannelByNumber::kMetadataEntry,
        SkipChannel::kMetadataEntry,
    };

    const BitFlags<Channel::Feature> features(mDelegate.GetFeatureMap(path.mEndpointId));

    ReturnErrorOnFailure(builder.EnsureAppendCapacity(6));
    ReturnErrorOnFailure(builder.AppendElements(kMandatoryCommands));

    if (features.Has(Channel::Feature::kChannelList) || features.Has(Channel::Feature::kLineupInfo))
    {
        ReturnErrorOnFailure(builder.Append(ChangeChannel::kMetadataEntry));
    }
    if (features.Has(Channel::Feature::kElectronicGuide))
    {
        ReturnErrorOnFailure(builder.Append(GetProgramGuide::kMetadataEntry));
        if (features.Has(Channel::Feature::kRecordProgram))
        {
            ReturnErrorOnFailure(builder.Append(RecordProgram::kMetadataEntry));
            ReturnErrorOnFailure(builder.Append(CancelRecordProgram::kMetadataEntry));
        }
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR ChannelCluster::GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder)
{
    using namespace Channel::Commands;

    const BitFlags<Channel::Feature> features(mDelegate.GetFeatureMap(path.mEndpointId));

    ReturnErrorOnFailure(builder.EnsureAppendCapacity(2));
    if (features.Has(Channel::Feature::kChannelList) || features.Has(Channel::Feature::kLineupInfo))
    {
        ReturnErrorOnFailure(builder.Append(ChangeChannelResponse::Id));
    }
    if (features.Has(Channel::Feature::kElectronicGuide))
    {
        ReturnErrorOnFailure(builder.Append(ProgramGuideResponse::Id));
    }
    return CHIP_NO_ERROR;
}

} // namespace chip::app::Clusters
