
/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

/**
 *    @file
 *      This file implements unit tests for the CASESession implementation.
 */

#include <stdarg.h>

#include <pw_unit_test/framework.h>

#include "credentials/tests/CHIPCert_test_vectors.h"
#include <credentials/CHIPCert.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <crypto/DefaultSessionKeystore.h>
#include <errno.h>
#include <iterator>
#include <lib/core/CHIPCore.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/core/CHIPVendorIdentifiers.hpp>
#include <lib/core/DataModelTypes.h>
#include <lib/core/ScopedNodeId.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPFaultInjection.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/ScopedMemoryBuffer.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/interaction_model/Constants.h>
#include <protocols/secure_channel/CASEServer.h>
#include <protocols/secure_channel/CASESession.h>
#include <protocols/secure_channel/StatusReport.h>
#include <system/RAIIMockClock.h>
#include <vector>
#if INET_CONFIG_ENABLE_TCP_ENDPOINT
#include <transport/raw/TCP.h>
#include <transport/raw/tests/TCPBaseTestAccess.h>
#endif // INET_CONFIG_ENABLE_TCP_ENDPOINT

using namespace chip;
using namespace Credentials;
using namespace TestCerts;

using namespace chip::Inet;
using namespace chip::Transport;
using namespace chip::Messaging;
using namespace chip::Protocols;
using namespace chip::Crypto;

namespace chip {
class TestCASESecurePairingDelegate;

constexpr CHIP_ERROR kFatalSendErrorNotRemappedToSuccessByMapSendError = CHIP_ERROR_BAD_REQUEST;

class FailTheFirstStatusReportSend : public Testing::LoopbackTransportDelegate
{
public:
    FailTheFirstStatusReportSend(Testing::LoopbackTransport & loopback) : mLoopback(loopback) {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        VerifyOrReturn(!mArmed);

        System::PacketBufferHandle copy = message.CloneData();
        VerifyOrReturn(!copy.IsNull());

        PacketHeader packetHeader;
        VerifyOrReturn(packetHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);

        PayloadHeader payloadHeader;
        VerifyOrReturn(payloadHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);
        VerifyOrReturn(payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport));

        mArmed                                   = true;
        mLoopback.mNumMessagesToAllowBeforeError = 0;
        mLoopback.mMessageSendError              = kFatalSendErrorNotRemappedToSuccessByMapSendError;
    }

    bool IsArmed() const { return mArmed; }

private:
    Testing::LoopbackTransport & mLoopback;
    bool mArmed = false;
};

// Exposing CASESession's Protected members in order to be able to call the protected methods, and instantiate protected structures.
// Also to be able to instantiate New CASESessions repeatedly inside a single TestCase (which is not possible if we inherit
// CASESession in the Test Fixture)
class CASESessionAccess : public CASESession
{
public:
    using CASESession::EncodeSigma1Inputs;
    using CASESession::EncodeSigma2Inputs;
    using CASESession::EncodeSigma2ResumeInputs;
    using CASESession::HandleSigma3Data;
    using CASESession::ParsedSigma1;
    using CASESession::ParsedSigma2;
    using CASESession::ParsedSigma2Resume;
    using CASESession::ParsedSigma2TBEData;

    using CASESession::EncodeSigma1;
    using CASESession::EncodeSigma2;
    using CASESession::EncodeSigma2Resume;
    using CASESession::ParseSigma1;
    using CASESession::ParseSigma2;
    using CASESession::ParseSigma2Resume;
    using CASESession::ParseSigma2TBEData;
    using CASESession::ParseSigma3;
    using CASESession::ParseSigma3TBEData;
};

class TestCASESession : public chip::Testing::LoopbackMessagingContext
{
public:
    // Performs shared setup for all tests in the test suite
    static void SetUpTestSuite();
    // Performs shared teardown for all tests in the test suite
    static void TearDownTestSuite();

    virtual void SetUp() override
    {
        ConfigInitializeNodes(false);
        chip::Testing::LoopbackMessagingContext::SetUp();
    }

    void ServiceEvents();
    void SecurePairingHandshakeTestCommon(SessionManager & sessionManager, CASESession & pairingCommissioner,
                                          TestCASESecurePairingDelegate & delegateCommissioner);

    void SimulateUpdateNOCInvalidatePendingEstablishment();
    void SigmaErrorMapping();
#if INET_CONFIG_ENABLE_TCP_ENDPOINT
    [[nodiscard]] CHIP_ERROR InitCASESessionForTCPConnectionAttempt(SessionManager & sessionManager, CASESession & pairing,
                                                                    SessionEstablishmentDelegate & delegate,
                                                                    const Transport::ActiveTCPConnectionHandle & conn);
    void TCPConnectionClosedDuringSendSigma1();
    void TCPConnectionClosedDuringSendSigma1DeletesSessionInDelegate();
    void TCPConnectionAttemptFailureAndUnrelatedConnection();
    void TCPSyncConnectAttemptDuringEstablishSession();
    void TCPConnectionClosedDuringSendSigma3DeletesSessionInDelegate();
    void TCPConnectionClosedDuringSendStatusReportDeletesSessionInDelegate();
#endif // INET_CONFIG_ENABLE_TCP_ENDPOINT
};

void TestCASESession::ServiceEvents()
{
    // Takes a few rounds of this because handling IO messages may schedule work,
    // and scheduled work may queue messages for sending...
    for (int i = 0; i < 3; ++i)
    {
        DrainAndServiceIO();

        EXPECT_SUCCESS(chip::DeviceLayer::PlatformMgr().ScheduleWork(
            [](intptr_t) -> void { TEMPORARY_RETURN_IGNORED chip::DeviceLayer::PlatformMgr().StopEventLoopTask(); },
            (intptr_t) nullptr));
        chip::DeviceLayer::PlatformMgr().RunEventLoop();
    }
}

class TemporarySessionManager
{
public:
    TemporarySessionManager(TestCASESession & ctx) : mCtx(ctx)
    {
        EXPECT_EQ(CHIP_NO_ERROR,
                  mSessionManager.Init(&ctx.GetSystemLayer(), &ctx.GetTransportMgr(), &ctx.GetMessageCounterManager(), &mStorage,
                                       &ctx.GetFabricTable(), ctx.GetSessionKeystore()));
        // The setup here is really weird: we are using one session manager for
        // the actual messages we send (the PASE handshake, so the
        // unauthenticated sessions) and a different one for allocating the PASE
        // sessions.  Since our Init() set us up as the thing to handle messages
        // on the transport manager, undo that.
        mCtx.GetTransportMgr().SetSessionManager(&mCtx.GetSecureSessionManager());
    }

    ~TemporarySessionManager()
    {
        mSessionManager.Shutdown();
        // Reset the session manager on the transport again, just in case
        // shutdown messed with it.
        mCtx.GetTransportMgr().SetSessionManager(&mCtx.GetSecureSessionManager());
    }

    operator SessionManager &() { return mSessionManager; }

private:
    TestCASESession & mCtx;
    TestPersistentStorageDelegate mStorage;
    SessionManager mSessionManager;
};

CHIP_ERROR InitFabricTable(chip::FabricTable & fabricTable, chip::TestPersistentStorageDelegate * testStorage,
                           chip::Crypto::OperationalKeystore * opKeyStore,
                           chip::Credentials::PersistentStorageOpCertStore * opCertStore)
{
    ReturnErrorOnFailure(opCertStore->Init(testStorage));

    chip::FabricTable::InitParams initParams;
    initParams.storage             = testStorage;
    initParams.operationalKeystore = opKeyStore;
    initParams.opCertStore         = opCertStore;

    return fabricTable.Init(initParams);
}

class TestCASESecurePairingDelegate : public SessionEstablishmentDelegate
{
public:
    void OnSessionEstablishmentError(CHIP_ERROR error) override
    {
        mNumPairingErrors++;
        mLastError = error;
        if (error == CHIP_ERROR_BUSY)
        {
            mNumBusyResponses++;
        }
        if (error == CHIP_ERROR_INVALID_CASE_PARAMETER)
        {
            mNumInvalidParamResponse++;
        }
        if (error == CHIP_ERROR_CASE_SIGNATURE_MISMATCH)
        {
            mNumSignatureMismatch++;
        }
        if (error == CHIP_ERROR_CASE_SIGMA_DECRYPT_FAILURE)
        {
            mNumSigmaDecryptFailure++;
        }
        if (error == CHIP_ERROR_CASE_WRONG_FABRIC)
        {
            mNumWrongFabric++;
        }
        if (error == CHIP_ERROR_CASE_WRONG_PEER_NODEID)
        {
            mNumWrongPeerNodeId++;
        }
        if (error == CHIP_ERROR_CASE_RESUME_MIC_MISMATCH)
        {
            mNumResumeMicMismatch++;
        }
    }

    void OnSessionEstablished(const SessionHandle & session) override
    {
        mSession.Grab(session);
        mNumPairingComplete++;
    }

    SessionHolder & GetSessionHolder() { return mSession; }

    SessionHolder mSession;

    // TODO: Rename mNumPairing* to mNumEstablishment*
    uint32_t mNumPairingErrors        = 0;
    uint32_t mNumPairingComplete      = 0;
    uint32_t mNumBusyResponses        = 0;
    uint32_t mNumInvalidParamResponse = 0;
    uint32_t mNumSignatureMismatch    = 0;
    uint32_t mNumSigmaDecryptFailure  = 0;
    uint32_t mNumWrongFabric          = 0;
    uint32_t mNumWrongPeerNodeId      = 0;
    uint32_t mNumResumeMicMismatch    = 0;
    CHIP_ERROR mLastError             = CHIP_NO_ERROR;
};

class RecordBusyStatusReport : public Testing::LoopbackTransportDelegate
{
public:
    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        System::PacketBufferHandle copy = message.CloneData();
        VerifyOrReturn(!copy.IsNull());

        PacketHeader packetHeader;
        VerifyOrReturn(packetHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);

        PayloadHeader payloadHeader;
        VerifyOrReturn(payloadHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);
        VerifyOrReturn(payloadHeader.HasMessageType(SecureChannel::MsgType::StatusReport));

        SecureChannel::StatusReport report;
        VerifyOrReturn(report.Parse(std::move(copy)) == CHIP_NO_ERROR);
        VerifyOrReturn(report.IsBusy());

        mNumBusySent++;
        mBusyPayloadHeader = payloadHeader;
    }

    uint32_t mNumBusySent = 0;
    PayloadHeader mBusyPayloadHeader;
};

class CheckResponderMRPConfigOnSigma2Messages : public Testing::LoopbackTransportDelegate
{
public:
    CheckResponderMRPConfigOnSigma2Messages(ExchangeManager & exchangeManager,
                                            const ReliableMessageProtocolConfig & expectedConfig) :
        mExchangeManager(exchangeManager),
        mExpectedConfig(expectedConfig)
    {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        System::PacketBufferHandle copy = message.CloneData();
        VerifyOrReturn(!copy.IsNull());

        PacketHeader packetHeader;
        VerifyOrReturn(packetHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);

        PayloadHeader payloadHeader;
        VerifyOrReturn(payloadHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);

        const bool isSigma2       = payloadHeader.HasMessageType(SecureChannel::MsgType::CASE_Sigma2);
        const bool isSigma2Resume = payloadHeader.HasMessageType(SecureChannel::MsgType::CASE_Sigma2Resume);
        VerifyOrReturn(isSigma2 || isSigma2Resume);

        size_t numMatchingEntries = 0;
        mExchangeManager.GetReliableMessageMgr()->EnumerateRetransTable([&](ReliableMessageMgr::RetransTableEntry * entry) {
            if (!entry->ec->IsInitiator() && entry->ec->GetExchangeId() == payloadHeader.GetExchangeID())
            {
                numMatchingEntries++;
                SessionHandle session = entry->ec->GetSessionHandle();
                EXPECT_TRUE(session->IsUnauthenticatedSession());
                EXPECT_EQ(session->GetRemoteMRPConfig(), mExpectedConfig);
            }
            return Loop::Continue;
        });
        EXPECT_EQ(numMatchingEntries, 1u);

        if (isSigma2)
        {
            mNumSigma2Messages++;
        }
        else
        {
            mNumSigma2ResumeMessages++;
        }
    }

    uint32_t mNumSigma2Messages       = 0;
    uint32_t mNumSigma2ResumeMessages = 0;

private:
    ExchangeManager & mExchangeManager;
    ReliableMessageProtocolConfig mExpectedConfig;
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

#if CHIP_CONFIG_SLOW_CRYPTO
constexpr uint32_t sTestCaseMessageCount           = 8;
constexpr uint32_t sTestCaseResumptionMessageCount = 6;
#else  // CHIP_CONFIG_SLOW_CRYPTO
constexpr uint32_t sTestCaseMessageCount           = 5;
constexpr uint32_t sTestCaseResumptionMessageCount = 4;
#endif // CHIP_CONFIG_SLOW_CRYPTO

FabricTable gCommissionerFabrics;
FabricIndex gCommissionerFabricIndex;
GroupDataProviderImpl gCommissionerGroupDataProvider;
TestPersistentStorageDelegate gCommissionerStorageDelegate;
Crypto::DefaultSessionKeystore gCommissionerSessionKeystore;

FabricTable gDeviceFabrics;
FabricIndex gDeviceFabricIndex;
GroupDataProviderImpl gDeviceGroupDataProvider;
TestPersistentStorageDelegate gDeviceStorageDelegate;
TestOperationalKeystore gDeviceOperationalKeystore;
Crypto::DefaultSessionKeystore gDeviceSessionKeystore;

Credentials::PersistentStorageOpCertStore gCommissionerOpCertStore;
Credentials::PersistentStorageOpCertStore gDeviceOpCertStore;

CASEServer gPairingServer;

NodeId Node01_01 = 0xDEDEDEDE00010001;
NodeId Node01_02 = 0xDEDEDEDE00010002;

constexpr uint8_t kFaultInjectionSuccessCode = 0;

CHIP_ERROR InitTestIpk(GroupDataProvider & groupDataProvider, const FabricInfo & fabricInfo, size_t numIpks)
{
    VerifyOrReturnError((numIpks > 0) && (numIpks <= 3), CHIP_ERROR_INVALID_ARGUMENT);
    using KeySet         = chip::Credentials::GroupDataProvider::KeySet;
    using SecurityPolicy = chip::Credentials::GroupDataProvider::SecurityPolicy;

    KeySet ipkKeySet(GroupDataProvider::kIdentityProtectionKeySetId, SecurityPolicy::kTrustFirst, static_cast<uint8_t>(numIpks));

    for (size_t ipkIndex = 0; ipkIndex < numIpks; ++ipkIndex)
    {
        // Set start time to 0, 1000, 2000, etc
        ipkKeySet.epoch_keys[ipkIndex].start_time = static_cast<uint64_t>(ipkIndex * 1000);
        // Set IPK Epoch key to 00.....00, 01....01, 02.....02, etc
        memset(&ipkKeySet.epoch_keys[ipkIndex].key, static_cast<int>(ipkIndex), sizeof(ipkKeySet.epoch_keys[ipkIndex].key));
    }

    uint8_t compressedId[sizeof(uint64_t)];
    MutableByteSpan compressedIdSpan(compressedId);
    ReturnErrorOnFailure(fabricInfo.GetCompressedFabricIdBytes(compressedIdSpan));
    return groupDataProvider.SetKeySet(fabricInfo.GetFabricIndex(), compressedIdSpan, ipkKeySet);
}

CHIP_ERROR InitCredentialSets()
{
    gCommissionerStorageDelegate.ClearStorage();
    gCommissionerGroupDataProvider.SetStorageDelegate(&gCommissionerStorageDelegate);
    gCommissionerGroupDataProvider.SetSessionKeystore(&gCommissionerSessionKeystore);
    ReturnErrorOnFailure(gCommissionerGroupDataProvider.Init());

    FabricInfo commissionerFabric;
    {
        P256SerializedKeypair opKeysSerialized;

        // TODO: Rename gCommissioner* to gInitiator*
        memcpy(opKeysSerialized.Bytes(), sTestCert_Node01_02_PublicKey.data(), sTestCert_Node01_02_PublicKey.size());
        memcpy(opKeysSerialized.Bytes() + sTestCert_Node01_02_PublicKey.size(), sTestCert_Node01_02_PrivateKey.data(),
               sTestCert_Node01_02_PrivateKey.size());

        ReturnErrorOnFailure(
            opKeysSerialized.SetLength(sTestCert_Node01_02_PublicKey.size() + sTestCert_Node01_02_PrivateKey.size()));

        // TestCerts::sTestCert_Node01_02_Chip is issued by sTestCert_Root01_Chip directly without an ICAC
        chip::ByteSpan rcacSpan(sTestCert_Root01_Chip);
        chip::ByteSpan nocSpan(sTestCert_Node01_02_Chip);
        chip::ByteSpan opKeySpan(opKeysSerialized.ConstBytes(), opKeysSerialized.Length());

        ReturnErrorOnFailure(gCommissionerFabrics.AddNewFabricForTest(rcacSpan, {}, nocSpan, opKeySpan, &gCommissionerFabricIndex));
    }

    const FabricInfo * newFabric = gCommissionerFabrics.FindFabricWithIndex(gCommissionerFabricIndex);
    VerifyOrReturnError(newFabric != nullptr, CHIP_ERROR_INTERNAL);
    ReturnErrorOnFailure(InitTestIpk(gCommissionerGroupDataProvider, *newFabric, /* numIpks= */ 1));

    gDeviceStorageDelegate.ClearStorage();
    gDeviceGroupDataProvider.SetStorageDelegate(&gDeviceStorageDelegate);
    gDeviceGroupDataProvider.SetSessionKeystore(&gDeviceSessionKeystore);
    ReturnErrorOnFailure(gDeviceGroupDataProvider.Init());
    FabricInfo deviceFabric;

    {
        P256SerializedKeypair opKeysSerialized;

        auto deviceOpKey = Platform::MakeUnique<Crypto::P256Keypair>();
        memcpy(opKeysSerialized.Bytes(), sTestCert_Node01_01_PublicKey.data(), sTestCert_Node01_01_PublicKey.size());
        memcpy(opKeysSerialized.Bytes() + sTestCert_Node01_01_PublicKey.size(), sTestCert_Node01_01_PrivateKey.data(),
               sTestCert_Node01_01_PrivateKey.size());

        ReturnErrorOnFailure(
            opKeysSerialized.SetLength(sTestCert_Node01_01_PublicKey.size() + sTestCert_Node01_01_PrivateKey.size()));

        ReturnErrorOnFailure(deviceOpKey->Deserialize(opKeysSerialized));

        // Use an injected operational key for device
        gDeviceOperationalKeystore.Init(1, std::move(deviceOpKey));

        ReturnErrorOnFailure(
            InitFabricTable(gDeviceFabrics, &gDeviceStorageDelegate, &gDeviceOperationalKeystore, &gDeviceOpCertStore));

        chip::ByteSpan rcacSpan(sTestCert_Root01_Chip);
        chip::ByteSpan icacSpan(sTestCert_ICA01_Chip);
        chip::ByteSpan nocSpan(sTestCert_Node01_01_Chip);

        ReturnErrorOnFailure(gDeviceFabrics.AddNewFabricForTest(rcacSpan, icacSpan, nocSpan, ByteSpan{}, &gDeviceFabricIndex));
    }

    // TODO: Validate more cases of number of IPKs on both sides
    newFabric = gDeviceFabrics.FindFabricWithIndex(gDeviceFabricIndex);
    VerifyOrReturnError(newFabric != nullptr, CHIP_ERROR_INTERNAL);
    ReturnErrorOnFailure(InitTestIpk(gDeviceGroupDataProvider, *newFabric, /* numIpks= */ 1));

    return CHIP_NO_ERROR;
}

void TestCASESession::SetUpTestSuite()
{
    LoopbackMessagingContext::SetUpTestSuite();

    ASSERT_EQ(chip::DeviceLayer::PlatformMgr().InitChipStack(), CHIP_NO_ERROR);

    ASSERT_EQ(
        InitFabricTable(gCommissionerFabrics, &gCommissionerStorageDelegate, /* opKeyStore = */ nullptr, &gCommissionerOpCertStore),
        CHIP_NO_ERROR);

    ASSERT_EQ(InitCredentialSets(), CHIP_NO_ERROR);

    chip::DeviceLayer::SetSystemLayerForTesting(&GetSystemLayer());
}

void TestCASESession::TearDownTestSuite()
{
    chip::DeviceLayer::SetSystemLayerForTesting(nullptr);
    gDeviceOperationalKeystore.Shutdown();
    gPairingServer.Shutdown();
    gCommissionerStorageDelegate.ClearStorage();
    gDeviceStorageDelegate.ClearStorage();
    gCommissionerFabrics.DeleteAllFabrics();
    gDeviceFabrics.DeleteAllFabrics();
    chip::DeviceLayer::PlatformMgr().Shutdown();
    LoopbackMessagingContext::TearDownTestSuite();
}

TEST_F(TestCASESession, SecurePairingWaitTest)
{
    TemporarySessionManager sessionManager(*this);
    // Test all combinations of invalid parameters
    TestCASESecurePairingDelegate delegate;
    // Making this static to reduce stack usage, as some platforms have limits on stack size.
    static FabricTable fabrics;
    CASESession caseSession;

    EXPECT_EQ(caseSession.GetSecureSessionType(), SecureSession::Type::kCASE);

    caseSession.SetGroupDataProvider(&gDeviceGroupDataProvider);
    EXPECT_EQ(caseSession.PrepareForSessionEstablishment(sessionManager, nullptr, nullptr, nullptr, nullptr, ScopedNodeId(),
                                                         Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(caseSession.PrepareForSessionEstablishment(sessionManager, nullptr, nullptr, nullptr, &delegate, ScopedNodeId(),
                                                         Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(caseSession.PrepareForSessionEstablishment(sessionManager, &fabrics, nullptr, nullptr, &delegate, ScopedNodeId(),
                                                         Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);

    // Calling Clear() here since ASAN will have an issue if FabricTable destructor is called before CASESession's
    // destructor. We could reorder FabricTable and CaseSession, but this makes it a little more clear what we are
    // doing here.
    caseSession.Clear();
}

TEST_F(TestCASESession, SecurePairingStartTest)
{
    TemporarySessionManager sessionManager(*this);
    // Test all combinations of invalid parameters
    TestCASESecurePairingDelegate delegate;
    CASESession pairing;
    pairing.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    ExchangeContext * context = NewUnauthenticatedExchangeToBob(&pairing);

    EXPECT_NE(pairing.EstablishSession(sessionManager, nullptr, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, nullptr,
                                       nullptr, nullptr, nullptr, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_NE(pairing.EstablishSession(sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                                       nullptr, nullptr, nullptr, nullptr, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(pairing.EstablishSession(sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                                       context, nullptr, nullptr, &delegate, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    auto & loopback = GetLoopback();
    // There should have been two message sent: Sigma1 and an ack.
    EXPECT_EQ(loopback.mSentMessageCount, 2u);

    ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    loopback.mMessageSendError = CHIP_ERROR_BAD_REQUEST;

    CASESession pairing1;
    pairing1.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    loopback.mSentMessageCount = 0;
    loopback.mMessageSendError = CHIP_ERROR_BAD_REQUEST;
    ExchangeContext * context1 = NewUnauthenticatedExchangeToBob(&pairing1);

    EXPECT_EQ(pairing1.EstablishSession(sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                                        context1, nullptr, nullptr, &delegate, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_ERROR_BAD_REQUEST);
    ServiceEvents();

    loopback.mMessageSendError = CHIP_NO_ERROR;
}

TEST_F(TestCASESession, EstablishSessionWithInvalidFabricClosesTheExchange)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegate;

    ASSERT_EQ(gCommissionerFabrics.FindFabricWithIndex(kMaxValidFabricIndex), nullptr);

    struct
    {
        FabricTable * fabricTable;
        FabricIndex fabricIndex;
    } const invalidFabrics[] = {
        { nullptr, gCommissionerFabricIndex },
        { &gCommissionerFabrics, kUndefinedFabricIndex },
        { &gCommissionerFabrics, kMaxValidFabricIndex },
    };

    for (const auto & invalid : invalidFabrics)
    {
        ASSERT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

        CASESession pairing;
        pairing.SetGroupDataProvider(&gCommissionerGroupDataProvider);
        ExchangeContext * context = NewUnauthenticatedExchangeToBob(&pairing);
        ASSERT_NE(context, nullptr);

        EXPECT_EQ(pairing.EstablishSession(sessionManager, invalid.fabricTable, ScopedNodeId{ Node01_01, invalid.fabricIndex },
                                           context, nullptr, nullptr, &delegate,
                                           Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_ERROR_INVALID_ARGUMENT);
        ServiceEvents();

        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

        GetExchangeManager().CloseAllContextsForDelegate(&pairing);
    }
}

void TestCASESession::SecurePairingHandshakeTestCommon(SessionManager & sessionManager, CASESession & pairingCommissioner,
                                                       TestCASESecurePairingDelegate & delegateCommissioner)
{
    // Test all combinations of invalid parameters
    TestCASESecurePairingDelegate delegateAccessory;
    CASESession pairingAccessory;
    ReliableMessageProtocolConfig verySleepyAccessoryRmpConfig(
        System::Clock::Milliseconds32(360000), System::Clock::Milliseconds32(100000), System::Clock::Milliseconds16(300));
    ReliableMessageProtocolConfig nonSleepyCommissionerRmpConfig(
        System::Clock::Milliseconds32(5000), System::Clock::Milliseconds32(300), System::Clock::Milliseconds16(4000));

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    CheckResponderMRPConfigOnSigma2Messages checkResponderMRPConfig(GetExchangeManager(), nonSleepyCommissionerRmpConfig);
    loopback.SetLoopbackTransportDelegate(&checkResponderMRPConfig);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    pairingAccessory.SetGroupDataProvider(&gDeviceGroupDataProvider);
    EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr, &delegateAccessory,
                                                              ScopedNodeId(), MakeOptional(verySleepyAccessoryRmpConfig)),
              CHIP_NO_ERROR);
    EXPECT_EQ(pairingCommissioner.EstablishSession(
                  sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                  nullptr, nullptr, &delegateCommissioner, MakeOptional(nonSleepyCommissionerRmpConfig)),
              CHIP_NO_ERROR);
    ServiceEvents();
    loopback.SetLoopbackTransportDelegate(nullptr);

    EXPECT_EQ(checkResponderMRPConfig.mNumSigma2Messages, 1u);
    EXPECT_EQ(checkResponderMRPConfig.mNumSigma2ResumeMessages, 0u);
    EXPECT_EQ(loopback.mSentMessageCount, sTestCaseMessageCount);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig().mIdleRetransTimeout, System::Clock::Milliseconds32(5000));
    EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig().mActiveRetransTimeout, System::Clock::Milliseconds32(300));
    EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig().mActiveThresholdTime, System::Clock::Milliseconds16(4000));
    EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig().mIdleRetransTimeout, System::Clock::Milliseconds32(360000));
    EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig().mActiveRetransTimeout, System::Clock::Milliseconds32(100000));
    EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig().mActiveThresholdTime, System::Clock::Milliseconds16(300));
#if CONFIG_BUILD_FOR_HOST_UNIT_TEST
    // Confirming that FabricTable sending a notification that fabric was updated doesn't affect
    // already established connections.
    //
    // This is compiled for host tests which is enough test coverage
    gCommissionerFabrics.SendUpdateFabricNotificationForTest(gCommissionerFabricIndex);
    gDeviceFabrics.SendUpdateFabricNotificationForTest(gDeviceFabricIndex);
    EXPECT_EQ(loopback.mSentMessageCount, sTestCaseMessageCount);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
#endif // CONFIG_BUILD_FOR_HOST_UNIT_TEST
}

TEST_F(TestCASESession, SecurePairingHandshakeTest)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateCommissioner;
    CASESession pairingCommissioner;
    pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    SecurePairingHandshakeTestCommon(sessionManager, pairingCommissioner, delegateCommissioner);
}

TEST_F(TestCASESession, SecurePairingHandshakeServerTest)
{
    // TODO: Add cases for mismatching IPK config between initiator/responder

    TestCASESecurePairingDelegate delegateCommissioner;

    auto * pairingCommissioner = chip::Platform::New<CASESession>();
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    // Use the same session manager on both CASE client and server sides to validate that both
    // components may work simultaneously on a single device.
    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner);

    EXPECT_EQ(pairingCommissioner->EstablishSession(
                  GetSecureSessionManager(), &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                  contextCommissioner, nullptr, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(loopback.mSentMessageCount, sTestCaseMessageCount);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    // Validate that secure session is created
    SessionHolder & holder = delegateCommissioner.GetSessionHolder();
    EXPECT_TRUE(bool(holder));

    EXPECT_EQ(holder->GetPeer(), (chip::ScopedNodeId{ Node01_01, gCommissionerFabricIndex }));

    auto * pairingCommissioner1 = chip::Platform::New<CASESession>();
    pairingCommissioner1->SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextCommissioner1 = NewUnauthenticatedExchangeToBob(pairingCommissioner1);

    EXPECT_EQ(pairingCommissioner1->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                     ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner1,
                                                     nullptr, nullptr, &delegateCommissioner,
                                                     Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);

    ServiceEvents();

    chip::Platform::Delete(pairingCommissioner);
    chip::Platform::Delete(pairingCommissioner1);

    gPairingServer.Shutdown();
}

TEST_F(TestCASESession, SecurePairingHandshakeTCPParamsTest)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateCommissioner;
    CASESession pairingCommissioner;
    pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    TestCASESecurePairingDelegate delegateAccessory;
    CASESession pairingAccessory;
    pairingAccessory.SetGroupDataProvider(&gDeviceGroupDataProvider);

    SessionParameters commissionerSessionParams;
    commissionerSessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpClient));
    commissionerSessionParams.SetMaxTCPPayloadSize(40000);
    pairingCommissioner.SetLocalSessionParameters(commissionerSessionParams);

    SessionParameters accessorySessionParams;
    accessorySessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpServer));
    accessorySessionParams.SetMaxTCPPayloadSize(50000);
    pairingAccessory.SetLocalSessionParameters(accessorySessionParams);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr, &delegateAccessory,
                                                              ScopedNodeId(), NullOptional),
              CHIP_NO_ERROR);
    EXPECT_EQ(pairingCommissioner.EstablishSession(sessionManager, &gCommissionerFabrics,
                                                   ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                   nullptr, nullptr, &delegateCommissioner, NullOptional),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetSupportedTransports(),
              commissionerSessionParams.GetSupportedTransports());
    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
              commissionerSessionParams.GetMaxTCPPayloadSize());
    EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig(), GetDefaultMRPConfig());

    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetSupportedTransports(),
              accessorySessionParams.GetSupportedTransports());
    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
              accessorySessionParams.GetMaxTCPPayloadSize());
    EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig(), GetDefaultMRPConfig());
}

