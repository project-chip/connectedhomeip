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

// What an operational session setup does when sending Sigma1 fails because there is no route to the
// peer yet, as happens right after a Thread device joins and before the controller has a route to it.
// The setup runs against a real CASE responder over the loopback transport, so a retry that gets
// through establishes a session.

#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/DefaultSessionKeystore.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/Resolver.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <platform/CHIPDeviceLayer.h>
#include <protocols/secure_channel/CASEServer.h>
#include <system/RAIIMockClock.h>

#include <chrono>
#include <errno.h>
#include <vector>

using namespace chip;
using namespace chip::System::Clock::Literals;

namespace {

#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

// What the commissioner asks for when it looks for the device on its operational network.
constexpr uint8_t kCommissionerAttemptCount = 3;

// How many times a send that finds no route is retried before giving up: the backoff doubles from
// the initial delay up to the maximum, then stops.
constexpr int kNoRouteRetries = CHIP_DEVICE_CONFIG_AUTOMATIC_CASE_RETRY_MAX_BACKOFF + 1;

const CHIP_ERROR kNoRoute = CHIP_ERROR_POSIX(EHOSTUNREACH);

// Operational discovery that answers every lookup of the peer, when the test says so, with one
// address, and records when each lookup started.
class AnsweringResolver : public Dnssd::Resolver
{
public:
    CHIP_ERROR Init(Inet::EndPointManager<Inet::UDPEndPoint> *) override { return CHIP_NO_ERROR; }
    bool IsInitialized() override { return true; }
    void Shutdown() override {}
    void SetOperationalDelegate(Dnssd::OperationalResolveDelegate * delegate) override { mDelegate = delegate; }
    CHIP_ERROR ResolveNodeId(const PeerId & peerId) override
    {
        lookupStartTimes.push_back(System::SystemClock().GetMonotonicTimestamp());
        mPendingPeer = peerId;
        mPending     = true;
        return CHIP_NO_ERROR;
    }
    void NodeIdResolutionNoLongerNeeded(const PeerId &) override { mPending = false; }
    CHIP_ERROR StartDiscovery(Dnssd::DiscoveryType, Dnssd::DiscoveryFilter, Dnssd::DiscoveryContext &) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
    CHIP_ERROR StopDiscovery(Dnssd::DiscoveryContext &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR ReconfirmRecord(const char *, Inet::IPAddress, Inet::InterfaceId) override { return CHIP_ERROR_NOT_IMPLEMENTED; }

    void AnswerPendingLookup()
    {
        if (!mPending || mDelegate == nullptr)
        {
            return;
        }
        mPending = false;

        Dnssd::ResolvedNodeData data;
        data.operationalData.peerId     = mPendingPeer;
        data.resolutionData.port        = CHIP_PORT;
        data.resolutionData.interfaceId = Inet::InterfaceId::Null();
        data.resolutionData.numIPs      = 1;
        EXPECT_TRUE(Inet::IPAddress::FromString("fd00::1", data.resolutionData.ipAddress[0]));
        mDelegate->OnOperationalNodeResolved(data);
    }

    size_t Lookups() const { return lookupStartTimes.size(); }

    std::vector<System::Clock::Timestamp> lookupStartTimes;

private:
    Dnssd::OperationalResolveDelegate * mDelegate = nullptr;
    PeerId mPendingPeer;
    bool mPending = false;
};

struct SessionWaiter
{
    static void OnConnected(void * context, Messaging::ExchangeManager &, const SessionHandle &)
    {
        static_cast<SessionWaiter *>(context)->connected++;
    }
    static void OnFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
    {
        auto * self = static_cast<SessionWaiter *>(context);
        self->failures++;
        self->lastFailure = error;
    }
    static void OnRetry(void * context, const ScopedNodeId &, CHIP_ERROR error, System::Clock::Seconds16)
    {
        auto * self = static_cast<SessionWaiter *>(context);
        self->retries++;
        self->lastRetryError = error;
    }

