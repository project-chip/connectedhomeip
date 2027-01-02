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

#include "ThermostatTestCommon.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Commands.h>
#include <app/clusters/thermostat-server/PresetStructWithOwnedMembers.h>
#include <clusters/Thermostat/Metadata.h>
#include <lib/support/Defer.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Thermostat;
using namespace chip::app::Clusters::Thermostat::Attributes;
using namespace chip::app::Clusters::Thermostat::Commands;
using namespace chip::Protocols::InteractionModel;
using namespace chip::Testing;
using chip::app::Clusters::Globals::AtomicRequestTypeEnum;

namespace {

TEST(TestPresetStructWithOwnedMembers, TestBasicOperations)
{
    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    EXPECT_EQ(preset.GetPresetScenario(), PresetScenarioEnum::kOccupied);

    uint8_t handle[4] = { 1, 2, 3, 4 };
    ByteSpan handleSpan(handle);
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(handleSpan)), CHIP_NO_ERROR);
    EXPECT_FALSE(preset.GetPresetHandle().IsNull());
    EXPECT_TRUE(preset.GetPresetHandle().Value().data_equal(handleSpan));

    // Exceed max handle size
    uint8_t largeHandle[kPresetHandleSize + 1];
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(largeHandle))), CHIP_ERROR_NO_MEMORY);

    CharSpan nameSpan = "Home"_span;
    EXPECT_EQ(preset.SetName(MakeOptional(DataModel::MakeNullable(nameSpan))), CHIP_NO_ERROR);
    EXPECT_TRUE(preset.GetName().HasValue());
    EXPECT_FALSE(preset.GetName().Value().IsNull());
    EXPECT_TRUE(preset.GetName().Value().Value().data_equal(nameSpan));

    // Exceed max name size
    char largeName[kPresetNameSize + 1];
    memset(largeName, 'A', sizeof(largeName));
    EXPECT_EQ(preset.SetName(MakeOptional(DataModel::MakeNullable(CharSpan(largeName, sizeof(largeName))))), CHIP_ERROR_NO_MEMORY);

    // Setpoints
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2000)));
    EXPECT_TRUE(preset.GetHeatingSetpoint().HasValue());
    EXPECT_EQ(preset.GetHeatingSetpoint().Value(), 2000);

    preset.SetCoolingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2500)));
    EXPECT_TRUE(preset.GetCoolingSetpoint().HasValue());
    EXPECT_EQ(preset.GetCoolingSetpoint().Value(), 2500);

    preset.SetBuiltIn(DataModel::MakeNullable(true));
    EXPECT_TRUE(preset.GetBuiltIn().ValueOr(false));

    // Copy constructor
    PresetStructWithOwnedMembers copy(preset);
    EXPECT_EQ(copy.GetPresetScenario(), PresetScenarioEnum::kOccupied);
    EXPECT_TRUE(copy.GetPresetHandle().Value().data_equal(handleSpan));
    EXPECT_EQ(copy.GetHeatingSetpoint().Value(), 2000);

    // Move constructor
    PresetStructWithOwnedMembers moved(std::move(copy));
    EXPECT_EQ(moved.GetPresetScenario(), PresetScenarioEnum::kOccupied);
    EXPECT_TRUE(moved.GetPresetHandle().Value().data_equal(handleSpan));

    // Copy assignment
    PresetStructWithOwnedMembers assigned;
    assigned = moved;
    EXPECT_EQ(assigned.GetPresetScenario(), PresetScenarioEnum::kOccupied);
    EXPECT_TRUE(assigned.GetPresetHandle().Value().data_equal(handleSpan));

    // Move assignment
    PresetStructWithOwnedMembers moveAssigned;
    moveAssigned = std::move(assigned);
    EXPECT_EQ(moveAssigned.GetPresetScenario(), PresetScenarioEnum::kOccupied);
}

