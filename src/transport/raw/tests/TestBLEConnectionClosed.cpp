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
 *      Unit tests for how the BLE transport reports the BLE connection it sends on closing.
 */

#include <cstdint>
#include <type_traits>
#include <utility>

#include <pw_unit_test/framework.h>

#include <lib/core/CHIPCore.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <platform/CHIPDeviceLayer.h>
#include <transport/raw/BLE.h>

#if CONFIG_NETWORK_LAYER_BLE

namespace chip {
namespace Transport {
namespace {

using namespace chip::Ble;

constexpr uint16_t kTestMtu          = 247;
constexpr uint16_t kTestFragmentSize = 100;

unsigned int gConnCounter = 0;

template <typename T>
typename std::enable_if<std::is_integral<T>::value, T>::type MakeConnObj(unsigned int n)
{
    return static_cast<T>(n);
}

template <typename T>
typename std::enable_if<std::is_pointer<T>::value, T>::type MakeConnObj(unsigned int n)
{
    return reinterpret_cast<T>(static_cast<uintptr_t>(n));
}

BLE_CONNECTION_OBJECT NextConnectionObject()
{
    return MakeConnObj<BLE_CONNECTION_OBJECT>(++gConnCounter);
}

class RecordingTransportDelegate : public RawTransportDelegate
{
public:
    void HandleMessageReceived(const PeerAddress & peerAddress, System::PacketBufferHandle && msg,
                               MessageTransportContext * ctxt) override
    {}

    void HandleBleConnectionClosed(CHIP_ERROR conErr) override
    {
        mBleConnectionClosedCalls++;
        mLastBleConnectionClosedError = conErr;
    }

    int mBleConnectionClosedCalls            = 0;
    CHIP_ERROR mLastBleConnectionClosedError = CHIP_NO_ERROR;
};

class TestBLEConnectionClosed : public ::testing::Test, public BleApplicationDelegate, public BlePlatformDelegate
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
        ASSERT_EQ(mBleLayer.Init(/* platformDelegate */ this, /* appDelegate */ this, &DeviceLayer::SystemLayer()), CHIP_NO_ERROR);
        ASSERT_EQ(mTransport.Init(BleListenParameters(&mBleLayer)), CHIP_NO_ERROR);
        mTransport.SetDelegate(&mDelegate);
    }

    void TearDown() override
    {
        mTransport.Close();
        mBleLayer.Shutdown();
    }

    // Connects to a peripheral over connObj as the central, the commissioner's role, and completes the
    // BTP handshake, so the transport sends on the resulting end point.
    void ConnectAsCentral(BLE_CONNECTION_OBJECT connObj)
    {
        ASSERT_EQ(mBleLayer.NewBleConnectionByObject(connObj), CHIP_NO_ERROR);
        ASSERT_TRUE(mBleLayer.HandleWriteConfirmation(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_1_UUID));
        ASSERT_TRUE(mBleLayer.HandleSubscribeComplete(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID));

        BleTransportCapabilitiesResponseMessage resp;
        resp.mSelectedProtocolVersion = CHIP_BLE_TRANSPORT_PROTOCOL_MIN_SUPPORTED_VERSION;
        resp.mFragmentSize            = kTestFragmentSize;
        resp.mWindowSize              = BLE_MAX_RECEIVE_WINDOW_SIZE;
        auto buf                      = System::PacketBufferHandle::New(16);
        ASSERT_FALSE(buf.IsNull());
        ASSERT_EQ(resp.Encode(buf), CHIP_NO_ERROR);
        ASSERT_TRUE(mBleLayer.HandleIndicationReceived(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID, std::move(buf)));
    }

