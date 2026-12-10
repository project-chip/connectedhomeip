#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

#include <pw_unit_test/framework.h>

#include <lib/core/CHIPError.h>
#include <lib/support/BitFlags.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/DLLUtil.h>
#include <lib/support/logging/CHIPLogging.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/SystemLayer.h>
#include <system/SystemPacketBuffer.h>

#include <ble/BleApplicationDelegate.h>
#include <ble/BleConfig.h>
#include <ble/BleError.h>
#include <ble/BleLayer.h>
#include <ble/BleLayerDelegate.h>
#include <ble/BlePlatformDelegate.h>
#include <ble/BleUUID.h>

namespace { // === test‑only constants ===
constexpr uint16_t kBleTestMtu           = 247;
constexpr uint16_t kBleTestFragmentSize  = 100;
constexpr uint16_t kBleTestScratchBufLen = 16;
} // namespace

namespace chip {
namespace Ble {

DLL_EXPORT BleLayerDelegate * mBleTransport = nullptr;

static unsigned int gConnCounter = 0;
template <typename T>
static inline typename std::enable_if<std::is_integral<T>::value, T>::type MakeConnObj(unsigned int n)
{
    return static_cast<T>(n);
}
template <typename T>
static inline typename std::enable_if<std::is_pointer<T>::value, T>::type MakeConnObj(unsigned int n)
{
    return reinterpret_cast<T>(static_cast<uintptr_t>(n));
}

static BLE_CONNECTION_OBJECT NextConnectionObject()
{
    return MakeConnObj<BLE_CONNECTION_OBJECT>(++gConnCounter);
}

/* Test fixture for testing BLEEndPoint behavior */
class TestBleEndPoint : public ::testing::Test, public BleApplicationDelegate, public BleLayerDelegate, public BlePlatformDelegate
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR);
        ASSERT_EQ(DeviceLayer::SystemLayer().Init(), CHIP_NO_ERROR);
    }
    static void TearDownTestSuite()
    {
        DeviceLayer::SystemLayer().Shutdown();
        Platform::MemoryShutdown();
    }
    void SetUp() override
    {
        CHIP_ERROR err = mBleLayer.Init(/* platformDelegate */ this, /* appDelegate */ this, &DeviceLayer::SystemLayer());
        ASSERT_EQ(err, CHIP_NO_ERROR);
        mBleLayer.mBleTransport = this;
        mBleTransport           = this;
        ResetCounters();
    }
    void TearDown() override
    {
        mBleTransport = nullptr;
        mBleLayer.Shutdown();
    }

    BLEEndPoint * CreateCentralEndPoint()
    {
        BLEEndPoint * ep              = nullptr;
        BLE_CONNECTION_OBJECT connObj = NextConnectionObject();
        CHIP_ERROR err                = mBleLayer.NewBleEndPoint(&ep, connObj, kBleRole_Central, /* autoClose */ true);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_NE(ep, nullptr);
        return ep;
    }

    CHIP_ERROR CompleteCentralHandshake(BLEEndPoint * ep)
    {
        ReturnErrorOnFailure(ep->StartConnect());

        if (!mSkipManualWriteConfirmation)
        {
            bool ok = mBleLayer.HandleWriteConfirmation(mPendingConnObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_1_UUID);
            VerifyOrReturnError(ok, CHIP_ERROR_INTERNAL);
        }

        if (!mSkipManualSubscribeComplete)
        {
            bool ok = mBleLayer.HandleSubscribeComplete(mPendingConnObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID);
            VerifyOrReturnError(ok, CHIP_ERROR_INTERNAL);
        }

        BleTransportCapabilitiesResponseMessage resp;
        resp.mSelectedProtocolVersion = CHIP_BLE_TRANSPORT_PROTOCOL_MIN_SUPPORTED_VERSION;
        resp.mFragmentSize            = kBleTestFragmentSize;
        resp.mWindowSize              = BLE_MAX_RECEIVE_WINDOW_SIZE;

        System::PacketBufferHandle buf = System::PacketBufferHandle::New(kBleTestScratchBufLen);
        ReturnErrorOnFailure(resp.Encode(buf));
        ReturnErrorOnFailure(ep->Receive(std::move(buf)));
        return CHIP_NO_ERROR;
    }

    static System::PacketBufferHandle MakeSingleFragmentBtpPacket(SequenceNumber_t seqNum, uint8_t payloadByte)
    {
        // Header: flags (1) + seq (1) + msgLen (2) + 1 byte payload = 5 bytes.
        System::PacketBufferHandle buf = System::PacketBufferHandle::New(5);
        if (buf.IsNull())
        {
            return buf;
        }
        uint8_t * p = buf->Start();
        BitFlags<BtpEngine::HeaderFlags> flags(BtpEngine::HeaderFlags::kStartMessage, BtpEngine::HeaderFlags::kEndMessage);
        p[0] = flags.Raw();
        p[1] = seqNum;
        p[2] = 1; // message length LSB
        p[3] = 0; // message length MSB
        p[4] = payloadByte;
        buf->SetDataLength(5);
        return buf;
    }

    static System::PacketBufferHandle MakeStandAloneAckBtpPacket(SequenceNumber_t ackNum, SequenceNumber_t seqNum)
    {
        System::PacketBufferHandle buf = System::PacketBufferHandle::New(kTransferProtocolStandaloneAckHeaderSize);
        if (buf.IsNull())
        {
            return buf;
        }
        uint8_t * p = buf->Start();
        p[0]        = static_cast<uint8_t>(BtpEngine::HeaderFlags::kFragmentAck);
        p[1]        = ackNum;
        p[2]        = seqNum;
        buf->SetDataLength(kTransferProtocolStandaloneAckHeaderSize);
        return buf;
    }

    static bool ExtractTxSequenceNumber(const System::PacketBufferHandle & buf, SequenceNumber_t & outSeqNum)
    {
        if (buf.IsNull() || buf->DataLength() < 2)
        {
            return false;
        }
        const uint8_t * p = buf->Start();
        BitFlags<BtpEngine::HeaderFlags> flags(p[0]);
        size_t seqOffset = flags.Has(BtpEngine::HeaderFlags::kFragmentAck) ? 2 : 1;
        if (buf->DataLength() <= seqOffset)
        {
            return false;
        }
        outSeqNum = p[seqOffset];
        return true;
    }

