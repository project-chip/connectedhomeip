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

#include <pw_unit_test/framework.h>

#include <inet/IPAddress.h>
#include <inet/IPPacketInfo.h>
#include <inet/InetConfig.h>
#include <inet/InetInterface.h>
#include <lib/core/CHIPError.h>
#include <lib/dnssd/minimal_mdns/PacketSourceFilter.h>
#include <lib/dnssd/minimal_mdns/Server.h>
#include <lib/support/Span.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace {

using namespace chip;
using namespace chip::Inet;
using namespace mdns::Minimal;

struct FakeInterfaceAddress
{
    InterfaceId interfaceId;
    const char * address;
    uint8_t prefixLength;
};

/// Iterates a fixed list of addresses with the subset of the
/// InterfaceAddressIterator API used by IsFromAttachedSubnet.
class FakeAddressIterator
{
public:
    explicit FakeAddressIterator(Span<const FakeInterfaceAddress> addresses) : mAddresses(addresses) {}

    bool HasCurrent() const { return mIndex < mAddresses.size(); }
    bool Next()
    {
        mIndex++;
        return HasCurrent();
    }
    CHIP_ERROR GetAddress(IPAddress & outAddress) const
    {
        return IPAddress::FromString(mAddresses[mIndex].address, outAddress) ? CHIP_NO_ERROR : CHIP_ERROR_INVALID_ARGUMENT;
    }
    uint8_t GetPrefixLength() const { return mAddresses[mIndex].prefixLength; }
    InterfaceId GetInterfaceId() const { return mAddresses[mIndex].interfaceId; }

    size_t VisitedCount() const { return mIndex; }

private:
    Span<const FakeInterfaceAddress> mAddresses;
    size_t mIndex = 0;
};

const InterfaceId kInterfaceA(1u);
const InterfaceId kInterfaceB(2u);

IPPacketInfo MakePacketInfo(const char * source, const char * destination, InterfaceId interfaceId)
{
    IPPacketInfo info;
    info.Clear();
    EXPECT_TRUE(IPAddress::FromString(source, info.SrcAddress));
    EXPECT_TRUE(IPAddress::FromString(destination, info.DestAddress));
    info.Interface = interfaceId;
    info.SrcPort   = 5353;
    info.DestPort  = 5353;
    return info;
}

bool IsAccepted(const IPPacketInfo & info, FakeAddressIterator & addresses)
{
    // IPv6 on-link checks will be added in a subsequent PR, matching the server's policy.
    return info.SrcAddress.IsIPv6() || IsLinkScoped(info, BroadcastIpAddresses::Get(info.DestAddress.Type())) ||
        IsFromAttachedSubnet(info, addresses);
}

const FakeInterfaceAddress kIPv6Addresses[] = {
    { kInterfaceA, "fe80::1", 64 },
    { kInterfaceA, "2001:db8:1::10", 64 },
    { kInterfaceB, "2001:db8:2::10", 64 },
};

TEST(TestPacketSourceFilter, AcceptsMdnsGroupDestinationWithoutCheckingSubnets)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv6Addresses) };
    IPPacketInfo info = MakePacketInfo("2001:db8:ffff::1", "ff02::fb", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
    EXPECT_TRUE(IsLinkScoped(info, BroadcastIpAddresses::Get(info.DestAddress.Type())));
    EXPECT_EQ(addresses.VisitedCount(), 0u);
}

// Groups other than ff02::fb can be routed (ff05::/16 is site-scoped), so the
// destination alone does not show that the sender is on the local link.
TEST(TestPacketSourceFilter, OtherIPv6MulticastGroupIsNotLinkScoped)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv6Addresses) };
    IPPacketInfo info = MakePacketInfo("2001:db8:ffff::1", "ff05::fb", kInterfaceA);

    EXPECT_FALSE(IsLinkScoped(info, BroadcastIpAddresses::Get(info.DestAddress.Type())));
    EXPECT_TRUE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, AcceptsIPv6LinkLocalSourceWithoutCheckingSubnets)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv6Addresses) };
    IPPacketInfo info = MakePacketInfo("fe80::abcd", "2001:db8:1::10", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
    EXPECT_TRUE(IsLinkScoped(info, BroadcastIpAddresses::Get(info.DestAddress.Type())));
    EXPECT_EQ(addresses.VisitedCount(), 0u);
}

