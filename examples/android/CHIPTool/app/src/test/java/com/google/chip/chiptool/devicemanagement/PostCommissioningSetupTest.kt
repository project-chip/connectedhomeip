/*
 *   Copyright (c) 2026 Project CHIP Authors
 *   All rights reserved.
 *
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 *
 */
package com.google.chip.chiptool.devicemanagement

import android.bluetooth.BluetoothGatt
import android.content.Intent
import android.nfc.NfcAdapter
import android.os.BadParcelableException
import chip.platform.BleManager
import com.google.chip.chiptool.CHIPToolActivity
import com.google.chip.chiptool.provisioning.DeviceProvisioningFragment
import com.google.chip.chiptool.setuppayloadscanner.CHIPDeviceInfo
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.first
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.mockito.Mockito

class PostCommissioningSetupTest {

  private lateinit var registry: CommissionedNodeRegistry
  private lateinit var synchronizer: MatterStateSynchronizer
  private lateinit var dispatcher: UniversalMatterDispatcher
  private lateinit var viewModel: DeviceManagementViewModel

  @Before
  fun setUp() {
    registry = CommissionedNodeRegistry()
    synchronizer = MatterStateSynchronizer(registry)
    dispatcher = UniversalMatterDispatcher(registry)
    viewModel =
      DeviceManagementViewModel(
        nodeRegistry = registry,
        stateSynchronizer = synchronizer,
        dispatcher = dispatcher,
        coroutineScope = CoroutineScope(Dispatchers.Default),
      )
  }

  @Test
  fun testAutoRegisterNewlyCommissionedNode() {
    val newNodeId = 0x9001L
    val deviceInfo =
      CHIPDeviceInfo(
        version = 0,
        vendorId = 0xFFF1,
        productId = 0x8001,
        discriminator = 3840,
        setupPinCode = 20202021L,
      )

    val registered = PostCommissioningDialogHelper.autoRegisterNode(registry, newNodeId, deviceInfo)
    assertNotNull(registered)
    assertEquals(newNodeId, registered.nodeId)
    assertEquals("Unassigned", registered.roomName)
    assertTrue(
      registered.nodeLabel.contains("Matter Device") || registered.nodeLabel.contains("9001")
    )

    val retrieved = registry.getNode(newNodeId)
    assertNotNull(retrieved)
    assertEquals(newNodeId, retrieved?.nodeId)
  }

  @Test
  fun testUpdateNodeMetadataAndAliases() {
    val newNodeId = 0x9002L
    registry.autoRegisterCommissionedNode(
      nodeId = newNodeId,
      defaultLabel = "Test Light",
      productName = "Smart LED",
      roomName = "Unassigned",
    )

    val updated =
      registry.updateNodeMetadata(
        nodeId = newNodeId,
        nodeLabel = "Kitchen Island Pendant",
        roomName = "Kitchen",
        aliases = listOf("island light", "counter spot", "cooking light"),
      )

    assertNotNull(updated)
    assertEquals("Kitchen Island Pendant", updated?.nodeLabel)
    assertEquals("Kitchen", updated?.roomName)
    assertEquals(3, updated?.aliases?.size)
    assertTrue(updated?.aliases?.contains("island light") == true)

    // Test query resolution
    val queryMatches = registry.findNodesByQuery("counter spot")
    assertEquals(1, queryMatches.size)
    assertEquals(newNodeId, queryMatches.first().nodeId)
  }