protected:
    void NotifyChipConnectionClosed(BLE_CONNECTION_OBJECT) override { mNotifyClosedCalls++; }
    void OnBleConnectionComplete(BLEEndPoint *) override {}
    void OnBleConnectionError(CHIP_ERROR) override {}
    void OnEndPointConnectComplete(BLEEndPoint * endPoint, CHIP_ERROR err) override
    {
        mLastEndPoint   = endPoint;
        mLastConnectErr = err;
        mConnectCompleteCalls++;
    }
    void OnEndPointMessageReceived(BLEEndPoint * endPoint, System::PacketBufferHandle && msg) override { mReceivedMessageCount++; }
    void OnEndPointConnectionClosed(BLEEndPoint * endPoint, CHIP_ERROR err) override
    {
        mLastCloseErr = err;
        mConnectionClosedCalls++;
    }
    CHIP_ERROR SetEndPoint(BLEEndPoint * endPoint) override
    {
        // This is called when a peripheral-side handshake is completed (on receiving Subscribe request).
        // We save the endpoint so we can test it in the future
        mLastEndPoint = endPoint;
        mSetEndPointCalls++;
        return CHIP_NO_ERROR;
    }

    uint16_t GetMTU(BLE_CONNECTION_OBJECT connObj) const override
    {
        if (mOnGetMTU)
        {
            return mOnGetMTU(connObj);
        }
        return kBleTestMtu;
    }
    CHIP_ERROR SubscribeCharacteristic(BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId,
                                       const ChipBleUUID * charId) override
    {
        mSubscribeCalls++;
        if (mOnSubscribeCharacteristic)
        {
            return mOnSubscribeCharacteristic(connObj, svcId, charId);
        }
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR UnsubscribeCharacteristic(BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId,
                                         const ChipBleUUID * charId) override
    {
        mUnsubscribeCalls++;
        if (mOnUnsubscribeCharacteristic)
        {
            return mOnUnsubscribeCharacteristic(connObj, svcId, charId);
        }
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR CloseConnection(BLE_CONNECTION_OBJECT connObj) override
    {
        mCloseConnectionCalls++;
        if (mOnCloseConnection)
        {
            return mOnCloseConnection(connObj);
        }
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SendWriteRequest(BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                                System::PacketBufferHandle buf) override
    {
        mWriteCount++;
        mPendingConnObj = connObj;
        mLastWriteBuf   = buf.Retain();
        if (mOnSendWriteRequest)
        {
            return mOnSendWriteRequest(connObj, svcId, charId, std::move(buf));
        }
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SendIndication(BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                              System::PacketBufferHandle buf) override
    {
        mIndicationCount++;
        mPendingConnObj = connObj;
        if (mOnSendIndication)
        {
            return mOnSendIndication(connObj, svcId, charId, std::move(buf));
        }
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR mLastConnectErr = CHIP_NO_ERROR;
    CHIP_ERROR mLastCloseErr   = CHIP_NO_ERROR;
    void ResetCounters()
    {
        mConnectCompleteCalls        = 0;
        mConnectionClosedCalls       = 0;
        mSetEndPointCalls            = 0;
        mNotifyClosedCalls           = 0;
        mReceivedMessageCount        = 0;
        mWriteCount                  = 0;
        mIndicationCount             = 0;
        mSubscribeCalls              = 0;
        mUnsubscribeCalls            = 0;
        mCloseConnectionCalls        = 0;
        mSkipManualWriteConfirmation = false;
        mSkipManualSubscribeComplete = false;
        mLastEndPoint                = nullptr;
        mLastWriteBuf                = nullptr;
        mPendingConnObj              = BLE_CONNECTION_UNINITIALIZED;
        mLastConnectErr              = CHIP_NO_ERROR;
        mLastCloseErr                = CHIP_NO_ERROR;
        mOnGetMTU                    = nullptr;
        mOnSubscribeCharacteristic   = nullptr;
        mOnUnsubscribeCharacteristic = nullptr;
        mOnCloseConnection           = nullptr;
        mOnSendWriteRequest          = nullptr;
        mOnSendIndication            = nullptr;
    }

    // Fixture state
    BleLayer mBleLayer;
    BLEEndPoint * mLastEndPoint = nullptr;                                // last endpoint delivered via delegate
    System::PacketBufferHandle mLastWriteBuf;                             // last buffer captured from a Write request
    BLE_CONNECTION_OBJECT mPendingConnObj = BLE_CONNECTION_UNINITIALIZED; // last connObj used in a platform callback
    int mConnectCompleteCalls             = 0;
    int mConnectionClosedCalls            = 0;
    int mSetEndPointCalls                 = 0;
    int mNotifyClosedCalls                = 0;
    int mReceivedMessageCount             = 0;
    int mWriteCount                       = 0;
    int mIndicationCount                  = 0;
    int mSubscribeCalls                   = 0;
    int mUnsubscribeCalls                 = 0;
    int mCloseConnectionCalls             = 0;
    bool mSkipManualWriteConfirmation     = false;
    bool mSkipManualSubscribeComplete     = false;

    mutable std::function<uint16_t(BLE_CONNECTION_OBJECT)> mOnGetMTU;
    std::function<CHIP_ERROR(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *)> mOnSubscribeCharacteristic;
    std::function<CHIP_ERROR(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *)> mOnUnsubscribeCharacteristic;
    std::function<CHIP_ERROR(BLE_CONNECTION_OBJECT)> mOnCloseConnection;
    std::function<CHIP_ERROR(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *, System::PacketBufferHandle)>
        mOnSendWriteRequest;
    std::function<CHIP_ERROR(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *, System::PacketBufferHandle)>
        mOnSendIndication;
};

/* ==================== Test Cases ==================== */

// Verify capability request is formed correctly on connect
TEST_F(TestBleEndPoint, StartConnectSendsCapabilitiesRequest)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    EXPECT_EQ(ep->StartConnect(), CHIP_NO_ERROR);
    ASSERT_FALSE(mLastWriteBuf.IsNull());
    BleTransportCapabilitiesRequestMessage req;
    ASSERT_EQ(BleTransportCapabilitiesRequestMessage::Decode(mLastWriteBuf, req), CHIP_NO_ERROR);
    EXPECT_EQ(req.mWindowSize, BLE_MAX_RECEIVE_WINDOW_SIZE);
    EXPECT_EQ(req.mMtu, static_cast<uint16_t>(kBleTestMtu));
    uint8_t majorSupported = req.mSupportedProtocolVersions[0] & 0x0F; // lower 4 bits of first byte
    EXPECT_EQ(majorSupported, static_cast<uint8_t>(CHIP_BLE_TRANSPORT_PROTOCOL_MAX_SUPPORTED_VERSION));

    ep->Abort(); // Abort the connection to clean up (since we didn't finish the handshake here)
}

// Confirm connect completion triggers delegate callback
TEST_F(TestBleEndPoint, HandleConnectCompleteTriggersCallback)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_EQ(CompleteCentralHandshake(ep), CHIP_NO_ERROR);
    EXPECT_EQ(mConnectCompleteCalls, 1);
    EXPECT_EQ(mLastConnectErr, CHIP_NO_ERROR);
    EXPECT_EQ(mConnectionClosedCalls, 0);
    EXPECT_EQ(ep->Send(System::PacketBufferHandle::New(0)), CHIP_NO_ERROR);
    ep->Abort();
}

// Ensure connection closure invokes proper cleanup callback
TEST_F(TestBleEndPoint, CloseFiresConnectionClosedCallback)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_EQ(CompleteCentralHandshake(ep), CHIP_NO_ERROR);
    EXPECT_EQ(mLastConnectErr, CHIP_NO_ERROR);
    ep->Close();
    EXPECT_EQ(mConnectionClosedCalls, 1);
}

// Re-entrant write confirmation inside StartConnect must not crash on null mSendQueue.
TEST_F(TestBleEndPoint, StartConnectWithReEntrantWriteConfirmation)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);

    mSkipManualWriteConfirmation = true;
    mOnSendWriteRequest          = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                                 System::PacketBufferHandle) {
        mOnSendWriteRequest = nullptr;
        EXPECT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, svcId, charId));
        return CHIP_NO_ERROR;
    };

    ASSERT_SUCCESS(CompleteCentralHandshake(ep));
    EXPECT_EQ(mSubscribeCalls, 1);
    EXPECT_EQ(mConnectCompleteCalls, 1);
    EXPECT_EQ(mLastConnectErr, CHIP_NO_ERROR);
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Connected);

    int writesBeforeSend = mWriteCount;
    ASSERT_SUCCESS(ep->Send(System::PacketBufferHandle::New(4)));
    EXPECT_EQ(mWriteCount, writesBeforeSend + 1);
    ep->Abort();
}

