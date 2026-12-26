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

#include <device/types/auxiliary-load-switch/impl/SimulatedAuxiliaryLoadSwitch.h>
#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/MessageDef/InvokeRequestMessage.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/StatusResponse.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/Binding/Ids.h>
#include <clusters/BooleanState/Ids.h>
#include <clusters/Descriptor/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <credentials/GroupDataProviderImpl.h>
#include <devices/Types.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/TLVPacketBufferBackingStore.h>

#include <algorithm>
#include <optional>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kSwitchEndpoint = 7;
constexpr EndpointId kPeerEndpoint   = 42;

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
        ReturnErrorOnFailure(command.GetFields(&reader));
        TLV::TLVType outer;
        ReturnErrorOnFailure(reader.EnterContainer(outer));
        VerifyOrReturnError(reader.Next() == CHIP_END_OF_TLV, CHIP_ERROR_INVALID_TLV_ELEMENT);
        ++count;
        // A failure response completes the exchange without requiring a peer cluster implementation.
        return StatusResponse::Send(Protocols::InteractionModel::Status::Failure, exchange, false);
    }

    void OnResponseTimeout(Messaging::ExchangeContext * exchange) override {}

    size_t count = 0;
    std::optional<ConcreteCommandPath> lastPath;
};

class TestAuxiliaryLoadSwitch : public chip::Testing::LoopbackMessagingContext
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
        if (mSwitch.GetEndpointId() != kInvalidEndpointId)
        {
            mSwitch.Unregister(mProvider);
        }
        EXPECT_SUCCESS(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id));
        mBindingHandler.Shutdown();
        mBindingManager.Shutdown();
        mCASESessionManager.Shutdown();
        LoopbackMessagingContext::TearDown();
    }

protected:
    AuxiliaryLoadSwitch::Context MakeContext()
    {
        return {
            .platformManager = DeviceLayer::PlatformMgr(),
            .bindingTable    = mBindingManager.GetBindingTable(),
            .bindingManager  = mBindingManager,
            .bindingHandler  = mBindingHandler,
        };
    }

    void AddOnOffBinding(EndpointId local)
    {
        ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(
            Binding::TableEntry::ForNode(GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), local, kPeerEndpoint, OnOff::Id)));
    }

    void ExpectOnOffCommand(CommandId command, size_t count)
    {
        DrainAndServiceIO();
        ASSERT_EQ(mRecorder.count, count);
        EXPECT_EQ(mRecorder.lastPath, std::make_optional<ConcreteCommandPath>(kPeerEndpoint, OnOff::Id, command));
    }

    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TestPersistentStorageDelegate mStorage;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<2> mCASEClientPool;
    OperationalSessionSetupPool<2> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
    Binding::Manager mBindingManager;
    BindingHandler mBindingHandler;
    SimulatedAuxiliaryLoadSwitch mSwitch{ MakeContext() };
    InvokeRecorder mRecorder;
};

TEST_F(TestAuxiliaryLoadSwitch, RegistersOnlyMandatoryClusters)
{
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));

    ReadOnlyBufferBuilder<DataModel::DeviceTypeEntry> typesBuilder;
    ASSERT_SUCCESS(mProvider.DeviceTypes(kSwitchEndpoint, typesBuilder));
    auto types = typesBuilder.TakeBuffer();
    ASSERT_EQ(types.size(), 1u);
    EXPECT_EQ(types[0].deviceTypeId, Device::Type::kAuxiliaryLoadSwitch.deviceTypeId);
    EXPECT_EQ(types[0].deviceTypeRevision, Device::Type::kAuxiliaryLoadSwitch.deviceTypeRevision);

    ReadOnlyBufferBuilder<DataModel::ServerClusterEntry> serversBuilder;
    ASSERT_SUCCESS(mProvider.ServerClusters(kSwitchEndpoint, serversBuilder));
    auto servers = serversBuilder.TakeBuffer();
    ASSERT_EQ(servers.size(), 3u);
    for (ClusterId id : { Descriptor::Id, BooleanState::Id, Binding::Id })
    {
        EXPECT_NE(std::find_if(servers.begin(), servers.end(), [id](const auto & entry) { return entry.clusterId == id; }),
                  servers.end());
    }

    ReadOnlyBufferBuilder<ClusterId> clientsBuilder;
    ASSERT_SUCCESS(mProvider.ClientClusters(kSwitchEndpoint, clientsBuilder));
    auto clients = clientsBuilder.TakeBuffer();
    ASSERT_EQ(clients.size(), 1u);
    EXPECT_EQ(clients[0], OnOff::Id);
}

