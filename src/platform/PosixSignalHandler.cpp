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

#include <platform/ScopedSignalHandler.h>

#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/SystemConfig.h>
#include <system/SystemError.h>

#if !CHIP_SYSTEM_CONFIG_USE_SOCKETS
#include <sys/select.h>
#include <system/SystemLayerImplSelect.h>
#endif

#include <atomic>
#include <cerrno>
#include <climits>
#include <csignal>
#include <fcntl.h>
#include <sched.h>
#include <unistd.h>

namespace chip {
namespace DeviceLayer {

namespace {

static_assert(std::atomic<int>::is_always_lock_free, "Signal handler requires lock-free atomic int");

std::atomic<bool> gHandlerArmed{ false };
std::atomic<int> gSignalWriteFd{ -1 };
std::atomic<int> gInFlightHandlers{ 0 };

#if CHIP_SYSTEM_CONFIG_TEST
using TestSignalHook = void (*)(int signum);
static_assert(std::atomic<TestSignalHook>::is_always_lock_free, "Test hook requires lock-free atomic function pointer");
std::atomic<TestSignalHook> gTestSignalHook{ nullptr };
#endif

struct HandlerState
{
    ScopedSignalHandler * owner                   = nullptr;
    ScopedSignalHandler::Callback callback        = nullptr;
    int readFd                                    = -1;
    int writeFd                                   = -1;
    int signals[ScopedSignalHandler::kMaxSignals] = {};
#if defined(__APPLE__)
    void (*prevHandlers[ScopedSignalHandler::kMaxSignals])(int) = {};
#else
    struct sigaction prevActions[ScopedSignalHandler::kMaxSignals] = {};
#endif
    size_t signalCount = 0;
    bool watching      = false;
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    System::SocketWatchToken token = 0;
#endif
};

HandlerState gState;

void HandlePipeReadable()
{
    uint8_t firstSignal = 0;
    bool gotSignal      = false;

    while (true)
    {
        uint8_t buf[16];
        ssize_t n = ::read(gState.readFd, buf, sizeof(buf));
        if (n > 0)
        {
            if (!gotSignal)
            {
                firstSignal = buf[0];
                gotSignal   = true;
            }
        }
        else if (n < 0 && errno == EINTR)
        {
            continue;
        }
        else
        {
            break;
        }
    }

    if (gotSignal && gState.owner != nullptr)
    {
        ScopedSignalHandler::Callback callback = gState.callback;
        gState.owner->Disarm();
        if (callback != nullptr)
        {
            callback(static_cast<int>(firstSignal));
        }
    }
}

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
void OnPipeReadable(System::SocketEvents, intptr_t)
{
    HandlePipeReadable();
}

CHIP_ERROR StartWatchingPipe()
{
    auto & socketsLayer = SystemLayerSockets();
    gState.token        = socketsLayer.InvalidSocketWatchToken();
    ReturnErrorOnFailure(socketsLayer.StartWatchingSocket(gState.readFd, &gState.token));
    gState.watching = true;
    ReturnErrorOnFailure(socketsLayer.SetCallback(gState.token, OnPipeReadable, 0));
    return socketsLayer.RequestCallbackOnPendingRead(gState.token);
}

void StopWatchingPipe()
{
    LogErrorOnFailure(SystemLayerSockets().StopWatchingSocket(&gState.token));
}
#else
class PipeEventSource final : public System::LayerImplSelect::EventSource
{
public:
    void PrepareEvents(int & maxfd, fd_set & readfds, fd_set &, fd_set &, struct timeval &) override
    {
        if (gState.readFd >= 0)
        {
            FD_SET(gState.readFd, &readfds);
            if (gState.readFd > maxfd)
            {
                maxfd = gState.readFd;
            }
        }
    }

