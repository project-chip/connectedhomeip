/*
 *
 *    Copyright (c) 2020-2025 Project CHIP Authors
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
 *      This file implements unit tests for the TcpTransport implementation.
 */

#include "NetworkTestHelpers.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <utility>

#include <pw_unit_test/framework.h>

#include <crypto/RandUtils.h>
#include <inet/InetFaultInjection.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/CHIPEncoding.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/UnitTestUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <system/SystemLayer.h>
#include <transport/TransportMgr.h>
#if INET_CONFIG_ENABLE_TCP_ENDPOINT
#include <transport/raw/TCP.h>
#endif // INET_CONFIG_ENABLE_TCP_ENDPOINT
#include <transport/raw/tests/TCPBaseTestAccess.h>

using namespace chip;
using namespace chip::Testing;
using namespace chip::Inet;
using namespace chip::Transport;

namespace {

constexpr size_t kMaxTcpActiveConnectionCount = 4;
constexpr size_t kMaxTcpPendingPackets        = 4;
constexpr size_t kPacketSizeBytes             = sizeof(uint32_t);
constexpr int kMaxPortBindRetries             = 100;

using TCPImpl    = Transport::TCP<kMaxTcpActiveConnectionCount, kMaxTcpPendingPackets>;
using TestAccess = Transport::TCPBaseTestAccess<kMaxTcpActiveConnectionCount, kMaxTcpPendingPackets>;

constexpr NodeId kSourceNodeId      = 123654;
constexpr NodeId kDestinationNodeId = 111222333;
constexpr uint32_t kMessageCounter  = 18;

const char PAYLOAD[]            = "Hello!";
const char PAYLOAD_RESPONSE[]   = "Howdy!";
const char PAYLOAD_B[]          = "Yo!";
const char PAYLOAD_B_RESPONSE[] = "Hi!";
const char messageSize_TEST[]   = "\x00\x00\x00\x00";
const size_t kMaxIncoming       = 2;

#if CHIP_PROGRESS_LOGGING
char const * PeerAddrString(const Transport::PeerAddress & addr)
{
    static char sBuffer[Transport::PeerAddress::kMaxToStringSize];
    addr.ToString(sBuffer, sizeof(sBuffer));
    return sBuffer;
}
#endif

uint16_t GetRandomPort()
{
    return static_cast<uint16_t>(CHIP_PORT + chip::Crypto::GetRandU16() % 1000);
}

// Helper function to retry port setup with different random ports on EADDRINUSE.
// This can happen when ports are in TIME_WAIT state from running test repeatedly.
CHIP_ERROR RetryPortSetup(uint16_t & outPort, std::function<CHIP_ERROR(uint16_t)> setupFn)
{
    CHIP_ERROR err;
    for (int retryCount = 0; retryCount < kMaxPortBindRetries; retryCount++)
    {
        uint16_t port = GetRandomPort();

        err = setupFn(port);
        if (err == CHIP_ERROR_POSIX(EADDRINUSE))
        {
            ChipLogProgress(Test, "RetryPortSetup: Port %u is in use", port);
            continue;
        }

        outPort = (err == CHIP_NO_ERROR) ? port : 0;
        return err;
    }
    ChipLogError(Test, "RetryPortSetup: Failed to find a free port after %d retries, giving up", kMaxPortBindRetries);
    return err;
}

// A deterministic TCPEndPoint test implementation whose ConnectImpl completes
// the connection synchronously inside Connect(), exercising the path where a
// newly allocated endpoint invokes OnConnectComplete before Connect() returns.
class SyncConnectTCPEndPoint : public Inet::TCPEndPoint
{
public:
    using EndPoint = Inet::TCPEndPoint;

    explicit SyncConnectTCPEndPoint(Inet::EndPointManager<Inet::TCPEndPoint> & endPointManager) : Inet::TCPEndPoint(endPointManager)
    {}

