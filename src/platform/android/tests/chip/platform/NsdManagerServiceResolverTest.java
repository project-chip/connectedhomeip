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
import static org.junit.Assert.assertTrue;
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
import static org.mockito.Mockito.when;

import android.content.Context;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.net.wifi.WifiManager;
import android.net.wifi.WifiManager.MulticastLock;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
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
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.Before;
import org.junit.Test;
import org.mockito.ArgumentCaptor;

public class NsdManagerServiceResolverTest {
  private static final String OPERATIONAL_INSTANCE = "8BC2DB69281E8303-0000000000000055";
  private static final String OPERATIONAL_TYPE = "_matter._tcp";
  private static final long CALLBACK_HANDLE = 101L;
  private static final long CONTEXT_HANDLE = 202L;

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
    return new NsdManagerServiceResolver(
        mockNsdManager,
        mockMulticastLock,
        mockPublishMulticastLock,
        availState,
        timeoutMs,
        resolveExecutor,
        fakeScheduler,
        directExecutor,
        sdkInt,
        () -> TimeUnit.MILLISECONDS.toNanos(fakeScheduler.currentTimeMs()));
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

    // Advance past the legacy hardcoded 5s browse timeout (to 12s): discovery must stay active.
    fakeScheduler.advanceTimeMs(5000L);
    fakeScheduler.advanceTimeMs(7000L);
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
        mockServiceInfo(OPERATIONAL_INSTANCE.toLowerCase(), OPERATIONAL_TYPE, null, 0, null);
    listener.onServiceFound(foundService);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listener);

    listener.onDiscoveryStopped(OPERATIONAL_TYPE);
    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager).resolveService(eq(foundService), resolveCaptor.capture());

    InetAddress ipv6Address = InetAddress.getByName("fd77:b6dd:ef9c:1:b7c9:b908:ba63:4a84");
    Map<String, byte[]> txt = Collections.singletonMap("SII", "5000".getBytes());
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

    // Verify availState was signaled free by starting a second resolve immediately.
    availState.acquireResolver();
    availState.signalFree();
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

    // AvailState must be free.
    availState.acquireResolver();
    availState.signalFree();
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
    InetAddress ipv6Address = InetAddress.getByName("fd77::1");
    NsdServiceInfo lateResolved =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null);
    resolveCaptor.getValue().onServiceResolved(lateResolved);
    resolveCaptor.getValue().onResolveFailed(foundService, NsdManager.FAILURE_INTERNAL_ERROR);
    verify(mockCallback, times(1))
        .handleServiceResolve(
            any(), any(), any(), any(), eq(0), any(), eq(CALLBACK_HANDLE), eq(CONTEXT_HANDLE));
    assertEquals(0, multicastLockRefCount.get());
    availState.acquireResolver();
    availState.signalFree();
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

    fakeScheduler.advanceTimeMs(10000L);
    verify(mockNsdManager, never()).stopServiceResolution(any());
    assertEquals(0, multicastLockRefCount.get());
    availState.acquireResolver();
    availState.signalFree();
  }

  @Test
  public void resolveNoLongerNeededCancelsActiveDiscoveryAndUnblocksNextResolve() throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    ExecutorService bgExecutor = Executors.newSingleThreadExecutor();
    try {
      CountDownLatch firstDiscoveryStarted = new CountDownLatch(1);
      CountDownLatch secondDiscoveryStarted = new CountDownLatch(1);
      List<NsdManager.DiscoveryListener> listeners =
          Collections.synchronizedList(new ArrayList<>());

      doAnswer(
              invocation -> {
                NsdManager.DiscoveryListener l = invocation.getArgument(2);
                listeners.add(l);
                if (listeners.size() == 1) {
                  firstDiscoveryStarted.countDown();
                } else if (listeners.size() == 2) {
                  secondDiscoveryStarted.countDown();
                }
                return null;
              })
          .when(mockNsdManager)
          .discoverServices(eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), any());

      NsdManagerServiceResolver resolver = createResolver(availState, 45000L, bgExecutor, 33);

      resolver.resolve("NODE-A", OPERATIONAL_TYPE, 1L, 2L, mockCallback);
      assertTrue(firstDiscoveryStarted.await(5, TimeUnit.SECONDS));
      drainExecutor(bgExecutor);

      // Queue second resolve; it must block waiting on availState while NODE-A is active.
      resolver.resolve("NODE-B", OPERATIONAL_TYPE, 3L, 4L, mockCallback);
      assertFalse(secondDiscoveryStarted.await(100, TimeUnit.MILLISECONDS));

      // Cancelling NODE-A stops its discovery, does not notify callback, and unblocks NODE-B.
      resolver.resolveNoLongerNeeded("NODE-A");
      assertTrue(secondDiscoveryStarted.await(5, TimeUnit.SECONDS));
      drainExecutor(bgExecutor);

      verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(0));
      verifyNoInteractions(mockCallback);
      assertEquals(1, multicastLockRefCount.get());

      // Clean up NODE-B.
      resolver.resolveNoLongerNeeded("NODE-B");
      drainExecutor(bgExecutor);
      verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
      assertEquals(0, multicastLockRefCount.get());
    } finally {
      bgExecutor.shutdownNow();
    }
  }

  @Test
  public void resolveNoLongerNeededCancelsQueuedResolveBeforeStart() throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    ExecutorService bgExecutor = Executors.newSingleThreadExecutor();
    try {
      CountDownLatch firstDiscoveryStarted = new CountDownLatch(1);
      List<NsdManager.DiscoveryListener> listeners =
          Collections.synchronizedList(new ArrayList<>());
      doAnswer(
              invocation -> {
                listeners.add(invocation.getArgument(2));
                firstDiscoveryStarted.countDown();
                return null;
              })
          .when(mockNsdManager)
          .discoverServices(eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), any());

      NsdManagerServiceResolver resolver = createResolver(availState, 45000L, bgExecutor, 33);
      resolver.resolve("NODE-A", OPERATIONAL_TYPE, 1L, 2L, mockCallback);
      assertTrue(firstDiscoveryStarted.await(5, TimeUnit.SECONDS));
      drainExecutor(bgExecutor);

      // Queue NODE-B and cancel it while NODE-A is still holding availState.
      resolver.resolve("NODE-B", OPERATIONAL_TYPE, 3L, 4L, mockCallback);
      resolver.resolveNoLongerNeeded("NODE-B");

      // Cancel NODE-A and wait for executor queue to drain.
      resolver.resolveNoLongerNeeded("NODE-A");
      drainExecutor(bgExecutor);

      // NODE-B must never have started discovery.
      assertEquals(1, listeners.size());
      assertEquals(0, multicastLockRefCount.get());
      verifyNoInteractions(mockCallback);
      availState.acquireResolver();
      availState.signalFree();
    } finally {
      bgExecutor.shutdownNow();
    }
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
    assertEquals(0, multicastLockRefCount.get());
    assertEquals(0, fakeScheduler.activeTaskCount());
    verifyNoInteractions(mockCallback);
    availState.acquireResolver();
    availState.signalFree();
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
    availState.acquireResolver();
    availState.signalFree();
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

    InetAddress ipv6Address = InetAddress.getByName("fd77::42");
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
        new NsdManagerServiceResolver(
            mockNsdManager,
            notHeldLock,
            mockPublishMulticastLock,
            availState,
            45000L,
            new DirectExecutorService(),
            fakeScheduler,
            directExecutor,
            33,
            () -> TimeUnit.MILLISECONDS.toNanos(fakeScheduler.currentTimeMs()));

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
    availState.acquireResolver();
    availState.signalFree();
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
    availState.acquireResolver();
    availState.signalFree();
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
        new NsdManagerServiceResolver(
            mockNsdManager,
            failingLock,
            mockPublishMulticastLock,
            availState,
            45000L,
            new DirectExecutorService(),
            fakeScheduler,
            directExecutor,
            33,
            () -> TimeUnit.MILLISECONDS.toNanos(fakeScheduler.currentTimeMs()));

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
    // AvailState must not be deadlocked.
    availState.acquireResolver();
    availState.signalFree();
  }

  @Test
  public void timeoutSchedulerRuntimeExceptionReleasesLockFreesAvailStateAndNotifiesFailure() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    ScheduledExecutorService failingScheduler = mock(ScheduledExecutorService.class);
    when(failingScheduler.schedule(any(Runnable.class), eq(45000L), eq(TimeUnit.MILLISECONDS)))
        .thenThrow(new RejectedExecutionException("scheduler shut down"));

    NsdManagerServiceResolver resolver =
        new NsdManagerServiceResolver(
            mockNsdManager,
            mockMulticastLock,
            mockPublishMulticastLock,
            availState,
            45000L,
            new DirectExecutorService(),
            failingScheduler,
            directExecutor,
            33,
            () -> TimeUnit.MILLISECONDS.toNanos(fakeScheduler.currentTimeMs()));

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
    availState.acquireResolver();
    availState.signalFree();
  }

  @Test
  public void multicastLockReleaseRuntimeExceptionStillFreesAvailStateOnResolve() throws Exception {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    MulticastLock failingReleaseLock = mock(MulticastLock.class);
    when(failingReleaseLock.isHeld()).thenReturn(true);
    doThrow(new RuntimeException("under-locked")).when(failingReleaseLock).release();

    NsdManagerServiceResolver resolver =
        new NsdManagerServiceResolver(
            mockNsdManager,
            failingReleaseLock,
            mockPublishMulticastLock,
            availState,
            45000L,
            new DirectExecutorService(),
            fakeScheduler,
            directExecutor,
            33,
            () -> TimeUnit.MILLISECONDS.toNanos(fakeScheduler.currentTimeMs()));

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

    InetAddress ipv6Address = InetAddress.getByName("fd77::99");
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
    availState.acquireResolver();
    availState.signalFree();
  }

  @Test
  public void multicastLockReleaseRuntimeExceptionStillFreesAvailStateOnTimeout() {
    NsdManagerServiceResolver.NsdManagerResolverAvailState availState =
        new NsdManagerServiceResolver.NsdManagerResolverAvailState();
    MulticastLock failingReleaseLock = mock(MulticastLock.class);
    when(failingReleaseLock.isHeld()).thenReturn(true);
    doThrow(new RuntimeException("under-locked")).when(failingReleaseLock).release();

    NsdManagerServiceResolver resolver =
        new NsdManagerServiceResolver(
            mockNsdManager,
            failingReleaseLock,
            mockPublishMulticastLock,
            availState,
            3000L,
            new DirectExecutorService(),
            fakeScheduler,
            directExecutor,
            33,
            () -> TimeUnit.MILLISECONDS.toNanos(fakeScheduler.currentTimeMs()));

    resolver.resolve(
        OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, CALLBACK_HANDLE, CONTEXT_HANDLE, mockCallback);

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
    availState.acquireResolver();
    availState.signalFree();
  }

  @Test
  public void resolveNoLongerNeededCancelsOnlyOldestActiveResolverForSameKey() throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);

    List<NsdManager.DiscoveryListener> listeners = new ArrayList<>();
    doAnswer(
            invocation -> {
              listeners.add(invocation.getArgument(2));
              return null;
            })
        .when(mockNsdManager)
        .discoverServices(eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), any());

    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    assertEquals(2, listeners.size());
    assertEquals(2, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(2, multicastLockRefCount.get());

    // First cancel must cancel only the oldest active resolver (listeners.get(0)), leaving the
    // second concurrent lookup for the same PeerId active.
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(0));
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(1));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(1, multicastLockRefCount.get());

    // Second resolver still discovers and resolves normally.
    NsdServiceInfo foundService =
        mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(1).onServiceFound(foundService);
    listeners.get(1).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(foundService), resolveCaptor.capture());

    InetAddress ipv6Address = InetAddress.getByName("fd77::1234");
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
            eq(2L),
            eq(20L));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void delayedResolveNoLongerNeededAfterFastCompletionDoesNotCancelNewerLookupForSameKey()
      throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);

    List<NsdManager.DiscoveryListener> listeners = new ArrayList<>();
    doAnswer(
            invocation -> {
              listeners.add(invocation.getArgument(2));
              return null;
            })
        .when(mockNsdManager)
        .discoverServices(eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), any());

    // Lookup 1 starts at t = 0 and resolves quickly at t = 50ms (< 200ms minLookupTime).
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    fakeScheduler.advanceTimeMs(50L);
    NsdServiceInfo found1 = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(found1), resolveCaptor.capture());

    InetAddress ipv6Address = InetAddress.getByName("fd77::5678");
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));

    // Lookup 2 starts at t = 100ms for the same PeerId while Lookup 1 is still in minLookupTime.
    fakeScheduler.advanceTimeMs(50L);
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    assertEquals(2, listeners.size());
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(1, multicastLockRefCount.get());

    // At t = 200ms, Lookup 1's minLookupTime expires and C++ calls resolveNoLongerNeeded().
    // This must absorb Lookup 1's completion ack and NOT cancel Lookup 2.
    fakeScheduler.advanceTimeMs(100L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, never()).stopServiceDiscovery(listeners.get(1));
    assertEquals(1, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(1, multicastLockRefCount.get());

    // At t = 250ms, Lookup 2 itself cancels: now listeners.get(1) must be stopped cleanly.
    fakeScheduler.advanceTimeMs(50L);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
  }

  @Test
  public void expiredPendingOperationalAckDoesNotBlockLaterCancellation() throws Exception {
    NsdManagerServiceResolver resolver =
        createResolver(null, 45000L, new DirectExecutorService(), 33);

    List<NsdManager.DiscoveryListener> listeners = new ArrayList<>();
    doAnswer(
            invocation -> {
              listeners.add(invocation.getArgument(2));
              return null;
            })
        .when(mockNsdManager)
        .discoverServices(eq(OPERATIONAL_TYPE), eq(NsdManager.PROTOCOL_DNS_SD), any());

    // Lookup 1 resolves and never receives a resolveNoLongerNeeded() call.
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 1L, 10L, mockCallback);
    NsdServiceInfo found1 = mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, null, 0, null);
    listeners.get(0).onServiceFound(found1);
    listeners.get(0).onDiscoveryStopped(OPERATIONAL_TYPE);

    ArgumentCaptor<NsdManager.ResolveListener> resolveCaptor =
        ArgumentCaptor.forClass(NsdManager.ResolveListener.class);
    verify(mockNsdManager, times(1)).resolveService(eq(found1), resolveCaptor.capture());

    InetAddress ipv6Address = InetAddress.getByName("fd77::abcd");
    resolveCaptor
        .getValue()
        .onServiceResolved(
            mockServiceInfo(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, ipv6Address, 5540, null));

    // Advance past PENDING_OPERATIONAL_ACK_TTL_MS so Lookup 1's pending ack expires.
    fakeScheduler.advanceTimeMs(NsdManagerServiceResolver.PENDING_OPERATIONAL_ACK_TTL_MS + 1L);

    // Lookup 2 starts and is cancelled: it must be cancelled immediately.
    resolver.resolve(OPERATIONAL_INSTANCE, OPERATIONAL_TYPE, 2L, 20L, mockCallback);
    resolver.resolveNoLongerNeeded(OPERATIONAL_INSTANCE);
    verify(mockNsdManager, times(1)).stopServiceDiscovery(listeners.get(1));
    assertEquals(0, resolver.activeResolverCount(OPERATIONAL_INSTANCE));
    assertEquals(0, multicastLockRefCount.get());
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
    private boolean shutdown = false;

    synchronized long currentTimeMs() {
      return currentTimeMs;
    }

    synchronized void advanceTimeMs(long deltaMs) {
      currentTimeMs += deltaMs;
      List<FakeScheduledFuture> due = new ArrayList<>();
      for (FakeScheduledFuture task : tasks) {
        if (!task.cancelled && !task.done && task.runAtMs <= currentTimeMs) {
          due.add(task);
        }
      }
      for (FakeScheduledFuture task : due) {
        if (!task.cancelled && !task.done) {
          task.done = true;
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
        return unit.convert(runAtMs - currentTimeMs, TimeUnit.MILLISECONDS);
      }

      @Override
      public int compareTo(Delayed other) {
        return Long.compare(getDelay(TimeUnit.MILLISECONDS), other.getDelay(TimeUnit.MILLISECONDS));
      }

      @Override
      public boolean cancel(boolean mayInterruptIfRunning) {
        synchronized (FakeScheduledExecutorService.this) {
          if (done || cancelled) {
            return false;
          }
          cancelled = true;
          return true;
        }
      }

      @Override
      public boolean isCancelled() {
        return cancelled;
      }

      @Override
      public boolean isDone() {
        return done || cancelled;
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
