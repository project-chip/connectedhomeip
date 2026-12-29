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
#include "webrtc-abstract.h"
#include <app-common/zap-generated/cluster-enums.h>
#include <app/CASESessionManager.h>
#include <app/clusters/webrtc-transport-provider-server/WebRTCTransportProviderCluster.h>
#include <media-controller.h>
#include <system/SystemLayer.h>
#include <webrtc-transport.h>

#include <map>

namespace chip {
namespace app {
namespace Clusters {
namespace WebRTCTransportProvider {

using ICEServerDecodableStruct = chip::app::Clusters::Globals::Structs::ICEServerStruct::DecodableType;
using WebRTCSessionStruct      = chip::app::Clusters::Globals::Structs::WebRTCSessionStruct::Type;
using ICECandidateStruct       = chip::app::Clusters::Globals::Structs::ICECandidateStruct::Type;
using StreamUsageEnum          = chip::app::Clusters::Globals::StreamUsageEnum;
using WebRTCEndReasonEnum      = chip::app::Clusters::Globals::WebRTCEndReasonEnum;

class WebRTCProviderManager : public Delegate
{
public:
    WebRTCProviderManager() = default;

    ~WebRTCProviderManager() { CloseConnection(); };

    void Init();

    void CloseConnection();

    void SetMediaController(MediaController * mediaController);

    void SetWebRTCTransportProvider(WebRTCTransportProviderCluster * webRTCTransportProvider);

    CHIP_ERROR HandleSolicitOffer(const OfferRequestArgs & args, WebRTCSessionStruct & outSession,
                                  bool & outDeferredOffer) override;

    CHIP_ERROR HandleProvideOffer(const ProvideOfferRequestArgs & args, WebRTCSessionStruct & outSession) override;

    CHIP_ERROR HandleProvideAnswer(uint16_t sessionId, const std::string & sdpAnswer) override;

    CHIP_ERROR HandleProvideICECandidates(uint16_t sessionId, const std::vector<ICECandidateStruct> & candidates) override;

    CHIP_ERROR HandleEndSession(uint16_t sessionId, WebRTCEndReasonEnum reasonCode) override;

    CHIP_ERROR ValidateStreamUsage(StreamUsageEnum streamUsage, chip::Optional<std::vector<uint16_t>> & videoStreams,
                                   chip::Optional<std::vector<uint16_t>> & audioStreams) override;

    void SetCameraDevice(CameraDeviceInterface * aCameraDevice);

    CHIP_ERROR ValidateVideoStreamID(uint16_t videoStreamId) override;

    CHIP_ERROR ValidateAudioStreamID(uint16_t audioStreamId) override;

    CHIP_ERROR ValidateVideoStreams(const std::vector<uint16_t> & videoStreams) override;

    CHIP_ERROR ValidateAudioStreams(const std::vector<uint16_t> & audioStreams) override;

    CHIP_ERROR IsStreamUsageSupported(StreamUsageEnum streamUsage) override;

    CHIP_ERROR IsHardPrivacyModeActive(bool & isActive) override;

    CHIP_ERROR IsSoftRecordingPrivacyModeActive(bool & isActive) override;

    CHIP_ERROR IsSoftLivestreamPrivacyModeActive(bool & isActive) override;

    bool HasAllocatedVideoStreams() override;

    bool HasAllocatedAudioStreams() override;

    CHIP_ERROR ValidateSFrameConfig(uint16_t cipherSuite, size_t baseKeyLength) override;

    CHIP_ERROR IsUTCTimeNull(bool & isNull) override;

    // Called after a privacy mode attribute changes. Ends, with reason PrivacyMode, every session whose StreamUsage the
    // privacy modes now pause.
    void PrivacyModesChanged();

private:
    std::string ExtractMidFromSdp(const std::string & sdp, const std::string & mediaType);

    void ScheduleOfferSend(uint16_t sessionId);

    void ScheduleICECandidatesSend(uint16_t sessionId);

    void ScheduleAnswerSend(uint16_t sessionId);

    // On error the End is not queued and the caller must clean up the session.
    CHIP_ERROR ScheduleEndSend(uint16_t sessionId);

    void RegisterWebrtcTransport(uint16_t sessionId);

