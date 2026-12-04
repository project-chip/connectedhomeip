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

import importlib.util
import io
import logging
import os
import shlex
import sys
import tempfile
import time
import types
import unittest
from unittest import mock

import requests

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))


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


def _load_cirque_test_module(module_name: str, filename: str, chip_test_base=None):
    """Loads a linux-cirque Android test module without a live Cirque server."""
    if SCRIPT_DIR not in sys.path:
        sys.path.insert(0, SCRIPT_DIR)

    android_diag = types.ModuleType('cirque.nodes.android_diagnostics')
    android_diag.save_android_emulator_diagnostics = lambda *args, **kwargs: None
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
