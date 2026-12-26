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

import atexit
import base64
import contextlib
import copy
import errno
import fcntl
import glob
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time

from AndroidBleThreadMobileDeviceTest import DEVICE_CONFIG as _BASE_DEVICE_CONFIG
from AndroidBleThreadMobileDeviceTest import TEST_DISCRIMINATOR, TestAndroidBleThreadMobileDevice
from cirque.pcap.oracles import iter_pcap_records, thread_decrypted_udp_frames
from cirque.protocols.matter.icd import matter_icd_checkin_packets, thread_icd_checkin_frames
from cirque.protocols.matter.session import write_matter_session_key_file
from cirque.virtual_wifi.lease import wait_for_device_wlan0_ipv4
from helper import parent_restart as pr
from helper.CHIPTestBase import REQUEST_TIMEOUT_SEC
from helper.paths import ARM_SYSROOT_ESC, CHIP_SILABS_LIT_ICD_APP_ESC, PTY_BRIDGE_LINUX_PATH, QEMU_ARM_ESC

SESSION_KEYLOG_DEVICE_PATH = '/tmp/matter_session_keys.log'
SESSION_KEYLOG_ENV = f'CHIP_SESSION_KEYLOG_FILE={SESSION_KEYLOG_DEVICE_PATH}'

# SIMULATION-DISCLOSURE: Executes the ARM32 Silicon Labs LIT ICD example app
# (out/arm-silabs-thread/chip-silabs-lit-icd-app, built from
# examples/lit-icd-app/silabs with chip_enable_ble=true,
# chip_enable_thread=true, chip_enable_icd_server=true) under qemu-arm over
# userspace Virtual Bluetooth (pty_bridge_linux + VirtualBluetoothServer) and
# OpenThread 802.15.4 simulation radio, commissioned over BLE + Thread via
# ThreadBorderRouter and Virtual Wi-Fi AP by Android CHIPTool
# (cirque-android-runner).

DEVICE_CONFIG = copy.deepcopy(_BASE_DEVICE_CONFIG)
DEVICE_CONFIG.pop('device2', None)

# One row of `ot-ctl child table`:
# | ID | RLOC16 | Timeout | Age | LQ In | C_VN |R|D|N| Ver |CSL|...
_CHILD_TABLE_ROW_RE = re.compile(
    r'^\|\s*\d+\s*\|\s*(0x[0-9a-fA-F]{4})\s*\|(?:[^|]*\|){4}([01])\|',
    re.MULTILINE,
)

# Max time from the Check-In leaving the SED on 802.15.4 to the border router
# forwarding it onto the Wi-Fi medium.
_MAX_BR_FORWARD_DELAY_S = 1.0

# Tag filter used during 2-second logcat polling so each poll reads only the
# Matter/CHIPTool lines instead of dumping the full ~3.5 MB Android framework
# boot logcat into the test stdout log on every iteration. Preserves logcat's
# exit status (while tolerating grep's exit-1 on zero matching lines) without
# using '?' so _build_request_url does not split the command into a query.
_ANDROID_POLL_LOGCAT_CMD = (
    "adb shell 'exec 4>&1; rc=$({ { logcat -d -v epoch && echo 0 >&3"
    ' || echo 1 >&3; } | { grep -E'
    ' "NsdManagerServiceResolver|DeviceProvisioningFragment|'
    'ChipDeviceController|ChipClient|ICDListener|Commissioning|'
    'OnReadCommissioningInfo|onICDRegistrationComplete|onCheckInComplete|'
    'Check In Message|SecureChannel:ICD_CheckInMessage|NsdService|'
    'MdnsServiceTypeClient|AndroidRuntime" >&4 || true; }; } 3>&1);'
    ' [ "$rc" = 0 ]\''
)

_CHIPTOOL_OPERATIONAL_PUBLISH_RE = re.compile(
    r'publish\s+serviceName=([0-9A-F]{16}-000000000001B669)\s+'
    r'type=_matter\._tcp\S*[^\r\n]*\bport=(\d+)'
)


def _sleepy_child_rloc16s(child_table: str) -> set:
    """Returns RLOC16s of child-table rows with RxOnWhenIdle (R) == 0."""
    return {
        int(rloc16, 16)
        for rloc16, rx_on_when_idle in _CHILD_TABLE_ROW_RE.findall(child_table)
        if rx_on_when_idle == '0'
    }


def _invert_key_hex(key_hex: str) -> str:
    return ''.join(f'{0xFF - b:02x}' for b in bytes.fromhex(key_hex))


def _find_thread_pcap(pcap_dir: str) -> str:
    """Returns the Thread 802.15.4 capture path in pcap_dir."""
    candidates = sorted(
        glob.glob(os.path.join(glob.escape(pcap_dir), 'thread_*.pcap'))
    )
    for path in candidates:
        try:
            if os.path.getsize(path) > 24:
                return path
        except OSError:
            continue
    return candidates[0] if candidates else os.path.join(pcap_dir, 'thread_0.pcap')


def _resolve_tbr_port_offset(pcap_dir: str | None = None) -> str:
    """Selects PORT_OFFSET for the TBR's own ot-rcp process."""
    preferred_offset = None
    if pcap_dir:
        thread_pcap = _find_thread_pcap(pcap_dir)
        m = re.search(r'thread_(\d+)\.pcap$', os.path.basename(thread_pcap))
        if m and os.path.exists(thread_pcap):
            preferred_offset = str(int(m.group(1)) * 34)

    candidates = []
    try:
        pids = subprocess.check_output(['pgrep', 'ot-rcp']).decode().split()
    except (subprocess.SubprocessError, OSError):
        return preferred_offset or '0'

    for pid in pids:
        try:
            with open(f'/proc/{pid}/environ', 'rb') as env_f:
                env = env_f.read().decode('utf-8', errors='ignore')
            offset = None
            for item in env.split('\0'):
                if item.startswith('PORT_OFFSET='):
                    offset = item.split('=', 1)[1]
                    break
            if offset is None:
                continue
            with open(f'/proc/{pid}/cmdline', 'rb') as cmd_f:
                cmdline = [
                    arg for arg in cmd_f.read().decode('utf-8', errors='ignore').split('\0') if arg
                ]
            is_node1 = len(cmdline) >= 2 and cmdline[1] == '1'
            start_ticks = 0
            try:
                with open(f'/proc/{pid}/stat', encoding='utf-8') as stat_f:
                    stat_tail = stat_f.read().rsplit(')', 1)[-1].split()
                    if len(stat_tail) >= 20:
                        start_ticks = int(stat_tail[19])
            except (OSError, ValueError):
                start_ticks = 0
            candidates.append((offset, is_node1, start_ticks))
        except (OSError, ValueError):
            continue

    if preferred_offset is not None:
        for offset, is_node1, _ in candidates:
            if offset == preferred_offset and is_node1:
                return offset
        for offset, _, _ in candidates:
            if offset == preferred_offset:
                return offset

    node1_candidates = [c for c in candidates if c[1]]
    pool = node1_candidates or candidates
    if pool:
        pool.sort(key=lambda c: c[2])
        return pool[-1][0]
    return preferred_offset or '0'


def _device_tx_checkin_counters(device_log: str) -> set:
    """Returns message counters of ICD Check-Ins the device log shows as sent."""
    return {
        int(c)
        for c in re.findall(
            r'<<< \[E:\d+i S:0 M:(\d+)\] .* Type 0000:50'
            r' \(SecureChannel:ICD_CheckInMessage\)',
            device_log,
        )
    }


