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
 *      This file implements unit tests for CHIP Interaction Model Command Interaction
 *
 */

#include <cinttypes>
#include <optional>

#include <pw_unit_test/framework.h>

#include <app/AppConfig.h>
#include <app/CommandHandlerImpl.h>
#include <app/CommandResponseSender.h>
#include <app/InteractionModelEngine.h>
#include <app/OperationalSessionSetup.h>
#include <app/SpecificationDefinedRevisions.h>
#include <app/data-model-provider/ActionReturnStatus.h>
#include <app/data-model/Encode.h>
#include <app/tests/AppTestContext.h>
#include <app/tests/suites/commands/interaction_model/InteractionModel.h>
#include <app/tests/test-interaction-model-api.h>
#include <credentials/GroupDataProviderImpl.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/ErrorStr.h>
#include <lib/core/Optional.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/core/TLV.h>
#include <lib/core/TLVDebug.h>
#include <lib/core/TLVUtilities.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/logging/CHIPLogging.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <messaging/ExchangeMgr.h>
#include <messaging/Flags.h>
#include <platform/CHIPDeviceLayer.h>
#include <protocols/interaction_model/Constants.h>
#include <system/SystemPacketBuffer.h>
#include <system/TLVPacketBufferBackingStore.h>
#include <transport/GroupSession.h>

using namespace chip::Protocols;

namespace {

void CheckForInvalidAction(chip::Testing::MessageCapturer & messageLog)
{
    EXPECT_EQ(messageLog.MessageCount(), 1u);
    EXPECT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::StatusResponse));
    CHIP_ERROR status;
    EXPECT_EQ(chip::app::StatusResponse::ProcessStatusResponse(std::move(messageLog.MessagePayload(0)), status), CHIP_NO_ERROR);
    EXPECT_EQ(status, CHIP_IM_GLOBAL_STATUS(InvalidAction));
}

} // anonymous namespace

namespace chip {

namespace {
bool isCommandDispatched      = false;
size_t commandDispatchedCount = 0;

bool sendResponse = true;
bool asyncCommand = false;

constexpr EndpointId kTestEndpointId                      = 1;
constexpr EndpointId kTestEndpointId2                     = 2;
constexpr ClusterId kTestClusterId                        = 3;
constexpr CommandId kTestCommandIdWithData                = 4;
constexpr CommandId kTestCommandIdNoData                  = 5;
constexpr CommandId kTestCommandIdCommandSpecificResponse = 6;
constexpr CommandId kTestCommandIdFillResponseMessage     = 7;
constexpr CommandId kTestCommandIdIgnoreCommandFields     = 8;
constexpr CommandId kTestNonExistCommandId                = 0;

const app::CommandSender::TestOnlyMarker kCommandSenderTestOnlyMarker;

class SimpleTLVPayload : public app::DataModel::EncodableToTLV
{
public:
    CHIP_ERROR EncodeTo(TLV::TLVWriter & aWriter, TLV::Tag aTag) const override
    {
        TLV::TLVType outerType;
        ReturnErrorOnFailure(aWriter.StartContainer(aTag, TLV::kTLVType_Structure, outerType));
        ReturnErrorOnFailure(aWriter.PutBoolean(chip::TLV::ContextTag(1), true));
        return aWriter.EndContainer(outerType);
    }
};

const chip::Testing::MockNodeConfig & TestMockNodeConfig()
{
    using namespace chip::app;
    using namespace chip::Testing;
    using namespace chip::app::Clusters::Globals::Attributes;

    // clang-format off
    static const MockNodeConfig config({
        MockEndpointConfig(chip::kTestEndpointId, {
            MockClusterConfig(Clusters::Identify::Id, {
                ClusterRevision::Id, FeatureMap::Id,
            },
            {},      // events
            {
                kTestCommandIdWithData,
                kTestCommandIdNoData,
                kTestCommandIdCommandSpecificResponse,
                kTestCommandIdFillResponseMessage,
                kTestCommandIdIgnoreCommandFields,
            }, // accepted commands
            {} // generated commands
          ),
        }),
        MockEndpointConfig(chip::kTestEndpointId2, {
            MockClusterConfig(Clusters::Identify::Id, {
                ClusterRevision::Id, FeatureMap::Id,
            },
            {},      // events
            {
                kTestCommandIdWithData,
                kTestCommandIdNoData,
                kTestCommandIdCommandSpecificResponse,
                kTestCommandIdFillResponseMessage,
                kTestCommandIdIgnoreCommandFields,
            }, // accepted commands
            {} // generated commands
          ),
        }),
    });
    // clang-format on
    return config;
}

} // namespace

namespace app {

CommandHandler::Handle asyncCommandHandle;

enum class ForcedSizeBufferLengthHint
{
    kSizeBetween0and255,
    kSizeGreaterThan255,
};

class ForcedSizeBuffer : public app::DataModel::EncodableToTLV
{
public:
    ForcedSizeBuffer(uint32_t size)
    {
        if (mBuffer.Alloc(size))
        {
            // No significance with using 0x12, just using a value.
            memset(mBuffer.Get(), 0x12, size);
        }
    }

    // No significance with using 0x12 as the CommandId, just using a value.
    static constexpr chip::CommandId GetCommandId() { return 0x12; }

    CHIP_ERROR EncodeTo(TLV::TLVWriter & aWriter, TLV::Tag aTag) const override
    {
        VerifyOrReturnError(mBuffer, CHIP_ERROR_NO_MEMORY);

        TLV::TLVType outerContainerType;
        ReturnErrorOnFailure(aWriter.StartContainer(aTag, TLV::kTLVType_Structure, outerContainerType));
        ReturnErrorOnFailure(app::DataModel::Encode(aWriter, TLV::ContextTag(1), ByteSpan(mBuffer.Get(), mBuffer.AllocatedSize())));
        return aWriter.EndContainer(outerContainerType);
    }

private:
    chip::Platform::ScopedMemoryBufferWithSize<uint8_t> mBuffer;
};

class FillTLVBuffer : public app::DataModel::EncodableToTLV
{
public:
    CHIP_ERROR EncodeTo(TLV::TLVWriter & aWriter, TLV::Tag aTag) const override
    {
        TLV::TLVType outerContainerType;
        ReturnErrorOnFailure(aWriter.StartContainer(aTag, TLV::kTLVType_Structure, outerContainerType));

        size_t remaining_length = aWriter.GetRemainingFreeLength();
        // Caller will still will need 1 byte for EndOfCommandDataIB and 1 byte for EndOfInvokeResponseIB
        constexpr size_t kReserveForCallersFinishCommand = 1 + 1;
        // Overhead include 1 control byte, 1 byte for ContextTag, 2 bytes for length, 1 byte for end container.
        constexpr size_t kReservedOverhead = 1 + 1 + 2 + 1 + kReserveForCallersFinishCommand;
        // kReservedOverhead assumes that the length we will be writing is over 255 as this will require an extra byte.
        constexpr size_t kMinimumExpectedLengthToWrite = kReservedOverhead + 255;
        VerifyOrReturnError(remaining_length > kMinimumExpectedLengthToWrite, CHIP_ERROR_INTERNAL);
        remaining_length = remaining_length - kReservedOverhead;
        chip::Platform::ScopedMemoryBufferWithSize<uint8_t> buf;
        buf.Alloc(remaining_length);
        VerifyOrReturnError(buf, CHIP_ERROR_NO_MEMORY);

        // No significance with using 0x12, just using a value.
        memset(buf.Get(), 0x12, remaining_length);

        ReturnErrorOnFailure(app::DataModel::Encode(aWriter, TLV::ContextTag(1), ByteSpan(buf.Get(), buf.AllocatedSize())));
        return aWriter.EndContainer(outerContainerType);
    }
};

struct Fields
{
    static constexpr chip::CommandId GetCommandId() { return 4; }
    static constexpr bool kIsFabricScoped = false;

    CHIP_ERROR Encode(TLV::TLVWriter & aWriter, TLV::Tag aTag) const
    {
        TLV::TLVType outerContainerType;
        ReturnErrorOnFailure(aWriter.StartContainer(aTag, TLV::kTLVType_Structure, outerContainerType));
        ReturnErrorOnFailure(aWriter.PutBoolean(TLV::ContextTag(1), true));
        return aWriter.EndContainer(outerContainerType);
    }
};

struct BadFields
{
    static constexpr chip::CommandId GetCommandId() { return 4; }
    static constexpr bool kIsFabricScoped = false;

    CHIP_ERROR Encode(TLV::TLVWriter & aWriter, TLV::Tag aTag) const
    {
        TLV::TLVType outerContainerType;
        uint8_t data[36] = { 0 };
        ReturnErrorOnFailure(aWriter.StartContainer(aTag, TLV::kTLVType_Structure, outerContainerType));
        // Just encode something bad to return a failure state here.
        for (uint8_t i = 1; i < UINT8_MAX; i++)
        {
            ReturnErrorOnFailure(app::DataModel::Encode(aWriter, TLV::ContextTag(i), ByteSpan(data)));
        }
        return aWriter.EndContainer(outerContainerType);
    }
};

static Protocols::InteractionModel::Status ServerClusterCommandExists(const ConcreteCommandPath & aRequestCommandPath)
{
    // Mock cluster catalog, only support commands on one cluster on one endpoint.
    if (aRequestCommandPath.mEndpointId != kTestEndpointId && aRequestCommandPath.mEndpointId != kTestEndpointId2)
    {
        return Protocols::InteractionModel::Status::UnsupportedEndpoint;
    }

    if (aRequestCommandPath.mClusterId != kTestClusterId)
    {
        return Protocols::InteractionModel::Status::UnsupportedCluster;
    }

    if (aRequestCommandPath.mCommandId == kTestNonExistCommandId)
    {
        return Protocols::InteractionModel::Status::UnsupportedCommand;
    }

    return Protocols::InteractionModel::Status::Success;
}

void DispatchSingleClusterCommand(const ConcreteCommandPath & aRequestCommandPath, chip::TLV::TLVReader & aReader,
                                  CommandHandler * apCommandObj)
{
    ChipLogDetail(Controller, "Received Cluster Command: Endpoint=%x Cluster=" ChipLogFormatMEI " Command=" ChipLogFormatMEI,
                  aRequestCommandPath.mEndpointId, ChipLogValueMEI(aRequestCommandPath.mClusterId),
                  ChipLogValueMEI(aRequestCommandPath.mCommandId));

    // Duplicate what our normal command-field-decode code does, in terms of
    // checking for a struct and then entering it before getting the fields.
    if (aReader.GetType() != TLV::kTLVType_Structure)
    {
        apCommandObj->AddStatus(aRequestCommandPath, Protocols::InteractionModel::Status::InvalidAction);
        return;
    }

    TLV::TLVType outerContainerType;
    EXPECT_EQ(aReader.EnterContainer(outerContainerType), CHIP_NO_ERROR);

    CHIP_ERROR err = aReader.Next();
    if (aRequestCommandPath.mCommandId == kTestCommandIdNoData)
    {
        EXPECT_EQ(err, CHIP_ERROR_END_OF_TLV);
    }
    else if (aRequestCommandPath.mCommandId == kTestCommandIdIgnoreCommandFields)
    {
        EXPECT_EQ(err, CHIP_NO_ERROR);
    }
    else
    {
        EXPECT_EQ(err, CHIP_NO_ERROR);
        EXPECT_EQ(aReader.GetTag(), TLV::ContextTag(1));

        bool val;
        EXPECT_EQ(aReader.Get(val), CHIP_NO_ERROR);
        EXPECT_TRUE(val);
    }

    EXPECT_EQ(aReader.ExitContainer(outerContainerType), CHIP_NO_ERROR);

    if (asyncCommand)
    {
        asyncCommandHandle = apCommandObj;
        asyncCommand       = false;
    }

    if (sendResponse)
    {
        if (aRequestCommandPath.mCommandId == kTestCommandIdNoData || aRequestCommandPath.mCommandId == kTestCommandIdWithData)
        {
            apCommandObj->AddStatus(aRequestCommandPath, Protocols::InteractionModel::Status::Success);
        }
        else if (aRequestCommandPath.mCommandId == kTestCommandIdFillResponseMessage)
        {
            FillTLVBuffer response;
            EXPECT_EQ(apCommandObj->AddResponseData(aRequestCommandPath, aRequestCommandPath.mCommandId, response), CHIP_NO_ERROR);
        }
        else
        {
            SimpleTLVPayload payloadWriter;
            apCommandObj->AddResponse(aRequestCommandPath, aRequestCommandPath.mCommandId, payloadWriter);
        }
    }

    chip::isCommandDispatched = true;
    commandDispatchedCount++;
}

class MockCommandSenderCallback : public CommandSender::Callback
{
public:
    void OnResponse(chip::app::CommandSender * apCommandSender, const chip::app::ConcreteCommandPath & aPath,
                    const chip::app::StatusIB & aStatus, chip::TLV::TLVReader * aData) override
    {
        IgnoreUnusedVariable(apCommandSender);
        IgnoreUnusedVariable(aData);
        ChipLogDetail(Controller, "Received Cluster Command: Cluster=%" PRIx32 " Command=%" PRIx32 " Endpoint=%x", aPath.mClusterId,
                      aPath.mCommandId, aPath.mEndpointId);
        onResponseCalledTimes++;
    }
    void OnError(const chip::app::CommandSender * apCommandSender, CHIP_ERROR aError) override
    {
        ChipLogError(Controller, "OnError happens with %" CHIP_ERROR_FORMAT, aError.Format());
        mError = aError;
        onErrorCalledTimes++;
        mError = aError;
    }
    void OnDone(chip::app::CommandSender * apCommandSender) override { onFinalCalledTimes++; }

    void ResetCounter()
    {
        onResponseCalledTimes = 0;
        onErrorCalledTimes    = 0;
        onFinalCalledTimes    = 0;
    }

    int onResponseCalledTimes = 0;
    int onErrorCalledTimes    = 0;
    int onFinalCalledTimes    = 0;
    CHIP_ERROR mError         = CHIP_NO_ERROR;
} mockCommandSenderDelegate;

class MockCommandSenderExtendableCallback : public CommandSender::ExtendableCallback
{
public:
    void OnResponse(CommandSender * apCommandSender, const CommandSender::ResponseData & aResponseData) override
    {
        IgnoreUnusedVariable(apCommandSender);
        ChipLogDetail(Controller, "Received response for command: Cluster=%" PRIx32 " Command=%" PRIx32 " Endpoint=%x",
                      aResponseData.path.mClusterId, aResponseData.path.mCommandId, aResponseData.path.mEndpointId);
        onResponseCalledTimes++;
    }
    void OnNoResponse(CommandSender * commandSender, const CommandSender::NoResponseData & aNoResponseData) override
    {
        ChipLogError(Controller, "NoResponse received for command associated with CommandRef %u", aNoResponseData.commandRef);
        onNoResponseCalledTimes++;
    }
    void OnError(const CommandSender * apCommandSender, const CommandSender::ErrorData & aErrorData) override
    {
        ChipLogError(Controller, "OnError happens with %" CHIP_ERROR_FORMAT, aErrorData.error.Format());
        mError = aErrorData.error;
        onErrorCalledTimes++;
    }
    void OnDone(CommandSender * apCommandSender) override { onFinalCalledTimes++; }

    void ResetCounter()
    {
        onResponseCalledTimes   = 0;
        onNoResponseCalledTimes = 0;
        onErrorCalledTimes      = 0;
        onFinalCalledTimes      = 0;
    }

    int onResponseCalledTimes   = 0;
    int onNoResponseCalledTimes = 0;
    int onErrorCalledTimes      = 0;
    int onFinalCalledTimes      = 0;
    CHIP_ERROR mError           = CHIP_NO_ERROR;
} mockCommandSenderExtendedDelegate;

class MockCommandResponder : public CommandHandlerExchangeInterface
{
public:
    Messaging::ExchangeContext * GetExchangeContext() const override { return nullptr; }
    void HandlingSlowCommand() override {}
    Access::SubjectDescriptor GetSubjectDescriptor() const override { return Access::SubjectDescriptor(); }
    FabricIndex GetAccessingFabricIndex() const override { return kUndefinedFabricIndex; }

    Optional<GroupId> GetGroupId() const override { return NullOptional; }

    void AddInvokeResponseToSend(System::PacketBufferHandle && aPacket) override { mChunks.AddToEnd(std::move(aPacket)); }
    void ResponseDropped() override { mResponseDropped = true; }

    size_t GetCommandResponseMaxBufferSize() override { return kMaxSecureSduLengthBytes; }

    System::PacketBufferHandle mChunks;
    bool mResponseDropped = false;
};

class MockGroupCommandResponder : public MockCommandResponder
{
public:
    MockGroupCommandResponder(GroupId aGroupId, FabricIndex aFabricIndex = 1) : mGroupId(aGroupId), mFabricIndex(aFabricIndex) {}

    Optional<GroupId> GetGroupId() const override { return MakeOptional(mGroupId); }
    FabricIndex GetAccessingFabricIndex() const override { return mFabricIndex; }

private:
    GroupId mGroupId;
    FabricIndex mFabricIndex;
};

class MockCommandHandlerCallback : public CommandHandlerImpl::Callback
{
public:
    void OnDone(CommandHandlerImpl & apCommandHandler) final { onFinalCalledTimes++; }
    void DispatchCommand(CommandHandlerImpl & apCommandObj, const ConcreteCommandPath & aCommandPath,
                         TLV::TLVReader & apPayload) final
    {
        DispatchSingleClusterCommand(aCommandPath, apPayload, &apCommandObj);
    }

    Protocols::InteractionModel::Status ValidateCommandCanBeDispatched(const DataModel::InvokeRequest & request) override
    {
        using Protocols::InteractionModel::Status;

        Status status = ServerClusterCommandExists(request.path);
        if (status != Status::Success)
        {
            return status;
        }

        // NOTE: IM does more validation here, however for now we do minimal options
        //       to pass the test.

        return Status::Success;
    }

    void OnDelayReport(System::Clock::Timeout aDelay, Span<const EndpointId> targetedEndpoints) override
    {
        onDelayReportCalledTimes++;
        mLastDelayReport = aDelay;
        mLastTargetedEndpoints.assign(targetedEndpoints.begin(), targetedEndpoints.end());
    }

