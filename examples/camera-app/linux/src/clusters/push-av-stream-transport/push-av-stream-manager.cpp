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

#include "push-av-stream-manager.h"

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <fstream>
#include <iostream>
#include <lib/support/Defer.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::DataModel;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::PushAvStreamTransport;
using chip::Protocols::InteractionModel::Status;

PushAvStreamTransportManager::~PushAvStreamTransportManager()
{
    Shutdown();
}

void PushAvStreamTransportManager::Init()
{
    ChipLogProgress(Zcl, "Push AV Stream Transport Initialized");
}

void PushAvStreamTransportManager::Shutdown()
{
    // Detach cluster server before tearing down active recorders so Stop() does not post ScheduleWork items onto an
    // already-exited event loop during process shutdown.
    SetPushAvStreamTransportServer(nullptr);

    // Unregister all transports from Media Controller before deleting them. This will ensure that any ongoing streams are
    // stopped.
    if (mMediaController != nullptr)
    {
        for (auto & kv : mTransportMap)
        {
            mMediaController->UnregisterTransport(kv.second.get());
        }
    }
    mTransportMap.clear();
    mTransportOptionsMap.clear();
    mTotalUsedBandwidthbps = 0;
}

void PushAvStreamTransportManager::SetMediaController(MediaController * mediaController)
{
    mMediaController = mediaController;
}

void PushAvStreamTransportManager::SetCameraDevice(CameraDeviceInterface * aCameraDevice)
{
    mCameraDevice = aCameraDevice;
}

void PushAvStreamTransportManager::SetPushAvStreamTransportServer(PushAvStreamTransportServer * server)
{
    mPushAvStreamTransportServer = server;
    for (auto & kv : mTransportMap)
    {
        if (kv.second != nullptr)
        {
            kv.second->SetPushAvStreamTransportServer(server);
        }
    }
}

Protocols::InteractionModel::Status
PushAvStreamTransportManager::AllocatePushTransport(const TransportOptionsStruct & transportOptions, const uint16_t connectionID,
                                                    FabricIndex accessingFabricIndex)
{
    return CreatePushTransport(transportOptions, connectionID, accessingFabricIndex, /* isRestored = */ false);
}

Protocols::InteractionModel::Status
PushAvStreamTransportManager::CreatePushTransport(const TransportOptionsStruct & transportOptions, const uint16_t connectionID,
                                                  FabricIndex accessingFabricIndex, bool isRestored)
{
#ifndef TLS_CLUSTER_NOT_ENABLED
    // The buffers are filled by SetTLSCerts() right before this call and are not kept after it.
    auto clearCertBuffers = MakeDefer([this] { ClearTLSCertBuffers(); });
#endif

    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized for AllocatePushTransport");
        return Status::Failure;
    }

#ifndef TLS_CLUSTER_NOT_ENABLED
    if (mBufferClientCert.empty() || mBufferClientCertKey.empty())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager: No TLS client certificate or key for Connection: [%u]", connectionID);
        return Status::Failure;
    }
#endif

    if (transportOptions.containerOptions.CMAFContainerOptions.HasValue())
    {
        const auto cmafInterface = transportOptions.containerOptions.CMAFContainerOptions.Value().CMAFInterface;

        if (!IsCMAFInterfaceSupported(cmafInterface))
        {
            ChipLogError(Camera, "PushAvStreamTransportManager, Unsupported CMAF interface type: %u",
                         static_cast<uint16_t>(cmafInterface));
            return Status::Failure;
        }

        ChipLogDetail(Camera, "PushAvStreamTransportManager, CMAF interface selected: %u", static_cast<uint16_t>(cmafInterface));
    }

    if (mMediaController == nullptr)
    {
        ChipLogError(Camera, "PushAvStreamTransportManager: MediaController is not set");
        return Status::NotFound;
    }

    ChipLogProgress(Camera, "PushAvStreamTransportManager, Create PushAV Transport for Connection: [%u]", connectionID);

    EndpointId endpointId =
        (mPushAvStreamTransportServer != nullptr) ? mPushAvStreamTransportServer->GetLogic().mEndpointId : kInvalidEndpointId;
    auto transport =
        std::make_unique<PushAVTransport>(transportOptions, endpointId, connectionID, mAudioStreamParams, mVideoStreamParams);

    if (isRestored)
    {
        transport->LoadPersistedSessionNumber();
    }
    else
    {
        // Clear any orphaned persisted SessionNumber (e.g. from connections dropped during missing-fabric cleanup).
        CHIP_ERROR clearErr = transport->ClearPersistedSessionNumber();
        if (clearErr != CHIP_NO_ERROR)
        {
            ChipLogError(Camera,
                         "PushAvStreamTransportManager, failed to reset persisted SessionNumber for Connection: [%u], error: %s",
                         connectionID, ErrorStr(clearErr));
            return Status::Failure;
        }
    }

    CHIP_ERROR err = transport->ConfigureRecorderSettings(transportOptions, mAudioStreamParams, mVideoStreamParams);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to configure recorder settings for Connection: [%u], error: %s",
                     connectionID, ErrorStr(err));
        return Status::Failure;
    }

    mTransportOptionsMap[connectionID] = transportOptions;
    mTransportMap[connectionID]        = std::move(transport);
    mTransportMap[connectionID]->SetTransportManager(this);
    mTransportMap[connectionID]->SetPushAvStreamTransportServer(mPushAvStreamTransportServer);
    mTransportMap[connectionID]->SetFabricIndex(accessingFabricIndex);
    mTransportMap[connectionID]->SetPausedForPrivacy(IsStreamUsagePausedByPrivacy(transportOptions.streamUsage));

    std::vector<uint16_t> videoStreams;
    std::vector<uint16_t> audioStreams;

    if (transportOptions.videoStreamID.HasValue() && !transportOptions.videoStreamID.Value().IsNull())
    {
        videoStreams.push_back(transportOptions.videoStreamID.Value().Value());
    }

    if (transportOptions.audioStreamID.HasValue() && !transportOptions.audioStreamID.Value().IsNull())
    {
        audioStreams.push_back(transportOptions.audioStreamID.Value().Value());
    }

    ChipLogProgress(Camera,
                    "PushAvStreamTransportManager, RegisterTransport for connectionID: [%u], videoStreams count: [%u], "
                    "audioStreams count: [%u]",
                    connectionID, static_cast<unsigned>(videoStreams.size()), static_cast<unsigned>(audioStreams.size()));
    mMediaController->RegisterTransport(mTransportMap[connectionID].get(), videoStreams, audioStreams);
    mMediaController->SetPreRollLength(mTransportMap[connectionID].get(), mTransportMap[connectionID].get()->GetPreRollLength());
    AcquireStreams(connectionID, GetReferencedStreams(transportOptions));

    uint32_t newTransportBandwidthbps = 0;
    GetBandwidthForStreams(transportOptions.videoStreamID, transportOptions.audioStreamID, newTransportBandwidthbps);

    mTransportMap[connectionID].get()->SetCurrentlyUsedBandwidthbps(newTransportBandwidthbps);
    mTotalUsedBandwidthbps += newTransportBandwidthbps;
    ChipLogDetail(Camera,
                  "AllocatePushTransport: Transport for connection %u allocated successfully. "
                  "New transport bandwidth: %u bps. Total used bandwidth: %u bps.",
                  connectionID, newTransportBandwidthbps, mTotalUsedBandwidthbps);

    ApplyMotionZoneOptions(*mTransportMap[connectionID], transportOptions);

