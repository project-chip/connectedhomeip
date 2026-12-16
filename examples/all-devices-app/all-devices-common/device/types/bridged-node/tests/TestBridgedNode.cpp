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

#include <device/types/bridged-node/BridgedNode.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <device/api/allocator/DynamicEndpointIdAllocator.h>
#include <device/types/oven/impl/LoggingOven.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

#include <set>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

class TestBridgedNode : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext())); }

    void TearDown() override { EXPECT_SUCCESS(mProvider.Shutdown()); }

protected:
    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
    // The device type only forwards the delegate to the cluster's NodeLabel callback; this test
    // does not observe NodeLabel changes, so the default success-only delegate is enough.
    Clusters::BridgedDeviceBasicInformationDelegate mNodeLabelDelegate;
};

TEST_F(TestBridgedNode, TestFullFamilyComposition)
{
    DynamicEndpointIdAllocator allocator;
    BridgedNode bridgedNode(mTimerDelegate, mNodeLabelDelegate, "uniqueId", "nodeLabel");

    // oven with one cavity and a surface
    LoggingOven oven(mTimerDelegate);
    ASSERT_SUCCESS(bridgedNode.Register(allocator.Allocate(), mProvider));
    ASSERT_SUCCESS(oven.Register(allocator, mProvider, EndpointComposition::WithParent(bridgedNode.GetEndpointId())));

    Testing::ReadOperation readOperation(bridgedNode.GetEndpointId(), Descriptor::Id, Descriptor::Attributes::PartsList::Id);

    std::unique_ptr<app::AttributeValueEncoder> encoder = readOperation.StartEncoding();
    ASSERT_SUCCESS(mProvider.ReadAttribute(readOperation.GetRequest(), *encoder));
    ASSERT_SUCCESS(readOperation.FinishEncoding());

    std::vector<chip::Testing::DecodedAttributeData> attributeData;
    ASSERT_SUCCESS(readOperation.GetEncodedIBs().Decode(attributeData));
    ASSERT_EQ(attributeData.size(), 1u);

    Descriptor::Attributes::PartsList::TypeInfo::DecodableType bridgedNodePartsList;
    ASSERT_SUCCESS(app::DataModel::Decode(attributeData[0].dataReader, bridgedNodePartsList));

    std::set<EndpointId> ovenRelatedEndpointIds;
    auto it = bridgedNodePartsList.begin();
    ASSERT_TRUE(it.Next());
    ovenRelatedEndpointIds.insert(it.GetValue());
    ASSERT_TRUE(it.Next());
    ovenRelatedEndpointIds.insert(it.GetValue());
    ASSERT_TRUE(it.Next());
    ovenRelatedEndpointIds.insert(it.GetValue());
    ASSERT_FALSE(it.Next());
    EXPECT_SUCCESS(it.GetStatus());
    EXPECT_EQ(ovenRelatedEndpointIds,
              std::set<EndpointId>({ oven.GetEndpointId(), oven.GetCavity(0).GetEndpointId(), oven.Surface().GetEndpointId() }));

    oven.Unregister(mProvider);
    bridgedNode.Unregister(mProvider);
}

} // namespace