    bool IsReportDeferralActive() override { return mReportDeferralActive; }

    void ResetCounter()
    {
        onFinalCalledTimes       = 0;
        onDelayReportCalledTimes = 0;
        mLastDelayReport         = System::Clock::Timeout::zero();
        mLastTargetedEndpoints.clear();
        mReportDeferralActive = false;
    }

    int onFinalCalledTimes                  = 0;
    int onDelayReportCalledTimes            = 0;
    System::Clock::Timeout mLastDelayReport = System::Clock::Timeout::zero();
    std::vector<EndpointId> mLastTargetedEndpoints;
    bool mReportDeferralActive = false;
} mockCommandHandlerDelegate;

class TestCommandInteractionModel : public TestImCustomDataModel
{
public:
    static TestCommandInteractionModel * Instance()
    {
        static TestCommandInteractionModel instance;
        return &instance;
    }

    TestCommandInteractionModel() = default;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               chip::TLV::TLVReader & input_arguments,
                                                               CommandHandler * handler) override
    {
        DispatchSingleClusterCommand(request.path, input_arguments, handler);
        return std::nullopt; // handler status is set by the dispatch
    }
};

namespace {
constexpr uint16_t kMaxGroupsPerFabric    = 5;
constexpr uint16_t kMaxGroupKeysPerFabric = 8;

chip::TestPersistentStorageDelegate gTestStorage;
chip::Crypto::DefaultSessionKeystore gSessionKeystore;
chip::Credentials::GroupDataProviderImpl gGroupsProvider(kMaxGroupsPerFabric, kMaxGroupKeysPerFabric);
} // namespace

class TestCommandInteraction : public chip::Testing::AppContext
{
public:
    void SetUp() override
    {
        AppContext::SetUp();

        gTestStorage.ClearStorage();
        gGroupsProvider.SetStorageDelegate(&gTestStorage);
        gGroupsProvider.SetSessionKeystore(&gSessionKeystore);
        ASSERT_EQ(gGroupsProvider.Init(), CHIP_NO_ERROR);
        chip::Credentials::SetGroupDataProvider(&gGroupsProvider);

        uint8_t buf[sizeof(chip::CompressedFabricId)];
        chip::MutableByteSpan span(buf);
        ASSERT_EQ(GetBobFabric()->GetCompressedFabricIdBytes(span), CHIP_NO_ERROR);
        ASSERT_EQ(chip::GroupTesting::InitData(&gGroupsProvider, GetBobFabricIndex(), span), CHIP_NO_ERROR);

        mOldProvider = InteractionModelEngine::GetInstance()->SetDataModelProvider(TestCommandInteractionModel::Instance());
        chip::Testing::SetMockNodeConfig(TestMockNodeConfig());
    }

    void TearDown() override
    {
        chip::Credentials::GroupDataProvider * provider = chip::Credentials::GetGroupDataProvider();
        if (provider != nullptr)
        {
            provider->Finish();
        }
        chip::Credentials::SetGroupDataProvider(nullptr);

        chip::Testing::ResetMockNodeConfig();
        InteractionModelEngine::GetInstance()->SetDataModelProvider(mOldProvider);
        AppContext::TearDown();
    }

    static size_t GetNumActiveCommandResponderObjects()
    {
        return chip::app::InteractionModelEngine::GetInstance()->mCommandResponderObjs.Allocated();
    }

    void TestCommandInvalidMessage1();
    void TestCommandInvalidMessage2();
    void TestCommandInvalidMessage3();
    void TestCommandInvalidMessage4();
    void TestCommandSender_WithSendCommand();
    void TestCommandSender_LargePayloadBufferFitsLargeMessage();
    void TestCommandSender_WithProcessReceivedMsg();
    void TestCommandSender_ExtendableApiWithProcessReceivedMsg();
    void TestCommandSender_ExtendableApiWithProcessReceivedMsgContainingInvalidCommandRef();
    void TestCommandSender_ValidateSecondLargeAddRequestDataRollbacked();
    void TestCommandHandler_WithoutResponderCallingAddStatus();
    void TestCommandHandler_WithoutResponderCallingAddResponse();
    void TestCommandHandler_WithoutResponderCallingDirectPrepareFinishCommandApis();
    void TestCommandHandler_RejectsMultipleCommandsWithIdenticalCommandRef();
    void TestCommandHandler_RejectMultipleCommandsWhenHandlerOnlySupportsOne();
    void TestCommandHandler_AcceptMultipleCommands();
    void TestCommandHandler_FillUpInvokeResponseMessageWhereSecondResponseIsStatusResponse();
    void TestCommandHandler_FillUpInvokeResponseMessageWhereSecondResponseIsDataResponsePrimative();
    void TestCommandHandler_FillUpInvokeResponseMessageWhereSecondResponseIsDataResponse();
    void TestCommandHandler_ReleaseWithExchangeClosed();
    void TestCommandHandler_GetExchangeContextWhenAsync();
    void TestCommandHandler_DelayReportData();
    void TestCommandHandler_DelayReportData_Deduplication();
    void TestCommandHandler_ReportDelay();
    void TestCommandHandler_ReportDelay_Deduplication();
#if CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1
    void TestCommandHandler_DelayReportData_MultipleEndpoints();
    void TestCommandHandler_ReportDelay_MultipleEndpoints();
#endif // CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1
    void TestCommandHandler_DelayReportData_InvalidCommandPath();
    void TestCommandHandler_DelayReportData_Groupcast();
    void TestCommandHandler_ReportDelay_InvalidCommandPath();
    void TestCommandHandler_ReportDelay_Groupcast();
    void TestCommandHandler_ReportDelay_UnicastDefaults();
    void TestCommandHandler_ReportDelay_GroupcastDefaults();
    void TestInteractionModelCommands_SendCommand_ReportDelay();
    void TestInteractionModelCommands_SendGroupCommand_ReportDelay();
    void TestInteractionModelCommands_SendGroupCommand_DelayReportData();
    void TestCommandHandler_ReportDelay_DeprecatedDelayReportData();
    void TestCommandHandler_ReportDelay_DelayReportDataPrecedence();
    void TestCommandSender_SendsReportDelayWithDelayReportData();
    void TestInteractionModelCommands_SendCommand_DelayReportData();
    void TestCommandHandler_SmallResponseBufferKeepsHandlerUsable();
    void TestCommandHandler_SmallResponseBufferTwoCommandInvoke();
    void TestCommandHandler_UnicastMissingSuppressResponseAndTimedRequestAreFalse();
    void TestCommandSenderUnicastOmitsFalseRequestFlags();
    void TestCommandSenderConstructionSessionIsEnforced();
    void TestCommandSenderConstructionSessionDoesNotShift();
    void TestCommandSenderReleasedConstructionSessionIsRejected();
    void TestCommandSenderInactiveConstructionSessionIsRejected();
    void TestCommandSenderRecreatedGroupSession();
    void TestCommandHandler_GroupcastOmitsSuppressResponseAndTimedRequest();
    void TestCommandHandler_GroupcastWithLegacySuppressResponseAndTimedRequest();
    void TestCommandResponseSender_GroupcastValidationFailureSendsNoStatusResponse();
    void TestCommandResponseSender_MalformedGroupcastSendsNoStatusResponse();
    void TestInteractionModelCommands_SendCommandWithoutSession();

    enum class FirstResponse
    {
        kStatus,
        kData,
    };

    // Adds aFirst for one path, then a status for a second path, with room for aAppMessageLen bytes of payload.
    // Returns the number of responses queued for sending.
    static size_t AddTwoResponsesAndCount(size_t aAppMessageLen, FirstResponse aFirst);

    // Like AddTwoResponsesAndCount, but sends a two-command InvokeRequest through OnInvokeCommandRequest;
    // each command answers with a status.
    size_t InvokeTwoCommandsAndCountResponses(size_t aAppMessageLen);

    // Sends one command carrying aReportDelay through a CommandHandlerImpl, unicast to kTestEndpointId or, given aGroupId,
    // groupcast, while mockCommandHandlerDelegate reports aReportDeferralActive.  mockCommandHandlerDelegate records the
    // resulting OnDelayReport call, if any.
    Protocols::InteractionModel::Status
    ProcessCommandWithReportDelay(const InvokeRequestMessage::ReportDelay & aReportDelay, bool aReportDeferralActive,
                                  std::optional<GroupId> aGroupId                                               = std::nullopt,
                                  const std::optional<InvokeRequestMessage::DelayReportData> & aDelayReportData = std::nullopt);

    /**
     * With the introduction of batch invoke commands, CommandHandler keeps track of incoming
     * ConcreteCommandPath and the associated CommandRefs. These are normally populated
     * as part of OnInvokeCommandRequest from the incoming request. For some unit tests where
     * we want to test APIs that cluster code uses, we need to inject entries into the
     * CommandPathRegistry directly.
     */
    class CommandHandlerWithUnrespondedCommand : public app::CommandHandlerImpl
    {
    public:
        CommandHandlerWithUnrespondedCommand(CommandHandlerImpl::Callback * apCallback,
                                             const ConcreteCommandPath & aRequestCommandPath, const Optional<uint16_t> & aRef) :
            CommandHandlerImpl(apCallback)
        {
            EXPECT_SUCCESS(GetCommandPathRegistry().Add(aRequestCommandPath, aRef.std_optional()));
            SetExchangeInterface(&mMockCommandResponder);
        }
        MockCommandResponder mMockCommandResponder;

        using app::CommandHandler::AddResponse;
    };

    // Generate an invoke request.  If aCommandId is kTestCommandIdWithData, a
    // payload will be included.  Otherwise no payload will be included.
    static void GenerateInvokeRequest(System::PacketBufferHandle & aPayload, bool aSuppressResponse, bool aIsTimedRequest,
                                      CommandId aCommandId, ClusterId aClusterId = kTestClusterId,
                                      EndpointId aEndpointId = kTestEndpointId, bool aIncludeFlags = true);
    // Generate an invoke response.  If aCommandId is kTestCommandIdWithData, a
    // payload will be included.  Otherwise no payload will be included.
    static void GenerateInvokeResponse(System::PacketBufferHandle & aPayload, CommandId aCommandId,
                                       ClusterId aClusterId = kTestClusterId, EndpointId aEndpointId = kTestEndpointId,
                                       std::optional<uint16_t> aCommandRef = std::nullopt);
    static void AddInvokeRequestData(CommandSender * apCommandSender, CommandId aCommandId = kTestCommandIdWithData);
    static void AddInvalidInvokeRequestData(CommandSender * apCommandSender, CommandId aCommandId = kTestCommandIdWithData);
    static void AddInvokeResponseData(CommandHandler * apCommandHandler, bool aNeedStatusCode,
                                      CommandId aResponseCommandId = kTestCommandIdWithData,
                                      CommandId aRequestCommandId  = kTestCommandIdWithData);
    static uint32_t GetAddResponseDataOverheadSizeForPath(const ConcreteCommandPath & aRequestCommandPath,
                                                          ForcedSizeBufferLengthHint aBufferSizeHint);
    static void FillCurrentInvokeResponseBuffer(CommandHandlerImpl * apCommandHandler,
                                                const ConcreteCommandPath & aRequestCommandPath, uint32_t aSizeToLeaveInBuffer);
    static void ValidateCommandHandlerEncodeInvokeResponseMessage(bool aNeedStatusCode);

protected:
    chip::app::DataModel::Provider * mOldProvider = nullptr;
};

namespace {

class TestExchangeDelegate : public Messaging::ExchangeDelegate
{
    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(Messaging::ExchangeContext * ec) override {}
};

} // namespace

CommandPathParams MakeTestCommandPath(CommandId aCommandId = kTestCommandIdWithData)
{
    return CommandPathParams(kTestEndpointId, 0, kTestClusterId, aCommandId, (chip::app::CommandPathFlags::kEndpointIdValid));
}

CommandPathParams MakeTestCommandPath(EndpointId aEndpointId, ClusterId aClusterId, CommandId aCommandId)
{
    return CommandPathParams(aEndpointId, 0, aClusterId, aCommandId, (chip::app::CommandPathFlags::kEndpointIdValid));
}

CommandPathParams MakeTestGroupCommandPath(GroupId aGroupId, ClusterId aClusterId, CommandId aCommandId)
{
    return CommandPathParams(0, aGroupId, aClusterId, aCommandId, (chip::app::CommandPathFlags::kGroupIdValid));
}

void TestCommandInteraction::GenerateInvokeRequest(System::PacketBufferHandle & aPayload, bool aSuppressResponse,
                                                   bool aIsTimedRequest, CommandId aCommandId, ClusterId aClusterId,
                                                   EndpointId aEndpointId, bool aIncludeFlags)

{
    InvokeRequestMessage::Builder invokeRequestMessageBuilder;
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(aPayload));

    EXPECT_EQ(invokeRequestMessageBuilder.Init(&writer), CHIP_NO_ERROR);

    if (aIncludeFlags)
    {
        invokeRequestMessageBuilder.SuppressResponse(aSuppressResponse).TimedRequest(aIsTimedRequest);
    }
    InvokeRequests::Builder & invokeRequests = invokeRequestMessageBuilder.CreateInvokeRequests();
    ASSERT_EQ(invokeRequestMessageBuilder.GetError(), CHIP_NO_ERROR);

    CommandDataIB::Builder & commandDataIBBuilder = invokeRequests.CreateCommandData();
    EXPECT_EQ(invokeRequests.GetError(), CHIP_NO_ERROR);

