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

// A Node may keep its network configuration when its last fabric is removed, so it can be commissioned
// again with its network list full, and answer AddOrUpdateWiFiNetwork with BoundsExceeded.

#include <pw_unit_test/framework.h>

#include <app/ClusterStateCache.h>
#include <app/ReadClient.h>
#include <app/data-model/Encode.h>
#include <app/data-model/List.h>
#include <app/tests/AppTestContext.h>
#include <controller/AutoCommissioner.h>
#include <controller/CHIPDeviceController.h>
#include <controller/CommissioneeDeviceProxy.h>
#include <controller/CommissioningDelegate.h>
#include <controller/DevicePairingDelegate.h>
#include <controller/tests/AutoCommissionerTestAccess.h>
#include <controller/tests/DeviceCommissionerTestAccess.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/core/TLV.h>
#include <lib/support/ScopedMemoryBuffer.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <clusters/NetworkCommissioning/Attributes.h>
#include <clusters/NetworkCommissioning/Enums.h>
#include <clusters/NetworkCommissioning/Structs.h>

#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::Controller;
using namespace chip::Testing;

using NetworkCommissioning::NetworkCommissioningStatusEnum;

namespace {

constexpr NodeId kCommissioneeNodeId = 0x12344321;

const uint8_t kHomeSsid[]   = { 'h', 'o', 'm', 'e' };
const uint8_t kOldSsid[]    = { 'o', 'l', 'd' };
const uint8_t kOtherSsid[]  = { 'o', 't', 'h', 'e', 'r' };
const uint8_t kThirdSsid[]  = { 't', 'h', 'i', 'r', 'd' };
const uint8_t kFourthSsid[] = { 'f', 'o', 'u', 'r', 't', 'h' };
const uint8_t kFifthSsid[]  = { 'f', 'i', 'f', 't', 'h' };
const uint8_t kPassphrase[] = { 'p', 'a', 's', 's', 'w', 'o', 'r', 'd' };

class StageRecordingPairingDelegate : public DevicePairingDelegate
{
public:
    void OnCommissioningStageStart(PeerId peerId, CommissioningStage stageStarting) override { mStarted.push_back(stageStarting); }

    std::vector<CommissioningStage> mStarted;
};

// Stages are performed over a real PASE session that nothing answers, so each test reports the outcomes.
class AutoCommissionerFullWiFiNetworkListTest : public AppContext
{
protected:
    void SetUp() override
    {
        AppContext::SetUp();
        VerifyOrReturn(!HasFailure());

        mDeviceCommissioner.RegisterPairingDelegate(&mStages);
        mAccess.SetCommissioner(&mDeviceCommissioner);

        mCommissionee.Init({ &GetSecureSessionManager(), &GetExchangeManager() }, kCommissioneeNodeId,
                           Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6)));
        ASSERT_EQ(mCommissionee.SetConnected(GetSessionBobToAlice()), CHIP_NO_ERROR);
        mAccess.SetCommissioneeDeviceProxy(&mCommissionee);