// Re-entrant HandleSubscribeComplete inside SubscribeCharacteristic must not leave kGattOperationInFlight stuck.
TEST_F(TestBleEndPoint, HandshakeWithReEntrantSubscribeCompleteDoesNotStallSending)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);

    mSkipManualSubscribeComplete = true;
    mOnSubscribeCharacteristic   = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId) {
        EXPECT_TRUE(mBleLayer.HandleSubscribeComplete(connObj, svcId, charId));
        return CHIP_NO_ERROR;
    };

    ASSERT_SUCCESS(CompleteCentralHandshake(ep));
    EXPECT_EQ(mConnectCompleteCalls, 1);
    EXPECT_EQ(mLastConnectErr, CHIP_NO_ERROR);

    int writesBeforeSend               = mWriteCount;
    System::PacketBufferHandle payload = System::PacketBufferHandle::New(8);
    ASSERT_FALSE(payload.IsNull());
    payload->SetDataLength(8);
    ASSERT_SUCCESS(ep->Send(std::move(payload)));
    EXPECT_EQ(mWriteCount, writesBeforeSend + 1);
    ep->Abort();
}

// Re-entrant write confirmation during a multi-fragment send must not see stale kSendAckTimerRunning.
TEST_F(TestBleEndPoint, SendMultiFragmentWithReEntrantWriteConfirmation)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    int writesBeforeSend = mWriteCount;
    mOnSendWriteRequest  = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                                 System::PacketBufferHandle) {
        EXPECT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, svcId, charId));
        return CHIP_NO_ERROR;
    };

    // Fragment size is kBleTestFragmentSize (100), so 250 bytes spans 3 fragments.
    System::PacketBufferHandle payload = System::PacketBufferHandle::New(250);
    ASSERT_FALSE(payload.IsNull());
    payload->SetDataLength(250);

    ASSERT_SUCCESS(ep->Send(std::move(payload)));
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Connected);
    EXPECT_EQ(mConnectionClosedCalls, 0);
    EXPECT_EQ(mWriteCount, writesBeforeSend + 3);
    ep->Abort();
}

