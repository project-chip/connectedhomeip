/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

#include <pw_unit_test/framework.h>

#include <lib/core/CHIPError.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/Span.h>
#include <lib/support/TypeTraits.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/RAIIMockClock.h>
#include <system/SystemLayer.h>
#include <system/SystemPacketBuffer.h>
#include <system/SystemStats.h>

#include <wifipaf/WiFiPAFError.h>
#include <wifipaf/WiFiPAFLayer.h>
#include <wifipaf/WiFiPAFLayerDelegate.h>

namespace chip {
namespace WiFiPAF {

class TestWiFiPAFLayer : public WiFiPAFLayer, private WiFiPAFLayerDelegate, public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR);
        ASSERT_EQ(DeviceLayer::SystemLayer().Init(), CHIP_NO_ERROR);
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::SystemLayer().Shutdown();
        chip::Platform::MemoryShutdown();
    }

    void SetUp() override
    {
        ASSERT_EQ(Init(&DeviceLayer::SystemLayer()), CHIP_NO_ERROR);
        mWiFiPAFTransport = this;
        InitialPafInfo();
    }

    void TearDown() override
    {
        Shutdown();
        mWiFiPAFTransport = nullptr;
    }

    CHIP_ERROR WiFiPAFMessageReceived(WiFiPAFSession & RxInfo, System::PacketBufferHandle && msg) override { return mRxError; }
    CHIP_ERROR WiFiPAFMessageSend(WiFiPAFSession & TxInfo, System::PacketBufferHandle && msg) override
    {
        mSentCount++;
        mLastSentStart =
            (!msg.IsNull() && msg->DataLength() >= 2) ? static_cast<uint16_t>((msg->Start()[0] << 8) | msg->Start()[1]) : 0;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR WiFiPAFCloseSession(WiFiPAFSession & SessionInfo) override
    {
        mCloseSessionCount++;
        return mCloseSessionError;
    }
    bool WiFiPAFResourceAvailable() override { return mResourceAvailable; }
    static constexpr size_t kTestPacketLength     = 100;
    static constexpr size_t kTestPacketLengthLong = 500;

    void SetEndPoint(WiFiPAFEndPoint * pEndPoint) { mEndPoint = pEndPoint; }
    void EpDoClose(uint8_t flags, CHIP_ERROR err) { return mEndPoint->DoClose(flags, err); }
    CHIP_ERROR EpDriveStandAloneAck() { return mEndPoint->DriveStandAloneAck(); }
    CHIP_ERROR EpDoSendStandAloneAck() { return mEndPoint->DoSendStandAloneAck(); }
    void EpSetRxNextSeqNum(SequenceNumber_t seq) { mEndPoint->mPafTP.mRxNextSeqNum = seq; }
    WiFiPAFTP::State_t EpGetTxState() { return mEndPoint->mPafTP.mTxState; }
    size_t mSentCount             = 0;
    uint16_t mLastSentStart       = 0; // first two bytes of the last frame sent, big-endian
    bool mResourceAvailable       = true;
    CHIP_ERROR mRxError           = CHIP_NO_ERROR;
    CHIP_ERROR mCloseSessionError = CHIP_NO_ERROR;
    size_t mCloseSessionCount     = 0; // platform close-session calls, each of which cancels a publish
    uint8_t EpGetItemsInReorderQueue() { return mEndPoint->ItemsInReorderQueue; }
    void EpSetItemsInReorderQueue(uint8_t count) { mEndPoint->ItemsInReorderQueue = count; }
    bool isSendQueueNull() { return mEndPoint->mSendQueue.IsNull(); }
    uint8_t GetResourceWaitCount() { return mEndPoint->mResourceWaitCount; }
    CHIP_ERROR EpStartReceiveConnectionTimer() { return mEndPoint->StartReceiveConnectionTimer(); }
    bool EpHasReceiveConnectionTimer()
    {
        return mEndPoint->mTimerStateFlags.Has(WiFiPAFEndPoint::TimerStateFlag::kReceiveConnectionTimerRunning);
    }
    WiFiPAFLayer * EpGetWiFiPafLayer() { return mEndPoint->mWiFiPafLayer; }
    void EpParkAckToSend(System::PacketBufferHandle && b) { mEndPoint->mAckToSend = std::move(b); }
    void EpClearAll() { mEndPoint->ClearAll(); }
    bool EpHasSendAckTimer() { return mEndPoint->mTimerStateFlags.Has(WiFiPAFEndPoint::TimerStateFlag::kSendAckTimerRunning); }
    CHIP_ERROR EpStartSendAckTimer() { return mEndPoint->StartSendAckTimer(); }
    bool EpHasParkedAck() { return !mEndPoint->mAckToSend.IsNull(); }
    bool EpStandAloneAckInFlight()
    {
        return mEndPoint->mConnStateFlags.Has(WiFiPAFEndPoint::ConnectionStateFlag::kStandAloneAckInFlight);
    }
    void ResetPafInfo() { InitialPafInfo(); }
    // The session slot with this id; the test fails if there is none.
    WiFiPAFSession & PafInfoWithId(uint32_t id)
    {
        for (WiFiPAFSession & info : mPafInfoVect)
        {
            if (info.id == id)
            {
                return info;
            }
        }
        ADD_FAILURE() << "no session with id " << id;
        return mPafInfoVect[0];
    }
    // Counts the endpoints the pool can still create, by creating them and closing them again.
    size_t CountFreeEndPoints()
    {
        WiFiPAFEndPoint * created[WIFIPAF_LAYER_NUM_PAF_ENDPOINTS] = {};
        size_t count                                               = 0;
        for (; count < WIFIPAF_LAYER_NUM_PAF_ENDPOINTS; count++)
        {
            WiFiPAFSession probe = { .role = kWiFiPafRole_Subscriber, .id = static_cast<uint32_t>(1000 + count) };
            if (NewEndPoint(&created[count], probe, probe.role) != CHIP_NO_ERROR)
            {
                break;
            }
        }
        for (size_t i = 0; i < count; i++)
        {
            created[i]->DoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
        }
        return count;
    }

private:
    WiFiPAFEndPoint * mEndPoint;
};

// Regression: a closed WiFiPAFEndPoint must not be revivable. ClearAll() (called at the end of
// FinalizeClose) nulls mWiFiPafLayer; if it also left mState at a non-closed value, the DoClose()
// guard would re-open and a second close trigger -- e.g. a retransmit/ack timer that still
// references this endpoint and fires after it closed -- would re-enter and dereference the null
// mWiFiPafLayer. Two DoClose() calls reproduce it through the production path.
TEST_F(TestWiFiPAFLayer, FinalizeCloseIsIdempotentAcrossDoubleClose)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Subscriber,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };
    WiFiPAFEndPoint * ep = nullptr;
    ASSERT_EQ(NewEndPoint(&ep, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(ep, nullptr);
    SetEndPoint(ep);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    ep->mState = WiFiPAFEndPoint::kState_Connected;

    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, CHIP_ERROR_INTERNAL);
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, CHIP_ERROR_INTERNAL);
    SUCCEED();
}