        GetLoopback().mNumMessagesToDrop = LoopbackTransport::kUnlimitedMessageCount;
    }

    void TearDown() override
    {
        mDeviceAccess.CancelCommissioningInteractions();
        mAccess.SetCommissioneeDeviceProxy(nullptr);
        DrainAndServiceIO();
        // Closes exchanges still open on the session, such as the fail-safe disarm sent on cancellation,
        // while the exchange manager can still handle them.
        GetSecureSessionManager().ExpireAllSecureSessions();
        DrainAndServiceIO();
        GetLoopback().mNumMessagesToDrop = 0;
        AppContext::TearDown();
    }

    void ConfigureWiFi(EndpointId wifiEndpoint, EndpointId threadEndpoint = kInvalidEndpointId)
    {
        const uint8_t dataset[] = { 0x00 };
        CommissioningParameters params;
        params.SetWiFiCredentials(WiFiCredentials(ByteSpan(kHomeSsid), ByteSpan(kPassphrase)));
        if (threadEndpoint != kInvalidEndpointId)
        {
            params.SetThreadOperationalDataset(ByteSpan(dataset));
            params.SetSupportsConcurrentConnection(true);
        }
        ASSERT_EQ(mCommissioner.SetCommissioningParameters(params), CHIP_NO_ERROR);

        ReadCommissioningInfo & info = mAccess.GetDeviceCommissioningInfo();
        info.network.wifi.endpoint   = wifiEndpoint;
        info.network.thread.endpoint = threadEndpoint;
        if (threadEndpoint != kInvalidEndpointId)
        {
            ASSERT_TRUE(mAccess.IsSecondaryNetworkSupported());
            mAccess.TryPrimaryNetwork();
        }
    }

    void FinishStage(CHIP_ERROR err, CommissioningDelegate::CommissioningReport & report)
    {
        mDeviceAccess.CancelCommissioningInteractions();
        mStages.mStarted.clear();
        EXPECT_EQ(mCommissioner.CommissioningStepFinished(err, report), CHIP_NO_ERROR);
    }

    void FailWiFiNetworkSetup(NetworkCommissioningStatusEnum status)
    {
        CommissioningDelegate::CommissioningReport report;
        report.stageCompleted = kWiFiNetworkSetup;
        report.Set<NetworkCommissioningStatusInfo>(status, CharSpan());
        FinishStage(CHIP_ERROR_INTERNAL, report);
    }

    void FinishReadWiFiNetworks(const WiFiNetworksInfo & networks)
    {
        CommissioningDelegate::CommissioningReport report;
        report.stageCompleted = kReadWiFiNetworks;
        report.Set<WiFiNetworksInfo>(networks);
        FinishStage(CHIP_NO_ERROR, report);
    }

    void FinishStage(CommissioningStage stage, CHIP_ERROR err = CHIP_NO_ERROR)
    {
        CommissioningDelegate::CommissioningReport report;
        report.stageCompleted = stage;
        FinishStage(err, report);
    }

    CommissioningStage NextStage() const { return mStages.mStarted.empty() ? kError : mStages.mStarted.front(); }

    ByteSpan NetworkIDToRemove() { return mAccess.AccessParams().GetWiFiNetworkIDToRemove().ValueOr(ByteSpan()); }

    static WiFiNetworksInfo NetworkList(uint8_t maxNetworks, std::initializer_list<ByteSpan> networkIDs)
    {
        WiFiNetworksInfo networks;
        networks.maxNetworks = maxNetworks;
        for (auto networkID : networkIDs)
        {
            // As ParseWiFiNetworks does, count the networks past kMaxNetworks without keeping them.
            CHIP_ERROR err = networks.AddNetwork(networkID, /* connected = */ false);
            VerifyOrDie(err == CHIP_NO_ERROR || err == CHIP_ERROR_NO_MEMORY);
        }
        return networks;
    }

    StageRecordingPairingDelegate mStages;
    DeviceCommissioner mDeviceCommissioner{};
    DeviceCommissionerTestAccess mDeviceAccess{ &mDeviceCommissioner };
    CommissioneeDeviceProxy mCommissionee;
    AutoCommissioner mCommissioner{};
    AutoCommissionerTestAccess mAccess{ &mCommissioner };
};

