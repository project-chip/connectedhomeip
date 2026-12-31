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

#include <device/types/pump-controller/OOBAccessors.h>
#include <device/types/pump-controller/PumpController.h>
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
#include <clusters/FlowMeasurement/Ids.h>
#include <clusters/Groups/Commands.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Commands.h>
#include <clusters/Identify/Ids.h>
#include <clusters/LevelControl/Commands.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <clusters/PressureMeasurement/Ids.h>
#include <clusters/PumpConfigurationAndControl/Ids.h>
#include <clusters/ScenesManagement/Commands.h>
#include <clusters/ScenesManagement/Ids.h>
#include <clusters/TemperatureMeasurement/Ids.h>
#include <clusters/Thermostat/Commands.h>
#include <credentials/GroupDataProviderImpl.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/core/TLV.h>
#include <lib/support/Defer.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <oob-accessors/InMemoryOOBAccessorRegistry.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/TLVPacketBufferBackingStore.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kControllerEndpoint = 1;
constexpr EndpointId kOtherEndpoint      = 2;
constexpr EndpointId kPeerEndpoint       = 42;

using MoveToLevel = LevelControl::Commands::MoveToLevel::Type;

/// Action TLV described in OOBAccessors.h. Tag 1 is omitted when `endpointId` is empty, and tag 2 when
/// `fields` is null.
class ActionPayload
{
public:
    explicit ActionPayload(std::optional<EndpointId> endpointId = kControllerEndpoint, const MoveToLevel * fields = nullptr)
    {
        TLV::TLVWriter writer;
        writer.Init(mBuffer);
        TLV::TLVType outerType;
        EXPECT_SUCCESS(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType));
        if (endpointId.has_value())
        {
            EXPECT_SUCCESS(writer.Put(TLV::ContextTag(1), *endpointId));
        }
        if (fields != nullptr)
        {
            EXPECT_SUCCESS(DataModel::Encode(writer, TLV::ContextTag(2), *fields));
        }
        EXPECT_SUCCESS(writer.EndContainer(outerType));
        EXPECT_SUCCESS(writer.Finalize());
        mLength = writer.GetLengthWritten();
    }

    ByteSpan Span() const { return ByteSpan(mBuffer, mLength); }

private:
    uint8_t mBuffer[32];
    size_t mLength = 0;
};

template <typename CommandType>
Platform::UniquePtr<BindingCommand> MakeCommand(CommandType command = {})
{
    return Platform::UniquePtr<BindingCommand>(Platform::New<SimpleBindingCommand<CommandType>>(std::move(command)));
}

void ExpectLevel(const std::vector<uint8_t> & fields, uint8_t level)
{
    TLV::TLVReader reader;
    reader.Init(fields.data(), fields.size());
    ASSERT_SUCCESS(reader.Next());
    LevelControl::Commands::MoveToLevel::DecodableType command;
    ASSERT_SUCCESS(DataModel::Decode(reader, command));
    EXPECT_EQ(command.level, level);
}

/// Receives the commands sent to the bound peer and records the path and fields of each one.
class InvokeRecorder : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    struct Command
    {
        ConcreteCommandPath path;
        std::vector<uint8_t> fields;
    };

    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & header, ExchangeDelegate *& delegate) override
    {
        delegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * exchange, const PayloadHeader & header,
                                 System::PacketBufferHandle && payload) override
    {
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

        TLV::TLVReader fieldsReader;
        ReturnErrorOnFailure(command.GetFields(&fieldsReader));
        uint8_t fields[64];
        TLV::TLVWriter writer;
        writer.Init(fields);
        ReturnErrorOnFailure(writer.CopyElement(TLV::AnonymousTag(), fieldsReader));
        ReturnErrorOnFailure(writer.Finalize());
        received.push_back({ ConcreteCommandPath(endpoint, cluster, commandId),
                             std::vector<uint8_t>(fields, fields + writer.GetLengthWritten()) });
        // A failure response completes the exchange without requiring a peer cluster implementation.
        return StatusResponse::Send(Protocols::InteractionModel::Status::Failure, exchange, false /* expectResponse */);
    }

    void OnResponseTimeout(Messaging::ExchangeContext * exchange) override {}

    std::vector<Command> received;
};

