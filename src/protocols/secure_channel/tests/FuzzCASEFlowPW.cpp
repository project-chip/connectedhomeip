#include <cstddef>
#include <cstdint>
#include <limits.h>
#include <string.h>
#include <vector>

#include <fuzztest/fuzztest_core.h>
#include <gtest/gtest.h>

#include <app/icd/server/ICDServerConfig.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <credentials/tests/CHIPCert_test_vectors.h>
#include <crypto/DefaultSessionKeystore.h>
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

    static void SetUpTestSuite()
    {
        ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR);
        ASSERT_EQ(spLoopbackTransportManager, nullptr);
        spLoopbackTransportManager = new chip::Testing::LoopbackTransportManager();
        ASSERT_NE(spLoopbackTransportManager, nullptr);
        ASSERT_EQ(spLoopbackTransportManager->Init(), CHIP_NO_ERROR);
        // CASESession's async sigma handling posts completion work to the
        // PlatformMgr event loop; the stack must be initialized for that.
        ASSERT_EQ(chip::DeviceLayer::PlatformMgr().InitChipStack(), CHIP_NO_ERROR);
        chip::DeviceLayer::SetSystemLayerForTesting(&GetSystemLayer());
    }

    static void TearDownTestSuite()
    {
        chip::DeviceLayer::SetSystemLayerForTesting(nullptr);
        chip::DeviceLayer::PlatformMgr().Shutdown();
        spLoopbackTransportManager->Shutdown();
        if (spLoopbackTransportManager != nullptr)
        {
            delete spLoopbackTransportManager;
            spLoopbackTransportManager = nullptr;
        }
        chip::Platform::MemoryShutdown();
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
// message index, driving the flow's error and teardown paths.
class FlowCorruptionDelegate : public Testing::LoopbackTransportDelegate
{
public:
    FlowCorruptionDelegate(LoopbackTransport & loopback) : mLoopback(loopback) {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        VerifyOrReturn(mFailArmed);
        mSentCount++;
        if (mSentCount == mFailAtMessage)
        {
            mLoopback.mMessageSendError = CHIP_ERROR_BAD_REQUEST;
            mFailArmed                  = false;
        }
    }

    LoopbackTransport & mLoopback;
    uint32_t mSentCount     = 0;
    uint32_t mFailAtMessage = UINT32_MAX; // disabled unless fuzzed
    bool mFailArmed         = true;
};

class TestCASEFlow : public FuzzCASELoopbackMessagingContext
{
public:
    TestCASEFlow()
    {
        ConfigInitializeNodes(false);
        FuzzCASELoopbackMessagingContext::SetUpTestSuite();
        FuzzCASELoopbackMessagingContext::SetUp();

        // Per-iteration credential setup (mirrors TestCASESession::InitCredentialSets).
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
            EXPECT_EQ(mCommissionerFabrics.AddNewFabricForTest(rcacSpan, {}, nocSpan, opKeySpan, &mCommissionerFabricIndex),
                      CHIP_NO_ERROR);
        }

        // The initiator needs its own IPK keyset to compute the Sigma1 destination ID.
        {
            const FabricInfo * commissionerFabric = mCommissionerFabrics.FindFabricWithIndex(mCommissionerFabricIndex);
            EXPECT_NE(commissionerFabric, nullptr);
            EXPECT_EQ(InitTestIpk(mCommissionerGroups, *commissionerFabric, /* numIpks= */ 1), CHIP_NO_ERROR);
        }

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
            EXPECT_EQ(mDeviceFabrics.AddNewFabricForTest(rcacSpan, icacSpan, nocSpan, ByteSpan{}, &mDeviceFabricIndex),
                      CHIP_NO_ERROR);
        }

        EXPECT_EQ(mResumptionStorage.Init(&mResumptionStorageDelegate), CHIP_NO_ERROR);
    }

    ~TestCASEFlow()
    {
        GetLoopback().mMessageSendError = CHIP_NO_ERROR;
        ServiceEvents();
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
        mResumptionStorageDelegate.ClearStorage();
        FuzzCASELoopbackMessagingContext::TearDown();
        FuzzCASELoopbackMessagingContext::TearDownTestSuite();
    }

    CHIP_ERROR InitTestIpk(GroupDataProvider & groupDataProvider, const FabricInfo & fabricInfo, size_t numIpks)
    {
        VerifyOrReturnError((numIpks > 0) && (numIpks <= 3), CHIP_ERROR_INVALID_ARGUMENT);
        using KeySet         = chip::Credentials::GroupDataProvider::KeySet;
        using SecurityPolicy = chip::Credentials::GroupDataProvider::SecurityPolicy;

        KeySet ipkKeySet(GroupDataProvider::kIdentityProtectionKeySetId, SecurityPolicy::kTrustFirst,
                         static_cast<uint8_t>(numIpks));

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

    // Mirror TestCASESession::ServiceEvents: handling IO messages schedules
    // PlatformMgr work, and that work may queue more messages, so a few rounds
    // of DrainAndServiceIO plus a bounded PlatformMgr event-loop run are needed
    // for all async sigma-handling work (and its heap state) to complete.
    void ServiceEvents()
    {
        for (int i = 0; i < 3; ++i)
        {
            DrainAndServiceIO();

            EXPECT_SUCCESS(chip::DeviceLayer::PlatformMgr().ScheduleWork(
                [](intptr_t) -> void { TEMPORARY_RETURN_IGNORED chip::DeviceLayer::PlatformMgr().StopEventLoopTask(); },
                (intptr_t) nullptr));
            chip::DeviceLayer::PlatformMgr().RunEventLoop();
        }
    }

    // Full handshake attempt between the fuzz-configured initiator and responder.
    void RunEstablishmentAttempt(SessionManager & sessionManager, uint32_t deviceNumIpks, uint32_t failAtMessage,
                                 SessionResumptionStorage * resumptionStorage,
                                 Optional<ReliableMessageProtocolConfig> initiatorMrpConfig)
    {
        TestCASESecurePairingDelegate delegateCommissioner;
        TestCASESecurePairingDelegate delegateAccessory;
        CASESession pairingCommissioner;
        CASESession pairingAccessory;
        pairingCommissioner.SetGroupDataProvider(&mCommissionerGroups);
        pairingAccessory.SetGroupDataProvider(&mDeviceGroups);

        auto & loopback            = GetLoopback();
        loopback.mSentMessageCount = 0;

        FlowCorruptionDelegate corrupter(loopback);
        corrupter.mFailAtMessage = failAtMessage;
        loopback.SetLoopbackTransportDelegate(&corrupter);

        EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                                &pairingAccessory),
                  CHIP_NO_ERROR);

        const FabricInfo * deviceFabric = mDeviceFabrics.FindFabricWithIndex(mDeviceFabricIndex);
        EXPECT_NE(deviceFabric, nullptr);
        EXPECT_EQ(InitTestIpk(mDeviceGroups, *deviceFabric, deviceNumIpks), CHIP_NO_ERROR);

        EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &mDeviceFabrics, resumptionStorage, nullptr,
                                                                  &delegateAccessory, ScopedNodeId(),
                                                                  Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_NO_ERROR);

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
        // A fuzzed send failure (e.g. of the initial Sigma1, sent synchronously
        // from inside EstablishSession) makes EstablishSession return an error;
        // that is an accepted, handled outcome, not a harness defect. The
        // delegate counters record what actually happened.
        CHIP_ERROR establishErr = pairingCommissioner.EstablishSession(
            sessionManager, &mCommissionerFabrics, ScopedNodeId{ kFlowNode01_01, mCommissionerFabricIndex },
            contextCommissioner, resumptionStorage, nullptr, &delegateCommissioner, initiatorMrpConfig);
        (void) establishErr;
        DrainAndServiceIO();

        loopback.SetLoopbackTransportDelegate(nullptr);
        // A fuzzed send failure leaves mMessageSendError armed; reset it so
        // nothing keeps failing while pending work completes.
        loopback.mMessageSendError = CHIP_NO_ERROR;
        ServiceEvents();
        CHIP_ERROR unregisterErr = GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1);
        (void) unregisterErr;
    }

    // Second attempt with a resumption store wired on both sides: when the
    // first attempt succeeded it saved resumption state, so the initiator
    // attempts the Sigma1-resume path; otherwise the full handshake reruns.
    void RunHandshakeFlow(uint32_t deviceNumIpks, uint32_t failAtMessage, uint32_t resumeAfter)
    {
        TemporarySessionManager sessionManager(*this);

        RunEstablishmentAttempt(sessionManager, deviceNumIpks, failAtMessage,
                                /* resumptionStorage = */ nullptr, Optional<ReliableMessageProtocolConfig>::Missing());

        if (resumeAfter != 0)
        {
            RunEstablishmentAttempt(sessionManager, deviceNumIpks, /* failAtMessage = */ UINT32_MAX,
                                    &mResumptionStorage, Optional<ReliableMessageProtocolConfig>::Missing());
        }
    }

    // Fuzz the establishment flow with an attacker-supplied initiator MRP local
    // config, including values far outside spec ranges (the responder must
    // handle them without memory-safety issues; the unit tests only probe a few values).
    void RunHandshakeFuzzedMRP(uint32_t idleRetransMs, uint32_t activeRetransMs, uint32_t activeThresholdMs)
    {
        TemporarySessionManager sessionManager(*this);
        ReliableMessageProtocolConfig initiatorMrpConfig{System::Clock::Milliseconds32(idleRetransMs),
                                                         System::Clock::Milliseconds32(activeRetransMs),
                                                         System::Clock::Milliseconds16(activeThresholdMs)};
        RunEstablishmentAttempt(sessionManager, /* deviceNumIpks = */ 1, /* failAtMessage = */ UINT32_MAX,
                                /* resumptionStorage = */ nullptr, MakeOptional(initiatorMrpConfig));
    }

