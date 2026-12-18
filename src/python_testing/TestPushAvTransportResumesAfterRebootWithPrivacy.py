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
#       --timeout 400
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

"""Checks that an Active push transport restored while a privacy mode is on resumes when the mode turns off.

A transport stored as Active is set Active again when it is restored after a reboot. A privacy mode that covers its
StreamUsage keeps it from uploading, as before the reboot, and turning the mode off resumes its uploads.
"""

import asyncio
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

kSegmentDurationMs = 4000
kWaitForUploadS = 30
# A transport paused before the reboot may still finish uploading a clip it had recorded.
kSettleAfterRebootS = 8
# Three segment durations without an upload show that delivery has stopped.
kWatchWithoutUploadsS = 3 * kSegmentDurationMs // 1000


class TestPushAvTransportResumesAfterRebootWithPrivacy(MatterTestCommissionedDevice, PAVSTTestBase, PAVSTIUtils):
    # The test reboots the DUT, which the background wildcard subscription does not survive.
    disable_wildcard_subscription = True

    @async_test_body
    async def setup_class(self):
        self.server = PushAvServerProcess(server_path=self.user_params.get("th_server_app_path", None))
        self.server.start(expected_output="Running on https://0.0.0.0:1234", timeout=30)
        super().setup_class()

    def teardown_class(self):
        if self.server is not None:
            self.server.terminate()
        super().teardown_class()

    async def wait_for_new_upload(self, uploadStreamID: str, step: str):
        start = self.server.get_upload_count(uploadStreamID)
        for _ in range(kWaitForUploadS):
            await asyncio.sleep(1)
            if self.server.get_upload_count(uploadStreamID) > start:
                return
        asserts.fail(f"The Recording transport uploaded nothing in {kWaitForUploadS} s {step}")

    @async_test_body
    async def test_restored_transport_resumes_after_privacy(self):
        endpoint = self.get_endpoint()

        tlsEndpointId, host_ip = await self.precondition_provision_tls_endpoint(
            server=self.server, host_ip=self.user_params.get("host_ip", None))
        await self.check_and_delete_all_push_av_transports(endpoint, pavst.Attributes)
        await self.allocate_one_video_stream()
        await self.allocate_one_audio_stream()
        videoStreamID = (await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedVideoStreams))[0].videoStreamID
        audioStreamID = (await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedAudioStreams))[0].audioStreamID

        uploadStreamID = self.server.create_stream(SupportedIngestInterface.cmaf)
        options = {
            "streamUsage": Globals.Enums.StreamUsageEnum.kRecording,
            "videoStreams": [{"videoStreamID": videoStreamID, "videoStreamName": "video"}],
            "audioStreams": [{"audioStreamID": audioStreamID, "audioStreamName": "audio"}],
            "TLSEndpointID": tlsEndpointId,
            "url": f"https://{host_ip}:1234/streams/{uploadStreamID}/",
            "triggerOptions": {"triggerType": pavst.Enums.TransportTriggerTypeEnum.kContinuous},
            "ingestMethod": pavst.Enums.IngestMethodsEnum.kCMAFIngest,
            "containerOptions": {
                "containerType": pavst.Enums.ContainerFormatEnum.kCmaf,
                "CMAFContainerOptions": {"CMAFInterface": pavst.Enums.CMAFInterfaceEnum.kInterface1, "chunkDuration": 4,
                                         "segmentDuration": kSegmentDurationMs, "sessionGroup": 3, "trackName": "media"},
            },
        }
        response = await self.send_single_cmd(endpoint=endpoint, cmd=pavst.Commands.AllocatePushTransport(transportOptions=options))
        connectionID = response.transportConfiguration.connectionID
        await self.send_single_cmd(endpoint=endpoint, cmd=pavst.Commands.SetTransportStatus(
            connectionID=connectionID, transportStatus=pavst.Enums.TransportStatusEnum.kActive))
        await self.wait_for_new_upload(uploadStreamID, "before privacy")

        log.info("SoftRecordingPrivacyModeEnabled on, then reboot: the restored transport stays Active and paused")
        await self.write_single_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(True), endpoint)
        await self.request_device_reboot()

        connections = await self.read_pavst_attribute_expect_success(endpoint, pavst.Attributes.CurrentConnections)
        asserts.assert_equal([c.transportStatus for c in connections if c.connectionID == connectionID],
                             [pavst.Enums.TransportStatusEnum.kActive], "The restored connection is not stored as Active")
        await asyncio.sleep(kSettleAfterRebootS)
        countWhilePaused = self.server.get_upload_count(uploadStreamID)
        await asyncio.sleep(kWatchWithoutUploadsS)
        asserts.assert_equal(self.server.get_upload_count(uploadStreamID), countWhilePaused,
                             "The restored Recording transport uploaded with SoftRecordingPrivacyModeEnabled on")

        log.info("SoftRecordingPrivacyModeEnabled off: the restored transport uploads again")
        await self.write_single_attribute(avsm.Attributes.SoftRecordingPrivacyModeEnabled(False), endpoint)
        await self.wait_for_new_upload(uploadStreamID, "after privacy turned off")

        await self.send_single_cmd(endpoint=endpoint, cmd=pavst.Commands.SetTransportStatus(
            connectionID=connectionID, transportStatus=pavst.Enums.TransportStatusEnum.kInactive))
        await self.check_and_delete_all_push_av_transports(endpoint, pavst.Attributes)
        await self.postcondition_remove_tls_endpoint(tlsEndpointId)


if __name__ == "__main__":
    default_matter_test_main()