/**
 * PumpController fixture with a BindingHandler initialized on a real Binding::Manager, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestPumpController : public chip::Testing::LoopbackMessagingContext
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
    PumpController::Config MakeConfig(bool withOptionalClients = true)
    {
        return PumpController::Config{
            .timerDelegate                    = mTimerDelegate,
            .bindingTable                     = mBindingManager.GetBindingTable(),
            .bindingManager                   = mBindingManager,
            .platformManager                  = DeviceLayer::PlatformMgr(),
            .bindingHandler                   = mBindingHandler,
            .withIdentifyClient               = withOptionalClients,
            .withGroupsClient                 = withOptionalClients,
            .withLevelControlClient           = withOptionalClients,
            .withScenesManagementClient       = withOptionalClients,
            .withTemperatureMeasurementClient = withOptionalClients,
            .withPressureMeasurementClient    = withOptionalClients,
            .withFlowMeasurementClient        = withOptionalClients,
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

    std::vector<ClusterId> ClientClusterIds(const PumpController & controller)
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
        ASSERT_EQ(mRecorder.received.size(), count);
        const ConcreteCommandPath & path = mRecorder.received.back().path;
        EXPECT_EQ(path.mEndpointId, kPeerEndpoint);
        EXPECT_EQ(path.mClusterId, cluster);
        EXPECT_EQ(path.mCommandId, command);
    }

    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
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

TEST_F(TestPumpController, RegisterAndUnregister)
{
    PumpController controller(MakeConfig());

    EXPECT_EQ(controller.Dispatch(MakeCommand<OnOff::Commands::Toggle::Type>()), CHIP_ERROR_INCORRECT_STATE);

    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    EXPECT_EQ(controller.GetEndpointId(), kControllerEndpoint);
    EXPECT_EQ(ServerClusterIds(kControllerEndpoint), (std::vector<ClusterId>{ Identify::Id, Descriptor::Id, Binding::Id }));
    EXPECT_EQ(controller.Register(kOtherEndpoint, mProvider), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<OnOff::Commands::Toggle::Type>()));

    controller.Unregister(mProvider);
    EXPECT_EQ(controller.GetEndpointId(), kInvalidEndpointId);
    EXPECT_EQ(controller.Dispatch(MakeCommand<OnOff::Commands::Toggle::Type>()), CHIP_ERROR_INCORRECT_STATE);

    ASSERT_SUCCESS(controller.Register(kOtherEndpoint, mProvider));
    EXPECT_EQ(controller.GetEndpointId(), kOtherEndpoint);
    controller.Unregister(mProvider);
}

TEST_F(TestPumpController, ClientClustersFollowConfig)
{
    PumpController minimal(MakeConfig(false /* withOptionalClients */));
    EXPECT_EQ(ClientClusterIds(minimal), (std::vector<ClusterId>{ OnOff::Id, PumpConfigurationAndControl::Id }));

    PumpController full(MakeConfig());
    EXPECT_EQ(
        ClientClusterIds(full),
        (std::vector<ClusterId>{ OnOff::Id, PumpConfigurationAndControl::Id, Identify::Id, Groups::Id, LevelControl::Id,
                                 ScenesManagement::Id, TemperatureMeasurement::Id, PressureMeasurement::Id, FlowMeasurement::Id }));
}

TEST_F(TestPumpController, DispatchRejectsNullAndDisabledClusters)
{
    PumpController controller(MakeConfig(false /* withOptionalClients */));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));

    EXPECT_EQ(controller.Dispatch(nullptr), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<Thermostat::Commands::SetpointRaiseLower::Type>()), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<Identify::Commands::Identify::Type>()), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<LevelControl::Commands::Stop::Type>()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

