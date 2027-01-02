/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *    http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#include <pw_unit_test/framework.h>

#include <algorithm>
#include <optional>

#include <app/clusters/ota-requestor/BDXDownloadTimeout.h>
#include <app/clusters/ota-requestor/BDXDownloader.h>
#include <app/clusters/ota-requestor/DefaultOTARequestor.h>
#include <app/clusters/ota-requestor/OTARequestorDriver.h>
#include <lib/support/Defer.h>
#include <lib/support/Span.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <messaging/ExchangeDelegate.h>
#include <messaging/ReliableMessageProtocolConfig.h>
#include <messaging/SessionParameters.h>
#include <messaging/tests/MessagingContext.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/OTAImageProcessor.h>
#include <protocols/bdx/BdxMessages.h>
#include <protocols/bdx/BdxTransferSession.h>
#include <system/SystemClock.h>
#include <transport/SecureSession.h>

using namespace chip::System::Clock::Literals;

namespace chip {
namespace {

using app::Clusters::OtaSoftwareUpdateRequestor::OTAChangeReasonEnum;
using bdx::TransferSession;

// Transfer timeout of the provider's own BDX session, which must not end a transfer before the requestor's timeouts.
constexpr System::Clock::Seconds32 kProviderTransferTimeout = System::Clock::Seconds32(10 * 60);

// Every block the provider serves is exactly this size; a shorter one would be read as the last block.
constexpr uint16_t kBlockSize = 64;

System::Clock::Internal::MockClock gMockClock;
System::Clock::ClockBase * gRealClock = nullptr;

System::Clock::Timestamp Now()
{
    return System::SystemClock().GetMonotonicTimestamp();
}

class TestOTARequestorDriver : public OTARequestorDriver
{
public:
    bool CanConsent() override { return false; }
    void SetMaxDownloadBlockSize(uint16_t) override {}
    void HandleIdleStateExit() override {}
    void HandleIdleStateEnter(IdleStateReason) override {}
    void UpdateAvailable(const UpdateDescription &, System::Clock::Seconds32) override {}
    CHIP_ERROR UpdateNotFound(UpdateNotFoundReason, System::Clock::Seconds32) override { return CHIP_NO_ERROR; }
    void UpdateDownloaded() override {}
    void UpdateConfirmed(System::Clock::Seconds32) override {}
    void UpdateSuspended(System::Clock::Seconds32) override {}
    void UpdateDiscontinued() override {}
    void UpdateCancelled() override {}
    void OTACommissioningCallback() override {}
    void ProcessAnnounceOTAProviders(const ProviderLocationType &,
                                     app::Clusters::OtaSoftwareUpdateRequestor::AnnouncementReasonEnum) override
    {}
    void SendQueryImage() override {}
    bool GetNextProviderLocation(ProviderLocationType &, bool & listExhausted) override
    {
        listExhausted = true;
        return false;
    }
};

class TestImageProcessor : public OTAImageProcessorInterface
{
public:
    CHIP_ERROR PrepareDownload() override { return CHIP_NO_ERROR; }
    CHIP_ERROR Finalize() override { return CHIP_NO_ERROR; }
    CHIP_ERROR Apply() override { return CHIP_NO_ERROR; }
    CHIP_ERROR Abort() override
    {
        mAborted = true;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR ProcessBlock(ByteSpan &) override
    {
        mFetchPending = true;
        return CHIP_NO_ERROR;
    }
    bool IsFirstImageRun() override { return false; }
    CHIP_ERROR ConfirmCurrentImage() override { return CHIP_NO_ERROR; }

    // Set by ProcessBlock; the test fetches the next block on the next tick, as a real processor would asynchronously.
    bool mFetchPending = false;
    bool mAborted      = false;
};

class DownloadStateRecorder : public BDXDownloader::StateDelegate
{
public:
    void OnDownloadStateChanged(OTADownloader::State state, OTAChangeReasonEnum reason) override
    {
        if (state == OTADownloader::State::kIdle && reason == OTAChangeReasonEnum::kTimeOut)
        {
            mTimeOutCount++;
        }
        if (state == OTADownloader::State::kComplete)
        {
            mCompleted = true;
        }
    }
    void OnUpdateProgressChanged(app::DataModel::Nullable<uint8_t>) override {}

