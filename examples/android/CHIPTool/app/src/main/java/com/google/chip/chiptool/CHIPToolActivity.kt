/*
 *   Copyright (c) 2020 Project CHIP Authors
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
package com.google.chip.chiptool

import android.content.Intent
import android.content.pm.ApplicationInfo
import android.net.Uri
import android.nfc.NdefMessage
import android.nfc.NfcAdapter
import android.os.Bundle
import android.provider.Settings
import android.util.Base64
import android.util.Log
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.fragment.app.Fragment
import androidx.fragment.app.FragmentManager
import com.google.chip.chiptool.devicemanagement.CenterConnectionManager
import com.google.chip.chiptool.devicemanagement.CommissionedNodeRegistry
import com.google.chip.chiptool.devicemanagement.DeviceCenterFragment
import com.google.chip.chiptool.devicemanagement.PostCommissioningDialogHelper
import com.google.chip.chiptool.provisioning.AddressCommissioningFragment
import com.google.chip.chiptool.provisioning.DeviceProvisioningFragment
import com.google.chip.chiptool.provisioning.EnterNetworkFragment
import com.google.chip.chiptool.provisioning.ProvisionNetworkType
import com.google.chip.chiptool.setuppayloadscanner.BarcodeFragment
import com.google.chip.chiptool.setuppayloadscanner.CHIPDeviceDetailsFragment
import com.google.chip.chiptool.setuppayloadscanner.CHIPDeviceInfo
import com.google.chip.chiptool.setuppayloadscanner.CHIPLedgerDetailsFragment
import com.google.chip.chiptool.util.DeviceIdUtil
import matter.onboardingpayload.OnboardingPayload
import matter.onboardingpayload.OnboardingPayloadParser
import matter.onboardingpayload.UnrecognizedQrCodeException
import org.json.JSONObject

class CHIPToolActivity :
  AppCompatActivity(),
  BarcodeFragment.Callback,
  SelectActionFragment.Callback,
  DeviceProvisioningFragment.Callback,
  EnterNetworkFragment.Callback,
  CHIPDeviceDetailsFragment.Callback,
  CHIPLedgerDetailsFragment.Callback {

  private sealed interface PendingCommissioningNavigation {
    data class PostCommissioningDialog(val code: Long, val nodeId: Long) :
      PendingCommissioningNavigation

    data object DeviceCenter : PendingCommissioningNavigation

    data object SelectAction : PendingCommissioningNavigation
  }

  private var networkType: ProvisionNetworkType? = null
  private var deviceInfo: CHIPDeviceInfo? = null
  private var isAutomatedCommissioningIntent: Boolean = false
  private var pendingNewIntent: Intent? = null
  private var pendingCommissioningNavigation: PendingCommissioningNavigation? = null
  private var activeCommissioningSessionId: Long = 0L

  override fun onCreate(savedInstanceState: Bundle?) {
    super.onCreate(savedInstanceState)
    setContentView(R.layout.top_activity)

    if (savedInstanceState == null) {
      if (!handleAutomatedCommissioningIntent(intent)) {
        val fragment =
          if (intent?.getBooleanExtra("open_scan", false) == true) {
            BarcodeFragment.newInstance()
          } else {
            SelectActionFragment.newInstance()
          }
        supportFragmentManager
          .beginTransaction()
          .replace(R.id.nav_host_fragment, fragment, fragment.javaClass.simpleName)
          .commit()
      }
    } else {
      networkType =
        ProvisionNetworkType.fromName(savedInstanceState.getString(ARG_PROVISION_NETWORK_TYPE))
      @Suppress("DEPRECATION")
      deviceInfo = savedInstanceState.getParcelable(ARG_DEVICE_INFO)
      isAutomatedCommissioningIntent =
        savedInstanceState.getBoolean(ARG_IS_AUTOMATED_COMMISSIONING_INTENT, false)
      @Suppress("DEPRECATION")
      pendingNewIntent = savedInstanceState.getParcelable(ARG_PENDING_NEW_INTENT)
      activeCommissioningSessionId =
        savedInstanceState.getLong(ARG_ACTIVE_COMMISSIONING_SESSION_ID, 0L)
    }

    if (intent?.action == NfcAdapter.ACTION_NDEF_DISCOVERED) onNfcIntent(intent)

    if (Intent.ACTION_VIEW == intent?.action) {
      onReturnIntent(intent)
    }
  }

  override fun onNewIntent(intent: Intent) {
    super.onNewIntent(intent)
    if (!canCommitFragments()) {
      if (!isFinishing && !isDestroyed) {
        pendingNewIntent = intent
        if (!isAutomatedCommissioningAction(intent.action)) {
          pendingCommissioningNavigation = null
        }
      }
      return
    }
    processNewIntent(intent)
  }

  override fun onResumeFragments() {
    super.onResumeFragments()
    drainPendingTransitions()
  }

  private fun drainPendingTransitions() {
    if (!canCommitFragments()) return
    pendingNewIntent?.let { queuedIntent ->
      pendingNewIntent = null
      processNewIntent(queuedIntent)
    }
    val pendingNavigation = pendingCommissioningNavigation ?: return
    if (!canCommitFragments()) return
    pendingCommissioningNavigation = null
    when (pendingNavigation) {
      is PendingCommissioningNavigation.PostCommissioningDialog ->
        presentPostCommissioningDialog(
          pendingNavigation.code,
          pendingNavigation.nodeId,
          CenterConnectionManager.registry(this),
        )
      PendingCommissioningNavigation.DeviceCenter -> openDeviceCenterIfActive()
      PendingCommissioningNavigation.SelectAction -> {
        clearBackStackIfSafe()
        showFragment(SelectActionFragment.newInstance(), false)
      }
    }
  }

  private fun processNewIntent(intent: Intent) {
    if (isAutomatedCommissioningAction(intent.action)) {
      // Validate before touching activity state so a rejected intent cannot disturb an
      // in-progress interactive session.
      if (handleAutomatedCommissioningIntent(intent)) {
        pendingCommissioningNavigation = null
        setIntent(intent)
      }
      return
    }
    if (intent.getBooleanExtra("open_scan", false)) {
      pendingCommissioningNavigation = null
      setIntent(intent)
      isAutomatedCommissioningIntent = false
      networkType = null
      teardownActiveProvisioningSession()
      clearBackStackIfSafe()
      showFragment(BarcodeFragment.newInstance(), false)
    } else if (intent.action == NfcAdapter.ACTION_NDEF_DISCOVERED) {
      onNfcIntent(intent)
    } else if (intent.action == Intent.ACTION_VIEW) {
      onReturnIntent(intent)
    } else {
      pendingCommissioningNavigation = null
      setIntent(intent)
      isAutomatedCommissioningIntent = false
      networkType = null
      teardownActiveProvisioningSession()
      clearBackStackIfSafe()
      showFragment(SelectActionFragment.newInstance(), false)
    }
  }

  private fun isAutomatedCommissioningAction(action: String?): Boolean =
    action == ACTION_COMMISSION_BLE_WIFI || action == ACTION_COMMISSION_BLE_THREAD

  private fun isDebuggableBuild(): Boolean =
    (applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE) != 0

  private fun getSkipPostCommissioningDialogSetting(): Int {
    if (!isDebuggableBuild()) return 0
    return try {
      Settings.Global.getInt(contentResolver, SETTING_SKIP_POST_COMMISSIONING_DIALOG, 0)
    } catch (e: SecurityException) {
      Log.w(TAG, "Unable to read global setting $SETTING_SKIP_POST_COMMISSIONING_DIALOG", e)
      0
    }
  }

  private fun teardownActiveProvisioningSession() {
    // Invalidate any already-queued runOnUiThread completion runnables for the prior session.
    activeCommissioningSessionId += 1
    if (!canCommitFragments()) return
    if (supportFragmentManager.backStackEntryCount > 0) {
      supportFragmentManager.popBackStackImmediate(null, FragmentManager.POP_BACK_STACK_INCLUSIVE)
    } else {
      supportFragmentManager.executePendingTransactions()
    }
    val currentFragment = supportFragmentManager.findFragmentById(R.id.nav_host_fragment)
    if (currentFragment is DeviceProvisioningFragment) {
      currentFragment.teardownCommissioningSession()
      supportFragmentManager.beginTransaction().remove(currentFragment).commitNow()
    }
  }

  /**
   * Starts commissioning for a validated automated commissioning intent.
   *
   * Returns false without changing activity state when [candidate] is not an automated
   * commissioning intent, the build is not debuggable, validation fails, or fragment commits are
   * currently unsafe.
   */
  private fun handleAutomatedCommissioningIntent(candidate: Intent?): Boolean {
    if (candidate == null || !isAutomatedCommissioningAction(candidate.action)) return false
    val action = candidate.action
    // CHIPToolActivity is exported, so only debuggable (test) builds accept credentials and
    // setup codes from other apps.
    if (!isDebuggableBuild()) {
      rejectCommissioningIntent(
        "Ignoring $action: automated commissioning requires a debuggable build",
        "Automated commissioning is only available in debuggable builds",
      )
      return false
    }
    val request =
      if (action == ACTION_COMMISSION_BLE_WIFI) {
        buildBleWifiCommissioningRequest(candidate)
      } else {
        buildBleThreadCommissioningRequest(candidate)
      }
    if (request == null) return false
    if (!canCommitFragments()) {
      if (!isFinishing && !isDestroyed) {
        pendingNewIntent = candidate
      }
      return false
    }
    teardownActiveProvisioningSession()
    networkType = null
    isAutomatedCommissioningIntent = true
    deviceInfo = request.first
    pendingCommissioningNavigation = null
    clearBackStackIfSafe()
    startProvisioningFragment(request.first, request.second, showOnBack = false)
    return true
  }

  private fun startProvisioningFragment(
    targetDeviceInfo: CHIPDeviceInfo,
    networkCredentials: NetworkCredentialsParcelable?,
    showOnBack: Boolean = true,
  ) {
    if (!canCommitFragments()) return
    pendingCommissioningNavigation = null
    activeCommissioningSessionId += 1L
    showFragment(
      DeviceProvisioningFragment.newInstance(
        targetDeviceInfo,
        networkCredentials,
        activeCommissioningSessionId,
      ),
      showOnBack,
    )
  }

  private fun canCommitFragments(): Boolean =
    !isFinishing && !isDestroyed && !supportFragmentManager.isStateSaved

  private fun clearBackStackIfSafe() {
    if (canCommitFragments()) {
      supportFragmentManager.popBackStack(null, FragmentManager.POP_BACK_STACK_INCLUSIVE)
    }
  }

  private fun popBackStackOnceIfSafe() {
    if (canCommitFragments()) {
      supportFragmentManager.popBackStack()
    }
  }

  private fun hasValidCommissioningParams(discriminator: Int, setupPinCode: Long): Boolean =
    discriminator in 0..MAX_DISCRIMINATOR && setupPinCode in MIN_SETUP_PIN_CODE..MAX_SETUP_PIN_CODE

  private fun rejectCommissioningIntent(logMessage: String, toastMessage: String) {
    Log.e(TAG, logMessage)
    Toast.makeText(this, toastMessage, Toast.LENGTH_SHORT).show()
  }

  private fun buildBleWifiCommissioningRequest(
    intent: Intent
  ): Pair<CHIPDeviceInfo, NetworkCredentialsParcelable>? {
    val ssid = intent.getStringExtra(EXTRA_WIFI_SSID)
    if (ssid.isNullOrEmpty() || ssid.toByteArray(Charsets.UTF_8).size !in 1..MAX_WIFI_SSID_BYTES) {
      rejectCommissioningIntent(
        "Invalid or missing Wi-Fi SSID in commissioning intent",
        "Valid Wi-Fi SSID (1..32 UTF-8 bytes) required",
      )
      return null
    }
    val psk = intent.getStringExtra(EXTRA_WIFI_PASSWORD) ?: ""
    if (psk.toByteArray(Charsets.UTF_8).size !in 0..MAX_WIFI_PSK_BYTES) {
      rejectCommissioningIntent(
        "Invalid Wi-Fi password length in commissioning intent",
        "Wi-Fi password must be 0..64 UTF-8 bytes",
      )
      return null
    }
    val discriminator = intent.getIntExtra(EXTRA_DISCRIMINATOR, DEFAULT_DISCRIMINATOR)
    val setupPinCode = intent.getLongExtra(EXTRA_SETUP_PIN_CODE, DEFAULT_SETUP_PIN_CODE)
    if (!hasValidCommissioningParams(discriminator, setupPinCode)) {
      rejectCommissioningIntent(
        "Out-of-range discriminator=$discriminator or setupPinCode",
        "Invalid commissioning discriminator or setup PIN code",
      )
      return null
    }

    val devInfo = CHIPDeviceInfo(discriminator = discriminator, setupPinCode = setupPinCode)
    val networkCreds =
      NetworkCredentialsParcelable.forWiFi(NetworkCredentialsParcelable.WiFiCredentials(ssid, psk))
    return devInfo to networkCreds
  }

  private fun decodeHexBytes(hex: String, expectedByteLength: Int? = null): ByteArray? {
    val normalized = hex.filterNot { it == ':' || it == ' ' }
    if (normalized.isEmpty() || normalized.length % 2 != 0) {
      return null
    }
    if (expectedByteLength != null && normalized.length != expectedByteLength * 2) {
      return null
    }
    return try {
      ByteArray(normalized.length / 2) { idx ->
        normalized.substring(idx * 2, idx * 2 + 2).toUByte(16).toByte()
      }
    } catch (_: NumberFormatException) {
      null
    }
  }

  private fun resolveThreadDatasetBytes(intent: Intent): ByteArray? {
    if (intent.hasExtra(EXTRA_THREAD_OPERATIONAL_DATASET)) {
      val rawDatasetHex = intent.getStringExtra(EXTRA_THREAD_OPERATIONAL_DATASET) ?: return null
      val decoded = decodeHexBytes(rawDatasetHex) ?: return null
      return decoded.takeIf { it.size in 1..MAX_THREAD_DATASET_BYTES }
    }
    val channel = intent.getIntExtra(EXTRA_THREAD_CHANNEL, DEFAULT_THREAD_CHANNEL)
    val panId = intent.getIntExtra(EXTRA_THREAD_PAN_ID, DEFAULT_THREAD_PAN_ID)
    if (channel !in MIN_THREAD_CHANNEL..MAX_THREAD_CHANNEL || panId !in 0..MAX_THREAD_PAN_ID) {
      return null
    }
    val xpanIdStr = intent.getStringExtra(EXTRA_THREAD_XPAN_ID) ?: "11:11:11:11:22:22:22:22"
    val masterKeyStr =
      intent.getStringExtra(EXTRA_THREAD_MASTER_KEY)
        ?: "00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF"
    val xpanIdBytes = decodeHexBytes(xpanIdStr, expectedByteLength = 8) ?: return null
    val masterKeyBytes = decodeHexBytes(masterKeyStr, expectedByteLength = 16) ?: return null
    var dataset =
      byteArrayOf(
        0.toByte(),
        3.toByte(),
        0.toByte(),
        (channel.shr(8) and 0xFF).toByte(),
        (channel and 0xFF).toByte(),
      )
    dataset +=
      byteArrayOf(
        1.toByte(),
        2.toByte(),
        (panId.shr(8) and 0xFF).toByte(),
        (panId and 0xFF).toByte(),
      )
    dataset += byteArrayOf(2.toByte(), 8.toByte()) + xpanIdBytes
    dataset += byteArrayOf(5.toByte(), 16.toByte()) + masterKeyBytes
    return dataset.takeIf { it.size in 1..MAX_THREAD_DATASET_BYTES }
  }

  private fun buildBleThreadCommissioningRequest(
    intent: Intent
  ): Pair<CHIPDeviceInfo, NetworkCredentialsParcelable>? {
    val discriminator = intent.getIntExtra(EXTRA_DISCRIMINATOR, DEFAULT_DISCRIMINATOR)
    val setupPinCode = intent.getLongExtra(EXTRA_SETUP_PIN_CODE, DEFAULT_SETUP_PIN_CODE)
    if (!hasValidCommissioningParams(discriminator, setupPinCode)) {
      rejectCommissioningIntent(
        "Out-of-range discriminator=$discriminator or setupPinCode",
        "Invalid commissioning discriminator or setup PIN code",
      )
      return null
    }
    // LIT ICD registration (ICD Management RegisterClient during commissioning).
    // Defaults to false like CHIPDeviceInfo; tests pass true explicitly when testing LIT ICDs.
    val isLIT = intent.getBooleanExtra(EXTRA_IS_LIT, false)

    val datasetBytes = resolveThreadDatasetBytes(intent)
    if (datasetBytes == null) {
      rejectCommissioningIntent(
        "Invalid Thread operational dataset parameters in commissioning intent",
        "Invalid Thread operational dataset",
      )
      return null
    }

    val devInfo =
      CHIPDeviceInfo(discriminator = discriminator, setupPinCode = setupPinCode, isLIT = isLIT)
    val networkCreds =
      NetworkCredentialsParcelable.forThread(
        NetworkCredentialsParcelable.ThreadCredentials(datasetBytes)
      )
    return devInfo to networkCreds
  }

  override fun onSaveInstanceState(outState: Bundle) {
    outState.putString(ARG_PROVISION_NETWORK_TYPE, networkType?.name)
    outState.putParcelable(ARG_DEVICE_INFO, deviceInfo)
    outState.putBoolean(ARG_IS_AUTOMATED_COMMISSIONING_INTENT, isAutomatedCommissioningIntent)
    outState.putParcelable(ARG_PENDING_NEW_INTENT, pendingNewIntent)
    outState.putLong(ARG_ACTIVE_COMMISSIONING_SESSION_ID, activeCommissioningSessionId)

    super.onSaveInstanceState(outState)
  }

  override fun onCHIPDeviceInfoReceived(deviceInfo: CHIPDeviceInfo) {
    this.deviceInfo = deviceInfo
    popBackStackOnceIfSafe()
    val targetNetworkType = networkType
    if (targetNetworkType == null) {
      showFragment(CHIPDeviceDetailsFragment.newInstance(deviceInfo))
    } else if (deviceInfo.ipAddress != null) {
      startProvisioningFragment(deviceInfo, null)
    } else {
      showFragment(EnterNetworkFragment.newInstance(targetNetworkType))
    }
  }

  private fun showCompletionToastIfActive(code: Long) {
    if (!isFinishing && !isDestroyed) {
      Toast.makeText(this, getString(R.string.commissioning_completed, code), Toast.LENGTH_SHORT)
        .show()
    }
  }

  private fun openDeviceCenterIfActive() {
    if (!canCommitFragments()) {
      if (!isFinishing && !isDestroyed) {
        pendingCommissioningNavigation = PendingCommissioningNavigation.DeviceCenter
      }
      return
    }
    supportFragmentManager.popBackStack(null, FragmentManager.POP_BACK_STACK_INCLUSIVE)
    showFragment(DeviceCenterFragment.newInstance())
  }

  private fun presentPostCommissioningDialog(
    code: Long,
    nodeId: Long,
    registry: CommissionedNodeRegistry,
  ) {
    if (!canCommitFragments()) {
      if (!isFinishing && !isDestroyed) {
        pendingCommissioningNavigation =
          PendingCommissioningNavigation.PostCommissioningDialog(code, nodeId)
      }
      return
    }
    showCompletionToastIfActive(code)
    PostCommissioningDialogHelper.showPostCommissioningDialog(
      activity = this,
      nodeId = nodeId,
      registry = registry,
      deviceInfo = deviceInfo,
      onComplete = { openDeviceCenterIfActive() },
    )
  }

  override fun onCommissioningComplete(code: Long, nodeId: Long, sessionId: Long) {
    runOnUiThread {
      if (sessionId != activeCommissioningSessionId) {
        Log.d(
          TAG,
          "Ignoring stale onCommissioningComplete for sessionId=$sessionId (active=$activeCommissioningSessionId)",
        )
        return@runOnUiThread
      }
      // Consume this session ID immediately so duplicate completion callbacks cannot fire twice.
      activeCommissioningSessionId += 1
      ChipClient.getDeviceController(this).close()
      val wasAutomatedIntent = isAutomatedCommissioningIntent
      isAutomatedCommissioningIntent = false

      if (code == 0L && nodeId > 0L) {
        DeviceIdUtil.setCommissionedNodeId(this, nodeId)
        val registry = CenterConnectionManager.registry(this)
        PostCommissioningDialogHelper.autoRegisterNode(registry, nodeId, deviceInfo, this)
        // UI automation that drives interactive commissioning can opt out of the dialog via intent
        // extra or, in debuggable builds only, the global setting.
        val intentShowDialogExtra =
          intent
            ?.takeIf { it.hasExtra(EXTRA_SHOW_POST_COMMISSIONING_DIALOG) }
            ?.getBooleanExtra(EXTRA_SHOW_POST_COMMISSIONING_DIALOG, true)
        val shouldShowDialog =
          shouldShowPostCommissioningDialog(
            wasAutomatedIntent = wasAutomatedIntent,
            intentShowDialogExtra = intentShowDialogExtra,
            isDebuggable = isDebuggableBuild(),
            skipDialogSettingValue = getSkipPostCommissioningDialogSetting(),
          )
        if (shouldShowDialog) {
          presentPostCommissioningDialog(code, nodeId, registry)
          return@runOnUiThread
        }
      }

      showCompletionToastIfActive(code)
      if (canCommitFragments()) {
        clearBackStackIfSafe()
        showFragment(SelectActionFragment.newInstance(), false)
      } else if (!isFinishing && !isDestroyed) {
        pendingCommissioningNavigation = PendingCommissioningNavigation.SelectAction
      }
    }
  }

  override fun onShowDeviceAddressInput() {
    popBackStackOnceIfSafe()
    showFragment(AddressCommissioningFragment.newInstance())
  }

  override fun onNetworkCredentialsEntered(networkCredentials: NetworkCredentialsParcelable) {
    val targetDeviceInfo = deviceInfo
    if (targetDeviceInfo == null) {
      Log.e(TAG, "onNetworkCredentialsEntered called with null deviceInfo; returning to scanner")
      Toast.makeText(this, "Device info lost; please scan the device again.", Toast.LENGTH_SHORT)
        .show()
      popBackStackOnceIfSafe()
      showFragment(BarcodeFragment.newInstance())
      return
    }
    startProvisioningFragment(targetDeviceInfo, networkCredentials)
  }

  override fun handleReadFromLedgerClicked(deviceInfo: CHIPDeviceInfo) {
    showFragment(CHIPLedgerDetailsFragment.newInstance(deviceInfo))
  }

  override fun handleCustomFlowRedirectClicked(redirectUrl: String) {
    val redirectIntent = Intent(Intent.ACTION_VIEW, Uri.parse(redirectUrl))
    startActivity(redirectIntent)
  }

  override fun setNetworkType(type: ProvisionNetworkType?) {
    networkType = type
  }

  private fun showFragment(fragment: Fragment, showOnBack: Boolean = true) {
    if (!canCommitFragments()) return
    val fragmentTransaction =
      supportFragmentManager
        .beginTransaction()
        .replace(R.id.nav_host_fragment, fragment, fragment.javaClass.simpleName)

    if (showOnBack) {
      fragmentTransaction.addToBackStack(null)
    }

    fragmentTransaction.commit()
  }

  private fun onNfcIntent(intent: Intent?) {
    // Require 1 NDEF message containing 1 NDEF record
    val messages = intent?.getParcelableArrayExtra(NfcAdapter.EXTRA_NDEF_MESSAGES)
    if (messages?.size != 1) return

    val records = (messages[0] as NdefMessage).records
    if (records.size != 1) return

    // Require NDEF URI record starting with "mt:"
    val uri = records[0].toUri()
    if (!uri?.scheme.equals("mt", true)) return

    lateinit var setupPayload: OnboardingPayload
    try {
      setupPayload = OnboardingPayloadParser().parseQrCode(uri.toString().uppercase())
    } catch (ex: UnrecognizedQrCodeException) {
      Log.e(TAG, "Unrecognized QR Code", ex)
      Toast.makeText(this, "Unrecognized QR Code", Toast.LENGTH_SHORT).show()
      return
    }

    val deviceInfo = CHIPDeviceInfo.fromSetupPayload(setupPayload)

    val buttons =
      arrayOf(
        getString(R.string.nfc_tag_action_show),
        getString(R.string.nfc_tag_action_wifi),
        getString(R.string.nfc_tag_action_thread),
      )

    AlertDialog.Builder(this)
      .setTitle(R.string.nfc_tag_action_title)
      .setItems(buttons) { _, which ->
        this.networkType =
          when (which) {
            1 -> ProvisionNetworkType.WIFI
            2 -> ProvisionNetworkType.THREAD
            else -> null
          }
        onCHIPDeviceInfoReceived(deviceInfo)
      }
      .create()
      .show()
  }

  private fun onReturnIntent(intent: Intent) {
    val appLinkData = intent.data
    // Require URI schema "mt:"
    if (!appLinkData?.scheme.equals("mt", true)) {
      Log.d(TAG, "Unrecognized URI schema : ${appLinkData?.scheme}")
      return
    }
    // Require URI host "modelinfo"
    if (!appLinkData?.host.equals("modelinfo", true)) {
      Log.d(TAG, "Unrecognized URI host : ${appLinkData?.host}")
      return
    }

    // parse payload
    try {
      val payloadBase64String = appLinkData?.getQueryParameter("payload")
      if (payloadBase64String.isNullOrEmpty()) {
        Log.d(TAG, "Unrecognized payload")
        return
      }

      val decodeBytes = Base64.decode(payloadBase64String, Base64.DEFAULT)
      val payloadString = String(decodeBytes)
      val payload = JSONObject(payloadString)

      // parse payload from JSON
      val setupPayload = OnboardingPayload()
      // set defaults
      setupPayload.discoveryCapabilities = mutableSetOf()
      setupPayload.optionalQRCodeInfo = HashMap()

      // read from payload
      setupPayload.version = payload.getInt("version")
      setupPayload.vendorId = payload.getInt("vendorId")
      setupPayload.productId = payload.getInt("productId")
      setupPayload.commissioningFlow = payload.getInt("commissioningFlow")
      setupPayload.discriminator = payload.getInt("discriminator")
      setupPayload.setupPinCode = payload.getLong("setupPinCode")

      val deviceInfo = CHIPDeviceInfo.fromSetupPayload(setupPayload)
      val buttons = arrayOf(getString(R.string.nfc_tag_action_show))

      AlertDialog.Builder(this)
        .setTitle(R.string.provision_custom_flow_alert_title)
        .setItems(buttons) { _, _ -> onCHIPDeviceInfoReceived(deviceInfo) }
        .create()
        .show()
    } catch (ex: UnrecognizedQrCodeException) {
      Log.e(TAG, "Unrecognized Payload", ex)
      Toast.makeText(this, "Unrecognized Setup Payload", Toast.LENGTH_SHORT).show()
      return
    }
  }

  override fun onResume() {
    super.onResume()
    ChipClient.startDnssd(this)
  }

  override fun onPause() {
    ChipClient.stopDnssd(this)
    super.onPause()
  }

  companion object {
    private const val TAG = "CHIPToolActivity"
    private const val ADDRESS_COMMISSIONING_FRAGMENT_TAG = "address_commissioning_fragment"
    private const val ARG_PROVISION_NETWORK_TYPE = "provision_network_type"
    private const val ARG_DEVICE_INFO = "device_info"
    private const val ARG_IS_AUTOMATED_COMMISSIONING_INTENT = "is_automated_commissioning_intent"
    private const val ARG_PENDING_NEW_INTENT = "pending_new_intent"
    private const val ARG_ACTIVE_COMMISSIONING_SESSION_ID = "active_commissioning_session_id"
    private const val EXTRA_SHOW_POST_COMMISSIONING_DIALOG = "show_post_commissioning_dialog"
    internal const val SETTING_SKIP_POST_COMMISSIONING_DIALOG =
      "chiptool_skip_post_commissioning_dialog"

    internal fun shouldShowPostCommissioningDialog(
      wasAutomatedIntent: Boolean,
      intentShowDialogExtra: Boolean?,
      isDebuggable: Boolean,
      skipDialogSettingValue: Int,
    ): Boolean {
      if (wasAutomatedIntent) return false
      if (intentShowDialogExtra != null) return intentShowDialogExtra
      return !(isDebuggable && skipDialogSettingValue != 0)
    }

    private const val DEFAULT_DISCRIMINATOR = 3840
    private const val MAX_DISCRIMINATOR = 0xFFF
    private const val DEFAULT_SETUP_PIN_CODE = 20202021L
    private const val MIN_SETUP_PIN_CODE = 1L
    private const val MAX_SETUP_PIN_CODE = 99_999_998L
    private const val MAX_WIFI_SSID_BYTES = 32
    private const val MAX_WIFI_PSK_BYTES = 64
    private const val MAX_THREAD_DATASET_BYTES = 254
    private const val DEFAULT_THREAD_CHANNEL = 15
    private const val MIN_THREAD_CHANNEL = 11
    private const val MAX_THREAD_CHANNEL = 26
    private const val DEFAULT_THREAD_PAN_ID = 0x1234
    private const val MAX_THREAD_PAN_ID = 0xFFFE

    const val ACTION_COMMISSION_BLE_WIFI = "com.google.chip.chiptool.action.COMMISSION_BLE_WIFI"
    const val EXTRA_DISCRIMINATOR = "discriminator"
    const val EXTRA_SETUP_PIN_CODE = "setupPinCode"
    const val EXTRA_WIFI_SSID = "wifiSsid"
    const val EXTRA_WIFI_PASSWORD = "wifiPassword"
    const val ACTION_COMMISSION_BLE_THREAD = "com.google.chip.chiptool.action.COMMISSION_BLE_THREAD"
    const val EXTRA_THREAD_OPERATIONAL_DATASET = "threadOperationalDataset"
    const val EXTRA_THREAD_CHANNEL = "threadChannel"
    const val EXTRA_THREAD_PAN_ID = "threadPanId"
    const val EXTRA_THREAD_XPAN_ID = "threadXpanId"
    const val EXTRA_THREAD_MASTER_KEY = "threadMasterKey"
    const val EXTRA_IS_LIT = "isLIT"
  }
}
