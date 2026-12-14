#!/usr/bin/env python3

#
#    Copyright (c) 2024 Project CHIP Authors
#    All rights reserved.
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#        http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.
#

# This is used to restart the remote device in cirque test

import contextlib
import logging
import os
import shlex
import sys
import threading
import time

with contextlib.suppress(ImportError):
    import paramiko

CHIP_REPO = os.path.join(os.path.abspath(
    os.path.dirname(__file__)), "..", "..", "..", "..", "..")

logger = logging.getLogger("CirqueRestartRemoteDevice")
logger.setLevel(logging.INFO)

sh = logging.StreamHandler()
sh.setFormatter(
    logging.Formatter(
        '%(asctime)s [%(name)s] %(levelname)s %(message)s'))
sh.setStream(sys.stdout)
logger.addHandler(sh)


class restartRemoteDevice(threading.Thread):
    def __init__(self, remote_ip: str, ssh_port: int, user: str, password: str, remote_server_app: str,
                 extra_args: str):
        super().__init__()
        self.remote_ip = remote_ip
        self.ssh_port = ssh_port
        self.user = user
        self.password = password
        self.remote_server_app = remote_server_app
        self.extra_args = extra_args

    def run(self):
        client = paramiko.SSHClient()
        client.set_missing_host_key_policy(paramiko.AutoAddPolicy())
        try:
            client.connect(self.remote_ip, self.ssh_port, self.user, self.password)
            client.exec_command(
                f"kill \"$(ps aux | grep -E \'out/debug/{self.remote_server_app}\' | grep -v grep | grep -v gdb | "
                "awk \'{print $2}\')\"")
            time.sleep(1)
            stdin, stdout, stderr = client.exec_command(
                f"ps aux | grep -E \'out/debug/standalone/{self.remote_server_app}\' | grep -v grep | grep -v gdb | "
                "awk \'{print $2}\'")
            if not stdout.read().decode().strip():
                logger.info("Succeed to kill remote process %s", self.remote_server_app)
            else:
                logger.error("Failed to kill remote process %s", self.remote_server_app)

            env_parts = []
            for var in ("GCOV_PREFIX", "GCOV_PREFIX_STRIP"):
                val = os.environ.get(var)
                if val:
                    env_parts.append(f"{var}={shlex.quote(val)}")
            env_prefix = f"env {' '.join(env_parts)} " if env_parts else ""
            # Keep gdb crash backtraces while passing SIGTERM through to the
            # inferior so gcov .gcda files still flush on container teardown.
            gdb_wrapper = (
                'gdb -batch -return-child-result -q -ex "set pagination off" '
                '-ex "handle SIGTERM nostop noprint pass" '
                '-ex "python import signal; signal.signal(signal.SIGTERM, signal.SIG_IGN)" '
                '-ex run -ex "thread apply all bt" --args '
            )
            app_path = shlex.quote(os.path.join(CHIP_REPO, "out/debug", self.remote_server_app))
            restart_remote_device_command = (
                f"CHIPCirqueDaemon.py -- run {env_prefix}{gdb_wrapper}{app_path} {self.extra_args}"
            )
            client.exec_command(restart_remote_device_command)

        finally:
            client.close()
