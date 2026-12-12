/*
 *   Copyright (c) 2024 Project CHIP Authors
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
package matter.controller

import java.util.ArrayDeque
import java.util.concurrent.Executor
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.ThreadFactory
import java.util.concurrent.atomic.AtomicInteger
import matter.controller.model.AttributePath
import matter.controller.model.EventPath
import matter.controller.model.NodeState

/** JNI wrapper callback class for [ReportCallback]. */
class ReportCallbackJni
private constructor(
  subscriptionEstablishedCallback: SubscriptionEstablishedCallback?,
  reportCallback: ReportCallback,
  resubscriptionAttemptCallback: ResubscriptionAttemptCallback?,
  initNative: Boolean,
) {
  constructor(
    subscriptionEstablishedCallback: SubscriptionEstablishedCallback?,
    reportCallback: ReportCallback,
    resubscriptionAttemptCallback: ResubscriptionAttemptCallback?,
  ) : this(
    subscriptionEstablishedCallback,
    reportCallback,
    resubscriptionAttemptCallback,
    initNative = true,
  )

  private val wrappedSubscriptionEstablishedCallback: SubscriptionEstablishedCallback? =
    subscriptionEstablishedCallback
  private val wrappedResubscriptionAttemptCallback: ResubscriptionAttemptCallback? =
    resubscriptionAttemptCallback

  private val wrappedReportCallback: ReportCallback = reportCallback
  private val callbackExecutor: Executor = SerialExecutor(CALLBACK_EXECUTOR)
  private var callbackHandle: Long =
    if (initNative) {
      newCallback(subscriptionEstablishedCallback, resubscriptionAttemptCallback)
    } else {
      0L
    }

  private var nodeState: NodeState? = null

  private external fun newCallback(
    subscriptionEstablishedCallback: SubscriptionEstablishedCallback?,
    resubscriptionAttemptCallback: ResubscriptionAttemptCallback?,
  ): Long

  private external fun deleteCallback(callbackHandle: Long)

  fun getJniHandle(): Long {
    return callbackHandle
  }

  // Called from native code only, which ignores access modifiers.
  private fun onReportBegin() {
    nodeState = NodeState()
  }

  private fun onReportEnd() {
    val completedNodeState = nodeState
    nodeState = null
    if (completedNodeState != null) {
      callbackExecutor.execute { wrappedReportCallback.onReport(completedNodeState) }
    }
  }

  private fun getNodeState(): NodeState? {
    return nodeState
  }

  private fun onSubscriptionEstablished(subscriptionId: Long) {
    val callback = wrappedSubscriptionEstablishedCallback ?: return
    callbackExecutor.execute { callback.onSubscriptionEstablished(subscriptionId) }
  }

  private fun onResubscriptionAttempt(terminationCause: Long, nextResubscribeIntervalMsec: Long) {
    val callback = wrappedResubscriptionAttemptCallback ?: return
    callbackExecutor.execute {
      callback.onResubscriptionAttempt(terminationCause, nextResubscribeIntervalMsec)
    }
  }

  private fun onError(
    isAttributePath: Boolean,
    attributeEndpointId: Int,
    attributeClusterId: Long,
    attributeId: Long,
    isEventPath: Boolean,
    eventEndpointId: Int,
    eventClusterId: Long,
    eventId: Long,
    e: Exception,
  ) {
    val attributePath =
      if (isAttributePath) {
        AttributePath(
          attributeEndpointId.toUShort(),
          attributeClusterId.toUInt(),
          attributeId.toUInt(),
        )
      } else {
        null
      }
    val eventPath =
      if (isEventPath) {
        EventPath(eventEndpointId.toUShort(), eventClusterId.toUInt(), eventId.toUInt())
      } else {
        null
      }
    callbackExecutor.execute { wrappedReportCallback.onError(attributePath, eventPath, e) }
  }

  private fun onDone() {
    callbackExecutor.execute { wrappedReportCallback.onDone() }
  }

  // TODO(#8578): Replace finalizer with PhantomReference.
  @Suppress("deprecation")
  @Throws(Throwable::class)
  protected fun finalize() {
    if (callbackHandle != 0L) {
      deleteCallback(callbackHandle)
      callbackHandle = 0
    }
  }

  private class SerialExecutor(private val executor: Executor) : Executor {
    private val tasks = ArrayDeque<Runnable>()
    private var active: Runnable? = null

    @Synchronized
    override fun execute(command: Runnable) {
      tasks.offer(
        Runnable {
          try {
            command.run()
          } finally {
            scheduleNext()
          }
        }
      )
      if (active == null) {
        scheduleNext()
      }
    }

    @Synchronized
    private fun scheduleNext() {
      val next = tasks.poll()
      active = next
      if (next != null) {
        var submitted = false
        try {
          executor.execute(next)
          submitted = true
        } finally {
          if (!submitted) {
            active = null
          }
        }
      }
    }
  }

  companion object {
    private const val INITIAL_THREAD_NUMBER = 1

    private val CALLBACK_EXECUTOR: ExecutorService =
      Executors.newCachedThreadPool(
        object : ThreadFactory {
          private val threadNumber = AtomicInteger(INITIAL_THREAD_NUMBER)

          override fun newThread(runnable: Runnable): Thread {
            val thread = Thread(runnable, "MatterReportCallback-${threadNumber.getAndIncrement()}")
            thread.isDaemon = true
            return thread
          }
        }
      )
  }
}
