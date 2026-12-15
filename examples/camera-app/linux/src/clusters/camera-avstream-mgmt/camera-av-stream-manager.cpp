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

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <camera-av-stream-manager.h>
#include <fstream>
#include <iostream>
#include <lib/support/logging/CHIPLogging.h>
#include <set>

#define SNAPSHOT_FILE_PATH "./capture_snapshot.jpg"
#define SNAPSHOT_FILE_RES_WIDTH (168)
#define SNAPSHOT_FILE_RES_HEIGHT (112)

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::CameraAvStreamManagement;
using namespace chip::app::Clusters::CameraAvStreamManagement::Attributes;
using chip::Protocols::InteractionModel::Status;

namespace {

// Constants
constexpr uint16_t kInvalidStreamID = 65500;

} // namespace

void CameraAVStreamManager::SetCameraDeviceHAL(CameraDeviceInterface * aCameraDeviceHAL)
{
    mCameraDeviceHAL = aCameraDeviceHAL;
}

void CameraAVStreamManager::SyncCurrentFrameRateFromHAL()
{
    if (GetCameraAVStreamManagementCluster() != nullptr && mCameraDeviceHAL != nullptr)
    {
        TEMPORARY_RETURN_IGNORED GetCameraAVStreamManagementCluster()->SetCurrentFrameRate(
            mCameraDeviceHAL->GetCameraHALInterface().GetCurrentFrameRate());
    }
}

CHIP_ERROR CameraAVStreamManager::ValidateStreamUsage(StreamUsageEnum streamUsage, Optional<std::vector<uint16_t>> & videoStreams,
                                                      Optional<std::vector<uint16_t>> & audioStreams)
{
    // The server ensures that at least one stream Id has a value, and that there are streams allocated
    // If stream id(s) are provided, it's sufficient to have verified that the provided usage is supported by the camera.
    // If the vector is empty, look for a stream ID that matches the usage. A match does not need to be exact.
    bool exactlyMatchedVideoStream = false;
    bool looselyMatchedVideoStream = false;
    uint16_t looseVideoStreamID    = 0;
    bool exactlyMatchedAudioStream = false;
    bool looselyMatchedAudioStream = false;
    uint16_t looseAudioStreamID    = 0;

    // Is the requested stream usage supported by the camera?
    auto myStreamUsages = GetCameraAVStreamManagementCluster()->GetSupportedStreamUsages();
    auto it             = std::find(myStreamUsages.begin(), myStreamUsages.end(), streamUsage);
    if (it == myStreamUsages.end())
    {
        ChipLogError(Camera, "Requested stream usage not found in supported stream usages");
        return CHIP_ERROR_NOT_FOUND;
    }

    if (videoStreams.HasValue())
    {
        const std::vector<VideoStreamStruct> & allocatedVideoStreams =
            GetCameraAVStreamManagementCluster()->GetAllocatedVideoStreams();

        // If video streams vector is empty, auto-select a video stream. Exact usage match is preferred.
        if (videoStreams.Value().empty())
        {
            for (const auto & stream : allocatedVideoStreams)
            {
                if (stream.streamUsage == streamUsage)
                {
                    videoStreams.Value().push_back(stream.videoStreamID);
                    exactlyMatchedVideoStream = true;
                    break;
                }

                looselyMatchedVideoStream = true;
                looseVideoStreamID        = stream.videoStreamID;
            }
        }
        else
        {
            // We've been provided with stream ID(s), and we know the stream usage is supported by the camera, classify as an exact
            // match
            exactlyMatchedVideoStream = true;
        }
    }

    if (audioStreams.HasValue())
    {
        const std::vector<AudioStreamStruct> & allocatedAudioStreams =
            GetCameraAVStreamManagementCluster()->GetAllocatedAudioStreams();

        // If audio streams vector is empty, auto-select an audio stream. Exact usage match is preferred.
        if (audioStreams.Value().empty())
        {
            for (const auto & stream : allocatedAudioStreams)
            {
                if (stream.streamUsage == streamUsage)
                {
                    audioStreams.Value().push_back(stream.audioStreamID);
                    exactlyMatchedAudioStream = true;
                    break;
                }

                looselyMatchedAudioStream = true;
                looseAudioStreamID        = stream.audioStreamID;
            }
        }
        else
        {
            // We've been provided with stream ID(s), and we know the stream usage is supported by the camera, classify as an exact
            // match
            exactlyMatchedAudioStream = true;
        }
    }

    // If we have a loose match and no exact match, update the provided stream IDs with the loose match values
    if (looselyMatchedAudioStream && !exactlyMatchedAudioStream)
    {
        audioStreams.Value().push_back(looseAudioStreamID);
    }

    if (looselyMatchedVideoStream && !exactlyMatchedVideoStream)
    {
        videoStreams.Value().push_back(looseVideoStreamID);
    }

    return CHIP_NO_ERROR;
}

const std::vector<chip::app::Clusters::CameraAvStreamManagement::VideoStreamStruct> &
CameraAVStreamManager::GetAllocatedVideoStreams() const
{
    auto * cluster = GetCameraAVStreamManagementCluster();
    if (cluster == nullptr)
    {
        ChipLogError(Camera, "CameraAVStreamManagementCluster is null in GetAllocatedVideoStreams");
        static const std::vector<chip::app::Clusters::CameraAvStreamManagement::VideoStreamStruct> kEmptyVideoStreams;
        return kEmptyVideoStreams;
    }

    return cluster->GetAllocatedVideoStreams();
}