  @Test
  fun testUnassignedRoomGroupingPinnedToTop() {
    registry.clear()

    // Add nodes in various rooms
    registry.registerNode(
      CommissionedNode(nodeId = 0x1001L, nodeLabel = "Living Room Light", roomName = "Living Room")
    )
    registry.registerNode(
      CommissionedNode(nodeId = 0x1002L, nodeLabel = "Kitchen Light", roomName = "Kitchen")
    )
    registry.registerNode(
      CommissionedNode(nodeId = 0x1003L, nodeLabel = "Bedroom Fan", roomName = "Bedroom")
    )
    // Add unassigned node
    registry.registerNode(
      CommissionedNode(
        nodeId = 0x9003L,
        nodeLabel = "Newly Commissioned Plug",
        roomName = "Unassigned",
      )
    )

    viewModel.refreshFabric()

    val hierarchy =
      kotlinx.coroutines.runBlocking {
        kotlinx.coroutines.withTimeout(5_000) {
          viewModel.filteredRoomHierarchy.first { it.size == 4 }
        }
      }
    assertEquals(4, hierarchy.size)

    // Verify "Unassigned" is sorted to the very TOP
    assertEquals("Unassigned", hierarchy.first().roomName)
    assertEquals(1, hierarchy.first().deviceCards.size)
    assertEquals(0x9003L, hierarchy.first().deviceCards.first().nodeId)
  }

  @Test
  fun testUnassignedStatusBadgeGeneration() {
    val unassignedNode =
      CommissionedNode(nodeId = 0x9004L, nodeLabel = "New Sensor", roomName = "Unassigned")

    val cardState = RoomDeviceHierarchyMapper.toDeviceCardState(unassignedNode)
    assertEquals("Unassigned", cardState.roomName)

    val unassignedBadge = cardState.badges.firstOrNull { it.type == DeviceBadgeType.UNASSIGNED }
    assertNotNull(unassignedBadge)
    assertEquals("Unassigned", unassignedBadge?.label)

    // Assigned node should NOT have UNASSIGNED badge
    val assignedNode = unassignedNode.copy(roomName = "Living Room")
    val assignedCardState = RoomDeviceHierarchyMapper.toDeviceCardState(assignedNode)
    val noBadge = assignedCardState.badges.firstOrNull { it.type == DeviceBadgeType.UNASSIGNED }
    assertEquals(null, noBadge)
  }

  @Test
  fun testBasicInformationClusterMetadataRegistered() {
    val basicInfo =
      MatterClusterMetaRegistry.getCluster(MatterClusterMetaRegistry.CLUSTER_BASIC_INFORMATION)
    assertNotNull(basicInfo)
    assertEquals("BasicInformation", basicInfo?.name)

    val nodeLabelAttr = basicInfo?.attributes?.get(0x0005L)
    assertNotNull(nodeLabelAttr)
    assertEquals("NodeLabel", nodeLabelAttr?.name)
    assertTrue(nodeLabelAttr?.isWritable == true)
  }

