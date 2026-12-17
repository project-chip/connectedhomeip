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

#include <app/clusters/media-playback-server/media-playback-delegate.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/OptionalAttributeSet.h>
#include <clusters/MediaPlayback/AttributeIds.h>
#include <clusters/MediaPlayback/CommandIds.h>

namespace chip::app::Clusters {

/// Media Playback cluster server. Attribute reads and commands are passed to the delegate.
///
/// CurrentState, Play, Pause and Stop are always present. Everything else, including the provisional
/// AvailableCommands and ContentInfo attributes, is present only if enabled in the constructor.
class MediaPlaybackCluster : public DefaultServerCluster
{
public:
    using OptionalAttributeSet = app::OptionalAttributeSet<
        MediaPlayback::Attributes::StartTime::Id, MediaPlayback::Attributes::Duration::Id,
        MediaPlayback::Attributes::SampledPosition::Id, MediaPlayback::Attributes::PlaybackSpeed::Id,
        MediaPlayback::Attributes::SeekRangeEnd::Id, MediaPlayback::Attributes::SeekRangeStart::Id,
        MediaPlayback::Attributes::ActiveAudioTrack::Id, MediaPlayback::Attributes::AvailableAudioTracks::Id,
        MediaPlayback::Attributes::ActiveTextTrack::Id, MediaPlayback::Attributes::AvailableTextTracks::Id,
        MediaPlayback::Attributes::AvailableCommands::Id, MediaPlayback::Attributes::ContentInfo::Id>;

    using OptionalCommandSet =
        app::OptionalAttributeSet<MediaPlayback::Commands::StartOver::Id, MediaPlayback::Commands::Previous::Id,
                                  MediaPlayback::Commands::Next::Id, MediaPlayback::Commands::Rewind::Id,
                                  MediaPlayback::Commands::FastForward::Id, MediaPlayback::Commands::SkipForward::Id,
                                  MediaPlayback::Commands::SkipBackward::Id, MediaPlayback::Commands::Seek::Id,
                                  MediaPlayback::Commands::ActivateAudioTrack::Id, MediaPlayback::Commands::ActivateTextTrack::Id,
                                  MediaPlayback::Commands::DeactivateTextTrack::Id>;

    struct Config
    {
        OptionalAttributeSet optionalAttributes;
        OptionalCommandSet optionalCommands;
    };

    /// The delegate must outlive this cluster instance.
    MediaPlaybackCluster(EndpointId endpointId, MediaPlayback::Delegate & delegate, const Config & config = {});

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
    MediaPlayback::Delegate & mDelegate;
    const OptionalAttributeSet mOptionalAttributes;
    const OptionalCommandSet mOptionalCommands;
};

} // namespace chip::app::Clusters