TEST(TestPacketSourceFilter, AcceptsIPv6WithoutCheckingAddressPrefixes)
{
    for (const char * source : { "2001:db8:1::20", "2001:db8:2::20", "2001:db8:ffff::1" })
    {
        FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv6Addresses) };
        IPPacketInfo info = MakePacketInfo(source, "2001:db8:1::10", kInterfaceA);

        EXPECT_TRUE(IsAccepted(info, addresses));
        EXPECT_EQ(addresses.VisitedCount(), 0u);
    }
}

TEST(TestPacketSourceFilter, AcceptsIPv6WhenOnLinkPrefixHasNoAddressEntry)
{
    const FakeInterfaceAddress hostAddress[] = {
        { kInterfaceA, "fe80::1", 64 },
        { kInterfaceA, "2001:db8:1::10", 128 },
    };
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(hostAddress) };
    IPPacketInfo info = MakePacketInfo("2001:db8:1::20", "2001:db8:1::10", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
    EXPECT_EQ(addresses.VisitedCount(), 0u);
}

TEST(TestPacketSourceFilter, AcceptsIPv6WithUnknownPrefixLength)
{
    const FakeInterfaceAddress zeroPrefix[] = {
        { kInterfaceA, "2001:db8:1::10", 0 },
    };
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(zeroPrefix) };
    IPPacketInfo info = MakePacketInfo("2001:db8:ffff::1", "2001:db8:1::10", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, AcceptsIPv6WhenInterfaceHasNoAddresses)
{
    FakeAddressIterator addresses(Span<const FakeInterfaceAddress>{});
    IPPacketInfo info = MakePacketInfo("2001:db8:1::20", "2001:db8:1::10", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, AcceptsIPv6WhenDestinationAndInterfaceAreUnknown)
{
    IPPacketInfo info = MakePacketInfo("2001:db8:ffff::1", "::", InterfaceId::Null());
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv6Addresses) };

    EXPECT_TRUE(IsAccepted(info, addresses));
}

#if INET_CONFIG_ENABLE_IPV4

const FakeInterfaceAddress kIPv4Addresses[] = {
    { kInterfaceA, "192.168.1.10", 24 },
    { kInterfaceA, "2001:db8:1::10", 64 },
    { kInterfaceB, "192.168.2.10", 24 },
};

TEST(TestPacketSourceFilter, AcceptsIPv4MdnsGroupDestination)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    IPPacketInfo info = MakePacketInfo("198.51.100.7", "224.0.0.251", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
    EXPECT_EQ(addresses.VisitedCount(), 0u);
}

// 239.0.0.0/8 is administratively scoped and can be routed.
TEST(TestPacketSourceFilter, RejectsOffSubnetIPv4SourceSentToOtherMulticastGroup)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    IPPacketInfo info = MakePacketInfo("198.51.100.7", "239.1.2.3", kInterfaceA);

    EXPECT_FALSE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, AcceptsIPv4SourceInInterfaceSubnet)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    IPPacketInfo info = MakePacketInfo("192.168.1.200", "192.168.1.10", kInterfaceA);

    EXPECT_TRUE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, RejectsIPv4SourceOutsideInterfaceSubnet)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    IPPacketInfo neighbourSubnet = MakePacketInfo("192.168.2.1", "192.168.1.10", kInterfaceA);
    IPPacketInfo remote          = MakePacketInfo("198.51.100.7", "192.168.1.10", kInterfaceA);

    EXPECT_FALSE(IsAccepted(neighbourSubnet, addresses));

    FakeAddressIterator addressesAgain{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    EXPECT_FALSE(IsAccepted(remote, addressesAgain));
}

