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

// What happens to the operational session setup the commissioner started when commissioning is
// stopped while it is waiting for that setup, i.e. during one of the kFindOperational* stages.

#include <pw_unit_test/framework.h>

#include <controller/CHIPDeviceControllerFactory.h>
#include <controller/CommissioningDelegate.h>
#include <controller/ExampleOperationalCredentialsIssuer.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <credentials/attestation_verifier/DefaultDeviceAttestationVerifier.h>
#include <crypto/CHIPCryptoPAL.h>
#include <crypto/DefaultSessionKeystore.h>
#include <data-model-providers/codegen/Instance.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/Resolver.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <functional>
#include <memory>

using namespace chip;
using namespace chip::Controller;

namespace {

constexpr NodeId kCommissionerNodeId = 0x112233;
constexpr FabricId kFabricId         = 1;
constexpr NodeId kDeviceNodeId       = 0x12344321;

// Operational discovery that never finds anything, so that the session setup for the device stays
// in progress for as long as it is not torn down. Records which lookups are started and given up.
class PendingResolver : public Dnssd::Resolver
{
public:
    CHIP_ERROR Init(Inet::EndPointManager<Inet::UDPEndPoint> *) override { return CHIP_NO_ERROR; }
    bool IsInitialized() override { return true; }
    void Shutdown() override {}
    void SetOperationalDelegate(Dnssd::OperationalResolveDelegate * delegate) override { mOperationalDelegate = delegate; }
    CHIP_ERROR ResolveNodeId(const PeerId & peerId) override
    {
        if (peerId.GetNodeId() == kDeviceNodeId)
        {
            ++lookupsStarted;
            mDevicePeerId = peerId;
        }
        return CHIP_NO_ERROR;
    }
    void NodeIdResolutionNoLongerNeeded(const PeerId & peerId) override
    {
        if (peerId.GetNodeId() == kDeviceNodeId)
        {
            ++lookupsAbandoned;
        }
    }
    CHIP_ERROR StartDiscovery(Dnssd::DiscoveryType, Dnssd::DiscoveryFilter, Dnssd::DiscoveryContext &) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
    CHIP_ERROR StopDiscovery(Dnssd::DiscoveryContext &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR ReconfirmRecord(const char *, Inet::IPAddress, Inet::InterfaceId) override { return CHIP_ERROR_NOT_IMPLEMENTED; }

    // Reports that the last lookup of the device timed out, as operational discovery does when the
    // device does not answer.
    void TimeOutDeviceLookup()
    {
        ASSERT_NE(mOperationalDelegate, nullptr);
        mOperationalDelegate->OnOperationalNodeResolutionFailed(mDevicePeerId, CHIP_ERROR_TIMEOUT);
    }

    int lookupsStarted   = 0;
    int lookupsAbandoned = 0;

private:
    Dnssd::OperationalResolveDelegate * mOperationalDelegate = nullptr;
    PeerId mDevicePeerId;
};

class RecordingCommissioningDelegate : public CommissioningDelegate
{
public:
    CHIP_ERROR SetCommissioningParameters(const CommissioningParameters & params) override
    {
        mParams = params;
        return CHIP_NO_ERROR;
    }
    const CommissioningParameters & GetCommissioningParameters() const override { return mParams; }
    void SetOperationalCredentialsDelegate(OperationalCredentialsDelegate *) override {}
    CHIP_ERROR StartCommissioning(DeviceCommissioner *, CommissioneeDeviceProxy *) override { return CHIP_NO_ERROR; }
    CHIP_ERROR CommissioningStepFinished(CHIP_ERROR err, CommissioningReport report) override
    {
        mStepsFinished++;
        mLastStage = report.stageCompleted;
        mLastError = err;
        return CHIP_NO_ERROR;
    }

    CommissioningParameters mParams;
    int mStepsFinished            = 0;
    CommissioningStage mLastStage = CommissioningStage::kError;
    CHIP_ERROR mLastError         = CHIP_NO_ERROR;
};

// Someone other than the commissioner who wants a session with the device.
struct OtherConsumer
{
    static void OnConnected(void * context, Messaging::ExchangeManager &, const SessionHandle &)
    {
        static_cast<OtherConsumer *>(context)->connected++;
    }
    static void OnFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
    {
        auto * self = static_cast<OtherConsumer *>(context);
        self->failures++;
        self->lastError = error;
    }

