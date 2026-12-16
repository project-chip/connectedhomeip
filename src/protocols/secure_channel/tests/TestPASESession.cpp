/*
 *
 *    Copyright (c) 2020-2026 Project CHIP Authors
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
 *      This file implements unit tests for the PASESession implementation.
 */

#include <errno.h>

#include <pw_unit_test/framework.h>

#include <app/icd/server/ICDServerConfig.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/UnitTestUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/secure_channel/PASESession.h>
#include <protocols/secure_channel/SessionEstablishmentExchangeDispatch.h>
#include <protocols/secure_channel/StatusReport.h>
#include <stdarg.h>
#include <system/RAIIMockClock.h>

#if CHIP_CONFIG_ENABLE_ICD_SERVER
#include <app/icd/server/ICDConfigurationData.h> // nogncheck
#endif

// This test suite pushes multiple PASESession objects onto the stack for the
// purposes of testing device-to-device communication.  However, in the real
// world, these won't live in a single device's memory.  Hence, disable stack
// warning.
#pragma GCC diagnostic ignored "-Wstack-usage="

using namespace chip;
using namespace chip::Inet;
using namespace chip::Transport;
using namespace chip::Messaging;
using namespace chip::Protocols;
using namespace chip::Crypto;

namespace {

#if CHIP_CONFIG_SLOW_CRYPTO
constexpr uint32_t sTestPaseMessageCount = 8;
#else  // CHIP_CONFIG_SLOW_CRYPTO
constexpr uint32_t sTestPaseMessageCount = 5;
#endif // CHIP_CONFIG_SLOW_CRYPTO

// Test Set #01 of Spake2p Parameters (PIN Code, Iteration Count, Salt, and matching Verifier):
constexpr uint32_t sTestSpake2p01_PinCode        = 20202021;
constexpr uint32_t sTestSpake2p01_IterationCount = 1000;
constexpr uint8_t sTestSpake2p01_Salt[]          = { 0x53, 0x50, 0x41, 0x4B, 0x45, 0x32, 0x50, 0x20,
                                                     0x4B, 0x65, 0x79, 0x20, 0x53, 0x61, 0x6C, 0x74 };
constexpr Spake2pVerifier sTestSpake2p01_PASEVerifier = { .mW0 = {
    0xB9, 0x61, 0x70, 0xAA, 0xE8, 0x03, 0x34, 0x68, 0x84, 0x72, 0x4F, 0xE9, 0xA3, 0xB2, 0x87, 0xC3,
    0x03, 0x30, 0xC2, 0xA6, 0x60, 0x37, 0x5D, 0x17, 0xBB, 0x20, 0x5A, 0x8C, 0xF1, 0xAE, 0xCB, 0x35,
},
    .mL  = {
    0x04, 0x57, 0xF8, 0xAB, 0x79, 0xEE, 0x25, 0x3A, 0xB6, 0xA8, 0xE4, 0x6B, 0xB0, 0x9E, 0x54, 0x3A,
    0xE4, 0x22, 0x73, 0x6D, 0xE5, 0x01, 0xE3, 0xDB, 0x37, 0xD4, 0x41, 0xFE, 0x34, 0x49, 0x20, 0xD0,
    0x95, 0x48, 0xE4, 0xC1, 0x82, 0x40, 0x63, 0x0C, 0x4F, 0xF4, 0x91, 0x3C, 0x53, 0x51, 0x38, 0x39,
    0xB7, 0xC0, 0x7F, 0xCC, 0x06, 0x27, 0xA1, 0xB8, 0x57, 0x3A, 0x14, 0x9F, 0xCD, 0x1F, 0xA4, 0x66,
    0xCF
} };
constexpr Spake2pVerifierSerialized sTestSpake2p01_SerializedVerifier = {
    0xB9, 0x61, 0x70, 0xAA, 0xE8, 0x03, 0x34, 0x68, 0x84, 0x72, 0x4F, 0xE9, 0xA3, 0xB2, 0x87, 0xC3, 0x03, 0x30, 0xC2, 0xA6,
    0x60, 0x37, 0x5D, 0x17, 0xBB, 0x20, 0x5A, 0x8C, 0xF1, 0xAE, 0xCB, 0x35, 0x04, 0x57, 0xF8, 0xAB, 0x79, 0xEE, 0x25, 0x3A,
    0xB6, 0xA8, 0xE4, 0x6B, 0xB0, 0x9E, 0x54, 0x3A, 0xE4, 0x22, 0x73, 0x6D, 0xE5, 0x01, 0xE3, 0xDB, 0x37, 0xD4, 0x41, 0xFE,
    0x34, 0x49, 0x20, 0xD0, 0x95, 0x48, 0xE4, 0xC1, 0x82, 0x40, 0x63, 0x0C, 0x4F, 0xF4, 0x91, 0x3C, 0x53, 0x51, 0x38, 0x39,
    0xB7, 0xC0, 0x7F, 0xCC, 0x06, 0x27, 0xA1, 0xB8, 0x57, 0x3A, 0x14, 0x9F, 0xCD, 0x1F, 0xA4, 0x66, 0xCF
};

class TestSecurePairingDelegate;
class TestPASESession : public Testing::LoopbackMessagingContext
{
public:
    void SetUp() override
    {
        ConfigInitializeNodes(false);
        Testing::LoopbackMessagingContext::SetUp();
    }

    void SecurePairingHandshakeTestCommon(SessionManager & sessionManager, PASESession & pairingCommissioner,
                                          Optional<ReliableMessageProtocolConfig> mrpCommissionerConfig,
                                          Optional<ReliableMessageProtocolConfig> mrpAccessoryConfig,
                                          TestSecurePairingDelegate & delegateCommissioner);

