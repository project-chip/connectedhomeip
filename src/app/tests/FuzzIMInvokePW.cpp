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
#include <credentials/GroupDataProviderImpl.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/TLV.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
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
        DispatchSingleClusterCommand(request.path, input_arguments, handler);
        return std::nullopt; // handler status is set by the dispatch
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

// Mock node mirroring the interaction-model unit test node: test endpoint 1
// hosting the Identify cluster (id 3) with a wide accepted-command range, so
// fuzzed command paths reach both real dispatch handling and error paths.
const chip::Testing::MockNodeConfig & FuzzNodeConfig()
{
    using namespace chip::app::Clusters;
    using namespace chip::app::Clusters::Globals::Attributes;

    static const chip::Testing::MockNodeConfig config({
        chip::Testing::MockEndpointConfig(1,
                                          {
                                              chip::Testing::MockClusterConfig(Identify::Id,
                                                                              {
                                                                                  ClusterRevision::Id,
                                                                                  FeatureMap::Id,
                                                                              },
                                                                              {}, // events
                                                                              {
                                                                                  0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                                                                  0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
                                                                                  0x10, 0x11, 0x12, 0x13, 0x14, 0x40,
                                                                              }, // accepted commands
                                                                              {}), // generated commands
                                          }),
    });
    return config;
}

} // namespace

class TestIMFuzz : public FuzzIMLoopbackContext
{
public:
    TestIMFuzz()
    {
        // Keep the default MessagingContext node initialization: the harness
        // needs the context's Bob/Alice operational fabrics and sessions.
        FuzzIMLoopbackContext::SetUpTestSuite();
        FuzzIMLoopbackContext::SetUp();

        chip::Access::SetAccessControl(mAccessControl);
        EXPECT_EQ(chip::Access::GetAccessControl().Init(chip::Access::Examples::GetPermissiveAccessControlDelegate(),
                                                        mDeviceTypeResolver),
                  CHIP_NO_ERROR);
        EXPECT_EQ(app::InteractionModelEngine::GetInstance()->Init(&GetExchangeManager(), &GetFabricTable(),
                                                                   app::reporting::GetDefaultReportScheduler()),
                  CHIP_NO_ERROR);

        mGroups.SetStorageDelegate(&mStorage);
        mGroups.SetSessionKeystore(&mKeystore);
        EXPECT_EQ(mGroups.Init(), CHIP_NO_ERROR);
        chip::Credentials::SetGroupDataProvider(&mGroups);

        uint8_t buf[sizeof(chip::CompressedFabricId)];
        MutableByteSpan span(buf);
        EXPECT_EQ(GetBobFabric()->GetCompressedFabricIdBytes(span), CHIP_NO_ERROR);
        EXPECT_EQ(chip::GroupTesting::InitData(&mGroups, GetBobFabricIndex(), span), CHIP_NO_ERROR);

        chip::Testing::SetMockNodeConfig(FuzzNodeConfig());
        mOldProvider = app::InteractionModelEngine::GetInstance()->SetDataModelProvider(&mDataModel);
    }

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
        System::PacketBufferHandle payload = System::PacketBufferHandle::NewWithData(payloadBytes.data(), payloadBytes.size());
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
            TLVWriter * pWriter       = commandDataIBBuilder.GetWriter();
            TLVType dummyType         = TLVType::kTLVType_NotSpecified;
            CHIP_ERROR containerErr   = pWriter->StartContainer(ContextTag(chip::to_underlying(CommandDataIB::Tag::kFields)),
                                                              TLVType::kTLVType_Structure, dummyType);
            EXPECT_EQ(containerErr, CHIP_NO_ERROR);
            if (containerErr == CHIP_NO_ERROR)
            {
                EXPECT_EQ(pWriter->Put(ContextTag(1), ByteSpan(fieldBytes.data(), fieldBytes.size())), CHIP_NO_ERROR);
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
        CHIP_ERROR sendErr = exchange->SendMessage(Protocols::InteractionModel::MsgType::InvokeCommandRequest,
                                                   std::move(payload),
                                                   Messaging::SendFlags(Messaging::SendMessageFlags::kNone));
        (void) sendErr;
        DrainAndServiceIO();
        // Send failures do not auto-close the exchange, and neither does the
        // absence of a response. If the delegate got a response it already
        // closed the exchange; in every other path close it here so the
        // exchange pool never releases an unclosed context at teardown
        // (~ExchangeContext VerifyOrDie's on a not-closed flag).
        // Send failures do not auto-close the exchange, and neither does the
        // absence of a response, so the client-side exchange must be closed
        // before the iteration ends (the exchange pool VerifyOrDie's when
        // releasing an unclosed context). Closing through the manager is
        // pool-safe: already-released contexts are skipped by the iteration.
        GetExchangeManager().CloseAllContextsForDelegate(&mDelegate);
    }

public:
    FuzzIMExchangeDelegate mDelegate;

private:
    FuzzIMDataModel mDataModel;
    chip::app::DataModel::Provider * mOldProvider = nullptr;
    chip::TestPersistentStorageDelegate mStorage;
    chip::Crypto::DefaultSessionKeystore mKeystore;
    chip::Credentials::GroupDataProviderImpl mGroups{kMaxGroupsPerFuzz, kMaxGroupKeysPerFuzz};
    FuzzDeviceTypeResolver mDeviceTypeResolver;
    chip::Access::AccessControl mAccessControl;
};

void InvokeCommand_RawPayload(const vector<uint8_t> & payload)
{
    TestIMFuzz ctx;
    ctx.SendInvokeBytes(payload);
}
FUZZ_TEST(IMInvoke, InvokeCommand_RawPayload).WithDomains(Arbitrary<vector<uint8_t>>().WithMaxSize(kMaxFuzzPayloadSize));

void InvokeCommand_Typed(const uint32_t & endpointSel, const uint32_t & clusterSel, const uint32_t & commandId,
                         const uint32_t & flags, const vector<uint8_t> & fieldBytes)
{
    TestIMFuzz ctx;
    ctx.SendInvokeTyped(endpointSel, clusterSel, commandId, flags, fieldBytes);
}
FUZZ_TEST(IMInvoke, InvokeCommand_Typed)
    .WithDomains(fuzztest::InRange<uint32_t>(0, 2), fuzztest::InRange<uint32_t>(0, 3), fuzztest::InRange<uint32_t>(0, 20),
                 fuzztest::InRange<uint32_t>(0, 3), Arbitrary<vector<uint8_t>>().WithMaxSize(64));

} // namespace Testing
} // namespace chip
