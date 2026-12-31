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
package matter.controller

import com.google.common.truth.Truth.assertThat
import java.util.Collections
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicReference
import java.util.concurrent.locks.ReentrantLock
import matter.controller.model.AttributePath
import matter.controller.model.EventPath
import matter.controller.model.NodeState
import org.junit.Test
import org.junit.runner.RunWith
import org.junit.runners.JUnit4

@RunWith(JUnit4::class)
class ReportCallbackJniTest {
  private fun newTestCallbackJni(
    subscriptionEstablishedCallback: SubscriptionEstablishedCallback?,
    reportCallback: ReportCallback,
    resubscriptionAttemptCallback: ResubscriptionAttemptCallback?,
  ): ReportCallbackJni {
    val ctor =
      ReportCallbackJni::class
        .java
        .getDeclaredConstructor(
          SubscriptionEstablishedCallback::class.java,
          ReportCallback::class.java,
          ResubscriptionAttemptCallback::class.java,
          Boolean::class.javaPrimitiveType,
        )
    ctor.isAccessible = true
    return ctor.newInstance(
      subscriptionEstablishedCallback,
      reportCallback,
      resubscriptionAttemptCallback,
      false,
    )
  }

  private fun invokeNoArg(target: ReportCallbackJni, methodName: String) {
    val method = ReportCallbackJni::class.java.getDeclaredMethod(methodName)
    method.isAccessible = true
    method.invoke(target)
  }

  private fun invokeGetNodeState(target: ReportCallbackJni): NodeState? {
    val method = ReportCallbackJni::class.java.getDeclaredMethod("getNodeState")
    method.isAccessible = true
    return method.invoke(target) as NodeState?
  }

  private fun invokeOnSubscriptionEstablished(target: ReportCallbackJni, subscriptionId: Long) {
    val method =
      ReportCallbackJni::class
        .java
        .getDeclaredMethod("onSubscriptionEstablished", Long::class.javaPrimitiveType)
    method.isAccessible = true
    method.invoke(target, subscriptionId)
  }

  private fun invokeOnResubscriptionAttempt(
    target: ReportCallbackJni,
    terminationCause: Long,
    nextIntervalMs: Long,
  ) {
    val method =
      ReportCallbackJni::class
        .java
        .getDeclaredMethod(
          "onResubscriptionAttempt",
          Long::class.javaPrimitiveType,
          Long::class.javaPrimitiveType,
        )
    method.isAccessible = true
    method.invoke(target, terminationCause, nextIntervalMs)
  }

  private fun invokeOnError(target: ReportCallbackJni, exception: Exception) {
    val method =
      ReportCallbackJni::class
        .java
        .getDeclaredMethod(
          "onError",
          Boolean::class.javaPrimitiveType,
          Int::class.javaPrimitiveType,
          Long::class.javaPrimitiveType,
          Long::class.javaPrimitiveType,
          Boolean::class.javaPrimitiveType,
          Int::class.javaPrimitiveType,
          Long::class.javaPrimitiveType,
          Long::class.javaPrimitiveType,
          Exception::class.java,
        )
    method.isAccessible = true
    method.invoke(
      target,
      false,
      ZERO_INT,
      ZERO_LONG,
      ZERO_LONG,
      false,
      ZERO_INT,
      ZERO_LONG,
      ZERO_LONG,
      exception,
    )
  }

