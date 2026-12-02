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

#if CHIP_DEVICE_CONFIG_HAVE_SCOPED_SIGNAL_HANDLER && !CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER

#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/SystemError.h>

#include <atomic>
#include <cerrno>
#include <climits>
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
static_assert(std::atomic<ScopedSignalHandler::TestSignalHook>::is_always_lock_free,
              "Test hook requires lock-free atomic function pointer");
std::atomic<ScopedSignalHandler::TestSignalHook> gTestSignalHook{ nullptr };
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

} // namespace

#if CHIP_SYSTEM_CONFIG_TEST
void ScopedSignalHandler::SetTestSignalHook(TestSignalHook hook)
{
    gTestSignalHook = hook;
}
#endif

void ScopedSignalHandler::OnPosixSignal(int signum)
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

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
void ScopedSignalHandler::OnPipeReadable(System::SocketEvents events, intptr_t data)
{
    (void) events;
    auto * self = reinterpret_cast<ScopedSignalHandler *>(data);
    if (self != nullptr)
    {
        self->HandlePipeReadable();
    }
}
#else
void ScopedSignalHandler::PipeEventSource::PrepareEvents(int & maxfd, fd_set & readfds, fd_set & writefds, fd_set & exceptfds,
                                                         struct timeval & timeout)
{
    (void) writefds;
    (void) exceptfds;
    (void) timeout;
    if (mOwner.mReadFd >= 0)
    {
        FD_SET(mOwner.mReadFd, &readfds);
        if (mOwner.mReadFd > maxfd)
        {
            maxfd = mOwner.mReadFd;
        }
    }
}

void ScopedSignalHandler::PipeEventSource::ProcessEvents(const fd_set & readfds, const fd_set & writefds, const fd_set & exceptfds)
{
    (void) writefds;
    (void) exceptfds;
    // POSIX does not define the fd_set parameter of FD_ISSET() as const, even though it is not modified.
    if (mOwner.mReadFd >= 0 && FD_ISSET(mOwner.mReadFd, const_cast<fd_set *>(&readfds)))
    {
        mOwner.HandlePipeReadable();
    }
}
#endif

void ScopedSignalHandler::HandlePipeReadable()
{
    uint8_t firstSignal = 0;
    bool gotSignal      = false;

    while (true)
    {
        uint8_t buf[16];
        ssize_t n = ::read(mReadFd, buf, sizeof(buf));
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

    if (gotSignal && mArmed)
    {
        Callback callback = mCallback;
        Disarm();
        if (callback != nullptr)
        {
            callback(static_cast<int>(firstSignal));
        }
    }
}

void ScopedSignalHandler::RestoreSignalHandlers()
{
    for (size_t i = mSignalCount; i > 0; --i)
    {
        const size_t idx = i - 1;
#if defined(__APPLE__)
        // NOLINTBEGIN(bugprone-signal-handler)
        ::signal(mSignals[idx], mPrevHandlers[idx]);
        // NOLINTEND(bugprone-signal-handler)
#else
        ::sigaction(mSignals[idx], &mPrevActions[idx], nullptr);
#endif
    }
    mSignalCount = 0;
}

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

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    auto & socketsLayer = SystemLayerSockets();
    mToken              = socketsLayer.InvalidSocketWatchToken();
#endif
    mCallback    = callback;
    mSignalCount = 0;
    mWatching    = false;
    mArmed       = true;

    int fds[2] = { -1, -1 };
    if (::pipe(fds) < 0)
    {
        CHIP_ERROR err = CHIP_ERROR_POSIX(errno);
        Disarm();
        return err;
    }
    mReadFd  = fds[0];
    mWriteFd = fds[1];

    CHIP_ERROR err = ConfigurePipeFd(mReadFd);
    if (err == CHIP_NO_ERROR)
    {
        err = ConfigurePipeFd(mWriteFd);
    }
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    if (err == CHIP_NO_ERROR)
    {
        err = socketsLayer.StartWatchingSocket(mReadFd, &mToken);
        if (err == CHIP_NO_ERROR)
        {
            mWatching = true;
        }
    }
    if (err == CHIP_NO_ERROR)
    {
        err = socketsLayer.SetCallback(mToken, OnPipeReadable, reinterpret_cast<intptr_t>(this));
    }
    if (err == CHIP_NO_ERROR)
    {
        err = socketsLayer.RequestCallbackOnPendingRead(mToken);
    }
#else
    if (err == CHIP_NO_ERROR && mReadFd >= FD_SETSIZE)
    {
        err = CHIP_ERROR_INTERNAL;
    }
    if (err == CHIP_NO_ERROR)
    {
        auto & selectLayer = static_cast<System::LayerImplSelect &>(SystemLayer());
        selectLayer.EventSourceAdd(&mEventSource);
        selectLayer.Signal();
        mWatching = true;
    }
#endif
    if (err != CHIP_NO_ERROR)
    {
        Disarm();
        return err;
    }

    gSignalWriteFd = mWriteFd;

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
        mPrevHandlers[mSignalCount] = prev;
#else
        struct sigaction sa = {};
        sa.sa_handler       = OnPosixSignal;
        sa.sa_flags         = static_cast<int>(SA_RESETHAND);
        if (::sigaction(sig, &sa, &mPrevActions[mSignalCount]) < 0)
        {
            err = CHIP_ERROR_POSIX(errno);
            Disarm();
            return err;
        }
#endif
        mSignals[mSignalCount] = sig;
        ++mSignalCount;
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

    if (mWatching)
    {
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
        LogErrorOnFailure(SystemLayerSockets().StopWatchingSocket(&mToken));
#else
        auto & selectLayer = static_cast<System::LayerImplSelect &>(SystemLayer());
        selectLayer.EventSourceRemove(&mEventSource);
        selectLayer.Signal();
#endif
        mWatching = false;
    }

    if (mReadFd >= 0)
    {
        ::close(mReadFd);
        mReadFd = -1;
    }
    if (mWriteFd >= 0)
    {
        ::close(mWriteFd);
        mWriteFd = -1;
    }

    mCallback     = nullptr;
    mArmed        = false;
    gHandlerArmed = false;
}

} // namespace DeviceLayer
} // namespace chip

#endif // CHIP_DEVICE_CONFIG_HAVE_SCOPED_SIGNAL_HANDLER && !CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER
