/*
 *   Copyright (c) 2021 Project CHIP Authors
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

import android.content.Context;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.net.wifi.WifiManager;
import android.net.wifi.WifiManager.MulticastLock;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import androidx.annotation.Nullable;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.locks.Condition;
import java.util.concurrent.locks.Lock;
import java.util.concurrent.locks.ReentrantLock;
import java.util.function.BiConsumer;
import java.util.function.BooleanSupplier;

public class NsdManagerServiceResolver implements ServiceResolver {
  private static final String TAG = NsdManagerServiceResolver.class.getSimpleName();
  private static final String OPERATIONAL_SERVICE_TYPE = "_matter._tcp";
  // Matches CHIP_CONFIG_ADDRESS_RESOLVE_MAX_LOOKUP_TIME_MS (45s) so Android keeps listening for
  // the full operational lookup window (e.g., Thread devices still attaching and publishing via
  // SRP/mDNS after ConnectNetwork).
  static final long RESOLVE_SERVICE_TIMEOUT = 45000;
  // Stays below legacy Android NsdService's 10-request per-client limit (FAILURE_MAX_LIMIT),
  // leaving room for browsing, service publishing, and in-flight resolution.
  static final int MAX_CONCURRENT_DISCOVERIES = 4;

  private final NsdManager nsdManager;
  private final MulticastLock multicastLock;
  private final MulticastLock publishMulticastLock;
  private final Object mRegistrationLock = new Object();
  private final Map<String, ActiveRegistration> mActiveRegistrations = new HashMap<>();
  private final Object mActiveResolversLock = new Object();
  private final Map<String, List<NsdServiceFinderAndResolver>> mActiveResolvers = new HashMap<>();
  private final Map<String, Integer> mOperationalConsumerCounts = new HashMap<>();
  private final Set<NsdServiceFinderAndResolver> mActiveDiscoveries = new HashSet<>();
  private final Deque<NsdServiceFinderAndResolver> mPendingDiscoveries = new ArrayDeque<>();
  private boolean mSetSubtypesUnavailableLogged = false;
  @Nullable private final NsdManagerResolverAvailState nsdManagerResolverAvailState;
  private final long timeout;

  private final ExecutorService mResolveExecutorService;
  private final ScheduledExecutorService mTimeoutScheduler;
  private final Executor mCallbackExecutor;
  @Nullable private final BiConsumer<NsdManager, NsdManager.ResolveListener> mResolutionStopper;

  /**
   * @param context application context
   * @param nsdManagerResolverAvailState Passing NsdManagerResolverAvailState allows
   *     NsdManagerServiceResolver to synchronize on the usage of NsdManager's resolveService() API
   * @param timeout Timeout value in case there is no response after calling resolve
   */
  public NsdManagerServiceResolver(
      Context context,
      @Nullable NsdManagerResolverAvailState nsdManagerResolverAvailState,
      long timeout) {
    this(
        (NsdManager) context.getSystemService(Context.NSD_SERVICE),
        createMulticastLock(context, "chipMulticastLock", /* referenceCounted= */ true),
        // Held whenever mActiveRegistrations is non-empty; tracked explicitly instead of via
        // refcount.
        createMulticastLock(context, "chipPublishMulticastLock", /* referenceCounted= */ false),
        nsdManagerResolverAvailState,
        timeout,
        createDefaultResolveExecutor(),
        createDefaultTimeoutScheduler(),
        createDefaultCallbackExecutor(),
        NsdServiceFinderAndResolver.defaultResolutionStopper());
  }

  public NsdManagerServiceResolver(Context context) {
    this(context, null, RESOLVE_SERVICE_TIMEOUT);
  }

  public NsdManagerServiceResolver(
      Context context, @Nullable NsdManagerResolverAvailState nsdManagerResolverAvailState) {
    this(context, nsdManagerResolverAvailState, RESOLVE_SERVICE_TIMEOUT);
  }

  NsdManagerServiceResolver(
      NsdManager nsdManager,
      MulticastLock multicastLock,
      MulticastLock publishMulticastLock,
      @Nullable NsdManagerResolverAvailState nsdManagerResolverAvailState,
      long timeout,
      ExecutorService resolveExecutorService,
      ScheduledExecutorService timeoutScheduler,
      Executor callbackExecutor,
      @Nullable BiConsumer<NsdManager, NsdManager.ResolveListener> resolutionStopper) {
    this.nsdManager = nsdManager;
    this.multicastLock = multicastLock;
    this.publishMulticastLock = publishMulticastLock;
    this.nsdManagerResolverAvailState = nsdManagerResolverAvailState;
    this.timeout = timeout;
    this.mResolveExecutorService = resolveExecutorService;
    this.mTimeoutScheduler = timeoutScheduler;
    this.mCallbackExecutor = callbackExecutor;
    this.mResolutionStopper = resolutionStopper;
  }

  long getTimeoutMs() {
    return timeout;
  }

  int activeResolverCount(@Nullable String instanceName) {
    String key = normalizeInstanceKey(instanceName);
    if (key == null) {
      return 0;
    }
    synchronized (mActiveResolversLock) {
      List<NsdServiceFinderAndResolver> list = mActiveResolvers.get(key);
      return list != null ? list.size() : 0;
    }
  }

  private static MulticastLock createMulticastLock(
      Context context, String tag, boolean referenceCounted) {
    MulticastLock lock =
        ((WifiManager) context.getSystemService(Context.WIFI_SERVICE)).createMulticastLock(tag);
    lock.setReferenceCounted(referenceCounted);
    return lock;
  }

  private static ExecutorService createDefaultResolveExecutor() {
    return Executors.newSingleThreadExecutor(
        r -> {
          Thread t = new Thread(r, "chip-nsd-resolve");
          t.setDaemon(true);
          return t;
        });
  }

  private static ScheduledExecutorService createDefaultTimeoutScheduler() {
    ScheduledThreadPoolExecutor scheduler =
        new ScheduledThreadPoolExecutor(
            1,
            r -> {
              Thread t = new Thread(r, "chip-nsd-timeout");
              t.setDaemon(true);
              return t;
            });
    scheduler.setRemoveOnCancelPolicy(true);
    return scheduler;
  }

  private static Executor createDefaultCallbackExecutor() {
    return runnable -> new Handler(Looper.getMainLooper()).post(runnable);
  }

  @Override
  public void resolve(
      final String instanceName,
      final String serviceType,
      final long callbackHandle,
      final long contextHandle,
      final ChipMdnsCallback chipMdnsCallback) {
    Log.d(
        TAG,
        "resolve: Starting service resolution for '"
            + instanceName
            + "' type '"
            + serviceType
            + "'");

    // Only operational (_matter._tcp) lookups are paired with resolveNoLongerNeeded; keeping
    // non-operational lookups out avoids instance-name collisions and preserves their callbacks.
    final String operationalKey =
        OPERATIONAL_SERVICE_TYPE.equals(serviceType) ? normalizeInstanceKey(instanceName) : null;
    NsdServiceFinderAndResolver.LifecycleListener lifecycleListener =
        new NsdServiceFinderAndResolver.LifecycleListener() {
          @Override
          public void onDiscoveryEnded(NsdServiceFinderAndResolver resolver) {
            releaseDiscoverySlot(resolver);
          }

          @Override
          public void onComplete(NsdServiceFinderAndResolver resolver) {
            onResolverCompleted(operationalKey, resolver);
          }
        };

    NsdServiceFinderAndResolver serviceFinderResolver =
        new NsdServiceFinderAndResolver(
            this.nsdManager,
            instanceName,
            serviceType,
            callbackHandle,
            contextHandle,
            chipMdnsCallback,
            multicastLock,
            nsdManagerResolverAvailState,
            timeout,
            mResolveExecutorService,
            mTimeoutScheduler,
            mCallbackExecutor,
            lifecycleListener,
            mResolutionStopper);

    boolean startNow;
    synchronized (mActiveResolversLock) {
      if (operationalKey != null) {
        addActiveOperationalResolverLocked(operationalKey, serviceFinderResolver);
      }
      if (mActiveDiscoveries.size() < MAX_CONCURRENT_DISCOVERIES) {
        mActiveDiscoveries.add(serviceFinderResolver);
        startNow = true;
      } else {
        mPendingDiscoveries.addLast(serviceFinderResolver);
        startNow = false;
      }
    }

    if (startNow) {
      // Run discovery start on mTimeoutScheduler so it does not wait behind a lookup blocked on
      // nsdManagerResolverAvailState inside mResolveExecutorService.
      try {
        mTimeoutScheduler.execute(serviceFinderResolver::start);
      } catch (RejectedExecutionException e) {
        rollbackFailedStart(operationalKey, serviceFinderResolver);
        throw e;
      }
    } else {
      // Arm the lookup timeout on submission so queue wait counts against the lookup deadline.
      try {
        serviceFinderResolver.armTimeout();
      } catch (RejectedExecutionException e) {
        rollbackFailedStart(operationalKey, serviceFinderResolver);
        throw e;
      }
    }
  }

  @Override
  public void resolveNoLongerNeeded(String instanceName) {
    String key = normalizeInstanceKey(instanceName);
    if (key == null) {
      return;
    }
    List<NsdServiceFinderAndResolver> toCancel;
    synchronized (mActiveResolversLock) {
      toCancel = decrementOperationalConsumerLocked(key);
    }
    if (toCancel != null && !toCancel.isEmpty()) {
      Log.d(
          TAG,
          "resolveNoLongerNeeded: cancelling "
              + toCancel.size()
              + " active resolve(s) for '"
              + instanceName
              + "'");
      scheduleCancel(toCancel);
    }
  }

  @Nullable
  private static String normalizeInstanceKey(@Nullable String instanceName) {
    return instanceName != null ? instanceName.toLowerCase(Locale.ROOT) : null;
  }

  private void addActiveOperationalResolverLocked(
      String key, NsdServiceFinderAndResolver resolver) {
    Integer count = mOperationalConsumerCounts.get(key);
    mOperationalConsumerCounts.put(key, count != null ? count + 1 : 1);
    List<NsdServiceFinderAndResolver> list = mActiveResolvers.get(key);
    if (list == null) {
      list = new ArrayList<>();
      mActiveResolvers.put(key, list);
    }
    list.add(resolver);
  }

  private void removeActiveResolverLocked(String key, NsdServiceFinderAndResolver resolver) {
    List<NsdServiceFinderAndResolver> list = mActiveResolvers.get(key);
    if (list != null) {
      list.remove(resolver);
      if (list.isEmpty()) {
        mActiveResolvers.remove(key);
      }
    }
  }

  @Nullable
  private List<NsdServiceFinderAndResolver> decrementOperationalConsumerLocked(String key) {
    Integer count = mOperationalConsumerCounts.get(key);
    if (count == null) {
      return null;
    }
    if (count > 1) {
      mOperationalConsumerCounts.put(key, count - 1);
      return null;
    }
    mOperationalConsumerCounts.remove(key);
    List<NsdServiceFinderAndResolver> active = mActiveResolvers.remove(key);
    if (active != null) {
      for (NsdServiceFinderAndResolver resolver : active) {
        mPendingDiscoveries.remove(resolver);
      }
    }
    return active;
  }

  private void onResolverCompleted(
      @Nullable String operationalKey, NsdServiceFinderAndResolver resolver) {
    NsdServiceFinderAndResolver next;
    synchronized (mActiveResolversLock) {
      if (operationalKey != null) {
        removeActiveResolverLocked(operationalKey, resolver);
      }
      next = releaseDiscoverySlotLocked(resolver);
    }
    startNextDiscovery(next);
  }

  private void releaseDiscoverySlot(NsdServiceFinderAndResolver resolver) {
    NsdServiceFinderAndResolver next;
    synchronized (mActiveResolversLock) {
      next = releaseDiscoverySlotLocked(resolver);
    }
    startNextDiscovery(next);
  }

  @Nullable
  private NsdServiceFinderAndResolver releaseDiscoverySlotLocked(
      NsdServiceFinderAndResolver resolver) {
    if (mActiveDiscoveries.remove(resolver)) {
      return pollNextPendingDiscoveryLocked();
    }
    mPendingDiscoveries.remove(resolver);
    return null;
  }

  @Nullable
  private NsdServiceFinderAndResolver pollNextPendingDiscoveryLocked() {
    while (mActiveDiscoveries.size() < MAX_CONCURRENT_DISCOVERIES) {
      NsdServiceFinderAndResolver candidate = mPendingDiscoveries.pollFirst();
      if (candidate == null) {
        return null;
      }
      if (!candidate.isCancelledOrFinished()) {
        mActiveDiscoveries.add(candidate);
        return candidate;
      }
    }
    return null;
  }

  private void startNextDiscovery(@Nullable NsdServiceFinderAndResolver next) {
    while (next != null) {
      final NsdServiceFinderAndResolver current = next;
      try {
        mTimeoutScheduler.execute(current::start);
        return;
      } catch (RejectedExecutionException e) {
        Log.e(TAG, "Failed to schedule queued service discovery", e);
        synchronized (mActiveResolversLock) {
          mActiveDiscoveries.remove(current);
          next = pollNextPendingDiscoveryLocked();
        }
        current.failToStart();
      }
    }
  }

  private void rollbackFailedStart(
      @Nullable String operationalKey, NsdServiceFinderAndResolver resolver) {
    List<NsdServiceFinderAndResolver> toCancel = null;
    NsdServiceFinderAndResolver next;
    synchronized (mActiveResolversLock) {
      if (operationalKey != null) {
        removeActiveResolverLocked(operationalKey, resolver);
        toCancel = decrementOperationalConsumerLocked(operationalKey);
      }
      next = releaseDiscoverySlotLocked(resolver);
    }
    if (toCancel != null && !toCancel.isEmpty()) {
      scheduleCancel(toCancel);
    }
    startNextDiscovery(next);
  }

  private void scheduleCancel(List<NsdServiceFinderAndResolver> toCancel) {
    for (NsdServiceFinderAndResolver resolver : toCancel) {
      resolver.requestCancel();
    }
    // Dispatch off the caller thread so Binder IPC and finder locking do not run under the Matter
    // stack lock, and avoid mResolveExecutorService because it may block waiting on availState.
    try {
      mTimeoutScheduler.execute(
          () -> {
            for (NsdServiceFinderAndResolver resolver : toCancel) {
              resolver.cancel();
            }
          });
    } catch (RejectedExecutionException e) {
      Log.w(TAG, "Timeout scheduler rejected cancel; cancelling inline", e);
      for (NsdServiceFinderAndResolver resolver : toCancel) {
        resolver.cancel();
      }
    }
  }

  @Override
  public void publish(
      String serviceName,
      String hostName,
      String type,
      int port,
      String[] textEntriesKeys,
      byte[][] textEntriesDatas,
      String[] subTypes) {
    Map<String, String> txtAttributes = toTextEntriesMap(textEntriesKeys, textEntriesDatas);
    Set<String> subTypeSet = toSubTypesSet(subTypes);
    String mapKey = type + ":" + serviceName;

    synchronized (mRegistrationLock) {
      String preservedServiceName = null;
      ActiveRegistration existing = mActiveRegistrations.get(mapKey);
      if (existing != null) {
        if (existing.matches(port, txtAttributes, subTypeSet)) {
          existing.pendingRemoval = false;
          Log.d(TAG, "publish: reusing active registration for " + mapKey);
          return;
        }
        Log.i(TAG, "publish: replacing changed registration for " + mapKey);
        preservedServiceName = existing.nsdServiceName;
        unregisterServiceSafely(existing.listener, mapKey);
        mActiveRegistrations.remove(mapKey);
      }

      String nsdServiceName =
          preservedServiceName != null && !isServiceNameInUseLocked(preservedServiceName)
              ? preservedServiceName
              : uniqueServiceNameLocked(serviceName, mapKey);
      ActiveRegistration reg = null;
      try {
        NsdServiceInfo serviceInfo = new NsdServiceInfo();
        serviceInfo.setServiceName(nsdServiceName);
        applyServiceTypeAndSubtypesLocked(serviceInfo, type, subTypeSet);
        serviceInfo.setPort(port);

        Log.i(
            TAG,
            "publish serviceName="
                + nsdServiceName
                + " type="
                + serviceInfo.getServiceType()
                + " subTypes="
                + subTypeSet
                + " port="
                + port);
        for (Map.Entry<String, String> entry : txtAttributes.entrySet()) {
          serviceInfo.setAttribute(entry.getKey(), entry.getValue());
          Log.i(TAG, "     " + entry.getKey() + "=" + entry.getValue());
        }

        reg = new ActiveRegistration(mapKey, nsdServiceName, port, txtAttributes, subTypeSet);
        if (!publishMulticastLock.isHeld()) {
          publishMulticastLock.acquire();
        }
        mActiveRegistrations.put(mapKey, reg);

        nsdManager.registerService(serviceInfo, NsdManager.PROTOCOL_DNS_SD, reg.listener);
      } catch (RuntimeException e) {
        if (reg != null && mActiveRegistrations.get(mapKey) == reg) {
          mActiveRegistrations.remove(mapKey);
        }
        releasePublishLockIfEmptyLocked();
        throw e;
      }
      Log.d(TAG, "publish " + reg.listener + " count = " + mActiveRegistrations.size());
    }
  }

  private static Map<String, String> toTextEntriesMap(
      @Nullable String[] textEntriesKeys, @Nullable byte[][] textEntriesDatas) {
    Map<String, String> txtAttributes = new LinkedHashMap<>();
    if (textEntriesKeys == null && textEntriesDatas == null) {
      return txtAttributes;
    }
    if (textEntriesKeys == null
        || textEntriesDatas == null
        || textEntriesKeys.length != textEntriesDatas.length) {
      throw new IllegalArgumentException(
          "textEntriesKeys and textEntriesDatas must both be null or have equal length (got "
              + (textEntriesKeys == null ? "null" : textEntriesKeys.length)
              + " keys vs "
              + (textEntriesDatas == null ? "null" : textEntriesDatas.length)
              + " values)");
    }
    for (int i = 0; i < textEntriesKeys.length; i++) {
      if (textEntriesKeys[i] == null) {
        continue;
      }
      String value =
          textEntriesDatas[i] != null
              ? new String(textEntriesDatas[i], StandardCharsets.UTF_8)
              : "";
      txtAttributes.put(textEntriesKeys[i], value);
    }
    return txtAttributes;
  }

  private static Set<String> toSubTypesSet(@Nullable String[] subTypes) {
    Set<String> subTypeSet = new LinkedHashSet<>();
    if (subTypes != null) {
      for (String subType : subTypes) {
        if (subType != null && !subType.isEmpty()) {
          subTypeSet.add(subType);
        }
      }
    }
    return subTypeSet;
  }

  @Override
  public void removeServices() {
    synchronized (mRegistrationLock) {
      Log.d(
          TAG, "removeServices: marking " + mActiveRegistrations.size() + " services for removal");
      for (ActiveRegistration reg : mActiveRegistrations.values()) {
        reg.pendingRemoval = true;
      }
    }
  }

  @Override
  public void finalizeServiceUpdate() {
    synchronized (mRegistrationLock) {
      Log.d(TAG, "finalizeServiceUpdate: active count = " + mActiveRegistrations.size());
      Iterator<Map.Entry<String, ActiveRegistration>> it =
          mActiveRegistrations.entrySet().iterator();
      while (it.hasNext()) {
        Map.Entry<String, ActiveRegistration> entry = it.next();
        ActiveRegistration reg = entry.getValue();
        if (reg.pendingRemoval) {
          Log.i(TAG, "Remove " + reg.listener + " (" + entry.getKey() + ")");
          unregisterServiceSafely(reg.listener, entry.getKey());
          it.remove();
        }
      }
      releasePublishLockIfEmptyLocked();
    }
  }

  private void applyServiceTypeAndSubtypesLocked(
      NsdServiceInfo serviceInfo, String type, Set<String> subTypeSet) {
    if (Build.VERSION.SDK_INT >= 34) {
      serviceInfo.setServiceType(type);
      if (!subTypeSet.isEmpty()) {
        try {
          Method setSubtypesMethod = NsdServiceInfo.class.getMethod("setSubtypes", Set.class);
          setSubtypesMethod.invoke(serviceInfo, subTypeSet);
        } catch (NoSuchMethodException | IllegalAccessException e) {
          if (!mSetSubtypesUnavailableLogged) {
            mSetSubtypesUnavailableLogged = true;
            Log.w(
                TAG,
                "NsdServiceInfo.setSubtypes unavailable on SDK "
                    + Build.VERSION.SDK_INT
                    + ", publishing base service type only",
                e);
          }
        } catch (InvocationTargetException e) {
          Throwable cause = e.getCause() != null ? e.getCause() : e;
          Log.w(TAG, "NsdServiceInfo.setSubtypes failed for " + subTypeSet, cause);
        }
      }
    } else {
      // Note, on API < 34, subtypes registration uses an undocumented behavior of android dns-sd
      // service/mDNSResponder where setting type = "${type},${subtypes1},${subtypes2},..."
      // registers all subtypes.
      StringBuilder sb = new StringBuilder(type);
      for (String subType : subTypeSet) {
        sb.append(",").append(subType);
      }
      serviceInfo.setServiceType(sb.toString());
    }
  }

  // Some Android 14 mDNS advertisers reject an instance name already registered for another
  // service type (e.g. _matterc._udp and _matterd._udp) with NameConflictException and never call
  // onRegistrationFailed. Fixed in AOSP by
  // https://android-review.googlesource.com/c/platform/packages/modules/Connectivity/+/2968064
  // Pick a name no other active registration uses; 16-hex-digit names stay 16 uppercase hex digits.
  private String uniqueServiceNameLocked(String serviceName, String mapKey) {
    if (serviceName == null || !isServiceNameInUseLocked(serviceName)) {
      return serviceName;
    }
    String candidate = null;
    if (serviceName.matches("[0-9A-F]{16}")) {
      int nibble = Character.digit(serviceName.charAt(0), 16);
      for (int mask = 1; mask <= 15; mask++) {
        char first = Character.toUpperCase(Character.forDigit(nibble ^ mask, 16));
        String name = first + serviceName.substring(1);
        if (!isServiceNameInUseLocked(name)) {
          candidate = name;
          break;
        }
      }
    }
    if (candidate == null) {
      int i = 2;
      do {
        candidate = serviceName + "-" + i++;
      } while (isServiceNameInUseLocked(candidate));
    }
    Log.i(TAG, "publish: renamed " + serviceName + " to " + candidate + " for " + mapKey);
    return candidate;
  }

  private boolean isServiceNameInUseLocked(String name) {
    for (ActiveRegistration reg : mActiveRegistrations.values()) {
      if (name.equalsIgnoreCase(reg.nsdServiceName)) {
        return true;
      }
    }
    return false;
  }

  private void unregisterServiceSafely(NsdManager.RegistrationListener listener, String mapKey) {
    try {
      nsdManager.unregisterService(listener);
    } catch (RuntimeException e) {
      Log.w(TAG, "unregisterService failed for " + mapKey, e);
    }
  }

  private void releasePublishLockIfEmptyLocked() {
    if (mActiveRegistrations.isEmpty() && publishMulticastLock.isHeld()) {
      publishMulticastLock.release();
    }
  }

  private void handleRegistrationFailed(String mapKey, ActiveRegistration reg) {
    synchronized (mRegistrationLock) {
      if (mActiveRegistrations.get(mapKey) == reg) {
        mActiveRegistrations.remove(mapKey);
        releasePublishLockIfEmptyLocked();
      }
    }
  }

  private class ActiveRegistration {
    final String mapKey;
    final String nsdServiceName;
    final int port;
    final Map<String, String> txtAttributes;
    final Set<String> subTypes;
    final NsdManager.RegistrationListener listener;
    boolean pendingRemoval = false;

    ActiveRegistration(
        String mapKey,
        String nsdServiceName,
        int port,
        Map<String, String> txtAttributes,
        Set<String> subTypes) {
      this.mapKey = mapKey;
      this.nsdServiceName = nsdServiceName;
      this.port = port;
      this.txtAttributes = txtAttributes;
      this.subTypes = subTypes;
      this.listener =
          new NsdManager.RegistrationListener() {
            @Override
            public void onRegistrationFailed(NsdServiceInfo serviceInfo, int errorCode) {
              Log.w(
                  TAG,
                  "service "
                      + getLogServiceName(serviceInfo)
                      + " onRegistrationFailed:"
                      + errorCode);
              handleRegistrationFailed(mapKey, ActiveRegistration.this);
            }

            @Override
            public void onUnregistrationFailed(NsdServiceInfo serviceInfo, int errorCode) {
              Log.w(
                  TAG,
                  "service "
                      + getLogServiceName(serviceInfo)
                      + " onUnregistrationFailed:"
                      + errorCode);
            }

            @Override
            public void onServiceRegistered(NsdServiceInfo serviceInfo) {
              Log.i(
                  TAG,
                  "service "
                      + getLogServiceName(serviceInfo)
                      + "("
                      + this
                      + ") onServiceRegistered");
            }

            @Override
            public void onServiceUnregistered(NsdServiceInfo serviceInfo) {
              Log.i(
                  TAG,
                  "service "
                      + getLogServiceName(serviceInfo)
                      + "("
                      + this
                      + ") onServiceUnregistered");
            }
          };
    }

    private String getLogServiceName(NsdServiceInfo serviceInfo) {
      return serviceInfo != null ? serviceInfo.getServiceName() : mapKey;
    }

    boolean matches(int port, Map<String, String> txtAttributes, Set<String> subTypes) {
      return this.port == port
          && this.txtAttributes.equals(txtAttributes)
          && this.subTypes.equals(subTypes);
    }
  }

  /**
   * The Android NsdManager calls back on the NsdManager.ResolveListener with a
   * FAILURE_ALREADY_ACTIVE(3) if any application code calls resolveService() on it while the
   * resolve operation is already active (from another call made previously). An object of
   * NsdManagerResolverAvailState allows NsdManagerServiceResolver to synchronize on the usage of
   * NsdManager's resolveService() API
   */
  public static class NsdManagerResolverAvailState {
    private static final String TAG = NsdManagerResolverAvailState.class.getSimpleName();

    private Lock lock = new ReentrantLock();
    private Condition condition = lock.newCondition();
    private boolean busy = false;

    /**
     * Waits if the NsdManager is already busy with resolving a service. Otherwise, it marks it as
     * busy and returns
     */
    public void acquireResolver() {
      lock.lock();
      try {
        while (busy) {
          Log.d(TAG, "Found NsdManager Resolver busy, waiting");
          condition.await();
        }
        Log.d(TAG, "Found NsdManager Resolver free, using it and marking it as busy");
        busy = true;
      } catch (InterruptedException e) {
        Log.e(TAG, "Failure while waiting for condition: " + e);
      } finally {
        lock.unlock();
      }
    }

    long awaitNanos(long nanos) throws InterruptedException {
      return condition.awaitNanos(nanos);
    }

    boolean tryAcquireResolver(BooleanSupplier isCancelled, long timeoutNanos) {
      lock.lock();
      try {
        long nanos = timeoutNanos;
        boolean waited = false;
        while (busy) {
          if (isCancelled.getAsBoolean() || nanos <= 0L) {
            return false;
          }
          Log.d(TAG, "Found NsdManager Resolver busy, waiting");
          nanos = awaitNanos(nanos);
          waited = true;
        }
        if (isCancelled.getAsBoolean() || (waited && nanos <= 0L)) {
          return false;
        }
        Log.d(TAG, "Found NsdManager Resolver free, using it and marking it as busy");
        busy = true;
        return true;
      } catch (InterruptedException e) {
        Thread.currentThread().interrupt();
        Log.e(TAG, "Failure while waiting for condition: " + e);
        return false;
      } finally {
        lock.unlock();
      }
    }

    void wakeWaiters() {
      lock.lock();
      try {
        condition.signalAll();
      } finally {
        lock.unlock();
      }
    }

    /** Signals the NsdManager resolver as free */
    public void signalFree() {
      lock.lock();
      try {
        Log.d(TAG, "Signaling NsdManager Resolver as free");
        busy = false;
        // Wake all waiters so a cancelled tryAcquireResolver waiter cannot consume a wakeup meant
        // for another waiter.
        condition.signalAll();
      } finally {
        lock.unlock();
      }
    }
  }
}
