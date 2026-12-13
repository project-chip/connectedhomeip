# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
"""Matter commissioning flow regression tests (AndroidBleThreadMobileDevice).

Fixtures are short verbatim excerpts of one AndroidBleThreadMobileDeviceTest
CI run: UDP payload prefixes of the Sigma1/2/3 frames in wifi_medium.pcap
(Android 10.0.1.21 <-> border router proxy 10.0.1.20), CHIPEndDevice log
lines and Android logcat lines.
"""

import json
import os
import re
import shutil
import struct
import sys
import tempfile
import unittest
from unittest import mock

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
CIRQUE_ROOT = os.path.abspath(
    os.path.join(
        SCRIPT_DIR, '..', '..', '..', '..', 'third_party', 'cirque', 'repo'
    )
)
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)
# Insert CIRQUE_ROOT after any explicit PYTHONPATH entries so an explicit
# override (e.g. a newer Cirque checkout) wins, while the bundled submodule
# still takes precedence over an older cirque package in site-packages.
if CIRQUE_ROOT not in sys.path:
    env_paths = {
        os.path.abspath(p)
        for p in os.environ.get('PYTHONPATH', '').split(os.pathsep)
        if p
    }
    insert_at = 0
    for idx, entry in enumerate(sys.path):
        if entry and os.path.abspath(entry) in env_paths:
            insert_at = idx + 1
    sys.path.insert(insert_at, CIRQUE_ROOT)

from cirque.capabilities.pcapcapability import DLT_EN10MB, PcapWriter  # noqa: E402 isort:skip
from cirque.pcap import flow_visualizer as fv  # noqa: E402 isort:skip
import matter_flow_plugin  # noqa: E402 isort:skip

SIGMA1 = bytes.fromhex('040000000662620e6f2c963497cf112205304015')
SIGMA2 = bytes.fromhex('01000000772ebd0a6f2c963497cf112206314015')
SIGMA3 = bytes.fromhex('040000000862620e6f2c963497cf112207324015')

DEVICE_LOG = 'CHIPEndDevice-1791928996-12fa6692.log'
DEVICE_DIAG_LOG = 'CHIPEndDevice-1791928996-12fa6692-thread-diag.log'
LOGCAT_LOG = 'android_emulator-1791928996-e3795874-logcat.log'
DEVICE_LINES = [
    '[1791928973.761] [164:164] [DMG] Received command for Endpoint=0 '
    'Cluster=0x0000_0030 Command=0x0000_0000',
    '[1791928975.270] [164:164] [EM] >>> [E:5440r S:0 M:241328646] (U) Msg'
    ' RX from 0:2211CF9734962C6F [0000] to 0000000000000000 --- Type'
    ' 0000:30 (SecureChannel:CASE_Sigma1) (B:203)',
    '[1791928975.282] [164:164] [EM] <<< [E:5440r S:0 M:180170359 '
    '(Ack:241328646)] (U) Msg TX from 0000000000000000 to '
    '0:2211CF9734962C6F [0000] [UDP:[fd11:33::1]:5542] --- Type 0000:31 '
    '(SecureChannel:CASE_Sigma2) (B:524)',
    '[1791928975.339] [164:164] [EM] >>> [E:5440r S:0 M:241328648 '
    '(Ack:180170359)] (U) Msg RX from 0:2211CF9734962C6F [0000] to '
    '0000000000000000 --- Type 0000:32 (SecureChannel:CASE_Sigma3) (B:364)',
]
LOGCAT_LINES = [
    "10-13 22:02:53.706  4732  4895 I CTL     : Performing next"
    " commissioning step 'SendNOC'",
    '10-13 22:02:55.071  4732  4732 I EM      : <<< [E:5440i S:0 '
    'M:241328646] (U) Msg TX from 2211CF9734962C6F to 0:0000000000000000 '
    '[0000] [UDP:10.0.1.20:5540] --- Type 0000:30 '
    '(SecureChannel:CASE_Sigma1) (B:203)',
]


def _eth_ipv4_udp(src, sport, dst, dport, payload, src_mac):
    udp = struct.pack('>HHHH', sport, dport, 8 + len(payload), 0) + payload
    ip = struct.pack(
        '>BBHHHBBH4s4s',
        0x45,
        0,
        20 + len(udp),
        0,
        0,
        64,
        17,
        0,
        bytes(map(int, src.split('.'))),
        bytes(map(int, dst.split('.'))),
    )
    return bytes.fromhex('020000000101') + src_mac + b'\x08\x00' + ip + udp


def _write(path, lines):
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')


