/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *        http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#pragma once

#include <lib/core/CHIPError.h>
#include <lib/support/Span.h>
#include <system/SystemConfig.h>
#include <system/SystemLayer.h>

#if !CHIP_SYSTEM_CONFIG_USE_SOCKETS && !CHIP_SYSTEM_CONFIG_USE_DISPATCH
#include <sys/select.h>
#include <system/SystemLayerImplSelect.h>
#endif

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS || !CHIP_SYSTEM_CONFIG_USE_DISPATCH

#include <csignal>
#include <cstddef>
#include <cstdint>

namespace chip {
namespace System {

/**
 * Watches POSIX signals and delivers them on the Matter event loop thread via
 * a non-blocking self-pipe registered with System::Layer.
 *
 * The POSIX signal handler only runs an optional async-signal-safe hook and
 * writes one byte to the pipe, avoiding mutex locks and heap allocations in
 * signal context.
 *
 * Only one PosixSignalWatcher may be active per process because POSIX signal
 * handlers do not receive user context. Start() must be called after the
 * System::Layer instance is initialized, and Stop() (or destruction) must run
 * before that layer shuts down.
 */
class PosixSignalWatcher
{
public:
    using Callback            = void (*)(int signum, intptr_t context);
    using AsyncSignalSafeHook = void (*)(int signum);

    static constexpr size_t kMaxSignals = 4;

    PosixSignalWatcher() = default;
    ~PosixSignalWatcher() { Stop(); }

    PosixSignalWatcher(const PosixSignalWatcher &)             = delete;
    PosixSignalWatcher & operator=(const PosixSignalWatcher &) = delete;

    /**
     * Installs handlers for @p signals and watches the wake pipe on @p layer.
     * Rejects empty, oversized, out-of-range, or duplicate signal entries.
     * On non-Apple POSIX platforms, handlers use SA_RESETHAND so a second
     * signal falls back to the OS default action.
     *
     * When a signal arrives, @p callback runs on the event loop thread with
     * the CHIP stack lock held. @p callback may call Stop(), but must not
     * destroy this watcher.
     *
     * If @p asyncSignalSafeHook is non-null, it runs inside the POSIX signal
     * handler before writing to the pipe and must only perform
     * async-signal-safe operations (for example, storing to a lock-free
     * atomic).
     */
    CHIP_ERROR Start(Layer & layer, Span<const int> signals, Callback callback, intptr_t context = 0,
                     AsyncSignalSafeHook asyncSignalSafeHook = nullptr);

    /**
     * Restores previous signal dispositions, waits for any in-flight signal
     * handler to finish, stops watching the pipe on the event loop, and closes
     * the pipe. Safe to call multiple times or when not started.
     */
    void Stop();

private:
    static void OnPosixSignal(int signum);
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    static void OnPipeReadable(SocketEvents events, intptr_t data);
#else
    class PipeEventSource final : public LayerImplSelect::EventSource
    {
    public:
        explicit PipeEventSource(PosixSignalWatcher & watcher) : mWatcher(watcher) {}

        void PrepareEvents(int & maxfd, fd_set & readfds, fd_set & writefds, fd_set & exceptfds, struct timeval & timeout) override;
        void ProcessEvents(const fd_set & readfds, const fd_set & writefds, const fd_set & exceptfds) override;

    private:
        PosixSignalWatcher & mWatcher;
    };
#endif

    void HandlePipeReadable();
    void RestoreSignalHandlers();

    Layer * mLayer = nullptr;
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    SocketWatchToken mToken = 0;
#else
    PipeEventSource mEventSource{ *this };
#endif
    int mReadFd               = -1;
    int mWriteFd              = -1;
    Callback mCallback        = nullptr;
    intptr_t mContext         = 0;
    int mSignals[kMaxSignals] = {};
#if defined(__APPLE__)
    void (*mPrevHandlers[kMaxSignals])(int) = {};
#else
    struct sigaction mPrevActions[kMaxSignals] = {};
#endif
    size_t mSignalCount = 0;
    bool mWatching      = false;
    bool mActive        = false;
};

} // namespace System
} // namespace chip

#endif // CHIP_SYSTEM_CONFIG_USE_SOCKETS || !CHIP_SYSTEM_CONFIG_USE_DISPATCH