    int connected             = 0;
    int failures              = 0;
    int retries               = 0;
    CHIP_ERROR lastFailure    = CHIP_NO_ERROR;
    CHIP_ERROR lastRetryError = CHIP_NO_ERROR;
    Callback::Callback<OnDeviceConnected> onConnected{ OnConnected, this };
    Callback::Callback<OnDeviceConnectionFailure> onFailure{ OnFailure, this };
    Callback::Callback<OnDeviceConnectionRetry> onRetry{ OnRetry, this };
};

CHIP_ERROR InstallTestIpk(Credentials::GroupDataProvider & groups, const FabricInfo & fabric)
{
    using KeySet = Credentials::GroupDataProvider::KeySet;
    KeySet ipk(Credentials::GroupDataProvider::kIdentityProtectionKeySetId,
               Credentials::GroupDataProvider::SecurityPolicy::kTrustFirst, 1);
    ipk.epoch_keys[0].start_time = 0;
    memset(ipk.epoch_keys[0].key, 0, sizeof(ipk.epoch_keys[0].key));

    uint8_t compressedId[sizeof(uint64_t)];
    MutableByteSpan compressedIdSpan(compressedId);
    ReturnErrorOnFailure(fabric.GetCompressedFabricIdBytes(compressedIdSpan));
    return groups.SetKeySet(fabric.GetFabricIndex(), compressedIdSpan, ipk);
}

// Alice sets up a CASE session with Bob, who answers as a CASE responder. Both fabrics share a root,
// so Bob's node is found on Alice's fabric.
class TestOperationalSessionSetupRetry : public Testing::LoopbackMessagingContext
{
public:
    // The CASE responder checks Sigma3 as background work, which needs the platform's event loop.
    static void SetUpTestSuite()
    {
        LoopbackMessagingContext::SetUpTestSuite();
        ASSERT_SUCCESS(DeviceLayer::PlatformMgr().InitChipStack());
        DeviceLayer::SetSystemLayerForTesting(&GetSystemLayer());
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::SetSystemLayerForTesting(nullptr);
        DeviceLayer::PlatformMgr().Shutdown();
        LoopbackMessagingContext::TearDownTestSuite();
    }

    void SetUp() override
    {
        // CASE checks certificates against the real-time clock, which the mock clock also stands in for: keep it at
        // the current time so the test certificates are valid.
        ASSERT_SUCCESS(mClock.SetClock_RealTime(
            std::chrono::duration_cast<System::Clock::Microseconds64>(std::chrono::system_clock::now().time_since_epoch())));

        LoopbackMessagingContext::SetUp();
        VerifyOrReturn(!HasFailure());
        GetLoopback().Reset();

        // Before the session manager exists: it binds address resolution to the resolver instance.
        mPreviousResolver = &Dnssd::Resolver::Instance();
        Dnssd::Resolver::SetInstance(resolver);

        mGroups.SetStorageDelegate(&mStorage);
        mGroups.SetSessionKeystore(&mKeystore);
        ASSERT_SUCCESS(mGroups.Init());
        ASSERT_SUCCESS(InstallTestIpk(mGroups, *GetAliceFabric()));
        ASSERT_SUCCESS(InstallTestIpk(mGroups, *GetBobFabric()));

        ASSERT_SUCCESS(mResponder.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(),
                                                                &GetFabricTable(), nullptr, nullptr, &mGroups));

        CASESessionManagerConfig config;
        config.sessionInitParams.sessionManager    = &GetSecureSessionManager();
        config.sessionInitParams.exchangeMgr       = &GetExchangeManager();
        config.sessionInitParams.fabricTable       = &GetFabricTable();
        config.sessionInitParams.groupDataProvider = &mGroups;
        config.clientPool                          = &mClientPool;
        config.sessionSetupPool                    = &mSetupPool;
        ASSERT_SUCCESS(mSessionManager.Init(&GetSystemLayer(), config));
        mSessionManagerInitialized = true;
    }

    void TearDown() override
    {
        if (mSessionManagerInitialized)
        {
            mSessionManager.ReleaseSession(Peer());
            mSessionManager.Shutdown();
        }
        mResponder.Shutdown();
        GetLoopback().mMessageSendError = CHIP_NO_ERROR;
        DrainAndServiceIO();
        mGroups.Finish();
        if (mPreviousResolver != nullptr)
        {
            Dnssd::Resolver::SetInstance(*mPreviousResolver);
        }
        LoopbackMessagingContext::TearDown();
    }

