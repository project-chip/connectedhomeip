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
#include "ambient-context-sensing-manager.h"
#include "av-analysis-manager.h"
#include "camera-av-stream-manager.h"
#include "camera-avsettingsuserlevel-manager.h"
#include "camera-device-interface.h"
#include "push-av-stream-manager.h"
#include "webrtc-provider-manager.h"
#include "zone-manager.h"

#include "default-media-controller.h"
#include <lib/support/Span.h>
#include <protocols/interaction_model/StatusCode.h>

#include <gst/gst.h>
#include <map>
#include <mutex>
#include <optional>

#define STREAM_GST_DEST_IP "127.0.0.1"
#define VIDEO_STREAM_GST_DEST_PORT 5000
#define AUDIO_STREAM_GST_DEST_PORT 5001

// Camera Constraints set to typical values.
// TODO: Look into ways to fetch from hardware, if required/possible.
static constexpr uint32_t kMaxContentBufferSizeBytes = 4096;
static constexpr uint32_t kMaxNetworkBandwidthbps    = 128000000; // 128 Mbps
static constexpr uint8_t kMaxConcurrentEncoders      = 1;
static constexpr uint8_t kSpeakerMinLevel            = 1;
static constexpr uint8_t kSpeakerMaxLevel            = 254;       // Spec constraint
static constexpr uint8_t kSpeakerMaxChannelCount     = 8;         // Same as Microphone
static constexpr uint32_t kMaxEncodedPixelRate       = 248832000; // 1080p at 120fps(1920 * 1080 * 120)
static constexpr uint8_t kMicrophoneMinLevel         = 1;
static constexpr uint8_t kMicrophoneMaxLevel         = 254;  // Spec constraint
static constexpr uint8_t kMicrophoneMaxChannelCount  = 8;    // Spec Constraint in AudioStreamAllocate
static constexpr uint16_t kMinResolutionWidth        = 640;  // 360p resolution
static constexpr uint16_t kMinResolutionHeight       = 360;  // 360p resolution
static constexpr uint16_t k720pResolutionWidth       = 1280; // 720p resolution
static constexpr uint16_t k720pResolutionHeight      = 720;  // 720p resolution
static constexpr uint16_t kMaxResolutionWidth        = 1920; // 1080p resolution
static constexpr uint16_t kMaxResolutionHeight       = 1080; // 1080p resolution
static constexpr uint16_t kSnapshotStreamFrameRate   = 30;
static constexpr uint16_t kMaxVideoFrameRate         = 120;
static constexpr uint16_t k60fpsVideoFrameRate       = 60;
static constexpr uint16_t k30fpsVideoFrameRate       = 30;
static constexpr uint16_t kMinVideoFrameRate         = 15;
static constexpr uint32_t kMinBitRateBps             = 500000;  // 500 kbps
static constexpr uint32_t kMaxBitRateBps             = 2000000; // 2 mbps
static constexpr uint32_t kKeyFrameIntervalMsec      = 4000;    // 4 sec; recommendation from Spec
static constexpr uint16_t kVideoSensorWidthPixels    = 1920;    // 1080p resolution
static constexpr uint16_t kVideoSensorHeightPixels   = 1080;    // 1080p resolution
static constexpr uint16_t kMinImageRotation          = 0;
static constexpr uint16_t kMaxImageRotation          = 359; // Spec constraint
static constexpr uint8_t kMaxZones                   = 10;  // Spec has min 1
static constexpr uint8_t kMaxUserDefinedZones        = 10;  // Spec has min 5
static constexpr uint8_t kSensitivityMax             = 10;  // Spec has 2 to 10
static constexpr uint8_t kMaxAnalysisStreams         = 8;   // Spec max is 255

// StreamIDs typically start from 0 and monotonically increase. Setting
// Invalid value to a large and practically unused value.
static constexpr uint16_t kInvalidStreamID = 65500;
#define INVALID_SPKR_LEVEL (0)

