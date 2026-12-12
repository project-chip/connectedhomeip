#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits.h>
#include <mutex>
#include <string.h>
#include <vector>

#include <fuzztest/fuzztest_core.h>
#include <gtest/gtest.h>

#include <app/icd/server/ICDServerConfig.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <credentials/tests/CHIPCert_test_vectors.h>
#include <crypto/DefaultSessionKeystore.h>
#include <inet/tests/TestInetCommon.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/core/ScopedNodeId.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/secure_channel/CASEServer.h>
#include <protocols/secure_channel/CASESession.h>
#include <protocols/secure_channel/SimpleSessionResumptionStorage.h>
#include <system/TLVPacketBufferBackingStore.h>
#include <transport/raw/MessageHeader.h>

namespace chip {
namespace Testing {

using namespace std;

using namespace Crypto;
using namespace Credentials;
using namespace TestCerts;
using namespace fuzztest;
using namespace Transport;
using namespace Messaging;
using namespace System::Clock::Literals;
using namespace TLV;
using namespace System;

NodeId kFlowNode01_01 = 0xDEDEDEDE00010001;
NodeId kFlowNode01_02 = 0xDEDEDEDE00010002;

constexpr uint16_t kMaxGroupsPerFuzz    = 5;
constexpr uint16_t kMaxGroupKeysPerFuzz = 8;

class FuzzCASELoopbackMessagingContext : public chip::Testing::MessagingContext
{
public:
    ~FuzzCASELoopbackMessagingContext() {}

    static auto & GetSystemLayer() { return spLoopbackTransportManager->GetSystemLayer(); }
    static auto & GetLoopback() { return spLoopbackTransportManager->GetLoopback(); }
    static auto & GetTransportMgr() { return spLoopbackTransportManager->GetTransportMgr(); }
    static auto & GetIOContext() { return spLoopbackTransportManager->GetIOContext(); }

    template <typename... Ts>
    static void DrainAndServiceIO(Ts... args)
    {
        return spLoopbackTransportManager->DrainAndServiceIO(args...);
    }

    // Bounded, non-blocking IO pump: DrainAndServiceIO() reaches
    // IOContext::DriveIO(), which polls with a real 10 ms timeout, so idle
    // rounds would repeatedly delay fuzz iterations even when the first send
    // fails immediately. Zero-wait ServiceEvents() passes deliver everything
    // already queued on the loopback without sleeping, while CASE's
    // asynchronous sigma work is still drained by the PlatformMgr event-loop
    // rounds in TestCASEFlow::ServiceEvents().
    static void DrainLoopbackNonBlocking()
    {
        constexpr int kMaxRounds = 8;
        for (int i = 0; i < kMaxRounds && GetLoopback().HasPendingMessages(); ++i)
        {
            ServiceEvents(0);
        }
    }

    // Process-wide stack setup, guarded so fuzz iterations do not re-run
    // PlatformMgr().InitChipStack()/Shutdown() (KVS and counter file I/O,
    // UDP/TCP/BLE transport setup, GLib thread creation/join) per input; that
    // severely limits fuzzing throughput.
    static void SetUpTestSuite()
    {
        static std::once_flag once;
        std::call_once(once, [] {
            VerifyOrDie(chip::Platform::MemoryInit() == CHIP_NO_ERROR);
            VerifyOrDie(spLoopbackTransportManager == nullptr);
            spLoopbackTransportManager = new chip::Testing::LoopbackTransportManager();
            VerifyOrDie(spLoopbackTransportManager != nullptr);
            VerifyOrDie(spLoopbackTransportManager->Init() == CHIP_NO_ERROR);
            // CASESession's async sigma handling posts completion work to the
            // PlatformMgr event loop; the stack must be initialized for that.
            VerifyOrDie(chip::DeviceLayer::PlatformMgr().InitChipStack() == CHIP_NO_ERROR);
            chip::DeviceLayer::SetSystemLayerForTesting(&GetSystemLayer());

            // Stack teardown is NOT registered here: the process-wide fixture's
            // atexit callback releases fixture credentials first and then calls
            // TearDownTestSuite, keeping a single shutdown owner (a second
            // registration would shut the platform down twice, destroying its
            // POSIX mutex and condition variable before reuse).
        });
    }

