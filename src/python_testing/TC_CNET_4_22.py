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
#

# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     app: ${ALL_DEVICES_APP}
#     factory-reset: true
#     quiet: true
#     tags: [ble-thread]
#     app-ready-pattern: "APP STATUS: Starting event loop"
#     app-args: --discriminator 3840 --KVS /tmp/cnet_4_22_kvs --ble-controller 0 --thread-arg=--log-file=/tmp/chip_ot_node2.log --thread-arg=2
#     script-args: >
#       --storage-path /tmp/cnet_4_22_admin_storage.json
#       --commissioning-method ble-thread
#       --discriminator 3840
#       --passcode 20202021
#       --dut-node-id 0x12344321
#       --endpoint 0
#       --ble-controller 1
#       --thread-dataset-hex 0e08000000000001000000030000104a0300001635060004001fffe0020884fa18779329ac770708fd269658e44aa21a030f4f70656e5468726561642d32386335010228c50c0402a0f7f8051000112233445566778899aabbccddeeff041000112233445566778899aabbccddeeff
#       --PICS src/app/tests/suites/certification/ci-pics-values
# === END CI TEST ARGUMENTS ===

import logging
import math
import random
import string

from mobly import asserts

import matter.clusters as Clusters
from matter.clusters.Types import NullValue
from matter.testing.decorators import has_feature, run_if_endpoint_matches
from matter.testing.matter_asserts import (assert_int_in_range, assert_string_length, assert_valid_uint8, assert_valid_uint16,
                                           assert_valid_uint64)
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import TestStep, default_matter_test_main

log = logging.getLogger(__name__)


