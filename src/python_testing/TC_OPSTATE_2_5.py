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
#     app: ${ALL_CLUSTERS_APP}
#     app-args: --discriminator 1234 --KVS kvs1 --trace-to json:${TRACE_APP}.json --app-pipe /tmp/opstate_2_5_fifo
#     app-ready-pattern: "APP STATUS: Starting event loop"
#     script-args: >
#       --endpoint 1
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --PICS src/app/tests/suites/certification/ci-pics-values
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#       --app-pipe /tmp/opstate_2_5_fifo
#     factory-reset: true
#     quiet: true
#     # Takes about 83 seconds.
#     tags: [slow]
# === END CI TEST ARGUMENTS ===


from support_modules.opstate_common import TC_OPSTATE_BASE, TestInfo

import matter.clusters as Clusters
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import TestStep, default_matter_test_main


class TC_OPSTATE_2_5(MatterTestCommissionedDevice, TC_OPSTATE_BASE):
    # This test reboots the DUT (step 15). Disable the background wildcard subscription
    # so reads after the reboot are not cross-checked against a now-stale subscription cache.
    disable_wildcard_subscription = True

    def __init__(self, *args):
        super().__init__(*args)

        test_info = TestInfo(
            pics_code="OPSTATE",
            cluster=Clusters.OperationalState
        )

        super().setup_base(test_info=test_info)

    def steps_TC_OPSTATE_2_5(self) -> list[TestStep]:
        return self.STEPS_TC_OPSTATE_BASE_2_5()

    def pics_TC_OPSTATE_2_5(self) -> list[str]:
        return ["OPSTATE.S"]

    @property
    def default_endpoint(self) -> int:
        return 1

    @async_test_body
    async def test_TC_OPSTATE_2_5(self):
        endpoint = self.get_endpoint()

        await self.TEST_TC_OPSTATE_BASE_2_5(endpoint=endpoint)


if __name__ == "__main__":
    default_matter_test_main()