    static void TearDownTestSuite()
    {
        chip::DeviceLayer::SetSystemLayerForTesting(nullptr);
        chip::DeviceLayer::PlatformMgr().Shutdown();
        if (spLoopbackTransportManager != nullptr)
        {
            spLoopbackTransportManager->Shutdown();
            delete spLoopbackTransportManager;
            spLoopbackTransportManager = nullptr;
        }
    }

    void SetUp() { ASSERT_EQ(MessagingContext::Init(&GetTransportMgr(), &GetIOContext()), CHIP_NO_ERROR); }

    void TearDown() { MessagingContext::Shutdown(); }

    static chip::Testing::LoopbackTransportManager * spLoopbackTransportManager;
};
chip::Testing::LoopbackTransportManager * FuzzCASELoopbackMessagingContext::spLoopbackTransportManager = nullptr;

class TestCASESecurePairingDelegate : public SessionEstablishmentDelegate
{
public:
    void OnSessionEstablishmentError(CHIP_ERROR error) override { mNumPairingErrors++; }

    void OnSessionEstablished(const SessionHandle & session) override { mNumPairingComplete++; }

    uint32_t mNumPairingErrors   = 0;
    uint32_t mNumPairingComplete = 0;
};

class TestOperationalKeystore : public chip::Crypto::OperationalKeystore
{
public:
    void Init(FabricIndex fabricIndex, Platform::UniquePtr<P256Keypair> keypair)
    {
        mSingleFabricIndex = fabricIndex;
        mKeypair           = std::move(keypair);
    }
    void Shutdown()
    {
        mSingleFabricIndex = kUndefinedFabricIndex;
        mKeypair           = nullptr;
    }

    bool HasPendingOpKeypair() const override { return false; }
    bool HasOpKeypairForFabric(FabricIndex fabricIndex) const override { return mSingleFabricIndex != kUndefinedFabricIndex; }

    CHIP_ERROR NewOpKeypairForFabric(FabricIndex fabricIndex, MutableByteSpan & outCertificateSigningRequest) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }

    CHIP_ERROR ActivateOpKeypairForFabric(FabricIndex fabricIndex, const Crypto::P256PublicKey & nocPublicKey) override
    {
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR CommitOpKeypairForFabric(FabricIndex fabricIndex) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR RemoveOpKeypairForFabric(FabricIndex fabricIndex) override { return CHIP_ERROR_NOT_IMPLEMENTED; }

    void RevertPendingKeypair() override {}

    CHIP_ERROR SignWithOpKeypair(FabricIndex fabricIndex, const ByteSpan & message,
                                 Crypto::P256ECDSASignature & outSignature) const override
    {
        VerifyOrReturnError(mKeypair != nullptr, CHIP_ERROR_INCORRECT_STATE);
        VerifyOrReturnError(fabricIndex == mSingleFabricIndex, CHIP_ERROR_INVALID_FABRIC_INDEX);
        return mKeypair->ECDSA_sign_msg(message.data(), message.size(), outSignature);
    }

    Crypto::P256Keypair * AllocateEphemeralKeypairForCASE() override { return Platform::New<Crypto::P256Keypair>(); }

    void ReleaseEphemeralKeypair(Crypto::P256Keypair * keypair) override { Platform::Delete<Crypto::P256Keypair>(keypair); }

protected:
    Platform::UniquePtr<P256Keypair> mKeypair;
    FabricIndex mSingleFabricIndex = kUndefinedFabricIndex;
};

// Per-iteration session manager over the context's transport, as in the unit
// test fixture: one session manager handles the handshake transport while the
// context keeps its own for the rest of the stack.
class TemporarySessionManager
{
public:
    TemporarySessionManager(FuzzCASELoopbackMessagingContext & ctx) : mCtx(ctx)
    {
        EXPECT_EQ(CHIP_NO_ERROR,
                  mSessionManager.Init(&ctx.GetSystemLayer(), &ctx.GetTransportMgr(), &ctx.GetMessageCounterManager(), &mStorage,
                                       &ctx.GetFabricTable(), ctx.GetSessionKeystore()));
        mCtx.GetTransportMgr().SetSessionManager(&mCtx.GetSecureSessionManager());
    }