#ifndef TLS_CLUSTER_NOT_ENABLED
    ChipLogDetail(Camera, "PushAvStreamTransportManager: TLS Cluster enabled, using default certs");
    mTransportMap[connectionID].get()->SetTLSCert(mBufferRootCert, mBufferClientCert, mBufferClientCertKey,
                                                  mBufferIntermediateCerts);
#else
    // TODO: The else block is for testing purpose. It should be removed once the TLS cluster integration is stable.
    mTransportMap[connectionID].get()->SetTLSCertPath("/tmp/pavstest/certs/server/root.pem", "/tmp/pavstest/certs/device/dev.pem",
                                                      "/tmp/pavstest/certs/device/dev.key");
#endif
    return Status::Success;
}

void PushAvStreamTransportManager::ApplyMotionZoneOptions(PushAVTransport & transport,
                                                          const TransportOptionsStruct & transportOptions)
{
    std::vector<std::pair<chip::app::DataModel::Nullable<uint16_t>, uint8_t>> zoneSensitivityList;
    if (transportOptions.triggerOptions.triggerType == TransportTriggerTypeEnum::kMotion &&
        transportOptions.triggerOptions.motionZones.HasValue() && !transportOptions.triggerOptions.motionZones.Value().IsNull())
    {
        const uint8_t fallbackSensitivity = (transportOptions.triggerOptions.motionSensitivity.HasValue() &&
                                             !transportOptions.triggerOptions.motionSensitivity.Value().IsNull())
            ? transportOptions.triggerOptions.motionSensitivity.Value().Value()
            : static_cast<uint8_t>(kDefaultSensitivity);

        auto motionZones = transportOptions.triggerOptions.motionZones.Value().Value();
        for (const auto & zoneOption : motionZones)
        {
            uint8_t zoneSens = zoneOption.sensitivity.HasValue() ? zoneOption.sensitivity.Value() : fallbackSensitivity;
            zoneSensitivityList.push_back({ zoneOption.zone, zoneSens });
        }
    }
    transport.SetZoneSensitivityList(std::move(zoneSensitivityList));
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::DeallocatePushTransport(const uint16_t connectionID)
{
    if (mTransportMap.find(connectionID) == mTransportMap.end())
    {
        // A persisted connection has no runtime transport if restoring it failed. Reporting success lets the
        // cluster remove the persisted connection.
        ChipLogProgress(Camera, "PushAvStreamTransportManager, no runtime transport for Connection :[%u], nothing to deallocate",
                        connectionID);
        if (mPushAvStreamTransportServer != nullptr)
        {
            // ClearPersistedSessionNumber logs any storage error; deallocation proceeds regardless.
            RETURN_SAFELY_IGNORED PushAVTransport::ClearPersistedSessionNumber(mPushAvStreamTransportServer->GetLogic().mEndpointId,
                                                                               connectionID);
        }
        mTransportOptionsMap.erase(connectionID);
        return Status::Success;
    }
    mTotalUsedBandwidthbps -= mTransportMap[connectionID].get()->GetCurrentlyUsedBandwidthbps();
    mMediaController->UnregisterTransport(mTransportMap[connectionID].get());
    TEMPORARY_RETURN_IGNORED mTransportMap[connectionID]->ClearPersistedSessionNumber();
    ReleaseStreams(connectionID);
    mTransportMap.erase(connectionID);
    mTransportOptionsMap.erase(connectionID);

    return Status::Success;
}

PushAvStreamTransportManager::ReferencedStreams
PushAvStreamTransportManager::GetReferencedStreams(const TransportOptionsStruct & transportOptions)
{
    ReferencedStreams streams;

    // Clients send either the VideoStreams/AudioStreams lists or the VideoStreamID/AudioStreamID fields. The server copies a
    // single ID into its list, and on allocation the first list ID into the single-ID field, so reading both would double-count.
    if (transportOptions.videoStreams.HasValue())
    {
        for (const auto & videoStream : transportOptions.videoStreams.Value())
        {
            streams.video.push_back(videoStream.videoStreamID);
        }
    }
    else if (transportOptions.videoStreamID.HasValue() && !transportOptions.videoStreamID.Value().IsNull())
    {
        streams.video.push_back(transportOptions.videoStreamID.Value().Value());
    }

    if (transportOptions.audioStreams.HasValue())
    {
        for (const auto & audioStream : transportOptions.audioStreams.Value())
        {
            streams.audio.push_back(audioStream.audioStreamID);
        }
    }
    else if (transportOptions.audioStreamID.HasValue() && !transportOptions.audioStreamID.Value().IsNull())
    {
        streams.audio.push_back(transportOptions.audioStreamID.Value().Value());
    }

    return streams;
}

void PushAvStreamTransportManager::AcquireStreams(uint16_t connectionID, ReferencedStreams streams)
{
    ReturnAndLogOnFailure(
        mCameraDevice->GetCameraAVStreamMgmtController().OnTransportAcquireAudioVideoStreams(streams.audio, streams.video), Camera,
        "Failed to acquire the streams of Connection :[%u]", connectionID);
    ReleaseStreams(connectionID);
    mReferencedStreams[connectionID] = std::move(streams);
}

void PushAvStreamTransportManager::ReleaseStreams(uint16_t connectionID)
{
    auto it = mReferencedStreams.find(connectionID);
    VerifyOrReturn(it != mReferencedStreams.end());

    LogErrorOnFailure(
        mCameraDevice->GetCameraAVStreamMgmtController().OnTransportReleaseAudioVideoStreams(it->second.audio, it->second.video));
    mReferencedStreams.erase(it);
}

Protocols::InteractionModel::Status
PushAvStreamTransportManager::ModifyPushTransport(const uint16_t connectionID, const TransportOptionsStorage transportOptions)
{
#ifndef TLS_CLUSTER_NOT_ENABLED
    // Certificates passed by SetTLSCerts() for this call are not kept after it.
    auto clearCertBuffers = MakeDefer([this] { ClearTLSCertBuffers(); });

    if (mBufferClientCert.empty() || mBufferClientCertKey.empty())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager: No TLS client certificate or key for Connection: [%u]", connectionID);
        return Status::Failure;
    }
#endif

    Status status = ApplyTransportOptions(connectionID, transportOptions);
    if (status != Status::Success)
    {
        return status;
    }

#ifndef TLS_CLUSTER_NOT_ENABLED
    mTransportMap[connectionID].get()->SetTLSCert(mBufferRootCert, mBufferClientCert, mBufferClientCertKey,
                                                  mBufferIntermediateCerts);
#endif

    ChipLogProgress(Camera, "PushAvStreamTransportManager, success to modify Connection :[%u]", connectionID);
    return Status::Success;
}

