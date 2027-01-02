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

Lightweight stubs for Cirque runtime submodules (`cirque.nodes`,
`cirque.virtual_wifi`) so unit tests importing `AndroidBle*Test` harnesses
can run in minimal Python venvs without `docker` or `pyroute2`, while leaving
pure-Python packages such as `cirque.pcap.oracles` unmocked.
"""

import os
import sys
import types


def install_cirque_runtime_stubs() -> None:
    """Installs minimal `cirque.nodes` / `cirque.virtual_wifi` stubs if needed."""
    repo_root = os.path.abspath(
        os.path.join(os.path.dirname(__file__), '..', '..', '..', '..')
    )
    cirque_repo = os.path.join(repo_root, 'third_party', 'cirque', 'repo')
    if os.path.isdir(cirque_repo) and cirque_repo not in sys.path:
        sys.path.insert(0, cirque_repo)

    try:
        import cirque.nodes.android_diagnostics  # noqa: F401
        import cirque.virtual_wifi.lease  # noqa: F401
        return
    except ImportError:
        pass

    if 'cirque' not in sys.modules:
        cirque_pkg = types.ModuleType('cirque')
        cirque_pkg.__path__ = [os.path.join(cirque_repo, 'cirque')]
        sys.modules['cirque'] = cirque_pkg

    if 'cirque.nodes.android_diagnostics' not in sys.modules:
        nodes_pkg = types.ModuleType('cirque.nodes')
        nodes_pkg.__path__ = []
        android_diag = types.ModuleType('cirque.nodes.android_diagnostics')
        android_diag.save_android_emulator_diagnostics = lambda *args, **kwargs: None
        sys.modules['cirque.nodes'] = nodes_pkg
        sys.modules['cirque.nodes.android_diagnostics'] = android_diag

    if 'cirque.virtual_wifi.lease' not in sys.modules:
        vwifi_pkg = types.ModuleType('cirque.virtual_wifi')
        vwifi_pkg.__path__ = []
        vwifi_lease = types.ModuleType('cirque.virtual_wifi.lease')
        vwifi_lease.get_device_wlan0_ipv4 = lambda *args, **kwargs: '10.0.1.2'
        vwifi_lease.get_device_wlan0_ipv6 = lambda *args, **kwargs: None
        vwifi_lease.wait_for_device_wlan0_ipv4 = lambda *args, **kwargs: '10.0.1.2'
        sys.modules['cirque.virtual_wifi'] = vwifi_pkg
        sys.modules['cirque.virtual_wifi.lease'] = vwifi_lease
