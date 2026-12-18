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
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import chip.devicecontroller.model.ChipAttributePath;
import chip.devicecontroller.model.ChipEventPath;
import chip.devicecontroller.model.NodeState;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import java.util.concurrent.locks.ReentrantLock;
import javax.annotation.Nonnull;
import javax.annotation.Nullable;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.JUnit4;

@RunWith(JUnit4.class)
public final class ReportCallbackJniTest {
  private static final long TIMEOUT_SECONDS = 5L;

  private static void invokeNoArg(ReportCallbackJni target, String methodName) throws Exception {
    Method method = ReportCallbackJni.class.getDeclaredMethod(methodName);
    method.setAccessible(true);
    method.invoke(target);
  }

  private static NodeState invokeGetNodeState(ReportCallbackJni target) throws Exception {
    Method method = ReportCallbackJni.class.getDeclaredMethod("getNodeState");
    method.setAccessible(true);
    return (NodeState) method.invoke(target);
  }

  private static void invokeOnSubscriptionEstablished(ReportCallbackJni target, long subscriptionId)
      throws Exception {
    Method method =
        ReportCallbackJni.class.getDeclaredMethod("onSubscriptionEstablished", long.class);
    method.setAccessible(true);
    method.invoke(target, subscriptionId);
  }

  private static void invokeOnResubscriptionAttempt(
      ReportCallbackJni target, long terminationCause, long nextResubscribeIntervalMsec)
      throws Exception {
    Method method =
        ReportCallbackJni.class.getDeclaredMethod(
            "onResubscriptionAttempt", long.class, long.class);
    method.setAccessible(true);
    method.invoke(target, terminationCause, nextResubscribeIntervalMsec);
  }

  private static void invokeOnError(
      ReportCallbackJni target,
      boolean isAttributePath,
      int attributeEndpointId,
      long attributeClusterId,
      long attributeId,
      boolean isEventPath,
      int eventEndpointId,
      long eventClusterId,
      long eventId,
      Exception e)
      throws Exception {
    Method method =
        ReportCallbackJni.class.getDeclaredMethod(
            "onError",
            boolean.class,
            int.class,
            long.class,
            long.class,
            boolean.class,
            int.class,
            long.class,
            long.class,
            Exception.class);
    method.setAccessible(true);
    method.invoke(
        target,
        isAttributePath,
        attributeEndpointId,
        attributeClusterId,
        attributeId,
        isEventPath,
        eventEndpointId,
        eventClusterId,
        eventId,
        e);
  }

