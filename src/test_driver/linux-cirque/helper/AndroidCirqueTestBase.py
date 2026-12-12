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

import base64
import binascii
import os
import re
import shlex
import shutil
import subprocess
import sys
import time
import uuid
import xml.etree.ElementTree as ET
from collections.abc import Iterator, Sequence
from dataclasses import dataclass

import helper.CHIPTestBase as _chip_test_base
import requests
import urllib3
from cirque.nodes.android_diagnostics import save_android_emulator_diagnostics
from helper.CHIPTestBase import REQUEST_TIMEOUT_SEC, CHIPVirtualHome, TestResult
from helper.paths import CHIP_REPO_STR, CHIP_TOOL_APK_PATH

DESTROY_HOME_TIMEOUT_SEC = getattr(_chip_test_base, 'DESTROY_HOME_TIMEOUT_SEC', 10)
DEFAULT_CIRQUE_URL = os.environ.get('CIRQUE_URL', 'http://localhost:5000')
DEFAULT_ANDROID_RUNNER_IMAGE = os.environ.get('CIRQUE_ANDROID_RUNNER_IMAGE', 'cirque-android-runner:latest')
ANDROID_RUNNER_IMAGE = DEFAULT_ANDROID_RUNNER_IMAGE
DEFAULT_BOOT_TIMEOUT_SEC = float(os.environ.get('CIRQUE_ANDROID_BOOT_TIMEOUT', '420'))
DEFAULT_COMMISSION_TIMEOUT_SEC = float(os.environ.get('CIRQUE_ANDROID_COMMISSION_TIMEOUT', '180'))
ANDROID_COMMISSION_TIMEOUT_SEC = DEFAULT_COMMISSION_TIMEOUT_SEC
REST_COMMISSION_LOGCAT_PROBE_TIMEOUT_SEC = 20.0
# Per-command timeout cap for optional teardown exports (Android coverage).
OPTIONAL_CLEANUP_CMD_TIMEOUT_SEC = 15
_COV_B64_BEGIN = "___COV_B64_BEGIN___"
_COV_B64_END = "___COV_B64_END___"

CHIPTOOL_LOGCAT_FILTER_CMD = (
    'timeout 15 adb shell "logcat -d | grep -E \'CTL|ChipTool|CHIP|DeviceProvisioningFragment|OnOffClientFragment|'
    'onCommissioningComplete|onCommissioningStatusUpdate|onPairingComplete|'
    'Commissioning completed|Commissioning failed|Commissioning complete|Toggle|attribute|value\' || true"'
)
CHIPTOOL_FULL_LOGCAT_DUMP_CMD = 'adb shell "logcat -d"'
COMMISSION_LOGCAT_POLL_CMD = (
    'timeout 15 adb shell "logcat -d | grep -E \'onCommissioningComplete|'
    'onCommissioningStatusUpdate|onPairingComplete|'
    'Device commissioning completed|Commissioning completed|'
    'Commissioning failed|Commissioning complete\' || true"'
)
ON_OFF_VALUE_RE = re.compile(r'On/Off attribute value:\s*(true|1|false|0)\b', re.IGNORECASE)
TOGGLE_SUCCESS_RE = re.compile(r'Toggle command success|command 2, Code : 0')
COMMISSION_ERROR_CODE_RE = re.compile(
    r'\bonCommissioningComplete\b'
    r'(?:[^\r\n]*?\berrorCode\s*[:=]\s*|\s+for\s+nodeId\s+\S+\s*:\s*)'
    r'(-?(?:0x[0-9a-fA-F]+|\d+))\b',
    re.IGNORECASE,
)
COMMISSION_STATUS_ERROR_RE = re.compile(
    r'\bonCommissioningStatusUpdate\b[^\r\n]*?\berrorCode\s*[:=]\s*'
    r'(-?(?:0x[0-9a-fA-F]+|\d+))\b',
    re.IGNORECASE,
)
COMMISSION_RESULT_CODE_RE = re.compile(
    r'\bCommissioning\s+'
    r'(?:completed\s+with\s+(?:code|result)|failed\s+with\s+error\s+code)'
    r'\s*[:=]?\s*(-?(?:0x[0-9a-fA-F]+|\d+))\b',
    re.IGNORECASE,
)
PAIRING_COMPLETE_CODE_RE = re.compile(
    r'\bonPairingComplete\s*:\s*(-?(?:0x[0-9a-fA-F]+|\d+))\b', re.IGNORECASE
)
COMMISSION_FAILURE_CODE_PATTERNS = (
    COMMISSION_ERROR_CODE_RE,
    COMMISSION_STATUS_ERROR_RE,
    COMMISSION_RESULT_CODE_RE,
    PAIRING_COMPLETE_CODE_RE,
)
CPP_COMMISSION_COMPLETE_RE = re.compile(
    r'Commissioning complete for node ID\s+0x[0-9a-fA-F]+\s*:\s*([^\r\n]+)', re.IGNORECASE
)
CHIP_ERROR_CODE_RE = re.compile(r'\bCHIP Error\s+(-?(?:0x[0-9a-fA-F]+|\d+))\b', re.IGNORECASE)
PING_SUMMARY_RE = re.compile(
    r'(\d+)\s+packets\s+transmitted,\s+(\d+)\s+(?:packets\s+)?received[^\r\n]*?(?<!\d)(\d+(?:\.\d+)?)%\s+packet\s+loss\b'
)
IPV4_TOKEN_RE = re.compile(r'^\d+\.\d+\.\d+\.\d+$')
# Completion lines count only with an explicit zero code or success word; bare markers such as
# 'onCommissioningComplete: timeout' or 'Calling onCommissioningComplete' must not pass.
COMMISSION_SUCCESS_RE = re.compile(
    r'\bonCommissioningComplete\b(?:[^\r\n]*?\berrorCode\s*[:=]\s*|\s+for\s+nodeId\s+\S+\s*:\s*)0\b'
    r'|\bCommissioning\s+completed\s+with\s+(?:code|result)\s*[:=]?\s*0\b'
    r'|\bcommissioning\s+completed\s+(?:with\s+success|successfully)\b',
    re.IGNORECASE,
)
POST_COMMISSIONING_DIALOG_TITLE = 'Device Commissioned Successfully'
POST_COMMISSIONING_SKIP_TEXT = 'Skip (Save as Unassigned)'
POST_COMMISSIONING_SKIP_RESOURCE_ID = 'android:id/button3'
CHIPTOOL_SKIP_POST_COMMISSIONING_DIALOG_SETTING = 'chiptool_skip_post_commissioning_dialog'
ONOFF_CLUSTER_RESOURCE_ID = 'onOffClusterBtn'
ONOFF_CLUSTER_TEXT_MARKER = 'light on/off'
ONOFF_CLUSTER_FALLBACK_COORDS = (330, 947)
# CHIPTool on_off_client_fragment.xml button ids; the coordinates are Pixel 6 fallbacks used only
# when a UI dump does not expose the buttons.
ONOFF_TOGGLE_RESOURCE_ID = 'toggleBtn'
ONOFF_READ_RESOURCE_ID = 'readBtn'
ONOFF_TOGGLE_FALLBACK_COORDS = (537, 730)
ONOFF_READ_FALLBACK_COORDS = (166, 884)
ONOFF_CLUSTER_READY_TIMEOUT_SEC = 15.0
ONOFF_CLUSTER_POLL_INTERVAL_SEC = 0.5
UI_BOUNDS_RE = re.compile(r'^\[(\d+),(\d+)\]\[(\d+),(\d+)\]$')
CHIPTOOL_PERMISSIONS = (
    'android.permission.ACCESS_FINE_LOCATION',
    'android.permission.ACCESS_COARSE_LOCATION',
    'android.permission.BLUETOOTH_SCAN',
    'android.permission.BLUETOOTH_CONNECT',
    'android.permission.BLUETOOTH_ADVERTISE',
)
GMS_PACKAGE_NAME = 'com.google.android.gms'
GMS_BLE_SCAN_SERVICES = (
    f'{GMS_PACKAGE_NAME}/.nearby.discovery.service.DiscoveryService',
    f'{GMS_PACKAGE_NAME}/.nearby.messages.service.NearbyMessagesService',
    f'{GMS_PACKAGE_NAME}/com.google.location.nearby.direct.service.NearbyDirectService',
    f'{GMS_PACKAGE_NAME}/.nearby.sharing.ReceiveSurfaceService',
)
EMULATOR_DIAG_CMDS = (
    'adb devices -l',
    'sh -c "ls -l /dev/kvm; nproc; free -m"',
    'sh -c "cat /proc/loadavg; uptime"',
    'sh -c "tail -n 200 /tmp/emulator.log 2>/dev/null"',
)
UI_DUMP_CMD = (
    'timeout 20 adb shell "uiautomator dump /data/local/tmp/ui.xml >/dev/null 2>&1'
    ' && cat /data/local/tmp/ui.xml 2>/dev/null || true"'
)
BOUNDED_EMULATOR_DIAG_SPECS = (
    ('timeout 15 adb logcat -d -t 2000', 'logcat-tail.log'),
    ('sh -c "cat /tmp/emulator.log 2>/dev/null || true"', 'emulator.log'),
)


