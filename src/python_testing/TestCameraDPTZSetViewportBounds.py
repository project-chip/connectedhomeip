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

"""Regression test for DPTZSetViewport sensor-bounds and coordinate-ordering validation."""

from support_modules.avsum_testbase import AVSUMTestBase

import matter.clusters as Clusters
from matter.clusters import Globals
from matter.interaction_model import Status
from matter.testing.decorators import all_of, has_command, has_feature, run_if_endpoint_matches
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main


class TestCameraDPTZSetViewportBounds(MatterTestCommissionedDevice, AVSUMTestBase):
    @run_if_endpoint_matches(
        all_of(
            has_feature(
                Clusters.CameraAvSettingsUserLevelManagement,
                Clusters.CameraAvSettingsUserLevelManagement.Bitmaps.Feature.kDigitalPTZ,
            ),
            has_feature(
                Clusters.CameraAvStreamManagement,
                Clusters.CameraAvStreamManagement.Bitmaps.Feature.kVideo,
            ),
            has_command(Clusters.CameraAvSettingsUserLevelManagement.Commands.DPTZSetViewport),
        )
    )
    async def test_dptz_set_viewport_rejects_out_of_bounds_and_inverted(self):
        endpoint = self.get_endpoint()
        avsm = Clusters.Objects.CameraAvStreamManagement

        sensor = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=avsm, attribute=avsm.Attributes.VideoSensorParams
        )
        video_stream_id = await self.video_stream_allocate_command(endpoint)
        try:
            # 1. Valid size & aspect ratio, but shifted beyond sensor bounds (x2 > sensorWidth, y2 > sensorHeight).
            shifted_oob = Globals.Structs.ViewportStruct(
                x1=100,
                y1=100,
                x2=sensor.sensorWidth + 100,
                y2=sensor.sensorHeight + 100,
            )
            await self.send_dptz_set_viewport_command(
                endpoint, video_stream_id, shifted_oob, expected_status=Status.ConstraintError
            )

            # 2. Inverted coordinates that wrap uint16_t subtraction (x2 - x1 == sensorWidth, y2 - y1 == sensorHeight).
            half_w = sensor.sensorWidth // 2
            half_h = sensor.sensorHeight // 2
            inverted_wrap = Globals.Structs.ViewportStruct(
                x1=65536 - half_w,
                y1=65536 - half_h,
                x2=sensor.sensorWidth - half_w,
                y2=sensor.sensorHeight - half_h,
            )
            await self.send_dptz_set_viewport_command(
                endpoint, video_stream_id, inverted_wrap, expected_status=Status.ConstraintError
            )

            # 3. Valid in-bounds full-sensor viewport must succeed.
            valid_vp = Globals.Structs.ViewportStruct(
                x1=0, y1=0, x2=sensor.sensorWidth, y2=sensor.sensorHeight
            )
            await self.send_dptz_set_viewport_command(
                endpoint, video_stream_id, valid_vp, expected_status=Status.Success
            )
        finally:
            await self.send_single_cmd(
                endpoint=endpoint,
                cmd=avsm.Commands.VideoStreamDeallocate(videoStreamID=video_stream_id),
            )


if __name__ == "__main__":
    default_matter_test_main()
