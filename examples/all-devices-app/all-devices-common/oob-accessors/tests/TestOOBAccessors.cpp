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

#include <app/clusters/ambient-context-sensing-server/AmbientContextSensingCluster.h>
#include <app/clusters/ambient-sensing-union-server/AmbientSensingUnionCluster.h>
#include <app/clusters/basic-information/BasicInformationCluster.h>
#include <app/clusters/boolean-state-server/BooleanStateCluster.h>
#include <app/clusters/electrical-energy-measurement-server/ElectricalEnergyMeasurementCluster.h>
#include <app/clusters/mode-select-server/ModeSelectCluster.h>
#include <app/clusters/occupancy-sensor-server/OccupancySensingCluster.h>
#include <app/clusters/on-off-server/OnOffCluster.h>
#include <app/server-cluster/testing/TestAttributeChangeListener.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <bridged-device-manager/BridgedDeviceManager.h>
#include <bridged-device-manager/oob-accessors/AddBridgedDeviceOOBAccessor.h>
#include <bridged-device-manager/oob-accessors/RemoveBridgedDeviceOOBAccessor.h>
#include <device/api/SingleEndpoint.h>
#include <devices/Types.h>
#include <lib/core/TLV.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <oob-accessors/InMemoryOOBAccessorRegistry.h>
#include <oob-accessors/NoopOOBAccessorRegistry.h>
#include <oob-accessors/OOBDataSerializer.h>
#include <oob-accessors/clusters/AmbientContextOOBAccessor.h>
#include <oob-accessors/clusters/BasicInformationOOBAccessor.h>
#include <oob-accessors/clusters/BooleanStateOOBAccessor.h>
#include <oob-accessors/clusters/ElectricalEnergyMeasurementOOBAccessor.h>
#include <oob-accessors/clusters/ModeSelectOOBAccessor.h>
#include <oob-accessors/clusters/OccupancyOOBAccessor.h>
#include <oob-accessors/clusters/OnOffOOBAccessor.h>
#include <oob-accessors/clusters/RvcOOBAccessor.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/ConfigurationManager.h>
#include <platform/DefaultTimerDelegate.h>
#include <platform/DeviceInstanceInfoProvider.h>
#include <platform/PlatformManager.h>
#include <pw_unit_test/framework.h>

using namespace chip;
using namespace chip::app;

namespace {

class TestOOBAccessors : public ::testing::Test
{
protected:
    void SetUp() override { EXPECT_EQ(chip::DeviceLayer::PlatformMgr().InitChipStack(), CHIP_NO_ERROR); }
    void TearDown() override { chip::DeviceLayer::PlatformMgr().Shutdown(); }

    DefaultTimerDelegate mTimerDelegate;
    Testing::TestServerClusterContext mClusterContext;
};

struct TestOOBAccessor : public OOBAccessor
{
    std::optional<CHIP_ERROR> HandleAction(CharSpan action, ByteSpan /* tlvData */) override
    {
        if (!action.data_equal("TestAction"_span))
        {
            return std::nullopt;
        }
        return CHIP_NO_ERROR;
    }
};

struct MockDeviceInterface : public SingleEndpoint
{
public:
    MockDeviceInterface(Span<const DataModel::DeviceTypeEntry> deviceTypes) : SingleEndpoint(deviceTypes) {}

    CHIP_ERROR Register(EndpointId endpointId, CodeDrivenDataModelProvider & provider,
                        EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(RegisterDescriptor(endpointId, provider, composition));
        ReturnErrorOnFailure(provider.AddEndpoint(mEndpointRegistration));

        mComposition = composition;
        return CHIP_NO_ERROR;
    }
    void Unregister(CodeDrivenDataModelProvider & provider) override { UnregisterDescriptor(provider); }

