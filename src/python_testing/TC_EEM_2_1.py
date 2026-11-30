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

# See https://github.com/project-chip/connectedhomeip/blob/master/docs/testing/python.md#defining-the-ci-test-arguments
# for details about the block below.
#
# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     app: ${EVSE_APP}
#     app-args: >
#       --discriminator 1234
#       --KVS kvs1
#       --trace-to json:${TRACE_APP}.json
#       --enable-key 000102030405060708090a0b0c0d0e0f
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --hex-arg enableKey:000102030405060708090a0b0c0d0e0f
#       --endpoint 1
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#     factory-reset: true
#     quiet: true
#   run2:
#     app: ${ALL_DEVICES_APP}
#     app-args: >
#       --device electrical-sensor:1
#       --discriminator 1234
#       --KVS kvs1
#       --trace-to json:${TRACE_APP}.json
#       --enable-key 000102030405060708090a0b0c0d0e0f
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --hex-arg enableKey:000102030405060708090a0b0c0d0e0f
#       --endpoint 1
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#     factory-reset: true
#     quiet: true
#   run3:
#     app: ${ALL_DEVICES_APP}
#     app-args: >
#       --device solar-power:1
#       --discriminator 1234
#       --KVS kvs1
#       --trace-to json:${TRACE_APP}.json
#       --enable-key 000102030405060708090a0b0c0d0e0f
#     script-args: >
#       --storage-path admin_storage.json
#       --commissioning-method on-network
#       --discriminator 1234
#       --passcode 20202021
#       --hex-arg enableKey:000102030405060708090a0b0c0d0e0f
#       --endpoint 4
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

import logging

from mobly import asserts
from support_modules.energy_reporting_utils import EnergyReportingBaseTestHelper

import matter.clusters as Clusters
from matter.clusters.Types import NullValue
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissionedDevice
from matter.testing.runner import TestStep, default_matter_test_main

log = logging.getLogger(__name__)


class TC_EEM_2_1(MatterTestCommissionedDevice, EnergyReportingBaseTestHelper):

    def desc_TC_EEM_2_1(self) -> str:
        """Returns a description of this test"""
        return "5.1.2. [TC-EEM-2.1] Attributes with Server as DUT"

    def pics_TC_EEM_2_1(self):
        """ This function returns a list of PICS for this test case that must be True for the test to be run"""
        return ["EEM.S"]

    def steps_TC_EEM_2_1(self) -> list[TestStep]:
        return [
            TestStep("1", "Commissioning, already done"),
            TestStep("2", "TH reads Accuracy attribute",
                     "Verify that the DUT response contains a MeasurementAccuracyStruct value."),
            TestStep("3", "TH reads CumulativeEnergyImported attribute",
                     "Verify that the DUT response contains either null or an EnergyMeasurementStruct value."),
            TestStep("4", "TH reads CumulativeEnergyExported attribute",
                     "Verify that the DUT response contains either null or an EnergyMeasurementStruct value."),
            TestStep("5", "TH reads PeriodicEnergyImported attribute",
                     "Verify that the DUT response contains either null or an EnergyMeasurementStruct value."),
            TestStep("6", "TH reads PeriodicEnergyExported attribute",
                     "Verify that the DUT response contains either null or an EnergyMeasurementStruct value."),
            TestStep("7", "TH reads CumulativeEnergyReset attribute",
                     "Verify that the DUT response contains either null or an CumulativeEnergyResetStruct value."),
        ]

    @async_test_body
    async def test_TC_EEM_2_1(self):

        self.step("1")
        # Commission DUT - already done

        self.step("2")
        accuracy = await self.read_eem_attribute_expect_success("Accuracy")
        log.info("Rx'd Accuracy: %s", accuracy)
        asserts.assert_not_equal(
            accuracy, NullValue, "Accuracy is not allowed to be null")
        asserts.assert_equal(accuracy.measurementType, Clusters.ElectricalEnergyMeasurement.Enums.MeasurementTypeEnum.kElectricalEnergy,
                             "Accuracy measurementType must be ElectricalEnergy")

        self.step("3")
        if self.pics_guard(self.check_pics("EEM.S.A0001")):
            cumulativeEnergyImported = await self.read_eem_attribute_expect_success("CumulativeEnergyImported")
            log.info(
                "Rx'd CumulativeEnergyImported: %s", cumulativeEnergyImported)

        self.step("4")
        if self.pics_guard(self.check_pics("EEM.S.A0002")):
            cumulativeEnergyExported = await self.read_eem_attribute_expect_success("CumulativeEnergyExported")
            log.info(
                "Rx'd CumulativeEnergyExported: %s", cumulativeEnergyExported)

        self.step("5")
        if self.pics_guard(self.check_pics("EEM.S.A0003")):
            periodicEnergyImported = await self.read_eem_attribute_expect_success("PeriodicEnergyImported")
            log.info(
                "Rx'd PeriodicEnergyImported: %s", periodicEnergyImported)

        self.step("6")
        if self.pics_guard(self.check_pics("EEM.S.A0004")):
            periodicEnergyExported = await self.read_eem_attribute_expect_success("PeriodicEnergyExported")
            log.info(
                "Rx'd PeriodicEnergyExported: %s", periodicEnergyExported)

        self.step("7")
        if self.pics_guard(self.check_pics("EEM.S.A0005")):
            cumulativeEnergyReset = await self.read_eem_attribute_expect_success("CumulativeEnergyReset")
            log.info("Rx'd CumulativeEnergyReset: %s", cumulativeEnergyReset)


if __name__ == "__main__":
    default_matter_test_main()
