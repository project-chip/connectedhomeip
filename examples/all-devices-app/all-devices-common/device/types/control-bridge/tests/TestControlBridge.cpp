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

#include <device/types/control-bridge/ControlBridge.h>
#include <device/types/control-bridge/OOBAccessors.h>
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
#include <clusters/ColorControl/Commands.h>
#include <clusters/ColorControl/Ids.h>
#include <clusters/Descriptor/Ids.h>
#include <clusters/Groups/Commands.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Commands.h>
#include <clusters/Identify/Ids.h>
#include <clusters/IlluminanceMeasurement/Ids.h>
#include <clusters/LevelControl/Commands.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OccupancySensing/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <clusters/ScenesManagement/Commands.h>
#include <clusters/ScenesManagement/Ids.h>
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

using MoveToHueAndSaturation = ColorControl::Commands::MoveToHueAndSaturation::Type;

/// Action TLV described in OOBAccessors.h. Tag 1 is omitted when `endpointId` is empty, and tag 2 when
/// `fields` is null.
class ActionPayload
{
public:
    explicit ActionPayload(std::optional<EndpointId> endpointId  = kControllerEndpoint,
                           const MoveToHueAndSaturation * fields = nullptr)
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
    uint8_t mBuffer[64];
    size_t mLength = 0;
};

template <typename CommandType>
Platform::UniquePtr<BindingCommand> MakeCommand(CommandType command = {})
{
    return Platform::UniquePtr<BindingCommand>(Platform::New<SimpleBindingCommand<CommandType>>(std::move(command)));
}

void ExpectHueAndSaturation(const std::vector<uint8_t> & fields, uint8_t hue, uint8_t saturation)
{
    TLV::TLVReader reader;
    reader.Init(fields.data(), fields.size());
    ASSERT_SUCCESS(reader.Next());
    ColorControl::Commands::MoveToHueAndSaturation::DecodableType command;
    ASSERT_SUCCESS(DataModel::Decode(reader, command));
    EXPECT_EQ(command.hue, hue);
    EXPECT_EQ(command.saturation, saturation);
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
 * ControlBridge fixture with a BindingHandler initialized on a real Binding::Manager, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestControlBridge : public chip::Testing::LoopbackMessagingContext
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
    ControlBridge::Config MakeConfig(bool withOptionalClients = true)
    {
        return ControlBridge::Config{
            .timerDelegate                    = mTimerDelegate,
            .bindingTable                     = mBindingManager.GetBindingTable(),
            .bindingManager                   = mBindingManager,
            .platformManager                  = DeviceLayer::PlatformMgr(),
            .bindingHandler                   = mBindingHandler,
            .withIlluminanceMeasurementClient = withOptionalClients,
            .withOccupancySensingClient       = withOptionalClients,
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

    std::vector<ClusterId> ClientClusterIds(const ControlBridge & controller)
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

TEST_F(TestControlBridge, RegisterAndUnregister)
{
    ControlBridge controller(MakeConfig());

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

TEST_F(TestControlBridge, ClientClustersFollowConfig)
{
    ControlBridge minimal(MakeConfig(false /* withOptionalClients */));
    EXPECT_EQ(
        ClientClusterIds(minimal),
        (std::vector<ClusterId>{ Identify::Id, Groups::Id, OnOff::Id, LevelControl::Id, ScenesManagement::Id, ColorControl::Id }));

    ControlBridge full(MakeConfig());
    EXPECT_EQ(ClientClusterIds(full),
              (std::vector<ClusterId>{ Identify::Id, Groups::Id, OnOff::Id, LevelControl::Id, ScenesManagement::Id,
                                       ColorControl::Id, IlluminanceMeasurement::Id, OccupancySensing::Id }));
}

TEST_F(TestControlBridge, DispatchRejectsNullAndNonClientClusters)
{
    ControlBridge controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));

    EXPECT_EQ(controller.Dispatch(nullptr), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<Thermostat::Commands::SetpointRaiseLower::Type>()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

TEST_F(TestControlBridge, DispatchSendsToBoundPeer)
{
    AddPeerBinding(ColorControl::Id);
    VerifyOrReturn(!HasFailure());

    ControlBridge controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });

    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<ColorControl::Commands::StopMoveStep::Type>()));
    ExpectCommand(ColorControl::Id, ColorControl::Commands::StopMoveStep::Id, 1);

    // No binding exists for On/Off, so nothing is sent.
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<OnOff::Commands::On::Type>()));
    DrainAndServiceIO();
    EXPECT_EQ(mRecorder.received.size(), 1U);
}

