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

#include <lib/dnssd/RFC6724IPAddressScorer.h>

#include <algorithm>
#include <limits>
#include <variant>

#include <lib/core/CHIPEncoding.h>
#include <lib/support/TypeTraits.h>

namespace chip {
namespace Dnssd {
namespace IPAddressSorter {

namespace {

// The IPv4 check doesn't depend on INET_CONFIG_ENABLE_IPV4: an IPAddress can hold an IPv4-mapped
// address in any configuration, and RFC 6724 gives such an address the scope of its IPv4 address.
bool HasLinkLocalScope(const Inet::IPAddress & address)
{
    constexpr uint32_t kIPv4LinkLocalPrefix = 0xA9FE0000; // 169.254.0.0/16
    constexpr uint32_t kIPv4LinkLocalMask   = 0xFFFF0000;
    return address.IsIPv6LinkLocal() ||
        (address.IsIPv4() && (Encoding::BigEndian::HostSwap32(address.Addr[3]) & kIPv4LinkLocalMask) == kIPv4LinkLocalPrefix);
}

} // namespace

Score RFC6724IPAddressScorer::ScoreIPAddress(const Inet::IPAddress & address, Inet::InterfaceId interfaceId)
{
    constexpr Score kHasRouteBit     = Score(1) << (std::numeric_limits<Score>::digits - 1);
    constexpr Score kScopeMatchesBit = kHasRouteBit >> 1;
    static_assert(kMaxPrecedence < kScopeMatchesBit && kScopeMatchesBit < kHasRouteBit,
                  "precedence must fit below the scope bit, and the scope bit below the route bit");

    const Inet::RouteLookupResult route = LookUpRouteTo(address, interfaceId);
    const bool hasRoute                 = !std::holds_alternative<Inet::NoRoute>(route);
    const auto * routeFromLocalAddress  = std::get_if<Inet::RouteFromLocalAddress>(&route);
    const bool scopeMatches =
        routeFromLocalAddress != nullptr && HasLinkLocalScope(routeFromLocalAddress->localAddress) == HasLinkLocalScope(address);
    return static_cast<Score>((hasRoute ? kHasRouteBit : 0) | (scopeMatches ? kScopeMatchesBit : 0) |
                              std::min(Precedence(address, route), kMaxPrecedence));
}

RFC6724IPAddressScorer::PrecedenceValue RFC6724IPAddressScorer::Precedence(const Inet::IPAddress & address,
                                                                           const Inet::RouteLookupResult & route)
{
    return to_underlying(GetIpScore(address));
}

} // namespace IPAddressSorter
} // namespace Dnssd
} // namespace chip
