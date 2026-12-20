#
#    Copyright (c) 2026 Project CHIP Authors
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

"""Unit tests for TC_FAN_4_1 step 10 PercentCurrent report handling.

Runs TC_FAN_4_1.test_TC_FAN_4_1() against a fake FanControl + OnOff DUT and a
real AttributeSubscriptionHandler without hardware or a compiled app.
"""

import asyncio
import importlib.util
import unittest
from datetime import UTC, datetime
from pathlib import Path
from types import SimpleNamespace

from mobly import signals

import matter.clusters as Clusters
from matter.clusters import Attribute
from matter.interaction_model import Status
from matter.testing import global_stash
from matter.testing.matter_test_config import MatterTestConfig
from matter.testing.runner import generate_mobly_test_config

Fan = Clusters.FanControl
FanAttrs = Fan.Attributes
FanModeEnum = Fan.Enums.FanModeEnum
FanModeSeqEnum = Fan.Enums.FanModeSequenceEnum


def _load_tc_fan_4_1_class():
    script_path = Path(__file__).resolve().parent.parent / "TC_FAN_4_1.py"
    spec = importlib.util.spec_from_file_location("TC_FAN_4_1", script_path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.TC_FAN_4_1


TC_FAN_4_1 = _load_tc_fan_4_1_class()


class _RecordingHooks:
    """Minimal TestRunnerHooks capturing skipped step numbers."""

    def __init__(self):
        self.skipped_steps: list[str] = []

    def step_start(self, name: str):
        pass

    def step_success(self, logger=None, logs=None, duration=None, request=None):
        pass

    def step_skipped(self, name: str, expression: str):
        self.skipped_steps.append(name)


class _FakeSubscription:
    """Subscription handle delivering synthetic reports to AttributeSubscriptionHandler."""

    def __init__(self):
        self.callback = None

    def SetAttributeUpdateCallback(self, callback):
        self.callback = callback

    def Shutdown(self):
        self.callback = None

    def emit(self, endpoint_id: int, attribute, value):
        if self.callback is None:
            return
        path = Attribute.TypedAttributePath(ClusterType=Fan, AttributeType=attribute)
        path.Path = Attribute.AttributePath(
            EndpointId=endpoint_id,
            ClusterId=Fan.id,
            AttributeId=attribute.attribute_id,
        )
        tx = SimpleNamespace(GetAttribute=lambda _p: value)
        self.callback(path, tx)


class _FakeFanController:
    """Stateful fake FanControl + OnOff DUT controller for TC_FAN_4_1."""

    def __init__(self, endpoint: int, step10_mode: str = "delayed"):
        self.endpoint = endpoint
        self.step10_mode = step10_mode
        self.is_on = False
        self.fan_mode = FanModeEnum.kOff
        self.percent_setting = 0
        self.percent_current = 0
        self.subscription = _FakeSubscription()
        self._step6_handled = False
        self._step9_report_emitted = False

    def build_wildcard(self) -> Attribute.AsyncReadTransaction.ReadResponse:
        resp = Attribute.AsyncReadTransaction.ReadResponse({}, [], {})
        resp.attributes = {
            self.endpoint: {
                Clusters.Descriptor: {
                    Clusters.Descriptor.Attributes.ServerList: [Fan.id, Clusters.OnOff.id],
                },
                Fan: {FanAttrs.FeatureMap: 0},
                Clusters.OnOff: {},
            },
        }
        return resp

    async def Read(self, nodeId, attributes, **kwargs):
        return self.build_wildcard()

    async def ReadAttribute(self, nodeId, attributes, reportInterval=None, **kwargs):
        if reportInterval is not None:
            return self.subscription

        result = {self.endpoint: {Fan: {}}}
        values = {
            FanAttrs.FeatureMap: 0,
            FanAttrs.FanModeSequence: FanModeSeqEnum.kOffLowMedHigh,
            FanAttrs.FanMode: self.fan_mode,
            FanAttrs.PercentSetting: self.percent_setting,
            FanAttrs.PercentCurrent: self.percent_current,
        }
        for ep, attr in attributes:
            if ep == self.endpoint and attr in values:
                result[ep][Fan][attr] = values[attr]
                if attr == FanAttrs.PercentCurrent and self._step6_handled and not self._step9_report_emitted:
                    self._step9_report_emitted = True
                    self._emit_post_step9_report()
        return result

    async def SendCommand(self, nodeId, endpoint, payload, **kwargs):
        if isinstance(payload, Clusters.OnOff.Commands.On):
            was_off = not self.is_on
            self.is_on = True
            if was_off and self.percent_setting > 0:
                self.percent_current = self.percent_setting
                self.subscription.emit(self.endpoint, FanAttrs.PercentCurrent, self.percent_current)
        elif isinstance(payload, Clusters.OnOff.Commands.Off):
            self.is_on = False
            self.percent_current = 0
            self.subscription.emit(self.endpoint, FanAttrs.PercentCurrent, 0)

    async def WriteAttribute(self, nodeId, attributes, **kwargs):
        results = []
        for _ep, attr_val in attributes:
            if isinstance(attr_val, FanAttrs.FanMode):
                self.fan_mode = attr_val.value
                if self.fan_mode == FanModeEnum.kOff:
                    self.percent_setting = 0
                elif self.fan_mode == FanModeEnum.kHigh:
                    self.percent_setting = 100
                if self.is_on and not self._step6_handled:
                    self._step6_handled = True
                    self.percent_current = self.percent_setting if self.step10_mode == "immediate" else 0
            elif isinstance(attr_val, FanAttrs.PercentSetting):
                self.percent_setting = attr_val.value
                if self.percent_setting == 0:
                    self.fan_mode = FanModeEnum.kOff
                elif self.percent_setting == 100:
                    self.fan_mode = FanModeEnum.kHigh
                else:
                    self.fan_mode = FanModeEnum.kLow
                if self.is_on:
                    self.percent_current = self.percent_setting
                    self.subscription.emit(self.endpoint, FanAttrs.PercentSetting, self.percent_setting)
                    self.subscription.emit(self.endpoint, FanAttrs.PercentCurrent, self.percent_current)
            results.append(SimpleNamespace(Path=None, Status=Status.Success))
        return results

    def _emit_post_step9_report(self):
        if self.step10_mode == "delayed":
            self.percent_current = self.percent_setting
            self.subscription.emit(self.endpoint, FanAttrs.PercentCurrent, self.percent_setting)
        elif self.step10_mode == "wrong_endpoint":
            other_endpoint = 1 if self.endpoint != 1 else 2
            self.subscription.emit(other_endpoint, FanAttrs.PercentCurrent, self.percent_setting)


class TestTCFan41Step10(unittest.TestCase):
    def _run_tc_fan_4_1(self, endpoint: int = 1, step10_mode: str = "delayed", timeout: float = 2.0):
        controller = _FakeFanController(endpoint=endpoint, step10_mode=step10_mode)
        hooks = _RecordingHooks()
        mt_config = MatterTestConfig(
            endpoint=endpoint,
            timeout=timeout,
            dut_node_ids=[1],
            global_test_params={"pixit_fan_start_time": 0},
        )
        mobly_config = generate_mobly_test_config(mt_config)
        mobly_config.user_params["matter_test_config"] = global_stash.stash_globally(mt_config)
        mobly_config.user_params["default_controller"] = global_stash.stash_globally(controller)
        mobly_config.user_params["hooks"] = global_stash.stash_globally(hooks)

        test_inst = TC_FAN_4_1(mobly_config)
        test_inst.current_test_info = SimpleNamespace(name="test_TC_FAN_4_1")
        test_inst.current_step_index = 0
        test_inst.step_start_time = datetime.now(UTC)
        test_inst.step_skipped = False
        test_inst.stored_global_wildcard = controller.build_wildcard()
        test_inst.wildcard_subscription_handler = None
        test_inst._cq_excluded_attr_ids = frozenset()

        loop = asyncio.new_event_loop()
        test_inst.event_loop = loop
        try:
            test_inst.test_TC_FAN_4_1()
        finally:
            loop.close()
        return hooks

    def test_step10_awaits_delayed_percent_current_report(self):
        hooks = self._run_tc_fan_4_1(endpoint=1, step10_mode="delayed")
        self.assertNotIn("10", hooks.skipped_steps)

    def test_step10_uses_configured_non_default_endpoint(self):
        hooks = self._run_tc_fan_4_1(endpoint=2, step10_mode="delayed")
        self.assertNotIn("10", hooks.skipped_steps)

    def test_step10_ignores_report_from_other_endpoint(self):
        with self.assertRaises(signals.TestFailure) as ctx:
            self._run_tc_fan_4_1(endpoint=2, step10_mode="wrong_endpoint", timeout=0.2)
        self.assertIn("Did not find all expected last report values before time-out", str(ctx.exception))

    def test_step10_skipped_when_percent_current_already_matches(self):
        hooks = self._run_tc_fan_4_1(endpoint=1, step10_mode="immediate")
        self.assertIn("10", hooks.skipped_steps)

    def test_step10_times_out_with_test_failure_when_report_missing(self):
        with self.assertRaises(signals.TestFailure) as ctx:
            self._run_tc_fan_4_1(endpoint=1, step10_mode="missing", timeout=0.2)
        self.assertIn("Did not find all expected last report values before time-out", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
