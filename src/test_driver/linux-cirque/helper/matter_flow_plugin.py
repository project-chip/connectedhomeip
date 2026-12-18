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
"""Matter flow plugin for the Cirque cross-layer flow visualizer.

Cirque's `cirque.pcap.flow_visualizer` dissects Bluetooth, Wi-Fi and Thread
PCAP captures, decrypts Matter messages when `matter_session_keys.txt` is
present, and parses container `.log` files. This plugin classifies undecrypted
Matter capture traffic and container log events from the raw facts the core
keeps on each FlowEvent:
  - BTP handshake in ATT writes (`details['att_value_hex']` starting with
    65 6c) and BTP on ATT notifications/indications,
  - commissionable-node advertisements (`details['ad_service_uuids']`
    containing 0xFFF6),
  - operational messages on UDP port 5540 (`details['src_port']` /
    `details['dst_port']`),
  - container `.log` Matter commands, exchanges, and commissioning stages
    (FAILSAFE_ARMED, WIFI_PROVISIONED, THREAD_PROVISIONED,
    OPERATIONAL_CERT_ISSUED, PASE_HANDSHAKE, CASE_CONNECT, CLUSTER_CONTROL).

Two dissectors keep these concerns apart:
  - matter_packet_dissector only touches events dissected from a capture
    (`'pcap_file' in details`) and classifies them from the raw facts above;
  - matter_log_dissector only touches container `.log` events
    (`'log_file' in details`) and maps them onto Matter layers and stages.

It follows the Cirque flow plugin contract (FLOW_DISSECTORS / FLOW_LAYERS), so
it works from the Cirque CLI:

  python3 -m cirque.pcap.flow_visualizer --pcap-dir DIR --output OUT.html \
      --plugin src/test_driver/linux-cirque/helper/matter_flow_plugin.py

scripts/tests/cirque_tests.sh runs exactly this after each Cirque test.
"""

from __future__ import annotations

import os
import re
import struct
from typing import Any, TypedDict

from cirque.pcap import flow_visualizer as _cirque_flow_visualizer
from cirque.pcap.flow_visualizer import FlowEvent
from cirque.pcap.flow_visualizer import dissect_log_file as _cirque_dissect_log_file
from cirque.pcap.flow_visualizer import list_log_files, matter_message_key
from cirque.protocols.matter.session import SECURE_CHANNEL_OPCODES, parse_message_header, parse_protocol_header

MATTER_LAYER = 'MATTER'
MATTER_BLE_SERVICE_UUID = '0xfff6'
MATTER_UDP_PORT = 5540
# BTP capabilities request and response both start with these bytes
# (CAPABILITIES_MSG_CHECK_BYTE_1/2 in src/ble/BleLayer.cpp).
BTP_HANDSHAKE_MAGIC = (b'\x65\x6c',)
# ATT Handle Value Notification / Indication.
ATT_VALUE_OPCODES = ('0x1b', '0x1d')

# Commissioning stage of each commissioning-cluster command.
COMMAND_STAGES = {
    'ArmFailSafe': 'FAILSAFE_ARMED',
    'SetRegulatoryConfig': 'FAILSAFE_ARMED',
    'CommissioningComplete': 'CASE_CONNECT',
    'AddOrUpdateWiFiNetwork': 'WIFI_PROVISIONED',
    'AddOrUpdateThreadNetwork': 'THREAD_PROVISIONED',
    'ConnectNetwork': 'THREAD_PROVISIONED',
    'AttestationRequest': 'OPERATIONAL_CERT_ISSUED',
    'CertificateChainRequest': 'OPERATIONAL_CERT_ISSUED',
    'CSRRequest': 'OPERATIONAL_CERT_ISSUED',
    'AddNOC': 'OPERATIONAL_CERT_ISSUED',
    'AddTrustedRootCertificate': 'OPERATIONAL_CERT_ISSUED',
}


def _hex_to_bytes(value: Any) -> bytes:
    """Decodes a hex string, treating malformed input as empty."""
    try:
        return bytes.fromhex(str(value or ''))
    except ValueError:
        return b''


def _btp_request_versions(att_value: bytes) -> list[int]:
    """Unpacks 4-bit BTP protocol versions from a Capabilities Request.

    Per src/ble/BleLayer.cpp (BleTransportCapabilitiesRequestMessage),
    bytes 2..5 store up to 8 4-bit versions: even indices in the lower
    nibble (0x0F), odd indices in the upper nibble (0xF0), terminated at
    the first zero nibble.
    """
    versions: list[int] = []
    for byte in att_value[2:6]:
        for nibble in (byte & 0x0F, (byte >> 4) & 0x0F):
            if nibble == 0:
                return versions
            versions.append(nibble)
    return versions


