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

#include <controller/CHIPDeviceControllerFactory.h>
#include <controller/tests/DeviceCommissionerTestAccess.h>
#include <controller/tests/SetUpCodePairerTestAccess.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <credentials/attestation_verifier/DefaultDeviceAttestationVerifier.h>
#include <crypto/DefaultSessionKeystore.h>
#include <data-model-providers/codegen/Instance.h>
#include <inet/IPAddress.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <platform/CHIPDeviceLayer.h>
#include <transport/SecureSession.h>
#include <transport/SessionHolder.h>
#include <transport/SessionManager.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

using namespace chip;
using namespace chip::Controller;

namespace {

constexpr NodeId kNodeA = 0x1234;
constexpr NodeId kNodeB = 0x5678;
constexpr NodeId kNodeC = 0x9abc;

constexpr uint16_t kPortA = 5541;
constexpr uint16_t kPortB = 5542;

// The reason reported when an idle commissionee's PASE session is released.
const CHIP_ERROR kSessionReleasedReason = CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY;

class NoNOCCredentials : public OperationalCredentialsDelegate
{
    CHIP_ERROR GenerateNOCChain(const ByteSpan &, const ByteSpan &, const ByteSpan &, const ByteSpan &, const ByteSpan &,
                                const ByteSpan &, Callback::Callback<OnNOCChainGeneration> *) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
};

// Stands in for the AutoCommissioner's operational proxy, which is what mDeviceBeingCommissioned points at during
// kICDSendStayActive, kSendComplete and kCleanup: a different object with the commissionee's node ID.
class StubOperationalProxy : public DeviceProxy
{
public:
    explicit StubOperationalProxy(NodeId deviceId) : mDeviceId(deviceId) {}
    void Disconnect() override {}
    NodeId GetDeviceId() const override { return mDeviceId; }
    Messaging::ExchangeManager * GetExchangeManager() const override { return nullptr; }
    Optional<SessionHandle> GetSecureSession() const override { return NullOptional; }

protected:
    bool IsSecureConnected() const override { return false; }

private:
    NodeId mDeviceId;
};

// Puts the commissioner in an operational stage with the stub as the device being commissioned, and undoes that on scope
// exit even when an assertion fails.
class OperationalStageScope
{
public:
    OperationalStageScope(Testing::DeviceCommissionerTestAccess & access, DeviceProxy & proxy) : mAccess(access)
    {
        mAccess.SetCommissioningStage(CommissioningStage::kICDSendStayActive);
        mAccess.SetDeviceBeingCommissioned(&proxy);
    }
    ~OperationalStageScope()
    {
        mAccess.SetDeviceBeingCommissioned(nullptr);
        mAccess.SetCommissioningStage(CommissioningStage::kSecurePairing);
    }

private:
    Testing::DeviceCommissionerTestAccess & mAccess;
};

// Stands in for the AutoCommissioner as the commissioning delegate and records the steps reported to it as finished.
class RecordingCommissioningDelegate : public CommissioningDelegate
{
public:
    CHIP_ERROR SetCommissioningParameters(const CommissioningParameters &) override { return CHIP_NO_ERROR; }
    const CommissioningParameters & GetCommissioningParameters() const override { return mParams; }
    void SetOperationalCredentialsDelegate(OperationalCredentialsDelegate *) override {}
    CHIP_ERROR StartCommissioning(DeviceCommissioner *, CommissioneeDeviceProxy *) override { return CHIP_NO_ERROR; }
    CHIP_ERROR CommissioningStepFinished(CHIP_ERROR err, CommissioningReport report) override
    {
        stepsFinished.push_back({ report.stageCompleted, err });
        return CHIP_NO_ERROR;
    }

    struct StepFinished
    {
        CommissioningStage stage;
        CHIP_ERROR error;
    };
    std::vector<StepFinished> stepsFinished;

private:
    CommissioningParameters mParams;
};

class RecordingPairingDelegate : public DevicePairingDelegate
{
public:
    using DevicePairingDelegate::OnPairingComplete;