    void OrphanResponderMessageAbortsAccessoryTestCommon(Protocols::SecureChannel::MsgType typeToDrop, bool retainInitiatorSession);
};

class PASETestLoopbackTransportDelegate : public Testing::LoopbackTransportDelegate
{
public:
    void OnMessageDropped() override { mMessageDropped = true; }
    bool mMessageDropped = false;
};

constexpr CHIP_ERROR kFatalSendErrorNotRemappedToSuccessByMapSendError = CHIP_ERROR_BAD_REQUEST;

class FailTheFirstStatusReportSend : public Testing::LoopbackTransportDelegate
{
public:
    FailTheFirstStatusReportSend(Testing::LoopbackTransport & loopback) : mLoopback(loopback) {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        VerifyOrReturn(!mArmed);

        System::PacketBufferHandle copy = message.CloneData();
        VerifyOrReturn(!copy.IsNull());

        PacketHeader packetHeader;
        VerifyOrReturn(packetHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);

        PayloadHeader payloadHeader;
        VerifyOrReturn(payloadHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);
        VerifyOrReturn(payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport));

        mArmed                                   = true;
        mLoopback.mNumMessagesToAllowBeforeError = 0;
        mLoopback.mMessageSendError              = kFatalSendErrorNotRemappedToSuccessByMapSendError;
    }

    bool IsArmed() const { return mArmed; }

private:
    Testing::LoopbackTransport & mLoopback;
    bool mArmed = false;
};

class TestSecurePairingDelegate : public SessionEstablishmentDelegate
{
public:
    void OnSessionEstablishmentError(CHIP_ERROR error) override
    {
        mLastPairingError = error;
        mNumPairingErrors++;
    }

    void OnSessionEstablished(const SessionHandle & session) override { mNumPairingComplete++; }

    CHIP_ERROR mLastPairingError = CHIP_NO_ERROR;
    uint32_t mNumPairingErrors   = 0;
    uint32_t mNumPairingComplete = 0;
};

class MockAppDelegate : public ExchangeDelegate
{
public:
    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && buffer) override
    {
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override {}
};

class TemporarySessionManager
{
public:
    TemporarySessionManager(TestPASESession & ctx) : mCtx(ctx)
    {
        EXPECT_EQ(CHIP_NO_ERROR,
                  mSessionManager.Init(&ctx.GetSystemLayer(), &ctx.GetTransportMgr(), &ctx.GetMessageCounterManager(), &mStorage,
                                       &ctx.GetFabricTable(), ctx.GetSessionKeystore()));
        // The setup here is really weird: we are using one session manager for
        // the actual messages we send (the PASE handshake, so the
        // unauthenticated sessions) and a different one for allocating the PASE
        // sessions.  Since our Init() set us up as the thing to handle messages
        // on the transport manager, undo that.
        mCtx.GetTransportMgr().SetSessionManager(&mCtx.GetSecureSessionManager());
    }

    ~TemporarySessionManager()
    {
        mSessionManager.Shutdown();
        // Reset the session manager on the transport again, just in case
        // shutdown messed with it.
        mCtx.GetTransportMgr().SetSessionManager(&mCtx.GetSecureSessionManager());
    }

    operator SessionManager &() { return mSessionManager; }

private:
    TestPASESession & mCtx;
    TestPersistentStorageDelegate mStorage;
    SessionManager mSessionManager;
};

using namespace System::Clock::Literals;

TEST_F(TestPASESession, SecurePairingWaitTest)
{
    TemporarySessionManager sessionManager(*this);

    // Test all combinations of invalid parameters
    TestSecurePairingDelegate delegate;
    PASESession pairing;

    EXPECT_EQ(pairing.GetSecureSessionType(), SecureSession::Type::kPASE);

    auto & loopback = GetLoopback();
    loopback.Reset();

    EXPECT_EQ(pairing.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount, ByteSpan(),
                                     Optional<ReliableMessageProtocolConfig>::Missing(), &delegate),
              CHIP_ERROR_INVALID_ARGUMENT);
    DrainAndServiceIO();

    EXPECT_EQ(pairing.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                     ByteSpan(reinterpret_cast<const uint8_t *>("saltSalt"), 8),
                                     Optional<ReliableMessageProtocolConfig>::Missing(), nullptr),
              CHIP_ERROR_INVALID_ARGUMENT);
    DrainAndServiceIO();

    EXPECT_EQ(pairing.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                     ByteSpan(reinterpret_cast<const uint8_t *>("saltSalt"), 8),
                                     Optional<ReliableMessageProtocolConfig>::Missing(), &delegate),
              CHIP_ERROR_INVALID_ARGUMENT);
    DrainAndServiceIO();

    EXPECT_EQ(pairing.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                     ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(), &delegate),
              CHIP_NO_ERROR);
    DrainAndServiceIO();
}

TEST_F(TestPASESession, SecurePairingStartTest)
{
    TemporarySessionManager sessionManager(*this);

    // Test all combinations of invalid parameters
    TestSecurePairingDelegate delegate;
    PASESession pairing;

    auto & loopback = GetLoopback();
    loopback.Reset();

    ExchangeContext * context = NewUnauthenticatedExchangeToBob(&pairing);

    EXPECT_NE(
        pairing.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(), nullptr, nullptr),
        CHIP_NO_ERROR);

    loopback.Reset();
    EXPECT_EQ(pairing.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(), context,
                           &delegate),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    // There should have been two messages sent: PBKDFParamRequest and an ack.
    EXPECT_EQ(loopback.mSentMessageCount, 2u);

    ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    loopback.Reset();
    loopback.mSentMessageCount = 0;
    loopback.mMessageSendError = CHIP_ERROR_BAD_REQUEST;

    PASESession pairing1;
    ExchangeContext * context1 = NewUnauthenticatedExchangeToBob(&pairing1);
    EXPECT_EQ(pairing1.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(), context1,
                            &delegate),
              CHIP_ERROR_BAD_REQUEST);
    DrainAndServiceIO();

    loopback.mMessageSendError = CHIP_NO_ERROR;
}

