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

#include <device/types/thermostat-controller/OOBAccessors.h>
#include <device/types/thermostat-controller/ThermostatController.h>
#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/data-model/Encode.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <binding-handler/BindingHandler.h>
#include <binding-handler/SimpleBindingCommand.h>
#include <clusters/Groups/Ids.h>
#include <clusters/Identify/Commands.h>
#include <clusters/Identify/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/ScenesManagement/Ids.h>
#include <clusters/Thermostat/Commands.h>
#include <clusters/Thermostat/Ids.h>
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/DefaultSessionKeystore.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/core/TLV.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <oob-accessors/InMemoryOOBAccessorRegistry.h>
#include <platform/CHIPDeviceLayer.h>

#include <optional>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kControllerEndpoint = 1;
constexpr EndpointId kOtherEndpoint      = 2;

using SetpointRaiseLower = Thermostat::Commands::SetpointRaiseLower::Type;

/// Action TLV described in OOBAccessors.h. Tag 1 is omitted when `endpointId` is empty, and tag 2 when
/// `fields` is null.
class ActionPayload
{
public:
    explicit ActionPayload(std::optional<EndpointId> endpointId = kControllerEndpoint,
                           const SetpointRaiseLower * fields  = nullptr)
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
 * ThermostatController fixture with a BindingHandler initialized on a real Binding::Manager, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestThermostatController : public chip::Testing::LoopbackMessagingContext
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
    ThermostatController::Config MakeConfig(BindingHandler & bindingHandler, bool withOptionalClients = true)
    {
        return ThermostatController::Config{
            .bindingTable               = mBindingManager.GetBindingTable(),
            .bindingManager             = mBindingManager,
            .platformManager            = DeviceLayer::PlatformMgr(),
            .bindingHandler             = bindingHandler,
            .withIdentifyClient         = withOptionalClients,
            .withGroupsClient           = withOptionalClients,
            .withScenesManagementClient = withOptionalClients,
        };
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

TEST_F(TestThermostatController, RegisterAndUnregister)
{
    ThermostatController controller(MakeConfig(mBindingHandler));

    EXPECT_EQ(controller.Dispatch(MakeCommand<SetpointRaiseLower>()), CHIP_ERROR_INCORRECT_STATE);

    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    EXPECT_EQ(controller.GetEndpointId(), kControllerEndpoint);
    EXPECT_EQ(controller.Register(kOtherEndpoint, mProvider), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_SUCCESS(controller.Dispatch(MakeCommand<SetpointRaiseLower>()));

    controller.Unregister(mProvider);
    EXPECT_EQ(controller.GetEndpointId(), kInvalidEndpointId);
    EXPECT_EQ(controller.Dispatch(MakeCommand<SetpointRaiseLower>()), CHIP_ERROR_INCORRECT_STATE);

    ASSERT_SUCCESS(controller.Register(kOtherEndpoint, mProvider));
    EXPECT_EQ(controller.GetEndpointId(), kOtherEndpoint);
    controller.Unregister(mProvider);
}

TEST_F(TestThermostatController, ClientClustersFollowConfig)
{
    ThermostatController minimal(MakeConfig(mBindingHandler, false /* withOptionalClients */));
    ReadOnlyBufferBuilder<ClusterId> minimalBuilder;
    ASSERT_SUCCESS(minimal.ClientClusters(minimalBuilder));
    auto minimalClusters = minimalBuilder.TakeBuffer();
    ASSERT_EQ(minimalClusters.size(), 1U);
    EXPECT_EQ(minimalClusters[0], Thermostat::Id);

    ThermostatController full(MakeConfig(mBindingHandler));
    ReadOnlyBufferBuilder<ClusterId> fullBuilder;
    ASSERT_SUCCESS(full.ClientClusters(fullBuilder));
    auto fullClusters = fullBuilder.TakeBuffer();
    ASSERT_EQ(fullClusters.size(), 4U);
    EXPECT_EQ(fullClusters[0], Thermostat::Id);
    EXPECT_EQ(fullClusters[1], Identify::Id);
    EXPECT_EQ(fullClusters[2], Groups::Id);
    EXPECT_EQ(fullClusters[3], ScenesManagement::Id);
}

TEST_F(TestThermostatController, DispatchRejectsNullAndDisabledClusters)
{
    ThermostatController controller(MakeConfig(mBindingHandler, false /* withOptionalClients */));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));

    EXPECT_EQ(controller.Dispatch(nullptr), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<OnOff::Commands::Toggle::Type>()), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(controller.Dispatch(MakeCommand<Identify::Commands::Identify::Type>()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

TEST_F(TestThermostatController, OOBAccessorSendsCommands)
{
    ProvisionGroupKeys();
    AddGroupBinding(Thermostat::Id);

    ThermostatController controller(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);
    auto & loopback = GetLoopback();

    SetpointRaiseLower fields;
    fields.amount       = 10;
    uint32_t sentBefore = loopback.mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("ThermostatSetpointRaiseLower"_span, ActionPayload(kControllerEndpoint, &fields).Span()));
    EXPECT_GT(loopback.mSentMessageCount, sentBefore);

    // A command without fields omits tag 2.
    sentBefore = loopback.mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("ThermostatClearWeeklySchedule"_span, ActionPayload().Span()));
    EXPECT_GT(loopback.mSentMessageCount, sentBefore);

    controller.Unregister(mProvider);
}

TEST_F(TestThermostatController, OOBAccessorQueuesUnicastCommands)
{
    // The binding refers to a fabric the device does not know, so session setup cannot start and the
    // command stays queued, holding its own copy of the action's fields.
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(Binding::TableEntry::ForNode(
        kUnknownFabricIndex, 0x1234 /* node */, kControllerEndpoint, 1 /* remote */, Thermostat::Id)));

    ThermostatController controller(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    SetpointRaiseLower fields;
    const uint32_t sentBefore = GetLoopback().mSentMessageCount;
    EXPECT_SUCCESS(mRegistry.HandleAction("ThermostatSetpointRaiseLower"_span, ActionPayload(kControllerEndpoint, &fields).Span()));
    EXPECT_EQ(GetLoopback().mSentMessageCount, sentBefore);

    controller.Unregister(mProvider);
}

TEST_F(TestThermostatController, OOBAccessorRejectsInvalidActions)
{
    ThermostatController controller(MakeConfig(mBindingHandler, false /* withOptionalClients */));
    ASSERT_SUCCESS(controller.Register(kControllerEndpoint, mProvider));
    RegisterOOBAccessors(controller, mRegistry);

    // Unknown actions and other endpoints are left to other accessors.
    EXPECT_EQ(mRegistry.HandleAction("SwitchToggle"_span, ActionPayload().Span()), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(mRegistry.HandleAction("ThermostatClearWeeklySchedule"_span, ActionPayload(kOtherEndpoint).Span()),
              CHIP_ERROR_NOT_FOUND);

    EXPECT_EQ(mRegistry.HandleAction("ThermostatClearWeeklySchedule"_span, ActionPayload(std::nullopt).Span()),
              CHIP_ERROR_INVALID_ARGUMENT);

    // Groups is not an enabled client cluster in this configuration.
    EXPECT_EQ(mRegistry.HandleAction("ThermostatRemoveAllGroups"_span, ActionPayload().Span()), CHIP_ERROR_INVALID_ARGUMENT);

    controller.Unregister(mProvider);
}

} // namespace
