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

# This test requires a TH_SERVER application. Please specify with --string-arg th_server_app_path:<path_to_app>

# See https://github.com/project-chip/connectedhomeip/blob/master/docs/testing/python.md#defining-the-ci-test-arguments
# for details about the block below.
#
# === BEGIN CI TEST ARGUMENTS ===
# test-runner-runs:
#   run1:
#     script-args: >
#       --string-arg jfa_server_app:${JF_ADMIN_APP}
#       --string-arg jfc_server_app:${JF_CONTROL_APP}
#       --trace-to json:${TRACE_TEST_JSON}.json
#       --trace-to perfetto:${TRACE_TEST_PERFETTO}.perfetto
#       --PICS src/app/tests/suites/certification/ci-pics-values
#     factory-reset: true
#     quiet: true
# === END CI TEST ARGUMENTS ===

import asyncio
import base64
import logging
import os
import random
import tempfile
from configparser import ConfigParser

from mobly import asserts

import matter.clusters as Clusters
from matter import CertificateAuthority
from matter.interaction_model import InteractionModelError, Status
# from matter.interaction_model import InteractionModelError
from matter.storage import VolatileTemporaryPersistentStorage
from matter.testing.apps import AppServerSubprocess, JFControllerSubprocess
from matter.testing.decorators import async_test_body
from matter.testing.matter_testing import MatterTestCommissioner
from matter.testing.runner import TestStep, default_matter_test_main

log = logging.getLogger(__name__)


