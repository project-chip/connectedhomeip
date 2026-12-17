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

#include <app/clusters/application-basic-server/ApplicationBasicCluster.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/ApplicationBasic/Attributes.h>
#include <clusters/ApplicationBasic/Metadata.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <list>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ApplicationBasic;
using namespace chip::Testing;

namespace {

constexpr EndpointId kTestEndpointId    = 1;
constexpr uint16_t kTestCatalogVendorId = 0xFFF2;
constexpr char kTestApplicationId[]     = "test.application";

class MockApplicationBasicDelegate : public ApplicationBasic::Delegate
{
public:
    MockApplicationBasicDelegate() : ApplicationBasic::Delegate(kTestCatalogVendorId, kTestApplicationId) {}

    CHIP_ERROR HandleGetVendorName(AttributeValueEncoder & encoder) override { return encoder.Encode("Test Vendor"_span); }
    uint16_t HandleGetVendorId() override { return 0xFFF1; }
    CHIP_ERROR HandleGetApplicationName(AttributeValueEncoder & encoder) override { return encoder.Encode("Test App"_span); }
    uint16_t HandleGetProductId() override { return 0x8001; }
    CHIP_ERROR HandleGetApplicationVersion(AttributeValueEncoder & encoder) override { return encoder.Encode("1.2.3"_span); }
    CHIP_ERROR HandleGetAllowedVendorList(AttributeValueEncoder & encoder) override
    {
        return encoder.EncodeList([this](const auto & listEncoder) -> CHIP_ERROR {
            for (uint16_t vendor : allowedVendors)
            {
                ReturnErrorOnFailure(listEncoder.Encode(vendor));
            }
            return CHIP_NO_ERROR;
        });
    }
    std::list<uint16_t> GetAllowedVendorList() override { return allowedVendors; }

    std::list<uint16_t> allowedVendors{ 0xFFF1, 456 };
};

struct TestApplicationBasicCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    MockApplicationBasicDelegate mDelegate;
    ApplicationBasicCluster mCluster{ kTestEndpointId, mDelegate,
                                      ApplicationBasicCluster::Config{
                                          .optionalAttributes = ApplicationBasicCluster::OptionalAttributeSet()
                                                                    .Set<Attributes::VendorName::Id>()
                                                                    .Set<Attributes::VendorID::Id>()
                                                                    .Set<Attributes::ProductID::Id>(),
                                      } };
    ClusterTester mClusterTester{ mCluster };
};

TEST_F(TestApplicationBasicCluster, AttributeListWithoutOptionalAttributes)
{
    ApplicationBasicCluster cluster(kTestEndpointId, mDelegate);

    EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                        {
                                            Attributes::ApplicationName::kMetadataEntry,
                                            Attributes::Application::kMetadataEntry,
                                            Attributes::Status::kMetadataEntry,
                                            Attributes::ApplicationVersion::kMetadataEntry,
                                            Attributes::AllowedVendorList::kMetadataEntry,
                                        }));
}

TEST_F(TestApplicationBasicCluster, AttributeListWithAllOptionalAttributes)
{
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        {
                                            Attributes::VendorName::kMetadataEntry,
                                            Attributes::VendorID::kMetadataEntry,
                                            Attributes::ApplicationName::kMetadataEntry,
                                            Attributes::ProductID::kMetadataEntry,
                                            Attributes::Application::kMetadataEntry,
                                            Attributes::Status::kMetadataEntry,
                                            Attributes::ApplicationVersion::kMetadataEntry,
                                            Attributes::AllowedVendorList::kMetadataEntry,
                                        }));
}

TEST_F(TestApplicationBasicCluster, AttributeListWithOneOptionalAttribute)
{
    ApplicationBasicCluster cluster(
        kTestEndpointId, mDelegate,
        ApplicationBasicCluster::Config{
            .optionalAttributes = ApplicationBasicCluster::OptionalAttributeSet().Set<Attributes::ProductID::Id>(),
        });

    EXPECT_TRUE(IsAttributesListEqualTo(cluster,
                                        {
                                            Attributes::ApplicationName::kMetadataEntry,
                                            Attributes::ProductID::kMetadataEntry,
                                            Attributes::Application::kMetadataEntry,
                                            Attributes::Status::kMetadataEntry,
                                            Attributes::ApplicationVersion::kMetadataEntry,
                                            Attributes::AllowedVendorList::kMetadataEntry,
                                        }));
}

TEST_F(TestApplicationBasicCluster, ReadGlobalAttributes)
{
    uint16_t clusterRevision = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision));
    EXPECT_EQ(clusterRevision, ApplicationBasic::kRevision);

    uint32_t featureMap = 1;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap, 0u);
}

