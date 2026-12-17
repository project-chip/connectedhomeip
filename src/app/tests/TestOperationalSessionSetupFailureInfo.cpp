/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *    All rights reserved.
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
 *      Unit tests for the attempt and BUSY counts OperationalSessionSetup reports when it gives up.
 */

#include <pw_unit_test/framework.h>

#include <app/OperationalSessionSetup.h>
#include <app/tests/AppTestContext.h>
#include <lib/core/CHIPCore.h>
#include <lib/support/CodeUtils.h>

namespace chip {
namespace Testing {

class OperationalSessionSetupTestAccess
{
public:
    explicit OperationalSessionSetupTestAccess(OperationalSessionSetup & setup) : mSetup(setup) {}

    void ReceiveBusy(System::Clock::Milliseconds16 requestedDelay) { mSetup.OnResponderBusy(requestedDelay); }

#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
    void SetAttemptsDone(uint8_t attemptsDone) { mSetup.mAttemptsDone = attemptsDone; }
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

    void AddSetupFailureCallback(Callback::Callback<OperationalSessionSetup::OnSetupFailure> * onSetupFailure)
    {
        mSetup.EnqueueConnectionCallbacks(nullptr, nullptr, onSetupFailure);
    }

    void GiveUp(CHIP_ERROR error, SessionEstablishmentStage stage)
    {
        mSetup.DequeueConnectionCallbacks(error, stage, OperationalSessionSetup::ReleaseBehavior::DoNotRelease);
    }

private:
    OperationalSessionSetup & mSetup;
};

} // namespace Testing
} // namespace chip

using namespace chip;

namespace {

constexpr NodeId kTestNodeId       = 0x123456789abcdefULL;
constexpr FabricIndex kFabricIndex = 1;

class NoopReleaseDelegate : public OperationalSessionReleaseDelegate
{
public:
    void ReleaseSession(OperationalSessionSetup * sessionSetup) override {}
};

struct RecordedFailure
{
    int calls                                        = 0;
    CHIP_ERROR error                                 = CHIP_NO_ERROR;
    uint8_t attemptCount                             = 0;
    uint8_t busyResponseCount                        = 0;
    System::Clock::Milliseconds16 lastBusyDelay      = System::Clock::kZero;
    bool hasRequestedBusyDelay                       = false;
    System::Clock::Milliseconds16 requestedBusyDelay = System::Clock::kZero;
};

void RecordFailure(void * context, const OperationalSessionSetup::ConnectionFailureInfo & failureInfo)
{
    auto * recorded = static_cast<RecordedFailure *>(context);
    recorded->calls++;
    recorded->error             = failureInfo.error;
    recorded->attemptCount      = failureInfo.attemptCount;
    recorded->busyResponseCount = failureInfo.busyResponseCount;
    recorded->lastBusyDelay     = failureInfo.lastBusyDelay;
#if CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
    recorded->hasRequestedBusyDelay = failureInfo.requestedBusyDelay.HasValue();
    recorded->requestedBusyDelay    = failureInfo.requestedBusyDelay.ValueOr(System::Clock::kZero);
#endif // CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
}

class TestOperationalSessionSetupFailureInfo : public chip::Testing::AppContext
{
protected:
    CASEClientInitParams InitParams()
    {
        CASEClientInitParams params;
        params.exchangeMgr = &GetExchangeManager();
        return params;
    }

    NoopReleaseDelegate mReleaseDelegate;
};

TEST_F(TestOperationalSessionSetupFailureInfo, GiveUpWithoutBusyReportsNoBusyResponses)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);
    RecordedFailure recorded;
    Callback::Callback<OperationalSessionSetup::OnSetupFailure> onSetupFailure(RecordFailure, &recorded);
    access.AddSetupFailureCallback(&onSetupFailure);

    access.GiveUp(CHIP_ERROR_TIMEOUT, SessionEstablishmentStage::kSentSigma1);

    EXPECT_EQ(recorded.calls, 1);
    EXPECT_EQ(recorded.error, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(recorded.busyResponseCount, 0u);
    EXPECT_EQ(recorded.lastBusyDelay.count(), 0u);
    EXPECT_EQ(recorded.attemptCount, 0u);
}

#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES || CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
TEST_F(TestOperationalSessionSetupFailureInfo, GiveUpAfterBusyAndTimeoutReportsTheCounts)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);
    RecordedFailure recorded;
    Callback::Callback<OperationalSessionSetup::OnSetupFailure> onSetupFailure(RecordFailure, &recorded);
    access.AddSetupFailureCallback(&onSetupFailure);
#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
    access.SetAttemptsDone(3);
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

    // Two attempts answered BUSY, the last one timed out.
    access.ReceiveBusy(System::Clock::Milliseconds16(500));
    access.ReceiveBusy(System::Clock::Milliseconds16(65535));
    access.GiveUp(CHIP_ERROR_TIMEOUT, SessionEstablishmentStage::kSentSigma1);

    EXPECT_EQ(recorded.calls, 1);
    EXPECT_EQ(recorded.error, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(recorded.busyResponseCount, 2u);
    EXPECT_EQ(recorded.lastBusyDelay.count(), 65535u);
#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
    EXPECT_EQ(recorded.attemptCount, 3u);
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
    EXPECT_FALSE(recorded.hasRequestedBusyDelay);
}

TEST_F(TestOperationalSessionSetupFailureInfo, GiveUpOnBusyReportsTheCountAndTheLastDelay)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);
    RecordedFailure recorded;
    Callback::Callback<OperationalSessionSetup::OnSetupFailure> onSetupFailure(RecordFailure, &recorded);
    access.AddSetupFailureCallback(&onSetupFailure);

    access.ReceiveBusy(System::Clock::Milliseconds16(1000));
    access.ReceiveBusy(System::Clock::Milliseconds16(2000));
    access.GiveUp(CHIP_ERROR_BUSY, SessionEstablishmentStage::kSentSigma1);

    EXPECT_EQ(recorded.calls, 1);
    EXPECT_EQ(recorded.busyResponseCount, 2u);
    EXPECT_EQ(recorded.lastBusyDelay.count(), 2000u);
#if CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
    EXPECT_TRUE(recorded.hasRequestedBusyDelay);
    EXPECT_EQ(recorded.requestedBusyDelay.count(), 2000u);
#endif // CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
}

TEST_F(TestOperationalSessionSetupFailureInfo, BusyCountSaturates)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);
    RecordedFailure recorded;
    Callback::Callback<OperationalSessionSetup::OnSetupFailure> onSetupFailure(RecordFailure, &recorded);
    access.AddSetupFailureCallback(&onSetupFailure);

    for (int i = 0; i < 300; ++i)
    {
        access.ReceiveBusy(System::Clock::Milliseconds16(10));
    }
    access.GiveUp(CHIP_ERROR_TIMEOUT, SessionEstablishmentStage::kSentSigma1);

    EXPECT_EQ(recorded.busyResponseCount, UINT8_MAX);
}
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES || CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP

} // namespace
