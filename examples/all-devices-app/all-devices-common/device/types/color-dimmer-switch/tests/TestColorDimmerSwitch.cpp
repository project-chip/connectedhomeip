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

#include <device/types/color-dimmer-switch/ColorDimmerSwitch.h>
#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <binding-handler/BindingHandler.h>
#include <clusters/ColorControl/Ids.h>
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
 * ColorDimmerSwitch fixture with a BindingHandler initialized on a real Binding::Manager, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestColorDimmerSwitch : public chip::Testing::LoopbackMessagingContext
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
    ColorDimmerSwitch::Config MakeConfig(BindingHandler & bindingHandler)
    {
        return ColorDimmerSwitch::Config{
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

TEST_F(TestColorDimmerSwitch, UnregisteredSendsFail)
{
    ColorDimmerSwitch colorDimmerSwitch(MakeConfig(mBindingHandler));

    // Prior to registration there is no endpoint to send from, even though the binding handler is initialized.
    EXPECT_EQ(colorDimmerSwitch.SendMoveToHueAndSaturation(120, 200, 10), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(colorDimmerSwitch.SendMoveToColor(0x4000, 0x5000, 10), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(colorDimmerSwitch.SendMoveToColorTemperature(250, 10), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(colorDimmerSwitch.SendStopMoveStep(), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestColorDimmerSwitch, RegistrationExposesDeviceTypeAndClientClusters)
{
    ColorDimmerSwitch colorDimmerSwitch(MakeConfig(mBindingHandler));

    ASSERT_SUCCESS(colorDimmerSwitch.Register(kSwitchEndpoint, mProvider));
    EXPECT_EQ(colorDimmerSwitch.GetEndpointId(), kSwitchEndpoint);

    ReadOnlyBufferBuilder<DataModel::DeviceTypeEntry> deviceTypesBuilder;
    EXPECT_SUCCESS(colorDimmerSwitch.DeviceTypes(deviceTypesBuilder));
    auto deviceTypes = deviceTypesBuilder.TakeBuffer();
    ASSERT_EQ(deviceTypes.size(), 1U);
    EXPECT_EQ(deviceTypes[0], Device::Type::kColorDimmerSwitch);

    ReadOnlyBufferBuilder<ClusterId> clientClustersBuilder;
    EXPECT_SUCCESS(colorDimmerSwitch.ClientClusters(clientClustersBuilder));
    auto clientClusters = clientClustersBuilder.TakeBuffer();
    ASSERT_EQ(clientClusters.size(), 4U);
    EXPECT_EQ(clientClusters[0], OnOff::Id);
    EXPECT_EQ(clientClusters[1], Identify::Id);
    EXPECT_EQ(clientClusters[2], LevelControl::Id);
    EXPECT_EQ(clientClusters[3], ColorControl::Id);

    colorDimmerSwitch.Unregister(mProvider);
}

TEST_F(TestColorDimmerSwitch, SendsWithoutBindingSucceed)
{
    ColorDimmerSwitch colorDimmerSwitch(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(colorDimmerSwitch.Register(kSwitchEndpoint, mProvider));

    // With no binding configured there is nothing to send: every dispatch is a successful no-op.
    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToHueAndSaturation(120, 200, 10));
    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToColor(0x4000, 0x5000, 10));
    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToColorTemperature(250, 10));
    EXPECT_SUCCESS(colorDimmerSwitch.SendStopMoveStep());

    colorDimmerSwitch.Unregister(mProvider);
}

TEST_F(TestColorDimmerSwitch, SendsDispatchToGroupBindings)
{
    ColorDimmerSwitch colorDimmerSwitch(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(colorDimmerSwitch.Register(kSwitchEndpoint, mProvider));

    // No group keys are provisioned, so the group sends themselves fail and are only logged.
    AddGroupBinding(ColorControl::Id);

    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToHueAndSaturation(120, 200, 10));
    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToColor(0x4000, 0x5000, 10));
    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToColorTemperature(250, 10));
    EXPECT_SUCCESS(colorDimmerSwitch.SendStopMoveStep());

    colorDimmerSwitch.Unregister(mProvider);
}

TEST_F(TestColorDimmerSwitch, SendsFailWhenBindingHandlerIsNotInitialized)
{
    BindingHandler uninitializedHandler;
    ColorDimmerSwitch colorDimmerSwitch(MakeConfig(uninitializedHandler));
    ASSERT_SUCCESS(colorDimmerSwitch.Register(kSwitchEndpoint, mProvider));

    EXPECT_EQ(colorDimmerSwitch.SendMoveToHueAndSaturation(120, 200, 10), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(colorDimmerSwitch.SendMoveToColor(0x4000, 0x5000, 10), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(colorDimmerSwitch.SendMoveToColorTemperature(250, 10), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(colorDimmerSwitch.SendStopMoveStep(), CHIP_ERROR_INCORRECT_STATE);

    colorDimmerSwitch.Unregister(mProvider);
}

TEST_F(TestColorDimmerSwitch, SendsDimmerSwitchCommands)
{
    ColorDimmerSwitch colorDimmerSwitch(MakeConfig(mBindingHandler));
    ASSERT_SUCCESS(colorDimmerSwitch.Register(kSwitchEndpoint, mProvider));
    AddGroupBinding(OnOff::Id);
    AddGroupBinding(LevelControl::Id);

    EXPECT_SUCCESS(colorDimmerSwitch.SendToggle());
    EXPECT_SUCCESS(colorDimmerSwitch.SendMoveToLevel(128, DataModel::NullNullable));
    EXPECT_SUCCESS(colorDimmerSwitch.SendMove(LevelControl::MoveModeEnum::kUp, DataModel::MakeNullable(static_cast<uint8_t>(10))));
    EXPECT_SUCCESS(
        colorDimmerSwitch.SendStep(LevelControl::StepModeEnum::kDown, 16, DataModel::MakeNullable(static_cast<uint16_t>(5))));
    EXPECT_SUCCESS(colorDimmerSwitch.SendStop());

    colorDimmerSwitch.Unregister(mProvider);
}

} // namespace