TEST(TestPacketSourceFilter, IgnoresZeroLengthIPv4Prefix)
{
    const FakeInterfaceAddress zeroPrefix[] = {
        { kInterfaceA, "192.168.1.10", 0 },
    };
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(zeroPrefix) };
    IPPacketInfo info = MakePacketInfo("198.51.100.7", "192.168.1.10", kInterfaceA);

    EXPECT_FALSE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, ChecksAllInterfacesWhenReceivingInterfaceIsUnknown)
{
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    IPPacketInfo info = MakePacketInfo("192.168.2.20", "192.168.1.10", InterfaceId::Null());

    EXPECT_TRUE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, RejectsIPv4WhenInterfaceHasNoAddresses)
{
    FakeAddressIterator addresses(Span<const FakeInterfaceAddress>{});
    IPPacketInfo info = MakePacketInfo("192.168.1.20", "192.168.1.10", kInterfaceA);

    EXPECT_FALSE(IsAccepted(info, addresses));
}

TEST(TestPacketSourceFilter, ChecksIPv4SourceWhenDestinationIsUnknown)
{
    IPPacketInfo onSubnet  = MakePacketInfo("192.168.1.20", "::", kInterfaceA);
    IPPacketInfo offSubnet = MakePacketInfo("192.168.2.20", "::", kInterfaceA);

    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    EXPECT_TRUE(IsAccepted(onSubnet, addresses));

    FakeAddressIterator addressesAgain{ Span<const FakeInterfaceAddress>(kIPv4Addresses) };
    EXPECT_FALSE(IsAccepted(offSubnet, addressesAgain));
}

TEST(TestPacketSourceFilter, IPv6PrefixDoesNotMatchIPv4Source)
{
    // ::/64 covers the IPv4-mapped form (::ffff:a.b.c.d) of every IPv4 address.
    const FakeInterfaceAddress ipv6Only[] = {
        { kInterfaceA, "::1:2:3:4", 64 },
    };
    FakeAddressIterator addresses{ Span<const FakeInterfaceAddress>(ipv6Only) };
    IPPacketInfo info = MakePacketInfo("198.51.100.7", "192.168.1.10", kInterfaceA);

    EXPECT_FALSE(IsAccepted(info, addresses));
}

#endif // INET_CONFIG_ENABLE_IPV4

#if CHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF && INET_CONFIG_ENABLE_IPV4

// Run with at least two isolated Zephyr interfaces and no preconfigured IPv4 addresses.
// Background address configuration must be disabled for this fixture.
class TestZephyrPacketSourceFilter : public ::testing::Test
{
protected:
    void SetUp() override
    {
        net_if_foreach(
            [](net_if * iface, void * context) {
                auto & fixture = *static_cast<TestZephyrPacketSourceFilter *>(context);
                if (iface->config.ip.ipv4 != nullptr)
                {
                    for (const auto & address : iface->config.ip.ipv4->unicast)
                    {
                        EXPECT_FALSE(address.ipv4.is_used);
                        fixture.mHasExistingAddress |= address.ipv4.is_used;
                    }
                }
                if (fixture.mInterfaceA == nullptr)
                {
                    fixture.mInterfaceA = iface;
                }
                else if (fixture.mInterfaceB == nullptr)
                {
                    fixture.mInterfaceB = iface;
                }
            },
            this);
        ASSERT_FALSE(mHasExistingAddress);
        ASSERT_NE(mInterfaceA, nullptr);
        ASSERT_NE(mInterfaceB, nullptr);

        mReleaseConfigA = (mInterfaceA->config.ip.ipv4 == nullptr);
        mReleaseConfigB = (mInterfaceB->config.ip.ipv4 == nullptr);
        IPAddress address;
        ASSERT_TRUE(IPAddress::FromString("192.168.1.10", address));
        mAddressA = address.ToIPv4();
        ASSERT_TRUE(IPAddress::FromString("192.168.2.10", address));
        mAddressB = address.ToIPv4();
        ASSERT_TRUE(IPAddress::FromString("255.255.255.0", address));
        const in_addr netmask = address.ToIPv4();

        mAddedAddressA = (net_if_ipv4_addr_add(mInterfaceA, &mAddressA, NET_ADDR_MANUAL, 0) != nullptr);
        ASSERT_TRUE(mAddedAddressA);
        ASSERT_TRUE(net_if_ipv4_set_netmask_by_addr(mInterfaceA, &mAddressA, &netmask));
        mAddedAddressB = (net_if_ipv4_addr_add(mInterfaceB, &mAddressB, NET_ADDR_MANUAL, 0) != nullptr);
        ASSERT_TRUE(mAddedAddressB);
        ASSERT_TRUE(net_if_ipv4_set_netmask_by_addr(mInterfaceB, &mAddressB, &netmask));
    }

