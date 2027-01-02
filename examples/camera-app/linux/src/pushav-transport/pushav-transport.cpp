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

#include <app/clusters/push-av-stream-transport-server/CodegenIntegration.h>
#include <clusters/push-av-stream-transport/push-av-stream-manager.h>
#include <ctime>
#include <filesystem>
#include <lib/support/CHIPMem.h>
#include <lib/support/CharSpanToStdString.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <limits>
#include <platform/KeyValueStoreManager.h>
#include <platform/PlatformManager.h>
#include <pushav-transport.h>
#include <time.h>

using namespace chip::app::Clusters::PushAvStreamTransport;
using chip::DeviceLayer::PersistedStorage::KeyValueStoreMgr;

namespace {

// Connection IDs are unique only within one Push AV Stream Transport cluster, so the key includes its endpoint.
chip::StorageKeyName SessionNumberKey(chip::EndpointId endpointId, uint16_t connectionID)
{
    return chip::StorageKeyName::Formatted("cam/pavst/%x/%x/sn", endpointId, connectionID);
}

struct TransportStartedEvent
{
    chip::EndpointId endpointId;
    uint16_t connectionID;
    TransportTriggerTypeEnum triggerType;
    chip::Optional<TriggerActivationReasonEnum> activationReason;
    uint64_t sessionNumber;
};

// Runs on the CHIP thread through PlatformMgr().ScheduleWork(); takes ownership of the TransportStartedEvent.
void NotifyTransportStartedOnChipThread(intptr_t arg)
{
    auto * event = reinterpret_cast<TransportStartedEvent *>(arg);
    if (auto * server = chip::app::Clusters::PushAvStreamTransport::FindClusterOnEndpoint(event->endpointId); server != nullptr)
    {
        server->NotifyTransportStarted(event->connectionID, event->triggerType, event->activationReason,
                                       chip::MakeOptional(event->sessionNumber));
    }
    chip::Platform::Delete(event);
}

} // namespace

PushAVTransport::PushAVTransport(const TransportOptionsStruct & transportOptions, chip::EndpointId endpointId,
                                 const uint16_t connectionID, AudioStreamStruct & audioStreamParams,
                                 VideoStreamStruct & videoStreamParams) :
    mAudioStreamParams(audioStreamParams),
    mVideoStreamParams(videoStreamParams)
{
    mEndpointId                        = endpointId;
    mConnectionID                      = connectionID;
    mTransportStatus                   = TransportStatusEnum::kInactive;
    mSessionStartedTimestamp           = std::chrono::steady_clock::time_point();
    mBlindStartTime                    = std::chrono::steady_clock::time_point();
    mCurrentActivationByManualTrigger  = false;
    mPreviousActivationByManualTrigger = false;

    auto now               = std::chrono::system_clock::now();
    std::time_t time_t_now = std::chrono::system_clock::to_time_t(now);
    std::tm tm_now;
    localtime_r(&time_t_now, &tm_now);

    char datetime_str[32];
    std::strftime(datetime_str, sizeof(datetime_str), "%Y%m%d_%H%M%S", &tm_now);

    // Example folder name: FabricIdx1_ConnectionId2_20251103_225428
    std::string uniqueDirName =
        "FabricIdx" + std::to_string(mFabricIndex) + "_ConnectionId" + std::to_string(connectionID) + "_" + datetime_str;

    std::filesystem::path outputPath = std::filesystem::path("/tmp") / uniqueDirName;
    mClipInfo.mOutputPath            = outputPath.string();

    if (!CanPersistSessionNumber())
    {
        ChipLogError(Camera, "Transport[%u] has no endpoint, SessionNumber is not persisted", connectionID);
    }
}

void PushAVTransport::SetPushAvStreamTransportServer(chip::app::Clusters::PushAvStreamTransportServer * server)
{
    std::lock_guard<std::mutex> lock(mRecorderMutex);
    mPushAvStreamTransportServer = server;
    mClusterServerAttached.store(server != nullptr);
    if (server != nullptr && mEndpointId == chip::kInvalidEndpointId)
    {
        mEndpointId = server->GetLogic().mEndpointId;
    }
    if (mRecorder != nullptr)
    {
        mRecorder->SetPushAvStreamTransportServer(server);
    }
}

const char * GetAudioCodecName(int codecId)
{
    switch (codecId)
    {
    case AV_CODEC_ID_OPUS:
        return "OPUS";
    default:
        return "Unknown";
    }
}

const char * GetVideoCodecName(int codecId)
{
    switch (codecId)
    {
    case AV_CODEC_ID_H264:
        return "H.264";
    default:
        return "Unknown";
    }
}

void PrintRecorderTimeSetting(const PushAVClipRecorder::ClipInfoStruct & clipInfo)
{
    ChipLogDetail(Camera, "=== PushAVTransport ConfigureRecorderTimeSetting ===");
    ChipLogDetail(Camera, "Initial Duration: %d sec", clipInfo.mInitialDurationS);
    ChipLogDetail(Camera, "Augmentation Duration: %d sec", clipInfo.mAugmentationDurationS);
    ChipLogDetail(Camera, "Max Clip Duration: %d sec", clipInfo.mMaxClipDurationS);
    ChipLogDetail(Camera, "Blind Duration: %d sec", clipInfo.mBlindDurationS);
}