void TestPASESession::SecurePairingHandshakeTestCommon(SessionManager & sessionManager, PASESession & pairingCommissioner,
                                                       Optional<ReliableMessageProtocolConfig> mrpCommissionerConfig,
                                                       Optional<ReliableMessageProtocolConfig> mrpAccessoryConfig,
                                                       TestSecurePairingDelegate & delegateCommissioner)
{

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    PASETestLoopbackTransportDelegate delegate;
    auto & loopback = GetLoopback();
    loopback.SetLoopbackTransportDelegate(&delegate);
    loopback.mSentMessageCount = 0;

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    if (loopback.mNumMessagesToDrop != 0)
    {
        ReliableMessageMgr * rm     = GetExchangeManager().GetReliableMessageMgr();
        ReliableMessageContext * rc = contextCommissioner->GetReliableMessageContext();
        ASSERT_NE(rm, nullptr);
        ASSERT_NE(rc, nullptr);

        // Adding an if-else to avoid affecting non-ICD tests
#if CHIP_CONFIG_ENABLE_ICD_SERVER == 1
        // Increase local MRP retry intervals to take into account the increase response delay from an ICD
        contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->SetRemoteSessionParameters(
            ReliableMessageProtocolConfig({
                1000_ms32, // CHIP_CONFIG_MRP_LOCAL_IDLE_RETRY_INTERVAL
                1000_ms32, // CHIP_CONFIG_MRP_LOCAL_ACTIVE_RETRY_INTERVAL
            }));
#else  // CHIP_CONFIG_ENABLE_ICD_SERVER != 1
        contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->SetRemoteSessionParameters(
            ReliableMessageProtocolConfig({
                64_ms32, // CHIP_CONFIG_MRP_LOCAL_IDLE_RETRY_INTERVAL
                64_ms32, // CHIP_CONFIG_MRP_LOCAL_ACTIVE_RETRY_INTERVAL
            }));
#endif // CHIP_CONFIG_ENABLE_ICD_SERVER
    }

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), mrpAccessoryConfig, &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode, mrpCommissionerConfig, contextCommissioner,
                                       &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    while (delegate.mMessageDropped)
    {
        auto waitTimeout = 100_ms;

#if CHIP_CONFIG_ENABLE_ICD_SERVER
        // If running as an ICD, increase waitTimeout to account for:
        // - longer MRP intervals, configured above to 1s/1s,
        // - the fast-polling interval that is added to the MRP backoff time.
        waitTimeout += 2000_ms32;
        waitTimeout += ICDConfigurationData::GetInstance().GetFastPollingInterval();
#endif

        // Wait some time so the dropped message will be retransmitted when we drain the IO.
        chip::test_utils::SleepMillis(waitTimeout.count());
        delegate.mMessageDropped = false;
        ReliableMessageMgr::Timeout(&GetSystemLayer(), GetExchangeManager().GetReliableMessageMgr());
        DrainAndServiceIO();
    };

    // Standalone acks also increment the mSentMessageCount. But some messages could be acked
    // via piggybacked acks. So we cannot check for a specific value of mSentMessageCount.
    // Let's make sure atleast number is >= than the minimum messages required to complete the
    // handshake.
    EXPECT_GE(loopback.mSentMessageCount, sTestPaseMessageCount);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetSupportedTransports(), 0u);
    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetSupportedTransports(), 0u);

    if (mrpCommissionerConfig.HasValue())
    {
        EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig().mIdleRetransTimeout, mrpCommissionerConfig.Value().mIdleRetransTimeout);
        EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig().mActiveRetransTimeout, mrpCommissionerConfig.Value().mActiveRetransTimeout);
    }

    if (mrpAccessoryConfig.HasValue())
    {
        EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig().mIdleRetransTimeout, mrpAccessoryConfig.Value().mIdleRetransTimeout);
        EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig().mActiveRetransTimeout, mrpAccessoryConfig.Value().mActiveRetransTimeout);
    }

    // Now evict the PASE sessions.
    auto session = pairingCommissioner.CopySecureSession();
    EXPECT_TRUE(session.HasValue());
    session.Value()->AsSecureSession()->MarkForEviction();

    session = pairingAccessory.CopySecureSession();
    EXPECT_TRUE(session.HasValue());
    session.Value()->AsSecureSession()->MarkForEviction();

    // Evicting a session async notifies the PASESession's delegate.  Normally
    // that notification is what would delete the PASESession, but in our case
    // that will happen as soon as things come off the stack.  So make sure to
    // process the async bits before that happens.
    DrainAndServiceIO();

    // And check that this did not result in any new notifications.
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    loopback.SetLoopbackTransportDelegate(nullptr);
}

TEST_F(TestPASESession, SecurePairingHandshakeTest)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;
    auto & loopback = GetLoopback();
    loopback.Reset();
    SecurePairingHandshakeTestCommon(sessionManager, pairingCommissioner, Optional<ReliableMessageProtocolConfig>::Missing(),
                                     Optional<ReliableMessageProtocolConfig>::Missing(), delegateCommissioner);
}

TEST_F(TestPASESession, SecurePairingHandshakeWithCommissionerMRPTest)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;
    auto & loopback = GetLoopback();
    loopback.Reset();
    ReliableMessageProtocolConfig config(1000_ms32, 10000_ms32, 4000_ms16);
    SecurePairingHandshakeTestCommon(sessionManager, pairingCommissioner, Optional<ReliableMessageProtocolConfig>::Value(config),
                                     Optional<ReliableMessageProtocolConfig>::Missing(), delegateCommissioner);
}

TEST_F(TestPASESession, SecurePairingHandshakeWithDeviceMRPTest)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;
    auto & loopback = GetLoopback();
    loopback.Reset();
    ReliableMessageProtocolConfig config(1000_ms32, 10000_ms32, 4000_ms16);
    SecurePairingHandshakeTestCommon(sessionManager, pairingCommissioner, Optional<ReliableMessageProtocolConfig>::Missing(),
                                     Optional<ReliableMessageProtocolConfig>::Value(config), delegateCommissioner);
}

