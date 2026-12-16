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

# Add new imports for argument parsing functions
import argparse
import asyncio
import importlib
import json
import logging
import os
import pathlib
import re
import sys
import time
from binascii import unhexlify
from dataclasses import asdict as dataclass_asdict
from dataclasses import dataclass
from datetime import UTC, datetime, timedelta
from itertools import chain
from pathlib import Path
from typing import Any, Optional
from unittest.mock import MagicMock

from mobly import signals, utils
from mobly.config_parser import ENV_MOBLY_LOGPATH, TestRunConfig
from mobly.test_runner import TestRunner

import matter.clusters as Clusters
import matter.testing.global_stash as global_stash
from matter import ChipDeviceCtrl
from matter.clusters import Attribute
from matter.testing.commissioning import is_commissioned
from matter.testing.conformance import ConformanceException
# Add imports for argument parsing dependencies
from matter.testing.defaults import TestingDefaults
from matter.testing.global_attribute_ids import GlobalAttributeIds
# Add imports for argument parsing dependencies
from matter.testing.pics import generate_device_element_pics_from_device_wildcard, read_pics_from_file
from matter.testing.spec_parsing import SpecParsingException, XmlCluster, build_xml_data_model, latest_prebuilt_directory
from matter.tlv import uint

try:
    from matter_yamltests.hooks import TestRunnerHooks
except ImportError:
    class TestRunnerHooks:  # type: ignore[no-redef] # Conditional fallback, not a true redefinition
        pass
try:
    from matter.tracing import TracingContext
except ImportError:
    class TracingContext:  # type: ignore[no-redef] # Conditional fallback, not a true redefinition
        def __enter__(self):
            return self

        def __exit__(self, *args):
            pass

        def StartFromString(self, destination):
            pass

from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from matter.testing.matter_test_config import MatterTestConfig

LOGGER = logging.getLogger(__name__)


def default_paa_rootstore_from_root(root_path: pathlib.Path) -> pathlib.Path | None:
    """Attempt to find a PAA trust store following SDK convention at `root_path`

    This attempts to find {root_path}/credentials/development/paa-root-certs.

    Returns the fully resolved path on success or None if not found.
    """
    start_path = root_path.resolve()
    cred_path = start_path.joinpath("credentials")
    dev_path = cred_path.joinpath("development")
    paa_path = dev_path.joinpath("paa-root-certs")

    return paa_path.resolve() if all(path.exists() for path in [cred_path, dev_path, paa_path]) else None


def get_default_paa_trust_store(root_path: pathlib.Path) -> pathlib.Path:
    """Attempt to find a PAA trust store starting at `root_path`.

    This tries to find by various heuristics, and goes up one level at a time
    until found. After a given number of levels, it will stop.

    This returns `root_path` if not PAA store is not found.
    """
    # TODO: Add heuristics about TH default PAA location
    cur_dir = pathlib.Path.cwd()
    max_levels = 10

    for level in range(max_levels):
        paa_trust_store_path = default_paa_rootstore_from_root(cur_dir)
        if paa_trust_store_path is not None:
            return paa_trust_store_path

        # Go back one level
        cur_dir = cur_dir.joinpath("..")
    else:
        # On not having found a PAA dir, just return current dir to avoid blow-ups
        return pathlib.Path.cwd()


class InternalTestRunnerHooks(TestRunnerHooks):
    """
    Implementation of TestRunnerHooks that logs test execution progress.

    This class provides hooks for the test runner to report on test execution
    status, including test starts, stops, steps, and failures.
    """

    def start(self, count: int):
        """
        Called when the test runner starts a new test set.

        Args:
            count: The number of tests in the set.
        """
        LOGGER.info('Starting test set, running %s tests', count)

    def stop(self, duration: int):
        """
        Called when the test runner finishes a test set.

        Args:
            duration: The duration of the test set in milliseconds.
        """
        LOGGER.info('Finished test set, ran for %sms', duration)

    def test_start(
            self,
            filename: str,
            name: str,
            count: int,
            steps: list[str] = []):
        """
        Called when an individual test starts.

        Args:
            filename: Source file containing the test
            name: Name of the test
            count: Number of steps in the test
            steps: List of step descriptions
        """
        LOGGER.info('Starting test from %s: %s - %s steps', filename, name, count)

    def test_stop(self, exception: Exception, duration: int):
        """
        Called when an individual test completes.

        Args:
            exception: Exception raised during test execution, or None if successful
            duration: Test execution duration in milliseconds
        """
        LOGGER.info('Finished test in %sms', duration)

    def step_skipped(self, name: str, expression: str):
        """
        Called when a test step is skipped.

        Args:
            name: Name of the skipped step
            expression: Condition expression that caused the skip
        """
        # TODO: Do we really need the expression as a string? We can evaluate
        # this in code very easily
        LOGGER.info('		**** Skipping: %s', name)

    def step_start(self, name: str):
        """
        Called when a test step starts.

        Args:
            name: Name of the step including its number
        """
        # The way I'm calling this, the name is already includes the step
        # number, but it seems like it might be good to separate these
        LOGGER.info('		***** Test Step %s', name)

    def step_success(self, logger, logs, duration: int, request):
        """
        Called when a test step completes successfully.

        Args:
            logger: Logger instance
            logs: Captured logs during step execution
            duration: Step execution duration in milliseconds
            request: The original test request
        """
        pass

    def step_failure(self, logger, logs, duration: int, request, received):
        """
        Called when a test step fails.

        Args:
            logger: Logger instance
            logs: Captured logs during step execution
            duration: Step execution duration in milliseconds
            request: The original test request
            received: The actual response received
        """
        LOGGER.info('\t\t***** Test Failure : ')
        if received is not None:
            LOGGER.info('		      Received: %s', received)
        if request is not None:
            LOGGER.info('		      Expected: %s', request)

    def step_unknown(self):
        """
        This method is called when the result of running a step is unknown. For example during a dry-run.
        """
        pass

    def show_prompt(self,
                    msg: str,
                    placeholder: str | None = None,
                    default_value: str | None = None) -> None:
        """
        This method is called when the test runner needs to prompt the user for input.

        Args:
            msg: The message to display to the user
            placeholder: Optional placeholder for user input
            default_value: Optional default value for user input
        """
        pass

    def test_skipped(self, filename: str, name: str):
        """
        Called when a test is skipped.

        Args:
            filename: Source file containing the test
            name: Name of the test
        """
        LOGGER.info("Skipping test from %s: %s", filename, name)


@dataclass
class TestStep:
    test_plan_number: int | str
    description: str
    expectation: str = ""
    is_commissioning: bool = False

    def __str__(self):
        return f'{self.test_plan_number}: {self.description}\tExpected outcome: {self.expectation}'


@dataclass
class TestInfo:
    function: str
    desc: str
    steps: list[TestStep]
    pics: list[str]


def generate_mobly_test_config(matter_test_config):
    """
    Generate a Mobly test configuration from Matter test configuration.

    Args:
        matter_test_config: Matter test configuration object

    Returns:
        TestRunConfig: Configured Mobly test run configuration
    """
    test_run_config = TestRunConfig()
    # We use a default name. We don't use Mobly YAML configs, so that we can be
    # freestanding without relying
    test_run_config.testbed_name = "MatterTest"

    log_path = matter_test_config.logs_path
    log_path = TestingDefaults.LOG_PATH if log_path is None else log_path
    if ENV_MOBLY_LOGPATH in os.environ:
        log_path = os.environ[ENV_MOBLY_LOGPATH]

    test_run_config.log_path = log_path
    # TODO: For later, configure controllers
    test_run_config.controller_configs = {}

    test_run_config.user_params = matter_test_config.global_test_params

    return test_run_config


