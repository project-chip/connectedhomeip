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
 *
 */
package chip.platform;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.net.wifi.WifiManager;
import android.net.wifi.WifiManager.MulticastLock;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Deque;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.AbstractExecutorService;
import java.util.concurrent.Callable;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.Delayed;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.BiConsumer;
import java.util.function.BooleanSupplier;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.Timeout;
import org.mockito.ArgumentCaptor;

public class NsdManagerServiceResolverTest {
  private static final String OPERATIONAL_INSTANCE = "8BC2DB69281E8303-0000000000000055";
  private static final String OPERATIONAL_TYPE = "_matter._tcp";
  private static final String COMMISSIONABLE_TYPE = "_matterc._udp";
  private static final long CALLBACK_HANDLE = 101L;
  private static final long CONTEXT_HANDLE = 202L;

  @Rule public final Timeout globalTimeout = Timeout.seconds(10);

  private NsdManager mockNsdManager;
  private MulticastLock mockMulticastLock;
  private MulticastLock mockPublishMulticastLock;
  private AtomicInteger multicastLockRefCount;
  private ChipMdnsCallback mockCallback;
  private FakeScheduledExecutorService fakeScheduler;
  private Executor directExecutor;

  @Before
  public void setUp() {
    mockNsdManager = mock(NsdManager.class);
    mockPublishMulticastLock = mock(MulticastLock.class);
    mockCallback = mock(ChipMdnsCallback.class);
    fakeScheduler = new FakeScheduledExecutorService();
    directExecutor = Runnable::run;

    multicastLockRefCount = new AtomicInteger(0);
    mockMulticastLock = createRefCountedMulticastLock(multicastLockRefCount);
  }

  private static MulticastLock createRefCountedMulticastLock(AtomicInteger refCount) {
    MulticastLock lock = mock(MulticastLock.class);
    doAnswer(
            invocation -> {
              refCount.incrementAndGet();
              return null;
            })
        .when(lock)
        .acquire();
    doAnswer(
            invocation -> {
              int remaining = refCount.decrementAndGet();
              if (remaining < 0) {
                throw new RuntimeException("MulticastLock under-locked");
              }
              return null;
            })
        .when(lock)
        .release();
    when(lock.isHeld()).thenAnswer(invocation -> refCount.get() > 0);
    return lock;
  }

  private NsdManagerServiceResolver createResolver(
      NsdManagerServiceResolver.NsdManagerResolverAvailState availState,
      long timeoutMs,
      ExecutorService resolveExecutor,
      int sdkInt) {
    return createResolver(
        mockMulticastLock, availState, timeoutMs, resolveExecutor, fakeScheduler, sdkInt);
  }

  private NsdManagerServiceResolver createResolver(
      MulticastLock multicastLock,
      NsdManagerServiceResolver.NsdManagerResolverAvailState availState,
      long timeoutMs,
      ExecutorService resolveExecutor,
      ScheduledExecutorService scheduler,
      int sdkInt) {
    BiConsumer<NsdManager, NsdManager.ResolveListener> stopper =
        sdkInt >= 34 ? NsdServiceFinderAndResolver.Api34Impl::stopServiceResolution : null;
    return new NsdManagerServiceResolver(
        mockNsdManager,
        multicastLock,
        mockPublishMulticastLock,
        availState,
        timeoutMs,
        resolveExecutor,
        scheduler,
        directExecutor,
        stopper);
  }

  private static void assertAvailStateFree(
      NsdManagerServiceResolver.NsdManagerResolverAvailState availState) {
    boolean acquired = availState.tryAcquireResolver(() -> false, 0L);
    assertTrue("Expected NsdManagerResolverAvailState to be free", acquired);
    availState.signalFree();
  }

  private static void assertAvailStateBusy(
      NsdManagerServiceResolver.NsdManagerResolverAvailState availState) {
    boolean acquired = availState.tryAcquireResolver(() -> false, 0L);
    if (acquired) {
      availState.signalFree();
    }
    assertFalse("Expected NsdManagerResolverAvailState to remain busy", acquired);
  }

  private static InetAddress literalInetAddress(String literal) throws Exception {
    return InetAddress.getByAddress(literal, InetAddress.getByName(literal).getAddress());
  }

  private List<NsdManager.DiscoveryListener> captureDiscoveryListeners(String serviceType) {
    List<NsdManager.DiscoveryListener> listeners = Collections.synchronizedList(new ArrayList<>());
    doAnswer(
            invocation -> {
              listeners.add(invocation.getArgument(2));
              return null;
            })
        .when(mockNsdManager)
        .discoverServices(eq(serviceType), eq(NsdManager.PROTOCOL_DNS_SD), any());
    return listeners;
  }

  private static void drainExecutor(ExecutorService executor) throws Exception {
    executor.submit(() -> {}).get(5, TimeUnit.SECONDS);
  }

  private static NsdServiceInfo mockServiceInfo(
      String name, String type, InetAddress host, int port, Map<String, byte[]> attributes) {
    NsdServiceInfo info = mock(NsdServiceInfo.class);
    when(info.getServiceName()).thenReturn(name);
    when(info.getServiceType()).thenReturn(type);
    when(info.getHost()).thenReturn(host);
    when(info.getPort()).thenReturn(port);
    when(info.getAttributes()).thenReturn(attributes);
    return info;
  }

  @Test
  public void defaultConstructorsUseFullOperationalLookupTimeout() {
    Context mockContext = mock(Context.class);
    WifiManager mockWifiManager = mock(WifiManager.class);
    when(mockContext.getSystemService(Context.NSD_SERVICE)).thenReturn(mockNsdManager);
    when(mockContext.getSystemService(Context.WIFI_SERVICE)).thenReturn(mockWifiManager);
    when(mockWifiManager.createMulticastLock(anyString())).thenReturn(mockMulticastLock);

    NsdManagerServiceResolver defaultResolver = new NsdManagerServiceResolver(mockContext);
    assertEquals(45000L, defaultResolver.getTimeoutMs());

    NsdManagerServiceResolver availResolver =
        new NsdManagerServiceResolver(
            mockContext, new NsdManagerServiceResolver.NsdManagerResolverAvailState());
    assertEquals(45000L, availResolver.getTimeoutMs());

    NsdManagerServiceResolver customResolver =
        new NsdManagerServiceResolver(
            mockContext, new NsdManagerServiceResolver.NsdManagerResolverAvailState(), 3000L);
    assertEquals(3000L, customResolver.getTimeoutMs());
    // JVM unit tests default Build.VERSION.SDK_INT to 0 (< 34).
    assertNull(NsdServiceFinderAndResolver.defaultResolutionStopper());
  }

  @Test
  public void delayedThreadDiscoveryAfter5SecondsSucceedsWithinTimeout() throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    NsdManagerServiceResolver resolver =
        createResolver(
            availState,
            NsdManagerServiceResolver.RESOLVE_SERVICE_TIMEOUT,
            new DirectExecutorService(),
            33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());
    assertEquals(1, multicastLockRefCount.get());
    assertEquals(1, fakeScheduler.activeTaskCount());
    assertAvailStateFree(availState);

    // Advance past 5 s and 30 s (to 35 s): discovery must stay active within the 45 s window.
    fakeScheduler.advanceTimeMs(5000L);
    fakeScheduler.advanceTimeMs(7000L);
    fakeScheduler.advanceTimeMs(23000L);
    verify(mockNsdManager, never()).stopServiceDiscovery(any());
    assertEquals(1, multicastLockRefCount.get());
    verifyNoInteractions(mockCallback);

