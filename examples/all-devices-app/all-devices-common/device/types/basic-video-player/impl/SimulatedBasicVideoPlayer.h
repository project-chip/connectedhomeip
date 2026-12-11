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
#pragma once

#include <app/clusters/media-file-management-server/MediaFileManagementCluster.h>
#include <device/types/basic-video-player/BasicVideoPlayer.h>

namespace chip {
namespace app {

namespace BasicVideoPlayerInternal {

/// MediaPlayback::Delegate and KeypadInput::Delegate both declare GetFeatureMap(EndpointId), so a
/// class that inherits both directly cannot return a different FeatureMap for each cluster. The
/// adapters below forward GetFeatureMap to a method with a cluster-specific name.

class MediaPlaybackDelegateAdapter : public Clusters::MediaPlayback::Delegate
{
public:
    uint32_t GetFeatureMap(EndpointId endpoint) final { return GetMediaPlaybackFeatureMap(endpoint); }

protected:
    virtual uint32_t GetMediaPlaybackFeatureMap(EndpointId endpoint) = 0;
};

class KeypadInputDelegateAdapter : public Clusters::KeypadInput::Delegate
{
public:
    uint32_t GetFeatureMap(EndpointId endpoint) final { return GetKeypadInputFeatureMap(endpoint); }

protected:
    virtual uint32_t GetKeypadInputFeatureMap(EndpointId endpoint) = 0;
};

} // namespace BasicVideoPlayerInternal

/// Basic Video Player that keeps the playback state in memory and logs the keys it receives.
///
/// CurrentState transitions. A blank cell means the state does not change.
///
///   CurrentState | Play    | Pause  | Stop       | OnOff set to false
///   -------------+---------+--------+------------+-------------------
///   NotPlaying   | Playing | Paused |            |
///   Playing      |         | Paused | NotPlaying | NotPlaying
///   Paused       | Playing |        | NotPlaying | NotPlaying
///
/// The Play, Pause and Stop keys of the Keypad Input cluster follow the same table.
/// Play, Pause and Stop are rejected with InvalidStateForCommand while OnOff is false, and
/// AvailableCommands is empty during that time. ContentInfo is always null: the device has
/// no description of the content it plays.
///
/// The device also has the optional Media File Management cluster without the MediaSharing
/// feature. AddFile stores only the file description: the file content is not fetched from the
/// client. The stored files are kept in memory and are lost when the device restarts.
class SimulatedBasicVideoPlayer : private Clusters::OnOffDelegate,
                                  private BasicVideoPlayerInternal::MediaPlaybackDelegateAdapter,
                                  private BasicVideoPlayerInternal::KeypadInputDelegateAdapter,
                                  private Clusters::MediaFileManagement::Delegate,
                                  public BasicVideoPlayer
{
public:
    static constexpr size_t kMaxStoredFiles      = 4;
    static constexpr uint64_t kTotalStorageBytes = 64 * 1024 * 1024;
    static constexpr size_t kMaxFileNameLength   = 128;
    static constexpr size_t kMaxMimeTypeLength   = 256;
    static constexpr size_t kMaxImageUriLength   = 256;

    explicit SimulatedBasicVideoPlayer(const Context & context);
    ~SimulatedBasicVideoPlayer() override = default;

    /// Valid only while the device is registered.
    Clusters::MediaFileManagementCluster & MediaFileManagementCluster();

protected:
    CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider) override;
    void UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider) override;

private:
    enum class PlaybackRequest : uint8_t
    {
        kPlay,
        kPause,
        kStop,
    };

    struct StoredFile
    {
        uint64_t fileId    = 0;
        uint64_t sizeBytes = 0;
        char name[kMaxFileNameLength];
        char mimeType[kMaxMimeTypeLength];
        char imageUri[kMaxImageUriLength];
        size_t nameLength     = 0;
        size_t mimeTypeLength = 0;
        size_t imageUriLength = 0;
    };

    using PlaybackResponseHelper = CommandResponseHelper<Clusters::MediaPlayback::Commands::PlaybackResponse::Type>;

    // OnOffDelegate
    void OnOffStartup(bool on) override;
    void OnOnOffChanged(bool on) override;

