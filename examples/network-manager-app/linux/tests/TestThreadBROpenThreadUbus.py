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
#

# Tests the Thread Border Router Management cluster of the OpenWrt build of network-manager-app
# against a fake otbr ubus object. OPENWRT_ROOTFS is an unpacked OpenWrt rootfs with the
# matter-netman package installed. The run needs root, or user namespaces (see run-in-rootfs).
#
# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     environment: examples/network-manager-app/linux/tests/environment.py:UbusEnvironment ${OPENWRT_ROOTFS}
#     app: examples/network-manager-app/linux/tests/netman-openwrt-app
#     app-args: ${OPENWRT_ROOTFS} --discriminator 1234 --passcode 20202021
#     app-ready-pattern: "mDNS service published"
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network --discriminator 1234 --passcode 20202021
#       --endpoint 1
#       --string-arg rootfs:${OPENWRT_ROOTFS}
#     factory-reset: true
#     quiet: false
# === END CI TEST ARGUMENTS ===

import asyncio
import contextlib
import json
import logging
import queue
from pathlib import Path

from mobly import asserts

import matter.clusters as Clusters
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterBaseTest
from matter.testing.runner import default_matter_test_main
from matter.testing.tasks import Subprocess

LOGGER = logging.getLogger(__name__)

RUN_IN_ROOTFS = Path(__file__).resolve().parent / "run-in-rootfs"
EVENT_TIMEOUT_S = 10
PENDING_CHECK_S = 0.5  # How long a command that waits for otbr must stay pending

TBRM = Clusters.ThreadBorderRouterManagement
BORDER_AGENT_ID = bytes.fromhex("00112233445566778899aabbccddeeff")
# Active Timestamp TLV (type 0x0e) first, so that a dataset with another timestamp is easy to build.
DATASET_TAIL = bytes.fromhex(
    "000300000f35060004001fffe0020811111111222222220708fd1f0b5a8f3d0a1b051000112233445566778899aabbccddeeff"
    "030e4f70656e54687265616444656d6f010212340410445f2b5ca6f2a93a55ce570a70efeecb0c0402a0f7f8")


def dataset(active_timestamp: int) -> bytes:
    return bytes([0x0e, 0x08]) + active_timestamp.to_bytes(8, "big") + DATASET_TAIL


class OtbrFixture:
    """Runs fixtures/otbr.uc in the rootfs, a fake otbr ubus object controlled through JSON lines."""

    def __init__(self, rootfs: str):
        self.events: queue.Queue[dict] = queue.Queue()
        self.process = Subprocess(str(RUN_IN_ROOTFS), rootfs, "/usr/bin/ucode", "/fixtures/otbr.uc", output_cb=self._output)

    def _output(self, line: bytes, is_stderr: bool) -> bytes:
        if not is_stderr:
            with contextlib.suppress(json.JSONDecodeError):
                self.events.put(json.loads(line))
        return b"[OTBR] " + line

    async def wait_event(self, name: str) -> dict:
        while True:
            event = await asyncio.to_thread(self.events.get, timeout=EVENT_TIMEOUT_S)
            if event.get("event") == "error":
                asserts.fail(f"otbr fixture reported an error: {event}")
            if event.get("event") == name:
                return event

    async def start(self) -> None:
        self.process.start()
        try:
            await self.wait_event("ready")
        except BaseException:
            self.stop()
            raise

    async def command(self, **cmd) -> None:
        """Send one command and wait until the fixture has handled it."""
        self.process.send(json.dumps(cmd))
        await self.wait_event("done")

    def stop(self) -> None:
        self.process.terminate()