    int connected        = 0;
    int failures         = 0;
    CHIP_ERROR lastError = CHIP_NO_ERROR;
    Callback::Callback<OnDeviceConnected> onConnected{ OnConnected, this };
    Callback::Callback<OnDeviceConnectionFailure> onFailure{ OnFailure, this };
};

class TestStopPairingDuringCASE : public ::testing::Test
{
public:
    struct State
    {
        TestPersistentStorageDelegate storage;
        Credentials::PersistentStorageOpCertStore certificates;
        Crypto::DefaultSessionKeystore keys;
        Credentials::GroupDataProviderImpl groups;
        ExampleOperationalCredentialsIssuer issuer;
        Crypto::P256Keypair operationalKey;
        RecordingCommissioningDelegate delegate;
        DeviceCommissioner commissioner;
    };

    void SetUp() override
    {
        ASSERT_SUCCESS(Platform::MemoryInit());
        // Before the commissioner exists: its own discovery binds to the resolver instance when it is
        // constructed, and the platform one would be left running (minimal mDNS keeps UDP endpoints).
        mPreviousResolver = &Dnssd::Resolver::Instance();
        Dnssd::Resolver::SetInstance(resolver);
        state = std::make_unique<State>();

        ASSERT_SUCCESS(state->certificates.Init(&state->storage));
        state->groups.SetStorageDelegate(&state->storage);
        state->groups.SetSessionKeystore(&state->keys);
        ASSERT_SUCCESS(state->groups.Init());
        Credentials::SetGroupDataProvider(&state->groups);

        FactoryInitParams factory;
        factory.fabricIndependentStorage = &state->storage;
        factory.opCertStore              = &state->certificates;
        factory.sessionKeystore          = &state->keys;
        factory.groupDataProvider        = &state->groups;
        factory.dataModelProvider        = app::CodegenDataModelProviderInstance(&state->storage);
        ASSERT_SUCCESS(DeviceControllerFactory::GetInstance().Init(factory));
        DeviceControllerFactory::GetInstance().RetainSystemState();
        mFactoryInitialized = true;

        uint8_t rcac[kMaxCHIPDERCertLength];
        uint8_t icac[kMaxCHIPDERCertLength];
        uint8_t noc[kMaxCHIPDERCertLength];
        MutableByteSpan rcacSpan(rcac);
        MutableByteSpan icacSpan(icac);
        MutableByteSpan nocSpan(noc);
        ASSERT_SUCCESS(state->issuer.Initialize(state->storage));
        ASSERT_SUCCESS(state->operationalKey.Initialize(Crypto::ECPKeyTarget::ECDSA));
        ASSERT_SUCCESS(state->issuer.GenerateNOCChainAfterValidation(kCommissionerNodeId, kFabricId, kUndefinedCATs,
                                                                     state->operationalKey.Pubkey(), rcacSpan, icacSpan, nocSpan));

        SetupParams setup;
        setup.controllerVendorId                   = VendorId::TestVendor1;
        setup.operationalCredentialsDelegate       = &state->issuer;
        setup.deviceAttestationVerifier            = Credentials::GetDefaultDACVerifier(nullptr);
        setup.operationalKeypair                   = &state->operationalKey;
        setup.hasExternallyOwnedOperationalKeypair = true;
        setup.controllerRCAC                       = rcacSpan;
        setup.controllerICAC                       = icacSpan;
        setup.controllerNOC                        = nocSpan;
        ASSERT_SUCCESS(DeviceControllerFactory::GetInstance().SetupCommissioner(setup, state->commissioner));
        ASSERT_NE(state->commissioner.GetFabricIndex(), kUndefinedFabricIndex);
    }

