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

#include "webrtc-provider-manager.h"

#include <Options.h>
#include <app/server/Server.h>
#include <controller/InvokeInteraction.h>
#include <lib/support/CHIPFaultInjection.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/logging/CHIPLogging.h>
#include <webrtc-transport.h>

#include <iostream>
#include <sstream>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::WebRTCTransportProvider;

namespace {

// Constants
constexpr uint16_t kMaxConcurrentWebRTCSessions = 5;
constexpr uint32_t kConnectionTimeoutSeconds    = 30;

/**
 * @brief Validates that an SDP contains the minimum required fields for WebRTC.
 *
 * This function checks that the SDP has the mandatory session-level fields per RFC 8866
 * plus the necessary ICE and DTLS parameters required by the underlying WebRTC library.
 * Without these fields, the library would throw an exception when trying to set the
 * remote description.
 *
 * Required fields (per RFC 8866):
 * - Version (v=)
 * - Origin (o=)
 * - Session name (s=)
 * - Connection (c=)
 * - Timing (t=)
 * - At least one media line (m=)
 *
 * Required fields (WebRTC-specific):
 * - ICE user fragment (a=ice-ufrag:)
 * - ICE password (a=ice-pwd:)
 * - DTLS fingerprint (a=fingerprint:)
 *
 * @param sdp The SDP string to validate
 * @return true if the SDP contains all required fields, false otherwise
 */
bool ValidateSdpFields(const std::string & sdp)
{
    if (sdp.empty())
    {
        ChipLogError(Camera, "ValidateSdpFields: SDP is empty");
        return false;
    }

    struct SdpRequirement
    {
        const char * substring;
        const char * description;
    };

    // Define the list of required substrings and their corresponding descriptions for error logging.
    // These include mandatory SDP session-level fields per RFC 8866 plus WebRTC-specific requirements.
    static const SdpRequirement kRequirements[] = {
        { "v=", "version" },
        { "o=", "origin" },
        { "s=", "session name" },
        { "c=", "connection" },
        { "t=", "timing" },
        { "m=", "media line" },
        { "a=ice-ufrag:", "ICE user fragment" },
        { "a=ice-pwd:", "ICE password" },
        { "a=fingerprint:", "DTLS fingerprint" },
    };

    for (const auto & req : kRequirements)
    {
        if (sdp.find(req.substring) == std::string::npos)
        {
            ChipLogError(Camera, "ValidateSdpFields: SDP has no %s (%s): %s", req.description, req.substring, sdp.c_str());
            return false;
        }
    }

    return true;
}

/**
 * @brief Converts Matter ICE server structures to the internal ICEServerInfo format.
 *
 * @param matterIceServers The Matter protocol ICE server list
 * @param[out] iceServers The converted ICE server info list
 * @return CHIP_ERROR CHIP_NO_ERROR on success, or an error from iterator parsing
 */
template <typename T>
CHIP_ERROR ConvertICEServers(const T & matterIceServers, std::vector<ICEServerInfo> & iceServers)
{
    for (const auto & server : matterIceServers)
    {
        ICEServerInfo info;
        auto urlsIter = server.URLs.begin();
        while (urlsIter.Next())
        {
            info.urls.emplace_back(urlsIter.GetValue().data(), urlsIter.GetValue().size());
        }
        ReturnErrorOnFailure(urlsIter.GetStatus());
        if (server.username.HasValue())
        {
            info.username = std::string(server.username.Value().data(), server.username.Value().size());
        }
        if (server.credential.HasValue())
        {
            info.credential = std::string(server.credential.Value().data(), server.credential.Value().size());
        }
        if (!info.urls.empty())
        {
            iceServers.push_back(std::move(info));
        }
    }
    return CHIP_NO_ERROR;
}

// Runs work on the Matter thread from any thread. ScheduleLambda copies its lambda with memcpy, so work that captures strings
// is passed through a heap copy that the scheduled lambda deletes.
CHIP_ERROR ScheduleOnMatterThread(std::function<void()> work)
{
    auto * heapWork = Platform::New<std::function<void()>>(std::move(work));
    VerifyOrReturnError(heapWork != nullptr, CHIP_ERROR_NO_MEMORY);

    CHIP_ERROR err = DeviceLayer::SystemLayer().ScheduleLambda([heapWork]() {
        (*heapWork)();
        Platform::Delete(heapWork);
    });
    if (err != CHIP_NO_ERROR)
    {
        Platform::Delete(heapWork);
    }
    return err;
}

} // namespace

void WebRTCProviderManager::SetCameraDevice(CameraDeviceInterface * aCameraDevice)
{
    mCameraDevice = aCameraDevice;
}

void WebRTCProviderManager::Init()
{
    ChipLogProgress(Camera, "Initializing WebRTC PeerConnection");
}

void WebRTCProviderManager::CloseConnection()
{
    // Cancel all pending connection timers and freeing their contexts to avoid leaks
    while (!mConnectionTimerContexts.empty() && DeviceLayer::SystemLayer().IsInitialized())
    {
        CancelConnectionTimer(mConnectionTimerContexts.begin()->first);
    }

    // Clean up all the Webrtc Transports
    mWebrtcTransportMap.clear();
    mSessionCaseCallbacks.clear();
}

void WebRTCProviderManager::SetMediaController(MediaController * mediaController)
{
    mMediaController = mediaController;
}

void WebRTCProviderManager::SetWebRTCTransportProvider(WebRTCTransportProviderCluster * webRTCTransportProvider)
{
    mWebRTCTransportProvider = webRTCTransportProvider;
}