def _is_chiptool_srp_registered(
    srp_service_output: str, svc_name: str, svc_port: str
) -> bool:
    """Returns True if svc_name is active in ot-ctl srp server service output."""
    blocks, cur_block = [], []
    for raw_line in srp_service_output.splitlines():
        line_r = raw_line.rstrip()
        if not line_r or line_r == 'Done':
            continue
        if not line_r.startswith(' ') and not line_r.startswith('\t'):
            if cur_block:
                blocks.append('\n'.join(cur_block))
            cur_block = [line_r]
        else:
            cur_block.append(line_r)
    if cur_block:
        blocks.append('\n'.join(cur_block))

    target_prefix = f'{svc_name}._matter._tcp'
    for block in blocks:
        lines = [line.strip() for line in block.splitlines() if line.strip()]
        if not lines or not lines[0].startswith(target_prefix):
            continue
        if 'deleted: false' not in lines:
            continue
        if f'port: {svc_port}' not in lines:
            continue
        if not any(line.startswith('host: android-chiptool') for line in lines):
            continue
        if not any(line.startswith('addresses:') and 'fd11:22:' in line for line in lines):
            continue
        return True
    return False


SRP_BRIDGER_SCRIPT = """import fcntl, subprocess, time, os, re

os.makedirs('/etc/avahi/services', exist_ok=True)
known = {}
owned_paths = {}

def _svc_path(inst):
    short_inst = inst[-12:] if len(inst) > 12 else inst
    return f'/etc/avahi/services/srp_{short_inst}.service'

def _parse_block(b):
    lines = [l.strip() for l in b.strip().split('\\n') if l.strip()]
    if not lines or 'deleted: true' in b:
        return None
    inst = lines[0].split('.')[0].strip()
    if not inst or '-' not in inst or inst.endswith('-000000000001B669'):
        return None
    port, host, ips = '5540', '', []
    for l in lines[1:]:
        if l.startswith('port:'):
            port = l.split(':', 1)[1].strip()
        elif l.startswith('host:'):
            host = l.split(':', 1)[1].strip().split('.')[0]
        elif l.startswith('addresses:'):
            m = re.search(r'\\[(.*?)\\]', l)
            if m and m.group(1).strip():
                raw_ips = m.group(1).split(',')
                ips = [x.strip() for x in raw_ips if x.strip()]
    if host == 'android-chiptool' or not (inst and host and ips):
        return None
    return inst, (host, port, tuple(ips))

def _write_service(inst, host, port, ips):
    non_ula = [ip for ip in ips if not ip.startswith('fdde:ad00:beef')]
    chosen_ip = non_ula[0] if non_ula else ips[0]
    with open('/etc/avahi/hosts', 'a+') as hf:
        hf.seek(0)
        if chosen_ip not in hf.read():
            hf.write(f'\\n{chosen_ip} {host}.local\\n')
    fid = inst.split('-')[0] if '-' in inst else ''
    sub = f'    <subtype>_I{fid}._sub._matter._tcp</subtype>\\n' if fid else ''
    xml = f'''<?xml version="1.0" standalone='no'?>
<!DOCTYPE service-group SYSTEM "avahi-service.dtd">
<service-group>
  <name replace-wildcards="no">{inst}</name>
  <service protocol="ipv6">
    <type>_matter._tcp</type>
{sub}    <host-name>{host}.local</host-name>
    <port>{port}</port>
    <txt-record>SII=500</txt-record>
    <txt-record>SAI=300</txt-record>
    <txt-record>SAT=4000</txt-record>
    <txt-record>T=1</txt-record>
    <txt-record>ICD=1</txt-record>
  </service>
</service-group>
'''
    svc_path = _svc_path(inst)
    with open(svc_path, 'w') as sf:
        sf.write(xml)
    owned_paths[inst] = svc_path

def sync():
    cmd = ['ot-ctl', 'srp', 'server', 'service']
    with open('/tmp/ot_ctl.lock', 'w') as lf:
        fcntl.flock(lf, fcntl.LOCK_EX)
        try:
            out = subprocess.check_output(
                cmd, text=True, stderr=subprocess.DEVNULL
            )
        finally:
            fcntl.flock(lf, fcntl.LOCK_UN)
    blocks, cur_block = [], []
    for raw_line in out.splitlines():
        line_r = raw_line.rstrip()
        if not line_r or line_r == 'Done':
            continue
        if not line_r.startswith(' ') and not line_r.startswith('\\t'):
            if cur_block:
                blocks.append('\\n'.join(cur_block))
            cur_block = [line_r]
        else:
            cur_block.append(line_r)
    if cur_block:
        blocks.append('\\n'.join(cur_block))
    current = {}
    for b in blocks:
        parsed = _parse_block(b)
        if parsed:
            current[parsed[0]] = parsed[1]
    if current != known:
        for removed_inst in list(known.keys()):
            if removed_inst not in current:
                svc_path = owned_paths.pop(removed_inst, None)
                if svc_path and os.path.exists(svc_path):
                    os.unlink(svc_path)
        for inst, (host, port, ips) in current.items():
            if known.get(inst) != (host, port, ips):
                _write_service(inst, host, port, ips)
        hup_cmd = ['pkill', '-HUP', 'avahi-daemon']
        subprocess.run(hup_cmd, stderr=subprocess.DEVNULL)
        known.clear()
        known.update(current)

while True:
    try:
        sync()
    except (subprocess.SubprocessError, OSError) as exc:
        print('srp_bridger sync warning:', exc, flush=True)
    time.sleep(1)
"""