// Re-entrant write confirmation and peer ACK inside SendWriteRequest must keep ack timer and window consistent.
TEST_F(TestBleEndPoint, SendWithReEntrantPeerAckKeepsWindowAndAckTimerConsistent)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    SequenceNumber_t nextPeerSeq = 1;
    int writesBeforeSend         = mWriteCount;
    bool injectPartialAck        = true;
    mOnSendWriteRequest          = [this, &nextPeerSeq, &injectPartialAck](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId,
                                                                  const ChipBleUUID * charId, System::PacketBufferHandle buf) {
        SequenceNumber_t txSeq = 0;
        EXPECT_TRUE(ExtractTxSequenceNumber(buf, txSeq));
        // Confirm the write so the next fragment transmits immediately while the outer send is still on the stack.
        EXPECT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, svcId, charId));
        if (injectPartialAck && txSeq == 0)
        {
            injectPartialAck = false;
            // Ack only seq 0 while seq 1 is already in flight, exercising RestartAckReceivedTimer and window adjustment.
            System::PacketBufferHandle ack = MakeStandAloneAckBtpPacket(0, nextPeerSeq++);
            EXPECT_FALSE(ack.IsNull());
            EXPECT_TRUE(mBleLayer.HandleIndicationReceived(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID, std::move(ack)));
        }
        return CHIP_NO_ERROR;
    };

    // 150 bytes spans 2 fragments (seq 0 and seq 1) with kBleTestFragmentSize == 100.
    System::PacketBufferHandle payload = System::PacketBufferHandle::New(150);
    ASSERT_FALSE(payload.IsNull());
    payload->SetDataLength(150);
    ASSERT_SUCCESS(ep->Send(std::move(payload)));
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Connected);
    EXPECT_EQ(mConnectionClosedCalls, 0);
    EXPECT_EQ(mWriteCount, writesBeforeSend + 2);

    // Ack seq 1 so the remote receive window reopens fully.
    System::PacketBufferHandle ack1 = MakeStandAloneAckBtpPacket(1, nextPeerSeq++);
    ASSERT_FALSE(ack1.IsNull());
    EXPECT_TRUE(mBleLayer.HandleIndicationReceived(mPendingConnObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID, std::move(ack1)));

    // Verify we can still send (BLE_MAX_RECEIVE_WINDOW_SIZE - 1) single-fragment messages without window exhaustion.
    mOnSendWriteRequest = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                                 System::PacketBufferHandle) {
        EXPECT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, svcId, charId));
        return CHIP_NO_ERROR;
    };
    int writesBeforeBurst = mWriteCount;
    constexpr int kBurst  = BLE_MAX_RECEIVE_WINDOW_SIZE - 1;
    for (int i = 0; i < kBurst; i++)
    {
        System::PacketBufferHandle msg = System::PacketBufferHandle::New(4);
        ASSERT_FALSE(msg.IsNull());
        msg->SetDataLength(4);
        ASSERT_SUCCESS(ep->Send(std::move(msg)));
    }
    EXPECT_EQ(mWriteCount, writesBeforeBurst + kBurst);
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Connected);
    ep->Abort();
}