    unsigned mTimeOutCount = 0;
    bool mCompleted        = false;
};

// OTA provider configured per test. Messages it doesn't answer are still MRP-acked, so it looks reachable but silent.
class TestProvider : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    bool mAcceptTransfer = true;
    // How many BlockQuery messages to answer before going silent.
    uint32_t mBlocksToServe = 1;
    bool mEofOnLastBlock    = false;
    // How long to hold each ReceiveInit and BlockQuery before answering it.
    System::Clock::Milliseconds64 mResponseDelay = System::Clock::kZero;

    CHIP_ERROR Init()
    {
        BitFlags<bdx::TransferControlFlags> controlFlags(bdx::TransferControlFlags::kReceiverDrive);
        return mTransfer.WaitForTransfer(bdx::TransferRole::kSender, controlFlags, kBlockSize, kProviderTransferTimeout);
    }

    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader &, Messaging::ExchangeDelegate *& newDelegate) override
    {
        newDelegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        mExchange            = ec;
        const bool isRequest = payloadHeader.HasMessageType(bdx::MessageType::ReceiveInit) ||
            payloadHeader.HasMessageType(bdx::MessageType::BlockQuery);
        if (isRequest)
        {
            mLastRequestAt = Now();
        }
        ReturnErrorOnFailure(mTransfer.HandleMessageReceived(payloadHeader, std::move(payload), Now()));

        if (isRequest && mResponseDelay > System::Clock::kZero)
        {
            // Keeps the exchange open until ServiceDeferredResponse() answers.
            ec->WillSendMessage();
            mRespondAt = Now() + mResponseDelay;
            return CHIP_NO_ERROR;
        }

        PollTransfer();
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(Messaging::ExchangeContext *) override {}
    void OnExchangeClosing(Messaging::ExchangeContext *) override { mExchange = nullptr; }

    void ServiceDeferredResponse()
    {
        if (mRespondAt.has_value() && Now() >= mRespondAt.value())
        {
            mRespondAt.reset();
            PollTransfer();
        }
    }

    bool IsStalled() const { return mStalledAt.has_value(); }
    // Only meaningful once IsStalled() is true.
    System::Clock::Timestamp StalledAt() const { return mStalledAt.value_or(System::Clock::kZero); }
    System::Clock::Timestamp LastRequestAt() const { return mLastRequestAt; }

    // Closes an exchange this provider still has open, for example for a request it never answered, so the exchange doesn't
    // outlive the provider, its delegate.
    void CloseExchange()
    {
        VerifyOrReturn(mExchange != nullptr);
        mRespondAt.reset();
        Messaging::ExchangeContext * exchange = mExchange;
        mExchange                             = nullptr;
        exchange->Close();
    }

private:
    void MarkStalled()
    {
        if (!mStalledAt.has_value())
        {
            mStalledAt = Now();
        }
    }

    void PollTransfer()
    {
        TransferSession::OutputEvent event;
        do
        {
            mTransfer.PollOutput(event, Now());
            switch (event.EventType)
            {
            case TransferSession::OutputEventType::kInitReceived: {
                if (!mAcceptTransfer)
                {
                    MarkStalled();
                    break;
                }
                TransferSession::TransferAcceptData acceptData;
                acceptData.ControlMode  = bdx::TransferControlFlags::kReceiverDrive;
                acceptData.MaxBlockSize = mTransfer.GetTransferBlockSize();
                acceptData.Length       = mTransfer.GetTransferLength();
                EXPECT_SUCCESS(mTransfer.AcceptTransfer(acceptData));
                break;
            }
            case TransferSession::OutputEventType::kQueryReceived: {
                if (mBlocksServed >= mBlocksToServe)
                {
                    MarkStalled();
                    break;
                }
                mBlocksServed++;
                TransferSession::BlockData blockData;
                blockData.Data   = mBlock;
                blockData.Length = sizeof(mBlock);
                blockData.IsEof  = mEofOnLastBlock && (mBlocksServed == mBlocksToServe);
                EXPECT_SUCCESS(mTransfer.PrepareBlock(blockData));
                break;
            }
            case TransferSession::OutputEventType::kMsgToSend: {
                ASSERT_NE(mExchange, nullptr);
                Messaging::SendFlags sendFlags;
                sendFlags.Set(Messaging::SendMessageFlags::kExpectResponse);
                EXPECT_SUCCESS(mExchange->SendMessage(event.msgTypeData.ProtocolId, event.msgTypeData.MessageType,
                                                      std::move(event.MsgData), sendFlags));
                break;
            }
            case TransferSession::OutputEventType::kStatusReceived:
            case TransferSession::OutputEventType::kInternalError:
                // The transfer is over, and TransferSession would report kInternalError on every later poll. A request
                // this provider was holding kept its exchange open, so drop that response and close the exchange too:
                // left open, it outlives this provider, its delegate.
                mTransfer.Reset();
                if (mRespondAt.has_value() && mExchange != nullptr)
                {
                    mRespondAt.reset();
                    Messaging::ExchangeContext * exchange = mExchange;
                    mExchange                             = nullptr;
                    exchange->Close();
                }
                return;
            default:
                break;
            }
        } while (event.EventType != TransferSession::OutputEventType::kNone);
    }

    TransferSession mTransfer;
    Messaging::ExchangeContext * mExchange = nullptr;
    uint8_t mBlock[kBlockSize]             = {};
    uint32_t mBlocksServed                 = 0;
    std::optional<System::Clock::Timestamp> mRespondAt;
    System::Clock::Timestamp mLastRequestAt = System::Clock::kZero;
    std::optional<System::Clock::Timestamp> mStalledAt;
};

struct DownloadHarness
{
    DefaultOTARequestor requestor;
    BDXDownloader downloader;
    TestOTARequestorDriver driver;
    TestImageProcessor processor;
    DownloadStateRecorder recorder;
    TestProvider provider;
    // The BDX exchange's response timeout, which is also the progress timeout.
    System::Clock::Timeout responseTimeout = System::Clock::kZero;
};

} // namespace

class TestDefaultOTARequestorDownload : public Testing::LoopbackMessagingContext
{
public:
    static void SetUpTestSuite()
    {
        LoopbackMessagingContext::SetUpTestSuite();
        VerifyOrReturn(!HasFailure());

        // Run the downloader's progress timer on this test's system layer, so both timeouts are tested together.
        DeviceLayer::SetSystemLayerForTesting(&GetSystemLayer());
        gRealClock = &System::SystemClock();
        System::Clock::Internal::SetSystemClockForTesting(&gMockClock);
    }