    void OnPairingComplete(CHIP_ERROR error) override { pairingCompletes.push_back(error); }
    void OnCommissioneeReleased(NodeId deviceId, CHIP_ERROR reason) override
    {
        released.push_back({ deviceId, reason });
        if (onReleased)
        {
            onReleased(deviceId, reason);
        }
    }
    void OnCommissioningComplete(NodeId deviceId, CHIP_ERROR error) override
    {
        commissioningCompletes.push_back({ deviceId, error });
    }
    void OnCommissioningStageStart(PeerId, CommissioningStage stageStarting) override
    {
        if (onStageStart)
        {
            onStageStart(stageStarting);
        }
    }
    void OnCommissioningStatusUpdate(PeerId, CommissioningStage, CHIP_ERROR) override
    {
        if (onStatusUpdate)
        {
            onStatusUpdate();
        }
    }

    struct Release
    {
        NodeId deviceId;
        CHIP_ERROR reason;
    };
    struct Completion
    {
        NodeId deviceId;
        CHIP_ERROR error;
    };

    size_t ReleasedCount(NodeId deviceId) const
    {
        return static_cast<size_t>(std::count_if(released.begin(), released.end(),
                                                 [deviceId](const Release & entry) { return entry.deviceId == deviceId; }));
    }

    std::vector<CHIP_ERROR> pairingCompletes;
    std::vector<Release> released;
    std::vector<Completion> commissioningCompletes;
    // Runs inside OnCommissioneeReleased, for checks that must hold at the time of the call.
    std::function<void(NodeId, CHIP_ERROR)> onReleased;
    // Run inside OnCommissioningStageStart and OnCommissioningStatusUpdate.
    std::function<void(CommissioningStage)> onStageStart;
    std::function<void()> onStatusUpdate;
};

class TestCommissioneeSessionLoss : public ::testing::Test
{
public:
    struct State
    {
        TestPersistentStorageDelegate storage;
        Credentials::PersistentStorageOpCertStore certificates;
        Crypto::DefaultSessionKeystore keys;
        Credentials::GroupDataProviderImpl groups;
        NoNOCCredentials credentials;
        RecordingPairingDelegate pairingDelegate;
        DeviceCommissioner commissioner;
    };

    void SetUp() override
    {
        ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR);
        state = std::make_unique<State>();
        ASSERT_EQ(state->certificates.Init(&state->storage), CHIP_NO_ERROR);
        state->groups.SetStorageDelegate(&state->storage);
        state->groups.SetSessionKeystore(&state->keys);
        ASSERT_EQ(state->groups.Init(), CHIP_NO_ERROR);
        Credentials::SetGroupDataProvider(&state->groups);

        FactoryInitParams factory;
        factory.fabricIndependentStorage = &state->storage;
        factory.opCertStore              = &state->certificates;
        factory.sessionKeystore          = &state->keys;
        factory.groupDataProvider        = &state->groups;
        factory.dataModelProvider        = app::CodegenDataModelProviderInstance(&state->storage);
        ASSERT_EQ(DeviceControllerFactory::GetInstance().Init(factory), CHIP_NO_ERROR);
        DeviceControllerFactory::GetInstance().RetainSystemState();

        SetupParams setup;
        setup.controllerVendorId             = VendorId::TestVendor1;
        setup.operationalCredentialsDelegate = &state->credentials;
        setup.deviceAttestationVerifier      = Credentials::GetDefaultDACVerifier(nullptr);
        ASSERT_EQ(DeviceControllerFactory::GetInstance().SetupCommissioner(setup, state->commissioner), CHIP_NO_ERROR);
        state->commissioner.RegisterPairingDelegate(&state->pairingDelegate);
        if (ReleasesIdleCommissioneeOnSessionRelease())
        {
            state->commissioner.SetReleaseIdleCommissioneeOnSessionRelease(true);
        }
    }

    void TearDown() override
    {
        // Run anything still queued while the commissioner is alive, so no queued work outlives it.
        DrainEvents();
        state->commissioner.Shutdown();
        DeviceControllerFactory::GetInstance().ReleaseSystemState();
        DeviceControllerFactory::GetInstance().Shutdown();
        Credentials::SetGroupDataProvider(nullptr);
        state->groups.Finish();
        state.reset();
        Platform::MemoryShutdown();
    }