    CHIP_ERROR GetPeerInfo(IPAddress * retAddr, uint16_t * retPort) const override
    {
        *retAddr = mPeerAddr;
        *retPort = mPeerPort;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetLocalInfo(IPAddress * retAddr, uint16_t * retPort) const override
    {
        *retAddr = mPeerAddr;
        *retPort = mPeerPort;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetInterfaceId(InterfaceId * retInterface) override
    {
        *retInterface = mIntfId;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR EnableNoDelay() override { return CHIP_NO_ERROR; }
    CHIP_ERROR EnableKeepAlive(uint16_t interval, uint16_t timeoutCount) override { return CHIP_NO_ERROR; }
    CHIP_ERROR DisableKeepAlive() override { return CHIP_NO_ERROR; }
    CHIP_ERROR AckReceive(size_t len) override { return CHIP_NO_ERROR; }
#if INET_CONFIG_OVERRIDE_SYSTEM_TCP_USER_TIMEOUT
    void TCPUserTimeoutHandler() override {}
#endif

private:
    CHIP_ERROR BindImpl(IPAddressType addrType, const IPAddress & addr, uint16_t port, bool reuseAddr) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR ListenImpl(uint16_t backlog) override { return CHIP_NO_ERROR; }
    CHIP_ERROR ConnectImpl(const IPAddress & addr, uint16_t port, InterfaceId intfId) override
    {
        mPeerAddr = addr;
        mPeerPort = port;
        mIntfId   = intfId;
        mState    = State::kConnecting;
        HandleConnectComplete(CHIP_NO_ERROR);
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SendQueuedImpl(bool queueWasEmpty) override { return CHIP_NO_ERROR; }
    CHIP_ERROR SetUserTimeoutImpl(uint32_t userTimeoutMillis) override { return CHIP_NO_ERROR; }
    CHIP_ERROR DriveSendingImpl() override { return CHIP_NO_ERROR; }
    void HandleConnectCompleteImpl() override {}
    void DoCloseImpl(CHIP_ERROR err, State oldState) override {}

    IPAddress mPeerAddr = IPAddress::Any;
    uint16_t mPeerPort  = 0;
    InterfaceId mIntfId = InterfaceId::Null();
};

#if INET_CONFIG_ENABLE_IPV4
class ConfigurableBindTCPEndPoint : public SyncConnectTCPEndPoint
{
public:
    using EndPoint = Inet::TCPEndPoint;

    explicit ConfigurableBindTCPEndPoint(EndPointManager<TCPEndPoint> & endPointManager);
    ~ConfigurableBindTCPEndPoint() override;

private:
    CHIP_ERROR BindImpl(IPAddressType addrType, const IPAddress &, uint16_t, bool) override;
};

class FakeTCPEndPointManager : public Inet::EndPointManagerImplPool<ConfigurableBindTCPEndPoint>
{
public:
    CHIP_ERROR mIPv6BindError = CHIP_NO_ERROR;
    CHIP_ERROR mIPv4BindError = CHIP_NO_ERROR;
    size_t mActiveEndPoints   = 0;

    size_t ActiveEndPointCount() const { return mActiveEndPoints; }
};

ConfigurableBindTCPEndPoint::ConfigurableBindTCPEndPoint(EndPointManager<TCPEndPoint> & endPointManager) :
    SyncConnectTCPEndPoint(endPointManager)
{
    static_cast<FakeTCPEndPointManager &>(GetEndPointManager()).mActiveEndPoints++;
}

ConfigurableBindTCPEndPoint::~ConfigurableBindTCPEndPoint()
{
    static_cast<FakeTCPEndPointManager &>(GetEndPointManager()).mActiveEndPoints--;
}

CHIP_ERROR ConfigurableBindTCPEndPoint::BindImpl(IPAddressType addrType, const IPAddress &, uint16_t, bool)
{
    auto & manager = static_cast<FakeTCPEndPointManager &>(GetEndPointManager());
    if (addrType == IPAddressType::kIPv6)
    {
        return manager.mIPv6BindError;
    }
    if (addrType == IPAddressType::kIPv4)
    {
        return manager.mIPv4BindError;
    }
    return CHIP_NO_ERROR;
}
#endif // INET_CONFIG_ENABLE_IPV4

class MockTransportMgrDelegate : public chip::TransportMgrDelegate
{
public:
    ActiveTCPConnectionHandle refHolder;
    ActiveTCPConnectionHandle incoming[kMaxIncoming];
    ActiveTCPConnectionHandle activeTCPConnState;

    using MessageReceivedCallback =
        std::function<CHIP_ERROR(const uint8_t * message, size_t length, int count, ActiveTCPConnectionHandle & conn, void * data)>;

    MockTransportMgrDelegate(IOContext * inContext) : mIOContext(inContext), mCallback(nullptr), mCallbackData(nullptr) {}
    ~MockTransportMgrDelegate() override {}

    void SetCallback(MessageReceivedCallback callback = nullptr, void * callback_data = nullptr)
    {
        mCallback     = callback;
        mCallbackData = callback_data;
    }

    void OnMessageReceived(const Transport::PeerAddress & source, System::PacketBufferHandle && msgBuf,
                           Transport::MessageTransportContext * transCtxt = nullptr) override
    {
        PacketHeader packetHeader;

        EXPECT_EQ(packetHeader.DecodeAndConsume(msgBuf), CHIP_NO_ERROR);

        ActiveTCPConnectionHandle connection;
        if (transCtxt)
        {
            // Store a reference to the connection so it's not auto-disconnected
            ActiveTCPConnectionHandle * available = nullptr;
            for (size_t i = 0; i < kMaxIncoming; i++)
            {
                if (incoming[i] == transCtxt->conn)
                {
                    available = &incoming[i];
                    break;
                }
                if (incoming[i].IsNull())
                {
                    available = &incoming[i];
                }
            }
            ASSERT_NE(available, nullptr);

            *available = transCtxt->conn;
            connection = *available;
        }

        if (mCallback)
        {
            EXPECT_EQ(mCallback(msgBuf->Start(), msgBuf->DataLength(), mReceiveHandlerCallCount, connection, mCallbackData),
                      CHIP_NO_ERROR);
        }

        ChipLogProgress(Test, "Message Receive Handler called");

        mReceiveHandlerCallCount++;
    }

    void HandleConnectionAttemptComplete(ActiveTCPConnectionHandle & conn, CHIP_ERROR conErr) override
    {
        EXPECT_TRUE(conn);
        if (mExpectedOutConnHandle != nullptr)
        {
            EXPECT_EQ(*mExpectedOutConnHandle, conn);
        }
        ChipLogProgress(Test, "HandleConnectionAttemptComplete called: %p %s (%" CHIP_ERROR_FORMAT ")", &*conn,
                        PeerAddrString(conn->mPeerAddr), conErr.Format());
        mHandleConnectionCompleteCalled = &*conn;
        mHandleConnectionCompleteError  = conErr;
    }

    void HandleConnectionReceived(ActiveTCPConnectionState & conn) override
    {
        ChipLogProgress(Test, "HandleConnectionReceived called: %p %s", &conn, PeerAddrString(conn.mPeerAddr));
        mHandleConnectionReceivedCalled = &conn;

        // Sanity check: incoming connection handle should be different to any active outgoing connection
        if (activeTCPConnState)
        {
            EXPECT_NE(&conn, &*activeTCPConnState);
        }
        if (refHolder)
        {
            EXPECT_NE(&conn, &*refHolder);
        }
    }

    void HandleConnectionClosed(ActiveTCPConnectionState & conn, CHIP_ERROR conErr) override
    {
        ChipLogProgress(Test, "HandleConnectionClosed called: %p %s (%" CHIP_ERROR_FORMAT ")", &conn,
                        PeerAddrString(conn.mPeerAddr), conErr.Format());
        mHandleConnectionCloseCalled = &conn;
    }

    CHIP_ERROR InitializeMessageTest(TCPImpl & tcp, const IPAddress & addr, uint16_t & outPort)
    {
        ReturnErrorOnFailure(RetryPortSetup(outPort, [&](uint16_t port) {
            return tcp.Init(Transport::TcpListenParameters(mIOContext->GetTCPEndPointManager())
                                .SetAddressType(addr.Type())
                                .SetListenPort(port));
        }));

        mTransportMgrBase.SetSessionManager(this);
        EXPECT_SUCCESS(mTransportMgrBase.Init(&tcp));

        mReceiveHandlerCallCount        = 0;
        mHandleConnectionCompleteCalled = nullptr;
        mHandleConnectionCompleteError  = CHIP_NO_ERROR;
        mHandleConnectionCloseCalled    = nullptr;
        mHandleConnectionReceivedCalled = nullptr;
        mExpectedOutConnHandle          = nullptr;

        return CHIP_NO_ERROR;
    }

    template <size_t N>
    CHIP_ERROR BufferWithHeader(uint32_t messageCounter, chip::System::PacketBufferHandle & buffer, const char (&payload)[N])
    {
        buffer = chip::System::PacketBufferHandle::NewWithData(payload, N * sizeof(char));
        VerifyOrReturnError(!buffer.IsNull(), CHIP_ERROR_NO_MEMORY);

        PacketHeader header;
        header.SetSourceNodeId(kSourceNodeId).SetDestinationNodeId(kDestinationNodeId).SetMessageCounter(messageCounter);

        return header.EncodeBeforeData(buffer);
    }

    void SingleMessageTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        SetCallback([](const uint8_t * message, size_t length, int count, ActiveTCPConnectionHandle & conn, void * data) {
            return memcmp(message, PAYLOAD, length) == 0 ? CHIP_NO_ERROR : CHIP_ERROR_INCORRECT_STATE;
        });

        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, refHolder);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(refHolder);

        // Should be able to send a message to itself by just calling send.
        chip::System::PacketBufferHandle buffer;
        err = BufferWithHeader(kMessageCounter, buffer, PAYLOAD);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        err = tcp.SendMessage(Transport::PeerAddress::TCP(addr, port), std::move(buffer));
        EXPECT_EQ(err, CHIP_NO_ERROR);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mReceiveHandlerCallCount != 0; });
        EXPECT_EQ(mReceiveHandlerCallCount, 1);

        SetCallback(nullptr);
    }

    void MultipleConnectionTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        ActiveTCPConnectionHandle firstConnection;
        ActiveTCPConnectionHandle secondConnection;
        bool firstMessageReceived   = false;
        bool firstResponseReceived  = false;
        bool secondMessageReceived  = false;
        bool secondResponseReceived = false;
        SetCallback(
            [&](const uint8_t * message, size_t length, int count, ActiveTCPConnectionHandle & conn, void * data) -> CHIP_ERROR {
                if (memcmp(message, PAYLOAD, length) == 0)
                {
                    firstMessageReceived = true;

                    chip::System::PacketBufferHandle firstResponse;
                    ReturnErrorOnFailure(BufferWithHeader(kMessageCounter + 2, firstResponse, PAYLOAD_RESPONSE));

                    // First message, respond with first response
                    ReturnErrorOnFailure(tcp.SendMessage(conn, std::move(firstResponse)));
                }
                else if (memcmp(message, PAYLOAD_RESPONSE, length) == 0)
                {
                    firstResponseReceived = true;
                    VerifyOrReturnError(conn == firstConnection, CHIP_ERROR_INCORRECT_STATE);
                }
                else if (memcmp(message, PAYLOAD_B, length) == 0)
                {
                    secondMessageReceived = true;

                    chip::System::PacketBufferHandle secondResponse;
                    ReturnErrorOnFailure(BufferWithHeader(kMessageCounter + 3, secondResponse, PAYLOAD_B_RESPONSE));

                    // Second message, respond with second response
                    ReturnErrorOnFailure(tcp.SendMessage(conn, std::move(secondResponse)));
                }
                else if (memcmp(message, PAYLOAD_B_RESPONSE, length) == 0)
                {
                    secondResponseReceived = true;
                    VerifyOrReturnValue(conn == secondConnection, CHIP_ERROR_INCORRECT_STATE);
                }
                else
                {
                    return CHIP_ERROR_INCORRECT_STATE;
                }
                return CHIP_NO_ERROR;
            });

        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, firstConnection);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(firstConnection);

