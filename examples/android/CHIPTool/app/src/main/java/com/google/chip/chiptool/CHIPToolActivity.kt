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
import android.os.BadParcelableException
import android.os.Bundle
import android.os.Parcelable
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
import matter.onboardingpayload.OnboardingPayloadException
import matter.onboardingpayload.OnboardingPayloadParser
import matter.onboardingpayload.UnrecognizedQrCodeException
import org.json.JSONException
import org.json.JSONObject

class CHIPToolActivity :
  AppCompatActivity(),
  BarcodeFragment.Callback,
  SelectActionFragment.Callback,
  DeviceProvisioningFragment.Callback,
  EnterNetworkFragment.Callback,
  CHIPDeviceDetailsFragment.Callback,
  CHIPLedgerDetailsFragment.Callback {

  internal sealed interface PendingCommissioningNavigation {
    data class PostCommissioningDialog(val code: Long, val nodeId: Long) :
      PendingCommissioningNavigation

    data object DeviceCenter : PendingCommissioningNavigation

    data object SelectAction : PendingCommissioningNavigation
  }

  internal enum class NewIntentRoute {
    AUTOMATED_COMMISSIONING,
    OPEN_SCAN,
    RESET_TO_HOME,
    NFC,
    RETURN_VIEW,
    IGNORE,
  }

  private var networkType: ProvisionNetworkType? = null
  private var deviceInfo: CHIPDeviceInfo? = null
  private var isAutomatedCommissioningIntent: Boolean = false
  private var pendingSessionShowDialogExtra: Boolean? = null
  private var activeSessionShowDialogExtra: Boolean? = null
  private var pendingNewIntent: Intent? = null
  private var pendingCommissioningNavigation: PendingCommissioningNavigation? = null
  private var activeCommissioningSessionId: Long = 0L
  private var postCommissioningDialog: AlertDialog? = null
  private var activePostCommissioningDialogNav:
    PendingCommissioningNavigation.PostCommissioningDialog? =
    null

  override fun onCreate(savedInstanceState: Bundle?) {
    super.onCreate(savedInstanceState)
    setContentView(R.layout.top_activity)

    if (savedInstanceState == null) {
      // Relaunching from Recents redelivers the task's original intent; never replay an automated
      // commissioning request (and its credentials) that way.
      val launchedFromHistory =
        ((intent?.flags ?: 0) and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0
      val openScanExtra = safeGetBooleanExtra(intent, EXTRA_OPEN_SCAN, false)
      if (
        !launchedFromHistory && shouldCaptureInitialShowDialogExtra(intent?.action, openScanExtra)
      ) {
        pendingSessionShowDialogExtra = readShowDialogExtra(intent)
      }
      if (launchedFromHistory || !handleAutomatedCommissioningIntent(intent)) {
        val fragment =
          if (openScanExtra) {
            BarcodeFragment.newInstance()
          } else {
            SelectActionFragment.newInstance()
          }
        supportFragmentManager
          .beginTransaction()
          .replace(R.id.nav_host_fragment, fragment, fragment.javaClass.simpleName)
          .commit()
      }

      if (intent?.action == NfcAdapter.ACTION_NDEF_DISCOVERED) {
        onNfcIntent(intent)
      } else if (Intent.ACTION_VIEW == intent?.action) {
        onReturnIntent(intent)
      }
    } else {
      networkType =
        ProvisionNetworkType.fromName(savedInstanceState.getString(ARG_PROVISION_NETWORK_TYPE))
      @Suppress("DEPRECATION")
      deviceInfo = savedInstanceState.getParcelable(ARG_DEVICE_INFO)
      isAutomatedCommissioningIntent =
        savedInstanceState.getBoolean(ARG_IS_AUTOMATED_COMMISSIONING_INTENT, false)
      pendingSessionShowDialogExtra =
        decodeNullableBoolean(savedInstanceState.getInt(ARG_PENDING_SESSION_SHOW_DIALOG_EXTRA, -1))
      activeSessionShowDialogExtra =
        decodeNullableBoolean(savedInstanceState.getInt(ARG_ACTIVE_SESSION_SHOW_DIALOG_EXTRA, -1))
      @Suppress("DEPRECATION")
      pendingNewIntent =
        persistablePendingIntent(savedInstanceState.getParcelable(ARG_PENDING_NEW_INTENT))
      activeCommissioningSessionId =
        savedInstanceState.getLong(ARG_ACTIVE_COMMISSIONING_SESSION_ID, 0L)
      pendingCommissioningNavigation = restorePendingNavigation(savedInstanceState)
    }
  }

  override fun onNewIntent(intent: Intent) {
    super.onNewIntent(intent)
    if (!canCommitFragments()) {
      if (!isFinishing && !isDestroyed && resolveIntentRoute(intent) != NewIntentRoute.IGNORE) {
        pendingNewIntent = intent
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

  private fun resolveIntentRoute(intent: Intent): NewIntentRoute =
    classifyNewIntent(
      action = intent.action,
      openScanExtra = safeGetBooleanExtra(intent, EXTRA_OPEN_SCAN, false),
      isDebuggable = isDebuggableBuild(),
    )

  private fun processNewIntent(intent: Intent) {
    when (resolveIntentRoute(intent)) {
      NewIntentRoute.AUTOMATED_COMMISSIONING -> {
        // Validate before touching activity state so a rejected intent cannot disturb an
        // in-progress interactive session.
        if (handleAutomatedCommissioningIntent(intent)) {
          dismissPostCommissioningDialog()
          pendingCommissioningNavigation = null
          setIntent(intent)
        }
      }
      NewIntentRoute.OPEN_SCAN -> {
        dismissPostCommissioningDialog()
        pendingCommissioningNavigation = null
        setIntent(intent)
        isAutomatedCommissioningIntent = false
        pendingSessionShowDialogExtra = readShowDialogExtra(intent)
        networkType = null
        teardownActiveProvisioningSession()
        clearBackStackIfSafe()
        showFragment(BarcodeFragment.newInstance(), false)
      }
      NewIntentRoute.RESET_TO_HOME -> {
        dismissPostCommissioningDialog()
        pendingCommissioningNavigation = null
        setIntent(intent)
        isAutomatedCommissioningIntent = false
        pendingSessionShowDialogExtra = readShowDialogExtra(intent)
        networkType = null
        teardownActiveProvisioningSession()
        clearBackStackIfSafe()
        showFragment(SelectActionFragment.newInstance(), false)
      }
      NewIntentRoute.NFC -> onNfcIntent(intent)
      NewIntentRoute.RETURN_VIEW -> onReturnIntent(intent)
      NewIntentRoute.IGNORE -> {
        Log.d(TAG, "Ignoring unhandled new intent action=${intent.action}")
      }
    }
  }

  private fun isAutomatedCommissioningAction(action: String?): Boolean =
    action == ACTION_COMMISSION_BLE_WIFI || action == ACTION_COMMISSION_BLE_THREAD

  private fun isDebuggableBuild(): Boolean =
    (applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE) != 0

  private fun readShowDialogExtra(candidate: Intent?): Boolean? {
    if (!isDebuggableBuild() || candidate == null) return null
    if (!safeHasExtra(candidate, EXTRA_SHOW_POST_COMMISSIONING_DIALOG)) return null
    return safeGetBooleanExtra(candidate, EXTRA_SHOW_POST_COMMISSIONING_DIALOG, true)
  }

  private fun dismissPostCommissioningDialog() {
    postCommissioningDialog?.dismiss()
    postCommissioningDialog = null
    activePostCommissioningDialogNav = null
  }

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
    dismissPostCommissioningDialog()
    // Invalidate any already-queued runOnUiThread completion runnables for the prior session.
    activeCommissioningSessionId += 1
    activeSessionShowDialogExtra = null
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
    deviceInfo = request.first
    pendingCommissioningNavigation = null
    clearBackStackIfSafe()
    startProvisioningFragment(request.first, request.second, showOnBack = false, automated = true)
    return true
  }

  private fun startProvisioningFragment(
    targetDeviceInfo: CHIPDeviceInfo,
    networkCredentials: NetworkCredentialsParcelable?,
    showOnBack: Boolean = true,
    automated: Boolean = false,
  ) {
    if (!canCommitFragments()) return
    val currentFragment = supportFragmentManager.findFragmentById(R.id.nav_host_fragment)
    if (currentFragment is DeviceProvisioningFragment) {
      currentFragment.teardownCommissioningSession()
    }
    // Every new session sets the flag, so an abandoned automated session cannot make a later
    // interactive session skip the post-commissioning dialog.
    isAutomatedCommissioningIntent = automated
    activeSessionShowDialogExtra = pendingSessionShowDialogExtra
    pendingSessionShowDialogExtra = null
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

  private fun ensureHomeFragmentIfEmpty() {
    if (!canCommitFragments()) return
    if (supportFragmentManager.findFragmentById(R.id.nav_host_fragment) == null) {
      showFragment(SelectActionFragment.newInstance(), false)
    }
  }

  private fun onValidatedExternalDeviceIntent(intent: Intent) {
    setIntent(intent)
    isAutomatedCommissioningIntent = false
    pendingSessionShowDialogExtra = null
    pendingCommissioningNavigation = null
    networkType = null
    teardownActiveProvisioningSession()
    ensureHomeFragmentIfEmpty()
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
    val ssid = safeGetStringExtra(intent, EXTRA_WIFI_SSID)
    if (ssid.isNullOrEmpty() || ssid.toByteArray(Charsets.UTF_8).size !in 1..MAX_WIFI_SSID_BYTES) {
      rejectCommissioningIntent(
        "Invalid or missing Wi-Fi SSID in commissioning intent",
        "Valid Wi-Fi SSID (1..32 UTF-8 bytes) required",
      )
      return null
    }
    val psk = safeGetStringExtra(intent, EXTRA_WIFI_PASSWORD) ?: ""
    if (!isValidWifiCredential(psk)) {
      rejectCommissioningIntent(
        "Invalid Wi-Fi password in commissioning intent",
        "Wi-Fi password must be empty (open), 5 bytes (WEP-64), 8..63 bytes, or 64 hex digits",
      )
      return null
    }
    val discriminator = safeGetIntExtra(intent, EXTRA_DISCRIMINATOR, DEFAULT_DISCRIMINATOR)
    val setupPinCode = safeGetLongExtra(intent, EXTRA_SETUP_PIN_CODE, DEFAULT_SETUP_PIN_CODE)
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
    if (safeHasExtra(intent, EXTRA_THREAD_OPERATIONAL_DATASET)) {
      val rawDatasetHex =
        safeGetStringExtra(intent, EXTRA_THREAD_OPERATIONAL_DATASET) ?: return null
      val decoded = decodeHexBytes(rawDatasetHex) ?: return null
      return decoded.takeIf { it.size in 1..MAX_THREAD_DATASET_BYTES }
    }
    val channel = safeGetIntExtra(intent, EXTRA_THREAD_CHANNEL, DEFAULT_THREAD_CHANNEL)
    val panId = safeGetIntExtra(intent, EXTRA_THREAD_PAN_ID, DEFAULT_THREAD_PAN_ID)
    if (channel !in MIN_THREAD_CHANNEL..MAX_THREAD_CHANNEL || panId !in 0..MAX_THREAD_PAN_ID) {
      return null
    }
    val xpanIdStr = safeGetStringExtra(intent, EXTRA_THREAD_XPAN_ID) ?: "11:11:11:11:22:22:22:22"
    val masterKeyStr =
      safeGetStringExtra(intent, EXTRA_THREAD_MASTER_KEY)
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
    val discriminator = safeGetIntExtra(intent, EXTRA_DISCRIMINATOR, DEFAULT_DISCRIMINATOR)
    val setupPinCode = safeGetLongExtra(intent, EXTRA_SETUP_PIN_CODE, DEFAULT_SETUP_PIN_CODE)
    if (!hasValidCommissioningParams(discriminator, setupPinCode)) {
      rejectCommissioningIntent(
        "Out-of-range discriminator=$discriminator or setupPinCode",
        "Invalid commissioning discriminator or setup PIN code",
      )
      return null
    }
    // LIT ICD registration (ICD Management RegisterClient during commissioning).
    // Defaults to false like CHIPDeviceInfo; tests pass true explicitly when testing LIT ICDs.
    val isLIT = safeGetBooleanExtra(intent, EXTRA_IS_LIT, false)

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
    outState.putInt(
      ARG_PENDING_SESSION_SHOW_DIALOG_EXTRA,
      encodeNullableBoolean(pendingSessionShowDialogExtra),
    )
    outState.putInt(
      ARG_ACTIVE_SESSION_SHOW_DIALOG_EXTRA,
      encodeNullableBoolean(activeSessionShowDialogExtra),
    )
    // Automated commissioning intents carry Wi-Fi passphrases / Thread network keys. Keep them out
    // of the persisted saved state so they are never replayed after process recreation.
    outState.putParcelable(ARG_PENDING_NEW_INTENT, persistablePendingIntent(pendingNewIntent))
    outState.putLong(ARG_ACTIVE_COMMISSIONING_SESSION_ID, activeCommissioningSessionId)
    savePendingNavigation(
      outState,
      pendingCommissioningNavigation ?: activePostCommissioningDialogNav,
    )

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
    dismissPostCommissioningDialog()
    // Replace the completed provisioning fragment before showing the dialog so Activity recreation
    // cannot restore a completed DeviceProvisioningFragment with a stale sessionId.
    clearBackStackIfSafe()
    showFragment(SelectActionFragment.newInstance(), false)
    showCompletionToastIfActive(code)
    // The dialog outlives fragment transactions; only navigate if no newer session (automated
    // intent, reset, NFC/VIEW payload) started while it was showing.
    val dialogSessionId = activeCommissioningSessionId
    activePostCommissioningDialogNav =
      PendingCommissioningNavigation.PostCommissioningDialog(code, nodeId)
    var shownDialog: AlertDialog? = null
    shownDialog =
      PostCommissioningDialogHelper.showPostCommissioningDialog(
        activity = this,
        nodeId = nodeId,
        registry = registry,
        deviceInfo = deviceInfo,
        onComplete = {
          if (
            postCommissioningDialog === shownDialog &&
              activeCommissioningSessionId == dialogSessionId
          ) {
            postCommissioningDialog = null
            activePostCommissioningDialogNav = null
            openDeviceCenterIfActive()
          } else {
            Log.d(TAG, "Skipping DeviceCenter navigation: a newer commissioning session started")
          }
        },
      )
    postCommissioningDialog = shownDialog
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
      (supportFragmentManager.findFragmentById(R.id.nav_host_fragment)
          as? DeviceProvisioningFragment)
        ?.teardownCommissioningSession()
      ChipClient.getDeviceController(this).close()
      val wasAutomatedIntent = isAutomatedCommissioningIntent
      isAutomatedCommissioningIntent = false
      val sessionShowDialogExtra = activeSessionShowDialogExtra
      activeSessionShowDialogExtra = null

      if (code == 0L && nodeId > 0L) {
        DeviceIdUtil.setCommissionedNodeId(this, nodeId)
        val registry = CenterConnectionManager.registry(this)
        PostCommissioningDialogHelper.autoRegisterNode(registry, nodeId, deviceInfo, this)
        // UI automation that drives interactive commissioning can opt out of the dialog via a
        // per-session intent extra or the global setting in debuggable builds only.
        val shouldShowDialog =
          shouldShowPostCommissioningDialog(
            wasAutomatedIntent = wasAutomatedIntent,
            intentShowDialogExtra = sessionShowDialogExtra,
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
    if (intent == null) return
    // Require 1 NDEF message containing 1 NDEF record
    val messages = safeGetParcelableArrayExtra(intent, NfcAdapter.EXTRA_NDEF_MESSAGES)
    if (messages?.size != 1) return

    val ndefMessage = messages[0] as? NdefMessage ?: return
    val records = ndefMessage.records
    if (records.size != 1) return

    // Require NDEF URI record starting with "mt:"
    val uri = records[0].toUri()
    if (!uri?.scheme.equals("mt", true)) return

    val setupPayload =
      try {
        OnboardingPayloadParser().parseQrCode(uri.toString().uppercase())
      } catch (ex: UnrecognizedQrCodeException) {
        Log.e(TAG, "Unrecognized QR Code", ex)
        Toast.makeText(this, "Unrecognized QR Code", Toast.LENGTH_SHORT).show()
        return
      } catch (ex: OnboardingPayloadException) {
        Log.e(TAG, "Invalid QR Code payload", ex)
        Toast.makeText(this, "Unrecognized QR Code", Toast.LENGTH_SHORT).show()
        return
      }

    val parsedDeviceInfo = CHIPDeviceInfo.fromSetupPayload(setupPayload)

    val buttons =
      arrayOf(
        getString(R.string.nfc_tag_action_show),
        getString(R.string.nfc_tag_action_wifi),
        getString(R.string.nfc_tag_action_thread),
      )

    // Tear down any in-flight session only once the user commits to the scanned device, so
    // dismissing the chooser leaves the current commissioning untouched.
    AlertDialog.Builder(this)
      .setTitle(R.string.nfc_tag_action_title)
      .setItems(buttons) { _, which ->
        onValidatedExternalDeviceIntent(intent)
        this.networkType =
          when (which) {
            1 -> ProvisionNetworkType.WIFI
            2 -> ProvisionNetworkType.THREAD
            else -> null
          }
        onCHIPDeviceInfoReceived(parsedDeviceInfo)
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
    val parsedDeviceInfo =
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

        CHIPDeviceInfo.fromSetupPayload(setupPayload)
      } catch (ex: UnrecognizedQrCodeException) {
        Log.e(TAG, "Unrecognized Payload", ex)
        Toast.makeText(this, "Unrecognized Setup Payload", Toast.LENGTH_SHORT).show()
        return
      } catch (ex: OnboardingPayloadException) {
        Log.e(TAG, "Invalid Payload", ex)
        Toast.makeText(this, "Unrecognized Setup Payload", Toast.LENGTH_SHORT).show()
        return
      } catch (ex: IllegalArgumentException) {
        Log.e(TAG, "Malformed Base64 Payload", ex)
        Toast.makeText(this, "Unrecognized Setup Payload", Toast.LENGTH_SHORT).show()
        return
      } catch (ex: JSONException) {
        Log.e(TAG, "Malformed JSON Payload", ex)
        Toast.makeText(this, "Unrecognized Setup Payload", Toast.LENGTH_SHORT).show()
        return
      }

    val buttons = arrayOf(getString(R.string.nfc_tag_action_show))

    AlertDialog.Builder(this)
      .setTitle(R.string.provision_custom_flow_alert_title)
      .setItems(buttons) { _, _ ->
        onValidatedExternalDeviceIntent(intent)
        onCHIPDeviceInfoReceived(parsedDeviceInfo)
      }
      .create()
      .show()
  }

  override fun onResume() {
    super.onResume()
    ChipClient.startDnssd(this)
  }

  override fun onPause() {
    ChipClient.stopDnssd(this)
    super.onPause()
  }

  override fun onDestroy() {
    postCommissioningDialog?.dismiss()
    postCommissioningDialog = null
    super.onDestroy()
  }

  companion object {
    private const val TAG = "CHIPToolActivity"
    private const val ADDRESS_COMMISSIONING_FRAGMENT_TAG = "address_commissioning_fragment"
    private const val ARG_PROVISION_NETWORK_TYPE = "provision_network_type"
    private const val ARG_DEVICE_INFO = "device_info"
    private const val ARG_IS_AUTOMATED_COMMISSIONING_INTENT = "is_automated_commissioning_intent"
    private const val ARG_PENDING_SESSION_SHOW_DIALOG_EXTRA = "pending_session_show_dialog_extra"
    private const val ARG_ACTIVE_SESSION_SHOW_DIALOG_EXTRA = "active_session_show_dialog_extra"
    private const val ARG_PENDING_NEW_INTENT = "pending_new_intent"
    private const val ARG_ACTIVE_COMMISSIONING_SESSION_ID = "active_commissioning_session_id"
    private const val ARG_PENDING_NAV_TYPE = "pending_commissioning_nav_type"
    private const val ARG_PENDING_NAV_CODE = "pending_commissioning_nav_code"
    private const val ARG_PENDING_NAV_NODE_ID = "pending_commissioning_nav_node_id"
    private const val NAV_TYPE_POST_COMMISSIONING_DIALOG = "post_commissioning_dialog"
    private const val NAV_TYPE_DEVICE_CENTER = "device_center"
    private const val NAV_TYPE_SELECT_ACTION = "select_action"
    private const val EXTRA_OPEN_SCAN = "open_scan"
    private const val EXTRA_SHOW_POST_COMMISSIONING_DIALOG = "show_post_commissioning_dialog"
    internal const val SETTING_SKIP_POST_COMMISSIONING_DIALOG =
      "chiptool_skip_post_commissioning_dialog"

    internal fun shouldCaptureInitialShowDialogExtra(
      action: String?,
      openScanExtra: Boolean = false,
    ): Boolean =
      if (action == ACTION_COMMISSION_BLE_WIFI || action == ACTION_COMMISSION_BLE_THREAD) {
        false
      } else {
        openScanExtra ||
          (action != NfcAdapter.ACTION_NDEF_DISCOVERED && action != Intent.ACTION_VIEW)
      }

    internal fun shouldShowPostCommissioningDialog(
      wasAutomatedIntent: Boolean,
      intentShowDialogExtra: Boolean?,
      isDebuggable: Boolean,
      skipDialogSettingValue: Int,
    ): Boolean {
      if (wasAutomatedIntent) return false
      if (isDebuggable && intentShowDialogExtra != null) return intentShowDialogExtra
      return !(isDebuggable && skipDialogSettingValue != 0)
    }

    internal fun classifyNewIntent(
      action: String?,
      openScanExtra: Boolean,
      isDebuggable: Boolean,
    ): NewIntentRoute =
      when {
        action == ACTION_COMMISSION_BLE_WIFI || action == ACTION_COMMISSION_BLE_THREAD ->
          if (isDebuggable) NewIntentRoute.AUTOMATED_COMMISSIONING else NewIntentRoute.IGNORE
        action == ACTION_RESET_TO_HOME ->
          if (isDebuggable) NewIntentRoute.RESET_TO_HOME else NewIntentRoute.IGNORE
        openScanExtra -> NewIntentRoute.OPEN_SCAN
        action == NfcAdapter.ACTION_NDEF_DISCOVERED -> NewIntentRoute.NFC
        action == Intent.ACTION_VIEW -> NewIntentRoute.RETURN_VIEW
        else -> NewIntentRoute.IGNORE
      }

    private fun encodeNullableBoolean(value: Boolean?): Int =
      when (value) {
        null -> -1
        false -> 0
        true -> 1
      }

    private fun decodeNullableBoolean(encoded: Int): Boolean? =
      when (encoded) {
        0 -> false
        1 -> true
        else -> null
      }

    /**
     * Returns true when [credential] has a length the device-side Network Commissioning cluster
     * accepts (spec 11.8.8.4, NetworkCommissioningCluster.cpp): empty for open networks, 5 bytes
     * for WEP-64, 8..63 bytes for a WPA passphrase, or exactly 64 hex digits for a raw WPA PSK.
     */
    internal fun isValidWifiCredential(credential: String): Boolean {
      val bytes = credential.toByteArray(Charsets.UTF_8)
      return when (bytes.size) {
        0,
        WEP64_CREDENTIAL_BYTES -> true
        in MIN_WPA_PASSPHRASE_BYTES..MAX_WPA_PASSPHRASE_BYTES -> true
        WPA_PSK_HEX_DIGITS -> credential.all { it in '0'..'9' || it in 'a'..'f' || it in 'A'..'F' }
        else -> false
      }
    }

    /**
     * Returns [intent] unless it is an automated commissioning intent. Those carry network
     * credentials and must not be persisted in saved state or replayed after recreation.
     */
    internal fun persistablePendingIntent(intent: Intent?): Intent? =
      intent?.takeUnless {
        it.action == ACTION_COMMISSION_BLE_WIFI || it.action == ACTION_COMMISSION_BLE_THREAD
      }

    internal fun encodePendingNavigation(
      navigation: PendingCommissioningNavigation?
    ): Triple<String?, Long, Long> =
      when (navigation) {
        is PendingCommissioningNavigation.PostCommissioningDialog ->
          Triple(NAV_TYPE_POST_COMMISSIONING_DIALOG, navigation.code, navigation.nodeId)
        PendingCommissioningNavigation.DeviceCenter -> Triple(NAV_TYPE_DEVICE_CENTER, 0L, 0L)
        PendingCommissioningNavigation.SelectAction -> Triple(NAV_TYPE_SELECT_ACTION, 0L, 0L)
        null -> Triple(null, 0L, 0L)
      }

    internal fun decodePendingNavigation(
      type: String?,
      code: Long,
      nodeId: Long,
    ): PendingCommissioningNavigation? =
      when (type) {
        NAV_TYPE_POST_COMMISSIONING_DIALOG ->
          PendingCommissioningNavigation.PostCommissioningDialog(code = code, nodeId = nodeId)
        NAV_TYPE_DEVICE_CENTER -> PendingCommissioningNavigation.DeviceCenter
        NAV_TYPE_SELECT_ACTION -> PendingCommissioningNavigation.SelectAction
        else -> null
      }

    internal fun savePendingNavigation(
      outState: Bundle,
      navigation: PendingCommissioningNavigation?,
    ) {
      val (type, code, nodeId) = encodePendingNavigation(navigation)
      outState.putString(ARG_PENDING_NAV_TYPE, type)
      outState.putLong(ARG_PENDING_NAV_CODE, code)
      outState.putLong(ARG_PENDING_NAV_NODE_ID, nodeId)
    }

    internal fun restorePendingNavigation(savedState: Bundle?): PendingCommissioningNavigation? {
      if (savedState == null) return null
      return decodePendingNavigation(
        type = savedState.getString(ARG_PENDING_NAV_TYPE),
        code = savedState.getLong(ARG_PENDING_NAV_CODE, 0L),
        nodeId = savedState.getLong(ARG_PENDING_NAV_NODE_ID, 0L),
      )
    }

    private inline fun <T> safeReadExtra(fallback: T, block: () -> T): T =
      try {
        block()
      } catch (e: BadParcelableException) {
        Log.w(TAG, "Failed to read intent extra", e)
        fallback
      } catch (e: RuntimeException) {
        Log.w(TAG, "Failed to read intent extra", e)
        fallback
      }

    internal fun safeHasExtra(intent: Intent?, key: String): Boolean =
      if (intent == null) false else safeReadExtra(false) { intent.hasExtra(key) }

    internal fun safeGetBooleanExtra(intent: Intent?, key: String, defaultValue: Boolean): Boolean =
      if (intent == null) {
        defaultValue
      } else {
        safeReadExtra(defaultValue) { intent.getBooleanExtra(key, defaultValue) }
      }

    internal fun safeGetStringExtra(intent: Intent?, key: String): String? =
      if (intent == null) null else safeReadExtra(null) { intent.getStringExtra(key) }

    internal fun safeGetIntExtra(intent: Intent?, key: String, defaultValue: Int): Int =
      if (intent == null) {
        defaultValue
      } else {
        safeReadExtra(defaultValue) { intent.getIntExtra(key, defaultValue) }
      }

    internal fun safeGetLongExtra(intent: Intent?, key: String, defaultValue: Long): Long =
      if (intent == null) {
        defaultValue
      } else {
        safeReadExtra(defaultValue) { intent.getLongExtra(key, defaultValue) }
      }

    @Suppress("DEPRECATION")
    internal fun safeGetParcelableArrayExtra(intent: Intent?, key: String): Array<Parcelable>? =
      if (intent == null) null else safeReadExtra(null) { intent.getParcelableArrayExtra(key) }

    private const val DEFAULT_DISCRIMINATOR = 3840
    private const val MAX_DISCRIMINATOR = 0xFFF
    private const val DEFAULT_SETUP_PIN_CODE = 20202021L
    private const val MIN_SETUP_PIN_CODE = 1L
    private const val MAX_SETUP_PIN_CODE = 99_999_998L
    private const val MAX_WIFI_SSID_BYTES = 32
    private const val WEP64_CREDENTIAL_BYTES = 5
    private const val MIN_WPA_PASSPHRASE_BYTES = 8
    private const val MAX_WPA_PASSPHRASE_BYTES = 63
    private const val WPA_PSK_HEX_DIGITS = 64
    private const val MAX_THREAD_DATASET_BYTES = 254
    private const val DEFAULT_THREAD_CHANNEL = 15
    private const val MIN_THREAD_CHANNEL = 11
    private const val MAX_THREAD_CHANNEL = 26
    private const val DEFAULT_THREAD_PAN_ID = 0x1234
    private const val MAX_THREAD_PAN_ID = 0xFFFE

    const val ACTION_RESET_TO_HOME = "com.google.chip.chiptool.action.RESET_TO_HOME"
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