@dataclass(frozen=True, slots=True)
class ToggleReadResult:
    """Outcome of CHIPTool OnOff Toggle and post-Toggle Read (attributes: toggle_ok, read_ok)."""

    toggle_ok: bool
    read_ok: bool

    def __iter__(self) -> Iterator[bool]:
        yield self.toggle_ok
        yield self.read_ok

    def __eq__(self, other: object) -> bool:
        if isinstance(other, ToggleReadResult):
            return (self.toggle_ok, self.read_ok) == (other.toggle_ok, other.read_ok)
        return (self.toggle_ok, self.read_ok) == other if isinstance(other, tuple) else NotImplemented

    def __hash__(self) -> int:
        return hash((self.toggle_ok, self.read_ok))


@dataclass(frozen=True, slots=True)
class CommissioningInteractionResult:
    """Outcome of CHIPTool commissioning, Toggle, and Read (commissioned, toggled, read_verified)."""

    commissioned: bool
    toggled: bool
    read_verified: bool
    commissioning_marker_observed: bool = False
    commissioning_error_observed: str | None = None

    @property
    def succeeded(self) -> bool:
        return (
            self.commissioned
            and self.toggled
            and self.read_verified
            and self.commissioning_error_observed is None
        )

    def __iter__(self) -> Iterator[bool]:
        yield self.commissioned
        yield self.toggled
        yield self.read_verified


def check_android_preconditions(runner_image: str = DEFAULT_ANDROID_RUNNER_IMAGE, run_fn=None) -> bool:
    """Verifies /dev/kvm availability and the local Android runner Docker image."""
    if not os.path.exists('/dev/kvm'):
        sys.stderr.write(
            'Precondition failed: /dev/kvm not found; KVM hardware acceleration is'
            ' required for cirque-android-runner (see third_party/cirque/repo/README.md).\n'
        )
        return False
    runner = subprocess.run if run_fn is None else run_fn
    try:
        res = runner(
            ['docker', 'image', 'inspect', runner_image],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=5,
            check=False,
        )
    except (subprocess.SubprocessError, FileNotFoundError) as exc:
        sys.stderr.write(f'Precondition failed: docker inspect failed: {exc}\n')
        return False
    if res.returncode != 0:
        sys.stderr.write(
            f"Precondition failed: Docker image '{runner_image}' not found. Build via: docker build -t {runner_image}"
            ' -f third_party/cirque/repo/cirque/nodes/Dockerfile.android_runner'
            ' third_party/cirque/repo/cirque/nodes (see third_party/cirque/repo/README.md).\n'
        )
        return False
    return True


def ping_has_zero_packet_loss(ping_res: object) -> bool:
    """Returns True iff ping exited cleanly with >0 replies and 0% packet loss."""
    if isinstance(ping_res, dict):
        if str(ping_res.get('return_code')) != '0':
            return False
        ping_out = str(ping_res.get('output', ''))
    else:
        ping_out = str(ping_res)

    summary = PING_SUMMARY_RE.search(ping_out)
    if not summary:
        return False
    tx, rx, loss = int(summary.group(1)), int(summary.group(2)), float(summary.group(3))
    return tx > 0 and rx == tx and loss == 0.0


def _is_nonzero_code_token(token: str) -> bool:
    try:
        return int(token, 0) != 0
    except ValueError:
        return True


def _line_nonzero_chip_error(line: str) -> str | None:
    if 'CHIP Error' not in line:
        return None
    matches = list(CHIP_ERROR_CODE_RE.finditer(line))
    if not matches:
        return 'CHIP Error'
    for match in matches:
        if _is_nonzero_code_token(match.group(1)):
            return match.group(1)
    return None


def _line_commissioning_error(line: str) -> str | None:
    for pattern in COMMISSION_FAILURE_CODE_PATTERNS:
        match = pattern.search(line)
        if match and _is_nonzero_code_token(match.group(1)):
            return match.group(1)
    cpp_match = CPP_COMMISSION_COMPLETE_RE.search(line)
    if cpp_match:
        status = cpp_match.group(1).strip()
        if status.lower() != 'success':
            return _line_nonzero_chip_error(status) or status
    return None


def find_nonzero_commissioning_error(logcat_out: str) -> str | None:
    """Returns the first non-zero commissioning/pairing error token or status in logcat."""
    for line in logcat_out.splitlines():
        err = _line_commissioning_error(line)
        if err is not None:
            return err
    return None


def _line_is_commissioning_complete(line: str) -> bool:
    if _line_commissioning_error(line) is not None:
        return False
    cpp_match = CPP_COMMISSION_COMPLETE_RE.search(line)
    if cpp_match:
        return cpp_match.group(1).strip().lower() == 'success'
    return bool(COMMISSION_SUCCESS_RE.search(line))


def has_commissioning_complete_marker(logcat_out: str) -> bool:
    """Returns True if logcat contains a successful CHIPTool commissioning completion line."""
    return any(_line_is_commissioning_complete(line) for line in logcat_out.splitlines())