        // Send the first message with expectation it is against first connection
        {
            chip::System::PacketBufferHandle firstMessage;
            err = BufferWithHeader(kMessageCounter, firstMessage, PAYLOAD);
            EXPECT_EQ(err, CHIP_NO_ERROR);
            err = tcp.SendMessage(Transport::PeerAddress::TCP(addr, port), std::move(firstMessage));
            EXPECT_EQ(err, CHIP_NO_ERROR);
        }

        err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, secondConnection);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(secondConnection);

        // Send the second message with the expectation it is against the second connection
        // (the only way this works is if these 2 are the same connection, keyed off of PeerAddress
        // as otherwise it would be unreasonable to expect correct mapping from SendMessage call)
        {
            chip::System::PacketBufferHandle secondMessage;
            err = BufferWithHeader(kMessageCounter + 1, secondMessage, PAYLOAD_B);
            EXPECT_EQ(err, CHIP_NO_ERROR);
            err = tcp.SendMessage(Transport::PeerAddress::TCP(addr, port), std::move(secondMessage));
            EXPECT_EQ(err, CHIP_NO_ERROR);
        }

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(10), [this]() { return mReceiveHandlerCallCount >= 4; });

        EXPECT_TRUE(firstMessageReceived);
        EXPECT_TRUE(firstResponseReceived);
        EXPECT_TRUE(secondMessageReceived);
        EXPECT_TRUE(secondResponseReceived);

        SetCallback(nullptr);
    }

    void ConnectTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        // Connect and wait for seeing active connection
        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, activeTCPConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(activeTCPConnState);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [&tcp]() { return tcp.HasActiveConnections(); });
        EXPECT_EQ(tcp.HasActiveConnections(), true);
    }

    void HandleConnectCompleteCbCalledTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        // Connect and wait for seeing active connection and connection complete
        // handler being called. Verify outPeerConnState (activeTCPConnState) is
        // already populated at the moment HandleConnectionAttemptComplete fires
        // (including when connect() completes synchronously).
        mExpectedOutConnHandle = &activeTCPConnState;
        CHIP_ERROR err         = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, activeTCPConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(activeTCPConnState);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionCompleteCalled; });
        EXPECT_EQ(mHandleConnectionCompleteCalled, &*activeTCPConnState);

        // Reusing the already-connected TCP connection must populate refHolder and invoke
        // HandleConnectionAttemptComplete synchronously before TCPConnect returns.
        mHandleConnectionCompleteCalled = nullptr;
        mExpectedOutConnHandle          = &refHolder;
        err                             = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, refHolder);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_EQ(refHolder, activeTCPConnState);
        EXPECT_EQ(mHandleConnectionCompleteCalled, &*refHolder);
        mExpectedOutConnHandle = nullptr;

        // Also verify the path where a newly allocated endpoint invokes OnConnectComplete
        // synchronously from inside endPoint->Connect(): outPeerConnState (syncConnState)
        // must already be populated when HandleConnectionAttemptComplete fires.
        Inet::EndPointManagerImplPool<SyncConnectTCPEndPoint> syncEndPointManager;
        ASSERT_SUCCESS(syncEndPointManager.Init(mIOContext->GetSystemLayer()));

        TCPImpl syncTcp;
        ASSERT_SUCCESS(syncTcp.Init(Transport::TcpListenParameters(&syncEndPointManager)
                                        .SetAddressType(addr.Type())
                                        .SetListenPort(port)
                                        .SetServerListenEnabled(false)));

        TransportMgrBase syncTransportMgr;
        syncTransportMgr.SetSessionManager(this);
        ASSERT_SUCCESS(syncTransportMgr.Init(&syncTcp));

        ActiveTCPConnectionHandle syncConnState;
        mHandleConnectionCompleteCalled = nullptr;
        mExpectedOutConnHandle          = &syncConnState;
        err                             = syncTcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, syncConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(syncConnState);
        EXPECT_EQ(mHandleConnectionCompleteCalled, &*syncConnState);
        mExpectedOutConnHandle = nullptr;

        syncConnState.Release();
        syncTcp.Close();
        syncEndPointManager.Shutdown();
    }

    void HandleConnectCloseCbCalledTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        // Connect and wait for seeing active connection and connection complete
        // handler being called.
        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, activeTCPConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(activeTCPConnState);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionCompleteCalled; });
        EXPECT_EQ(mHandleConnectionCompleteCalled, &*activeTCPConnState);

        // Wait for the HandleConnectionReceived callback, otherwise we can't be sure the connection
        // was actually accepted by the server. If we close the client connection too quickly, the
        // connection may not be returned by accept() at all, or (on Darwin) may be returned as
        // valid socket but with saLen == 0.
        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionReceivedCalled; });
        EXPECT_NE(mHandleConnectionReceivedCalled, nullptr);

        activeTCPConnState.Release(); // close the client-side connection
        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [&tcp]() { return !tcp.HasActiveConnections(); });
        EXPECT_EQ(mHandleConnectionCloseCalled, mHandleConnectionReceivedCalled);
    }

    void HandleConnectCloseCbCalledWithFailureTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        // Connect and wait for seeing active connection and connection complete
        // handler being called.
        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, activeTCPConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(activeTCPConnState);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionCompleteCalled; });
        EXPECT_EQ(mHandleConnectionCompleteCalled, &*activeTCPConnState);

        activeTCPConnState.Release();
        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [&tcp]() { return !tcp.HasActiveConnections(); });
        EXPECT_EQ(mHandleConnectionCloseCalled, nullptr);
    }

    void HandleConnLateFailureTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        TCPBase::sForceFailureInDoHandleIncomingConnection = true;

        // Connect and wait for seeing active connection and connection complete
        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, activeTCPConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_TRUE(activeTCPConnState);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionCompleteCalled; });
        EXPECT_EQ(mHandleConnectionCompleteCalled, &*activeTCPConnState);

        // Wait for client to receive close callback (server endpoint destroyed and closed socket)
        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionCloseCalled; });
        EXPECT_EQ(mHandleConnectionCloseCalled, &*activeTCPConnState);

        TCPBase::sForceFailureInDoHandleIncomingConnection = false;
    }

