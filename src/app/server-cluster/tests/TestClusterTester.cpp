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
#include <pw_unit_test/framework.h>

#include <app/data-model/DecodableList.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

using namespace chip;
using namespace chip::app;

namespace {

constexpr AttributeId kListAttributeId = 1;

class ListCluster : public DefaultServerCluster
{
public:
    // ReadAttribute returns `returnedError` instead of an error from Encode().
    ListCluster(CHIP_ERROR returnedError) : DefaultServerCluster({ 1, 0xFFF1FC01 }), mReturnedError(returnedError) {}

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (uint32_t i = 0; i < 5; i++)
            {
                if (listEncoder.Encode(i) != CHIP_NO_ERROR)
                {
                    return mReturnedError;
                }
            }
            return CHIP_NO_ERROR;
        });
    }

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override
    {
        constexpr DataModel::AttributeEntry kEntries[] = {
            { kListAttributeId, DataModel::AttributeQualityFlags::kListAttribute, Access::Privilege::kView, std::nullopt },
        };
        return AttributeListBuilder(builder).Append(Span(kEntries), {});
    }

private:
    const CHIP_ERROR mReturnedError;
};

struct TestClusterTester : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }
};

TEST_F(TestClusterTester, ReadAttributeFailsIfListIgnoresEncodeError)
{
    ListCluster cluster(CHIP_NO_ERROR);
    Testing::ClusterTester tester(cluster);

    DataModel::DecodableList<uint32_t> list;
    EXPECT_EQ(tester.ReadAttribute(kListAttributeId, list), CHIP_ERROR_INTERNAL);
}

TEST_F(TestClusterTester, ReadAttributeFailsIfListReturnsWrongError)
{
    ListCluster cluster(CHIP_ERROR_INVALID_ARGUMENT);
    Testing::ClusterTester tester(cluster);

    DataModel::DecodableList<uint32_t> list;
    EXPECT_EQ(tester.ReadAttribute(kListAttributeId, list), CHIP_ERROR_INTERNAL);
}

} // namespace
