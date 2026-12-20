#!/usr/bin/env python3
"""Copyright (c) 2026 Project CHIP Authors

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

import logging
import os
import re
import shlex
import socket
import struct
import sys
import time

from cirque.virtual_wifi.lease import get_device_wlan0_ipv4, get_device_wlan0_ipv6, wait_for_device_wlan0_ipv4
from helper.AndroidCirqueTestBase import (CHIPTOOL_LOGCAT_FILTER_CMD, DEFAULT_ANDROID_RUNNER_IMAGE, DEFAULT_BOOT_TIMEOUT_SEC,
                                          DEFAULT_CIRQUE_URL, DEFAULT_COMMISSION_TIMEOUT_SEC, ON_OFF_VALUE_RE, TOGGLE_SUCCESS_RE,
                                          AndroidCirqueTestBase, CommissioningInteractionResult, check_android_preconditions,
                                          find_nonzero_commissioning_error, ping_has_zero_packet_loss)
from helper.paths import (ARM_SYSROOT_ESC, CHIP_ALL_CLUSTERS_APP_ESC, CHIP_REPO_STR, CHIP_SILABS_LIGHTING_APP_ESC,
                          CHIP_TOOL_APK_PATH, PTY_BRIDGE_LINUX_ESC, QEMU_ARM_ESC, SILABS_PTY_UNIX_BRIDGE_ESC)

logger = logging.getLogger('AndroidBleWiFiMobileDeviceTest')
logger.setLevel(logging.INFO)

sh = logging.StreamHandler()
sh.setFormatter(logging.Formatter('%(asctime)s [%(name)s] %(levelname)s %(message)s'))
logger.addHandler(sh)

CIRQUE_URL = DEFAULT_CIRQUE_URL
TEST_WIFI_SSID = 'CHIP-VirtualWiFi-AP'
TEST_WIFI_PSK = 'ChipWiFiPassword123'
TEST_DISCRIMINATOR = 3840
TEST_SETUP_PIN = 20202021
TEST_MANUAL_CODE = '34970112332'
ANDROID_BOOT_TIMEOUT_SEC = DEFAULT_BOOT_TIMEOUT_SEC
ANDROID_COMMISSION_TIMEOUT_SEC = DEFAULT_COMMISSION_TIMEOUT_SEC
ANDROID_RUNNER_IMAGE = DEFAULT_ANDROID_RUNNER_IMAGE
SESSION_KEYLOG_DEVICE_PATH = '/tmp/matter_session_keys.log'
SESSION_KEYLOG_ENV = f'CHIP_SESSION_KEYLOG_FILE={SESSION_KEYLOG_DEVICE_PATH}'

_ping_has_zero_packet_loss = ping_has_zero_packet_loss
_find_nonzero_commissioning_error = find_nonzero_commissioning_error

# Re-export compiled patterns referenced by callers inspecting module constants.
__all__ = [
    'DEVICE_CONFIG',
    'ON_OFF_VALUE_RE',
    'TOGGLE_SUCCESS_RE',
    'TestAndroidBleWiFiMobileDevice',
]

# SIMULATION-DISCLOSURE: shims present in this test path. They provide
# transport and addressing only; every verdict below is asserted from
# CHIPEndDevice log markers and CHIPTool logcat output.
#   - Bluetooth: the guest HCI (/dev/bluetooth0) is forwarded by pty_bridge
#     over TCP to the Cirque virtual BT controller (the emulator's built-in
#     Bluetooth emulation is disabled). When /dev/virtual_bt/shared_hci.sock
#     exists, bt_tcp_to_unix_relay.py relays that TCP port to the shared
#     controller socket.
#   - Wi-Fi: the WPA2 supplicant state machine runs in the host-side Cirque
#     Wi-Fi manager; EAPOL-Key frames cross the TCP data socket to the
#     VirtualWiFiServer AP authenticator, not the container's wlan0 (see
#     cirque/virtual_wifi/docker_wifi_bridge.py SIMULATION-DISCLOSURE). The
#     emulator's Wi-Fi is bridged onto cirque_tap0.
#   - CHIPEndDevice addressing: eth0 is flushed and downed, IPv6 router
#     advertisements and autoconf are disabled at container creation via
#     wifi_accept_ra=False (with a fallback background guard loop), and
#     avahi-daemon is restricted to wlan0 over IPv4.

DEVICE_CONFIG = {
    'device0': {
        'type': 'wifi_ap',
        'base_image': '@default',
        'ssid': TEST_WIFI_SSID,
        'psk': TEST_WIFI_PSK,
        'use_virtual_wifi_tcp': True,
        'capability': ['TrafficControl'],
        'traffic_control': {'latencyMs': 10},
    },
    'device1': {
        'type': 'CHIPEndDevice',
        'base_image': '@default',
        'capability': ['Bluetooth', 'WiFi', 'TrafficControl', 'Mount'],
        'use_virtual_bt_tcp': True,
        'use_virtual_wifi_tcp': True,
        'wifi_auto_connect': False,
        'wifi_accept_ra': False,
        'docker_network': 'Ipv6',
        'traffic_control': {'latencyMs': 10},
        'mount_pairs': [[CHIP_REPO_STR, CHIP_REPO_STR]],
    },
    'device2': {
        'type': 'android_emulator',
        'base_image': ANDROID_RUNNER_IMAGE,
        'capability': ['Bluetooth', 'WiFi', 'Mount'],
        'use_virtual_bt_tcp': True,
        'use_virtual_wifi_tcp': True,
        'wifi_auto_connect': True,
        'ssid': TEST_WIFI_SSID,
        'psk': TEST_WIFI_PSK,
        'tap_interface': 'cirque_tap0',
        'avd_name': 'Pixel_6_API_34',
        'chiptool_apk': str(CHIP_TOOL_APK_PATH),
        'mount_pairs': [[CHIP_REPO_STR, CHIP_REPO_STR]],
    },
}

EXPECTED_BLE_WIFI_DEVICE_MARKERS = [
    'Got WiFi interface: wlan0',
    'GATT application registered successfully',
    'New BLE connection',
    'selected BTP version 4',
    'Receive kCHIPoBLEConnectionEstablished',
    'Commissioning completed session establishment step',
    'Received command for Endpoint=0 Cluster=0x0000_0031 Command=0x0000_0002',
    "LinuxWiFiDriver: ConnectNetwork 'CHIP-VirtualWiFi-AP'",
    "wpa_supplicant: Interface properties changed, state is 'completed'",
    'Toggle ep1 on/off from state 0 to 1',
    'Type 0001:02 (IM:ReadRequest)',
    'Type 0001:05 (IM:ReportData)',
]

EXPECTED_BLE_WIFI_SILABS_DEVICE_MARKERS = [
    'Got WiFi interface: wlan0',
    '[SILABS] =====SL-Light starting=====',
    '[SILABS-LIGHT] LED 1 state=OFF',
    '[SILABS] App Task started',
    'GATT application registered successfully',
    'New BLE connection',
    'selected BTP version 4',
    'Receive kCHIPoBLEConnectionEstablished',
    'Commissioning completed session establishment step',
    'Received command for Endpoint=0 Cluster=0x0000_0031 Command=0x0000_0002',
    "LinuxWiFiDriver: ConnectNetwork 'CHIP-VirtualWiFi-AP'",
    # Printed only after the shim reads State == 'completed' back from
    # fi.w1.wpa_supplicant1; association is additionally checked against
    # the raw EAPOL/DHCP captures in _assert_silabs_rf_captures().
    "[SILABS-WIFI] wpa_supplicant State='completed' (read over D-Bus)",
    '[SILABS] Commissioning complete event received',
    'Toggle ep1 on/off from state 0 to 1',
    'Cluster callback: 0x0000_0006',
    '[SILABS-LIGHT] LED 1 state=ON',
    'Type 0001:02 (IM:ReadRequest)',
    'Type 0001:05 (IM:ReportData)',
]


def _dhcp_ack_mac_for_ip(dhcp_pcap: str, target_ip: str) -> bytes | None:
    """Returns the 6-byte client MAC (chaddr) from a DHCPACK for target_ip."""
    from cirque.pcap.oracles import DLT_EN10MB, iter_pcap_records  # pylint: disable=import-outside-toplevel
    for linktype, frame in iter_pcap_records(dhcp_pcap):
        if linktype != DLT_EN10MB or len(frame) < 14 + 20 + 8 + 240:
            continue
        if frame[12:14] != b'\x08\x00':
            continue
        ip = frame[14:]
        if (ip[0] >> 4) != 4 or ip[9] != 17:
            continue
        ihl = (ip[0] & 0x0F) * 4
        udp = ip[ihl:]
        if len(udp) < 8 + 240:
            continue
        sport, dport = struct.unpack('!HH', udp[:4])
        if sport != 67 or dport != 68:
            continue
        payload = udp[8:]
        if payload[236:240] != b'\x63\x82\x53\x63':
            continue
        opts = payload[240:]
        i = 0
        msg_type = None
        while i < len(opts) and opts[i] != 0xFF:
            if opts[i] == 0x00:
                i += 1
                continue
            if i + 1 >= len(opts):
                break
            code, length = opts[i], opts[i + 1]
            if code == 53 and length == 1 and i + 2 < len(opts):
                msg_type = opts[i + 2]
            i += 2 + length
        if msg_type == 5 and socket.inet_ntoa(payload[16:20]) == target_ip:
            return payload[28:34]
    return None


def _wpa2_4way_messages_for_station(ap_pcap: str, sta_mac: bytes) -> set[int]:
    """Returns the set of WPA2 4-way handshake message numbers {1..4} for sta_mac."""
    from cirque.pcap.oracles import DLT_EN10MB, iter_pcap_records  # pylint: disable=import-outside-toplevel
    seen: set[int] = set()
    for linktype, frame in iter_pcap_records(ap_pcap):
        if linktype != DLT_EN10MB or len(frame) < 14 + 4 + 3:
            continue
        if frame[12:14] != b'\x88\x8e':
            continue
        dst_mac = frame[0:6]
        src_mac = frame[6:12]
        if sta_mac not in (dst_mac, src_mac):
            continue
        eapol = frame[14:]
        if eapol[1] != 0x03:  # EAPOL-Key
            continue
        if eapol[4] != 0x02:  # RSN (IEEE 802.11i)
            continue
        key_info = struct.unpack('!H', eapol[5:7])[0]
        is_pairwise = bool(key_info & 0x0008)
        install = bool(key_info & 0x0040)
        key_ack = bool(key_info & 0x0080)
        key_mic = bool(key_info & 0x0100)
        secure = bool(key_info & 0x0200)
        if not is_pairwise:
            continue
        if key_ack and not key_mic and not install and not secure and dst_mac == sta_mac:
            seen.add(1)
        elif not key_ack and key_mic and not install and not secure and src_mac == sta_mac:
            seen.add(2)
        elif key_ack and key_mic and install and secure and dst_mac == sta_mac:
            seen.add(3)
        elif not key_ack and key_mic and not install and secure and src_mac == sta_mac:
            seen.add(4)
    return seen


def _check_android_preconditions() -> bool:
    return check_android_preconditions(ANDROID_RUNNER_IMAGE)


class TestAndroidBleWiFiMobileDevice(AndroidCirqueTestBase):

    ONOFF_LOGCAT_CMD = CHIPTOOL_LOGCAT_FILTER_CMD

    def __init__(self, device_config=None, end_device_app=None):
        super().__init__(CIRQUE_URL, DEVICE_CONFIG if device_config is None else device_config)
        self.logger = logger
        self.end_device_app = (
            end_device_app
            or os.environ.get('CIRQUE_END_DEVICE_APP', 'all-clusters')
        )

    def _is_silabs_lighting_app(self) -> bool:
        return self.end_device_app in (
            'silabs-lighting',
            'chip-silabs-lighting-app',
        )

    def _get_end_device_binary_esc(self) -> str:
        if self._is_silabs_lighting_app():
            return CHIP_SILABS_LIGHTING_APP_ESC
        return CHIP_ALL_CLUSTERS_APP_ESC

    def _check_preconditions(self) -> bool:
        return _check_android_preconditions()

    def test_routine(self):
        self.run_android_ble_wifi_commissioning_test()

    def _isolate_eth0_and_start_avahi(self, req_device_id, server_ids):
        del req_device_id
        self.logger.info('Isolating eth0 on CHIPEndDevice and restricting avahi-daemon to wlan0')
        for server_id in server_ids:
            self._isolate_eth0(server_id)
            ra_loop = (
                'while sleep 2; do'
                ' read -r ra < /proc/sys/net/ipv6/conf/wlan0/accept_ra 2>/dev/null || ra=;'
                ' if [ "$ra" != "0" ]; then'
                ' sysctl -w net.ipv6.conf.wlan0.accept_ra=0 net.ipv6.conf.wlan0.autoconf=0 >/dev/null 2>&1 || true;'
                ' fi;'
                ' if ip -6 addr show dev wlan0 scope global 2>/dev/null | grep -q inet6; then'
                ' ip -6 addr flush dev wlan0 scope global 2>/dev/null || true;'
                ' fi; done'
            )
            ra_outer = (
                'kill $(cat /tmp/wlan0_ra_guard.pid 2>/dev/null) 2>/dev/null || true;'
                ' sysctl -w net.ipv6.conf.vwifi_phy.disable_ipv6=1 >/dev/null 2>&1 || true;'
                ' sysctl -w net.ipv6.conf.default.accept_ra=0 net.ipv6.conf.default.autoconf=0'
                ' net.ipv6.conf.wlan0.accept_ra=0 net.ipv6.conf.wlan0.autoconf=0 >/dev/null 2>&1 || true;'
                ' ip -6 addr flush dev wlan0 scope global 2>/dev/null || true;'
                ' ip addr flush dev vwifi_phy 2>/dev/null || true;'
                f' nohup sh -c {shlex.quote(ra_loop)} >/dev/null 2>&1 & echo $! > /tmp/wlan0_ra_guard.pid'
            )
            self.execute_device_cmd(server_id, f'sh -c {shlex.quote(ra_outer)}')
            if self._is_silabs_lighting_app():
                self.execute_device_cmd(
                    server_id,
                    'sh -c "service dbus start 2>/dev/null || true;'
                    ' service avahi-daemon stop 2>/dev/null || true;'
                    ' killall -9 avahi-daemon 2>/dev/null || true"',
                )
            else:
                self.execute_device_cmd(
                    server_id,
                    'sh -c "sed -i \'s/.*allow-interfaces=.*/allow-interfaces=wlan0/;'
                    ' s/.*use-ipv6=.*/use-ipv6=no/\' /etc/avahi/avahi-daemon.conf 2>/dev/null || true;'
                    ' service dbus start 2>/dev/null || true;'
                    ' service avahi-daemon restart 2>/dev/null || avahi-daemon -D 2>/dev/null || true"',
                )

    def _start_wifi_end_devices(self, server_devices, host_libs_dir):
        self._ensure_host_runtime_libs()
        app_binary_esc = self._get_end_device_binary_esc()
        app_label = 'chip-silabs-lighting-app' if self._is_silabs_lighting_app() else 'chip-all-clusters-app'
        gdb_wrapper = (
            'gdb -batch -return-child-result -q -ex "set pagination off"'
            ' -ex run -ex "thread apply all bt" --args'
        )
        for device in server_devices:
            server_id = device['id']
            ble_adapt_id = self._extract_hci_index(device, default_index=1)
            self.logger.info(
                'Starting %s on CHIPEndDevice %s with --wifi --ble-controller %d --discriminator %d',
                app_label,
                self.get_device_pretty_id(server_id),
                ble_adapt_id,
                TEST_DISCRIMINATOR,
            )
            if self._is_silabs_lighting_app():
                desc = device.get('description', {}) if isinstance(device, dict) else {}
                self._silabs_ble_adapt = (
                    str(desc.get('ble_adapt') or f'hci{ble_adapt_id}')
                    if isinstance(desc, dict)
                    else f'hci{ble_adapt_id}'
                )
                hci_port = 23458
                try:
                    bt_info = self.query_api('virtual_bt_info')
                    if isinstance(bt_info, dict):
                        hci_port = int(bt_info.get('hci_port', 23458) or 23458)
                except Exception as exc:  # pylint: disable=broad-except
                    self.logger.warning(
                        'virtual_bt_info lookup failed (%s); using hci_port=%d',
                        exc,
                        hci_port,
                    )
                silabs_bt_prep_script = (
                    f': > {SESSION_KEYLOG_DEVICE_PATH};'
                    ' if [ -f /tmp/silabs_pty_bridge.pid ]; then'
                    ' kill -9 $(cat /tmp/silabs_pty_bridge.pid) 2>/dev/null || true;'
                    ' rm -f /tmp/silabs_pty_bridge.pid; fi;'
                    ' rm -f /dev/ttySilabsBT0;'
                    ' if [ -S /dev/virtual_bt/hci_bridge.sock ]; then'
                    f' nohup python3 {SILABS_PTY_UNIX_BRIDGE_ESC} /dev/ttySilabsBT0'
                    ' /dev/virtual_bt/hci_bridge.sock >/tmp/silabs_pty_bridge.log 2>&1'
                    ' < /dev/null & echo $! > /tmp/silabs_pty_bridge.pid;'
                    ' elif [ -S /dev/virtual_bt/shared_hci.sock -a -f'
                    ' /dev/virtual_bt/bin/bt_tcp_to_unix_relay.py ]; then'
                    ' nohup python3 /dev/virtual_bt/bin/bt_tcp_to_unix_relay.py'
                    f' {hci_port} /dev/virtual_bt/shared_hci.sock'
                    ' >/tmp/silabs_bt_relay.log 2>&1 < /dev/null & sleep 0.3;'
                    f' nohup {PTY_BRIDGE_LINUX_ESC} /dev/ttySilabsBT0 127.0.0.1'
                    f' {hci_port} silabs_hci0 >/tmp/silabs_pty_bridge.log 2>&1'
                    ' < /dev/null & echo $! > /tmp/silabs_pty_bridge.pid;'
                    ' else'
                    f' nohup {PTY_BRIDGE_LINUX_ESC} /dev/ttySilabsBT0 127.0.0.1'
                    f' {hci_port} silabs_hci0 >/tmp/silabs_pty_bridge.log 2>&1'
                    ' < /dev/null & echo $! > /tmp/silabs_pty_bridge.pid;'
                    ' fi;'
                    ' for _i in 1 2 3 4 5 6 7 8 9 10 11 12; do'
                    ' [ -e /dev/ttySilabsBT0 ] && break; sleep 0.25; done;'
                    ' [ -e /dev/ttySilabsBT0 ]'
                    ' && kill -0 "$(cat /tmp/silabs_pty_bridge.pid 2>/dev/null)" 2>/dev/null'
                    ' && chmod 666 /dev/ttySilabsBT0'
                )
                silabs_bt_prep_cmd = f'sh -c {shlex.quote(silabs_bt_prep_script)}'
                prep_res = self.execute_device_cmd(server_id, silabs_bt_prep_cmd)
                if isinstance(prep_res, dict) and 'return_code' in prep_res:
                    self.assertEqual(
                        int(prep_res['return_code']),
                        0,
                        f'Silabs BT PTY bridge setup failed (rc={prep_res["return_code"]}):'
                        f' {prep_res.get("output", "")}',
                    )
                self.execute_device_cmd(
                    server_id,
                    f'CHIPCirqueDaemon.py -- run env {SESSION_KEYLOG_ENV}'
                    f' {QEMU_ARM_ESC} -L {ARM_SYSROOT_ESC}'
                    f' {app_binary_esc} --wifi --ble-controller'
                    f' {ble_adapt_id} --discriminator {TEST_DISCRIMINATOR}',
                )
            else:
                self.execute_device_cmd(
                    server_id,
                    f'CHIPCirqueDaemon.py -- run env LD_LIBRARY_PATH={host_libs_dir} {gdb_wrapper}'
                    f' {app_binary_esc} --wifi --ble-controller {ble_adapt_id}'
                    f' --discriminator {TEST_DISCRIMINATOR}',
                )

    def _commission_wifi_via_rest(self, req_device_id: str) -> tuple[bool, bool]:
        return self._try_rest_commission_chiptool(
            req_device_id,
            '1_ble_wifi_commissioning.mp4',
            {
                'network_type': 'wifi',
                'ssid': TEST_WIFI_SSID,
                'psk': TEST_WIFI_PSK,
                'timeout': ANDROID_COMMISSION_TIMEOUT_SEC,
            },
        )

    @staticmethod
    def _build_wifi_intent_cmd(ssid: str = TEST_WIFI_SSID, psk: str = TEST_WIFI_PSK) -> str:
        parts = [
            'adb shell am start',
            '-a com.google.chip.chiptool.action.COMMISSION_BLE_WIFI',
            f'--ei discriminator {TEST_DISCRIMINATOR}',
            f'--el setupPinCode {TEST_SETUP_PIN}',
            f'--es wifiSsid {shlex.quote(shlex.quote(ssid))}',
            f'--es wifiPassword {shlex.quote(shlex.quote(psk))}',
            '-n com.google.chip.chiptool/.CHIPToolActivity',
        ]
        return ' '.join(parts)

    def _commission_wifi_via_intent(self, req_device_id: str) -> bool:
        self._start_ui_video(req_device_id, '1_ble_wifi_commissioning.mp4')
        try:
            self.execute_device_cmd(req_device_id, 'adb shell am force-stop com.google.chip.chiptool')
            time.sleep(0.5)
            self.execute_device_cmd(req_device_id, 'adb logcat -c')
            self.run_checked_device_cmd(
                req_device_id,
                self._build_wifi_intent_cmd(TEST_WIFI_SSID, TEST_WIFI_PSK),
                'Launch CHIPTool BLE-WiFi commissioning intent',
            )
            self.logger.info('Polling adb logcat for commissioning completion...')
            comm_success = self._poll_commissioning_logcat(
                req_device_id, timeout_sec=ANDROID_COMMISSION_TIMEOUT_SEC
            )
            self.assertTrue(comm_success, 'CHIPTool commissioning failed to complete within timeout')
            return comm_success
        finally:
            self._stop_ui_video(req_device_id)

    def _commission_and_interact_chiptool(
        self, req_device_id, server_ids=None
    ) -> CommissioningInteractionResult:
        self.logger.info('Driving CHIPTool commissioning over BLE + Wi-Fi')
        commissioned_via_rest, rest_endpoint_available = self._commission_wifi_via_rest(req_device_id)
        if rest_endpoint_available:
            self.assertTrue(
                commissioned_via_rest,
                'CHIPTool commissioning via REST API failed to complete within timeout',
            )

        comm_ok = commissioned_via_rest
        if not comm_ok and not rest_endpoint_available:
            comm_ok = self._commission_wifi_via_intent(req_device_id)

        if server_ids:
            wait_for_device_wlan0_ipv4(self, server_ids[0], timeout_s=15.0)
            v6_addrs = get_device_wlan0_ipv6(self, server_ids[0])
            self.logger.info('CHIPEndDevice wlan0 IPv6 addresses after commissioning: %s', v6_addrs)

        toggle_read = self._interact_onoff_with_ui_fallback(req_device_id)
        return CommissioningInteractionResult(
            commissioned=comm_ok,
            toggled=toggle_read.toggle_ok,
            read_verified=toggle_read.read_ok,
            commissioning_marker_observed=getattr(self, '_commissioning_marker_observed', False),
            commissioning_error_observed=getattr(self, '_commissioning_error_observed', None),
        )

    def _assert_ble_wifi_device_logs(self, server_ids):
        expected_markers = (
            EXPECTED_BLE_WIFI_SILABS_DEVICE_MARKERS
            if self._is_silabs_lighting_app()
            else EXPECTED_BLE_WIFI_DEVICE_MARKERS
        )
        for device_id in server_ids:
            end_device_log = self.get_device_log(device_id).decode('utf-8', errors='replace')
            self.logger.info(
                '===== CHIPEndDevice (%s) Log =====\n%s',
                self.get_device_pretty_id(device_id),
                end_device_log,
            )
            self.assertTrue(
                self.sequenceMatch(end_device_log, expected_markers),
                'CHIPEndDevice log is missing expected BLE + wpa_supplicant + OnOff sequence markers',
            )

    def _verify_guest_wlan0_ping(self, req_device_id: str, server_id: str) -> str:
        dev_ip = wait_for_device_wlan0_ipv4(self, server_id)
        self.assertTrue(
            bool(dev_ip and dev_ip.startswith('10.0.1.')),
            f'Invalid end device IP on wlan0: {dev_ip}',
        )
        guest_addr_out = self._cmd_output_str(self.execute_device_cmd(req_device_id, 'adb shell ip -4 addr show dev wlan0'))
        guest_ip_match = re.search(r'inet\s+(\d+\.\d+\.\d+\.\d+)', guest_addr_out)
        if guest_ip_match:
            self.assertTrue(
                dev_ip != guest_ip_match.group(1),
                f'CHIPEndDevice leased the emulator controller wlan0 address {dev_ip}',
            )
        ping_res = self.execute_device_cmd(req_device_id, f'adb shell ping -I wlan0 -c 2 {dev_ip}')
        ping_out = self._cmd_output_str(ping_res)
        ping_rc = ping_res.get('return_code') if isinstance(ping_res, dict) else None
        self.logger.info('Ping output from Android wlan0 -> %s (rc=%s):\n%s', dev_ip, ping_rc, ping_out)
        self.assertTrue(
            _ping_has_zero_packet_loss(ping_res),
            f'Expected 0% packet loss ping from guest wlan0 to CHIPEndDevice (rc={ping_rc}): {ping_out}',
        )
        return dev_ip

    def _assert_silabs_rf_captures(self, dev_ip: str) -> None:
        """Asserts BLE and Wi-Fi milestones against the virtual-medium pcaps."""
        from cirque.pcap.oracles import (dhcp_ack_addresses, eapol_frame_count,  # pylint: disable=import-outside-toplevel
                                         hci_le_connection_complete_handles)

        pcap_dir = os.environ.get('CIRQUE_PCAP_DIR') or os.environ.get('DEVICE_LOG_DIR')
        self.assertTrue(
            bool(pcap_dir) and os.path.isdir(pcap_dir),
            'CIRQUE_PCAP_DIR is not set or missing; cannot verify RF captures',
        )
        ble_adapt = getattr(self, '_silabs_ble_adapt', 'hci0')
        hci_candidates = [
            os.path.join(pcap_dir, 'bt_hci_silabs_hci0.pcap'),
            os.path.join(pcap_dir, f'bt_hci_{ble_adapt}.pcap'),
        ]
        existing_hci_pcaps = [p for p in hci_candidates if os.path.isfile(p)]
        dhcp_pcap = os.path.join(pcap_dir, 'wifi_dhcp_server.pcap')
        ap_pcap = os.path.join(pcap_dir, 'wifi_ap.pcap')
        self.assertTrue(
            bool(existing_hci_pcaps),
            f'Missing HCI capture; checked {hci_candidates}',
        )
        for path in (dhcp_pcap, ap_pcap):
            self.assertTrue(os.path.isfile(path), f'Missing capture: {path}')

        conn_handles = []
        for hci_pcap in existing_hci_pcaps:
            conn_handles.extend(hci_le_connection_complete_handles(hci_pcap))
        self.logger.info('Silabs HCI LE Connection Complete handles: %s', conn_handles)
        self.assertTrue(
            bool(conn_handles),
            f'No successful LE Connection Complete in {existing_hci_pcaps}',
        )

        acks = dhcp_ack_addresses(dhcp_pcap)
        self.logger.info('DHCPACK yiaddr in wifi_dhcp_server.pcap: %s', acks)
        self.assertTrue(
            dev_ip in acks,
            f'No DHCPACK for the end-device address {dev_ip} in wifi_dhcp_server.pcap',
        )
        dut_mac = _dhcp_ack_mac_for_ip(dhcp_pcap, dev_ip)
        self.assertTrue(
            dut_mac is not None,
            f'Could not extract DUT MAC from DHCPACK for {dev_ip} in wifi_dhcp_server.pcap',
        )

        eapol = eapol_frame_count(ap_pcap)
        eapol_msgs = _wpa2_4way_messages_for_station(ap_pcap, dut_mac)
        self.logger.info(
            'EAPOL frames in wifi_ap.pcap: %d; DUT (%s) WPA2 4-way msgs: %s',
            eapol,
            dut_mac.hex(':'),
            sorted(eapol_msgs),
        )
        self.assertEqual(
            eapol_msgs,
            {1, 2, 3, 4},
            f'wifi_ap.pcap is missing complete WPA2 4-way handshake for DUT'
            f' {dut_mac.hex(":")} (observed messages: {sorted(eapol_msgs)})',
        )

    def run_android_ble_wifi_commissioning_test(self):
        server_devices = [d for d in self.non_ap_devices if d['type'] == 'CHIPEndDevice']
        req_devices = [d for d in self.non_ap_devices if d['type'] == 'android_emulator']
        if not server_devices:
            raise RuntimeError("Required 'CHIPEndDevice' node not found in topology")
        if not req_devices:
            raise RuntimeError("Required controller device 'android_emulator' not found in topology")
        server_ids = [d['id'] for d in server_devices]
        req_device_id = req_devices[0]['id']
        host_libs_dir = shlex.quote(f'{CHIP_REPO_STR}/out/host_libs')

        self._setup_android_emulator_node(req_device_id, boot_timeout_sec=ANDROID_BOOT_TIMEOUT_SEC)
        self._isolate_eth0_and_start_avahi(req_device_id, server_ids)
        for server_id in server_ids:
            pre_ip = get_device_wlan0_ipv4(self, server_id)
            self.assertTrue(
                pre_ip is None,
                f'CHIPEndDevice {server_id} already has wlan0 IP {pre_ip} before BLE provisioning',
            )
        self._start_wifi_end_devices(server_devices, host_libs_dir)
        self.assertTrue(
            self.wait_for_device_output(server_ids[0], 'GATT application registered', timeout=15),
            'CHIPEndDevice failed to register GATT application',
        )

        interaction = self._commission_and_interact_chiptool(req_device_id, server_ids=server_ids)
        self._assert_chiptool_logcat_oracles(req_device_id, interaction)
        self._assert_ble_wifi_device_logs(server_ids)
        dev_ip = self._verify_guest_wlan0_ping(req_device_id, server_ids[0])
        self._assert_eth0_isolated(server_ids)
        self._assert_emulator_radio_path(req_device_id)
        if self._is_silabs_lighting_app():
            self._assert_silabs_rf_captures(dev_ip)


if __name__ == '__main__':
    sys.exit(TestAndroidBleWiFiMobileDevice(DEVICE_CONFIG).run_test())
