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

import http.server
import importlib.util
import io
import itertools
import logging
import os
import re
import shlex
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from dataclasses import FrozenInstanceError, dataclass
from unittest import mock

import requests
import urllib3

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))


@dataclass(frozen=True, slots=True)
class _UdpEndpoint:
    """Test packet endpoint descriptor for synthetic Ethernet IPv4 UDP frames."""

    mac: str
    ip: str
    port: int

    def mac_bytes(self) -> bytes:
        return bytes.fromhex(self.mac.replace(':', ''))

    def ipv4_bytes(self) -> bytes:
        return socket.inet_aton(self.ip)


def _encode_dns_labels(name: str) -> bytes:
    out = bytearray()
    for label in name.strip('.').split('.'):
        raw = label.encode('ascii')
        out.append(len(raw))
        out.extend(raw)
    out.append(0)
    return bytes(out)


def _build_ipv4_udp_eth_frame(
    src: _UdpEndpoint,
    dst: _UdpEndpoint,
    payload: bytes,
) -> bytes:
    eth = dst.mac_bytes() + src.mac_bytes() + struct.pack('!H', 0x0800)
    udp_len = 8 + len(payload)
    ip_hdr = struct.pack(
        '!BBHHHBBH4s4s',
        0x45,
        0,
        20 + udp_len,
        0,
        0,
        64,
        17,
        0,
        src.ipv4_bytes(),
        dst.ipv4_bytes(),
    )
    udp_hdr = struct.pack('!HHHH', src.port, dst.port, udp_len, 0)
    return eth + ip_hdr + udp_hdr + payload


def _build_compressed_matterd_ptr_dns(ttl: int = 120) -> bytes:
    service_owner = _encode_dns_labels('_matterd._udp.local')
    compressed_target = b'\x02TV\xc0\x0c'
    return (
        struct.pack('!HHHHHH', 0, 0x8400, 0, 1, 0, 0)
        + service_owner
        + struct.pack('!HHIH', 12, 0x8001, ttl, len(compressed_target))
        + compressed_target
    )


def _write_pcap(frames: list[bytes]) -> str:
    fd, path = tempfile.mkstemp(suffix='.pcap')
    with os.fdopen(fd, 'wb') as fp:
        fp.write(struct.pack('<IHHiIII', 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
        for idx, frame in enumerate(frames):
            fp.write(struct.pack('<IIII', idx + 1, 0, len(frame), len(frame)))
            fp.write(frame)
    return path


def _load_real_chip_test_base():
    """Loads helper/CHIPTestBase.py directly from disk."""
    spec = importlib.util.spec_from_file_location(
        'real_helper_CHIPTestBase',
        os.path.join(SCRIPT_DIR, 'helper', 'CHIPTestBase.py'),
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _make_fake_chip_test_base() -> types.ModuleType:
    chip_test_base = types.ModuleType('helper.CHIPTestBase')

    class _FakeCHIPVirtualHome:
        default_base_image = 'project-chip/chip-cirque-device-base'

        def __init__(self, *args, **kwargs):
            del args, kwargs
            self.home_id = 'home-1'

        def get_device_pretty_id(self, dev_id):
            return str(dev_id)

        def run_checked_device_cmd(self, device_id, command, description):
            ret = self.execute_device_cmd(device_id, command)
            self.assertEqual(str(ret.get('return_code')), '0', description)
            return ret

        def assertTrue(self, expr, msg=None):
            if expr is not True:
                raise AssertionError(msg or f'Expected True, got {expr!r}')

        def assertEqual(self, a, b, msg=None):
            if a != b:
                raise AssertionError(msg or f'{a!r} != {b!r}')

    chip_test_base.CHIPVirtualHome = _FakeCHIPVirtualHome
    chip_test_base.REQUEST_TIMEOUT_SEC = 600
    chip_test_base.DESTROY_HOME_TIMEOUT_SEC = 10
    chip_test_base.TestResult = types.SimpleNamespace(OK=0, TEST_FAILURE=1)
    return chip_test_base


def _load_cirque_test_module(module_name: str, filename: str, chip_test_base=None, diag_fn=None):
    """Loads a linux-cirque Android test module without a live Cirque server."""
    if SCRIPT_DIR not in sys.path:
        sys.path.insert(0, SCRIPT_DIR)

    android_diag = types.ModuleType('cirque.nodes.android_diagnostics')
    android_diag.save_android_emulator_diagnostics = (
        diag_fn if diag_fn is not None else (lambda *args, **kwargs: None)
    )
    android_docker = types.ModuleType('cirque.nodes.androiddockernode')
    android_docker.UiAutomatorHelper = types.SimpleNamespace(
        get_element_center=lambda _xml, resource_id=None, text=None: (100, 200)
    )
    vwifi_lease = types.ModuleType('cirque.virtual_wifi.lease')
    vwifi_lease.get_device_wlan0_ipv4 = lambda *args, **kwargs: None
    vwifi_lease.wait_for_device_wlan0_ipv4 = lambda *args, **kwargs: '10.0.1.2'
    vwifi_lease.get_device_wlan0_ipv6 = lambda *args, **kwargs: []

    helper_pkg = types.ModuleType('helper')
    helper_pkg.__path__ = [os.path.join(SCRIPT_DIR, 'helper')]
    stubs = {
        'cirque': types.ModuleType('cirque'),
        'cirque.nodes': types.ModuleType('cirque.nodes'),
        'cirque.nodes.android_diagnostics': android_diag,
        'cirque.nodes.androiddockernode': android_docker,
        'cirque.virtual_wifi': types.ModuleType('cirque.virtual_wifi'),
        'cirque.virtual_wifi.lease': vwifi_lease,
        'helper': helper_pkg,
        'helper.CHIPTestBase': chip_test_base or _make_fake_chip_test_base(),
    }
    path = os.path.join(SCRIPT_DIR, filename)
    with mock.patch.dict(sys.modules, stubs):
        sys.modules.pop('helper.AndroidCirqueTestBase', None)
        spec = importlib.util.spec_from_file_location(module_name, path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module


THREAD_MOD = _load_cirque_test_module(
    'AndroidBleThreadMobileDeviceTest_under_test',
    'AndroidBleThreadMobileDeviceTest.py',
)
WIFI_MOD = _load_cirque_test_module(
    'AndroidBleWiFiMobileDeviceTest_under_test',
    'AndroidBleWiFiMobileDeviceTest.py',
)
CASTING_MOD = _load_cirque_test_module(
    'AndroidTvCastingTest_under_test',
    'AndroidTvCastingTest.py',
)
BASE_MOD = _load_cirque_test_module(
    'AndroidCirqueTestBase_under_test',
    os.path.join('helper', 'AndroidCirqueTestBase.py'),
)


class LogcatAndOracleParserTest(unittest.TestCase):
    """Tests CHIPTool logcat completion and error parsing helpers."""

    def test_has_commissioning_complete_marker_accepts_zero_code_and_rejects_stale(self):
        has_done = BASE_MOD.has_commissioning_complete_marker
        self.assertTrue(has_done('I ChipTool: Device commissioning completed with success'))
        self.assertTrue(has_done('I DeviceProvisioningFragment: onCommissioningComplete errorCode=0'))
        self.assertTrue(has_done('I CHIPToolActivity: Commissioning completed with code 0'))
        self.assertFalse(has_done(''))
        self.assertFalse(has_done('D DeviceProvisioningFragment: Ignoring stale onCommissioningComplete'))
        self.assertFalse(has_done('I DeviceProvisioningFragment: onCommissioningComplete errorCode=50'))

    def test_find_nonzero_commissioning_error_detects_failures_only(self):
        find_err = BASE_MOD.find_nonzero_commissioning_error
        self.assertIsNone(find_err('I DeviceProvisioningFragment: onCommissioningComplete errorCode=0'))
        self.assertIsNone(find_err('I ChipTool: Device commissioning completed with success'))
        self.assertIsNotNone(find_err('E DeviceProvisioningFragment: onPairingComplete: 50'))
        self.assertIsNotNone(find_err('E CHIPToolActivity: onCommissioningComplete errorCode=11'))

    def test_assert_chiptool_logcat_oracles_requires_positive_completion_marker(self):
        suite = THREAD_MOD.TestAndroidBleThreadMobileDevice()
        suite.logger = logging.getLogger('test_logcat_oracles')
        interaction = BASE_MOD.CommissioningInteractionResult(
            commissioned=True,
            toggled=True,
            read_verified=True,
        )

        # Empty logcat must fail even when no non-zero error appears.
        suite.execute_device_cmd = mock.MagicMock(return_value={'return_code': '0', 'output': ''})
        with self.assertRaises(AssertionError):
            suite._assert_chiptool_logcat_oracles('emu-1', interaction)

        # Stale-only onCommissioningComplete line must also fail.
        suite.execute_device_cmd = mock.MagicMock(
            return_value={
                'return_code': '0',
                'output': 'D DeviceProvisioningFragment: Ignoring stale onCommissioningComplete\n',
            }
        )
        with self.assertRaises(AssertionError):
            suite._assert_chiptool_logcat_oracles('emu-1', interaction)

        # Explicit zero-code completion line with no non-zero error passes.
        suite.execute_device_cmd = mock.MagicMock(
            return_value={
                'return_code': '0',
                'output': 'I ChipTool: Device commissioning completed with success\n',
            }
        )
        suite._assert_chiptool_logcat_oracles('emu-1', interaction)

        # Non-zero error alongside a success line must still fail.
        suite.execute_device_cmd = mock.MagicMock(
            return_value={
                'return_code': '0',
                'output': (
                    'I ChipTool: Device commissioning completed with success\n'
                    'E DeviceProvisioningFragment: onCommissioningComplete errorCode=50\n'
                ),
            }
        )
        with self.assertRaises(AssertionError):
            suite._assert_chiptool_logcat_oracles('emu-1', interaction)

    def test_assert_eth0_isolated_and_logcat_oracles_use_checked_commands(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_checked_oracles')

        harness.execute_device_cmd = lambda _d, c: (
            {'return_code': '1', 'output': ''} if 'addr show' in c else {'return_code': '0', 'output': '0x1002\n'}
        )
        with self.assertRaises(AssertionError):
            harness._assert_eth0_isolated(['dev1'])

        harness.execute_device_cmd = lambda _d, c: (
            {'return_code': '0', 'output': ''} if 'addr show' in c else {'return_code': '0', 'output': ''}
        )
        with self.assertRaises(AssertionError):
            harness._assert_eth0_isolated(['dev1'])

        harness.execute_device_cmd = lambda _d, c: (
            {'return_code': '0', 'output': ''} if 'addr show' in c else {'return_code': '1', 'output': ''}
        )
        with self.assertRaises(AssertionError):
            harness._assert_eth0_isolated(['dev1'])

        passed = BASE_MOD.CommissioningInteractionResult(commissioned=True, toggled=True, read_verified=True)
        harness.execute_device_cmd = lambda _d, _c: {'return_code': '124', 'output': ''}
        with self.assertRaises(AssertionError):
            harness._assert_chiptool_logcat_oracles('emu1', passed)

        # Non-zero exit code with an otherwise valid completion marker must still fail.
        harness.execute_device_cmd = lambda _d, _c: {
            'return_code': '124',
            'output': 'I ChipTool: Device commissioning completed with success\n',
        }
        with self.assertRaises(AssertionError):
            harness._assert_chiptool_logcat_oracles('emu1', passed)

    def test_assert_chiptool_logcat_oracles_accepts_attempt_marker_when_logcat_wraps(self):
        suite = THREAD_MOD.TestAndroidBleThreadMobileDevice()
        suite.logger = logging.getLogger('test_rotated_marker')
        suite.execute_device_cmd = mock.MagicMock(
            return_value={'return_code': '0', 'output': 'I OnOffClientFragment: Toggle command success\n'}
        )

        # When commissioning observed the zero-code marker, final logcat wrap does not fail.
        observed_interaction = BASE_MOD.CommissioningInteractionResult(
            commissioned=True,
            toggled=True,
            read_verified=True,
            commissioning_marker_observed=True,
        )
        suite._assert_chiptool_logcat_oracles('emu-1', observed_interaction)

        # Non-zero errors in the final logcat must still fail even if marker was observed earlier.
        suite.execute_device_cmd = mock.MagicMock(
            return_value={'return_code': '0', 'output': 'E CHIPToolActivity: onCommissioningComplete errorCode=11\n'}
        )
        with self.assertRaises(AssertionError):
            suite._assert_chiptool_logcat_oracles('emu-1', observed_interaction)

        # ADB commissioning polls logcat and propagates commissioning_marker_observed=True.
        suite._commission_thread_via_rest = mock.MagicMock(return_value=(False, False))
        suite._interact_onoff_with_ui_fallback = mock.MagicMock(
            return_value=BASE_MOD.ToggleReadResult(toggle_ok=True, read_ok=True)
        )
        suite.execute_device_cmd = mock.MagicMock(
            side_effect=lambda _d, c: {
                'return_code': '0',
                'output': 'I ChipTool: Device commissioning completed with success\n' if 'logcat -d' in c else '',
            }
        )
        with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'intent'), mock.patch.object(
            THREAD_MOD.time, 'sleep'
        ), mock.patch.object(BASE_MOD.time, 'sleep'), mock.patch.object(suite, '_start_ui_video'), mock.patch.object(
            suite, '_stop_ui_video'
        ):
            res = suite._commission_and_interact_chiptool('emu-1')
        self.assertTrue(res.commissioning_marker_observed)
        self.assertEqual(tuple(res), (True, True, True))

    def test_rest_commissioning_success_followed_by_logcat_wrap(self):
        # REST commission_chiptool probes COMMISSION_LOGCAT_POLL_CMD once on status=='success' so a
        # subsequent logcat wrap during Toggle/Read still satisfies _assert_chiptool_logcat_oracles.
        success_marker = 'I CTL : Commissioning complete for node ID 0x1: success\n'
        error_line = 'E DeviceProvisioningFragment: onCommissioningComplete errorCode=11\n'
        missing_marker_re = r'missing positive zero-code commissioning completion marker'
        probe_error_re = r'Commissioning logcat probe observed a non-zero errorCode: 11\b'
        suite_factories = (
            (
                'TestAndroidBleWiFiMobileDevice',
                lambda: WIFI_MOD.TestAndroidBleWiFiMobileDevice({}),
                lambda s: s._commission_and_interact_chiptool('emu-1'),
            ),
            (
                'TestAndroidBleThreadMobileDevice',
                lambda: THREAD_MOD.TestAndroidBleThreadMobileDevice({}),
                lambda s: s._commission_and_interact_chiptool('emu-1', tbr_dataset={'channel': 15}),
            ),
        )

        def make_rest_query(events=None):
            def fake_query(endpoint, _args=None, params=None, timeout=None):
                del params, timeout
                if endpoint in ('commission_chiptool', 'toggle_chiptool', 'read_chiptool'):
                    if events is not None:
                        events.append(endpoint)
                    if endpoint == 'read_chiptool':
                        return {'status': 'success', 'value': 'true'}
                    return {'status': 'success'}
                return {'started': False}

            return fake_query

        for name, factory, invoke in suite_factories:
            with self.subTest(suite=name):
                suite = factory()
                suite.logger = logging.getLogger('test_rest_logcat_wrap')
                events = []

                def fake_exec(_dev_id, cmd, recorded=events, **_kw):
                    if cmd in (BASE_MOD.COMMISSION_LOGCAT_POLL_CMD, BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD):
                        recorded.append(cmd)
                    if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD:
                        return {'return_code': '0', 'output': success_marker}
                    if 'uiautomator dump' in cmd:
                        return {'return_code': '0', 'output': '<hierarchy/>'}
                    if 'logcat -d' in cmd:
                        return {
                            'return_code': '0',
                            'output': (
                                'I OnOffClientFragment: Toggle command success\n'
                                'I OnOffClientFragment: On/Off attribute value: true\n'
                            ),
                        }
                    return {'return_code': '0', 'output': ''}

                suite.query_api = make_rest_query(events)
                suite.execute_device_cmd = fake_exec
                with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'ui'), mock.patch.object(
                    BASE_MOD.time, 'sleep'
                ):
                    res = invoke(suite)
                self.assertTrue(res.succeeded)
                self.assertTrue(res.commissioning_marker_observed)
                self.assertIsNone(res.commissioning_error_observed)
                self.assertEqual(tuple(res), (True, True, True))
                suite._assert_chiptool_logcat_oracles('emu-1', res)
                self.assertEqual(
                    events,
                    [
                        'commission_chiptool',
                        BASE_MOD.COMMISSION_LOGCAT_POLL_CMD,
                        'toggle_chiptool',
                        'read_chiptool',
                        BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD,
                    ],
                )

        # Missing marker, error-only, and mixed marker+error probe outputs must all fail after wrap.
        for label, probe_output, expected_err, expected_regex in (
            ('empty', '', None, missing_marker_re),
            ('error_only', error_line, '11', probe_error_re),
            ('mixed_marker_and_error', success_marker + error_line, '11', probe_error_re),
        ):
            with self.subTest(case=label):
                wifi = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
                wifi.logger = logging.getLogger('test_rest_logcat_wrap_negative')
                wifi.query_api = make_rest_query()
                wifi.execute_device_cmd = lambda _d, cmd, out=probe_output, **_kw: {
                    'return_code': '0',
                    'output': (
                        out
                        if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD
                        else 'I OnOffClientFragment: Toggle command success\n'
                    ),
                }
                with mock.patch.object(BASE_MOD.time, 'sleep'):
                    res = wifi._commission_and_interact_chiptool('emu-1')
                if expected_err is not None:
                    self.assertFalse(res.succeeded)
                else:
                    self.assertTrue(res.succeeded)
                self.assertFalse(res.commissioning_marker_observed)
                self.assertEqual(res.commissioning_error_observed, expected_err)
                with self.assertRaisesRegex(AssertionError, expected_regex):
                    wifi._assert_chiptool_logcat_oracles('emu-1', res)

        # Non-zero probe return_code (even with valid marker) and probe exceptions do not latch success.
        for label, probe_behavior in (
            ('nonzero_rc', lambda: {'return_code': '1', 'output': success_marker}),
            ('exception', lambda: (_ for _ in ()).throw(RuntimeError('adb probe failed'))),
        ):
            with self.subTest(case=label):
                wifi = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
                wifi.logger = logging.getLogger('test_rest_logcat_probe_ignored')
                wifi.query_api = make_rest_query()
                wifi.execute_device_cmd = lambda _d, cmd, fn=probe_behavior, **_kw: (
                    fn()
                    if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD
                    else {'return_code': '0', 'output': 'I OnOffClientFragment: Toggle command success\n'}
                )
                with mock.patch.object(BASE_MOD.time, 'sleep'):
                    res = wifi._commission_and_interact_chiptool('emu-1')
                self.assertFalse(res.commissioning_marker_observed)
                self.assertIsNone(res.commissioning_error_observed)
                with self.assertRaisesRegex(AssertionError, missing_marker_re):
                    wifi._assert_chiptool_logcat_oracles('emu-1', res)

        # status=='failed' skips the post-REST commissioning logcat probe altogether.
        with self.subTest(case='failed_status_skips_probe'):
            wifi_failed = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
            wifi_failed.logger = logging.getLogger('test_rest_failed_skips_probe')
            seen_probe_cmds = []
            wifi_failed.query_api = lambda endpoint, *_a, **_kw: (
                {'status': 'failed', 'error': 'timeout'} if endpoint == 'commission_chiptool' else {'started': False}
            )
            wifi_failed.execute_device_cmd = lambda _d, cmd, **_kw: seen_probe_cmds.append(cmd) or {'return_code': '0'}
            commissioned, endpoint_available = wifi_failed._try_rest_commission_chiptool('emu-1', 'c.mp4', {})
            self.assertEqual((commissioned, endpoint_available), (False, True))
            self.assertEqual(seen_probe_cmds, [])
            self.assertFalse(wifi_failed._commissioning_marker_observed)
            self.assertIsNone(wifi_failed._commissioning_error_observed)

        # A latched probe error still fails even if logcat later wraps to marker-only output.
        for name, factory, invoke in suite_factories:
            with self.subTest(case='latched_probe_error_survives_wrap', suite=name):
                suite = factory()
                suite.logger = logging.getLogger('test_rest_latched_probe_error')
                suite.query_api = make_rest_query()
                suite.execute_device_cmd = lambda _d, cmd, **_kw: {
                    'return_code': '0',
                    'output': (
                        success_marker + error_line
                        if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD
                        else success_marker
                    ),
                }
                with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'ui'), mock.patch.object(
                    BASE_MOD.time, 'sleep'
                ):
                    res_latched = invoke(suite)
                self.assertFalse(res_latched.succeeded)
                self.assertFalse(res_latched.commissioning_marker_observed)
                self.assertEqual(res_latched.commissioning_error_observed, '11')
                with self.assertRaisesRegex(AssertionError, probe_error_re):
                    suite._assert_chiptool_logcat_oracles('emu-1', res_latched)

        # Even when REST probe observed the marker, a non-zero error in final logcat still fails.
        wifi_err = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        wifi_err.logger = logging.getLogger('test_rest_logcat_final_error')
        wifi_err.query_api = make_rest_query()
        wifi_err.execute_device_cmd = lambda _d, cmd, **_kw: {
            'return_code': '0',
            'output': (
                success_marker
                if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD
                else 'E CHIPToolActivity: onCommissioningComplete errorCode=11\n'
            ),
        }
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            res_err = wifi_err._commission_and_interact_chiptool('emu-1')
        self.assertTrue(res_err.commissioning_marker_observed)
        self.assertIsNone(res_err.commissioning_error_observed)
        with self.assertRaisesRegex(AssertionError, r'onCommissioningComplete returned a non-zero errorCode: 11\b'):
            wifi_err._assert_chiptool_logcat_oracles('emu-1', res_err)

    def test_rest_commissioning_logcat_snapshot_and_probe_timeout(self):
        success_marker = 'I CTL : Commissioning complete for node ID 0x1: success\n'
        error_line = 'E DeviceProvisioningFragment: onCommissioningComplete errorCode=11\n'
        probe_error_re = r'Commissioning logcat probe observed a non-zero errorCode: 11\b'
        wrapped_onoff = (
            'I OnOffClientFragment: Toggle command success\n'
            'I OnOffClientFragment: On/Off attribute value: true\n'
        )

        def make_query(snapshot):
            def fake_query(endpoint, _args=None, params=None, timeout=None):
                del params, timeout
                if endpoint == 'commission_chiptool':
                    return {'status': 'success', 'logcat': snapshot}
                if endpoint == 'toggle_chiptool':
                    return {'status': 'success'}
                if endpoint == 'read_chiptool':
                    return {'status': 'success', 'value': 'true'}
                return {'started': False}

            return fake_query

        with self.subTest(case='snapshot_success_marker_skips_probe'):
            suite = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
            suite.logger = logging.getLogger('test_rest_snapshot_success')
            seen_cmds = []
            suite.query_api = make_query(success_marker)
            suite.execute_device_cmd = lambda _d, cmd, **_kw: (
                seen_cmds.append(cmd),
                {'return_code': '0', 'output': wrapped_onoff},
            )[1]
            with mock.patch.object(BASE_MOD.time, 'sleep'):
                res = suite._commission_and_interact_chiptool('emu-1')
            self.assertTrue(res.succeeded)
            self.assertTrue(res.commissioning_marker_observed)
            self.assertIsNone(res.commissioning_error_observed)
            self.assertNotIn(BASE_MOD.COMMISSION_LOGCAT_POLL_CMD, seen_cmds)
            suite._assert_chiptool_logcat_oracles('emu-1', res)

        with self.subTest(case='snapshot_mixed_marker_and_error_skips_probe'):
            suite = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
            suite.logger = logging.getLogger('test_rest_snapshot_mixed_error')
            seen_cmds = []
            suite.query_api = make_query(success_marker + error_line)
            suite.execute_device_cmd = lambda _d, cmd, **_kw: (
                seen_cmds.append(cmd),
                {'return_code': '0', 'output': success_marker},
            )[1]
            with mock.patch.object(BASE_MOD.time, 'sleep'):
                res = suite._commission_and_interact_chiptool('emu-1')
            self.assertFalse(res.succeeded)
            self.assertFalse(res.commissioning_marker_observed)
            self.assertEqual(res.commissioning_error_observed, '11')
            self.assertNotIn(BASE_MOD.COMMISSION_LOGCAT_POLL_CMD, seen_cmds)
            with self.assertRaisesRegex(AssertionError, probe_error_re):
                suite._assert_chiptool_logcat_oracles('emu-1', res)

        for label, snapshot in (
            ('indecisive', 'I ChipTool: unrelated log line\n'),
            ('empty', ''),
            ('none', None),
            ('non_str_list', [success_marker]),
            ('non_str_int', 42),
        ):
            with self.subTest(case=f'snapshot_fallback_{label}'):
                suite = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
                suite.logger = logging.getLogger('test_rest_snapshot_fallback')
                probe_timeouts = []
                suite.query_api = make_query(snapshot)

                def fake_exec(_d, cmd, timeout=None, recorded=probe_timeouts):
                    if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD:
                        recorded.append(timeout)
                        return {'return_code': '0', 'output': success_marker}
                    return {'return_code': '0', 'output': wrapped_onoff}

                suite.execute_device_cmd = fake_exec
                with mock.patch.object(BASE_MOD.time, 'sleep'):
                    res = suite._commission_and_interact_chiptool('emu-1')
                self.assertEqual(probe_timeouts, [BASE_MOD.REST_COMMISSION_LOGCAT_PROBE_TIMEOUT_SEC])
                self.assertTrue(res.succeeded)
                self.assertTrue(res.commissioning_marker_observed)
                self.assertIsNone(res.commissioning_error_observed)


class RestEndpointNotFoundClassificationTest(unittest.TestCase):
    """Tests _is_rest_endpoint_not_found route vs application-level 404 separation."""

    def test_html_404_response_is_missing_route(self):
        resp = mock.MagicMock()
        resp.status_code = 404
        resp.headers = {'Content-Type': 'text/html; charset=utf-8'}
        resp.text = '<!doctype html><title>404 Not Found</title>'
        resp.json.side_effect = ValueError('not json')
        exc = requests.exceptions.HTTPError('404 Client Error', response=resp)
        self.assertTrue(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(exc))

    def test_cirque_json_home_not_found_404_is_not_missing_route(self):
        resp = mock.MagicMock()
        resp.status_code = 404
        resp.headers = {'Content-Type': 'application/json'}
        resp.text = '{"status": "failed", "error": "home not found"}'
        resp.json.return_value = {'status': 'failed', 'error': 'home not found'}
        exc = requests.exceptions.HTTPError('404 Client Error', response=resp)
        self.assertFalse(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(exc))

    def test_json_error_without_content_type_header_is_not_missing_route(self):
        resp = mock.MagicMock()
        resp.status_code = 404
        resp.headers = {}
        resp.text = '{"status": "failed", "error": "home not found"}'
        resp.json.return_value = {'status': 'failed', 'error': 'home not found'}
        exc = requests.exceptions.HTTPError('404 Client Error', response=resp)
        self.assertFalse(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(exc))

    def test_request_exception_reading_headerless_404_fails_closed(self):
        for json_exc in (
            requests.exceptions.ChunkedEncodingError('truncated'),
            requests.exceptions.StreamConsumedError('consumed'),
        ):
            with self.subTest(json_exc=type(json_exc).__name__):
                resp_json_err = mock.MagicMock()
                resp_json_err.status_code = 404
                resp_json_err.headers = {}
                resp_json_err.text = ''
                resp_json_err.json.side_effect = json_exc
                exc_json = requests.exceptions.HTTPError('404 Client Error', response=resp_json_err)
                self.assertFalse(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(exc_json))

        class _UnreadableTextResponse:
            status_code = 404
            headers = {}

            @staticmethod
            def json():
                raise ValueError('not json')

            @property
            def text(self):
                raise requests.exceptions.StreamConsumedError('consumed')

        exc_text = requests.exceptions.HTTPError('404 Client Error', response=_UnreadableTextResponse())
        self.assertFalse(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(exc_text))

        # JSONDecodeError inherits from both ValueError and RequestException; plain non-JSON 404 stays True.
        resp_non_json = mock.MagicMock()
        resp_non_json.status_code = 404
        resp_non_json.headers = {}
        resp_non_json.json.side_effect = requests.exceptions.JSONDecodeError('Expecting value', 'not found', 0)
        resp_non_json.text = '404 page not found'
        exc_non_json = requests.exceptions.HTTPError('404 Client Error', response=resp_non_json)
        self.assertTrue(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(exc_non_json))

    def test_non_404_and_arbitrary_exception_strings_return_false(self):
        resp_500 = mock.MagicMock(status_code=500, headers={'Content-Type': 'text/html'}, text='error')
        self.assertFalse(
            BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(
                requests.exceptions.HTTPError('500 Server Error', response=resp_500)
            )
        )
        # Arbitrary error string containing "404" (e.g. port/pid/error code) must not match.
        self.assertFalse(
            BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(
                RuntimeError('device returned error 404 during setup')
            )
        )
        # Explicit numeric status_code/code attributes still match.
        err = RuntimeError('not found')
        err.status_code = 404
        self.assertTrue(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(err))

    def test_real_query_api_streamed_404_preserves_body_for_classifier(self):
        real_base = _load_real_chip_test_base()

        class _Stream404Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def do_GET(self):
                if self.path.startswith('/home_missing'):
                    body = b'{"status": "failed", "error": "home not found"}'
                    self.send_response(404)
                    self.send_header('Content-Length', str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return
                body = b'<!doctype html><title>404 Not Found</title>'
                self.send_response(404)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, fmt, *args):
                del fmt, args

        class _DaemonServer(http.server.ThreadingHTTPServer):
            daemon_threads = True

        server = _DaemonServer(('127.0.0.1', 0), _Stream404Handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            home = real_base.CHIPVirtualHome(f'http://127.0.0.1:{server.server_address[1]}/', {})
            with self.assertRaises(requests.exceptions.HTTPError) as home_ctx:
                home.query_api('home_missing')
            self.assertFalse(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(home_ctx.exception))

            with self.assertRaises(requests.exceptions.HTTPError) as route_ctx:
                home.query_api('missing_route')
            self.assertTrue(BASE_MOD.AndroidCirqueTestBase._is_rest_endpoint_not_found(route_ctx.exception))
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=2.0)


class ThreadDatasetAndTriggerFallbackTest(unittest.TestCase):
    """Tests Thread dataset parsing, shell quoting, trigger fallback, and bounded diag cleanup."""

    def test_strip_otctl_done_and_diag_spec_for_device(self):
        self.assertEqual(THREAD_MOD._strip_otctl_done('leader\nDone\n'), 'leader')
        self.assertEqual(THREAD_MOD._strip_otctl_done('Error 13: InvalidState\n'), '')
        self.assertEqual(THREAD_MOD._diag_spec_for_device('CHIPEndDevice')[1], 'thread-diag')
        self.assertEqual(THREAD_MOD._diag_spec_for_device('ThreadBorderRouter')[1], 'thread-diag')
        self.assertEqual(THREAD_MOD._diag_spec_for_device('android_emulator')[1], 'logcat-full')
        self.assertIsNone(THREAD_MOD._diag_spec_for_device('unknown'))

    def test_thread_dataset_intent_args_prefers_tlvs_and_double_quotes_strings(self):
        tlvs = '0e080000000000010000000300000f'
        args = THREAD_MOD._thread_dataset_intent_args({'dataset_tlvs_hex': tlvs, 'channel': 15})
        self.assertEqual(args, [f'--es threadOperationalDataset {shlex.quote(shlex.quote(tlvs))}'])

        field_args = THREAD_MOD._thread_dataset_intent_args({
            'channel': 25,
            'pan_id': '0xabcd',
            'xpan_id': '1111111122222222',
            'master_key': '00112233445566778899aabbccddeeff',
        })
        self.assertIn('--ei threadChannel 25', field_args)
        self.assertIn(f'--ei threadPanId {0xabcd}', field_args)
        with self.assertRaises(TypeError):
            THREAD_MOD._thread_dataset_intent_args({'channel': True})

    def test_trigger_fallback_on_404_allows_auto_and_intent_but_not_ui(self):
        tbr_dataset = {'dataset_tlvs_hex': '0e080000000000010000000300000f'}

        for trigger in ('auto', 'intent'):
            suite = THREAD_MOD.TestAndroidBleThreadMobileDevice()
            suite.logger = logging.getLogger('test_trigger_fallback')
            suite._commission_thread_via_rest = mock.MagicMock(return_value=(False, False))
            suite._provision_thread_network_via_adb_and_otctl = mock.MagicMock(return_value=True)
            suite._interact_onoff_with_ui_fallback = mock.MagicMock(
                return_value=BASE_MOD.ToggleReadResult(toggle_ok=True, read_ok=True)
            )
            with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', trigger):
                result = suite._commission_and_interact_chiptool('emu-1', tbr_dataset=tbr_dataset)
            self.assertTrue(result.commissioned, f'trigger={trigger} should fall back to ADB intent')
            suite._provision_thread_network_via_adb_and_otctl.assert_called_once_with(
                'emu-1', tbr_dataset=tbr_dataset
            )

        # UI trigger must fail fast when the REST endpoint is unavailable instead of launching
        # the automated intent fallback.
        suite = THREAD_MOD.TestAndroidBleThreadMobileDevice()
        suite.logger = logging.getLogger('test_trigger_fallback_ui')
        suite._commission_thread_via_rest = mock.MagicMock(return_value=(False, False))
        suite._provision_thread_network_via_adb_and_otctl = mock.MagicMock(return_value=True)
        with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'ui'), self.assertRaises(AssertionError):
            suite._commission_and_interact_chiptool('emu-1', tbr_dataset=tbr_dataset)
        suite._provision_thread_network_via_adb_and_otctl.assert_not_called()

    def test_save_thread_diagnostics_skips_full_logcat_when_deadline_is_bounded(self):
        suite = THREAD_MOD.TestAndroidBleThreadMobileDevice()
        suite.logger = logging.getLogger('test_bounded_diag')
        suite.non_ap_devices = [
            {'id': 'emu-12345678', 'type': 'android_emulator'},
            {'id': 'tbr-12345678', 'type': 'ThreadBorderRouter'},
            {'id': 'dev-12345678', 'type': 'CHIPEndDevice'},
        ]
        queried_devices = []

        def fake_collect(dev_id, cmds, timeout=15.0, deadline=None):
            del cmds, timeout, deadline
            queried_devices.append(dev_id)
            return [b'diag-line\n']

        suite._collect_node_diag_chunks = fake_collect

        with tempfile.TemporaryDirectory() as tmpdir, mock.patch.dict(os.environ, {'DEVICE_LOG_DIR': tmpdir}):
            suite._save_thread_diagnostics(1000, deadline=time.monotonic() + 15.0)
            self.assertEqual(queried_devices, ['tbr-12345678', 'dev-12345678'])

            queried_devices.clear()
            suite._save_thread_diagnostics(1001, deadline=None)
            self.assertEqual(queried_devices, ['emu-12345678', 'tbr-12345678', 'dev-12345678'])

    def test_caller_query_api_rest_fallback_and_fail_fast_for_thread_and_wifi(self):
        tbr_dataset = {'channel': 15}
        resp_500 = requests.Response()
        resp_500.status_code = 500
        resp_json_404 = requests.Response()
        resp_json_404.status_code = 404
        resp_json_404.headers['Content-Type'] = 'application/json'
        resp_json_404._content = b'{"status": "failed", "error": "home not found"}'
        resp_html_404 = requests.Response()
        resp_html_404.status_code = 404
        resp_html_404.headers['Content-Type'] = 'text/html; charset=utf-8'
        resp_html_404._content = b'<!doctype html><title>404 Not Found</title>'

        non_route_errors = (
            requests.exceptions.Timeout('timeout'),
            requests.exceptions.HTTPError('500', response=resp_500),
            requests.exceptions.ConnectionError('refused'),
            requests.exceptions.HTTPError('404', response=resp_json_404),
        )

        # Thread: auto and intent fall back on HTML 404; ui does not; non-route errors fail fast.
        for trigger in ('auto', 'intent', 'ui'):
            for non_route_exc in non_route_errors:
                harness = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
                harness.logger = logging.getLogger('test_thread_query_api_err')
                harness.query_api = mock.MagicMock(side_effect=non_route_exc)
                with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', trigger), mock.patch.object(
                    harness, '_provision_thread_network_via_adb_and_otctl'
                ) as fb_mock, self.assertRaises(AssertionError):
                    harness._commission_and_interact_chiptool('emu1', tbr_dataset=tbr_dataset)
                fb_mock.assert_not_called()

            harness_404 = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
            harness_404.logger = logging.getLogger('test_thread_query_api_404')
            harness_404.query_api = mock.MagicMock(
                side_effect=requests.exceptions.HTTPError('404', response=resp_html_404)
            )
            with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', trigger), mock.patch.object(
                harness_404, '_provision_thread_network_via_adb_and_otctl', return_value=True
            ) as fb_mock, mock.patch.object(
                harness_404, '_interact_onoff_with_ui_fallback', return_value=BASE_MOD.ToggleReadResult(True, True)
            ):
                if trigger == 'ui':
                    with self.assertRaises(AssertionError):
                        harness_404._commission_and_interact_chiptool('emu1', tbr_dataset=tbr_dataset)
                    fb_mock.assert_not_called()
                else:
                    res = harness_404._commission_and_interact_chiptool('emu1', tbr_dataset=tbr_dataset)
                    self.assertTrue(res.succeeded)
                    fb_mock.assert_called_once()

        # Wi-Fi: falls back to _commission_wifi_via_intent on HTML 404, fails fast on non-route errors.
        for non_route_exc in non_route_errors:
            harness = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
            harness.logger = logging.getLogger('test_wifi_query_api_err')
            harness.query_api = mock.MagicMock(side_effect=non_route_exc)
            with mock.patch.object(harness, '_commission_wifi_via_intent') as fb_mock, self.assertRaises(
                AssertionError
            ):
                harness._commission_and_interact_chiptool('emu1')
            fb_mock.assert_not_called()

        wifi_404 = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        wifi_404.logger = logging.getLogger('test_wifi_query_api_404')
        wifi_404.query_api = mock.MagicMock(
            side_effect=requests.exceptions.HTTPError('404', response=resp_html_404)
        )
        with (
            mock.patch.object(wifi_404, '_commission_wifi_via_intent', return_value=True) as fb_mock,
            mock.patch.object(
                wifi_404,
                '_interact_onoff_with_ui_fallback',
                return_value=BASE_MOD.ToggleReadResult(True, True),
            ),
        ):
            res = wifi_404._commission_and_interact_chiptool('emu1')
        self.assertTrue(res.succeeded)
        fb_mock.assert_called_once()