Protocols::InteractionModel::Status
PushAvStreamTransportManager::UpdateMotionZoneOptions(const uint16_t connectionID, const TransportOptionsStorage & transportOptions)
{
    // The certificate buffers may still hold another fabric's certificates from an Allocate that failed in the cluster
    // before reaching the delegate, so the transport keeps its own certificates.
    return ApplyTransportOptions(connectionID, transportOptions);
}

Protocols::InteractionModel::Status
PushAvStreamTransportManager::ApplyTransportOptions(const uint16_t connectionID, const TransportOptionsStorage & transportOptions)
{
    if (mTransportMap.find(connectionID) == mTransportMap.end())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to find Connection :[%u]", connectionID);
        return Status::NotFound;
    }

    CHIP_ERROR err = mTransportMap[connectionID].get()->ModifyPushTransport(transportOptions);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to modify Connection :[%u], error: %s", connectionID,
                     ErrorStr(err));
        return Status::Failure;
    }

    ApplyMotionZoneOptions(*mTransportMap[connectionID], transportOptions);

    uint32_t newTransportBandwidthbps = 0;
    GetBandwidthForStreams(transportOptions.videoStreamID, transportOptions.audioStreamID, newTransportBandwidthbps);

    mTotalUsedBandwidthbps -= mTransportMap[connectionID].get()->GetCurrentlyUsedBandwidthbps();

    mTransportMap[connectionID].get()->SetCurrentlyUsedBandwidthbps(newTransportBandwidthbps);
    mTotalUsedBandwidthbps += newTransportBandwidthbps;

    ChipLogDetail(Camera,
                  "ModifyPushTransport: Transport for connection %u allocated successfully. "
                  "New transport bandwidth: %u bps. Total used bandwidth: %u bps.",
                  connectionID, newTransportBandwidthbps, mTotalUsedBandwidthbps);

    mTransportOptionsMap[connectionID] = transportOptions;
    // The modification can change the transport's StreamUsage, and with it whether a privacy mode applies. A transport is
    // paused at once but resumed only after the command completes, because the server calls ModifyPushTransport() again with
    // the previous options when it cannot store the modification.
    if (IsStreamUsagePausedByPrivacy(transportOptions.streamUsage))
    {
        mTransportMap[connectionID]->SetPausedForPrivacy(true);
    }
    else if (DeviceLayer::SystemLayer().ScheduleLambda([this]() { PrivacyModesChanged(); }) != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to schedule resuming Connection :[%u]", connectionID);
    }

    ReferencedStreams streams = GetReferencedStreams(transportOptions);
    auto previous             = mReferencedStreams.find(connectionID);
    if (previous == mReferencedStreams.end() || !(previous->second == streams))
    {
        AcquireStreams(connectionID, std::move(streams));
    }

    return Status::Success;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                                                     TransportStatusEnum transportStatus)
{
    if (connectionIDList.empty())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, connectionIDList is empty");
        return Status::Failure;
    }

    if (transportStatus == TransportStatusEnum::kUnknownEnumValue)
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, Invalid TransportStatus, transportStatus: [%u]",
                     (uint16_t) transportStatus);
        return Status::Failure;
    }

    if (transportStatus == TransportStatusEnum::kActive)
    {
        bool isActive;
        CHIP_ERROR status = IsAnyPrivacyModeActive(isActive);
        if (status != CHIP_NO_ERROR)
        {
            ChipLogError(Camera,
                         "PushAvStreamTransportManager, Failed to retrieve Privacy Mode Status from AVStreamMgmtController.");
            return Status::Failure;
        }

        if (isActive)
        {
            ChipLogError(Camera,
                         "PushAvStreamTransportManager, Cannot set transport status to Active as a privacy mode is enabled.");
            return Status::InvalidInState;
        }
    }

    // A connection without a runtime transport failed restore on boot. The cluster stores the new status for every
    // connection in the list when this returns Success, so:
    // - Active: fails for the whole list, before any transport changes, if one connection cannot run.
    // - Inactive: skips such a connection, which has nothing running, so the cluster can clear a stored Active.
    if (transportStatus == TransportStatusEnum::kActive)
    {
        for (uint16_t connectionID : connectionIDList)
        {
            if (mTransportMap.find(connectionID) == mTransportMap.end())
            {
                ChipLogError(Camera, "PushAvStreamTransportManager, cannot activate Connection :[%u] without a runtime transport",
                             connectionID);
                return Status::Failure;
            }
        }
    }

    for (uint16_t connectionID : connectionIDList)
    {
        auto it = mTransportMap.find(connectionID);
        if (it == mTransportMap.end())
        {
            ChipLogError(Camera, "PushAvStreamTransportManager, no runtime transport for Connection :[%u]", connectionID);
            continue;
        }
        it->second->SetTransportStatus(transportStatus);
    }
    return Status::Success;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::ManuallyTriggerTransport(
    const uint16_t connectionID, TriggerActivationReasonEnum activationReason,
    const Optional<Structs::TransportMotionTriggerTimeControlStruct::DecodableType> & timeControl)
{
    if (activationReason == TriggerActivationReasonEnum::kUnknownEnumValue)
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, Manual Trigger failed for connection [%u], reason: [%u]", connectionID,
                     (uint16_t) activationReason);
        return Status::Failure;
    }

    if (mTransportMap.find(connectionID) == mTransportMap.end())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to find Connection :[%u]", connectionID);
        return Status::NotFound;
    }

    ChipLogProgress(Camera, "PushAvStreamTransportManager, Trigger PushAV Transport for Connection: [%u]", connectionID);
    if (timeControl.HasValue())
    {
        mTransportMap[connectionID]->ConfigureRecorderTimeSetting(timeControl.Value());
    }

    mTransportMap[connectionID]->TriggerTransport(activationReason);

    return Status::Success;
}

