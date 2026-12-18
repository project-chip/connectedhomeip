#!/usr/bin/env python3
"""
Copyright (c) 2026 Project CHIP Authors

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
import shlex
import sys

from helper.CHIPTestBase import CHIPVirtualHome
from helper.paths import (CHIP_ALL_CLUSTERS_APP_ESC, CHIP_REPO_STR, CONTROLLER_TEST_SCRIPTS_DIR_PATH,
                          MATTER_CONTROLLER_INSTALL_WHEELS, MATTER_DEVELOPMENT_PAA_ROOT_CERTS_ESC)

logger = logging.getLogger('CaseServerBusyDelayTest')
logger.setLevel(logging.INFO)

sh = logging.StreamHandler()
sh.setFormatter(
    logging.Formatter(
        '%(asctime)s [%(name)s] %(levelname)s %(message)s'))
logger.addHandler(sh)

CHIP_PORT = 5540
CIRQUE_URL = "http://localhost:5000"
TEST_DISCRIMINATOR = 3840
HOLD_SECONDS = 1.5
MAX_RECOVERY_SECONDS = 12.0
MIN_BUSY_STATUS_REPORTS = 2
BUSY_STATUS_LOG_LINE = "Already in the middle of CASE handshake, sending busy status report"
TEST_SCRIPT_ESC = shlex.quote(str(CONTROLLER_TEST_SCRIPTS_DIR_PATH / "case_busy_delay_test.py"))

_PHASE2_TRAFFIC_MARKERS = (
    "SecureChannel:StatusReport",
    "SecureChannel:CASE_Sigma1",
    "SecureChannel:CASE_Sigma2",
    "SecureChannel:CASE_Sigma2Resume",
    "CASE Session established",
    "IM:ReportData",
)

DEVICE_CONFIG = {
    'device0': {
        'type': 'MobileDevice',
        'base_image': '@default',
        'capability': ['Thread', 'TrafficControl', 'Mount'],
        'rcp_mode': True,
        'docker_network': 'Ipv6',
        'traffic_control': {'latencyMs': 25},
        "mount_pairs": [[CHIP_REPO_STR, CHIP_REPO_STR]],
    },
    'device1': {
        'type': 'CHIPEndDevice',
        'base_image': '@default',
        'capability': ['Thread', 'TrafficControl', 'Mount'],
        'rcp_mode': True,
        'docker_network': 'Ipv6',
        'traffic_control': {'latencyMs': 25},
        "mount_pairs": [[CHIP_REPO_STR, CHIP_REPO_STR]],
    }
}


def verify_server_case_busy_logs(server_log: str, thread_ip: str) -> None:
    """Verifies BUSY count >= 2, zero %eth0 Phase 2 CASE traffic, and Thread wpan0 delivery."""
    busy_count = server_log.count(BUSY_STATUS_LOG_LINE)
    if busy_count < MIN_BUSY_STATUS_REPORTS:
        raise AssertionError(
            f"Expected at least {MIN_BUSY_STATUS_REPORTS} BUSY status reports in server log, "
            f"found {busy_count}"
        )

    first_busy_idx = server_log.find(BUSY_STATUS_LOG_LINE)
    phase2_log = server_log[first_busy_idx:]
    thread_prefix = ":".join(thread_ip.split(":")[:4])

    eth0_violations = [
        line.strip()
        for line in phase2_log.splitlines()
        if "%eth0" in line and any(marker in line for marker in _PHASE2_TRAFFIC_MARKERS)
    ]
    if eth0_violations:
        raise AssertionError(
            f"Phase 2 CASE/IM traffic leaked onto %eth0 instead of Thread wpan0: {eth0_violations[0]}"
        )

    has_mesh_forwarder = "MeshForwarder-" in phase2_log
    has_thread_case_tx = any(
        (f"[UDP:[{thread_prefix}" in line or "[UDP:[fd" in line)
        and "%eth0" not in line
        and any(marker in line for marker in _PHASE2_TRAFFIC_MARKERS)
        for line in phase2_log.splitlines()
    )
    if not has_mesh_forwarder or not has_thread_case_tx:
        raise AssertionError(
            f"Missing Thread wpan0 CASE evidence in Phase 2 server log "
            f"(has_mesh_forwarder={has_mesh_forwarder}, has_thread_case_tx={has_thread_case_tx})"
        )


class TestCaseServerBusyDelay(CHIPVirtualHome):
    def __init__(self, device_config):
        super().__init__(CIRQUE_URL, device_config)
        self.logger = logger

    def setup(self):
        self.initialize_home()
        self.connect_to_thread_network()

    def test_routine(self):
        self.run_case_server_busy_delay_test()

    def run_case_server_busy_delay_test(self):
        server_ids = [device['id'] for device in self.non_ap_devices
                      if device['type'] == 'CHIPEndDevice']
        req_ids = [device['id'] for device in self.non_ap_devices
                   if device['type'] == 'MobileDevice']

        server_device_id = server_ids[0]
        req_device_id = req_ids[0]

        server_thread_ip = self.get_device_thread_ip(server_device_id)
        self.assertTrue(
            bool(server_thread_ip),
            f"Failed to resolve Virtual Thread Mesh-Local EID on {server_device_id}")

        self.execute_device_cmd(
            server_device_id,
            'CHIPCirqueDaemon.py -- run gdb -batch -return-child-result -q -ex "set pagination off" -ex run '
            f'-ex "thread apply all bt" --args {CHIP_ALL_CLUSTERS_APP_ESC} --discriminator {TEST_DISCRIMINATOR}')

        self.execute_device_cmd(req_device_id, MATTER_CONTROLLER_INSTALL_WHEELS)

        command = (
            f'gdb -batch -return-child-result -q -ex run -ex "thread apply all bt" --args python3 {TEST_SCRIPT_ESC} '
            f'-t 180 -a {shlex.quote(server_thread_ip)} --port {CHIP_PORT} '
            f'--discriminator {TEST_DISCRIMINATOR} '
            f'--paa-trust-store-path {MATTER_DEVELOPMENT_PAA_ROOT_CERTS_ESC} '
            f'--hold-seconds {HOLD_SECONDS} '
            f'--max-recovery-seconds {MAX_RECOVERY_SECONDS}')
        ret = self.execute_device_cmd(req_device_id, command)

        self.assertEqual(ret['return_code'], '0',
                         "Test failed: non-zero return code")

        self.logger.info("checking device log for %s", self.get_device_pretty_id(server_device_id))
        server_log = self.get_device_log(server_device_id).decode('utf-8', errors='replace')
        verify_server_case_busy_logs(server_log, server_thread_ip)


if __name__ == "__main__":
    sys.exit(TestCaseServerBusyDelay(DEVICE_CONFIG).run_test())
