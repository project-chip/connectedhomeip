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
#include <app/SafeAttributePersistenceProvider.h>
#include <app/clusters/energy-evse-server/CodegenIntegration.h>
#include <app/clusters/energy-evse-server/MigrateEnergyEvseServerStorage.h>
#include <app/clusters/energy-evse-server/tests/MockEvseDelegate.h>
#include <app/persistence/AttributePersistence.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <data-model-providers/codegen/CodegenDataModelProvider.h>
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

class EmptySafeProvider : public SafeAttributePersistenceProvider
{
public:
    CHIP_ERROR SafeWriteValue(const ConcreteAttributePath &, const ByteSpan &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR SafeReadValue(const ConcreteAttributePath &, MutableByteSpan &) override
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }
    CHIP_ERROR SafeDeleteValue(const ConcreteAttributePath &) override { return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND; }
};

class ScopedSafeAttributePersistenceProvider
{
public:
    explicit ScopedSafeAttributePersistenceProvider(SafeAttributePersistenceProvider & provider) :
        mPreviousProvider(GetSafeAttributePersistenceProvider())
    {
        SetSafeAttributePersistenceProvider(&provider);
    }

    ~ScopedSafeAttributePersistenceProvider()
    {
        static EmptySafeProvider fallbackProvider;
        SetSafeAttributePersistenceProvider(mPreviousProvider != nullptr ? mPreviousProvider : &fallbackProvider);
    }

private:
    SafeAttributePersistenceProvider * mPreviousProvider;
};

struct TestEvseClusterBackwardsCompatibility : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }
};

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

TEST_F(TestEvseClusterBackwardsCompatibility, TestMigrateEnergyEvseServerStorageAllScalars)
{
    TestServerClusterContext context;
    DefaultSafeAttributePersistenceProvider safeProvider;
    ASSERT_EQ(safeProvider.Init(&context.StorageDelegate()), CHIP_NO_ERROR);

    ASSERT_EQ(
        safeProvider.WriteScalarValue(ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::ChargingEnabledUntil::Id),
                                      DataModel::Nullable<uint32_t>(1000u)),
        CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::DischargingEnabledUntil::Id),
                  DataModel::Nullable<uint32_t>()),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::MinimumChargeCurrent::Id), int64_t(6000)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::MaximumChargeCurrent::Id), int64_t(32000)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::MaximumDischargeCurrent::Id), int64_t(16000)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id), int64_t(24000)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::RandomizationDelayWindow::Id),
                  static_cast<uint32_t>(300u)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::ApproximateEVEfficiency::Id),
                  DataModel::Nullable<uint16_t>(210u)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::SessionID::Id),
                                            DataModel::Nullable<uint32_t>(99u)),
              CHIP_NO_ERROR);

    bool userMaximumChargeCurrentMigrationFailed = true;
    EXPECT_EQ(MigrateEnergyEvseServerStorage(kTestEndpointId, safeProvider, context.AttributePersistenceProvider(),
                                             &userMaximumChargeCurrentMigrationFailed),
              CHIP_NO_ERROR);
    EXPECT_FALSE(userMaximumChargeCurrentMigrationFailed);

    AttributePersistence persistence(context.AttributePersistenceProvider());

    DataModel::Nullable<uint32_t> chargingEnabledUntil;
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::ChargingEnabledUntil::Id), chargingEnabledUntil,
        DataModel::Nullable<uint32_t>(0u)));
    ASSERT_FALSE(chargingEnabledUntil.IsNull());
    EXPECT_EQ(chargingEnabledUntil.Value(), 1000u);

    DataModel::Nullable<uint32_t> dischargingEnabledUntil(123u);
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::DischargingEnabledUntil::Id), dischargingEnabledUntil,
        DataModel::Nullable<uint32_t>(123u)));
    EXPECT_TRUE(dischargingEnabledUntil.IsNull());

    int64_t current = 0;
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::MinimumChargeCurrent::Id), current, int64_t(0)));
    EXPECT_EQ(current, 6000);
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::MaximumChargeCurrent::Id), current, int64_t(0)));
    EXPECT_EQ(current, 32000);
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::MaximumDischargeCurrent::Id), current, int64_t(0)));
    EXPECT_EQ(current, 16000);

    MockEvseDelegate mockDelegate;
    BitMask<Feature> features(Feature::kChargingPreferences);
    BitMask<OptionalAttributes> optionalAttrs(OptionalAttributes::kSupportsUserMaximumChargingCurrent,
                                              OptionalAttributes::kSupportsRandomizationWindow,
                                              OptionalAttributes::kSupportsApproximateEvEfficiency);
    EnergyEvseCluster cluster(EnergyEvseCluster::Config(kTestEndpointId, mockDelegate, features, optionalAttrs, {}));
    mockDelegate.SetCluster(cluster);
    ASSERT_EQ(cluster.Startup(context.Get()), CHIP_NO_ERROR);

    EXPECT_EQ(cluster.GetUserMaximumChargeCurrent(), 24000);
    EXPECT_EQ(cluster.GetRandomizationDelayWindow(), 300u);
    ASSERT_FALSE(cluster.GetApproximateEVEfficiency().IsNull());
    EXPECT_EQ(cluster.GetApproximateEVEfficiency().Value(), 210u);
    ASSERT_FALSE(cluster.GetSessionID().IsNull());
    EXPECT_EQ(cluster.GetSessionID().Value(), 99u);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestEvseClusterBackwardsCompatibility, TestMigrateEnergyEvseServerStorageDoesNotOverwriteExisting)
{
    TestServerClusterContext context;
    DefaultSafeAttributePersistenceProvider safeProvider;
    ASSERT_EQ(safeProvider.Init(&context.StorageDelegate()), CHIP_NO_ERROR);

    AttributePersistence persistence(context.AttributePersistenceProvider());
    ASSERT_EQ(persistence.StoreNativeEndianValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id), int64_t(16000)),
              CHIP_NO_ERROR);

    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id), int64_t(8000)),
              CHIP_NO_ERROR);

    bool userMaximumChargeCurrentMigrationFailed = true;
    EXPECT_EQ(MigrateEnergyEvseServerStorage(kTestEndpointId, safeProvider, context.AttributePersistenceProvider(),
                                             &userMaximumChargeCurrentMigrationFailed),
              CHIP_NO_ERROR);
    EXPECT_FALSE(userMaximumChargeCurrentMigrationFailed);

    int64_t userMax = 0;
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id), userMax, int64_t(0)));
    EXPECT_EQ(userMax, 16000);
}