bool PushAvStreamTransportManager::IsCMAFInterfaceSupported(CMAFInterfaceEnum cmafInterface) const
{
    // CMAF interface 1 and DASH (interface 2) are supported in the current implementation
    switch (cmafInterface)
    {
    case CMAFInterfaceEnum::kInterface1:
        return true;
    case CMAFInterfaceEnum::kInterface2DASH:
        ChipLogDetail(Camera,
                      "DASH interface enabled - WARNING: This is still provisional and full compliance to CMAF ingest "
                      "interface-2: DASH may not be available");
        return true;
    case CMAFInterfaceEnum::kInterface2HLS:
        return false;
    case CMAFInterfaceEnum::kUnknownEnumValue:
        return false;
    default:
        return false;
    }
}

void PushAvStreamTransportManager::GetBandwidthForStreams(const Optional<DataModel::Nullable<uint16_t>> & videoStreamId,
                                                          const Optional<DataModel::Nullable<uint16_t>> & audioStreamId,
                                                          uint32_t & outBandwidthbps)
{
    mCameraDevice->GetCameraAVStreamMgmtController().GetBandwidthForStreams(videoStreamId, audioStreamId, outBandwidthbps);
    return;
}

Protocols::InteractionModel::Status
PushAvStreamTransportManager::ValidateBandwidthLimit(StreamUsageEnum streamUsage,
                                                     const Optional<DataModel::Nullable<uint16_t>> & videoStreamId,
                                                     const Optional<DataModel::Nullable<uint16_t>> & audioStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized for ValidateBandwidthLimit");
        return Status::Failure;
    }

    uint32_t newStreamBandwidthbps = 0;
    GetBandwidthForStreams(videoStreamId, audioStreamId, newStreamBandwidthbps);
    uint32_t maxNetworkBandwidthbps = mCameraDevice->GetCameraHALInterface().GetMaxNetworkBandwidth();

    uint32_t projectedTotalBandwidthbps = mTotalUsedBandwidthbps + newStreamBandwidthbps;

    ChipLogProgress(Camera,
                    "ValidateBandwidthLimit: For streamUsage %u. New stream bandwidth: %u bps. "
                    "Currently used bandwidth: %u bps. Projected total: %u bps. Max allowed: %u bps.",
                    static_cast<uint16_t>(streamUsage), newStreamBandwidthbps, mTotalUsedBandwidthbps, projectedTotalBandwidthbps,
                    maxNetworkBandwidthbps);

    if (projectedTotalBandwidthbps > maxNetworkBandwidthbps)
    {
        ChipLogError(Camera,
                     "ValidateBandwidthLimit: ResourceExhausted for streamUsage %u. "
                     "Projected total bandwidth (%u bps) would exceed maximum network bandwidth (%u bps). "
                     "New stream requires %u bps, currently %u bps is in use.",
                     static_cast<uint16_t>(streamUsage), projectedTotalBandwidthbps, maxNetworkBandwidthbps, newStreamBandwidthbps,
                     mTotalUsedBandwidthbps);
        return Status::ResourceExhausted;
    }

    ChipLogProgress(Camera,
                    "ValidateBandwidthLimit: Success for streamUsage %u. "
                    "Allocating this stream would keep bandwidth usage within limits.",
                    static_cast<uint16_t>(streamUsage));
    return Status::Success;
}

