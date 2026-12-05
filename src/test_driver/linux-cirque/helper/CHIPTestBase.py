# Lint as: python3
"""
Copyright (c) 2020 Project CHIP Authors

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
import ipaddress
import json
import os
import re
import shlex
import signal
import sys
import time
import traceback
from collections.abc import Mapping
from enum import IntEnum
from urllib.parse import urljoin

import requests
import urllib3

# Upper bound for a single request to the Cirque service. Generous enough for
# the controller scripts run through device_cmd, but avoids hanging forever if
# the service stops responding.
REQUEST_TIMEOUT_SEC = 600
# Bounded total teardown budget after SIGTERM so log collection and
# destroy_home finish before cirque_tests.sh's --kill-after=30s sends SIGKILL.
CLEANUP_TOTAL_TIMEOUT_SEC = 25
# Minimum time reserved within CLEANUP_TOTAL_TIMEOUT_SEC for destroy_home().
DESTROY_HOME_TIMEOUT_SEC = 10


def gdb_prefix(gdb_cmd: str) -> str:
    """Returns gdb_cmd with a trailing space unless CIRQUE_COVERAGE=1."""
    return "" if os.environ.get("CIRQUE_COVERAGE") == "1" else f"{gdb_cmd} "


class _RequestDeadlineExceeded(requests.exceptions.Timeout):
    """Raised when an HTTP request exceeds its wall-clock deadline."""


class TestResult(IntEnum):
    OK = 0
    TEST_FAILURE = 1
    SYSTEM_FAILURE = 2


class _TestTerminated(BaseException):
    """Raised on SIGTERM so run_test() can flush logs and destroy its home."""


'''
CHIPVirtualHome is a base class for single home tests
child classes should implement:
- setup()
- test_routine()
- tear_down()
'''


class CHIPVirtualHome:
    def __init__(self, cirque_url, device_config: Mapping[str, dict]):
        self.home_id = None
        self.logger = None
        self.cirque_url = cirque_url
        self.device_config = device_config
        self.device_ids = []
        self.devices = []
        self.non_ap_devices = []
        self.thread_devices = []
        self.ap_devices = []
        self._cleanup_deadline = None

        for device in device_config.values():
            if device.get("base_image", "@default") == "@default":
                device["base_image"] = self.default_base_image

    # The entrance of the whole test
    def run_test(self, save_logs=True):
        self._cleanup_deadline = None

        def _handle_sigterm(signum, frame):
            if self._cleanup_deadline is None:
                self._cleanup_deadline = time.monotonic() + CLEANUP_TOTAL_TIMEOUT_SEC
            raise _TestTerminated

        prev_sigterm = signal.signal(signal.SIGTERM, _handle_sigterm)
        try:
            test_ret, terminated = self._run_test_body(save_logs)
        finally:
            signal.signal(signal.SIGTERM, prev_sigterm)
            self._cleanup_deadline = None
        if terminated:
            raise SystemExit(143)
        return test_ret

    def _run_test_body(self, save_logs):
        test_ret = TestResult.OK
        terminated = False
        try:
            self.setup()
            self.test_routine()
        except AssertionError:
            # AssertionError is thrown in self.assertXxx function
            test_ret = TestResult.TEST_FAILURE
            traceback.print_exc(file=sys.stderr)
        except _TestTerminated:
            terminated = True
            if self.logger is not None:
                self.logger.error("Received SIGTERM; saving logs and destroying home")
        except Exception:
            # Other errors indicate a failure in system.
            test_ret = TestResult.SYSTEM_FAILURE
            traceback.print_exc(file=sys.stderr)
        if save_logs:
            try:
                logs_deadline = (
                    self._cleanup_deadline - DESTROY_HOME_TIMEOUT_SEC
                    if self._cleanup_deadline is not None
                    else None
                )
                self.save_device_logs(timeout=REQUEST_TIMEOUT_SEC, deadline=logs_deadline)
            except _TestTerminated:
                terminated = True
            except Exception:
                test_ret = TestResult.SYSTEM_FAILURE
                traceback.print_exc(file=sys.stderr)
        try:
            if self._cleanup_deadline is not None:
                destroy_timeout = max(1.0, self._cleanup_deadline - time.monotonic())
                self.destroy_home(timeout=destroy_timeout, deadline=self._cleanup_deadline)
            else:
                self.destroy_home(timeout=REQUEST_TIMEOUT_SEC)
        except _TestTerminated:
            terminated = True
        except requests.exceptions.RequestException:
            test_ret = TestResult.SYSTEM_FAILURE
            traceback.print_exc(file=sys.stderr)
        return test_ret, terminated

    @staticmethod
    def _is_read_timeout_connection_error(exc: requests.exceptions.ConnectionError) -> bool:
        timeout_types = (urllib3.exceptions.ReadTimeoutError, TimeoutError)
        if any(isinstance(arg, timeout_types) for arg in getattr(exc, "args", ())):
            return True
        return any(
            isinstance(getattr(exc, attr, None), timeout_types)
            for attr in ("__context__", "__cause__")
        )

    @staticmethod
    def _set_stream_socket_timeout(resp, timeout_sec: float) -> None:
        raw = getattr(getattr(getattr(resp.raw, "_fp", None), "fp", None), "raw", None)
        sock = getattr(raw, "_sock", None)
        if sock is not None:
            sock.settimeout(timeout_sec)

    @staticmethod
    def _read_response_chunk_fallback(raw) -> bytes:
        try:
            return raw.read(65536, decode_content=True)
        except TypeError:
            return raw.read(65536)

    @staticmethod
    def _read_response_chunk(raw) -> bytes:
        if hasattr(raw, "read1"):
            try:
                return raw.read1(65536, decode_content=True)
            except TypeError:
                # Fall through to raw.read() for streams without decode_content on read1.
                return CHIPVirtualHome._read_response_chunk_fallback(raw)
        return CHIPVirtualHome._read_response_chunk_fallback(raw)

    def query_api(self, end_point, args=[], binary=False, timeout=REQUEST_TIMEOUT_SEC, deadline=None, params=None):
        url = self._build_request_url(end_point, args)
        now = time.monotonic()
        effective_deadline = now + timeout
        if deadline is not None:
            effective_deadline = min(effective_deadline, deadline)
        remaining = effective_deadline - now
        if remaining <= 0:
            raise _RequestDeadlineExceeded(f"Request to {url} exceeded deadline")

        chunks = []
        try:
            with requests.get(url, params=params, timeout=remaining, stream=True) as ret:
                if getattr(ret, "status_code", None) == 404:
                    ret.raise_for_status()
                while True:
                    left = effective_deadline - time.monotonic()
                    if left <= 0:
                        raise _RequestDeadlineExceeded(f"Request to {url} exceeded deadline")
                    self._set_stream_socket_timeout(ret, max(0.001, left))
                    try:
                        chunk = self._read_response_chunk(ret.raw)
                    except (urllib3.exceptions.ReadTimeoutError, TimeoutError) as exc:
                        raise _RequestDeadlineExceeded(str(exc)) from exc
                    except urllib3.exceptions.ProtocolError as exc:
                        raise requests.exceptions.ChunkedEncodingError(exc) from exc
                    if not chunk:
                        break
                    chunks.append(chunk)
                    if getattr(ret.raw, "closed", False) or (
                        hasattr(ret.raw, "isclosed") and ret.raw.isclosed()
                    ):
                        break
                    if time.monotonic() >= effective_deadline:
                        raise _RequestDeadlineExceeded(f"Request to {url} exceeded deadline")
        except requests.exceptions.ConnectionError as exc:
            if self._is_read_timeout_connection_error(exc):
                raise _RequestDeadlineExceeded(str(exc)) from exc
            raise

        content = b"".join(chunks)
        if binary:
            return content
        try:
            return json.loads(content)
        except json.JSONDecodeError as exc:
            raise requests.exceptions.JSONDecodeError(exc.msg, exc.doc, exc.pos) from exc

    def execute_device_cmd(self, device_id: str, cmd: str, stream: bool = False, *, check: bool = False,
                           check_description: str | None = None, log_output: bool = True,
                           timeout: float | None = None) -> dict | requests.Response:
        """Execute a device command, optionally requiring a successful exit status."""
        if stream and check:
            raise ValueError("Exit status checking requires a non-streaming command")
        if (
            os.environ.get("CIRQUE_COVERAGE") == "1"
            and os.environ.get("GITHUB_ACTION_RUN") == "1"
            and "GCOV_PREFIX=" not in cmd
        ):
            repo_dir = os.environ.get("REPO_DIR") or os.path.abspath(
                os.path.join(os.path.dirname(__file__), "../../../..")
            )
            if not repo_dir.startswith("/__w/") and os.path.isdir(os.path.join(repo_dir, "out/debug")):
                gcov_env = f"env GCOV_PREFIX={shlex.quote(repo_dir)} GCOV_PREFIX_STRIP=3 "
                if "CHIPCirqueDaemon.py -- run " in cmd:
                    cmd = cmd.replace(
                        "CHIPCirqueDaemon.py -- run ",
                        f"CHIPCirqueDaemon.py -- run {gcov_env}",
                        1,
                    )
                elif any(tok in cmd for tok in (repo_dir, "out/debug", "python3", "chip-")):
                    cmd = f"{gcov_env}{cmd}"
        self.logger.info("device: %s exec: %s", self.get_device_pretty_id(device_id), cmd)
        req_timeout = REQUEST_TIMEOUT_SEC if timeout is None else timeout
        ret = requests.get(self._build_request_url('device_cmd', [self.home_id, device_id, cmd]),
                           params={'stream': stream},
                           stream=stream,
                           # A streamed response is read by the caller for as long as it needs.
                           timeout=(req_timeout, None) if stream else req_timeout)
        if stream:
            return ret

        ret_struct = ret.json()
        command_ret_code = ret_struct.get('return_code', None)
        if command_ret_code is None:
            # could be 0
            self.logger.error("cannot get command return code")
            raise Exception("cannot get command return code")
        self.logger.info("command return code: %s", ret_struct.get('return_code', 'Unknown'))
        command_output = ret_struct.get('output', None)
        if command_output is None:
            # could be empty string
            self.logger.error("cannot get command output")
            raise Exception("cannot get command output")
        if log_output:
            self.logger.info("command output: \n%s", command_output)
        else:
            self.logger.info("command output: <%d bytes omitted>", len(command_output))
        if check:
            label = check_description if check_description is not None else f"Command {cmd!r}"
            self.assertEqual(
                int(command_ret_code),
                0,
                f"{label} failed on {self.get_device_pretty_id(device_id)} "
                f"(return_code={command_ret_code}): {command_output}",
            )
        return ret_struct

    def run_checked_device_cmd(self, device_id, command, description):
        return self.execute_device_cmd(device_id, command, check=True, check_description=description)

    def sequenceMatch(self, string, patterns):
        last_find = 0
        for s in patterns:
            self.logger.info('Finding string: "%s"', s)
            this_find = string.find(s, last_find)
            if this_find < 0:
                self.logger.info('Not found')
                return False
            self.logger.info("Found at index=%s", this_find)
            last_find = this_find + len(s)
        return True

    def reset_thread_devices(self, devices: list[str] | str):
        """
        Reset device's thread settings and verify state.
        """
        if isinstance(devices, str):
            devices = [devices]
        for device_id in devices:
            # Wait for otbr-agent and CHIP server start
            self.assertTrue(self.wait_for_device_output(
                device_id, "Thread interface: wpan0", 10))
            self.assertTrue(self.wait_for_device_output(
                device_id, "[SVR] Server Listening...", 15))
            # Clear default Thread network commissioning data
            self.logger.info("Resetting thread network on %s", self.get_device_pretty_id(device_id))
            self.execute_device_cmd(device_id, 'ot-ctl factoryreset')
            self.check_device_thread_state(
                device_id=device_id, expected_role="disabled", timeout=10)

    def check_device_thread_state(self, device_id, expected_role, timeout):
        if isinstance(expected_role, str):
            expected_role = [expected_role]
        self.logger.info("Waiting for expected role. %s: %s", self.get_device_pretty_id(device_id), expected_role)
        start = time.time()
        while time.time() < (start + timeout):
            reply = self.execute_device_cmd(device_id, 'ot-ctl state')
            if reply['output'].split()[0] in expected_role:
                return
            time.sleep(0.5)

        self.logger.error("Device %s does not reach expected role", self.get_device_pretty_id(device_id))
        raise AssertionError

    def form_thread_network(self, device_id: str, expected_role: str | list[str], timeout: int = 15,
                            dataset: str = ""):
        """
        Start Thread Network with provided dataset. If dataset is not provided then default will be set.
        Function that will be also verifying if device start in expected role.
        """
        if not dataset:
            dataset = "0e080000000000010000" + \
                      "000300000c" + \
                      "35060004001fffe0" + \
                      "0208fedcba9876543210" + \
                      "0708fd00000000001234" + \
                      "0510ffeeddccbbaa99887766554433221100" + \
                      "030e54657374696e674e6574776f726b" + \
                      "0102d252" + \
                      "041081cb3b2efa781cc778397497ff520fa50c0302a0ff"

        ot_init_commands = [
            "ot-ctl thread stop",
            "ot-ctl ifconfig down",
            f"ot-ctl dataset set active {dataset}",
            "ot-ctl ifconfig up",
            "ot-ctl thread start",
            "ot-ctl dataset active",
        ]
        self.logger.info("Setting Thread dataset for %s: %s", self.get_device_pretty_id(device_id), dataset)
        for cmd in ot_init_commands:
            self.execute_device_cmd(device_id, cmd)
        self.check_device_thread_state(
            device_id=device_id, expected_role=expected_role, timeout=timeout)

    def connect_to_thread_network(self):
        '''
        The dataset in this function is used to replace the default dataset generated by openthread.
        When the test writer is calling this function to setup a thread network, it means they just
        want a working IPv6 network or a working thread network and don't care about the detail of
        this network.
        '''
        self.logger.info("Running commands to form default Thread network")
        for device in self.thread_devices:
            self.wait_for_device_output(
                device['id'], "Border router agent started.", 5)

        otInitCommands = [
            "ot-ctl thread stop",
            "ot-ctl ifconfig down",
            ("ot-ctl dataset set active 0e080000000000010000000300000d35060004001fffe00208d"
             "ead00beef00cafe0708fd01234567890abc051000112233445566778899aabbccddeeff030a4f"
             "70656e546872656164010212340410ad463152f9622c7297ec6c6c543a63e70c0302a0ff"),
            "ot-ctl ifconfig up",
            "ot-ctl thread start",
            "ot-ctl dataset active",  # Emit
        ]
        for device in self.thread_devices:
            # Set default openthread provisioning
            for cmd in otInitCommands:
                self.execute_device_cmd(device['id'], cmd)
        self.logger.info("Waiting for Thread network to be formed...")
        threadNetworkFormed = False
        for i in range(30):
            roles = []
            for device in self.thread_devices:
                # We can only check the status of ot-agent by query its state.
                reply = self.execute_device_cmd(device['id'], 'ot-ctl state')
                roles.append(reply['output'].split()[0])
            threadNetworkFormed = (roles.count('leader') == 1) and (roles.count(
                'leader') + roles.count('router') + roles.count('child') == len(self.thread_devices))
            if threadNetworkFormed:
                break
            time.sleep(1)
        self.assertTrue(threadNetworkFormed)
        self.logger.info("Thread network formed")

    def enable_wifi_on_device(self):
        ssid, psk = self.query_api('wifi_ssid_psk', [self.home_id])

        self.logger.info("wifi ap ssid: %s, psk: %s", ssid, psk)

        for device in self.non_ap_devices:
            self.logger.info("device: %s connecting to desired ssid: %s", self.get_device_pretty_id(device['id']), ssid)
            self.write_psk_to_wpa_supplicant_config(device['id'], ssid, psk)
            self.kill_existing_wpa_supplicant(device['id'])
            self.start_wpa_supplicant(device['id'])
        time.sleep(5)

    def get_device_thread_ip(self, device_id):
        ret = self.execute_device_cmd(device_id, 'ot-ctl ipaddr')
        ipaddr_list = ret["output"].splitlines()
        for ipstr in ipaddr_list:
            try:
                self.logger.info("device: %s thread ip: %s", self.get_device_pretty_id(device_id), ipstr)
                ipaddr = ipaddress.ip_address(ipstr)
                if ipaddr.is_link_local:
                    continue
                if not ipaddr.is_private:
                    continue
                if re.match(("fd[0-9a-f]{2}:[0-9a-f]{4}:[0-9a-f]"
                             "{4}:[0-9a-f]{4}:0000:00ff:fe00:[0-9a-f]{4}"), ipaddr.exploded) is not None:
                    continue
                self.logger.info("Get Mesh-Local EID: %s", ipstr)
                return str(ipaddr)
            except ValueError:
                # Since we are using ot-ctl, which is a command line interface and it will append 'Done' to end of output
                pass
        return None

    def get_device_log(self, device_id, timeout=REQUEST_TIMEOUT_SEC, deadline=None):
        return self.query_api(
            'device_log',
            [self.home_id, device_id],
            binary=True,
            timeout=timeout,
            deadline=deadline,
        )

    def wait_for_device_output(self, device_id, pattern, timeout=1):
        due = time.monotonic() + timeout
        while True:
            remaining = due - time.monotonic()
            if remaining <= 0:
                break
            try:
                log_bytes = self.get_device_log(
                    device_id,
                    timeout=min(REQUEST_TIMEOUT_SEC, remaining),
                    deadline=due,
                )
            except requests.exceptions.Timeout:
                break
            if self.sequenceMatch(log_bytes.decode('utf-8', errors='replace'), [pattern]):
                return True
            remaining = due - time.monotonic()
            if remaining > 0:
                time.sleep(min(1, remaining))
            else:
                break
        return False

    def assertTrue(self, exp, note=None):
        '''
        assert{True|False}
        assert(Not)Equal
        python unittest style functions that raise exceptions when condition not met
        '''
        if exp is not True:
            if note:
                self.logger.error(note)
            raise AssertionError

    def assertFalse(self, exp, note=None):
        if exp is not False:
            if note:
                self.logger.error(note)
            raise AssertionError

    def assertEqual(self, val1, val2, note=None):
        if val1 != val2:
            if note:
                self.logger.error(note)
            raise AssertionError

    def assertNotEqual(self, val1, val2, note=None):
        if val1 == val2:
            if note:
                self.logger.error(note)
            raise AssertionError

    def _build_request_url(self, end_point, args=[]):
        if len(args) == 0:
            return urljoin(self.cirque_url, end_point)
        return urljoin(self.cirque_url, "{}/{}".format(end_point, '/'.join([str(argv) for argv in args])))

    def destroy_home(self, timeout=REQUEST_TIMEOUT_SEC, deadline=None):
        if self.home_id is None:
            # setup() failed before a home was created.
            return
        home_id = self.home_id
        self.home_id = None
        if self.logger is not None:
            self.logger.info("destroying home: %s", home_id)
        self.query_api('destroy_home', [home_id], timeout=timeout, deadline=deadline)

    def initialize_home(self):
        # create_home is not idempotent, so it is sent once and not retried.
        home_id = requests.post(
            self._build_request_url('create_home'), json=self.device_config, timeout=REQUEST_TIMEOUT_SEC).json()

        self.logger.info("home id: %s created!", home_id)
        if not home_id:
            raise AssertionError("create_home returned empty home_id")
        # Assign home_id immediately so destroy_home() cleans it up if any
        # subsequent setup verification step fails.
        self.home_id = home_id

        self.assertTrue(home_id in
                        list(self.query_api('get_homes')),
                        "created home_id did not match id from get_homes!!")

        device_types = set()
        created_devices = self.query_api('home_devices', [home_id])

        self.logger.info("home id: %s devices: %s", home_id, json.dumps(created_devices, indent=4, sort_keys=True))

        for device in created_devices.values():
            device_types.add(device['type'])

        wanted_device_types = set()
        for device in self.device_config.values():
            wanted_device_types.add(device['type'])

        self.assertEqual(device_types, wanted_device_types,
                         "created device does not match to device config!!")

        self.device_config = created_devices

        self.device_ids = list(self.device_config)
        self.non_ap_devices = [device for device in self.device_config.values()
                               if device['type'] != 'wifi_ap']
        self.thread_devices = [device for device in self.device_config.values()
                               if device['capability'].get('Thread', None) is not None]
        self.ap_devices = [device for device in self.device_config.values()
                           if device['type'] == 'wifi_ap']

    def _save_thread_network_keys(self, log_dir):
        out_dir = os.environ.get("CIRQUE_PCAP_DIR") or log_dir
        if not out_dir or not os.path.isdir(out_dir):
            return
        candidates = list(getattr(self, "thread_devices", []) or [])
        seen_ids = {d.get("id") for d in candidates if isinstance(d, dict)}
        for dev in getattr(self, "non_ap_devices", []) or []:
            if isinstance(dev, dict) and dev.get("id") not in seen_ids:
                if dev.get("type") == "ThreadBorderRouter" or "Thread" in str(
                    dev.get("capability", "")
                ):
                    candidates.append(dev)
                    seen_ids.add(dev.get("id"))
        if not candidates:
            return
        try:
            from cirque.pcap.thread_keys import (DEFAULT_OT_DATASET_TLVS_HEX, DEFAULT_OT_NETWORK_KEY, THREAD_KEY_FILE,
                                                 parse_ot_ctl_output, write_thread_key_files)
        except ImportError:
            return

        parsed = {}
        for dev in candidates:
            dev_id = dev.get("id") if isinstance(dev, dict) else None
            if not dev_id:
                continue
            try:
                res = self.execute_device_cmd(
                    dev_id,
                    'sh -c "ot-ctl dataset active -x 2>/dev/null; '
                    'ot-ctl dataset active 2>/dev/null; '
                    'ot-ctl networkkey 2>/dev/null"',
                )
                raw_out = res.get("output", "") if isinstance(res, dict) else ""
                info = parse_ot_ctl_output(raw_out)
                if info.get("network_key"):
                    parsed = info
                    break
            except Exception:
                continue

        try:
            if parsed.get("network_key"):
                write_thread_key_files(
                    out_dir,
                    network_key=parsed["network_key"],
                    pan_id=parsed.get("pan_id"),
                    ext_pan_id=parsed.get("ext_pan_id", ""),
                    channel=parsed.get("channel"),
                    dataset_tlvs_hex=parsed.get("dataset_tlvs_hex", ""),
                )
            elif not os.path.exists(os.path.join(out_dir, THREAD_KEY_FILE)):
                write_thread_key_files(
                    out_dir,
                    network_key=DEFAULT_OT_NETWORK_KEY,
                    dataset_tlvs_hex=DEFAULT_OT_DATASET_TLVS_HEX,
                )
        except (OSError, ValueError) as exc:
            if self.logger is not None:
                self.logger.warning("Failed to save Thread network keys: %s", exc)

    def collect_android_coverage(self, device_id: str, packages: tuple[str, ...] | list[str],
                                 deadline: float | None = None) -> None:
        """Broadcasts DUMP_COVERAGE and pulls .ec/.profraw files when CIRQUE_COVERAGE=1."""
        if os.environ.get("CIRQUE_COVERAGE") != "1":
            return
        log_dir = os.environ.get("DEVICE_LOG_DIR")
        if not log_dir:
            return
        os.makedirs(log_dir, exist_ok=True)
        for pkg in packages:
            if deadline is not None and time.monotonic() >= deadline:
                break
            try:
                req_timeout = (
                    max(0.1, deadline - time.monotonic()) if deadline is not None else None
                )
                pm_res = self.execute_device_cmd(
                    device_id, f"adb shell pm path {shlex.quote(pkg)}", timeout=req_timeout
                )
                if not (pm_res.get("output") or "").strip():
                    continue
                if deadline is not None and time.monotonic() >= deadline:
                    break
                req_timeout = (
                    max(0.1, deadline - time.monotonic()) if deadline is not None else None
                )
                self.execute_device_cmd(
                    device_id,
                    f"adb shell am broadcast -a {shlex.quote(pkg)}.DUMP_COVERAGE -p {shlex.quote(pkg)}",
                    timeout=req_timeout,
                )
                if deadline is not None:
                    sleep_time = min(1.0, max(0.0, deadline - time.monotonic()))
                    if sleep_time > 0:
                        time.sleep(sleep_time)
                else:
                    time.sleep(1.0)
                for remote_name in ("coverage.ec", "coverage.profraw"):
                    if deadline is not None and time.monotonic() >= deadline:
                        break
                    req_timeout = (
                        max(0.1, deadline - time.monotonic()) if deadline is not None else None
                    )
                    out_path = os.path.join(log_dir, f"{device_id[:8]}_{pkg}_{remote_name}")
                    cmd = (
                        f"adb shell run-as {shlex.quote(pkg)} test -s files/{remote_name} "
                        f"&& adb exec-out run-as {shlex.quote(pkg)} cat files/{remote_name} | base64"
                    )
                    res = self.execute_device_cmd(
                        device_id,
                        f"sh -c {shlex.quote(cmd)}",
                        log_output=False,
                        timeout=req_timeout,
                    )
                    raw_b64 = (res.get("output") or "").strip()
                    if str(res.get("return_code", "1")) == "0" and raw_b64:
                        data = base64.b64decode(raw_b64)
                        if data:
                            with open(out_path, "wb") as f:
                                f.write(data)
            except Exception as exc:
                if self.logger is not None:
                    self.logger.warning("Android coverage collection failed for %s: %s", pkg, exc)

    def save_device_logs(self, timeout=REQUEST_TIMEOUT_SEC, deadline=None):
        timestamp = int(time.time())
        log_dir = os.environ.get("DEVICE_LOG_DIR")
        if log_dir is not None and not os.path.exists(log_dir):
            os.makedirs(log_dir, exist_ok=True)
        if log_dir is not None and deadline is None:
            self._save_thread_network_keys(log_dir)
            if os.environ.get("CIRQUE_COVERAGE") == "1":
                for device in self.non_ap_devices:
                    if device.get("type") == "android_emulator":
                        self.collect_android_coverage(
                            device["id"],
                            (
                                "com.google.chip.chiptool",
                                "com.matter.tv.server",
                                "com.example.contentapp",
                                "com.chip.casting",
                            ),
                        )

        for device in self.non_ap_devices:
            if deadline is not None and time.monotonic() >= deadline:
                if self.logger is not None:
                    self.logger.warning("Cleanup log deadline reached; skipping remaining device logs")
                break
            try:
                ret_log = self.get_device_log(device['id'], timeout=timeout, deadline=deadline)
            except requests.exceptions.Timeout:
                if deadline is not None:
                    if self.logger is not None:
                        self.logger.warning(
                            "Timed out fetching logs for %s before cleanup deadline; skipping remaining device logs",
                            self.get_device_pretty_id(device['id']),
                        )
                    break
                raise
            # Use this format for easier sort
            f_name = f"{device['type']}-{timestamp}-{device['id'][:8]}.log"
            if self.logger is not None:
                self.logger.debug("device log name: \n%s", f_name)
            with open(os.path.join(log_dir, f_name), 'wb') as fp:
                fp.write(ret_log)

    def start_wpa_supplicant(self, device_id: str) -> dict:
        """Start the station's supplicant with its control socket and D-Bus API."""
        self.logger.info("device: %s: starting wpa_supplicant on device", self.get_device_pretty_id(device_id))

        start_wpa_supplicant_command = "".join(
            ["wpa_supplicant -B -u -i wlan0 ",
             "-c /etc/wpa_supplicant/wpa_supplicant.conf ",
             "-f /var/log/wpa_supplicant.log -t -dd"])

        return self.execute_device_cmd(device_id, start_wpa_supplicant_command, check=True)

    def write_psk_to_wpa_supplicant_config(self, device_id: str, ssid: str, psk: str) -> dict:
        """Append a WPA-PSK network to the station's supplicant configuration."""
        self.logger.info("device: %s: writing ssid, psk to wpa_supplicant config", self.get_device_pretty_id(device_id))

        write_psk_command = (
            f"wpa_passphrase {shlex.quote(ssid)} {shlex.quote(psk)} >> /etc/wpa_supplicant/wpa_supplicant.conf")

        return self.execute_device_cmd(device_id, f"sh -c {shlex.quote(write_psk_command)}", check=True)

    def _live_pids(self, device_id: str, *proc_names: str) -> list[str]:
        """Return PIDs for proc_names that are not zombie (Z) or dead (X).

        BusyBox pidof in Alpine AP containers still reports unreaped zombie PIDs,
        so inspect /proc/<pid>/status directly.
        """
        if not proc_names:
            return []
        ret = self.execute_device_cmd(device_id, f"pidof {shlex.join(proc_names)}")
        pids = [tok for tok in ret["output"].split() if tok.isdigit()]
        if not pids:
            return []
        status_paths = " ".join(f"/proc/{pid}/status" for pid in pids)
        status = self.execute_device_cmd(device_id, f"grep '^State:' /dev/null {status_paths}")
        live = []
        for line in status["output"].splitlines():
            match = re.match(r"^/proc/(\d+)/status:State:\s*(\S)", line)
            if match and match.group(2) not in ("Z", "X"):
                live.append(match.group(1))
        return live

    def _stop_processes(self, device_id: str, *proc_names: str, timeout_s: float = 5.0) -> None:
        """Send SIGTERM to live matching processes and wait until none remain live."""
        pids = self._live_pids(device_id, *proc_names)
        if not pids:
            return
        self.execute_device_cmd(device_id, f"kill {' '.join(pids)}")
        deadline = time.monotonic() + timeout_s
        while True:
            if not self._live_pids(device_id, *proc_names):
                return
            if time.monotonic() >= deadline:
                break
            time.sleep(0.1)
        self.assertTrue(False, f"Processes {proc_names} did not stop on {self.get_device_pretty_id(device_id)}")

    def kill_existing_wpa_supplicant(self, device_id: str) -> None:
        """Stop the existing supplicant and wait for its control socket to disappear."""
        self.logger.info("device: %s: kill existing wpa_supplicant", self.get_device_pretty_id(device_id))

        terminate_cmd = (
            "timeout 5 sh -c '"
            "if test -S /run/wpa_supplicant/wlan0 && wpa_cli -i wlan0 terminate >/dev/null 2>&1; then "
            "while test -S /run/wpa_supplicant/wlan0; do sleep 0.1; done; "
            "exit 0; "
            "fi; exit 1'"
        )
        ret = self.execute_device_cmd(device_id, terminate_cmd)
        if int(ret.get("return_code", -1)) == 0:
            return

        self._stop_processes(device_id, "wpa_supplicant")
        self.execute_device_cmd(
            device_id, "rm -f /run/wpa_supplicant/wlan0 /var/run/wpa_supplicant/wlan0", check=True)

    def wait_for_wifi_network(self, device_id: str, ssid: str, timeout: float = 30) -> None:
        """Wait until the station is associated with the requested SSID."""
        self.logger.info(
            "device: %s: waiting for Wi-Fi connection to ssid=%s",
            self.get_device_pretty_id(device_id), ssid)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            ret = self.execute_device_cmd(device_id, "wpa_cli -i wlan0 status")
            if int(ret.get("return_code", -1)) == 0:
                lines = ret["output"].splitlines()
                if "wpa_state=COMPLETED" in lines and f"ssid={ssid}" in lines:
                    return
            time.sleep(1)
        self.assertTrue(False, f"Device {device_id} failed to connect to Wi-Fi SSID {ssid} within {timeout}s")

    def isolate_wifi_network(self) -> None:
        """Disable every node's Docker Ethernet interface and verify it is down."""
        self.logger.info("Isolating Wi-Fi network: flushing and disabling eth0 across all nodes")
        for device_id in self.device_ids:
            self.execute_device_cmd(device_id, "ip addr flush dev eth0", check=True)
            self.execute_device_cmd(device_id, "ip link set dev eth0 down", check=True)
            ret = self.execute_device_cmd(device_id, "cat /sys/class/net/eth0/flags", check=True)
            self.assertEqual(int(ret["output"].strip(), 16) & 1, 0, f"Ethernet interface is still enabled on {device_id}")

    def write_wifi_kvs(self, device_id: str, ssid: str, psk: str, kvs_path: str) -> None:
        """Seed the Linux DUT's saved Wi-Fi network before starting the application."""
        self.logger.info(
            "device: %s: writing Wi-Fi KVS pre-provision to %s",
            self.get_device_pretty_id(device_id), kvs_path)
        ssid_b64 = base64.b64encode(ssid.encode()).decode()
        psk_b64 = base64.b64encode(psk.encode()).decode()
        kvs_lines = ("[DEFAULT]", f"wifi-ssid={ssid_b64}", f"wifi-pass={psk_b64}")
        cmd = f"printf '%s\\n' {shlex.join(kvs_lines)} > {shlex.quote(kvs_path)}"
        self.execute_device_cmd(device_id, f"sh -c {shlex.quote(cmd)}", check=True)

    def get_device_pretty_name(self, device_id):
        device_obj = self.device_config.get(device_id, None)
        if device_obj is not None:
            return device_obj['type']
        return "<unknown>"

    def get_device_pretty_id(self, device_id):
        return f"{self.get_device_pretty_name(device_id)}({device_id[:8]}...)"

    def get_device_ble_adapter_id(self, device_id):
        """Returns the HCI index (N in hciN) Cirque assigned to the device's Bluetooth capability."""
        return int(self.device_config[device_id]['capability']['Bluetooth']['ble_adapt_id'])

    @property
    def default_base_image(cls):
        return os.environ.get("CHIP_CIRQUE_BASE_IMAGE", "project-chip/chip-cirque-device-base")
