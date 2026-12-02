/*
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

#include <pw_unit_test/framework.h>

#include <lib/core/ErrorStr.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/PosixSignalWatcher.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <memory>
#include <pthread.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace chip;
using namespace chip::System;
using namespace chip::DeviceLayer;

namespace {

class TestPosixSignalWatcher : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(chip::Platform::MemoryInit());
        ASSERT_SUCCESS(PlatformMgr().InitChipStack());
    }

    static void TearDownTestSuite()
    {
        PlatformMgr().Shutdown();
        chip::Platform::MemoryShutdown();
    }
};

std::atomic<int> gHookSignal{ 0 };
std::atomic<bool> gInFlightHookEntered{ false };
std::atomic<bool> gAllowInFlightHookExit{ false };

void RecordHookSignal(int signum)
{
    gHookSignal.store(signum, std::memory_order_relaxed);
}

void BlockingHook(int)
{
    gInFlightHookEntered.store(true, std::memory_order_release);
    while (!gAllowInFlightHookExit.load(std::memory_order_acquire))
    {
    }
}

TEST_F(TestPosixSignalWatcher, RejectsInvalidArguments)
{
    PosixSignalWatcher watcher;
    const int kValidSignals[] = { SIGUSR1 };
    auto noopCallback         = [](int, intptr_t) {};

    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(kValidSignals), nullptr), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(), noopCallback), CHIP_ERROR_INVALID_ARGUMENT);

    const int kTooManySignals[] = { SIGUSR1, SIGUSR2, SIGINT, SIGTERM, SIGHUP };
    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(kTooManySignals), noopCallback), CHIP_ERROR_INVALID_ARGUMENT);

    const int kInvalidZero[] = { 0 };
    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(kInvalidZero), noopCallback), CHIP_ERROR_INVALID_ARGUMENT);

    const int kInvalidNeg[] = { -1 };
    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(kInvalidNeg), noopCallback), CHIP_ERROR_INVALID_ARGUMENT);
}

TEST_F(TestPosixSignalWatcher, RejectsDuplicateSignals)
{
    PosixSignalWatcher watcher;
    auto noopCallback = [](int, intptr_t) {};

    const int kAdjacentDuplicates[] = { SIGUSR1, SIGUSR1 };
    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(kAdjacentDuplicates), noopCallback), CHIP_ERROR_INVALID_ARGUMENT);

    const int kNonAdjacentDuplicates[] = { SIGUSR1, SIGUSR2, SIGUSR1 };
    EXPECT_EQ(watcher.Start(SystemLayer(), Span<const int>(kNonAdjacentDuplicates), noopCallback), CHIP_ERROR_INVALID_ARGUMENT);

    const int kValidSignals[] = { SIGUSR1 };
    ASSERT_SUCCESS(watcher.Start(SystemLayer(), Span<const int>(kValidSignals), noopCallback));
    watcher.Stop();
}

TEST_F(TestPosixSignalWatcher, RejectsSecondActiveWatcher)
{
    const int kSignals[] = { SIGUSR1 };
    auto noopCallback    = [](int, intptr_t) {};

    PosixSignalWatcher first;
    PosixSignalWatcher second;

    ASSERT_SUCCESS(first.Start(SystemLayer(), Span<const int>(kSignals), noopCallback));
    EXPECT_EQ(first.Start(SystemLayer(), Span<const int>(kSignals), noopCallback), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(second.Start(SystemLayer(), Span<const int>(kSignals), noopCallback), CHIP_ERROR_BUSY);

    first.Stop();
    ASSERT_SUCCESS(second.Start(SystemLayer(), Span<const int>(kSignals), noopCallback));
    second.Stop();
}

TEST_F(TestPosixSignalWatcher, DeliversSignalOnEventLoopThread)
{
    struct CallbackState
    {
        int receivedSignal           = 0;
        int callCount                = 0;
        std::thread::id callbackTid  = {};
        bool stackLockedDuringCall   = false;
        std::atomic<bool> loopActive = false;
    } state;

    gHookSignal.store(0, std::memory_order_relaxed);

    const int kSignals[] = { SIGUSR1 };
    PosixSignalWatcher watcher;
    ASSERT_SUCCESS(watcher.Start(
        SystemLayer(), Span<const int>(kSignals),
        [](int signum, intptr_t context) {
            auto * s                 = reinterpret_cast<CallbackState *>(context);
            s->receivedSignal        = signum;
            s->callCount             = s->callCount + 1;
            s->callbackTid           = std::this_thread::get_id();
            s->stackLockedDuringCall = PlatformMgr().IsChipStackLockedByCurrentThread();
            EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
        },
        reinterpret_cast<intptr_t>(&state), RecordHookSignal));

    // Mark loop entry from inside the event loop so the sender signals while the loop is running.
    ASSERT_SUCCESS(PlatformMgr().ScheduleWork(
        [](intptr_t context) {
            auto * s = reinterpret_cast<CallbackState *>(context);
            s->loopActive.store(true, std::memory_order_release);
        },
        reinterpret_cast<intptr_t>(&state)));

    std::thread sender([&state]() {
        while (!state.loopActive.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        EXPECT_EQ(::kill(::getpid(), SIGUSR1), 0);
    });

    const std::thread::id mainTid = std::this_thread::get_id();
    PlatformMgr().RunEventLoop();
    sender.join();
    watcher.Stop();

    EXPECT_EQ(gHookSignal.load(std::memory_order_relaxed), SIGUSR1);
    EXPECT_EQ(state.callCount, 1);
    EXPECT_EQ(state.receivedSignal, SIGUSR1);
    EXPECT_TRUE(state.stackLockedDuringCall);
#if !CHIP_SYSTEM_CONFIG_USE_DISPATCH
    EXPECT_EQ(state.callbackTid, mainTid);
#else
    (void) mainTid;
#endif
}

TEST_F(TestPosixSignalWatcher, DeliversSignalSentBeforeEventLoopStarts)
{
    struct CallbackState
    {
        int receivedSignal = 0;
        int callCount      = 0;
    } state;

    const int kSignals[] = { SIGUSR1 };
    PosixSignalWatcher watcher;
    ASSERT_SUCCESS(watcher.Start(
        SystemLayer(), Span<const int>(kSignals),
        [](int signum, intptr_t context) {
            auto * s          = reinterpret_cast<CallbackState *>(context);
            s->receivedSignal = signum;
            s->callCount      = s->callCount + 1;
            EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
        },
        reinterpret_cast<intptr_t>(&state)));

    ASSERT_EQ(::kill(::getpid(), SIGUSR1), 0);
    PlatformMgr().RunEventLoop();
    watcher.Stop();

    EXPECT_EQ(state.callCount, 1);
    EXPECT_EQ(state.receivedSignal, SIGUSR1);
}

TEST_F(TestPosixSignalWatcher, StopInsideCallbackIsSafe)
{
    struct CallbackState
    {
        PosixSignalWatcher * watcher = nullptr;
        int callCount                = 0;
    } state;

    const int kSignals[] = { SIGUSR1 };
    PosixSignalWatcher watcher;
    state.watcher = &watcher;

    ASSERT_SUCCESS(watcher.Start(
        SystemLayer(), Span<const int>(kSignals),
        [](int, intptr_t context) {
            auto * s = reinterpret_cast<CallbackState *>(context);
            s->callCount++;
            s->watcher->Stop();
            EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
        },
        reinterpret_cast<intptr_t>(&state)));

    ASSERT_EQ(::kill(::getpid(), SIGUSR1), 0);
    PlatformMgr().RunEventLoop();
    // Second Stop() after stopping inside callback must remain a no-op.
    watcher.Stop();

    EXPECT_EQ(state.callCount, 1);
}

TEST_F(TestPosixSignalWatcher, ConcurrentSignalDuringEventQueueAndHeapStress)
{
    // Reproduces the race where a termination signal interrupts the event loop
    // thread while it holds DeviceSafeQueue's mutex or the allocator lock.
    constexpr int kIterations = 50;

    for (int iter = 0; iter < kIterations; ++iter)
    {
        struct StressState
        {
            std::atomic<bool> stopWork{ false };
            std::atomic<bool> workStarted{ false };
            int signalCount = 0;
        } state;

        const int kSignals[] = { SIGUSR1 };
        PosixSignalWatcher watcher;
        ASSERT_SUCCESS(watcher.Start(
            SystemLayer(), Span<const int>(kSignals),
            [](int, intptr_t context) {
                auto * s = reinterpret_cast<StressState *>(context);
                s->signalCount++;
                s->stopWork.store(true, std::memory_order_release);
                EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
            },
            reinterpret_cast<intptr_t>(&state)));

        auto churnWork = [](intptr_t context) {
            auto * s = reinterpret_cast<StressState *>(context);
            s->workStarted.store(true, std::memory_order_release);
            if (s->stopWork.load(std::memory_order_acquire))
            {
                return;
            }
            // Exercise heap allocations and event queue push/pop continuously.
            std::vector<std::unique_ptr<int>> allocations;
            allocations.reserve(16);
            for (int i = 0; i < 16; ++i)
            {
                allocations.push_back(std::make_unique<int>(i));
            }
            EXPECT_SUCCESS(PlatformMgr().ScheduleWork(
                [](intptr_t inner) {
                    auto * innerState = reinterpret_cast<StressState *>(inner);
                    if (!innerState->stopWork.load(std::memory_order_acquire))
                    {
                        EXPECT_SUCCESS(SystemLayer().ScheduleLambda([innerState]() {
                            if (!innerState->stopWork.load(std::memory_order_acquire))
                            {
                                std::vector<int> scratch(64, 1);
                                (void) scratch.size();
                            }
                        }));
                    }
                },
                context));
        };

        for (int burst = 0; burst < 64; ++burst)
        {
            ASSERT_SUCCESS(PlatformMgr().ScheduleWork(churnWork, reinterpret_cast<intptr_t>(&state)));
        }

        const pthread_t mainThread = pthread_self();
        std::thread sender([&state, mainThread]() {
            while (!state.workStarted.load(std::memory_order_acquire))
            {
                std::this_thread::yield();
            }
            EXPECT_EQ(::pthread_kill(mainThread, SIGUSR1), 0);
        });

        PlatformMgr().RunEventLoop();
        sender.join();
        watcher.Stop();

        EXPECT_EQ(state.signalCount, 1);
    }
}

TEST_F(TestPosixSignalWatcher, ConcurrentStopWaitsForInFlightHandler)
{
    gInFlightHookEntered.store(false, std::memory_order_relaxed);
    gAllowInFlightHookExit.store(false, std::memory_order_relaxed);

    const int kSignals[] = { SIGUSR1 };
    PosixSignalWatcher watcher;
    ASSERT_SUCCESS(watcher.Start(
        SystemLayer(), Span<const int>(kSignals), [](int, intptr_t) {}, 0, BlockingHook));

    std::atomic<bool> targetReady{ false };
    std::atomic<bool> workerExit{ false };
    pthread_t targetThread = {};

    std::thread worker([&]() {
        targetThread = ::pthread_self();
        targetReady.store(true, std::memory_order_release);
        while (!workerExit.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
    });

    while (!targetReady.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
    }

    const int killResult = ::pthread_kill(targetThread, SIGUSR1);
    EXPECT_EQ(killResult, 0);
    if (killResult != 0)
    {
        gAllowInFlightHookExit.store(true, std::memory_order_release);
        workerExit.store(true, std::memory_order_release);
        worker.join();
        watcher.Stop();
        return;
    }

    while (!gInFlightHookEntered.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
    }

    std::atomic<bool> callingStop{ false };
    std::atomic<bool> stopFinished{ false };
    std::atomic<bool> observedStopBlocked{ false };

    std::thread releaser([&]() {
        while (!callingStop.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        observedStopBlocked.store(!stopFinished.load(std::memory_order_acquire), std::memory_order_release);
        gAllowInFlightHookExit.store(true, std::memory_order_release);
    });

    callingStop.store(true, std::memory_order_release);
    watcher.Stop();
    stopFinished.store(true, std::memory_order_release);

    workerExit.store(true, std::memory_order_release);
    releaser.join();
    worker.join();

    EXPECT_TRUE(observedStopBlocked.load(std::memory_order_acquire));
}

} // namespace