TEST_F(TestPASESession, SecurePairingHandshakeWithAllMRPTest)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;
    auto & loopback = GetLoopback();
    loopback.Reset();
    ReliableMessageProtocolConfig commissionerConfig(1000_ms32, 10000_ms32, 4000_ms16);
    ReliableMessageProtocolConfig deviceConfig(2000_ms32, 7000_ms32, 4000_ms16);
    SecurePairingHandshakeTestCommon(sessionManager, pairingCommissioner,
                                     Optional<ReliableMessageProtocolConfig>::Value(commissionerConfig),
                                     Optional<ReliableMessageProtocolConfig>::Value(deviceConfig), delegateCommissioner);
}

TEST_F(TestPASESession, SecurePairingHandshakeWithPacketLossTest)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;
    auto & loopback = GetLoopback();
    loopback.Reset();
    loopback.mNumMessagesToDrop = 2;
    SecurePairingHandshakeTestCommon(sessionManager, pairingCommissioner, Optional<ReliableMessageProtocolConfig>::Missing(),
                                     Optional<ReliableMessageProtocolConfig>::Missing(), delegateCommissioner);
    EXPECT_EQ(loopback.mDroppedMessageCount, 2u);
    EXPECT_EQ(loopback.mNumMessagesToDrop, 0u);
}

TEST_F(TestPASESession, Msg3StatusReportSendFailureFailsResponderPairing)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingCommissioner;
    PASESession pairingAccessory;

    auto & loopback = GetLoopback();
    loopback.Reset();
    loopback.mSentMessageCount              = 0;
    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    FailTheFirstStatusReportSend failTheFirstStatusReportSend(loopback);
    loopback.SetLoopbackTransportDelegate(&failTheFirstStatusReportSend);

    EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(),
                                       contextCommissioner, &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_TRUE(failTheFirstStatusReportSend.IsArmed());
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_FALSE(pairingAccessory.CopySecureSession().HasValue());

    loopback.SetLoopbackTransportDelegate(nullptr);
    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;

    pairingCommissioner.Clear();
    DrainAndServiceIO();

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest),
              CHIP_NO_ERROR);
}

TEST_F(TestPASESession, ResponderIgnoresResponseTimeoutWhileWaitingForPairing)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingCommissioner;
    PASESession pairingAccessory;
    MockAppDelegate unrelatedDelegate;

    auto & loopback = GetLoopback();
    loopback.Reset();

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    ExchangeContext * unrelatedExchange = NewUnauthenticatedExchangeToBob(&unrelatedDelegate);
    ASSERT_NE(unrelatedExchange, nullptr);
    pairingAccessory.OnResponseTimeout(unrelatedExchange);
    unrelatedExchange->Close();

    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
    EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(),
                                       contextCommissioner, &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    auto session = pairingCommissioner.CopySecureSession();
    ASSERT_TRUE(session.HasValue());
    session.Value()->AsSecureSession()->MarkForEviction();
    session = pairingAccessory.CopySecureSession();
    ASSERT_TRUE(session.HasValue());
    session.Value()->AsSecureSession()->MarkForEviction();
    DrainAndServiceIO();

    EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest),
              CHIP_NO_ERROR);
}

TEST_F(TestPASESession, InitiatorIgnoresResponseTimeoutAfterPairingCompletes)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingCommissioner;
    PASESession pairingAccessory;
    MockAppDelegate unrelatedDelegate;

    auto & loopback = GetLoopback();
    loopback.Reset();

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
    EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(),
                                       contextCommissioner, &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);

    ExchangeContext * unrelatedExchange = NewUnauthenticatedExchangeToBob(&unrelatedDelegate);
    ASSERT_NE(unrelatedExchange, nullptr);
    pairingCommissioner.OnResponseTimeout(unrelatedExchange);
    unrelatedExchange->Close();

    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    auto session = pairingCommissioner.CopySecureSession();
    ASSERT_TRUE(session.HasValue());
    session.Value()->AsSecureSession()->MarkForEviction();
    session = pairingAccessory.CopySecureSession();
    ASSERT_TRUE(session.HasValue());
    session.Value()->AsSecureSession()->MarkForEviction();
    DrainAndServiceIO();

    EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest),
              CHIP_NO_ERROR);
}

#if INET_CONFIG_ENABLE_TCP_ENDPOINT
TEST_F(TestPASESession, PASEMessageArrivingOverTcpIsRejected)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    auto & loopback = GetLoopback();
    loopback.Reset();

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);

    const Transport::PeerAddress & udpPeer = GetAliceAddress();
    Optional<SessionHandle> tcpSession     = GetSecureSessionManager().CreateUnauthenticatedSession(
        Transport::PeerAddress::TCP(udpPeer.GetIPAddress(), udpPeer.GetPort()), GetDefaultMRPConfig());
    ASSERT_TRUE(tcpSession.HasValue());
    ASSERT_EQ(tcpSession.Value()->AsUnauthenticatedSession()->GetPeerAddress().GetTransportType(), Transport::Type::kTcp);

    ExchangeContext * exchange = GetExchangeManager().NewContext(tcpSession.Value(), &pairingAccessory, false);
    ASSERT_NE(exchange, nullptr);

    PayloadHeader payloadHeader;
    payloadHeader.SetMessageType(Protocols::SecureChannel::MsgType::PBKDFParamRequest);

    ASSERT_EQ(pairingAccessory.OnMessageReceived(exchange, payloadHeader,
                                                 System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize)),
              CHIP_ERROR_INCORRECT_STATE);

    DrainAndServiceIO();

    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_FALSE(pairingAccessory.CopySecureSession().HasValue());

    exchange->Close();
    DrainAndServiceIO();
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}
#endif // INET_CONFIG_ENABLE_TCP_ENDPOINT