void PrintTransportSettings(PushAVClipRecorder::ClipInfoStruct clipInfo, PushAVClipRecorder::AudioInfoStruct audioInfo,
                            PushAVClipRecorder::VideoInfoStruct videoInfo)
{
    ChipLogProgress(Camera, "=== Clip Configuration ===");
    ChipLogProgress(Camera, "Has Audio: %s", clipInfo.mHasAudio ? "true" : "false");
    ChipLogProgress(Camera, "Has Video: %s", clipInfo.mHasVideo ? "true" : "false");
    ChipLogProgress(Camera, "Chunk Duration: %d ms", clipInfo.mChunkDurationMs);
    ChipLogProgress(Camera, "Segment Duration: %d ms", clipInfo.mSegmentDurationMs);
    ChipLogProgress(Camera, "PreRoll Length: %d ms", clipInfo.mPreRollLengthMs);
    ChipLogProgress(Camera, "URL: %s", clipInfo.mUrl.c_str());
    ChipLogProgress(Camera, "Trigger Type: %d", clipInfo.mTriggerType);
    ChipLogProgress(Camera, "Output Path: %s", clipInfo.mOutputPath.c_str());
    ChipLogProgress(Camera, "Track Name: %s", clipInfo.mTrackName.c_str());

    ChipLogProgress(Camera, "=== Audio Configuration ===");
    ChipLogProgress(Camera, "Codec: %s", GetAudioCodecName(audioInfo.mAudioCodecId));
    ChipLogProgress(Camera, "Channels: %d", audioInfo.mChannels);
    ChipLogProgress(Camera, "Sample Rate: %d Hz", audioInfo.mSampleRate);
    ChipLogProgress(Camera, "Bit Rate: %d bps", audioInfo.mBitRate);
    ChipLogProgress(Camera, "Audio Time Base: %d/%d", audioInfo.mAudioTimeBase.num, audioInfo.mAudioTimeBase.den);
    ChipLogProgress(Camera, "Audio Stream Name: %s", audioInfo.mAudioStreamName.c_str());

    ChipLogProgress(Camera, "=== Video Configuration ===");
    ChipLogProgress(Camera, "Codec: %s", GetVideoCodecName(videoInfo.mVideoCodecId));
    ChipLogProgress(Camera, "Resolution: %dx%d", videoInfo.mWidth, videoInfo.mHeight);
    ChipLogProgress(Camera, "Frame Rate: %d fps", videoInfo.mFrameRate);
    ChipLogProgress(Camera, "Video Time Base: %d/%d", videoInfo.mVideoTimeBase.num, videoInfo.mVideoTimeBase.den);
    ChipLogProgress(Camera, "Bit Rate: %d bps", videoInfo.mBitRate);
    ChipLogProgress(Camera, "Video Stream Name: %s", videoInfo.mVideoStreamName.c_str());
}

void PushAVTransport::ConfigureRecorderTimeSetting(
    const chip::app::Clusters::PushAvStreamTransport::Structs::TransportMotionTriggerTimeControlStruct::DecodableType & timeControl)
{
    mClipInfo.mInitialDurationS      = std::min(static_cast<uint32_t>(timeControl.initialDuration), timeControl.maxDuration);
    mClipInfo.mAugmentationDurationS = timeControl.augmentationDuration;
    mClipInfo.mMaxClipDurationS      = timeControl.maxDuration;
    mClipInfo.mBlindDurationS        = timeControl.blindDuration;

    PrintRecorderTimeSetting(mClipInfo);
}

