/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
 *    All rights reserved.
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

#include <app/AttributeValueEncoder.h>
#include <app/CommandResponseHelper.h>
#include <clusters/MediaPlayback/Commands.h>
#include <clusters/MediaPlayback/Enums.h>
#include <clusters/MediaPlayback/Metadata.h>
#include <clusters/MediaPlayback/Structs.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/Optional.h>
#include <lib/support/Span.h>

namespace chip {
namespace app {
namespace Clusters {
namespace MediaPlayback {

using TrackStruct = chip::app::Clusters::MediaPlayback::Structs::TrackStruct::Type;

/** @brief
 *    Defines methods for implementing application-specific logic for the Media Playback Cluster.
 *
 * Each attribute read calls the matching `HandleGet*` method. The cluster does not report value changes.
 * `HandleGet*` methods that take an encoder must encode a value, or null for nullable attributes.
 * Command handlers must answer through `helper`; if they don't, the cluster returns `Failure`.
 * The track handlers return false to get an `InvalidInState` status.
 */
class Delegate
{
public:
    virtual PlaybackStateEnum HandleGetCurrentState()                                       = 0;
    virtual uint64_t HandleGetStartTime()                                                   = 0;
    virtual uint64_t HandleGetDuration()                                                    = 0;
    virtual CHIP_ERROR HandleGetSampledPosition(app::AttributeValueEncoder & aEncoder)      = 0;
    virtual float HandleGetPlaybackSpeed()                                                  = 0;
    virtual uint64_t HandleGetSeekRangeStart()                                              = 0;
    virtual uint64_t HandleGetSeekRangeEnd()                                                = 0;
    virtual CHIP_ERROR HandleGetActiveAudioTrack(app::AttributeValueEncoder & aEncoder)     = 0;
    virtual CHIP_ERROR HandleGetAvailableAudioTracks(app::AttributeValueEncoder & aEncoder) = 0;
    virtual CHIP_ERROR HandleGetActiveTextTrack(app::AttributeValueEncoder & aEncoder)      = 0;
    virtual CHIP_ERROR HandleGetAvailableTextTracks(app::AttributeValueEncoder & aEncoder)  = 0;
    virtual CHIP_ERROR HandleGetAvailableCommands(app::AttributeValueEncoder & aEncoder) { return aEncoder.EncodeEmptyList(); }
    virtual CHIP_ERROR HandleGetContentInfo(app::AttributeValueEncoder & aEncoder) { return aEncoder.EncodeNull(); }

    virtual void HandlePlay(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper)               = 0;
    virtual void HandlePause(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper)              = 0;
    virtual void HandleStop(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper)               = 0;
    virtual void HandleFastForward(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper,
                                   const chip::Optional<bool> & audioAdvanceUnmuted)                        = 0;
    virtual void HandlePrevious(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper)           = 0;
    virtual void HandleRewind(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper,
                              const chip::Optional<bool> & audioAdvanceUnmuted)                             = 0;
    virtual void HandleSkipBackward(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper,
                                    const uint64_t & deltaPositionMilliseconds)                             = 0;
    virtual void HandleSkipForward(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper,
                                   const uint64_t & deltaPositionMilliseconds)                              = 0;
    virtual void HandleSeek(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper,
                            const uint64_t & positionMilliseconds)                                          = 0;
    virtual void HandleNext(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper)               = 0;
    virtual void HandleStartOver(CommandResponseHelper<Commands::PlaybackResponse::Type> & helper)          = 0;
    virtual bool HandleActivateAudioTrack(const chip::CharSpan & trackId, const uint8_t & audioOutputIndex) = 0;
    virtual bool HandleActivateTextTrack(const chip::CharSpan & trackId)                                    = 0;
    virtual bool HandleDeactivateTextTrack()                                                                = 0;

    /// Returns the FeatureMap for `endpoint`. Do not read this cluster's FeatureMap through the data
    /// model here: that read calls this method again.
    virtual uint32_t GetFeatureMap(chip::EndpointId endpoint) = 0;

    /// Unused: ClusterRevision is always `MediaPlayback::kRevision`. Kept so existing overrides compile.
    virtual uint16_t GetClusterRevision(chip::EndpointId endpoint) { return static_cast<uint16_t>(kRevision); }

    virtual ~Delegate() = default;
};

} // namespace MediaPlayback
} // namespace Clusters
} // namespace app
} // namespace chip