// A closed publisher session whose publish was cancelled is reported once, with its publish id, so that a
// device that is still commissionable can publish again.
TEST_F(TestWiFiPAFLayer, ClosedPublisherSessionIsReportedOnce)
{
    struct Reports
    {
        int count          = 0;
        uint32_t publishId = 0;
    } reports;
    SetPublisherSessionClosedHandler(
        [](void * appState, uint32_t publishId) {
            auto * r = static_cast<Reports *>(appState);
            r->count++;
            r->publishId = publishId;
        },
        &reports);

    auto openAndCloseTwice = [this](WiFiPafRole role, uint32_t id) {
        WiFiPAFSession sessionInfo = {
            .role          = role,
            .id            = id,
            .peer_id       = 1,
            .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
            .nodeId        = 1,
            .discriminator = 0xF00,
        };
        WiFiPAFEndPoint * ep = nullptr;
        ASSERT_EQ(NewEndPoint(&ep, sessionInfo, role), CHIP_NO_ERROR);
        ASSERT_NE(ep, nullptr);
        SetEndPoint(ep);
        ep->mState = WiFiPAFEndPoint::kState_Connected;
        EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
        EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
    };

    openAndCloseTwice(kWiFiPafRole_Subscriber, 3);
    EXPECT_EQ(reports.count, 0);

    openAndCloseTwice(kWiFiPafRole_Publisher, 7);
    EXPECT_EQ(reports.count, 1);
    EXPECT_EQ(reports.publishId, 7u);

    // A publisher session whose publish could not be cancelled is not reported.
    mCloseSessionError = CHIP_ERROR_INTERNAL;
    openAndCloseTwice(kWiFiPafRole_Publisher, 8);
    EXPECT_EQ(reports.count, 1);
    EXPECT_EQ(reports.publishId, 7u);
    mCloseSessionError = CHIP_NO_ERROR;

    SetPublisherSessionClosedHandler(nullptr, nullptr);
}

TEST_F(TestWiFiPAFLayer, CheckWiFiPAFTransportCapabilitiesRequestMessage)
{
    auto buf = System::PacketBufferHandle::New(100);
    ASSERT_FALSE(buf.IsNull());

    PAFTransportCapabilitiesRequestMessage msg{};
    msg.SetSupportedProtocolVersion(0, CHIP_PAF_TRANSPORT_PROTOCOL_MIN_SUPPORTED_VERSION);
    msg.mMtu        = CHIP_PAF_DEFAULT_MTU;
    msg.mWindowSize = PAF_MAX_RECEIVE_WINDOW_SIZE;

    ASSERT_EQ(msg.Encode(buf), CHIP_NO_ERROR);
    ChipLogByteSpan(Test, ByteSpan(buf->Start(), buf->DataLength()));

    PAFTransportCapabilitiesRequestMessage msgVerify;
    ASSERT_EQ(PAFTransportCapabilitiesRequestMessage::Decode(buf, msgVerify), CHIP_NO_ERROR);
    EXPECT_EQ(memcmp(msg.mSupportedProtocolVersions, msgVerify.mSupportedProtocolVersions, sizeof(msg.mSupportedProtocolVersions)),
              0);
    EXPECT_EQ(msg.mMtu, msgVerify.mMtu);
    EXPECT_EQ(msg.mWindowSize, msgVerify.mWindowSize);
}

TEST_F(TestWiFiPAFLayer, CheckWiFiPAFTransportCapabilitiesResponseMessage)
{
    auto buf = System::PacketBufferHandle::New(100);
    ASSERT_FALSE(buf.IsNull());

    PAFTransportCapabilitiesResponseMessage msg{};
    msg.mSelectedProtocolVersion = CHIP_PAF_TRANSPORT_PROTOCOL_MAX_SUPPORTED_VERSION;
    msg.mFragmentSize            = CHIP_PAF_DEFAULT_MTU;
    msg.mWindowSize              = PAF_MAX_RECEIVE_WINDOW_SIZE;

    EXPECT_EQ(msg.Encode(buf), CHIP_NO_ERROR);
    ChipLogByteSpan(Test, ByteSpan(buf->Start(), buf->DataLength()));

    PAFTransportCapabilitiesResponseMessage msgVerify;
    ASSERT_EQ(PAFTransportCapabilitiesResponseMessage::Decode(buf, msgVerify), CHIP_NO_ERROR);
    EXPECT_EQ(msg.mSelectedProtocolVersion, msgVerify.mSelectedProtocolVersion);
    EXPECT_EQ(msg.mFragmentSize, msgVerify.mFragmentSize);
    EXPECT_EQ(msg.mWindowSize, msgVerify.mWindowSize);
}

