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
 *      Unit tests for the CASE failure and BUSY counts ReadClient keeps between established subscriptions.
 */

#include <pw_unit_test/framework.h>

#include <app/InteractionModelEngine.h>
#include <app/ReadClient.h>
#include <app/tests/AppTestContext.h>
#include <lib/core/CHIPCore.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace chip {
namespace Testing {

class ReadClientTestAccess
{
public:
    explicit ReadClientTestAccess(app::ReadClient & client) : mClient(client) {}

    void NoteCaseFailure(const OperationalSessionSetup::ConnectionFailureInfo & failureInfo)
    {
        mClient.NoteCaseFailure(failureInfo);
    }
    void NoteSubscriptionEstablished() { mClient.NoteSubscriptionEstablished(); }

#if CHIP_PROGRESS_LOGGING
    uint16_t CaseFailures() const { return mClient.mCaseFailuresSinceEstablished; }
    uint16_t BusyResponses() const { return mClient.mBusyResponsesSinceEstablished; }
    System::Clock::Milliseconds16 LastBusyDelay() const { return mClient.mLastBusyDelaySinceEstablished; }
    bool HasBeenEstablished() const { return mClient.mSubscriptionEstablishedTime != System::Clock::kZero; }
#endif // CHIP_PROGRESS_LOGGING

private:
    app::ReadClient & mClient;
};

} // namespace Testing
} // namespace chip

using namespace chip;

namespace {

class NoopReadClientCallback : public app::ReadClient::Callback
{
public:
    void OnDone(app::ReadClient * apReadClient) override {}
};

class TestReadClientResubscribeCounters : public chip::Testing::AppContext
{
protected:
    NoopReadClientCallback mCallback;
};

#if CHIP_PROGRESS_LOGGING
constexpr NodeId kTestNodeId       = 0x123456789abcdefULL;
constexpr FabricIndex kFabricIndex = 1;

OperationalSessionSetup::ConnectionFailureInfo Failure(CHIP_ERROR error, uint8_t busyResponseCount,
                                                       System::Clock::Milliseconds16 lastBusyDelay)
{
    OperationalSessionSetup::ConnectionFailureInfo failureInfo(ScopedNodeId(kTestNodeId, kFabricIndex), error,
                                                               SessionEstablishmentStage::kSentSigma1);
    failureInfo.busyResponseCount = busyResponseCount;
    failureInfo.lastBusyDelay     = lastBusyDelay;
    return failureInfo;
}

TEST_F(TestReadClientResubscribeCounters, CaseFailuresAndBusyResponsesAddUp)
{
    app::ReadClient client(app::InteractionModelEngine::GetInstance(), &GetExchangeManager(), mCallback,
                           app::ReadClient::InteractionType::Read);
    chip::Testing::ReadClientTestAccess access(client);

    access.NoteCaseFailure(Failure(CHIP_ERROR_BUSY, 2, System::Clock::Milliseconds16(1000)));
    access.NoteCaseFailure(Failure(CHIP_ERROR_TIMEOUT, 1, System::Clock::Milliseconds16(65535)));
    access.NoteCaseFailure(Failure(CHIP_ERROR_TIMEOUT, 0, System::Clock::kZero));

    EXPECT_EQ(access.CaseFailures(), 3u);
    EXPECT_EQ(access.BusyResponses(), 3u);
    EXPECT_EQ(access.LastBusyDelay().count(), 65535u);
    EXPECT_FALSE(access.HasBeenEstablished());
}

TEST_F(TestReadClientResubscribeCounters, EstablishedSubscriptionStartsANewEpisode)
{
    app::ReadClient client(app::InteractionModelEngine::GetInstance(), &GetExchangeManager(), mCallback,
                           app::ReadClient::InteractionType::Read);
    chip::Testing::ReadClientTestAccess access(client);
    access.NoteCaseFailure(Failure(CHIP_ERROR_BUSY, 4, System::Clock::Milliseconds16(500)));

    access.NoteSubscriptionEstablished();

    EXPECT_TRUE(access.HasBeenEstablished());
    EXPECT_EQ(access.CaseFailures(), 0u);
    EXPECT_EQ(access.BusyResponses(), 0u);
    EXPECT_EQ(access.LastBusyDelay().count(), 0u);

    access.NoteCaseFailure(Failure(CHIP_ERROR_TIMEOUT, 0, System::Clock::kZero));
    EXPECT_EQ(access.CaseFailures(), 1u);
    EXPECT_EQ(access.BusyResponses(), 0u);
}

TEST_F(TestReadClientResubscribeCounters, BusyResponsesSaturate)
{
    app::ReadClient client(app::InteractionModelEngine::GetInstance(), &GetExchangeManager(), mCallback,
                           app::ReadClient::InteractionType::Read);
    chip::Testing::ReadClientTestAccess access(client);

    for (int i = 0; i < 300; ++i)
    {
        access.NoteCaseFailure(Failure(CHIP_ERROR_BUSY, UINT8_MAX, System::Clock::Milliseconds16(10)));
    }

    EXPECT_EQ(access.CaseFailures(), 300u);
    EXPECT_EQ(access.BusyResponses(), UINT16_MAX);
}
#endif // CHIP_PROGRESS_LOGGING

} // namespace