def _find_test_class():
    """Finds the test class in a test script.
    Walk through module members and find the subclass of MatterBaseTest. Only
    one subclass is allowed in a test script.
    Returns:
      The test class in the test module.
    Raises:
      SystemExit: Raised if the number of test classes is not exactly one.
    """
    from matter.testing.matter_testing import MatterBaseTest

    def get_subclasses(cls: Any):
        subclasses = utils.find_subclasses_in_module([cls], sys.modules['__main__'])
        return [c for c in subclasses if c.__name__ != cls.__name__]

    def has_subclasses(cls: Any):
        return get_subclasses(cls) != []

    subclasses_matter_test_base = get_subclasses(MatterBaseTest)
    leaf_subclasses = [s for s in subclasses_matter_test_base if not has_subclasses(s)]

    if len(leaf_subclasses) != 1:
        print('Exactly one subclass of `MatterBaseTest` should be in the main file. '
              f'Found {str([subclass.__name__ for subclass in leaf_subclasses])}.')
        sys.exit(1)

    return leaf_subclasses[0]


def default_matter_test_main():
    """Execute the test class in a test module.
    This is the default entry point for running a test script file directly.
    In this case, only one test class in a test script is allowed.
    To make your test script executable, add the following to your file:
    .. code-block:: python
      from matter.testing.runner import default_matter_test_main
      ...
      if __name__ == '__main__':
        default_matter_test_main()
    """

    p = matter_test_args_parser()
    matter_test_config = convert_args_to_matter_config(p.parse_args())

    # Find the test class in the test script.
    test_class = _find_test_class()

    hooks = InternalTestRunnerHooks()

    run_tests(test_class, matter_test_config, hooks)


def get_test_info(test_class, matter_test_config) -> list[TestInfo]:
    test_config = generate_mobly_test_config(matter_test_config)
    base = test_class(test_config)

    if len(matter_test_config.tests) > 0:
        tests = matter_test_config.tests
    else:
        tests = base.get_existing_test_names()

    info = []
    for t in tests:
        info.append(TestInfo(t, steps=base.get_test_steps(
            t), desc=base.get_test_desc(t), pics=base.get_test_pics(t)))

    return info


# A wrong "not commissioned" answer makes the runner commission a commissioned DUT, which fails
# on the fabric conflict, so the probe errs on the side of looking again: a second resolve window
# covers an app that is still starting, and a longer CASE bound covers slow links such as Thread.
COMMISSIONED_PROBE_ATTEMPTS = 2
COMMISSIONED_PROBE_CASE_TIMEOUT_MS = 5000


def commissioning_needed(matter_test_config, test_class, default_controller, event_loop) -> tuple[bool, str]:
    """Decide whether the commissioning step runs before the test class, and say why.

    Commissioning is skipped only when a commissioning method was given, nothing forces it,
    the test class does not require an uncommissioned DUT or act as the commissioner, and
    every DUT node is already commissioned on this controller's fabric.

    Returns:
        (needed, reason)
    """
    if matter_test_config.commissioning_method is None:
        return False, "no commissioning method given"
    if matter_test_config.force_commissioning:
        return True, "--force-commissioning given"
    if matter_test_config.commission_only or matter_test_config.commission_only_re_open_window:
        return True, "commission-only run"

    # Imported here: matter_testing imports this module at load time.
    from matter.testing.matter_testing import MatterTestCommissioner, MatterTestUncommissionedDevice, device_requirement
    marker = device_requirement(test_class)
    if marker in (MatterTestUncommissionedDevice, MatterTestCommissioner):
        return True, f"{test_class.__name__} declares {marker.__name__}"

    for node_id in matter_test_config.dut_node_ids:
        for attempt in range(COMMISSIONED_PROBE_ATTEMPTS):
            try:
                commissioned = event_loop.run_until_complete(
                    is_commissioned(default_controller, node_id, case_timeout_ms=COMMISSIONED_PROBE_CASE_TIMEOUT_MS))
            except Exception as e:  # a broken probe must not stop the run; commission as before
                LOGGER.warning("Commissioned-state probe failed for node 0x%X (%s: %s); commissioning as before",
                               node_id, type(e).__name__, e)
                return True, f"probe failed for node 0x{node_id:X}"
            if commissioned:
                break
            if attempt + 1 < COMMISSIONED_PROBE_ATTEMPTS:
                LOGGER.info("Node 0x%X not seen yet, probing again (the app may still be starting)", node_id)
        else:
            return True, f"node 0x{node_id:X} is not commissioned on this fabric"
    return False, "DUT already commissioned on this fabric"


async def read_global_wildcard_async(default_controller: ChipDeviceCtrl.ChipDeviceController, node_id: int) -> Attribute.AsyncReadTransaction.ReadResponse:
    """Perform the global wildcard read (Descriptor cluster + AttributeList / FeatureMap /
    AcceptedCommandList / GeneratedCommandList on every endpoint) with a 60-second timeout.

    GeneratedCommandList is needed by the pseudo-PICS generator for the <cluster>.S.Cxx.Tx codes.

    Reusable by both the runner (pre-populate path) and MatterBaseTest guards
    (on-demand fallback when --skip-global-wildcard-population is set, or when the
    DUT was not reachable at runner time, e.g. NFC in-test commissioning or
    file-based BasicComposition).
    Keeping the Read in a single function means the attribute set and timeout stay
    in lockstep between the two entry points.
    """
    return await asyncio.wait_for(
        default_controller.Read(
            node_id,
            [
                Clusters.Descriptor,  # type: ignore[list-item]
                Attribute.AttributePath(None, None, GlobalAttributeIds.ATTRIBUTE_LIST_ID),
                Attribute.AttributePath(None, None, GlobalAttributeIds.FEATURE_MAP_ID),
                Attribute.AttributePath(None, None, GlobalAttributeIds.ACCEPTED_COMMAND_LIST_ID),
                Attribute.AttributePath(None, None, GlobalAttributeIds.GENERATED_COMMAND_LIST_ID),
            ],
        ),
        timeout=60,
    )


def read_global_wildcard(event_loop: asyncio.AbstractEventLoop, default_controller: ChipDeviceCtrl.ChipDeviceController, node_id: int) -> Attribute.AsyncReadTransaction.ReadResponse:
    """Sync wrapper around :func:`read_global_wildcard_async` for callers outside an event loop."""
    return event_loop.run_until_complete(
        read_global_wildcard_async(default_controller, node_id)
    )


# Upper bound for the CASE probe used when no commissioning method is configured.
# A fresh process has no cached CASE session, so a commissioned DUT still needs an
# operational DNS-SD resolve plus a CASE handshake; 5 s leaves room for slower
# transports (e.g. Thread) and matches the "DUT evidence" timeout used by
# MatterBaseTest._capture_dut_baseline. A false negative is harmless: the wildcard
# is then read on demand by guards / framework cleanup.
_CASE_PROBE_TIMEOUT_MS = 5000