    // Runs the work already queued, then returns. The tests that check synchronous behaviour never call this between
    // the action and the check.
    static void DrainEvents()
    {
        ASSERT_EQ(DeviceLayer::PlatformMgr().ScheduleWork(
                      [](intptr_t) { EXPECT_EQ(DeviceLayer::PlatformMgr().StopEventLoopTask(), CHIP_NO_ERROR); }),
                  CHIP_NO_ERROR);
        DeviceLayer::PlatformMgr().RunEventLoop();
    }

    static Transport::PeerAddress LoopbackPeer(uint16_t port)
    {
        Inet::IPAddress loopback;
        EXPECT_TRUE(Inet::IPAddress::FromString("::1", loopback));
        return Transport::PeerAddress::UDP(loopback, port);
    }

    // Starts PASE establishment through the real EstablishPASEConnection, to a loopback port nobody answers on. The
    // commissionee is left in the PASE state (the proxy and its PASESession from Pair() exist; mDeviceInPASEEstablishment is set).
    CHIP_ERROR StartPASE(NodeId deviceId, uint16_t port)
    {
        RendezvousParameters parameters;
        parameters.SetPeerAddress(LoopbackPeer(port)).SetSetupPINCode(20202021);
        return state->commissioner.EstablishPASEConnection(deviceId, parameters);
    }

    // Takes a commissionee from the PASE state to the Idle state (OnPairingComplete(CHIP_NO_ERROR), no Commission() yet).
    // Everything before PASE completion is the real EstablishPASEConnection; only the completion is a shortcut: a test
    // session is injected and handed to OnSessionEstablished, and the proxy's own PASESession from Pair(), which can never
    // finish, is cleared first.
    CommissioneeDeviceProxy * PairIdle(NodeId deviceId, uint16_t port, uint16_t localSessionId)
    {
        Testing::DeviceCommissionerTestAccess access(&state->commissioner);
        EXPECT_EQ(StartPASE(deviceId, port), CHIP_NO_ERROR);
        auto * device = access.FindCommissioneeDevice(deviceId);
        if (device == nullptr)
        {
            return nullptr;
        }
        device->GetPairing().Clear();

        SessionHolder holder;
        CHIP_ERROR err = access.GetSessionManager()->InjectPaseSessionWithTestKey(
            holder, localSessionId, deviceId, /* peerSessionId */ 2, kUndefinedFabricIndex, LoopbackPeer(port),
            CryptoContext::SessionRole::kInitiator);
        EXPECT_EQ(err, CHIP_NO_ERROR);
        if (err != CHIP_NO_ERROR)
        {
            return nullptr;
        }
        access.CompletePASE(holder.Get().Value());
        // The proxy holds its own reference now.
        holder.Release();
        return device;
    }

    static void ExpireSession(CommissioneeDeviceProxy & device)
    {
        ASSERT_TRUE(device.GetSecureSession().HasValue());
        device.GetSecureSession().Value()->AsSecureSession()->MarkForEviction();
    }

    RecordingPairingDelegate & Delegate() { return state->pairingDelegate; }

    // False leaves the commissioner's default for releasing an idle commissionee on session loss.
    virtual bool ReleasesIdleCommissioneeOnSessionRelease() const { return true; }

    std::unique_ptr<State> state;
};

// the end of the Idle state when the PASE session is released.
TEST_F(TestCommissioneeSessionLoss, ReleasesIdleCommissioneeSynchronouslyWhenPASESessionIsReleased)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);
    ASSERT_EQ(Delegate().pairingCompletes.size(), 1u);

    bool poolHadCommissioneeInCallback = true;
    Delegate().onReleased              = [&](NodeId, CHIP_ERROR) {
        poolHadCommissioneeInCallback = access.FindCommissioneeDevice(kNodeA) != nullptr;
    };

    access.GetSessionManager()->ExpireAllPASESessions();

    // No event loop has run: the release and the callback are synchronous.
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, kSessionReleasedReason);
    // The commissionee had already been released when the delegate was called.
    EXPECT_FALSE(poolHadCommissioneeInCallback);
    // Not a PASE or commissioning ending.
    EXPECT_EQ(Delegate().pairingCompletes.size(), 1u);
    EXPECT_TRUE(Delegate().commissioningCompletes.empty());

    DrainEvents();
    EXPECT_EQ(Delegate().released.size(), 1u);
}