#if CHIP_WITH_NLFAULTINJECTION
    void PendingSendFailureFailsConnectAttemptTest(TCPImpl & tcp, const IPAddress & addr, uint16_t port)
    {
        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, port), nullptr, activeTCPConnState);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        ASSERT_TRUE(activeTCPConnState);
        ASSERT_TRUE(activeTCPConnState->IsConnecting());

        System::PacketBufferHandle buffer;
        EXPECT_SUCCESS(BufferWithHeader(1, buffer, PAYLOAD));
        auto & faultManager = Inet::FaultInjection::GetManager();
        faultManager.FailAtFault(Inet::FaultInjection::kFault_Send, 0, 1);
        EXPECT_SUCCESS(tcp.SendMessage(activeTCPConnState, std::move(buffer)));

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [this]() { return mHandleConnectionCompleteCalled; });
        EXPECT_EQ(faultManager.GetFaultRecords()[Inet::FaultInjection::kFault_Send].mNumCallsToFail, 0u);
        faultManager.ResetFaultConfigurations();

        EXPECT_EQ(mHandleConnectionCompleteCalled, &*activeTCPConnState);
        EXPECT_NE(mHandleConnectionCompleteError, CHIP_NO_ERROR);
        EXPECT_EQ(mHandleConnectionCloseCalled, nullptr);
    }
#endif // CHIP_WITH_NLFAULTINJECTION

    void DisconnectTest(TCPImpl & tcp)
    {
        // Disconnect and wait for seeing peer close
        activeTCPConnState.Release();
        refHolder.Release();
        for (size_t i = 0; i < kMaxIncoming; i++)
        {
            incoming[i].Release();
        }
        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(5), [&tcp]() { return !tcp.HasActiveConnections(); });
        EXPECT_EQ(tcp.HasActiveConnections(), false);
    }

    using OnTCPConnectionReceivedCallback = void (*)(void * context, ActiveTCPConnectionState * conn);

    using OnTCPConnectionCompleteCallback = void (*)(void * context, ActiveTCPConnectionState * conn, CHIP_ERROR conErr);

    using OnTCPConnectionClosedCallback = void (*)(void * context, ActiveTCPConnectionState * conn, CHIP_ERROR conErr);

    void SetConnectionCallbacks(OnTCPConnectionCompleteCallback connCompleteCb, OnTCPConnectionClosedCallback connClosedCb,
                                OnTCPConnectionReceivedCallback connReceivedCb)
    {
        mConnCompleteCb = connCompleteCb;
        mConnClosedCb   = connClosedCb;
        mConnReceivedCb = connReceivedCb;
    }

    int mReceiveHandlerCallCount                       = 0;
    void * mHandleConnectionCompleteCalled             = nullptr;
    CHIP_ERROR mHandleConnectionCompleteError          = CHIP_NO_ERROR;
    void * mHandleConnectionCloseCalled                = nullptr;
    void * mHandleConnectionReceivedCalled             = nullptr;
    ActiveTCPConnectionHandle * mExpectedOutConnHandle = nullptr;

private:
    IOContext * mIOContext;
    MessageReceivedCallback mCallback;
    void * mCallbackData;
    TransportMgrBase mTransportMgrBase;
    OnTCPConnectionCompleteCallback mConnCompleteCb = nullptr;
    OnTCPConnectionClosedCallback mConnClosedCb     = nullptr;
    OnTCPConnectionReceivedCallback mConnReceivedCb = nullptr;
};

// Generates a packet buffer or a chain of packet buffers for a single message.
struct TestData
{
    // `sizes[]` is a zero-terminated sequence of packet buffer sizes.
    // If total length supplied is not large enough for at least the PacketHeader and length field,
    // the last buffer will be made larger.
    TestData() : mPayload(nullptr), mTotalLength(0), mMessageLength(0), mMessageOffset(0) {}
    ~TestData() { Free(); }
    bool Init(const uint32_t sizes[]);
    void Free();
    bool IsValid() { return !mHandle.IsNull() && (mPayload != nullptr); }

    chip::System::PacketBufferHandle mHandle;
    uint8_t * mPayload;
    size_t mTotalLength;
    size_t mMessageLength;
    size_t mMessageOffset;
};

bool TestData::Init(const uint32_t sizes[])
{
    Free();

    PacketHeader header;
    header.SetSourceNodeId(kSourceNodeId).SetDestinationNodeId(kDestinationNodeId).SetMessageCounter(kMessageCounter);
    const size_t headerLength = header.EncodeSizeBytes();

    // Determine the total length.
    mTotalLength    = 0;
    int bufferCount = 0;
    for (; sizes[bufferCount] != 0; ++bufferCount)
    {
        mTotalLength += sizes[bufferCount];
    }
    --bufferCount;
    uint32_t additionalLength = 0;
    if (headerLength + kPacketSizeBytes > mTotalLength)
    {
        additionalLength = static_cast<uint32_t>((headerLength + kPacketSizeBytes) - mTotalLength);
        mTotalLength += additionalLength;
    }
    if (mTotalLength > UINT32_MAX)
    {
        return false;
    }
    uint32_t messageLength = static_cast<uint32_t>(mTotalLength - kPacketSizeBytes);

    // Build the test payload.
    uint8_t * payload = static_cast<uint8_t *>(chip::Platform::MemoryCalloc(1, mTotalLength));
    if (payload == nullptr)
    {
        return false;
    }
    chip::Encoding::LittleEndian::Put32(payload, messageLength);
    uint16_t headerSize;
    CHIP_ERROR err = header.Encode(payload + kPacketSizeBytes, messageLength, &headerSize);
    if (err != CHIP_NO_ERROR)
    {
        return false;
    }
    mMessageLength = messageLength - headerSize;
    mMessageOffset = kPacketSizeBytes + headerSize;
    // Fill the rest of the payload with a recognizable pattern.
    for (size_t i = mMessageOffset; i < mTotalLength; ++i)
    {
        payload[i] = static_cast<uint8_t>(i);
    }
    // When we get the message back, the header will have been removed.

    // Allocate the buffer chain.
    System::PacketBufferHandle head = chip::System::PacketBufferHandle::New(sizes[0], 0 /* reserve */);
    for (int i = 1; i <= bufferCount; ++i)
    {
        size_t size = sizes[i];
        if (i == bufferCount)
        {
            size = size + additionalLength;
        }
        chip::System::PacketBufferHandle buffer = chip::System::PacketBufferHandle::New(size, 0 /* reserve */);
        if (buffer.IsNull())
        {
            return false;
        }
        head.AddToEnd(std::move(buffer));
    }

    // Write the test payload to the buffer chain.
    System::PacketBufferHandle iterator = head.Retain();
    uint8_t * writePayload              = payload;
    size_t writeLength                  = mTotalLength;
    while (writeLength > 0)
    {
        if (iterator.IsNull())
        {
            return false;
        }
        size_t lAvailableLengthInCurrentBuf = iterator->AvailableDataLength();
        size_t lToWriteToCurrentBuf         = lAvailableLengthInCurrentBuf;
        if (writeLength < lToWriteToCurrentBuf)
        {
            lToWriteToCurrentBuf = writeLength;
        }
        if (lToWriteToCurrentBuf != 0)
        {
            memcpy(iterator->Start(), writePayload, lToWriteToCurrentBuf);
            iterator->SetDataLength(iterator->DataLength() + lToWriteToCurrentBuf, head);
            writePayload += lToWriteToCurrentBuf;
            writeLength -= lToWriteToCurrentBuf;
        }
        iterator.Advance();
    }

    mHandle  = std::move(head);
    mPayload = payload;
    return true;
}

void TestData::Free()
{
    chip::Platform::MemoryFree(mPayload);
    mPayload       = nullptr;
    mHandle        = nullptr;
    mTotalLength   = 0;
    mMessageLength = 0;
    mMessageOffset = 0;
}

class TestTCP : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        TCPEndPoint::sForceEarlyFailureIncomingConnection  = false;
        TCPBase::sForceFailureInDoHandleIncomingConnection = false;
        if (mIOContext == nullptr)
        {
            mIOContext = new IOContext();
            ASSERT_NE(mIOContext, nullptr);
        }
        ASSERT_EQ(mIOContext->Init(), CHIP_NO_ERROR);
    }
    static void TearDownTestSuite()
    {
        if (mIOContext != nullptr)
        {
            mIOContext->Shutdown();
            delete mIOContext;
            mIOContext = nullptr;
        }
    }