namespace Camera {

#if defined(__APPLE__)
constexpr const char * kDefaultVideoDevicePath = "";
#else
constexpr const char * kDefaultVideoDevicePath = "/dev/video0";
#endif

// Camera defined constants for Pan, Tilt, Zoom bounding values
constexpr int16_t kMinPanValue  = -90;
constexpr int16_t kMaxPanValue  = 90;
constexpr int16_t kMinTiltValue = -90;
constexpr int16_t kMaxTiltValue = 90;
constexpr uint8_t kMaxZoomValue = 75;

// Camera defined set of supported detectable ambient contexts; for the purposes of the app this is limited to package
// detection
static const std::vector<chip::app::Clusters::Descriptor::Structs::SemanticTagStruct::Type> kSupportedAmbientContexts = {
    { std::nullopt, static_cast<uint8_t>(0x49), static_cast<uint8_t>(0x0B),
      chip::MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>(chip::CharSpan::fromCharString("Object.Package"))) },
    { std::nullopt, static_cast<uint8_t>(0x4B), static_cast<uint8_t>(0x08),
      chip::MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>(chip::CharSpan::fromCharString("Activity.Delivery"))) },
    { std::nullopt, static_cast<uint8_t>(0x4B), static_cast<uint8_t>(0x09),
      chip::MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>(chip::CharSpan::fromCharString("Activity.Retrieval"))) }
};

/**
 * Examples of other ambient contexts for illustrative purposes only, note that _span requires that you are within the chip
namespace
 * Person
    { .namespaceID = static_cast<uint8_t>(0x49),
      .tag         = static_cast<uint8_t>(0x03),
      .label       = MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>("Object.Person"_span)) }
 * Pet, Dog, Cat
    {{ .namespaceID = static_cast<uint8_t>(0x49),
       .tag         = static_cast<uint8_t>(0x05),
       .label       = MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>("Object.Pet"_span)) },
     { .namespaceID = static_cast<uint8_t>(0x49),
       .tag         = static_cast<uint8_t>(0x06),
       .label       = MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>("Object.Dog"_span)) },
     { .namespaceID = static_cast<uint8_t>(0x49),
       .tag         = static_cast<uint8_t>(0x07),
       .label       = MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>("Object.Cat"_span)) }}
 * Package delivery and retrieval
    {{ .namespaceID = static_cast<uint8_t>(0x4B),
       .tag         = static_cast<uint8_t>(0x08),
       .label       = MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>("Activity.PackageDelivery"_span)) },
     { .namespaceID = static_cast<uint8_t>(0x4B),
       .tag         = static_cast<uint8_t>(0x09),
       .label       = MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>("Activity.PackageRetrieval"_span)) }}
**/

class CameraDevice : public CameraDeviceInterface, public CameraDeviceInterface::CameraHALInterface
{
public:
    chip::app::Clusters::WebRTCTransportProvider::Delegate & GetWebRTCProviderDelegate() override;
    void
    SetWebRTCTransportProvider(chip::app::Clusters::WebRTCTransportProvider::WebRTCTransportProviderCluster * provider) override;
    chip::app::Clusters::CameraAvStreamManagement::CameraAVStreamManagementDelegate & GetCameraAVStreamMgmtDelegate() override;
    chip::app::Clusters::CameraAvStreamManagement::CameraAVStreamController & GetCameraAVStreamMgmtController() override;
    chip::app::Clusters::CameraAvSettingsUserLevelManagementDelegate & GetCameraAVSettingsUserLevelMgmtDelegate() override;
    chip::app::Clusters::PushAvStreamTransportDelegate & GetPushAVTransportDelegate() override;
    chip::app::Clusters::ZoneManagement::Delegate & GetZoneManagementDelegate() override;
    chip::app::Clusters::AvAnalysisDelegate & GetAVAnalysisDelegate() override;
    chip::app::Clusters::AvAnalysis::AvAnalysisManager & GetAVAnalysisManager() { return mAVAnalysisManager; }
    chip::app::Clusters::AmbientContextSensing::AmbientContextSensingDelegate & GetAmbientContextSensingDelegate() override;