TEST_F(TestPASESession, SecurePairingHandshakeTCPParamsTest)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    SessionParameters commissionerSessionParams;
    commissionerSessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpClient));
    commissionerSessionParams.SetMaxTCPPayloadSize(40000);
    pairingCommissioner.SetLocalSessionParameters(commissionerSessionParams);

    SessionParameters accessorySessionParams;
    accessorySessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpServer));
    accessorySessionParams.SetMaxTCPPayloadSize(50000);
    pairingAccessory.SetLocalSessionParameters(accessorySessionParams);

    auto & loopback = GetLoopback();
    loopback.Reset();
    loopback.mSentMessageCount = 0;

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    ReliableMessageMgr * rm     = GetExchangeManager().GetReliableMessageMgr();
    ReliableMessageContext * rc = contextCommissioner->GetReliableMessageContext();
    ASSERT_NE(rm, nullptr);
    ASSERT_NE(rc, nullptr);

    contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        64_ms32, // CHIP_CONFIG_MRP_LOCAL_IDLE_RETRY_INTERVAL
        64_ms32, // CHIP_CONFIG_MRP_LOCAL_ACTIVE_RETRY_INTERVAL
    }));

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(),
                                       contextCommissioner, &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetSupportedTransports(),
              commissionerSessionParams.GetSupportedTransports());
    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
              commissionerSessionParams.GetMaxTCPPayloadSize());
    EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig(), GetDefaultMRPConfig());

    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetSupportedTransports(),
              accessorySessionParams.GetSupportedTransports());
    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
              accessorySessionParams.GetMaxTCPPayloadSize());
    EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig(), GetDefaultMRPConfig());
}

// Fields that a commissioner leaves out of the initiatorSessionParams struct in its PBKDFParamRequest
// must take their default values, not the ones from the previous handshake on the same PASESession.
TEST_F(TestPASESession, PBKDFParamRequestWithoutTCPParametersUsesDefaults)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    SessionParameters tcpCommissionerSessionParams;
    tcpCommissionerSessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpClient));
    tcpCommissionerSessionParams.SetMaxTCPPayloadSize(40000);

    // The second commissioner sends neither SUPPORTED_TRANSPORTS nor MAX_TCP_MESSAGE_SIZE.
    for (const SessionParameters & commissionerSessionParams : { tcpCommissionerSessionParams, SessionParameters() })
    {
        TestSecurePairingDelegate delegateCommissioner;
        PASESession pairingCommissioner;
        pairingCommissioner.SetLocalSessionParameters(commissionerSessionParams);

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

        EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                                  ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                                  &delegateAccessory),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode,
                                           Optional<ReliableMessageProtocolConfig>::Missing(), contextCommissioner,
                                           &delegateCommissioner),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
        EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetSupportedTransports(),
                  commissionerSessionParams.GetSupportedTransports());
        EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
                  commissionerSessionParams.GetMaxTCPPayloadSize());
    }

    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 2u);

    EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest),
              CHIP_NO_ERROR);
}

namespace {

class MockInitiatorDelegate : public ExchangeDelegate
{
public:
    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        mNumResponses++;
        mLastMessageType = payloadHeader.GetMessageType();
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override {}

    Messaging::ExchangeMessageDispatch & GetMessageDispatch() override { return SessionEstablishmentExchangeDispatch::Instance(); }

    uint32_t mNumResponses   = 0;
    uint8_t mLastMessageType = 0;
};

// Encodes a PBKDFParamRequest that omits the optional initiatorSessionParams.
CHIP_ERROR EncodePBKDFParamRequestWithoutSessionParameters(System::PacketBufferHandle & msg)
{
    using namespace TLV;

    constexpr uint8_t kInitiatorRandomTag    = 1;
    constexpr uint8_t kInitiatorSessionIdTag = 2;
    constexpr uint8_t kPasscodeIdTag         = 3;
    constexpr uint8_t kHasPBKDFParametersTag = 4;

    uint8_t initiatorRandom[kPBKDFParamRandomNumberSize];
    memset(initiatorRandom, 0xA5, sizeof(initiatorRandom));

    msg = System::PacketBufferHandle::New(
        EstimateStructOverhead(sizeof(initiatorRandom), sizeof(uint16_t), sizeof(uint16_t), sizeof(bool)));
    VerifyOrReturnError(!msg.IsNull(), CHIP_ERROR_NO_MEMORY);

    System::PacketBufferTLVWriter tlvWriter;
    tlvWriter.Init(std::move(msg));

    TLVType outerContainerType = kTLVType_NotSpecified;
    ReturnErrorOnFailure(tlvWriter.StartContainer(AnonymousTag(), kTLVType_Structure, outerContainerType));
    ReturnErrorOnFailure(tlvWriter.Put(ContextTag(kInitiatorRandomTag), ByteSpan(initiatorRandom)));
    ReturnErrorOnFailure(tlvWriter.Put(ContextTag(kInitiatorSessionIdTag), static_cast<uint16_t>(1)));
    ReturnErrorOnFailure(tlvWriter.Put(ContextTag(kPasscodeIdTag), kDefaultCommissioningPasscodeId));
    ReturnErrorOnFailure(tlvWriter.PutBoolean(ContextTag(kHasPBKDFParametersTag), false));
    ReturnErrorOnFailure(tlvWriter.EndContainer(outerContainerType));
    return tlvWriter.Finalize(&msg);
}

} // namespace

