/*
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

#include <inet/IPAddress.h>
#include <inet/InetConfig.h>
#include <inet/RouteLookup.h>
#include <lib/dnssd/IPAddressSorter.h>
#include <lib/dnssd/RFC6724IPAddressScorer.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <lib/support/TypeTraits.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

using namespace chip;
using namespace chip::Dnssd::IPAddressSorter;

namespace {

constexpr Score kHasRouteBit = 0x80;

// Reports the given routes, and an unknown route to every other address.
class FixedRoutesScorer : public RFC6724IPAddressScorer
{
public:
    struct Entry
    {
        Inet::IPAddress address;
        Inet::RouteLookupResult route;
    };

    FixedRoutesScorer() = default;
    explicit FixedRoutesScorer(Span<const Entry> routes) : mRoutes(routes) {}

    Inet::RouteLookupResult LookUpRouteTo(const Inet::IPAddress & address, Inet::InterfaceId interfaceId) override
    {
        for (const auto & entry : mRoutes)
        {
            if (entry.address == address)
            {
                return entry.route;
            }
        }
        return Inet::UnknownRoute{};
    }

private:
    Span<const Entry> mRoutes;
};

// Gives unique local addresses the highest precedence and every other address the lowest.
class UniqueLocalPrecedenceScorer : public FixedRoutesScorer
{
public:
    PrecedenceValue Precedence(const Inet::IPAddress & address, const Inet::RouteLookupResult & route) override
    {
        return address.IsIPv6ULA() ? kMaxPrecedence : 0;
    }
};

// Gives every address a precedence above the maximum.
class OversizedPrecedenceScorer : public FixedRoutesScorer
{
public:
    using FixedRoutesScorer::FixedRoutesScorer;

    PrecedenceValue Precedence(const Inet::IPAddress & address, const Inet::RouteLookupResult & route) override
    {
        return kMaxPrecedence + 1;
    }
};

Inet::IPAddress MakeAddress(const char * string)
{
    Inet::IPAddress address;
    VerifyOrDie(Inet::IPAddress::FromString(string, address));
    return address;
}

Inet::IPAddress LinkLocalAddress()
{
    return MakeAddress("fe80::aabb:ccdd:2233:4455");
}

Inet::IPAddress OtherLinkLocalAddress()
{
    return MakeAddress("fe80::1122:3344:5566:7788");
}

Inet::IPAddress GlobalAddress()
{
    return MakeAddress("2001::aabb:ccdd:2233:4455");
}

Inet::IPAddress UniqueLocalAddress()
{
    return MakeAddress("fdff:aabb:ccdd:1::4");
}

Inet::RouteLookupResult RouteFrom(const char * localAddress)
{
    return Inet::RouteFromLocalAddress{ MakeAddress(localAddress), Inet::InterfaceId::Null() };
}

TEST(TestRFC6724IPAddressScorer, UnknownRouteCountsAsARoute)
{
    FixedRoutesScorer scorer;

    EXPECT_EQ(scorer.ScoreIPAddress(LinkLocalAddress(), Inet::InterfaceId::Null()),
              kHasRouteBit | to_underlying(IpScore::kLinkLocal));
}

TEST(TestRFC6724IPAddressScorer, KnownUnroutableAddressRanksBelowAddressesWithARoute)
{
    const FixedRoutesScorer::Entry routes[] = {
        { LinkLocalAddress(), Inet::NoRoute{} },
    };
    FixedRoutesScorer scorer{ Span<const FixedRoutesScorer::Entry>(routes) };

    EXPECT_LT(scorer.ScoreIPAddress(LinkLocalAddress(), Inet::InterfaceId::Null()),
              scorer.ScoreIPAddress(UniqueLocalAddress(), Inet::InterfaceId::Null()));
}

TEST(TestRFC6724IPAddressScorer, UnknownRouteRanksBelowRouteWithMatchingScope)
{
    const FixedRoutesScorer::Entry routes[] = {
        { LinkLocalAddress(), RouteFrom("fe80::1") },
    };
    FixedRoutesScorer scorer{ Span<const FixedRoutesScorer::Entry>(routes) };

    EXPECT_GT(scorer.ScoreIPAddress(LinkLocalAddress(), Inet::InterfaceId::Null()),
              scorer.ScoreIPAddress(OtherLinkLocalAddress(), Inet::InterfaceId::Null()));
}

TEST(TestRFC6724IPAddressScorer, ScopeMismatchRanksBelowScopeMatch)
{
    const FixedRoutesScorer::Entry routes[] = {
        { LinkLocalAddress(), RouteFrom("2001:db8::1") },
        { GlobalAddress(), RouteFrom("fe80::1") },
        { UniqueLocalAddress(), RouteFrom("fdff:aabb:ccdd:1::1") },
    };
    FixedRoutesScorer scorer{ Span<const FixedRoutesScorer::Entry>(routes) };

    Score uniqueLocalScore = scorer.ScoreIPAddress(UniqueLocalAddress(), Inet::InterfaceId::Null());
    EXPECT_GT(uniqueLocalScore, scorer.ScoreIPAddress(LinkLocalAddress(), Inet::InterfaceId::Null()));
    EXPECT_GT(uniqueLocalScore, scorer.ScoreIPAddress(GlobalAddress(), Inet::InterfaceId::Null()));
}

#if INET_CONFIG_ENABLE_IPV4
TEST(TestRFC6724IPAddressScorer, IPv4SelfAssignedAddressesHaveLinkLocalScope)
{
    const FixedRoutesScorer::Entry routes[] = {
        { MakeAddress("169.254.2.2"), RouteFrom("169.254.1.1") },
        { MakeAddress("192.168.1.10"), RouteFrom("169.254.1.1") },
    };
    FixedRoutesScorer scorer{ Span<const FixedRoutesScorer::Entry>(routes) };

    EXPECT_GT(scorer.ScoreIPAddress(MakeAddress("169.254.2.2"), Inet::InterfaceId::Null()),
              scorer.ScoreIPAddress(MakeAddress("192.168.1.10"), Inet::InterfaceId::Null()));
}
#endif // INET_CONFIG_ENABLE_IPV4

TEST(TestRFC6724IPAddressScorer, ScoreUsesThePrecedence)
{
    UniqueLocalPrecedenceScorer scorer;

    EXPECT_GT(scorer.ScoreIPAddress(UniqueLocalAddress(), Inet::InterfaceId::Null()),
              scorer.ScoreIPAddress(LinkLocalAddress(), Inet::InterfaceId::Null()));
}

TEST(TestRFC6724IPAddressScorer, PrecedenceAboveTheMaximumCountsAsTheMaximum)
{
    const FixedRoutesScorer::Entry routes[] = {
        { LinkLocalAddress(), Inet::NoRoute{} },
    };
    OversizedPrecedenceScorer scorer{ Span<const FixedRoutesScorer::Entry>(routes) };

    EXPECT_EQ(scorer.ScoreIPAddress(LinkLocalAddress(), Inet::InterfaceId::Null()), RFC6724IPAddressScorer::kMaxPrecedence);
    EXPECT_EQ(scorer.ScoreIPAddress(OtherLinkLocalAddress(), Inet::InterfaceId::Null()),
              kHasRouteBit | RFC6724IPAddressScorer::kMaxPrecedence);
}

TEST(TestRFC6724IPAddressScorer, DefaultPrecedenceIsTheIpScore)
{
    RFC6724IPAddressScorer scorer;

    EXPECT_EQ(scorer.Precedence(LinkLocalAddress(), Inet::UnknownRoute{}), to_underlying(GetIpScore(LinkLocalAddress())));
    EXPECT_EQ(scorer.Precedence(GlobalAddress(), Inet::UnknownRoute{}), to_underlying(GetIpScore(GlobalAddress())));
    EXPECT_EQ(scorer.Precedence(UniqueLocalAddress(), Inet::UnknownRoute{}), to_underlying(GetIpScore(UniqueLocalAddress())));
}

} // namespace
