#!/usr/bin/env -S python3 -B

# Copyright (c) 2022 Project CHIP Authors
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

import contextlib
import dataclasses
import datetime
import enum
import getpass
import glob
import importlib
import importlib.util
import io
import logging
import os
import os.path
import pathlib
import re
import select
import shlex
import shutil
import sys
import threading
import time
import typing
import uuid
from pathlib import Path

import click
import coloredlogs
from colorama import Fore, Style

from matter.testing.commissioning_types import CommissioningMethod
from matter.testing.defaults import TestingDefaults
from matter.testing.metadata import (SLOW_TAG, TAG_OPTION_HELP, Metadata, MetadataReader, RunArgumentsError, TagFilter,
                                     extract_runs_args)
from matter.testing.runner import matter_test_args_parser
from matter.testing.tasks import Subprocess

log = logging.getLogger(__name__)

DEFAULT_CHIP_ROOT = next(filter(lambda p: (p / 'SPECIFICATION_VERSION').is_file(), Path(__file__).parents))

MATTER_DEVELOPMENT_PAA_ROOT_CERTS = "credentials/development/paa-root-certs"
LINUX_WIFI_SSID = "MatterAP"
LINUX_WIFI_PASSPHRASE = "MatterAPPassword"
DEFAULT_THREAD_DATASET_HEX = (
    "0e08000000000001000000030000104a0300001635060004001fffe0020884fa18779329ac770708fd269658e44aa21a030f4f70656e5468726561642d32386335010228c50c0402a0f7f8051000112233445566778899aabbccddeeff041000112233445566778899aabbccddeeff"
)

TAG_PROCESS_MON = f"[{Fore.GREEN}MON {Style.RESET_ALL}]".encode()
TAG_PROCESS_APP = f"[{Fore.GREEN}APP {Style.RESET_ALL}]".encode()
TAG_PROCESS_TEST = f"[{Fore.GREEN}TEST{Style.RESET_ALL}]".encode()
TAG_STDOUT = f"[{Fore.YELLOW}STDOUT{Style.RESET_ALL}]".encode()
TAG_STDERR = f"[{Fore.RED}STDERR{Style.RESET_ALL}]".encode()

# RegExp which matches the timestamp in the output of CHIP application
OUTPUT_TIMESTAMP_MATCH = re.compile(br'(?P<prefix>.*)\[(?P<ts>\d+\.\d+)\](?P<suffix>\[\d+:\d+\].*)')


def chip_output_extract_timestamp(line: bytes) -> (float, bytes):
    """Try to extract timestamp from a CHIP application output line."""
    if match := OUTPUT_TIMESTAMP_MATCH.match(line):
        return float(match.group(2)), match.group(1) + match.group(3) + b'\n'
    return time.time(), line


def process_chip_output(line: bytes, is_stderr: bool, process_tag: bytes = b"") -> bytes:
    """Rewrite the output line to add the timestamp and the process tag."""
    timestamp, line = chip_output_extract_timestamp(line)
    timestamp = datetime.datetime.fromtimestamp(timestamp).isoformat(sep=' ')
    return f"[{timestamp}]".encode() + process_tag + (TAG_STDERR if is_stderr else TAG_STDOUT) + line


def process_mon_output(line, is_stderr):
    return process_chip_output(line, is_stderr, TAG_PROCESS_MON)


def process_chip_app_output(line, is_stderr):
    return process_chip_output(line, is_stderr, TAG_PROCESS_APP)


def process_test_script_output(line, is_stderr):
    return process_chip_output(line, is_stderr, TAG_PROCESS_TEST)


def forward_fifo(path: str, f_out: typing.BinaryIO, stop_event: threading.Event):
    """Forward the content of a named pipe to a file-like object."""
    if not os.path.exists(path):
        with contextlib.suppress(OSError):
            os.mkfifo(path)
    with open(os.open(path, os.O_RDONLY | os.O_NONBLOCK), 'rb') as f_in:
        while not stop_event.is_set():
            if select.select([f_in], [], [], 0.5)[0]:
                line = f_in.readline()
                if not line:
                    break
                f_out.write(line)
                f_out.flush()
    with contextlib.suppress(OSError):
        os.unlink(path)


@dataclasses.dataclass
class TestRunConfig:
    """Configuration for the app under test.

    app_command_prefix runs the app in its isolated network namespace for
    BLE-WiFi and BLE-Thread tests. linux_ble_wifi_environment and
    linux_ble_thread_environment supply it; other runs leave it empty.
    """
    app: str
    app_args: str
    script_args: str
    app_ready_pattern: str | None
    stream_output: typing.BinaryIO
    app_stdin_pipe: str | None = None
    app_command_prefix: tuple[str, ...] = ()


