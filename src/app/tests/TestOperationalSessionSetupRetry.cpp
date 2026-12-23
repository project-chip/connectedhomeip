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

#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/OperationalSessionSetup.h>
#include <app/tests/AppTestContext.h>
#include <credentials/GroupDataProviderImpl.h>
#include <lib/address_resolve/AddressResolve.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/Resolver.h>
#include <lib/support/CHIPMemString.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <protocols/secure_channel/CASEServer.h>
#include <system/SystemError.h>

#include <errno.h>
#include <functional>

#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

using namespace chip;
using namespace chip::Credentials;
using namespace chip::System::Clock::Literals;

namespace {

class SingleAddressDnssdResolver : public Dnssd::Resolver
{
public:
    void SetAddress(const Transport::PeerAddress & address) { mAddress = address; }
    void SetSystemLayer(System::Layer * systemLayer) { mSystemLayer = systemLayer; }

    CHIP_ERROR Init(Inet::EndPointManager<Inet::UDPEndPoint> *) override { return CHIP_NO_ERROR; }
    bool IsInitialized() override { return true; }
    void Shutdown() override {}
    void SetOperationalDelegate(Dnssd::OperationalResolveDelegate * delegate) override { mDelegate = delegate; }

    CHIP_ERROR ResolveNodeId(const PeerId & peerId) override
    {
        mPeerId = peerId;
        return mSystemLayer->ScheduleWork(DeliverResult, this);
    }

    void NodeIdResolutionNoLongerNeeded(const PeerId &) override {}
    CHIP_ERROR StartDiscovery(Dnssd::DiscoveryType, Dnssd::DiscoveryFilter, Dnssd::DiscoveryContext &) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
    CHIP_ERROR StopDiscovery(Dnssd::DiscoveryContext &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR ReconfirmRecord(const char *, Inet::IPAddress, Inet::InterfaceId) override { return CHIP_ERROR_NOT_IMPLEMENTED; }

private:
    static void DeliverResult(System::Layer *, void * context)
    {
        auto * self = static_cast<SingleAddressDnssdResolver *>(context);
        VerifyOrReturn(self->mDelegate != nullptr);

        Dnssd::ResolvedNodeData nodeData;
        nodeData.operationalData.peerId = self->mPeerId;
        Platform::CopyString(nodeData.resolutionData.hostName, "test-host");
        nodeData.resolutionData.port         = self->mAddress.GetPort();
        nodeData.resolutionData.interfaceId  = self->mAddress.GetInterface();
        nodeData.resolutionData.ipAddress[0] = self->mAddress.GetIPAddress();
        nodeData.resolutionData.numIPs       = 1;
        self->mDelegate->OnOperationalNodeResolved(nodeData);
    }

    System::Layer * mSystemLayer                  = nullptr;
    Dnssd::OperationalResolveDelegate * mDelegate = nullptr;
    Transport::PeerAddress mAddress;
    PeerId mPeerId;
};

class TestOperationalSessionSetupRetry : public Testing::AppContext, public OperationalSessionReleaseDelegate
{
public:
    void SetUp() override
    {
        AppContext::SetUp();
        VerifyOrReturn(!HasFailure());

        mGroupDataProvider.SetStorageDelegate(&mStorage);
        mGroupDataProvider.SetSessionKeystore(&GetSessionKeystore());
        ASSERT_SUCCESS(mGroupDataProvider.Init());
        // Alice and Bob are nodes of the same fabric, so they share one IPK.
        ASSERT_SUCCESS(SetIpk(*GetAliceFabric()));
        ASSERT_SUCCESS(SetIpk(*GetBobFabric()));

        ASSERT_SUCCESS(mCASEServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(),
                                                                 &GetFabricTable(), nullptr, nullptr, &mGroupDataProvider));

        mPreviousDnssdResolver = &Dnssd::Resolver::Instance();
        mDnssdResolver.SetSystemLayer(&GetSystemLayer());
        mDnssdResolver.SetAddress(GetAliceAddress());
        Dnssd::Resolver::SetInstance(mDnssdResolver);
        ASSERT_SUCCESS(AddressResolve::Resolver::Instance().Init(&GetSystemLayer()));
    }

