/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#include <controller/CHIPDeviceController.h>
#include <controller/SetUpCodePairer.h>
#include <controller/tests/DeviceCommissionerTestAccess.h>
#include <controller/tests/SetUpCodePairerTestAccess.h>
#include <inet/IPAddress.h>
#include <inet/InetInterface.h>
#include <lib/core/CHIPError.h>
#include <lib/dnssd/Types.h>
#include <lib/support/CodeUtils.h>
#include <system/SystemClock.h>
#include <system/SystemLayerImpl.h>
#include <transport/raw/PeerAddress.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>

using namespace chip;
using namespace chip::Controller;
using PairerAccess = chip::Testing::SetUpCodePairerTestAccess;

namespace {

template <typename T>
static typename std::enable_if<std::is_integral<T>::value, T>::type MakeTestConnectionObject(uint8_t *)
{
    return static_cast<T>(1);
}

template <typename T>
static typename std::enable_if<std::is_pointer<T>::value, T>::type MakeTestConnectionObject(uint8_t * storage)
{
    return reinterpret_cast<T>(storage);
}

// Records what the pairer reports to its caller.
class RecordingPairingDelegate : public DevicePairingDelegate
{
public:
    void OnStatusUpdate(DevicePairingDelegate::Status status) override
    {
        if (status == DevicePairingDelegate::Status::SecurePairingFailed)
        {
            mSecurePairingFailedCount++;
        }
    }

    void OnPairingComplete(CHIP_ERROR error, const std::optional<RendezvousParameters> &,
                           const std::optional<SetupPayload> &) override
    {
        mPairingCompleteCount++;
        mPairingCompleteError = error;
    }

    unsigned mSecurePairingFailedCount = 0;
    unsigned mPairingCompleteCount     = 0;
    CHIP_ERROR mPairingCompleteError   = CHIP_NO_ERROR;
};

constexpr uint16_t kDiscriminatorA = 0xABC;
constexpr uint16_t kDiscriminatorB = 0xDEF;

Inet::IPAddress ParseIP(const char * str)
{
    Inet::IPAddress addr;
    // The callers pass valid literals; treat a parse failure as a test bug.
    VerifyOrDie(Inet::IPAddress::FromString(str, addr));
    return addr;
}

// InterfaceId::PlatformType is an integer on the host builds these tests run on; cast explicitly so
// the suite's -Wconversion stays clean regardless of the exact underlying type.
Inet::InterfaceId MakeInterfaceId(unsigned int id)
{
#if CHIP_SYSTEM_CONFIG_USE_LWIP && !CHIP_SYSTEM_CONFIG_USE_OPENTHREAD_ENDPOINT
    static struct netif sNetifs[2] = {};
    VerifyOrDie(id >= 1 && id <= MATTER_ARRAY_SIZE(sNetifs));
    return Inet::InterfaceId(&sNetifs[id - 1]);
#else
    return Inet::InterfaceId(static_cast<Inet::InterfaceId::PlatformType>(id));
#endif
}

// Build a single-address commissionable-node resolution record for the given address and interface.
Dnssd::CommonResolutionData MakeResolutionData(const Inet::IPAddress & ip, Inet::InterfaceId interfaceId)
{
    Dnssd::CommonResolutionData data;
    data.interfaceId  = interfaceId;
    data.numIPs       = 1;
    data.ipAddress[0] = ip;
    data.port         = 5540;
    return data;
}

// DeviceCommissioner is too large to embed in a test fixture (it exceeds
// the pw_unit_test light backend's static memory pool).  Heap-allocate it
// along with the SetUpCodePairer and test accessor that depend on it.
class TestSetUpCodePairer : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override
    {
        mSystemLayer = std::make_unique<System::LayerImpl>();
        ASSERT_EQ(mSystemLayer->Init(), CHIP_NO_ERROR);
        mCommissioner = std::make_unique<DeviceCommissioner>();
        mPairer       = std::make_unique<SetUpCodePairer>(mCommissioner.get());
        mPairer->SetSystemLayer(mSystemLayer.get());
        mAccess = std::make_unique<PairerAccess>(mPairer.get());
    }

    void TearDown() override
    {
        mAccess.reset();
        mPairer.reset();
        mCommissioner.reset();
        mSystemLayer->Shutdown();
        mSystemLayer.reset();
    }

protected:
    PairerAccess & Access() { return *mAccess; }
    DeviceCommissioner & Commissioner() { return *mCommissioner; }

private:
    std::unique_ptr<System::LayerImpl> mSystemLayer;
    std::unique_ptr<DeviceCommissioner> mCommissioner;
    std::unique_ptr<SetUpCodePairer> mPairer;
    std::unique_ptr<PairerAccess> mAccess;
};

