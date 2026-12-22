#!/usr/bin/env python3
"""
Copyright (c) 2026 Project CHIP Authors

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
"""

import asyncio
import importlib.util
import os
import socket
import struct
import sys
import types
import unittest
from unittest import mock

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", "..", ".."))
CIRQUE_TEST_PATH = os.path.join(SCRIPT_DIR, "CaseServerBusyDelayTest.py")
CONTROLLER_SCRIPT_PATH = os.path.join(
    REPO_ROOT, "src", "controller", "python", "tests", "scripts", "case_busy_delay_test.py"
)

_SAMPLE_THREAD_IP = "fd01:2345:6789:abc:1111:2222:3333:4444"
_SAMPLE_VALID_SERVER_LOG = (
    "CHIP:IN: Already in the middle of CASE handshake, sending busy status report\n"
    "otbr-agent[40]: [I] MeshForwarder-: Received IPv6 UDP msg\n"
    "CHIP:EM: <<< [UDP:[fd01:2345:6789:abc:aaaa:bbbb:cccc:dddd]:41001] --- Type 0000:40 (SecureChannel:StatusReport)\n"
    "CHIP:IN: Already in the middle of CASE handshake, sending busy status report\n"
    "CHIP:EM: <<< [UDP:[fd01:2345:6789:abc:aaaa:bbbb:cccc:dddd]:55309] --- Type 0000:40 (SecureChannel:StatusReport)\n"
    "CHIP:EM: <<< [UDP:[fd01:2345:6789:abc:aaaa:bbbb:cccc:dddd]:55309] --- Type 0000:33 (SecureChannel:CASE_Sigma2Resume)\n"
    "CHIP:IN: CASE Session established to peer: <000000000001B669, 1>\n"
)


def _load_cirque_module():
    """Loads CaseServerBusyDelayTest without requiring the live Cirque runtime."""
    if SCRIPT_DIR not in sys.path:
        sys.path.insert(0, SCRIPT_DIR)

    stub_modules = {}
    if "helper.CHIPTestBase" not in sys.modules:
        helper_pkg = types.ModuleType("helper")
        helper_pkg.__path__ = [os.path.join(SCRIPT_DIR, "helper")]
        chip_test_base = types.ModuleType("helper.CHIPTestBase")

        class _FakeCHIPVirtualHome:
            def __init__(self, cirque_url, device_config):
                self.cirque_url = cirque_url
                self.device_config = device_config
                self.non_ap_devices = []

            def assertEqual(self, first, second, msg=None):
                if first != second:
                    raise AssertionError(msg or f"{first!r} != {second!r}")

            def assertTrue(self, expr, msg=None):
                if not expr:
                    raise AssertionError(msg or "Assertion failed")

            def sequenceMatch(self, string, patterns):
                pos = 0
                for pat in patterns:
                    idx = string.find(pat, pos)
                    if idx < 0:
                        return False
                    pos = idx + len(pat)
                return True

            def get_device_pretty_id(self, device_id):
                return device_id

        chip_test_base.CHIPVirtualHome = _FakeCHIPVirtualHome
        stub_modules.update({
            "helper": helper_pkg,
            "helper.CHIPTestBase": chip_test_base,
        })

    with mock.patch.dict(sys.modules, stub_modules):
        spec = importlib.util.spec_from_file_location("CaseServerBusyDelayTest", CIRQUE_TEST_PATH)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module