CHIP_ERROR PushAVTransport::ConfigureRecorderSettings(const TransportOptionsStruct & transportOptions,
                                                      AudioStreamStruct & audioStreamParams, VideoStreamStruct & videoStreamParams)
{
    uint8_t audioCodec = static_cast<uint8_t>(audioStreamParams.audioCodec);
    if (audioCodec == 2)
    {
        ChipLogError(Camera, "Unknown Audio codec");
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
    else if (audioCodec != 0)
    {
        ChipLogError(Camera, "Unsupported Audio codec");
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    int8_t videoCodec = static_cast<uint8_t>(videoStreamParams.videoCodec);
    if (videoCodec == 4)
    {
        ChipLogError(Camera, "Unknown Video codec");
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
    else if (videoCodec != 0)
    {
        ChipLogError(Camera, "Unsupported Video codec");
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    // Codecs are valid, proceed with configuration
    mClipInfo.mHasAudio = (transportOptions.audioStreams.HasValue() || transportOptions.audioStreamID.HasValue());
    mClipInfo.mHasVideo = (transportOptions.videoStreams.HasValue() || transportOptions.videoStreamID.HasValue());

    mClipInfo.mUrl         = std::string(transportOptions.url.data(), transportOptions.url.size());
    mClipInfo.mTriggerType = static_cast<int>(transportOptions.triggerOptions.triggerType);
    if (transportOptions.triggerOptions.maxPreRollLen.HasValue())
    {
        mClipInfo.mPreRollLengthMs = transportOptions.triggerOptions.maxPreRollLen.Value();
    }
    else
    {
        mClipInfo.mPreRollLengthMs = 0; // Default pre roll length is zero
    }

    mClipInfo.mMotionDetectedDurationS         = 0;
    mClipInfo.mPreviousMotionDetectedDurationS = 0;
    mClipInfo.mElapsedTimeS                    = 0;

    if (transportOptions.triggerOptions.motionTimeControl.HasValue())
    {
        ConfigureRecorderTimeSetting(transportOptions.triggerOptions.motionTimeControl.Value());
    }
    if (transportOptions.containerOptions.CMAFContainerOptions.HasValue())
    {
        const auto & cmafOptions     = transportOptions.containerOptions.CMAFContainerOptions.Value();
        mClipInfo.mTrackName         = chip::CharSpanToStdString(cmafOptions.trackName.ValueOr(chip::CharSpan()));
        mClipInfo.mChunkDurationMs   = cmafOptions.chunkDuration;
        mClipInfo.mSegmentDurationMs = cmafOptions.segmentDuration;
        mClipInfo.mUploadManifest    = cmafOptions.CMAFInterface != CMAFInterfaceEnum::kInterface1;
    }

    mTransportTriggerType = transportOptions.triggerOptions.triggerType;
    if (transportOptions.triggerOptions.motionSensitivity.HasValue() &&
        !transportOptions.triggerOptions.motionSensitivity.Value().IsNull())
    {
        mMotionSensitivity.store(transportOptions.triggerOptions.motionSensitivity.Value().Value());
    }
    else
    {
        mMotionSensitivity.store(0);
    }

    // Configure audio settings
    if (audioStreamParams.channelCount == 0)
    {
        ChipLogError(Camera, "Invalid channel count: 0. Using fallback 1 channel.");
        audioStreamParams.channelCount = 1;
    }
    mAudioInfo.mChannels = audioStreamParams.channelCount;

    if (audioCodec == 0)
    {
        if (audioStreamParams.sampleRate == 0)
        {
            audioStreamParams.sampleRate = 48000; // Fallback value for invalid sample rate
            ChipLogError(Camera, "Invalid sample rate: 0. Using fallback 48000 Hz.");
        }
        mAudioInfo.mAudioCodecId  = AV_CODEC_ID_OPUS;
        mAudioInfo.mAudioTimeBase = { 1, static_cast<int>(audioStreamParams.sampleRate) };
    }

    mAudioInfo.mSampleRate = audioStreamParams.sampleRate;
    if (audioStreamParams.bitRate == 0)
    {
        ChipLogError(Camera, "Invalid audio bit rate: 0. Using fallback 96000 bps.");
        audioStreamParams.bitRate = 96000;
    }
    mAudioInfo.mBitRate = audioStreamParams.bitRate;
    if (mClipInfo.mHasAudio)
    {
        if (transportOptions.audioStreams.HasValue() && !transportOptions.audioStreams.Value().empty())
        {
            // Recoder module currently only supports one audio and one video stream
            auto audioStreamName        = transportOptions.audioStreams.Value().begin()->audioStreamName;
            mAudioInfo.mAudioStreamName = std::string(audioStreamName.data(), audioStreamName.size());
        }
        else
        {
            mAudioInfo.mAudioStreamName = "audio";
        }
    }

    // Configure video settings
    if (videoCodec == 0)
    {
        mVideoInfo.mVideoCodecId  = AV_CODEC_ID_H264;
        mVideoInfo.mVideoTimeBase = { 1, 90000 };
    }
    if (videoStreamParams.maxResolution.width == 0 || videoStreamParams.maxResolution.height == 0)
    {
        videoStreamParams.maxResolution.width  = 640;
        videoStreamParams.maxResolution.height = 320;
    }
    mVideoInfo.mWidth  = videoStreamParams.maxResolution.width;
    mVideoInfo.mHeight = videoStreamParams.maxResolution.height;
    if (videoStreamParams.minFrameRate == 0)
    {
        ChipLogError(Camera, "Invalid frame rate: 0. Using fallback 30 fps.");
        videoStreamParams.minFrameRate = 30;
    }
    mVideoInfo.mFrameRate = videoStreamParams.minFrameRate;
    mVideoInfo.mBitRate   = videoStreamParams.minBitRate;
    if (mClipInfo.mHasVideo)
    {
        if (transportOptions.videoStreams.HasValue() && !transportOptions.videoStreams.Value().empty())
        {
            // Recoder module currently only supports one audio and one video stream
            auto videoStreamName        = transportOptions.videoStreams.Value().begin()->videoStreamName;
            mVideoInfo.mVideoStreamName = std::string(videoStreamName.data(), videoStreamName.size());
        }
        else
        {
            mVideoInfo.mVideoStreamName = "video";
        }
    }

    PrintTransportSettings(mClipInfo, mAudioInfo, mVideoInfo);
    UpdateSendFlags();
    ChipLogProgress(Camera, "Transport[%u] Session[%llu] ConfigureRecorderSettings success - Track=%s HasVideo=%s HasAudio=%s",
                    mConnectionID, static_cast<unsigned long long>(mSessionNumber.load()), mClipInfo.mTrackName.c_str(),
                    mClipInfo.mHasVideo ? "true" : "false", mClipInfo.mHasAudio ? "true" : "false");

    return CHIP_NO_ERROR;
}

void PushAVTransport::InitializeRecorder()
{
    VerifyOrReturn(mUploader != nullptr);
    if (mRecorder.get() == nullptr)
    {
        mClipInfo.mSessionNumber = mSessionNumber.load();
        mRecorder                = std::make_unique<PushAVClipRecorder>(mClipInfo, mAudioInfo, mVideoInfo, mUploader.get());
        mRecorder->SetFabricIndex(mFabricIndex);
        mRecorder->SetPushAvStreamTransportServer(mPushAvStreamTransportServer);
        mRecorder->SetConnectionInfo(mConnectionID, mTransportTriggerType, chip::NullOptional);
        ChipLogProgress(Camera, "PushAVTransport, Initialize Recorder done !!! FabricIdx: %u Session Id: %llu", mFabricIndex,
                        static_cast<unsigned long long>(mClipInfo.mSessionNumber));
    }
    else
    {
        ChipLogError(Camera, "Recorder already initialized");
    }
}

PushAVTransport::~PushAVTransport()
{
    mStreaming.store(false);
    mCanSendVideo.store(false);
    mCanSendAudio.store(false);

    std::unique_ptr<PushAVUploader> uploaderToDestroy;
    {
        std::lock_guard<std::mutex> lock(mRecorderMutex);
        if (mRecorder)
        {
            mRecorder->mDeinitializeRecorder = true;
        }
        mRecorder.reset();
        uploaderToDestroy = std::move(mUploader);
    }
    uploaderToDestroy.reset();

    std::filesystem::path uniqueDirPath(mClipInfo.mOutputPath);

    if (uniqueDirPath.empty())
    {
        ChipLogDetail(Camera, "Output path is empty, skipping directory removal");
    }
    else if (std::filesystem::exists(uniqueDirPath) && std::filesystem::is_directory(uniqueDirPath))
    {
        std::error_code ec;
        std::filesystem::remove_all(uniqueDirPath, ec);
        if (ec)
        {
            ChipLogError(Camera, "Failed to remove directory %s: %s", uniqueDirPath.c_str(), ec.message().c_str());
        }
        else
        {
            ChipLogProgress(Camera, "Successfully removed directory: %s", uniqueDirPath.c_str());
        }
    }
    else
    {
        ChipLogDetail(Camera, "Directory does not exist: %s", uniqueDirPath.c_str());
    }
}

bool InBlindPeriod(std::chrono::steady_clock::time_point blindStartTime, uint16_t blindDuration,
                   std::chrono::steady_clock::time_point now)
{
    if (blindDuration == 0 || blindStartTime == std::chrono::steady_clock::time_point())
    {
        ChipLogProgress(Camera, "PushAVTransport: No active blind period");
        return false;
    }

    if (now < blindStartTime)
    {
        return false;
    }

    ChipLogProgress(Camera, "PushAVTransport blind period, blindDuration: %u seconds", blindDuration);
    return (now - blindStartTime) < std::chrono::seconds(blindDuration);
}

bool PushAVTransport::HandleTriggerDetected(
    bool isManualTrigger, chip::Optional<chip::app::Clusters::PushAvStreamTransport::TriggerActivationReasonEnum> activationReason)
{
    auto now = std::chrono::steady_clock::now();

    auto initNewRecordingState = [&](std::chrono::steady_clock::time_point activationNow) {
        ChipLogDetail(Camera, "PushAVTransport starting new recording");
        mHasAugmented                              = false;
        mClipInfo.mActivationTime                  = activationNow;
        mCurrentActivationByManualTrigger          = isManualTrigger;
        mPreviousActivationByManualTrigger         = isManualTrigger;
        mActivationReason                          = isManualTrigger ? activationReason : chip::NullOptional;
        mClipInfo.mMotionDetectedDurationS         = mClipInfo.mInitialDurationS;
        mClipInfo.mPreviousMotionDetectedDurationS = 0;
        mClipInfo.mElapsedTimeS                    = 0;
        mBlindStartTime = mClipInfo.mActivationTime + std::chrono::seconds(mClipInfo.mMotionDetectedDurationS);
    };

    bool needsNewRecording      = false;
    uint64_t expectedGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(mRecorderMutex);
        // No clip starts during privacy, so a trigger then must not change the activation or blind period state.
        if (mPausedForPrivacy.load())
        {
            ChipLogProgress(Camera, "PushAVTransport[%u] paused for privacy, ignoring trigger", mConnectionID);
            return false;
        }

        // Blind duration is considered in case of motion event only
        if (!mPreviousActivationByManualTrigger && !isManualTrigger &&
            InBlindPeriod(mBlindStartTime, mClipInfo.mBlindDurationS, now))
        {
            ChipLogError(Camera, "PushAVTransport command/motion transport trigger received but ignored due to blind period");
            return false;
        }

        int64_t elapsedClipDurationS = std::chrono::duration_cast<std::chrono::seconds>(now - mClipInfo.mActivationTime).count();
        const bool startNewRecording = (mClipInfo.mActivationTime == std::chrono::steady_clock::time_point()) ||
            (elapsedClipDurationS >= static_cast<int64_t>(mClipInfo.mMotionDetectedDurationS)) ||
            (mRecorder != nullptr && (!mRecorder->GetRecorderStatus() || mRecorder->mDeinitializeRecorder.load()));

        if (startNewRecording)
        {
            if (mRecorder != nullptr && mUploader != nullptr)
            {
                // Disable frame delivery before unlocking to reset the sink, so no frame in the new pre-roll window is
                // delivered to the outgoing recorder and marked in deliveredTo.
                mStreaming.store(false);
                UpdateSendFlags();
                expectedGeneration = mRecordingGeneration;
                needsNewRecording  = true;
            }
            else
            {
                initNewRecordingState(now);
                return true;
            }
        }
        else
        {
            // Handle augmentation for ongoing recording
            ChipLogDetail(Camera, "PushAVTransport HandleTriggerDetected time since last trigger: %lld",
                          static_cast<long long>(elapsedClipDurationS));

            const uint32_t prevDurationS      = mClipInfo.mMotionDetectedDurationS;
            const uint32_t prevPriorDurationS = mClipInfo.mPreviousMotionDetectedDurationS;
            const bool prevHasAugmented       = mHasAugmented;

            if (!mHasAugmented || (elapsedClipDurationS >= static_cast<int64_t>(mClipInfo.mPreviousMotionDetectedDurationS)))
            {
                const uint64_t augmentedDuration =
                    static_cast<uint64_t>(mClipInfo.mMotionDetectedDurationS) + mClipInfo.mAugmentationDurationS;
                const uint32_t newDuration =
                    static_cast<uint32_t>(std::min<uint64_t>(augmentedDuration, mClipInfo.mMaxClipDurationS));

                ChipLogDetail(Camera, "PushAVTransport extending recording %lu -> %lu",
                              static_cast<unsigned long>(mClipInfo.mMotionDetectedDurationS),
                              static_cast<unsigned long>(newDuration));

                // Update tracking variables
                mClipInfo.mPreviousMotionDetectedDurationS = mClipInfo.mMotionDetectedDurationS;
                mClipInfo.mMotionDetectedDurationS         = newDuration;
                mHasAugmented                              = true;
            }

            // Calculate blind start time based on when the current recording will actually end
            mBlindStartTime = mClipInfo.mActivationTime + std::chrono::seconds(mClipInfo.mMotionDetectedDurationS);

            if (mRecorder == nullptr || mUploader == nullptr)
            {
                return true;
            }

            if (mRecorder->TryUpdateMotionDetectedDurationS(mClipInfo.mMotionDetectedDurationS))
            {
                return true;
            }

            // The previous session finished concurrently while handling this trigger. Restore prior augmentation state,
            // disable delivery before releasing mRecorderMutex, and fall through to reset the sink and start a fresh session.
            mClipInfo.mMotionDetectedDurationS         = prevDurationS;
            mClipInfo.mPreviousMotionDetectedDurationS = prevPriorDurationS;
            mHasAugmented                              = prevHasAugmented;
            mStreaming.store(false);
            UpdateSendFlags();
            expectedGeneration = mRecordingGeneration;
            needsNewRecording  = true;
        }
    }

    // Reset transport sink state outside mRecorderMutex so lock ordering remains mConnectionsMutex -> mBufferMutex ->
    // mRecorderMutex. Delivery is disabled above, so frames stay buffered for the new recorder.
    if (needsNewRecording && mManager != nullptr)
    {
        mManager->ResetTransportSinkStateForTransport(this);
    }

    std::lock_guard<std::mutex> lock(mRecorderMutex);
    if (mPausedForPrivacy.load())
    {
        ChipLogProgress(Camera, "PushAVTransport[%u] paused for privacy, ignoring trigger", mConnectionID);
        return false;
    }
    // Re-check state after the unlocked sink-reset window so a concurrent trigger restart, status change, or modify does
    // not cause us to destroy a newly started live recorder or emit a spurious extra session.
    if (mRecordingGeneration != expectedGeneration)
    {
        ChipLogDetail(Camera, "PushAVTransport skipping duplicate restart after concurrent state change");
        return (mTransportStatus.load() == TransportStatusEnum::kActive) && mStreaming.load();
    }
    if (mRecorder == nullptr || mUploader == nullptr || mTransportStatus.load() != TransportStatusEnum::kActive)
    {
        return false;
    }

    now = std::chrono::steady_clock::now();
    initNewRecordingState(now);
    StartRecordingAndStreamingLocked();
    return true;
}

void PushAVTransport::StartRecordingAndStreamingLocked()
{
    VerifyOrReturn(mRecorder != nullptr && mUploader != nullptr);
    if (mPausedForPrivacy.load())
    {
        ChipLogProgress(Camera, "PushAVTransport[%u] paused for privacy, not starting a recording", mConnectionID);
        return;
    }
    ++mRecordingGeneration;

    if (mRecorder->GetRecorderStatus() || mRecorder->mDeinitializeRecorder.load())
    {
        mStreaming.store(false);
        UpdateSendFlags();
        mRecorder.reset();
        InitializeRecorder();
        VerifyOrReturn(mRecorder != nullptr);
    }
    else
    {
        mRecorder->WaitForWorkerExit();
    }

    mRecorder->mClipInfo.mActivationTime          = mClipInfo.mActivationTime;
    mRecorder->mClipInfo.mMotionDetectedDurationS = mClipInfo.mMotionDetectedDurationS;
    mRecorder->mClipInfo.mElapsedTimeS            = mClipInfo.mElapsedTimeS;
    const TransportTriggerTypeEnum eventTriggerType =
        mCurrentActivationByManualTrigger ? TransportTriggerTypeEnum::kCommand : mTransportTriggerType;
    const chip::Optional<TriggerActivationReasonEnum> eventActivationReason =
        mCurrentActivationByManualTrigger ? mActivationReason : chip::NullOptional;
    mRecorder->SetConnectionInfo(mConnectionID, eventTriggerType, eventActivationReason);

    uint64_t sessionNumber = StartNewSessionLocked();
    // A recorder that fails at once queues PushTransportEnd for this session, so Begin is queued before it starts.
    if (mTransportStatus.load() == TransportStatusEnum::kActive)
    {
        ChipLogDetail(Camera, "Ready to stream");
        GeneratePushTransportBeginEvent(sessionNumber);
    }
    mRecorder->Start();
    mStreaming.store(true);
    UpdateSendFlags();
}

uint64_t PushAVTransport::StartNewSessionLocked()
{
    uint64_t sessionNumber              = ++mSessionNumber;
    mSessionStartedTimestamp            = std::chrono::steady_clock::now();
    mClipInfo.mSessionNumber            = sessionNumber;
    mRecorder->mClipInfo.mSessionNumber = sessionNumber;

    if (CanPersistSessionNumber())
    {
        // A failed write is only logged. After a reboot the transport then starts from the last stored number, or from 1 if
        // none was stored, so output folders and session numbers from before the reboot can be reused.
        CHIP_ERROR err = KeyValueStoreMgr().Put(SessionNumberKey(mEndpointId, mConnectionID).KeyName(), sessionNumber);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Transport[%u] Failed to persist SessionNumber %llu: %" CHIP_ERROR_FORMAT, mConnectionID,
                         static_cast<unsigned long long>(sessionNumber), err.Format());
        }
    }

    ChipLogProgress(Camera, "Transport[%u] Session[%llu] SESSION_STARTED Track=%s", mConnectionID,
                    static_cast<unsigned long long>(sessionNumber), mClipInfo.mTrackName.c_str());
    return sessionNumber;
}

void PushAVTransport::LoadPersistedSessionNumber()
{
    VerifyOrReturn(CanPersistSessionNumber());

    uint64_t storedSessionNumber = 0;
    CHIP_ERROR err = KeyValueStoreMgr().Get(SessionNumberKey(mEndpointId, mConnectionID).KeyName(), &storedSessionNumber);
    if (err == CHIP_NO_ERROR)
    {
        mSessionNumber.store(storedSessionNumber);
    }
    else if (err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogError(Camera, "Transport[%u] Failed to load SessionNumber: %" CHIP_ERROR_FORMAT, mConnectionID, err.Format());
    }
}

CHIP_ERROR PushAVTransport::ClearPersistedSessionNumber()
{
    mSessionNumber.store(0);
    return ClearPersistedSessionNumber(mEndpointId, mConnectionID);
}

CHIP_ERROR PushAVTransport::ClearPersistedSessionNumber(chip::EndpointId endpointId, uint16_t connectionID)
{
    VerifyOrReturnError(endpointId != chip::kInvalidEndpointId, CHIP_NO_ERROR);

    CHIP_ERROR err = KeyValueStoreMgr().Delete(SessionNumberKey(endpointId, connectionID).KeyName());
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        return CHIP_NO_ERROR;
    }
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Transport[%u] Failed to delete SessionNumber: %" CHIP_ERROR_FORMAT, connectionID, err.Format());
    }
    return err;
}

