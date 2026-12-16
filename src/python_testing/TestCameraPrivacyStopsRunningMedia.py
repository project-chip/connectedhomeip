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
# Note: This test expects the camera app to support the "SetHardPrivacyModeOn" pipe command
# to simulate the physical privacy switch.
#
# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     app: ${CAMERA_APP}
#     app-args: --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json --camera-test-videosrc --camera-test-audiosrc --app-pipe /tmp/camera_privacy_fifo
#     script-args: >
#       --storage-path admin_storage.json
#       --string-arg th_server_app_path:${PUSH_AV_SERVER}
#       --string-arg host_ip:localhost
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --PICS src/app/tests/suites/certification/ci-pics-values
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#       --endpoint 1
#       --app-pipe /tmp/camera_privacy_fifo
#       --timeout 600
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

"""Checks that privacy modes stop media that is already flowing, not only new transports and sessions.

While a privacy mode is on, the camera stops media of the stream usages it covers, for push transports and WebRTC
sessions alike:
  * SoftRecordingPrivacyModeEnabled covers Recording and Analysis.
  * SoftLivestreamPrivacyModeEnabled covers LiveView.
  * HardPrivacyModeOn covers all stream usages.
A paused push transport keeps its TransportStatus, ends the clip it was recording with PushTransportEnd, and uploads
nothing until the privacy mode is turned off. It then starts a new session with PushTransportBegin. A covered WebRTC
session is ended by the camera with reason PrivacyMode; a session the mode does not cover keeps receiving media.
"""

import asyncio
import logging
from collections.abc import Awaitable, Callable

from mobly import asserts
from support_modules.pavst_testbase import PAVSTTestBase
from support_modules.pavsti_utils import PAVSTIUtils, PushAvServerProcess, SupportedIngestInterface

import matter.clusters as Clusters
from matter import ChipDeviceCtrl
from matter.clusters import Globals
from matter.clusters.Types import NullValue
from matter.testing.decorators import async_test_body
from matter.testing.event_attribute_reporting import EventSubscriptionHandler
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main
from matter.webrtc import LibdatachannelPeerConnection, WebRTCManager

log = logging.getLogger(__name__)

avsm = Clusters.CameraAvStreamManagement
pavst = Clusters.PushAvStreamTransport

kSegmentDurationMs = 4000
# A paused transport finishes uploading the clip it had recorded before the pause.
kSettleAfterPauseS = 8
# Three segment durations without an upload show that delivery has stopped.
kWatchWithoutUploadsS = 3 * kSegmentDurationMs // 1000
kWaitForUploadS = 30
# Time allowed for each step of the WebRTC handshake with the camera.
kWebRTCHandshakeStepS = 30
# Time a WebRTC session not covered by a privacy mode is watched for an End after the mode turns on.
kWatchForEndS = 5