    MediaController & GetMediaController() override;

    CameraDevice();
    ~CameraDevice();

    CameraDeviceInterface::CameraHALInterface & GetCameraHALInterface() override { return *this; }

    void Init();
    void Shutdown();

    // HAL interface impl
    CameraError InitializeCameraDevice() override;

    CameraError InitializeStreams() override;

    CameraError CaptureSnapshot(const chip::app::DataModel::Nullable<uint16_t> streamID, const VideoResolutionStruct & resolution,
                                ImageSnapshot & outImageSnapshot) override;

    CameraError StartVideoStream(const VideoStreamStruct & allocatedStream) override;

    // Stop video stream
    CameraError StopVideoStream(uint16_t streamID) override;

    // Start audio stream
    CameraError StartAudioStream(uint16_t streamID) override;

    // Stop audio stream
    CameraError StopAudioStream(uint16_t streamID) override;

    // Allocate snapshot stream
    CameraError AllocateSnapshotStream(
        const chip::app::Clusters::CameraAvStreamManagement::CameraAVStreamManagementDelegate::SnapshotStreamAllocateArgs & args,
        uint16_t & outStreamID) override;

    // Start snapshot stream
    CameraError StartSnapshotStream(uint16_t streamID) override;

    // Stop snapshot stream
    CameraError StopSnapshotStream(uint16_t streamID) override;

    uint8_t GetMaxConcurrentEncoders() override;

    uint32_t GetMaxEncodedPixelRate() override;

    VideoSensorParamsStruct & GetVideoSensorParams() override;

    bool GetCameraSupportsHDR() override;

    bool GetCameraSupportsNightVision() override;

    bool GetNightVisionUsesInfrared() override;

    bool GetCameraSupportsWatermark() override;

    bool GetCameraSupportsOSD() override;

    bool GetCameraSupportsSoftPrivacy() override;

    bool GetCameraSupportsImageControl() override;

    VideoResolutionStruct & GetMinViewport() override;

    std::vector<RateDistortionTradeOffStruct> & GetRateDistortionTradeOffPoints() override;

    uint32_t GetMaxContentBufferSize() override;

    AudioCapabilitiesStruct & GetMicrophoneCapabilities() override;

    AudioCapabilitiesStruct & GetSpeakerCapabilities() override;

    std::vector<SnapshotCapabilitiesStruct> & GetSnapshotCapabilities() override;

    uint32_t GetMaxNetworkBandwidth() override;

    uint16_t GetCurrentFrameRate() override;

    CameraError SetHDRMode(bool hdrMode) override;
    bool GetHDRMode() override { return mHDREnabled; }

    CameraError SetHardPrivacyMode(bool hardPrivacyMode) override;
    bool GetHardPrivacyMode() override { return mHardPrivacyModeOn; }

    CameraError SetNightVision(chip::app::Clusters::CameraAvStreamManagement::TriStateAutoEnum nightVision) override;
    chip::app::Clusters::CameraAvStreamManagement::TriStateAutoEnum GetNightVision() override { return mNightVision; }

    std::vector<StreamUsageEnum> & GetSupportedStreamUsages() override;

    std::vector<StreamUsageEnum> & GetStreamUsagePriorities() override { return mStreamUsagePriorities; }
    CameraError SetStreamUsagePriorities(std::vector<StreamUsageEnum> streamUsagePriorities) override;

    // Sets the Default Camera Viewport
    CameraError SetViewport(const chip::app::Clusters::Globals::Structs::ViewportStruct::Type & viewPort) override;
    const chip::app::Clusters::Globals::Structs::ViewportStruct::Type & GetViewport() override { return mViewport; }