def _iter_xml_node_centers(root: ET.Element) -> Iterator[tuple[ET.Element, tuple[int, int]]]:
    for node in root.iter('node'):
        bounds = UI_BOUNDS_RE.match(node.attrib.get('bounds', ''))
        if not bounds:
            continue
        x1, y1, x2, y2 = (int(v) for v in bounds.groups())
        if x2 <= x1 or y2 <= y1:
            continue
        yield node, ((x1 + x2) // 2, (y1 + y2) // 2)


def find_post_commissioning_skip_center(ui_xml: str) -> tuple[int, int] | None:
    """Returns the tap center of CHIPTool's post-commissioning 'Skip' button, or None if not shown."""
    if POST_COMMISSIONING_DIALOG_TITLE not in ui_xml:
        return None
    try:
        root = ET.fromstring(ui_xml)
    except ET.ParseError:
        return None
    expected_text = POST_COMMISSIONING_SKIP_TEXT.strip().casefold()
    fallback_center: tuple[int, int] | None = None
    for node, center in _iter_xml_node_centers(root):
        if node.attrib.get('text', '').strip().casefold() == expected_text:
            return center
        if fallback_center is None and node.attrib.get('resource-id') == POST_COMMISSIONING_SKIP_RESOURCE_ID:
            fallback_center = center
    return fallback_center


def find_resource_id_center(ui_xml: str, resource_id: str) -> tuple[int, int] | None:
    """Returns the tap center of the first node whose resource-id matches, or None."""
    try:
        root = ET.fromstring(ui_xml)
    except ET.ParseError:
        return None
    id_suffix = ':id/' + resource_id
    for node, center in _iter_xml_node_centers(root):
        res_id = node.attrib.get('resource-id', '')
        if res_id == resource_id or res_id.endswith(id_suffix):
            return center
    return None


def _find_onoff_cluster_center_in_root(root: ET.Element) -> tuple[int, int] | None:
    id_suffix = ':id/' + ONOFF_CLUSTER_RESOURCE_ID
    fallback_center: tuple[int, int] | None = None
    for node, center in _iter_xml_node_centers(root):
        res_id = node.attrib.get('resource-id', '')
        if res_id == ONOFF_CLUSTER_RESOURCE_ID or res_id.endswith(id_suffix):
            return center
        if fallback_center is None and ONOFF_CLUSTER_TEXT_MARKER in node.attrib.get('text', '').strip().casefold():
            fallback_center = center
    return fallback_center


def _resolve_onoff_cluster_tap_target(ui_xml: str) -> tuple[bool, tuple[int, int] | None]:
    """Resolves whether CHIPTool's On/Off cluster button is ready and its tap center."""
    try:
        root = ET.fromstring(ui_xml)
    except ET.ParseError:
        visible = ONOFF_CLUSTER_RESOURCE_ID in ui_xml or ONOFF_CLUSTER_TEXT_MARKER in ui_xml.casefold()
        return visible, None
    center = _find_onoff_cluster_center_in_root(root)
    return (center is not None), center


def latest_onoff_value(logcat_slice: str) -> bool | None:
    """Returns the last On/Off attribute boolean in logcat_slice, or None if absent."""
    matches = ON_OFF_VALUE_RE.findall(logcat_slice)
    return matches[-1].lower() in ('true', '1') if matches else None


def _extract_logcat_delta(before_out: str, probe_out: str) -> str:
    """Extracts newly appended logcat text without falling back to stale rotated buffer."""
    if not before_out:
        return probe_out
    if probe_out.startswith(before_out):
        return probe_out[len(before_out):]
    before_lines = [ln for ln in before_out.splitlines() if ln]
    if not before_lines:
        return probe_out
    anchor = before_lines[-1]
    idx = probe_out.rfind(anchor)
    return probe_out[idx + len(anchor):].lstrip('\r\n') if idx >= 0 else ''


def parse_toggle_read_logcat(logcat_out: str, *, require_toggle: bool = True) -> ToggleReadResult:
    """Parses Toggle and post-Toggle On/Off Read markers from CHIPTool logcat."""
    toggle_matches = list(TOGGLE_SUCCESS_RE.finditer(logcat_out))
    if toggle_matches:
        read_ok = latest_onoff_value(logcat_out[toggle_matches[-1].end():]) is True
    elif not require_toggle:
        read_ok = latest_onoff_value(logcat_out) is True
    else:
        read_ok = False
    return ToggleReadResult(
        toggle_ok=bool(toggle_matches),
        read_ok=read_ok,
    )


def _hci_index_from_mapping(mapping: object) -> int | None:
    if not isinstance(mapping, dict):
        return None
    raw_id = mapping.get('ble_adapt_id')
    if isinstance(raw_id, int) and not isinstance(raw_id, bool):
        return raw_id
    if isinstance(raw_id, str) and raw_id.strip().isdigit():
        return int(raw_id.strip())
    ble_adapt = mapping.get('ble_adapt', '')
    if isinstance(ble_adapt, str) and ble_adapt.startswith('hci') and ble_adapt[3:].isdigit():
        return int(ble_adapt[3:])
    return None


def extract_hci_index(device: object, default_index: int = 1) -> int:
    """Extracts the numeric Bluetooth HCI controller index from a Cirque device spec."""
    if isinstance(device, str) and device.startswith('hci'):
        return int(device[3:])
    if not isinstance(device, dict):
        return default_index
    cap = device.get('capability')
    bt_cap = cap.get('Bluetooth') if isinstance(cap, dict) else None
    for candidate in (device.get('description'), bt_cap, device):
        resolved = _hci_index_from_mapping(candidate)
        if resolved is not None:
            return resolved
    return default_index


def _parse_default_gateway_ip(route_output: str, fallback: str = '10.0.2.2') -> str:
    for line in route_output.splitlines():
        parts = line.split() if line.startswith('default via ') else []
        if len(parts) >= 3 and IPV4_TOKEN_RE.match(parts[2]):
            return parts[2]
    return fallback


class AndroidCirqueTestBase(CHIPVirtualHome):
    """Shared lifecycle, ADB, and CHIPTool interaction base for Android Cirque suites."""

    ONOFF_LOGCAT_CMD = CHIPTOOL_LOGCAT_FILTER_CMD

    _extract_hci_index = staticmethod(extract_hci_index)
    _find_nonzero_commissioning_error = staticmethod(find_nonzero_commissioning_error)
    _latest_onoff_value = staticmethod(latest_onoff_value)
    _parse_toggle_read_logcat = staticmethod(parse_toggle_read_logcat)

    def _check_preconditions(self) -> bool:
        return check_android_preconditions()

    def setup(self):
        if not self._check_preconditions():
            raise AssertionError('Android runner preconditions failed')
        self.initialize_home()

    def run_test(self, save_logs=True):
        if not self._check_preconditions():
            return TestResult.TEST_FAILURE
        return super().run_test(save_logs=save_logs)

    @staticmethod
    def _copy_missing_host_lib(host_libs_path: str, lib_name: str) -> None:
        src_lib = os.path.join('/usr/lib/x86_64-linux-gnu', lib_name)
        dst_lib = os.path.join(host_libs_path, lib_name)
        if os.path.isfile(src_lib) and not os.path.isfile(dst_lib):
            shutil.copy2(src_lib, dst_lib)

    def _ensure_host_runtime_libs(self) -> None:
        host_libs_path = os.path.join(CHIP_REPO_STR, 'out', 'host_libs')
        try:
            os.makedirs(host_libs_path, exist_ok=True)
            for lib_name in ('libcrypto.so.3', 'libstdc++.so.6'):
                self._copy_missing_host_lib(host_libs_path, lib_name)
        except OSError as exc:
            if self.logger is not None:
                self.logger.debug('Skipping host_libs population: %s', exc)

    def _save_suite_diagnostics(
        self, timestamp: int, timeout: float = REQUEST_TIMEOUT_SEC, deadline=None
    ) -> None:
        del timestamp, timeout, deadline

    def _save_bounded_emulator_file(
        self, out_path: str, dev_id: str, cmd: str, limits: tuple[float, float]
    ) -> None:
        timeout, deadline = limits
        try:
            raw = self.query_api(
                'device_cmd',
                [self.home_id, dev_id, cmd],
                binary=True,
                timeout=min(timeout, 5.0),
                deadline=deadline,
                params={'stream': True},
            )
            with open(out_path, 'wb') as fp:
                fp.write(raw if isinstance(raw, bytes) else bytes(raw))
        except Exception as exc:
            if self.logger is not None:
                self.logger.warning('Bounded emulator log %s failed on %s: %s', os.path.basename(out_path), dev_id[:8], exc)

    def _save_bounded_emulator_logs(self, timestamp: int, timeout: float, deadline: float) -> None:
        log_dir = os.environ.get('DEVICE_LOG_DIR')
        if not log_dir:
            return
        os.makedirs(log_dir, exist_ok=True)
        devices = getattr(self, 'non_ap_devices', ())
        emu_ids = [d['id'] for d in devices if d.get('type') in ('android_emulator', 'Android_Emulator')]
        tasks = [(dev_id, cmd, suffix) for dev_id in emu_ids for cmd, suffix in BOUNDED_EMULATOR_DIAG_SPECS]
        for dev_id, cmd, suffix in tasks:
            if time.monotonic() >= deadline:
                return
            out_path = os.path.join(log_dir, f'android_emulator-{timestamp}-{dev_id[:8]}-{suffix}')
            self._save_bounded_emulator_file(out_path, dev_id, cmd, (timeout, deadline))

    COVERAGE_PACKAGES: tuple[str, ...] = (
        "com.google.chip.chiptool",
        "com.matter.tv.server",
        "com.example.contentapp",
        "com.chip.casting",
    )

    def _optional_cmd_timeout(
        self,
        deadline: float | None = None,
        cap: float = OPTIONAL_CLEANUP_CMD_TIMEOUT_SEC,
    ) -> float | None:
        """Returns a bounded per-command timeout, or None if the deadline has expired."""
        effective_deadline = deadline
        cleanup_deadline = getattr(self, '_cleanup_deadline', None)
        if cleanup_deadline is not None:
            effective_deadline = (
                cleanup_deadline
                if effective_deadline is None
                else min(effective_deadline, cleanup_deadline)
            )
        if effective_deadline is None:
            return cap
        remaining = effective_deadline - time.monotonic()
        if remaining <= 0:
            return None
        return min(cap, remaining)

    @staticmethod
    def _extract_sentinel_base64(raw_output: str) -> str | None:
        """Extracts whitespace-stripped base64 strictly between standalone sentinel lines."""
        lines = [line.rstrip("\r") for line in raw_output.splitlines()]
        try:
            begin_idx = lines.index(_COV_B64_BEGIN)
            end_idx = lines.index(_COV_B64_END, begin_idx + 1)
        except ValueError:
            return None
        payload = re.sub(r"[\r\n\s]+", "", "".join(lines[begin_idx + 1:end_idx]))
        return payload or None

    @staticmethod
    def _parse_coverage_broadcast_status(output: str) -> dict[str, str]:
        """Parses key=value status pairs from am broadcast result data."""
        match = re.search(r'data="([^"]+)"', output)
        if not match:
            return {}
        status: dict[str, str] = {}
        for part in match.group(1).split(";"):
            key, sep, val = part.partition("=")
            if sep:
                status[key.strip()] = val.strip()
        return status

    def collect_android_coverage(
        self,
        device_id: str,
        packages: tuple[str, ...] | list[str],
        deadline: float | None = None,
    ) -> None:
        """Broadcasts DUMP_COVERAGE and pulls .ec/.profraw files when CIRQUE_COVERAGE=1."""
        if os.environ.get("CIRQUE_COVERAGE") != "1":
            return
        log_dir = os.environ.get("DEVICE_LOG_DIR")
        if not log_dir:
            return
        os.makedirs(log_dir, exist_ok=True)
        for pkg in packages:
            cmd_timeout = self._optional_cmd_timeout(deadline)
            if cmd_timeout is None:
                break
            try:
                pm_res = self.execute_device_cmd(
                    device_id, f"adb shell pm path {shlex.quote(pkg)}", timeout=cmd_timeout
                )
                if str(pm_res.get("return_code", "1")) != "0" or not (pm_res.get("output") or "").strip():
                    continue

                cmd_timeout = self._optional_cmd_timeout(deadline)
                if cmd_timeout is None:
                    break
                token = uuid.uuid4().hex[:12]
                rm_inner = (
                    "rm -f files/coverage*.ec files/coverage*.ec.tmp "
                    "files/coverage*.profraw files/coverage*.profraw.tmp && "
                    'for f in files/coverage*.ec files/coverage*.profraw; do '
                    '[ ! -e "$f" ] || exit 1; done'
                )
                device_rm_cmd = f"run-as {shlex.quote(pkg)} sh -c {shlex.quote(rm_inner)}"
                rm_res = self.execute_device_cmd(
                    device_id,
                    f"sh -c {shlex.quote(f'adb shell {shlex.quote(device_rm_cmd)}')}",
                    timeout=cmd_timeout,
                )
                if str(rm_res.get("return_code", "1")) != "0":
                    if self.logger is not None:
                        self.logger.warning(
                            "Could not confirm stale coverage removal for %s (return_code=%s); skipping package",
                            pkg,
                            rm_res.get("return_code"),
                        )
                    continue

                cmd_timeout = self._optional_cmd_timeout(deadline)
                if cmd_timeout is None:
                    break
                bcast_res = self.execute_device_cmd(
                    device_id,
                    f"adb shell am broadcast -a {shlex.quote(pkg)}.DUMP_COVERAGE "
                    f"-p {shlex.quote(pkg)} --es coverage_token {shlex.quote(token)}",
                    timeout=cmd_timeout,
                )
                if str(bcast_res.get("return_code", "1")) != "0":
                    if self.logger is not None:
                        self.logger.warning(
                            "Coverage dump broadcast failed for %s (return_code=%s); skipping package",
                            pkg,
                            bcast_res.get("return_code"),
                        )
                    continue

                bcast_out = bcast_res.get("output") or ""
                bcast_status = self._parse_coverage_broadcast_status(bcast_out)
                if bcast_status.get("jacoco") == "failed" and self.logger is not None:
                    self.logger.warning(
                        "JaCoCo coverage dump failed for %s (%s)",
                        pkg,
                        bcast_out.strip(),
                    )
                if bcast_status.get("native") == "failed" and self.logger is not None:
                    self.logger.warning(
                        "Native LLVM coverage flush failed for %s (%s)",
                        pkg,
                        bcast_out.strip(),
                    )

                sleep_budget = self._optional_cmd_timeout(deadline, cap=1.0)
                if sleep_budget is None:
                    break
                if sleep_budget > 0:
                    time.sleep(sleep_budget)

                pulled_files: set[str] = set()
                for remote_name, dest_name in (
                    (f"coverage_{token}.ec", "coverage.ec"),
                    (f"coverage_{token}.profraw", "coverage.profraw"),
                ):
                    cmd_timeout = self._optional_cmd_timeout(deadline)
                    if cmd_timeout is None:
                        break
                    out_path = os.path.join(log_dir, f"{device_id[:8]}_{pkg}_{dest_name}")
                    remote_test_cmd = f"run-as {shlex.quote(pkg)} test -s files/{shlex.quote(remote_name)}"
                    remote_b64_inner = f"base64 files/{shlex.quote(remote_name)} 2>/dev/null"
                    remote_b64_cmd = f"run-as {shlex.quote(pkg)} sh -c {shlex.quote(remote_b64_inner)}"
                    cmd = (
                        f"adb shell {shlex.quote(remote_test_cmd)} 2>/dev/null "
                        f"&& printf '%s\\n' {_COV_B64_BEGIN} "
                        f"&& adb shell {shlex.quote(remote_b64_cmd)} 2>/dev/null "
                        f"&& printf '%s\\n' {_COV_B64_END}"
                    )
                    res = self.execute_device_cmd(
                        device_id,
                        f"sh -c {shlex.quote(cmd)}",
                        log_output=False,
                        timeout=cmd_timeout,
                    )
                    if str(res.get("return_code", "1")) != "0":
                        continue
                    payload = self._extract_sentinel_base64(res.get("output") or "")
                    if not payload:
                        if self.logger is not None:
                            self.logger.warning(
                                "Missing or empty sentinel-framed coverage payload for %s (%s); skipping",
                                pkg,
                                remote_name,
                            )
                        continue
                    try:
                        data = base64.b64decode(payload, validate=True)
                    except (binascii.Error, ValueError) as exc:
                        if self.logger is not None:
                            self.logger.warning(
                                "Invalid base64 coverage payload for %s (%s): %s; skipping",
                                pkg,
                                remote_name,
                                exc,
                            )
                        continue
                    if data:
                        with open(out_path, "wb") as f:
                            f.write(data)
                        pulled_files.add(dest_name)
                if "coverage.ec" not in pulled_files and self.logger is not None:
                    self.logger.warning(
                        "No JaCoCo .ec coverage artifact pulled for %s",
                        pkg,
                    )
                if (
                    "coverage.profraw" not in pulled_files
                    and bcast_status.get("native") not in (None, "skipped")
                    and self.logger is not None
                ):
                    self.logger.warning(
                        "No native .profraw coverage artifact pulled for %s",
                        pkg,
                    )
            except Exception as exc:
                if self.logger is not None:
                    self.logger.warning("Android coverage collection failed for %s: %s", pkg, exc)

    def save_device_logs(self, timeout=REQUEST_TIMEOUT_SEC, deadline=None):
        super().save_device_logs(timeout=timeout, deadline=deadline)
        if deadline is not None and time.monotonic() >= deadline:
            return
        if (
            deadline is None
            and getattr(self, '_cleanup_deadline', None) is None
            and os.environ.get('DEVICE_LOG_DIR')
            and os.environ.get('CIRQUE_COVERAGE') == '1'
        ):
            for device in getattr(self, 'non_ap_devices', ()):
                if device.get('type') in ('android_emulator', 'Android_Emulator'):
                    self.collect_android_coverage(device['id'], self.COVERAGE_PACKAGES)
        timestamp = int(time.time())
        if deadline is None:
            save_android_emulator_diagnostics(self, timestamp)
        else:
            self._save_bounded_emulator_logs(timestamp, timeout=timeout, deadline=deadline)
        if deadline is not None and time.monotonic() >= deadline:
            return
        self._save_suite_diagnostics(timestamp, timeout=timeout, deadline=deadline)

    @staticmethod
    def _cmd_output_str(resp: object) -> str:
        return str(resp.get('output', '')) if isinstance(resp, dict) else str(resp)

    def _start_ui_video(self, mobile_id: str, name: str) -> bool:
        try:
            res = self.query_api('start_screen_recording', [self.home_id, mobile_id], params={'name': name})
            started = bool(isinstance(res, dict) and res.get('started', True))
            if started:
                self.logger.info('Started screen recording %s on %s', name, mobile_id)
            return started
        except Exception as exc:
            self.logger.debug('start_screen_recording endpoint not available or failed: %s', exc)
            return False

    def _stop_ui_video(self, mobile_id: str) -> None:
        cleanup_deadline = getattr(self, '_cleanup_deadline', None)
        stop_deadline = cleanup_deadline - DESTROY_HOME_TIMEOUT_SEC if cleanup_deadline is not None else None
        if stop_deadline is not None and time.monotonic() >= stop_deadline:
            return
        try:
            if stop_deadline is not None:
                self.query_api(
                    'stop_screen_recording', [self.home_id, mobile_id], timeout=5.0, deadline=stop_deadline
                )
            else:
                self.query_api('stop_screen_recording', [self.home_id, mobile_id])
            self.logger.info('Stopped screen recording on %s', mobile_id)
        except Exception as exc:
            self.logger.debug('stop_screen_recording endpoint not available or failed: %s', exc)

    def _dump_emulator_diagnostics(self, req_device_id: str) -> None:
        for cmd in EMULATOR_DIAG_CMDS:
            self.execute_device_cmd(req_device_id, cmd)

    def _configure_emulator_logcat_buffer(self, req_device_id: str) -> None:
        try:
            self.execute_device_cmd(req_device_id, 'adb shell logcat -G 16M 2>/dev/null || true')
        except Exception as exc:
            if self.logger is not None:
                self.logger.debug('Best-effort logcat -G 16M failed on %s: %s', req_device_id, exc)

    def _suppress_gms_background_ble_scanning(self, req_device_id: str) -> None:
        """Best-effort suppression of GMS Nearby background BLE scans during E2E commissioning."""
        steps = [
            'settings put global ble_scan_always_enabled 0 2>/dev/null || true',
            f'cmd appops set --uid {GMS_PACKAGE_NAME} BLUETOOTH_SCAN ignore 2>/dev/null || true',
            f'cmd appops set {GMS_PACKAGE_NAME} BLUETOOTH_SCAN ignore 2>/dev/null || true',
            *(f'pm disable {svc} 2>/dev/null || true' for svc in GMS_BLE_SCAN_SERVICES),
        ]
        cmd = f'adb shell "{"; ".join(steps)}"'
        try:
            self.execute_device_cmd(req_device_id, cmd)
        except Exception as exc:
            if self.logger is not None:
                self.logger.debug('Best-effort GMS BLE scan suppression failed on %s: %s', req_device_id, exc)

    def _configure_chiptool_test_settings(self, req_device_id: str) -> None:
        """Best-effort opt-out of CHIPTool post-commissioning dialog in debuggable test builds."""
        cmd = (
            f'adb shell "settings put global {CHIPTOOL_SKIP_POST_COMMISSIONING_DIALOG_SETTING} 1'
            ' 2>/dev/null || true"'
        )
        try:
            self.execute_device_cmd(req_device_id, cmd)
        except Exception as exc:
            if self.logger is not None:
                self.logger.debug('Best-effort CHIPTool test settings setup failed on %s: %s', req_device_id, exc)

    @staticmethod
    def _is_rest_endpoint_not_found(exc: Exception) -> bool:
        response = getattr(exc, 'response', None)
        if response is not None:
            if getattr(response, 'status_code', None) != 404:
                return False
            headers = getattr(response, 'headers', None) or {}
            content_type = ''
            if hasattr(headers, 'get'):
                content_type = str(headers.get('Content-Type') or headers.get('content-type') or '').lower()
            if 'application/json' in content_type:
                return False
            json_fn = getattr(response, 'json', None)
            if callable(json_fn):
                # Catch JSONDecodeError (which also subclasses RequestException) as non-JSON before
                # failing closed on transport/stream errors such as StreamConsumedError (also a TypeError).
                try:
                    payload = json_fn()
                except requests.exceptions.JSONDecodeError:
                    payload = None
                except requests.exceptions.RequestException:
                    return False
                except (ValueError, TypeError):
                    payload = None
                if isinstance(payload, dict) and (
                    payload.get('status') == 'failed' or 'home not found' in str(payload.get('error', '')).lower()
                ):
                    return False
            try:
                body_text = str(getattr(response, 'text', '') or '').lower()
            except requests.exceptions.RequestException:
                return False
            except (ValueError, TypeError):
                body_text = ''
            return 'home not found' not in body_text
        return getattr(exc, 'status_code', None) == 404 or getattr(exc, 'code', None) == 404

    @staticmethod
    def _is_read_timeout_conn_exc(exc: Exception) -> bool:
        if not isinstance(exc, requests.exceptions.ConnectionError):
            return False
        checker = getattr(CHIPVirtualHome, '_is_read_timeout_connection_error', None)
        if callable(checker):
            return bool(checker(exc))
        timeout_types = (urllib3.exceptions.ReadTimeoutError, TimeoutError)
        if any(isinstance(arg, timeout_types) for arg in getattr(exc, 'args', ())):
            return True
        return any(isinstance(getattr(exc, attr, None), timeout_types) for attr in ('__context__', '__cause__'))

    def _record_commissioning_logcat_evidence(self, out: str, source: str) -> bool:
        err = find_nonzero_commissioning_error(out)
        if err is not None:
            if getattr(self, 'logger', None) is not None:
                self.logger.warning('%s observed non-zero error: %s', source, err)
            self._commissioning_error_observed = err
            self._commissioning_marker_observed = False
            return True
        if getattr(self, '_commissioning_error_observed', None) is None and has_commissioning_complete_marker(out):
            self._commissioning_marker_observed = True
            return True
        return False

    def _probe_rest_commissioning_marker(self, req_device_id: str) -> None:
        if not callable(getattr(self, 'execute_device_cmd', None)):
            return
        try:
            probe_res = self.execute_device_cmd(
                req_device_id,
                COMMISSION_LOGCAT_POLL_CMD,
                timeout=REST_COMMISSION_LOGCAT_PROBE_TIMEOUT_SEC,
            )
        except Exception as exc:
            if getattr(self, 'logger', None) is not None:
                self.logger.debug('Post-REST commissioning logcat probe failed: %s', exc)
            return
        rc = probe_res.get('return_code') if isinstance(probe_res, dict) else None
        if rc is not None and str(rc) != '0':
            return
        out = self._cmd_output_str(probe_res)
        self._record_commissioning_logcat_evidence(out, 'Post-REST commissioning logcat probe')

    def _try_rest_commission_chiptool(
        self, req_device_id: str, video_name: str, params: dict
    ) -> tuple[bool, bool]:
        self._commissioning_marker_observed = False
        self._commissioning_error_observed = None
        commissioned = False
        endpoint_available = False
        comm_timeout = float(params.get('timeout', DEFAULT_COMMISSION_TIMEOUT_SEC))
        self._start_ui_video(req_device_id, video_name)
        try:
            comm_res = self.query_api(
                'commission_chiptool',
                [self.home_id, req_device_id],
                params=params,
                timeout=min(REQUEST_TIMEOUT_SEC, comm_timeout + 30.0),
            )
            endpoint_available = True
            if isinstance(comm_res, dict) and comm_res.get('status') == 'success':
                self.logger.info('Commissioning via REST API succeeded: %s', comm_res)
                commissioned = True
                snapshot = comm_res.get('logcat')
                if not (
                    isinstance(snapshot, str)
                    and self._record_commissioning_logcat_evidence(snapshot, 'REST commission_chiptool snapshot')
                ):
                    self._probe_rest_commissioning_marker(req_device_id)
            else:
                self.logger.error('REST commission_chiptool failed: %s', comm_res)
        except Exception as exc:
            if self._is_rest_endpoint_not_found(exc):
                endpoint_available = False
                self.logger.warning('REST commission_chiptool endpoint unavailable (404): %s', exc)
            else:
                endpoint_available = True
                self.logger.error('REST commission_chiptool failed: %s', exc)
        finally:
            self._stop_ui_video(req_device_id)
        return commissioned, endpoint_available

    def _try_rest_emulator_init(self, req_device_id: str, boot_timeout_sec: float) -> bool:
        self.logger.info('Initializing Android emulator environment on %s', req_device_id)
        try:
            init_res = self.query_api(
                'init_android_emulator',
                [self.home_id, req_device_id],
                params={'timeout': boot_timeout_sec},
                timeout=min(REQUEST_TIMEOUT_SEC, boot_timeout_sec + 30.0),
            )
        except Exception as exc:
            if self._is_rest_endpoint_not_found(exc):
                self.logger.warning(
                    'REST init_android_emulator endpoint unavailable (404): %s; direct exec fallback',
                    exc,
                )
                return False
            self.logger.error('REST init_android_emulator failed: %s', exc)
            self._dump_emulator_diagnostics(req_device_id)
            self.assertTrue(False, f'Android emulator init failed: {exc}')
            return False
        if isinstance(init_res, dict) and init_res.get('status') == 'success':
            self.logger.info('Android emulator initialized via REST API: %s', init_res)
            return True
        self.logger.error('REST init_android_emulator returned: %s', init_res)
        self._dump_emulator_diagnostics(req_device_id)
        self.assertTrue(False, f'Android emulator init failed: {init_res}')
        return False

    def _wait_for_guest_boot(self, req_device_id: str, boot_timeout_sec: float) -> None:
        self.logger.info('Waiting for Android emulator boot completion...')
        deadline = time.monotonic() + boot_timeout_sec
        while time.monotonic() < deadline:
            res = self.execute_device_cmd(req_device_id, 'timeout 15 adb shell getprop sys.boot_completed')
            rc_ok = isinstance(res, dict) and str(res.get('return_code')) == '0'
            if not (rc_ok and self._cmd_output_str(res).strip() == '1'):
                time.sleep(1.0)
                continue
            self.execute_device_cmd(req_device_id, 'timeout 30 adb root')
            time.sleep(0.5)
            wait_res = self.execute_device_cmd(req_device_id, 'timeout 60 adb wait-for-device')
            if isinstance(wait_res, dict) and str(wait_res.get('return_code')) == '0':
                id_res = self.execute_device_cmd(req_device_id, 'timeout 15 adb shell id -u')
                id_ok = (
                    isinstance(id_res, dict)
                    and str(id_res.get('return_code')) == '0'
                    and self._cmd_output_str(id_res).strip() == '0'
                )
                if not id_ok:
                    if self.logger is not None:
                        self.logger.warning(
                            'adb shell id -u did not return root (0) on %s (res=%s); retrying',
                            req_device_id,
                            id_res,
                        )
                    time.sleep(1.0)
                    continue
                self.run_checked_device_cmd(
                    req_device_id,
                    'timeout 15 adb shell setenforce 0',
                    'adb setenforce 0',
                )
                return
            if self.logger is not None:
                self.logger.warning(
                    'adb wait-for-device failed after adb root on %s (res=%s); retrying',
                    req_device_id,
                    wait_res,
                )
            time.sleep(1.0)
        self.assertTrue(False, 'Android emulator failed to boot within timeout')

    def _boot_emulator_container_fallback(self, req_device_id: str, boot_timeout_sec: float) -> None:
        cleanup_cmd = (
            'sh -c "adb emu kill 2>/dev/null || true;'
            " pkill -9 -f '[e]mulator.*Pixel_6_API_34' 2>/dev/null || true;"
            ' rm -f /root/.android/avd/Pixel_6_API_34.avd/*.lock 2>/dev/null || true"'
        )
        self.execute_device_cmd(req_device_id, cleanup_cmd)
        time.sleep(1.0)
        tap_cmd = (
            'sh -c "ip link set dev cirque_tap0 up 2>/dev/null'
            ' || (ip tuntap add dev cirque_tap0 mode tap && ip link set dev cirque_tap0 up)"'
        )
        self.execute_device_cmd(req_device_id, tap_cmd)
        emu_cmd = (
            'sh -c "export ANDROID_HOME=/opt/android/sdk ANDROID_SDK_ROOT=/opt/android/sdk;'
            ' /opt/android/sdk/emulator/emulator -avd Pixel_6_API_34 -no-window -no-audio -no-boot-anim'
            ' -gpu swiftshader_indirect -read-only -no-snapshot -feature -BluetoothEmulation'
            ' -feature -WiFiPacketStream -wifi-tap cirque_tap0 > /tmp/emulator.log 2>&1 &"'
        )
        self.execute_device_cmd(req_device_id, emu_cmd)
        self._wait_for_guest_boot(req_device_id, boot_timeout_sec)

    def _stage_chiptool_apk_if_needed(self, req_device_id: str) -> None:
        del req_device_id

    def _find_chiptool_apk(self, req_device_id: str) -> str | None:
        apk_candidates = (
            str(CHIP_TOOL_APK_PATH),
            f'{CHIP_REPO_STR}/out/android-x64-chip-tool-coverage/outputs/apk/debug/app-debug.apk',
            '/connectedhomeip/out/android-x64-chip-tool-coverage/outputs/apk/debug/app-debug.apk',
            f'{CHIP_REPO_STR}/out/android-x64-chip-tool/outputs/apk/debug/app-debug.apk',
            '/connectedhomeip/out/android-x64-chip-tool/outputs/apk/debug/app-debug.apk',
            '/tmp/CHIPTool.apk',
        )
        for cand in apk_candidates:
            chk = self.execute_device_cmd(req_device_id, f'test -f {shlex.quote(cand)}')
            if isinstance(chk, dict) and str(chk.get('return_code')) == '0':
                return cand
        return None

    def _install_chiptool_apk(self, req_device_id: str) -> None:
        self._stage_chiptool_apk_if_needed(req_device_id)
        apk_target = self._find_chiptool_apk(req_device_id)
        self.assertTrue(bool(apk_target), f'CHIPTool APK not found on {req_device_id}')
        self.run_checked_device_cmd(
            req_device_id,
            f'adb install -r -g {shlex.quote(apk_target)}',
            'adb install CHIPTool APK',
        )
        for perm in CHIPTOOL_PERMISSIONS:
            self.execute_device_cmd(req_device_id, f'adb shell pm grant com.google.chip.chiptool {shlex.quote(perm)}')

    def _resolve_virtual_bt_gateway(self, req_device_id: str, hci_port: int) -> str:
        gw_ip = _parse_default_gateway_ip(self._cmd_output_str(self.execute_device_cmd(req_device_id, 'ip route')))
        relay_chk = self.execute_device_cmd(
            req_device_id, 'test -S /dev/virtual_bt/shared_hci.sock -a -f /dev/virtual_bt/bin/bt_tcp_to_unix_relay.py'
        )
        if isinstance(relay_chk, dict) and str(relay_chk.get('return_code')) == '0':
            relay_cmd = (
                'sh -c "pkill -9 -f \\"[b]t_tcp_to_unix_relay.py\\" || true; '
                f'python3 /dev/virtual_bt/bin/bt_tcp_to_unix_relay.py {int(hci_port)} '
                '/dev/virtual_bt/shared_hci.sock >/dev/null 2>&1 &"'
            )
            self.execute_device_cmd(req_device_id, relay_cmd)
            time.sleep(0.2)
            return '10.0.2.2'
        return gw_ip

    def _setup_virtual_bt_pty_bridge(self, req_device_id: str) -> None:
        cirque_pty = f'{CHIP_REPO_STR}/third_party/cirque/repo/cirque/virtual_bt/android/pty_bridge'
        push_inner = (
            'adb push /opt/virtual_bt_android/pty_bridge /data/local/tmp/pty_bridge '
            f'|| adb push {shlex.quote(cirque_pty)} /data/local/tmp/pty_bridge'
        )
        self.run_checked_device_cmd(
            req_device_id,
            f'sh -c {shlex.quote(push_inner)}',
            'adb push pty_bridge',
        )
        self.run_checked_device_cmd(
            req_device_id,
            'adb shell chmod 755 /data/local/tmp/pty_bridge',
            'chmod pty_bridge',
        )
        bt_info = self.query_api('virtual_bt_info')
        hci_port = int(bt_info.get('hci_port', 23458)) if isinstance(bt_info, dict) else 23458
        gw_ip = self._resolve_virtual_bt_gateway(req_device_id, hci_port)
        gw_ip_q = shlex.quote(str(gw_ip))
        pin_cmd = (
            f'ip route replace {gw_ip_q}/32 via 10.0.2.2 dev eth0 2>/dev/null || true; '
            f'ip rule add to {gw_ip_q}/32 lookup main pref 100 2>/dev/null || true'
        )
        self.execute_device_cmd(req_device_id, f'adb shell {shlex.quote(pin_cmd)}')
        self.execute_device_cmd(req_device_id, 'adb shell killall pty_bridge 2>/dev/null || true')
        pty_launch = (
            f'/data/local/tmp/pty_bridge /dev/bluetooth0 {gw_ip_q} {hci_port} '
            'android_hci0 > /data/local/tmp/pty_bridge.log 2>&1 &'
        )
        self.execute_device_cmd(req_device_id, f'adb shell {shlex.quote(pty_launch)}')
        time.sleep(2.0)
        self.execute_device_cmd(req_device_id, 'adb shell chmod 666 /dev/bluetooth0 /dev/pts/* 2>/dev/null || true')
        self.execute_device_cmd(
            req_device_id,
            'adb shell "killall bt_vhci_forwarder android.hardware.bluetooth-service.default 2>/dev/null || true;'
            ' cmd bluetooth_manager enable 2>/dev/null || true"',
        )
        time.sleep(2.0)

    def _setup_guest_wifi_dhcp(self, req_device_id: str) -> None:
        self.execute_device_cmd(req_device_id, 'adb shell su root killall dhcpclient 2>/dev/null || true')
        self.execute_device_cmd(req_device_id, 'adb shell su root ip link set dev wlan0 up')
        self.execute_device_cmd(
            req_device_id,
            'adb shell "su root nohup /vendor/bin/dhcpclient -i wlan0 >/dev/null 2>&1 </dev/null &"',
        )
        time.sleep(3.0)

    def _configure_post_boot_guest_routes(self, req_device_id: str) -> None:
        del req_device_id

    def _setup_android_emulator_node(
        self, req_device_id: str, boot_timeout_sec: float = DEFAULT_BOOT_TIMEOUT_SEC
    ) -> None:
        if self._try_rest_emulator_init(req_device_id, boot_timeout_sec):
            self._configure_emulator_logcat_buffer(req_device_id)
            self._suppress_gms_background_ble_scanning(req_device_id)
            self._configure_chiptool_test_settings(req_device_id)
            return
        self._boot_emulator_container_fallback(req_device_id, boot_timeout_sec)
        self._configure_emulator_logcat_buffer(req_device_id)
        self._suppress_gms_background_ble_scanning(req_device_id)
        self._configure_chiptool_test_settings(req_device_id)
        self._install_chiptool_apk(req_device_id)
        self._setup_virtual_bt_pty_bridge(req_device_id)
        self._setup_guest_wifi_dhcp(req_device_id)
        self._configure_post_boot_guest_routes(req_device_id)

    def _poll_commissioning_logcat(
        self, req_device_id: str, timeout_sec: float = ANDROID_COMMISSION_TIMEOUT_SEC
    ) -> bool:
        self._commissioning_marker_observed = False
        self._commissioning_error_observed = None
        deadline = time.monotonic() + timeout_sec
        while time.monotonic() < deadline:
            out = self._cmd_output_str(self.execute_device_cmd(req_device_id, COMMISSION_LOGCAT_POLL_CMD))
            err = find_nonzero_commissioning_error(out)
            if err is not None:
                self._commissioning_error_observed = err
                return False
            if has_commissioning_complete_marker(out):
                self._commissioning_marker_observed = True
                return True
            time.sleep(1.0)
        return False

    def _dump_ui_xml(self, req_device_id: str) -> str:
        return self._cmd_output_str(self.execute_device_cmd(req_device_id, UI_DUMP_CMD))

    def _dismiss_post_commissioning_dialog_if_shown(self, req_device_id: str) -> None:
        # UI-driven commissioning launched without show_post_commissioning_dialog=false leaves a
        # non-cancelable dialog that would swallow the OnOff cluster taps.
        center = find_post_commissioning_skip_center(self._dump_ui_xml(req_device_id))
        if center is None:
            return
        self.logger.info('Dismissing CHIPTool post-commissioning dialog')
        self.execute_device_cmd(req_device_id, f'adb shell input tap {center[0]} {center[1]}')
        time.sleep(1.0)

    def _isolate_eth0(self, device_id: str) -> None:
        self.run_checked_device_cmd(
            device_id,
            'sh -c "ip addr flush dev eth0 && ip link set eth0 down"',
            f'eth0 isolation on {device_id}',
        )

    def _assert_eth0_isolated(self, device_ids: Sequence[str]) -> None:
        for device_id in device_ids:
            addr_res = self.run_checked_device_cmd(
                device_id,
                'ip -o addr show dev eth0',
                f'eth0 address check on {device_id}',
            )
            addr_out = self._cmd_output_str(addr_res).strip()
            self.assertEqual(addr_out, '', f'eth0 unexpectedly has addresses on {device_id}: {addr_out}')
            flags_res = self.run_checked_device_cmd(
                device_id,
                'cat /sys/class/net/eth0/flags',
                f'eth0 flags check on {device_id}',
            )
            flags_out = self._cmd_output_str(flags_res).strip()
            self.assertTrue(bool(flags_out), f'eth0 flags output was empty on {device_id}')
            self.assertTrue(
                (int(flags_out, 0) & 0x1) == 0,
                f'eth0 is unexpectedly UP on {device_id} (flags={flags_out})',
            )

    def _wait_for_onoff_cluster_tap_target(
        self, req_device_id: str, timeout_sec: float, poll_interval_sec: float
    ) -> tuple[int, int] | None:
        interval = max(poll_interval_sec, 0.05)
        deadline = time.monotonic() + max(timeout_sec, 0.0)
        while True:
            visible, center = _resolve_onoff_cluster_tap_target(self._dump_ui_xml(req_device_id))
            if visible:
                return center
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            time.sleep(min(interval, remaining))
        if self.logger is not None:
            self.logger.warning(
                'Timed out waiting %.1fs for CHIPTool On/Off cluster button on %s; using fallback tap',
                timeout_sec,
                req_device_id,
            )
        return None

    def _open_chiptool_onoff_cluster(
        self,
        req_device_id: str,
        timeout_sec: float = ONOFF_CLUSTER_READY_TIMEOUT_SEC,
        poll_interval_sec: float = ONOFF_CLUSTER_POLL_INTERVAL_SEC,
    ) -> None:
        time.sleep(2.0)
        visible, center = _resolve_onoff_cluster_tap_target(self._dump_ui_xml(req_device_id))
        if not visible:
            start_cmd = (
                'adb shell am start --activity-clear-top --activity-single-top'
                ' -a com.google.chip.chiptool.action.RESET_TO_HOME'
                ' -n com.google.chip.chiptool/.CHIPToolActivity'
            )
            self.execute_device_cmd(req_device_id, start_cmd)
            center = self._wait_for_onoff_cluster_tap_target(req_device_id, timeout_sec, poll_interval_sec)
        tap_x, tap_y = center if center is not None else ONOFF_CLUSTER_FALLBACK_COORDS
        self.execute_device_cmd(req_device_id, f'adb shell input tap {tap_x} {tap_y}')
        time.sleep(2.0)

    def _resolve_onoff_button_centers(self, req_device_id: str) -> tuple[tuple[int, int], tuple[int, int]]:
        """Resolves CHIPTool On/Off Toggle and Read tap centers by resource-id.

        Falls back to Pixel 6 coordinates (with a warning) only when the UI dump does not expose
        the buttons, so layout or font-scale changes surface in the log instead of silently
        tapping the wrong widget.
        """
        ui_xml = self._dump_ui_xml(req_device_id)
        toggle_center = find_resource_id_center(ui_xml, ONOFF_TOGGLE_RESOURCE_ID)
        read_center = find_resource_id_center(ui_xml, ONOFF_READ_RESOURCE_ID)
        if (toggle_center is None or read_center is None) and self.logger is not None:
            self.logger.warning(
                'CHIPTool On/Off buttons not found by resource-id on %s (toggle=%s, read=%s); '
                'using fallback taps',
                req_device_id,
                toggle_center,
                read_center,
            )
        return (
            toggle_center or ONOFF_TOGGLE_FALLBACK_COORDS,
            read_center or ONOFF_READ_FALLBACK_COORDS,
        )

    def _probe_onoff_true_after_ambiguous_toggle(
        self, req_device_id: str, logcat_cmd: str, read_center: tuple[int, int]
    ) -> bool | None:
        before_out = self._cmd_output_str(self.execute_device_cmd(req_device_id, logcat_cmd))
        self.execute_device_cmd(req_device_id, f'adb shell input tap {read_center[0]} {read_center[1]}')
        for _ in range(5):
            time.sleep(2.0)
            probe_out = self._cmd_output_str(self.execute_device_cmd(req_device_id, logcat_cmd))
            val = latest_onoff_value(_extract_logcat_delta(before_out, probe_out))
            if val is not None:
                return val
        return None

    def _tap_toggle_and_wait(
        self, req_device_id: str, logcat_cmd: str, before_out: str, toggle_center: tuple[int, int]
    ) -> None:
        self.execute_device_cmd(req_device_id, f'adb shell input tap {toggle_center[0]} {toggle_center[1]}')
        for _ in range(5):
            time.sleep(2.0)
            toggle_log = self._cmd_output_str(self.execute_device_cmd(req_device_id, logcat_cmd))
            if TOGGLE_SUCCESS_RE.search(_extract_logcat_delta(before_out, toggle_log)):
                return

    def _run_ui_toggle_and_read_steps(
        self, req_device_id: str, skip_toggle: bool, check_state_before_toggle: bool
    ) -> ToggleReadResult:
        logcat_cmd = self.ONOFF_LOGCAT_CMD
        self._open_chiptool_onoff_cluster(req_device_id)
        toggle_center, read_center = self._resolve_onoff_button_centers(req_device_id)
        if not skip_toggle and check_state_before_toggle:
            probed = self._probe_onoff_true_after_ambiguous_toggle(req_device_id, logcat_cmd, read_center)
            if probed is True:
                return ToggleReadResult(toggle_ok=True, read_ok=True)
            if probed is None:
                return ToggleReadResult(toggle_ok=False, read_ok=False)
        before_out = self._cmd_output_str(self.execute_device_cmd(req_device_id, logcat_cmd))
        if not skip_toggle:
            self._tap_toggle_and_wait(req_device_id, logcat_cmd, before_out, toggle_center)
        self.execute_device_cmd(req_device_id, f'adb shell input tap {read_center[0]} {read_center[1]}')
        result = ToggleReadResult(
            toggle_ok=skip_toggle,
            read_ok=False,
        )
        for _ in range(5):
            time.sleep(2.0)
            logcat_out = self._cmd_output_str(self.execute_device_cmd(req_device_id, logcat_cmd))
            delta_out = _extract_logcat_delta(before_out, logcat_out)
            parsed = parse_toggle_read_logcat(delta_out, require_toggle=not skip_toggle)
            result = ToggleReadResult(
                toggle_ok=True if skip_toggle else parsed.toggle_ok,
                read_ok=parsed.read_ok,
            )
            if result.toggle_ok and result.read_ok:
                return result
        return result

    def _trigger_ui_toggle_and_read(
        self,
        req_device_id: str,
        *,
        skip_toggle: bool = False,
        check_state_before_toggle: bool = False,
        record_video: bool = True,
    ) -> ToggleReadResult:
        started_rec = self._start_ui_video(req_device_id, '3_onoff_cluster_toggle_read.mp4') if record_video else False
        try:
            return self._run_ui_toggle_and_read_steps(req_device_id, skip_toggle, check_state_before_toggle)
        finally:
            if started_rec:
                self._stop_ui_video(req_device_id)

    def _try_rest_onoff_toggle(self, req_device_id: str) -> tuple[bool, bool]:
        try:
            res = self.query_api(
                'toggle_chiptool',
                [self.home_id, req_device_id],
                params={'timeout': 30.0},
                timeout=min(REQUEST_TIMEOUT_SEC, 60.0),
            )
            if isinstance(res, dict) and res.get('status') == 'success':
                return True, False
            return False, True
        except Exception as exc:
            self.logger.warning('REST toggle_chiptool endpoint failed: %s', exc)
            if self._is_rest_endpoint_not_found(exc):
                return False, False
            if isinstance(exc, (requests.exceptions.Timeout, TimeoutError)) or self._is_read_timeout_conn_exc(exc):
                return False, True
            if isinstance(exc, (requests.exceptions.ConnectionError, ConnectionRefusedError)):
                return False, False
            return False, True

    def _try_rest_onoff_read(self, req_device_id: str) -> bool:
        try:
            res = self.query_api(
                'read_chiptool',
                [self.home_id, req_device_id],
                params={'timeout': 30.0},
                timeout=min(REQUEST_TIMEOUT_SEC, 60.0),
            )
            return (
                isinstance(res, dict)
                and res.get('status') == 'success'
                and str(res.get('value', '')).strip().lower() in ('true', '1')
            )
        except Exception as exc:
            self.logger.warning('REST read_chiptool endpoint failed: %s; retrying Read via UI', exc)
            return False

    def _interact_onoff_with_ui_fallback(self, req_device_id: str) -> ToggleReadResult:
        self._start_ui_video(req_device_id, '3_onoff_cluster_toggle_read.mp4')
        try:
            self._dismiss_post_commissioning_dialog_if_shown(req_device_id)
            toggle_ok, toggle_ambiguous = self._try_rest_onoff_toggle(req_device_id)
            read_ok = self._try_rest_onoff_read(req_device_id) if toggle_ok else False
            if not (toggle_ok and read_ok):
                probe = toggle_ambiguous and not toggle_ok
                ui_res = self._trigger_ui_toggle_and_read(
                    req_device_id,
                    skip_toggle=toggle_ok,
                    check_state_before_toggle=probe,
                    record_video=False,
                )
                toggle_ok = toggle_ok or ui_res.toggle_ok
                read_ok = read_ok or ui_res.read_ok
        finally:
            self._stop_ui_video(req_device_id)
        return ToggleReadResult(
            toggle_ok=toggle_ok,
            read_ok=read_ok,
        )

    def _assert_chiptool_logcat_oracles(
        self, req_device_id: str, interaction: CommissioningInteractionResult, logcat_cmd: str | None = None
    ) -> None:
        logcat_out = self._cmd_output_str(
            self.run_checked_device_cmd(
                req_device_id,
                logcat_cmd or self.ONOFF_LOGCAT_CMD,
                'CHIPTool logcat oracle read',
            )
        )
        self.logger.info('===== Android Logcat Snippet =====\n%s', logcat_out[-3000:])
        self.assertTrue(interaction.commissioned, 'Commissioning did not succeed')
        self.assertTrue(interaction.toggled, 'Toggle command was not observed in logcat')
        self.assertTrue(interaction.read_verified, 'Read command was not observed in logcat')
        self.assertTrue(
            interaction.commissioning_error_observed is None,
            'Commissioning logcat probe observed a non-zero errorCode: '
            f'{interaction.commissioning_error_observed}',
        )
        nonzero_err = find_nonzero_commissioning_error(logcat_out)
        self.assertTrue(nonzero_err is None, f'onCommissioningComplete returned a non-zero errorCode: {nonzero_err}')
        self.assertTrue(
            interaction.commissioning_marker_observed or has_commissioning_complete_marker(logcat_out),
            'CHIPTool logcat missing positive zero-code commissioning completion marker',
        )

    def _assert_emulator_radio_path(self, req_device_id: str) -> None:
        ps_out = self._cmd_output_str(self.execute_device_cmd(req_device_id, 'ps -ef'))
        emu_lines = [line for line in ps_out.splitlines() if '-avd Pixel_6_API_34' in line and 'emulator' in line]
        self.assertTrue(bool(emu_lines), 'No running Android emulator process found in container')
        self.assertTrue('-feature -BluetoothEmulation' in emu_lines[0], 'Emulator built-in Bluetooth emulation is not disabled')
        self.assertTrue('-feature -WiFiPacketStream' in emu_lines[0], 'Emulator Wi-Fi packet streamer is not disabled')
        self.assertTrue('-wifi-tap cirque_tap0' in emu_lines[0], 'Emulator Wi-Fi is not bridged onto cirque_tap0')