    static void TearDownTestSuite()
    {
        if (gRealClock != nullptr)
        {
            System::Clock::Internal::SetSystemClockForTesting(gRealClock);
            gRealClock = nullptr;
        }
        DeviceLayer::SetSystemLayerForTesting(nullptr);
        LoopbackMessagingContext::TearDownTestSuite();
    }

protected:
    CHIP_ERROR BeginDownload(DownloadHarness & h)
    {
        ReturnErrorOnFailure(h.provider.Init());
        ReturnErrorOnFailure(
            GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(bdx::MessageType::ReceiveInit, &h.provider));

        h.requestor.mOtaRequestorDriver = &h.driver;
        h.requestor.mBdxDownloader      = &h.downloader;
        h.requestor.mFileDesignator     = "test.ota"_span;
        // StartDownload refuses to start without the provider the download comes from.
        OTARequestorInterface::ProviderLocationType provider;
        provider.providerNodeID = GetBobFabric()->GetNodeId();
        provider.fabricIndex    = GetBobFabricIndex();
        provider.endpoint       = 0;
        h.requestor.mProviderLocation.SetValue(provider);
        h.downloader.SetImageProcessorDelegate(&h.processor);
        h.responseTimeout = DownloadTimeout();
        ReturnErrorOnFailure(h.requestor.StartDownload(GetExchangeManager(), GetSessionAliceToBob()));

        // StartDownload makes the requestor the state delegate, which writes to cluster attributes these tests do not set up.
        h.downloader.SetStateDelegate(&h.recorder);
        ReturnErrorOnFailure(h.downloader.OnPreparedForDownload(CHIP_NO_ERROR));
        DrainAndServiceIO();
        return CHIP_NO_ERROR;
    }

