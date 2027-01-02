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

class RecordingPairingDelegate : public DevicePairingDelegate
{
public:
    void OnStatusUpdate(DevicePairingDelegate::Status status) override
    {
        mStatusUpdates++;
        mLastStatus = status;
    }

    void OnPairingComplete(CHIP_ERROR error) override
    {
        mPairingCompletes++;
        mLastPairingError = error;
    }

    uint32_t mStatusUpdates = 0;
    DevicePairingDelegate::Status mLastStatus{};
    uint32_t mPairingCompletes   = 0;
    CHIP_ERROR mLastPairingError = CHIP_NO_ERROR;
};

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
        if (mCommissionerAllowsPASE)
        {
            Testing::DeviceCommissionerTestAccess(mCommissioner.get()).ReleaseAllCommissioneeDevices();
        }
        mAccess.reset();
        mPairer.reset();
        mCommissioner.reset();
        mSystemLayer->Shutdown();
        mSystemLayer.reset();
    }

protected:
    PairerAccess & Access() { return *mAccess; }
    DeviceCommissioner & Commissioner() { return *mCommissioner; }

    void StartPASEAttempt(const Transport::PeerAddress & peer, int32_t otherWaitingTransport = -1)
    {
        mCommissioner->RegisterPairingDelegate(&mDelegate);
        Access().SetRemoteId(1);

        SetupPayload payload;
        payload.setUpPINCode = 20202021;
        Access().PushSetupPayload(payload);
        SetUpCodePairerParameters params;
        params.SetPeerAddress(peer);
        Access().PushDiscoveredParameters(params);
        AllowPASEAttempts();
        EXPECT_TRUE(Access().CallConnectToDiscoveredDevice());

        Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
        if (otherWaitingTransport >= 0)
        {
            Access().SetWaitingForDiscovery(otherWaitingTransport, true);
        }
    }

    void FailPASE(CHIP_ERROR error)
    {
        Access().CallOnStatusUpdate(DevicePairingDelegate::Status::SecurePairingFailed);
        Access().CallOnPairingComplete(error);
    }

    // Lets the commissioner start a PASE attempt: with kPaseOnly the pairer calls EstablishPASEConnection(), and
    // the commissioner finds a commissionee for the same node id and peer address (NFC candidates resolve to the
    // default UDP address) whose session setup is in progress, and returns CHIP_NO_ERROR.  The commissioner is not
    // initialized in this fixture, so without this every attempt is rejected synchronously with
    // CHIP_ERROR_INCORRECT_STATE.  ReleaseCommissioneeDevices() must run before the test ends.
    void AllowPASEAttempts()
    {
        Testing::DeviceCommissionerTestAccess access(mCommissioner.get());
        access.MarkInitialized();
        access.AddPASESetupInProgressDevice(1, Transport::PeerAddress::UDP(Inet::IPAddress::Any));
        Access().SetConnectionType(SetupCodePairerBehaviour::kPaseOnly);
        mCommissionerAllowsPASE = true;
    }

    // The pairer registers itself as the commissioner's pairing delegate for as long as it waits for PASE.
    bool CommissionerDelegateIsPairer() const { return mCommissioner->GetPairingDelegate() == mPairer.get(); }

    RecordingPairingDelegate mDelegate;

private:
    std::unique_ptr<System::LayerImpl> mSystemLayer;
    std::unique_ptr<DeviceCommissioner> mCommissioner;
    std::unique_ptr<SetUpCodePairer> mPairer;
    std::unique_ptr<PairerAccess> mAccess;
    bool mCommissionerAllowsPASE = false;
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
// DNS-SD should be stopped (it runs indefinitely) but other transports
// (BLE, Wi-Fi PAF, NFC) should be left alone since they self-terminate.
TEST_F(TestSetUpCodePairer, TimeoutDuringPASE_StopsDNSSD_PreservesOtherTransports)
{
    Access().SetRemoteId(1);
    Access().SetWaitingForPASE(true);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);
    Access().SetWaitingForDiscovery(PairerAccess::kBLETransport, true);

    Access().FireTimeoutCallback();

    // DNS-SD must be stopped to prevent DiscoveryInProgress() from being stuck true.
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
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