void PushAVTransport::GeneratePushTransportBeginEvent(uint64_t sessionNumber)
{
    const TransportTriggerTypeEnum eventTriggerType =
        mCurrentActivationByManualTrigger ? TransportTriggerTypeEnum::kCommand : mTransportTriggerType;
    const chip::Optional<TriggerActivationReasonEnum> eventActivationReason =
        mCurrentActivationByManualTrigger ? mActivationReason : chip::NullOptional;

    ChipLogProgress(Camera,
                    "GeneratePushTransportBeginEvent: connectionID=%u, triggerType=%u, mCurrentActivationByManualTrigger=%s",
                    mConnectionID, static_cast<uint16_t>(eventTriggerType), mCurrentActivationByManualTrigger ? "true" : "false");

    if (mClusterServerAttached.load() && mEndpointId != chip::kInvalidEndpointId)
    {
        // Posted to the CHIP event queue, like PushTransportEnd, so the events are reported in the order they happen even
        // when a session starts on the media thread.
        auto * event = chip::Platform::New<TransportStartedEvent>(
            TransportStartedEvent{ mEndpointId, mConnectionID, eventTriggerType, eventActivationReason, sessionNumber });

        CHIP_ERROR err = CHIP_ERROR_NO_MEMORY;
        if (event != nullptr)
        {
            err = chip::DeviceLayer::PlatformMgr().ScheduleWork(NotifyTransportStartedOnChipThread,
                                                                reinterpret_cast<intptr_t>(event));
        }
        if (err != CHIP_NO_ERROR)
        {
            chip::Platform::Delete(event);
            ChipLogError(Camera, "Failed to schedule PushTransportBegin for connection %u: %" CHIP_ERROR_FORMAT, mConnectionID,
                         err.Format());
        }
    }
    else
    {
        ChipLogError(Camera, "PushAvStreamTransportServer is detached or endpoint invalid for connection %u", mConnectionID);
    }
}