    ~TemporarySessionManager()
    {
        mSessionManager.Shutdown();
        mCtx.GetTransportMgr().SetSessionManager(&mCtx.GetSecureSessionManager());
    }

    operator SessionManager &() { return mSessionManager; }

private:
    FuzzCASELoopbackMessagingContext & mCtx;
    TestPersistentStorageDelegate mStorage;
    SessionManager mSessionManager;
};

// Loopback delegate that injects a send failure at a fuzz-selected outbound
// message index (0 fails the very first outbound message), and flips a single
// fuzzer-chosen byte of one delivered message, feeding attacker-style wire
// bytes into the live handshake's decrypt/parse reject paths. The mutation
// applies to the queued delivery copy in WillQueueMessage: WillSendMessage
// sees the sender's buffer, which for a reliable send aliases the MRP
// retransmission entry, so mutating it there would corrupt the retained packet
// and every later retransmission of it. The delegate also counts
// CASE_Sigma2Resume deliveries for the clean resumption probe.
class FlowCorruptionDelegate : public Testing::LoopbackTransportDelegate
{
public:
    FlowCorruptionDelegate(LoopbackTransport & loopback) : mLoopback(loopback) {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        // A fired failure leaves mMessageSendError set, which would fail every
        // later send; reset it at the top so exactly one selected message
        // fails.
        mLoopback.mMessageSendError = CHIP_NO_ERROR;

        // The comparison runs before the counter increments, so an index of 0
        // fails the first send instead of never firing.
        if (mFailArmed && mSentCount == mFailAtMessage)
        {
            mLoopback.mMessageSendError = CHIP_ERROR_BAD_REQUEST;
            mFailArmed                  = false;
        }

        mSentCount++;
    }

    void WillQueueMessage(const Transport::PeerAddress & peer, System::PacketBufferHandle & message) override
    {
        // The wire-byte mutation fires once, on the fuzz-selected delivered
        // message. Send failures and drops never reach the queue, so they
        // consume no mutation index and the mutation always lands on a
        // message the peer actually parses (offsets past its length leave it
        // unfired).
        if (mMutateArmed && mQueuedCount == mMutateMessage && message->DataLength() > mMutateOffset)
        {
            message->Start()[mMutateOffset] ^= mMutateMask;
            mMutateArmed = false;
        }

        // CASE_Sigma2Resume travels on the unauthenticated session, so its
        // payload header is plaintext on the wire; inspect it on a clone so
        // the queued packet keeps its headers for the receiver's parse.
        System::PacketBufferHandle copy = message.CloneData();
        PacketHeader packetHeader;
        PayloadHeader payloadHeader;
        if (packetHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR && payloadHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR &&
            payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2Resume))
        {
            mSigma2ResumeCount++;
        }

        mQueuedCount++;
    }

