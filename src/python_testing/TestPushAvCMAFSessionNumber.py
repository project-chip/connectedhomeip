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

"""Checks the CMAFSessionNumber and PushTransportBegin/PushTransportEnd conformance on PushAV transports.

Verifies:
  * CMAFSessionNumber starts at 1 on a newly allocated transport and increments by 1 on each trigger activation.
  * PushTransportEnd reports the same CMAFSessionNumber as the corresponding PushTransportBegin.
  * Uploaded DASH sessions pass strict PushAvServer validation without errors.
  * Deallocating and re-allocating a transport resets CMAFSessionNumber to 1.
  * ManuallyTriggerTransport on a Motion transport reports TriggerType == Command with ActivationReason.
  * DeallocatePushTransport during an active recording still emits PushTransportEnd with the ended CMAFSessionNumber.
"""

import asyncio
import logging
import time

from mobly import asserts
from support_modules.pavst_testbase import PAVSTTestBase
from support_modules.pavsti_utils import PAVSTIUtils, PushAvServerProcess, SupportedIngestInterface

import matter.clusters as Clusters
from matter.clusters import Globals
from matter.interaction_model import InteractionModelError, Status
from matter.testing.decorators import async_test_body
from matter.testing.event_attribute_reporting import EventSubscriptionHandler
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main

log = logging.getLogger(__name__)

kTriggerCount = 3
kInitialDurationS = 4