class TC_CNET_4_22(MatterTestCommissionedDevice):
    """
    [TC-CNET-4.22] [Thread] Verification for ScanNetworks command [DUT-Server].
    Example Usage:
        To run the test case, use the following command:
        ```bash
        python src/python_testing/TC_CNET_4_22.py --commissioning-method ble-thread -discriminator <discriminator> -passcode <passcode> \
               --endpoint <endpoint_value> --thread-dataset-hex <dataset_value>
        ```
        Where `<endpoint_value>` should be replaced with the actual endpoint
        number for the Network Commissioning cluster on the DUT, and
        `<dataset_value>` should be replaced with the Thread Operational Dataset
        in hexadecimal format.
    """

    def steps_TC_CNET_4_22(self):
        return [
            TestStep('Precondition', 'TH is commissioned and arms the fail-safe for each scan and Breadcrumb read'),
            TestStep(1, 'TH sends ScanNetworks command to the DUT with the SSID field omitted and the Breadcrumb field set to 1'),
            TestStep(2, 'TH reads Breadcrumb attribute from the General Commissioning Cluster'),
            TestStep(3, 'TH sends ScanNetworks command to the DUT with the SSID field set to null and the Breadcrumb field set to 2'),
            TestStep(4, 'TH reads Breadcrumb attribute from the General Commissioning Cluster'),
            TestStep(5, 'TH sends ScanNetworks command to the DUT with the SSID field set to a random string of ASCII characters with a size of between 1 and 31 characters and the Breadcrumb field set to 3'),
            TestStep(6, 'TH reads Breadcrumb attribute from the General Commissioning Cluster')
        ]

    def desc_TC_CNET_4_22(self):
        return '[TC-CNET-4.22] [Thread] Verification for ScanNetworks command [DUT-Server]'

    @property
    def default_timeout(self) -> int:
        # ScanMaxTimeSeconds is an 8-bit attribute. Allow three scans plus the usual harness overhead.
        return 3 * 255 + super().default_timeout

    def pics_TC_CNET_4_22(self):
        return ['CNET.S.F01']

    def scan_network_response_thread_scan_results(self, thread_interfaces: list[str]):

        # Verify Thread interfaces are not None and length equal to 0
        asserts.assert_true(thread_interfaces is not None, "There are not any Thread interfaces available")
        asserts.assert_true(len(thread_interfaces) > 0, "Expected to find at least one Thread network")

        log.info("Threads: %s", thread_interfaces)

        # Each element in the ThreadScanResults list will have the following fields:
        for thread_interface in thread_interfaces:

            log.info("Thread interface: %s", thread_interface)

            # PanId with a range of 0 to 65534 (2**16-2)
            assert_int_in_range(thread_interface.panId, 0, 65534, "PanId")

            # ExtendedPanId
            assert_valid_uint64(thread_interface.extendedPanId, "Extended PanId")

            # NetworkName is a string with a size of 1 to 16 bytes
            assert_string_length(thread_interface.networkName, "NetworkName", 1, 16)

            # Channel is of type uint16 with a range 0 to 65535 (2**16-1)
            assert_valid_uint16(thread_interface.channel, "Channel")

            # Version is a uint8
            assert_valid_uint8(thread_interface.version, "Version")

            # ExtendedAddress is a hwaddr with a size of 8 bytes
            expected_len_bytes_extended_address = 8
            asserts.assert_equal(len(thread_interface.extendedAddress), expected_len_bytes_extended_address,
                                 f"The hwaddr value is {len(thread_interface.extendedAddress)} bytes long instead of {expected_len_bytes_extended_address}")

            asserts.assert_true(isinstance(thread_interface.extendedAddress, bytes),
                                "ExtendedAddress is not a hwadr instance")

            # RSSI is an of type int8 with a range of -120 to 0
            assert_int_in_range(thread_interface.rssi, -120, 0, "RSSI")

            # LQI is a uint8
            assert_valid_uint8(thread_interface.lqi, "LQI")

    async def read_and_check_breadcrumb(self, expected_breadcrumb):

        # TH reads Breadcrumb attribute from the General Commissioning Cluster
        breadcrumb = await self.read_single_attribute_check_success(
            endpoint=0, cluster=Clusters.GeneralCommissioning, attribute=Clusters.GeneralCommissioning.Attributes.Breadcrumb)

        # Verify that the Breadcrumb attribute is set to 'expected_breadcrumb'
        asserts.assert_equal(breadcrumb, expected_breadcrumb,
                             f"Breadcrumb value is {breadcrumb} and it should be equal to {expected_breadcrumb}")

    @run_if_endpoint_matches(has_feature(Clusters.NetworkCommissioning, Clusters.NetworkCommissioning.Bitmaps.Feature.kThreadNetworkInterface))
    async def test_TC_CNET_4_22(self):

        self.step('Precondition')
        gen_comm = Clusters.GeneralCommissioning
        info = await self.read_single_attribute_check_success(
            endpoint=0, cluster=gen_comm, attribute=gen_comm.Attributes.BasicCommissioningInfo)

        cnet = Clusters.NetworkCommissioning
        scan_max_s = await self.read_single_attribute_check_success(cluster=cnet, attribute=cnet.Attributes.ScanMaxTimeSeconds)
        round_trip = self.default_controller.ComputeRoundTripTimeout
        scan_timeout_ms = round_trip(self.dut_node_id, upperLayerProcessingTimeoutMs=scan_max_s * 1000)
        transport_ms = round_trip(self.dut_node_id, upperLayerProcessingTimeoutMs=0)
        # Allow for the arm response, the scan and the Breadcrumb read within one fail-safe context.
        pair_budget_s = math.ceil((scan_timeout_ms + 2 * transport_ms) / 1000)
        expiry_s = min(info.maxCumulativeFailsafeSeconds, max(info.failSafeExpiryLengthSeconds, pair_budget_s))

        random_ssid = ''.join(random.choices(string.ascii_letters + string.digits + string.punctuation,
                                             k=random.randint(1, 31))).encode('utf-8')
        for step, ssid, breadcrumb in ((1, b'', 1), (3, NullValue, 2), (5, random_ssid, 3)):
            # Re-arming the same context cannot extend its cumulative lifetime.
            await self._verify_thread_scan(step, ssid, breadcrumb, expiry_s, scan_timeout_ms)

    async def _set_fail_safe(self, expiry_s):
        gen_comm = Clusters.GeneralCommissioning
        response = await self.send_single_cmd(endpoint=0, cmd=gen_comm.Commands.ArmFailSafe(
            expiryLengthSeconds=expiry_s, breadcrumb=0))
        action = 'arm' if expiry_s else 'expire'
        asserts.assert_equal(response.errorCode, gen_comm.Enums.CommissioningErrorEnum.kOk, f"Failed to {action} the fail-safe")

    async def _verify_thread_scan(self, step, ssid, breadcrumb, expiry_s, scan_timeout_ms):
        cnet = Clusters.NetworkCommissioning
        checks_completed = False
        try:
            await self._set_fail_safe(expiry_s)
            self.step(step)
            response = await self.send_single_cmd(cmd=cnet.Commands.ScanNetworks(ssid=ssid, breadcrumb=breadcrumb),
                                                  interactionTimeoutMs=scan_timeout_ms)
            log.info("Scan network response: %s", response)
            asserts.assert_equal(response.networkingStatus, cnet.Enums.NetworkCommissioningStatusEnum.kSuccess,
                                 "NetworkingStatus is not Success")
            if response.debugText:
                asserts.assert_less_equal(len(response.debugText), 512,
                                          f"DebugText length {len(response.debugText)} was out of range")
            asserts.assert_true(response.wiFiScanResults is None, "WiFi network was found and it was not supposed to be found")
            self.scan_network_response_thread_scan_results(response.threadScanResults)

            self.step(step + 1)
            await self.read_and_check_breadcrumb(expected_breadcrumb=breadcrumb)
            checks_completed = True
        finally:
            try:
                await self._set_fail_safe(0)
            except Exception:
                if checks_completed:
                    raise
                log.exception("Fail-safe cleanup also failed")


if __name__ == "__main__":
    default_matter_test_main()