def _format_btp_versions(versions: list[int]) -> str:
    """Formats unpacked BTP versions (e.g. [4] -> 'v4', [4, 3] -> 'v4/v3')."""
    if not versions:
        return 'v0'
    return '/'.join(f'v{v}' for v in versions)


def capture_evidence_tier(pcap_file: str) -> str:
    """Returns the evidence tier of an event dissected from `pcap_file`.

    bt_hci_<adapter>.pcap files are host-side HCI captures (host <-> virtual
    controller), so they are 'host_hci'. Medium and sniffer captures
    (bt_medium.pcap, wifi_medium.pcap, Thread/Ethernet captures, ...) are
    'wire'.
    """
    if os.path.basename(str(pcap_file)).startswith('bt_hci_'):
        return 'host_hci'
    return 'wire'


def _is_matter_ble_service_uuid(value: Any) -> bool:
    """Returns True if `value` matches MATTER_BLE_SERVICE_UUID (with or without '0x')."""
    if not value:
        return False
    norm = str(value).strip().lower().removeprefix('0x')
    return norm == MATTER_BLE_SERVICE_UUID.removeprefix('0x')


def matter_packet_dissector(event: FlowEvent) -> FlowEvent | None:
    """Re-labels captured link/transport events that carry Matter traffic."""
    details = event.details
    if 'pcap_file' not in details:
        return None
    details['evidence'] = capture_evidence_tier(details['pcap_file'])
    att_opcode = str(details.get('att_opcode', '')).lower()
    att_value = _hex_to_bytes(details.get('att_value_hex'))
    if att_opcode in ('0x12', '0x52'):  # ATT Write Req / Write Cmd
        if len(att_value) >= 3 and att_value[:2] in BTP_HANDSHAKE_MAGIC:
            versions = _btp_request_versions(att_value)
            ver_label = _format_btp_versions(versions)
            event.layer = MATTER_LAYER
            event.sublayer = 'BTP'
            event.title = f'Matter BTP {ver_label} Handshake'
            event.summary = f'Matter BTP handshake protocol {ver_label}'
            event.stage = 'GATT_CONNECT'
            encap = f'Matter BTP {ver_label}'
            if encap not in event.encapsulation:
                event.encapsulation.append(encap)
    elif att_opcode in ATT_VALUE_OPCODES:
        if len(att_value) >= 3 and att_value[:2] in BTP_HANDSHAKE_MAGIC:
            version = att_value[2] & 0x0F
            event.layer = MATTER_LAYER
            event.sublayer = 'BTP'
            event.title = f'Matter BTP v{version} Handshake Response'
            event.summary = f'Matter BTP handshake response protocol version {version}'
            event.stage = 'GATT_CONNECT'
            encap = f'Matter BTP v{version}'
            if encap not in event.encapsulation:
                event.encapsulation.append(encap)
        elif (
            event.sublayer == 'BTP'
            or _is_matter_ble_service_uuid(details.get('service_uuid'))
            or bool(details.get('btp_characteristic'))
        ):
            if 'Matter BTP Indication' not in event.encapsulation:
                event.encapsulation.append('Matter BTP Indication')

    if details.get('pdu_type') == 'ADV_IND' and any(
        _is_matter_ble_service_uuid(u)
        for u in (details.get('ad_service_uuids') or ())
    ):
        event.layer = MATTER_LAYER
        event.title = 'Matter BLE Adv (0xFFF6)'
        event.summary = (
            'Matter Commissionable Node Advertisement (0xFFF6) on Ch'
            f' {event.channel}'
        )
        if 'Matter Service 0xFFF6' not in event.encapsulation:
            event.encapsulation.append('Matter Service 0xFFF6')
        event.replay_mcp_call = {
            'tool': 'cirque_get_radio_state',
            'arguments': {'home_id': 'current'},
        }

    if event.sublayer == 'UDP' and MATTER_UDP_PORT in (
        details.get('src_port'),
        details.get('dst_port'),
    ):
        _classify_matter_udp(event)
    return event