#if CHIP_SUPPORT_THREAD_MESHCOP
TEST_F(TestSetUpCodePairer, GenericPASEClearsPreviousThreadMeshcopParameters)
{
    auto & commissioner = Commissioner();
    PairerAccess access(&Testing::DeviceCommissionerTestAccess(&commissioner).GetSetUpCodePairer());
    constexpr char kSetupCode[] = "34970112332";

    // The commissioner has no system layer in this fixture, so discovery cannot start.
    ASSERT_EQ(commissioner.EstablishPASEConnection(1, kSetupCode, DiscoveryType::kAll, NullOptional,
                                                   MakeOptional(SetUpCodePairer::ThreadMeshcopCommissionParameters{})),
              CHIP_ERROR_INCORRECT_STATE);
    ASSERT_TRUE(access.HasThreadMeshcopCommissionParams());

    ASSERT_EQ(commissioner.EstablishPASEConnection(1, kSetupCode), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_FALSE(access.HasThreadMeshcopCommissionParams());
}
#endif // CHIP_SUPPORT_THREAD_MESHCOP

// When the discovery timeout fires while a PASE attempt is in progress,
// every transport keeps running: BLE, Wi-Fi PAF and NFC self-terminate, and
// DNS-SD gets a new window if the attempt fails with nothing else to try.
TEST_F(TestSetUpCodePairer, TimeoutDuringPASE_PreservesAllTransports)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForPASE(true);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    Access().SetWaitingForDiscovery(PairerAccess::kBLETransport, true);

    Access().FireTimeoutCallback();

    // DNS-SD must keep running so a commissionee advertising during the attempt is still found.
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    // BLE must be preserved — it may still discover a commissionee.
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kBLETransport));
    // PASE state must not be disturbed.
    EXPECT_TRUE(Access().GetWaitingForPASE());
}

// When the discovery timeout fires with no PASE in progress,
// all transports should be stopped and failure reported.
TEST_F(TestSetUpCodePairer, TimeoutNoPASE_StopsAllTransports)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForPASE(false);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    Access().SetWaitingForDiscovery(PairerAccess::kBLETransport, true);

    Access().FireTimeoutCallback();

    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kBLETransport));
    // StopPairingIfTransportsExhausted should have reported failure and cleared mRemoteId.
    EXPECT_EQ(Access().GetRemoteId(), kUndefinedNodeId);
}

// When a PASE attempt fails (OnPairingComplete with error) and DNS-SD
// is still running, DNS-SD should NOT be stopped.  Keeping DNS-SD alive
// keeps DiscoveryInProgress() true, which suppresses premature failure
// through OnStatusUpdate, TryNextRendezvousParameters, and
// StopPairingIfTransportsExhausted.
TEST_F(TestSetUpCodePairer, PASEFailure_DNSSDStaysAlive)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    Access().SetWaitingForDiscovery(PairerAccess::kBLETransport, true);

    // Simulate a UDP PASE attempt: set mCurrentPASEParameters and enter
    // the PASE-waiting state (as ConnectToDiscoveredDevice would).
    SetUpCodePairerParameters udpParams;
    udpParams.SetPeerAddress(Transport::PeerAddress::UDP(Inet::IPAddress::Any, 5540));
    Access().SetCurrentPASEParameters(udpParams);
    Access().ExpectPASEEstablishment();

    // PASE fails.
    Access().CallOnPairingComplete(CHIP_ERROR_TIMEOUT);

    // DNS-SD must still be running — the 30s timeout is its natural upper bound.
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    // BLE must still be running.
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kBLETransport));
    // The pairer should still be active (not yet reported failure).
    EXPECT_NE(Access().GetRemoteId(), kUndefinedNodeId);
    // The error should be saved for later.
    EXPECT_EQ(Access().GetLastPASEError(), CHIP_ERROR_TIMEOUT);
    // mCurrentPASEParameters should have been cleared.
    EXPECT_FALSE(Access().HasCurrentPASEParameters());
}

