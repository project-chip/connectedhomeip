#!/usr/bin/env python3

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

"""CASE server bounded BUSY delay and contention recovery test over Virtual Thread."""

import asyncio
import contextlib
import hashlib
import hmac
import logging
import os
import secrets
import socket
import struct
import sys
import time
from dataclasses import dataclass
from optparse import OptionParser

logger = logging.getLogger("CaseBusyDelayTest")

TEST_DISCRIMINATOR = 3840
TEST_SETUPPIN = 20202021
CHIP_PORT = 5540
# Matches chip::GroupTesting::DefaultIpkValue::GetDefaultIpk() provisioned by ChipDeviceCtrl.
TEST_IPK_EPOCH_KEY = b"temporary ipk 01"

# Secure Channel protocol and message opcodes (Matter Spec 4.10 / Constants.h).
PROTOCOL_ID_SECURE_CHANNEL = 0x0000
MSG_TYPE_STANDALONE_ACK = 0x10
MSG_TYPE_CASE_SIGMA1 = 0x30
MSG_TYPE_CASE_SIGMA2 = 0x31
MSG_TYPE_STATUS_REPORT = 0x40

# Exchange header flags.
EXCHANGE_FLAG_INITIATOR = 0x01
EXCHANGE_FLAG_ACK = 0x02
EXCHANGE_FLAG_RELIABILITY = 0x04
EXCHANGE_FLAG_VENDOR = 0x10

# Message header flags (Matter Spec 4.4.1.1).
MESSAGE_FLAG_SOURCE_NODE_ID = 0x04
DEFAULT_EPHEMERAL_SOURCE_NODE_ID = 0x1122334455667788

# StatusReport codes (src/protocols/secure_channel/Constants.h).
GENERAL_STATUS_FAILURE = 1
GENERAL_STATUS_BUSY = 8
PROTOCOL_CODE_INVALID_PARAM = 0x0002
PROTOCOL_CODE_BUSY = 0x0004
STATUS_PROTOCOL_ID_SECURE_CHANNEL = 0x00000000

# CHIP_ERROR_BUSY (ChipError::SdkPart::kCore, 0xDB)
CHIP_ERROR_BUSY = 0x000000DB

# Bounded dynamic BUSY delay expectations:
# kMinBusyDelay (250ms) + kBusyJitterMinMs (50ms) = 300ms
# kMaxBusyDelay (2000ms) + kBusyJitterMaxMs (250ms) = 2250ms
MIN_EXPECTED_BUSY_WAIT_MS = 300
MAX_EXPECTED_BUSY_WAIT_MS = 2250
DEFAULT_HOLD_SECONDS = 1.5
POST_BUSY_HOLD_SECONDS = 0.2
BUSY_WAIT_SIGNAL_TIMEOUT_SECONDS = 6.0
DEFAULT_MAX_RECOVERY_SECONDS = 12.0

MDNS_MULTICAST_IPV6 = "ff02::fb"
MDNS_PORT = 5353
THREAD_MDNS_HOST = "thread-dut.local"

# NIST P-256 generator point (uncompressed SEC1 format, 65 bytes) used as a
# fallback ephemeral public key when cryptography is unavailable in offline tests.
_P256_GENERATOR_UNCOMPRESSED = bytes.fromhex(
    "04"
    "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
    "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5"
)


@dataclass(frozen=True)
class DecodedUnsecuredMessage:
    message_flags: int
    session_id: int
    security_flags: int
    message_counter: int
    exchange_flags: int
    opcode: int
    exchange_id: int
    protocol_id: int
    ack_counter: int | None
    payload: bytes


@dataclass(frozen=True)
class DecodedStatusReport:
    general_code: int
    protocol_id: int
    protocol_code: int
    protocol_data: bytes

    @property
    def minimum_wait_time_ms(self) -> int | None:
        if len(self.protocol_data) < 2:
            return None
        return struct.unpack_from("<H", self.protocol_data, 0)[0]


def hkdf_sha256(ikm: bytes, salt: bytes, info: bytes, length: int) -> bytes:
    """Computes RFC 5869 HKDF-SHA256 for outputs up to 32 bytes."""
    if not 0 < length <= 32:
        raise ValueError(f"Unsupported HKDF output length: {length}")
    prk = hmac.new(salt, ikm, hashlib.sha256).digest()
    return hmac.new(prk, info + b"\x01", hashlib.sha256).digest()[:length]


def derive_compressed_fabric_id(root_pub_key: bytes, fabric_id: int) -> bytes:
    """Derives the 8-byte big-endian Compressed Fabric Identifier."""
    if len(root_pub_key) != 65 or root_pub_key[0] != 0x04:
        raise ValueError("root_pub_key must be a 65-byte uncompressed P-256 public key")
    salt = fabric_id.to_bytes(8, byteorder="big", signed=False)
    return hkdf_sha256(root_pub_key[1:], salt, b"CompressedFabric", 8)