    LoopbackTransport & mLoopback;
    uint32_t mSentCount         = 0;
    uint32_t mQueuedCount       = 0;
    uint32_t mSigma2ResumeCount = 0;
    uint32_t mFailAtMessage     = UINT32_MAX; // disabled unless fuzzed
    bool mFailArmed             = true;
    uint32_t mMutateMessage     = UINT32_MAX; // disabled unless fuzzed
    uint16_t mMutateOffset      = 0;
    uint8_t mMutateMask         = 0;
    bool mMutateArmed           = true;
};

// Encode a keyset of `numIpks` epoch keys for `fabricInfo` into `groupDataProvider`.
CHIP_ERROR InitTestIpk(GroupDataProvider & groupDataProvider, const FabricInfo & fabricInfo, size_t numIpks)
{
    VerifyOrReturnError((numIpks > 0) && (numIpks <= 3), CHIP_ERROR_INVALID_ARGUMENT);
    using KeySet         = chip::Credentials::GroupDataProvider::KeySet;
    using SecurityPolicy = chip::Credentials::GroupDataProvider::SecurityPolicy;

    KeySet ipkKeySet(GroupDataProvider::kIdentityProtectionKeySetId, SecurityPolicy::kTrustFirst, static_cast<uint8_t>(numIpks));

    for (size_t ipkIndex = 0; ipkIndex < numIpks; ++ipkIndex)
    {
        ipkKeySet.epoch_keys[ipkIndex].start_time = static_cast<uint64_t>(ipkIndex * 1000);
        memset(&ipkKeySet.epoch_keys[ipkIndex].key, static_cast<int>(ipkIndex), sizeof(ipkKeySet.epoch_keys[ipkIndex].key));
    }

    uint8_t compressedId[sizeof(uint64_t)];
    MutableByteSpan compressedIdSpan(compressedId);
    ReturnErrorOnFailure(fabricInfo.GetCompressedFabricIdBytes(compressedIdSpan));
    return groupDataProvider.SetKeySet(fabricInfo.GetFabricIndex(), compressedIdSpan, ipkKeySet);
}

// Process-wide fixture: the transport/stack (in FuzzCASELoopbackMessagingContext's
// once-guarded setup) plus the fabric/credential machinery are expensive to build
// and are shared across fuzz inputs; only sessions, delegates and per-attempt
// state are created per iteration.
struct CASEFlowFixture
{
    // Commissioner (initiator) side.
    TestPersistentStorageDelegate mCommissionerStorage;
    GroupDataProviderImpl mCommissionerGroups{ kMaxGroupsPerFuzz, kMaxGroupKeysPerFuzz };
    Crypto::DefaultSessionKeystore mCommissionerKeystore;
    Credentials::PersistentStorageOpCertStore mCommissionerOpCertStore;
    FabricTable mCommissionerFabrics;
    FabricIndex mCommissionerFabricIndex = kUndefinedFabricIndex;

    // Device (responder) side.
    TestPersistentStorageDelegate mDeviceStorage;
    GroupDataProviderImpl mDeviceGroups{ kMaxGroupsPerFuzz, kMaxGroupKeysPerFuzz };
    Crypto::DefaultSessionKeystore mDeviceKeystore;
    TestOperationalKeystore mDeviceOperationalKeystore;
    Credentials::PersistentStorageOpCertStore mDeviceOpCertStore;
    FabricTable mDeviceFabrics;
    FabricIndex mDeviceFabricIndex = kUndefinedFabricIndex;

    // Per-endpoint resumption stores, wired into both handshake attempts: the
    // first attempt saves state when it succeeds, which is what lets the
    // second attempt take the Sigma1-resume path instead of repeating the full
    // handshake. Each endpoint gets its own store and backing delegate:
    // entries are indexed by resumption id alone, so a single store would let
    // the initiator's saves overwrite the responder's mapping.
    TestPersistentStorageDelegate mInitiatorResumptionStorageDelegate;
    SimpleSessionResumptionStorage mInitiatorResumptionStorage;
    TestPersistentStorageDelegate mResponderResumptionStorageDelegate;
    SimpleSessionResumptionStorage mResponderResumptionStorage;

