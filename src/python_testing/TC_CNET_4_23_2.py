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
# TC_CNET_4_23_2.py — continuation of TC-CNET-4.23: Network Commissioning on a second
# Wi-Fi profile over an operational (CASE) session.
# Intended to follow TC_CNET_4_23; the DUT must already be commissioned before this
# test runs (default harness behaviour when commissioning_method is configured).
#

import logging

from mobly import asserts

import matter.clusters as Clusters
from matter.commissioning import ROOT_ENDPOINT_ID
from matter.exceptions import ChipStackError
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import default_matter_test_main

logger = logging.getLogger(__name__)

# Timeout constants
TIMED_REQUEST_TIMEOUT_MS = 5000         # Matter timed-request window (5s)
FAIL_SAFE_EXPIRY_SECONDS = 300          # Same fail-safe window as the PASE test
DEBUG_TEXT_MAX_BYTES = 512              # NetworkConfigResponse.DebugText max length
TIMEOUT = 300                           # Overall test timeout (5 min)

# Cluster references
cnet = Clusters.NetworkCommissioning
cgen = Clusters.GeneralCommissioning


class TC_CNET_4_23_2(MatterTestCommissionedDevice):
    disable_wildcard_subscription = True

    @staticmethod
    def _assert_debug_text(debug_text, max_bytes: int | None = None) -> None:
        if not debug_text:
            return
        asserts.assert_true(isinstance(debug_text, str),
                            f"DebugText must be a string, got {type(debug_text)}")
        if max_bytes is not None:
            # The limit applies to the UTF-8 encoded length, not the character count.
            encoded_len = len(debug_text.encode("utf-8"))
            asserts.assert_less_equal(encoded_len, max_bytes,
                                      f"DebugText too long: {encoded_len} bytes (max {max_bytes})")

    async def _validate_network_config_response(
        self,
        response: cnet.Commands.NetworkConfigResponse,
        expected_status: cnet.Enums.NetworkCommissioningStatusEnum = None
    ) -> None:
        expected_status = expected_status or cnet.Enums.NetworkCommissioningStatusEnum.kSuccess
        asserts.assert_true(isinstance(response, cnet.Commands.NetworkConfigResponse),
                            "Unexpected response type from NetworkConfig command")
        asserts.assert_equal(response.networkingStatus, expected_status,
                             f"Expected NetworkingStatus {expected_status}, got {response.networkingStatus}")
        self._assert_debug_text(response.debugText, DEBUG_TEXT_MAX_BYTES)

    async def _validate_connect_network_response(
        self,
        response: cnet.Commands.ConnectNetworkResponse,
        expect_success: bool = True
    ) -> None:
        asserts.assert_true(isinstance(response, cnet.Commands.ConnectNetworkResponse),
                            "Unexpected response type from ConnectNetwork command")
        if expect_success:
            asserts.assert_equal(response.networkingStatus,
                                 cnet.Enums.NetworkCommissioningStatusEnum.kSuccess,
                                 f"Expected success, got {response.networkingStatus}")
        else:
            asserts.assert_not_equal(response.networkingStatus,
                                     cnet.Enums.NetworkCommissioningStatusEnum.kSuccess,
                                     "Expected failure, got success")
        # ConnectNetworkResponse.DebugText has no length constraint in the cluster XML,
        # so only its type is checked here.
        self._assert_debug_text(response.debugText)

    async def _read_last_networking_status(
        self,
        endpoint: int,
        expected_status: cnet.Enums.NetworkCommissioningStatusEnum = None,
        valid_statuses: list = None
    ) -> cnet.Enums.NetworkCommissioningStatusEnum:
        status = await self.read_single_attribute_check_success(
            cluster=cnet,
            attribute=cnet.Attributes.LastNetworkingStatus,
            endpoint=endpoint,
        )
        logger.info(" --- LastNetworkingStatus = %s", status)
        if expected_status is not None:
            asserts.assert_equal(status, expected_status,
                                 f"Expected {expected_status}, got {status}")
        elif valid_statuses is not None:
            asserts.assert_in(status, valid_statuses,
                              f"Expected one of {valid_statuses}, got {status}")
        return status

    async def _connect_network_interaction_timeout_ms(self, endpoint: int) -> int:
        # timedRequestTimeoutMs only sets the timed-request window. The response timeout must
        # cover the DUT's ConnectMaxTimeSeconds plus transport overhead, as the SDK
        # commissioning flow does with ComputeRoundTripTimeout.
        connect_max_time_seconds = await self.read_single_attribute_check_success(
            cluster=cnet,
            attribute=cnet.Attributes.ConnectMaxTimeSeconds,
            endpoint=endpoint,
        )
        timeout_ms = self.default_controller.ComputeRoundTripTimeout(
            self.dut_node_id, upperLayerProcessingTimeoutMs=connect_max_time_seconds * 1000)
        logger.info(" --- ConnectMaxTimeSeconds = %d, ConnectNetwork interaction timeout = %d ms",
                    connect_max_time_seconds, timeout_ms)
        return timeout_ms

    def _expire_pase_session(self) -> None:
        # send_single_cmd allows PASE sessions, so a PASE session cached from commissioning
        # would otherwise be reused. Close BLE and expire all sessions so the next command
        # establishes a CASE session, as TC_CNET_4_23 does before its CASE command.
        try:
            self.default_controller.CloseBLEConnection()
        except ChipStackError as e:  # chipstack-ok
            # Nothing to close when the DUT was commissioned on-network.
            logger.info(" --- CloseBLEConnection: %s", e)
        self.default_controller.ExpireSessions(self.dut_node_id)

    def pics_TC_CNET_4_23_2(self):
        return ['CNET.S.F00']

    @property
    def default_timeout(self) -> int:
        return TIMEOUT

    @async_test_body
    async def test_TC_CNET_4_23_2(self):
        """[TC-CNET-4.23] [Wi-Fi] Second SSID commissioning over CASE [DUT-Server]"""

        endpoint = ROOT_ENDPOINT_ID

        second_ssid = self.user_params.get("second_ssid")
        second_password = self.user_params.get("second_password")
        asserts.assert_is_not_none(second_ssid, "user_params.second_ssid is required")
        asserts.assert_is_not_none(second_password, "user_params.second_password is required")

        correct_ssid = second_ssid.encode("utf-8")
        correct_password = second_password.encode("utf-8")

        # The wrong password must differ from the configured one, otherwise ConnectNetwork
        # succeeds at step 3 and the failure checks are never exercised.
        incorrect_password = b"IncorrectPassword123"
        if incorrect_password == correct_password:
            incorrect_password += b"_"

        # Drop any PASE session left over from commissioning so every command below runs over CASE.
        self._expire_pase_session()

        feature_map = await self.read_single_attribute_check_success(
            cluster=cnet,
            attribute=cnet.Attributes.FeatureMap,
            endpoint=endpoint,
        )
        if not (feature_map & cnet.Bitmaps.Feature.kWiFiNetworkInterface):
            logger.info(" --- Device does not support WiFi on endpoint 0, skipping remaining steps")
            self.mark_all_remaining_steps_skipped(1)
            return

        connect_timeout_ms = await self._connect_network_interaction_timeout_ms(endpoint)

        # Step 1: ArmFailSafe over CASE
        self.step(1, "TH sends ArmFailSafe over CASE with ExpiryLengthSeconds = 300, Breadcrumb = 100",
                  expectation="Verify that DUT sends ArmFailSafeResponse with ErrorCode OK (0)")
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cgen.Commands.ArmFailSafe(expiryLengthSeconds=FAIL_SAFE_EXPIRY_SECONDS, breadcrumb=100),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        asserts.assert_true(isinstance(response, cgen.Commands.ArmFailSafeResponse),
                            "Expected ArmFailSafeResponse")
        asserts.assert_equal(response.errorCode, cgen.Enums.CommissioningErrorEnum.kOk,
                             f"ArmFailSafe failed with errorCode={response.errorCode}")

        # Step 2: AddOrUpdateWiFiNetwork with correct SSID but incorrect password
        self.step(2, "TH sends AddOrUpdateWiFiNetwork with the second SSID and an incorrect password, Breadcrumb = 101",
                  expectation="Verify that DUT sends NetworkConfigResponse with the following response fields:\n"
                              "1. NetworkingStatus is kSuccess (0)\n"
                              "2. DebugText is of type string with max length 512 or empty")
        logger.info(" --- Using SSID: %s with incorrect password", second_ssid)
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.AddOrUpdateWiFiNetwork(
                ssid=correct_ssid, credentials=incorrect_password, breadcrumb=101),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        await self._validate_network_config_response(response)

        # Step 3: ConnectNetwork with incorrect password — expect failure
        self.step(3, "TH sends ConnectNetwork with the second SSID, Breadcrumb = 102",
                  expectation="Verify that DUT sends ConnectNetworkResponse with the following response fields:\n"
                              "1. NetworkingStatus is NOT kSuccess (0)\n"
                              "2. DebugText is of type string or empty")
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.ConnectNetwork(networkID=correct_ssid, breadcrumb=102),
            interactionTimeoutMs=connect_timeout_ms)
        await self._validate_connect_network_response(response, expect_success=False)
        logger.info(" --- ConnectNetwork failed as expected with incorrect credentials")

        # Step 4: Read LastNetworkingStatus — expect kAuthFailure or kOtherConnectionFailure
        self.step(4, "TH reads LastNetworkingStatus",
                  expectation="Verify LastNetworkingStatus is 'kAuthFailure' or 'kOtherConnectionFailure'")
        await self._read_last_networking_status(
            endpoint,
            valid_statuses=[
                cnet.Enums.NetworkCommissioningStatusEnum.kAuthFailure,
                cnet.Enums.NetworkCommissioningStatusEnum.kOtherConnectionFailure])

        # Step 5: AddOrUpdateWiFiNetwork with correct credentials
        self.step(5, "TH sends AddOrUpdateWiFiNetwork with the second SSID and the correct password, Breadcrumb = 103",
                  expectation="Verify that DUT sends NetworkConfigResponse with the following response fields:\n"
                              "1. NetworkingStatus is kSuccess (0)\n"
                              "2. DebugText is of type string with max length 512 or empty")
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.AddOrUpdateWiFiNetwork(
                ssid=correct_ssid, credentials=correct_password, breadcrumb=103),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        await self._validate_network_config_response(response)

        # Step 6: ConnectNetwork with correct credentials — expect success
        self.step(6, "TH sends ConnectNetwork with the second SSID, Breadcrumb = 104",
                  expectation="Verify that DUT sends ConnectNetworkResponse with the following response fields:\n"
                              "1. NetworkingStatus is kSuccess (0)\n"
                              "2. DebugText is of type string or empty")
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.ConnectNetwork(networkID=correct_ssid, breadcrumb=104),
            interactionTimeoutMs=connect_timeout_ms)
        await self._validate_connect_network_response(response, expect_success=True)
        logger.info(" --- ConnectNetwork succeeded for SSID: %s", second_ssid)


if __name__ == "__main__":
    default_matter_test_main()