TEST_F(TestControlBridge, OOBAccessorSendsCommands)
{
    struct ExpectedCommand
    {
        CharSpan action;
        ClusterId cluster;
        CommandId command;
    };
    namespace I                               = Identify::Commands;
    namespace G                               = Groups::Commands;
    namespace OO                              = OnOff::Commands;
    namespace LC                              = LevelControl::Commands;
    namespace SM                              = ScenesManagement::Commands;
    namespace CC                              = ColorControl::Commands;
    const ExpectedCommand kExpectedCommands[] = {
        { "ControlBridgeIdentify"_span, Identify::Id, I::Identify::Id },
        { "ControlBridgeTriggerEffect"_span, Identify::Id, I::TriggerEffect::Id },
        { "ControlBridgeAddGroup"_span, Groups::Id, G::AddGroup::Id },
        { "ControlBridgeViewGroup"_span, Groups::Id, G::ViewGroup::Id },
        { "ControlBridgeGetGroupMembership"_span, Groups::Id, G::GetGroupMembership::Id },
        { "ControlBridgeRemoveGroup"_span, Groups::Id, G::RemoveGroup::Id },
        { "ControlBridgeRemoveAllGroups"_span, Groups::Id, G::RemoveAllGroups::Id },
        { "ControlBridgeAddGroupIfIdentifying"_span, Groups::Id, G::AddGroupIfIdentifying::Id },
        { "ControlBridgeOff"_span, OnOff::Id, OO::Off::Id },
        { "ControlBridgeOn"_span, OnOff::Id, OO::On::Id },
        { "ControlBridgeToggle"_span, OnOff::Id, OO::Toggle::Id },
        { "ControlBridgeOffWithEffect"_span, OnOff::Id, OO::OffWithEffect::Id },
        { "ControlBridgeOnWithRecallGlobalScene"_span, OnOff::Id, OO::OnWithRecallGlobalScene::Id },
        { "ControlBridgeOnWithTimedOff"_span, OnOff::Id, OO::OnWithTimedOff::Id },
        { "ControlBridgeMoveToLevel"_span, LevelControl::Id, LC::MoveToLevel::Id },
        { "ControlBridgeMove"_span, LevelControl::Id, LC::Move::Id },
        { "ControlBridgeStep"_span, LevelControl::Id, LC::Step::Id },
        { "ControlBridgeStop"_span, LevelControl::Id, LC::Stop::Id },
        { "ControlBridgeMoveToLevelWithOnOff"_span, LevelControl::Id, LC::MoveToLevelWithOnOff::Id },
        { "ControlBridgeMoveWithOnOff"_span, LevelControl::Id, LC::MoveWithOnOff::Id },
        { "ControlBridgeStepWithOnOff"_span, LevelControl::Id, LC::StepWithOnOff::Id },
        { "ControlBridgeStopWithOnOff"_span, LevelControl::Id, LC::StopWithOnOff::Id },
        { "ControlBridgeMoveToClosestFrequency"_span, LevelControl::Id, LC::MoveToClosestFrequency::Id },
        { "ControlBridgeAddScene"_span, ScenesManagement::Id, SM::AddScene::Id },
        { "ControlBridgeViewScene"_span, ScenesManagement::Id, SM::ViewScene::Id },
        { "ControlBridgeRemoveScene"_span, ScenesManagement::Id, SM::RemoveScene::Id },
        { "ControlBridgeRemoveAllScenes"_span, ScenesManagement::Id, SM::RemoveAllScenes::Id },
        { "ControlBridgeStoreScene"_span, ScenesManagement::Id, SM::StoreScene::Id },
        { "ControlBridgeRecallScene"_span, ScenesManagement::Id, SM::RecallScene::Id },
        { "ControlBridgeGetSceneMembership"_span, ScenesManagement::Id, SM::GetSceneMembership::Id },
        { "ControlBridgeCopyScene"_span, ScenesManagement::Id, SM::CopyScene::Id },
        { "ControlBridgeMoveToHue"_span, ColorControl::Id, CC::MoveToHue::Id },
        { "ControlBridgeMoveHue"_span, ColorControl::Id, CC::MoveHue::Id },
        { "ControlBridgeStepHue"_span, ColorControl::Id, CC::StepHue::Id },
        { "ControlBridgeMoveToSaturation"_span, ColorControl::Id, CC::MoveToSaturation::Id },
        { "ControlBridgeMoveSaturation"_span, ColorControl::Id, CC::MoveSaturation::Id },
        { "ControlBridgeStepSaturation"_span, ColorControl::Id, CC::StepSaturation::Id },
        { "ControlBridgeMoveToHueAndSaturation"_span, ColorControl::Id, CC::MoveToHueAndSaturation::Id },
        { "ControlBridgeMoveToColor"_span, ColorControl::Id, CC::MoveToColor::Id },
        { "ControlBridgeMoveColor"_span, ColorControl::Id, CC::MoveColor::Id },
        { "ControlBridgeStepColor"_span, ColorControl::Id, CC::StepColor::Id },
        { "ControlBridgeMoveToColorTemperature"_span, ColorControl::Id, CC::MoveToColorTemperature::Id },
        { "ControlBridgeEnhancedMoveToHue"_span, ColorControl::Id, CC::EnhancedMoveToHue::Id },
        { "ControlBridgeEnhancedMoveHue"_span, ColorControl::Id, CC::EnhancedMoveHue::Id },
        { "ControlBridgeEnhancedStepHue"_span, ColorControl::Id, CC::EnhancedStepHue::Id },
        { "ControlBridgeEnhancedMoveToHueAndSaturation"_span, ColorControl::Id, CC::EnhancedMoveToHueAndSaturation::Id },
        { "ControlBridgeColorLoopSet"_span, ColorControl::Id, CC::ColorLoopSet::Id },
        { "ControlBridgeStopMoveStep"_span, ColorControl::Id, CC::StopMoveStep::Id },
        { "ControlBridgeMoveColorTemperature"_span, ColorControl::Id, CC::MoveColorTemperature::Id },
        { "ControlBridgeStepColorTemperature"_span, ColorControl::Id, CC::StepColorTemperature::Id },
    };

    AddPeerBinding(Identify::Id);
    AddPeerBinding(Groups::Id);
    AddPeerBinding(OnOff::Id);
    AddPeerBinding(LevelControl::Id);
    AddPeerBinding(ScenesManagement::Id);
    AddPeerBinding(ColorControl::Id);
    VerifyOrReturn(!HasFailure());

    ControlBridge controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });
    RegisterOOBAccessors(controller, mRegistry);

    size_t count = 0;
    for (const auto & expected : kExpectedCommands)
    {
        ASSERT_SUCCESS(mRegistry.HandleAction(expected.action, ActionPayload().Span()));
        ExpectCommand(expected.cluster, expected.command, ++count);
    }

    MoveToHueAndSaturation fields;
    fields.hue        = 120;
    fields.saturation = 254;
    ASSERT_SUCCESS(
        mRegistry.HandleAction("ControlBridgeMoveToHueAndSaturation"_span, ActionPayload(kControllerEndpoint, &fields).Span()));
    ExpectCommand(ColorControl::Id, CC::MoveToHueAndSaturation::Id, ++count);
    VerifyOrReturn(!HasFailure());
    ExpectHueAndSaturation(mRecorder.received.back().fields, 120, 254);
}

