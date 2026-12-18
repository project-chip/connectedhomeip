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
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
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

// Browse and Resolve start their local. query first and their default.service.arpa. query second.
constexpr size_t kLocalQuery = 0;
constexpr size_t kSRPQuery   = 1;

DNSServiceRef BrowseRef(GenericContext * browse, size_t query)
{
    return static_cast<BrowseHandler *>(browse)->domainBrowses.RefAt(query);
}

DNSServiceRef ResolveRef(ResolveContext * resolve, size_t query)
{
    return resolve->domainResolves.RefAt(query);
}

class TestDarwinDnssdParallelDomains : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(Platform::MemoryInit());
        ASSERT_SUCCESS(DeviceLayer::PlatformMgr().InitChipStack());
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
    ASSERT_SUCCESS(ChipDnssdResolve(&service, Inet::InterfaceId::Null(), OnResolved, &outcomes));
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopResolve = ScopeExit([&] {
        if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) != nullptr)
        {
            ChipDnssdResolveNoLongerNeeded(instanceName.c_str());
        }
    });

    auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str());
    ASSERT_NE(resolve, nullptr);

    // default.service.arpa. has no such instance, and that answer ends its batch.
    OnResolve(ResolveRef(resolve, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0, 0,
              nullptr, &resolve->resolveContextWithNonSRPType);

    EXPECT_TRUE(outcomes.empty());
    EXPECT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), resolve);

    // The local. resolve then finds the instance.
    if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) == resolve)
    {
        OnResolve(ResolveRef(resolve, kLocalQuery), 0, kDNSServiceInterfaceIndexLocalOnly, kDNSServiceErr_NoError, fullName.c_str(),
                  kHostname, htons(kPort), sizeof(kTxt), kTxt, &resolve->resolveContextWithNonSRPType);
        // OnResolve can reach GetAddrInfo, which finalizes and deletes the context if it fails.
        ASSERT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), resolve);
        EXPECT_TRUE(resolve->HasInterface());
    }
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
    ASSERT_SUCCESS(ChipDnssdResolve(&service, Inet::InterfaceId::Null(), OnResolved, &outcomes));
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopResolve = ScopeExit([&] {
        if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) != nullptr)
        {
            ChipDnssdResolveNoLongerNeeded(instanceName.c_str());
        }
    });

    auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str());
    ASSERT_NE(resolve, nullptr);

    OnResolve(ResolveRef(resolve, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0, 0,
              nullptr, &resolve->resolveContextWithNonSRPType);
    if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) == resolve)
    {
        OnResolve(ResolveRef(resolve, kLocalQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0,
                  0, nullptr, &resolve->resolveContextWithNonSRPType);
    }

    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_NE(outcomes[0].error, CHIP_NO_ERROR);
    EXPECT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), nullptr);
}