// Re-entrant write confirmation inside DoSendStandAloneAck must free mAckToSend and not loop or duplicate.
TEST_F(TestBleEndPoint, StandAloneAckWithReEntrantWriteConfirmationDoesNotDuplicate)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    int standAloneAckWrites = 0;
    mOnSendWriteRequest     = [this, &standAloneAckWrites](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId,
                                                       const ChipBleUUID * charId, System::PacketBufferHandle) {
        standAloneAckWrites++;
        if (standAloneAckWrites < 10)
        {
            EXPECT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, svcId, charId));
        }
        return CHIP_NO_ERROR;
    };

    // Handshake consumed 1 slot of local receive window; deliver enough packets to reach immediate-ack threshold (1).
    constexpr int kPacketsToTriggerAck = BLE_MAX_RECEIVE_WINDOW_SIZE - 2;
    for (int i = 0; i < kPacketsToTriggerAck; i++)
    {
        System::PacketBufferHandle pkt = MakeSingleFragmentBtpPacket(static_cast<SequenceNumber_t>(i + 1), static_cast<uint8_t>(i));
        ASSERT_FALSE(pkt.IsNull());
        ASSERT_TRUE(mBleLayer.HandleIndicationReceived(mPendingConnObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID, std::move(pkt)));
    }

    EXPECT_EQ(mReceivedMessageCount, kPacketsToTriggerAck);
    EXPECT_EQ(standAloneAckWrites, 1);
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Connected);
    ep->Abort();
}