bool PushAVTransport::ValidateZoneAndSensitivity(
    const std::vector<std::pair<chip::app::DataModel::Nullable<uint16_t>, uint8_t>> & zoneSensitivityList, int zoneId,
    int sensitivity)
{
    // Validate input parameters

    if (sensitivity < 0 || sensitivity > 10)
    {
        ChipLogError(Camera, "PushAVTransport invalid sensitivity value: %d (must be 0-10)", sensitivity);
        return false;
    }

    if (zoneSensitivityList.empty())
    {
        const uint8_t configuredSensitivity = mMotionSensitivity.load();
        if (configuredSensitivity > 0)
        {
            if (configuredSensitivity <= static_cast<uint8_t>(sensitivity))
            {
                ChipLogDetail(Camera, "PushAVTransport whole-frame motion accepted (sensitivity %d >= threshold %u)", sensitivity,
                              configuredSensitivity);
                return true;
            }
            ChipLogProgress(Camera,
                            "PushAVTransport motion transport trigger ignored - sensitivity %d below configured threshold %u",
                            sensitivity, configuredSensitivity);
            return false;
        }
        ChipLogProgress(Camera, "PushAVTransport zoneSensitivityList NOT set, accepting all zones");
        return true;
    }

    // Check for specific zone match
    for (const auto & zone : zoneSensitivityList)
    {
        if (zone.first.IsNull() || (zone.first.Value() == static_cast<uint16_t>(zoneId)))
        {
            if (zone.second <= static_cast<uint8_t>(sensitivity))
            {
                ChipLogDetail(Camera, "PushAVTransport zone %d accepted (sensitivity %d >= threshold %u)", zoneId, sensitivity,
                              zone.second);
                return true;
            }
            else
            {
                ChipLogProgress(Camera,
                                "PushAVTransport motion transport trigger ignored - zone %d sensitivity %d exceeds threshold %u",
                                zoneId, sensitivity, zone.second);
                return false;
            }
        }
    }

    ChipLogProgress(Camera, "PushAVTransport motion transport trigger ignored - zone %d not found in configuration", zoneId);
    return false;
}

