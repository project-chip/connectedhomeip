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

#include <device/types/pump-controller/PumpController.h>
#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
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
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <platform/CHIPDeviceLayer.h>

#include <algorithm>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kControllerEndpoint = 1;
constexpr EndpointId kOtherEndpoint      = 2;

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

} // namespace