async def _prepopulate_wildcard_via_case(
        default_controller, node_id, test_config, stash: bool) -> Attribute.AsyncReadTransaction.ReadResponse | None:
    """Device is already on this fabric — read via CASE, no side effects.

    Any downstream setup_class_helper will also reach the device via CASE.

    Returns:
        The wildcard that was read (and stashed when stash is True), or None if the read failed.
    """
    try:
        stored_global_wildcard = await read_global_wildcard_async(default_controller, node_id)
        if stash:
            test_config.user_params["stored_global_wildcard"] = global_stash.stash_globally(
                stored_global_wildcard)
        return stored_global_wildcard
    except Exception:
        LOGGER.warning("Could not pre-populate global wildcard via CASE for node %s", node_id, exc_info=True)
        return None


async def _prepopulate_wildcard_via_pase(
        default_controller, node_id, setup_code: str | None, test_config,
        stash: bool) -> Attribute.AsyncReadTransaction.ReadResponse | None:
    """Device is not commissioned — attempt PASE if credentials are available.

    The session is kept alive afterwards so that downstream consumers
    (CommissionDeviceTest or BasicCompositionTests.setup_class_helper)
    reuse it via FindOrEstablishPASESession instead of forcing the device
    to reopen its commissioning window. FindOrEstablishPASESession keys
    sessions by node ID, so each DUT keeps its own session.

    Args:
        setup_code: The setup code of this DUT, or None when none was given.

    Returns:
        The wildcard that was read (and stashed when stash is True), or None if it was not possible.
    """
    if setup_code is None:
        LOGGER.info(
            "No setup code available for PASE — skipping global wildcard pre-population; "
            "it will be read on demand once the DUT is reachable"
        )
        return None

    try:
        commissionee = await default_controller.FindOrEstablishPASESession(
            setupCode=setup_code, nodeId=node_id
        )
        if commissionee is None:
            LOGGER.error("FindOrEstablishPASESession returned None")
            return None

        stored_global_wildcard = await read_global_wildcard_async(default_controller, node_id)
        if stash:
            test_config.user_params["stored_global_wildcard"] = global_stash.stash_globally(
                stored_global_wildcard)
        LOGGER.info(
            "Keeping PASE session to node %s alive for downstream reuse "
            "(CommissionDeviceTest or setup_class_helper)", node_id
        )
        return stored_global_wildcard
    except Exception:
        LOGGER.warning(
            "Could not pre-populate global wildcard for node %s before commissioning", node_id,
            exc_info=True
        )
        return None


async def _prepopulate_global_wildcard(
        test_class, default_controller, node_id, setup_code: str | None, matter_test_config,
        test_config, stash: bool = True) -> Attribute.AsyncReadTransaction.ReadResponse | None:
    """Pre-populate the global wildcard over CASE or PASE without DNS-SD browsing.

    The previous implementation called is_commissioned(), whose operational and
    commissionable DNS-SD browses wait their full windows (~5 s) whenever the DUT is
    not on the fabric yet — the common case in CI — and browse an empty network in
    mocked / no-DUT runs. The route is now chosen as follows:

      1. requires_dut = False (e.g. CertificationUnitTestNoDevice): there is no DUT,
         so nothing is read and no network I/O happens.
      2. --commissioning-method or --in-test-commissioning-method is set and the runner
         did not skip commissioning: the run is about to commission the DUT, so its
         starting state is known. Go straight to PASE; the session is kept alive and
         reused by commissioning, so the only added cost is the wildcard read itself.
      3. No commissioning method, or commissioning was skipped because the DUT is
         already on this fabric: the DUT is expected on the fabric. Probe
         with GetConnectedDevice(allowPASE=False) bounded by _CASE_PROBE_TIMEOUT_MS
         (returns immediately when a CASE session is cached). On success read over
         CASE; on failure fall back to PASE, which is a no-op without a setup code.

    Every failure path is non-fatal: if nothing is stashed here, guards and framework
    cleanup read the wildcard on demand via MatterBaseTest._populate_wildcard().

    Args:
        setup_code: The setup code of this DUT, used for the PASE route; None skips PASE.
        stash: Store the read as stored_global_wildcard. Only the first DUT's read is
            stored there, because guards and framework cleanup read it as the DUT under test.

    Returns:
        The wildcard that was read, or None.
    """
    if not getattr(test_class, "requires_dut", True):
        LOGGER.info(
            "[WILDCARD] %s sets requires_dut=False; skipping global wildcard pre-population",
            test_class.__name__,
        )
        return None

    start = time.monotonic()

    expects_uncommissioned = not matter_test_config.commissioning_skipped and (
        matter_test_config.commissioning_method is not None
        or matter_test_config.in_test_commissioning_method is not None
    )

    if expects_uncommissioned:
        path = "pase"
        wildcard = await _prepopulate_wildcard_via_pase(
            default_controller, node_id, setup_code, test_config, stash)
    else:
        try:
            await default_controller.GetConnectedDevice(
                nodeId=node_id, allowPASE=False, timeoutMs=_CASE_PROBE_TIMEOUT_MS)
        except Exception as e:
            LOGGER.info(
                "[WILDCARD] No CASE session to node %s within %dms, trying PASE: %s",
                node_id, _CASE_PROBE_TIMEOUT_MS, e,
            )
            path = "pase-fallback"
            wildcard = await _prepopulate_wildcard_via_pase(
                default_controller, node_id, setup_code, test_config, stash)
        else:
            path = "case"
            wildcard = await _prepopulate_wildcard_via_case(
                default_controller, node_id, test_config, stash)

    elapsed_ms = int((time.monotonic() - start) * 1000)
    LOGGER.info(
        "[WILDCARD] Pre-population for node %s %s in %dms (path=%s)",
        node_id, "done" if wildcard is not None else "skipped (will populate on demand)",
        elapsed_ms, path,
    )
    return wildcard


def generate_pseudo_pics(
        wildcards: dict[int, Attribute.AsyncReadTransaction.ReadResponse],
        xml_clusters: dict[uint, XmlCluster]) -> dict[int, dict[int, list[str]]]:
    """Generate device-element pseudo-PICS for each DUT from its global wildcard read.

    Args:
        wildcards: Global wildcard read per DUT node ID (see read_global_wildcard_async).
        xml_clusters: Spec cluster definitions, used for the cluster PICS prefixes.

    Returns:
        {node_id: {endpoint_id: [pics_code, ...]}}. A DUT whose generation fails is left
        out; failures are logged and never raised, so pseudo-PICS can not block a run.
    """
    pseudo_pics: dict[int, dict[int, list[str]]] = {}
    for node_id, wildcard in wildcards.items():
        try:
            device_pics, problems = generate_device_element_pics_from_device_wildcard(wildcard, xml_clusters)
        except Exception:
            LOGGER.exception("[PSEUDO-PICS] Could not generate pseudo-PICS for node %s", node_id)
            continue
        for problem in problems:
            LOGGER.warning("[PSEUDO-PICS] Node %s: %s", node_id, problem)
        pseudo_pics[node_id] = device_pics
        LOGGER.info("[PSEUDO-PICS] Generated for node %s: %d codes on %d endpoint(s)",
                    node_id, sum(len(codes) for codes in device_pics.values()), len(device_pics))
    return pseudo_pics