    CommandPathIB::Builder & commandPathBuilder = commandDataIBBuilder.CreatePath();
    EXPECT_EQ(commandDataIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(commandPathBuilder.EndpointId(aEndpointId).ClusterId(aClusterId).CommandId(aCommandId).EndOfCommandPathIB());
    EXPECT_EQ(commandPathBuilder.GetError(), CHIP_NO_ERROR);

    if (aCommandId == kTestCommandIdWithData)
    {
        chip::TLV::TLVWriter * pWriter = commandDataIBBuilder.GetWriter();
        chip::TLV::TLVType dummyType   = chip::TLV::kTLVType_NotSpecified;
        EXPECT_EQ(pWriter->StartContainer(chip::TLV::ContextTag(chip::to_underlying(CommandDataIB::Tag::kFields)),
                                          chip::TLV::kTLVType_Structure, dummyType),
                  CHIP_NO_ERROR);

        EXPECT_EQ(pWriter->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);

        EXPECT_EQ(pWriter->EndContainer(dummyType), CHIP_NO_ERROR);
    }

    EXPECT_SUCCESS(commandDataIBBuilder.EndOfCommandDataIB());
    EXPECT_EQ(commandDataIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(invokeRequests.EndOfInvokeRequests());
    EXPECT_EQ(invokeRequests.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(invokeRequestMessageBuilder.EndOfInvokeRequestMessage());
    ASSERT_EQ(invokeRequestMessageBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_EQ(writer.Finalize(&aPayload), CHIP_NO_ERROR);
}

void TestCommandInteraction::GenerateInvokeResponse(System::PacketBufferHandle & aPayload, CommandId aCommandId,
                                                    ClusterId aClusterId, EndpointId aEndpointId,
                                                    std::optional<uint16_t> aCommandRef)

{
    InvokeResponseMessage::Builder invokeResponseMessageBuilder;
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(aPayload));

    EXPECT_EQ(invokeResponseMessageBuilder.Init(&writer), CHIP_NO_ERROR);

    invokeResponseMessageBuilder.SuppressResponse(true);
    InvokeResponseIBs::Builder & invokeResponses = invokeResponseMessageBuilder.CreateInvokeResponses();
    EXPECT_EQ(invokeResponseMessageBuilder.GetError(), CHIP_NO_ERROR);

    InvokeResponseIB::Builder & invokeResponseIBBuilder = invokeResponses.CreateInvokeResponse();
    EXPECT_EQ(invokeResponses.GetError(), CHIP_NO_ERROR);

    CommandDataIB::Builder & commandDataIBBuilder = invokeResponseIBBuilder.CreateCommand();
    EXPECT_EQ(commandDataIBBuilder.GetError(), CHIP_NO_ERROR);

    CommandPathIB::Builder & commandPathBuilder = commandDataIBBuilder.CreatePath();
    EXPECT_EQ(commandDataIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(commandPathBuilder.EndpointId(aEndpointId).ClusterId(aClusterId).CommandId(aCommandId).EndOfCommandPathIB());
    EXPECT_EQ(commandPathBuilder.GetError(), CHIP_NO_ERROR);

    if (aCommandId == kTestCommandIdWithData)
    {
        chip::TLV::TLVWriter * pWriter = commandDataIBBuilder.GetWriter();
        chip::TLV::TLVType dummyType   = chip::TLV::kTLVType_NotSpecified;

        EXPECT_EQ(pWriter->StartContainer(chip::TLV::ContextTag(chip::to_underlying(CommandDataIB::Tag::kFields)),
                                          chip::TLV::kTLVType_Structure, dummyType),
                  CHIP_NO_ERROR);

        EXPECT_EQ(pWriter->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);

        EXPECT_EQ(pWriter->EndContainer(dummyType), CHIP_NO_ERROR);
    }

    if (aCommandRef.has_value())
    {
        EXPECT_EQ(commandDataIBBuilder.Ref(*aCommandRef), CHIP_NO_ERROR);
    }

    EXPECT_SUCCESS(commandDataIBBuilder.EndOfCommandDataIB());
    EXPECT_EQ(commandDataIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(invokeResponseIBBuilder.EndOfInvokeResponseIB());
    EXPECT_EQ(invokeResponseIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(invokeResponses.EndOfInvokeResponses());
    EXPECT_EQ(invokeResponses.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(invokeResponseMessageBuilder.EndOfInvokeResponseMessage());
    EXPECT_EQ(invokeResponseMessageBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_EQ(writer.Finalize(&aPayload), CHIP_NO_ERROR);
}

void TestCommandInteraction::AddInvokeRequestData(CommandSender * apCommandSender, CommandId aCommandId)
{
    auto commandPathParams = MakeTestCommandPath(aCommandId);

    EXPECT_EQ(apCommandSender->PrepareCommand(commandPathParams), CHIP_NO_ERROR);

    chip::TLV::TLVWriter * writer = apCommandSender->GetCommandDataIBTLVWriter();

    EXPECT_EQ(writer->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);
    EXPECT_EQ(apCommandSender->FinishCommand(), CHIP_NO_ERROR);
}

void TestCommandInteraction::AddInvalidInvokeRequestData(CommandSender * apCommandSender, CommandId aCommandId)
{
    auto commandPathParams = MakeTestCommandPath(aCommandId);

    EXPECT_EQ(apCommandSender->PrepareCommand(commandPathParams), CHIP_NO_ERROR);

    chip::TLV::TLVWriter * writer = apCommandSender->GetCommandDataIBTLVWriter();

    EXPECT_EQ(writer->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);
    apCommandSender->MoveToState(CommandSender::State::AddedCommand);
}

void TestCommandInteraction::AddInvokeResponseData(CommandHandler * apCommandHandler, bool aNeedStatusCode,
                                                   CommandId aResponseCommandId, CommandId aRequestCommandId)
{
    constexpr EndpointId kTestEndpointId   = 1;
    constexpr ClusterId kTestClusterId     = 3;
    ConcreteCommandPath requestCommandPath = { kTestEndpointId, kTestClusterId, aRequestCommandId };
    if (aNeedStatusCode)
    {
        apCommandHandler->AddStatus(requestCommandPath, Protocols::InteractionModel::Status::Success);
    }
    else
    {
        SimpleTLVPayload payloadWriter;
        EXPECT_EQ(apCommandHandler->AddResponseData(requestCommandPath, aResponseCommandId, payloadWriter), CHIP_NO_ERROR);
    }
}

uint32_t TestCommandInteraction::GetAddResponseDataOverheadSizeForPath(const ConcreteCommandPath & aRequestCommandPath,
                                                                       ForcedSizeBufferLengthHint aBufferSizeHint)
{
    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);
    commandHandler.mReserveSpaceForMoreChunkMessages = true;
    ConcreteCommandPath requestCommandPath1          = { kTestEndpointId, kTestClusterId, kTestCommandIdFillResponseMessage };
    ConcreteCommandPath requestCommandPath2          = { kTestEndpointId, kTestClusterId, kTestCommandIdCommandSpecificResponse };

    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath1, std::make_optional<uint16_t>(static_cast<uint16_t>(1))),
              CHIP_NO_ERROR);

    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath2, std::make_optional<uint16_t>(static_cast<uint16_t>(2))),
              CHIP_NO_ERROR);

    EXPECT_EQ(commandHandler.AllocateBuffer(), CHIP_NO_ERROR);

    uint32_t remainingSizeBefore = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();

    // When ForcedSizeBuffer exceeds 255, an extra byte is needed for length, affecting the overhead size required by
    // AddResponseData. In order to have this accounted for in overhead calculation we set the length to be 256.
    uint32_t sizeOfForcedSizeBuffer = aBufferSizeHint == ForcedSizeBufferLengthHint::kSizeGreaterThan255 ? 256 : 0;
    ForcedSizeBuffer responseData(sizeOfForcedSizeBuffer);
    EXPECT_EQ(commandHandler.AddResponseData(aRequestCommandPath, responseData.GetCommandId(), responseData), CHIP_NO_ERROR);
    uint32_t remainingSizeAfter = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    uint32_t delta              = remainingSizeBefore - remainingSizeAfter - sizeOfForcedSizeBuffer;

    return delta;
}

void TestCommandInteraction::FillCurrentInvokeResponseBuffer(CommandHandlerImpl * apCommandHandler,
                                                             const ConcreteCommandPath & aRequestCommandPath,
                                                             uint32_t aSizeToLeaveInBuffer)
{
    EXPECT_EQ(apCommandHandler->AllocateBuffer(), CHIP_NO_ERROR);
    uint32_t remainingSize = apCommandHandler->mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();

    // AddResponseData's overhead calculation depends on the size of ForcedSizeBuffer. If the buffer exceeds 255 bytes, an extra
    // length byte is required. Since tests using FillCurrentInvokeResponseBuffer currently end up with sizeToFill > 255, we
    // inform the calculation of this expectation. Nonetheless, we also validate this assumption for correctness.
    ForcedSizeBufferLengthHint bufferSizeHint    = ForcedSizeBufferLengthHint::kSizeGreaterThan255;
    uint32_t overheadSizeNeededForAddingResponse = GetAddResponseDataOverheadSizeForPath(aRequestCommandPath, bufferSizeHint);
    EXPECT_GT(remainingSize, (aSizeToLeaveInBuffer + overheadSizeNeededForAddingResponse));
    uint32_t sizeToFill = remainingSize - aSizeToLeaveInBuffer - overheadSizeNeededForAddingResponse;

    // Validating assumption. If this fails, it means overheadSizeNeededForAddingResponse is likely too large.
    EXPECT_GE(sizeToFill, 256u);

    ForcedSizeBuffer responseData(sizeToFill);
    EXPECT_EQ(apCommandHandler->AddResponseData(aRequestCommandPath, responseData.GetCommandId(), responseData), CHIP_NO_ERROR);
}

void TestCommandInteraction::ValidateCommandHandlerEncodeInvokeResponseMessage(bool aNeedStatusCode)
{
    chip::app::ConcreteCommandPath requestCommandPath(kTestEndpointId, kTestClusterId, kTestCommandIdWithData);
    CommandHandlerWithUnrespondedCommand commandHandler(&mockCommandHandlerDelegate, requestCommandPath,
                                                        /* aRef = */ NullOptional);

    {
        // This simulates how cluster would call CommandHandler APIs synchronously. There would
        // be handle already acquired on the callers behalf.
        CommandHandler::Handle handle(&commandHandler);

        AddInvokeResponseData(&commandHandler, aNeedStatusCode);
    }
    EXPECT_FALSE(commandHandler.mMockCommandResponder.mChunks.IsNull());
}

// Command Sender sends invoke request, command handler drops invoke response, then test injects status response message with
// busy to client, client sends out a status response with invalid action.
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandInvalidMessage1)
{
    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommand = false;

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    ASSERT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    StatusResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    response.Status(Protocols::InteractionModel::Status::Busy);
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::StatusResponse);
    chip::Testing::MessageCapturer messageLog(*this);
    messageLog.mCaptureStandaloneAcks = false;

    // Since we are dropping packets, things are not getting acked.  Set up our
    // MRP state to look like what it would have looked like if the packet had
    // not gotten dropped.

    PretendWeGotReplyFromServer(*this, commandSender.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    EXPECT_EQ(commandSender.OnMessageReceived(commandSender.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_EQ(mockCommandSenderDelegate.mError, CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

    DrainAndServiceIO();

    // Client sent status report with invalid action, server's exchange has been closed, so all it sent is an MRP Ack
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    CheckForInvalidAction(messageLog);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Command Sender sends invoke request, command handler drops invoke response, then test injects unknown message to client,
// client sends out status response with invalid action.
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandInvalidMessage2)
{
    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommand = false;

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    ASSERT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    ReportDataMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::ReportData);
    chip::Testing::MessageCapturer messageLog(*this);
    messageLog.mCaptureStandaloneAcks = false;

    // Since we are dropping packets, things are not getting acked.  Set up our
    // MRP state to look like what it would have looked like if the packet had
    // not gotten dropped.

    PretendWeGotReplyFromServer(*this, commandSender.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    EXPECT_EQ(commandSender.OnMessageReceived(commandSender.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_INVALID_MESSAGE_TYPE);
    EXPECT_EQ(mockCommandSenderDelegate.mError, CHIP_ERROR_INVALID_MESSAGE_TYPE);
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);

    DrainAndServiceIO();

    // Client sent status report with invalid action, server's exchange has been closed, so all it sent is an MRP Ack
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    CheckForInvalidAction(messageLog);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Command Sender sends invoke request, command handler drops invoke response, then test injects malformed invoke response
// message to client, client sends out status response with invalid action.
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandInvalidMessage3)
{
    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommand = false;

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    ASSERT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    InvokeResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::InvokeCommandResponse);
    chip::Testing::MessageCapturer messageLog(*this);
    messageLog.mCaptureStandaloneAcks = false;

    // Since we are dropping packets, things are not getting acked.  Set up our
    // MRP state to look like what it would have looked like if the packet had
    // not gotten dropped.
    PretendWeGotReplyFromServer(*this, commandSender.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    EXPECT_EQ(commandSender.OnMessageReceived(commandSender.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_END_OF_TLV);
    EXPECT_EQ(mockCommandSenderDelegate.mError, CHIP_ERROR_END_OF_TLV);
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);

    DrainAndServiceIO();

    // Client sent status report with invalid action, server's exchange has been closed, so all it sent is an MRP Ack
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    CheckForInvalidAction(messageLog);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Command Sender sends invoke request, command handler drops invoke response, then test injects malformed status response to
// client, client responds to the status response with invalid action.
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandInvalidMessage4)
{
    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommand = false;

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    ASSERT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    StatusResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::StatusResponse);
    chip::Testing::MessageCapturer messageLog(*this);
    messageLog.mCaptureStandaloneAcks = false;

    // Since we are dropping packets, things are not getting acked.  Set up our
    // MRP state to look like what it would have looked like if the packet had
    // not gotten dropped.
    PretendWeGotReplyFromServer(*this, commandSender.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    EXPECT_EQ(commandSender.OnMessageReceived(commandSender.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_END_OF_TLV);
    EXPECT_EQ(mockCommandSenderDelegate.mError, CHIP_ERROR_END_OF_TLV);
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);

    DrainAndServiceIO();

    // Client sent status report with invalid action, server's exchange has been closed, so all it sent is an MRP Ack
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    CheckForInvalidAction(messageLog);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

TEST_F(TestCommandInteraction, TestCommandSender_WithWrongState)
{

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestCommandInteraction, TestCommandHandler_WithWrongState)
{
    ConcreteCommandPath requestCommandPath  = { kTestEndpointId, kTestClusterId, kTestCommandIdNoData };
    ConcreteCommandPath responseCommandPath = { kTestEndpointId, kTestClusterId, kTestCommandIdNoData };

    CommandHandlerWithUnrespondedCommand commandHandler(&mockCommandHandlerDelegate, requestCommandPath,
                                                        /* aRef = */ NullOptional);

    {
        // This simulates how cluster would call CommandHandler APIs synchronously. There would
        // be handle already acquired on the callers behalf.
        CommandHandler::Handle handle(&commandHandler);

        const CommandHandlerImpl::InvokeResponseParameters prepareParams(requestCommandPath);
        EXPECT_EQ(commandHandler.PrepareInvokeResponseCommand(responseCommandPath, prepareParams), CHIP_NO_ERROR);
    }
    EXPECT_TRUE(commandHandler.mMockCommandResponder.mChunks.IsNull());
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_WithSendCommand)
{

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

    AddInvokeRequestData(&commandSender);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    GenerateInvokeResponse(buf, kTestCommandIdWithData);
    bool moreChunkedMessages = false;
    EXPECT_EQ(commandSender.ProcessInvokeResponse(std::move(buf), moreChunkedMessages), CHIP_NO_ERROR);
    EXPECT_FALSE(moreChunkedMessages);
}

#if INET_CONFIG_ENABLE_TCP_ENDPOINT
// Large payloads are only carried over TCP.
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_LargePayloadBufferFitsLargeMessage)
{
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt, /* aIsTimedRequest = */ false,
                                     /* aSuppressResponse = */ false, /* aAllowLargePayload = */ true);

    ASSERT_EQ(commandSender.AllocateBuffer(), CHIP_NO_ERROR);

    // The buffer must hold a message of kMaxLargeSecureSduLengthBytes on the configuration under test.
    // Allow for the MIC reservation and the InvokeRequestMessage framing already written.
    constexpr uint32_t kFramingAllowance = 64;
    EXPECT_GE(commandSender.mInvokeRequestBuilder.GetWriter()->GetRemainingFreeLength(),
              static_cast<uint32_t>(kMaxLargeSecureSduLengthBytes - kMaxTagLen - kFramingAllowance));
}
#endif // INET_CONFIG_ENABLE_TCP_ENDPOINT

TEST_F(TestCommandInteraction, TestCommandHandler_WithSendEmptyCommand)
{
    ConcreteCommandPath requestCommandPath  = { kTestEndpointId, kTestClusterId, kTestCommandIdNoData };
    ConcreteCommandPath responseCommandPath = { kTestEndpointId, kTestClusterId, kTestCommandIdNoData };

    CommandHandlerWithUnrespondedCommand commandHandler(&mockCommandHandlerDelegate, requestCommandPath,
                                                        /* aRef = */ NullOptional);

    {
        // This simulates how cluster would call CommandHandler APIs synchronously. There would
        // be handle already acquired on the callers behalf.
        CommandHandler::Handle handle(&commandHandler);

        const CommandHandlerImpl::InvokeResponseParameters prepareParams(requestCommandPath);
        EXPECT_EQ(commandHandler.PrepareInvokeResponseCommand(responseCommandPath, prepareParams), CHIP_NO_ERROR);
        EXPECT_EQ(commandHandler.FinishCommand(), CHIP_NO_ERROR);
    }
    EXPECT_FALSE(commandHandler.mMockCommandResponder.mChunks.IsNull());
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_WithProcessReceivedMsg)
{

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

    GenerateInvokeResponse(buf, kTestCommandIdWithData);
    bool moreChunkedMessages = false;

    EXPECT_EQ(commandSender.ProcessInvokeResponse(std::move(buf), moreChunkedMessages), CHIP_NO_ERROR);
    EXPECT_FALSE(moreChunkedMessages);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_ExtendableApiWithProcessReceivedMsg)
{

    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    uint16_t mockCommandRef = 1;
    EXPECT_SUCCESS(pendingResponseTracker.Add(mockCommandRef));
    commandSender.mFinishedCommandCount = 1;

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

    GenerateInvokeResponse(buf, kTestCommandIdWithData);
    bool moreChunkedMessages = false;
    EXPECT_EQ(commandSender.ProcessInvokeResponse(std::move(buf), moreChunkedMessages), CHIP_NO_ERROR);
    EXPECT_FALSE(moreChunkedMessages);

    commandSender.FlushNoCommandResponse();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onNoResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 0);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_ExtendableApiWithProcessReceivedMsgContainingInvalidCommandRef)
{

    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    uint16_t mockCommandRef = 1;
    EXPECT_SUCCESS(pendingResponseTracker.Add(mockCommandRef));

    commandSender.mFinishedCommandCount = 1;

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

    uint16_t invalidResponseCommandRef = 2;
    GenerateInvokeResponse(buf, kTestCommandIdWithData, kTestClusterId, kTestEndpointId,
                           std::make_optional(invalidResponseCommandRef));
    bool moreChunkedMessages = false;
    EXPECT_EQ(commandSender.ProcessInvokeResponse(std::move(buf), moreChunkedMessages), CHIP_ERROR_KEY_NOT_FOUND);
    EXPECT_FALSE(moreChunkedMessages);

    commandSender.FlushNoCommandResponse();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onNoResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 0);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_ValidateSecondLargeAddRequestDataRollbacked)
{
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::AddRequestDataParameters addRequestDataParams;

    CommandSender::ConfigParameters config;
    config.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(commandSender.SetCommandSenderConfig(config), CHIP_NO_ERROR);

    // The specific values chosen here are arbitrary.
    uint16_t firstCommandRef  = 1;
    uint16_t secondCommandRef = 2;
    auto commandPathParams    = MakeTestCommandPath();
    SimpleTLVPayload simplePayloadWriter;
    addRequestDataParams.SetCommandRef(firstCommandRef);

    EXPECT_EQ(commandSender.AddRequestData(commandPathParams, simplePayloadWriter, addRequestDataParams), CHIP_NO_ERROR);

    uint32_t remainingSize = commandSender.mInvokeRequestBuilder.GetWriter()->GetRemainingFreeLength();
    // Because request is made of both request data and request path (commandPathParams), using
    // `remainingSize` is large enough fail.
    ForcedSizeBuffer requestData(remainingSize);

    addRequestDataParams.SetCommandRef(secondCommandRef);
    EXPECT_EQ(commandSender.AddRequestData(commandPathParams, requestData, addRequestDataParams), CHIP_ERROR_NO_MEMORY);

    // Confirm that we can still send out a request with the first command.
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 0);
}

TEST_F(TestCommandInteraction, TestCommandSender_FillUpRequest)
{
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::AddRequestDataParameters addRequestDataParams;

    CommandSender::ConfigParameters config;
    EXPECT_EQ(commandSender.SetCommandSenderConfig(config), CHIP_NO_ERROR);

    auto firstCommandPathParams = MakeTestCommandPath(kTestCommandIdIgnoreCommandFields);
    FillTLVBuffer payloadWriter;
    EXPECT_EQ(commandSender.AddRequestData(firstCommandPathParams, payloadWriter, addRequestDataParams), CHIP_NO_ERROR);

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

    sendResponse           = true;
    commandDispatchedCount = 0;
    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 0);
}

TEST_F(TestCommandInteraction, TestCommandHandler_CommandHandlerFillsUpResponse)
{
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::AddRequestDataParameters addRequestDataParams;

    CommandSender::ConfigParameters config;
    EXPECT_EQ(commandSender.SetCommandSenderConfig(config), CHIP_NO_ERROR);

    auto firstCommandPathParams = MakeTestCommandPath(kTestCommandIdFillResponseMessage);
    SimpleTLVPayload simplePayloadWriter;
    EXPECT_EQ(commandSender.AddRequestData(firstCommandPathParams, simplePayloadWriter, addRequestDataParams), CHIP_NO_ERROR);

    // Confirm that we can still send out a request with the first command.
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

    sendResponse           = true;
    commandDispatchedCount = 0;
    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 0);
}

TEST_F(TestCommandInteraction, TestCommandHandlerEncodeSimpleCommandData)
{
    // Send response which has simple command data and command path
    ValidateCommandHandlerEncodeInvokeResponseMessage(false /*aNeedStatusCode=false*/);
}

TEST_F(TestCommandInteraction, TestCommandHandlerCommandDataEncoding)
{
    auto path = MakeTestCommandPath();
    ConcreteCommandPath requestCommandPath(path.mEndpointId, path.mClusterId, path.mCommandId);
    CommandHandlerWithUnrespondedCommand commandHandler(nullptr, requestCommandPath, /* aRef = */ NullOptional);

    {
        // This simulates how cluster would call CommandHandler APIs synchronously. There would
        // be handle already acquired on the callers behalf.
        CommandHandler::Handle handle(&commandHandler);

        commandHandler.AddResponse(requestCommandPath, Fields());
    }
    EXPECT_FALSE(commandHandler.mMockCommandResponder.mChunks.IsNull());
}