    void TearDown() override
    {
        if (state)
        {
            state->commissioner.Shutdown();
        }
        if (mFactoryInitialized)
        {
            DeviceControllerFactory::GetInstance().ReleaseSystemState();
            DeviceControllerFactory::GetInstance().Shutdown();
        }
        Credentials::SetGroupDataProvider(nullptr);
        if (state)
        {
            state->groups.Finish();
        }
        if (mPreviousResolver != nullptr)
        {
            Dnssd::Resolver::SetInstance(*mPreviousResolver);
        }
        state.reset();
        Platform::MemoryShutdown();
    }

    // Starts commissioning the device and takes it to the stage that waits for an operational
    // session with it, which the device never lets complete.
    void ReachCASEStage()
    {
        Inet::IPAddress loopback;
        ASSERT_TRUE(Inet::IPAddress::FromString("::1", loopback));
        RendezvousParameters parameters;
        parameters.SetPeerAddress(Transport::PeerAddress::UDP(loopback, 9)).SetSetupPINCode(20202021);
        ASSERT_SUCCESS(state->commissioner.EstablishPASEConnection(kDeviceNodeId, parameters));

        CommissioneeDeviceProxy * device = nullptr;
        ASSERT_SUCCESS(state->commissioner.GetDeviceBeingCommissioned(kDeviceNodeId, &device));
        ASSERT_NE(device, nullptr);

        CommissioningParameters params;
        state->commissioner.PerformCommissioningStep(device, CommissioningStage::kFindOperationalForCommissioningComplete, params,
                                                     &state->delegate, kRootEndpointId, NullOptional);
        ASSERT_EQ(resolver.lookupsStarted, 1);
        ASSERT_EQ(resolver.lookupsAbandoned, 0);
        ASSERT_EQ(state->delegate.mStepsFinished, 0);
    }

    PendingResolver resolver;
    std::unique_ptr<State> state;

private:
    Dnssd::Resolver * mPreviousResolver = nullptr;
    bool mFactoryInitialized            = false;
};

TEST_F(TestStopPairingDuringCASE, StopPairingTearsDownTheSessionSetup)
{
    ReachCASEStage();

    EXPECT_SUCCESS(state->commissioner.StopPairing(kDeviceNodeId));
    EXPECT_EQ(state->delegate.mStepsFinished, 1);
    EXPECT_EQ(state->delegate.mLastStage, CommissioningStage::kFindOperationalForCommissioningComplete);
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);

    // Nobody wants the session anymore, so the setup should be gone, along with its lookup.
    EXPECT_EQ(resolver.lookupsAbandoned, 1);

    // And so asking for a session afresh starts a new setup, rather than joining a leftover one.
    OtherConsumer later;
    EXPECT_SUCCESS(state->commissioner.GetConnectedDevice(kDeviceNodeId, &later.onConnected, &later.onFailure));
    EXPECT_EQ(resolver.lookupsStarted, 2);
    EXPECT_EQ(later.failures, 0);
}

TEST_F(TestStopPairingDuringCASE, StopPairingKeepsASessionSetupSomeoneElseIsWaitingFor)
{
    ReachCASEStage();

    OtherConsumer other;
    EXPECT_SUCCESS(state->commissioner.GetConnectedDevice(kDeviceNodeId, &other.onConnected, &other.onFailure));
    EXPECT_EQ(resolver.lookupsStarted, 1); // joined the commissioner's setup

    EXPECT_SUCCESS(state->commissioner.StopPairing(kDeviceNodeId));
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);

    // The other consumer is still waiting for the setup to complete.
    EXPECT_EQ(resolver.lookupsAbandoned, 0);
    EXPECT_EQ(other.connected, 0);
    EXPECT_EQ(other.failures, 0);
}

#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES
// Someone other than the commissioner who only wants to hear about retries to reach the device.
struct RetryWatcher
{
    static void OnRetry(void * context, const ScopedNodeId &, CHIP_ERROR, System::Clock::Seconds16)
    {
        static_cast<RetryWatcher *>(context)->retries++;
    }

    int retries = 0;
    Callback::Callback<OnDeviceConnectionRetry> onRetry{ OnRetry, this };
};

