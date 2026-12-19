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

#include "transport.h"
#include "webrtc-abstract.h"
#include <app-common/zap-generated/cluster-enums.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/ScopedNodeId.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

using OnTransportLocalDescriptionCallback = std::function<void(const std::string & sdp, SDPType type, uint16_t sessionId)>;
using OnTransportICECandidateCallback     = std::function<void(const ICECandidateInfo & candidateInfo, uint16_t sessionId)>;
using OnTransportConnectionStateCallback  = std::function<void(bool connected, uint16_t sessionId)>;

// Derived class for WebRTC transport
class WebrtcTransport : public Transport
{
public:
    enum class CommandType : uint8_t
    {
        kUndefined     = 0,
        kOffer         = 1,
        kAnswer        = 2,
        kICECandidates = 3,
        kEnd           = 4,
    };

    enum class State : uint8_t
    {
        Idle,                 ///< Default state, no communication initiated yet
        SendingOffer,         ///< Sending Offer command from camera
        SendingAnswer,        ///< Sending Answer command from camera
        SendingICECandidates, ///< Sending ICECandidates command from camera
        SendingEnd,           ///< Sending End command from camera
    };

    struct RequestArgs
    {
        uint16_t sessionId;
        std::vector<uint16_t> videoStreams;
        std::vector<uint16_t> audioStreams;
        chip::NodeId peerNodeId;
        chip::FabricIndex fabricIndex;
        chip::EndpointId originatingEndpointId;
        chip::ScopedNodeId peerId;
        chip::app::Clusters::Globals::StreamUsageEnum streamUsage;
    };

    WebrtcTransport();

    ~WebrtcTransport();

    // Call before Start(). libdatachannel calls the callbacks on its own threads, so they must not use the transport; the receiver
    // handles them on the Matter thread.
    void SetCallbacks(OnTransportLocalDescriptionCallback onLocalDescription, OnTransportICECandidateCallback onICECandidate,
                      OnTransportConnectionStateCallback onConnectionState);

    void MoveToState(const State targetState);
    const char * GetStateStr() const;

    State GetState() { return mState; }

    // Stops sending media. No frame is sent after this returns.
    // Privacy calls this before the End is sent, because the End waits on a CASE session that may never be established.
    void StopMedia();

    // Makes End, with this reason, the last command of the session.
    // Later state and command changes are ignored, so signaling cannot replace the pending End.
    void MarkEnding(chip::app::Clusters::Globals::WebRTCEndReasonEnum reason);
    bool IsEnding() const { return mState == State::SendingEnd; }
    chip::app::Clusters::Globals::WebRTCEndReasonEnum GetEndReason() const { return mEndReason; }

    // Send video data for a given stream ID
    void SendVideo(const chip::ByteSpan & data, int64_t timestamp, uint16_t videoStreamID) override;

    // Send audio data for a given stream ID
    void SendAudio(const chip::ByteSpan & data, int64_t timestamp, uint16_t audioStreamID) override;

    // Send synchronized audio/video data for given audio and video stream IDs
    void SendAudioVideo(const chip::ByteSpan & data, uint16_t videoStreamID, uint16_t audioStreamID) override;

    // Indicates that the transport is ready to send video data
    bool CanSendVideo() override;

    // Indicates that the transport is ready to send audio data
    bool CanSendAudio() override;

    // Takes care of creation WebRTC peer connection and registering the necessary callbacks
    void Start();

    // Stops WebRTC peer connection and cleanup
    void Stop();

    // Adds video track to the peerconnection with H264 codec with default payload type as 96
    void AddVideoTrack(const std::string & videoMid = "video", int payloadType = 96);

    // Adds audio track to the peerconnection with opus codec with default payload type as 111
    void AddAudioTrack(const std::string & audioMid = "audio", int payloadType = 111);

    // Set ICE servers to use when creating the underlying PeerConnection. Call this before Start().
    void SetICEServers(const std::vector<ICEServerInfo> & servers);

    std::shared_ptr<WebRTCPeerConnection> GetPeerConnection() { return mPeerConnection; }

    std::string GetLocalDescription() { return mLocalSdp; }

    void SetSdpAnswer(std::string localSdp) { mLocalSdp = localSdp; }

    const std::vector<ICECandidateInfo> & GetCandidates() { return mLocalCandidates; }

    void SetCandidates(std::vector<ICECandidateInfo> candidates) { mLocalCandidates = candidates; }

    void AddRemoteCandidate(const std::string & candidate, const std::string & mid);

    bool ClosePeerConnection();

    void SetCommandType(const CommandType commandtype);

    CommandType GetCommandType() { return mCommandType; }

    // Set when the peer sends ICE candidates before the camera's Answer is sent: the camera then sends its own
    // candidates right after the Answer.
    void SetSendICECandidatesAfterAnswer(bool send) { mSendICECandidatesAfterAnswer = send; }
    bool GetSendICECandidatesAfterAnswer() const { return mSendICECandidatesAfterAnswer; }

    // The streams on which the session holds a ReferenceCount. They can differ from the streams in RequestArgs: a session
    // refused for lack of resources holds none, and a re-offer replaces RequestArgs before its streams are acquired.
    struct HeldStreams
    {
        std::vector<uint16_t> audioStreams;
        std::vector<uint16_t> videoStreams;
    };
    void SetHeldStreams(HeldStreams streams) { mHeldStreams = std::move(streams); }
    const HeldStreams & GetHeldStreams() const { return mHeldStreams; }

    // Stores the local description if it is the type the current state is producing. Returns false if it was ignored.
    bool SetLocalDescription(const std::string & sdp, SDPType type);
    void AddLocalCandidate(const ICECandidateInfo & candidateInfo);

    void SetRequestArgs(const RequestArgs & args);
    RequestArgs & GetRequestArgs();

private:
    // Clears the local tracks so SendVideo and SendAudio stop sending. Close the peer connection only after this returns:
    // libdatachannel holds its callback lock while calling code that sends media, so closing under mTrackStatusLock can deadlock.
    void ClearLocalTracks();

    CommandType mCommandType = CommandType::kUndefined;
    State mState             = State::Idle;
    std::atomic<bool> mMediaStopped{ false };
    chip::app::Clusters::Globals::WebRTCEndReasonEnum mEndReason =
        chip::app::Clusters::Globals::WebRTCEndReasonEnum::kUnknownEnumValue;

    bool mSendICECandidatesAfterAnswer = false;
    HeldStreams mHeldStreams;

    std::shared_ptr<WebRTCPeerConnection> mPeerConnection;

    // Local tracks set to send the camera data to remote peer connection object
    std::shared_ptr<WebRTCTrack> mLocalVideoTrack;
    std::shared_ptr<WebRTCTrack> mLocalAudioTrack;

    std::string mLocalSdp;
    SDPType mLocalSdpType;
    std::vector<ICECandidateInfo> mLocalCandidates;

    RequestArgs mRequestArgs;
    OnTransportLocalDescriptionCallback mOnLocalDescription = nullptr;
    OnTransportICECandidateCallback mOnICECandidate         = nullptr;
    OnTransportConnectionStateCallback mOnConnectionState   = nullptr;
    std::vector<ICEServerInfo> mICEServers;

    std::mutex mTrackStatusLock;
};