    void TearDown() override
    {
        if (mSessionSetup != nullptr)
        {
            Platform::Delete(mSessionSetup);
            mSessionSetup = nullptr;
        }
        AddressResolve::Resolver::Instance().Shutdown();
        if (mPreviousDnssdResolver != nullptr)
        {
            Dnssd::Resolver::SetInstance(*mPreviousDnssdResolver);
        }
        mCASEServer.Shutdown();
        GetLoopback().mMessageSendError = CHIP_NO_ERROR;
        DrainAndServiceIO();
        mGroupDataProvider.Finish();
        AppContext::TearDown();
    }

    void ReleaseSession(OperationalSessionSetup * sessionSetup) override
    {
        EXPECT_EQ(sessionSetup, mSessionSetup);
        Platform::Delete(sessionSetup);
        mSessionSetup = nullptr;
    }

protected:
    void Connect(uint8_t attemptCount)
    {
        CASEClientInitParams params;
        params.sessionManager    = &GetSecureSessionManager();
        params.exchangeMgr       = &GetExchangeManager();
        params.fabricTable       = &GetFabricTable();
        params.groupDataProvider = &mGroupDataProvider;

        mSessionSetup = Platform::New<OperationalSessionSetup>(
            params, &mClientPool, ScopedNodeId(GetAliceFabric()->GetNodeId(), GetBobFabricIndex()), this);
        ASSERT_NE(mSessionSetup, nullptr);
        mSessionSetup->UpdateAttemptCount(attemptCount);
        mSessionSetup->AddRetryHandler(&mOnRetry);
        mSessionSetup->Connect(&mOnConnected, &mOnFailure);
    }

    // CASESession finishes Sigma2/Sigma3 processing on the platform work queue.
    void DriveUntil(System::Clock::Timeout maxWait, std::function<bool()> done)
    {
        const System::Clock::Timestamp start = System::SystemClock().GetMonotonicTimestamp();
        while (!done() && System::SystemClock().GetMonotonicTimestamp() - start < maxWait)
        {
            GetIOContext().DriveIOUntil(100_ms, done);
            EXPECT_SUCCESS(DeviceLayer::PlatformMgr().ScheduleWork(
                [](intptr_t) { EXPECT_SUCCESS(DeviceLayer::PlatformMgr().StopEventLoopTask()); }));
            DeviceLayer::PlatformMgr().RunEventLoop();
        }
    }

    void DriveUntilDone()
    {
        DriveUntil(10_s, [this] { return mConnectedCount > 0 || mFailureCount > 0; });
    }

    void FailSendsWith(CHIP_ERROR error) { GetLoopback().mMessageSendError = error; }

    static void OnConnected(void * context, Messaging::ExchangeManager &, const SessionHandle & session)
    {
        auto * self = static_cast<TestOperationalSessionSetupRetry *>(context);
        self->mConnectedCount++;
        self->mConnectedSessionIsCASE = session->IsSecureSession() &&
            session->AsSecureSession()->GetSecureSessionType() == Transport::SecureSession::Type::kCASE;
    }

    static void OnFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
    {
        auto * self = static_cast<TestOperationalSessionSetupRetry *>(context);
        self->mFailureCount++;
        self->mFailureError = error;
    }

    static void OnRetry(void * context, const ScopedNodeId &, CHIP_ERROR error, System::Clock::Seconds16)
    {
        auto * self = static_cast<TestOperationalSessionSetupRetry *>(context);
        self->mRetryCount++;
        self->mRetryError = error;
        if (self->mRouteComesUpOnRetry)
        {
            self->FailSendsWith(CHIP_NO_ERROR);
        }
    }

    const CHIP_ERROR kNoRouteToHost = CHIP_ERROR_POSIX(EHOSTUNREACH);

    bool mRouteComesUpOnRetry    = false;
    int mConnectedCount          = 0;
    bool mConnectedSessionIsCASE = false;
    int mFailureCount            = 0;
    CHIP_ERROR mFailureError     = CHIP_NO_ERROR;
    int mRetryCount              = 0;
    CHIP_ERROR mRetryError       = CHIP_NO_ERROR;

private:
    CHIP_ERROR SetIpk(const FabricInfo & fabricInfo)
    {
        GroupDataProvider::KeySet ipkKeySet(GroupDataProvider::kIdentityProtectionKeySetId,
                                            GroupDataProvider::SecurityPolicy::kTrustFirst, 1);
        memset(ipkKeySet.epoch_keys[0].key, 0x5a, sizeof(ipkKeySet.epoch_keys[0].key));

        uint8_t compressedId[sizeof(uint64_t)];
        MutableByteSpan compressedIdSpan(compressedId);
        ReturnErrorOnFailure(fabricInfo.GetCompressedFabricIdBytes(compressedIdSpan));
        return mGroupDataProvider.SetKeySet(fabricInfo.GetFabricIndex(), compressedIdSpan, ipkKeySet);
    }