def derive_operational_ipk(epoch_key: bytes, compressed_fabric_id: bytes) -> bytes:
    """Derives the 16-byte operational IPK from the epoch key and compressed fabric ID."""
    if len(epoch_key) != 16:
        raise ValueError(f"epoch_key must be 16 bytes, got {len(epoch_key)}")
    if len(compressed_fabric_id) != 8:
        raise ValueError(f"compressed_fabric_id must be 8 bytes, got {len(compressed_fabric_id)}")
    return hkdf_sha256(epoch_key, compressed_fabric_id, b"GroupKey v1.0", 16)


def compute_case_destination_id(
    operational_ipk: bytes,
    initiator_random: bytes,
    root_pub_key: bytes,
    fabric_id: int,
    node_id: int,
) -> bytes:
    """Computes Matter CASE DestinationId = HMAC-SHA256(IPK, random || rootPubKey || fabricId || nodeId)."""
    if len(operational_ipk) != 16:
        raise ValueError(f"operational_ipk must be 16 bytes, got {len(operational_ipk)}")
    if len(initiator_random) != 32:
        raise ValueError(f"initiator_random must be 32 bytes, got {len(initiator_random)}")
    if len(root_pub_key) != 65 or root_pub_key[0] != 0x04:
        raise ValueError("root_pub_key must be a 65-byte uncompressed P-256 public key")
    destination_message = (
        initiator_random
        + root_pub_key
        + struct.pack("<QQ", fabric_id, node_id)
    )
    return hmac.new(operational_ipk, destination_message, hashlib.sha256).digest()


def generate_ephemeral_p256_public_key() -> bytes:
    """Generates a fresh 65-byte uncompressed P-256 ephemeral public key."""
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import ec

        private_key = ec.generate_private_key(ec.SECP256R1())
        return private_key.public_key().public_bytes(
            serialization.Encoding.X962,
            serialization.PublicFormat.UncompressedPoint,
        )
    except ImportError:
        return _P256_GENERATOR_UNCOMPRESSED


def _encode_dns_name(name: str) -> bytes:
    labels = [label.encode("ascii") for label in name.strip(".").split(".") if label]
    return b"".join(bytes([len(label)]) + label for label in labels) + b"\x00"


def encode_operational_mdns_response(
    compressed_fabric_id: bytes,
    node_id: int,
    thread_ip: str,
    port: int = CHIP_PORT,
    host_name: str = THREAD_MDNS_HOST,
) -> bytes:
    """Encodes an mDNS response advertising the target node's Thread wpan0 AAAA record."""
    if len(compressed_fabric_id) != 8:
        raise ValueError("compressed_fabric_id must be 8 bytes")
    instance = f"{compressed_fabric_id.hex().upper()}-{node_id:016X}._matter._tcp.local"
    instance_wire = _encode_dns_name(instance)
    host_wire = _encode_dns_name(host_name)
    ipv6_bytes = socket.inet_pton(socket.AF_INET6, thread_ip)

    # DNS Header: ID=0, Flags=0x8400 (QR=1, AA=1), QDCOUNT=0, ANCOUNT=3, NSCOUNT=0, ARCOUNT=0
    header = struct.pack("!HHHHHH", 0, 0x8400, 0, 3, 0, 0)

    # Answer 1: SRV (type 33, class IN + cache-flush 0x8001, TTL 120)
    srv_rdata = struct.pack("!HHH", 0, 0, port) + host_wire
    srv_rr = instance_wire + struct.pack("!HHIH", 33, 0x8001, 120, len(srv_rdata)) + srv_rdata

    # Answer 2: TXT (type 16, class IN + cache-flush 0x8001, TTL 120, empty TXT)
    txt_rdata = b"\x00"
    txt_rr = instance_wire + struct.pack("!HHIH", 16, 0x8001, 120, len(txt_rdata)) + txt_rdata

    # Answer 3: AAAA (type 28, class IN + cache-flush 0x8001, TTL 120)
    aaaa_rr = host_wire + struct.pack("!HHIH", 28, 0x8001, 120, len(ipv6_bytes)) + ipv6_bytes

    return header + srv_rr + txt_rr + aaaa_rr


