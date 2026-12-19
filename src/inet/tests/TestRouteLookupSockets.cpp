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
#include <inet/InetConfig.h>
#include <inet/InetInterface.h>
#include <inet/RouteLookup.h>
#include <inet/RouteLookupSockets.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/FileDescriptor.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <errno.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <variant>

using namespace chip;
using namespace chip::Inet;

namespace {

IPAddress MakeAddress(const char * string)
{
    IPAddress address;
    VerifyOrDie(IPAddress::FromString(string, address));
    return address;
}

// Whether a datagram socket can connect() to `remote` here, checked without the code under test. It fails where the
// host has no such address, or where a sandbox blocks sockets.
bool CanConnectTo(const SockAddr & remote, socklen_t remoteLength)
{
    FileDescriptor socketFd(socket(remote.any.sa_family, SOCK_DGRAM, 0));
    return socketFd.Get() >= 0 && connect(socketFd.Get(), &remote.any, remoteLength) == 0;
}

bool CanConnectToIPv6Loopback()
{
    SockAddr remote        = {};
    remote.in6.sin6_family = AF_INET6;
    remote.in6.sin6_port   = htons(9);
    remote.in6.sin6_addr   = in6addr_loopback;
    return CanConnectTo(remote, sizeof(remote.in6));
}

// Whether a datagram socket can bind() to `address` on `interfaceId`. Linux and macOS refuse that for an address that is
// still tentative or failed duplicate address detection, and such an address is never a route's source.
bool CanBindTo(const IPAddress & address, InterfaceId interfaceId)
{
    SockAddr local          = {};
    local.in6.sin6_family   = AF_INET6;
    local.in6.sin6_addr     = address.ToIPv6();
    local.in6.sin6_scope_id = interfaceId.GetPlatformInterface();

    FileDescriptor socketFd(socket(AF_INET6, SOCK_DGRAM, 0));
    return socketFd.Get() >= 0 && bind(socketFd.Get(), &local.any, sizeof(local.in6)) == 0;
}

TEST(TestRouteLookupSockets, RouteToIPv6LoopbackIsFromTheLoopbackAddress)
{
    if (!CanConnectToIPv6Loopback())
    {
        GTEST_SKIP() << "A datagram socket can't connect to ::1 here (no IPv6 loopback address, or a sandbox blocks sockets)";
    }

    const IPAddress loopback       = MakeAddress("::1");
    const RouteLookupResult result = LookUpRouteTo(loopback, InterfaceId::Null());

    const auto * route = std::get_if<RouteFromLocalAddress>(&result);
    ASSERT_NE(route, nullptr);
    EXPECT_TRUE(route->localAddress == loopback);
}

TEST(TestRouteLookupSockets, RouteToOwnLinkLocalAddressIsFromThatAddressOnItsInterface)
{
    if (!CanConnectToIPv6Loopback())
    {
        GTEST_SKIP() << "A datagram socket can't connect to ::1 here (no IPv6 loopback address, or a sandbox blocks sockets)";
    }

    bool foundUsableAddress = false;
    for (InterfaceAddressIterator it; it.HasCurrent(); it.Next())
    {
        IPAddress linkLocal;
        if (!it.IsUp() || it.GetAddress(linkLocal) != CHIP_NO_ERROR || !linkLocal.IsIPv6LinkLocal())
        {
            continue;
        }
        const InterfaceId interfaceId = it.GetInterfaceId();
        if (!CanBindTo(linkLocal, interfaceId))
        {
            continue;
        }
        foundUsableAddress = true;

        const RouteLookupResult result = LookUpRouteTo(linkLocal, interfaceId);
        const auto * route             = std::get_if<RouteFromLocalAddress>(&result);
        ASSERT_NE(route, nullptr);
        EXPECT_TRUE(route->localAddress == linkLocal);
        EXPECT_TRUE(route->interfaceId == interfaceId);
    }

    if (!foundUsableAddress)
    {
        GTEST_SKIP() << "This host has no usable link-local address on an interface that is up";
    }
}

#if INET_CONFIG_ENABLE_IPV4
bool CanConnectToIPv4Loopback()
{
    SockAddr remote           = {};
    remote.in.sin_family      = AF_INET;
    remote.in.sin_port        = htons(9);
    remote.in.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return CanConnectTo(remote, sizeof(remote.in));
}

TEST(TestRouteLookupSockets, RouteToIPv4LoopbackIsFromTheLoopbackAddress)
{
    if (!CanConnectToIPv4Loopback())
    {
        GTEST_SKIP() << "A datagram socket can't connect to 127.0.0.1 here (no IPv4 loopback address, or a sandbox blocks "
                        "sockets)";
    }

    const IPAddress loopback       = MakeAddress("127.0.0.1");
    const RouteLookupResult result = LookUpRouteTo(loopback, InterfaceId::Null());

    const auto * route = std::get_if<RouteFromLocalAddress>(&result);
    ASSERT_NE(route, nullptr);
    EXPECT_TRUE(route->localAddress == loopback);
}
#endif // INET_CONFIG_ENABLE_IPV4

TEST(TestRouteLookupSockets, ErrorsMeaningNoRouteGiveNoRoute)
{
    // Linux reports a missing route as ENETUNREACH and Darwin as EHOSTUNREACH.
    for (int error : { EAFNOSUPPORT, ENETUNREACH, EHOSTUNREACH })
    {
        EXPECT_TRUE(std::holds_alternative<NoRoute>(RouteLookupResultForError(error))) << "errno " << error;
    }
}

TEST(TestRouteLookupSockets, OtherErrorsGiveUnknownRoute)
{
    for (int error : { EPERM, EACCES, EMFILE, EADDRNOTAVAIL, EINVAL })
    {
        EXPECT_TRUE(std::holds_alternative<UnknownRoute>(RouteLookupResultForError(error))) << "errno " << error;
    }
}

} // namespace