class TestPushAvCMAFSessionNumber(MatterTestCommissionedDevice, PAVSTTestBase, PAVSTIUtils):
    @async_test_body
    async def setup_class(self):
        super().setup_class()
        self.server = None
        self.tlsEndpointId = None
        self.host_ip = None
        self.server = PushAvServerProcess(server_path=self.user_params.get("th_server_app_path", None))
        self.server.start(expected_output="Running on https://0.0.0.0:1234", timeout=30)

    def teardown_class(self):
        if self.server is not None:
            self.server.terminate()
        super().teardown_class()

    async def _send_with_busy_retry(self, cmd, endpoint, timeout_sec: float = 15.0):
        deadline = time.monotonic() + timeout_sec
        while True:
            try:
                return await self.send_single_cmd(cmd=cmd, endpoint=endpoint)
            except InteractionModelError as e:
                if e.status == Status.Busy and time.monotonic() < deadline:
                    await asyncio.sleep(0.25)
                    continue
                raise

    async def _cleanup_all_transports(self, endpoint):
        pvcluster = Clusters.PushAvStreamTransport
        transport_configs = await self.read_pavst_attribute_expect_success(
            endpoint, pvcluster.Attributes.CurrentConnections
        )
        cleanup_errors: list[Exception] = []
        for config in transport_configs:
            if config.transportStatus == pvcluster.Enums.TransportStatusEnum.kActive:
                try:
                    await self._send_with_busy_retry(
                        pvcluster.Commands.SetTransportStatus(
                            connectionID=config.connectionID,
                            transportStatus=pvcluster.Enums.TransportStatusEnum.kInactive,
                        ),
                        endpoint=endpoint,
                    )
                except InteractionModelError as e:
                    # ExpiryTime auto-deallocation is spec-compliant if the timer expired after reading CurrentConnections.
                    if e.status == Status.NotFound:
                        log.info("Connection %u already expired before deactivation", config.connectionID)
                        continue
                    log.warning("Unexpected error deactivating connection %u during cleanup: %s", config.connectionID, e)
                    cleanup_errors.append(e)
            try:
                await self._send_with_busy_retry(
                    pvcluster.Commands.DeallocatePushTransport(connectionID=config.connectionID),
                    endpoint=endpoint,
                )
            except InteractionModelError as e:
                if e.status == Status.NotFound:
                    log.info("Connection %u already expired before deallocation", config.connectionID)
                else:
                    log.warning("Unexpected error deallocating connection %u during cleanup: %s", config.connectionID, e)
                    cleanup_errors.append(e)
        if cleanup_errors:
            raise cleanup_errors[0]

    def _find_server_stream(self, stream_id: str) -> dict | None:
        streams = self.server._get_json("/streams").get("streams", [])
        for stream in streams:
            if str(stream.get("id")) == str(stream_id):
                return stream
        return None

    async def _wait_for_completed_sessions(self, stream_id: str, expected_count: int, timeout_sec: float = 15.0) -> dict:
        deadline = time.monotonic() + timeout_sec
        last_stream = None
        while time.monotonic() < deadline:
            last_stream = self._find_server_stream(stream_id)
            if last_stream is not None:
                sessions = last_stream.get("sessions", [])
                if len(sessions) == expected_count and all(s.get("complete", False) for s in sessions):
                    return last_stream
            await asyncio.sleep(0.25)
        asserts.fail(
            f"Timed out waiting for {expected_count} completed sessions on stream {stream_id}; last state: {last_stream}"
        )
        return {}

    async def _wait_for_first_segments_uploaded(
        self, stream_id: str, expected_tracks: list[str], timeout_sec: float = 15.0
    ) -> None:
        deadline = time.monotonic() + timeout_sec
        last_stream = None
        while time.monotonic() < deadline:
            last_stream = self._find_server_stream(stream_id)
            if last_stream is not None:
                sessions = last_stream.get("sessions", [])
                if len(sessions) >= 1:
                    tracks = sessions[0].get("tracks", {})
                    if all(tracks.get(name, {}).get("segment_count", 0) >= 1 for name in expected_tracks):
                        return
            await asyncio.sleep(0.25)
        asserts.fail(
            f"Timed out waiting for initial segments on stream {stream_id} tracks {expected_tracks}; last state: {last_stream}"
        )

    @async_test_body
    async def teardown_test(self):
        endpoint = self.get_endpoint()
        avsm = Clusters.CameraAvStreamManagement
        cleanup_errors: list[Exception] = []

        try:
            await self._cleanup_all_transports(endpoint)
        except Exception as e:
            log.warning("Transport cleanup failed during teardown: %s", e)
            cleanup_errors.append(e)

        try:
            await self.postcondition_remove_tls_endpoint(self.tlsEndpointId)
        except Exception as e:
            log.warning("TLS endpoint cleanup failed during teardown: %s", e)
            cleanup_errors.append(e)
        finally:
            self.tlsEndpointId = None

        try:
            allocated_video = await self.read_single_attribute_check_success(
                endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedVideoStreams
            )
            for stream in allocated_video:
                try:
                    await self.send_single_cmd(
                        endpoint=endpoint, cmd=avsm.Commands.VideoStreamDeallocate(videoStreamID=stream.videoStreamID)
                    )
                except InteractionModelError as e:
                    if e.status == Status.NotFound:
                        log.info("Video stream %u already deallocated", stream.videoStreamID)
                    else:
                        log.warning("Failed to deallocate video stream %u: %s", stream.videoStreamID, e)
                        cleanup_errors.append(e)
        except Exception as e:
            log.warning("Reading AllocatedVideoStreams during teardown failed: %s", e)
            cleanup_errors.append(e)

        try:
            allocated_audio = await self.read_single_attribute_check_success(
                endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedAudioStreams
            )
            for stream in allocated_audio:
                try:
                    await self.send_single_cmd(
                        endpoint=endpoint, cmd=avsm.Commands.AudioStreamDeallocate(audioStreamID=stream.audioStreamID)
                    )
                except InteractionModelError as e:
                    if e.status == Status.NotFound:
                        log.info("Audio stream %u already deallocated", stream.audioStreamID)
                    else:
                        log.warning("Failed to deallocate audio stream %u: %s", stream.audioStreamID, e)
                        cleanup_errors.append(e)
        except Exception as e:
            log.warning("Reading AllocatedAudioStreams during teardown failed: %s", e)
            cleanup_errors.append(e)

        super().teardown_test()
        if cleanup_errors:
            raise cleanup_errors[0]

    @async_test_body
    async def test_session_number_per_manual_trigger(self):
        endpoint = self.get_endpoint()
        pvcluster = Clusters.PushAvStreamTransport
        avsm = Clusters.CameraAvStreamManagement
        track_names = ["video", "audio"]

        self.tlsEndpointId, self.host_ip = await self.precondition_provision_tls_endpoint(
            server=self.server, host_ip=self.user_params.get("host_ip", None)
        )
        await self._cleanup_all_transports(endpoint)

        await self.allocate_one_video_stream()
        await self.allocate_one_audio_stream()
        allocated_video = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedVideoStreams
        )
        allocated_audio = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.AllocatedAudioStreams
        )
        video_stream_id = allocated_video[0].videoStreamID
        audio_stream_id = allocated_audio[0].audioStreamID

        upload_stream_id_1 = self.server.create_stream(SupportedIngestInterface.dash)
        self.server.update_expected_track_names(upload_stream_id_1, track_names)

        cmaf_container_options = pvcluster.Structs.ContainerOptionsStruct(
            containerType=pvcluster.Enums.ContainerFormatEnum.kCmaf,
            CMAFContainerOptions=pvcluster.Structs.CMAFContainerOptionsStruct(
                CMAFInterface=pvcluster.Enums.CMAFInterfaceEnum.kInterface2DASH,
                segmentDuration=4000,
                chunkDuration=2000,
                sessionGroup=1,
                trackName="media",
            ),
        )
        allocate_resp_1 = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=pvcluster.Commands.AllocatePushTransport(
                transportOptions=pvcluster.Structs.TransportOptionsStruct(
                    streamUsage=Globals.Enums.StreamUsageEnum.kRecording,
                    videoStreams=[
                        pvcluster.Structs.VideoStreamStruct(videoStreamID=video_stream_id, videoStreamName="video")
                    ],
                    audioStreams=[
                        pvcluster.Structs.AudioStreamStruct(audioStreamID=audio_stream_id, audioStreamName="audio")
                    ],
                    TLSEndpointID=self.tlsEndpointId,
                    url=f"https://{self.host_ip}:1234/streams/{upload_stream_id_1}/",
                    triggerOptions=pvcluster.Structs.TransportTriggerOptionsStruct(
                        triggerType=pvcluster.Enums.TransportTriggerTypeEnum.kCommand,
                        maxPreRollLen=4000,
                    ),
                    ingestMethod=pvcluster.Enums.IngestMethodsEnum.kCMAFIngest,
                    containerOptions=cmaf_container_options,
                    expiryTime=self.DEFAULT_AV_TRANSPORT_EXPIRY_TIME_SEC,
                )
            ),
        )
        connection_id_1 = allocate_resp_1.transportConfiguration.connectionID

        status = await self.psvt_set_transport_status(
            pvcluster.Commands.SetTransportStatus(
                connectionID=connection_id_1, transportStatus=pvcluster.Enums.TransportStatusEnum.kActive
            )
        )
        asserts.assert_equal(status, Status.Success, "SetTransportStatus(Active) failed")

        event_callback = EventSubscriptionHandler(expected_cluster=pvcluster)
        await event_callback.start(self.default_controller, self.dut_node_id, endpoint)
        try:
            time_control = pvcluster.Structs.TransportMotionTriggerTimeControlStruct(
                initialDuration=kInitialDurationS,
                augmentationDuration=1,
                maxDuration=kInitialDurationS,
                blindDuration=1,
            )
            for iteration in range(kTriggerCount):
                expected_session = iteration + 1
                await self._send_with_busy_retry(
                    pvcluster.Commands.ManuallyTriggerTransport(
                        connectionID=connection_id_1,
                        activationReason=pvcluster.Enums.TriggerActivationReasonEnum.kUserInitiated,
                        timeControl=time_control,
                    ),
                    endpoint=endpoint,
                )

                begin = event_callback.wait_for_event_report(pvcluster.Events.PushTransportBegin, timeout_sec=10)
                asserts.assert_equal(begin.connectionID, connection_id_1, "PushTransportBegin for the wrong transport")
                asserts.assert_equal(
                    begin.triggerType,
                    pvcluster.Enums.TransportTriggerTypeEnum.kCommand,
                    "PushTransportBegin reported unexpected TriggerType",
                )
                asserts.assert_equal(
                    begin.activationReason,
                    pvcluster.Enums.TriggerActivationReasonEnum.kUserInitiated,
                    "PushTransportBegin reported unexpected ActivationReason",
                )
                asserts.assert_equal(
                    begin.CMAFSessionNumber,
                    expected_session,
                    f"Trigger {iteration} reported CMAFSessionNumber {begin.CMAFSessionNumber}, expected {expected_session}",
                )

                end = event_callback.wait_for_event_report(
                    pvcluster.Events.PushTransportEnd, timeout_sec=kInitialDurationS + 15
                )
                asserts.assert_equal(end.connectionID, connection_id_1, "PushTransportEnd for the wrong transport")
                asserts.assert_equal(
                    end.CMAFSessionNumber,
                    begin.CMAFSessionNumber,
                    "PushTransportEnd reports a different session than its PushTransportBegin",
                )

            # Check the naturally ended sessions before deactivating, so the result does not depend on how deactivation
            # handles pending uploads.
            stream_1 = await self._wait_for_completed_sessions(upload_stream_id_1, kTriggerCount)

            await self._send_with_busy_retry(
                pvcluster.Commands.SetTransportStatus(
                    connectionID=connection_id_1, transportStatus=pvcluster.Enums.TransportStatusEnum.kInactive
                ),
                endpoint=endpoint,
            )

            asserts.assert_equal(stream_1.get("error_uploads", []), [], f"Unexpected upload errors: {stream_1}")
            asserts.assert_equal(
                [s["id"] for s in stream_1["sessions"]],
                list(range(1, kTriggerCount + 1)),
                "Server sessions do not match expected 1..N numbering",
            )
            valid_paths_1 = {u["file_path"] for u in stream_1.get("valid_uploads", [])}
            for session_num in range(1, kTriggerCount + 1):
                asserts.assert_in(f"session_{session_num}/index.mpd", valid_paths_1)

            await self._send_with_busy_retry(
                pvcluster.Commands.DeallocatePushTransport(connectionID=connection_id_1),
                endpoint=endpoint,
            )

            # Re-allocate a new Motion transport: verify CMAFSessionNumber resets to 1, ManuallyTriggerTransport emits
            # TriggerType == kCommand with ActivationReason, and DeallocatePushTransport mid-recording emits PushTransportEnd(1).
            upload_stream_id_2 = self.server.create_stream(SupportedIngestInterface.dash)
            self.server.update_expected_track_names(upload_stream_id_2, track_names)

            pavst_features = await self.read_pavst_attribute_expect_success(endpoint, pvcluster.Attributes.FeatureMap)
            motion_initial_duration_sec = 60
            motion_trigger_options = pvcluster.Structs.TransportTriggerOptionsStruct(
                triggerType=pvcluster.Enums.TransportTriggerTypeEnum.kMotion,
                motionZones=[],
                motionTimeControl=pvcluster.Structs.TransportMotionTriggerTimeControlStruct(
                    initialDuration=motion_initial_duration_sec,
                    augmentationDuration=5,
                    maxDuration=motion_initial_duration_sec,
                    blindDuration=1,
                ),
                maxPreRollLen=4000,
            )
            if not (pavst_features & pvcluster.Bitmaps.Feature.kPerZoneSensitivity):
                motion_trigger_options.motionSensitivity = 5

            allocate_resp_2 = await self.send_single_cmd(
                endpoint=endpoint,
                cmd=pvcluster.Commands.AllocatePushTransport(
                    transportOptions=pvcluster.Structs.TransportOptionsStruct(
                        streamUsage=Globals.Enums.StreamUsageEnum.kRecording,
                        videoStreams=[
                            pvcluster.Structs.VideoStreamStruct(videoStreamID=video_stream_id, videoStreamName="video")
                        ],
                        audioStreams=[
                            pvcluster.Structs.AudioStreamStruct(audioStreamID=audio_stream_id, audioStreamName="audio")
                        ],
                        TLSEndpointID=self.tlsEndpointId,
                        url=f"https://{self.host_ip}:1234/streams/{upload_stream_id_2}/",
                        triggerOptions=motion_trigger_options,
                        ingestMethod=pvcluster.Enums.IngestMethodsEnum.kCMAFIngest,
                        containerOptions=cmaf_container_options,
                        expiryTime=self.DEFAULT_AV_TRANSPORT_EXPIRY_TIME_SEC,
                    )
                ),
            )
            connection_id_2 = allocate_resp_2.transportConfiguration.connectionID

            await self._send_with_busy_retry(
                pvcluster.Commands.SetTransportStatus(
                    connectionID=connection_id_2, transportStatus=pvcluster.Enums.TransportStatusEnum.kActive
                ),
                endpoint=endpoint,
            )

            trigger_start = time.monotonic()
            await self._send_with_busy_retry(
                pvcluster.Commands.ManuallyTriggerTransport(
                    connectionID=connection_id_2,
                    activationReason=pvcluster.Enums.TriggerActivationReasonEnum.kEmergency,
                ),
                endpoint=endpoint,
            )

            begin_2 = event_callback.wait_for_event_report(pvcluster.Events.PushTransportBegin, timeout_sec=10)
            asserts.assert_equal(begin_2.connectionID, connection_id_2, "PushTransportBegin for the wrong transport")
            asserts.assert_equal(
                begin_2.triggerType,
                pvcluster.Enums.TransportTriggerTypeEnum.kCommand,
                "ManuallyTriggerTransport on Motion transport must report TriggerType == kCommand",
            )
            asserts.assert_equal(
                begin_2.activationReason,
                pvcluster.Enums.TriggerActivationReasonEnum.kEmergency,
                "ManuallyTriggerTransport on Motion transport must report command ActivationReason",
            )
            asserts.assert_equal(
                begin_2.CMAFSessionNumber, 1, "Freshly allocated transport did not reset CMAFSessionNumber to 1"
            )

            # Wait until at least one segment is uploaded on each track so finalization during deallocation produces a
            # complete valid DASH session, verify no natural PushTransportEnd has arrived yet, and deallocate well before
            # the 60s initialDuration expires.
            await self._wait_for_first_segments_uploaded(upload_stream_id_2, track_names)
            asserts.assert_equal(
                event_callback.get_size(),
                0,
                "PushTransportEnd arrived before DeallocatePushTransport was sent",
            )
            await self._send_with_busy_retry(
                pvcluster.Commands.DeallocatePushTransport(connectionID=connection_id_2),
                endpoint=endpoint,
            )
            elapsed_before_dealloc = time.monotonic() - trigger_start
            asserts.assert_less(
                elapsed_before_dealloc,
                motion_initial_duration_sec - 10,
                f"DeallocatePushTransport completed at {elapsed_before_dealloc:.1f}s, too close to {motion_initial_duration_sec}s natural clip expiry",
            )

            end_2 = event_callback.wait_for_event_report(pvcluster.Events.PushTransportEnd, timeout_sec=10)
            asserts.assert_equal(end_2.connectionID, connection_id_2, "PushTransportEnd for the wrong transport")
            asserts.assert_equal(
                end_2.CMAFSessionNumber,
                1,
                "DeallocatePushTransport during active recording did not emit PushTransportEnd with CMAFSessionNumber 1",
            )

            stream_2 = await self._wait_for_completed_sessions(upload_stream_id_2, 1)
            asserts.assert_equal(stream_2.get("error_uploads", []), [], f"Unexpected upload errors on stream 2: {stream_2}")
        finally:
            event_callback.cancel()


if __name__ == "__main__":
    default_matter_test_main()