CHIP_ERROR WebRTCProviderManager::HandleSolicitOffer(const OfferRequestArgs & args, WebRTCSessionStruct & outSession,
                                                     bool & outDeferredOffer)
{
    // Initialize a new WebRTC session from the SolicitOfferRequestArgs
    outSession.id             = args.sessionId;
    outSession.peerNodeID     = args.peerNodeId;
    outSession.peerEndpointID = args.originatingEndpointId;
    outSession.streamUsage    = args.streamUsage;
    outSession.fabricIndex    = args.fabricIndex;

    // Extract video and audio streams from args
    std::vector<uint16_t> videoStreams;
    std::vector<uint16_t> audioStreams;

    if (args.videoStreams.HasValue())
    {
        videoStreams = args.videoStreams.Value();
    }

    if (args.audioStreams.HasValue())
    {
        audioStreams = args.audioStreams.Value();
    }

    // Set deprecated single-stream fields for backward compatibility
    // Use the first stream from the arrays if available
    if (!videoStreams.empty())
    {
        outSession.videoStreamID.SetNonNull(videoStreams[0]);
    }
    else
    {
        outSession.videoStreamID.SetNull();
    }

    if (!audioStreams.empty())
    {
        outSession.audioStreamID.SetNonNull(audioStreams[0]);
    }
    else
    {
        outSession.audioStreamID.SetNull();
    }

    outDeferredOffer = LinuxDeviceOptions::GetInstance().cameraDeferredOffer;

    WebrtcTransport * transport = GetTransport(args.sessionId);
    WebrtcTransport::RequestArgs requestArgs;
    requestArgs.sessionId             = args.sessionId;
    requestArgs.fabricIndex           = args.fabricIndex;
    requestArgs.peerNodeId            = args.peerNodeId;
    requestArgs.originatingEndpointId = args.originatingEndpointId;
    requestArgs.videoStreams          = videoStreams;
    requestArgs.audioStreams          = audioStreams;
    requestArgs.peerId                = ScopedNodeId(args.peerNodeId, args.fabricIndex);
    requestArgs.streamUsage           = args.streamUsage;

    std::vector<ICEServerInfo> iceServers;
    if (args.iceServers.HasValue())
    {
        ReturnErrorOnFailure(ConvertICEServers(args.iceServers.Value(), iceServers));
    }

    if (transport == nullptr)
    {
        mWebrtcTransportMap[args.sessionId] = std::unique_ptr<WebrtcTransport>(new WebrtcTransport());
        transport                           = mWebrtcTransportMap[args.sessionId].get();
        transport->SetCallbacks(
            [this](const std::string & sdp, SDPType type, const uint16_t sessionId) {
                this->OnLocalDescription(sdp, type, sessionId);
            },
            [this](const ICECandidateInfo & candidateInfo, const uint16_t sessionId) {
                this->OnICECandidate(candidateInfo, sessionId);
            },
            [this](bool connected, const uint16_t sessionId) { this->OnConnectionStateChanged(connected, sessionId); });
    }

    transport->SetRequestArgs(requestArgs);

    // Populate videoStreams and audioStreams in outSession using stable data stored in the transport.
    // DataModel::List is a non-owning span, so we point it at the transport's vectors which remain
    // valid for the entire session lifetime (transport is always destroyed before session is removed).
    const auto & storedArgs = transport->GetRequestArgs();
    if (!storedArgs.videoStreams.empty())
    {
        outSession.videoStreams.SetValue(
            DataModel::List<const uint16_t>(storedArgs.videoStreams.data(), storedArgs.videoStreams.size()));
    }
    if (!storedArgs.audioStreams.empty())
    {
        outSession.audioStreams.SetValue(
            DataModel::List<const uint16_t>(storedArgs.audioStreams.data(), storedArgs.audioStreams.size()));
    }

    // Store SFrameConfig in Transport base class if provided for later use in frame encryption
    if (args.sFrameConfig.HasValue())
    {
        transport->sFrameConfig = args.sFrameConfig;
        ChipLogProgress(Camera, "SFrame encryption enabled for session %u", args.sessionId);
    }

    if (args.iceServers.HasValue())
    {
        transport->SetICEServers(iceServers);
    }
    else
    {
        ChipLogProgress(Camera, "No ICE servers provided; ICE negotiation will be limited to host candidates");
    }

    // Check resource availability before proceeding
    // If we cannot allocate resources, send End command with OutOfResources reason
    if (mWebrtcTransportMap.size() > kMaxConcurrentWebRTCSessions)
    {
        ChipLogProgress(Camera, "Resource exhaustion detected: maximum WebRTC sessions (%u)", kMaxConcurrentWebRTCSessions);

        // The resource exhaustion happens internally in the DUT, but it still creates a session
        // and then sends an End command with OutOfResources reason.
        transport->MarkEnding(WebRTCEndReasonEnum::kOutOfResources);
        CHIP_ERROR err = ScheduleEndSend(args.sessionId);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(Camera, "End for session %u could not be scheduled; cleaning up the session", args.sessionId);
            CleanupSession(args.sessionId);
            return err;
        }

        return CHIP_NO_ERROR;
    }

    transport->Start();
    transport->AddAudioTrack();
    transport->AddVideoTrack();

    // Acquire the Video and Audio Streams from the CameraAVStreamManagement
    // cluster and update the reference counts.
    TEMPORARY_RETURN_IGNORED AcquireAudioVideoStreams(args.sessionId);

    transport->MoveToState(WebrtcTransport::State::SendingOffer);

    // Start a connection timeout timer to clean up stale sessions that never reach Connected state
    StartConnectionTimer(args.sessionId);

    ChipLogProgress(Camera, "Generate and set the SDP");
    if (transport->GetPeerConnection())
        transport->GetPeerConnection()->CreateOffer();

    return CHIP_NO_ERROR;
}

void WebRTCProviderManager::RegisterWebrtcTransport(uint16_t sessionId)
{

    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogProgress(Camera, "WebRTC Transport is null for sessionId %u. Failed to Register WebRTC Transport", sessionId);
        return;
    }

    if (mMediaController == nullptr)
    {
        ChipLogProgress(Camera, "mMediaController is null. Failed to Register WebRTC Transport");
        return;
    }

    WebrtcTransport::RequestArgs args = transport->GetRequestArgs();

    // Register all video and audio streams for this transport
    mMediaController->RegisterTransport(transport, args.videoStreams, args.audioStreams);
}

void WebRTCProviderManager::UnregisterWebrtcTransport(uint16_t sessionId)
{
    ChipLogProgress(Camera, "UnregisterWebrtcTransport called for sessionId: %u", sessionId);

    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogProgress(Camera, "WebRTC Transport is null for sessionId %u. Already unregistered or not found", sessionId);
        return;
    }

    if (mMediaController == nullptr)
    {
        ChipLogProgress(Camera, "mMediaController is null. Cannot unregister WebRTC Transport");
        return;
    }

    mMediaController->UnregisterTransport(transport);
    ChipLogProgress(Camera, "Successfully unregistered transport for sessionId: %u", sessionId);
}

std::string WebRTCProviderManager::ExtractMidFromSdp(const std::string & sdp, const std::string & mediaType)
{
    if (sdp.empty() || mediaType.empty())
    {
        ChipLogError(Camera, "ExtractMidFromSdp: empty SDP or media type");
        return "";
    }

    const std::string mediaPrefix = "m=" + mediaType;
    const std::string midPrefix   = "a=mid:";

    std::istringstream stream(sdp);
    std::string line;
    bool inTargetBlock = false;

    while (std::getline(stream, line))
    {
        // Trim possible Windows carriage return
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        if (inTargetBlock)
        {
            if (line.rfind(midPrefix, 0) == 0) // line starts with "a=mid:"
                return line.substr(midPrefix.length());

            if (line.rfind("m=", 0) == 0) // next media block – stop searching
                break;
        }
        else if (line.rfind(mediaPrefix, 0) == 0) // found the desired media block
        {
            inTargetBlock = true;
        }
    }

    // No MID found for the requested media type
    return "";
}

