/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <device/types/door-lock-controller/DoorLockController.h>
#include <device/types/door-lock-controller/OOBAccessors.h>
#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/MessageDef/InvokeRequestMessage.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/StatusResponse.h>
#include <app/data-model/Decode.h>
#include <app/data-model/Encode.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <binding-handler/BindingHandler.h>
#include <binding-handler/SimpleBindingCommand.h>
#include <clusters/Binding/Ids.h>
#include <clusters/Descriptor/Ids.h>
#include <clusters/DoorLock/Commands.h>
#include <clusters/DoorLock/Ids.h>
#include <clusters/Groups/Commands.h>
#include <clusters/Groups/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/ScenesManagement/Commands.h>
#include <clusters/ScenesManagement/Ids.h>
#include <credentials/GroupDataProviderImpl.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/core/TLV.h>
#include <lib/support/Defer.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <oob-accessors/InMemoryOOBAccessorRegistry.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/TLVPacketBufferBackingStore.h>

#include <algorithm>
#include <optional>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kControllerEndpoint = 1;
constexpr EndpointId kOtherEndpoint      = 2;
constexpr EndpointId kPeerEndpoint       = 42;

/// Action TLV described in OOBAccessors.h. Tag 1 is omitted when `endpointId` is empty, and tag 2 when
/// no `fields` are given.
class ActionPayload
{
public:
    explicit ActionPayload(std::optional<EndpointId> endpointId = kControllerEndpoint)
    {
        Build(endpointId, [](TLV::TLVWriter &) {});
    }

    template <typename FieldsType>
    ActionPayload(std::optional<EndpointId> endpointId, const FieldsType & fields)
    {
        Build(endpointId,
              [&fields](TLV::TLVWriter & writer) { EXPECT_SUCCESS(DataModel::Encode(writer, TLV::ContextTag(2), fields)); });
    }

    ByteSpan Span() const { return ByteSpan(mBuffer, mLength); }

private:
    template <typename WriteFields>
    void Build(std::optional<EndpointId> endpointId, WriteFields writeFields)
    {
        TLV::TLVWriter writer;
        writer.Init(mBuffer);
        TLV::TLVType outerType;
        EXPECT_SUCCESS(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType));
        if (endpointId.has_value())
        {
            EXPECT_SUCCESS(writer.Put(TLV::ContextTag(1), *endpointId));
        }
        writeFields(writer);
        EXPECT_SUCCESS(writer.EndContainer(outerType));
        EXPECT_SUCCESS(writer.Finalize());
        mLength = writer.GetLengthWritten();
    }

    uint8_t mBuffer[32];
    size_t mLength = 0;
};

template <typename CommandType>
Platform::UniquePtr<BindingCommand> MakeCommand(CommandType command = {})
{
    return Platform::UniquePtr<BindingCommand>(Platform::New<SimpleBindingCommand<CommandType>>(std::move(command)));
}

/// Receives the commands sent to the bound peer and records the path and fields of the last one. Answers
/// a TimedRequest with Success so that timed commands go on to send their InvokeRequest.
class InvokeRecorder : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & header, ExchangeDelegate *& delegate) override
    {
        delegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * exchange, const PayloadHeader & header,
                                 System::PacketBufferHandle && payload) override
    {
        if (header.HasMessageType(Protocols::InteractionModel::MsgType::TimedRequest))
        {
            return StatusResponse::Send(Protocols::InteractionModel::Status::Success, exchange, true /* expectResponse */);
        }
        VerifyOrReturnError(header.HasMessageType(Protocols::InteractionModel::MsgType::InvokeCommandRequest),
                            CHIP_ERROR_INVALID_MESSAGE_TYPE);
        System::PacketBufferTLVReader reader;
        reader.Init(std::move(payload));
        InvokeRequestMessage::Parser request;
        ReturnErrorOnFailure(request.Init(reader));
        InvokeRequests::Parser commands;
        ReturnErrorOnFailure(request.GetInvokeRequests(&commands));
        ReturnErrorOnFailure(commands.Next());
        commands.GetReader(&reader);
        CommandDataIB::Parser command;
        ReturnErrorOnFailure(command.Init(reader));
        CommandPathIB::Parser path;
        ReturnErrorOnFailure(command.GetPath(&path));
        EndpointId endpoint;
        ClusterId cluster;
        CommandId commandId;
        ReturnErrorOnFailure(path.GetEndpointId(&endpoint));
        ReturnErrorOnFailure(path.GetClusterId(&cluster));
        ReturnErrorOnFailure(path.GetCommandId(&commandId));
        lastPath.emplace(endpoint, cluster, commandId);

        TLV::TLVReader fieldsReader;
        ReturnErrorOnFailure(command.GetFields(&fieldsReader));
        TLV::TLVWriter writer;
        writer.Init(lastFields);
        ReturnErrorOnFailure(writer.CopyElement(TLV::AnonymousTag(), fieldsReader));
        ReturnErrorOnFailure(writer.Finalize());
        lastFieldsLength = writer.GetLengthWritten();
        ++count;
        // A failure response completes the exchange without requiring a peer cluster implementation.
        return StatusResponse::Send(Protocols::InteractionModel::Status::Failure, exchange, false /* expectResponse */);
    }

    void OnResponseTimeout(Messaging::ExchangeContext * exchange) override {}

    size_t count = 0;
    std::optional<ConcreteCommandPath> lastPath;
    uint8_t lastFields[64];
    size_t lastFieldsLength = 0;
};

