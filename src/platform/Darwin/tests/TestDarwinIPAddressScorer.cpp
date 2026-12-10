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
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/IPAddressSorter.h>
#include <lib/dnssd/RFC6724IPAddressScorer.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::Dnssd::IPAddressSorter;

namespace {

class TestDarwinIPAddressScorer : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(DeviceLayer::PlatformMgr().InitChipStack()); }
    void TearDown() override { DeviceLayer::PlatformMgr().Shutdown(); }
};

TEST_F(TestDarwinIPAddressScorer, InitChipStackInstallsAnRFC6724Scorer)
{
    IPAddressScorer * installedScorer = SetIPAddressScorer(nullptr);
    SetIPAddressScorer(installedScorer);
    ASSERT_NE(installedScorer, nullptr);

    Inet::IPAddress address;
    ASSERT_TRUE(Inet::IPAddress::FromString("fdff:aabb:ccdd:1::4", address));
    RFC6724IPAddressScorer rfc6724Scorer;
    EXPECT_EQ(installedScorer->ScoreIPAddress(address, Inet::InterfaceId::Null()),
              rfc6724Scorer.ScoreIPAddress(address, Inet::InterfaceId::Null()));
}

} // namespace
