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

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/clusters/bindings/BindingManager.h>
#include <credentials/GroupDataProviderImpl.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <pw_unit_test/framework.h>

#include <cstdlib>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

class TestBindingManagerSingletonExit : public chip::Testing::LoopbackMessagingContext
{
public:
    void SetUp() override
    {
        LoopbackMessagingContext::SetUp();
        VerifyOrReturn(!HasFailure());
        CASESessionManagerConfig config;
        config.sessionInitParams.sessionManager    = &GetSecureSessionManager();
        config.sessionInitParams.exchangeMgr       = &GetExchangeManager();
        config.sessionInitParams.fabricTable       = &GetFabricTable();
        config.sessionInitParams.groupDataProvider = &mGroupDataProvider;
        config.clientPool                          = &mCASEClientPool;
        config.sessionSetupPool                    = &mSessionSetupPool;
        ASSERT_SUCCESS(mCASESessionManager.Init(&GetSystemLayer(), config));
    }

    void TearDown() override
    {
        mCASESessionManager.Shutdown();
        LoopbackMessagingContext::TearDown();
    }

protected:
    TestPersistentStorageDelegate mStorage;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<1> mCASEClientPool;
    OperationalSessionSetupPool<1> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
};

TEST_F(TestBindingManagerSingletonExit, SurvivesDependencyTeardown)
{
    constexpr FabricIndex kUnknownFabric = 200;
    constexpr EndpointId kLocalEndpoint  = 1;
    constexpr ClusterId kCluster         = 6;
    auto & manager                       = Binding::Manager::GetInstance();
    ASSERT_EQ(manager.GetBindingTable().Size(), 0u);
    ASSERT_SUCCESS(manager.Init({ &GetFabricTable(), &mCASESessionManager, &mStorage, false }));
    manager.RegisterBoundDeviceChangedHandler([](const Binding::TableEntry &, OperationalDeviceProxy *, void *) {});
    // This executable leaves a notification queued through process exit; cleanup must not run after fixture teardown.
    manager.RegisterBoundDeviceContextReleaseHandler([](void *) { std::abort(); });
    ASSERT_SUCCESS(
        manager.GetBindingTable().Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kCluster)));
    ASSERT_SUCCESS(manager.NotifyBoundClusterChanged(kLocalEndpoint, kCluster, nullptr));
}

} // namespace