TEST_F(ThermostatTestFixture, TestPresetsAttributesReading)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    // Populate preset types
    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 2;
    ptype.presetTypeFeatures.Set(PresetTypeFeaturesBitmap::kSupportsNames);
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    // Populate presets
    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 0xAA, 0xBB, 0xCC, 0xDD };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetBuiltIn(DataModel::MakeNullable(true));
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2000)));
    preset.SetCoolingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2500)));
    mPresetsDelegate.mPresets.push_back(preset);

    // Active preset handle
    EXPECT_EQ(mPresetsDelegate.SetActivePresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Read NumberOfPresets
    uint8_t numPresets = 0;
    EXPECT_EQ(tester.ReadAttribute(NumberOfPresets::Id, numPresets), Status::Success);
    EXPECT_EQ(numPresets, 10);

    // Read ActivePresetHandle
    DataModel::Nullable<ByteSpan> activeHandle = {};
    EXPECT_EQ(tester.ReadAttribute(ActivePresetHandle::Id, activeHandle), Status::Success);
    ASSERT_FALSE(activeHandle.IsNull());
    EXPECT_TRUE(activeHandle.Value().data_equal(ByteSpan(handle)));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWriteSessionFullLifecycle)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    ptype.presetTypeFeatures.Set(PresetTypeFeaturesBitmap::kSupportsNames);
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 1, 2, 3, 4 };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetBuiltIn(DataModel::MakeNullable(true));
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2000)));
    preset.SetCoolingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2600)));
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // 1. Trying to write Presets outside an atomic write session -> InvalidInState
    std::vector<Structs::PresetStruct::Type> newPresetsList;
    auto listPayload = DataModel::List<const Structs::PresetStruct::Type>(newPresetsList.data(), newPresetsList.size());
    EXPECT_EQ(tester.WriteAttribute(Presets::Id, listPayload, ListWritingPattern::ReplaceAll), Status::InvalidInState);

    // 2. BeginAtomicWrite
    Commands::AtomicRequest::Type beginReq;
    beginReq.requestType        = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    beginReq.attributeRequests  = DataModel::List<const chip::AttributeId>(attrIds, 1);
    beginReq.timeout            = MakeOptional<uint16_t>(static_cast<uint16_t>(5000)); // 5 seconds

    auto result = tester.Invoke(beginReq);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }

    // 3. During atomic write session: writing non-atomic attribute returns InvalidInState
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::InvalidInState);

    // 4. Writing presets list during atomic session succeeds
    Structs::PresetStruct::Type updateEntry;
    updateEntry.presetScenario  = PresetScenarioEnum::kOccupied;
    updateEntry.presetHandle    = DataModel::MakeNullable(ByteSpan(handle));
    updateEntry.builtIn         = DataModel::MakeNullable(true);
    updateEntry.heatingSetpoint = MakeOptional<int16_t>(static_cast<int16_t>(2100));
    updateEntry.coolingSetpoint = MakeOptional<int16_t>(static_cast<int16_t>(2500));
    newPresetsList.push_back(updateEntry);

    listPayload = DataModel::List<const Structs::PresetStruct::Type>(newPresetsList.data(), newPresetsList.size());
    EXPECT_EQ(tester.WriteAttribute(Presets::Id, listPayload, ListWritingPattern::ReplaceAll), Status::Success);

    // Pending presets should now reflect the update
    ASSERT_EQ(mPresetsDelegate.mPendingPresets.size(), 1u);
    EXPECT_EQ(mPresetsDelegate.mPendingPresets[0].GetHeatingSetpoint().Value(), 2100);

    // 5. CommitAtomicWrite
    Commands::AtomicRequest::Type commitReq;
    commitReq.requestType       = AtomicRequestTypeEnum::kCommitWrite;
    commitReq.attributeRequests = DataModel::List<const chip::AttributeId>(attrIds, 1);

    result = tester.Invoke(commitReq);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }

    // Presets should be committed
    ASSERT_EQ(mPresetsDelegate.mPresets.size(), 1u);
    EXPECT_EQ(mPresetsDelegate.mPresets[0].GetHeatingSetpoint().Value(), 2100);
    EXPECT_TRUE(tester.IsAttributeDirty(Presets::Id));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWriteRollback)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    ptype.presetTypeFeatures.Set(PresetTypeFeaturesBitmap::kSupportsNames);
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // BeginAtomicWrite
    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }

    // RollbackAtomicWrite
    req.requestType = AtomicRequestTypeEnum::kRollbackWrite;
    result          = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }

    // Verify session closed by checking writing a non-atomic attribute succeeds again
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::Success);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

constexpr FabricIndex kOtherFabricIndex = 2;
constexpr NodeId kOtherNodeId           = 0x55667788ULL;

constexpr GroupId kTestGroupId = 0x0101;

struct ClientIdentity
{
    NodeId nodeId;
    FabricIndex fabricIndex;
};

