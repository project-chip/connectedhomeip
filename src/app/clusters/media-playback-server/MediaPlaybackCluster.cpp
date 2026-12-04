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

#include <app/clusters/media-playback-server/MediaPlaybackCluster.h>

#include <app/CommandResponseHelper.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/MediaPlayback/Attributes.h>
#include <clusters/MediaPlayback/Commands.h>
#include <clusters/MediaPlayback/Ids.h>
#include <clusters/MediaPlayback/Metadata.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app::Clusters {

using namespace MediaPlayback;
using Protocols::InteractionModel::Status;

namespace {

using PlaybackResponder = CommandResponseHelper<Commands::PlaybackResponse::Type>;

std::optional<DataModel::ActionReturnStatus> PlaybackCommandResult(const PlaybackResponder & responder,
                                                                   const ConcreteCommandPath & path)
{
    if (responder.HasSentResponse())
    {
        return std::nullopt;
    }
    ChipLogError(Zcl, "MediaPlayback: command " ChipLogFormatMEI " on endpoint %u was not answered by the delegate",
                 ChipLogValueMEI(path.mCommandId), static_cast<unsigned>(path.mEndpointId));
    return Status::Failure;
}

DataModel::ActionReturnStatus TrackCommandResult(bool accepted)
{
    return accepted ? Status::Success : Status::InvalidInState;
}

} // namespace

MediaPlaybackCluster::MediaPlaybackCluster(EndpointId endpointId, MediaPlayback::Delegate & delegate,
                                           OptionalAttributeSet optionalAttributes, OptionalCommandSet optionalCommands) :
    DefaultServerCluster({ endpointId, MediaPlayback::Id }),
    mDelegate(delegate), mOptionalAttributes(optionalAttributes), mOptionalCommands(optionalCommands)
{}

DataModel::ActionReturnStatus MediaPlaybackCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                  AttributeValueEncoder & encoder)
{
    using namespace MediaPlayback::Attributes;

    switch (request.path.mAttributeId)
    {
    case ClusterRevision::Id:
        return encoder.Encode(MediaPlayback::kRevision);
    case FeatureMap::Id:
        return encoder.Encode(mDelegate.GetFeatureMap(mPath.mEndpointId));
    case CurrentState::Id:
        return encoder.Encode(mDelegate.HandleGetCurrentState());
    case StartTime::Id:
        return encoder.Encode(mDelegate.HandleGetStartTime());
    case Duration::Id:
        return encoder.Encode(mDelegate.HandleGetDuration());
    case SampledPosition::Id:
        return mDelegate.HandleGetSampledPosition(encoder);
    case PlaybackSpeed::Id:
        return encoder.Encode(mDelegate.HandleGetPlaybackSpeed());
    case SeekRangeEnd::Id:
        return encoder.Encode(mDelegate.HandleGetSeekRangeEnd());
    case SeekRangeStart::Id:
        return encoder.Encode(mDelegate.HandleGetSeekRangeStart());
    case ActiveAudioTrack::Id:
        return mDelegate.HandleGetActiveAudioTrack(encoder);
    case AvailableAudioTracks::Id:
        return mDelegate.HandleGetAvailableAudioTracks(encoder);
    case ActiveTextTrack::Id:
        return mDelegate.HandleGetActiveTextTrack(encoder);
    case AvailableTextTracks::Id:
        return mDelegate.HandleGetAvailableTextTracks(encoder);
    case AvailableCommands::Id:
        return mDelegate.HandleGetAvailableCommands(encoder);
    case ContentInfo::Id:
        return mDelegate.HandleGetContentInfo(encoder);
    default:
        return Status::UnsupportedAttribute;
    }
}