class TestAndroidBleThreadSilabsLitIcdDevice(TestAndroidBleThreadMobileDevice):

    def __init__(self, device_config=None):
        if device_config is None:
            device_config = copy.deepcopy(DEVICE_CONFIG)
        else:
            device_config = copy.deepcopy(device_config)
            device_config.pop('device2', None)
        super().__init__(device_config)
        self.app_proc = None
        self.pty_proc = None
        self.app_log_path = None
        self._run_tmpdir = None
        self._backed_up_ini_files = {}
        self._restored_ini_paths = set()
        self._isolated_host_paths = ()
        self._in_flight_ini_path = None
        self._in_flight_ini_id = None
        self._ini_lock_fp = None
        self._ini_lock_stack = None
        self._ini_atexit_handler = None
        self._ini_isolated = False
        self._session_keylog_owned = False

    def _restart_chiptool_and_register_srp(self, req_device_id: str, tbr_id: str):
        self.execute_device_cmd(req_device_id, 'adb logcat -c')
        self.execute_device_cmd(
            req_device_id, 'adb shell am force-stop com.google.chip.chiptool'
        )
        time.sleep(2.0)
        self.execute_device_cmd(
            req_device_id,
            'adb shell am start -n com.google.chip.chiptool/.CHIPToolActivity',
        )

        start_time = time.time()
        svc_name, svc_port = None, None
        while time.time() - start_time < 15.0:
            out = self._poll_android_logcat(req_device_id)
            pub_matches = _CHIPTOOL_OPERATIONAL_PUBLISH_RE.findall(out)
            if pub_matches:
                svc_name, port_str = pub_matches[-1]
                svc_port = port_str
                break
            time.sleep(1.0)

        self.assertTrue(
            bool(svc_name and svc_port),
            'Failed to find CHIPTool SRP operational publication in logcat after restart',
        )
        self.logger.info(
            'Found restarted CHIPTool SRP service: %s on port %s', svc_name, svc_port
        )
        registered = self._register_chiptool_srp_service(
            tbr_id, svc_name, str(svc_port)
        )
        self.assertTrue(
            registered,
            f'Failed to register restarted CHIPTool SRP service {svc_name} (port={svc_port})',
        )

    def _get_end_device_binary_esc(self) -> str:
        return CHIP_SILABS_LIT_ICD_APP_ESC

    def _extra_app_env(self) -> str:
        """Returns extra `NAME=value ` settings for the end-device environment."""
        return ''

    def _end_device_thread_node_id(self) -> int:
        """Returns the simulation node id of the host-side end device.

        Cirque numbers the Thread-capable devices of one petition 1..N in config
        order; the end device runs on the host, outside that list, and takes the
        next id.
        """
        thread_devices = [
            d
            for d in self.device_config.values()
            if isinstance(d, dict) and 'Thread' in (d.get('capability') or [])
        ]
        return len(thread_devices) + 1

    def _build_end_device_cmd(self, port_offset: str, node_id: int) -> str:
        kvs_arg = ''
        if self._run_tmpdir:
            kvs_path = shlex.quote(os.path.join(self._run_tmpdir, 'chip_kvs'))
            kvs_arg = f'--KVS {kvs_path} '
        return (
            'ulimit -c 0; '
            f'exec env {SESSION_KEYLOG_ENV} '
            f'{self._extra_app_env()}'
            'SILABS_BT_PTY_PATH=/tmp/ttySilabsBT0 '
            f'PORT_OFFSET={port_offset} {QEMU_ARM_ESC} '
            f'-L {ARM_SYSROOT_ESC} {self._get_end_device_binary_esc()} '
            f'{kvs_arg}'
            f'--thread-arg=--log-file=/tmp/chip_ot_node{node_id}.log '
            f'--thread-arg={node_id} --ble-controller 0 --discriminator '
            f'{TEST_DISCRIMINATOR}'
        )

    def _run_post_checkin_phase(self, ctx: dict) -> None:
        """Runs after the Check-In oracles pass, while the end device is alive.

        Args:
          ctx: tbr_id, req_device_id, app_log_path, thread_pcap, wifi_pcap,
            network_key, sed_rloc16s and chiptool_srp (the CHIPTool operational
            (service name, port) registered in the TBR SRP server) of the
            commissioned run.
        """
        del ctx  # The base test has no extra phase.

    def _save_host_session_keylog(self):
        """Writes host-side CHIP_SESSION_KEYLOG_FILE to matter_session_keys.txt."""
        if not (self._ini_isolated and self._session_keylog_owned):
            return None
        out_dir = os.environ.get('CIRQUE_PCAP_DIR') or os.environ.get(
            'DEVICE_LOG_DIR'
        )
        if not out_dir or not os.path.isfile(SESSION_KEYLOG_DEVICE_PATH):
            return None
        try:
            with open(
                SESSION_KEYLOG_DEVICE_PATH, encoding='utf-8', errors='replace'
            ) as f:
                text = f.read()
            if not text.strip():
                return None
            path = write_matter_session_key_file(out_dir, text)
            self.logger.info('Saved TEST-ONLY Matter session keys to %s', path)
            return path
        except (OSError, ValueError) as exc:
            self.logger.debug('Host Matter session keys not saved: %s', exc)
            return None

    def save_device_logs(self, timeout=REQUEST_TIMEOUT_SEC, deadline=None):
        super().save_device_logs(timeout=timeout, deadline=deadline)
        if deadline is None or time.monotonic() < deadline:
            self._save_host_session_keylog()

    def _poll_android_logcat(
        self,
        req_device_id: str,
        timeout: float | None = None,
        require_ok: bool = False,
    ) -> str:
        if timeout is not None:
            res = self.execute_device_cmd(
                req_device_id, _ANDROID_POLL_LOGCAT_CMD, timeout=timeout
            )
        else:
            res = self.execute_device_cmd(req_device_id, _ANDROID_POLL_LOGCAT_CMD)
        if require_ok and isinstance(res, dict) and 'return_code' in res:
            self.assertEqual(
                int(res['return_code']),
                0,
                f'Failed to read Android logcat (rc={res["return_code"]}):'
                f' {res.get("output", "")!r}',
            )
        return res.get('output', '') if isinstance(res, dict) else str(res)

    def _terminate_process_group(self, proc, label: str) -> None:
        if proc is None:
            return
        try:
            os.killpg(proc.pid, signal.SIGTERM)
            proc.wait(timeout=3)
        except (subprocess.SubprocessError, OSError):
            try:
                os.killpg(proc.pid, signal.SIGKILL)
                proc.wait(timeout=3)
            except (subprocess.SubprocessError, OSError) as exc:
                self.logger.debug('%s killpg ignored: %s', label, exc)

    def _cleanup_host_processes(self):
        self._terminate_process_group(self.app_proc, 'app_proc')
        self.app_proc = None
        self._terminate_process_group(self.pty_proc, 'pty_proc')
        self.pty_proc = None

    _HOST_INI_PATHS = (
        '/tmp/chip_factory.ini',
        '/tmp/chip_config.ini',
        '/tmp/chip_counters.ini',
    )
    _OT_SIM_SETTINGS_DIR = '/tmp/openthread-simulation'

    def _ot_sim_flash_path(self, port_offset: str, node_id: int) -> str:
        """Returns the OpenThread simulation flash file path for this run."""
        if not re.fullmatch(r'[0-9]+', port_offset):
            raise ValueError(f'Invalid OpenThread PORT_OFFSET: {port_offset!r}')
        return os.path.join(
            self._OT_SIM_SETTINGS_DIR, f'{port_offset}_{node_id}.flash'
        )

    def _release_host_ini_lock(self) -> None:
        """Unregisters the atexit cleanup handler and releases the INI lock."""
        if self._ini_atexit_handler is not None:
            atexit.unregister(self._ini_atexit_handler)
            self._ini_atexit_handler = None
        if self._ini_lock_fp is not None:
            with contextlib.suppress(OSError):
                fcntl.flock(self._ini_lock_fp.fileno(), fcntl.LOCK_UN)
            if self._ini_lock_stack is None:
                with contextlib.suppress(OSError):
                    self._ini_lock_fp.close()
            self._ini_lock_fp = None
        if self._ini_lock_stack is not None:
            with contextlib.suppress(OSError):
                self._ini_lock_stack.close()
            self._ini_lock_stack = None

    def _isolate_host_ini_files(
        self, run_tmpdir: str, extra_paths: tuple[str, ...] = ()
    ) -> None:
        """Moves any pre-existing Linux Matter INI files aside for the run."""
        target_paths = tuple(dict.fromkeys((*self._HOST_INI_PATHS, *extra_paths)))
        seen_basenames: set[str] = set()
        for path in target_paths:
            basename = os.path.basename(path)
            if not basename or basename in seen_basenames:
                raise ValueError(
                    f'Invalid or duplicate isolated host path basename: {path!r}'
                )
            seen_basenames.add(basename)

        lock_dir = os.path.dirname(self._HOST_INI_PATHS[0]) or '/tmp'
        lock_path = os.path.join(lock_dir, '.chip_host_ini.lock')
        with contextlib.ExitStack() as lock_stack:
            lock_fp = lock_stack.enter_context(
                open(lock_path, 'a+', encoding='utf-8')
            )
            try:
                fcntl.flock(lock_fp.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            except OSError as exc:
                if exc.errno in (errno.EAGAIN, errno.EACCES):
                    raise RuntimeError(
                        f'Another Cirque test holds host INI lock {lock_path}'
                    ) from exc
                raise
            self._ini_lock_stack = lock_stack.pop_all()
            self._ini_lock_fp = lock_fp

        self._backed_up_ini_files = {}
        self._isolated_host_paths = target_paths
        self._restored_ini_paths = set(target_paths)
        self._in_flight_ini_path = None
        self._in_flight_ini_id = None
        self._ini_isolated = True

        def _atexit_restore() -> None:
            with contextlib.suppress(Exception):
                self._restore_host_ini_files()

        self._ini_atexit_handler = _atexit_restore
        atexit.register(_atexit_restore)

        euid = os.geteuid()
        try:
            for ini_path in target_paths:
                try:
                    st = os.lstat(ini_path)
                except FileNotFoundError:
                    self._restored_ini_paths.discard(ini_path)
                    continue
                if st.st_uid != euid:
                    raise PermissionError(
                        f'Refusing to isolate host INI {ini_path} owned by'
                        f' uid {st.st_uid} (euid={euid})'
                    )
                backup_path = os.path.join(
                    run_tmpdir, f'backup_{os.path.basename(ini_path)}'
                )
                self._in_flight_ini_id = (st.st_dev, st.st_ino)
                self._in_flight_ini_path = ini_path
                self._backed_up_ini_files[ini_path] = backup_path
                self._restored_ini_paths.discard(ini_path)
                shutil.move(ini_path, backup_path)
                self._in_flight_ini_path = None
                self._in_flight_ini_id = None
        except BaseException:
            self._restore_host_ini_files()
            raise

    def _handle_in_flight_ini_restore(
        self, ini_path: str, backup_path: str | None
    ) -> tuple[bool, bool]:
        """Reconciles an INI path whose backup move was interrupted in flight.

        Returns (handled, restored). When handled is False, the caller falls
        through to normal backup restoration.
        """
        try:
            ini_st = os.lstat(ini_path)
        except FileNotFoundError:
            self._in_flight_ini_path = None
            self._in_flight_ini_id = None
            return (False, True)
        except OSError as exc:
            self.logger.warning(
                'Failed to stat in-flight host INI %s (preserving backup %s): %s',
                ini_path,
                backup_path,
                exc,
            )
            return (True, False)

        if backup_path:
            try:
                backup_st = os.lstat(backup_path)
            except FileNotFoundError:
                backup_st = None
            except OSError as exc:
                self.logger.warning(
                    'Failed to stat in-flight backup %s (preserving backup): %s',
                    backup_path,
                    exc,
                )
                return (True, False)

            if backup_st is not None:
                orig_id = self._in_flight_ini_id
                ini_id = (ini_st.st_dev, ini_st.st_ino)
                backup_id = (backup_st.st_dev, backup_st.st_ino)
                if orig_id is None or backup_id == orig_id or ini_id != orig_id:
                    self.logger.warning(
                        'Refusing to unlink backup %s because %s identity'
                        ' changed during in-flight move; preserving backup',
                        backup_path,
                        ini_path,
                    )
                    return (True, False)
                try:
                    os.unlink(backup_path)
                except FileNotFoundError:
                    pass
                except OSError as exc:
                    self.logger.warning(
                        'Failed to remove partial backup %s: %s',
                        backup_path,
                        exc,
                    )

        self._restored_ini_paths.add(ini_path)
        self._backed_up_ini_files.pop(ini_path, None)
        self._in_flight_ini_path = None
        self._in_flight_ini_id = None
        return (True, True)

    def _restore_host_ini_files(self) -> bool:
        """Removes test-created INI files and restores any backed-up originals.

        Returns True if every backed-up INI file was restored (or none existed),
        False if any restore failed and its backup remains preserved on disk.
        """
        if not self._ini_isolated:
            return True
        all_restored = True
        for ini_path in self._isolated_host_paths:
            if ini_path in self._restored_ini_paths:
                self._backed_up_ini_files.pop(ini_path, None)
                if self._in_flight_ini_path == ini_path:
                    self._in_flight_ini_path = None
                    self._in_flight_ini_id = None
                continue
            backup_path = self._backed_up_ini_files.get(ini_path)
            if ini_path == self._in_flight_ini_path:
                handled, restored = self._handle_in_flight_ini_restore(
                    ini_path, backup_path
                )
                if not restored:
                    all_restored = False
                if handled:
                    continue
            if backup_path and not os.path.lexists(backup_path):
                # Reconcile bookkeeping if a prior pass or interrupted move
                # already moved the backup back to ini_path (or never created
                # backup_path), without deleting ini_path.
                self._restored_ini_paths.add(ini_path)
                self._backed_up_ini_files.pop(ini_path, None)
                continue
            if os.path.lexists(ini_path):
                try:
                    os.remove(ini_path)
                except OSError as exc:
                    all_restored = False
                    self.logger.warning(
                        'Failed to remove test-created %s: %s', ini_path, exc
                    )
                    continue
            if not backup_path:
                self._restored_ini_paths.add(ini_path)
                continue
            try:
                shutil.move(backup_path, ini_path)
            except OSError as exc:
                all_restored = False
                self.logger.warning(
                    'Failed to restore %s from %s (preserving backup): %s',
                    ini_path,
                    backup_path,
                    exc,
                )
            else:
                self._restored_ini_paths.add(ini_path)
                self._backed_up_ini_files.pop(ini_path, None)
        if all_restored:
            self._ini_isolated = False
            self._isolated_host_paths = ()
            self._release_host_ini_lock()
        return all_restored

    def _cleanup_run_tmpdir(self) -> None:
        if not (self._run_tmpdir and os.path.isdir(self._run_tmpdir)):
            return
        if not self._backed_up_ini_files:
            shutil.rmtree(self._run_tmpdir, ignore_errors=True)
            self._run_tmpdir = None
        else:
            self.logger.warning(
                'Preserving %s because host INI backups were not fully'
                ' restored: %s',
                self._run_tmpdir,
                self._backed_up_ini_files,
            )

    def _exec_tbr_ot_ctl(
        self, tbr_id: str, shell_body: str, timeout: float | None = None
    ) -> str:
        """Executes ot-ctl commands on TBR under /tmp/ot_ctl.lock."""
        escaped = shell_body.replace('"', '\\"')
        cmd = (
            'sh -c "if command -v flock >/dev/null 2>&1; then'
            f' flock -w 5 /tmp/ot_ctl.lock sh -c \\"{escaped}\\";'
            f' else {shell_body}; fi"'
        )
        if timeout is not None:
            res = self.execute_device_cmd(tbr_id, cmd, timeout=timeout)
        else:
            res = self.execute_device_cmd(tbr_id, cmd)
        return res.get('output', '') if isinstance(res, dict) else str(res)

    def _pin_android_neighbor_on_tbr(self, req_device_id: str, tbr_id: str):
        """Pins a permanent TBR neighbor entry for Android's fd11:22::3.

        The neighbor entry for fd11:22::3 expires between commissioning and the
        first Check-In, so the TBR must resolve it again when that Check-In
        arrives. The Android emulator runs a connected Wi-Fi scan about every 20s
        that keeps its station off-channel for about 3s; if the TBR's three
        Neighbor Solicitations fall in that window, the kernel drops the queued
        Check-In and Oracle 2c fails. Pinning the entry, like the static
        fd11:22::3 address itself, removes that race without relaxing the
        oracle or its forward-delay bound.
        """
        res = self.execute_device_cmd(
            req_device_id, 'adb shell cat /sys/class/net/wlan0/address'
        )
        out = res.get('output', '') if isinstance(res, dict) else str(res)
        mac = re.search(r'\b([0-9a-f]{2}(?::[0-9a-f]{2}){5})\b', out.lower())
        self.assertTrue(
            mac is not None, f'Could not read Android wlan0 MAC address: {out!r}'
        )
        res = self.execute_device_cmd(
            tbr_id,
            f'sh -c "ip -6 neigh replace fd11:22::3 lladdr {mac.group(1)}'
            ' dev wlan0 nud permanent; ip -6 neigh show fd11:22::3 dev wlan0"',
        )
        out = res.get('output', '') if isinstance(res, dict) else str(res)
        self.assertTrue(
            mac.group(1) in out.lower() and 'PERMANENT' in out,
            f'TBR neighbor entry for fd11:22::3 is not permanent: {out!r}',
        )
        self.logger.info(
            'Pinned TBR neighbor fd11:22::3 -> %s on wlan0', mac.group(1)
        )

    def _register_chiptool_srp_service(
        self,
        tbr_id: str,
        svc_name: str,
        svc_port: str,
        max_attempts: int = 5,
        deadline: float | None = None,
    ) -> bool:
        """Registers Android CHIPTool node in TBR SRP server and verifies it."""
        reg_body = (
            'ot-ctl srp client stop >/dev/null 2>&1 || true; '
            'ot-ctl srp client host clear >/dev/null 2>&1 || true; '
            'ot-ctl srp client host name android-chiptool; '
            'ot-ctl srp client host address fd11:22::3; '
            f'ot-ctl srp client service add {svc_name} _matter._tcp {svc_port}; '
            'ot-ctl srp client autostart enable'
        )
        for attempt in range(1, max_attempts + 1):
            if deadline is not None and time.monotonic() >= deadline:
                return False
            req_timeout = (
                max(1.0, min(30.0, deadline - time.monotonic()))
                if deadline is not None
                else None
            )
            mdns_shield_active = attempt >= 3
            if mdns_shield_active:
                self.execute_device_cmd(
                    tbr_id,
                    'sh -c "iptables -I INPUT -i wlan0 -p udp --dport 5353 -j DROP'
                    ' 2>/dev/null || true;'
                    ' ip6tables -I INPUT -i wlan0 -p udp --dport 5353 -j DROP'
                    ' 2>/dev/null || true"',
                )
            try:
                self.logger.info(
                    'Registering Android CHIPTool operational node %s (port=%s,'
                    ' ip=fd11:22::3) in TBR SRP server (attempt %d/%d)',
                    svc_name,
                    svc_port,
                    attempt,
                    max_attempts,
                )
                reg_out = self._exec_tbr_ot_ctl(tbr_id, reg_body, timeout=req_timeout)
                if 'Connection reset by peer' in reg_out or 'Error' in reg_out:
                    self.logger.warning(
                        'TBR ot-ctl SRP client command encountered transient error on'
                        ' attempt %d/%d: %s',
                        attempt,
                        max_attempts,
                        reg_out.strip(),
                    )
                    if deadline is not None:
                        rem = deadline - time.monotonic()
                        if rem <= 0:
                            return False
                        time.sleep(min(0.5, rem))
                    else:
                        time.sleep(0.5)
                    continue

                for _ in range(3):
                    if deadline is not None:
                        rem = deadline - time.monotonic()
                        if rem <= 0:
                            return False
                        time.sleep(min(0.5, rem))
                        poll_timeout = max(1.0, min(30.0, deadline - time.monotonic()))
                    else:
                        time.sleep(0.5)
                        poll_timeout = None
                    srv_out = self._exec_tbr_ot_ctl(
                        tbr_id, 'ot-ctl srp server service', timeout=poll_timeout
                    )
                    if _is_chiptool_srp_registered(srv_out, svc_name, svc_port):
                        self.logger.info(
                            'Verified Android CHIPTool operational node %s (port=%s)'
                            ' in TBR SRP server',
                            svc_name,
                            svc_port,
                        )
                        return True
            finally:
                if mdns_shield_active:
                    self.execute_device_cmd(
                        tbr_id,
                        'sh -c "iptables -D INPUT -i wlan0 -p udp --dport 5353 -j DROP'
                        ' 2>/dev/null || true;'
                        ' ip6tables -D INPUT -i wlan0 -p udp --dport 5353 -j DROP'
                        ' 2>/dev/null || true"',
                    )
            self.logger.warning(
                'Android CHIPTool operational node %s not yet visible in TBR SRP'
                ' server after attempt %d/%d',
                svc_name,
                attempt,
                max_attempts,
            )
        return False

    def _get_thread_radio_context(self, tbr_id: str):
        """Returns (network_key_hex, child_table, sleepy_child_rloc16s) from TBR."""
        key_out = ''
        key_match = None
        for _ in range(3):
            key_out = self._exec_tbr_ot_ctl(tbr_id, 'ot-ctl networkkey')
            key_match = re.search(r'\b([0-9a-fA-F]{32})\b', key_out)
            if key_match is not None:
                break
            time.sleep(0.5)
        self.assertTrue(
            key_match is not None,
            f'Could not read Thread network key from TBR {tbr_id}: {key_out!r}',
        )
        child_table = ''
        for _ in range(3):
            child_table = self._exec_tbr_ot_ctl(tbr_id, 'ot-ctl child table')
            if (
                'RLOC16' in child_table
                and 'Connection reset by peer' not in child_table
            ):
                break
            time.sleep(0.5)
        return (
            key_match.group(1).lower(),
            child_table,
            _sleepy_child_rloc16s(child_table),
        )

    def _install_enhanced_srp_bridger(self, tbr_id: str):
        b64_script = base64.b64encode(SRP_BRIDGER_SCRIPT.encode('utf-8')).decode(
            'ascii'
        )
        self.execute_device_cmd(
            tbr_id,
            'sh -c "pkill -9 -f \'[s]rp_bridger\' 2>/dev/null || true"',
        )
        self.execute_device_cmd(
            tbr_id,
            f"sh -c 'echo {b64_script} | base64 -d > /tmp/srp_bridger.py && cp"
            " /tmp/srp_bridger.py /tmp/srp_bridger_lit.py'",
        )
        self.execute_device_cmd(
            tbr_id,
            "sh -c 'nohup python3 /tmp/srp_bridger_lit.py >/tmp/srp_bridger.log"
            " 2>&1 </dev/null &'",
        )

    def run_android_ble_thread_commissioning_test(self):
        all_devs = list(self.device_config.values())
        tbr_devices = [d for d in all_devs if d.get('type') == 'ThreadBorderRouter']
        req_devices = [
            d
            for d in all_devs
            if d.get('type') in ('android_emulator', 'Android_Emulator')
        ]

        if not tbr_devices:
            raise RuntimeError('No ThreadBorderRouter in device_config')
        if not req_devices:
            raise RuntimeError('No android_emulator in device_config')

        tbr_ids = [d['id'] for d in tbr_devices]
        req_device_id = req_devices[0]['id']

        self._setup_android_emulator_node(req_device_id)
        super()._isolate_eth0_and_start_avahi(tbr_ids)
        tbr_dataset = self._setup_thread_border_routers(tbr_ids)
        self._install_enhanced_srp_bridger(tbr_ids[0])

        disable_reg = os.environ.get('DISABLE_ICD_REGISTRATION', '0')
        if disable_reg == '1':
            self.assertTrue(
                type(self) is TestAndroidBleThreadSilabsLitIcdDevice,
                'DISABLE_ICD_REGISTRATION=1 is only supported by the standalone'
                ' LIT ICD commissioning negative-control suite',
            )

        self.logger.info(
            'Setting up host QEMU execution for chip-silabs-lit-icd-app'
        )
        node_id = self._end_device_thread_node_id()
        pcap_dir = (
            os.environ.get('CIRQUE_PCAP_DIR')
            or os.environ.get('DEVICE_LOG_DIR')
            or '/tmp'
        )
        app_log_path = None
        self._run_tmpdir = tempfile.mkdtemp(prefix='silabs_lit_icd_run_')
        try:
            self._session_keylog_owned = False
            port_offset = _resolve_tbr_port_offset(pcap_dir)
            ot_flash_path = self._ot_sim_flash_path(port_offset, node_id)
            self._isolate_host_ini_files(
                self._run_tmpdir, extra_paths=(ot_flash_path,)
            )
            ot_log_path = f'/tmp/chip_ot_node{node_id}.log'
            if os.path.exists(ot_log_path):
                with contextlib.suppress(OSError):
                    os.remove(ot_log_path)
            keylog_cleared = False
            try:
                open(SESSION_KEYLOG_DEVICE_PATH, 'w').close()
                keylog_cleared = True
            except OSError as e:
                self.logger.warning('Failed to clear session keylog: %s', e)
            time.sleep(0.5)

            hci_port = 23458
            try:
                bt_info = self.query_api('virtual_bt_info')
                if isinstance(bt_info, dict):
                    hci_port = int(bt_info.get('hci_port', 23458) or 23458)
            except (OSError, ValueError, TypeError, KeyError, RuntimeError) as exc:
                self.logger.warning(
                    'virtual_bt_info lookup failed (%s); using hci_port=%d',
                    exc,
                    hci_port,
                )

            self.logger.info(
                'Starting pty_bridge_linux on host (/tmp/ttySilabsBT0 -> silabs_hci0)'
            )
            self.pty_proc = subprocess.Popen(
                [
                    str(PTY_BRIDGE_LINUX_PATH),
                    '/tmp/ttySilabsBT0',
                    '127.0.0.1',
                    str(hci_port),
                    'silabs_hci0',
                ],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
            time.sleep(1.0)
            if os.path.exists('/tmp/ttySilabsBT0'):
                with contextlib.suppress(OSError):
                    os.chmod('/tmp/ttySilabsBT0', 0o600)

            app_log_path = '/tmp/chip-all-clusters.log'
            with open(app_log_path, 'w'):
                pass
            self.app_log_path = app_log_path

            self._last_port_offset = port_offset
            self._last_node_id = node_id
            cmd = self._build_end_device_cmd(port_offset, node_id)
            self.logger.info(
                'Starting host chip-silabs-lit-icd-app under qemu-arm: %s', cmd
            )
            with open(app_log_path, 'a', encoding='utf-8') as logf:
                self.app_proc = subprocess.Popen(
                    cmd,
                    shell=True,
                    stdout=logf,
                    stderr=logf,
                    start_new_session=True,
                    cwd=self._run_tmpdir,
                )
            self._session_keylog_owned = keylog_cleared
            time.sleep(8.0)

            tbr_ip = wait_for_device_wlan0_ipv4(self, tbr_ids[0])
            self.assertTrue(
                bool(tbr_ip and tbr_ip.startswith('10.0.1.')),
                f'Invalid TBR IP: {tbr_ip}',
            )

            self._inject_android_thread_ipv6_routes(req_device_id)
            self._pin_android_neighbor_on_tbr(req_device_id, tbr_ids[0])

            is_lit_str = 'false' if disable_reg == '1' else 'true'
            self.logger.info(
                'Driving CHIPTool commissioning over BLE + Thread via ADB Intent'
                ' (isLIT=%s)',
                is_lit_str,
            )
            self.execute_device_cmd(req_device_id, 'adb logcat -c')
            self.execute_device_cmd(
                req_device_id, 'adb shell am force-stop com.google.chip.chiptool'
            )
            time.sleep(0.5)

            self._start_ui_video(req_device_id, '2_ble_thread_commissioning.mp4')
            comm_success = False
            registered_chiptool_srp = None
            commission_timeout_s = 120.0
            try:
                intent_cmd = (
                    'adb shell am start -n com.google.chip.chiptool/.CHIPToolActivity '
                    '-a com.google.chip.chiptool.action.COMMISSION_BLE_THREAD '
                    f'--ei discriminator {TEST_DISCRIMINATOR} --el setupPinCode 20202021 '
                    f'--ez isLIT {is_lit_str} '
                    '--es threadOperationalDataset '
                    + tbr_dataset.get('dataset_tlvs_hex', '')
                )
                self.execute_device_cmd(req_device_id, intent_cmd)

                commission_deadline = time.monotonic() + commission_timeout_s
                while time.monotonic() < commission_deadline:
                    poll_timeout = max(
                        1.0, min(30.0, commission_deadline - time.monotonic())
                    )
                    out = self._poll_android_logcat(
                        req_device_id, timeout=poll_timeout
                    )
                    pub_matches = _CHIPTOOL_OPERATIONAL_PUBLISH_RE.findall(out)
                    if pub_matches:
                        svc_name, svc_port = pub_matches[-1]
                        if (svc_name, svc_port) != registered_chiptool_srp:
                            if self._register_chiptool_srp_service(
                                tbr_ids[0],
                                svc_name,
                                svc_port,
                                deadline=commission_deadline,
                            ):
                                registered_chiptool_srp = (svc_name, svc_port)
                    if (
                        'Device commissioning completed with code: 0' in out
                        or bool(
                            re.search(
                                r'Commissioning complete for node ID 0x[0-9A-Fa-f]+: success',
                                out,
                            )
                        )
                        or ('onCommissioningComplete' in out and 'errorCode = 0' in out)
                    ):
                        comm_success = True
                        break
                    if (
                        'Device commissioning completed with code:' in out
                        and 'code: 0' not in out
                    ):
                        break
                    rem = commission_deadline - time.monotonic()
                    if rem <= 0:
                        break
                    time.sleep(min(2.0, rem))
            finally:
                self._stop_ui_video(req_device_id)

            self.assertTrue(
                comm_success,
                'BLE + Thread commissioning did not complete with code 0 within'
                f' {int(commission_timeout_s)}s',
            )
            if registered_chiptool_srp is None:
                out = self._poll_android_logcat(req_device_id)
                pub_matches = _CHIPTOOL_OPERATIONAL_PUBLISH_RE.findall(out)
                if pub_matches:
                    svc_name, svc_port = pub_matches[-1]
                    if self._register_chiptool_srp_service(
                        tbr_ids[0], svc_name, svc_port
                    ):
                        registered_chiptool_srp = (svc_name, svc_port)
            self.assertTrue(
                registered_chiptool_srp is not None,
                'Android CHIPTool operational node was not registered in TBR SRP'
                ' server',
            )

            wifi_pcap = os.path.join(pcap_dir, 'wifi_medium.pcap')
            thread_pcap = _find_thread_pcap(pcap_dir)
            self.assertTrue(
                os.path.exists(thread_pcap), f'Missing Thread capture {thread_pcap}'
            )

            if disable_reg == '1':
                self.logger.info(
                    'Negative control mode (DISABLE_ICD_REGISTRATION=1): waiting 20s to'
                    ' verify 0 Check-Ins'
                )
                time.sleep(20.0)
                self.assertTrue(
                    self.app_proc is not None and self.app_proc.poll() is None,
                    'Negative control failed: DUT exited during observation'
                    f' (rc={self.app_proc.poll() if self.app_proc else None})',
                )
                network_key, child_table, sed_rloc16s = self._get_thread_radio_context(
                    tbr_ids[0]
                )
                self.assertTrue(
                    bool(sed_rloc16s),
                    'Negative control failed: TBR child table has no R=0 child:'
                    f'\n{child_table}',
                )
                with open(app_log_path, encoding='utf-8', errors='ignore') as f:
                    device_log = f.read()
                logcat_out = self._poll_android_logcat(req_device_id, require_ok=True)
                self.assertTrue(
                    os.path.isfile(wifi_pcap),
                    f'Negative control is vacuous: missing Wi-Fi capture {wifi_pcap}',
                )
                self.assertTrue(
                    any(True for _ in iter_pcap_records(wifi_pcap)),
                    f'Negative control is vacuous: {wifi_pcap} contains no recorded packets',
                )
                wire_checkins = matter_icd_checkin_packets(wifi_pcap)
                radio_checkins = [
                    f
                    for f in thread_icd_checkin_frames(thread_pcap, network_key)
                    if f['src16'] in sed_rloc16s
                ]
                # Non-vacuity: the SED's MAC-secured traffic must decrypt, so that
                # 0 radio Check-Ins means none were sent, not that decryption failed.
                sed_radio_udp = [
                    f
                    for f in thread_decrypted_udp_frames(thread_pcap, network_key)
                    if f['src16'] in sed_rloc16s
                ]

                self.assertFalse(
                    'Cluster=0x0000_0046 Command=0x0000_0000' in device_log,
                    'Negative control failed: RegisterClient (0x0046:0x00) was'
                    ' unexpectedly sent when isLIT=false',
                )
                self.assertFalse(
                    'SecureChannel:ICD_CheckInMessage' in device_log,
                    'Negative control failed: device sent ICD_CheckInMessage without'
                    ' client registration',
                )
                self.assertEqual(
                    logcat_out.count('onCheckInComplete'),
                    0,
                    'Negative control failed: Android logcat reported onCheckInComplete'
                    ' when registration was disabled',
                )
                self.assertEqual(
                    len(wire_checkins),
                    0,
                    'Negative control failed: wifi_medium.pcap contained'
                    f' {len(wire_checkins)} ICD_CheckIn packets',
                )
                self.assertTrue(
                    bool(sed_radio_udp),
                    'Negative control is vacuous: no MAC-secured UDP frame from SED'
                    f' {sorted(hex(r) for r in sed_rloc16s)} decrypted in'
                    f' {thread_pcap}',
                )
                self.assertEqual(
                    len(radio_checkins),
                    0,
                    f'Negative control failed: {os.path.basename(thread_pcap)} contained'
                    f' {len(radio_checkins)} ICD_CheckIn frames from the SED',
                )
                self.logger.info(
                    'Oracle 5 (Negative control) passed: 0 RegisterClient, 0 Check-Ins'
                    ' on device/802.15.4/Wi-Fi/Android (sed_decrypted_udp=%d)',
                    len(sed_radio_udp),
                )
                return

            if getattr(self, 'skip_icd_oracles', False):
                self._run_post_checkin_phase({
                    'tbr_id': tbr_ids[0],
                    'req_device_id': req_device_id,
                    'app_log_path': app_log_path,
                })
                return

            self.logger.info(
                'Commissioning succeeded; polling up to 90s for >= 2 ICD Check-In'
                ' messages...'
            )
            logcat_out = ''
            start_wait = time.time()
            while time.time() - start_wait < 90.0:
                logcat_out = self._poll_android_logcat(req_device_id)
                if logcat_out.count('onCheckInComplete :') >= 2:
                    break
                time.sleep(2.0)

            # Give one extra idle cycle to capture several slow-poll intervals
            time.sleep(6.0)
            logcat_out = self._poll_android_logcat(req_device_id)
            with open(app_log_path, encoding='utf-8', errors='ignore') as f:
                device_log = f.read()

            # Oracle 1: Registration
            self.assertTrue(
                'Cluster=0x0000_0046 Command=0x0000_0000' in device_log,
                'Oracle 1 failed: device log missing IcdManagement::RegisterClient'
                ' (0x0046:0x00)',
            )
            self.assertTrue(
                'OnReadCommissioningInfo ICD - IdleModeDuration=5' in logcat_out,
                'Oracle 1 failed: Android logcat did not read IdleModeDuration=5 from'
                ' ICD Management cluster',
            )
            self.assertTrue(
                'onICDRegistrationComplete - errorCode: 0' in logcat_out,
                'Oracle 1 failed: Android logcat missing onICDRegistrationComplete -'
                ' errorCode: 0',
            )
            self.logger.info('Oracle 1 (ICD Registration) passed')

            # Oracle 2: Check-In delivery along the whole path:
            #   2a device TX log -> 2b 802.15.4 radio (decrypted thread_0.pcap)
            #   -> 2c border-router egress (wifi_medium.pcap) -> 2d Android callback.
            # The radio leg is the primary proof that the sleepy device itself sent
            # the Check-In; wifi_medium.pcap only shows it after TBR routing.
            network_key, child_table, sed_rloc16s = self._get_thread_radio_context(
                tbr_ids[0]
            )
            self.assertTrue(
                bool(sed_rloc16s),
                'Oracle 2 failed: TBR child table has no R=0 child to attribute'
                f' radio frames to:\n{child_table}',
            )
            dev_tx_counters = _device_tx_checkin_counters(device_log)
            self.assertTrue(
                len(dev_tx_counters) >= 2,
                'Oracle 2a failed: expected >= 2 ICD_CheckInMessage transmissions in'
                f' device log, got {len(dev_tx_counters)}',
            )

            radio_checkins = [
                f
                for f in thread_icd_checkin_frames(thread_pcap, network_key)
                if f['src16'] in sed_rloc16s
            ]
            self.assertTrue(
                len(radio_checkins) >= 2,
                'Oracle 2b failed: expected >= 2 ICD_CheckIn (0x0000:0x50) frames'
                f' from SED {sorted(hex(r) for r in sed_rloc16s)} in decrypted'
                f' {thread_pcap}, got {len(radio_checkins)}',
            )
            radio_counters = [f['msg_counter'] for f in radio_checkins]
            # The device keeps sending a Check-In every IdleModeDuration, so one can
            # land on the radio after device_log was read above. Re-read the device
            # log now that the capture has been parsed; the TX log line is written
            # before the frame is sent, so this snapshot covers every radio frame.
            with open(app_log_path, encoding='utf-8', errors='ignore') as f:
                device_log = f.read()
            dev_tx_counters = _device_tx_checkin_counters(device_log)
            self.assertTrue(
                set(radio_counters) <= dev_tx_counters,
                'Oracle 2b failed: radio Check-In counters'
                f' {radio_counters} not all in device TX log counters'
                f' {sorted(dev_tx_counters)}',
            )
            # Mutation check: the radio oracle must depend on the network key.
            wrong_key_frames = thread_decrypted_udp_frames(
                thread_pcap, _invert_key_hex(network_key)
            )
            self.assertEqual(
                len(wrong_key_frames),
                0,
                'Oracle 2b failed: a wrong network key still decrypted'
                f' {len(wrong_key_frames)} frames; radio oracle is not key-bound',
            )

            self.assertTrue(
                os.path.exists(wifi_pcap), f'Oracle 2c failed: missing {wifi_pcap}'
            )
            # Allow in-flight radio Check-Ins to finish crossing TBR -> Wi-Fi.
            wire_deadline = time.monotonic() + _MAX_BR_FORWARD_DELAY_S + 0.5
            wire_checkins = matter_icd_checkin_packets(wifi_pcap)
            wire_by_nonce = {w['nonce_hex']: w for w in wire_checkins}
            while (
                any(f['nonce_hex'] not in wire_by_nonce for f in radio_checkins)
                and time.monotonic() < wire_deadline
            ):
                time.sleep(0.2)
                wire_checkins = matter_icd_checkin_packets(wifi_pcap)
                wire_by_nonce = {w['nonce_hex']: w for w in wire_checkins}
            forward_delays = []
            for f in radio_checkins:
                w = wire_by_nonce.get(f['nonce_hex'])
                self.assertTrue(
                    w is not None,
                    'Oracle 2c failed: radio Check-In (counter'
                    f' {f["msg_counter"]}, nonce {f["nonce_hex"]}) never reached'
                    f' {wifi_pcap}',
                )
                self.assertEqual(
                    w['msg_counter'],
                    f['msg_counter'],
                    'Oracle 2c failed: Wi-Fi copy of Check-In nonce'
                    f' {f["nonce_hex"]} has a different message counter',
                )
                delay = w['ts'] - f['ts']
                self.assertTrue(
                    -0.1 <= delay <= _MAX_BR_FORWARD_DELAY_S,
                    f'Oracle 2c failed: TBR forward delay {delay:.4f}s outside [-0.1,'
                    f' {_MAX_BR_FORWARD_DELAY_S}]s for counter {f["msg_counter"]}',
                )
                forward_delays.append(delay)

            self.assertFalse(
                'onCheckInComplete - FindMethod is failed!' in logcat_out,
                'Oracle 2d failed: JNI callback lookup for onCheckInComplete failed',
            )
            android_checkin_cb = re.findall(
                r'onCheckInComplete\s*:\s*ICDClientInfo', logcat_out
            )
            self.assertTrue(
                len(android_checkin_cb) >= 2,
                'Oracle 2d failed: expected >= 2 onCheckInComplete callbacks in'
                f' Android logcat, got {len(android_checkin_cb)}',
            )
            self.logger.info(
                'Oracle 2 (Check-In delivery) passed: device_tx=%d, radio=%d'
                ' (src16=%s, sec_level=%s), wifi=%d, tbr_forward_ms=%s,'
                ' android_cb=%d',
                len(dev_tx_counters),
                len(radio_checkins),
                sorted({hex(f['src16']) for f in radio_checkins}),
                sorted({f['sec_level'] for f in radio_checkins}),
                len(wire_checkins),
                [round(d * 1000, 2) for d in forward_delays],
                len(android_checkin_cb),
            )

            # Oracle 3: Timing & strictly increasing Check-In counter
            counter_matches = re.findall(
                r'Check In Message processing'
                r' complete:\s*start_counter=(\d+)\s+offset=(\d+)',
                logcat_out,
            )
            self.assertTrue(
                len(counter_matches) >= 2,
                'Oracle 3 failed: expected >= 2 decoded Check-In counter lines in'
                f' logcat, got {len(counter_matches)}',
            )
            counters = [int(s) + int(o) for s, o in counter_matches]
            for i in range(len(counters) - 1):
                self.assertTrue(
                    counters[i + 1] > counters[i],
                    'Oracle 3 failed: Check-In counters not strictly increasing:'
                    f' {counters}',
                )
            for i in range(len(radio_counters) - 1):
                self.assertTrue(
                    radio_counters[i + 1] > radio_counters[i],
                    'Oracle 3 failed: radio Check-In message counters not strictly'
                    f' increasing: {radio_counters}',
                )
            radio_deltas = [
                radio_checkins[i + 1]['ts'] - radio_checkins[i]['ts']
                for i in range(len(radio_checkins) - 1)
            ]
            min_radio_delta = min(radio_deltas)
            max_radio_delta = max(radio_deltas)
            # IdleModeDuration=5s + ActiveModeThreshold=5s => nominal ~10s cycle.
            self.assertTrue(
                min_radio_delta >= 3.0 and max_radio_delta <= 18.0,
                f'Oracle 3 failed: Check-In radio intervals [{min_radio_delta:.2f}s,'
                f' {max_radio_delta:.2f}s] outside [3.0s, 18.0s] tolerance'
                f' (deltas={radio_deltas})',
            )
            self.logger.info(
                'Oracle 3 (Timing & counter monotonicity) passed: counters=%s,'
                ' radio_msg_counters=%s, radio_deltas=%s',
                counters,
                radio_counters,
                [round(d, 2) for d in radio_deltas],
            )

            # Oracle 4: Sleepy End Device (SED) polling & child table R=0
            self.assertTrue(
                'Setting OpenThread device type to SLEEPY END DEVICE' in device_log,
                'Oracle 4 failed: device log missing SLEEPY END DEVICE configuration',
            )
            self.assertTrue(
                'Device Role: CHILD' in device_log,
                'Oracle 4 failed: device log missing Thread CHILD role transition',
            )
            # sed_rloc16s (R=0 children) was read from the TBR child table for
            # Oracle 2 and asserted non-empty there.
            self.logger.info(
                'Oracle 4: TBR child table R=0 children: %s',
                sorted(hex(r) for r in sed_rloc16s),
            )
            mac_cmds = pr.ieee802154_data_request_frames(
                thread_pcap, src16s=sed_rloc16s
            )
            self.assertTrue(
                len(mac_cmds) >= 10,
                'Oracle 4 failed: expected >= 10 IEEE 802.15.4 MAC Data Request'
                f' frames from SED in {thread_pcap}, got {len(mac_cmds)}',
            )
            poll_deltas = [
                mac_cmds[i + 1]['ts'] - mac_cmds[i]['ts']
                for i in range(len(mac_cmds) - 1)
                if mac_cmds[i + 1]['ts'] > mac_cmds[i]['ts']
            ]
            fast_polls = [d for d in poll_deltas if 0.02 <= d <= 0.50]
            slow_polls = [d for d in poll_deltas if d >= 0.80]
            self.assertTrue(
                len(fast_polls) >= 3,
                'Oracle 4 failed: expected fast-poll MAC Data Requests during'
                f' ActiveMode in {thread_pcap}',
            )
            self.assertTrue(
                len(slow_polls) >= 2,
                'Oracle 4 failed: expected slow-poll MAC Data Requests during'
                f' IdleMode in {thread_pcap}',
            )
            self.logger.info(
                'Oracle 4 (Sleepy polling) passed: mac_cmds=%d, fast_polls=%d,'
                ' slow_polls=%d',
                len(mac_cmds),
                len(fast_polls),
                len(slow_polls),
            )
            self._run_post_checkin_phase({
                'tbr_id': tbr_ids[0],
                'req_device_id': req_device_id,
                'app_log_path': app_log_path,
                'thread_pcap': thread_pcap,
                'wifi_pcap': wifi_pcap,
                'network_key': network_key,
                'sed_rloc16s': sed_rloc16s,
                'chiptool_srp': registered_chiptool_srp,
            })
        finally:
            log_dir = os.environ.get('DEVICE_LOG_DIR')
            if (
                log_dir
                and os.path.isdir(log_dir)
                and app_log_path
                and os.path.exists(app_log_path)
            ):
                try:
                    shutil.copy(
                        app_log_path, os.path.join(log_dir, 'lit-icd-app-host.log')
                    )
                except OSError as exc:
                    self.logger.warning('Failed to copy lit-icd-app-host.log: %s', exc)
            self._save_host_session_keylog()
            self._cleanup_host_processes()
            self._restore_host_ini_files()
            # The OpenThread simulation log is buffered until the app exits.
            ot_log_path = f'/tmp/chip_ot_node{self._end_device_thread_node_id()}.log'
            if (
                app_log_path is not None
                and log_dir
                and os.path.isdir(log_dir)
                and os.path.exists(ot_log_path)
            ):
                try:
                    shutil.copy(
                        ot_log_path, os.path.join(log_dir, 'lit-icd-openthread.log')
                    )
                except OSError as exc:
                    self.logger.warning('Failed to copy lit-icd-openthread.log: %s', exc)
            self._cleanup_run_tmpdir()


if __name__ == '__main__':
    sys.exit(TestAndroidBleThreadSilabsLitIcdDevice(DEVICE_CONFIG).run_test())
