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
 *      This file implements unit tests for the UdpTransport implementation.
 */

#include "NetworkTestHelpers.h"

#include <errno.h>
#include <optional>

#include <pw_unit_test/framework.h>

#include <lib/core/CHIPCore.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <transport/TransportMgr.h>
#include <transport/raw/Tuple.h>
#include <transport/raw/UDP.h>

using namespace chip;
using namespace chip::Testing;
using namespace chip::Inet;

namespace {

constexpr NodeId kSourceNodeId      = 123654;
constexpr NodeId kDestinationNodeId = 111222333;
constexpr uint32_t kMessageCounter  = 18;

const char PAYLOAD[]        = "Hello!";
int ReceiveHandlerCallCount = 0;

class MockTransportMgrDelegate : public TransportMgrDelegate
{
public:
    MockTransportMgrDelegate() {}
    ~MockTransportMgrDelegate() override {}

    void OnMessageReceived(const Transport::PeerAddress & source, System::PacketBufferHandle && msgBuf,
                           Transport::MessageTransportContext * transCtxt = nullptr) override
    {
        PacketHeader packetHeader;

        CHIP_ERROR err = packetHeader.DecodeAndConsume(msgBuf);
        EXPECT_EQ(err, CHIP_NO_ERROR);

        EXPECT_EQ(packetHeader.GetSourceNodeId(), Optional<NodeId>::Value(kSourceNodeId));
        EXPECT_EQ(packetHeader.GetDestinationNodeId(), Optional<NodeId>::Value(kDestinationNodeId));
        EXPECT_EQ(packetHeader.GetMessageCounter(), kMessageCounter);

        size_t data_len = msgBuf->DataLength();
        EXPECT_EQ(0, memcmp(msgBuf->Start(), PAYLOAD, data_len));

        ReceiveHandlerCallCount++;
    }
};

class MessageSizeTransportMgrDelegate : public TransportMgrDelegate
{
public:
    void OnMessageReceived(const Transport::PeerAddress & source, System::PacketBufferHandle && msgBuf,
                           Transport::MessageTransportContext * transCtxt = nullptr) override
    {
        mReceivedCount++;
        mLastMessageSize = msgBuf->TotalLength();
    }

    int mReceivedCount      = 0;
    size_t mLastMessageSize = 0;
};

System::PacketBufferHandle NewMessageOfSize(size_t size)
{
    System::PacketBufferHandle buffer = System::PacketBufferHandle::New(size);
    if (buffer.IsNull() || buffer->AvailableDataLength() < size)
    {
        return System::PacketBufferHandle();
    }
    memset(buffer->Start(), 0xA5, size);
    buffer->SetDataLength(size);
    return buffer;
}

#if INET_CONFIG_ENABLE_IPV4
class ConfigurableBindUDPEndPoint : public Inet::UDPEndPoint
{
public:
    using EndPoint = Inet::UDPEndPoint;

    explicit ConfigurableBindUDPEndPoint(EndPointManager<UDPEndPoint> & endPointManager);
    ~ConfigurableBindUDPEndPoint() override;

    CHIP_ERROR SetMulticastLoopback(IPVersion, bool) override { return CHIP_NO_ERROR; }
    InterfaceId GetBoundInterface() const override { return mBoundInterface; }
    uint16_t GetBoundPort() const override { return mBoundPort; }

private:
    CHIP_ERROR IPv4JoinLeaveMulticastGroupImpl(InterfaceId, const IPAddress &, bool) override { return CHIP_NO_ERROR; }
    CHIP_ERROR IPv6JoinLeaveMulticastGroupImpl(InterfaceId, const IPAddress &, bool) override { return CHIP_NO_ERROR; }

    CHIP_ERROR BindImpl(IPAddressType addressType, const IPAddress &, uint16_t port, InterfaceId interfaceId) override;

    CHIP_ERROR BindInterfaceImpl(IPAddressType, InterfaceId) override { return CHIP_NO_ERROR; }
    CHIP_ERROR ListenImpl() override { return CHIP_NO_ERROR; }
    CHIP_ERROR SendMsgImpl(const IPPacketInfo *, System::PacketBufferHandle &&) override { return CHIP_NO_ERROR; }
    void CloseImpl() override { mBoundPort = 0; }