TEST_F(TestCommandInteraction, TestCommandHandlerCommandEncodeFailure)
{
    auto path               = MakeTestCommandPath();
    auto requestCommandPath = ConcreteCommandPath(path.mEndpointId, path.mClusterId, path.mCommandId);
    CommandHandlerWithUnrespondedCommand commandHandler(nullptr, requestCommandPath, NullOptional);

    {
        // This simulates how cluster would call CommandHandler APIs synchronously. There would
        // be handle already acquired on the callers behalf.
        CommandHandler::Handle handle(&commandHandler);

        commandHandler.AddResponse(requestCommandPath, BadFields());
    }
    EXPECT_FALSE(commandHandler.mMockCommandResponder.mChunks.IsNull());
}

// Command Sender sends malformed invoke request, handler fails to process it and sends status report with invalid action
TEST_F(TestCommandInteraction, TestCommandHandlerInvalidMessageSync)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    chip::isCommandDispatched = false;
    AddInvalidInvokeRequestData(&commandSender);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_FALSE(chip::isCommandDispatched);
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.mError, CHIP_IM_GLOBAL_STATUS(InvalidAction));
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandHandlerCommandEncodeExternalFailure)
{
    auto path               = MakeTestCommandPath();
    auto requestCommandPath = ConcreteCommandPath(path.mEndpointId, path.mClusterId, path.mCommandId);
    CommandHandlerWithUnrespondedCommand commandHandler(nullptr, requestCommandPath, NullOptional);

    {
        // This simulates how cluster would call CommandHandler APIs synchronously. There would
        // be handle already acquired on the callers behalf.
        CommandHandler::Handle handle(&commandHandler);

        EXPECT_NE(commandHandler.AddResponseData(requestCommandPath, BadFields()), CHIP_NO_ERROR);
        commandHandler.AddStatus(requestCommandPath, Protocols::InteractionModel::Status::Failure);
    }
    EXPECT_FALSE(commandHandler.mMockCommandResponder.mChunks.IsNull());
}

TEST_F(TestCommandInteraction, TestCommandHandlerEncodeSimpleStatusCode)
{
    // Send response which has simple status code and command path
    ValidateCommandHandlerEncodeInvokeResponseMessage(true /*aNeedStatusCode=true*/);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_WithoutResponderCallingAddStatus)
{
    chip::app::ConcreteCommandPath requestCommandPath(kTestEndpointId, kTestClusterId, kTestCommandIdWithData);
    CommandHandlerImpl commandHandler(&mockCommandHandlerDelegate);

    commandHandler.AddStatus(requestCommandPath, Protocols::InteractionModel::Status::Failure);

    // Since calling AddStatus is supposed to be a no-operation when there is no responder, it is
    // hard to validate. Best way is to check that we are still in an Idle state afterwards
    EXPECT_TRUE(commandHandler.TestOnlyIsInIdleState());
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_WithoutResponderCallingAddResponse)
{
    chip::app::ConcreteCommandPath requestCommandPath(kTestEndpointId, kTestClusterId, kTestCommandIdWithData);
    CommandHandlerImpl commandHandler(&mockCommandHandlerDelegate);

    uint32_t sizeToFill = 50; // This is an arbitrary number, we need to select a non-zero value.
    ForcedSizeBuffer responseData(sizeToFill);
    EXPECT_EQ(commandHandler.AddResponseData(requestCommandPath, responseData.GetCommandId(), responseData), CHIP_NO_ERROR);

    // Since calling AddResponseData is supposed to be a no-operation when there is no responder, it is
    // hard to validate. Best way is to check that we are still in an Idle state afterwards
    EXPECT_TRUE(commandHandler.TestOnlyIsInIdleState());
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_WithoutResponderCallingDirectPrepareFinishCommandApis)
{
    chip::app::ConcreteCommandPath requestCommandPath(kTestEndpointId, kTestClusterId, kTestCommandIdWithData);
    CommandHandlerImpl commandHandler(&mockCommandHandlerDelegate);

    // We intentionally prevent successful calls to PrepareInvokeResponseCommand and FinishCommand when no
    // responder is present. This aligns with the design decision to promote AddStatus and AddResponseData
    // usage in such scenarios. See GitHub issue #32486 for discussions on phasing out external use of
    // these primitives.
    const CommandHandlerImpl::InvokeResponseParameters prepareParams(requestCommandPath);
    ConcreteCommandPath responseCommandPath = { kTestEndpointId, kTestClusterId, kTestCommandIdCommandSpecificResponse };
    EXPECT_EQ(commandHandler.PrepareInvokeResponseCommand(responseCommandPath, prepareParams), CHIP_ERROR_INCORRECT_STATE);

    EXPECT_EQ(commandHandler.GetCommandDataIBTLVWriter(), nullptr);

    EXPECT_EQ(commandHandler.FinishCommand(), CHIP_ERROR_INCORRECT_STATE);

    EXPECT_TRUE(commandHandler.TestOnlyIsInIdleState());
}

TEST_F(TestCommandInteraction, TestCommandHandler_WithOnInvokeReceivedNotExistCommand)
{
    System::PacketBufferHandle commandDatabuf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
    // Use some invalid endpoint / cluster / command.
    GenerateInvokeRequest(commandDatabuf, /* aSuppressResponse = */ false, /* aIsTimedRequest = */ false, 0xEF /* command */,
                          0xADBE /* cluster */, 0xDE /* endpoint */);
    CommandHandlerImpl commandHandler(&mockCommandHandlerDelegate);
    chip::isCommandDispatched = false;

    mockCommandHandlerDelegate.ResetCounter();
    MockCommandResponder mockCommandResponder;
    Protocols::InteractionModel::Status status =
        commandHandler.OnInvokeCommandRequest(mockCommandResponder, std::move(commandDatabuf), false);

    EXPECT_EQ(status, Protocols::InteractionModel::Status::InvalidAction);
    EXPECT_TRUE(mockCommandResponder.mChunks.IsNull());
    // TODO we can further validate the response is what we expected.
    EXPECT_FALSE(chip::isCommandDispatched);
}

TEST_F(TestCommandInteraction, TestCommandHandler_WithOnInvokeReceivedEmptyDataMsg)
{
    bool allBooleans[] = { true, false };
    for (auto messageIsTimed : allBooleans)
    {
        for (auto transactionIsTimed : allBooleans)
        {
            mockCommandHandlerDelegate.ResetCounter();
            CommandHandlerImpl commandHandler(&mockCommandHandlerDelegate);
            System::PacketBufferHandle commandDatabuf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

            chip::isCommandDispatched = false;
            GenerateInvokeRequest(commandDatabuf, /* aSuppressResponse = */ false, messageIsTimed, kTestCommandIdNoData);
            MockCommandResponder mockCommandResponder;
            Protocols::InteractionModel::Status status =
                commandHandler.OnInvokeCommandRequest(mockCommandResponder, std::move(commandDatabuf), transactionIsTimed);

            if (messageIsTimed != transactionIsTimed)
            {
                EXPECT_EQ(status, Protocols::InteractionModel::Status::TimedRequestMismatch);
                EXPECT_TRUE(mockCommandResponder.mChunks.IsNull());
            }
            else
            {
                EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
                EXPECT_FALSE(mockCommandResponder.mChunks.IsNull());
            }
            EXPECT_TRUE(chip::isCommandDispatched == (messageIsTimed == transactionIsTimed));
        }
    }
}

TEST_F(TestCommandInteraction, TestCommandSenderLegacyCallbackUnsupportedCommand)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender, kTestNonExistCommandId);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

// Because UnsupportedCommand is a path specific error we will expect it to come via on response when using Extended Path.
TEST_F(TestCommandInteraction, TestCommandSender_ExtendableCallbackUnsupportedCommand)
{

    mockCommandSenderExtendedDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderExtendedDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender, kTestNonExistCommandId);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderLegacyCallbackBuildingBatchCommandFails)
{
    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);
    app::CommandSender::PrepareCommandParameters prepareCommandParams;
    app::CommandSender::FinishCommandParameters finishCommandParams;
    prepareCommandParams.SetStartDataStruct(true).SetCommandRef(0);
    finishCommandParams.SetEndDataStruct(true).SetCommandRef(0);

    CommandSender::ConfigParameters config;
    config.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(commandSender.SetCommandSenderConfig(config), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
    // Even though we got an error saying invalid argument we are going to attempt
    // to add two commands.

    auto commandPathParams = MakeTestCommandPath();
    EXPECT_EQ(commandSender.PrepareCommand(commandPathParams, prepareCommandParams), CHIP_NO_ERROR);
    chip::TLV::TLVWriter * writer = commandSender.GetCommandDataIBTLVWriter();
    EXPECT_EQ(writer->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.FinishCommand(finishCommandParams), CHIP_NO_ERROR);
    // Preparing second command.
    prepareCommandParams.SetCommandRef(1);
    EXPECT_EQ(commandSender.PrepareCommand(commandPathParams, prepareCommandParams), CHIP_ERROR_INCORRECT_STATE);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSender_ExtendableCallbackBuildingBatchDuplicateCommandRefFails)
{
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);
    app::CommandSender::PrepareCommandParameters prepareCommandParams;
    app::CommandSender::FinishCommandParameters finishCommandParams;

    CommandSender::ConfigParameters config;
    config.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(commandSender.SetCommandSenderConfig(config), CHIP_NO_ERROR);

    prepareCommandParams.SetStartDataStruct(true).SetCommandRef(0);
    finishCommandParams.SetEndDataStruct(true).SetCommandRef(0);
    auto commandPathParams = MakeTestCommandPath();
    EXPECT_EQ(commandSender.PrepareCommand(commandPathParams, prepareCommandParams), CHIP_NO_ERROR);
    chip::TLV::TLVWriter * writer = commandSender.GetCommandDataIBTLVWriter();
    EXPECT_EQ(writer->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.FinishCommand(finishCommandParams), CHIP_NO_ERROR);
    // Preparing second command.
    prepareCommandParams.SetCommandRef(0);
    EXPECT_EQ(commandSender.PrepareCommand(commandPathParams, prepareCommandParams), CHIP_ERROR_INVALID_ARGUMENT);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSender_ExtendableCallbackBuildingBatchCommandSuccess)
{
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);
    app::CommandSender::PrepareCommandParameters prepareCommandParams;
    app::CommandSender::FinishCommandParameters finishCommandParams;

    CommandSender::ConfigParameters config;
    config.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(commandSender.SetCommandSenderConfig(config), CHIP_NO_ERROR);

    // The specific values chosen here are arbitrary. This test primarily verifies that we can
    // use a larger command reference value followed by a smaller one for subsequent command.
    uint16_t firstCommandRef  = 40;
    uint16_t secondCommandRef = 2;
    prepareCommandParams.SetStartDataStruct(true).SetCommandRef(firstCommandRef);
    finishCommandParams.SetEndDataStruct(true).SetCommandRef(firstCommandRef);
    auto commandPathParams = MakeTestCommandPath();
    EXPECT_EQ(commandSender.PrepareCommand(commandPathParams, prepareCommandParams), CHIP_NO_ERROR);
    chip::TLV::TLVWriter * writer = commandSender.GetCommandDataIBTLVWriter();
    EXPECT_EQ(writer->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.FinishCommand(finishCommandParams), CHIP_NO_ERROR);
    // Preparing second command.
    prepareCommandParams.SetCommandRef(secondCommandRef);
    finishCommandParams.SetCommandRef(secondCommandRef);
    EXPECT_EQ(commandSender.PrepareCommand(commandPathParams, prepareCommandParams), CHIP_NO_ERROR);
    writer = commandSender.GetCommandDataIBTLVWriter();
    EXPECT_EQ(writer->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.FinishCommand(finishCommandParams), CHIP_NO_ERROR);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderCommandSuccessResponseFlow)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 1u);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderGroupCommandNoResponseFlow)
{
    using chip::Revision::kFirstRevisionWithOptionalRequestFlags;

    auto checkGroupInvoke = [this](bool passSessionAtConstruction, std::optional<uint16_t> fallbackRevision) {
        mockCommandSenderDelegate.ResetCounter();
        SessionHandle groupSession = GetSessionBobToFriends();
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(),
                                         passSessionAtConstruction ? OptionalSessionHandleRef(groupSession) : std::nullopt);
        if (fallbackRevision.has_value())
        {
            ASSERT_SUCCESS(commandSender.SetFallbackPeerInteractionModelRevision(fallbackRevision));
        }

        AddInvokeRequestData(&commandSender);
        chip::Testing::MessageCapturer messageLog(*this);
        ASSERT_SUCCESS(commandSender.SendGroupCommandRequest(groupSession));

        DrainAndServiceIO();

        ASSERT_EQ(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));
        System::PacketBufferTLVReader reader;
        reader.Init(messageLog.MessagePayload(0).Retain());
        InvokeRequestMessage::Parser parser;
        ASSERT_SUCCESS(parser.Init(reader));
        bool flag = true;
        // Groupcast has no peer revision, so the fields are omitted only if the caller provided a fallback revision that
        // allows it.
        if (fallbackRevision.has_value() && *fallbackRevision >= kFirstRevisionWithOptionalRequestFlags)
        {
            EXPECT_EQ(parser.GetSuppressResponse(&flag), CHIP_END_OF_TLV);
            EXPECT_EQ(parser.GetTimedRequest(&flag), CHIP_END_OF_TLV);
        }
        else
        {
            ASSERT_SUCCESS(parser.GetSuppressResponse(&flag));
            EXPECT_FALSE(flag);
            flag = true;
            ASSERT_SUCCESS(parser.GetTimedRequest(&flag));
            EXPECT_FALSE(flag);
        }

        EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
        EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
        EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
        EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

        EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    };

    for (bool passSessionAtConstruction : { false, true })
    {
        for (std::optional<uint16_t> fallbackRevision :
             { std::optional<uint16_t>(), std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags - 1),
               std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags) })
        {
            checkGroupInvoke(passSessionAtConstruction, fallbackRevision);
        }
    }
}