std::optional<DataModel::ActionReturnStatus> MediaPlaybackCluster::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                                 TLV::TLVReader & input_arguments,
                                                                                 CommandHandler * handler)
{
    using namespace MediaPlayback::Commands;

    PlaybackResponder responder(handler, request.path);

    switch (request.path.mCommandId)
    {
    case Play::Id:
        mDelegate.HandlePlay(responder);
        return PlaybackCommandResult(responder, request.path);
    case Pause::Id:
        mDelegate.HandlePause(responder);
        return PlaybackCommandResult(responder, request.path);
    case Stop::Id:
        mDelegate.HandleStop(responder);
        return PlaybackCommandResult(responder, request.path);
    case StartOver::Id:
        mDelegate.HandleStartOver(responder);
        return PlaybackCommandResult(responder, request.path);
    case Previous::Id:
        mDelegate.HandlePrevious(responder);
        return PlaybackCommandResult(responder, request.path);
    case Next::Id:
        mDelegate.HandleNext(responder);
        return PlaybackCommandResult(responder, request.path);
    case Rewind::Id: {
        Rewind::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        mDelegate.HandleRewind(responder, data.audioAdvanceUnmuted);
        return PlaybackCommandResult(responder, request.path);
    }
    case FastForward::Id: {
        FastForward::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        mDelegate.HandleFastForward(responder, data.audioAdvanceUnmuted);
        return PlaybackCommandResult(responder, request.path);
    }
    case SkipForward::Id: {
        SkipForward::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        mDelegate.HandleSkipForward(responder, data.deltaPositionMilliseconds);
        return PlaybackCommandResult(responder, request.path);
    }
    case SkipBackward::Id: {
        SkipBackward::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        mDelegate.HandleSkipBackward(responder, data.deltaPositionMilliseconds);
        return PlaybackCommandResult(responder, request.path);
    }
    case Seek::Id: {
        Seek::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        mDelegate.HandleSeek(responder, data.position);
        return PlaybackCommandResult(responder, request.path);
    }
    case ActivateAudioTrack::Id: {
        ActivateAudioTrack::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        return TrackCommandResult(mDelegate.HandleActivateAudioTrack(data.trackID, data.audioOutputIndex));
    }
    case ActivateTextTrack::Id: {
        ActivateTextTrack::DecodableType data;
        ReturnErrorOnFailure(DataModel::Decode(input_arguments, data));
        return TrackCommandResult(mDelegate.HandleActivateTextTrack(data.trackID));
    }
    case DeactivateTextTrack::Id:
        return TrackCommandResult(mDelegate.HandleDeactivateTextTrack());
    default:
        return Status::UnsupportedCommand;
    }
}

CHIP_ERROR MediaPlaybackCluster::Attributes(const ConcreteClusterPath & path,
                                            ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    using namespace MediaPlayback::Attributes;

    static constexpr DataModel::AttributeEntry kMandatoryAttributes[] = { CurrentState::kMetadataEntry };
    static constexpr DataModel::AttributeEntry kOptionalAttributes[]  = {
        StartTime::kMetadataEntry,         Duration::kMetadataEntry,
        SampledPosition::kMetadataEntry,   PlaybackSpeed::kMetadataEntry,
        SeekRangeEnd::kMetadataEntry,      SeekRangeStart::kMetadataEntry,
        ActiveAudioTrack::kMetadataEntry,  AvailableAudioTracks::kMetadataEntry,
        ActiveTextTrack::kMetadataEntry,   AvailableTextTracks::kMetadataEntry,
        AvailableCommands::kMetadataEntry, ContentInfo::kMetadataEntry,
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(kMandatoryAttributes), Span(kOptionalAttributes), mOptionalAttributes);
}

CHIP_ERROR MediaPlaybackCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                                  ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    using namespace MediaPlayback::Commands;

    static constexpr DataModel::AcceptedCommandEntry kMandatoryCommands[] = {
        Play::kMetadataEntry,
        Pause::kMetadataEntry,
        Stop::kMetadataEntry,
    };
    static constexpr DataModel::AcceptedCommandEntry kOptionalCommands[] = {
        StartOver::kMetadataEntry,
        Previous::kMetadataEntry,
        Next::kMetadataEntry,
        Rewind::kMetadataEntry,
        FastForward::kMetadataEntry,
        SkipForward::kMetadataEntry,
        SkipBackward::kMetadataEntry,
        Seek::kMetadataEntry,
        ActivateAudioTrack::kMetadataEntry,
        ActivateTextTrack::kMetadataEntry,
        DeactivateTextTrack::kMetadataEntry,
    };

    ReturnErrorOnFailure(builder.EnsureAppendCapacity(std::size(kMandatoryCommands) + std::size(kOptionalCommands)));
    ReturnErrorOnFailure(builder.AppendElements(kMandatoryCommands));
    for (const auto & entry : kOptionalCommands)
    {
        if (mOptionalCommands.IsSet(entry.commandId))
        {
            ReturnErrorOnFailure(builder.Append(entry));
        }
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR MediaPlaybackCluster::GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder)
{
    static constexpr CommandId kCommands[] = { Commands::PlaybackResponse::Id };
    return builder.ReferenceExisting(Span(kCommands));
}

} // namespace chip::app::Clusters
