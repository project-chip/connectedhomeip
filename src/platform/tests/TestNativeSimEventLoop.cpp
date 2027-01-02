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

/**
 *    @file
 *      Tests the Zephyr event loop running on the native_sim board.
 *
 *      On native_sim the simulated Zephyr clock does not advance while a thread is blocked in
 *      the host select() call. With CONFIG_CHIP_EVENT_LOOP_YIELD an idle CHIP event
 *      loop must still let other Zephyr threads sleep and wake up, otherwise the console and
 *      shell threads are starved.
 */

#include <atomic>

#include <pw_unit_test/framework.h>

#include <lib/support/CHIPMem.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/TestOnlyCommissionableDataProvider.h>

#include <zephyr/kernel.h>

using namespace chip;
using namespace chip::DeviceLayer;

namespace {

constexpr int64_t kIdleSleepMs = 100;

K_THREAD_STACK_DEFINE(sEventLoopStack, CHIP_DEVICE_CONFIG_CHIP_TASK_STACK_SIZE);
struct k_thread sEventLoopThread;

void EventLoopThreadMain(void *, void *, void *)
{
    PlatformMgr().RunEventLoop();
}

} // namespace

class TestNativeSimEventLoop : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(chip::Platform::MemoryInit());

        static chip::DeviceLayer::TestOnlyCommissionableDataProvider commissionableDataProvider;
        chip::DeviceLayer::SetCommissionableDataProvider(&commissionableDataProvider);
    }

    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }
};

// If the event loop blocks Zephyr time while idle, k_msleep() in this thread never returns and
// the test runner times out.
TEST_F(TestNativeSimEventLoop, IdleEventLoopDoesNotStallOtherThreads)
{
#ifndef CONFIG_CHIP_EVENT_LOOP_YIELD
    GTEST_SKIP() << "Requires CONFIG_CHIP_EVENT_LOOP_YIELD=y";
#endif

    ASSERT_SUCCESS(PlatformMgr().InitChipStack());

    // The test owns the event loop thread so that it can join it before the callback state goes out of scope.
    k_thread_create(&sEventLoopThread, sEventLoopStack, K_THREAD_STACK_SIZEOF(sEventLoopStack), EventLoopThreadMain, nullptr,
                    nullptr, nullptr, CHIP_DEVICE_CONFIG_CHIP_TASK_PRIORITY, 0, K_NO_WAIT);

    std::atomic<bool> workRan{ false };
    EXPECT_SUCCESS(DeviceLayer::SystemLayer().ScheduleLambda([&]() { workRan = true; }));

    const int64_t start = k_uptime_get();
    k_msleep(kIdleSleepMs);
    EXPECT_GE(k_uptime_get() - start, kIdleSleepMs);
    EXPECT_TRUE(workRan);

    EXPECT_SUCCESS(PlatformMgr().StopEventLoopTask());
    EXPECT_EQ(k_thread_join(&sEventLoopThread, K_FOREVER), 0);

    PlatformMgr().Shutdown();
}