void PushAVTransport::TriggerTransport(TriggerActivationReasonEnum activationReason, const std::vector<int> & zoneIds,
                                       int sensitivity)
{
    ChipLogProgress(Camera, "PushAVTransport trigger transport, activation reason: [%u], ZoneIds count: [%zu], Sensitivity: [%d]",
                    (uint16_t) activationReason, zoneIds.size(), sensitivity);

    // Handle edge case where zoneIds is empty - commenting this out for now. This logic is NOT per spec, and empty set
    // of zoneIds simply means the entire frame, it is entirely valid.
    // if (zoneIds.empty())
    // {
    //     ChipLogProgress(Camera, "PushAVTransport trigger transport ignored - empty zoneIds list provided");
    //     return;
    // }

    // For a single motion event with multiple zones, we need to check if any zone should trigger
    bool shouldProcessTrigger = false;
    bool hasManualTrigger     = false;

    // Check if this is a manual trigger (invalid zone ID)
    for (int zoneId : zoneIds)
    {
        if (zoneId == kInvalidZoneId)
        {
            hasManualTrigger = true;
            break;
        }
    }

    // Check if trigger should be processed based on transport type
    if ((mTransportTriggerType == TransportTriggerTypeEnum::kCommand) ||
        (mTransportTriggerType == TransportTriggerTypeEnum::kAmbientContext))
    {
        shouldProcessTrigger = true;
    }
    else if (mTransportTriggerType == TransportTriggerTypeEnum::kMotion)
    {
        // For motion triggers, check if any zone in the list should trigger
        if (hasManualTrigger)
        {
            shouldProcessTrigger = true;
        }
        else if (zoneIds.empty())
        {
            // Empty zoneIds denotes whole-frame motion detection
            shouldProcessTrigger = ValidateZoneAndSensitivity(mZoneSensitivityList, kInvalidZoneId, sensitivity);
        }
        else
        {
            // Check if any zone in the list passes validation
            for (int zoneId : zoneIds)
            {
                if (ValidateZoneAndSensitivity(mZoneSensitivityList, zoneId, sensitivity))
                {
                    shouldProcessTrigger = true;
                    break;
                }
            }
        }
    }
    else if (mTransportTriggerType == TransportTriggerTypeEnum::kContinuous)
    {
        ChipLogProgress(Camera, "PushAVTransport continuous transport trigger received. No action needed");
        return;
    }

    // Process the trigger if conditions are met
    if (shouldProcessTrigger)
    {
        const chip::Optional<TriggerActivationReasonEnum> triggerActivationReason =
            hasManualTrigger ? chip::MakeOptional(activationReason) : chip::NullOptional;
        if (!HandleTriggerDetected(hasManualTrigger, triggerActivationReason))
        {
            ChipLogError(Camera, "PushAVTransport trigger detection ignored or failed for connection %u", mConnectionID);
        }
    }
}

void PushAVTransport::SetTLSCertPath(std::string rootCert, std::string devCert, std::string devKey)
{
    std::lock_guard<std::mutex> lock(mRecorderMutex);
    mCertPath.mRootCert = rootCert;
    mCertPath.mDevCert  = devCert;
    mCertPath.mDevKey   = devKey;
}

void PushAVTransport::SetTLSCert(std::vector<uint8_t> bufferRootCert, std::vector<uint8_t> bufferClientCert,
                                 std::vector<uint8_t> bufferClientCertKey,
                                 std::vector<std::vector<uint8_t>> bufferIntermediateCerts)
{
    std::lock_guard<std::mutex> lock(mRecorderMutex);
    mCertBuffer.mRootCertBuffer         = bufferRootCert;
    mCertBuffer.mClientCertBuffer       = bufferClientCert;
    mCertBuffer.mClientKeyBuffer        = bufferClientCertKey;
    mCertBuffer.mIntermediateCertBuffer = bufferIntermediateCerts;

    // An active transport's uploader has its own copy of the certificates.
    if (mUploader)
    {
        mUploader->setCertificateBuffer(mCertBuffer);
    }
}

