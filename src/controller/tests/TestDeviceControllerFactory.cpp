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

#include <tuple>
#include <type_traits>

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

    // Finds the UDP transports that can send to an IPv6 peer, so the test does not depend on the transport order in
    // DeviceTransportMgr.
    static void ExpectUdpSizeLimitEnforced(bool expected)
    {
        const auto ipv6Peer   = Transport::PeerAddress::UDP(Inet::IPAddress::Loopback(Inet::IPAddressType::kIPv6));
        size_t ipv6Transports = 0;
        auto checkTransport   = [&](auto & transport) {
            if constexpr (std::is_same_v<std::decay_t<decltype(transport)>, Transport::UDP>)
            {
                if (transport.CanSendToPeer(ipv6Peer))
                {
                    ipv6Transports++;
                    EXPECT_EQ(transport.IsMessageSizeLimitEnforced(), expected);
                }
            }
        };
        std::apply([&](auto &... transports) { (checkTransport(transports), ...); },
                   DeviceControllerFactory::GetInstance().GetSystemState()->TransportMgr()->GetTransport().GetTransports());
        EXPECT_GT(ipv6Transports, 0u);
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
    ExpectUdpSizeLimitEnforced(false);
}

TEST_F(TestDeviceControllerFactory, UdpSizeLimitOptInKeptWhenSystemStateIsRecreated)
{
    FactoryInitParams params;
    params.enforceUdpSizeLimit = true;
    ASSERT_SUCCESS(InitFactory(params));
    ExpectUdpSizeLimitEnforced(true);

    auto & factory = DeviceControllerFactory::GetInstance();
    factory.RetainSystemState();
    ASSERT_TRUE(factory.ReleaseSystemState());
    ASSERT_TRUE(factory.GetSystemState()->IsShutDown());

    ASSERT_SUCCESS(factory.EnsureAndRetainSystemState());
    EXPECT_FALSE(factory.GetSystemState()->IsShutDown());
    ExpectUdpSizeLimitEnforced(true);
    EXPECT_TRUE(factory.ReleaseSystemState());
}

} // namespace
