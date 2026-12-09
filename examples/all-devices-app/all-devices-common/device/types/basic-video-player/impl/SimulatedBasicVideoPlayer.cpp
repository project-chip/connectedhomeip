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

#include <algorithm>
#include <optional>

namespace chip {
namespace app {

using Clusters::KeypadInput::CECKeyCodeEnum;
using Clusters::MediaFileManagement::FileStatusEnum;
using Clusters::MediaPlayback::PlaybackStateEnum;
using Protocols::InteractionModel::Status;

namespace {

constexpr CharSpan kSupportedMimeTypes[] = { "video/mp4"_span, "image/jpeg"_span, "audio/mpeg"_span };

} // namespace

SimulatedBasicVideoPlayer::SimulatedBasicVideoPlayer(const Context & context) :
    BasicVideoPlayer(context, Delegates{ .onOff = *this, .mediaPlayback = *this, .keypadInput = mKeypadInputDelegate },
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

Clusters::MediaFileManagementCluster & SimulatedBasicVideoPlayer::MediaFileManagementCluster()
{
    VerifyOrDie(mMediaFileManagementCluster.IsConstructed());
    return mMediaFileManagementCluster.Cluster();
}

CHIP_ERROR SimulatedBasicVideoPlayer::RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider)
{
    Clusters::MediaFileManagement::Delegate & delegate = *this;
    mMediaFileManagementCluster.Create(endpoint, delegate, BitFlags<Clusters::MediaFileManagement::Feature>());
    return provider.AddCluster(mMediaFileManagementCluster.Registration());
}

void SimulatedBasicVideoPlayer::UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider)
{
    if (mMediaFileManagementCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mMediaFileManagementCluster.Cluster()));
        mMediaFileManagementCluster.Destroy();
    }
}

uint64_t SimulatedBasicVideoPlayer::GetAvailableStorage()
{
    uint64_t usedBytes = 0;
    for (size_t i = 0; i < mStoredFileCount; i++)
    {
        usedBytes += mStoredFiles[i].sizeBytes;
    }
    return kTotalStorageBytes - std::min(usedBytes, kTotalStorageBytes);
}

CHIP_ERROR SimulatedBasicVideoPlayer::GetFileAtIndex(size_t index,
                                                     Clusters::MediaFileManagement::Structs::FileDescriptionStruct::Type & file)
{
    VerifyOrReturnError(index < mStoredFileCount, CHIP_ERROR_PROVIDER_LIST_EXHAUSTED);
    const StoredFile & stored = mStoredFiles[index];
    file.fileID               = stored.fileId;
    file.name                 = CharSpan(stored.name, stored.nameLength);
    file.size                 = stored.sizeBytes;
    file.mimeType             = CharSpan(stored.mimeType, stored.mimeTypeLength);
    file.imageURI             = CharSpan(stored.imageUri, stored.imageUriLength);
    return CHIP_NO_ERROR;
}

CHIP_ERROR SimulatedBasicVideoPlayer::GetSupportedMimeTypeAtIndex(size_t index, MutableCharSpan & mimeType)
{
    VerifyOrReturnError(index < std::size(kSupportedMimeTypes), CHIP_ERROR_PROVIDER_LIST_EXHAUSTED);
    return CopyCharSpanToMutableCharSpan(kSupportedMimeTypes[index], mimeType);
}