// StopPairing on an idle commissionee ends the Idle state with CHIP_ERROR_CANCELLED.
TEST_F(TestCommissioneeSessionLoss, StopPairingOnIdleCommissioneeReportsCancelled)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);

    EXPECT_EQ(state->commissioner.StopPairing(kNodeA), CHIP_NO_ERROR);

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(Delegate().pairingCompletes.size(), 1u);
    EXPECT_TRUE(Delegate().commissioningCompletes.empty());
}

// EstablishPASEConnection for another node ID at the address of an idle commissionee replaces it.
TEST_F(TestCommissioneeSessionLoss, EstablishPASEConnectionReplacingIdleCommissioneeReportsIt)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);

    ASSERT_EQ(StartPASE(kNodeC, kPortA), CHIP_NO_ERROR);

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, CHIP_ERROR_CONNECTION_ABORTED);
    // The replacement is in the PASE state, which this callback does not cover.
    auto * replacement = access.FindCommissioneeDevice(kNodeC);
    ASSERT_NE(replacement, nullptr);
    EXPECT_TRUE(replacement->IsSessionSetupInProgress());
    EXPECT_EQ(Delegate().ReleasedCount(kNodeC), 0u);
    EXPECT_EQ(Delegate().pairingCompletes.size(), 1u);
}

// a commissionee being commissioned is neither released nor reported when its session goes away, because
// AutoCommissioner would be left with a dangling proxy.
TEST_F(TestCommissioneeSessionLoss, CommissioneeBeingCommissionedIsNotReleasedWhenItsSessionIsReleased)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    access.SetDeviceBeingCommissioned(device);

    access.GetSessionManager()->ExpireAllPASESessions();
    DrainEvents();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), device);
    EXPECT_TRUE(Delegate().released.empty());
    EXPECT_TRUE(Delegate().commissioningCompletes.empty());

    access.SetDeviceBeingCommissioned(nullptr);
}

// a commissionee in PASE establishment ends with OnPairingComplete, not with this callback.
TEST_F(TestCommissioneeSessionLoss, CommissioneeInPASEEstablishmentIsNotReported)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_EQ(StartPASE(kNodeA, kPortA), CHIP_NO_ERROR);
    ASSERT_NE(access.FindCommissioneeDevice(kNodeA), nullptr);

    // Releases the session the handshake is using, which fails the handshake.
    access.GetSessionManager()->ExpireAllPASESessions();
    DrainEvents();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().pairingCompletes.size(), 1u);
    EXPECT_NE(Delegate().pairingCompletes[0], CHIP_NO_ERROR);
    EXPECT_TRUE(Delegate().released.empty());
}

// StopPairing in a direct PASE handshake is not an idle release either; only the idle case of its else-branch reports.
TEST_F(TestCommissioneeSessionLoss, StopPairingDuringPASEEstablishmentIsNotReported)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_EQ(StartPASE(kNodeA, kPortA), CHIP_NO_ERROR);

    EXPECT_EQ(state->commissioner.StopPairing(kNodeA), CHIP_NO_ERROR);

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    EXPECT_TRUE(Delegate().released.empty());
}

// a defunct PASE session that is then released ends the Idle state like any other release.
TEST_F(TestCommissioneeSessionLoss, DefunctThenReleasedIsReportedOnce)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(device->GetSecureSession().HasValue());

    device->GetSecureSession().Value()->AsSecureSession()->MarkAsDefunct();
    // Defunct is not released.
    EXPECT_NE(access.FindCommissioneeDevice(kNodeA), nullptr);
    EXPECT_TRUE(Delegate().released.empty());

    access.GetSessionManager()->ExpireAllPASESessions();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, kSessionReleasedReason);

    DrainEvents();
    EXPECT_EQ(Delegate().released.size(), 1u);
}

// Shutdown() releases idle commissionees without reporting them.
TEST_F(TestCommissioneeSessionLoss, ShutdownDoesNotReportIdleCommissionee)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);

    state->commissioner.Shutdown();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    EXPECT_TRUE(Delegate().released.empty());
}