class TC_JFDS_2_3(MatterTestCommissioner):

    @async_test_body
    async def setup_class(self):
        super().setup_class()

        self.fabric_a_ctrl = None
        self.fabric_a_admin = None
        self.storage_fabric_a = self.user_params.get("fabric_a_storage", None)
        self.fabric_a_server_app = None
        self.devCtrlEcoA = None
        self.certAuthorityManagerA = None
        self.fabric_a_persistent_storage = None

        jfc_server_app = self.user_params.get("jfc_server_app", None)
        if not jfc_server_app:
            asserts.fail("This test requires a Joint Fabric Controller app. Specify app path with --string-arg jfc_server_app:<path_to_app>")
        if not os.path.exists(jfc_server_app):
            asserts.fail(f"The path {jfc_server_app} does not exist")

        jfa_server_app = self.user_params.get("jfa_server_app", None)
        if not jfa_server_app:
            asserts.fail("This test requires a Joint Fabrics Admin app. Specify app path with --string-arg jfa_server_app:<path_to_app>")
        if not os.path.exists(jfa_server_app):
            asserts.fail(f"The path {jfa_server_app} does not exist")

        # Create a temporary storage directory for both ecosystems to keep KVS files if not already provided by user.
        if self.storage_fabric_a is None:
            self.storage_directory_ecosystem_a = tempfile.TemporaryDirectory(prefix=self.__class__.__name__+"_A_")
            self.storage_fabric_a = self.storage_directory_ecosystem_a.name
            log.info("Temporary storage directory: %s", self.storage_fabric_a)

        #####################################################################################################################################
        #
        # Initialize Ecosystem A
        #
        #####################################################################################################################################

        self.jfctrl_fabric_a_vid = random.randint(0x0001, 0xFFF0)
        self.jfadmin_fabric_a_node_id = 1
        self.fabric_a_admin = None
        # If test is executed in CI environment, start JFA app for Fabric B
        if self.is_pics_sdk_ci_only:
            self.jfadmin_fabric_a_passcode = random.randint(20202021, 20202099)
            self.jfadmin_fabric_a_discriminator = random.randint(0, 4095)
            self.dut_rpc_server_ip = "127.0.0.1"
            self.dut_rpc_server_port = str(self.get_random_port())
            # Start Fabric A JF-Administrator App
            self.fabric_a_admin = AppServerSubprocess(
                jfa_server_app,
                storage_dir=self.storage_fabric_a,
                port=self.get_random_port(),
                discriminator=self.jfadmin_fabric_a_discriminator,
                passcode=self.jfadmin_fabric_a_passcode,
                extra_args=["--capabilities", "0x04", "--rpc-server-port", self.dut_rpc_server_port])
            self.fabric_a_admin.start(
                expected_output="Server initialization complete",
                timeout=10)
        else:
            self.dut_rpc_server_ip = self.user_params.get("dut_rpc_server_ip", None)
            if not self.dut_rpc_server_ip:
                asserts.fail("DUT RPC server IP must be specified via --string-arg dut_rpc_server_ip:<ip_address>")
            self.dut_rpc_server_port = self.user_params.get("dut_rpc_server_port", None)
            if not self.dut_rpc_server_port:
                asserts.fail("DUT RPC server PORT must be specified via --string-arg dut_rpc_server_port:<port>")
            self.jfadmin_fabric_a_passcode = self.matter_test_config.setup_passcodes[0]
            if not self.jfadmin_fabric_a_passcode:
                asserts.fail(
                    "JF-Administrator passcode and discriminator must be specified via --passcode:<passcode> --discriminator:<discriminator>")
            self.jfadmin_fabric_a_discriminator = self.matter_test_config.discriminators[0]
            if not self.jfadmin_fabric_a_discriminator:
                asserts.fail(
                    "JF-Administrator passcode and discriminator must be specified via --passcode:<passcode> --discriminator:<discriminator>")

        # Start Fabric A JF-Controller App
        self.fabric_a_ctrl = JFControllerSubprocess(
            jfc_server_app,
            "JFC_A",  # Name of the controller instance, used for logging purposes in the JF-Controller app:w
            rpc_server_port=self.dut_rpc_server_port,
            storage_dir=self.storage_fabric_a,
            vendor_id=self.jfctrl_fabric_a_vid,
            extra_args=["--rpc-server-ip", self.dut_rpc_server_ip])
        self.fabric_a_ctrl.start(
            expected_output="CHIP task running",
            timeout=10)

        # Commission JF-ADMIN app with JF-Controller on Fabric A
        # Wait for the JFC's post-CommissioningComplete log. This message is emitted
        # after the full CommissioningComplete command/response round-trip, so by the
        # time it appears, HandleCommissioningCompleteEvent on the JFA has already
        # populated the Admin/Anchor CAT entries in GroupList.
        self.fabric_a_ctrl.send(
            message=f"pairing onnetwork {self.jfadmin_fabric_a_node_id} {self.jfadmin_fabric_a_passcode} --anchor true",
            expected_output=f"[JF] Anchor Administrator (nodeId={self.jfadmin_fabric_a_node_id}) commissioned with success",
            timeout=30)

        # Extract the Ecosystem A certificates and inject them in the storage that will be provided to a new Python Controller later
        jfcStorage = ConfigParser()
        jfcStorage.read(self.storage_fabric_a+'/chip_tool_config.alpha.ini')
        self.ecoACtrlStorage = {
            "sdk-config": {
                "ExampleOpCredsCAKey1": jfcStorage.get("Default", "ExampleOpCredsCAKey0"),
                "ExampleOpCredsICAKey1": jfcStorage.get("Default", "ExampleOpCredsICAKey0"),
                "ExampleCARootCert1": jfcStorage.get("Default", "ExampleCARootCert0"),
                "ExampleCAIntermediateCert1": jfcStorage.get("Default", "ExampleCAIntermediateCert0"),
            },
            "repl-config": {
                "caList": {
                    "1": [
                        {
                            "fabricId": 1,
                            "vendorId": self.jfctrl_fabric_a_vid
                        }
                    ]
                }
            }
        }
        # Extract CATs to be provided to the Python Controller later
        self.ecoACATs = base64.b64decode(jfcStorage.get("Default", "CommissionerCATs"))[::-1].hex().strip('0')

    def teardown_class(self):
        # Shutdown in the correct order: Controller -> CertificateAuthorityManager -> PersistentStorage
        if self.devCtrlEcoA is not None:
            self.devCtrlEcoA.Shutdown()
            self.devCtrlEcoA = None

        if self.certAuthorityManagerA is not None:
            self.certAuthorityManagerA.Shutdown()
            self.certAuthorityManagerA = None

        if self.fabric_a_persistent_storage is not None:
            self.fabric_a_persistent_storage.Shutdown()
            self.fabric_a_persistent_storage = None
        # Stop all Subprocesses that were started in this test case
        if self.fabric_a_admin is not None:
            self.fabric_a_admin.terminate()
        if self.fabric_a_ctrl is not None:
            self.fabric_a_ctrl.terminate()
        if self.fabric_a_server_app is not None:
            self.fabric_a_server_app.terminate()

        super().teardown_class()

    def steps_TC_JFDS_2_3(self) -> list[TestStep]:
        return [
            TestStep("1", "TH reads GroupList attribute from DUT",
                     "Note the number of entries returned. Verify that entries exist for the Admin CAT and the Anchor CAT. Note the GroupID for the Admin CAT as admin_cat_group_id and the GroupID for the AnchorCAT as anchor_cat_group_id"),
            TestStep("2", "TH sends AddGroup command to DUT with GroupID=0x000A",
                     "Verify that the DUT responds with Status as Success"),
            TestStep("3", "TH reads GroupList attribute from DUT",
                     "Verify that one entry has been added. Verify that the new entry has GroupID=0x000a and values matching Group added in step 2"),
            TestStep("4", "TH sends UpdateGroup command to DUT with GroupID=0x000a and other values different from values used in step 2",
                     "Verify that the DUT responds with Status as SUCCESS"),
            TestStep("5", "TH reads GroupList attribute from DUT",
                     "Verify that the entry with GroupID=0x000a has values matching values added in step 4"),
            TestStep("6", "TH sends RemoveGroup command to DUT with GroupID=0x000a",
                     "Verify that the DUT responds with Status as SUCCESS"),
            TestStep("7", "TH reads GroupList attribute from DUT",
                     "Verify that no entry with GroupID=0x000a exists in the list"),
            TestStep("8", "TH sends AddGroup command to DUT with GroupCAT: 0xFFFF_0001 (Admin CAT)",
                     "Verify that the DUT responds with Error with Status code CONSTRAINT_ERROR"),
            TestStep("9", "TH sends UpdateGroup command to DUT with GroupID=admin_cat_group_id",
                     "Verify that the DUT responds with Status code CONSTRAINT_ERROR"),
            TestStep("10", "TH sends RemoveGroup command to DUT with GroupID=admin_cat_group_id",
                     "Verify that the DUT responds with Status code CONSTRAINT_ERROR"),
            TestStep("11", "TH sends AddGroup command to DUT with GroupCAT: 0xFFFE_0001 (Anchor CAT)",
                     "Verify that the DUT responds with Error with Status code CONSTRAINT_ERROR"),
            TestStep("12", "TH sends UpdateGroup command to DUT with GroupID=anchor_cat_group_id",
                     "Verify that the DUT responds with Status code CONSTRAINT_ERROR"),
            TestStep("13", "TH sends RemoveGroup command to DUT with GroupID=anchor_cat_group_id",
                     "Verify that the DUT responds with Status code CONSTRAINT_ERROR"),
        ]

    def pics_TC_JFDS_2_3(self) -> list[str]:
        return ["JFDS.S"]

    @async_test_body
    async def test_TC_JFDS_2_3(self):
        # Creating a Controller for Ecosystem A
        self.fabric_a_persistent_storage = VolatileTemporaryPersistentStorage(
            self.ecoACtrlStorage['repl-config'], self.ecoACtrlStorage['sdk-config'])
        self.certAuthorityManagerA = CertificateAuthority.CertificateAuthorityManager(
            chipStack=self.matter_stack._chip_stack,
            persistentStorage=self.fabric_a_persistent_storage)
        self.certAuthorityManagerA.LoadAuthoritiesFromStorage()
        self.devCtrlEcoA = self.certAuthorityManagerA.activeCaList[0].adminList[0].NewController(
            nodeId=101,
            paaTrustStorePath=str(self.matter_test_config.paa_trust_store_path),
            catTags=[int(self.ecoACATs, 16)])

        # Discover endpoint with JointFabricDatastore cluster via Descriptor
        # Note: mDNS discovery may timeout in some environments. If this fails,
        # the test infrastructure may need network configuration adjustments.
        descriptor_response = await self.devCtrlEcoA.ReadAttribute(
            nodeId=self.jfadmin_fabric_a_node_id, attributes=[(Clusters.Descriptor)],
            returnClusterObject=True)

        jfds_endpoint = None
        for endpoint_id, endpoint_data in descriptor_response.items():
            if Clusters.JointFabricDatastore.id in endpoint_data[Clusters.Descriptor].serverList:
                jfds_endpoint = endpoint_id
                log.info("Found JointFabricDatastore cluster on endpoint %s", jfds_endpoint)
                break

        asserts.assert_is_not_none(jfds_endpoint, "JointFabricDatastore cluster not found on any endpoint")

        self.step("1")
        # Poll GroupList until HandleCommissioningCompleteEvent on the JFA has
        # populated both the Admin CAT (0xFFFF) and Anchor CAT (0xFFFE) entries.
        # The JFC's commissioning-complete log is NOT a reliable barrier: the JFA
        # processes kCommissioningComplete via PostEvent, which may be queued and
        # dispatched after the JFC has already printed its success message.
        kPollIntervalSec = 0.5
        kPollTimeoutSec = 15.0
        deadline = asyncio.get_event_loop().time() + kPollTimeoutSec
        admin_cat_group_id = None
        anchor_cat_group_id = None
        groupList = []
        while True:
            response = await self.devCtrlEcoA.ReadAttribute(
                nodeId=self.jfadmin_fabric_a_node_id,
                attributes=[(jfds_endpoint, Clusters.JointFabricDatastore.Attributes.GroupList)],
                returnClusterObject=True)
            # Until the JFA has added its Anchor and Administrator entries, the read fails with UNSUPPORTED_ACCESS.
            cluster = response.get(jfds_endpoint, {}).get(Clusters.JointFabricDatastore)
            groupList = getattr(cluster, "groupList", None)
            if not isinstance(groupList, list):
                groupList = []
            admin_cat_group_id = None
            anchor_cat_group_id = None
            for entry in groupList:
                if entry.groupCAT == 0xFFFF and admin_cat_group_id is None:
                    admin_cat_group_id = entry.groupID
                elif entry.groupCAT == 0xFFFE and anchor_cat_group_id is None:
                    anchor_cat_group_id = entry.groupID
            if admin_cat_group_id is not None and anchor_cat_group_id is not None:
                break
            if asyncio.get_event_loop().time() >= deadline:
                asserts.fail(
                    f"Timeout after {kPollTimeoutSec}s waiting for Admin/Anchor CAT entries in GroupList "
                    f"(admin={'found' if admin_cat_group_id is not None else 'missing'}, "
                    f"anchor={'found' if anchor_cat_group_id is not None else 'missing'})")
            await asyncio.sleep(kPollIntervalSec)

        num_entries = len(groupList)
        log.info("GroupList contains %s entries; Admin CAT GroupID=%s, Anchor CAT GroupID=%s",
                 num_entries, admin_cat_group_id, anchor_cat_group_id)

        # Store these for potential use in future steps
        self.admin_cat_group_id = admin_cat_group_id
        self.anchor_cat_group_id = anchor_cat_group_id

        self.step("2")
        # Create group struct with specified parameters
        step2_cmd = Clusters.JointFabricDatastore.Commands.AddGroup(
            groupID=0x000A,
            friendlyName="tc-jf-2.3",
            groupKeySetID=0x000B,
            groupCAT=0x0001,
            groupCATVersion=0x0001,
            groupPermission=Clusters.JointFabricDatastore.Enums.DatastoreAccessControlEntryPrivilegeEnum.kView)

        # Send AddGroup command to DUT
        try:
            await self.send_single_cmd(cmd=step2_cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id,
                                       endpoint=jfds_endpoint)
        except InteractionModelError as e:
            asserts.fail(f"Unexpected error when adding Group: {e}")

        self.step("3")
        # Read GroupList attribute again to verify the new entry was added
        response = await self.devCtrlEcoA.ReadAttribute(
            nodeId=self.jfadmin_fabric_a_node_id, attributes=[(jfds_endpoint, Clusters.JointFabricDatastore.Attributes.GroupList)],
            returnClusterObject=True)
        groupList = response[jfds_endpoint][Clusters.JointFabricDatastore].groupList

        # Verify that one entry has been added
        asserts.assert_greater(len(groupList), num_entries,
                               "A new entry was not added to GroupList")

        # Find and verify the entry with GroupID=0x000a
        found_entry = None
        for entry in groupList:
            if entry.groupID == 0x000A:
                found_entry = entry
                break

        asserts.assert_is_not_none(found_entry, "Entry with GroupID=0x000A not found in GroupList")

        # Verify all fields match the group added in step 2
        asserts.assert_equal(found_entry.groupID, step2_cmd.groupID, "GroupID does not match")
        asserts.assert_equal(found_entry.friendlyName, step2_cmd.friendlyName, "FriendlyName does not match")
        asserts.assert_equal(found_entry.groupKeySetID, step2_cmd.groupKeySetID, "GroupKeySetID does not match")
        asserts.assert_equal(found_entry.groupCAT, step2_cmd.groupCAT, "GroupCAT does not match")
        asserts.assert_equal(found_entry.groupCATVersion, step2_cmd.groupCATVersion, "GroupCATVersion does not match")
        asserts.assert_equal(found_entry.groupPermission, step2_cmd.groupPermission, "GroupPermission does not match")

        log.info("Successfully verified Group entry added in step 2")

        self.step("4")
        # Send UpdateGroup command with different values
        step4_cmd = Clusters.JointFabricDatastore.Commands.UpdateGroup(
            groupID=0x000A,
            friendlyName="tc-jf-2.3-update",
            groupKeySetID=0x000C,
            groupCAT=0x0001,
            groupCATVersion=0x0002,
            groupPermission=Clusters.JointFabricDatastore.Enums.DatastoreAccessControlEntryPrivilegeEnum.kOperate)
        try:
            await self.send_single_cmd(cmd=step4_cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id,
                                       endpoint=jfds_endpoint)
        except InteractionModelError as e:
            asserts.fail(f"Unexpected error when updating Group: {e}")

        self.step("5")
        # Read GroupList attribute to verify the update
        response = await self.devCtrlEcoA.ReadAttribute(
            nodeId=self.jfadmin_fabric_a_node_id, attributes=[(jfds_endpoint, Clusters.JointFabricDatastore.Attributes.GroupList)],
            returnClusterObject=True)
        groupList = response[jfds_endpoint][Clusters.JointFabricDatastore].groupList

        # Find and verify the updated entry with GroupID=0x000a
        found_entry = None
        for entry in groupList:
            if entry.groupID == 0x000A:
                found_entry = entry
                break

        asserts.assert_is_not_none(found_entry, "Entry with GroupID=0x000A not found in GroupList after update")

        # Verify all fields match the group updated in step 4
        asserts.assert_equal(found_entry.groupID, step4_cmd.groupID, "GroupID does not match")
        asserts.assert_equal(found_entry.friendlyName, step4_cmd.friendlyName, "FriendlyName does not match")
        asserts.assert_equal(found_entry.groupKeySetID, step4_cmd.groupKeySetID, "GroupKeySetID does not match")
        asserts.assert_equal(found_entry.groupCAT, step4_cmd.groupCAT, "GroupCAT does not match")
        asserts.assert_equal(found_entry.groupCATVersion, step4_cmd.groupCATVersion, "GroupCATVersion does not match")
        asserts.assert_equal(found_entry.groupPermission, step4_cmd.groupPermission, "GroupPermission does not match")

        log.info("Successfully verified Group entry updated in step 4")

        self.step("6")
        # Send RemoveGroup command
        cmd = Clusters.JointFabricDatastore.Commands.RemoveGroup(0x000A)
        try:
            await self.send_single_cmd(cmd=cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id,
                                       endpoint=jfds_endpoint)
        except InteractionModelError as e:
            asserts.fail(f"Unexpected error when removing Group: {e}")

        self.step("7")
        # Read GroupList attribute to verify the entry was removed
        response = await self.devCtrlEcoA.ReadAttribute(
            nodeId=self.jfadmin_fabric_a_node_id, attributes=[(jfds_endpoint, Clusters.JointFabricDatastore.Attributes.GroupList)],
            returnClusterObject=True)
        groupList = response[jfds_endpoint][Clusters.JointFabricDatastore].groupList

        # Verify that no entry with GroupID=0x000a exists
        found_entry = False
        for entry in groupList:
            if entry.groupID == 0x000A:
                found_entry = True
                break

        asserts.assert_false(found_entry, "Entry with GroupID=0x000A should not exist in GroupList after removal")

        self.step("8")
        # Admin CAT entries are datastore-managed and cannot be created through AddGroup;
        # the command must reject the reserved Admin CAT (0xFFFF_0001) with CONSTRAINT_ERROR.
        step8_cmd = Clusters.JointFabricDatastore.Commands.AddGroup(
            groupID=0x000A,
            friendlyName="tc-jf-2.3",
            groupKeySetID=0x000B,
            groupCAT=0xFFFF,
            groupCATVersion=0x0001,
            groupPermission=Clusters.JointFabricDatastore.Enums.DatastoreAccessControlEntryPrivilegeEnum.kView)

        try:
            await self.send_single_cmd(cmd=step8_cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id, endpoint=jfds_endpoint)
            asserts.fail("Expected CONSTRAINT_ERROR but command succeeded")
        except InteractionModelError as e:
            asserts.assert_equal(e.status, Status.ConstraintError,
                                 f"Expected CONSTRAINT_ERROR but got {e.status}")

        self.step("9")
        # Try to update the Admin CAT group - should fail with CONSTRAINT_ERROR
        step9_cmd = Clusters.JointFabricDatastore.Commands.UpdateGroup(
            groupID=self.admin_cat_group_id,
            friendlyName="tc-jf-2.3-update",
            groupKeySetID=0x000C,
            groupCAT=0x0003,
            groupCATVersion=0x0002,
            groupPermission=Clusters.JointFabricDatastore.Enums.DatastoreAccessControlEntryPrivilegeEnum.kAdminister)

        try:
            await self.send_single_cmd(cmd=step9_cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id, endpoint=jfds_endpoint)
            asserts.fail("Expected CONSTRAINT_ERROR but command succeeded")
        except InteractionModelError as e:
            asserts.assert_equal(e.status, Status.ConstraintError,
                                 f"Expected CONSTRAINT_ERROR but got {e.status}")

        self.step("10")
        # Try to remove the Admin CAT group - should fail with CONSTRAINT_ERROR
        cmd = Clusters.JointFabricDatastore.Commands.RemoveGroup(self.admin_cat_group_id)
        try:
            await self.send_single_cmd(cmd=cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id, endpoint=jfds_endpoint)
            asserts.fail("Expected CONSTRAINT_ERROR but command succeeded")
        except InteractionModelError as e:
            asserts.assert_equal(e.status, Status.ConstraintError,
                                 f"Expected CONSTRAINT_ERROR but got {e.status}")

        self.step("11")
        # Try to add a group with Anchor CAT (0xFFFE_0001) - should fail with CONSTRAINT_ERROR
        step11_cmd = Clusters.JointFabricDatastore.Commands.AddGroup(
            groupID=0x000A,
            friendlyName="tc-jf-2.3",
            groupKeySetID=0x000B,
            groupCAT=0xFFFE,
            groupCATVersion=0x0001,
            groupPermission=Clusters.JointFabricDatastore.Enums.DatastoreAccessControlEntryPrivilegeEnum.kView)

        try:
            await self.send_single_cmd(cmd=step11_cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id, endpoint=jfds_endpoint)
            asserts.fail("Expected CONSTRAINT_ERROR but command succeeded")
        except InteractionModelError as e:
            asserts.assert_equal(e.status, Status.ConstraintError,
                                 f"Expected CONSTRAINT_ERROR but got {e.status}")

        self.step("12")
        # # Try to update the Anchor CAT group - should fail with CONSTRAINT_ERROR
        step12_cmd = Clusters.JointFabricDatastore.Commands.UpdateGroup(
            groupID=self.anchor_cat_group_id,
            friendlyName="tc-jf-2.3-update",
            groupKeySetID=0x000C,
            groupCAT=0x0003,
            groupCATVersion=0x0002,
            groupPermission=Clusters.JointFabricDatastore.Enums.DatastoreAccessControlEntryPrivilegeEnum.kAdminister)

        cmd = step12_cmd
        try:
            await self.send_single_cmd(cmd=cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id, endpoint=jfds_endpoint)
            asserts.fail("Expected CONSTRAINT_ERROR but command succeeded")
        except InteractionModelError as e:
            asserts.assert_equal(e.status, Status.ConstraintError,
                                 f"Expected CONSTRAINT_ERROR but got {e.status}")

        self.step("13")
        # Try to remove the Anchor CAT group - should fail with CONSTRAINT_ERROR
        cmd = Clusters.JointFabricDatastore.Commands.RemoveGroup(self.anchor_cat_group_id)
        try:
            await self.send_single_cmd(cmd=cmd, dev_ctrl=self.devCtrlEcoA, node_id=self.jfadmin_fabric_a_node_id, endpoint=jfds_endpoint)
            asserts.fail("Expected CONSTRAINT_ERROR but command succeeded")
        except InteractionModelError as e:
            asserts.assert_equal(e.status, Status.ConstraintError,
                                 f"Expected CONSTRAINT_ERROR but got {e.status}")


if __name__ == "__main__":
    default_matter_test_main()
