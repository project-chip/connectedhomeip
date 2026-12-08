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

#include <device/types/dimmer-switch/DimmerSwitch.h>
#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <binding-handler/BindingHandler.h>
#include <clusters/Identify/Enums.h>
#include <clusters/Identify/Ids.h>
#include <clusters/LevelControl/Enums.h>
#include <clusters/LevelControl/Ids.h>
#include <clusters/OnOff/Ids.h>
#include <credentials/GroupDataProviderImpl.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <devices/Types.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kSwitchEndpoint = 1;
constexpr GroupId kGroupId           = 0x0101;

/**
 * DimmerSwitch fixture with a BindingHandler initialized on a real Binding::Manager, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestDimmerSwitch : public chip::Testing::LoopbackMessagingContext
{
public:
    void SetUp() override
    {
        LoopbackMessagingContext::SetUp();
        VerifyOrReturn(!HasFailure());

        CASESessionManagerConfig config;
        config.sessionInitParams.sessionManager = &GetSecureSessionManager();
        config.sessionInitParams.exchangeMgr    = &GetExchangeManager();
        config.sessionInitParams.fabricTable    = &GetFabricTable();
        // Only validated for non-null: session establishment never gets far enough to use it in these tests.
        config.sessionInitParams.groupDataProvider = &mGroupDataProvider;
        config.clientPool                          = &mCASEClientPool;
        config.sessionSetupPool                    = &mSessionSetupPool;
        ASSERT_SUCCESS(mCASESessionManager.Init(&GetSystemLayer(), config));

        ASSERT_SUCCESS(
            mBindingHandler.Init(mBindingManager, { &GetFabricTable(), &mCASESessionManager, &mStorage }, GetExchangeManager()));
    }

    void TearDown() override
    {
        mBindingHandler.Shutdown();
        GetFabricTable().RemoveFabricDelegate(&mBindingManager);
        mCASESessionManager.Shutdown();
        LoopbackMessagingContext::TearDown();
    }

protected:
    DimmerSwitch::Config MakeConfig(BindingHandler & bindingHandler)
    {
        return DimmerSwitch::Config{
            .timerDelegate   = mTimerDelegate,
            .platformManager = DeviceLayer::PlatformMgr(),
            .bindingTable    = mBindingManager.GetBindingTable(),
            .bindingManager  = mBindingManager,
            .bindingHandler  = bindingHandler,
        };
    }

    void AddGroupBinding(ClusterId clusterId)
    {
        ASSERT_SUCCESS(mBindingManager.GetBindingTable().Add(
            Binding::TableEntry::ForGroup(GetAliceFabricIndex(), kGroupId, kSwitchEndpoint, clusterId)));
    }

    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;

    TestPersistentStorageDelegate mStorage;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<2> mCASEClientPool;
    OperationalSessionSetupPool<2> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
    Binding::Manager mBindingManager;
    BindingHandler mBindingHandler;
};

TEST_F(TestDimmerSwitch, UnregisteredSendsFail)
{
    DimmerSwitch dimmerSwitch(MakeConfig(mBindingHandler));

    // Prior to registration there is no endpoint to send from, even though the binding handler is initialized.
    EXPECT_EQ(dimmerSwitch.SendMoveToLevel(128, DataModel::NullNullable), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(dimmerSwitch.SendMove(LevelControl::MoveModeEnum::kUp, DataModel::MakeNullable(static_cast<uint8_t>(10))),
              CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(dimmerSwitch.SendStep(LevelControl::StepModeEnum::kDown, 16, DataModel::MakeNullable(static_cast<uint16_t>(5))),
              CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(dimmerSwitch.SendStop(), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestDimmerSwitch, RegistrationExposesDeviceTypeAndClientClusters)
{
    DimmerSwitch dimmerSwitch(MakeConfig(mBindingHandler));

    ASSERT_SUCCESS(dimmerSwitch.Register(kSwitchEndpoint, mProvider));
    EXPECT_EQ(dimmerSwitch.GetEndpointId(), kSwitchEndpoint);

    ReadOnlyBufferBuilder<DataModel::DeviceTypeEntry> deviceTypesBuilder;
    EXPECT_SUCCESS(dimmerSwitch.DeviceTypes(deviceTypesBuilder));
    auto deviceTypes = deviceTypesBuilder.TakeBuffer();
    ASSERT_EQ(deviceTypes.size(), 1U);
    EXPECT_EQ(deviceTypes[0], Device::Type::kDimmerSwitch);

    ReadOnlyBufferBuilder<ClusterId> clientClustersBuilder;
    EXPECT_SUCCESS(dimmerSwitch.ClientClusters(clientClustersBuilder));
    auto clientClusters = clientClustersBuilder.TakeBuffer();
    ASSERT_EQ(clientClusters.size(), 3U);
    EXPECT_EQ(clientClusters[0], OnOff::Id);
    EXPECT_EQ(clientClusters[1], Identify::Id);
    EXPECT_EQ(clientClusters[2], LevelControl::Id);

    dimmerSwitch.Unregister(mProvider);
}

TEST_F(TestDimmerSwitch, SendsWithoutBindingSucceed)
{
    DimmerSwitch dimmerSwitch(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(dimmerSwitch.Register(kSwitchEndpoint, mProvider));

    // With no binding configured there is nothing to send: every dispatch is a successful no-op.
    EXPECT_SUCCESS(dimmerSwitch.SendMoveToLevel(128, DataModel::NullNullable));
    EXPECT_SUCCESS(dimmerSwitch.SendMove(LevelControl::MoveModeEnum::kUp, DataModel::MakeNullable(static_cast<uint8_t>(10))));
    EXPECT_SUCCESS(dimmerSwitch.SendStep(LevelControl::StepModeEnum::kDown, 16, DataModel::MakeNullable(static_cast<uint16_t>(5))));
    EXPECT_SUCCESS(dimmerSwitch.SendStop());

    dimmerSwitch.Unregister(mProvider);
}

TEST_F(TestDimmerSwitch, SendsDispatchToGroupBindings)
{
    DimmerSwitch dimmerSwitch(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(dimmerSwitch.Register(kSwitchEndpoint, mProvider));

    // No group keys are provisioned, so the group sends themselves fail and are only logged.
    AddGroupBinding(LevelControl::Id);

    EXPECT_SUCCESS(dimmerSwitch.SendMoveToLevel(128, DataModel::NullNullable));
    EXPECT_SUCCESS(dimmerSwitch.SendMove(LevelControl::MoveModeEnum::kUp, DataModel::MakeNullable(static_cast<uint8_t>(10))));
    EXPECT_SUCCESS(dimmerSwitch.SendStep(LevelControl::StepModeEnum::kDown, 16, DataModel::MakeNullable(static_cast<uint16_t>(5))));
    EXPECT_SUCCESS(dimmerSwitch.SendStop());

    dimmerSwitch.Unregister(mProvider);
}

TEST_F(TestDimmerSwitch, SendsFailWhenBindingHandlerIsNotInitialized)
{
    BindingHandler uninitializedHandler;
    DimmerSwitch dimmerSwitch(MakeConfig(uninitializedHandler));
    ASSERT_SUCCESS(dimmerSwitch.Register(kSwitchEndpoint, mProvider));

    EXPECT_EQ(dimmerSwitch.SendMoveToLevel(128, DataModel::NullNullable), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(dimmerSwitch.SendMove(LevelControl::MoveModeEnum::kUp, DataModel::MakeNullable(static_cast<uint8_t>(10))),
              CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(dimmerSwitch.SendStep(LevelControl::StepModeEnum::kDown, 16, DataModel::MakeNullable(static_cast<uint16_t>(5))),
              CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(dimmerSwitch.SendStop(), CHIP_ERROR_INCORRECT_STATE);

    dimmerSwitch.Unregister(mProvider);
}

TEST_F(TestDimmerSwitch, SendsOnOffLightSwitchCommands)
{
    DimmerSwitch dimmerSwitch(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(dimmerSwitch.Register(kSwitchEndpoint, mProvider));
    AddGroupBinding(OnOff::Id);
    AddGroupBinding(Identify::Id);

    EXPECT_SUCCESS(dimmerSwitch.SendOn());
    EXPECT_SUCCESS(dimmerSwitch.SendOff());
    EXPECT_SUCCESS(dimmerSwitch.SendToggle());
    EXPECT_SUCCESS(dimmerSwitch.SendIdentify(10));
    EXPECT_SUCCESS(dimmerSwitch.SendTriggerEffect(Identify::EffectIdentifierEnum::kBlink, Identify::EffectVariantEnum::kDefault));

    dimmerSwitch.Unregister(mProvider);
}

} // namespace