TEST_F(TestWiFiPAFLayer, CheckPafSession)
{
    // Add the 1st session by giving node_id, discriminator
    WiFiPAF::WiFiPAFSession sessionInfo = { .role = kWiFiPafRole_Subscriber, .nodeId = 0x1, .discriminator = 0xF01 };
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccNodeInfo, sessionInfo), CHIP_NO_ERROR);

    // Add the 2nd session
    sessionInfo = { .role = WiFiPAF::WiFiPafRole::kWiFiPafRole_Subscriber, .nodeId = 0x2, .discriminator = 0xF02 };
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccNodeInfo, sessionInfo), CHIP_NO_ERROR);

    // Add the 3rd session => expect: no space
    sessionInfo.id = 0x3;
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_ERROR_PROVIDER_LIST_EXHAUSTED);

    // Get the session info by giving node_id
    sessionInfo.nodeId          = 0x1;
    auto pPafSessionInfo_nodeid = GetPAFInfo(PafInfoAccess::kAccNodeId, sessionInfo);
    pPafSessionInfo_nodeid->id  = 0x1;
    EXPECT_EQ(pPafSessionInfo_nodeid->nodeId, 0x1u);
    EXPECT_EQ(pPafSessionInfo_nodeid->discriminator, 0xF01);

    // Get the session info by giving the discriminator
    sessionInfo.discriminator = 0xF01;
    auto pPafSessionInfo_disc = GetPAFInfo(PafInfoAccess::kAccDisc, sessionInfo);
    EXPECT_NE(pPafSessionInfo_disc, nullptr);
    EXPECT_EQ(pPafSessionInfo_disc->nodeId, 0x1u);
    pPafSessionInfo_disc->id = 1;

    sessionInfo.discriminator = 0xF02;
    pPafSessionInfo_disc      = GetPAFInfo(PafInfoAccess::kAccDisc, sessionInfo);
    EXPECT_NE(pPafSessionInfo_disc, nullptr);
    EXPECT_EQ(pPafSessionInfo_disc->nodeId, 0x2u);
    EXPECT_EQ(pPafSessionInfo_disc->discriminator, 0xF02);
    pPafSessionInfo_disc->id = 2;

    // Get the session info by giving the session id
    sessionInfo.id          = 0x1;
    auto pPafSessionInfo_id = GetPAFInfo(PafInfoAccess::kAccSessionId, sessionInfo);
    EXPECT_NE(pPafSessionInfo_id, nullptr);
    EXPECT_EQ(pPafSessionInfo_id->nodeId, 0x1u);
    EXPECT_EQ(pPafSessionInfo_id->discriminator, 0xF01);

    // Remove the session
    sessionInfo.id = 0x1;
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    sessionInfo.id = 0x2;
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);

    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccNodeInfo, sessionInfo), CHIP_ERROR_NOT_IMPLEMENTED);
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestWiFiPAFLayer, CheckPafSessionKeyedOnDiscriminator)
{
    // A discriminator of 0 is in range, and it is also the value of kUndefinedNodeId,
    // so a caller that has only a discriminator must not borrow the nodeId key to
    // register the session.
    WiFiPAF::WiFiPAFSession sessionInfo = { .role = kWiFiPafRole_Subscriber, .discriminator = 0 };
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccDisc, sessionInfo), CHIP_NO_ERROR);

    // Adding the same discriminator again finds the existing slot rather than taking
    // a second one.
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccDisc, sessionInfo), CHIP_NO_ERROR);

    WiFiPAFSession * pSession = GetPAFInfo(PafInfoAccess::kAccDisc, sessionInfo);
    ASSERT_NE(pSession, nullptr);
    EXPECT_EQ(pSession->discriminator, 0);
    EXPECT_EQ(pSession->role, kWiFiPafRole_Subscriber);
    EXPECT_EQ(pSession->nodeId, kUndefinedNodeId);
    EXPECT_EQ(pSession->id, kUndefinedWiFiPafSessionId);

    // A second discriminator takes the other slot, and a third has nowhere to go.
    WiFiPAF::WiFiPAFSession secondInfo = { .role = kWiFiPafRole_Subscriber, .discriminator = 0xF01 };
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccDisc, secondInfo), CHIP_NO_ERROR);
    WiFiPAF::WiFiPAFSession thirdInfo = { .role = kWiFiPafRole_Subscriber, .discriminator = 0xF02 };
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccDisc, thirdInfo), CHIP_ERROR_PROVIDER_LIST_EXHAUSTED);

    // Removing by discriminator frees the slot it was added under.
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccDisc, sessionInfo), CHIP_NO_ERROR);
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccDisc, sessionInfo), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(GetPAFInfo(PafInfoAccess::kAccDisc, sessionInfo), nullptr);

    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccDisc, thirdInfo), CHIP_NO_ERROR);
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccDisc, secondInfo), CHIP_NO_ERROR);
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccDisc, thirdInfo), CHIP_NO_ERROR);
}

// Run under ASan to catch regressions of the heap-buffer-overflow read.
TEST_F(TestWiFiPAFLayer, GetPktSnRejectsShortFragment)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Ready;

    // Flag byte 0x2B sets kFragmentAck and kManagementOpcode, pushing SnOffset
    // to 3 (header + mgmt-op + ack). With a 3-byte buffer, dereferencing
    // pHead + 3 is a heap-buffer-overflow read.
    constexpr uint8_t kShortFragmentWithMaxFlags[] = { 0x2B, 0x8F, 0x2B };
    auto packet = System::PacketBufferHandle::NewWithData(kShortFragmentWithMaxFlags, sizeof(kShortFragmentWithMaxFlags));
    ASSERT_FALSE(packet.IsNull());

    EXPECT_EQ(newEndPoint->Receive(std::move(packet)), CHIP_ERROR_MESSAGE_INCOMPLETE);

    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
}

TEST_F(TestWiFiPAFLayer, CheckRunAsCommissioner)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Subscriber,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    EXPECT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    EXPECT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Ready;
    SetWiFiPAFState(State::kInitialized);
    EXPECT_EQ(GetWiFiPAFState(), State::kInitialized);

    EXPECT_EQ(newEndPoint->StartConnect(), CHIP_NO_ERROR);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Connected;

    // Send the capability request packet
    constexpr uint8_t bufCapReq[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    auto packetCapReq             = System::PacketBufferHandle::NewWithData(bufCapReq, sizeof(bufCapReq));
    EXPECT_EQ(SendMessage(sessionInfo, std::move(packetCapReq)), CHIP_NO_ERROR);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Receive the capability response packet
    constexpr uint8_t bufCapResp[] = { 0x65, 0x6c, 0x04, 0x5b, 0x01, 0x06 };
    auto packetCapResp             = System::PacketBufferHandle::NewWithData(bufCapResp, sizeof(bufCapResp));
    newEndPoint->mState            = WiFiPAFEndPoint::kState_Connecting;
    EXPECT_EQ(OnWiFiPAFMessageReceived(sessionInfo, std::move(packetCapResp)), true);

    // Send a packet
    auto buf = System::PacketBufferHandle::New(kTestPacketLength);
    buf->SetDataLength(kTestPacketLength);
    memset(buf->Start(), 0, buf->DataLength());
    EXPECT_EQ(SendMessage(sessionInfo, std::move(buf)), CHIP_NO_ERROR);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    constexpr uint8_t buf_rx[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage) |
            to_underlying(WiFiPAFTP::HeaderFlags::kFragmentAck),
        0x01,
        0x01,
        0x00,
        0x00, // payload
    };

    // Receive a pcaket
    auto packet_rx = System::PacketBufferHandle::NewWithData(buf_rx, sizeof(buf_rx));
    EXPECT_EQ(packet_rx->DataLength(), static_cast<size_t>(5));
    EXPECT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);

    EXPECT_EQ(EpDriveStandAloneAck(), CHIP_NO_ERROR);
    EXPECT_EQ(EpDoSendStandAloneAck(), CHIP_NO_ERROR);

    // Close the session
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
}