    ScopedNodeId Peer() { return ScopedNodeId(GetBobFabric()->GetNodeId(), GetAliceFabricIndex()); }

    void Connect(SessionWaiter & waiter, uint8_t attemptCount)
    {
        mSessionManager.FindOrEstablishSession(Peer(), &waiter.onConnected, &waiter.onFailure, attemptCount, &waiter.onRetry);
    }

    // Lets `duration` of time pass in small steps, firing timers as they come due, with operational
    // discovery answering every lookup as soon as it starts.
    void Advance(System::Clock::Milliseconds64 duration, System::Clock::Milliseconds64 step = 100_ms64)
    {
        while (duration > System::Clock::kZero)
        {
            const auto now = std::min(duration, step);
            mClock.AdvanceMonotonic(now);
            duration -= now;
            DrainAndServiceIO();
            resolver.AnswerPendingLookup();
            DrainAndServiceIO();
        }
    }

    // Handles IO and runs the work scheduled on the platform's event loop.
    void ServiceEvents()
    {
        DrainAndServiceIO();
        EXPECT_SUCCESS(DeviceLayer::PlatformMgr().ScheduleWork(
            [](intptr_t) { TEMPORARY_RETURN_IGNORED DeviceLayer::PlatformMgr().StopEventLoopTask(); }, 0));
        DeviceLayer::PlatformMgr().RunEventLoop();
    }

    // Long enough for discovery to report a lookup's result.
    static constexpr System::Clock::Milliseconds64 kLookupTime =
        System::Clock::Milliseconds64(CHIP_CONFIG_ADDRESS_RESOLVE_MIN_LOOKUP_TIME_MS + 100);

    // The delay before the n-th retry (from 0) of a send that found no route.
    static System::Clock::Milliseconds64 NoRouteRetryDelay(int n)
    {
        return System::Clock::Milliseconds64((CHIP_DEVICE_CONFIG_AUTOMATIC_CASE_RETRY_INITIAL_DELAY_SECONDS * 1000)
                                             << std::min(n, static_cast<int>(CHIP_DEVICE_CONFIG_AUTOMATIC_CASE_RETRY_MAX_BACKOFF)));
    }

