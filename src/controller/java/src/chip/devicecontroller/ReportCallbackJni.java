/*
 *   Copyright (c) 2022 Project CHIP Authors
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
package chip.devicecontroller;

import chip.devicecontroller.model.ChipAttributePath;
import chip.devicecontroller.model.ChipEventPath;
import chip.devicecontroller.model.NodeState;
import java.util.ArrayDeque;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.atomic.AtomicInteger;
import javax.annotation.Nullable;

/** JNI wrapper callback class for {@link ReportCallback}. */
public class ReportCallbackJni {
  private static final ExecutorService CALLBACK_EXECUTOR =
      Executors.newCachedThreadPool(
          new ThreadFactory() {
            private final AtomicInteger threadNumber = new AtomicInteger(1);

            @Override
            public Thread newThread(Runnable runnable) {
              Thread thread =
                  new Thread(runnable, "MatterReportCallback-" + threadNumber.getAndIncrement());
              thread.setDaemon(true);
              return thread;
            }
          });

  private static final class SerialExecutor implements Executor {
    private final ArrayDeque<Runnable> tasks = new ArrayDeque<>();
    private final Executor executor;
    @Nullable private Runnable active;

    SerialExecutor(Executor executor) {
      this.executor = executor;
    }

    @Override
    public synchronized void execute(Runnable command) {
      tasks.offer(() -> {
        try {
          command.run();
        } finally {
          scheduleNext();
        }
      });
      if (active == null) {
        scheduleNext();
      }
    }

    private synchronized void scheduleNext() {
      active = tasks.poll();
      if (active != null) {
        boolean submitted = false;
        try {
          executor.execute(active);
          submitted = true;
        } finally {
          if (!submitted) {
            active = null;
          }
        }
      }
    }
  }

  @Nullable private SubscriptionEstablishedCallback wrappedSubscriptionEstablishedCallback;
  @Nullable private ResubscriptionAttemptCallback wrappedResubscriptionAttemptCallback;
  private ReportCallback wrappedReportCallback;
  private final Executor callbackExecutor;
  private long callbackHandle;
  @Nullable private NodeState nodeState;

  public ReportCallbackJni(
      @Nullable SubscriptionEstablishedCallback subscriptionEstablishedCallback,
      ReportCallback reportCallback,
      @Nullable ResubscriptionAttemptCallback resubscriptionAttemptCallback) {
    this(
        subscriptionEstablishedCallback,
        reportCallback,
        resubscriptionAttemptCallback,
        /* initNative= */ true);
  }

  // Package-private constructor for JVM unit tests without loading libCHIPController.so.
  ReportCallbackJni(
      @Nullable SubscriptionEstablishedCallback subscriptionEstablishedCallback,
      ReportCallback reportCallback,
      @Nullable ResubscriptionAttemptCallback resubscriptionAttemptCallback,
      boolean initNative) {
    this.wrappedSubscriptionEstablishedCallback = subscriptionEstablishedCallback;
    this.wrappedReportCallback = reportCallback;
    this.wrappedResubscriptionAttemptCallback = resubscriptionAttemptCallback;
    this.callbackExecutor = new SerialExecutor(CALLBACK_EXECUTOR);
    this.callbackHandle =
        initNative
            ? newCallback(subscriptionEstablishedCallback, resubscriptionAttemptCallback)
            : 0;
  }

  long getCallbackHandle() {
    return callbackHandle;
  }

  private native long newCallback(
      @Nullable SubscriptionEstablishedCallback subscriptionEstablishedCallback,
      @Nullable ResubscriptionAttemptCallback resubscriptionAttemptCallback);

  private native void deleteCallback(long callbackHandle);

  // Called from native code only, which ignores access modifiers.
  private void onReportBegin() {
    nodeState = new NodeState();
  }

  private void onReportEnd() {
    NodeState completedNodeState = nodeState;
    nodeState = null;
    if (completedNodeState != null) {
      callbackExecutor.execute(() -> wrappedReportCallback.onReport(completedNodeState));
    }
  }

  private NodeState getNodeState() {
    return nodeState;
  }

  private void onSubscriptionEstablished(long subscriptionId) {
    SubscriptionEstablishedCallback callback = wrappedSubscriptionEstablishedCallback;
    if (callback != null) {
      callbackExecutor.execute(() -> callback.onSubscriptionEstablished(subscriptionId));
    }
  }

  private void onResubscriptionAttempt(long terminationCause, long nextResubscribeIntervalMsec) {
    ResubscriptionAttemptCallback callback = wrappedResubscriptionAttemptCallback;
    if (callback != null) {
      callbackExecutor.execute(
          () -> callback.onResubscriptionAttempt(terminationCause, nextResubscribeIntervalMsec));
    }
  }

  private void onError(
      boolean isAttributePath,
      int attributeEndpointId,
      long attributeClusterId,
      long attributeId,
      boolean isEventPath,
      int eventEndpointId,
      long eventClusterId,
      long eventId,
      Exception e) {
    ChipAttributePath attributePath =
        isAttributePath
            ? ChipAttributePath.newInstance(attributeEndpointId, attributeClusterId, attributeId)
            : null;
    ChipEventPath eventPath =
        isEventPath ? ChipEventPath.newInstance(eventEndpointId, eventClusterId, eventId) : null;
    callbackExecutor.execute(() -> wrappedReportCallback.onError(attributePath, eventPath, e));
  }

  private void onDone() {
    callbackExecutor.execute(() -> wrappedReportCallback.onDone());
  }

  // TODO(#8578): Replace finalizer with PhantomReference.
  @SuppressWarnings("deprecation")
  protected void finalize() throws Throwable {
    super.finalize();

    if (callbackHandle != 0) {
      deleteCallback(callbackHandle);
      callbackHandle = 0;
    }
  }
}