    // Accepts a central's connection over connObj as the peripheral, the commissionee's role.
    void AcceptAsPeripheral(BLE_CONNECTION_OBJECT connObj)
    {
        const uint8_t capReq[] = { 0x65, 0x6c, 0x54, 0x00, 0x00, 0x00, 0xc8, 0x00, BLE_MAX_RECEIVE_WINDOW_SIZE };
        ASSERT_TRUE(mBleLayer.HandleWriteReceived(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_1_UUID,
                                                  System::PacketBufferHandle::NewWithData(capReq, sizeof(capReq))));
        ASSERT_TRUE(mBleLayer.HandleSubscribeReceived(connObj, &CHIP_BLE_SVC_ID, &CHIP_BLE_CHAR_2_UUID));
    }

    // BleApplicationDelegate
    void NotifyChipConnectionClosed(BLE_CONNECTION_OBJECT connObj) override {}

    // BlePlatformDelegate
    CHIP_ERROR SubscribeCharacteristic(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR UnsubscribeCharacteristic(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR CloseConnection(BLE_CONNECTION_OBJECT) override { return CHIP_NO_ERROR; }
    uint16_t GetMTU(BLE_CONNECTION_OBJECT) const override { return kTestMtu; }
    CHIP_ERROR SendIndication(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *, System::PacketBufferHandle) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SendWriteRequest(BLE_CONNECTION_OBJECT, const ChipBleUUID *, const ChipBleUUID *,
                                System::PacketBufferHandle) override
    {
        return CHIP_NO_ERROR;
    }

    BleLayer mBleLayer;
    BLE<1> mTransport;
    RecordingTransportDelegate mDelegate;
};

// The central's link dropping, for example on a supervision timeout, is passed up with its error, so the
// sessions carried over it can end now rather than at their response timeouts.
TEST_F(TestBLEConnectionClosed, CentralLinkLossIsReported)
{
    auto connObj = NextConnectionObject();
    ConnectAsCentral(connObj);

    mBleLayer.HandleConnectionError(connObj, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);

    EXPECT_EQ(mDelegate.mBleConnectionClosedCalls, 1);
    EXPECT_EQ(mDelegate.mLastBleConnectionClosedError, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
}

// Closing the connection on purpose, as the commissioner does once it is done with BLE, is not a failure.
TEST_F(TestBLEConnectionClosed, LocalCloseIsNotReported)
{
    ConnectAsCentral(NextConnectionObject());

    mBleLayer.CloseAllBleConnections();

    EXPECT_EQ(mDelegate.mBleConnectionClosedCalls, 0);
}

// Only the end point the transport sends on carries its sessions. Another end point closing leaves the
// transport, and the sessions on its own end point, alone.
TEST_F(TestBLEConnectionClosed, OnlyTheTransportsOwnEndPointIsReported)
{
    auto connObj = NextConnectionObject();
    ConnectAsCentral(connObj);

    // An end point other than the one the transport sends on.
    alignas(BLEEndPoint) uint8_t otherEndPointStorage[sizeof(BLEEndPoint)] = {};
    auto * otherEndPoint                                                   = reinterpret_cast<BLEEndPoint *>(otherEndPointStorage);
    static_cast<BleLayerDelegate &>(mTransport).OnEndPointConnectionClosed(otherEndPoint, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
    EXPECT_EQ(mDelegate.mBleConnectionClosedCalls, 0);

    // The transport's own end point is still tracked, so its loss is reported.
    mBleLayer.HandleConnectionError(connObj, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);
    EXPECT_EQ(mDelegate.mBleConnectionClosedCalls, 1);
}

// On the commissionee the PASE session holds the fail-safe, and a non-concurrent commissionee drops BLE on
// purpose after answering ConnectNetwork, so a peripheral link loss is not passed up.
TEST_F(TestBLEConnectionClosed, PeripheralLinkLossIsNotReported)
{
    auto connObj = NextConnectionObject();
    AcceptAsPeripheral(connObj);

    mBleLayer.HandleConnectionError(connObj, BLE_ERROR_REMOTE_DEVICE_DISCONNECTED);

    EXPECT_EQ(mDelegate.mBleConnectionClosedCalls, 0);
}

} // namespace
} // namespace Transport
} // namespace chip

#endif // CONFIG_NETWORK_LAYER_BLE
