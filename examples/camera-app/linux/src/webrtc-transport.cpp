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

#include "webrtc-abstract.h"
#include <lib/support/logging/CHIPLogging.h>
#include <webrtc-transport.h>

WebrtcTransport::WebrtcTransport()
{
    ChipLogProgress(Camera, "WebrtcTransport created");
    mRequestArgs = {}; // Default initialize request arguments
}

WebrtcTransport::~WebrtcTransport()
{
    ClosePeerConnection();
    ChipLogProgress(Camera, "WebrtcTransport destroyed for sessionID: [%u]", mRequestArgs.sessionId);
}

void WebrtcTransport::SetCallbacks(OnTransportLocalDescriptionCallback onLocalDescription,
                                   OnTransportConnectionStateCallback onConnectionState)
{
    mOnLocalDescription = onLocalDescription;
    mOnConnectionState  = onConnectionState;
}

void WebrtcTransport::SetRequestArgs(const RequestArgs & args)
{
    mRequestArgs = args;
}

void WebrtcTransport::SetICEServers(const std::vector<ICEServerInfo> & servers)
{
    mICEServers = servers;
}

WebrtcTransport::RequestArgs & WebrtcTransport::GetRequestArgs()
{
    return mRequestArgs;
}

void WebrtcTransport::SendVideo(const chip::ByteSpan & data, int64_t timestamp, uint16_t videoStreamID)
{
    std::lock_guard<std::mutex> lock(mTrackStatusLock);
    if (mLocalVideoTrack && !mMediaStopped)
    {
        // TODO: Implement SFrame encryption HERE (per-transport, during RTP packetization)
        // Current state: data contains raw H.264 encoded frames from GStreamer
        //
        // SFrame encryption should happen here because:
        // 1. Each transport may have different sFrameConfig (different keys, cipher suites)
        // 2. Multiple transports can share the same video stream
        // 3. Encryption must be per-client, not per-stream
        //
        // Implementation steps:
        // if (sFrameConfig.HasValue())
        // {
        //     auto& config = sFrameConfig.Value();
        //     // 1. Encrypt H.264 payload using config.baseKey and config.cipherSuite:
        //     //    - 0x0001: AES-128-GCM-SHA256 (16 byte key)
        //     //    - 0x0002: AES-256-GCM-SHA512 (32 byte key)
        //     // 2. Build SFrame header with config.kid and frame counter
        //     // 3. Prepend SFrame header to encrypted payload
        //     // 4. Pass encrypted data to RTP packetization
        //     //    Result: [RTP Header | SFrame Header | Encrypted(H.264)]
        // }
        // else
        // {
        //     // No encryption - pass raw H.264 to RTP packetization
        // }

        mLocalVideoTrack->SendFrame(data, timestamp);
    }
}

// Implementation of SendAudio method
void WebrtcTransport::SendAudio(const chip::ByteSpan & data, int64_t timestamp, uint16_t audioStreamID)
{
    std::lock_guard<std::mutex> lock(mTrackStatusLock);
    if (mLocalAudioTrack && !mMediaStopped)
    {
        // TODO: Implement SFrame encryption HERE (per-transport, during RTP packetization)
        // Current state: data contains raw Opus encoded frames from GStreamer
        //
        // SFrame encryption should happen here because:
        // 1. Each transport may have different sFrameConfig (different keys, cipher suites)
        // 2. Multiple transports can share the same audio stream
        // 3. Encryption must be per-client, not per-stream
        //
        // Implementation steps:
        // if (sFrameConfig.HasValue())
        // {
        //     auto& config = sFrameConfig.Value();
        //     // 1. Encrypt Opus payload using config.baseKey and config.cipherSuite:
        //     //    - 0x0001: AES-128-GCM-SHA256 (16 byte key)
        //     //    - 0x0002: AES-256-GCM-SHA512 (32 byte key)
        //     // 2. Build SFrame header with config.kid and frame counter
        //     // 3. Prepend SFrame header to encrypted payload
        //     // 4. Pass encrypted data to RTP packetization
        //     //    Result: [RTP Header | SFrame Header | Encrypted(Opus)]
        // }
        // else
        // {
        //     // No encryption - pass raw Opus to RTP packetization
        // }

        mLocalAudioTrack->SendFrame(data, timestamp);
    }
}

// Implementation of SendAudioVideo method
void WebrtcTransport::SendAudioVideo(const chip::ByteSpan & data, uint16_t videoStreamID, uint16_t audioStreamID)
{
    // Placeholder for actual WebRTC implementation to send synchronized audio/video data
}

// Implementation of CanSendVideo method
bool WebrtcTransport::CanSendVideo()
{
    return !mMediaStopped && mLocalVideoTrack != nullptr && mLocalVideoTrack->IsReady();
}

// Implementation of CanSendAudio method
bool WebrtcTransport::CanSendAudio()
{
    return !mMediaStopped && mLocalAudioTrack != nullptr && mLocalAudioTrack->IsReady();
}

const char * WebrtcTransport::GetStateStr() const
{
    switch (mState)
    {
    case State::Idle:
        return "Idle";

    case State::SendingOffer:
        return "SendingOffer";

    case State::SendingAnswer:
        return "SendingAnswer";

    case State::SendingICECandidates:
        return "SendingICECandidates";

    case State::SendingEnd:
        return "SendingEnd";
    }
    return "N/A";
}

