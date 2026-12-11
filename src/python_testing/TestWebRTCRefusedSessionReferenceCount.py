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

"""Checks that a WebRTC session refused for lack of resources leaves the ReferenceCount of its streams unchanged.

A refused session never uses its streams, so it never takes a ReferenceCount on them. Ending it must not release one,
or the count drops below the number of sessions that still use the stream, and VideoStreamDeallocate and
AudioStreamDeallocate stop protecting a stream that is still in use.
"""

import logging

from mobly import asserts
from support_modules.webrtcp_testbase import WEBRTCPTestBase

import matter.clusters as Clusters
from matter.clusters import Globals
from matter import ChipDeviceCtrl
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


class TestWebRTCRefusedSessionReferenceCount(MatterTestCommissionedDevice, WEBRTCPTestBase):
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
        try:
            peer: LibdatachannelPeerConnection = webrtcManager.create_peer(
                node_id=self.dut_node_id, fabric_index=self.default_controller.GetFabricIndexInternal(),
                endpoint=self.get_endpoint())

            log.info("Each accepted session holds a ReferenceCount on its streams")
            for _ in range(kMaxConcurrentSessions):
                await self.solicit_offer(peer, webrtcManager, videoStreamID, audioStreamID)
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
            await webrtcManager.close_all()


if __name__ == "__main__":
    default_matter_test_main()