TEST_F(TestPumpController, DispatchSendsToBoundPeer)
{
    AddPeerBinding(OnOff::Id);
    VerifyOrReturn(!HasFailure());

    PumpController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });

    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<OnOff::Commands::On::Type>()));
    ExpectCommand(OnOff::Id, OnOff::Commands::On::Id, 1);

    // No binding exists for Level Control, so nothing is sent.
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<LevelControl::Commands::Stop::Type>()));
    DrainAndServiceIO();
    EXPECT_EQ(mRecorder.received.size(), 1U);
}

TEST_F(TestPumpController, OOBAccessorSendsCommands)
{
    struct ExpectedCommand
    {
        CharSpan action;
        ClusterId cluster;
        CommandId command;
    };
    namespace OO                              = OnOff::Commands;
    namespace LC                              = LevelControl::Commands;
    namespace I                               = Identify::Commands;
    namespace G                               = Groups::Commands;
    namespace SM                              = ScenesManagement::Commands;
    const ExpectedCommand kExpectedCommands[] = {
        { "PumpOff"_span, OnOff::Id, OO::Off::Id },
        { "PumpOn"_span, OnOff::Id, OO::On::Id },
        { "PumpToggle"_span, OnOff::Id, OO::Toggle::Id },
        { "PumpOffWithEffect"_span, OnOff::Id, OO::OffWithEffect::Id },
        { "PumpOnWithRecallGlobalScene"_span, OnOff::Id, OO::OnWithRecallGlobalScene::Id },
        { "PumpOnWithTimedOff"_span, OnOff::Id, OO::OnWithTimedOff::Id },
        { "PumpMoveToLevel"_span, LevelControl::Id, LC::MoveToLevel::Id },
        { "PumpMove"_span, LevelControl::Id, LC::Move::Id },
        { "PumpStep"_span, LevelControl::Id, LC::Step::Id },
        { "PumpStop"_span, LevelControl::Id, LC::Stop::Id },
        { "PumpMoveToLevelWithOnOff"_span, LevelControl::Id, LC::MoveToLevelWithOnOff::Id },
        { "PumpMoveWithOnOff"_span, LevelControl::Id, LC::MoveWithOnOff::Id },
        { "PumpStepWithOnOff"_span, LevelControl::Id, LC::StepWithOnOff::Id },
        { "PumpStopWithOnOff"_span, LevelControl::Id, LC::StopWithOnOff::Id },
        { "PumpMoveToClosestFrequency"_span, LevelControl::Id, LC::MoveToClosestFrequency::Id },
        { "PumpIdentify"_span, Identify::Id, I::Identify::Id },
        { "PumpTriggerEffect"_span, Identify::Id, I::TriggerEffect::Id },
        { "PumpAddGroup"_span, Groups::Id, G::AddGroup::Id },
        { "PumpViewGroup"_span, Groups::Id, G::ViewGroup::Id },
        { "PumpGetGroupMembership"_span, Groups::Id, G::GetGroupMembership::Id },
        { "PumpRemoveGroup"_span, Groups::Id, G::RemoveGroup::Id },
        { "PumpRemoveAllGroups"_span, Groups::Id, G::RemoveAllGroups::Id },
        { "PumpAddGroupIfIdentifying"_span, Groups::Id, G::AddGroupIfIdentifying::Id },
        { "PumpAddScene"_span, ScenesManagement::Id, SM::AddScene::Id },
        { "PumpViewScene"_span, ScenesManagement::Id, SM::ViewScene::Id },
        { "PumpRemoveScene"_span, ScenesManagement::Id, SM::RemoveScene::Id },
        { "PumpRemoveAllScenes"_span, ScenesManagement::Id, SM::RemoveAllScenes::Id },
        { "PumpStoreScene"_span, ScenesManagement::Id, SM::StoreScene::Id },
        { "PumpRecallScene"_span, ScenesManagement::Id, SM::RecallScene::Id },
        { "PumpGetSceneMembership"_span, ScenesManagement::Id, SM::GetSceneMembership::Id },
        { "PumpCopyScene"_span, ScenesManagement::Id, SM::CopyScene::Id },
    };

    AddPeerBinding(OnOff::Id);
    AddPeerBinding(LevelControl::Id);
    AddPeerBinding(Identify::Id);
    AddPeerBinding(Groups::Id);
    AddPeerBinding(ScenesManagement::Id);
    VerifyOrReturn(!HasFailure());

    PumpController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });
    RegisterOOBAccessors(controller, mRegistry);

    size_t count = 0;
    for (const auto & expected : kExpectedCommands)
    {
        ASSERT_SUCCESS(mRegistry.HandleAction(expected.action, ActionPayload().Span()));
        ExpectCommand(expected.cluster, expected.command, ++count);
    }

    MoveToLevel fields;
    fields.level = 128;
    ASSERT_SUCCESS(mRegistry.HandleAction("PumpMoveToLevel"_span, ActionPayload(kControllerEndpoint, &fields).Span()));
    ExpectCommand(LevelControl::Id, LC::MoveToLevel::Id, ++count);
    VerifyOrReturn(!HasFailure());
    ExpectLevel(mRecorder.received.back().fields, 128);
}