// CASE clients that differ from the atomic write owner in node ID, fabric index, or both.
constexpr ClientIdentity kNonOwnerClients[] = {
    { kOtherNodeId, kOtherFabricIndex },
    { kOtherNodeId, Thermostat::kTestFabricIndex },
    { Thermostat::kTestNodeId, kOtherFabricIndex },
};

void SetSubject(ClusterTester & tester, Access::AuthMode authMode, NodeId subject, FabricIndex fabricIndex)
{
    Access::SubjectDescriptor subjectDescriptor;
    subjectDescriptor.fabricIndex = fabricIndex;
    subjectDescriptor.authMode    = authMode;
    subjectDescriptor.subject     = subject;
    tester.SetSubjectDescriptor(subjectDescriptor);
    tester.SetFabricIndex(fabricIndex);
}

void SetOtherClientSubject(ClusterTester & tester)
{
    SetSubject(tester, Access::AuthMode::kCase, kOtherNodeId, kOtherFabricIndex);
}

void SetGroupSubject(ClusterTester & tester)
{
    SetSubject(tester, Access::AuthMode::kGroup, NodeIdFromGroupId(kTestGroupId), Thermostat::kTestFabricIndex);
}

TEST_F(ThermostatTestFixture, TestAtomicRequestBeginWriteRejectedWithoutCaseSession)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    // A groupcast session context has no valid Atomic Writer ID.
    SetGroupSubject(tester);
    EXPECT_EQ(tester.Invoke(req).GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));

    // A PASE session has no accessing fabric.
    SetSubject(tester, Access::AuthMode::kPase, NodeIdFromPAKEKeyId(0), kUndefinedFabricIndex);
    EXPECT_EQ(tester.Invoke(req).GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));

    // No atomic write was opened, so a CASE client can still begin one on the same attribute.
    SetupTesterSubject(tester);
    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicRequestCommitAndRollbackRejectedFromGroup)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));

    SetGroupSubject(tester);
    req.timeout     = NullOptional;
    req.requestType = AtomicRequestTypeEnum::kCommitWrite;
    EXPECT_EQ(tester.Invoke(req).GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));
    req.requestType = AtomicRequestTypeEnum::kRollbackWrite;
    EXPECT_EQ(tester.Invoke(req).GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));

    // The owner's session must still be open.
    SetupTesterSubject(tester);
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWriteRollbackByOtherClientRejected)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    ptype.presetTypeFeatures.Set(PresetTypeFeaturesBitmap::kSupportsNames);
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));

    SetOtherClientSubject(tester);

    // The other client is seen as a distinct client: its BeginWrite is refused with a per-attribute BUSY rather
    // than the INVALID_IN_STATE the session owner would get.
    result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Failure));
        auto attrStatusIter = result.response.value().attributeStatus.begin();
        EXPECT_TRUE(attrStatusIter.Next());
        EXPECT_EQ(attrStatusIter.GetValue().statusCode, to_underlying(Status::Busy));
    }

    // Rollback is only allowed for the client associated with the atomic write: both the node ID and the
    // fabric index must match.
    req.requestType = AtomicRequestTypeEnum::kRollbackWrite;
    req.timeout     = NullOptional;
    for (const auto & client : kNonOwnerClients)
    {
        ChipLogProgress(Test, "RollbackWrite from node 0x" ChipLogFormatX64 " on fabric %u", ChipLogValueX64(client.nodeId),
                        client.fabricIndex);
        SetSubject(tester, Access::AuthMode::kCase, client.nodeId, client.fabricIndex);
        EXPECT_EQ(tester.Invoke(req).GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    }

    // The owner's session must still be open.
    SetupTesterSubject(tester);
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWriteCommitByOtherClientRejected)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    ptype.presetTypeFeatures.Set(PresetTypeFeaturesBitmap::kSupportsNames);
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 1, 2, 3, 4 };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetBuiltIn(DataModel::MakeNullable(true));
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2000)));
    preset.SetCoolingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2600)));
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));

    std::vector<Structs::PresetStruct::Type> newPresetsList;
    Structs::PresetStruct::Type updateEntry;
    updateEntry.presetScenario  = PresetScenarioEnum::kOccupied;
    updateEntry.presetHandle    = DataModel::MakeNullable(ByteSpan(handle));
    updateEntry.builtIn         = DataModel::MakeNullable(true);
    updateEntry.heatingSetpoint = MakeOptional<int16_t>(static_cast<int16_t>(2100));
    updateEntry.coolingSetpoint = MakeOptional<int16_t>(static_cast<int16_t>(2500));
    newPresetsList.push_back(updateEntry);
    auto listPayload = DataModel::List<const Structs::PresetStruct::Type>(newPresetsList.data(), newPresetsList.size());
    ASSERT_EQ(tester.WriteAttribute(Presets::Id, listPayload, ListWritingPattern::ReplaceAll), Status::Success);

    // Commit is only allowed for the client associated with the atomic write: both the node ID and the
    // fabric index must match.
    req.requestType = AtomicRequestTypeEnum::kCommitWrite;
    req.timeout     = NullOptional;
    for (const auto & client : kNonOwnerClients)
    {
        ChipLogProgress(Test, "CommitWrite from node 0x" ChipLogFormatX64 " on fabric %u", ChipLogValueX64(client.nodeId),
                        client.fabricIndex);
        SetSubject(tester, Access::AuthMode::kCase, client.nodeId, client.fabricIndex);
        EXPECT_EQ(tester.Invoke(req).GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    }

    EXPECT_EQ(mPresetsDelegate.mPresets.size(), 1u);
    if (!mPresetsDelegate.mPresets.empty())
    {
        EXPECT_EQ(mPresetsDelegate.mPresets[0].GetHeatingSetpoint().Value(), 2000);
    }

    // The owner can still commit its pending presets.
    SetupTesterSubject(tester);
    result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));
    EXPECT_EQ(mPresetsDelegate.mPresets.size(), 1u);
    if (!mPresetsDelegate.mPresets.empty())
    {
        EXPECT_EQ(mPresetsDelegate.mPresets[0].GetHeatingSetpoint().Value(), 2100);
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWriteBeginByOtherClientDoesNotReplaceOpenWrite)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kThermostatSensors);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    ptype.presetTypeFeatures.Set(PresetTypeFeaturesBitmap::kSupportsNames);
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 1, 2, 3, 4 };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetBuiltIn(DataModel::MakeNullable(true));
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2000)));
    preset.SetCoolingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2600)));
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate, mSensorsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::AtomicRequest::Type req;
    req.requestType                    = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId presetsAttrIds[] = { Presets::Id };
    req.attributeRequests              = DataModel::List<const chip::AttributeId>(presetsAttrIds, 1);
    req.timeout                        = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));

    std::vector<Structs::PresetStruct::Type> newPresetsList;
    Structs::PresetStruct::Type updateEntry;
    updateEntry.presetScenario  = PresetScenarioEnum::kOccupied;
    updateEntry.presetHandle    = DataModel::MakeNullable(ByteSpan(handle));
    updateEntry.builtIn         = DataModel::MakeNullable(true);
    updateEntry.heatingSetpoint = MakeOptional<int16_t>(static_cast<int16_t>(2100));
    updateEntry.coolingSetpoint = MakeOptional<int16_t>(static_cast<int16_t>(2500));
    newPresetsList.push_back(updateEntry);
    auto listPayload = DataModel::List<const Structs::PresetStruct::Type>(newPresetsList.data(), newPresetsList.size());
    ASSERT_EQ(tester.WriteAttribute(Presets::Id, listPayload, ListWritingPattern::ReplaceAll), Status::Success);

    // Only one Atomic Write State is supported, so another client's BeginWrite for a different atomic attribute
    // cannot be pended while the first one is open.
    SetOtherClientSubject(tester);
    chip::AttributeId sensorScheduleAttrIds[] = { SensorSchedule::Id };
    req.attributeRequests                     = DataModel::List<const chip::AttributeId>(sensorScheduleAttrIds, 1);
    result                                    = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Failure));
        auto attrStatusIter = result.response.value().attributeStatus.begin();
        EXPECT_TRUE(attrStatusIter.Next());
        EXPECT_EQ(attrStatusIter.GetValue().statusCode, to_underlying(Status::ResourceExhausted));
        EXPECT_FALSE(attrStatusIter.Next());
    }

    // The owner's atomic write is still open and commits. Assertions stay non-fatal from here so the cluster
    // is always shut down and unregistered from the fabric table.
    SetupTesterSubject(tester);
    req.requestType       = AtomicRequestTypeEnum::kCommitWrite;
    req.attributeRequests = DataModel::List<const chip::AttributeId>(presetsAttrIds, 1);
    req.timeout           = NullOptional;
    result                = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(result.response.has_value() && result.response->statusCode == to_underlying(Status::Success));
    EXPECT_EQ(mPresetsDelegate.mPresets.size(), 1u);
    if (!mPresetsDelegate.mPresets.empty())
    {
        EXPECT_EQ(mPresetsDelegate.mPresets[0].GetHeatingSetpoint().Value(), 2100);
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWriteTimerExpiration)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // BeginAtomicWrite with 2000 ms
    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(2000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }

    // While timer is active, writing non-atomic attribute is blocked
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::InvalidInState);

    // Trigger timer expiration via mock timer delegate
    mMockTimerDelegate.AdvanceClock(chip::System::Clock::Milliseconds64(3000));

    // Now session should have been reset by timeout handler -> non-atomic write allowed again
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::Success);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestAtomicWritePermissions)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    Structs::PresetTypeStruct::Type ptype;
    ptype.presetScenario  = PresetScenarioEnum::kOccupied;
    ptype.numberOfPresets = 5;
    mPresetsDelegate.mPresetTypes.push_back(ptype);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Replace the default Administer ACL entry with an Operate-only entry for kTestNodeId
    EXPECT_EQ(Access::GetAccessControl().DeleteEntry(0, &Thermostat::kTestFabricIndex), CHIP_NO_ERROR);

    {
        Access::AccessControl::Entry operateEntry;
        ASSERT_EQ(Access::GetAccessControl().PrepareEntry(operateEntry), CHIP_NO_ERROR);
        ASSERT_EQ(operateEntry.SetFabricIndex(Thermostat::kTestFabricIndex), CHIP_NO_ERROR);
        ASSERT_EQ(operateEntry.SetPrivilege(Access::Privilege::kOperate), CHIP_NO_ERROR);
        ASSERT_EQ(operateEntry.SetAuthMode(Access::AuthMode::kCase), CHIP_NO_ERROR);
        ASSERT_EQ(Access::GetAccessControl().CreateEntry(nullptr, operateEntry), CHIP_NO_ERROR);
    }

    // Attempt BeginAtomicWrite requesting Presets::Id (which requires Manage privilege)
    Commands::AtomicRequest::Type req;
    req.requestType             = AtomicRequestTypeEnum::kBeginWrite;
    chip::AttributeId attrIds[] = { Presets::Id };
    req.attributeRequests       = DataModel::List<const chip::AttributeId>(attrIds, 1);
    req.timeout                 = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));

    auto result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Failure));

        auto iter = result.response.value().attributeStatus.begin();
        ASSERT_TRUE(iter.Next());
        EXPECT_EQ(iter.GetValue().attributeID, Presets::Id);
        EXPECT_EQ(iter.GetValue().statusCode, to_underlying(Status::UnsupportedAccess));
        EXPECT_FALSE(iter.Next());
    }

    // Atomic write should NOT have opened: writing a non-atomic attribute must succeed
    EXPECT_EQ(tester.WriteAttribute(SystemMode::Id, SystemModeEnum::kHeat), Status::Success);

    // Now update ACL entry to Manage privilege
    EXPECT_EQ(Access::GetAccessControl().DeleteEntry(0, &Thermostat::kTestFabricIndex), CHIP_NO_ERROR);

    {
        Access::AccessControl::Entry manageEntry;
        ASSERT_EQ(Access::GetAccessControl().PrepareEntry(manageEntry), CHIP_NO_ERROR);
        ASSERT_EQ(manageEntry.SetFabricIndex(Thermostat::kTestFabricIndex), CHIP_NO_ERROR);
        ASSERT_EQ(manageEntry.SetPrivilege(Access::Privilege::kManage), CHIP_NO_ERROR);
        ASSERT_EQ(manageEntry.SetAuthMode(Access::AuthMode::kCase), CHIP_NO_ERROR);
        ASSERT_EQ(Access::GetAccessControl().CreateEntry(nullptr, manageEntry), CHIP_NO_ERROR);
    }

    // Now BeginAtomicWrite should succeed
    result = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));

        auto successIter = result.response.value().attributeStatus.begin();
        ASSERT_TRUE(successIter.Next());
        EXPECT_EQ(successIter.GetValue().attributeID, Presets::Id);
        EXPECT_EQ(successIter.GetValue().statusCode, to_underlying(Status::Success));
        EXPECT_FALSE(successIter.Next());
    }

    // Rollback atomic write
    req.requestType = AtomicRequestTypeEnum::kRollbackWrite;
    result          = tester.Invoke(req);
    EXPECT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response.value().statusCode, to_underlying(Status::Success));
    }

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestSetActivePresetRequestCommand)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets, Feature::kEvents);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 'P', 'R', 'S', 'T' };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Invoke SetActivePresetRequest with valid handle
    Commands::SetActivePresetRequest::Type cmd;
    cmd.presetHandle = DataModel::MakeNullable(ByteSpan(handle));

    auto result = tester.Invoke(cmd);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(tester.IsAttributeDirty(ActivePresetHandle::Id));

    // Verify ActivePresetChange event
    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        EXPECT_EQ(event.value().eventOptions.mPath.mEventId, Events::ActivePresetChange::Id);
    }

    // Invoke with non-existent handle -> InvalidCommand
    uint8_t unknownHandle[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    cmd.presetHandle         = DataModel::MakeNullable(ByteSpan(unknownHandle));
    result                   = tester.Invoke(cmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));

    // A delegate error while looking up the preset handle must propagate as Failure rather than InvalidCommand.
    mPresetsDelegate.mGetPresetAtIndexError = CHIP_ERROR_INTERNAL;
    cmd.presetHandle                        = DataModel::MakeNullable(ByteSpan(handle));
    result                                  = tester.Invoke(cmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));
    mPresetsDelegate.mGetPresetAtIndexError.reset();

    // Invoke with null handle -> clears active preset
    cmd.presetHandle = DataModel::NullNullable;
    result           = tester.Invoke(cmd);
    EXPECT_TRUE(result.IsSuccess());
    EXPECT_TRUE(mPresetsDelegate.mActivePresetHandle.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestSetActivePresetAppliesSetpoints)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 'P', 'R', 'S', 'T' };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(1900)));
    preset.SetCoolingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(2400)));
    mPresetsDelegate.mPresets.push_back(preset);

    // A second preset that does not specify any setpoints, matching the "unspecified, keep existing" semantics.
    PresetStructWithOwnedMembers noSetpointPreset;
    noSetpointPreset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t noSetpointHandle[4] = { 'N', 'O', 'S', 'P' };
    EXPECT_EQ(noSetpointPreset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(noSetpointHandle))), CHIP_NO_ERROR);
    mPresetsDelegate.mPresets.push_back(noSetpointPreset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Activating the preset applies its setpoints to the occupied setpoint range.
    Commands::SetActivePresetRequest::Type cmd;
    cmd.presetHandle = DataModel::MakeNullable(ByteSpan(handle));
    auto result      = tester.Invoke(cmd);
    EXPECT_TRUE(result.IsSuccess());

    temperature heat = 0;
    EXPECT_EQ(tester.ReadAttribute(OccupiedHeatingSetpoint::Id, heat), Status::Success);
    EXPECT_EQ(heat, 1900);

    temperature cool = 0;
    EXPECT_EQ(tester.ReadAttribute(OccupiedCoolingSetpoint::Id, cool), Status::Success);
    EXPECT_EQ(cool, 2400);

    // Activating a preset with no setpoints of its own leaves the occupied setpoint range unchanged.
    cmd.presetHandle = DataModel::MakeNullable(ByteSpan(noSetpointHandle));
    result           = tester.Invoke(cmd);
    EXPECT_TRUE(result.IsSuccess());

    EXPECT_EQ(tester.ReadAttribute(OccupiedHeatingSetpoint::Id, heat), Status::Success);
    EXPECT_EQ(heat, 1900);
    EXPECT_EQ(tester.ReadAttribute(OccupiedCoolingSetpoint::Id, cool), Status::Success);
    EXPECT_EQ(cool, 2400);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, TestSetActivePresetReportsLookupErrorWhenApplyingSetpoints)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 'P', 'R', 'S', 'T' };
    ASSERT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetHeatingSetpoint(MakeOptional<int16_t>(static_cast<int16_t>(1900)));
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdownCluster = MakeDefer([&cluster] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    // The first lookup validates the handle. Fail the second one, which reads the setpoints to apply.
    mPresetsDelegate.mGetPresetAtIndexCallCount  = 0;
    mPresetsDelegate.mFailGetPresetAtIndexOnCall = 2;

    Commands::SetActivePresetRequest::Type cmd;
    cmd.presetHandle = DataModel::MakeNullable(ByteSpan(handle));
    auto result      = tester.Invoke(cmd);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::Failure));

    temperature heat = 0;
    EXPECT_EQ(tester.ReadAttribute(OccupiedHeatingSetpoint::Id, heat), Status::Success);
    EXPECT_EQ(heat, 2000);
}