// When a PASE attempt fails synchronously in ConnectToDiscoveredDevice,
// mCurrentPASEParameters must be cleared so a later non-UDP PASE
// completion cannot incorrectly use stale parameters for ReconfirmRecord.
TEST_F(TestSetUpCodePairer, SyncPASEFailure_ClearsCurrentPASEParameters)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);

    // Set up stale UDP parameters (as if ConnectToDiscoveredDevice had set
    // them before calling PairDevice, which then failed synchronously).
    SetUpCodePairerParameters udpParams;
    udpParams.SetPeerAddress(Transport::PeerAddress::UDP(Inet::IPAddress::Any, 5540));
    Access().SetCurrentPASEParameters(udpParams);

    // Now simulate a subsequent non-UDP PASE completion (e.g., BLE PASE
    // succeeds or fails).  ExpectPASEEstablishment + OnPairingComplete
    // with success exercises ResetDiscoveryState which clears everything.
    // Instead, verify directly that after a PASE failure the stale
    // parameters don't persist: simulate a PASE completion with error.
    Access().ExpectPASEEstablishment();
    Access().CallOnPairingComplete(CHIP_ERROR_CONNECTION_ABORTED);

    // mCurrentPASEParameters must be cleared — stale UDP params must not
    // survive to confuse a later ReconfirmRecord check.
    EXPECT_FALSE(Access().HasCurrentPASEParameters());
}

#if CONFIG_NETWORK_LAYER_BLE
TEST_F(TestSetUpCodePairer, DeferredBleDiscoveryQueuesReconnectableParams)
{
    Access().SetWaitingForPASE(true);

    uint8_t connectionObjectStorage;
    BLE_CONNECTION_OBJECT connObj = MakeTestConnectionObject<BLE_CONNECTION_OBJECT>(&connectionObjectStorage);
    Access().CallOnDiscoveredDeviceOverBle(connObj, std::optional<uint16_t>{ 3840 });

    ASSERT_EQ(Access().GetDiscoveredParametersCount(), 1u);

    const auto & params = Access().FrontDiscoveredParameters();
    EXPECT_EQ(params.GetPeerAddress().GetTransportType(), Transport::Type::kBle);
    EXPECT_FALSE(params.HasConnectionObject());
    EXPECT_FALSE(params.HasDiscoveredObject());
    ASSERT_TRUE(params.mLongDiscriminator.has_value());
    EXPECT_EQ(params.mLongDiscriminator, std::optional<uint16_t>{ 3840 });
}
#endif

// A non-link-local address advertised on two different interfaces resolves to the same
// interface-less PeerAddress (we rely on the routing table, not the discovery interface), so the
// two candidates must be treated as coalescible.
TEST_F(TestSetUpCodePairer, CanCoalesce_NonLinkLocalSameAddressDifferentInterfaces)
{
    const Inet::IPAddress global = ParseIP("2001:db8::1");
    SetUpCodePairerParameters a(MakeResolutionData(global, MakeInterfaceId(1)), kDiscriminatorA, 0);
    SetUpCodePairerParameters b(MakeResolutionData(global, MakeInterfaceId(2)), kDiscriminatorA, 0);
    EXPECT_TRUE(a.CanCoalesceWith(b));
}

// A link-local address keeps its interface in the PeerAddress, so the same address on two
// interfaces is two genuinely distinct destinations and must not coalesce.
TEST_F(TestSetUpCodePairer, CannotCoalesce_LinkLocalSameAddressDifferentInterfaces)
{
    const Inet::IPAddress lla = ParseIP("fe80::1");
    SetUpCodePairerParameters a(MakeResolutionData(lla, MakeInterfaceId(1)), kDiscriminatorA, 0);
    SetUpCodePairerParameters b(MakeResolutionData(lla, MakeInterfaceId(2)), kDiscriminatorA, 0);
    EXPECT_FALSE(a.CanCoalesceWith(b));
}

// The long discriminator selects which setup payload's passcode we use, so candidates that share a
// PeerAddress but carry different discriminators must not coalesce.
TEST_F(TestSetUpCodePairer, CannotCoalesce_DifferentLongDiscriminator)
{
    const Inet::IPAddress global = ParseIP("2001:db8::1");
    SetUpCodePairerParameters a(MakeResolutionData(global, Inet::InterfaceId::Null()), kDiscriminatorA, 0);
    SetUpCodePairerParameters b(MakeResolutionData(global, Inet::InterfaceId::Null()), kDiscriminatorB, 0);
    EXPECT_FALSE(a.CanCoalesceWith(b));
}