def run_tests_no_exit(
        test_class,
        matter_test_config,
        event_loop: asyncio.AbstractEventLoop,
        hooks: TestRunnerHooks,
        default_controller=None,
        external_stack=None) -> bool:
    """
    Run Matter tests without exiting the process on failure.

    This function sets up the test environment, runs the specified tests,
    and returns a boolean indicating success or failure.

    Args:
        test_class: The test class to run
        matter_test_config: Configuration for Matter tests
        event_loop: Asyncio event loop to use for async operations
        hooks: Test runner hooks for monitoring test progress
        default_controller: Optional pre-configured controller
        external_stack: Optional external Matter stack

    Returns:
        bool: True if all tests passed, False otherwise
    """

    from matter.testing.CommissioningPreTest import CommissionDeviceTest
    from matter.testing.matter_stack_state import MatterStackState
    from matter.testing.matter_testing import get_setup_codes

    # Mobly deep-copies user_params, so the asyncio event loop cannot be passed
    # through TestRunConfig. Attach it directly to the test classes instead.
    CommissionDeviceTest.event_loop = event_loop
    test_class.event_loop = event_loop

    # Load test config file.
    test_config = generate_mobly_test_config(matter_test_config)

    # Parse test specifiers if exist.
    tests = None
    if len(matter_test_config.tests) > 0:
        tests = matter_test_config.tests

    if external_stack:
        stack = external_stack
    else:
        # Honor the test class's server-interactions opt-out before the stack starts
        # advertising. When opted out, the TH publishes no DNS-SD records at all
        # (neither its commissioner service nor its operational identities).
        #
        # Needed by tests that browse a service type the TH itself advertises and
        # whose records carry nothing to tell the TH's apart from the DUT's
        # (e.g. TC-SC-4.6: both advertise '_matterd._udp', and commissioner records
        # have no mandatory DUT-identifying key to filter on).
        matter_test_config.enable_server_interactions = getattr(test_class, "enable_server_interactions", True)
        stack = MatterStackState(matter_test_config)

    with TracingContext() as tracing_ctx:
        for destination in matter_test_config.trace_to:
            tracing_ctx.StartFromString(destination)

        test_config.user_params["matter_stack"] = global_stash.stash_globally(stack)

        # TODO: Steer to right FabricAdmin!
        # TODO: If CASE Admin Subject is a CAT tag range, then make sure to
        # issue NOC with that CAT tag
        if not default_controller:
            default_controller = stack.certificate_authorities[0].adminList[0].NewController(
                nodeId=matter_test_config.controller_node_id,
                paaTrustStorePath=str(
                    matter_test_config.paa_trust_store_path),
                catTags=matter_test_config.controller_cat_tags,
                dacRevocationSetPath=matter_test_config.dac_revocation_set_path if matter_test_config.dac_revocation_set_path else ""
            )
        default_controller._is_default_controller = True
        test_config.user_params["default_controller"] = global_stash.stash_globally(
            default_controller)
        test_config.user_params["matter_test_config"] = global_stash.stash_globally(
            matter_test_config)
        test_config.user_params["hooks"] = global_stash.stash_globally(hooks)

        data_model = None
        try:
            dm_directory = latest_prebuilt_directory()
            LOGGER.info("Data model directory: %s", dm_directory)
            data_model = build_xml_data_model(
                dm_directory,
                errata_path=matter_test_config.spec_errata_path,
            )
            test_config.user_params["data_model"] = global_stash.stash_globally(data_model)
        except (SpecParsingException, ConformanceException):
            LOGGER.exception("Could not populate data model from latest prebuilt SDK spec")

        # Execute the test class with the config
        ok = True

        test_config.user_params["certificate_authority_manager"] = global_stash.stash_globally(
            stack.certificate_authority_manager)

        def _handler(loop, context):
            loop.default_exception_handler(context)
            nonlocal ok
            # Fail the test run on unhandled exceptions.
            ok = False

        # Set custom exception handler to catch unhandled exceptions.
        event_loop.set_exception_handler(_handler)

        runner = TestRunner(log_dir=test_config.log_path,
                            testbed_name=test_config.testbed_name)

        with runner.mobly_logger():
            needed, reason = commissioning_needed(matter_test_config, test_class, default_controller, event_loop)
            if needed:
                LOGGER.info("Commissioning the DUT first: %s", reason)
                runner.add_test_class(test_config, CommissionDeviceTest, None)
            elif matter_test_config.commissioning_method is not None:
                LOGGER.info("Skipping commissioning: %s (pass --force-commissioning to commission anyway)", reason)
                matter_test_config.commissioning_skipped = True

            # Decide whether to pre-populate the global wildcard from the runner.
            #
            #  1. CLI escape hatch --skip-global-wildcard-population is set. Used for
            #     ad-hoc runs and for tests where touching the DUT before the test body
            #     would change what is being tested (e.g. a PASE session stops the DUT
            #     from advertising as commissionable). Guards populate on demand.
            #
            #  2. Default: pre-populate now. _prepopulate_global_wildcard picks the
            #     route from requires_dut, the commissioning flags and a bounded CASE
            #     probe (no DNS-SD browsing). Any failure falls back to on-demand.
            #
            # Every DUT is read with its own setup code, and pseudo-PICS are generated from
            # these reads. Only the first DUT's read is stashed as stored_global_wildcard.
            wildcards: dict[int, Attribute.AsyncReadTransaction.ReadResponse] = {}
            if getattr(matter_test_config, "skip_global_wildcard_population", False):
                LOGGER.info(
                    "--skip-global-wildcard-population set; skipping runner pre-populate. "
                    "Guards will populate the global wildcard on-demand when first called."
                )
            else:
                setup_codes = get_setup_codes(default_controller, matter_test_config)
                for index, dut_node_id in enumerate(matter_test_config.dut_node_ids):
                    setup_code = setup_codes[index] if index < len(setup_codes) else None
                    wildcard = event_loop.run_until_complete(
                        _prepopulate_global_wildcard(
                            test_class, default_controller, dut_node_id, setup_code,
                            matter_test_config, test_config, stash=(index == 0))
                    )
                    if wildcard is not None:
                        wildcards[dut_node_id] = wildcard

            pseudo_pics: dict[int, dict[int, list[str]]] = {}
            if data_model is not None:
                pseudo_pics = generate_pseudo_pics(wildcards, data_model.clusters)
            test_config.user_params["pseudo_pics"] = global_stash.stash_globally(pseudo_pics)

            # Add the tests selected unless we have a commission-only request
            if not matter_test_config.commission_only and not matter_test_config.commission_only_re_open_window:
                runner.add_test_class(test_config, test_class, tests)

            if hooks:
                hooks.start(count=1)
                # Mobly gives the test run time in seconds, lets be a bit more
                # precise
                runner_start_time = datetime.now(UTC)

            try:
                runner.run()
                ok = runner.results.is_all_pass and ok
                if matter_test_config.fail_on_skipped_tests and runner.results.skipped:
                    ok = False
            except TimeoutError:
                ok = False
            except signals.TestAbortAll:
                ok = False
            except Exception:
                LOGGER.exception('Exception when executing %s.',
                                 test_config.testbed_name)
                ok = False

    if hooks:
        duration = (datetime.now(UTC) - runner_start_time) / timedelta(microseconds=1)
        hooks.stop(duration=duration)

    if not external_stack:
        async def shutdown():
            stack.Shutdown()
        # Shutdown the stack when all done. Use the async runner to ensure that
        # during the shutdown callbacks can use tha same async context which was used
        # during the initialization.
        event_loop.run_until_complete(shutdown())

    if ok:
        LOGGER.info("Final result: PASS !")
    else:
        LOGGER.error("Final result: FAIL !")
    return ok


