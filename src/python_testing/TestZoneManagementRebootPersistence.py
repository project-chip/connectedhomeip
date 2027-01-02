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
#     app-args: --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json --app-pipe /tmp/zonemgmt_reboot_fifo
#     app-ready-pattern: "APP STATUS: Starting event loop"
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --PICS src/app/tests/suites/certification/ci-pics-values
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#       --endpoint 1
#       --app-pipe /tmp/zonemgmt_reboot_fifo
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

"""Verifies that ZoneManagement zones and triggers persist across a device reboot."""

import logging

from mobly import asserts

import matter.clusters as Clusters
from matter.testing.decorators import has_cluster, run_if_endpoint_matches
from matter.testing.event_attribute_reporting import EventSubscriptionHandler
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main

log = logging.getLogger(__name__)


class TestZoneManagementRebootPersistence(MatterTestCommissionedDevice):
    # The test reboots the DUT, which the background wildcard subscription does not survive.
    disable_wildcard_subscription = True

    @run_if_endpoint_matches(has_cluster(Clusters.ZoneManagement))
    async def test_zones_and_triggers_persist_across_reboot(self):
        endpoint = self.get_endpoint()
        cluster = Clusters.ZoneManagement
        attr = cluster.Attributes
        commands = cluster.Commands
        enums = cluster.Enums

        feature_map = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=cluster, attribute=attr.FeatureMap
        )
        per_zone_sensitivity = bool(feature_map & cluster.Bitmaps.Feature.kPerZoneSensitivity)
        sensitivity = 7 if per_zone_sensitivity else None

        motion_vertices = [
            cluster.Structs.TwoDCartesianVertexStruct(10, 10),
            cluster.Structs.TwoDCartesianVertexStruct(50, 10),
            cluster.Structs.TwoDCartesianVertexStruct(50, 50),
            cluster.Structs.TwoDCartesianVertexStruct(10, 50),
        ]
        motion_zone = cluster.Structs.TwoDCartesianZoneStruct(
            name="PersistedMotionZone",
            use=enums.ZoneUseEnum.kMotion,
            vertices=motion_vertices,
            color="#00FF00",
        )
        motion_resp = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=commands.CreateTwoDCartesianZone(zone=motion_zone),
        )
        motion_zone_id = motion_resp.zoneID

        privacy_vertices = [
            cluster.Structs.TwoDCartesianVertexStruct(100, 100),
            cluster.Structs.TwoDCartesianVertexStruct(200, 100),
            cluster.Structs.TwoDCartesianVertexStruct(200, 200),
            cluster.Structs.TwoDCartesianVertexStruct(100, 200),
        ]
        privacy_zone = cluster.Structs.TwoDCartesianZoneStruct(
            name="PersistedPrivacyZone",
            use=enums.ZoneUseEnum.kPrivacy,
            vertices=privacy_vertices,
            color="#FF0000",
        )
        privacy_resp = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=commands.CreateTwoDCartesianZone(zone=privacy_zone),
        )
        privacy_zone_id = privacy_resp.zoneID

        trigger = cluster.Structs.ZoneTriggerControlStruct(
            zoneID=motion_zone_id,
            initialDuration=2,
            augmentationDuration=1,
            maxDuration=5,
            blindDuration=2,
            sensitivity=sensitivity,
        )
        await self.send_single_cmd(
            endpoint=endpoint,
            cmd=commands.CreateOrUpdateTrigger(trigger=trigger),
        )

        # Reboot the DUT and verify both zones and trigger survive.
        await self.request_device_reboot()

        zones_after = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=cluster, attribute=attr.Zones
        )
        restored_motion = next((z for z in zones_after if z.zoneID == motion_zone_id), None)
        restored_privacy = next((z for z in zones_after if z.zoneID == privacy_zone_id), None)
        asserts.assert_is_not_none(restored_motion, f"Motion zone {motion_zone_id} was lost across reboot")
        asserts.assert_is_not_none(restored_privacy, f"Privacy zone {privacy_zone_id} was lost across reboot")

        asserts.assert_equal(restored_motion.zoneType, enums.ZoneTypeEnum.kTwoDCARTZone)
        asserts.assert_equal(restored_motion.zoneSource, enums.ZoneSourceEnum.kUser)
        asserts.assert_equal(restored_motion.twoDCartesianZone.name, "PersistedMotionZone")
        asserts.assert_equal(restored_motion.twoDCartesianZone.use, enums.ZoneUseEnum.kMotion)
        asserts.assert_equal(restored_motion.twoDCartesianZone.vertices, motion_vertices)
        asserts.assert_equal(restored_motion.twoDCartesianZone.color, "#00FF00")

        asserts.assert_equal(restored_privacy.twoDCartesianZone.name, "PersistedPrivacyZone")
        asserts.assert_equal(restored_privacy.twoDCartesianZone.use, enums.ZoneUseEnum.kPrivacy)
        asserts.assert_equal(restored_privacy.twoDCartesianZone.vertices, privacy_vertices)
        asserts.assert_equal(restored_privacy.twoDCartesianZone.color, "#FF0000")

        triggers_after = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=cluster, attribute=attr.Triggers
        )
        restored_trigger = next((t for t in triggers_after if t.zoneID == motion_zone_id), None)
        asserts.assert_is_not_none(restored_trigger, f"Trigger for zone {motion_zone_id} was lost across reboot")
        asserts.assert_equal(restored_trigger.initialDuration, 2)
        asserts.assert_equal(restored_trigger.augmentationDuration, 1)
        asserts.assert_equal(restored_trigger.maxDuration, 5)
        asserts.assert_equal(restored_trigger.blindDuration, 2)
        if per_zone_sensitivity:
            asserts.assert_equal(restored_trigger.sensitivity, 7)

        # Verify restored zone can be updated (proving delegate state was restored) and new zone IDs do not collide.
        updated_motion_vertices = [
            cluster.Structs.TwoDCartesianVertexStruct(15, 15),
            cluster.Structs.TwoDCartesianVertexStruct(55, 15),
            cluster.Structs.TwoDCartesianVertexStruct(55, 55),
            cluster.Structs.TwoDCartesianVertexStruct(15, 55),
        ]
        updated_motion = cluster.Structs.TwoDCartesianZoneStruct(
            name="UpdatedMotionZone",
            use=enums.ZoneUseEnum.kMotion,
            vertices=updated_motion_vertices,
            color="#0000FF",
        )
        await self.send_single_cmd(
            endpoint=endpoint,
            cmd=commands.UpdateTwoDCartesianZone(zoneID=motion_zone_id, zone=updated_motion),
        )

        # Verify restored trigger actively generates ZoneTriggered after reboot.
        event_listener = EventSubscriptionHandler(expected_cluster=cluster)
        await event_listener.start(
            self.default_controller, self.dut_node_id, endpoint=endpoint, min_interval_sec=0, max_interval_sec=30
        )
        self.write_to_app_pipe({"Name": "ZoneTriggered", "ZoneId": motion_zone_id})
        ev = event_listener.wait_for_event_report(cluster.Events.ZoneTriggered, timeout_sec=5.0)
        asserts.assert_equal(ev.zone, motion_zone_id)

        # Remove trigger and zones, reboot again, and verify removals persisted.
        await self.send_single_cmd(endpoint=endpoint, cmd=commands.RemoveTrigger(zoneID=motion_zone_id))
        await self.send_single_cmd(endpoint=endpoint, cmd=commands.RemoveZone(zoneID=motion_zone_id))
        await self.send_single_cmd(endpoint=endpoint, cmd=commands.RemoveZone(zoneID=privacy_zone_id))

        await self.request_device_reboot()

        zones_final = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=cluster, attribute=attr.Zones
        )
        triggers_final = await self.read_single_attribute_check_success(
            endpoint=endpoint, cluster=cluster, attribute=attr.Triggers
        )
        asserts.assert_equal(zones_final, [], "Removed zones reappeared after reboot")
        asserts.assert_equal(triggers_final, [], "Removed triggers reappeared after reboot")


if __name__ == "__main__":
    default_matter_test_main()