TEST_F(TestCASESession, SecurePairingHandshakeCustomMRPAndTCPParamsTest)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateCommissioner;
    CASESession pairingCommissioner;
    pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    TestCASESecurePairingDelegate delegateAccessory;
    CASESession pairingAccessory;
    pairingAccessory.SetGroupDataProvider(&gDeviceGroupDataProvider);

    // Custom MRP configs
    ReliableMessageProtocolConfig commissionerRmpConfig(System::Clock::Milliseconds32(1000), System::Clock::Milliseconds32(2000),
                                                        System::Clock::Milliseconds16(300));
    ReliableMessageProtocolConfig accessoryRmpConfig(System::Clock::Milliseconds32(5000), System::Clock::Milliseconds32(300),
                                                     System::Clock::Milliseconds16(4000));

    SessionParameters commissionerSessionParams;
    commissionerSessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpClient));
    commissionerSessionParams.SetMaxTCPPayloadSize(40000);
    pairingCommissioner.SetLocalSessionParameters(commissionerSessionParams);

    SessionParameters accessorySessionParams;
    accessorySessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpServer));
    accessorySessionParams.SetMaxTCPPayloadSize(50000);
    pairingAccessory.SetLocalSessionParameters(accessorySessionParams);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr, &delegateAccessory,
                                                              ScopedNodeId(), MakeOptional(accessoryRmpConfig)),
              CHIP_NO_ERROR);
    EXPECT_EQ(pairingCommissioner.EstablishSession(sessionManager, &gCommissionerFabrics,
                                                   ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                   nullptr, nullptr, &delegateCommissioner, MakeOptional(commissionerRmpConfig)),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);

    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetSupportedTransports(),
              commissionerSessionParams.GetSupportedTransports());
    EXPECT_EQ(pairingAccessory.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
              commissionerSessionParams.GetMaxTCPPayloadSize());
    EXPECT_EQ(pairingAccessory.GetRemoteMRPConfig(), commissionerRmpConfig);

    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetSupportedTransports(),
              accessorySessionParams.GetSupportedTransports());
    EXPECT_EQ(pairingCommissioner.GetRemoteSessionParameters().GetMaxTCPPayloadSize(),
              accessorySessionParams.GetMaxTCPPayloadSize());
    EXPECT_EQ(pairingCommissioner.GetRemoteMRPConfig(), accessoryRmpConfig);
}

TEST_F(TestCASESession, ClientReceivesBusyTest)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateCommissioner1, delegateCommissioner2;
    CASESession pairingCommissioner1, pairingCommissioner2;

    pairingCommissioner1.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    pairingCommissioner2.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    RecordBusyStatusReport busyRecorder;
    loopback.SetLoopbackTransportDelegate(&busyRecorder);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner1 = NewUnauthenticatedExchangeToBob(&pairingCommissioner1);
    ExchangeContext * contextCommissioner2 = NewUnauthenticatedExchangeToBob(&pairingCommissioner2);

    EXPECT_EQ(pairingCommissioner1.EstablishSession(sessionManager, &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner1,
                                                    nullptr, nullptr, &delegateCommissioner1, NullOptional),
              CHIP_NO_ERROR);
    EXPECT_SUCCESS(pairingCommissioner2.EstablishSession(sessionManager, &gCommissionerFabrics,
                                                         ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner2,
                                                         nullptr, nullptr, &delegateCommissioner2, NullOptional));

    ServiceEvents();

    // We should have one full handshake and one Sigma1 + Busy.  Busy is sent
    // with the R flag cleared, so it is not acked.  If that ever changes (e.g.
    // because our server starts supporting multiple parallel handshakes), this
    // test needs to be fixed so that the server is still responding BUSY to the
    // client.
    EXPECT_EQ(loopback.mSentMessageCount, sTestCaseMessageCount + 2);
    EXPECT_EQ(delegateCommissioner1.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner2.mNumPairingComplete, 0u);

    EXPECT_EQ(delegateCommissioner1.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner2.mNumPairingErrors, 1u);

    EXPECT_EQ(delegateCommissioner1.mNumBusyResponses, 0u);
    EXPECT_EQ(delegateCommissioner2.mNumBusyResponses, 1u);

    // The spec requires the Busy StatusReport to have the R flag cleared. It
    // still acknowledges the Sigma1 that triggered it.
    EXPECT_EQ(busyRecorder.mNumBusySent, 1u);
    EXPECT_FALSE(busyRecorder.mBusyPayloadHeader.NeedsAck());
    EXPECT_TRUE(busyRecorder.mBusyPayloadHeader.IsAckMsg());

    loopback.SetLoopbackTransportDelegate(nullptr);
    gPairingServer.Shutdown();
}

#if CHIP_WITH_NLFAULTINJECTION

/* This tests that Corrupting Signature during a CASE Handshake will lead to CASE Failing and to the Correct Error returned.
    Test will be repeated twice; by injecting a Fault in the Signature of Sigma2 and of Sigma3 */
TEST_F(TestCASESession, BadSignatureFailsCASE)
{

    for (FaultInjection::Id faultInjectionID :
         { FaultInjection::kFault_CASECorruptSigma2Signature, FaultInjection::kFault_CASECorruptSigma3Signature })
    {
        TemporarySessionManager sessionManager(*this);
        TestCASESecurePairingDelegate delegateInitiator;
        TestCASESecurePairingDelegate delegateResponder;
        CASESession pairingInitiator;
        CASESession pairingResponder;

        // Corrupt Sigma Signature using Fault Injection
        EXPECT_EQ(FaultInjection::GetManager().FailAtFault(faultInjectionID, 0, 1), kFaultInjectionSuccessCode);

        // Prepare CASE Handshake
        pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
        ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

        EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                                &pairingResponder),
                  CHIP_NO_ERROR);
        pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

        EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                       &delegateResponder, ScopedNodeId(),
                                                                       Optional<ReliableMessageProtocolConfig>::Missing()));
        EXPECT_SUCCESS(pairingInitiator.EstablishSession(
            sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
            nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

        ServiceEvents();

        EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
        EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
        EXPECT_EQ(delegateResponder.mNumPairingErrors, 1u);
        EXPECT_EQ(delegateInitiator.mNumPairingErrors, 1u);

        if (faultInjectionID == FaultInjection::kFault_CASECorruptSigma2Signature)
        {
            EXPECT_EQ(delegateInitiator.mNumSignatureMismatch, 1u);
            EXPECT_EQ(delegateInitiator.mLastError, CHIP_ERROR_CASE_SIGNATURE_MISMATCH);
            EXPECT_EQ(delegateResponder.mNumInvalidParamResponse, 1u);
        }
        if (faultInjectionID == FaultInjection::kFault_CASECorruptSigma3Signature)
        {
            EXPECT_EQ(delegateResponder.mNumSignatureMismatch, 1u);
            EXPECT_EQ(delegateResponder.mLastError, CHIP_ERROR_CASE_SIGNATURE_MISMATCH);
            EXPECT_EQ(delegateInitiator.mNumInvalidParamResponse, 1u);
        }
    }
}

TEST_F(TestCASESession, FaultInjectedSigma2NOCCorruptionKeepsDecodeError)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASECorruptSigma2NOC, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateInitiator.mLastError, CHIP_ERROR_WRONG_TLV_TYPE);
    EXPECT_EQ(delegateResponder.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma2DecryptCorruptionSurfacesCaseSpecificCode)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASECorruptTBEData2Encrypted, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateInitiator.mNumSigmaDecryptFailure, 1u);
    EXPECT_EQ(delegateInitiator.mLastError, CHIP_ERROR_CASE_SIGMA_DECRYPT_FAILURE);
    EXPECT_EQ(delegateResponder.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma2DecryptPassesNonAuthenticationErrorThrough)
{
    // An AES-CCM failure that isn't an authentication failure keeps its own code instead of becoming
    // CHIP_ERROR_CASE_SIGMA_DECRYPT_FAILURE.
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASESigma2DecryptNoMemory, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateInitiator.mNumSigmaDecryptFailure, 0u);
    EXPECT_EQ(delegateInitiator.mLastError, CHIP_ERROR_NO_MEMORY);
}

TEST_F(TestCASESession, FaultInjectedSigma2WrongFabricIdSurfacesCaseSpecificCode)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASESigma2WrongFabricId, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateInitiator.mNumWrongFabric, 1u);
    EXPECT_EQ(delegateInitiator.mLastError, CHIP_ERROR_CASE_WRONG_FABRIC);
    EXPECT_EQ(delegateResponder.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma2WrongPeerNodeIdSurfacesCaseSpecificCode)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASESigma2WrongPeerNodeId, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateInitiator.mNumWrongPeerNodeId, 1u);
    EXPECT_EQ(delegateInitiator.mLastError, CHIP_ERROR_CASE_WRONG_PEER_NODEID);
    EXPECT_EQ(delegateResponder.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma3NOCCorruptionKeepsDecodeError)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASECorruptSigma3NOC, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mLastError, CHIP_ERROR_WRONG_TLV_TYPE);
    EXPECT_EQ(delegateInitiator.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma3WrongFabricIdSurfacesCaseSpecificCode)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASESigma3WrongFabricId, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumWrongFabric, 1u);
    EXPECT_EQ(delegateResponder.mLastError, CHIP_ERROR_CASE_WRONG_FABRIC);
    EXPECT_EQ(delegateInitiator.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma3DecryptCorruptionSurfacesCaseSpecificCode)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASECorruptTBEData3Encrypted, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumSigmaDecryptFailure, 1u);
    EXPECT_EQ(delegateResponder.mLastError, CHIP_ERROR_CASE_SIGMA_DECRYPT_FAILURE);
    EXPECT_EQ(delegateInitiator.mNumInvalidParamResponse, 1u);
}

TEST_F(TestCASESession, FaultInjectedSigma3DecryptPassesNonAuthenticationErrorThrough)
{
    // An AES-CCM failure that isn't an authentication failure keeps its own code instead of becoming
    // CHIP_ERROR_CASE_SIGMA_DECRYPT_FAILURE.
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateInitiator;
    TestCASESecurePairingDelegate delegateResponder;
    CASESession pairingInitiator;
    CASESession pairingResponder;

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASESigma3DecryptNoMemory, 0, 1),
              kFaultInjectionSuccessCode);

    pairingInitiator.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&pairingInitiator);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingResponder),
              CHIP_NO_ERROR);
    pairingResponder.SetGroupDataProvider(&gDeviceGroupDataProvider);

    EXPECT_SUCCESS(pairingResponder.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()));
    EXPECT_SUCCESS(pairingInitiator.EstablishSession(
        sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextInitiator, nullptr,
        nullptr, &delegateInitiator, Optional<ReliableMessageProtocolConfig>::Missing()));

    ServiceEvents();

    EXPECT_EQ(delegateInitiator.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateResponder.mNumSigmaDecryptFailure, 0u);
    EXPECT_EQ(delegateResponder.mLastError, CHIP_ERROR_NO_MEMORY);
}

#endif // CHIP_WITH_NLFAULTINJECTION

struct Sigma1Params
{
    // Purposefully not using constants like kSigmaParamRandomNumberSize that
    // the code uses, so we have a cross-check.
    static constexpr size_t kInitiatorRandomLen      = 32;
    static constexpr uint16_t kInitiatorSessionId    = 0;
    static constexpr size_t kDestinationIdLen        = 32;
    static constexpr size_t kInitiatorEphPubKeyLen   = 65;
    static constexpr size_t kResumptionIdLen         = 0; // Nonzero means include it.
    static constexpr size_t kInitiatorResumeMICLen   = 0; // Nonzero means include it.
    static constexpr uint16_t kFutureProofTlvElement = 77;

    static constexpr uint8_t kInitiatorRandomTag    = 1;
    static constexpr uint8_t kInitiatorSessionIdTag = 2;
    static constexpr uint8_t kDestinationIdTag      = 3;
    static constexpr uint8_t kInitiatorEphPubKeyTag = 4;
    static constexpr uint8_t kResumptionIdTag       = 6;
    static constexpr uint8_t kInitiatorResumeMICTag = 7;
    // Choosing a tag that is higher than the current highest tag value in the Specification
    static constexpr uint8_t kFutureProofTlvElementTag = 11;
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ContextTag(num); }

    static constexpr bool kIncludeFutureProofTlvElement = false;

    static constexpr bool kIncludeStructEnd = true;

    static constexpr bool kExpectSuccess = true;
};

namespace {

class MockInitiatorDelegate : public ExchangeDelegate
{
public:
    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        mNumResponses++;
        mLastMessageType = payloadHeader.GetMessageType();
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override {}

    Messaging::ExchangeMessageDispatch & GetMessageDispatch() override { return SessionEstablishmentExchangeDispatch::Instance(); }

    uint32_t mNumResponses   = 0;
    uint8_t mLastMessageType = 0;
};

// Encodes a Sigma1 for the device fabric's node that omits the optional initiatorSessionParams.
CHIP_ERROR EncodeSigma1WithoutSessionParameters(System::PacketBufferHandle & msg)
{
    using namespace TLV;

    uint8_t initiatorRandom[Sigma1Params::kInitiatorRandomLen];
    memset(initiatorRandom, 0xA5, sizeof(initiatorRandom));

    const FabricInfo * fabricInfo = gDeviceFabrics.FindFabricWithIndex(gDeviceFabricIndex);
    VerifyOrReturnError(fabricInfo != nullptr, CHIP_ERROR_INTERNAL);

    Crypto::P256PublicKey rootPubKey;
    ReturnErrorOnFailure(gDeviceFabrics.FetchRootPubkey(gDeviceFabricIndex, rootPubKey));

    Credentials::GroupDataProvider::KeySet ipkKeySet;
    ReturnErrorOnFailure(gDeviceGroupDataProvider.GetIpkKeySet(gDeviceFabricIndex, ipkKeySet));
    VerifyOrReturnError(ipkKeySet.num_keys_used > 0, CHIP_ERROR_INTERNAL);

    uint8_t destinationId[Crypto::kSHA256_Hash_Length];
    MutableByteSpan destinationIdSpan(destinationId);
    ReturnErrorOnFailure(GenerateCaseDestinationId(ByteSpan(ipkKeySet.epoch_keys[0].key), ByteSpan(initiatorRandom),
                                                   Credentials::P256PublicKeySpan(rootPubKey.ConstBytes()),
                                                   fabricInfo->GetFabricId(), fabricInfo->GetNodeId(), destinationIdSpan));

    Crypto::P256Keypair ephemeralKey;
    ReturnErrorOnFailure(ephemeralKey.Initialize(Crypto::ECPKeyTarget::ECDH));

    msg = System::PacketBufferHandle::New(
        EstimateStructOverhead(sizeof(initiatorRandom), sizeof(uint16_t), sizeof(destinationId), Crypto::kP256_PublicKey_Length));
    VerifyOrReturnError(!msg.IsNull(), CHIP_ERROR_NO_MEMORY);

    System::PacketBufferTLVWriter tlvWriter;
    tlvWriter.Init(std::move(msg));

    TLVType outerContainerType = kTLVType_NotSpecified;
    ReturnErrorOnFailure(tlvWriter.StartContainer(AnonymousTag(), kTLVType_Structure, outerContainerType));
    ReturnErrorOnFailure(tlvWriter.Put(Sigma1Params::NumToTag(Sigma1Params::kInitiatorRandomTag), ByteSpan(initiatorRandom)));
    ReturnErrorOnFailure(tlvWriter.Put(Sigma1Params::NumToTag(Sigma1Params::kInitiatorSessionIdTag), static_cast<uint16_t>(1)));
    ReturnErrorOnFailure(tlvWriter.Put(Sigma1Params::NumToTag(Sigma1Params::kDestinationIdTag), ByteSpan(destinationIdSpan)));
    ReturnErrorOnFailure(tlvWriter.PutBytes(Sigma1Params::NumToTag(Sigma1Params::kInitiatorEphPubKeyTag),
                                            ephemeralKey.Pubkey().ConstBytes(),
                                            static_cast<uint32_t>(ephemeralKey.Pubkey().Length())));
    ReturnErrorOnFailure(tlvWriter.EndContainer(outerContainerType));
    return tlvWriter.Finalize(&msg);
}

} // namespace

// A Sigma1 without initiatorSessionParams must leave the CASEServer session with the default
// parameters, not the ones from the previous handshake on the same session.
TEST_F(TestCASESession, Sigma1WithoutSessionParametersUsesDefaults)
{
    System::PacketBufferHandle sigma1;
    ASSERT_SUCCESS(EncodeSigma1WithoutSessionParameters(sigma1));

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    {
        TemporarySessionManager sessionManager(*this);
        TestCASESecurePairingDelegate delegateCommissioner;
        CASESession pairingCommissioner;
        pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

        SessionParameters commissionerSessionParams;
        commissionerSessionParams.SetSupportedTransports(static_cast<uint16_t>(SessionParameters::SupportedTransport::kTcpClient));
        commissionerSessionParams.SetMaxTCPPayloadSize(40000);
        pairingCommissioner.SetLocalSessionParameters(commissionerSessionParams);

        ReliableMessageProtocolConfig commissionerMrpConfig(System::Clock::Milliseconds32(5000), System::Clock::Milliseconds32(300),
                                                            System::Clock::Milliseconds16(4000));

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
        EXPECT_EQ(pairingCommissioner.EstablishSession(
                      sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                      contextCommissioner, nullptr, nullptr, &delegateCommissioner, MakeOptional(commissionerMrpConfig)),
                  CHIP_NO_ERROR);
        ServiceEvents();

        EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    }

    MockInitiatorDelegate initiatorDelegate;
    ExchangeContext * contextInitiator = NewUnauthenticatedExchangeToBob(&initiatorDelegate);
    EXPECT_SUCCESS(
        contextInitiator->SendMessage(SecureChannel::MsgType::CASE_Sigma1, std::move(sigma1), SendMessageFlags::kExpectResponse));
    ServiceEvents();
    if (initiatorDelegate.mNumResponses == 0)
    {
        contextInitiator->Close();
    }

    // A Sigma2 response shows that the responder accepted this Sigma1.
    EXPECT_EQ(initiatorDelegate.mNumResponses, 1u);
    EXPECT_EQ(initiatorDelegate.mLastMessageType, to_underlying(SecureChannel::MsgType::CASE_Sigma2));

    const SessionParameters & remoteSessionParams = gPairingServer.GetSession().GetRemoteSessionParameters();
    EXPECT_EQ(remoteSessionParams.GetSupportedTransports(), 0u);
    EXPECT_EQ(remoteSessionParams.GetMaxTCPPayloadSize(), 0u);
    EXPECT_EQ(remoteSessionParams.GetMRPConfig(), GetDefaultMRPConfig());

    gPairingServer.Shutdown();
}

TEST_F(TestCASESession, DestinationIdTest)
{
    // Validate example test vector from CASE section of spec

    const uint8_t kRootPubKeyFromSpec[Crypto::CHIP_CRYPTO_PUBLIC_KEY_SIZE_BYTES] = {
        0x04, 0x4a, 0x9f, 0x42, 0xb1, 0xca, 0x48, 0x40, 0xd3, 0x72, 0x92, 0xbb, 0xc7, 0xf6, 0xa7, 0xe1, 0x1e,
        0x22, 0x20, 0x0c, 0x97, 0x6f, 0xc9, 0x00, 0xdb, 0xc9, 0x8a, 0x7a, 0x38, 0x3a, 0x64, 0x1c, 0xb8, 0x25,
        0x4a, 0x2e, 0x56, 0xd4, 0xe2, 0x95, 0xa8, 0x47, 0x94, 0x3b, 0x4e, 0x38, 0x97, 0xc4, 0xa7, 0x73, 0xe9,
        0x30, 0x27, 0x7b, 0x4d, 0x9f, 0xbe, 0xde, 0x8a, 0x05, 0x26, 0x86, 0xbf, 0xac, 0xfa
    };

    const uint8_t kIpkOperationalGroupKeyFromSpec[Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES] = {
        0x9b, 0xc6, 0x1c, 0xd9, 0xc6, 0x2a, 0x2d, 0xf6, 0xd6, 0x4d, 0xfc, 0xaa, 0x9d, 0xc4, 0x72, 0xd4
    };

    const uint8_t kInitiatorRandomFromSpec[Sigma1Params::kInitiatorRandomLen] = { 0x7e, 0x17, 0x12, 0x31, 0x56, 0x8d, 0xfa, 0x17,
                                                                                  0x20, 0x6b, 0x3a, 0xcc, 0xf8, 0xfa, 0xec, 0x2f,
                                                                                  0x4d, 0x21, 0xb5, 0x80, 0x11, 0x31, 0x96, 0xf4,
                                                                                  0x7c, 0x7c, 0x4d, 0xeb, 0x81, 0x0a, 0x73, 0xdc };

    const uint8_t kExpectedDestinationIdFromSpec[Crypto::kSHA256_Hash_Length] = { 0xdc, 0x35, 0xdd, 0x5f, 0xc9, 0x13, 0x4c, 0xc5,
                                                                                  0x54, 0x45, 0x38, 0xc9, 0xc3, 0xfc, 0x42, 0x97,
                                                                                  0xc1, 0xec, 0x33, 0x70, 0xc8, 0x39, 0x13, 0x6a,
                                                                                  0x80, 0xe1, 0x07, 0x96, 0x45, 0x1d, 0x4c, 0x53 };

    const FabricId kFabricIdFromSpec = 0x2906C908D115D362;
    const NodeId kNodeIdFromSpec     = 0xCD5544AA7B13EF14;

    uint8_t destinationIdBuf[Crypto::kSHA256_Hash_Length] = { 0 };
    MutableByteSpan destinationIdSpan(destinationIdBuf);

    // Test exact example
    CHIP_ERROR err =
        GenerateCaseDestinationId(ByteSpan(kIpkOperationalGroupKeyFromSpec), ByteSpan(kInitiatorRandomFromSpec),
                                  ByteSpan(kRootPubKeyFromSpec), kFabricIdFromSpec, kNodeIdFromSpec, destinationIdSpan);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(destinationIdSpan.size(), sizeof(destinationIdBuf));
    EXPECT_TRUE(destinationIdSpan.data_equal(ByteSpan(kExpectedDestinationIdFromSpec)));

    memset(destinationIdSpan.data(), 0, destinationIdSpan.size());

    // Test changing input: should yield different
    EXPECT_EQ(GenerateCaseDestinationId(ByteSpan(kIpkOperationalGroupKeyFromSpec), ByteSpan(kInitiatorRandomFromSpec),
                                        ByteSpan(kRootPubKeyFromSpec), kFabricIdFromSpec,
                                        kNodeIdFromSpec + 1, // <--- Change node ID
                                        destinationIdSpan),
              CHIP_NO_ERROR);
    EXPECT_EQ(destinationIdSpan.size(), sizeof(destinationIdBuf));
    EXPECT_FALSE(destinationIdSpan.data_equal(ByteSpan(kExpectedDestinationIdFromSpec)));
}

template <typename Params>
static CHIP_ERROR EncodeSigma1Helper(MutableByteSpan & buf)
{
    using namespace TLV;

    TLVWriter writer;
    writer.Init(buf);

    TLVType containerType;
    ReturnErrorOnFailure(writer.StartContainer(AnonymousTag(), kTLVType_Structure, containerType));
    uint8_t initiatorRandom[Params::kInitiatorRandomLen] = { 1 };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kInitiatorRandomTag), ByteSpan(initiatorRandom)));

    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kInitiatorSessionIdTag), Params::kInitiatorSessionId));

    uint8_t destinationId[Params::kDestinationIdLen] = { 2 };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kDestinationIdTag), ByteSpan(destinationId)));

    uint8_t initiatorEphPubKey[Params::kInitiatorEphPubKeyLen] = { 3 };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kInitiatorEphPubKeyTag), ByteSpan(initiatorEphPubKey)));

    if constexpr (Params::kResumptionIdLen != 0)
    {
        uint8_t resumptionId[Params::kResumptionIdLen];

        // to fix _FORTIFY_SOURCE issue, _FORTIFY_SOURCE=2 by default on Android
        (&memset)(resumptionId, 4, Params::kResumptionIdLen);
        ReturnErrorOnFailure(
            writer.Put(Params::NumToTag(Params::kResumptionIdTag), ByteSpan(resumptionId, Params::kResumptionIdLen)));
    }

    if constexpr (Params::kInitiatorResumeMICLen != 0)
    {
        uint8_t initiatorResumeMIC[Params::kInitiatorResumeMICLen];
        // to fix _FORTIFY_SOURCE issue, _FORTIFY_SOURCE=2 by default on Android
        (&memset)(initiatorResumeMIC, 5, Params::kInitiatorResumeMICLen);
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kInitiatorResumeMICTag),
                                        ByteSpan(initiatorResumeMIC, Params::kInitiatorResumeMICLen)));
    }

    // Future-proofing: Ensure that TLV elements being added to the specification in the future are properly handled.
    if constexpr (Params::kIncludeFutureProofTlvElement)
    {
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kFutureProofTlvElementTag), Params::kFutureProofTlvElement));
    }

    if constexpr (Params::kIncludeStructEnd)
    {
        ReturnErrorOnFailure(writer.EndContainer(containerType));
    }

    buf.reduce_size(writer.GetLengthWritten());
    return CHIP_NO_ERROR;
}

// A macro, so we can tell which test failed based on line number.
#define TestSigma1Parsing(mem, bufferSize, params)                                                                                 \
    do                                                                                                                             \
    {                                                                                                                              \
        MutableByteSpan buf((mem).Get(), (bufferSize));                                                                            \
        EXPECT_EQ(EncodeSigma1Helper<params>(buf), CHIP_NO_ERROR);                                                                 \
                                                                                                                                   \
        TLV::ContiguousBufferTLVReader reader;                                                                                     \
        reader.Init(buf);                                                                                                          \
        CASESessionAccess::ParsedSigma1 parsedSigma1;                                                                              \
                                                                                                                                   \
        EXPECT_EQ(CASESessionAccess::ParseSigma1(reader, parsedSigma1) == CHIP_NO_ERROR, params::kExpectSuccess);                  \
        if (params::kExpectSuccess)                                                                                                \
        {                                                                                                                          \
            EXPECT_EQ(parsedSigma1.sessionResumptionRequested,                                                                     \
                      params::kResumptionIdLen != 0 && params::kInitiatorResumeMICLen != 0);                                       \
            /* Add other verification tests here as desired */                                                                     \
        }                                                                                                                          \
    } while (0)