    uint16_t mBoundPort         = 0;
    InterfaceId mBoundInterface = InterfaceId::Null();
};

class FakeUDPEndPointManager : public Inet::EndPointManagerImplPool<ConfigurableBindUDPEndPoint>
{
public:
    CHIP_ERROR mIPv6BindError = CHIP_NO_ERROR;
    CHIP_ERROR mIPv4BindError = CHIP_NO_ERROR;
    size_t mActiveEndPoints   = 0;

    size_t ActiveEndPointCount() const { return mActiveEndPoints; }
};

ConfigurableBindUDPEndPoint::ConfigurableBindUDPEndPoint(EndPointManager<UDPEndPoint> & endPointManager) :
    UDPEndPoint(endPointManager)
{
    static_cast<FakeUDPEndPointManager &>(GetEndPointManager()).mActiveEndPoints++;
}

ConfigurableBindUDPEndPoint::~ConfigurableBindUDPEndPoint()
{
    static_cast<FakeUDPEndPointManager &>(GetEndPointManager()).mActiveEndPoints--;
}

CHIP_ERROR ConfigurableBindUDPEndPoint::BindImpl(IPAddressType addressType, const IPAddress &, uint16_t port,
                                                 InterfaceId interfaceId)
{
    auto & manager = static_cast<FakeUDPEndPointManager &>(GetEndPointManager());
    CHIP_ERROR err = CHIP_NO_ERROR;
    if (addressType == IPAddressType::kIPv6)
    {
        err = manager.mIPv6BindError;
    }
    else if (addressType == IPAddressType::kIPv4)
    {
        err = manager.mIPv4BindError;
    }
    ReturnErrorOnFailure(err);
    mBoundPort      = (port != 0) ? port : 5540;
    mBoundInterface = interfaceId;
    return CHIP_NO_ERROR;
}
#endif // INET_CONFIG_ENABLE_IPV4

} // namespace

class TestUDP : public ::testing::Test
{
public:
    // Performs shared setup for all tests in the test suite
    static void SetUpTestSuite()
    {
        if (mIOContext == nullptr)
        {
            mIOContext = new IOContext();
            ASSERT_NE(mIOContext, nullptr);
        }
        ASSERT_EQ(mIOContext->Init(), CHIP_NO_ERROR);
    }

    // Performs shared teardown for all tests in the test suite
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

    void CheckSimpleInitTest(IPAddressType type)
    {
        Transport::UDP udp;

        CHIP_ERROR err =
            udp.Init(Transport::UdpListenParameters(mIOContext->GetUDPEndPointManager()).SetAddressType(type).SetListenPort(0));

        EXPECT_EQ(err, CHIP_NO_ERROR);
    }

    void CheckMessageTest(const IPAddress & addr)
    {
        uint16_t payload_len = sizeof(PAYLOAD);

        chip::System::PacketBufferHandle buffer = chip::System::PacketBufferHandle::NewWithData(PAYLOAD, payload_len);
        EXPECT_FALSE(buffer.IsNull());

        CHIP_ERROR err = CHIP_NO_ERROR;

        Transport::UDP udp;

        err = udp.Init(
            Transport::UdpListenParameters(mIOContext->GetUDPEndPointManager()).SetAddressType(addr.Type()).SetListenPort(0));
        EXPECT_EQ(err, CHIP_NO_ERROR);

        MockTransportMgrDelegate gMockTransportMgrDelegate;
        TransportMgrBase gTransportMgrBase;
        gTransportMgrBase.SetSessionManager(&gMockTransportMgrDelegate);
        EXPECT_SUCCESS(gTransportMgrBase.Init(&udp));

        ReceiveHandlerCallCount = 0;

        PacketHeader header;
        header.SetSourceNodeId(kSourceNodeId).SetDestinationNodeId(kDestinationNodeId).SetMessageCounter(kMessageCounter);

        err = header.EncodeBeforeData(buffer);
        EXPECT_EQ(err, CHIP_NO_ERROR);

        // Should be able to send a message to itself by just calling send.
        err = udp.SendMessage(Transport::PeerAddress::UDP(addr, udp.GetBoundPort()), std::move(buffer));
        EXPECT_EQ(err, CHIP_NO_ERROR);

        mIOContext->DriveIOUntil(chip::System::Clock::Seconds16(1), []() { return ReceiveHandlerCallCount != 0; });

        EXPECT_EQ(ReceiveHandlerCallCount, 1);
    }

