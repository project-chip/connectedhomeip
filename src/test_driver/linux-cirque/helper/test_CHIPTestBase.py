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

import http.server
import json
import logging
import os
import signal
import socket
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

import requests
import urllib3


class _DaemonThreadingHTTPServer(http.server.ThreadingHTTPServer):
    daemon_threads = True


def _make_handler(stop_event: threading.Event, state: dict):
    class _CirqueStubHandler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def do_GET(self):
            state["requests"].append(self.path)

            if self.path.startswith("/fast_json"):
                body = json.dumps({"status": "ok", "count": 2}).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return

            if self.path.startswith("/chunked_json"):
                parts = [b'{"status": ', b'"chunked"}']
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Transfer-Encoding", "chunked")
                self.end_headers()
                for part in parts:
                    self.wfile.write(f"{len(part):x}\r\n".encode("ascii") + part + b"\r\n")
                    self.wfile.flush()
                self.wfile.write(b"0\r\n\r\n")
                self.wfile.flush()
                return

            if self.path.startswith("/non_json"):
                body = b"<html>502 Bad Gateway</html>"
                self.send_response(502)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return

            if self.path.startswith("/device_log/"):
                mode = state.get("log_mode", "fast")
                if mode == "fast":
                    body = b"booting...\nready for action\n"
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return

                if mode == "stalled_headers":
                    stop_event.wait(timeout=state.get("stall_sec", 2.0))
                    return

                if mode == "stalled_body":
                    self.send_response(200)
                    self.send_header("Content-Length", "100")
                    self.end_headers()
                    try:
                        self.wfile.write(b"partial")
                        self.wfile.flush()
                    except OSError:
                        return
                    stop_event.wait(timeout=state.get("stall_sec", 2.0))
                    return

                if mode == "trickle_fixed":
                    total = state.get("trickle_count", 40)
                    interval = state.get("trickle_interval", 0.05)
                    self.send_response(200)
                    self.send_header("Content-Length", str(total))
                    self.end_headers()
                    for _ in range(total):
                        if stop_event.wait(timeout=interval):
                            return
                        try:
                            self.wfile.write(b"x")
                            self.wfile.flush()
                        except OSError:
                            return
                    return

                if mode == "trickle_chunked":
                    total = state.get("trickle_count", 40)
                    interval = state.get("trickle_interval", 0.05)
                    self.send_response(200)
                    self.send_header("Transfer-Encoding", "chunked")
                    self.end_headers()
                    for _ in range(total):
                        if stop_event.wait(timeout=interval):
                            return
                        try:
                            self.wfile.write(b"1\r\nx\r\n")
                            self.wfile.flush()
                        except OSError:
                            return
                    try:
                        self.wfile.write(b"0\r\n\r\n")
                        self.wfile.flush()
                    except OSError:
                        return
                    return

                if mode == "sigterm_on_first_then_stall":
                    call_idx = sum(1 for p in state["requests"] if p.startswith("/device_log/"))
                    if call_idx == 1 and state.get("sigterm_pid"):
                        os.kill(state["sigterm_pid"], signal.SIGTERM)
                    stop_event.wait(timeout=state.get("stall_sec", 2.0))
                    return

            if self.path.startswith("/destroy_home/"):
                state["destroy_calls"].append(time.monotonic())
                delay = state.get("destroy_delay", 0.0)
                if delay > 0 and stop_event.wait(timeout=delay):
                    return
                body = json.dumps("destroyed").encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                try:
                    self.wfile.write(body)
                except OSError:
                    return
                return

            if self.path.startswith("/device_cmd/"):
                body = json.dumps(
                    state.get("device_cmd_response", {"return_code": 0, "output": "ok\n"})
                ).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return

            if self.path.startswith("/404_home_not_found_no_ct"):
                body = b'{"status": "failed", "error": "home not found"}'
                self.send_response(404)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return

            if self.path.startswith("/404_html_route"):
                body = b"<!doctype html><title>404 Not Found</title>"
                self.send_response(404)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return

            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()

        def log_message(self, fmt, *args):
            # Silence BaseHTTPRequestHandler stderr logging during tests.
            pass

    return _CirqueStubHandler