CHIP_ERROR WebRTCProviderManager::HandleProvideOffer(const ProvideOfferRequestArgs & args, WebRTCSessionStruct & outSession)
{
    ChipLogProgress(Camera, "HandleProvideOffer called");

    if (!ValidateSdpFields(args.sdp))
    {
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    // A session sending End is already ended on the camera, so a re-offer must not restart its media.
    WebrtcTransport * transport = GetTransport(args.sessionId);
    if (transport != nullptr && transport->IsEnding())
    {
        ChipLogError(Camera, "Session ID %u is ending; rejecting its re-offer", args.sessionId);
        return CHIP_IM_GLOBAL_STATUS(InvalidInState);
    }

    // Initialize a new WebRTC session from the ProvideOfferRequestArgs
    outSession.id             = args.sessionId;
    outSession.peerNodeID     = args.peerNodeId;
    outSession.peerEndpointID = args.originatingEndpointId;
    outSession.streamUsage    = args.streamUsage;
    outSession.fabricIndex    = args.fabricIndex;

    // Extract video and audio streams from args
    std::vector<uint16_t> videoStreams;
    std::vector<uint16_t> audioStreams;

    if (args.videoStreams.HasValue())
    {
        videoStreams = args.videoStreams.Value();
    }

    if (args.audioStreams.HasValue())
    {
        audioStreams = args.audioStreams.Value();
    }

    // For a stream type a re-offer does not name, the session keeps using its current streams.
    if (WebrtcTransport * existing = GetTransport(args.sessionId); existing != nullptr)
    {
        if (!args.videoStreams.HasValue())
        {
            videoStreams = existing->GetRequestArgs().videoStreams;
        }
        if (!args.audioStreams.HasValue())
        {
            audioStreams = existing->GetRequestArgs().audioStreams;
        }
    }

    // Set deprecated single-stream fields for backward compatibility
    // Use the first stream from the arrays if available
    if (!videoStreams.empty())
    {
        outSession.videoStreamID.SetNonNull(videoStreams[0]);
    }
    else
    {
        outSession.videoStreamID.SetNull();
    }

    if (!audioStreams.empty())
    {
        outSession.audioStreamID.SetNonNull(audioStreams[0]);
    }
    else
    {
        outSession.audioStreamID.SetNull();
    }

    // Process the SDP Offer, begin the ICE Candidate gathering phase, create the SDP Answer, and invoke Answer.
    WebrtcTransport::RequestArgs requestArgs;
    requestArgs.sessionId             = args.sessionId;
    requestArgs.fabricIndex           = args.fabricIndex;
    requestArgs.peerNodeId            = args.peerNodeId;
    requestArgs.originatingEndpointId = args.originatingEndpointId;
    requestArgs.videoStreams          = videoStreams;
    requestArgs.audioStreams          = audioStreams;
    requestArgs.peerId                = ScopedNodeId(args.peerNodeId, args.fabricIndex);
    requestArgs.streamUsage           = args.streamUsage;

    std::vector<ICEServerInfo> iceServers;
    if (args.iceServers.HasValue())
    {
        ReturnErrorOnFailure(ConvertICEServers(args.iceServers.Value(), iceServers));
    }

    if (transport == nullptr)
    {
        if (mWebrtcTransportMap.size() >= kMaxConcurrentWebRTCSessions)
        {
            ChipLogProgress(Camera, "Resource exhaustion detected in ProvideOffer: maximum WebRTC sessions (%u)",
                            kMaxConcurrentWebRTCSessions);
            return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
        }

        mWebrtcTransportMap[args.sessionId] = std::unique_ptr<WebrtcTransport>(new WebrtcTransport());
        transport                           = mWebrtcTransportMap[args.sessionId].get();
        transport->SetCallbacks(
            [this](const std::string & sdp, SDPType type, const uint16_t sessionId) {
                this->OnLocalDescription(sdp, type, sessionId);
            },
            [this](const ICECandidateInfo & candidateInfo, const uint16_t sessionId) {
                this->OnICECandidate(candidateInfo, sessionId);
            },
            [this](bool connected, const uint16_t sessionId) { this->OnConnectionStateChanged(connected, sessionId); });
    }

    transport->SetRequestArgs(requestArgs);

    // CurrentSessions records the streams the session now uses. A re-offer starts from the stored session, so a list that is
    // now empty is cleared rather than left at its previous value. The cluster copies these lists.
    const auto & storedArgs = transport->GetRequestArgs();
    if (!storedArgs.videoStreams.empty())
    {
        outSession.videoStreams.SetValue(
            DataModel::List<const uint16_t>(storedArgs.videoStreams.data(), storedArgs.videoStreams.size()));
    }
    else
    {
        outSession.videoStreams.ClearValue();
    }
    if (!storedArgs.audioStreams.empty())
    {
        outSession.audioStreams.SetValue(
            DataModel::List<const uint16_t>(storedArgs.audioStreams.data(), storedArgs.audioStreams.size()));
    }
    else
    {
        outSession.audioStreams.ClearValue();
    }

    // Store SFrameConfig in Transport base class if provided for later use in frame encryption
    if (args.sFrameConfig.HasValue())
    {
        transport->sFrameConfig = args.sFrameConfig;
        ChipLogProgress(Camera, "SFrame encryption enabled for session %u", args.sessionId);
    }

    if (args.iceServers.HasValue())
    {
        transport->SetICEServers(iceServers);
    }
    else
    {
        ChipLogProgress(Camera, "No ICE servers provided; ICE negotiation will be limited to host candidates");
    }

    transport->Start();
    auto peerConnection  = transport->GetPeerConnection();
    std::string audioMid = ExtractMidFromSdp(args.sdp, "audio");
    std::string videoMid = ExtractMidFromSdp(args.sdp, "video");
    int videoPt          = peerConnection->GetPayloadType(args.sdp, SDPType::Offer, /*codec*/ "H264");
    int audioPt          = peerConnection->GetPayloadType(args.sdp, SDPType::Offer, /*codec*/ "opus");

    ChipLogProgress(Camera, "Extracted audioMid: %s, payloadType: %d", audioMid.c_str(), audioPt);
    ChipLogProgress(Camera, "Extracted videoMid: %s, payloadType: %d", videoMid.c_str(), videoPt);

    // An Answer can only carry the media sections present in the Offer.
    if (!videoMid.empty())
    {
        transport->AddVideoTrack(videoMid, videoPt);
    }

    if (!audioMid.empty())
    {
        transport->AddAudioTrack(audioMid, audioPt);
    }

    // Acquire the Video and Audio Streams from the CameraAVStreamManagement
    // cluster and update the reference counts.
    TEMPORARY_RETURN_IGNORED AcquireAudioVideoStreams(args.sessionId);

    transport->MoveToState(WebrtcTransport::State::SendingAnswer);

    // Start a connection timeout timer to clean up stale sessions that never reach Connected state
    StartConnectionTimer(args.sessionId);

    if (peerConnection != nullptr)
    {
        transport->GetPeerConnection()->SetRemoteDescription(args.sdp, SDPType::Offer);
        transport->GetPeerConnection()->CreateAnswer();
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR WebRTCProviderManager::HandleProvideAnswer(uint16_t sessionId, const std::string & sdpAnswer)
{
    ChipLogProgress(Camera, "HandleProvideAnswer called with sessionId: %u", sessionId);

    // Check if the provided sessionId matches your current sessions
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "Session ID %u does not match the current sessions", sessionId);
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    if (transport->IsEnding())
    {
        ChipLogProgress(Camera, "Session ID %u is ending; ignoring its Answer", sessionId);
        return CHIP_NO_ERROR;
    }

    if (!ValidateSdpFields(sdpAnswer))
    {
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    if (!transport->GetPeerConnection())
    {
        ChipLogError(Camera, "Cannot set remote description: mPeerConnection is null for session ID %u", sessionId);
        return CHIP_ERROR_INCORRECT_STATE;
    }

    // Check if we already received an SDP answer (duplicate answer scenario)
    // If we're already in SendingICECandidates or later state, we've already processed an answer
    if (transport->GetState() != WebrtcTransport::State::SendingOffer && transport->GetState() != WebrtcTransport::State::Idle)
    {
        ChipLogProgress(Camera, "Ignoring duplicate SDP answer for session ID %u (current state: %s)", sessionId,
                        transport->GetStateStr());
        return CHIP_NO_ERROR;
    }

    transport->GetPeerConnection()->SetRemoteDescription(sdpAnswer, SDPType::Answer);

    transport->MoveToState(WebrtcTransport::State::SendingICECandidates);
    ScheduleICECandidatesSend(sessionId);

    return CHIP_NO_ERROR;
}

CHIP_ERROR WebRTCProviderManager::HandleProvideICECandidates(uint16_t sessionId, const std::vector<ICECandidateStruct> & candidates)
{
    ChipLogProgress(Camera, "HandleProvideICECandidates called with session ID %u", sessionId);

    // Check if the provided sessionId matches your current sessions
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "Session ID %u does not match the current sessions", sessionId);
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    if (transport->IsEnding())
    {
        ChipLogProgress(Camera, "Session ID %u is ending; ignoring its ICE candidates", sessionId);
        return CHIP_NO_ERROR;
    }

    if (!transport->GetPeerConnection())
    {
        ChipLogError(Camera, "Cannot process ICE candidates: PeerConnection is null for session ID %u", sessionId);
        return CHIP_ERROR_INCORRECT_STATE;
    }

    if (candidates.empty())
    {
        ChipLogError(Camera, "Candidate list is empty. At least one candidate is expected.");
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    const bool hasRemoteDescription = transport->GetPeerConnection()->HasRemoteDescription();

    for (const auto & candidate : candidates)
    {
        ChipLogProgress(Camera, "%s candidate: %s", hasRemoteDescription ? "Applying" : "Holding",
                        std::string(candidate.candidate.begin(), candidate.candidate.end()).c_str());
        std::string mid =
            candidate.SDPMid.IsNull() ? "" : std::string(candidate.SDPMid.Value().begin(), candidate.SDPMid.Value().end());
        transport->AddRemoteCandidate(std::string(candidate.candidate.begin(), candidate.candidate.end()), mid);
    }

    // Candidates held before ProvideAnswer leave the session state unchanged, so a pending Offer is still sent and the
    // Answer is still processed. The camera sends its own candidates after the Answer.
    if (!hasRemoteDescription)
    {
        ChipLogProgress(Camera, "Session ID %u has no remote description yet; its candidates are held until ProvideAnswer",
                        sessionId);
        return CHIP_NO_ERROR;
    }

    // Changing the state or the pending command before the Answer is sent would stop the Answer from being sent.
    if (transport->GetState() == WebrtcTransport::State::SendingAnswer)
    {
        ChipLogProgress(Camera, "Session ID %u: the Answer is not sent yet; the camera sends its candidates after it", sessionId);
        transport->SetSendICECandidatesAfterAnswer(true);
        return CHIP_NO_ERROR;
    }

    // Schedule sending Ice Candidates when remote candidates are received. This keeps the exchange simple
    transport->MoveToState(WebrtcTransport::State::SendingICECandidates);
    ScheduleICECandidatesSend(sessionId);

    return CHIP_NO_ERROR;
}

CHIP_ERROR WebRTCProviderManager::HandleEndSession(uint16_t sessionId, WebRTCEndReasonEnum reasonCode)
{
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "Session ID %u does not match the current sessions", sessionId);
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    ChipLogProgress(Camera, "EndSession for session: %u, reason: %u", sessionId, static_cast<unsigned>(reasonCode));
    CleanupSession(sessionId);

    return CHIP_NO_ERROR;
}

CHIP_ERROR
WebRTCProviderManager::ValidateStreamUsage(StreamUsageEnum streamUsage, Optional<std::vector<uint16_t>> & videoStreams,
                                           Optional<std::vector<uint16_t>> & audioStreams)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    // The deprecated single-stream fields (videoStreamId/audioStreamId) have already been
    // converted to the array format by the cluster implementation before calling this delegate.
    // We only need to validate the array-based streams.
    return avsmController.ValidateStreamUsage(streamUsage, videoStreams, audioStreams);
}

CHIP_ERROR WebRTCProviderManager::ValidateVideoStreamID(uint16_t videoStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.ValidateVideoStreamID(videoStreamId);
}

CHIP_ERROR WebRTCProviderManager::ValidateAudioStreamID(uint16_t audioStreamId)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.ValidateAudioStreamID(audioStreamId);
}