// A PBKDFParamRequest without the initiatorSessionParams struct must leave the accessory PASESession with the
// default parameters, not the ones from the previous handshake on the same session.
TEST_F(TestPASESession, PBKDFParamRequestWithoutSessionParametersUsesDefaults)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    EXPECT_SUCCESS(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(
        Protocols::SecureChannel::MsgType::PBKDFParamRequest, &pairingAccessory));

    // Phase 1: a full handshake that stores custom MRP and TCP parameters on the accessory.
    // Scoped so the first commissioner and its exchange are gone before the second request.
    {
        TestSecurePairingDelegate delegateCommissioner;
        PASESession pairingCommissioner;

        SessionParameters commissionerSessionParams;
        commissionerSessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpClient));
        commissionerSessionParams.SetMaxTCPPayloadSize(40000);
        pairingCommissioner.SetLocalSessionParameters(commissionerSessionParams);

        ReliableMessageProtocolConfig commissionerMrpConfig(5000_ms32, 300_ms32, 4000_ms16);

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

        EXPECT_SUCCESS(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                                       ByteSpan(sTestSpake2p01_Salt),
                                                       Optional<ReliableMessageProtocolConfig>::Missing(), &delegateAccessory));
        DrainAndServiceIO();

        EXPECT_SUCCESS(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode, MakeOptional(commissionerMrpConfig),
                                                contextCommissioner, &delegateCommissioner));
        DrainAndServiceIO();

        EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
        EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
        EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetSupportedTransports(),
                  commissionerSessionParams.GetSupportedTransports());
        EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
                  commissionerSessionParams.GetMaxTCPPayloadSize());
        EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig(), commissionerMrpConfig);
    }

    // Phase 2: a request without the struct must reset every remote parameter to its default.
    {
        EXPECT_SUCCESS(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                                       ByteSpan(sTestSpake2p01_Salt),
                                                       Optional<ReliableMessageProtocolConfig>::Missing(), &delegateAccessory));
        DrainAndServiceIO();

        System::PacketBufferHandle request;
        ASSERT_SUCCESS(EncodePBKDFParamRequestWithoutSessionParameters(request));

        MockInitiatorDelegate initiatorDelegate;
        ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&initiatorDelegate);
        EXPECT_SUCCESS(contextInitiator->SendMessage(Protocols::SecureChannel::MsgType::PBKDFParamRequest, std::move(request),
                                                     SendMessageFlags::kExpectResponse));
        DrainAndServiceIO();
        if (initiatorDelegate.mNumResponses == 0)
        {
            contextInitiator->Close();
        }

        // A PBKDFParamResponse shows that the accessory accepted this request.
        EXPECT_EQ(initiatorDelegate.mNumResponses, 1u);
        EXPECT_EQ(initiatorDelegate.mLastMessageType, to_underlying(Protocols::SecureChannel::MsgType::PBKDFParamResponse));

        const SessionParameters & remoteSessionParams = pairingAccessory.GetRemoteSessionParameters();
        EXPECT_EQ(remoteSessionParams.GetSupportedTransports(), 0u);
        EXPECT_EQ(remoteSessionParams.GetMaxTCPPayloadSize(), 0u);
        EXPECT_EQ(remoteSessionParams.GetMRPConfig(), GetDefaultMRPConfig());
    }

    EXPECT_SUCCESS(
        GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest));
}

TEST_F(TestPASESession, SecurePairingFailedHandshake)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    PASESession pairingCommissioner;

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    auto & loopback = GetLoopback();
    loopback.Reset();
    loopback.mSentMessageCount = 0;

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    ReliableMessageMgr * rm     = GetExchangeManager().GetReliableMessageMgr();
    ReliableMessageContext * rc = contextCommissioner->GetReliableMessageContext();
    ASSERT_NE(rm, nullptr);
    ASSERT_NE(rc, nullptr);

    contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        64_ms32, // CHIP_CONFIG_MRP_LOCAL_IDLE_RETRY_INTERVAL
        64_ms32, // CHIP_CONFIG_MRP_LOCAL_ACTIVE_RETRY_INTERVAL
    }));

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(pairingCommissioner.Pair(sessionManager, 4321, Optional<ReliableMessageProtocolConfig>::Missing(),
                                       contextCommissioner, &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateAccessory.mLastPairingError, CHIP_ERROR_INVALID_PASE_PARAMETER);
    EXPECT_EQ(delegateCommissioner.mLastPairingError, CHIP_ERROR_PASE_AUTHENTICATION_FAILED);
}

// Drops the first message of a given type, and counts how many messages of that type and how many
// StatusReports reach the transport.
class PASEMessageDropperLoopbackDelegate : public Testing::LoopbackTransportDelegate
{
public:
    PASEMessageDropperLoopbackDelegate(Testing::LoopbackTransport & loopback, Protocols::SecureChannel::MsgType typeToDrop) :
        mLoopback(loopback), mTypeToDrop(typeToDrop)
    {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        PayloadHeader payloadHeader;
        VerifyOrReturn(DecodeUnsecuredPayloadHeader(message, payloadHeader));

        if (payloadHeader.HasMessageType(mTypeToDrop))
        {
            ++mDroppedTypeCount;
            if (mDroppedTypeCount == 1)
            {
                // WillSendMessage() runs before LoopbackTransport::SendMessage() consults its drop
                // counters, so this makes it drop precisely this message.
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportCount;
        }
    }

    uint32_t mDroppedTypeCount  = 0;
    uint32_t mStatusReportCount = 0;

private:
    static bool DecodeUnsecuredPayloadHeader(const System::PacketBufferHandle & message, PayloadHeader & payloadHeader)
    {
        System::PacketBufferHandle buf = message.CloneData();
        VerifyOrReturnValue(!buf.IsNull(), false);

        PacketHeader packetHeader;
        VerifyOrReturnValue(packetHeader.DecodeAndConsume(buf) == CHIP_NO_ERROR, false);
        // Only unencrypted messages expose a readable payload header.
        VerifyOrReturnValue(!packetHeader.IsEncrypted(), false);

        return payloadHeader.DecodeAndConsume(buf) == CHIP_NO_ERROR;
    }

    Testing::LoopbackTransport & mLoopback;
    Protocols::SecureChannel::MsgType mTypeToDrop;
};

// The accessory's first message of type typeToDrop is lost, then the commissioner abandons the
// handshake. The accessory's MRP retransmission of that message is therefore an orphan, and must be
// answered with exactly one failure StatusReport, which makes the accessory abort instead of waiting
// for its handshake to time out.
void TestPASESession::OrphanResponderMessageAbortsAccessoryTestCommon(Protocols::SecureChannel::MsgType typeToDrop,
                                                                      bool retainInitiatorSession)
{
    TemporarySessionManager sessionManager(*this);

    TestSecurePairingDelegate delegateCommissioner;
    auto pairingCommissioner = Platform::MakeUnique<PASESession>();
    ASSERT_NE(pairingCommissioner, nullptr);

    TestSecurePairingDelegate delegateAccessory;
    PASESession pairingAccessory;

    auto & loopback = GetLoopback();
    loopback.Reset();
    PASEMessageDropperLoopbackDelegate loopbackDelegate(loopback, typeToDrop);
    auto unregisterUmh         = ScopeExit([&] {
        TEMPORARY_RETURN_IGNORED GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(
            Protocols::SecureChannel::MsgType::PBKDFParamRequest);
    });
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner.get());
    ASSERT_NE(contextCommissioner, nullptr);