class MatterHeaderTest(unittest.TestCase):

    def test_unsecured_session_headers_decode(self):
        # Session 0 frames keep the exchange header in cleartext.
        for buf, opcode, counter in (
            (SIGMA1, 0x30, 241328646),
            (SIGMA2, 0x31, 180170359),
            (SIGMA3, 0x32, 241328648),
        ):
            msg = matter_flow_plugin.decode_matter_message(buf + bytes(8))
            self.assertEqual(msg['session_id'], 0)
            self.assertEqual(msg['message_counter'], counter)
            self.assertEqual((msg['protocol_id'], msg['opcode']), (0, opcode))
            self.assertEqual(msg['exchange_id'], 5440)
        sigma2 = matter_flow_plugin.decode_matter_message(SIGMA2 + bytes(8))
        self.assertEqual(sigma2['dst_node_id'], '2211CF9734962C6F')

    def test_secured_and_invalid_payloads(self):
        secured = struct.pack('<BHBI', 0x00, 0xEC5C, 0x00, 77) + bytes(16)
        msg = matter_flow_plugin.decode_matter_message(secured)
        self.assertEqual((msg['session_id'], msg['message_counter']), (60508, 77))
        self.assertNotIn('opcode', msg)
        self.assertIsNone(matter_flow_plugin.decode_matter_message(b'\x40' * 12))
        self.assertIsNone(matter_flow_plugin.decode_matter_message(b'\x04'))

    def test_pcap_udp_5540_is_named_from_the_header(self):
        raw = _eth_ipv4_udp(
            '10.0.1.21', 45633, '10.0.1.20', 5540, SIGMA1 + bytes(183),
            bytes.fromhex('0215b2000000'),
        )
        ev = fv.dissect_wifi_packet(1791928975.262721, raw, 'wifi_medium.pcap', 196)
        ev = matter_flow_plugin.matter_packet_dissector(ev)
        self.assertEqual(ev.layer, 'MATTER')
        self.assertEqual(ev.title, 'Matter SecureChannel:CASE_Sigma1')
        self.assertEqual(ev.stage, 'CASE_CONNECT')
        key = fv.matter_message_key(241328646, 5440, 0, 0x30)
        self.assertEqual(ev.details['matter_msg_key'], key)
        self.assertEqual(ev.details['dedup_key'], 'MATTER:' + key)

    def test_thread_hop_keeps_the_thread_layer(self):
        ev = fv.FlowEvent(
            event_id='t',
            timestamp=1.0,
            layer='THREAD',
            sublayer='UDP',
            stage='NETWORK_CONFIG',
            src='fd11:33::1',
            dst='fd11:33::2',
            title='Thread UDP :5542->:5540',
            summary='',
            details={
                'pcap_file': 'thread_0.pcap',
                'src_port': 5542,
                'dst_port': 5540,
                'udp_payload_hex': (SIGMA1 + bytes(8)).hex(),
            },
        )
        ev = matter_flow_plugin.matter_packet_dissector(ev)
        self.assertEqual(ev.layer, 'THREAD')
        self.assertEqual(ev.title, 'Matter SecureChannel:CASE_Sigma1 (Thread)')
        self.assertEqual(ev.details['evidence'], 'wire')

    def test_hci_captures_are_host_hci_and_medium_captures_are_wire(self):
        for pcap_file, tier in (
            ('bt_hci_hci0.pcap', 'host_hci'),
            ('bt_hci_android_hci0.pcap', 'host_hci'),
            ('/tmp/logs/bt_hci_hci1.pcap', 'host_hci'),
            ('bt_medium.pcap', 'wire'),
            ('wifi_medium.pcap', 'wire'),
            ('thread_0.pcap', 'wire'),
        ):
            ev = fv.FlowEvent(
                event_id='b',
                timestamp=1.0,
                layer='BLE',
                sublayer='ATT',
                stage='GATT_CONNECT',
                src='a',
                dst='b',
                title='ATT Write',
                summary='',
                details={
                    'pcap_file': pcap_file,
                    'att_opcode': '0x12',
                    'att_value_hex': '656c04',
                },
            )
            ev = matter_flow_plugin.matter_packet_dissector(ev)
            self.assertEqual(ev.details['evidence'], tier, pcap_file)
            self.assertEqual(ev.title, 'Matter BTP v4 Handshake')
            self.assertIsNone(ev.replay_mcp_call)

    def test_btp_handshake_unpacks_4bit_nibble_versions(self):
        ev = fv.FlowEvent(
            event_id='btp_nibble',
            timestamp=1.0,
            layer='BLE',
            sublayer='ATT',
            stage='GATT_CONNECT',
            src='a',
            dst='b',
            title='ATT Write',
            summary='',
            details={
                'pcap_file': 'bt_medium.pcap',
                'att_opcode': '0x12',
                'att_value_hex': '656c34000000f40006',
            },
        )
        ev = matter_flow_plugin.matter_packet_dissector(ev)
        self.assertEqual(ev.layer, 'MATTER')
        self.assertEqual(ev.title, 'Matter BTP v4/v3 Handshake')
        self.assertIn('Matter BTP v4/v3', ev.encapsulation)

    def test_btp_handshake_response_on_indication_and_non_btp_ignored(self):
        # ATT Indication (0x1d) with BTP handshake magic -> BTP Handshake Response
        rsp = fv.FlowEvent(
            event_id='btp_rsp',
            timestamp=1.0,
            layer='BLE',
            sublayer='ATT',
            stage='GATT_CONNECT',
            src='b',
            dst='a',
            title='ATT Indication',
            summary='',
            details={
                'pcap_file': 'bt_medium.pcap',
                'att_opcode': '0x1d',
                'att_value_hex': '656c04f40006',
            },
        )
        rsp = matter_flow_plugin.matter_packet_dissector(rsp)
        self.assertEqual(rsp.layer, 'MATTER')
        self.assertEqual(rsp.sublayer, 'BTP')
        self.assertEqual(rsp.title, 'Matter BTP v4 Handshake Response')

        # The same response on an ATT Notification (0x1b) is classified too.
        notify_rsp = fv.FlowEvent(
            event_id='btp_rsp_notify',
            timestamp=1.0,
            layer='BLE',
            sublayer='ATT',
            stage='GATT_CONNECT',
            src='b',
            dst='a',
            title='ATT Notification',
            summary='',
            details={
                'pcap_file': 'bt_medium.pcap',
                'att_opcode': '0x1b',
                'att_value_hex': '656c04f40006',
            },
        )
        notify_rsp = matter_flow_plugin.matter_packet_dissector(notify_rsp)
        self.assertEqual(notify_rsp.title, 'Matter BTP v4 Handshake Response')

        # A write starting with the reversed bytes 6c 65 is not a BTP handshake.
        reversed_magic = fv.FlowEvent(
            event_id='reversed_magic',
            timestamp=1.0,
            layer='BLE',
            sublayer='ATT',
            stage='GATT_CONNECT',
            src='a',
            dst='b',
            title='ATT Write',
            summary='',
            details={
                'pcap_file': 'bt_medium.pcap',
                'att_opcode': '0x12',
                'att_value_hex': '6c6504000000',
            },
        )
        reversed_magic = matter_flow_plugin.matter_packet_dissector(reversed_magic)
        self.assertEqual(reversed_magic.layer, 'BLE')
        self.assertEqual(reversed_magic.title, 'ATT Write')
        # Arbitrary non-BTP ATT Notification (0x1b) / Indication (0x1d) must not be tagged
        for opcode in ('0x1b', '0x1d'):
            non_btp = fv.FlowEvent(
                event_id=f'non_btp_{opcode}',
                timestamp=1.0,
                layer='BLE',
                sublayer='ATT',
                stage='GATT_CONNECT',
                src='b',
                dst='a',
                title='ATT Notify',
                summary='',
                details={
                    'pcap_file': 'bt_medium.pcap',
                    'att_opcode': opcode,
                    'att_value_hex': '01020304',
                },
            )
            non_btp = matter_flow_plugin.matter_packet_dissector(non_btp)
            self.assertNotIn('Matter BTP Indication', non_btp.encapsulation)
            self.assertEqual(non_btp.layer, 'BLE')

    def test_decode_matter_message_extension_bounds_and_vendor_id(self):
        # Encrypted frame with Message Extension length exceeding payload -> truncated
        enc_bad_ext = struct.pack('<BHBIH', 0x00, 0x1234, 0x20, 42, 100) + b'\x00\x00'
        msg = matter_flow_plugin.decode_matter_message(enc_bad_ext)
        self.assertTrue(msg.get('truncated'))

        # Unsecured frame with Vendor ID present (ex_flags=0x10), vendor_id=0x1234, protocol_id=0x0000
        vendor_payload = (
            struct.pack('<BHBI', 0x00, 0, 0x00, 99)
            + struct.pack('<BBHHH', 0x10, 0x30, 7, 0x1234, 0x0000)
        )
        vmsg = matter_flow_plugin.decode_matter_message(vendor_payload)
        self.assertEqual(vmsg['vendor_id'], 0x1234)
        self.assertEqual(vmsg['protocol_id'], 0x0000)
        ev = fv.FlowEvent(
            event_id='vendor_udp',
            timestamp=1.0,
            layer='WIFI',
            sublayer='UDP',
            stage='NETWORK_CONFIG',
            src='10.0.1.21',
            dst='10.0.1.20',
            title='UDP',
            summary='',
            details={
                'pcap_file': 'wifi_medium.pcap',
                'src_port': 45633,
                'dst_port': 5540,
                'udp_payload_hex': vendor_payload.hex(),
            },
        )
        ev = matter_flow_plugin.matter_packet_dissector(ev)
        self.assertNotIn('SecureChannel', ev.title)
        self.assertIn('Vendor 0x1234', ev.title)

    def test_unsecured_ack_status_report_and_encrypted_udp_classification(self):
        # Unsecured StandaloneAck (0x10) and StatusReport (0x40) must NOT be staged as CASE_CONNECT
        for opcode, expected_title in ((0x10, 'StandaloneAck'), (0x40, 'StatusReport')):
            payload = (
                struct.pack('<BHBI', 0x00, 0, 0x00, 123)
                + struct.pack('<BBHH', 0x00, opcode, 55, 0x0000)
            )
            ev = fv.FlowEvent(
                event_id=f'unsec_{opcode}',
                timestamp=1.0,
                layer='WIFI',
                sublayer='UDP',
                stage='PASE_HANDSHAKE',
                src='10.0.1.21',
                dst='10.0.1.20',
                title='UDP',
                summary='',
                details={
                    'pcap_file': 'wifi_medium.pcap',
                    'src_port': 45633,
                    'dst_port': 5540,
                    'udp_payload_hex': payload.hex(),
                },
            )
            ev = matter_flow_plugin.matter_packet_dissector(ev)
            self.assertIn(expected_title, ev.title)
            self.assertNotEqual(ev.stage, 'CASE_CONNECT')

        # Encrypted (undecrypted) Matter Secure frame must NOT emit layer='MATTER' + evidence='wire'
        secured = struct.pack('<BHBI', 0x00, 0xEC5C, 0x00, 77) + bytes(16)
        enc_ev = fv.FlowEvent(
            event_id='enc_udp',
            timestamp=1.0,
            layer='WIFI',
            sublayer='UDP',
            stage='CLUSTER_CONTROL',
            src='10.0.1.21',
            dst='10.0.1.20',
            title='UDP',
            summary='',
            details={
                'pcap_file': 'wifi_medium.pcap',
                'src_port': 45633,
                'dst_port': 5540,
                'udp_payload_hex': secured.hex(),
            },
        )
        enc_ev = matter_flow_plugin.matter_packet_dissector(enc_ev)
        self.assertNotEqual(enc_ev.layer, 'MATTER')
        self.assertEqual(enc_ev.sublayer, 'Secure')
        self.assertEqual(enc_ev.title, 'Matter Secure S:60508 M:77')

    def test_matter_stage_dissector_preserves_matter_layer_over_mdns(self):
        ev = fv.FlowEvent(
            event_id='case_mdns',
            timestamp=1.0,
            layer='GENERAL',
            sublayer='GENERAL',
            stage='GENERAL',
            src='Controller',
            dst='Device',
            title='CASE Sigma1 after mDNS resolution',
            summary='',
            details={},
        )
        ev = matter_flow_plugin.matter_stage_dissector(ev)
        self.assertEqual(ev.layer, 'MATTER')
        self.assertEqual(ev.stage, 'CASE_CONNECT')

    def test_matter_stage_dissector_preserves_btp_handshake_response(self):
        ev = fv.FlowEvent(
            event_id='btp_rsp_recorded',
            timestamp=1.0,
            layer='BLE',
            sublayer='BTP',
            stage='GENERAL',
            src='Device',
            dst='Controller',
            title='BTP Handshake Response',
            summary='',
            details={
                'att_opcode': '0x1d',
                'att_value_hex': '656c04f40006',
            },
        )
        ev = matter_flow_plugin.matter_stage_dissector(ev)
        self.assertEqual(ev.layer, 'MATTER')
        self.assertEqual(ev.stage, 'GATT_CONNECT')
        self.assertEqual(ev.title, 'Matter BTP v4 Handshake Response')
        self.assertIn('Matter BTP v4', ev.encapsulation)

    def test_matter_stage_dissector_preserves_non_handshake_btp_title(self):
        for event_id, details in (
            ('btp_data_ind', {'att_opcode': '0x1d', 'att_value_hex': '05010203'}),
            ('btp_data_empty', {}),
            ('btp_data_bad_ver', {'version': 'invalid'}),
        ):
            ev = fv.FlowEvent(
                event_id=event_id,
                timestamp=1.0,
                layer='BLE',
                sublayer='BTP',
                stage='GENERAL',
                src='Device',
                dst='Controller',
                title='BTP v4 Data Indication',
                summary='',
                details=details,
            )
            res = matter_flow_plugin.matter_stage_dissector(ev)
            self.assertEqual(res.layer, 'MATTER', event_id)
            self.assertEqual(res.stage, 'GATT_CONNECT', event_id)
            self.assertEqual(res.title, 'BTP v4 Data Indication', event_id)
            self.assertIn('Matter BTP v4', res.encapsulation, event_id)

        for event_id, title, details, expected_title in (
            ('btp_magic', 'BTP frame', {'att_value_hex': '656c04000000'}, 'Matter BTP v4 Handshake'),
            ('btp_explicit_ver', 'BTP frame', {'btp_version': 4}, 'Matter BTP v4 Handshake'),
            ('btp_title_kw', 'BTP v4 Handshake', {}, 'Matter BTP v4 Handshake'),
        ):
            ev = fv.FlowEvent(
                event_id=event_id,
                timestamp=1.0,
                layer='BLE',
                sublayer='BTP',
                stage='GENERAL',
                src='Controller',
                dst='Device',
                title=title,
                summary='',
                details=details,
            )
            res = matter_flow_plugin.matter_stage_dissector(ev)
            self.assertEqual(res.title, expected_title, event_id)

    def test_matter_stage_dissector_preserves_commissioning_stage_on_btp(self):
        for title, expected_stage in (
            ('PASE Pake1 over BTP', 'PASE_HANDSHAKE'),
            ('ArmFailSafe over BTP', 'FAILSAFE_ARMED'),
            ('AddOrUpdateThreadNetwork', 'THREAD_PROVISIONED'),
            ('CASE Sigma1', 'CASE_CONNECT'),
        ):
            ev = fv.FlowEvent(
                event_id=f'btp_{expected_stage}',
                timestamp=1.0,
                layer='BLE',
                sublayer='BTP',
                stage='GENERAL',
                src='Controller',
                dst='Device',
                title=title,
                summary='',
                details={},
            )
            res = matter_flow_plugin.matter_stage_dissector(ev)
            self.assertEqual(res.layer, 'MATTER', title)
            self.assertEqual(res.stage, expected_stage, title)
            self.assertEqual(res.title, title)

        # Generic BTP events mentioning Thread still map to MATTER/GATT_CONNECT before Thread MLE.
        btp_thread = fv.FlowEvent(
            event_id='btp_generic_thread',
            timestamp=1.0,
            layer='BLE',
            sublayer='BTP',
            stage='GENERAL',
            src='Controller',
            dst='Device',
            title='Thread commissioning BTP packet',
            summary='',
            details={},
        )
        res = matter_flow_plugin.matter_stage_dissector(btp_thread)
        self.assertEqual(res.layer, 'MATTER')
        self.assertEqual(res.stage, 'GATT_CONNECT')

    def test_btp_request_versions_stops_at_first_zero_nibble(self):
        self.assertEqual(
            matter_flow_plugin._btp_request_versions(bytes.fromhex('656c04560000')),
            [4],
        )
        self.assertEqual(
            matter_flow_plugin._btp_request_versions(bytes.fromhex('656c40560000')),
            [],
        )
        self.assertEqual(
            matter_flow_plugin._btp_request_versions(bytes.fromhex('656c34027800')),
            [4, 3, 2],
        )

    def test_matter_packet_dissector_normalizes_uppercase_att_opcode(self):
        req = fv.FlowEvent(
            event_id='btp_req_upper',
            timestamp=1.0,
            layer='BLE',
            sublayer='ATT',
            stage='GATT_CONNECT',
            src='a',
            dst='b',
            title='ATT Write',
            summary='',
            details={
                'pcap_file': 'bt_medium.pcap',
                'att_opcode': '0X12',
                'att_value_hex': '656c04000000',
            },
        )
        req = matter_flow_plugin.matter_packet_dissector(req)
        self.assertEqual(req.title, 'Matter BTP v4 Handshake')

        rsp = fv.FlowEvent(
            event_id='btp_rsp_upper',
            timestamp=1.0,
            layer='BLE',
            sublayer='ATT',
            stage='GATT_CONNECT',
            src='b',
            dst='a',
            title='ATT Indication',
            summary='',
            details={
                'pcap_file': 'bt_medium.pcap',
                'att_opcode': '0x1D',
                'att_value_hex': '656c04f40006',
            },
        )
        rsp = matter_flow_plugin.matter_packet_dissector(rsp)
        self.assertEqual(rsp.title, 'Matter BTP v4 Handshake Response')

    def test_truncated_non_unicast_session_zero_stays_secure(self):
        # Group session type (sec_flags & 0x03 == 1) with session_id == 0 truncated in extension or header.
        group_cases = (
            ('group_ext', struct.pack('<BHBIH', 0x00, 0, 0x21, 11, 50) + b'\x00'),
            ('group_src', struct.pack('<BHBI', 0x04, 0, 0x01, 12) + b'\x01\x02'),
        )
        for event_id, payload in group_cases:
            msg = matter_flow_plugin.decode_matter_message(payload)
            self.assertTrue(msg.get('truncated'), event_id)
            self.assertEqual(msg.get('session_type'), 1, event_id)
            ev = fv.FlowEvent(
                event_id=event_id,
                timestamp=1.0,
                layer='WIFI',
                sublayer='UDP',
                stage='NETWORK_CONFIG',
                src='10.0.1.21',
                dst='10.0.1.20',
                title='UDP',
                summary='',
                details={
                    'pcap_file': 'wifi_medium.pcap',
                    'src_port': 45633,
                    'dst_port': 5540,
                    'udp_payload_hex': payload.hex(),
                },
            )
            ev = matter_flow_plugin.matter_packet_dissector(ev)
            self.assertEqual(ev.sublayer, 'Secure', event_id)
            self.assertTrue(ev.title.startswith('Matter Secure S:0 '), ev.title)

        # Unicast session type (sec_flags & 0x03 == 0) with session_id == 0 truncated before exchange header.
        unicast_trunc = struct.pack('<BHBI', 0x00, 0, 0x00, 13)
        umsg = matter_flow_plugin.decode_matter_message(unicast_trunc)
        self.assertTrue(umsg.get('truncated'))
        self.assertEqual(umsg.get('session_type'), 0)
        uev = fv.FlowEvent(
            event_id='unicast_trunc',
            timestamp=1.0,
            layer='WIFI',
            sublayer='UDP',
            stage='NETWORK_CONFIG',
            src='10.0.1.21',
            dst='10.0.1.20',
            title='UDP',
            summary='',
            details={
                'pcap_file': 'wifi_medium.pcap',
                'src_port': 45633,
                'dst_port': 5540,
                'udp_payload_hex': unicast_trunc.hex(),
            },
        )
        uev = matter_flow_plugin.matter_packet_dissector(uev)
        self.assertEqual(uev.sublayer, 'Unsecured')
        self.assertEqual(uev.title, 'Matter Unsecured (truncated) M:13')

    def test_matter_packet_dissector_ble_adv_case_insensitive_and_idempotent(self):
        for event_id, uuids in (
            ('adv_upper_hex', ['0xFFF6']),
            ('adv_upper_bare', ['FFF6']),
        ):
            adv = fv.FlowEvent(
                event_id=event_id,
                timestamp=1.0,
                layer='BT',
                sublayer='LL',
                stage='ADV_DISCOVERY',
                src='Advertiser',
                dst='Scanner/Broadcast',
                title='LE ADV_IND',
                summary='',
                channel='37',
                details={
                    'pcap_file': 'bt_medium.pcap',
                    'pdu_type': 'ADV_IND',
                    'ad_service_uuids': uuids,
                },
            )
            adv = matter_flow_plugin.matter_packet_dissector(adv)
            adv = matter_flow_plugin.matter_packet_dissector(adv)
            self.assertEqual(adv.layer, 'MATTER', event_id)
            self.assertEqual(adv.title, 'Matter BLE Adv (0xFFF6)', event_id)
            self.assertEqual(adv.encapsulation.count('Matter Service 0xFFF6'), 1, event_id)

        # Repeated dissector passes on BTP handshake req/rsp and indication stay idempotent.
        btp_cases = (
            (
                'btp_req_idem',
                {'pcap_file': 'bt_medium.pcap', 'att_opcode': '0x12', 'att_value_hex': '656c04000000'},
                'Matter BTP v4',
            ),
            (
                'btp_rsp_idem',
                {'pcap_file': 'bt_medium.pcap', 'att_opcode': '0x1d', 'att_value_hex': '656c04f40006'},
                'Matter BTP v4',
            ),
            (
                'btp_ind_idem',
                {
                    'pcap_file': 'bt_medium.pcap',
                    'att_opcode': '0x1d',
                    'att_value_hex': '05010203',
                    'service_uuid': 'FFF6',
                },
                'Matter BTP Indication',
            ),
        )
        for event_id, details, expected_encap in btp_cases:
            ev = fv.FlowEvent(
                event_id=event_id,
                timestamp=1.0,
                layer='BLE',
                sublayer='ATT',
                stage='GATT_CONNECT',
                src='a',
                dst='b',
                title='ATT',
                summary='',
                details=details,
            )
            ev = matter_flow_plugin.matter_packet_dissector(ev)
            ev = matter_flow_plugin.matter_packet_dissector(ev)
            self.assertEqual(ev.encapsulation.count(expected_encap), 1, event_id)

    def test_matter_stage_dissector_is_idempotent(self):
        cases = (
            ('BT', 'BLE Adv 0xFFF6', 'ADV_DISCOVERY', 'Matter Service 0xFFF6'),
            ('GENERAL', 'PASE Pake1', 'PASE_HANDSHAKE', 'PASE SPAKE2+'),
            ('GENERAL', 'ArmFailSafe', 'FAILSAFE_ARMED', 'GeneralCommissioning'),
            ('GENERAL', 'AddOrUpdateThreadNetwork', 'THREAD_PROVISIONED', 'ThreadNetworkSetup'),
            ('GENERAL', 'AddOrUpdateWiFiNetwork', 'WIFI_PROVISIONED', 'WiFiNetworkSetup'),
            ('GENERAL', 'AddNOC', 'OPERATIONAL_CERT_ISSUED', 'OperationalCredentials'),
            ('GENERAL', 'CASE Sigma1', 'CASE_CONNECT', 'CASE Sigma1-3'),
            ('GENERAL', 'OnOff Toggle', 'CLUSTER_CONTROL', 'Cluster 0x0006'),
        )
        for layer, title, expected_stage, expected_encap in cases:
            ev = fv.FlowEvent(
                event_id=f'stage_idem_{expected_stage}',
                timestamp=1.0,
                layer=layer,
                sublayer='GENERAL',
                stage='GENERAL',
                src='Controller',
                dst='Device',
                title=title,
                summary='',
                details={},
            )
            ev = matter_flow_plugin.matter_stage_dissector(ev)
            ev = matter_flow_plugin.matter_stage_dissector(ev)
            self.assertEqual(ev.layer, 'MATTER', title)
            self.assertEqual(ev.stage, expected_stage, title)
            self.assertEqual(ev.encapsulation.count(expected_encap), 1, title)

        # Pre-existing encapsulation label is not duplicated on the first pass either.
        adv = fv.FlowEvent(
            event_id='stage_adv_prepop',
            timestamp=1.0,
            layer='BT',
            sublayer='LL',
            stage='GENERAL',
            src='Device',
            dst='Controller',
            title='BLE Adv 0xFFF6',
            summary='',
            details={},
            encapsulation=['Matter Service 0xFFF6'],
        )
        adv = matter_flow_plugin.matter_stage_dissector(adv)
        self.assertEqual(adv.encapsulation.count('Matter Service 0xFFF6'), 1)


