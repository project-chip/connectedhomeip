#
#    Copyright (c) 2026 Project CHIP Authors
#    All rights reserved.
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#        http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.

# See https://github.com/project-chip/connectedhomeip/blob/master/docs/testing/python.md#defining-the-ci-test-arguments
# for details about the block below.
#
# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     app: ${CAMERA_APP}
#     app-args: --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json
#     script-args: >
#       --PICS src/app/tests/suites/certification/ci-pics-values
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --endpoint 1
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

"""Checks that a WebRTC session holds exactly one ReferenceCount on each of its streams while it uses them.

The ReferenceCount of a stream must match the number of sessions and transports that use it. A count that is too low lets
VideoStreamDeallocate and AudioStreamDeallocate remove a stream that is still in use, and a count that is too high keeps a
stream from ever being deallocated:
- A session refused for lack of resources never uses its streams, so ending it must not release a count.
- A re-offer on an existing session keeps using its streams, so it must not take a second count.
"""

import logging

from mobly import asserts
from support_modules.webrtcp_testbase import WEBRTCPTestBase

import matter.clusters as Clusters
from matter import ChipDeviceCtrl
from matter.clusters import Globals
from matter.clusters.Types import NullValue
from matter.exceptions import ChipStackError
from matter.interaction_model import InteractionModelError
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main
from matter.webrtc import LibdatachannelPeerConnection, WebRTCManager

log = logging.getLogger(__name__)

avsm = Clusters.CameraAvStreamManagement
webrtcp = Clusters.WebRTCTransportProvider

# The camera app accepts this many concurrent WebRTC sessions and refuses the next one with an End command.
kMaxConcurrentSessions = 5
kWaitForEndS = 30

# A minimal valid SDP offer. The camera accepts it without a peer, which is enough to create and re-offer a session.
kOfferSdp = (
    "v=0\n"
    "o=rtc 2281582238 0 IN IP4 127.0.0.1\n"
    "s=-\n"
    "t=0 0\n"
    "a=group:BUNDLE 0\n"
    "a=msid-semantic:WMS *\n"
    "a=ice-options:ice2,trickle\n"
    "a=fingerprint:sha-256 8F:BF:9A:B9:FA:59:EC:F6:08:EA:47:D3:F4:AC:FA:AC:E9:27:FA:28:D3:00:1D:9B:EF:62:3F:B8:C6:09:FB:B9\n"
    "m=application 9 UDP/DTLS/SCTP webrtc-datachannel\n"
    "c=IN IP4 0.0.0.0\n"
    "a=mid:0\n"
    "a=sendrecv\n"
    "a=sctp-port:5000\n"
    "a=max-message-size:262144\n"
    "a=setup:actpass\n"
    "a=ice-ufrag:ytRw\n"
    "a=ice-pwd:blrzPJtaV9Y1BNgbC1bXpi"
)