    TestPersistentStorageDelegate mStorage;
    GroupDataProviderImpl mGroupDataProvider;
    CASEServer mCASEServer;
    CASEClientPool<2> mClientPool;
    SingleAddressDnssdResolver mDnssdResolver;
    Dnssd::Resolver * mPreviousDnssdResolver = nullptr;
    OperationalSessionSetup * mSessionSetup  = nullptr;

    Callback::Callback<OnDeviceConnected> mOnConnected{ OnConnected, this };
    Callback::Callback<OnDeviceConnectionFailure> mOnFailure{ OnFailure, this };
    Callback::Callback<OnDeviceConnectionRetry> mOnRetry{ OnRetry, this };
};

TEST_F(TestOperationalSessionSetupRetry, EstablishesSessionWhenRouteIsAvailable)
{
    Connect(1);
    DriveUntilDone();

    EXPECT_EQ(mConnectedCount, 1);
    EXPECT_TRUE(mConnectedSessionIsCASE);
    EXPECT_EQ(mFailureCount, 0);
    EXPECT_EQ(mRetryCount, 0);
}

TEST_F(TestOperationalSessionSetupRetry, NoRouteForSigma1SchedulesRetryWhenAttemptsRemain)
{
    FailSendsWith(kNoRouteToHost);
    Connect(2);

    DriveUntil(5_s, [this] { return mRetryCount > 0 || mFailureCount > 0; });
    EXPECT_EQ(mRetryCount, 1);
    EXPECT_EQ(mRetryError, kNoRouteToHost);
    EXPECT_EQ(mFailureCount, 0);

    DriveUntilDone();
    EXPECT_EQ(mRetryCount, 1);
    EXPECT_EQ(mFailureCount, 1);
    EXPECT_EQ(mFailureError, kNoRouteToHost);
    EXPECT_EQ(mConnectedCount, 0);
}

TEST_F(TestOperationalSessionSetupRetry, NoRouteForSigma1EstablishesSessionOnceRouteComesUp)
{
    FailSendsWith(kNoRouteToHost);
    mRouteComesUpOnRetry = true;
    Connect(2);
    DriveUntilDone();

    EXPECT_EQ(mRetryCount, 1);
    EXPECT_EQ(mFailureCount, 0);
    EXPECT_EQ(mConnectedCount, 1);
    EXPECT_TRUE(mConnectedSessionIsCASE);
}

TEST_F(TestOperationalSessionSetupRetry, NoRouteForSigma1FailsWhenNoAttemptsRemain)
{
    FailSendsWith(kNoRouteToHost);
    Connect(1);
    DriveUntilDone();

    EXPECT_EQ(mFailureCount, 1);
    EXPECT_EQ(mFailureError, kNoRouteToHost);
    EXPECT_EQ(mRetryCount, 0);
    EXPECT_EQ(mConnectedCount, 0);
}

// A Sigma1 that fails to send never reached the peer, so any send error is retried while attempts remain.
TEST_F(TestOperationalSessionSetupRetry, OtherSigma1SendErrorSchedulesRetryWhenAttemptsRemain)
{
    FailSendsWith(CHIP_ERROR_NO_MEMORY);
    Connect(2);

    DriveUntil(5_s, [this] { return mRetryCount > 0 || mFailureCount > 0; });
    EXPECT_EQ(mRetryCount, 1);
    EXPECT_EQ(mRetryError, CHIP_ERROR_NO_MEMORY);
    EXPECT_EQ(mFailureCount, 0);

    DriveUntilDone();
    EXPECT_EQ(mRetryCount, 1);
    EXPECT_EQ(mFailureCount, 1);
    EXPECT_EQ(mFailureError, CHIP_ERROR_NO_MEMORY);
    EXPECT_EQ(mConnectedCount, 0);
}

} // namespace

#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
