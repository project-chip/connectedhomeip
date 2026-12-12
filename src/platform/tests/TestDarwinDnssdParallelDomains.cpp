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

// A browse or resolve with no domain queries local. and default.service.arpa. in parallel on one connection.
// These tests deliver one domain's NoSuchName answer while the other query is still running.

#include <lib/support/CHIPMem.h>
#include <lib/support/CHIPMemString.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/Darwin/dnssd/DnssdImpl.h>
#include <pw_unit_test/framework.h>

#include <string>
#include <vector>

using namespace chip;
using namespace chip::Dnssd;

namespace {

constexpr char kHostname[] = "0A1B2C3D4E5F.local.";
constexpr uint16_t kPort   = 5540;
constexpr uint8_t kTxt[]   = { 3, 'T', '=', '1' };

struct ResolveOutcome
{
    CHIP_ERROR error;
    size_t addressCount;
};

void OnResolved(void * context, DnssdService * service, const Span<Inet::IPAddress> & addresses, CHIP_ERROR error)
{
    static_cast<std::vector<ResolveOutcome> *>(context)->push_back({ error, addresses.size() });
}

struct BrowseOutcome
{
    CHIP_ERROR error;
    size_t serviceCount;
};

void OnBrowsed(void * context, DnssdService * services, size_t servicesSize, bool finalBrowse, CHIP_ERROR error)
{
    static_cast<std::vector<BrowseOutcome> *>(context)->push_back({ error, servicesSize });
}

class TestDarwinDnssdParallelDomains : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR);
        ASSERT_EQ(DeviceLayer::PlatformMgr().InitChipStack(), CHIP_NO_ERROR);
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::PlatformMgr().Shutdown();
        Platform::MemoryShutdown();
    }
};

TEST_F(TestDarwinDnssdParallelDomains, ResolveKeepsWaitingForLocalAfterNoSuchNameFromTheOtherDomain)
{
    static unsigned sResolveCount = 0;
    std::string instanceName      = "parallel-domains-" + std::to_string(++sResolveCount);
    std::string fullName          = instanceName + "._matter._tcp.local.";
    std::vector<ResolveOutcome> outcomes;

    DnssdService service = {};
    Platform::CopyString(service.mName, instanceName.c_str());
    Platform::CopyString(service.mType, "_matter");
    service.mProtocol    = DnssdServiceProtocol::kDnssdProtocolTcp;
    service.mAddressType = Inet::IPAddressType::kAny;
    ASSERT_EQ(ChipDnssdResolve(&service, Inet::InterfaceId::Null(), OnResolved, &outcomes), CHIP_NO_ERROR);

    auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str());
    ASSERT_NE(resolve, nullptr);

    // default.service.arpa. has no such instance, and that answer ends its batch.
    OnResolve(nullptr, 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0, 0, nullptr,
              &resolve->resolveContextWithNonSRPType);

    EXPECT_TRUE(outcomes.empty());
    EXPECT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), resolve);

    // The local. resolve then finds the instance.
    if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) == resolve)
    {
        OnResolve(nullptr, 0, kDNSServiceInterfaceIndexLocalOnly, kDNSServiceErr_NoError, fullName.c_str(), kHostname, htons(kPort),
                  sizeof(kTxt), kTxt, &resolve->resolveContextWithNonSRPType);
        EXPECT_TRUE(resolve->HasInterface());
    }

    ChipDnssdResolveNoLongerNeeded(instanceName.c_str());
}

TEST_F(TestDarwinDnssdParallelDomains, ResolveFailsWhenEveryDomainHasNoSuchName)
{
    static unsigned sResolveCount = 0;
    std::string instanceName      = "no-such-name-" + std::to_string(++sResolveCount);
    std::vector<ResolveOutcome> outcomes;

    DnssdService service = {};
    Platform::CopyString(service.mName, instanceName.c_str());
    Platform::CopyString(service.mType, "_matter");
    service.mProtocol    = DnssdServiceProtocol::kDnssdProtocolTcp;
    service.mAddressType = Inet::IPAddressType::kAny;
    ASSERT_EQ(ChipDnssdResolve(&service, Inet::InterfaceId::Null(), OnResolved, &outcomes), CHIP_NO_ERROR);

    auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str());
    ASSERT_NE(resolve, nullptr);

    OnResolve(nullptr, 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0, 0, nullptr,
              &resolve->resolveContextWithNonSRPType);
    if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) == resolve)
    {
        OnResolve(nullptr, 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0, 0, nullptr,
                  &resolve->resolveContextWithNonSRPType);
    }

    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_NE(outcomes[0].error, CHIP_NO_ERROR);
    EXPECT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), nullptr);
}

TEST_F(TestDarwinDnssdParallelDomains, BrowseKeepsBrowsingLocalAfterNoSuchNameFromTheOtherDomain)
{
    std::vector<BrowseOutcome> outcomes;
    intptr_t browseIdentifier = 0;
    ASSERT_EQ(ChipDnssdBrowse("_matterc", DnssdServiceProtocol::kDnssdProtocolUdp, Inet::IPAddressType::kAny,
                              Inet::InterfaceId::Null(), OnBrowsed, &outcomes, &browseIdentifier),
              CHIP_NO_ERROR);
    auto * browse = reinterpret_cast<GenericContext *>(browseIdentifier);
    ASSERT_EQ(MdnsContexts::GetInstance().Has(browse), CHIP_NO_ERROR);

    // default.service.arpa. has no such service type.
    OnBrowse(nullptr, 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, nullptr, browse);

    EXPECT_TRUE(outcomes.empty());
    EXPECT_EQ(MdnsContexts::GetInstance().Has(browse), CHIP_NO_ERROR);

    // The local. browse then finds a service.
    if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
    {
        OnBrowse(nullptr, kDNSServiceFlagsAdd, kDNSServiceInterfaceIndexLocalOnly, kDNSServiceErr_NoError, "0123456789ABCDEF",
                 "_matterc._udp.", "local.", browse);
        ASSERT_EQ(outcomes.size(), 1u);
        EXPECT_EQ(outcomes[0].error, CHIP_NO_ERROR);
        EXPECT_EQ(outcomes[0].serviceCount, 1u);
        EXPECT_EQ(ChipDnssdStopBrowse(browseIdentifier), CHIP_NO_ERROR);
    }
}

} // namespace
