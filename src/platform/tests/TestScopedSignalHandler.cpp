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
#include <platform/ScopedSignalHandler.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <memory>
#include <pthread.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace chip;
using namespace chip::DeviceLayer;

#if CHIP_SYSTEM_CONFIG_TEST && !(CHIP_DEVICE_LAYER_TARGET_DARWIN && CHIP_SYSTEM_CONFIG_USE_DISPATCH)
namespace chip::DeviceLayer::Internal {
void SetPosixSignalHandlerTestHook(void (*hook)(int));
} // namespace chip::DeviceLayer::Internal
#endif

namespace {

class TestScopedSignalHandler : public ::testing::Test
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

struct CallbackState
{
    int receivedSignal                = 0;
    int callCount                     = 0;
    std::thread::id callbackTid       = {};
    bool stackLockedDuringCall        = false;
    std::atomic<bool> loopActive      = false;
    std::atomic<bool> stopWork        = false;
    std::atomic<bool> workStarted     = false;
    ScopedSignalHandler * activeOwner = nullptr;
};

CallbackState * gState = nullptr;

void NoopCallback(int) {}

void RecordAndStopLoop(int signum)
{
    ASSERT_NE(gState, nullptr);
    gState->receivedSignal        = signum;
    gState->callCount             = gState->callCount + 1;
    gState->callbackTid           = std::this_thread::get_id();
    gState->stackLockedDuringCall = PlatformMgr().IsChipStackLockedByCurrentThread();
    gState->stopWork              = true;
    EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
}

void DisarmAndStopLoop(int signum)
{
    ASSERT_NE(gState, nullptr);
    gState->receivedSignal = signum;
    gState->callCount      = gState->callCount + 1;
    if (gState->activeOwner != nullptr)
    {
        gState->activeOwner->Disarm();
    }
    EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
}

#if CHIP_SYSTEM_CONFIG_TEST && !(CHIP_DEVICE_LAYER_TARGET_DARWIN && CHIP_SYSTEM_CONFIG_USE_DISPATCH)
std::atomic<bool> gInFlightHookEntered{ false };
std::atomic<bool> gAllowInFlightHookExit{ false };

void BlockingHook(int)
{
    gInFlightHookEntered = true;
    while (!gAllowInFlightHookExit)
    {
    }
}
#endif

TEST_F(TestScopedSignalHandler, RejectsInvalidArguments)
{
    ScopedSignalHandler handler;

    EXPECT_EQ(handler.Arm({ SIGUSR1 }, nullptr), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(handler.Arm(Span<const int>(), NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(handler.Arm({ SIGUSR1, SIGUSR2, SIGINT, SIGTERM, SIGHUP }, NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(handler.Arm({ 0 }, NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(handler.Arm({ -1 }, NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(handler.Arm({ 256 }, NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_NE(handler.Arm({ SIGKILL }, NoopCallback), CHIP_NO_ERROR);
    EXPECT_NE(handler.Arm({ SIGSTOP }, NoopCallback), CHIP_NO_ERROR);
}

TEST_F(TestScopedSignalHandler, RejectsDuplicateSignals)
{
    ScopedSignalHandler handler;

    EXPECT_EQ(handler.Arm({ SIGUSR1, SIGUSR1 }, NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(handler.Arm({ SIGUSR1, SIGUSR2, SIGUSR1 }, NoopCallback), CHIP_ERROR_INVALID_ARGUMENT);

    ASSERT_SUCCESS(handler.Arm({ SIGUSR1 }, NoopCallback));
    handler.Disarm();
}

TEST_F(TestScopedSignalHandler, RejectsSecondArmedHandler)
{
    ScopedSignalHandler first;
    ScopedSignalHandler second;

    ASSERT_SUCCESS(first.Arm({ SIGUSR1 }, NoopCallback));
    EXPECT_EQ(first.Arm({ SIGUSR1 }, NoopCallback), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(second.Arm({ SIGUSR1 }, NoopCallback), CHIP_ERROR_BUSY);

    first.Disarm();
    ASSERT_SUCCESS(second.Arm({ SIGUSR1 }, NoopCallback));
    second.Disarm();
}

TEST_F(TestScopedSignalHandler, DeliversSignalOnEventLoopThread)
{
    CallbackState state;
    gState = &state;

    {
        ScopedSignalHandler handler({ SIGUSR1 }, RecordAndStopLoop);

        ASSERT_SUCCESS(PlatformMgr().ScheduleWork(
            [](intptr_t context) {
                auto * s      = reinterpret_cast<CallbackState *>(context);
                s->loopActive = true;
            },
            reinterpret_cast<intptr_t>(&state)));

        std::thread sender([&state]() {
            while (!state.loopActive)
            {
                std::this_thread::yield();
            }
            EXPECT_EQ(::kill(::getpid(), SIGUSR1), 0);
        });

        const std::thread::id mainTid = std::this_thread::get_id();
        PlatformMgr().RunEventLoop();
        sender.join();

#if !CHIP_SYSTEM_CONFIG_USE_DISPATCH
        EXPECT_EQ(state.callbackTid, mainTid);
#else
        (void) mainTid;
#endif
    }

    gState = nullptr;
    EXPECT_EQ(state.callCount, 1);
    EXPECT_EQ(state.receivedSignal, SIGUSR1);
    EXPECT_TRUE(state.stackLockedDuringCall);
}

TEST_F(TestScopedSignalHandler, DeliversSignalSentBeforeEventLoopStarts)
{
    CallbackState state;
    gState = &state;

    {
        ScopedSignalHandler handler({ SIGUSR1 }, RecordAndStopLoop);
        ASSERT_EQ(::kill(::getpid(), SIGUSR1), 0);
        PlatformMgr().RunEventLoop();
    }

    gState = nullptr;
    EXPECT_EQ(state.callCount, 1);
    EXPECT_EQ(state.receivedSignal, SIGUSR1);
}

TEST_F(TestScopedSignalHandler, DisarmInsideCallbackIsSafe)
{
    CallbackState state;
    gState = &state;

    ScopedSignalHandler handler;
    state.activeOwner = &handler;
    ASSERT_SUCCESS(handler.Arm({ SIGUSR1 }, DisarmAndStopLoop));

    ASSERT_EQ(::kill(::getpid(), SIGUSR1), 0);
    PlatformMgr().RunEventLoop();
    // Second Disarm() after disarming inside callback must remain a no-op.
    handler.Disarm();

    gState = nullptr;
    EXPECT_EQ(state.callCount, 1);
    EXPECT_EQ(state.receivedSignal, SIGUSR1);
}

TEST_F(TestScopedSignalHandler, StaleSignalBeforeDisarmDoesNotTriggerNextHandler)
{
    CallbackState state;
    gState = &state;

    {
        ScopedSignalHandler first;
        ASSERT_SUCCESS(first.Arm({ SIGUSR1 }, RecordAndStopLoop));
        ASSERT_EQ(::kill(::getpid(), SIGUSR1), 0);
        // Allow asynchronous signal delivery (e.g. Darwin mSignalQueue -> suspended mWorkQueue)
        // to enqueue before Disarm().
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        first.Disarm();

        ScopedSignalHandler second;
        ASSERT_SUCCESS(second.Arm({ SIGUSR2 }, RecordAndStopLoop));

        ASSERT_SUCCESS(PlatformMgr().ScheduleWork([](intptr_t) { EXPECT_EQ(::kill(::getpid(), SIGUSR2), 0); }, 0));

        PlatformMgr().RunEventLoop();
    }

    gState = nullptr;
    EXPECT_EQ(state.callCount, 1);
    EXPECT_EQ(state.receivedSignal, SIGUSR2);
}

TEST_F(TestScopedSignalHandler, RearmAfterOneShotDeliverySucceeds)
{
    CallbackState state;
    gState = &state;

    {
        ScopedSignalHandler handler;
        ASSERT_SUCCESS(handler.Arm({ SIGUSR1 }, RecordAndStopLoop));
        ASSERT_EQ(::kill(::getpid(), SIGUSR1), 0);
        PlatformMgr().RunEventLoop();

        EXPECT_EQ(state.callCount, 1);
        EXPECT_EQ(state.receivedSignal, SIGUSR1);

        // One-shot delivery disarms the handler, so re-arming without an explicit Disarm() succeeds.
        ASSERT_SUCCESS(handler.Arm({ SIGUSR2 }, RecordAndStopLoop));
        ASSERT_EQ(::kill(::getpid(), SIGUSR2), 0);
        PlatformMgr().RunEventLoop();
    }

    gState = nullptr;
    EXPECT_EQ(state.callCount, 2);
    EXPECT_EQ(state.receivedSignal, SIGUSR2);
}

TEST_F(TestScopedSignalHandler, ConcurrentSignalDuringEventQueueAndHeapStress)
{
    // Reproduces the race where a termination signal interrupts the event loop
    // thread while it holds DeviceSafeQueue's mutex or the allocator lock.
    constexpr int kIterations = 50;

    for (int iter = 0; iter < kIterations; ++iter)
    {
        CallbackState state;
        gState = &state;

        {
            ScopedSignalHandler handler({ SIGUSR1 }, RecordAndStopLoop);

            auto churnWork = [](intptr_t context) {
                auto * s       = reinterpret_cast<CallbackState *>(context);
                s->workStarted = true;
                if (s->stopWork)
                {
                    return;
                }
                std::vector<std::unique_ptr<int>> allocations;
                allocations.reserve(16);
                for (int i = 0; i < 16; ++i)
                {
                    allocations.push_back(std::make_unique<int>(i));
                }
                EXPECT_SUCCESS(PlatformMgr().ScheduleWork(
                    [](intptr_t inner) {
                        auto * innerState = reinterpret_cast<CallbackState *>(inner);
                        if (!innerState->stopWork)
                        {
                            EXPECT_SUCCESS(SystemLayer().ScheduleLambda([innerState]() {
                                if (!innerState->stopWork)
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

            const pthread_t mainThread = ::pthread_self();
            std::thread sender([&state, mainThread]() {
                while (!state.workStarted)
                {
                    std::this_thread::yield();
                }
#if CHIP_DEVICE_LAYER_TARGET_DARWIN && CHIP_SYSTEM_CONFIG_USE_DISPATCH
                (void) mainThread;
                EXPECT_EQ(::kill(::getpid(), SIGUSR1), 0);
#else
                EXPECT_EQ(::pthread_kill(mainThread, SIGUSR1), 0);
#endif
            });

            PlatformMgr().RunEventLoop();
            sender.join();
        }

        gState = nullptr;
        EXPECT_EQ(state.callCount, 1);
    }
}

#if CHIP_SYSTEM_CONFIG_TEST && !(CHIP_DEVICE_LAYER_TARGET_DARWIN && CHIP_SYSTEM_CONFIG_USE_DISPATCH)
struct ScopedTestSignalHook
{
    explicit ScopedTestSignalHook(void (*hook)(int)) { Internal::SetPosixSignalHandlerTestHook(hook); }
    ~ScopedTestSignalHook() { Internal::SetPosixSignalHandlerTestHook(nullptr); }
};

TEST_F(TestScopedSignalHandler, ConcurrentDisarmWaitsForInFlightHandler)
{
    ScopedSignalHandler handler;
    ASSERT_SUCCESS(handler.Arm({ SIGUSR1 }, NoopCallback));

    gInFlightHookEntered   = false;
    gAllowInFlightHookExit = false;
    ScopedTestSignalHook hookGuard(BlockingHook);

    std::atomic<bool> targetReady{ false };
    std::atomic<bool> workerExit{ false };
    pthread_t targetThread = {};

    std::thread worker([&]() {
        targetThread = ::pthread_self();
        targetReady  = true;
        while (!workerExit)
        {
            std::this_thread::yield();
        }
    });

    while (!targetReady)
    {
        std::this_thread::yield();
    }

    const int killResult = ::pthread_kill(targetThread, SIGUSR1);
    EXPECT_EQ(killResult, 0);
    if (killResult != 0)
    {
        gAllowInFlightHookExit = true;
        workerExit             = true;
        worker.join();
        handler.Disarm();
        return;
    }

    while (!gInFlightHookEntered)
    {
        std::this_thread::yield();
    }

    std::atomic<bool> callingDisarm{ false };
    std::atomic<bool> disarmFinished{ false };
    std::atomic<bool> observedDisarmBlocked{ false };

    std::thread releaser([&]() {
        while (!callingDisarm)
        {
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        observedDisarmBlocked  = !disarmFinished;
        gAllowInFlightHookExit = true;
    });

    callingDisarm = true;
    handler.Disarm();
    disarmFinished = true;

    workerExit = true;
    releaser.join();
    worker.join();

    EXPECT_TRUE(observedDisarmBlocked);
}
#endif

} // namespace