struct BadSigma1ParamsBase : public Sigma1Params
{
    static constexpr bool kExpectSuccess = false;
};

struct Sigma1NoStructEnd : public BadSigma1ParamsBase
{
    static constexpr bool kIncludeStructEnd = false;
};

struct Sigma1WrongTags : public BadSigma1ParamsBase
{
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ProfileTag(0, num); }
};

struct Sigma1TooLongRandom : public BadSigma1ParamsBase
{
    static constexpr size_t kInitiatorRandomLen = 33;
};

struct Sigma1TooShortRandom : public BadSigma1ParamsBase
{
    static constexpr size_t kInitiatorRandomLen = 31;
};

struct Sigma1TooLongDest : public BadSigma1ParamsBase
{
    static constexpr size_t kDestinationIdLen = 33;
};

struct Sigma1TooShortDest : public BadSigma1ParamsBase
{
    static constexpr size_t kDestinationIdLen = 31;
};

struct Sigma1TooLongPubkey : public BadSigma1ParamsBase
{
    static constexpr size_t kInitiatorEphPubKeyLen = 66;
};

struct Sigma1TooShortPubkey : public BadSigma1ParamsBase
{
    static constexpr size_t kInitiatorEphPubKeyLen = 64;
};

struct Sigma1WithResumption : public Sigma1Params
{
    static constexpr size_t kResumptionIdLen       = 16;
    static constexpr size_t kInitiatorResumeMICLen = 16;
};

struct Sigma1TooLongResumptionId : public Sigma1WithResumption
{
    static constexpr size_t kResumptionIdLen = 17;
    static constexpr bool kExpectSuccess     = false;
};

struct Sigma1TooShortResumptionId : public Sigma1WithResumption
{
    static constexpr size_t kResumptionIdLen = 15;
    static constexpr bool kExpectSuccess     = false;
};

struct Sigma1TooLongResumeMIC : public Sigma1WithResumption
{
    static constexpr size_t kResumptionIdLen = 17;
    static constexpr bool kExpectSuccess     = false;
};

struct Sigma1TooShortResumeMIC : public Sigma1WithResumption
{
    static constexpr size_t kInitiatorResumeMICLen = 15;
    static constexpr bool kExpectSuccess           = false;
};

struct Sigma1WithResumptionIdNoResumeMIC : public Sigma1WithResumption
{
    static constexpr size_t kInitiatorResumeMICLen = 0;
    static constexpr bool kExpectSuccess           = false;
};

struct Sigma1WithResumeMICNoResumptionId : public Sigma1WithResumption
{
    static constexpr size_t kResumptionIdLen = 0;
    static constexpr bool kExpectSuccess     = false;
};

struct Sigma1SessionIdMax : public Sigma1Params
{
    static constexpr uint32_t kInitiatorSessionId = UINT16_MAX;
};

struct Sigma1SessionIdTooBig : public BadSigma1ParamsBase
{
    static constexpr uint32_t kInitiatorSessionId = UINT16_MAX + 1;
};

struct Sigma1FutureProofTlvElement : public Sigma1Params
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
};

struct Sigma1FutureProofTlvElementNoStructEnd : public BadSigma1ParamsBase
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
    static constexpr bool kIncludeStructEnd             = false;
};

TEST_F(TestCASESession, Sigma1ParsingTest)
{
    // 1280 bytes must be enough by definition.
    constexpr size_t bufferSize = 1280;
    chip::Platform::ScopedMemoryBuffer<uint8_t> mem;
    EXPECT_TRUE(mem.Calloc(bufferSize));

    TestSigma1Parsing(mem, bufferSize, Sigma1Params);
    TestSigma1Parsing(mem, bufferSize, Sigma1NoStructEnd);
    TestSigma1Parsing(mem, bufferSize, Sigma1WrongTags);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooLongRandom);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooShortRandom);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooLongDest);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooShortDest);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooLongPubkey);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooShortPubkey);
    TestSigma1Parsing(mem, bufferSize, Sigma1WithResumption);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooLongResumptionId);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooShortResumptionId);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooLongResumeMIC);
    TestSigma1Parsing(mem, bufferSize, Sigma1TooShortResumeMIC);
    TestSigma1Parsing(mem, bufferSize, Sigma1WithResumptionIdNoResumeMIC);
    TestSigma1Parsing(mem, bufferSize, Sigma1WithResumeMICNoResumptionId);
    TestSigma1Parsing(mem, bufferSize, Sigma1SessionIdMax);
    TestSigma1Parsing(mem, bufferSize, Sigma1SessionIdTooBig);
    TestSigma1Parsing(mem, bufferSize, Sigma1FutureProofTlvElement);
    TestSigma1Parsing(mem, bufferSize, Sigma1FutureProofTlvElementNoStructEnd);
}

TEST_F(TestCASESession, EncodeSigma1Test)
{
    CASESessionAccess::EncodeSigma1Inputs encodeParams;

    uint8_t random[32];
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(&random[0], sizeof(random)), CHIP_NO_ERROR);
    encodeParams.initiatorRandom    = ByteSpan(random);
    encodeParams.initiatorSessionId = 7315;
    uint8_t destinationId[32]       = { 0xDE, 0xAD };
    encodeParams.destinationId      = ByteSpan(destinationId);

    ReliableMessageProtocolConfig mrpConfig = GetDefaultMRPConfig();
    encodeParams.initiatorSessionParams.SetMRPConfig(mrpConfig);

    {
        System::PacketBufferHandle msg;
        // EncodeSigma1 should fail when there is no public key
        EXPECT_EQ(CHIP_ERROR_INVALID_ARGUMENT, CASESessionAccess::EncodeSigma1(msg, encodeParams));
    }

    Crypto::P256Keypair * ephemeralKey = gDeviceOperationalKeystore.AllocateEphemeralKeypairForCASE();
    ASSERT_NE(ephemeralKey, nullptr);
    EXPECT_EQ(CHIP_NO_ERROR, ephemeralKey->Initialize(ECPKeyTarget::ECDH));
    encodeParams.initiatorEphPubKey = &ephemeralKey->Pubkey();

    {
        System::PacketBufferHandle msg;
        // EncodeSigma1 will Succeed when Public Key is provided
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma1(msg, encodeParams));
    }

    {
        System::PacketBufferHandle msg1;

        // Round Trip Test: Encode Sigma1, Parse it then verify parsed values
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma1(msg1, encodeParams));

        System::PacketBufferTLVReader tlvReader;
        tlvReader.Init(std::move(msg1));

        CASESessionAccess::ParsedSigma1 parsedMessage;

        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::ParseSigma1(tlvReader, parsedMessage));

        // compare parsed values with original values
        EXPECT_TRUE(parsedMessage.initiatorRandom.data_equal(encodeParams.initiatorRandom));
        EXPECT_EQ(parsedMessage.initiatorSessionId, encodeParams.initiatorSessionId);
        EXPECT_TRUE(parsedMessage.destinationId.data_equal(encodeParams.destinationId));
        EXPECT_TRUE(parsedMessage.initiatorEphPubKey.data_equal(
            ByteSpan(encodeParams.initiatorEphPubKey->ConstBytes(), encodeParams.initiatorEphPubKey->Length())));
    }

    {
        // Round Trip Test: Sigma1 with Session Resumption
        // Encode Sigma1 with Resumption, parse it and and verify with original values
        chip::SessionResumptionStorage::ResumptionIdStorage resumptionId;

        EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionId.data(), resumptionId.size()), CHIP_NO_ERROR);
        EXPECT_EQ(chip::Crypto::DRBG_get_bytes(&encodeParams.initiatorResume1MICBuffer[0],
                                               sizeof(encodeParams.initiatorResume1MICBuffer)),
                  CHIP_NO_ERROR);

        encodeParams.resumptionId               = ByteSpan(resumptionId.data(), resumptionId.size());
        encodeParams.initiatorResumeMIC         = ByteSpan(encodeParams.initiatorResume1MICBuffer);
        encodeParams.sessionResumptionRequested = true;

        System::PacketBufferHandle msg2;

        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma1(msg2, encodeParams));

        System::PacketBufferTLVReader tlvReader;
        tlvReader.Init(std::move(msg2));

        CASESessionAccess::ParsedSigma1 parsedMessage;

        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::ParseSigma1(tlvReader, parsedMessage));

        // RoundTrip
        EXPECT_TRUE(parsedMessage.initiatorRandom.data_equal(encodeParams.initiatorRandom));
        EXPECT_EQ(parsedMessage.initiatorSessionId, encodeParams.initiatorSessionId);
        EXPECT_TRUE(parsedMessage.destinationId.data_equal(encodeParams.destinationId));
        EXPECT_TRUE(parsedMessage.initiatorEphPubKey.data_equal(
            ByteSpan(encodeParams.initiatorEphPubKey->ConstBytes(), encodeParams.initiatorEphPubKey->Length())));

        EXPECT_TRUE(parsedMessage.resumptionId.data_equal(encodeParams.resumptionId));
        EXPECT_TRUE(parsedMessage.initiatorResumeMIC.data_equal(encodeParams.initiatorResumeMIC));
        EXPECT_TRUE(parsedMessage.sessionResumptionRequested);
    }
    // Release EphemeralKeyPair
    gDeviceOperationalKeystore.ReleaseEphemeralKeypair(ephemeralKey);
}

constexpr size_t kCaseOverheadForFutureTbeData = 128;

constexpr size_t kMaxMsgR2SignedEncLen =
    TLV::EstimateStructOverhead(kMaxCHIPCertLength,                          // responderNOC
                                kMaxCHIPCertLength,                          // responderICAC
                                kMax_ECDSA_Signature_Length,                 // signature
                                SessionResumptionStorage::kResumptionIdSize, // resumptionID
                                kCaseOverheadForFutureTbeData                // extra bytes for future-proofing
    );

struct Sigma2Params
{
    // Purposefully not using constants like kSigmaParamRandomNumberSize that
    // the code uses, so we have a cross-check.
    static constexpr size_t kResponderRandomLen    = 32;
    static constexpr uint16_t kResponderSessionId  = 0;
    static constexpr size_t kResponderEphPubKeyLen = 65;
    static constexpr size_t kEncrypted2Len =
        CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES + 1; // Needs to be bigger than CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES
    static constexpr uint16_t kFutureProofTlvElement = 77;

    static constexpr uint8_t kResponderRandomTag       = 1;
    static constexpr uint8_t kResponderSessionIdTag    = 2;
    static constexpr uint8_t kResponderEphPubKeyTag    = 3;
    static constexpr uint8_t kEncrypted2Tag            = 4;
    static constexpr uint8_t kFutureProofTlvElementTag = 11;

    static constexpr uint8_t kTestValueResponderRandom    = 1;
    static constexpr uint8_t kTestValueResponderEphPubKey = 2;
    static constexpr uint8_t kTestValueEncrypted2         = 3;

    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ContextTag(num); }

    static constexpr bool kIncludeFutureProofTlvElement = false;

    static constexpr bool kIncludeStructEnd = true;

    static constexpr bool kExpectSuccess = true;
};

template <typename Params>
static CHIP_ERROR EncodeSigma2Helper(MutableByteSpan & buf)
{
    using namespace TLV;

    TLVWriter writer;
    writer.Init(buf);

    TLVType containerType;
    ReturnErrorOnFailure(writer.StartContainer(AnonymousTag(), kTLVType_Structure, containerType));

    uint8_t responderRandom[Params::kResponderRandomLen] = { Params::kTestValueResponderRandom };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResponderRandomTag), ByteSpan(responderRandom)));

    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResponderSessionIdTag), Params::kResponderSessionId));

    uint8_t responderEphPubKey[Params::kResponderEphPubKeyLen] = { Params::kTestValueResponderEphPubKey };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResponderEphPubKeyTag), ByteSpan(responderEphPubKey)));

    uint8_t encrypted2[Params::kEncrypted2Len] = { Params::kTestValueEncrypted2 };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kEncrypted2Tag), ByteSpan(encrypted2)));
    // Future-proofing: Ensure that TLV elements being added to the specification in the future are properly handled.
    if constexpr (Params::kIncludeFutureProofTlvElement)
    {
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kFutureProofTlvElementTag), Params::kFutureProofTlvElement));
    }

    if constexpr (Params::kIncludeStructEnd)
    {
        ReturnErrorOnFailure(writer.EndContainer(containerType));
    }

    buf.reduce_size(writer.GetLengthWritten());
    return CHIP_NO_ERROR;
}

// A macro, so we can tell which test failed based on line number.
#define TestSigma2Parsing(mem, bufferSize, params)                                                                                 \
    do                                                                                                                             \
    {                                                                                                                              \
        MutableByteSpan buf((mem).Get(), (bufferSize));                                                                            \
        EXPECT_EQ(EncodeSigma2Helper<params>(buf), CHIP_NO_ERROR);                                                                 \
                                                                                                                                   \
        TLV::ContiguousBufferTLVReader reader;                                                                                     \
        reader.Init(buf);                                                                                                          \
        CASESessionAccess::ParsedSigma2 parsedSigma2;                                                                              \
                                                                                                                                   \
        EXPECT_EQ(CASESessionAccess::ParseSigma2(reader, parsedSigma2) == CHIP_NO_ERROR, params::kExpectSuccess);                  \
        if (params::kExpectSuccess)                                                                                                \
        {                                                                                                                          \
                                                                                                                                   \
            uint8_t expectedRandom[params::kResponderRandomLen]    = { params::kTestValueResponderRandom };                        \
            uint8_t expectedEphKey[params::kResponderEphPubKeyLen] = { params::kTestValueResponderEphPubKey };                     \
            uint8_t expectedEncrypted2[params::kEncrypted2Len]     = { params::kTestValueEncrypted2 };                             \
                                                                                                                                   \
            EXPECT_TRUE(parsedSigma2.responderRandom.data_equal(ByteSpan(expectedRandom)));                                        \
            EXPECT_EQ(parsedSigma2.responderSessionId, params::kResponderSessionId);                                               \
            EXPECT_TRUE(parsedSigma2.responderEphPubKey.data_equal(ByteSpan(expectedEphKey)));                                     \
            EXPECT_TRUE(ByteSpan(parsedSigma2.msgR2Encrypted.Get(), parsedSigma2.msgR2Encrypted.AllocatedSize())                   \
                            .data_equal(ByteSpan(expectedEncrypted2)));                                                            \
        }                                                                                                                          \
    } while (0)

struct BadSigma2ParamsBase : public Sigma2Params
{
    static constexpr bool kExpectSuccess = false;
};

struct Sigma2NoStructEnd : public BadSigma2ParamsBase
{
    static constexpr bool kIncludeStructEnd = false;
};

struct Sigma2WrongTags : public BadSigma2ParamsBase
{
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ProfileTag(0, num); }
};

struct Sigma2TooLongRandom : public BadSigma2ParamsBase
{
    static constexpr size_t kResponderRandomLen = 33;
};

struct Sigma2TooShortRandom : public BadSigma2ParamsBase
{
    static constexpr size_t kResponderRandomLen = 31;
};

struct Sigma2SessionIdMax : public Sigma2Params
{
    static constexpr uint32_t kResponderSessionId = UINT16_MAX;
};

struct Sigma2SessionIdTooBig : public BadSigma2ParamsBase
{
    static constexpr uint32_t kResponderSessionId = UINT16_MAX + 1;
};
struct Sigma2TooLongPubkey : public BadSigma2ParamsBase
{
    static constexpr size_t kResponderEphPubKeyLen = 66;
};

struct Sigma2TooShortPubkey : public BadSigma2ParamsBase
{
    static constexpr size_t kResponderEphPubKeyLen = 64;
};

struct Sigma2TooLongEncrypted2 : public BadSigma2ParamsBase
{
    static constexpr size_t kEncrypted2Len = kMaxMsgR2SignedEncLen + 1;
};
struct Sigma2TooShortEncrypted2 : public BadSigma2ParamsBase
{
    static constexpr size_t kEncrypted2Len = CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES;
};

struct Sigma2FutureProofTlvElement : public Sigma2Params
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
};

struct Sigma2FutureProofTlvElementNoStructEnd : public BadSigma2ParamsBase
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
    static constexpr bool kIncludeStructEnd             = false;
};

TEST_F(TestCASESession, Sigma2ParsingTest)
{
    // 1280 bytes must be enough by definition.
    constexpr size_t bufferSize = 1280;
    chip::Platform::ScopedMemoryBuffer<uint8_t> mem;
    EXPECT_TRUE(mem.Calloc(bufferSize));

    TestSigma2Parsing(mem, bufferSize, Sigma2Params);
    TestSigma2Parsing(mem, bufferSize, Sigma2NoStructEnd);
    TestSigma2Parsing(mem, bufferSize, Sigma2WrongTags);
    TestSigma2Parsing(mem, bufferSize, Sigma2TooLongRandom);
    TestSigma2Parsing(mem, bufferSize, Sigma2TooShortRandom);
    TestSigma2Parsing(mem, bufferSize, Sigma2SessionIdMax);
    TestSigma2Parsing(mem, bufferSize, Sigma2SessionIdTooBig);
    TestSigma2Parsing(mem, bufferSize, Sigma2TooLongPubkey);
    TestSigma2Parsing(mem, bufferSize, Sigma2TooShortPubkey);
    TestSigma2Parsing(mem, bufferSize, Sigma2TooLongEncrypted2);
    TestSigma2Parsing(mem, bufferSize, Sigma2TooShortEncrypted2);
    TestSigma2Parsing(mem, bufferSize, Sigma2FutureProofTlvElement);
    TestSigma2Parsing(mem, bufferSize, Sigma2FutureProofTlvElementNoStructEnd);
}

TEST_F(TestCASESession, EncodeSigma2Test)
{
    CASESessionAccess::EncodeSigma2Inputs encodeParams;
    constexpr uint8_t kEncrypted2datalen = 100U;

    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(&encodeParams.responderRandom[0], sizeof(encodeParams.responderRandom)), CHIP_NO_ERROR);
    encodeParams.responderSessionId = 7315;

    // Generate Ephemeral Public Key
    Crypto::P256Keypair * ephemeralKey = gDeviceOperationalKeystore.AllocateEphemeralKeypairForCASE();
    ASSERT_NE(ephemeralKey, nullptr);
    EXPECT_EQ(CHIP_NO_ERROR, ephemeralKey->Initialize(ECPKeyTarget::ECDH));
    encodeParams.responderEphPubKey = &ephemeralKey->Pubkey();

    // TBEData2Encrypted
    encodeParams.encrypted2Length = kEncrypted2datalen + CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES;
    encodeParams.msgR2Encrypted.Alloc(encodeParams.encrypted2Length);

    // responder Session Parameters
    ReliableMessageProtocolConfig mrpConfig(System::Clock::Milliseconds32(100), System::Clock::Milliseconds32(200),
                                            System::Clock::Milliseconds16(4000));

    encodeParams.responderSessionParams.SetMRPConfig(mrpConfig);

    {
        System::PacketBufferHandle msg;
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma2(msg, encodeParams));
        // EncodeSigma2 frees msgR2Encrypted after encoding it
        encodeParams.msgR2Encrypted.Alloc(encodeParams.encrypted2Length);
    }

    {
        System::PacketBufferHandle msg;

        // EncodeSigma2 should fail when there is no public key
        encodeParams.responderEphPubKey = nullptr;
        EXPECT_EQ(CHIP_ERROR_INVALID_ARGUMENT, CASESessionAccess::EncodeSigma2(msg, encodeParams));
    }

    encodeParams.responderEphPubKey = &ephemeralKey->Pubkey();

    {
        System::PacketBufferHandle msg;
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma2(msg, encodeParams));
        // EncodeSigma2 frees msgR2Encrypted after encoding it
        encodeParams.msgR2Encrypted.Alloc(encodeParams.encrypted2Length);
    }

    {
        System::PacketBufferHandle msg;
        // EncodeSigma2 should fail when TBEData2Encrypted is not allocated
        encodeParams.msgR2Encrypted.Free();
        EXPECT_EQ(CHIP_ERROR_INCORRECT_STATE, CASESessionAccess::EncodeSigma2(msg, encodeParams));
    }

    encodeParams.msgR2Encrypted.Alloc(encodeParams.encrypted2Length);
    {
        System::PacketBufferHandle msg;
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma2(msg, encodeParams));
        // EncodeSigma2 frees msgR2Encrypted after encoding it
        encodeParams.msgR2Encrypted.Alloc(encodeParams.encrypted2Length);
    }

    {
        System::PacketBufferHandle msg;
        // EncodeSigma2 should fail when the encrypted2Length is not set
        encodeParams.encrypted2Length = 0;
        EXPECT_EQ(CHIP_ERROR_INCORRECT_STATE, CASESessionAccess::EncodeSigma2(msg, encodeParams));
    }
    // Set encrypted2Length again
    encodeParams.encrypted2Length = kEncrypted2datalen + CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES;

    // Round Trip Test: Encode then Parse Sigma2
    {
        System::PacketBufferHandle msg;
        encodeParams.responderSessionParams.SetMRPConfig(mrpConfig);
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma2(msg, encodeParams));

        System::PacketBufferTLVReader tlvReader;
        tlvReader.Init(std::move(msg));
        CASESessionAccess::ParsedSigma2 parsedMessage;

        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::ParseSigma2(tlvReader, parsedMessage));

        // compare parsed values with original values
        EXPECT_TRUE(parsedMessage.responderRandom.data_equal(ByteSpan(encodeParams.responderRandom)));
        EXPECT_EQ(parsedMessage.responderSessionId, encodeParams.responderSessionId);
        EXPECT_TRUE(parsedMessage.responderEphPubKey.data_equal(
            ByteSpan(encodeParams.responderEphPubKey->ConstBytes(), encodeParams.responderEphPubKey->Length())));

        EXPECT_EQ(parsedMessage.responderSessionParams.GetMRPConfig(), mrpConfig);
    }

    // Release EphemeralKeyPair
    gDeviceOperationalKeystore.ReleaseEphemeralKeypair(ephemeralKey);
}

struct Sigma2ResumeParams
{
    // Purposefully not using constants like kSigmaParamRandomNumberSize that
    // the code uses, so we have a cross-check.
    static constexpr size_t kResumptionIdLen         = 16;
    static constexpr size_t kSigma2ResumeMICLen      = 16;
    static constexpr uint16_t kResponderSessionId    = 0;
    static constexpr uint16_t kFutureProofTlvElement = 77;

    static constexpr uint8_t kResumptionIdTag          = 1;
    static constexpr uint8_t kSigma2ResumeMICTag       = 2;
    static constexpr uint8_t kResponderSessionIdTag    = 3;
    static constexpr uint8_t kFutureProofTlvElementTag = 11;

    static constexpr uint8_t kTestValueResumptionId    = 1;
    static constexpr uint8_t kTestValueSigma2ResumeMIC = 2;

    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ContextTag(num); }

    static constexpr bool kIncludeFutureProofTlvElement = false;

    static constexpr bool kIncludeStructEnd = true;

    static constexpr bool kExpectSuccess = true;
};

template <typename Params>
static CHIP_ERROR EncodeSigma2ResumeHelper(MutableByteSpan & buf)
{
    using namespace TLV;

    TLVWriter writer;
    writer.Init(buf);

    TLVType containerType;
    ReturnErrorOnFailure(writer.StartContainer(AnonymousTag(), kTLVType_Structure, containerType));

    uint8_t resumptionId[Params::kResumptionIdLen] = { Params::kTestValueResumptionId };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResumptionIdTag), ByteSpan(resumptionId)));

    uint8_t sigma2ResumeMIC[Params::kSigma2ResumeMICLen] = { Params::kTestValueSigma2ResumeMIC };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kSigma2ResumeMICTag), ByteSpan(sigma2ResumeMIC)));

    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResponderSessionIdTag), Params::kResponderSessionId));

    // Future-proofing: Ensure that TLV elements being added to the specification in the future are properly handled.
    if constexpr (Params::kIncludeFutureProofTlvElement)
    {
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kFutureProofTlvElementTag), Params::kFutureProofTlvElement));
    }

    if constexpr (Params::kIncludeStructEnd)
    {
        ReturnErrorOnFailure(writer.EndContainer(containerType));
    }

    buf.reduce_size(writer.GetLengthWritten());
    return CHIP_NO_ERROR;
}

#define TestSigma2ResumeParsing(mem, bufferSize, params)                                                                           \
    do                                                                                                                             \
    {                                                                                                                              \
        MutableByteSpan buf((mem).Get(), (bufferSize));                                                                            \
        EXPECT_EQ(EncodeSigma2ResumeHelper<params>(buf), CHIP_NO_ERROR);                                                           \
                                                                                                                                   \
        TLV::ContiguousBufferTLVReader reader;                                                                                     \
        reader.Init(buf);                                                                                                          \
        CASESessionAccess::ParsedSigma2Resume parsedSigma2Resume;                                                                  \
                                                                                                                                   \
        EXPECT_EQ(CASESessionAccess::ParseSigma2Resume(reader, parsedSigma2Resume) == CHIP_NO_ERROR, params::kExpectSuccess);      \
        if (params::kExpectSuccess)                                                                                                \
        {                                                                                                                          \
            uint8_t expectedResumptionId[params::kResumptionIdLen]       = { params::kTestValueResumptionId };                     \
            uint8_t expectedSigma2ResumeMIC[params::kSigma2ResumeMICLen] = { params::kTestValueSigma2ResumeMIC };                  \
                                                                                                                                   \
            EXPECT_TRUE(parsedSigma2Resume.resumptionId.data_equal(ByteSpan(expectedResumptionId)));                               \
            EXPECT_TRUE(parsedSigma2Resume.sigma2ResumeMIC.data_equal(ByteSpan(expectedSigma2ResumeMIC)));                         \
            EXPECT_EQ(parsedSigma2Resume.responderSessionId, params::kResponderSessionId);                                         \
        }                                                                                                                          \
    } while (0)

struct BadSigma2ResumeParamsBase : public Sigma2ResumeParams
{
    static constexpr bool kExpectSuccess = false;
};

struct Sigma2ResumeNoStructEnd : public BadSigma2ResumeParamsBase
{
    static constexpr bool kIncludeStructEnd = false;
};

struct Sigma2ResumeWrongTags : public BadSigma2ResumeParamsBase
{
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ProfileTag(0, num); }
};

struct Sigma2ResumeTooLongResumptionID : public BadSigma2ResumeParamsBase
{
    static constexpr size_t kResumptionIdLen = 17;
};

struct Sigma2ResumeTooShortResumptionID : public BadSigma2ResumeParamsBase
{
    static constexpr size_t kResumptionIdLen = 15;
};

struct Sigma2ResumeTooLongResumeMIC : public BadSigma2ResumeParamsBase
{
    static constexpr size_t kSigma2ResumeMICLen = 17;
};

struct Sigma2ResumeTooShortResumeMIC : public BadSigma2ResumeParamsBase
{
    static constexpr size_t kSigma2ResumeMICLen = 15;
};

struct Sigma2ResumeSessionIdMax : public Sigma2ResumeParams
{
    static constexpr uint32_t kResponderSessionId = UINT16_MAX;
};

struct Sigma2ResumeSessionIdTooBig : public BadSigma2ResumeParamsBase
{
    static constexpr uint32_t kResponderSessionId = UINT16_MAX + 1;
};

struct Sigma2ResumeFutureProofTlvElement : public Sigma2ResumeParams
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
};

struct Sigma2ResumeFutureProofTlvElementNoStructEnd : public BadSigma2ResumeParamsBase
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
    static constexpr bool kIncludeStructEnd             = false;
};

TEST_F(TestCASESession, ParseSigma2Resume)
{
    // 1280 bytes must be enough by definition.
    constexpr size_t bufferSize = 1280;
    chip::Platform::ScopedMemoryBuffer<uint8_t> mem;
    EXPECT_TRUE(mem.Calloc(bufferSize));

    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeParams);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeNoStructEnd);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeWrongTags);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeTooLongResumptionID);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeTooShortResumptionID);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeTooLongResumeMIC);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeTooShortResumeMIC);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeSessionIdMax);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeSessionIdTooBig);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeFutureProofTlvElement);
    TestSigma2ResumeParsing(mem, bufferSize, Sigma2ResumeFutureProofTlvElementNoStructEnd);
}

