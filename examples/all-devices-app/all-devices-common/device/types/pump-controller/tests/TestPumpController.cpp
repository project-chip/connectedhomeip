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
#include <app/OperationalSessionSetupPool.h>
#include <app/data-model/Encode.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <binding-handler/BindingHandler.h>
#include <binding-handler/SimpleBindingCommand.h>
#include <clusters/Binding/Ids.h>
#include <clusters/Descriptor/Ids.h>
#include <clusters/FlowMeasurement/Ids.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Commands.h>
#include <clusters/Identify/Ids.h>
#include <clusters/LevelControl/Commands.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <clusters/PressureMeasurement/Ids.h>
#include <clusters/PumpConfigurationAndControl/Ids.h>
#include <clusters/ScenesManagement/Ids.h>
#include <clusters/TemperatureMeasurement/Ids.h>
#include <clusters/Thermostat/Commands.h>
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/DefaultSessionKeystore.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/core/TLV.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <oob-accessors/InMemoryOOBAccessorRegistry.h>
#include <platform/CHIPDeviceLayer.h>

#include <algorithm>
#include <optional>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kControllerEndpoint = 1;
constexpr EndpointId kOtherEndpoint      = 2;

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

        mGroupDataProvider.SetStorageDelegate(&mGroupStorage);
        mGroupDataProvider.SetSessionKeystore(&mKeystore);
        ASSERT_SUCCESS(mGroupDataProvider.Init());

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
    }

    void TearDown() override
    {
        DrainAndServiceIO();
        mRegistry.Clear();
        mBindingHandler.Shutdown();
        mBindingManager.Shutdown();
        mCASESessionManager.Shutdown();
        Credentials::SetGroupDataProvider(nullptr);
        mGroupDataProvider.Finish();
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

    /// Provisions group keys for the Bob fabric so that group commands reach the loopback transport.
    void ProvisionGroupKeys()
    {
        Credentials::SetGroupDataProvider(&mGroupDataProvider);
        uint8_t buffer[sizeof(CompressedFabricId)];
        MutableByteSpan compressedFabricId(buffer);
        ASSERT_SUCCESS(GetBobFabric()->GetCompressedFabricIdBytes(compressedFabricId));
        ASSERT_SUCCESS(GroupTesting::InitData(&mGroupDataProvider, GetBobFabricIndex(), compressedFabricId));
    }

    void AddGroupBinding(ClusterId clusterId)
    {
        ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(
            Binding::TableEntry::ForGroup(GetBobFabricIndex(), GetFriendsGroupId(), kControllerEndpoint, clusterId)));
    }

    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
    InMemoryOOBAccessorRegistry mRegistry;

    TestPersistentStorageDelegate mStorage;
    TestPersistentStorageDelegate mGroupStorage;
    Crypto::DefaultSessionKeystore mKeystore;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<2> mCASEClientPool;
    OperationalSessionSetupPool<2> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
    Binding::Manager mBindingManager;
    BindingHandler mBindingHandler;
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

TEST_F(TestPumpController, DispatchSendsToGroupBinding)
{
    ProvisionGroupKeys();
    AddGroupBinding(OnOff::Id);

    PumpController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    auto & loopback = GetLoopback();

    uint32_t sentBefore = loopback.mSentMessageCount;
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<OnOff::Commands::On::Type>()));
    EXPECT_GT(loopback.mSentMessageCount, sentBefore);

    // No binding exists for Level Control, so nothing is sent.
    sentBefore = loopback.mSentMessageCount;
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<LevelControl::Commands::Stop::Type>()));
    EXPECT_EQ(loopback.mSentMessageCount, sentBefore);

    controller.Unregister(mProvider);
}

TEST_F(TestPumpController, OOBAccessorSendsCommands)
{
    ProvisionGroupKeys();
    AddGroupBinding(LevelControl::Id);
    AddGroupBinding(OnOff::Id);

    PumpController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);
    auto & loopback = GetLoopback();

    MoveToLevel fields;
    fields.level        = 128;
    uint32_t sentBefore = loopback.mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("PumpMoveToLevel"_span, ActionPayload(kControllerEndpoint, &fields).Span()));
    EXPECT_GT(loopback.mSentMessageCount, sentBefore);

    // A command without fields omits tag 2.
    sentBefore = loopback.mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("PumpToggle"_span, ActionPayload().Span()));
    EXPECT_GT(loopback.mSentMessageCount, sentBefore);

    controller.Unregister(mProvider);
}

TEST_F(TestPumpController, OOBAccessorQueuesUnicastCommands)
{
    // The binding refers to a fabric the device does not know, so session setup cannot start and the
    // command stays queued, holding its own copy of the action's fields.
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(Binding::TableEntry::ForNode(
        kUnknownFabricIndex, 0x1234 /* node */, kControllerEndpoint, 1 /* remote */, LevelControl::Id)));

    PumpController controller(MakeConfig());
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    MoveToLevel fields;
    const uint32_t sentBefore = GetLoopback().mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("PumpMoveToLevel"_span, ActionPayload(kControllerEndpoint, &fields).Span()));
    EXPECT_EQ(GetLoopback().mSentMessageCount, sentBefore);

    controller.Unregister(mProvider);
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
