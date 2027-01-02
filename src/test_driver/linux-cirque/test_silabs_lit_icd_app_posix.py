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

Unit and live binary tests for POSIX-hosted Silicon Labs LIT ICD App
(chip-silabs-lit-icd-app) and AndroidBleThreadSilabsLitIcdTest.
"""

import os
import re
import shlex
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from helper.cirque_unit_stubs import install_cirque_runtime_stubs  # noqa: E402

install_cirque_runtime_stubs()

from AndroidBleThreadSilabsLitIcdTest import (_ANDROID_POLL_LOGCAT_CMD, _CHIPTOOL_OPERATIONAL_PUBLISH_RE,  # noqa: E402
                                              DEVICE_CONFIG, SRP_BRIDGER_SCRIPT, TestAndroidBleThreadSilabsLitIcdDevice,
                                              _device_tx_checkin_counters, _find_thread_pcap, _invert_key_hex,
                                              _is_chiptool_srp_registered, _sleepy_child_rloc16s)
from helper.paths import CHIP_REPO_PATH, CHIP_SILABS_LIT_ICD_APP_ESC, CHIP_SILABS_LIT_ICD_APP_PATH  # noqa: E402

__all__ = [
    'DEVICE_CONFIG',
    'SRP_BRIDGER_SCRIPT',
    'TestAndroidBleThreadSilabsLitIcdDevice',
    'TestSilabsLitIcdAppPosix',
    '_invert_key_hex',
    '_sleepy_child_rloc16s',
]


class TestSilabsLitIcdAppPosix(unittest.TestCase):
    """Unit tests for AndroidBleThreadSilabsLitIcdTest and silabs-lit-icd-app."""

    def test_silabs_lit_icd_device_class_selects_silabs_lit_icd_binary(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        self.assertNotIn('device2', harness.device_config)
        self.assertEqual(
            harness._get_end_device_binary_esc(),
            CHIP_SILABS_LIT_ICD_APP_ESC,
        )
        cmd = harness._build_end_device_cmd('0', 2)
        self.assertIn('--thread-arg=--log-file=/tmp/chip_ot_node2.log', cmd)
        self.assertIn('--thread-arg=2', cmd)
        self.assertNotIn('--thread-args', cmd)

    def test_only_assert_helpers_defined_by_chip_virtual_home_are_used(self):
        # CHIPVirtualHome is not a unittest.TestCase; it only defines a subset of
        # assert helpers, so e.g. self.assertIsNotNone or self.assertIn raises
        # AttributeError at runtime in the E2E test.
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        test_dir = CHIP_REPO_PATH / 'src/test_driver/linux-cirque'
        for name in (
            'AndroidBleThreadSilabsLitIcdTest.py',
            'AndroidBleThreadMobileDeviceTest.py',
            'AndroidBleWiFiSilabsLightingTest.py',
            'AndroidBleWiFiMobileDeviceTest.py',
            'silabs_lit_icd_parent_restart.py',
            'AndroidBleThreadSilabsLitIcdSupervisionRestartTest.py',
            'AndroidBleThreadSilabsLitIcdNoSupervisionRestartTest.py',
            'AndroidBleThreadSilabsLockBusyTest.py',
            'AndroidBleThreadSilabsLockPersistSubTest.py',
        ):
            source = (test_dir / name).read_text(encoding='utf-8')
            for helper in sorted(set(re.findall(r'self\.(assert\w+)\(', source))):
                self.assertTrue(
                    callable(getattr(harness, helper, None)),
                    f'{name} uses self.{helper}, which CHIPVirtualHome lacks',
                )

    def test_sleepy_child_rloc16s_only_returns_rx_off_when_idle_children(self):
        child_table = (
            '| ID  | RLOC16 | Timeout    | Age        | LQ In | C_VN |R|D|N|Ver|'
            'CSL|QMsgCnt|Suprvsn| Extended MAC     |\n'
            '+-----+--------+------------+------------+-------+------+-+-+-+---+'
            '---+-------+-------+------------------+\n'
            '|   1 | 0xa001 |        240 |          2 |     3 |  100 |0|0|1|  4|'
            ' 0 |     0 |   129 | c2f427b7acdd8935 |\n'
            '|   2 | 0xa002 |        240 |          5 |     3 |  101 |1|1|1|  4|'
            ' 0 |     0 |     0 | 1122334455667788 |\n'
        )
        self.assertEqual(_sleepy_child_rloc16s(child_table), {0xA001})

    def test_device_tx_checkin_counters_parses_only_sent_checkins(self):
        log = (
            '[1792818213.142] [1374938:1374938] [EM] <<< [E:24262i S:0'
            ' M:79822948] (U) Msg TX from 7A15A47DF515E279 to'
            ' 0:0000000000000000 [0000] [UDP:[fd11:22:0:0:0:0:0:3]:40297] ---'
            ' Type 0000:50 (SecureChannel:ICD_CheckInMessage) (B:57)\n'
            '[1792818223.350] [1374938:1374938] [EM] <<< [E:24263i S:0'
            ' M:79822949] (U) Msg TX from 21C3CABBE919D0F0 to'
            ' 0:0000000000000000 [0000] [UDP:[fd11:22:0:0:0:0:0:3]:40297] ---'
            ' Type 0000:50 (SecureChannel:ICD_CheckInMessage) (B:57)\n'
            # Received (>>>) Check-Ins and other message types are not counted.
            '[1792818224.000] [1374938:1374938] [EM] >>> [E:1r S:0 M:5] (U) Msg'
            ' RX --- Type 0000:50 (SecureChannel:ICD_CheckInMessage) (B:57)\n'
            '[1792818225.000] [1374938:1374938] [EM] <<< [E:9i S:0 M:7] (U) Msg'
            ' TX --- Type 0000:10 (SecureChannel:StandaloneAck) (B:26)\n'
        )
        self.assertEqual(_device_tx_checkin_counters(log), {79822948, 79822949})

    def test_invert_key_hex_flips_all_bits(self):
        orig = '00112233445566778899aabbccddeeff'
        inv = _invert_key_hex(orig)
        self.assertEqual(inv, 'ffeeddccbbaa99887766554433221100')
        self.assertEqual(_invert_key_hex(inv), orig)

    def test_cirque_tests_sh_registers_android_ble_thread_silabs_lit_icd_test(
        self,
    ):
        cirque_tests_sh = (
            CHIP_REPO_PATH / 'scripts/tests/cirque_tests.sh'
        ).read_text(encoding='utf-8')
        self.assertIn('"AndroidBleThreadSilabsLitIcdTest"', cirque_tests_sh)
        self.assertNotIn('AndroidBleWiFiSilabsLitIcdTest', cirque_tests_sh)
        self.assertNotIn('"test_silabs_lit_icd_app_posix"', cirque_tests_sh)

        gn_gen_sh = (
            CHIP_REPO_PATH / 'scripts/build/gn_gen_cirque_silabs_arm32.sh'
        ).read_text(encoding='utf-8')
        self.assertIn('AndroidBleThreadSilabsLitIcdTest', gn_gen_sh)
        self.assertNotIn('AndroidBleWiFiSilabsLitIcdTest', gn_gen_sh)
        self.assertNotIn('test_silabs_lit_icd_app_posix', gn_gen_sh)
        self.assertTrue(
            (
                CHIP_REPO_PATH
                / 'src/test_driver/linux-cirque/AndroidBleThreadSilabsLitIcdTest.py'
            ).is_file()
        )
        self.assertFalse(
            (
                CHIP_REPO_PATH
                / 'src/test_driver/linux-cirque/AndroidBleWiFiSilabsLitIcdTest.py'
            ).exists()
        )

    def test_logcat_poll_and_stale_flask_guard_in_branch(self):
        self.assertIn('NsdManagerServiceResolver', _ANDROID_POLL_LOGCAT_CMD)
        self.assertIn('ChipDeviceController', _ANDROID_POLL_LOGCAT_CMD)
        self.assertIn('onCheckInComplete', _ANDROID_POLL_LOGCAT_CMD)
        cirque_tests_sh = (
            CHIP_REPO_PATH / 'scripts/tests/cirque_tests.sh'
        ).read_text(encoding='utf-8')
        self.assertIn('__cirquetest_port_5000_open', cirque_tests_sh)
        self.assertIn('__cirquetest_pid_owns_port_5000', cirque_tests_sh)

    def test_is_chiptool_srp_registered_verifies_active_service_block(self):
        only_lit_icd = (
            '6BA098F258162966-0000000000000001'
            '._matter._tcp.default.service.arpa.\n'
            '    deleted: false\n'
            '    subtypes: _I6BA098F258162966\n'
            '    port: 5540\n'
            '    host: C2E1D8FB45BC6892.default.service.arpa.\n'
            '    addresses: [fdde:ad00:beef:0:84f9:d1a9:ef32:c56d]\n'
            'Done\n'
        )
        self.assertFalse(
            _is_chiptool_srp_registered(
                only_lit_icd, '6BA098F258162966-000000000001B669', '36532'
            )
        )

        chiptool_hdr = (
            '6BA098F258162966-000000000001B669._matter._tcp.default.service.arpa.\n'
        )
        with_chiptool = (
            only_lit_icd
            + chiptool_hdr
            + '    deleted: false\n'
            '    subtypes: (null)\n'
            '    port: 36532\n'
            '    host: android-chiptool.default.service.arpa.\n'
            '    addresses: [fd11:22:0:0:0:0:0:3]\n'
            'Done\n'
        )
        self.assertTrue(
            _is_chiptool_srp_registered(
                with_chiptool, '6BA098F258162966-000000000001B669', '36532'
            )
        )

    def test_chiptool_operational_publish_regex_matches_with_and_without_subtypes(self):
        logcat = (
            'I NsdManagerServiceResolver: publish serviceName=1A552A4DA4D8B4DB-000000000001B669'
            ' type=_matter._tcp subTypes=[_I1A552A4DA4D8B4DB] port=36779\n'
            'I NsdManagerServiceResolver: publish serviceName=2B663B5EB5E9C5EC-000000000001B669'
            ' type=_matter._tcp subTypes=[_I2B663B5EB5E9C5EC, _S1] port=41234\n'
            'I NsdManagerServiceResolver: publish serviceName=3C774C6FC6FAD6FD-000000000001B669'
            ' type=_matter._tcp port=5555\n'
            # Non-controller operational node ID must not match:
            'I NsdManagerServiceResolver: publish serviceName=1A552A4DA4D8B4DB-0000000000000001'
            ' type=_matter._tcp subTypes=[] port=5540\n'
        )
        self.assertEqual(
            _CHIPTOOL_OPERATIONAL_PUBLISH_RE.findall(logcat),
            [
                ('1A552A4DA4D8B4DB-000000000001B669', '36779'),
                ('2B663B5EB5E9C5EC-000000000001B669', '41234'),
                ('3C774C6FC6FAD6FD-000000000001B669', '5555'),
            ],
        )

    def test_register_chiptool_srp_service_retries_on_socket_reset(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        calls = []
        responses = [
            {'output': 'Done\nread: Connection reset by peer\nDone\n'},
            {'output': 'Done\nDone\nDone\nDone\n'},
            {
                'output': (
                    '6BA098F258162966-000000000001B669'
                    '._matter._tcp.default.service.arpa.\n'
                    '    deleted: false\n'
                    '    port: 36532\n'
                    '    host: android-chiptool.default.service.arpa.\n'
                    '    addresses: [fd11:22:0:0:0:0:0:3]\n'
                    'Done\n'
                )
            },
        ]

        def fake_exec(dev_id, cmd):
            calls.append((dev_id, cmd))
            return responses.pop(0)

        harness.execute_device_cmd = fake_exec
        ok = harness._register_chiptool_srp_service(
            'tbr0', '6BA098F258162966-000000000001B669', '36532', max_attempts=3
        )
        self.assertTrue(ok)
        self.assertEqual(len(calls), 3)
        self.assertIn('/tmp/ot_ctl.lock', SRP_BRIDGER_SCRIPT)

    def test_find_thread_pcap_prefers_nonempty_petition_capture(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            self.assertEqual(_find_thread_pcap(tmpdir), os.path.join(tmpdir, 'thread_0.pcap'))
            t0 = os.path.join(tmpdir, 'thread_0.pcap')
            t1 = os.path.join(tmpdir, 'thread_1.pcap')
            with open(t0, 'wb') as f:
                f.write(b'\x00' * 24)
            with open(t1, 'wb') as f:
                f.write(b'\x00' * 64)
            self.assertEqual(_find_thread_pcap(tmpdir), t1)

    def test_find_thread_pcap_handles_glob_metacharacters_in_dir(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            bracket_dir = os.path.join(tmpdir, 'pcap[1]')
            os.makedirs(bracket_dir)
            t1 = os.path.join(bracket_dir, 'thread_1.pcap')
            with open(t1, 'wb') as f:
                f.write(b'\x00' * 64)
            self.assertEqual(_find_thread_pcap(bracket_dir), t1)

    def test_srp_bridger_script_withdraws_removed_services(self):
        self.assertIn('if current != known:', SRP_BRIDGER_SCRIPT)
        self.assertIn('owned_paths.pop(', SRP_BRIDGER_SCRIPT)
        self.assertIn('os.unlink(svc_path)', SRP_BRIDGER_SCRIPT)

    def test_poll_android_logcat_require_ok_rejects_nonzero_rc(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        harness.execute_device_cmd = lambda dev_id, cmd: {
            'return_code': 1,
            'output': 'error: device offline',
        }
        with self.assertRaises(AssertionError):
            harness._poll_android_logcat('emu0', require_ok=True)
        harness.execute_device_cmd = lambda dev_id, cmd: {
            'return_code': 0,
            'output': '',
        }
        self.assertEqual(harness._poll_android_logcat('emu0', require_ok=True), '')

    def test_android_poll_logcat_cmd_preserves_logcat_exit_status_and_url_safety(self):
        # _build_request_url joins args without URL-encoding '?', so '?' would
        # truncate the command as an HTTP query string.
        self.assertNotIn('?', _ANDROID_POLL_LOGCAT_CMD)
        tokens = shlex.split(_ANDROID_POLL_LOGCAT_CMD)
        self.assertEqual(tokens[:2], ['adb', 'shell'])
        inner_cmd = tokens[2]

        with tempfile.TemporaryDirectory() as tmpdir:
            fake_logcat = os.path.join(tmpdir, 'logcat')
            env = dict(os.environ, PATH=f'{tmpdir}:{os.environ.get("PATH", "")}')

            def _run_with_logcat(script_body: str) -> subprocess.CompletedProcess:
                with open(fake_logcat, 'w', encoding='utf-8') as f:
                    f.write(f'#!/bin/sh\n{script_body}\n')
                os.chmod(fake_logcat, 0o755)
                return subprocess.run(
                    ['/bin/sh', '-c', inner_cmd],
                    capture_output=True,
                    text=True,
                    env=env,
                    check=False,
                )

            res_match = _run_with_logcat(
                'printf "noise\\nI ICDListener: onCheckInComplete\\n"; exit 0'
            )
            self.assertEqual(res_match.returncode, 0)
            self.assertIn('onCheckInComplete', res_match.stdout)

            res_nomatch = _run_with_logcat('printf "unrelated line\\n"; exit 0')
            self.assertEqual(res_nomatch.returncode, 0)
            self.assertEqual(res_nomatch.stdout, '')

            res_fail = _run_with_logcat('echo "logcat failed" >&2; exit 1')
            self.assertNotEqual(res_fail.returncode, 0)

    def test_restore_host_ini_files_preserves_backup_and_tmpdir_on_move_failure(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir
            harness._isolate_host_ini_files(run_tmpdir)
            self.assertEqual(set(harness._backed_up_ini_files.keys()), set(ini_paths))
            for path in ini_paths:
                self.assertFalse(os.path.exists(path))

            real_move = shutil.move
            fail_target = ini_paths[1]

            def flaky_move(src, dst, *args, **kwargs):
                if dst == fail_target:
                    raise OSError('simulated restore failure')
                return real_move(src, dst, *args, **kwargs)

            with mock.patch('AndroidBleThreadSilabsLitIcdTest.shutil.move', side_effect=flaky_move):
                restored = harness._restore_host_ini_files()

            self.assertFalse(restored)
            self.assertEqual(list(harness._backed_up_ini_files.keys()), [fail_target])
            self.assertTrue(os.path.exists(harness._backed_up_ini_files[fail_target]))
            with open(ini_paths[0], encoding='utf-8') as f:
                self.assertEqual(f.read(), 'orig-0')
            with open(ini_paths[2], encoding='utf-8') as f:
                self.assertEqual(f.read(), 'orig-2')

            harness._cleanup_run_tmpdir()
            self.assertEqual(harness._run_tmpdir, run_tmpdir)
            self.assertTrue(os.path.isdir(run_tmpdir))
            self.assertTrue(os.path.exists(harness._backed_up_ini_files[fail_target]))

            restored_retry = harness._restore_host_ini_files()
            self.assertTrue(restored_retry)
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._ini_lock_fp)
            for idx, path in enumerate(ini_paths):
                with open(path, encoding='utf-8') as f:
                    self.assertEqual(f.read(), f'orig-{idx}')
            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_restore_host_ini_files_no_backup_retry_idempotency(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            with open(ini_paths[1], 'w', encoding='utf-8') as f:
                f.write('orig-1')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir
            harness._isolate_host_ini_files(run_tmpdir)

            # Simulate test-created files for paths that had no original backup.
            with open(ini_paths[0], 'w', encoding='utf-8') as f:
                f.write('test-0')
            with open(ini_paths[2], 'w', encoding='utf-8') as f:
                f.write('test-2')

            real_move = shutil.move

            def flaky_move(src, dst, *args, **kwargs):
                if dst == ini_paths[1]:
                    raise OSError('simulated restore failure')
                return real_move(src, dst, *args, **kwargs)

            with mock.patch('AndroidBleThreadSilabsLitIcdTest.shutil.move', side_effect=flaky_move):
                self.assertFalse(harness._restore_host_ini_files())

            self.assertFalse(os.path.exists(ini_paths[0]))
            self.assertFalse(os.path.exists(ini_paths[2]))
            self.assertIsNotNone(harness._ini_lock_fp)

            # A newly created file at an already-restored no-backup path must
            # not be deleted by a subsequent retry.
            with open(ini_paths[0], 'w', encoding='utf-8') as f:
                f.write('post-restore-0')

            self.assertTrue(harness._restore_host_ini_files())
            self.assertIsNone(harness._ini_lock_fp)
            with open(ini_paths[0], encoding='utf-8') as f:
                self.assertEqual(f.read(), 'post-restore-0')
            with open(ini_paths[1], encoding='utf-8') as f:
                self.assertEqual(f.read(), 'orig-1')
            harness._cleanup_run_tmpdir()

    def test_isolate_host_ini_files_flock_contention(self):
        harness1 = TestAndroidBleThreadSilabsLitIcdDevice()
        harness2 = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            run_tmpdir1 = tempfile.mkdtemp(dir=base_dir, prefix='run1_')
            run_tmpdir2 = tempfile.mkdtemp(dir=base_dir, prefix='run2_')
            harness1._HOST_INI_PATHS = ini_paths
            harness2._HOST_INI_PATHS = ini_paths
            harness1._run_tmpdir = run_tmpdir1
            harness2._run_tmpdir = run_tmpdir2

            harness1._isolate_host_ini_files(run_tmpdir1)
            try:
                with open(ini_paths[0], 'w', encoding='utf-8') as f:
                    f.write('in-flight-harness1')
                with self.assertRaises(RuntimeError):
                    harness2._isolate_host_ini_files(run_tmpdir2)
                # Failed contender's finally-block restore must be a no-op.
                self.assertTrue(harness2._restore_host_ini_files())
                with open(ini_paths[0], encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'in-flight-harness1')
            finally:
                self.assertTrue(harness1._restore_host_ini_files())
                harness1._cleanup_run_tmpdir()

            # Once harness1 releases the lock, harness2 can isolate and restore.
            harness2._isolate_host_ini_files(run_tmpdir2)
            self.assertTrue(harness2._restore_host_ini_files())
            harness2._cleanup_run_tmpdir()

    def test_restore_host_ini_files_reconciles_interrupted_move_without_deleting_original(
        self,
    ):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir
            harness._isolate_host_ini_files(run_tmpdir)
            self.assertIsNotNone(harness._ini_lock_stack)
            self.assertIsNotNone(harness._ini_lock_fp)

            real_move = shutil.move
            interrupted_target = ini_paths[1]

            def interrupted_move(src, dst, *args, **kwargs):
                result = real_move(src, dst, *args, **kwargs)
                if dst == interrupted_target:
                    raise SystemExit(143)
                return result

            with mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                side_effect=interrupted_move,
            ), self.assertRaises(SystemExit):
                harness._restore_host_ini_files()

            # Move succeeded on disk before SystemExit interrupted bookkeeping.
            self.assertIn(interrupted_target, harness._backed_up_ini_files)
            self.assertFalse(
                os.path.lexists(harness._backed_up_ini_files[interrupted_target])
            )
            with open(interrupted_target, encoding='utf-8') as f:
                self.assertEqual(f.read(), 'orig-1')

            # Retry / atexit pass must reconcile bookkeeping without deleting
            # the already-restored original at interrupted_target.
            self.assertTrue(harness._restore_host_ini_files())
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            for idx, path in enumerate(ini_paths):
                with open(path, encoding='utf-8') as f:
                    self.assertEqual(f.read(), f'orig-{idx}')
            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_isolate_and_restore_host_ini_files_preserves_dangling_symlinks(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            targets = tuple(
                os.path.join(base_dir, f'nonexistent_target_{idx}.ini')
                for idx in range(len(ini_paths))
            )
            for path, target in zip(ini_paths, targets):
                os.symlink(target, path)
                self.assertTrue(os.path.lexists(path))
                self.assertFalse(os.path.exists(path))

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir
            harness._isolate_host_ini_files(run_tmpdir)

            for path in ini_paths:
                self.assertFalse(os.path.lexists(path))
                backup_path = harness._backed_up_ini_files[path]
                self.assertTrue(os.path.lexists(backup_path))
                self.assertFalse(os.path.exists(backup_path))
                with open(path, 'w', encoding='utf-8') as f:
                    f.write('test-created')

            self.assertTrue(harness._restore_host_ini_files())
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            for path, target in zip(ini_paths, targets):
                self.assertTrue(os.path.islink(path))
                self.assertTrue(os.path.lexists(path))
                self.assertFalse(os.path.exists(path))
                self.assertEqual(os.readlink(path), target)

            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_isolate_host_ini_files_cleans_partial_backup_without_overwriting_original(
        self,
    ):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            real_move = shutil.move
            partial_target = ini_paths[1]
            partial_backup = os.path.join(
                run_tmpdir, f'backup_{os.path.basename(partial_target)}'
            )

            def partial_cross_fs_move(src, dst, *args, **kwargs):
                if src == partial_target:
                    # Simulate cross-FS shutil.move failing after writing a
                    # truncated copy to dst while src is still intact.
                    with open(dst, 'w', encoding='utf-8') as f:
                        f.write('partial-1')
                    raise SystemExit(143)
                return real_move(src, dst, *args, **kwargs)

            with mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                side_effect=partial_cross_fs_move,
            ), self.assertRaises(SystemExit):
                harness._isolate_host_ini_files(run_tmpdir)

            self.assertFalse(os.path.lexists(partial_backup))
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._in_flight_ini_path)
            self.assertIsNone(harness._in_flight_ini_id)
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            for idx, path in enumerate(ini_paths):
                with open(path, encoding='utf-8') as f:
                    self.assertEqual(f.read(), f'orig-{idx}')

            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_restore_host_ini_files_interrupted_between_restored_add_and_backup_pop(
        self,
    ):
        class _InterruptAfterAddSet(set):

            def __init__(self, initial, target):
                super().__init__(initial)
                self._target = target
                self._tripped = False

            def add(self, elem):
                super().add(elem)
                if elem == self._target and not self._tripped:
                    self._tripped = True
                    raise SystemExit(143)

        for branch in ('restore', 'reconcile'):
            with self.subTest(branch=branch):
                harness = TestAndroidBleThreadSilabsLitIcdDevice()
                with tempfile.TemporaryDirectory() as base_dir:
                    ini_dir = os.path.join(base_dir, 'host_tmp')
                    os.makedirs(ini_dir)
                    ini_paths = tuple(
                        os.path.join(ini_dir, name)
                        for name in (
                            'chip_factory.ini',
                            'chip_config.ini',
                            'chip_counters.ini',
                        )
                    )
                    for idx, path in enumerate(ini_paths):
                        with open(path, 'w', encoding='utf-8') as f:
                            f.write(f'orig-{idx}')

                    run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
                    harness._HOST_INI_PATHS = ini_paths
                    harness._run_tmpdir = run_tmpdir
                    harness._isolate_host_ini_files(run_tmpdir)

                    target = ini_paths[1]
                    if branch == 'reconcile':
                        # Simulate backup already moved back before bookkeeping.
                        shutil.move(harness._backed_up_ini_files[target], target)

                    harness._restored_ini_paths = _InterruptAfterAddSet(
                        harness._restored_ini_paths, target
                    )
                    with self.assertRaises(SystemExit):
                        harness._restore_host_ini_files()

                    # add() ran before pop(), leaving target in both structures.
                    self.assertIn(target, harness._restored_ini_paths)
                    self.assertIn(target, harness._backed_up_ini_files)
                    with open(target, encoding='utf-8') as f:
                        self.assertEqual(f.read(), 'orig-1')

                    # Retry / atexit pass drains stale backup entry without
                    # deleting the restored original and releases tmpdir/lock.
                    self.assertTrue(harness._restore_host_ini_files())
                    self.assertEqual(harness._backed_up_ini_files, {})
                    self.assertIsNone(harness._ini_lock_fp)
                    self.assertIsNone(harness._ini_lock_stack)
                    for idx, path in enumerate(ini_paths):
                        with open(path, encoding='utf-8') as f:
                            self.assertEqual(f.read(), f'orig-{idx}')

                    harness._cleanup_run_tmpdir()
                    self.assertIsNone(harness._run_tmpdir)
                    self.assertFalse(os.path.exists(run_tmpdir))

    def test_in_flight_restore_preserves_backup_when_source_recreated_with_new_inode(
        self,
    ):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            real_move = shutil.move
            target = ini_paths[1]
            backup = os.path.join(run_tmpdir, f'backup_{os.path.basename(target)}')

            def move_then_external_recreate(src, dst, *args, **kwargs):
                result = real_move(src, dst, *args, **kwargs)
                if src == target:
                    # External writer creates a brand-new inode at target before
                    # _in_flight_ini_path is cleared.
                    with open(src, 'w', encoding='utf-8') as f:
                        f.write('external-new-1')
                    raise SystemExit(143)
                return result

            try:
                with mock.patch(
                    'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                    side_effect=move_then_external_recreate,
                ), self.assertLogs(harness.logger, level='WARNING') as first_logs, self.assertRaises(SystemExit):
                    harness._isolate_host_ini_files(run_tmpdir)

                self.assertTrue(any(backup in msg for msg in first_logs.output))
                self.assertTrue(harness._ini_isolated)
                self.assertIn(target, harness._backed_up_ini_files)
                self.assertEqual(harness._in_flight_ini_path, target)
                self.assertIsNotNone(harness._in_flight_ini_id)
                with open(backup, encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'orig-1')
                with open(target, encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'external-new-1')

                # Retry / atexit pass must also fail-closed and preserve both files.
                with self.assertLogs(harness.logger, level='WARNING') as retry_logs:
                    self.assertFalse(harness._restore_host_ini_files())
                self.assertTrue(any(backup in msg for msg in retry_logs.output))
                self.assertIn(target, harness._backed_up_ini_files)
                self.assertEqual(harness._in_flight_ini_path, target)
                with open(backup, encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'orig-1')
                with open(target, encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'external-new-1')

                # Non-conflicting INI files were restored normally.
                with open(ini_paths[0], encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'orig-0')
                with open(ini_paths[2], encoding='utf-8') as f:
                    self.assertEqual(f.read(), 'orig-2')

                harness._cleanup_run_tmpdir()
                self.assertEqual(harness._run_tmpdir, run_tmpdir)
                self.assertTrue(os.path.isdir(run_tmpdir))
                self.assertTrue(os.path.lexists(backup))
            finally:
                harness._release_host_ini_lock()

    def test_in_flight_partial_backup_unlinked_before_bookkeeping_and_survives_interrupt(
        self,
    ):
        unlinked_before_add = []

        class _InterruptAfterAddSet(set):

            def __init__(self, initial, target, backup_path):
                super().__init__(initial)
                self._target = target
                self._backup_path = backup_path
                self._tripped = False

            def add(self, elem):
                if elem == self._target and not self._tripped:
                    unlinked_before_add.append(not os.path.lexists(self._backup_path))
                    self._tripped = True
                    super().add(elem)
                    raise SystemExit(143)
                super().add(elem)

        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            real_move = shutil.move
            target = ini_paths[1]
            backup = os.path.join(run_tmpdir, f'backup_{os.path.basename(target)}')

            def partial_cross_fs_move(src, dst, *args, **kwargs):
                if src == target:
                    with open(dst, 'w', encoding='utf-8') as f:
                        f.write('partial-1')
                    harness._restored_ini_paths = _InterruptAfterAddSet(
                        harness._restored_ini_paths, target, backup
                    )
                    raise SystemExit(143)
                return real_move(src, dst, *args, **kwargs)

            with mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                side_effect=partial_cross_fs_move,
            ), self.assertRaises(SystemExit):
                harness._isolate_host_ini_files(run_tmpdir)

            # F1: partial backup was unlinked before bookkeeping add() raised.
            self.assertEqual(unlinked_before_add, [True])
            self.assertFalse(os.path.lexists(backup))
            self.assertIn(target, harness._restored_ini_paths)
            self.assertIn(target, harness._backed_up_ini_files)

            # Retry pass drains bookkeeping and releases lock/tmpdir cleanly.
            self.assertTrue(harness._restore_host_ini_files())
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._in_flight_ini_path)
            self.assertIsNone(harness._in_flight_ini_id)
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            for idx, path in enumerate(ini_paths):
                with open(path, encoding='utf-8') as f:
                    self.assertEqual(f.read(), f'orig-{idx}')

            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_in_flight_restore_falls_back_to_backup_when_source_missing(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            real_move = shutil.move
            target = ini_paths[1]

            def move_then_interrupt(src, dst, *args, **kwargs):
                result = real_move(src, dst, *args, **kwargs)
                if src == target:
                    raise SystemExit(143)
                return result

            with mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                side_effect=move_then_interrupt,
            ), self.assertRaises(SystemExit):
                harness._isolate_host_ini_files(run_tmpdir)

            self.assertFalse(harness._ini_isolated)
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._in_flight_ini_path)
            self.assertIsNone(harness._in_flight_ini_id)
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            for idx, path in enumerate(ini_paths):
                with open(path, encoding='utf-8') as f:
                    self.assertEqual(f.read(), f'orig-{idx}')

            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_in_flight_partial_backup_unlink_oserror_logs_warning_and_finishes(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            for idx, path in enumerate(ini_paths):
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(f'orig-{idx}')

            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            real_move = shutil.move
            real_unlink = os.unlink
            target = ini_paths[1]
            backup = os.path.join(run_tmpdir, f'backup_{os.path.basename(target)}')

            def partial_cross_fs_move(src, dst, *args, **kwargs):
                if src == target:
                    with open(dst, 'w', encoding='utf-8') as f:
                        f.write('partial-1')
                    raise SystemExit(143)
                return real_move(src, dst, *args, **kwargs)

            def failing_unlink(path, *args, **kwargs):
                if path == backup:
                    raise PermissionError('unlink denied')
                return real_unlink(path, *args, **kwargs)

            with mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                side_effect=partial_cross_fs_move,
            ), mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.os.unlink',
                side_effect=failing_unlink,
            ), self.assertLogs(harness.logger, level='WARNING') as logs, self.assertRaises(SystemExit):
                harness._isolate_host_ini_files(run_tmpdir)

            self.assertTrue(any(backup in msg for msg in logs.output))
            self.assertEqual(harness._backed_up_ini_files, {})
            self.assertIsNone(harness._in_flight_ini_path)
            self.assertIsNone(harness._in_flight_ini_id)
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            for idx, path in enumerate(ini_paths):
                with open(path, encoding='utf-8') as f:
                    self.assertEqual(f.read(), f'orig-{idx}')

            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_in_flight_lstat_oserror_fails_closed_preserving_backup(self):
        for fail_on in ('ini', 'backup'):
            with self.subTest(fail_on=fail_on):
                harness = TestAndroidBleThreadSilabsLitIcdDevice()
                with tempfile.TemporaryDirectory() as base_dir:
                    ini_dir = os.path.join(base_dir, 'host_tmp')
                    os.makedirs(ini_dir)
                    ini_paths = tuple(
                        os.path.join(ini_dir, name)
                        for name in (
                            'chip_factory.ini',
                            'chip_config.ini',
                            'chip_counters.ini',
                        )
                    )
                    for idx, path in enumerate(ini_paths):
                        with open(path, 'w', encoding='utf-8') as f:
                            f.write(f'orig-{idx}')

                    run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
                    harness._HOST_INI_PATHS = ini_paths
                    harness._run_tmpdir = run_tmpdir

                    real_move = shutil.move
                    real_lstat = os.lstat
                    target = ini_paths[1]
                    backup = os.path.join(
                        run_tmpdir, f'backup_{os.path.basename(target)}'
                    )
                    fail_path = target if fail_on == 'ini' else backup
                    armed = [False]

                    def partial_cross_fs_move(src, dst, *args, **kwargs):
                        if src == target:
                            with open(dst, 'w', encoding='utf-8') as f:
                                f.write('partial-1')
                            armed[0] = True
                            raise SystemExit(143)
                        return real_move(src, dst, *args, **kwargs)

                    def failing_lstat(path, *args, **kwargs):
                        if armed[0] and path == fail_path:
                            raise PermissionError('lstat denied')
                        return real_lstat(path, *args, **kwargs)

                    try:
                        with mock.patch(
                            'AndroidBleThreadSilabsLitIcdTest.shutil.move',
                            side_effect=partial_cross_fs_move,
                        ), mock.patch(
                            'AndroidBleThreadSilabsLitIcdTest.os.lstat',
                            side_effect=failing_lstat,
                        ), self.assertLogs(harness.logger, level='WARNING') as logs, self.assertRaises(SystemExit):
                            harness._isolate_host_ini_files(run_tmpdir)

                        self.assertTrue(any(backup in msg for msg in logs.output))
                        self.assertTrue(harness._ini_isolated)
                        self.assertIn(target, harness._backed_up_ini_files)
                        self.assertEqual(harness._in_flight_ini_path, target)
                        self.assertIsNotNone(harness._in_flight_ini_id)
                        self.assertTrue(os.path.lexists(backup))

                        harness._cleanup_run_tmpdir()
                        self.assertEqual(harness._run_tmpdir, run_tmpdir)
                        self.assertTrue(os.path.isdir(run_tmpdir))
                    finally:
                        harness._release_host_ini_lock()

    def test_save_host_session_keylog_requires_ini_lock_and_ownership(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            out_dir = os.path.join(base_dir, 'out')
            os.makedirs(ini_dir)
            os.makedirs(out_dir)
            keylog_src = os.path.join(base_dir, 'matter_session_keys.log')
            with open(keylog_src, 'w', encoding='utf-8') as f:
                f.write(
                    'MATTER_SESSION_KEYS v=1 type=CASE role=responder'
                    ' local_sid=1 peer_sid=2 local_node=0000000000000001'
                    ' peer_node=000000000001B669'
                    ' i2r=0123456789abcdef0123456789abcdef'
                    ' r2i=fedcba9876543210fedcba9876543210\n'
                )
            expected_out = os.path.join(out_dir, 'matter_session_keys.txt')
            ini_paths = tuple(
                os.path.join(ini_dir, name)
                for name in ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            )
            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            with mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.SESSION_KEYLOG_DEVICE_PATH',
                keylog_src,
            ), mock.patch.dict(
                os.environ, {'CIRQUE_PCAP_DIR': out_dir}, clear=False
            ), mock.patch(
                'AndroidBleThreadMobileDeviceTest.TestAndroidBleThreadMobileDevice.save_device_logs',
                return_value=None,
            ):
                # Lock refused / not isolated -> neither helper writes keylog.
                self.assertFalse(harness._ini_isolated)
                self.assertFalse(harness._session_keylog_owned)
                self.assertIsNone(harness._save_host_session_keylog())
                harness.save_device_logs()
                self.assertFalse(os.path.exists(expected_out))

                # Lock held, but ownership not yet claimed -> still skipped.
                harness._isolate_host_ini_files(run_tmpdir)
                try:
                    self.assertTrue(harness._ini_isolated)
                    self.assertIsNone(harness._save_host_session_keylog())
                    self.assertFalse(os.path.exists(expected_out))

                    # Lock held + ownership claimed -> writes keylog.
                    harness._session_keylog_owned = True
                    saved_path = harness._save_host_session_keylog()
                    self.assertEqual(saved_path, expected_out)
                    self.assertTrue(os.path.isfile(expected_out))
                finally:
                    self.assertTrue(harness._restore_host_ini_files())

                # After lock released -> subsequent save calls skip keylog.
                os.remove(expected_out)
                self.assertFalse(harness._ini_isolated)
                self.assertIsNone(harness._save_host_session_keylog())
                harness.save_device_logs()
                self.assertFalse(os.path.exists(expected_out))
                harness._cleanup_run_tmpdir()

    def test_pty_unix_bridge_waits_for_kernel_pty_drain_on_socket_eof(self):
        bridge_script = (
            CHIP_REPO_PATH
            / 'src/test_driver/linux-cirque/helper/silabs_pty_unix_bridge.py'
        )
        with tempfile.TemporaryDirectory() as tmpdir:
            sock_path = os.path.join(tmpdir, 'hci.sock')
            link_path = os.path.join(tmpdir, 'ttyBT0')
            server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                server.bind(sock_path)
                server.listen(1)
                with subprocess.Popen(
                    [sys.executable, '-B', str(bridge_script), link_path, sock_path],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                ) as proc:
                    try:
                        server.settimeout(5.0)
                        conn, _ = server.accept()
                        try:
                            deadline = time.monotonic() + 5.0
                            while not os.path.islink(link_path) and time.monotonic() < deadline:
                                time.sleep(0.02)
                            self.assertTrue(os.path.islink(link_path))

                            pty_fd = os.open(link_path, os.O_RDWR | os.O_NOCTTY)
                            try:
                                payload = b'H4-KERNEL-DRAIN-' * 128
                                conn.sendall(payload)
                                conn.shutdown(socket.SHUT_WR)
                                # Delay slave read so bridge empties Python buffers
                                # into the kernel PTY buffer before we consume it.
                                time.sleep(0.15)
                                self.assertIsNone(
                                    proc.poll(),
                                    'Bridge exited before kernel PTY buffer drained',
                                )

                                os.set_blocking(pty_fd, False)
                                received = bytearray()
                                read_deadline = time.monotonic() + 2.0
                                while (
                                    len(received) < len(payload)
                                    and time.monotonic() < read_deadline
                                ):
                                    try:
                                        chunk = os.read(pty_fd, 4096)
                                        if not chunk:
                                            break
                                        received.extend(chunk)
                                    except BlockingIOError:
                                        time.sleep(0.01)

                                self.assertEqual(bytes(received), payload)
                            finally:
                                os.close(pty_fd)
                        finally:
                            conn.close()
                        self.assertEqual(proc.wait(timeout=5.0), 0)
                    finally:
                        if proc.poll() is None:
                            proc.kill()
                            proc.wait(timeout=3.0)
            finally:
                server.close()

    def test_pty_unix_bridge_drains_buffered_data_on_socket_eof(self):
        bridge_script = (
            CHIP_REPO_PATH
            / 'src/test_driver/linux-cirque/helper/silabs_pty_unix_bridge.py'
        )
        with tempfile.TemporaryDirectory() as tmpdir:
            sock_path = os.path.join(tmpdir, 'hci.sock')
            link_path = os.path.join(tmpdir, 'ttyBT0')
            server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                server.bind(sock_path)
                server.listen(1)
                with subprocess.Popen(
                    [sys.executable, '-B', str(bridge_script), link_path, sock_path],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                ) as proc:
                    try:
                        server.settimeout(5.0)
                        conn, _ = server.accept()
                        try:
                            deadline = time.monotonic() + 5.0
                            while not os.path.islink(link_path) and time.monotonic() < deadline:
                                time.sleep(0.02)
                            self.assertTrue(os.path.islink(link_path))

                            pty_fd = os.open(link_path, os.O_RDWR | os.O_NOCTTY)
                            try:
                                # Send payload from server then immediately half-close
                                # its write end while the PTY writes a reply.
                                payload_s2p = b'H4-EVT-FROM-SOCK-' * 200
                                payload_p2s = b'H4-CMD-FROM-PTY-' * 64
                                conn.sendall(payload_s2p)
                                os.write(pty_fd, payload_p2s)
                                conn.shutdown(socket.SHUT_WR)

                                received_p2s = bytearray()
                                conn.settimeout(2.0)
                                while len(received_p2s) < len(payload_p2s):
                                    chunk = conn.recv(4096)
                                    if not chunk:
                                        break
                                    received_p2s.extend(chunk)

                                os.set_blocking(pty_fd, False)
                                received_s2p = bytearray()
                                read_deadline = time.monotonic() + 2.0
                                while (
                                    len(received_s2p) < len(payload_s2p)
                                    and time.monotonic() < read_deadline
                                ):
                                    try:
                                        chunk = os.read(pty_fd, 4096)
                                        if not chunk:
                                            break
                                        received_s2p.extend(chunk)
                                    except BlockingIOError:
                                        time.sleep(0.01)

                                self.assertEqual(bytes(received_s2p), payload_s2p)
                                self.assertEqual(bytes(received_p2s), payload_p2s)
                            finally:
                                os.close(pty_fd)
                        finally:
                            conn.close()
                        self.assertEqual(proc.wait(timeout=5.0), 0)
                    finally:
                        if proc.poll() is None:
                            proc.kill()
                            proc.wait(timeout=3.0)
            finally:
                server.close()

    def test_register_chiptool_srp_service_shields_mdns_on_third_attempt(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        calls = []

        def fake_exec(dev_id, cmd):
            calls.append((dev_id, cmd))
            if 'iptables -I INPUT -i wlan0' in cmd or 'iptables -D INPUT -i wlan0' in cmd:
                return {'output': ''}
            if len([c for _, c in calls if 'srp server service' in c]) >= 7:
                return {
                    'output': (
                        '6BA098F258162966-000000000001B669'
                        '._matter._tcp.default.service.arpa.\n'
                        '    deleted: false\n'
                        '    port: 36532\n'
                        '    host: android-chiptool.default.service.arpa.\n'
                        '    addresses: [fd11:22:0:0:0:0:0:3]\n'
                        'Done\n'
                    )
                }
            return {'output': 'Done\n'}

        harness.execute_device_cmd = fake_exec
        ok = harness._register_chiptool_srp_service(
            'tbr0', '6BA098F258162966-000000000001B669', '36532', max_attempts=3
        )
        self.assertTrue(ok)
        cmds = [c for _, c in calls]
        self.assertTrue(any('iptables -I INPUT -i wlan0 -p udp --dport 5353 -j DROP' in c for c in cmds))
        self.assertTrue(any('iptables -D INPUT -i wlan0 -p udp --dport 5353 -j DROP' in c for c in cmds))
        self.assertTrue(cmds[-1].startswith('sh -c "iptables -D INPUT'))

    def test_ot_sim_flash_path_validates_port_offset(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        self.assertEqual(
            harness._ot_sim_flash_path('34', 2),
            '/tmp/openthread-simulation/34_2.flash',
        )
        for bad_offset in ('../34', '', '34;id'):
            with self.subTest(port_offset=bad_offset), self.assertRaises(ValueError):
                harness._ot_sim_flash_path(bad_offset, 2)

    def test_isolate_extra_paths_removes_test_created_flash_when_initially_absent(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            os.makedirs(ini_dir)
            ini_names = ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            ini_paths = tuple(os.path.join(ini_dir, name) for name in ini_names)
            flash_dir = os.path.join(base_dir, 'openthread-simulation')
            flash_path = os.path.join(flash_dir, '34_2.flash')
            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            harness._isolate_host_ini_files(run_tmpdir, extra_paths=(flash_path,))
            os.makedirs(flash_dir)
            with open(flash_path, 'w', encoding='utf-8') as f:
                f.write('test-created-flash')
            self.assertTrue(os.path.exists(flash_path))

            self.assertTrue(harness._restore_host_ini_files())
            self.assertFalse(os.path.lexists(flash_path))
            self.assertEqual(harness._isolated_host_paths, ())
            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_isolate_extra_paths_restores_preexisting_flash_and_rejects_dup_basename(
        self,
    ):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        with tempfile.TemporaryDirectory() as base_dir:
            ini_dir = os.path.join(base_dir, 'host_tmp')
            flash_dir = os.path.join(base_dir, 'openthread-simulation')
            os.makedirs(ini_dir)
            os.makedirs(flash_dir)
            ini_names = ('chip_factory.ini', 'chip_config.ini', 'chip_counters.ini')
            ini_paths = tuple(os.path.join(ini_dir, name) for name in ini_names)
            flash_path = os.path.join(flash_dir, '34_2.flash')
            with open(flash_path, 'w', encoding='utf-8') as f:
                f.write('orig-flash')
            run_tmpdir = tempfile.mkdtemp(dir=base_dir, prefix='run_')
            harness._HOST_INI_PATHS = ini_paths
            harness._run_tmpdir = run_tmpdir

            dup_path = os.path.join(flash_dir, 'chip_factory.ini')
            with self.assertRaises(ValueError):
                harness._isolate_host_ini_files(run_tmpdir, extra_paths=(dup_path,))
            self.assertFalse(harness._ini_isolated)
            self.assertIsNone(harness._ini_lock_fp)
            self.assertIsNone(harness._ini_lock_stack)
            self.assertFalse(os.path.exists(os.path.join(ini_dir, '.chip_host_ini.lock')))

            harness._isolate_host_ini_files(run_tmpdir, extra_paths=(flash_path,))
            self.assertFalse(os.path.lexists(flash_path))
            with open(flash_path, 'w', encoding='utf-8') as f:
                f.write('run-flash')

            self.assertTrue(harness._restore_host_ini_files())
            with open(flash_path, encoding='utf-8') as f:
                self.assertEqual(f.read(), 'orig-flash')
            self.assertEqual(harness._isolated_host_paths, ())
            harness._cleanup_run_tmpdir()
            self.assertIsNone(harness._run_tmpdir)
            self.assertFalse(os.path.exists(run_tmpdir))

    def test_commissioning_test_isolates_resolved_ot_sim_flash_path(self):
        harness = TestAndroidBleThreadSilabsLitIcdDevice()
        for idx, dev in enumerate(harness.device_config.values()):
            dev['id'] = f'dev-{idx}'
        recorded = []

        def record_and_stop(run_tmpdir, extra_paths=()):
            recorded.append((run_tmpdir, extra_paths))
            raise RuntimeError('stop-after-isolate')

        with (
            mock.patch.object(harness, '_setup_android_emulator_node'),
            mock.patch(
                'AndroidBleThreadSilabsLitIcdTest.'
                'TestAndroidBleThreadMobileDevice._isolate_eth0_and_start_avahi'
            ),
            mock.patch.object(
                harness, '_setup_thread_border_routers', return_value='dataset'
            ),
            mock.patch.object(harness, '_install_enhanced_srp_bridger'),
            mock.patch(
                'AndroidBleThreadSilabsLitIcdTest._resolve_tbr_port_offset',
                return_value='34',
            ),
            mock.patch.object(
                harness, '_isolate_host_ini_files', side_effect=record_and_stop
            ),
            self.assertRaisesRegex(RuntimeError, 'stop-after-isolate'),
        ):
            harness.run_android_ble_thread_commissioning_test()

        self.assertEqual(len(recorded), 1)
        run_tmpdir_arg, extra_paths_arg = recorded[0]
        self.assertEqual(extra_paths_arg, ('/tmp/openthread-simulation/34_2.flash',))
        self.assertIsNone(harness._run_tmpdir)
        self.assertFalse(os.path.exists(run_tmpdir_arg))

    @unittest.skipUnless(
        CHIP_SILABS_LIT_ICD_APP_PATH.is_file(),
        f'{CHIP_SILABS_LIT_ICD_APP_PATH} not built',
    )
    def test_silabs_lit_icd_binary_is_32bit_arm_elf(self):
        with open(CHIP_SILABS_LIT_ICD_APP_PATH, 'rb') as f:
            hdr = f.read(20)
        self.assertEqual(hdr[:4], b'\x7fELF')
        self.assertEqual(hdr[4], 1, 'Expected ELFCLASS32 (32-bit ELF)')
        e_machine = struct.unpack('<H', hdr[18:20])[0]
        self.assertEqual(e_machine, 40, f'Expected EM_ARM (40), got {e_machine}')


if __name__ == '__main__':
    unittest.main()
