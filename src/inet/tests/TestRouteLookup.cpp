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
#include <inet/InetInterface.h>
#include <inet/RouteLookup.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <variant>

using namespace chip;
using namespace chip::Inet;

namespace {

TEST(TestRouteLookup, UnspecifiedAddressHasUnknownRoute)
{
    EXPECT_TRUE(std::holds_alternative<UnknownRoute>(LookUpRouteTo(IPAddress::Any, InterfaceId::Null())));
}

TEST(TestRouteLookup, LinkLocalAddressWithoutInterfaceHasUnknownRoute)
{
    IPAddress linkLocal;
    ASSERT_TRUE(IPAddress::FromString("fe80::1", linkLocal));
    EXPECT_TRUE(std::holds_alternative<UnknownRoute>(LookUpRouteTo(linkLocal, InterfaceId::Null())));
}

} // namespace