void PushAVTransport::SetTransportStatus(TransportStatusEnum status)
{
    if (mTransportStatus.load() == status)
    {
        ChipLogProgress(Camera, "PushAVTransport transport status unchanged");
        return;
    }

    if (status == TransportStatusEnum::kActive)
    {
        ChipLogProgress(Camera, "PushAVTransport transport status changed to active");

        // Reset transport sink state outside mRecorderMutex so lock ordering remains mConnectionsMutex -> mBufferMutex ->
        // mRecorderMutex.
        if (mManager != nullptr)
        {
            mManager->ResetTransportSinkStateForTransport(this);
        }

        std::lock_guard<std::mutex> lock(mRecorderMutex);
        ++mRecordingGeneration;
        mTransportStatus.store(TransportStatusEnum::kActive);
        if (mUploader.get() == nullptr)
        {
            mUploader = std::make_unique<PushAVUploader>();
            mUploader->setCertificateBuffer(mCertBuffer);
            mUploader->setCertificatePath(mCertPath);
            mUploader->Start();
        }
        InitializeRecorder();

        if (mTransportTriggerType == TransportTriggerTypeEnum::kContinuous)
        {
            mCurrentActivationByManualTrigger  = false;
            mActivationReason                  = chip::NullOptional;
            mClipInfo.mMotionDetectedDurationS = 0;
            mClipInfo.mElapsedTimeS            = 0;
            StartRecordingAndStreamingLocked();
        }
        else if (mTransportTriggerType == TransportTriggerTypeEnum::kMotion && mRecorder != nullptr)
        {
            // Check if mActivationTime is set (non-default)
            if (mClipInfo.mActivationTime == std::chrono::steady_clock::time_point())
            {
                ChipLogProgress(Camera, "No active trigger to start recording");
            }
            else
            {
                auto now            = std::chrono::steady_clock::now();
                auto elapsedSeconds = std::chrono::duration_cast<std::chrono::seconds>(now - mClipInfo.mActivationTime).count();

                // Check if recording duration has expired
                if (elapsedSeconds >= static_cast<int64_t>(mClipInfo.mMotionDetectedDurationS))
                {
                    ChipLogProgress(Camera, "No active trigger (time expired) to start recording");
                }
                else
                {
                    mClipInfo.mElapsedTimeS = (elapsedSeconds > 0)
                        ? static_cast<uint32_t>(std::min<int64_t>(elapsedSeconds, std::numeric_limits<uint32_t>::max()))
                        : 0;
                    ChipLogProgress(Camera, "Active trigger is present. Recording will start for [%lu seconds]",
                                    static_cast<unsigned long>(mClipInfo.mMotionDetectedDurationS));
                    StartRecordingAndStreamingLocked();
                }
            }
        }
    }
    else if (status == TransportStatusEnum::kInactive)
    {
        ChipLogProgress(Camera, "PushAVTransport transport status change requested to inactive");
        std::unique_ptr<PushAVUploader> uploaderToDestroy;
        {
            std::lock_guard<std::mutex> lock(mRecorderMutex);
            ++mRecordingGeneration;
            mTransportStatus.store(TransportStatusEnum::kInactive);
            mStreaming.store(false);
            UpdateSendFlags();
            mRecorder.reset();
            // Clear activationTime for manual triggers when setting status to inactive
            if (mCurrentActivationByManualTrigger)
            {
                mClipInfo.mActivationTime = std::chrono::steady_clock::time_point();
                ChipLogDetail(Camera, "PushAVTransport, cleared mActivationTime for manual trigger");
            }
            mCurrentActivationByManualTrigger = false;
            mActivationReason                 = chip::NullOptional;
            uploaderToDestroy                 = std::move(mUploader);
        }
        ChipLogProgress(Camera, "Recorder destruction done");
        uploaderToDestroy.reset();
        ChipLogProgress(Camera, "Uploader destruction done");
        ChipLogProgress(Camera, "PushAVTransport transport status changed to inactive");
    }
}

void PushAVTransport::SetPausedForPrivacy(bool paused)
{
    if (mPausedForPrivacy.load() == paused)
    {
        return;
    }

    if (paused)
    {
        ChipLogProgress(Camera, "PushAVTransport[%u] paused for privacy", mConnectionID);
        std::lock_guard<std::mutex> lock(mRecorderMutex);
        ++mRecordingGeneration;
        mPausedForPrivacy.store(true);
        mStreaming.store(false);
        UpdateSendFlags();
        // A motion trigger from before privacy must not start a recording after it.
        mClipInfo.mActivationTime = std::chrono::steady_clock::time_point();
        if (mRecorder != nullptr)
        {
            mRecorder.reset();
            InitializeRecorder();
        }
        mCurrentActivationByManualTrigger = false;
        mActivationReason                 = chip::NullOptional;
        return;
    }

    ChipLogProgress(Camera, "PushAVTransport[%u] resumed after privacy", mConnectionID);
    mPausedForPrivacy.store(false);
    if (mTransportStatus.load() != TransportStatusEnum::kActive || mTransportTriggerType != TransportTriggerTypeEnum::kContinuous)
    {
        return;
    }

    // Reset transport sink state outside mRecorderMutex so lock ordering remains mConnectionsMutex -> mBufferMutex ->
    // mRecorderMutex.
    if (mManager != nullptr)
    {
        mManager->ResetTransportSinkStateForTransport(this);
    }

    std::lock_guard<std::mutex> lock(mRecorderMutex);
    InitializeRecorder();
    mCurrentActivationByManualTrigger  = false;
    mActivationReason                  = chip::NullOptional;
    mClipInfo.mMotionDetectedDurationS = 0;
    mClipInfo.mElapsedTimeS            = 0;
    StartRecordingAndStreamingLocked();
}

void PushAVTransport::UpdateSendFlags()
{
    bool canSend = IsStreaming();
    mCanSendVideo.store(canSend && mClipInfo.mHasVideo);
    mCanSendAudio.store(canSend && mClipInfo.mHasAudio);
}

bool PushAVTransport::IsStreaming() const
{
    return mStreaming.load() && (mTransportStatus.load() == TransportStatusEnum::kActive) && !mPausedForPrivacy.load();
}