class TestWebRTCSessionStreamReferenceCount(MatterTestCommissionedDevice, WEBRTCPTestBase):
    async def read_reference_counts(self, videoStreamID: int, audioStreamID: int) -> tuple[int, int]:
        """Returns the ReferenceCount of the given video and audio streams."""
        endpoint = self.get_endpoint()
        videoStreams = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedVideoStreams)
        audioStreams = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedAudioStreams)
        video = next((s for s in videoStreams if s.videoStreamID == videoStreamID), None)
        audio = next((s for s in audioStreams if s.audioStreamID == audioStreamID), None)
        asserts.assert_is_not_none(video, f"Video stream {videoStreamID} is not allocated")
        asserts.assert_is_not_none(audio, f"Audio stream {audioStreamID} is not allocated")
        return video.referenceCount, audio.referenceCount

    async def solicit_offer(self, peer: LibdatachannelPeerConnection, webrtcManager: WebRTCManager, videoStreamID: int,
                            audioStreamID: int) -> int:
        response = await peer.send_command(
            cmd=webrtcp.Commands.SolicitOffer(
                streamUsage=Globals.Enums.StreamUsageEnum.kLiveView, videoStreamID=videoStreamID,
                audioStreamID=audioStreamID, originatingEndpointID=1),
            endpoint=self.get_endpoint(), payloadCapability=ChipDeviceCtrl.TransportPayloadCapability.LARGE_PAYLOAD)
        webrtcManager.session_id_created(response.webRTCSessionID, self.dut_node_id)
        return response.webRTCSessionID

    @async_test_body
    async def test_refused_session_keeps_reference_count(self):
        audioStreamID = await self.allocate_one_audio_stream()
        videoStreamID = await self.allocate_one_video_stream()

        webrtcManager = WebRTCManager(event_loop=self.event_loop)
        acceptedSessionIDs = []
        try:
            peer: LibdatachannelPeerConnection = webrtcManager.create_peer(
                node_id=self.dut_node_id, fabric_index=self.default_controller.GetFabricIndexInternal(),
                endpoint=self.get_endpoint())

            log.info("Each accepted session holds a ReferenceCount on its streams")
            for _ in range(kMaxConcurrentSessions):
                acceptedSessionIDs.append(await self.solicit_offer(peer, webrtcManager, videoStreamID, audioStreamID))
            video, audio = await self.read_reference_counts(videoStreamID, audioStreamID)
            asserts.assert_equal(video, kMaxConcurrentSessions, "Video stream ReferenceCount with the accepted sessions")
            asserts.assert_equal(audio, kMaxConcurrentSessions, "Audio stream ReferenceCount with the accepted sessions")

            log.info("The camera refuses one more session and ends it with reason OutOfResources")
            refusedSessionID = await self.solicit_offer(peer, webrtcManager, videoStreamID, audioStreamID)
            try:
                endedSessionID, reason = await peer.get_remote_end(timeout=kWaitForEndS)
            except TimeoutError:
                asserts.fail(f"The camera did not end the refused session within {kWaitForEndS} s")
            asserts.assert_equal(endedSessionID, refusedSessionID, "The camera ended a session other than the refused one")
            asserts.assert_equal(reason, Globals.Enums.WebRTCEndReasonEnum.kOutOfResources,
                                 "The camera ended the refused session with a reason other than OutOfResources")

            log.info("The refused session never held a ReferenceCount, so ending it leaves the counts unchanged")
            video, audio = await self.read_reference_counts(videoStreamID, audioStreamID)
            asserts.assert_equal(video, kMaxConcurrentSessions, "Video stream ReferenceCount after the refused session ended")
            asserts.assert_equal(audio, kMaxConcurrentSessions, "Audio stream ReferenceCount after the refused session ended")
        finally:
            # Closing the local peers does not end the camera's sessions, and later tests need free session slots.
            await self.end_sessions_for_cleanup(acceptedSessionIDs)
            try:
                await webrtcManager.close_all()
            except Exception as e:
                log.warning("Closing the WebRTC peers during cleanup failed: %s", e)

    async def end_session(self, sessionID: int):
        await self.send_single_cmd(cmd=webrtcp.Commands.EndSession(webRTCSessionID=sessionID), endpoint=self.get_endpoint())

    async def end_sessions_for_cleanup(self, sessionIDs: list[int]):
        """Ends each session, logging failures, so one failure does not skip the rest or hide the test's own failure."""
        for sessionID in sessionIDs:
            try:
                await self.end_session(sessionID)
            except (InteractionModelError, ChipStackError) as e:
                log.warning("Ending session %s during cleanup failed: %s", sessionID, e)

    async def provide_offer(self, sessionID, videoStreamID: int | None, audioStreamID: int | None) -> int:
        """Sends ProvideOffer naming the given streams. A stream type passed as None is left out of the command."""
        response = await self.send_single_cmd(
            cmd=webrtcp.Commands.ProvideOffer(
                webRTCSessionID=sessionID, sdp=kOfferSdp, streamUsage=Globals.Enums.StreamUsageEnum.kLiveView,
                originatingEndpointID=self.get_endpoint(),
                videoStreams=None if videoStreamID is None else [videoStreamID],
                audioStreams=None if audioStreamID is None else [audioStreamID]),
            endpoint=self.get_endpoint(), payloadCapability=ChipDeviceCtrl.TransportPayloadCapability.LARGE_PAYLOAD)
        return response.webRTCSessionID

    async def assert_session_streams(self, sessionID: int, videoStreamID: int, audioStreamID: int, when: str):
        """Checks that CurrentSessions lists the streams the session uses, which a later re-offer keeps for a type it omits."""
        sessions = await self.read_single_attribute_check_success(
            endpoint=self.get_endpoint(), cluster=webrtcp, attribute=webrtcp.Attributes.CurrentSessions)
        session = next((s for s in sessions if s.id == sessionID), None)
        asserts.assert_is_not_none(session, f"Session {sessionID} is not in CurrentSessions {when}")
        asserts.assert_equal(session.videoStreams, [videoStreamID], f"CurrentSessions video streams {when}")
        asserts.assert_equal(session.audioStreams, [audioStreamID], f"CurrentSessions audio streams {when}")

    async def assert_reference_counts(self, videoStreamID: int, audioStreamID: int, expected: tuple[int, int], when: str):
        video, audio = await self.read_reference_counts(videoStreamID, audioStreamID)
        asserts.assert_equal(video, expected[0], f"Video stream ReferenceCount {when}")
        asserts.assert_equal(audio, expected[1], f"Audio stream ReferenceCount {when}")

    @async_test_body
    async def test_reoffer_keeps_one_reference_count(self):
        audioStreamID = await self.allocate_one_audio_stream()
        videoStreamID = await self.allocate_one_video_stream()
        video, audio = await self.read_reference_counts(videoStreamID, audioStreamID)

        log.info("A new session takes one count on each of its streams")
        sessionID = await self.provide_offer(NullValue, videoStreamID, audioStreamID)
        ended = False
        try:
            await self.assert_reference_counts(videoStreamID, audioStreamID, (video + 1, audio + 1), "after the offer")
            await self.assert_session_streams(sessionID, videoStreamID, audioStreamID, "after the offer")

            log.info("A re-offer on the session keeps its single count")
            reofferSessionID = await self.provide_offer(sessionID, videoStreamID, audioStreamID)
            asserts.assert_equal(reofferSessionID, sessionID, "The re-offer created a new session")
            await self.assert_reference_counts(videoStreamID, audioStreamID, (video + 1, audio + 1), "after the re-offer")
            await self.assert_session_streams(sessionID, videoStreamID, audioStreamID, "after the re-offer")

            log.info("A re-offer naming only audio streams keeps the session's video streams and counts")
            await self.provide_offer(sessionID, None, audioStreamID)
            await self.assert_reference_counts(videoStreamID, audioStreamID, (video + 1, audio + 1),
                                               "after the audio-only re-offer")
            await self.assert_session_streams(sessionID, videoStreamID, audioStreamID, "after the audio-only re-offer")

            log.info("Ending the session releases its count")
            await self.end_session(sessionID)
            ended = True
            await self.assert_reference_counts(videoStreamID, audioStreamID, (video, audio), "after the session ended")
        finally:
            # A failed check must not leave the session holding its streams and its session slot.
            if not ended:
                await self.end_sessions_for_cleanup([sessionID])


if __name__ == "__main__":
    default_matter_test_main()
