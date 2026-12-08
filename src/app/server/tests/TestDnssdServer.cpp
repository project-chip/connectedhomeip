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

#include <app/server-cluster/testing/FabricTestFixture.h>
#include <app/server/Dnssd.h>
#include <lib/dnssd/Advertiser.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/CommissionableDataProvider.h>
#include <platform/TestOnlyCommissionableDataProvider.h>

#include <optional>

namespace chip {
namespace app {

class DnssdServerTestAccess
{
public:
    static CHIP_ERROR AdvertiseCommissionableNode(DnssdServer & server, Dnssd::CommissioningMode mode)
    {
        return server.AdvertiseCommissionableNode(mode);
    }

    static CHIP_ERROR AdvertiseCommissioner(DnssdServer & server) { return server.AdvertiseCommissioner(); }
};

namespace {

class RecordingServiceAdvertiser : public Dnssd::ServiceAdvertiser
{
public:
    CHIP_ERROR Init(Inet::EndPointManager<Inet::UDPEndPoint> *) override { return CHIP_NO_ERROR; }
    bool IsInitialized() override { return true; }
    void Shutdown() override {}
    CHIP_ERROR RemoveServices() override { return CHIP_NO_ERROR; }
    CHIP_ERROR FinalizeServiceUpdate() override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetCommissionableInstanceName(char * instanceName, size_t maxLength) const override
    {
        if (maxLength < 2)
        {
            return CHIP_ERROR_BUFFER_TOO_SMALL;
        }
        instanceName[0] = 'A';
        instanceName[1] = '\0';
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR UpdateCommissionableInstanceName() override { return CHIP_NO_ERROR; }

    CHIP_ERROR Advertise(const Dnssd::OperationalAdvertisingParameters & params) override
    {
        mLastOperationalIPv4Enabled = params.IsIPv4Enabled();
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR Advertise(const Dnssd::CommissionAdvertisingParameters & params) override
    {
        if (params.GetCommissionAdvertiseMode() == Dnssd::CommssionAdvertiseMode::kCommissionableNode)
        {
            mLastCommissionableIPv4Enabled = params.IsIPv4Enabled();
        }
        else
        {
            mLastCommissionerIPv4Enabled = params.IsIPv4Enabled();
        }
        return CHIP_NO_ERROR;
    }

    void Reset()
    {
        mLastOperationalIPv4Enabled.reset();
        mLastCommissionableIPv4Enabled.reset();
        mLastCommissionerIPv4Enabled.reset();
    }

    std::optional<bool> mLastOperationalIPv4Enabled;
    std::optional<bool> mLastCommissionableIPv4Enabled;
    std::optional<bool> mLastCommissionerIPv4Enabled;
};

class TestDnssdServer : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(Platform::MemoryInit());
        ASSERT_SUCCESS(DeviceLayer::PlatformMgr().InitChipStack());
        DeviceLayer::SetCommissionableDataProvider(&sCommissionableDataProvider);
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::PlatformMgr().Shutdown();
        Platform::MemoryShutdown();
    }

private:
    static DeviceLayer::TestOnlyCommissionableDataProvider sCommissionableDataProvider;
};

DeviceLayer::TestOnlyCommissionableDataProvider TestDnssdServer::sCommissionableDataProvider;

TEST_F(TestDnssdServer, IPv4AdvertisingFollowsBoundPortState)
{
    TestPersistentStorageDelegate storage;
    Testing::FabricTestFixture fabricFixture(&storage);
    FabricIndex fabricIndex = kMinValidFabricIndex;
    ASSERT_SUCCESS(fabricFixture.SetUpTestFabric(fabricIndex));
    auto tearDownFabric = ScopeExit([&]() { EXPECT_SUCCESS(fabricFixture.TearDownTestFabric(fabricIndex)); });

    RecordingServiceAdvertiser advertiser;
    auto & previousAdvertiser = Dnssd::ServiceAdvertiser::Instance();
    Dnssd::ServiceAdvertiser::SetInstance(advertiser);
    auto restoreAdvertiser = ScopeExit([&]() { Dnssd::ServiceAdvertiser::SetInstance(previousAdvertiser); });

    DnssdServer & server = DnssdServer::Instance();
    server.SetFabricTable(&fabricFixture.GetFabricTable());
    auto restoreServer = ScopeExit([&]() {
        server.SetSecuredIPv6Port(CHIP_PORT);
#if INET_CONFIG_ENABLE_IPV4
        server.SetSecuredIPv4Port(CHIP_PORT);
#endif
    });

#if INET_CONFIG_ENABLE_IPV4
    // Matching non-zero IPv4 and IPv6 ports enable IPv4 for all advertisement types.
    server.SetSecuredIPv6Port(5540);
    server.SetSecuredIPv4Port(5540);
    advertiser.Reset();
    ASSERT_SUCCESS(server.AdvertiseOperational());
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissionableNode(server, Dnssd::CommissioningMode::kEnabledBasic));
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissioner(server));
    EXPECT_EQ(advertiser.mLastOperationalIPv4Enabled, std::make_optional(true));
    EXPECT_EQ(advertiser.mLastCommissionableIPv4Enabled, std::make_optional(true));
    EXPECT_EQ(advertiser.mLastCommissionerIPv4Enabled, std::make_optional(true));

    // Unbound IPv4 port (0) disables IPv4 across operational, commissionable, and commissioner ads.
    server.SetSecuredIPv6Port(5540);
    server.SetSecuredIPv4Port(0);
    advertiser.Reset();
    ASSERT_SUCCESS(server.AdvertiseOperational());
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissionableNode(server, Dnssd::CommissioningMode::kEnabledBasic));
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissioner(server));
    EXPECT_EQ(advertiser.mLastOperationalIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionableIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionerIPv4Enabled, std::make_optional(false));

    // Mismatched non-zero ephemeral ports disable IPv4 for secured ads, while commissioner UDC keeps IPv4.
    server.SetSecuredIPv6Port(41000);
    server.SetSecuredIPv4Port(41001);
    advertiser.Reset();
    ASSERT_SUCCESS(server.AdvertiseOperational());
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissionableNode(server, Dnssd::CommissioningMode::kEnabledBasic));
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissioner(server));
    EXPECT_EQ(advertiser.mLastOperationalIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionableIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionerIPv4Enabled, std::make_optional(true));

    // Both ports 0 never advertises IPv4.
    server.SetSecuredIPv6Port(0);
    server.SetSecuredIPv4Port(0);
    advertiser.Reset();
    ASSERT_SUCCESS(server.AdvertiseOperational());
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissionableNode(server, Dnssd::CommissioningMode::kEnabledBasic));
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissioner(server));
    EXPECT_EQ(advertiser.mLastOperationalIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionableIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionerIPv4Enabled, std::make_optional(false));
#else
    server.SetSecuredIPv6Port(5540);
    advertiser.Reset();
    ASSERT_SUCCESS(server.AdvertiseOperational());
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissionableNode(server, Dnssd::CommissioningMode::kEnabledBasic));
    ASSERT_SUCCESS(DnssdServerTestAccess::AdvertiseCommissioner(server));
    EXPECT_EQ(advertiser.mLastOperationalIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionableIPv4Enabled, std::make_optional(false));
    EXPECT_EQ(advertiser.mLastCommissionerIPv4Enabled, std::make_optional(false));
#endif // INET_CONFIG_ENABLE_IPV4
}

} // namespace
} // namespace app
} // namespace chip