TEST_F(TestCommandInteraction, TestCommandSenderGroupcastEncodingIsEnforced)
{
    // A CommandSender constructed for a group session does not encode the fields a unicast peer may require,
    // so it cannot send unicast.
    {
        SessionHandle groupSession = GetSessionBobToFriends();
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), groupSession);
        AddInvokeRequestData(&commandSender);
        EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // A CommandSender constructed for a unicast session cannot send groupcast.
    {
        SessionHandle unicastSession = GetSessionBobToAlice();
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), unicastSession);
        AddInvokeRequestData(&commandSender);
        EXPECT_EQ(commandSender.SendGroupCommandRequest(GetSessionBobToFriends()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // Groupcast cannot be timed: the first command is rejected when the group session is passed at construction,
    // and the send is rejected otherwise.
    {
        SessionHandle groupSession = GetSessionBobToFriends();
        app::CommandSender timedSender(&mockCommandSenderDelegate, &GetExchangeManager(), groupSession,
                                       /* aIsTimedRequest = */ true);
        EXPECT_EQ(timedSender.PrepareCommand(MakeTestCommandPath(kTestCommandIdWithData)), CHIP_ERROR_INVALID_ARGUMENT);
    }
    {
        app::CommandSender timedSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt,
                                       /* aIsTimedRequest = */ true);
        AddInvokeRequestData(&timedSender);
        EXPECT_EQ(timedSender.SendGroupCommandRequest(GetSessionBobToFriends()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_UnicastMissingSuppressResponseAndTimedRequestAreFalse)
{
    auto processUnicastInvoke = [](bool aIsTimedInvoke) {
        System::PacketBufferHandle commandDatabuf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        GenerateInvokeRequest(commandDatabuf, /* aSuppressResponse = */ false, /* aIsTimedRequest = */ false,
                              kTestCommandIdWithData, kTestClusterId, kTestEndpointId, /* aIncludeFlags = */ false);

        BasicCommandPathRegistry<4> basicCommandPathRegistry;
        MockCommandResponder mockCommandResponder;
        CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
        CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);
        return commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), aIsTimedInvoke);
    };

    commandDispatchedCount = 0;
    EXPECT_EQ(processUnicastInvoke(/* aIsTimedInvoke = */ false), Protocols::InteractionModel::Status::Success);
    EXPECT_EQ(commandDispatchedCount, 1u);

    // A missing TimedRequest is FALSE, which mismatches a Timed Invoke transaction.
    commandDispatchedCount = 0;
    EXPECT_EQ(processUnicastInvoke(/* aIsTimedInvoke = */ true), Protocols::InteractionModel::Status::TimedRequestMismatch);
    EXPECT_EQ(commandDispatchedCount, 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSenderUnicastOmitsFalseRequestFlags)
{
    struct EncodedFlags
    {
        CHIP_ERROR suppressResponseError;
        bool suppressResponse;
        CHIP_ERROR timedRequestError;
        bool timedRequest;
    };

    auto encodeUnicastInvoke = [this](std::optional<uint16_t> aPeerRevision, bool aIsTimedRequest, bool aSuppressResponse,
                                      std::optional<uint16_t> aFallbackRevision = std::nullopt) {
        SessionParameters peerParameters;
        peerParameters.SetMRPConfig(GetDefaultMRPConfig());
        if (aPeerRevision.has_value())
        {
            peerParameters.SetInteractionModelRevision(*aPeerRevision);
        }
        SessionHandle session = GetSessionBobToAlice();
        session->AsSecureSession()->SetRemoteSessionParameters(peerParameters);

        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), session, aIsTimedRequest,
                                         aSuppressResponse);
        if (aFallbackRevision.has_value())
        {
            EXPECT_SUCCESS(commandSender.SetFallbackPeerInteractionModelRevision(aFallbackRevision));
        }
        EXPECT_SUCCESS(commandSender.PrepareCommand(MakeTestCommandPath(kTestCommandIdWithData)));
        EXPECT_SUCCESS(commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams(aIsTimedRequest ? Optional<uint16_t>(1000)
                                                                                        : Optional<uint16_t>::Missing());
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_SUCCESS(commandSender.FinishCommand(finishCommandParams));

        System::PacketBufferHandle commandDatabuf;
        EXPECT_SUCCESS(commandSender.Finalize(commandDatabuf));

        System::PacketBufferTLVReader reader;
        reader.Init(commandDatabuf.CloneData());
        InvokeRequestMessage::Parser parser;
        EXPECT_SUCCESS(parser.Init(reader));

        EncodedFlags flags{ CHIP_NO_ERROR, true, CHIP_NO_ERROR, true };
        flags.suppressResponseError = parser.GetSuppressResponse(&flags.suppressResponse);
        flags.timedRequestError     = parser.GetTimedRequest(&flags.timedRequest);
        return flags;
    };

    using chip::Revision::kFirstRevisionWithOptionalRequestFlags;

    // The peer accepts omission: only a TRUE value is encoded.
    EncodedFlags flags =
        encodeUnicastInvoke(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedRequest = */ false, /* aSuppressResponse = */ false);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);

    flags =
        encodeUnicastInvoke(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedRequest = */ true, /* aSuppressResponse = */ false);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_SUCCESS(flags.timedRequestError);
    EXPECT_TRUE(flags.timedRequest);

    flags =
        encodeUnicastInvoke(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedRequest = */ false, /* aSuppressResponse = */ true);
    EXPECT_SUCCESS(flags.suppressResponseError);
    EXPECT_TRUE(flags.suppressResponse);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);

    // An older or unknown peer revision requires both fields.
    for (std::optional<uint16_t> peerRevision :
         { std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags - 1), std::optional<uint16_t>() })
    {
        flags = encodeUnicastInvoke(peerRevision, /* aIsTimedRequest = */ false, /* aSuppressResponse = */ false);
        EXPECT_SUCCESS(flags.suppressResponseError);
        EXPECT_FALSE(flags.suppressResponse);
        EXPECT_SUCCESS(flags.timedRequestError);
        EXPECT_FALSE(flags.timedRequest);
    }

    // The assumed revision is used only when the session does not report a revision.
    flags = encodeUnicastInvoke(std::nullopt, /* aIsTimedRequest = */ false, /* aSuppressResponse = */ false,
                                kFirstRevisionWithOptionalRequestFlags);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);

    flags = encodeUnicastInvoke(std::nullopt, /* aIsTimedRequest = */ true, /* aSuppressResponse = */ false,
                                kFirstRevisionWithOptionalRequestFlags);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_SUCCESS(flags.timedRequestError);
    EXPECT_TRUE(flags.timedRequest);

    // A revision reported by the session always wins over the assumed revision.
    flags = encodeUnicastInvoke(kFirstRevisionWithOptionalRequestFlags - 1, /* aIsTimedRequest = */ false,
                                /* aSuppressResponse = */ false, kFirstRevisionWithOptionalRequestFlags);
    EXPECT_SUCCESS(flags.suppressResponseError);
    EXPECT_SUCCESS(flags.timedRequestError);

    flags = encodeUnicastInvoke(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedRequest = */ false,
                                /* aSuppressResponse = */ false, kFirstRevisionWithOptionalRequestFlags - 1);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSenderConstructionSessionIsEnforced)
{
    auto setPeerRevision = [this](std::optional<uint16_t> aPeerRevision) {
        SessionParameters peerParameters;
        peerParameters.SetMRPConfig(GetDefaultMRPConfig());
        if (aPeerRevision.has_value())
        {
            peerParameters.SetInteractionModelRevision(*aPeerRevision);
        }
        GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(peerParameters);
    };

    using chip::Revision::kFirstRevisionWithOptionalRequestFlags;

    // A send session that is not the construction session is rejected, even when both are unicast.
    {
        SessionHandle session = GetSessionBobToAlice();
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), session);
        AddInvokeRequestData(&commandSender);
        EXPECT_EQ(commandSender.SendCommandRequest(GetSessionAliceToBob()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // A handler on the peer accepts the message with the fields omitted.
    {
        setPeerRevision(kFirstRevisionWithOptionalRequestFlags);
        mockCommandSenderDelegate.ResetCounter();
        SessionHandle session     = GetSessionBobToAlice();
        const auto referenceCount = session->AsSecureSession()->GetReferenceCount();
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), session);
        AddInvokeRequestData(&commandSender);
        EXPECT_SUCCESS(commandSender.SendCommandRequest(GetSessionBobToAlice()));
        DrainAndServiceIO();
        EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 1);
        EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
        EXPECT_EQ(session->AsSecureSession()->GetReferenceCount(), referenceCount);
    }

    // Without a session at construction, the request can be sent on any session.
    {
        setPeerRevision(kFirstRevisionWithOptionalRequestFlags);
        mockCommandSenderDelegate.ResetCounter();
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);
        AddInvokeRequestData(&commandSender);
        EXPECT_SUCCESS(commandSender.SendCommandRequest(GetSessionBobToAlice()));
        DrainAndServiceIO();
        EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 1);
        EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    }

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSenderConstructionSessionDoesNotShift)
{
    ExpireSessionBobToAlice();
    ExpireSessionAliceToBob();
    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(CreateCASESessionAliceToBob());

    SessionHandle originalSession = GetSessionBobToAlice();
    app::CommandSender originalSender(&mockCommandSenderDelegate, &GetExchangeManager(), originalSession);
    app::CommandSender replacementSender(&mockCommandSenderDelegate, &GetExchangeManager(), originalSession);
    AddInvokeRequestData(&originalSender);
    AddInvokeRequestData(&replacementSender);

    SessionHolder replacement;
    ASSERT_SUCCESS(GetSecureSessionManager().InjectCaseSessionWithTestKey(
        replacement, 0x1234, 0x2345, GetBobFabric()->GetNodeId(), GetAliceFabric()->GetNodeId(), GetBobFabricIndex(),
        GetAliceAddress(), CryptoContext::SessionRole::kInitiator));
    auto replacementSession = replacement.Get();
    ASSERT_TRUE(replacementSession.HasValue());
    EXPECT_EQ(originalSession->GetPeer(), replacementSession.Value()->GetPeer());
    EXPECT_FALSE(originalSession == replacementSession.Value());

    GetSecureSessionManager().GetSecureSessions().NewerSessionAvailable(replacementSession.Value()->AsSecureSession());

    EXPECT_EQ(replacementSender.SendCommandRequest(replacementSession.Value()), CHIP_ERROR_INVALID_ARGUMENT);
    mockCommandSenderDelegate.ResetCounter();
    ASSERT_SUCCESS(originalSender.SendCommandRequest(originalSession));
    DrainAndServiceIO();
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSenderReleasedConstructionSessionIsRejected)
{
    SessionHandle session = GetSessionBobToAlice();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), session);
    AddInvokeRequestData(&commandSender);

    ExpireSessionBobToAlice();

    EXPECT_EQ(commandSender.SendCommandRequest(session), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSenderInactiveConstructionSessionIsRejected)
{
    SessionHandle session = GetSessionBobToAlice();
    ExpireSessionBobToAlice();
    ASSERT_FALSE(session->IsActiveSession());

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), session);
    EXPECT_EQ(commandSender.PrepareCommand(MakeTestCommandPath(kTestCommandIdWithData)), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(commandSender.SendCommandRequest(session), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSenderRecreatedGroupSession)
{
    std::unique_ptr<app::CommandSender> commandSender;
    {
        Transport::OutgoingGroupSession constructionSession(GetFriendsGroupId(), GetBobFabricIndex());
        SessionHandle session(constructionSession);
        commandSender = std::make_unique<app::CommandSender>(&mockCommandSenderDelegate, &GetExchangeManager(), session);
    }
    AddInvokeRequestData(commandSender.get());

    Transport::OutgoingGroupSession differentGroup(static_cast<GroupId>(GetFriendsGroupId() + 1), GetBobFabricIndex());
    EXPECT_EQ(commandSender->SendGroupCommandRequest(SessionHandle(differentGroup)), CHIP_ERROR_INVALID_ARGUMENT);
    Transport::OutgoingGroupSession differentFabric(GetFriendsGroupId(), GetAliceFabricIndex());
    EXPECT_EQ(commandSender->SendGroupCommandRequest(SessionHandle(differentFabric)), CHIP_ERROR_INVALID_ARGUMENT);

    Transport::OutgoingGroupSession equivalentSession(GetFriendsGroupId(), GetBobFabricIndex());
    mockCommandSenderDelegate.ResetCounter();
    ASSERT_SUCCESS(commandSender->SendGroupCommandRequest(SessionHandle(equivalentSession)));
    DrainAndServiceIO();
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_GroupcastOmitsSuppressResponseAndTimedRequest)
{
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    SessionHandle groupSession = GetSessionBobToFriends();
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     groupSession, &pendingResponseTracker);
    EXPECT_SUCCESS(commandSender.SetFallbackPeerInteractionModelRevision(chip::Revision::kFirstRevisionWithOptionalRequestFlags));

    constexpr GroupId kTestGroupId = 0x0101;
    {
        CommandPathParams commandPath = MakeTestGroupCommandPath(kTestGroupId, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_SUCCESS(commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_SUCCESS(commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_SUCCESS(commandSender.FinishCommand(finishCommandParams));
    }

    // The assumed revision cannot change once the first command was encoded; the check below on the encoded
    // message verifies that the rejected call did not change the encoding.
    EXPECT_EQ(commandSender.SetFallbackPeerInteractionModelRevision(std::nullopt), CHIP_ERROR_INCORRECT_STATE);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_SUCCESS(commandSender.Finalize(commandDatabuf));

    {
        System::PacketBufferTLVReader reader;
        reader.Init(commandDatabuf.CloneData());
        InvokeRequestMessage::Parser parser;
        EXPECT_SUCCESS(parser.Init(reader));
        bool flag = true;
        EXPECT_EQ(parser.GetSuppressResponse(&flag), CHIP_END_OF_TLV);
        EXPECT_EQ(parser.GetTimedRequest(&flag), CHIP_END_OF_TLV);
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockGroupCommandResponder mockGroupCommandResponder(kTestGroupId, GetBobFabricIndex());
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockGroupCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    commandDispatchedCount = 0;
    Protocols::InteractionModel::Status status =
        commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), /* isTimedInvoke = */ false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
    EXPECT_EQ(commandDispatchedCount, 1u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_GroupcastWithLegacySuppressResponseAndTimedRequest)
{
    constexpr GroupId kTestGroupId = 0x0101;

    auto processGroupInvoke = [this](bool aIsTimedRequest) {
        mockCommandSenderExtendedDelegate.ResetCounter();
        PendingResponseTrackerImpl pendingResponseTracker;
        app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                         std::nullopt, &pendingResponseTracker, aIsTimedRequest, /* aSuppressResponse = */ false);
        {
            CommandPathParams commandPath = MakeTestGroupCommandPath(kTestGroupId, kTestClusterId, kTestCommandIdWithData);
            app::CommandSender::PrepareCommandParameters prepareCommandParams;
            prepareCommandParams.SetStartDataStruct(true);
            EXPECT_SUCCESS(commandSender.PrepareCommand(commandPath, prepareCommandParams));
            EXPECT_SUCCESS(commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
            app::CommandSender::FinishCommandParameters finishCommandParams;
            finishCommandParams.SetEndDataStruct(true);
            EXPECT_SUCCESS(commandSender.FinishCommand(finishCommandParams));
        }

        System::PacketBufferHandle commandDatabuf;
        EXPECT_SUCCESS(commandSender.Finalize(commandDatabuf));

        BasicCommandPathRegistry<4> basicCommandPathRegistry;
        MockGroupCommandResponder mockGroupCommandResponder(kTestGroupId, GetBobFabricIndex());
        CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockGroupCommandResponder };
        CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);
        return commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), /* isTimedInvoke = */ false);
    };

    // Older senders include SuppressResponse and TimedRequest set to false; their presence is not an error.
    commandDispatchedCount = 0;
    EXPECT_EQ(processGroupInvoke(/* aIsTimedRequest = */ false), Protocols::InteractionModel::Status::Success);
    EXPECT_EQ(commandDispatchedCount, 1u);

    // A groupcast invoke is never part of a timed transaction, so TimedRequest set to true is a mismatch.
    commandDispatchedCount = 0;
    EXPECT_EQ(processGroupInvoke(/* aIsTimedRequest = */ true), Protocols::InteractionModel::Status::TimedRequestMismatch);
    EXPECT_EQ(commandDispatchedCount, 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandResponseSender_GroupcastValidationFailureSendsNoStatusResponse)
{
    // Group requests suppress responses even when SuppressResponse is false.
    // A forbidden TimedRequest flag must fail validation without sending a StatusResponse.
    constexpr GroupId kTestGroupId = 0x0101;

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt,
                                     /* aIsTimedRequest = */ true);
    {
        CommandPathParams commandPath = MakeTestGroupCommandPath(kTestGroupId, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_SUCCESS(commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_SUCCESS(commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_SUCCESS(commandSender.FinishCommand(finishCommandParams));
    }

    System::PacketBufferHandle commandDatabuf;
    EXPECT_SUCCESS(commandSender.Finalize(commandDatabuf));

    class CommandResponseSenderDoneCallback : public CommandResponseSender::Callback
    {
    public:
        void OnDone(CommandResponseSender &) override { mOnDoneCalled = true; }
        bool mOnDoneCalled = false;
    } doneCallback;

    chip::Testing::MessageCapturer messageLog(*this);
    {
        CommandResponseSender responseSender(&doneCallback, &mockCommandHandlerDelegate);
        TestExchangeDelegate exchangeDelegate;
        Transport::IncomingGroupSession incomingSession(kTestGroupId, GetBobFabricIndex(), GetBobFabric()->GetNodeId());
        SessionHandle incomingGroupSession(incomingSession);
        Messaging::ExchangeContext * exchange = GetExchangeManager().NewContext(incomingGroupSession, &exchangeDelegate);
        ASSERT_NE(exchange, nullptr);

        // A group exchange cannot be timed, so the true TimedRequest field is a mismatch.
        responseSender.OnInvokeCommandRequest(exchange, std::move(commandDatabuf), /* isTimedInvoke = */ false);
        DrainAndServiceIO();
        EXPECT_TRUE(doneCallback.mOnDoneCalled);
        EXPECT_EQ(messageLog.MessageCount(), 0u);
    }

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandResponseSender_MalformedGroupcastSendsNoStatusResponse)
{
    constexpr GroupId kTestGroupId = 0x0101;
    System::PacketBufferTLVWriter writer;
    writer.Init(System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize));
    ASSERT_SUCCESS(writer.PutBoolean(TLV::AnonymousTag(), false));
    System::PacketBufferHandle malformedPayload;
    ASSERT_SUCCESS(writer.Finalize(&malformedPayload));

    BasicCommandPathRegistry<4> registry;
    MockGroupCommandResponder groupResponder(kTestGroupId, GetBobFabricIndex());
    CommandHandlerImpl::TestOnlyOverrides overrides{ &registry, &groupResponder };
    CommandHandlerImpl handler(overrides, &mockCommandHandlerDelegate);
    EXPECT_EQ(handler.ProcessInvokeRequest(malformedPayload.CloneData(), /* isTimedInvoke = */ false),
              Protocols::InteractionModel::Status::InvalidAction);
    EXPECT_TRUE(handler.IsGroupRequest());

    class DoneCallback : public CommandResponseSender::Callback
    {
    public:
        void OnDone(CommandResponseSender &) override { mCallCount++; }
        unsigned mCallCount = 0;
    } callback;

    chip::Testing::MessageCapturer messageLog(*this);
    {
        CommandResponseSender responseSender(&callback, &mockCommandHandlerDelegate);
        TestExchangeDelegate exchangeDelegate;
        Transport::IncomingGroupSession incomingSession(kTestGroupId, GetBobFabricIndex(), GetBobFabric()->GetNodeId());
        SessionHandle incomingGroupSession(incomingSession);
        auto * exchange = GetExchangeManager().NewContext(incomingGroupSession, &exchangeDelegate);
        ASSERT_NE(exchange, nullptr);

        responseSender.OnInvokeCommandRequest(exchange, std::move(malformedPayload), /* isTimedInvoke = */ false);
        DrainAndServiceIO();
        EXPECT_EQ(callback.mCallCount, 1u);
        EXPECT_EQ(messageLog.MessageCount(), 0u);
    }
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderSuppressResponseFlow)
{
    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt, /* aIsTimedRequest = */ false,
                                     /* aSuppressResponse = */ true);

    AddInvokeRequestData(&commandSender);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    // Since aSuppressResponse is true, the server will receive the request and suppress the response.
    // Therefore, no response should be sent back to the client.
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderSuppressResponseSuppressStatusResponse)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt, /* aIsTimedRequest = */ false,
                                     /* aSuppressResponse = */ true);

    chip::isCommandDispatched = false;
    AddInvalidInvokeRequestData(&commandSender);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_FALSE(chip::isCommandDispatched);
    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    // When suppressResponse is set to be true, any responses should be suppressed.
    // The StatusResponse (if the status is not success) will not be sent.
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(commandSender.GetInvokeResponseMessageCount(), 0u);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderCommandAsyncSuccessResponseFlow)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommand = true;

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 1u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 2u);

    // Decrease CommandHandler refcount and send response
    asyncCommandHandle = nullptr;

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, CommandSenderDeletedWhenResponseIsPending)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender * commandSender =
        Platform::New<app::CommandSender>(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(commandSender);
    asyncCommand = true;

    EXPECT_SUCCESS(commandSender->SendCommandRequest(GetSessionBobToAlice()));

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 1u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 2u);

    // This is NOT deleting CommandSender in one of the callbacks, so we are not violating
    // the API contract. CommandSender is deleted when no message is being processed which
    // is a time that deleting CommandSender is considered safe.
    Platform::Delete(commandSender);

    // Decrease CommandHandler refcount and send response
    asyncCommandHandle = nullptr;

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderCommandSpecificResponseFlow)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender, kTestCommandIdCommandSpecificResponse);
    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderCommandFailureResponseFlow)
{

    mockCommandSenderDelegate.ResetCounter();
    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender, kTestNonExistCommandId);

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 1);
    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandSenderAbruptDestruction)
{

    //
    // Don't send back a response, just keep the CommandHandler
    // hanging to give us enough time to do what we want with the CommandSender object.
    //
    sendResponse = false;

    mockCommandSenderDelegate.ResetCounter();

    {
        app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

        AddInvokeRequestData(&commandSender, kTestCommandIdCommandSpecificResponse);

        EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

        DrainAndServiceIO();

        //
        // No callbacks should be invoked yet - let's validate that.
        //
        EXPECT_EQ(mockCommandSenderDelegate.onResponseCalledTimes, 0);
        EXPECT_EQ(mockCommandSenderDelegate.onFinalCalledTimes, 0);
        EXPECT_EQ(mockCommandSenderDelegate.onErrorCalledTimes, 0);

        EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 1u);
    }

    //
    // Upon the sender being destructed by the application, our exchange should get cleaned up too.
    //
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
}

