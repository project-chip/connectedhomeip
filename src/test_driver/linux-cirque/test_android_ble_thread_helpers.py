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

import ast
import importlib.util
import logging
import os
import shlex
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
TEST_MODULE_PATH = os.path.join(SCRIPT_DIR, 'AndroidBleThreadMobileDeviceTest.py')


def _load_android_ble_thread_module():
    """Loads AndroidBleThreadMobileDeviceTest without requiring Cirque runtime."""
    if SCRIPT_DIR not in sys.path:
        sys.path.insert(0, SCRIPT_DIR)

    stub_modules = {}
    if 'cirque' not in sys.modules:
        cirque_pkg = types.ModuleType('cirque')
        nodes_pkg = types.ModuleType('cirque.nodes')
        android_diag = types.ModuleType('cirque.nodes.android_diagnostics')
        android_diag.save_android_emulator_diagnostics = lambda *args, **kwargs: None
        vwifi_pkg = types.ModuleType('cirque.virtual_wifi')
        vwifi_lease = types.ModuleType('cirque.virtual_wifi.lease')
        vwifi_lease.wait_for_device_wlan0_ipv4 = lambda *args, **kwargs: '10.0.1.2'
        stub_modules.update({
            'cirque': cirque_pkg,
            'cirque.nodes': nodes_pkg,
            'cirque.nodes.android_diagnostics': android_diag,
            'cirque.virtual_wifi': vwifi_pkg,
            'cirque.virtual_wifi.lease': vwifi_lease,
        })

    if 'helper.CHIPTestBase' not in sys.modules:
        helper_pkg = types.ModuleType('helper')
        helper_pkg.__path__ = [os.path.join(SCRIPT_DIR, 'helper')]
        chip_test_base = types.ModuleType('helper.CHIPTestBase')

        class _FakeCHIPVirtualHome:
            def __init__(self, *args, **kwargs):
                pass

        class _FakeTestResult:
            pass

        chip_test_base.CHIPVirtualHome = _FakeCHIPVirtualHome
        chip_test_base.REQUEST_TIMEOUT_SEC = 600
        chip_test_base.DESTROY_HOME_TIMEOUT_SEC = 10
        chip_test_base.TestResult = _FakeTestResult
        stub_modules.update({
            'helper': helper_pkg,
            'helper.CHIPTestBase': chip_test_base,
        })

    with mock.patch.dict(sys.modules, stub_modules):
        sys.modules.pop('helper.AndroidCirqueTestBase', None)
        spec = importlib.util.spec_from_file_location(
            'AndroidBleThreadMobileDeviceTest', TEST_MODULE_PATH
        )
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module


MODULE = _load_android_ble_thread_module()


def _fake_tbr_cmd(dev_id, cmd):
    if cmd == 'ot-ctl state':
        state = 'disabled' if dev_id.startswith('end') else 'leader'
        return {'output': f'{state}\nDone\n', 'return_code': '0'}
    if cmd == 'ot-ctl dataset active':
        return {
            'output': (
                'Channel: 15\n'
                'PAN ID: 0x1234\n'
                'Ext PAN ID: 1111111122222222\n'
                'Network Key: 00112233445566778899aabbccddeeff\n'
            )
        }
    if cmd == 'ot-ctl dataset active -x':
        return {'output': '0e080000000000010000\nDone\n'}
    return {'output': 'Done\n', 'return_code': '0'}


def _fake_end_device_disabled_cmd(_dev_id, cmd):
    if cmd == 'ot-ctl state':
        return {'output': 'disabled\nDone\n', 'return_code': '0'}
    return {'output': '', 'return_code': '0'}


class _FakeAndroidBleThreadTest(MODULE.TestAndroidBleThreadMobileDevice):
    """Minimal harness exposing helper methods without a live Cirque server."""

    def __init__(self, device_config, cmd_handler=None):
        self.home_id = 'home-thread-1'
        self.logger = logging.getLogger('test_android_ble_thread_helpers')
        self.device_config = device_config
        self.commands = []
        self._cmd_handler = cmd_handler

    def execute_device_cmd(self, dev_id, cmd):
        self.commands.append((dev_id, cmd))
        if self._cmd_handler is not None:
            return self._cmd_handler(dev_id, cmd)
        return {'output': '', 'return_code': '0'}

    def run_checked_device_cmd(self, dev_id, cmd, description):
        ret = self.execute_device_cmd(dev_id, cmd)
        self.assertEqual(str(ret.get('return_code')), '0', f'{description} failed')
        return ret

    def get_device_pretty_id(self, dev_id):
        return str(dev_id)

    def assertTrue(self, expr, msg=None):
        # Mirrors CHIPVirtualHome.assertTrue, which requires `expr is True`.
        if expr is not True:
            raise AssertionError(msg or 'Expected True')

    def assertEqual(self, a, b, msg=None):
        if a != b:
            raise AssertionError(msg or f'{a!r} != {b!r}')