class TestCameraPrivacyStopsRunningMedia(MatterTestCommissionedDevice, PAVSTTestBase, PAVSTIUtils):
    @async_test_body
    async def setup_class(self):
        self.server = PushAvServerProcess(server_path=self.user_params.get("th_server_app_path", None))
        self.server.start(expected_output="Running on https://0.0.0.0:1234", timeout=30)
        self.tlsEndpointId = None
        super().setup_class()

    def teardown_class(self):
        if self.server is not None:
            self.server.terminate()
        super().teardown_class()

    @async_test_body
    async def teardown_test(self):
        await self.write_single_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(False), self.get_endpoint())
        await self.write_single_attribute(avsm.Attributes.SoftLivestreamPrivacyModeEnabled(False), self.get_endpoint())
        self.write_to_app_pipe({"Name": "SetHardPrivacyModeOn", "Value": False})
        connections = await self.read_pavst_attribute_expect_success(self.get_endpoint(), pavst.Attributes.CurrentConnections)
        if connections:
            # DeallocatePushTransport fails with BUSY while a transport is uploading.
            await self.send_single_cmd(endpoint=self.get_endpoint(), cmd=pavst.Commands.SetTransportStatus(
                connectionID=NullValue, transportStatus=pavst.Enums.TransportStatusEnum.kInactive))
        await self.check_and_delete_all_push_av_transports(self.get_endpoint(), pavst.Attributes)
        await self.postcondition_remove_tls_endpoint(self.tlsEndpointId)
        self.tlsEndpointId = None
        super().teardown_test()

    async def allocate_continuous_transport(self, streamUsage: Globals.Enums.StreamUsageEnum, url: str,
                                            videoStreamID: int, audioStreamID: int) -> int:
        options = {
            "streamUsage": streamUsage,
            "videoStreams": [{"videoStreamID": videoStreamID, "videoStreamName": "video"}],
            "audioStreams": [{"audioStreamID": audioStreamID, "audioStreamName": "audio"}],
            "TLSEndpointID": self.tlsEndpointId,
            "url": url,
            "triggerOptions": {"triggerType": pavst.Enums.TransportTriggerTypeEnum.kContinuous},
            "ingestMethod": pavst.Enums.IngestMethodsEnum.kCMAFIngest,
            "containerOptions": {
                "containerType": pavst.Enums.ContainerFormatEnum.kCmaf,
                "CMAFContainerOptions": {"CMAFInterface": pavst.Enums.CMAFInterfaceEnum.kInterface1, "chunkDuration": 4,
                                         "segmentDuration": kSegmentDurationMs, "sessionGroup": 3, "trackName": "media"},
            },
        }
        response = await self.send_single_cmd(endpoint=self.get_endpoint(),
                                              cmd=pavst.Commands.AllocatePushTransport(transportOptions=options))
        connectionID = response.transportConfiguration.connectionID
        await self.send_single_cmd(endpoint=self.get_endpoint(), cmd=pavst.Commands.SetTransportStatus(
            connectionID=connectionID, transportStatus=pavst.Enums.TransportStatusEnum.kActive))
        return connectionID

    async def wait_for_new_upload(self, uploadStreamID: str, label: str):
        start = self.server.get_upload_count(uploadStreamID)
        for _ in range(kWaitForUploadS):
            await asyncio.sleep(1)
            if self.server.get_upload_count(uploadStreamID) > start:
                return
        asserts.fail(f"The {label} transport uploaded nothing in {kWaitForUploadS} s")

    async def assert_all_transports_active(self):
        connections = await self.read_pavst_attribute_expect_success(self.get_endpoint(), pavst.Attributes.CurrentConnections)
        for connection in connections:
            asserts.assert_equal(connection.transportStatus, pavst.Enums.TransportStatusEnum.kActive,
                                 f"A privacy mode changed the TransportStatus of connection {connection.connectionID}")

    def wait_for_events(self, events: EventSubscriptionHandler, event, connectionIDs: set[int]):
        remaining = set(connectionIDs)
        while remaining:
            report = events.wait_for_event_report(event, timeout_sec=kWaitForUploadS)
            remaining.discard(report.connectionID)

    async def check_privacy_mode(self, name: str, turnOn: Callable[[], Awaitable[None]], turnOff: Callable[[], Awaitable[None]],
                                 paused: dict[int, str], running: dict[int, str], uploadStreams: dict[int, str]):
        """Turns a privacy mode on and off, and checks which transports stop and resume uploading.

        `paused` and `running` map connection IDs to a label for the transports the mode does and does not cover.
        """
        for connectionID, label in {**paused, **running}.items():
            await self.wait_for_new_upload(uploadStreams[connectionID], label)

        events = EventSubscriptionHandler(expected_cluster=pavst)
        await events.start(self.default_controller, self.dut_node_id, self.get_endpoint())
        try:
            log.info("%s on: the %s transports end their clip and stop uploading", name, ", ".join(paused.values()))
            await turnOn()
            self.wait_for_events(events, pavst.Events.PushTransportEnd, set(paused))
            await asyncio.sleep(kSettleAfterPauseS)
            countsWhilePaused = {cid: self.server.get_upload_count(uploadStreams[cid]) for cid in paused}
            await asyncio.sleep(kWatchWithoutUploadsS)
            for connectionID, label in paused.items():
                asserts.assert_equal(self.server.get_upload_count(uploadStreams[connectionID]), countsWhilePaused[connectionID],
                                     f"The {label} transport kept uploading with {name} on")
            for connectionID, label in running.items():
                await self.wait_for_new_upload(uploadStreams[connectionID], label)
            await self.assert_all_transports_active()

            log.info("%s off: the paused transports start a new session and upload again", name)
            events.flush_events()
            await turnOff()
            self.wait_for_events(events, pavst.Events.PushTransportBegin, set(paused))
            for connectionID, label in paused.items():
                await self.wait_for_new_upload(uploadStreams[connectionID], label)
        finally:
            events.cancel()

    @async_test_body
    async def test_privacy_modes_pause_running_transports(self):
        endpoint = self.get_endpoint()

        self.tlsEndpointId, host_ip = await self.precondition_provision_tls_endpoint(
            server=self.server, host_ip=self.user_params.get("host_ip", None))
        await self.check_and_delete_all_push_av_transports(endpoint, pavst.Attributes)
        videoStreamID, audioStreamID = await self.read_stream_ids()

        uploadStreams: dict[int, str] = {}
        transports: dict[str, int] = {}
        for label, usage in (("Recording", Globals.Enums.StreamUsageEnum.kRecording),
                             ("LiveView", Globals.Enums.StreamUsageEnum.kLiveView)):
            uploadStreamID = self.server.create_stream(SupportedIngestInterface.cmaf)
            connectionID = await self.allocate_continuous_transport(
                usage, f"https://{host_ip}:1234/streams/{uploadStreamID}/", videoStreamID, audioStreamID)
            transports[label] = connectionID
            uploadStreams[connectionID] = uploadStreamID
        recording = {transports["Recording"]: "Recording"}
        liveView = {transports["LiveView"]: "LiveView"}

        def write_attribute(attribute):
            async def write():
                await self.write_single_attribute(attribute, endpoint)
            return write

        def set_hard_privacy(value: bool):
            async def write():
                self.write_to_app_pipe({"Name": "SetHardPrivacyModeOn", "Value": value})
            return write

        await self.check_privacy_mode("SoftRecordingPrivacyModeEnabled",
                                      write_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(True)),
                                      write_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(False)),
                                      paused=recording, running=liveView, uploadStreams=uploadStreams)
        await self.check_privacy_mode("SoftLivestreamPrivacyModeEnabled",
                                      write_attribute(avsm.Attributes.SoftLivestreamPrivacyModeEnabled(True)),
                                      write_attribute(avsm.Attributes.SoftLivestreamPrivacyModeEnabled(False)),
                                      paused=liveView, running=recording, uploadStreams=uploadStreams)
        await self.check_privacy_mode("HardPrivacyModeOn", set_hard_privacy(True), set_hard_privacy(False),
                                      paused={**recording, **liveView}, running={}, uploadStreams=uploadStreams)

    @staticmethod
    async def handshake_step(step: str, wait):
        """Awaits one step of the WebRTC handshake, failing the test with the step's name if it times out."""
        try:
            return await wait
        except TimeoutError:
            asserts.fail(f"WebRTC handshake: no {step} within {kWebRTCHandshakeStepS} s")

    async def start_webrtc_session(self, webrtcManager: WebRTCManager, streamUsage: Globals.Enums.StreamUsageEnum,
                                   videoStreamID: int, audioStreamID: int) -> LibdatachannelPeerConnection:
        """Starts a WebRTC session with a native peer and waits until the session is connected."""
        endpoint = self.get_endpoint()
        webrtcp = Clusters.WebRTCTransportProvider
        peer: LibdatachannelPeerConnection = webrtcManager.create_peer(
            node_id=self.dut_node_id, fabric_index=self.default_controller.GetFabricIndexInternal(), endpoint=endpoint)
        peer.create_offer()
        offer = await self.handshake_step("local offer", peer.get_local_offer(timeout_sec=kWebRTCHandshakeStepS))
        response = await peer.send_command(
            cmd=webrtcp.Commands.ProvideOffer(
                webRTCSessionID=NullValue, sdp=offer, streamUsage=streamUsage,
                videoStreamID=videoStreamID, audioStreamID=audioStreamID,
                # The TH hosts its WebRTCTransportRequestor server cluster on endpoint 1.
                originatingEndpointID=1),
            endpoint=endpoint, payloadCapability=ChipDeviceCtrl.TransportPayloadCapability.LARGE_PAYLOAD)
        sessionID = response.webRTCSessionID
        webrtcManager.session_id_created(sessionID, self.dut_node_id)

        _, answer = await self.handshake_step("Answer from the camera", peer.get_remote_answer(timeout_s=kWebRTCHandshakeStepS))
        peer.set_remote_answer(answer)
        localCandidates = await self.handshake_step("local ICE candidates",
                                                    peer.get_local_ice_candidates(timeout_s=kWebRTCHandshakeStepS))
        await self.send_single_cmd(
            cmd=webrtcp.Commands.ProvideICECandidates(
                webRTCSessionID=sessionID,
                ICECandidates=[Globals.Structs.ICECandidateStruct(candidate=c.candidate) for c in localCandidates]),
            endpoint=endpoint, payloadCapability=ChipDeviceCtrl.TransportPayloadCapability.LARGE_PAYLOAD)
        _, remoteCandidates = await self.handshake_step("ICE candidates from the camera",
                                                        peer.get_remote_ice_candidates(timeout_s=kWebRTCHandshakeStepS))
        peer.set_remote_ice_candidates(remoteCandidates)
        asserts.assert_true(await peer.check_for_session_establishment(), "The WebRTC session did not connect")
        return peer

    @staticmethod
    async def assert_ended_for_privacy(peer: LibdatachannelPeerConnection, name: str):
        try:
            _, reason = await peer.get_remote_end(timeout=kWaitForUploadS)
        except TimeoutError:
            asserts.fail(f"The camera did not end the WebRTC session within {kWaitForUploadS} s of {name}")
        asserts.assert_equal(reason, Globals.Enums.WebRTCEndReasonEnum.kPrivacyMode,
                             "The camera ended the WebRTC session with a reason other than PrivacyMode")

    async def read_stream_ids(self) -> tuple[int, int]:
        """Allocates a video and an audio stream if none are allocated, and returns the IDs of the first of each."""
        endpoint = self.get_endpoint()
        await self.allocate_one_video_stream()
        await self.allocate_one_audio_stream()
        videoStreamID = (await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedVideoStreams))[0].videoStreamID
        audioStreamID = (await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedAudioStreams))[0].audioStreamID
        return videoStreamID, audioStreamID

    @async_test_body
    async def test_soft_privacy_ends_webrtc_sessions_of_its_stream_usage(self):
        endpoint = self.get_endpoint()
        videoStreamID, audioStreamID = await self.read_stream_ids()

        webrtcManager = WebRTCManager(event_loop=self.event_loop)
        try:
            peer = await self.start_webrtc_session(webrtcManager, Globals.Enums.StreamUsageEnum.kRecording,
                                                   videoStreamID, audioStreamID)
            stats = await peer.wait_for_media_delivery(expect_video=True, expect_audio=False, timeout_s=10)
            asserts.assert_greater(stats.video_frames, 0, "The Recording session received no video before privacy")

            log.info("SoftLivestreamPrivacyModeEnabled covers only LiveView, so the Recording session keeps running")
            await self.write_single_attribute(avsm.Attributes.SoftLivestreamPrivacyModeEnabled(True), endpoint)
            try:
                await peer.get_remote_end(timeout=kWatchForEndS)
                asserts.fail("The camera ended a Recording WebRTC session for SoftLivestreamPrivacyModeEnabled")
            except TimeoutError:
                pass
            stats = await peer.wait_for_media_delivery(expect_video=True, expect_audio=False, timeout_s=10)
            asserts.assert_greater(stats.video_frames, 0,
                                   "The Recording session received no video with SoftLivestreamPrivacyModeEnabled on")
            await self.write_single_attribute(avsm.Attributes.SoftLivestreamPrivacyModeEnabled(False), endpoint)

            log.info("SoftRecordingPrivacyModeEnabled covers Recording, so the camera ends the session")
            await self.write_single_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(True), endpoint)
            await self.assert_ended_for_privacy(peer, "SoftRecordingPrivacyModeEnabled")
        finally:
            await webrtcManager.close_all()
            await self.write_single_attribute(avsm.Attributes.SoftLivestreamPrivacyModeEnabled(False), endpoint)
            await self.write_single_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(False), endpoint)

    @async_test_body
    async def test_hard_privacy_ends_running_live_view(self):
        videoStreamID, audioStreamID = await self.read_stream_ids()

        webrtcManager = WebRTCManager(event_loop=self.event_loop)
        try:
            peer = await self.start_webrtc_session(webrtcManager, Globals.Enums.StreamUsageEnum.kLiveView,
                                                   videoStreamID, audioStreamID)
            stats = await peer.wait_for_media_delivery(expect_video=True, expect_audio=False, timeout_s=10)
            asserts.assert_greater(stats.video_frames, 0, "The live view received no video before privacy")

            log.info("HardPrivacyModeOn pauses all streams, so the camera ends the live view and stops its video")
            self.write_to_app_pipe({"Name": "SetHardPrivacyModeOn", "Value": True})
            await self.assert_ended_for_privacy(peer, "HardPrivacyModeOn")
        finally:
            await webrtcManager.close_all()
            self.write_to_app_pipe({"Name": "SetHardPrivacyModeOn", "Value": False})


if __name__ == "__main__":
    default_matter_test_main()