def run_tests(
        test_class,
        matter_test_config,
        hooks: TestRunnerHooks,
        default_controller=None,
        external_stack=None) -> None:
    """
    Run Matter tests and exit the process with status code 1 on failure.

    This is a wrapper around run_tests_no_exit that exits the process
    if tests fail.

    Args:
        test_class: The test class to run
        matter_test_config: Configuration for Matter tests
        hooks: Test runner hooks for monitoring test progress
        default_controller: Optional pre-configured controller
        external_stack: Optional external Matter stack
    """
    with asyncio.Runner() as runner:
        if not run_tests_no_exit(
                test_class,
                matter_test_config,
                runner.get_loop(),
                hooks,
                default_controller,
                external_stack):
            sys.exit(1)


class AsyncMock(MagicMock):
    """
    Mock class for async methods that returns an awaitable.

    This is useful for testing async code without actual async execution.
    """

    async def __call__(self, *args, **kwargs):
        return super().__call__(*args, **kwargs)


class MockTestRunner:
    """
    Test runner for mocking Matter device interactions.

    This class allows tests to run without actual device communication by
    mocking the controller's Read method and other interactions.
    """

    def __init__(self, abs_filename: str, classname: str, test: str, endpoint: int | None = None,
                 pics: dict[int, dict[str, bool]] | None = None, paa_trust_store_path=None,
                 use_device_pics: bool = False):
        """
        Args:
            use_device_pics: Let check_pics replace the given PICS with PICS generated from
                the mocked read. Off by default because a mocked read cache usually holds only
                the attributes one test needs, so the generated PICS would report every other
                element as unsupported. With it off, mock tests (for example the ICDM unit
                tests) run on exactly the PICS they pass in.
        """

        from matter.testing.matter_stack_state import MatterStackState
        from matter.testing.matter_test_config import MatterTestConfig

        self.kvs_storage = 'kvs_admin.json'
        self.use_device_pics = use_device_pics

        self.config = MatterTestConfig(endpoint=endpoint, paa_trust_store_path=paa_trust_store_path,
                                       pics=pics or {}, storage_path=Path(self.kvs_storage))
        self.set_test(abs_filename, classname, test)

        self.set_test_config(self.config)

        # Honor the test class's server-interactions opt-out before the stack
        # starts advertising, mirroring run_tests_no_exit.
        self.config.enable_server_interactions = getattr(self.test_class, "enable_server_interactions", True)

        self.stack = MatterStackState(self.config)
        self.default_controller = self.stack.certificate_authorities[0].adminList[0].NewController(
            nodeId=self.config.controller_node_id,
            paaTrustStorePath=str(self.config.paa_trust_store_path),
            catTags=self.config.controller_cat_tags
        )

    def set_test(self, abs_filename: str, classname: str, test: str):
        self.test = test
        self.config.tests = [self.test]

        try:
            filename_path = Path(abs_filename)
            module = importlib.import_module(filename_path.stem)
        except ModuleNotFoundError:
            sys.path.append(str(filename_path.parent.resolve()))
            module = importlib.import_module(filename_path.stem)

        self.test_class = getattr(module, classname)

    def set_test_config(self, test_config: Optional['MatterTestConfig'] = None):
        from matter.testing.matter_test_config import MatterTestConfig
        if test_config is None:
            test_config = MatterTestConfig()

        self.config = test_config
        self.config.tests = [self.test]
        self.config.storage_path = Path(self.kvs_storage)
        # A new MatterTestConfig defaults use_device_pics to True; keep this runner's choice.
        self.config.use_device_pics = self.use_device_pics
        if not self.config.dut_node_ids:
            self.config.dut_node_ids = [1]

    def Shutdown(self):
        self.stack.Shutdown()

    def run_test_with_mock_read(self, read_cache: Attribute.AsyncReadTransaction.ReadResponse, hooks=None):
        self.default_controller.Read = AsyncMock(return_value=read_cache)
        # This doesn't need to do anything since we are overriding the read anyway
        self.default_controller.FindOrEstablishPASESession = AsyncMock(return_value=None)
        self.default_controller.GetConnectedDevice = AsyncMock(return_value=None)
        with asyncio.Runner() as runner:
            return run_tests_no_exit(self.test_class, self.config, runner.get_loop(),
                                     hooks, self.default_controller, self.stack)


# Argument parsing helper functions

