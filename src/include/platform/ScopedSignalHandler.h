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
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <platform/CHIPDeviceConfig.h>
#include <system/SystemConfig.h>

#if CHIP_DEVICE_CONFIG_HAVE_SCOPED_SIGNAL_HANDLER

#if !CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER
#include <system/SystemLayer.h>
#if !CHIP_SYSTEM_CONFIG_USE_SOCKETS
#include <sys/select.h>
#include <system/SystemLayerImplSelect.h>
#endif
#endif

#include <csignal>
#include <cstddef>
#include <initializer_list>

namespace chip {
namespace DeviceLayer {

/**
 * Watches POSIX signals and delivers the first received signal on the Matter
 * event loop thread (one-shot).
 *
 * On Darwin with Dispatch, delegates to PlatformMgrImpl() GCD signal sources.
 * On other POSIX platforms, writes one byte to a non-blocking self-pipe from
 * the signal handler and dispatches the callback from System::Layer so the
 * signal handler never locks mutexes or allocates memory.
 *
 * Only one ScopedSignalHandler may be armed at a time per process. Arm() must
 * be called after PlatformMgr().InitChipStack(), and Disarm() (or destruction)
 * must run before PlatformMgr().Shutdown(). If the event loop is already
 * running on another thread, hold DeviceLayer::StackLock across Arm()/Disarm().
 */
class ScopedSignalHandler
{
public:
    using Callback = void (*)(int signum);

    static constexpr size_t kMaxSignals = 4;

    ScopedSignalHandler() = default;
    ScopedSignalHandler(std::initializer_list<int> signals, Callback callback) { LogErrorOnFailure(Arm(signals, callback)); }
    ~ScopedSignalHandler() { Disarm(); }

    ScopedSignalHandler(const ScopedSignalHandler &)             = delete;
    ScopedSignalHandler & operator=(const ScopedSignalHandler &) = delete;

    /**
     * Installs one-shot handlers for @p signals. Rejects empty, oversized,
     * out-of-range, or duplicate entries.
     *
     * When a signal arrives, this handler disarms itself before invoking
     * @p callback on the Matter event loop thread.
     */
    CHIP_ERROR Arm(std::initializer_list<int> signals, Callback callback)
    {
        return Arm(Span<const int>(signals.begin(), signals.size()), callback);
    }
    CHIP_ERROR Arm(Span<const int> signals, Callback callback);

    /**
     * Restores previous signal dispositions and stops watching for signals.
     * Safe to call multiple times, when not armed, or from inside the callback.
     */
    void Disarm();

#if CHIP_SYSTEM_CONFIG_TEST && !CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER
    using TestSignalHook = void (*)(int signum);
    static void SetTestSignalHook(TestSignalHook hook);
#endif

private:
#if CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER
    int mSignals[kMaxSignals] = {};
    size_t mSignalCount       = 0;
    bool mArmed               = false;
#else
    static void OnPosixSignal(int signum);
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    static void OnPipeReadable(System::SocketEvents events, intptr_t data);
#else
    class PipeEventSource final : public System::LayerImplSelect::EventSource
    {
    public:
        explicit PipeEventSource(ScopedSignalHandler & owner) : mOwner(owner) {}

        void PrepareEvents(int & maxfd, fd_set & readfds, fd_set & writefds, fd_set & exceptfds, struct timeval & timeout) override;
        void ProcessEvents(const fd_set & readfds, const fd_set & writefds, const fd_set & exceptfds) override;

    private:
        ScopedSignalHandler & mOwner;
    };
#endif

    void HandlePipeReadable();
    void RestoreSignalHandlers();

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    System::SocketWatchToken mToken         = 0;
#else
    PipeEventSource mEventSource{ *this };
#endif
    int mReadFd                             = -1;
    int mWriteFd                            = -1;
    Callback mCallback                      = nullptr;
    int mSignals[kMaxSignals]               = {};
#if defined(__APPLE__)
    void (*mPrevHandlers[kMaxSignals])(int) = {};
#else
    struct sigaction mPrevActions[kMaxSignals] = {};
#endif
    size_t mSignalCount                     = 0;
    bool mWatching                          = false;
    bool mArmed                             = false;
#endif // CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER
};

} // namespace DeviceLayer
} // namespace chip

#endif // CHIP_DEVICE_CONFIG_HAVE_SCOPED_SIGNAL_HANDLER
