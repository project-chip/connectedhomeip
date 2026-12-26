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

#include <device/types/residual-current-circuit-breaker/impl/SimulatedResidualCurrentCircuitBreaker.h>
#include <providers/AllDevicesExampleDeviceInfoProviderImpl.h>
#include <pw_unit_test/framework.h>

#include <app/clusters/electrical-protection-alarm-server/ElectricalProtectionAlarmTestEventTriggerHandler.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/Descriptor/ClusterId.h>
#include <clusters/ElectricalDistribution/ClusterId.h>
#include <clusters/ElectricalProtectionAlarm/ClusterId.h>
#include <clusters/Identify/ClusterId.h>
#include <clusters/OnOff/ClusterId.h>
#include <clusters/PowerTopology/ClusterId.h>
#include <clusters/UserLabel/ClusterId.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <devices/Types.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <algorithm>
#include <vector>

using namespace chip;
using namespace chip::app;

namespace {

using Clusters::ElectricalProtectionAlarm::AlarmBitmap;
using Clusters::ElectricalProtectionAlarm::Feature;
namespace Attributes = Clusters::ElectricalProtectionAlarm::Attributes;

constexpr EndpointId kEndpoint      = 1;
constexpr EndpointId kOtherEndpoint = 2;

constexpr uint64_t kTriggerClearAll                  = to_underlying(ElectricalProtectionAlarmTrigger::kClearAll);
constexpr uint64_t kTriggerSetShortCircuitFault      = to_underlying(ElectricalProtectionAlarmTrigger::kSetShortCircuitFault);
constexpr uint64_t kTriggerSetResidualCurrentFault   = to_underlying(ElectricalProtectionAlarmTrigger::kSetResidualCurrentFault);
constexpr uint64_t kTriggerClearResidualCurrentFault = to_underlying(ElectricalProtectionAlarmTrigger::kClearResidualCurrentFault);

constexpr uint64_t WithEndpoint(uint64_t eventTrigger, EndpointId endpoint)
{
    return eventTrigger | (static_cast<uint64_t>(endpoint) << 32);
}

class NoopIdentifyDelegate : public Clusters::IdentifyDelegate
{
public:
    void OnIdentifyStart(Clusters::IdentifyCluster &) override {}
    void OnIdentifyStop(Clusters::IdentifyCluster &) override {}
    void OnTriggerEffect(Clusters::IdentifyCluster &) override {}
    bool IsTriggerEffectEnabled() const override { return false; }
};

class EmptyPowerTopologyDelegate : public Clusters::PowerTopology::Delegate
{
public:
    CHIP_ERROR GetAvailableEndpointAtIndex(size_t, EndpointId &) override { return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED; }
    CHIP_ERROR GetActiveEndpointAtIndex(size_t, EndpointId &) override { return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED; }
};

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

size_t EndpointCount(CodeDrivenDataModelProvider & provider)
{
    ReadOnlyBufferBuilder<DataModel::EndpointEntry> builder;
    EXPECT_SUCCESS(provider.Endpoints(builder));
    return builder.TakeBuffer().size();
}

class TestResidualCurrentCircuitBreaker : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override
    {
        mDeviceInfoProvider.SetStorageDelegate(&mContext.StorageDelegate());
        ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext()));
    }

    void TearDown() override { EXPECT_SUCCESS(mProvider.Shutdown()); }

protected:
    SimulatedResidualCurrentCircuitBreaker::Context MakeContext()
    {
        return SimulatedResidualCurrentCircuitBreaker::Context{
            .timerDelegate            = mTimerDelegate,
            .testEventTriggerDelegate = mTestEventTriggerDelegate,
            .identifyDelegate         = mIdentifyDelegate,
            .fabricTable              = mContext.GetFabricTable(),
            .deviceInfoProvider       = mDeviceInfoProvider,
        };
    }

    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
    SimpleTestEventTriggerDelegate mTestEventTriggerDelegate;
    NoopIdentifyDelegate mIdentifyDelegate;
    DeviceLayer::AllDevicesExampleDeviceInfoProviderImpl mDeviceInfoProvider;
};