    /**
     * Sets the Viewport for a specific stream. The implementation of this HAL API is responsible
     * for updating the stream identified with the provided viewport. The invoker of this
     * API shall have already ensured that the provided viewport conforms to the specification
     * requirements on size and aspect ratio.
     *
     * @param stream   the currently allocated video stream on which the viewport is being set
     * @param viewport the viewport to be set on the stream
     */
    CameraError SetViewport(VideoStream & stream,
                            const chip::app::Clusters::Globals::Structs::ViewportStruct::Type & viewport) override;

    // Get/Set SoftRecordingPrivacyMode.
    CameraError SetSoftRecordingPrivacyModeEnabled(bool softRecordingPrivacyMode) override;
    bool GetSoftRecordingPrivacyModeEnabled() override { return mSoftRecordingPrivacyModeEnabled; }

    // Get/Set SoftLivestreamPrivacyMode.
    CameraError SetSoftLivestreamPrivacyModeEnabled(bool softLivestreamPrivacyMode) override;
    bool GetSoftLivestreamPrivacyModeEnabled() override { return mSoftLivestreamPrivacyModeEnabled; }

    // Currently, defaulting to supporting hard privacy switch.
    bool HasHardPrivacySwitch() override { return true; }

    // Currently, defaulting to supporting speaker.
    bool HasSpeaker() override { return true; }

    // Mute/Unmute speaker.
    CameraError SetSpeakerMuted(bool muteSpeaker) override;
    bool GetSpeakerMuted() override { return mSpeakerMuted; }

    // Get/Set speaker volume level.
    CameraError SetSpeakerVolume(uint8_t speakerVol) override;
    uint8_t GetSpeakerVolume() override { return mSpeakerVol; }

    // Get the speaker max and min levels.
    uint8_t GetSpeakerMaxLevel() override { return mSpeakerMaxLevel; }
    uint8_t GetSpeakerMinLevel() override { return mSpeakerMinLevel; }

    // Does camera have a microphone
    bool HasMicrophone() override { return true; }

    // Mute/Unmute microphone.
    CameraError SetMicrophoneMuted(bool muteMicrophone) override;
    bool GetMicrophoneMuted() override { return mMicrophoneMuted; }

    // Set microphone volume level.
    CameraError SetMicrophoneVolume(uint8_t microphoneVol) override;
    uint8_t GetMicrophoneVolume() override { return mMicrophoneVol; }

    // Get the microphone max and min levels.
    uint8_t GetMicrophoneMaxLevel() override { return mMicrophoneMaxLevel; }
    uint8_t GetMicrophoneMinLevel() override { return mMicrophoneMinLevel; }

    // Get/Set image control attributes
    CameraError SetImageRotation(uint16_t imageRotation) override;
    uint16_t GetImageRotation() override { return mImageRotation; }

    CameraError SetImageFlipHorizontal(bool imageFlipHorizontal) override;
    bool GetImageFlipHorizontal() override { return mImageFlipHorizontal; }

    CameraError SetImageFlipVertical(bool imageFlipVertical) override;
    bool GetImageFlipVertical() override { return mImageFlipVertical; }

    // Does camera have local storage
    bool HasLocalStorage() override { return true; }

    // Set/Get LocalVideoRecordingEnabled
    CameraError SetLocalVideoRecordingEnabled(bool localVideoRecordingEnabled) override;
    bool GetLocalVideoRecordingEnabled() override { return mLocalVideoRecordingEnabled; }

    // Set/Get LocalSnapshotRecordingEnabled
    CameraError SetLocalSnapshotRecordingEnabled(bool localSnapshotRecordingEnabled) override;
    bool GetLocalSnapshotRecordingEnabled() override { return mLocalSnapshotRecordingEnabled; }

    // Does camera have a status light
    bool HasStatusLight() override { return true; }

    // Set/Get StatusLightEnabled
    CameraError SetStatusLightEnabled(bool statusLightEnabled) override;
    bool GetStatusLightEnabled() override { return mStatusLightEnabled; }

    int16_t GetPanMin() override;

    int16_t GetPanMax() override;

    int16_t GetTiltMin() override;

    int16_t GetTiltMax() override;

    uint8_t GetZoomMax() override;