// Re-entrant HandleUnsubscribeComplete inside UnsubscribeCharacteristic (even if it returns an error) must free once.
TEST_F(TestBleEndPoint, CloseWithReEntrantUnsubscribeCompleteAndError)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    mOnUnsubscribeCharacteristic = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId) {
        EXPECT_TRUE(mBleLayer.HandleUnsubscribeComplete(connObj, svcId, charId));
        return BLE_ERROR_GATT_UNSUBSCRIBE_FAILED;
    };

    ep->Close();
    EXPECT_EQ(mUnsubscribeCalls, 1);
    EXPECT_EQ(mCloseConnectionCalls, 1);
    EXPECT_FALSE(ep->IsUnsubscribePending());
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Closed);
}

// Re-entrant HandleConnectionError(BLE_ERROR_GATT_UNSUBSCRIBE_FAILED) inside UnsubscribeCharacteristic must free immediately.
TEST_F(TestBleEndPoint, CloseWithReEntrantUnsubscribeErrorFreesImmediately)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    mOnUnsubscribeCharacteristic = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID *, const ChipBleUUID *) {
        mBleLayer.HandleConnectionError(connObj, BLE_ERROR_GATT_UNSUBSCRIBE_FAILED);
        return CHIP_NO_ERROR;
    };

    ep->Close();
    EXPECT_EQ(mUnsubscribeCalls, 1);
    EXPECT_EQ(mCloseConnectionCalls, 1);
    EXPECT_FALSE(ep->IsUnsubscribePending());
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Closed);
}

// Re-entrant disconnect inside GetMTU during StartConnect must keep endpoint alive until unwind finishes.
TEST_F(TestBleEndPoint, ReEntrantDisconnectDuringGetMTUInStartConnect)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);

    mOnGetMTU = [this](BLE_CONNECTION_OBJECT connObj) -> uint16_t {
        mBleLayer.HandleConnectionError(connObj, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
        return kBleTestMtu;
    };

    EXPECT_EQ(ep->StartConnect(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Closed);
    EXPECT_EQ(mConnectCompleteCalls, 1);
    EXPECT_EQ(mLastConnectErr, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
    EXPECT_EQ(mWriteCount, 0);
}

// Re-entrant disconnect inside SendWriteRequest during StartConnect must keep endpoint alive until unwind finishes.
TEST_F(TestBleEndPoint, ReEntrantDisconnectDuringSendWriteInStartConnect)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);

    mOnSendWriteRequest = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID *, const ChipBleUUID *,
                                 System::PacketBufferHandle) {
        mBleLayer.HandleConnectionError(connObj, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
        return BLE_ERROR_GATT_WRITE_FAILED;
    };

    EXPECT_EQ(ep->StartConnect(), BLE_ERROR_GATT_WRITE_FAILED);
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Closed);
    EXPECT_EQ(mConnectCompleteCalls, 1);
    EXPECT_EQ(mLastConnectErr, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
}

// Re-entrant pool lookup/close inside CloseConnection must not recurse or double-close the connection.
TEST_F(TestBleEndPoint, ReEntrantCloseInsideCloseConnectionDoesNotRecurse)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    ep->Close();
    ASSERT_TRUE(ep->IsUnsubscribePending());

    mOnCloseConnection = [this](BLE_CONNECTION_OBJECT connObj) {
        if (mCloseConnectionCalls < 5)
        {
            mBleLayer.HandleConnectionError(connObj, BLE_ERROR_GATT_UNSUBSCRIBE_FAILED);
            mBleLayer.CloseBleConnection(connObj);
        }
        return CHIP_NO_ERROR;
    };

    EXPECT_TRUE(mBleLayer.HandleUnsubscribeComplete(mPendingConnObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID));
    EXPECT_EQ(mCloseConnectionCalls, 1);
    EXPECT_FALSE(ep->IsUnsubscribePending());
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Closed);
}

