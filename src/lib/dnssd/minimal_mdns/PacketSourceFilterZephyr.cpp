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
#include "PacketSourceFilterZephyr.h"

#include <cstring>

#include <lib/support/CodeUtils.h>

#include <zephyr/net/net_if.h>

namespace mdns {
namespace Minimal {

#if defined(CONFIG_NET_NATIVE_IPV4)
namespace {

// An address whose netmask is unset (0.0.0.0) would match every source.
bool IsInIPv4Subnet(net_if * iface, const in_addr & source)
{
    return net_if_ipv4_get_netmask_by_addr(iface, &source).s_addr != 0;
}

} // namespace
#endif // defined(CONFIG_NET_NATIVE_IPV4)

bool IsOnLinkForZephyrInterface(int interfaceIndex, chip::ByteSpan address)
{
    net_if * iface = nullptr;
    if (interfaceIndex != 0)
    {
        iface = net_if_get_by_index(interfaceIndex);
        VerifyOrReturnValue(iface != nullptr, false);
    }

#if defined(CONFIG_NET_NATIVE_IPV4)
    if (address.size() == sizeof(in_addr))
    {
        in_addr source;
        memcpy(&source, address.data(), sizeof(source));
        if (iface != nullptr)
        {
            return IsInIPv4Subnet(iface, source);
        }
        for (int index = 1; (iface = net_if_get_by_index(index)) != nullptr; ++index)
        {
            if (IsInIPv4Subnet(iface, source))
            {
                return true;
            }
        }
        return false;
    }
#endif // defined(CONFIG_NET_NATIVE_IPV4)

    VerifyOrReturnValue(address.size() == sizeof(in6_addr), false);
    // A null `iface` makes Zephyr check the on-link prefixes of every interface.
    in6_addr source;
    memcpy(&source, address.data(), sizeof(source));
    return net_if_ipv6_addr_onlink(&iface, &source);
}

} // namespace Minimal
} // namespace mdns