protected:
    static IOContext * mIOContext;

    /////////////////////////// Init test
    void CheckSimpleInitTest(IPAddressType type)
    {
        TCPImpl tcp;
        uint16_t chosenPort;
        ASSERT_SUCCESS(RetryPortSetup(chosenPort, [&](uint16_t port) {
            return tcp.Init(
                Transport::TcpListenParameters(mIOContext->GetTCPEndPointManager()).SetAddressType(type).SetListenPort(port));
        }));
    }

    /////////////////////////// Messaging test
    void CheckMessageTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.SingleMessageTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

    void CheckMultipleConnectionTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.MultipleConnectionTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

    void ConnectToSelfTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.ConnectTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

    void ConnectSendMessageThenCloseTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.ConnectTest(tcp, addr, port);
        gMockTransportMgrDelegate.SingleMessageTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

    void HandleConnCompleteTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.HandleConnectCompleteCbCalledTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

    void HandleConnCloseTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.HandleConnectCloseCbCalledTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

    void HandleConnEarlyFailureTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));

        TCPEndPoint::sForceEarlyFailureIncomingConnection = true;

        gMockTransportMgrDelegate.HandleConnectCloseCbCalledWithFailureTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);

        TCPEndPoint::sForceEarlyFailureIncomingConnection = false;
    }

    void HandleConnLateFailureTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.HandleConnLateFailureTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }

#if CHIP_WITH_NLFAULTINJECTION
    void PendingSendFailureFailsConnectAttemptTest(const IPAddress & addr)
    {
        TCPImpl tcp;
        uint16_t port;
        MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
        ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
        gMockTransportMgrDelegate.PendingSendFailureFailsConnectAttemptTest(tcp, addr, port);
        gMockTransportMgrDelegate.DisconnectTest(tcp);
    }
#endif // CHIP_WITH_NLFAULTINJECTION

    // Callback used by CheckProcessReceivedBuffer.
    static CHIP_ERROR TestDataCallbackCheck(const uint8_t * message, size_t length, int count,
                                            ActiveTCPConnectionHandle & connection, void * data)
    {
        if (data == nullptr)
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        TestData * currentData = static_cast<TestData *>(data) + count;
        if (currentData->mPayload == nullptr)
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        if (currentData->mMessageLength != length)
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        if (memcmp(currentData->mPayload + currentData->mMessageOffset, message, length) != 0)
        {
            return CHIP_ERROR_INCORRECT_STATE;
        }
        return CHIP_NO_ERROR;
    }
};

IOContext * TestTCP::mIOContext = nullptr;

#if INET_CONFIG_ENABLE_IPV4
TEST_F(TestTCP, CheckSimpleInitTest4)
{
    CheckSimpleInitTest(IPAddressType::kIPv4);
}

TEST_F(TestTCP, CheckMessageTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    CheckMessageTest(addr);
}

TEST_F(TestTCP, CheckMultipleConnectionTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    CheckMultipleConnectionTest(addr);
}
#endif

TEST_F(TestTCP, CheckSimpleInitTest6)
{
    CheckSimpleInitTest(IPAddressType::kIPv6);
}

TEST_F(TestTCP, InitializeAsTCPClient)
{
    TCPImpl tcp;
    auto tcpListenParams = Transport::TcpListenParameters(mIOContext->GetTCPEndPointManager());

    uint16_t chosenPort;
    ASSERT_SUCCESS(RetryPortSetup(chosenPort, [&](uint16_t port) {
        return tcp.Init(tcpListenParams.SetAddressType(IPAddressType::kIPv6).SetListenPort(port).SetServerListenEnabled(false));
    }));

    bool isServerEnabled = tcpListenParams.IsServerListenEnabled();
    EXPECT_EQ(isServerEnabled, false);
}

TEST_F(TestTCP, InitializeAsTCPClientServer)
{
    TCPImpl tcp;
    auto tcpListenParams = Transport::TcpListenParameters(mIOContext->GetTCPEndPointManager());

    uint16_t chosenPort;
    ASSERT_SUCCESS(RetryPortSetup(chosenPort, [&](uint16_t port) {
        return tcp.Init(tcpListenParams.SetAddressType(IPAddressType::kIPv6).SetListenPort(port));
    }));

    bool isServerEnabled = tcpListenParams.IsServerListenEnabled();
    EXPECT_EQ(isServerEnabled, true);
}

TEST_F(TestTCP, CheckMessageTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    CheckMessageTest(addr);
}

TEST_F(TestTCP, CheckMultipleConnectionTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    CheckMultipleConnectionTest(addr);
}

#if INET_CONFIG_ENABLE_IPV4
TEST_F(TestTCP, ConnectToSelfTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    ConnectToSelfTest(addr);
}

TEST_F(TestTCP, ConnectSendMessageThenCloseTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    ConnectSendMessageThenCloseTest(addr);
}

TEST_F(TestTCP, HandleConnCompleteCalledTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    HandleConnCompleteTest(addr);
}

TEST_F(TestTCP, HandleConnCloseCalledTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    HandleConnCloseTest(addr);
}

TEST_F(TestTCP, HandleConnEarlyFailureTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    HandleConnEarlyFailureTest(addr);
}

TEST_F(TestTCP, HandleConnLateFailureTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    HandleConnLateFailureTest(addr);
}

#if CHIP_WITH_NLFAULTINJECTION
TEST_F(TestTCP, PendingSendFailureFailsConnectAttemptTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    PendingSendFailureFailsConnectAttemptTest(addr);
}
#endif // CHIP_WITH_NLFAULTINJECTION
#endif // INET_CONFIG_ENABLE_IPV4

TEST_F(TestTCP, ConnectSendMessageThenCloseTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    ConnectSendMessageThenCloseTest(addr);
}

TEST_F(TestTCP, HandleConnCompleteCalledTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    HandleConnCompleteTest(addr);
}

TEST_F(TestTCP, HandleConnCloseCalledTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    HandleConnCloseTest(addr);
}

TEST_F(TestTCP, HandleConnEarlyFailureTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    HandleConnEarlyFailureTest(addr);
}

TEST_F(TestTCP, HandleConnLateFailureTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    HandleConnLateFailureTest(addr);
}

#if CHIP_WITH_NLFAULTINJECTION
TEST_F(TestTCP, PendingSendFailureFailsConnectAttemptTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    PendingSendFailureFailsConnectAttemptTest(addr);
}
#endif // CHIP_WITH_NLFAULTINJECTION

TEST_F(TestTCP, CheckTCPEndpointAfterCloseTest)
{
    TCPImpl tcp;

    IPAddress addr;
    IPAddress::FromString("::1", addr);

    uint16_t port;
    MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
    ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));
    gMockTransportMgrDelegate.ConnectTest(tcp, addr, port);

    Transport::PeerAddress lPeerAddress = Transport::PeerAddress::TCP(addr, port);
    auto state                          = TestAccess::FindActiveConnection(tcp, lPeerAddress);
    ASSERT_TRUE(state);
    TCPEndPointHandle lEndPoint = TestAccess::GetEndpoint(state);
    ASSERT_TRUE(lEndPoint);

    // Call Close and check the TCPEndpoint
    tcp.Close();
    lEndPoint = TestAccess::GetEndpoint(state);
    ASSERT_TRUE(lEndPoint.IsNull());
}