void WebrtcTransport::StopMedia()
{
    std::lock_guard<std::mutex> lock(mTrackStatusLock);
    mMediaStopped = true;
}

void WebrtcTransport::MarkEnding(chip::app::Clusters::Globals::WebRTCEndReasonEnum reason)
{
    mEndReason   = reason;
    mCommandType = CommandType::kEnd;
    MoveToState(State::SendingEnd);
}

void WebrtcTransport::MoveToState(const State targetState)
{
    if (IsEnding() && targetState != State::SendingEnd)
    {
        ChipLogProgress(Camera, "WebrtcTransport is sending End; not moving to state %u", static_cast<unsigned>(targetState));
        return;
    }
    mState = targetState;
    ChipLogProgress(Camera, "WebrtcTransport moving to [ %s ]", GetStateStr());
}

void WebrtcTransport::SetCommandType(const CommandType commandtype)
{
    if (mCommandType == CommandType::kEnd && commandtype != CommandType::kEnd)
    {
        ChipLogProgress(Camera, "WebrtcTransport is sending End; not changing the pending command");
        return;
    }
    mCommandType = commandtype;
}

void WebrtcTransport::Start()
{
    if (mPeerConnection.get())
    {
        ChipLogProgress(Camera, "Start, mPeerConnection is already created");
        return;
    }

    mPeerConnection = CreateWebRTCPeerConnection(mICEServers);

    mPeerConnection->SetCallbacks([this](const std::string & sdp, SDPType type) { this->OnLocalDescription(sdp, type); },
                                  [this](const ICECandidateInfo & candidateInfo) { this->OnICECandidate(candidateInfo); },
                                  [this](bool connected) { this->OnConnectionStateChanged(connected); },
                                  [this](std::shared_ptr<WebRTCTrack> track) { this->OnTrack(track); });
}

void WebrtcTransport::Stop()
{
    ClearLocalTracks();
    if (mPeerConnection != nullptr)
    {
        mPeerConnection->Close();
    }
}

void WebrtcTransport::ClearLocalTracks()
{
    std::lock_guard<std::mutex> lock(mTrackStatusLock);
    mLocalVideoTrack = nullptr;
    mLocalAudioTrack = nullptr;
}

void WebrtcTransport::AddVideoTrack(const std::string & videoMid, int payloadType)
{
    if (mPeerConnection != nullptr)
    {
        // Adding local tracks to send video data to remote peer
        mLocalVideoTrack = mPeerConnection->AddTrack(MediaType::Video, videoMid, payloadType);
    }
}

void WebrtcTransport::AddAudioTrack(const std::string & audioMid, int payloadType)
{
    if (mPeerConnection != nullptr)
    {
        // Adding local tracks to send audio data to remote peer
        mLocalAudioTrack = mPeerConnection->AddTrack(MediaType::Audio, audioMid, payloadType);
    }
}

void WebrtcTransport::AddRemoteCandidate(const std::string & candidate, const std::string & mid)
{
    ChipLogProgress(Camera, "Adding remote candidate for sessionID: %u", mRequestArgs.sessionId);
    mPeerConnection->AddRemoteCandidate(candidate, mid);
}

// WebRTC Callbacks
void WebrtcTransport::OnLocalDescription(const std::string & sdp, SDPType type)
{
    ChipLogProgress(Camera, "Local description received for sessionID: %u", mRequestArgs.sessionId);

    // Only the description this state is producing goes to the peer
    if ((mState == State::SendingAnswer && type != SDPType::Answer) || (mState == State::SendingOffer && type != SDPType::Offer))
    {
        ChipLogProgress(Camera, "Ignoring local description of the wrong type for state %s", GetStateStr());
        return;
    }

    mLocalSdp     = sdp;
    mLocalSdpType = type;
    if (mOnLocalDescription)
        mOnLocalDescription(sdp, type, mRequestArgs.sessionId);
}

bool WebrtcTransport::ClosePeerConnection()
{
    ClearLocalTracks();
    std::shared_ptr<WebRTCPeerConnection> peerConnection = std::move(mPeerConnection);
    if (peerConnection == nullptr)
    {
        return false;
    }
    peerConnection->Close();

    return true;
}

void WebrtcTransport::OnICECandidate(const ICECandidateInfo & candidateInfo)
{
    ChipLogProgress(Camera, "ICE Candidate received for sessionID: %u", mRequestArgs.sessionId);
    mLocalCandidates.push_back(candidateInfo);
    ChipLogProgress(Camera, "Local Candidate:");
    ChipLogProgress(Camera, "%s", candidateInfo.candidate.c_str());
    ChipLogProgress(Camera, "  mid: %s, mlineIndex: %d", candidateInfo.mid.c_str(), candidateInfo.mlineIndex);
}

void WebrtcTransport::OnConnectionStateChanged(bool connected)
{
    ChipLogProgress(Camera, "Connection state changed for sessionID: %u", mRequestArgs.sessionId);
    if (mOnConnectionState)
        mOnConnectionState(connected, mRequestArgs.sessionId);
}

void WebrtcTransport::OnTrack(std::shared_ptr<WebRTCTrack> track)
{
    // Only logging the track addition here as it's not used in the current implementation. In future, we can add functionality to
    // handle
    ChipLogProgress(Camera, "Remote track added for the sessionID: %u, type: %s", mRequestArgs.sessionId, track->GetType().c_str());
}