TEST_F(TestCASESession, EncodeSigma2ResumeTest)
{
    CASESessionAccess::EncodeSigma2ResumeInputs encodeParams;

    // Set ResumptionID
    SessionResumptionStorage::ResumptionIdStorage resumptionId;
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionId.data(), resumptionId.size()), CHIP_NO_ERROR);
    encodeParams.resumptionId = ByteSpan(resumptionId.data(), resumptionId.size());

    // Set Sigma2ResumeMIC
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(&encodeParams.sigma2ResumeMICBuffer[0], sizeof(encodeParams.sigma2ResumeMICBuffer)),
              CHIP_NO_ERROR);

    // Set Responder Session ID
    encodeParams.responderSessionId = 7315;

    // Set responder MRP Parameters
    ReliableMessageProtocolConfig mrpConfig(System::Clock::Milliseconds32(100), System::Clock::Milliseconds32(200),
                                            System::Clock::Milliseconds16(4000));
    encodeParams.responderSessionParams.SetMRPConfig(mrpConfig);

    {
        System::PacketBufferHandle msg;
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma2Resume(msg, encodeParams));
    }

    // Round Trip Test: Encode Parse Sigma2Resume
    {
        System::PacketBufferHandle msg;
        encodeParams.responderSessionParams.SetMRPConfig(mrpConfig);
        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::EncodeSigma2Resume(msg, encodeParams));

        System::PacketBufferTLVReader tlvReader;
        tlvReader.Init(std::move(msg));
        CASESessionAccess::ParsedSigma2Resume parsedMessage;

        EXPECT_EQ(CHIP_NO_ERROR, CASESessionAccess::ParseSigma2Resume(tlvReader, parsedMessage));

        // compare parsed values with original values
        EXPECT_TRUE(parsedMessage.resumptionId.data_equal(encodeParams.resumptionId));
        EXPECT_TRUE(parsedMessage.sigma2ResumeMIC.data_equal(encodeParams.sigma2ResumeMIC));
        EXPECT_EQ(parsedMessage.responderSessionId, encodeParams.responderSessionId);
        EXPECT_EQ(parsedMessage.responderSessionParams.GetMRPConfig(), mrpConfig);
    }
}

struct SessionResumptionTestStorage : SessionResumptionStorage
{
    SessionResumptionTestStorage(CHIP_ERROR findMethodReturnCode, ScopedNodeId peerNodeId, ResumptionIdStorage * resumptionId,
                                 Crypto::P256ECDHDerivedSecret * sharedSecret) :
        mFindMethodReturnCode(findMethodReturnCode),
        mPeerNodeId(peerNodeId), mResumptionId(resumptionId), mSharedSecret(sharedSecret)
    {}
    SessionResumptionTestStorage(CHIP_ERROR findMethodReturnCode) : mFindMethodReturnCode(findMethodReturnCode) {}
    CHIP_ERROR FindByScopedNodeId(const ScopedNodeId & node, ResumptionIdStorage & resumptionId,
                                  Crypto::P256ECDHDerivedSecret & sharedSecret, CATValues & peerCATs) override
    {
        if (mResumptionId != nullptr)
        {
            memcpy(resumptionId.data(), mResumptionId->data(), mResumptionId->size());
        }
        if (mSharedSecret != nullptr)
        {
            memcpy(sharedSecret.Bytes(), mSharedSecret->Bytes(), mSharedSecret->Length());
            EXPECT_SUCCESS(sharedSecret.SetLength(mSharedSecret->Length()));
        }
        peerCATs = CATValues{};
        return mFindMethodReturnCode;
    }
    CHIP_ERROR FindByResumptionId(ConstResumptionIdView resumptionId, ScopedNodeId & node,
                                  Crypto::P256ECDHDerivedSecret & sharedSecret, CATValues & peerCATs) override
    {
        node = mPeerNodeId;
        if (mSharedSecret != nullptr)
        {
            memcpy(sharedSecret.Bytes(), mSharedSecret->Bytes(), mSharedSecret->Length());
            EXPECT_SUCCESS(sharedSecret.SetLength(mSharedSecret->Length()));
        }
        peerCATs = CATValues{};
        return mFindMethodReturnCode;
    }
    CHIP_ERROR Save(const ScopedNodeId & node, ConstResumptionIdView resumptionId,
                    const Crypto::P256ECDHDerivedSecret & sharedSecret, const CATValues & peerCATs) override
    {
        mSaveCount++;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR DeleteAll(const FabricIndex fabricIndex) override { return CHIP_NO_ERROR; }
    CHIP_ERROR mFindMethodReturnCode;
    uint32_t mSaveCount = 0;
    ScopedNodeId mPeerNodeId;
    ResumptionIdStorage * mResumptionId           = nullptr;
    Crypto::P256ECDHDerivedSecret * mSharedSecret = nullptr;
};

TEST_F(TestCASESession, SessionResumptionStorage)
{
    // Test the SessionResumptionStorage external interface.
    //
    // Our build should accept any storage delegate injected that implements
    // this.  And if our delegate provides usable session resumption
    // information, session resumption should succeed.  In the case that the
    // delegate cannot provide the information needed for session resumption, or
    // if the peers have mismatched session resumption information, we should
    // fall back to CASE.

    TestCASESecurePairingDelegate delegateCommissioner;
    chip::SessionResumptionStorage::ResumptionIdStorage resumptionIdA;
    chip::SessionResumptionStorage::ResumptionIdStorage resumptionIdB;
    chip::Crypto::P256ECDHDerivedSecret sharedSecretA;
    chip::Crypto::P256ECDHDerivedSecret sharedSecretB;

    // Create our fabric-scoped node IDs.
    const FabricInfo * fabricInfo = gCommissionerFabrics.FindFabricWithIndex(gCommissionerFabricIndex);
    ASSERT_NE(fabricInfo, nullptr);
    ScopedNodeId initiator = fabricInfo->GetScopedNodeIdForNode(Node01_02);
    ScopedNodeId responder = fabricInfo->GetScopedNodeIdForNode(Node01_01);

    // Generate a resumption IDs.
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionIdA.data(), resumptionIdA.size()), CHIP_NO_ERROR);
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionIdB.data(), resumptionIdB.size()), CHIP_NO_ERROR);

    // Generate a shared secrets.
    EXPECT_SUCCESS(sharedSecretA.SetLength(sharedSecretA.Capacity()));
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(sharedSecretA.Bytes(), sharedSecretA.Length()), CHIP_NO_ERROR);
    EXPECT_SUCCESS(sharedSecretB.SetLength(sharedSecretB.Capacity()));
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(sharedSecretB.Bytes(), sharedSecretB.Length()), CHIP_NO_ERROR);

    struct
    {
        SessionResumptionTestStorage initiatorStorage;
        SessionResumptionTestStorage responderStorage;
        uint32_t expectedSentMessageCount;
    } testVectors[] = {
        // Both peers have a matching session resumption record.
        // This should succeed.
        {
            .initiatorStorage = SessionResumptionTestStorage(CHIP_NO_ERROR, responder, &resumptionIdA, &sharedSecretA),
            .responderStorage = SessionResumptionTestStorage(CHIP_NO_ERROR, initiator, &resumptionIdA, &sharedSecretA),
            .expectedSentMessageCount =
                sTestCaseResumptionMessageCount, // we expect this number of sent messages with successful session resumption
        },
        // Peers have mismatched session resumption records.
        // This should succeed with fall back to CASE.
        {
            .initiatorStorage         = SessionResumptionTestStorage(CHIP_NO_ERROR, responder, &resumptionIdA, &sharedSecretA),
            .responderStorage         = SessionResumptionTestStorage(CHIP_ERROR_KEY_NOT_FOUND),
            .expectedSentMessageCount = sTestCaseMessageCount, // we expect this number of sent message when we fall back to CASE
        },
        // Peers both have record of the same resumption ID, but a different shared secret.
        // This should succeed with fall back to CASE.
        {
            .initiatorStorage         = SessionResumptionTestStorage(CHIP_NO_ERROR, responder, &resumptionIdA, &sharedSecretA),
            .responderStorage         = SessionResumptionTestStorage(CHIP_NO_ERROR, initiator, &resumptionIdA, &sharedSecretB),
            .expectedSentMessageCount = sTestCaseMessageCount, // we expect this number of sent message when we fall back to CASE
        },
        // Neither peer has a session resumption record.
        // This should succeed - no attempt at session resumption will be made.
        {
            .initiatorStorage = SessionResumptionTestStorage(CHIP_ERROR_KEY_NOT_FOUND),
            .responderStorage = SessionResumptionTestStorage(CHIP_ERROR_KEY_NOT_FOUND),
            .expectedSentMessageCount =
                sTestCaseMessageCount, // we expect this number of sent messages if we do not attempt session resumption
        },
    };

    ReliableMessageProtocolConfig commissionerMrpConfig(System::Clock::Milliseconds32(5000), System::Clock::Milliseconds32(300),
                                                        System::Clock::Milliseconds16(4000));

    auto & loopback = GetLoopback();
    for (size_t i = 0; i < sizeof(testVectors) / sizeof(testVectors[0]); ++i)
    {
        auto * pairingCommissioner = chip::Platform::New<CASESession>();
        pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);
        loopback.mSentMessageCount = 0;
        CheckResponderMRPConfigOnSigma2Messages checkResponderMRPConfig(GetExchangeManager(), commissionerMrpConfig);
        loopback.SetLoopbackTransportDelegate(&checkResponderMRPConfig);
        EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                               &testVectors[i].responderStorage, nullptr,
                                                               &gDeviceGroupDataProvider),
                  CHIP_NO_ERROR);
        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner);
        auto establishmentReturnVal           = pairingCommissioner->EstablishSession(
            GetSecureSessionManager(), &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
            contextCommissioner, &testVectors[i].initiatorStorage, nullptr, &delegateCommissioner,
            MakeOptional(commissionerMrpConfig));
        ServiceEvents();
        loopback.SetLoopbackTransportDelegate(nullptr);
        EXPECT_EQ(establishmentReturnVal, CHIP_NO_ERROR);
        EXPECT_EQ(checkResponderMRPConfig.mNumSigma2Messages, i == 0 ? 0u : 1u);
        EXPECT_EQ(checkResponderMRPConfig.mNumSigma2ResumeMessages, i == 0 ? 1u : 0u);
        EXPECT_EQ(loopback.mSentMessageCount, testVectors[i].expectedSentMessageCount);
        EXPECT_EQ(delegateCommissioner.mNumPairingComplete, i + 1);
        SessionHolder & holder = delegateCommissioner.GetSessionHolder();
        EXPECT_TRUE(bool(holder));
        EXPECT_EQ(holder->GetPeer(), fabricInfo->GetScopedNodeIdForNode(Node01_01));
        chip::Platform::Delete(pairingCommissioner);
        gPairingServer.Shutdown();
    }
}

TEST_F(TestCASESession, Sigma3StatusReportSendFailureFailsResponderWithoutSavingResumption)
{
    TemporarySessionManager sessionManager(*this);

    TestCASESecurePairingDelegate delegateAccessory;
    TestCASESecurePairingDelegate delegateCommissioner;
    SessionResumptionTestStorage responderStorage(CHIP_ERROR_KEY_NOT_FOUND);
    CASESession pairingAccessory;
    CASESession pairingCommissioner;

    pairingAccessory.SetGroupDataProvider(&gDeviceGroupDataProvider);
    pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, &responderStorage, nullptr,
                                                              &delegateAccessory, ScopedNodeId(),
                                                              Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);

    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;

    FailTheFirstStatusReportSend failTheFirstStatusReportSend(loopback);
    loopback.SetLoopbackTransportDelegate(&failTheFirstStatusReportSend);

    EXPECT_EQ(pairingCommissioner.EstablishSession(
                  sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                  nullptr, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_TRUE(failTheFirstStatusReportSend.IsArmed());
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_EQ(responderStorage.mSaveCount, 0u);

    loopback.SetLoopbackTransportDelegate(nullptr);
    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;

    pairingCommissioner.Clear();
    ServiceEvents();

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1),
              CHIP_NO_ERROR);

    GetExchangeManager().CloseAllContextsForDelegate(nullptr);
}

TEST_F(TestCASESession, Sigma2ResumeStatusReportSendFailureFailsInitiatorWithoutSavingResumption)
{
    TemporarySessionManager sessionManager(*this);

    const FabricInfo * fabricInfo = gCommissionerFabrics.FindFabricWithIndex(gCommissionerFabricIndex);
    ASSERT_NE(fabricInfo, nullptr);
    ScopedNodeId initiator = fabricInfo->GetScopedNodeIdForNode(Node01_02);
    ScopedNodeId responder = fabricInfo->GetScopedNodeIdForNode(Node01_01);

    chip::SessionResumptionStorage::ResumptionIdStorage resumptionId;
    chip::Crypto::P256ECDHDerivedSecret sharedSecret;
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionId.data(), resumptionId.size()), CHIP_NO_ERROR);
    EXPECT_SUCCESS(sharedSecret.SetLength(sharedSecret.Capacity()));
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(sharedSecret.Bytes(), sharedSecret.Length()), CHIP_NO_ERROR);

    SessionResumptionTestStorage initiatorStorage(CHIP_NO_ERROR, responder, &resumptionId, &sharedSecret);
    SessionResumptionTestStorage responderStorage(CHIP_NO_ERROR, initiator, &resumptionId, &sharedSecret);

    TestCASESecurePairingDelegate delegateAccessory;
    TestCASESecurePairingDelegate delegateCommissioner;
    CASESession pairingAccessory;
    CASESession pairingCommissioner;

    pairingAccessory.SetGroupDataProvider(&gDeviceGroupDataProvider);
    pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, &responderStorage, nullptr,
                                                              &delegateAccessory, ScopedNodeId(),
                                                              Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);

    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;

    FailTheFirstStatusReportSend failTheFirstStatusReportSend(loopback);
    loopback.SetLoopbackTransportDelegate(&failTheFirstStatusReportSend);

    EXPECT_EQ(pairingCommissioner.EstablishSession(
                  sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                  &initiatorStorage, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_TRUE(failTheFirstStatusReportSend.IsArmed());
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
    EXPECT_EQ(initiatorStorage.mSaveCount, 0u);

    loopback.SetLoopbackTransportDelegate(nullptr);
    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;

    pairingAccessory.Clear();
    ServiceEvents();

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    EXPECT_EQ(responderStorage.mSaveCount, 0u);

    EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1),
              CHIP_NO_ERROR);

    GetExchangeManager().CloseAllContextsForDelegate(nullptr);
}

#if CHIP_WITH_NLFAULTINJECTION
TEST_F(TestCASESession, FaultInjectedSigma2ResumeMICCorruptionSurfacesCaseSpecificCode)
{
    TestCASESecurePairingDelegate delegateCommissioner;

    chip::SessionResumptionStorage::ResumptionIdStorage resumptionId;
    chip::Crypto::P256ECDHDerivedSecret sharedSecret;

    const FabricInfo * fabricInfo = gCommissionerFabrics.FindFabricWithIndex(gCommissionerFabricIndex);
    ASSERT_NE(fabricInfo, nullptr);
    ScopedNodeId initiator = fabricInfo->GetScopedNodeIdForNode(Node01_02);
    ScopedNodeId responder = fabricInfo->GetScopedNodeIdForNode(Node01_01);

    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionId.data(), resumptionId.size()), CHIP_NO_ERROR);
    EXPECT_SUCCESS(sharedSecret.SetLength(sharedSecret.Capacity()));
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(sharedSecret.Bytes(), sharedSecret.Length()), CHIP_NO_ERROR);

    SessionResumptionTestStorage initiatorStorage(CHIP_NO_ERROR, responder, &resumptionId, &sharedSecret);
    SessionResumptionTestStorage responderStorage(CHIP_NO_ERROR, initiator, &resumptionId, &sharedSecret);

    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASECorruptSigma2ResumeMIC, 0, 1),
              kFaultInjectionSuccessCode);

    auto * pairingCommissioner = chip::Platform::New<CASESession>();
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           &responderStorage, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner);
    EXPECT_EQ(pairingCommissioner->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                    &initiatorStorage, nullptr, &delegateCommissioner,
                                                    Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateCommissioner.mNumResumeMicMismatch, 1u);
    EXPECT_EQ(delegateCommissioner.mLastError, CHIP_ERROR_CASE_RESUME_MIC_MISMATCH);
    EXPECT_EQ(responderStorage.mSaveCount, 0u);

    chip::Platform::Delete(pairingCommissioner);
    gPairingServer.Shutdown();
}

TEST_F(TestCASESession, FaultInjectedResumeMICDecryptPassesNonAuthenticationErrorThrough)
{
    // An AES-CCM failure in the Sigma2Resume MIC check that isn't an authentication failure keeps its own code
    // instead of becoming CHIP_ERROR_CASE_RESUME_MIC_MISMATCH.
    TestCASESecurePairingDelegate delegateCommissioner;

    chip::SessionResumptionStorage::ResumptionIdStorage resumptionId;
    chip::Crypto::P256ECDHDerivedSecret sharedSecret;

    const FabricInfo * fabricInfo = gCommissionerFabrics.FindFabricWithIndex(gCommissionerFabricIndex);
    ASSERT_NE(fabricInfo, nullptr);
    ScopedNodeId initiator = fabricInfo->GetScopedNodeIdForNode(Node01_02);
    ScopedNodeId responder = fabricInfo->GetScopedNodeIdForNode(Node01_01);

    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(resumptionId.data(), resumptionId.size()), CHIP_NO_ERROR);
    EXPECT_SUCCESS(sharedSecret.SetLength(sharedSecret.Capacity()));
    EXPECT_EQ(chip::Crypto::DRBG_get_bytes(sharedSecret.Bytes(), sharedSecret.Length()), CHIP_NO_ERROR);

    SessionResumptionTestStorage initiatorStorage(CHIP_NO_ERROR, responder, &resumptionId, &sharedSecret);
    SessionResumptionTestStorage responderStorage(CHIP_NO_ERROR, initiator, &resumptionId, &sharedSecret);

    // The responder checks the initiator's resume MIC first; skip that check so the fault hits the initiator's
    // check of the Sigma2Resume MIC.
    EXPECT_EQ(FaultInjection::GetManager().FailAtFault(FaultInjection::kFault_CASEResumeMICDecryptNoMemory, 1, 1),
              kFaultInjectionSuccessCode);

    auto * pairingCommissioner = chip::Platform::New<CASESession>();
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           &responderStorage, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner);
    EXPECT_EQ(pairingCommissioner->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                    &initiatorStorage, nullptr, &delegateCommissioner,
                                                    Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateCommissioner.mNumResumeMicMismatch, 0u);
    EXPECT_EQ(delegateCommissioner.mLastError, CHIP_ERROR_NO_MEMORY);
    EXPECT_EQ(responderStorage.mSaveCount, 0u);

    chip::Platform::Delete(pairingCommissioner);
    gPairingServer.Shutdown();
}
#endif // CHIP_WITH_NLFAULTINJECTION

TEST_F_FROM_FIXTURE(TestCASESession, SigmaErrorMapping)
{
    EXPECT_EQ(CASESession::MapDecryptError(CHIP_ERROR_INTERNAL), CHIP_ERROR_CASE_SIGMA_DECRYPT_FAILURE);
    EXPECT_EQ(CASESession::MapDecryptError(CHIP_ERROR_NO_MEMORY), CHIP_ERROR_NO_MEMORY);
    EXPECT_EQ(CASESession::MapDecryptError(CHIP_ERROR_INVALID_ARGUMENT), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(CASESession::MapDecryptError(CHIP_ERROR_BUFFER_TOO_SMALL), CHIP_ERROR_BUFFER_TOO_SMALL);

    EXPECT_EQ(CASESession::MapSignatureError(CHIP_ERROR_INVALID_SIGNATURE), CHIP_ERROR_CASE_SIGNATURE_MISMATCH);
    EXPECT_EQ(CASESession::MapSignatureError(CHIP_ERROR_NO_MEMORY), CHIP_ERROR_NO_MEMORY);
    EXPECT_EQ(CASESession::MapSignatureError(CHIP_ERROR_INTERNAL), CHIP_ERROR_INTERNAL);
}

#if CONFIG_BUILD_FOR_HOST_UNIT_TEST
TEST_F_FROM_FIXTURE(TestCASESession, SimulateUpdateNOCInvalidatePendingEstablishment)
{
    TemporarySessionManager sessionManager(*this);
    TestCASESecurePairingDelegate delegateCommissioner;
    CASESession pairingCommissioner;
    pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

    TestCASESecurePairingDelegate delegateAccessory;
    CASESession pairingAccessory;

    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                            &pairingAccessory),
              CHIP_NO_ERROR);

    // In order for all the test iterations below, we need to stop the CASE sigma handshake in the middle such
    // that the CASE session is in the process of being established.
    pairingCommissioner.SetStopSigmaHandshakeAt(MakeOptional(CASESession::State::kSentSigma1));

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);

    pairingAccessory.SetGroupDataProvider(&gDeviceGroupDataProvider);
    EXPECT_EQ(pairingAccessory.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr, &delegateAccessory,
                                                              ScopedNodeId(), Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);

    gDeviceFabrics.SendUpdateFabricNotificationForTest(gDeviceFabricIndex);
    ServiceEvents();
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);

    EXPECT_EQ(pairingCommissioner.EstablishSession(
                  sessionManager, &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                  nullptr, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    // At this point the CASESession is in the process of establishing. Confirm that there are no errors and there are session
    // has not been established.
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);

    // Simulating an update to the Fabric NOC for gCommissionerFabrics fabric table.
    // Confirm that CASESession on commisioner side has reported an error.
    gCommissionerFabrics.SendUpdateFabricNotificationForTest(gCommissionerFabricIndex);
    ServiceEvents();
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);

    // Simulating an update to the Fabric NOC for gDeviceFabrics fabric table.
    // Confirm that CASESession on accessory side has reported an error.
    gDeviceFabrics.SendUpdateFabricNotificationForTest(gDeviceFabricIndex);
    ServiceEvents();
    EXPECT_EQ(delegateAccessory.mNumPairingErrors, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);

    // Sanity check that pairing did not complete.
    EXPECT_EQ(delegateAccessory.mNumPairingComplete, 0u);
    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
}
#endif // CONFIG_BUILD_FOR_HOST_UNIT_TEST

class ExpectErrorExchangeDelegate : public ExchangeDelegate
{
public:
    ExpectErrorExchangeDelegate(uint16_t expectedProtocolCode) : mExpectedProtocolCode(expectedProtocolCode) {}

private:
    CHIP_ERROR OnMessageReceived(ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && buf) override
    {
        using namespace SecureChannel;

        EXPECT_TRUE(payloadHeader.HasMessageType(MsgType::StatusReport));

        SecureChannel::StatusReport statusReport;
        EXPECT_EQ(statusReport.Parse(std::move(buf)), CHIP_NO_ERROR);

        EXPECT_EQ(statusReport.GetProtocolId(), SecureChannel::Id);
        EXPECT_EQ(statusReport.GetGeneralCode(), GeneralStatusCode::kFailure);
        EXPECT_EQ(statusReport.GetProtocolCode(), mExpectedProtocolCode);

        // The failure StatusReport remains reliable, but the rejected Sigma1's MRP parameters must not govern its retransmission.
        EXPECT_TRUE(payloadHeader.NeedsAck());
        size_t numResponderRetransmissions = 0;
        ec->GetExchangeMgr()->GetReliableMessageMgr()->EnumerateRetransTable([&](ReliableMessageMgr::RetransTableEntry * entry) {
            if (!entry->ec->IsInitiator())
            {
                numResponderRetransmissions++;
                EXPECT_EQ(entry->ec->GetSessionHandle()->GetRemoteMRPConfig(), GetDefaultMRPConfig());
            }
            return Loop::Continue;
        });
        EXPECT_EQ(numResponderRetransmissions, 1u);
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(ExchangeContext * ec) override {}

    Messaging::ExchangeMessageDispatch & GetMessageDispatch() override { return SessionEstablishmentExchangeDispatch::Instance(); }

    uint16_t mExpectedProtocolCode;
};

TEST_F(TestCASESession, Sigma1BadDestinationIdTest)
{
    using SecureChannel::MsgType;

    SessionManager & sessionManager = GetSecureSessionManager();

    constexpr size_t bufferSize     = 600;
    System::PacketBufferHandle data = chip::System::PacketBufferHandle::New(bufferSize);
    ASSERT_FALSE(data.IsNull());

    MutableByteSpan buf(data->Start(), data->AvailableDataLength());
    // This uses a bogus destination id that is not going to match anything in practice.
    EXPECT_EQ(EncodeSigma1Helper<Sigma1Params>(buf), CHIP_NO_ERROR);
    data->SetDataLength(static_cast<uint16_t>(buf.size()));

    Optional<SessionHandle> session = sessionManager.CreateUnauthenticatedSession(GetAliceAddress(), GetDefaultMRPConfig());
    EXPECT_TRUE(session.HasValue());

    TestCASESecurePairingDelegate caseDelegate;
    CASESession caseSession;
    caseSession.SetGroupDataProvider(&gDeviceGroupDataProvider);
    EXPECT_EQ(caseSession.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr, &caseDelegate,
                                                         ScopedNodeId(), NullOptional),
              CHIP_NO_ERROR);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(MsgType::CASE_Sigma1, &caseSession), CHIP_NO_ERROR);

    ExpectErrorExchangeDelegate delegate(SecureChannel::kProtocolCodeNoSharedRoot);
    ExchangeContext * exchange = GetExchangeManager().NewContext(session.Value(), &delegate);
    ASSERT_NE(exchange, nullptr);

    EXPECT_SUCCESS(exchange->SendMessage(MsgType::CASE_Sigma1, std::move(data), SendMessageFlags::kExpectResponse));

    ServiceEvents();

    EXPECT_EQ(caseDelegate.mNumPairingErrors, 1u);
    EXPECT_EQ(caseDelegate.mNumPairingComplete, 0u);

    EXPECT_SUCCESS(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(MsgType::CASE_Sigma1));
    caseSession.Clear();
}

TEST_F(TestCASESession, RejectedSigma1WithLargeMRPIntervalsUsesDefaultConfig)
{
    using SecureChannel::MsgType;

    SessionManager & sessionManager = GetSecureSessionManager();

    uint8_t initiatorRandom[Crypto::kSHA256_Hash_Length] = { 1 };
    uint8_t destinationId[Crypto::kSHA256_Hash_Length]   = { 2 };
    Crypto::P256Keypair ephemeralKey;
    ASSERT_SUCCESS(ephemeralKey.Initialize(Crypto::ECPKeyTarget::ECDH));

    CASESessionAccess::EncodeSigma1Inputs encodeParams;
    encodeParams.initiatorRandom    = ByteSpan(initiatorRandom);
    encodeParams.initiatorSessionId = 0;
    encodeParams.destinationId      = ByteSpan(destinationId);
    encodeParams.initiatorEphPubKey = &ephemeralKey.Pubkey();
    const auto defaultMRPConfig     = GetDefaultMRPConfig();
    const auto largeIntervalMRPConfig =
        ReliableMessageProtocolConfig(System::Clock::Milliseconds32(UINT32_MAX), System::Clock::Milliseconds32(UINT32_MAX),
                                      defaultMRPConfig.mActiveThresholdTime);
    encodeParams.initiatorSessionParams.SetMRPConfig(largeIntervalMRPConfig);

    System::PacketBufferHandle data;
    ASSERT_SUCCESS(CASESessionAccess::EncodeSigma1(data, encodeParams));

    Optional<SessionHandle> session = sessionManager.CreateUnauthenticatedSession(GetAliceAddress(), GetDefaultMRPConfig());
    EXPECT_TRUE(session.HasValue());

    TestCASESecurePairingDelegate caseDelegate;
    CASESession caseSession;
    caseSession.SetGroupDataProvider(&gDeviceGroupDataProvider);
    EXPECT_EQ(caseSession.PrepareForSessionEstablishment(sessionManager, &gDeviceFabrics, nullptr, nullptr, &caseDelegate,
                                                         ScopedNodeId(), NullOptional),
              CHIP_NO_ERROR);

    EXPECT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(MsgType::CASE_Sigma1, &caseSession), CHIP_NO_ERROR);

    ExpectErrorExchangeDelegate delegate(SecureChannel::kProtocolCodeNoSharedRoot);
    ExchangeContext * exchange = GetExchangeManager().NewContext(session.Value(), &delegate);
    ASSERT_NE(exchange, nullptr);

    EXPECT_SUCCESS(exchange->SendMessage(MsgType::CASE_Sigma1, std::move(data), SendMessageFlags::kExpectResponse));

    ServiceEvents();

    EXPECT_EQ(caseDelegate.mNumPairingErrors, 1u);
    EXPECT_EQ(caseDelegate.mNumPairingComplete, 0u);

    EXPECT_SUCCESS(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(MsgType::CASE_Sigma1));
    caseSession.Clear();
}