class AppProcessManager:
    def __init__(self, config: TestRunConfig):
        self.config = config
        self.app_process = None
        self.stdin_thread = None
        self.stdin_stop_event = threading.Event()

    def start(self):
        log.info("Starting app with args: '%s'", self.config.app_args)
        if self.config.app_ready_pattern and isinstance(self.config.app_ready_pattern, str):
            ready_pattern = re.compile(self.config.app_ready_pattern.encode())
        else:
            ready_pattern = self.config.app_ready_pattern
        app_command = [*self.config.app_command_prefix, self.config.app, *shlex.split(self.config.app_args)]
        self.app_process = Subprocess(app_command[0], *app_command[1:],
                                      output_cb=process_chip_app_output,
                                      f_stdout=self.config.stream_output,
                                      f_stderr=self.config.stream_output)
        self.app_process.start(expected_output=ready_pattern, timeout=30)
        if self.config.app_stdin_pipe:
            log.info("Forwarding stdin from '%s' to app", self.config.app_stdin_pipe)
            self.stdin_stop_event.clear()
            self.stdin_thread = threading.Thread(
                target=forward_fifo, args=(self.config.app_stdin_pipe, self.app_process.p.stdin, self.stdin_stop_event))
            self.stdin_thread.start()
        else:
            self.app_process.p.stdin.close()

    def stop(self):
        if self.stdin_thread:
            self.stdin_stop_event.set()
            self.stdin_thread.join()
            self.stdin_thread = None
        if self.app_process:
            self.app_process.terminate()
            self.app_process = None

    def restart(self):
        self.stop()
        self.start()

    def get_process(self):
        return self.app_process


class IpPacketCaptureManager:
    def __init__(self, dump_filename: pathlib.Path):
        self.tcpdump_process = None
        self.dump_filename = dump_filename
        self.interface = 'any'
        self.keep_dumpfile = True

    def start(self):
        # Create directory for dump files
        self.dump_filename.parent.mkdir(parents=True, exist_ok=True)

        cmd = ['tcpdump', '-qn', '-i', self.interface, '-w', str(self.dump_filename), '-Z', getpass.getuser()]
        if os.getuid() != 0:
            cmd = ['sudo', '-n'] + cmd
        self.tcpdump_process = Subprocess(cmd[0], *cmd[1:], output_cb=process_mon_output)

        self.tcpdump_process.start()

    def stop(self):
        if self.tcpdump_process:
            self.tcpdump_process.terminate()
            self.tcpdump_process = None
        if not self.keep_dumpfile:
            log.info("Deleting capture file '%s'", self.dump_filename)
            self.dump_filename.unlink(missing_ok=True)


def run_timeout(run: Metadata) -> float:
    script_timeout = None

    if run.script_args is not None:
        p = matter_test_args_parser()
        (args, _) = p.parse_known_args(shlex.split(run.script_args))
        script_timeout = args.timeout

    if run.timeout is not None and script_timeout is not None:
        if run.timeout < script_timeout:
            log.warning("Run timeout for run '%s' (%f s) will expire earlier than script timeout (%d s)",
                        run.run, run.timeout, script_timeout)

    if run.timeout is not None:
        return run.timeout
    if script_timeout is not None:
        return script_timeout + TestingDefaults.TEST_RUNNER_SLACK_S

    return TestingDefaults.DEFAULT_TIMEOUT_S


def run_commissioning_args(run: Metadata) -> tuple[str | None, str | None, str | None, str | None]:
    """Return (commissioning_method, wifi_ssid, wifi_passphrase, thread_dataset_hex) from a test run's script arguments."""
    if run.script_args is None:
        return None, None, None, None

    parser = matter_test_args_parser()
    args, _ = parser.parse_known_args(shlex.split(run.script_args))
    thread_dataset_hex = args.thread_dataset_hex.hex() if args.thread_dataset_hex is not None else None
    return args.commissioning_method or args.in_test_commissioning_method, args.wifi_ssid, args.wifi_passphrase, thread_dataset_hex


@contextlib.contextmanager
def linux_ble_wifi_environment(
    wifi_ssid: str | None = None,
    wifi_passphrase: str | None = None,
) -> typing.Generator[tuple[tuple[str, ...], tuple[str, ...]], None, None]:
    """Provide isolated Linux app/tool networks with Bluetooth and WPA mocks."""
    from matter.testing.linux import BluetoothMock, DBusTestSystemBus, IsolatedNetworkNamespace, WpaSupplicantMock

    ssid = wifi_ssid if wifi_ssid is not None else LINUX_WIFI_SSID
    passphrase = wifi_passphrase if wifi_passphrase is not None else LINUX_WIFI_PASSPHRASE

    with contextlib.ExitStack() as stack:
        network = stack.enter_context(IsolatedNetworkNamespace(
            app_link_up=False,
            app_link_name=CommissioningMethod.BLE_WIFI.app_link_name,
            tool_link_name=CommissioningMethod.BLE_WIFI.tool_link_name,
        ))
        stack.enter_context(DBusTestSystemBus())
        stack.enter_context(BluetoothMock())
        stack.enter_context(WpaSupplicantMock(
            [CommissioningMethod.BLE_WIFI.app_link_name],
            ssid,
            passphrase,
            network,
        ))
        yield tuple(network.app_ns.netns_cmd_wrapper), tuple(network.tool_ns.netns_cmd_wrapper)


