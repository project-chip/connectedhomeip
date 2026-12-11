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

"""
TC-CNET-4.24 — [Thread] Network Commissioning Success After Connection Failures.

CASE variant of TC_CNET_4_24 for an already commissioned DUT. It follows the same steps as
the PASE variant, but every command travels over the operational Thread network.

Over CASE the session runs on the Thread network that ConnectNetwork changes: joining another
network takes the DUT off the mesh the TH reaches it on, so a ConnectNetworkResponse may be
lost. As in TC_CNET_4_29, a lost response is accepted and the outcome is verified on the DUT
after it has been rediscovered over CASE. Unlike the PASE variant this test is not gated on
SupportsConcurrentConnection: that attribute is about keeping the commissioning channel up
while joining, and the CASE session has no separate commissioning channel.

Usage:
    python src/python_testing/TC_CNET_4_24_2.py \\
        --commissioning-method ble-thread \\
        --discriminator <discriminator> \\
        --passcode <passcode> \\
        --thread-dataset-hex <dataset_hex>
"""

import asyncio
import logging
import sys
import time
from collections.abc import Callable

from mobly import asserts

import matter.clusters as Clusters
from matter.clusters.Types import NullValue
from matter.commissioning import ROOT_ENDPOINT_ID
from matter.exceptions import ChipStackError
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.problem_notices import UnknownProblemLocation
from matter.testing.runner import default_matter_test_main

logger = logging.getLogger(__name__)

# Timeout constants
TIMED_REQUEST_TIMEOUT_MS = 5000         # Matter timed-request window (5 s)
FAIL_SAFE_EXPIRY_SECONDS = 300          # Same fail-safe window as the PASE variant
NETWORK_STATUS_UPDATE_DELAY = 5         # Grace period for the DUT to publish LastNetworkingStatus (5 s)
DEBUG_TEXT_MAX_BYTES = 512              # NetworkConfigResponse.DebugText max length
REACHABLE_MARGIN_SECONDS = 120          # Rediscovery time on top of ConnectMaxTimeSeconds
REACHABLE_ATTEMPT_TIMEOUT_MS = 20000    # Per-attempt CASE establishment timeout
REACHABLE_RETRY_DELAY = 5               # Delay between rediscovery attempts (5 s)
TIMEOUT = 900                           # Overall test timeout (15 min): two network changes on Thread

# Matter spec version thresholds — the SpecificationVersion attribute uses
# 32-bit encoding: 0xMMmmpp00 (major, minor, patch). 0x01070000 == spec 1.7.0.
MATTER_SPEC_VERSION_1_7 = 0x01070000

# Cluster aliases
cnet = Clusters.NetworkCommissioning
cgen = Clusters.GeneralCommissioning
cbasic = Clusters.BasicInformation

# Thread TLV types (from the Thread Operational Dataset specification)
PAN_ID_TLV_TYPE = 0x01              # 2-byte value
EXTENDED_PAN_ID_TLV_TYPE = 0x02     # 8-byte value


def get_thread_tlv(dataset: bytes, tlv_type: int, expected_length: int | None = None) -> bytes:
    """Returns the value of the first TLV of type tlv_type in a Thread Operational Dataset.

    Raises ValueError if the TLV is missing, runs past the end of the dataset, or does not
    have expected_length bytes (when given).
    """
    i = 0
    while i < len(dataset) - 1:
        current_type = dataset[i]
        current_length = dataset[i + 1]

        if current_type == tlv_type:
            if expected_length is not None and current_length != expected_length:
                raise ValueError(
                    f"Invalid TLV length for type 0x{tlv_type:02x}: {current_length}, expected {expected_length} bytes"
                )
            if i + 2 + current_length <= len(dataset):
                return dataset[i + 2: i + 2 + current_length]
            raise ValueError(f"TLV type 0x{tlv_type:02x} extends beyond dataset boundary")

        i += 2 + current_length

    raise ValueError(f"TLV type 0x{tlv_type:02x} not found in Thread operational dataset")