  @Test
  fun dispatchesCallbacksOffCallerThreadInStrictFifoOrder() {
    val callerThread = Thread.currentThread()
    val events = Collections.synchronizedList(mutableListOf<String>())
    val receivedStates = Collections.synchronizedList(mutableListOf<NodeState>())
    val callbackThreads = Collections.synchronizedList(mutableListOf<Thread>())
    val doneLatch = CountDownLatch(LATCH_COUNT_ONE)

    val jni =
      newTestCallbackJni(
        SubscriptionEstablishedCallback { subscriptionId ->
          callbackThreads.add(Thread.currentThread())
          events.add("established:$subscriptionId")
        },
        object : ReportCallback {
          override fun onError(attributePath: AttributePath?, eventPath: EventPath?, e: Exception) {
            callbackThreads.add(Thread.currentThread())
            events.add("error:${e.message}")
          }

          override fun onReport(nodeState: NodeState) {
            callbackThreads.add(Thread.currentThread())
            receivedStates.add(nodeState)
            events.add("report:${receivedStates.size}")
          }

          override fun onDone() {
            callbackThreads.add(Thread.currentThread())
            events.add("done")
            doneLatch.countDown()
          }
        },
        ResubscriptionAttemptCallback { terminationCause, nextIntervalMs ->
          callbackThreads.add(Thread.currentThread())
          events.add("resub:$terminationCause:$nextIntervalMs")
        },
      )

    invokeNoArg(jni, "onReportBegin")
    val firstState = invokeGetNodeState(jni)
    assertThat(firstState).isNotNull()
    invokeNoArg(jni, "onReportEnd")
    assertThat(invokeGetNodeState(jni)).isNull()

    invokeNoArg(jni, "onReportBegin")
    val secondState = invokeGetNodeState(jni)
    assertThat(secondState).isNotNull()
    assertThat(secondState).isNotSameInstanceAs(firstState)
    invokeNoArg(jni, "onReportEnd")

    invokeOnSubscriptionEstablished(jni, TEST_SUBSCRIPTION_ID)
    invokeOnResubscriptionAttempt(jni, TEST_TERMINATION_CAUSE, TEST_RESUB_INTERVAL_MS)
    invokeOnError(jni, IllegalStateException("boom"))
    invokeNoArg(jni, "onDone")

    assertThat(doneLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()
    assertThat(events)
      .containsExactly(
        "report:1",
        "report:2",
        "established:$TEST_SUBSCRIPTION_ID",
        "resub:$TEST_TERMINATION_CAUSE:$TEST_RESUB_INTERVAL_MS",
        "error:boom",
        "done",
      )
      .inOrder()
    assertThat(receivedStates).containsExactly(firstState, secondState).inOrder()
    for (callbackThread in callbackThreads) {
      assertThat(callbackThread).isNotSameInstanceAs(callerThread)
      assertThat(callbackThread.isDaemon).isTrue()
    }
  }

  @Test
  fun reentrantLockAcquisitionInsideCallbackDoesNotDeadlock() {
    val simulatedStackLock = ReentrantLock()
    val lockAcquired = CountDownLatch(LATCH_COUNT_ONE)
    val doneLatch = CountDownLatch(LATCH_COUNT_ONE)

    val jni =
      newTestCallbackJni(
        null,
        object : ReportCallback {
          override fun onError(attributePath: AttributePath?, eventPath: EventPath?, e: Exception) {
            throw AssertionError("Unexpected onError", e)
          }

          override fun onReport(nodeState: NodeState) {
            simulatedStackLock.lock()
            try {
              lockAcquired.countDown()
            } finally {
              simulatedStackLock.unlock()
            }
          }

          override fun onDone() {
            doneLatch.countDown()
          }
        },
        null,
      )

    simulatedStackLock.lock()
    try {
      invokeNoArg(jni, "onReportBegin")
      invokeNoArg(jni, "onReportEnd")
      invokeNoArg(jni, "onDone")
    } finally {
      simulatedStackLock.unlock()
    }

    assertThat(lockAcquired.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()
    assertThat(doneLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()
  }

  @Test
  fun blockedCallbackOnOneInstanceDoesNotBlockOtherInstances() {
    val firstEntered = CountDownLatch(LATCH_COUNT_ONE)
    val releaseFirst = CountDownLatch(LATCH_COUNT_ONE)
    val secondCompleted = CountDownLatch(LATCH_COUNT_ONE)

    val first =
      newTestCallbackJni(
        null,
        object : ReportCallback {
          override fun onError(attributePath: AttributePath?, eventPath: EventPath?, e: Exception) {
            throw AssertionError("Unexpected onError", e)
          }

          override fun onReport(nodeState: NodeState) {
            firstEntered.countDown()
            releaseFirst.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)
          }

          override fun onDone() {
            // Not used in this test.
          }
        },
        null,
      )

    val second =
      newTestCallbackJni(
        null,
        object : ReportCallback {
          override fun onError(attributePath: AttributePath?, eventPath: EventPath?, e: Exception) {
            throw AssertionError("Unexpected onError", e)
          }

          override fun onReport(nodeState: NodeState) {
            secondCompleted.countDown()
          }

          override fun onDone() {
            // Not used in this test.
          }
        },
        null,
      )

    try {
      invokeNoArg(first, "onReportBegin")
      invokeNoArg(first, "onReportEnd")
      assertThat(firstEntered.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()

      invokeNoArg(second, "onReportBegin")
      invokeNoArg(second, "onReportEnd")
      assertThat(secondCompleted.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()
    } finally {
      releaseFirst.countDown()
    }
  }

  @Test
  fun exceptionInEarlierCallbackDoesNotWedgeSubsequentCallbacks() {
    val uncaughtLatch = CountDownLatch(LATCH_COUNT_ONE)
    val doneLatch = CountDownLatch(LATCH_COUNT_ONE)
    val uncaught = AtomicReference<Throwable>()

    val jni =
      newTestCallbackJni(
        null,
        object : ReportCallback {
          override fun onError(attributePath: AttributePath?, eventPath: EventPath?, e: Exception) {
            throw AssertionError("Unexpected onError", e)
          }

          override fun onReport(nodeState: NodeState) {
            Thread.currentThread().setUncaughtExceptionHandler { _, throwable ->
              uncaught.set(throwable)
              uncaughtLatch.countDown()
            }
            error("callback failure")
          }

          override fun onDone() {
            doneLatch.countDown()
          }
        },
        null,
      )

    invokeNoArg(jni, "onReportBegin")
    invokeNoArg(jni, "onReportEnd")
    invokeNoArg(jni, "onDone")

    assertThat(doneLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()
    assertThat(uncaughtLatch.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)).isTrue()
    assertThat(uncaught.get()).isInstanceOf(IllegalStateException::class.java)
  }

  companion object {
    private const val TIMEOUT_SECONDS = 5L
    private const val LATCH_COUNT_ONE = 1
    private const val ZERO_INT = 0
    private const val ZERO_LONG = 0L
    private const val TEST_SUBSCRIPTION_ID = 42L
    private const val TEST_TERMINATION_CAUSE = 7L
    private const val TEST_RESUB_INTERVAL_MS = 500L
  }
}
