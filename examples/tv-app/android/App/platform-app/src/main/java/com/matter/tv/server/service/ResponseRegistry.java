package com.matter.tv.server.service;

import android.util.Log;
import androidx.annotation.Nullable;
import java.util.Map;
import java.util.concurrent.CancellationException;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicInteger;

public class ResponseRegistry {

  public enum WaitState {
    TIMED_OUT,
    INTERRUPTED,
    SUCCESS,
    INVALID_COUNTER
  }

  private static final String TAG = "ResponseRegistry";

  private final AtomicInteger messageCounter = new AtomicInteger();

  private final Map<Integer, CompletableFuture<String>> pendingResponses =
      new ConcurrentHashMap<>();

  public int getNextMessageCounter() {
    int counter = messageCounter.incrementAndGet();
    // MAX_VALUE used for error scenarios
    if (counter == Integer.MAX_VALUE) {
      counter = messageCounter.incrementAndGet();
    }
    pendingResponses.put(counter, new CompletableFuture<>());
    return counter;
  }

  public WaitState waitForMessage(int counter, long timeout, TimeUnit unit) {
    CompletableFuture<String> future = pendingResponses.get(counter);
    if (future == null) {
      return WaitState.INVALID_COUNTER;
    }
    try {
      future.get(timeout, unit);
    } catch (TimeoutException e) {
      Log.i(TAG, "Timed out while waiting for response for message " + counter);
      return WaitState.TIMED_OUT;
    } catch (InterruptedException e) {
      Log.i(TAG, "Interrupted while waiting for response for message " + counter);
      return WaitState.INTERRUPTED;
    } catch (CancellationException | ExecutionException e) {
      Log.i(TAG, "Wait aborted for message " + counter, e);
      return WaitState.INVALID_COUNTER;
    }
    return WaitState.SUCCESS;
  }

  public void receivedMessageResponse(int counter, String response) {
    CompletableFuture<String> future = pendingResponses.get(counter);
    if (future == null) {
      // no point adding response to memory if no one is going to read it.
      return;
    }
    future.complete(response);
  }

  @Nullable
  public String readAndRemoveResponse(int counter) {
    CompletableFuture<String> future = pendingResponses.remove(counter);
    if (future == null
        || !future.isDone()
        || future.isCancelled()
        || future.isCompletedExceptionally()) {
      return null;
    }
    return future.getNow(null);
  }

  public void removePending(int counter) {
    CompletableFuture<String> future = pendingResponses.remove(counter);
    if (future != null) {
      future.cancel(false);
    }
  }
}