TEST_F(AutoCommissionerFullWiFiNetworkListTest, BoundsExceededDoesNotEndTheAttempt)
{
    ConfigureWiFi(kRootEndpointId);

    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    EXPECT_NE(NextStage(), kCleanup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, BoundsExceededReadsTheWiFiNetworkList)
{
    ConfigureWiFi(/* wifiEndpoint = */ 2);

    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    EXPECT_EQ(NextStage(), kReadWiFiNetworks);
    EXPECT_EQ(mAccess.GetEndpoint(kReadWiFiNetworks), 2);
}

// All of them, not just enough to make room: a Node joins the networks on its list in order.
TEST_F(AutoCommissionerFullWiFiNetworkListTest, OtherNetworksAreRemovedBeforeRetrying)
{
    ConfigureWiFi(/* wifiEndpoint = */ 2);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    FinishReadWiFiNetworks(NetworkList(2, { ByteSpan(kOldSsid), ByteSpan(kOtherSsid) }));
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
    EXPECT_TRUE(NetworkIDToRemove().data_equal(ByteSpan(kOldSsid)));
    EXPECT_EQ(mAccess.GetEndpoint(kRemoveOtherWiFiNetwork), 2);

    FinishStage(kRemoveOtherWiFiNetwork);
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
    EXPECT_TRUE(NetworkIDToRemove().data_equal(ByteSpan(kOtherSsid)));

    FinishStage(kRemoveOtherWiFiNetwork);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, TheNetworkBeingCommissionedIsKept)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    FinishReadWiFiNetworks(NetworkList(2, { ByteSpan(kHomeSsid), ByteSpan(kOldSsid) }));
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
    EXPECT_TRUE(NetworkIDToRemove().data_equal(ByteSpan(kOldSsid)));

    FinishStage(kRemoveOtherWiFiNetwork);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, NothingToRemoveRetriesAnyway)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    FinishReadWiFiNetworks(NetworkList(1, {}));
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, FailingToReadTheListStillRetries)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    FinishStage(kReadWiFiNetworks, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, FailingToRemoveANetworkStillRetries)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    FinishReadWiFiNetworks(NetworkList(2, { ByteSpan(kOldSsid), ByteSpan(kOtherSsid) }));
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);

    FinishStage(kRemoveOtherWiFiNetwork, CHIP_ERROR_INTERNAL);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, FailingToRemoveANetworkDoesNotReadTheListAgain)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    FinishReadWiFiNetworks(NetworkList(
        6, { ByteSpan(kOldSsid), ByteSpan(kOtherSsid), ByteSpan(kThirdSsid), ByteSpan(kFourthSsid), ByteSpan(kFifthSsid) }));
    for (size_t i = 0; i < WiFiNetworksInfo::kMaxNetworks - 1; i++)
    {
        ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
        FinishStage(kRemoveOtherWiFiNetwork);
    }
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);

    FinishStage(kRemoveOtherWiFiNetwork, CHIP_ERROR_INTERNAL);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, NetworksPastTheFirstReadAreRemovedToo)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    const ByteSpan others[] = { ByteSpan(kOldSsid), ByteSpan(kOtherSsid), ByteSpan(kThirdSsid), ByteSpan(kFourthSsid),
                                ByteSpan(kFifthSsid) };
    FinishReadWiFiNetworks(NetworkList(6, { others[0], others[1], others[2], others[3], others[4] }));
    for (size_t i = 0; i < WiFiNetworksInfo::kMaxNetworks; i++)
    {
        ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
        EXPECT_TRUE(NetworkIDToRemove().data_equal(others[i]));
        FinishStage(kRemoveOtherWiFiNetwork);
    }
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    FinishReadWiFiNetworks(NetworkList(6, { others[4] }));
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
    EXPECT_TRUE(NetworkIDToRemove().data_equal(others[4]));

    FinishStage(kRemoveOtherWiFiNetwork);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, ReadingAgainStopsWhenTheListDoesNotGetShorter)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    const auto networks = NetworkList(
        6, { ByteSpan(kOldSsid), ByteSpan(kOtherSsid), ByteSpan(kThirdSsid), ByteSpan(kFourthSsid), ByteSpan(kFifthSsid) });
    FinishReadWiFiNetworks(networks);
    for (size_t i = 0; i < WiFiNetworksInfo::kMaxNetworks; i++)
    {
        ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);
        FinishStage(kRemoveOtherWiFiNetwork);
    }
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    // The Node answered every removal with success but still lists the same networks.
    FinishReadWiFiNetworks(networks);
    EXPECT_EQ(NextStage(), kWiFiNetworkSetup);
}