class _MatterMessageHeaderBase(TypedDict):
    """Required fields of a decoded Matter message header (Matter Core spec 4.4)."""

    session_id: int
    session_type: int
    message_counter: int


class MatterMessageHeader(_MatterMessageHeaderBase, total=False):
    """Decoded Matter message header fields (Matter Core spec 4.4)."""

    src_node_id: str
    dst_node_id: str
    dst_group_id: int
    truncated: bool
    vendor_id: int
    protocol_id: int
    opcode: int
    exchange_id: int
    ack_counter: int


def decode_matter_message(payload: bytes) -> MatterMessageHeader | None:
    """Decodes a Matter message header (Matter Core spec 4.4).

    Delegates header parsing to `cirque.protocols.matter.session` while
    preserving hex node IDs and truncated-prefix reporting for capture frames.
    For the unsecured session (session ID 0, unicast) the exchange header is
    cleartext too, so the protocol, opcode and exchange ID are returned.
    Returns None if `payload` is not a version 0 Matter message.
    """
    header = parse_message_header(payload)
    if header is None:
        if len(payload) < 8:
            return None
        flags, session_id, sec_flags, counter = struct.unpack_from('<BHBI', payload)
        if flags >> 4 or flags & 0x03 == 0x03 or sec_flags & 0x80:
            return None  # unknown version, reserved DSIZ or privacy-obfuscated
        return {
            'session_id': session_id,
            'session_type': sec_flags & 0x03,
            'message_counter': counter,
            'truncated': True,
        }

    info: MatterMessageHeader = {
        'session_id': header['session_id'],
        'session_type': header['session_type'],
        'message_counter': header['message_counter'],
    }
    if 'src_node_id' in header:
        info['src_node_id'] = f"{header['src_node_id']:016X}"
    if 'dst_node_id' in header:
        info['dst_node_id'] = f"{header['dst_node_id']:016X}"
    if 'dst_group_id' in header:
        info['dst_group_id'] = header['dst_group_id']

    if info['session_id'] != 0 or info['session_type'] != 0:
        return info  # The exchange header is encrypted.

    proto = parse_protocol_header(payload[header['header_length']:])
    if proto is None:
        info['truncated'] = True
        return info
    if proto['exchange_flags'] & 0x10:
        info['vendor_id'] = proto['vendor_id']
    info['protocol_id'] = proto['protocol_id']
    info['opcode'] = proto['opcode']
    info['exchange_id'] = proto['exchange_id']
    if 'ack_counter' in proto:
        info['ack_counter'] = proto['ack_counter']
    return info


def _udp_payload(event: FlowEvent) -> bytes:
    """Returns the UDP payload the core recorded for a capture event."""
    details = event.details
    if 'udp_payload_hex' in details:
        return _hex_to_bytes(details['udp_payload_hex'])
    offset = details.get('udp_payload_offset')
    if isinstance(offset, int):
        return _hex_to_bytes(event.payload_hex)[offset:]
    return b''