TEST_F(TestDarwinDnssdParallelDomains, BrowseKeepsBrowsingLocalAfterNoSuchNameFromTheOtherDomain)
{
    std::vector<BrowseOutcome> outcomes;
    intptr_t browseIdentifier = 0;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matterc", DnssdServiceProtocol::kDnssdProtocolUdp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsed, &outcomes, &browseIdentifier));
    auto * browse = reinterpret_cast<GenericContext *>(browseIdentifier);
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopBrowse = ScopeExit([&] {
        if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
        {
            EXPECT_SUCCESS(ChipDnssdStopBrowse(browseIdentifier));
        }
    });
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    // default.service.arpa. has no such service type.
    OnBrowse(BrowseRef(browse, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, nullptr,
             browse);

    EXPECT_TRUE(outcomes.empty());
    EXPECT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    // The local. browse then finds a service.
    if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
    {
        OnBrowse(BrowseRef(browse, kLocalQuery), kDNSServiceFlagsAdd, kDNSServiceInterfaceIndexLocalOnly, kDNSServiceErr_NoError,
                 "0123456789ABCDEF", "_matterc._udp.", "local.", browse);
        ASSERT_EQ(outcomes.size(), 1u);
        EXPECT_SUCCESS(outcomes[0].error);
        EXPECT_EQ(outcomes[0].serviceCount, 1u);
    }
}

TEST_F(TestDarwinDnssdParallelDomains, BrowseDeliversLocalServicesWhenNoSuchNameFromTheOtherDomainEndsTheBatch)
{
    std::vector<BrowseOutcome> outcomes;
    intptr_t browseIdentifier = 0;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matterc", DnssdServiceProtocol::kDnssdProtocolUdp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsed, &outcomes, &browseIdentifier));
    auto * browse = reinterpret_cast<GenericContext *>(browseIdentifier);
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopBrowse = ScopeExit([&] {
        if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
        {
            EXPECT_SUCCESS(ChipDnssdStopBrowse(browseIdentifier));
        }
    });
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    // The local. browse finds a service, with more answers still to come in this batch.
    OnBrowse(BrowseRef(browse, kLocalQuery), kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing, kDNSServiceInterfaceIndexLocalOnly,
             kDNSServiceErr_NoError, "0123456789ABCDEF", "_matterc._udp.", "local.", browse);
    EXPECT_TRUE(outcomes.empty());

    // The batch ends with default.service.arpa.'s answer that it has no such service type.
    OnBrowse(BrowseRef(browse, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, nullptr,
             browse);

    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_SUCCESS(outcomes[0].error);
    EXPECT_EQ(outcomes[0].serviceCount, 1u);
    EXPECT_SUCCESS(MdnsContexts::GetInstance().Has(browse));
}

TEST_F(TestDarwinDnssdParallelDomains, BrowseFailsWhenEveryDomainHasNoSuchName)
{
    std::vector<BrowseOutcome> outcomes;
    intptr_t browseIdentifier = 0;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matterc", DnssdServiceProtocol::kDnssdProtocolUdp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsed, &outcomes, &browseIdentifier));
    auto * browse = reinterpret_cast<GenericContext *>(browseIdentifier);
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopBrowse = ScopeExit([&] {
        if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
        {
            EXPECT_SUCCESS(ChipDnssdStopBrowse(browseIdentifier));
        }
    });
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    OnBrowse(BrowseRef(browse, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, nullptr,
             browse);
    if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
    {
        OnBrowse(BrowseRef(browse, kLocalQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr,
                 nullptr, browse);
    }

    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_NE(outcomes[0].error, CHIP_NO_ERROR);
    EXPECT_EQ(MdnsContexts::GetInstance().Has(browse), CHIP_ERROR_KEY_NOT_FOUND);
}

TEST_F(TestDarwinDnssdParallelDomains, BrowseKeepsBrowsingLocalAfterRepeatedNoSuchNameFromTheOtherDomain)
{
    std::vector<BrowseOutcome> outcomes;
    intptr_t browseIdentifier = 0;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matterc", DnssdServiceProtocol::kDnssdProtocolUdp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsed, &outcomes, &browseIdentifier));
    auto * browse = reinterpret_cast<GenericContext *>(browseIdentifier);
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopBrowse = ScopeExit([&] {
        if (MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR)
        {
            EXPECT_SUCCESS(ChipDnssdStopBrowse(browseIdentifier));
        }
    });
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    // default.service.arpa. answers NoSuchName again, for example on another interface.
    for (int i = 0; i < 3 && MdnsContexts::GetInstance().Has(browse) == CHIP_NO_ERROR; i++)
    {
        OnBrowse(BrowseRef(browse, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr,
                 nullptr, browse);
    }

    EXPECT_TRUE(outcomes.empty());
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    OnBrowse(BrowseRef(browse, kLocalQuery), kDNSServiceFlagsAdd, kDNSServiceInterfaceIndexLocalOnly, kDNSServiceErr_NoError,
             "0123456789ABCDEF", "_matterc._udp.", "local.", browse);
    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_SUCCESS(outcomes[0].error);
    EXPECT_EQ(outcomes[0].serviceCount, 1u);
}

TEST_F(TestDarwinDnssdParallelDomains, ResolveKeepsWaitingForLocalAfterRepeatedNoSuchNameFromTheOtherDomain)
{
    static unsigned sResolveCount = 0;
    std::string instanceName      = "repeated-no-such-name-" + std::to_string(++sResolveCount);
    std::string fullName          = instanceName + "._matter._tcp.local.";
    std::vector<ResolveOutcome> outcomes;

    DnssdService service = {};
    Platform::CopyString(service.mName, instanceName.c_str());
    Platform::CopyString(service.mType, "_matter");
    service.mProtocol    = DnssdServiceProtocol::kDnssdProtocolTcp;
    service.mAddressType = Inet::IPAddressType::kAny;
    ASSERT_SUCCESS(ChipDnssdResolve(&service, Inet::InterfaceId::Null(), OnResolved, &outcomes));
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopResolve = ScopeExit([&] {
        if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) != nullptr)
        {
            ChipDnssdResolveNoLongerNeeded(instanceName.c_str());
        }
    });

    auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str());
    ASSERT_NE(resolve, nullptr);

    for (int i = 0; i < 3 && MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) == resolve; i++)
    {
        OnResolve(ResolveRef(resolve, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0,
                  0, nullptr, &resolve->resolveContextWithNonSRPType);
    }

    EXPECT_TRUE(outcomes.empty());
    ASSERT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), resolve);

    OnResolve(ResolveRef(resolve, kLocalQuery), 0, kDNSServiceInterfaceIndexLocalOnly, kDNSServiceErr_NoError, fullName.c_str(),
              kHostname, htons(kPort), sizeof(kTxt), kTxt, &resolve->resolveContextWithNonSRPType);
    // OnResolve can reach GetAddrInfo, which finalizes and deletes the context if it fails.
    ASSERT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), resolve);
    EXPECT_TRUE(resolve->HasInterface());
}