class AndroidBleThreadFixesTest(unittest.TestCase):
    """Tests BLE-Thread Cirque trigger validation, REST fallback, and intent quoting."""

    def test_commissioning_error_parser_handles_zero_and_nonzero_dec_hex(self):
        find_err = THREAD_MOD.TestAndroidBleThreadMobileDevice._find_nonzero_commissioning_error
        self.assertIsNone(find_err('I ChipTool: onCommissioningComplete: nodeId=1 errorCode: 0\n'))
        self.assertIsNone(find_err('I ChipTool: onCommissioningComplete errorCode:0x00000000\n'))
        self.assertEqual(find_err('E ChipTool: onCommissioningComplete errorCode: 3\n'), '3')
        self.assertEqual(
            find_err('E ChipTool: onCommissioningComplete errorCode:0x000000ac\n'),
            '0x000000ac',
        )

    def test_invalid_thread_trigger_raises_without_ui_fallback(self):
        harness = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        harness.logger = logging.getLogger('test_thread')
        with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'typo'), mock.patch.object(
            harness, '_provision_thread_network_via_adb_and_otctl'
        ) as ui_mock:
            with self.assertRaises(ValueError):
                harness._commission_and_interact_chiptool('dev3')
            ui_mock.assert_not_called()

    def test_intent_trigger_does_not_fall_back_to_ui_on_rest_failure(self):
        harness = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        harness.logger = logging.getLogger('test_thread')
        harness.query_api = mock.MagicMock(
            return_value={'status': 'failed', 'error': 'intent timeout'}
        )
        with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'intent'), mock.patch.object(
            harness, '_provision_thread_network_via_adb_and_otctl'
        ) as ui_mock:
            with self.assertRaises(AssertionError):
                harness._commission_and_interact_chiptool('dev3')
            ui_mock.assert_not_called()

    def test_thread_toggle_success_read_failure_retries_only_read(self):
        harness = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        harness.logger = logging.getLogger('test_thread')
        cmds = []
        log_calls = [0]

        def fake_query(endpoint, _args=None, params=None, timeout=None):
            del params, timeout
            if endpoint in ('commission_chiptool', 'toggle_chiptool'):
                return {'status': 'success'}
            if endpoint == 'read_chiptool':
                raise RuntimeError('read timeout')
            return {'started': False}

        def fake_exec(_dev_id, cmd, **_kw):
            cmds.append(cmd)
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD:
                return {'return_code': '0', 'output': 'I ChipTool: Device commissioning completed with success\n'}
            if 'logcat -d' in cmd:
                log_calls[0] += 1
                prefix = 'I ChipTool: Device commissioning completed with success\n'
                suffix = '' if log_calls[0] == 1 else 'On/Off attribute value: true\n'
                return {'return_code': '0', 'output': prefix + suffix}
            return {'output': '', 'return_code': '0'}

        harness.query_api = fake_query
        harness.execute_device_cmd = fake_exec
        with mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'intent'), mock.patch('time.sleep'):
            result = harness._commission_and_interact_chiptool('dev3')
            comm_ok, toggle_ok, read_ok = result
            harness._assert_chiptool_logcat_oracles('dev3', result)
        self.assertTrue(result.succeeded)
        self.assertTrue(result.commissioning_marker_observed)
        self.assertTrue(comm_ok and toggle_ok and read_ok)
        self.assertFalse(any('input tap 537 730' in c for c in cmds))
        self.assertTrue(any('input tap 166 884' in c for c in cmds))

    def test_resolve_thread_topology_requires_single_tbr(self):
        two_tbr_cfg = {
            'tbr1': {'id': 'tbr1', 'type': 'ThreadBorderRouter'},
            'tbr2': {'id': 'tbr2', 'type': 'ThreadBorderRouter'},
            'end1': {'id': 'end1', 'type': 'CHIPEndDevice'},
            'emu1': {'id': 'emu1', 'type': 'android_emulator'},
        }
        harness = THREAD_MOD.TestAndroidBleThreadMobileDevice(two_tbr_cfg)
        harness.device_config = two_tbr_cfg
        with self.assertRaisesRegex(RuntimeError, 'Expected exactly 1'):
            harness._resolve_thread_topology()

        zero_tbr_cfg = {
            'end1': {'id': 'end1', 'type': 'CHIPEndDevice'},
            'emu1': {'id': 'emu1', 'type': 'android_emulator'},
        }
        harness.device_config = zero_tbr_cfg
        with self.assertRaisesRegex(RuntimeError, 'Expected exactly 1'):
            harness._resolve_thread_topology()

        one_tbr_cfg = {
            'tbr1': {'id': 'tbr1', 'type': 'ThreadBorderRouter'},
            'end1': {'id': 'end1', 'type': 'CHIPEndDevice'},
            'emu1': {'id': 'emu1', 'type': 'android_emulator'},
        }
        harness.device_config = one_tbr_cfg
        topo = harness._resolve_thread_topology()
        self.assertEqual(topo.tbr_ids, ('tbr1',))
        self.assertEqual(topo.server_ids, ['end1'])
        self.assertEqual(topo.req_device_id, 'emu1')

    def test_thread_rest_failure_fails_fast_even_under_ui_trigger(self):
        harness = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        harness.logger = logging.getLogger('test_thread_rest_fail_fast')
        harness.query_api = mock.MagicMock(
            return_value={'status': 'failed', 'error': 'timeout'}
        )
        with (
            mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'ui'),
            mock.patch.object(harness, '_provision_thread_network_via_adb_and_otctl') as ui_mock,
        ):
            with self.assertRaises(AssertionError):
                harness._commission_and_interact_chiptool('dev3')
            ui_mock.assert_not_called()

    def test_thread_rest_unavailable_falls_back_to_ui_under_ui_trigger(self):
        err_404 = RuntimeError('not found')
        err_404.status_code = 404

        # Under PR #75730, trigger='ui' fails fast when REST is unavailable (no ADB intent fallback),
        # while trigger='auto' falls back on 404.
        harness_ui = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        harness_ui.logger = logging.getLogger('test_thread_rest_ui_no_fallback')
        harness_ui.query_api = mock.MagicMock(side_effect=err_404)
        with (
            mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'ui'),
            mock.patch.object(harness_ui, '_provision_thread_network_via_adb_and_otctl') as ui_mock,
            self.assertRaises(AssertionError),
        ):
            harness_ui._commission_and_interact_chiptool('dev3', tbr_dataset={'channel': 15})
        ui_mock.assert_not_called()

        harness_auto = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        harness_auto.logger = logging.getLogger('test_thread_rest_auto_fallback')
        harness_auto.query_api = mock.MagicMock(side_effect=err_404)
        ok_tr = BASE_MOD.ToggleReadResult(toggle_ok=True, read_ok=True)
        with (
            mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'auto'),
            mock.patch.object(
                harness_auto, '_provision_thread_network_via_adb_and_otctl', return_value=True
            ) as auto_mock,
            mock.patch.object(harness_auto, '_interact_onoff_with_ui_fallback', return_value=ok_tr),
        ):
            res = harness_auto._commission_and_interact_chiptool('dev3', tbr_dataset={'channel': 15})
        auto_mock.assert_called_once_with('dev3', tbr_dataset={'channel': 15})
        self.assertTrue(res.succeeded)

    def test_thread_intent_builder_quotes_shell_metacharacters(self):
        tlvs = '0e08 "bad" $(id); echo hi'
        cmd = THREAD_MOD.TestAndroidBleThreadMobileDevice._build_thread_intent_cmd({'dataset_tlvs_hex': tlvs})
        container_argv = shlex.split(cmd)
        self.assertEqual(container_argv[:2], ['adb', 'shell'])
        self.assertIn(shlex.quote(tlvs), container_argv)
        guest_argv = shlex.split(' '.join(container_argv[2:]))
        self.assertEqual(
            guest_argv,
            [
                'am',
                'start',
                '-a',
                'com.google.chip.chiptool.action.COMMISSION_BLE_THREAD',
                '--ei',
                'discriminator',
                str(THREAD_MOD.TEST_DISCRIMINATOR),
                '--el',
                'setupPinCode',
                str(THREAD_MOD.TEST_SETUP_PIN),
                '--es',
                'threadOperationalDataset',
                tlvs,
                '--ez',
                'show_post_commissioning_dialog',
                'false',
                '-n',
                'com.google.chip.chiptool/.CHIPToolActivity',
            ],
        )

        xpan = "xp'n $(whoami)"
        mkey = 'mk "val"; $PATH'
        fallback_cmd = THREAD_MOD.TestAndroidBleThreadMobileDevice._build_thread_intent_cmd(
            {'channel': 15, 'pan_id': '0x1234', 'xpan_id': xpan, 'master_key': mkey}
        )
        fallback_container = shlex.split(fallback_cmd)
        self.assertEqual(fallback_container[:2], ['adb', 'shell'])
        fallback_guest = shlex.split(' '.join(fallback_container[2:]))
        self.assertEqual(
            fallback_guest,
            [
                'am',
                'start',
                '-a',
                'com.google.chip.chiptool.action.COMMISSION_BLE_THREAD',
                '--ei',
                'discriminator',
                str(THREAD_MOD.TEST_DISCRIMINATOR),
                '--el',
                'setupPinCode',
                str(THREAD_MOD.TEST_SETUP_PIN),
                '--ei',
                'threadChannel',
                '15',
                '--ei',
                'threadPanId',
                '4660',
                '--es',
                'threadXpanId',
                xpan,
                '--es',
                'threadMasterKey',
                mkey,
                '--ez',
                'show_post_commissioning_dialog',
                'false',
                '-n',
                'com.google.chip.chiptool/.CHIPToolActivity',
            ],
        )

        for bad_channel in (True, False):
            with self.assertRaises(TypeError):
                THREAD_MOD.TestAndroidBleThreadMobileDevice._build_thread_intent_cmd({'channel': bad_channel})


