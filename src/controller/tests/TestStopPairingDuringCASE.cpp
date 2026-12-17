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
    void SetOperationalDelegate(Dnssd::OperationalResolveDelegate *) override {}
    CHIP_ERROR ResolveNodeId(const PeerId & peerId) override
    {
        if (peerId.GetNodeId() == kDeviceNodeId)
        {
            ++lookupsStarted;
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

    int lookupsStarted   = 0;
    int lookupsAbandoned = 0;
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

} // namespace