void PushAVTransport::PushPacketToRecorder(const chip::ByteSpan & data, int64_t timestampMs, bool isVideo)
{
    if (!IsStreaming())
    {
        return;
    }

    std::lock_guard<std::mutex> lock(mRecorderMutex);
    if (!IsStreaming() || mRecorder == nullptr || mUploader == nullptr)
    {
        return;
    }

    if (mRecorder->mDeinitializeRecorder.load())
    {
        ChipLogProgress(Camera, "Current clip is completed, Next clip will start on trigger");
        mRecorder.reset();
        InitializeRecorder();
        mStreaming.store(false);
        mCurrentActivationByManualTrigger = false;
        mActivationReason                 = chip::NullOptional;
        UpdateSendFlags();
        return;
    }

    CheckAndUpdateSessionLocked();

    if (IsStreaming() && mRecorder != nullptr)
    {
        mRecorder->PushPacket(data.data(), data.size(), timestampMs, isVideo);
    }
}

void PushAVTransport::SendVideo(const chip::ByteSpan & data, int64_t timestampMs, uint16_t videoStreamID)
{
    PushPacketToRecorder(data, timestampMs, true);
}

void PushAVTransport::SendAudio(const chip::ByteSpan & data, int64_t timestampMs, uint16_t audioStreamID)
{
    PushPacketToRecorder(data, timestampMs, false);
}

void PushAVTransport::SendAudioVideo(const chip::ByteSpan & data, uint16_t videoStreamID, uint16_t audioStreamID) {}

// Utility API for Test purpose
void PushAVTransport::readFromFile(char * filename, uint8_t ** videoBuffer, size_t * videoBufferBytes)
{
    const char * in_f_name = filename;
    FILE * infile;
    size_t result;
    /* open an existing file for reading */
    infile = fopen(in_f_name, "r");
    /* quit if the file does not exist */
    if (infile == nullptr)
    {
        return;
    }
    /* Get the number of bytes */
    fseek(infile, 0L, SEEK_END);
    *videoBufferBytes = ftell(infile);

    /* reset the file position indicator to the beginning of the file */
    fseek(infile, 0L, SEEK_SET);
    /* grab sufficient memory for the fileBuffer to hold the text */
    *videoBuffer = (uint8_t *) calloc(*videoBufferBytes, sizeof(uint8_t));
    /* memory error */
    if (*videoBuffer == nullptr)
    {
        fclose(infile);
        return;
    }

    /* copy all the text into the fileBuffer */
    result = fread(*videoBuffer, sizeof(uint8_t), *videoBufferBytes, infile);
    fclose(infile);
    if ((size_t) result != *videoBufferBytes)
    {
        return;
    }
}

// Implementation of CanSendVideo method
bool PushAVTransport::CanSendVideo()
{
    return mCanSendVideo.load();
}

// Implementation of CanSendAudio method
bool PushAVTransport::CanSendAudio()
{
    return mCanSendAudio.load();
}

CHIP_ERROR PushAVTransport::ModifyPushTransport(const TransportOptionsStorage & transportOptions)
{
    std::lock_guard<std::mutex> lock(mRecorderMutex);
    CHIP_ERROR err = ConfigureRecorderSettings(transportOptions, mAudioStreamParams, mVideoStreamParams);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to modify push transport settings for connection %u: %s", mConnectionID, chip::ErrorStr(err));
        return err;
    }

    ++mRecordingGeneration;
    mCurrentActivationByManualTrigger = false;
    mActivationReason                 = chip::NullOptional;

    if (mRecorder != nullptr)
    {
        mStreaming.store(false);
        UpdateSendFlags();
        mRecorder.reset();
        if (mUploader != nullptr)
        {
            InitializeRecorder();
        }
    }
    return CHIP_NO_ERROR;
}

bool PushAVTransport::GetBusyStatus()
{
    std::lock_guard<std::mutex> lock(mRecorderMutex);
    return (mUploader.get() != nullptr && mUploader->HasPendingUploads());
}

uint16_t PushAVTransport::GetPreRollLength()
{
    std::lock_guard<std::mutex> lock(mRecorderMutex);
    return mClipInfo.mPreRollLengthMs;
}

void PushAVTransport::CheckAndUpdateSessionLocked()
{
    VerifyOrReturn(IsStreaming() && mRecorder != nullptr && mUploader != nullptr);
    VerifyOrReturn(mSessionStartedTimestamp != std::chrono::steady_clock::time_point());

    if (std::chrono::steady_clock::now() - mSessionStartedTimestamp > std::chrono::minutes(kMaxSessionDurationMinutes))
    {
        ChipLogProgress(Camera,
                        "Transport[%u] Session[%llu] Session duration limit reached (%d min). Starting a new session. Track=%s",
                        mConnectionID, static_cast<unsigned long long>(mSessionNumber.load()), kMaxSessionDurationMinutes,
                        mClipInfo.mTrackName.c_str());
        ++mRecordingGeneration;
        mStreaming.store(false);
        UpdateSendFlags();

        mRecorder.reset();
        InitializeRecorder();
        VerifyOrReturn(mRecorder != nullptr);

        const TransportTriggerTypeEnum eventTriggerType =
            mCurrentActivationByManualTrigger ? TransportTriggerTypeEnum::kCommand : mTransportTriggerType;
        const chip::Optional<TriggerActivationReasonEnum> eventActivationReason =
            mCurrentActivationByManualTrigger ? mActivationReason : chip::NullOptional;
        mRecorder->SetConnectionInfo(mConnectionID, eventTriggerType, eventActivationReason);

        uint64_t sessionNumber = StartNewSessionLocked();

        if (mTransportTriggerType != TransportTriggerTypeEnum::kContinuous &&
            mClipInfo.mActivationTime != std::chrono::steady_clock::time_point())
        {
            auto elapsedSeconds =
                std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - mClipInfo.mActivationTime)
                    .count();
            mClipInfo.mElapsedTimeS            = (elapsedSeconds > 0)
                           ? static_cast<uint32_t>(std::min<int64_t>(elapsedSeconds, std::numeric_limits<uint32_t>::max()))
                           : 0;
            mRecorder->mClipInfo.mElapsedTimeS = mClipInfo.mElapsedTimeS;
        }

        if (mTransportStatus.load() == TransportStatusEnum::kActive)
        {
            GeneratePushTransportBeginEvent(sessionNumber);
        }
        mRecorder->Start();
        mStreaming.store(true);
        UpdateSendFlags();
    }
}
