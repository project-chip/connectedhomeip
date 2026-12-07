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

package com.google.chip.chiptool.provisioning

import android.bluetooth.BluetoothGatt
import android.content.Context
import android.os.Bundle
import android.util.Log
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.fragment.app.Fragment
import androidx.lifecycle.lifecycleScope
import chip.devicecontroller.AttestationInfo
import chip.devicecontroller.ChipDeviceController
import chip.devicecontroller.ChipDeviceControllerException
import chip.devicecontroller.CommissionParameters
import chip.devicecontroller.DeviceAttestationDelegate
import chip.devicecontroller.ICDDeviceInfo
import chip.devicecontroller.ICDRegistrationInfo
import chip.devicecontroller.NetworkCredentials
import chip.platform.BleManager
import com.google.chip.chiptool.ChipClient
import com.google.chip.chiptool.GenericChipDeviceListener
import com.google.chip.chiptool.NetworkCredentialsParcelable
import com.google.chip.chiptool.R
import com.google.chip.chiptool.bluetooth.BluetoothManager
import com.google.chip.chiptool.setuppayloadscanner.CHIPDeviceInfo
import com.google.chip.chiptool.util.DeviceIdUtil
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Runnable
import kotlinx.coroutines.launch

@ExperimentalCoroutinesApi
class DeviceProvisioningFragment : Fragment() {

  private lateinit var deviceInfo: CHIPDeviceInfo

  @Volatile private var gatt: BluetoothGatt? = null

  @Volatile private var bleConnectionId: Int = 0

  private var activeDeviceId: Long = -1L

  @Volatile private var pairingInProgress: Boolean = false

  private var appContext: Context? = null

  private val networkCredentialsParcelable: NetworkCredentialsParcelable?
    get() = arguments?.getParcelable(ARG_NETWORK_CREDENTIALS)

  private lateinit var deviceController: ChipDeviceController

  private lateinit var scope: CoroutineScope

  @Volatile private var dialog: AlertDialog? = null

  @Volatile private var pendingAttestationDevicePtr: Long? = null

  @Volatile private var isFragmentStarted: Boolean = false

  private val sessionTornDownFlag = AtomicBoolean(false)

  private val sessionTornDown: Boolean
    get() = sessionTornDownFlag.get()

  private val instanceToken: Long = nextControllerOwnerToken.incrementAndGet()

  @Volatile private var commissioningSessionId: Long = 0L

  override fun onCreate(savedInstanceState: Bundle?) {
    super.onCreate(savedInstanceState)
    appContext = requireContext().applicationContext
    commissioningSessionId = arguments?.getLong(ARG_COMMISSIONING_SESSION_ID, 0L) ?: 0L
    deviceController = ChipClient.getDeviceController(requireContext())
    activeControllerOwnerToken = instanceToken
  }