// StopPairing() completes the stage in progress with CHIP_ERROR_CANCELLED.
TEST_F(AutoCommissionerFullWiFiNetworkListTest, CancellingWhileReadingTheListEndsTheAttempt)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    FinishStage(kReadWiFiNetworks, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(NextStage(), kCleanup);
    EXPECT_EQ(mAccess.AccessParams().GetCompletionStatus().err, CHIP_ERROR_CANCELLED);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, CancellingWhileRemovingANetworkEndsTheAttempt)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    FinishReadWiFiNetworks(NetworkList(2, { ByteSpan(kOldSsid), ByteSpan(kOtherSsid) }));
    ASSERT_EQ(NextStage(), kRemoveOtherWiFiNetwork);

    FinishStage(kRemoveOtherWiFiNetwork, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(NextStage(), kCleanup);
    EXPECT_EQ(mAccess.AccessParams().GetCompletionStatus().err, CHIP_ERROR_CANCELLED);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, BoundsExceededAgainEndsTheAttemptWithItsStatus)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    FinishReadWiFiNetworks(NetworkList(1, { ByteSpan(kOldSsid) }));
    FinishStage(kRemoveOtherWiFiNetwork);
    ASSERT_EQ(NextStage(), kWiFiNetworkSetup);

    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    EXPECT_EQ(NextStage(), kCleanup);
    const CompletionStatus & status = mAccess.AccessParams().GetCompletionStatus();
    ASSERT_TRUE(status.networkCommissioningStatus.HasValue());
    EXPECT_EQ(status.networkCommissioningStatus.Value(), NetworkCommissioningStatusEnum::kBoundsExceeded);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, BoundsExceededAgainFailsOverToTheSecondaryNetwork)
{
    ConfigureWiFi(kRootEndpointId, /* threadEndpoint = */ 1);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);
    FinishReadWiFiNetworks(NetworkList(1, { ByteSpan(kOldSsid) }));
    FinishStage(kRemoveOtherWiFiNetwork);
    ASSERT_EQ(NextStage(), kWiFiNetworkSetup);

    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    EXPECT_TRUE(mAccess.TryingSecondaryNetwork());
    EXPECT_EQ(NextStage(), kThreadNetworkSetup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, OtherStatusesStillEndTheAttempt)
{
    ConfigureWiFi(kRootEndpointId);

    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kOutOfRange);
    EXPECT_EQ(NextStage(), kCleanup);
}

TEST_F(AutoCommissionerFullWiFiNetworkListTest, EachAttemptMakesRoomOnce)
{
    ConfigureWiFi(kRootEndpointId);
    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    ASSERT_EQ(NextStage(), kReadWiFiNetworks);

    mAccess.CleanupCommissioning();
    mAccess.SetCommissioneeDeviceProxy(&mCommissionee);
    ConfigureWiFi(kRootEndpointId);

    FailWiFiNetworkSetup(NetworkCommissioningStatusEnum::kBoundsExceeded);
    EXPECT_EQ(NextStage(), kReadWiFiNetworks);
}

constexpr EndpointId kWiFiEndpoint   = 0;
constexpr EndpointId kThreadEndpoint = 1;

class MockClusterStateCache : public ClusterStateCache
{
public:
    MockClusterStateCache() : ClusterStateCache(mCallback) {}