    NsdManager.DiscoveryListener listener = discoveryCaptor.getValue();
    // Unrelated service must be ignored without stopping discovery.
    NsdServiceInfo otherService = mockServiceInfo("OTHER-SERVICE", OPERATIONAL_TYPE, null, 0, null);
    listener.onServiceFound(otherService);
    verify(mockNsdManager, never()).stopServiceDiscovery(any());

    // Target Thread device finally appears via SRP/mDNS (with lowercase hex to verify
    // case-insens.).
    NsdServiceInfo foundService =
        mockServiceInfo(
            OPERATIONAL_INSTANCE.toLowerCase(Locale.ROOT), OPERATIONAL_TYPE, null, 0, null);
    listener.onServiceFound(foundService);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listener);

    listener.onDiscoveryStopped(OPERATIONAL_TYPE);
    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundService), resolveCaptor.capture());
    assertAvailStateBusy(availState);

    InetAddress ipv6Address = literalInetAddress("fd77:b6dd:ef9c:1:b7c9:b908:ba63:4a84");
    Map<String, byte[]> txt =
        Collections.singletonMap("SII", "5000".getBytes(StandardCharsets.UTF_8));
    NsdServiceInfo resolvedService =
        mockServiceInfo(OPERATIONAL_INSTANCE, "." + OPERATIONAL_TYPE, ipv6Address, 5540, txt);
    resolveCaptor.getValue().onServiceResolved(resolvedService);

    verify(mockCallback)
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            eq(ipv6Address.getHostName()),
            eq(ipv6Address.getHostAddress()),
            eq(5540),
            eq(txt),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());

    assertAvailStateFree(availState);
  }

  @Test
  public void synchronousOnDiscoveryStoppedInsideStopServiceDiscoveryResolvesTarget() {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);

    doAnswer(
            invocation -> {
              NsdManager.DiscoveryListener l = invocation.getArgument(0);
              l.onDiscoveryStopped(OPERATIONAL_TYPE);
              return null;
            })
        .when(mockNsdManager)
        .stopServiceDiscovery(any());

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);

    verify(mockNsdManager, times(1)).resolveService(eq(foundService), any());
  }

  @Test
  public void customShortTimeoutStopsDiscoveryAtConfiguredTimeout() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    NsdManagerServiceResolver resolver =
        createResolver(availState, 3000L, new DirectExecutorService(), 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    fakeScheduler.advanceTimeMs(2999L);
    verify(mockNsdManager, never()).stopServiceDiscovery(any());
    assertEquals(1, multicastLockRefCount.get());

    fakeScheduler.advanceTimeMs(1L);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(discoveryCaptor.getValue());
    assertEquals(0, multicastLockRefCount.get());
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));

    // Late callbacks after timeout must be completely ignored without double-releasing locks.
    NsdServiceInfo lateService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(lateService);
    discoveryCaptor.getValue().onDiscoveryStopped(OPERATIONAL_TYPE);
    verify(mockNsdManager, never()).resolveService(any(), any());
    assertEquals(0, multicastLockRefCount.get());

    assertAvailStateFree(availState);
  }

  @Test
  public void timeoutDuringResolutionOnApi34CallsStopServiceResolutionAndIgnoresLateResolve()
      throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    NsdManagerServiceResolver resolver =
        createResolver(availState, 10000L, new DirectExecutorService(), 34);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);
    discoveryCaptor.getValue().onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundService), resolveCaptor.capture());

    fakeScheduler.advanceTimeMs(10000L);
    verify(mockNsdManager, times(1)).stopServiceResolution(resolveCaptor.getValue());
    assertEquals(0, multicastLockRefCount.get());
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));

    // Late resolution callbacks must be ignored without under-locking multicastLock.
    InetAddress ipv6Address = literalInetAddress("fd77::1");
    NsdServiceInfo lateResolved =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null);
    resolveCaptor.getValue().onServiceResolved(lateResolved);
    resolveCaptor.getValue().onResolveFailed(foundService, NsdManager.FAILURE_INTERNAL_ERROR);
    verifyNoMoreInteractions(mockCallback);
    assertEquals(0, multicastLockRefCount.get());
    assertAvailStateFree(availState);
  }

  @Test
  public void timeoutDuringResolutionOnApi33DoesNotCallStopServiceResolution() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    NsdManagerServiceResolver resolver =
        createResolver(availState, 10000L, new DirectExecutorService(), 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);
    discoveryCaptor.getValue().onDiscoveryStopped(OPERATIONAL_TYPE);
    verify(mockNsdManager).resolveService(eq(foundService), any());

    fakeScheduler.advanceTimeMs(10000L);
    verify(mockNsdManager, never()).stopServiceResolution(any());
    assertEquals(0, multicastLockRefCount.get());
    assertAvailStateFree(availState);
  }

  @Test
  public void discoveryOverlapsWhileAnotherLookupIsDiscoveringWithAvailState() throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(availState, 45000L, new DirectExecutorService(), 33);

    resolver.resolve("NODE-A", OPERATIONAL_TYPE, 1L, 2L, mockCallback);
    assertEquals(1, listeners.size());
    assertAvailStateFree(availState);

    // NODE-B must discover and resolve while offline NODE-A stays in discovery.
    resolver.resolve("NODE-B", OPERATIONAL_TYPE, 3L, 4L, mockCallback);
    assertEquals(2, listeners.size());
    assertEquals(2, multicastLockRefCount.get());

    NsdServiceInfo foundB = mockServiceInfo("NODE-B", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(1).onServiceFound(foundB);
    listeners.get(1).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundB), resolveCaptor.capture());
    assertAvailStateBusy(availState);

    InetAddress ipv6Address = literalInetAddress("fd77::b");
    resolveCaptor
        .getValue()
        .onServiceResolved(mockServiceInfo("NODE-B", OPERATIONAL_TYPE, ipv6Address, 5540, null));
    verify(mockCallback)
        .handleServiceResolve(
            eq("NODE-B"),
            eq(OPERATIONAL_TYPE),
            eq(ipv6Address.getHostName()),
            eq(ipv6Address.getHostAddress()),
            eq(5540),
            isNull(),
            eq(3L),
            eq(4L));
    assertAvailStateFree(availState);
    assertEquals(1, multicastLockRefCount.get());
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(0));

    resolver.resolveNoLongerNeeded("NODE-B");
    resolver.resolveNoLongerNeeded("NODE-A");
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(0));
    assertEquals(0, multicastLockRefCount.get());
    verifyNoMoreInteractions(mockCallback);
  }

  @Test
  public void resolveServiceSerializesOnAvailStateAndUnblocksWhenFirstCompletes() throws Exception {
    CountDownLatch secondWaiterChecked = new CountDownLatch(1);
    AtomicInteger blockingCalls = new AtomicInteger(0);
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState() {
          @Override
          boolean tryAcquireResolver(BooleanSupplier isCancelled, long timeoutNanos) {
            if (timeoutNanos > 0L && blockingCalls.incrementAndGet() == 2) {
              return super.tryAcquireResolver(
                  () -> {
                    boolean cancelled = isCancelled.getAsBoolean();
                    secondWaiterChecked.countDown();
                    return cancelled;
                  },
                  timeoutNanos);
            }
            return super.tryAcquireResolver(isCancelled, timeoutNanos);
          }
        };
    ExecutorService bgExecutor = Executors.newSingleThreadExecutor();
    try {
      List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
      List<NsdManager.ResolveListener> resolveListeners =
          Collections.synchronizedList(new ArrayList<>());
      CountDownLatch secondResolveStarted = new CountDownLatch(1);
      doAnswer(
              invocation -> {
                resolveListeners.add(invocation.getArgument(1));
                if (resolveListeners.size() == 2) {
                  secondResolveStarted.countDown();
                }
                return null;
              })
          .when(mockNsdManager)
          .resolveService(any(), any());

      NsdManagerServiceResolver resolver = createResolver(availState, 45000L, bgExecutor, 33);
      resolver.resolve("NODE-A", OPERATIONAL_TYPE, 1L, 2L, mockCallback);
      resolver.resolve("NODE-B", OPERATIONAL_TYPE, 3L, 4L, mockCallback);

      NsdServiceInfo foundA = mockServiceInfo("NODE-A", OPERATIONAL_TYPE, null, 0, null);
      listeners.get(0).onServiceFound(foundA);
      listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
      drainExecutor(bgExecutor);
      assertEquals(1, resolveListeners.size());
      assertAvailStateBusy(availState);

      NsdServiceInfo foundB = mockServiceInfo("NODE-B", OPERATIONAL_TYPE, null, 0, null);
      listeners.get(1).onServiceFound(foundB);
      listeners.get(1).onDiscoveryStopped(OPERATIONAL_TYPE);
      assertTrue(secondWaiterChecked.await(5, TimeUnit.SECONDS));
      assertEquals(1, resolveListeners.size());

      // A third lookup can still start discovery while bgExecutor waits on availState.
      resolver.resolve("NODE-C", OPERATIONAL_TYPE, 5L, 6L, mockCallback);
      assertEquals(3, listeners.size());

      resolveListeners.get(0).onResolveFailed(foundA, NsdManager.FAILURE_INTERNAL_ERROR);
      assertTrue(secondResolveStarted.await(5, TimeUnit.SECONDS));
      drainExecutor(bgExecutor);
      assertEquals(2, resolveListeners.size());

      resolveListeners.get(1).onResolveFailed(foundB, NsdManager.FAILURE_INTERNAL_ERROR);
      assertAvailStateFree(availState);
      resolver.resolveNoLongerNeeded("NODE-C");
      assertEquals(0, multicastLockRefCount.get());
    } finally {
      bgExecutor.shutdownNow();
    }
  }

  @Test
  public void cancelWhileWaitingForAvailStateWakesWaiterWithoutCallingResolveService()
      throws Exception {
    CountDownLatch waiterChecked = new CountDownLatch(1);
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState() {
          @Override
          boolean tryAcquireResolver(BooleanSupplier isCancelled, long timeoutNanos) {
            if (timeoutNanos > 0L) {
              return super.tryAcquireResolver(
                  () -> {
                    boolean cancelled = isCancelled.getAsBoolean();
                    waiterChecked.countDown();
                    return cancelled;
                  },
                  timeoutNanos);
            }
            return super.tryAcquireResolver(isCancelled, timeoutNanos);
          }
        };
    assertTrue(availState.tryAcquireResolver(() -> false, 0L));
    ExecutorService bgExecutor = Executors.newSingleThreadExecutor();
    try {
      List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
      NsdManagerServiceResolver resolver = createResolver(availState, 45000L, bgExecutor, 33);
      resolver.resolve("NODE-B", OPERATIONAL_TYPE, 3L, 4L, mockCallback);

      NsdServiceInfo foundB = mockServiceInfo("NODE-B", OPERATIONAL_TYPE, null, 0, null);
      listeners.get(0).onServiceFound(foundB);
      listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
      assertTrue(waiterChecked.await(5, TimeUnit.SECONDS));

      resolver.resolveNoLongerNeeded("NODE-B");
      // bgExecutor must drain immediately while the external holder still owns availState.
      drainExecutor(bgExecutor);

      verify(mockNsdManager, never()).resolveService(any(), any());
      assertEquals(0, multicastLockRefCount.get());
      assertEquals(0, fakeScheduler.activeTaskCount());
      verifyNoInteractions(mockCallback);
      assertAvailStateBusy(availState);
    } finally {
      availState.signalFree();
      bgExecutor.shutdownNow();
    }
  }

  @Test
  public void timeoutWhileWaitingForAvailStateWakesWaiterAndNotifiesFailure() throws Exception {
    CountDownLatch waiterChecked = new CountDownLatch(1);
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState() {
          @Override
          boolean tryAcquireResolver(BooleanSupplier isCancelled, long timeoutNanos) {
            if (timeoutNanos > 0L) {
              return super.tryAcquireResolver(
                  () -> {
                    boolean cancelled = isCancelled.getAsBoolean();
                    waiterChecked.countDown();
                    return cancelled;
                  },
                  timeoutNanos);
            }
            return super.tryAcquireResolver(isCancelled, timeoutNanos);
          }
        };
    assertTrue(availState.tryAcquireResolver(() -> false, 0L));
    ExecutorService bgExecutor = Executors.newSingleThreadExecutor();
    try {
      List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
      NsdManagerServiceResolver resolver = createResolver(availState, 10000L, bgExecutor, 33);
      resolver.resolve(
          OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

      fakeScheduler.advanceTimeMs(2000L);
      NsdServiceInfo found = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
      listeners.get(0).onServiceFound(found);
      listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
      assertTrue(waiterChecked.await(5, TimeUnit.SECONDS));

      fakeScheduler.advanceTimeMs(8000L);
      drainExecutor(bgExecutor);

      verify(mockNsdManager, never()).resolveService(any(), any());
      assertEquals(0, multicastLockRefCount.get());
      verify(mockCallback, times(1))
          .handleServiceResolve(
              eq(OPERATIONAL_INSTANCE),
              eq(OPERATIONAL_TYPE),
              isNull(),
              isNull(),
              eq(0),
              isNull(),
              eq(CALLBACK_HANDLE),
              eq(CONTEXT_HANDLE));
      assertAvailStateBusy(availState);
    } finally {
      availState.signalFree();
      bgExecutor.shutdownNow();
    }
  }

  @Test
  public void cancelAfterAcquiringAvailStateBeforeResolveServiceSkipsResolveAndFreesSlot() {
    AtomicReference<NsdManagerServiceResolver> resolverRef = new AtomicReference<>();
    AtomicBoolean triggered = new AtomicBoolean(false);
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState() {
          @Override
          boolean tryAcquireResolver(BooleanSupplier isCancelled, long timeoutNanos) {
            boolean acquired = super.tryAcquireResolver(isCancelled, timeoutNanos);
            if (acquired && timeoutNanos > 0L && triggered.compareAndSet(false, true)) {
              resolverRef.get().resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
            }
            return acquired;
          }
        };
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(availState, 45000L, new DirectExecutorService(), 33);
    resolverRef.set(resolver);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);
    NsdServiceInfo found = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    verify(mockNsdManager, never()).resolveService(any(), any());
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());
    verifyNoInteractions(mockCallback);
    assertAvailStateFree(availState);
  }

  @Test
  public void concurrentDiscoveriesAreCappedAndQueuedLookupCanBeCancelledBeforeStart() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);

    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("NODE-" + i, OPERATIONAL_TYPE, i + 1L, 10L, mockCallback);
    }
    resolver.resolve("NODE-CANCELLED", OPERATIONAL_TYPE, 100L, 10L, mockCallback);
    resolver.resolve("NODE-NEXT", OPERATIONAL_TYPE, 101L, 10L, mockCallback);
    assertEquals(cap, listeners.size());
    assertEquals(cap, multicastLockRefCount.get());

    // Cancel NODE-CANCELLED while queued; it must never start discovery.
    resolver.resolveNoLongerNeeded("NODE-CANCELLED");
    assertEquals(0, resolver.activeResolverCount("NODE-CANCELLED"));

    // Finishing discovery on NODE-0 (entering RESOLVING) frees a discovery slot for NODE-NEXT.
    NsdServiceInfo found0 = mockServiceInfo("NODE-0", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found0);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    assertEquals(cap + 1, listeners.size());

    // Confirm the newly started listener belongs to NODE-NEXT, not NODE-CANCELLED.
    NsdServiceInfo foundNext = mockServiceInfo("NODE-NEXT", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(cap).onServiceFound(foundNext);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(cap));
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void resolveNoLongerNeededDuringResolutionOnApi34StopsResolutionWithoutCallback() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    NsdManagerServiceResolver resolver =
        createResolver(availState, 45000L, new DirectExecutorService(), 34);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);
    discoveryCaptor.getValue().onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundService), resolveCaptor.capture());

    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceResolution(resolveCaptor.getValue());
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
    // Slot and timeout stay active until Android confirms resolution stopped.
    assertAvailStateBusy(availState);
    assertEquals(1, fakeScheduler.activeTaskCount());
    verifyNoInteractions(mockCallback);

    resolveCaptor.getValue().onResolutionStopped(foundService);
    assertAvailStateFree(availState);
    assertEquals(0, fakeScheduler.activeTaskCount());
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void cancelDuringResolutionOnApi34ReleasesSlotOnStopResolutionFailedAndWhenStopThrows() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    List<NsdManager.ResolveListener> resolveListeners = new ArrayList<>();
    doAnswer(
            invocation -> {
              resolveListeners.add(invocation.getArgument(1));
              return null;
            })
        .when(mockNsdManager)
        .resolveService(any(), any());
    NsdManagerServiceResolver resolver =
        createResolver(availState, 10000L, new DirectExecutorService(), 34);

    // Case 1: onStopResolutionFailed is terminal and releases the slot.
    resolver.resolve("NODE-1", OPERATIONAL_TYPE, 1L, 2L, mockCallback);
    NsdServiceInfo found1 = mockServiceInfo("NODE-1", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    resolver.resolveNoLongerNeeded("NODE-1");
    assertAvailStateBusy(availState);

    resolveListeners
        .get(0)
        .onStopResolutionFailed(found1, NsdManager.FAILURE_OPERATION_NOT_RUNNING);
    assertAvailStateFree(availState);
    assertEquals(0, fakeScheduler.activeTaskCount());

    // Case 2: stopServiceResolution throws; slot remains held until terminal callback arrives.
    doThrow(new IllegalArgumentException("listener not registered"))
        .when(mockNsdManager)
        .stopServiceResolution(any());
    resolver.resolve("NODE-2", OPERATIONAL_TYPE, 3L, 4L, mockCallback);
    NsdServiceInfo found2 = mockServiceInfo("NODE-2", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(1).onServiceFound(found2);
    listeners.get(1).onDiscoveryStopped(OPERATIONAL_TYPE);
    resolver.resolveNoLongerNeeded("NODE-2");
    assertAvailStateBusy(availState);
    assertEquals(1, fakeScheduler.activeTaskCount());

    resolveListeners.get(1).onResolveFailed(found2, NsdManager.FAILURE_INTERNAL_ERROR);
    assertAvailStateFree(availState);
    assertEquals(0, fakeScheduler.activeTaskCount());
    assertEquals(0, multicastLockRefCount.get());
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void cancelDuringResolutionOnApi33HoldsSlotUntilTerminalCallbackOrTimeout()
      throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    List<NsdManager.ResolveListener> resolveListeners = new ArrayList<>();
    doAnswer(
            invocation -> {
              resolveListeners.add(invocation.getArgument(1));
              return null;
            })
        .when(mockNsdManager)
        .resolveService(any(), any());
    NsdManagerServiceResolver resolver =
        createResolver(availState, 10000L, new DirectExecutorService(), 33);

    // Case 1: terminal onServiceResolved releases the slot and suppresses the callback.
    resolver.resolve("NODE-1", OPERATIONAL_TYPE, 1L, 2L, mockCallback);
    NsdServiceInfo found1 = mockServiceInfo("NODE-1", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    resolver.resolveNoLongerNeeded("NODE-1");
    verify(mockNsdManager, never()).stopServiceResolution(any());
    assertEquals(0, resolver.activeResolverCount("NODE-1"));
    assertEquals(0, multicastLockRefCount.get());
    assertAvailStateBusy(availState);
    assertEquals(1, fakeScheduler.activeTaskCount());

    resolveListeners
        .get(0)
        .onServiceResolved(
            mockServiceInfo("NODE-1", OPERATIONAL_TYPE, literalInetAddress("fd77::1"), 5540, null));
    assertAvailStateFree(availState);
    assertEquals(0, fakeScheduler.activeTaskCount());

    // Case 2: hung platform resolve is bounded by the remaining timeout without calling back.
    resolver.resolve("NODE-2", OPERATIONAL_TYPE, 3L, 4L, mockCallback);
    NsdServiceInfo found2 = mockServiceInfo("NODE-2", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(1).onServiceFound(found2);
    listeners.get(1).onDiscoveryStopped(OPERATIONAL_TYPE);
    fakeScheduler.advanceTimeMs(3000L);
    resolver.resolveNoLongerNeeded("NODE-2");
    assertAvailStateBusy(availState);

    fakeScheduler.advanceTimeMs(6999L);
    assertAvailStateBusy(availState);
    fakeScheduler.advanceTimeMs(1L);
    assertAvailStateFree(availState);
    assertEquals(0, fakeScheduler.activeTaskCount());
    assertEquals(0, multicastLockRefCount.get());
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void cancelDuringResolutionWithoutAvailStateCancelsTimeoutImmediately() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 34);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);
    NsdServiceInfo found = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    verify(mockNsdManager).resolveService(eq(found), any());

    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceResolution(any());
    assertEquals(0, fakeScheduler.activeTaskCount());
    assertEquals(0, multicastLockRefCount.get());
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void resolveServiceRuntimeExceptionReleasesAvailStateAndNotifiesFailure() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    doThrow(new IllegalArgumentException("bad service info"))
        .when(mockNsdManager)
        .resolveService(any(), any());
    NsdManagerServiceResolver resolver =
        createResolver(availState, 45000L, new DirectExecutorService(), 34);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);
    NsdServiceInfo found = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    verify(mockNsdManager, never()).stopServiceResolution(any());
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());
    assertAvailStateFree(availState);
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
  }

  @Test
  public void onStartDiscoveryFailedCleansUpWithoutCallingStopServiceDiscovery() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    NsdManagerServiceResolver resolver =
        createResolver(availState, 45000L, new DirectExecutorService(), 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    discoveryCaptor
        .getValue()
        .onStartDiscoveryFailed(OPERATIONAL_TYPE, NsdManager.FAILURE_INTERNAL_ERROR);

    verify(mockNsdManager, never()).stopServiceDiscovery(any());
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertAvailStateFree(availState);
  }

  @Test
  public void onStopDiscoveryFailedAfterTargetFoundStillResolvesService() throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);
    discoveryCaptor
        .getValue()
        .onStopDiscoveryFailed(OPERATIONAL_TYPE, NsdManager.FAILURE_INTERNAL_ERROR);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(foundService), resolveCaptor.capture());

    InetAddress ipv6Address = literalInetAddress("fd77::42");
    NsdServiceInfo resolvedService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null);
    resolveCaptor.getValue().onServiceResolved(resolvedService);

    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            eq(ipv6Address.getHostName()),
            eq(ipv6Address.getHostAddress()),
            eq(5540),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void onServiceResolvedWithNullHostNotifiesFailureAndSignalsAvailStateEvenIfLockNotHeld() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    MulticastLock notHeldLock = mock(MulticastLock.class);
    when(notHeldLock.isHeld()).thenReturn(false);

    NsdManagerServiceResolver resolver =
        createResolver(
            notHeldLock, availState, 45000L, new DirectExecutorService(), fakeScheduler, 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);
    discoveryCaptor.getValue().onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundService), resolveCaptor.capture());

    NsdServiceInfo nullHostService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 5540, null);
    resolveCaptor.getValue().onServiceResolved(nullHostService);

    verify(notHeldLock, never()).release();
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    // AvailState must still be signaled free even though multicastLock.isHeld() returned false.
    assertAvailStateFree(availState);
  }

  @Test
  public void discoverServicesRuntimeExceptionCleansUpResources() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    doThrow(new IllegalArgumentException("bad service type"))
        .when(mockNsdManager)
        .discoverServices(any(), eq(NsdManager.PROTOCOL_DNS_SD), any());

    NsdManagerServiceResolver resolver =
        createResolver(availState, 45000L, new DirectExecutorService(), 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertAvailStateFree(availState);
  }

  @Test
  public void concurrentResolvesWithoutAvailStateDoNotStealMulticastLock() {
    NsdManagerServiceResolver resolver =
        createResolver(null, 3000L, new DirectExecutorService(), 33);

    resolver.resolve("NODE-1", OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    assertEquals(1, multicastLockRefCount.get());

    fakeScheduler.advanceTimeMs(1000L);
    resolver.resolve("NODE-2", OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    assertEquals(2, multicastLockRefCount.get());

    // At t = 3000ms, NODE-1 times out: refcount drops 2 -> 1 (NODE-2 keeps its lock).
    fakeScheduler.advanceTimeMs(2000L);
    assertEquals(1, multicastLockRefCount.get());

    // Calling cancel on already-timed-out NODE-1 must NOT steal NODE-2's lock.
    resolver.resolveNoLongerNeeded("NODE-1");
    assertEquals(1, multicastLockRefCount.get());

    // At t = 4000ms, NODE-2 times out: refcount drops 1 -> 0.
    fakeScheduler.advanceTimeMs(1000L);
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void
      multicastLockAcquireRuntimeExceptionFreesAvailStateCleansActiveMapAndNotifiesFailure() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    MulticastLock failingLock = mock(MulticastLock.class);
    doThrow(new SecurityException("missing CHANGE_WIFI_MULTICAST_STATE"))
        .when(failingLock)
        .acquire();

    NsdManagerServiceResolver resolver =
        createResolver(
            failingLock, availState, 45000L, new DirectExecutorService(), fakeScheduler, 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    verify(mockNsdManager, never()).discoverServices(any(), eq(NsdManager.PROTOCOL_DNS_SD), any());
    verify(failingLock, never()).release();
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, fakeScheduler.activeTaskCount());
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertAvailStateFree(availState);
  }

  @Test
  public void timeoutSchedulerRuntimeExceptionReleasesLockFreesAvailStateAndNotifiesFailure() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    ScheduledExecutorService failingScheduler = mock(ScheduledExecutorService.class);
    doAnswer(
            invocation -> {
              ((Runnable) invocation.getArgument(0)).run();
              return null;
            })
        .when(failingScheduler)
        .execute(any(Runnable.class));
    when(failingScheduler.schedule(any(Runnable.class), eq(45000L), eq(TimeUnit.MILLISECONDS)))
        .thenThrow(new RejectedExecutionException("scheduler shut down"));

    NsdManagerServiceResolver resolver =
        createResolver(
            mockMulticastLock,
            availState,
            45000L,
            new DirectExecutorService(),
            failingScheduler,
            33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    verify(mockNsdManager, never()).discoverServices(any(), eq(NsdManager.PROTOCOL_DNS_SD), any());
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertAvailStateFree(availState);
  }

  @Test
  public void multicastLockReleaseRuntimeExceptionStillFreesAvailStateOnResolve() throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    MulticastLock failingReleaseLock = mock(MulticastLock.class);
    when(failingReleaseLock.isHeld()).thenReturn(true);
    doThrow(new RuntimeException("under-locked")).when(failingReleaseLock).release();

    NsdManagerServiceResolver resolver =
        createResolver(
            failingReleaseLock, availState, 45000L, new DirectExecutorService(), fakeScheduler, 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    ArgumentCaptor<NsdManager.DiscoveryListener> discoveryCaptor =
        ArgumentCaptor.forClass(NsdManager.DiscoveryListener.class);
    verify(mockNsdManager)
        .discoverServices(
            eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), discoveryCaptor.capture());

    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    discoveryCaptor.getValue().onServiceFound(foundService);
    discoveryCaptor.getValue().onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundService), resolveCaptor.capture());

    InetAddress ipv6Address = literalInetAddress("fd77::99");
    NsdServiceInfo resolvedService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null);
    resolveCaptor.getValue().onServiceResolved(resolvedService);

    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            eq(ipv6Address.getHostName()),
            eq(ipv6Address.getHostAddress()),
            eq(5540),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertAvailStateFree(availState);
  }

  @Test
  public void multicastLockReleaseRuntimeExceptionStillFreesAvailStateOnTimeout() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    MulticastLock failingReleaseLock = mock(MulticastLock.class);
    when(failingReleaseLock.isHeld()).thenReturn(true);
    doThrow(new RuntimeException("under-locked")).when(failingReleaseLock).release();
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    NsdManagerServiceResolver resolver =
        createResolver(
            failingReleaseLock, availState, 3000L, new DirectExecutorService(), fakeScheduler, 33);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);
    NsdServiceInfo found = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    assertAvailStateBusy(availState);

    fakeScheduler.advanceTimeMs(3000L);

    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(CALLBACK_HANDLE),
            eq(CONTEXT_HANDLE));
    assertAvailStateFree(availState);
  }

  @Test
  public void resolveNoLongerNeededKeepsConcurrentSamePeerResolversUntilLastConsumerLeaves()
      throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    assertEquals(2, listeners.size());
    assertEquals(2, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(2, multicastLockRefCount.get());

    // First release drops the consumer count from 2 to 1; both active finders stay running so an
    // earlier in-progress finder is not discarded while another consumer still waits.
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, never()).stopServiceDiscovery(any());
    assertEquals(2, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(2, multicastLockRefCount.get());

    // Earlier finder resolves and delivers its result.
    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(foundService);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(foundService), resolveCaptor.capture());

    InetAddress ipv6Address = literalInetAddress("fd77::1234");
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(OPERATIONAL_TYPE),
            eq(ipv6Address.getHostName()),
            eq(ipv6Address.getHostAddress()),
            eq(5540),
            isNull(),
            eq(1L),
            eq(10L));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    // Second release drops the consumer count to 0 and cancels the remaining finder.
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());

    // An extra release is a no-op and must not affect a later lookup.
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 3L, 30L, mockCallback);
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(2));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void delayedResolveNoLongerNeededAfterFastCompletionDoesNotCancelNewerLookupForSameKey()
      throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    // Lookup 1 starts at t = 0 and resolves at t = 50 ms (< 200 ms minLookupTime).
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    fakeScheduler.advanceTimeMs(50L);
    NsdServiceInfo found1 = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(found1), resolveCaptor.capture());

    InetAddress ipv6Address = literalInetAddress("fd77::5678");
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    // Lookup 2 starts at t = 100 ms while Lookup 1 is still inside minLookupTime.
    fakeScheduler.advanceTimeMs(50L);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    assertEquals(2, listeners.size());
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(1, multicastLockRefCount.get());

    // At t = 200 ms, Lookup 1's release drops consumer count from 2 to 1 and keeps Lookup 2 active.
    fakeScheduler.advanceTimeMs(100L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(1));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(1, multicastLockRefCount.get());

    // At t = 250 ms, Lookup 2's release drops consumer count to 0 and stops Lookup 2.
    fakeScheduler.advanceTimeMs(50L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void delayedResolveNoLongerNeededPastTwoSecondsDoesNotCancelNewerLookup()
      throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    // Lookup A resolves at 50 ms with a 3000 ms native minLookupTime.
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    fakeScheduler.advanceTimeMs(50L);
    NsdServiceInfo found1 = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(found1), resolveCaptor.capture());
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(
                OPERATIONAL_INSTANCE,
                OPERATIONAL_TYPE,
                literalInetAddress("fd77::abcd"),
                5540,
                null));

    // Lookup B starts at 2500 ms; Lookup A's release at 3000 ms must not cancel B.
    fakeScheduler.advanceTimeMs(2450L);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    fakeScheduler.advanceTimeMs(500L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(1));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void failedOperationalLookupDelayedCancelDoesNotCancelNewerLookup() {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    // Lookup A fails in onResolveFailed while native code still holds A until its 45 s deadline.
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    NsdServiceInfo foundA = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(foundA);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundA), resolveCaptor.capture());
    resolveCaptor.getValue().onResolveFailed(foundA, NsdManager.FAILURE_INTERNAL_ERROR);
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    // Lookup B starts at 10 s; A's delayed release at 45 s must leave B active.
    fakeScheduler.advanceTimeMs(10000L);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    fakeScheduler.advanceTimeMs(35000L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(1));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
  }

  @Test
  public void shortCustomTimeoutDelayedCancelDoesNotCancelNewerLookup() {
    NsdManagerServiceResolver resolver =
        createResolver(null, 3000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    fakeScheduler.advanceTimeMs(3000L);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(0));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    // Lookup B starts at 44 s; A's native 45 s release must not cancel B.
    fakeScheduler.advanceTimeMs(41000L);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    fakeScheduler.advanceTimeMs(1000L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(1));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
  }

  @Test
  public void completionRacingWithResolveNoLongerNeededDoesNotSwallowNextCancel() throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    NsdServiceInfo found1 = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(found1), resolveCaptor.capture());

    // Invoke resolveNoLongerNeeded after R1 enters FINISHED (during future.cancel) and before
    // onComplete removes R1 from mActiveResolvers.
    fakeScheduler.setOnNextCancel(() -> resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE));
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(
                OPERATIONAL_INSTANCE,
                OPERATIONAL_TYPE,
                literalInetAddress("fd77::22"),
                5540,
                null));

    // R2's cancellation must not be absorbed by R1's late onComplete.
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void nonOperationalResolveWithMatchingInstanceNameIsNotCancelled() throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> commissionableListeners =
        captureDiscoveryListeners(COMMISSIONABLE_TYPE);
    List<NsdManager.DiscoveryListener> operationalListeners =
        captureDiscoveryListeners(OPERATIONAL_TYPE);

    resolver.resolve(OPERATIONAL_INSTANCE, COMMISSIONABLE_TYPE, 1L, 10L, mockCallback);
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(operationalListeners.get(0));
    verify(mockNsdManager, never()).stopServiceDiscovery(commissionableListeners.get(0));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(1, multicastLockRefCount.get());

    // The commissionable lookup still resolves and delivers its callback to release its context.
    NsdServiceInfo found =
        mockServiceInfo(OPERATIONAL_INSTANCE, COMMISSIONABLE_TYPE, null, 0, null);
    commissionableListeners.get(0).onServiceFound(found);
    commissionableListeners.get(0).onDiscoveryStopped(COMMISSIONABLE_TYPE);
    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(found), resolveCaptor.capture());
    InetAddress ipv6Address = literalInetAddress("fd77::c");
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(OPERATIONAL_INSTANCE, COMMISSIONABLE_TYPE, ipv6Address, 5540, null));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq(OPERATIONAL_INSTANCE),
            eq(COMMISSIONABLE_TYPE),
            eq(ipv6Address.getHostName()),
            eq(ipv6Address.getHostAddress()),
            eq(5540),
            isNull(),
            eq(1L),
            eq(10L));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void rejectedStartSubmissionRollsBackOperationalConsumerCountAndSlot() {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    fakeScheduler.setRejectExecute(true);
    try {
      resolver.resolve(
          OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);
      fail("Expected RejectedExecutionException");
    } catch (RejectedExecutionException expected) {
      // Expected when the scheduler rejects start submission.
    }
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    verifyNoInteractions(mockCallback);

    fakeScheduler.setRejectExecute(false);
    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(0));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());

    // Confirm the rejected submission did not leak a discovery slot.
    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("SLOT-" + i, OPERATIONAL_TYPE, 200L + i, 10L, mockCallback);
    }
    assertEquals(1 + cap, listeners.size());
  }

  @Test
  public void resolveNoLongerNeededDispatchesCancelOnSchedulerWithoutBlockingCaller() {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);

    resolver.resolve("NODE-A", OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    assertEquals(1, listeners.size());

    fakeScheduler.setDeferExecute(true);
    resolver.resolveNoLongerNeeded("NODE-A");
    assertEquals(0, resolver.activeResolverCount("NODE-A"));
    verify(mockNsdManager, never()).stopServiceDiscovery(any());
    assertEquals(1, multicastLockRefCount.get());

    // A lookup cancelled before its queued start runs must not invoke discoverServices.
    resolver.resolve("NODE-B", OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    resolver.resolveNoLongerNeeded("NODE-B");

    fakeScheduler.drainExecuted();
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(0));
    assertEquals(1, listeners.size());
    assertEquals(0, multicastLockRefCount.get());
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void cancelDuringMulticastLockAcquireReleasesLockWithoutStartingDiscovery() {
    AtomicReference<NsdManagerServiceResolver> resolverRef = new AtomicReference<>();
    MulticastLock racingLock = createRefCountedMulticastLock(multicastLockRefCount);
    doAnswer(
            invocation -> {
              multicastLockRefCount.incrementAndGet();
              resolverRef.get().resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
              return null;
            })
        .when(racingLock)
        .acquire();

    NsdManagerServiceResolver resolver =
        createResolver(racingLock, null, 45000L, new DirectExecutorService(), fakeScheduler, 33);
    resolverRef.set(resolver);

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

    verify(mockNsdManager, never()).discoverServices(any(), eq(NsdManager.PROTOCOL_DNS_SD), any());
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void queuedLookupExpiresWhileQueuedNotifyingFailureAndCleaningTracking() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    List<NsdManager.DiscoveryListener> commissionableListeners =
        captureDiscoveryListeners(COMMISSIONABLE_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 10000L, new DirectExecutorService(), 33);

    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("ACTIVE-" + i, OPERATIONAL_TYPE, i + 1L, 10L, mockCallback);
    }
    resolver.resolve("QUEUED-OP", OPERATIONAL_TYPE, 100L, 1000L, mockCallback);
    resolver.resolve("QUEUED-COMM", COMMISSIONABLE_TYPE, 101L, 1001L, mockCallback);

    assertEquals(cap, listeners.size());
    assertEquals(0, commissionableListeners.size());
    assertEquals(cap, multicastLockRefCount.get());
    assertEquals(1, resolver.activeResolverCount("QUEUED-OP"));
    assertEquals(cap + 2, fakeScheduler.activeTaskCount());

    fakeScheduler.advanceTimeMs(10000L);

    // Neither queued lookup ever started discovery; both expired and notified failure.
    assertEquals(cap, listeners.size());
    assertEquals(0, commissionableListeners.size());
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, resolver.activeResolverCount("QUEUED-OP"));
    assertEquals(0, fakeScheduler.activeTaskCount());
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq("QUEUED-OP"),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(100L),
            eq(1000L));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq("QUEUED-COMM"),
            eq(COMMISSIONABLE_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(101L),
            eq(1001L));
  }

  @Test
  public void promotedQueuedLookupUsesRemainingTimeoutBudget() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 10000L, new DirectExecutorService(), 33);

    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("ACTIVE-" + i, OPERATIONAL_TYPE, i + 1L, 10L, mockCallback);
    }

    fakeScheduler.advanceTimeMs(2000L);
    resolver.resolve("QUEUED-PROMOTED", OPERATIONAL_TYPE, 200L, 2000L, mockCallback);
    assertEquals(cap, listeners.size());

    // Complete ACTIVE-0 discovery at t=5000ms so QUEUED-PROMOTED starts with 7000ms left.
    fakeScheduler.advanceTimeMs(3000L);
    NsdServiceInfo found0 = mockServiceInfo("ACTIVE-0", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found0);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    assertEquals(cap + 1, listeners.size());

    // Advance to t=11999ms (1ms before QUEUED-PROMOTED's submission-time deadline of t=12000ms).
    fakeScheduler.advanceTimeMs(6999L);
    assertEquals(1, resolver.activeResolverCount("QUEUED-PROMOTED"));
    verify(mockCallback, never())
        .handleServiceResolve(
            eq("QUEUED-PROMOTED"), any(), any(), any(), eq(0), any(), eq(200L), eq(2000L));

    // Advance 1ms to t=12000ms: QUEUED-PROMOTED must time out now, not at t=15000ms.
    fakeScheduler.advanceTimeMs(1L);
    assertEquals(0, resolver.activeResolverCount("QUEUED-PROMOTED"));
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(cap));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq("QUEUED-PROMOTED"),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(200L),
            eq(2000L));
  }

  @Test
  public void promotedQueuedLookupAlreadyExpiredSkipsDiscoveryAndPromotesNext() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 10000L, new DirectExecutorService(), 33);

    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("ACTIVE-" + i, OPERATIONAL_TYPE, i + 1L, 10L, mockCallback);
    }
    resolver.resolve("QUEUED-EXPIRED", OPERATIONAL_TYPE, 300L, 3000L, mockCallback);

    // Move clock to Q1's deadline without running its scheduled timeout task yet, then queue Q2.
    fakeScheduler.advanceClockWithoutRunningTasksMs(10000L);
    resolver.resolve("QUEUED-FRESH", OPERATIONAL_TYPE, 301L, 3001L, mockCallback);

    // Free a discovery slot: Q1 is promoted, sees getDelay <= 0, skips discovery, notifies failure,
    // and frees the slot so Q2 starts discovery.
    NsdServiceInfo found0 = mockServiceInfo("ACTIVE-0", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found0);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    assertEquals(cap + 1, listeners.size());
    assertEquals(0, resolver.activeResolverCount("QUEUED-EXPIRED"));
    assertEquals(1, resolver.activeResolverCount("QUEUED-FRESH"));
    verify(mockCallback, times(1))
        .handleServiceResolve(
            eq("QUEUED-EXPIRED"),
            eq(OPERATIONAL_TYPE),
            isNull(),
            isNull(),
            eq(0),
            isNull(),
            eq(300L),
            eq(3000L));

    // Confirm the newly started listener belongs to QUEUED-FRESH, not QUEUED-EXPIRED.
    NsdServiceInfo foundFresh = mockServiceInfo("QUEUED-FRESH", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(cap).onServiceFound(foundFresh);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(cap));
  }

  @Test
  public void queuedLookupCancelledBeforeExpiryCancelsTimeoutTask() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 10000L, new DirectExecutorService(), 33);

    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("ACTIVE-" + i, OPERATIONAL_TYPE, i + 1L, 10L, mockCallback);
    }
    resolver.resolve("QUEUED-CANCEL", OPERATIONAL_TYPE, 400L, 4000L, mockCallback);
    assertEquals(cap + 1, fakeScheduler.activeTaskCount());

    resolver.resolveNoLongerNeeded("QUEUED-CANCEL");

    assertEquals(cap, fakeScheduler.activeTaskCount());
    assertEquals(cap, listeners.size());
    assertEquals(0, resolver.activeResolverCount("QUEUED-CANCEL"));
    verifyNoInteractions(mockCallback);
  }

  @Test
  public void rejectedTimeoutScheduleForQueuedLookupRollsBackTracking() {
    List<NsdManager.DiscoveryListener> listeners = captureDiscoveryListeners(OPERATIONAL_TYPE);
    NsdManagerServiceResolver resolver =
        createResolver(null, 10000L, new DirectExecutorService(), 33);

    int cap = NsdManagerServiceResolver.MAX_CONCURRENT_DISCOVERIES;
    for (int i = 0; i < cap; i++) {
      resolver.resolve("ACTIVE-" + i, OPERATIONAL_TYPE, i + 1L, 10L, mockCallback);
    }

    fakeScheduler.setRejectSchedule(true);
    try {
      resolver.resolve("QUEUED-REJECTED", OPERATIONAL_TYPE, 500L, 5000L, mockCallback);
      fail("Expected RejectedExecutionException");
    } catch (RejectedExecutionException expected) {
      // Expected when timeout scheduling for the queued lookup is rejected.
    }
    assertEquals(0, resolver.activeResolverCount("QUEUED-REJECTED"));
    assertEquals(cap, fakeScheduler.activeTaskCount());
    verifyNoInteractions(mockCallback);

    // Subsequent queued lookup works once the scheduler accepts tasks again.
    fakeScheduler.setRejectSchedule(false);
    resolver.resolve("QUEUED-OK", OPERATIONAL_TYPE, 501L, 5001L, mockCallback);
    assertEquals(1, resolver.activeResolverCount("QUEUED-OK"));
    assertEquals(cap + 1, fakeScheduler.activeTaskCount());

    NsdServiceInfo found0 = mockServiceInfo("ACTIVE-0", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found0);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);
    assertEquals(cap + 1, listeners.size());
    NsdServiceInfo foundOk = mockServiceInfo("QUEUED-OK", OPERATIONAL_TYPE, null, 0, null);
    listeners.get(cap).onServiceFound(foundOk);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(cap));
  }

  @Test
  public void tryAcquireResolverRefusesSlotWhenWaitBudgetExpiresEvenIfFreed() {
    for (long remainingAfterWait : new long[] {0L, -1L}) {
      NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
          new NsdManagerServiceResolver.NsdManagerResolverAvailState() {
            @Override
            long awaitNanos(long nanos) {
              signalFree();
              return remainingAfterWait;
            }
          };
      assertTrue(availState.tryAcquireResolver(() -> false, 0L));

      boolean acquired = availState.tryAcquireResolver(() -> false, 1000L);

      assertFalse(
          "Expected tryAcquireResolver to refuse slot when awaitNanos returned "
              + remainingAfterWait,
          acquired);
      assertAvailStateFree(availState);
    }
  }

  @Test
  public void tryAcquireResolverZeroTimeProbeStillSucceedsWhenFree() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();

    assertTrue(availState.tryAcquireResolver(() -> false, 0L));
    assertAvailStateBusy(availState);
    availState.signalFree();
    assertAvailStateFree(availState);
  }

  private static final class DirectExecutorService extends AbstractExecutorService {
    private boolean shutdown = false;

    @Override
    public void shutdown() {
      shutdown = true;
    }

    @Override
    public List<Runnable> shutdownNow() {
      shutdown = true;
      return Collections.emptyList();
    }

    @Override
    public boolean isShutdown() {
      return shutdown;
    }

    @Override
    public boolean isTerminated() {
      return shutdown;
    }

    @Override
    public boolean awaitTermination(long timeout, TimeUnit unit) {
      return true;
    }

    @Override
    public void execute(Runnable command) {
      command.run();
    }
  }

  private static final class FakeScheduledExecutorService extends AbstractExecutorService
      implements ScheduledExecutorService {
    private long currentTimeMs = 0L;
    private final List<FakeScheduledFuture> tasks = new ArrayList<>();
    private final Deque<Runnable> deferredCommands = new ArrayDeque<>();
    private boolean deferExecute = false;
    private boolean rejectExecute = false;
    private boolean rejectSchedule = false;
    private Runnable onNextCancel = null;
    private boolean shutdown = false;

    synchronized void setDeferExecute(boolean deferExecute) {
      this.deferExecute = deferExecute;
    }

    synchronized void setRejectExecute(boolean rejectExecute) {
      this.rejectExecute = rejectExecute;
    }

    synchronized void setRejectSchedule(boolean rejectSchedule) {
      this.rejectSchedule = rejectSchedule;
    }

    synchronized void advanceClockWithoutRunningTasksMs(long deltaMs) {
      currentTimeMs += deltaMs;
    }

    synchronized void setOnNextCancel(Runnable onNextCancel) {
      this.onNextCancel = onNextCancel;
    }

    void drainExecuted() {
      while (true) {
        Runnable next;
        synchronized (this) {
          next = deferredCommands.pollFirst();
        }
        if (next == null) {
          return;
        }
        next.run();
      }
    }

    void advanceTimeMs(long deltaMs) {
      List<FakeScheduledFuture> due = new ArrayList<>();
      synchronized (this) {
        currentTimeMs += deltaMs;
        for (FakeScheduledFuture task : tasks) {
          if (!task.cancelled && !task.done && task.runAtMs <= currentTimeMs) {
            due.add(task);
          }
        }
      }
      for (FakeScheduledFuture task : due) {
        boolean shouldRun = false;
        synchronized (this) {
          if (!task.cancelled && !task.done) {
            task.done = true;
            shouldRun = true;
          }
        }
        if (shouldRun) {
          task.command.run();
        }
      }
    }

    synchronized int activeTaskCount() {
      int count = 0;
      for (FakeScheduledFuture task : tasks) {
        if (!task.cancelled && !task.done) {
          count++;
        }
      }
      return count;
    }

    @Override
    public synchronized ScheduledFuture<?> schedule(Runnable command, long delay, TimeUnit unit) {
      assertNotNull(command);
      if (rejectSchedule) {
        throw new RejectedExecutionException("schedule rejected");
      }
      long delayMs = unit.toMillis(delay);
      FakeScheduledFuture future = new FakeScheduledFuture(command, currentTimeMs + delayMs);
      tasks.add(future);
      return future;
    }

    @Override
    public <V> ScheduledFuture<V> schedule(Callable<V> callable, long delay, TimeUnit unit) {
      throw new UnsupportedOperationException();
    }

    @Override
    public ScheduledFuture<?> scheduleAtFixedRate(
        Runnable command, long initialDelay, long period, TimeUnit unit) {
      throw new UnsupportedOperationException();
    }

    @Override
    public ScheduledFuture<?> scheduleWithFixedDelay(
        Runnable command, long initialDelay, long delay, TimeUnit unit) {
      throw new UnsupportedOperationException();
    }

    @Override
    public void shutdown() {
      shutdown = true;
    }

    @Override
    public List<Runnable> shutdownNow() {
      shutdown = true;
      return Collections.emptyList();
    }

    @Override
    public boolean isShutdown() {
      return shutdown;
    }

    @Override
    public boolean isTerminated() {
      return shutdown;
    }

    @Override
    public boolean awaitTermination(long timeout, TimeUnit unit) {
      return true;
    }

    @Override
    public void execute(Runnable command) {
      synchronized (this) {
        if (rejectExecute) {
          throw new RejectedExecutionException("execute rejected");
        }
        if (deferExecute) {
          deferredCommands.addLast(command);
          return;
        }
      }
      command.run();
    }

    private final class FakeScheduledFuture implements ScheduledFuture<Object> {
      final Runnable command;
      final long runAtMs;
      boolean cancelled = false;
      boolean done = false;

      FakeScheduledFuture(Runnable command, long runAtMs) {
        this.command = command;
        this.runAtMs = runAtMs;
      }

      @Override
      public long getDelay(TimeUnit unit) {
        synchronized (FakeScheduledExecutorService.this) {
          return unit.convert(runAtMs - currentTimeMs, TimeUnit.MILLISECONDS);
        }
      }

      @Override
      public int compareTo(Delayed other) {
        return Long.compare(getDelay(TimeUnit.MILLISECONDS), other.getDelay(TimeUnit.MILLISECONDS));
      }

      @Override
      public boolean cancel(boolean mayInterruptIfRunning) {
        Runnable hook;
        synchronized (FakeScheduledExecutorService.this) {
          if (done || cancelled) {
            return false;
          }
          cancelled = true;
          hook = onNextCancel;
          onNextCancel = null;
        }
        if (hook != null) {
          hook.run();
        }
        return true;
      }

      @Override
      public boolean isCancelled() {
        synchronized (FakeScheduledExecutorService.this) {
          return cancelled;
        }
      }

      @Override
      public boolean isDone() {
        synchronized (FakeScheduledExecutorService.this) {
          return done || cancelled;
        }
      }

      @Override
      public Object get() {
        return null;
      }

      @Override
      public Object get(long timeout, TimeUnit unit) {
        return null;
      }
    }
  }
}