def encode_case_sigma1_tlv(
    initiator_random: bytes,
    initiator_session_id: int,
    destination_id: bytes,
    initiator_eph_pub_key: bytes,
) -> bytes:
    """Encodes a minimal valid Matter CASE_Sigma1 TLV payload."""
    if len(initiator_random) != 32:
        raise ValueError("initiator_random must be 32 bytes")
    if not 0 <= initiator_session_id <= 0xFFFF:
        raise ValueError("initiator_session_id must fit in uint16")
    if len(destination_id) != 32:
        raise ValueError("destination_id must be 32 bytes")
    if len(initiator_eph_pub_key) != 65 or initiator_eph_pub_key[0] != 0x04:
        raise ValueError("initiator_eph_pub_key must be 65-byte uncompressed P-256 point")

    return b"".join([
        b"\x15",  # Anonymous Structure
        b"\x30\x01\x20", initiator_random,  # Context tag 1: initiatorRandom (32 bytes)
        b"\x25\x02", struct.pack("<H", initiator_session_id),  # Context tag 2: initiatorSessionId (uint16)
        b"\x30\x03\x20", destination_id,  # Context tag 3: destinationId (32 bytes)
        b"\x30\x04\x41", initiator_eph_pub_key,  # Context tag 4: initiatorEphPubKey (65 bytes)
        b"\x18",  # End of container
    ])


def encode_status_report_payload(
    general_code: int,
    protocol_id: int,
    protocol_code: int,
    protocol_data: bytes = b"",
) -> bytes:
    """Encodes a Secure Channel StatusReport payload."""
    return struct.pack("<HIH", general_code, protocol_id, protocol_code) + protocol_data


def encode_unsecured_message(
    *,
    message_counter: int,
    exchange_flags: int,
    opcode: int,
    exchange_id: int,
    protocol_id: int = PROTOCOL_ID_SECURE_CHANNEL,
    ack_counter: int | None = None,
    payload: bytes = b"",
    source_node_id: int | None = DEFAULT_EPHEMERAL_SOURCE_NODE_ID,
) -> bytes:
    """Encodes an unsecured Matter PacketHeader + PayloadHeader + payload."""
    if source_node_id is not None:
        packet_header = struct.pack(
            "<BHBIQ", MESSAGE_FLAG_SOURCE_NODE_ID, 0x0000, 0x00, message_counter, source_node_id
        )
    else:
        packet_header = struct.pack("<BHBI", 0x00, 0x0000, 0x00, message_counter)
    flags = exchange_flags
    if ack_counter is not None:
        flags |= EXCHANGE_FLAG_ACK
        payload_header = struct.pack("<BBHHI", flags, opcode, exchange_id, protocol_id, ack_counter)
    else:
        payload_header = struct.pack("<BBHH", flags, opcode, exchange_id, protocol_id)
    return packet_header + payload_header + payload


def decode_unsecured_message(data: bytes) -> DecodedUnsecuredMessage:
    """Decodes an unsecured Matter message packet."""
    if len(data) < 14:
        raise ValueError(f"Packet too short ({len(data)} bytes)")

    message_flags, session_id, security_flags, message_counter = struct.unpack_from("<BHBI", data, 0)
    offset = 8

    # Optional Source Node ID (S bit = 0x04).
    if message_flags & 0x04:
        offset += 8
    # Optional Destination Node ID (DSIZ bits = 0x03).
    dsiz = message_flags & 0x03
    if dsiz == 1:
        offset += 8
    elif dsiz == 2:
        offset += 2

    if len(data) < offset + 6:
        raise ValueError(f"Packet truncated before PayloadHeader ({len(data)} bytes)")

    exchange_flags, opcode, exchange_id = struct.unpack_from("<BBH", data, offset)
    offset += 4

    # Optional Vendor ID (V bit = 0x10).
    if exchange_flags & EXCHANGE_FLAG_VENDOR:
        if len(data) < offset + 4:
            raise ValueError("Packet truncated before VendorId/ProtocolId")
        offset += 2

    protocol_id = struct.unpack_from("<H", data, offset)[0]
    offset += 2

    ack_counter = None
    if exchange_flags & EXCHANGE_FLAG_ACK:
        if len(data) < offset + 4:
            raise ValueError("Packet truncated before AckMessageCounter")
        ack_counter = struct.unpack_from("<I", data, offset)[0]
        offset += 4

    return DecodedUnsecuredMessage(
        message_flags=message_flags,
        session_id=session_id,
        security_flags=security_flags,
        message_counter=message_counter,
        exchange_flags=exchange_flags,
        opcode=opcode,
        exchange_id=exchange_id,
        protocol_id=protocol_id,
        ack_counter=ack_counter,
        payload=data[offset:],
    )


def parse_status_report(payload: bytes) -> DecodedStatusReport:
    """Parses a Matter Secure Channel StatusReport payload."""
    if len(payload) < 8:
        raise ValueError(f"StatusReport payload too short ({len(payload)} bytes)")
    general_code, protocol_id, protocol_code = struct.unpack_from("<HIH", payload, 0)
    return DecodedStatusReport(
        general_code=general_code,
        protocol_id=protocol_id,
        protocol_code=protocol_code,
        protocol_data=payload[8:],
    )