  @Test
  public void dispatchesCallbacksOffCallerThreadInStrictFifoOrder() throws Exception {
    Thread callerThread = Thread.currentThread();
    List<String> events = Collections.synchronizedList(new ArrayList<>());
    List<NodeState> receivedNodeStates = Collections.synchronizedList(new ArrayList<>());
    List<Thread> callbackThreads = Collections.synchronizedList(new ArrayList<>());
    CountDownLatch doneLatch = new CountDownLatch(1);

    ReportCallbackJni jni =
        new ReportCallbackJni(
            subscriptionId -> {
              callbackThreads.add(Thread.currentThread());
              events.add("established:" + subscriptionId);
            },
            new ReportCallback() {
              @Override
              public void onError(
                  @Nullable ChipAttributePath attributePath,
                  @Nullable ChipEventPath eventPath,
                  @Nonnull Exception e) {
                callbackThreads.add(Thread.currentThread());
                events.add("error:" + e.getMessage());
              }

              @Override
              public void onReport(NodeState nodeState) {
                callbackThreads.add(Thread.currentThread());
                receivedNodeStates.add(nodeState);
                events.add("report:" + receivedNodeStates.size());
              }

              @Override
              public void onDone() {
                callbackThreads.add(Thread.currentThread());
                events.add("done");
                doneLatch.countDown();
              }
            },
            (terminationCause, nextIntervalMs) -> {
              callbackThreads.add(Thread.currentThread());
              events.add("resub:" + terminationCause + ":" + nextIntervalMs);
            },
            /* initNative= */ false);

    invokeNoArg(jni, "onReportBegin");
    NodeState firstState = invokeGetNodeState(jni);
    assertNotNull(firstState);
    invokeNoArg(jni, "onReportEnd");
    assertNull(invokeGetNodeState(jni));

    invokeNoArg(jni, "onReportBegin");
    NodeState secondState = invokeGetNodeState(jni);
    assertNotNull(secondState);
    assertNotSame(firstState, secondState);
    invokeNoArg(jni, "onReportEnd");

    invokeOnSubscriptionEstablished(jni, 42L);
    invokeOnResubscriptionAttempt(jni, 7L, 500L);
    invokeOnError(jni, false, 0, 0L, 0L, false, 0, 0L, 0L, new IllegalStateException("boom"));
    invokeNoArg(jni, "onDone");

    assertTrue(doneLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
    assertEquals(
        Arrays.asList(
            "report:1", "report:2", "established:42", "resub:7:500", "error:boom", "done"),
        events);
    assertEquals(2, receivedNodeStates.size());
    assertSame(firstState, receivedNodeStates.get(0));
    assertSame(secondState, receivedNodeStates.get(1));
    for (Thread callbackThread : callbackThreads) {
      assertNotSame(callerThread, callbackThread);
      assertTrue(callbackThread.isDaemon());
    }
  }

  @Test
  public void reentrantLockAcquisitionInsideCallbackDoesNotDeadlock() throws Exception {
    ReentrantLock simulatedStackLock = new ReentrantLock();
    CountDownLatch lockAcquiredInCallback = new CountDownLatch(1);
    CountDownLatch doneLatch = new CountDownLatch(1);

    ReportCallbackJni jni =
        new ReportCallbackJni(
            null,
            new ReportCallback() {
              @Override
              public void onError(
                  @Nullable ChipAttributePath attributePath,
                  @Nullable ChipEventPath eventPath,
                  @Nonnull Exception e) {
                throw new AssertionError("Unexpected onError", e);
              }

              @Override
              public void onReport(NodeState nodeState) {
                simulatedStackLock.lock();
                try {
                  lockAcquiredInCallback.countDown();
                } finally {
                  simulatedStackLock.unlock();
                }
              }

              @Override
              public void onDone() {
                doneLatch.countDown();
              }
            },
            null,
            /* initNative= */ false);

    // Simulate holding DeviceLayer::StackLock across the entire JNI callback sequence.
    simulatedStackLock.lock();
    try {
      invokeNoArg(jni, "onReportBegin");
      invokeNoArg(jni, "onReportEnd");
      invokeNoArg(jni, "onDone");
    } finally {
      simulatedStackLock.unlock();
    }

    assertTrue(lockAcquiredInCallback.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
    assertTrue(doneLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
  }

  @Test
  public void blockedCallbackOnOneInstanceDoesNotBlockOtherInstances() throws Exception {
    CountDownLatch firstEntered = new CountDownLatch(1);
    CountDownLatch releaseFirst = new CountDownLatch(1);
    CountDownLatch secondCompleted = new CountDownLatch(1);

    ReportCallbackJni first =
        new ReportCallbackJni(
            null,
            new ReportCallback() {
              @Override
              public void onError(
                  @Nullable ChipAttributePath attributePath,
                  @Nullable ChipEventPath eventPath,
                  @Nonnull Exception e) {
                throw new AssertionError("Unexpected onError", e);
              }

              @Override
              public void onReport(NodeState nodeState) {
                firstEntered.countDown();
                try {
                  releaseFirst.await(TIMEOUT_SECONDS, TimeUnit.SECONDS);
                } catch (InterruptedException ex) {
                  Thread.currentThread().interrupt();
                }
              }
            },
            null,
            /* initNative= */ false);

    ReportCallbackJni second =
        new ReportCallbackJni(
            null,
            new ReportCallback() {
              @Override
              public void onError(
                  @Nullable ChipAttributePath attributePath,
                  @Nullable ChipEventPath eventPath,
                  @Nonnull Exception e) {
                throw new AssertionError("Unexpected onError", e);
              }

              @Override
              public void onReport(NodeState nodeState) {
                secondCompleted.countDown();
              }
            },
            null,
            /* initNative= */ false);

    try {
      invokeNoArg(first, "onReportBegin");
      invokeNoArg(first, "onReportEnd");
      assertTrue(firstEntered.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));

      invokeNoArg(second, "onReportBegin");
      invokeNoArg(second, "onReportEnd");
      assertTrue(secondCompleted.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
    } finally {
      releaseFirst.countDown();
    }
  }

  @Test
  public void exceptionInEarlierCallbackDoesNotWedgeSubsequentCallbacks() throws Exception {
    CountDownLatch uncaughtLatch = new CountDownLatch(1);
    CountDownLatch doneLatch = new CountDownLatch(1);
    AtomicReference<Throwable> uncaught = new AtomicReference<>();

    ReportCallbackJni jni =
        new ReportCallbackJni(
            null,
            new ReportCallback() {
              @Override
              public void onError(
                  @Nullable ChipAttributePath attributePath,
                  @Nullable ChipEventPath eventPath,
                  @Nonnull Exception e) {
                throw new AssertionError("Unexpected onError", e);
              }

              @Override
              public void onReport(NodeState nodeState) {
                Thread.currentThread()
                    .setUncaughtExceptionHandler((thread, throwable) -> {
                      uncaught.set(throwable);
                      uncaughtLatch.countDown();
                    });
                throw new IllegalStateException("callback failure");
              }

              @Override
              public void onDone() {
                doneLatch.countDown();
              }
            },
            null,
            /* initNative= */ false);

    invokeNoArg(jni, "onReportBegin");
    invokeNoArg(jni, "onReportEnd");
    invokeNoArg(jni, "onDone");

    assertTrue(doneLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
    assertTrue(uncaughtLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
    assertTrue(uncaught.get() instanceof IllegalStateException);
  }
}
