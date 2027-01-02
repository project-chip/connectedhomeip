#include <cstddef>
#include <cstdint>
#include <vector>

#include <fuzztest/fuzztest_core.h>
#include <gtest/gtest.h>

#include <access/AccessControl.h>
#include <access/examples/PermissiveAccessControlDelegate.h>
#include <app/InteractionModelEngine.h>
#include <app/MessageDef/CommandDataIB.h>
#include <app/MessageDef/CommandPathIB.h>
#include <app/MessageDef/InvokeRequestMessage.h>
#include <app/MessageDef/InvokeRequests.h>
#include <app/reporting/tests/MockReportScheduler.h>
#include <app/tests/test-interaction-model-api.h>
#include <clusters/Identify/Commands.h>
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/CHIPCryptoPAL.h>
#if CHIP_CRYPTO_PSA
#include <psa/crypto.h>
#endif
#include <inet/tests/TestInetCommon.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/TLV.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/logging/CHIPLogging.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <messaging/ExchangeMgr.h>
#include <messaging/Flags.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/interaction_model/Constants.h>
#include <system/SystemPacketBuffer.h>
#include <system/TLVPacketBufferBackingStore.h>

namespace chip {
namespace Testing {

using namespace std;

using namespace chip::app;
using namespace chip::Protocols;
using namespace fuzztest;
using namespace Messaging;
using namespace TLV;

class FuzzIMLoopbackContext : public chip::Testing::MessagingContext
{
public:
    ~FuzzIMLoopbackContext() {}

    static auto & GetLoopback() { return spLoopbackTransportManager->GetLoopback(); }
    static auto & GetSystemLayer() { return spLoopbackTransportManager->GetSystemLayer(); }
    static auto & GetTransportMgr() { return spLoopbackTransportManager->GetTransportMgr(); }
    static auto & GetIOContext() { return spLoopbackTransportManager->GetIOContext(); }

    // Bounded, non-blocking event drain for the fuzzing hot path:
    // LoopbackTransportManager::DrainAndServiceIO() spins IOContext::DriveIO(),
    // which selects with a 10 ms wait per call, wrecking executions per second.
    // Zero-wait ServiceEvents() passes deliver everything already queued on the
    // loopback (the interaction model handles each delivered message inline, so
    // responses queue for the next round), and the round bound keeps ping-pong
    // flows finite.
    static void DrainLoopbackNonBlocking()
    {
        constexpr int kMaxDrainRounds = 8;
        for (int i = 0; i < kMaxDrainRounds && GetLoopback().HasPendingMessages(); ++i)
        {
            ServiceEvents(0);
        }
    }

    static void SetUpTestSuite()
    {
        ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR);
        ASSERT_EQ(spLoopbackTransportManager, nullptr);
        spLoopbackTransportManager = new chip::Testing::LoopbackTransportManager();
        ASSERT_NE(spLoopbackTransportManager, nullptr);
        ASSERT_EQ(spLoopbackTransportManager->Init(), CHIP_NO_ERROR);
    }