def _load_controller_script_module():
    """Loads case_busy_delay_test.py without requiring Matter Python wheels."""
    spec = importlib.util.spec_from_file_location("case_busy_delay_test", CONTROLLER_SCRIPT_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


class CaseServerBusyDelayCirqueTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cirque_mod = _load_cirque_module()

    def test_device_config_enables_virtual_thread_on_both_nodes(self):
        cfg = self.cirque_mod.DEVICE_CONFIG
        self.assertIn("device0", cfg)
        self.assertIn("device1", cfg)
        self.assertEqual(cfg["device0"]["type"], "MobileDevice")
        self.assertEqual(cfg["device1"]["type"], "CHIPEndDevice")
        for dev_key in ("device0", "device1"):
            self.assertIn("Thread", cfg[dev_key]["capability"])
            self.assertIn("Mount", cfg[dev_key]["capability"])
            self.assertTrue(cfg[dev_key]["rcp_mode"])
            self.assertEqual(cfg[dev_key]["docker_network"], "Ipv6")

    def test_setup_forms_virtual_thread_network(self):
        suite = self.cirque_mod.TestCaseServerBusyDelay(self.cirque_mod.DEVICE_CONFIG)
        calls = []
        suite.initialize_home = lambda: calls.append("initialize_home")
        suite.connect_to_thread_network = lambda: calls.append("connect_to_thread_network")

        suite.setup()
        self.assertEqual(calls, ["initialize_home", "connect_to_thread_network"])

    def test_run_case_server_busy_delay_test_happy_path(self):
        suite = self.cirque_mod.TestCaseServerBusyDelay(self.cirque_mod.DEVICE_CONFIG)
        suite.non_ap_devices = [
            {"id": "mobile-0", "type": "MobileDevice"},
            {"id": "server-1", "type": "CHIPEndDevice"},
        ]
        executed = []

        def _exec(device_id, cmd):
            executed.append((device_id, cmd))
            return {"return_code": "0", "output": ""}

        suite.execute_device_cmd = _exec
        suite.get_device_thread_ip = lambda dev_id: _SAMPLE_THREAD_IP
        suite.get_device_log = lambda dev_id: _SAMPLE_VALID_SERVER_LOG.encode("utf-8")

        suite.run_case_server_busy_delay_test()

        self.assertEqual(len(executed), 3)
        self.assertEqual(executed[0][0], "server-1")
        self.assertIn("chip-all-clusters-app", executed[0][1])
        self.assertEqual(executed[1][0], "mobile-0")
        self.assertEqual(executed[2][0], "mobile-0")
        self.assertIn("case_busy_delay_test.py", executed[2][1])
        self.assertIn(_SAMPLE_THREAD_IP, executed[2][1])
        self.assertIn("--max-recovery-seconds 12.0", executed[2][1])

    def test_verify_server_logs_rejects_fewer_than_two_busy_reports(self):
        single_busy_log = (
            "CHIP:IN: Already in the middle of CASE handshake, sending busy status report\n"
            "otbr-agent[40]: [I] MeshForwarder-: Received IPv6 UDP msg\n"
            "CHIP:EM: <<< [UDP:[fd01:2345:6789:abc::1]:41001] --- Type 0000:40 (SecureChannel:StatusReport)\n"
        )
        with self.assertRaisesRegex(AssertionError, "at least 2 BUSY"):
            self.cirque_mod.verify_server_case_busy_logs(single_busy_log, _SAMPLE_THREAD_IP)

    def test_verify_server_logs_rejects_phase2_eth0_leak(self):
        eth0_leak_log = (
            _SAMPLE_VALID_SERVER_LOG
            + "CHIP:EM: <<< [UDP:[fe80::1234%eth0]:55309] --- Type 0000:33 (SecureChannel:CASE_Sigma2Resume)\n"
        )
        with self.assertRaisesRegex(AssertionError, "leaked onto %eth0"):
            self.cirque_mod.verify_server_case_busy_logs(eth0_leak_log, _SAMPLE_THREAD_IP)

    def test_verify_server_logs_rejects_missing_mesh_forwarder(self):
        no_thread_log = _SAMPLE_VALID_SERVER_LOG.replace("MeshForwarder-", "EthOnly-")
        with self.assertRaisesRegex(AssertionError, "Missing Thread wpan0 CASE evidence"):
            self.cirque_mod.verify_server_case_busy_logs(no_thread_log, _SAMPLE_THREAD_IP)

    def test_run_fails_when_thread_ip_unresolved(self):
        suite = self.cirque_mod.TestCaseServerBusyDelay(self.cirque_mod.DEVICE_CONFIG)
        suite.non_ap_devices = [
            {"id": "mobile-0", "type": "MobileDevice"},
            {"id": "server-1", "type": "CHIPEndDevice"},
        ]
        suite.get_device_thread_ip = lambda dev_id: None

        with self.assertRaises(AssertionError):
            suite.run_case_server_busy_delay_test()


class CaseBusyDelayWireCodecTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mod = _load_controller_script_module()

    def test_destination_id_and_sigma1_tlv_encoding(self):
        root_pub = self.mod._P256_GENERATOR_UNCOMPRESSED
        compressed_fabric_id = self.mod.derive_compressed_fabric_id(root_pub, 1)
        self.assertEqual(len(compressed_fabric_id), 8)

        ipk = self.mod.derive_operational_ipk(self.mod.TEST_IPK_EPOCH_KEY, compressed_fabric_id)
        self.assertEqual(len(ipk), 16)

        initiator_random = bytes(range(32))
        dest_id = self.mod.compute_case_destination_id(ipk, initiator_random, root_pub, 1, 1)
        self.assertEqual(len(dest_id), 32)

        tlv = self.mod.encode_case_sigma1_tlv(initiator_random, 0x2101, dest_id, root_pub)
        self.assertEqual(tlv[0], 0x15)
        self.assertEqual(tlv[-1], 0x18)
        self.assertIn(initiator_random, tlv)
        self.assertIn(dest_id, tlv)
        self.assertIn(root_pub, tlv)

    def test_operational_mdns_response_encodes_thread_aaaa(self):
        cfid = bytes.fromhex("40df36d7d5192d00")
        pkt = self.mod.encode_operational_mdns_response(cfid, 1, _SAMPLE_THREAD_IP, port=5540)
        flags, qdcount, ancount = struct.unpack_from("!HHH", pkt, 2)
        self.assertEqual(flags, 0x8400)
        self.assertEqual(qdcount, 0)
        self.assertEqual(ancount, 3)
        self.assertIn(b"40DF36D7D5192D00-0000000000000001", pkt)
        self.assertIn(socket.inet_pton(socket.AF_INET6, _SAMPLE_THREAD_IP), pkt)

    def test_unsecured_message_roundtrip_with_and_without_ack(self):
        raw_no_ack = self.mod.encode_unsecured_message(
            message_counter=1000,
            exchange_flags=self.mod.EXCHANGE_FLAG_INITIATOR | self.mod.EXCHANGE_FLAG_RELIABILITY,
            opcode=self.mod.MSG_TYPE_CASE_SIGMA1,
            exchange_id=0x4101,
            payload=b"\x15\x18",
        )
        decoded = self.mod.decode_unsecured_message(raw_no_ack)
        self.assertEqual(decoded.message_counter, 1000)
        self.assertEqual(decoded.opcode, self.mod.MSG_TYPE_CASE_SIGMA1)
        self.assertEqual(decoded.exchange_id, 0x4101)
        self.assertIsNone(decoded.ack_counter)
        self.assertEqual(decoded.payload, b"\x15\x18")

        raw_with_ack = self.mod.encode_unsecured_message(
            message_counter=1001,
            exchange_flags=self.mod.EXCHANGE_FLAG_INITIATOR,
            opcode=self.mod.MSG_TYPE_STANDALONE_ACK,
            exchange_id=0x4101,
            ack_counter=777,
        )
        decoded_ack = self.mod.decode_unsecured_message(raw_with_ack)
        self.assertEqual(decoded_ack.ack_counter, 777)
        self.assertTrue(decoded_ack.exchange_flags & self.mod.EXCHANGE_FLAG_ACK)

    def test_validate_busy_status_report_accepts_bounded_wait_with_r_cleared(self):
        for wait_ms in (300, 1250, 2250):
            payload = self.mod.encode_status_report_payload(
                self.mod.GENERAL_STATUS_BUSY,
                self.mod.STATUS_PROTOCOL_ID_SECURE_CHANNEL,
                self.mod.PROTOCOL_CODE_BUSY,
                struct.pack("<H", wait_ms),
            )
            pkt = self.mod.encode_unsecured_message(
                message_counter=50,
                exchange_flags=0x00,
                opcode=self.mod.MSG_TYPE_STATUS_REPORT,
                exchange_id=0x4102,
                payload=payload,
            )
            msg = self.mod.decode_unsecured_message(pkt)
            self.assertEqual(self.mod.validate_busy_status_report(msg), wait_ms)

    def test_validate_busy_status_report_rejects_unpatched_master_38400ms_and_r_flag(self):
        payload_unpatched = self.mod.encode_status_report_payload(
            self.mod.GENERAL_STATUS_BUSY,
            self.mod.STATUS_PROTOCOL_ID_SECURE_CHANNEL,
            self.mod.PROTOCOL_CODE_BUSY,
            struct.pack("<H", 38400),
        )
        pkt_unpatched = self.mod.encode_unsecured_message(
            message_counter=51,
            exchange_flags=0x00,
            opcode=self.mod.MSG_TYPE_STATUS_REPORT,
            exchange_id=0x4102,
            payload=payload_unpatched,
        )
        with self.assertRaises(AssertionError):
            self.mod.validate_busy_status_report(self.mod.decode_unsecured_message(pkt_unpatched))

        payload_bounded = self.mod.encode_status_report_payload(
            self.mod.GENERAL_STATUS_BUSY,
            self.mod.STATUS_PROTOCOL_ID_SECURE_CHANNEL,
            self.mod.PROTOCOL_CODE_BUSY,
            struct.pack("<H", 1000),
        )
        pkt_r_set = self.mod.encode_unsecured_message(
            message_counter=52,
            exchange_flags=self.mod.EXCHANGE_FLAG_RELIABILITY,
            opcode=self.mod.MSG_TYPE_STATUS_REPORT,
            exchange_id=0x4102,
            payload=payload_bounded,
        )
        with self.assertRaises(AssertionError):
            self.mod.validate_busy_status_report(self.mod.decode_unsecured_message(pkt_r_set))

    def test_validate_recovery_elapsed_budget(self):
        self.mod.validate_recovery_elapsed_sec(4.2, 12.0)
        with self.assertRaises(AssertionError):
            self.mod.validate_recovery_elapsed_sec(38.4, 12.0)

    def test_contention_read_with_busy_gate_signals_event_and_retries(self):
        class _FakeChipError(Exception):
            def __init__(self, err):
                super().__init__(f"err=0x{err:x}")
                self.err = err

        async def _exercise():
            busy_seen = asyncio.Event()
            attempts = 0

            async def _fake_read():
                nonlocal attempts
                attempts += 1
                if attempts == 1:
                    raise _FakeChipError(self.mod.CHIP_ERROR_BUSY)
                return "TEST_VENDOR"

            with mock.patch.object(asyncio, "sleep", new=mock.AsyncMock()) as sleep_mock:
                result = await self.mod.run_contention_read_with_busy_gate(
                    _fake_read,
                    busy_error_type=_FakeChipError,
                    busy_error_code=self.mod.CHIP_ERROR_BUSY,
                    observed_wait_ms=1500,
                    busy_seen=busy_seen,
                )
            self.assertEqual(result, "TEST_VENDOR")
            self.assertTrue(busy_seen.is_set())
            self.assertEqual(attempts, 2)
            sleep_mock.assert_awaited_once_with(1.5)

        asyncio.run(_exercise())


if __name__ == "__main__":
    unittest.main()
