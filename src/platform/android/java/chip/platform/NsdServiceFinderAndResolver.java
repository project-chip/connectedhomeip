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
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.TimeUnit;

class NsdServiceFinderAndResolver implements NsdManager.DiscoveryListener {
  private static final String TAG = NsdServiceFinderAndResolver.class.getSimpleName();

  interface CompletionListener {
    void onComplete(boolean recordPendingAck);
  }

  private enum State {
    IDLE,
    DISCOVERING,
    STOPPING_FOR_RESOLVE,
    RESOLVING,
    FINISHED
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
  private final ScheduledExecutorService timeoutScheduler;
  private final Executor callbackExecutor;
  @Nullable private final CompletionListener completionListener;
  private final int sdkInt;

  private final Object lock = new Object();
  private State state = State.IDLE;
  private boolean discoveryCallReturned = false;
  private boolean stopDiscoveryCalled = false;
  private boolean resolveCallReturned = false;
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
      final ScheduledExecutorService timeoutScheduler,
      final Executor callbackExecutor,
      @Nullable final CompletionListener completionListener,
      final int sdkInt) {
    this.nsdManager = nsdManager;
    this.targetServiceName = targetServiceName;
    this.targetServiceType = targetServiceType;
    this.callbackHandle = callbackHandle;
    this.contextHandle = contextHandle;
    this.chipMdnsCallback = chipMdnsCallback;
    this.multicastLock = multicastLock;
    this.nsdManagerResolverAvailState = nsdManagerResolverAvailState;
    this.timeoutMs = timeoutMs;
    this.timeoutScheduler = timeoutScheduler;
    this.callbackExecutor = callbackExecutor;
    this.completionListener = completionListener;
    this.sdkInt = sdkInt;
  }

  boolean isFinished() {
    synchronized (lock) {
      return state == State.FINISHED;
    }
  }

  boolean markResolverAcquired() {
    synchronized (lock) {
      if (state == State.FINISHED) {
        return false;
      }
      resolverAcquired = true;
      return true;
    }
  }