    void Init()
    {
        // Commissioner (mirrors TestCASESession::InitCredentialSets).
        mCommissionerGroups.SetStorageDelegate(&mCommissionerStorage);
        mCommissionerGroups.SetSessionKeystore(&mCommissionerKeystore);
        EXPECT_EQ(mCommissionerGroups.Init(), CHIP_NO_ERROR);

        EXPECT_EQ(mCommissionerOpCertStore.Init(&mCommissionerStorage), CHIP_NO_ERROR);
        FabricTable::InitParams commissionerParams;
        commissionerParams.storage     = &mCommissionerStorage;
        commissionerParams.opCertStore = &mCommissionerOpCertStore;
        EXPECT_EQ(mCommissionerFabrics.Init(commissionerParams), CHIP_NO_ERROR);
        {
            P256SerializedKeypair opKeysSerialized;
            memcpy(opKeysSerialized.Bytes(), sTestCert_Node01_02_PublicKey.data(), sTestCert_Node01_02_PublicKey.size());
            memcpy(opKeysSerialized.Bytes() + sTestCert_Node01_02_PublicKey.size(), sTestCert_Node01_02_PrivateKey.data(),
                   sTestCert_Node01_02_PrivateKey.size());
            EXPECT_EQ(opKeysSerialized.SetLength(sTestCert_Node01_02_PublicKey.size() + sTestCert_Node01_02_PrivateKey.size()),
                      CHIP_NO_ERROR);

            ByteSpan rcacSpan(sTestCert_Root01_Chip);
            ByteSpan nocSpan(sTestCert_Node01_02_Chip);
            ByteSpan opKeySpan(opKeysSerialized.ConstBytes(), opKeysSerialized.Length());
            // Fabric commits are one-time fixture invariants: AddNewFabricForTest
            // reverts its pending state on failure, and continuing past a failed
            // add would dereference a missing fabric below (and in every fuzz
            // iteration) before CASE is ever exercised.
            VerifyOrDie(mCommissionerFabrics.AddNewFabricForTest(rcacSpan, {}, nocSpan, opKeySpan, &mCommissionerFabricIndex) ==
                        CHIP_NO_ERROR);
        }

        // The initiator needs its own IPK keyset to compute the Sigma1 destination ID.
        {
            const FabricInfo * commissionerFabric = mCommissionerFabrics.FindFabricWithIndex(mCommissionerFabricIndex);
            VerifyOrDie(commissionerFabric != nullptr);
            VerifyOrDie(InitTestIpk(mCommissionerGroups, *commissionerFabric, /* numIpks= */ 1) == CHIP_NO_ERROR);
        }

        // Device (responder).
        mDeviceGroups.SetStorageDelegate(&mDeviceStorage);
        mDeviceGroups.SetSessionKeystore(&mDeviceKeystore);
        EXPECT_EQ(mDeviceGroups.Init(), CHIP_NO_ERROR);
        {
            P256SerializedKeypair opKeysSerialized;
            auto deviceOpKey = Platform::MakeUnique<Crypto::P256Keypair>();
            memcpy(opKeysSerialized.Bytes(), sTestCert_Node01_01_PublicKey.data(), sTestCert_Node01_01_PublicKey.size());
            memcpy(opKeysSerialized.Bytes() + sTestCert_Node01_01_PublicKey.size(), sTestCert_Node01_01_PrivateKey.data(),
                   sTestCert_Node01_01_PrivateKey.size());
            EXPECT_EQ(opKeysSerialized.SetLength(sTestCert_Node01_01_PublicKey.size() + sTestCert_Node01_01_PrivateKey.size()),
                      CHIP_NO_ERROR);
            EXPECT_EQ(deviceOpKey->Deserialize(opKeysSerialized), CHIP_NO_ERROR);
            mDeviceOperationalKeystore.Init(1, std::move(deviceOpKey));

            EXPECT_EQ(mDeviceOpCertStore.Init(&mDeviceStorage), CHIP_NO_ERROR);
            FabricTable::InitParams initParams;
            initParams.storage             = &mDeviceStorage;
            initParams.operationalKeystore = &mDeviceOperationalKeystore;
            initParams.opCertStore         = &mDeviceOpCertStore;
            EXPECT_EQ(mDeviceFabrics.Init(initParams), CHIP_NO_ERROR);

            ByteSpan rcacSpan(sTestCert_Root01_Chip);
            ByteSpan icacSpan(sTestCert_ICA01_Chip);
            ByteSpan nocSpan(sTestCert_Node01_01_Chip);
            VerifyOrDie(mDeviceFabrics.AddNewFabricForTest(rcacSpan, icacSpan, nocSpan, ByteSpan{}, &mDeviceFabricIndex) ==
                        CHIP_NO_ERROR);
        }

        EXPECT_EQ(mInitiatorResumptionStorage.Init(&mInitiatorResumptionStorageDelegate), CHIP_NO_ERROR);
        EXPECT_EQ(mResponderResumptionStorage.Init(&mResponderResumptionStorageDelegate), CHIP_NO_ERROR);
    }