    void FinishDownload(DownloadHarness & h)
    {
        // Only does anything if an assertion failed before the transfer ended.
        if (h.downloader.GetState() == OTADownloader::State::kInProgress)
        {
            h.downloader.EndDownload();
        }
        h.requestor.mBdxMessenger.Reset();
        h.provider.CloseExchange();
        GetLoopback().mNumMessagesToDrop   = 0;
        GetLoopback().mDroppedMessageCount = 0;
        DrainAndServiceIO();
        EXPECT_SUCCESS(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(bdx::MessageType::ReceiveInit));
    }

    // The timeout the requestor derives for its BDX session.
    System::Clock::Timeout DownloadTimeout() { return DefaultOTARequestor::ComputeDownloadTimeout(GetSessionAliceToBob()); }

    static void AdvanceClock(System::Clock::Milliseconds64 duration, DownloadHarness & h, System::Clock::Milliseconds64 step = 1_s)
    {
        while (duration > System::Clock::kZero)
        {
            System::Clock::Milliseconds64 thisStep = std::min(duration, step);
            gMockClock.AdvanceMonotonic(thisStep);
            duration -= thisStep;

            GetIOContext().DriveIO();
            DrainAndServiceIO();

            h.provider.ServiceDeferredResponse();
            DrainAndServiceIO();

            if (h.processor.mFetchPending)
            {
                h.processor.mFetchPending = false;
                // The last block completes the transfer instead of asking for another.
                if (h.downloader.GetState() == OTADownloader::State::kInProgress)
                {
                    EXPECT_SUCCESS(h.downloader.FetchNextData());
                    DrainAndServiceIO();
                }
            }
        }
    }

    static void AdvanceClockTo(System::Clock::Timestamp target, DownloadHarness & h)
    {
        if (target > Now())
        {
            AdvanceClock(target - Now(), h);
        }
    }