/**
 * DoorLockController fixture with a BindingHandler initialized on a real Binding::Manager, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestDoorLockController : public chip::Testing::LoopbackMessagingContext
{
public:
    void SetUp() override
    {
        LoopbackMessagingContext::SetUp();
        VerifyOrReturn(!HasFailure());
        ExpireSessionBobToAlice();
        ExpireSessionAliceToBob();
        ASSERT_SUCCESS(CreateCASESessionBobToAlice());
        ASSERT_SUCCESS(CreateCASESessionAliceToBob());

        CASESessionManagerConfig config;
        config.sessionInitParams.sessionManager    = &GetSecureSessionManager();
        config.sessionInitParams.exchangeMgr       = &GetExchangeManager();
        config.sessionInitParams.fabricTable       = &GetFabricTable();
        config.sessionInitParams.groupDataProvider = &mGroupDataProvider;
        config.clientPool                          = &mCASEClientPool;
        config.sessionSetupPool                    = &mSessionSetupPool;
        ASSERT_SUCCESS(mCASESessionManager.Init(&GetSystemLayer(), config));

        ASSERT_SUCCESS(
            mBindingHandler.Init(mBindingManager, { &GetFabricTable(), &mCASESessionManager, &mStorage }, GetExchangeManager()));
        ASSERT_SUCCESS(
            GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &mRecorder));
    }

    void TearDown() override
    {
        DrainAndServiceIO();
        mRegistry.Clear();
        EXPECT_SUCCESS(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id));
        mBindingHandler.Shutdown();
        mBindingManager.Shutdown();
        mCASESessionManager.Shutdown();
        LoopbackMessagingContext::TearDown();
    }

protected:
    DoorLockController::Config MakeConfig(bool withOptionalClients = true)
    {
        return DoorLockController::Config{
            .bindingTable               = mBindingManager.GetBindingTable(),
            .bindingManager             = mBindingManager,
            .platformManager            = DeviceLayer::PlatformMgr(),
            .bindingHandler             = mBindingHandler,
            .withGroupsClient           = withOptionalClients,
            .withScenesManagementClient = withOptionalClients,
        };
    }

    std::vector<ClusterId> ServerClusterIds(EndpointId endpoint)
    {
        ReadOnlyBufferBuilder<DataModel::ServerClusterEntry> builder;
        EXPECT_SUCCESS(mProvider.ServerClusters(endpoint, builder));
        std::vector<ClusterId> ids;
        for (const auto & entry : builder.TakeBuffer())
        {
            ids.push_back(entry.clusterId);
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    std::vector<ClusterId> ClientClusterIds(const DoorLockController & controller)
    {
        ReadOnlyBufferBuilder<ClusterId> builder;
        EXPECT_SUCCESS(controller.ClientClusters(builder));
        auto clusters = builder.TakeBuffer();
        return std::vector<ClusterId>(clusters.begin(), clusters.end());
    }

    void AddPeerBinding(ClusterId clusterId)
    {
        ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(Binding::TableEntry::ForNode(
            GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kControllerEndpoint, kPeerEndpoint, clusterId)));
    }

    void ExpectCommand(ClusterId cluster, CommandId command, size_t count)
    {
        DrainAndServiceIO();
        ASSERT_EQ(mRecorder.count, count);
        ASSERT_TRUE(mRecorder.lastPath.has_value());
        EXPECT_EQ(mRecorder.lastPath->mEndpointId, kPeerEndpoint);
        EXPECT_EQ(mRecorder.lastPath->mClusterId, cluster);
        EXPECT_EQ(mRecorder.lastPath->mCommandId, command);
    }

    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    InMemoryOOBAccessorRegistry mRegistry;

    TestPersistentStorageDelegate mStorage;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<2> mCASEClientPool;
    OperationalSessionSetupPool<2> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
    Binding::Manager mBindingManager;
    BindingHandler mBindingHandler;
    InvokeRecorder mRecorder;
};

TEST_F(TestDoorLockController, RegisterAndUnregister)
{
    DoorLockController controller(MakeConfig());

    EXPECT_EQ(controller.Dispatch(MakeCommand<DoorLock::Commands::LockDoor::Type>()), CHIP_ERROR_INCORRECT_STATE);

    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    EXPECT_EQ(controller.GetEndpointId(), kControllerEndpoint);
    EXPECT_EQ(ServerClusterIds(kControllerEndpoint), (std::vector<ClusterId>{ Descriptor::Id, Binding::Id }));
    EXPECT_EQ(controller.Register(kOtherEndpoint, mProvider), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<DoorLock::Commands::LockDoor::Type>()));

    controller.Unregister(mProvider);
    EXPECT_EQ(controller.GetEndpointId(), kInvalidEndpointId);
    EXPECT_EQ(controller.Dispatch(MakeCommand<DoorLock::Commands::LockDoor::Type>()), CHIP_ERROR_INCORRECT_STATE);

    ASSERT_SUCCESS(controller.Register(kOtherEndpoint, mProvider));
    EXPECT_EQ(controller.GetEndpointId(), kOtherEndpoint);
    controller.Unregister(mProvider);
}

TEST_F(TestDoorLockController, ClientClustersFollowConfig)
{
    DoorLockController minimal(MakeConfig(false /* withOptionalClients */));
    EXPECT_EQ(ClientClusterIds(minimal), (std::vector<ClusterId>{ DoorLock::Id }));

    DoorLockController full(MakeConfig());
    EXPECT_EQ(ClientClusterIds(full), (std::vector<ClusterId>{ DoorLock::Id, Groups::Id, ScenesManagement::Id }));
}

