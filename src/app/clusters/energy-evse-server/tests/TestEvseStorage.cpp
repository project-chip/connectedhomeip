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

#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/clusters/energy-evse-server/EnergyEvseCluster.h>
#include <app/clusters/energy-evse-server/EvseStorage.h>
#include <app/clusters/energy-evse-server/MigrateEnergyEvseServerStorage.h>
#include <app/clusters/energy-evse-server/tests/MockEvseDelegate.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::EnergyEvse;
using namespace chip::app::Clusters::EnergyEvse::Attributes;

namespace {

class FailingDeleteSafeAttributePersistenceProvider : public DefaultSafeAttributePersistenceProvider
{
public:
    bool failDelete = false;

    CHIP_ERROR SafeDeleteValue(const ConcreteAttributePath & aPath) override
    {
        if (failDelete)
        {
            return CHIP_ERROR_PERSISTED_STORAGE_FAILED;
        }
        return DefaultSafeAttributePersistenceProvider::SafeDeleteValue(aPath);
    }
};

class TestEvseStorage : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override
    {
        store.Init(context.AttributePersistenceProvider(), 1);
        otherEndpoint.Init(context.AttributePersistenceProvider(), 2);
        ASSERT_SUCCESS(legacy.Init(&context.StorageDelegate()));
    }

protected:
    Testing::TestServerClusterContext context;
    DefaultEvseStorage store;
    DefaultEvseStorage otherEndpoint;
    DefaultSafeAttributePersistenceProvider legacy;
};

TEST_F(TestEvseStorage, ScalarsAndNullsAreIsolatedByEndpoint)
{
    ASSERT_SUCCESS(store.WriteScalarValue(UserMaximumChargeCurrent::Id, int64_t(32000)));
    ASSERT_SUCCESS(otherEndpoint.WriteScalarValue(UserMaximumChargeCurrent::Id, int64_t(16000)));
    int64_t current = 0;
    ASSERT_SUCCESS(store.ReadScalarValue(UserMaximumChargeCurrent::Id, current));
    EXPECT_EQ(current, 32000);
    ASSERT_SUCCESS(otherEndpoint.ReadScalarValue(UserMaximumChargeCurrent::Id, current));
    EXPECT_EQ(current, 16000);

    DataModel::Nullable<uint32_t> deadline;
    ASSERT_SUCCESS(store.WriteScalarValue(ChargingEnabledUntil::Id, deadline));
    deadline.SetNonNull(123);
    ASSERT_SUCCESS(store.ReadScalarValue(ChargingEnabledUntil::Id, deadline));
    EXPECT_TRUE(deadline.IsNull());
    ASSERT_SUCCESS(store.WriteScalarValue(ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(456)));
    ASSERT_SUCCESS(store.ReadScalarValue(ChargingEnabledUntil::Id, deadline));
    EXPECT_EQ(deadline, DataModel::Nullable<uint32_t>(456));
}