TEST_F(TestCommandInteraction, TestCommandHandler_RejectMultipleIdenticalCommands)
{

    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    // Command ID is not important here, since the command handler should reject the commands without handling it.
    auto commandPathParams = MakeTestCommandPath(kTestCommandIdCommandSpecificResponse);

    for (uint16_t i = 0; i < 2; i++)
    {
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        prepareCommandParams.SetCommandRef(i);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPathParams, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));

        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        finishCommandParams.SetCommandRef(i);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(mockCommandSenderExtendedDelegate.onResponseCalledTimes, 0);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onFinalCalledTimes, 1);
    EXPECT_EQ(mockCommandSenderExtendedDelegate.onErrorCalledTimes, 1);
    EXPECT_FALSE(chip::isCommandDispatched);

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

#if CONFIG_BUILD_FOR_HOST_UNIT_TEST

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_RejectsMultipleCommandsWithIdenticalCommandRef)
{

    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_SUCCESS(commandSender.SetCommandSenderConfig(configParameters));

    uint16_t numberOfCommandsToSend = 2;
    {
        CommandPathParams requestCommandPaths[] = {
            MakeTestCommandPath(kTestCommandIdWithData),
            MakeTestCommandPath(kTestCommandIdCommandSpecificResponse),
        };

        uint16_t hardcodedCommandRef = 0;

        for (uint16_t i = 0; i < numberOfCommandsToSend; i++)
        {
            app::CommandSender::PrepareCommandParameters prepareCommandParams;
            prepareCommandParams.SetStartDataStruct(true);
            prepareCommandParams.SetCommandRef(i);
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(requestCommandPaths[i], prepareCommandParams));
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
            // TODO fix this comment
            // We are taking advantage of the fact that the commandRef was set into finishCommandParams during PrepareCommand
            // But setting it to a different value here, we are overriding what it was supposed to be.
            app::CommandSender::FinishCommandParameters finishCommandParams;
            finishCommandParams.SetEndDataStruct(true);
            finishCommandParams.SetCommandRef(hardcodedCommandRef);
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.TestOnlyFinishCommand(finishCommandParams));
        }
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    // Hackery to steal the InvokeRequest buffer from commandSender.
    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::InvalidAction);

    EXPECT_EQ(commandDispatchedCount, 0u);
}

#endif // CONFIG_BUILD_FOR_HOST_UNIT_TEST

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_RejectMultipleCommandsWhenHandlerOnlySupportsOne)
{

    isCommandDispatched = false;

    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    uint16_t numberOfCommandsToSend = 2;
    {
        CommandPathParams requestCommandPaths[] = {
            MakeTestCommandPath(kTestCommandIdWithData),
            MakeTestCommandPath(kTestCommandIdCommandSpecificResponse),
        };

        for (uint16_t i = 0; i < numberOfCommandsToSend; i++)
        {
            app::CommandSender::PrepareCommandParameters prepareCommandParams;
            prepareCommandParams.SetStartDataStruct(true);
            prepareCommandParams.SetCommandRef(i);
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(requestCommandPaths[i], prepareCommandParams));
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
            app::CommandSender::FinishCommandParameters finishCommandParams;
            finishCommandParams.SetEndDataStruct(true);
            finishCommandParams.SetCommandRef(i);
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
        }
    }

    // Hackery to steal the InvokeRequest buffer from commandSender.
    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    sendResponse           = true;
    commandDispatchedCount = 0;

    CommandHandlerImpl commandHandler(&mockCommandHandlerDelegate);
    MockCommandResponder mockCommandResponder;
    Protocols::InteractionModel::Status status =
        commandHandler.OnInvokeCommandRequest(mockCommandResponder, std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::InvalidAction);
    EXPECT_TRUE(mockCommandResponder.mChunks.IsNull());

    EXPECT_EQ(commandDispatchedCount, 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_AcceptMultipleCommands)
{

    isCommandDispatched = false;

    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    uint16_t numberOfCommandsToSend = 2;
    {
        CommandPathParams requestCommandPaths[] = {
            MakeTestCommandPath(kTestCommandIdWithData),
            MakeTestCommandPath(kTestCommandIdCommandSpecificResponse),
        };

        for (uint16_t i = 0; i < numberOfCommandsToSend; i++)
        {
            app::CommandSender::PrepareCommandParameters prepareCommandParams;
            prepareCommandParams.SetStartDataStruct(true);
            prepareCommandParams.SetCommandRef(i);
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(requestCommandPaths[i], prepareCommandParams));
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
            app::CommandSender::FinishCommandParameters finishCommandParams;
            finishCommandParams.SetEndDataStruct(true);
            finishCommandParams.SetCommandRef(i);
            EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
        }
        commandSender.MoveToState(app::CommandSender::State::AddedCommand);
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    // Hackery to steal the InvokeRequest buffer from commandSender.
    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    sendResponse = true;
    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(commandDispatchedCount, 2u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_FillUpInvokeResponseMessageWhereSecondResponseIsStatusResponse)
{
    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    commandHandler.mReserveSpaceForMoreChunkMessages = true;
    ConcreteCommandPath requestCommandPath1          = { kTestEndpointId, kTestClusterId, kTestCommandIdFillResponseMessage };
    ConcreteCommandPath requestCommandPath2          = { kTestEndpointId, kTestClusterId, kTestCommandIdCommandSpecificResponse };

    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath1, std::make_optional<uint16_t>(static_cast<uint16_t>(1))),
              CHIP_NO_ERROR);
    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath2, std::make_optional<uint16_t>(static_cast<uint16_t>(2))),
              CHIP_NO_ERROR);

    uint32_t sizeToLeave = 0;
    FillCurrentInvokeResponseBuffer(&commandHandler, requestCommandPath1, sizeToLeave);
    uint32_t remainingSize = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    EXPECT_EQ(remainingSize, sizeToLeave);

    AddInvokeResponseData(&commandHandler, /* aNeedStatusCode = */ true, kTestCommandIdCommandSpecificResponse,
                          kTestCommandIdCommandSpecificResponse);

    remainingSize = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    EXPECT_GT(remainingSize, sizeToLeave);
}
TEST_F_FROM_FIXTURE(TestCommandInteraction,
                    TestCommandHandler_FillUpInvokeResponseMessageWhereSecondResponseIsDataResponsePrimative)
{
    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    commandHandler.mReserveSpaceForMoreChunkMessages = true;
    ConcreteCommandPath requestCommandPath1          = { kTestEndpointId, kTestClusterId, kTestCommandIdFillResponseMessage };
    ConcreteCommandPath requestCommandPath2          = { kTestEndpointId, kTestClusterId, kTestCommandIdCommandSpecificResponse };

    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath1, std::make_optional<uint16_t>(static_cast<uint16_t>(1))),
              CHIP_NO_ERROR);
    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath2, std::make_optional<uint16_t>(static_cast<uint16_t>(2))),
              CHIP_NO_ERROR);

    uint32_t sizeToLeave = 0;
    FillCurrentInvokeResponseBuffer(&commandHandler, requestCommandPath1, sizeToLeave);
    uint32_t remainingSize = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    EXPECT_EQ(remainingSize, sizeToLeave);

    AddInvokeResponseData(&commandHandler, /* aNeedStatusCode = */ false, kTestCommandIdCommandSpecificResponse,
                          kTestCommandIdCommandSpecificResponse);

    remainingSize = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    EXPECT_GT(remainingSize, sizeToLeave);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_FillUpInvokeResponseMessageWhereSecondResponseIsDataResponse)
{
    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);
    commandHandler.mReserveSpaceForMoreChunkMessages = true;
    ConcreteCommandPath requestCommandPath1          = { kTestEndpointId, kTestClusterId, kTestCommandIdFillResponseMessage };
    ConcreteCommandPath requestCommandPath2          = { kTestEndpointId, kTestClusterId, kTestCommandIdCommandSpecificResponse };

    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath1, std::make_optional<uint16_t>(static_cast<uint16_t>(1))),
              CHIP_NO_ERROR);
    EXPECT_EQ(basicCommandPathRegistry.Add(requestCommandPath2, std::make_optional<uint16_t>(static_cast<uint16_t>(2))),
              CHIP_NO_ERROR);

    uint32_t sizeToLeave = 0;
    FillCurrentInvokeResponseBuffer(&commandHandler, requestCommandPath1, sizeToLeave);
    uint32_t remainingSize = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    EXPECT_EQ(remainingSize, sizeToLeave);

    uint32_t sizeToFill = 50;
    ForcedSizeBuffer responseData(sizeToFill);
    EXPECT_EQ(commandHandler.AddResponseData(requestCommandPath2, responseData.GetCommandId(), responseData), CHIP_NO_ERROR);

    remainingSize = commandHandler.mInvokeResponseBuilder.GetWriter()->GetRemainingFreeLength();
    EXPECT_GT(remainingSize, sizeToLeave);
}

#if CONFIG_BUILD_FOR_HOST_UNIT_TEST
//
// This test needs a special unit-test only API being exposed in ExchangeContext to be able to correctly simulate
// the release of a session on the exchange.
//
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReleaseWithExchangeClosed)
{

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommandHandle = nullptr;
    asyncCommand       = true;

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    // Verify that async command handle has been allocated
    ASSERT_NE(asyncCommandHandle.Get(), nullptr);

    // Mimic closure of the exchange that would happen on a session release and verify that releasing the handle there-after
    // is handled gracefully.
    asyncCommandHandle.TestOnlyReleaseSession();
    asyncCommandHandle = nullptr;
}
#endif

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_GetExchangeContextWhenAsync)
{

    app::CommandSender commandSender(&mockCommandSenderDelegate, &GetExchangeManager(), std::nullopt);

    AddInvokeRequestData(&commandSender);
    asyncCommandHandle = nullptr;
    asyncCommand       = true;

    EXPECT_EQ(commandSender.SendCommandRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    // Verify that async command handle has been allocated
    CommandHandler * handler = asyncCommandHandle.Get();
    ASSERT_NE(handler, nullptr);

    // when gone async: Ensure that GetExchangeContext returns nullptr while TryGetExchangeContextWhenAsync returns a valid pointer
    ASSERT_EQ(handler->GetExchangeContext(), nullptr);

    // Cast to CommandHandlerImpl to access TryGetExchangeContextWhenAsync, which is not accessible via CommandHandler
    auto * impl = static_cast<CommandHandlerImpl *>(handler);
    ASSERT_NE(impl->TryGetExchangeContextWhenAsync(), nullptr);

    asyncCommandHandle = nullptr;

    DrainAndServiceIO();

    EXPECT_EQ(GetNumActiveCommandResponderObjects(), 0u);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_DelayReportData)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(1);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::DelayReportData delayReportData;
    delayReportData.delayMinMs          = 1000;
    delayReportData.delayJitterWindowMs = 500;
    commandSender.SetDelayReportData(delayReportData);

    // Prepare a command
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    uint64_t delayMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
    EXPECT_GE(delayMs, 1000u);
    EXPECT_LT(delayMs, 1500u);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_DelayReportData_Deduplication)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::DelayReportData delayReportData;
    delayReportData.delayMinMs          = 1000;
    delayReportData.delayJitterWindowMs = 500;
    commandSender.SetDelayReportData(delayReportData);

    // Prepare 2 commands targeting the SAME endpoint (kTestEndpointId) with different command IDs
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdCommandSpecificResponse);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
}

#if CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_DelayReportData_MultipleEndpoints)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::DelayReportData delayReportData;
    delayReportData.delayMinMs          = 1000;
    delayReportData.delayJitterWindowMs = 500;
    commandSender.SetDelayReportData(delayReportData);

    // Command 1 on Endpoint 1
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestEndpointId, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }
    // Command 2 on Endpoint 2
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestEndpointId2, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 2u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[1], kTestEndpointId2);
}
#endif // CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_DelayReportData_InvalidCommandPath)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(1);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::DelayReportData delayReportData;
    delayReportData.delayMinMs          = 1000;
    delayReportData.delayJitterWindowMs = 500;
    commandSender.SetDelayReportData(delayReportData);

    // Command with non-existent / unsupported command ID
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestNonExistCommandId);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    // When all commands in invoke are invalid/unsupported, no endpoints should be recorded and OnDelayReport must not be called.
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 0);
    EXPECT_TRUE(mockCommandHandlerDelegate.mLastTargetedEndpoints.empty());
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_DelayReportData_Groupcast)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    InvokeRequestMessage::DelayReportData delayReportData;
    delayReportData.delayMinMs          = 1000;
    delayReportData.delayJitterWindowMs = 500;
    commandSender.SetDelayReportData(delayReportData);

    constexpr GroupId kTestGroupId = 0x0101; // Group 1 in GroupTesting::InitData maps to endpoint 1

    // Prepare group command
    {
        CommandPathParams commandPath = MakeTestGroupCommandPath(kTestGroupId, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockGroupCommandResponder mockGroupCommandResponder(kTestGroupId, GetBobFabricIndex());
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockGroupCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(1);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::ReportDelay reportDelay;
    reportDelay.reportDelayMin          = 25; // 1000 ms
    reportDelay.reportDelayJitterWindow = 13; // 520 ms
    commandSender.SetReportDelay(reportDelay);

    // Prepare a command
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    uint64_t delayMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
    EXPECT_GE(delayMs, 1000u);
    EXPECT_LT(delayMs, 1520u);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_Deduplication)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::ReportDelay reportDelay;
    reportDelay.reportDelayMin          = 25; // 1000 ms
    reportDelay.reportDelayJitterWindow = 13; // 520 ms
    commandSender.SetReportDelay(reportDelay);

    // Prepare 2 commands targeting the SAME endpoint (kTestEndpointId) with different command IDs
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdCommandSpecificResponse);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
}

#if CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1
TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_MultipleEndpoints)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::ReportDelay reportDelay;
    reportDelay.reportDelayMin          = 25; // 1000 ms
    reportDelay.reportDelayJitterWindow = 13; // 520 ms
    commandSender.SetReportDelay(reportDelay);

    // Command 1 on Endpoint 1
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestEndpointId, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(0);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }
    // Command 2 on Endpoint 2
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestEndpointId2, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(1);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 2u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[1], kTestEndpointId2);
}
#endif // CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_InvalidCommandPath)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(1);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.SetCommandSenderConfig(configParameters));

    InvokeRequestMessage::ReportDelay reportDelay;
    reportDelay.reportDelayMin          = 25; // 1000 ms
    reportDelay.reportDelayJitterWindow = 13; // 520 ms
    commandSender.SetReportDelay(reportDelay);

    // Command with non-existent / unsupported command ID
    {
        CommandPathParams commandPath = MakeTestCommandPath(kTestNonExistCommandId);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    // When all commands in invoke are invalid/unsupported, no endpoints should be recorded and OnDelayReport must not be called.
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 0);
    EXPECT_TRUE(mockCommandHandlerDelegate.mLastTargetedEndpoints.empty());
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_Groupcast)
{
    isCommandDispatched = false;
    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);

    InvokeRequestMessage::ReportDelay reportDelay;
    reportDelay.reportDelayMin          = 25; // 1000 ms
    reportDelay.reportDelayJitterWindow = 13; // 520 ms
    commandSender.SetReportDelay(reportDelay);

    constexpr GroupId kTestGroupId = 0x0101; // Group 1 in GroupTesting::InitData maps to endpoint 1

    // Prepare group command
    {
        CommandPathParams commandPath = MakeTestGroupCommandPath(kTestGroupId, kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true);
        EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));
    }

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockGroupCommandResponder mockGroupCommandResponder(kTestGroupId, GetBobFabricIndex());
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockGroupCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    mockCommandHandlerDelegate.ResetCounter();
    commandDispatchedCount = 0;

    Protocols::InteractionModel::Status status = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);

    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
}

Protocols::InteractionModel::Status
TestCommandInteraction::ProcessCommandWithReportDelay(const InvokeRequestMessage::ReportDelay & aReportDelay,
                                                      bool aReportDeferralActive, std::optional<GroupId> aGroupId,
                                                      const std::optional<InvokeRequestMessage::DelayReportData> & aDelayReportData)
{
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);
    commandSender.SetReportDelay(aReportDelay);
    commandSender.SetDelayReportData(aDelayReportData);

    CommandPathParams commandPath = aGroupId.has_value()
        ? MakeTestGroupCommandPath(*aGroupId, kTestClusterId, kTestCommandIdWithData)
        : MakeTestCommandPath(kTestCommandIdWithData);
    app::CommandSender::PrepareCommandParameters prepareCommandParams;
    prepareCommandParams.SetStartDataStruct(true);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
    app::CommandSender::FinishCommandParameters finishCommandParams;
    finishCommandParams.SetEndDataStruct(true);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));

    System::PacketBufferHandle commandDatabuf;
    EXPECT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    BasicCommandPathRegistry<4> basicCommandPathRegistry;
    MockCommandResponder mockCommandResponder;
    MockGroupCommandResponder mockGroupCommandResponder(aGroupId.value_or(0), GetBobFabricIndex());
    CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry,
                                                             aGroupId.has_value() ? &mockGroupCommandResponder
                                                                                  : &mockCommandResponder };
    CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

    mockCommandHandlerDelegate.ResetCounter();
    mockCommandHandlerDelegate.mReportDeferralActive = aReportDeferralActive;
    Protocols::InteractionModel::Status status       = commandHandler.ProcessInvokeRequest(std::move(commandDatabuf), false);
    mockCommandHandlerDelegate.mReportDeferralActive = false;
    return status;
}

