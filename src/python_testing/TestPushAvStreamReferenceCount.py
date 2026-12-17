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
#     app-args: --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json --camera-test-videosrc --camera-test-audiosrc
#     app-ready-pattern: "APP STATUS: Starting event loop"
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
#       --timeout 300
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

"""Checks that a push transport holds a ReferenceCount on the audio and video streams it delivers.

A transport uses its streams from AllocatePushTransport until DeallocatePushTransport, whatever its TransportStatus.
ModifyPushTransport moves the transport's counts to the streams it names.
VideoStreamDeallocate and AudioStreamDeallocate fail with INVALID_IN_STATE while a stream's ReferenceCount is above 0,
so another fabric cannot remove a stream out from under a running upload.
"""

import dataclasses
import logging

from mobly import asserts
from support_modules.pavst_testbase import PAVSTTestBase
from support_modules.pavsti_utils import PAVSTIUtils, PushAvServerProcess, SupportedIngestInterface

import matter.clusters as Clusters
from matter.clusters import Globals
from matter.interaction_model import InteractionModelError, Status
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main

log = logging.getLogger(__name__)

avsm = Clusters.CameraAvStreamManagement
pavst = Clusters.PushAvStreamTransport


class TestPushAvStreamReferenceCount(MatterTestCommissionedDevice, PAVSTTestBase, PAVSTIUtils):
    # The test reboots the DUT, which the background wildcard subscription does not survive.
    disable_wildcard_subscription = True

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
        # Every transport in this test uses tlsEndpointId, and the TLS cleanup makes each one Inactive before deallocating
        # it, so an Active transport with queued uploads cannot fail the cleanup with BUSY.
        try:
            await self.postcondition_remove_tls_endpoint(self.tlsEndpointId)
        finally:
            super().teardown_test()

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

    async def assert_reference_counts(self, videoStreamID: int, audioStreamID: int, expected: int, when: str):
        video, audio = await self.read_reference_counts(videoStreamID, audioStreamID)
        asserts.assert_equal(video, expected, f"Video stream ReferenceCount {when}")
        asserts.assert_equal(audio, expected, f"Audio stream ReferenceCount {when}")

    async def assert_deallocate_refused(self, videoStreamID: int, audioStreamID: int):
        # A stream with a ReferenceCount above 0 is in use, and deallocating it fails with INVALID_IN_STATE.
        endpoint = self.get_endpoint()
        for cmd in (avsm.Commands.VideoStreamDeallocate(videoStreamID=videoStreamID),
                    avsm.Commands.AudioStreamDeallocate(audioStreamID=audioStreamID)):
            try:
                await self.send_single_cmd(endpoint=endpoint, cmd=cmd)
                asserts.fail(f"{type(cmd).__name__} succeeded on a stream that a push transport delivers")
            except InteractionModelError as e:
                asserts.assert_equal(e.status, Status.InvalidInState,
                                     f"{type(cmd).__name__} on a stream in use should fail with INVALID_IN_STATE")

    def transport_options(self, url: str, videoStreamID: int, audioStreamID: int,
                          useStreamLists: bool) -> pavst.Structs.TransportOptionsStruct:
        options = pavst.Structs.TransportOptionsStruct(
            streamUsage=Globals.Enums.StreamUsageEnum.kRecording,
            TLSEndpointID=self.tlsEndpointId,
            url=url,
            triggerOptions=pavst.Structs.TransportTriggerOptionsStruct(
                triggerType=pavst.Enums.TransportTriggerTypeEnum.kContinuous),
            ingestMethod=pavst.Enums.IngestMethodsEnum.kCMAFIngest,
            containerOptions=pavst.Structs.ContainerOptionsStruct(
                containerType=pavst.Enums.ContainerFormatEnum.kCmaf,
                CMAFContainerOptions=pavst.Structs.CMAFContainerOptionsStruct(
                    CMAFInterface=pavst.Enums.CMAFInterfaceEnum.kInterface1, chunkDuration=4, segmentDuration=4000,
                    sessionGroup=3, trackName="media")),
        )
        if useStreamLists:
            options.videoStreams = [pavst.Structs.VideoStreamStruct(videoStreamID=videoStreamID, videoStreamName="video")]
            options.audioStreams = [pavst.Structs.AudioStreamStruct(audioStreamID=audioStreamID, audioStreamName="audio")]
        else:
            options.videoStreamID = videoStreamID
            options.audioStreamID = audioStreamID
        return options

    async def allocate_transport(self, options: pavst.Structs.TransportOptionsStruct) -> int:
        response = await self.send_single_cmd(endpoint=self.get_endpoint(),
                                              cmd=pavst.Commands.AllocatePushTransport(transportOptions=options))
        return response.transportConfiguration.connectionID

    @async_test_body
    async def test_push_transport_holds_stream_reference_count(self):
        endpoint = self.get_endpoint()

        self.tlsEndpointId, host_ip = await self.precondition_provision_tls_endpoint(
            server=self.server, host_ip=self.user_params.get("host_ip", None))
        url = f"https://{host_ip}:1234/streams/{self.server.create_stream(SupportedIngestInterface.cmaf)}/"

        await self.check_and_delete_all_push_av_transports(endpoint, pavst.Attributes)
        await self.allocate_one_video_stream()
        await self.allocate_one_audio_stream()
        videoStreamID = (await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedVideoStreams))[0].videoStreamID
        audioStreamID = (await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedAudioStreams))[0].audioStreamID
        await self.assert_reference_counts(videoStreamID, audioStreamID, 0, "before any transport")

        log.info("A transport naming its streams through VideoStreamID and AudioStreamID holds a count from allocation")
        singleIdOptions = self.transport_options(url, videoStreamID, audioStreamID, useStreamLists=False)
        firstID = await self.allocate_transport(singleIdOptions)
        await self.assert_reference_counts(videoStreamID, audioStreamID, 1, "after allocating a transport")
        await self.assert_deallocate_refused(videoStreamID, audioStreamID)

        log.info("TransportStatus does not change the count")
        for status in (pavst.Enums.TransportStatusEnum.kActive, pavst.Enums.TransportStatusEnum.kInactive):
            await self.send_single_cmd(endpoint=endpoint,
                                       cmd=pavst.Commands.SetTransportStatus(connectionID=firstID, transportStatus=status))
            await self.assert_reference_counts(videoStreamID, audioStreamID, 1, f"with the transport {status.name}")

        log.info("A transport naming its streams through the VideoStreams and AudioStreams lists also holds a count")
        listOptions = self.transport_options(url, videoStreamID, audioStreamID, useStreamLists=True)
        secondID = await self.allocate_transport(listOptions)
        await self.assert_reference_counts(videoStreamID, audioStreamID, 2, "with two transports")

        log.info("Modifying a transport without changing its streams keeps one count per transport")
        await self.send_single_cmd(endpoint=endpoint,
                                   cmd=pavst.Commands.ModifyPushTransport(connectionID=secondID, transportOptions=listOptions))
        await self.assert_reference_counts(videoStreamID, audioStreamID, 2, "after modifying a transport")

        log.info("Modifying a transport to drop its audio stream releases only the audio stream's count")
        videoOnlyOptions = dataclasses.replace(listOptions, audioStreams=None)
        await self.send_single_cmd(endpoint=endpoint,
                                   cmd=pavst.Commands.ModifyPushTransport(connectionID=secondID, transportOptions=videoOnlyOptions))
        video, audio = await self.read_reference_counts(videoStreamID, audioStreamID)
        asserts.assert_equal(video, 2, "Video stream ReferenceCount after dropping the audio stream")
        asserts.assert_equal(audio, 1, "Audio stream ReferenceCount after dropping the audio stream")

        log.info("Modifying the transport to name its audio stream again acquires the audio stream's count")
        await self.send_single_cmd(endpoint=endpoint,
                                   cmd=pavst.Commands.ModifyPushTransport(connectionID=secondID, transportOptions=listOptions))
        await self.assert_reference_counts(videoStreamID, audioStreamID, 2, "after restoring the audio stream")

        log.info("A transport restored after a reboot holds its count again")
        await self.request_device_reboot()
        await self.assert_reference_counts(videoStreamID, audioStreamID, 2, "after a reboot")
        await self.assert_deallocate_refused(videoStreamID, audioStreamID)

        log.info("Deallocating the transports releases their counts, and the streams can then be deallocated")
        await self.send_single_cmd(endpoint=endpoint, cmd=pavst.Commands.DeallocatePushTransport(connectionID=secondID))
        await self.assert_reference_counts(videoStreamID, audioStreamID, 1, "after deallocating one transport")
        await self.send_single_cmd(endpoint=endpoint, cmd=pavst.Commands.DeallocatePushTransport(connectionID=firstID))
        await self.assert_reference_counts(videoStreamID, audioStreamID, 0, "after deallocating both transports")

        await self.send_single_cmd(endpoint=endpoint, cmd=avsm.Commands.VideoStreamDeallocate(videoStreamID=videoStreamID))
        await self.send_single_cmd(endpoint=endpoint, cmd=avsm.Commands.AudioStreamDeallocate(audioStreamID=audioStreamID))


if __name__ == "__main__":
    default_matter_test_main()
