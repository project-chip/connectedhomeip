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
#pragma once

#include <cstdint>
#include <limits>

#include <inet/IPAddress.h>
#include <inet/InetInterface.h>
#include <inet/RouteLookup.h>
#include <lib/dnssd/IPAddressSorter.h>

namespace chip {
namespace Dnssd {
namespace IPAddressSorter {

/**
 * Scores IP addresses by the rules of RFC 6724's destination address selection.
 *
 * A platform can install it with SetIPAddressScorer, or derive from it to change the precedence.
 *
 * The score, from the most significant bit:
 *
 *   bit 7      LookUpRouteTo didn't report Inet::NoRoute (rule 1)
 *   bit 6      LookUpRouteTo reported a local address with the same scope as the address (rule 2)
 *   bits 5-0   Precedence (rule 6)
 *
 * For purposes of rule 2, the addresses IPAddress::IsIPv6LinkLocal() reports and 169.254.0.0/16
 * have link-local scope, and every other address has global scope.
 *
 * The other rules aren't applied:
 *
 *   rule 3     Avoiding deprecated sources needs each source address's flags, which only
 *              platform-specific APIs report, where they report them at all. The host's source
 *              selection already avoids deprecated addresses when it can.
 *   rule 4     Home addresses are part of Mobile IPv6, which Matter hosts don't use, so the rule
 *              never separates two addresses.
 *   rule 5     With the default labels, matching labels only separates global and unique local
 *              addresses when the outgoing interface has a source of one kind but not the other. It
 *              then demotes the other kind, which is usually reachable in a Matter home, and ranks
 *              IPv4 above unique local addresses when there is no unique local source.
 *   rule 7     There is no portable way to tell whether a route is tunneled. A Precedence override
 *              can rank tunnel interfaces low.
 *   rule 8     The default precedence gives link-local addresses the highest value, so the smaller
 *              scope already comes first.
 *   rule 9     The default precedence ranks an address in a prefix the host has an address in above
 *              others of its kind, which is the case where the common prefix is longest. RFC 6724
 *              lets other means of sorting supersede this rule.
 *   rule 10    Whether Sort keeps the order of addresses with equal scores isn't part of their
 *              scores.
 */
class RFC6724IPAddressScorer : public IPAddressScorer
{
public:
    /// The type of a precedence. It is as wide as Score, which holds the precedence in its low bits.
    using PrecedenceValue = Score;

    Score ScoreIPAddress(const Inet::IPAddress & address, Inet::InterfaceId interfaceId) final;

    /**
     * Returns the precedence of `address`, higher being more suitable, for rule 6. `route` is what
     * LookUpRouteTo returned for it. Values above kMaxPrecedence are treated as kMaxPrecedence.
     *
     * An override can rank addresses by the interface in `route`. That extends
     * RFC 6724, whose precedence depends only on the destination address.
     *
     * This implementation returns GetIpScore(address).
     *
     * Overrides of this method that want to preserve the RFC-defined rule 8 and rule 9 should
     * ensure that their implementation does so.
     */
    virtual PrecedenceValue Precedence(const Inet::IPAddress & address, const Inet::RouteLookupResult & route);

    /// The highest precedence that fits in a score below its top two bits, which are for rules 1 and 2.
    static constexpr PrecedenceValue kMaxPrecedence = std::numeric_limits<PrecedenceValue>::max() >> 2;
};

} // namespace IPAddressSorter
} // namespace Dnssd
} // namespace chip
