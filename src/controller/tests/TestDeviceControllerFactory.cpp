/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *    All rights reserved.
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

#include <pw_unit_test/framework.h>

#include <controller/CHIPDeviceControllerFactory.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <crypto/DefaultSessionKeystore.h>
#include <data-model-providers/codegen/Instance.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

using namespace chip;
using namespace chip::Controller;

namespace {

class TestDeviceControllerFactory : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override
    {
        ASSERT_SUCCESS(mOpCertStore.Init(&mStorage));
        mGroups.SetStorageDelegate(&mStorage);
        mGroups.SetSessionKeystore(&mKeystore);
        ASSERT_SUCCESS(mGroups.Init());
    }

    void TearDown() override
    {
        DeviceControllerFactory::GetInstance().Shutdown();
        mGroups.Finish();
    }

    CHIP_ERROR InitFactory(FactoryInitParams params)
    {
        params.fabricIndependentStorage = &mStorage;
        params.opCertStore              = &mOpCertStore;
        params.sessionKeystore          = &mKeystore;
        params.groupDataProvider        = &mGroups;
        params.dataModelProvider        = app::CodegenDataModelProviderInstance(&mStorage);
        return DeviceControllerFactory::GetInstance().Init(params);
    }

    // Returns whether the IPv6 transport enforces the size limit. Also checks that the IPv4 transport, if
    // bound, has the same setting (it stays unbound on IPv6-only hosts).
    static bool UdpSizeLimitEnforced()
    {
        auto & transports = DeviceControllerFactory::GetInstance().GetSystemState()->TransportMgr()->GetTransport();
        bool enforced     = transports.GetImplAtIndex<0>().IsMessageSizeLimitEnforced();
#if INET_CONFIG_ENABLE_IPV4
        if (transports.GetImplAtIndex<1>().GetBoundPort() != 0)
        {
            EXPECT_EQ(transports.GetImplAtIndex<1>().IsMessageSizeLimitEnforced(), enforced);
        }
#endif
        return enforced;
    }

private:
    TestPersistentStorageDelegate mStorage;
    Credentials::PersistentStorageOpCertStore mOpCertStore;
    Crypto::DefaultSessionKeystore mKeystore;
    Credentials::GroupDataProviderImpl mGroups;
};

TEST_F(TestDeviceControllerFactory, UdpSizeLimitNotEnforcedByDefault)
{
    ASSERT_SUCCESS(InitFactory(FactoryInitParams()));
    EXPECT_FALSE(UdpSizeLimitEnforced());
}

TEST_F(TestDeviceControllerFactory, UdpSizeLimitOptInKeptWhenSystemStateIsRecreated)
{
    FactoryInitParams params;
    params.enforceUdpSizeLimit = true;
    ASSERT_SUCCESS(InitFactory(params));
    EXPECT_TRUE(UdpSizeLimitEnforced());

    auto & factory = DeviceControllerFactory::GetInstance();
    factory.RetainSystemState();
    ASSERT_TRUE(factory.ReleaseSystemState());
    ASSERT_TRUE(factory.GetSystemState()->IsShutDown());

    ASSERT_SUCCESS(factory.EnsureAndRetainSystemState());
    EXPECT_FALSE(factory.GetSystemState()->IsShutDown());
    EXPECT_TRUE(UdpSizeLimitEnforced());
    EXPECT_TRUE(factory.ReleaseSystemState());
}

} // namespace