    // Spec "Message Size Requirements": a message received over UDP that does not fit in the minimal IPv6 MTU
    // (1280 bytes, including the 48 bytes of IPv6 and UDP headers) SHALL NOT be processed.
    //
    // With `enforce` unset, the UdpListenParameters default applies. Devices use that default, so it must
    // drop oversized messages.
    void CheckMessageSizeLimitTest(const IPAddress & addr, std::optional<bool> enforce = std::nullopt)
    {
        Transport::UdpListenParameters params(mIOContext->GetUDPEndPointManager());
        params.SetAddressType(addr.Type()).SetListenPort(0);
        if (enforce.has_value())
        {
            params.SetEnforceMessageSizeLimit(*enforce);
        }

        Transport::UDP udp;
        ASSERT_SUCCESS(udp.Init(params));

        MessageSizeTransportMgrDelegate delegate;
        TransportMgrBase transportMgrBase;
        transportMgrBase.SetSessionManager(&delegate);
        ASSERT_SUCCESS(transportMgrBase.Init(&udp));

        System::PacketBufferHandle oversized = NewMessageOfSize(chip::detail::kMaxUDPMessageSizeBytes + 1);
        System::PacketBufferHandle largest   = NewMessageOfSize(chip::detail::kMaxUDPMessageSizeBytes);
        ASSERT_FALSE(oversized.IsNull());
        ASSERT_FALSE(largest.IsNull());

        // Send the oversized message first, so it has been handled by the time the second one arrives.
        const auto self = Transport::PeerAddress::UDP(addr, udp.GetBoundPort());
        EXPECT_SUCCESS(udp.SendMessage(self, std::move(oversized)));
        EXPECT_SUCCESS(udp.SendMessage(self, std::move(largest)));

        const int expectedCount = enforce.value_or(true) ? 1 : 2;
        mIOContext->DriveIOUntil(System::Clock::Seconds16(1),
                                 [&delegate, expectedCount]() { return delegate.mReceivedCount >= expectedCount; });

        EXPECT_EQ(delegate.mReceivedCount, expectedCount);
        EXPECT_EQ(delegate.mLastMessageSize, chip::detail::kMaxUDPMessageSizeBytes);
    }
};

IOContext * TestUDP::mIOContext = nullptr;

#if INET_CONFIG_ENABLE_IPV4
TEST_F(TestUDP, CheckSimpleInitTest4)
{
    CheckSimpleInitTest(IPAddressType::kIPv4);
}

TEST_F(TestUDP, CheckMessageTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    CheckMessageTest(addr);
}

TEST_F(TestUDP, CheckMessageSizeLimitTest4)
{
    IPAddress addr;
    IPAddress::FromString("127.0.0.1", addr);
    CheckMessageSizeLimitTest(addr);
}
#endif

TEST_F(TestUDP, CheckSimpleInitTest6)
{
    CheckSimpleInitTest(IPAddressType::kIPv6);
}

TEST_F(TestUDP, CheckMessageTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    CheckMessageTest(addr);
}

TEST_F(TestUDP, CheckMessageSizeLimitTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    CheckMessageSizeLimitTest(addr);
}

TEST_F(TestUDP, CheckMessageSizeLimitEnabledTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    CheckMessageSizeLimitTest(addr, /* enforce = */ true);
}

TEST_F(TestUDP, CheckMessageSizeLimitDisabledTest6)
{
    IPAddress addr;
    IPAddress::FromString("::1", addr);
    CheckMessageSizeLimitTest(addr, /* enforce = */ false);
}

