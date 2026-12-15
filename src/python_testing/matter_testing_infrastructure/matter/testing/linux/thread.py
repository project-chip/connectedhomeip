#
#    Copyright (c) 2026 Project CHIP Authors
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

import contextlib
import logging
import re
import subprocess
import threading
import time
from re import Pattern

from matter.testing.concurrency.context import TerminablePopen
from matter.testing.tasks import SubprocessKind

from .namespace import IsolatedNetworkNamespace

log = logging.getLogger(__name__)


class ThreadBorderRouter(TerminablePopen[str]):

    # The Thread radio simulation node id, choose other if there is a conflict.
    NODE_ID = 9

    def __init__(self, dataset: str, ns: IsolatedNetworkNamespace):
        self._event = threading.Event()
        self._event.set()
        self._pattern: Pattern[str] | None = None
        self._netns_app = ns.netns_for_subprocess_kind(SubprocessKind.APP)
        self._link_name_app = ns.app_link.name
        self._dataset = dataset
        self._datadir = '/tmp/otbr-agent'

        radio_url = f'spinel+hdlc+forkpty:///usr/bin/env?forkpty-arg=ot-rcp&forkpty-arg={self.NODE_ID}'
        cmd = self._netns_app.wrap_cmd(['otbr-agent', '--data-path', self._datadir, '-d7',
                                       '-v', '-i', f'-B{self._link_name_app}', radio_url])
        super().__init__(lambda: subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                                  stderr=subprocess.PIPE, text=True, encoding='UTF-8'))

    def resource_start(self) -> subprocess.Popen[str]:
        process = super().resource_start()

        threading.Thread(name="OTBRReadStderr", target=self._otbr_read_stderr, args=(process,), daemon=True).start()

        self.expect(r'Co-processor version:', timeout=20)
        self.join_network(self._dataset)

        return process

    def _command(self, cmd: str) -> list[str]:
        assert self._process is not None and self._process.stdin is not None and self._process.stdout is not None
        self._process.stdin.write(f'{cmd}\n')
        self._process.stdin.flush()

        lines: list[str] = []
        first = True
        while (raw := self._process.stdout.readline()):
            # OpenThread CLI emits "> " without a trailing newline after each command.
            line = raw.rstrip('\r\n').removeprefix('> ')
            if first:
                first = False
                # Readline echoes input lines back to stdout even on a pipe.
                if line == cmd:
                    continue
            if line == 'Done':
                return lines
            if line.startswith('Error '):
                raise RuntimeError(f"OTBR CLI command '{cmd}' failed: {line}")
            lines.append(line)
        raise RuntimeError(f"otbr-agent closed stdout during '{cmd}'")

    def join_network(self, dataset: str) -> None:
        for cmd in (
            f'dataset init tlvs {dataset}',
            'dataset commit active',
            'ifconfig up',
            'routerselectionjitter 1',
            'thread start',
            'state leader',
        ):
            self._command(cmd)
        while 'leader' not in self._command('state'):
            time.sleep(1)
        self._command('netdata show')
        self._command('srp server enable')
        while 'running' not in self._command('br state'):
            time.sleep(1)
        log.info('TBR ready')

        self.expect(r'Sent RA on infra netif', timeout=15)

    def expect(self, pattern: str, timeout: float | None = 10) -> None:
        self._pattern = re.compile(pattern)
        self._event.clear()
        if not self._event.wait(timeout):
            raise TimeoutError(f'Failed to expect: {pattern}')

    def _otbr_read_stderr(self, otbr: subprocess.Popen[str]) -> None:
        assert otbr.stderr is not None, "stderr must be set to subprocess.PIPE"
        with contextlib.suppress(ValueError):
            while (line := otbr.stderr.readline()):
                log.info("%s", line.strip())
                if self._event.is_set() or not self._pattern:
                    continue
                if self._pattern.search(line):
                    self._event.set()

    def get_border_agent_port(self) -> int:
        output = '\n'.join(self._command('ba port'))
        match = re.search(r'(\d+)', output)
        if not match:
            raise RuntimeError(f"Failed to parse border agent port from: {output}")
        return int(match.group(1))

    def get_border_agent_host(self) -> str:
        return '10.10.10.1'
