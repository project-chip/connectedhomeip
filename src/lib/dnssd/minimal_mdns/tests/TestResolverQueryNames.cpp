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
#include <lib/dnssd/Resolver.h>

#include <string>

#include <pw_unit_test/framework.h>

#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/MinimalMdnsServer.h>
#include <lib/dnssd/minimal_mdns/Server.h>
#include <lib/dnssd/minimal_mdns/tests/CheckOnlyServer.h>
#include <lib/dnssd/wire/Parser.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <system/SystemPacketBuffer.h>
#include <transport/raw/tests/NetworkTestHelpers.h>

namespace {

using namespace chip;
using namespace chip::Dnssd;
using namespace mdns::Minimal;
using namespace mdns::Minimal::test;

/// Stands in for the mDNS server and keeps the name of the last query the resolver sent.
class QueryNameRecorder
    : private PoolImpl<ServerBase::EndpointInfo, 0, ObjectPoolMem::kInline, ServerBase::EndpointInfoPoolType::Interface>,
      public ServerBase,
      public ParserDelegate
{
public:
    QueryNameRecorder() : ServerBase(*static_cast<ServerBase::EndpointInfoPoolType *>(this)) {}

    using ServerBase::BroadcastUnicastQuery;

    CHIP_ERROR BroadcastUnicastQuery(System::PacketBufferHandle && data, uint16_t port) override
    {
        BytesRange packet(data->Start(), data->Start() + data->TotalLength());
        VerifyOrReturnError(ParseMdnsPacket(packet, this), CHIP_ERROR_INVALID_ARGUMENT);
        return CHIP_NO_ERROR;
    }

    void OnHeader(ConstHeaderRef & header) override {}
    void OnQuery(const QueryData & data) override { MakePrintableName(mQueryName, data.GetName()); }
    void OnResource(ResourceType type, const ResourceData & data) override {}

    const char * GetQueryName() const { return mQueryName; }
    void ClearQueryName() { mQueryName[0] = '\0'; }

private:
    char mQueryName[128] = "";
};

class TestResolverQueryNames : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(Platform::MemoryInit());
        ASSERT_SUCCESS(sContext.Init());
        GlobalMinimalMdnsServer::Instance().Server().Shutdown();
        GlobalMinimalMdnsServer::Instance().SetReplacementServer(&sServer);
        ASSERT_SUCCESS(Resolver::Instance().Init(sContext.GetUDPEndPointManager()));
    }

    static void TearDownTestSuite()
    {
        Resolver::Instance().Shutdown();
        sContext.Shutdown();
        GlobalMinimalMdnsServer::Instance().SetReplacementServer(nullptr);
        Platform::MemoryShutdown();
    }

    static void ExpectQueryName(DiscoveryType type, const DiscoveryFilter & filter, const char * expectedName)
    {
        DiscoveryContext * context = Platform::New<DiscoveryContext>();
        ASSERT_NE(context, nullptr);

        sServer.ClearQueryName();
        EXPECT_SUCCESS(Resolver::Instance().StartDiscovery(type, filter, *context));
        EXPECT_STREQ(sServer.GetQueryName(), expectedName);

        EXPECT_SUCCESS(Resolver::Instance().StopDiscovery(*context));
        context->Release();
    }

    static void ExpectRejected(DiscoveryType type, const char * instanceName)
    {
        DiscoveryContext * context = Platform::New<DiscoveryContext>();
        ASSERT_NE(context, nullptr);

        sServer.ClearQueryName();
        DiscoveryFilter filter(DiscoveryFilterType::kInstanceName, instanceName);
        EXPECT_EQ(Resolver::Instance().StartDiscovery(type, filter, *context), CHIP_ERROR_INVALID_ARGUMENT);
        EXPECT_STREQ(sServer.GetQueryName(), "");

        EXPECT_SUCCESS(Resolver::Instance().StopDiscovery(*context));
        context->Release();
    }

    static chip::Testing::IOContext sContext;
    static QueryNameRecorder sServer;
};

chip::Testing::IOContext TestResolverQueryNames::sContext;
QueryNameRecorder TestResolverQueryNames::sServer;

constexpr char kInstanceName[] = "A1B2C3D4E5F60718";

TEST_F(TestResolverQueryNames, CommissionerByInstanceName)
{
    ExpectQueryName(DiscoveryType::kCommissionerNode, DiscoveryFilter(DiscoveryFilterType::kInstanceName, kInstanceName),
                    "A1B2C3D4E5F60718._matterd._udp.local.");
}

TEST_F(TestResolverQueryNames, InstanceNameFilterIsRejectedForOperationalDiscovery)
{
    ExpectRejected(DiscoveryType::kOperational, kInstanceName);
}

TEST_F(TestResolverQueryNames, InvalidInstanceNameIsRejected)
{
    const std::string tooLongInstanceName(Commission::kInstanceNameMaxLength + 1, 'A');

    for (const char * name : { tooLongInstanceName.c_str(), "", static_cast<const char *>(nullptr) })
    {
        ExpectRejected(DiscoveryType::kCommissionableNode, name);
        ExpectRejected(DiscoveryType::kCommissionerNode, name);
    }
}

} // namespace