def _classify_matter_udp(event: FlowEvent) -> None:
    """Names a captured UDP 5540 message from its Matter headers."""
    if event.details.get('decrypted'):
        return
    details = event.details
    on_thread = event.layer == 'THREAD'
    if 'Matter Operational (UDP 5540)' not in event.encapsulation:
        event.encapsulation.append('Matter Operational (UDP 5540)')
    msg = decode_matter_message(_udp_payload(event))
    if msg is None:
        if 'src_ip6' in details:
            event.title = 'Matter IPv6 Operational UDP :5540'
            event.summary = 'Matter Message over IPv6 UDP :5540'
        else:
            event.title = 'Matter UDP :5540 Message'
            event.summary = (
                f'Operational Matter Message {details.get("src_ip")}:'
                f'{details.get("src_port")} -> {details.get("dst_ip")}:'
                f'{details.get("dst_port")}'
            )
        return
    for name, value in msg.items():
        details['matter_' + name] = value
    where = f'{event.src} -> {event.dst}'
    if 'opcode' not in msg:
        sid, ctr = msg['session_id'], msg['message_counter']
        if msg.get('truncated') and sid == 0 and msg.get('session_type') == 0:
            event.sublayer = 'Unsecured'
            event.title = f'Matter Unsecured (truncated) M:{ctr}'
            event.summary = f'Truncated unsecured Matter message M:{ctr} {where}'
            details['dedup_key'] = f'{event.layer}:unsecured_trunc:{ctr}:{event.src}'
            return
        # Keep the original transport layer for encrypted (undecrypted) frames so
        # flow_visualizer does not render a false DECRYPTED badge.
        event.sublayer = 'Secure'
        event.stage = 'CLUSTER_CONTROL'
        event.title = f'Matter Secure S:{sid} M:{ctr}'
        event.summary = f'Encrypted Matter message S:{sid} M:{ctr} {where}'
        details['dedup_key'] = f'{event.layer}:secure:{sid}:{ctr}:{event.src}'
        return
    if not on_thread:
        event.layer = MATTER_LAYER
    proto, opcode = msg['protocol_id'], msg['opcode']
    vendor_id = msg.get('vendor_id', 0)
    if vendor_id == 0 and proto == 0:
        name = 'SecureChannel:' + SECURE_CHANNEL_OPCODES.get(
            opcode, f'0x{opcode:02x}'
        )
        if opcode in (0x20, 0x21, 0x22, 0x23, 0x24):
            event.sublayer, event.stage = 'PASE', 'PASE_HANDSHAKE'
        elif opcode in (0x30, 0x31, 0x32, 0x33):
            event.sublayer, event.stage = 'CASE', 'CASE_CONNECT'
        elif opcode == 0x10:
            event.sublayer = 'MRP'
        else:
            event.sublayer = 'SecureChannel'
    elif vendor_id != 0:
        name = f'Vendor 0x{vendor_id:04x} Protocol 0x{proto:04x}:0x{opcode:02x}'
        event.sublayer = 'Vendor'
    else:
        name = f'Protocol 0x{proto:04x}:0x{opcode:02x}'
        event.sublayer = 'Matter'
    key = matter_message_key(
        msg['message_counter'], msg['exchange_id'], proto, opcode
    )
    details['matter_msg_key'] = key
    details['dedup_key'] = f'{event.layer}:{key}'
    event.title = f'Matter {name}' + (' (Thread)' if on_thread else '')
    event.summary = (
        f'{name} E:{msg["exchange_id"]} M:{msg["message_counter"]} {where}'
    )


# ConnectNetwork carries no network type on device DMG logs. This plugin only
# stages it from the controller's `commissioning_step`; ordering against the
# preceding AddOrUpdate*Network is left to the Cirque core, which re-stages
# ConnectNetwork across all sources after the dissectors run
# (flow_visualizer._stage_connect_network_by_added_network).
_PROVISIONED_STAGES = ('WIFI_PROVISIONED', 'THREAD_PROVISIONED')
_CONNECT_STEP_STAGES = {
    'WiFiNetworkEnable': 'WIFI_PROVISIONED',
    'ThreadNetworkEnable': 'THREAD_PROVISIONED',
}


def _command_stage(
    command: str,
    current_stage: str | None = None,
    commissioning_step: str | None = None,
) -> str:
    cirque_stage = getattr(_cirque_flow_visualizer, 'matter_command_stage', None)
    if cirque_stage is not None:
        return cirque_stage(
            command,
            commissioning_step=commissioning_step,
            current_stage=current_stage,
        )
    if command == 'ConnectNetwork':
        if commissioning_step in _CONNECT_STEP_STAGES:
            return _CONNECT_STEP_STAGES[commissioning_step]
        if current_stage in _PROVISIONED_STAGES:
            return current_stage
    return COMMAND_STAGES.get(command, 'CLUSTER_CONTROL')