@contextlib.contextmanager
def linux_ble_thread_environment(
    dataset_hex: str | None = None,
) -> typing.Generator[tuple[tuple[str, ...], tuple[str, ...]], None, None]:
    """Provide isolated Linux app/tool networks with Bluetooth mock and Thread border router."""
    from matter.testing.linux import BluetoothMock, DBusTestSystemBus, IsolatedNetworkNamespace, ThreadBorderRouter

    dataset = dataset_hex if dataset_hex is not None else DEFAULT_THREAD_DATASET_HEX

    with contextlib.ExitStack() as stack:
        network = stack.enter_context(IsolatedNetworkNamespace(
            app_link_up=True,
            add_ula=False,
            app_link_name=CommissioningMethod.BLE_THREAD.app_link_name,
            tool_link_name=CommissioningMethod.BLE_THREAD.tool_link_name,
        ))
        stack.enter_context(DBusTestSystemBus())
        stack.enter_context(BluetoothMock())
        stack.enter_context(ThreadBorderRouter(dataset, network))
        yield tuple(network.app_ns.netns_cmd_wrapper), tuple(network.tool_ns.netns_cmd_wrapper)


def load_run_environment(spec: str) -> contextlib.AbstractContextManager:
    """Return the environment a run's `environment` argument names, for use around the run.

    spec is `<path>.py:<name> [ARGS...]` or `<module>:<name> [ARGS...]`. The runner calls <name> with ARGS as strings,
    and enters the result as a context manager before it starts the app. The context manager yields
    (app_command_prefix, test_command_prefix): the commands, as tuples of strings, that the runner puts in front of the
    app and test script command lines. The runner exits it after the run, not when a test restarts the app.
    """
    try:
        target, *args = shlex.split(spec) or [""]
    except ValueError as e:
        raise click.ClickException(f"environment '{spec}' could not be parsed: {e}")
    location, _, name = target.rpartition(":")
    if not location or not name:
        raise click.ClickException(f"environment '{spec}' must be <path>.py:<name> or <module>:<name>, followed by arguments")
    try:
        if location.endswith(".py"):
            module_spec = importlib.util.spec_from_file_location(f"_run_environment_{pathlib.Path(location).stem}", location)
            module = importlib.util.module_from_spec(module_spec)
            sys.modules[module_spec.name] = module
            try:
                module_spec.loader.exec_module(module)
            except BaseException:
                del sys.modules[module_spec.name]
                raise
        else:
            module = importlib.import_module(location)
        factory = getattr(module, name)
    except (ImportError, OSError, AttributeError) as e:
        raise click.ClickException(f"environment '{spec}' could not be loaded: {e}")
    return factory(*args)


@click.command()
@click.option("--app", type=click.Path(exists=True), default=None,
              help='Path to local application to use, omit to use external apps.')
@click.option("--factory-reset/--no-factory-reset", default=None,
              help='Remove app config and repl configs (/tmp/chip* and /tmp/repl*) before running the tests.')
@click.option("--factory-reset-app-only/--no-factory-reset-app-only", default=None,
              help='Remove app config and repl configs (/tmp/chip* and /tmp/repl*) before running the tests, but not the controller config')
@click.option("--app-args", type=str, default='',
              help='The extra arguments passed to the device. Can use placeholders like {SCRIPT_BASE_NAME}')
@click.option("--app-ready-pattern", type=str, default=None,
              help='Delay test script start until given regular expression pattern is found in the application output.')
@click.option("--app-stdin-pipe", type=str, default=None,
              help='Path for a standard input redirection named pipe to be used by the test script.')
@click.option("--script", type=click.Path(exists=True), default=os.path.join(DEFAULT_CHIP_ROOT,
                                                                             'src',
                                                                             'controller',
                                                                             'python',
                                                                             'tests',
                                                                             'scripts',
                                                                             'mobile-device-test.py'), help='Test script to use.')
@click.option("--script-args", type=str, default='',
              help='Script arguments, can use placeholders like {SCRIPT_BASE_NAME}.')
@click.option("--script-gdb/--no-script-gdb", default=None,
              help='Run script through gdb')
@click.option("--quiet/--no-quiet", default=None,
              help="Do not print output from passing tests. Use this flag in CI to keep GitHub log size manageable.")
@click.option("--load-from-env", default=None, help="YAML file that contains values for environment variables.")
@click.option("--run", type=str, multiple=True, help="Run only the specified test run(s), whatever their tags.")
@click.option("--tag", "tags", type=str, multiple=True,
              help=f"{TAG_OPTION_HELP} Can't be combined with --run.")