TEST_F(TestSetUpCodePairer, NFCPASEFailure_ReportedWithoutWaitingForDNSSD)
{
    StartPASEAttempt(Transport::PeerAddress::NFC(0x1234));

    FailPASE(CHIP_ERROR_INTEGRITY_CHECK_FAILED);

    EXPECT_EQ(mDelegate.mStatusUpdates, 1u);
    EXPECT_EQ(mDelegate.mLastStatus, DevicePairingDelegate::Status::SecurePairingFailed);
    EXPECT_EQ(mDelegate.mPairingCompletes, 1u);
    EXPECT_EQ(mDelegate.mLastPairingError, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
}

TEST_F(TestSetUpCodePairer, NFCPASEFailure_EndsPairingAttempt)
{
    StartPASEAttempt(Transport::PeerAddress::NFC(0x1234));
    // StartPASEAttempt never arms the discovery timer, so arm it to prove the failure cancels it.
    ASSERT_EQ(Access().ArmDiscoveryTimer(), CHIP_NO_ERROR);
    ASSERT_TRUE(Access().IsDiscoveryTimerActive());
    FailPASE(CHIP_ERROR_INTEGRITY_CHECK_FAILED);

    EXPECT_FALSE(Access().IsDiscoveryTimerActive());
    EXPECT_EQ(Access().GetRemoteId(), kUndefinedNodeId);
    EXPECT_EQ(Access().GetSetupPayloadsCount(), 0u);

    Access().FireTimeoutCallback();

    EXPECT_EQ(mDelegate.mStatusUpdates, 1u);
    EXPECT_EQ(mDelegate.mPairingCompletes, 1u);
}

TEST_F(TestSetUpCodePairer, NFCPASEFailure_WaitsForOtherDiscovery)
{
    StartPASEAttempt(Transport::PeerAddress::NFC(0x1234), PairerAccess::kWiFiPAFTransport);

    FailPASE(CHIP_ERROR_INTEGRITY_CHECK_FAILED);

    EXPECT_EQ(mDelegate.mStatusUpdates, 0u);
    EXPECT_EQ(mDelegate.mPairingCompletes, 0u);
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kWiFiPAFTransport));
}

TEST_F(TestSetUpCodePairer, NFCPASEFailure_KeepsDNSSDWhileCandidatesQueued)
{
    StartPASEAttempt(Transport::PeerAddress::NFC(0x1234));
    SetUpCodePairerParameters queued;
    queued.SetPeerAddress(Transport::PeerAddress::NFC(0x5678));
    Access().PushDiscoveredParameters(queued);

    Access().CallOnStatusUpdate(DevicePairingDelegate::Status::SecurePairingFailed);

    EXPECT_EQ(mDelegate.mStatusUpdates, 0u);
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
}

