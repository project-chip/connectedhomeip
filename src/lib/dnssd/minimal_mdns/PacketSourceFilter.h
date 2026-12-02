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
#pragma once

#include <inet/IPAddress.h>
#include <inet/IPPacketInfo.h>
#include <inet/IPPrefix.h>
#include <inet/InetConfig.h>
#include <lib/core/CHIPError.h>

#if CHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF
#include <lib/support/CodeUtils.h>
#include <zephyr/net/net_if.h>
#endif // CHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF

namespace mdns {
namespace Minimal {

// RFC 6762 sections 5.5 and 11 recommend that mDNS only accept packets from the
// local link of the interface they were received on. A packet is from the local
// link if IsLinkScoped() or IsFromAttachedSubnet() returns true for it. On Zephyr,
// IsFromZephyrOnLinkSubnet() replaces IsFromAttachedSubnet().
// IsLinkScoped() needs no interface state, so callers check it first.

/// Returns true if the addresses of the packet described by `info` show that it
/// came from the local link: it was sent to `mdnsGroup`, which routers do not
/// forward, or its source is an IPv6 link-local address.
///
/// `mdnsGroup` is the mDNS multicast group (224.0.0.251 or ff02::fb) of the
/// address family of `info.DestAddress`. An unspecified `info.DestAddress`
/// (destination not reported) does not match it.
inline bool IsLinkScoped(const chip::Inet::IPPacketInfo & info, const chip::Inet::IPAddress & mdnsGroup)
{
    return (info.DestAddress == mdnsGroup) || info.SrcAddress.IsIPv6LinkLocal();
}

/// Returns true if the source of the packet described by `info` is inside a
/// subnet that `addresses` reports for `info.Interface` (for any interface if
/// `info.Interface` is not set).
///
/// `AddressIterator` must provide the methods of chip::Inet::InterfaceAddressIterator
/// that are used below.
template <typename AddressIterator>
bool IsFromAttachedSubnet(const chip::Inet::IPPacketInfo & info, AddressIterator & addresses)
{
    for (; addresses.HasCurrent(); addresses.Next())
    {
        chip::Inet::IPPrefix prefix;
        if ((addresses.GetAddress(prefix.IPAddr) != CHIP_NO_ERROR) || (prefix.IPAddr.Type() != info.SrcAddress.Type()))
        {
            continue;
        }

        prefix.Length = addresses.GetPrefixLength();
        if (prefix.Length == 0)
        {
            // An unknown prefix length is reported as 0, which would match every address.
            continue;
        }
#if INET_CONFIG_ENABLE_IPV4
        if (prefix.IPAddr.IsIPv4())
        {
            // IPAddress stores IPv4 as IPv4-mapped IPv6 (::ffff:a.b.c.d).
            prefix.Length = static_cast<uint8_t>(prefix.Length + 96u);
        }
#endif // INET_CONFIG_ENABLE_IPV4

        if (info.Interface.IsPresent() && (addresses.GetInterfaceId() != info.Interface))
        {
            continue;
        }
        if (prefix.MatchAddress(info.SrcAddress))
        {
            return true;
        }
    }
    return false;
}

#if CHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF
/// Zephyr version of IsFromAttachedSubnet(). The Zephyr InterfaceAddressIterator reports no
/// IPv4 addresses and /128 for IPv6 addresses without an on-link prefix, so it cannot be used.
inline bool IsFromZephyrOnLinkSubnet(const chip::Inet::IPPacketInfo & info)
{
    net_if * iface = nullptr;
    if (info.Interface.IsPresent())
    {
        iface = net_if_get_by_index(info.Interface.GetPlatformInterface());
        VerifyOrReturnValue(iface != nullptr, false);
    }

#if INET_CONFIG_ENABLE_IPV4
    if (info.SrcAddress.IsIPv4())
    {
        in_addr source = info.SrcAddress.ToIPv4();
        if (iface != nullptr)
        {
            return net_if_ipv4_addr_mask_cmp(iface, &source);
        }
        for (int index = 1; (iface = net_if_get_by_index(index)) != nullptr; ++index)
        {
            if (net_if_ipv4_addr_mask_cmp(iface, &source))
            {
                return true;
            }
        }
        return false;
    }
#endif // INET_CONFIG_ENABLE_IPV4

    // A null `iface` makes Zephyr check the on-link prefixes of every interface.
    in6_addr source = info.SrcAddress.ToIPv6();
    return net_if_ipv6_addr_onlink(&iface, &source);
}
#endif // CHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF

} // namespace Minimal
} // namespace mdns