TEST_F(TestResidualCurrentCircuitBreaker, RegistersDeviceTypeAndClusters)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));
    EXPECT_EQ(device.GetEndpointId(), kEndpoint);

    ReadOnlyBufferBuilder<DataModel::DeviceTypeEntry> deviceTypes;
    ASSERT_SUCCESS(mProvider.DeviceTypes(kEndpoint, deviceTypes));
    const auto deviceTypeBuffer = deviceTypes.TakeBuffer();
    ASSERT_EQ(deviceTypeBuffer.size(), 1u);
    EXPECT_EQ(deviceTypeBuffer[0].deviceTypeId, Device::Type::kResidualCurrentCircuitBreaker.deviceTypeId);

    EXPECT_EQ(GetServerClusters(mProvider, kEndpoint),
              (std::vector<ClusterId>{ Clusters::Identify::Id, Clusters::OnOff::Id, Clusters::Descriptor::Id,
                                       Clusters::UserLabel::Id, Clusters::PowerTopology::Id, Clusters::ElectricalDistribution::Id,
                                       Clusters::ElectricalProtectionAlarm::Id }));

    // Feature requirements of the device type: Power Topology ElectricalCircuit, On/Off OffOnly and
    // Electrical Protection Alarm ResidualCurrent.
    EXPECT_TRUE(device.PowerTopologyCluster().Features().Has(Clusters::PowerTopology::Feature::kElectricalCircuit));
    EXPECT_TRUE(device.OnOffCluster().GetFeatureMap().Has(Clusters::OnOff::Feature::kOffOnly));
    EXPECT_TRUE(device.ElectricalProtectionAlarmCluster().GetFeatures().HasOnly(Feature::kResidualCurrent));

    EXPECT_TRUE(device.OnOffCluster().GetOnOff());
    EXPECT_FALSE(device.ElectricalProtectionAlarmCluster().GetState().HasAny());

    device.Unregister(mProvider);
    EXPECT_EQ(EndpointCount(mProvider), 0u);
    EXPECT_EQ(device.GetEndpointId(), kInvalidEndpointId);
}

TEST_F(TestResidualCurrentCircuitBreaker, ReportsResidualCurrentRating)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));

    Testing::ClusterTester tester(device.ElectricalProtectionAlarmCluster());
    Attributes::ResidualCurrentRating::TypeInfo::DecodableType rating;
    ASSERT_EQ(tester.ReadAttribute(Attributes::ResidualCurrentRating::Id, rating), CHIP_NO_ERROR);
    ASSERT_FALSE(rating.IsNull());
    EXPECT_EQ(rating.Value().currentSensitivity, MakeOptional<int64_t>(30));
    // TrippingCharacteristic is mandatory when Waveform is present.
    EXPECT_TRUE(rating.Value().waveform.HasValue());
    EXPECT_TRUE(rating.Value().trippingCharacteristic.HasValue());

    device.Unregister(mProvider);
}

TEST_F(TestResidualCurrentCircuitBreaker, MandatoryFeaturesAreSetWithDefaultConfig)
{
    Clusters::PowerTopology::DefaultCircuitNodeStorage circuitNodeStorage;
    EmptyPowerTopologyDelegate powerTopologyDelegate;
    ResidualCurrentCircuitBreaker device(
        ResidualCurrentCircuitBreaker::Context{
            .fabricTable        = mContext.GetFabricTable(),
            .deviceInfoProvider = mDeviceInfoProvider,
            .circuitNodeStorage = circuitNodeStorage,
        },
        ResidualCurrentCircuitBreaker::Delegates{ .powerTopology = powerTopologyDelegate },
        ResidualCurrentCircuitBreaker::Config{});
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));

    EXPECT_EQ(GetServerClusters(mProvider, kEndpoint),
              (std::vector<ClusterId>{ Clusters::Descriptor::Id, Clusters::UserLabel::Id, Clusters::PowerTopology::Id,
                                       Clusters::ElectricalProtectionAlarm::Id }));
    EXPECT_TRUE(device.PowerTopologyCluster().Features().Has(Clusters::PowerTopology::Feature::kElectricalCircuit));
    EXPECT_TRUE(device.ElectricalProtectionAlarmCluster().GetFeatures().Has(Feature::kResidualCurrent));
    EXPECT_TRUE(device.ElectricalProtectionAlarmCluster().GetSupported().Has(AlarmBitmap::kResidualCurrentFault));

    device.Unregister(mProvider);
    EXPECT_EQ(EndpointCount(mProvider), 0u);
}