TEST_F(TestWiFiPAFLayer, CheckRunAsCommissionee)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    EXPECT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    EXPECT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Ready;

    // Receive the Capability_Request packet
    constexpr uint8_t bufCapReq[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    auto packetCapReq             = System::PacketBufferHandle::NewWithData(bufCapReq, sizeof(bufCapReq));
    EXPECT_EQ(OnWiFiPAFMessageReceived(sessionInfo, std::move(packetCapReq)), true);

    // Reply the Capability Response packet
    constexpr uint8_t bufCapResp[] = { 0x65, 0x6c, 0x04, 0x5b, 0x01, 0x06 };
    auto packetCapResp             = System::PacketBufferHandle::NewWithData(bufCapResp, sizeof(bufCapResp));
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);
    EXPECT_EQ(SendMessage(sessionInfo, std::move(packetCapResp)), CHIP_NO_ERROR);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Send a long packet
    auto buf = System::PacketBufferHandle::New(kTestPacketLengthLong);
    buf->SetDataLength(kTestPacketLengthLong);
    memset(buf->Start(), 0, buf->DataLength());
    EXPECT_EQ(SendMessage(sessionInfo, std::move(buf)), CHIP_NO_ERROR);
    EXPECT_EQ(EpGetTxState(), WiFiPAFTP::kState_InProgress);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);
    EXPECT_EQ(EpGetTxState(), WiFiPAFTP::kState_Complete);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Send a normal packet
    buf = System::PacketBufferHandle::New(kTestPacketLength);
    buf->SetDataLength(kTestPacketLength);
    memset(buf->Start(), 0, buf->DataLength());
    EXPECT_EQ(SendMessage(sessionInfo, std::move(buf)), CHIP_NO_ERROR);
    EXPECT_EQ(EpGetTxState(), WiFiPAFTP::kState_Complete);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Receive a packet, sn#1
    constexpr uint8_t buf_rx[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage) |
            to_underlying(WiFiPAFTP::HeaderFlags::kFragmentAck),
        0x01,
        0x01, // sn
        0x00,
        0x00, // payload
    };
    auto packet_rx = System::PacketBufferHandle::NewWithData(buf_rx, sizeof(buf_rx));
    EXPECT_EQ(packet_rx->DataLength(), static_cast<size_t>(5));
    EpSetRxNextSeqNum(1);
    EXPECT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);

    // Receive the duplicate packet
    packet_rx = System::PacketBufferHandle::NewWithData(buf_rx, sizeof(buf_rx));
    EXPECT_EQ(packet_rx->DataLength(), static_cast<size_t>(5));
    EXPECT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);

    // Test Reordering
    // Receive pkt sn#3
    constexpr uint8_t buf_rx_sn3[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage) |
            to_underlying(WiFiPAFTP::HeaderFlags::kFragmentAck),
        0x1,
        0x03, // sn
        0x00,
        0x00, // payload
    };
    packet_rx = System::PacketBufferHandle::NewWithData(buf_rx_sn3, sizeof(buf_rx_sn3));
    EXPECT_EQ(packet_rx->DataLength(), static_cast<size_t>(5));
    EXPECT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);

    // Receive pkt sn#2
    constexpr uint8_t buf_rx_sn2[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage) |
            to_underlying(WiFiPAFTP::HeaderFlags::kFragmentAck),
        0x01,
        0x02, // sn
        0x00,
        0x00, // payload
    };
    packet_rx = System::PacketBufferHandle::NewWithData(buf_rx_sn2, sizeof(buf_rx_sn2));
    EXPECT_EQ(packet_rx->DataLength(), static_cast<size_t>(5));
    EXPECT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);

    // Test, send chained packet
    constexpr uint8_t buf_chain[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage),
        0x01,
        0x01,
        0x00,
        0x00, // payload
    };
    auto packet_c1 = System::PacketBufferHandle::NewWithData(buf_chain, sizeof(buf_chain));
    auto packet_c2 = System::PacketBufferHandle::NewWithData(buf_chain, sizeof(buf_chain));
    packet_c1->AddToEnd(std::move(packet_c2));
    EXPECT_EQ(packet_c1->HasChainedBuffer(), true);
    EXPECT_EQ(newEndPoint->Send(std::move(packet_c1)), CHIP_NO_ERROR);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Test, Send the packet while resource is unavaialbe -> available
    mResourceAvailable   = false;
    auto packet_resource = System::PacketBufferHandle::NewWithData(buf_chain, sizeof(buf_chain));
    EXPECT_EQ(newEndPoint->Send(std::move(packet_resource)), CHIP_NO_ERROR);
    // break because resource is unavailable
    EXPECT_EQ(isSendQueueNull(), false);
    EXPECT_GT(GetResourceWaitCount(), 0);
    // Resource is available now
    mResourceAvailable = true;
    // PAF packets should be sent within a second

    System::Clock::Internal::RAIIMockClock clock;

    constexpr System::Clock::Seconds64 pauseSec = System::Clock::Seconds64(2);
    clock.SetMonotonic(pauseSec);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);
    // PAF packet has been sent
    EXPECT_EQ(isSendQueueNull(), true);
    EXPECT_EQ(GetResourceWaitCount(), 0);

    // Close the session
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
}

namespace {

constexpr uint32_t kPublishId                       = 1;
constexpr uint32_t kPeerSubscribeId                 = 7;
constexpr uint8_t kPeerAddr[kMACAddressLength]      = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c };
constexpr uint8_t kOtherPeerAddr[kMACAddressLength] = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3d };
constexpr uint8_t kHandshakeRequest[]               = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };

WiFiPAFSession RxFromPeer(uint32_t publishId, uint32_t peerId, const uint8_t (&peerAddr)[kMACAddressLength])
{
    WiFiPAFSession rxInfo = { .id = publishId, .peer_id = peerId };
    memcpy(rxInfo.peer_addr, peerAddr, kMACAddressLength);
    return rxInfo;
}

System::PacketBufferHandle Packet(const uint8_t * data, size_t length)
{
    return System::PacketBufferHandle::NewWithData(data, length);
}

// A publisher session with a publish id and no peer, as a platform adds when it starts to publish.
WiFiPAFSession PublisherSlot(WiFiPafRole role = kWiFiPafRole_Publisher)
{
    WiFiPAFSession slot = { .role = role, .id = kPublishId };
    return slot;
}

} // namespace

// A Commissioner can send its handshake request before the device has answered any of its Subscribe messages
// (a passive subscriber sends none), so no Replied event created the endpoint. The device creates it from the
// request, records the peer in the session, and answers.
TEST_F(TestWiFiPAFLayer, CommissioneeAcceptsHandshakeBeforeReplied)
{
    WiFiPAFSession slot = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    WiFiPAFSession rxInfo = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);

    EXPECT_TRUE(OnWiFiPAFMessageReceived(rxInfo, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));

    const WiFiPAFSession & recorded = PafInfoWithId(kPublishId);
    EXPECT_EQ(recorded.id, kPublishId);
    EXPECT_EQ(recorded.peer_id, kPeerSubscribeId);
    EXPECT_EQ(memcmp(recorded.peer_addr, kPeerAddr, kMACAddressLength), 0);
    // The handshake response (flags 0x65, opcode 0x6c) went out on the new endpoint.
    EXPECT_EQ(mSentCount, 1u);
    EXPECT_EQ(mLastSentStart, 0x656c);
    EXPECT_EQ(HandleWriteConfirmed(rxInfo, true), CHIP_NO_ERROR);

    // A retransmitted request reaches the same endpoint; no second endpoint is created.
    EXPECT_TRUE(OnWiFiPAFMessageReceived(rxInfo, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));
    EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS - 1));
}

