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

#include <device/types/robotic-vacuum-cleaner/impl/SimulatedRoboticVacuumCleaner.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/Identify/Attributes.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

#include <map>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::Testing;

namespace {

constexpr EndpointId kEndpoint = 1;

// Like TimerDelegateMock, but holds one timer per TimerContext: the single-slot mock cannot verify
// that a specific cluster canceled its own timer, because any other CancelTimer() call clears it.
class MultiTimerDelegateMock : public TimerDelegate
{
public:
    CriticalFailure StartTimer(TimerContext * context, System::Clock::Timeout timeout) override
    {
        mTimers[context] = mNow + timeout;
        return CHIP_NO_ERROR;
    }

    void CancelTimer(TimerContext * context) override { mTimers.erase(context); }

    // Unlike the single-slot mock, IsTimerActive checks the context that was asked about.
    bool IsTimerActive(TimerContext * context) override
    {
        auto it = mTimers.find(context);
        return it == mTimers.end() ? false : it->second > mNow;
    }

    System::Clock::Timestamp GetCurrentMonotonicTimestamp() override { return mNow; }

    void AdvanceClock(System::Clock::Timeout timeout)
    {
        mNow += timeout;
        TimerContext * due                   = nullptr;
        System::Clock::Timestamp dueDeadline = System::Clock::Milliseconds64(0x7FFFFFFFFFFFFFFF);
        for (const auto & [context, deadline] : mTimers)
        {
            if (deadline <= mNow && deadline < dueDeadline)
            {
                due         = context;
                dueDeadline = deadline;
            }
        }
        if (due != nullptr)
        {
            mTimers.erase(due);
            due->TimerFired();
        }
    }

private:
    std::map<TimerContext *, System::Clock::Timestamp> mTimers;
    System::Clock::Timestamp mNow = System::Clock::Milliseconds64(0);
};

class MockIdentifyDelegate : public IdentifyDelegate
{
public:
    void OnIdentifyStart(IdentifyCluster &) override {}
    void OnIdentifyStop(IdentifyCluster &) override {}
    void OnTriggerEffect(IdentifyCluster &) override {}
    bool IsTriggerEffectEnabled() const override { return false; }
};

class TestSimulatedRoboticVacuumCleaner : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext())); }
    void TearDown() override { EXPECT_SUCCESS(mProvider.Shutdown()); }

protected:
    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    MultiTimerDelegateMock mTimerDelegate;
    MockIdentifyDelegate mIdentifyDelegate;
};

// The Identify cluster is a mandatory part of the Robotic Vacuum Cleaner device type, so
// registration must put it on the endpoint together with the RVC clusters.
TEST_F(TestSimulatedRoboticVacuumCleaner, RegisterAddsTheIdentifyCluster)
{
    SimulatedRoboticVacuumCleaner device(SimulatedRoboticVacuumCleaner::Context{
        .timerDelegate          = mTimerDelegate,
        .identifyDelegate       = mIdentifyDelegate,
        .diagnosticDataProvider = DeviceLayer::GetDiagnosticDataProvider(),
    });
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));
    EXPECT_EQ(device.GetEndpointId(), kEndpoint);

    // The read must go through the provider: a cluster member alone would also exist when the
    // cluster was never registered on the endpoint.
    ReadOnlyBufferBuilder<DataModel::ServerClusterEntry> builder;
    ASSERT_EQ(mProvider.ServerClusters(kEndpoint, builder), CHIP_NO_ERROR);
    auto clusters      = builder.TakeBuffer();
    bool identifyFound = false;
    for (const auto & entry : clusters)
    {
        identifyFound = identifyFound || entry.clusterId == Identify::Id;
    }
    EXPECT_TRUE(identifyFound);

    ClusterTester identifyTester(device.IdentifyCluster());
    uint16_t identifyTime = 0xFFFF;
    ASSERT_EQ(identifyTester.ReadAttribute(Identify::Attributes::IdentifyTime::Id, identifyTime), CHIP_NO_ERROR);
    EXPECT_EQ(identifyTime, static_cast<uint16_t>(0));

    device.Unregister(mProvider);
}

// Unregistering while the Identify cluster has an active timer must stop the timer: a later timer
// tick would otherwise call TimerFired() on clusters that Unregister() destroyed.
TEST_F(TestSimulatedRoboticVacuumCleaner, UnregisterCancelsTheIdentifyTimer)
{
    SimulatedRoboticVacuumCleaner device(SimulatedRoboticVacuumCleaner::Context{
        .timerDelegate          = mTimerDelegate,
        .identifyDelegate       = mIdentifyDelegate,
        .diagnosticDataProvider = DeviceLayer::GetDiagnosticDataProvider(),
    });
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));

    // IsTimerActive/AdvanceClock only compare the stored context pointer, they never dereference it,
    // so it is safe to hand them the cluster pointer captured before the unregister.
    IdentifyCluster * identifyCluster = &device.IdentifyCluster();
    ClusterTester identifyTester(*identifyCluster);
    ASSERT_EQ(identifyTester.WriteAttribute(Identify::Attributes::IdentifyTime::Id, static_cast<uint16_t>(5)), CHIP_NO_ERROR);
    EXPECT_TRUE(mTimerDelegate.IsTimerActive(identifyCluster));

    device.Unregister(mProvider);

    EXPECT_FALSE(mTimerDelegate.IsTimerActive(identifyCluster));
    // An asan run on this tick would catch a pending timer that survived the unregister.
    mTimerDelegate.AdvanceClock(System::Clock::Seconds16(10));
}

// The optional-cluster step of Register() fails late, after the mandatory clusters were already
// added: the registration transaction must roll the partial registration back, and the endpoint
// must be free for a subsequent registration.
class FailingOptionalClusters : public SimulatedRoboticVacuumCleaner
{
public:
    using SimulatedRoboticVacuumCleaner::SimulatedRoboticVacuumCleaner;

protected:
    CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider) override
    {
        return CHIP_ERROR_INTERNAL;
    }
};

TEST_F(TestSimulatedRoboticVacuumCleaner, RollsBackAPartialRegistration)
{
    FailingOptionalClusters device(SimulatedRoboticVacuumCleaner::Context{
        .timerDelegate          = mTimerDelegate,
        .identifyDelegate       = mIdentifyDelegate,
        .diagnosticDataProvider = DeviceLayer::GetDiagnosticDataProvider(),
    });
    EXPECT_NE(device.Register(kEndpoint, mProvider), CHIP_NO_ERROR);
    EXPECT_EQ(device.GetEndpointId(), kInvalidEndpointId);

    // None of the rolled back clusters may leak into the provider: the endpoint accepts a fresh
    // registration, which only succeeds when no leftover endpoint or cluster is registered.
    SimulatedRoboticVacuumCleaner retry(SimulatedRoboticVacuumCleaner::Context{
        .timerDelegate          = mTimerDelegate,
        .identifyDelegate       = mIdentifyDelegate,
        .diagnosticDataProvider = DeviceLayer::GetDiagnosticDataProvider(),
    });
    ASSERT_SUCCESS(retry.Register(kEndpoint, mProvider));
    EXPECT_EQ(retry.GetEndpointId(), kEndpoint);

    retry.Unregister(mProvider);
}

} // namespace