struct Sigma2TBEDataParams
{
    // Purposefully not using constants like kSigmaParamRandomNumberSize that
    // the code uses, so we have a cross-check.
    static constexpr size_t kResponderNOCLen         = 400;
    static constexpr size_t kResponderICACLen        = 400;
    static constexpr size_t kSignatureLen            = 64;
    static constexpr size_t kResumptionIdLen         = 16;
    static constexpr uint16_t kFutureProofTlvElement = 77;

    static constexpr uint8_t kResponderNOCTag          = 1;
    static constexpr uint8_t kResponderICACTag         = 2;
    static constexpr uint8_t kSignatureTag             = 3;
    static constexpr uint8_t kResumptionIdTag          = 4;
    static constexpr uint8_t kFutureProofTlvElementTag = 11;

    static constexpr uint8_t kTestValueResponderNOC  = 1;
    static constexpr uint8_t kTestValueResponderICAC = 2;
    static constexpr uint8_t kTestValueSignature     = 3;
    static constexpr uint8_t kTestValueResumptionId  = 4;

    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ContextTag(num); }

    static constexpr bool kIncludeFutureProofTlvElement = false;

    static constexpr bool kIncludeStructEnd = true;

    static constexpr bool kExpectSuccess = true;
};

template <typename Params>
static CHIP_ERROR EncodeSigma2TBEDataHelper(MutableByteSpan & buf)
{
    using namespace TLV;

    TLVWriter writer;
    writer.Init(buf);

    TLVType containerType;
    ReturnErrorOnFailure(writer.StartContainer(AnonymousTag(), kTLVType_Structure, containerType));
    uint8_t responderNOC[Params::kResponderNOCLen] = { Params::kTestValueResponderNOC };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResponderNOCTag), ByteSpan(responderNOC)));

    uint8_t responderICAC[Params::kResponderICACLen] = { Params::kTestValueResponderICAC };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResponderICACTag), ByteSpan(responderICAC)));

    uint8_t signature[Params::kSignatureLen] = { Params::kTestValueSignature };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kSignatureTag), ByteSpan(signature)));

    uint8_t resumptionId[Params::kResumptionIdLen] = { Params::kTestValueResumptionId };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kResumptionIdTag), ByteSpan(resumptionId)));

    // Future-proofing: Ensure that TLV elements being added to the specification in the future are properly handled.
    if constexpr (Params::kIncludeFutureProofTlvElement)
    {
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kFutureProofTlvElementTag), Params::kFutureProofTlvElement));
    }

    if constexpr (Params::kIncludeStructEnd)
    {
        ReturnErrorOnFailure(writer.EndContainer(containerType));
    }

    buf.reduce_size(writer.GetLengthWritten());
    return CHIP_NO_ERROR;
}

// A macro, so we can tell which test failed based on line number.
#define TestSigma2TBEParsing(mem, bufferSize, params)                                                                              \
    do                                                                                                                             \
    {                                                                                                                              \
        MutableByteSpan buf((mem).Get(), (bufferSize));                                                                            \
        EXPECT_EQ(EncodeSigma2TBEDataHelper<params>(buf), CHIP_NO_ERROR);                                                          \
                                                                                                                                   \
        TLV::ContiguousBufferTLVReader reader;                                                                                     \
        reader.Init(buf);                                                                                                          \
        CASESessionAccess::ParsedSigma2TBEData parsedSigma2TBEData;                                                                \
                                                                                                                                   \
        EXPECT_EQ(CASESessionAccess::ParseSigma2TBEData(reader, parsedSigma2TBEData) == CHIP_NO_ERROR, params::kExpectSuccess);    \
        if (params::kExpectSuccess)                                                                                                \
        {                                                                                                                          \
            uint8_t expectedNOC[params::kResponderNOCLen]          = { params::kTestValueResponderNOC };                           \
            uint8_t expectedICAC[params::kResponderICACLen]        = { params::kTestValueResponderICAC };                          \
            uint8_t expectedSignature[params::kSignatureLen]       = { params::kTestValueSignature };                              \
            uint8_t expectedResumptionId[params::kResumptionIdLen] = { params::kTestValueResumptionId };                           \
                                                                                                                                   \
            EXPECT_TRUE(parsedSigma2TBEData.responderNOC.data_equal(ByteSpan(expectedNOC)));                                       \
            EXPECT_TRUE(parsedSigma2TBEData.responderICAC.data_equal(ByteSpan(expectedICAC)));                                     \
            EXPECT_TRUE(ByteSpan(parsedSigma2TBEData.tbsData2Signature.Bytes(), parsedSigma2TBEData.tbsData2Signature.Length())    \
                            .data_equal(ByteSpan(expectedSignature)));                                                             \
            EXPECT_TRUE(parsedSigma2TBEData.resumptionId.data_equal(ByteSpan(expectedResumptionId)));                              \
        }                                                                                                                          \
    } while (0)

struct BadSigma2TBEParamsBase : public Sigma2TBEDataParams
{
    static constexpr bool kExpectSuccess = false;
};

struct Sigma2TBENoStructEnd : public BadSigma2TBEParamsBase
{
    static constexpr bool kIncludeStructEnd = false;
};

struct Sigma2TBEWrongTags : public BadSigma2TBEParamsBase
{
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ProfileTag(0, num); }
};

struct Sigma2TBETooLongNOC : public BadSigma2TBEParamsBase
{
    static constexpr size_t kResponderNOCLen = 401;
};

struct Sigma2TBETooLongICAC : public BadSigma2TBEParamsBase
{
    static constexpr size_t kResponderICACLen = 401;
};

struct Sigma2TBETooLongSignature : public BadSigma2TBEParamsBase
{
    static constexpr size_t kSignatureLen = 65;
};
struct Sigma2TBETooShortSignature : public BadSigma2TBEParamsBase
{
    static constexpr size_t kSignatureLen = 63;
};

struct Sigma2TBETooLongResumptionID : public BadSigma2TBEParamsBase
{
    static constexpr size_t kResumptionIdLen = 17;
};

struct Sigma2TBETooShortResumptionID : public BadSigma2TBEParamsBase
{
    static constexpr size_t kResumptionIdLen = 15;
};

struct Sigma2TBEFutureProofTlvElement : public Sigma2TBEDataParams
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
};

struct Sigma2TBEFutureProofTlvElementNoStructEnd : public BadSigma2TBEParamsBase
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
    static constexpr bool kIncludeStructEnd             = false;
};

TEST_F(TestCASESession, ParseSigma2TBEData)
{
    // 1280 bytes must be enough by definition.
    constexpr size_t bufferSize = 1280;
    chip::Platform::ScopedMemoryBuffer<uint8_t> mem;
    EXPECT_TRUE(mem.Calloc(bufferSize));

    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBEDataParams);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBENoStructEnd);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBEWrongTags);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBETooLongNOC);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBETooLongICAC);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBETooLongSignature);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBETooShortSignature);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBETooLongResumptionID);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBETooShortResumptionID);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBEFutureProofTlvElement);
    TestSigma2TBEParsing(mem, bufferSize, Sigma2TBEFutureProofTlvElementNoStructEnd);
}

constexpr size_t kMaxMsgR3SignedEncLen =
    TLV::EstimateStructOverhead(kMaxCHIPCertLength,           // responderNOC
                                kMaxCHIPCertLength,           // responderICAC
                                kMax_ECDSA_Signature_Length,  // signature
                                kCaseOverheadForFutureTbeData // extra bytes for future-proofing
    );

struct Sigma3Params
{
    // Purposefully not using constants like kSigmaParamRandomNumberSize that
    // the code uses, so we have a cross-check.

    static constexpr size_t kEncrypted3Len =
        CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES + 1; // Needs to be bigger than CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES
    static constexpr uint16_t kFutureProofTlvElement = 77;

    static constexpr uint8_t kEncrypted3Tag            = 1;
    static constexpr uint8_t kFutureProofTlvElementTag = 7;

    static constexpr uint8_t kTestValueEncrypted3 = { 1 };

    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ContextTag(num); }

    static constexpr bool kIncludeFutureProofTlvElement = false;
    static constexpr bool kIncludeStructEnd             = true;

    static constexpr bool kExpectSuccess = true;
};

template <typename Params>
static CHIP_ERROR EncodeSigma3Helper(MutableByteSpan & buf)
{
    using namespace TLV;

    TLVWriter writer;
    writer.Init(buf);

    TLVType containerType;
    ReturnErrorOnFailure(writer.StartContainer(AnonymousTag(), kTLVType_Structure, containerType));

    uint8_t encrypted3[Params::kEncrypted3Len] = { Params::kTestValueEncrypted3 };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kEncrypted3Tag), ByteSpan(encrypted3)));

    // Future-proofing: Ensure that TLV elements being added to the specification in the future are properly handled.
    if constexpr (Params::kIncludeFutureProofTlvElement)
    {
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kFutureProofTlvElementTag), Params::kFutureProofTlvElement));
    }

    if constexpr (Params::kIncludeStructEnd)
    {
        ReturnErrorOnFailure(writer.EndContainer(containerType));
    }

    buf.reduce_size(writer.GetLengthWritten());
    return CHIP_NO_ERROR;
}

// A macro, so we can tell which test failed based on line number.
#define TestSigma3Parsing(mem, bufferSize, params)                                                                                 \
    do                                                                                                                             \
    {                                                                                                                              \
        MutableByteSpan buf((mem).Get(), (bufferSize));                                                                            \
        EXPECT_EQ(EncodeSigma3Helper<params>(buf), CHIP_NO_ERROR);                                                                 \
                                                                                                                                   \
        TLV::ContiguousBufferTLVReader reader;                                                                                     \
        reader.Init(buf);                                                                                                          \
        Platform::ScopedMemoryBufferWithSize<uint8_t> msgR3Encrypted;                                                              \
        MutableByteSpan msgR3EncryptedPayload;                                                                                     \
        ByteSpan msgR3Mic;                                                                                                         \
                                                                                                                                   \
        EXPECT_EQ(CASESessionAccess::ParseSigma3(reader, msgR3Encrypted, msgR3EncryptedPayload, msgR3Mic) == CHIP_NO_ERROR,        \
                  params::kExpectSuccess);                                                                                         \
        if (params::kExpectSuccess)                                                                                                \
        {                                                                                                                          \
            uint8_t expectedEncrypted3[params::kEncrypted3Len] = { params::kTestValueEncrypted3 };                                 \
            EXPECT_TRUE(ByteSpan(msgR3Encrypted.Get(), msgR3Encrypted.AllocatedSize()).data_equal(ByteSpan(expectedEncrypted3)));  \
        }                                                                                                                          \
    } while (0)

struct BadSigma3ParamsBase : public Sigma3Params
{
    static constexpr bool kExpectSuccess = false;
};

struct Sigma3NoStructEnd : public BadSigma3ParamsBase
{
    static constexpr bool kIncludeStructEnd = false;
};

struct Sigma3WrongTags : public BadSigma3ParamsBase
{
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ProfileTag(0, num); }
};

struct Sigma3TooLongEncrypted3 : public BadSigma3ParamsBase
{
    static constexpr size_t kEncrypted3Len = kMaxMsgR3SignedEncLen + 1;
};
struct Sigma3TooShortEncrypted3 : public BadSigma3ParamsBase
{
    static constexpr size_t kEncrypted3Len = CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES;
};

struct Sigma3FutureProofTlvElement : public Sigma3Params
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
};

struct Sigma3FutureProofTlvElementNoStructEnd : public BadSigma3ParamsBase
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
    static constexpr bool kIncludeStructEnd             = false;
};

TEST_F(TestCASESession, Sigma3ParsingTest)
{
    // 1280 bytes must be enough by definition.
    constexpr size_t bufferSize = 1280;
    chip::Platform::ScopedMemoryBuffer<uint8_t> mem;
    EXPECT_TRUE(mem.Calloc(bufferSize));

    TestSigma3Parsing(mem, bufferSize, Sigma3Params);
    TestSigma3Parsing(mem, bufferSize, Sigma3NoStructEnd);
    TestSigma3Parsing(mem, bufferSize, Sigma3WrongTags);
    TestSigma3Parsing(mem, bufferSize, Sigma3TooLongEncrypted3);
    TestSigma3Parsing(mem, bufferSize, Sigma3TooShortEncrypted3);
    TestSigma3Parsing(mem, bufferSize, Sigma3FutureProofTlvElement);
    TestSigma3Parsing(mem, bufferSize, Sigma3FutureProofTlvElementNoStructEnd);
}

struct Sigma3TBEDataParams
{
    // Purposefully not using constants like kSigmaParamRandomNumberSize that
    // the code uses, so we have a cross-check.
    static constexpr size_t kInitiatorNOCLen         = 400;
    static constexpr size_t kInitiatorICACLen        = 400;
    static constexpr size_t kSignatureLen            = 64;
    static constexpr uint16_t kFutureProofTlvElement = 77;

    static constexpr uint8_t kInitiatorNOCTag          = 1;
    static constexpr uint8_t kInitiatorICACTag         = 2;
    static constexpr uint8_t kSignatureTag             = 3;
    static constexpr uint8_t kFutureProofTlvElementTag = 11;

    static constexpr uint8_t kTestValueInitiatorNOC  = 1;
    static constexpr uint8_t kTestValueInitiatorICAC = 2;
    static constexpr uint8_t kTestValueSignature     = 3;

    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ContextTag(num); }

    static constexpr bool kIncludeFutureProofTlvElement = false;
    static constexpr bool kIncludeStructEnd             = true;

    static constexpr bool kExpectSuccess = true;
};

template <typename Params>
static CHIP_ERROR EncodeSigma3TBEDataHelper(MutableByteSpan & buf)
{
    using namespace TLV;

    TLVWriter writer;
    writer.Init(buf);

    TLVType containerType;
    ReturnErrorOnFailure(writer.StartContainer(AnonymousTag(), kTLVType_Structure, containerType));

    uint8_t initiatorNOC[Params::kInitiatorNOCLen] = { Params::kTestValueInitiatorNOC };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kInitiatorNOCTag), ByteSpan(initiatorNOC)));

    uint8_t initiatorICAC[Params::kInitiatorICACLen] = { Params::kTestValueInitiatorICAC };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kInitiatorICACTag), ByteSpan(initiatorICAC)));

    uint8_t signature[Params::kSignatureLen] = { Params::kTestValueSignature };
    ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kSignatureTag), ByteSpan(signature)));

    // Future-proofing: Ensure that TLV elements being added to the specification in the future are properly handled.
    if constexpr (Params::kIncludeFutureProofTlvElement)
    {
        ReturnErrorOnFailure(writer.Put(Params::NumToTag(Params::kFutureProofTlvElementTag), Params::kFutureProofTlvElement));
    }

    if constexpr (Params::kIncludeStructEnd)
    {
        ReturnErrorOnFailure(writer.EndContainer(containerType));
    }

    buf.reduce_size(writer.GetLengthWritten());
    return CHIP_NO_ERROR;
}

#define TestSigma3TBEParsing(mem, bufferSize, params)                                                                              \
    do                                                                                                                             \
    {                                                                                                                              \
        MutableByteSpan buf((mem).Get(), (bufferSize));                                                                            \
        EXPECT_EQ(EncodeSigma3TBEDataHelper<params>(buf), CHIP_NO_ERROR);                                                          \
                                                                                                                                   \
        TLV::ContiguousBufferTLVReader reader;                                                                                     \
        reader.Init(buf);                                                                                                          \
        CASESessionAccess::HandleSigma3Data handleSigma3Data;                                                                      \
                                                                                                                                   \
        EXPECT_EQ(CASESessionAccess::ParseSigma3TBEData(reader, handleSigma3Data) == CHIP_NO_ERROR, params::kExpectSuccess);       \
        if (params::kExpectSuccess)                                                                                                \
        {                                                                                                                          \
            uint8_t expectedNOC[params::kInitiatorNOCLen]    = { params::kTestValueInitiatorNOC };                                 \
            uint8_t expectedICAC[params::kInitiatorICACLen]  = { params::kTestValueInitiatorICAC };                                \
            uint8_t expectedSignature[params::kSignatureLen] = { params::kTestValueSignature };                                    \
                                                                                                                                   \
            EXPECT_TRUE(handleSigma3Data.initiatorNOC.data_equal(ByteSpan(expectedNOC)));                                          \
            EXPECT_TRUE(handleSigma3Data.initiatorICAC.data_equal(ByteSpan(expectedICAC)));                                        \
            EXPECT_TRUE(ByteSpan(handleSigma3Data.tbsData3Signature.Bytes(), handleSigma3Data.tbsData3Signature.Length())          \
                            .data_equal(ByteSpan(expectedSignature)));                                                             \
        }                                                                                                                          \
    } while (0)

struct BadSigma3TBEParamsBase : public Sigma3TBEDataParams
{
    static constexpr bool kExpectSuccess = false;
};

struct Sigma3TBENoStructEnd : public BadSigma3TBEParamsBase
{
    static constexpr bool kIncludeStructEnd = false;
};

struct Sigma3TBEWrongTags : public BadSigma3TBEParamsBase
{
    static constexpr TLV::Tag NumToTag(uint8_t num) { return TLV::ProfileTag(0, num); }
};

struct Sigma3TBETooLongNOC : public BadSigma3TBEParamsBase
{
    static constexpr size_t kInitiatorNOCLen = 401;
};

struct Sigma3TBETooLongICAC : public BadSigma3TBEParamsBase
{
    static constexpr size_t kInitiatorICACLen = 401;
};

struct Sigma3TBETooLongSignature : public BadSigma3TBEParamsBase
{
    static constexpr size_t kSignatureLen = 65;
};
struct Sigma3TBETooShortSignature : public BadSigma3TBEParamsBase
{
    static constexpr size_t kSignatureLen = 63;
};

struct Sigma3TBEFutureProofTlvElement : public Sigma3TBEDataParams
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
};

struct Sigma3TBEFutureProofTlvElementNoStructEnd : public BadSigma3TBEParamsBase
{
    static constexpr bool kIncludeFutureProofTlvElement = true;
    static constexpr bool kIncludeStructEnd             = false;
};

TEST_F(TestCASESession, ParseSigma3TBEData)
{
    // 1280 bytes must be enough by definition.
    constexpr size_t bufferSize = 1280;
    chip::Platform::ScopedMemoryBuffer<uint8_t> mem;
    EXPECT_TRUE(mem.Calloc(bufferSize));

    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBEDataParams);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBENoStructEnd);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBEWrongTags);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBETooLongNOC);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBETooLongICAC);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBETooLongSignature);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBETooShortSignature);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBEFutureProofTlvElement);
    TestSigma3TBEParsing(mem, bufferSize, Sigma3TBEFutureProofTlvElementNoStructEnd);
}

#if INET_CONFIG_ENABLE_TCP_ENDPOINT
namespace {

class CloseTCPConnectionOnSend : public Testing::LoopbackTransportDelegate
{
public:
    CloseTCPConnectionOnSend(Testing::LoopbackTransport & loopback, SessionManager & sessionManager,
                             const Transport::ActiveTCPConnectionHandle & conn, CHIP_ERROR sendError,
                             Optional<Protocols::SecureChannel::MsgType> targetMsgType = NullOptional) :
        mLoopback(loopback),
        mSessionManager(sessionManager), mConn(conn), mSendError(sendError), mTargetMsgType(targetMsgType)
    {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        VerifyOrReturn(!mTriggered && !mConn.IsNull());

        if (mTargetMsgType.HasValue())
        {
            System::PacketBufferHandle copy = message.CloneData();
            VerifyOrReturn(!copy.IsNull());

            PacketHeader packetHeader;
            VerifyOrReturn(packetHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);

            PayloadHeader payloadHeader;
            VerifyOrReturn(payloadHeader.DecodeAndConsume(copy) == CHIP_NO_ERROR);
            VerifyOrReturn(payloadHeader.HasMessageType(mTargetMsgType.Value()));
        }

        mTriggered = true;

        // Simulate TCPBase::CloseConnectionInternal synchronously closing the TCP connection
        // during SendMessage (which evicts sessions bound to the connection).
        mSessionManager.HandleConnectionClosed(*mConn, CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY);

        if (mSendError != CHIP_NO_ERROR)
        {
            mLoopback.mNumMessagesToAllowBeforeError = 0;
            mLoopback.mMessageSendError              = mSendError;
        }
    }

    bool WasTriggered() const { return mTriggered; }

private:
    Testing::LoopbackTransport & mLoopback;
    SessionManager & mSessionManager;
    Transport::ActiveTCPConnectionHandle mConn;
    CHIP_ERROR mSendError;
    Optional<Protocols::SecureChannel::MsgType> mTargetMsgType;
    bool mTriggered = false;
};

class SelfDeletingCASEDelegate : public SessionEstablishmentDelegate
{
public:
    explicit SelfDeletingCASEDelegate(CASESession *& sessionToFree, std::function<void()> beforeDelete = nullptr) :
        mSessionToFree(sessionToFree), mBeforeDelete(std::move(beforeDelete))
    {}

    void OnSessionEstablishmentStarted() override { mNumPairingStarted++; }

    void OnSessionEstablishmentError(CHIP_ERROR error, SessionEstablishmentStage stage) override
    {
        mNumPairingErrors++;
        mLastError = error;
        mLastStage = stage;
        if (mSessionToFree != nullptr)
        {
            if (mBeforeDelete)
            {
                mBeforeDelete();
            }
            chip::Platform::Delete(mSessionToFree);
            mSessionToFree = nullptr;
        }
    }

    void OnSessionEstablished(const SessionHandle & session) override { mNumPairingComplete++; }

    CASESession *& mSessionToFree;
    std::function<void()> mBeforeDelete;
    uint32_t mNumPairingStarted          = 0;
    uint32_t mNumPairingErrors           = 0;
    uint32_t mNumPairingComplete         = 0;
    CHIP_ERROR mLastError                = CHIP_NO_ERROR;
    SessionEstablishmentStage mLastStage = SessionEstablishmentStage::kUnknown;
};

class LoopbackWithSyncTCPConnectTransport : public Transport::Base
{
public:
    LoopbackWithSyncTCPConnectTransport(Testing::LoopbackTransport & loopback, const Transport::ActiveTCPConnectionHandle & conn,
                                        CHIP_ERROR connectCompleteErr) :
        mLoopback(loopback),
        mConn(conn), mConnectCompleteErr(connectCompleteErr)
    {}

    CHIP_ERROR SendMessage(const Transport::PeerAddress & address, System::PacketBufferHandle && msgBuf) override
    {
        return mLoopback.SendMessage(address, std::move(msgBuf));
    }

    bool CanSendToPeer(const Transport::PeerAddress & address) override { return mLoopback.CanSendToPeer(address); }

    CHIP_ERROR TCPConnect(const Transport::PeerAddress & address, Transport::AppTCPConnectionCallbackCtxt * appState,
                          Transport::ActiveTCPConnectionHandle & outPeerConnHandle) override
    {
        outPeerConnHandle = mConn;
        HandleConnectionAttemptComplete(outPeerConnHandle, mConnectCompleteErr);
        return CHIP_NO_ERROR;
    }

private:
    Testing::LoopbackTransport & mLoopback;
    Transport::ActiveTCPConnectionHandle mConn;
    CHIP_ERROR mConnectCompleteErr;
};

} // namespace

CHIP_ERROR TestCASESession::InitCASESessionForTCPConnectionAttempt(SessionManager & sessionManager, CASESession & pairing,
                                                                   SessionEstablishmentDelegate & delegate,
                                                                   const Transport::ActiveTCPConnectionHandle & conn)
{
    Transport::PeerAddress tcpPeerAddr    = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
    Optional<SessionHandle> unauthSession = sessionManager.CreateUnauthenticatedSession(tcpPeerAddr, GetDefaultMRPConfig());
    VerifyOrReturnError(unauthSession.HasValue(), CHIP_ERROR_NO_MEMORY);

    ExchangeContext * context = GetExchangeManager().NewContext(unauthSession.Value(), &pairing);
    VerifyOrReturnError(context != nullptr, CHIP_ERROR_NO_MEMORY);

    ScopedNodeId peerScopedNodeId{ Node01_01, gCommissionerFabricIndex };
    const FabricInfo * fabricInfo = gCommissionerFabrics.FindFabricWithIndex(gCommissionerFabricIndex);
    if (fabricInfo == nullptr)
    {
        context->Close();
        return CHIP_ERROR_INCORRECT_STATE;
    }

    pairing.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    CHIP_ERROR err = pairing.Init(sessionManager, nullptr, &delegate, peerScopedNodeId);
    if (err != CHIP_NO_ERROR)
    {
        context->Close();
        return err;
    }
    pairing.mRole = CryptoContext::SessionRole::kInitiator;
    pairing.AdoptExchange(*context);
    ReturnErrorOnFailure(gCommissionerFabrics.AddFabricDelegate(&pairing));
    pairing.mSecureSessionHolder->AsSecureSession()->SetPeerAddress(tcpPeerAddr);
    pairing.mFabricsTable   = &gCommissionerFabrics;
    pairing.mFabricIndex    = fabricInfo->GetFabricIndex();
    pairing.mLocalMRPConfig = MakeOptional(GetDefaultMRPConfig());
    ReturnErrorOnFailure(pairing.mExchangeCtxt->UseSuggestedResponseTimeout(System::Clock::Seconds16(2)));
    pairing.mPeerNodeId    = peerScopedNodeId.GetNodeId();
    pairing.mLocalNodeId   = fabricInfo->GetNodeId();
    pairing.mPeerConnState = conn;
    return CHIP_NO_ERROR;
}

TEST_F_FROM_FIXTURE(TestCASESession, TCPConnectionClosedDuringSendSigma1)
{
    using TCPAccess = Transport::TCPBaseTestAccess<2, 2>;

    for (CHIP_ERROR sendError : { CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY, CHIP_NO_ERROR })
    {
        Transport::TCP<2, 2> tcp;
        Inet::TCPEndPointHandle endPoint;
        ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint), CHIP_NO_ERROR);
        Transport::PeerAddress tcpPeerAddr = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
        TCPAccess::Connection conn = TCPAccess::AllocateConnection(tcp, endPoint, tcpPeerAddr, Transport::TCPState::kConnecting);
        ASSERT_TRUE(bool(conn));

        CASESession * noDelete = nullptr;
        SelfDeletingCASEDelegate delegate(noDelete);
        CASESession pairing;
        ASSERT_EQ(InitCASESessionForTCPConnectionAttempt(GetSecureSessionManager(), pairing, delegate, conn.Handle()),
                  CHIP_NO_ERROR);

        auto & loopback                         = GetLoopback();
        loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
        loopback.mMessageSendError              = CHIP_NO_ERROR;

        auto drainEvents = ScopeExit([&]() { ServiceEvents(); });
        CloseTCPConnectionOnSend closeOnSend(loopback, GetSecureSessionManager(), conn.Handle(), sendError);
        loopback.SetLoopbackTransportDelegate(&closeOnSend);
        auto resetLoopback = ScopeExit([&]() {
            loopback.SetLoopbackTransportDelegate(nullptr);
            loopback.Reset();
        });

        Transport::ActiveTCPConnectionHandle connHandle = conn.Handle();
        GetSecureSessionManager().HandleConnectionAttemptComplete(connHandle, CHIP_NO_ERROR);

        CHIP_ERROR expectedError = (sendError != CHIP_NO_ERROR) ? sendError : CHIP_ERROR_CONNECTION_ABORTED;
        EXPECT_TRUE(closeOnSend.WasTriggered());
        EXPECT_EQ(delegate.mNumPairingStarted, 0u);
        EXPECT_EQ(delegate.mNumPairingErrors, 1u);
        EXPECT_EQ(delegate.mLastError, expectedError);
        EXPECT_EQ(delegate.mLastStage, SessionEstablishmentStage::kNotInKeyExchange);
        EXPECT_EQ(delegate.mNumPairingComplete, 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    }
}