// The session can hold a peer with no endpoint: a cancel failed and left the old peer. With no endpoint for the
// publish, the request is accepted and its sender becomes the session's peer.
TEST_F(TestWiFiPAFLayer, CommissioneeAcceptsHandshakeWhenSessionHoldsAPeerWithoutEndpoint)
{
    const uint8_t(*heldAddrs[])[kMACAddressLength] = { &kPeerAddr, &kOtherPeerAddr };
    const uint32_t heldPeerIds[]                   = { kPeerSubscribeId, kPeerSubscribeId + 1 };
    for (size_t i = 0; i < MATTER_ARRAY_SIZE(heldPeerIds); i++)
    {
        SCOPED_TRACE(i);
        Shutdown();
        ResetPafInfo();
        WiFiPAFSession slot = PublisherSlot();
        ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
        PafInfoWithId(kPublishId).peer_id = heldPeerIds[i];
        memcpy(PafInfoWithId(kPublishId).peer_addr, *heldAddrs[i], kMACAddressLength);
        WiFiPAFSession rxInfo = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);

        EXPECT_TRUE(OnWiFiPAFMessageReceived(rxInfo, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));
        EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, kPeerSubscribeId);
        EXPECT_EQ(memcmp(PafInfoWithId(kPublishId).peer_addr, kPeerAddr, kMACAddressLength), 0);
        EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS - 1));
    }
}

// Frames that are not a valid handshake request, or that do not belong to a publisher session, create no endpoint
// and leave the session unchanged.
TEST_F(TestWiFiPAFLayer, CommissioneeDropsFramesThatCannotStartASession)
{
    constexpr uint8_t kStandAloneAck[] = { 0x08, 0x01, 0x02 };
    constexpr uint8_t kBadCheckByte[]  = { 0x65, 0x6d, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    // Valid requests the endpoint rejects: window size 2, and an MTU of 1 byte.
    constexpr uint8_t kSmallWindow[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x02 };
    constexpr uint8_t kSmallMtu[]    = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x06 };
    const WiFiPAFSession fromPeer    = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);

    struct Case
    {
        const char * name;
        WiFiPafRole slotRole;
        uint32_t slotPeerId;
        WiFiPAFSession rxInfo;
        const uint8_t * data;
        size_t length;
    };
    const Case cases[] = {
        { "empty frame", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, fromPeer, kHandshakeRequest, 0 },
        { "stand-alone ack", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, fromPeer, kStandAloneAck, sizeof(kStandAloneAck) },
        { "short request", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, fromPeer, kHandshakeRequest, 2 },
        { "bad check byte", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, fromPeer, kBadCheckByte, sizeof(kBadCheckByte) },
        { "other publish id", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId,
          RxFromPeer(kPublishId + 1, kPeerSubscribeId, kPeerAddr), kHandshakeRequest, sizeof(kHandshakeRequest) },
        { "undefined publish id", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId,
          RxFromPeer(kUndefinedWiFiPafSessionId, kPeerSubscribeId, kPeerAddr), kHandshakeRequest, sizeof(kHandshakeRequest) },
        { "subscriber session", kWiFiPafRole_Subscriber, kUndefinedWiFiPafSessionId, fromPeer, kHandshakeRequest,
          sizeof(kHandshakeRequest) },
        { "window below minimum", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, fromPeer, kSmallWindow,
          sizeof(kSmallWindow) },
        { "MTU below minimum fragment size", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, fromPeer, kSmallMtu,
          sizeof(kSmallMtu) },
    };

    for (const Case & c : cases)
    {
        SCOPED_TRACE(c.name);
        ResetPafInfo();
        WiFiPAFSession slot = PublisherSlot(c.slotRole);
        ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
        PafInfoWithId(kPublishId).peer_id = c.slotPeerId;
        memcpy(PafInfoWithId(kPublishId).peer_addr, kPeerAddr, kMACAddressLength);
        const WiFiPAFSession before = PafInfoWithId(kPublishId);
        mCloseSessionCount          = 0;

        WiFiPAFSession rxInfo = c.rxInfo;
        EXPECT_FALSE(OnWiFiPAFMessageReceived(rxInfo, Packet(c.data, c.length)));
        // The publish is not cancelled.
        EXPECT_EQ(mCloseSessionCount, 0u);
        EXPECT_EQ(PafInfoWithId(kPublishId).role, before.role);
        EXPECT_EQ(PafInfoWithId(kPublishId).id, before.id);
        EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, before.peer_id);
        EXPECT_EQ(memcmp(PafInfoWithId(kPublishId).peer_addr, before.peer_addr, kMACAddressLength), 0);
        EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS));
    }
}

// When the endpoint cannot be created, the session keeps the peer it held, so a later request or Replied event
// from the new peer can still start the session.
TEST_F(TestWiFiPAFLayer, CommissioneeLeavesSessionUnchangedWhenEndpointCannotBeCreated)
{
    WiFiPAFSession slot = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    PafInfoWithId(kPublishId).peer_id = kPeerSubscribeId + 1;
    memcpy(PafInfoWithId(kPublishId).peer_addr, kOtherPeerAddr, kMACAddressLength);
    for (uint32_t i = 0; i < WIFIPAF_LAYER_NUM_PAF_ENDPOINTS; i++)
    {
        WiFiPAFSession other = { .role = kWiFiPafRole_Subscriber, .id = 100 + i };
        WiFiPAFEndPoint * ep = nullptr;
        ASSERT_EQ(NewEndPoint(&ep, other, other.role), CHIP_NO_ERROR);
    }
    WiFiPAFSession rxInfo = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);

    EXPECT_FALSE(OnWiFiPAFMessageReceived(rxInfo, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));
    EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, kPeerSubscribeId + 1);
    EXPECT_EQ(memcmp(PafInfoWithId(kPublishId).peer_addr, kOtherPeerAddr, kMACAddressLength), 0);
}

// A Replied event that arrives after the handshake request created the endpoint, for the same peer, creates
// nothing. A second Commissioner's request is dropped while that endpoint exists. A Replied event for the second
// Commissioner creates its endpoint and makes it the session's peer, so the first session does not survive it.
TEST_F(TestWiFiPAFLayer, CommissioneeRepliedAfterHandshakeCreatesNoSecondEndpoint)
{
    WiFiPAFSession slot = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    WiFiPAFSession rxInfo = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);
    ASSERT_TRUE(OnWiFiPAFMessageReceived(rxInfo, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));

    EXPECT_EQ(OnPublisherReplied(RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr)), CHIP_NO_ERROR);
    EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS - 1));

    WiFiPAFSession rxOther = RxFromPeer(kPublishId, kPeerSubscribeId + 1, kOtherPeerAddr);
    EXPECT_FALSE(OnWiFiPAFMessageReceived(rxOther, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));

    EXPECT_EQ(OnPublisherReplied(rxOther), CHIP_NO_ERROR);
    EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, kPeerSubscribeId + 1);
    EXPECT_EQ(memcmp(PafInfoWithId(kPublishId).peer_addr, kOtherPeerAddr, kMACAddressLength), 0);
    EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS - 2));
}

// A handshake request that shares no PAFTP version with the device still gets a response, which tells the
// Commissioner that no version was selected.
TEST_F(TestWiFiPAFLayer, CommissioneeAnswersHandshakeWithNoCommonVersion)
{
    constexpr uint8_t kNoVersions[] = { 0x65, 0x6c, 0x00, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    WiFiPAFSession slot             = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    WiFiPAFSession rxInfo = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);

    EXPECT_TRUE(OnWiFiPAFMessageReceived(rxInfo, Packet(kNoVersions, sizeof(kNoVersions))));
    EXPECT_EQ(mSentCount, 1u);
    EXPECT_EQ(mLastSentStart, 0x656c);
}

