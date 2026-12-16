/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#include "camera-device-interface.h"
#include "pushav-clip-recorder.h"
#include "transport.h"
#include "uploader/pushav-uploader.h"
#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/cluster-enums.h>
#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/AttributeAccessInterface.h>
#include <app/CommandHandlerInterface.h>
#include <app/clusters/push-av-stream-transport-server/PushAVStreamTransportCluster.h>
#include <app/clusters/push-av-stream-transport-server/constants.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <protocols/interaction_model/StatusCode.h>
#include <thread>
#include <vector>

namespace chip {
namespace app {
namespace Clusters {
namespace PushAvStreamTransport {
class PushAvStreamTransportManager;
} // namespace PushAvStreamTransport
} // namespace Clusters
} // namespace app
} // namespace chip

static constexpr int kInvalidZoneId             = -1; // Invalid zone id value for trigger detection
static constexpr int kDefaultSensitivity        = 5;  // Default motion sensitivity level
static constexpr int kMaxSessionDurationMinutes = 5;  // Maximum session duration in minutes

class PushAVTransport : public Transport
{
public:
    // endpointId is the endpoint of the Push AV Stream Transport cluster the transport belongs to.
    PushAVTransport(const chip::app::Clusters::PushAvStreamTransport::TransportOptionsStruct & transportOptions,
                    chip::EndpointId endpointId, const uint16_t connectionID, AudioStreamStruct & audioStreamParams,
                    VideoStreamStruct & videoStreamParams);

    ~PushAVTransport() override;

    // Send video data for a given stream ID
    void SendVideo(const chip::ByteSpan & data, int64_t timestampMs, uint16_t videoStreamID) override;

    // Send audio data for a given stream ID
    void SendAudio(const chip::ByteSpan & data, int64_t timestampMs, uint16_t audioStreamID) override;

    // Send synchronized audio/video data for given audio and video stream IDs
    void SendAudioVideo(const chip::ByteSpan & data, uint16_t videoStreamID, uint16_t audioStreamID) override;

    // Indicates that the transport is ready to send video data
    bool CanSendVideo() override;

    // Indicates that the transport is ready to send audio data
    bool CanSendAudio() override;

    // Update send flags based on current streaming state
    void UpdateSendFlags();

    // Indicates whether the transport is streaming or not
    bool IsStreaming() const;

    bool GetBusyStatus();

    uint16_t GetPreRollLength();

    // Set Transport status
    void SetTransportStatus(chip::app::Clusters::PushAvStreamTransport::TransportStatusEnum status);

    /**
     * While paused for privacy, the transport delivers no media and starts no recording, whatever its TransportStatus.
     * Pausing ends the clip being recorded, which generates PushTransportEnd. Resuming restarts a continuous recording if the
     * transport is Active; other trigger types wait for their next trigger. TransportStatus does not change.
     */
    void SetPausedForPrivacy(bool paused);
    bool IsPausedForPrivacy() const { return mPausedForPrivacy; }

    void TriggerTransport(chip::app::Clusters::PushAvStreamTransport::TriggerActivationReasonEnum activationReason,
                          const std::vector<int> & zoneIds = { kInvalidZoneId }, int sensitivity = kDefaultSensitivity);
    // Get Transport status
    bool GetTransportStatus()
    {
        return (mTransportStatus.load() == chip::app::Clusters::PushAvStreamTransport::TransportStatusEnum::kInactive);
    } // 0:Active 1:Inactive

    CHIP_ERROR
    ConfigureRecorderSettings(const chip::app::Clusters::PushAvStreamTransport::TransportOptionsStruct & transportOptions,
                              AudioStreamStruct & audioStreamParams, VideoStreamStruct & videoStreamParams);

    CHIP_ERROR ModifyPushTransport(const chip::app::Clusters::PushAvStreamTransport::TransportOptionsStorage & transportOptions);

    bool
    HandleTriggerDetected(bool isManualTrigger,
                          chip::Optional<chip::app::Clusters::PushAvStreamTransport::TriggerActivationReasonEnum> activationReason);

    void InitializeRecorder();

    void readFromFile(char * filename, uint8_t ** videoBuffer, size_t * videoBufferBytes);

    void SetTLSCertPath(std::string rootCert, std::string devCert, std::string devKey);

    void SetTLSCert(std::vector<uint8_t> bufferRootCert, std::vector<uint8_t> bufferClientCert,
                    std::vector<uint8_t> bufferClientCertKey, std::vector<std::vector<uint8_t>> bufferIntermediateCerts);

    void SetZoneSensitivityList(std::vector<std::pair<chip::app::DataModel::Nullable<uint16_t>, uint8_t>> zoneSensitivityList)
    {
        mZoneSensitivityList = zoneSensitivityList;
    }

    void SetCurrentlyUsedBandwidthbps(uint32_t currentlyUsedBandwidthbps)
    {
        mCurrentlyUsedBandwidthbps = currentlyUsedBandwidthbps;
    }

    uint32_t GetCurrentlyUsedBandwidthbps() const { return mCurrentlyUsedBandwidthbps; }

    // Set the cluster server reference for event notifications
    void SetPushAvStreamTransportServer(chip::app::Clusters::PushAvStreamTransportServer * server);