// Peripheral sending an abort capabilities response with re-entrant indication confirmation must not crash or connect.
TEST_F(TestBleEndPoint, PeripheralSubscribeAbortWithReEntrantIndicationConfirmation)
{
    BLE_CONNECTION_OBJECT connObj = NextConnectionObject();

    // Build capabilities request with only an unsupported BTP version (1) so peripheral enters kState_Aborting.
    BleTransportCapabilitiesRequestMessage req;
    memset(&req, 0, sizeof(req));
    req.mMtu        = kBleTestMtu;
    req.mWindowSize = BLE_MAX_RECEIVE_WINDOW_SIZE;
    req.SetSupportedProtocolVersion(0, 1);

    System::PacketBufferHandle reqBuf = System::PacketBufferHandle::New(kBleTestScratchBufLen);
    ASSERT_FALSE(reqBuf.IsNull());
    ASSERT_SUCCESS(req.Encode(reqBuf));

    ASSERT_TRUE(mBleLayer.HandleWriteReceived(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_1_UUID, std::move(reqBuf)));

    mOnSendIndication = [this](BLE_CONNECTION_OBJECT c, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                               System::PacketBufferHandle) {
        EXPECT_TRUE(mBleLayer.HandleIndicationConfirmation(c, svcId, charId));
        return CHIP_NO_ERROR;
    };

    EXPECT_TRUE(mBleLayer.HandleSubscribeReceived(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID));
    EXPECT_EQ(mIndicationCount, 1);
    EXPECT_EQ(mSetEndPointCalls, 0);
    EXPECT_EQ(mNotifyClosedCalls, 1);
}

// Re-entrant disconnect during DriveSending inside Receive must not deliver the message or start timers on a closed endpoint.
TEST_F(TestBleEndPoint, ReEntrantDisconnectDuringReceiveDriveSending)
{
    BLEEndPoint * ep = CreateCentralEndPoint();
    ASSERT_NE(ep, nullptr);
    ASSERT_SUCCESS(CompleteCentralHandshake(ep));

    mOnSendWriteRequest = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID * svcId, const ChipBleUUID * charId,
                                 System::PacketBufferHandle) {
        EXPECT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, svcId, charId));
        return CHIP_NO_ERROR;
    };

    // Fill the remote receive window down to the no-ack threshold (1) and queue one extra message behind it.
    for (int i = 0; i < BLE_MAX_RECEIVE_WINDOW_SIZE; i++)
    {
        System::PacketBufferHandle msg = System::PacketBufferHandle::New(4);
        ASSERT_FALSE(msg.IsNull());
        msg->SetDataLength(4);
        ASSERT_SUCCESS(ep->Send(std::move(msg)));
    }

    // When the incoming ACK reopens the window and DriveSending transmits the queued message, disconnect re-entrantly.
    mOnSendWriteRequest = [this](BLE_CONNECTION_OBJECT connObj, const ChipBleUUID *, const ChipBleUUID *,
                                 System::PacketBufferHandle) {
        mBleLayer.HandleConnectionError(connObj, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
        return CHIP_NO_ERROR;
    };

    // Single-fragment data packet (seq 1, 1-byte payload) with piggybacked ACK for tx seq 0.
    // Header: flags (1) + ack (1) + seq (1) + msgLen (2) + payload (1) = 6 bytes.
    System::PacketBufferHandle pkt = System::PacketBufferHandle::New(6);
    ASSERT_FALSE(pkt.IsNull());
    uint8_t * p = pkt->Start();
    BitFlags<BtpEngine::HeaderFlags> flags(BtpEngine::HeaderFlags::kStartMessage, BtpEngine::HeaderFlags::kEndMessage,
                                           BtpEngine::HeaderFlags::kFragmentAck);
    p[0] = flags.Raw();
    p[1] = 0; // ack for tx seq 0
    p[2] = 1; // peer seq 1
    p[3] = 1; // message length LSB
    p[4] = 0; // message length MSB
    p[5] = 0x42;
    pkt->SetDataLength(6);

    EXPECT_TRUE(mBleLayer.HandleIndicationReceived(mPendingConnObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID, std::move(pkt)));
    EXPECT_EQ(ep->mState, BLEEndPoint::kState_Closed);
    EXPECT_EQ(mConnectionClosedCalls, 1);
    EXPECT_EQ(mLastCloseErr, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
    EXPECT_EQ(mReceivedMessageCount, 0);
}

} // namespace Ble
} // namespace chip
