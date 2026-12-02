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

#include <system/PosixSignalWatcher.h>

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS || !CHIP_SYSTEM_CONFIG_USE_DISPATCH

#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <system/SystemError.h>

#include <atomic>
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <sched.h>
#include <unistd.h>

namespace chip {
namespace System {

namespace {

static_assert(std::atomic<int>::is_always_lock_free, "Signal handler requires lock-free atomic int");
static_assert(std::atomic<PosixSignalWatcher::AsyncSignalSafeHook>::is_always_lock_free,
              "Signal handler requires lock-free atomic function pointer");

std::atomic<bool> gWatcherActive{ false };
std::atomic<int> gSignalWriteFd{ -1 };
std::atomic<PosixSignalWatcher::AsyncSignalSafeHook> gAsyncSignalSafeHook{ nullptr };
std::atomic<int> gInFlightHandlers{ 0 };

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

void PosixSignalWatcher::OnPosixSignal(int signum)
{
    const int savedErrno = errno;

    // Pair with Stop()'s seq_cst store(-1) + drain loop so Stop() never closes
    // the pipe while an in-flight handler still holds writeFd.
    gInFlightHandlers.fetch_add(1, std::memory_order_seq_cst);

    const int writeFd = gSignalWriteFd.load(std::memory_order_seq_cst);
    if (writeFd >= 0)
    {
        AsyncSignalSafeHook hook = gAsyncSignalSafeHook.load(std::memory_order_acquire);
        if (hook != nullptr)
        {
            hook(signum);
        }

        const uint8_t byte = static_cast<uint8_t>(signum);
        // Pipe is non-blocking; if it is already full, the event loop is already woken.
        ssize_t written = ::write(writeFd, &byte, sizeof(byte));
        (void) written;
    }

    gInFlightHandlers.fetch_sub(1, std::memory_order_release);
    errno = savedErrno;
}

#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
void PosixSignalWatcher::OnPipeReadable(SocketEvents events, intptr_t data)
{
    (void) events;
    auto * self = reinterpret_cast<PosixSignalWatcher *>(data);
    if (self != nullptr)
    {
        self->HandlePipeReadable();
    }
}
#else
void PosixSignalWatcher::PipeEventSource::PrepareEvents(int & maxfd, fd_set & readfds, fd_set & writefds, fd_set & exceptfds,
                                                        struct timeval & timeout)
{
    (void) writefds;
    (void) exceptfds;
    (void) timeout;
    if (mWatcher.mReadFd >= 0)
    {
        FD_SET(mWatcher.mReadFd, &readfds);
        if (mWatcher.mReadFd > maxfd)
        {
            maxfd = mWatcher.mReadFd;
        }
    }
}

void PosixSignalWatcher::PipeEventSource::ProcessEvents(const fd_set & readfds, const fd_set & writefds, const fd_set & exceptfds)
{
    (void) writefds;
    (void) exceptfds;
    // POSIX does not define the fd_set parameter of FD_ISSET() as const, even though it is not modified.
    if (mWatcher.mReadFd >= 0 && FD_ISSET(mWatcher.mReadFd, const_cast<fd_set *>(&readfds)))
    {
        mWatcher.HandlePipeReadable();
    }
}
#endif

void PosixSignalWatcher::HandlePipeReadable()
{
    uint8_t received[kMaxSignals];
    size_t count = 0;

    // Drain the pipe before invoking mCallback because mCallback may call Stop().
    while (true)
    {
        uint8_t buf[16];
        ssize_t n = ::read(mReadFd, buf, sizeof(buf));
        if (n > 0)
        {
            for (ssize_t i = 0; i < n && count < kMaxSignals; ++i)
            {
                received[count++] = buf[i];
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

    for (size_t i = 0; i < count && mActive; ++i)
    {
        if (mCallback != nullptr)
        {
            mCallback(static_cast<int>(received[i]), mContext);
        }
    }
}

void PosixSignalWatcher::RestoreSignalHandlers()
{
    for (size_t i = 0; i < mSignalCount; ++i)
    {
#if defined(__APPLE__)
        // NOLINTBEGIN(bugprone-signal-handler)
        ::signal(mSignals[i], mPrevHandlers[i]);
        // NOLINTEND(bugprone-signal-handler)
#else
        ::sigaction(mSignals[i], &mPrevActions[i], nullptr);
#endif
    }
    mSignalCount = 0;
}

CHIP_ERROR PosixSignalWatcher::Start(Layer & layer, Span<const int> signals, Callback callback, intptr_t context,
                                     AsyncSignalSafeHook asyncSignalSafeHook)
{
    VerifyOrReturnError(!mActive, CHIP_ERROR_INCORRECT_STATE);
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

    VerifyOrReturnError(!gWatcherActive.exchange(true, std::memory_order_acq_rel), CHIP_ERROR_BUSY);

    mLayer = &layer;
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
    auto & socketsLayer = static_cast<LayerSockets &>(layer);
    mToken              = socketsLayer.InvalidSocketWatchToken();
#endif
    mCallback    = callback;
    mContext     = context;
    mSignalCount = 0;
    mWatching    = false;
    mActive      = true;

    int fds[2] = { -1, -1 };
    if (::pipe(fds) < 0)
    {
        CHIP_ERROR err = CHIP_ERROR_POSIX(errno);
        Stop();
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
        auto & selectLayer = static_cast<LayerImplSelect &>(layer);
        selectLayer.EventSourceAdd(&mEventSource);
        selectLayer.Signal();
        mWatching = true;
    }
#endif
    if (err != CHIP_NO_ERROR)
    {
        Stop();
        return err;
    }

    // Publish globals before installing signal handlers so an immediate signal sees them.
    gAsyncSignalSafeHook.store(asyncSignalSafeHook, std::memory_order_release);
    gSignalWriteFd.store(mWriteFd, std::memory_order_seq_cst);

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
            Stop();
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
            Stop();
            return err;
        }
#endif
        mSignals[mSignalCount] = sig;
        ++mSignalCount;
    }

    return CHIP_NO_ERROR;
}

void PosixSignalWatcher::Stop()
{
    if (!mActive)
    {
        return;
    }

    // Restore dispositions and invalidate write fd before draining in-flight handlers,
    // so no handler can write to a closed or reused descriptor.
    RestoreSignalHandlers();
    gSignalWriteFd.store(-1, std::memory_order_seq_cst);
    gAsyncSignalSafeHook.store(nullptr, std::memory_order_release);

    while (gInFlightHandlers.load(std::memory_order_seq_cst) != 0)
    {
        ::sched_yield();
    }

    if (mWatching && mLayer != nullptr)
    {
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
        LogErrorOnFailure(static_cast<LayerSockets *>(mLayer)->StopWatchingSocket(&mToken));
#else
        auto * selectLayer = static_cast<LayerImplSelect *>(mLayer);
        selectLayer->EventSourceRemove(&mEventSource);
        selectLayer->Signal();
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

    mLayer    = nullptr;
    mCallback = nullptr;
    mContext  = 0;
    mActive   = false;
    gWatcherActive.store(false, std::memory_order_release);
}

} // namespace System
} // namespace chip

#endif // CHIP_SYSTEM_CONFIG_USE_SOCKETS || !CHIP_SYSTEM_CONFIG_USE_DISPATCH
