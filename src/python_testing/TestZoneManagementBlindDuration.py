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
#     app-args: --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json --app-pipe /tmp/zonemgmt_blind_duration_fifo
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --PICS src/app/tests/suites/certification/ci-pics-values
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#       --endpoint 1
#       --app-pipe /tmp/zonemgmt_blind_duration_fifo
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

"""Regression test for ZoneManagement BlindDuration handling (including BlindDuration=0)."""

import asyncio
import logging

from mobly import asserts

import matter.clusters as Clusters
from matter.testing.decorators import has_cluster, run_if_endpoint_matches
from matter.testing.event_attribute_reporting import EventSubscriptionHandler
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main

log = logging.getLogger(__name__)


class TestZoneManagementBlindDuration(MatterTestCommissionedDevice):
    @run_if_endpoint_matches(has_cluster(Clusters.ZoneManagement))
    async def test_blind_duration_zero_and_nonzero(self):
        endpoint = self.get_endpoint()
        cluster = Clusters.ZoneManagement
        attr = cluster.Attributes
        commands = cluster.Commands
        enums = cluster.Enums

        feature_map = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=cluster, attribute=attr.FeatureMap
        )
        per_zone_sensitivity = bool(feature_map & cluster.Bitmaps.Feature.kPerZoneSensitivity)
        sensitivity = 5 if per_zone_sensitivity else None

        zone_vertices = [
            cluster.Structs.TwoDCartesianVertexStruct(10, 10),
            cluster.Structs.TwoDCartesianVertexStruct(20, 10),
            cluster.Structs.TwoDCartesianVertexStruct(20, 20),
            cluster.Structs.TwoDCartesianVertexStruct(10, 20),
        ]
        zone = cluster.Structs.TwoDCartesianZoneStruct(
            name="BlindDurationTestZone",
            use=enums.ZoneUseEnum.kMotion,
            vertices=zone_vertices,
            color="#00FFFF",
        )
        create_resp = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=commands.CreateTwoDCartesianZone(zone=zone),
        )
        zone_id = create_resp.zoneID

        event_listener = EventSubscriptionHandler(expected_cluster=cluster)
        await event_listener.start(
            self.default_controller, self.dut_node_id, endpoint=endpoint, min_interval_sec=0, max_interval_sec=30
        )

        try:
            # 1. BlindDuration == 0: a second trigger right after ZoneStopped must not be blocked.
            trigger_zero = cluster.Structs.ZoneTriggerControlStruct(
                zoneID=zone_id,
                initialDuration=1,
                augmentationDuration=0,
                maxDuration=2,
                blindDuration=0,
                sensitivity=sensitivity,
            )
            await self.send_single_cmd(
                endpoint=endpoint,
                cmd=commands.CreateOrUpdateTrigger(trigger=trigger_zero),
            )

            self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": zone_id})
            ev = event_listener.wait_for_event_report(cluster.Events.ZoneTriggered, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)

            ev = event_listener.wait_for_event_report(cluster.Events.ZoneStopped, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)
            asserts.assert_equal(ev.reason, enums.ZoneEventStoppedReasonEnum.kActionStopped)

            # With BlindDuration=0, triggering again must immediately generate a second ZoneTriggered event.
            self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": zone_id})
            ev = event_listener.wait_for_event_report(cluster.Events.ZoneTriggered, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)

            ev = event_listener.wait_for_event_report(cluster.Events.ZoneStopped, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)

            # 2. BlindDuration > 0: events during BlindDuration must be ignored, and events after it must succeed.
            blind_duration = 3
            trigger_nonzero = cluster.Structs.ZoneTriggerControlStruct(
                zoneID=zone_id,
                initialDuration=1,
                augmentationDuration=0,
                maxDuration=2,
                blindDuration=blind_duration,
                sensitivity=sensitivity,
            )
            await self.send_single_cmd(
                endpoint=endpoint,
                cmd=commands.CreateOrUpdateTrigger(trigger=trigger_nonzero),
            )

            self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": zone_id})
            ev = event_listener.wait_for_event_report(cluster.Events.ZoneTriggered, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)

            ev = event_listener.wait_for_event_report(cluster.Events.ZoneStopped, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)

            # Trigger during BlindDuration: must be ignored for the full blind window (both immediately and midway).
            self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": zone_id})
            event_listener.wait_for_event_expect_no_report(timeout_sec=1.5)
            self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": zone_id})
            event_listener.wait_for_event_expect_no_report(timeout_sec=1.0)

            # After the full BlindDuration (3s) has elapsed, triggering again must succeed.
            await asyncio.sleep(0.7)
            self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": zone_id})
            ev = event_listener.wait_for_event_report(cluster.Events.ZoneTriggered, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)

            ev = event_listener.wait_for_event_report(cluster.Events.ZoneStopped, timeout_sec=5.0)
            asserts.assert_equal(ev.zone, zone_id)
        finally:
            await self.send_single_cmd(endpoint=endpoint, cmd=commands.RemoveTrigger(zoneID=zone_id))
            await self.send_single_cmd(endpoint=endpoint, cmd=commands.RemoveZone(zoneID=zone_id))


if __name__ == "__main__":
    default_matter_test_main()