namespace {

uint64_t LastDelayReportMs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
}

// Enough requests that a jitter window of 2 ms or more all but certainly adds nonzero jitter to at least one of them, and that a
// wrongly applied window of 1000 ms all but certainly shows up in at least one of them.
constexpr int kReportDelayRequestCount = 20;

} // namespace

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_UnicastDefaults)
{
    using Protocols::InteractionModel::Status;

    // With neither field, a unicast request's delay is 0, which changes nothing when no deferral is active...
    EXPECT_EQ(ProcessCommandWithReportDelay({}, /* aReportDeferralActive = */ false), Status::Success);
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 0);

    // ...and ends one that is.
    EXPECT_EQ(ProcessCommandWithReportDelay({}, /* aReportDeferralActive = */ true), Status::Success);
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    EXPECT_EQ(LastDelayReportMs(), 0u);
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);

    InvokeRequestMessage::ReportDelay minOnly;
    minOnly.reportDelayMin = 20; // 800 ms
    for (int i = 0; i < kReportDelayRequestCount; ++i)
    {
        EXPECT_EQ(ProcessCommandWithReportDelay(minOnly, /* aReportDeferralActive = */ false), Status::Success);
        ASSERT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        // A missing ReportDelayJitterWindow adds no jitter to a unicast request.
        EXPECT_EQ(LastDelayReportMs(), 800u);
    }

    InvokeRequestMessage::ReportDelay jitterOnly;
    jitterOnly.reportDelayJitterWindow = 8; // 320 ms
    for (int i = 0; i < kReportDelayRequestCount; ++i)
    {
        // The deferral is active so that a random jitter of 0 is still passed on.
        EXPECT_EQ(ProcessCommandWithReportDelay(jitterOnly, /* aReportDeferralActive = */ true), Status::Success);
        ASSERT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        // A missing ReportDelayMin is 0 for a unicast request, and the jitter is less than its window.
        EXPECT_LT(LastDelayReportMs(), 320u);
    }
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_GroupcastDefaults)
{
    using Protocols::InteractionModel::Status;
    constexpr GroupId kTestGroupId            = 0x0101; // Group 1 in GroupTesting::InitData maps to endpoint 1
    constexpr uint64_t kDefaultMinMs          = CHIP_CONFIG_GROUPCAST_REPORT_DELAY_MIN_MS;
    constexpr uint64_t kDefaultJitterWindowMs = CHIP_CONFIG_GROUPCAST_REPORT_DELAY_JITTER_WINDOW_MS;
    constexpr uint64_t kMaxDefaultJitterMs    = kDefaultJitterWindowMs > 0 ? kDefaultJitterWindowMs - 1 : 0;

    uint64_t maxDelayMs = 0;
    for (int i = 0; i < kReportDelayRequestCount; ++i)
    {
        // The deferral is active so that a default delay of 0 is still passed on.
        EXPECT_EQ(ProcessCommandWithReportDelay({}, /* aReportDeferralActive = */ true, kTestGroupId), Status::Success);
        ASSERT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        // With neither field, a groupcast request gets the configured default delay and jitter.
        EXPECT_GE(LastDelayReportMs(), kDefaultMinMs);
        EXPECT_LE(LastDelayReportMs(), kDefaultMinMs + kMaxDefaultJitterMs);
        maxDelayMs = std::max(maxDelayMs, LastDelayReportMs());
    }
    ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
    EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    if constexpr (kDefaultJitterWindowMs >= 2)
    {
        // The default jitter really is added, rather than only being allowed for by the bounds above.
        EXPECT_GT(maxDelayMs, kDefaultMinMs);
    }

    InvokeRequestMessage::ReportDelay minOnly;
    minOnly.reportDelayMin = 13; // 520 ms
    maxDelayMs             = 0;
    for (int i = 0; i < kReportDelayRequestCount; ++i)
    {
        EXPECT_EQ(ProcessCommandWithReportDelay(minOnly, /* aReportDeferralActive = */ false, kTestGroupId), Status::Success);
        ASSERT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        // A missing ReportDelayJitterWindow takes the groupcast default.
        EXPECT_GE(LastDelayReportMs(), 520u);
        EXPECT_LE(LastDelayReportMs(), 520u + kMaxDefaultJitterMs);
        maxDelayMs = std::max(maxDelayMs, LastDelayReportMs());
    }
    if constexpr (kDefaultJitterWindowMs >= 2)
    {
        EXPECT_GT(maxDelayMs, 520u);
    }

    InvokeRequestMessage::ReportDelay noJitter;
    noJitter.reportDelayJitterWindow = 0;
    // The deferral is active so that a default minimum of 0 is still passed on.
    EXPECT_EQ(ProcessCommandWithReportDelay(noJitter, /* aReportDeferralActive = */ true, kTestGroupId), Status::Success);
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    // A missing ReportDelayMin takes the groupcast default, and an explicit window of 0 adds no jitter.
    EXPECT_EQ(LastDelayReportMs(), kDefaultMinMs);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_DeprecatedDelayReportData)
{
    using Protocols::InteractionModel::Status;
    constexpr GroupId kTestGroupId = 0x0101; // Group 1 in GroupTesting::InitData maps to endpoint 1

    EXPECT_EQ(ProcessCommandWithReportDelay({}, /* aReportDeferralActive = */ false, std::nullopt,
                                            InvokeRequestMessage::DelayReportData{ 700, 0 }),
              Status::Success);
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    // With neither ReportDelay field, the deprecated DelayReportData gives the delay, already in milliseconds.
    EXPECT_EQ(LastDelayReportMs(), 700u);

    for (int i = 0; i < kReportDelayRequestCount; ++i)
    {
        EXPECT_EQ(ProcessCommandWithReportDelay({}, /* aReportDeferralActive = */ false, kTestGroupId,
                                                InvokeRequestMessage::DelayReportData{ 500, 0 }),
                  Status::Success);
        ASSERT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        // DelayReportData's window of 0 replaces the groupcast default jitter.
        EXPECT_EQ(LastDelayReportMs(), 500u);
    }
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_ReportDelay_DelayReportDataPrecedence)
{
    using Protocols::InteractionModel::Status;

    InvokeRequestMessage::ReportDelay minOnly;
    minOnly.reportDelayMin = 20; // 800 ms
    for (int i = 0; i < kReportDelayRequestCount; ++i)
    {
        EXPECT_EQ(ProcessCommandWithReportDelay(minOnly, /* aReportDeferralActive = */ false, std::nullopt,
                                                InvokeRequestMessage::DelayReportData{ 100, 300 }),
                  Status::Success);
        ASSERT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        // With ReportDelayMin present, DelayReportData is ignored: the missing ReportDelayJitterWindow takes the unicast
        // default of 0, not DelayReportData's window.
        EXPECT_EQ(LastDelayReportMs(), 800u);
    }

    InvokeRequestMessage::ReportDelay noJitter;
    noJitter.reportDelayJitterWindow = 0;
    // The deferral is active so that a delay of 0 is still passed on.
    EXPECT_EQ(ProcessCommandWithReportDelay(noJitter, /* aReportDeferralActive = */ true, std::nullopt,
                                            InvokeRequestMessage::DelayReportData{ 700, 0 }),
              Status::Success);
    EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
    // With ReportDelayJitterWindow present, the missing ReportDelayMin takes the unicast default, not DelayReportData's 700.
    EXPECT_EQ(LastDelayReportMs(), 0u);
}

namespace {

class TestInteractionModelCommands : public InteractionModelCommands
{
public:
    TestInteractionModelCommands(CommandSender::Callback * callback) : InteractionModelCommands(callback) {}
    ~TestInteractionModelCommands() { Shutdown(); }

    void SetReportDelayMin(const Optional<uint16_t> & reportDelayMin) { mReportDelayMin = reportDelayMin; }
    void SetReportDelayJitterWindow(const Optional<uint16_t> & reportDelayJitterWindow)
    {
        mReportDelayJitterWindow = reportDelayJitterWindow;
    }
    void SetDelayReportMinMs(const Optional<uint16_t> & delayReportMinMs) { mDelayReportMinMs = delayReportMinMs; }
    void SetDelayReportJitterWindowMs(const Optional<uint16_t> & delayReportJitterWindowMs)
    {
        mDelayReportJitterWindowMs = delayReportJitterWindowMs;
    }

    Optional<uint16_t> GetReportDelayMin() const { return mReportDelayMin; }
    Optional<uint16_t> GetReportDelayJitterWindow() const { return mReportDelayJitterWindow; }
    Optional<uint16_t> GetDelayReportMinMs() const { return mDelayReportMinMs; }
    Optional<uint16_t> GetDelayReportJitterWindowMs() const { return mDelayReportJitterWindowMs; }

