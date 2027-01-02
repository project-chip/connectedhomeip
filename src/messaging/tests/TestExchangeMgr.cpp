/*
 *
 *    Copyright (c) 2020-2021 Project CHIP Authors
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
 *      This file implements unit tests for the ExchangeManager implementation.
 */
#include <errno.h>
#include <utility>

#include <ble/Ble.h>

#include <pw_unit_test/framework.h>

#include <lib/core/CHIPCore.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <messaging/ExchangeMgr.h>
#include <messaging/Flags.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/Protocols.h>
#include <transport/SessionManager.h>
#include <transport/TransportMgr.h>

#if CHIP_CRYPTO_PSA
#include "psa/crypto.h"
#endif

namespace {

using namespace chip;
using namespace chip::Inet;
using namespace chip::Transport;
using namespace chip::Messaging;

struct TestExchangeMgr : public chip::Testing::LoopbackMessagingContext
{
    void SetUp() override
    {
#if CHIP_CRYPTO_PSA
        ASSERT_EQ(psa_crypto_init(), PSA_SUCCESS);
#endif
        chip::Testing::LoopbackMessagingContext::SetUp();
    }
};

enum : uint8_t
{
    kMsgType_TEST1 = 1,
    kMsgType_TEST2 = 2,
};

class MockAppDelegate : public UnsolicitedMessageHandler, public ExchangeDelegate
{
public:
    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & payloadHeader, ExchangeDelegate *& newDelegate) override
    {
        newDelegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && buffer) override
    {
        IsOnMessageReceivedCalled = true;
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override {}

    bool IsOnMessageReceivedCalled = false;
};

class WaitForTimeoutDelegate : public ExchangeDelegate
{
public:
    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && buffer) override
    {
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override { IsOnResponseTimeoutCalled = true; }

    bool IsOnResponseTimeoutCalled = false;
};

class ExpireSessionFromTimeoutDelegate : public WaitForTimeoutDelegate
{
    void OnResponseTimeout(ExchangeContext * ec) override
    {
        ec->GetSessionHandle()->AsSecureSession()->MarkForEviction();
        WaitForTimeoutDelegate::OnResponseTimeout(ec);
    }
};

TEST_F(TestExchangeMgr, CheckNewContextTest)
{
    MockAppDelegate mockAppDelegate;
    ExchangeContext * ec1 = NewExchangeToBob(&mockAppDelegate);
    ASSERT_NE(ec1, nullptr);
    EXPECT_EQ(ec1->IsInitiator(), true);
    EXPECT_EQ(ec1->GetSessionHandle(), GetSessionAliceToBob());
    EXPECT_EQ(ec1->GetDelegate(), &mockAppDelegate);

    ExchangeContext * ec2 = NewExchangeToAlice(&mockAppDelegate);
    ASSERT_NE(ec2, nullptr);
    // Exchange IDs are a 16-bit counter that starts from a random value and increments
    // per exchange. We do an exact (+1) check rather than a lenient greater-than check,
    // because greater-than does not work when the exchange ID wraps (0xFFFF -> 0x0000) —
    // and it will sometimes wrap, given the random starting ID.
    EXPECT_EQ(ec2->GetExchangeId(), static_cast<uint16_t>(ec1->GetExchangeId() + 1));
    EXPECT_EQ(ec2->GetSessionHandle(), GetSessionBobToAlice());

    ec1->Close();
    ec2->Close();
}

TEST_F(TestExchangeMgr, CheckSessionExpirationBasics)
{
    MockAppDelegate sendDelegate;
    ExchangeContext * ec1 = NewExchangeToBob(&sendDelegate);
    ASSERT_NE(ec1, nullptr);

    // Expire the session this exchange is supposedly on.
    ec1->GetSessionHandle()->AsSecureSession()->MarkForEviction();

    MockAppDelegate receiveDelegate;
    CHIP_ERROR err =
        GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1, &receiveDelegate);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = ec1->SendMessage(Protocols::BDX::Id, kMsgType_TEST1, System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
                           SendFlags(Messaging::SendMessageFlags::kNoAutoRequestAck));
    EXPECT_NE(err, CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_FALSE(receiveDelegate.IsOnMessageReceivedCalled);
    ec1->Close();

    Messaging::UnsolicitedMessageHandler * removedHandler = nullptr;
    err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1, &removedHandler);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(removedHandler, &receiveDelegate);

    // recreate closed session.
    EXPECT_EQ(CreateSessionAliceToBob(), CHIP_NO_ERROR);
}

