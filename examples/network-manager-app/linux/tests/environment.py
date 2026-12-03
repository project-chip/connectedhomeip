#
# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

"""Test runner environments for the OpenWrt network-manager-app tests.

Used through the `environment` CI test argument of run_python_test.py, e.g.
`environment: examples/network-manager-app/linux/tests/environment.py:UbusEnvironment ${OPENWRT_ROOTFS}`.
"""

import pathlib
import subprocess

RUN_IN_ROOTFS = pathlib.Path(__file__).resolve().parent / "run-in-rootfs"
UBUS_SOCKET = pathlib.Path("/tmp/run/ubus/ubus.sock")  # /tmp is shared with the chroot, see run-in-rootfs
STOP_TIMEOUT_S = 5


class UbusEnvironment:
    """Runs ubusd from the OpenWrt rootfs for the duration of a test run.

    The app and the test's ubus fixtures connect to it through /tmp/run/ubus/ubus.sock.
    netman-openwrt-app waits for the socket, so entering doesn't.
    """

    def __init__(self, rootfs: str):
        self.rootfs = pathlib.Path(rootfs)
        self.ubusd: subprocess.Popen | None = None

    def __enter__(self):
        # Fails early, with run-in-rootfs's error, if the chroot can't be set up at all.
        if subprocess.run([str(RUN_IN_ROOTFS), str(self.rootfs), "/bin/true"]).returncode != 0:
            raise RuntimeError(f"can't run commands in the OpenWrt rootfs {self.rootfs}")
        UBUS_SOCKET.parent.mkdir(parents=True, exist_ok=True)
        UBUS_SOCKET.unlink(missing_ok=True)
        self.ubusd = subprocess.Popen([str(RUN_IN_ROOTFS), str(self.rootfs), "/sbin/ubusd"])
        return (), ()

    def __exit__(self, *exc_info):
        self.ubusd.terminate()
        try:
            self.ubusd.wait(STOP_TIMEOUT_S)
        except subprocess.TimeoutExpired:
            self.ubusd.kill()
            self.ubusd.wait()
        finally:
            UBUS_SOCKET.unlink(missing_ok=True)