CHIP_ERROR WebRTCProviderManager::ValidateVideoStreams(const std::vector<uint16_t> & videoStreams)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.ValidateVideoStreams(videoStreams);
}

CHIP_ERROR WebRTCProviderManager::ValidateAudioStreams(const std::vector<uint16_t> & audioStreams)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.ValidateAudioStreams(audioStreams);
}

CHIP_ERROR WebRTCProviderManager::IsStreamUsageSupported(StreamUsageEnum streamUsage)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & hal                   = mCameraDevice->GetCameraHALInterface();
    auto & streamUsagePriorities = hal.GetStreamUsagePriorities();

    // Check if the streamUsage is in the StreamUsagePriorities list
    for (const auto & usage : streamUsagePriorities)
    {
        if (usage == streamUsage)
        {
            return CHIP_NO_ERROR;
        }
    }

    ChipLogError(Camera, "StreamUsage %u not found in StreamUsagePriorities", to_underlying(streamUsage));
    return CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR WebRTCProviderManager::IsHardPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.IsHardPrivacyModeActive(isActive);
}

CHIP_ERROR WebRTCProviderManager::IsSoftRecordingPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.IsSoftRecordingPrivacyModeActive(isActive);
}

CHIP_ERROR WebRTCProviderManager::IsSoftLivestreamPrivacyModeActive(bool & isActive)
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.IsSoftLivestreamPrivacyModeActive(isActive);
}