    uint8_t GetMaxZones() override { return kMaxZones; }

    uint8_t GetMaxUserDefinedZones() override { return kMaxUserDefinedZones; }

    uint8_t GetSensitivityMax() override { return kSensitivityMax; }

    uint8_t GetDetectionSensitivity() override { return mDetectionSensitivity; }

    size_t GetPreRollBufferSize();

    int64_t GetMinKeyframeIntervalMs();

    CameraError SetDetectionSensitivity(uint8_t aSensitivity) override;

    CameraError CreateZoneTrigger(const chip::app::Clusters::ZoneManagement::ZoneTriggerControlStruct & zoneTrigger) override;

    CameraError UpdateZoneTrigger(const chip::app::Clusters::ZoneManagement::ZoneTriggerControlStruct & zoneTrigger) override;

    CameraError RemoveZoneTrigger(uint16_t zoneId) override;

    CameraError SetPrivacyZone(uint16_t zoneId,
                               const chip::app::Clusters::ZoneManagement::TwoDCartesianZoneStorage & zone) override;

    CameraError RemovePrivacyZone(uint16_t zoneId) override;

    CameraError ClearPrivacyZones() override;

    // Applies the privacy zones to a raw I420 frame captured at captureSteadyTimeNs.
    // - Captured before the last privacy mode turned off: skips the mask, clears outGeneration, returns true. Caller drops it.
    // - Otherwise: masks the zones, sets outGeneration to the zone generation used, returns true.
    // - Masking failed: returns false. Caller drops the frame.
    bool ApplyPrivacyMaskToI420Buffer(GstPad * pad, GstBuffer * buffer, int64_t captureSteadyTimeNs,
                                      std::optional<uint64_t> & outGeneration);

    uint64_t GetPrivacyZoneGeneration() const;

    // Passes an encoded frame to the media controller. Drops it if:
    // - it was masked with an older privacy zone generation than the current one, or
    // - it was captured before the last privacy mode turned off.
    // captureSteadyTimeNs is 0 when the capture time is unknown.
    void DistributeVideoIfCurrentGeneration(const uint8_t * data, size_t size, uint16_t videoStreamID, int64_t timestamp,
                                            uint64_t bufferGen, int64_t captureSteadyTimeNs);

    void DistributeAudioIfCapturedAfterPrivacy(const uint8_t * data, size_t size, uint16_t audioStreamID, int64_t timestamp,
                                               int64_t captureSteadyTimeNs);

    bool GetCameraSupportsPerZoneDetect() override { return true; }
    bool IsValidAnalysisZone(uint16_t zoneId) override;

    CameraError SetPan(int16_t aPan) override;
    CameraError SetTilt(int16_t aTilt) override;
    CameraError SetZoom(uint8_t aZoom) override;
    CameraError SetPhysicalPTZ(chip::Optional<int16_t> aPan, chip::Optional<int16_t> aTilt, chip::Optional<uint8_t> aZoom) override;

    std::vector<VideoStream> & GetAvailableVideoStreams() override { return mVideoStreams; }

    std::vector<AudioStream> & GetAvailableAudioStreams() override { return mAudioStreams; }

    std::vector<SnapshotStream> & GetAvailableSnapshotStreams() override { return mSnapshotStreams; }

    void SetVideoDevicePath(const std::string & path) { mVideoDevicePath = path; }

    void HandleSimulatedZoneTriggeredEvent(const std::vector<uint16_t> & zoneIds);

    void HandleSimulatedZoneStoppedEvent(uint16_t zoneId);

    void HandleSimulatedAmbientContextTriggeredEvent(uint8_t namespaceId, uint8_t tagId, std::vector<uint16_t> zoneIds,
                                                     uint16_t identifiedContextId);

    uint8_t GetMaxAnalysisStreams() override { return mMaxAnalysisStreams; }
    std::vector<chip::app::Clusters::Descriptor::Structs::SemanticTagStruct::Type> GetSupportedAmbientContexts() override;