TEST_F(TestAuxiliaryLoadSwitch, RejectsInvalidAndRepeatedRegistrationAndAllowsReuse)
{
    EXPECT_EQ(mSwitch.Register(kInvalidEndpointId, mProvider), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(mSwitch.GetEndpointId(), kInvalidEndpointId);
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));
    EXPECT_EQ(mSwitch.Register(2, mProvider), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(mSwitch.GetEndpointId(), kSwitchEndpoint);
    mSwitch.Unregister(mProvider);
    EXPECT_EQ(mSwitch.GetEndpointId(), kInvalidEndpointId);

    ReadOnlyBufferBuilder<DataModel::EndpointEntry> endpoints;
    ASSERT_SUCCESS(mProvider.Endpoints(endpoints));
    EXPECT_TRUE(endpoints.TakeBuffer().empty());
    ASSERT_SUCCESS(mSwitch.Register(2, mProvider));
    EXPECT_EQ(mSwitch.GetEndpointId(), 2);
}

TEST_F(TestAuxiliaryLoadSwitch, RequiresRegistration)
{
    EXPECT_EQ(mSwitch.SendOn(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(mSwitch.SendOff(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(mSwitch.SetSwitchClosed(true), CHIP_ERROR_INCORRECT_STATE);
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));
    mSwitch.Unregister(mProvider);
    EXPECT_EQ(mSwitch.SendOn(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(mSwitch.SendOff(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(mSwitch.SetSwitchClosed(true), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestAuxiliaryLoadSwitch, SendsCommandsToBoundPeerWithoutChangingState)
{
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));
    AddOnOffBinding(kSwitchEndpoint);
    VerifyOrReturn(!HasFailure());

    ASSERT_SUCCESS(mSwitch.SendOn());
    ExpectOnOffCommand(OnOff::Commands::On::Id, 1);
    EXPECT_FALSE(mSwitch.BooleanStateCluster().GetStateValue());
    ASSERT_SUCCESS(mSwitch.SendOff());
    ExpectOnOffCommand(OnOff::Commands::Off::Id, 2);
}

TEST_F(TestAuxiliaryLoadSwitch, StateChangesSendOneCommandToBoundPeer)
{
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));
    AddOnOffBinding(kSwitchEndpoint);
    VerifyOrReturn(!HasFailure());

    ASSERT_SUCCESS(mSwitch.SetSwitchClosed(false));
    DrainAndServiceIO();
    EXPECT_EQ(mRecorder.count, 0u);

    ASSERT_SUCCESS(mSwitch.SetSwitchClosed(true));
    EXPECT_TRUE(mSwitch.BooleanStateCluster().GetStateValue());
    ExpectOnOffCommand(OnOff::Commands::On::Id, 1);

    ASSERT_SUCCESS(mSwitch.SetSwitchClosed(true));
    ExpectOnOffCommand(OnOff::Commands::On::Id, 1);

    ASSERT_SUCCESS(mSwitch.SetSwitchClosed(false));
    EXPECT_FALSE(mSwitch.BooleanStateCluster().GetStateValue());
    ExpectOnOffCommand(OnOff::Commands::Off::Id, 2);
}

TEST_F(TestAuxiliaryLoadSwitch, StateChangesWithoutMatchingBinding)
{
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));
    AddOnOffBinding(2);
    VerifyOrReturn(!HasFailure());

    EXPECT_SUCCESS(mSwitch.SetSwitchClosed(true));
    EXPECT_TRUE(mSwitch.BooleanStateCluster().GetStateValue());
    DrainAndServiceIO();
    EXPECT_EQ(mRecorder.count, 0u);
}

TEST_F(TestAuxiliaryLoadSwitch, KeepsStateWhenSendingFails)
{
    ASSERT_SUCCESS(mSwitch.Register(kSwitchEndpoint, mProvider));
    mBindingHandler.Shutdown();
    EXPECT_EQ(mSwitch.SetSwitchClosed(true), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_TRUE(mSwitch.BooleanStateCluster().GetStateValue());
}

} // namespace