TEST_F(TestDoorLockController, DispatchRejectsNullAndDisabledClusters)
{
    DoorLockController controller(MakeConfig(false /* withOptionalClients */));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));

    EXPECT_EQ(controller.Dispatch(nullptr), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<OnOff::Commands::Toggle::Type>()), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<Groups::Commands::RemoveAllGroups::Type>()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

TEST_F(TestDoorLockController, OOBAccessorSendsCommands)
{
    struct ExpectedCommand
    {
        CharSpan action;
        ClusterId cluster;
        CommandId command;
    };
    namespace DL                              = DoorLock::Commands;
    namespace G                               = Groups::Commands;
    namespace SM                              = ScenesManagement::Commands;
    const ExpectedCommand kExpectedCommands[] = {
        { "DoorLockLockDoor"_span, DoorLock::Id, DL::LockDoor::Id },
        { "DoorLockUnlockDoor"_span, DoorLock::Id, DL::UnlockDoor::Id },
        { "DoorLockUnlockWithTimeout"_span, DoorLock::Id, DL::UnlockWithTimeout::Id },
        { "DoorLockUnboltDoor"_span, DoorLock::Id, DL::UnboltDoor::Id },
        { "DoorLockSetWeekDaySchedule"_span, DoorLock::Id, DL::SetWeekDaySchedule::Id },
        { "DoorLockGetWeekDaySchedule"_span, DoorLock::Id, DL::GetWeekDaySchedule::Id },
        { "DoorLockClearWeekDaySchedule"_span, DoorLock::Id, DL::ClearWeekDaySchedule::Id },
        { "DoorLockSetYearDaySchedule"_span, DoorLock::Id, DL::SetYearDaySchedule::Id },
        { "DoorLockGetYearDaySchedule"_span, DoorLock::Id, DL::GetYearDaySchedule::Id },
        { "DoorLockClearYearDaySchedule"_span, DoorLock::Id, DL::ClearYearDaySchedule::Id },
        { "DoorLockSetHolidaySchedule"_span, DoorLock::Id, DL::SetHolidaySchedule::Id },
        { "DoorLockGetHolidaySchedule"_span, DoorLock::Id, DL::GetHolidaySchedule::Id },
        { "DoorLockClearHolidaySchedule"_span, DoorLock::Id, DL::ClearHolidaySchedule::Id },
        { "DoorLockSetUser"_span, DoorLock::Id, DL::SetUser::Id },
        { "DoorLockGetUser"_span, DoorLock::Id, DL::GetUser::Id },
        { "DoorLockClearUser"_span, DoorLock::Id, DL::ClearUser::Id },
        { "DoorLockSetCredential"_span, DoorLock::Id, DL::SetCredential::Id },
        { "DoorLockGetCredentialStatus"_span, DoorLock::Id, DL::GetCredentialStatus::Id },
        { "DoorLockClearCredential"_span, DoorLock::Id, DL::ClearCredential::Id },
        { "DoorLockSetAliroReaderConfig"_span, DoorLock::Id, DL::SetAliroReaderConfig::Id },
        { "DoorLockClearAliroReaderConfig"_span, DoorLock::Id, DL::ClearAliroReaderConfig::Id },
        { "DoorLockAddGroup"_span, Groups::Id, G::AddGroup::Id },
        { "DoorLockViewGroup"_span, Groups::Id, G::ViewGroup::Id },
        { "DoorLockGetGroupMembership"_span, Groups::Id, G::GetGroupMembership::Id },
        { "DoorLockRemoveGroup"_span, Groups::Id, G::RemoveGroup::Id },
        { "DoorLockRemoveAllGroups"_span, Groups::Id, G::RemoveAllGroups::Id },
        { "DoorLockAddGroupIfIdentifying"_span, Groups::Id, G::AddGroupIfIdentifying::Id },
        { "DoorLockAddScene"_span, ScenesManagement::Id, SM::AddScene::Id },
        { "DoorLockViewScene"_span, ScenesManagement::Id, SM::ViewScene::Id },
        { "DoorLockRemoveScene"_span, ScenesManagement::Id, SM::RemoveScene::Id },
        { "DoorLockRemoveAllScenes"_span, ScenesManagement::Id, SM::RemoveAllScenes::Id },
        { "DoorLockStoreScene"_span, ScenesManagement::Id, SM::StoreScene::Id },
        { "DoorLockRecallScene"_span, ScenesManagement::Id, SM::RecallScene::Id },
        { "DoorLockGetSceneMembership"_span, ScenesManagement::Id, SM::GetSceneMembership::Id },
        { "DoorLockCopyScene"_span, ScenesManagement::Id, SM::CopyScene::Id },
    };

    AddPeerBinding(DoorLock::Id);
    AddPeerBinding(Groups::Id);
    AddPeerBinding(ScenesManagement::Id);
    VerifyOrReturn(!HasFailure());

    DoorLockController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });
    RegisterOOBAccessors(controller, mRegistry);

    size_t count = 0;
    for (const auto & expected : kExpectedCommands)
    {
        ASSERT_SUCCESS(mRegistry.HandleAction(expected.action, ActionPayload().Span()));
        ExpectCommand(expected.cluster, expected.command, ++count);
    }

    const uint8_t kPINCode[] = { '1', '2', '3', '4' };
    DL::LockDoor::Type fields;
    fields.PINCode.SetValue(ByteSpan(kPINCode));
    ASSERT_SUCCESS(mRegistry.HandleAction("DoorLockLockDoor"_span, ActionPayload(kControllerEndpoint, fields).Span()));
    ExpectCommand(DoorLock::Id, DL::LockDoor::Id, ++count);

    TLV::TLVReader reader;
    reader.Init(mRecorder.lastFields, mRecorder.lastFieldsLength);
    ASSERT_SUCCESS(reader.Next());
    DL::LockDoor::DecodableType received;
    ASSERT_SUCCESS(DataModel::Decode(reader, received));
    ASSERT_TRUE(received.PINCode.HasValue());
    EXPECT_TRUE(received.PINCode.Value().data_equal(ByteSpan(kPINCode)));
}