TEST_F(TestApplicationBasicCluster, ReadStringAndIdAttributesFromDelegate)
{
    Attributes::VendorName::TypeInfo::DecodableType vendorName;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::VendorName::Id, vendorName));
    EXPECT_TRUE(vendorName.data_equal("Test Vendor"_span));

    Attributes::VendorID::TypeInfo::DecodableType vendorId{};
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::VendorID::Id, vendorId));
    EXPECT_EQ(to_underlying(vendorId), 0xFFF1u);

    Attributes::ApplicationName::TypeInfo::DecodableType applicationName;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ApplicationName::Id, applicationName));
    EXPECT_TRUE(applicationName.data_equal("Test App"_span));

    Attributes::ProductID::TypeInfo::DecodableType productId = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ProductID::Id, productId));
    EXPECT_EQ(productId, 0x8001u);

    Attributes::ApplicationVersion::TypeInfo::DecodableType applicationVersion;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ApplicationVersion::Id, applicationVersion));
    EXPECT_TRUE(applicationVersion.data_equal("1.2.3"_span));
}

TEST_F(TestApplicationBasicCluster, ReadApplicationReturnsCatalogVendorApp)
{
    Attributes::Application::TypeInfo::DecodableType application;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Application::Id, application));
    EXPECT_EQ(application.catalogVendorID, kTestCatalogVendorId);
    EXPECT_TRUE(application.applicationID.data_equal(CharSpan::fromCharString(kTestApplicationId)));
}

TEST_F(TestApplicationBasicCluster, ReadStatusFollowsSetApplicationStatus)
{
    Attributes::Status::TypeInfo::DecodableType status = ApplicationStatusEnum::kUnknownEnumValue;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Status::Id, status));
    EXPECT_EQ(status, ApplicationStatusEnum::kStopped);

    mDelegate.SetApplicationStatus(ApplicationStatusEnum::kActiveVisibleFocus);
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Status::Id, status));
    EXPECT_EQ(status, ApplicationStatusEnum::kActiveVisibleFocus);
}

TEST_F(TestApplicationBasicCluster, ReadAllowedVendorList)
{
    Attributes::AllowedVendorList::TypeInfo::DecodableType allowedVendorList;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AllowedVendorList::Id, allowedVendorList));

    std::vector<uint16_t> vendors;
    auto it = allowedVendorList.begin();
    while (it.Next())
    {
        vendors.push_back(to_underlying(it.GetValue()));
    }
    ASSERT_SUCCESS(it.GetStatus());
    EXPECT_EQ(vendors, (std::vector<uint16_t>{ 0xFFF1, 456 }));
}

TEST_F(TestApplicationBasicCluster, ReadEmptyAllowedVendorList)
{
    mDelegate.allowedVendors.clear();

    Attributes::AllowedVendorList::TypeInfo::DecodableType allowedVendorList;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::AllowedVendorList::Id, allowedVendorList));

    size_t count = 1;
    ASSERT_SUCCESS(allowedVendorList.ComputeSize(&count));
    EXPECT_EQ(count, 0u);
}

TEST_F(TestApplicationBasicCluster, NotifyAttributeChangedReportsStatus)
{
    const ConcreteClusterPath path(kTestEndpointId, ApplicationBasic::Id);
    const DataVersion initialVersion = mCluster.GetDataVersion(path);
    EXPECT_FALSE(mClusterTester.IsAttributeDirty(Attributes::Status::Id));

    mDelegate.SetApplicationStatus(ApplicationStatusEnum::kActiveHidden);
    mCluster.NotifyAttributeChanged(Attributes::Status::Id);

    EXPECT_TRUE(mClusterTester.IsAttributeDirty(Attributes::Status::Id));
    EXPECT_NE(mCluster.GetDataVersion(path), initialVersion);
}

TEST_F(TestApplicationBasicCluster, DelegateMatchesCatalogVendorApp)
{
    ApplicationBasicApplicationType application;
    application.catalogVendorID = kTestCatalogVendorId;
    application.applicationID   = CharSpan::fromCharString(kTestApplicationId);
    EXPECT_TRUE(mDelegate.Matches(application));

    application.catalogVendorID = kTestCatalogVendorId + 1;
    EXPECT_FALSE(mDelegate.Matches(application));

    application.catalogVendorID = kTestCatalogVendorId;
    application.applicationID   = "other.application"_span;
    EXPECT_FALSE(mDelegate.Matches(application));
}

} // namespace