const std::vector<chip::app::Clusters::CameraAvStreamManagement::AudioStreamStruct> &
CameraAVStreamManager::GetAllocatedAudioStreams() const
{
    auto * cluster = GetCameraAVStreamManagementCluster();
    if (cluster == nullptr)
    {
        ChipLogError(Camera, "CameraAVStreamManagementCluster is null in GetAllocatedAudioStreams");
        static const std::vector<chip::app::Clusters::CameraAvStreamManagement::AudioStreamStruct> kEmptyAudioStreams;
        return kEmptyAudioStreams;
    }

    return cluster->GetAllocatedAudioStreams();
}

void CameraAVStreamManager::GetBandwidthForStreams(const Optional<DataModel::Nullable<uint16_t>> & videoStreamId,
                                                   const Optional<DataModel::Nullable<uint16_t>> & audioStreamId,
                                                   uint32_t & outBandwidthbps)
{

    outBandwidthbps = 0;

    auto * cluster = GetCameraAVStreamManagementCluster();
    if (cluster == nullptr)
    {
        ChipLogError(Camera, "CameraAVStreamManagementCluster is null in GetBandwidthForStreams");
        return;
    }

    if (videoStreamId.HasValue() && !videoStreamId.Value().IsNull())
    {
        uint16_t vStreamId           = videoStreamId.Value().Value();
        auto & allocatedVideoStreams = cluster->GetAllocatedVideoStreams();
        for (const chip::app::Clusters::CameraAvStreamManagement::Structs::VideoStreamStruct::Type & stream : allocatedVideoStreams)
        {
            if (stream.videoStreamID == vStreamId)
            {
                outBandwidthbps += stream.maxBitRate;
                ChipLogProgress(Camera, "GetBandwidthForStreams: VideoStream %u maxBitRate: %u bps", vStreamId, stream.maxBitRate);
                break;
            }
        }
    }
    if (audioStreamId.HasValue() && !audioStreamId.Value().IsNull())
    {
        uint16_t aStreamId           = audioStreamId.Value().Value();
        auto & allocatedAudioStreams = cluster->GetAllocatedAudioStreams();
        for (const chip::app::Clusters::CameraAvStreamManagement::Structs::AudioStreamStruct::Type & stream : allocatedAudioStreams)
        {
            if (stream.audioStreamID == aStreamId)
            {
                outBandwidthbps += stream.bitRate;
                ChipLogProgress(Camera, "GetBandwidthForStreams: AudioStream %u bitRate: %u bps", aStreamId, stream.bitRate);
                break;
            }
        }
    }
    return;
}

CHIP_ERROR CameraAVStreamManager::ValidateVideoStreamID(uint16_t videoStreamId)
{
    const std::vector<VideoStreamStruct> & allocatedVideoStreams = GetCameraAVStreamManagementCluster()->GetAllocatedVideoStreams();

    // Check if the videoStreamId exists in allocated streams
    for (const auto & stream : allocatedVideoStreams)
    {
        if (stream.videoStreamID == videoStreamId)
        {
            ChipLogProgress(Camera, "Video stream ID %u is valid and allocated", videoStreamId);
            return CHIP_NO_ERROR;
        }
    }

    ChipLogError(Camera, "Video stream ID %u not found in allocated video streams", videoStreamId);
    return CHIP_ERROR_INVALID_ARGUMENT;
}

CHIP_ERROR CameraAVStreamManager::ValidateAudioStreamID(uint16_t audioStreamId)
{
    const std::vector<AudioStreamStruct> & allocatedAudioStreams = GetCameraAVStreamManagementCluster()->GetAllocatedAudioStreams();

    // Check if the audioStreamId exists in allocated streams
    for (const auto & stream : allocatedAudioStreams)
    {
        if (stream.audioStreamID == audioStreamId)
        {
            ChipLogProgress(Camera, "Audio stream ID %u is valid and allocated", audioStreamId);
            return CHIP_NO_ERROR;
        }
    }

    ChipLogError(Camera, "Audio stream ID %u not found in allocated audio streams", audioStreamId);
    return CHIP_ERROR_INVALID_ARGUMENT;
}