TEST_F(TestTCP, CheckProcessReceivedBuffer)
{
    TCPImpl tcp;

    IPAddress addr;
    IPAddress::FromString("::1", addr);

    uint16_t port;
    MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
    ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));

    // Send a packet to get TCP going, so that we can find a TCPEndPoint to pass to ProcessReceivedBuffer.
    // (The current TCPEndPoint implementation is not effectively mockable.)
    gMockTransportMgrDelegate.SingleMessageTest(tcp, addr, port);

    Transport::PeerAddress lPeerAddress = Transport::PeerAddress::TCP(addr, port);
    auto state                          = TestAccess::FindActiveConnection(tcp, lPeerAddress);
    ASSERT_TRUE(state);
    TCPEndPointHandle lEndPoint = TestAccess::GetEndpoint(state);
    ASSERT_TRUE(lEndPoint);

    CHIP_ERROR err = CHIP_NO_ERROR;
    TestData testData[2];
    gMockTransportMgrDelegate.SetCallback(TestDataCallbackCheck, testData);

    // Test a single packet buffer with zero message size - should be rejected.
    System::PacketBufferHandle buf = System::PacketBufferHandle::NewWithData(messageSize_TEST, 4);
    ASSERT_NE(&buf, nullptr);
    err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(buf));
    EXPECT_EQ(err, CHIP_ERROR_INVALID_MESSAGE_LENGTH);

    // Test a single packet buffer.
    gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
    ASSERT_TRUE(testData[0].Init((const uint32_t[]){ 111, 0 }));
    err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(testData[0].mHandle));
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 1);

    // Test a message in a chain of three packet buffers. The message length is split across buffers.
    gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
    ASSERT_TRUE(testData[0].Init((const uint32_t[]){ 1, 122, 123, 0 }));
    err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(testData[0].mHandle));
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 1);

    // Test two messages in a chain.
    gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
    ASSERT_TRUE(testData[0].Init((const uint32_t[]){ 131, 0 }));
    ASSERT_TRUE(testData[1].Init((const uint32_t[]){ 132, 0 }));
    testData[0].mHandle->AddToEnd(std::move(testData[1].mHandle));
    err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(testData[0].mHandle));
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 2);

    // Test a chain of two messages, each a chain.
    gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
    ASSERT_TRUE(testData[0].Init((const uint32_t[]){ 141, 142, 0 }));
    ASSERT_TRUE(testData[1].Init((const uint32_t[]){ 143, 144, 0 }));
    testData[0].mHandle->AddToEnd(std::move(testData[1].mHandle));
    err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(testData[0].mHandle));
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 2);

    // Test a single packet buffer that is larger than kMaxSizeWithoutReserve but not larger than
    // kMaxAllocSize. Skipped on internal-pool and LwIP standard-pool builds, where the two are asserted equal.
    if constexpr (System::PacketBuffer::kMaxAllocSize > System::PacketBuffer::kMaxSizeWithoutReserve)
    {
        gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
        ASSERT_TRUE(testData[0].Init((const uint32_t[]){ System::PacketBuffer::kMaxSizeWithoutReserve + 1, 0 }));
        err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(testData[0].mHandle));
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 1);
    }

    // Test a message that is too large to coalesce into a single packet buffer.
    gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
    gMockTransportMgrDelegate.SetCallback(TestDataCallbackCheck, &testData[1]);
    ASSERT_TRUE(testData[0].Init((const uint32_t[]){ 51, CHIP_SYSTEM_CONFIG_MAX_LARGE_BUFFER_SIZE_BYTES, 0 }));
    // Sending only the first buffer of the long chain. This should be enough to trigger the error.
    System::PacketBufferHandle head = testData[0].mHandle.PopHead();
    err                             = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(head));
    EXPECT_EQ(err, CHIP_ERROR_MESSAGE_TOO_LONG);
    EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 0);

    // The receipt of a message exceeding the allowed size should have
    // closed the connection.
    EXPECT_TRUE(TestAccess::GetEndpoint(state).IsNull());
}

TEST_F(TestTCP, RepeatedImmediateConnectFailuresDoNotExhaustEndpoints)
{
    TCPImpl tcp;
    auto tcpListenParams = Transport::TcpListenParameters(mIOContext->GetTCPEndPointManager());

    uint16_t chosenPort;
    ASSERT_SUCCESS(RetryPortSetup(chosenPort, [&](uint16_t port) {
        return tcp.Init(tcpListenParams.SetAddressType(IPAddressType::kIPv6).SetListenPort(port).SetServerListenEnabled(false));
    }));

    IPAddress addr;
    ASSERT_TRUE(IPAddress::FromString("fe80::1", addr));

    constexpr uint16_t kTestPort = 5540;
    constexpr size_t kAttempts   = kMaxTcpActiveConnectionCount * 3;

    for (size_t i = 0; i < kAttempts; ++i)
    {
        ActiveTCPConnectionHandle conn;
        CHIP_ERROR err = tcp.TCPConnect(Transport::PeerAddress::TCP(addr, kTestPort, InterfaceId::Null()), nullptr, conn);

        EXPECT_NE(err, CHIP_NO_ERROR);
        EXPECT_NE(err, CHIP_ERROR_NO_MEMORY);
        EXPECT_TRUE(conn.IsNull());
    }
}

TEST_F(TestTCP, MaxActiveConnectionsBoundary)
{
    Inet::EndPointManagerImplPool<SyncConnectTCPEndPoint> syncEndPointManager;
    ASSERT_SUCCESS(syncEndPointManager.Init(mIOContext->GetSystemLayer()));

    TCPImpl syncTcp;
    ASSERT_SUCCESS(syncTcp.Init(
        Transport::TcpListenParameters(&syncEndPointManager).SetAddressType(IPAddressType::kIPv6).SetServerListenEnabled(false)));

    MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
    TransportMgrBase syncTransportMgr;
    syncTransportMgr.SetSessionManager(&gMockTransportMgrDelegate);
    ASSERT_SUCCESS(syncTransportMgr.Init(&syncTcp));

    IPAddress addr;
    ASSERT_TRUE(IPAddress::FromString("::1", addr));

    constexpr uint16_t kBasePort = 5540;
    ActiveTCPConnectionHandle conns[kMaxTcpActiveConnectionCount];

    for (size_t i = 0; i < kMaxTcpActiveConnectionCount; ++i)
    {
        auto peerAddr  = Transport::PeerAddress::TCP(addr, static_cast<uint16_t>(kBasePort + i));
        CHIP_ERROR err = syncTcp.TCPConnect(peerAddr, nullptr, conns[i]);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_FALSE(conns[i].IsNull());
    }

    // With all active connection slots in use, the (kMaxTcpActiveConnectionCount + 1)th
    // TCPConnect must fail with CHIP_ERROR_NO_MEMORY.
    ActiveTCPConnectionHandle extraConn;
    auto extraPeerAddr = Transport::PeerAddress::TCP(addr, static_cast<uint16_t>(kBasePort + kMaxTcpActiveConnectionCount));
    EXPECT_EQ(syncTcp.TCPConnect(extraPeerAddr, nullptr, extraConn), CHIP_ERROR_NO_MEMORY);
    EXPECT_TRUE(extraConn.IsNull());

    // Releasing one active connection handle frees a slot, allowing a subsequent TCPConnect to succeed.
    conns[0].Release();
    EXPECT_EQ(syncTcp.TCPConnect(extraPeerAddr, nullptr, extraConn), CHIP_NO_ERROR);
    EXPECT_FALSE(extraConn.IsNull());

    extraConn.Release();
    for (size_t i = 0; i < kMaxTcpActiveConnectionCount; ++i)
    {
        conns[i].Release();
    }
    syncTcp.Close();
    syncEndPointManager.Shutdown();
}