// An endpoint that a Replied event created closes when the peer's handshake request has a window or MTU it cannot
// use, and the publish is cancelled.
TEST_F(TestWiFiPAFLayer, CommissioneeEndpointClosesOnHandshakeItCannotUse)
{
    constexpr uint8_t kSmallWindow[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x02 };
    WiFiPAFSession slot              = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    ASSERT_EQ(OnPublisherReplied(RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr)), CHIP_NO_ERROR);
    mCloseSessionCount = 0;

    WiFiPAFSession rxInfo = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);
    EXPECT_FALSE(OnWiFiPAFMessageReceived(rxInfo, Packet(kSmallWindow, sizeof(kSmallWindow))));
    EXPECT_EQ(mSentCount, 0u);
    EXPECT_EQ(mCloseSessionCount, 1u);
    EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS));
}

// The platform reports a Replied event for a Subscribe it answered: the publisher session records the peer and
// gets an endpoint, which answers the peer's handshake request. A repeated event for the same peer creates nothing.
TEST_F(TestWiFiPAFLayer, CommissioneeRepliedStartsTheSession)
{
    WiFiPAFSession slot = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    const WiFiPAFSession reply = RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr);

    EXPECT_EQ(OnPublisherReplied(reply), CHIP_NO_ERROR);
    EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, kPeerSubscribeId);
    EXPECT_EQ(memcmp(PafInfoWithId(kPublishId).peer_addr, kPeerAddr, kMACAddressLength), 0);
    EXPECT_EQ(OnPublisherReplied(reply), CHIP_NO_ERROR);
    EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS - 1));

    WiFiPAFSession rxInfo = reply;
    EXPECT_TRUE(OnWiFiPAFMessageReceived(rxInfo, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));
    EXPECT_EQ(mSentCount, 1u);
    EXPECT_EQ(mLastSentStart, 0x656c);
}

// A Replied event for a publish id with no publisher session, or one that cannot get an endpoint, creates no
// endpoint and leaves the session unchanged.
TEST_F(TestWiFiPAFLayer, CommissioneeRepliedThatCannotStartASessionChangesNothing)
{
    struct Case
    {
        const char * name;
        WiFiPafRole slotRole;
        uint32_t replyId;
        CHIP_ERROR expected;
    };
    const Case cases[] = {
        { "other publish id", kWiFiPafRole_Publisher, kPublishId + 1, CHIP_ERROR_NOT_FOUND },
        { "undefined publish id", kWiFiPafRole_Publisher, kUndefinedWiFiPafSessionId, CHIP_ERROR_NOT_FOUND },
        { "subscriber session", kWiFiPafRole_Subscriber, kPublishId, CHIP_ERROR_NOT_FOUND },
    };
    for (const Case & c : cases)
    {
        SCOPED_TRACE(c.name);
        ResetPafInfo();
        WiFiPAFSession slot = PublisherSlot(c.slotRole);
        ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);

        EXPECT_EQ(OnPublisherReplied(RxFromPeer(c.replyId, kPeerSubscribeId, kPeerAddr)), c.expected);
        EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, kUndefinedWiFiPafSessionId);
        EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS));
    }

    // Publish id 0 is not a publish instance, even when a session carries it.
    ResetPafInfo();
    WiFiPAFSession zeroSlot = { .role = kWiFiPafRole_Publisher, .id = 0 };
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, zeroSlot), CHIP_NO_ERROR);
    EXPECT_EQ(OnPublisherReplied(RxFromPeer(0, kPeerSubscribeId, kPeerAddr)), CHIP_ERROR_NOT_FOUND);
    WiFiPAFSession rxZero = RxFromPeer(0, kPeerSubscribeId, kPeerAddr);
    EXPECT_FALSE(OnWiFiPAFMessageReceived(rxZero, Packet(kHandshakeRequest, sizeof(kHandshakeRequest))));
    EXPECT_EQ(PafInfoWithId(0).peer_id, kUndefinedWiFiPafSessionId);
    EXPECT_EQ(CountFreeEndPoints(), static_cast<size_t>(WIFIPAF_LAYER_NUM_PAF_ENDPOINTS));

    // Endpoint pool full.
    ResetPafInfo();
    WiFiPAFSession slot = PublisherSlot();
    ASSERT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, slot), CHIP_NO_ERROR);
    for (uint32_t i = 0; i < WIFIPAF_LAYER_NUM_PAF_ENDPOINTS; i++)
    {
        WiFiPAFSession other = { .role = kWiFiPafRole_Subscriber, .id = 100 + i };
        WiFiPAFEndPoint * ep = nullptr;
        ASSERT_EQ(NewEndPoint(&ep, other, other.role), CHIP_NO_ERROR);
    }
    EXPECT_EQ(OnPublisherReplied(RxFromPeer(kPublishId, kPeerSubscribeId, kPeerAddr)), CHIP_ERROR_ENDPOINT_POOL_FULL);
    EXPECT_EQ(PafInfoWithId(kPublishId).peer_id, kUndefinedWiFiPafSessionId);
}

