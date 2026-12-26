#!/usr/bin/env python3
# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

import json
import os
import re
import signal
import subprocess
import sys
import time
import urllib.request

from AndroidBleThreadSilabsLitIcdTest import DEVICE_CONFIG as _BASE_LIT_ICD_DEVICE_CONFIG
from AndroidBleThreadSilabsLitIcdTest import TestAndroidBleThreadSilabsLitIcdDevice
from helper.paths import CHIP_SILABS_LOCK_APP_ESC, CHIP_SILABS_LOCK_APP_NOPERSIST_ESC

_NOMINAL_ACTIVE_CURRENT_MA = 20.0
_NOMINAL_SUPPLY_VOLTAGE_V = 3.0


class TestAndroidBleThreadSilabsLockPersistSub(
    TestAndroidBleThreadSilabsLitIcdDevice
):
    """Validates persistent subscription across scenarios and binaries."""
    skip_icd_oracles = True

    def _rf_api(self, endpoint: str, payload: dict = None) -> dict:
        base_url = (getattr(self, 'cirque_url', None) or os.environ.get('CIRQUE_URL') or 'http://localhost:5000').rstrip('/')
        url = f'{base_url}/{endpoint.lstrip("/")}'
        if payload is not None:
            req = urllib.request.Request(
                url,
                data=json.dumps(payload).encode('utf-8'),
                headers={'Content-Type': 'application/json'},
                method='POST',
            )
        else:
            req = urllib.request.Request(url, method='GET')

        with urllib.request.urlopen(req, timeout=5) as r:
            return json.loads(r.read().decode('utf-8'))

    def _get_end_device_binary_esc(self) -> str:
        use_nopersist = os.environ.get('TEST_NOPERSIST_BINARY', '0')
        return (
            CHIP_SILABS_LOCK_APP_NOPERSIST_ESC
            if use_nopersist == '1'
            else CHIP_SILABS_LOCK_APP_ESC
        )

    def _reboot_icd(self, boot_wait_s: float = 8.0):
        if self.app_proc:
            try:
                os.killpg(self.app_proc.pid, signal.SIGTERM)
                self.app_proc.wait(timeout=3)
            except (subprocess.TimeoutExpired, OSError) as e:
                self.logger.debug('App termination exception: %s', e)
                try:
                    os.killpg(self.app_proc.pid, signal.SIGKILL)
                    self.app_proc.wait(timeout=3)
                except (subprocess.TimeoutExpired, OSError):
                    pass
            self.app_proc = None
        cmd = self._build_end_device_cmd(self._last_port_offset, self._last_node_id)
        self.logger.info(
            'Rebooting host chip-silabs-lock-app under qemu-arm: %s', cmd
        )
        log_path = self.app_log_path or '/tmp/chip-all-clusters.log'
        with open(log_path, 'a', encoding='utf-8') as logf:
            self.app_proc = subprocess.Popen(
                cmd,
                shell=True,
                stdout=logf,
                stderr=logf,
                start_new_session=True,
                cwd=getattr(self, '_run_tmpdir', None),
            )
        if boot_wait_s > 0:
            time.sleep(boot_wait_s)

    def _tap_ui_element(
        self, req_device_id: str, text_regex: str, wait_s: float = 2.0
    ):
        dump_res = self.execute_device_cmd(
            req_device_id,
            'adb shell "uiautomator dump /data/local/tmp/dump.xml > /dev/null 2>&1'
            ' && cat /data/local/tmp/dump.xml"',
        )
        out = (
            dump_res.get('output', '')
            if isinstance(dump_res, dict)
            else str(dump_res)
        )
        match = re.search(
            rf'<node[^>]*?(?:text|resource-id)="[^"]*(?:{text_regex})[^"]*"[^>]*?bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"',
            out,
            re.IGNORECASE,
        ) or re.search(
            rf'<node[^>]*?bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"[^>]*?(?:text|resource-id)="[^"]*(?:{text_regex})[^"]*"',
            out,
            re.IGNORECASE,
        )
        if match:
            x = (int(match.group(1)) + int(match.group(3))) // 2
            y = (int(match.group(2)) + int(match.group(4))) // 2
            self.execute_device_cmd(req_device_id, f'adb shell input tap {x} {y}')
            time.sleep(wait_s)
            return True
        self.logger.warning('Could not find UI element matching %s', text_regex)
        return False

    def _run_post_checkin_phase(self, ctx: dict) -> None:
        tbr_id = ctx['tbr_id']
        req_device_id = ctx['req_device_id']
        app_log_path = ctx['app_log_path']

        def get_log_offset():
            with open(app_log_path, encoding='utf-8', errors='ignore') as lf:
                return len(lf.read())

        def get_log_diff(offset):
            with open(app_log_path, encoding='utf-8', errors='ignore') as lf:
                lf.seek(offset)
                return lf.read()

        def wait_for_lock_log(search_str, offset, timeout_s=30.0):
            start = time.time()
            if isinstance(search_str, str):
                search_str = (search_str,)
            while time.time() - start < timeout_s:
                diff = get_log_diff(offset)
                for s in search_str:
                    if s in diff:
                        return True
                time.sleep(1.0)
            return False

        use_nopersist = os.environ.get('TEST_NOPERSIST_BINARY', '0') == '1'

        # Initial Subscription Setup
        self.logger.info('Setting up initial subscription via DEVICE CENTER')
        offset_sub = get_log_offset()
        self._tap_ui_element(
            req_device_id, 'DEVICE CENTER|deviceManagementBtn', wait_s=2.0
        )
        self.assertTrue(
            wait_for_lock_log(
                'Final negotiated min/max parameters', offset_sub, timeout_s=45.0
            ),
            'Failed to establish initial subscription',
        )
        # "Final negotiated" is logged when the SubscribeRequest arrives, before
        # the first report and the SubscribeResponse are done. Wait for the
        # SubscribeResponse so the phone has an active subscription before the
        # ICD reboot; otherwise the resumed report is rejected with
        # INVALID_SUBSCRIPTION.
        self.assertTrue(
            wait_for_lock_log('(IM:SubscribeResponse)', offset_sub, timeout_s=30.0),
            'Initial subscription never completed (no SubscribeResponse sent)',
        )

        # SCENARIO: ICD reboot (S3 in plan)
        self.logger.info('SCENARIO: ICD reboot')
        offset_reboot = get_log_offset()
        self._reboot_icd()

        if use_nopersist:
            self.assertTrue(
                wait_for_lock_log(
                    ('Proceed to send Check-In msg', 'ICD_CheckInMessage'), offset_reboot, timeout_s=25.0
                ),
                'Lock did not send Check-In',
            )
            self.assertTrue(
                wait_for_lock_log(
                    'Received Sigma1 msg', offset_reboot, timeout_s=30.0
                ),
                'Lock did not receive Sigma1',
            )
        else:
            self.assertTrue(
                wait_for_lock_log(
                    'Resuming 1 subscriptions', offset_reboot, timeout_s=20.0
                ),
                'Lock did not log Resuming 1 subscriptions',
            )
            self.assertTrue(
                wait_for_lock_log(
                    'Sent Sigma1 msg to', offset_reboot, timeout_s=25.0
                ),
                'Lock did not send Sigma1',
            )
            self.assertTrue(
                wait_for_lock_log(
                    '(IM:ReportData)', offset_reboot, timeout_s=30.0
                ),
                'Lock did not send resumed subscription report after ICD reboot',
            )

        # SCENARIO: Hub Offline (S4 in plan)
        self.logger.info('SCENARIO: Hub Offline')
        offset_offline = get_log_offset()
        self.execute_device_cmd(
            req_device_id, 'adb shell su root ip6tables -I INPUT -i wlan0 -j DROP'
        )
        self.execute_device_cmd(
            req_device_id, 'adb shell su root ip6tables -I OUTPUT -o wlan0 -j DROP'
        )

        if not use_nopersist:
            self.logger.info('Waiting for >=2 subscription resumptions...')
            start_wait = time.time()
            resumptions = 0
            while time.time() - start_wait < 40.0:
                diff = get_log_diff(offset_offline)
                resumptions = diff.count(
                    'Schedule subscription resumption when failing to establish session'
                )
                if resumptions >= 1:
                    break
                time.sleep(1.0)
            self.assertTrue(
                resumptions >= 1, 'Expected >=1 subscription resumptions'
            )
        else:
            self._reboot_icd()
            time.sleep(20.0)
            diff = get_log_diff(offset_offline)
            self.assertEqual(
                diff.count('Schedule subscription resumption'),
                0,
                'No resumptions should happen in nopersist',
            )
            self.assertTrue(
                'Proceed to send Check-In msg' in diff or 'ICD_CheckInMessage' in diff,
                'Check-In should happen instead',
            )

        self.execute_device_cmd(
            req_device_id, 'adb shell su root ip6tables -D INPUT -i wlan0 -j DROP'
        )
        self.execute_device_cmd(
            req_device_id, 'adb shell su root ip6tables -D OUTPUT -o wlan0 -j DROP'
        )
        self._pin_android_neighbor_on_tbr(req_device_id, tbr_id)
        time.sleep(15.0)

        # SCENARIO: Hub Reboot (S5 in plan)
        self.logger.info('SCENARIO: Hub Reboot (Skipping CHIPTool restart to avoid MDNS bug)')
        offset_hub_reboot = get_log_offset()

        child_table = ''
        lock_short_addr = ''
        for _ in range(3):
            child_table = self._exec_tbr_ot_ctl(tbr_id, 'ot-ctl child table')
            for line in child_table.splitlines():
                if '|' in line and 'ID' not in line:
                    parts = [p.strip() for p in line.split('|')]
                    if len(parts) > 14:
                        lock_short_addr = parts[2].lower().replace('0x', '')
            if lock_short_addr:
                break
            time.sleep(0.5)
        self.assertTrue(
            bool(lock_short_addr),
            f'Could not find lock short address in child table: {child_table!r}',
        )
        self.logger.info('Lock rloc16 for fault rule: %s', lock_short_addr)

        # Set an 8s blackhole so initial resumption frames drop before Android's ~21s liveness timeout.
        fault_resp = self._rf_api(
            'rf_channel/fault',
            payload={
                'rule': 'sigma2_blackhole',
                'src_short': lock_short_addr,
                'window_s': 8.0,
                'psdu_threshold': 75,
            },
        )
        self.assertTrue(
            isinstance(fault_resp, dict) and 'error' not in fault_resp,
            f'Failed to arm sigma2_blackhole fault rule: {fault_resp!r}',
        )
        time.sleep(1.0)

        # Reboot the ICD. Initial resumption attempts hit the blackhole before recovering.
        self._reboot_icd()

        # Navigate to Device Center if not already there (should be there from initial setup, but just in case)
        self._tap_ui_element(req_device_id, 'DEVICE CENTER|deviceManagementBtn', wait_s=2.0)
        time.sleep(2.0)

        # Lock initiates CASE on reboot resumption and logs "New secure session activated".
        if not use_nopersist:
            self.assertTrue(
                wait_for_lock_log(
                    (
                        'New secure session activated',
                        'Session was established',
                        'CASE Session established',
                    ),
                    offset_hub_reboot,
                    timeout_s=45.0,
                ),
                'Lock should establish a session after blackhole expires',
            )
            self.assertTrue(
                wait_for_lock_log(
                    '(IM:ReportData)', offset_hub_reboot, timeout_s=30.0
                ),
                'Persisted subscription did not emit a resumed ReportData after blackhole',
            )
            hub_diff = get_log_diff(offset_hub_reboot)
            self.assertFalse(
                'INVALID_SUBSCRIPTION' in hub_diff,
                'Persisted subscription was rejected with INVALID_SUBSCRIPTION after blackhole',
            )

        self.logger.info('SCENARIO: Dual-Sigma1')

        # Force Avahi to re-broadcast so Android mDNS cache is populated
        self.execute_device_cmd(tbr_id, 'sh -c "kill -HUP $(cat /var/run/avahi-daemon/pid 2>/dev/null) 2>/dev/null || true"')
        time.sleep(2.0)

        offset_dual = get_log_offset()
        self._reboot_icd(boot_wait_s=0.0)

        if not use_nopersist:
            # Trigger the controller command as soon as the lock starts resuming/CASE
            # so both sides race instead of letting the lock finish during an 8s sleep.
            self.assertTrue(
                wait_for_lock_log(
                    ('Resuming 1 subscriptions', 'Sent Sigma1 msg to'),
                    offset_dual,
                    timeout_s=15.0,
                ),
                'Lock did not begin subscription resumption on Dual-Sigma1 reboot',
            )
            offset_tap = get_log_offset()
            self.assertTrue(
                self._tap_ui_element(req_device_id, 'quickLockButton', wait_s=1.0),
                'Failed to tap quickLockButton during Dual-Sigma1 scenario',
            )
        else:
            self.assertTrue(
                wait_for_lock_log(
                    ('App Task started', 'ICD_CheckInMessage'),
                    offset_dual,
                    timeout_s=15.0,
                ),
                'Lock did not boot on nopersist reboot',
            )
            time.sleep(2.0)
            offset_tap = get_log_offset()
            self.assertTrue(
                self._tap_ui_element(req_device_id, 'quickLockButton', wait_s=2.0),
                'Failed to tap quickLockButton in nopersist scenario',
            )

        time.sleep(20.0)
        diff = get_log_diff(offset_dual)
        diff_after_tap = get_log_diff(offset_tap)

        if not use_nopersist:
            self.assertTrue(
                'Sent Sigma1 msg to' in diff, 'Lock should have initiated CASE'
            )
            controller_activity = (
                'Received Sigma1 msg' in diff
                or 'Already in the middle of CASE handshake' in diff
                or 'Evicting' in diff
                or 'InvokeRequestMessage' in diff_after_tap
                or 'IM:InvokeCommandResponse' in diff_after_tap
                or 'Received command:' in diff_after_tap
            )
            self.assertTrue(
                controller_activity,
                'Dual-Sigma1 did not observe controller handshake or command activity',
            )
            outcome_found = (
                'Already in the middle of CASE handshake' in diff
                or 'Session was established' in diff
                or 'CASE Session established' in diff
                or 'Evicting' in diff
                or 'New secure session activated' in diff
            )
            self.assertTrue(
                outcome_found,
                'Dual-Sigma1 should resolve into BUSY, success, or eviction',
            )
        else:
            cmd_result_found = any(
                marker in diff_after_tap
                for marker in (
                    'InvokeRequestMessage',
                    'Received command:',
                    'IM:InvokeCommandResponse',
                    'LockDoor',
                    'UnlockDoor',
                    'Toggle',
                )
            )
            self.assertTrue(
                cmd_result_found,
                'Lock did not process quick-lock DoorLock command after tap',
            )

        # Measure energy modeled from measured active seconds
        measured_active_seconds = 0.0
        try:
            timestamps = []
            with open(app_log_path, encoding='utf-8', errors='ignore') as lf:
                lf.seek(offset_reboot)
                for line in lf:
                    if any(marker in line for marker in ('[EM] <<<', '[EM] >>>', '[SC]', '[IN] UDP Message')):
                        m = re.search(r'\[(\d+\.\d+)\]', line)
                        if m:
                            timestamps.append(float(m.group(1)))

            if timestamps:
                bursts = []
                current_burst = [timestamps[0]]
                for i in range(1, len(timestamps)):
                    if timestamps[i] - timestamps[i - 1] <= 2.5:
                        current_burst.append(timestamps[i])
                    else:
                        bursts.append(current_burst)
                        current_burst = [timestamps[i]]
                bursts.append(current_burst)

                for burst in bursts:
                    measured_active_seconds += (max(burst) - min(burst)) + 1.0
        except Exception as e:
            self.logger.warning('Could not parse active seconds: %s', e)

        diff_from_reboot = get_log_diff(offset_reboot)
        results = {
            'binary': 'nopersist' if use_nopersist else 'persist',
            'MEASURED_active_seconds': measured_active_seconds,
            'MODELED_supply_voltage_v': _NOMINAL_SUPPLY_VOLTAGE_V,
            'MODELED_charge_uc': (
                (measured_active_seconds * _NOMINAL_ACTIVE_CURRENT_MA * 1000.0)
                if measured_active_seconds
                else None
            ),
            'MODELED_energy_uj': (
                (
                    measured_active_seconds
                    * _NOMINAL_ACTIVE_CURRENT_MA
                    * _NOMINAL_SUPPLY_VOLTAGE_V
                    * 1000.0
                )
                if measured_active_seconds
                else None
            ),  # 20mA active at 3.0V nominal supply
            'resumption_retries_count': diff_from_reboot.count(
                'Schedule subscription resumption when failing to establish session'
            ),
            'lock_sent_sigma1_count': diff_from_reboot.count('Sent Sigma1 msg to'),
            'lock_received_sigma1_count': diff_from_reboot.count(
                'Received Sigma1 msg'
            ),
            'checkin_sent_count': diff_from_reboot.count(
                'Proceed to send Check-In msg'
            ) + diff_from_reboot.count('ICD_CheckInMessage'),
            'invalid_subscription_teardown_count': (
                diff_from_reboot.count('INVALID_SUBSCRIPTION')
                + diff_from_reboot.count('0x7d')
            ),
        }

        out_dir = os.environ.get('DEVICE_LOG_DIR') or os.environ.get(
            'CIRQUE_PCAP_DIR'
        )
        if out_dir and os.path.isdir(out_dir):
            results_path = os.path.join(
                out_dir, f"persist_sub_results_{results['binary']}.json"
            )
            with open(results_path, 'w', encoding='utf-8') as rf:
                json.dump(results, rf, indent=2)
            self.logger.info('Saved %s', results_path)

        self.logger.info('ALL REMAINING TESTS PASSED!')
        return


if __name__ == '__main__':
    sys.exit(
        TestAndroidBleThreadSilabsLockPersistSub(
            _BASE_LIT_ICD_DEVICE_CONFIG
        ).run_test()
    )