// the second idle window. A failure at or after network setup keeps the PASE session for a retry (the real
// CleanupCommissioning decides that); when that session is released later, the callback must still fire.
TEST_F(TestCommissioneeSessionLoss, CommissioneeKeptAfterFailedCommissioningIsReportedWhenSessionIsReleased)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);

    CompletionStatus failure;
    failure.err = CHIP_ERROR_TIMEOUT;
    failure.failedStage.SetValue(CommissioningStage::kWiFiNetworkSetup);
    access.SetDeviceBeingCommissioned(device);
    access.CleanupCommissioning(device, kNodeA, failure);

    // Commissioning ended with OnCommissioningComplete and kept the commissionee, idle again.
    ASSERT_EQ(Delegate().commissioningCompletes.size(), 1u);
    EXPECT_EQ(Delegate().commissioningCompletes[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().commissioningCompletes[0].error, CHIP_ERROR_TIMEOUT);
    ASSERT_EQ(access.FindCommissioneeDevice(kNodeA), device);
    EXPECT_TRUE(device->IsSecureConnected());
    EXPECT_TRUE(Delegate().released.empty());

    access.GetSessionManager()->ExpireAllPASESessions();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    // The same ID OnCommissioningComplete reported for this commissionee.
    EXPECT_EQ(Delegate().released[0].deviceId, Delegate().commissioningCompletes[0].deviceId);
    EXPECT_EQ(Delegate().released[0].reason, kSessionReleasedReason);
    EXPECT_EQ(Delegate().commissioningCompletes.size(), 1u);
}

// A failure at or after network setup keeps the PASE session for a retry only if there is one. When the session was
// released during commissioning (not reported then, because the commissionee was being commissioned), cleanup has
// nothing to keep: it releases the commissionee and ends with OnCommissioningComplete, and nothing is left in the pool.
TEST_F(TestCommissioneeSessionLoss, FailedCommissioningWithoutPASESessionDoesNotKeepCommissionee)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);

    access.SetDeviceBeingCommissioned(device);
    access.GetSessionManager()->ExpireAllPASESessions();
    ASSERT_EQ(access.FindCommissioneeDevice(kNodeA), device);
    ASSERT_FALSE(device->IsSecureConnected());
    ASSERT_TRUE(Delegate().released.empty());

    CompletionStatus failure;
    failure.err = CHIP_ERROR_TIMEOUT;
    failure.failedStage.SetValue(CommissioningStage::kWiFiNetworkSetup);
    access.CleanupCommissioning(device, kNodeA, failure);

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().commissioningCompletes.size(), 1u);
    EXPECT_EQ(Delegate().commissioningCompletes[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().commissioningCompletes[0].error, CHIP_ERROR_TIMEOUT);
    // The completion is the report; the release is not reported again.
    EXPECT_TRUE(Delegate().released.empty());
}

// CleanupCommissioning releases the proxy after mDeviceBeingCommissioned is cleared; that release is the end of
// commissioning (OnCommissioningComplete), not of the Idle state, so it must not be reported.
TEST_F(TestCommissioneeSessionLoss, SuccessfulCommissioningCleanupDoesNotReportRelease)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);

    access.SetDeviceBeingCommissioned(device);
    access.CleanupCommissioning(device, kNodeA, CompletionStatus());

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().commissioningCompletes.size(), 1u);
    EXPECT_EQ(Delegate().commissioningCompletes[0].error, CHIP_NO_ERROR);
    EXPECT_TRUE(Delegate().released.empty());
}

// while a setup-code PASE attempt for B is running, SetUpCodePairer is the pairing delegate and has to pass the release
// of idle commissionee A on to the real delegate, without disturbing B's attempt.
TEST_F(TestCommissioneeSessionLoss, SetUpCodePairerForwardsReleaseOfIdleCommissioneeDuringAnotherAttempt)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * deviceA = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(deviceA, nullptr);

    // Set up the state a setup-code attempt for B is in (same steps as TestBleFallback::BeginUdp).
    auto & pairer = access.GetSetUpCodePairer();
    Testing::SetUpCodePairerTestAccess pairerAccess(&pairer);
    SetupPayload payload;
    payload.setUpPINCode = 20202021;
    payload.discriminator.SetLongValue(0xABC);
    pairerAccess.SetSetupPayload(payload);
    pairerAccess.SetRemoteId(kNodeB);
    SetUpCodePairerParameters udp;
    udp.SetPeerAddress(Transport::PeerAddress::UDP(Inet::IPAddress::Any, 5540));
    pairerAccess.SetCurrentPASEParameters(udp);
    pairerAccess.ExpectPASEEstablishment();
    ASSERT_EQ(state->commissioner.GetPairingDelegate(), &pairer);
    ASSERT_EQ(StartPASE(kNodeB, kPortB), CHIP_NO_ERROR);
    auto * deviceB = access.FindCommissioneeDevice(kNodeB);
    ASSERT_NE(deviceB, nullptr);
    const size_t pairingCompletesBefore = Delegate().pairingCompletes.size();

    // Release only A's session; ExpireAllPASESessions() would abort B's handshake too.
    ExpireSession(*deviceA);

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, kSessionReleasedReason);
    // B's attempt is untouched.
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeB), deviceB);
    EXPECT_TRUE(deviceB->IsSessionSetupInProgress());
    EXPECT_TRUE(pairerAccess.GetWaitingForPASE());
    EXPECT_EQ(state->commissioner.GetPairingDelegate(), &pairer);
    EXPECT_EQ(Delegate().pairingCompletes.size(), pairingCompletesBefore);
    EXPECT_TRUE(Delegate().commissioningCompletes.empty());
}

