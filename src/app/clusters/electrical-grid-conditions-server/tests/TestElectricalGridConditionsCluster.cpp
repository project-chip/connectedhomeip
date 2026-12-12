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

#include <app-common/zap-generated/cluster-objects.h>
#include <app/clusters/electrical-grid-conditions-server/electrical-grid-conditions-server.h>
#include <app/data-model-provider/tests/ReadTesting.h>
#include <app/data-model-provider/tests/WriteTesting.h>
#include <lib/support/CHIPMem.h>
#include <platform/CHIPDeviceLayer.h>
#include <pw_unit_test/framework.h>

#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::ElectricalGridConditions;

namespace {

constexpr EndpointId kTestEndpointId = 1;

class TestElectricalGridConditionsCluster : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR);
        ASSERT_EQ(DeviceLayer::PlatformMgr().InitChipStack(), CHIP_NO_ERROR);
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::PlatformMgr().Shutdown();
        chip::Platform::MemoryShutdown();
    }

protected:
    Delegate mDelegate;
    Instance mInstance{ kTestEndpointId, mDelegate, BitMask<Feature>() };
};

template <typename T>
CHIP_ERROR WriteLocalGenerationAvailable(AttributeAccessInterface & attrAccess, const T & value)
{
    chip::Testing::WriteOperation writeOperation(kTestEndpointId, Id, Attributes::LocalGenerationAvailable::Id);
    AttributeValueDecoder decoder = writeOperation.DecoderFor(value);
    return attrAccess.Write(writeOperation.GetRequest().path, decoder);
}

DataModel::Nullable<bool> ReadLocalGenerationAvailable(AttributeAccessInterface & attrAccess)
{
    chip::Testing::ReadOperation readOperation(kTestEndpointId, Id, Attributes::LocalGenerationAvailable::Id);
    std::unique_ptr<AttributeValueEncoder> encoder = readOperation.StartEncoding();
    EXPECT_EQ(attrAccess.Read(ConcreteReadAttributePath(readOperation.GetRequest().path), *encoder), CHIP_NO_ERROR);
    EXPECT_EQ(readOperation.FinishEncoding(), CHIP_NO_ERROR);

    std::vector<chip::Testing::DecodedAttributeData> attributeData;
    EXPECT_EQ(readOperation.GetEncodedIBs().Decode(attributeData), CHIP_NO_ERROR);
    EXPECT_EQ(attributeData.size(), 1u);

    DataModel::Nullable<bool> value;
    EXPECT_EQ(DataModel::Decode(attributeData[0].dataReader, value), CHIP_NO_ERROR);
    return value;
}

TEST_F(TestElectricalGridConditionsCluster, WriteLocalGenerationAvailable)
{
    AttributeAccessInterface & attrAccess = mInstance;

    EXPECT_EQ(WriteLocalGenerationAvailable(attrAccess, DataModel::MakeNullable(true)), CHIP_NO_ERROR);
    EXPECT_EQ(ReadLocalGenerationAvailable(attrAccess), DataModel::MakeNullable(true));

    EXPECT_EQ(WriteLocalGenerationAvailable(attrAccess, DataModel::MakeNullable(false)), CHIP_NO_ERROR);
    EXPECT_EQ(ReadLocalGenerationAvailable(attrAccess), DataModel::MakeNullable(false));

    EXPECT_EQ(WriteLocalGenerationAvailable(attrAccess, DataModel::Nullable<bool>(DataModel::NullNullable)), CHIP_NO_ERROR);
    EXPECT_TRUE(ReadLocalGenerationAvailable(attrAccess).IsNull());
}

TEST_F(TestElectricalGridConditionsCluster, WriteLocalGenerationAvailableRejectsWrongType)
{
    AttributeAccessInterface & attrAccess = mInstance;

    EXPECT_EQ(WriteLocalGenerationAvailable(attrAccess, DataModel::MakeNullable(true)), CHIP_NO_ERROR);
    EXPECT_NE(WriteLocalGenerationAvailable(attrAccess, static_cast<uint8_t>(0)), CHIP_NO_ERROR);
    EXPECT_EQ(ReadLocalGenerationAvailable(attrAccess), DataModel::MakeNullable(true));
}

} // namespace