def modify_thread_tlv(dataset: bytes, tlv_type: int, modifier_fn: Callable[[bytes], bytes]) -> bytes:
    """Returns a copy of a Thread dataset with one TLV's value replaced by modifier_fn(value).

    The new value must have the same length as the original. Raises ValueError otherwise, or
    if the TLV is missing or runs past the end of the dataset.
    """
    result = bytearray(dataset)
    i = 0

    while i < len(result) - 1:
        current_type = result[i]
        current_length = result[i + 1]

        if current_type == tlv_type:
            value_start = i + 2
            value_end = value_start + current_length

            if value_end > len(result):
                raise ValueError(f"TLV type 0x{tlv_type:02x} extends beyond dataset boundary")

            original_value = bytes(result[value_start:value_end])
            modified_value = modifier_fn(original_value)

            if len(modified_value) != current_length:
                raise ValueError(
                    f"Modified TLV value for type 0x{tlv_type:02x} has different length: "
                    f"{len(modified_value)} vs original {current_length}"
                )

            result[value_start:value_end] = modified_value
            logger.info(" --- Modified TLV type 0x%02x (%d bytes)", tlv_type, current_length)
            return bytes(result)

        i += 2 + current_length

    raise ValueError(f"TLV type 0x{tlv_type:02x} not found in dataset")


