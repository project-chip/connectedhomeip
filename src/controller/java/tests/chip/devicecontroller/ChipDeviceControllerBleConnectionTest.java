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
 */
package chip.devicecontroller;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import javax.annotation.Nullable;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.JUnit4;

@RunWith(JUnit4.class)
public final class ChipDeviceControllerBleConnectionTest {
  private static final long FAKE_CONTROLLER_PTR = 1L;
  private static final long DEVICE_ID = 100L;
  private static final long OTHER_DEVICE_ID = 200L;
  private static final long SETUP_PIN_CODE = 20202021L;

  private TestChipDeviceController controller;
  private RecordingCompletionListener listener;

  @Before
  public void setUp() {
    controller = new TestChipDeviceController(FAKE_CONTROLLER_PTR);
    listener = new RecordingCompletionListener();
    controller.setCompletionListener(listener);
  }

  private static CommissionParameters emptyCommissionParameters() {
    return new CommissionParameters.Builder().build();
  }

  @Test
  public void pairDeviceThroughBle_clearsConnectionIdOnSynchronousThrowAndAllowsRetry() {
    controller.throwOnPairDevice = true;
    try {
      controller.pairDeviceThroughBLE(
          null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(11L, expected.errorCode);
    }

    assertEquals(0, controller.getConnectionId());
    assertTrue(listener.errors.isEmpty());

    controller.throwOnPairDevice = false;
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());

    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1, 2), controller.pairBleCalls);
    assertTrue(listener.errors.isEmpty());
  }

  @Test
  public void establishPaseConnection_clearsConnectionIdOnSynchronousThrowAndAllowsRetry() {
    controller.throwOnEstablishPase = true;
    try {
      controller.establishPaseConnection(DEVICE_ID, 1, SETUP_PIN_CODE);
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(11L, expected.errorCode);
    }

    assertEquals(0, controller.getConnectionId());
    assertTrue(listener.errors.isEmpty());

    controller.throwOnEstablishPase = false;
    controller.establishPaseConnection(DEVICE_ID, 2, SETUP_PIN_CODE);

    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1, 2), controller.establishPaseCalls);
    assertTrue(listener.errors.isEmpty());
  }

  @Test
  public void onCommissioningComplete_failureClearsConnectionIdBeforeNotifyingListener() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(1, controller.getConnectionId());

    // PASE success must retain connectionId while commissioning continues over BLE.
    controller.onPairingComplete(0L);
    assertEquals(1, controller.getConnectionId());

    // Retry immediately from inside onCommissioningComplete(nodeId, 50).
    listener.onCommissioningCompleteAction =
        () -> {
          assertEquals(0, controller.getConnectionId());
          controller.pairDeviceThroughBLE(
              null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
        };

    controller.onCommissioningComplete(DEVICE_ID, 50L);

    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1, 2), controller.pairBleCalls);
    assertTrue(listener.errors.isEmpty());
  }

  @Test
  public void onCommissioningComplete_successClearsConnectionIdBeforeNotifyingListener() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());

    listener.onCommissioningCompleteAction = () -> assertEquals(0, controller.getConnectionId());

    controller.onCommissioningComplete(DEVICE_ID, 0L);

    assertEquals(0, controller.getConnectionId());
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(2, controller.getConnectionId());
    assertTrue(listener.errors.isEmpty());
  }

  @Test
  public void onPairingComplete_failureClearsConnectionIdBeforeNotifyingListener() {
    controller.establishPaseConnection(DEVICE_ID, 1, SETUP_PIN_CODE);
    assertEquals(1, controller.getConnectionId());

    listener.onPairingCompleteAction =
        () -> {
          assertEquals(0, controller.getConnectionId());
          controller.establishPaseConnection(DEVICE_ID, 2, SETUP_PIN_CODE);
        };

    controller.onPairingComplete(50L);

    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1, 2), controller.establishPaseCalls);
    assertTrue(listener.errors.isEmpty());
  }

  @Test
  public void twoStepEstablishPaseAndCommission_preservesConnectionIdUntilCommissioningCompletes() {
    controller.establishPaseConnection(DEVICE_ID, 1, SETUP_PIN_CODE);
    controller.onPairingComplete(0L);
    assertEquals(1, controller.getConnectionId());

    // A concurrent BLE pairing attempt while two-step commissioning is active must still fail.
    controller.pairDeviceThroughBLE(
        null, 2, OTHER_DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(1, controller.getConnectionId());
    assertEquals(1, listener.errors.size());
    assertTrue(listener.errors.get(0).getMessage().contains("already in use"));

    controller.onCommissioningComplete(DEVICE_ID, 0L);
    assertEquals(0, controller.getConnectionId());
  }

  @Test
  public void close_clearsConnectionIdAndAlwaysInvokesNativeCloseBleConnection() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.close();

    assertEquals(0, controller.getConnectionId());
    assertEquals(1, controller.closeBleConnectionCalls);

    // Even after onCommissioningComplete clears Java connectionId, close() must still invoke
    // native closeBleConnection so retained native BLE endpoints/proxies are torn down.
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onCommissioningComplete(DEVICE_ID, 50L);
    assertEquals(0, controller.getConnectionId());

    controller.close();
    assertEquals(2, controller.closeBleConnectionCalls);
  }

  @Test
  public void close_holdsConnectionIdDuringNativeCloseAndPreservesReentrantRetry() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    listener.onCloseBleCompleteAction =
        () -> {
          assertEquals(0, controller.getConnectionId());
          controller.pairDeviceThroughBLE(
              null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
        };
    controller.onCloseBleConnectionAction =
        () -> {
          assertEquals(1, controller.getConnectionId());
          controller.pairDeviceThroughBLE(
              null, 2, OTHER_DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
          assertEquals(1, controller.getConnectionId());
          controller.onCloseBleComplete(1);
        };

    controller.close();

    assertEquals(1, listener.closeBleCompleteCount);
    assertEquals(1, listener.errors.size());
    assertTrue(listener.errors.get(0).getMessage().contains("already in use"));
    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1, 2), controller.pairBleCalls);
  }

  @Test
  public void close_clearsConnectionIdEvenIfNativeThrows() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.throwOnCloseBleConnection = true;

    try {
      controller.close();
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(3L, expected.errorCode);
    }

    assertEquals(0, controller.getConnectionId());
  }

  @Test
  public void stopDevicePairing_clearsConnectionIdOnSuccessAndMatchingDeviceThrowOnly() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.stopDevicePairing(DEVICE_ID);
    assertEquals(0, controller.getConnectionId());

    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.throwOnStopDevicePairing = true;

    // Throwing for an unrelated deviceId must not release the active BLE connection.
    try {
      controller.stopDevicePairing(OTHER_DEVICE_ID);
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(3L, expected.errorCode);
    }
    assertEquals(2, controller.getConnectionId());

    // Throwing for the active BLE deviceId must release the BLE connection.
    try {
      controller.stopDevicePairing(DEVICE_ID);
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(3L, expected.errorCode);
    }
    assertEquals(0, controller.getConnectionId());
  }

  @Test
  public void stopDevicePairing_doesNotClearConnectionIdWhenUnrelatedNonBleDeviceSucceeds() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());

    controller.stopDevicePairing(OTHER_DEVICE_ID);

    assertEquals(1, controller.getConnectionId());
  }

  @Test
  public void stopDevicePairing_clearsConnectionIdWhenNativeStopsRemappedBleDevice() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.stopDevicePairingReturnsBle = true;

    controller.stopDevicePairing(OTHER_DEVICE_ID);

    assertEquals(0, controller.getConnectionId());
  }

  @Test
  public void stopDevicePairing_preservesReentrantRetryFromCompletionCallback() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    listener.onCommissioningCompleteAction =
        () -> {
          assertEquals(0, controller.getConnectionId());
          controller.pairDeviceThroughBLE(
              null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
        };
    controller.onStopDevicePairingAction = () -> controller.onCommissioningComplete(DEVICE_ID, 50L);

    controller.stopDevicePairing(DEVICE_ID);

    assertEquals(2, controller.getConnectionId());

    // Even if a re-entrant retry reuses the same connection ID, the outer finally must keep it.
    listener.onCommissioningCompleteAction =
        () -> {
          assertEquals(0, controller.getConnectionId());
          controller.pairDeviceThroughBLE(
              null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
        };
    controller.onStopDevicePairingAction = () -> controller.onCommissioningComplete(DEVICE_ID, 50L);

    controller.stopDevicePairing(DEVICE_ID);

    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1, 2, 2), controller.pairBleCalls);
    assertTrue(listener.errors.isEmpty());
  }

  @Test
  public void shutdownCommissioning_clearsConnectionIdEvenIfNativeThrows() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.throwOnShutdownCommissioning = true;

    try {
      controller.shutdownCommissioning();
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(3L, expected.errorCode);
    }

    assertEquals(0, controller.getConnectionId());
  }

  @Test
  public void staleBleCloseCallbacks_doNotClobberNewConnectionId() {
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onCommissioningComplete(DEVICE_ID, 50L);
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(2, controller.getConnectionId());

    controller.onCloseBleComplete(0);
    assertEquals(2, controller.getConnectionId());
    assertEquals(0, listener.closeBleCompleteCount);

    controller.onNotifyChipConnectionClosed(0);
    assertEquals(2, controller.getConnectionId());
    assertEquals(0, listener.notifyChipConnectionClosedCount);

    controller.onCloseBleComplete(1);
    assertEquals(2, controller.getConnectionId());
    assertEquals(0, listener.closeBleCompleteCount);

    controller.onNotifyChipConnectionClosed(1);
    assertEquals(2, controller.getConnectionId());
    assertEquals(0, listener.notifyChipConnectionClosedCount);

    controller.onCloseBleComplete(2);
    assertEquals(0, controller.getConnectionId());
    assertEquals(1, listener.closeBleCompleteCount);

    controller.pairDeviceThroughBLE(
        null, 3, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onNotifyChipConnectionClosed(3);
    assertEquals(0, controller.getConnectionId());
    assertEquals(1, listener.notifyChipConnectionClosedCount);
  }

  @Test
  public void nullCompletionListener_doesNotThrowOnBleErrorsAndCallbacks() {
    controller.setCompletionListener(null);

    controller.pairDeviceThroughBLE(
        null, 0, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(0, controller.getConnectionId());

    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(1, controller.getConnectionId());

    controller.onError(new Exception("synthetic"));
    controller.onPairingComplete(50L);
    assertEquals(0, controller.getConnectionId());

    controller.pairDeviceThroughBLE(
        null, 3, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onCommissioningComplete(DEVICE_ID, 50L);
    assertEquals(0, controller.getConnectionId());

    controller.pairDeviceThroughBLE(
        null, 4, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onCloseBleComplete(4);
    assertEquals(0, controller.getConnectionId());

    controller.pairDeviceThroughBLE(
        null, 5, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onNotifyChipConnectionClosed(5);
    assertEquals(0, controller.getConnectionId());
  }

  private static final class TestChipDeviceController extends ChipDeviceController {
    final List<Integer> pairBleCalls = new ArrayList<>();
    final List<Integer> establishPaseCalls = new ArrayList<>();
    int closeBleConnectionCalls = 0;
    boolean throwOnPairDevice = false;
    boolean throwOnEstablishPase = false;
    boolean throwOnStopDevicePairing = false;
    boolean stopDevicePairingReturnsBle = false;
    boolean throwOnCloseBleConnection = false;
    boolean throwOnShutdownCommissioning = false;
    Runnable onStopDevicePairingAction = null;
    Runnable onCloseBleConnectionAction = null;

    TestChipDeviceController(long deviceControllerPtr) {
      super(deviceControllerPtr);
    }

    @Override
    void pairDeviceThroughBLE(
        long deviceControllerPtr,
        long deviceId,
        int connectionId,
        long setupPincode,
        @Nullable byte[] csrNonce,
        @Nullable NetworkCredentials networkCredentials,
        @Nullable ICDRegistrationInfo icdRegistrationInfo) {
      pairBleCalls.add(connectionId);
      if (throwOnPairDevice) {
        throw new ChipDeviceControllerException(11L, "No memory");
      }
    }

    @Override
    void establishPaseConnection(
        long deviceControllerPtr, long deviceId, int connId, long setupPincode) {
      establishPaseCalls.add(connId);
      if (throwOnEstablishPase) {
        throw new ChipDeviceControllerException(11L, "No memory");
      }
    }

    @Override
    boolean stopDevicePairing(long deviceControllerPtr, long deviceId) {
      if (onStopDevicePairingAction != null) {
        Runnable action = onStopDevicePairingAction;
        onStopDevicePairingAction = null;
        action.run();
      }
      if (throwOnStopDevicePairing) {
        throw new ChipDeviceControllerException(3L, "Incorrect state");
      }
      return stopDevicePairingReturnsBle;
    }

    @Override
    void closeBleConnection(long deviceControllerPtr) {
      closeBleConnectionCalls++;
      if (onCloseBleConnectionAction != null) {
        Runnable action = onCloseBleConnectionAction;
        onCloseBleConnectionAction = null;
        action.run();
      }
      if (throwOnCloseBleConnection) {
        throw new ChipDeviceControllerException(3L, "Incorrect state");
      }
    }

    @Override
    void shutdownCommissioning(long deviceControllerPtr) {
      if (throwOnShutdownCommissioning) {
        throw new ChipDeviceControllerException(3L, "Incorrect state");
      }
    }

    @Override
    @SuppressWarnings("deprecation")
    protected void finalize() throws Throwable {
      // Do not pass the synthetic FAKE_CONTROLLER_PTR to native deleteDeviceController().
    }
  }

  private static final class RecordingCompletionListener
      implements ChipDeviceController.CompletionListener {
    final List<Throwable> errors = new ArrayList<>();
    int closeBleCompleteCount = 0;
    int notifyChipConnectionClosedCount = 0;
    Runnable onPairingCompleteAction = null;
    Runnable onCommissioningCompleteAction = null;
    Runnable onCloseBleCompleteAction = null;

    @Override
    public void onConnectDeviceComplete() {}

    @Override
    public void onStatusUpdate(int status) {}

    @Override
    public void onPairingComplete(long errorCode) {
      if (onPairingCompleteAction != null) {
        Runnable action = onPairingCompleteAction;
        onPairingCompleteAction = null;
        action.run();
      }
    }

    @Override
    public void onPairingDeleted(long errorCode) {}

    @Override
    public void onCommissioningComplete(long nodeId, long errorCode) {
      if (onCommissioningCompleteAction != null) {
        Runnable action = onCommissioningCompleteAction;
        onCommissioningCompleteAction = null;
        action.run();
      }
    }

    @Override
    public void onReadCommissioningInfo(
        int vendorId, int productId, int wifiEndpointId, int threadEndpointId) {}

    @Override
    public void onCommissioningStatusUpdate(long nodeId, String stage, long errorCode) {}

    @Override
    public void onCommissioningStageStart(long nodeId, String stage) {}

    @Override
    public void onNotifyChipConnectionClosed() {
      notifyChipConnectionClosedCount++;
    }

    @Override
    public void onCloseBleComplete() {
      closeBleCompleteCount++;
      if (onCloseBleCompleteAction != null) {
        Runnable action = onCloseBleCompleteAction;
        onCloseBleCompleteAction = null;
        action.run();
      }
    }

    @Override
    public void onError(Throwable error) {
      errors.add(error);
    }

    @Override
    public void onOpCSRGenerationComplete(byte[] csr) {}

    @Override
    public void onICDRegistrationInfoRequired() {}

    @Override
    public void onICDRegistrationComplete(long errorCode, ICDDeviceInfo icdDeviceInfo) {}
  }
}
