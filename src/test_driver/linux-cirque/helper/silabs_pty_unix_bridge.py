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

import array
import contextlib
import errno
import fcntl
import os
import pty
import select
import signal
import socket
import sys
import termios
import time
import tty

_MAX_PENDING_BYTES = 64 * 1024
_EOF_DRAIN_TIMEOUT_S = 1.0
_PTY_LDISC_SETTLE_S = 0.025


def _unlink_if_owned(symlink_path: str, slave_name: str) -> None:
    try:
        target = os.readlink(symlink_path)
    except OSError:
        return
    if target == slave_name:
        with contextlib.suppress(OSError):
            os.unlink(symlink_path)


def _ioctl_int(fd: int, request: int) -> int:
    buf = array.array('i', [0])
    try:
        fcntl.ioctl(fd, request, buf)
    except OSError:
        return 0
    return max(0, int(buf[0]))


def _pty_kernel_pending_bytes(master_fd: int, slave_fd: int) -> int:
    return (
        _ioctl_int(master_fd, termios.TIOCOUTQ)
        + _ioctl_int(slave_fd, termios.FIONREAD)
    )


def run_bridge(symlink_path: str, unix_socket_path: str) -> int:
    master_fd, slave_fd = pty.openpty()
    tty.setraw(master_fd)
    tty.setraw(slave_fd)
    slave_name = os.ttyname(slave_fd)
    os.chmod(slave_name, 0o600)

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
        sock_eof = False
        pty_eof = False
        sock_write_closed = False
        pty_write_closed = False
        drain_deadline: float | None = None
        last_pty_write_at: float | None = None

        def _begin_drain() -> None:
            nonlocal drain_deadline
            if drain_deadline is None:
                drain_deadline = time.monotonic() + _EOF_DRAIN_TIMEOUT_S

        while running:
            if (sock_eof or pty_eof) and not pty_to_sock and not sock_to_pty:
                if sock_eof and not pty_write_closed:
                    now = time.monotonic()
                    ldisc_settling = (
                        last_pty_write_at is not None
                        and (now - last_pty_write_at) < _PTY_LDISC_SETTLE_S
                    )
                    if (
                        _pty_kernel_pending_bytes(master_fd, slave_fd) > 0
                        or ldisc_settling
                    ):
                        if drain_deadline is not None and now >= drain_deadline:
                            break
                        remaining = (
                            max(0.0, drain_deadline - now)
                            if drain_deadline is not None
                            else 0.01
                        )
                        time.sleep(min(0.005, remaining))
                        continue
                break
            if drain_deadline is not None and time.monotonic() >= drain_deadline:
                break

            rlist_in = []
            wlist_in = []
            if not sock_eof and not pty_eof:
                if len(pty_to_sock) < _MAX_PENDING_BYTES:
                    rlist_in.append(master_fd)
                if len(sock_to_pty) < _MAX_PENDING_BYTES:
                    rlist_in.append(sock)
            if pty_to_sock and not sock_write_closed:
                wlist_in.append(sock)
            if sock_to_pty and not pty_write_closed:
                wlist_in.append(master_fd)
            if not rlist_in and not wlist_in:
                break

            timeout = 0.1
            if drain_deadline is not None:
                timeout = max(0.0, min(0.1, drain_deadline - time.monotonic()))
            rlist, wlist, _ = select.select(rlist_in, wlist_in, [], timeout)

            if sock in wlist and pty_to_sock:
                try:
                    sent = sock.send(pty_to_sock)
                except BlockingIOError:
                    sent = 0
                except OSError:
                    pty_to_sock.clear()
                    sock_write_closed = True
                    sock_eof = True
                    _begin_drain()
                    sent = 0
                if sent > 0:
                    del pty_to_sock[:sent]

            if master_fd in wlist and sock_to_pty:
                try:
                    written = os.write(master_fd, sock_to_pty)
                except BlockingIOError:
                    written = 0
                except OSError as exc:
                    sock_to_pty.clear()
                    written = 0
                    if exc.errno != errno.EIO:
                        pty_write_closed = True
                        pty_eof = True
                        _begin_drain()
                if written > 0:
                    del sock_to_pty[:written]
                    last_pty_write_at = time.monotonic()

            if master_fd in rlist:
                try:
                    chunk = os.read(master_fd, 4096)
                except BlockingIOError:
                    chunk = None
                except OSError as exc:
                    if exc.errno == errno.EIO:
                        chunk = None
                    else:
                        pty_eof = True
                        _begin_drain()
                        chunk = None
                if chunk is not None:
                    if not chunk:
                        pty_eof = True
                        _begin_drain()
                    else:
                        pty_to_sock.extend(chunk)

            if sock in rlist:
                try:
                    chunk = sock.recv(4096)
                except BlockingIOError:
                    chunk = None
                except OSError:
                    sock_eof = True
                    _begin_drain()
                    chunk = None
                if chunk is not None:
                    if not chunk:
                        sock_eof = True
                        _begin_drain()
                    else:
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
