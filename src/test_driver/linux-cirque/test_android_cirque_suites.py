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
import logging
import os
import shlex
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from dataclasses import dataclass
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

        def fake_exec(_dev_id, cmd):
            cmds.append(cmd)
            if 'uiautomator dump' in cmd:
                return {'output': 'onOffClusterBtn'}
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
        self.assertEqual(harness.query_api.call_count, 2)
        self.assertTrue(any('logcat-tail.log' in name for name in saved))
        self.assertTrue(any('emulator.log' in name for name in saved))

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


if __name__ == '__main__':
    unittest.main()