@click.option("--ip-packet-capture/--no-ip-packet-capture", is_flag=True, default=False, help="Enable IP packet capture.")
@click.option("--ip-packet-capture-dir", type=click.Path(file_okay=False, writable=True, path_type=pathlib.Path),
              default=pathlib.Path.cwd() / "out/ip_packet_captures", help="Storage for capture files.")
@click.option("--app-filter", type=str, default=None, help="Run only for the specified app(s). Comma separated.")
@click.option("--pre-existing-fabric", is_flag=True, default=False,
              help="Commission app to a chip-tool fabric and open a commissioning window before running test script.")
@click.option("--environment", type=str, default=None,
              help="Environment to set up around the run, as <path>.py:<name> or <module>:<name>, followed by arguments.")
@click.option("--internal-inside-unshare", hidden=True, is_flag=True, default=False,
              help="Internal re-exec marker. ensure_namespace_availability passes it after entering a private "
                   "mount namespace, so the re-executed runner does not create another. Local and CI runs use "
                   "the same path.")
def main(app: str, factory_reset: bool, factory_reset_app_only: bool, app_args: str,
         app_ready_pattern: str, app_stdin_pipe: str, script: str, script_args: str,
         script_gdb: bool, quiet: bool, load_from_env: str | None, run: tuple[str, ...], tags: tuple[str, ...],
         ip_packet_capture: bool, ip_packet_capture_dir: pathlib.Path, app_filter: str | None, pre_existing_fabric: bool,
         environment: str | None, internal_inside_unshare: bool) -> None:
    """Run the configured Matter Python test."""
    if run and tags:
        raise click.BadOptionUsage("tags", "--run and --tag can't be combined: --run names the runs whatever their tags.")
    try:
        tag_filter = TagFilter.parse(tags)
    except ValueError as e:
        raise click.BadParameter(str(e), param_hint="--tag")
    if load_from_env:
        reader = MetadataReader(load_from_env)
        try:
            runs = reader.parse_script(script)
        except RunArgumentsError as e:
            raise click.ClickException(str(e))
    else:
        runs = [
            Metadata(
                py_script_path=script,
                run="cmd-run",
                app=app,
                app_args=app_args,
                app_ready_pattern=app_ready_pattern,
                app_stdin_pipe=app_stdin_pipe,
                script_args=script_args,
                script_gdb=script_gdb,
                pre_existing_fabric=pre_existing_fabric,
                environment=environment,
            )
        ]

    if not runs:
        raise click.ClickException(
            "No valid runs were found. Make sure you add runs to your file, see "
            "https://github.com/project-chip/connectedhomeip/blob/master/docs/testing/python.md document for reference/example.")

    if run:
        # Filter runs based on the command line arguments
        runs = [r for r in runs if r.run in run]
    else:
        for r in runs:
            if not tag_filter.matches(r.tags):
                log.info("Skipping run '%s' (tags: %s), it doesn't match '%s'; select it with --run %s",
                         r.run, ", ".join(r.tags), tag_filter, r.run)
        runs = [r for r in runs if tag_filter.matches(r.tags)]

    if app_filter:
        allowed_apps = [s.strip() for s in app_filter.split(',')]
        allowed_apps_with_format = [f"${{{app}}}" for app in allowed_apps]
        # Match the app as the script names it ("${APP_NAME}"), since parse_script() replaces the name with its path.
        script_apps = {name: args.get("app", "") for name, args in extract_runs_args(script).items()}
        runs = [r for r in runs if script_apps.get(r.run) in allowed_apps_with_format]

    if not runs:
        raise click.ClickException(
            f"No runs left to execute in '{script}' after --run, --tag and --app-filter. "
            "Name a run with --run to execute it whatever its tags.")

    # Override runs Metadata with the command line options
    for run in runs:
        if factory_reset is not None:
            run.factory_reset = factory_reset
        if factory_reset_app_only is not None:
            run.factory_reset_app_only = factory_reset_app_only
        if script_gdb is not None:
            run.script_gdb = script_gdb
        if quiet is not None:
            run.quiet = quiet
        if pre_existing_fabric:
            run.pre_existing_fabric = pre_existing_fabric

    runs_with_commissioning_args = [(run, *run_commissioning_args(run)) for run in runs]
    for run, method, _, _, _ in runs_with_commissioning_args:
        if run.environment and bool(run.app) and method in (CommissioningMethod.BLE_WIFI, CommissioningMethod.BLE_THREAD):
            label = "BLE-WiFi" if method == CommissioningMethod.BLE_WIFI else "BLE-Thread"
            raise click.ClickException(
                f"Run '{run.run}' can't name an environment: {label} commissioning sets up its own")
    uses_linux_isolated_env = any(
        bool(run.app) and method in (CommissioningMethod.BLE_WIFI, CommissioningMethod.BLE_THREAD)
        for run, method, _, _, _ in runs_with_commissioning_args
    )
    if uses_linux_isolated_env:
        if sys.platform != "linux":
            raise click.ClickException("BLE-WiFi and BLE-Thread commissioning are only supported on Linux")
        from matter.testing.linux import ensure_namespace_availability, ensure_private_state

        if not internal_inside_unshare:
            ensure_namespace_availability(isolate_root=True)
        ensure_private_state()

    for run, commissioning_method, wifi_ssid, wifi_passphrase, thread_dataset_hex in runs_with_commissioning_args:
        log.info("Executing '%s' '%s'", run.py_script_path.split('/')[-1], run.run)
        if SLOW_TAG in run.tags:
            log.warning("SLOW run '%s' is executing. Be patient...", run.run)
        if run.environment:
            run_environment = load_run_environment(run.environment)
        elif bool(run.app) and commissioning_method == CommissioningMethod.BLE_WIFI:
            run_environment = linux_ble_wifi_environment(wifi_ssid, wifi_passphrase)
        elif bool(run.app) and commissioning_method == CommissioningMethod.BLE_THREAD:
            run_environment = linux_ble_thread_environment(thread_dataset_hex)
        else:
            run_environment = contextlib.nullcontext(((), ()))
        with run_environment as (app_command_prefix, test_command_prefix):
            main_impl(run.app, run.factory_reset, run.factory_reset_app_only, run.app_args or "", run.app_ready_pattern,
                      run.app_stdin_pipe, run.py_script_path, run.script_args or "", run.script_gdb, ip_packet_capture,
                      ip_packet_capture_dir, run_timeout(run), run.quiet, run.run, run.pre_existing_fabric,
                      app_command_prefix, test_command_prefix)