TEST_F(ThermostatTestFixture, TestPresetsWriteReportsLookupError)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 'P', 'R', 'S', 'T' };
    ASSERT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdownCluster = MakeDefer([&cluster] { cluster.Shutdown(ClusterShutdownType::kClusterShutdown); });

    Commands::AtomicRequest::Type beginRequest;
    beginRequest.requestType       = AtomicRequestTypeEnum::kBeginWrite;
    AttributeId attributeIds[]     = { Presets::Id };
    beginRequest.attributeRequests = DataModel::List<const AttributeId>(attributeIds);
    beginRequest.timeout           = MakeOptional<uint16_t>(static_cast<uint16_t>(5000));
    ASSERT_TRUE(tester.Invoke(beginRequest).IsSuccess());

    // The preset exists, so a failed lookup must not be reported as NotFound.
    mPresetsDelegate.mGetPresetAtIndexError = CHIP_ERROR_INTERNAL;

    Structs::PresetStruct::Type writtenPreset;
    writtenPreset.presetScenario          = PresetScenarioEnum::kOccupied;
    writtenPreset.presetHandle            = DataModel::MakeNullable(ByteSpan(handle));
    Structs::PresetStruct::Type newList[] = { writtenPreset };
    auto payload                          = DataModel::List<const Structs::PresetStruct::Type>(newList);
    EXPECT_EQ(tester.WriteAttribute(Presets::Id, payload, ListWritingPattern::ReplaceAll), CHIP_ERROR_INTERNAL);
}