  override fun onCreateView(
    inflater: LayoutInflater,
    container: ViewGroup?,
    savedInstanceState: Bundle?,
  ): View {
    scope = viewLifecycleOwner.lifecycleScope
    deviceInfo = checkNotNull(requireArguments().getParcelable(ARG_DEVICE_INFO))

    return inflater.inflate(R.layout.barcode_fragment, container, false).apply {
      if (savedInstanceState == null) {
        if (deviceInfo.ipAddress != null) {
          pairDeviceWithAddress()
        } else {
          startConnectingToDevice()
        }
      } else {
        // Prior commissioning session was torn down when the previous fragment was destroyed.
        // Exit via the host callback so the recreated view does not remain wedged.
        post {
          if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
            return@post
          }
          val host = resolveCallbackHost()
          if (host != null) {
            host.onCommissioningComplete(
              STATUS_RECREATION_ABORTED,
              sessionId = commissioningSessionId,
            )
          } else if (parentFragmentManager.backStackEntryCount > 0) {
            parentFragmentManager.popBackStack()
          }
        }
      }
    }
  }

  override fun onStart() {
    super.onStart()
    isFragmentStarted = true
    showAttestationDialogIfNeeded()
  }

  override fun onStop() {
    isFragmentStarted = false
    super.onStop()
    dialog?.dismiss()
    dialog = null
  }

  private fun closeBleConnection(targetGatt: BluetoothGatt?, connId: Int) {
    if (connId > 0) {
      val ctx = appContext ?: context?.applicationContext
      if (ctx != null) {
        try {
          val bleManager = ChipClient.getAndroidChipPlatform(ctx).bleManager
          if (shouldRemoveBleConnection(bleManager, targetGatt, connId)) {
            bleManager.removeConnection(connId)
          }
        } catch (e: Exception) {
          Log.w(TAG, "Failed to remove BLE connection $connId", e)
        }
      }
    }
    try {
      targetGatt?.disconnect()
      targetGatt?.close()
    } catch (_: SecurityException) {
      Log.w(TAG, "Missing BLUETOOTH_CONNECT permission while closing GATT")
    }
  }

  private fun buildCommissionParameters(network: NetworkCredentials? = null): CommissionParameters {
    val icdRegistrationInfo =
      if (deviceInfo.isLIT) {
        ICDRegistrationInfo.createForDeferredConfiguration()
      } else {
        null
      }
    return CommissionParameters.Builder()
      .setCsrNonce(null)
      .setNetworkCredentials(network)
      .setICDRegistrationInfo(icdRegistrationInfo)
      .build()
  }

  internal fun teardownCommissioningSession() {
    pendingAttestationDevicePtr = null
    dialog?.dismiss()
    dialog = null
    teardownSessionResources()
  }

  private fun teardownSessionResources() {
    if (!sessionTornDownFlag.compareAndSet(false, true)) return
    if (activeControllerOwnerToken == instanceToken) {
      activeControllerOwnerToken = 0L
      if (::deviceController.isInitialized) {
        if (pairingInProgress && activeDeviceId > 0L) {
          try {
            deviceController.stopDevicePairing(activeDeviceId)
          } catch (e: Exception) {
            Log.w(TAG, "Failed to stop in-flight device pairing for node $activeDeviceId", e)
          }
          pairingInProgress = false
        }
        deviceController.close()
        deviceController.setCompletionListener(NoOpCompletionListener)
        deviceController.setDeviceAttestationDelegate(0, EmptyAttestationDelegate())
      }
    }
    val targetGatt = gatt
    val targetConnId = bleConnectionId
    gatt = null
    bleConnectionId = 0
    closeBleConnection(targetGatt, targetConnId)
  }

  override fun onDestroy() {
    super.onDestroy()
    teardownCommissioningSession()
  }

  private object NoOpCompletionListener : GenericChipDeviceListener()

  private class EmptyAttestationDelegate : DeviceAttestationDelegate {
    override fun onDeviceAttestationCompleted(
      devicePtr: Long,
      attestationInfo: AttestationInfo,
      errorCode: Long,
    ) {}
  }

  private fun clearPendingAttestationDialog() {
    pendingAttestationDevicePtr = null
    val activity = activity
    if (activity != null) {
      activity.runOnUiThread {
        dialog?.dismiss()
        dialog = null
      }
    } else {
      dialog = null
    }
  }

  private fun continueCommissioningSafely(devicePtr: Long, ignoreAttestationFailure: Boolean) {
    if (!sessionTornDown && activeControllerOwnerToken == instanceToken && pairingInProgress) {
      try {
        deviceController.continueCommissioning(devicePtr, ignoreAttestationFailure)
      } catch (e: ChipDeviceControllerException) {
        Log.w(TAG, "continueCommissioning failed (session may have already ended)", e)
      }
    }
  }

  private fun showAttestationDialogIfNeeded() {
    val devicePtr = pendingAttestationDevicePtr ?: return
    val activity = activity ?: return
    if (
      !isFragmentStarted ||
        !isAdded ||
        activity.isFinishing ||
        activity.isDestroyed ||
        sessionTornDown ||
        !pairingInProgress ||
        activeControllerOwnerToken != instanceToken
    ) {
      return
    }
    if (dialog?.isShowing == true) {
      Log.d(TAG, "dialog is already showing")
      return
    }
    dialog =
      AlertDialog.Builder(activity)
        .setPositiveButton("Continue") { _, _ ->
          pendingAttestationDevicePtr = null
          dialog = null
          continueCommissioningSafely(devicePtr, true)
        }
        .setNegativeButton("No") { _, _ ->
          pendingAttestationDevicePtr = null
          dialog = null
          continueCommissioningSafely(devicePtr, false)
        }
        .setOnCancelListener {
          pendingAttestationDevicePtr = null
          dialog = null
          continueCommissioningSafely(devicePtr, false)
        }
        .setTitle("Device Attestation")
        .setMessage(
          "Device Attestation failed for device under commissioning. Do you wish to continue pairing?"
        )
        .show()
  }

  private fun setAttestationDelegate() {
    deviceController.setDeviceAttestationDelegate(DEVICE_ATTESTATION_FAILED_TIMEOUT) {
      devicePtr,
      _,
      errorCode ->
      Log.i(
        TAG,
        "Device attestation errorCode: $errorCode, " +
          "Look at 'src/credentials/attestation_verifier/DeviceAttestationVerifier.h' " +
          "AttestationVerificationResult enum to understand the errors",
      )

      if (sessionTornDown || activeControllerOwnerToken != instanceToken) {
        return@setDeviceAttestationDelegate
      }
      val activity = activity ?: return@setDeviceAttestationDelegate

      if (errorCode == STATUS_PAIRING_SUCCESS) {
        activity.runOnUiThread(
          Runnable {
            if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
              return@Runnable
            }
            continueCommissioningSafely(devicePtr, true)
          }
        )

        return@setDeviceAttestationDelegate
      }

      activity.runOnUiThread(
        Runnable {
          if (
            !isAdded ||
              activity.isFinishing ||
              activity.isDestroyed ||
              sessionTornDown ||
              !pairingInProgress ||
              activeControllerOwnerToken != instanceToken
          ) {
            return@Runnable
          }
          pendingAttestationDevicePtr = devicePtr
          showAttestationDialogIfNeeded()
        }
      )
    }
  }

  private fun pairDeviceWithAddress() {
    // IANA CHIP port
    val id = DeviceIdUtil.getNextAvailableId(requireContext())

    DeviceIdUtil.setNextAvailableId(requireContext(), id + 1)
    deviceController.setCompletionListener(ConnectionCallback())

    setAttestationDelegate()

    val params = buildCommissionParameters()

    activeDeviceId = id
    pairingInProgress = true
    deviceController.pairDeviceWithAddress(
      id,
      deviceInfo.ipAddress,
      deviceInfo.port,
      deviceInfo.discriminator,
      deviceInfo.setupPinCode,
      params,
    )
  }

  private fun startConnectingToDevice() {
    if (gatt != null) {
      return
    }
    scope.launch {
      val scanContext = context ?: return@launch
      val bluetoothManager = BluetoothManager()

      showMessage(R.string.rendezvous_over_ble_scanning_text, deviceInfo.discriminator.toString())
      val device =
        bluetoothManager.getBluetoothDevice(
          scanContext,
          deviceInfo.discriminator,
          deviceInfo.isShortDiscriminator,
        )
          ?: run {
            if (isAdded && !sessionTornDown && activeControllerOwnerToken == instanceToken) {
              showMessage(R.string.rendezvous_over_ble_scanning_failed_text)
              resolveCallbackHost()
                ?.onCommissioningComplete(
                  STATUS_BLE_SCAN_FAILED,
                  sessionId = commissioningSessionId,
                )
            }
            return@launch
          }

      if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
        return@launch
      }
      val connectContext = context ?: return@launch
      showMessage(
        R.string.rendezvous_over_ble_connecting_text,
        device.name ?: device.address.toString(),
      )
      val connectedGatt =
        try {
          bluetoothManager.connect(connectContext, device)
        } catch (e: CancellationException) {
          val cancelledConnId = bluetoothManager.connectionId
          val cancelledGatt =
            if (cancelledConnId > 0) {
              runCatching {
                  ChipClient.getAndroidChipPlatform(connectContext)
                    .bleManager
                    .getConnection(cancelledConnId)
                }
                .getOrNull()
            } else {
              null
            }
          closeBleConnection(cancelledGatt, cancelledConnId)
          throw e
        }
      val connId = bluetoothManager.connectionId
      if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
        closeBleConnection(connectedGatt, connId)
        return@launch
      }
      val pairingContext = context
      if (pairingContext == null) {
        closeBleConnection(connectedGatt, connId)
        return@launch
      }
      gatt = connectedGatt
      bleConnectionId = connId

      showMessage(R.string.rendezvous_over_ble_pairing_text)
      deviceController.setCompletionListener(ConnectionCallback())

      val deviceId = DeviceIdUtil.getNextAvailableId(pairingContext)
      var network: NetworkCredentials? = null
      val networkParcelable = checkNotNull(networkCredentialsParcelable)

      val wifi = networkParcelable.wiFiCredentials
      if (wifi != null) {
        network =
          NetworkCredentials.forWiFi(NetworkCredentials.WiFiCredentials(wifi.ssid, wifi.password))
      }

      val thread = networkParcelable.threadCredentials
      if (thread != null) {
        network =
          NetworkCredentials.forThread(
            NetworkCredentials.ThreadCredentials(thread.operationalDataset)
          )
      }

      setAttestationDelegate()

      val params = buildCommissionParameters(network)

      activeDeviceId = deviceId
      pairingInProgress = true
      deviceController.pairDeviceThroughBLE(gatt, connId, deviceId, deviceInfo.setupPinCode, params)
      DeviceIdUtil.setNextAvailableId(pairingContext, deviceId + 1)
    }
  }

  private fun showMessage(msgResId: Int, stringArgs: String? = null) {
    val activity = activity ?: return
    activity.runOnUiThread {
      val context = context ?: return@runOnUiThread
      if (!isAdded || activity.isFinishing || activity.isDestroyed) return@runOnUiThread
      val msg = context.getString(msgResId, stringArgs)
      Log.i(TAG, "showMessage:$msg")
      Toast.makeText(context, msg, Toast.LENGTH_SHORT).show()
    }
  }

  private fun resolveCallbackHost(): Callback? =
    (parentFragment as? Callback) ?: (activity as? Callback)

  inner class ConnectionCallback : GenericChipDeviceListener() {
    override fun onConnectDeviceComplete() {
      Log.d(TAG, "onConnectDeviceComplete")
    }

    override fun onStatusUpdate(status: Int) {
      Log.d(TAG, "Pairing status update: $status")
    }

    override fun onCommissioningComplete(nodeId: Long, errorCode: Long) {
      if (sessionTornDown || activeControllerOwnerToken != instanceToken) {
        Log.d(TAG, "Ignoring stale onCommissioningComplete for torn-down/replaced fragment")
        return
      }
      pairingInProgress = false
      clearPendingAttestationDialog()
      val host = resolveCallbackHost()
      if (host == null) {
        teardownSessionResources()
        return
      }
      if (errorCode == STATUS_PAIRING_SUCCESS) {
        host.onCommissioningComplete(0L, nodeId, commissioningSessionId)
      } else {
        showMessage(R.string.rendezvous_over_ble_pairing_failure_text)
        host.onCommissioningComplete(errorCode, sessionId = commissioningSessionId)
      }
    }

    override fun onPairingComplete(code: Long) {
      Log.d(TAG, "onPairingComplete: $code")
      if (sessionTornDown || activeControllerOwnerToken != instanceToken) {
        return
      }

      if (code != STATUS_PAIRING_SUCCESS) {
        pairingInProgress = false
        clearPendingAttestationDialog()
        showMessage(R.string.rendezvous_over_ble_pairing_failure_text)
        val host = resolveCallbackHost()
        if (host != null) {
          host.onCommissioningComplete(code, sessionId = commissioningSessionId)
        } else {
          teardownSessionResources()
        }
      }
    }

    override fun onOpCSRGenerationComplete(csr: ByteArray) {
      Log.d(TAG, String(csr))
    }

    override fun onPairingDeleted(code: Long) {
      Log.d(TAG, "onPairingDeleted: $code")
    }

    override fun onCloseBleComplete() {
      Log.d(TAG, "onCloseBleComplete")
      gatt = null
      bleConnectionId = 0
    }

    override fun onError(error: Throwable?) {
      Log.d(TAG, "onError: $error")
    }

    override fun onICDRegistrationInfoRequired() {
      Log.d(TAG, "onICDRegistrationInfoRequired")
      if (sessionTornDown || activeControllerOwnerToken != instanceToken) {
        return
      }
      deviceController.updateCommissioningICDRegistrationInfo(
        ICDRegistrationInfo.newBuilder().setICDStayActiveDurationMsec(30000L).build()
      )
    }

    override fun onICDRegistrationComplete(errorCode: Long, icdDeviceInfo: ICDDeviceInfo) {
      if (sessionTornDown || activeControllerOwnerToken != instanceToken) {
        return
      }
      Log.d(
        TAG,
        "onICDRegistrationComplete - errorCode: $errorCode, " +
          "symmetricKey : ${icdDeviceInfo.symmetricKey.toHex()}, icdDeviceInfo : $icdDeviceInfo",
      )
      val activity = activity ?: return
      activity.runOnUiThread {
        val context = context ?: return@runOnUiThread
        if (!isAdded || activity.isFinishing || activity.isDestroyed) return@runOnUiThread
        Toast.makeText(
            context,
            context.getString(
              R.string.icd_registration_completed,
              icdDeviceInfo.userActiveModeTriggerHint.toString(),
              icdDeviceInfo.userActiveModeTriggerInstruction,
              icdDeviceInfo.idleModeDuration.toString(),
              icdDeviceInfo.activeModeDuration.toString(),
              icdDeviceInfo.activeModeThreshold.toString(),
            ),
            Toast.LENGTH_LONG,
          )
          .show()
      }
    }
  }

  private fun ByteArray.toHex(): String =
    joinToString(separator = "") { eachByte -> "%02x".format(eachByte) }

  /** Callback from [DeviceProvisioningFragment] notifying any registered listeners. */
  interface Callback {
    /** Notifies that commissioning has been completed. */
    fun onCommissioningComplete(code: Long, nodeId: Long = 0L, sessionId: Long = 0L)
  }

  companion object {
    private const val TAG = "DeviceProvisioningFragment"
    private const val ARG_DEVICE_INFO = "device_info"
    private const val ARG_NETWORK_CREDENTIALS = "network_credentials"
    private const val ARG_COMMISSIONING_SESSION_ID = "commissioning_session_id"
    private const val STATUS_PAIRING_SUCCESS = 0L
    private const val STATUS_RECREATION_ABORTED = -1L
    private const val STATUS_BLE_SCAN_FAILED = -2L

    internal fun shouldRemoveBleConnection(
      bleManager: BleManager,
      targetGatt: BluetoothGatt?,
      connId: Int,
    ): Boolean = connId > 0 && targetGatt != null && bleManager.getConnection(connId) === targetGatt

    private val nextControllerOwnerToken = AtomicLong(0L)

    @Volatile private var activeControllerOwnerToken: Long = 0L

    /**
     * Set for the fail-safe timer before onDeviceAttestationFailed is invoked.
     *
     * This time depends on the Commissioning timeout of your app.
     */
    private const val DEVICE_ATTESTATION_FAILED_TIMEOUT = 600

    /**
     * Return a new instance of [DeviceProvisioningFragment]. [networkCredentialsParcelable] can be
     * null for IP commissioning.
     */
    fun newInstance(
      deviceInfo: CHIPDeviceInfo,
      networkCredentialsParcelable: NetworkCredentialsParcelable?,
      sessionId: Long = 0L,
    ): DeviceProvisioningFragment {
      return DeviceProvisioningFragment().apply {
        arguments =
          Bundle(3).apply {
            putParcelable(ARG_DEVICE_INFO, deviceInfo)
            putParcelable(ARG_NETWORK_CREDENTIALS, networkCredentialsParcelable)
            putLong(ARG_COMMISSIONING_SESSION_ID, sessionId)
          }
      }
    }
  }
}