  @Test
  fun testShouldShowPostCommissioningDialogPolicy() {
    assertEquals(
      "chiptool_skip_post_commissioning_dialog",
      CHIPToolActivity.SETTING_SKIP_POST_COMMISSIONING_DIALOG,
    )

    // Automated commissioning intents never show the post-commissioning dialog.
    assertFalse(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = true,
        intentShowDialogExtra = null,
        isDebuggable = false,
        skipDialogSettingValue = 0,
      )
    )
    assertFalse(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = true,
        intentShowDialogExtra = true,
        isDebuggable = true,
        skipDialogSettingValue = 0,
      )
    )

    // Explicit intent extra overrides the global setting in debuggable builds only.
    assertFalse(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = false,
        intentShowDialogExtra = false,
        isDebuggable = true,
        skipDialogSettingValue = 0,
      )
    )
    assertTrue(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = false,
        intentShowDialogExtra = true,
        isDebuggable = true,
        skipDialogSettingValue = 1,
      )
    )

    // Non-debuggable (release) builds always ignore both the intent extra and global opt-out.
    assertTrue(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = false,
        intentShowDialogExtra = false,
        isDebuggable = false,
        skipDialogSettingValue = 0,
      )
    )
    assertTrue(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = false,
        intentShowDialogExtra = null,
        isDebuggable = false,
        skipDialogSettingValue = 1,
      )
    )

    // Debuggable builds preserve human interactive launches (setting=0) and opt out when non-zero.
    assertTrue(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = false,
        intentShowDialogExtra = null,
        isDebuggable = true,
        skipDialogSettingValue = 0,
      )
    )
    assertFalse(
      CHIPToolActivity.shouldShowPostCommissioningDialog(
        wasAutomatedIntent = false,
        intentShowDialogExtra = null,
        isDebuggable = true,
        skipDialogSettingValue = 1,
      )
    )
  }

  @Test
  fun testClassifyNewIntentRoutesAndResetToHomeGating() {
    assertEquals(
      "com.google.chip.chiptool.action.RESET_TO_HOME",
      CHIPToolActivity.ACTION_RESET_TO_HOME,
    )

    assertEquals(
      CHIPToolActivity.NewIntentRoute.RESET_TO_HOME,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_RESET_TO_HOME,
        openScanExtra = false,
        isDebuggable = true,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.IGNORE,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_RESET_TO_HOME,
        openScanExtra = false,
        isDebuggable = false,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.IGNORE,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_RESET_TO_HOME,
        openScanExtra = true,
        isDebuggable = false,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.IGNORE,
      CHIPToolActivity.classifyNewIntent(
        action = Intent.ACTION_MAIN,
        openScanExtra = false,
        isDebuggable = true,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.OPEN_SCAN,
      CHIPToolActivity.classifyNewIntent(action = null, openScanExtra = true, isDebuggable = false),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.NFC,
      CHIPToolActivity.classifyNewIntent(
        action = NfcAdapter.ACTION_NDEF_DISCOVERED,
        openScanExtra = false,
        isDebuggable = false,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.RETURN_VIEW,
      CHIPToolActivity.classifyNewIntent(
        action = Intent.ACTION_VIEW,
        openScanExtra = false,
        isDebuggable = false,
      ),
    )
    // Automated commissioning intents are ignored on release builds so they cannot clobber
    // queued pendingNewIntent state.
    assertEquals(
      CHIPToolActivity.NewIntentRoute.IGNORE,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_COMMISSION_BLE_WIFI,
        openScanExtra = false,
        isDebuggable = false,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.IGNORE,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_COMMISSION_BLE_THREAD,
        openScanExtra = false,
        isDebuggable = false,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.AUTOMATED_COMMISSIONING,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_COMMISSION_BLE_WIFI,
        openScanExtra = false,
        isDebuggable = true,
      ),
    )
    assertEquals(
      CHIPToolActivity.NewIntentRoute.AUTOMATED_COMMISSIONING,
      CHIPToolActivity.classifyNewIntent(
        action = CHIPToolActivity.ACTION_COMMISSION_BLE_THREAD,
        openScanExtra = false,
        isDebuggable = true,
      ),
    )
  }

  @Test
  fun testPendingCommissioningNavigationRoundTrip() {
    val samples =
      listOf(
        CHIPToolActivity.PendingCommissioningNavigation.PostCommissioningDialog(
          code = 0L,
          nodeId = 0x1234L,
        ),
        CHIPToolActivity.PendingCommissioningNavigation.DeviceCenter,
        CHIPToolActivity.PendingCommissioningNavigation.SelectAction,
      )

    for (sample in samples) {
      val (type, code, nodeId) = CHIPToolActivity.encodePendingNavigation(sample)
      assertEquals(sample, CHIPToolActivity.decodePendingNavigation(type, code, nodeId))
    }

    val (nullType, nullCode, nullNodeId) = CHIPToolActivity.encodePendingNavigation(null)
    assertNull(nullType)
    assertNull(CHIPToolActivity.decodePendingNavigation(nullType, nullCode, nullNodeId))
    assertNull(CHIPToolActivity.decodePendingNavigation("unknown", 1L, 2L))
  }

  @Test
  fun testSafeIntentExtraHelpersCatchBadParcelableAndRuntimeExceptions() {
    assertFalse(CHIPToolActivity.safeHasExtra(null, "k"))
    assertTrue(CHIPToolActivity.safeGetBooleanExtra(null, "k", true))
    assertNull(CHIPToolActivity.safeGetStringExtra(null, "k"))
    assertEquals(42, CHIPToolActivity.safeGetIntExtra(null, "k", 42))
    assertEquals(99L, CHIPToolActivity.safeGetLongExtra(null, "k", 99L))
    assertNull(CHIPToolActivity.safeGetParcelableArrayExtra(null, "k"))

    val maliciousIntent = Mockito.mock(Intent::class.java)
    Mockito.`when`(maliciousIntent.hasExtra("bad"))
      .thenThrow(BadParcelableException("Unknown parcelable"))
    Mockito.`when`(maliciousIntent.getBooleanExtra("bad", false))
      .thenThrow(BadParcelableException("Unknown parcelable"))
    Mockito.`when`(maliciousIntent.getStringExtra("bad"))
      .thenThrow(RuntimeException("Corrupt bundle"))
    Mockito.`when`(maliciousIntent.getIntExtra("bad", 7))
      .thenThrow(BadParcelableException("Unknown parcelable"))
    Mockito.`when`(maliciousIntent.getLongExtra("bad", 11L))
      .thenThrow(RuntimeException("Corrupt bundle"))
    @Suppress("DEPRECATION")
    Mockito.`when`(maliciousIntent.getParcelableArrayExtra("bad"))
      .thenThrow(BadParcelableException("Unknown parcelable"))

    assertFalse(CHIPToolActivity.safeHasExtra(maliciousIntent, "bad"))
    assertFalse(CHIPToolActivity.safeGetBooleanExtra(maliciousIntent, "bad", false))
    assertNull(CHIPToolActivity.safeGetStringExtra(maliciousIntent, "bad"))
    assertEquals(7, CHIPToolActivity.safeGetIntExtra(maliciousIntent, "bad", 7))
    assertEquals(11L, CHIPToolActivity.safeGetLongExtra(maliciousIntent, "bad", 11L))
    assertNull(CHIPToolActivity.safeGetParcelableArrayExtra(maliciousIntent, "bad"))

    val validIntent = Mockito.mock(Intent::class.java)
    Mockito.`when`(validIntent.hasExtra("ok")).thenReturn(true)
    Mockito.`when`(validIntent.getBooleanExtra("ok", false)).thenReturn(true)
    Mockito.`when`(validIntent.getStringExtra("ok")).thenReturn("hello")
    Mockito.`when`(validIntent.getIntExtra("ok", 0)).thenReturn(123)
    Mockito.`when`(validIntent.getLongExtra("ok", 0L)).thenReturn(456L)

    assertTrue(CHIPToolActivity.safeHasExtra(validIntent, "ok"))
    assertTrue(CHIPToolActivity.safeGetBooleanExtra(validIntent, "ok", false))
    assertEquals("hello", CHIPToolActivity.safeGetStringExtra(validIntent, "ok"))
    assertEquals(123, CHIPToolActivity.safeGetIntExtra(validIntent, "ok", 0))
    assertEquals(456L, CHIPToolActivity.safeGetLongExtra(validIntent, "ok", 0L))
  }

  @OptIn(ExperimentalCoroutinesApi::class)
  @Test
  fun testShouldRemoveBleConnectionChecksSlotIdentity() {
    val gattA = Mockito.mock(BluetoothGatt::class.java)
    val gattB = Mockito.mock(BluetoothGatt::class.java)
    val bleManager = Mockito.mock(BleManager::class.java)

    assertFalse(DeviceProvisioningFragment.shouldRemoveBleConnection(bleManager, gattA, 0))
    assertFalse(DeviceProvisioningFragment.shouldRemoveBleConnection(bleManager, gattA, -1))
    assertFalse(DeviceProvisioningFragment.shouldRemoveBleConnection(bleManager, null, 1))
    Mockito.verify(bleManager, Mockito.never()).getConnection(Mockito.anyInt())

    Mockito.`when`(bleManager.getConnection(1)).thenReturn(gattA)
    assertTrue(DeviceProvisioningFragment.shouldRemoveBleConnection(bleManager, gattA, 1))

    // Reused slot holding a different GATT instance must not be removed.
    Mockito.`when`(bleManager.getConnection(1)).thenReturn(gattB)
    assertFalse(DeviceProvisioningFragment.shouldRemoveBleConnection(bleManager, gattA, 1))

    Mockito.`when`(bleManager.getConnection(1)).thenReturn(null)
    assertFalse(DeviceProvisioningFragment.shouldRemoveBleConnection(bleManager, gattA, 1))
  }

  @Test
  fun testIsValidWifiCredentialMatchesNetworkCommissioningLengths() {
    // Lengths accepted by NetworkCommissioningCluster AddOrUpdateWiFiNetwork.
    assertTrue(CHIPToolActivity.isValidWifiCredential(""))
    assertTrue(CHIPToolActivity.isValidWifiCredential("abcde"))
    assertTrue(CHIPToolActivity.isValidWifiCredential("12345678"))
    assertTrue(CHIPToolActivity.isValidWifiCredential("ChipWiFiPassword123"))
    assertTrue(CHIPToolActivity.isValidWifiCredential("p".repeat(63)))
    assertTrue(CHIPToolActivity.isValidWifiCredential("0123456789abcdefABCDEF".repeat(3).take(64)))

    // Lengths the device rejects with ConstraintError.
    assertFalse(CHIPToolActivity.isValidWifiCredential("a"))
    assertFalse(CHIPToolActivity.isValidWifiCredential("abcd"))
    assertFalse(CHIPToolActivity.isValidWifiCredential("abcdef"))
    assertFalse(CHIPToolActivity.isValidWifiCredential("1234567"))
    assertFalse(CHIPToolActivity.isValidWifiCredential("g".repeat(64)))
    assertFalse(CHIPToolActivity.isValidWifiCredential("a".repeat(65)))
  }

  @Test
  fun testPersistablePendingIntentDropsAutomatedCommissioningIntents() {
    assertNull(CHIPToolActivity.persistablePendingIntent(null))

    for (action in
      listOf(
        CHIPToolActivity.ACTION_COMMISSION_BLE_WIFI,
        CHIPToolActivity.ACTION_COMMISSION_BLE_THREAD,
      )) {
      val credentialIntent = Mockito.mock(Intent::class.java)
      Mockito.`when`(credentialIntent.action).thenReturn(action)
      assertNull(CHIPToolActivity.persistablePendingIntent(credentialIntent))
    }

    val resetIntent = Mockito.mock(Intent::class.java)
    Mockito.`when`(resetIntent.action).thenReturn(CHIPToolActivity.ACTION_RESET_TO_HOME)
    assertEquals(resetIntent, CHIPToolActivity.persistablePendingIntent(resetIntent))
  }

  @Test
  fun testShouldCaptureInitialShowDialogExtraSkipsAutomatedAndExternalIntents() {
    assertFalse(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(
        CHIPToolActivity.ACTION_COMMISSION_BLE_WIFI
      )
    )
    assertFalse(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(
        CHIPToolActivity.ACTION_COMMISSION_BLE_THREAD
      )
    )
    assertFalse(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(NfcAdapter.ACTION_NDEF_DISCOVERED)
    )
    assertFalse(CHIPToolActivity.shouldCaptureInitialShowDialogExtra(Intent.ACTION_VIEW))
    assertTrue(CHIPToolActivity.shouldCaptureInitialShowDialogExtra(null))
    assertTrue(CHIPToolActivity.shouldCaptureInitialShowDialogExtra(Intent.ACTION_MAIN))
    assertTrue(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(CHIPToolActivity.ACTION_RESET_TO_HOME)
    )
  }

  @Test
  fun testShouldCaptureInitialShowDialogExtraRespectsOpenScanExtra() {
    assertTrue(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(Intent.ACTION_VIEW, openScanExtra = true)
    )
    assertTrue(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(
        NfcAdapter.ACTION_NDEF_DISCOVERED,
        openScanExtra = true,
      )
    )
    assertFalse(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(
        CHIPToolActivity.ACTION_COMMISSION_BLE_WIFI,
        openScanExtra = true,
      )
    )
    assertFalse(
      CHIPToolActivity.shouldCaptureInitialShowDialogExtra(
        CHIPToolActivity.ACTION_COMMISSION_BLE_THREAD,
        openScanExtra = true,
      )
    )
  }
}