// A failed PASE attempt must start the next queued candidate, and that attempt must still be in progress
// afterwards.  Without a commissioner that accepts the attempt, a dropped candidate looks the same as an
// attempted one (both empty the queue and both leave DNS-SD running), so the commissioner accepts it here.
TEST_F(TestSetUpCodePairer, QueuedCandidate_AttemptedAfterPASEFailure)
{
    StartPASEAttempt(Transport::PeerAddress::UDP(Inet::IPAddress::Any, 5540));
    SetUpCodePairerParameters queued;
    queued.SetPeerAddress(Transport::PeerAddress::NFC(0x5678));
    Access().PushDiscoveredParameters(queued);
    ASSERT_FALSE(Access().GetLastPASEAttemptWasOverNFC());
    ASSERT_EQ(Access().GetDiscoveredParametersCount(), 1u);

    FailPASE(CHIP_ERROR_INTEGRITY_CHECK_FAILED);

    // The queued NFC candidate was taken off the queue and its attempt was accepted, so we are waiting on it.
    EXPECT_TRUE(Access().GetLastPASEAttemptWasOverNFC());
    EXPECT_EQ(Access().GetDiscoveredParametersCount(), 0u);
    EXPECT_TRUE(Access().GetWaitingForPASE());
    EXPECT_TRUE(CommissionerDelegateIsPairer());
    // The failure is held back until that attempt finishes.
    EXPECT_EQ(Access().GetLastPASEError(), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
    EXPECT_EQ(mDelegate.mStatusUpdates, 0u);
    EXPECT_EQ(mDelegate.mPairingCompletes, 0u);
    EXPECT_NE(Access().GetRemoteId(), kUndefinedNodeId);
}

TEST_F(TestSetUpCodePairer, UDPPASEFailure_WaitsForDNSSD)
{
    StartPASEAttempt(Transport::PeerAddress::UDP(Inet::IPAddress::Any, 5540));

    FailPASE(CHIP_ERROR_INTEGRITY_CHECK_FAILED);

    EXPECT_EQ(mDelegate.mStatusUpdates, 0u);
    EXPECT_EQ(mDelegate.mPairingCompletes, 0u);
    EXPECT_TRUE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_NE(Access().GetRemoteId(), kUndefinedNodeId);
}

// The commissioner in this fixture rejects an attempt synchronously (CHIP_ERROR_INCORRECT_STATE), so no
// OnStatusUpdate or OnPairingComplete comes for it.
TEST_F(TestSetUpCodePairer, NFCSyncPASEFailure_ReportedWithoutWaitingForDNSSD)
{
    Commissioner().RegisterPairingDelegate(&mDelegate);
    Access().SetRemoteId(1);
    SetupPayload payload;
    payload.setUpPINCode = 20202021;
    Access().PushSetupPayload(payload);
    SetUpCodePairerParameters params;
    params.SetPeerAddress(Transport::PeerAddress::NFC(0x1234));
    Access().PushDiscoveredParameters(params);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);

    EXPECT_FALSE(Access().CallConnectToDiscoveredDevice());

    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_EQ(mDelegate.mStatusUpdates, 1u);
    EXPECT_EQ(mDelegate.mLastStatus, DevicePairingDelegate::Status::SecurePairingFailed);
    EXPECT_EQ(Access().GetRemoteId(), kUndefinedNodeId);
    // The pairing ends with the last PASE error, so this is the error reported instead of CHIP_ERROR_TIMEOUT.
    EXPECT_EQ(Access().GetLastPASEError(), CHIP_ERROR_INCORRECT_STATE);

    Access().FireTimeoutCallback();

    EXPECT_EQ(mDelegate.mStatusUpdates, 1u);
    EXPECT_EQ(mDelegate.mPairingCompletes, 0u);
}

// An NFC candidate queued behind a failed attempt is tried from OnPairingComplete, and fails synchronously there.
TEST_F(TestSetUpCodePairer, NFCSyncPASEFailure_AfterQueuedAttemptReportedOnce)
{
    Commissioner().RegisterPairingDelegate(&mDelegate);
    Access().SetRemoteId(1);
    SetupPayload payload;
    payload.setUpPINCode = 20202021;
    Access().PushSetupPayload(payload);
    Access().ExpectPASEEstablishment();
    SetUpCodePairerParameters queued;
    queued.SetPeerAddress(Transport::PeerAddress::NFC(0x5678));
    Access().PushDiscoveredParameters(queued);
    Access().SetWaitingForDiscovery(PairerAccess::kIPTransport, true);

    FailPASE(CHIP_ERROR_INTEGRITY_CHECK_FAILED);

    EXPECT_TRUE(Access().GetLastPASEAttemptWasOverNFC());
    EXPECT_FALSE(Access().GetWaitingForDiscovery(PairerAccess::kIPTransport));
    EXPECT_EQ(mDelegate.mStatusUpdates, 1u);
    EXPECT_EQ(mDelegate.mPairingCompletes, 0u);
    EXPECT_EQ(Access().GetRemoteId(), kUndefinedNodeId);
    EXPECT_EQ(Access().GetLastPASEError(), CHIP_ERROR_INCORRECT_STATE);
}

} // namespace