    // Audio playback pipeline methods
    CameraError StartAudioPlaybackStream();
    CameraError StopAudioPlaybackStream();

    int64_t ComputeVideoStreamPtsMs(uint16_t videoStreamID, GstClockTime rawPts);
    int64_t ComputeAudioStreamPtsMs(uint16_t audioStreamID, GstClockTime rawPts);
    void HandleCapturePipelineRuntimeError(GstElement * faultedPipeline);
    void HandleBranchRuntimeError(GstElement * faultedPipeline, GstElement * faultedBranch);

private:
    std::string mVideoDevicePath = kDefaultVideoDevicePath;
    std::vector<VideoStream> mVideoStreams;       // Vector to hold available video streams
    std::vector<AudioStream> mAudioStreams;       // Vector to hold available audio streams
    std::vector<SnapshotStream> mSnapshotStreams; // Vector to hold available snapshot streams

    void InitializeVideoStreams();
    void InitializeAudioStreams();
    void InitializeSnapshotStreams();

    bool AddSnapshotStream(const chip::app::Clusters::CameraAvStreamManagement::CameraAVStreamManager::SnapshotStreamAllocateArgs &
                               snapshotStreamAllocateArgs,
                           uint16_t & outStreamID);

    GstElement * CreateCameraCapturePipeline(const std::string & device, CameraError & error);
    GstElement * CreateVideoBranchBin(uint16_t streamID, int width, int height, int framerate, uint32_t maxBitRateBps,
                                      uint16_t keyFrameIntervalMs, CameraError & error);
    GstElement * CreateSnapshotBranchBin(uint16_t streamID, int width, int height, int quality, int frameRate, CameraError & error);
    CameraError AttachStreamBranch(GstElement * branchBin, CameraError startFailedError);
    CameraError DetachStreamBranch(GstElement * branchBin, CameraError stopFailedError);
    bool HasActiveStreamBranches() const;
    CameraError StopCameraCapturePipeline(CameraError stopFailedError = CameraError::SUCCESS);
    void UpdateCurrentVideoFrameRate();
    void RestartVideoStreamAfterFault(uint16_t streamID);

    GstElement * CreateAudioPipeline(const std::string & device, int channels, int sampleRate, int bitRate, CameraError & error);
    GstElement * CreateAudioPlaybackPipeline(CameraError & error);

    bool MatchClosestSnapshotParams(const VideoResolutionStruct & requested, VideoResolutionStruct & outResolution,
                                    chip::app::Clusters::CameraAvStreamManagement::ImageCodecEnum & outCodec);

    // Various cluster server delegates
    chip::app::Clusters::WebRTCTransportProvider::WebRTCProviderManager mWebRTCProviderManager;
    chip::app::Clusters::CameraAvStreamManagement::CameraAVStreamManager mCameraAVStreamManager;
    chip::app::Clusters::PushAvStreamTransport::PushAvStreamTransportManager mPushAVTransportManager;
    chip::app::Clusters::CameraAvSettingsUserLevelManagement::CameraAVSettingsUserLevelManager mCameraAVSettingsUserLevelManager;
    chip::app::Clusters::ZoneManagement::ZoneManager mZoneManager;
    chip::app::Clusters::AvAnalysis::AvAnalysisManager mAVAnalysisManager;
    chip::app::Clusters::AmbientContextSensing::AmbientContextSensingManager mAmbientContextSensingManager;

    DefaultMediaController mMediaController;