    void ConfigureRecorderTimeSetting(
        const chip::app::Clusters::PushAvStreamTransport::Structs::TransportMotionTriggerTimeControlStruct::DecodableType &
            timeControl);

    void SetFabricIndex(chip::FabricIndex accessingFabricIndex) { mFabricIndex = accessingFabricIndex; }

    // Set the manager reference for coordination
    void SetTransportManager(chip::app::Clusters::PushAvStreamTransport::PushAvStreamTransportManager * manager)
    {
        mManager = manager;
    }

    uint64_t GetSessionNumber() const { return mSessionNumber.load(); }

    // Loads the persisted SessionNumber when restoring a connection across reboot.
    void LoadPersistedSessionNumber();

    // Deletes the persisted SessionNumber and resets in-memory numbering.
    CHIP_ERROR ClearPersistedSessionNumber();

    // Deletes the persisted SessionNumber of a connection that has no transport, such as one whose restore failed.
    static CHIP_ERROR ClearPersistedSessionNumber(chip::EndpointId endpointId, uint16_t connectionID);

private:
    void CheckAndUpdateSessionLocked();
    void PushPacketToRecorder(const chip::ByteSpan & data, int64_t timestampMs, bool isVideo);
    void GeneratePushTransportBeginEvent(uint64_t sessionNumber);
    void StartRecordingAndStreamingLocked();
    // Starts the next CMAF session: increments and persists mSessionNumber, sets mSessionStartedTimestamp and gives the
    // recorder the new number. Returns the new SessionNumber. Caller must hold mRecorderMutex.
    uint64_t StartNewSessionLocked();
    // False when the transport has no endpoint, because the storage key needs one.
    bool CanPersistSessionNumber() const { return mEndpointId != chip::kInvalidEndpointId; }
    bool ValidateZoneAndSensitivity(
        const std::vector<std::pair<chip::app::DataModel::Nullable<uint16_t>, uint8_t>> & zoneSensitivityList, int zoneId,
        int sensitivity);

    bool mHasAugmented = false;
    std::atomic<bool> mStreaming{ false };
    std::atomic<bool> mPausedForPrivacy{ false };
    std::unique_ptr<PushAVClipRecorder> mRecorder                                   = nullptr;
    std::unique_ptr<PushAVUploader> mUploader                                       = nullptr;
    chip::FabricIndex mFabricIndex                                                  = 0;
    chip::app::Clusters::PushAvStreamTransportServer * mPushAvStreamTransportServer = nullptr;
    std::atomic<bool> mClusterServerAttached{ false };
    chip::Optional<chip::app::Clusters::PushAvStreamTransport::TriggerActivationReasonEnum> mActivationReason =
        chip::Optional<chip::app::Clusters::PushAvStreamTransport::TriggerActivationReasonEnum>();
    std::chrono::steady_clock::time_point mSessionStartedTimestamp;
    std::chrono::steady_clock::time_point mBlindStartTime;
    PushAVClipRecorder::ClipInfoStruct mClipInfo;
    PushAVClipRecorder::AudioInfoStruct mAudioInfo;
    PushAVClipRecorder::VideoInfoStruct mVideoInfo;
    PushAVUploader::PushAVCertPath mCertPath;
    PushAVUploader::CertificatesInfo mCertBuffer;
    AudioStreamStruct mAudioStreamParams;
    VideoStreamStruct mVideoStreamParams;

    // Manager reference for coordination
    chip::app::Clusters::PushAvStreamTransport::PushAvStreamTransportManager * mManager = nullptr;

    // Note, a ZoneID within a Zone List can be Null, meaning the entry applies to all zones.
    std::vector<std::pair<chip::app::DataModel::Nullable<uint16_t>, uint8_t>> mZoneSensitivityList;
    // Configured non-per-zone motion sensitivity threshold (1..10); 0 when unset or null.
    std::atomic<uint8_t> mMotionSensitivity{ 0 };

    std::atomic<bool> mCanSendVideo{ false };
    std::atomic<bool> mCanSendAudio{ false };

    std::atomic<chip::app::Clusters::PushAvStreamTransport::TransportStatusEnum> mTransportStatus{
        chip::app::Clusters::PushAvStreamTransport::TransportStatusEnum::kInactive
    };
    chip::app::Clusters::PushAvStreamTransport::TransportTriggerTypeEnum mTransportTriggerType;
    chip::EndpointId mEndpointId;
    uint16_t mConnectionID;
    uint32_t mCurrentlyUsedBandwidthbps     = 0;
    bool mCurrentActivationByManualTrigger  = false;
    bool mPreviousActivationByManualTrigger = false;

    // SessionNumber of the current or most recent CMAF session; 0 until the first session starts. Persisted.
    std::atomic<uint64_t> mSessionNumber{ 0 };

    // Monotonic counter incremented under mRecorderMutex on session start, status transition, or transport modification
    // so HandleTriggerDetected can detect concurrent state changes across its unlocked sink-reset window.
    uint64_t mRecordingGeneration = 0;

    // Leaf mutex for synchronizing recorder/uploader/session state (never acquire MediaController or PreRollBuffer locks inside).
    std::mutex mRecorderMutex;
};