TEST_F(TestStopPairingDuringCASE, StopPairingKeepsASessionSetupSomeoneElseWatchesRetriesOf)
{
    ReachCASEStage();

    RetryWatcher other;
    state->commissioner.CASESessionMgr()->FindOrEstablishSession(state->commissioner.GetPeerScopedId(kDeviceNodeId), nullptr,
                                                                 nullptr, /* attemptCount = */ 1, &other.onRetry);
    EXPECT_EQ(resolver.lookupsStarted, 1); // joined the commissioner's setup

    EXPECT_SUCCESS(state->commissioner.StopPairing(kDeviceNodeId));
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);

    // The other consumer is still registered with the setup, so it should go on.
    EXPECT_EQ(resolver.lookupsAbandoned, 0);

    // And it should still tell the other consumer when it retries.
    resolver.TimeOutDeviceLookup();
    EXPECT_EQ(other.retries, 1);
    EXPECT_EQ(resolver.lookupsStarted, 2);
}

// Pairing is stopped by a retry handler of the very session setup it releases.
struct StoppingRetryWatcher
{
    static void OnRetry(void * context, const ScopedNodeId &, CHIP_ERROR, System::Clock::Seconds16)
    {
        auto * self                  = static_cast<StoppingRetryWatcher *>(context);
        const int abandonedBefore    = self->resolver.lookupsAbandoned;
        self->stopResult             = self->commissioner.StopPairing(kDeviceNodeId);
        self->releasedDuringCallback = self->resolver.lookupsAbandoned != abandonedBefore;
        self->retries++;
        if (self->releasedDuringCallback)
        {
            // Unregister, so that the setup that is gone does not get touched on our account once we
            // return, and the test fails on its expectations rather than on freed memory.
            self->onRetry.Cancel();
        }
    }

    StoppingRetryWatcher(DeviceCommissioner & aCommissioner, PendingResolver & aResolver) :
        commissioner(aCommissioner), resolver(aResolver)
    {}

    DeviceCommissioner & commissioner;
    PendingResolver & resolver;
    int retries                 = 0;
    bool releasedDuringCallback = false;
    CHIP_ERROR stopResult       = CHIP_ERROR_INTERNAL;
    Callback::Callback<OnDeviceConnectionRetry> onRetry{ OnRetry, this };
};

TEST_F(TestStopPairingDuringCASE, StopPairingFromARetryCallbackKeepsTheSessionSetupItIsNotifiedBy)
{
    // So that the commissioner's own retry handler, which runs first, does not try to extend the
    // fail-safe over a PASE session this test never establishes.
    state->delegate.mParams.SetSupportsConcurrentConnection(false);
    ReachCASEStage();

    StoppingRetryWatcher stopper(state->commissioner, resolver);
    state->commissioner.CASESessionMgr()->FindOrEstablishSession(state->commissioner.GetPeerScopedId(kDeviceNodeId), nullptr,
                                                                 nullptr, /* attemptCount = */ 1, &stopper.onRetry);

    resolver.TimeOutDeviceLookup();
    ASSERT_EQ(stopper.retries, 1);
    EXPECT_SUCCESS(stopper.stopResult);
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);

    // The setup is still notifying its retry handlers, so it must not go away under them.
    EXPECT_FALSE(stopper.releasedDuringCallback);
    EXPECT_EQ(resolver.lookupsStarted, 2);
    EXPECT_EQ(resolver.lookupsAbandoned, 1); // only the lookup that timed out
}

// Wants to hear about one retry only: its retry callback unregisters itself, then does `action`.
struct OneShotRetryWatcher
{
    static void OnRetry(void * context, const ScopedNodeId &, CHIP_ERROR, System::Clock::Seconds16)
    {
        auto * self = static_cast<OneShotRetryWatcher *>(context);
        self->retries++;
        self->onRetry.Cancel();
        const int abandonedBefore = self->resolver.lookupsAbandoned;
        self->action();
        self->releasedDuringCallback = self->resolver.lookupsAbandoned != abandonedBefore;
    }