    AnsweringResolver resolver;

private:
    // Declared first among the members it outlives: the clock stays mocked until teardown is done.
    System::Clock::Internal::RAIIMockClock mClock;
    TestPersistentStorageDelegate mStorage;
    Crypto::DefaultSessionKeystore mKeystore;
    Credentials::GroupDataProviderImpl mGroups;
    CASEServer mResponder;
    CASEClientPool<2> mClientPool;
    OperationalSessionSetupPool<2> mSetupPool;
    CASESessionManager mSessionManager;
    Dnssd::Resolver * mPreviousResolver = nullptr;
    bool mSessionManagerInitialized     = false;
};

// This runs the setup against a CASE responder, so the attempt that gets a route establishes the
// session (not just a second Sigma1).
TEST_F(TestOperationalSessionSetupRetry, NoRouteIsRetriedUntilTheRouteArrives)
{
    auto & loopback            = GetLoopback();
    loopback.mMessageSendError = kNoRoute;
    SessionWaiter waiter;
    Connect(waiter, kCommissionerAttemptCount);
    ASSERT_EQ(resolver.Lookups(), 1u);

    // Sigma1 cannot be sent: the setup should schedule a retry and tell the caller, not give up.
    Advance(kLookupTime);
    EXPECT_EQ(waiter.failures, 0);
    EXPECT_GE(waiter.retries, 1);
    EXPECT_EQ(waiter.lastRetryError, kNoRoute);
    EXPECT_EQ(loopback.mSentMessageCount, 0u);

    // The retry waits for its backoff delay before looking the peer up again.
    Advance(NoRouteRetryDelay(0) - kLookupTime - 200_ms64);
    EXPECT_EQ(resolver.Lookups(), 1u);
    Advance(kLookupTime + 200_ms64);
    EXPECT_EQ(resolver.Lookups(), 2u);

    // Still no route, so the second retry backs off twice as long.
    Advance(kLookupTime);
    EXPECT_EQ(waiter.retries, 2);
    EXPECT_EQ(waiter.failures, 0);

    // The route arrives before the next attempt, which gets through and sets up the session.
    loopback.mMessageSendError = CHIP_NO_ERROR;
    Advance(NoRouteRetryDelay(1) + kLookupTime);
    EXPECT_EQ(resolver.Lookups(), 3u);
    EXPECT_GE(loopback.mSentMessageCount, 1u);
    // The responder checks Sigma3 as background work; let it finish and come back.
    for (int i = 0; i < 3; i++)
    {
        ServiceEvents();
    }
    EXPECT_EQ(waiter.connected, 1);
    EXPECT_EQ(waiter.failures, 0);
}

TEST_F(TestOperationalSessionSetupRetry, NoRouteGivesUpAfterTheRetryCap)
{
    GetLoopback().mMessageSendError = kNoRoute;
    SessionWaiter waiter;
    Connect(waiter, kCommissionerAttemptCount);

    System::Clock::Milliseconds64 total = kLookupTime;
    for (int n = 0; n < kNoRouteRetries; n++)
    {
        total += NoRouteRetryDelay(n) + kLookupTime;
    }
    // Each retry fires on the first step after it is due, so allow a step's lateness per retry.
    Advance(total + 10000_ms64, 500_ms64);

    EXPECT_EQ(waiter.retries, kNoRouteRetries);
    EXPECT_EQ(waiter.failures, 1);
    EXPECT_EQ(waiter.lastFailure, kNoRoute);
    EXPECT_EQ(waiter.connected, 0);
    ASSERT_EQ(resolver.Lookups(), static_cast<size_t>(kNoRouteRetries + 1));

    // The retries back off exponentially, like any other CASE retry.
    for (int n = 0; n < kNoRouteRetries; n++)
    {
        const auto gap = resolver.lookupStartTimes[static_cast<size_t>(n + 1)] - resolver.lookupStartTimes[static_cast<size_t>(n)];
        EXPECT_GE(gap, NoRouteRetryDelay(n));
        EXPECT_LE(gap, NoRouteRetryDelay(n) + kLookupTime + 1000_ms64);
    }

    // Nothing is attempted after giving up.
    Advance(NoRouteRetryDelay(kNoRouteRetries) * 2, 1000_ms64);
    EXPECT_EQ(resolver.Lookups(), static_cast<size_t>(kNoRouteRetries + 1));
}

TEST_F(TestOperationalSessionSetupRetry, NoRouteFailsAtOnceWhenRetriesWereNotAskedFor)
{
    GetLoopback().mMessageSendError = kNoRoute;
    SessionWaiter waiter;
    Connect(waiter, /* attemptCount = */ 1);

    Advance(kLookupTime);
    EXPECT_EQ(waiter.failures, 1);
    EXPECT_EQ(waiter.lastFailure, kNoRoute);
    EXPECT_EQ(waiter.retries, 0);

    Advance(NoRouteRetryDelay(0) * 4);
    EXPECT_EQ(resolver.Lookups(), 1u);
}

TEST_F(TestOperationalSessionSetupRetry, NoRouteStopsRetryingOnceNobodyWaitsForTheSession)
{
    GetLoopback().mMessageSendError = kNoRoute;
    SessionWaiter waiter;
    Connect(waiter, kCommissionerAttemptCount);
    Advance(kLookupTime);
    ASSERT_EQ(waiter.retries, 1);

    // The caller stops waiting, as the commissioner does when pairing is stopped.
    waiter.onConnected.Cancel();
    waiter.onFailure.Cancel();
    waiter.onRetry.Cancel();

    // The retry already scheduled runs and fails, and then the setup should stop.
    Advance(NoRouteRetryDelay(0) + kLookupTime);
    ASSERT_EQ(resolver.Lookups(), 2u);
    Advance(NoRouteRetryDelay(1) * 4, 500_ms64);
    EXPECT_EQ(resolver.Lookups(), 2u);
}

#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

} // namespace