TEST_F(TestControlBridge, OOBAccessorSendsQueuedUnicastCommand)
{
    // A binding holds at most one pending command, so the queued Color Control command and the
    // On/Off command that sends it after the session exists use separate bindings to the same peer.
    AddPeerBinding(ColorControl::Id);
    AddPeerBinding(OnOff::Id);
    VerifyOrReturn(!HasFailure());

    ControlBridge controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto unregister = MakeDefer([&] { controller.Unregister(mProvider); });
    RegisterOOBAccessors(controller, mRegistry);

    ExpireSessionBobToAlice();
    MoveToHueAndSaturation fields;
    fields.hue        = 120;
    fields.saturation = 254;
    ActionPayload payload(kControllerEndpoint, &fields);
    uint8_t action[64];
    ASSERT_LE(payload.Span().size(), sizeof(action));
    memcpy(action, payload.Span().data(), payload.Span().size());
    ASSERT_SUCCESS(mRegistry.HandleAction("ControlBridgeMoveToHueAndSaturation"_span, ByteSpan(action, payload.Span().size())));
    // The queued command must hold its own copy of the fields.
    memset(action, 0, sizeof(action));
    DrainAndServiceIO();
    EXPECT_TRUE(mRecorder.received.empty());

    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(mRegistry.HandleAction("ControlBridgeToggle"_span, ActionPayload().Span()));
    DrainAndServiceIO();

    auto isColorControl = [](const InvokeRecorder::Command & command) { return command.path.mClusterId == ColorControl::Id; };
    ASSERT_EQ(std::count_if(mRecorder.received.begin(), mRecorder.received.end(), isColorControl), 1);
    auto queued = std::find_if(mRecorder.received.begin(), mRecorder.received.end(), isColorControl);
    EXPECT_EQ(queued->path.mEndpointId, kPeerEndpoint);
    EXPECT_EQ(queued->path.mCommandId, ColorControl::Commands::MoveToHueAndSaturation::Id);
    ExpectHueAndSaturation(queued->fields, 120, 254);
}

TEST_F(TestControlBridge, OOBAccessorRejectsInvalidActions)
{
    ControlBridge controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    // Unknown actions and other endpoints are left to other accessors.
    EXPECT_EQ(mRegistry.HandleAction("SwitchToggle"_span, ActionPayload().Span()), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(mRegistry.HandleAction("ControlBridgeToggle"_span, ActionPayload(kOtherEndpoint).Span()), CHIP_ERROR_NOT_FOUND);

    EXPECT_EQ(mRegistry.HandleAction("ControlBridgeToggle"_span, ActionPayload(std::nullopt).Span()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

} // namespace