TEST_F_FROM_FIXTURE(TestCASESession, TCPConnectionClosedDuringSendSigma1DeletesSessionInDelegate)
{
    using TCPAccess = Transport::TCPBaseTestAccess<2, 2>;

    for (CHIP_ERROR sendError : { CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY, CHIP_NO_ERROR })
    {
        Transport::TCP<2, 2> tcp;
        Inet::TCPEndPointHandle endPoint;
        ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint), CHIP_NO_ERROR);
        Transport::PeerAddress tcpPeerAddr = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
        TCPAccess::Connection conn = TCPAccess::AllocateConnection(tcp, endPoint, tcpPeerAddr, Transport::TCPState::kConnecting);
        ASSERT_TRUE(bool(conn));

        CASESession * pairing = chip::Platform::New<CASESession>();
        ASSERT_NE(pairing, nullptr);
        auto cleanupPairing = ScopeExit([&]() {
            if (pairing != nullptr)
            {
                chip::Platform::Delete(pairing);
            }
        });
        SelfDeletingCASEDelegate delegate(pairing);
        ASSERT_EQ(InitCASESessionForTCPConnectionAttempt(GetSecureSessionManager(), *pairing, delegate, conn.Handle()),
                  CHIP_NO_ERROR);

        auto & loopback                         = GetLoopback();
        loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
        loopback.mMessageSendError              = CHIP_NO_ERROR;

        auto drainEvents = ScopeExit([&]() { ServiceEvents(); });
        CloseTCPConnectionOnSend closeOnSend(loopback, GetSecureSessionManager(), conn.Handle(), sendError);
        loopback.SetLoopbackTransportDelegate(&closeOnSend);
        auto resetLoopback = ScopeExit([&]() {
            loopback.SetLoopbackTransportDelegate(nullptr);
            loopback.Reset();
        });

        Transport::ActiveTCPConnectionHandle connHandle = conn.Handle();
        GetSecureSessionManager().HandleConnectionAttemptComplete(connHandle, CHIP_NO_ERROR);

        CHIP_ERROR expectedError = (sendError != CHIP_NO_ERROR) ? sendError : CHIP_ERROR_CONNECTION_ABORTED;
        EXPECT_TRUE(closeOnSend.WasTriggered());
        EXPECT_EQ(pairing, nullptr);
        EXPECT_EQ(delegate.mNumPairingStarted, 0u);
        EXPECT_EQ(delegate.mNumPairingErrors, 1u);
        EXPECT_EQ(delegate.mLastError, expectedError);
        EXPECT_EQ(delegate.mLastStage, SessionEstablishmentStage::kNotInKeyExchange);
        EXPECT_EQ(delegate.mNumPairingComplete, 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    }
}

TEST_F_FROM_FIXTURE(TestCASESession, TCPConnectionAttemptFailureAndUnrelatedConnection)
{
    using TCPAccess = Transport::TCPBaseTestAccess<2, 2>;

    Transport::TCP<2, 2> tcp;
    Inet::TCPEndPointHandle endPoint1;
    Inet::TCPEndPointHandle endPoint2;
    ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint1), CHIP_NO_ERROR);
    ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint2), CHIP_NO_ERROR);

    Transport::PeerAddress tcpPeerAddr1 = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
    Transport::PeerAddress tcpPeerAddr2 =
        Transport::PeerAddress::TCP(GetAliceAddress().GetIPAddress(), GetAliceAddress().GetPort());

    TCPAccess::Connection conn1 = TCPAccess::AllocateConnection(tcp, endPoint1, tcpPeerAddr1, Transport::TCPState::kConnecting);
    TCPAccess::Connection conn2 = TCPAccess::AllocateConnection(tcp, endPoint2, tcpPeerAddr2, Transport::TCPState::kConnecting);
    ASSERT_TRUE(bool(conn1));
    ASSERT_TRUE(bool(conn2));

    TestCASESecurePairingDelegate delegate;
    CASESession pairing;
    ASSERT_EQ(InitCASESessionForTCPConnectionAttempt(GetSecureSessionManager(), pairing, delegate, conn1.Handle()), CHIP_NO_ERROR);

    // An unrelated connection attempt completing with an error must be ignored by `pairing`.
    Transport::ActiveTCPConnectionHandle unrelatedHandle = conn2.Handle();
    GetSecureSessionManager().HandleConnectionAttemptComplete(unrelatedHandle, CHIP_ERROR_CONNECTION_ABORTED);
    EXPECT_EQ(delegate.mNumPairingErrors, 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 1u);

    // When `pairing`'s own connection attempt fails, it must clean up and report the error.
    Transport::ActiveTCPConnectionHandle matchingHandle = conn1.Handle();
    GetSecureSessionManager().HandleConnectionAttemptComplete(matchingHandle, CHIP_ERROR_CONNECTION_ABORTED);
    EXPECT_EQ(delegate.mNumPairingErrors, 1u);
    EXPECT_EQ(delegate.mNumPairingComplete, 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    // Once a CASESession has already sent Sigma1 (mState == State::kSentSigma1), a subsequent
    // HandleConnectionAttemptComplete notification for the same connection (e.g. from reusing an
    // already-connected TCP connection) must be ignored and not re-send Sigma1 or abort the session.
    auto & loopback                         = GetLoopback();
    loopback.mSentMessageCount              = 0;
    loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
    loopback.mMessageSendError              = CHIP_NO_ERROR;
    loopback.mNumMessagesToDrop             = Testing::LoopbackTransport::kUnlimitedMessageCount;
    auto drainEvents                        = ScopeExit([&]() { ServiceEvents(); });
    auto resetLoopback                      = ScopeExit([&]() { loopback.Reset(); });

    CASESession * noDelete = nullptr;
    SelfDeletingCASEDelegate inFlightDelegate(noDelete);
    CASESession inFlightPairing;
    auto clearInFlight = ScopeExit([&]() { inFlightPairing.Clear(); });
    ASSERT_EQ(InitCASESessionForTCPConnectionAttempt(GetSecureSessionManager(), inFlightPairing, inFlightDelegate, conn1.Handle()),
              CHIP_NO_ERROR);

    GetSecureSessionManager().HandleConnectionAttemptComplete(matchingHandle, CHIP_NO_ERROR);
    EXPECT_EQ(inFlightDelegate.mNumPairingStarted, 1u);
    EXPECT_EQ(inFlightDelegate.mNumPairingErrors, 0u);
    EXPECT_EQ(loopback.mSentMessageCount, 1u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 1u);

    // Re-firing HandleConnectionAttemptComplete (success or error) while in State::kSentSigma1 must be a no-op.
    GetSecureSessionManager().HandleConnectionAttemptComplete(matchingHandle, CHIP_NO_ERROR);
    GetSecureSessionManager().HandleConnectionAttemptComplete(matchingHandle, CHIP_ERROR_CONNECTION_ABORTED);
    EXPECT_EQ(inFlightDelegate.mNumPairingStarted, 1u);
    EXPECT_EQ(inFlightDelegate.mNumPairingErrors, 0u);
    EXPECT_EQ(loopback.mSentMessageCount, 1u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 1u);
}

TEST_F_FROM_FIXTURE(TestCASESession, TCPSyncConnectAttemptDuringEstablishSession)
{
    using TCPAccess = Transport::TCPBaseTestAccess<2, 2>;

    for (CHIP_ERROR sendError : { CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY, CHIP_NO_ERROR })
    {
        Transport::TCP<2, 2> tcp;
        Inet::TCPEndPointHandle endPoint;
        ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint), CHIP_NO_ERROR);
        Transport::PeerAddress tcpPeerAddr = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
        TCPAccess::Connection conn = TCPAccess::AllocateConnection(tcp, endPoint, tcpPeerAddr, Transport::TCPState::kConnecting);
        ASSERT_TRUE(bool(conn));

        auto & loopback                         = GetLoopback();
        loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
        loopback.mMessageSendError              = CHIP_NO_ERROR;

        LoopbackWithSyncTCPConnectTransport syncTransport(loopback, conn.Handle(), CHIP_NO_ERROR);
        GetTransportMgr().Close();
        ASSERT_EQ(GetTransportMgr().Init(&syncTransport), CHIP_NO_ERROR);
        GetTransportMgr().SetSessionManager(&GetSecureSessionManager());
        auto restoreTransport = ScopeExit([&]() {
            GetTransportMgr().Close();
            EXPECT_EQ(GetTransportMgr().Init(&loopback), CHIP_NO_ERROR);
            GetTransportMgr().SetSessionManager(&GetSecureSessionManager());
        });

        CloseTCPConnectionOnSend closeOnSend(loopback, GetSecureSessionManager(), conn.Handle(), sendError);
        loopback.SetLoopbackTransportDelegate(&closeOnSend);
        auto resetLoopback = ScopeExit([&]() {
            loopback.SetLoopbackTransportDelegate(nullptr);
            loopback.Reset();
        });

        Optional<SessionHandle> unauthSession =
            GetSecureSessionManager().CreateUnauthenticatedSession(tcpPeerAddr, GetDefaultMRPConfig());
        ASSERT_TRUE(unauthSession.HasValue());

        CASESession * pairing = chip::Platform::New<CASESession>();
        ASSERT_NE(pairing, nullptr);
        auto cleanupPairing = ScopeExit([&]() {
            if (pairing != nullptr)
            {
                chip::Platform::Delete(pairing);
            }
        });
        pairing->SetGroupDataProvider(&gCommissionerGroupDataProvider);
        SelfDeletingCASEDelegate delegate(pairing);

        ExchangeContext * context = GetExchangeManager().NewContext(unauthSession.Value(), pairing);
        ASSERT_NE(context, nullptr);

        // EstablishSession must return the synchronous failure directly and NOT invoke OnSessionEstablishmentError
        // before EstablishSession returns.
        CHIP_ERROR expectedError = (sendError != CHIP_NO_ERROR) ? sendError : CHIP_ERROR_CONNECTION_ABORTED;
        CHIP_ERROR err           = pairing->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                             ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, context, nullptr, nullptr,
                                                             &delegate, Optional<ReliableMessageProtocolConfig>::Missing());
        EXPECT_EQ(err, expectedError);
        EXPECT_TRUE(closeOnSend.WasTriggered());
        EXPECT_NE(pairing, nullptr);
        EXPECT_EQ(delegate.mNumPairingStarted, 0u);
        EXPECT_EQ(delegate.mNumPairingErrors, 0u);
        EXPECT_EQ(delegate.mNumPairingComplete, 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

        loopback.SetLoopbackTransportDelegate(nullptr);
        loopback.Reset();
        ServiceEvents();
        EXPECT_EQ(delegate.mNumPairingErrors, 0u);
    }

    // Also verify that when HandleConnectionAttemptComplete itself fires synchronously with a connection error
    // during EstablishSession, EstablishSession returns that error directly without invoking OnSessionEstablishmentError.
    {
        Transport::TCP<2, 2> tcp;
        Inet::TCPEndPointHandle endPoint;
        ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint), CHIP_NO_ERROR);
        Transport::PeerAddress tcpPeerAddr = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
        TCPAccess::Connection conn = TCPAccess::AllocateConnection(tcp, endPoint, tcpPeerAddr, Transport::TCPState::kConnecting);
        ASSERT_TRUE(bool(conn));

        auto & loopback = GetLoopback();
        LoopbackWithSyncTCPConnectTransport syncTransport(loopback, conn.Handle(), CHIP_ERROR_CONNECTION_ABORTED);
        GetTransportMgr().Close();
        ASSERT_EQ(GetTransportMgr().Init(&syncTransport), CHIP_NO_ERROR);
        GetTransportMgr().SetSessionManager(&GetSecureSessionManager());
        auto restoreTransport = ScopeExit([&]() {
            GetTransportMgr().Close();
            EXPECT_EQ(GetTransportMgr().Init(&loopback), CHIP_NO_ERROR);
            GetTransportMgr().SetSessionManager(&GetSecureSessionManager());
        });

        Optional<SessionHandle> unauthSession =
            GetSecureSessionManager().CreateUnauthenticatedSession(tcpPeerAddr, GetDefaultMRPConfig());
        ASSERT_TRUE(unauthSession.HasValue());

        CASESession * pairing = chip::Platform::New<CASESession>();
        ASSERT_NE(pairing, nullptr);
        auto cleanupPairing = ScopeExit([&]() {
            if (pairing != nullptr)
            {
                chip::Platform::Delete(pairing);
            }
        });
        pairing->SetGroupDataProvider(&gCommissionerGroupDataProvider);
        SelfDeletingCASEDelegate delegate(pairing);

        ExchangeContext * context = GetExchangeManager().NewContext(unauthSession.Value(), pairing);
        ASSERT_NE(context, nullptr);

        CHIP_ERROR err = pairing->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                   ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, context, nullptr, nullptr,
                                                   &delegate, Optional<ReliableMessageProtocolConfig>::Missing());
        EXPECT_EQ(err, CHIP_ERROR_CONNECTION_ABORTED);
        EXPECT_NE(pairing, nullptr);
        EXPECT_EQ(delegate.mNumPairingStarted, 0u);
        EXPECT_EQ(delegate.mNumPairingErrors, 0u);
        EXPECT_EQ(delegate.mNumPairingComplete, 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    }
}

TEST_F_FROM_FIXTURE(TestCASESession, TCPConnectionClosedDuringSendSigma3DeletesSessionInDelegate)
{
    using TCPAccess = Transport::TCPBaseTestAccess<2, 2>;

    for (CHIP_ERROR sendError : { kFatalSendErrorNotRemappedToSuccessByMapSendError, CHIP_NO_ERROR })
    {
        Transport::TCP<2, 2> tcp;
        Inet::TCPEndPointHandle endPoint;
        ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint), CHIP_NO_ERROR);
        Transport::PeerAddress tcpPeerAddr = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
        TCPAccess::Connection conn = TCPAccess::AllocateConnection(tcp, endPoint, tcpPeerAddr, Transport::TCPState::kConnecting);
        ASSERT_TRUE(bool(conn));

        CASESession * pairingCommissioner = chip::Platform::New<CASESession>();
        ASSERT_NE(pairingCommissioner, nullptr);
        auto cleanupCommissioner = ScopeExit([&]() {
            if (pairingCommissioner != nullptr)
            {
                chip::Platform::Delete(pairingCommissioner);
            }
        });
        pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);
        SelfDeletingCASEDelegate delegateCommissioner(pairingCommissioner);

        auto drainEvents = ScopeExit([&]() { ServiceEvents(); });
        ASSERT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                               nullptr, nullptr, &gDeviceGroupDataProvider),
                  CHIP_NO_ERROR);
        auto shutdownServer = ScopeExit([&]() { gPairingServer.Shutdown(); });

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner);
        ASSERT_NE(contextCommissioner, nullptr);
        contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->SetTCPConnection(conn.Handle());

        auto & loopback                         = GetLoopback();
        loopback.mSentMessageCount              = 0;
        loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
        loopback.mMessageSendError              = CHIP_NO_ERROR;

        CloseTCPConnectionOnSend closeOnSigma3(loopback, GetSecureSessionManager(), conn.Handle(), sendError,
                                               MakeOptional(Protocols::SecureChannel::MsgType::CASE_Sigma3));
        loopback.SetLoopbackTransportDelegate(&closeOnSigma3);
        auto resetLoopback = ScopeExit([&]() {
            loopback.SetLoopbackTransportDelegate(nullptr);
            loopback.Reset();
        });

        ASSERT_EQ(pairingCommissioner->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                        ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                        nullptr, nullptr, &delegateCommissioner,
                                                        Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_NO_ERROR);
        // Bind the pending SecureSession to the TCP connection so that HandleConnectionClosed
        // during SendSigma3c evicts mSecureSessionHolder and invokes CASESession::OnSessionReleased().
        ASSERT_TRUE(bool(pairingCommissioner->mSecureSessionHolder));
        pairingCommissioner->mSecureSessionHolder->AsSecureSession()->SetTCPConnection(conn.Handle());

        ServiceEvents();

        CHIP_ERROR expectedError = (sendError != CHIP_NO_ERROR) ? sendError : CHIP_ERROR_CONNECTION_ABORTED;
        EXPECT_TRUE(closeOnSigma3.WasTriggered());
        EXPECT_EQ(pairingCommissioner, nullptr);
        EXPECT_EQ(delegateCommissioner.mNumPairingStarted, 1u);
        EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);
        EXPECT_EQ(delegateCommissioner.mLastError, expectedError);
        EXPECT_EQ(delegateCommissioner.mLastStage, SessionEstablishmentStage::kReceivedSigma2);
        EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 0u);
#if CHIP_CONFIG_SLOW_CRYPTO
        // With CHIP_CONFIG_SLOW_CRYPTO, OnMessageReceived flushes a standalone MRP Ack for each
        // received Sigma message (Sigma1 and Sigma2 when Sigma3 send fails; Sigma1, Sigma2, and
        // Sigma3 when Sigma3 send succeeds).
        constexpr uint32_t kExpectedSentOnSigma3Success = 7u;
        constexpr uint32_t kExpectedSentOnSigma3Failure = 4u;
#else
        // When sendError == CHIP_NO_ERROR, Sigma1, Sigma2, Sigma3, and the responder's success StatusReport
        // are sent (4 messages); when sendError != CHIP_NO_ERROR, only Sigma1 and Sigma2 are sent (2 messages).
        constexpr uint32_t kExpectedSentOnSigma3Success = 4u;
        constexpr uint32_t kExpectedSentOnSigma3Failure = 2u;
#endif
        // In neither case does HandleSigma2_and_SendSigma3 send an initiator error StatusReport after eviction.
        EXPECT_EQ(loopback.mSentMessageCount,
                  (sendError == CHIP_NO_ERROR) ? kExpectedSentOnSigma3Success : kExpectedSentOnSigma3Failure);
    }
}

TEST_F_FROM_FIXTURE(TestCASESession, TCPConnectionClosedDuringSendStatusReportDeletesSessionInDelegate)
{
    using TCPAccess = Transport::TCPBaseTestAccess<2, 2>;

    for (CHIP_ERROR sendError : { kFatalSendErrorNotRemappedToSuccessByMapSendError, CHIP_NO_ERROR })
    {
        Transport::TCP<2, 2> tcp;
        Inet::TCPEndPointHandle endPoint;
        ASSERT_EQ(GetIOContext().GetTCPEndPointManager()->NewEndPoint(endPoint), CHIP_NO_ERROR);
        Transport::PeerAddress tcpPeerAddr = Transport::PeerAddress::TCP(GetBobAddress().GetIPAddress(), GetBobAddress().GetPort());
        TCPAccess::Connection conn = TCPAccess::AllocateConnection(tcp, endPoint, tcpPeerAddr, Transport::TCPState::kConnecting);
        ASSERT_TRUE(bool(conn));

        bool sigma1HandlerRegistered   = false;
        CASESession * pairingResponder = chip::Platform::New<CASESession>();
        ASSERT_NE(pairingResponder, nullptr);
        auto cleanupResponder = ScopeExit([&]() {
            if (pairingResponder != nullptr)
            {
                chip::Platform::Delete(pairingResponder);
            }
        });
        pairingResponder->SetGroupDataProvider(&gDeviceGroupDataProvider);
        SelfDeletingCASEDelegate delegateResponder(pairingResponder, [&]() {
            if (sigma1HandlerRegistered)
            {
                EXPECT_EQ(
                    GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1),
                    CHIP_NO_ERROR);
                sigma1HandlerRegistered = false;
            }
        });

        auto drainEvents = ScopeExit([&]() { ServiceEvents(); });
        ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1,
                                                                                pairingResponder),
                  CHIP_NO_ERROR);
        sigma1HandlerRegistered = true;
        auto unregisterSigma1   = ScopeExit([&]() {
            if (sigma1HandlerRegistered)
            {
                EXPECT_EQ(
                    GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::SecureChannel::MsgType::CASE_Sigma1),
                    CHIP_NO_ERROR);
                sigma1HandlerRegistered = false;
            }
        });

        ASSERT_EQ(pairingResponder->PrepareForSessionEstablishment(GetSecureSessionManager(), &gDeviceFabrics, nullptr, nullptr,
                                                                   &delegateResponder, ScopedNodeId(),
                                                                   Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_NO_ERROR);
        // Bind the responder's pending SecureSession to the TCP connection so that HandleConnectionClosed
        // during SendStatusReport in HandleSigma3c evicts mSecureSessionHolder and invokes CASESession::OnSessionReleased().
        ASSERT_TRUE(bool(pairingResponder->mSecureSessionHolder));
        pairingResponder->mSecureSessionHolder->AsSecureSession()->SetTCPConnection(conn.Handle());

        CASESession pairingCommissioner;
        pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);
        TestCASESecurePairingDelegate delegateCommissioner;
        auto clearCommissioner = ScopeExit([&]() { pairingCommissioner.Clear(); });

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
        ASSERT_NE(contextCommissioner, nullptr);

        auto & loopback                         = GetLoopback();
        loopback.mSentMessageCount              = 0;
        loopback.mNumMessagesToAllowBeforeError = Testing::LoopbackTransport::kUnlimitedMessageCount;
        loopback.mMessageSendError              = CHIP_NO_ERROR;

        CloseTCPConnectionOnSend closeOnStatusReport(loopback, GetSecureSessionManager(), conn.Handle(), sendError,
                                                     MakeOptional(Protocols::SecureChannel::MsgType::StatusReport));
        loopback.SetLoopbackTransportDelegate(&closeOnStatusReport);
        auto resetLoopback = ScopeExit([&]() {
            loopback.SetLoopbackTransportDelegate(nullptr);
            loopback.Reset();
        });

        ASSERT_EQ(pairingCommissioner.EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                       ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                       nullptr, nullptr, &delegateCommissioner,
                                                       Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_NO_ERROR);

        ServiceEvents();

        CHIP_ERROR expectedError = (sendError != CHIP_NO_ERROR) ? sendError : CHIP_ERROR_CONNECTION_ABORTED;
        EXPECT_TRUE(closeOnStatusReport.WasTriggered());
        EXPECT_EQ(pairingResponder, nullptr);
        EXPECT_FALSE(sigma1HandlerRegistered);
        EXPECT_EQ(delegateResponder.mNumPairingStarted, 1u);
        EXPECT_EQ(delegateResponder.mNumPairingErrors, 1u);
        EXPECT_EQ(delegateResponder.mLastError, expectedError);
        EXPECT_EQ(delegateResponder.mLastStage, SessionEstablishmentStage::kReceivedSigma3);
        EXPECT_EQ(delegateResponder.mNumPairingComplete, 0u);
#if CHIP_CONFIG_SLOW_CRYPTO
        // With CHIP_CONFIG_SLOW_CRYPTO, OnMessageReceived flushes a standalone MRP Ack for each
        // received Sigma message (Sigma1, Sigma2, and Sigma3 -> 3 Sigma messages + 3 Acks = 6 messages;
        // when sendError == CHIP_NO_ERROR, the responder's StatusReport and the initiator's StandaloneAck
        // for it add 2 more -> 8 messages).
        constexpr uint32_t kExpectedSentOnStatusReportSuccess = 8u;
        constexpr uint32_t kExpectedSentOnStatusReportFailure = 6u;
#else
        // When sendError == CHIP_NO_ERROR, Sigma1, Sigma2, Sigma3, the responder's success StatusReport,
        // and the initiator's StandaloneAck for that StatusReport are sent (5 messages); when
        // sendError != CHIP_NO_ERROR, only Sigma1, Sigma2, and Sigma3 are sent (3 messages).
        constexpr uint32_t kExpectedSentOnStatusReportSuccess = 5u;
        constexpr uint32_t kExpectedSentOnStatusReportFailure = 3u;
#endif
        // In neither case does HandleSigma3c send a follow-up InvalidParam StatusReport after SendStatusReport fails.
        EXPECT_EQ(loopback.mSentMessageCount,
                  (sendError == CHIP_NO_ERROR) ? kExpectedSentOnStatusReportSuccess : kExpectedSentOnStatusReportFailure);
    }
}
#endif // INET_CONFIG_ENABLE_TCP_ENDPOINT

namespace {

bool DecodeUnsecuredPayloadHeader(const System::PacketBufferHandle & message, PayloadHeader & payloadHeader,
                                  PacketHeader * outPacketHeader = nullptr, System::PacketBufferHandle * outPayload = nullptr)
{
    System::PacketBufferHandle buf = message.CloneData();
    VerifyOrReturnValue(!buf.IsNull(), false);

    PacketHeader packetHeader;
    VerifyOrReturnValue(packetHeader.DecodeAndConsume(buf) == CHIP_NO_ERROR, false);
    // Only unencrypted messages expose a readable payload header.
    VerifyOrReturnValue(!packetHeader.IsEncrypted(), false);
    VerifyOrReturnValue(payloadHeader.DecodeAndConsume(buf) == CHIP_NO_ERROR, false);

    if (outPacketHeader != nullptr)
    {
        *outPacketHeader = packetHeader;
    }
    if (outPayload != nullptr)
    {
        *outPayload = std::move(buf);
    }
    return true;
}

} // namespace

// Drops the responder's first CASE_Sigma2 and counts the unencrypted SecureChannel messages that
// follow.
//
// The loopback transport's positional drop controls (mNumMessagesToAllowBeforeDropping) are not
// usable here, because whether Sigma2 is the second packet on the wire depends on how quickly the
// platform can produce it. When Sigma2 generation is slower than the exchange layer's standalone
// ack timeout (as on Zephyr native_sim), the responder emits a standalone ack for Sigma1 first and
// positional dropping would discard that ack instead of Sigma2, letting the handshake complete.
class Sigma2DropperLoopbackDelegate : public Testing::LoopbackTransportDelegate
{
public:
    explicit Sigma2DropperLoopbackDelegate(Testing::LoopbackTransport & loopback) : mLoopback(loopback) {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        PayloadHeader payloadHeader;
        VerifyOrReturn(DecodeUnsecuredPayloadHeader(message, payloadHeader));
        VerifyOrReturn(payloadHeader.HasProtocol(Protocols::SecureChannel::Id));

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2))
        {
            ++mSigma2Count;
            if (mSigma2Count == 1)
            {
                // WillSendMessage() runs before LoopbackTransport::SendMessage() consults its drop
                // counters, so this makes it drop precisely this message.
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportCount;
        }
    }

    uint32_t mSigma2Count       = 0;
    uint32_t mStatusReportCount = 0;

private:
    Testing::LoopbackTransport & mLoopback;
};

TEST_F(TestCASESession, StaleSigma2TriggersStatusReportAndUnwedgesServer)
{
    TestCASESecurePairingDelegate delegateCommissioner1;
    auto pairingCommissioner1 = chip::Platform::MakeUnique<CASESession>();
    pairingCommissioner1->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback = GetLoopback();

    // Drop the responder's first Sigma2 regardless of where it lands in the packet sequence.
    Sigma2DropperLoopbackDelegate loopbackDelegate(loopback);
    auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner1 = NewUnauthenticatedExchangeToBob(pairingCommissioner1.get());
    ASSERT_NE(contextCommissioner1, nullptr);

    EXPECT_EQ(pairingCommissioner1->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                     ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner1,
                                                     nullptr, nullptr, &delegateCommissioner1,
                                                     Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    // Responder sent Sigma2 (which was dropped) and is now waiting in State::kSentSigma2.
    EXPECT_EQ(loopbackDelegate.mSigma2Count, 1u);
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

    // Simulate initiator timing out / closing before Sigma2 arrives.
    // This aborts the initiator ExchangeContext and drops its handle to the UnauthenticatedSession:
    // on heap pools the entry is freed immediately (exercising SessionManager), while on static
    // pools it stays cached at refcount 0 until reused or evicted on orphan rejection (exercising
    // ExchangeManager).
    pairingCommissioner1.reset();

    // Advance IO until responder retransmits Sigma2 and receives the failure StatusReport.
    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(2000), [&] { return loopbackDelegate.mStatusReportCount >= 1; });
    ServiceEvents();

    // Verify 1-to-1 packet reflection: every Sigma2 that actually reached the wire (all but the
    // dropped one) is answered by exactly ONE failure StatusReport.
    EXPECT_GE(loopbackDelegate.mSigma2Count, 2u);
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, loopbackDelegate.mSigma2Count - 1);

    // Responder CASEServer should have immediately aborted State::kSentSigma2 and reset to State::kInitialized.
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kInitialized);

    // The second handshake below must not be observed by the Sigma2 dropper.
    loopback.SetLoopbackTransportDelegate(nullptr);

    // A subsequent Sigma1 from a second initiator must succeed immediately without Busy.
    TestCASESecurePairingDelegate delegateCommissioner2;
    CASESession pairingCommissioner2;
    pairingCommissioner2.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextCommissioner2 = NewUnauthenticatedExchangeToBob(&pairingCommissioner2);
    ASSERT_NE(contextCommissioner2, nullptr);

    EXPECT_EQ(pairingCommissioner2.EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner2,
                                                    nullptr, nullptr, &delegateCommissioner2,
                                                    Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner2.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner2.mNumPairingErrors, 0u);
}