    void ProcessEvents(const fd_set & readfds, const fd_set &, const fd_set &) override
    {
        // POSIX does not define the fd_set parameter of FD_ISSET() as const, even though it is not modified.
        if (gState.readFd >= 0 && FD_ISSET(gState.readFd, const_cast<fd_set *>(&readfds)))
        {
            HandlePipeReadable();
        }
    }
};

PipeEventSource gEventSource;

CHIP_ERROR StartWatchingPipe()
{
    VerifyOrReturnError(gState.readFd < FD_SETSIZE, CHIP_ERROR_INTERNAL);
    auto & selectLayer = static_cast<System::LayerImplSelect &>(SystemLayer());
    selectLayer.EventSourceAdd(&gEventSource);
    selectLayer.Signal();
    gState.watching = true;
    return CHIP_NO_ERROR;
}

void StopWatchingPipe()
{
    auto & selectLayer = static_cast<System::LayerImplSelect &>(SystemLayer());
    selectLayer.EventSourceRemove(&gEventSource);
    selectLayer.Signal();
}
#endif

CHIP_ERROR ConfigurePipeFd(int fd)
{
    int flags = ::fcntl(fd, F_GETFL, 0);
    VerifyOrReturnError(flags >= 0, CHIP_ERROR_POSIX(errno));
    VerifyOrReturnError(::fcntl(fd, F_SETFL, flags | O_NONBLOCK) >= 0, CHIP_ERROR_POSIX(errno));

    int fdFlags = ::fcntl(fd, F_GETFD, 0);
    VerifyOrReturnError(fdFlags >= 0, CHIP_ERROR_POSIX(errno));
    VerifyOrReturnError(::fcntl(fd, F_SETFD, fdFlags | FD_CLOEXEC) >= 0, CHIP_ERROR_POSIX(errno));
    return CHIP_NO_ERROR;
}

void OnPosixSignal(int signum)
{
    const int savedErrno = errno;

    // Increment before reading gSignalWriteFd so Disarm() waits for this handler
    // before closing the pipe.
    ++gInFlightHandlers;

    const int writeFd = gSignalWriteFd;
    if (writeFd >= 0)
    {
#if CHIP_SYSTEM_CONFIG_TEST
        if (TestSignalHook hook = gTestSignalHook; hook != nullptr)
        {
            hook(signum);
        }
#endif
        const uint8_t byte = static_cast<uint8_t>(signum);
        // Pipe is non-blocking; if it is already full, the event loop is already woken.
        ssize_t written = ::write(writeFd, &byte, sizeof(byte));
        (void) written;
    }

    --gInFlightHandlers;
    errno = savedErrno;
}

void RestoreSignalHandlers()
{
    for (size_t i = gState.signalCount; i > 0; --i)
    {
        const size_t idx = i - 1;
#if defined(__APPLE__)
        // NOLINTBEGIN(bugprone-signal-handler)
        ::signal(gState.signals[idx], gState.prevHandlers[idx]);
        // NOLINTEND(bugprone-signal-handler)
#else
        ::sigaction(gState.signals[idx], &gState.prevActions[idx], nullptr);
#endif
    }
    gState.signalCount = 0;
}

} // namespace

#if CHIP_SYSTEM_CONFIG_TEST
namespace Internal {
void SetPosixSignalHandlerTestHook(void (*hook)(int))
{
    gTestSignalHook = hook;
}
} // namespace Internal
#endif

CHIP_ERROR ScopedSignalHandler::Arm(Span<const int> signals, Callback callback)
{
    VerifyOrReturnError(!mArmed, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(callback != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(!signals.empty() && signals.size() <= kMaxSignals, CHIP_ERROR_INVALID_ARGUMENT);

    for (size_t i = 0; i < signals.size(); ++i)
    {
        const int sig = signals[i];
        VerifyOrReturnError(sig > 0 && sig <= UINT8_MAX, CHIP_ERROR_INVALID_ARGUMENT);
        for (size_t j = 0; j < i; ++j)
        {
            VerifyOrReturnError(signals[j] != sig, CHIP_ERROR_INVALID_ARGUMENT);
        }
    }

    VerifyOrReturnError(!gHandlerArmed.exchange(true), CHIP_ERROR_BUSY);

    gState.owner       = this;
    gState.callback    = callback;
    gState.signalCount = 0;
    gState.watching    = false;
    mArmed             = true;

    int fds[2] = { -1, -1 };
    if (::pipe(fds) < 0)
    {
        CHIP_ERROR err = CHIP_ERROR_POSIX(errno);
        Disarm();
        return err;
    }
    gState.readFd  = fds[0];
    gState.writeFd = fds[1];

    CHIP_ERROR err = ConfigurePipeFd(gState.readFd);
    if (err == CHIP_NO_ERROR)
    {
        err = ConfigurePipeFd(gState.writeFd);
    }
    if (err == CHIP_NO_ERROR)
    {
        err = StartWatchingPipe();
    }
    if (err != CHIP_NO_ERROR)
    {
        Disarm();
        return err;
    }

    gSignalWriteFd = gState.writeFd;

    for (int sig : signals)
    {
#if defined(__APPLE__)
        // On Darwin with TSAN enabled, sigaction() handlers are not invoked during
        // dispatch_semaphore_wait() in RunEventLoop(); signal() avoids that issue.
        // NOLINTBEGIN(bugprone-signal-handler)
        void (*prev)(int) = ::signal(sig, OnPosixSignal);
        // NOLINTEND(bugprone-signal-handler)
        if (prev == SIG_ERR)
        {
            err = CHIP_ERROR_POSIX(errno);
            Disarm();
            return err;
        }
        gState.prevHandlers[gState.signalCount] = prev;
#else
        struct sigaction sa = {};
        sa.sa_handler       = OnPosixSignal;
        sa.sa_flags         = static_cast<int>(SA_RESETHAND);
        if (::sigaction(sig, &sa, &gState.prevActions[gState.signalCount]) < 0)
        {
            err = CHIP_ERROR_POSIX(errno);
            Disarm();
            return err;
        }
#endif
        gState.signals[gState.signalCount] = sig;
        ++gState.signalCount;
    }

    return CHIP_NO_ERROR;
}

void ScopedSignalHandler::Disarm()
{
    if (!mArmed)
    {
        return;
    }

    // Restore dispositions and invalidate write fd before draining in-flight handlers,
    // so no handler can write to a closed or reused descriptor.
    RestoreSignalHandlers();
    gSignalWriteFd = -1;

    while (gInFlightHandlers != 0)
    {
        ::sched_yield();
    }

    if (gState.watching)
    {
        StopWatchingPipe();
        gState.watching = false;
    }

    if (gState.readFd >= 0)
    {
        ::close(gState.readFd);
        gState.readFd = -1;
    }
    if (gState.writeFd >= 0)
    {
        ::close(gState.writeFd);
        gState.writeFd = -1;
    }

    gState.owner    = nullptr;
    gState.callback = nullptr;
    mArmed          = false;
    gHandlerArmed   = false;
}

} // namespace DeviceLayer
} // namespace chip