// several idle commissionees released together are each reported once.
TEST_F(TestCommissioneeSessionLoss, TwoIdleCommissioneesReleasedTogetherAreEachReportedOnce)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);
    ASSERT_NE(PairIdle(kNodeB, kPortB, 0x1002), nullptr);

    access.GetSessionManager()->ExpireAllPASESessions();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeB), nullptr);
    EXPECT_EQ(Delegate().released.size(), 2u);
    EXPECT_EQ(Delegate().ReleasedCount(kNodeA), 1u);
    EXPECT_EQ(Delegate().ReleasedCount(kNodeB), 1u);

    DrainEvents();
    EXPECT_EQ(Delegate().released.size(), 2u);
}

// once released, an idle commissionee is gone: StopPairing finds nothing and does not report it a second time.
TEST_F(TestCommissioneeSessionLoss, StopPairingAfterReleaseFindsNothingAndReportsNothingMore)
{
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);

    Testing::DeviceCommissionerTestAccess(&state->commissioner).GetSessionManager()->ExpireAllPASESessions();

    EXPECT_EQ(state->commissioner.StopPairing(kNodeA), CHIP_ERROR_INVALID_DEVICE_DESCRIPTOR);
    EXPECT_EQ(Delegate().released.size(), 1u);
}

// regression guard. A commissionee whose PASE session is still live stays idle in the pool.
TEST_F(TestCommissioneeSessionLoss, CommissioneeWithLivePASESessionIsKept)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);

    DrainEvents();

    EXPECT_NE(access.FindCommissioneeDevice(kNodeA), nullptr);
    EXPECT_TRUE(Delegate().released.empty());
}

// During kICDSendStayActive the AutoCommissioner hands the commissioner its operational proxy, so
// mDeviceBeingCommissioned is not the commissionee. Its session being released must still not release or report it.
TEST_F(TestCommissioneeSessionLoss, CommissioneeIsNotReleasedWhenSessionReleasedDuringOperationalStage)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    StubOperationalProxy operational(kNodeA);
    OperationalStageScope scope(access, operational);

    access.GetSessionManager()->ExpireAllPASESessions();
    DrainEvents();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), device);
    EXPECT_TRUE(Delegate().released.empty());
    EXPECT_TRUE(Delegate().commissioningCompletes.empty());
}

// While commissioning is in a stage that uses the operational proxy, StopPairing cancels the commissioning rather than
// treating the commissionee as idle.
TEST_F(TestCommissioneeSessionLoss, StopPairingDuringOperationalStage)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    StubOperationalProxy operational(kNodeA);
    OperationalStageScope scope(access, operational);
    RecordingCommissioningDelegate commissioningDelegate;
    access.SetCommissioningDelegate(&commissioningDelegate);

    EXPECT_EQ(state->commissioner.StopPairing(kNodeA), CHIP_NO_ERROR);
    access.SetCommissioningDelegate(nullptr);

    // The current step finishes with CHIP_ERROR_CANCELLED. The AutoCommissioner answers that with the cleanup that ends in
    // OnCommissioningComplete(CHIP_ERROR_CANCELLED); that cleanup needs a real operational session, so
    // MTRPairingTests test028 covers it end to end.
    ASSERT_EQ(commissioningDelegate.stepsFinished.size(), 1u);
    EXPECT_EQ(commissioningDelegate.stepsFinished[0].stage, CommissioningStage::kICDSendStayActive);
    EXPECT_EQ(commissioningDelegate.stepsFinished[0].error, CHIP_ERROR_CANCELLED);
    // The commissionee stays in the pool for that cleanup.
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), device);
    // Its release is not reported: the commissioning, not the Idle state, is what ends.
    EXPECT_TRUE(Delegate().released.empty());
}