bool WebRTCProviderManager::HasAllocatedVideoStreams()
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return false;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.HasAllocatedVideoStreams();
}

bool WebRTCProviderManager::HasAllocatedAudioStreams()
{
    if (mCameraDevice == nullptr)
    {
        ChipLogError(Camera, "CameraDeviceInterface not initialized");
        return false;
    }

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    return avsmController.HasAllocatedAudioStreams();
}

CHIP_ERROR WebRTCProviderManager::ValidateSFrameConfig(uint16_t cipherSuite, size_t baseKeyLength)
{
    // Define supported cipher suites and their expected key lengths
    // Based on SFrame RFC: https://datatracker.ietf.org/doc/html/draft-ietf-sframe-enc
    // 0x0001: AES-128-GCM-SHA256 (16 byte key)
    // 0x0002: AES-256-GCM-SHA512 (32 byte key)
    constexpr uint16_t kCipherSuite_AES_128_GCM = 0x0001;
    constexpr uint16_t kCipherSuite_AES_256_GCM = 0x0002;
    constexpr size_t kAES_128_KeyLength         = 16;
    constexpr size_t kAES_256_KeyLength         = 32;

    size_t expectedKeyLength = 0;

    // Validate cipher suite and determine expected key length
    switch (cipherSuite)
    {
    case kCipherSuite_AES_128_GCM:
        expectedKeyLength = kAES_128_KeyLength;
        break;
    case kCipherSuite_AES_256_GCM:
        expectedKeyLength = kAES_256_KeyLength;
        break;
    default:
        ChipLogError(Camera, "Unsupported SFrame cipher suite 0x%04X", cipherSuite);
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    // Validate base key length matches the expected length for the cipher suite
    if (baseKeyLength != expectedKeyLength)
    {
        ChipLogError(Camera, "SFrame base key length mismatch - expected %u bytes for cipher suite 0x%04X, got %u bytes",
                     static_cast<unsigned int>(expectedKeyLength), cipherSuite, static_cast<unsigned int>(baseKeyLength));
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR WebRTCProviderManager::IsUTCTimeNull(bool & isNull)
{
    // TODO: The implementation SHALL:
    //  - Read the UTCTime attribute from the Time Synchronization cluster (0x0038)
    //  - Return whether the attribute is null or has a valid value

    return CHIP_NO_ERROR;
}

void WebRTCProviderManager::ScheduleOfferSend(uint16_t sessionId)
{
    ChipLogProgress(Camera, "ScheduleOfferSend called.");

    TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().ScheduleLambda([this, sessionId]() {
        WebrtcTransport * transport = GetTransport(sessionId);
        if (transport == nullptr)
        {
            return;
        }

        WebrtcTransport::RequestArgs args = transport->GetRequestArgs();
        ChipLogProgress(Camera, "Sending Offer command to node " ChipLogFormatX64, ChipLogValueX64(args.peerNodeId));

        transport->SetCommandType(WebrtcTransport::CommandType::kOffer);

        EstablishCaseSession(sessionId, args.peerId);
    });
}

void WebRTCProviderManager::ScheduleAnswerSend(uint16_t sessionId)
{
    ChipLogProgress(Camera, "ScheduleAnswerSend called.");

    TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().ScheduleLambda([this, sessionId]() {
        WebrtcTransport * transport = GetTransport(sessionId);
        if (transport == nullptr)
        {
            return;
        }

        WebrtcTransport::RequestArgs requestArgs = transport->GetRequestArgs();
        chip::ScopedNodeId peerId                = requestArgs.peerId;
        ChipLogProgress(Camera, "Sending Answer command to node " ChipLogFormatX64, ChipLogValueX64(peerId.GetNodeId()));

        transport->SetCommandType(WebrtcTransport::CommandType::kAnswer);

        EstablishCaseSession(sessionId, peerId);
    });
}

CHIP_ERROR WebRTCProviderManager::ScheduleEndSend(uint16_t sessionId)
{
    ChipLogProgress(Camera, "ScheduleEndSend called.");

    return DeviceLayer::SystemLayer().ScheduleLambda([this, sessionId]() {
        WebrtcTransport * transport = GetTransport(sessionId);
        if (transport == nullptr)
        {
            return;
        }

        WebrtcTransport::RequestArgs requestArgs = transport->GetRequestArgs();
        chip::ScopedNodeId peerId                = requestArgs.peerId;
        ChipLogProgress(Camera, "Sending End command to node " ChipLogFormatX64, ChipLogValueX64(peerId.GetNodeId()));

        transport->SetCommandType(WebrtcTransport::CommandType::kEnd);

        EstablishCaseSession(sessionId, peerId);
    });
}

void WebRTCProviderManager::ScheduleICECandidatesSend(uint16_t sessionId)
{
    ChipLogProgress(Camera, "ScheduleICECandidatesSend called.");

    TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().ScheduleLambda([this, sessionId]() {
        WebrtcTransport * transport = GetTransport(sessionId);
        if (transport == nullptr)
        {
            return;
        }

        WebrtcTransport::RequestArgs requestArgs = transport->GetRequestArgs();
        chip::ScopedNodeId peerId                = requestArgs.peerId;
        ChipLogProgress(Camera, "Sending ICECandidates command to node " ChipLogFormatX64, ChipLogValueX64(peerId.GetNodeId()));

        transport->SetCommandType(WebrtcTransport::CommandType::kICECandidates);

        EstablishCaseSession(sessionId, peerId);
    });
}

void WebRTCProviderManager::EstablishCaseSession(uint16_t sessionId, const ScopedNodeId & peerId)
{
    auto & callbacks = mSessionCaseCallbacks[sessionId];
    if (!callbacks)
    {
        callbacks = std::make_unique<SessionCaseCallbacks>(*this, sessionId);
    }

    CASESessionManager * caseSessionMgr = Server::GetInstance().GetCASESessionManager();
    VerifyOrDie(caseSessionMgr != nullptr);

    // WebRTC commands carry SDP and candidate lists, so they need a large payload session.
    caseSessionMgr->FindOrEstablishSession(peerId, &callbacks->onConnected, &callbacks->onConnectionFailure,
                                           TransportPayloadCapability::kLargePayload);
}

void WebRTCProviderManager::OnDeviceConnected(void * context, Messaging::ExchangeManager & exchangeMgr,
                                              const SessionHandle & sessionHandle)
{
    auto * callbacks = static_cast<SessionCaseCallbacks *>(context);
    // CleanupSession() below can destroy the callbacks, so their fields are copied first.
    WebRTCProviderManager & self = callbacks->manager;
    const uint16_t sessionId     = callbacks->sessionId;

    WebrtcTransport * transport = self.GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "OnDeviceConnected:: transport not found for sessionId: %u", sessionId);
        return;
    }

    // The requestor accepts a command only if its session ID names a session whose peer and fabric are the sender of the
    // command, so the command goes only to the session's own requestor.
    if (sessionHandle->GetPeer() != transport->GetRequestArgs().peerId)
    {
        ChipLogError(Camera, "OnDeviceConnected:: CASE session peer is not the requestor of session %u", sessionId);
        if (transport->IsEnding())
        {
            self.CleanupSession(sessionId);
        }
        return;
    }

    ChipLogProgress(Camera, "CASE session established, sending command with Command Type: %d, for sessionID: %u",
                    static_cast<int>(transport->GetCommandType()), sessionId);

    CHIP_ERROR err = CHIP_NO_ERROR;

    switch (transport->GetCommandType())
    {
    case WebrtcTransport::CommandType::kOffer:
        err = self.SendOfferCommand(exchangeMgr, sessionHandle, sessionId);
        transport->MoveToState(WebrtcTransport::State::Idle);
        break;

    case WebrtcTransport::CommandType::kAnswer:
        err = self.SendAnswerCommand(exchangeMgr, sessionHandle, sessionId);
        transport->MoveToState(WebrtcTransport::State::Idle);
        if (err == CHIP_NO_ERROR && transport->GetSendICECandidatesAfterAnswer())
        {
            transport->SetSendICECandidatesAfterAnswer(false);
            transport->MoveToState(WebrtcTransport::State::SendingICECandidates);
            self.ScheduleICECandidatesSend(sessionId);
        }
        break;
    case WebrtcTransport::CommandType::kICECandidates:
        err = self.SendICECandidatesCommand(exchangeMgr, sessionHandle, sessionId);
        transport->MoveToState(WebrtcTransport::State::Idle);
        break;
    case WebrtcTransport::CommandType::kEnd:
        err = self.SendEndCommand(exchangeMgr, sessionHandle, sessionId, transport->GetEndReason());
        self.CleanupSession(sessionId);
        break;
    default:
        err = CHIP_ERROR_INVALID_ARGUMENT;
        break;
    }

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "OnDeviceConnected::SendCommand failed: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

void WebRTCProviderManager::OnDeviceConnectionFailure(void * context, const ScopedNodeId & peerId, CHIP_ERROR err)
{
    LogErrorOnFailure(err);
    auto * callbacks = static_cast<SessionCaseCallbacks *>(context);
    // CleanupSession() below destroys the callbacks, so their fields are copied first.
    WebRTCProviderManager & self = callbacks->manager;
    const uint16_t sessionId     = callbacks->sessionId;

    // A session sending End has already stopped its media and is ended on the camera, so it is cleaned up as after a
    // delivered End. Otherwise a requestor that cannot be reached would keep the session and its streams allocated.
    WebrtcTransport * transport = self.GetTransport(sessionId);
    if (transport != nullptr && transport->IsEnding())
    {
        ChipLogError(Camera, "End for session %u could not be delivered; cleaning up the session", sessionId);
        self.CleanupSession(sessionId);
    }
}

void WebRTCProviderManager::CleanupSession(uint16_t sessionId)
{
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogProgress(Camera, "Transport not found for session %u; session may have already been cleaned up", sessionId);
        return;
    }

    // Release the Video and Audio Streams from the CameraAVStreamManagement
    // cluster and update the reference counts.
    TEMPORARY_RETURN_IGNORED ReleaseAudioVideoStreams(sessionId);

    // Unregister the transport from the media controller
    UnregisterWebrtcTransport(sessionId);

    // Close the peer connection
    transport->ClosePeerConnection();

    // Destroying the callbacks cancels a CASE setup still pending for this session.
    mSessionCaseCallbacks.erase(sessionId);

    // Finally, remove and destroy the transport
    mWebrtcTransportMap.erase(sessionId);

    // Sessions the camera ends itself never get an EndSession from the requestor, so CurrentSessions is updated here.
    if (mWebRTCTransportProvider != nullptr)
    {
        mWebRTCTransportProvider->RemoveSession(sessionId);
    }

    ChipLogProgress(Camera, "Session %u cleanup completed", sessionId);
}

WebrtcTransport * WebRTCProviderManager::GetTransport(uint16_t sessionId)
{
    WebrtcTransport * transport = nullptr;
    if (mWebrtcTransportMap.find(sessionId) != mWebrtcTransportMap.end())
    {
        transport = mWebrtcTransportMap[sessionId].get();
    }

    return transport;
}

void WebRTCProviderManager::PrivacyModesChanged()
{
    VerifyOrReturn(mCameraDevice != nullptr, ChipLogError(Camera, "CameraDeviceInterface not initialized"));
    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();

    std::vector<uint16_t> unscheduledSessions;
    for (auto & [sessionId, transport] : mWebrtcTransportMap)
    {
        if (transport == nullptr || !avsmController.IsStreamUsagePausedByPrivacy(transport->GetRequestArgs().streamUsage))
        {
            continue;
        }

        transport->StopMedia();
        if (!transport->IsEnding())
        {
            transport->MarkEnding(WebRTCEndReasonEnum::kPrivacyMode);
            if (ScheduleEndSend(sessionId) != CHIP_NO_ERROR)
            {
                unscheduledSessions.push_back(sessionId);
            }
        }
    }

    // CleanupSession() removes the session from mWebrtcTransportMap, so it runs after the loop.
    for (uint16_t sessionId : unscheduledSessions)
    {
        ChipLogError(Camera, "End for session %u could not be scheduled; cleaning up the session", sessionId);
        CleanupSession(sessionId);
    }
}

CHIP_ERROR WebRTCProviderManager::SendOfferCommand(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle,
                                                   uint16_t sessionId)
{
    auto onSuccess = [](const ConcreteCommandPath & commandPath, const StatusIB & status, const auto & dataResponse) {
        ChipLogProgress(Camera, "Offer command succeeds");
    };

    auto onFailure = [](CHIP_ERROR error) { ChipLogError(Camera, "Offer command failed: %" CHIP_ERROR_FORMAT, error.Format()); };

    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "Offer command failed, WebTransport not found for sessionId: %u", sessionId);
        return CHIP_ERROR_INTERNAL;
    }

    CHIP_FAULT_INJECT(chip::FaultInjection::kFault_ModifyWebRTCOfferSessionId, sessionId++);

    // Build the command
    WebRTCTransportRequestor::Commands::Offer::Type command;
    command.webRTCSessionID = sessionId;
    std::string localSdp    = transport->GetLocalDescription();
    command.sdp             = CharSpan::fromCharString(localSdp.c_str());

    WebrtcTransport::RequestArgs args = transport->GetRequestArgs();
    // Now invoke the command using the found session handle
    return Controller::InvokeCommandRequest(&exchangeMgr, sessionHandle, args.originatingEndpointId, command, onSuccess, onFailure,
                                            /* timedInvokeTimeoutMs = */ NullOptional, /* responseTimeout = */ NullOptional,
                                            /* outCancelFn = */ nullptr, /*allowLargePayload = */ true);
}