def populate_commissioning_args(args: argparse.Namespace, config) -> bool:
    config.root_of_trust_index = args.root_index
    # Follow root of trust index if ID not provided to have same behavior as legacy
    # chip-tool that fabricID == commissioner_name == root of trust index
    config.fabric_id = args.fabric_id if args.fabric_id is not None else config.root_of_trust_index

    if args.chip_tool_credentials_path is not None and not args.chip_tool_credentials_path.exists():
        print(f"error: chip-tool credentials path {args.chip_tool_credentials_path} doesn't exist!")
        return False
    config.chip_tool_credentials_path = args.chip_tool_credentials_path

    if args.dut_node_ids is None:
        print("error: --dut-node-id is mandatory!")
        return False
    config.dut_node_ids = args.dut_node_ids

    config.commissioning_method = args.commissioning_method
    config.in_test_commissioning_method = args.in_test_commissioning_method
    config.commission_only = args.commission_only
    config.commission_only_re_open_window = args.commission_only_re_open_window
    config.force_commissioning = args.force_commissioning
    config.snapshot_commissioned_state = args.snapshot_commissioned_state

    config.qr_code_content.extend(args.qr_code)
    config.manual_code.extend(args.manual_code)
    config.discriminators.extend(args.discriminators)
    config.setup_passcodes.extend(args.passcodes)

    if len(config.discriminators) != len(config.setup_passcodes):
        print("error: supplied number of discriminators does not match number of passcodes")
        return False

    device_descriptors = config.qr_code_content + config.manual_code + config.discriminators

    if not config.dut_node_ids:
        config.dut_node_ids = [TestingDefaults.DUT_NODE_ID]

    commissioning_method = args.in_test_commissioning_method or args.commissioning_method
    if not commissioning_method:
        return True

    # For NFC transport (when using the --commissioning-method argument), the NFC tag data is
    # read beforehand and commissioning data (QR code) is already populated from the tag.
    # Therefore, it does not need to be passed explicitly.
    #
    # However, during in-test commissioning, the user must manually read the NFC tag
    # (containing the commissioning credentials) within the main test body
    # and supply it later for commissioning with the DUT.
    #
    # For this reason, commissioning data validation is intentionally skipped in this scenario.

    if 'nfc' not in (args.in_test_commissioning_method or []):
        if len(config.dut_node_ids) > len(device_descriptors):
            print("error: More node IDs provided than discriminators")
            return False

        if len(config.dut_node_ids) < len(device_descriptors):
            # We generate new node IDs sequentially from the last one seen for all
            # missing NodeIDs when commissioning many nodes at once.
            missing = len(device_descriptors) - len(config.dut_node_ids)
            for i in range(missing):
                config.dut_node_ids.append(config.dut_node_ids[-1] + 1)

        if len(config.dut_node_ids) != len(set(config.dut_node_ids)):
            print("error: Duplicate values in node id list")
            return False

        if len(config.discriminators) != len(set(config.discriminators)):
            print("error: Duplicate value in discriminator list")
            return False

        if args.discriminators == [] and (args.qr_code == [] and args.manual_code == []):
            print("error: Missing --discriminator when no --qr-code/--manual-code present!")
            return False

        if args.passcodes == [] and (args.qr_code == [] and args.manual_code == []):
            print("error: Missing --passcode when no --qr-code/--manual-code present!")
            return False
    else:
        # For NFC in-test commissioning, we still need to ensure node IDs are unique if provided
        if len(config.dut_node_ids) != len(set(config.dut_node_ids)):
            print("error: Duplicate values in node id list")
            return False

    wifi_args = ['ble-wifi', 'nfc-wifi']
    thread_args = ['ble-thread', 'nfc-thread', 'thread-meshcop']
    if commissioning_method in wifi_args:
        if args.wifi_ssid is None:
            print("error: missing --wifi-ssid <SSID> for --commissioning-method "
                  "or --in-test-commissioning-method ble-wifi or nfc-wifi!")
            return False

        if args.wifi_passphrase is None:
            print("error: missing --wifi-passphrase <passphrase> for --commissioning-method or "
                  "--in-test-commissioning-method ble-wifi or nfc-wifi!")
            return False

        config.wifi_ssid = args.wifi_ssid
        config.wifi_passphrase = args.wifi_passphrase
    elif commissioning_method in thread_args:
        if args.thread_dataset_hex is None:
            print("error: missing --thread-dataset-hex <DATASET_HEX> for --commissioning-method or "
                  "--in-test-commissioning-method ble-thread, nfc-thread or thread-meshcop!")
            return False
        config.thread_operational_dataset = args.thread_dataset_hex
        if commissioning_method == 'thread-meshcop':
            if args.thread_ba_host is None or args.thread_ba_port is None:
                print("error: missing --thread-ba-host or --thread-ba-port for --commissioning-method thread-meshcop!")
                return False
            config.thread_ba_host = args.thread_ba_host
            config.thread_ba_port = args.thread_ba_port
    elif config.commissioning_method == "on-network-ip":
        if args.ip_addr is None:
            print("error: missing --ip-addr <IP_ADDRESS> for --commissioning-method on-network-ip")
            return False
        config.commissionee_ip_address_just_for_testing = args.ip_addr

    if args.case_admin_subject is None:
        # Use controller node ID as CASE admin subject during commissioning if nothing provided
        config.case_admin_subject = config.controller_node_id
    else:
        # If a CASE admin subject is provided, then use that
        config.case_admin_subject = args.case_admin_subject

    return True


def convert_args_to_matter_config(args: argparse.Namespace):
    # Lazy import to avoid circular dependency
    from matter.testing.matter_test_config import MatterTestConfig

    config = MatterTestConfig()

    # Accumulate all command-line-passed named args
    all_global_args = []
    argsets = [item for item in (args.int_arg, args.float_arg, args.string_arg, args.json_arg,
                                 args.hex_arg, args.bool_arg) if item is not None]
    for argset in chain.from_iterable(argsets):
        all_global_args.extend(argset)

    config.global_test_params = {}
    for name, value in all_global_args:
        config.global_test_params[name] = value

    if "nfc" in (args.commissioning_method or []):

        if "NFC_Reader_index" not in config.global_test_params:
            LOGGER.warning("WARNING: NFC_Reader_index not found in global_test_params; "
                           "defaulting to 0.")
            config.global_test_params["NFC_Reader_index"] = 0
        if args.passcodes:
            LOGGER.warning("WARNING: Provided passcode is ignored for NFC commissioning. "
                           "The onboarding data is read directly from the NFC tag.")
            args.passcodes = []

        if args.discriminators:
            LOGGER.warning("WARNING: Provided discriminator is ignored for NFC commissioning. "
                           "The onboarding data is read directly from the NFC tag.")
            args.discriminators = []

        if args.manual_code:
            LOGGER.warning("WARNING: Provided manual code is ignored for NFC commissioning. "
                           "The onboarding data is read directly from the NFC tag.")
            args.manual_code = []

        if args.qr_code:
            LOGGER.warning("WARNING: Provided qr-code is ignored for NFC commissioning. "
                           "The onboarding data is read directly from the NFC tag.")
            args.qr_code = None

        from matter.testing.nfc import NFCReader
        nfc_reader_index = config.global_test_params.get("NFC_Reader_index", 0)
        reader = NFCReader(nfc_reader_index)
        nfc_tag_data = reader.read_nfc_tag_data()
        args.qr_code.append(nfc_tag_data)

    # Populate commissioning config if present, exiting on error
    if not populate_commissioning_args(args, config):
        sys.exit(1)

    config.storage_path = pathlib.Path(TestingDefaults.STORAGE_PATH) if args.storage_path is None else args.storage_path
    config.logs_path = pathlib.Path(TestingDefaults.LOG_PATH) if args.logs_path is None else args.logs_path
    config.paa_trust_store_path = args.paa_trust_store_path
    config.ble_controller = args.ble_controller
    if args.PICS is None:
        config.pics = {}
    else:
        # A PICS input with no endpoint structure (CI-format text file, or a
        # directory of XMLs for a single endpoint) carries no endpoint labels,
        # so its codes are attributed to the endpoint under test.
        config.pics = read_pics_from_file(args.PICS, default_endpoint=args.endpoint if args.endpoint is not None else 0)
    config.tests = list(chain.from_iterable(args.tests or []))
    config.timeout = args.timeout  # This can be none, we pull the default from the test if it's unspecified
    config.endpoint = args.endpoint  # This can be None, the get_endpoint function allows the tests to supply a default
    config.restart_flag_file = args.restart_flag_file
    config.debug = args.debug
    if getattr(args, 'enable_spec_errata_ci_only_disallowed_for_certification', False):
        config.spec_errata_path = "data_model/errata_future.yaml"
    else:
        config.spec_errata_path = None

    # Map CLI arg to the current config field name used by tests
    config.pipe_name = args.app_pipe
    if config.pipe_name is not None and not os.path.exists(config.pipe_name):
        # Named pipes are unique, so we MUST have consistent paths
        # Verify from start the named pipe exists.
        LOGGER.error("Named pipe %r does NOT exist", config.pipe_name)
        raise FileNotFoundError(f"CANNOT FIND {config.pipe_name!r}")

    config.pipe_name_out = args.app_pipe_out
    if config.pipe_name_out is not None and not os.path.exists(config.pipe_name_out):
        LOGGER.error("Named pipe %r does NOT exist", config.pipe_name_out)
        raise FileNotFoundError(f"CANNOT FIND {config.pipe_name_out!r}")

    config.fail_on_skipped_tests = args.fail_on_skipped

    config.legacy = args.use_legacy_test_event_triggers
    config.no_wildcard_subscription = args.no_wildcard_subscription

    config.skip_global_wildcard_population = args.skip_global_wildcard_population

    config.controller_node_id = args.controller_node_id
    config.trace_to = args.trace_to

    config.tc_version_to_simulate = args.tc_version_to_simulate
    config.tc_user_response_to_simulate = args.tc_user_response_to_simulate
    config.dac_revocation_set_path = args.dac_revocation_set_path

    # Embed the rest of the config in the global test params dict which will be passed to Mobly tests
    config.global_test_params["meta_config"] = {k: v for k, v in dataclass_asdict(config).items() if k != "global_test_params"}

    return config