// A message completed from the reorder queue that the transport rejects closes the endpoint,
// which empties the queue. The drain must stop there: decrementing the count afterwards wrapped
// it to 255, and the endpoint went back to the pool with that count.
TEST_F(TestWiFiPAFLayer, RejectedMessageFromReorderQueueLeavesQueueEmpty)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Ready;

    // Complete the PAFTP handshake.
    constexpr uint8_t bufCapReq[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    auto packetCapReq             = System::PacketBufferHandle::NewWithData(bufCapReq, sizeof(bufCapReq));
    EXPECT_EQ(OnWiFiPAFMessageReceived(sessionInfo, std::move(packetCapReq)), true);
    constexpr uint8_t bufCapResp[] = { 0x65, 0x6c, 0x04, 0x5b, 0x01, 0x06 };
    auto packetCapResp             = System::PacketBufferHandle::NewWithData(bufCapResp, sizeof(bufCapResp));
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);
    EXPECT_EQ(SendMessage(sessionInfo, std::move(packetCapResp)), CHIP_NO_ERROR);
    EXPECT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Two one-fragment messages: header flags, sequence number, message length, payload.
    constexpr uint8_t kStartEnd =
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage);
    constexpr uint8_t bufSn2[] = { kStartEnd, 0x02, 0x01, 0x00, 0xaa };
    constexpr uint8_t bufSn3[] = { kStartEnd, 0x03, 0x01, 0x00, 0xbb };
    EpSetRxNextSeqNum(2);

    // sn#3 arrives first and waits in the reorder queue for sn#2.
    EXPECT_EQ(newEndPoint->Receive(System::PacketBufferHandle::NewWithData(bufSn3, sizeof(bufSn3))), CHIP_NO_ERROR);
    EXPECT_EQ(EpGetItemsInReorderQueue(), 1);

    // sn#2 completes a message the transport rejects, which closes the endpoint.
    mRxError = CHIP_ERROR_INVALID_MESSAGE_LENGTH;
    EXPECT_EQ(newEndPoint->Receive(System::PacketBufferHandle::NewWithData(bufSn2, sizeof(bufSn2))),
              CHIP_ERROR_INVALID_MESSAGE_LENGTH);
    EXPECT_EQ(EpGetWiFiPafLayer(), nullptr);
    EXPECT_EQ(EpGetItemsInReorderQueue(), 0);

    // The next session on this endpoint starts with an empty reorder queue.
    WiFiPAFEndPoint * reused = nullptr;
    ASSERT_EQ(NewEndPoint(&reused, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_EQ(reused, newEndPoint);
    EXPECT_EQ(EpGetItemsInReorderQueue(), 0);
}

// Endpoints are reused from a pool through Init(), so a reorder-queue count left behind by an
// earlier session must not carry over to the next one.
TEST_F(TestWiFiPAFLayer, InitResetsReorderQueueCount)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * ep = nullptr;
    ASSERT_EQ(NewEndPoint(&ep, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(ep, nullptr);
    SetEndPoint(ep);
    ep->mState = WiFiPAFEndPoint::kState_Connected;
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
    ASSERT_EQ(EpGetWiFiPafLayer(), nullptr);

    // The value the wrap used to leave on a freed endpoint.
    EpSetItemsInReorderQueue(255);

    WiFiPAFEndPoint * reused = nullptr;
    ASSERT_EQ(NewEndPoint(&reused, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_EQ(reused, ep);
    EXPECT_EQ(EpGetItemsInReorderQueue(), 0);
}

// TODO: Currently, chip::System::Layer lacks a unified virtual test abstraction
// (such as `ServiceScheduledTimers()` or `StepEventLoop()`) allowing standalone unit
// test runners to synchronously dispatch expired timer callbacks across diverse platform
// implementations (POSIX Sockets, LwIP, FreeRTOS).
// Consequently, this test directly downcasts to `System::LayerSelectLoop` internals to manually
// extract and run pending timer entries, restricting execution exclusively to Sockets builds.
#if CHIP_SYSTEM_CONFIG_USE_SOCKETS
TEST_F(TestWiFiPAFLayer, ReceiveConnectionTimerTimeout)
{
    System::Clock::Internal::RAIIMockClock clock;

    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    EXPECT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);

    EXPECT_EQ(EpStartReceiveConnectionTimer(), CHIP_NO_ERROR);
    EXPECT_TRUE(EpHasReceiveConnectionTimer());

    // Advance mock clock past connection timeout deadline.
    clock.AdvanceMonotonic(System::Clock::Milliseconds64(PAFTP_CONN_RSP_TIMEOUT_MS + 100));

    // Directly drive the underlying POSIX select loop to dispatch the expired timer.
    static_cast<System::LayerSelectLoop &>(DeviceLayer::SystemLayer()).PrepareEvents();
    static_cast<System::LayerSelectLoop &>(DeviceLayer::SystemLayer()).HandleEvents();

    // Verify timer expired, flag cleared, and endpoint closed successfully.
    EXPECT_FALSE(EpHasReceiveConnectionTimer());

    EXPECT_EQ(EpGetWiFiPafLayer(), nullptr);
}
#endif // CHIP_SYSTEM_CONFIG_USE_SOCKETS

TEST_F(TestWiFiPAFLayer, ShutdownClosesStalledEndpoints)
{
    int closedReports = 0;
    SetPublisherSessionClosedHandler([](void * appState, uint32_t) { (*static_cast<int *>(appState))++; }, &closedReports);

    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    EXPECT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);

    Shutdown();

    // Verify the endpoint is closed and dissociated from the layer
    EXPECT_EQ(EpGetWiFiPafLayer(), nullptr);
    EXPECT_EQ(closedReports, 0);

    SetPublisherSessionClosedHandler(nullptr, nullptr);
}

// kSystemLayer_NumPacketBufs counts every PacketBuffer only for the CHIP heap and pool backends.
// On LwIP the value is set from lwIP's pbuf pool statistics, or does not exist with custom pools.
#if CHIP_SYSTEM_CONFIG_PROVIDE_STATISTICS && (CHIP_SYSTEM_PACKETBUFFER_FROM_CHIP_HEAP || CHIP_SYSTEM_PACKETBUFFER_FROM_CHIP_POOL)
// ClearAll() must release any PacketBufferHandle the endpoint still owns. Park one in a handle
// member, then check ClearAll() returns it to the pool.
TEST_F(TestWiFiPAFLayer, ClearAllReleasesOwnedBuffer)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Subscriber,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);

    auto * inUse                 = chip::System::Stats::GetResourcesInUse();
    const int baselinePacketBufs = inUse[chip::System::Stats::kSystemLayer_NumPacketBufs];

    // Park a live packet buffer in a handle member.
    auto buf = System::PacketBufferHandle::New(kTestPacketLength);
    ASSERT_FALSE(buf.IsNull());
    EXPECT_GT(static_cast<int>(inUse[chip::System::Stats::kSystemLayer_NumPacketBufs]), baselinePacketBufs);
    EpParkAckToSend(std::move(buf));

    EpClearAll();

    // The buffer must be back in the pool.
    EXPECT_EQ(static_cast<int>(inUse[chip::System::Stats::kSystemLayer_NumPacketBufs]), baselinePacketBufs);
}

// A Subscriber closed with a non-fatal error reaches ClearAll() via FinalizeClose without going
// through Free() (the endpoint is kept to signal close). A pending ack owned at that point must
// still be released.
TEST_F(TestWiFiPAFLayer, SubscriberNonFatalCloseReleasesPendingAck)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Subscriber,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Connected;

    auto * inUse                 = chip::System::Stats::GetResourcesInUse();
    const int baselinePacketBufs = inUse[chip::System::Stats::kSystemLayer_NumPacketBufs];

    // A pending stand-alone ack, as if queued when the close arrives.
    auto buf = System::PacketBufferHandle::New(kTestPacketLength);
    ASSERT_FALSE(buf.IsNull());
    EXPECT_GT(static_cast<int>(inUse[chip::System::Stats::kSystemLayer_NumPacketBufs]), baselinePacketBufs);
    EpParkAckToSend(std::move(buf));

    // Subscriber + non-fatal error: FinalizeClose skips Free(), then calls ClearAll().
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, CHIP_ERROR_INTERNAL);

    // The pending ack must be back in the pool.
    EXPECT_EQ(static_cast<int>(inUse[chip::System::Stats::kSystemLayer_NumPacketBufs]), baselinePacketBufs);

    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
}
#endif // CHIP_SYSTEM_CONFIG_PROVIDE_STATISTICS && CHIP heap or pool PacketBuffers