def matter_log_dissector(event: FlowEvent) -> FlowEvent | None:
    """Classifies container .log events that carry Matter exchange or session traffic.

    Stateless and idempotent: `ConnectNetwork` uses
    `details['commissioning_step']` (`WiFiNetworkEnable` or
    `ThreadNetworkEnable`) when present, preserves an existing Wi-Fi/Thread
    stage, and otherwise defaults to `THREAD_PROVISIONED` until the Cirque core
    re-stages it from the preceding AddOrUpdate*Network.
    """
    details = event.details
    if 'log_file' not in details:
        return None

    chip_tag = details.get('chip_tag')
    command = details.get('matter_command')
    if command:
        event.layer = MATTER_LAYER
        event.stage = _command_stage(
            command,
            current_stage=event.stage,
            commissioning_step=details.get('commissioning_step'),
        )
        if 'Matter Interaction Model' not in event.encapsulation:
            event.encapsulation.append('Matter Interaction Model')
        return event

    if chip_tag == 'EM':
        proto = str(details.get('matter_protocol') or '')
        msg_type = str(details.get('matter_msg_type') or '')
        event.layer = MATTER_LAYER
        if any(k in msg_type for k in ('PBKDF', 'PASE', 'Pake')):
            event.sublayer = 'PASE'
            event.stage = 'PASE_HANDSHAKE'
            if 'PASE SPAKE2+' not in event.encapsulation:
                event.encapsulation.append('PASE SPAKE2+')
        elif any(k in msg_type for k in ('Sigma', 'CASE')):
            event.sublayer = 'CASE'
            event.stage = 'CASE_CONNECT'
            if 'CASE Sigma1-3' not in event.encapsulation:
                event.encapsulation.append('CASE Sigma1-3')
        elif proto == 'IM' or any(
            k in msg_type
            for k in (
                'Invoke',
                'Read',
                'Write',
                'Subscribe',
                'ReportData',
                'StatusResponse',
                'TimedRequest',
            )
        ):
            event.sublayer = 'IM'
            event.stage = 'CLUSTER_CONTROL'
            if 'Matter Interaction Model' not in event.encapsulation:
                event.encapsulation.append('Matter Interaction Model')
        elif 'StandaloneAck' in msg_type:
            event.sublayer = 'MRP'
        return event

    if chip_tag in ('SC', 'PAS', 'CAS', 'IN', 'SVR'):
        event.layer = MATTER_LAYER
        title_text = f'{event.title} {event.summary}'
        if any(k in title_text for k in ('PBKDF', 'spake2p', 'PASE')):
            event.sublayer = 'PASE'
            event.stage = 'PASE_HANDSHAKE'
            if 'PASE SPAKE2+' not in event.encapsulation:
                event.encapsulation.append('PASE SPAKE2+')
        elif any(k in title_text for k in ('Sigma', 'CASE')):
            event.sublayer = 'CASE'
            event.stage = 'CASE_CONNECT'
            if 'CASE Sigma1-3' not in event.encapsulation:
                event.encapsulation.append('CASE Sigma1-3')
        elif any(k in title_text for k in ('Commissioning', 'Rendezvous')):
            event.sublayer = 'COMMISSIONING'
            event.stage = 'OPERATIONAL_CERT_ISSUED'
            if 'Matter Commissioning' not in event.encapsulation:
                event.encapsulation.append('Matter Commissioning')
        return event

    return event


def parse_log_file(log_path: str) -> list[FlowEvent]:
    """Extracts and Matter-classifies FlowEvents from a Cirque container .log file.

    matter_log_dissector is idempotent, so running it again as a registered
    FLOW_DISSECTORS entry in the Cirque CLI pipeline leaves these unchanged.
    """
    classified: list[FlowEvent] = []
    for ev in _cirque_dissect_log_file(log_path):
        res = matter_log_dissector(ev)
        classified.append(res if res is not None else ev)
    return classified


def parse_log_directory(log_dir: str) -> list[FlowEvent]:
    """Extracts and Matter-classifies FlowEvents from all .log files in `log_dir`.

    A '*-thread-diag.log' embeds a copy of the node's own log, so its events
    are parsed after the node log and dropped when the same node already
    produced an event with the same timestamp and title.
    """
    events: list[FlowEvent] = []
    if not os.path.isdir(log_dir):
        return events
    paths = sorted(
        list_log_files(log_dir), key=lambda p: p.endswith('-thread-diag.log')
    )
    seen: set[tuple[str, float, str]] = set()
    for log_path in paths:
        basename = os.path.basename(log_path)
        is_thread_diag = basename.endswith('-thread-diag.log')
        stem = (
            basename[:-len('-thread-diag.log')]
            if is_thread_diag
            else re.sub(r'\.log$', '', basename)
        )
        node_key = re.sub(r'-\d+-', '-', stem, count=1)
        for ev in parse_log_file(log_path):
            key = (node_key, ev.timestamp, ev.title)
            if is_thread_diag and key in seen:
                continue
            if not is_thread_diag:
                seen.add(key)
            events.append(ev)
    return events


# Cirque flow plugin contract (see cirque/pcap/flow_visualizer.py).
FLOW_DISSECTORS = {
    'matter_packet': matter_packet_dissector,
    'matter_log': matter_log_dissector,
}
FLOW_LAYERS: dict[str, dict[str, Any]] = {
    MATTER_LAYER: {'label': 'Matter', 'color': 'amber', 'order': 10},
}