// MRP configuration is a PASE connection input; candidates that differ only in their MRP intervals
// must not coalesce.
TEST_F(TestSetUpCodePairer, CannotCoalesce_DifferentMRPConfig)
{
    const Inet::IPAddress global = ParseIP("2001:db8::1");
    auto dataA                   = MakeResolutionData(global, Inet::InterfaceId::Null());
    dataA.mrpRetryIntervalIdle   = System::Clock::Milliseconds32(1000);
    auto dataB                   = MakeResolutionData(global, Inet::InterfaceId::Null());
    dataB.mrpRetryIntervalIdle   = System::Clock::Milliseconds32(2000);
    SetUpCodePairerParameters a(dataA, kDiscriminatorA, 0);
    SetUpCodePairerParameters b(dataB, kDiscriminatorA, 0);
    EXPECT_FALSE(a.CanCoalesceWith(b));
}

// Different IP addresses are different destinations and must not coalesce.
TEST_F(TestSetUpCodePairer, CannotCoalesce_DifferentAddress)
{
    SetUpCodePairerParameters a(MakeResolutionData(ParseIP("2001:db8::1"), Inet::InterfaceId::Null()), kDiscriminatorA, 0);
    SetUpCodePairerParameters b(MakeResolutionData(ParseIP("2001:db8::2"), Inet::InterfaceId::Null()), kDiscriminatorA, 0);
    EXPECT_FALSE(a.CanCoalesceWith(b));
}

// NotifyCommissionableDeviceDiscovered must drop a duplicate address within a single advertisement
// (the same non-link-local IP listed twice) instead of queuing a redundant PASE attempt.  Waiting
// for PASE is asserted so ConnectToDiscoveredDevice does not drain the queue before we inspect it.
TEST_F(TestSetUpCodePairer, NotifyDiscovered_DropsDuplicateAddressesInOneRecord)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForPASE(true);

    const Inet::IPAddress global = ParseIP("2001:db8::1");
    auto data                    = MakeResolutionData(global, Inet::InterfaceId::Null());
    data.numIPs                  = 2;
    data.ipAddress[0]            = global;
    data.ipAddress[1]            = global; // same address advertised twice

    Access().NotifyCommissionableDeviceDiscovered(data, kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 1u);
}

// The same non-link-local device rediscovered on a second interface must not add a second identical
// queue entry, but a genuinely different address must.
TEST_F(TestSetUpCodePairer, NotifyDiscovered_CoalescesAcrossCallbacks)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForPASE(true);

    const Inet::IPAddress global = ParseIP("2001:db8::1");
    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(global, MakeInterfaceId(1)), kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 1u);

    // Same non-link-local address, different interface -> coalesces.
    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(global, MakeInterfaceId(2)), kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 1u);

    // Different address -> new entry.
    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(ParseIP("2001:db8::2"), MakeInterfaceId(1)), kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 2u);
}

// Puts the pairer in the middle of a UDP PASE attempt to the given candidate, as
// ConnectToDiscoveredDevice does after popping it from the queue: the attempt carries the
// passcode and discriminator of the setup payload that matched, which a newly discovered
// candidate does not have yet.
void StartPASEAttempt(PairerAccess & access, const SetUpCodePairerParameters & params)
{
    SetUpCodePairerParameters attempt(params);
    SetupDiscriminator discriminator;
    discriminator.SetLongValue(kDiscriminatorA);
    attempt.SetSetupPINCode(20202021);
    attempt.SetSetupDiscriminator(discriminator);
    access.SetCurrentPASEParameters(attempt);
    access.ExpectPASEEstablishment();
}

// A copy of the candidate a PASE attempt is already using (the same non-link-local address reported
// again on another interface) must not be queued for a second, identical attempt.
TEST_F(TestSetUpCodePairer, NotifyDiscovered_DropsCandidateOfAttemptInProgress)
{
    Access().SetRemoteId(1);
    const Inet::IPAddress global = ParseIP("2001:db8::1");
    StartPASEAttempt(Access(), SetUpCodePairerParameters(MakeResolutionData(global, MakeInterfaceId(1)), kDiscriminatorA, 0));

    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(global, MakeInterfaceId(2)), kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 0u);
}

// A commissionee that drops off the network and advertises the same address again after its PASE
// attempt failed (for example after a reboot) must be attempted again in the same pairing.
TEST_F(TestSetUpCodePairer, NotifyDiscovered_RequeuesAddressReadvertisedAfterFailure)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    const Inet::IPAddress address = ParseIP("2001:db8::1");
    StartPASEAttempt(Access(), SetUpCodePairerParameters(MakeResolutionData(address, MakeInterfaceId(1)), kDiscriminatorA, 0));
    Access().CallOnPairingComplete(CHIP_ERROR_TIMEOUT);
    EXPECT_NE(Access().GetRemoteId(), kUndefinedNodeId);

    // Hold the queue so ConnectToDiscoveredDevice does not drain it before we inspect it.
    Access().SetWaitingForPASE(true);

    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(address, MakeInterfaceId(1)), kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 1u);
}