TEST_F(TestPumpController, OOBAccessorSendsQueuedUnicastCommand)
{
    // A binding holds at most one pending command, so the queued Level Control command and the
    // On/Off command that sends it after the session exists use separate bindings to the same peer.
    AddPeerBinding(LevelControl::Id);
    AddPeerBinding(OnOff::Id);
    VerifyOrReturn(!HasFailure());

    PumpController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });
    RegisterOOBAccessors(controller, mRegistry);

    ExpireSessionBobToAlice();
    MoveToLevel fields;
    fields.level = 128;
    ActionPayload payload(kControllerEndpoint, &fields);
    uint8_t action[64];
    ASSERT_LE(payload.Span().size(), sizeof(action));
    memcpy(action, payload.Span().data(), payload.Span().size());
    ASSERT_SUCCESS(mRegistry.HandleAction("PumpMoveToLevel"_span, ByteSpan(action, payload.Span().size())));
    // The queued command must hold its own copy of the fields.
    memset(action, 0, sizeof(action));
    DrainAndServiceIO();
    EXPECT_TRUE(mRecorder.received.empty());

    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(mRegistry.HandleAction("PumpToggle"_span, ActionPayload().Span()));
    DrainAndServiceIO();

    auto isLevelControl = [](const InvokeRecorder::Command & command) { return command.path.mClusterId == LevelControl::Id; };
    ASSERT_EQ(std::count_if(mRecorder.received.begin(), mRecorder.received.end(), isLevelControl), 1);
    auto queued = std::find_if(mRecorder.received.begin(), mRecorder.received.end(), isLevelControl);
    EXPECT_EQ(queued->path.mEndpointId, kPeerEndpoint);
    EXPECT_EQ(queued->path.mCommandId, LevelControl::Commands::MoveToLevel::Id);
    ExpectLevel(queued->fields, 128);
}

TEST_F(TestPumpController, OOBAccessorRejectsInvalidActions)
{
    PumpController controller(MakeConfig(false /* withOptionalClients */));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    // Unknown actions and other endpoints are left to other accessors.
    EXPECT_EQ(mRegistry.HandleAction("SwitchToggle"_span, ActionPayload().Span()), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(mRegistry.HandleAction("PumpToggle"_span, ActionPayload(kOtherEndpoint).Span()), CHIP_ERROR_NOT_FOUND);

    EXPECT_EQ(mRegistry.HandleAction("PumpToggle"_span, ActionPayload(std::nullopt).Span()), CHIP_ERROR_INVALID_ARGUMENT);

    // Level Control is not an enabled client cluster in this configuration.
    EXPECT_EQ(mRegistry.HandleAction("PumpStop"_span, ActionPayload().Span()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

} // namespace
