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

#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/clusters/energy-evse-server/CodegenIntegration.h>
#include <app/clusters/energy-evse-server/tests/MockEvseDelegate.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <data-model-providers/codegen/CodegenDataModelProvider.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::EnergyEvse;
using namespace chip::Testing;

// Mock function for linking
void InitDataModelHandler() {}

namespace {

constexpr EndpointId kTestEndpointId = 1;

struct TestEvseClusterBackwardsCompatibility : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void ExpectCustomStorageMigration(std::optional<uint32_t> existingSessionId, bool rejectWrites)
    {
        TestPersistentStorageDelegate legacyStorage;
        DefaultSafeAttributePersistenceProvider legacy;
        ASSERT_SUCCESS(legacy.Init(&legacyStorage));
        TestServerClusterContext context;
        TestServerClusterContext customContext;
        DefaultEvseStorage customStore;
        customStore.Init(customContext.AttributePersistenceProvider(), kTestEndpointId);
        DefaultEvseStorage defaultStore;
        defaultStore.Init(context.AttributePersistenceProvider(), kTestEndpointId);
        const ConcreteAttributePath path(kTestEndpointId, EnergyEvse::Id, Attributes::SessionID::Id);
        ASSERT_SUCCESS(legacy.WriteScalarValue(path, DataModel::Nullable<uint32_t>(42)));
        if (existingSessionId.has_value())
        {
            ASSERT_SUCCESS(
                customStore.WriteScalarValue(Attributes::SessionID::Id, DataModel::Nullable<uint32_t>(*existingSessionId)));
        }
        customContext.StorageDelegate().SetRejectWrites(rejectWrites);
        auto * previousProvider = GetSafeAttributePersistenceProvider();
        {
            ScopedSafeAttributePersistenceProvider providerOverride(&legacy);

            MockEvseDelegate delegate;
            EnergyEvseCluster::Config config(kTestEndpointId, delegate, Feature::kChargingPreferences, {}, {});
            config.storage = &customStore;
            CodegenEnergyEvseCluster cluster(config);
            delegate.SetCluster(cluster);
            const CHIP_ERROR err = cluster.Startup(context.Get());
            EXPECT_SUCCESS(err);
            if (err == CHIP_NO_ERROR)
            {
                const DataModel::Nullable<uint32_t> expected =
                    rejectWrites ? DataModel::Nullable<uint32_t>() : DataModel::Nullable<uint32_t>(existingSessionId.value_or(42));
                EXPECT_EQ(cluster.GetSessionID(), expected);
                DataModel::Nullable<uint32_t> value;
                EXPECT_EQ(defaultStore.ReadScalarValue(Attributes::SessionID::Id, value),
                          CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
                if (rejectWrites)
                {
                    EXPECT_EQ(customStore.ReadScalarValue(Attributes::SessionID::Id, value),
                              CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
                    EXPECT_SUCCESS(legacy.ReadScalarValue(path, value));
                    EXPECT_EQ(value, DataModel::Nullable<uint32_t>(42));
                }
                else
                {
                    EXPECT_SUCCESS(customStore.ReadScalarValue(Attributes::SessionID::Id, value));
                    EXPECT_EQ(value, expected);
                    EXPECT_EQ(legacy.ReadScalarValue(path, value),
                              existingSessionId.has_value() ? CHIP_NO_ERROR : CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
                }
                cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
            }

            if (rejectWrites)
            {
                customContext.StorageDelegate().SetRejectWrites(false);
                const CHIP_ERROR retryError = cluster.Startup(context.Get());
                EXPECT_SUCCESS(retryError);
                if (retryError == CHIP_NO_ERROR)
                {
                    EXPECT_EQ(cluster.GetSessionID(), DataModel::Nullable<uint32_t>(42));
                    DataModel::Nullable<uint32_t> value;
                    EXPECT_SUCCESS(customStore.ReadScalarValue(Attributes::SessionID::Id, value));
                    EXPECT_EQ(value, DataModel::Nullable<uint32_t>(42));
                    EXPECT_EQ(legacy.ReadScalarValue(path, value), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
                    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
                }
            }
        }
        EXPECT_EQ(GetSafeAttributePersistenceProvider(), previousProvider);
    }
};

TEST_F(TestEvseClusterBackwardsCompatibility, ScopedProviderRestoresNullAfterEarlyReturn)
{
    auto * original = GetSafeAttributePersistenceProvider();
    DefaultSafeAttributePersistenceProvider replacement;
    {
        ScopedSafeAttributePersistenceProvider nullProvider(nullptr);
        auto returnFromOverride = [&] {
            ScopedSafeAttributePersistenceProvider providerOverride(&replacement);
            EXPECT_EQ(GetSafeAttributePersistenceProvider(), &replacement);
            return;
        };
        returnFromOverride();
        EXPECT_EQ(GetSafeAttributePersistenceProvider(), nullptr);
    }
    EXPECT_EQ(GetSafeAttributePersistenceProvider(), original);
}

TEST_F(TestEvseClusterBackwardsCompatibility, ScopedProviderRestoresNonNullAndPreservesSetterContract)
{
    auto * original = GetSafeAttributePersistenceProvider();
    DefaultSafeAttributePersistenceProvider first;
    DefaultSafeAttributePersistenceProvider second;
    {
        ScopedSafeAttributePersistenceProvider firstOverride(&first);
        SetSafeAttributePersistenceProvider(nullptr);
        EXPECT_EQ(GetSafeAttributePersistenceProvider(), &first);
        {
            ScopedSafeAttributePersistenceProvider secondOverride(&second);
            EXPECT_EQ(GetSafeAttributePersistenceProvider(), &second);
        }
        EXPECT_EQ(GetSafeAttributePersistenceProvider(), &first);
        {
            ScopedSafeAttributePersistenceProvider nullOverride(nullptr);
            EXPECT_EQ(GetSafeAttributePersistenceProvider(), nullptr);
        }
        EXPECT_EQ(GetSafeAttributePersistenceProvider(), &first);
    }
    EXPECT_EQ(GetSafeAttributePersistenceProvider(), original);
}

TEST_F(TestEvseClusterBackwardsCompatibility, MigratesIntoCustomStorageBeforeRestoration)
{
    ExpectCustomStorageMigration(std::nullopt, false);
}

TEST_F(TestEvseClusterBackwardsCompatibility, MigrationPreservesExistingCustomStorageValues)
{
    ExpectCustomStorageMigration(17, false);
}

TEST_F(TestEvseClusterBackwardsCompatibility, FailedCustomStorageMigrationRetainsLegacyValueForRetry)
{
    ExpectCustomStorageMigration(std::nullopt, true);
}

TEST_F(TestEvseClusterBackwardsCompatibility, MalformedLegacyScalarDoesNotPreventStartup)
{
    TestPersistentStorageDelegate legacyStorage;
    DefaultSafeAttributePersistenceProvider legacy;
    ASSERT_SUCCESS(legacy.Init(&legacyStorage));
    auto * previousProvider = GetSafeAttributePersistenceProvider();
    {
        ScopedSafeAttributePersistenceProvider providerOverride(&legacy);

        TestServerClusterContext context;
        const uint8_t malformed[] = { 1 };
        EXPECT_SUCCESS(
            legacy.SafeWriteValue({ kTestEndpointId, EnergyEvse::Id, Attributes::ChargingEnabledUntil::Id }, ByteSpan(malformed)));
        EXPECT_SUCCESS(
            legacy.WriteScalarValue({ kTestEndpointId, EnergyEvse::Id, Attributes::RandomizationDelayWindow::Id }, uint32_t(60)));
        MockEvseDelegate delegate;
        CodegenEnergyEvseCluster cluster(
            EnergyEvseCluster::Config(kTestEndpointId, delegate, Feature::kChargingPreferences, {}, {}));
        delegate.SetCluster(cluster);
        for (unsigned boot = 0; boot < 2; ++boot)
        {
            const CHIP_ERROR err = cluster.Startup(context.Get());
            EXPECT_SUCCESS(err);
            if (err == CHIP_NO_ERROR)
            {
                EXPECT_EQ(cluster.GetRandomizationDelayWindow(), 60u);
                EXPECT_EQ(cluster.GetSupplyState(), SupplyStateEnum::kDisabled);
                cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
            }
        }
    }
    EXPECT_EQ(GetSafeAttributePersistenceProvider(), previousProvider);
}

TEST_F(TestEvseClusterBackwardsCompatibility, TestInstanceLifecycle)
{
    // Test 1: Create Instance with all features
    {
        MockEvseDelegate mockDelegate;
        BitMask<Feature> allFeatures(Feature::kChargingPreferences, Feature::kSoCReporting, Feature::kPlugAndCharge, Feature::kRfid,
                                     Feature::kV2x);
        BitMask<OptionalAttributes> optionalAttrs;
        EnergyEvseCluster::OptionalCommandSet optionalCmds;

        Instance instance(kTestEndpointId, mockDelegate, allFeatures, optionalAttrs, optionalCmds);

        // Test initialization (registration)
        EXPECT_EQ(instance.Init(), CHIP_NO_ERROR);

        // Verify cluster is registered in the registry
        auto * registeredCluster =
            CodegenDataModelProvider::Instance().Registry().Get(ConcreteClusterPath(kTestEndpointId, EnergyEvse::Id));
        ASSERT_NE(registeredCluster, nullptr);

        // Test feature checking
        EXPECT_TRUE(instance.HasFeature(Feature::kChargingPreferences));
        EXPECT_TRUE(instance.HasFeature(Feature::kSoCReporting));
        EXPECT_TRUE(instance.HasFeature(Feature::kPlugAndCharge));
        EXPECT_TRUE(instance.HasFeature(Feature::kRfid));
        EXPECT_TRUE(instance.HasFeature(Feature::kV2x));

        // Test shutdown (unregistration)
        instance.Shutdown();

        // Verify cluster is unregistered from the registry
        auto * unregisteredCluster =
            CodegenDataModelProvider::Instance().Registry().Get(ConcreteClusterPath(kTestEndpointId, EnergyEvse::Id));
        EXPECT_EQ(unregisteredCluster, nullptr);
    }

    // Test 2: Instance with no features enabled
    {
        MockEvseDelegate mockDelegate;
        BitMask<Feature> noFeatures;
        BitMask<OptionalAttributes> optionalAttrs;
        EnergyEvseCluster::OptionalCommandSet optionalCmds;

        Instance instance(kTestEndpointId, mockDelegate, noFeatures, optionalAttrs, optionalCmds);

        // Test initialization
        EXPECT_EQ(instance.Init(), CHIP_NO_ERROR);

        // Verify no features are enabled
        EXPECT_FALSE(instance.HasFeature(Feature::kChargingPreferences));
        EXPECT_FALSE(instance.HasFeature(Feature::kSoCReporting));
        EXPECT_FALSE(instance.HasFeature(Feature::kPlugAndCharge));
        EXPECT_FALSE(instance.HasFeature(Feature::kRfid));
        EXPECT_FALSE(instance.HasFeature(Feature::kV2x));

        // Test shutdown
        instance.Shutdown();
    }
}

} // namespace
