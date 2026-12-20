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

PTY <-> AF_UNIX raw H4 bridge for Silicon Labs BGAPI-over-UART apps inside
Cirque Docker containers (where /dev/virtual_bt/hci_bridge.sock proxies directly
to the container's dedicated VirtualBluetoothServer controller).
"""

import contextlib
import errno
import os
import pty
import select
import signal
import socket
import sys
import tty


_MAX_PENDING_BYTES = 64 * 1024


def _unlink_if_owned(symlink_path: str, slave_name: str) -> None:
    try:
        target = os.readlink(symlink_path)
    except OSError:
        return
    if target == slave_name:
        with contextlib.suppress(OSError):
            os.unlink(symlink_path)


def run_bridge(symlink_path: str, unix_socket_path: str) -> int:
    master_fd, slave_fd = pty.openpty()
    tty.setraw(master_fd)
    tty.setraw(slave_fd)
    slave_name = os.ttyname(slave_fd)
    os.chmod(slave_name, 0o666)

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        sock.connect(unix_socket_path)
        if os.path.lexists(symlink_path):
            os.unlink(symlink_path)
        os.symlink(slave_name, symlink_path)
        os.set_blocking(master_fd, False)
        os.set_blocking(sock.fileno(), False)

        running = True

        def _stop(*_args: object) -> None:
            nonlocal running
            running = False

        signal.signal(signal.SIGTERM, _stop)
        signal.signal(signal.SIGINT, _stop)
        print(f'[silabs_pty_unix_bridge] {symlink_path} -> {slave_name} <-> {unix_socket_path}', flush=True)

        pty_to_sock = bytearray()
        sock_to_pty = bytearray()

        while running:
            rlist_in = []
            wlist_in = []
            if len(pty_to_sock) < _MAX_PENDING_BYTES:
                rlist_in.append(master_fd)
            if len(sock_to_pty) < _MAX_PENDING_BYTES:
                rlist_in.append(sock)
            if pty_to_sock:
                wlist_in.append(sock)
            if sock_to_pty:
                wlist_in.append(master_fd)

            rlist, wlist, _ = select.select(rlist_in, wlist_in, [], 0.1)

            if sock in wlist and pty_to_sock:
                try:
                    sent = sock.send(pty_to_sock)
                except BlockingIOError:
                    sent = 0
                except OSError:
                    break
                if sent > 0:
                    del pty_to_sock[:sent]

            if master_fd in wlist and sock_to_pty:
                try:
                    written = os.write(master_fd, sock_to_pty)
                except BlockingIOError:
                    written = 0
                except OSError as exc:
                    if exc.errno == errno.EIO:
                        sock_to_pty.clear()
                        written = 0
                    else:
                        break
                if written > 0:
                    del sock_to_pty[:written]

            if master_fd in rlist:
                try:
                    chunk = os.read(master_fd, 4096)
                except BlockingIOError:
                    chunk = None
                except OSError as exc:
                    if exc.errno == errno.EIO:
                        chunk = None
                    else:
                        break
                if chunk is not None:
                    if not chunk:
                        break
                    pty_to_sock.extend(chunk)

            if sock in rlist:
                try:
                    chunk = sock.recv(4096)
                except BlockingIOError:
                    chunk = None
                except OSError:
                    break
                if chunk is not None:
                    if not chunk:
                        break
                    sock_to_pty.extend(chunk)
    finally:
        _unlink_if_owned(symlink_path, slave_name)
        with contextlib.suppress(OSError):
            sock.close()
        for fd in (master_fd, slave_fd):
            with contextlib.suppress(OSError):
                os.close(fd)
    return 0


def main() -> int:
    if len(sys.argv) != 3:
        sys.stderr.write(f'Usage: {sys.argv[0]} <pty_symlink_path> <unix_socket_path>\n')
        return 1
    return run_bridge(sys.argv[1], sys.argv[2])


if __name__ == '__main__':
    raise SystemExit(main())