TEST_F(TestExchangeMgr, CheckSessionExpirationTimeout)
{
    WaitForTimeoutDelegate sendDelegate;
    ExchangeContext * ec1 = NewExchangeToBob(&sendDelegate);

    EXPECT_SUCCESS(ec1->SendMessage(
        Protocols::BDX::Id, kMsgType_TEST1, System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
        SendFlags(Messaging::SendMessageFlags::kExpectResponse).Set(Messaging::SendMessageFlags::kNoAutoRequestAck)));

    DrainAndServiceIO();
    EXPECT_FALSE(sendDelegate.IsOnResponseTimeoutCalled);

    // Expire the session this exchange is supposedly on.  This should close the exchange.
    ec1->GetSessionHandle()->AsSecureSession()->MarkForEviction();
    EXPECT_TRUE(sendDelegate.IsOnResponseTimeoutCalled);

    // recreate closed session.
    EXPECT_EQ(CreateSessionAliceToBob(), CHIP_NO_ERROR);
}

TEST_F(TestExchangeMgr, CheckSessionExpirationDuringTimeout)
{
    using namespace chip::System::Clock::Literals;

    ExpireSessionFromTimeoutDelegate sendDelegate;
    ExchangeContext * ec1 = NewExchangeToBob(&sendDelegate);

    auto timeout = System::Clock::Timeout(100);
    ec1->SetResponseTimeout(timeout);

    EXPECT_FALSE(sendDelegate.IsOnResponseTimeoutCalled);

    EXPECT_SUCCESS(ec1->SendMessage(
        Protocols::BDX::Id, kMsgType_TEST1, System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
        SendFlags(Messaging::SendMessageFlags::kExpectResponse).Set(Messaging::SendMessageFlags::kNoAutoRequestAck)));
    DrainAndServiceIO();

    // Wait for our timeout to elapse. Give it an extra 1000ms of slack,
    // because if we lose the timeslice for longer than the slack we could end
    // up breaking out of the loop before the timeout timer has actually fired.
    GetIOContext().DriveIOUntil(timeout + 1000_ms32, [&sendDelegate] { return sendDelegate.IsOnResponseTimeoutCalled; });

    EXPECT_TRUE(sendDelegate.IsOnResponseTimeoutCalled);

    // recreate closed session.
    EXPECT_EQ(CreateSessionAliceToBob(), CHIP_NO_ERROR);
}

#if CONFIG_NETWORK_LAYER_BLE
// When the BLE connection closes under a secure session carried over it, such as a commissioner's PASE
// session, an exchange waiting for a response on that session ends at once instead of waiting out its
// response timeout. Sessions on other transports keep working.
TEST_F(TestExchangeMgr, CheckBleConnectionClosedEndsExchangesOnBleSessions)
{
    constexpr uint16_t kBleLocalSessionId = 50;
    constexpr uint16_t kBlePeerSessionId  = 51;

    SessionHolder bleSession;
    ASSERT_EQ(GetSecureSessionManager().InjectPaseSessionWithTestKey(bleSession, kBleLocalSessionId, 0xdeadbeef, kBlePeerSessionId,
                                                                     kUndefinedFabricIndex, Transport::PeerAddress::BLE(),
                                                                     CryptoContext::SessionRole::kInitiator),
              CHIP_NO_ERROR);
    ASSERT_TRUE(bleSession);

    // Long response timeouts, like a commissioning step's, so neither can fire during the test.
    const auto kResponseTimeout = System::Clock::Seconds16(40);

    WaitForTimeoutDelegate bleDelegate;
    ExchangeContext * bleExchange = GetExchangeManager().NewContext(bleSession.Get().Value(), &bleDelegate);
    ASSERT_NE(bleExchange, nullptr);
    bleExchange->SetResponseTimeout(kResponseTimeout);
    EXPECT_SUCCESS(bleExchange->SendMessage(
        Protocols::BDX::Id, kMsgType_TEST1, System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
        SendFlags(Messaging::SendMessageFlags::kExpectResponse).Set(Messaging::SendMessageFlags::kNoAutoRequestAck)));

    WaitForTimeoutDelegate udpDelegate;
    ExchangeContext * udpExchange = NewExchangeToBob(&udpDelegate);
    ASSERT_NE(udpExchange, nullptr);
    udpExchange->SetResponseTimeout(kResponseTimeout);
    EXPECT_SUCCESS(udpExchange->SendMessage(
        Protocols::BDX::Id, kMsgType_TEST1, System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
        SendFlags(Messaging::SendMessageFlags::kExpectResponse).Set(Messaging::SendMessageFlags::kNoAutoRequestAck)));

    DrainAndServiceIO();
    EXPECT_FALSE(bleDelegate.IsOnResponseTimeoutCalled);
    EXPECT_FALSE(udpDelegate.IsOnResponseTimeoutCalled);

    GetSecureSessionManager().HandleBleConnectionClosed(BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);

    EXPECT_TRUE(bleDelegate.IsOnResponseTimeoutCalled);
    EXPECT_FALSE(bleSession);
    EXPECT_FALSE(udpDelegate.IsOnResponseTimeoutCalled);
    EXPECT_TRUE(GetSessionAliceToBob()->AsSecureSession()->IsActiveSession());

    if (!bleDelegate.IsOnResponseTimeoutCalled)
    {
        // Without the release, the exchange and session are still open; clean them up for the next test.
        bleExchange->Close();
    }
    if (bleSession)
    {
        bleSession->AsSecureSession()->MarkForEviction();
    }
    udpExchange->Close();
}
#endif // CONFIG_NETWORK_LAYER_BLE