def validate_busy_status_report(
    msg: DecodedUnsecuredMessage,
    min_wait_ms: int = MIN_EXPECTED_BUSY_WAIT_MS,
    max_wait_ms: int = MAX_EXPECTED_BUSY_WAIT_MS,
) -> int:
    """Validates a wire-level CASE BUSY StatusReport and returns minimumWaitTime in ms."""
    if msg.protocol_id != PROTOCOL_ID_SECURE_CHANNEL:
        raise AssertionError(f"Expected SecureChannel protocol 0x0000, got 0x{msg.protocol_id:04x}")
    if msg.opcode != MSG_TYPE_STATUS_REPORT:
        raise AssertionError(f"Expected StatusReport opcode 0x40, got 0x{msg.opcode:02x}")
    if msg.exchange_flags & EXCHANGE_FLAG_RELIABILITY:
        raise AssertionError(
            f"BUSY StatusReport must clear the R flag (0x04), got exchange_flags=0x{msg.exchange_flags:02x}"
        )

    report = parse_status_report(msg.payload)
    if report.general_code != GENERAL_STATUS_BUSY:
        raise AssertionError(
            f"Expected GeneralStatusCode::kBusy ({GENERAL_STATUS_BUSY}), got {report.general_code}"
        )
    if report.protocol_id != STATUS_PROTOCOL_ID_SECURE_CHANNEL:
        raise AssertionError(
            f"Expected SecureChannel status protocol 0x00000000, got 0x{report.protocol_id:08x}"
        )
    if report.protocol_code != PROTOCOL_CODE_BUSY:
        raise AssertionError(
            f"Expected kProtocolCodeBusy ({PROTOCOL_CODE_BUSY}), got {report.protocol_code}"
        )

    wait_ms = report.minimum_wait_time_ms
    if wait_ms is None:
        raise AssertionError("BUSY StatusReport missing 16-bit minimumWaitTime protocol data")
    if not (min_wait_ms <= wait_ms <= max_wait_ms):
        raise AssertionError(
            f"BUSY minimumWaitTime {wait_ms}ms outside bounded range [{min_wait_ms}, {max_wait_ms}]ms"
        )
    return wait_ms


def validate_recovery_elapsed_sec(elapsed_sec: float, max_recovery_sec: float = DEFAULT_MAX_RECOVERY_SECONDS) -> None:
    """Validates that real OperationalSessionSetup recovery completed within the contention budget."""
    if elapsed_sec > max_recovery_sec:
        raise AssertionError(
            f"OperationalSessionSetup contention recovery took {elapsed_sec:.2f}s, "
            f"exceeding budget {max_recovery_sec:.2f}s"
        )


def extract_root_pubkey_from_rcac(rcac_tlv: bytes) -> bytes:
    """Extracts the 65-byte uncompressed P-256 public key (tag 9) from a Matter TLV RCAC."""
    from matter.tlv import TLVReader

    parsed = TLVReader(rcac_tlv).get()
    cert_dict = parsed.get("Any", parsed)
    pub_key = cert_dict.get(9)
    if not isinstance(pub_key, (bytes, bytearray)) or len(pub_key) != 65 or pub_key[0] != 0x04:
        raise ValueError("Failed to extract 65-byte uncompressed P-256 public key from RCAC TLV")
    return bytes(pub_key)


class _AsyncUdpEndpoint:
    """Non-blocking asyncio UDP IPv6 endpoint avoiding blocking socket calls in coroutines."""

    def __init__(self, loop: asyncio.AbstractEventLoop):
        self._loop = loop
        self._sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
        self._sock.setblocking(False)
        self._sock.bind(("::", 0))

    async def sendto(self, data: bytes, addr: tuple[str, int]) -> None:
        await self._loop.sock_sendto(self._sock, data, addr)

    async def recv_message(self, timeout_sec: float) -> DecodedUnsecuredMessage:
        deadline = time.monotonic() + timeout_sec
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"Timed out waiting {timeout_sec:.1f}s for Matter UDP message")
            raw, _ = await asyncio.wait_for(self._loop.sock_recvfrom(self._sock, 2048), timeout=remaining)
            try:
                return decode_unsecured_message(raw)
            except ValueError:
                continue

    def close(self) -> None:
        self._sock.close()