private:
    FabricTable mCommissionerFabrics;
    FabricIndex mCommissionerFabricIndex = kUndefinedFabricIndex;
    GroupDataProviderImpl mCommissionerGroups;
    TestPersistentStorageDelegate mCommissionerStorage;
    Crypto::DefaultSessionKeystore mCommissionerKeystore;
    Credentials::PersistentStorageOpCertStore mCommissionerOpCertStore;

    FabricTable mDeviceFabrics;
    FabricIndex mDeviceFabricIndex = kUndefinedFabricIndex;
    GroupDataProviderImpl mDeviceGroups;
    TestPersistentStorageDelegate mDeviceStorage;
    TestOperationalKeystore mDeviceOperationalKeystore;
    Crypto::DefaultSessionKeystore mDeviceKeystore;
    Credentials::PersistentStorageOpCertStore mDeviceOpCertStore;

    TestPersistentStorageDelegate mResumptionStorageDelegate;
    SimpleSessionResumptionStorage mResumptionStorage;
};

// Fuzz the establishment flow: responder IPK count, mid-flow halt state, loopback
// send-failure injection point, and whether a resumption re-attempt follows.
void EstablishSession_FuzzedFlow(const uint32_t & deviceNumIpks, const uint32_t & failAtMessage,
                                 const uint32_t & resumeAfter)
{
    TestCASEFlow ctx;
    ctx.RunHandshakeFlow(deviceNumIpks, failAtMessage, resumeAfter);
}
FUZZ_TEST(CASEFlow, EstablishSession_FuzzedFlow)
    .WithDomains(
        // Number of operational IPKs provisioned on the responder (1..3, spec allows rotating keysets).
        fuzztest::InRange<uint32_t>(1, 3),
        // Outbound message index at which the loopback transport fails the send (values beyond the message
        // count simply never fire; the handshake never exceeds ~8 messages).
        fuzztest::InRange<uint32_t>(0, 12),
        // Whether a resumption-capable second establishment attempt follows the first one.
        fuzztest::InRange<uint32_t>(0, 1));

void EstablishSession_FuzzedMRP(const uint32_t & idleRetransMs, const uint32_t & activeRetransMs,
                                const uint32_t & activeThresholdMs)
{
    TestCASEFlow ctx;
    ctx.RunHandshakeFuzzedMRP(idleRetransMs, activeRetransMs, activeThresholdMs);
}
FUZZ_TEST(CASEFlow, EstablishSession_FuzzedMRP)
    .WithDomains(Arbitrary<uint32_t>(), Arbitrary<uint32_t>(), Arbitrary<uint32_t>());

} // namespace Testing
} // namespace chip