class AppRestartMonitor:
    """Monitors a temporary flag file to handle factory reset and restart requests from the test script.

    Runs a background daemon thread that periodically checks for the existence of the restart_flag_file.
    If the file holds a known request, it triggers a factory reset of the app (and optionally controller
    config/storage) and restarts the app process, then removes the flag file. Unknown content is rewritten
    as "rejected: <content>", which wait_for_restart_flag_file_removal() reports as a test failure.
    """

    def __init__(self, restart_flag_file: str):
        self.restart_flag_file = restart_flag_file
        self.app_manager_ref: list[AppProcessManager] | None = None
        self.app_manager_lock: threading.Lock | None = None
        self.config: TestRunConfig | None = None
        self.stop_event = threading.Event()
        self.thread: threading.Thread | None = None

    def start(self, app_manager_ref: list[AppProcessManager], app_manager_lock: threading.Lock,
              config: TestRunConfig) -> None:
        self.app_manager_ref = app_manager_ref
        self.app_manager_lock = app_manager_lock
        self.config = config
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def stop(self, timeout_sec: float = 2.0) -> None:
        if self.thread and self.thread.is_alive():
            log.info("Stopping app restart monitor thread")
            self.stop_event.set()
            self.thread.join(timeout_sec)

    def _claim_flag_file(self, expected_content: str) -> str | None:
        """Atomically take the current flag file, but only if it still holds expected_content.

        Returns the path of the claimed file, or None if the flag file is gone or holds something else. A different
        (newer) request is put back at the flag path, unless an even newer one has already replaced it.
        Between the claim and a put back the flag path is briefly absent, which a waiting test reads as completion.
        The match is on content only: a second, identical request (e.g. "restart" again) published while the first
        is acted on matches the claim and is removed as if it had been acted on.
        """
        claim = f"{self.restart_flag_file}.claim"
        try:
            os.replace(self.restart_flag_file, claim)
        except FileNotFoundError:
            return None
        try:
            with open(claim, encoding="utf-8", errors="replace") as f:
                if f.read().strip() == expected_content:
                    return claim
        except BaseException:
            self._restore_claim(claim)
            raise
        self._restore_claim(claim)
        return None

    def _restore_claim(self, claim: str) -> None:
        try:
            os.link(claim, self.restart_flag_file)
        except FileExistsError:
            # An even newer request was published; keep it and drop the claimed one.
            os.unlink(claim)
            return
        except OSError:
            # The link failed for another reason. Recreate the request at the flag path only while that path is
            # still free (O_EXCL), so a request published meanwhile is never overwritten by this older one.
            self._recreate_claim(claim)
            return
        os.unlink(claim)

    def _recreate_claim(self, claim: str) -> None:
        """Puts a claimed request back at the flag path without ever writing to, or removing, the flag path itself.

        The content is copied into a unique sibling, which is then linked to the flag path. A link never overwrites, so a
        newer request already at the flag path wins, and a failed write only ever touches the sibling.
        """
        copy = f"{claim}.recreate-{uuid.uuid4().hex}"
        try:
            with open(claim, "rb") as f:
                content = f.read()
            fd = os.open(copy, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o666)
            with os.fdopen(fd, "wb") as f:
                f.write(content)
            os.link(copy, self.restart_flag_file)
        except FileExistsError:
            # A newer request is already at the flag path; it supersedes the claimed one.
            os.unlink(claim)
        except OSError as e:
            # Keep the claim rather than lose or overwrite a request; the wait reports a stranded claim.
            log.error("Could not restore restart request from '%s': %s", claim, e)
        else:
            os.unlink(claim)
        finally:
            with contextlib.suppress(OSError):
                os.unlink(copy)

    def _publish_rejection(self, content: str) -> None:
        rejected_path = f"{self.restart_flag_file}.rejected"
        try:
            # O_EXCL never follows a symlink planted at this path; unlinking first removes such a link, not its target.
            with contextlib.suppress(FileNotFoundError):
                os.unlink(rejected_path)
            fd = os.open(rejected_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o666)
            with os.fdopen(fd, "w", encoding="utf-8", errors="replace") as f:
                f.write(f"rejected: {content}")
            # Only replace the flag file if it still holds the unknown content, not a request published since the read.
            claim = self._claim_flag_file(content)
            if claim is not None:
                try:
                    # A link never overwrites, so a request published after the claim keeps the flag path.
                    os.link(rejected_path, self.restart_flag_file)
                except FileExistsError:
                    # A newer request was published since the claim; it wins, and the unknown content is dropped.
                    os.unlink(claim)
                    return
                except BaseException:
                    self._restore_claim(claim)
                    raise
                os.unlink(claim)
        except OSError:
            pass  # Retried on the next poll.
        finally:
            # After a successful link the flag path holds its own link to the marker, so the sibling always goes.
            with contextlib.suppress(OSError):
                os.unlink(rejected_path)

    def _run(self) -> None:
        unknown_polls, unknown_content = 0, None
        while not self.stop_event.is_set():
            # Try to read the restart flag file
            if not os.path.exists(self.restart_flag_file):
                unknown_polls = 0
                self.stop_event.wait(0.5)
                continue

            try:
                with open(self.restart_flag_file, encoding="utf-8", errors="replace") as f:
                    flag_file_content = f.read().strip()
            except FileNotFoundError:
                unknown_polls = 0
                continue

            # Determine reset type and remove app/ctrl config and storage
            reset_type = None
            if flag_file_content == "factory reset":
                reset_type = FactoryResetType.AppAndController
            elif flag_file_content == "factory reset app only":
                reset_type = FactoryResetType.AppOnly
            elif flag_file_content != "restart":
                pending = flag_file_content.startswith("rejected: ") or any(
                    request.startswith(flag_file_content) for request in ("restart", "factory reset", "factory reset app only"))
                if pending:
                    unknown_polls = 0
                else:
                    unknown_polls = unknown_polls + 1 if flag_file_content == unknown_content else 1
                    unknown_content = flag_file_content
                if unknown_polls == 3:
                    log.error("Rejecting unknown restart request '%s'", flag_file_content)
                if unknown_polls >= 3:
                    self._publish_rejection(flag_file_content)
                self.stop_event.wait(0.1)
                continue

            unknown_polls = 0
            if reset_type:
                factory_reset_config_removal(self.config.app_args, self.config.script_args, reset_type)

            # Restart the app
            log.info("Restarting app '%s'...", self.config.app)
            new_app_manager = AppProcessManager(self.config)
            self.app_manager_ref[0].stop()
            with self.app_manager_lock:
                new_app_manager.start()
                self.app_manager_ref[0] = new_app_manager

            # Successfully acted on the flag file, remove to prevent multiple restarts. A request published
            # while the app restarted is put back instead, to be handled by the next iteration.
            try:
                claim = self._claim_flag_file(flag_file_content)
                if claim is not None:
                    os.unlink(claim)
            except OSError as e:
                log.error("Could not remove restart flag file '%s': %s", self.restart_flag_file, e)
            log.info("%s requested by test script", flag_file_content.capitalize())

            # Action complete, continue monitoring for additional restart requests
            log.info("%s completed, continuing to monitor for additional requests", flag_file_content.capitalize())


