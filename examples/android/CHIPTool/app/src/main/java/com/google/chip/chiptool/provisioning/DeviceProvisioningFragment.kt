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
import android.content.DialogInterface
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
import chip.devicecontroller.CommissionParameters
import chip.devicecontroller.DeviceAttestationDelegate
import chip.devicecontroller.ICDDeviceInfo
import chip.devicecontroller.ICDRegistrationInfo
import chip.devicecontroller.NetworkCredentials
import com.google.chip.chiptool.ChipClient
import com.google.chip.chiptool.GenericChipDeviceListener
import com.google.chip.chiptool.NetworkCredentialsParcelable
import com.google.chip.chiptool.R
import com.google.chip.chiptool.bluetooth.BluetoothManager
import com.google.chip.chiptool.setuppayloadscanner.CHIPDeviceInfo
import com.google.chip.chiptool.util.DeviceIdUtil
import com.google.chip.chiptool.util.FragmentUtil
import java.util.concurrent.atomic.AtomicLong
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Runnable
import kotlinx.coroutines.launch

@ExperimentalCoroutinesApi
class DeviceProvisioningFragment : Fragment() {

  private lateinit var deviceInfo: CHIPDeviceInfo

  private var gatt: BluetoothGatt? = null

  private val networkCredentialsParcelable: NetworkCredentialsParcelable?
    get() = arguments?.getParcelable(ARG_NETWORK_CREDENTIALS)

  private lateinit var deviceController: ChipDeviceController

  private lateinit var scope: CoroutineScope

  private var dialog: AlertDialog? = null

  private var sessionTornDown: Boolean = false

  private val instanceToken: Long = nextControllerOwnerToken.incrementAndGet()

  private val commissioningSessionId: Long
    get() = arguments?.getLong(ARG_COMMISSIONING_SESSION_ID, 0L) ?: 0L