// A commissionee that EstablishPASEConnection replaces while it is being commissioned is not idle, so it is not reported.
// EstablishPASEConnection still releases it here, which is issue #75319; once that is fixed, StartPASE below should fail
// and this test will need to change.
TEST_F(TestCommissioneeSessionLoss, EstablishPASEReplacingCommissioneeInOperationalStageDoesNotReportIt)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);
    StubOperationalProxy operational(kNodeA);
    OperationalStageScope scope(access, operational);

    ASSERT_EQ(StartPASE(kNodeC, kPortA), CHIP_NO_ERROR);

    EXPECT_TRUE(Delegate().released.empty());
    auto * replacement = access.FindCommissioneeDevice(kNodeC);
    ASSERT_NE(replacement, nullptr);
    EXPECT_TRUE(replacement->IsSessionSetupInProgress());
}

// Commissioning another node does not protect an idle commissionee.
TEST_F(TestCommissioneeSessionLoss, IdleCommissioneeIsReleasedWhileADifferentNodeIsBeingCommissioned)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);
    StubOperationalProxy operational(kNodeB);
    OperationalStageScope scope(access, operational);

    access.GetSessionManager()->ExpireAllPASESessions();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, kSessionReleasedReason);
}

// A delegate that starts another PASE attempt from OnCommissioneeReleased must not have it overwritten by
// the call that triggered the callback.
TEST_F(TestCommissioneeSessionLoss, EstablishPASEReplaceIsRejectedWhenReleaseCallbackStartsAnotherPASE)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);
    CHIP_ERROR innerErr   = CHIP_ERROR_INTERNAL;
    Delegate().onReleased = [&](NodeId, CHIP_ERROR) { innerErr = StartPASE(kNodeB, kPortB); };

    CHIP_ERROR outerErr = StartPASE(kNodeC, kPortA);

    EXPECT_EQ(innerErr, CHIP_NO_ERROR);
    EXPECT_EQ(outerErr, CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeC), nullptr);
    auto * inner = access.FindCommissioneeDevice(kNodeB);
    ASSERT_NE(inner, nullptr);
    EXPECT_TRUE(inner->IsSessionSetupInProgress());
    EXPECT_EQ(access.GetDeviceInPASEEstablishment(), inner);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, CHIP_ERROR_CONNECTION_ABORTED);
}

// A delegate that shuts the commissioner down from OnCommissioneeReleased must not have the call that triggered the
// callback go on to set up a new commissionee on the shut-down commissioner.
TEST_F(TestCommissioneeSessionLoss, EstablishPASEReplaceIsRejectedWhenReleaseCallbackShutsDownCommissioner)
{
    ASSERT_NE(PairIdle(kNodeA, kPortA, 0x1001), nullptr);
    Delegate().onReleased = [&](NodeId, CHIP_ERROR) { state->commissioner.Shutdown(); };

    CHIP_ERROR outerErr = StartPASE(kNodeC, kPortA);

    EXPECT_EQ(outerErr, CHIP_ERROR_INCORRECT_STATE);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, CHIP_ERROR_CONNECTION_ABORTED);
}

// A commissioner that has not asked for idle commissionees to be released on session loss keeps the commissionee, as the
// Python and Java controller bindings expect: they hold the commissionee's proxy across calls.
class TestCommissioneeSessionLossByDefault : public TestCommissioneeSessionLoss
{
    bool ReleasesIdleCommissioneeOnSessionRelease() const override { return false; }
};

TEST_F(TestCommissioneeSessionLossByDefault, IdleCommissioneeIsKeptWhenPASESessionIsReleased)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);

    access.GetSessionManager()->ExpireAllPASESessions();

    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), device);
    EXPECT_TRUE(Delegate().released.empty());

    EXPECT_EQ(state->commissioner.StopPairing(kNodeA), CHIP_NO_ERROR);
}