TEST_F(TestCASESession, StaleSigma2WithRetainedUnauthSessionTriggersStatusReport)
{
    TestCASESecurePairingDelegate delegateCommissioner1;
    auto pairingCommissioner1 = chip::Platform::MakeUnique<CASESession>();
    pairingCommissioner1->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback = GetLoopback();

    // Drop the responder's first Sigma2 regardless of where it lands in the packet sequence.
    Sigma2DropperLoopbackDelegate loopbackDelegate(loopback);
    auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner1 = NewUnauthenticatedExchangeToBob(pairingCommissioner1.get());
    ASSERT_NE(contextCommissioner1, nullptr);

    // Retain a reference to the initiator UnauthenticatedSession so it remains in SessionManager
    // when the initiator ExchangeContext is closed, exercising the ExchangeManager path.
    SessionHolder retainedInitiatorSession(contextCommissioner1->GetSessionHandle());

    EXPECT_EQ(pairingCommissioner1->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                     ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner1,
                                                     nullptr, nullptr, &delegateCommissioner1,
                                                     Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(loopbackDelegate.mSigma2Count, 1u);
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

    // Close initiator CASESession and ExchangeContext while keeping UnauthenticatedSession alive.
    pairingCommissioner1.reset();

    // Advance IO until responder retransmits Sigma2 and receives the failure StatusReport via ExchangeManager.
    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(2000), [&] { return loopbackDelegate.mStatusReportCount >= 1; });
    ServiceEvents();

    // Verify 1-to-1 packet reflection: every Sigma2 that actually reached the wire (all but the
    // dropped one) is answered by exactly ONE StatusReport carrying a piggybacked MRP ACK, with no
    // duplicate StandaloneAck.
    EXPECT_GE(loopbackDelegate.mSigma2Count, 2u);
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, loopbackDelegate.mSigma2Count - 1);

    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kInitialized);

    // The second handshake below must not be observed by the Sigma2 dropper.
    loopback.SetLoopbackTransportDelegate(nullptr);

    TestCASESecurePairingDelegate delegateCommissioner2;
    CASESession pairingCommissioner2;
    pairingCommissioner2.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextCommissioner2 = NewUnauthenticatedExchangeToBob(&pairingCommissioner2);
    ASSERT_NE(contextCommissioner2, nullptr);

    EXPECT_EQ(pairingCommissioner2.EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner2,
                                                    nullptr, nullptr, &delegateCommissioner2,
                                                    Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner2.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner2.mNumPairingErrors, 0u);
}

// Captures the last message handed to the loopback transport.
class LastMessageCaptureLoopbackDelegate : public Testing::LoopbackTransportDelegate
{
public:
    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        mLastMessage = message.CloneData();
    }

    System::PacketBufferHandle mLastMessage;
};

TEST_F(TestCASESession, MalformedSigma2WithoutDestinationNodeIdDoesNotCrash)
{
    using Protocols::SecureChannel::MsgType;

    auto & loopback                       = GetLoopback();
    loopback.mSentMessageCount            = 0;
    const Transport::PeerAddress peerAddr = Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6));

    // End-to-end packet injection: inject a spoofed/malformed unauthenticated CASE_Sigma2 with
    // S=1, DSIZ=0 (SourceNodeId set, DestinationNodeId unset) and I=0 (!IsInitiator(), NeedsAck=true).
    // Verify SessionManager::UnauthenticatedMessageDispatch and ExchangeManager::OnMessageReceived
    // process it safely without calling Optional::Value() (no chipDie crash)
    // and without transmitting any StatusReport. The message still gets the
    // usual MRP StandaloneAck.
    LastMessageCaptureLoopbackDelegate captureDelegate;
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&captureDelegate);

    System::PacketBufferHandle msg = System::PacketBufferHandle::New(64);
    ASSERT_FALSE(msg.IsNull());

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(9999).SetMessageType(MsgType::CASE_Sigma2).SetInitiator(false).SetNeedsAck(true);
    EXPECT_EQ(payloadHeader.EncodeBeforeData(msg), CHIP_NO_ERROR);

    PacketHeader packetHeader;
    packetHeader.SetSessionId(kMsgUnicastSessionIdUnsecured)
        .SetSessionType(Header::SessionType::kUnicastSession)
        .SetMessageCounter(42)
        .SetSourceNodeId(Node01_02); // S=1, DSIZ=0
    EXPECT_EQ(packetHeader.EncodeBeforeData(msg), CHIP_NO_ERROR);

    GetSecureSessionManager().OnMessageReceived(peerAddr, std::move(msg));
    ServiceEvents();

    // MRP still acks as before while no StatusReport is sent.
    EXPECT_EQ(loopback.mSentMessageCount, 1u);
    ASSERT_FALSE(captureDelegate.mLastMessage.IsNull());
    PayloadHeader decodedResponsePayload;
    ASSERT_TRUE(DecodeUnsecuredPayloadHeader(captureDelegate.mLastMessage, decodedResponsePayload));
    EXPECT_TRUE(decodedResponsePayload.HasMessageType(MsgType::StandaloneAck));
}

// Pins the on-wire contract of the orphan StatusReport on the no-context path (temporary initiator
// session + ephemeral exchange + immediate eviction), using a Sigma2Resume as the orphan message
// so that the resumption responder message is covered too.
TEST_F(TestCASESession, OrphanResponseStatusReportWireFormat)
{
    using Protocols::SecureChannel::MsgType;

    constexpr uint16_t kExchangeId     = 1235;
    constexpr uint32_t kMessageCounter = 42;
    constexpr bool kNeedsAck[]         = { true, false };

    const Transport::PeerAddress peerAddr = Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6));

    // Capture one report per case first. The delegate lives on the stack, so it is unregistered
    // before any ASSERT below can return early.
    System::PacketBufferHandle reports[std::size(kNeedsAck)];
    {
        auto & loopback = GetLoopback();
        LastMessageCaptureLoopbackDelegate loopbackDelegate;
        auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
        loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

        for (size_t i = 0; i < std::size(kNeedsAck); ++i)
        {
            const size_t sessionsBefore            = GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount();
            loopback.mSentMessageCount             = 0;
            System::PacketBufferHandle incomingMsg = System::PacketBufferHandle::New(0);
            ASSERT_FALSE(incomingMsg.IsNull());

            PayloadHeader incomingPayloadHeader;
            incomingPayloadHeader.SetExchangeID(kExchangeId)
                .SetMessageType(MsgType::CASE_Sigma2Resume)
                .SetInitiator(false)
                .SetNeedsAck(kNeedsAck[i]);
            ASSERT_EQ(incomingPayloadHeader.EncodeBeforeData(incomingMsg), CHIP_NO_ERROR);

            PacketHeader incomingPacketHeader;
            incomingPacketHeader.SetSessionId(kMsgUnicastSessionIdUnsecured)
                .SetSessionType(Header::SessionType::kUnicastSession)
                .SetDestinationNodeId(Node01_01)
                .SetMessageCounter(kMessageCounter + static_cast<uint32_t>(i));
            ASSERT_EQ(incomingPacketHeader.EncodeBeforeData(incomingMsg), CHIP_NO_ERROR);

            GetSecureSessionManager().OnMessageReceived(peerAddr, std::move(incomingMsg));

            reports[i] = std::move(loopbackDelegate.mLastMessage);
            EXPECT_EQ(loopback.mSentMessageCount, 1u);
            // Temporary initiator session must be immediately evicted after handling.
            EXPECT_EQ(GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount(), sessionsBefore);
            ServiceEvents();
        }
    }

    for (size_t i = 0; i < std::size(kNeedsAck); ++i)
    {
        const bool needsAck                 = kNeedsAck[i];
        System::PacketBufferHandle & report = reports[i];
        ASSERT_FALSE(report.IsNull());

        // 16-byte packet header with a source node id, 6-byte payload header (+4 for a piggybacked
        // ack) and an 8-byte StatusReport.
        EXPECT_EQ(report->TotalLength(), needsAck ? size_t{ 34 } : size_t{ 30 });

        // Sent as the initiator, from the initiator's ephemeral node id, to no explicit destination.
        PacketHeader packetHeader;
        ASSERT_EQ(packetHeader.DecodeAndConsume(report), CHIP_NO_ERROR);
        EXPECT_FALSE(packetHeader.IsEncrypted());
        EXPECT_EQ(packetHeader.GetSessionId(), 0u);
        ASSERT_TRUE(packetHeader.GetSourceNodeId().HasValue());
        EXPECT_EQ(packetHeader.GetSourceNodeId().Value(), Node01_01);
        EXPECT_FALSE(packetHeader.GetDestinationNodeId().HasValue());

        // Same exchange, initiator flag set, not reliable, ack piggybacked only if one was requested.
        PayloadHeader payloadHeader;
        ASSERT_EQ(payloadHeader.DecodeAndConsume(report), CHIP_NO_ERROR);
        EXPECT_TRUE(payloadHeader.HasMessageType(MsgType::StatusReport));
        EXPECT_EQ(payloadHeader.GetExchangeID(), kExchangeId);
        EXPECT_TRUE(payloadHeader.IsInitiator());
        EXPECT_FALSE(payloadHeader.NeedsAck());
        EXPECT_EQ(payloadHeader.GetAckMessageCounter().HasValue(), needsAck);
        if (needsAck)
        {
            EXPECT_EQ(payloadHeader.GetAckMessageCounter().Value(), kMessageCounter + static_cast<uint32_t>(i));
        }

        Protocols::SecureChannel::StatusReport statusReport;
        ASSERT_EQ(statusReport.Parse(std::move(report)), CHIP_NO_ERROR);
        EXPECT_TRUE(statusReport.GetGeneralCode() == Protocols::SecureChannel::GeneralStatusCode::kFailure);
        EXPECT_TRUE(statusReport.GetProtocolId() == Protocols::SecureChannel::Id);
        EXPECT_EQ(statusReport.GetProtocolCode(), Protocols::SecureChannel::kProtocolCodeInvalidParam);
    }
}

TEST_F(TestCASESession, IsSessionEstablishmentResponsePredicates)
{
    using Protocols::SecureChannel::MsgType;

    PacketHeader validPacketHeader;
    validPacketHeader.SetDestinationNodeId(Node01_01);

    auto isUnsecuredResponse = [&](auto messageType, bool initiator) {
        PayloadHeader payloadHeader;
        payloadHeader.SetMessageType(messageType).SetInitiator(initiator);
        return SessionManager::IsUnsecuredSessionEstablishmentResponse(validPacketHeader, payloadHeader);
    };

    // Every SecureChannel message type without the initiator flag, except StatusReport and StandaloneAck, matches.
    for (MsgType type : { MsgType::PBKDFParamResponse, MsgType::PASE_Pake2, MsgType::CASE_Sigma2, MsgType::CASE_Sigma2Resume,
                          MsgType::MsgCounterSyncReq, MsgType::MsgCounterSyncRsp, MsgType::PBKDFParamRequest, MsgType::PASE_Pake1,
                          MsgType::PASE_Pake3, MsgType::CASE_Sigma1, MsgType::CASE_Sigma3, MsgType::ICD_CheckIn })
    {
        EXPECT_TRUE(isUnsecuredResponse(type, /* initiator = */ false));
    }

    // StatusReport and StandaloneAck are explicitly denylisted.
    for (MsgType type : { MsgType::StatusReport, MsgType::StandaloneAck })
    {
        EXPECT_FALSE(isUnsecuredResponse(type, /* initiator = */ false));
    }

    // Any message with the initiator flag set never matches.
    for (MsgType type : { MsgType::PBKDFParamResponse, MsgType::PASE_Pake2, MsgType::CASE_Sigma2, MsgType::CASE_Sigma2Resume,
                          MsgType::StatusReport, MsgType::StandaloneAck, MsgType::CASE_Sigma1 })
    {
        EXPECT_FALSE(isUnsecuredResponse(type, /* initiator = */ true));
    }

    // Other protocols never match, even when their message type value equals a matching Secure
    // Channel one (0x21 == PBKDFParamResponse).
    PayloadHeader otherProtocol;
    otherProtocol.SetMessageType(Protocols::InteractionModel::Id, to_underlying(MsgType::PBKDFParamResponse)).SetInitiator(false);
    EXPECT_FALSE(SessionManager::IsUnsecuredSessionEstablishmentResponse(validPacketHeader, otherProtocol));

    // Non-Common VendorIds with protocol ID 0x0000 never match Secure Channel.
    PayloadHeader nonCommonVendorProtocol;
    nonCommonVendorProtocol
        .SetMessageType(Protocols::Id(VendorId::TestVendor1, Protocols::SecureChannel::Id.GetProtocolId()),
                        to_underlying(MsgType::CASE_Sigma2))
        .SetInitiator(false);
    EXPECT_FALSE(SessionManager::IsUnsecuredSessionEstablishmentResponse(validPacketHeader, nonCommonVendorProtocol));

    // PacketHeader preconditions: encrypted or missing DestinationNodeId never match.
    PayloadHeader sigma2Payload;
    sigma2Payload.SetMessageType(MsgType::CASE_Sigma2).SetInitiator(false);

    PacketHeader encryptedPacketHeader;
    encryptedPacketHeader.SetSessionId(1).SetDestinationNodeId(Node01_01);
    EXPECT_FALSE(SessionManager::IsUnsecuredSessionEstablishmentResponse(encryptedPacketHeader, sigma2Payload));

    PacketHeader missingDestPacketHeader;
    missingDestPacketHeader.SetSourceNodeId(Node01_02);
    EXPECT_FALSE(SessionManager::IsUnsecuredSessionEstablishmentResponse(missingDestPacketHeader, sigma2Payload));

    // SessionHandle preconditions for IsSessionEstablishmentResponse: only initiator-role UnauthenticatedSession matches.
    const Transport::PeerAddress peerAddr = Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6));
    Transport::UnauthenticatedSessionTable<2> sessionTable;
    Optional<SessionHandle> initiatorSession = sessionTable.AllocInitiator(Node01_01, peerAddr, GetDefaultMRPConfig());
    Optional<SessionHandle> responderSession = sessionTable.FindOrAllocateResponder(Node01_02, GetDefaultMRPConfig(), peerAddr);
    ASSERT_TRUE(initiatorSession.HasValue());
    ASSERT_TRUE(responderSession.HasValue());
    auto releaseSessions = ScopeExit([&] {
        initiatorSession.ClearValue();
        responderSession.ClearValue();
    });

    EXPECT_TRUE(SessionManager::IsSessionEstablishmentResponse(validPacketHeader, sigma2Payload, initiatorSession.Value()));
    EXPECT_FALSE(SessionManager::IsSessionEstablishmentResponse(validPacketHeader, sigma2Payload, responderSession.Value()));
    EXPECT_FALSE(SessionManager::IsSessionEstablishmentResponse(encryptedPacketHeader, sigma2Payload, initiatorSession.Value()));
    EXPECT_FALSE(SessionManager::IsSessionEstablishmentResponse(missingDestPacketHeader, sigma2Payload, initiatorSession.Value()));
}

TEST_F(TestCASESession, OrphanNonHandshakeMessagesDoNotTriggerStatusReport)
{
    // StatusReport and StandaloneAck never expect a reply, and other protocols are not valid on
    // unauthenticated sessions. None of them may be answered with an unauthenticated failure
    // StatusReport when they arrive for an initiator session that does not exist.
    struct
    {
        Protocols::Id protocolId;
        uint8_t messageType;
        uint32_t expectedSentMessageCount;
    } const kCases[] = {
        { Protocols::SecureChannel::Id, to_underlying(Protocols::SecureChannel::MsgType::StatusReport), 0 },
        { Protocols::SecureChannel::Id, to_underlying(Protocols::SecureChannel::MsgType::StandaloneAck), 0 },
        { Protocols::InteractionModel::Id, to_underlying(Protocols::InteractionModel::MsgType::InvokeCommandResponse), 0 },
        // Positive control: a PASE responder message under the same conditions is answered.
        { Protocols::SecureChannel::Id, to_underlying(Protocols::SecureChannel::MsgType::PASE_Pake2), 1 },
    };

    auto & loopback         = GetLoopback();
    uint32_t messageCounter = 100;

    for (const auto & testCase : kCases)
    {
        loopback.mSentMessageCount = 0;

        System::PacketBufferHandle msg = System::PacketBufferHandle::New(64);
        ASSERT_FALSE(msg.IsNull());

        PayloadHeader payloadHeader;
        payloadHeader.SetExchangeID(4321)
            .SetMessageType(testCase.protocolId, testCase.messageType)
            .SetInitiator(false)
            .SetNeedsAck(true);
        EXPECT_EQ(payloadHeader.EncodeBeforeData(msg), CHIP_NO_ERROR);

        // A destination node id with no matching initiator session.
        PacketHeader packetHeader;
        packetHeader.SetSessionId(0)
            .SetSessionType(Header::SessionType::kUnicastSession)
            .SetMessageCounter(messageCounter++)
            .SetDestinationNodeId(Node01_01);
        EXPECT_EQ(packetHeader.EncodeBeforeData(msg), CHIP_NO_ERROR);

        GetSecureSessionManager().OnMessageReceived(
            Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6)), std::move(msg));
        ServiceEvents();

        EXPECT_EQ(loopback.mSentMessageCount, testCase.expectedSentMessageCount);
    }
}

class DuplicateSigma2LoopbackDelegate : public Testing::LoopbackTransportDelegate
{
public:
    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        PayloadHeader payloadHeader;
        VerifyOrReturn(DecodeUnsecuredPayloadHeader(message, payloadHeader));
        VerifyOrReturn(payloadHeader.HasProtocol(Protocols::SecureChannel::Id));

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2))
        {
            if (mCapturedSigma2.IsNull())
            {
                mCapturedSigma2 = message.CloneData();
                mPeerAddress    = Testing::LoopbackTransport::LoopbackPeer(peer);
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportCount;
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StandaloneAck))
        {
            ++mStandaloneAckCount;
        }
    }

    void ResetCounts()
    {
        mStatusReportCount  = 0;
        mStandaloneAckCount = 0;
    }

    System::PacketBufferHandle mCapturedSigma2;
    Transport::PeerAddress mPeerAddress;
    uint32_t mStatusReportCount  = 0;
    uint32_t mStandaloneAckCount = 0;
};

TEST_F(TestCASESession, DuplicateSigma2DoesNotTriggerStatusReport)
{
    TestCASESecurePairingDelegate delegateCommissioner;
    auto pairingCommissioner = chip::Platform::MakeUnique<CASESession>();
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback = GetLoopback();

    DuplicateSigma2LoopbackDelegate loopbackDelegate;
    auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner.get());
    ASSERT_NE(contextCommissioner, nullptr);

    // Retain a reference to the initiator UnauthenticatedSession so it remains in SessionManager
    // when the exchange is closed.
    SessionHolder retainedInitiatorSession(contextCommissioner->GetSessionHandle());

    EXPECT_EQ(pairingCommissioner->EstablishSession(
                  GetSecureSessionManager(), &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                  contextCommissioner, nullptr, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    ASSERT_FALSE(loopbackDelegate.mCapturedSigma2.IsNull());

    // Reset counters after handshake completes.
    loopbackDelegate.ResetCounts();

    // Inject the duplicate CASE_Sigma2 packet buffer into SessionManager after the exchange has closed.
    System::PacketBufferHandle duplicateSigma2 = loopbackDelegate.mCapturedSigma2.CloneData();
    ASSERT_FALSE(duplicateSigma2.IsNull());

    GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(duplicateSigma2));
    ServiceEvents();

    // Verify that duplicate Sigma2 does not trigger an unauthenticated failure StatusReport,
    // and instead falls through to SendStandaloneAckIfNeeded which transmits a StandaloneAck.
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
    EXPECT_EQ(loopbackDelegate.mStandaloneAckCount, 1u);
}

// A late retransmission of Sigma2 can arrive after the initiator has completed CASE and released its
// unauthenticated session. Duplicate detection needs that session, so the retransmission is treated
// as an orphan and answered with a failure StatusReport. The responder has already completed the
// handshake by then, so the report must not affect the established sessions or later handshakes.
TEST_F(TestCASESession, DuplicateSigma2AfterInitiatorSessionReleasedDoesNotAffectEstablishedSession)
{
    TestCASESecurePairingDelegate delegateCommissioner;
    auto pairingCommissioner = chip::Platform::MakeUnique<CASESession>();
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback = GetLoopback();

    DuplicateSigma2LoopbackDelegate loopbackDelegate;
    auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner.get());
    ASSERT_NE(contextCommissioner, nullptr);

    // Unlike DuplicateSigma2DoesNotTriggerStatusReport, nothing retains the initiator's
    // UnauthenticatedSession here, so it is released once the handshake is over.
    EXPECT_EQ(pairingCommissioner->EstablishSession(
                  GetSecureSessionManager(), &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                  contextCommissioner, nullptr, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    ASSERT_FALSE(loopbackDelegate.mCapturedSigma2.IsNull());
    ASSERT_TRUE(delegateCommissioner.GetSessionHolder());

    // Both sides of the loopback share one SessionManager, so this counts the CASE sessions of
    // both the initiator and the responder.
    auto countActiveCaseSessions = [this]() {
        uint32_t count = 0;
        GetSecureSessionManager().GetSecureSessions().ForEachSession([&](auto * session) {
            if (session->IsActiveSession() && session->GetSecureSessionType() == SecureSession::Type::kCASE)
            {
                ++count;
            }
            return Loop::Continue;
        });
        return count;
    };
    const uint32_t activeCaseSessionsBefore = countActiveCaseSessions();
    EXPECT_GE(activeCaseSessionsBefore, 1u);

    pairingCommissioner.reset();
    ServiceEvents();
    loopbackDelegate.ResetCounts();

    System::PacketBufferHandle duplicateSigma2 = loopbackDelegate.mCapturedSigma2.CloneData();
    ASSERT_FALSE(duplicateSigma2.IsNull());

    GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(duplicateSigma2));
    ServiceEvents();

#if CHIP_SYSTEM_CONFIG_POOL_USE_HEAP
    // With heap pools, the released UnauthenticatedSession is freed, so the duplicate cannot be
    // detected and SessionManager answers it with exactly one failure StatusReport.
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, 1u);
#else
    // With static pools, a completed handshake's UnauthenticatedSession stays in the table until
    // its slot is reused (unlike an orphan-rejected one, which is evicted when no exchanges remain
    // open), so the late copy of the already-processed Sigma2 is still detected as a duplicate and
    // only acknowledged.
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
    EXPECT_EQ(loopbackDelegate.mStandaloneAckCount, 1u);
#endif // CHIP_SYSTEM_CONFIG_POOL_USE_HEAP

    // The responder ignores the report, and the established CASE sessions stay active.
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    ASSERT_TRUE(delegateCommissioner.GetSessionHolder());
    EXPECT_TRUE(delegateCommissioner.GetSessionHolder()->AsSecureSession()->IsActiveSession());
    EXPECT_EQ(countActiveCaseSessions(), activeCaseSessionsBefore);
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kInitialized);

    // The second handshake below must not be observed by the duplicate Sigma2 capture.
    loopback.SetLoopbackTransportDelegate(nullptr);

    // A new handshake with the responder still succeeds.
    TestCASESecurePairingDelegate delegateCommissioner2;
    CASESession pairingCommissioner2;
    pairingCommissioner2.SetGroupDataProvider(&gCommissionerGroupDataProvider);
    ExchangeContext * contextCommissioner2 = NewUnauthenticatedExchangeToBob(&pairingCommissioner2);
    ASSERT_NE(contextCommissioner2, nullptr);

    EXPECT_EQ(pairingCommissioner2.EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner2,
                                                    nullptr, nullptr, &delegateCommissioner2,
                                                    Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner2.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner2.mNumPairingErrors, 0u);
}

// Captures and drops the responder's first CASE_Sigma2, optionally drops the first emitted
// StatusReport, and validates that every emitted StatusReport carries
// (GeneralStatusCode::kFailure, Protocols::SecureChannel::Id, kProtocolCodeInvalidParam).
class OrphanSigma2StatusReportLossDelegate : public Testing::LoopbackTransportDelegate
{
public:
    OrphanSigma2StatusReportLossDelegate(Testing::LoopbackTransport & loopback, bool dropFirstStatusReport) :
        mLoopback(loopback), mDropFirstStatusReport(dropFirstStatusReport)
    {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        PacketHeader packetHeader;
        PayloadHeader payloadHeader;
        System::PacketBufferHandle buf;
        VerifyOrReturn(DecodeUnsecuredPayloadHeader(message, payloadHeader, &packetHeader, &buf));
        VerifyOrReturn(payloadHeader.HasProtocol(Protocols::SecureChannel::Id));

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2))
        {
            ++mSigma2Count;
            if (mSigma2Count == 1)
            {
                mFirstSigma2                                = message.CloneData();
                mFirstSigma2Counter                         = packetHeader.GetMessageCounter();
                mPeerAddress                                = Testing::LoopbackTransport::LoopbackPeer(peer);
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportCount;
            mLastStatusReportExchangeId = payloadHeader.GetExchangeID();

            Protocols::SecureChannel::StatusReport report;
            if (report.Parse(std::move(buf)) == CHIP_NO_ERROR &&
                report.GetGeneralCode() == Protocols::SecureChannel::GeneralStatusCode::kFailure &&
                report.GetProtocolId() == Protocols::SecureChannel::Id &&
                report.GetProtocolCode() == Protocols::SecureChannel::kProtocolCodeInvalidParam)
            {
                ++mValidFailureStatusReportCount;
            }

            if (mDropFirstStatusReport && mStatusReportCount == 1)
            {
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StandaloneAck))
        {
            if (mInitiatorAbandoned)
            {
                ++mPostAbandonStandaloneAckCount;
            }
        }
    }

    System::PacketBufferHandle mFirstSigma2;
    Transport::PeerAddress mPeerAddress;
    uint32_t mFirstSigma2Counter            = 0;
    uint32_t mSigma2Count                   = 0;
    uint32_t mStatusReportCount             = 0;
    uint32_t mValidFailureStatusReportCount = 0;
    uint32_t mPostAbandonStandaloneAckCount = 0;
    uint16_t mLastStatusReportExchangeId    = 0;
    bool mInitiatorAbandoned                = false;

private:
    Testing::LoopbackTransport & mLoopback;
    bool mDropFirstStatusReport = false;
};

// Verifies that when an orphaned CASE_Sigma2 hits ExchangeManager::OnMessageReceived while the
// abandoned initiator UnauthenticatedSession is still in UnauthenticatedSessionTable (both via
// static-pool retention and via an explicit SessionHolder), the unused UnauthenticatedSession is
// evicted after sending the first failure StatusReport. Consequently, if that first StatusReport is
// lost and the responder retransmits the exact same Sigma2 packet (same message counter), a second
// failure StatusReport is sent instead of swallowing the retransmission as a duplicate StandaloneAck.
TEST_F(TestCASESession, OrphanSigma2EvictsUnusedUnauthSessionAllowingLostStatusReportRetry)
{
    for (bool retainInitiatorSession : { false, true })
    {
        TestCASESecurePairingDelegate delegateCommissioner;
        auto pairingCommissioner = chip::Platform::MakeUnique<CASESession>();
        ASSERT_NE(pairingCommissioner, nullptr);
        pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

        auto & loopback = GetLoopback();
        loopback.Reset();
        OrphanSigma2StatusReportLossDelegate loopbackDelegate(loopback, /* dropFirstStatusReport = */ true);
        auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
        auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
        loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

        EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                               nullptr, nullptr, &gDeviceGroupDataProvider),
                  CHIP_NO_ERROR);

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner.get());
        ASSERT_NE(contextCommissioner, nullptr);

        SessionHolder retainedSession;
        if (retainInitiatorSession)
        {
            retainedSession.Grab(contextCommissioner->GetSessionHandle());
        }

        EXPECT_EQ(pairingCommissioner->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                        ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                        nullptr, nullptr, &delegateCommissioner,
                                                        Optional<ReliableMessageProtocolConfig>::Missing()),
                  CHIP_NO_ERROR);
        ServiceEvents();

        ASSERT_EQ(loopbackDelegate.mSigma2Count, 1u);
        ASSERT_FALSE(loopbackDelegate.mFirstSigma2.IsNull());
        EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

        // Abandon the initiator handshake, closing its ExchangeContext.
        loopbackDelegate.mInitiatorAbandoned = true;
        pairingCommissioner.reset();
        if (retainInitiatorSession)
        {
            EXPECT_TRUE(retainedSession);
        }

        // First orphaned Sigma2 arrives; its StatusReport is dropped on the wire, and the unused
        // UnauthenticatedSession is evicted from UnauthenticatedSessionTable.
        System::PacketBufferHandle retrySigma2First = loopbackDelegate.mFirstSigma2.CloneData();
        ASSERT_FALSE(retrySigma2First.IsNull());
        GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(retrySigma2First));
        ServiceEvents();

        EXPECT_FALSE(retainedSession);
        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 1u);
        EXPECT_EQ(loopbackDelegate.mValidFailureStatusReportCount, 1u);
        EXPECT_EQ(loopbackDelegate.mPostAbandonStandaloneAckCount, 0u);
        EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

        // Responder retransmits the exact same Sigma2 packet (identical message counter). Because
        // the unused UnauthenticatedSession was evicted, it is answered with a second failure
        // StatusReport rather than a duplicate StandaloneAck, aborting the half-open responder.
        System::PacketBufferHandle retrySigma2Second = loopbackDelegate.mFirstSigma2.CloneData();
        ASSERT_FALSE(retrySigma2Second.IsNull());
        GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(retrySigma2Second));
        ServiceEvents();

        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 2u);
        EXPECT_EQ(loopbackDelegate.mValidFailureStatusReportCount, 2u);
        EXPECT_EQ(loopbackDelegate.mPostAbandonStandaloneAckCount, 0u);
        EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kInitialized);
    }
}