TEST_F(ThermostatTestFixture, TestManualSetpointChangeClearsActivePreset)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kCooling, Feature::kPresets);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    uint8_t handle[4] = { 1, 2, 3, 4 };
    EXPECT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    mPresetsDelegate.mPresets.push_back(preset);
    EXPECT_EQ(mPresetsDelegate.SetActivePresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mCoolingDelegate,
                              mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Active preset is set
    ASSERT_FALSE(mPresetsDelegate.mActivePresetHandle.IsNull());

    // When occupied, writing OccupiedHeatingSetpoint is an active setpoint change
    EXPECT_EQ(tester.WriteAttribute(OccupiedHeatingSetpoint::Id, static_cast<temperature>(2100)), Status::Success);

    // Per Matter spec, manually updating the active setpoint clears the active preset handle to null
    EXPECT_TRUE(mPresetsDelegate.mActivePresetHandle.IsNull());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(ThermostatTestFixture, PrecommitPresetsFailsWhenMatchingPendingPresetLookupErrors)
{
    BitFlags<Feature> features(Feature::kHeating, Feature::kPresets);

    PresetStructWithOwnedMembers preset;
    preset.SetPresetScenario(PresetScenarioEnum::kOccupied);
    const uint8_t handle[] = { 0x01 };
    ASSERT_EQ(preset.SetPresetHandle(DataModel::MakeNullable(ByteSpan(handle))), CHIP_NO_ERROR);
    preset.SetBuiltIn(DataModel::MakeNullable(true));
    preset.SetHeatingSetpoint(MakeOptional(static_cast<int16_t>(2000)));
    mPresetsDelegate.mPresets.push_back(preset);

    ThermostatCluster cluster(kTestEndpointId, features, MakeConfig(), mThermostatDelegate, mHeatingDelegate, mPresetsDelegate);
    ClusterTester tester(cluster);
    SetupTesterSubject(tester);
    ASSERT_EQ(cluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(cluster.OnAtomicWriteBegin(Presets::Id), Status::Success);
    mPresetsDelegate.mGetPendingPresetAtIndexError = CHIP_ERROR_INTERNAL;

    // A lookup error in MatchingPendingPresetExists must abort precommit with InvalidInState rather than
    // treating the built-in preset as removed (ConstraintError).
    EXPECT_EQ(cluster.OnAtomicWritePrecommit(Presets::Id), Status::InvalidInState);

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