// CommissioningStageComplete clears the stage's proxy before OnCommissioningStatusUpdate, and the next stage records its
// proxy only after OnCommissioningStageStart. A PASE session released between the two stages must not release the
// commissionee being commissioned.
TEST_F(TestCommissioneeSessionLoss, CommissioneeIsKeptWhenSessionIsReleasedBetweenStages)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    ASSERT_EQ(state->commissioner.Commission(kNodeA), CHIP_NO_ERROR);
    // The first stage's read goes to a peer that never answers; end the stage here instead.
    access.CancelCommissioningInteractions();

    bool sessionReleased      = false;
    bool keptAfterRelease     = false;
    Delegate().onStatusUpdate = [&] {
        if (sessionReleased)
        {
            return;
        }
        sessionReleased = true;
        access.GetSessionManager()->ExpireAllPASESessions();
        keptAfterRelease = access.FindCommissioneeDevice(kNodeA) == device;
    };

    access.CommissioningStageComplete(CHIP_ERROR_TIMEOUT);

    ASSERT_TRUE(sessionReleased);
    EXPECT_TRUE(keptAfterRelease);
    EXPECT_EQ(Delegate().ReleasedCount(kNodeA), 0u);
    // Cleanup has no session to disarm the failsafe over; commissioning ends with its own completion.
    ASSERT_EQ(Delegate().commissioningCompletes.size(), 1u);
    EXPECT_EQ(Delegate().commissioningCompletes[0].error, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
}

// OnCommissioningStageStart runs before the commissioner records the stage's proxy. A PASE session released from inside
// it must not release the commissionee that the commissioning delegate is about to use. The release happens at the start
// of kCleanup, which needs no session to run.
TEST_F(TestCommissioneeSessionLoss, CommissioneeIsKeptWhenSessionIsReleasedFromStageStart)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    ASSERT_EQ(state->commissioner.Commission(kNodeA), CHIP_NO_ERROR);
    // The first stage's read goes to a peer that never answers; end the stage here instead.
    access.CancelCommissioningInteractions();

    bool sessionReleased    = false;
    bool keptAfterRelease   = false;
    Delegate().onStageStart = [&](CommissioningStage stage) {
        if (stage != CommissioningStage::kCleanup || sessionReleased)
        {
            return;
        }
        sessionReleased = true;
        access.GetSessionManager()->ExpireAllPASESessions();
        keptAfterRelease = access.FindCommissioneeDevice(kNodeA) == device;
    };

    access.CommissioningStageComplete(CHIP_ERROR_TIMEOUT);

    ASSERT_TRUE(sessionReleased);
    EXPECT_TRUE(keptAfterRelease);
    EXPECT_EQ(Delegate().ReleasedCount(kNodeA), 0u);
    // Commissioning ends with its own completion, and the commissionee goes with it.
    ASSERT_EQ(Delegate().commissioningCompletes.size(), 1u);
    EXPECT_EQ(Delegate().commissioningCompletes[0].error, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
}

// CloseSession's MarkForEviction reaches OnCommissioneeSessionReleased, which destroys the idle proxy, so
// CloseSession must not touch the proxy afterwards. A plain build passes by luck; the proof is the AddressSanitizer
// build (heap-backed pool). Keep this the last test: ASan stops the process at the first report.
TEST_F(TestCommissioneeSessionLoss, CloseSessionOnIdleCommissioneeReleasesItWithoutTouchingFreedProxy)
{
    Testing::DeviceCommissionerTestAccess access(&state->commissioner);
    auto * device = PairIdle(kNodeA, kPortA, 0x1001);
    ASSERT_NE(device, nullptr);
    bool releasedInsideClose = false;
    Delegate().onReleased    = [&](NodeId, CHIP_ERROR) { releasedInsideClose = access.FindCommissioneeDevice(kNodeA) == nullptr; };

    device->CloseSession();

    EXPECT_TRUE(releasedInsideClose);
    EXPECT_EQ(access.FindCommissioneeDevice(kNodeA), nullptr);
    ASSERT_EQ(Delegate().released.size(), 1u);
    EXPECT_EQ(Delegate().released[0].deviceId, kNodeA);
    EXPECT_EQ(Delegate().released[0].reason, kSessionReleasedReason);
}

} // namespace
