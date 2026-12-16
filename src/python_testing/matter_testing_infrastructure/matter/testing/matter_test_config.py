#
#    Copyright (c) 2025 Project CHIP Authors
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
import pathlib
from dataclasses import dataclass, field
from datetime import timedelta
from importlib.resources.abc import Traversable

from matter.testing.defaults import TestingDefaults


@dataclass
class MatterTestConfig:
    storage_path: pathlib.Path = pathlib.Path(".")
    logs_path: pathlib.Path = pathlib.Path(".")
    paa_trust_store_path: pathlib.Path | None = None
    ble_controller: int | None = None
    commission_only: bool = False
    commission_only_re_open_window: bool = False
    # Commission even when the DUT is already commissioned on this fabric.
    force_commissioning: bool = False
    # Set by the runner when it found the DUT commissioned and did not run the commissioning step.
    commissioning_skipped: bool = False
    # Ask the test runner to snapshot the app's state once commissioning is done (runner use only).
    snapshot_commissioned_state: bool = False
    spec_errata_path: str | Traversable | None = None

    admin_vendor_id: int = TestingDefaults.ADMIN_VENDOR_ID
    case_admin_subject: int | None = None
    global_test_params: dict = field(default_factory=dict)
    # List of explicit tests to run by name. If empty, all tests will run
    tests: list[str] = field(default_factory=list)
    timeout: int | None = None
    endpoint: int | None = 0
    app_pid: int = 0
    pipe_name: str | None = None
    pipe_name_out: str | None = None
    fail_on_skipped_tests: bool = False

    commissioning_method: str | None = None
    in_test_commissioning_method: str | None = None
    discriminators: list[int] = field(default_factory=list)
    setup_passcodes: list[int] = field(default_factory=list)
    commissionee_ip_address_just_for_testing: str | None = None
    # By default, we start with maximized cert chains, as required for RR-1.1.
    # This allows cert tests to be run without re-commissioning for RR-1.1.
    maximize_cert_chains: bool = True

    # Border Agent information for Thread MeshCoP Commissioning
    thread_ba_host: str | None = None
    thread_ba_port: int | None = None

    # By default, let's set validity to 10 years
    certificate_validity_period = int(timedelta(days=10*365).total_seconds())

    qr_code_content: list[str] = field(default_factory=list)
    manual_code: list[str] = field(default_factory=list)

    wifi_ssid: str | None = None
    wifi_passphrase: str | None = None
    thread_operational_dataset: bytes | None = None

    # Endpoint-keyed PICS tree: {endpoint: {pics_code: supported}}. Device-wide
    # codes (e.g. MCORE.*) live under endpoint 0.
    pics: dict[int, dict[str, bool]] = field(default_factory=dict)
    # When True, check_pics answers device-element PICS codes from the PICS generated
    # from the DUT instead of the PICS file. MockTestRunner turns it off by default.
    use_device_pics: bool = True

    # Node ID for basic DUT
    dut_node_ids: list[int] = field(default_factory=list)
    # Node ID to use for controller/commissioner
    controller_node_id: int = TestingDefaults.CONTROLLER_NODE_ID
    # CAT Tags for default controller/commissioner
    # By default, we commission with CAT tags specified for RR-1.1
    # so the cert tests can be run without re-commissioning the device
    # for this one test. This can be overwritten from the command line
    controller_cat_tags: list[int] = field(default_factory=lambda: [0x0001_0001])

    # Fabric ID which to use
    fabric_id: int = 1

    # When False, the controller stack is initialized without server-side
    # interactions, so the TH publishes no DNS-SD records at all (neither its
    # '_matterd._udp' commissioner service nor its operational identities).
    # Set by the runner from the test class attribute enable_server_interactions.
    enable_server_interactions: bool = True

    # "Alpha" by default
    root_of_trust_index: int = TestingDefaults.TRUST_ROOT_INDEX

    # If this is set, we will reuse root of trust keys at that location
    chip_tool_credentials_path: pathlib.Path | None = None

    trace_to: list[str] = field(default_factory=list)

    # Accepted Terms and Conditions if used
    tc_version_to_simulate: int = None
    tc_user_response_to_simulate: int = None
    # path to device attestation revocation set json file
    dac_revocation_set_path: pathlib.Path | None = None

    legacy: bool = False

    # When True, skip the background wildcard attribute subscription that is normally
    # started at the beginning of each test.  Prefer ``disable_wildcard_subscription = True``
    # on the test class (see MatterBaseTest) so certification runs do not require this CLI flag.
    # ``--no-wildcard-subscription`` remains for backward compatibility and local overrides.
    no_wildcard_subscription: bool = False

    # Restart flag file for rebooting the DUT during test runs
    restart_flag_file: pathlib.Path | None = None

    # Debug mode to capture attribute dump at end of test modules
    debug: bool = False

    # Skip the global wildcard population step in runner file. If you skip this step you can populate the global wildcard on-demand
    skip_global_wildcard_population: bool = False
