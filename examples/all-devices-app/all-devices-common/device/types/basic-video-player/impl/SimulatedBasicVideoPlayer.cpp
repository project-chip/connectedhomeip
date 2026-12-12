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
#include <device/types/basic-video-player/impl/SimulatedBasicVideoPlayer.h>

#include <lib/support/CodeUtils.h>
#include <lib/support/TypeTraits.h>
#include <lib/support/logging/CHIPLogging.h>

#include <optional>

namespace chip {
namespace app {

using Clusters::KeypadInput::CECKeyCodeEnum;
using Clusters::MediaPlayback::PlaybackStateEnum;
using Protocols::InteractionModel::Status;

SimulatedBasicVideoPlayer::SimulatedBasicVideoPlayer(const Context & context) :
    BasicVideoPlayer(context, Delegates{ .onOff = *this, .mediaPlayback = *this, .keypadInput = *this },
                     Config{ .onOffDefaults = { .onOff = true } })
{}

void SimulatedBasicVideoPlayer::OnOffStartup(bool on)
{
    ChipLogProgress(AppServer, "SimulatedBasicVideoPlayer: started %s", on ? "on" : "off");
    if (!on)
    {
        // Set directly: the cluster getters are not valid until registration completes.
        mPlaybackState = PlaybackStateEnum::kNotPlaying;
    }
}

void SimulatedBasicVideoPlayer::OnOnOffChanged(bool on)
{
    ChipLogProgress(AppServer, "SimulatedBasicVideoPlayer: turned %s", on ? "on" : "off");
    MediaPlaybackCluster().NotifyAttributeChanged(Clusters::MediaPlayback::Attributes::AvailableCommands::Id);
    if (!on)
    {
        SetPlaybackState(PlaybackStateEnum::kNotPlaying);
    }
}

CHIP_ERROR SimulatedBasicVideoPlayer::HandleGetAvailableCommands(AttributeValueEncoder & encoder)
{
    using namespace Clusters::MediaPlayback::Commands;

    VerifyOrReturnError(OnOffCluster().GetOnOff(), encoder.EncodeEmptyList());
    return encoder.EncodeList([](const auto & listEncoder) -> CHIP_ERROR {
        for (CommandId commandId : { Play::Id, Pause::Id, Stop::Id })
        {
            ReturnErrorOnFailure(listEncoder.Encode(commandId));
        }
        return CHIP_NO_ERROR;
    });
}

float SimulatedBasicVideoPlayer::HandleGetPlaybackSpeed()
{
    return mPlaybackState == PlaybackStateEnum::kPlaying ? 1.0f : 0.0f;
}

void SimulatedBasicVideoPlayer::HandlePlay(PlaybackResponseHelper & helper)
{
    RespondToPlaybackRequest(helper, PlaybackRequest::kPlay);
}

void SimulatedBasicVideoPlayer::HandlePause(PlaybackResponseHelper & helper)
{
    RespondToPlaybackRequest(helper, PlaybackRequest::kPause);
}

void SimulatedBasicVideoPlayer::HandleStop(PlaybackResponseHelper & helper)
{
    RespondToPlaybackRequest(helper, PlaybackRequest::kStop);
}

// The commands below are not enabled in the Media Playback cluster configuration of this device.

void SimulatedBasicVideoPlayer::HandleFastForward(PlaybackResponseHelper & helper, const Optional<bool> & audioAdvanceUnmuted)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandlePrevious(PlaybackResponseHelper & helper)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandleRewind(PlaybackResponseHelper & helper, const Optional<bool> & audioAdvanceUnmuted)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandleSkipBackward(PlaybackResponseHelper & helper, const uint64_t & deltaPositionMilliseconds)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandleSkipForward(PlaybackResponseHelper & helper, const uint64_t & deltaPositionMilliseconds)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandleSeek(PlaybackResponseHelper & helper, const uint64_t & positionMilliseconds)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandleNext(PlaybackResponseHelper & helper)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

void SimulatedBasicVideoPlayer::HandleStartOver(PlaybackResponseHelper & helper)
{
    LogErrorOnFailure(helper.Failure(Status::UnsupportedCommand));
}

Clusters::MediaPlayback::StatusEnum SimulatedBasicVideoPlayer::ApplyPlaybackRequest(PlaybackRequest request)
{
    using Clusters::MediaPlayback::StatusEnum;

    VerifyOrReturnValue(OnOffCluster().GetOnOff(), StatusEnum::kInvalidStateForCommand);

    switch (request)
    {
    case PlaybackRequest::kPlay:
        SetPlaybackState(PlaybackStateEnum::kPlaying);
        return StatusEnum::kSuccess;
    case PlaybackRequest::kPause:
        SetPlaybackState(PlaybackStateEnum::kPaused);
        return StatusEnum::kSuccess;
    case PlaybackRequest::kStop:
        SetPlaybackState(PlaybackStateEnum::kNotPlaying);
        return StatusEnum::kSuccess;
    }
    return StatusEnum::kInvalidStateForCommand;
}

void SimulatedBasicVideoPlayer::RespondToPlaybackRequest(PlaybackResponseHelper & helper, PlaybackRequest request)
{
    Clusters::MediaPlayback::Commands::PlaybackResponse::Type response;
    response.status = ApplyPlaybackRequest(request);
    LogErrorOnFailure(helper.Success(response));
}

void SimulatedBasicVideoPlayer::SetPlaybackState(PlaybackStateEnum state)
{
    VerifyOrReturn(mPlaybackState != state);
    mPlaybackState = state;
    ChipLogProgress(AppServer, "SimulatedBasicVideoPlayer: playback state set to %u", to_underlying(state));
    MediaPlaybackCluster().NotifyAttributeChanged(Clusters::MediaPlayback::Attributes::CurrentState::Id);
}

Clusters::KeypadInput::StatusEnum SimulatedBasicVideoPlayer::HandleKey(CECKeyCodeEnum keyCode)
{
    using Clusters::KeypadInput::StatusEnum;

    std::optional<PlaybackRequest> playbackRequest;
    switch (keyCode)
    {
    case CECKeyCodeEnum::kPlay:
        playbackRequest = PlaybackRequest::kPlay;
        break;
    case CECKeyCodeEnum::kPause:
        playbackRequest = PlaybackRequest::kPause;
        break;
    case CECKeyCodeEnum::kStop:
        playbackRequest = PlaybackRequest::kStop;
        break;
    case CECKeyCodeEnum::kSelect:
    case CECKeyCodeEnum::kUp:
    case CECKeyCodeEnum::kDown:
    case CECKeyCodeEnum::kLeft:
    case CECKeyCodeEnum::kRight:
    case CECKeyCodeEnum::kRootMenu:
    case CECKeyCodeEnum::kSetupMenu:
    case CECKeyCodeEnum::kContentsMenu:
    case CECKeyCodeEnum::kExit:
    case CECKeyCodeEnum::kNumber0OrNumber10:
    case CECKeyCodeEnum::kNumbers1:
    case CECKeyCodeEnum::kNumbers2:
    case CECKeyCodeEnum::kNumbers3:
    case CECKeyCodeEnum::kNumbers4:
    case CECKeyCodeEnum::kNumbers5:
    case CECKeyCodeEnum::kNumbers6:
    case CECKeyCodeEnum::kNumbers7:
    case CECKeyCodeEnum::kNumbers8:
    case CECKeyCodeEnum::kNumbers9:
    case CECKeyCodeEnum::kBackward:
        break;
    default:
        return StatusEnum::kUnsupportedKey;
    }

    VerifyOrReturnValue(OnOffCluster().GetOnOff(), StatusEnum::kInvalidKeyInCurrentState);
    if (playbackRequest.has_value())
    {
        VerifyOrReturnValue(ApplyPlaybackRequest(*playbackRequest) == Clusters::MediaPlayback::StatusEnum::kSuccess,
                            StatusEnum::kInvalidKeyInCurrentState);
    }

    ChipLogProgress(AppServer, "SimulatedBasicVideoPlayer: key 0x%02X pressed", to_underlying(keyCode));
    return StatusEnum::kSuccess;
}

void SimulatedBasicVideoPlayer::HandleSendKey(
    CommandResponseHelper<Clusters::KeypadInput::Commands::SendKeyResponse::Type> & helper, const CECKeyCodeEnum & keyCode)
{
    Clusters::KeypadInput::Commands::SendKeyResponse::Type response;
    response.status = HandleKey(keyCode);
    LogErrorOnFailure(helper.Success(response));
}

uint32_t SimulatedBasicVideoPlayer::GetKeypadInputFeatureMap(EndpointId endpoint)
{
    using Clusters::KeypadInput::Feature;
    return to_underlying(Feature::kNavigationKeyCodes) | to_underlying(Feature::kLocationKeys) |
        to_underlying(Feature::kNumberKeys);
}

} // namespace app
} // namespace chip