    template <typename AttrType>
    CHIP_ERROR SetAttribute(const ConcreteAttributePath & path, const AttrType & data)
    {
        Platform::ScopedMemoryBufferWithSize<uint8_t> handle;
        VerifyOrReturnError(handle.Calloc(1024), CHIP_ERROR_NO_MEMORY);
        TLV::ScopedBufferTLVWriter writer(std::move(handle), 1024);
        ReturnErrorOnFailure(DataModel::Encode(writer, TLV::AnonymousTag(), data));
        uint32_t writtenLength = writer.GetLengthWritten();
        ReturnErrorOnFailure(writer.Finalize(handle));

        TLV::ScopedBufferTLVReader reader;
        reader.Init(std::move(handle), writtenLength);
        ReturnErrorOnFailure(reader.Next());
        GetBufferedCallback().OnAttributeData(path, &reader, StatusIB());
        return CHIP_NO_ERROR;
    }

private:
    class NullCallback : public ClusterStateCache::Callback
    {
        void OnDone(ReadClient *) override {}
    };
    NullCallback mCallback;
};

class FakeDeviceProxy : public DeviceProxy
{
public:
    void Disconnect() override {}
    NodeId GetDeviceId() const override { return kCommissioneeNodeId; }
    Messaging::ExchangeManager * GetExchangeManager() const override { return nullptr; }
    Optional<SessionHandle> GetSecureSession() const override { return NullOptional; }

protected:
    bool IsSecureConnected() const override { return false; }
};

class RecordingCommissioningDelegate : public CommissioningDelegate
{
public:
    CHIP_ERROR SetCommissioningParameters(const CommissioningParameters & params) override { return CHIP_NO_ERROR; }
    const CommissioningParameters & GetCommissioningParameters() const override { return mParams; }
    void SetOperationalCredentialsDelegate(OperationalCredentialsDelegate *) override {}
    CHIP_ERROR StartCommissioning(DeviceCommissioner *, CommissioneeDeviceProxy *) override { return CHIP_NO_ERROR; }
    CHIP_ERROR CommissioningStepFinished(CHIP_ERROR err, CommissioningReport report) override
    {
        mStepsFinished++;
        mLastStage = report.stageCompleted;
        mLastError = err;
        if (report.Is<WiFiNetworksInfo>())
        {
            mNetworks         = report.Get<WiFiNetworksInfo>();
            mReportedNetworks = true;
        }
        return CHIP_NO_ERROR;
    }

    CommissioningParameters mParams;
    int mStepsFinished            = 0;
    CommissioningStage mLastStage = kError;
    CHIP_ERROR mLastError         = CHIP_NO_ERROR;
    bool mReportedNetworks        = false;
    WiFiNetworksInfo mNetworks;
};

class TestReadWiFiNetworks : public AppContext
{
protected:
    void SetUp() override
    {
        AppContext::SetUp();
        VerifyOrReturn(!HasFailure());

        mAccess.SetCommissioningDelegate(&mDelegate);
        mAccess.SetDeviceBeingCommissioned(&mDevice);
        mAccess.SetCommissioningStage(kReadWiFiNetworks);
        mAccess.SetReadWiFiNetworksEndpoint(kWiFiEndpoint);

        auto cache = Platform::MakeUnique<MockClusterStateCache>();
        ASSERT_NE(cache, nullptr);
        mCache = cache.get();
        mAccess.SetAttributeCache(Platform::UniquePtr<ClusterStateCache>(cache.release()));
        mReadClient = mAccess.StartReadClient(&GetExchangeManager());
    }

    template <size_t N>
    void SetNetworks(EndpointId endpoint, uint8_t maxNetworks,
                     const NetworkCommissioning::Structs::NetworkInfoStruct::Type (&networks)[N])
    {
        using namespace NetworkCommissioning::Attributes;
        ASSERT_EQ(mCache->SetAttribute(ConcreteAttributePath(endpoint, NetworkCommissioning::Id, MaxNetworks::Id), maxNetworks),
                  CHIP_NO_ERROR);
        ASSERT_EQ(mCache->SetAttribute(ConcreteAttributePath(endpoint, NetworkCommissioning::Id, Networks::Id),
                                       DataModel::List<const NetworkCommissioning::Structs::NetworkInfoStruct::Type>(networks)),
                  CHIP_NO_ERROR);
    }