TEST_F(TestUDP, UninitializedTransportSafety)
{
    Transport::UDP udp;

    IPAddress v6Addr;
    ASSERT_TRUE(IPAddress::FromString("::1", v6Addr));

    EXPECT_EQ(udp.GetBoundPort(), 0u);
    EXPECT_FALSE(udp.CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5540)));
    EXPECT_FALSE(udp.CanListenMulticast());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(16);
    ASSERT_FALSE(buf.IsNull());
    EXPECT_EQ(udp.SendMessage(Transport::PeerAddress::UDP(v6Addr, 5540), std::move(buf)), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(udp.MulticastGroupJoinLeave(Transport::PeerAddress::UDP(v6Addr, 5540), true), CHIP_ERROR_INCORRECT_STATE);

    udp.Close();
    EXPECT_EQ(udp.GetBoundPort(), 0u);

    // Close() after Init() must reset endpoint type and bound port.
    ASSERT_SUCCESS(udp.Init(
        Transport::UdpListenParameters(mIOContext->GetUDPEndPointManager()).SetAddressType(IPAddressType::kIPv6).SetListenPort(0)));
    EXPECT_NE(udp.GetBoundPort(), 0u);
    EXPECT_TRUE(udp.CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5540)));

    udp.Close();
    EXPECT_EQ(udp.GetBoundPort(), 0u);
    EXPECT_FALSE(udp.CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5540)));
}

#if INET_CONFIG_ENABLE_IPV4
TEST_F(TestUDP, StrictInitFailsOnIPv4BindError)
{
    FakeUDPEndPointManager manager;
    ASSERT_SUCCESS(manager.Init(mIOContext->GetSystemLayer()));
    auto shutdownManager = ScopeExit([&]() { manager.Shutdown(); });

    manager.mIPv4BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);

    Transport::UDP udp;
    auto params = Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540);
    EXPECT_EQ(udp.Init(params), CHIP_ERROR_POSIX(EAFNOSUPPORT));
    EXPECT_EQ(udp.GetBoundPort(), 0u);
    EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
}

TEST_F(TestUDP, TupleOptionalIPv4SkipsBindFailure)
{
    FakeUDPEndPointManager manager;
    ASSERT_SUCCESS(manager.Init(mIOContext->GetSystemLayer()));
    auto shutdownManager = ScopeExit([&]() { manager.Shutdown(); });

    IPAddress v6Addr;
    IPAddress v4Addr;
    ASSERT_TRUE(IPAddress::FromString("::1", v6Addr));
    ASSERT_TRUE(IPAddress::FromString("127.0.0.1", v4Addr));

    for (CHIP_ERROR ipv4Err : { CHIP_ERROR_POSIX(EAFNOSUPPORT), CHIP_ERROR_POSIX(EADDRINUSE) })
    {
        manager.mIPv6BindError = CHIP_NO_ERROR;
        manager.mIPv4BindError = ipv4Err;

        TransportMgr<Transport::UDP, Transport::UDP> transportMgr;
        ASSERT_SUCCESS(transportMgr.Init(
            Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
            Transport::OptionalTransport(
                Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540))));

        auto & v6Transport = transportMgr.GetTransport().GetImplAtIndex<0>();
        auto & v4Transport = transportMgr.GetTransport().GetImplAtIndex<1>();

        EXPECT_EQ(v6Transport.GetBoundPort(), 5540u);
        EXPECT_EQ(v4Transport.GetBoundPort(), 0u);
        EXPECT_TRUE(v6Transport.CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5540)));
        EXPECT_FALSE(v4Transport.CanSendToPeer(Transport::PeerAddress::UDP(v4Addr, 5540)));
        EXPECT_TRUE(transportMgr.GetTransport().CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5540)));
        EXPECT_FALSE(transportMgr.GetTransport().CanSendToPeer(Transport::PeerAddress::UDP(v4Addr, 5540)));
        EXPECT_EQ(manager.ActiveEndPointCount(), 1u);

        transportMgr.Close();
        EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
    }
}