    void Finish()
    {
        mDeviceOperationalKeystore.Shutdown();
        mCommissionerFabrics.DeleteAllFabrics();
        mDeviceFabrics.DeleteAllFabrics();
        mCommissionerFabrics.Shutdown();
        mDeviceFabrics.Shutdown();
        mCommissionerOpCertStore.Finish();
        mDeviceOpCertStore.Finish();
        mCommissionerGroups.Finish();
        mDeviceGroups.Finish();
        mCommissionerStorage.ClearStorage();
        mDeviceStorage.ClearStorage();
        mInitiatorResumptionStorageDelegate.ClearStorage();
        mResponderResumptionStorageDelegate.ClearStorage();
    }

    // Fuzz inputs are independent: resumption state saved by one input would
    // otherwise change what a later input's first attempt does (resumption is
    // requested by the fuzzed resumeAfter selector, not by leftover state).
    // Called at the start of each input; the stores are kept across this
    // input's attempts so the resume path stays reachable.
    void ClearResumptionState()
    {
        mInitiatorResumptionStorageDelegate.ClearStorage();
        mResponderResumptionStorageDelegate.ClearStorage();
    }
};

CASEFlowFixture * gCaseFlowFixture = nullptr;

CASEFlowFixture & GetCASEFlowFixture()
{
    static CASEFlowFixture * fixture = [] {
        FuzzCASELoopbackMessagingContext::SetUpTestSuite();

        auto * fx = new CASEFlowFixture();
        fx->Init();
        gCaseFlowFixture = fx;

        // The fixture is intentionally leaked; the shutdowns that matter run at
        // exit, before the file-static Inet EndPointManagers (whose destructors
        // VerifyOrDie unless shut down first). The callback is captureless, so
        // it reads the global assigned above, and it is the only registered
        // teardown: fixture credentials are released first, then the stack
        // (SetUpTestSuite registers nothing, so the platform is never shut
        // down twice).
        std::atexit([] {
            if (gCaseFlowFixture != nullptr)
            {
                gCaseFlowFixture->Finish();
            }
            FuzzCASELoopbackMessagingContext::TearDownTestSuite();
        });
        return fx;
    }();
    return *fixture;
}

class TestCASEFlow : public FuzzCASELoopbackMessagingContext
{
public:
    TestCASEFlow()
    {
        ConfigInitializeNodes(false);
        // Idempotent: the stack and the credential/fabric fixture are stood up
        // once per process (see GetCASEFlowFixture) and torn down via atexit.
        FuzzCASELoopbackMessagingContext::SetUpTestSuite();
        FuzzCASELoopbackMessagingContext::SetUp();
        GetCASEFlowFixture();
    }

    ~TestCASEFlow()
    {
        GetLoopback().mMessageSendError = CHIP_NO_ERROR;
        ServiceEvents();
        // The process-wide credential/fabric fixture (and the stack) live until
        // the atexit teardown; only per-iteration session state is released here.
        FuzzCASELoopbackMessagingContext::TearDown();
    }

    // Mirror TestCASESession::ServiceEvents, but with a non-blocking pump:
    // handling IO messages schedules PlatformMgr work, and that work may queue
    // more messages, so a few rounds of the zero-wait pump plus a bounded
    // PlatformMgr event-loop run are needed for all async sigma-handling work
    // (and its heap state) to complete.
    void ServiceEvents()
    {
        for (int i = 0; i < 3; ++i)
        {
            DrainLoopbackNonBlocking();

            EXPECT_SUCCESS(chip::DeviceLayer::PlatformMgr().ScheduleWork(
                [](intptr_t) -> void { EXPECT_SUCCESS(chip::DeviceLayer::PlatformMgr().StopEventLoopTask()); },
                (intptr_t) nullptr));
            chip::DeviceLayer::PlatformMgr().RunEventLoop();
        }
    }

