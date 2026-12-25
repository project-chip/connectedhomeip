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

"""Checks that a push transport can be allocated, modified and activated without the TrackName field.

TrackName in CMAFContainerOptionsStruct is optional and deprecated. The stream names in the VideoStreams and AudioStreams
lists replace it.
"""

import logging

from mobly import asserts
from support_modules.pavst_testbase import PAVSTTestBase
from support_modules.pavsti_utils import PAVSTIUtils, PushAvServerProcess, SupportedIngestInterface

import matter.clusters as Clusters
from matter.clusters import Globals
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main

log = logging.getLogger(__name__)

avsm = Clusters.CameraAvStreamManagement
pavst = Clusters.PushAvStreamTransport


class TestPushAvTransport(MatterTestCommissionedDevice, PAVSTTestBase, PAVSTIUtils):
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
        try:
            await self.postcondition_remove_tls_endpoint(self.tlsEndpointId)
        finally:
            super().teardown_test()

    def transport_options(self, url: str, videoStreamID: int, audioStreamID: int,
                          trackName: str | None) -> pavst.Structs.TransportOptionsStruct:
        return pavst.Structs.TransportOptionsStruct(
            streamUsage=Globals.Enums.StreamUsageEnum.kRecording,
            videoStreams=[pavst.Structs.VideoStreamStruct(videoStreamID=videoStreamID, videoStreamName="video")],
            audioStreams=[pavst.Structs.AudioStreamStruct(audioStreamID=audioStreamID, audioStreamName="audio")],
            TLSEndpointID=self.tlsEndpointId,
            url=url,
            triggerOptions=pavst.Structs.TransportTriggerOptionsStruct(
                triggerType=pavst.Enums.TransportTriggerTypeEnum.kContinuous),
            ingestMethod=pavst.Enums.IngestMethodsEnum.kCMAFIngest,
            containerOptions=pavst.Structs.ContainerOptionsStruct(
                containerType=pavst.Enums.ContainerFormatEnum.kCmaf,
                CMAFContainerOptions=pavst.Structs.CMAFContainerOptionsStruct(
                    CMAFInterface=pavst.Enums.CMAFInterfaceEnum.kInterface1, chunkDuration=4, segmentDuration=4000,
                    trackName=trackName)),
        )

    async def allocate_transport(self, options: pavst.Structs.TransportOptionsStruct) -> int:
        response = await self.send_single_cmd(endpoint=self.get_endpoint(),
                                              cmd=pavst.Commands.AllocatePushTransport(transportOptions=options))
        return response.transportConfiguration.connectionID

    async def assert_track_name_absent(self, connectionID: int):
        connections = await self.read_single_attribute_check_success(
            endpoint=self.get_endpoint(), cluster=pavst, attribute=pavst.Attributes.CurrentConnections)
        connection = next((c for c in connections if c.connectionID == connectionID), None)
        asserts.assert_is_not_none(connection, f"Connection {connectionID} is not in CurrentConnections")
        asserts.assert_is_none(connection.transportOptions.containerOptions.CMAFContainerOptions.trackName,
                               "TrackName should be absent when the client omits it")

    async def set_status(self, connectionID: int, status: pavst.Enums.TransportStatusEnum):
        await self.send_single_cmd(endpoint=self.get_endpoint(),
                                   cmd=pavst.Commands.SetTransportStatus(connectionID=connectionID, transportStatus=status))

    @async_test_body
    async def test_push_transport_without_track_name(self):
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
        withTrackName = self.transport_options(url, videoStreamID, audioStreamID, trackName="media")
        withoutTrackName = self.transport_options(url, videoStreamID, audioStreamID, trackName=None)

        log.info("ModifyPushTransport accepts options without TrackName and drops the previous name")
        modifiedID = await self.allocate_transport(withTrackName)
        await self.send_single_cmd(
            endpoint=endpoint,
            cmd=pavst.Commands.ModifyPushTransport(connectionID=modifiedID, transportOptions=withoutTrackName))
        await self.assert_track_name_absent(modifiedID)
        await self.send_single_cmd(endpoint=endpoint, cmd=pavst.Commands.DeallocatePushTransport(connectionID=modifiedID))

        log.info("AllocatePushTransport accepts options without TrackName, and the transport can become Active")
        allocatedID = await self.allocate_transport(withoutTrackName)
        await self.assert_track_name_absent(allocatedID)
        await self.set_status(allocatedID, pavst.Enums.TransportStatusEnum.kActive)
        await self.set_status(allocatedID, pavst.Enums.TransportStatusEnum.kInactive)


if __name__ == "__main__":
    default_matter_test_main()