    EndpointComposition mComposition = {};
};

TEST_F(TestOOBAccessors, RegistryLifecycle)
{
    InMemoryOOBAccessorRegistry registry;
    EXPECT_EQ(registry.Size(), 0U);

    MockDeviceInterface dep1{ {} }, dep2{ {} };

    EXPECT_EQ(registry.Register(nullptr), CHIP_ERROR_INVALID_ARGUMENT);

    {
        auto scopedDep = registry.WithDependency(&dep1);
        EXPECT_EQ(registry.Register(std::make_unique<TestOOBAccessor>()), CHIP_NO_ERROR);
    }

    // Register accessor without dependency, should be present even after Unregister(NoDependency{})
    EXPECT_EQ(registry.Register(std::make_unique<TestOOBAccessor>()), CHIP_NO_ERROR);
    EXPECT_EQ(registry.Size(), 2U);

    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("NonExistentAction"_span, ByteSpan(buffer, writer.GetLengthWritten())),
                  CHIP_ERROR_NOT_FOUND);
    }

    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("TestAction"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
    }

    registry.Unregister(&dep2);
    EXPECT_EQ(registry.Size(), 2U);
    registry.Unregister(&dep1);
    EXPECT_EQ(registry.Size(), 1U);
    registry.Unregister(NoDependency{});
    EXPECT_EQ(registry.Size(), 1U);

    {
        auto scopedDep = registry.WithDependency(&dep2);
        EXPECT_EQ(registry.Register(std::make_unique<TestOOBAccessor>()), CHIP_NO_ERROR);
    }

    registry.Unregister(&dep2);
    EXPECT_EQ(registry.Size(), 1U);

    registry.Clear();
    EXPECT_EQ(registry.Size(), 0U);
}