    // When retained, the SessionHolder guarantees the commissioner's unauthenticated session
    // outlives its exchange on both pool modes (exercising ExchangeManager). Otherwise, heap pools
    // free the entry immediately (exercising SessionManager), while static pools leave it cached at
    // refcount 0 until reused or evicted after orphan rejection (still exercising ExchangeManager).
    SessionHolder retainedInitiatorSession;
    if (retainInitiatorSession)
    {
        retainedInitiatorSession.Grab(contextCommissioner->GetSessionHandle());
    }

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::PBKDFParamRequest,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                              ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                              &delegateAccessory),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(pairingCommissioner->Pair(sessionManager, sTestSpake2p01_PinCode, Optional<ReliableMessageProtocolConfig>::Missing(),
                                        contextCommissioner, &delegateCommissioner),
              CHIP_NO_ERROR);
    DrainAndServiceIO();

    // The accessory sent the message, which was dropped, and is waiting for the commissioner.
    EXPECT_EQ(loopbackDelegate.mDroppedTypeCount, 1u);
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);

    // The commissioner abandons the handshake, which aborts its exchange.
    pairingCommissioner.reset();

    // Run until the accessory retransmits and receives the failure StatusReport.
    GetIOContext().DriveIOUntil(5000_ms32, [&] { return delegateAccessory.mNumPairingErrors >= 1; });
    DrainAndServiceIO();

    // Every retransmission that reached the wire is answered by exactly one StatusReport, and the
    // accessory aborts its half-open handshake.
    EXPECT_GE(loopbackDelegate.mDroppedTypeCount, 2u);
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, loopbackDelegate.mDroppedTypeCount - 1);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
}

class PASETimeoutRetransLoopbackDelegate : public Testing::LoopbackTransportDelegate
{
public:
    PASETimeoutRetransLoopbackDelegate(Testing::LoopbackTransport & loopback, Transport::UnauthenticatedSession * initiatorSession,
                                       System::Clock::Milliseconds32 longMrpInterval) :
        mLoopback(loopback),
        mInitiatorSession(initiatorSession), mLongMrpInterval(longMrpInterval)
    {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        System::PacketBufferHandle buf = message.CloneData();
        VerifyOrReturn(!buf.IsNull());

        PacketHeader packetHeader;
        VerifyOrReturn(packetHeader.DecodeAndConsume(buf) == CHIP_NO_ERROR);
        VerifyOrReturn(!packetHeader.IsEncrypted());

        PayloadHeader payloadHeader;
        VerifyOrReturn(payloadHeader.DecodeAndConsume(buf) == CHIP_NO_ERROR);
        VerifyOrReturn(payloadHeader.HasProtocol(Protocols::SecureChannel::Id));

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::PBKDFParamRequest))
        {
            ++mRequestCount;
            if (mInitiatorSession != nullptr)
            {
                // ExchangeContext already armed the short response timer before dispatching the request;
                // lengthen the remote MRP backoff before StartRetransmision() runs so PBKDFParamRequest
                // remains in mRetransTable when NotifyResponseTimeout fires.
                mInitiatorSession->SetRemoteSessionParameters(
                    SessionParameters(ReliableMessageProtocolConfig(mLongMrpInterval, mLongMrpInterval)));
                mInitiatorSession = nullptr;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::PBKDFParamResponse))
        {
            ++mResponseCount;
            if (mFirstResponse.IsNull())
            {
                mFirstResponse = message.CloneData();
                mPeerAddress   = Testing::LoopbackTransport::LoopbackPeer(peer);
            }
            if (mDropResponses)
            {
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportCount;
            Protocols::SecureChannel::StatusReport report;
            if (report.Parse(std::move(buf)) == CHIP_NO_ERROR &&
                report.GetGeneralCode() == Protocols::SecureChannel::GeneralStatusCode::kFailure &&
                report.GetProtocolId() == Protocols::SecureChannel::Id &&
                report.GetProtocolCode() == Protocols::SecureChannel::kProtocolCodeInvalidParam)
            {
                ++mValidFailureStatusReportCount;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StandaloneAck))
        {
            if (mDropResponses)
            {
                // Drop any standalone ACK emitted by the accessory before PBKDFParamResponse so
                // PBKDFParamRequest remains unacknowledged in mRetransTable until response timeout.
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
            if (mCountStandaloneAcks)
            {
                ++mPostTimeoutStandaloneAckCount;
            }
        }
    }

    System::PacketBufferHandle mFirstResponse;
    Transport::PeerAddress mPeerAddress;
    bool mDropResponses                     = true;
    bool mCountStandaloneAcks               = false;
    uint32_t mRequestCount                  = 0;
    uint32_t mResponseCount                 = 0;
    uint32_t mStatusReportCount             = 0;
    uint32_t mValidFailureStatusReportCount = 0;
    uint32_t mPostTimeoutStandaloneAckCount = 0;

private:
    Testing::LoopbackTransport & mLoopback;
    Transport::UnauthenticatedSession * mInitiatorSession;
    System::Clock::Milliseconds32 mLongMrpInterval;
};

