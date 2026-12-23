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
#pragma once

#include <lib/support/Span.h>

namespace mdns {
namespace Minimal {

/// Returns true if `address` is on-link for the Zephyr interface with index `interfaceIndex`
/// (for any interface if `interfaceIndex` is 0).
///
/// `address` holds an IPv4 address (4 bytes) or an IPv6 address (16 bytes) in network byte
/// order. Any other length returns false.
///
/// TODO(#75688): the mDNS server accepts IPv6 sources without calling this function.
///
/// This header uses no network address types, so that the implementation and its tests can
/// include only Zephyr network headers. On native_sim the CHIP Inet headers include host
/// network headers, which cannot be combined with the Zephyr ones.
bool IsOnLinkForZephyrInterface(int interfaceIndex, chip::ByteSpan address);

} // namespace Minimal
} // namespace mdns
