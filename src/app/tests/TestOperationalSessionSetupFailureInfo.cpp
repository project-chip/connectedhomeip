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
 *      Unit tests for the CASE attempt and BUSY counts OperationalSessionSetup reports when it gives up or succeeds.
 */

#include <pw_unit_test/framework.h>

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#include <app/OperationalSessionSetup.h>
#include <app/tests/AppTestContext.h>
#include <lib/core/CHIPCore.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/EnforceFormat.h>
#include <lib/support/logging/CHIPLogging.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace chip {
namespace Testing {

class OperationalSessionSetupTestAccess
{
public:
    explicit OperationalSessionSetupTestAccess(OperationalSessionSetup & setup) : mSetup(setup) {}

    void ReceiveBusy(System::Clock::Milliseconds16 requestedDelay) { mSetup.OnResponderBusy(requestedDelay); }

    void StartCaseAttempt() { mSetup.NoteCaseAttemptStarted(); }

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

    void Succeed()
    {
        mSetup.DequeueConnectionCallbacks(CHIP_NO_ERROR, SessionEstablishmentStage::kNotInKeyExchange,
                                          OperationalSessionSetup::ReleaseBehavior::DoNotRelease);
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

    // Two attempts answered BUSY, the last one timed out.
    access.StartCaseAttempt();
    access.ReceiveBusy(System::Clock::Milliseconds16(500));
    access.StartCaseAttempt();
    access.ReceiveBusy(System::Clock::Milliseconds16(65535));
    access.StartCaseAttempt();
    access.GiveUp(CHIP_ERROR_TIMEOUT, SessionEstablishmentStage::kSentSigma1);

    EXPECT_EQ(recorded.calls, 1);
    EXPECT_EQ(recorded.error, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(recorded.busyResponseCount, 2u);
    EXPECT_EQ(recorded.lastBusyDelay.count(), 65535u);
    EXPECT_EQ(recorded.attemptCount, 3u);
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

TEST_F(TestOperationalSessionSetupFailureInfo, GiveUpCountsEveryAddressTried)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);
    RecordedFailure recorded;
    Callback::Callback<OperationalSessionSetup::OnSetupFailure> onSetupFailure(RecordFailure, &recorded);
    access.AddSetupFailureCallback(&onSetupFailure);
#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
    // One address lookup, whose two results were both tried.
    access.SetAttemptsDone(1);
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

    access.StartCaseAttempt();
    access.StartCaseAttempt();
    access.GiveUp(CHIP_ERROR_TIMEOUT, SessionEstablishmentStage::kSentSigma1);

    EXPECT_EQ(recorded.calls, 1);
    EXPECT_EQ(recorded.attemptCount, 2u);
}

#if CHIP_PROGRESS_LOGGING
#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES || CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
std::vector<std::string> gLogLines;

ENFORCE_FORMAT(3, 0) void CaptureLogLine(const char * module, uint8_t category, const char * msg, va_list args)
{
    char line[256] = {};
    vsnprintf(line, sizeof(line), msg, args);
    gLogLines.emplace_back(line);
}

bool LoggedLineContaining(const char * text)
{
    for (const auto & line : gLogLines)
    {
        if (line.find(text) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

class CapturedLogs
{
public:
    CapturedLogs() : mFilter(Logging::GetLogFilter())
    {
        gLogLines.clear();
        Logging::SetLogFilter(Logging::kLogCategory_Max);
        Logging::SetLogRedirectCallback(&CaptureLogLine);
    }
    ~CapturedLogs()
    {
        Logging::SetLogRedirectCallback(nullptr);
        Logging::SetLogFilter(mFilter);
    }

private:
    uint8_t mFilter;
};

TEST_F(TestOperationalSessionSetupFailureInfo, SuccessAfterBusyLogsTheCounts)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);

    // The first address answered BUSY and the second one established the session.
    access.StartCaseAttempt();
    access.ReceiveBusy(System::Clock::Milliseconds16(500));
    access.StartCaseAttempt();
    {
        CapturedLogs logs;
        access.Succeed();
    }

    EXPECT_TRUE(LoggedLineContaining("succeeded after 2 CASE attempt(s), 1 BUSY response(s), last BUSY delay 500 ms"));
}

TEST_F(TestOperationalSessionSetupFailureInfo, FirstTrySuccessLogsNothing)
{
    OperationalSessionSetup setup(InitParams(), nullptr, ScopedNodeId(kTestNodeId, kFabricIndex), &mReleaseDelegate);
    chip::Testing::OperationalSessionSetupTestAccess access(setup);

    access.StartCaseAttempt();
    {
        CapturedLogs logs;
        access.Succeed();
    }

    EXPECT_FALSE(LoggedLineContaining("succeeded after"));
}
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES || CHIP_CONFIG_ENABLE_BUSY_HANDLING_FOR_OPERATIONAL_SESSION_SETUP
#endif // CHIP_PROGRESS_LOGGING

} // namespace
