/*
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

// Includes only Zephyr network headers: on native_sim they cannot be combined with
// the host network headers that the CHIP Inet headers include.
#include <lib/dnssd/minimal_mdns/PacketSourceFilterZephyr.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <pw_unit_test/framework.h>

#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>

namespace {

using chip::ByteSpan;
using mdns::Minimal::IsOnLinkForZephyrInterface;

in_addr IPv4(const char * text)
{
    in_addr address{};
    EXPECT_EQ(net_addr_pton(AF_INET, text, &address), 0);
    return address;
}

in6_addr IPv6(const char * text)
{
    in6_addr address{};
    EXPECT_EQ(net_addr_pton(AF_INET6, text, &address), 0);
    return address;
}

bool IsIPv4OnLink(int interfaceIndex, const char * source)
{
    const in_addr address = IPv4(source);
    return IsOnLinkForZephyrInterface(interfaceIndex, ByteSpan(reinterpret_cast<const uint8_t *>(&address), sizeof(address)));
}

bool IsIPv6OnLink(int interfaceIndex, const char * source)
{
    const in6_addr address = IPv6(source);
    return IsOnLinkForZephyrInterface(interfaceIndex, ByteSpan(reinterpret_cast<const uint8_t *>(&address), sizeof(address)));
}

// Needs two Zephyr interfaces. Interface A gets 192.168.1.10/24 and interface B 192.168.2.10/24.
class TestPacketSourceFilterZephyr : public ::testing::Test
{
protected:
    void SetUp() override
    {
        net_if_foreach(
            [](net_if * iface, void * context) {
                auto & fixture = *static_cast<TestPacketSourceFilterZephyr *>(context);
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
        ASSERT_NE(mInterfaceA, nullptr);
        ASSERT_NE(mInterfaceB, nullptr);
        mIndexA = net_if_get_by_iface(mInterfaceA);

        mAddressA             = IPv4("192.168.1.10");
        mAddressB             = IPv4("192.168.2.10");
        const in_addr netmask = IPv4("255.255.255.0");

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
    }

    net_if * mInterfaceA = nullptr;
    net_if * mInterfaceB = nullptr;
    int mIndexA          = 0;
    in_addr mAddressA{};
    in_addr mAddressB{};
    bool mAddedAddressA = false;
    bool mAddedAddressB = false;
};

TEST_F(TestPacketSourceFilterZephyr, AcceptsIPv4OnReceivingInterface)
{
    EXPECT_TRUE(IsIPv4OnLink(mIndexA, "192.168.1.20"));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsIPv4OffSubnet)
{
    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "198.51.100.7"));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsIPv4MatchingOnlyOtherInterface)
{
    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "192.168.2.20"));
}

TEST_F(TestPacketSourceFilterZephyr, ChecksEveryInterfaceWhenInterfaceUnknown)
{
    EXPECT_TRUE(IsIPv4OnLink(0, "192.168.1.20"));
    EXPECT_TRUE(IsIPv4OnLink(0, "192.168.2.20"));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsIPv4WhenNoInterfaceMatches)
{
    EXPECT_FALSE(IsIPv4OnLink(0, "198.51.100.7"));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsInvalidInterfaceIndex)
{
    int invalidIndex = 1;
    while (net_if_get_by_index(invalidIndex) != nullptr)
    {
        ++invalidIndex;
    }
    EXPECT_FALSE(IsIPv4OnLink(invalidIndex, "192.168.1.20"));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsIPv4WithoutConfiguredAddress)
{
    ASSERT_TRUE(net_if_ipv4_addr_rm(mInterfaceA, &mAddressA));
    mAddedAddressA = false;
    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "192.168.1.20"));
    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "192.168.2.20"));
}

TEST_F(TestPacketSourceFilterZephyr, UsesConfiguredIPv4Netmask)
{
    const in_addr netmask = IPv4("255.255.255.128");
    ASSERT_TRUE(net_if_ipv4_set_netmask_by_addr(mInterfaceA, &mAddressA, &netmask));

    EXPECT_TRUE(IsIPv4OnLink(mIndexA, "192.168.1.126"));
    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "192.168.1.129"));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsIPv4WhenNetmaskIsUnset)
{
    const in_addr unset = IPv4("0.0.0.0");
    ASSERT_TRUE(net_if_ipv4_set_netmask_by_addr(mInterfaceA, &mAddressA, &unset));

    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "198.51.100.7"));
    EXPECT_FALSE(IsIPv4OnLink(mIndexA, "192.168.1.20"));
    EXPECT_FALSE(IsIPv4OnLink(0, "198.51.100.7"));
    EXPECT_TRUE(IsIPv4OnLink(0, "192.168.2.20"));
}

TEST_F(TestPacketSourceFilterZephyr, UsesIPv6OnLinkPrefix)
{
    in6_addr prefix = IPv6("2001:db8:1::");
    ASSERT_NE(net_if_ipv6_prefix_add(mInterfaceA, &prefix, 64, 0xffffffff), nullptr);

    EXPECT_TRUE(IsIPv6OnLink(mIndexA, "2001:db8:1::20"));
    EXPECT_TRUE(IsIPv6OnLink(0, "2001:db8:1::20"));
    EXPECT_FALSE(IsIPv6OnLink(mIndexA, "2001:db8:2::20"));
    EXPECT_FALSE(IsIPv6OnLink(0, "2001:db8:2::20"));

    EXPECT_TRUE(net_if_ipv6_prefix_rm(mInterfaceA, &prefix, 64));
}

TEST_F(TestPacketSourceFilterZephyr, RejectsAddressOfUnexpectedLength)
{
    const uint8_t address[] = { 192, 168, 1, 20, 0 };
    EXPECT_FALSE(IsOnLinkForZephyrInterface(mIndexA, ByteSpan(address)));
    EXPECT_FALSE(IsOnLinkForZephyrInterface(mIndexA, ByteSpan()));
}

} // namespace
