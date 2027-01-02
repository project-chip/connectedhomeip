/*
 *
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

// A browse consumer may stop the browse from inside its partial-success callback. These tests deliver a browse result
// and stop the browse from that callback.

#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/Darwin/dnssd/DnssdImpl.h>
#include <pw_unit_test/framework.h>

#include <string>
#include <vector>

using namespace chip;
using namespace chip::Dnssd;

namespace {

constexpr char kType[] = "_matter._tcp.";

struct BrowseOutcome
{
    CHIP_ERROR error;
    size_t serviceCount;
    bool finalBrowse;
};

struct BrowseState
{
    intptr_t browseIdentifier = 0;
    std::vector<BrowseOutcome> outcomes;
    // Set by the partial-success callback when it starts a resolve of the first service it was given.
    bool resolveFromCallback = false;
    // When set, the callback stops the browse first and resolves after.
    bool stopBeforeResolve                = false;
    std::string resolvedInstanceName      = {};
    BrowseContext * resolveCausedByBrowse = nullptr;
    CHIP_ERROR resolveError               = CHIP_NO_ERROR;
};

void OnResolved(void * context, DnssdService * service, const Span<Inet::IPAddress> & addresses, CHIP_ERROR error) {}

void OnBrowsedStopFromCallback(void * context, DnssdService * services, size_t servicesSize, bool finalBrowse, CHIP_ERROR error)
{
    auto * state = static_cast<BrowseState *>(context);
    state->outcomes.push_back({ error, servicesSize, finalBrowse });
    if (finalBrowse)
    {
        return;
    }

    if (state->stopBeforeResolve)
    {
        EXPECT_SUCCESS(ChipDnssdStopBrowse(state->browseIdentifier));
    }

    if (state->resolveFromCallback && servicesSize > 0)
    {
        state->resolvedInstanceName = services[0].mName;
        state->resolveError         = ChipDnssdResolve(&services[0], Inet::InterfaceId::Null(), OnResolved, nullptr);
        auto * resolve = MdnsContexts::GetInstance().GetExistingResolveForInstanceName(state->resolvedInstanceName.c_str());
        state->resolveCausedByBrowse = resolve != nullptr ? resolve->browseThatCausedResolve : nullptr;
    }

    if (!state->stopBeforeResolve)
    {
        // The consumer has what it wanted: stop the browse before returning.
        EXPECT_SUCCESS(ChipDnssdStopBrowse(state->browseIdentifier));
    }
}

class TestDarwinDnssdBrowseStop : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(Platform::MemoryInit());
        ASSERT_SUCCESS(DeviceLayer::PlatformMgr().InitChipStack());
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::PlatformMgr().Shutdown();
        Platform::MemoryShutdown();
    }
};

TEST_F(TestDarwinDnssdBrowseStop, StopFromPartialSuccessCallbackEndsTheBrowseOnce)
{
    BrowseState state;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matter", DnssdServiceProtocol::kDnssdProtocolTcp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsedStopFromCallback, &state, &state.browseIdentifier));
    auto * browse = reinterpret_cast<BrowseContext *>(state.browseIdentifier);
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    // One service, and nothing more coming, so the browse dispatches it, and the callback stops the browse.
    browse->OnBrowse(kDNSServiceFlagsAdd, "browse-stop-1", kType, "local.", kDNSServiceInterfaceIndexAny);

    ASSERT_EQ(state.outcomes.size(), 2u);
    EXPECT_FALSE(state.outcomes[0].finalBrowse);
    EXPECT_EQ(state.outcomes[0].error, CHIP_NO_ERROR);
    EXPECT_EQ(state.outcomes[0].serviceCount, 1u);
    EXPECT_TRUE(state.outcomes[1].finalBrowse);
    EXPECT_EQ(state.outcomes[1].error, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(MdnsContexts::GetInstance().Has(reinterpret_cast<GenericContext *>(state.browseIdentifier)),
              CHIP_ERROR_KEY_NOT_FOUND);
}

TEST_F(TestDarwinDnssdBrowseStop, ResolveFromPartialSuccessCallbackIsTiedToTheBrowse)
{
    BrowseState state;
    state.resolveFromCallback = true;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matter", DnssdServiceProtocol::kDnssdProtocolTcp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsedStopFromCallback, &state, &state.browseIdentifier));
    auto * browse = reinterpret_cast<BrowseContext *>(state.browseIdentifier);
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    browse->OnBrowse(kDNSServiceFlagsAdd, "browse-stop-2", kType, "default.service.arpa.", kDNSServiceInterfaceIndexAny);

    EXPECT_SUCCESS(state.resolveError);
    EXPECT_EQ(state.resolveCausedByBrowse, browse);
    ASSERT_EQ(state.outcomes.size(), 2u);
    EXPECT_TRUE(state.outcomes[1].finalBrowse);
    EXPECT_EQ(state.outcomes[1].error, CHIP_ERROR_CANCELLED);
    // Stopping the browse also cancels the resolves it caused.
    EXPECT_EQ(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(state.resolvedInstanceName.c_str()), nullptr);
}

TEST_F(TestDarwinDnssdBrowseStop, ResolveAfterStopFromPartialSuccessCallbackOutlivesTheBrowse)
{
    BrowseState state;
    state.resolveFromCallback = true;
    state.stopBeforeResolve   = true;
    ASSERT_SUCCESS(ChipDnssdBrowse("_matter", DnssdServiceProtocol::kDnssdProtocolTcp, Inet::IPAddressType::kAny,
                                   Inet::InterfaceId::Null(), OnBrowsedStopFromCallback, &state, &state.browseIdentifier));
    auto * browse = reinterpret_cast<BrowseContext *>(state.browseIdentifier);
    ASSERT_SUCCESS(MdnsContexts::GetInstance().Has(browse));

    browse->OnBrowse(kDNSServiceFlagsAdd, "browse-stop-3", kType, "default.service.arpa.", kDNSServiceInterfaceIndexAny);

    ASSERT_EQ(state.outcomes.size(), 2u);
    EXPECT_TRUE(state.outcomes[1].finalBrowse);
    EXPECT_EQ(state.outcomes[1].error, CHIP_ERROR_CANCELLED);
    EXPECT_SUCCESS(state.resolveError);
    // The browse was gone before the resolve started, so the resolve is not tied to it: a later browse that reuses its
    // address must not cancel this resolve when it stops.
    EXPECT_EQ(state.resolveCausedByBrowse, nullptr);
    EXPECT_NE(MdnsContexts::GetInstance().GetExistingResolveForInstanceName(state.resolvedInstanceName.c_str()), nullptr);
    ChipDnssdResolveNoLongerNeeded(state.resolvedInstanceName.c_str());
}

} // namespace
