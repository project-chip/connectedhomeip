/*
 *   Copyright (c) 2023 Project CHIP Authors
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

package chip.platform;

import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.net.wifi.WifiManager.MulticastLock;
import android.os.Build;
import android.util.Log;
import androidx.annotation.Nullable;
import androidx.annotation.RequiresApi;
import java.net.InetAddress;
import java.util.concurrent.Executor;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.TimeUnit;
import java.util.function.BiConsumer;

class NsdServiceFinderAndResolver implements NsdManager.DiscoveryListener {
  private static final String TAG = NsdServiceFinderAndResolver.class.getSimpleName();

  interface LifecycleListener {
    void onDiscoveryEnded(NsdServiceFinderAndResolver resolver);

    void onComplete(NsdServiceFinderAndResolver resolver);
  }

  private enum State {
    IDLE,
    DISCOVERING,
    STOPPING_FOR_RESOLVE,
    WAITING_FOR_RESOLVE,
    RESOLVING,
    FINISHED
  }

  private enum FinishMode {
    CANCEL,
    TIMEOUT,
    FAIL
  }

  private static final class Teardown {
    @Nullable ScheduledFuture<?> futureToCancel;
    @Nullable NsdManager.ResolveListener listenerToStop;
    boolean stopDiscovery;
    boolean notifyCompletion;
    boolean releaseLock;
    boolean signalFree;
    boolean wakeWaiters;
  }

  private final NsdManager nsdManager;
  @Nullable private final String targetServiceName;
  private final String targetServiceType;
  private final long callbackHandle;
  private final long contextHandle;
  private final ChipMdnsCallback chipMdnsCallback;
  private final MulticastLock multicastLock;

  @Nullable
  private final NsdManagerServiceResolver.NsdManagerResolverAvailState nsdManagerResolverAvailState;

  private final long timeoutMs;
  private final Executor resolveExecutor;
  private final ScheduledExecutorService timeoutScheduler;
  private final Executor callbackExecutor;
  @Nullable private final LifecycleListener lifecycleListener;
  @Nullable private final BiConsumer<NsdManager, NsdManager.ResolveListener> resolutionStopper;

  private final Object lock = new Object();
  // Read without acquiring lock so callers holding mActiveResolversLock or availState's lock never
  // nest into lock.
  private volatile boolean finished = false;
  private volatile boolean cancelRequested = false;
  private State state = State.IDLE;
  private boolean discoveryCallReturned = false;
  private boolean stopDiscoveryCalled = false;
  private boolean discoverySlotReleased = false;
  private boolean stopResolutionCalled = false;
  private boolean multicastLockAcquired = false;
  private boolean resolverAcquired = false;
  @Nullable private NsdServiceInfo discoveredServiceInfo = null;
  @Nullable private NsdManager.ResolveListener activeResolveListener = null;
  @Nullable private ScheduledFuture<?> timeoutFuture = null;

  public NsdServiceFinderAndResolver(
      final NsdManager nsdManager,
      @Nullable final String targetServiceName,
      final String targetServiceType,
      final long callbackHandle,
      final long contextHandle,
      final ChipMdnsCallback chipMdnsCallback,
      final MulticastLock multicastLock,
      @Nullable
          final NsdManagerServiceResolver.NsdManagerResolverAvailState nsdManagerResolverAvailState,
      final long timeoutMs,
      final Executor resolveExecutor,
      final ScheduledExecutorService timeoutScheduler,
      final Executor callbackExecutor,
      @Nullable final LifecycleListener lifecycleListener,
      @Nullable final BiConsumer<NsdManager, NsdManager.ResolveListener> resolutionStopper) {
    this.nsdManager = nsdManager;
    this.targetServiceName = targetServiceName;
    this.targetServiceType = targetServiceType;
    this.callbackHandle = callbackHandle;
    this.contextHandle = contextHandle;
    this.chipMdnsCallback = chipMdnsCallback;
    this.multicastLock = multicastLock;
    this.nsdManagerResolverAvailState = nsdManagerResolverAvailState;
    this.timeoutMs = timeoutMs;
    this.resolveExecutor = resolveExecutor;
    this.timeoutScheduler = timeoutScheduler;
    this.callbackExecutor = callbackExecutor;
    this.lifecycleListener = lifecycleListener;
    this.resolutionStopper = resolutionStopper;
  }

  @Nullable
  static BiConsumer<NsdManager, NsdManager.ResolveListener> defaultResolutionStopper() {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
      return Api34Impl::stopServiceResolution;
    }
    return null;
  }

  boolean isCancelledOrFinished() {
    return finished || cancelRequested;
  }

  void requestCancel() {
    cancelRequested = true;
  }

  void failToStart() {
    finish(FinishMode.FAIL);
  }

  void armTimeout() {
    synchronized (lock) {
      if (state != State.IDLE || cancelRequested || timeoutFuture != null) {
        return;
      }
    }

    ScheduledFuture<?> scheduled;
    try {
      scheduled = timeoutScheduler.schedule(this::onTimeout, timeoutMs, TimeUnit.MILLISECONDS);
    } catch (RejectedExecutionException e) {
      boolean shouldRollback = false;
      synchronized (lock) {
        if (state == State.IDLE && !cancelRequested) {
          state = State.FINISHED;
          finished = true;
          discoverySlotReleased = true;
          shouldRollback = true;
        }
      }
      if (shouldRollback) {
        throw e;
      }
      return;
    }

    boolean cancelScheduled = false;
    synchronized (lock) {
      if (state == State.FINISHED || cancelRequested || timeoutFuture != null) {
        cancelScheduled = true;
      } else {
        timeoutFuture = scheduled;
      }
    }
    if (cancelScheduled && scheduled != null) {
      scheduled.cancel(false);
    }
  }

  public void start() {
    boolean cancelledBeforeStart = false;
    ScheduledFuture<?> existingTimeoutFuture = null;
    synchronized (lock) {
      if (state != State.IDLE) {
        return;
      }
      if (cancelRequested) {
        cancelledBeforeStart = true;
      } else {
        existingTimeoutFuture = timeoutFuture;
      }
    }
    if (cancelledBeforeStart) {
      cancel();
      return;
    }
    if (existingTimeoutFuture != null
        && existingTimeoutFuture.getDelay(TimeUnit.NANOSECONDS) <= 0L) {
      onTimeout();
      return;
    }

    synchronized (lock) {
      if (state != State.IDLE) {
        return;
      }
      if (cancelRequested) {
        cancelledBeforeStart = true;
      } else {
        state = State.DISCOVERING;
      }
    }
    if (cancelledBeforeStart) {
      cancel();
      return;
    }

    try {
      multicastLock.acquire();
    } catch (RuntimeException e) {
      failStart("Failed to acquire multicast lock for '", e);
      return;
    }

    boolean releaseAcquiredLock = false;
    boolean needsTimeoutSchedule = false;
    synchronized (lock) {
      if (state == State.FINISHED || cancelRequested) {
        releaseAcquiredLock = true;
      } else {
        multicastLockAcquired = true;
        needsTimeoutSchedule = (timeoutFuture == null);
      }
    }
    if (releaseAcquiredLock) {
      releaseMulticastLockSafely();
      if (cancelRequested) {
        cancel();
      }
      return;
    }

    if (needsTimeoutSchedule) {
      ScheduledFuture<?> scheduled;
      try {
        scheduled = timeoutScheduler.schedule(this::onTimeout, timeoutMs, TimeUnit.MILLISECONDS);
      } catch (RuntimeException e) {
        failStart("Failed to schedule discovery timeout for '", e);
        return;
      }

      boolean cancelScheduled = false;
      boolean abortStart = false;
      synchronized (lock) {
        if (state == State.FINISHED || cancelRequested) {
          cancelScheduled = true;
          abortStart = true;
        } else if (timeoutFuture != null) {
          cancelScheduled = true;
        } else {
          timeoutFuture = scheduled;
        }
      }
      if (cancelScheduled && scheduled != null) {
        scheduled.cancel(false);
      }
      if (abortStart) {
        if (cancelRequested) {
          cancel();
        }
        return;
      }
    }

    try {
      this.nsdManager.discoverServices(targetServiceType, NsdManager.PROTOCOL_DNS_SD, this);
    } catch (RuntimeException e) {
      failStart("Failed to start service discovery for '", e);
      return;
    }

    stopDiscoveryIfPending(/* markCallReturned= */ true);
  }

  private void failStart(String messagePrefix, RuntimeException e) {
    Log.e(TAG, messagePrefix + targetServiceName + "' type '" + targetServiceType + "'", e);
    synchronized (lock) {
      stopDiscoveryCalled = true;
    }
    finish(FinishMode.FAIL);
  }

  public void cancel() {
    finish(FinishMode.CANCEL);
  }

  private void onTimeout() {
    State currentState;
    synchronized (lock) {
      if (state == State.FINISHED && !resolverAcquired) {
        return;
      }
      currentState = state;
    }

    if (currentState == State.FINISHED) {
      Log.w(TAG, "Timed out waiting for cancelled resolution to finish after " + timeoutMs + " ms");
    } else if (currentState == State.RESOLVING || currentState == State.WAITING_FOR_RESOLVE) {
      Log.d(TAG, "Service resolution timed out after " + timeoutMs + " ms");
    } else {
      Log.d(TAG, "Service discovery timed out after " + timeoutMs + " ms");
    }

    finish(FinishMode.TIMEOUT);
  }

  @Override
  public void onServiceFound(NsdServiceInfo service) {
    boolean stopDiscoveryNow = false;
    synchronized (lock) {
      if (state != State.DISCOVERING || cancelRequested) {
        return;
      }
      if (service == null
          || targetServiceName == null
          || !targetServiceName.equalsIgnoreCase(service.getServiceName())) {
        Log.d(
            TAG, "onServiceFound: found service not a target for resolution, ignoring " + service);
        return;
      }
      Log.d(TAG, "onServiceFound: found target service " + service);
      discoveredServiceInfo = service;
      state = State.STOPPING_FOR_RESOLVE;
      if (discoveryCallReturned && !stopDiscoveryCalled) {
        stopDiscoveryCalled = true;
        stopDiscoveryNow = true;
      }
    }

    if (stopDiscoveryNow && !stopServiceDiscoverySafely()) {
      proceedToResolve();
    }
  }

  private void proceedToResolve() {
    boolean endDiscovery;
    synchronized (lock) {
      if (state != State.STOPPING_FOR_RESOLVE || discoveredServiceInfo == null || cancelRequested) {
        return;
      }
      state = State.WAITING_FOR_RESOLVE;
      endDiscovery = !discoverySlotReleased;
      discoverySlotReleased = true;
    }

    if (endDiscovery && lifecycleListener != null) {
      lifecycleListener.onDiscoveryEnded(this);
    }

    try {
      resolveExecutor.execute(this::submitResolve);
    } catch (RejectedExecutionException e) {
      Log.w(TAG, "Failed to schedule service resolution for '" + targetServiceName + "'", e);
      finish(FinishMode.FAIL);
    }
  }

  private void submitResolve() {
    ScheduledFuture<?> future;
    synchronized (lock) {
      if (state != State.WAITING_FOR_RESOLVE || cancelRequested) {
        return;
      }
      future = timeoutFuture;
    }

    boolean acquiredSlot = false;
    if (nsdManagerResolverAvailState != null) {
      long remainingNanos =
          future != null
              ? future.getDelay(TimeUnit.NANOSECONDS)
              : TimeUnit.MILLISECONDS.toNanos(timeoutMs);
      if (remainingNanos <= 0L) {
        onTimeout();
        return;
      }
      acquiredSlot =
          nsdManagerResolverAvailState.tryAcquireResolver(
              this::isCancelledOrFinished, remainingNanos);
      if (!acquiredSlot) {
        if (!isCancelledOrFinished()) {
          Log.d(TAG, "Stopped waiting for resolver slot for '" + targetServiceName + "'");
          finish(FinishMode.FAIL);
        }
        return;
      }
    }

    NsdManager.ResolveListener listener = createResolveListener();
    NsdServiceInfo serviceToResolve = null;
    RuntimeException resolveFailure = null;
    boolean releaseUnusedSlot = false;
    boolean callCancel = false;

    synchronized (lock) {
      if (state != State.WAITING_FOR_RESOLVE || discoveredServiceInfo == null || cancelRequested) {
        releaseUnusedSlot = acquiredSlot;
        callCancel = cancelRequested && state != State.FINISHED;
      } else {
        serviceToResolve = discoveredServiceInfo;
        discoveredServiceInfo = null;
        state = State.RESOLVING;
        activeResolveListener = listener;
        resolverAcquired = acquiredSlot;
        try {
          // Keep lock held across resolveService so cancellation or timeout cannot release the
          // resolver slot before a resolve is submitted (which cannot be stopped below API 34).
          this.nsdManager.resolveService(serviceToResolve, listener);
        } catch (RuntimeException e) {
          activeResolveListener = null;
          stopResolutionCalled = true;
          resolveFailure = e;
        }
      }
    }

    if (releaseUnusedSlot) {
      nsdManagerResolverAvailState.signalFree();
    }
    if (callCancel) {
      cancel();
      return;
    }
    if (resolveFailure != null) {
      Log.w(
          TAG,
          "Failed to start service resolution for '" + serviceToResolve.getServiceName() + "'",
          resolveFailure);
      finish(FinishMode.FAIL);
    }
  }

  private NsdManager.ResolveListener createResolveListener() {
    return new NsdManager.ResolveListener() {
      @Override
      public void onResolveFailed(NsdServiceInfo serviceInfo, int errorCode) {
        if (!completeResolve(this)) {
          return;
        }
        String serviceName = serviceInfo != null ? serviceInfo.getServiceName() : targetServiceName;
        Log.w(TAG, "Failed to resolve service '" + serviceName + "': " + errorCode);
        postResolveFailure(serviceName);
      }

      @Override
      public void onServiceResolved(NsdServiceInfo serviceInfo) {
        InetAddress host = serviceInfo != null ? serviceInfo.getHost() : null;
        if (!completeResolve(this)) {
          return;
        }
        String serviceName = serviceInfo != null ? serviceInfo.getServiceName() : targetServiceName;
        if (host == null) {
          Log.w(TAG, "Resolved service '" + serviceName + "' has null host");
          postResolveFailure(serviceName);
          return;
        }
        Log.i(
            TAG,
            "Resolved service '"
                + serviceName
                + "' to "
                + host
                + ", type : "
                + serviceInfo.getServiceType());
        final String hostName = host.getHostName();
        final String address = host.getHostAddress();
        final int port = serviceInfo.getPort();
        callbackExecutor.execute(
            () -> {
              // TODO: Find out if DNS-SD results for Android should contain interface ID
              chipMdnsCallback.handleServiceResolve(
                  serviceName,
                  // Use the target service type since the resolved service info sometimes
                  // appends a "." at the front likely because it is trying to strip the
                  // service name out of it and something is missed.
                  // The target service type should be effectively the same as
                  // the resolved service info.
                  NsdServiceFinderAndResolver.this.targetServiceType,
                  hostName,
                  address,
                  port,
                  serviceInfo.getAttributes(),
                  callbackHandle,
                  contextHandle);
            });
      }

      @Override
      public void onResolutionStopped(NsdServiceInfo serviceInfo) {
        if (!completeResolve(this)) {
          return;
        }
        String serviceName = serviceInfo != null ? serviceInfo.getServiceName() : targetServiceName;
        Log.w(TAG, "Service resolution stopped unexpectedly for '" + serviceName + "'");
        postResolveFailure(serviceName);
      }

      @Override
      public void onStopResolutionFailed(NsdServiceInfo serviceInfo, int errorCode) {
        if (!completeResolve(this)) {
          return;
        }
        String serviceName = serviceInfo != null ? serviceInfo.getServiceName() : targetServiceName;
        Log.w(TAG, "Failed to stop service resolution for '" + serviceName + "': " + errorCode);
        postResolveFailure(serviceName);
      }
    };
  }

  private boolean completeResolve(NsdManager.ResolveListener listener) {
    Teardown teardown = new Teardown();
    boolean deliverResult = false;

    synchronized (lock) {
      if (activeResolveListener != listener) {
        return false;
      }
      activeResolveListener = null;
      stopResolutionCalled = true;
      teardown.futureToCancel = timeoutFuture;
      timeoutFuture = null;
      teardown.signalFree = resolverAcquired;
      resolverAcquired = false;

      if (state == State.RESOLVING) {
        state = State.FINISHED;
        finished = true;
        teardown.releaseLock = multicastLockAcquired;
        multicastLockAcquired = false;
        teardown.notifyCompletion = true;
        deliverResult = !cancelRequested;
      }
    }

    executeTeardown(teardown);
    return deliverResult;
  }

  private void finish(FinishMode mode) {
    Teardown teardown = new Teardown();
    boolean shouldNotifyFailure = false;
    boolean stopRequested = (mode == FinishMode.CANCEL || mode == FinishMode.TIMEOUT);

    synchronized (lock) {
      if (state == State.FINISHED) {
        if (mode == FinishMode.TIMEOUT && resolverAcquired) {
          resolverAcquired = false;
          activeResolveListener = null;
          teardown.futureToCancel = timeoutFuture;
          timeoutFuture = null;
          teardown.signalFree = true;
        } else {
          return;
        }
      } else {
        State previousState = state;
        state = State.FINISHED;
        finished = true;
        discoveredServiceInfo = null;

        boolean resolveInFlight =
            (previousState == State.RESOLVING && activeResolveListener != null);
        if (stopRequested && discoveryCallReturned && !stopDiscoveryCalled) {
          stopDiscoveryCalled = true;
          teardown.stopDiscovery = true;
        }
        if (stopRequested && resolveInFlight && !stopResolutionCalled) {
          stopResolutionCalled = true;
          teardown.listenerToStop = activeResolveListener;
        }

        // On cancellation during resolution, hold the shared resolver slot (and keep the timeout
        // as an upper bound) until Android delivers a terminal resolve or stop callback.
        boolean deferSlotRelease =
            mode == FinishMode.CANCEL
                && resolveInFlight
                && resolverAcquired
                && nsdManagerResolverAvailState != null;
        if (!deferSlotRelease) {
          teardown.futureToCancel = timeoutFuture;
          timeoutFuture = null;
          teardown.signalFree = resolverAcquired;
          resolverAcquired = false;
          activeResolveListener = null;
        }

        teardown.releaseLock = multicastLockAcquired;
        multicastLockAcquired = false;
        teardown.wakeWaiters =
            (previousState == State.WAITING_FOR_RESOLVE && nsdManagerResolverAvailState != null);
        discoverySlotReleased = true;
        teardown.notifyCompletion = true;
        shouldNotifyFailure = (mode != FinishMode.CANCEL && !cancelRequested);
      }
    }

    executeTeardown(teardown);
    if (shouldNotifyFailure) {
      postResolveFailure(targetServiceName);
    }
  }

  private void executeTeardown(Teardown teardown) {
    try {
      if (teardown.futureToCancel != null) {
        teardown.futureToCancel.cancel(false);
      }
      if (teardown.stopDiscovery) {
        stopServiceDiscoverySafely();
      }
      if (teardown.listenerToStop != null) {
        stopServiceResolutionSafely(teardown.listenerToStop);
      }
      if (teardown.notifyCompletion && lifecycleListener != null) {
        lifecycleListener.onComplete(this);
      }
    } finally {
      if (teardown.releaseLock) {
        releaseMulticastLockSafely();
      }
      if (teardown.signalFree && nsdManagerResolverAvailState != null) {
        nsdManagerResolverAvailState.signalFree();
      }
      if (teardown.wakeWaiters && nsdManagerResolverAvailState != null) {
        nsdManagerResolverAvailState.wakeWaiters();
      }
    }
  }

  private void stopDiscoveryIfPending(boolean markCallReturned) {
    boolean stopDiscoveryNow = false;
    boolean wasStoppingForResolve = false;
    synchronized (lock) {
      if (markCallReturned) {
        discoveryCallReturned = true;
      }
      if ((state == State.STOPPING_FOR_RESOLVE || state == State.FINISHED)
          && !stopDiscoveryCalled) {
        stopDiscoveryCalled = true;
        stopDiscoveryNow = true;
        wasStoppingForResolve = (state == State.STOPPING_FOR_RESOLVE);
      }
    }
    if (stopDiscoveryNow && !stopServiceDiscoverySafely() && wasStoppingForResolve) {
      proceedToResolve();
    }
  }

  private void releaseMulticastLockSafely() {
    try {
      if (multicastLock.isHeld()) {
        multicastLock.release();
      }
    } catch (RuntimeException e) {
      Log.w(TAG, "Failed to release multicast lock for '" + targetServiceName + "'", e);
    }
  }

  private void postResolveFailure(@Nullable String serviceName) {
    callbackExecutor.execute(
        () -> {
          chipMdnsCallback.handleServiceResolve(
              serviceName,
              // Use the target service type since the resolved service info sometimes
              // appends a "." at the front likely because it is trying to strip the
              // service name out of it and something is missed.
              // The target service type should be effectively the same as
              // the resolved service info.
              NsdServiceFinderAndResolver.this.targetServiceType,
              null,
              null,
              0,
              null,
              callbackHandle,
              contextHandle);
        });
  }

  private boolean stopServiceDiscoverySafely() {
    try {
      nsdManager.stopServiceDiscovery(this);
      return true;
    } catch (RuntimeException e) {
      Log.w(TAG, "stopServiceDiscovery failed for '" + targetServiceName + "'", e);
      return false;
    }
  }

  private void stopServiceResolutionSafely(NsdManager.ResolveListener listener) {
    if (resolutionStopper != null) {
      try {
        resolutionStopper.accept(nsdManager, listener);
      } catch (RuntimeException e) {
        Log.w(TAG, "stopServiceResolution failed for '" + targetServiceName + "'", e);
      }
    }
  }

  @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
  static final class Api34Impl {
    private Api34Impl() {}

    static void stopServiceResolution(NsdManager nsdManager, NsdManager.ResolveListener listener) {
      nsdManager.stopServiceResolution(listener);
    }
  }

  @Override
  public void onDiscoveryStarted(String regType) {
    Log.d(TAG, "Service discovery started. regType: " + regType);
    stopDiscoveryIfPending(/* markCallReturned= */ false);
  }

  @Override
  public void onServiceLost(NsdServiceInfo service) {
    Log.e(TAG, "Service lost: " + service);
  }

  @Override
  public void onDiscoveryStopped(String serviceType) {
    NsdServiceInfo foundInfo;
    boolean shouldResolve = false;
    boolean unexpectedStop = false;
    synchronized (lock) {
      foundInfo = discoveredServiceInfo;
      stopDiscoveryCalled = true;
      if (state == State.STOPPING_FOR_RESOLVE && discoveredServiceInfo != null) {
        shouldResolve = true;
      } else if (state == State.DISCOVERING) {
        unexpectedStop = true;
      }
    }
    Log.i(TAG, "Discovery stopped: " + serviceType + ", discoveredServiceInfo: " + foundInfo);
    if (shouldResolve) {
      proceedToResolve();
    } else if (unexpectedStop) {
      finish(FinishMode.FAIL);
    }
  }

  @Override
  public void onStartDiscoveryFailed(String serviceType, int errorCode) {
    Log.e(TAG, "Discovery failed to start: Error code: " + errorCode);
    synchronized (lock) {
      stopDiscoveryCalled = true;
    }
    finish(FinishMode.FAIL);
  }

  @Override
  public void onStopDiscoveryFailed(String serviceType, int errorCode) {
    Log.e(TAG, "Discovery failed to stop: Error code: " + errorCode);
    boolean shouldResolve = false;
    boolean wasDiscovering = false;
    synchronized (lock) {
      stopDiscoveryCalled = true;
      if (state == State.STOPPING_FOR_RESOLVE && discoveredServiceInfo != null) {
        shouldResolve = true;
      } else if (state == State.DISCOVERING) {
        wasDiscovering = true;
      }
    }
    if (shouldResolve) {
      proceedToResolve();
    } else if (wasDiscovering) {
      finish(FinishMode.FAIL);
    }
  }
}