class MatterLogTest(unittest.TestCase):

    def setUp(self):
        self.temp_dir = tempfile.mkdtemp(prefix='matter_flow_commissioning_')

    def tearDown(self):
        shutil.rmtree(self.temp_dir, ignore_errors=True)

    def test_commissioning_commands_get_matter_stages(self):
        _write(os.path.join(self.temp_dir, DEVICE_LOG), DEVICE_LINES[:1])
        _write(os.path.join(self.temp_dir, LOGCAT_LOG), LOGCAT_LINES[:1])
        events = matter_flow_plugin.parse_log_directory(self.temp_dir)
        self.assertEqual(
            [(ev.layer, ev.stage, ev.title) for ev in events],
            [
                (
                    'MATTER',
                    'FAILSAFE_ARMED',
                    'GeneralCommissioning:ArmFailSafe (RX)',
                ),
                (
                    'MATTER',
                    'OPERATIONAL_CERT_ISSUED',
                    'OperationalCredentials:AddNOC (TX)',
                ),
            ],
        )

    def test_connect_network_stage_follows_the_added_network(self):
        def network_cmd(ts, cmd):
            return (f'[{ts}] [164:164] [DMG] Received command for Endpoint=0 '
                    f'Cluster=0x0000_0031 Command={cmd}')

        wifi_log = 'CHIPEndDevice-1791928996-aaaaaaaa.log'
        thread_log = 'CHIPEndDevice-1791928996-bbbbbbbb.log'
        # AddOrUpdateWiFiNetwork (0x02) / AddOrUpdateThreadNetwork (0x03), then
        # ConnectNetwork (0x06), which carries no network type of its own.
        _write(os.path.join(self.temp_dir, wifi_log), [
            network_cmd('1791928973.100', '0x0000_0002'),
            network_cmd('1791928973.200', '0x0000_0006'),
        ])
        _write(os.path.join(self.temp_dir, thread_log), [
            network_cmd('1791928974.100', '0x0000_0003'),
            network_cmd('1791928974.200', '0x0000_0006'),
        ])
        events = fv.merge_and_sort_flow_events(
            matter_flow_plugin.parse_log_directory(self.temp_dir),
            [],
            dissectors=matter_flow_plugin.FLOW_DISSECTORS,
        )
        stages = {(ev.details.get('log_file'), ev.details.get('matter_command')): ev.stage
                  for ev in events}
        by_log = {}
        for (log_file, command), stage in stages.items():
            by_log.setdefault(os.path.basename(str(log_file)), {})[command] = stage
        self.assertEqual(by_log[wifi_log]['ConnectNetwork'], 'WIFI_PROVISIONED')
        self.assertEqual(by_log[thread_log]['ConnectNetwork'], 'THREAD_PROVISIONED')

    def test_thread_diag_copy_and_full_logcat_are_not_duplicated(self):
        _write(os.path.join(self.temp_dir, DEVICE_LOG), DEVICE_LINES)
        _write(
            os.path.join(self.temp_dir, DEVICE_DIAG_LOG),
            ['=== cat /tmp/chip-all-clusters.log ==='] + DEVICE_LINES,
        )
        _write(os.path.join(self.temp_dir, LOGCAT_LOG), LOGCAT_LINES)
        full_logcat = LOGCAT_LOG.replace('logcat', 'logcat-full')
        _write(os.path.join(self.temp_dir, full_logcat), LOGCAT_LINES)
        events = matter_flow_plugin.parse_log_directory(self.temp_dir)
        self.assertEqual(len(events), len(DEVICE_LINES) + len(LOGCAT_LINES))
        self.assertEqual(
            {ev.details['log_file'] for ev in events}, {DEVICE_LOG, LOGCAT_LOG}
        )

    def test_thread_diag_preserves_same_timestamp_events_from_itself(self):
        # Two legitimate same-timestamp events in *-thread-diag.log that are
        # absent from the base node log must both be preserved.
        same_ts_line = (
            '[1791928980.500] [164:164] [DMG] Received command for Endpoint=0 '
            'Cluster=0x0000_0030 Command=0x0000_0000'
        )
        _write(os.path.join(self.temp_dir, DEVICE_LOG), DEVICE_LINES[:1])
        _write(
            os.path.join(self.temp_dir, DEVICE_DIAG_LOG),
            DEVICE_LINES[:1] + [same_ts_line, same_ts_line],
        )
        events = matter_flow_plugin.parse_log_directory(self.temp_dir)
        diag_events = [
            ev for ev in events if ev.details['log_file'] == DEVICE_DIAG_LOG
        ]
        self.assertEqual(len(diag_events), 2)
        self.assertEqual(len(events), 3)

    def test_matter_log_dissector_has_no_global_leak_across_passes(self):
        self.assertFalse(hasattr(matter_flow_plugin, '_last_network_stage_by_log'))
        # Repeated single-event pass (as in flow_visualizer.merge_and_sort_flow_events)
        # must preserve WIFI_PROVISIONED on ConnectNetwork.
        ev = fv.FlowEvent(
            event_id='conn',
            timestamp=2.0,
            layer='MATTER',
            sublayer='IM',
            stage='WIFI_PROVISIONED',
            src='a',
            dst='b',
            title='ConnectNetwork',
            summary='',
            details={
                'log_file': 'CHIPEndDevice-1791928996-aaaaaaaa.log',
                'matter_command': 'ConnectNetwork',
            },
        )
        res = matter_flow_plugin.matter_log_dissector(ev)
        self.assertEqual(res.stage, 'WIFI_PROVISIONED')

    def test_connect_network_uses_commissioning_step_without_prior_setup(self):
        # Truncated logcat excerpts without preceding WiFiNetworkSetup / ThreadNetworkSetup.
        wifi_logcat = 'android_emulator-1791928996-11111111-logcat.log'
        thread_logcat = 'android_emulator-1791928996-22222222-logcat.log'
        _write(os.path.join(self.temp_dir, wifi_logcat), [
            "10-13 22:02:53.706  4732  4895 I CTL     : Performing next "
            "commissioning step 'WiFiNetworkEnable'",
        ])
        _write(os.path.join(self.temp_dir, thread_logcat), [
            "10-13 22:02:54.706  4732  4895 I CTL     : Performing next "
            "commissioning step 'ThreadNetworkEnable'",
        ])
        events = matter_flow_plugin.parse_log_directory(self.temp_dir)
        by_log = {os.path.basename(str(ev.details['log_file'])): ev for ev in events}
        self.assertEqual(by_log[wifi_logcat].details['matter_command'], 'ConnectNetwork')
        self.assertEqual(by_log[wifi_logcat].details['commissioning_step'], 'WiFiNetworkEnable')
        self.assertEqual(by_log[wifi_logcat].stage, 'WIFI_PROVISIONED')
        self.assertEqual(by_log[thread_logcat].details['matter_command'], 'ConnectNetwork')
        self.assertEqual(by_log[thread_logcat].details['commissioning_step'], 'ThreadNetworkEnable')
        self.assertEqual(by_log[thread_logcat].stage, 'THREAD_PROVISIONED')

        # Standalone single-argument matter_log_dissector calls honor commissioning_step,
        # including when current_stage is generic or stale.
        for step, initial_stage, expected_stage in (
            ('WiFiNetworkEnable', 'NETWORK_CONFIG', 'WIFI_PROVISIONED'),
            ('WiFiNetworkEnable', 'THREAD_PROVISIONED', 'WIFI_PROVISIONED'),
            ('ThreadNetworkEnable', 'NETWORK_CONFIG', 'THREAD_PROVISIONED'),
            ('ThreadNetworkEnable', 'WIFI_PROVISIONED', 'THREAD_PROVISIONED'),
        ):
            ev = fv.FlowEvent(
                event_id=f'standalone_{step}_{initial_stage}',
                timestamp=2.0,
                layer='GENERAL',
                sublayer='IM',
                stage=initial_stage,
                src='Controller',
                dst='Device',
                title='NetworkCommissioning:ConnectNetwork (TX)',
                summary='',
                details={
                    'log_file': wifi_logcat,
                    'matter_command': 'ConnectNetwork',
                    'commissioning_step': step,
                },
            )
            res = matter_flow_plugin.matter_log_dissector(ev)
            self.assertEqual(res.stage, expected_stage, (step, initial_stage))

    def test_command_stage_delegates_to_cirque_when_exported_and_falls_back(self):
        with mock.patch.object(
            fv,
            'matter_command_stage',
            return_value='DELEGATED_STAGE',
            create=True,
        ) as delegated:
            stage = matter_flow_plugin._command_stage(
                'ConnectNetwork',
                current_stage='THREAD_PROVISIONED',
                commissioning_step='WiFiNetworkEnable',
            )
        self.assertEqual(stage, 'DELEGATED_STAGE')
        delegated.assert_called_once_with(
            'ConnectNetwork',
            commissioning_step='WiFiNetworkEnable',
            current_stage='THREAD_PROVISIONED',
        )

        # Fallback path when cirque.pcap.flow_visualizer does not export matter_command_stage.
        with mock.patch.object(fv, 'matter_command_stage', None, create=True):
            self.assertEqual(
                matter_flow_plugin._command_stage(
                    'ConnectNetwork',
                    current_stage='THREAD_PROVISIONED',
                    commissioning_step='WiFiNetworkEnable',
                ),
                'WIFI_PROVISIONED',
            )
            self.assertEqual(
                matter_flow_plugin._command_stage(
                    'ConnectNetwork',
                    current_stage='WIFI_PROVISIONED',
                ),
                'WIFI_PROVISIONED',
            )
            self.assertEqual(
                matter_flow_plugin._command_stage('ArmFailSafe'),
                'FAILSAFE_ARMED',
            )
            self.assertEqual(
                matter_flow_plugin._command_stage('UnknownCommand'),
                'CLUSTER_CONTROL',
            )

    def test_decode_matter_message_matches_typed_dict_contract(self):
        allowed_keys = set(matter_flow_plugin.MatterMessageHeader.__annotations__)
        required_keys = {'session_id', 'session_type', 'message_counter'}
        for payload in (
            SIGMA1 + bytes(8),
            SIGMA2 + bytes(8),
            struct.pack('<BHBI', 0x00, 0xEC5C, 0x00, 77) + bytes(16),
            struct.pack('<BHBI', 0x00, 0, 0x00, 99) + struct.pack('<BBHHH', 0x10, 0x30, 7, 0x1234, 0x0000),
        ):
            msg = matter_flow_plugin.decode_matter_message(payload)
            self.assertIsInstance(msg, dict)
            self.assertTrue(required_keys.issubset(msg.keys()))
            self.assertTrue(set(msg.keys()).issubset(allowed_keys))