    static void WaitForProviderToStall(DownloadHarness & h)
    {
        for (int i = 0; i < 50 && !h.provider.IsStalled(); i++)
        {
            AdvanceClock(100_ms, h);
        }
    }
};

TEST_F(TestDefaultOTARequestorDownload, DownloadTimeoutCoversIdleRetransmissionsOfAPeerThatBecomesIdle)
{
    Transport::SecureSession * session = GetSessionAliceToBob()->AsSecureSession();
    ASSERT_NE(session, nullptr);

    // A sleepy peer: much longer idle than active retransmission interval, and a short active threshold. Its idle
    // retransmission budget exceeds the minimum download timeout, so the minimum alone would not cover it.
    constexpr System::Clock::Seconds32 kIdleInterval = System::Clock::Seconds32(30);
    const SessionParameters originalParams           = session->GetRemoteSessionParameters();
    SessionParameters sleepyParams                   = originalParams;
    sleepyParams.SetMRPConfig(ReliableMessageProtocolConfig(kIdleInterval, /* activeInterval = */ 100_ms32,
                                                            /* activeThreshold = */ 500_ms16));
    session->SetRemoteSessionParameters(sleepyParams);

    // The timeout must cover all retransmissions of the idle peer, plus the provider processing time.
    const System::Clock::Timeout idleBudget = GetRetransmissionTimeout(100_ms32, kIdleInterval, System::Clock::kZero,
                                                                       System::Clock::kZero, /* isFirstMessageOnExchange = */ true);
    ASSERT_GT(idleBudget, kBdxMinDownloadTimeout);
    const System::Clock::Timeout minimumTimeout = ComputeBdxDownloadTimeout(idleBudget + kBdxExpectedProviderProcessingTime);

    // While the peer is active, because it has just sent a message...
    EXPECT_GE(DownloadTimeout(), minimumTimeout);

    // ...and after it became idle during a long image preparation.
    gMockClock.AdvanceMonotonic(30_s);
    EXPECT_GE(DownloadTimeout(), minimumTimeout);

    session->SetRemoteSessionParameters(originalParams);
}

TEST_F(TestDefaultOTARequestorDownload, DownloadTimeoutCoversIdleRetransmissionsToARequestorThatBecomesIdle)
{
    // A sleepy requestor: the provider retransmits a lost block with the requestor's idle interval. Its idle retransmission
    // budget exceeds the minimum download timeout, so the minimum alone would not cover it.
    constexpr System::Clock::Seconds32 kIdleInterval = System::Clock::Seconds32(30);
    OverrideLocalMRPConfig(kIdleInterval, /* activeRetransTimeout = */ 100_ms32, /* activeThresholdTime = */ 500_ms32);
    auto restoreLocalMRPConfig = MakeDefer([] { ClearLocalMRPConfigOverride(); });

    const System::Clock::Timeout idleBudget = GetRetransmissionTimeout(100_ms32, kIdleInterval, System::Clock::kZero,
                                                                       System::Clock::kZero, /* isFirstMessageOnExchange = */ true);
    ASSERT_GT(idleBudget, kBdxMinDownloadTimeout);
    const System::Clock::Timeout minimumTimeout = ComputeBdxDownloadTimeout(idleBudget + kBdxExpectedProviderProcessingTime);

    // While the requestor is active, because it has just sent a message...
    EXPECT_GE(DownloadTimeout(), minimumTimeout);

    // ...and after it became idle during a long image preparation.
    gMockClock.AdvanceMonotonic(30_s);
    EXPECT_GE(DownloadTimeout(), minimumTimeout);
}

TEST_F(TestDefaultOTARequestorDownload, DownloadTimeoutIsNotShorterThanRetransmissionBudgetOfALongIdlePeer)
{
    Transport::SecureSession * session = GetSessionAliceToBob()->AsSecureSession();
    ASSERT_NE(session, nullptr);

    // A peer with a very long idle interval: its retransmission budget exceeds the minimum download timeout.
    const SessionParameters originalParams = session->GetRemoteSessionParameters();
    SessionParameters sleepyParams         = originalParams;
    sleepyParams.SetMRPConfig(ReliableMessageProtocolConfig(/* idleInterval = */ System::Clock::Seconds32(60),
                                                            /* activeInterval = */ 100_ms32, /* activeThreshold = */ 500_ms16));
    session->SetRemoteSessionParameters(sleepyParams);

    const System::Clock::Timeout idleBudget = GetRetransmissionTimeout(100_ms32, System::Clock::Seconds32(60), System::Clock::kZero,
                                                                       System::Clock::kZero, /* isFirstMessageOnExchange = */ true);
    ASSERT_GT(idleBudget, kBdxMinDownloadTimeout);

    EXPECT_GE(DownloadTimeout(), idleBudget + kBdxExpectedProviderProcessingTime);

    session->SetRemoteSessionParameters(originalParams);
}

TEST_F(TestDefaultOTARequestorDownload, DownloadTimeoutSaturatesForAPeerIdleIntervalThatOverflowsTheRoundTrip)
{
    Transport::SecureSession * session = GetSessionAliceToBob()->AsSecureSession();
    ASSERT_NE(session, nullptr);

    // The peer's idle retransmission budget alone fits in a Timeout, but not together with the provider processing time.
    constexpr System::Clock::Milliseconds32 kIdleInterval = System::Clock::Milliseconds32(304640192);
    const SessionParameters originalParams                = session->GetRemoteSessionParameters();
    SessionParameters sleepyParams                        = originalParams;
    sleepyParams.SetMRPConfig(ReliableMessageProtocolConfig(kIdleInterval, /* activeInterval = */ 100_ms32,
                                                            /* activeThreshold = */ 500_ms16));
    session->SetRemoteSessionParameters(sleepyParams);
    auto restoreParams = MakeDefer([&] { session->SetRemoteSessionParameters(originalParams); });

    const System::Clock::Timeout idleBudget = GetRetransmissionTimeout(100_ms32, kIdleInterval, System::Clock::kZero,
                                                                       System::Clock::kZero, /* isFirstMessageOnExchange = */ true);
    ASSERT_GT(System::Clock::Milliseconds64(idleBudget) + kBdxExpectedProviderProcessingTime,
              System::Clock::Milliseconds64(System::Clock::Timeout::max()));

    EXPECT_EQ(DownloadTimeout(), System::Clock::Timeout::max());
}

TEST_F(TestDefaultOTARequestorDownload, DownloadTimeoutIgnoresIdleIntervalOfAPeerWithoutMRP)
{
    Transport::SecureSession * session = GetSessionAliceToBob()->AsSecureSession();
    ASSERT_NE(session, nullptr);

    // A long advertised idle interval, which MRP would wait for, but which doesn't apply over TCP.
    const SessionParameters originalParams    = session->GetRemoteSessionParameters();
    const Transport::PeerAddress originalPeer = session->GetPeerAddress();
    SessionParameters sleepyParams            = originalParams;
    sleepyParams.SetMRPConfig(ReliableMessageProtocolConfig(/* idleInterval = */ System::Clock::Seconds32(60),
                                                            /* activeInterval = */ 100_ms32, /* activeThreshold = */ 500_ms16));
    session->SetRemoteSessionParameters(sleepyParams);
    session->SetPeerAddress(Transport::PeerAddress::TCP(originalPeer.GetIPAddress(), originalPeer.GetPort()));
    ASSERT_FALSE(session->AllowsMRP());

    const System::Clock::Timeout roundTrip =
        session->ComputeRoundTripTimeout(kBdxExpectedProviderProcessingTime, /* isFirstMessageOnExchange = */ true);
    EXPECT_EQ(DownloadTimeout(), ComputeBdxDownloadTimeout(roundTrip));

    session->SetPeerAddress(originalPeer);
    session->SetRemoteSessionParameters(originalParams);
}

TEST_F(TestDefaultOTARequestorDownload, ProviderThatStopsRespondingTimesOutAfterDownloadTimeout)
{
    DownloadHarness h;
    auto cleanup = MakeDefer([&]() { FinishDownload(h); });

    ASSERT_SUCCESS(BeginDownload(h));
    WaitForProviderToStall(h);
    ASSERT_TRUE(h.provider.IsStalled());
    ASSERT_EQ(h.downloader.GetState(), OTADownloader::State::kInProgress);

    // The requestor sent the unanswered BlockQuery at StalledAt(). It must keep waiting for the full download timeout...
    AdvanceClockTo(h.provider.StalledAt() + h.responseTimeout - 1_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 0u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kInProgress);

    // ...and give up once it has. Without the exchange's response timeout, the progress timer would add up to another full period.
    AdvanceClock(2_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 1u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kIdle);
    EXPECT_TRUE(h.processor.mAborted);
}

TEST_F(TestDefaultOTARequestorDownload, ProviderThatNeverAcceptsTimesOutOnceAfterDownloadTimeout)
{
    DownloadHarness h;
    auto cleanup = MakeDefer([&]() { FinishDownload(h); });

    h.provider.mAcceptTransfer = false;
    ASSERT_SUCCESS(BeginDownload(h));
    WaitForProviderToStall(h);
    ASSERT_TRUE(h.provider.IsStalled());

    AdvanceClockTo(h.provider.StalledAt() + h.responseTimeout - 1_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 0u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kInProgress);

    // Nothing was received, so both timers expire together; only one of them may end the download.
    AdvanceClock(2_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 1u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kIdle);

    AdvanceClock(2 * h.responseTimeout, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 1u);
}

TEST_F(TestDefaultOTARequestorDownload, LostMessagesDoNotEndTransferBeforeDownloadTimeout)
{
    DownloadHarness h;
    auto cleanup = MakeDefer([&]() { FinishDownload(h); });

    GetLoopback().mNumMessagesToDrop = GetLoopback().kUnlimitedMessageCount;
    ASSERT_SUCCESS(BeginDownload(h));
    System::Clock::Timestamp receiveInitSentAt = Now();

    // MRP gives up on ReceiveInit within seconds, but the requestor must still wait the full download timeout.
    AdvanceClockTo(receiveInitSentAt + h.responseTimeout - 1_s, h);
    EXPECT_GT(GetLoopback().mDroppedMessageCount, static_cast<uint32_t>(CHIP_CONFIG_RMP_DEFAULT_MAX_RETRANS));
    EXPECT_EQ(h.recorder.mTimeOutCount, 0u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kInProgress);

    AdvanceClock(2_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 1u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kIdle);
}

TEST_F(TestDefaultOTARequestorDownload, SlowProviderGetsFullDownloadTimeoutForEachResponse)
{
    DownloadHarness h;
    auto cleanup = MakeDefer([&]() { FinishDownload(h); });

    // Each response takes 3 s less than the download timeout, so the timeout must apply per response, not per transfer.
    const System::Clock::Milliseconds64 responseDelay = System::Clock::Milliseconds64(DownloadTimeout()) - 3_s;
    h.provider.mResponseDelay                         = responseDelay;
    h.provider.mBlocksToServe                         = 3;
    h.provider.mEofOnLastBlock                        = true;
    ASSERT_SUCCESS(BeginDownload(h));

    // ReceiveInit and three BlockQuery messages, each answered after mResponseDelay.
    AdvanceClock(4 * responseDelay + 6_s, h);
    EXPECT_TRUE(h.recorder.mCompleted);
    EXPECT_EQ(h.recorder.mTimeOutCount, 0u);
    EXPECT_FALSE(h.processor.mAborted);
}

TEST_F(TestDefaultOTARequestorDownload, ExchangeIsReleasedWhenFirstBlockQueryIsNeverAnswered)
{
    DownloadHarness h;
    auto cleanup = MakeDefer([&]() { FinishDownload(h); });

    const size_t exchangesBefore = GetExchangeManager().GetNumActiveExchanges();

    // The provider accepts the transfer but never answers the BlockQuery that the requestor sends in reply to ReceiveAccept.
    h.provider.mBlocksToServe = 0;
    ASSERT_SUCCESS(BeginDownload(h));
    WaitForProviderToStall(h);
    ASSERT_TRUE(h.provider.IsStalled());

    AdvanceClockTo(h.provider.StalledAt() + h.responseTimeout + 1_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 1u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kIdle);

    // A timed-out transfer must not leave its exchange behind; repeated failures would otherwise exhaust the exchange pool.
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), exchangesBefore);
}