TEST_F(TestResidualCurrentCircuitBreaker, FaultOpensBreakerUntilReset)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));

    ASSERT_SUCCESS(device.ActivateFault());
    EXPECT_TRUE(device.ElectricalProtectionAlarmCluster().GetState().Has(AlarmBitmap::kResidualCurrentFault));
    EXPECT_FALSE(device.OnOffCluster().GetOnOff());

    ASSERT_SUCCESS(device.DeactivateFault());
    EXPECT_FALSE(device.ElectricalProtectionAlarmCluster().GetState().HasAny());
    EXPECT_FALSE(device.OnOffCluster().GetOnOff());

    ASSERT_SUCCESS(device.ActivateFault());
    ASSERT_SUCCESS(device.Reset());
    EXPECT_FALSE(device.ElectricalProtectionAlarmCluster().GetState().HasAny());
    EXPECT_TRUE(device.OnOffCluster().GetOnOff());

    device.Unregister(mProvider);
}

TEST_F(TestResidualCurrentCircuitBreaker, FaultActionsFailWhenNotRegistered)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());

    EXPECT_EQ(device.ActivateFault(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(device.DeactivateFault(), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(device.Reset(), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestResidualCurrentCircuitBreaker, TestEventTriggersDriveFaults)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));

    ASSERT_SUCCESS(mTestEventTriggerDelegate.HandleEventTriggers(kTriggerSetResidualCurrentFault));
    EXPECT_TRUE(device.ElectricalProtectionAlarmCluster().GetState().Has(AlarmBitmap::kResidualCurrentFault));
    EXPECT_FALSE(device.OnOffCluster().GetOnOff());

    ASSERT_SUCCESS(mTestEventTriggerDelegate.HandleEventTriggers(kTriggerClearResidualCurrentFault));
    EXPECT_FALSE(device.ElectricalProtectionAlarmCluster().GetState().HasAny());
    EXPECT_FALSE(device.OnOffCluster().GetOnOff());

    ASSERT_SUCCESS(mTestEventTriggerDelegate.HandleEventTriggers(WithEndpoint(kTriggerSetResidualCurrentFault, kEndpoint)));
    EXPECT_TRUE(device.ElectricalProtectionAlarmCluster().GetState().Has(AlarmBitmap::kResidualCurrentFault));

    ASSERT_SUCCESS(mTestEventTriggerDelegate.HandleEventTriggers(kTriggerClearAll));
    EXPECT_FALSE(device.ElectricalProtectionAlarmCluster().GetState().HasAny());
    EXPECT_TRUE(device.OnOffCluster().GetOnOff());

    device.Unregister(mProvider);
}

TEST_F(TestResidualCurrentCircuitBreaker, TestEventTriggersForOtherTargetsAreNotHandled)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));

    // Addressed to another endpoint.
    EXPECT_EQ(device.HandleEventTrigger(WithEndpoint(kTriggerSetResidualCurrentFault, kOtherEndpoint)),
              CHIP_ERROR_INVALID_ARGUMENT);
    // ShortCircuit is not a feature of this device.
    EXPECT_EQ(device.HandleEventTrigger(kTriggerSetShortCircuitFault), CHIP_ERROR_INVALID_ARGUMENT);

    EXPECT_FALSE(device.ElectricalProtectionAlarmCluster().GetState().HasAny());
    EXPECT_TRUE(device.OnOffCluster().GetOnOff());

    device.Unregister(mProvider);
}

TEST_F(TestResidualCurrentCircuitBreaker, UnregisterRemovesTestEventTriggerHandler)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));
    device.Unregister(mProvider);

    EXPECT_NE(mTestEventTriggerDelegate.HandleEventTriggers(kTriggerSetResidualCurrentFault), CHIP_NO_ERROR);
}

TEST_F(TestResidualCurrentCircuitBreaker, CanRegisterAgainAfterUnregister)
{
    SimulatedResidualCurrentCircuitBreaker device(MakeContext());
    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));
    device.Unregister(mProvider);

    ASSERT_SUCCESS(device.Register(kEndpoint, mProvider));
    EXPECT_EQ(GetServerClusters(mProvider, kEndpoint).size(), 7u);
    ASSERT_SUCCESS(device.ActivateFault());
    EXPECT_FALSE(device.OnOffCluster().GetOnOff());

    device.Unregister(mProvider);
}

} // namespace