    void TearDown() override
    {
        if (mAddedAddressA)
        {
            EXPECT_TRUE(net_if_ipv4_addr_rm(mInterfaceA, &mAddressA));
        }
        if (mAddedAddressB)
        {
            EXPECT_TRUE(net_if_ipv4_addr_rm(mInterfaceB, &mAddressB));
        }
        if (mReleaseConfigA && mInterfaceA->config.ip.ipv4 != nullptr)
        {
            EXPECT_EQ(net_if_config_ipv4_put(mInterfaceA), 0);
        }
        if (mReleaseConfigB && mInterfaceB->config.ip.ipv4 != nullptr)
        {
            EXPECT_EQ(net_if_config_ipv4_put(mInterfaceB), 0);
        }
    }

    IPPacketInfo PacketOnInterfaceA(const char * source)
    {
        return MakePacketInfo(source, "192.168.1.10", InterfaceId(net_if_get_by_iface(mInterfaceA)));
    }

    net_if * mInterfaceA = nullptr;
    net_if * mInterfaceB = nullptr;
    in_addr mAddressA{};
    in_addr mAddressB{};
    bool mAddedAddressA = false;
    bool mAddedAddressB = false;

private:
    bool mHasExistingAddress = false;
    bool mReleaseConfigA     = false;
    bool mReleaseConfigB     = false;
};

TEST_F(TestZephyrPacketSourceFilter, AcceptsIPv4OnReceivingInterface)
{
    EXPECT_TRUE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("192.168.1.20")));
}

TEST_F(TestZephyrPacketSourceFilter, RejectsIPv4OffSubnet)
{
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("198.51.100.7")));
}

TEST_F(TestZephyrPacketSourceFilter, RejectsIPv4MatchingOnlyOtherInterface)
{
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("192.168.2.20")));
}

TEST_F(TestZephyrPacketSourceFilter, ChecksLaterInterfacesWhenInterfaceUnknown)
{
    auto info      = PacketOnInterfaceA("192.168.2.20");
    info.Interface = InterfaceId::Null();
    EXPECT_TRUE(IsFromZephyrOnLinkSubnet(info));
}

TEST_F(TestZephyrPacketSourceFilter, RejectsIPv4WhenNoInterfaceMatches)
{
    auto info      = PacketOnInterfaceA("198.51.100.7");
    info.Interface = InterfaceId::Null();
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(info));
}

TEST_F(TestZephyrPacketSourceFilter, RejectsInvalidInterfaceIndex)
{
    int invalidIndex = 1;
    while (net_if_get_by_index(invalidIndex) != nullptr)
    {
        ++invalidIndex;
    }
    auto info      = PacketOnInterfaceA("192.168.1.20");
    info.Interface = InterfaceId(invalidIndex);
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(info));
}

TEST_F(TestZephyrPacketSourceFilter, RejectsIPv4WithoutConfiguredAddress)
{
    ASSERT_TRUE(net_if_ipv4_addr_rm(mInterfaceA, &mAddressA));
    mAddedAddressA = false;
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("192.168.1.20")));
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("192.168.2.20")));
}

TEST_F(TestZephyrPacketSourceFilter, UsesConfiguredIPv4Netmask)
{
    IPAddress address;
    ASSERT_TRUE(IPAddress::FromString("255.255.255.128", address));
    const in_addr netmask = address.ToIPv4();
    ASSERT_TRUE(net_if_ipv4_set_netmask_by_addr(mInterfaceA, &mAddressA, &netmask));

    EXPECT_TRUE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("192.168.1.126")));
    EXPECT_FALSE(IsFromZephyrOnLinkSubnet(PacketOnInterfaceA("192.168.1.129")));
}

#endif // CHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF && INET_CONFIG_ENABLE_IPV4

} // namespace