bool PushAvStreamTransportManager::ValidateStreamUsage(StreamUsageEnum streamUsage)
{
    std::vector<StreamUsageEnum> supportedStreamUsages = mCameraDevice->GetCameraHALInterface().GetSupportedStreamUsages();
    auto it = std::find(supportedStreamUsages.begin(), supportedStreamUsages.end(), streamUsage);
    if (it == supportedStreamUsages.end())
    {
        ChipLogError(Camera, "Requested stream usage not found in supported stream usages");
        return false;
    }
    return true;
}

bool PushAvStreamTransportManager::ValidateSegmentDuration(uint16_t segmentDuration,
                                                           const Optional<DataModel::Nullable<uint16_t>> & videoStreamId)
{
    // If the video stream ID is missing or null, error log and return false
    if (!videoStreamId.HasValue())
    {
        ChipLogError(Camera, "Segment validation requested with no provided stream");
        return false;
    }
    else
    {
        if (videoStreamId.Value().IsNull())
        {
            ChipLogError(Camera, "Segment validation requested against a Null stream");
            return false;
        }
    }

    auto & videoStreams = mCameraDevice->GetCameraAVStreamMgmtDelegate().GetAllocatedVideoStreams();

    if (videoStreams.empty())
    {
        return false;
    }

    for (const VideoStreamStruct & stream : videoStreams)
    {
        if (stream.videoStreamID == videoStreamId.Value().Value())
        {
            // Segment duration must be an exact multiple of the key frame interval
            if ((segmentDuration % stream.keyFrameInterval) == 0)
            {
                return true;
            }
            break;
        }
    }

    return false;
}