    using InteractionModelCommands::ResetOptions;
    using InteractionModelCommands::SendCommand;
    using InteractionModelCommands::SendGroupCommand;
    using InteractionModelCommands::Shutdown;
};

CHIP_ERROR ParseReportDelayFromMessage(const System::PacketBufferHandle & payload,
                                       InvokeRequestMessage::ReportDelay & outReportDelay)
{
    System::PacketBufferTLVReader reader;
    reader.Init(payload.Retain());
    InvokeRequestMessage::Parser invokeRequestMessageParser;
    ReturnErrorOnFailure(invokeRequestMessageParser.Init(reader));
    return invokeRequestMessageParser.GetReportDelay(outReportDelay);
}

CHIP_ERROR ParseDelayReportDataFromMessage(const System::PacketBufferHandle & payload,
                                           std::optional<InvokeRequestMessage::DelayReportData> & outDelayReportData)
{
    System::PacketBufferTLVReader reader;
    reader.Init(payload.Retain());
    InvokeRequestMessage::Parser invokeRequestMessageParser;
    ReturnErrorOnFailure(invokeRequestMessageParser.Init(reader));
    return invokeRequestMessageParser.GetDelayReportData(outDelayReportData);
}

} // namespace

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandSender_SendsReportDelayWithDelayReportData)
{
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);
    InvokeRequestMessage::ReportDelay reportDelay;
    reportDelay.reportDelayJitterWindow = 10;
    commandSender.SetReportDelay(reportDelay);
    commandSender.SetDelayReportData(InvokeRequestMessage::DelayReportData{ 200, 400 });

    CommandPathParams commandPath = MakeTestCommandPath(kTestCommandIdWithData);
    app::CommandSender::PrepareCommandParameters prepareCommandParams;
    prepareCommandParams.SetStartDataStruct(true);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.PrepareCommand(commandPath, prepareCommandParams));
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.GetCommandDataIBTLVWriter()->PutBoolean(chip::TLV::ContextTag(1), true));
    app::CommandSender::FinishCommandParameters finishCommandParams;
    finishCommandParams.SetEndDataStruct(true);
    EXPECT_EQ(CHIP_NO_ERROR, commandSender.FinishCommand(finishCommandParams));

    System::PacketBufferHandle commandDatabuf;
    // Sending both is discouraged, not forbidden, so CommandSender sends whatever it was given.
    ASSERT_EQ(commandSender.Finalize(commandDatabuf), CHIP_NO_ERROR);

    InvokeRequestMessage::ReportDelay sentReportDelay;
    EXPECT_EQ(ParseReportDelayFromMessage(commandDatabuf, sentReportDelay), CHIP_NO_ERROR);
    EXPECT_FALSE(sentReportDelay.reportDelayMin.has_value());
    ASSERT_TRUE(sentReportDelay.reportDelayJitterWindow.has_value());
    EXPECT_EQ(*sentReportDelay.reportDelayJitterWindow, 10u);
    std::optional<InvokeRequestMessage::DelayReportData> sentDelayReportData;
    EXPECT_EQ(ParseDelayReportDataFromMessage(commandDatabuf, sentDelayReportData), CHIP_NO_ERROR);
    ASSERT_TRUE(sentDelayReportData.has_value());
    EXPECT_EQ(sentDelayReportData->delayMinMs, 200u);
    EXPECT_EQ(sentDelayReportData->delayJitterWindowMs, 400u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestInteractionModelCommands_SendCommandWithoutSession)
{
    TestInteractionModelCommands commands(&mockCommandSenderDelegate);
    OperationalDeviceProxy device(&GetExchangeManager(), GetSessionBobToAlice());
    ExpireSessionBobToAlice();
    ASSERT_FALSE(device.GetSecureSession().HasValue());

    EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()),
              CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestInteractionModelCommands_SendCommand_ReportDelay)
{
    mockCommandSenderDelegate.ResetCounter();
    TestInteractionModelCommands commands(&mockCommandSenderDelegate);
    OperationalDeviceProxy device(&GetExchangeManager(), GetSessionBobToAlice());

    EXPECT_FALSE(commands.GetReportDelayMin().HasValue());
    EXPECT_FALSE(commands.GetReportDelayJitterWindow().HasValue());

    // 1. Neither report-delay-min nor report-delay-jitter-window set: neither field is sent.
    {
        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        EXPECT_FALSE(reportDelay.reportDelayMin.has_value());
        EXPECT_FALSE(reportDelay.reportDelayJitterWindow.has_value());
    }

    // 2. Only report-delay-min set: only ReportDelayMin is sent.
    {
        commands.SetReportDelayMin(MakeOptional<uint16_t>(static_cast<uint16_t>(25)));
        commands.SetReportDelayJitterWindow(NullOptional);

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        ASSERT_TRUE(reportDelay.reportDelayMin.has_value());
        EXPECT_EQ(*reportDelay.reportDelayMin, 25u);
        EXPECT_FALSE(reportDelay.reportDelayJitterWindow.has_value());
    }

    // 3. Only report-delay-jitter-window set: only ReportDelayJitterWindow is sent.
    {
        commands.SetReportDelayMin(NullOptional);
        commands.SetReportDelayJitterWindow(MakeOptional<uint16_t>(static_cast<uint16_t>(13)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        EXPECT_FALSE(reportDelay.reportDelayMin.has_value());
        ASSERT_TRUE(reportDelay.reportDelayJitterWindow.has_value());
        EXPECT_EQ(*reportDelay.reportDelayJitterWindow, 13u);
    }

    // 4. Both report-delay-min and report-delay-jitter-window set: both fields are sent and processed by CommandHandlerImpl.
    {
        commands.SetReportDelayMin(MakeOptional<uint16_t>(static_cast<uint16_t>(25)));
        commands.SetReportDelayJitterWindow(MakeOptional<uint16_t>(static_cast<uint16_t>(13)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        ASSERT_TRUE(reportDelay.reportDelayMin.has_value());
        EXPECT_EQ(*reportDelay.reportDelayMin, 25u);
        ASSERT_TRUE(reportDelay.reportDelayJitterWindow.has_value());
        EXPECT_EQ(*reportDelay.reportDelayJitterWindow, 13u);

        BasicCommandPathRegistry<4> basicCommandPathRegistry;
        MockCommandResponder mockCommandResponder;
        CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
        CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

        mockCommandHandlerDelegate.ResetCounter();
        Protocols::InteractionModel::Status status =
            commandHandler.ProcessInvokeRequest(messageLog.MessagePayload(0).Retain(), false);
        EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
        EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        uint64_t delayMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
        EXPECT_GE(delayMs, 1000u);
        EXPECT_LT(delayMs, 1520u);
        ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
        EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    }

    // 5. ResetOptions() clears both report delay options so subsequent commands send neither field.
    {
        commands.ResetOptions();
        EXPECT_FALSE(commands.GetReportDelayMin().HasValue());
        EXPECT_FALSE(commands.GetReportDelayJitterWindow().HasValue());

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        EXPECT_FALSE(reportDelay.reportDelayMin.has_value());
        EXPECT_FALSE(reportDelay.reportDelayJitterWindow.has_value());
    }
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestInteractionModelCommands_SendCommand_DelayReportData)
{
    mockCommandSenderDelegate.ResetCounter();
    TestInteractionModelCommands commands(&mockCommandSenderDelegate);
    OperationalDeviceProxy device(&GetExchangeManager(), GetSessionBobToAlice());

    EXPECT_FALSE(commands.GetDelayReportMinMs().HasValue());
    EXPECT_FALSE(commands.GetDelayReportJitterWindowMs().HasValue());

    // 1. Neither delay-report-min-ms nor delay-report-jitter-ms set: DelayReportData is omitted.
    {
        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        EXPECT_FALSE(delayReportData.has_value());
    }

    // 2. Only delay-report-min-ms set: delayJitterWindowMs defaults to 0.
    {
        commands.SetDelayReportMinMs(MakeOptional<uint16_t>(static_cast<uint16_t>(1000)));
        commands.SetDelayReportJitterWindowMs(NullOptional);

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        ASSERT_TRUE(delayReportData.has_value());
        EXPECT_EQ(delayReportData->delayMinMs, 1000u);
        EXPECT_EQ(delayReportData->delayJitterWindowMs, 0u);
    }

    // 3. Only delay-report-jitter-ms set: delayMinMs defaults to 0.
    {
        commands.SetDelayReportMinMs(NullOptional);
        commands.SetDelayReportJitterWindowMs(MakeOptional<uint16_t>(static_cast<uint16_t>(500)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        ASSERT_TRUE(delayReportData.has_value());
        EXPECT_EQ(delayReportData->delayMinMs, 0u);
        EXPECT_EQ(delayReportData->delayJitterWindowMs, 500u);
    }

    // 4. Both delay-report-min-ms and delay-report-jitter-ms set: both fields are encoded and processed by CommandHandlerImpl.
    {
        commands.SetDelayReportMinMs(MakeOptional<uint16_t>(static_cast<uint16_t>(1000)));
        commands.SetDelayReportJitterWindowMs(MakeOptional<uint16_t>(static_cast<uint16_t>(500)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        ASSERT_TRUE(delayReportData.has_value());
        EXPECT_EQ(delayReportData->delayMinMs, 1000u);
        EXPECT_EQ(delayReportData->delayJitterWindowMs, 500u);

        BasicCommandPathRegistry<4> basicCommandPathRegistry;
        MockCommandResponder mockCommandResponder;
        CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockCommandResponder };
        CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

        mockCommandHandlerDelegate.ResetCounter();
        Protocols::InteractionModel::Status status =
            commandHandler.ProcessInvokeRequest(messageLog.MessagePayload(0).Retain(), false);
        EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
        EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        uint64_t delayMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
        EXPECT_GE(delayMs, 1000u);
        EXPECT_LT(delayMs, 1500u);
        ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
        EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    }

    // 5. ResetOptions() clears both delay report options so subsequent commands omit DelayReportData.
    {
        commands.ResetOptions();
        EXPECT_FALSE(commands.GetDelayReportMinMs().HasValue());
        EXPECT_FALSE(commands.GetDelayReportJitterWindowMs().HasValue());

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendCommand(&device, kTestEndpointId, kTestClusterId, kTestCommandIdWithData, Fields()), CHIP_NO_ERROR);
        DrainAndServiceIO();
        commands.Shutdown();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        EXPECT_FALSE(delayReportData.has_value());
    }
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestInteractionModelCommands_SendGroupCommand_ReportDelay)
{
    mockCommandSenderDelegate.ResetCounter();
    TestInteractionModelCommands commands(&mockCommandSenderDelegate);
    constexpr GroupId kTestGroupId = 0x0101;
    GetSecureSessionManager().FabricRemoved(GetBobFabricIndex());

    // 1. Neither report-delay-min nor report-delay-jitter-window set: neither field is sent.
    {
        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        EXPECT_FALSE(reportDelay.reportDelayMin.has_value());
        EXPECT_FALSE(reportDelay.reportDelayJitterWindow.has_value());
    }

    // 2. Only report-delay-min set: only ReportDelayMin is sent.
    {
        commands.SetReportDelayMin(MakeOptional<uint16_t>(static_cast<uint16_t>(30)));
        commands.SetReportDelayJitterWindow(NullOptional);

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        ASSERT_TRUE(reportDelay.reportDelayMin.has_value());
        EXPECT_EQ(*reportDelay.reportDelayMin, 30u);
        EXPECT_FALSE(reportDelay.reportDelayJitterWindow.has_value());
    }

    // 3. Only report-delay-jitter-window set: only ReportDelayJitterWindow is sent.
    {
        commands.SetReportDelayMin(NullOptional);
        commands.SetReportDelayJitterWindow(MakeOptional<uint16_t>(static_cast<uint16_t>(10)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        EXPECT_FALSE(reportDelay.reportDelayMin.has_value());
        ASSERT_TRUE(reportDelay.reportDelayJitterWindow.has_value());
        EXPECT_EQ(*reportDelay.reportDelayJitterWindow, 10u);
    }

    // 4. Both report-delay-min and report-delay-jitter-window set: both fields are sent and processed by CommandHandlerImpl.
    {
        commands.SetReportDelayMin(MakeOptional<uint16_t>(static_cast<uint16_t>(30)));
        commands.SetReportDelayJitterWindow(MakeOptional<uint16_t>(static_cast<uint16_t>(10)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        ASSERT_TRUE(reportDelay.reportDelayMin.has_value());
        EXPECT_EQ(*reportDelay.reportDelayMin, 30u);
        ASSERT_TRUE(reportDelay.reportDelayJitterWindow.has_value());
        EXPECT_EQ(*reportDelay.reportDelayJitterWindow, 10u);

        BasicCommandPathRegistry<4> basicCommandPathRegistry;
        MockGroupCommandResponder mockGroupCommandResponder(kTestGroupId, GetBobFabricIndex());
        CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockGroupCommandResponder };
        CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

        mockCommandHandlerDelegate.ResetCounter();
        Protocols::InteractionModel::Status status =
            commandHandler.ProcessInvokeRequest(messageLog.MessagePayload(0).Retain(), false);
        EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
        EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        uint64_t delayMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
        EXPECT_GE(delayMs, 1200u);
        EXPECT_LT(delayMs, 1600u);
        ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
        EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    }

    // 5. ResetOptions() clears both report delay options so subsequent group commands send neither field.
    {
        commands.ResetOptions();
        EXPECT_FALSE(commands.GetReportDelayMin().HasValue());
        EXPECT_FALSE(commands.GetReportDelayJitterWindow().HasValue());

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        InvokeRequestMessage::ReportDelay reportDelay;
        EXPECT_EQ(ParseReportDelayFromMessage(messageLog.MessagePayload(0), reportDelay), CHIP_NO_ERROR);
        EXPECT_FALSE(reportDelay.reportDelayMin.has_value());
        EXPECT_FALSE(reportDelay.reportDelayJitterWindow.has_value());
    }
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestInteractionModelCommands_SendGroupCommand_DelayReportData)
{
    mockCommandSenderDelegate.ResetCounter();
    TestInteractionModelCommands commands(&mockCommandSenderDelegate);
    constexpr GroupId kTestGroupId = 0x0101;
    GetSecureSessionManager().FabricRemoved(GetBobFabricIndex());

    // 1. Neither delay-report-min-ms nor delay-report-jitter-ms set: DelayReportData is omitted.
    {
        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        EXPECT_FALSE(delayReportData.has_value());
    }

    // 2. Only delay-report-min-ms set: delayJitterWindowMs defaults to 0.
    {
        commands.SetDelayReportMinMs(MakeOptional<uint16_t>(static_cast<uint16_t>(1200)));
        commands.SetDelayReportJitterWindowMs(NullOptional);

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        ASSERT_TRUE(delayReportData.has_value());
        EXPECT_EQ(delayReportData->delayMinMs, 1200u);
        EXPECT_EQ(delayReportData->delayJitterWindowMs, 0u);
    }

    // 3. Only delay-report-jitter-ms set: delayMinMs defaults to 0.
    {
        commands.SetDelayReportMinMs(NullOptional);
        commands.SetDelayReportJitterWindowMs(MakeOptional<uint16_t>(static_cast<uint16_t>(400)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        ASSERT_TRUE(delayReportData.has_value());
        EXPECT_EQ(delayReportData->delayMinMs, 0u);
        EXPECT_EQ(delayReportData->delayJitterWindowMs, 400u);
    }

    // 4. Both delay-report-min-ms and delay-report-jitter-ms set: both fields are encoded and processed by CommandHandlerImpl.
    {
        commands.SetDelayReportMinMs(MakeOptional<uint16_t>(static_cast<uint16_t>(1200)));
        commands.SetDelayReportJitterWindowMs(MakeOptional<uint16_t>(static_cast<uint16_t>(400)));

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        ASSERT_TRUE(delayReportData.has_value());
        EXPECT_EQ(delayReportData->delayMinMs, 1200u);
        EXPECT_EQ(delayReportData->delayJitterWindowMs, 400u);

        BasicCommandPathRegistry<4> basicCommandPathRegistry;
        MockGroupCommandResponder mockGroupCommandResponder(kTestGroupId, GetBobFabricIndex());
        CommandHandlerImpl::TestOnlyOverrides testOnlyOverrides{ &basicCommandPathRegistry, &mockGroupCommandResponder };
        CommandHandlerImpl commandHandler(testOnlyOverrides, &mockCommandHandlerDelegate);

        mockCommandHandlerDelegate.ResetCounter();
        Protocols::InteractionModel::Status status =
            commandHandler.ProcessInvokeRequest(messageLog.MessagePayload(0).Retain(), false);
        EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
        EXPECT_EQ(mockCommandHandlerDelegate.onDelayReportCalledTimes, 1);
        uint64_t delayMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(mockCommandHandlerDelegate.mLastDelayReport).count());
        EXPECT_GE(delayMs, 1200u);
        EXPECT_LT(delayMs, 1600u);
        ASSERT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints.size(), 1u);
        EXPECT_EQ(mockCommandHandlerDelegate.mLastTargetedEndpoints[0], kTestEndpointId);
    }

    // 5. ResetOptions() clears both delay report options so subsequent group commands omit DelayReportData.
    {
        commands.ResetOptions();
        EXPECT_FALSE(commands.GetDelayReportMinMs().HasValue());
        EXPECT_FALSE(commands.GetDelayReportJitterWindowMs().HasValue());

        chip::Testing::MessageCapturer messageLog(*this);
        messageLog.mCaptureStandaloneAcks = false;

        EXPECT_EQ(commands.SendGroupCommand(kTestGroupId, GetBobFabricIndex(), kTestClusterId, kTestCommandIdWithData, Fields()),
                  CHIP_NO_ERROR);
        DrainAndServiceIO();

        ASSERT_GE(messageLog.MessageCount(), 1u);
        ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::InvokeCommandRequest));

        std::optional<InvokeRequestMessage::DelayReportData> delayReportData;
        EXPECT_EQ(ParseDelayReportDataFromMessage(messageLog.MessagePayload(0), delayReportData), CHIP_NO_ERROR);
        EXPECT_FALSE(delayReportData.has_value());
    }
}

TEST(TestEncodableResponsePayloadAdapter, EncodeToBothWriters)
{
    struct TestData
    {
        uint32_t value = 42;
    } data;

    auto encodeFn = [](const void * aData, app::DataModel::FabricAwareTLVWriter & aWriter, TLV::Tag aTag) -> CHIP_ERROR {
        const auto * testData = static_cast<const TestData *>(aData);
        return app::DataModel::Encode(aWriter, aTag, testData->value);
    };

    app::CommandHandler::EncodableResponsePayload payload{ &data, encodeFn };
    app::CommandHandler::EncodableResponsePayload::Adapter adapter(payload);

    uint8_t buffer[64];

    // 1. Test encoding via FabricAwareTLVWriter
    {
        TLV::TLVWriter writer;
        writer.Init(buffer);
        app::DataModel::FabricAwareTLVWriter fabricWriter(writer, 1);
        EXPECT_EQ(adapter.EncodeTo(fabricWriter, TLV::AnonymousTag()), CHIP_NO_ERROR);
    }

    // 2. Test encoding via standard TLVWriter (unsupported overload returning CHIP_ERROR_INCORRECT_STATE)
    {
        TLV::TLVWriter writer;
        writer.Init(buffer);
        EXPECT_EQ(adapter.EncodeTo(writer, TLV::AnonymousTag()), CHIP_ERROR_INCORRECT_STATE);
    }
}

namespace {
// Responder whose response buffer is capped at a fixed size, as when the session peer advertises a small
// maximum message size. The size includes the MIC reserve (kMaxTagLen).
class SizedCommandResponder : public MockCommandResponder
{
public:
    explicit SizedCommandResponder(size_t aMaxBufferSize) : mMaxBufferSize(aMaxBufferSize) {}
    size_t GetCommandResponseMaxBufferSize() override { return mMaxBufferSize; }

private:
    size_t mMaxBufferSize;
};

// Application message lengths to test: 0 (no room at all) up to past the point where two responses fit.
constexpr size_t kLargestTestedAppMessageLen = 96;

// Large enough for every response these tests produce.
constexpr size_t kDefaultAppMessageLen = kMaxSecureSduLengthBytes;

// Returns the number of InvokeResponseIB entries across every chunk in aChunks.
size_t CountInvokeResponses(System::PacketBufferHandle && aChunks)
{
    size_t count = 0;
    while (!aChunks.IsNull())
    {
        System::PacketBufferTLVReader reader;
        reader.Init(aChunks.PopHead());
        InvokeResponseMessage::Parser message;
        InvokeResponseIBs::Parser responses;
        TLV::TLVReader responsesReader;
        EXPECT_SUCCESS(message.Init(reader));
        EXPECT_SUCCESS(message.GetInvokeResponses(&responses));
        responses.GetReader(&responsesReader);
        CHIP_ERROR err;
        while ((err = responsesReader.Next()) == CHIP_NO_ERROR)
        {
            count++;
        }
        EXPECT_EQ(err, CHIP_END_OF_TLV);
    }
    return count;
}

void ExpectAddedOrOutOfSpace(CHIP_ERROR err)
{
    EXPECT_TRUE(err == CHIP_NO_ERROR || err == CHIP_ERROR_NO_MEMORY);
}

} // namespace

size_t TestCommandInteraction::AddTwoResponsesAndCount(size_t aAppMessageLen, FirstResponse aFirst)
{
    const ConcreteCommandPath path1 = { kTestEndpointId, kTestClusterId, kTestCommandIdWithData };
    const ConcreteCommandPath path2 = { kTestEndpointId2, kTestClusterId, kTestCommandIdWithData };

    BasicCommandPathRegistry<4> registry;
    SizedCommandResponder responder(aAppMessageLen + kMaxTagLen);
    CommandHandlerImpl::TestOnlyOverrides overrides{ &registry, &responder };
    CommandHandlerImpl handler(overrides, &mockCommandHandlerDelegate);
    // Two responses only happen in an invoke with more than one command, and such an invoke reserves room
    // in each message for the MoreChunkedMessages flag.
    handler.mReserveSpaceForMoreChunkMessages = true;
    EXPECT_SUCCESS(registry.Add(path1, std::make_optional<uint16_t>(1)));
    EXPECT_SUCCESS(registry.Add(path2, std::make_optional<uint16_t>(2)));

    CHIP_ERROR firstErr = CHIP_NO_ERROR;
    if (aFirst == FirstResponse::kData)
    {
        SimpleTLVPayload payload;
        firstErr = handler.AddResponseData(path1, kTestCommandIdCommandSpecificResponse, payload);
    }
    else
    {
        firstErr = handler.FallibleAddStatus(path1, Protocols::InteractionModel::Status::Success);
    }
    CHIP_ERROR secondErr = handler.FallibleAddStatus(path2, Protocols::InteractionModel::Status::Success);
    ExpectAddedOrOutOfSpace(firstErr);
    ExpectAddedOrOutOfSpace(secondErr);

    const size_t added = (firstErr == CHIP_NO_ERROR ? 1u : 0u) + (secondErr == CHIP_NO_ERROR ? 1u : 0u);
    // Finalizing fails when the last message holds no response, e.g. after a retry in a new message did not fit.
    CHIP_ERROR finalizeErr = handler.FinalizeLastInvokeResponseMessage();
    if (finalizeErr != CHIP_NO_ERROR)
    {
        EXPECT_EQ(finalizeErr, CHIP_ERROR_INCORRECT_STATE);
    }
    EXPECT_EQ(CountInvokeResponses(std::move(responder.mChunks)), added);
    return added;
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_SmallResponseBufferKeepsHandlerUsable)
{
    for (FirstResponse first : { FirstResponse::kStatus, FirstResponse::kData })
    {
        size_t previous = 0;
        for (size_t appMessageLen = 0; appMessageLen <= kLargestTestedAppMessageLen; appMessageLen++)
        {
            size_t added = AddTwoResponsesAndCount(appMessageLen, first);
            // A larger buffer never fits fewer responses.
            EXPECT_GE(added, previous);
            previous = added;
        }
        EXPECT_EQ(previous, 2u);
        EXPECT_EQ(AddTwoResponsesAndCount(kDefaultAppMessageLen, first), 2u);
    }
}

size_t TestCommandInteraction::InvokeTwoCommandsAndCountResponses(size_t aAppMessageLen)
{
    const EndpointId endpoints[] = { kTestEndpointId, kTestEndpointId2 };

    mockCommandSenderExtendedDelegate.ResetCounter();
    PendingResponseTrackerImpl pendingResponseTracker;
    app::CommandSender commandSender(kCommandSenderTestOnlyMarker, &mockCommandSenderExtendedDelegate, &GetExchangeManager(),
                                     std::nullopt, &pendingResponseTracker);
    app::CommandSender::ConfigParameters configParameters;
    configParameters.SetRemoteMaxPathsPerInvoke(2);
    EXPECT_SUCCESS(commandSender.SetCommandSenderConfig(configParameters));

    for (uint16_t i = 0; i < 2; i++)
    {
        CommandPathParams commandPath = MakeTestCommandPath(endpoints[i], kTestClusterId, kTestCommandIdWithData);
        app::CommandSender::PrepareCommandParameters prepareCommandParams;
        prepareCommandParams.SetStartDataStruct(true).SetCommandRef(i);
        if (commandSender.PrepareCommand(commandPath, prepareCommandParams) != CHIP_NO_ERROR)
        {
            ADD_FAILURE();
            return 0;
        }
        TLV::TLVWriter * writer = commandSender.GetCommandDataIBTLVWriter();
        if (writer == nullptr)
        {
            ADD_FAILURE();
            return 0;
        }
        EXPECT_SUCCESS(writer->PutBoolean(chip::TLV::ContextTag(1), true));
        app::CommandSender::FinishCommandParameters finishCommandParams;
        finishCommandParams.SetEndDataStruct(true).SetCommandRef(i);
        EXPECT_SUCCESS(commandSender.FinishCommand(finishCommandParams));
    }

    System::PacketBufferHandle commandDatabuf;
    EXPECT_SUCCESS(commandSender.Finalize(commandDatabuf));

    BasicCommandPathRegistry<4> registry;
    SizedCommandResponder responder(aAppMessageLen + kMaxTagLen);
    CommandHandlerImpl::TestOnlyOverrides overrides{ &registry, &responder };
    CommandHandlerImpl commandHandler(overrides, &mockCommandHandlerDelegate);
    // Allow two paths per invoke, as a build with CHIP_CONFIG_MAX_PATHS_PER_INVOKE > 1 does.
    commandHandler.mMaxPathsPerInvoke = 2;

    sendResponse           = true;
    commandDispatchedCount = 0;
    Protocols::InteractionModel::Status status =
        commandHandler.OnInvokeCommandRequest(responder, std::move(commandDatabuf), /* isTimedInvoke = */ false);
    EXPECT_EQ(status, Protocols::InteractionModel::Status::Success);
    EXPECT_EQ(commandDispatchedCount, 2u);
    // Dropped responses are not reported yet, see TODO(#30453) in AddStatus.
    EXPECT_FALSE(responder.mResponseDropped);
    return CountInvokeResponses(std::move(responder.mChunks));
}

TEST_F_FROM_FIXTURE(TestCommandInteraction, TestCommandHandler_SmallResponseBufferTwoCommandInvoke)
{
    size_t previous = 0;
    for (size_t appMessageLen = 0; appMessageLen <= kLargestTestedAppMessageLen; appMessageLen++)
    {
        size_t received = InvokeTwoCommandsAndCountResponses(appMessageLen);
        EXPECT_LE(received, 2u);
        EXPECT_GE(received, previous);
        previous = received;
    }
    EXPECT_EQ(previous, 2u);
    EXPECT_EQ(InvokeTwoCommandsAndCountResponses(kDefaultAppMessageLen), 2u);
}

} // namespace app
} // namespace chip