void WebRTCProviderManager::OnLocalDescription(const std::string & sdp, SDPType type, const uint16_t sessionId)
{
    CHIP_ERROR err = ScheduleOnMatterThread([this, sdp, type, sessionId]() { HandleLocalDescription(sdp, type, sessionId); });
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to schedule the local description of session %u: %" CHIP_ERROR_FORMAT, sessionId,
                     err.Format());
    }
}

void WebRTCProviderManager::OnICECandidate(const ICECandidateInfo & candidateInfo, const uint16_t sessionId)
{
    CHIP_ERROR err = ScheduleOnMatterThread([this, candidateInfo, sessionId]() {
        WebrtcTransport * transport = GetTransport(sessionId);
        if (transport == nullptr)
        {
            ChipLogError(Camera, "OnICECandidate: WebTransport not found for sessionId: %u", sessionId);
            return;
        }
        transport->AddLocalCandidate(candidateInfo);
    });
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to schedule a local ICE candidate of session %u: %" CHIP_ERROR_FORMAT, sessionId,
                     err.Format());
    }
}

void WebRTCProviderManager::HandleLocalDescription(const std::string & sdp, SDPType type, uint16_t sessionId)
{
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "OnLocalDescription: WebTransport not found for sessionId: %u", sessionId);
        return;
    }

    if (!transport->SetLocalDescription(sdp, type))
    {
        return;
    }

    WebrtcTransport::State state = transport->GetState();

    const char * typeStr = (type == SDPType::Offer) ? "offer" : "answer";
    std::string localSdp = sdp;
    ChipLogProgress(Camera, "Local Description (%s):", typeStr);
    ChipLogProgress(Camera, "%s", localSdp.c_str());

    switch (state)
    {
    case WebrtcTransport::State::SendingOffer:
        ScheduleOfferSend(sessionId);
        break;
    case WebrtcTransport::State::SendingAnswer:
        ScheduleAnswerSend(sessionId);
        break;
    default:
        break;
    }
}

