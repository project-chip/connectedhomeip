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
  public void closeCallbacks_deliveredOnceAfterCommissioningCompleteClearsConnectionId() {
    // After a network-setup failure, onCommissioningComplete clears connectionId=0 while native
    // retains the BLE link. A subsequent close() triggers onCloseBleComplete(1), which must still
    // notify the listener once while rejecting duplicate close callbacks.
    controller.pairDeviceThroughBLE(
        null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onCommissioningComplete(DEVICE_ID, 50L);
    assertEquals(0, controller.getConnectionId());

    // Calling close() when connectionId is already 0 must not wipe pendingCloseConnectionId.
    controller.close();
    assertEquals(1, controller.closeBleConnectionCalls);

    controller.onCloseBleComplete(1);
    assertEquals(1, listener.closeBleCompleteCount);

    // Duplicate close callbacks for connId=1 must be dropped.
    controller.onCloseBleComplete(1);
    controller.onNotifyChipConnectionClosed(1);
    assertEquals(1, listener.closeBleCompleteCount);
    assertEquals(0, listener.notifyChipConnectionClosedCount);

    // Same when onNotifyChipConnectionClosed arrives first after onCommissioningComplete.
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    controller.onCommissioningComplete(DEVICE_ID, 50L);
    assertEquals(0, controller.getConnectionId());

    controller.onNotifyChipConnectionClosed(2);
    assertEquals(1, listener.notifyChipConnectionClosedCount);

    controller.onNotifyChipConnectionClosed(2);
    controller.onCloseBleComplete(2);
    assertEquals(1, listener.notifyChipConnectionClosedCount);
    assertEquals(1, listener.closeBleCompleteCount);
  }

  @Test
  public void close_passesGenerationAndFencesPausedPairAndEstablishPase() {
    // Simulate close() winning between acquireBleConnection() and native StackLock entry for
    // pairDeviceThroughBLE(): close() closes generation 1, so native pairDeviceThroughBLE(gen=1)
    // throws CHIP_ERROR_CANCELLED and leaves connectionId cleared while gen=2 succeeds.
    controller.onPairDeviceAction =
        () -> {
          controller.close();
          assertEquals(0, controller.getConnectionId());
        };
    try {
      controller.pairDeviceThroughBLE(
          null, 1, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(0x74L, expected.errorCode);
    }
    assertEquals(0, controller.getConnectionId());
    assertEquals(Arrays.asList(1L), controller.pairBleGenerations);
    assertEquals(Arrays.asList(1L), controller.closedGenerations);

    // Subsequent attempt gets generation 2 (> closedGeneration 1) and succeeds.
    controller.pairDeviceThroughBLE(
        null, 2, DEVICE_ID, SETUP_PIN_CODE, emptyCommissionParameters());
    assertEquals(2, controller.getConnectionId());
    assertEquals(Arrays.asList(1L, 2L), controller.pairBleGenerations);
    controller.onCommissioningComplete(DEVICE_ID, 0L);

    // Same race for establishPaseConnection(): close() wins before native entry for generation 3.
    controller.onEstablishPaseAction =
        () -> {
          controller.close();
          assertEquals(0, controller.getConnectionId());
        };
    try {
      controller.establishPaseConnection(DEVICE_ID, 3, SETUP_PIN_CODE);
      fail("Expected ChipDeviceControllerException");
    } catch (ChipDeviceControllerException expected) {
      assertEquals(0x74L, expected.errorCode);
    }
    assertEquals(0, controller.getConnectionId());
    assertEquals(Arrays.asList(3L), controller.establishPaseGenerations);
    assertEquals(Arrays.asList(1L, 3L), controller.closedGenerations);

    // Generation 4 (> closedGeneration 3) succeeds.
    controller.establishPaseConnection(DEVICE_ID, 4, SETUP_PIN_CODE);
    assertEquals(4, controller.getConnectionId());
    assertEquals(Arrays.asList(3L, 4L), controller.establishPaseGenerations);
  }

  @Test
  public void nativeJni_closeBleConnectionFencesClosedGeneration() {
    ChipDeviceController nativeController =
        new ChipDeviceController(
            ControllerParams.newBuilder().setControllerVendorId(0xFFF4).build());
    try {
      long ptr = nativeController.getDeviceControllerPtr();
      assertTrue(ptr != 0L);

      // Mark generation 1 closed in native AndroidDeviceControllerWrapper.
      nativeController.closeBleConnection(ptr, 1L);

      // A paused pairDeviceThroughBLE for generation 1 must fail with CHIP_ERROR_CANCELLED (0x74).
      try {
        nativeController.pairDeviceThroughBLE(
            ptr, DEVICE_ID, 1, SETUP_PIN_CODE, null, null, null, 1L);
        fail("Expected ChipDeviceControllerException");
      } catch (ChipDeviceControllerException expected) {
        assertEquals(0x74L, expected.errorCode);
      }

      // A paused establishPaseConnection for generation 1 must also fail with CHIP_ERROR_CANCELLED.
      try {
        nativeController.establishPaseConnection(ptr, DEVICE_ID, 1, SETUP_PIN_CODE, 1L);
        fail("Expected ChipDeviceControllerException");
      } catch (ChipDeviceControllerException expected) {
        assertEquals(0x74L, expected.errorCode);
      }

      // Generation 2 is newer than closed generation 1 and must NOT fail with CHIP_ERROR_CANCELLED
      // (use invalid pincode so native returns CHIP_ERROR_INVALID_ARGUMENT 0x2f right after fence).
      try {
        nativeController.establishPaseConnection(ptr, DEVICE_ID, 2, -1L, 2L);
        fail("Expected ChipDeviceControllerException");
      } catch (ChipDeviceControllerException expected) {
        assertEquals(0x2fL, expected.errorCode);
      }

      // If close() runs during ApplyNetworkCredentials (while StackLock is unlocked), the second
      // fence check before Controller()->PairDevice() must reject generation 2 with CANCELLED.
      NetworkCredentials closingCredentials =
          new NetworkCredentials() {
            @Override
            public WiFiCredentials getWiFiCredentials() {
              nativeController.closeBleConnection(ptr, 2L);
              return null;
            }
          };
      try {
        nativeController.pairDeviceThroughBLE(
            ptr, DEVICE_ID, 2, SETUP_PIN_CODE, null, closingCredentials, null, 2L);
        fail("Expected ChipDeviceControllerException");
      } catch (ChipDeviceControllerException expected) {
        assertEquals(0x74L, expected.errorCode);
      }
    } finally {
      nativeController.shutdownCommissioning();
    }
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
    final List<Long> pairBleGenerations = new ArrayList<>();
    final List<Integer> establishPaseCalls = new ArrayList<>();
    final List<Long> establishPaseGenerations = new ArrayList<>();
    final List<Long> closedGenerations = new ArrayList<>();
    long closedBleGeneration = 0L;
    int closeBleConnectionCalls = 0;
    boolean throwOnPairDevice = false;
    boolean throwOnEstablishPase = false;
    boolean throwOnStopDevicePairing = false;
    boolean stopDevicePairingReturnsBle = false;
    boolean throwOnCloseBleConnection = false;
    boolean throwOnShutdownCommissioning = false;
    Runnable onPairDeviceAction = null;
    Runnable onEstablishPaseAction = null;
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
        @Nullable ICDRegistrationInfo icdRegistrationInfo,
        long bleAttemptGeneration) {
      pairBleCalls.add(connectionId);
      pairBleGenerations.add(bleAttemptGeneration);
      if (onPairDeviceAction != null) {
        Runnable action = onPairDeviceAction;
        onPairDeviceAction = null;
        action.run();
      }
      if (bleAttemptGeneration > 0 && bleAttemptGeneration <= closedBleGeneration) {
        throw new ChipDeviceControllerException(0x74L, "Cancelled");
      }
      if (throwOnPairDevice) {
        throw new ChipDeviceControllerException(11L, "No memory");
      }
    }

    @Override
    void establishPaseConnection(
        long deviceControllerPtr,
        long deviceId,
        int connId,
        long setupPincode,
        long bleAttemptGeneration) {
      establishPaseCalls.add(connId);
      establishPaseGenerations.add(bleAttemptGeneration);
      if (onEstablishPaseAction != null) {
        Runnable action = onEstablishPaseAction;
        onEstablishPaseAction = null;
        action.run();
      }
      if (bleAttemptGeneration > 0 && bleAttemptGeneration <= closedBleGeneration) {
        throw new ChipDeviceControllerException(0x74L, "Cancelled");
      }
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
    void closeBleConnection(long deviceControllerPtr, long closedGeneration) {
      closeBleConnectionCalls++;
      closedGenerations.add(closedGeneration);
      if (closedGeneration > closedBleGeneration) {
        closedBleGeneration = closedGeneration;
      }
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
