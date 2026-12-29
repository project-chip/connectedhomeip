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

#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

#include <app/clusters/commodity-metering-server/CommodityMeteringCluster.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <app/server-cluster/testing/AttributeTesting.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/CommodityMetering/Attributes.h>
#include <clusters/CommodityMetering/Metadata.h>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::CommodityMetering;
using namespace chip::app::Clusters::CommodityMetering::Attributes;
using namespace chip::Testing;

struct TestCommodityMeteringCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(chip::Platform::MemoryInit()); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestServerClusterContext testContext;
};

} // namespace

TEST_F(TestCommodityMeteringCluster, AttributeListTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ASSERT_SUCCESS(cluster.Startup(testContext.Get()));

    ReadOnlyBufferBuilder<DataModel::AttributeEntry> attributes;
    ASSERT_SUCCESS(cluster.Attributes(ConcreteClusterPath(kRootEndpointId, CommodityMetering::Id), attributes));

    ReadOnlyBufferBuilder<DataModel::AttributeEntry> expected;
    AttributeListBuilder listBuilder(expected);
    ASSERT_SUCCESS(listBuilder.Append(Span(kMandatoryMetadata), {}));
    ASSERT_TRUE(chip::Testing::EqualAttributeSets(attributes.TakeBuffer(), expected.TakeBuffer()));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestCommodityMeteringCluster, ReadDefaultAttributesTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));

    uint16_t revision{};
    ASSERT_SUCCESS(tester.ReadAttribute(ClusterRevision::Id, revision));
    EXPECT_EQ(revision, CommodityMetering::kRevision);

    uint32_t featureMap{};
    ASSERT_SUCCESS(tester.ReadAttribute(FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap, 0u);

    MeteredQuantity::TypeInfo::DecodableType meteredQuantity;
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantity::Id, meteredQuantity));
    EXPECT_TRUE(meteredQuantity.IsNull());

    DataModel::Nullable<uint32_t> timestamp;
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantityTimestamp::Id, timestamp));
    EXPECT_TRUE(timestamp.IsNull());

    DataModel::Nullable<Globals::TariffUnitEnum> tariffUnit;
    ASSERT_SUCCESS(tester.ReadAttribute(TariffUnit::Id, tariffUnit));
    EXPECT_TRUE(tariffUnit.IsNull());

    DataModel::Nullable<uint16_t> maxMeteredQuantities;
    ASSERT_SUCCESS(tester.ReadAttribute(MaximumMeteredQuantities::Id, maxMeteredQuantities));
    EXPECT_TRUE(maxMeteredQuantities.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestCommodityMeteringCluster, MeteredQuantityTimestampTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));

    EXPECT_TRUE(cluster.GetMeteredQuantityTimestamp().IsNull());

    ASSERT_SUCCESS(cluster.SetMeteredQuantityTimestamp(DataModel::MakeNullable<uint32_t>(123456)));
    EXPECT_EQ(cluster.GetMeteredQuantityTimestamp(), DataModel::MakeNullable<uint32_t>(123456));
    EXPECT_TRUE(tester.IsAttributeDirty(MeteredQuantityTimestamp::Id));
    tester.GetDirtyList().clear();

    DataModel::Nullable<uint32_t> readVal;
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantityTimestamp::Id, readVal));
    EXPECT_EQ(readVal, DataModel::MakeNullable<uint32_t>(123456));

    // Setting the same value should not mark the attribute dirty.
    ASSERT_SUCCESS(cluster.SetMeteredQuantityTimestamp(DataModel::MakeNullable<uint32_t>(123456)));
    EXPECT_TRUE(tester.GetDirtyList().empty());

    ASSERT_SUCCESS(cluster.SetMeteredQuantityTimestamp(DataModel::NullNullable));
    EXPECT_TRUE(cluster.GetMeteredQuantityTimestamp().IsNull());
    EXPECT_TRUE(tester.IsAttributeDirty(MeteredQuantityTimestamp::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestCommodityMeteringCluster, TariffUnitTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));

    ASSERT_SUCCESS(cluster.SetTariffUnit(DataModel::MakeNullable(Globals::TariffUnitEnum::kKWh)));
    EXPECT_EQ(cluster.GetTariffUnit(), DataModel::MakeNullable(Globals::TariffUnitEnum::kKWh));

    DataModel::Nullable<Globals::TariffUnitEnum> readVal;
    ASSERT_SUCCESS(tester.ReadAttribute(TariffUnit::Id, readVal));
    EXPECT_EQ(readVal, DataModel::MakeNullable(Globals::TariffUnitEnum::kKWh));

    EXPECT_EQ(cluster.SetTariffUnit(DataModel::MakeNullable(Globals::TariffUnitEnum::kUnknownEnumValue)),
              CHIP_IM_GLOBAL_STATUS(ConstraintError));

    ASSERT_SUCCESS(cluster.SetTariffUnit(DataModel::NullNullable));
    EXPECT_TRUE(cluster.GetTariffUnit().IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestCommodityMeteringCluster, MaximumMeteredQuantitiesTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));

    EXPECT_EQ(cluster.SetMaximumMeteredQuantities(DataModel::MakeNullable<uint16_t>(0)), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_TRUE(cluster.GetMaximumMeteredQuantities().IsNull());

    ASSERT_SUCCESS(cluster.SetMaximumMeteredQuantities(DataModel::MakeNullable<uint16_t>(3)));
    EXPECT_EQ(cluster.GetMaximumMeteredQuantities(), DataModel::MakeNullable<uint16_t>(3));

    DataModel::Nullable<uint16_t> readVal;
    ASSERT_SUCCESS(tester.ReadAttribute(MaximumMeteredQuantities::Id, readVal));
    EXPECT_EQ(readVal, DataModel::MakeNullable<uint16_t>(3));

    ASSERT_SUCCESS(cluster.SetMaximumMeteredQuantities(DataModel::NullNullable));
    EXPECT_TRUE(cluster.GetMaximumMeteredQuantities().IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestCommodityMeteringCluster, MeteredQuantityTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));

    static constexpr uint32_t kIds1[]              = { 1011, 1012 };
    static constexpr uint32_t kIds2[]              = { 1021, 1022, 1023 };
    Structs::MeteredQuantityStruct::Type entries[] = {
        { .tariffComponentIDs = DataModel::List<const uint32_t>(kIds1, MATTER_ARRAY_SIZE(kIds1)), .quantity = 42 },
        { .tariffComponentIDs = DataModel::List<const uint32_t>(kIds2, MATTER_ARRAY_SIZE(kIds2)), .quantity = -7 },
    };

    // Cannot set non-null MeteredQuantity while MaximumMeteredQuantities is null.
    EXPECT_EQ(cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>(entries))),
              CHIP_ERROR_INCORRECT_STATE);

    // Reject list exceeding MaximumMeteredQuantities.
    ASSERT_SUCCESS(cluster.SetMaximumMeteredQuantities(DataModel::MakeNullable<uint16_t>(1)));
    EXPECT_EQ(cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>(entries))),
              CHIP_ERROR_INVALID_LIST_LENGTH);

    // Set valid list.
    ASSERT_SUCCESS(cluster.SetMaximumMeteredQuantities(DataModel::MakeNullable<uint16_t>(2)));
    tester.GetDirtyList().clear();
    ASSERT_SUCCESS(
        cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>(entries))));
    EXPECT_TRUE(tester.IsAttributeDirty(MeteredQuantity::Id));

    MeteredQuantity::TypeInfo::DecodableType readList;
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantity::Id, readList));
    ASSERT_FALSE(readList.IsNull());

    auto it = readList.Value().begin();
    ASSERT_TRUE(it.Next());
    EXPECT_EQ(it.GetValue().quantity, 42);
    ASSERT_TRUE(it.Next());
    EXPECT_EQ(it.GetValue().quantity, -7);
    EXPECT_FALSE(it.Next());
    ASSERT_SUCCESS(it.GetStatus());

    // Setting identical list should not mark dirty.
    tester.GetDirtyList().clear();
    ASSERT_SUCCESS(
        cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>(entries))));
    EXPECT_TRUE(tester.GetDirtyList().empty());

    // Empty list.
    ASSERT_SUCCESS(cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>())));
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantity::Id, readList));
    ASSERT_FALSE(readList.IsNull());
    EXPECT_FALSE(readList.Value().begin().Next());

    // Nullify.
    ASSERT_SUCCESS(cluster.SetMeteredQuantity(DataModel::NullNullable));
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantity::Id, readList));
    EXPECT_TRUE(readList.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestCommodityMeteringCluster, MeteredQuantityReplaceTest)
{
    CommodityMeteringCluster cluster(kRootEndpointId);
    ClusterTester tester(cluster);
    ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext()));
    ASSERT_SUCCESS(cluster.SetMaximumMeteredQuantities(DataModel::MakeNullable<uint16_t>(2)));

    uint32_t ids[]                               = { 1011, 1012 };
    Structs::MeteredQuantityStruct::Type first[] = {
        { .tariffComponentIDs = DataModel::List<const uint32_t>(ids, MATTER_ARRAY_SIZE(ids)), .quantity = 42 },
    };
    ASSERT_SUCCESS(
        cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>(first))));

    // The cluster stores a copy, so changing the source array must not change the attribute.
    ids[0] = 9999;

    MeteredQuantity::TypeInfo::DecodableType readList;
    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantity::Id, readList));
    ASSERT_FALSE(readList.IsNull());
    {
        auto it = readList.Value().begin();
        ASSERT_TRUE(it.Next());
        EXPECT_EQ(it.GetValue().quantity, 42);
        auto idIt = it.GetValue().tariffComponentIDs.begin();
        ASSERT_TRUE(idIt.Next());
        EXPECT_EQ(idIt.GetValue(), 1011u);
        ASSERT_TRUE(idIt.Next());
        EXPECT_EQ(idIt.GetValue(), 1012u);
        EXPECT_FALSE(idIt.Next());
        EXPECT_FALSE(it.Next());
    }

    static constexpr uint32_t kOtherIds[]         = { 2021 };
    Structs::MeteredQuantityStruct::Type second[] = {
        { .tariffComponentIDs = DataModel::List<const uint32_t>(kOtherIds, MATTER_ARRAY_SIZE(kOtherIds)), .quantity = 1 },
        { .tariffComponentIDs = DataModel::List<const uint32_t>(), .quantity = 2 },
    };
    tester.GetDirtyList().clear();
    ASSERT_SUCCESS(
        cluster.SetMeteredQuantity(DataModel::MakeNullable(DataModel::List<Structs::MeteredQuantityStruct::Type>(second))));
    EXPECT_TRUE(tester.IsAttributeDirty(MeteredQuantity::Id));

    ASSERT_SUCCESS(tester.ReadAttribute(MeteredQuantity::Id, readList));
    ASSERT_FALSE(readList.IsNull());
    {
        auto it = readList.Value().begin();
        ASSERT_TRUE(it.Next());
        EXPECT_EQ(it.GetValue().quantity, 1);
        ASSERT_TRUE(it.Next());
        EXPECT_EQ(it.GetValue().quantity, 2);
        EXPECT_FALSE(it.Next());
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}