TEST_F(TestTCP, ReconnectDuringHandleConnectionClosedDoesNotClobberClosingSlot)
{
    class ReconnectOnCloseDelegate : public chip::TransportMgrDelegate
    {
    public:
        void OnMessageReceived(const Transport::PeerAddress &, System::PacketBufferHandle &&,
                               Transport::MessageTransportContext *) override
        {}
        void HandleConnectionAttemptComplete(ActiveTCPConnectionHandle &, CHIP_ERROR) override {}
        void HandleConnectionReceived(ActiveTCPConnectionState &) override {}
        void HandleConnectionClosed(ActiveTCPConnectionState & conn, CHIP_ERROR) override
        {
            if (mOnClosed)
            {
                mOnClosed(conn);
            }
        }

        std::function<void(ActiveTCPConnectionState &)> mOnClosed;
    };

    Inet::EndPointManagerImplPool<SyncConnectTCPEndPoint> syncEndPointManager;
    ASSERT_SUCCESS(syncEndPointManager.Init(mIOContext->GetSystemLayer()));
    auto shutdownManager = ScopeExit([&]() { syncEndPointManager.Shutdown(); });

    TCPImpl syncTcp;
    ASSERT_SUCCESS(syncTcp.Init(
        Transport::TcpListenParameters(&syncEndPointManager).SetAddressType(IPAddressType::kIPv6).SetServerListenEnabled(false)));
    auto closeTcp = ScopeExit([&]() { syncTcp.Close(); });

    ReconnectOnCloseDelegate delegate;
    TransportMgrBase syncTransportMgr;
    syncTransportMgr.SetSessionManager(&delegate);
    ASSERT_SUCCESS(syncTransportMgr.Init(&syncTcp));

    IPAddress addr;
    ASSERT_TRUE(IPAddress::FromString("::1", addr));

    constexpr uint16_t kBasePort = 5640;

    auto sendOversizedPrefixToClose = [&](const Transport::PeerAddress & peerAddr) {
        TCPEndPointHandle endPoint;
        {
            // Scope `state` so its internal ActiveTCPConnectionHandle does not hold an extra reference
            // during ProcessReceivedBuffer -> CloseConnectionInternal -> HandleConnectionClosed.
            auto state = TestAccess::FindActiveConnection(syncTcp, const_cast<Transport::PeerAddress &>(peerAddr));
            VerifyOrReturnValue(bool(state), CHIP_ERROR_INCORRECT_STATE);
            endPoint = TestAccess::GetEndpoint(state);
        }
        uint8_t oversizedPrefix[kPacketSizeBytes];
        Encoding::LittleEndian::Put32(oversizedPrefix, static_cast<uint32_t>(System::PacketBuffer::kLargeBufMaxSizeWithoutReserve));
        System::PacketBufferHandle head = System::PacketBufferHandle::NewWithData(oversizedPrefix, sizeof(oversizedPrefix));
        VerifyOrReturnValue(!head.IsNull(), CHIP_ERROR_NO_MEMORY);
        return TestAccess::ProcessReceivedBuffer(syncTcp, endPoint, peerAddr, std::move(head));
    };

    // Case 1: Other slots are free when `conn0` closes via a raw-pointer path (ProcessReceivedBuffer).
    // Dropping the last external handle and synchronously calling TCPConnect inside HandleConnectionClosed
    // must allocate a distinct slot rather than reusing `conn0` and having `connection.Free()` wipe it.
    {
        ActiveTCPConnectionHandle conn0;
        auto peerAddr0 = Transport::PeerAddress::TCP(addr, kBasePort);
        ASSERT_EQ(syncTcp.TCPConnect(peerAddr0, nullptr, conn0), CHIP_NO_ERROR);
        ASSERT_FALSE(conn0.IsNull());

        ActiveTCPConnectionHandle reconnectedConn;
        auto reconnectPeerAddr  = Transport::PeerAddress::TCP(addr, static_cast<uint16_t>(kBasePort + 10));
        CHIP_ERROR reconnectErr = CHIP_ERROR_INTERNAL;
        bool callbackInvoked    = false;

        delegate.mOnClosed = [&](ActiveTCPConnectionState & closingConn) {
            callbackInvoked = true;
            conn0.Release();
            reconnectErr = syncTcp.TCPConnect(reconnectPeerAddr, nullptr, reconnectedConn);
            EXPECT_NE(&closingConn, static_cast<const void *>(reconnectedConn));
        };

        EXPECT_EQ(sendOversizedPrefixToClose(peerAddr0), CHIP_ERROR_MESSAGE_TOO_LONG);
        delegate.mOnClosed = nullptr;

        EXPECT_TRUE(callbackInvoked);
        EXPECT_EQ(reconnectErr, CHIP_NO_ERROR);
        ASSERT_FALSE(reconnectedConn.IsNull());
        auto activeReconnected = TestAccess::FindActiveConnection(syncTcp, reconnectPeerAddr);
        ASSERT_TRUE(bool(activeReconnected));
        EXPECT_FALSE(TestAccess::GetEndpoint(activeReconnected).IsNull());

        reconnectedConn.Release();
    }

    // Case 2: All active connection slots are occupied when `conns[0]` closes. While HandleConnectionClosed
    // is still on the stack (before `connection.Free()` completes), UsedEndPointCount() still counts the
    // closing slot as occupied, so a synchronous TCPConnect returns CHIP_ERROR_NO_MEMORY; once
    // CloseConnectionInternal finishes `connection.Free()`, the slot becomes available for TCPConnect.
    {
        ActiveTCPConnectionHandle conns[kMaxTcpActiveConnectionCount];
        for (size_t i = 0; i < kMaxTcpActiveConnectionCount; ++i)
        {
            auto peerAddr = Transport::PeerAddress::TCP(addr, static_cast<uint16_t>(kBasePort + i));
            ASSERT_EQ(syncTcp.TCPConnect(peerAddr, nullptr, conns[i]), CHIP_NO_ERROR);
            ASSERT_FALSE(conns[i].IsNull());
        }

        ActiveTCPConnectionHandle midCloseConn;
        auto extraPeerAddr     = Transport::PeerAddress::TCP(addr, static_cast<uint16_t>(kBasePort + kMaxTcpActiveConnectionCount));
        CHIP_ERROR midCloseErr = CHIP_NO_ERROR;

        delegate.mOnClosed = [&](ActiveTCPConnectionState &) {
            conns[0].Release();
            midCloseErr = syncTcp.TCPConnect(extraPeerAddr, nullptr, midCloseConn);
        };

        auto peerAddr0 = Transport::PeerAddress::TCP(addr, kBasePort);
        EXPECT_EQ(sendOversizedPrefixToClose(peerAddr0), CHIP_ERROR_MESSAGE_TOO_LONG);
        delegate.mOnClosed = nullptr;

        EXPECT_EQ(midCloseErr, CHIP_ERROR_NO_MEMORY);
        EXPECT_TRUE(midCloseConn.IsNull());

        // Now that CloseConnectionInternal has completed connection.Free(), the freed slot can be allocated.
        EXPECT_EQ(syncTcp.TCPConnect(extraPeerAddr, nullptr, midCloseConn), CHIP_NO_ERROR);
        EXPECT_FALSE(midCloseConn.IsNull());

        midCloseConn.Release();
        for (size_t i = 0; i < kMaxTcpActiveConnectionCount; ++i)
        {
            conns[i].Release();
        }
    }
}

