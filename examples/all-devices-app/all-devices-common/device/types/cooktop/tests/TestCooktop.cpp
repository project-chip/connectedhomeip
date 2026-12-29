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

#include <device/types/cooktop/impl/LoggingCooktop.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/Descriptor/ClusterId.h>
#include <clusters/OnOff/ClusterId.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <device/api/allocator/ConsecutiveEndpointIdAllocator.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

#include <algorithm>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

std::vector<ClusterId> GetServerClusters(CodeDrivenDataModelProvider & provider, EndpointId endpoint)
{
    ReadOnlyBufferBuilder<DataModel::ServerClusterEntry> builder;
    EXPECT_SUCCESS(provider.ServerClusters(endpoint, builder));
    std::vector<ClusterId> clusters;
    for (const auto & entry : builder.TakeBuffer())
    {
        clusters.push_back(entry.clusterId);
    }
    std::sort(clusters.begin(), clusters.end());
    return clusters;
}

size_t GetEndpointCount(CodeDrivenDataModelProvider & provider)
{
    ReadOnlyBufferBuilder<DataModel::EndpointEntry> builder;
    EXPECT_SUCCESS(provider.Endpoints(builder));
    return builder.TakeBuffer().size();
}

class RecordingCooktop : public OnOffDelegate, public Cooktop
{
public:
    explicit RecordingCooktop(TimerDelegate & timerDelegate) : Cooktop(timerDelegate, *this) {}

    void OnOffStartup(bool on) override { startupCount++; }
    void OnOnOffChanged(bool on) override
    {
        changeCount++;
        lastValue = on;
    }

    size_t startupCount = 0;
    size_t changeCount  = 0;
    bool lastValue      = false;

protected:
    CHIP_ERROR RegisterParts(EndpointIdAllocator &, CodeDrivenDataModelProvider &) override { return CHIP_NO_ERROR; }
    void UnregisterParts(CodeDrivenDataModelProvider &) override {}
};

class TestCooktop : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext())); }
    void TearDown() override { EXPECT_SUCCESS(mProvider.Shutdown()); }

protected:
    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
};

TEST_F(TestCooktop, CooktopEndpointHasOffOnlyOnOff)
{
    LoggingCooktop cooktop(mTimerDelegate);
    ConsecutiveEndpointIdAllocator allocator;
    ASSERT_SUCCESS(cooktop.Register(allocator, mProvider));

    EXPECT_EQ(GetServerClusters(mProvider, cooktop.GetEndpointId()), (std::vector<ClusterId>{ OnOff::Id, Descriptor::Id }));
    EXPECT_EQ(cooktop.OnOffCluster().GetFeatureMap(), BitMask<OnOff::Feature>(OnOff::Feature::kOffOnly));

    cooktop.Unregister(mProvider);
}

TEST_F(TestCooktop, CookSurfaceEndpointsExcludeIdentify)
{
    LoggingCooktop cooktop(mTimerDelegate);
    ConsecutiveEndpointIdAllocator allocator;
    ASSERT_SUCCESS(cooktop.Register(allocator, mProvider));

    const std::vector<ClusterId> expectedClusters{ OnOff::Id, Descriptor::Id };
    EXPECT_EQ(GetServerClusters(mProvider, cooktop.Surface1().GetEndpointId()), expectedClusters);
    EXPECT_EQ(GetServerClusters(mProvider, cooktop.Surface2().GetEndpointId()), expectedClusters);

    cooktop.Unregister(mProvider);
}

TEST_F(TestCooktop, CanRegisterAgainAfterUnregister)
{
    LoggingCooktop cooktop(mTimerDelegate);
    ConsecutiveEndpointIdAllocator allocator;
    ASSERT_SUCCESS(cooktop.Register(allocator, mProvider));

    cooktop.Unregister(mProvider);
    EXPECT_EQ(GetEndpointCount(mProvider), 0u);

    ConsecutiveEndpointIdAllocator secondAllocator;
    ASSERT_SUCCESS(cooktop.Register(secondAllocator, mProvider));
    cooktop.Unregister(mProvider);
}

TEST_F(TestCooktop, OnOffDelegateIsNotifiedOfStartupAndChanges)
{
    RecordingCooktop cooktop(mTimerDelegate);
    ConsecutiveEndpointIdAllocator allocator;
    ASSERT_SUCCESS(cooktop.Register(allocator, mProvider));
    EXPECT_EQ(cooktop.startupCount, 1u);
    EXPECT_EQ(cooktop.changeCount, 0u);

    ASSERT_SUCCESS(cooktop.OnOffCluster().SetOnOff(true));
    EXPECT_EQ(cooktop.changeCount, 1u);
    EXPECT_TRUE(cooktop.lastValue);

    ASSERT_SUCCESS(cooktop.OnOffCluster().SetOnOff(false));
    EXPECT_EQ(cooktop.changeCount, 2u);
    EXPECT_FALSE(cooktop.lastValue);

    cooktop.Unregister(mProvider);
}

TEST_F(TestCooktop, OnOffDelegateIsDetachedOnUnregisterAndAttachedAgainOnRegister)
{
    RecordingCooktop cooktop(mTimerDelegate);
    ConsecutiveEndpointIdAllocator allocator;
    ASSERT_SUCCESS(cooktop.Register(allocator, mProvider));
    EXPECT_TRUE(cooktop.IsInList());

    cooktop.Unregister(mProvider);
    EXPECT_FALSE(cooktop.IsInList());

    ConsecutiveEndpointIdAllocator secondAllocator;
    ASSERT_SUCCESS(cooktop.Register(secondAllocator, mProvider));
    EXPECT_TRUE(cooktop.IsInList());
    EXPECT_EQ(cooktop.startupCount, 2u);

    ASSERT_SUCCESS(cooktop.OnOffCluster().SetOnOff(true));
    EXPECT_EQ(cooktop.changeCount, 1u);
    EXPECT_TRUE(cooktop.lastValue);

    cooktop.Unregister(mProvider);
    EXPECT_FALSE(cooktop.IsInList());
}

} // namespace