void WebRTCProviderManager::OnConnectionStateChanged(bool connected, const uint16_t sessionId)
{
    ChipLogProgress(Camera, "Connection state changed for session %u: %s", sessionId, connected ? "connected" : "disconnected");

    // libdatachannel calls this on its own thread while holding its callback lock, so all work goes to the Matter thread.
    // Safe to capture 'this': WebRTCProviderManager is a member of the global CameraDevice, which lives for the whole program.
    TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().ScheduleLambda([this, sessionId, connected]() {
        // Cancel any pending connection timeout timer for this session
        CancelConnectionTimer(sessionId);
        if (connected)
        {
            RegisterWebrtcTransport(sessionId);
        }
        else
        {
            ChipLogProgress(Camera, "Peer connection closed for session %u, cleaning up resources", sessionId);
            CleanupSession(sessionId);
        }
    });
}

CHIP_ERROR WebRTCProviderManager::SendAnswerCommand(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle,
                                                    uint16_t sessionId)
{
    auto onSuccess = [](const ConcreteCommandPath & commandPath, const StatusIB & status, const auto & dataResponse) {
        ChipLogProgress(Camera, "Answer command succeeds");
    };

    auto onFailure = [](CHIP_ERROR error) { ChipLogError(Camera, "Answer command failed: %" CHIP_ERROR_FORMAT, error.Format()); };

    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "Answer command failed, WebTransport not found for sessionId: %u", sessionId);
        return CHIP_ERROR_INTERNAL;
    }

    CHIP_FAULT_INJECT(chip::FaultInjection::kFault_ModifyWebRTCAnswerSessionId, sessionId++);

    // Build the command
    WebRTCTransportRequestor::Commands::Answer::Type command;
    command.webRTCSessionID = sessionId;
    std::string localSdp    = transport->GetLocalDescription();
    command.sdp             = CharSpan::fromCharString(localSdp.c_str());

    WebrtcTransport::RequestArgs requestArgs = transport->GetRequestArgs();
    // Now invoke the command using the found session handle
    return Controller::InvokeCommandRequest(&exchangeMgr, sessionHandle, requestArgs.originatingEndpointId, command, onSuccess,
                                            onFailure,
                                            /* timedInvokeTimeoutMs = */ NullOptional, /* responseTimeout = */ NullOptional,
                                            /* outCancelFn = */ nullptr, /*allowLargePayload = */ true);
}