bool PushAvStreamTransportManager::ValidateMaxPreRollLength(uint16_t maxPreRollLength,
                                                            const DataModel::Nullable<uint16_t> & videoStreamId)
{
    // If the video stream ID is null, log error and return false
    if (videoStreamId.IsNull())
    {
        ChipLogError(Camera, "MaxPreRollLength validation requested with null video stream ID");
        return false;
    }

    auto & videoStreams = mCameraDevice->GetCameraAVStreamMgmtDelegate().GetAllocatedVideoStreams();

    if (videoStreams.empty())
    {
        ChipLogError(Camera, "Attempt to validate max pre-roll length when no video streams are allocated.");
        return false;
    }

    for (const VideoStreamStruct & stream : videoStreams)
    {
        if (stream.videoStreamID == videoStreamId.Value())
        {
            // If non-zero, Max pre roll length must be greater than or equal to key frame interval
            if (maxPreRollLength >= stream.keyFrameInterval)
            {
                return true;
            }
            ChipLogError(Camera,
                         "Max pre-roll length validation failed for video stream id [%u], max pre-roll length [%u], key frame "
                         "interval [%u] ",
                         stream.videoStreamID, maxPreRollLength, stream.keyFrameInterval);
            break;
        }
    }

    return false;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::SelectVideoStream(StreamUsageEnum streamUsage,
                                                                                    uint16_t & videoStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return Status::Failure;
    }
    auto & allocatedVideoStreams = mCameraDevice->GetCameraAVStreamMgmtDelegate().GetAllocatedVideoStreams();

    if (allocatedVideoStreams.empty())
    {
        ChipLogError(Camera, "Attempt to select a video stream when none are allocated.");
        return Status::InvalidInState;
    }
    for (const VideoStreamStruct & stream : allocatedVideoStreams)
    {
        if (stream.streamUsage == streamUsage)
        {
            videoStreamId      = stream.videoStreamID;
            mVideoStreamParams = stream;
            return Status::Success;
        }
    }

    return Status::Failure;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::SelectAudioStream(StreamUsageEnum streamUsage,
                                                                                    uint16_t & audioStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return Status::Failure;
    }

    auto & allocatedAudioStreams = mCameraDevice->GetCameraAVStreamMgmtDelegate().GetAllocatedAudioStreams();
    if (allocatedAudioStreams.empty())
    {
        ChipLogError(Camera, "Attempt to select an audio stream when none are allocated.");
        return Status::InvalidInState;
    }
    for (const AudioStreamStruct & stream : allocatedAudioStreams)
    {
        if (stream.streamUsage == streamUsage)
        {
            audioStreamId      = stream.audioStreamID;
            mAudioStreamParams = stream;
            return Status::Success;
        }
    }

    return Status::Failure;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::ValidateZoneId(uint16_t zoneId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return Status::Failure;
    }
    auto & zones = mCameraDevice->GetZoneManagementDelegate().GetZoneMgmtServer()->GetZones();

    for (const auto & zone : zones)
    {
        if (zone.zoneID == zoneId)
        {
            return Status::Success;
        }
    }
    return Status::Failure;
}

bool PushAvStreamTransportManager::ValidateMotionZoneListSize(size_t zoneListSize)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return false;
    }
    auto maxZones = mCameraDevice->GetZoneManagementDelegate().GetZoneMgmtServer()->GetMaxZones();
    if (zoneListSize > maxZones)
    {
        return false;
    }
    return true;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::SetVideoStream(uint16_t videoStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return Status::Failure;
    }

    auto & allocatedVideoStreams = mCameraDevice->GetCameraAVStreamMgmtDelegate().GetAllocatedVideoStreams();
    for (const auto & stream : allocatedVideoStreams)
    {
        if (videoStreamId == stream.videoStreamID)
        {
            ChipLogProgress(Camera, "Selecting validated video stream ID %u", videoStreamId);
            mVideoStreamParams = stream;
            return Status::Success;
        }
    }

    return Status::Failure;
}

Protocols::InteractionModel::Status PushAvStreamTransportManager::SetAudioStream(uint16_t audioStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return Status::Failure;
    }

    auto & allocatedAudioStreams = mCameraDevice->GetCameraAVStreamMgmtDelegate().GetAllocatedAudioStreams();
    for (const auto & stream : allocatedAudioStreams)
    {
        if (audioStreamId == stream.audioStreamID)
        {
            ChipLogProgress(Camera, "Selecting validated audio stream ID %u", audioStreamId);
            mAudioStreamParams = stream;
            return Status::Success;
        }
    }
    return Status::Failure;
}

PushAvStreamTransportStatusEnum PushAvStreamTransportManager::GetTransportBusyStatus(const uint16_t connectionID)
{
    if (mTransportMap.find(connectionID) == mTransportMap.end())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to find Connection :[%u]", connectionID);
        return PushAvStreamTransportStatusEnum::kUnknown;
    }

    if (mTransportMap[connectionID].get()->GetBusyStatus())
    {
        return PushAvStreamTransportStatusEnum::kBusy;
    }
    else
    {
        return PushAvStreamTransportStatusEnum::kIdle;
    }
}

void PushAvStreamTransportManager::OnAttributeChanged(AttributeId attributeId)
{
    ChipLogProgress(Zcl, "Attribute changed for AttributeId = " ChipLogFormatMEI, ChipLogValueMEI(attributeId));
}

CHIP_ERROR PushAvStreamTransportManager::LoadCurrentConnections(std::vector<TransportConfigurationStorage> & currentConnections)
{
    ChipLogProgress(Zcl, "Push AV Current Connections loaded");

    return CHIP_NO_ERROR;
}