    OneShotRetryWatcher(PendingResolver & aResolver, std::function<void()> aAction) : resolver(aResolver), action(aAction) {}

    PendingResolver & resolver;
    std::function<void()> action;
    int retries                 = 0;
    bool releasedDuringCallback = false;
    Callback::Callback<OnDeviceConnectionRetry> onRetry{ OnRetry, this };
};

TEST_F(TestStopPairingDuringCASE, StopPairingFromAOneShotRetryCallbackReleasesTheSessionSetupOnceNotified)
{
    // See StopPairingFromARetryCallbackKeepsTheSessionSetupItIsNotifiedBy.
    state->delegate.mParams.SetSupportsConcurrentConnection(false);
    ReachCASEStage();

    OneShotRetryWatcher stopper(resolver, [this] { EXPECT_SUCCESS(state->commissioner.StopPairing(kDeviceNodeId)); });
    state->commissioner.CASESessionMgr()->FindOrEstablishSession(state->commissioner.GetPeerScopedId(kDeviceNodeId), nullptr,
                                                                 nullptr, /* attemptCount = */ 1, &stopper.onRetry);

    resolver.TimeOutDeviceLookup();
    ASSERT_EQ(stopper.retries, 1);
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);

    // Not while the setup was still notifying its retry handlers...
    EXPECT_FALSE(stopper.releasedDuringCallback);
    // ...but once it was done, nobody was left waiting for it, so it should be gone, along with
    // the lookup it had started for the retry.
    EXPECT_EQ(resolver.lookupsStarted, 2);
    EXPECT_EQ(resolver.lookupsAbandoned, 2);

    // And so asking for a session afresh starts a new setup, rather than joining a leftover one.
    OtherConsumer later;
    EXPECT_SUCCESS(state->commissioner.GetConnectedDevice(kDeviceNodeId, &later.onConnected, &later.onFailure));
    EXPECT_EQ(resolver.lookupsStarted, 3);
    EXPECT_EQ(later.failures, 0);
}

TEST_F(TestStopPairingDuringCASE, StopPairingFromARetryCallbackReleasesTheSessionSetupOnceAnEarlierHandlerUnregisters)
{
    // See StopPairingFromARetryCallbackKeepsTheSessionSetupItIsNotifiedBy.
    state->delegate.mParams.SetSupportsConcurrentConnection(false);
    ReachCASEStage();
    const auto peerId     = state->commissioner.GetPeerScopedId(kDeviceNodeId);
    auto * sessionManager = state->commissioner.CASESessionMgr();

    // Notified first, and still registered when the stopper below asks for the setup to be released.
    RetryWatcher earlier;
    sessionManager->FindOrEstablishSession(peerId, nullptr, nullptr, /* attemptCount = */ 1, &earlier.onRetry);
    OneShotRetryWatcher stopper(resolver, [this, &earlier] {
        EXPECT_SUCCESS(state->commissioner.StopPairing(kDeviceNodeId));
        earlier.onRetry.Cancel();
    });
    sessionManager->FindOrEstablishSession(peerId, nullptr, nullptr, /* attemptCount = */ 1, &stopper.onRetry);

    resolver.TimeOutDeviceLookup();
    ASSERT_EQ(earlier.retries, 1);
    ASSERT_EQ(stopper.retries, 1);
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);

    // Not while the setup was still notifying its retry handlers...
    EXPECT_FALSE(stopper.releasedDuringCallback);
    // ...but the stopper unregistered the earlier handler too, so once notifying was done nobody was
    // left registered, and the setup should be gone, along with the lookup it had started for the retry.
    EXPECT_EQ(resolver.lookupsStarted, 2);
    EXPECT_EQ(resolver.lookupsAbandoned, 2);

    // And so asking for a session afresh starts a new setup, rather than joining a leftover one.
    OtherConsumer later;
    EXPECT_SUCCESS(state->commissioner.GetConnectedDevice(kDeviceNodeId, &later.onConnected, &later.onFailure));
    EXPECT_EQ(resolver.lookupsStarted, 3);
    EXPECT_EQ(later.failures, 0);
}