def int_decimal_or_hex(s: str) -> int:
    val = int(s, 0)
    if val < 0:
        raise ValueError("Negative values not supported")
    return val


def byte_string_from_hex(s: str) -> bytes:
    return unhexlify(s.replace(":", "").replace(" ", "").replace("0x", ""))


def str_from_manual_code(s: str) -> str:
    """Enforces legal format for manual codes and removes spaces/dashes."""
    s = s.replace("-", "").replace(" ", "")
    regex = r"^([0-9]{11}|[0-9]{21})$"
    match = re.match(regex, s)
    if not match:
        raise ValueError(f"Invalid manual code format, does not match {regex}")

    return s


def int_named_arg(s: str) -> tuple[str, int]:
    regex = r"^(?P<name>[a-zA-Z_0-9_.-]+):((?P<hex_value>0x[0-9a-fA-F_]+)|(?P<decimal_value>-?\d+))$"
    match = re.match(regex, s)
    if not match:
        raise ValueError(f"Invalid int argument format, does not match {regex}")

    name = match.group("name")
    if match.group("hex_value"):
        value = int(match.group("hex_value"), 0)
    else:
        value = int(match.group("decimal_value"), 10)
    return (name, value)


def str_named_arg(s: str) -> tuple[str, str]:
    regex = r"^(?P<name>[a-zA-Z_0-9.]+):(?P<value>.*)$"
    match = re.match(regex, s)
    if not match:
        raise ValueError(f"Invalid string argument format, does not match {regex}")

    return (match.group("name"), match.group("value"))


def float_named_arg(s: str) -> tuple[str, float]:
    regex = r"^(?P<name>[a-zA-Z_0-9.]+):(?P<value>.*)$"
    match = re.match(regex, s)
    if not match:
        raise ValueError(f"Invalid float argument format, does not match {regex}")

    name = match.group("name")
    value = float(match.group("value"))

    return (name, value)


def json_named_arg(s: str) -> tuple[str, object]:
    regex = r"^(?P<name>[a-zA-Z_0-9.]+):(?P<value>.*)$"
    match = re.match(regex, s)
    if not match:
        raise ValueError(f"Invalid JSON argument format, does not match {regex}")

    name = match.group("name")
    value = json.loads(match.group("value"))

    return (name, value)


def bool_named_arg(s: str) -> tuple[str, bool]:
    regex = r"^(?P<name>[a-zA-Z_0-9.]+):((?P<truth_value>true|false)|(?P<decimal_value>[01]))$"
    match = re.match(regex, s, re.IGNORECASE)
    if not match:
        raise ValueError(f"Invalid bool argument format, does not match {regex}")

    name = match.group("name")
    if match.group("truth_value"):
        value = match.group("truth_value").lower() == "true"
    else:
        value = int(match.group("decimal_value")) != 0

    return (name, value)


def bytes_as_hex_named_arg(s: str) -> tuple[str, bytes]:
    regex = r"^(?P<name>[a-zA-Z_0-9.]+):(?P<value>[0-9a-fA-F:]+)$"
    match = re.match(regex, s)
    if not match:
        raise ValueError(f"Invalid bytes as hex argument format, does not match {regex}")

    name = match.group("name")
    value_str = match.group("value")
    value_str = value_str.replace(":", "")
    if len(value_str) % 2 != 0:
        raise ValueError("Byte string argument value needs to be event number of hex chars")
    value = unhexlify(value_str)

    return (name, value)


def root_index(s: str) -> int:
    CHIP_TOOL_COMPATIBILITY = {
        "alpha": 1,
        "beta": 2,
        "gamma": 3
    }

    for name, _id in CHIP_TOOL_COMPATIBILITY.items():
        if s.lower() == name:
            return _id
    else:
        root_index = int(s)
        if root_index == 0:
            raise ValueError("Only support root index >= 1")
        return root_index