    // Full handshake attempt between the fuzz-configured initiator and responder.
    void RunEstablishmentAttempt(SessionManager & sessionManager, uint32_t deviceNumIpks, uint32_t failAtMessage,
                                 uint32_t mutateMessage, uint16_t mutateOffset, uint8_t mutateMask,
                                 SessionResumptionStorage * initiatorResumptionStorage,
                                 SessionResumptionStorage * deviceResumptionStorage, bool expectResume)
    {
        CASEFlowFixture & fx = GetCASEFlowFixture();

        TestCASESecurePairingDelegate delegateCommissioner;
        TestCASESecurePairingDelegate delegateAccessory;
        CASESession pairingCommissioner;
        CASESession pairingAccessory;
        pairingCommissioner.SetGroupDataProvider(&fx.mCommissionerGroups);
        pairingAccessory.SetGroupDataProvider(&fx.mDeviceGroups);

        auto & loopback            = GetLoopback();
        loopback.mSentMessageCount = 0;

        FlowCorruptionDelegate corrupter(loopback);
        corrupter.mFailAtMessage = failAtMessage;
        corrupter.mMutateMessage = mutateMessage;
        corrupter.mMutateOffset  = mutateOffset;
        corrupter.mMutateMask    = mutateMask;
        loopback.SetLoopbackTransportDelegate(&corrupter);

        EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                                &pairingAccessory),
                  CHIP_NO_ERROR);

        const FabricInfo * deviceFabric = fx.mDeviceFabrics.FindFabricWithIndex(fx.mDeviceFabricIndex);
        EXPECT_NE(deviceFabric, nullptr);
        EXPECT_EQ(InitTestIpk(fx.mDeviceGroups, *deviceFabric, deviceNumIpks), CHIP_NO_ERROR);

        EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &fx.mDeviceFabrics, deviceResumptionStorage,
                                                                  nullptr, &delegateAccessory, ScopedNodeId(),
                                                                  Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_NO_ERROR);

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
        // A fuzzed send failure (e.g. of the initial Sigma1, sent synchronously
        // from inside EstablishSession) makes EstablishSession return an error;
        // that is an accepted, handled outcome, not a harness defect. The
        // delegate counters record what actually happened.
        CHIP_ERROR establishErr = pairingCommissioner.EstablishSession(
            sessionManager, &fx.mCommissionerFabrics, ScopedNodeId{ kFlowNode01_01, fx.mCommissionerFabricIndex },
            contextCommissioner, initiatorResumptionStorage, nullptr, &delegateCommissioner,
            Optional<ReliableMessageProtocolConfig>::Missing());
        DrainLoopbackNonBlocking();

        // The corruption delegate stays installed across ServiceEvents(): Sigma3
        // handling completes asynchronously on the PlatformMgr event loop, and
        // the final StatusReport sent from there must still be able to hit the
        // selected failure/mutation index. Only after that drain is injection
        // disabled and the armed error reset, so cleanup sends run normally.
        ServiceEvents();

        // Success oracle for the clean branch: with neither the send-failure
        // nor the wire-byte mutation armed, the handshake must actually
        // complete on both sides, so an early-return regression in
        // EstablishSession cannot silently erase the clean-handshake coverage.
        // Fuzzed attempts keep injected failures as accepted outcomes and are
        // deliberately not checked here.
        if (failAtMessage == UINT32_MAX && mutateMessage == UINT32_MAX)
        {
            EXPECT_EQ(establishErr, CHIP_NO_ERROR);
            EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
            EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
            EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
            EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
            if (expectResume)
            {
                // Resumption probe: the priming handshake must actually have
                // saved resumption state (a responder whose Save fails only
                // logs and still completes the handshake). Exactly one
                // Sigma2Resume proves the attempt re-established from that
                // state; without it a regression would silently fall back to
                // a full handshake and the resumed-path coverage of the
                // fuzzed attempt below would disappear without a failure.
                EXPECT_EQ(corrupter.mSigma2ResumeCount, 1u);
            }
        }

        loopback.SetLoopbackTransportDelegate(nullptr);
        loopback.mMessageSendError = CHIP_NO_ERROR;
        CHIP_ERROR unregisterErr =
            GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1);
        (void) unregisterErr;
    }

    // Attempts run with per-endpoint resumption stores wired in. When a
    // resumption re-attempt follows (resumeAfter != 0), two clean unfuzzed
    // attempts precede the fuzzed one: the priming handshake saves resumption
    // state, and the probe handshake re-establishes from it, asserting one
    // CASE_Sigma2Resume and completion on both sides so a responder regression
    // that stops saving state cannot silently turn the resumed-handshake
    // coverage into a full-handshake fallback. The fuzzed attempt then targets
    // the resumed handshake and stays free to reject or fall back. When no
    // resumption re-attempt follows (resumeAfter == 0), the fuzzed
    // send-failure and mutation apply to the single full-handshake attempt
    // instead.
    void RunHandshakeFlow(uint32_t deviceNumIpks, uint32_t failAtMessage, uint32_t resumeAfter, uint32_t mutateMessage,
                          uint16_t mutateOffset, uint8_t mutateMask)
    {
        CASEFlowFixture & fx = GetCASEFlowFixture();

        // Fuzz inputs are independent: drop any resumption state a previous
        // input saved, then keep the stores across this input's attempts.
        fx.ClearResumptionState();

        TemporarySessionManager sessionManager(*this);

        const bool fuzzSecondAttempt = (resumeAfter != 0);
        RunEstablishmentAttempt(sessionManager, deviceNumIpks, fuzzSecondAttempt ? UINT32_MAX : failAtMessage,
                                fuzzSecondAttempt ? UINT32_MAX : mutateMessage, fuzzSecondAttempt ? 0 : mutateOffset,
                                fuzzSecondAttempt ? uint8_t{ 0 } : mutateMask, &fx.mInitiatorResumptionStorage,
                                &fx.mResponderResumptionStorage, /* expectResume = */ false);

        if (fuzzSecondAttempt)
        {
            // Clean resumption probe: an unfuzzed re-establishment from the
            // state the priming handshake saved, checked by the oracle above.
            RunEstablishmentAttempt(sessionManager, deviceNumIpks, UINT32_MAX, UINT32_MAX, 0, 0, &fx.mInitiatorResumptionStorage,
                                    &fx.mResponderResumptionStorage,
                                    /* expectResume = */ true);

            // Fuzzed resumption attempt: the fuzzed send failure and
            // wire-byte mutation apply here, so the resumed handshake's
            // reject/fallback paths are what get exercised. Deliberately not
            // asserted: injected failures and fallbacks are accepted
            // outcomes.
            RunEstablishmentAttempt(sessionManager, deviceNumIpks, failAtMessage, mutateMessage, mutateOffset, mutateMask,
                                    &fx.mInitiatorResumptionStorage, &fx.mResponderResumptionStorage,
                                    /* expectResume = */ false);
        }
    }
};

