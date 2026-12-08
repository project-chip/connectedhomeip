#
#    Copyright (c) 2024 Project CHIP Authors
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
#

# See https://github.com/project-chip/connectedhomeip/blob/master/docs/testing/python.md#defining-the-ci-test-arguments
# for details about the block below.
#
# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     app: ${ALL_DEVICES_APP}
#     # The static power-source device never changes its battery attributes, so it sends no reports to rate-limit.
#     app-args: --device power-source-simulated:1 --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --endpoint 1
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#     factory-reset: true
#     quiet: true
#     # Takes about 36 seconds.
#     tags: [slow]
# === END CI TEST ARGUMENTS ===

import asyncio
import logging

from mobly import asserts

import matter.clusters as Clusters
from matter.clusters.Types import NullValue
from matter.testing.decorators import async_test_body
from matter.testing.event_attribute_reporting import AttributeSubscriptionHandler
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import TestStep, default_matter_test_main

log = logging.getLogger(__name__)


class TC_PS_2_3(MatterTestCommissionedDevice):

    def pics_TC_PS_2_3(self) -> list[str]:
        return ["PWRTL.S"]

    def steps_TC_PS_2_3(self):
        return [TestStep(1, "Commission DUT to TH", ""),
                TestStep(2, "Subscribe to all attributes of the PowerSource Cluster"),
                TestStep(3, "Accumulate all attribute reports on the endpoint under test for 30 seconds",
                            "For each of the attributes in the set of BatTimeToFullCharge, BatPercentRemaining and BatTimeRemaining, verify that there are not more than 4 reports per attribute where the value is non-null over the period of accumulation.")]

    @async_test_body
    async def test_TC_PS_2_3(self):
        # Commissioning, already done.
        self.step(1)

        self.step(2)
        ps = Clusters.PowerSource
        sub_handler = AttributeSubscriptionHandler(expected_cluster=ps)
        await sub_handler.start(self.default_controller, self.dut_node_id, self.get_endpoint())

        self.step(3)
        log.info("This test will now wait for 30 seconds.")
        await asyncio.sleep(30)

        for attr in (ps.Attributes.BatTimeToFullCharge, ps.Attributes.BatPercentRemaining, ps.Attributes.BatTimeRemaining):
            non_null_count = sum(1 for r in sub_handler.attribute_reports[attr] if r.value is not NullValue)
            asserts.assert_less_equal(non_null_count, 4, f"Too many non-null reports for {attr.__name__}")


if __name__ == "__main__":
    default_matter_test_main()