class CommissioningFlowEndToEndTest(unittest.TestCase):
    """Flow visualizer CLI on a minimal AndroidBleThread capture directory."""

    def setUp(self):
        self.temp_dir = tempfile.mkdtemp(prefix='matter_flow_e2e_')
        phone, ap = bytes.fromhex('0215b2000000'), bytes.fromhex('020000000101')
        frames = [
            (1791928975.2627, SIGMA1, '10.0.1.21', 45633, '10.0.1.20', 5540, phone),
            (1791928975.2629, SIGMA1, '10.0.1.21', 45633, '10.0.1.20', 5540, ap),
            (1791928975.2903, SIGMA2, '10.0.1.20', 5540, '10.0.1.21', 45633, ap),
            (1791928975.3341, SIGMA3, '10.0.1.21', 45633, '10.0.1.20', 5540, phone),
        ]
        for name in ('wifi_medium.pcap', 'wifi_wifi2.pcap'):
            writer = PcapWriter(os.path.join(self.temp_dir, name), dlt=DLT_EN10MB)
            for ts, head, src, sport, dst, dport, mac in frames:
                writer.write_frame(
                    _eth_ipv4_udp(src, sport, dst, dport, head + bytes(60), mac), ts
                )
            writer.close()
        _write(os.path.join(self.temp_dir, DEVICE_LOG), DEVICE_LINES)
        _write(os.path.join(self.temp_dir, LOGCAT_LOG), LOGCAT_LINES)

    def tearDown(self):
        shutil.rmtree(self.temp_dir, ignore_errors=True)

    def test_sigma_messages_deduplicated_joined_and_in_default_view(self):
        out_html = os.path.join(self.temp_dir, 'studio.html')
        out_json = os.path.join(self.temp_dir, 'trace.json')
        fv.main([
            '--pcap-dir', self.temp_dir,
            '--output', out_html,
            '--json-output', out_json,
            '--plugin', matter_flow_plugin.__file__,
            '--require-non-empty',
        ])
        with open(out_json, encoding='utf-8') as f:
            trace = json.load(f)
        pcap_sigmas = [
            ev for ev in trace if ev['details'].get('pcap_file')
            and 'Sigma' in ev['title']
        ]
        # 8 capture copies (2 files x AP relay) collapse into one per message.
        self.assertEqual(
            [ev['title'] for ev in pcap_sigmas],
            [
                'Matter SecureChannel:CASE_Sigma1',
                'Matter SecureChannel:CASE_Sigma2',
                'Matter SecureChannel:CASE_Sigma3',
            ],
        )
        self.assertEqual(len(pcap_sigmas[0]['details']['duplicates']), 3)
        # The capture of Sigma1 is joined with the controller TX and device RX.
        self.assertEqual(len(pcap_sigmas[0]['details']['joined_events']), 2)
        with open(out_html, encoding='utf-8') as f:
            page = f.read()
        initial = int(re.search(r'const INITIAL_INDEX = (\d+);', page).group(1))
        self.assertIn(trace[initial]['stage'], fv.DEFAULT_FOCUS_STAGES)
        start = max(0, min(initial - 25, len(trace) - 60))
        window = trace[start: start + 60]
        self.assertTrue(any('Sigma1' in ev['title'] for ev in window))
        self.assertIn('"10.0.1.20": 2', page)
        self.assertIn('"10.0.1.21": 0', page)

    def test_parse_log_directory_preserves_distinct_containers_of_same_type(self):
        line = (
            '[1791928996.123456] [164:164] [DMG] Received command for Endpoint=0 '
            'Cluster=0x0000_0031 Command=0x0000_0002\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            for name in (
                'CHIPEndDevice-1791928996-aaaaaaaa.log',
                'CHIPEndDevice-1791928996-bbbbbbbb.log',
                'CHIPEndDevice-1791928996-aaaaaaaa-thread-diag.log',
            ):
                with open(os.path.join(tmp, name), 'w', encoding='utf-8') as f:
                    f.write(line)
            events = matter_flow_plugin.parse_log_directory(tmp)
        # Distinct sibling containers keep both events; thread-diag duplicate of aaaaaaaa is dropped.
        self.assertEqual(len(events), 2)
        self.assertEqual(
            {ev.details['log_file'] for ev in events},
            {
                'CHIPEndDevice-1791928996-aaaaaaaa.log',
                'CHIPEndDevice-1791928996-bbbbbbbb.log',
            },
        )

    def test_parse_log_directory_dedupes_thread_diag_across_filename_timestamps(self):
        line = (
            '[1791928996.123456] [164:164] [DMG] Received command for Endpoint=0 '
            'Cluster=0x0000_0031 Command=0x0000_0002\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            for name in (
                'CHIPEndDevice-1791928996-aaaaaaaa.log',
                'CHIPEndDevice-1791928997-aaaaaaaa-thread-diag.log',
                'CHIPEndDevice-1791928996-bbbbbbbb.log',
            ):
                with open(os.path.join(tmp, name), 'w', encoding='utf-8') as f:
                    f.write(line)
            events = matter_flow_plugin.parse_log_directory(tmp)
        self.assertEqual(len(events), 2)
        self.assertEqual(
            {ev.details['log_file'] for ev in events},
            {
                'CHIPEndDevice-1791928996-aaaaaaaa.log',
                'CHIPEndDevice-1791928996-bbbbbbbb.log',
            },
        )


if __name__ == '__main__':
    unittest.main()