TEST_F(TestExchangeMgr, CheckUmhRegistrationTest)
{
    CHIP_ERROR err;
    MockAppDelegate mockAppDelegate;

    err = GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::BDX::Id, &mockAppDelegate);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::Echo::Id, kMsgType_TEST1, &mockAppDelegate);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::BDX::Id);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::Echo::Id);
    EXPECT_NE(err, CHIP_NO_ERROR);

    Messaging::UnsolicitedMessageHandler * removedHandler = nullptr;
    err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::Echo::Id, kMsgType_TEST1, &removedHandler);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(removedHandler, &mockAppDelegate);

    removedHandler = nullptr;
    err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::Echo::Id, kMsgType_TEST2, &removedHandler);
    EXPECT_NE(err, CHIP_NO_ERROR);
    EXPECT_EQ(removedHandler, nullptr);
}

TEST_F(TestExchangeMgr, CheckExchangeMessages)
{
    CHIP_ERROR err;

    // create solicited exchange
    MockAppDelegate mockSolicitedAppDelegate;
    ExchangeContext * ec1 = NewExchangeToAlice(&mockSolicitedAppDelegate);

    // create unsolicited exchange
    MockAppDelegate mockUnsolicitedAppDelegate;
    err = GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1,
                                                                        &mockUnsolicitedAppDelegate);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    // send a malicious packet
    EXPECT_SUCCESS(ec1->SendMessage(Protocols::BDX::Id, kMsgType_TEST2,
                                    System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
                                    SendFlags(Messaging::SendMessageFlags::kNoAutoRequestAck)));

    DrainAndServiceIO();
    EXPECT_FALSE(mockUnsolicitedAppDelegate.IsOnMessageReceivedCalled);

    ec1 = NewExchangeToAlice(&mockSolicitedAppDelegate);

    // send a good packet
    EXPECT_SUCCESS(ec1->SendMessage(Protocols::BDX::Id, kMsgType_TEST1,
                                    System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
                                    SendFlags(Messaging::SendMessageFlags::kNoAutoRequestAck)));

    DrainAndServiceIO();
    EXPECT_TRUE(mockUnsolicitedAppDelegate.IsOnMessageReceivedCalled);

    Messaging::UnsolicitedMessageHandler * removedHandler = nullptr;
    err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1, &removedHandler);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(removedHandler, &mockUnsolicitedAppDelegate);
}

class MockUHTempUnregister : public UnsolicitedMessageHandler, public ExchangeDelegate
{
public:
    MockUHTempUnregister(ExchangeManager & em) : mEm(em) {}

    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & payloadHeader, const SessionHandle & session,
                                            ExchangeDelegate *& newDelegate) override
    {
        ReturnErrorOnFailure(mEm.UnregisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1));
        mUnregistered = true;
        newDelegate   = this;
        return CHIP_NO_ERROR;
    }

    void OnExchangeCreationFailed(ExchangeDelegate * delegate) override
    {
        (void) mEm.RegisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1, this);
        mRegisteredAgain = true;
    }

    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && buffer) override
    {
        mOnMessageReceivedCalled = true;
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override {}

    Messaging::ExchangeMessageDispatch & GetMessageDispatch() override { return mDispatch; }

    class MockDispatch : public Messaging::ApplicationExchangeDispatch
    {
    public:
        bool IsEncryptionRequired() const override { return false; }
    };

    ExchangeManager & mEm;
    MockDispatch mDispatch;
    bool mUnregistered            = false;
    bool mRegisteredAgain         = false;
    bool mOnMessageReceivedCalled = false;
};

// Verify UMH that unregisters on receive is re-registered on encryption mismatch.
TEST_F(TestExchangeMgr, CheckUmhEncryptionMismatchCleanup)
{
    CHIP_ERROR err;

    MockUHTempUnregister mockUH(GetExchangeManager());
    err = GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1, &mockUH);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    MockAppDelegate mockSolicitedAppDelegate;
    ExchangeContext * ec1 = NewExchangeToBob(&mockSolicitedAppDelegate);
    ASSERT_NE(ec1, nullptr);

    EXPECT_SUCCESS(ec1->SendMessage(Protocols::BDX::Id, kMsgType_TEST1,
                                    System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize),
                                    SendFlags(Messaging::SendMessageFlags::kNoAutoRequestAck)));

    DrainAndServiceIO();

    EXPECT_TRUE(mockUH.mUnregistered);
    EXPECT_TRUE(mockUH.mRegisteredAgain);

    if (mockUH.mRegisteredAgain)
    {
        Messaging::UnsolicitedMessageHandler * removedHandler = nullptr;
        err = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::BDX::Id, kMsgType_TEST1, &removedHandler);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_EQ(removedHandler, &mockUH);
    }
}

} // namespace