TEST_F(TestOOBAccessors, OnOffOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    Clusters::OnOffCluster cluster(1, { .timerDelegate = mTimerDelegate });
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<OnOffOOBAccessor>(cluster, 1);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);
    EXPECT_EQ(registry.Size(), 1U);

    // Initial state is false
    EXPECT_FALSE(cluster.GetOnOff());

    // Encode TLV payload: Tag 1 = Endpoint 1, Tag 2 = true
    uint8_t buffer[64];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType outer;
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), true), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("SetOnOff"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
    EXPECT_TRUE(cluster.GetOnOff());

    // Send SetOnOff for Endpoint 2 (should return CHIP_ERROR_NOT_FOUND as not handled)
    writer.Init(buffer);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(2)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), false), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("SetOnOff"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_ERROR_NOT_FOUND);
    EXPECT_TRUE(cluster.GetOnOff());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestOOBAccessors, OccupancyOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    Clusters::OccupancySensingCluster::Config config(1);
    Clusters::OccupancySensingCluster cluster(config);
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<OccupancyOOBAccessor>(cluster, 1);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);

    EXPECT_FALSE(cluster.IsOccupied());

    // SetAttribute for Occupancy = 1 (occupied)
    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(1, Clusters::OccupancySensing::Id, Clusters::OccupancySensing::Attributes::Occupancy::Id),
            static_cast<uint8_t>(1));
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_NO_ERROR);
        EXPECT_TRUE(cluster.IsOccupied());
    }

    // SetAttribute for Occupancy = 0 (unoccupied)
    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(1, Clusters::OccupancySensing::Id, Clusters::OccupancySensing::Attributes::Occupancy::Id),
            static_cast<uint8_t>(0));
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_NO_ERROR);
        EXPECT_FALSE(cluster.IsOccupied());
    }

    // SetAttribute for HoldTime = 60 on endpoint 2 configured with HoldTime
    DefaultTimerDelegate timerDelegate;
    Clusters::OccupancySensingCluster::Config holdTimeConfig(2);
    holdTimeConfig.WithHoldTime(30, { 1, 300, 30 }, timerDelegate);
    Clusters::OccupancySensingCluster holdTimeCluster(holdTimeConfig);
    EXPECT_EQ(holdTimeCluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);
    EXPECT_EQ(registry.Register(std::make_unique<OccupancyOOBAccessor>(holdTimeCluster, 2)), CHIP_NO_ERROR);

    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(2, Clusters::OccupancySensing::Id, Clusters::OccupancySensing::Attributes::HoldTime::Id),
            static_cast<uint16_t>(60));
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_NO_ERROR);
        EXPECT_EQ(holdTimeCluster.GetHoldTime(), 60U);
    }

    // SetAttribute for unknown attribute (accessor returns std::nullopt -> registry returns CHIP_ERROR_NOT_FOUND)
    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(1, Clusters::OccupancySensing::Id, static_cast<AttributeId>(0xFFFF)), static_cast<uint16_t>(60));
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_ERROR_NOT_FOUND);
    }

    holdTimeCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestOOBAccessors, BooleanStateOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    Clusters::BooleanStateCluster cluster(1);
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<BooleanStateOOBAccessor>(cluster, 1);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);

    EXPECT_FALSE(cluster.GetStateValue());

    // SetAttribute for StateValue = true
    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(1, Clusters::BooleanState::Id, Clusters::BooleanState::Attributes::StateValue::Id), true);
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_NO_ERROR);
        EXPECT_TRUE(cluster.GetStateValue());
    }

    // SetAttribute for StateValue = false
    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(1, Clusters::BooleanState::Id, Clusters::BooleanState::Attributes::StateValue::Id), false);
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_NO_ERROR);
        EXPECT_FALSE(cluster.GetStateValue());
    }

    // SetAttribute for unknown attribute (accessor returns std::nullopt -> registry returns CHIP_ERROR_NOT_FOUND)
    {
        auto buildResult = OOBDataSerializer::BuildSetAttributeRequest(
            ConcreteAttributePath(1, Clusters::BooleanState::Id, static_cast<AttributeId>(0xFFFF)), true);
        ASSERT_FALSE(std::holds_alternative<CHIP_ERROR>(buildResult));
        EXPECT_EQ(registry.HandleAction(OOBDataSerializer::kSetAttributeAction, std::get<ReadOnlyBuffer<uint8_t>>(buildResult)),
                  CHIP_ERROR_NOT_FOUND);
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

class FakeAmbientContextDelegate : public Clusters::AmbientContextSensing::AmbientContextSensingDelegate
{
public:
    Clusters::AmbientContextSensing::SemanticTagType * GetAmbientContextTypeSupportedBuf(size_t size) override
    {
        return mTypeSupportedBuf;
    }
    CHIP_ERROR SetPredictedActivity(const Span<Clusters::AmbientContextSensing::PredictedActivityType> & list) override
    {
        return CHIP_NO_ERROR;
    }
    Clusters::AmbientContextSensing::PredictActivity * GetPredictedActivityBuf() override { return mPredictedActivityBuf; }
    Clusters::AmbientContextSensing::SemanticTagType * GetSensorFusionSupportedBuf(size_t size) override
    {
        return mSensorFusionBuf;
    }
    Clusters::AmbientContextSensing::AmbientContextSensed * AllocDetection() override { return &mSensed; }
    CHIP_ERROR DelDetection(Clusters::AmbientContextSensing::AmbientContextSensed * pitem) override { return CHIP_NO_ERROR; }
    uint64_t GetEpochNow() override { return 1000; }

private:
    Clusters::AmbientContextSensing::SemanticTagType mTypeSupportedBuf[10];
    Clusters::AmbientContextSensing::PredictActivity mPredictedActivityBuf[10];
    Clusters::AmbientContextSensing::SemanticTagType mSensorFusionBuf[10];
    Clusters::AmbientContextSensing::AmbientContextSensed mSensed;
};

TEST_F(TestOOBAccessors, AmbientContextOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    FakeAmbientContextDelegate delegate;
    Clusters::AmbientContextSensingCluster::Config config(mTimerDelegate);
    config.WithFeatures(BitFlags<Clusters::AmbientContextSensing::Feature>(
        Clusters::AmbientContextSensing::Feature::kHumanActivity, Clusters::AmbientContextSensing::Feature::kObjectIdentification,
        Clusters::AmbientContextSensing::Feature::kSoundIdentification, Clusters::AmbientContextSensing::Feature::kObjectCounting,
        Clusters::AmbientContextSensing::Feature::kPredictedActivity, Clusters::AmbientContextSensing::Feature::kSensorFusion));
    Clusters::AmbientContextSensingCluster cluster(1, config);
    cluster.SetDelegate(&delegate);
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    Clusters::AmbientSensingUnionClusterT<4> unionCluster(Clusters::AmbientSensingUnionCluster::Config(1));
    EXPECT_EQ(unionCluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<AmbientContextOOBAccessor>(cluster, unionCluster, 1);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);

    uint8_t buffer[256];
    TLV::TLVWriter writer;
    TLV::TLVType outer;
    TLV::TLVType arrayOuter;
    TLV::TLVType structOuter;

    // 1. SetSensorFusionSupported with empty tag list
    writer.Init(buffer);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::ContextTag(2), TLV::kTLVType_Array, arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("SetSensorFusionSupported"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

    // 2. SetAmbientContextSupport: Namespace 0x4B (HumanActivity), Tag 1 (Fall)
    writer.Init(buffer);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::ContextTag(2), TLV::kTLVType_Array, arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, structOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint8_t>(0x4B)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint8_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(structOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("SetAmbientContextSupport"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

    // 3. AddAmbientContextDetect: Namespace 0x4B, Tag 1, Confidence 80
    writer.Init(buffer);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::ContextTag(2), TLV::kTLVType_Array, arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, structOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint8_t>(0x4B)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint8_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(structOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(3), static_cast<uint8_t>(80)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("AddAmbientContextDetect"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

    // 4. SetPredictedActivity: Namespace 0x4B, Tag 1
    writer.Init(buffer);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::ContextTag(2), TLV::kTLVType_Array, arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, structOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint32_t>(1000)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint32_t>(2000)), CHIP_NO_ERROR);
    TLV::TLVType tagArrayOuter;
    EXPECT_EQ(writer.StartContainer(TLV::ContextTag(3), TLV::kTLVType_Array, tagArrayOuter), CHIP_NO_ERROR);
    TLV::TLVType tagStructOuter;
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, tagStructOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint8_t>(0x4B)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint8_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(tagStructOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(tagArrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(4), false), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(5), static_cast<uint8_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(6), static_cast<uint8_t>(90)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(structOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(arrayOuter), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("SetPredictedActivity"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

    // 5. SetObjectCount
    writer.Init(buffer);
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint16_t>(5)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("SetObjectCount"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

class FakeElectricalEnergyDelegate : public Clusters::ElectricalEnergyMeasurement::Delegate
{
public:
    DataModel::Nullable<int64_t> GetCumulativeEnergyImported() override
    {
        return DataModel::MakeNullable(static_cast<int64_t>(100));
    }
    DataModel::Nullable<int64_t> GetCumulativeEnergyExported() override { return DataModel::Nullable<int64_t>(); }
    DataModel::Nullable<int64_t> GetPeriodicEnergyImported() override { return DataModel::Nullable<int64_t>(); }
    DataModel::Nullable<int64_t> GetPeriodicEnergyExported() override { return DataModel::Nullable<int64_t>(); }
};

TEST_F(TestOOBAccessors, ElectricalEnergyMeasurementOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    FakeElectricalEnergyDelegate energyDelegate;
    Clusters::ElectricalEnergyMeasurement::Structs::MeasurementAccuracyStruct::Type accuracy;
    Clusters::ElectricalEnergyMeasurement::ElectricalEnergyMeasurementCluster::Config config{
        .endpointId   = 1,
        .featureFlags = BitFlags<Clusters::ElectricalEnergyMeasurement::Feature>(
            Clusters::ElectricalEnergyMeasurement::Feature::kCumulativeEnergy),
        .optionalAttributes = {},
        .accuracyStruct     = accuracy,
        .delegate           = energyDelegate,
        .timerDelegate      = mTimerDelegate,
    };
    Clusters::ElectricalEnergyMeasurement::ElectricalEnergyMeasurementCluster cluster(config);
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<ElectricalEnergyMeasurementOOBAccessor>(cluster, 1);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);

    uint8_t buffer[64];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType outer;
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(
        registry.HandleAction("GenerateElectricalEnergyMeasurementSnapshots"_span, ByteSpan(buffer, writer.GetLengthWritten())),
        CHIP_NO_ERROR);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

class FakeDeviceInstanceInfoProvider : public DeviceLayer::DeviceInstanceInfoProvider
{
public:
    CHIP_ERROR GetVendorName(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetVendorId(uint16_t & vendorId) override
    {
        vendorId = 0xFFF1;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetProductName(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetProductId(uint16_t & productId) override
    {
        productId = 0x8000;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetPartNumber(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetProductURL(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetProductLabel(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetSerialNumber(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetManufacturingDate(uint16_t & year, uint8_t & month, uint8_t & day) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetHardwareVersion(uint16_t & hardwareVersion) override
    {
        hardwareVersion = 1;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetHardwareVersionString(char * buf, size_t bufSize) override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetRotatingDeviceIdUniqueId(MutableByteSpan & uniqueIdSpan) override { return CHIP_NO_ERROR; }
};

TEST_F(TestOOBAccessors, BasicInformationOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    FakeDeviceInstanceInfoProvider fakeDeviceInfo;
    EXPECT_EQ(DeviceLayer::ConfigurationMgr().StoreConfigurationVersion(1), CHIP_NO_ERROR);
    Clusters::BasicInformationCluster cluster(Clusters::BasicInformationOptionalAttributesSet{}, fakeDeviceInfo,
                                              DeviceLayer::ConfigurationMgr(), DeviceLayer::PlatformMgr(),
                                              static_cast<uint16_t>(10));
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<BasicInformationOOBAccessor>(cluster, 0);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);

    uint8_t buffer[64];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType outer;
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(0)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("IncreaseConfigurationVersion"_span, ByteSpan(buffer, writer.GetLengthWritten())),
              CHIP_NO_ERROR);
    EXPECT_EQ(registry.HandleAction("SimulateConfigurationVersionChange"_span, ByteSpan(buffer, writer.GetLengthWritten())),
              CHIP_NO_ERROR);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

class MockRvcSimulation : public RvcSimulationDelegate
{
public:
    void HandleCharged() override { mChargedCalled = true; }
    void HandleCharging() override {}
    void HandleDocked() override {}
    void HandleChargerFound() override {}
    void HandleLowCharge() override {}
    void HandleActivityComplete() override {}
    void HandleAreaComplete() override {}
    void HandleClearError() override {}
    void HandleReset() override {}
    bool HandleErrorEvent(const std::string & error) override
    {
        mLastError = error;
        return true;
    }
    void HandleEmptyingDustBin() override {}
    void HandleCleaningMop() override {}
    void HandleFillingWaterTank() override {}
    void HandleUpdatingMaps() override {}
    bool HandleAddMap(uint32_t mapId, CharSpan mapName) override
    {
        mLastMapId   = mapId;
        mLastMapName = std::string(mapName.data(), mapName.size());
        return true;
    }
    bool HandleRemoveMap(uint32_t mapId) override
    {
        mLastRemovedMapId = mapId;
        return true;
    }
    bool HandleAddArea(uint32_t areaId, std::optional<uint32_t> mapId, std::optional<CharSpan> locationName) override
    {
        mLastAreaId    = areaId;
        mLastAreaMapId = mapId;
        if (locationName.has_value())
        {
            mLastLocationName = std::string(locationName->data(), locationName->size());
        }
        return true;
    }
    bool HandleRemoveArea(uint32_t areaId) override
    {
        mLastRemovedAreaId = areaId;
        return true;
    }

    bool mChargedCalled = false;
    std::string mLastError;
    uint32_t mLastMapId = 0;
    std::string mLastMapName;
    uint32_t mLastRemovedMapId = 0;
    uint32_t mLastAreaId       = 0;
    std::optional<uint32_t> mLastAreaMapId;
    std::optional<std::string> mLastLocationName;
    uint32_t mLastRemovedAreaId = 0;
};

TEST_F(TestOOBAccessors, RvcOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    MockRvcSimulation mockSimulation;
    constexpr EndpointId kEndpointId = 1;

    EXPECT_EQ(registry.Register(std::make_unique<RvcOOBAccessor>(mockSimulation, kEndpointId)), CHIP_NO_ERROR);

    // Test Charged
    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), kEndpointId), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("Charged"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
        EXPECT_TRUE(mockSimulation.mChargedCalled);
    }

    // Test ErrorEvent
    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), kEndpointId), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(2), "StuckInMud"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("ErrorEvent"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
        EXPECT_EQ(mockSimulation.mLastError, "StuckInMud");
    }

    // Test AddMap
    {
        uint8_t buffer[128];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), kEndpointId), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint32_t>(42)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(3), "First Floor"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("AddMap"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
        EXPECT_EQ(mockSimulation.mLastMapId, 42U);
        EXPECT_EQ(mockSimulation.mLastMapName, "First Floor");
    }

    // Test AddArea
    {
        uint8_t buffer[128];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), kEndpointId), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint32_t>(7)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(3), static_cast<uint32_t>(42)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(4), "Kitchen"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("AddArea"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
        EXPECT_EQ(mockSimulation.mLastAreaId, 7U);
        EXPECT_EQ(mockSimulation.mLastAreaMapId, 42U);
        EXPECT_EQ(mockSimulation.mLastLocationName, "Kitchen");
    }
}

class MockModeSelectDelegate : public Clusters::ModeSelectCluster::Delegate
{
public:
    Span<const Clusters::ModeSelect::Structs::ModeOptionStruct::Type> GetSupportedModes() const override
    {
        return Span<const Clusters::ModeSelect::Structs::ModeOptionStruct::Type>(kModes);
    }
    void OnModeChanged(uint8_t newMode) override { mLastMode = newMode; }

    static constexpr Clusters::ModeSelect::Structs::ModeOptionStruct::Type kModes[] = {
        { "Mode0"_span, 0, {} },
        { "Mode1"_span, 1, {} },
    };
    uint8_t mLastMode = 0xFF;
};

TEST_F(TestOOBAccessors, ModeSelectOOBAccessor)
{
    InMemoryOOBAccessorRegistry registry;
    MockModeSelectDelegate delegate;
    Clusters::ModeSelectCluster cluster(1, delegate,
                                        {
                                            .featureMap             = {},
                                            .optionalAttributeSet   = {},
                                            .description            = "Test Mode Select"_span,
                                            .standardNamespace      = DataModel::NullNullable,
                                            .onOffValueForStartUp   = false,
                                            .diagnosticDataProvider = DeviceLayer::GetDiagnosticDataProvider(),
                                        });
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);

    auto accessor = std::make_unique<ModeSelectOOBAccessor>(cluster, 1);
    EXPECT_EQ(registry.Register(std::move(accessor)), CHIP_NO_ERROR);

    EXPECT_EQ(cluster.GetCurrentMode(), 0);

    // SetModeSelectCurrentMode = 1 on endpoint 1
    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint8_t>(1)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("SetModeSelectCurrentMode"_span, ByteSpan(buffer, writer.GetLengthWritten())),
                  CHIP_NO_ERROR);
        EXPECT_EQ(cluster.GetCurrentMode(), 1);
        EXPECT_EQ(delegate.mLastMode, 1);
    }

    // Invalid mode (unsupported mode 99)
    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint8_t>(99)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("SetModeSelectCurrentMode"_span, ByteSpan(buffer, writer.GetLengthWritten())),
                  CHIP_ERROR_INVALID_ARGUMENT);
    }

    // Wrong endpoint (endpoint 2)
    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(2)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint8_t>(0)), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("SetModeSelectCurrentMode"_span, ByteSpan(buffer, writer.GetLengthWritten())),
                  CHIP_ERROR_NOT_FOUND);
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

class MockIdentifyDelegate : public Clusters::IdentifyDelegate
{
public:
    void OnIdentifyStart(Clusters::IdentifyCluster &) override {}
    void OnIdentifyStop(Clusters::IdentifyCluster &) override {}
    void OnTriggerEffect(Clusters::IdentifyCluster &) override {}
    bool IsTriggerEffectEnabled() const override { return false; }
};

// Both delegate subobjects are bases listed before BridgedDeviceManager: the Identify delegate
// outlives the base destructor that unregisters the default aggregator, and the Basic Information
// delegate outlives the unregistering of the bridged nodes and their clusters.
class MockBridgedDeviceManager : private MockIdentifyDelegate,
                                 private Clusters::BridgedDeviceBasicInformationDelegate,
                                 public BridgedDeviceManager
{
public:
    MockBridgedDeviceManager(CodeDrivenDataModelProvider & provider, EndpointIdAllocator & allocator, TimerDelegate & delegate) :
        BridgedDeviceManager(provider, allocator), mTimerDelegate(delegate)
    {}
    DeviceRegistrationEntry CreateDevice(const std::string & deviceTypeArg, const std::string & nodeLabel) override
    {
        if (deviceTypeArg == "fail-device-type")
        {
            return DeviceRegistrationEntry{ nullptr, nullptr, nullptr };
        }
        return DeviceRegistrationEntry{ std::make_unique<MockDeviceInterface>(Span<const DataModel::DeviceTypeEntry>()), nullptr,
                                        nullptr };
    }

    DeviceRegistrationEntryOfConcreteType<BridgedNode> CreateBridgedNode(const std::string & nodeLabel) override
    {
        // The cast must stay in this member: converting the derived object to its privately
        // inherited base inside a template (make_unique's forwarding) is an inaccessible conversion.
        return { std::make_unique<BridgedNode>(mTimerDelegate,
                                               static_cast<Clusters::BridgedDeviceBasicInformationDelegate &>(*this),
                                               "very-unique-test-id", nodeLabel),
                 nullptr, nullptr };
    }

    DeviceRegistrationEntryOfConcreteType<Aggregator> CreateAggregator() override
    {
        return { std::make_unique<Aggregator>(Aggregator::Config{ .timerDelegate = mTimerDelegate, .identifyDelegate = *this }),
                 nullptr, nullptr };
    }

private:
    TimerDelegate & mTimerDelegate;
};

class MockEndpointIdAllocator : public EndpointIdAllocator
{
public:
    MockEndpointIdAllocator(EndpointId testStart = 1) : mNext(testStart) {}
    EndpointId Allocate() override { return mNext++; }
    EndpointId GetLastAllocatedEndpointId() { return mNext - 1; }

private:
    EndpointId mNext;
};

TEST_F(TestOOBAccessors, AddBridgedDeviceOOBAccessor)
{
    MockEndpointIdAllocator allocator;
    CodeDrivenDataModelProvider provider(mClusterContext.StorageDelegate(), mClusterContext.AttributePersistenceProvider());
    EXPECT_EQ(provider.Startup(mClusterContext.ImContext()), CHIP_NO_ERROR);
    MockBridgedDeviceManager deviceManager(provider, allocator, mTimerDelegate);

    InMemoryOOBAccessorRegistry registry;
    EXPECT_EQ(registry.Register(std::make_unique<AddBridgedDeviceOOBAccessor>(deviceManager)), CHIP_NO_ERROR);

    // Device creation successful
    {
        Testing::TestAttributeChangeListener listener;
        provider.RegisterAttributeChangeListener(listener);

        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;

        // skip encoding a endpoint id at tag 1.
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(2), "test-device-type"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(3), "test-device-id"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("AddBridgedDevice"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

        // Expect 3 endpoint changes, 1 addition for the default aggregator (this will be created only here because it is created
        // lazily), 1 addition of a bridged-node and 1 addition for the final device.
        EXPECT_EQ(listener.ChangedEndpoints().size(), 3u);

        provider.UnregisterAttributeChangeListener(listener);
    }

    // A duplicate active ID is rejected without registering endpoints.
    {
        Testing::TestAttributeChangeListener listener;
        provider.RegisterAttributeChangeListener(listener);

        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(2), "test-device-type"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(3), "test-device-id"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("AddBridgedDevice"_span, ByteSpan(buffer, writer.GetLengthWritten())),
                  CHIP_ERROR_INCORRECT_STATE);
        EXPECT_EQ(listener.ChangedEndpoints().size(), 0u);
        provider.UnregisterAttributeChangeListener(listener);
    }

    // An empty ID is generated from the device type and counter.
    {
        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(2), "test-device-type"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("AddBridgedDevice"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);
        EXPECT_NE(deviceManager.GetDevice("test-device-type-1"), nullptr);
    }

    // Device creation failed
    {
        Testing::TestAttributeChangeListener listener;
        provider.RegisterAttributeChangeListener(listener);

        uint8_t buffer[64];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType outer;
        EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(2), "fail-device-type"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.PutString(TLV::ContextTag(3), "failed-device-id"), CHIP_NO_ERROR);
        EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
        EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

        EXPECT_EQ(registry.HandleAction("AddBridgedDevice"_span, ByteSpan(buffer, writer.GetLengthWritten())),
                  CHIP_ERROR_INCORRECT_STATE);

        EXPECT_EQ(listener.ChangedEndpoints().size(), 0u);
        provider.UnregisterAttributeChangeListener(listener);
    }
}

TEST_F(TestOOBAccessors, RemoveBridgedDeviceOOBAccessor)
{
    MockEndpointIdAllocator allocator;
    CodeDrivenDataModelProvider provider(mClusterContext.StorageDelegate(), mClusterContext.AttributePersistenceProvider());
    EXPECT_EQ(provider.Startup(mClusterContext.ImContext()), CHIP_NO_ERROR);
    MockBridgedDeviceManager deviceManager(provider, allocator, mTimerDelegate);

    InMemoryOOBAccessorRegistry registry;
    EXPECT_EQ(registry.Register(std::make_unique<RemoveBridgedDeviceOOBAccessor>(deviceManager)), CHIP_NO_ERROR);

    auto id = deviceManager.AddBridgedDevice("test-device-type", "test-device-id");
    ASSERT_TRUE(id.has_value());

    Testing::TestAttributeChangeListener listener;
    provider.RegisterAttributeChangeListener(listener);

    uint8_t buffer[64];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType outer;
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.PutString(TLV::ContextTag(1), CharSpan(id->data(), id->size())), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(registry.HandleAction("RemoveBridgedDevice"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_NO_ERROR);

    // Verify that the device has been removed
    EXPECT_TRUE(deviceManager.GetDevice(id.value()) == nullptr);

    // Verify the device was unregistered.
    // Expecting 2 endpoint changes, one removal for the device, one removal of its parent bridged-node device.
    // There will be an aggregator lazily created and registered which will be removed only in the destructor so it will not appear
    // here in the cound.
    EXPECT_EQ(listener.ChangedEndpoints().size(), 2u);

    EXPECT_EQ(deviceManager.GetDevice("test-device-id"), nullptr);
    auto reusedId = deviceManager.AddBridgedDevice("test-device-type", "test-device-id");
    ASSERT_TRUE(reusedId.has_value());
    EXPECT_NE(deviceManager.GetDevice(reusedId.value()), nullptr);
}

TEST_F(TestOOBAccessors, NoopRegistryLifecycle)
{
    NoopOOBAccessorRegistry noopRegistry;
    Clusters::OnOffCluster cluster(1, { .timerDelegate = mTimerDelegate });
    EXPECT_EQ(cluster.Startup(mClusterContext.Get()), CHIP_NO_ERROR);
    EXPECT_EQ(noopRegistry.Register(std::make_unique<OnOffOOBAccessor>(cluster, 1)), CHIP_NO_ERROR);

    uint8_t buffer[64];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType outer;
    EXPECT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(1), static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Put(TLV::ContextTag(2), true), CHIP_NO_ERROR);
    EXPECT_EQ(writer.EndContainer(outer), CHIP_NO_ERROR);
    EXPECT_EQ(writer.Finalize(), CHIP_NO_ERROR);

    EXPECT_EQ(noopRegistry.HandleAction("SetOnOff"_span, ByteSpan(buffer, writer.GetLengthWritten())), CHIP_ERROR_NOT_FOUND);
    noopRegistry.Clear();
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