class TestThreadBROpenThreadUbus(MatterBaseTest):

    async def read_tbrm(self, attribute):
        return await self.read_single_attribute_check_success(cluster=TBRM, attribute=attribute)

    async def wait_for_tbrm(self, attribute, expected):
        """Wait until a read and the wildcard subscription both have the expected value: the app handles otbr
        notifications asynchronously, and reads fail until otbr has reported the attribute."""
        endpoint = self.get_endpoint()
        subscription = self.wildcard_subscription_handler
        for _ in range(EVENT_TIMEOUT_S * 10):
            result = await self.default_controller.ReadAttribute(self.dut_node_id, [(endpoint, attribute)])
            value = result[endpoint][TBRM][attribute]
            cached = subscription.get_latest_value(endpoint, TBRM.id, attribute.attribute_id) if subscription else expected
            if value == expected and cached == expected:
                return
            await asyncio.sleep(0.1)
        asserts.fail(f"{attribute.__name__} is {value!r}, subscription has {cached!r}, expected {expected!r}")

    @async_test_body
    async def test_thread_border_router_via_ubus(self):
        rootfs = self.user_params.get("rootfs")
        asserts.assert_true(rootfs, "Supply --string-arg rootfs:<OpenWrt rootfs>")
        otbr = OtbrFixture(rootfs)
        await otbr.start()
        try:
            await self.check_thread_border_router(otbr)
        finally:
            otbr.stop()

    async def check_thread_border_router(self, otbr: OtbrFixture):
        LOGGER.info("otbr reports a BorderAgentId and no active dataset")
        await otbr.command(set={"BorderAgentId": BORDER_AGENT_ID.hex()}, notify="state")
        await self.wait_for_tbrm(TBRM.Attributes.BorderAgentID, BORDER_AGENT_ID)
        asserts.assert_false(await self.read_tbrm(TBRM.Attributes.InterfaceEnabled), "InterfaceEnabled without a dataset")
        asserts.assert_is(await self.read_tbrm(TBRM.Attributes.ActiveDatasetTimestamp), Clusters.Types.NullValue)

        LOGGER.info("SetActiveDatasetRequest provisions otbr, and completes once otbr reports Attached")
        first = dataset(0x10000)
        response = await self.send_single_cmd(
            cmd=Clusters.GeneralCommissioning.Commands.ArmFailSafe(expiryLengthSeconds=60, breadcrumb=1), endpoint=0)
        asserts.assert_equal(response.errorCode, Clusters.GeneralCommissioning.Enums.CommissioningErrorEnum.kOk)
        request = asyncio.create_task(self.send_single_cmd(
            cmd=TBRM.Commands.SetActiveDatasetRequest(activeDataset=first, breadcrumb=2), timedRequestTimeoutMs=5000))
        provision = await otbr.wait_event("provision")
        asserts.assert_equal(bytes.fromhex(provision["args"]["dataset"]), first)
        done, _ = await asyncio.wait({request}, timeout=PENDING_CHECK_S)
        asserts.assert_false(done, "SetActiveDatasetRequest completed before otbr reported Attached")
        await otbr.command(set={"Attached": True}, notify="state")
        await request
        response = await self.send_single_cmd(cmd=Clusters.GeneralCommissioning.Commands.CommissioningComplete(), endpoint=0)
        asserts.assert_equal(response.errorCode, Clusters.GeneralCommissioning.Enums.CommissioningErrorEnum.kOk)

        asserts.assert_true(await self.read_tbrm(TBRM.Attributes.InterfaceEnabled), "InterfaceEnabled with a dataset")
        asserts.assert_equal(await self.read_tbrm(TBRM.Attributes.ActiveDatasetTimestamp), 0x10000)
        response = await self.send_single_cmd(cmd=TBRM.Commands.GetActiveDatasetRequest())
        asserts.assert_equal(response.dataset, first)

        LOGGER.info("A dataset change on the otbr side shows up in ActiveDatasetTimestamp")
        await otbr.command(set={"ActiveDataset": dataset(0x20000).hex()}, notify="state")
        await self.wait_for_tbrm(TBRM.Attributes.ActiveDatasetTimestamp, 0x20000)


if __name__ == "__main__":
    default_matter_test_main()