TEST_F(TestStopPairingDuringCASE, StopPairingFromARetryCallbackReleasesTheSessionSetupOnceAConsumerCancelsDuringNotification)
{
    // See StopPairingFromARetryCallbackKeepsTheSessionSetupItIsNotifiedBy.
    state->delegate.mParams.SetSupportsConcurrentConnection(false);
    ReachCASEStage();
    const auto peerId     = state->commissioner.GetPeerScopedId(kDeviceNodeId);
    auto * sessionManager = state->commissioner.CASESessionMgr();

    // Still waiting for the setup to complete when the stopper below asks for it to be released.
    OtherConsumer other;
    EXPECT_SUCCESS(state->commissioner.GetConnectedDevice(kDeviceNodeId, &other.onConnected, &other.onFailure));
    OneShotRetryWatcher stopper(resolver, [this, &other] {
        EXPECT_SUCCESS(state->commissioner.StopPairing(kDeviceNodeId));
        other.onConnected.Cancel();
        other.onFailure.Cancel();
    });
    sessionManager->FindOrEstablishSession(peerId, nullptr, nullptr, /* attemptCount = */ 1, &stopper.onRetry);

    resolver.TimeOutDeviceLookup();
    ASSERT_EQ(stopper.retries, 1);
    EXPECT_EQ(state->delegate.mLastError, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(other.connected, 0);
    EXPECT_EQ(other.failures, 0);

    // Not while the setup was still notifying its retry handlers...
    EXPECT_FALSE(stopper.releasedDuringCallback);
    // ...but the stopper also cancelled the other consumer's callbacks, so once notifying was done
    // nobody was left waiting for the setup, and it should be gone, along with its retry lookup.
    EXPECT_EQ(resolver.lookupsStarted, 2);
    EXPECT_EQ(resolver.lookupsAbandoned, 2);
}

// Registered after a OneShotRetryWatcher, so notified after it; tells whether that happened even
// though the OneShotRetryWatcher had got the setup destroyed.
struct LaterRetryWatcher
{
    static void OnRetry(void * context, const ScopedNodeId &, CHIP_ERROR, System::Clock::Seconds16)
    {
        auto * self = static_cast<LaterRetryWatcher *>(context);
        if (self->earlier.releasedDuringCallback)
        {
            self->retriesAfterRelease++;
            // Unregister, so that the setup that is gone does not get touched on our account once we
            // return, and the test fails on its expectations rather than on freed memory.
            self->onRetry.Cancel();
        }
    }

    LaterRetryWatcher(OneShotRetryWatcher & aEarlier) : earlier(aEarlier) {}

    OneShotRetryWatcher & earlier;
    int retriesAfterRelease = 0;
    Callback::Callback<OnDeviceConnectionRetry> onRetry{ OnRetry, this };
};

TEST_F(TestStopPairingDuringCASE, ShutdownFromARetryCallbackStopsTheRetryNotification)
{
    // See StopPairingFromARetryCallbackKeepsTheSessionSetupItIsNotifiedBy.
    state->delegate.mParams.SetSupportsConcurrentConnection(false);
    ReachCASEStage();
    const auto peerId     = state->commissioner.GetPeerScopedId(kDeviceNodeId);
    auto * sessionManager = state->commissioner.CASESessionMgr();

    OneShotRetryWatcher stopper(resolver, [this] { state->commissioner.Shutdown(); });
    sessionManager->FindOrEstablishSession(peerId, nullptr, nullptr, /* attemptCount = */ 1, &stopper.onRetry);
    LaterRetryWatcher later(stopper);
    sessionManager->FindOrEstablishSession(peerId, nullptr, nullptr, /* attemptCount = */ 1, &later.onRetry);

    resolver.TimeOutDeviceLookup();
    ASSERT_EQ(stopper.retries, 1);

    // Shutting down the commissioner destroys the setup, whoever is still registered with it...
    EXPECT_TRUE(stopper.releasedDuringCallback);
    // ...so the setup must not go on notifying retry handlers, or touch itself in any other way.
    EXPECT_EQ(later.retriesAfterRelease, 0);
}
#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

} // namespace