def main_impl(app: str, factory_reset: bool, factory_reset_app_only: bool, app_args: str,
              app_ready_pattern: str, app_stdin_pipe: str, script: str, script_args: str,
              script_gdb: bool, ip_packet_capture: bool, ip_packet_capture_dir: pathlib.Path,
              run_timeout: float, quiet: bool, run_name: str, pre_existing_fabric: bool = False,
              app_command_prefix: tuple[str, ...] = (), test_command_prefix: tuple[str, ...] = ()):

    app_args = app_args.replace('{SCRIPT_BASE_NAME}', os.path.splitext(os.path.basename(script))[0])
    script_args = script_args.replace('{SCRIPT_BASE_NAME}', os.path.splitext(os.path.basename(script))[0])

    # Generate unique test run ID to avoid conflicts in concurrent test runs
    test_run_id = str(uuid.uuid4())[:8]  # Use first 8 characters for shorter paths
    restart_flag_file = f"/tmp/chip_test_restart_app_{test_run_id}"

    script_name = pathlib.Path(script).name.removesuffix('.py')
    tcpdump_capture_filename = ip_packet_capture_dir / f"tcpdump_{script_name}-{os.getpid()}-{run_name}.pcap"

    tcpdump = IpPacketCaptureManager(pathlib.Path(tcpdump_capture_filename))

    if ip_packet_capture:
        tcpdump.start()

    # Remove app config and storage if factory reset is requested
    if factory_reset or factory_reset_app_only:
        reset_type = FactoryResetType.AppAndController if factory_reset else FactoryResetType.AppOnly
        factory_reset_config_removal(app_args, script_args, reset_type)

    app_manager_ref = None
    app_manager_lock = threading.Lock()
    app_exit_code = 0
    stream_output = sys.stdout.buffer
    if quiet:
        stream_output = io.BytesIO()

    restart_monitor = AppRestartMonitor(restart_flag_file)
    if app:
        if not os.path.exists(app):
            if app is None:
                raise FileNotFoundError(f"{app} not found")
        app_config = TestRunConfig(app, app_args, script_args, app_ready_pattern, stream_output, app_stdin_pipe,
                                   app_command_prefix)
        app_manager = AppProcessManager(app_config)
        app_manager.start()
        app_manager_ref = [app_manager]
        restart_monitor.start(app_manager_ref, app_manager_lock, app_config)

    # TODO: Remove this below workaround once we understand if mobile-device-test needs to be run through Cirque and through this script for CI test pipeline, task PR: https://github.com/project-chip/matter-test-scripts/issues/681
    if "mobile-device-test.py" not in script:
        script_args += f" --restart-flag-file {restart_flag_file}"

    if pre_existing_fabric:
        # Some devices (custom commissioning) may show up at cert with a fabric already on the device
        # to simulate this in the CI, this option allows the user to pre-commission the device onto
        # an ephemeral fabric.
        # This is done using the commission-only-re-open-window flag in the device testing framework.
        # That flag commissions the device and then re-opens the commissioning window with the same
        # discriminator and passcode.
        p = matter_test_args_parser()
        args, _ = p.parse_known_args(shlex.split(script_args))

        if not args.commissioning_method or args.commissioning_method != "on-network":
            raise click.ClickException(
                "When using --pre-existing-fabric, script-args must include --commissioning-method on-network."
            )

        commission_tokens = shlex.split(script_args)
        storage_path_found = False
        for idx, token in enumerate(commission_tokens):
            if token == '--storage-path':
                if idx + 1 < len(commission_tokens):
                    path_val = commission_tokens[idx + 1]
                    name, ext = os.path.splitext(path_val)
                    commission_tokens[idx + 1] = f"{name}_pre{ext}"
                    storage_path_found = True
            elif token.startswith('--storage-path='):
                path_val = token.split('=', 1)[1]
                name, ext = os.path.splitext(path_val)
                commission_tokens[idx] = f"--storage-path={name}_pre{ext}"
                storage_path_found = True

        if not storage_path_found:
            commission_tokens.extend(['--storage-path', './admin_storage_pre.json'])

        commission_command = [
            sys.executable, "-X", "faulthandler",
            script,
            "--fail-on-skipped",
            "--paa-trust-store-path",
            os.path.join(DEFAULT_CHIP_ROOT, MATTER_DEVELOPMENT_PAA_ROOT_CERTS),
            "--commission-only-re-open-window"
        ] + commission_tokens

        log.info(
            "Running python script to commission device on a pre-existing fabric and "
            "open commissioning window...")
        commission_command = [*test_command_prefix, *commission_command]
        log.info("Command: %s", ' '.join(commission_command))
        commission_proc = Subprocess(commission_command[0], *commission_command[1:],
                                     output_cb=process_mon_output, f_stdout=stream_output, f_stderr=stream_output)
        commission_proc.start()
        commission_exit = commission_proc.wait(120)
        if commission_exit != 0:
            log.error("Commissioning run failed with exit code %d", commission_exit)
            sys.exit(commission_exit)

    script_command = [
        script,
        "--fail-on-skipped",
        "--paa-trust-store-path", os.path.join(DEFAULT_CHIP_ROOT, MATTER_DEVELOPMENT_PAA_ROOT_CERTS)
    ] + shlex.split(script_args)

    if script_gdb:
        #
        # When running through Popen, we need to preserve some space-delimited args to GDB as a single logical argument.
        # To do that, let's use '|' as a placeholder for the space character so that the initial split will not tokenize them,
        # and then replace that with the space char there-after.
        #
        script_command = ("gdb -batch -return-child-result -q -ex run -ex "
                          "thread|apply|all|bt --args python3".split() + script_command)
    else:
        script_command = "/usr/bin/env python3 -X faulthandler".split() + script_command

    final_script_command = [*test_command_prefix, *(i.replace('|', ' ') for i in script_command)]

    test_script_process = Subprocess(final_script_command[0], *final_script_command[1:],
                                     output_cb=process_test_script_output,
                                     f_stdout=stream_output,
                                     f_stderr=stream_output)
    test_script_process.start()
    test_script_process.p.stdin.close()

    try:
        try:
            test_script_exit_code = test_script_process.wait(run_timeout)
        except TimeoutError as e:
            log.exception("%r", e)
            test_script_exit_code = -1  # Trigger error codepath

        if test_script_exit_code != 0:
            log.error("Test script exited with returncode %d", test_script_exit_code)

        restart_monitor.stop()

        # Get the current app manager if it exists
        current_app_manager = None
        if app_manager_ref:
            with app_manager_lock:
                current_app_manager = app_manager_ref[0]

        if current_app_manager:
            log.info("Stopping app with SIGTERM")
            current_app_manager.stop()
            if current_app_manager.get_process():
                app_exit_code = current_app_manager.get_process().returncode

        # We expect both app and test script should exit with 0
        exit_code = test_script_exit_code or app_exit_code

        if tcpdump and exit_code == 0:
            # Delete packet captures from successful runs
            tcpdump.keep_dumpfile = False

        if quiet:
            if exit_code:
                sys.stdout.write(stream_output.getvalue().decode('utf-8', errors='replace'))
            else:
                log.info("Test completed successfully")

        if exit_code != 0:
            log.error("SUBPROCESS failure: ")
            log.error("  TEST SCRIPT: %d (%r)", test_script_exit_code, final_script_command)
            log.error("  APP:         %d (%r)", app_exit_code,
                      [*app_command_prefix, app, *shlex.split(app_args)])
            sys.exit(exit_code)

    finally:
        restart_monitor.stop()

        tcpdump.stop()

        # Clean up any leftover flag files if they exist - ensure this always executes
        log.info("Cleaning up flag files")
        for path in (restart_flag_file, f"{restart_flag_file}.rejected", f"{restart_flag_file}.claim",
                     *glob.glob(glob.escape(restart_flag_file) + ".claim.recreate-*")):
            if os.path.exists(path):
                try:
                    os.unlink(path)
                    log.info("Cleaned up flag file: '%s'", path)
                except Exception as e:
                    log.warning("Failed to clean up flag file '%s': %r", path, e)