class TC_CNET_4_24_2(MatterTestCommissionedDevice):

    # The DUT leaves the Thread network the CASE session runs on. The background wildcard
    # subscription does not survive that, and reads afterwards would be checked against a
    # stale cache.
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
        expected_status: cnet.Enums.NetworkCommissioningStatusEnum | None = None,
    ) -> None:
        expected_status = expected_status or cnet.Enums.NetworkCommissioningStatusEnum.kSuccess
        asserts.assert_true(isinstance(response, cnet.Commands.NetworkConfigResponse),
                            "Unexpected response type from NetworkConfig command")
        asserts.assert_equal(response.networkingStatus, expected_status,
                             f"Expected NetworkingStatus {expected_status}, got {response.networkingStatus}")
        self._assert_debug_text(response.debugText, DEBUG_TEXT_MAX_BYTES)

    async def _read_networks(self, endpoint: int) -> list:
        return await self.read_single_attribute_check_success(
            cluster=cnet, attribute=cnet.Attributes.Networks, endpoint=endpoint)

    async def _read_last_networking_status(self, endpoint: int) -> cnet.Enums.NetworkCommissioningStatusEnum:
        status = await self.read_single_attribute_check_success(
            cluster=cnet, attribute=cnet.Attributes.LastNetworkingStatus, endpoint=endpoint)
        logger.info(" --- LastNetworkingStatus = %s", status)
        return status

    async def _arm_fail_safe(self, endpoint: int, breadcrumb: int) -> None:
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cgen.Commands.ArmFailSafe(expiryLengthSeconds=FAIL_SAFE_EXPIRY_SECONDS, breadcrumb=breadcrumb),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        asserts.assert_true(isinstance(response, cgen.Commands.ArmFailSafeResponse),
                            "Expected ArmFailSafeResponse")
        asserts.assert_equal(response.errorCode, cgen.Enums.CommissioningErrorEnum.kOk,
                             f"ArmFailSafe failed with errorCode={response.errorCode}")
        logger.info(" --- Fail-safe armed for %d s (Breadcrumb = %d)", FAIL_SAFE_EXPIRY_SECONDS, breadcrumb)

    async def _connect_network_interaction_timeout_ms(self, endpoint: int) -> tuple[int, int]:
        # timedRequestTimeoutMs only sets the timed-request window. The response timeout must
        # cover the DUT's ConnectMaxTimeSeconds plus transport overhead, as the SDK
        # commissioning flow does with ComputeRoundTripTimeout.
        connect_max_time_seconds = await self.read_single_attribute_check_success(
            cluster=cnet, attribute=cnet.Attributes.ConnectMaxTimeSeconds, endpoint=endpoint)
        timeout_ms = self.default_controller.ComputeRoundTripTimeout(
            self.dut_node_id, upperLayerProcessingTimeoutMs=connect_max_time_seconds * 1000)
        logger.info(" --- ConnectMaxTimeSeconds = %d, ConnectNetwork interaction timeout = %d ms",
                    connect_max_time_seconds, timeout_ms)
        return connect_max_time_seconds, timeout_ms

    async def _send_connect_network(self, endpoint: int, network_id: bytes, breadcrumb: int,
                                    interaction_timeout_ms: int) -> cnet.Commands.ConnectNetworkResponse | None:
        """Sends ConnectNetwork. Returns the response, or None if it was lost.

        Same handling as TC_CNET_4_29: carrying the command out can take the DUT off the
        network the CASE session runs on, so a lost response is a valid outcome and the
        result is verified on the DUT after rediscovery.
        """
        try:
            response = await self.send_single_cmd(
                endpoint=endpoint,
                cmd=cnet.Commands.ConnectNetwork(networkID=network_id, breadcrumb=breadcrumb),
                interactionTimeoutMs=interaction_timeout_ms)
        except (TimeoutError, ChipStackError) as error:
            logger.info(" --- No ConnectNetworkResponse arrived (%s); the outcome is verified on the DUT "
                        "after rediscovery", error)
            return None
        asserts.assert_true(isinstance(response, cnet.Commands.ConnectNetworkResponse),
                            "Unexpected response type from ConnectNetwork command")
        logger.info(" --- ConnectNetworkResponse: networkingStatus=%s, errorValue=%s, debugText=%r",
                    response.networkingStatus, response.errorValue, response.debugText)
        # ConnectNetworkResponse.DebugText has no length constraint in the cluster XML,
        # so only its type is checked here.
        self._assert_debug_text(response.debugText)
        return response

    async def _wait_until_reachable(self, timeout: float) -> None:
        """Waits for the DUT to answer over CASE again after a network change.

        Same approach as CNETPDCBaseTest.wait_until_reachable (TC_CNET_4_29): the old session
        runs over the network the DUT has left, so only a new CASE session on a freshly
        resolved address reaches it.
        """
        self.default_controller.ExpireSessions(self.dut_node_id)
        deadline = time.monotonic() + timeout
        while True:
            try:
                await self.default_controller.GetConnectedDevice(
                    nodeId=self.dut_node_id, allowPASE=False, timeoutMs=REACHABLE_ATTEMPT_TIMEOUT_MS)
                logger.info(" --- CASE session with the DUT re-established")
                return
            except (TimeoutError, ChipStackError) as error:
                if time.monotonic() > deadline:
                    asserts.fail(f"The TH could not reach the DUT within {timeout} seconds of it changing networks: "
                                 f"{error}")
                logger.info(" --- The DUT is not reachable yet (%s), retrying in %d seconds", error, REACHABLE_RETRY_DELAY)
                await asyncio.sleep(REACHABLE_RETRY_DELAY)

    def _expire_pase_session(self) -> None:
        # send_single_cmd allows PASE sessions, so a PASE session cached from commissioning
        # would otherwise be reused. Close BLE and expire all sessions so the next command
        # establishes a CASE session.
        try:
            self.default_controller.CloseBLEConnection()
        except ChipStackError as e:  # chipstack-ok
            # Nothing to close when the DUT was commissioned without BLE.
            logger.info(" --- CloseBLEConnection: %s", e)
        self.default_controller.ExpireSessions(self.dut_node_id)

    def _emit_warning(self, msg: str) -> None:
        """Records a non-fatal warning that shows up in the test summary."""
        logger.warning(msg)
        self.record_warning(test_name=self.current_test_info.name,
                            location=UnknownProblemLocation(), problem=msg)

    def _get_thread_dataset(self) -> bytes:
        dataset = self.matter_test_config.thread_operational_dataset
        if dataset is None:
            # Fallback: parse --thread-dataset-hex directly from the command line. The framework
            # only populates thread_operational_dataset when a commissioning method like
            # ble-thread is specified, so this covers runs against a DUT commissioned earlier.
            for i, arg in enumerate(sys.argv):
                if arg == '--thread-dataset-hex' and i + 1 < len(sys.argv):
                    try:
                        dataset = bytes.fromhex(sys.argv[i + 1])
                        logger.info(" --- Parsed thread dataset from --thread-dataset-hex command line argument")
                    except ValueError:
                        asserts.fail(f"Invalid hex value for --thread-dataset-hex: {sys.argv[i + 1]}")
                    break
        if dataset is None:
            asserts.fail("Thread operational dataset must be provided via --thread-dataset-hex <dataset_hex>.")
        return dataset

    def pics_TC_CNET_4_24_2(self) -> list[str]:
        return ['CNET.S.F01']

    @property
    def default_timeout(self) -> int:
        return TIMEOUT

    @async_test_body
    async def test_TC_CNET_4_24_2(self):
        """[TC-CNET-4.24] [Thread] Network Commissioning Success After Connection Failures [DUT-Server] [CASE]"""

        endpoint = ROOT_ENDPOINT_ID

        correct_thread_dataset = self._get_thread_dataset()

        # Extract Extended PAN IDs up-front so they can be logged without ever emitting the
        # full dataset (which contains the Network Key).
        correct_network_id = get_thread_tlv(correct_thread_dataset,
                                            tlv_type=EXTENDED_PAN_ID_TLV_TYPE, expected_length=8)
        correct_pan_id = get_thread_tlv(correct_thread_dataset, tlv_type=PAN_ID_TLV_TYPE, expected_length=2)
        logger.info(" --- Correct Thread dataset: %d bytes, Extended PAN ID: %s, PAN ID: 0x%s",
                    len(correct_thread_dataset), correct_network_id.hex(), correct_pan_id.hex())

        # Build the dataset of an unknown Thread network, as in the PASE variant. MLE attach does
        # not validate the Extended PAN ID (only channel, PAN ID and Network Key matter), so
        # changing only the Extended PAN ID would let the DUT attach to the real network on the
        # same channel and report kSuccess. The PAN ID is changed as well so that no network on
        # the channel matches.
        incorrect_thread_dataset = modify_thread_tlv(
            correct_thread_dataset, EXTENDED_PAN_ID_TLV_TYPE, lambda v: bytes(b ^ 0xAA for b in v))
        incorrect_thread_dataset = modify_thread_tlv(
            incorrect_thread_dataset, PAN_ID_TLV_TYPE, lambda v: bytes(b ^ 0xAA for b in v))
        incorrect_network_id = get_thread_tlv(incorrect_thread_dataset,
                                              tlv_type=EXTENDED_PAN_ID_TLV_TYPE, expected_length=8)
        incorrect_pan_id = get_thread_tlv(incorrect_thread_dataset, tlv_type=PAN_ID_TLV_TYPE, expected_length=2)
        logger.info(" --- Incorrect Thread dataset: %d bytes, Extended PAN ID: %s, PAN ID: 0x%s (modified)",
                    len(incorrect_thread_dataset), incorrect_network_id.hex(), incorrect_pan_id.hex())

        # Step 0: CASE session, SpecificationVersion and fail-safe
        self.step(0, "TH establishes a CASE session with the commissioned DUT, reads SpecificationVersion and "
                     "opens a fail-safe window (300 seconds) for network reconfiguration testing",
                  expectation="The CASE session is established and ArmFailSafeResponse has ErrorCode OK (0)")
        # Drop any PASE session left over from commissioning so every command below runs over CASE.
        self._expire_pase_session()
        try:
            await self.default_controller.GetConnectedDevice(
                nodeId=self.dut_node_id, allowPASE=False, timeoutMs=REACHABLE_ATTEMPT_TIMEOUT_MS)
        except (TimeoutError, ChipStackError) as e:
            asserts.fail(f"Device is not commissioned or a CASE session cannot be established: {e}")
        logger.info(" --- CASE session established")

        feature_map = await self.read_single_attribute_check_success(
            cluster=cnet, attribute=cnet.Attributes.FeatureMap, endpoint=endpoint)
        asserts.assert_true(feature_map & cnet.Bitmaps.Feature.kThreadNetworkInterface,
                            "The Network Commissioning cluster on endpoint 0 does not support Thread")

        # Decides how strict step 4 is. A failed read is a hard error rather than a silent
        # fallback to pre-1.7 leniency, which would let a buggy 1.7+ DUT pass.
        spec_version = await self.read_single_attribute_check_success(
            cluster=cbasic, attribute=cbasic.Attributes.SpecificationVersion, endpoint=endpoint)
        logger.info(" --- SpecificationVersion = 0x%08x", spec_version)
        is_spec_1_7_or_later = spec_version >= MATTER_SPEC_VERSION_1_7

        connect_max_time_seconds, connect_timeout_ms = await self._connect_network_interaction_timeout_ms(endpoint)
        reachable_timeout = connect_max_time_seconds + REACHABLE_MARGIN_SECONDS

        await self._arm_fail_safe(endpoint, breadcrumb=0)

        # Step 1: Remove all configured networks
        self.step(1, "TH reads Networks attribute and removes all configured networks",
                  expectation="Verify that DUT successfully removed all networks\n"
                              "Verify LastNetworkingStatus and LastConnectErrorValue are Null after network removal")
        networks = await self._read_networks(endpoint)
        logger.info(" --- Found %d network(s) configured", len(networks))
        for network in networks:
            logger.info(" --- Removing network with Extended PAN ID: %s", network.networkID.hex())
            response = await self.send_single_cmd(
                endpoint=endpoint,
                cmd=cnet.Commands.RemoveNetwork(networkID=network.networkID, breadcrumb=1),
                timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
            await self._validate_network_config_response(response)

        networks_after = await self._read_networks(endpoint)
        asserts.assert_equal(len(networks_after), 0,
                             f"Expected empty network list, but found {len(networks_after)} network(s)")

        logger.info(" --- Waiting %d s for the DUT to update status...", NETWORK_STATUS_UPDATE_DELAY)
        await asyncio.sleep(NETWORK_STATUS_UPDATE_DELAY)

        last_networking_status = await self._read_last_networking_status(endpoint)
        last_connect_error = await self.read_single_attribute_check_success(
            cluster=cnet, attribute=cnet.Attributes.LastConnectErrorValue, endpoint=endpoint)
        logger.info(" --- LastConnectErrorValue = %s", last_connect_error)
        asserts.assert_is(last_networking_status, NullValue,
                          f"Expected LastNetworkingStatus to be Null, got {last_networking_status}")
        asserts.assert_is(last_connect_error, NullValue,
                          f"Expected LastConnectErrorValue to be Null, got {last_connect_error}")

        # Step 2: AddOrUpdateThreadNetwork for the unknown network
        self.step(2, "TH sends AddOrUpdateThreadNetwork with a valid-format dataset for an unknown network "
                     "(incorrect Extended PAN ID and PAN ID), Breadcrumb = 2",
                  expectation="Verify NetworkConfigResponse with NetworkingStatus kSuccess (0) and DebugText "
                              "of type string with max length 512 or empty")
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.AddOrUpdateThreadNetwork(operationalDataset=incorrect_thread_dataset, breadcrumb=2),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        await self._validate_network_config_response(response)

        # Step 3: ConnectNetwork to the unknown network
        self.step(3, "TH sends ConnectNetwork command with the Extended PAN ID of the unknown network, Breadcrumb = 3, "
                     "then re-establishes CASE with the DUT",
                  expectation="TH logs the ConnectNetworkResponse, or its absence: the DUT may drop the response when "
                              "it leaves the network the CASE session runs on. The TH reaches the DUT again over "
                              "CASE. The connection outcome is verified in step 4.")
        logger.info(" --- Sending ConnectNetwork for unknown network, Extended PAN ID: %s", incorrect_network_id.hex())
        await self._send_connect_network(endpoint, incorrect_network_id, breadcrumb=3,
                                         interaction_timeout_ms=connect_timeout_ms)
        await self._wait_until_reachable(reachable_timeout)

        # Step 4: LastNetworkingStatus after the failed attempt
        self.step(4, "TH reads LastNetworkingStatus after the connection failure",
                  expectation="For DUTs reporting SpecificationVersion >= 1.7: expect kNetworkNotFound (5). "
                              "For pre-1.7 DUTs: expect any non-success status, a mismatch with kNetworkNotFound "
                              "is recorded as a warning but does not fail the test.")
        status = await self._read_last_networking_status(endpoint)
        expected = cnet.Enums.NetworkCommissioningStatusEnum.kNetworkNotFound
        if is_spec_1_7_or_later:
            asserts.assert_equal(status, expected,
                                 f"Spec >= 1.7 DUT: expected LastNetworkingStatus = {expected}, got {status}")
        else:
            asserts.assert_not_equal(status, cnet.Enums.NetworkCommissioningStatusEnum.kSuccess,
                                     "Pre-1.7 DUT: LastNetworkingStatus must not be kSuccess after failed ConnectNetwork")
            if status != expected:
                self._emit_warning(
                    f"Pre-1.7 DUT reported LastNetworkingStatus = {status} after ConnectNetwork "
                    f"to an unknown Thread network, spec 1.7 requires {expected}. "
                    "Accepted for now, but this behavior should be corrected.")

        # Step 5: The unknown network is still configured
        self.step(5, "TH reads Networks attribute",
                  expectation="Verify dataset with incorrect Extended PAN ID is in the network list")
        networks = await self._read_networks(endpoint)
        logger.info(" --- Networks attribute has %d network(s)", len(networks))
        asserts.assert_in(incorrect_network_id, [network.networkID for network in networks],
                          "Incorrect Extended PAN ID not found in Networks attribute")

        # Step 6: RemoveNetwork for the unknown network
        self.step(6, "TH sends RemoveNetwork command with dataset containing incorrect Extended PAN ID, Breadcrumb = 6",
                  expectation="Verify NetworkConfigResponse with NetworkingStatus kSuccess (0)")
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.RemoveNetwork(networkID=incorrect_network_id, breadcrumb=6),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        await self._validate_network_config_response(response)

        # Step 7: Networks list is empty
        self.step(7, "TH reads Networks attribute",
                  expectation="Verify Networks list is empty after removal")
        networks = await self._read_networks(endpoint)
        logger.info(" --- Networks attribute has %d network(s) after removal", len(networks))
        asserts.assert_equal(len(networks), 0,
                             f"Expected empty Networks list, but has {len(networks)} network(s)")

        # Step 8: Connect to the correct network and commit
        self.step(8, "TH re-arms the fail-safe (Breadcrumb = 0), sends AddOrUpdateThreadNetwork with the correct "
                     "dataset (Breadcrumb = 8) and ConnectNetwork (Breadcrumb = 9), re-establishes CASE with the DUT "
                     "and sends CommissioningComplete",
                  expectation="AddOrUpdateThreadNetwork returns NetworkingStatus kSuccess (0). If a "
                              "ConnectNetworkResponse arrives, its NetworkingStatus is kSuccess (0). The TH reaches the "
                              "DUT again over CASE, the DUT reports the correct Thread network as connected, and "
                              "CommissioningCompleteResponse has ErrorCode OK (0)")
        # Re-arming restarts the fail-safe timer, which has been running since step 0 and has
        # to last through another network change and the rediscovery that follows it.
        await self._arm_fail_safe(endpoint, breadcrumb=0)

        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cnet.Commands.AddOrUpdateThreadNetwork(operationalDataset=correct_thread_dataset, breadcrumb=8),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        await self._validate_network_config_response(response)

        logger.info(" --- Sending ConnectNetwork with correct dataset, Extended PAN ID: %s", correct_network_id.hex())
        response = await self._send_connect_network(endpoint, correct_network_id, breadcrumb=9,
                                                    interaction_timeout_ms=connect_timeout_ms)
        if response is not None:
            asserts.assert_equal(response.networkingStatus, cnet.Enums.NetworkCommissioningStatusEnum.kSuccess,
                                 f"Expected ConnectNetwork success, got {response.networkingStatus}")
        await self._wait_until_reachable(reachable_timeout)

        networks = await self._read_networks(endpoint)
        connected_networks = [network.networkID for network in networks if network.connected]
        logger.info(" --- Connected networks: %s", [network_id.hex() for network_id in connected_networks])
        asserts.assert_in(correct_network_id, connected_networks,
                          f"Expected DUT connected to Thread network with Extended PAN ID '{correct_network_id.hex()}'")

        # Commit the network configuration. ArmFailSafe(0) would expire the fail-safe and roll
        # the change back.
        response = await self.send_single_cmd(
            endpoint=endpoint,
            cmd=cgen.Commands.CommissioningComplete(),
            timedRequestTimeoutMs=TIMED_REQUEST_TIMEOUT_MS)
        asserts.assert_true(isinstance(response, cgen.Commands.CommissioningCompleteResponse),
                            "Expected CommissioningCompleteResponse")
        asserts.assert_equal(response.errorCode, cgen.Enums.CommissioningErrorEnum.kOk,
                             f"Expected errorCode OK (0), got {response.errorCode}")
        logger.info(" --- CommissioningComplete sent, network configuration committed")


if __name__ == "__main__":
    default_matter_test_main()