class AndroidBleWiFiFixesTest(unittest.TestCase):
    """Tests Wi-Fi Cirque helper regressions, intent quoting, and fallback assertions."""

    def test_ping_loss_requires_exact_zero_and_zero_return_code(self):
        check = WIFI_MOD._ping_has_zero_packet_loss
        self.assertFalse(
            check({'return_code': '0', 'output': '2 packets transmitted, 1 received, 50% packet loss, time 1001ms'})
        )
        self.assertFalse(
            check({'return_code': '0', 'output': '2 packets transmitted, 0 received, 100% packet loss, time 1002ms'})
        )
        self.assertFalse(
            check({'return_code': '1', 'output': '2 packets transmitted, 2 received, 0% packet loss, time 1002ms'})
        )
        self.assertTrue(
            check({'return_code': '0', 'output': '2 packets transmitted, 2 received, 0% packet loss, time 1002ms'})
        )

    def test_ping_requires_summary_line_and_explicit_zero_return_code(self):
        check = WIFI_MOD._ping_has_zero_packet_loss
        ok = '2 packets transmitted, 2 received, 0% packet loss, time 1002ms'
        self.assertFalse(check({'output': ok}))
        self.assertFalse(check({'return_code': None, 'output': ok}))
        self.assertTrue(check({'return_code': 0, 'output': ok}))
        self.assertFalse(check({'return_code': '0', 'output': '0 packets transmitted, 0 received, 0% packet loss'}))
        self.assertFalse(check({'return_code': '0', 'output': 'ping: sendmsg: Network unreachable, 0% packet loss'}))
        self.assertFalse(check('0% packet loss'))

    def test_parse_toggle_read_logcat_binds_read_after_toggle(self):
        parse = WIFI_MOD.TestAndroidBleWiFiMobileDevice._parse_toggle_read_logcat
        stale_true_log = (
            'I OnOffClientFragment: On/Off attribute value: true\n'
            'I OnOffClientFragment: Toggle command success\n'
            'I OnOffClientFragment: On/Off attribute value: false\n'
        )
        self.assertEqual(parse(stale_true_log), (True, False))

        valid_post_toggle_log = (
            'I OnOffClientFragment: On/Off attribute value: false\n'
            'I OnOffClientFragment: Toggle command success\n'
            'I OnOffClientFragment: On/Off attribute value: true\n'
        )
        self.assertEqual(parse(valid_post_toggle_log), (True, True))

    def test_wifi_lost_toggle_response_checks_state_before_toggling(self):
        harness = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        harness.logger = logging.getLogger('test_wifi')
        cmds = []
        video_starts = []
        log_calls = [0]

        def fake_query(endpoint, _args=None, params=None, timeout=None):
            del timeout
            if endpoint == 'start_screen_recording':
                video_starts.append(params.get('name') if isinstance(params, dict) else '')
                return {'started': True}
            if endpoint == 'commission_chiptool':
                return {'status': 'success'}
            if endpoint == 'toggle_chiptool':
                return {'status': 'failed'}
            return {'started': False}

        def fake_exec(_dev_id, cmd, **_kw):
            cmds.append(cmd)
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if cmd == BASE_MOD.COMMISSION_LOGCAT_POLL_CMD:
                return {'return_code': '0', 'output': 'Commissioning complete for node ID 0x1: success\n'}
            if 'logcat -d' in cmd:
                log_calls[0] += 1
                prefix = 'Commissioning complete for node ID 0x1: success\n'
                suffix = '' if log_calls[0] == 1 else 'On/Off attribute value: true\n'
                return {'return_code': '0', 'output': prefix + suffix}
            return {'output': '', 'return_code': '0'}

        harness.query_api = fake_query
        harness.execute_device_cmd = fake_exec
        with mock.patch('time.sleep'):
            result = harness._commission_and_interact_chiptool('dev2')
            comm_ok, toggle_ok, read_ok = result
            harness._assert_chiptool_logcat_oracles('dev2', result)
        self.assertTrue(comm_ok and toggle_ok and read_ok)
        self.assertTrue(result.commissioning_marker_observed)
        self.assertFalse(any('input tap 537 730' in c for c in cmds))
        self.assertEqual(video_starts.count('3_onoff_cluster_toggle_read.mp4'), 1)

    def test_wifi_commissioning_rejects_missing_end_device_before_emulator_boot(self):
        harness = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        harness.logger = logging.getLogger('test_wifi_no_end_device')
        harness.non_ap_devices = [{'id': 'emu1', 'type': 'android_emulator'}]
        with mock.patch.object(harness, '_setup_android_emulator_node') as boot_mock:
            with self.assertRaisesRegex(RuntimeError, 'CHIPEndDevice'):
                harness.run_android_ble_wifi_commissioning_test()
            boot_mock.assert_not_called()

    def test_wifi_intent_launch_failure_raises_immediately(self):
        harness = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        harness.logger = logging.getLogger('test_wifi_intent_fail_fast')
        cmds = []

        def fake_exec(_dev_id, cmd):
            cmds.append(cmd)
            if 'am start' in cmd:
                return {'return_code': '1', 'output': 'Error: Activity not started'}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        with (
            mock.patch.object(WIFI_MOD.time, 'sleep'),
            mock.patch.object(harness, '_start_ui_video'),
            mock.patch.object(harness, '_stop_ui_video') as stop_mock,
            mock.patch.object(harness, '_poll_commissioning_logcat') as poll_mock,
            self.assertRaisesRegex(AssertionError, 'Launch CHIPTool BLE-WiFi commissioning intent'),
        ):
            harness._commission_wifi_via_intent('emu1')
        poll_mock.assert_not_called()
        stop_mock.assert_called_once_with('emu1')
        starts = [c for c in cmds if 'am start' in c]
        self.assertEqual(len(starts), 1)
        self.assertIn('-a com.google.chip.chiptool.action.COMMISSION_BLE_WIFI', starts[0])

        harness_ok = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        harness_ok.logger = logging.getLogger('test_wifi_intent_ok')
        harness_ok.execute_device_cmd = lambda _d, _c: {'return_code': '0', 'output': ''}
        with (
            mock.patch.object(WIFI_MOD.time, 'sleep'),
            mock.patch.object(harness_ok, '_start_ui_video'),
            mock.patch.object(harness_ok, '_stop_ui_video') as stop_ok_mock,
            mock.patch.object(harness_ok, '_poll_commissioning_logcat', return_value=True) as poll_ok_mock,
        ):
            self.assertTrue(harness_ok._commission_wifi_via_intent('emu1'))
        poll_ok_mock.assert_called_once_with('emu1', timeout_sec=WIFI_MOD.ANDROID_COMMISSION_TIMEOUT_SEC)
        stop_ok_mock.assert_called_once_with('emu1')

    def test_wifi_intent_builder_quotes_shell_metacharacters(self):
        ssid = 'CHIP "Guest" $(id); echo hi'
        psk = "p's&w`uname` $PATH"
        cmd = WIFI_MOD.TestAndroidBleWiFiMobileDevice._build_wifi_intent_cmd(ssid, psk)
        container_argv = shlex.split(cmd)
        self.assertEqual(container_argv[:2], ['adb', 'shell'])
        self.assertIn(shlex.quote(ssid), container_argv)
        self.assertIn(shlex.quote(psk), container_argv)
        guest_argv = shlex.split(' '.join(container_argv[2:]))
        self.assertEqual(
            guest_argv,
            [
                'am',
                'start',
                '-a',
                'com.google.chip.chiptool.action.COMMISSION_BLE_WIFI',
                '--ei',
                'discriminator',
                str(WIFI_MOD.TEST_DISCRIMINATOR),
                '--el',
                'setupPinCode',
                str(WIFI_MOD.TEST_SETUP_PIN),
                '--es',
                'wifiSsid',
                ssid,
                '--es',
                'wifiPassword',
                psk,
                '-n',
                'com.google.chip.chiptool/.CHIPToolActivity',
            ],
        )
        self.assertIn(f'--es wifiSsid {shlex.quote(shlex.quote(ssid))}', cmd)
        self.assertIn(f'--es wifiPassword {shlex.quote(shlex.quote(psk))}', cmd)


class TvCastingParsersAndLogcatTest(unittest.TestCase):
    """Tests TV Casting dumpsys connectivity, UI/mDNS parsers, and logcat polling."""

    def test_connectivity_has_wifi_connected_ignores_historical_log_sections(self):
        fn = CASTING_MOD.connectivity_has_wifi_connected
        active = (
            'Active default network: 100\n'
            'NetworkAgentInfo{network{100} [WIFI] state: CONNECTED/CONNECTED}\n'
            'Network Connectivity Log:\n'
            '  2026-12-04 NetworkAgentInfo{WIFI CONNECTED}\n'
        )
        self.assertTrue(fn(active))

        for header in (
            'Network Connectivity Log:',
            'ConnectivityService events:',
            'mEventLog:',
            'Historical NetworkAgentInfo:',
        ):
            stale_only = (
                'Active default network: none\n'
                'NetworkAgentInfo{network{101} [WIFI] state: DISCONNECTED}\n'
                f'{header}\n'
                '  2026-12-04 NetworkAgentInfo{network{99} [WIFI] state: CONNECTED}\n'
            )
            self.assertFalse(fn(stale_only), f'Historical entry after {header!r} must not match')

    def test_ensure_emulator_wifi_ready_preserves_historical_section_headers(self):
        suite = CASTING_MOD.AndroidTvCastingTest()
        suite.logger = logging.getLogger('test_tv_wifi')
        captured_cmds = []

        def fake_exec(_cid, cmd):
            captured_cmds.append(cmd)
            if 'dumpsys connectivity' in cmd:
                return {
                    'return_code': '0',
                    'output': (
                        'Wifi is connected to "CirqueAP"\n'
                        '__CIRQUE_CONN__\n'
                        'NetworkAgentInfo{network{100} [WIFI] state: CONNECTED}\n'
                        '__CIRQUE_IP__\n'
                        '    inet 10.0.1.5/24 scope global wlan0\n'
                    ),
                }
            return {'return_code': '0', 'output': ''}

        suite.execute_device_cmd = fake_exec
        suite._apply_emulator_wifi_routes = mock.MagicMock()

        self.assertTrue(suite._ensure_emulator_wifi_ready('tv-1', timeout_sec=5.0))
        dumpsys_cmds = [c for c in captured_cmds if 'dumpsys connectivity' in c]
        self.assertEqual(len(dumpsys_cmds), 1)
        for header in ('Network Connectivity Log', 'ConnectivityService events', 'mEventLog', 'Historical'):
            self.assertIn(header, dumpsys_cmds[0])

    def test_ensure_emulator_wifi_ready_anchors_historical_section_headers(self):
        suite = CASTING_MOD.AndroidTvCastingTest()
        suite.logger = logging.getLogger('test_tv_wifi_anchor')
        captured_cmds = []

        def fake_exec(_cid, cmd):
            captured_cmds.append(cmd)
            if 'dumpsys connectivity' in cmd:
                return {
                    'return_code': '0',
                    'output': (
                        'Wifi is connected to "CirqueAP"\n'
                        '__CIRQUE_CONN__\n'
                        'NetworkAgentInfo{network{100} [WIFI] state: CONNECTED}\n'
                        '__CIRQUE_IP__\n'
                        '    inet 10.0.1.5/24 scope global wlan0\n'
                    ),
                }
            return {'return_code': '0', 'output': ''}

        suite.execute_device_cmd = fake_exec
        suite._apply_emulator_wifi_routes = mock.MagicMock()
        self.assertTrue(suite._ensure_emulator_wifi_ready('tv-1', timeout_sec=5.0))
        dumpsys_cmd = next(c for c in captured_cmds if 'dumpsys connectivity' in c)
        outer_tokens = shlex.split(dumpsys_cmd)
        inner_tokens = shlex.split(outer_tokens[-1])
        grep_pattern = inner_tokens[inner_tokens.index('-E') + 1]
        expected_anchor = (
            '^[[:space:]]*(Network Connectivity Log|ConnectivityService events|mEventLog|Historical)'
        )
        self.assertIn(expected_anchor, grep_pattern)
        py_re = re.compile(grep_pattern.replace('[[:space:]]', r'[ \t]'), re.MULTILINE)
        for header in ('Network Connectivity Log', 'ConnectivityService events', 'mEventLog', 'Historical'):
            self.assertIsNotNone(py_re.search(f'{header}:'))
            self.assertIsNotNone(py_re.search(f'  {header}:'))
            self.assertIsNone(py_re.search(f'  detail={header}'))
        self.assertIsNotNone(py_re.search('NetworkAgentInfo{network{100} [WIFI] state: CONNECTED}'))

    def test_wait_for_logcat_omits_invalid_since_flag_and_supports_fail_fast(self):
        suite = CASTING_MOD.AndroidTvCastingTest()
        suite.logger = logging.getLogger('test_tv_logcat')
        seen_cmds = []

        def fake_exec(_cid, cmd):
            seen_cmds.append(cmd)
            return {'return_code': '0', 'output': 'I Casting: Discovered CastingPlayer deviceId: tv-1\n'}

        suite.execute_device_cmd = fake_exec
        ok, line = suite._wait_for_logcat('c1', r'Discovered CastingPlayer', timeout_sec=5.0)
        self.assertTrue(ok)
        self.assertIn('Discovered CastingPlayer', line)
        self.assertEqual(len(seen_cmds), 1)
        self.assertNotIn('--since', seen_cmds[0])

        # Fail-fast on error_pattern.
        suite.execute_device_cmd = mock.MagicMock(
            return_value={'return_code': '0', 'output': 'E Casting: CastingPlayer connection failed: timeout\n'}
        )
        ok, line = suite._wait_for_logcat(
            'c1',
            r'Successfully connected to CastingPlayer',
            timeout_sec=5.0,
            error_pattern=r'CastingPlayer connection failed:',
        )
        self.assertFalse(ok)
        self.assertIn('connection failed', line)

    def test_ui_and_mdns_parsers(self):
        discovered_xml = (
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<hierarchy><node resource-id="com.matter.casting:id/commissionable_player_description" '
            'text="Test TV" /></hierarchy>'
        )
        empty_xml = (
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<hierarchy><node resource-id="com.matter.casting:id/commissionable_player_description" '
            'text="   " /></hierarchy>'
        )
        self.assertTrue(CASTING_MOD.casting_ui_shows_discovered(discovered_xml))
        self.assertFalse(CASTING_MOD.casting_ui_shows_discovered(empty_xml))
        self.assertFalse(CASTING_MOD.casting_ui_shows_discovered('<not-valid-xml'))

        self.assertTrue(CASTING_MOD._nsd_names_match('TestTV (2)', 'TestTV'))
        self.assertFalse(CASTING_MOD._nsd_names_match('OtherTV', 'TestTV'))

    def test_mdns_ptr_answer_requires_answer_section_nonzero_ttl_and_compression(self):
        txt_owner = _encode_dns_labels('Other._matterd._udp.local')
        txt_rdata = b'\x04k=v1'
        additional_only_dns = (
            struct.pack('!HHHHHH', 0, 0x8400, 0, 0, 0, 1)
            + txt_owner
            + struct.pack('!HHIH', 16, 1, 120, len(txt_rdata))
            + txt_rdata
        )
        self.assertFalse(CASTING_MOD._mdns_response_has_service(additional_only_dns, '_matterd._udp.local'))
        self.assertFalse(
            CASTING_MOD._mdns_response_has_service(_build_compressed_matterd_ptr_dns(ttl=0), '_matterd._udp.local')
        )
        self.assertTrue(
            CASTING_MOD._mdns_response_has_service(_build_compressed_matterd_ptr_dns(ttl=120), '_matterd._udp.local')
        )

    def test_pcap_scan_counts_only_tv_mdns_and_genuine_udc_frames(self):
        valid_ptr_dns = _build_compressed_matterd_ptr_dns()
        mcast = _UdpEndpoint('01:00:5e:00:00:fb', '224.0.0.251', 5353)
        tv_mdns_ep = _UdpEndpoint('02:15:b2:00:00:01', '10.0.1.11', 5353)
        other_mdns_ep = _UdpEndpoint('02:15:b2:00:00:99', '10.0.1.99', 5353)
        tv_matter_ep = _UdpEndpoint('02:15:b2:00:00:01', '10.0.1.11', 5540)
        casting_op_ep = _UdpEndpoint('02:15:b2:00:00:02', '10.0.1.12', 5540)
        casting_udc_ep = _UdpEndpoint('02:15:b2:00:00:02', '10.0.1.12', 49152)

        non_tv_mdns = _build_ipv4_udp_eth_frame(other_mdns_ep, mcast, valid_ptr_dns)
        tv_mdns = _build_ipv4_udp_eth_frame(tv_mdns_ep, mcast, valid_ptr_dns)
        op_payload = struct.pack('<BHB', 0x00, 0x1234, 0x00) + struct.pack('<I', 100) + b'\xaa' * 24
        operational_frame = _build_ipv4_udp_eth_frame(casting_op_ep, tv_matter_ep, op_payload)
        short_udc_payload = (
            struct.pack('<BHBI', 0x00, 0x0000, 0x00, 1)
            + struct.pack('<BBHH', 0x01, 0x00, 0x0001, 0x0003)
            + b'SHORT'
        )
        short_udc_frame = _build_ipv4_udp_eth_frame(casting_udc_ep, tv_matter_ep, short_udc_payload)

        pcap_no_udc = _write_pcap([non_tv_mdns, tv_mdns, operational_frame, short_udc_frame])
        try:
            mdns_cnt, udc_cnt, op_cnt = CASTING_MOD._scan_wifi_pcap_oracles(
                pcap_no_udc,
                tv_ip='10.0.1.11',
                casting_ip='10.0.1.12',
                tv_mac='02:15:b2:00:00:01',
                casting_mac='02:15:b2:00:00:02',
            )
            self.assertEqual((mdns_cnt, udc_cnt, op_cnt), (1, 0, 1))
        finally:
            os.unlink(pcap_no_udc)

        udc_payload = (
            struct.pack('<BHBI', 0x00, 0x0000, 0x00, 1)
            + struct.pack('<BBHH', 0x01, 0x00, 0x0001, 0x0003)
            + b'ABCD1234EFGH5678\x00\x15\x18'
        )
        udc_frame = _build_ipv4_udp_eth_frame(casting_udc_ep, tv_matter_ep, udc_payload)
        pcap_with_udc = _write_pcap([tv_mdns, operational_frame, udc_frame])
        try:
            oracles = CASTING_MOD._scan_wifi_pcap_oracles(
                pcap_with_udc,
                tv_ip='10.0.1.11',
                casting_ip='10.0.1.12',
                tv_mac='02:15:b2:00:00:01',
                casting_mac='02:15:b2:00:00:02',
            )
            self.assertTrue(oracles.has_mdns_and_udc)
            self.assertEqual(tuple(oracles), (1, 1, 1))
        finally:
            os.unlink(pcap_with_udc)