    static NetworkCommissioning::Structs::NetworkInfoStruct::Type Network(ByteSpan networkID, bool connected)
    {
        NetworkCommissioning::Structs::NetworkInfoStruct::Type network;
        network.networkID = networkID;
        network.connected = connected;
        return network;
    }

    void FinishRead() { static_cast<ReadClient::Callback &>(mCommissioner).OnDone(mReadClient); }

    FakeDeviceProxy mDevice;
    RecordingCommissioningDelegate mDelegate;
    DeviceCommissioner mCommissioner{};
    DeviceCommissionerTestAccess mAccess{ &mCommissioner };
    MockClusterStateCache * mCache = nullptr;
    ReadClient * mReadClient       = nullptr;
};

TEST_F(TestReadWiFiNetworks, ReportsTheWiFiNetworkList)
{
    const NetworkCommissioning::Structs::NetworkInfoStruct::Type wifiNetworks[] = { Network(ByteSpan(kOldSsid), true),
                                                                                    Network(ByteSpan(kOtherSsid), false) };
    SetNetworks(kWiFiEndpoint, 2, wifiNetworks);

    FinishRead();
    ASSERT_EQ(mDelegate.mStepsFinished, 1);
    EXPECT_EQ(mDelegate.mLastStage, kReadWiFiNetworks);
    EXPECT_EQ(mDelegate.mLastError, CHIP_NO_ERROR);
    ASSERT_TRUE(mDelegate.mReportedNetworks);
    EXPECT_EQ(mDelegate.mNetworks.maxNetworks, 2);
    ASSERT_EQ(mDelegate.mNetworks.networkCount, 2u);
    ASSERT_EQ(mDelegate.mNetworks.storedCount, 2u);
    EXPECT_TRUE(mDelegate.mNetworks.networks[0].NetworkID().data_equal(ByteSpan(kOldSsid)));
    EXPECT_TRUE(mDelegate.mNetworks.networks[0].connected);
    EXPECT_TRUE(mDelegate.mNetworks.networks[1].NetworkID().data_equal(ByteSpan(kOtherSsid)));
    EXPECT_FALSE(mDelegate.mNetworks.networks[1].connected);
}

TEST_F(TestReadWiFiNetworks, IgnoresOtherEndpoints)
{
    const uint8_t extendedPanId[]                                                 = { 1, 2, 3, 4, 5, 6, 7, 8 };
    const NetworkCommissioning::Structs::NetworkInfoStruct::Type threadNetworks[] = { Network(ByteSpan(extendedPanId), false) };
    const NetworkCommissioning::Structs::NetworkInfoStruct::Type wifiNetworks[]   = { Network(ByteSpan(kOldSsid), false) };
    SetNetworks(kThreadEndpoint, 1, threadNetworks);
    SetNetworks(kWiFiEndpoint, 1, wifiNetworks);

    FinishRead();
    ASSERT_TRUE(mDelegate.mReportedNetworks);
    EXPECT_EQ(mDelegate.mNetworks.maxNetworks, 1);
    ASSERT_EQ(mDelegate.mNetworks.storedCount, 1u);
    EXPECT_TRUE(mDelegate.mNetworks.networks[0].NetworkID().data_equal(ByteSpan(kOldSsid)));
}

TEST_F(TestReadWiFiNetworks, FailedReadFailsTheStage)
{
    static_cast<ReadClient::Callback &>(mCommissioner).OnError(CHIP_ERROR_TIMEOUT);
    FinishRead();

    ASSERT_EQ(mDelegate.mStepsFinished, 1);
    EXPECT_EQ(mDelegate.mLastStage, kReadWiFiNetworks);
    EXPECT_EQ(mDelegate.mLastError, CHIP_ERROR_TIMEOUT);
    EXPECT_FALSE(mDelegate.mReportedNetworks);
}

} // namespace