    int16_t mPan  = chip::app::Clusters::CameraAvSettingsUserLevelManagement::kDefaultPan;
    int16_t mTilt = chip::app::Clusters::CameraAvSettingsUserLevelManagement::kDefaultTilt;
    uint8_t mZoom = chip::app::Clusters::CameraAvSettingsUserLevelManagement::kDefaultZoom;
    // Use a standard 1080p aspect ratio
    chip::app::Clusters::Globals::Structs::ViewportStruct::Type mViewport = { 0, 0, 1920, 1080 };
    uint16_t mCurrentVideoFrameRate                                       = 0;
    std::map<uint16_t, uint16_t> mActiveVideoStreamFrameRates;
    // Parameters of each video stream's last start, used to restart it once after a runtime error.
    struct VideoStreamRestartState
    {
        VideoStreamStruct params;
        uint8_t restarts = 0; // automatic restarts since the last client-initiated start
    };
    std::map<uint16_t, VideoStreamRestartState> mVideoStreamRestartStates;
    bool mHDREnabled        = false;
    bool mSpeakerMuted      = false;
    bool mMicrophoneMuted   = false;
    bool mHardPrivacyModeOn = false;
    chip::app::Clusters::CameraAvStreamManagement::TriStateAutoEnum mNightVision =
        chip::app::Clusters::CameraAvStreamManagement::TriStateAutoEnum::kOff;
    bool mSoftRecordingPrivacyModeEnabled  = false;
    bool mSoftLivestreamPrivacyModeEnabled = false;
    uint8_t mSpeakerVol                    = kSpeakerMinLevel;
    uint8_t mSpeakerMinLevel               = kSpeakerMinLevel;
    uint8_t mSpeakerMaxLevel               = kSpeakerMaxLevel;
    uint8_t mMicrophoneVol                 = kMicrophoneMinLevel;
    uint8_t mMicrophoneMinLevel            = kMicrophoneMinLevel;
    uint8_t mMicrophoneMaxLevel            = kMicrophoneMaxLevel;
    bool mLocalVideoRecordingEnabled       = false;
    bool mLocalSnapshotRecordingEnabled    = false;
    bool mStatusLightEnabled               = false;
    uint16_t mImageRotation                = kMinImageRotation;
    bool mImageFlipHorizontal              = false;
    bool mImageFlipVertical                = false;
    uint8_t mDetectionSensitivity          = (1 + kSensitivityMax) / 2; // Average over the range
    uint8_t mMaxAnalysisStreams            = kMaxAnalysisStreams;

    std::vector<StreamUsageEnum> mStreamUsagePriorities = { StreamUsageEnum::kLiveView, StreamUsageEnum::kRecording,
                                                            StreamUsageEnum::kAnalysis };

    // Shared camera capture pipeline and tee element for concurrent video and snapshot streams
    GstElement * mCameraPipeline = nullptr;
    GstElement * mCameraTee      = nullptr;
    std::recursive_mutex mPipelineMutex;

    // Audio playback pipeline specific members
    GstElement * mAudioPlaybackPipeline = nullptr;

    // Timestamp handling for video and audio streams (guarded by mPtsOffsetMutex, never acquired before mPipelineMutex)
    std::mutex mPtsOffsetMutex;
    std::map<uint16_t, int64_t> mVideoStreamPtsOffsetMs;
    std::map<uint16_t, int64_t> mAudioStreamPtsOffsetMs;

    // Called when a privacy mode turns off, before any transport resumes. Afterwards:
    // - media captured before this call, including media still in a queue or an encoder, is dropped before it reaches the
    //   media controller;
    // - pre-roll media already buffered is not delivered to a transport registered after this call.
    void DropMediaCapturedDuringPrivacy();

    // True if media captured at captureSteadyTimeNs (steady clock, ns) was captured before the last privacy mode turned off.
    // After a privacy mode has turned off, an unknown capture time (0) counts as before. Caller holds mPrivacyZonesMutex.
    bool CapturedBeforePrivacyEndedLocked(int64_t captureSteadyTimeNs) const;

    mutable std::mutex mPrivacyZonesMutex;
    std::map<uint16_t, chip::app::Clusters::ZoneManagement::TwoDCartesianZoneStorage> mPrivacyZones;
    uint64_t mPrivacyZoneGeneration = 0;
    // Steady-clock time, in nanoseconds, at which a privacy mode last turned off; 0 if none has. Guarded by mPrivacyZonesMutex.
    int64_t mPrivacyEndedSteadyTimeNs = 0;
};

} // namespace Camera