CHIP_ERROR CameraAVStreamManager::ValidateVideoStreams(const std::vector<uint16_t> & videoStreams)
{
    const std::vector<VideoStreamStruct> & allocatedVideoStreams = GetCameraAVStreamManagementCluster()->GetAllocatedVideoStreams();

    // Check if each videoStreamId exists in allocated streams
    for (uint16_t videoStreamId : videoStreams)
    {
        bool found = false;
        for (const auto & stream : allocatedVideoStreams)
        {
            if (stream.videoStreamID == videoStreamId)
            {
                ChipLogProgress(Camera, "Video stream ID %u is valid and allocated", videoStreamId);
                found = true;
                break;
            }
        }
        if (!found)
        {
            ChipLogError(Camera, "Video stream ID %u not found in allocated video streams", videoStreamId);
            return CHIP_ERROR_INVALID_ARGUMENT;
        }
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR CameraAVStreamManager::ValidateAudioStreams(const std::vector<uint16_t> & audioStreams)
{
    const std::vector<AudioStreamStruct> & allocatedAudioStreams = GetCameraAVStreamManagementCluster()->GetAllocatedAudioStreams();

    // Check if each audioStreamId exists in allocated streams
    for (uint16_t audioStreamId : audioStreams)
    {
        bool found = false;
        for (const auto & stream : allocatedAudioStreams)
        {
            if (stream.audioStreamID == audioStreamId)
            {
                ChipLogProgress(Camera, "Audio stream ID %u is valid and allocated", audioStreamId);
                found = true;
                break;
            }
        }
        if (!found)
        {
            ChipLogError(Camera, "Audio stream ID %u not found in allocated audio streams", audioStreamId);
            return CHIP_ERROR_INVALID_ARGUMENT;
        }
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR CameraAVStreamManager::IsHardPrivacyModeActive(bool & isActive)
{
    // Check privacy mode attributes
    isActive = GetCameraAVStreamManagementCluster()->GetHardPrivacyModeOn();
    return CHIP_NO_ERROR;
}

CHIP_ERROR CameraAVStreamManager::IsSoftRecordingPrivacyModeActive(bool & isActive)
{
    // Check privacy mode attributes
    isActive = GetCameraAVStreamManagementCluster()->GetSoftRecordingPrivacyModeEnabled();
    return CHIP_NO_ERROR;
}

CHIP_ERROR CameraAVStreamManager::IsSoftLivestreamPrivacyModeActive(bool & isActive)
{
    // Check privacy mode attributes
    isActive = GetCameraAVStreamManagementCluster()->GetSoftLivestreamPrivacyModeEnabled();
    return CHIP_NO_ERROR;
}

CHIP_ERROR CameraAVStreamManager::SetHardPrivacyModeOn(bool hardPrivacyMode)
{
    return GetCameraAVStreamManagementCluster()->SetHardPrivacyModeOn(hardPrivacyMode);
}

bool CameraAVStreamManager::HasAllocatedVideoStreams()
{
    const std::vector<VideoStreamStruct> & allocatedVideoStreams = GetCameraAVStreamManagementCluster()->GetAllocatedVideoStreams();
    return !allocatedVideoStreams.empty();
}

bool CameraAVStreamManager::HasAllocatedAudioStreams()
{
    const std::vector<AudioStreamStruct> & allocatedAudioStreams = GetCameraAVStreamManagementCluster()->GetAllocatedAudioStreams();
    return !allocatedAudioStreams.empty();
}

Protocols::InteractionModel::Status CameraAVStreamManager::VideoStreamAllocate(const VideoStreamStruct & allocateArgs,
                                                                               uint16_t & outStreamID)
{
    outStreamID                                 = kInvalidStreamID;
    bool isRequestSupportedByAnyAvailableStream = false;

    // Check if allocation request can be supported
    for (const auto & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
    {
        if (stream.IsCompatible(allocateArgs))
        {
            isRequestSupportedByAnyAvailableStream = true;
            break;
        }
    }

    if (!isRequestSupportedByAnyAvailableStream)
    {
        return Status::DynamicConstraintError;
    }

    // Try to reuse an allocated stream
    std::optional<uint16_t> reusableStreamId = GetCameraAVStreamManagementCluster()->GetReusableVideoStreamId(allocateArgs);

    if (reusableStreamId.has_value())
    {
        // Found a stream that can be reused
        outStreamID = reusableStreamId.value();
        ChipLogProgress(Camera, "Matching pre-allocated stream with ID: %d exists", outStreamID);
        return Status::Success;
    }

    // Try to find an unused compatible available stream
    for (auto & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
    {
        if (!stream.isAllocated && stream.IsCompatible(allocateArgs))
        {
            uint32_t candidateEncodedPixelRate =
                allocateArgs.maxFrameRate * allocateArgs.maxResolution.height * allocateArgs.maxResolution.width;
            bool encoderRequired = true;
            if (!GetCameraAVStreamManagementCluster()->IsResourceAvailableForStreamAllocation(candidateEncodedPixelRate,
                                                                                              encoderRequired))
            {
                return Status::ResourceExhausted;
            }
            stream.isAllocated = true;
            outStreamID        = stream.videoStreamParams.videoStreamID;

            // Set the default viewport on the newly allocated stream
            mCameraDeviceHAL->GetCameraHALInterface().SetViewport(stream, mCameraDeviceHAL->GetCameraHALInterface().GetViewport());

            // Inform DPTZ that there's an allocated stream
            mCameraDeviceHAL->GetCameraAVSettingsUserLevelMgmtDelegate().VideoStreamAllocated(outStreamID);

            // Set the current frame rate attribute from HAL
            SyncCurrentFrameRateFromHAL();

            return Status::Success;
        }
    }

    // No compatible stream available for use.
    return Status::ResourceExhausted;
}

void CameraAVStreamManager::OnVideoStreamAllocated(const VideoStreamStruct & allocatedStream, StreamAllocationAction action)
{
    switch (action)
    {
    case StreamAllocationAction::kNewAllocation:
        ChipLogProgress(Camera, "Starting new video stream with ID: %u", allocatedStream.videoStreamID);
        mCameraDeviceHAL->GetCameraHALInterface().StartVideoStream(allocatedStream);

        // Set the current frame rate attribute from HAL once stream has started
        SyncCurrentFrameRateFromHAL();
        break;

    case StreamAllocationAction::kModification:
        // Find the stream and restart it with new parameters
        for (VideoStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
        {
            if (stream.videoStreamParams.videoStreamID == allocatedStream.videoStreamID && stream.isAllocated)
            {
                // For modifications, we always stop and restart the stream to ensure new parameters are applied
                ChipLogProgress(Camera, "Restarting video stream with ID: %u due to modifications", allocatedStream.videoStreamID);
                mCameraDeviceHAL->GetCameraHALInterface().StopVideoStream(allocatedStream.videoStreamID);
                mCameraDeviceHAL->GetCameraHALInterface().StartVideoStream(allocatedStream);
                SyncCurrentFrameRateFromHAL();
                break;
            }
        }
        break;

    case StreamAllocationAction::kReuse:
        for (VideoStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
        {
            if (stream.videoStreamParams.videoStreamID == allocatedStream.videoStreamID && stream.isAllocated)
            {
                if (stream.videoContext == nullptr)
                {
                    ChipLogProgress(Camera, "Restarting inactive allocated video stream with ID: %u on reuse",
                                    allocatedStream.videoStreamID);
                    mCameraDeviceHAL->GetCameraHALInterface().StartVideoStream(allocatedStream);
                    SyncCurrentFrameRateFromHAL();
                }
                else
                {
                    ChipLogProgress(Camera, "Reusing existing video stream with ID: %u without changes",
                                    allocatedStream.videoStreamID);
                }
                break;
            }
        }
        break;
    }
}

Protocols::InteractionModel::Status CameraAVStreamManager::VideoStreamModify(const uint16_t streamID,
                                                                             const chip::Optional<bool> waterMarkEnabled,
                                                                             const chip::Optional<bool> osdEnabled)
{
    for (VideoStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
    {
        if (stream.videoStreamParams.videoStreamID == streamID && stream.isAllocated)
        {
            // TODO: Link with HAL APIs to return error
            if (waterMarkEnabled.HasValue())
            {
                stream.videoStreamParams.watermarkEnabled = waterMarkEnabled;
            }
            if (osdEnabled.HasValue())
            {
                stream.videoStreamParams.OSDEnabled = osdEnabled;
            }
            ChipLogError(Camera, "Modified video stream with ID: %d", streamID);
            return Status::Success;
        }
    }

    ChipLogError(Camera, "Allocated video stream with ID: %d not found", streamID);

    return Status::NotFound;
}

Protocols::InteractionModel::Status CameraAVStreamManager::VideoStreamDeallocate(const uint16_t streamID)
{
    for (VideoStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
    {
        if (stream.videoStreamParams.videoStreamID == streamID && stream.isAllocated)
        {
            // Stop the video stream
            mCameraDeviceHAL->GetCameraHALInterface().StopVideoStream(streamID);
            SyncCurrentFrameRateFromHAL();

            stream.isAllocated = false;

            mCameraDeviceHAL->GetCameraAVSettingsUserLevelMgmtDelegate().VideoStreamDeallocated(streamID);

            return Status::Success;
        }
    }

    ChipLogError(Camera, "Allocated video stream with ID: %d not found internally", streamID);

    return Status::NotFound;
}

Protocols::InteractionModel::Status CameraAVStreamManager::AudioStreamAllocate(const AudioStreamStruct & allocateArgs,
                                                                               uint16_t & outStreamID)
{
    outStreamID = kInvalidStreamID;

    for (AudioStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableAudioStreams())
    {
        if (stream.IsCompatible(allocateArgs))
        {
            outStreamID = stream.audioStreamParams.audioStreamID;
            if (!stream.isAllocated)
            {
                stream.isAllocated = true;

                // Start the audio stream from HAL for serving.
                mCameraDeviceHAL->GetCameraHALInterface().StartAudioStream(outStreamID);

                return Status::Success;
            }
            else
            {
                ChipLogProgress(Camera, "Matching pre-allocated stream with ID: %d exists", outStreamID);
            }
            return Status::Success;
        }
    }

    return Status::DynamicConstraintError;
}

Protocols::InteractionModel::Status CameraAVStreamManager::AudioStreamDeallocate(const uint16_t streamID)
{
    for (AudioStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableAudioStreams())
    {
        if (stream.audioStreamParams.audioStreamID == streamID && stream.isAllocated)
        {
            // Stop the audio stream
            mCameraDeviceHAL->GetCameraHALInterface().StopAudioStream(streamID);

            stream.isAllocated = false;

            return Status::Success;
        }
    }

    ChipLogError(Camera, "Allocated audio stream with ID: %d not found internally", streamID);

    return Status::NotFound;
}

Protocols::InteractionModel::Status CameraAVStreamManager::SnapshotStreamAllocate(const SnapshotStreamAllocateArgs & allocateArgs,
                                                                                  uint16_t & outStreamID)
{
    outStreamID                                 = kInvalidStreamID;
    bool isRequestSupportedByAnyAvailableStream = false;

    // Check if allocation request can be supported
    for (const auto & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableSnapshotStreams())
    {
        if (stream.IsCompatible(allocateArgs))
        {
            isRequestSupportedByAnyAvailableStream = true;
            break;
        }
    }

    if (!isRequestSupportedByAnyAvailableStream)
    {
        return Status::DynamicConstraintError;
    }

    // Try to reuse an allocated stream.
    std::optional<uint16_t> reusableStreamId = GetCameraAVStreamManagementCluster()->GetReusableSnapshotStreamId(allocateArgs);

    if (reusableStreamId.has_value())
    {
        // Found a stream that can be reused
        outStreamID = reusableStreamId.value();
        ChipLogProgress(Camera, "Matching pre-allocated stream with ID: %d exists", outStreamID);

        for (SnapshotStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableSnapshotStreams())
        {
            if (stream.snapshotStreamParams.snapshotStreamID == outStreamID && stream.isAllocated)
            {
                const VideoResolutionStruct origMinResolution = stream.snapshotStreamParams.minResolution;
                const VideoResolutionStruct origMaxResolution = stream.snapshotStreamParams.maxResolution;

                stream.snapshotStreamParams.minResolution.width =
                    std::max(stream.snapshotStreamParams.minResolution.width, allocateArgs.minResolution.width);
                stream.snapshotStreamParams.minResolution.height =
                    std::max(stream.snapshotStreamParams.minResolution.height, allocateArgs.minResolution.height);
                stream.snapshotStreamParams.maxResolution.width =
                    std::min(stream.snapshotStreamParams.maxResolution.width, allocateArgs.maxResolution.width);
                stream.snapshotStreamParams.maxResolution.height =
                    std::min(stream.snapshotStreamParams.maxResolution.height, allocateArgs.maxResolution.height);

                if ((origMinResolution.width != stream.snapshotStreamParams.minResolution.width ||
                     origMinResolution.height != stream.snapshotStreamParams.minResolution.height) &&
                    stream.snapshotContext != nullptr)
                {
                    CameraError stopError  = mCameraDeviceHAL->GetCameraHALInterface().StopSnapshotStream(outStreamID);
                    CameraError startError = (stopError == CameraError::SUCCESS)
                        ? mCameraDeviceHAL->GetCameraHALInterface().StartSnapshotStream(outStreamID)
                        : stopError;
                    if (stopError != CameraError::SUCCESS || startError != CameraError::SUCCESS)
                    {
                        stream.snapshotStreamParams.minResolution = origMinResolution;
                        stream.snapshotStreamParams.maxResolution = origMaxResolution;
                        if (stream.snapshotContext == nullptr &&
                            mCameraDeviceHAL->GetCameraHALInterface().StartSnapshotStream(outStreamID) != CameraError::SUCCESS)
                        {
                            ChipLogError(Camera, "Failed to restore snapshot stream %u after failed restart", outStreamID);
                        }
                        outStreamID = kInvalidStreamID;
                        return Status::Failure;
                    }
                }
                break;
            }
        }

        return Status::Success;
    }

    uint32_t candidateEncodedPixelRate = 0;
    bool encoderRequired               = false;
    if (allocateArgs.encodedPixels)
    {
        candidateEncodedPixelRate +=
            allocateArgs.maxFrameRate * allocateArgs.maxResolution.height * allocateArgs.maxResolution.width;
        if (allocateArgs.hardwareEncoder)
        {
            encoderRequired = true;
        }
    }

    if (!GetCameraAVStreamManagementCluster()->IsResourceAvailableForStreamAllocation(candidateEncodedPixelRate, encoderRequired))
    {
        return Status::ResourceExhausted;
    }

    // If no pre-allocated stream matches, try allocating a new one.
    if (mCameraDeviceHAL->GetCameraHALInterface().AllocateSnapshotStream(allocateArgs, outStreamID) == CameraError::SUCCESS)
    {
        mCameraDeviceHAL->GetCameraHALInterface().StartSnapshotStream(outStreamID);
        return Status::Success;
    }

    // No compatible stream available for use.
    return Status::ResourceExhausted;
}

Protocols::InteractionModel::Status CameraAVStreamManager::SnapshotStreamModify(const uint16_t streamID,
                                                                                const chip::Optional<bool> waterMarkEnabled,
                                                                                const chip::Optional<bool> osdEnabled)
{
    for (SnapshotStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableSnapshotStreams())
    {
        if (stream.snapshotStreamParams.snapshotStreamID == streamID && stream.isAllocated)
        {
            // TODO: Link with HAL APIs to return error
            if (waterMarkEnabled.HasValue())
            {
                stream.snapshotStreamParams.watermarkEnabled = waterMarkEnabled;
            }
            if (osdEnabled.HasValue())
            {
                stream.snapshotStreamParams.OSDEnabled = osdEnabled;
            }
            ChipLogError(Camera, "Modified snapshot stream with ID: %d", streamID);
            return Status::Success;
        }
    }

    ChipLogError(Camera, "Allocated snapshot stream with ID: %d not found", streamID);

    return Status::NotFound;
}

Protocols::InteractionModel::Status CameraAVStreamManager::SnapshotStreamDeallocate(const uint16_t streamID)
{
    auto & availableStreams = mCameraDeviceHAL->GetCameraHALInterface().GetAvailableSnapshotStreams();
    for (auto it = availableStreams.begin(); it != availableStreams.end(); ++it)
    {
        if (it->snapshotStreamParams.snapshotStreamID == streamID && it->isAllocated)
        {
            if (it->snapshotStreamParams.referenceCount > 0)
            {
                ChipLogError(Camera, "Snapshot stream with ID: %d still in use", streamID);
                return Status::InvalidInState;
            }
            // Stop the snapshot stream for serving.
            mCameraDeviceHAL->GetCameraHALInterface().StopSnapshotStream(streamID);

            if (it != availableStreams.begin())
            {
                availableStreams.erase(it);
            }
            else
            {
                it->isAllocated = false;
            }

            return Status::Success;
        }
    }

    ChipLogError(Camera, "Allocated snapshot stream with ID: %d not found", streamID);

    return Status::NotFound;
}

void CameraAVStreamManager::OnStreamUsagePrioritiesChanged()
{
    ChipLogProgress(Camera, "Stream usage priorities changed");
    mCameraDeviceHAL->GetCameraHALInterface().SetStreamUsagePriorities(
        GetCameraAVStreamManagementCluster()->GetStreamUsagePriorities());
}

void CameraAVStreamManager::SyncAttributeToHAL(AttributeId attributeId)
{
    auto & hal    = mCameraDeviceHAL->GetCameraHALInterface();
    auto * server = GetCameraAVStreamManagementCluster();

    switch (attributeId)
    {
    case HDRModeEnabled::Id: {
        hal.SetHDRMode(server->GetHDRModeEnabled());
        break;
    }
    case SoftRecordingPrivacyModeEnabled::Id: {
        hal.SetSoftRecordingPrivacyModeEnabled(server->GetSoftRecordingPrivacyModeEnabled());
        break;
    }
    case SoftLivestreamPrivacyModeEnabled::Id: {
        hal.SetSoftLivestreamPrivacyModeEnabled(server->GetSoftLivestreamPrivacyModeEnabled());
        break;
    }
    case HardPrivacyModeOn::Id: {
        hal.SetHardPrivacyMode(server->GetHardPrivacyModeOn());
        break;
    }
    case NightVision::Id: {
        hal.SetNightVision(server->GetNightVision());
        break;
    }
    case NightVisionIllum::Id: {
        break;
    }
    case Viewport::Id: {
        hal.SetViewport(server->GetViewport());
        break;
    }
    case SpeakerMuted::Id: {
        hal.SetSpeakerMuted(server->GetSpeakerMuted());
        break;
    }
    case SpeakerVolumeLevel::Id: {
        hal.SetSpeakerVolume(server->GetSpeakerVolumeLevel());
        break;
    }
    case MicrophoneMuted::Id: {
        hal.SetMicrophoneMuted(server->GetMicrophoneMuted());
        break;
    }
    case MicrophoneVolumeLevel::Id: {
        hal.SetMicrophoneVolume(server->GetMicrophoneVolumeLevel());
        break;
    }
    case LocalVideoRecordingEnabled::Id: {
        hal.SetLocalVideoRecordingEnabled(server->GetLocalVideoRecordingEnabled());
        break;
    }
    case LocalSnapshotRecordingEnabled::Id: {
        hal.SetLocalSnapshotRecordingEnabled(server->GetLocalSnapshotRecordingEnabled());
        break;
    }
    case StatusLightEnabled::Id: {
        hal.SetStatusLightEnabled(server->GetStatusLightEnabled());
        break;
    }
    case ImageRotation::Id: {
        hal.SetImageRotation(server->GetImageRotation());
        break;
    }
    case ImageFlipHorizontal::Id: {
        hal.SetImageFlipHorizontal(server->GetImageFlipHorizontal());
        break;
    }
    case ImageFlipVertical::Id: {
        hal.SetImageFlipVertical(server->GetImageFlipVertical());
        break;
    }
    default:
        ChipLogProgress(Camera, "Unknown Attribute with AttributeId = " ChipLogFormatMEI, ChipLogValueMEI(attributeId));
    }
}

void CameraAVStreamManager::OnAttributeChanged(AttributeId attributeId)
{
    ChipLogProgress(Camera, "Attribute changed for AttributeId = " ChipLogFormatMEI, ChipLogValueMEI(attributeId));

    SyncAttributeToHAL(attributeId);

    if (attributeId == Viewport::Id)
    {
        // Propagate runtime global viewport changes to all video streams and DPTZ;
        // startup sync must not overwrite DPTZ's persisted per-stream viewports.
        const auto & viewport = GetCameraAVStreamManagementCluster()->GetViewport();
        auto & hal            = mCameraDeviceHAL->GetCameraHALInterface();
        for (VideoStream & stream : hal.GetAvailableVideoStreams())
        {
            hal.SetViewport(stream, viewport);
        }
        mCameraDeviceHAL->GetCameraAVSettingsUserLevelMgmtDelegate().DefaultViewportUpdated(viewport);
    }
}

Protocols::InteractionModel::Status CameraAVStreamManager::CaptureSnapshot(const Nullable<uint16_t> streamID,
                                                                           const VideoResolutionStruct & resolution,
                                                                           ImageSnapshot & outImageSnapshot)
{
    if (mCameraDeviceHAL->GetCameraHALInterface().CaptureSnapshot(streamID, resolution, outImageSnapshot) == CameraError::SUCCESS)
    {
        return Status::Success;
    }
    else
    {
        return Status::Failure;
    }
}

CHIP_ERROR
CameraAVStreamManager::AllocatedVideoStreamsLoaded()
{
    const std::vector<VideoStreamStruct> & persistedStreams = GetCameraAVStreamManagementCluster()->GetAllocatedVideoStreams();
    auto & halStreams                                       = mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams();

    for (auto & halStream : halStreams)
    {
        auto it = std::find_if(persistedStreams.begin(), persistedStreams.end(), [&](const VideoStreamStruct & persistedStream) {
            return persistedStream.videoStreamID == halStream.videoStreamParams.videoStreamID;
        });

        if (it != persistedStreams.end())
        {
            // Found in persisted streams, mark as allocated in HAL
            halStream.isAllocated = true;
            ChipLogProgress(Camera, "HAL Video Stream ID %u marked as allocated from persisted state.",
                            halStream.videoStreamParams.videoStreamID);

            // Signal for starting the video stream
            OnVideoStreamAllocated(*it, StreamAllocationAction::kNewAllocation);
        }
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR
CameraAVStreamManager::AllocatedAudioStreamsLoaded()
{
    const std::vector<AudioStreamStruct> & persistedStreams = GetCameraAVStreamManagementCluster()->GetAllocatedAudioStreams();
    auto & halStreams                                       = mCameraDeviceHAL->GetCameraHALInterface().GetAvailableAudioStreams();

    for (auto & halStream : halStreams)
    {
        auto it = std::find_if(persistedStreams.begin(), persistedStreams.end(), [&](const AudioStreamStruct & persistedStream) {
            return persistedStream.audioStreamID == halStream.audioStreamParams.audioStreamID;
        });

        if (it != persistedStreams.end())
        {
            // Found in persisted streams, mark as allocated in HAL
            halStream.isAllocated = true;
            ChipLogProgress(Camera, "HAL Audio Stream ID %u marked as allocated from persisted state.",
                            halStream.audioStreamParams.audioStreamID);

            // Start the audio stream from HAL for serving.
            if (mCameraDeviceHAL->GetCameraHALInterface().StartAudioStream(halStream.audioStreamParams.audioStreamID) !=
                CameraError::SUCCESS)
            {
                ChipLogError(Camera, "Failed to start HAL Audio Stream for persisted ID %u.",
                             halStream.audioStreamParams.audioStreamID);
            }
        }
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR
CameraAVStreamManager::AllocatedSnapshotStreamsLoaded()
{
    const std::vector<SnapshotStreamStruct> & persistedStreams =
        GetCameraAVStreamManagementCluster()->GetAllocatedSnapshotStreams();
    auto & halStreams = mCameraDeviceHAL->GetCameraHALInterface().GetAvailableSnapshotStreams();
    std::set<uint16_t> halStreamIds;

    // Keep a set of the streamIDs provided by HAL
    for (const auto & halStream : halStreams)
    {
        halStreamIds.insert(halStream.snapshotStreamParams.snapshotStreamID);
    }

    for (auto & halStream : halStreams)
    {
        auto it = std::find_if(persistedStreams.begin(), persistedStreams.end(), [&](const SnapshotStreamStruct & persistedStream) {
            return persistedStream.snapshotStreamID == halStream.snapshotStreamParams.snapshotStreamID;
        });

        if (it != persistedStreams.end())
        {
            // Found in persisted streams, mark as allocated in HAL
            halStream.isAllocated = true;

            ChipLogProgress(Camera, "HAL Snapshot Stream ID %u marked as allocated from persisted state.",
                            halStream.snapshotStreamParams.snapshotStreamID);

            // Start the snapshot stream for serving.
            if (mCameraDeviceHAL->GetCameraHALInterface().StartSnapshotStream(halStream.snapshotStreamParams.snapshotStreamID) !=
                CameraError::SUCCESS)
            {
                ChipLogError(Camera, "Failed to start HAL Snapshot Stream for persisted ID %u.",
                             halStream.snapshotStreamParams.snapshotStreamID);
            }
        }
    }

    // Allocate missing Persisted Streams

    for (const auto & persistedStream : persistedStreams)
    {
        if (halStreamIds.find(persistedStream.snapshotStreamID) == halStreamIds.end())
        {
            ChipLogProgress(Camera, "Persisted Snapshot Stream ID %u not found in HAL, attempting to allocate.",
                            persistedStream.snapshotStreamID);

            // Convert SnapshotStreamStruct to SnapshotStreamAllocateArgs
            CameraAVStreamManagementDelegate::SnapshotStreamAllocateArgs snapshotStreamArgs;

            snapshotStreamArgs.imageCodec       = persistedStream.imageCodec;
            snapshotStreamArgs.maxFrameRate     = persistedStream.frameRate;
            snapshotStreamArgs.minResolution    = persistedStream.minResolution;
            snapshotStreamArgs.maxResolution    = persistedStream.maxResolution;
            snapshotStreamArgs.quality          = persistedStream.quality;
            snapshotStreamArgs.encodedPixels    = persistedStream.encodedPixels;
            snapshotStreamArgs.hardwareEncoder  = persistedStream.hardwareEncoder;
            snapshotStreamArgs.watermarkEnabled = persistedStream.watermarkEnabled;
            snapshotStreamArgs.OSDEnabled       = persistedStream.OSDEnabled;

            uint16_t streamID = persistedStream.snapshotStreamID; // Use the persisted ID

            CameraError halErr = mCameraDeviceHAL->GetCameraHALInterface().AllocateSnapshotStream(snapshotStreamArgs, streamID);

            if (halErr == CameraError::SUCCESS)
            {
                ChipLogProgress(Camera, "Successfully allocated HAL Snapshot Stream for persisted ID %u.", streamID);

                // Start the snapshot stream for serving.
                if (mCameraDeviceHAL->GetCameraHALInterface().StartSnapshotStream(streamID) != CameraError::SUCCESS)
                {
                    ChipLogError(Camera, "Failed to start HAL Snapshot Stream for persisted ID %u.", streamID);
                }
            }
            else
            {
                ChipLogError(Camera, "Failed to allocate HAL Snapshot Stream for persisted ID %u. HAL Error: %d",
                             persistedStream.snapshotStreamID, static_cast<int>(halErr));
                return CHIP_ERROR_INTERNAL;
            }
        }
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR
CameraAVStreamManager::PersistentAttributesLoadedCallback()
{
    ChipLogDetail(Camera, "Successfully loaded persistent attributes");

    // Startup() does not report which keys differed from defaults,
    // so push all enabled persisted attributes to the HAL before starting streams.
    auto & hal = mCameraDeviceHAL->GetCameraHALInterface();
    struct AttributeSyncEntry
    {
        bool enabled;
        AttributeId id;
    };
    const AttributeSyncEntry attributesToSync[] = {
        { hal.GetCameraSupportsHDR(), HDRModeEnabled::Id },
        { hal.GetCameraSupportsSoftPrivacy(), SoftRecordingPrivacyModeEnabled::Id },
        { hal.GetCameraSupportsSoftPrivacy(), SoftLivestreamPrivacyModeEnabled::Id },
        { hal.GetCameraSupportsNightVision(), NightVision::Id },
        { true, Viewport::Id },
        { hal.HasSpeaker(), SpeakerMuted::Id },
        { hal.HasSpeaker(), SpeakerVolumeLevel::Id },
        { hal.HasMicrophone(), MicrophoneMuted::Id },
        { hal.HasMicrophone(), MicrophoneVolumeLevel::Id },
        { hal.HasLocalStorage(), LocalVideoRecordingEnabled::Id },
        { hal.HasLocalStorage(), LocalSnapshotRecordingEnabled::Id },
        { hal.HasStatusLight(), StatusLightEnabled::Id },
        { hal.GetCameraSupportsImageControl(), ImageRotation::Id },
        { hal.GetCameraSupportsImageControl(), ImageFlipHorizontal::Id },
        { hal.GetCameraSupportsImageControl(), ImageFlipVertical::Id },
    };
    for (const auto & entry : attributesToSync)
    {
        if (entry.enabled)
        {
            SyncAttributeToHAL(entry.id);
        }
    }
    hal.SetStreamUsagePriorities(GetCameraAVStreamManagementCluster()->GetStreamUsagePriorities());

    CHIP_ERROR err = AllocatedVideoStreamsLoaded();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Allocated video streams could not be loaded: %" CHIP_ERROR_FORMAT, err.Format());
        return err;
    }

    err = AllocatedAudioStreamsLoaded();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Allocated audio streams could not be loaded: %" CHIP_ERROR_FORMAT, err.Format());
        return err;
    }

    err = AllocatedSnapshotStreamsLoaded();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Allocated snapshot streams could not be loaded: %" CHIP_ERROR_FORMAT, err.Format());
        return err;
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR
CameraAVStreamManager::OnTransportAcquireAudioVideoStreams(const std::vector<uint16_t> & audioStreams,
                                                           const std::vector<uint16_t> & videoStreams)
{
    // Update the available audio streams in the HAL
    for (uint16_t audioStreamID : audioStreams)
    {
        for (AudioStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableAudioStreams())
        {
            if (stream.audioStreamParams.audioStreamID == audioStreamID && stream.isAllocated)
            {
                if (stream.audioStreamParams.referenceCount < UINT8_MAX)
                {
                    stream.audioStreamParams.referenceCount++;
                }
                else
                {
                    ChipLogError(Camera, "Attempted to increment audio stream %u ref count beyond max limit", audioStreamID);
                }
                break;
            }
        }

        // Update the counts in the SDK allocated stream attributes
        if (GetCameraAVStreamManagementCluster()->UpdateAudioStreamRefCount(audioStreamID, /* shouldIncrement = */ true) !=
            CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Failed to increment audio stream %u ref count in SDK", audioStreamID);
        }
    }

    // Update the available video streams in the HAL
    for (uint16_t videoStreamID : videoStreams)
    {
        for (VideoStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
        {
            if (stream.videoStreamParams.videoStreamID == videoStreamID && stream.isAllocated)
            {
                if (stream.videoContext == nullptr)
                {
                    const VideoStreamStruct * restartParams = &stream.videoStreamParams;
                    if (GetCameraAVStreamManagementCluster() != nullptr)
                    {
                        const auto & allocatedStreams = GetCameraAVStreamManagementCluster()->GetAllocatedVideoStreams();
                        auto allocIt =
                            std::find_if(allocatedStreams.begin(), allocatedStreams.end(),
                                         [videoStreamID](const VideoStreamStruct & s) { return s.videoStreamID == videoStreamID; });
                        if (allocIt != allocatedStreams.end())
                        {
                            restartParams = &(*allocIt);
                        }
                    }
                    ChipLogProgress(Camera, "Restarting inactive allocated video stream %u on transport acquire", videoStreamID);
                    mCameraDeviceHAL->GetCameraHALInterface().StartVideoStream(*restartParams);
                    SyncCurrentFrameRateFromHAL();
                }
                if (stream.videoStreamParams.referenceCount < UINT8_MAX)
                {
                    stream.videoStreamParams.referenceCount++;
                }
                else
                {
                    ChipLogError(Camera, "Attempted to increment video stream %u ref count beyond max limit", videoStreamID);
                }
                break;
            }
        }

        // Update the counts in the SDK allocated stream attributes
        if (GetCameraAVStreamManagementCluster()->UpdateVideoStreamRefCount(videoStreamID, /* shouldIncrement = */ true) !=
            CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Failed to increment video stream %u ref count in SDK", videoStreamID);
        }
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR
CameraAVStreamManager::OnTransportReleaseAudioVideoStreams(const std::vector<uint16_t> & audioStreams,
                                                           const std::vector<uint16_t> & videoStreams)
{
    // Update the available audio streams in the HAL
    for (uint16_t audioStreamID : audioStreams)
    {
        for (AudioStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableAudioStreams())
        {
            if (stream.audioStreamParams.audioStreamID == audioStreamID && stream.isAllocated)
            {
                if (stream.audioStreamParams.referenceCount > 0)
                {
                    stream.audioStreamParams.referenceCount--;
                }
                else
                {
                    ChipLogError(Camera, "Attempted to decrement audio stream %u ref count when it was already 0", audioStreamID);
                }
                break;
            }
        }

        // Update the counts in the SDK allocated stream attributes
        if (GetCameraAVStreamManagementCluster()->UpdateAudioStreamRefCount(audioStreamID, /* shouldIncrement = */ false) !=
            CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Failed to decrement audio stream %u ref count in SDK", audioStreamID);
        }
    }

    // Update the available video streams in the HAL
    for (uint16_t videoStreamID : videoStreams)
    {
        for (VideoStream & stream : mCameraDeviceHAL->GetCameraHALInterface().GetAvailableVideoStreams())
        {
            if (stream.videoStreamParams.videoStreamID == videoStreamID && stream.isAllocated)
            {
                if (stream.videoStreamParams.referenceCount > 0)
                {
                    stream.videoStreamParams.referenceCount--;
                }
                else
                {
                    ChipLogError(Camera, "Attempted to decrement video stream %u ref count when it was already 0", videoStreamID);
                }
                break;
            }
        }

        // Update the counts in the SDK allocated stream attributes
        if (GetCameraAVStreamManagementCluster()->UpdateVideoStreamRefCount(videoStreamID, /* shouldIncrement = */ false) !=
            CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Failed to decrement video stream %u ref count in SDK", videoStreamID);
        }
    }

    return CHIP_NO_ERROR;
}