Status SimulatedBasicVideoPlayer::HandleAddFile(ScopedNodeId peer, const CharSpan & name, uint64_t size, const CharSpan & mimeType,
                                                const CharSpan & imageUri,
                                                Clusters::MediaFileManagement::Commands::AddFileResponse::Type & response)
{
    VerifyOrReturnValue(name.size() <= kMaxFileNameLength && mimeType.size() <= kMaxMimeTypeLength &&
                            imageUri.size() <= kMaxImageUriLength,
                        Status::ConstraintError);

    if (name.empty() || size == 0)
    {
        response.status = FileStatusEnum::kInvalidRequest;
        return Status::Success;
    }

    const bool mimeTypeSupported = std::any_of(std::begin(kSupportedMimeTypes), std::end(kSupportedMimeTypes),
                                               [&](CharSpan supported) { return supported.data_equal(mimeType); });
    if (!mimeTypeSupported)
    {
        response.status = FileStatusEnum::kUnsupportedMimeType;
        return Status::Success;
    }

    if (mStoredFileCount >= kMaxStoredFiles || size > GetAvailableStorage())
    {
        response.status = FileStatusEnum::kInsufficientStorage;
        return Status::Success;
    }

    StoredFile & stored = mStoredFiles[mStoredFileCount];
    stored.fileId       = mNextFileId++;
    stored.sizeBytes    = size;
    std::copy(name.begin(), name.end(), stored.name);
    stored.nameLength = name.size();
    std::copy(mimeType.begin(), mimeType.end(), stored.mimeType);
    stored.mimeTypeLength = mimeType.size();
    std::copy(imageUri.begin(), imageUri.end(), stored.imageUri);
    stored.imageUriLength = imageUri.size();
    mStoredFileCount++;

    ChipLogProgress(AppServer, "SimulatedBasicVideoPlayer: added file 0x" ChipLogFormatX64, ChipLogValueX64(stored.fileId));
    MediaFileManagementCluster().MarkStoredFilesDirty();

    response.status = FileStatusEnum::kSuccess;
    response.fileID.SetNonNull(stored.fileId);
    return Status::Success;
}

Status SimulatedBasicVideoPlayer::HandleDeleteFile(uint64_t fileID)
{
    StoredFile * end   = mStoredFiles + mStoredFileCount;
    StoredFile * found = std::find_if(mStoredFiles, end, [&](const StoredFile & stored) { return stored.fileId == fileID; });
    VerifyOrReturnValue(found != end, Status::NotFound);

    std::move(found + 1, end, found);
    mStoredFileCount--;

    ChipLogProgress(AppServer, "SimulatedBasicVideoPlayer: deleted file 0x" ChipLogFormatX64, ChipLogValueX64(fileID));
    MediaFileManagementCluster().MarkStoredFilesDirty();
    return Status::Success;
}

// The commands below need the MediaSharing feature, which this device does not enable.

Status SimulatedBasicVideoPlayer::HandleRequestSharedFiles(ScopedNodeId peer, const CharSpan & clientName, uint16_t requestID,
                                                           const Optional<DataModel::DecodableList<CharSpan>> & supportedMimeTypes)
{
    return Status::UnsupportedCommand;
}

Status
SimulatedBasicVideoPlayer::HandleGetSharedFile(ScopedNodeId peer, uint16_t responseID,
                                               Clusters::MediaFileManagement::Commands::GetSharedFileResponse::Type & response)
{
    return Status::UnsupportedCommand;
}

Status SimulatedBasicVideoPlayer::HandleOfferFile(ScopedNodeId peer, const CharSpan & clientName, const CharSpan & name,
                                                  uint64_t size, const CharSpan & mimeType, const CharSpan & imageUri)
{
    return Status::UnsupportedCommand;
}

void SimulatedBasicVideoPlayer::KeypadInputDelegate::HandleSendKey(
    CommandResponseHelper<Clusters::KeypadInput::Commands::SendKeyResponse::Type> & helper, const CECKeyCodeEnum & keyCode)
{
    Clusters::KeypadInput::Commands::SendKeyResponse::Type response;
    response.status = mPlayer.HandleKey(keyCode);
    LogErrorOnFailure(helper.Success(response));
}

uint32_t SimulatedBasicVideoPlayer::KeypadInputDelegate::GetFeatureMap(EndpointId endpoint)
{
    using Clusters::KeypadInput::Feature;
    return to_underlying(Feature::kNavigationKeyCodes) | to_underlying(Feature::kLocationKeys) |
        to_underlying(Feature::kNumberKeys);
}

} // namespace app
} // namespace chip