// The failure-timing cases below share one shape: a PASE attempt times out while DNS-SD is still
// looking and nothing else is queued.  The pairer starts a new discovery window from the failure,
// and the pairing ends, reporting failure, when that window ends with nothing found.  The caller
// registers `delegate` before the attempt starts; the failure reaches it as one SecurePairingFailed.
void ExpectTimeoutEndsWhenRestartedWindowEnds(PairerAccess & access, const RecordingPairingDelegate & delegate)
{
    access.CallOnPairingComplete(CHIP_ERROR_TIMEOUT);
    EXPECT_NE(access.GetRemoteId(), kUndefinedNodeId);
    EXPECT_TRUE(access.GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_TRUE(access.IsDiscoveryTimerActive());
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 0u);

    access.FireTimeoutCallback();
    EXPECT_FALSE(access.GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_EQ(access.GetRemoteId(), kUndefinedNodeId);
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 1u);
}

// A lone candidate whose address never answers.
TEST_F(TestSetUpCodePairer, LoneDeadCandidate_FailsWhenRestartedWindowEnds)
{
    RecordingPairingDelegate delegate;
    Commissioner().RegisterPairingDelegate(&delegate);
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    StartPASEAttempt(Access(),
                     SetUpCodePairerParameters(MakeResolutionData(ParseIP("2001:db8::1"), MakeInterfaceId(1)), kDiscriminatorA, 0));
    ExpectTimeoutEndsWhenRestartedWindowEnds(Access(), delegate);
    Commissioner().RegisterPairingDelegate(nullptr);
}

// A commissionee that answers and rejects the setup passcode after the discovery window has ended
// during the attempt.  A new window cannot help, so the pairing fails right away, as it would have
// if DNS-SD had been stopped when the window ended.
TEST_F(TestSetUpCodePairer, PasscodeRejectedAfterDiscoveryTimeout_FailsWithoutNewWindow)
{
    RecordingPairingDelegate delegate;
    Commissioner().RegisterPairingDelegate(&delegate);
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    StartPASEAttempt(Access(),
                     SetUpCodePairerParameters(MakeResolutionData(ParseIP("2001:db8::1"), MakeInterfaceId(1)), kDiscriminatorA, 0));
    Access().FireTimeoutCallback();

    // The commissioner reports SecurePairingFailed before OnPairingComplete.  DNS-SD is still running at
    // that point, so the pairer holds the status back.
    Access().CallOnStatusUpdate(DevicePairingDelegate::Status::SecurePairingFailed);
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 0u);

    // With DNS-SD stopped and nothing queued, OnPairingComplete reports the failure itself instead of
    // waiting for another discovery window, and delivers the status it held back first.
    Access().CallOnPairingComplete(CHIP_ERROR_INVALID_PASE_PARAMETER);
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_FALSE(Access().IsDiscoveryTimerActive());
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 0u);
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 1u);
    EXPECT_EQ(delegate.mPairingCompleteCount, 1u);
    EXPECT_EQ(delegate.mPairingCompleteError, CHIP_ERROR_INVALID_PASE_PARAMETER);
    Commissioner().RegisterPairingDelegate(nullptr);
}

// A failure that ends the pairing after the window without a SecurePairingFailed status from the
// commissioner (a BLE or Wi-Fi PAF connection error, for example) must not gain one.
TEST_F(TestSetUpCodePairer, FailureWithoutStatusAfterDiscoveryTimeout_ReportsNoStatus)
{
    RecordingPairingDelegate delegate;
    Commissioner().RegisterPairingDelegate(&delegate);
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    StartPASEAttempt(Access(),
                     SetUpCodePairerParameters(MakeResolutionData(ParseIP("2001:db8::1"), MakeInterfaceId(1)), kDiscriminatorA, 0));
    Access().FireTimeoutCallback();

    Access().CallOnPairingComplete(CHIP_ERROR_CONNECTION_ABORTED);
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 0u);
    EXPECT_EQ(delegate.mPairingCompleteCount, 1u);
    EXPECT_EQ(delegate.mPairingCompleteError, CHIP_ERROR_CONNECTION_ABORTED);
    Commissioner().RegisterPairingDelegate(nullptr);
}