TEST_F(TestTCP, CheckMaxTCPMessageSizeBoundary)
{
    TCPImpl tcp;

    IPAddress addr;
    IPAddress::FromString("::1", addr);

    uint16_t port;
    MockTransportMgrDelegate gMockTransportMgrDelegate(mIOContext);
    ASSERT_SUCCESS(gMockTransportMgrDelegate.InitializeMessageTest(tcp, addr, port));

    gMockTransportMgrDelegate.SingleMessageTest(tcp, addr, port);

    Transport::PeerAddress lPeerAddress = Transport::PeerAddress::TCP(addr, port);
    auto state                          = TestAccess::FindActiveConnection(tcp, lPeerAddress);
    ASSERT_TRUE(state);
    TCPEndPointHandle lEndPoint = TestAccess::GetEndpoint(state);
    ASSERT_TRUE(lEndPoint);

    CHIP_ERROR err = CHIP_NO_ERROR;
    TestData testData[1];

    // A length prefix of exactly kMaxTCPMessageSize is accepted. Init() writes (total - 4) into the
    // prefix, so the buffer holds kLargeBufMaxSizeWithoutReserve bytes.
    {
        gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
        ASSERT_TRUE(testData[0].Init((const uint32_t[]){ System::PacketBuffer::kLargeBufMaxSizeWithoutReserve, 0 }));
        err = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(testData[0].mHandle));
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 1);
    }

    // A length prefix of kMaxTCPMessageSize + 1 is rejected and closes the connection. Only the
    // 4-byte head carrying the prefix is delivered.
    {
        gMockTransportMgrDelegate.mReceiveHandlerCallCount = 0;
        ASSERT_TRUE(testData[0].Init((const uint32_t[]){ 4, System::PacketBuffer::kLargeBufMaxSizeWithoutReserve - 3, 0 }));
        System::PacketBufferHandle head = testData[0].mHandle.PopHead();
        err                             = TestAccess::ProcessReceivedBuffer(tcp, lEndPoint, lPeerAddress, std::move(head));
        EXPECT_EQ(err, CHIP_ERROR_MESSAGE_TOO_LONG);
        EXPECT_EQ(gMockTransportMgrDelegate.mReceiveHandlerCallCount, 0);
        EXPECT_TRUE(TestAccess::GetEndpoint(state).IsNull());
    }
}

TEST_F(TestTCP, UninitializedTransportSafety)
{
    TCPImpl tcp;

    IPAddress v6Addr;
    ASSERT_TRUE(IPAddress::FromString("::1", v6Addr));

    EXPECT_FALSE(tcp.CanSendToPeer(Transport::PeerAddress::TCP(v6Addr, 5540)));
    EXPECT_FALSE(tcp.HasActiveConnections());

    ActiveTCPConnectionHandle conn;
    EXPECT_EQ(tcp.TCPConnect(Transport::PeerAddress::TCP(v6Addr, 5540), nullptr, conn), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_TRUE(conn.IsNull());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(16);
    ASSERT_FALSE(buf.IsNull());
    EXPECT_EQ(tcp.SendMessage(Transport::PeerAddress::TCP(v6Addr, 5540), std::move(buf)), CHIP_ERROR_INCORRECT_STATE);

    tcp.Close();

    // Close() after Init() must reset endpoint type.
    ASSERT_SUCCESS(tcp.Init(
        Transport::TcpListenParameters(mIOContext->GetTCPEndPointManager()).SetAddressType(IPAddressType::kIPv6).SetListenPort(0)));
    EXPECT_TRUE(tcp.CanSendToPeer(Transport::PeerAddress::TCP(v6Addr, 5540)));

    tcp.Close();
    EXPECT_FALSE(tcp.CanSendToPeer(Transport::PeerAddress::TCP(v6Addr, 5540)));
}

#if INET_CONFIG_ENABLE_IPV4
TEST_F(TestTCP, TupleOptionalIPv4SkipsBindFailure)
{
    FakeTCPEndPointManager manager;
    ASSERT_SUCCESS(manager.Init(mIOContext->GetSystemLayer()));
    auto shutdownManager = ScopeExit([&]() { manager.Shutdown(); });

    IPAddress v6Addr;
    IPAddress v4Addr;
    ASSERT_TRUE(IPAddress::FromString("::1", v6Addr));
    ASSERT_TRUE(IPAddress::FromString("127.0.0.1", v4Addr));

    // Direct Init remains strict on bind errors and releases mListenSocket.
    manager.mIPv4BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);
    {
        TCPImpl strictTcp;
        auto params = Transport::TcpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540);
        EXPECT_EQ(strictTcp.Init(params), CHIP_ERROR_POSIX(EAFNOSUPPORT));
        EXPECT_FALSE(strictTcp.CanSendToPeer(Transport::PeerAddress::TCP(v4Addr, 5540)));
        EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
    }

    // Dual-stack Tuple succeeds when optional IPv4 TCP bind fails.
    {
        TransportMgr<TCPImpl, TCPImpl> transportMgr;
        ASSERT_SUCCESS(transportMgr.Init(
            Transport::TcpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
            Transport::OptionalTransport(
                Transport::TcpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540))));

        auto & v6Tcp = transportMgr.GetTransport().GetImplAtIndex<0>();
        auto & v4Tcp = transportMgr.GetTransport().GetImplAtIndex<1>();

        EXPECT_TRUE(v6Tcp.CanSendToPeer(Transport::PeerAddress::TCP(v6Addr, 5540)));
        EXPECT_FALSE(v4Tcp.CanSendToPeer(Transport::PeerAddress::TCP(v4Addr, 5540)));
        EXPECT_TRUE(transportMgr.GetTransport().CanSendToPeer(Transport::PeerAddress::TCP(v6Addr, 5540)));
        EXPECT_FALSE(transportMgr.GetTransport().CanSendToPeer(Transport::PeerAddress::TCP(v4Addr, 5540)));

        ActiveTCPConnectionHandle conn;
        EXPECT_EQ(v4Tcp.TCPConnect(Transport::PeerAddress::TCP(v4Addr, 5540), nullptr, conn), CHIP_ERROR_INCORRECT_STATE);
        EXPECT_TRUE(conn.IsNull());

        System::PacketBufferHandle buf = System::PacketBufferHandle::New(16);
        ASSERT_FALSE(buf.IsNull());
        EXPECT_EQ(v4Tcp.SendMessage(Transport::PeerAddress::TCP(v4Addr, 5540), std::move(buf)), CHIP_ERROR_INCORRECT_STATE);

        EXPECT_EQ(manager.ActiveEndPointCount(), 1u);

        transportMgr.Close();
        EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
    }

    // Client-only IPv4 TCP does not bind during Init and succeeds cleanly.
    {
        TCPImpl clientTcp;
        auto params = Transport::TcpListenParameters(&manager)
                          .SetAddressType(IPAddressType::kIPv4)
                          .SetListenPort(5540)
                          .SetServerListenEnabled(false);
        ASSERT_SUCCESS(clientTcp.Init(params));
        EXPECT_TRUE(clientTcp.CanSendToPeer(Transport::PeerAddress::TCP(v4Addr, 5540)));
        EXPECT_EQ(manager.ActiveEndPointCount(), 1u);
        clientTcp.Close();
        EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
    }

    // Required IPv6 TCP failure still fails Tuple::Init.
    {
        manager.mIPv6BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);
        TransportMgr<TCPImpl, TCPImpl> transportMgr;
        EXPECT_EQ(transportMgr.Init(
                      Transport::TcpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
                      Transport::OptionalTransport(
                          Transport::TcpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540))),
                  CHIP_ERROR_POSIX(EAFNOSUPPORT));
        transportMgr.Close();
        EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
    }
}
#endif // INET_CONFIG_ENABLE_IPV4

} // namespace