class AndroidTvCastingFixesTest(unittest.TestCase):
    """Tests TV Casting UI click checks, Wi-Fi polling, NsdManager reconciliation, and dialog handling."""

    def test_click_ui_element_checks_tap_return_code(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting')

        def fake_exec(_cid, cmd):
            if 'uiautomator dump' in cmd:
                return {'return_code': '0', 'output': '<?xml version="1.0"?><hierarchy/>'}
            if 'input tap' in cmd:
                return {'return_code': '1', 'output': 'adb disconnected'}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        self.assertFalse(harness._click_ui_element('c1', resource_id='btn'))

    def test_wifi_readiness_poll_does_not_kill_running_dhcpclient(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting')
        cmds = []

        def fake_exec(_cid, cmd):
            cmds.append(cmd)
            if 'cmd wifi status' in cmd:
                return {'output': 'Wifi is connected to "AndroidWifi"'}
            if 'dumpsys connectivity' in cmd or 'ip -4 addr show dev wlan0' in cmd:
                return {'output': ''}
            return {'output': '', 'return_code': '0'}

        harness.execute_device_cmd = fake_exec
        ticks = itertools.chain([0.0, 0.5, 35.0], itertools.repeat(35.0))
        fake_time = types.SimpleNamespace(
            time=lambda: next(ticks), monotonic=lambda: next(ticks), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time):
            self.assertFalse(harness._ensure_emulator_wifi_ready('c1', timeout_sec=30.0))
        self.assertFalse(any('killall dhcpclient' in c for c in cmds))
        self.assertTrue(any('pidof dhcpclient' in c for c in cmds))

    def test_guest_endpoint_snapshot_survives_docker_ip_overwrite_and_retrigger_stops_first(self):
        harness = CASTING_MOD.AndroidTvCastingTest()
        harness.logger = logging.getLogger('test_casting_snap')
        tv_runtime = {
            'id': 'uuid-tv',
            'description': {'ipv4_addr': '172.18.0.3', 'chiptool_apk': CASTING_MOD.TV_APP_APK_PATH},
        }
        casting_runtime = {
            'id': 'uuid-cast',
            'description': {'ipv4_addr': '172.18.0.4', 'chiptool_apk': CASTING_MOD.CASTING_APP_APK_PATH},
        }
        tv_spec = harness._resolve_guest_endpoint(tv_runtime)
        casting_spec = harness._resolve_guest_endpoint(casting_runtime)
        self.assertEqual((tv_spec.ipv4_addr, tv_spec.mac_address), ('10.0.1.11', '02:15:b2:00:00:01'))
        self.assertEqual((casting_spec.ipv4_addr, casting_spec.mac_address), ('10.0.1.12', '02:15:b2:00:00:02'))

        clicked = []
        harness._click_ui_element = (
            lambda _cid, resource_id=None, text=None: clicked.append(resource_id or text) or True
        )
        with mock.patch.object(CASTING_MOD.time, 'sleep'):
            harness._retrigger_casting_discovery('uuid-cast')
        self.assertEqual(clicked, ['stopDiscoveryButton', 'startDiscoveryButton'])

    def test_wait_for_tv_mdns_ready_rejects_unconfirmed_or_collided_matterd(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_tv_mdns_collided')
        listener_cls = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1'
        collided_log = (
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterc._udp subTypes=[_CM] port=5540\n'
            f'D NsdManagerServiceResolver: publish {listener_cls}@d3b2e9d count = 1\n'
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'D NsdManagerServiceResolver: publish {listener_cls}@dac5229 count = 2\n'
            'I serviceDiscovery: [MdnsAdvertiser] Adding service name:'
            ' 6FE4A1F542AC5110, type: _matterd._udp, port: 5550\n'
            'I SPT : InitCommissioner nodeId=0xFFFFFFEFFFFFFFFF\n'
            'I NsdManagerServiceResolver: service 6FE4A1F542AC5110('
            f'{listener_cls}@d3b2e9d) onServiceRegistered\n'
        )
        harness.execute_device_cmd = lambda _cid, _cmd: {'return_code': '0', 'output': collided_log}
        ticks = itertools.chain([0.0, 0.5, 2.5, 10.0], itertools.repeat(10.0))
        fake_time = types.SimpleNamespace(
            time=lambda: next(ticks), monotonic=lambda: next(ticks), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time):
            ready = harness._wait_for_tv_mdns_ready('tv-1', timeout_sec=5.0, settle_sec=0.0)
            self.assertFalse(ready)

    def test_wait_for_tv_mdns_ready_requires_matterd_on_service_registered(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_tv_mdns_ready')
        listener_cls = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1'
        pending_log = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_V65521, _T35] port=5550\n'
            'I serviceDiscovery: [MdnsAdvertiser] Adding service name:'
            ' 7FE4A1F542AC5110, type: _matterd._udp, port: 5550\n'
            'I SPT : InitCommissioner nodeId=0xFFFFFFEFFFFFFFFF\n'
        )
        confirmed_log = (
            pending_log
            + 'I NsdManagerServiceResolver: service 7FE4A1F542AC5110('
            f'{listener_cls}@dac5229) onServiceRegistered\n'
        )
        seen_cmds = []
        outputs = [pending_log, confirmed_log, confirmed_log]

        def fake_exec(_cid, cmd):
            seen_cmds.append(cmd)
            out = outputs.pop(0) if outputs else confirmed_log
            return {'return_code': '0', 'output': out}

        harness.execute_device_cmd = fake_exec
        ticks_ok = itertools.chain([0.0, 0.5, 2.5, 4.5], itertools.repeat(4.5))
        fake_time_ok = types.SimpleNamespace(
            time=lambda: next(ticks_ok), monotonic=lambda: next(ticks_ok), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time_ok):
            ready = harness._wait_for_tv_mdns_ready('tv-1', timeout_sec=15.0, settle_sec=0.0)
            self.assertTrue(ready)
        self.assertTrue(any('onServiceRegistered' in cmd for cmd in seen_cmds))
        unregistered_after = (
            confirmed_log
            + 'I NsdManagerServiceResolver: service 7FE4A1F542AC5110('
            f'{listener_cls}@dac5229) onServiceUnregistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(unregistered_after))

    def test_tv_mdns_reconciles_callback_before_listener_binding(self):
        listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@dac5229'
        callback_first_log = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceRegistered\n'
            f'D NsdManagerServiceResolver: publish {listener} count = 1\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(callback_first_log))

        removed_after = (
            callback_first_log
            + f'I NsdManagerServiceResolver: Remove {listener} (_matterd._udp:7FE4A1F542AC5110)\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(removed_after))

        unreg_before_bind = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceRegistered\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceUnregistered\n'
            f'D NsdManagerServiceResolver: publish {listener} count = 1\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(unreg_before_bind))

    def test_tv_mdns_matches_renamed_service_with_parentheses(self):
        listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@9ab12cd'
        renamed_log = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'D NsdManagerServiceResolver: publish {listener} count = 1\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110 (2)({listener}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(renamed_log))

        unreg_renamed_log = (
            renamed_log
            + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110 (2)({listener}) onServiceUnregistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(unreg_renamed_log))

    def test_tv_mdns_unbound_fallback_excludes_other_service_bound_listener(self):
        matterc_listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@d3b2e9d'
        matterd_listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@dac5229'
        collided_unbound_matterd = (
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterc._udp subTypes=[_CM] port=5540\n'
            f'D NsdManagerServiceResolver: publish {matterc_listener} count = 1\n'
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'I NsdManagerServiceResolver: service 6FE4A1F542AC5110({matterc_listener}) onServiceRegistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(collided_unbound_matterd))

        with_unbound_matterd_confirm = (
            collided_unbound_matterd
            + f'I NsdManagerServiceResolver: service 6FE4A1F542AC5110({matterd_listener}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(with_unbound_matterd_confirm))

    def test_tv_mdns_untyped_registration_failure_fails_every_same_name_pending_service(self):
        listener_c = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@d3b2e9d'
        shared_name_log = (
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterc._udp subTypes=[_CM] port=5540\n'
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            'W NsdManagerServiceResolver: service 6FE4A1F542AC5110 onRegistrationFailed:3\n'
            f'I NsdManagerServiceResolver: service 6FE4A1F542AC5110({listener_c}) onServiceRegistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(shared_name_log))

        typed_failure_log = (
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterc._udp subTypes=[_CM] port=5540\n'
            'I NsdManagerServiceResolver: publish serviceName=6FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            'W NsdManagerServiceResolver: service _matterd._udp:6FE4A1F542AC5110 onRegistrationFailed:3\n'
            f'I NsdManagerServiceResolver: service 6FE4A1F542AC5110({listener_c}) onServiceRegistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(typed_failure_log))

    def test_tv_mdns_unbound_remove_then_republish_does_not_deadlock(self):
        old = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@1111111'
        new = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@2222222'
        publish = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
        )
        republished = (
            publish
            + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({old}) onServiceRegistered\n'
            + f'I NsdManagerServiceResolver: Remove {old} (_matterd._udp:7FE4A1F542AC5110)\n'
            + publish
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(republished))
        confirmed = (
            republished + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({new}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(confirmed))
        late_unregister = (
            confirmed + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({old}) onServiceUnregistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(late_unregister))
        removed_new = (
            late_unregister + f'I NsdManagerServiceResolver: Remove {new} (_matterd._udp:7FE4A1F542AC5110)\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(removed_new))

    def test_tv_mdns_unbound_replacement_needs_its_own_confirmation(self):
        old = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@1111111'
        new = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@2222222'
        publish = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
        )
        replaced = (
            publish
            + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({old}) onServiceRegistered\n'
            + 'I NsdManagerServiceResolver: publish: replacing changed registration for'
            ' _matterd._udp:7FE4A1F542AC5110\n'
            + publish
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(replaced))
        confirmed = (
            replaced + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({new}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(confirmed))

    def test_tv_mdns_accepts_standalone_nsd_rename_log(self):
        listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@9ab12cd'
        renamed_log = (
            'I NsdManagerServiceResolver: publish: renamed 7FE4A1F542AC5110 to 7FE4A1F542AC5111'
            ' for _matterd._udp:7FE4A1F542AC5110\n'
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5111'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(renamed_log))
        bound_log = (
            renamed_log
            + f'D NsdManagerServiceResolver: publish {listener} count = 1\n'
            + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5111({listener}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(bound_log))
        unbound_log = (
            renamed_log + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5111({listener}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(unbound_log))

    def test_accept_tv_dialog_taps_tv_right_from_single_dump(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_tv_dialog')
        dialog_xml = (
            '<?xml version="1.0"?><hierarchy><node resource-id="com.matter.tv.server:id/tv_right" text="Ok"'
            ' bounds="[600,1200][800,1300]"/></hierarchy>'
        )
        cmds = []

        def fake_exec(_cid, cmd):
            cmds.append(cmd)
            return {'return_code': '0', 'output': dialog_xml if 'uiautomator dump' in cmd else ''}

        harness.execute_device_cmd = fake_exec
        centers = []

        def fake_center(_xml, resource_id=None, text=None):
            centers.append((resource_id, text))
            return (700, 1250) if resource_id == 'tv_right' else None

        with mock.patch.object(CASTING_MOD.UiAutomatorHelper, 'get_element_center', fake_center):
            self.assertTrue(harness._accept_tv_commissioning_dialog_if_shown('tv-1', initial_wait_sec=0.0))
        self.assertEqual(sum('uiautomator dump' in c for c in cmds), 1)
        self.assertEqual([c for c in cmds if 'input tap' in c], ['adb shell input tap 700 1250'])
        self.assertEqual(centers, [('tv_right', None)])

        cmds.clear()
        harness.execute_device_cmd = lambda _cid, cmd: cmds.append(cmd) or {
            'return_code': '0',
            'output': '<?xml version="1.0"?><hierarchy><node text="OK, Google" bounds="[0,0][1,1]"/></hierarchy>',
        }
        self.assertFalse(harness._accept_tv_commissioning_dialog_if_shown('tv-1', initial_wait_sec=0.0))
        self.assertFalse([c for c in cmds if 'input tap' in c])

    def test_launch_url_oracle_requires_status_zero_and_casting_app_gets_timeout_extras(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_launch_url')
        patterns = []

        def fake_wait(_cid, pattern, _timeout, error_pattern=None):
            patterns.append((pattern, error_pattern))
            return True, ''

        harness._wait_for_next_button_enabled = lambda *_args: True
        harness._click_ui_element = lambda *_args, **_kwargs: True
        harness._wait_for_logcat = fake_wait
        harness.execute_device_cmd = lambda *_args: {'return_code': '0', 'output': ''}
        with mock.patch.object(CASTING_MOD.time, 'sleep'):
            harness._exercise_launch_url_and_read_vendor_id('tv-1', 'cast-1')
        launch_pattern, launch_err = next((p, e) for p, e in patterns if 'LaunchURL success' in p)
        self.assertRegex(
            'D Fragment: LaunchURL success. Status: 0, '
            'Data: Optional[custom response from content app for content launcher]',
            launch_pattern,
        )
        self.assertRegex('D Fragment: LaunchURL success. Status: 0, Data: Optional[Success]', launch_pattern)
        self.assertNotRegex('D Fragment: LaunchURL success. Status: 0, Data: Optional.empty', launch_pattern)
        self.assertNotRegex('D Fragment: LaunchURL success. Status: 0, Data: Optional[]', launch_pattern)
        self.assertNotRegex('D Fragment: LaunchURL success. Status: 1, Data: Optional[Success]', launch_pattern)
        self.assertNotRegex('D Fragment: LaunchURL success. Status: 01, Data: Optional[Success]', launch_pattern)
        self.assertRegex('D Fragment: LaunchURL success. Status: 0, Data: Optional.empty', launch_err)
        self.assertRegex('E Fragment: LaunchURL failure Timeout', launch_err)

        vendor_pattern, vendor_err = next((p, e) for p, e in patterns if 'ReadVendorID success' in p)
        self.assertRegex('D Fragment: ReadVendorID success. Value: 65521', vendor_pattern)
        self.assertNotRegex('D Fragment: ReadVendorID success. Value: 65522', vendor_pattern)
        self.assertNotRegex('D Fragment: ReadVendorID success. Value: 655210', vendor_pattern)
        self.assertNotRegex('D Fragment: ReadVendorID success', vendor_pattern)
        self.assertRegex('E Fragment: ReadVendorID failure Timeout', vendor_err)

        self.assertIn('--el browseServiceTimeoutMs 5000', CASTING_MOD.CASTING_APP_START_CMD)
        self.assertIn('--el resolveServiceTimeoutMs 15000', CASTING_MOD.CASTING_APP_START_CMD)
        self.assertIn('--el discoveryTargetDeviceType 0', CASTING_MOD.CASTING_APP_START_CMD)

    def test_wait_for_tv_mdns_ready_rechecks_registration_after_settle(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_tv_mdns_post_settle')
        listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@dac5229'
        confirmed_log = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'D NsdManagerServiceResolver: publish {listener} count = 1\n'
            'I serviceDiscovery: [MdnsAdvertiser] Adding service name:'
            ' 7FE4A1F542AC5110, type: _matterd._udp, port: 5550\n'
            'I SPT : InitCommissioner nodeId=0xFFFFFFEFFFFFFFFF\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceRegistered\n'
        )
        withdrawn_log = (
            confirmed_log
            + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceUnregistered\n'
        )
        outputs = [confirmed_log, confirmed_log, withdrawn_log]
        harness.execute_device_cmd = lambda _cid, _cmd: {
            'return_code': '0',
            'output': outputs.pop(0) if outputs else withdrawn_log,
        }
        ticks = itertools.chain([0.0, 0.5, 2.5, 10.0], itertools.repeat(10.0))
        fake_time = types.SimpleNamespace(
            time=lambda: next(ticks), monotonic=lambda: next(ticks), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time):
            self.assertFalse(harness._wait_for_tv_mdns_ready('tv-1', timeout_sec=5.0, settle_sec=3.0))

    def test_wait_for_next_button_enabled_polls_until_enabled_before_tap(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting_next_enabled')
        disabled_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="com.chip.casting:id/connectionFragmentNextButton" enabled="false" />'
            '</hierarchy>'
        )
        enabled_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="com.chip.casting:id/connectionFragmentNextButton" enabled="true" />'
            '</hierarchy>'
        )
        dumps = [disabled_xml, enabled_xml]
        harness.execute_device_cmd = lambda _cid, _cmd: {
            'return_code': '0',
            'output': dumps.pop(0) if dumps else enabled_xml,
        }
        ticks = itertools.chain([0.0, 0.5, 1.5, 2.5], itertools.repeat(2.5))
        fake_time = types.SimpleNamespace(
            time=lambda: next(ticks), monotonic=lambda: next(ticks), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time):
            self.assertTrue(harness._wait_for_next_button_enabled('cast-1', timeout_sec=10.0))
        self.assertEqual(dumps, [])

        harness.execute_device_cmd = lambda _cid, _cmd: {'return_code': '0', 'output': disabled_xml}
        ticks_timeout = itertools.chain([0.0, 0.5, 12.0], itertools.repeat(12.0))
        fake_time_timeout = types.SimpleNamespace(
            time=lambda: next(ticks_timeout), monotonic=lambda: next(ticks_timeout), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time_timeout):
            self.assertFalse(harness._wait_for_next_button_enabled('cast-1', timeout_sec=10.0))

        with (
            mock.patch.object(harness, '_wait_for_next_button_enabled', return_value=False) as wait_mock,
            mock.patch.object(harness, '_click_ui_element') as click_mock,
            self.assertRaises(AssertionError),
        ):
            harness._exercise_launch_url_and_read_vendor_id('tv-1', 'cast-1')
        wait_mock.assert_called_once_with('cast-1', CASTING_MOD.ANDROID_COMMISSION_TIMEOUT_SEC)
        click_mock.assert_not_called()

    def test_tv_mdns_renamed_service_matches_remove_mapkey_and_registration_failed(self):
        listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@9ab12cd'
        renamed_unbound = (
            'I NsdManagerServiceResolver: publish: renamed 7FE4A1F542AC5110 to 7FE4A1F542AC5111'
            ' for _matterd._udp:7FE4A1F542AC5110\n'
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5111'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5111({listener}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(renamed_unbound))

        removed_by_orig_mapkey = (
            renamed_unbound
            + f'I NsdManagerServiceResolver: Remove {listener} (_matterd._udp:7FE4A1F542AC5110)\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(removed_by_orig_mapkey))

        # Pending renamed service fails via original mapKey or original name.
        pending_renamed = (
            'I NsdManagerServiceResolver: publish: renamed 7FE4A1F542AC5110 to 7FE4A1F542AC5111'
            ' for _matterd._udp:7FE4A1F542AC5110\n'
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5111'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
        )
        for fail_line in (
            'W NsdManagerServiceResolver: service _matterd._udp:7FE4A1F542AC5110 onRegistrationFailed:3\n',
            'W NsdManagerServiceResolver: service 7FE4A1F542AC5110 onRegistrationFailed:3\n',
        ):
            failed_then_other = (
                pending_renamed
                + fail_line
                + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5111({listener}) onServiceRegistered\n'
            )
            self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(failed_then_other))

    def test_casting_app_is_force_stopped_right_before_launch(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting_force_stop')
        cmds = []
        harness.execute_device_cmd = lambda cid, cmd: cmds.append((cid, cmd)) or {'return_code': '0', 'output': ''}
        harness._wait_for_tv_mdns_ready = lambda *_args, **_kwargs: True
        harness._ensure_emulator_wifi_ready = lambda *_args, **_kwargs: True
        harness._wait_for_casting_discovery = lambda *_args, **_kwargs: True
        harness._click_ui_element = lambda *_args, **_kwargs: True
        harness._wait_for_logcat = lambda *_args, **_kwargs: (True, '')
        harness._accept_tv_commissioning_dialog_if_shown = lambda *_args, **_kwargs: True
        harness._wait_for_casting_connection = lambda *_args, **_kwargs: True
        harness._exercise_launch_url_and_read_vendor_id = lambda *_args, **_kwargs: None
        with mock.patch.object(CASTING_MOD.time, 'sleep'):
            harness._run_tv_and_casting_ui_flow({'id': 'tv-1'}, {'id': 'cast-1'})
        tv_cmds = [cmd for cid, cmd in cmds if cid == 'tv-1']
        tv_clear_idx = tv_cmds.index('adb logcat -c')
        tv_start_idx = next(i for i, c in enumerate(tv_cmds) if 'com.matter.tv.server/.MainActivity' in c)
        self.assertLess(tv_clear_idx, tv_start_idx)

        cast_cmds = [cmd for cid, cmd in cmds if cid == 'cast-1']
        stop_idx = cast_cmds.index('adb shell am force-stop com.chip.casting')
        clear_idx = cast_cmds.index('adb logcat -c')
        start_idx = cast_cmds.index(CASTING_MOD.CASTING_APP_START_CMD)
        self.assertLess(stop_idx, clear_idx)
        self.assertLess(clear_idx, start_idx)

    def test_wifi_readiness_uses_single_combined_poll_and_skips_nudge_once_connected(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_wifi_combined_poll')
        cmds = []
        poll_outputs = [
            'Wifi is disabled\n__CIRQUE_CONN__\n\n__CIRQUE_IP__\n',
            'Wifi is connected to "AndroidWifi"\n__CIRQUE_CONN__\n\n__CIRQUE_IP__\n',
            (
                'Wifi is connected to "AndroidWifi"\n__CIRQUE_CONN__\n'
                'NetworkAgentInfo{WIFI state: CONNECTED}\n__CIRQUE_IP__\n'
                '    inet 10.0.1.12/24 scope global wlan0\n'
            ),
        ]

        def fake_exec(_cid, cmd):
            cmds.append(cmd)
            if '__CIRQUE_CONN__' in cmd:
                return {'return_code': '0', 'output': poll_outputs.pop(0)}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        harness._apply_emulator_wifi_routes = mock.MagicMock()
        ticks = itertools.chain([0.0, 0.5, 2.5, 4.5], itertools.repeat(4.5))
        fake_time = types.SimpleNamespace(
            time=lambda: next(ticks), monotonic=lambda: next(ticks), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time):
            self.assertTrue(harness._ensure_emulator_wifi_ready('c1', timeout_sec=30.0))
        self.assertEqual(sum('__CIRQUE_CONN__' in c for c in cmds), 3)
        self.assertEqual(sum('connect-network AndroidWifi' in c for c in cmds), 1)
        self.assertEqual(sum('pidof dhcpclient' in c for c in cmds), 1)
        harness._apply_emulator_wifi_routes.assert_called_once_with('c1', '10.0.1.12')

    def test_wait_for_casting_discovery_throttles_uiautomator_dumps(self):
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting_discovery_throttle')
        cmds = []
        discovered_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="com.chip.casting:id/commissionable_player_description" text="Matter TV"/>'
            '</hierarchy>'
        )
        dump_calls = [0]

        def fake_exec(_cid, cmd):
            cmds.append(cmd)
            if 'uiautomator dump' in cmd:
                dump_calls[0] += 1
                out = discovered_xml if dump_calls[0] == 2 else '<?xml version="1.0"?><hierarchy/>'
                return {'return_code': '0', 'output': out}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        ticks = itertools.chain([0.0, 0.5, 2.5, 4.5, 6.5, 8.5, 10.5], itertools.repeat(10.5))
        fake_time = types.SimpleNamespace(
            time=lambda: next(ticks), monotonic=lambda: next(ticks), sleep=lambda _s: None
        )
        with mock.patch.object(CASTING_MOD, 'time', fake_time):
            self.assertTrue(harness._wait_for_casting_discovery('cast-1', timeout_sec=30.0))
        self.assertEqual(sum('logcat -d' in c for c in cmds), 6)
        self.assertEqual(sum('uiautomator dump' in c for c in cmds), 2)


class AndroidCirqueSharedBaseTest(unittest.TestCase):
    """Covers helper/AndroidCirqueTestBase.py dataclasses, pure helpers, and mock contracts."""

    def test_check_android_preconditions_uses_container_cli_for_inspect_and_errors(self):
        base_env = {
            k: v for k, v in os.environ.items() if k not in ('CONTAINER_CLI', 'CIRQUE_CONTAINER_RUNTIME')
        }
        image = 'cirque-android-runner:latest'

        # 1. CONTAINER_CLI=' podman ' with missing image prints podman build hint.
        seen_cmds = []

        def _missing_runner(cmd, **_kwargs):
            seen_cmds.append(cmd)
            return subprocess.CompletedProcess(cmd, 1)

        stderr_buf = io.StringIO()
        with mock.patch.object(BASE_MOD.os.path, 'exists', return_value=True), \
                mock.patch.dict(os.environ, dict(base_env, CONTAINER_CLI=' podman '), clear=True), \
                mock.patch.object(BASE_MOD.sys, 'stderr', stderr_buf):
            ok = BASE_MOD.check_android_preconditions(runner_image=image, run_fn=_missing_runner)
        self.assertFalse(ok)
        self.assertEqual(seen_cmds, [['podman', 'image', 'inspect', image]])
        self.assertIn(f'podman build -t {image}', stderr_buf.getvalue())
        self.assertNotIn('docker build', stderr_buf.getvalue())

        # 2. CIRQUE_CONTAINER_RUNTIME='podman' + whitespace CONTAINER_CLI='  ' + FileNotFoundError.
        seen_cmds.clear()

        def _not_found_runner(cmd, **_kwargs):
            seen_cmds.append(cmd)
            raise FileNotFoundError('podman not found')

        stderr_buf = io.StringIO()
        with mock.patch.object(BASE_MOD.os.path, 'exists', return_value=True), \
                mock.patch.dict(
                    os.environ,
                    dict(base_env, CONTAINER_CLI='  ', CIRQUE_CONTAINER_RUNTIME='podman'),
                    clear=True,
                ), \
                mock.patch.object(BASE_MOD.sys, 'stderr', stderr_buf):
            ok = BASE_MOD.check_android_preconditions(runner_image=image, run_fn=_not_found_runner)
        self.assertFalse(ok)
        self.assertEqual(seen_cmds, [['podman', 'image', 'inspect', image]])
        self.assertIn('Precondition failed: podman image inspect failed:', stderr_buf.getvalue())

        # 3. Isolated default falls back to docker.
        seen_cmds.clear()
        stderr_buf = io.StringIO()
        with mock.patch.object(BASE_MOD.os.path, 'exists', return_value=True), \
                mock.patch.dict(os.environ, base_env, clear=True), \
                mock.patch.object(BASE_MOD.sys, 'stderr', stderr_buf):
            ok = BASE_MOD.check_android_preconditions(runner_image=image, run_fn=_missing_runner)
        self.assertFalse(ok)
        self.assertEqual(seen_cmds, [['docker', 'image', 'inspect', image]])
        self.assertIn(f'docker build -t {image}', stderr_buf.getvalue())

    def test_domain_dataclasses_preserve_tuple_unpacking_and_immutability(self):
        tr = BASE_MOD.ToggleReadResult(toggle_ok=True, read_ok=False)
        t_ok, r_ok = tr
        self.assertEqual((t_ok, r_ok), (True, False))
        self.assertEqual(tr, (True, False))
        self.assertEqual(len({tr}), 1)
        with self.assertRaises(FrozenInstanceError):
            tr.toggle_ok = False  # type: ignore[misc]

        ci = BASE_MOD.CommissioningInteractionResult(commissioned=True, toggled=True, read_verified=False)
        self.assertFalse(ci.succeeded)
        self.assertEqual(tuple(ci), (True, True, False))
        with self.assertRaises(FrozenInstanceError):
            ci.commissioned = False  # type: ignore[misc]

        frame = _build_ipv4_udp_eth_frame(
            _UdpEndpoint('02:15:b2:00:00:02', '10.0.1.12', 5353),
            _UdpEndpoint('01:00:5e:00:00:fb', '224.0.0.251', 5353),
            b'dns',
        )
        seg = CASTING_MOD._extract_udp_segment(frame)
        self.assertIsNotNone(seg)
        self.assertTrue(seg.is_mdns_port)
        self.assertEqual(len(tuple(seg)), 7)
        self.assertEqual(seg.payload, b'dns')
        with self.assertRaises(FrozenInstanceError):
            seg.src_port = 80  # type: ignore[misc]

    def test_shared_extract_hci_index_and_logcat_helpers(self):
        extract = BASE_MOD.extract_hci_index
        self.assertEqual(extract('hci3'), 3)
        self.assertEqual(extract({'description': {'ble_adapt_id': 2}}), 2)
        self.assertEqual(extract({'capability': {'Bluetooth': {'ble_adapt': 'hci4'}}}), 4)
        self.assertEqual(extract({'ble_adapt': 'hci5'}), 5)
        self.assertEqual(extract({'type': 'CHIPEndDevice'}, default_index=7), 7)

        self.assertIsNone(BASE_MOD.latest_onoff_value('no attributes logged'))
        self.assertTrue(BASE_MOD.latest_onoff_value('On/Off attribute value: 1'))
        self.assertFalse(BASE_MOD.latest_onoff_value('On/Off attribute value: true\nOn/Off attribute value: 0'))
        self.assertTrue(
            BASE_MOD.has_commissioning_complete_marker('I ChipTool: Device commissioning completed with success')
        )

    def test_commissioning_complete_requires_explicit_zero_code_or_success(self):
        has_done = BASE_MOD.has_commissioning_complete_marker
        for line in (
            'D OnOffClientFragment: onCommissioningComplete for nodeId 1: 0',
            'D Fragment: onCommissioningComplete errorCode=0',
            'I Toast: Commissioning completed with result: 0',
            'I chipTool: Device commissioning completed with success',
            'I chipTool: Commissioning completed successfully',
            'I CTL : Commissioning complete for node ID 0x0000000000000001: success',
        ):
            self.assertTrue(has_done(line), line)
        for line in (
            'D Fragment: onCommissioningComplete: timeout',
            'D Fragment: Calling onCommissioningComplete',
            'E Fragment: Commissioning completed with error: FAILED',
            'I chipTool: Device commissioning completed',
            'I Toast: Commissioning completed with result: 50',
            'D OnOffClientFragment: onCommissioningComplete for nodeId 1: 0x32',
            'I CTL : Commissioning complete',
        ):
            self.assertFalse(has_done(line), line)

    def test_post_commissioning_dialog_is_dismissed_before_onoff_interaction(self):
        dialog_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node text="Device Commissioned Successfully" bounds="[100,500][980,560]"/>'
            '<node text="Skip (Save as Unassigned)" bounds="[100,1500][500,1600]"/>'
            '</hierarchy>'
        )
        self.assertEqual(BASE_MOD.find_post_commissioning_skip_center(dialog_xml), (300, 1550))
        self.assertIsNone(BASE_MOD.find_post_commissioning_skip_center('<hierarchy/>'))
        self.assertIsNone(BASE_MOD.find_post_commissioning_skip_center('Device Commissioned Successfully <broken'))

        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_dismiss_dialog')
        cmds = []

        def fake_exec(_dev, cmd):
            cmds.append(cmd)
            return {'return_code': '0', 'output': dialog_xml if 'uiautomator dump' in cmd else ''}

        harness.execute_device_cmd = fake_exec
        harness._start_ui_video = lambda *_args: False
        harness._stop_ui_video = lambda *_args: None
        harness._try_rest_onoff_toggle = lambda _dev: (cmds.append('REST toggle'), (True, False))[1]
        harness._try_rest_onoff_read = lambda _dev: True
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            result = harness._interact_onoff_with_ui_fallback('emu1')
        self.assertEqual(tuple(result), (True, True))
        self.assertLess(cmds.index('adb shell input tap 300 1550'), cmds.index('REST toggle'))

    def test_cpp_commissioning_complete_and_pairing_error_oracles(self):
        has_done = BASE_MOD.has_commissioning_complete_marker
        find_err = BASE_MOD.find_nonzero_commissioning_error

        ok_cpp = 'I CHIP: [CTL] Commissioning complete for node ID 0x0000000000000001: success\n'
        self.assertTrue(has_done(ok_cpp))
        self.assertIsNone(find_err(ok_cpp))

        timeout_cpp = 'E CHIP: [CTL] Commissioning complete for node ID 0x0000000000000001: Timeout\n'
        self.assertFalse(has_done(timeout_cpp))
        self.assertEqual(find_err(timeout_cpp), 'Timeout')

        chip_err_cpp = (
            'I CHIP: [CTL] CHIP Error 0x00000000\n'
            'E CHIP: [CTL] Commissioning complete for node ID 0x0000000000000001: CHIP Error 0x00000032: Timeout\n'
        )
        self.assertFalse(has_done(chip_err_cpp))
        self.assertEqual(find_err(chip_err_cpp), '0x00000032')
        self.assertEqual(find_err('D DeviceProvisioningFragment: onPairingComplete: 3\n'), '3')

    def test_benign_system_clock_chip_error_does_not_fail_commissioning_oracle(self):
        find_err = BASE_MOD.find_nonzero_commissioning_error
        live_ble_wifi_logcat = (
            '11-25 22:02:50.585 5040 6565 D DeviceProvisioningFragment:'
            ' onPairingComplete: 0\n'
            '11-25 22:02:52.032 5040 5140 E SC : The device does not support'
            ' GetClock_RealTimeMS() API: src/system/SystemClock.cpp:125:'
            ' CHIP Error 0x0000006C: Required feature not supported by this'
            ' configuration. Falling back to Last Known Good UTC Time\n'
            '11-25 22:02:52.110 5040 5140 I CTL : Commissioning complete for'
            ' node ID 0x0000000000000001: success\n'
            '11-25 22:03:11.618 5040 5040 D OnOffClientFragment: onResponse :'
            ' Endpoint 1, cluster 6, command 2, Code : 0\n'
            '11-25 22:03:16.923 5040 5040 D OnOffClientFragment:'
            ' On/Off attribute value: true\n'
        )
        self.assertIsNone(find_err(live_ble_wifi_logcat))
        self.assertTrue(BASE_MOD.has_commissioning_complete_marker(live_ble_wifi_logcat))
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_oracle_system_clock')
        harness.ONOFF_LOGCAT_CMD = BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD
        harness.execute_device_cmd = lambda _dev, _cmd: {
            'return_code': '0',
            'output': live_ble_wifi_logcat,
        }
        interaction = BASE_MOD.CommissioningInteractionResult(
            commissioned=True, toggled=True, read_verified=True
        )
        harness._assert_chiptool_logcat_oracles('emu1', interaction)
        timeout_line = (
            '11-25 22:02:52.110 5040 5140 E CTL : Commissioning complete for'
            ' node ID 0x1: CHIP Error 0x00000032: Timeout\n'
        )
        self.assertEqual(find_err(timeout_line), '0x00000032')
        status_err_line = (
            'E ChipTool: onCommissioningStatusUpdate stage=kSendNOC'
            ' errorCode=3\n'
        )
        self.assertEqual(find_err(status_err_line), '3')

    def test_rotated_logcat_probe_and_emulator_fallback_guards(self):
        before = 'old1\nOn/Off attribute value: true\nanchor-tail\n'
        rotated_no_new = 'On/Off attribute value: true\nanchor-tail\n'
        self.assertEqual(BASE_MOD._extract_logcat_delta(before, rotated_no_new), '')

        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_base_guards')
        cmds = []

        def fake_exec(_dev_id, cmd):
            cmds.append(cmd)
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if 'logcat -d' in cmd:
                return {'output': before if len(cmds) <= 3 else rotated_no_new}
            if 'getprop sys.boot_completed' in cmd:
                return {'return_code': '1', 'output': 'error: device 1 offline'}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            res = harness._trigger_ui_toggle_and_read(
                'emu1', skip_toggle=False, check_state_before_toggle=True, record_video=False
            )
        self.assertEqual(res, (False, False))
        self.assertFalse(any('input tap 537 730' in c for c in cmds))

        cmds.clear()
        ticks = itertools.chain([0.0, 0.2, 5.0], itertools.repeat(5.0))
        with (
            mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda: next(ticks)),
            mock.patch.object(BASE_MOD.time, 'sleep'),
            self.assertRaises(AssertionError),
        ):
            harness._boot_emulator_container_fallback('emu1', boot_timeout_sec=1.0)
        self.assertTrue(any("pkill -9 -f '[e]mulator.*Pixel_6_API_34'" in c for c in cmds))

    def test_stop_ui_video_bounds_timeout_under_cleanup_deadline(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_stop_video')
        harness.query_api = mock.MagicMock()

        harness._cleanup_deadline = 105.0
        with mock.patch.object(BASE_MOD.time, 'monotonic', return_value=96.0):
            harness._stop_ui_video('emu1')
        harness.query_api.assert_not_called()

        harness._cleanup_deadline = 125.0
        with mock.patch.object(BASE_MOD.time, 'monotonic', return_value=100.0):
            harness._stop_ui_video('emu1')
        harness.query_api.assert_called_once_with(
            'stop_screen_recording', ['home-1', 'emu1'], timeout=5.0, deadline=115.0
        )

    def test_wait_for_guest_boot_retries_when_wait_for_device_fails(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_boot_wait_fail')
        cmds = []

        def fake_exec_always_timeout(_dev_id, cmd):
            cmds.append(cmd)
            if 'getprop sys.boot_completed' in cmd:
                return {'return_code': '0', 'output': '1\n'}
            if 'wait-for-device' in cmd:
                return {'return_code': '124', 'output': ''}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec_always_timeout
        ticks = itertools.chain([0.0, 0.5, 2.0], itertools.repeat(2.0))
        with (
            mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda: next(ticks)),
            mock.patch.object(BASE_MOD.time, 'sleep'),
            self.assertRaises(AssertionError),
        ):
            harness._wait_for_guest_boot('emu1', boot_timeout_sec=1.0)
        self.assertTrue(any('wait-for-device' in c for c in cmds))
        self.assertFalse(any('setenforce 0' in c for c in cmds))

        cmds.clear()
        wait_attempts = [0]

        def fake_exec_recovers(_dev_id, cmd):
            cmds.append(cmd)
            if 'getprop sys.boot_completed' in cmd:
                return {'return_code': '0', 'output': '1\n'}
            if 'wait-for-device' in cmd:
                wait_attempts[0] += 1
                return {'return_code': '124' if wait_attempts[0] == 1 else '0', 'output': ''}
            if 'id -u' in cmd:
                return {'return_code': '0', 'output': '0\n'}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec_recovers
        ticks_ok = itertools.chain([0.0, 0.5, 1.5, 2.5], itertools.repeat(2.5))
        with (
            mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda: next(ticks_ok)),
            mock.patch.object(BASE_MOD.time, 'sleep'),
        ):
            harness._wait_for_guest_boot('emu1', boot_timeout_sec=10.0)
        self.assertEqual(wait_attempts[0], 2)
        self.assertTrue(any('setenforce 0' in c for c in cmds))

    def test_ui_read_only_retry_rejects_stale_onoff_value_without_fresh_delta(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_stale_ui_read')
        stale_log = 'I ChipTool: Device commissioning completed\nOn/Off attribute value: true\n'

        def fake_exec(_dev_id, cmd):
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if 'logcat -d' in cmd:
                return {'output': stale_log}
            return {'output': '', 'return_code': '0'}

        harness.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            res = harness._run_ui_toggle_and_read_steps(
                'emu1', skip_toggle=True, check_state_before_toggle=False
            )
        self.assertTrue(res.toggle_ok)
        self.assertFalse(res.read_ok)

    def test_final_logcat_oracle_accepts_rotated_log_when_interaction_passed(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_rotated_final_oracle')
        rotated_out = 'I ActivityManager: unrelated post-rotation line\n'
        harness.execute_device_cmd = lambda _dev, _cmd: {
            'return_code': '0',
            'output': rotated_out,
        }

        unobserved = BASE_MOD.CommissioningInteractionResult(
            commissioned=True, toggled=True, read_verified=True, commissioning_marker_observed=False
        )
        with self.assertRaises(AssertionError):
            harness._assert_chiptool_logcat_oracles('emu1', unobserved)

        observed = BASE_MOD.CommissioningInteractionResult(
            commissioned=True, toggled=True, read_verified=True, commissioning_marker_observed=True
        )
        harness._assert_chiptool_logcat_oracles('emu1', observed)

        harness.execute_device_cmd = lambda _dev, _cmd: {
            'return_code': '0',
            'output': 'E ChipTool: onCommissioningComplete errorCode: 3\n',
        }
        with self.assertRaises(AssertionError):
            harness._assert_chiptool_logcat_oracles('emu1', observed)

    def test_ui_toggle_and_read_polls_logcat_until_delayed_read_arrives(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_ui_poll_read')
        harness.ONOFF_LOGCAT_CMD = BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD
        log_outputs = [
            'I ChipTool: ready\n',
            'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n',
            'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n',
            (
                'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n'
                'D OnOffClientFragment: On/Off attribute value: true\n'
            ),
        ]

        def fake_exec(_dev, cmd):
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if 'logcat -d' in cmd:
                return {'output': log_outputs.pop(0)}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep') as sleep_mock:
            res = harness._run_ui_toggle_and_read_steps(
                'emu1', skip_toggle=False, check_state_before_toggle=False
            )
        self.assertTrue(res.toggle_ok)
        self.assertTrue(res.read_ok)
        self.assertEqual(log_outputs, [])
        # Open cluster (2 sleeps) + 1 toggle poll sleep + 2 read poll sleeps (< full 5 polls).
        self.assertEqual(sleep_mock.call_count, 5)

    def test_ui_toggle_and_read_retries_after_transient_read_network_error(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_ui_retry_read_on_error')
        harness.ONOFF_LOGCAT_CMD = BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD
        log_outputs = [
            'I ChipTool: ready\n',
            'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n',
            (
                'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n'
                'E CTL: JNI IM Read Error: src/inet/UDPEndPointImplSockets.cpp:481: '
                'OS Error 0x02000065: Network is unreachable\n'
                'E OnOffClientFragment: Error reading onOff attribute\n'
            ),
            (
                'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n'
                'E CTL: JNI IM Read Error: src/inet/UDPEndPointImplSockets.cpp:481: '
                'OS Error 0x02000065: Network is unreachable\n'
                'E OnOffClientFragment: Error reading onOff attribute\n'
                'V OnOffClientFragment: On/Off attribute value: true\n'
            ),
        ]
        tapped_cmds = []

        def fake_exec(_dev, cmd):
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if 'adb shell input tap' in cmd:
                tapped_cmds.append(cmd)
                return {'return_code': '0', 'output': ''}
            if 'logcat -d' in cmd:
                return {'output': log_outputs.pop(0)}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            res = harness._run_ui_toggle_and_read_steps(
                'emu1', skip_toggle=False, check_state_before_toggle=False
            )
        self.assertTrue(res.toggle_ok)
        self.assertTrue(res.read_ok)
        self.assertEqual(log_outputs, [])
        # Open cluster tap + Toggle tap + initial Read tap + 1 retry Read tap.
        self.assertEqual(len(tapped_cmds), 4)

    def test_chiptool_logcat_filter_retains_non_matching_tag_commissioning_failures(self):
        match = re.search(r"grep -E '([^']+)'", BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD)
        self.assertIsNotNone(match)
        filter_re = re.compile(match.group(1))
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_filter_failures')
        passed = BASE_MOD.CommissioningInteractionResult(
            commissioned=True,
            toggled=True,
            read_verified=True,
            commissioning_marker_observed=True,
        )
        for line, expected_code in (
            ('E CustomStatusTag: onCommissioningStatusUpdate stage=kSendNOC errorCode=3', '3'),
            ('I Toast: Commissioning completed with result: 50', '50'),
            ('E CustomFailTag: Commissioning failed with error code: 11', '11'),
        ):
            filtered = '\n'.join(ln for ln in line.splitlines() if filter_re.search(ln))
            self.assertEqual(filtered, line)
            harness.execute_device_cmd = lambda _dev, _cmd, out=filtered: {'return_code': '0', 'output': out}
            with self.assertRaisesRegex(
                AssertionError, rf'non-zero errorCode:\s*{re.escape(expected_code)}\b'
            ):
                harness._assert_chiptool_logcat_oracles('emu1', passed)

    def test_post_commissioning_skip_case_insensitive_and_button3_fallback(self):
        find_skip = BASE_MOD.find_post_commissioning_skip_center
        title_node = '<node text="Device Commissioned Successfully" bounds="[100,500][980,560]"/>'

        # Uppercase textAllCaps rendering on Material/AppCompat AlertDialog neutral button.
        upper_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node text="SKIP (SAVE AS UNASSIGNED)" bounds="[100,1500][500,1600]"/>'
            '</hierarchy>'
        )
        self.assertEqual(find_skip(upper_xml), (300, 1550))

        # Whitespace-padded mixed-case text match.
        padded_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node text="  sKiP (sAvE aS uNaSsIgNeD)  " bounds="[200,1400][600,1500]"/>'
            '</hierarchy>'
        )
        self.assertEqual(find_skip(padded_xml), (400, 1450))

        # Secondary fallback to android:id/button3 when dialog title is present without text match.
        button3_only_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node resource-id="android:id/button1" text="SAVE &amp; FINISH" bounds="[600,1500][900,1600]"/>'
            '<node resource-id="android:id/button3" text="Skip" bounds="[100,1500][500,1600]"/>'
            '</hierarchy>'
        )
        self.assertEqual(find_skip(button3_only_xml), (300, 1550))

        # Secondary fallback also works when android:id/button3 has no text attribute.
        button3_no_text_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node resource-id="android:id/button3" bounds="[120,1520][520,1620]"/>'
            '</hierarchy>'
        )
        self.assertEqual(find_skip(button3_no_text_xml), (320, 1570))

        # End-to-end dismissal taps the uppercase button center when shown.
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_dismiss_upper_dialog')
        dismiss_cmds = []

        def fake_dismiss_exec(_dev, cmd):
            dismiss_cmds.append(cmd)
            return {'return_code': '0', 'output': upper_xml if 'uiautomator dump' in cmd else ''}

        harness.execute_device_cmd = fake_dismiss_exec
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            harness._dismiss_post_commissioning_dialog_if_shown('emu1')
        self.assertIn('adb shell input tap 300 1550', dismiss_cmds)

        # Text match must take precedence over android:id/button3 even if button3 precedes it in XML.
        prefer_text_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node resource-id="android:id/button3" text="Other Neutral" bounds="[10,10][50,50]"/>'
            '<node resource-id="android:id/button2" text="SKIP (SAVE AS UNASSIGNED)" bounds="[200,1400][600,1500]"/>'
            '</hierarchy>'
        )
        self.assertEqual(find_skip(prefer_text_xml), (400, 1450))

        # Invalid bounds on button3 must not return a coordinate.
        bad_bounds_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node resource-id="android:id/button3" text="Skip" bounds="invalid"/>'
            '</hierarchy>'
        )
        self.assertIsNone(find_skip(bad_bounds_xml))

        # Degenerate (zero-area or inverted) bounds on button3 must be skipped.
        for degenerate_bounds in ('[0,0][0,0]', '[200,200][100,100]'):
            with self.subTest(degenerate_bounds=degenerate_bounds):
                degenerate_node = (
                    '<node resource-id="android:id/button3" text="Skip" '
                    f'bounds="{degenerate_bounds}"/>'
                )
                degenerate_only_xml = f'<?xml version="1.0"?><hierarchy>{title_node}{degenerate_node}</hierarchy>'
                self.assertIsNone(find_skip(degenerate_only_xml))

                degenerate_then_valid_xml = (
                    f'<?xml version="1.0"?><hierarchy>{title_node}{degenerate_node}'
                    '<node resource-id="android:id/button3" text="Skip" bounds="[100,1500][500,1600]"/>'
                    '</hierarchy>'
                )
                self.assertEqual(find_skip(degenerate_then_valid_xml), (300, 1550))

        # Negative cases without the post-commissioning dialog title (or without button3/skip text).
        other_dialog_button3_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node text="Other Dialog" bounds="[100,500][980,560]"/>'
            '<node resource-id="android:id/button3" text="Cancel" bounds="[100,1500][500,1600]"/>'
            '</hierarchy>'
        )
        self.assertIsNone(find_skip(other_dialog_button3_xml))

        no_title_upper_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node text="SKIP (SAVE AS UNASSIGNED)" bounds="[100,1500][500,1600]"/>'
            '</hierarchy>'
        )
        self.assertIsNone(find_skip(no_title_upper_xml))

        title_without_skip_xml = (
            f'<?xml version="1.0"?><hierarchy>{title_node}'
            '<node resource-id="android:id/button1" text="SAVE &amp; FINISH" bounds="[600,1500][900,1600]"/>'
            '</hierarchy>'
        )
        self.assertIsNone(find_skip(title_without_skip_xml))

    def test_setup_android_emulator_node_suppresses_gms_ble_scanning(self):
        expected_fragments = (
            'settings put global ble_scan_always_enabled 0 2>/dev/null || true',
            'cmd appops set --uid com.google.android.gms BLUETOOTH_SCAN ignore 2>/dev/null || true',
            'cmd appops set com.google.android.gms BLUETOOTH_SCAN ignore 2>/dev/null || true',
            'pm disable com.google.android.gms/.nearby.discovery.service.DiscoveryService 2>/dev/null || true',
            'pm disable com.google.android.gms/.nearby.messages.service.NearbyMessagesService 2>/dev/null || true',
            'pm disable com.google.android.gms/com.google.location.nearby.direct.service.NearbyDirectService'
            ' 2>/dev/null || true',
            'pm disable com.google.android.gms/.nearby.sharing.ReceiveSurfaceService 2>/dev/null || true',
        )

        # REST init path: configures logcat buffer, suppresses GMS BLE scans, and configures CHIPTool settings.
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_gms_ble_suppression_rest')
        cmds = []
        harness.execute_device_cmd = lambda _dev, cmd: (cmds.append(cmd), {'return_code': '0', 'output': ''})[1]
        with mock.patch.object(harness, '_try_rest_emulator_init', return_value=True):
            harness._setup_android_emulator_node('emu1', boot_timeout_sec=30.0)
        self.assertEqual(len(cmds), 3)
        self.assertIn('logcat -G 16M', cmds[0])
        self.assertTrue(cmds[1].startswith('adb shell "') and cmds[1].endswith('"'))
        for fragment in expected_fragments:
            self.assertIn(fragment, cmds[1])
        for svc in BASE_MOD.GMS_BLE_SCAN_SERVICES:
            self.assertIn(f'pm disable {svc} 2>/dev/null || true', cmds[1])
        self.assertEqual(
            cmds[2],
            f'adb shell "settings put global {BASE_MOD.CHIPTOOL_SKIP_POST_COMMISSIONING_DIALOG_SETTING} 1'
            ' 2>/dev/null || true"',
        )

        # Container fallback path: runs suppression and CHIPTool settings after guest boot and before APK install.
        events = []

        def fake_exec(_dev, cmd):
            if 'logcat -G 16M' in cmd:
                events.append('logcat')
            elif 'ble_scan_always_enabled' in cmd:
                events.append('suppress_gms_ble')
            elif BASE_MOD.CHIPTOOL_SKIP_POST_COMMISSIONING_DIALOG_SETTING in cmd:
                events.append('chiptool_settings')
            return {'return_code': '0', 'output': ''}

        harness_fb = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness_fb.logger = logging.getLogger('test_gms_ble_suppression_fallback')
        harness_fb.execute_device_cmd = fake_exec
        with (
            mock.patch.object(harness_fb, '_try_rest_emulator_init', return_value=False),
            mock.patch.object(
                harness_fb, '_boot_emulator_container_fallback', side_effect=lambda *_a: events.append('boot')
            ),
            mock.patch.object(harness_fb, '_install_chiptool_apk', side_effect=lambda *_a: events.append('install')),
            mock.patch.object(
                harness_fb, '_setup_virtual_bt_pty_bridge', side_effect=lambda *_a: events.append('pty_bridge')
            ),
            mock.patch.object(harness_fb, '_setup_guest_wifi_dhcp', side_effect=lambda *_a: events.append('wifi')),
            mock.patch.object(
                harness_fb, '_configure_post_boot_guest_routes', side_effect=lambda *_a: events.append('routes')
            ),
        ):
            harness_fb._setup_android_emulator_node('emu1', boot_timeout_sec=30.0)
        self.assertEqual(
            events,
            ['boot', 'logcat', 'suppress_gms_ble', 'chiptool_settings', 'install', 'pty_bridge', 'wifi', 'routes'],
        )

        # Non-fatal when GMS is absent or execute_device_cmd raises on GMS or CHIPTool settings (with/without logger).
        raised_calls = 0

        def fake_exec_fail(_dev, cmd):
            nonlocal raised_calls
            if 'ble_scan_always_enabled' in cmd:
                raised_calls += 1
                raise RuntimeError('Unknown package: com.google.android.gms')
            if BASE_MOD.CHIPTOOL_SKIP_POST_COMMISSIONING_DIALOG_SETTING in cmd:
                raised_calls += 1
                raise RuntimeError('settings provider unavailable')
            return {'return_code': '0', 'output': ''}

        for log_obj in (logging.getLogger('test_gms_ble_nonfatal'), None):
            harness_err = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
            harness_err.logger = log_obj
            harness_err.execute_device_cmd = fake_exec_fail
            with mock.patch.object(harness_err, '_try_rest_emulator_init', return_value=True):
                harness_err._setup_android_emulator_node('emu1', boot_timeout_sec=30.0)
        self.assertEqual(raised_calls, 4)

    def test_resolve_onoff_cluster_tap_target(self):
        resolve_target = BASE_MOD._resolve_onoff_cluster_tap_target

        # Exact resource-id and package-qualified :id/onOffClusterBtn take priority over text fallback.
        res_id_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node text="LIGHT ON/OFF &amp; LEVEL CLUSTER" bounds="[10,20][110,120]"/>'
            '<node resource-id="com.google.chip.chiptool:id/onOffClusterBtn" '
            'text="Other" bounds="[200,800][460,1000]"/>'
            '</hierarchy>'
        )
        self.assertEqual(resolve_target(res_id_xml), (True, (330, 900)))

        bare_id_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="onOffClusterBtn" bounds="[100,400][300,600]"/>'
            '</hierarchy>'
        )
        self.assertEqual(resolve_target(bare_id_xml), (True, (200, 500)))

        # Case-insensitive text fallback works when resource-id is absent.
        text_only_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node text="Light On/Off &amp; Level Cluster" bounds="[140,840][520,1040]"/>'
            '</hierarchy>'
        )
        self.assertEqual(resolve_target(text_only_xml), (True, (330, 940)))

        # Degenerate or invalid bounds in valid XML return visible=False so polling continues.
        for bad_bounds in ('[0,0][0,0]', '[400,400][200,200]', 'invalid'):
            with self.subTest(bad_bounds=bad_bounds):
                bad_xml = (
                    '<?xml version="1.0"?><hierarchy>'
                    '<node resource-id="com.google.chip.chiptool:id/onOffClusterBtn" '
                    f'bounds="{bad_bounds}"/>'
                    '</hierarchy>'
                )
                self.assertEqual(resolve_target(bad_xml), (False, None))

        # Non-XML mock strings remain compatible for existing unit tests.
        self.assertEqual(resolve_target('onOffClusterBtn'), (True, None))
        self.assertEqual(resolve_target('LIGHT ON/OFF'), (True, None))
        self.assertEqual(resolve_target('unrelated output'), (False, None))

    def test_open_chiptool_onoff_cluster_polling_and_fallbacks(self):
        ready_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="com.google.chip.chiptool:id/onOffClusterBtn" '
            'text="LIGHT ON/OFF &amp; LEVEL CLUSTER" bounds="[130,850][530,1050]"/>'
            '</hierarchy>'
        )
        empty_xml = '<?xml version="1.0"?><hierarchy><node text="Launcher" bounds="[0,0][1080,1920]"/></hierarchy>'
        degenerate_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="com.google.chip.chiptool:id/onOffClusterBtn" bounds="[0,0][0,0]"/>'
            '</hierarchy>'
        )

        # 1. Immediate XML hit: no am start, taps parsed center.
        harness_imm = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness_imm.logger = logging.getLogger('test_open_onoff_immediate')
        imm_cmds = []

        def fake_imm(_dev, cmd):
            imm_cmds.append(cmd)
            return {'return_code': '0', 'output': ready_xml if 'uiautomator dump' in cmd else ''}

        harness_imm.execute_device_cmd = fake_imm
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            harness_imm._open_chiptool_onoff_cluster('emu1')
        self.assertFalse(any('am start' in c for c in imm_cmds))
        self.assertIn('adb shell input tap 330 950', imm_cmds)

        # 2. Cold start: initial miss -> am start -> degenerate [0,0][0,0] keeps polling -> valid XML hit.
        harness_poll = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness_poll.logger = logging.getLogger('test_open_onoff_poll')
        poll_dumps = iter([empty_xml, empty_xml, degenerate_xml, ready_xml])
        poll_cmds = []

        def fake_poll(_dev, cmd):
            poll_cmds.append(cmd)
            if 'uiautomator dump' in cmd:
                return {'return_code': '0', 'output': next(poll_dumps)}
            return {'return_code': '0', 'output': ''}

        harness_poll.execute_device_cmd = fake_poll
        clock = [100.0]

        def fake_sleep(sec):
            clock[0] += sec

        with (
            mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda: clock[0]),
            mock.patch.object(BASE_MOD.time, 'sleep', side_effect=fake_sleep),
        ):
            harness_poll._open_chiptool_onoff_cluster('emu1', timeout_sec=5.0, poll_interval_sec=0.5)
        self.assertEqual(sum(1 for c in poll_cmds if 'am start' in c), 1)
        self.assertEqual(sum(1 for c in poll_cmds if 'uiautomator dump' in c), 4)
        self.assertIn('adb shell input tap 330 950', poll_cmds)

        # 3. Timeout: falls back to ONOFF_CLUSTER_FALLBACK_COORDS (330, 947) with or without logger.
        for log_obj in (logging.getLogger('test_open_onoff_timeout'), None):
            harness_to = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
            harness_to.logger = log_obj
            to_cmds = []
            harness_to.execute_device_cmd = lambda _d, c, out=to_cmds: (
                out.append(c),
                {'return_code': '0', 'output': empty_xml if 'uiautomator dump' in c else ''},
            )[1]
            to_clock = [0.0]
            with (
                mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda clk=to_clock: clk[0]),
                mock.patch.object(
                    BASE_MOD.time,
                    'sleep',
                    side_effect=lambda s, clk=to_clock: clk.__setitem__(0, clk[0] + s),
                ),
            ):
                harness_to._open_chiptool_onoff_cluster('emu1', timeout_sec=1.0, poll_interval_sec=0.4)
            self.assertEqual(sum(1 for c in to_cmds if 'am start' in c), 1)
            self.assertIn('adb shell input tap 330 947', to_cmds)

        # 4. Non-positive poll_interval_sec clamps cleanly and terminates via timeout without ValueError.
        for bad_interval in (0.0, -1.0):
            with self.subTest(poll_interval_sec=bad_interval):
                harness_clamp = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
                harness_clamp.logger = logging.getLogger('test_open_onoff_clamp')
                clamp_cmds = []
                sleep_calls = []
                harness_clamp.execute_device_cmd = lambda _d, c, out=clamp_cmds: (
                    out.append(c),
                    {'return_code': '0', 'output': empty_xml if 'uiautomator dump' in c else ''},
                )[1]
                clamp_clock = [0.0]

                def fake_clamp_sleep(sec, clk=clamp_clock, calls=sleep_calls):
                    calls.append(sec)
                    clk[0] += sec

                with (
                    mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda clk=clamp_clock: clk[0]),
                    mock.patch.object(BASE_MOD.time, 'sleep', side_effect=fake_clamp_sleep),
                ):
                    harness_clamp._open_chiptool_onoff_cluster(
                        'emu1', timeout_sec=0.12, poll_interval_sec=bad_interval
                    )
                self.assertTrue(all(s > 0 for s in sleep_calls))
                self.assertIn('adb shell input tap 330 947', clamp_cmds)

        # 5. Plain non-XML mock string: no am start, taps fallback coordinates.
        harness_plain = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness_plain.logger = logging.getLogger('test_open_onoff_plain')
        plain_cmds = []
        harness_plain.execute_device_cmd = lambda _d, c: (
            plain_cmds.append(c),
            {'return_code': '0', 'output': 'onOffClusterBtn' if 'uiautomator dump' in c else ''},
        )[1]
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            harness_plain._open_chiptool_onoff_cluster('emu1')
        self.assertFalse(any('am start' in c for c in plain_cmds))
        self.assertIn('adb shell input tap 330 947', plain_cmds)


class RealChipTestBaseIntegrationTest(unittest.TestCase):
    """Verifies real CHIPVirtualHome._run_test_body teardown, bounded logs, and preconditions."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.real_base = _load_real_chip_test_base()

    def _load_suite_with_real_base(self, mod_tag: str, filename: str, diag_calls: list):
        return _load_cirque_test_module(
            f'{mod_tag}_real_base',
            filename,
            chip_test_base=self.real_base,
            diag_fn=lambda home, ts: diag_calls.append((home, ts)),
        )

    def _assert_run_test_body_forwards_for_suite(self, tag: str, filename: str, cls_name: str) -> None:
        with tempfile.TemporaryDirectory() as log_dir:
            diag_calls = []
            mod = self._load_suite_with_real_base(tag, filename, diag_calls)
            harness = getattr(mod, cls_name)({})
            harness.logger = logging.getLogger(f'test_{tag}_ok')
            harness.setup = lambda: None
            harness.test_routine = lambda: None
            harness.non_ap_devices = [{'id': 'abcd1234efgh', 'type': 'CHIPEndDevice'}]
            harness.get_device_log = mock.MagicMock(return_value=b'device-log\n')
            harness.query_api = mock.MagicMock(return_value=b'diag-out\n')
            with mock.patch.dict(os.environ, {'DEVICE_LOG_DIR': log_dir}):
                result = harness._run_test_body(save_logs=True)
            self.assertEqual(result, (self.real_base.TestResult.OK, False))
            harness.get_device_log.assert_called_once_with(
                'abcd1234efgh', timeout=self.real_base.REQUEST_TIMEOUT_SEC, deadline=None
            )
            self.assertEqual(len(diag_calls), 1)
            if cls_name == 'TestAndroidBleThreadMobileDevice':
                self.assertGreater(harness.query_api.call_count, 0)

    def test_run_test_body_forwards_timeout_and_deadline_across_all_suites(self):
        suites = (
            ('thread', 'AndroidBleThreadMobileDeviceTest.py', 'TestAndroidBleThreadMobileDevice'),
            ('wifi', 'AndroidBleWiFiMobileDeviceTest.py', 'TestAndroidBleWiFiMobileDevice'),
            ('casting', 'AndroidTvCastingTest.py', 'AndroidTvCastingTest'),
        )
        for tag, filename, cls_name in suites:
            with self.subTest(suite=cls_name):
                self._assert_run_test_body_forwards_for_suite(tag, filename, cls_name)

    def _assert_run_test_body_skips_expired_for_suite(self, tag: str, filename: str, cls_name: str) -> None:
        with tempfile.TemporaryDirectory() as log_dir:
            diag_calls = []
            mod = self._load_suite_with_real_base(tag, filename, diag_calls)
            harness = getattr(mod, cls_name)({})
            harness.logger = logging.getLogger(f'test_{tag}_expired')
            harness.setup = lambda: None
            harness.test_routine = lambda: None
            harness._cleanup_deadline = time.monotonic() - 1.0
            harness.non_ap_devices = [{'id': 'abcd1234efgh', 'type': 'CHIPEndDevice'}]
            harness.get_device_log = mock.MagicMock(return_value=b'device-log\n')
            harness.query_api = mock.MagicMock(return_value=b'diag-out\n')
            with mock.patch.dict(os.environ, {'DEVICE_LOG_DIR': log_dir}):
                result = harness._run_test_body(save_logs=True)
            self.assertEqual(result, (self.real_base.TestResult.OK, False))
            harness.get_device_log.assert_not_called()
            self.assertEqual(diag_calls, [])
            harness.query_api.assert_not_called()

    def test_run_test_body_skips_slow_diagnostics_when_deadline_expired(self):
        suites = (
            ('thread_exp', 'AndroidBleThreadMobileDeviceTest.py', 'TestAndroidBleThreadMobileDevice'),
            ('wifi_exp', 'AndroidBleWiFiMobileDeviceTest.py', 'TestAndroidBleWiFiMobileDevice'),
            ('casting_exp', 'AndroidTvCastingTest.py', 'AndroidTvCastingTest'),
        )
        for tag, filename, cls_name in suites:
            with self.subTest(suite=cls_name):
                self._assert_run_test_body_skips_expired_for_suite(tag, filename, cls_name)

    def test_sigterm_deadline_skips_slow_emulator_diag_and_collects_bounded_logs(self):
        diag_calls = []
        mod = self._load_suite_with_real_base('wifi_sigterm', 'AndroidBleWiFiMobileDeviceTest.py', diag_calls)
        harness = mod.TestAndroidBleWiFiMobileDevice({})
        harness.logger = logging.getLogger('test_wifi_sigterm')
        harness.home_id = 'home-sigterm'
        harness.non_ap_devices = [{'id': 'emu123456789', 'type': 'android_emulator'}]
        harness.get_device_log = mock.MagicMock(return_value=b'emu-container\n')
        harness.query_api = mock.MagicMock(return_value=b'bounded-out\n')
        active_deadline = time.monotonic() + 12.0
        with tempfile.TemporaryDirectory() as log_dir, mock.patch.dict(os.environ, {'DEVICE_LOG_DIR': log_dir}):
            harness.save_device_logs(timeout=600, deadline=active_deadline)
            saved = sorted(os.listdir(log_dir))
        self.assertEqual(diag_calls, [])
        self.assertEqual(harness.query_api.call_count, len(BASE_MOD.BOUNDED_EMULATOR_DIAG_SPECS))
        cmds = [call.args[1][2] for call in harness.query_api.call_args_list]
        self.assertIn('timeout 15 adb logcat -d -t 2000', cmds)
        self.assertTrue(any('logcat-tail.log' in name for name in saved))
        self.assertTrue(any('emulator.log' in name for name in saved))
        self.assertTrue(any('pty-bridge.log' in name for name in saved))

    def test_thread_diagnostics_stops_mid_loop_when_deadline_expires(self):
        mod = self._load_suite_with_real_base('thread_mid', 'AndroidBleThreadMobileDeviceTest.py', [])
        harness = mod.TestAndroidBleThreadMobileDevice({})
        harness.logger = logging.getLogger('test_thread_mid')
        harness.home_id = 'home-mid'
        harness.non_ap_devices = [
            {'id': 'abcd1234efgh', 'type': 'CHIPEndDevice'},
            {'id': 'efgh5678ijkl', 'type': 'ThreadBorderRouter'},
        ]
        clock = {'now': 100.0}

        def fake_query(*_args, **_kwargs):
            clock['now'] = 200.0
            return b'first-cmd\n'

        harness.query_api = mock.MagicMock(side_effect=fake_query)
        with tempfile.TemporaryDirectory() as log_dir, mock.patch.dict(
            os.environ, {'DEVICE_LOG_DIR': log_dir}
        ), mock.patch.object(mod.time, 'monotonic', side_effect=lambda: clock['now']):
            harness._save_thread_diagnostics(12345, deadline=150.0)

        self.assertEqual(harness.query_api.call_count, 1)

    def test_tv_casting_preconditions_gate_run_test_and_setup(self):
        mod = self._load_suite_with_real_base('casting_precond', 'AndroidTvCastingTest.py', [])
        harness = mod.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting_precond')
        harness.initialize_home = mock.MagicMock()

        with mock.patch.object(mod.os.path, 'exists', return_value=False):
            self.assertEqual(harness.run_test(), self.real_base.TestResult.TEST_FAILURE)
            with self.assertRaises(AssertionError):
                harness.setup()
            harness.initialize_home.assert_not_called()

        failed_inspect = mod.subprocess.CompletedProcess(args=['docker', 'image', 'inspect'], returncode=1)
        with mock.patch.object(mod.os.path, 'exists', return_value=True), mock.patch.object(
            mod.subprocess, 'run', return_value=failed_inspect
        ):
            self.assertEqual(harness.run_test(), self.real_base.TestResult.TEST_FAILURE)
            with self.assertRaises(AssertionError):
                harness.setup()
            harness.initialize_home.assert_not_called()

    def _assert_precondition_patch_gates_suite(self, tag: str, filename: str, cls_name: str) -> None:
        mod = self._load_suite_with_real_base(tag, filename, [])
        harness = getattr(mod, cls_name)({})
        harness.logger = logging.getLogger(f'test_{tag}')
        harness.initialize_home = mock.MagicMock()
        with mock.patch.object(mod, '_check_android_preconditions', return_value=False):
            self.assertEqual(harness.run_test(), self.real_base.TestResult.TEST_FAILURE)
            self.assertRaises(AssertionError, harness.setup)
            harness.initialize_home.assert_not_called()

    def test_module_level_precondition_patch_gates_all_suites(self):
        suites = (
            ('thread_patch', 'AndroidBleThreadMobileDeviceTest.py', 'TestAndroidBleThreadMobileDevice'),
            ('wifi_patch', 'AndroidBleWiFiMobileDeviceTest.py', 'TestAndroidBleWiFiMobileDevice'),
            ('casting_patch', 'AndroidTvCastingTest.py', 'AndroidTvCastingTest'),
        )
        for tag, filename, cls_name in suites:
            with self.subTest(suite=cls_name):
                self._assert_precondition_patch_gates_suite(tag, filename, cls_name)

    def test_dump_emulator_diagnostics_real_http_stalled_adb_completes_remaining_cmds(self):
        mod = self._load_suite_with_real_base(
            'diag_http_timeout', os.path.join('helper', 'AndroidCirqueTestBase.py'), []
        )
        stop_event = threading.Event()
        seen_paths = []
        completed_paths = []

        class _StalledAdbDiagHandler(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def do_GET(self):
                seen_paths.append(self.path)
                if 'adb' in self.path:
                    stop_event.wait(timeout=2.5)
                    self.close_connection = True
                    return
                completed_paths.append(self.path)
                body = b'{"return_code": "0", "output": "diag-ok\\n"}'
                self.send_response(200)
                self.send_header('Content-Type', 'application/json')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, fmt, *args):
                del fmt, args

        class _DaemonServer(http.server.ThreadingHTTPServer):
            daemon_threads = True

        server = _DaemonServer(('127.0.0.1', 0), _StalledAdbDiagHandler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            harness = mod.AndroidCirqueTestBase(f'http://127.0.0.1:{server.server_address[1]}/', {})
            harness.home_id = 'home-1'
            harness.logger = logging.getLogger('test_diag_real_http')
            t0 = time.monotonic()
            with (
                mock.patch.object(mod, 'EMULATOR_DIAG_CMD_TIMEOUT_SEC', 0.25),
                self.assertLogs(harness.logger, level='WARNING') as logs,
            ):
                harness._dump_emulator_diagnostics('emu-1')
            elapsed = time.monotonic() - t0
        finally:
            stop_event.set()
            server.shutdown()
            server.server_close()
            thread.join(timeout=2.0)

        self.assertLess(elapsed, 2.0)
        self.assertEqual(len(seen_paths), len(mod.EMULATOR_DIAG_CMDS))
        self.assertEqual(len(completed_paths), len(mod.EMULATOR_DIAG_CMDS) - 1)
        for marker in ('kvm', 'loadavg', 'emulator.log'):
            self.assertTrue(any(marker in p for p in completed_paths), completed_paths)
        self.assertTrue(any('adb devices -l' in line for line in logs.output), logs.output)


class RealChipTestBaseDeadlineTest(unittest.TestCase):
    """Tests real CHIPTestBase query_api deadline clamping."""

    def test_query_api_clamps_timeout_to_remaining_deadline(self):
        real_base = _load_real_chip_test_base()
        home = real_base.CHIPVirtualHome('http://127.0.0.1:5000', {})
        fake_resp = mock.MagicMock()
        fake_resp.__enter__.return_value = fake_resp
        fake_resp.__exit__.return_value = False
        fake_resp.status_code = 200
        fake_resp.raw = io.BytesIO(b'{"return_code": "0", "output": "ok"}')
        fake_resp.raise_for_status.return_value = None

        with mock.patch.object(real_base.requests, 'get', return_value=fake_resp) as get_mock:
            deadline = time.monotonic() + 2.0
            res = home.query_api('device_cmd', ['h1', 'd1', 'echo hi'], timeout=60.0, deadline=deadline)
            self.assertEqual(res['output'], 'ok')
            _, kwargs = get_mock.call_args
            self.assertLessEqual(kwargs['timeout'], 2.5)
            self.assertGreater(kwargs['timeout'], 0.0)


class ReviewHardeningRegressionTest(unittest.TestCase):
    """Covers review hardening regressions across REST, UI automation, boot, and casting helpers."""

    def test_try_rest_onoff_read_requires_true_attribute_value(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_rest_read_value')
        for payload, expected in (
            ({'status': 'success', 'value': 'true'}, True),
            ({'status': 'success', 'value': '1'}, True),
            ({'status': 'success', 'value': True}, True),
            ({'status': 'success', 'value': 'false'}, False),
            ({'status': 'success', 'value': '0'}, False),
            ({'status': 'success'}, False),
            ({'status': 'failed', 'value': 'true'}, False),
        ):
            harness.query_api = lambda *_a, p=payload, **_kw: p
            self.assertIs(harness._try_rest_onoff_read('emu1'), expected, f'payload={payload!r}')

    def test_fake_assert_true_enforces_strict_bool_parity(self):
        fake_mod = _make_fake_chip_test_base()
        home = fake_mod.CHIPVirtualHome()
        home.assertTrue(True)
        for non_bool in ('non-empty', 1, [1], re.search('a', 'a')):
            with self.assertRaises(AssertionError):
                home.assertTrue(non_bool)

    def test_hci_index_from_mapping_handles_str_and_rejects_bool_or_malformed(self):
        self.assertEqual(BASE_MOD._hci_index_from_mapping({'ble_adapt_id': 2}), 2)
        self.assertEqual(BASE_MOD._hci_index_from_mapping({'ble_adapt_id': '3'}), 3)
        self.assertIsNone(BASE_MOD._hci_index_from_mapping({'ble_adapt_id': True}))
        self.assertEqual(BASE_MOD._hci_index_from_mapping({'ble_adapt': 'hci4'}), 4)
        self.assertIsNone(BASE_MOD._hci_index_from_mapping({'ble_adapt': 'hciXYZ'}))

    def test_isolate_eth0_and_assert_eth0_isolated(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_eth0_iso')
        harness.execute_device_cmd = lambda _dev, cmd: (
            {'return_code': '0', 'output': '0x1002\n'} if 'flags' in cmd else {'return_code': '0', 'output': ''}
        )
        harness._isolate_eth0('dev1')
        harness._assert_eth0_isolated(['dev1'])

        harness.execute_device_cmd = lambda _dev, _cmd: {'return_code': '1', 'output': 'Operation not permitted'}
        with self.assertRaises(AssertionError):
            harness._isolate_eth0('dev1')

        harness.execute_device_cmd = lambda _dev, cmd: (
            {'return_code': '0', 'output': '2: eth0 inet 172.17.0.2/16'}
            if 'addr show' in cmd
            else {'return_code': '0', 'output': '0x1002'}
        )
        with self.assertRaises(AssertionError):
            harness._assert_eth0_isolated(['dev1'])

        harness.execute_device_cmd = lambda _dev, cmd: (
            {'return_code': '0', 'output': '0x1003\n'} if 'flags' in cmd else {'return_code': '0', 'output': ''}
        )
        with self.assertRaises(AssertionError):
            harness._assert_eth0_isolated(['dev1'])

    def test_ui_toggle_waits_for_slow_toggle_before_tapping_read(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_slow_toggle')
        taps = []
        # before_out -> 2 polls without toggle -> 3rd poll has toggle -> read poll has true
        log_outputs = [
            'I ChipTool: ready\n',
            'I ChipTool: ready\n',
            'I ChipTool: ready\n',
            'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n',
            (
                'I ChipTool: ready\n'
                'D OnOffClientFragment: Toggle command success\n'
                'D OnOffClientFragment: On/Off attribute value: true\n'
            ),
        ]

        def fake_exec(_dev, cmd):
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
            if 'input tap' in cmd:
                taps.append(cmd)
                return {'return_code': '0', 'output': ''}
            if 'logcat -d' in cmd:
                return {'output': log_outputs.pop(0)}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            res = harness._run_ui_toggle_and_read_steps('emu1', skip_toggle=False, check_state_before_toggle=False)
        self.assertTrue(res.toggle_ok)
        self.assertTrue(res.read_ok)
        self.assertEqual(log_outputs, [])
        self.assertIn('537 730', taps[-2])
        self.assertIn('166 884', taps[-1])

    def test_ui_toggle_and_read_tap_buttons_resolved_by_resource_id(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_onoff_resource_ids')
        taps = []
        ui_xml = (
            '<?xml version="1.0" encoding="UTF-8"?><hierarchy rotation="0">'
            '<node resource-id="com.google.chip.chiptool:id/onOffClusterBtn" '
            'bounds="[10,10][110,60]" text="Light On/Off" />'
            '<node resource-id="com.google.chip.chiptool:id/toggleBtn" bounds="[400,1000][600,1100]" text="Toggle" />'
            '<node resource-id="com.google.chip.chiptool:id/readBtn" bounds="[100,1200][300,1300]" text="Read" />'
            '</hierarchy>'
        )
        log_outputs = [
            'I ChipTool: ready\n',
            'I ChipTool: ready\nD OnOffClientFragment: Toggle command success\n',
            (
                'I ChipTool: ready\n'
                'D OnOffClientFragment: Toggle command success\n'
                'D OnOffClientFragment: On/Off attribute value: true\n'
            ),
        ]

        def fake_exec(_dev, cmd):
            if 'uiautomator dump' in cmd:
                return {'output': ui_xml}
            if 'input tap' in cmd:
                taps.append(cmd)
                return {'return_code': '0', 'output': ''}
            if 'logcat -d' in cmd:
                return {'output': log_outputs.pop(0)}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            res = harness._run_ui_toggle_and_read_steps('emu1', skip_toggle=False, check_state_before_toggle=False)
        self.assertTrue(res.toggle_ok)
        self.assertTrue(res.read_ok)
        self.assertEqual(
            taps,
            [
                'adb shell input tap 60 35',
                'adb shell input tap 500 1050',
                'adb shell input tap 200 1250',
            ],
        )
        self.assertFalse(any('537 730' in t or '166 884' in t for t in taps))

    def test_find_resource_id_center_matches_exact_and_package_scoped_ids(self):
        xml = (
            '<hierarchy><node resource-id="pkg:id/readBtnExtra" bounds="[0,0][10,10]" />'
            '<node resource-id="pkg:id/readBtn" bounds="[20,20][40,60]" /></hierarchy>'
        )
        self.assertEqual(BASE_MOD.find_resource_id_center(xml, 'readBtn'), (30, 40))
        bare_id_xml = '<hierarchy><node resource-id="readBtn" bounds="[0,0][4,4]" /></hierarchy>'
        self.assertEqual(BASE_MOD.find_resource_id_center(bare_id_xml, 'readBtn'), (2, 2))
        self.assertIsNone(BASE_MOD.find_resource_id_center(xml, 'toggleBtn'))
        self.assertIsNone(BASE_MOD.find_resource_id_center('not xml', 'readBtn'))

    def test_wifi_verify_guest_ping_rejects_duplicate_controller_ip(self):
        harness = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        harness.logger = logging.getLogger('test_dup_ip')
        harness.execute_device_cmd = lambda _dev, cmd: (
            {'return_code': '0', 'output': 'inet 10.0.1.2/24 brd 10.0.1.255 scope global wlan0'}
            if 'addr show' in cmd
            else {'return_code': '0', 'output': '2 packets transmitted, 2 received, 0% packet loss'}
        )
        with (
            mock.patch.object(
                WIFI_MOD, 'wait_for_device_wlan0_ipv4', return_value='10.0.1.2'
            ),
            self.assertRaises(AssertionError),
        ):
            harness._verify_guest_wlan0_ping('emu1', 'dev1')

    def test_try_rest_emulator_init_falls_back_only_on_404_and_fails_fast_otherwise(self):
        resp_404 = requests.Response()
        resp_404.status_code = 404
        resp_500 = requests.Response()
        resp_500.status_code = 500
        resp_500._content = b'404 mention in 500 body'
        err_404 = RuntimeError('not found')
        err_404.status_code = 404

        for exc_404 in (
            requests.exceptions.HTTPError('404 Not Found', response=resp_404),
            err_404,
        ):
            harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
            harness.logger = logging.getLogger('test_init_404')
            harness.query_api = mock.MagicMock(side_effect=exc_404)
            self.assertFalse(harness._try_rest_emulator_init('emu1', 30.0))

        for fatal_exc in (
            requests.exceptions.Timeout('init timed out'),
            requests.exceptions.HTTPError('500 Server Error', response=resp_500),
            requests.exceptions.ConnectionError('connection refused'),
            requests.exceptions.JSONDecodeError('bad json', '<html>502</html>', 0),
            RuntimeError('device returned error 404'),
        ):
            with self.subTest(fatal_exc=type(fatal_exc).__name__):
                harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
                harness.logger = logging.getLogger('test_init_fail_fast')
                harness.query_api = mock.MagicMock(side_effect=fatal_exc)
                harness._dump_emulator_diagnostics = mock.MagicMock()
                harness._boot_emulator_container_fallback = mock.MagicMock()
                with self.assertRaises(AssertionError):
                    harness._setup_android_emulator_node('emu1', boot_timeout_sec=30.0)
                harness._dump_emulator_diagnostics.assert_called_once_with('emu1')
                harness._boot_emulator_container_fallback.assert_not_called()

    def test_polling_commands_have_shell_timeout_guards(self):
        bounded_adb_cmds = tuple(
            cmd for cmd, _suffix in BASE_MOD.BOUNDED_EMULATOR_DIAG_SPECS if 'adb ' in cmd
        )
        self.assertTrue(bounded_adb_cmds)
        for cmd in (
            BASE_MOD.CHIPTOOL_LOGCAT_FILTER_CMD,
            BASE_MOD.COMMISSION_LOGCAT_POLL_CMD,
            BASE_MOD.UI_DUMP_CMD,
            CASTING_MOD.CASTING_UI_DUMP_CMD,
            *bounded_adb_cmds,
        ):
            self.assertRegex(cmd, r'^timeout\s+\d+\s+adb\b')

        casting = CASTING_MOD.AndroidTvCastingTest({})
        casting.logger = logging.getLogger('test_casting_poll_timeouts')
        seen = []

        def fake_exec(_cid, cmd):
            seen.append(cmd)
            if '__CIRQUE_CONN__' in cmd:
                return {
                    'return_code': '0',
                    'output': (
                        'Wifi is connected\n__CIRQUE_CONN__\n'
                        'NetworkAgentInfo{WIFI CONNECTED}\n__CIRQUE_IP__\ninet 10.0.1.12/24'
                    ),
                }
            if 'logcat -d' in cmd:
                return {
                    'return_code': '0',
                    'output': 'Discovered CastingPlayer deviceId: 1\nSuccessfully connected to CastingPlayer\n',
                }
            return {'return_code': '0', 'output': ''}

        casting.execute_device_cmd = fake_exec
        casting._apply_emulator_wifi_routes = mock.MagicMock()
        casting._ensure_emulator_wifi_ready('c1', timeout_sec=5.0)
        casting._wait_for_casting_discovery('c1', timeout_sec=5.0)
        casting._wait_for_casting_connection('c1', timeout_sec=5.0)
        casting._wait_for_logcat('c1', r'Discovered CastingPlayer', timeout_sec=5.0)
        polling_cmds = [c for c in seen if '__CIRQUE_CONN__' in c or 'logcat -d' in c]
        self.assertTrue(all(re.match(r'^timeout\s+\d+\s+adb\b', c) for c in polling_cmds), polling_cmds)
        self.assertFalse(any('--since' in c for c in seen), seen)

    def test_wait_for_guest_boot_verifies_root_uid_and_checks_setenforce(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_boot_root_uid')
        id_outputs = ['2000\n', '0\n']
        cmds = []

        def fake_exec(_dev, cmd):
            cmds.append(cmd)
            if 'getprop sys.boot_completed' in cmd:
                return {'return_code': '0', 'output': '1\n'}
            if 'id -u' in cmd:
                return {'return_code': '0', 'output': id_outputs.pop(0)}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec
        ticks = itertools.chain([0.0, 0.5, 1.5, 2.5], itertools.repeat(2.5))
        with (
            mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda: next(ticks)),
            mock.patch.object(BASE_MOD.time, 'sleep'),
        ):
            harness._wait_for_guest_boot('emu1', boot_timeout_sec=10.0)
        self.assertEqual(id_outputs, [])
        self.assertEqual(sum('setenforce 0' in c for c in cmds), 1)
        self.assertTrue(
            all(
                re.match(r'^timeout\s+\d+\s+adb\b', c)
                for c in cmds
                if 'getprop' in c or 'id -u' in c or 'setenforce' in c
            )
        )

        harness_fail = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness_fail.logger = logging.getLogger('test_boot_setenforce_fail')

        def fake_setenforce_fail(_d, c):
            if 'getprop' in c:
                return {'return_code': '0', 'output': '1\n'}
            if 'id -u' in c:
                return {'return_code': '0', 'output': '0\n'}
            if 'setenforce' in c:
                return {'return_code': '1', 'output': 'Permission denied'}
            return {'return_code': '0', 'output': ''}

        harness_fail.execute_device_cmd = fake_setenforce_fail
        ticks2 = itertools.chain([0.0, 0.5], itertools.repeat(0.5))
        with (
            mock.patch.object(BASE_MOD.time, 'monotonic', side_effect=lambda: next(ticks2)),
            mock.patch.object(BASE_MOD.time, 'sleep'),
            self.assertRaises(AssertionError),
        ):
            harness_fail._wait_for_guest_boot('emu1', boot_timeout_sec=10.0)

    def test_setup_virtual_bt_pty_bridge_quotes_paths_and_checks_push_chmod(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_pty_bridge')
        harness.query_api = lambda *_a, **_kw: {'hci_port': 23458}
        cmds = []
        harness.execute_device_cmd = lambda _d, c: (cmds.append(c), {'return_code': '0', 'output': ''})[1]
        with (
            mock.patch.object(BASE_MOD, 'CHIP_REPO_STR', '/tmp/path with spaces'),
            mock.patch.object(BASE_MOD.time, 'sleep'),
        ):
            harness._setup_virtual_bt_pty_bridge('emu1')
        self.assertIn("'/tmp/path with spaces/third_party/cirque/repo/cirque/virtual_bt/android/pty_bridge'", cmds[0])

        for fail_match in ('adb push', 'chmod 755'):
            harness_fail = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
            harness_fail.logger = logging.getLogger('test_pty_bridge_fail')
            harness_fail.query_api = lambda *_a, **_kw: {'hci_port': 23458}
            harness_fail.execute_device_cmd = lambda _d, c, m=fail_match: {
                'return_code': '1' if m in c else '0',
                'output': 'err',
            }
            with mock.patch.object(BASE_MOD.time, 'sleep'), self.assertRaises(AssertionError):
                harness_fail._setup_virtual_bt_pty_bridge('emu1')

    def test_try_rest_onoff_toggle_ambiguity_and_reset_to_home_action(self):
        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_toggle_ambiguity')

        resp_404 = requests.Response()
        resp_404.status_code = 404
        resp_500 = requests.Response()
        resp_500.status_code = 500
        pool = urllib3.HTTPConnectionPool('127.0.0.1', port=1)
        read_timeout_conn = requests.exceptions.ConnectionError(
            urllib3.exceptions.ReadTimeoutError(pool, '/', 'read timed out')
        )
        err_404 = RuntimeError('not found')
        err_404.status_code = 404

        for non_ambig in (
            requests.exceptions.HTTPError('404', response=resp_404),
            err_404,
            requests.exceptions.ConnectionError('connection refused'),
            ConnectionRefusedError('refused'),
        ):
            harness.query_api = mock.MagicMock(side_effect=non_ambig)
            self.assertEqual(harness._try_rest_onoff_toggle('emu1'), (False, False))

        for ambig in (
            requests.exceptions.Timeout('read timed out'),
            TimeoutError('timed out'),
            read_timeout_conn,
            requests.exceptions.HTTPError('500', response=resp_500),
            RuntimeError('404'),
            RuntimeError('in-flight failure'),
        ):
            harness.query_api = mock.MagicMock(side_effect=ambig)
            self.assertEqual(harness._try_rest_onoff_toggle('emu1'), (False, True))

        # On 404/ConnectionError, UI fallback must toggle directly without probing first.
        harness.query_api = mock.MagicMock(side_effect=requests.exceptions.ConnectionError('refused'))
        with mock.patch.object(
            harness, '_trigger_ui_toggle_and_read', return_value=BASE_MOD.ToggleReadResult(True, True)
        ) as ui_mock, mock.patch.object(harness, '_dismiss_post_commissioning_dialog_if_shown'):
            harness._interact_onoff_with_ui_fallback('emu1')
        ui_mock.assert_called_once_with(
            'emu1', skip_toggle=False, check_state_before_toggle=False, record_video=False
        )

        # Verify RESET_TO_HOME action and removal of require_toggle_marker.
        self.assertFalse(hasattr(BASE_MOD.ToggleReadResult(True, True), 'require_toggle_marker'))
        self.assertFalse(hasattr(BASE_MOD.CommissioningInteractionResult(True, True, True), 'require_toggle_marker'))
        reset_cmds = []
        dumps = iter([
            '<?xml version="1.0"?><hierarchy/>',
            (
                '<?xml version="1.0"?><hierarchy>'
                '<node resource-id="com.google.chip.chiptool:id/onOffClusterBtn" bounds="[0,0][100,100]"/>'
                '</hierarchy>'
            ),
        ])
        harness.execute_device_cmd = lambda _d, c: (
            reset_cmds.append(c),
            {'return_code': '0', 'output': next(dumps) if 'uiautomator dump' in c else ''},
        )[1]
        with mock.patch.object(BASE_MOD.time, 'sleep'):
            harness._open_chiptool_onoff_cluster('emu1', timeout_sec=1.0, poll_interval_sec=0.1)
        start_cmds = [c for c in reset_cmds if 'am start' in c]
        self.assertEqual(len(start_cmds), 1)
        self.assertIn('-a com.google.chip.chiptool.action.RESET_TO_HOME', start_cmds[0])

    def test_wifi_and_thread_rest_fallback_restricted_to_404_and_ra_loop_bounded(self):
        resp_500 = requests.Response()
        resp_500.status_code = 500
        resp_404 = requests.Response()
        resp_404.status_code = 404
        resp_404.headers['Content-Type'] = 'text/html; charset=utf-8'

        for mod, cls_name, fallback_attr, kwargs in (
            (WIFI_MOD, 'TestAndroidBleWiFiMobileDevice', '_commission_wifi_via_intent', {}),
            (
                THREAD_MOD,
                'TestAndroidBleThreadMobileDevice',
                '_provision_thread_network_via_adb_and_otctl',
                {'tbr_dataset': {'channel': 15}},
            ),
        ):
            for non_404_exc in (
                requests.exceptions.Timeout('timeout'),
                requests.exceptions.HTTPError('500', response=resp_500),
                requests.exceptions.ConnectionError('refused'),
            ):
                harness = getattr(mod, cls_name)({})
                harness.logger = logging.getLogger('test_rest_404_only')
                harness.query_api = mock.MagicMock(side_effect=non_404_exc)
                with (
                    mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'intent'),
                    mock.patch.object(harness, fallback_attr) as fb_mock,
                    self.assertRaises(AssertionError),
                ):
                    harness._commission_and_interact_chiptool('emu1', **kwargs)
                fb_mock.assert_not_called()

            harness_404 = getattr(mod, cls_name)({})
            harness_404.logger = logging.getLogger('test_rest_404_fallback')
            harness_404.query_api = mock.MagicMock(
                side_effect=requests.exceptions.HTTPError('404', response=resp_404)
            )
            with (
                mock.patch.object(THREAD_MOD, 'CHIPTOOL_THREAD_TRIGGER', 'intent'),
                mock.patch.object(harness_404, fallback_attr, return_value=True) as fb_mock,
                mock.patch.object(
                    harness_404, '_interact_onoff_with_ui_fallback', return_value=BASE_MOD.ToggleReadResult(True, True)
                ),
            ):
                res = harness_404._commission_and_interact_chiptool('emu1', **kwargs)
            self.assertTrue(res.succeeded)
            fb_mock.assert_called_once()

        self.assertIs(WIFI_MOD.DEVICE_CONFIG['device1'].get('wifi_accept_ra'), False)
        wifi_harness = WIFI_MOD.TestAndroidBleWiFiMobileDevice({})
        wifi_harness.logger = logging.getLogger('test_wifi_ra_guard')
        wifi_cmds = []
        wifi_harness.execute_device_cmd = lambda _d, c: (wifi_cmds.append(c), {'return_code': '0', 'output': ''})[1]
        wifi_harness._isolate_eth0_and_start_avahi('emu1', ['dev1'])
        ra_cmd = next(c for c in wifi_cmds if 'accept_ra' in c)
        for forbidden in (
            'nohup',
            'while sleep',
            'while true',
            'sleep 0.3',
            '/tmp/wlan0_ra_guard.pid',
            'read -r',
            '/proc/sys/',
        ):
            self.assertNotIn(forbidden, ra_cmd)

        outer_argv = shlex.split(ra_cmd)
        self.assertEqual(len(outer_argv), 3)
        self.assertEqual(outer_argv[:2], ['sh', '-c'])
        ra_setup = outer_argv[2]
        self.assertIn('ip -6 addr flush dev wlan0 scope global dynamic', ra_setup)
        self.assertIsNone(
            re.search(r'ip -6 addr flush dev wlan0 scope global(?!\s+dynamic\b)', ra_setup),
            f'Unexpected unscoped global IPv6 flush in ra_setup: {ra_setup}',
        )

        shells = []
        seen_realpaths = set()
        for shell_name in ('dash', 'bash', 'sh'):
            shell_path = shutil.which(shell_name)
            if shell_path:
                resolved = os.path.realpath(shell_path)
                if resolved not in seen_realpaths:
                    seen_realpaths.add(resolved)
                    shells.append(shell_path)
        self.assertTrue(shells, 'Expected at least one POSIX shell (dash/bash/sh)')

        static_ula = 'inet6 fd11:22::ff:fe00:20b/64 scope global nodad'
        dynamic_slaac = 'inet6 fd11:22::a1b2:c3d4/64 scope global dynamic mngtmpaddr'
        link_local = 'inet6 fe80::ff:fe00:20b/64 scope link'
        expected_sysctls = (
            'net.ipv6.conf.vwifi_phy.disable_ipv6=1',
            'net.ipv6.conf.all.accept_ra=0',
            'net.ipv6.conf.default.accept_ra=0',
            'net.ipv6.conf.default.autoconf=0',
            'net.ipv6.conf.wlan0.accept_ra=0',
            'net.ipv6.conf.wlan0.autoconf=0',
        )

        for shell in shells:
            subprocess.run([shell, '-n', '-c', ra_setup], check=True)
            for sysctl_readonly in (False, True):
                with tempfile.TemporaryDirectory() as tmp_dir:
                    sysctl_log = os.path.join(tmp_dir, 'sysctl.log')
                    ip_log = os.path.join(tmp_dir, 'ip.log')
                    addr_state = os.path.join(tmp_dir, 'wlan0_addrs.txt')
                    with open(addr_state, 'w', encoding='utf-8') as addr_f:
                        addr_f.write(f'{static_ula}\n{dynamic_slaac}\n{link_local}\n')

                    sysctl_exit = (
                        'echo "sysctl: setting key: Read-only file system" >&2\nexit 255\n'
                        if sysctl_readonly
                        else 'exit 0\n'
                    )
                    q_state = shlex.quote(addr_state)
                    q_tmp = shlex.quote(f'{addr_state}.tmp')
                    ip_body = (
                        f'#!/bin/sh\nprintf "%s\\n" "$*" >> {shlex.quote(ip_log)}\n'
                        'if [ "$1" = "-6" ] && [ "$2" = "addr" ] && [ "$3" = "flush" ]'
                        ' && [ "$4" = "dev" ] && [ "$5" = "wlan0" ]; then\n'
                        '  if [ "$6" = "scope" ] && [ "$7" = "global" ] && [ "$8" = "dynamic" ]; then\n'
                        f'    awk \'!/scope global dynamic/\' {q_state} > {q_tmp} && mv {q_tmp} {q_state}\n'
                        '  elif [ "$6" = "scope" ] && [ "$7" = "global" ]; then\n'
                        f'    awk \'!/scope global/\' {q_state} > {q_tmp} && mv {q_tmp} {q_state}\n'
                        '  fi\n'
                        'fi\n'
                        'exit 0\n'
                    )
                    for name, body in (
                        ('sysctl', f'#!/bin/sh\nprintf "%s\\n" "$*" >> {shlex.quote(sysctl_log)}\n{sysctl_exit}'),
                        ('ip', ip_body),
                    ):
                        stub_path = os.path.join(tmp_dir, name)
                        with open(stub_path, 'w', encoding='utf-8') as stub_f:
                            stub_f.write(body)
                        os.chmod(stub_path, 0o755)

                    env = {**os.environ, 'PATH': f'{tmp_dir}:{os.environ.get("PATH", "")}'}
                    proc = subprocess.run([shell, '-c', ra_setup], env=env, capture_output=True, text=True, check=True)
                    self.assertEqual(proc.stderr, '', f'Unexpected stderr under {shell} (ro={sysctl_readonly})')

                    with open(sysctl_log, encoding='utf-8') as log_f:
                        sysctl_text = log_f.read()
                    for key_val in expected_sysctls:
                        self.assertIn(key_val, sysctl_text)

                    with open(ip_log, encoding='utf-8') as ip_f:
                        ip_text = ip_f.read()
                    self.assertIn('-6 addr flush dev wlan0 scope global dynamic', ip_text)
                    self.assertIn('addr flush dev vwifi_phy', ip_text)

                    with open(addr_state, encoding='utf-8') as addr_f:
                        remaining = addr_f.read().splitlines()
                    self.assertIn(static_ula, remaining)
                    self.assertIn(link_local, remaining)
                    self.assertNotIn(dynamic_slaac, remaining)

    def test_tv_mdns_unbound_unregister_without_remove_and_nsd_conflict_rename(self):
        listener = 'chip.platform.NsdManagerServiceResolver$ActiveRegistration$1@9ab12cd'
        # M34: unbound onServiceUnregistered without Remove must deactivate entry.
        unbound_unreg_log = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceRegistered\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110({listener}) onServiceUnregistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(unbound_unreg_log))

        # M35: unbound registration confirmed with NsdManager 'NAME (2)' rename suffix.
        unbound_renamed_confirm = (
            'I NsdManagerServiceResolver: publish serviceName=7FE4A1F542AC5110'
            ' type=_matterd._udp subTypes=[_T35] port=5550\n'
            f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110 (2)({listener}) onServiceRegistered\n'
        )
        self.assertTrue(CASTING_MOD.tv_mdns_has_registered_matterd(unbound_renamed_confirm))
        unbound_renamed_unreg = (
            unbound_renamed_confirm
            + f'I NsdManagerServiceResolver: service 7FE4A1F542AC5110 (2)({listener}) onServiceUnregistered\n'
        )
        self.assertFalse(CASTING_MOD.tv_mdns_has_registered_matterd(unbound_renamed_unreg))

    def test_casting_fail_fast_dialog_latch_route_dedup_and_sequential_boot(self):
        # M40: fail-fast on CastingPlayer connection error and latch dialog_accepted=True.
        harness = CASTING_MOD.AndroidTvCastingTest({})
        harness.logger = logging.getLogger('test_casting_fail_fast')
        tv_dialog_polls = [0]
        conn_polls = [0]

        def fake_exec_fail(cid, cmd):
            if cid == 'tv-1' and 'uiautomator dump' in cmd:
                tv_dialog_polls[0] += 1
            if cid == 'cast-1' and 'logcat -d' in cmd:
                conn_polls[0] += 1
                return {
                    'return_code': '0',
                    'output': 'E ConnectionExample: CastingPlayer connection failed: timeout\n',
                }
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec_fail
        with mock.patch.object(CASTING_MOD.time, 'sleep'):
            self.assertFalse(harness._wait_for_casting_connection('cast-1', timeout_sec=60.0, tv_id='tv-1'))
        self.assertEqual(conn_polls[0], 1)

        # Latch dialog_accepted=True stops subsequent TV uiautomator dumps.
        tv_dialog_polls[0] = 0
        conn_polls[0] = 0
        dialog_xml = (
            '<?xml version="1.0"?><hierarchy>'
            '<node resource-id="com.matter.tv.server:id/tv_right" text="Ok" bounds="[0,0][10,10]"/>'
            '</hierarchy>'
        )

        def fake_exec_latch(cid, cmd):
            if cid == 'tv-1' and 'uiautomator dump' in cmd:
                tv_dialog_polls[0] += 1
                return {'return_code': '0', 'output': dialog_xml}
            if cid == 'cast-1' and 'logcat -d' in cmd:
                conn_polls[0] += 1
                out = 'Successfully connected to CastingPlayer\n' if conn_polls[0] >= 6 else ''
                return {'return_code': '0', 'output': out}
            return {'return_code': '0', 'output': ''}

        harness.execute_device_cmd = fake_exec_latch
        with mock.patch.object(CASTING_MOD.time, 'sleep'):
            self.assertTrue(harness._wait_for_casting_connection('cast-1', timeout_sec=60.0, tv_id='tv-1'))
        self.assertEqual(tv_dialog_polls[0], 1)

        # M40: _wait_for_logcat fails fast on error_pattern.
        log_polls = [0]

        def fake_err_logcat(_cid, _cmd):
            log_polls[0] += 1
            return {'return_code': '0', 'output': 'E Fragment: LaunchURL failure Timeout\n'}

        harness.execute_device_cmd = fake_err_logcat
        with mock.patch.object(CASTING_MOD.time, 'sleep'):
            ok, line = harness._wait_for_logcat(
                'cast-1',
                r'LaunchURL success\. Status: 0,\s*Data:\s*Optional\[[^\]]+\]',
                60.0,
                error_pattern=r'LaunchURL failure',
            )
        self.assertFalse(ok)
        self.assertIn('LaunchURL failure', line)
        self.assertEqual(log_polls[0], 1)

        # M36: _ensure_emulator_wifi_ready filters dumpsys connectivity and _record_active_wifi_ip deduplicates routes.
        wifi_cmds = []
        harness2 = CASTING_MOD.AndroidTvCastingTest({})
        harness2.logger = logging.getLogger('test_casting_route_dedup')
        harness2.execute_device_cmd = lambda _c, cmd: (wifi_cmds.append(cmd), {'return_code': '0', 'output': ''})[1]
        harness2._record_active_wifi_ip('c1', '10.0.1.12')
        harness2._record_active_wifi_ip('c1', '10.0.1.12')
        self.assertEqual(len(wifi_cmds), 1)
        self.assertIn('ip rule show pref 91', wifi_cmds[0])
        self.assertIn('iptables -C INPUT', wifi_cmds[0])

        # M41: _init_and_connect_casting_emulators reuses _try_rest_emulator_init + _assert_emulator_radio_path sequentially.
        boot_calls = []
        caller_thread = threading.current_thread()
        boot_threads = []
        harness3 = CASTING_MOD.AndroidTvCastingTest({})
        harness3.logger = logging.getLogger('test_sequential_boot')
        harness3._try_rest_emulator_init = (
            lambda dev_id, _t: (
                boot_threads.append(threading.current_thread()),
                boot_calls.append(('init', dev_id)),
            )
            and True
        )
        harness3._ensure_emulator_wifi_ready = (
            lambda dev_id, expected_ip=None: boot_calls.append(('wifi', dev_id, expected_ip)) or True
        )
        harness3._assert_emulator_radio_path = lambda dev_id: boot_calls.append(('radio', dev_id))
        harness3._init_and_connect_casting_emulators([
            {'id': 'tv-1', 'description': {'ipv4_addr': '10.0.1.11'}},
            {'id': 'cast-1', 'description': {'ipv4_addr': '10.0.1.12'}},
        ])
        self.assertEqual(
            boot_calls,
            [
                ('init', 'tv-1'),
                ('wifi', 'tv-1', '10.0.1.11'),
                ('radio', 'tv-1'),
                ('init', 'cast-1'),
                ('wifi', 'cast-1', '10.0.1.12'),
                ('radio', 'cast-1'),
            ],
        )
        self.assertEqual(boot_threads, [caller_thread, caller_thread])

        # Sequential boot stops immediately on first emulator failure without starting subsequent emulators.
        harness4 = CASTING_MOD.AndroidTvCastingTest({})
        harness4.logger = logging.getLogger('test_sequential_boot_fail_fast')
        started = []

        def fail_first_skip_second(dev):
            started.append(dev['id'])
            if dev['id'] == 'tv-1':
                raise AssertionError('tv-1 init failed')

        harness4._init_single_casting_emulator = fail_first_skip_second
        with self.assertRaisesRegex(AssertionError, 'tv-1 init failed'):
            harness4._init_and_connect_casting_emulators([
                {'id': 'tv-1'},
                {'id': 'cast-1'},
            ])
        self.assertEqual(started, ['tv-1'])

        # Empty devices list is a no-op.
        harness5 = CASTING_MOD.AndroidTvCastingTest({})
        harness5._init_single_casting_emulator = mock.MagicMock()
        harness5._init_and_connect_casting_emulators([])
        harness5._init_single_casting_emulator.assert_not_called()

    def test_poll_commissioning_logcat_fails_fast_on_missing_ble_scanner(self):
        suite = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        suite.logger = logging.getLogger('test_ble_scanner_fail_fast')
        calls = []

        def fake_exec(_dev_id, cmd):
            calls.append(cmd)
            return {'return_code': '0', 'output': 'E BluetoothManager: No bluetooth scanner found\n'}

        suite.execute_device_cmd = fake_exec
        with mock.patch.object(BASE_MOD.time, 'sleep') as sleep_mock:
            ok = suite._poll_commissioning_logcat('emu-1', timeout_sec=30.0)
        self.assertFalse(ok)
        self.assertEqual(suite._commissioning_error_observed, BASE_MOD.BLE_SCANNER_UNAVAILABLE_MARKER)
        self.assertEqual(len(calls), 1)
        self.assertIn(BASE_MOD.BLE_SCANNER_UNAVAILABLE_MARKER, calls[0])
        sleep_mock.assert_not_called()

    def test_android_emulator_diag_spec_omits_redundant_bt_diag_cmds(self):
        self.assertFalse(hasattr(THREAD_MOD, 'ANDROID_BT_DIAG_CMDS'))
        cmds, suffix = THREAD_MOD._diag_spec_for_device('android_emulator')
        self.assertEqual(suffix, 'logcat-full')
        self.assertEqual(cmds, (THREAD_MOD.ANDROID_FULL_LOGCAT_CMD,))
        self.assertFalse(any('pty_bridge.log' in c for c in cmds))
        self.assertFalse(any('dumpsys bluetooth_manager' in c for c in cmds))
        self.assertTrue(any(suffix == 'pty-bridge.log' for _cmd, suffix in BASE_MOD.BOUNDED_EMULATOR_DIAG_SPECS))

    def test_collect_node_diag_chunks_preserves_quoted_android_guest_cmds(self):
        suite = THREAD_MOD.TestAndroidBleThreadMobileDevice({})
        suite.home_id = 'home-1'
        parsed_scripts = []

        def fake_query_api(endpoint, args, **_kwargs):
            self.assertEqual(endpoint, 'device_cmd')
            self.assertEqual(args[:2], ['home-1', 'emu-1'])
            argv = shlex.split(args[2])
            self.assertEqual(argv[:2], ['sh', '-c'])
            self.assertEqual(len(argv), 3)
            subprocess.run(['sh', '-n', '-c', argv[2]], check=True)
            inner_tokens = shlex.split(argv[2])
            self.assertGreater(len(inner_tokens), 0)
            parsed_scripts.append((argv[2], inner_tokens))
            return b'ok'

        suite.query_api = fake_query_api
        cmds = (
            'timeout 15 adb shell "cat /data/local/tmp/pty_bridge.log 2>/dev/null || true"',
            THREAD_MOD.ANDROID_FULL_LOGCAT_CMD,
        )
        chunks = suite._collect_node_diag_chunks('emu-1', cmds)
        self.assertEqual(len(chunks), 2)
        self.assertEqual(len(parsed_scripts), 2)
        self.assertIn('cat /data/local/tmp/pty_bridge.log 2>/dev/null || true', parsed_scripts[0][0])
        self.assertEqual(
            parsed_scripts[0][1],
            ['timeout', '15', 'adb', 'shell', 'cat /data/local/tmp/pty_bridge.log 2>/dev/null || true', '2>&1'],
        )
        self.assertIn('adb logcat -d -v threadtime', parsed_scripts[1][0])
        self.assertEqual(parsed_scripts[1][1], ['adb', 'logcat', '-d', '-v', 'threadtime', '2>&1'])

    def test_wifi_end_device_disables_accept_ra_at_container_creation(self):
        end_device = WIFI_MOD.DEVICE_CONFIG['device1']
        self.assertEqual(end_device['type'], 'CHIPEndDevice')
        self.assertIn('WiFi', end_device['capability'])
        self.assertIs(end_device.get('wifi_accept_ra'), False)

    def test_emulator_diag_cmds_have_bounded_shell_timeouts(self):
        self.assertTrue(BASE_MOD.EMULATOR_DIAG_CMDS)
        self.assertTrue(any('adb devices -l' in cmd for cmd in BASE_MOD.EMULATOR_DIAG_CMDS))
        for cmd in BASE_MOD.EMULATOR_DIAG_CMDS:
            match = re.match(r'^timeout\s+(\d+)\s+', cmd)
            self.assertIsNotNone(match, f'Unbounded diagnostic command: {cmd!r}')
            timeout_val = int(match.group(1))
            self.assertGreaterEqual(timeout_val, 1)
            self.assertLessEqual(timeout_val, 30)
            if 'adb ' in cmd:
                self.assertRegex(cmd, r'^timeout\s+\d+\s+adb\b')
            argv = shlex.split(cmd)
            if argv[2:4] == ['sh', '-c']:
                self.assertEqual(len(argv), 5)
                subprocess.run(['sh', '-n', '-c', argv[4]], check=True)

    def test_dump_emulator_diagnostics_bounds_timeout_and_continues_after_error(self):
        self.assertGreater(BASE_MOD.EMULATOR_DIAG_CMD_TIMEOUT_SEC, 0)
        self.assertLessEqual(BASE_MOD.EMULATOR_DIAG_CMD_TIMEOUT_SEC, 30.0)
        self.assertLess(BASE_MOD.EMULATOR_DIAG_CMD_TIMEOUT_SEC, BASE_MOD.REQUEST_TIMEOUT_SEC)

        harness = BASE_MOD.AndroidCirqueTestBase('http://localhost:5000', {})
        harness.logger = logging.getLogger('test_diag_bounds')
        recorded = []

        def fake_exec(_dev_id, cmd, *, timeout=None):
            recorded.append((cmd, timeout))
            if 'adb devices -l' in cmd:
                raise requests.exceptions.ReadTimeout('wedged adb server')
            return {'return_code': '0', 'output': 'ok'}

        harness.execute_device_cmd = fake_exec
        with self.assertLogs(harness.logger, level='WARNING') as logs:
            harness._dump_emulator_diagnostics('emu1')

        self.assertEqual([cmd for cmd, _t in recorded], list(BASE_MOD.EMULATOR_DIAG_CMDS))
        self.assertEqual(
            [t for _cmd, t in recorded],
            [BASE_MOD.EMULATOR_DIAG_CMD_TIMEOUT_SEC] * len(BASE_MOD.EMULATOR_DIAG_CMDS),
        )
        self.assertTrue(any('adb devices -l' in line for line in logs.output), logs.output)

        # Ensure a diagnostic timeout inside _try_rest_emulator_init does not mask the init AssertionError.
        recorded.clear()
        harness.query_api = mock.MagicMock(side_effect=requests.exceptions.Timeout('init timed out'))
        with (
            self.assertLogs(harness.logger, level='WARNING'),
            self.assertRaises(AssertionError),
        ):
            harness._try_rest_emulator_init('emu1', 30.0)
        self.assertEqual([cmd for cmd, _t in recorded], list(BASE_MOD.EMULATOR_DIAG_CMDS))


if __name__ == '__main__':
    unittest.main()