// FlushPendingAcks() exists so a pending ack can be forced out before the radio is
// occupied by Wi-Fi association. Letting the send-ack timer deliver it instead would
// transmit mid-association, where the frame is dropped and the peer is left with a
// sequence gap PAFTP cannot repair.
TEST_F(TestWiFiPAFLayer, FlushPendingAcksSendsPendingAckImmediately)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Ready;

    // Complete the PAFTP handshake first, otherwise the next packet received is
    // taken to be the capabilities request rather than data.
    constexpr uint8_t bufCapReq[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    auto packetCapReq             = System::PacketBufferHandle::NewWithData(bufCapReq, sizeof(bufCapReq));
    ASSERT_EQ(OnWiFiPAFMessageReceived(sessionInfo, std::move(packetCapReq)), true);
    constexpr uint8_t bufCapResp[] = { 0x65, 0x6c, 0x04, 0x5b, 0x01, 0x06 };
    auto packetCapResp             = System::PacketBufferHandle::NewWithData(bufCapResp, sizeof(bufCapResp));
    ASSERT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);
    ASSERT_EQ(SendMessage(sessionInfo, std::move(packetCapResp)), CHIP_NO_ERROR);
    ASSERT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    // Receiving a data fragment leaves an ack owed, deferred to the send-ack timer.
    constexpr uint8_t buf_rx[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage) |
            to_underlying(WiFiPAFTP::HeaderFlags::kFragmentAck),
        0x01,
        0x01, // sn
        0x00,
        0x00, // payload
    };
    auto packet_rx = System::PacketBufferHandle::NewWithData(buf_rx, sizeof(buf_rx));
    EpSetRxNextSeqNum(1);
    ASSERT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);
    ASSERT_TRUE(EpHasSendAckTimer());
    ASSERT_FALSE(EpStandAloneAckInFlight());

    FlushPendingAcks();

    // The ack has been handed to the transport and the timer disarmed, so nothing
    // is left to fire once association starts.
    EXPECT_TRUE(EpStandAloneAckInFlight());
    EXPECT_FALSE(EpHasSendAckTimer());

    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
}

// FlushPendingAcks() runs on every association, including the overwhelming majority
// with no PAF session and nothing owed. It must not send anything then: a stand-alone
// ack consumes a receive-window slot and must itself be acknowledged.
TEST_F(TestWiFiPAFLayer, FlushPendingAcksIsNoOpWhenNothingOwed)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    // No endpoints at all.
    FlushPendingAcks();

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);

    // Connected, but nothing received, so no ack is owed.
    newEndPoint->mState = WiFiPAFEndPoint::kState_Connected;
    FlushPendingAcks();
    EXPECT_FALSE(EpStandAloneAckInFlight());

    // An endpoint still handshaking must be skipped even with the send-ack timer armed: the peer
    // has no established window to ack into.
    newEndPoint->mState = WiFiPAFEndPoint::kState_Connecting;
    ASSERT_EQ(EpStartSendAckTimer(), CHIP_NO_ERROR);
    ASSERT_TRUE(EpHasSendAckTimer());
    FlushPendingAcks();
    EXPECT_FALSE(EpStandAloneAckInFlight());
    EXPECT_TRUE(EpHasSendAckTimer());

    newEndPoint->mState = WiFiPAFEndPoint::kState_Connected;
    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
}

// DrivePendingSends() covers the case FlushPendingAcks() cannot. Once the platform
// reports no transport resource, DriveStandAloneAck() has already stopped the send-ack timer and
// parked the ack, so the flush finds nothing to move.  Only DriveSending() gets that ack out, and
// without it the peer waits on a sequence number that never arrives.
TEST_F(TestWiFiPAFLayer, DrivePendingSendsReleasesAckParkedWhileResourceUnavailable)
{
    WiFiPAFSession sessionInfo = {
        .role          = kWiFiPafRole_Publisher,
        .id            = 1,
        .peer_id       = 1,
        .peer_addr     = { 0xd0, 0x17, 0x69, 0xee, 0x7f, 0x3c },
        .nodeId        = 1,
        .discriminator = 0xF00,
    };

    WiFiPAFEndPoint * newEndPoint = nullptr;
    ASSERT_EQ(NewEndPoint(&newEndPoint, sessionInfo, sessionInfo.role), CHIP_NO_ERROR);
    ASSERT_NE(newEndPoint, nullptr);
    SetEndPoint(newEndPoint);
    EXPECT_EQ(AddPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    newEndPoint->mState = WiFiPAFEndPoint::kState_Ready;

    constexpr uint8_t bufCapReq[] = { 0x65, 0x6c, 0x04, 0x00, 0x00, 0x00, 0x5e, 0x01, 0x06 };
    auto packetCapReq             = System::PacketBufferHandle::NewWithData(bufCapReq, sizeof(bufCapReq));
    ASSERT_EQ(OnWiFiPAFMessageReceived(sessionInfo, std::move(packetCapReq)), true);
    constexpr uint8_t bufCapResp[] = { 0x65, 0x6c, 0x04, 0x5b, 0x01, 0x06 };
    auto packetCapResp             = System::PacketBufferHandle::NewWithData(bufCapResp, sizeof(bufCapResp));
    ASSERT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);
    ASSERT_EQ(SendMessage(sessionInfo, std::move(packetCapResp)), CHIP_NO_ERROR);
    ASSERT_EQ(HandleWriteConfirmed(sessionInfo, true), CHIP_NO_ERROR);

    constexpr uint8_t buf_rx[] = {
        to_underlying(WiFiPAFTP::HeaderFlags::kStartMessage) | to_underlying(WiFiPAFTP::HeaderFlags::kEndMessage) |
            to_underlying(WiFiPAFTP::HeaderFlags::kFragmentAck),
        0x01,
        0x01, // sn
        0x00,
        0x00, // payload
    };
    auto packet_rx = System::PacketBufferHandle::NewWithData(buf_rx, sizeof(buf_rx));
    EpSetRxNextSeqNum(1);
    ASSERT_EQ(newEndPoint->Receive(std::move(packet_rx)), CHIP_NO_ERROR);
    ASSERT_TRUE(EpHasSendAckTimer());

    // The radio is busy, as it is for the whole of a Wi-Fi association.
    mResourceAvailable = false;
    FlushPendingAcks();

    // The timer is gone and the ack is parked, so a second flush cannot help.
    EXPECT_FALSE(EpHasSendAckTimer());
    EXPECT_TRUE(EpHasParkedAck());
    EXPECT_FALSE(EpStandAloneAckInFlight());
    EXPECT_GT(GetResourceWaitCount(), 0);
    FlushPendingAcks();
    EXPECT_FALSE(EpStandAloneAckInFlight());

    // Driving the sends once the radio is free again does get it out.
    mResourceAvailable = true;
    DrivePendingSends();
    EXPECT_TRUE(EpStandAloneAckInFlight());

    EXPECT_EQ(RmPafSession(PafInfoAccess::kAccSessionId, sessionInfo), CHIP_NO_ERROR);
    EpDoClose(kWiFiPAFCloseFlag_AbortTransmission, WIFIPAF_ERROR_APP_CLOSED_CONNECTION);
}

}; // namespace WiFiPAF
}; // namespace chip