TEST_F(TestUDP, TupleRequiredTransportFailureAndRetry)
{
    FakeUDPEndPointManager manager;
    ASSERT_SUCCESS(manager.Init(mIOContext->GetSystemLayer()));
    auto shutdownManager = ScopeExit([&]() { manager.Shutdown(); });

    TransportMgr<Transport::UDP, Transport::UDP> transportMgr;

    // Required IPv6 failure must fail Tuple::Init even when IPv4 is optional.
    manager.mIPv6BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);
    manager.mIPv4BindError = CHIP_NO_ERROR;
    EXPECT_EQ(
        transportMgr.Init(Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
                          Transport::OptionalTransport(
                              Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540))),
        CHIP_ERROR_POSIX(EAFNOSUPPORT));
    EXPECT_EQ(manager.ActiveEndPointCount(), 0u);

    // Non-optional IPv4 failure must fail Tuple::Init.
    manager.mIPv6BindError = CHIP_NO_ERROR;
    manager.mIPv4BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);
    EXPECT_EQ(transportMgr.Init(Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
                                Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540)),
              CHIP_ERROR_POSIX(EAFNOSUPPORT));
    transportMgr.Close();
    EXPECT_EQ(manager.ActiveEndPointCount(), 0u);

    // Retry after IPv6 EADDRINUSE + Close() succeeds with optional IPv4 unavailable.
    manager.mIPv6BindError = CHIP_ERROR_POSIX(EADDRINUSE);
    manager.mIPv4BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);
    EXPECT_EQ(
        transportMgr.Init(Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
                          Transport::OptionalTransport(
                              Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540))),
        CHIP_ERROR_POSIX(EADDRINUSE));
    transportMgr.Close();

    manager.mIPv6BindError = CHIP_NO_ERROR;
    ASSERT_SUCCESS(
        transportMgr.Init(Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5541),
                          Transport::OptionalTransport(
                              Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5541))));
    EXPECT_EQ(transportMgr.GetTransport().GetImplAtIndex<0>().GetBoundPort(), 5541u);
    EXPECT_EQ(transportMgr.GetTransport().GetImplAtIndex<1>().GetBoundPort(), 0u);
    EXPECT_EQ(manager.ActiveEndPointCount(), 1u);

    transportMgr.Close();
    EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
}

TEST_F(TestUDP, TupleContinuesAfterMidTupleOptionalFailure)
{
    FakeUDPEndPointManager manager;
    ASSERT_SUCCESS(manager.Init(mIOContext->GetSystemLayer()));
    auto shutdownManager = ScopeExit([&]() { manager.Shutdown(); });

    IPAddress v6Addr;
    IPAddress v4Addr;
    ASSERT_TRUE(IPAddress::FromString("::1", v6Addr));
    ASSERT_TRUE(IPAddress::FromString("127.0.0.1", v4Addr));

    manager.mIPv6BindError = CHIP_NO_ERROR;
    manager.mIPv4BindError = CHIP_ERROR_POSIX(EAFNOSUPPORT);

    // Optional slot at index 1 fails; trailing required slot at index 2 must still initialize.
    TransportMgr<Transport::UDP, Transport::UDP, Transport::UDP> transportMgr;
    ASSERT_SUCCESS(
        transportMgr.Init(Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
                          Transport::OptionalTransport(
                              Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540)),
                          Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5541)));

    auto & slot0 = transportMgr.GetTransport().GetImplAtIndex<0>();
    auto & slot1 = transportMgr.GetTransport().GetImplAtIndex<1>();
    auto & slot2 = transportMgr.GetTransport().GetImplAtIndex<2>();

    EXPECT_EQ(slot0.GetBoundPort(), 5540u);
    EXPECT_EQ(slot1.GetBoundPort(), 0u);
    EXPECT_EQ(slot2.GetBoundPort(), 5541u);
    EXPECT_TRUE(slot0.CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5540)));
    EXPECT_FALSE(slot1.CanSendToPeer(Transport::PeerAddress::UDP(v4Addr, 5540)));
    EXPECT_TRUE(slot2.CanSendToPeer(Transport::PeerAddress::UDP(v6Addr, 5541)));
    EXPECT_EQ(manager.ActiveEndPointCount(), 2u);

    transportMgr.Close();
    EXPECT_EQ(manager.ActiveEndPointCount(), 0u);

    // If a trailing required slot fails after a skipped optional slot, Tuple::Init must still fail.
    EXPECT_EQ(
        transportMgr.Init(Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv6).SetListenPort(5540),
                          Transport::OptionalTransport(
                              Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5540)),
                          Transport::UdpListenParameters(&manager).SetAddressType(IPAddressType::kIPv4).SetListenPort(5541)),
        CHIP_ERROR_POSIX(EAFNOSUPPORT));
    transportMgr.Close();
    EXPECT_EQ(manager.ActiveEndPointCount(), 0u);
}
#endif // INET_CONFIG_ENABLE_IPV4