  override fun onCreate(savedInstanceState: Bundle?) {
    super.onCreate(savedInstanceState)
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
      }
    }
  }

  override fun onStop() {
    super.onStop()
    dialog?.dismiss()
    dialog = null
  }

  internal fun teardownCommissioningSession() {
    if (sessionTornDown) return
    sessionTornDown = true
    dialog?.dismiss()
    dialog = null
    if (activeControllerOwnerToken == instanceToken) {
      activeControllerOwnerToken = 0L
      if (::deviceController.isInitialized) {
        deviceController.close()
        deviceController.setDeviceAttestationDelegate(0, EmptyAttestationDelegate())
      }
    }
    try {
      gatt?.disconnect()
      gatt?.close()
    } catch (_: SecurityException) {
      Log.w(TAG, "Missing BLUETOOTH_CONNECT permission while closing GATT")
    }
    gatt = null
  }

  override fun onDestroy() {
    super.onDestroy()
    teardownCommissioningSession()
  }

  private class EmptyAttestationDelegate : DeviceAttestationDelegate {
    override fun onDeviceAttestationCompleted(
      devicePtr: Long,
      attestationInfo: AttestationInfo,
      errorCode: Long,
    ) {}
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
            deviceController.continueCommissioning(devicePtr, true)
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
              activeControllerOwnerToken != instanceToken
          ) {
            return@Runnable
          }
          if (dialog != null && dialog?.isShowing == true) {
            Log.d(TAG, "dialog is already showing")
            return@Runnable
          }
          dialog =
            AlertDialog.Builder(activity)
              .setPositiveButton(
                "Continue",
                DialogInterface.OnClickListener { dialog, id ->
                  deviceController.continueCommissioning(devicePtr, true)
                },
              )
              .setNegativeButton(
                "No",
                DialogInterface.OnClickListener { dialog, id ->
                  deviceController.continueCommissioning(devicePtr, false)
                },
              )
              .setTitle("Device Attestation")
              .setMessage(
                "Device Attestation failed for device under commissioning. Do you wish to continue pairing?"
              )
              .show()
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

    val icdRegistrationInfo =
      if (deviceInfo.isLIT) {
        ICDRegistrationInfo.createForDeferredConfiguration()
      } else {
        null
      }

    val params =
      CommissionParameters.Builder()
        .setCsrNonce(null)
        .setICDRegistrationInfo(icdRegistrationInfo)
        .build()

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
            showMessage(R.string.rendezvous_over_ble_scanning_failed_text)
            return@launch
          }

      val connectContext = context ?: return@launch
      showMessage(
        R.string.rendezvous_over_ble_connecting_text,
        device.name ?: device.address.toString(),
      )
      val connectedGatt = bluetoothManager.connect(connectContext, device)
      if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
        try {
          connectedGatt?.disconnect()
          connectedGatt?.close()
        } catch (_: SecurityException) {
          Log.w(TAG, "Missing BLUETOOTH_CONNECT permission while closing detached GATT")
        }
        return@launch
      }
      gatt = connectedGatt

      val pairingContext = context ?: return@launch
      showMessage(R.string.rendezvous_over_ble_pairing_text)
      deviceController.setCompletionListener(ConnectionCallback())

      val deviceId = DeviceIdUtil.getNextAvailableId(pairingContext)
      val connId = bluetoothManager.connectionId
      var network: NetworkCredentials? = null
      var networkParcelable = checkNotNull(networkCredentialsParcelable)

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

      val icdRegistrationInfo =
        if (deviceInfo.isLIT) {
          ICDRegistrationInfo.createForDeferredConfiguration()
        } else {
          null
        }

      val params =
        CommissionParameters.Builder()
          .setCsrNonce(null)
          .setNetworkCredentials(network)
          .setICDRegistrationInfo(icdRegistrationInfo)
          .build()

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

  inner class ConnectionCallback : GenericChipDeviceListener() {
    override fun onConnectDeviceComplete() {
      Log.d(TAG, "onConnectDeviceComplete")
    }

    override fun onStatusUpdate(status: Int) {
      Log.d(TAG, "Pairing status update: $status")
    }

    override fun onCommissioningComplete(nodeId: Long, errorCode: Long) {
      if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
        Log.d(TAG, "Ignoring stale onCommissioningComplete for torn-down/replaced fragment")
        return
      }
      if (errorCode == STATUS_PAIRING_SUCCESS) {
        FragmentUtil.getHost(this@DeviceProvisioningFragment, Callback::class.java)
          ?.onCommissioningComplete(0L, nodeId, commissioningSessionId)
      } else {
        showMessage(R.string.rendezvous_over_ble_pairing_failure_text)
        FragmentUtil.getHost(this@DeviceProvisioningFragment, Callback::class.java)
          ?.onCommissioningComplete(errorCode, sessionId = commissioningSessionId)
      }
    }

    override fun onPairingComplete(code: Long) {
      Log.d(TAG, "onPairingComplete: $code")
      if (!isAdded || sessionTornDown || activeControllerOwnerToken != instanceToken) {
        return
      }

      if (code != STATUS_PAIRING_SUCCESS) {
        showMessage(R.string.rendezvous_over_ble_pairing_failure_text)
        FragmentUtil.getHost(this@DeviceProvisioningFragment, Callback::class.java)
          ?.onCommissioningComplete(code, sessionId = commissioningSessionId)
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
    }

    override fun onError(error: Throwable?) {
      Log.d(TAG, "onError: $error")
    }

    override fun onICDRegistrationInfoRequired() {
      Log.d(TAG, "onICDRegistrationInfoRequired")
      deviceController.updateCommissioningICDRegistrationInfo(
        ICDRegistrationInfo.newBuilder().setICDStayActiveDurationMsec(30000L).build()
      )
    }

    override fun onICDRegistrationComplete(errorCode: Long, icdDeviceInfo: ICDDeviceInfo) {
      Log.d(
        TAG,
        "onICDRegistrationComplete - errorCode: $errorCode, symmetricKey : ${icdDeviceInfo.symmetricKey.toHex()}, icdDeviceInfo : $icdDeviceInfo",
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