class AndroidBleThreadHelpersTest(unittest.TestCase):
    def test_joiner_helper_is_valid_python_and_sh_retries_with_timeout(self):
        tree = ast.parse(MODULE.THREAD_END_DEVICE_JOINER_HELPER)
        sh_def = next(node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name == 'sh')
        calls = []

        def _fake_check_output(cmd, **kwargs):
            calls.append((cmd, kwargs))
            if len(calls) == 1:
                raise subprocess.TimeoutExpired(cmd, kwargs.get('timeout'))
            if len(calls) == 2:
                return b'Connection reset by peer'
            return b' fd11:22::/64 dev wpan0 \n'

        fake_subprocess = types.SimpleNamespace(
            check_output=_fake_check_output,
            SubprocessError=subprocess.SubprocessError,
            STDOUT=subprocess.STDOUT,
        )
        namespace = {'subprocess': fake_subprocess, 'sys': types.SimpleNamespace(stderr=mock.Mock()),
                     'time': types.SimpleNamespace(sleep=lambda _sec: None)}
        exec(compile(ast.Module(body=[sh_def], type_ignores=[]), '<joiner_helper>', 'exec'), namespace)

        self.assertEqual(namespace['sh']('ip -6 route show dev wpan0'), 'fd11:22::/64 dev wpan0')
        self.assertEqual(len(calls), 3)

    def test_joiner_helper_launch_decodes_synchronously_and_records_python_pid(self):
        helper_src = MODULE.THREAD_END_DEVICE_JOINER_HELPER
        harness = _FakeAndroidBleThreadTest(
            {'end1': {'id': 'end1', 'type': 'CHIPEndDevice'}},
            cmd_handler=_fake_end_device_disabled_cmd,
        )
        with mock.patch.object(harness, '_ensure_host_runtime_libs'):
            harness._start_ble_thread_end_devices([{'id': 'end1', 'type': 'CHIPEndDevice'}])
        launch_cmd = next(cmd for _, cmd in harness.commands if 'joiner_helper.py' in cmd)
        # No '/' runs that the Cirque /device_cmd/<path:cmd> route would collapse.
        self.assertNotIn('//', launch_cmd)
        argv = shlex.split(launch_cmd)
        self.assertEqual(argv[:2], ['sh', '-c'])

        with tempfile.TemporaryDirectory() as tmp:
            script = argv[2].replace('/tmp/', f'{tmp}/').replace('python3 -u', 'cat')
            res = subprocess.run(['sh', '-c', script], capture_output=True, text=True, timeout=30, check=False)
            self.assertEqual(res.returncode, 0, res.stderr)
            with open(os.path.join(tmp, 'joiner_helper.py'), encoding='utf-8') as f:
                self.assertEqual(f.read(), helper_src)
            with open(os.path.join(tmp, 'joiner_helper.pid'), encoding='utf-8') as f:
                self.assertTrue(f.read().strip().isdigit())

            os.remove(os.path.join(tmp, 'joiner_helper.pid'))
            bad = MODULE._joiner_helper_launch_cmd('!!not-base64!!')
            bad_script = shlex.split(bad)[2].replace('/tmp/', f'{tmp}/').replace('python3 -u', 'cat')
            res = subprocess.run(['sh', '-c', bad_script], capture_output=True, text=True, timeout=30, check=False)
            self.assertNotEqual(res.returncode, 0)
            self.assertFalse(os.path.exists(os.path.join(tmp, 'joiner_helper.pid')))

    def test_tbr_active_dataset_requires_hex_tlvs_and_omits_empty_intent_extra(self):
        harness = _FakeAndroidBleThreadTest({'tbr1': {'type': 'ThreadBorderRouter'}}, cmd_handler=_fake_tbr_cmd)
        dataset = harness._get_tbr_active_dataset('tbr1')
        self.assertEqual(dataset['dataset_tlvs_hex'], '0e080000000000010000')
        self.assertEqual(dataset['pan_id'], '1234')

        for bad_hex in ('Done\n', '0e0800000000000100f\nDone\n'):
            def _no_hex(dev_id, cmd, bad_hex=bad_hex):
                return {'output': bad_hex} if cmd == 'ot-ctl dataset active -x' else _fake_tbr_cmd(dev_id, cmd)

            with self.assertRaises(AssertionError):
                _FakeAndroidBleThreadTest({'tbr1': {}}, cmd_handler=_no_hex)._get_tbr_active_dataset('tbr1')

        params = MODULE.TestAndroidBleThreadMobileDevice._build_thread_commission_params(
            'intent', {'channel': 15, 'pan_id': '1234', 'dataset_tlvs_hex': ''}
        )
        self.assertNotIn('dataset_tlvs_hex', params)
        self.assertEqual(params['channel'], 15)

    def test_mesh_snapshot_strips_done_and_rejects_missing_partition(self):
        responses = {
            ('tbr1', 'ot-ctl state'): {'output': 'leader\r\nDone\r\n'},
            ('tbr1', 'ot-ctl leaderdata'): {'output': 'Partition ID: 987654\r\nDone\r\n'},
            ('tbr1', 'ot-ctl rloc16'): {'output': '0400\r\nDone\r\n'},
            ('tbr1', 'ot-ctl networkname'): {'output': 'OpenThread-1234\r\nDone\r\n'},
            ('tbr1', 'ot-ctl extpanid'): {'output': '1111111122222222\r\nDone\r\n'},
            ('end1', 'ot-ctl state'): {'output': 'child\r\nDone\r\n'},
            ('end1', 'ot-ctl leaderdata'): {'output': 'Partition ID: 987654\r\nDone\r\n'},
            ('end1', 'ot-ctl networkname'): {'output': 'OpenThread-1234\nDone\n'},
            ('end1', 'ot-ctl extpanid'): {'output': '1111111122222222\nDone\n'},
            ('end1', 'ot-ctl parent'): {'output': 'Rloc: 0400\nDone\n'},
            ('end1', 'ot-ctl neighbor table'): {'output': 'Done\n'},
        }
        harness = _FakeAndroidBleThreadTest(
            {'tbr1': {'type': 'ThreadBorderRouter'}, 'end1': {'type': 'CHIPEndDevice'}},
            cmd_handler=lambda dev_id, cmd: responses.get((dev_id, cmd), {'output': 'Done\n'}),
        )
        snap = harness._read_tbr_mesh_snapshot('tbr1')
        self.assertEqual(snap.network_name, 'OpenThread-1234')
        self.assertEqual(snap.ext_pan_id, '1111111122222222')
        self.assertEqual(snap.rloc16, '0400')
        harness._assert_end_device_matches_mesh('end1', snap)

        empty_snap = MODULE.ThreadMeshSnapshot(
            partition_id=None, rloc16='0400', network_name='OpenThread-1234', ext_pan_id='1111111122222222'
        )
        with self.assertRaises(AssertionError):
            harness._assert_end_device_matches_mesh('end1', empty_snap)

    def test_start_ble_thread_end_devices_waits_for_disabled_and_fails_fast_on_timeout(self):
        states = [
            {'output': '', 'return_code': '1'},
            {'output': 'detached\nDone\n', 'return_code': '0'},
            {'output': 'disabled\nDone\n', 'return_code': '0'},
        ]

        def _poll_handler(_dev_id, cmd):
            if cmd == 'ot-ctl factoryreset':
                return {'output': '', 'return_code': '1'}
            if cmd == 'ot-ctl state':
                return states.pop(0)
            return {'output': '', 'return_code': '0'}

        harness = _FakeAndroidBleThreadTest(
            {'end1': {'id': 'end1', 'type': 'CHIPEndDevice'}},
            cmd_handler=_poll_handler,
        )
        with mock.patch.object(harness, '_ensure_host_runtime_libs'), mock.patch.object(MODULE.time, 'sleep'):
            harness._start_ble_thread_end_devices([{'id': 'end1', 'type': 'CHIPEndDevice'}])
        cmds = [cmd for _, cmd in harness.commands]
        reset_idx = cmds.index('ot-ctl factoryreset')
        last_state_idx = max(i for i, c in enumerate(cmds) if c == 'ot-ctl state')
        joiner_idx = next(i for i, c in enumerate(cmds) if 'joiner_helper.py' in c)
        app_idx = next(i for i, c in enumerate(cmds) if 'chip-all-clusters-app' in c or 'CHIPCirqueDaemon.py' in c)
        self.assertLess(reset_idx, last_state_idx)
        self.assertLess(last_state_idx, joiner_idx)
        self.assertLess(joiner_idx, app_idx)
        self.assertEqual(states, [])

        stuck_harness = _FakeAndroidBleThreadTest(
            {'end1': {'id': 'end1', 'type': 'CHIPEndDevice'}},
            cmd_handler=lambda _d, c: {'output': 'leader\nDone\n', 'return_code': '0'}
            if c == 'ot-ctl state'
            else {'output': '', 'return_code': '0'},
        )
        ticks = [0.0, 0.5, 11.0, 11.0]
        with (
            mock.patch.object(stuck_harness, '_ensure_host_runtime_libs'),
            mock.patch.object(MODULE.time, 'monotonic', side_effect=lambda: ticks.pop(0) if ticks else 11.0),
            mock.patch.object(MODULE.time, 'sleep'),
            self.assertRaises(AssertionError),
        ):
            stuck_harness._start_ble_thread_end_devices([{'id': 'end1', 'type': 'CHIPEndDevice'}])
        self.assertFalse(any('joiner_helper.py' in c for _, c in stuck_harness.commands))
        self.assertFalse(any('CHIPCirqueDaemon.py' in c for _, c in stuck_harness.commands))


if __name__ == '__main__':
    unittest.main()