async def _run_ip6tables_rule(action: str, port: int) -> None:
    """Adds (-I) or removes (-D) an ip6tables REJECT rule blocking eth0 UDP Matter traffic."""
    proc = await asyncio.create_subprocess_exec(
        "ip6tables",
        action,
        "OUTPUT",
        "-o",
        "eth0",
        "-p",
        "udp",
        "--dport",
        str(port),
        "-j",
        "REJECT",
        "--reject-with",
        "icmp6-adm-prohibited",
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    _, stderr = await proc.communicate()
    if proc.returncode != 0 and action == "-I":
        raise RuntimeError(f"Failed to install eth0 UDP/{port} ip6tables REJECT rule: {stderr.decode(errors='replace')}")


async def _announce_thread_mdns_loop(
    loop: asyncio.AbstractEventLoop,
    response_packet: bytes,
    stop_event: asyncio.Event,
    interval_sec: float = 0.15,
) -> None:
    """Periodically announces the target's Thread wpan0 AAAA record on eth0 mDNS for OperationalSessionSetup."""
    sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
    try:
        sock.setblocking(False)
        eth0_idx = socket.if_nametoindex("eth0")
        sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_MULTICAST_IF, struct.pack("I", eth0_idx))
        sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_MULTICAST_HOPS, 255)
        sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_MULTICAST_LOOP, 1)
        dest = (MDNS_MULTICAST_IPV6, MDNS_PORT, 0, eth0_idx)
        while not stop_event.is_set():
            await loop.sock_sendto(sock, response_packet, dest)
            try:
                await asyncio.wait_for(stop_event.wait(), timeout=interval_sec)
            except TimeoutError:
                continue
    finally:
        sock.close()


async def _send_reliable_holder_abort(
    holder: _AsyncUdpEndpoint,
    target_addr: tuple[str, int],
    *,
    exchange_id: int,
    message_counter: int,
) -> None:
    """Sends a reliable StatusReport(kFailure) abort on the holder exchange with one retry if unacked."""
    abort_payload = encode_status_report_payload(
        general_code=GENERAL_STATUS_FAILURE,
        protocol_id=STATUS_PROTOCOL_ID_SECURE_CHANNEL,
        protocol_code=PROTOCOL_CODE_INVALID_PARAM,
    )
    abort_pkt = encode_unsecured_message(
        message_counter=message_counter,
        exchange_flags=EXCHANGE_FLAG_INITIATOR | EXCHANGE_FLAG_RELIABILITY,
        opcode=MSG_TYPE_STATUS_REPORT,
        exchange_id=exchange_id,
        payload=abort_payload,
    )
    for attempt in range(2):
        await holder.sendto(abort_pkt, target_addr)
        deadline = time.monotonic() + 0.5
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            try:
                msg = await holder.recv_message(remaining)
            except TimeoutError:
                break
            if msg.exchange_id == exchange_id and msg.ack_counter == message_counter:
                return
        if attempt == 0:
            logger.info("Holder abort unacked after 0.5s; retransmitting once")


async def _send_sigma1_and_expect(
    endpoint: _AsyncUdpEndpoint,
    target_addr: tuple[str, int],
    *,
    operational_ipk: bytes,
    root_pub_key: bytes,
    fabric_id: int,
    node_id: int,
    exchange_id: int,
    session_id: int,
    message_counter: int,
    expected_opcode: int,
    timeout_sec: float = 5.0,
) -> DecodedUnsecuredMessage:
    initiator_random = secrets.token_bytes(32)
    destination_id = compute_case_destination_id(
        operational_ipk=operational_ipk,
        initiator_random=initiator_random,
        root_pub_key=root_pub_key,
        fabric_id=fabric_id,
        node_id=node_id,
    )
    sigma1_tlv = encode_case_sigma1_tlv(
        initiator_random=initiator_random,
        initiator_session_id=session_id,
        destination_id=destination_id,
        initiator_eph_pub_key=generate_ephemeral_p256_public_key(),
    )
    packet = encode_unsecured_message(
        message_counter=message_counter,
        exchange_flags=EXCHANGE_FLAG_INITIATOR | EXCHANGE_FLAG_RELIABILITY,
        opcode=MSG_TYPE_CASE_SIGMA1,
        exchange_id=exchange_id,
        payload=sigma1_tlv,
    )
    await endpoint.sendto(packet, target_addr)

    deadline = time.monotonic() + timeout_sec
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError(
                f"Timed out waiting for opcode 0x{expected_opcode:02x} on exchange 0x{exchange_id:04x}"
            )
        msg = await endpoint.recv_message(remaining)
        if msg.exchange_id != exchange_id:
            continue
        if msg.opcode == MSG_TYPE_STANDALONE_ACK:
            continue
        if msg.opcode != expected_opcode:
            raise AssertionError(
                f"Expected opcode 0x{expected_opcode:02x} on exchange 0x{exchange_id:04x}, "
                f"got 0x{msg.opcode:02x} (payload={msg.payload.hex()})"
            )
        return msg