// Fuzz the establishment flow: responder IPK count, loopback send-failure
// injection point, a fuzzer-controlled wire-byte mutation of one outbound
// message, and whether a resumption re-attempt follows (with a clean priming
// handshake first, so the mutation targets the resumed handshake).
void EstablishSession_FuzzedFlow(uint32_t deviceNumIpks, uint32_t failAtMessage, uint32_t resumeAfter, uint32_t mutateMessage,
                                 uint16_t mutateOffset, uint8_t mutateMask)
{
    TestCASEFlow ctx;
    ctx.RunHandshakeFlow(deviceNumIpks, failAtMessage, resumeAfter, mutateMessage, mutateOffset, mutateMask);
}
FUZZ_TEST(CASEFlow, EstablishSession_FuzzedFlow)
    .WithDomains(
        // Number of operational IPKs provisioned on the responder (1..3, spec allows rotating keysets).
        fuzztest::InRange<uint32_t>(1, 3),
        // Outbound message index at which the loopback transport fails the send; 0 fails the very first
        // outbound message, and values beyond the message count simply never fire (the handshake never
        // exceeds ~8 messages).
        fuzztest::InRange<uint32_t>(0, 12),
        // Whether a resumption re-attempt follows the first one (after a clean
        // priming handshake and a clean resumption probe).
        fuzztest::InRange<uint32_t>(0, 1),
        // Outbound message index carrying the wire-byte mutation (the handshake never exceeds ~8 messages;
        // this is what makes Sigma3 and the final StatusReport reachable as mutation targets).
        fuzztest::InRange<uint32_t>(0, 8),
        // Byte offset of the mutation within the selected message (offsets past its length leave it unfired).
        fuzztest::InRange<uint16_t>(0, 300),
        // XOR mask applied at the mutation offset (0 leaves the bytes unchanged).
        fuzztest::InRange<uint8_t>(0, 255));

} // namespace Testing
} // namespace chip