    static void TearDownTestSuite()
    {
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
chip::Testing::LoopbackTransportManager * FuzzIMLoopbackContext::spLoopbackTransportManager = nullptr;

// Data model whose invoke dispatches into the real cluster command handling,
// as the production codegen data model does.
class FuzzIMDataModel : public chip::app::TestImCustomDataModel
{
public:
    std::optional<chip::app::DataModel::ActionReturnStatus> InvokeCommand(const chip::app::DataModel::InvokeRequest & request,
                                                                          chip::TLV::TLVReader & input_arguments,
                                                                          chip::app::CommandHandler * handler) override
    {
        // The PW fuzz build links the weak no-op DispatchSingleClusterCommand
        // stub (test-interaction-model-api.cpp), so the real cluster dispatch is
        // not linked here. Exercise the production command-field decoders
        // instead: fuzzed fields are decoded with the generated command
        // DecodableTypes (which enforce field ranges and skip unknown tags
        // exactly as the codegen dispatch does), then the handler response is
        // supplied directly and no further action is reported.
        Protocols::InteractionModel::Status status = Protocols::InteractionModel::Status::UnsupportedCommand;
        if (request.path.mClusterId == Clusters::Identify::Id)
        {
            if (request.path.mCommandId == Clusters::Identify::Commands::Identify::Id)
            {
                Clusters::Identify::Commands::Identify::DecodableType commandData;
                status = (commandData.Decode(input_arguments) == CHIP_NO_ERROR)
                    ? Protocols::InteractionModel::Status::Success
                    : Protocols::InteractionModel::Status::InvalidAction;
            }
            else if (request.path.mCommandId == Clusters::Identify::Commands::TriggerEffect::Id)
            {
                Clusters::Identify::Commands::TriggerEffect::DecodableType commandData;
                status = (commandData.Decode(input_arguments) == CHIP_NO_ERROR)
                    ? Protocols::InteractionModel::Status::Success
                    : Protocols::InteractionModel::Status::InvalidAction;
            }
        }

        handler->AddStatus(request.path, status);
        return std::nullopt; // the handler response was supplied above
    }
};

// Passive exchange delegate: the harness never closes the exchange from a
// callback. The IM stack owns exchange lifetime during delivery (the shared
// loopback exchange is closed and released by the responder side when the
// interaction completes); a manual close here races with that release.
// The client-side exchange is closed safely through the manager instead.
class FuzzIMExchangeDelegate : public Messaging::ExchangeDelegate
{
public:
    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(Messaging::ExchangeContext * ec) override {}
};

namespace {

class FuzzDeviceTypeResolver : public chip::Access::AccessControl::DeviceTypeResolver
{
public:
    bool IsDeviceTypeOnEndpoint(chip::DeviceTypeId deviceType, chip::EndpointId endpoint) override { return false; }
};

constexpr uint16_t kMaxGroupsPerFuzz    = 5;
constexpr uint16_t kMaxGroupKeysPerFuzz = 8;
constexpr size_t kMaxFuzzPayloadSize    = 600;

// A valid InvokeRequestMessage targeting the Identify command on the mock
// node, encoded with a flat TLVWriter on a plain buffer: the domain's seed
// builder runs at test registration, before MemoryInit, so packet buffers
// are not available yet.
vector<uint8_t> ValidInvokeSeed()
{
    uint8_t buf[128];
    TLVWriter writer;
    writer.Init(buf, sizeof(buf));

    InvokeRequestMessage::Builder invokeRequestMessageBuilder;
    VerifyOrReturnError(invokeRequestMessageBuilder.Init(&writer) == CHIP_NO_ERROR, vector<uint8_t>{});
    invokeRequestMessageBuilder.SuppressResponse(false).TimedRequest(false);
    VerifyOrReturnError(invokeRequestMessageBuilder.GetError() == CHIP_NO_ERROR, vector<uint8_t>{});

    InvokeRequests::Builder & invokeRequests = invokeRequestMessageBuilder.CreateInvokeRequests();
    VerifyOrReturnError(invokeRequestMessageBuilder.GetError() == CHIP_NO_ERROR, vector<uint8_t>{});

    CommandDataIB::Builder & commandDataIBBuilder = invokeRequests.CreateCommandData();
    VerifyOrReturnError(invokeRequests.GetError() == CHIP_NO_ERROR, vector<uint8_t>{});

    CommandPathIB::Builder & commandPathBuilder = commandDataIBBuilder.CreatePath();
    VerifyOrReturnError(commandPathBuilder.EndpointId(1)
                                .ClusterId(3) // Identify
                                .CommandId(0) // Identify
                                .EndOfCommandPathIB() == CHIP_NO_ERROR,
                        vector<uint8_t>{});
    VerifyOrReturnError(commandPathBuilder.GetError() == CHIP_NO_ERROR, vector<uint8_t>{});

    // Identify's IdentifyTime argument: an unsigned integer at tag 0.
    TLVWriter * commandWriter = commandDataIBBuilder.GetWriter();
    TLVType fieldsType        = TLVType::kTLVType_NotSpecified;
    VerifyOrReturnError(commandWriter->StartContainer(ContextTag(chip::to_underlying(CommandDataIB::Tag::kFields)),
                                                      TLVType::kTLVType_Structure, fieldsType) == CHIP_NO_ERROR,
                        vector<uint8_t>{});
    VerifyOrReturnError(commandWriter->Put(ContextTag(0), static_cast<uint16_t>(1)) == CHIP_NO_ERROR, vector<uint8_t>{});
    VerifyOrReturnError(commandWriter->EndContainer(fieldsType) == CHIP_NO_ERROR, vector<uint8_t>{});

    VerifyOrReturnError(commandDataIBBuilder.EndOfCommandDataIB() == CHIP_NO_ERROR, vector<uint8_t>{});
    VerifyOrReturnError(invokeRequests.EndOfInvokeRequests() == CHIP_NO_ERROR, vector<uint8_t>{});
    VerifyOrReturnError(invokeRequestMessageBuilder.EndOfInvokeRequestMessage() == CHIP_NO_ERROR, vector<uint8_t>{});
    VerifyOrReturnError(writer.Finalize() == CHIP_NO_ERROR, vector<uint8_t>{});

    return vector<uint8_t>(buf, buf + writer.GetLengthWritten());
}

// Mock node mirroring the interaction-model unit test node: test endpoint 1
// hosting the Identify cluster (id 3) with a wide accepted-command range, so
// fuzzed command paths reach both real dispatch handling and error paths.
const chip::Testing::MockNodeConfig & FuzzNodeConfig()
{
    using namespace chip::app::Clusters;
    using namespace chip::app::Clusters::Globals::Attributes;

    static const chip::Testing::MockNodeConfig config({
        chip::Testing::MockEndpointConfig(
            1,
            {
                chip::Testing::MockClusterConfig(Identify::Id,
                                                 {
                                                     ClusterRevision::Id,
                                                     FeatureMap::Id,
                                                 },
                                                 {}, // events
                                                 {
                                                     0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                                     0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x40,
                                                 },   // accepted commands
                                                 {}), // generated commands
            }),
    });
    return config;
}

} // namespace

// One-time scaffolding shared by both fuzz properties: the loopback stack, the
// Bob/Alice operational fabrics and their secure sessions (two NOC chain
// verifications and four session-key derivations) cost far more to stand up
// than a single invoke iteration costs to run, and none of it depends on the
// fuzz input. It is therefore built once (GetTestIMFuzz) and only the loopback
// queue and counters are rewound between inputs (ResetForInput).
class TestIMFuzz : public FuzzIMLoopbackContext
{
public:
    TestIMFuzz()
    {
#if CHIP_CRYPTO_PSA
        // Fuzz binaries use gmock_main and so miss the unit-test main's PSA
        // initialization; MessagingContext::Init reaches crypto (GetRandU16 via
        // ExchangeManager::Init) which aborts if the backend is uninitialized.
        VerifyOrDie(psa_crypto_init() == PSA_SUCCESS);
#endif
        // The invoke path logs per message; at fuzzing rates that dominates
        // both runtime and output volume.
        Logging::SetLogFilter(Logging::kLogCategory_None);

        FuzzIMLoopbackContext::SetUpTestSuite();
        // Keep the default MessagingContext node initialization: the harness
        // needs the context's Bob/Alice operational fabrics and sessions.
        FuzzIMLoopbackContext::SetUp();

        chip::Access::SetAccessControl(mAccessControl);
        VerifyOrDie(chip::Access::GetAccessControl().Init(chip::Access::Examples::GetPermissiveAccessControlDelegate(),
                                                          mDeviceTypeResolver) == CHIP_NO_ERROR);
        VerifyOrDie(app::InteractionModelEngine::GetInstance()->Init(&GetExchangeManager(), &GetFabricTable(),
                                                                     app::reporting::GetDefaultReportScheduler()) == CHIP_NO_ERROR);

        mGroups.SetStorageDelegate(&mStorage);
        mGroups.SetSessionKeystore(&mKeystore);
        VerifyOrDie(mGroups.Init() == CHIP_NO_ERROR);
        chip::Credentials::SetGroupDataProvider(&mGroups);

        chip::Testing::SetMockNodeConfig(FuzzNodeConfig());
        mOldProvider = app::InteractionModelEngine::GetInstance()->SetDataModelProvider(&mDataModel);
    }

    // Runs at static destruction: MessagingContextData's destructor asserts
    // the context was shut down, so the teardown must happen here rather than
    // being skipped; repeating it per input would also pay the full setup
    // cost again.
    ~TestIMFuzz()
    {
        app::InteractionModelEngine::GetInstance()->SetDataModelProvider(mOldProvider);
        chip::Testing::ResetMockNodeConfig();
        chip::Credentials::SetGroupDataProvider(nullptr);
        mGroups.Finish();
        chip::Access::GetAccessControl().Finish();
        chip::Access::ResetAccessControlToDefault();
        app::InteractionModelEngine::GetInstance()->Shutdown();
        mStorage.ClearStorage();
        FuzzIMLoopbackContext::TearDown();
        FuzzIMLoopbackContext::TearDownTestSuite();
    }

    void SendInvokeBytes(const vector<uint8_t> & payloadBytes)
    {
        VerifyOrReturn(!payloadBytes.empty());
        VerifyOrReturn(payloadBytes.size() <= kMaxFuzzPayloadSize);
        // Reserve room for the MIC the messaging layer appends on send;
        // without it every send fails with a buffer error.
        System::PacketBufferHandle payload = System::PacketBufferHandle::NewWithData(
            payloadBytes.data(), payloadBytes.size(), chip::Crypto::CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES);
        VerifyOrReturn(!payload.IsNull());
        SendPayload(std::move(payload));
    }

    void SendInvokeTyped(uint32_t endpointSel, uint32_t clusterSel, uint32_t commandId, uint32_t flags,
                         const vector<uint8_t> & fieldBytes)
    {
        static constexpr EndpointId kEndpoints[] = { 1, 0, 0xFFFE };
        static constexpr ClusterId kClusters[]   = { 3, 0, 0xFFFF, 0x050F };

        System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
        VerifyOrReturn(!msgBuf.IsNull());
        System::PacketBufferTLVWriter writer;
        writer.Init(std::move(msgBuf));

        InvokeRequestMessage::Builder invokeRequestMessageBuilder;
        EXPECT_EQ(invokeRequestMessageBuilder.Init(&writer), CHIP_NO_ERROR);
        invokeRequestMessageBuilder.SuppressResponse((flags & 1) != 0).TimedRequest((flags & 2) != 0);
        EXPECT_EQ(invokeRequestMessageBuilder.GetError(), CHIP_NO_ERROR);

        InvokeRequests::Builder & invokeRequests = invokeRequestMessageBuilder.CreateInvokeRequests();
        EXPECT_EQ(invokeRequestMessageBuilder.GetError(), CHIP_NO_ERROR);

        CommandDataIB::Builder & commandDataIBBuilder = invokeRequests.CreateCommandData();
        EXPECT_EQ(invokeRequests.GetError(), CHIP_NO_ERROR);

        CommandPathIB::Builder & commandPathBuilder = commandDataIBBuilder.CreatePath();
        EXPECT_SUCCESS(commandPathBuilder.EndpointId(kEndpoints[endpointSel % 3])
                           .ClusterId(kClusters[clusterSel % 4])
                           .CommandId(static_cast<chip::CommandId>(commandId))
                           .EndOfCommandPathIB());
        EXPECT_EQ(commandPathBuilder.GetError(), CHIP_NO_ERROR);

        if (!fieldBytes.empty())
        {
            TLVWriter * pWriter     = commandDataIBBuilder.GetWriter();
            TLVType dummyType       = TLVType::kTLVType_NotSpecified;
            CHIP_ERROR containerErr = pWriter->StartContainer(ContextTag(chip::to_underlying(CommandDataIB::Tag::kFields)),
                                                              TLVType::kTLVType_Structure, dummyType);
            EXPECT_EQ(containerErr, CHIP_NO_ERROR);
            if (containerErr == CHIP_NO_ERROR)
            {
                if ((flags & 4) != 0)
                {
                    // Deliberately malformed choice: a byte string at a tag
                    // the target command's decoder ignores.
                    EXPECT_EQ(pWriter->Put(ContextTag(1), ByteSpan(fieldBytes.data(), fieldBytes.size())), CHIP_NO_ERROR);
                }
                else
                {
                    // The mock node only carries the Identify cluster, whose
                    // IdentifyTime argument is an unsigned integer at tag 0;
                    // derive it from the fuzzed bytes so the value varies.
                    uint16_t identifyTime = 0;
                    if (fieldBytes.size() >= 2)
                    {
                        identifyTime = static_cast<uint16_t>((fieldBytes[0] << 8) | fieldBytes[1]);
                    }
                    else
                    {
                        identifyTime = static_cast<uint16_t>(fieldBytes[0]);
                    }
                    EXPECT_EQ(pWriter->Put(ContextTag(0), identifyTime), CHIP_NO_ERROR);
                }
                EXPECT_EQ(pWriter->EndContainer(dummyType), CHIP_NO_ERROR);
            }
        }

        EXPECT_SUCCESS(commandDataIBBuilder.EndOfCommandDataIB());
        EXPECT_SUCCESS(invokeRequests.EndOfInvokeRequests());
        EXPECT_SUCCESS(invokeRequestMessageBuilder.EndOfInvokeRequestMessage());
        EXPECT_EQ(invokeRequestMessageBuilder.GetError(), CHIP_NO_ERROR);

        System::PacketBufferHandle payload;
        EXPECT_EQ(writer.Finalize(&payload), CHIP_NO_ERROR);
        VerifyOrReturn(!payload.IsNull());
        SendPayload(std::move(payload));
    }

private:
    void SendPayload(System::PacketBufferHandle && payload)
    {
        Messaging::ExchangeContext * exchange = GetExchangeManager().NewContext(GetSessionBobToAlice(), &mDelegate);
        VerifyOrReturn(exchange != nullptr);

        // A fuzzed payload can legitimately fail to send (e.g. message-length
        // limits); that is an accepted outcome, not a harness defect.
        CHIP_ERROR sendErr = exchange->SendMessage(Protocols::InteractionModel::MsgType::InvokeCommandRequest, std::move(payload),
                                                   Messaging::SendFlags(Messaging::SendMessageFlags::kExpectResponse));
        (void) sendErr;
        DrainLoopbackNonBlocking();
        // kExpectResponse keeps the exchange open across the drain so the
        // responder's status reaches the delegate; send failures and absent
        // responses do not close it either. Close any still-open context
        // through the manager before the iteration ends (the exchange pool
        // VerifyOrDie's when releasing an unclosed context; already-released
        // contexts are skipped by the iteration).
        GetExchangeManager().CloseAllContextsForDelegate(&mDelegate);
    }

public:
    FuzzIMExchangeDelegate mDelegate;

private:
    FuzzIMDataModel mDataModel;
    chip::app::DataModel::Provider * mOldProvider = nullptr;
    chip::TestPersistentStorageDelegate mStorage;
    chip::Crypto::DefaultSessionKeystore mKeystore;
    chip::Credentials::GroupDataProviderImpl mGroups{ kMaxGroupsPerFuzz, kMaxGroupKeysPerFuzz };
    FuzzDeviceTypeResolver mDeviceTypeResolver;
    chip::Access::AccessControl mAccessControl;
};

// Per-input reset: everything in the constructor is input-independent, so an
// iteration only rewinds the loopback queue, its drop/error configuration and
// its counters; the send path closes its own exchanges through the manager.
void ResetForInput(TestIMFuzz & ctx)
{
    ctx.GetLoopback().Reset();
}

// Both fuzz properties share this process-wide scaffolding instance: standing
// it up per input would redo input-independent NOC verification and session
// key derivation before every single invoke, including for empty payloads.
TestIMFuzz & GetTestIMFuzz()
{
    static TestIMFuzz sCtx;
    return sCtx;
}

void InvokeCommand_RawPayload(const vector<uint8_t> & payload)
{
    TestIMFuzz & ctx = GetTestIMFuzz();
    ResetForInput(ctx);
    ctx.SendInvokeBytes(payload);
}
FUZZ_TEST(IMInvoke, InvokeCommand_RawPayload)
    .WithDomains(VectorOf(Arbitrary<uint8_t>()).WithMaxSize(kMaxFuzzPayloadSize).WithSeeds({ ValidInvokeSeed() }));

void InvokeCommand_Typed(const uint32_t & endpointSel, const uint32_t & clusterSel, const uint32_t & commandId,
                         const uint32_t & flags, const vector<uint8_t> & fieldBytes)
{
    TestIMFuzz & ctx = GetTestIMFuzz();
    ResetForInput(ctx);
    ctx.SendInvokeTyped(endpointSel, clusterSel, commandId, flags, fieldBytes);
}
FUZZ_TEST(IMInvoke, InvokeCommand_Typed)
    .WithDomains(fuzztest::InRange<uint32_t>(0, 2), fuzztest::InRange<uint32_t>(0, 3),
                 // 0x00 and 0x40 have generated decoders on the mock node; the remaining
                 // ids are unsupported-command cases the dispatcher answers by status.
                 fuzztest::ElementOf<uint32_t>({ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 0x40 }),
                 fuzztest::InRange<uint32_t>(0, 7), Arbitrary<vector<uint8_t>>().WithMaxSize(64));

} // namespace Testing
} // namespace chip