    // MediaPlayback::Delegate, through MediaPlaybackDelegateAdapter
    Clusters::MediaPlayback::PlaybackStateEnum HandleGetCurrentState() override { return mPlaybackState; }
    uint64_t HandleGetStartTime() override { return 0; }
    uint64_t HandleGetDuration() override { return 0; }
    CHIP_ERROR HandleGetSampledPosition(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    float HandleGetPlaybackSpeed() override;
    uint64_t HandleGetSeekRangeStart() override { return 0; }
    uint64_t HandleGetSeekRangeEnd() override { return 0; }
    CHIP_ERROR HandleGetActiveAudioTrack(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetAvailableAudioTracks(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetActiveTextTrack(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetAvailableTextTracks(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetAvailableCommands(AttributeValueEncoder & encoder) override;

    void HandlePlay(PlaybackResponseHelper & helper) override;
    void HandlePause(PlaybackResponseHelper & helper) override;
    void HandleStop(PlaybackResponseHelper & helper) override;
    void HandleFastForward(PlaybackResponseHelper & helper, const Optional<bool> & audioAdvanceUnmuted) override;
    void HandlePrevious(PlaybackResponseHelper & helper) override;
    void HandleRewind(PlaybackResponseHelper & helper, const Optional<bool> & audioAdvanceUnmuted) override;
    void HandleSkipBackward(PlaybackResponseHelper & helper, const uint64_t & deltaPositionMilliseconds) override;
    void HandleSkipForward(PlaybackResponseHelper & helper, const uint64_t & deltaPositionMilliseconds) override;
    void HandleSeek(PlaybackResponseHelper & helper, const uint64_t & positionMilliseconds) override;
    void HandleNext(PlaybackResponseHelper & helper) override;
    void HandleStartOver(PlaybackResponseHelper & helper) override;
    bool HandleActivateAudioTrack(const CharSpan & trackId, const uint8_t & audioOutputIndex) override { return false; }
    bool HandleActivateTextTrack(const CharSpan & trackId) override { return false; }
    bool HandleDeactivateTextTrack() override { return false; }
    uint32_t GetMediaPlaybackFeatureMap(EndpointId endpoint) override { return 0; }

    // KeypadInput::Delegate, through KeypadInputDelegateAdapter
    void HandleSendKey(CommandResponseHelper<Clusters::KeypadInput::Commands::SendKeyResponse::Type> & helper,
                       const Clusters::KeypadInput::CECKeyCodeEnum & keyCode) override;
    uint32_t GetKeypadInputFeatureMap(EndpointId endpoint) override;

    // MediaFileManagement::Delegate
    uint64_t GetTotalStorage() override { return kTotalStorageBytes; }
    uint64_t GetAvailableStorage() override;
    CHIP_ERROR GetFileAtIndex(size_t index, Clusters::MediaFileManagement::Structs::FileDescriptionStruct::Type & file) override;
    CHIP_ERROR GetSupportedMimeTypeAtIndex(size_t index, MutableCharSpan & mimeType) override;
    Protocols::InteractionModel::Status
    HandleAddFile(ScopedNodeId peer, const CharSpan & name, uint64_t size, const CharSpan & mimeType, const CharSpan & imageUri,
                  Clusters::MediaFileManagement::Commands::AddFileResponse::Type & response) override;
    Protocols::InteractionModel::Status HandleDeleteFile(uint64_t fileID) override;
    Protocols::InteractionModel::Status
    HandleRequestSharedFiles(ScopedNodeId peer, const CharSpan & clientName, uint16_t requestID,
                             const Optional<DataModel::DecodableList<CharSpan>> & supportedMimeTypes) override;
    Protocols::InteractionModel::Status
    HandleGetSharedFile(ScopedNodeId peer, uint16_t responseID,
                        Clusters::MediaFileManagement::Commands::GetSharedFileResponse::Type & response) override;
    Protocols::InteractionModel::Status HandleOfferFile(ScopedNodeId peer, const CharSpan & clientName, const CharSpan & name,
                                                        uint64_t size, const CharSpan & mimeType,
                                                        const CharSpan & imageUri) override;

    Clusters::MediaPlayback::StatusEnum ApplyPlaybackRequest(PlaybackRequest request);
    void RespondToPlaybackRequest(PlaybackResponseHelper & helper, PlaybackRequest request);
    void SetPlaybackState(Clusters::MediaPlayback::PlaybackStateEnum state);
    Clusters::KeypadInput::StatusEnum HandleKey(Clusters::KeypadInput::CECKeyCodeEnum keyCode);

    Clusters::MediaPlayback::PlaybackStateEnum mPlaybackState = Clusters::MediaPlayback::PlaybackStateEnum::kNotPlaying;

    LazyRegisteredServerCluster<Clusters::MediaFileManagementCluster> mMediaFileManagementCluster;
    /// The first mStoredFileCount entries are in use, in the order the files were added.
    StoredFile mStoredFiles[kMaxStoredFiles];
    size_t mStoredFileCount = 0;
    uint64_t mNextFileId    = 1;
};

} // namespace app
} // namespace chip