TEST_F(TestDoorLockController, OOBAccessorQueuesUnicastCommands)
{
    // The binding refers to a fabric the device does not know, so session setup cannot start and the
    // command stays queued, holding its own copy of the action's fields (including the PIN bytes).
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1234 /* node */, kControllerEndpoint, 1 /* remote */, DoorLock::Id)));

    DoorLockController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    const uint8_t kPINCode[] = { '1', '2', '3', '4' };
    DoorLock::Commands::LockDoor::Type fields;
    fields.PINCode.SetValue(ByteSpan(kPINCode));
    const uint32_t sentBefore = GetLoopback().mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("DoorLockLockDoor"_span, ActionPayload(kControllerEndpoint, fields).Span()));
    EXPECT_EQ(GetLoopback().mSentMessageCount, sentBefore);

    controller.Unregister(mProvider);
}

TEST_F(TestDoorLockController, OOBAccessorRejectsInvalidActions)
{
    DoorLockController controller(MakeConfig(false /* withOptionalClients */));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    // Unknown actions and other endpoints are left to other accessors.
    EXPECT_EQ(mRegistry.HandleAction("SwitchToggle"_span, ActionPayload().Span()), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(mRegistry.HandleAction("DoorLockLockDoor"_span, ActionPayload(kOtherEndpoint).Span()), CHIP_ERROR_NOT_FOUND);

    EXPECT_EQ(mRegistry.HandleAction("DoorLockLockDoor"_span, ActionPayload(std::nullopt).Span()), CHIP_ERROR_INVALID_ARGUMENT);

    // Groups is not an enabled client cluster in this configuration.
    EXPECT_EQ(mRegistry.HandleAction("DoorLockRemoveAllGroups"_span, ActionPayload().Span()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

} // namespace