def matter_test_args_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description='Matter standalone Python test')

    basic_group = parser.add_argument_group(title="Basic arguments", description="Overall test execution arguments")

    basic_group.add_argument('--tests', '--test-case', action='append', nargs='+', type=str, metavar='test_NAME',
                             help='A list of tests in the test class to execute.')
    basic_group.add_argument('--fail-on-skipped', action="store_true", default=False,
                             help="Fail the test if any test cases are skipped")
    basic_group.add_argument('--enable-spec-errata-ci-only-disallowed-for-certification', action='store_true', default=False,
                             help="Enable declarative data model errata overlays to bridge Spec IDM testing with in-progress Matter SDK PRs")
    basic_group.add_argument('--trace-to', nargs="*", default=[],
                             help="Where to trace (e.g perfetto, perfetto:path, json:log, json:path)")
    basic_group.add_argument('--storage-path', action="store", type=pathlib.Path,
                             metavar="PATH", help="Location for persisted storage of instance")
    basic_group.add_argument('--logs-path', action="store", type=pathlib.Path, metavar="PATH", help="Location for test logs")
    paa_path_default = get_default_paa_trust_store(pathlib.Path.cwd())
    basic_group.add_argument('--paa-trust-store-path', action="store", type=pathlib.Path, metavar="PATH", default=paa_path_default,
                             help=f"PAA trust store path (default: {str(paa_path_default)})")
    basic_group.add_argument('--dac-revocation-set-path', action="store", type=pathlib.Path, metavar="PATH",
                             help="Path to JSON file containing the device attestation revocation set.")
    basic_group.add_argument('--ble-controller', action="store", type=int,
                             metavar="CONTROLLER_ID", help="BLE controller selector, see example or platform docs for details")
    basic_group.add_argument('-N', '--controller-node-id', type=int_decimal_or_hex,
                             metavar='NODE_ID',
                             default=TestingDefaults.CONTROLLER_NODE_ID,
                             help=f'NodeID to use for initial/default controller (default: {TestingDefaults.CONTROLLER_NODE_ID})')
    basic_group.add_argument('-n', '--dut-node-id', '--nodeId', type=int_decimal_or_hex,
                             metavar='NODE_ID', dest='dut_node_ids', default=[],
                             help='Node ID for primary DUT communication, '
                             f'and NodeID to assign if commissioning (default: {TestingDefaults.DUT_NODE_ID})', nargs="+")
    basic_group.add_argument('--endpoint', type=int, default=None, help="Endpoint under test")
    basic_group.add_argument('--app-pipe', type=str, default=None,
                             help="The full path of the app to send an out-of-band command from test to app")
    basic_group.add_argument('--app-pipe-out', type=str, default=None,
                             help="The full path of the app to read an out-of-band command from app to test")
    basic_group.add_argument('--restart-flag-file', type=str, default=None,
                             help="The full path of the file to use to signal a restart to the app")
    basic_group.add_argument('--debug', action="store_true", default=False,
                             help="Run the script in debug mode. This is needed to capture attribute dump at end of test modules if there are problems found during testing.")
    basic_group.add_argument('--timeout', type=int, help="Test timeout in seconds")
    basic_group.add_argument(
        "--PICS",
        type=str,
        help="Path to PICS input. Accepts a CI-format text file (KEY=1/0 per line), "
             "a directory of PICS XML files, or a zip archive of PICS XML files. "
             "Per-endpoint subdirs (endpoint0, EP0, ep_0, 0, ...) hold that endpoint's PICS; "
             "input without them applies to --endpoint.",
    )

    basic_group.add_argument("--use-legacy-test-event-triggers", action="store_true", default=False,
                             help="Send test event triggers with endpoint 0 for older devices")
    basic_group.add_argument("--no-wildcard-subscription", action="store_true", default=False,
                             dest="no_wildcard_subscription",
                             help="Skip the background wildcard attribute subscription that is normally started "
                                  "before each test.  Prefer setting disable_wildcard_subscription = True on the "
                                  "test class (MatterBaseTest) for certification; this flag overrides for ad-hoc runs.")
    basic_group.add_argument("--skip-global-wildcard-population", action="store_true", default=False,
                             help="Skip the global wildcard population step in runner file. If you skip this step "
                                  "you can populate the global wildcard on-demand")

    commission_group = parser.add_argument_group(title="Commissioning", description="Arguments to commission a node")

    commission_group.add_argument('-m', '--commissioning-method', type=str,
                                  metavar='METHOD_NAME',
                                  choices=["on-network", "ble-wifi", "ble-thread", "nfc-thread",
                                           "nfc-wifi", "nfc-ethernet", "thread-meshcop"],
                                  help='Name of commissioning method to use')
    commission_group.add_argument('--in-test-commissioning-method', type=str,
                                  metavar='METHOD_NAME',
                                  choices=["on-network", "ble-wifi", "ble-thread", "nfc-thread",
                                           "nfc-wifi", "nfc-ethernet", "thread-meshcop"],
                                  help='Name of commissioning method to use, for commissioning tests')
    commission_group.add_argument('-d', '--discriminator', type=int_decimal_or_hex,
                                  metavar='LONG_DISCRIMINATOR',
                                  dest='discriminators',
                                  default=[],
                                  help='Discriminator to use for commissioning', nargs="+")
    commission_group.add_argument('-p', '--passcode', type=int_decimal_or_hex,
                                  metavar='PASSCODE',
                                  dest='passcodes',
                                  default=[],
                                  help='PAKE passcode to use', nargs="+")

    commission_group.add_argument('--wifi-ssid', type=str,
                                  metavar='SSID',
                                  help='Wi-Fi SSID for ble-wifi commissioning')
    commission_group.add_argument('--wifi-passphrase', type=str,
                                  metavar='PASSPHRASE',
                                  help='Wi-Fi passphrase for ble-wifi commissioning')

    commission_group.add_argument('--thread-dataset-hex', type=byte_string_from_hex,
                                  metavar='OPERATIONAL_DATASET_HEX',
                                  help='Thread operational dataset as a hex string for ble-thread commissioning')

    commission_group.add_argument('--admin-vendor-id', action="store", type=int_decimal_or_hex, default=TestingDefaults.ADMIN_VENDOR_ID,
                                  metavar="VENDOR_ID",
                                  help=f"VendorID to use during commissioning (default 0x{TestingDefaults.ADMIN_VENDOR_ID:04X})")
    commission_group.add_argument('--case-admin-subject', action="store", type=int_decimal_or_hex,
                                  metavar="CASE_ADMIN_SUBJECT",
                                  help="Set the CASE admin subject to an explicit value (default to commissioner Node ID)")
    commission_group.add_argument('--thread-ba-host', action="store", type=str,
                                  help="Border Agent IP address")
    commission_group.add_argument('--thread-ba-port', action="store", type=int,
                                  help="Border Agent port")

    commission_group.add_argument('--snapshot-commissioned-state', action="store_true", default=False,
                                  help=argparse.SUPPRESS)  # set by scripts/tests/run_python_test.py, see SNAPSHOT_COMMISSIONED_STATE
    commission_group.add_argument('--force-commissioning', action="store_true", default=False,
                                  help="Commission even when the DUT is already commissioned on this fabric. By default "
                                       "the commissioning step is skipped when a CASE session to the DUT can be established.")
    commission_group.add_argument('--commission-only', action="store_true", default=False,
                                  help="If true, test exits after commissioning without running subsequent tests")
    commission_group.add_argument('--commission-only-re-open-window', action="store_true", default=False,
                                  help="If true, test commissions, opens a commissioning window using the original "
                                       "passcode/discriminator, and then exits without running subsequent tests")

    commission_group.add_argument('--tc-version-to-simulate', type=int, help="Terms and conditions version")

    commission_group.add_argument('--tc-user-response-to-simulate', type=int, help="Terms and conditions acknowledgements")

    code_group = parser.add_argument_group(title="Setup codes")

    code_group.add_argument('-q', '--qr-code', type=str,
                            metavar="QR_CODE", default=[], help="QR setup code content (overrides passcode and discriminator)", nargs="+")
    code_group.add_argument('--manual-code', type=str_from_manual_code,
                            metavar="MANUAL_CODE", default=[], help="Manual setup code content (overrides passcode and discriminator)", nargs="+")

    fabric_group = parser.add_argument_group(
        title="Fabric selection", description="Fabric selection for single-fabric basic usage, and commissioning")
    fabric_group.add_argument('-f', '--fabric-id', type=int_decimal_or_hex,
                              metavar='FABRIC_ID',
                              help='Fabric ID on which to operate under the root of trust')

    fabric_group.add_argument('-r', '--root-index', type=root_index,
                              metavar='ROOT_INDEX_OR_NAME', default=TestingDefaults.TRUST_ROOT_INDEX,
                              help='Root of trust under which to operate/commission for single-fabric basic usage. '
                              f'alpha/beta/gamma are aliases for 1/2/3. Default ({TestingDefaults.TRUST_ROOT_INDEX})')

    fabric_group.add_argument('-c', '--chip-tool-credentials-path', type=pathlib.Path,
                              metavar='PATH',
                              help='Path to chip-tool credentials file root')

    args_group = parser.add_argument_group(title="Config arguments", description="Test configuration global arguments set")
    args_group.add_argument('--int-arg', nargs='+', action='append', type=int_named_arg, metavar="NAME:VALUE",
                            help="Add a named test argument for an integer as hex or decimal (e.g. -2 or 0xFFFF_1234)")
    args_group.add_argument('--bool-arg', nargs='+', action='append', type=bool_named_arg, metavar="NAME:VALUE",
                            help="Add a named test argument for an boolean value (e.g. true/false or 0/1)")
    args_group.add_argument('--float-arg', nargs='+', action='append', type=float_named_arg, metavar="NAME:VALUE",
                            help="Add a named test argument for a floating point value (e.g. -2.1 or 6.022e23)")
    args_group.add_argument('--string-arg', nargs='+', action='append', type=str_named_arg, metavar="NAME:VALUE",
                            help="Add a named test argument for a string value")
    args_group.add_argument('--json-arg', nargs='+', action='append', type=json_named_arg, metavar="NAME:VALUE",
                            help="Add a named test argument for JSON stored as a list or dict")
    args_group.add_argument('--hex-arg', nargs='+', action='append', type=bytes_as_hex_named_arg, metavar="NAME:VALUE",
                            help="Add a named test argument for an octet string in hex (e.g. 0011cafe or 00:11:CA:FE)")

    return parser