# Where factory reset looks for app and controller state.
FACTORY_RESET_TMP_DIR = "/tmp"


def factory_reset_tmp_paths() -> typing.Generator[str, None, None]:
    """Yield the app and controller state files and directories in FACTORY_RESET_TMP_DIR."""
    # Preserve runner-owned control files and sockets.
    runner_files = ('chip_test_restart_app', 'chip-dbus-')
    yield from (f for f in glob.glob(os.path.join(FACTORY_RESET_TMP_DIR, 'chip*'))
                if not os.path.basename(f).startswith(runner_files))
    yield from glob.glob(os.path.join(FACTORY_RESET_TMP_DIR, 'repl*'))
    yield from glob.glob(os.path.join(FACTORY_RESET_TMP_DIR, 'openthread-simulation', '*.flash'))


class FactoryResetType(enum.Enum):
    """Type of factory reset to perform."""
    AppOnly = 0
    AppAndController = 1

    def storage_files(self, app_args: str, script_args: str) -> typing.Generator[str, None, None]:
        """Yield the storage files named in the app and script arguments to remove for this reset type."""
        if match := re.search(r"--KVS (?P<path>[^ ]+)", app_args):
            yield match.group("path")

        if self == FactoryResetType.AppAndController:
            # Controller storage
            if match := re.search(r"--storage-path (?P<path>[^ ]+)", script_args):
                yield match.group("path")


def factory_reset_config_removal(app_args: str, script_args: str, reset_type: FactoryResetType = None):
    """Handles app factory reset requests by removing configuration and storage files and directories.

    Only state in FACTORY_RESET_TMP_DIR is removed recursively. A directory passed as e.g. --storage-path makes the
    reset fail instead.
    """
    for path in factory_reset_tmp_paths():
        log.info("Removing config/storage file, path: '%s'...", path)
        if os.path.isdir(path) and not os.path.islink(path):
            with contextlib.suppress(FileNotFoundError):
                shutil.rmtree(path)
        else:
            pathlib.Path(path).unlink(missing_ok=True)
    for path in reset_type.storage_files(app_args, script_args):
        log.info("Removing config/storage file, path: '%s'...", path)
        pathlib.Path(path).unlink(missing_ok=True)


if __name__ == '__main__':
    coloredlogs.install(level='INFO')
    main(auto_envvar_prefix='CHIP')