CHIP_ERROR
PushAvStreamTransportManager::PersistentAttributesLoadedCallback()
{
    ChipLogProgress(Zcl, "Push AV Stream Transport Persistent attributes loaded");

    if (mPushAvStreamTransportServer)
    {
        for (const auto & transportConfig : mPushAvStreamTransportServer->GetLogic().mCurrentConnections)
        {
            uint16_t connectionID = transportConfig.connectionID;
            ChipLogProgress(Zcl, "Re-allocating transport for connection ID: %u", connectionID);
            const auto transportOptionsPtr = transportConfig.GetTransportOptionsPtr();
            if (transportOptionsPtr)
            {
                // PushAVTransport uses the manager's stream parameters, which SetVideoStream/SetAudioStream fill from
                // the allocated streams. The persisted options hold the selected stream IDs.
                if (transportOptionsPtr->videoStreamID.HasValue() && !transportOptionsPtr->videoStreamID.Value().IsNull() &&
                    SetVideoStream(transportOptionsPtr->videoStreamID.Value().Value()) != Status::Success)
                {
                    ChipLogError(Zcl, "Video stream of connection ID: %u not found, not re-allocating", connectionID);
                    continue;
                }
                if (transportOptionsPtr->audioStreamID.HasValue() && !transportOptionsPtr->audioStreamID.Value().IsNull() &&
                    SetAudioStream(transportOptionsPtr->audioStreamID.Value().Value()) != Status::Success)
                {
                    ChipLogError(Zcl, "Audio stream of connection ID: %u not found, not re-allocating", connectionID);
                    continue;
                }

                // Loaded last, so CreatePushTransport always runs next and clears the certificate buffers.
                CHIP_ERROR certError = mPushAvStreamTransportServer->GetLogic().LoadTLSEndpointCertificates(
                    transportConfig.GetFabricIndex(), transportOptionsPtr->TLSEndpointID);
                if (certError != CHIP_NO_ERROR)
                {
                    ChipLogError(Zcl,
                                 "Failed to load TLS certificates for connection ID: %u, not re-allocating: %" CHIP_ERROR_FORMAT,
                                 connectionID, certError.Format());
                    continue;
                }

                Protocols::InteractionModel::Status status =
                    this->CreatePushTransport(*transportOptionsPtr, connectionID, transportConfig.GetFabricIndex(),
                                              /* isRestored = */ true);
                if (status != Protocols::InteractionModel::Status::Success)
                {
                    ChipLogError(Zcl, "Failed to re-allocate transport for connection ID: %u, status: %u", connectionID,
                                 to_underlying(status));
                    continue;
                }

                // The transport, not the command-time privacy check, applies privacy here: a transport paused by
                // CreatePushTransport() stays paused when set Active and resumes when the privacy mode turns off.
                if (transportConfig.transportStatus == TransportStatusEnum::kActive)
                {
                    mTransportMap[connectionID]->SetTransportStatus(TransportStatusEnum::kActive);
                }
            }
            else
            {
                ChipLogError(Zcl, "TransportOptionsPtr is null for connection ID: %u", connectionID);
            }
        }
    }
    else
    {
        ChipLogError(Zcl, "PushAvStreamTransportServer is null!");
    }

    return CHIP_NO_ERROR;
}

void PushAvStreamTransportManager::HandleZoneTrigger(const std::vector<uint16_t> & zoneIds)
{
    // Convert uint16_t zone IDs to int zone IDs for the transport API
    // This conversion is done once outside the loop for efficiency
    std::vector<int> intZoneIds;
    intZoneIds.reserve(zoneIds.size());
    for (const auto & zoneId : zoneIds)
    {
        intZoneIds.push_back(static_cast<int>(zoneId));
    }

    for (auto & pavst : mTransportMap)
    {
        int connectionId = pavst.first;
        ChipLogProgress(Camera, "PushAV sending trigger to connection ID %d", connectionId);

        if (mTransportOptionsMap[connectionId].triggerOptions.triggerType == TransportTriggerTypeEnum::kMotion)
        {
            pavst.second->TriggerTransport(TriggerActivationReasonEnum::kAutomation, intZoneIds, kDefaultSensitivity);
        }
    }
}

void PushAvStreamTransportManager::HandleAmbientContextTrigger(uint8_t namespaceId, uint8_t tagId,
                                                               const std::vector<uint16_t> & zoneIds)
{
    std::vector<int> intZoneIds;
    intZoneIds.reserve(zoneIds.size());
    for (const auto & zoneId : zoneIds)
    {
        intZoneIds.push_back(static_cast<int>(zoneId));
    }

    // Trigger only if we have a transport with an Ambient trigger
    for (auto & pavst : mTransportMap)
    {
        int connectionId = pavst.first;
        ChipLogProgress(Camera, "PushAV sending trigger to connection ID %d", connectionId);

        if (mTransportOptionsMap[connectionId].triggerOptions.triggerType == TransportTriggerTypeEnum::kAmbientContext)
        {
            pavst.second->TriggerTransport(TriggerActivationReasonEnum::kAutomation, intZoneIds, kDefaultSensitivity);
        }
    }
}

void PushAvStreamTransportManager::ClearTLSCertBuffers()
{
    Crypto::ClearSecretData(mBufferClientCertKey.data(), mBufferClientCertKey.size());
    mBufferRootCert.clear();
    mBufferClientCert.clear();
    mBufferClientCertKey.clear();
    mBufferIntermediateCerts.clear();
}