TEST_F(TestEvseStorage, FailedReadsPreserveOutput)
{
    int64_t current = 123;
    EXPECT_EQ(store.ReadScalarValue(UserMaximumChargeCurrent::Id, current), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    EXPECT_EQ(current, 123);
    const uint8_t truncated[] = { 1, 2 };
    ASSERT_SUCCESS(store.WriteValue(UserMaximumChargeCurrent::Id, ByteSpan(truncated)));
    EXPECT_EQ(store.ReadScalarValue(UserMaximumChargeCurrent::Id, current), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(current, 123);
}

TEST_F(TestEvseStorage, MigrationPreservesNullsAndExistingDestination)
{
    const ConcreteAttributePath deadline(1, Id, ChargingEnabledUntil::Id);
    const ConcreteAttributePath current(1, Id, UserMaximumChargeCurrent::Id);
    ASSERT_SUCCESS(legacy.WriteScalarValue(deadline, DataModel::Nullable<uint32_t>()));
    ASSERT_SUCCESS(legacy.WriteScalarValue(current, int64_t(32000)));
    ASSERT_SUCCESS(store.WriteScalarValue(UserMaximumChargeCurrent::Id, int64_t(16000)));
    ASSERT_SUCCESS(MigrateEnergyEvseServerStorage(1, legacy, store));
    ASSERT_SUCCESS(MigrateEnergyEvseServerStorage(1, legacy, store));
    int64_t value = 0;
    ASSERT_SUCCESS(store.ReadScalarValue(UserMaximumChargeCurrent::Id, value));
    EXPECT_EQ(value, 16000);
    DataModel::Nullable<uint32_t> until(1);
    ASSERT_SUCCESS(store.ReadScalarValue(ChargingEnabledUntil::Id, until));
    EXPECT_TRUE(until.IsNull());
    EXPECT_EQ(legacy.ReadScalarValue(deadline, until), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    EXPECT_EQ(otherEndpoint.ReadScalarValue(UserMaximumChargeCurrent::Id, value), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
}

TEST_F(TestEvseStorage, MigratesEveryLegacyScalar)
{
    auto migrate = [&](AttributeId id, auto expected) {
        const ConcreteAttributePath path(1, Id, id);
        ASSERT_SUCCESS(legacy.WriteScalarValue(path, expected));
        ASSERT_SUCCESS(MigrateEnergyEvseServerStorage(1, legacy, store));
        decltype(expected) actual{};
        ASSERT_SUCCESS(store.ReadScalarValue(id, actual));
        EXPECT_EQ(actual, expected);
        EXPECT_EQ(legacy.ReadScalarValue(path, actual), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    };
    migrate(ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(123));
    migrate(DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
    migrate(MinimumChargeCurrent::Id, int64_t(6000));
    migrate(MaximumChargeCurrent::Id, int64_t(32000));
    migrate(MaximumDischargeCurrent::Id, int64_t(16000));
    migrate(UserMaximumChargeCurrent::Id, int64_t(20000));
    migrate(RandomizationDelayWindow::Id, uint32_t(60));
    migrate(ApproximateEVEfficiency::Id, DataModel::Nullable<uint16_t>());
    migrate(SessionID::Id, DataModel::Nullable<uint32_t>(42));
}

TEST_F(TestEvseStorage, InvalidStoredSettingsKeepDefaults)
{
    ASSERT_SUCCESS(store.WriteScalarValue(UserMaximumChargeCurrent::Id, int64_t(-1)));
    ASSERT_SUCCESS(store.WriteScalarValue(RandomizationDelayWindow::Id, uint32_t(0xFFFFFFFF)));
    MockEvseDelegate delegate;
    EnergyEvseCluster cluster(EnergyEvseCluster::Config(1, delegate, Feature::kChargingPreferences, {}, {}));
    const auto defaultCurrent = cluster.GetUserMaximumChargeCurrent();
    const auto defaultWindow  = cluster.GetRandomizationDelayWindow();
    ASSERT_SUCCESS(cluster.Startup(context.Get()));
    EXPECT_EQ(cluster.GetUserMaximumChargeCurrent(), defaultCurrent);
    EXPECT_EQ(cluster.GetRandomizationDelayWindow(), defaultWindow);
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestEvseStorage, MalformedLegacyDeadlineDoesNotBlockOtherScalars)
{
    const ConcreteAttributePath path(1, Id, ChargingEnabledUntil::Id);
    const uint8_t truncated[] = { 1 };
    ASSERT_SUCCESS(legacy.SafeWriteValue(path, ByteSpan(truncated)));
    ASSERT_SUCCESS(legacy.WriteScalarValue({ 1, Id, RandomizationDelayWindow::Id }, uint32_t(60)));
    ASSERT_SUCCESS(legacy.WriteScalarValue({ 1, Id, SessionID::Id }, DataModel::Nullable<uint32_t>(42)));

    EXPECT_EQ(MigrateEnergyEvseServerStorage(1, legacy, store), CHIP_ERROR_HAD_FAILURES);
    uint32_t window;
    ASSERT_SUCCESS(store.ReadScalarValue(RandomizationDelayWindow::Id, window));
    EXPECT_EQ(window, 60u);
    DataModel::Nullable<uint32_t> session;
    ASSERT_SUCCESS(store.ReadScalarValue(SessionID::Id, session));
    EXPECT_EQ(session, DataModel::Nullable<uint32_t>(42));
    EXPECT_EQ(store.ReadScalarValue(ChargingEnabledUntil::Id, window), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    uint8_t buffer[sizeof(uint32_t)];
    MutableByteSpan raw(buffer);
    ASSERT_SUCCESS(legacy.SafeReadValue(path, raw));
    EXPECT_EQ(raw.size(), sizeof(truncated));

    ASSERT_SUCCESS(legacy.WriteScalarValue(path, DataModel::Nullable<uint32_t>(123)));
    ASSERT_SUCCESS(MigrateEnergyEvseServerStorage(1, legacy, store));
    DataModel::Nullable<uint32_t> deadline;
    ASSERT_SUCCESS(store.ReadScalarValue(ChargingEnabledUntil::Id, deadline));
    EXPECT_EQ(deadline, DataModel::Nullable<uint32_t>(123));
}

TEST_F(TestEvseStorage, OversizedLegacyDeadlineDoesNotBlockOtherScalars)
{
    const uint8_t oversized[8] = {};
    ASSERT_SUCCESS(legacy.SafeWriteValue({ 1, Id, ChargingEnabledUntil::Id }, ByteSpan(oversized)));
    ASSERT_SUCCESS(legacy.WriteScalarValue({ 1, Id, SessionID::Id }, DataModel::Nullable<uint32_t>(42)));

    EXPECT_EQ(MigrateEnergyEvseServerStorage(1, legacy, store), CHIP_ERROR_HAD_FAILURES);
    DataModel::Nullable<uint32_t> session;
    ASSERT_SUCCESS(store.ReadScalarValue(SessionID::Id, session));
    EXPECT_EQ(session, DataModel::Nullable<uint32_t>(42));
}

TEST_F(TestEvseStorage, MigrationCanRetryFailedDestinationWrite)
{
    const ConcreteAttributePath path(1, Id, ChargingEnabledUntil::Id);
    ASSERT_SUCCESS(legacy.WriteScalarValue(path, DataModel::Nullable<uint32_t>(123)));
    ASSERT_SUCCESS(legacy.WriteScalarValue({ 1, Id, RandomizationDelayWindow::Id }, uint32_t(60)));
    context.StorageDelegate().AddPoisonKey(DefaultStorageKeyAllocator::AttributeValue(1, Id, ChargingEnabledUntil::Id).KeyName(),
                                           -1, 0);
    EXPECT_EQ(MigrateEnergyEvseServerStorage(1, legacy, store), CHIP_ERROR_HAD_FAILURES);
    uint32_t window;
    ASSERT_SUCCESS(store.ReadScalarValue(RandomizationDelayWindow::Id, window));
    EXPECT_EQ(window, 60u);
    context.StorageDelegate().ClearPoisonKeys();
    DataModel::Nullable<uint32_t> value;
    ASSERT_SUCCESS(legacy.ReadScalarValue(path, value));
    EXPECT_EQ(value, DataModel::Nullable<uint32_t>(123));
    ASSERT_SUCCESS(MigrateEnergyEvseServerStorage(1, legacy, store));
    ASSERT_SUCCESS(store.ReadScalarValue(ChargingEnabledUntil::Id, value));
    EXPECT_EQ(value, DataModel::Nullable<uint32_t>(123));
}

TEST_F(TestEvseStorage, ClusterRestoresSessionAndSettingsWithoutRewriting)
{
    ASSERT_SUCCESS(store.WriteScalarValue(SessionID::Id, DataModel::Nullable<uint32_t>(42)));
    ASSERT_SUCCESS(store.WriteScalarValue(RandomizationDelayWindow::Id, uint32_t(10)));
    ASSERT_SUCCESS(store.WriteScalarValue(UserMaximumChargeCurrent::Id, int64_t(16000)));
    ASSERT_SUCCESS(store.WriteScalarValue(ApproximateEVEfficiency::Id, DataModel::Nullable<uint16_t>(200)));
    MockEvseDelegate delegate;
    EnergyEvseCluster cluster(EnergyEvseCluster::Config(1, delegate, Feature::kChargingPreferences, {}, {}));
    delegate.SetCluster(cluster);
    for (AttributeId id :
         { SessionID::Id, RandomizationDelayWindow::Id, UserMaximumChargeCurrent::Id, ApproximateEVEfficiency::Id })
    {
        context.StorageDelegate().AddPoisonKey(DefaultStorageKeyAllocator::AttributeValue(1, Id, id).KeyName(), -1, 0);
    }
    ASSERT_SUCCESS(cluster.Startup(context.Get()));
    EXPECT_EQ(cluster.GetSessionID(), DataModel::Nullable<uint32_t>(42));
    EXPECT_EQ(cluster.GetRandomizationDelayWindow(), 10u);
    EXPECT_EQ(cluster.GetUserMaximumChargeCurrent(), 16000);
    EXPECT_EQ(cluster.GetApproximateEVEfficiency(), DataModel::Nullable<uint16_t>(200));
    EXPECT_NE(cluster.SetSessionID(DataModel::Nullable<uint32_t>(43)), CHIP_NO_ERROR);
    EXPECT_EQ(cluster.GetSessionID(), DataModel::Nullable<uint32_t>(42));
    context.StorageDelegate().ClearPoisonKeys();
    ASSERT_SUCCESS(cluster.SetSessionID(DataModel::Nullable<uint32_t>(43)));
    DataModel::Nullable<uint32_t> session;
    ASSERT_SUCCESS(store.ReadScalarValue(SessionID::Id, session));
    EXPECT_EQ(session, DataModel::Nullable<uint32_t>(43));
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestEvseStorage, ClusterUsesInjectedStore)
{
    MockEvseDelegate delegate;
    EnergyEvseCluster::Config config(1, delegate, Feature::kChargingPreferences, {}, {});
    config.storage = &otherEndpoint;
    EnergyEvseCluster cluster(config);
    delegate.SetCluster(cluster);
    ASSERT_SUCCESS(cluster.Startup(context.Get()));
    ASSERT_SUCCESS(cluster.SetUserMaximumChargeCurrent(20000));
    int64_t value;
    ASSERT_SUCCESS(otherEndpoint.ReadScalarValue(UserMaximumChargeCurrent::Id, value));
    EXPECT_EQ(value, 20000);
    EXPECT_EQ(store.ReadScalarValue(UserMaximumChargeCurrent::Id, value), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestEvseStorage, MigrationRetriesFailedSourceDeleteWithoutOverwritingDestination)
{
    FailingDeleteSafeAttributePersistenceProvider retryingLegacy;
    ASSERT_SUCCESS(retryingLegacy.Init(&context.StorageDelegate()));
    const ConcreteAttributePath path(1, Id, UserMaximumChargeCurrent::Id);
    ASSERT_SUCCESS(retryingLegacy.WriteScalarValue(path, int64_t(32000)));
    retryingLegacy.failDelete = true;

    EXPECT_EQ(MigrateEnergyEvseServerStorage(1, retryingLegacy, store), CHIP_ERROR_HAD_FAILURES);
    int64_t value = 0;
    ASSERT_SUCCESS(store.ReadScalarValue(UserMaximumChargeCurrent::Id, value));
    EXPECT_EQ(value, 32000);
    value = 0;
    ASSERT_SUCCESS(retryingLegacy.ReadScalarValue(path, value));
    EXPECT_EQ(value, 32000);

    ASSERT_SUCCESS(store.WriteScalarValue(UserMaximumChargeCurrent::Id, int64_t(16000)));
    retryingLegacy.failDelete = false;
    ASSERT_SUCCESS(MigrateEnergyEvseServerStorage(1, retryingLegacy, store));
    ASSERT_SUCCESS(store.ReadScalarValue(UserMaximumChargeCurrent::Id, value));
    EXPECT_EQ(value, 16000);
    EXPECT_EQ(retryingLegacy.ReadScalarValue(path, value), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
}

TEST_F(TestEvseStorage, MigrationPreservesMalformedSourceWhenDestinationExists)
{
    const ConcreteAttributePath path(1, Id, ChargingEnabledUntil::Id);
    const uint8_t truncated[] = { 1 };
    ASSERT_SUCCESS(store.WriteScalarValue(ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(123)));
    ASSERT_SUCCESS(legacy.SafeWriteValue(path, ByteSpan(truncated)));

    EXPECT_EQ(MigrateEnergyEvseServerStorage(1, legacy, store), CHIP_ERROR_HAD_FAILURES);
    DataModel::Nullable<uint32_t> deadline;
    ASSERT_SUCCESS(store.ReadScalarValue(ChargingEnabledUntil::Id, deadline));
    EXPECT_EQ(deadline, DataModel::Nullable<uint32_t>(123));
    uint8_t buffer[sizeof(uint32_t)];
    MutableByteSpan raw(buffer);
    ASSERT_SUCCESS(legacy.SafeReadValue(path, raw));
    EXPECT_EQ(raw.size(), sizeof(truncated));
}

} // namespace