class TestCHIPTestBase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cirque_dir = str(Path(__file__).resolve().parent.parent)
        if cirque_dir not in sys.path:
            sys.path.insert(0, cirque_dir)
        from helper import CHIPTestBase

        cls.mod = CHIPTestBase

    def setUp(self):
        self.stop_event = threading.Event()
        self.state = {
            "requests": [],
            "destroy_calls": [],
            "log_mode": "fast",
            "stall_sec": 2.0,
            "trickle_count": 40,
            "trickle_interval": 0.05,
            "destroy_delay": 0.0,
            "sigterm_pid": None,
        }
        self.server = _DaemonThreadingHTTPServer(("127.0.0.1", 0), _make_handler(self.stop_event, self.state))
        self.server_thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.server_thread.start()
        self.base_url = f"http://127.0.0.1:{self.server.server_address[1]}/"

    def tearDown(self):
        self.stop_event.set()
        self.server.shutdown()
        self.server.server_close()
        self.server_thread.join(timeout=2.0)

    def _make_home(self, cirque_url=None, num_devices=1):
        cfg = {
            f"device{i}": {"type": "CHIPEndDevice", "base_image": "@default", "capability": []}
            for i in range(num_devices)
        }
        home = self.mod.CHIPVirtualHome(cirque_url or self.base_url, cfg)
        home.logger = logging.getLogger("test_chiptestbase")
        home.logger.addHandler(logging.NullHandler())
        home.home_id = "home-1"
        home.non_ap_devices = [
            {"id": f"dev-{i:08d}-xxxx", "type": "CHIPEndDevice"}
            for i in range(num_devices)
        ]
        home.device_config = {
            f"dev-{i:08d}-xxxx": {"type": "CHIPEndDevice", "base_image": "@default", "capability": []}
            for i in range(num_devices)
        }
        return home

    def test_wait_for_device_output_matches_fast_response(self):
        home = self._make_home()
        self.assertEqual(home.query_api("fast_json"), {"status": "ok", "count": 2})
        self.assertEqual(home.query_api("chunked_json"), {"status": "chunked"})
        self.assertTrue(home.wait_for_device_output("dev-0", "ready for action", timeout=1.0))

    def test_query_api_non_json_raises_requests_json_decode_error(self):
        home = self._make_home()
        with self.assertRaises(requests.exceptions.JSONDecodeError) as ctx:
            home.query_api("non_json")
        self.assertIsInstance(ctx.exception, requests.exceptions.RequestException)

    def test_query_api_404_raises_http_error_with_404_status(self):
        home = self._make_home()
        with self.assertRaises(requests.exceptions.HTTPError) as ctx:
            home.query_api("missing_endpoint")
        self.assertIsNotNone(ctx.exception.response)
        self.assertEqual(ctx.exception.response.status_code, 404)

    def test_query_api_404_preserves_streamed_error_body(self):
        home = self._make_home()
        with self.assertRaises(requests.exceptions.HTTPError) as ctx_json:
            home.query_api("404_home_not_found_no_ct")
        self.assertEqual(ctx_json.exception.response.status_code, 404)
        self.assertEqual(
            ctx_json.exception.response.json(),
            {"status": "failed", "error": "home not found"},
        )
        self.assertIn("home not found", ctx_json.exception.response.text)

        with self.assertRaises(requests.exceptions.HTTPError) as ctx_html:
            home.query_api("404_html_route")
        self.assertEqual(ctx_html.exception.response.status_code, 404)
        self.assertIn("404 Not Found", ctx_html.exception.response.text)

    def test_wait_for_device_output_stalled_headers(self):
        self.state["log_mode"] = "stalled_headers"
        home = self._make_home()
        t0 = time.monotonic()
        ok = home.wait_for_device_output("dev-0", "ready", timeout=0.3)
        elapsed = time.monotonic() - t0
        self.assertFalse(ok)
        self.assertGreaterEqual(elapsed, 0.25)
        self.assertLess(elapsed, 1.0)

    def test_wait_for_device_output_stalled_body(self):
        self.state["log_mode"] = "stalled_body"
        home = self._make_home()
        t0 = time.monotonic()
        ok = home.wait_for_device_output("dev-0", "ready", timeout=0.3)
        elapsed = time.monotonic() - t0
        self.assertFalse(ok)
        self.assertGreaterEqual(elapsed, 0.25)
        self.assertLess(elapsed, 1.0)

    def test_wait_for_device_output_slow_trickling_body_fixed_length(self):
        self.state["log_mode"] = "trickle_fixed"
        self.state["trickle_count"] = 40
        self.state["trickle_interval"] = 0.05
        home = self._make_home()
        t0 = time.monotonic()
        ok = home.wait_for_device_output("dev-0", "ready", timeout=0.3)
        elapsed = time.monotonic() - t0
        self.assertFalse(ok)
        self.assertGreaterEqual(elapsed, 0.25)
        self.assertLess(elapsed, 0.8)

    def test_wait_for_device_output_slow_trickling_body_chunked(self):
        self.state["log_mode"] = "trickle_chunked"
        self.state["trickle_count"] = 40
        self.state["trickle_interval"] = 0.05
        home = self._make_home()
        t0 = time.monotonic()
        ok = home.wait_for_device_output("dev-0", "ready", timeout=0.3)
        elapsed = time.monotonic() - t0
        self.assertFalse(ok)
        self.assertGreaterEqual(elapsed, 0.25)
        self.assertLess(elapsed, 0.8)

    def test_wait_for_device_output_propagates_connection_refused(self):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
            probe.bind(("127.0.0.1", 0))
            unused_port = probe.getsockname()[1]
        home = self._make_home(cirque_url=f"http://127.0.0.1:{unused_port}/")
        with self.assertRaises(requests.exceptions.ConnectionError):
            home.wait_for_device_output("dev-0", "ready", timeout=0.5)

    def test_sigterm_cleanup_shares_single_deadline_across_five_devices(self):
        self.state["log_mode"] = "stalled_headers"
        self.state["stall_sec"] = 3.0
        self.state["destroy_delay"] = 0.05

        class _SigtermTest(self.mod.CHIPVirtualHome):
            def setup(self):
                os.kill(os.getpid(), signal.SIGTERM)

            def test_routine(self):
                pass

        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.dict(os.environ, {"DEVICE_LOG_DIR": tmpdir}), \
                mock.patch.object(self.mod, "CLEANUP_TOTAL_TIMEOUT_SEC", 1.0), \
                mock.patch.object(self.mod, "DESTROY_HOME_TIMEOUT_SEC", 0.4):
            home = _SigtermTest(
                self.base_url,
                {f"device{i}": {"type": "CHIPEndDevice", "base_image": "@default", "capability": []} for i in range(5)},
            )
            home.logger = logging.getLogger("test_sigterm_5dev")
            home.logger.addHandler(logging.NullHandler())
            home.home_id = "home-sigterm"
            home.non_ap_devices = [
                {"id": f"dev-{i:08d}-xxxx", "type": "CHIPEndDevice"}
                for i in range(5)
            ]

            t0 = time.monotonic()
            with self.assertRaises(SystemExit) as ctx:
                home.run_test(save_logs=True)
            elapsed = time.monotonic() - t0

        self.assertEqual(ctx.exception.code, 143)
        self.assertIsNone(home.home_id)
        log_reqs = [p for p in self.state["requests"] if p.startswith("/device_log/")]
        self.assertEqual(len(log_reqs), 1)
        self.assertEqual(len(self.state["destroy_calls"]), 1)
        self.assertLess(elapsed, 1.0)
        self.assertGreaterEqual(elapsed, 0.55)

    def test_sigterm_during_save_device_logs_still_bounds_destroy_home(self):
        self.state["log_mode"] = "sigterm_on_first_then_stall"
        self.state["sigterm_pid"] = os.getpid()
        self.state["stall_sec"] = 3.0
        self.state["destroy_delay"] = 2.0

        class _MidCleanupSigtermTest(self.mod.CHIPVirtualHome):
            def setup(self):
                pass

            def test_routine(self):
                pass

        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.dict(os.environ, {"DEVICE_LOG_DIR": tmpdir}), \
                mock.patch.object(self.mod, "CLEANUP_TOTAL_TIMEOUT_SEC", 0.5), \
                mock.patch.object(self.mod, "DESTROY_HOME_TIMEOUT_SEC", 0.2):
            home = _MidCleanupSigtermTest(
                self.base_url,
                {"device0": {"type": "CHIPEndDevice", "base_image": "@default", "capability": []}},
            )
            home.logger = logging.getLogger("test_sigterm_mid_logs")
            home.logger.addHandler(logging.NullHandler())
            home.home_id = "home-mid-sigterm"
            home.non_ap_devices = [{"id": "dev-00000000-xxxx", "type": "CHIPEndDevice"}]

            t0 = time.monotonic()
            with self.assertRaises(SystemExit) as ctx:
                home.run_test(save_logs=True)
            elapsed = time.monotonic() - t0

        self.assertEqual(ctx.exception.code, 143)
        self.assertIsNone(home.home_id)
        self.assertEqual(len(self.state["destroy_calls"]), 1)
        self.assertGreaterEqual(elapsed, 0.45)
        self.assertLess(elapsed, 1.0)

    def test_is_read_timeout_connection_error_classification(self):
        pool = urllib3.HTTPConnectionPool("127.0.0.1", port=1)
        read_timeout = urllib3.exceptions.ReadTimeoutError(pool, "/", "read timed out")
        self.assertTrue(
            self.mod.CHIPVirtualHome._is_read_timeout_connection_error(
                requests.exceptions.ConnectionError(read_timeout)
            )
        )
        ctx_err = requests.exceptions.ConnectionError("wrapped")
        ctx_err.__context__ = TimeoutError("timed out")
        self.assertTrue(self.mod.CHIPVirtualHome._is_read_timeout_connection_error(ctx_err))
        self.assertFalse(
            self.mod.CHIPVirtualHome._is_read_timeout_connection_error(
                requests.exceptions.ConnectionError(ConnectionRefusedError("refused"))
            )
        )

    def test_read_response_chunk_urllib3_v1_fallback(self):
        class _LegacyRaw:
            def read(self, amt, decode_content=True):
                return f"v1-{amt}-{decode_content}".encode("ascii")

        class _BufferedRaw:
            def read1(self, amt):
                return f"no-kw-{amt}".encode("ascii")

            def read(self, amt):
                return f"plain-{amt}".encode("ascii")

        self.assertEqual(
            self.mod.CHIPVirtualHome._read_response_chunk(_LegacyRaw()),
            b"v1-65536-True",
        )
        self.assertEqual(
            self.mod.CHIPVirtualHome._read_response_chunk(_BufferedRaw()),
            b"plain-65536",
        )

    def test_execute_device_cmd_check_true_succeeds_on_zero_exit(self):
        home = self._make_home()
        self.state["device_cmd_response"] = {"return_code": 0, "output": "done\n"}
        ret = home.execute_device_cmd("dev-00000000-xxxx", "echo ok", check=True)
        self.assertEqual(ret, {"return_code": 0, "output": "done\n"})

    def test_execute_device_cmd_check_true_fails_with_pretty_id(self):
        home = self._make_home()
        self.state["device_cmd_response"] = {"return_code": 2, "output": "boom"}
        with self.assertLogs(home.logger, level="ERROR") as logs, self.assertRaises(AssertionError):
            home.execute_device_cmd("dev-00000000-xxxx", "false", check=True)
        msg = "\n".join(logs.output)
        self.assertIn("CHIPEndDevice(dev-0000...)", msg)
        self.assertIn("return_code=2", msg)
        self.assertIn("boom", msg)

    def test_execute_device_cmd_stream_and_check_raises_value_error(self):
        home = self._make_home()
        with self.assertRaises(ValueError):
            home.execute_device_cmd("dev-00000000-xxxx", "echo ok", stream=True, check=True)
        self.assertEqual(self.state["requests"], [])

    def test_execute_device_cmd_forwards_custom_timeout(self):
        home = self._make_home()
        self.state["device_cmd_response"] = {"return_code": 0, "output": "ok\n"}
        with mock.patch.object(self.mod.requests, "get", wraps=self.mod.requests.get) as get_mock:
            ret = home.execute_device_cmd("dev-00000000-xxxx", "echo ok", timeout=20.0)
            self.assertEqual(ret, {"return_code": 0, "output": "ok\n"})
            self.assertEqual(get_mock.call_args.kwargs["timeout"], 20.0)
            self.assertFalse(get_mock.call_args.kwargs["stream"])

            with home.execute_device_cmd("dev-00000000-xxxx", "echo ok", stream=True, timeout=20.0) as stream_ret:
                self.assertEqual(stream_ret.json(), {"return_code": 0, "output": "ok\n"})
            self.assertEqual(get_mock.call_args.kwargs["timeout"], (20.0, None))
            self.assertTrue(get_mock.call_args.kwargs["stream"])

    def test_run_checked_device_cmd_delegates_and_formats_description(self):
        home = self._make_home()
        self.state["device_cmd_response"] = {"return_code": 0, "output": "ok"}
        ret = home.run_checked_device_cmd("dev-00000000-xxxx", "true", "Setup step")
        self.assertEqual(ret["return_code"], 0)

        self.state["device_cmd_response"] = {"return_code": 1, "output": "bad"}
        with self.assertLogs(home.logger, level="ERROR") as logs, self.assertRaises(AssertionError):
            home.run_checked_device_cmd("dev-00000000-xxxx", "false", "App launch")
        msg = "\n".join(logs.output)
        self.assertIn("App launch failed on CHIPEndDevice(dev-0000...)", msg)
        self.assertIn("return_code=1", msg)
        self.assertIn("bad", msg)

    def test_live_pids_filters_zombies_dead_and_missing_proc_entries(self):
        home = self._make_home()
        grep_out = (
            "grep: /proc/22/status: No such file or directory\n"
            "/proc/12/status:State:\tS (sleeping)\n"
            "/proc/15/status:State:\tZ (zombie)\n"
            "/proc/18/status:State:\tR (running)\n"
            "/proc/19/status:State:\tX (dead)\n"
        )
        responses = [{"return_code": "0", "output": "12 15 18 22\n"}, {"return_code": "2", "output": grep_out}]
        with mock.patch.object(home, "execute_device_cmd", side_effect=responses) as m:
            self.assertEqual(home._live_pids("dev-00000000-xxxx", "hostapd", "dnsmasq"), ["12", "18"])
            self.assertEqual([c.args[1] for c in m.call_args_list], [
                "pidof hostapd dnsmasq",
                "grep '^State:' /dev/null /proc/12/status /proc/15/status /proc/18/status /proc/22/status",
            ])

        with mock.patch.object(home, "execute_device_cmd", return_value={"return_code": "1", "output": ""}) as m:
            self.assertEqual(home._live_pids("dev-00000000-xxxx", "hostapd"), [])
            m.assert_called_once_with("dev-00000000-xxxx", "pidof hostapd")

    def test_stop_processes_ignores_zombies_and_waits_for_live_exit(self):
        home = self._make_home()
        zombie_only = [
            {"return_code": "0", "output": "15\n"},
            {"return_code": "0", "output": "/proc/15/status:State:\tZ (zombie)\n"},
        ]
        with mock.patch.object(home, "execute_device_cmd", side_effect=zombie_only) as m:
            home._stop_processes("dev-00000000-xxxx", "hostapd", "dnsmasq")
            self.assertEqual(m.call_count, 2)

        live_then_zombie = [
            {"return_code": "0", "output": "12 15\n"},
            {"return_code": "0", "output": "/proc/12/status:State:\tS (sleeping)\n/proc/15/status:State:\tS (sleeping)\n"},
            {"return_code": "0", "output": ""},
            {"return_code": "0", "output": "12 15\n"},
            {"return_code": "0", "output": "/proc/12/status:State:\tZ (zombie)\n/proc/15/status:State:\tZ (zombie)\n"},
        ]
        with mock.patch.object(home, "execute_device_cmd", side_effect=live_then_zombie) as m:
            home._stop_processes("dev-00000000-xxxx", "hostapd", "dnsmasq")
            self.assertIn("kill 12 15", [c.args[1] for c in m.call_args_list])

    def test_stop_processes_fails_on_timeout_when_process_stays_live(self):
        home = self._make_home()
        with (
            mock.patch.object(home, "_live_pids", return_value=["42"]),
            mock.patch.object(home, "execute_device_cmd", return_value={"return_code": "0", "output": ""}),
            mock.patch.object(self.mod.time, "sleep"),
            self.assertLogs(home.logger, level="ERROR") as logs,
            self.assertRaises(AssertionError),
        ):
            home._stop_processes("dev-00000000-xxxx", "hostapd", timeout_s=0.01)
        self.assertIn("CHIPEndDevice(dev-0000...)", "\n".join(logs.output))

    def test_kill_existing_wpa_supplicant_falls_back_on_stale_socket(self):
        home = self._make_home()
        with (
            mock.patch.object(home, "execute_device_cmd", return_value={"return_code": "0", "output": ""}) as exec_mock,
            mock.patch.object(home, "_stop_processes") as stop_mock,
        ):
            home.kill_existing_wpa_supplicant("dev-00000000-xxxx")
            exec_mock.assert_called_once()
            stop_mock.assert_not_called()

        with (
            mock.patch.object(home, "execute_device_cmd", return_value={"return_code": "1", "output": ""}) as exec_mock,
            mock.patch.object(home, "_stop_processes") as stop_mock,
        ):
            home.kill_existing_wpa_supplicant("dev-00000000-xxxx")
            stop_mock.assert_called_once_with("dev-00000000-xxxx", "wpa_supplicant")
            self.assertEqual(
                exec_mock.call_args_list[1],
                mock.call("dev-00000000-xxxx", "rm -f /run/wpa_supplicant/wlan0 /var/run/wpa_supplicant/wlan0", check=True),
            )

    def _run_body_with_mocks(self, home, tmpdir, *, setup_side_effect=None, keys_side_effect=None):
        calls = []

        def _save_logs(**kwargs):
            # Stands in for a subclass override (e.g. AndroidCirqueTestBase) that
            # collects extra diagnostics after the base device logs.
            calls.append("save_device_logs")

        def _save_keys(log_dir):
            calls.append(("keys", log_dir))
            if keys_side_effect is not None:
                raise keys_side_effect

        with mock.patch.dict(os.environ, {"DEVICE_LOG_DIR": tmpdir}), \
                mock.patch.object(home, "setup", side_effect=setup_side_effect, create=True), \
                mock.patch.object(home, "test_routine", create=True), \
                mock.patch.object(home, "save_device_logs", side_effect=_save_logs), \
                mock.patch.object(home, "_save_thread_network_keys", side_effect=_save_keys), \
                mock.patch.object(home, "destroy_home"):
            result = home._run_test_body(save_logs=True)
        return result, calls

    def test_thread_key_export_runs_after_all_device_logs(self):
        home = self._make_home()
        with tempfile.TemporaryDirectory() as tmpdir:
            (test_ret, terminated), calls = self._run_body_with_mocks(home, tmpdir)
        self.assertEqual(calls, ["save_device_logs", ("keys", tmpdir)])
        self.assertEqual(test_ret, self.mod.TestResult.OK)
        self.assertFalse(terminated)

    def test_thread_key_export_runs_for_failing_tests(self):
        home = self._make_home()
        with tempfile.TemporaryDirectory() as tmpdir:
            (test_ret, terminated), calls = self._run_body_with_mocks(
                home, tmpdir, setup_side_effect=AssertionError("boom"))
        self.assertEqual(calls, ["save_device_logs", ("keys", tmpdir)])
        self.assertEqual(test_ret, self.mod.TestResult.TEST_FAILURE)
        self.assertFalse(terminated)

    def test_sigterm_during_thread_key_export_is_reported_as_terminated(self):
        home = self._make_home()
        with tempfile.TemporaryDirectory() as tmpdir:
            (test_ret, terminated), calls = self._run_body_with_mocks(
                home, tmpdir, keys_side_effect=self.mod._TestTerminated())
        self.assertEqual(calls, ["save_device_logs", ("keys", tmpdir)])
        self.assertEqual(test_ret, self.mod.TestResult.OK)
        self.assertTrue(terminated)

    def test_thread_key_export_is_skipped_after_sigterm(self):
        home = self._make_home()

        def _sigterm_during_setup():
            home._cleanup_deadline = time.monotonic() + 5.0
            raise self.mod._TestTerminated

        with tempfile.TemporaryDirectory() as tmpdir:
            (_, terminated), calls = self._run_body_with_mocks(
                home, tmpdir, setup_side_effect=_sigterm_during_setup)
        self.assertEqual(calls, ["save_device_logs"])
        self.assertTrue(terminated)

    def test_save_device_logs_does_not_export_thread_keys(self):
        home = self._make_home()
        home.non_ap_devices = [{"id": "dev-00000000-xxxx", "type": "android_emulator"}]
        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.dict(os.environ, {"DEVICE_LOG_DIR": tmpdir}), \
                mock.patch.object(home, "_save_thread_network_keys") as keys_mock:
            home.save_device_logs(deadline=None)
            keys_mock.assert_not_called()
            saved_logs = list(Path(tmpdir).glob("android_emulator-*-dev-0000.log"))
            self.assertEqual(len(saved_logs), 1)

    def test_save_thread_network_keys_bounds_timeout_and_omits_default_key_on_failure(self):
        home = self._make_home()
        home.thread_devices = [{"id": "dev-00000000-xxxx", "type": "ThreadBorderRouter"}]
        seen_timeouts = []

        def _failing_exec(device_id, cmd, **kwargs):
            seen_timeouts.append(kwargs.get("timeout"))
            raise RuntimeError("ot-ctl failed")

        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.object(home, "execute_device_cmd", side_effect=_failing_exec):
            # Provide a fake cirque.pcap.thread_keys module if cirque isn't on sys.path.
            fake_thread_keys = mock.MagicMock()
            fake_thread_keys.parse_ot_ctl_output.return_value = {}
            with mock.patch.dict(
                sys.modules,
                {
                    "cirque": mock.MagicMock(),
                    "cirque.pcap": mock.MagicMock(),
                    "cirque.pcap.thread_keys": fake_thread_keys,
                },
            ), self.assertLogs(home.logger, level="WARNING") as logs:
                home._save_thread_network_keys(tmpdir)

            self.assertEqual(seen_timeouts, [self.mod.OPTIONAL_CLEANUP_CMD_TIMEOUT_SEC])
            fake_thread_keys.write_thread_key_files.assert_not_called()
            self.assertFalse((Path(tmpdir) / "thread_network_key.txt").exists())
            self.assertIn("Failed to query Thread active dataset", "\n".join(logs.output))

    def test_execute_device_cmd_with_none_logger_succeeds(self):
        home = self._make_home()
        home.logger = None
        self.state["device_cmd_response"] = {"return_code": 0, "output": "ok\n"}
        ret = home.execute_device_cmd("dev-00000000-xxxx", "echo ok", check=True)
        self.assertEqual(ret["return_code"], 0)

    def test_execute_device_cmd_check_true_with_none_logger_raises_assertion_error(self):
        home = self._make_home()
        home.logger = None
        self.state["device_cmd_response"] = {"return_code": 2, "output": "boom"}
        with self.assertRaisesRegex(AssertionError, r"CHIPEndDevice\(dev-0000\.\.\.\).*return_code=2.*boom"):
            home.execute_device_cmd("dev-00000000-xxxx", "false", check=True)

    def test_assert_helpers_with_none_logger_raise_assertion_error(self):
        home = self._make_home()
        home.logger = None
        with self.assertRaisesRegex(AssertionError, "not true"):
            home.assertTrue(False, "not true")
        with self.assertRaisesRegex(AssertionError, "not false"):
            home.assertFalse(True, "not false")
        with self.assertRaisesRegex(AssertionError, "not equal"):
            home.assertEqual(1, 2, "not equal")
        with self.assertRaisesRegex(AssertionError, "still equal"):
            home.assertNotEqual(1, 1, "still equal")

    def test_save_thread_network_keys_writes_to_log_dir_not_shared_pcap_dir(self):
        home = self._make_home()
        home.thread_devices = [{"id": "dev-00000000-xxxx", "type": "ThreadBorderRouter"}]
        fake_thread_keys = mock.MagicMock()
        fake_thread_keys.parse_ot_ctl_output.return_value = {"network_key": "00112233445566778899aabbccddeeff"}
        with tempfile.TemporaryDirectory() as log_dir, \
                tempfile.TemporaryDirectory() as shared_pcap_dir, \
                mock.patch.dict(os.environ, {"CIRQUE_PCAP_DIR": shared_pcap_dir}), \
                mock.patch.object(home, "execute_device_cmd", return_value={"output": ""}), \
                mock.patch.dict(
                    sys.modules,
                    {
                        "cirque": mock.MagicMock(),
                        "cirque.pcap": mock.MagicMock(),
                        "cirque.pcap.thread_keys": fake_thread_keys,
                    },
        ):
            home._save_thread_network_keys(log_dir)
            self.assertEqual(fake_thread_keys.write_thread_key_files.call_args.args, (log_dir,))

    def test_save_thread_network_keys_skips_none_thread_capability(self):
        home = self._make_home()
        home.thread_devices = []
        home.non_ap_devices = [
            {"id": "dev-none-0001", "type": "CHIPEndDevice", "capability": {"Thread": None}},
            {"id": "dev-real-0002", "type": "CHIPEndDevice", "capability": {"Thread": {}}},
        ]
        queried_ids = []

        def _record_exec(device_id, cmd, **kwargs):
            queried_ids.append(device_id)
            return {"return_code": 0, "output": ""}

        fake_thread_keys = mock.MagicMock()
        fake_thread_keys.parse_ot_ctl_output.return_value = {}
        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.object(home, "execute_device_cmd", side_effect=_record_exec), \
                mock.patch.dict(
                    sys.modules,
                    {
                        "cirque": mock.MagicMock(),
                        "cirque.pcap": mock.MagicMock(),
                        "cirque.pcap.thread_keys": fake_thread_keys,
                    },
        ):
            home._save_thread_network_keys(tmpdir)

        self.assertEqual(queried_ids, ["dev-real-0002"])

    def test_save_thread_network_keys_exports_active_dataset(self):
        home = self._make_home()
        home.thread_devices = [
            {"id": "dev-tbr-0001", "type": "ThreadBorderRouter", "capability": {"Thread": {}}},
        ]
        executed = []
        active_output = (
            "0e080000000000010000\n"
            "Active Timestamp: 1\n"
            "Channel: 15\n"
            "Network Key: 00112233445566778899aabbccddeeff\n"
            "Ext PAN ID: dead00beef00cafe\n"
            "PAN ID: 0x1234\n"
            "Done\n"
        )

        def _exec_active(device_id, cmd, **kwargs):
            executed.append((device_id, cmd))
            return {"return_code": 0, "output": active_output}

        fake_thread_keys = mock.MagicMock()
        fake_thread_keys.parse_ot_ctl_output.return_value = {
            "network_key": "00112233445566778899aabbccddeeff",
            "pan_id": "0x1234",
            "ext_pan_id": "dead00beef00cafe",
            "channel": 15,
            "dataset_tlvs_hex": "0e080000000000010000",
        }
        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.object(home, "execute_device_cmd", side_effect=_exec_active), \
                mock.patch.dict(
                    sys.modules,
                    {
                        "cirque": mock.MagicMock(),
                        "cirque.pcap": mock.MagicMock(),
                        "cirque.pcap.thread_keys": fake_thread_keys,
                    },
        ):
            home._save_thread_network_keys(tmpdir)

        self.assertEqual(len(executed), 1)
        self.assertEqual(executed[0][0], "dev-tbr-0001")
        self.assertIn("ot-ctl dataset active", executed[0][1])
        self.assertNotIn("networkkey", executed[0][1])
        fake_thread_keys.parse_ot_ctl_output.assert_called_once_with(active_output)
        fake_thread_keys.write_thread_key_files.assert_called_once_with(
            tmpdir,
            network_key="00112233445566778899aabbccddeeff",
            pan_id="0x1234",
            ext_pan_id="dead00beef00cafe",
            channel=15,
            dataset_tlvs_hex="0e080000000000010000",
        )

    def test_save_thread_network_keys_prefers_tbr_and_omits_networkkey_fallback(self):
        home = self._make_home()
        # List an uncommissioned CHIPEndDevice before the commissioned ThreadBorderRouter.
        home.thread_devices = [
            {"id": "dev-end-0001", "type": "CHIPEndDevice", "capability": {"Thread": {}}},
            {"id": "dev-tbr-0002", "type": "ThreadBorderRouter", "capability": {"Thread": {}}},
        ]
        executed = []

        def _exec_cmd(device_id, cmd, **kwargs):
            executed.append((device_id, cmd))
            if device_id == "dev-end-0001":
                # Simulate an uncommissioned node: no active dataset, only a random networkkey if queried.
                if "networkkey" in cmd:
                    return {"return_code": 0, "output": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\nDone\n"}
                return {"return_code": 0, "output": ""}
            return {
                "return_code": 0,
                "output": "Network Key: 00112233445566778899aabbccddeeff\nPAN ID: 0x1234\nDone\n",
            }

        def _parse_output(raw_out):
            if "00112233445566778899aabbccddeeff" in raw_out:
                return {"network_key": "00112233445566778899aabbccddeeff", "pan_id": "0x1234"}
            if "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" in raw_out:
                return {"network_key": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}
            return {}

        fake_thread_keys = mock.MagicMock()
        fake_thread_keys.parse_ot_ctl_output.side_effect = _parse_output
        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.object(home, "execute_device_cmd", side_effect=_exec_cmd), \
                mock.patch.dict(
                    sys.modules,
                    {
                        "cirque": mock.MagicMock(),
                        "cirque.pcap": mock.MagicMock(),
                        "cirque.pcap.thread_keys": fake_thread_keys,
                    },
        ):
            home._save_thread_network_keys(tmpdir)

        self.assertEqual([dev_id for dev_id, _ in executed], ["dev-tbr-0002"])
        self.assertNotIn("networkkey", executed[0][1])
        fake_thread_keys.write_thread_key_files.assert_called_once_with(
            tmpdir,
            network_key="00112233445566778899aabbccddeeff",
            pan_id="0x1234",
            ext_pan_id="",
            channel=None,
            dataset_tlvs_hex="",
        )

        # Also verify an uncommissioned end device alone never triggers a networkkey fallback export.
        executed.clear()
        fake_thread_keys.write_thread_key_files.reset_mock()
        home.thread_devices = [
            {"id": "dev-end-0001", "type": "CHIPEndDevice", "capability": {"Thread": {}}},
        ]
        with tempfile.TemporaryDirectory() as tmpdir, \
                mock.patch.object(home, "execute_device_cmd", side_effect=_exec_cmd), \
                mock.patch.dict(
                    sys.modules,
                    {
                        "cirque": mock.MagicMock(),
                        "cirque.pcap": mock.MagicMock(),
                        "cirque.pcap.thread_keys": fake_thread_keys,
                    },
        ), self.assertLogs(home.logger, level="WARNING"):
            home._save_thread_network_keys(tmpdir)

        self.assertEqual([dev_id for dev_id, _ in executed], ["dev-end-0001"])
        self.assertNotIn("networkkey", executed[0][1])
        fake_thread_keys.write_thread_key_files.assert_not_called()


if __name__ == "__main__":
    unittest.main(verbosity=2)