void PushAvStreamTransportManager::SetTLSCerts(Tls::CertificateTable::BufferedClientCert & clientCertEntry,
                                               Tls::CertificateTable::BufferedRootCert & rootCertEntry)
{
    ClearTLSCertBuffers();

    const auto & rootCert   = rootCertEntry.GetCert().certificate;
    const auto & clientCert = clientCertEntry.GetCert().clientCertificate;
    if (!rootCert.HasValue() || !clientCert.HasValue() || clientCert.Value().IsNull())
    {
        ChipLogError(Camera, "TLS certificate entry has no root or client certificate");
        return;
    }

    auto rootSpan = rootCert.Value();
    mBufferRootCert.assign(rootSpan.data(), rootSpan.data() + rootSpan.size());

    auto clientSpan = clientCert.Value().Value();
    mBufferClientCert.assign(clientSpan.data(), clientSpan.data() + clientSpan.size());

    mBufferIntermediateCerts.clear();
    if (clientCertEntry.mCertWithKey.detail.intermediateCertificates.HasValue())
    {
        auto intermediateList = clientCertEntry.mCertWithKey.detail.intermediateCertificates.Value();
        auto iter             = intermediateList.begin();
        while (iter.Next())
        {
            auto certSpan = iter.GetValue();
            std::vector<uint8_t> intermediateCert;
            intermediateCert.assign(certSpan.data(), certSpan.data() + certSpan.size());
            mBufferIntermediateCerts.push_back(intermediateCert);
        }
        if (iter.GetStatus() != CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "Error iterating intermediate certificates: %" CHIP_ERROR_FORMAT, iter.GetStatus().Format());
            mBufferIntermediateCerts.clear();
        }
        else
        {
            ChipLogProgress(Camera, "Intermediate certificates fetched and stored. Size: %zu", mBufferIntermediateCerts.size());
        }
    }
    else
    {
        ChipLogProgress(Camera, "No intermediate certificates found.");
    }

    const ByteSpan rawKeySpan = clientCertEntry.mCertWithKey.key.Span();
    if (rawKeySpan.size() != Crypto::kP256_PublicKey_Length + Crypto::kP256_PrivateKey_Length)
    {
        ChipLogError(Camera, "Raw key pair has incorrect size: %zu (expected %zu)", rawKeySpan.size(),
                     static_cast<size_t>(Crypto::kP256_PublicKey_Length + Crypto::kP256_PrivateKey_Length));
        return;
    }

    Crypto::P256SerializedKeypair rawSerializedKeypair;
    if (rawSerializedKeypair.SetLength(rawKeySpan.size()) != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to set length for serialized keypair");
        return;
    }
    memcpy(rawSerializedKeypair.Bytes(), rawKeySpan.data(), rawKeySpan.size());

    uint8_t derBuffer[Credentials::kP256ECPrivateKeyDERLength];
    MutableByteSpan keypairDer(derBuffer);

    CHIP_ERROR err = Credentials::ConvertECDSAKeypairRawToDER(rawSerializedKeypair, keypairDer);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to convert raw keypair to DER: %" CHIP_ERROR_FORMAT, err.Format());
        return;
    }

    mBufferClientCertKey.assign(keypairDer.data(), keypairDer.data() + keypairDer.size());
}

void PushAvStreamTransportManager::PrivacyModesChanged()
{
    for (auto & [connectionID, transport] : mTransportMap)
    {
        bool paused = IsStreamUsagePausedByPrivacy(mTransportOptionsMap[connectionID].streamUsage);
        if (!paused && transport->IsPausedForPrivacy() && mMediaController != nullptr)
        {
            // Frames captured while the transport was paused must not reach it as pre-roll.
            mMediaController->DropBufferedFrames(transport.get());
        }
        transport->SetPausedForPrivacy(paused);
    }
}

bool PushAvStreamTransportManager::IsStreamUsagePausedByPrivacy(StreamUsageEnum streamUsage)
{
    VerifyOrReturnValue(mCameraDevice != nullptr, false, ChipLogError(Camera, "CameraDeviceInterface not initialized"));
    return mCameraDevice->GetCameraAVStreamMgmtController().IsStreamUsagePausedByPrivacy(streamUsage);
}

CHIP_ERROR PushAvStreamTransportManager::IsHardPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.IsHardPrivacyModeActive(isActive);
}

CHIP_ERROR PushAvStreamTransportManager::IsSoftRecordingPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.IsSoftRecordingPrivacyModeActive(isActive);
}

CHIP_ERROR PushAvStreamTransportManager::IsSoftLivestreamPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.IsSoftLivestreamPrivacyModeActive(isActive);
}

CHIP_ERROR PushAvStreamTransportManager::IsAnyPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController                  = mCameraDevice->GetCameraAVStreamMgmtController();
    bool isHardPrivacyModeActive           = false;
    bool isSoftRecordingPrivacyModeActve   = false;
    bool isSoftLivestreamPrivacyModeActive = false;

    CHIP_ERROR status = avsmController.IsHardPrivacyModeActive(isHardPrivacyModeActive);
    status            = avsmController.IsSoftRecordingPrivacyModeActive(isSoftRecordingPrivacyModeActve);
    status            = avsmController.IsSoftLivestreamPrivacyModeActive(isSoftLivestreamPrivacyModeActive);

    isActive = isHardPrivacyModeActive || isSoftRecordingPrivacyModeActve || isSoftLivestreamPrivacyModeActive;
    return CHIP_NO_ERROR;
}

bool PushAvStreamTransportManager::GetCMAFSessionNumber(const uint16_t connectionID, uint64_t & sessionNumber)
{
    sessionNumber = 0;
    // find the transport for the given connection id and return its session number
    auto transportIt = mTransportMap.find(connectionID);
    if (transportIt == mTransportMap.end())
    {
        ChipLogError(Camera, "PushAvStreamTransportManager, failed to find Connection :[%u]", connectionID);
        return false;
    }

    sessionNumber = transportIt->second->GetSessionNumber();
    if (sessionNumber == 0)
    {
        return false;
    }
    return true;
}

void PushAvStreamTransportManager::ResetTransportSinkStateForTransport(PushAVTransport * transport)
{
    if (mMediaController != nullptr)
    {
        mMediaController->ResetTransportSinkState(transport);
    }
}