CHIP_ERROR WebRTCProviderManager::SendICECandidatesCommand(Messaging::ExchangeManager & exchangeMgr,
                                                           const SessionHandle & sessionHandle, uint16_t sessionId)
{
    auto onSuccess = [](const ConcreteCommandPath & commandPath, const StatusIB & status, const auto & dataResponse) {
        ChipLogProgress(Camera, "ICECandidates command succeeds");
    };

    auto onFailure = [](CHIP_ERROR error) {
        ChipLogError(Camera, "ICECandidates command failed: %" CHIP_ERROR_FORMAT, error.Format());
    };

    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "WebTransport not found for the sessionId: %u", sessionId);
        return CHIP_ERROR_INTERNAL;
    }

    const std::vector<ICECandidateInfo> & localCandidates = transport->GetCandidates();

    // Build the command
    WebRTCTransportRequestor::Commands::ICECandidates::Type command;

    if (localCandidates.empty())
    {
        ChipLogError(Camera, "No local ICE candidates to send");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    std::vector<ICECandidateStruct> iceCandidateStructList;
    for (const auto & candidateInfo : localCandidates)
    {
        ICECandidateStruct iceCandidate;
        iceCandidate.candidate = CharSpan(candidateInfo.candidate.data(), candidateInfo.candidate.size());

        // Set SDPMid if available
        if (!candidateInfo.mid.empty())
        {
            iceCandidate.SDPMid.SetNonNull(CharSpan(candidateInfo.mid.data(), candidateInfo.mid.size()));
        }
        else
        {
            iceCandidate.SDPMid.SetNull();
        }

        // Set SDPMLineIndex if valid
        if (candidateInfo.mlineIndex >= 0)
        {
            iceCandidate.SDPMLineIndex.SetNonNull(static_cast<uint16_t>(candidateInfo.mlineIndex));
        }
        else
        {
            iceCandidate.SDPMLineIndex.SetNull();
        }

        iceCandidateStructList.push_back(iceCandidate);
    }

    CHIP_FAULT_INJECT(chip::FaultInjection::kFault_ModifyWebRTCICECandidatesSessionId, sessionId++);
    CHIP_FAULT_INJECT(chip::FaultInjection::kFault_EmptyWebRTCICECandidatesList, iceCandidateStructList.clear());

    command.webRTCSessionID = sessionId;
    if (iceCandidateStructList.empty())
    {
        command.ICECandidates = DataModel::List<const ICECandidateStruct>();
    }
    else
    {
        command.ICECandidates =
            DataModel::List<const ICECandidateStruct>(iceCandidateStructList.data(), iceCandidateStructList.size());
    }

    WebrtcTransport::RequestArgs requestArgs = transport->GetRequestArgs();
    // Now invoke the command using the found session handle
    return Controller::InvokeCommandRequest(&exchangeMgr, sessionHandle, requestArgs.originatingEndpointId, command, onSuccess,
                                            onFailure,
                                            /* timedInvokeTimeoutMs = */ NullOptional, /* responseTimeout = */ NullOptional,
                                            /* outCancelFn = */ nullptr, /*allowLargePayload = */ true);
}

CHIP_ERROR WebRTCProviderManager::SendEndCommand(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle,
                                                 uint16_t sessionId, WebRTCEndReasonEnum endReason)
{
    auto onSuccess = [](const ConcreteCommandPath & commandPath, const StatusIB & status, const auto & dataResponse) {
        ChipLogProgress(Camera, "End command succeeds");
    };

    auto onFailure = [](CHIP_ERROR error) { ChipLogError(Camera, "End command failed: %" CHIP_ERROR_FORMAT, error.Format()); };

    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "WebTransport not found for the sessionId: %u", sessionId);
        return CHIP_ERROR_INTERNAL;
    }

    // Build the command
    WebRTCTransportRequestor::Commands::End::Type command;

    command.webRTCSessionID = sessionId;
    command.reason          = endReason;

    WebrtcTransport::RequestArgs requestArgs = transport->GetRequestArgs();
    // Now invoke the command using the found session handle
    return Controller::InvokeCommandRequest(&exchangeMgr, sessionHandle, requestArgs.originatingEndpointId, command, onSuccess,
                                            onFailure,
                                            /* timedInvokeTimeoutMs = */ NullOptional, /* responseTimeout = */ NullOptional,
                                            /* outCancelFn = */ nullptr, /*allowLargePayload = */ true);
}

CHIP_ERROR WebRTCProviderManager::AcquireAudioVideoStreams(uint16_t sessionId)
{
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "WebTransport not found for the sessionId: %u", sessionId);
        return CHIP_ERROR_INTERNAL;
    }

    // A re-offer acquires the streams of its new RequestArgs, then releases those the session held before. Acquiring first
    // keeps a stream that both offers use above 0 throughout.
    WebrtcTransport::HeldStreams previous = transport->GetHeldStreams();
    WebrtcTransport::RequestArgs args     = transport->GetRequestArgs();

    auto & avsmController = mCameraDevice->GetCameraAVStreamMgmtController();
    ReturnErrorOnFailure(avsmController.OnTransportAcquireAudioVideoStreams(args.audioStreams, args.videoStreams));
    transport->SetHeldStreams({ args.audioStreams, args.videoStreams });
    return avsmController.OnTransportReleaseAudioVideoStreams(previous.audioStreams, previous.videoStreams);
}

CHIP_ERROR WebRTCProviderManager::ReleaseAudioVideoStreams(uint16_t sessionId)
{
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogError(Camera, "WebTransport not found for the sessionId: %u", sessionId);
        return CHIP_ERROR_INTERNAL;
    }

    // Only the streams the session acquired are released. Releasing others would remove references that other sessions and
    // transports hold.
    WebrtcTransport::HeldStreams held = transport->GetHeldStreams();
    transport->SetHeldStreams({});

    return mCameraDevice->GetCameraAVStreamMgmtController().OnTransportReleaseAudioVideoStreams(held.audioStreams,
                                                                                                held.videoStreams);
}

void WebRTCProviderManager::StartConnectionTimer(uint16_t sessionId)
{
    // Cancel any existing timer for this session
    CancelConnectionTimer(sessionId);

    auto * ctx     = chip::Platform::New<ConnectionTimeoutContext>();
    ctx->manager   = this;
    ctx->sessionId = sessionId;

    CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(chip::System::Clock::Seconds32(kConnectionTimeoutSeconds),
                                                           OnConnectionTimeoutCallback, ctx);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Camera, "Failed to start connection timeout timer for session %u: %" CHIP_ERROR_FORMAT, sessionId,
                     err.Format());
        chip::Platform::Delete(ctx);
    }
    else
    {
        // Store the context for potential cancellation
        mConnectionTimerContexts[sessionId] = ctx;
    }
}

void WebRTCProviderManager::CancelConnectionTimer(uint16_t sessionId)
{
    auto it = mConnectionTimerContexts.find(sessionId);
    if (it != mConnectionTimerContexts.end())
    {
        ConnectionTimeoutContext * ctx = it->second;
        DeviceLayer::SystemLayer().CancelTimer(OnConnectionTimeoutCallback, ctx);
        chip::Platform::Delete(ctx);
        mConnectionTimerContexts.erase(it);
        ChipLogProgress(Camera, "Cancelled connection timeout timer for session %u", sessionId);
    }
}

void WebRTCProviderManager::OnConnectionTimeoutCallback(chip::System::Layer * systemLayer, void * context)
{
    auto * ctx = static_cast<ConnectionTimeoutContext *>(context);

    // Remove from the map before handling timeout (timer already fired)
    ctx->manager->mConnectionTimerContexts.erase(ctx->sessionId);
    ctx->manager->HandleConnectionTimeout(ctx->sessionId);
    chip::Platform::Delete(ctx);
}

void WebRTCProviderManager::HandleConnectionTimeout(uint16_t sessionId)
{
    WebrtcTransport * transport = GetTransport(sessionId);
    if (transport == nullptr)
    {
        ChipLogProgress(Camera, "Session: %u was already cleaned up", sessionId);
        return;
    }

    ChipLogError(Camera, "Connection timeout for session %u after %u seconds, cleaning up stale session", sessionId,
                 kConnectionTimeoutSeconds);
    CleanupSession(sessionId);
}