TEST_F(TestDefaultOTARequestorDownload, BlockQuerySentJustBeforeProgressCheckGetsFullResponseTimeout)
{
    DownloadHarness h;
    auto cleanup = MakeDefer([&]() { FinishDownload(h); });

    // The provider answers ReceiveInit just before the progress timer's first check, so the requestor's first BlockQuery
    // goes out then, and the provider never answers it. The progress timer must not end the download before that
    // BlockQuery's response timeout does.
    h.provider.mResponseDelay = System::Clock::Milliseconds64(DownloadTimeout()) - 1_s;
    h.provider.mBlocksToServe = 0;
    ASSERT_SUCCESS(BeginDownload(h));
    AdvanceClock(h.responseTimeout, h);
    ASSERT_EQ(h.downloader.GetState(), OTADownloader::State::kInProgress);
    const System::Clock::Timestamp blockQuerySentAt = h.provider.LastRequestAt();
    ASSERT_GT(blockQuerySentAt, System::Clock::kZero);

    AdvanceClockTo(blockQuerySentAt + h.responseTimeout - 1_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 0u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kInProgress);

    AdvanceClock(2_s, h);
    EXPECT_EQ(h.recorder.mTimeOutCount, 1u);
    EXPECT_EQ(h.downloader.GetState(), OTADownloader::State::kIdle);
}

} // namespace chip