async def run_contention_read_with_busy_gate(
    read_fn,
    *,
    busy_error_type: type[Exception],
    busy_error_code: int,
    observed_wait_ms: int,
    busy_seen: asyncio.Event,
):
    """Runs read_fn, signaling busy_seen on CHIP_ERROR_BUSY and honoring max(1.0s, minimumWaitTime)."""
    while True:
        try:
            return await read_fn()
        except busy_error_type as exc:
            if getattr(exc, "err", None) != busy_error_code:
                raise
            busy_seen.set()
            retry_delay = max(1.0, observed_wait_ms / 1000.0)
            logger.info(
                "ChipDeviceCtrl received CHIP_ERROR_BUSY (0x%08x); retrying after %.2fs",
                exc.err,
                retry_delay,
            )
            await asyncio.sleep(retry_delay)


async def run_case_busy_delay_test(
    *,
    server_ip: str,
    server_port: int,
    node_id: int,
    discriminator: int,
    setuppin: int,
    paa_trust_store_path: str,
    hold_seconds: float,
    max_recovery_seconds: float,
) -> None:
    from base import BaseTestHelper, FailIfNot

    import matter.clusters as Clusters
    from matter.exceptions import ChipStackError

    test = BaseTestHelper(
        nodeId=112233,
        paaTrustStorePath=paa_trust_store_path,
        testCommissioner=True,
    )
    dev_ctrl = test.devCtrl

    logger.info("Commissioning target node %d (discriminator=%d)", node_id, discriminator)
    FailIfNot(
        await test.TestOnNetworkCommissioning(discriminator, setuppin, node_id),
        "Failed on on-network commissioning",
    )

    # Extract commissioned fabric credentials for real CASE_Sigma1 construction.
    rcac_read = await dev_ctrl.ReadAttribute(
        node_id,
        [(0, Clusters.OperationalCredentials.Attributes.TrustedRootCertificates)],
    )
    rcac_list = rcac_read[0][Clusters.OperationalCredentials][
        Clusters.OperationalCredentials.Attributes.TrustedRootCertificates
    ]
    FailIfNot(bool(rcac_list), "TrustedRootCertificates attribute is empty")
    root_pub_key = extract_root_pubkey_from_rcac(rcac_list[0])
    fabric_id = int(dev_ctrl.fabricId)
    compressed_fabric_id = derive_compressed_fabric_id(root_pub_key, fabric_id)
    operational_ipk = derive_operational_ipk(TEST_IPK_EPOCH_KEY, compressed_fabric_id)

    # Confirm baseline BasicInformation read works before introducing contention.
    baseline_read = await dev_ctrl.ReadAttribute(
        node_id,
        [(0, Clusters.BasicInformation.Attributes.VendorName)],
    )
    baseline_vendor = baseline_read[0][Clusters.BasicInformation][
        Clusters.BasicInformation.Attributes.VendorName
    ]
    logger.info("Baseline BasicInformation.VendorName=%r", baseline_vendor)

    # Expire controller's CASE session so next ReadAttribute triggers real OperationalSessionSetup.
    dev_ctrl.ExpireSessions(node_id)

    loop = asyncio.get_running_loop()
    target_addr = (server_ip, server_port)
    holder: _AsyncUdpEndpoint | None = None
    probe: _AsyncUdpEndpoint | None = None
    read_task: asyncio.Task | None = None
    mdns_task: asyncio.Task | None = None
    mdns_stop = asyncio.Event()
    eth0_rule_installed = False
    holder_exchange_id = 0x4101
    probe_exchange_id = 0x4102

    try:
        # Force Phase 2 ChipDeviceCtrl operational CASE strictly over Thread wpan0:
        # reject eth0 UDP/5540 on MobileDevice and advertise the Thread wpan0 AAAA record via mDNS.
        await _run_ip6tables_rule("-I", server_port)
        eth0_rule_installed = True
        mdns_packet = encode_operational_mdns_response(
            compressed_fabric_id=compressed_fabric_id,
            node_id=node_id,
            thread_ip=server_ip,
            port=server_port,
        )
        mdns_task = asyncio.create_task(_announce_thread_mdns_loop(loop, mdns_packet, mdns_stop))

        holder = _AsyncUdpEndpoint(loop)
        probe = _AsyncUdpEndpoint(loop)

        # 1. Auxiliary initiator enters real CASE handshake and holds CASEServer in kSentSigma2.
        logger.info("Sending auxiliary CASE_Sigma1 over Virtual Thread to [%s]:%d", server_ip, server_port)
        sigma2 = await _send_sigma1_and_expect(
            holder,
            target_addr,
            operational_ipk=operational_ipk,
            root_pub_key=root_pub_key,
            fabric_id=fabric_id,
            node_id=node_id,
            exchange_id=holder_exchange_id,
            session_id=0x2101,
            message_counter=1000,
            expected_opcode=MSG_TYPE_CASE_SIGMA2,
            timeout_sec=5.0,
        )
        # Acknowledge Sigma2 to avoid MRP retransmission noise while holding kSentSigma2.
        ack_pkt = encode_unsecured_message(
            message_counter=1001,
            exchange_flags=EXCHANGE_FLAG_INITIATOR,
            opcode=MSG_TYPE_STANDALONE_ACK,
            exchange_id=holder_exchange_id,
            ack_counter=sigma2.message_counter,
        )
        await holder.sendto(ack_pkt, target_addr)
        logger.info("Received CASE_Sigma2 (msg_counter=%d); CASEServer held in kSentSigma2", sigma2.message_counter)

        # 2. Probe wire-level BUSY StatusReport while CASEServer is held in kSentSigma2.
        busy_msg = await _send_sigma1_and_expect(
            probe,
            target_addr,
            operational_ipk=operational_ipk,
            root_pub_key=root_pub_key,
            fabric_id=fabric_id,
            node_id=node_id,
            exchange_id=probe_exchange_id,
            session_id=0x2102,
            message_counter=2000,
            expected_opcode=MSG_TYPE_STATUS_REPORT,
            timeout_sec=5.0,
        )
        busy_report = parse_status_report(busy_msg.payload)
        logger.info(
            "Observed wire BUSY StatusReport: exchange_flags=0x%02x general=%d protocol=0x%08x code=%d wait_ms=%s",
            busy_msg.exchange_flags,
            busy_report.general_code,
            busy_report.protocol_id,
            busy_report.protocol_code,
            busy_report.minimum_wait_time_ms,
        )
        busy_validation_error: AssertionError | None = None
        try:
            busy_wait_ms = validate_busy_status_report(busy_msg)
            logger.info("Validated bounded BUSY minimumWaitTime=%dms (R=0)", busy_wait_ms)
        except AssertionError as exc:
            busy_validation_error = exc
            logger.error("BUSY StatusReport validation failed: %s", exc)

        # 3. Trigger real ChipDeviceCtrl / OperationalSessionSetup contention over Thread wpan0.
        observed_wait_ms = busy_report.minimum_wait_time_ms or 1000
        busy_seen = asyncio.Event()
        recovery_start = time.monotonic()
        read_task = asyncio.create_task(
            run_contention_read_with_busy_gate(
                lambda: dev_ctrl.ReadAttribute(
                    node_id,
                    [(0, Clusters.BasicInformation.Attributes.VendorName)],
                ),
                busy_error_type=ChipStackError,
                busy_error_code=CHIP_ERROR_BUSY,
                observed_wait_ms=observed_wait_ms,
                busy_seen=busy_seen,
            )
        )

        # Deterministically wait until ChipDeviceCtrl observes CHIP_ERROR_BUSY (proving both
        # contention and zero preemption by the wire probe), then hold briefly before aborting holder.
        busy_gate_timeout = max(hold_seconds, BUSY_WAIT_SIGNAL_TIMEOUT_SECONDS)
        try:
            await asyncio.wait_for(busy_seen.wait(), timeout=busy_gate_timeout)
        except TimeoutError as exc:
            raise AssertionError(
                f"ChipDeviceCtrl did not observe CHIP_ERROR_BUSY within {busy_gate_timeout:.2f}s"
            ) from exc

        await asyncio.sleep(POST_BUSY_HOLD_SECONDS)
        await _send_reliable_holder_abort(
            holder,
            target_addr,
            exchange_id=holder_exchange_id,
            message_counter=1002,
        )
        hold_elapsed = time.monotonic() - recovery_start
        logger.info("Released auxiliary CASE holder after %.2fs (busy_seen=True); awaiting recovery", hold_elapsed)

        try:
            recovered_read = await asyncio.wait_for(read_task, timeout=max_recovery_seconds)
        except TimeoutError as exc:
            elapsed = time.monotonic() - recovery_start
            raise AssertionError(
                f"ChipDeviceCtrl OperationalSessionSetup failed to recover within {max_recovery_seconds:.2f}s "
                f"(elapsed={elapsed:.2f}s, busy_wait_ms={observed_wait_ms})"
            ) from exc

        recovery_elapsed = time.monotonic() - recovery_start
        recovered_vendor = recovered_read[0][Clusters.BasicInformation][
            Clusters.BasicInformation.Attributes.VendorName
        ]
        peer_addr_info = dev_ctrl.GetAddressAndPort(node_id)
        logger.info(
            "ChipDeviceCtrl recovered BasicInformation.VendorName=%r in %.2fs (budget=%.2fs, peer=%s)",
            recovered_vendor,
            recovery_elapsed,
            max_recovery_seconds,
            peer_addr_info,
        )
        FailIfNot(
            recovered_vendor == baseline_vendor,
            f"Recovered VendorName {recovered_vendor!r} != baseline {baseline_vendor!r}",
        )
        if peer_addr_info is not None:
            FailIfNot(
                peer_addr_info[0] == server_ip,
                f"Expected Thread wpan0 peer address {server_ip}, got {peer_addr_info}",
            )
        validate_recovery_elapsed_sec(recovery_elapsed, max_recovery_seconds)

        if busy_validation_error is not None:
            raise busy_validation_error
    finally:
        mdns_stop.set()
        if read_task is not None and not read_task.done():
            read_task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await read_task
        if mdns_task is not None and not mdns_task.done():
            mdns_task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await mdns_task
        if eth0_rule_installed:
            await _run_ip6tables_rule("-D", server_port)
        if holder is not None:
            holder.close()
        if probe is not None:
            probe.close()