// A PASE attempt over BLE that fails after the first discovery window has ended: DNS-SD is still
// running, so the pairing gets a new window instead of failing at once.
TEST_F(TestSetUpCodePairer, BLEFailureAfterDiscoveryTimeout_FailsWhenRestartedWindowEnds)
{
    RecordingPairingDelegate delegate;
    Commissioner().RegisterPairingDelegate(&delegate);
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    Access().ExpectPASEEstablishment();
    Access().FireTimeoutCallback();
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    ExpectTimeoutEndsWhenRestartedWindowEnds(Access(), delegate);
    Commissioner().RegisterPairingDelegate(nullptr);
}

// The discovery window can end during a PASE attempt while another candidate waits in the queue.  If
// the attempt fails and that candidate cannot even start PASE, the pairer is left waiting on DNS-SD;
// it must then have a discovery window that ends, or the pairing never completes.
TEST_F(TestSetUpCodePairer, PASEFailureAfterDiscoveryTimeout_NextCandidateFailsToStart_StartsNewDiscoveryWindow)
{
    RecordingPairingDelegate delegate;
    Commissioner().RegisterPairingDelegate(&delegate);
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    SetupPayload payload;
    payload.setUpPINCode = 20202021;
    payload.discriminator.SetLongValue(kDiscriminatorA);
    Access().SetSetupPayload(payload);
    StartPASEAttempt(Access(),
                     SetUpCodePairerParameters(MakeResolutionData(ParseIP("2001:db8::1"), MakeInterfaceId(1)), kDiscriminatorA, 0));
    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(ParseIP("2001:db8::2"), MakeInterfaceId(1)), kDiscriminatorA);
    ASSERT_EQ(Access().GetDiscoveredParametersCount(), 1u);
    Access().FireTimeoutCallback();

    // The commissioner in this fixture is not initialized, so the queued candidate fails to start PASE.
    Access().CallOnPairingComplete(CHIP_ERROR_TIMEOUT);

    EXPECT_NE(Access().GetRemoteId(), kUndefinedNodeId);
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_TRUE(Access().IsDiscoveryTimerActive());
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 0u);

    // The failure reaches the caller once, as SecurePairingFailed, when the new window ends.
    Access().FireTimeoutCallback();
    EXPECT_EQ(Access().GetRemoteId(), kUndefinedNodeId);
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 1u);
    Commissioner().RegisterPairingDelegate(nullptr);
}

// When the discovery window ends while a PASE attempt is in progress, DNS-SD must keep running so a
// commissionee that starts advertising another address during the attempt is still found.
TEST_F(TestSetUpCodePairer, DiscoveryTimeoutDuringPASE_KeepsDNSSDRunning)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    StartPASEAttempt(Access(),
                     SetUpCodePairerParameters(MakeResolutionData(ParseIP("2001:db8::1"), MakeInterfaceId(1)), kDiscriminatorA, 0));

    Access().FireTimeoutCallback();
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));

    Access().NotifyCommissionableDeviceDiscovered(MakeResolutionData(ParseIP("2001:db8::2"), MakeInterfaceId(1)), kDiscriminatorA);
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 1u);
}

// After a PASE attempt fails with nothing else to try, the pairer must keep looking for another
// discovery window instead of failing as soon as the original window has run out.
TEST_F(TestSetUpCodePairer, PASEFailureAfterDiscoveryTimeout_StartsNewDiscoveryWindow)
{
    RecordingPairingDelegate delegate;
    Commissioner().RegisterPairingDelegate(&delegate);
    Access().SetRemoteId(1);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    StartPASEAttempt(Access(),
                     SetUpCodePairerParameters(MakeResolutionData(ParseIP("2001:db8::1"), MakeInterfaceId(1)), kDiscriminatorA, 0));
    Access().FireTimeoutCallback();

    Access().CallOnPairingComplete(CHIP_ERROR_TIMEOUT);

    EXPECT_NE(Access().GetRemoteId(), kUndefinedNodeId);
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_TRUE(Access().IsDiscoveryTimerActive());
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 0u);

    // When that window ends with no PASE attempt in progress, discovery stops and pairing fails, and the
    // failure reaches the caller once, as SecurePairingFailed.
    Access().FireTimeoutCallback();
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_EQ(Access().GetRemoteId(), kUndefinedNodeId);
    EXPECT_EQ(delegate.mSecurePairingFailedCount, 1u);
    Commissioner().RegisterPairingDelegate(nullptr);
}

} // namespace
