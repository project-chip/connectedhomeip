#
#    Copyright (c) 2025 Project CHIP Authors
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
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --PICS src/app/tests/suites/certification/ci-pics-values
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#       --endpoint 1
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

import logging

from mobly import asserts
from TC_AVSUMTestBase import AVSUMTestBase

import matter.clusters as Clusters
from matter.clusters import Globals
from matter.interaction_model import Status
from matter.testing.decorators import has_feature, run_if_endpoint_matches
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import TestStep, default_matter_test_main

log = logging.getLogger(__name__)


class TC_AVSUM_2_8(MatterTestCommissionedDevice, AVSUMTestBase):

    def desc_TC_AVSUM_2_8(self) -> str:
        return "[TC-AVSUM-2.8] DPTZRelativeMove command validation"

    def steps_TC_AVSUM_2_8(self) -> list[TestStep]:
        return [
            TestStep(1, "Commissioning, already done"),
            TestStep(2, "Send DPTZRelativeMove with an unknown stream ID, but valid Zoom Delta verify NotFound response"),
            TestStep(3, "Send a VideoStreamAllocate command to AVStreamManagement to allocate a video stream ID. Record the returned ID"),
            TestStep(4, "Send DPTZRelativeMove with the allocated stream ID, invalid Zoom Delta. Verify ConstraintError response"),
            TestStep(5, "Create a half-sensor-size viewport in the top right corner of the sensor. Set this via DPTZSetViewport"),
            TestStep(6, "Send DPTZRelativeMove with DeltaX = -2 * x1 and DeltaY = -2 * height of the viewport, moving it beyond the cartesian plane. Verify success"),
            TestStep(7, "Read the DPTZStreams attribute, verify the viewport keeps its size and is moved to the top left corner of the sensor. Store it"),
            TestStep(8, "Send DPTZRelativeMove with DeltaX = 100, limited to the space between the viewport and the sensor edge. Verify success"),
            TestStep(9, "Read the DPTZStreams attribute, verify that the new viewport is the old viewport + deltaX"),
            TestStep(10, "Send DPTZRelativeMove with DeltaY = 100, limited to the space between the viewport and the sensor edge. Verify success"),
            TestStep(11, "Read the DPTZStreams attribute, verify that the new viewport is the old viewport + deltaY"),
            TestStep(12, "Send DPTZRelativeMove with ZoomDelta = -100 repeatedly (at most 20 times) until the viewport is the full sensor. Verify success each time and that the full sensor is reached"),
            TestStep(13, "Create values of deltaX and deltaY that would move the full-sensor viewport beyond the top left of the sensor Cartesian plane"),
            TestStep(14, "Via DPTZRelativeMove send the created values of deltaX and deltaY. Verify success"),
            TestStep(15, "Read the DPTZStreams attribute, verify that the viewport keeps its size and is moved to the nearest position within the sensor, i.e. the full sensor"),
            TestStep(16, "Set a half-sensor-size viewport in the center of the sensor via DPTZSetViewport. Send DPTZRelativeMove with deltaX and deltaY that move it beyond the bottom right of the sensor. Verify success"),
            TestStep(17, "Read the DPTZStreams attribute, verify that the viewport keeps its size and is moved to the bottom right corner of the sensor"),
            TestStep(18, "Send DPTZRelativeMove with a Zoom Delta of 100% (make the viewport smaller than the minimum). Verify success"),
            TestStep(19, "Read the DPTZStreams attribute and MinViewportResolution, verify the viewport has the dimensions of MinViewportResolution and is within the sensor"),
        ]

    def pics_TC_AVSUM_2_8(self) -> list[str]:
        return [
            "AVSUM.S", "AVSUM.S.F00", "AVSM.S"
        ]

    @run_if_endpoint_matches(has_feature(Clusters.CameraAvSettingsUserLevelManagement,
                                         Clusters.CameraAvSettingsUserLevelManagement.Bitmaps.Feature.kDigitalPTZ) and
                             has_feature(Clusters.CameraAvStreamManagement,
                                         Clusters.CameraAvStreamManagement.Bitmaps.Feature.kVideo))
    async def test_TC_AVSUM_2_8(self):
        cluster = Clusters.Objects.CameraAvSettingsUserLevelManagement
        attributes = cluster.Attributes
        clusterAVSTR = Clusters.Objects.CameraAvStreamManagement
        attributesAVSTR = clusterAVSTR.Attributes
        endpoint = self.get_endpoint()

        self.step(1)  # Already done, immediately go to step 2

        self.step(2)
        # Create a dummy stream ID, initially it will fail.
        failingvideostreamID = 5

        # Send a dptzrelativemove for the dodgy stream
        # Include a valid ZoomDelta
        await self.send_dptz_relative_move_command(endpoint, failingvideostreamID, zoomDelta=50, expected_status=Status.NotFound)

        self.step(3)
        # Allocate the stream
        videoStreamID = await self.video_stream_allocate_command(endpoint)

        # DPTZSetViewport requires the viewport to have the aspect ratio of the stream's MaxResolution, the viewports below
        # have the aspect ratio of the sensor.
        sensordimensions = await self.read_avstr_attribute_expect_success(endpoint, attributesAVSTR.VideoSensorParams)
        sensorwidth = sensordimensions.sensorWidth
        sensorheight = sensordimensions.sensorHeight
        allocatedstreams = await self.read_avstr_attribute_expect_success(endpoint, attributesAVSTR.AllocatedVideoStreams)
        maxresolution = next(stream.maxResolution for stream in allocatedstreams if stream.videoStreamID == videoStreamID)
        asserts.assert_equal(maxresolution.width * sensorheight, maxresolution.height * sensorwidth,
                             "The allocated stream's MaxResolution does not have the aspect ratio of the sensor, "
                             "deallocate the stream so it can be allocated with MaxResolution equal to the sensor size")

        self.step(4)
        # Send a dptzrelativemove for the correct stream but with an invalid ZoomDelta
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, zoomDelta=101, expected_status=Status.ConstraintError)

        viewportwidth = sensorwidth // 2
        viewportheight = sensorheight // 2
        minviewport = await self.read_avstr_attribute_expect_success(endpoint, attributesAVSTR.MinViewportResolution)
        if viewportwidth < minviewport.width or viewportheight < minviewport.height:
            log.info("Half the sensor size is smaller than MinViewportResolution, skipping the viewport movement steps")
            self.mark_all_remaining_steps_skipped(5)
            return
        # Halving an odd sensor dimension can change the aspect ratio, and DPTZSetViewport rejects that viewport.
        if viewportwidth * sensorheight != viewportheight * sensorwidth:
            log.info("Half the sensor size does not have the aspect ratio of the sensor, skipping the viewport movement steps")
            self.mark_all_remaining_steps_skipped(5)
            return

        self.step(5)
        # Set a viewport
        x1 = sensorwidth - viewportwidth
        passingviewport = Globals.Structs.ViewportStruct(x1=x1, y1=0, x2=sensorwidth, y2=viewportheight)
        await self.send_dptz_set_viewport_command(endpoint, videoStreamID, passingviewport)

        self.step(6)
        # Send a dptzrelativemove based on the set viewport, move to beyond cartesian plane
        deltaX = -x1 * 2
        deltaY = -viewportheight * 2
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, deltaX=deltaX, deltaY=deltaY)

        self.step(7)
        dptz_streams_dut = await self.read_avsum_attribute_expect_success(endpoint, attributes.DPTZStreams)
        match_found = False
        myViewport = None
        if dptz_streams_dut is not None:
            for streams in dptz_streams_dut:
                if streams.videoStreamID == videoStreamID:
                    # Save the viewport
                    myViewport = streams.viewport
                    expectedviewport = Globals.Structs.ViewportStruct(x1=0, y1=0, x2=viewportwidth, y2=viewportheight)
                    asserts.assert_equal(myViewport, expectedviewport,
                                         "Viewport not moved to the top left corner of the sensor with its size preserved")
                    match_found = True
                    break
        else:
            asserts.assert_fail("DPTZStreams is empty, even though a stream has been allocated")

        if not match_found:
            asserts.assert_fail("Allocated stream not found in DPTZStreams")

        self.step(8)
        # Send a dptzrelativemove based on the current viewport, limited so that the DUT does not clamp it at the sensor edge
        deltaX = min(100, sensorwidth - myViewport.x2)
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, deltaX=deltaX)
        myViewport.x1 = myViewport.x1+deltaX
        myViewport.x2 = myViewport.x2+deltaX

        self.step(9)
        asserts.assert_true(await self.dptzstreamentryvalid(endpoint, videoStreamID, myViewport),
                            "Viewport is not the old viewport + deltaX")

        self.step(10)
        # Send a dptzrelativemove based on the new viewport
        deltaY = min(100, sensorheight - myViewport.y2)
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, deltaY=deltaY)
        myViewport.y1 = myViewport.y1+deltaY
        myViewport.y2 = myViewport.y2+deltaY

        self.step(11)
        asserts.assert_true(await self.dptzstreamentryvalid(endpoint, videoStreamID, myViewport),
                            "Viewport is not the old viewport + deltaY")

        self.step(12)
        fullsensor = Globals.Structs.ViewportStruct(x1=0, y1=0, x2=sensorwidth, y2=sensorheight)
        for _ in range(20):
            await self.send_dptz_relative_move_command(endpoint, videoStreamID, zoomDelta=-100)
            if await self.dptzstreamentryvalid(endpoint, videoStreamID, fullsensor):
                break
        asserts.assert_true(await self.dptzstreamentryvalid(endpoint, videoStreamID, fullsensor),
                            "Viewport did not reach the full sensor")

        self.step(13)
        # Current viewport is at the sensor max, any movement leaves the sensor Cartesian plane
        deltaX = -(sensorwidth // 2)
        deltaY = -(sensorheight // 2)

        self.step(14)
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, deltaX, deltaY)

        self.step(15)
        dptz_streams_dut = await self.read_avsum_attribute_expect_success(endpoint, attributes.DPTZStreams)
        match_found = False
        for streams in dptz_streams_dut:
            if streams.videoStreamID == videoStreamID:
                # verify the viewport dimensions
                asserts.assert_equal((streams.viewport.x1, streams.viewport.y1), (0, 0),
                                     "Viewport not moved to the nearest position within the sensor")
                asserts.assert_equal(streams.viewport.x2, sensorwidth,
                                     "Viewport width not preserved when moved within the sensor")
                asserts.assert_equal(streams.viewport.y2, sensorheight,
                                     "Viewport height not preserved when moved within the sensor")
                match_found = True
                break

        if not match_found:
            asserts.assert_fail("No matching stream found in DPTZStreams")

        self.step(16)
        # A viewport smaller than the sensor, moved past the bottom right, must be shifted back with its size preserved
        quarterx = sensorwidth // 4
        quartery = sensorheight // 4
        centerviewport = Globals.Structs.ViewportStruct(x1=quarterx, y1=quartery,
                                                        x2=quarterx + viewportwidth, y2=quartery + viewportheight)
        await self.send_dptz_set_viewport_command(endpoint, videoStreamID, centerviewport)
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, deltaX=viewportwidth, deltaY=viewportheight)

        self.step(17)
        expectedviewport = Globals.Structs.ViewportStruct(x1=sensorwidth - viewportwidth, y1=sensorheight - viewportheight,
                                                          x2=sensorwidth, y2=sensorheight)
        asserts.assert_true(await self.dptzstreamentryvalid(endpoint, videoStreamID, expectedviewport),
                            "Viewport not moved to the nearest position within the sensor with its size preserved")

        self.step(18)
        await self.send_dptz_relative_move_command(endpoint, videoStreamID, zoomDelta=100)

        self.step(19)
        dptz_streams_dut = await self.read_avsum_attribute_expect_success(endpoint, attributes.DPTZStreams)
        match_found = False
        for streams in dptz_streams_dut:
            if streams.videoStreamID == videoStreamID:
                viewport = streams.viewport
                asserts.assert_equal(viewport.x2 - viewport.x1, minviewport.width,
                                     "Viewport not set to the same width as MinViewportResolution")
                asserts.assert_equal(viewport.y2 - viewport.y1, minviewport.height,
                                     "Viewport not set to the same height as MinViewportResolution")
                asserts.assert_true(
                    viewport.x1 >= 0 and viewport.y1 >= 0 and viewport.x2 <= sensorwidth and viewport.y2 <= sensorheight,
                    "Viewport is not within the sensor")
                match_found = True
                break

        if not match_found:
            asserts.assert_fail("No matching stream found in DPTZStreams")


if __name__ == "__main__":
    default_matter_test_main()