TEST_F(TestEvseClusterBackwardsCompatibility, TestMigrateEnergyEvseServerStorageEmptySource)
{
    TestServerClusterContext context;
    DefaultSafeAttributePersistenceProvider safeProvider;
    ASSERT_EQ(safeProvider.Init(&context.StorageDelegate()), CHIP_NO_ERROR);

    bool userMaximumChargeCurrentMigrationFailed = true;
    EXPECT_EQ(MigrateEnergyEvseServerStorage(kTestEndpointId, safeProvider, context.AttributePersistenceProvider(),
                                             &userMaximumChargeCurrentMigrationFailed),
              CHIP_NO_ERROR);
    EXPECT_FALSE(userMaximumChargeCurrentMigrationFailed);
}

TEST_F(TestEvseClusterBackwardsCompatibility, TestCodegenStartupContinuesWhenMigrationFails)
{
    TestServerClusterContext context;
    DefaultSafeAttributePersistenceProvider safeProvider;
    ASSERT_EQ(safeProvider.Init(&context.StorageDelegate()), CHIP_NO_ERROR);

    const uint8_t malformed[2] = { 0x01, 0x02 };
    ASSERT_EQ(
        safeProvider.SafeWriteValue(ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::ChargingEnabledUntil::Id),
                                    ByteSpan(malformed)),
        CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::UserMaximumChargeCurrent::Id), int64_t(20000)),
              CHIP_NO_ERROR);
    ASSERT_EQ(safeProvider.WriteScalarValue(
                  ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::RandomizationDelayWindow::Id),
                  static_cast<uint32_t>(450u)),
              CHIP_NO_ERROR);

    ScopedSafeAttributePersistenceProvider safeProviderScope(safeProvider);

    MockEvseDelegate mockDelegate;
    BitMask<Feature> features(Feature::kChargingPreferences);
    BitMask<OptionalAttributes> optionalAttrs(OptionalAttributes::kSupportsUserMaximumChargingCurrent,
                                              OptionalAttributes::kSupportsRandomizationWindow);
    Instance instance(kTestEndpointId, mockDelegate, features, optionalAttrs, {});

    ASSERT_EQ(instance.GetCluster().Startup(context.Get()), CHIP_NO_ERROR);
    EXPECT_EQ(instance.GetUserMaximumChargeCurrent(), 20000);
    EXPECT_EQ(instance.GetRandomizationDelayWindow(), 450u);

    ASSERT_EQ(instance.SetRandomizationDelayWindow(60u), CHIP_NO_ERROR);
    AttributePersistence persistence(context.AttributePersistenceProvider());
    uint32_t storedWindow = 0;
    EXPECT_TRUE(persistence.LoadNativeEndianValue(
        ConcreteAttributePath(kTestEndpointId, EnergyEvse::Id, Attributes::RandomizationDelayWindow::Id), storedWindow,
        uint32_t(0)));
    EXPECT_EQ(storedWindow, 60u);

    instance.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
