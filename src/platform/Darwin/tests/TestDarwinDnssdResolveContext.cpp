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

#include <arpa/inet.h>
#include <netinet/in.h>

#include <memory>

#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/Darwin/dnssd/DnssdImpl.h>
#include <pw_unit_test/framework.h>

using namespace chip;
using namespace chip::Dnssd;

namespace {

constexpr char kInstanceName[]  = "84EE7F2EE1119951-0000000000000001";
constexpr char kFullName[]      = "84EE7F2EE1119951-0000000000000001._matter._tcp.local.";
constexpr char kSrvTarget[]     = "4AFEA7A65BDC4A7C.local.";
constexpr char kLookupAnswer[]  = "4afea7a65bdc4a7c.local.";
constexpr uint32_t kInterfaceId = 7;

void OnResolve(void * context, DnssdService * service, const Span<Inet::IPAddress> & addresses, CHIP_ERROR error) {}

sockaddr_in6 MakeAddress()
{
    sockaddr_in6 address = {};
    address.sin6_len     = sizeof(address);
    address.sin6_family  = AF_INET6;
    inet_pton(AF_INET6, "fd30:a2e2:c58f:0:984f:12cf:c3f3:977a", &address.sin6_addr);
    return address;
}

// DNS names compare without regard to case (RFC 4343), so an address lookup that answers for the SRV
// target in another case is still an answer for that host.
TEST(TestDarwinDnssdResolveContext, AddressForHostInOtherCaseIsKept)
{
    ResolveContext context(nullptr, OnResolve, Inet::IPAddressType::kAny, kInstanceName, nullptr, std::make_shared<uint32_t>(0));
    context.OnNewInterface(kInterfaceId, kFullName, kSrvTarget, htons(5540), 0, nullptr, true);

    InterfaceKey answerKey = { kInterfaceId, kLookupAnswer, true };
    sockaddr_in6 address   = MakeAddress();
    EXPECT_SUCCESS(context.OnNewAddress(answerKey, reinterpret_cast<const sockaddr *>(&address)));

    EXPECT_TRUE(context.HasAddress());
}

TEST(TestDarwinDnssdResolveContext, InterfaceKeysForHostInOtherCaseAreEqual)
{
    InterfaceKey srvKey    = { kInterfaceId, kSrvTarget, true };
    InterfaceKey answerKey = { kInterfaceId, kLookupAnswer, true };

    EXPECT_TRUE(srvKey == answerKey);
    EXPECT_FALSE(srvKey < answerKey);
    EXPECT_FALSE(answerKey < srvKey);
}

TEST(TestDarwinDnssdResolveContext, AddressForOtherHostIsIgnored)
{
    ResolveContext context(nullptr, OnResolve, Inet::IPAddressType::kAny, kInstanceName, nullptr, std::make_shared<uint32_t>(0));
    context.OnNewInterface(kInterfaceId, kFullName, kSrvTarget, htons(5540), 0, nullptr, true);

    InterfaceKey otherKey = { kInterfaceId, "0A1B2C3D4E5F.local.", true };
    sockaddr_in6 address  = MakeAddress();
    EXPECT_SUCCESS(context.OnNewAddress(otherKey, reinterpret_cast<const sockaddr *>(&address)));

    EXPECT_FALSE(context.HasAddress());
}

} // namespace