// Verifies that while an initiator has an active open ExchangeContext (X1) on an
// UnauthenticatedSession (E1), an orphaned CASE_Sigma2 matching E1 on a different ExchangeId
// (X2 != X1) is answered with a failure StatusReport on X2 WITHOUT evicting E1, allowing X1's
// legitimate CASE handshake to complete.
TEST_F(TestCASESession, OrphanSigma2OnDifferentExchangeDoesNotEvictLiveHandshakeSession)
{
    TestCASESecurePairingDelegate delegateCommissioner;
    auto pairingCommissioner = chip::Platform::MakeUnique<CASESession>();
    ASSERT_NE(pairingCommissioner, nullptr);
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback = GetLoopback();
    OrphanSigma2StatusReportLossDelegate loopbackDelegate(loopback, /* dropFirstStatusReport = */ false);
    auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner.get());
    ASSERT_NE(contextCommissioner, nullptr);

    const uint16_t liveExchangeId   = contextCommissioner->GetExchangeId();
    const uint16_t orphanExchangeId = static_cast<uint16_t>(liveExchangeId ^ 0xFFFFu);
    ASSERT_NE(orphanExchangeId, liveExchangeId);
    const NodeId initiatorEphNodeId =
        contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->GetEphemeralInitiatorNodeID();

    ReliableMessageProtocolConfig fastMrpConfig(System::Clock::Milliseconds32(64), System::Clock::Milliseconds32(64));
    EXPECT_EQ(pairingCommissioner->EstablishSession(GetSecureSessionManager(), &gCommissionerFabrics,
                                                    ScopedNodeId{ Node01_01, gCommissionerFabricIndex }, contextCommissioner,
                                                    nullptr, nullptr, &delegateCommissioner, MakeOptional(fastMrpConfig)),
              CHIP_NO_ERROR);
    ServiceEvents();

    // First legitimate Sigma2 on X1 was dropped, keeping X1 open in State::kSentSigma1 on E1.
    ASSERT_EQ(loopbackDelegate.mSigma2Count, 1u);
    EXPECT_EQ(pairingCommissioner->GetState(), CASESession::State::kSentSigma1);
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

    // Inject an orphaned CASE_Sigma2 targeting E1 on a different exchange (X2 != X1). Use a
    // counter 50 below the responder's Sigma2 counter so the responder's upcoming retransmission
    // on X1 advances the unencrypted peer counter cleanly as a future counter.
    {
        System::PacketBufferHandle orphanSigma2 = System::PacketBufferHandle::New(64);
        ASSERT_FALSE(orphanSigma2.IsNull());

        PayloadHeader payloadHeader;
        payloadHeader.SetExchangeID(orphanExchangeId)
            .SetMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2)
            .SetInitiator(false)
            .SetNeedsAck(true);
        ASSERT_EQ(payloadHeader.EncodeBeforeData(orphanSigma2), CHIP_NO_ERROR);

        PacketHeader packetHeader;
        packetHeader.SetSessionId(0)
            .SetSessionType(Header::SessionType::kUnicastSession)
            .SetMessageCounter(loopbackDelegate.mFirstSigma2Counter - 50u)
            .SetDestinationNodeId(initiatorEphNodeId);
        ASSERT_EQ(packetHeader.EncodeBeforeData(orphanSigma2), CHIP_NO_ERROR);

        GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(orphanSigma2));
        ServiceEvents();
    }

    // A failure StatusReport was sent on X2, while E1 remains active and bound to X1.
    EXPECT_EQ(loopbackDelegate.mStatusReportCount, 1u);
    EXPECT_EQ(loopbackDelegate.mValidFailureStatusReportCount, 1u);
    EXPECT_EQ(loopbackDelegate.mLastStatusReportExchangeId, orphanExchangeId);
    ASSERT_TRUE(contextCommissioner->HasSessionHandle());
    EXPECT_TRUE(contextCommissioner->GetSessionHandle()->IsActiveSession());
    EXPECT_FALSE(contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession()->IsMarkedForEviction());

    // Allow the responder's MRP retransmission of X1's legitimate Sigma2 to complete the handshake.
    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(5000), [&] { return delegateCommissioner.mNumPairingComplete >= 1; });
    ServiceEvents();

    EXPECT_EQ(delegateCommissioner.mNumPairingComplete, 1u);
    EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
    ASSERT_TRUE(delegateCommissioner.GetSessionHolder());
    EXPECT_TRUE(delegateCommissioner.GetSessionHolder()->AsSecureSession()->IsActiveSession());
}

TEST_F(TestCASESession, UnknownInitiatorOrphanIgnoredWithoutMessageDelegate)
{
    auto & loopback            = GetLoopback();
    loopback.mSentMessageCount = 0;

    auto restoreMessageDelegate = ScopeExit([&] { GetSecureSessionManager().SetMessageDelegate(&GetExchangeManager()); });
    GetSecureSessionManager().SetMessageDelegate(nullptr);

    System::PacketBufferHandle msg = System::PacketBufferHandle::New(64);
    ASSERT_FALSE(msg.IsNull());

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(4322)
        .SetMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2)
        .SetInitiator(false)
        .SetNeedsAck(true);
    ASSERT_EQ(payloadHeader.EncodeBeforeData(msg), CHIP_NO_ERROR);

    PacketHeader packetHeader;
    packetHeader.SetSessionId(kMsgUnicastSessionIdUnsecured)
        .SetSessionType(Header::SessionType::kUnicastSession)
        .SetMessageCounter(200)
        .SetDestinationNodeId(Node01_01);
    ASSERT_EQ(packetHeader.EncodeBeforeData(msg), CHIP_NO_ERROR);

    GetSecureSessionManager().OnMessageReceived(Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6)),
                                                std::move(msg));
    ServiceEvents();

    EXPECT_EQ(loopback.mSentMessageCount, 0u);
}

TEST_F(TestCASESession, ExchangeManagerIgnoresOrphanOnResponderSessionAndEncryptedHeader)
{
    auto & loopback                       = GetLoopback();
    const Transport::PeerAddress peerAddr = Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6));

    DuplicateSigma2LoopbackDelegate loopbackDelegate;
    auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    Transport::UnauthenticatedSessionTable<2> sessionTable;
    Optional<SessionHandle> responderSession = sessionTable.FindOrAllocateResponder(Node01_02, GetDefaultMRPConfig(), peerAddr);
    ASSERT_TRUE(responderSession.HasValue());
    Optional<SessionHandle> initiatorSession = sessionTable.AllocInitiator(Node01_01, peerAddr, GetDefaultMRPConfig());
    ASSERT_TRUE(initiatorSession.HasValue());
    auto releaseSessions = ScopeExit([&] {
        initiatorSession.ClearValue();
        responderSession.ClearValue();
    });

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(7777)
        .SetMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2)
        .SetInitiator(false)
        .SetNeedsAck(true);

    SessionMessageDelegate & exchangeMsgDelegate = GetExchangeManager();

    // 1. Responder-role UnauthenticatedSession must not be rejected or evicted even when DestinationNodeId is set.
    {
        loopbackDelegate.ResetCounts();
        PacketHeader packetHeader;
        packetHeader.SetSessionId(kMsgUnicastSessionIdUnsecured)
            .SetSessionType(Header::SessionType::kUnicastSession)
            .SetMessageCounter(55)
            .SetDestinationNodeId(Node01_01);

        System::PacketBufferHandle msg = System::PacketBufferHandle::New(0);
        ASSERT_FALSE(msg.IsNull());
        exchangeMsgDelegate.OnMessageReceived(packetHeader, payloadHeader, responderSession.Value(),
                                              SessionMessageDelegate::DuplicateMessage::No, std::move(msg));
        ServiceEvents();

        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
        EXPECT_EQ(loopbackDelegate.mStandaloneAckCount, 1u);
        EXPECT_TRUE(responderSession.Value()->IsActiveSession());
    }

    // 2. Encrypted PacketHeader must not trigger an unauthenticated orphan StatusReport or eviction.
    {
        loopbackDelegate.ResetCounts();
        PacketHeader encryptedHeader;
        encryptedHeader.SetSessionId(1)
            .SetSessionType(Header::SessionType::kUnicastSession)
            .SetMessageCounter(56)
            .SetDestinationNodeId(Node01_01);

        System::PacketBufferHandle msg = System::PacketBufferHandle::New(0);
        ASSERT_FALSE(msg.IsNull());
        exchangeMsgDelegate.OnMessageReceived(encryptedHeader, payloadHeader, initiatorSession.Value(),
                                              SessionMessageDelegate::DuplicateMessage::No, std::move(msg));
        ServiceEvents();

        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
        EXPECT_EQ(loopbackDelegate.mStandaloneAckCount, 1u);
        EXPECT_TRUE(initiatorSession.Value()->IsActiveSession());
    }
}

class OrphanSigma2SendErrorDelegate : public Testing::LoopbackTransportDelegate
{
public:
    explicit OrphanSigma2SendErrorDelegate(Testing::LoopbackTransport & loopback) : mLoopback(loopback) {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        PayloadHeader payloadHeader;
        System::PacketBufferHandle payload;
        VerifyOrReturn(DecodeUnsecuredPayloadHeader(message, payloadHeader, nullptr, &payload));
        VerifyOrReturn(payloadHeader.HasProtocol(Protocols::SecureChannel::Id));

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2))
        {
            if (mFirstSigma2.IsNull())
            {
                mFirstSigma2                                = message.CloneData();
                mPeerAddress                                = Testing::LoopbackTransport::LoopbackPeer(peer);
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
            return;
        }

        if (!mObservePostAbandon)
        {
            return;
        }

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportAttempts;
            if (mFailStatusReport)
            {
                mLoopback.mNumMessagesToAllowBeforeError = 0;
                mLoopback.mMessageSendError              = kFatalSendErrorNotRemappedToSuccessByMapSendError;
                return;
            }
            mLoopback.mMessageSendError = CHIP_NO_ERROR;
            ++mStatusReportSucceeded;
            Protocols::SecureChannel::StatusReport report;
            if (report.Parse(std::move(payload)) == CHIP_NO_ERROR &&
                report.GetGeneralCode() == Protocols::SecureChannel::GeneralStatusCode::kFailure &&
                report.GetProtocolId() == Protocols::SecureChannel::Id &&
                report.GetProtocolCode() == Protocols::SecureChannel::kProtocolCodeInvalidParam)
            {
                ++mValidFailureStatusReportSucceeded;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StandaloneAck))
        {
            ++mStandaloneAckAttempts;
            if (mFailStandaloneAck)
            {
                mLoopback.mNumMessagesToAllowBeforeError = 0;
                mLoopback.mMessageSendError              = kFatalSendErrorNotRemappedToSuccessByMapSendError;
                return;
            }
            mLoopback.mMessageSendError = CHIP_NO_ERROR;
            ++mStandaloneAckSucceeded;
        }
    }

    System::PacketBufferHandle mFirstSigma2;
    Transport::PeerAddress mPeerAddress;
    bool mObservePostAbandon                    = false;
    bool mFailStatusReport                      = false;
    bool mFailStandaloneAck                     = false;
    uint32_t mStatusReportAttempts              = 0;
    uint32_t mStatusReportSucceeded             = 0;
    uint32_t mValidFailureStatusReportSucceeded = 0;
    uint32_t mStandaloneAckAttempts             = 0;
    uint32_t mStandaloneAckSucceeded            = 0;

private:
    Testing::LoopbackTransport & mLoopback;
};

TEST_F(TestCASESession, OrphanSigma2SendErrorStillEvictsUnusedUnauthSession)
{
    TestCASESecurePairingDelegate delegateCommissioner;
    auto pairingCommissioner = chip::Platform::MakeUnique<CASESession>();
    ASSERT_NE(pairingCommissioner, nullptr);
    pairingCommissioner->SetGroupDataProvider(&gCommissionerGroupDataProvider);

    auto & loopback = GetLoopback();
    loopback.Reset();
    OrphanSigma2SendErrorDelegate loopbackDelegate(loopback);
    auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
    auto clearLoopbackDelegate = ScopeExit([&] {
        loopback.mMessageSendError = CHIP_NO_ERROR;
        loopback.SetLoopbackTransportDelegate(nullptr);
    });
    loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

    EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                           nullptr, nullptr, &gDeviceGroupDataProvider),
              CHIP_NO_ERROR);

    ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(pairingCommissioner.get());
    ASSERT_NE(contextCommissioner, nullptr);

    // Hold the initiator UnauthenticatedSession so ExchangeManager::OnMessageReceived handles the orphan.
    SessionHolder retainedSession(contextCommissioner->GetSessionHandle());
    ASSERT_TRUE(retainedSession);

    EXPECT_EQ(pairingCommissioner->EstablishSession(
                  GetSecureSessionManager(), &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                  contextCommissioner, nullptr, nullptr, &delegateCommissioner, Optional<ReliableMessageProtocolConfig>::Missing()),
              CHIP_NO_ERROR);
    ServiceEvents();

    ASSERT_FALSE(loopbackDelegate.mFirstSigma2.IsNull());
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

    pairingCommissioner.reset();
    ASSERT_TRUE(retainedSession);

    loopback.mSentMessageCount           = 0;
    loopbackDelegate.mObservePostAbandon = true;
    loopbackDelegate.mFailStatusReport   = true;

    System::PacketBufferHandle retryFirst = loopbackDelegate.mFirstSigma2.CloneData();
    ASSERT_FALSE(retryFirst.IsNull());
    GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(retryFirst));

    loopbackDelegate.mFailStatusReport = false;
    loopback.mMessageSendError         = CHIP_NO_ERROR;
    ServiceEvents();

    // StatusReport send failed: no StandaloneAck fallback is sent, and the idle session is still evicted.
    EXPECT_EQ(loopbackDelegate.mStatusReportAttempts, 1u);
    EXPECT_EQ(loopbackDelegate.mStatusReportSucceeded, 0u);
    EXPECT_EQ(loopbackDelegate.mStandaloneAckAttempts, 0u);
    EXPECT_EQ(loopbackDelegate.mStandaloneAckSucceeded, 0u);
    EXPECT_EQ(loopback.mSentMessageCount, 0u);
    EXPECT_FALSE(retainedSession);
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

    // Because the unused session was evicted even though sending failed, retransmitting the
    // identical Sigma2 (same message counter) allocates a temporary initiator session, emits a
    // failure StatusReport via an ephemeral exchange, and aborts the server handshake.
    const size_t sessionsBeforeRetry       = GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount();
    System::PacketBufferHandle retrySecond = loopbackDelegate.mFirstSigma2.CloneData();
    ASSERT_FALSE(retrySecond.IsNull());
    GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(retrySecond));
    ServiceEvents();

    EXPECT_EQ(loopbackDelegate.mStatusReportSucceeded, 1u);
    EXPECT_EQ(loopbackDelegate.mValidFailureStatusReportSucceeded, 1u);
    EXPECT_EQ(loopbackDelegate.mStandaloneAckAttempts, 0u);
    EXPECT_EQ(loopback.mSentMessageCount, 1u);
    EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kInitialized);
    // The temporary initiator session is evicted immediately (and on heap pools, the server's
    // responder unauthenticated session is also reclaimed when its exchange aborts).
    EXPECT_LE(GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount(), sessionsBeforeRetry);
}

TEST_F(TestCASESession, OrphanSigma2DiscardedWhenPoolsExhausted)
{
    using Protocols::SecureChannel::MsgType;

    auto & loopback                       = GetLoopback();
    const Transport::PeerAddress peerAddr = Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6));

    auto makeOrphanSigma2 = [](uint16_t exchangeId, uint32_t msgCounter) {
        System::PacketBufferHandle msg = System::PacketBufferHandle::New(0);
        if (msg.IsNull())
        {
            return msg;
        }
        PayloadHeader payloadHeader;
        payloadHeader.SetExchangeID(exchangeId).SetMessageType(MsgType::CASE_Sigma2).SetInitiator(false).SetNeedsAck(true);
        if (payloadHeader.EncodeBeforeData(msg) != CHIP_NO_ERROR)
        {
            return System::PacketBufferHandle();
        }
        PacketHeader packetHeader;
        packetHeader.SetSessionId(kMsgUnicastSessionIdUnsecured)
            .SetSessionType(Header::SessionType::kUnicastSession)
            .SetDestinationNodeId(Node01_01)
            .SetMessageCounter(msgCounter);
        if (packetHeader.EncodeBeforeData(msg) != CHIP_NO_ERROR)
        {
            return System::PacketBufferHandle();
        }
        return msg;
    };

#if !CHIP_SYSTEM_CONFIG_POOL_USE_HEAP
    // 1. When mContextPool is exhausted, an orphan Session Establishment Response on the no-context
    // path is cleanly discarded without crashing or leaking the temporary initiator session.
    {
        Optional<SessionHandle> holderSession =
            GetSecureSessionManager().CreateUnauthenticatedSession(peerAddr, GetDefaultMRPConfig());
        ASSERT_TRUE(holderSession.HasValue());

        std::vector<ExchangeContext *> contexts;
        auto cleanup = ScopeExit([&] {
            for (ExchangeContext * ec : contexts)
            {
                ec->Abort();
            }
            holderSession.ClearValue();
        });

        while (ExchangeContext * ec = GetExchangeManager().NewContext(holderSession.Value(), nullptr))
        {
            contexts.push_back(ec);
        }
        ASSERT_FALSE(contexts.empty());

        const size_t sessionsBefore = GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount();
        loopback.mSentMessageCount  = 0;

        System::PacketBufferHandle msg = makeOrphanSigma2(/* exchangeId = */ 8100, /* msgCounter = */ 900);
        ASSERT_FALSE(msg.IsNull());
        GetSecureSessionManager().OnMessageReceived(peerAddr, std::move(msg));
        ServiceEvents();

        EXPECT_EQ(loopback.mSentMessageCount, 0u);
        EXPECT_EQ(GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount(), sessionsBefore);
    }

    // 2. When mUnauthenticatedSessions is exhausted (all slots held with refcount > 0), an orphan
    // Session Establishment Response is cleanly discarded without crashing or sending any packet.
    {
        std::vector<SessionHandle> heldSessions;
        while (true)
        {
            Optional<SessionHandle> s = GetSecureSessionManager().CreateUnauthenticatedSession(peerAddr, GetDefaultMRPConfig());
            if (!s.HasValue())
            {
                break;
            }
            heldSessions.push_back(std::move(s.Value()));
        }
        ASSERT_FALSE(heldSessions.empty());

        const size_t sessionsBefore = GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount();
        loopback.mSentMessageCount  = 0;

        System::PacketBufferHandle msg = makeOrphanSigma2(/* exchangeId = */ 8101, /* msgCounter = */ 901);
        ASSERT_FALSE(msg.IsNull());
        GetSecureSessionManager().OnMessageReceived(peerAddr, std::move(msg));
        ServiceEvents();

        EXPECT_EQ(loopback.mSentMessageCount, 0u);
        EXPECT_EQ(GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount(), sessionsBefore);
    }
#else
    // On heap pools, verify the no-context path still cleanly discards and evicts when no pool cap is hit.
    const size_t sessionsBefore    = GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount();
    loopback.mSentMessageCount     = 0;
    System::PacketBufferHandle msg = makeOrphanSigma2(/* exchangeId = */ 8102, /* msgCounter = */ 902);
    ASSERT_FALSE(msg.IsNull());
    GetSecureSessionManager().OnMessageReceived(peerAddr, std::move(msg));
    ServiceEvents();
    EXPECT_EQ(loopback.mSentMessageCount, 1u);
    EXPECT_EQ(GetSecureSessionManager().GetAllocatedUnauthenticatedSessionCount(), sessionsBefore);
#endif // !CHIP_SYSTEM_CONFIG_POOL_USE_HEAP
}

class CASETimeoutRetransLoopbackDelegate : public Testing::LoopbackTransportDelegate
{
public:
    CASETimeoutRetransLoopbackDelegate(Testing::LoopbackTransport & loopback, Transport::UnauthenticatedSession * initiatorSession,
                                       System::Clock::Milliseconds32 longMrpInterval) :
        mLoopback(loopback),
        mInitiatorSession(initiatorSession), mLongMrpInterval(longMrpInterval)
    {}

    void WillSendMessage(const Transport::PeerAddress & peer, const System::PacketBufferHandle & message) override
    {
        PayloadHeader payloadHeader;
        System::PacketBufferHandle payload;
        VerifyOrReturn(DecodeUnsecuredPayloadHeader(message, payloadHeader, nullptr, &payload));
        VerifyOrReturn(payloadHeader.HasProtocol(Protocols::SecureChannel::Id));

        if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma1))
        {
            ++mSigma1Count;
            if (mInitiatorSession != nullptr)
            {
                // ExchangeContext already armed the short response timer before dispatching Sigma1;
                // lengthen the remote MRP backoff before StartRetransmision() runs so Sigma1 stays
                // in mRetransTable when NotifyResponseTimeout fires.
                mInitiatorSession->SetRemoteSessionParameters(
                    SessionParameters(ReliableMessageProtocolConfig(mLongMrpInterval, mLongMrpInterval)));
                mInitiatorSession = nullptr;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::CASE_Sigma2))
        {
            ++mSigma2Count;
            if (mFirstSigma2.IsNull())
            {
                mFirstSigma2 = message.CloneData();
                mPeerAddress = Testing::LoopbackTransport::LoopbackPeer(peer);
            }
            if (mDropSigma2)
            {
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
        {
            ++mStatusReportCount;
            Protocols::SecureChannel::StatusReport report;
            if (report.Parse(std::move(payload)) == CHIP_NO_ERROR &&
                report.GetGeneralCode() == Protocols::SecureChannel::GeneralStatusCode::kFailure &&
                report.GetProtocolId() == Protocols::SecureChannel::Id &&
                report.GetProtocolCode() == Protocols::SecureChannel::kProtocolCodeInvalidParam)
            {
                ++mValidFailureStatusReportCount;
            }
        }
        else if (payloadHeader.HasMessageType(Protocols::SecureChannel::MsgType::StandaloneAck))
        {
            if (mDropSigma2)
            {
                // Drop any standalone ACK emitted by the responder before Sigma2 so Sigma1 remains
                // unacknowledged in mRetransTable until the response timeout fires.
                mLoopback.mNumMessagesToAllowBeforeDropping = 0;
                mLoopback.mNumMessagesToDrop                = 1;
            }
            if (mCountStandaloneAcks)
            {
                ++mPostTimeoutStandaloneAckCount;
            }
        }
    }

    System::PacketBufferHandle mFirstSigma2;
    Transport::PeerAddress mPeerAddress;
    bool mDropSigma2                        = true;
    bool mCountStandaloneAcks               = false;
    uint32_t mSigma1Count                   = 0;
    uint32_t mSigma2Count                   = 0;
    uint32_t mStatusReportCount             = 0;
    uint32_t mValidFailureStatusReportCount = 0;
    uint32_t mPostTimeoutStandaloneAckCount = 0;

private:
    Testing::LoopbackTransport & mLoopback;
    Transport::UnauthenticatedSession * mInitiatorSession;
    System::Clock::Milliseconds32 mLongMrpInterval;
};

TEST_F(TestCASESession, OnResponseTimeoutClearsRetransTableSoLateSigma2TriggersStatusReport)
{
    constexpr System::Clock::Milliseconds32 kShortMrpInterval(50);

    for (bool retainInitiatorSession : { false, true })
    {
        const System::Clock::Timestamp startTime = System::SystemClock().GetMonotonicTimestamp();
        System::Clock::Internal::RAIIMockClock mockClock;
        mockClock.SetMonotonic(startTime);

        OverrideLocalMRPConfig(kShortMrpInterval, kShortMrpInterval);
        auto clearMrpOverride = ScopeExit([] { ClearLocalMRPConfigOverride(); });

        const size_t initialActiveExchanges = GetExchangeManager().GetNumActiveExchanges();

        TestCASESecurePairingDelegate delegateCommissioner;
        CASESession pairingCommissioner;
        pairingCommissioner.SetGroupDataProvider(&gCommissionerGroupDataProvider);

        ExchangeContext * contextCommissioner = NewUnauthenticatedExchangeToBob(&pairingCommissioner);
        ASSERT_NE(contextCommissioner, nullptr);
        auto * initiatorUnauth = contextCommissioner->GetSessionHandle()->AsUnauthenticatedSession();
        initiatorUnauth->SetRemoteSessionParameters(
            SessionParameters(ReliableMessageProtocolConfig(kShortMrpInterval, kShortMrpInterval)));
        const System::Clock::Timeout expectedTimeout = contextCommissioner->GetSessionHandle()->ComputeRoundTripTimeout(
            System::Clock::Seconds16(2), /* isFirstMessageOnExchange = */ true);
        const System::Clock::Milliseconds32 longMrpInterval =
            std::chrono::duration_cast<System::Clock::Milliseconds32>(expectedTimeout) + System::Clock::Seconds16(60);

        SessionHolder retainedSession;
        if (retainInitiatorSession)
        {
            retainedSession.Grab(contextCommissioner->GetSessionHandle());
        }

        auto & loopback = GetLoopback();
        loopback.Reset();
        CASETimeoutRetransLoopbackDelegate loopbackDelegate(loopback, initiatorUnauth, longMrpInterval);
        auto shutdownServer        = ScopeExit([] { gPairingServer.Shutdown(); });
        auto clearLoopbackDelegate = ScopeExit([&] { loopback.SetLoopbackTransportDelegate(nullptr); });
        loopback.SetLoopbackTransportDelegate(&loopbackDelegate);

        EXPECT_EQ(gPairingServer.ListenForSessionEstablishment(&GetExchangeManager(), &GetSecureSessionManager(), &gDeviceFabrics,
                                                               nullptr, nullptr, &gDeviceGroupDataProvider),
                  CHIP_NO_ERROR);

        EXPECT_EQ(pairingCommissioner.EstablishSession(
                      GetSecureSessionManager(), &gCommissionerFabrics, ScopedNodeId{ Node01_01, gCommissionerFabricIndex },
                      contextCommissioner, nullptr, nullptr, &delegateCommissioner,
                      MakeOptional(ReliableMessageProtocolConfig(kShortMrpInterval, kShortMrpInterval))),
                  CHIP_NO_ERROR);
        ServiceEvents();

        ASSERT_EQ(loopbackDelegate.mSigma1Count, 1u);
        ASSERT_EQ(loopbackDelegate.mSigma2Count, 1u);
        ASSERT_FALSE(loopbackDelegate.mFirstSigma2.IsNull());
        ASSERT_TRUE(contextCommissioner->IsWaitingForAck());
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), initialActiveExchanges + 2u);
        EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 0u);
        EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

        // Trigger the genuine response timeout while CASE_Sigma1 is still waiting for an ACK in mRetransTable.
        mockClock.AdvanceMonotonic(expectedTimeout + System::Clock::Milliseconds32(100));
        ServiceEvents();

        EXPECT_EQ(delegateCommissioner.mNumPairingErrors, 1u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), initialActiveExchanges + 1u);
        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 0u);
        EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kSentSigma2);

        // Delivering the late Sigma2 must trigger a failure StatusReport (not a StandaloneAck-only drop)
        // and immediately abort the responder.
        loopbackDelegate.mDropSigma2          = false;
        loopbackDelegate.mCountStandaloneAcks = true;
        System::PacketBufferHandle lateSigma2 = loopbackDelegate.mFirstSigma2.CloneData();
        ASSERT_FALSE(lateSigma2.IsNull());
        GetSecureSessionManager().OnMessageReceived(loopbackDelegate.mPeerAddress, std::move(lateSigma2));
        ServiceEvents();

        EXPECT_EQ(loopbackDelegate.mStatusReportCount, 1u);
        EXPECT_EQ(loopbackDelegate.mValidFailureStatusReportCount, 1u);
        EXPECT_EQ(loopbackDelegate.mPostTimeoutStandaloneAckCount, 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), initialActiveExchanges);
        EXPECT_EQ(gPairingServer.GetSession().GetState(), CASESession::State::kInitialized);
    }
}

} // namespace chip