async def main() -> None:
    from base import TestTimeout
    from base import logger as base_logger

    global logger
    logger = base_logger

    opt_parser = OptionParser()
    opt_parser.add_option(
        "-t",
        "--timeout",
        action="store",
        dest="testTimeout",
        default=120,
        type="int",
        help="The program will return with timeout after specified seconds.",
        metavar="<timeout-second>",
    )
    opt_parser.add_option(
        "-a",
        "--address",
        action="store",
        dest="deviceAddress",
        default="",
        type="str",
        help="Virtual Thread IPv6 address (wpan0) of the target device.",
        metavar="<device-addr>",
    )
    opt_parser.add_option(
        "--port",
        action="store",
        dest="devicePort",
        default=CHIP_PORT,
        type="int",
        help="UDP port of the target device.",
        metavar="<port>",
    )
    opt_parser.add_option(
        "--nodeid",
        action="store",
        dest="nodeid",
        default=1,
        type="int",
        help="The Node ID issued to the device.",
        metavar="<node-id>",
    )
    opt_parser.add_option(
        "--discriminator",
        action="store",
        dest="discriminator",
        default=TEST_DISCRIMINATOR,
        type="int",
        help="Discriminator of the device.",
        metavar="<discriminator>",
    )
    opt_parser.add_option(
        "--setuppin",
        action="store",
        dest="setuppin",
        default=TEST_SETUPPIN,
        type="int",
        help="Setup PIN of the device.",
        metavar="<pin>",
    )
    opt_parser.add_option(
        "-p",
        "--paa-trust-store-path",
        action="store",
        dest="paaTrustStorePath",
        default="",
        type="str",
        help="Path that contains valid and trusted PAA Root Certificates.",
        metavar="<paa-trust-store-path>",
    )
    opt_parser.add_option(
        "--hold-seconds",
        action="store",
        dest="holdSeconds",
        default=DEFAULT_HOLD_SECONDS,
        type="float",
        help="Minimum wait timeout in seconds for the auxiliary initiator busy-seen gate.",
        metavar="<seconds>",
    )
    opt_parser.add_option(
        "--max-recovery-seconds",
        action="store",
        dest="maxRecoverySeconds",
        default=DEFAULT_MAX_RECOVERY_SECONDS,
        type="float",
        help="Maximum allowed seconds for OperationalSessionSetup contention recovery.",
        metavar="<seconds>",
    )

    options, _ = opt_parser.parse_args(sys.argv[1:])
    if not options.deviceAddress:
        raise ValueError("--address (target Virtual Thread IPv6 address) is required")

    timeout_ticker = TestTimeout(options.testTimeout)
    timeout_ticker.start()
    try:
        await run_case_busy_delay_test(
            server_ip=options.deviceAddress,
            server_port=options.devicePort,
            node_id=options.nodeid,
            discriminator=options.discriminator,
            setuppin=options.setuppin,
            paa_trust_store_path=options.paaTrustStorePath,
            hold_seconds=options.holdSeconds,
            max_recovery_seconds=options.maxRecoverySeconds,
        )
    finally:
        timeout_ticker.stop()

    logger.info("Test finished")

    # Python device controller can block on AsyncDNSResolverSockets shutdown; force clean exit.
    os._exit(0)


if __name__ == "__main__":
    from base import TestFail

    try:
        asyncio.run(main())
    except Exception as ex:
        logger.exception(ex)
        TestFail(f"Exception occurred when running tests: {ex}")