  public void start() {
    try {
      synchronized (lock) {
        if (state != State.IDLE) {
          return;
        }
        state = State.DISCOVERING;
        multicastLock.acquire();
        multicastLockAcquired = true;
        timeoutFuture =
            timeoutScheduler.schedule(this::onTimeout, timeoutMs, TimeUnit.MILLISECONDS);
      }
    } catch (RuntimeException e) {
      Log.e(
          TAG,
          "Failed to prepare service discovery for '"
              + targetServiceName
              + "' type '"
              + targetServiceType
              + "'",
          e);
      synchronized (lock) {
        stopDiscoveryCalled = true;
      }
      finish(
          /* stopDiscovery= */ false,
          /* stopResolution= */ false,
          /* notifyFailure= */ true,
          /* recordPendingAck= */ false);
      return;
    }

    try {
      this.nsdManager.discoverServices(targetServiceType, NsdManager.PROTOCOL_DNS_SD, this);
    } catch (RuntimeException e) {
      Log.e(
          TAG,
          "Failed to start service discovery for '"
              + targetServiceName
              + "' type '"
              + targetServiceType
              + "'",
          e);
      synchronized (lock) {
        stopDiscoveryCalled = true;
      }
      finish(
          /* stopDiscovery= */ false,
          /* stopResolution= */ false,
          /* notifyFailure= */ true,
          /* recordPendingAck= */ false);
      return;
    }

    boolean stopDiscoveryNow = false;
    boolean wasStoppingForResolve = false;
    synchronized (lock) {
      discoveryCallReturned = true;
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

  public void cancel() {
    finish(
        /* stopDiscovery= */ true,
        /* stopResolution= */ true,
        /* notifyFailure= */ false,
        /* recordPendingAck= */ false);
  }

  private void onTimeout() {
    State currentState;
    synchronized (lock) {
      if (state == State.FINISHED) {
        return;
      }
      currentState = state;
    }

    if (currentState == State.RESOLVING) {
      Log.d(TAG, "Service resolution timed out after " + timeoutMs + " ms");
    } else {
      Log.d(TAG, "Service discovery timed out after " + timeoutMs + " ms");
    }

    finish(
        /* stopDiscovery= */ true,
        /* stopResolution= */ true,
        /* notifyFailure= */ true,
        /* recordPendingAck= */ true);
  }

  @Override
  public void onServiceFound(NsdServiceInfo service) {
    boolean stopDiscoveryNow = false;
    synchronized (lock) {
      if (state != State.DISCOVERING) {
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
    NsdServiceInfo serviceToResolve;
    NsdManager.ResolveListener listener = createResolveListener();
    synchronized (lock) {
      if (state != State.STOPPING_FOR_RESOLVE || discoveredServiceInfo == null) {
        return;
      }
      serviceToResolve = discoveredServiceInfo;
      discoveredServiceInfo = null;
      state = State.RESOLVING;
      activeResolveListener = listener;
    }

    try {
      this.nsdManager.resolveService(serviceToResolve, listener);
    } catch (RuntimeException e) {
      Log.w(
          TAG,
          "Failed to start service resolution for '" + serviceToResolve.getServiceName() + "'",
          e);
      synchronized (lock) {
        stopResolutionCalled = true;
      }
      finish(
          /* stopDiscovery= */ false,
          /* stopResolution= */ false,
          /* notifyFailure= */ true,
          /* recordPendingAck= */ false);
      return;
    }

    boolean stopResolutionNow = false;
    synchronized (lock) {
      resolveCallReturned = true;
      if (state == State.FINISHED && !stopResolutionCalled) {
        stopResolutionCalled = true;
        stopResolutionNow = true;
      }
    }
    if (stopResolutionNow) {
      stopServiceResolutionSafely(listener);
    }
  }

  private NsdManager.ResolveListener createResolveListener() {
    return new NsdManager.ResolveListener() {
      @Override
      public void onResolveFailed(NsdServiceInfo serviceInfo, int errorCode) {
        if (!tryCompleteResolve(this, /* recordPendingAck= */ false)) {
          return;
        }
        String serviceName = serviceInfo != null ? serviceInfo.getServiceName() : targetServiceName;
        Log.w(TAG, "Failed to resolve service '" + serviceName + "': " + errorCode);
        postResolveFailure(serviceName);
      }

      @Override
      public void onServiceResolved(NsdServiceInfo serviceInfo) {
        InetAddress host = serviceInfo != null ? serviceInfo.getHost() : null;
        if (!tryCompleteResolve(this, /* recordPendingAck= */ host != null)) {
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
    };
  }

  private boolean tryCompleteResolve(
      NsdManager.ResolveListener listener, boolean recordPendingAck) {
    ScheduledFuture<?> futureToCancel;
    boolean releaseLock;
    boolean signalFree;

    synchronized (lock) {
      if (state != State.RESOLVING || activeResolveListener != listener) {
        return false;
      }
      state = State.FINISHED;
      stopResolutionCalled = true;
      futureToCancel = timeoutFuture;
      timeoutFuture = null;
      releaseLock = multicastLockAcquired;
      multicastLockAcquired = false;
      signalFree = resolverAcquired;
      resolverAcquired = false;
    }

    try {
      if (futureToCancel != null) {
        futureToCancel.cancel(false);
      }
      if (completionListener != null) {
        completionListener.onComplete(recordPendingAck);
      }
    } finally {
      if (releaseLock) {
        releaseMulticastLockSafely();
      }
      if (signalFree && nsdManagerResolverAvailState != null) {
        nsdManagerResolverAvailState.signalFree();
      }
    }
    return true;
  }

  private void finish(
      boolean stopDiscovery,
      boolean stopResolution,
      boolean notifyFailure,
      boolean recordPendingAck) {
    ScheduledFuture<?> futureToCancel;
    boolean doStopDiscovery = false;
    NsdManager.ResolveListener listenerToStop = null;
    boolean releaseLock;
    boolean signalFree;

    synchronized (lock) {
      if (state == State.FINISHED) {
        return;
      }
      state = State.FINISHED;
      discoveredServiceInfo = null;

      futureToCancel = timeoutFuture;
      timeoutFuture = null;

      if (stopDiscovery && discoveryCallReturned && !stopDiscoveryCalled) {
        stopDiscoveryCalled = true;
        doStopDiscovery = true;
      }

      if (stopResolution
          && resolveCallReturned
          && activeResolveListener != null
          && !stopResolutionCalled) {
        stopResolutionCalled = true;
        listenerToStop = activeResolveListener;
      }

      releaseLock = multicastLockAcquired;
      multicastLockAcquired = false;

      signalFree = resolverAcquired;
      resolverAcquired = false;
    }

    try {
      if (futureToCancel != null) {
        futureToCancel.cancel(false);
      }
      if (completionListener != null) {
        completionListener.onComplete(recordPendingAck);
      }
      if (doStopDiscovery) {
        stopServiceDiscoverySafely();
      }
      if (listenerToStop != null) {
        stopServiceResolutionSafely(listenerToStop);
      }
    } finally {
      if (releaseLock) {
        releaseMulticastLockSafely();
      }
      if (signalFree && nsdManagerResolverAvailState != null) {
        nsdManagerResolverAvailState.signalFree();
      }
    }

    if (notifyFailure) {
      postResolveFailure(targetServiceName);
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
    if (sdkInt >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
      try {
        Api34Impl.stopServiceResolution(nsdManager, listener);
      } catch (RuntimeException e) {
        Log.w(TAG, "stopServiceResolution failed for '" + targetServiceName + "'", e);
      }
    }
  }

  @RequiresApi(34)
  private static final class Api34Impl {
    private Api34Impl() {}

    static void stopServiceResolution(NsdManager nsdManager, NsdManager.ResolveListener listener) {
      nsdManager.stopServiceResolution(listener);
    }
  }

  @Override
  public void onDiscoveryStarted(String regType) {
    Log.d(TAG, "Service discovery started. regType: " + regType);
    boolean stopDiscoveryNow = false;
    boolean wasStoppingForResolve = false;
    synchronized (lock) {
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
      if (state == State.STOPPING_FOR_RESOLVE && discoveredServiceInfo != null) {
        shouldResolve = true;
      } else if (state == State.DISCOVERING) {
        stopDiscoveryCalled = true;
        unexpectedStop = true;
      }
    }
    Log.i(TAG, "Discovery stopped: " + serviceType + ", discoveredServiceInfo: " + foundInfo);
    if (shouldResolve) {
      proceedToResolve();
    } else if (unexpectedStop) {
      finish(
          /* stopDiscovery= */ false,
          /* stopResolution= */ false,
          /* notifyFailure= */ true,
          /* recordPendingAck= */ false);
    }
  }

  @Override
  public void onStartDiscoveryFailed(String serviceType, int errorCode) {
    Log.e(TAG, "Discovery failed to start: Error code: " + errorCode);
    synchronized (lock) {
      stopDiscoveryCalled = true;
    }
    finish(
        /* stopDiscovery= */ false,
        /* stopResolution= */ false,
        /* notifyFailure= */ true,
        /* recordPendingAck= */ false);
  }

  @Override
  public void onStopDiscoveryFailed(String serviceType, int errorCode) {
    Log.e(TAG, "Discovery failed to stop: Error code: " + errorCode);
    boolean shouldResolve = false;
    boolean wasDiscovering = false;
    synchronized (lock) {
      if (state == State.STOPPING_FOR_RESOLVE && discoveredServiceInfo != null) {
        shouldResolve = true;
      } else if (state == State.DISCOVERING) {
        wasDiscovering = true;
      }
    }
    if (shouldResolve) {
      proceedToResolve();
    } else if (wasDiscovering) {
      finish(
          /* stopDiscovery= */ false,
          /* stopResolution= */ false,
          /* notifyFailure= */ true,
          /* recordPendingAck= */ false);
    }
  }
}