    void UnregisterWebrtcTransport(uint16_t sessionId);

    CHIP_ERROR SendOfferCommand(chip::Messaging::ExchangeManager & exchangeMgr, const chip::SessionHandle & sessionHandle,
                                uint16_t sessionId);

    CHIP_ERROR SendAnswerCommand(chip::Messaging::ExchangeManager & exchangeMgr, const chip::SessionHandle & sessionHandle,
                                 uint16_t sessionId);

    CHIP_ERROR SendICECandidatesCommand(chip::Messaging::ExchangeManager & exchangeMgr, const chip::SessionHandle & sessionHandle,
                                        uint16_t sessionId);

    CHIP_ERROR SendEndCommand(chip::Messaging::ExchangeManager & exchangeMgr, const chip::SessionHandle & sessionHandle,
                              uint16_t sessionId, WebRTCEndReasonEnum endReason);

    CHIP_ERROR AcquireAudioVideoStreams(uint16_t sessionId);

    CHIP_ERROR ReleaseAudioVideoStreams(uint16_t sessionId);

    static void OnDeviceConnected(void * context, chip::Messaging::ExchangeManager & exchangeMgr,
                                  const chip::SessionHandle & sessionHandle);

    static void OnDeviceConnectionFailure(void * context, const chip::ScopedNodeId & peerId, CHIP_ERROR error);

    // WebRTC Callbacks. libdatachannel calls these on its own threads; they post their work to the Matter thread.
    void OnLocalDescription(const std::string & sdp, SDPType type, const uint16_t sessionId);
    void OnICECandidate(const ICECandidateInfo & candidateInfo, const uint16_t sessionId);
    void OnConnectionStateChanged(bool connected, const uint16_t sessionId);

    void HandleLocalDescription(const std::string & sdp, SDPType type, uint16_t sessionId);

    // Releases the session's streams, destroys its transport and removes it from CurrentSessions. Must be called on the Matter
    // thread.
    void CleanupSession(uint16_t sessionId);

    void StartConnectionTimer(uint16_t sessionId);

    void CancelConnectionTimer(uint16_t sessionId);

    void HandleConnectionTimeout(uint16_t sessionId);

    static void OnConnectionTimeoutCallback(chip::System::Layer * systemLayer, void * context);

    WebrtcTransport * GetTransport(uint16_t sessionId);

    // The CASE callbacks of one session, with the session as their context.
    // - Each session needs its own: CASE setups can overlap, and queuing a Callback cancels its earlier registration.
    // - A later command of the same session replaces one still waiting for CASE; the transport's pending command is sent.
    struct SessionCaseCallbacks
    {
        SessionCaseCallbacks(WebRTCProviderManager & aManager, uint16_t aSessionId) :
            manager(aManager), sessionId(aSessionId), onConnected(OnDeviceConnected, this),
            onConnectionFailure(OnDeviceConnectionFailure, this)
        {}

        WebRTCProviderManager & manager;
        const uint16_t sessionId;
        chip::Callback::Callback<chip::OnDeviceConnected> onConnected;
        chip::Callback::Callback<chip::OnDeviceConnectionFailure> onConnectionFailure;
    };

    // Finds or establishes a CASE session to the requestor, then sends the session's pending command.
    void EstablishCaseSession(uint16_t sessionId, const chip::ScopedNodeId & peerId);

    std::unordered_map<uint16_t, std::unique_ptr<WebrtcTransport>> mWebrtcTransportMap;
    std::unordered_map<uint16_t, std::unique_ptr<SessionCaseCallbacks>> mSessionCaseCallbacks;

    MediaController * mMediaController = nullptr;

    WebRTCTransportProviderCluster * mWebRTCTransportProvider = nullptr;

    // Handle to the Camera Device interface. For accessing other
    // clusters, if required.
    CameraDeviceInterface * mCameraDevice = nullptr;

    struct ConnectionTimeoutContext
    {
        WebRTCProviderManager * manager;
        uint16_t sessionId;
    };

    // Map to track active connection timeout timers for cancellation
    std::unordered_map<uint16_t, ConnectionTimeoutContext *> mConnectionTimerContexts;
};

} // namespace WebRTCTransportProvider
} // namespace Clusters
} // namespace app
} // namespace chip