TEST_F(TestDarwinDnssdParallelDomains, ResolveLooksUpAddressesWhenNoSuchNameFromTheOtherDomainEndsTheBatch)
{
    static unsigned sResolveCount = 0;
    std::string instanceName      = "batch-end-" + std::to_string(++sResolveCount);
    std::string fullName          = instanceName + "._matter._tcp.local.";
    std::vector<ResolveOutcome> outcomes;

    DnssdService service = {};
    Platform::CopyString(service.mName, instanceName.c_str());
    Platform::CopyString(service.mType, "_matter");
    service.mProtocol    = DnssdServiceProtocol::kDnssdProtocolTcp;
    service.mAddressType = Inet::IPAddressType::kAny;
    ASSERT_SUCCESS(ChipDnssdResolve(&service, Inet::InterfaceId::Null(), OnResolved, &outcomes));
    // Runs before outcomes goes away, whichever assertion returns first, and allows for a context already finalized.
    auto stopResolve = ScopeExit([&] {
        if (MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()) != nullptr)
        {
            ChipDnssdResolveNoLongerNeeded(instanceName.c_str());
        }
    });

    auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str());
    ASSERT_NE(resolve, nullptr);

    // The local. resolve finds the instance, with more answers still to come in this batch.
    OnResolve(ResolveRef(resolve, kLocalQuery), kDNSServiceFlagsMoreComing, kDNSServiceInterfaceIndexLocalOnly,
              kDNSServiceErr_NoError, fullName.c_str(), kHostname, htons(kPort), sizeof(kTxt), kTxt,
              &resolve->resolveContextWithNonSRPType);
    ASSERT_EQ(resolve->interfaces.size(), 1u);
    EXPECT_FALSE(resolve->interfaces.begin()->second.isDNSLookUpRequested);

    // The batch ends with default.service.arpa.'s answer that it has no such instance.
    OnResolve(ResolveRef(resolve, kSRPQuery), 0, kDNSServiceInterfaceIndexAny, kDNSServiceErr_NoSuchName, nullptr, nullptr, 0, 0,
              nullptr, &resolve->resolveContextWithNonSRPType);

    // GetAddrInfo finalizes and deletes the context if it fails.
    ASSERT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(instanceName.c_str()), resolve);
    EXPECT_TRUE(outcomes.empty());
    EXPECT_TRUE(resolve->interfaces.begin()->second.isDNSLookUpRequested);
}

} // namespace