TEST_F(TestPASESession, OnResponseTimeoutClearsRetransTableSoLateResponseTriggersStatusReport)
{
    constexpr System::Clock::Milliseconds32 kShortMrpInterval(50);

    for (bool retainInitiatorSession : { false, true })
    {
        const System::Clock::Timestamp startTime = System::SystemClock().GetMonotonicTimestamp();
        System::Clock::Internal::RAIIMockClock mockClock;
        mockClock.SetMonotonic(startTime);

        OverrideLocalMRPConfig(kShortMrpInterval, kShortMrpInterval);
        auto clearMrpOverride = ScopeExit([] { ClearLocalMRPConfigOverride(); });

        TemporarySessionManager sessionManager(*this);
        const size_t initialActiveExchanges = GetExchangeManager().GetNumActiveExchanges();

        TestSecurePairingDelegate delegateCommissioner;
        PASESession pairingCommissioner;

        TestSecurePairingDelegate delegateAccessory;
        PASESession pairingAccessory;

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
        ASSERT_NE(contextCommissioner, nullptr);
        auto * initiatorUnauth = contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession();
        initiatorUnauth->SetRemoteSessionParameters(
            SessionParameters(ReliableMessageProtocolConfig(kShortMrpInterval, kShortMrpInterval)));
        const System::Clock::Timeout expectedTimeout = contextCommissioner->GetSessionHandle()->ComputeRoundTripTimeout(
            System::Clock::Seconds16(2), /* isFirstMessageOnExchange = */ true);
        const System::Clock::Milliseconds32 longMrpInterval =
            std::chrono::duration_cast<System::Clock::Milliseconds32>(expectedTimeout) + System::Clock::Seconds16(60);

        SessionHolder retainedSession;
        if (retainInitiatorSession)
        {
            retainedSession.Grab(contextCommissioner->GetSessionHandle());
        }

        auto & loopback = GetLoopback();
        loopback.Reset();
        PASETimeoutRetransLoopbackDelegate loopbackDelegate(loopback, initiatorUnauth, longMrpInterval);
        auto unregisterUmh         = ScopeExit([&] {
            TEMPORARY_RETURN_IGNORED GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(
                Protocols::SecureChannel::MsgType::PBKDFParamRequest);
        });
        auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
        loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

        EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(
                      Protocols::SecureChannel::MsgType::PBKDFParamRequest, &pairingAccessory),
                  CHIP_NO_ERROR);

        EXPECT_EQ(pairingAccessory.WaitForPairing(sessionManager, sTestSpake2p01_PASEVerifier, sTestSpake2p01_IterationCount,
                                                  ByteSpan(sTestSpake2p01_Salt), Optional<ReliableMessageProtocolConfig>::Missing(),
                                                  &delegateAccessory),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        EXPECT_EQ(pairingCommissioner.Pair(sessionManager, sTestSpake2p01_PinCode,
                                           MakeOptional(ReliableMessageProtocolConfig(kShortMrpInterval, kShortMrpInterval)),
                                           contextCommissioner, &delegateCommissioner),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_EQ(loopbackDelegate.mRequestCount, 1u);
        ASSERT_EQ(loopbackDelegate.mResponseCount, 1u);
        ASSERT_FALSE(loopbackDelegate.mFirstResponse.IsNull());
        ASSERT_TRUE(contextCommissioner->IsWaitingForAck());
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), initialActiveExchanges + 2u);
        EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
        EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);

        // Trigger the genuine response timeout while PBKDFParamRequest is still waiting for an ACK in mRetransTable.
        mockClock.AdvanceMonotonic(expectedTimeout + System::Clock::Milliseconds32(100));
        DrainAndServiceIO();

        EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), initialActiveExchanges + 1u);
        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
        EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);

        // Delivering the late PBKDFParamResponse must trigger a failure StatusReport (not a
        // StandaloneAck-only drop) and immediately abort the accessory.
        loopbackDelegate.mDropResponses         = false;
        loopbackDelegate.mCountStandaloneAcks   = true;
        System::PacketBufferHandle lateResponse = loopbackDelegate.mFirstResponse.CloneData();
        ASSERT_FALSE(lateResponse.IsNull());
        GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(lateResponse));
        DrainAndServiceIO();

        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 1u);
        EXPECT_EQ(loopbackDelegate.mValidFailureStatusReportCount, 1u);
        EXPECT_EQ(loopbackDelegate.mPostTimeoutStandaloneAckCount, 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), initialActiveExchanges);
        EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
        EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    }
}

TEST_F(TestPASESession, OrphanPBKDFParamResponseAbortsAccessory)
{
    OrphanResponderMessageAbortsAccessoryTestCommon(Protocols::SecureChannel::MsgType::PBKDFParamResponse,
                                                    /* retainInitiatorSession = */ false);
}

TEST_F(TestPASESession, OrphanPake2WithRetainedUnauthSessionAbortsAccessory)
{
    OrphanResponderMessageAbortsAccessoryTestCommon(Protocols::SecureChannel::MsgType::PASE_Pake2,
                                                    /* retainInitiatorSession = */ true);
}

TEST_F(TestPASESession, PASEVerifierSerializeTest)
{
    Spake2pVerifier verifier;
    EXPECT_EQ(verifier.Deserialize(ByteSpan(sTestSpake2p01_SerializedVerifier)), CHIP_NO_ERROR);
    EXPECT_EQ(memcmp(&verifier, &sTestSpake2p01_PASEVerifier, sizeof(Spake2pVerifier)), 0);

    Spake2pVerifierSerialized serializedVerifier;
    MutableByteSpan serializedVerifierSpan(serializedVerifier);
    EXPECT_EQ(verifier.Serialize(serializedVerifierSpan), CHIP_NO_ERROR);
    EXPECT_EQ(serializedVerifierSpan.size(), kSpake2p_VerifierSerialized_Length);
    EXPECT_EQ(memcmp(serializedVerifier, sTestSpake2p01_SerializedVerifier, kSpake2p_VerifierSerialized_Length), 0);

    Spake2pVerifierSerialized serializedVerifier2;
    MutableByteSpan serializedVerifier2Span(serializedVerifier2);
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(serializedVerifier, kSpake2p_VerifierSerialized_Length), CHIP_NO_ERROR);
    EXPECT_EQ(verifier.Deserialize(ByteSpan(serializedVerifier)), CHIP_NO_ERROR);
    EXPECT_EQ(verifier.Serialize(serializedVerifier2Span), CHIP_NO_ERROR);
    EXPECT_EQ(memcmp(serializedVerifier, serializedVerifier2, kSpake2p_VerifierSerialized_Length), 0);
}
} // namespace
