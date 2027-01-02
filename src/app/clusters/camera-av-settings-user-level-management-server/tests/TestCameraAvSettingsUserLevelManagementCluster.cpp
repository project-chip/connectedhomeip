/*
 *    Copyright (c) 2025 Project CHIP Authors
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

#include <app/CommandHandler.h>
#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/InteractionModelEngine.h>
#include <app/SafeAttributePersistenceProvider.h>
#include <app/clusters/camera-av-settings-user-level-management-server/CameraAvSettingsUserLevelManagementCluster.h>
#include <app/clusters/camera-av-settings-user-level-management-server/CameraAvSettingsUserLevelManagementConstants.h>
#include <app/clusters/camera-av-settings-user-level-management-server/MigrateCameraAvSettingsUserLevelManagementCluster.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <app/data-model/Decode.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/CameraAvSettingsUserLevelManagement/Attributes.h>
#include <clusters/CameraAvSettingsUserLevelManagement/Commands.h>
#include <clusters/CameraAvSettingsUserLevelManagement/Enums.h>
#include <clusters/CameraAvSettingsUserLevelManagement/Metadata.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/Defer.h>
#include <lib/support/ReadOnlyBuffer.h>

#include <string>

namespace {

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::CameraAvSettingsUserLevelManagement;

using namespace Protocols::InteractionModel;
using namespace chip::Testing;

using chip::Testing::IsAcceptedCommandsListEqualTo;
using chip::Testing::IsAttributesListEqualTo;

static constexpr chip::EndpointId kTestEndpointId = 1;
static constexpr uint8_t testMaxPresets           = 5;

// Minimal mock delegate for testing
class MockCameraAvSettingsUserLevelManagementDelegate : public CameraAvSettingsUserLevelManagementDelegate
{
public:
    void ShutdownApp() {}

    bool CanChangeMPTZ() { return true; }

    void VideoStreamAllocated(uint16_t aStreamID) {}
    void VideoStreamDeallocated(uint16_t aStreamID) {}
    void DefaultViewportUpdated(Globals::Structs::ViewportStruct::Type aViewport) {}

    Status MPTZSetPosition(Optional<int16_t> aPan, Optional<int16_t> aTilt, Optional<uint8_t> aZoom, PhysicalPTZCallback * callback)
    {
        return Status::Success;
    }

    Status MPTZRelativeMove(Optional<int16_t> aPan, Optional<int16_t> aTilt, Optional<uint8_t> aZoom,
                            PhysicalPTZCallback * callback)
    {
        return Status::Success;
    }

    Status MPTZMoveToPreset(uint8_t aPreset, Optional<int16_t> aPan, Optional<int16_t> aTilt, Optional<uint8_t> aZoom,
                            PhysicalPTZCallback * callback)
    {
        return Status::Success;
    }

    Status MPTZSavePreset(uint8_t aPreset)
    {
        ++mSavePresetCalls;
        return Status::Success;
    }

    size_t mSavePresetCalls = 0;

    Status MPTZRemovePreset(uint8_t aPreset) { return Status::Success; }

    Status DPTZSetViewport(uint16_t aVideoStreamID, Globals::Structs::ViewportStruct::Type aViewport) { return Status::Success; }

    Status DPTZRelativeMove(uint16_t aVideoStreamID, Optional<int16_t> aDeltaX, Optional<int16_t> aDeltaY,
                            Optional<int8_t> aZoomDelta, Globals::Structs::ViewportStruct::Type & aViewport)
    {
        return Status::Success;
    }

    virtual CHIP_ERROR PersistentAttributesLoadedCallback() { return CHIP_NO_ERROR; }
};

struct TestCameraAvSettingsUserLevelManagementCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestCameraAvSettingsUserLevelManagementCluster() :
        mServer(kTestEndpointId,
                chip::BitFlags<Feature>(Feature::kDigitalPTZ, Feature::kMechanicalPan, Feature::kMechanicalTilt,
                                        Feature::kMechanicalZoom, Feature::kMechanicalPresets),
                testMaxPresets),
        mClusterTester(mServer)
    {}

    void SetUp() override
    {
        mServer.SetDelegate(&mMockDelegate);
        EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    }

    void TearDown() override { mServer.Shutdown(ClusterShutdownType::kClusterShutdown); }

    MockCameraAvSettingsUserLevelManagementDelegate mMockDelegate;
    CameraAvSettingsUserLevelManagementCluster mServer;
    ClusterTester mClusterTester;
};

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, TestAttributes)
{
    ASSERT_TRUE(IsAttributesListEqualTo(mServer,
                                        {
                                            Attributes::MPTZPosition::kMetadataEntry,
                                            Attributes::MaxPresets::kMetadataEntry,
                                            Attributes::MPTZPresets::kMetadataEntry,
                                            Attributes::DPTZStreams::kMetadataEntry,
                                            Attributes::ZoomMax::kMetadataEntry,
                                            Attributes::TiltMin::kMetadataEntry,
                                            Attributes::TiltMax::kMetadataEntry,
                                            Attributes::PanMin::kMetadataEntry,
                                            Attributes::PanMax::kMetadataEntry,
                                            Attributes::MovementState::kMetadataEntry,
                                        }));
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZPresetsAttributeGatedOnMechanicalPresetsFeature)
{
    // MechanicalPresets without MechanicalPan MUST still expose MPTZPresets (and MaxPresets).
    CameraAvSettingsUserLevelManagementCluster tiltAndPresetsServer(
        kTestEndpointId, chip::BitFlags<Feature>(Feature::kMechanicalTilt, Feature::kMechanicalPresets), testMaxPresets);
    EXPECT_TRUE(IsAttributesListEqualTo(tiltAndPresetsServer,
                                        {
                                            Attributes::MPTZPosition::kMetadataEntry,
                                            Attributes::MaxPresets::kMetadataEntry,
                                            Attributes::MPTZPresets::kMetadataEntry,
                                            Attributes::TiltMin::kMetadataEntry,
                                            Attributes::TiltMax::kMetadataEntry,
                                            Attributes::MovementState::kMetadataEntry,
                                        }));

    // MechanicalPan without MechanicalPresets MUST NOT expose MPTZPresets (or MaxPresets).
    CameraAvSettingsUserLevelManagementCluster panOnlyServer(kTestEndpointId, chip::BitFlags<Feature>(Feature::kMechanicalPan),
                                                             testMaxPresets);
    EXPECT_TRUE(IsAttributesListEqualTo(panOnlyServer,
                                        {
                                            Attributes::MPTZPosition::kMetadataEntry,
                                            Attributes::PanMin::kMetadataEntry,
                                            Attributes::PanMax::kMetadataEntry,
                                            Attributes::MovementState::kMetadataEntry,
                                        }));
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, TestCommands)
{
    ASSERT_TRUE(IsAcceptedCommandsListEqualTo(mServer,
                                              {
                                                  Commands::MPTZSetPosition::kMetadataEntry,
                                                  Commands::MPTZRelativeMove::kMetadataEntry,
                                                  Commands::MPTZMoveToPreset::kMetadataEntry,
                                                  Commands::MPTZSavePreset::kMetadataEntry,
                                                  Commands::MPTZRemovePreset::kMetadataEntry,
                                                  Commands::DPTZSetViewport::kMetadataEntry,
                                                  Commands::DPTZRelativeMove::kMetadataEntry,
                                              }));
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, TestReadClusterRevision)
{
    uint16_t clusterRevision = 0;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision), CHIP_NO_ERROR);
    EXPECT_EQ(clusterRevision, kRevision);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ReadAllAttributesWithClusterTesterTest)
{
    uint8_t maxPresets = 0;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MaxPresets::Id, maxPresets), CHIP_NO_ERROR);
    ASSERT_EQ(testMaxPresets, maxPresets);

    uint8_t zoomMax = 0;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::ZoomMax::Id, zoomMax), CHIP_NO_ERROR);
    ASSERT_LE(zoomMax, kZoomMaxMaxValue);
    ASSERT_GE(zoomMax, kZoomMaxMinValue);

    int16_t tiltMin = 0;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::TiltMin::Id, tiltMin), CHIP_NO_ERROR);
    ASSERT_LE(tiltMin, kTiltMinMaxValue);
    ASSERT_GE(tiltMin, kTiltMinMinValue);

    int16_t tiltMax = 0;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::TiltMax::Id, tiltMax), CHIP_NO_ERROR);
    ASSERT_LE(tiltMax, kTiltMaxMaxValue);
    ASSERT_GE(tiltMax, kTiltMaxMinValue);

    int16_t panMin = 0;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::PanMin::Id, panMin), CHIP_NO_ERROR);
    ASSERT_LE(panMin, kPanMinMaxValue);
    ASSERT_GE(panMin, kPanMinMinValue);

    int16_t panMax = 0;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::PanMax::Id, panMax), CHIP_NO_ERROR);
    ASSERT_LE(panMax, kPanMaxMaxValue);
    ASSERT_GE(panMax, kPanMaxMinValue);

    Structs::MPTZStruct::DecodableType mptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, mptzPosition), CHIP_NO_ERROR);
    ASSERT_LE(mptzPosition.pan.Value(), panMax);
    ASSERT_GE(mptzPosition.pan.Value(), panMin);
    ASSERT_LE(mptzPosition.tilt.Value(), tiltMax);
    ASSERT_GE(mptzPosition.tilt.Value(), tiltMin);
    ASSERT_LE(mptzPosition.zoom.Value(), zoomMax);
    ASSERT_GE(mptzPosition.zoom.Value(), kZoomMinValue);

    // No commands have been invoked, we should be Idle
    PhysicalMovementEnum movementState;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kIdle);

    // On startup there should be no presets and no streams set
    Attributes::MPTZPresets::TypeInfo::DecodableType mptzPresets;
    size_t presetsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(0));

    Attributes::DPTZStreams::TypeInfo::DecodableType dptzStreams;
    size_t streamsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(0));
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZSetPositionCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZSetPosition::Id };
    Commands::MPTZSetPosition::DecodableType commandData;

    // Set new values of pan, tilt, zoom to be the mid-point of their allowed ranges
    int16_t testPan  = (kPanMaxMaxValue - kPanMinMinValue) / 2;
    int16_t testTilt = (kTiltMaxMaxValue - kTiltMinMinValue) / 2;
    uint8_t testZoom = (kZoomMaxMaxValue - kZoomMinValue) / 2;

    commandData.pan.Emplace(testPan);
    commandData.tilt.Emplace(testTilt);
    commandData.zoom.Emplace(testZoom);

    auto response = mServer.GetLogic().HandleMPTZSetPosition(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus. We're explicitly checking as clang complains on use
    // of Optional without checking if a form ASSERT_TRUE(response.has_value()) is used.
    if (response.has_value())
    {
        ASSERT_TRUE(response.value().IsSuccess());
    }
    else
    {
        // Fail the test case
        FAIL();
    }

    // Server should think the device is moving until the app callsback, verify that the MovementState is correct
    PhysicalMovementEnum movementState;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kMoving);

    // Fake the delegate callback
    mServer.GetLogic().OnPhysicalMovementComplete(Status::Success);

    // Verify that the values in the attribute are the values set by the command
    Structs::MPTZStruct::DecodableType mptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, mptzPosition), CHIP_NO_ERROR);
    ASSERT_EQ(mptzPosition.pan.Value(), testPan);
    ASSERT_EQ(mptzPosition.tilt.Value(), testTilt);
    ASSERT_EQ(mptzPosition.zoom.Value(), testZoom);

    // Verify that the MovementState has returned to Idle
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kIdle);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZRelativeMoveCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZRelativeMove::Id };
    Commands::MPTZRelativeMove::DecodableType commandData;

    // Get the current values of MPTZ, these should be the server defaults (0,0,1)
    Structs::MPTZStruct::DecodableType startingMptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, startingMptzPosition), CHIP_NO_ERROR);

    // Set relative values of pan, tilt, zoom to be the +10
    int16_t relativePan  = 10;
    int16_t relativeTilt = 10;
    int8_t relativeZoom  = 10;

    commandData.panDelta.Emplace(relativePan);
    commandData.tiltDelta.Emplace(relativeTilt);
    commandData.zoomDelta.Emplace(relativeZoom);

    auto response = mServer.GetLogic().HandleMPTZRelativeMove(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_TRUE(response.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Server should think the device is moving until the app callsback, verify that the MovementState is correct
    PhysicalMovementEnum movementState;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kMoving);

    // Fake the delegate callback
    mServer.GetLogic().OnPhysicalMovementComplete(Status::Success);

    // Verify that the values in the attribute are the values set by the command
    Structs::MPTZStruct::DecodableType movedMptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, movedMptzPosition), CHIP_NO_ERROR);
    ASSERT_EQ(movedMptzPosition.pan.Value(), startingMptzPosition.pan.Value() + relativePan);
    ASSERT_EQ(movedMptzPosition.tilt.Value(), startingMptzPosition.tilt.Value() + relativeTilt);
    ASSERT_EQ(movedMptzPosition.zoom.Value(), startingMptzPosition.zoom.Value() + relativeZoom);

    // Verify that the MovementState has returned to Idle
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kIdle);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZSavePresetCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZSavePreset::Id };
    Commands::MPTZSavePreset::DecodableType commandData;

    // Presets attribute should be empty
    Attributes::MPTZPresets::TypeInfo::DecodableType mptzPresets;
    size_t presetsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(0));

    // Get the current values of MPTZ, these should be the server defaults (0,0,1)
    Structs::MPTZStruct::DecodableType currentMptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, currentMptzPosition), CHIP_NO_ERROR);

    // Save the current values as a preset
    chip::CharSpan presetName("DefaultPreset"_span);
    uint8_t presetIDAsInt = 2;

    commandData.name = presetName;
    commandData.presetID.Emplace(presetIDAsInt);
    auto response = mServer.GetLogic().HandleMPTZSavePreset(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_TRUE(response.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Verify that there is a single saved preset. The values match those of the current MPTZ Position
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(1));

    auto it = mptzPresets.begin();
    while (it.Next())
    {
        ASSERT_EQ(*it.GetValue().name.data(), *presetName.data());
        ASSERT_EQ(it.GetValue().presetID, presetIDAsInt);
    }

    // As we provided a Preset ID of 2, the next Preset to use should still be 1
    ASSERT_EQ(mServer.GetLogic().mCurrentPresetID, 1);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZPresetHelperRejectsOverlengthNames)
{
    MPTZPresetHelper preset;
    EXPECT_TRUE(preset.SetName("01234567890123456789012345678901"_span));
    const std::string originalName = preset.GetName();
    ASSERT_EQ(originalName.size(), 32u);

    const std::string reportName(132, 'a');
    const std::string boundaryName(33, 'b');
    const std::string multibyteName = std::string(30, 'c') + "\xE7\x95\x8C";
    const CharSpan invalidNames[]   = { CharSpan(reportName.data(), reportName.size()),
                                        CharSpan(boundaryName.data(), boundaryName.size()),
                                        CharSpan(multibyteName.data(), multibyteName.size()) };
    for (CharSpan name : invalidNames)
    {
        EXPECT_FALSE(preset.SetName(name));
        EXPECT_EQ(preset.GetName(), originalName);
        MPTZPresetHelper constructed(1, name, mServer.GetLogic().GetMptzPosition());
        EXPECT_TRUE(constructed.GetName().empty());
    }

    EXPECT_TRUE(preset.SetName(""_span));
    EXPECT_TRUE(preset.GetName().empty());
    const std::string validMultibyteName = std::string(29, 'c') + "\xE7\x95\x8C";
    MPTZPresetHelper constructed(1, CharSpan(validMultibyteName.data(), validMultibyteName.size()),
                                 mServer.GetLogic().GetMptzPosition());
    EXPECT_EQ(constructed.GetName(), validMultibyteName);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZSavePresetRejectsOverlengthNewNames)
{
    const std::string reportName(132, 'a');
    const std::string boundaryName(33, 'b');
    const std::string multibyteName = std::string(30, 'c') + "\xE7\x95\x8C";
    const CharSpan invalidNames[]   = { CharSpan(reportName.data(), reportName.size()),
                                        CharSpan(boundaryName.data(), boundaryName.size()),
                                        CharSpan(multibyteName.data(), multibyteName.size()) };
    const ConcreteAttributePath presetsPath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, Attributes::MPTZPresets::Id);
    auto & persistence      = mClusterTester.GetTestContext().AttributePersistenceProvider();
    const size_t storedKeys = mClusterTester.GetTestContext().StorageDelegate().GetNumKeys();
    mClusterTester.GetDirtyList().clear();

    for (bool providePresetID : { false, true })
    {
        for (CharSpan name : invalidNames)
        {
            Commands::MPTZSavePreset::Type request;
            request.name = name;
            if (providePresetID)
            {
                request.presetID.SetValue(2);
            }
            auto result = mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request);
            EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));
            EXPECT_EQ(mMockDelegate.mSavePresetCalls, 0u);
            EXPECT_EQ(mServer.GetLogic().mCurrentPresetID, 1);
            EXPECT_TRUE(mServer.GetLogic().mMptzPresetHelpers.empty());
            EXPECT_TRUE(mClusterTester.GetDirtyList().empty());
            EXPECT_EQ(mClusterTester.GetTestContext().StorageDelegate().GetNumKeys(), storedKeys);

            Attributes::MPTZPresets::TypeInfo::DecodableType presets;
            ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
            size_t count = 0;
            ASSERT_EQ(presets.ComputeSize(&count), CHIP_NO_ERROR);
            EXPECT_EQ(count, 0u);

            uint8_t buffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
            MutableByteSpan stored(buffer);
            EXPECT_EQ(persistence.ReadValue(presetsPath, stored), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
        }
    }

    // A valid request must still use the first ID after all rejected requests.
    Commands::MPTZSavePreset::Type request;
    request.name = "01234567890123456789012345678901"_span;
    ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, 1u);
    ASSERT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 1u);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[0].GetPresetID(), 1);
    EXPECT_TRUE(mClusterTester.IsAttributeDirty(Attributes::MPTZPresets::Id));
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZSavePresetRejectedNameDoesNotAdvancePresetID)
{
    Commands::MPTZSavePreset::Type request;
    request.name = "FirstPreset"_span;
    ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
    ASSERT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 1u);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[0].GetPresetID(), 1);
    EXPECT_EQ(mServer.GetLogic().mCurrentPresetID, 2);

    mClusterTester.GetDirtyList().clear();
    request.name = "012345678901234567890123456789012"_span;
    auto result  = mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, 1u);
    EXPECT_EQ(mServer.GetLogic().mCurrentPresetID, 2);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 1u);
    EXPECT_TRUE(mClusterTester.GetDirtyList().empty());

    request.name = "SecondPreset"_span;
    ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
    ASSERT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 2u);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[1].GetPresetID(), 2);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZSavePresetRejectsOverlengthUpdates)
{
    Commands::MPTZSavePreset::Type request;
    request.presetID.SetValue(1);
    request.name = "SavedPreset"_span;
    ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
    const ConcreteAttributePath presetsPath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, Attributes::MPTZPresets::Id);
    auto & persistence = mClusterTester.GetTestContext().AttributePersistenceProvider();
    uint8_t beforeBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
    MutableByteSpan before(beforeBuffer);
    ASSERT_EQ(persistence.ReadValue(presetsPath, before), CHIP_NO_ERROR);

    // An accepted update would capture this new position; rejection must retain the saved position.
    mServer.GetLogic().SetPan(MakeOptional(static_cast<int16_t>(7)));
    mClusterTester.GetDirtyList().clear();
    const std::string reportName(132, 'a');
    const std::string boundaryName(33, 'b');
    const std::string multibyteName = std::string(30, 'c') + "\xE7\x95\x8C";
    const CharSpan invalidNames[]   = { CharSpan(reportName.data(), reportName.size()),
                                        CharSpan(boundaryName.data(), boundaryName.size()),
                                        CharSpan(multibyteName.data(), multibyteName.size()) };

    for (CharSpan name : invalidNames)
    {
        request.name = name;
        auto result  = mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request);
        EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));
        EXPECT_EQ(mMockDelegate.mSavePresetCalls, 1u);
        EXPECT_EQ(mServer.GetLogic().mCurrentPresetID, 2);
        EXPECT_TRUE(mClusterTester.GetDirtyList().empty());

        Attributes::MPTZPresets::TypeInfo::DecodableType presets;
        ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
        auto it = presets.begin();
        ASSERT_TRUE(it.Next());
        EXPECT_EQ(it.GetValue().presetID, 1);
        EXPECT_TRUE(it.GetValue().name.data_equal("SavedPreset"_span));
        ASSERT_TRUE(it.GetValue().settings.pan.HasValue());
        EXPECT_EQ(it.GetValue().settings.pan.Value(), kDefaultPan);
        EXPECT_FALSE(it.Next());
        EXPECT_EQ(it.GetStatus(), CHIP_NO_ERROR);

        uint8_t afterBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
        MutableByteSpan after(afterBuffer);
        ASSERT_EQ(persistence.ReadValue(presetsPath, after), CHIP_NO_ERROR);
        EXPECT_TRUE(before.data_equal(after));
    }

    request.name = "01234567890123456789012345678901"_span;
    ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, 2u);
    ASSERT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 1u);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[0].GetMptzPosition().pan.Value(), 7);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZSavePresetAcceptsNameLengthBoundaries)
{
    const std::string multibyteName = std::string(29, 'c') + "\xE7\x95\x8C";
    const CharSpan names[]          = { ""_span, "A"_span, "01234567890123456789012345678901"_span,
                                        CharSpan(multibyteName.data(), multibyteName.size()) };
    uint8_t presetID                = 1;
    for (CharSpan name : names)
    {
        Commands::MPTZSavePreset::Type request;
        request.name = name;
        ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
        Attributes::MPTZPresets::TypeInfo::DecodableType presets;
        ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
        auto it = presets.begin();
        for (uint8_t id = 1; id <= presetID; ++id)
        {
            ASSERT_TRUE(it.Next());
            EXPECT_EQ(it.GetValue().presetID, id);
            EXPECT_TRUE(it.GetValue().name.data_equal(names[id - 1]));
        }
        EXPECT_FALSE(it.Next());
        EXPECT_EQ(it.GetStatus(), CHIP_NO_ERROR);
        ++presetID;
    }
    EXPECT_EQ(mServer.GetLogic().mCurrentPresetID, 5);

    for (CharSpan name : names)
    {
        Commands::MPTZSavePreset::Type request;
        request.presetID.SetValue(1);
        request.name = name;
        ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
        EXPECT_EQ(mServer.GetLogic().mCurrentPresetID, 5);
        EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 4u);
        EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[0].GetName(), std::string(name.data(), name.size()));
    }
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, 8u);

    MockCameraAvSettingsUserLevelManagementDelegate restoredDelegate;
    CameraAvSettingsUserLevelManagementCluster restored(kTestEndpointId, mServer.GetLogic().mFeatures, testMaxPresets);
    restored.SetDelegate(&restoredDelegate);
    ASSERT_EQ(restored.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&restored] { restored.Shutdown(ClusterShutdownType::kClusterShutdown); });
    ClusterTester restoredTester(restored);
    Attributes::MPTZPresets::TypeInfo::DecodableType presets;
    ASSERT_EQ(restoredTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
    auto it = presets.begin();
    for (uint8_t id = 1; id <= 4; ++id)
    {
        ASSERT_TRUE(it.Next());
        EXPECT_EQ(it.GetValue().presetID, id);
        EXPECT_TRUE(it.GetValue().name.data_equal(id == 1 ? names[3] : names[id - 1]));
    }
    EXPECT_FALSE(it.Next());
    EXPECT_EQ(it.GetStatus(), CHIP_NO_ERROR);
    EXPECT_EQ(restoredDelegate.mSavePresetCalls, 0u);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZSavePresetFullListHonorsNameLengthBoundary)
{
    constexpr CharSpan maxName = "01234567890123456789012345678901"_span;
    Commands::MPTZSavePreset::Type request;
    request.name = maxName;
    for (uint8_t id = 1; id <= testMaxPresets; ++id)
    {
        ASSERT_TRUE(mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
    }
    ASSERT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), testMaxPresets);
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, testMaxPresets);

    const ConcreteAttributePath presetsPath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, Attributes::MPTZPresets::Id);
    auto & persistence = mClusterTester.GetTestContext().AttributePersistenceProvider();
    uint8_t beforeBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
    MutableByteSpan before(beforeBuffer);
    ASSERT_EQ(persistence.ReadValue(presetsPath, before), CHIP_NO_ERROR);

    mClusterTester.GetDirtyList().clear();
    const std::string overlengthName(33, 'a');
    request.name = CharSpan(overlengthName.data(), overlengthName.size());
    auto result  = mClusterTester.Invoke(Commands::MPTZSavePreset::Id, request);
    EXPECT_EQ(result.GetStatusCode(), ClusterStatusCode(Status::ConstraintError));
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, testMaxPresets);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), testMaxPresets);
    EXPECT_TRUE(mClusterTester.GetDirtyList().empty());

    uint8_t afterBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
    MutableByteSpan after(afterBuffer);
    ASSERT_EQ(persistence.ReadValue(presetsPath, after), CHIP_NO_ERROR);
    EXPECT_TRUE(before.data_equal(after));

    MockCameraAvSettingsUserLevelManagementDelegate restoredDelegate;
    CameraAvSettingsUserLevelManagementCluster restored(kTestEndpointId, mServer.GetLogic().mFeatures, testMaxPresets);
    restored.SetDelegate(&restoredDelegate);
    ASSERT_EQ(restored.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
    auto shutdown = MakeDefer([&restored] { restored.Shutdown(ClusterShutdownType::kClusterShutdown); });
    ClusterTester restoredTester(restored);
    Attributes::MPTZPresets::TypeInfo::DecodableType presets;
    ASSERT_EQ(restoredTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
    auto it = presets.begin();
    for (uint8_t id = 1; id <= testMaxPresets; ++id)
    {
        ASSERT_TRUE(it.Next());
        EXPECT_EQ(it.GetValue().presetID, id);
        EXPECT_TRUE(it.GetValue().name.data_equal(maxName));
    }
    EXPECT_FALSE(it.Next());
    EXPECT_EQ(it.GetStatus(), CHIP_NO_ERROR);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, MPTZPresetsSkipOverlengthStoredNames)
{
    const std::string reportName(132, 'a');
    const std::string boundaryName(33, 'b');
    const std::string multibyteName = std::string(30, 'c') + "\xE7\x95\x8C";
    const CharSpan invalidNames[]   = { CharSpan(reportName.data(), reportName.size()),
                                        CharSpan(boundaryName.data(), boundaryName.size()),
                                        CharSpan(multibyteName.data(), multibyteName.size()) };
    const ConcreteAttributePath presetsPath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, Attributes::MPTZPresets::Id);
    auto & persistence = mClusterTester.GetTestContext().AttributePersistenceProvider();

    for (CharSpan name : invalidNames)
    {
        uint8_t buffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
        TLV::TLVWriter writer;
        writer.Init(buffer);
        TLV::TLVType arrayType;
        ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType), CHIP_NO_ERROR);
        Structs::MPTZPresetStruct::Type preset;
        preset.presetID = 1;
        preset.name     = "01234567890123456789012345678901"_span;
        preset.settings = mServer.GetLogic().GetMptzPosition();
        ASSERT_EQ(preset.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
        preset.presetID = 2;
        preset.name     = name;
        ASSERT_EQ(preset.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
        ASSERT_EQ(writer.EndContainer(arrayType), CHIP_NO_ERROR);
        ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);
        const ByteSpan encoded(buffer, writer.GetLengthWritten());
        ASSERT_EQ(persistence.WriteValue(presetsPath, encoded), CHIP_NO_ERROR);

        MockCameraAvSettingsUserLevelManagementDelegate restoredDelegate;
        CameraAvSettingsUserLevelManagementCluster restored(kTestEndpointId, mServer.GetLogic().mFeatures, testMaxPresets);
        restored.SetDelegate(&restoredDelegate);
        ASSERT_EQ(restored.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
        auto shutdown = MakeDefer([&restored] { restored.Shutdown(ClusterShutdownType::kClusterShutdown); });
        ClusterTester restoredTester(restored);
        Attributes::MPTZPresets::TypeInfo::DecodableType presets;
        ASSERT_EQ(restoredTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
        size_t count = 0;
        ASSERT_EQ(presets.ComputeSize(&count), CHIP_NO_ERROR);
        EXPECT_EQ(count, 1u);
        ASSERT_EQ(restored.GetLogic().mMptzPresetHelpers.size(), 1u);
        EXPECT_EQ(restored.GetLogic().mMptzPresetHelpers[0].GetPresetID(), 1);
        EXPECT_EQ(restored.GetLogic().mMptzPresetHelpers[0].GetName(), "01234567890123456789012345678901");
        EXPECT_EQ(restoredDelegate.mSavePresetCalls, 0u);

        uint8_t storedBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
        MutableByteSpan stored(storedBuffer);
        ASSERT_EQ(persistence.ReadValue(presetsPath, stored), CHIP_NO_ERROR);
        EXPECT_TRUE(encoded.data_equal(stored));

        Commands::MPTZSavePreset::Type request;
        request.presetID.SetValue(1);
        request.name = "UpdatedAfterReload"_span;
        ASSERT_TRUE(restoredTester.Invoke(Commands::MPTZSavePreset::Id, request).IsSuccess());
        ASSERT_EQ(restored.GetLogic().mMptzPresetHelpers.size(), 1u);
        EXPECT_EQ(restored.GetLogic().mMptzPresetHelpers[0].GetPresetID(), 1);
        EXPECT_EQ(restored.GetLogic().mMptzPresetHelpers[0].GetName(), "UpdatedAfterReload");

        uint8_t cleanedBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
        MutableByteSpan cleaned(cleanedBuffer);
        ASSERT_EQ(persistence.ReadValue(presetsPath, cleaned), CHIP_NO_ERROR);
        EXPECT_FALSE(encoded.data_equal(cleaned));

        TLV::TLVReader reader;
        reader.Init(cleaned);
        ASSERT_EQ(reader.Next(TLV::kTLVType_Array, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType storedArrayType;
        ASSERT_EQ(reader.EnterContainer(storedArrayType), CHIP_NO_ERROR);
        ASSERT_EQ(reader.Next(), CHIP_NO_ERROR);
        Structs::MPTZPresetStruct::DecodableType storedPreset;
        ASSERT_EQ(DataModel::Decode(reader, storedPreset), CHIP_NO_ERROR);
        EXPECT_EQ(storedPreset.presetID, 1);
        EXPECT_TRUE(storedPreset.name.data_equal("UpdatedAfterReload"_span));
        EXPECT_EQ(reader.Next(), CHIP_ERROR_END_OF_TLV);
        EXPECT_EQ(reader.ExitContainer(storedArrayType), CHIP_NO_ERROR);
    }
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZMoveToPresetCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPathMove{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZMoveToPreset::Id };
    Commands::MPTZMoveToPreset::DecodableType moveToPresetCommandData;
    ConcreteCommandPath kCommandPathMPTZSet{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZSetPosition::Id };
    Commands::MPTZSetPosition::DecodableType mptzSetCommandData;
    ConcreteCommandPath kCommandPathMPTZSave{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZSavePreset::Id };
    Commands::MPTZSavePreset::DecodableType savePresetCommandData;

    // Presets attribute should be empty
    Attributes::MPTZPresets::TypeInfo::DecodableType mptzPresets;
    size_t presetsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(0));

    // Try to move to a preset, this should fail with NOT FOUND
    uint8_t presetIDAsInt = 2;

    moveToPresetCommandData.presetID = presetIDAsInt;
    auto moveResponse = mServer.GetLogic().HandleMPTZMoveToPreset(commandHandler, kCommandPathMove, moveToPresetCommandData);

    // The response should contain an ActionReturnStatus
    if (moveResponse.has_value())
    {
        ASSERT_EQ(moveResponse.value().GetStatusCode().GetStatus(), Status::NotFound);
    }
    else
    {
        FAIL();
    }

    // Save the current values of MPTZ as a preset
    chip::CharSpan presetName("DefaultPreset"_span);
    savePresetCommandData.name = presetName;
    savePresetCommandData.presetID.Emplace(presetIDAsInt);
    auto saveResponse = mServer.GetLogic().HandleMPTZSavePreset(commandHandler, kCommandPathMPTZSave, savePresetCommandData);

    // The response should contain an ActionReturnStatus
    if (saveResponse.has_value())
    {
        ASSERT_TRUE(saveResponse.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Save the stored preset settings; we know there is only one entry
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);

    int16_t presetPan;
    int16_t presetTilt;
    uint8_t presetZoom;

    auto it = mptzPresets.begin();
    while (it.Next())
    {
        presetPan  = it.GetValue().settings.pan.Value();
        presetTilt = it.GetValue().settings.tilt.Value();
        presetZoom = it.GetValue().settings.zoom.Value();
    }

    // Set the MPTZ position to be the mid-points of the allowed ranges
    int16_t testPan  = (kPanMaxMaxValue - kPanMinMinValue) / 2;
    int16_t testTilt = (kTiltMaxMaxValue - kTiltMinMinValue) / 2;
    uint8_t testZoom = (kZoomMaxMaxValue - kZoomMinValue) / 2;

    mptzSetCommandData.pan.Emplace(testPan);
    mptzSetCommandData.tilt.Emplace(testTilt);
    mptzSetCommandData.zoom.Emplace(testZoom);

    auto setResponse = mServer.GetLogic().HandleMPTZSetPosition(commandHandler, kCommandPathMPTZSet, mptzSetCommandData);

    // The response should contain an ActionReturnStatus
    if (setResponse.has_value())
    {
        ASSERT_TRUE(setResponse.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Fake the delegate callback
    mServer.GetLogic().OnPhysicalMovementComplete(Status::Success);

    // Verify that the values in the attribute are the values set by the command
    Structs::MPTZStruct::DecodableType mptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, mptzPosition), CHIP_NO_ERROR);
    ASSERT_EQ(mptzPosition.pan.Value(), testPan);
    ASSERT_EQ(mptzPosition.tilt.Value(), testTilt);
    ASSERT_EQ(mptzPosition.zoom.Value(), testZoom);

    // Move to the preset
    moveResponse = mServer.GetLogic().HandleMPTZMoveToPreset(commandHandler, kCommandPathMove, moveToPresetCommandData);

    // The response should contain an ActionReturnStatus
    if (moveResponse.has_value())
    {
        ASSERT_TRUE(moveResponse.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Ensure we're "moving"
    PhysicalMovementEnum movementState;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kMoving);

    // Fake the callback
    mServer.GetLogic().OnPhysicalMovementComplete(Status::Success);

    // Ensure we've reverted to idle
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MovementState::Id, movementState), CHIP_NO_ERROR);
    ASSERT_EQ(movementState, PhysicalMovementEnum::kIdle);

    // Ensure the values in MPTZPosition are those of the Preset
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, mptzPosition), CHIP_NO_ERROR);
    ASSERT_EQ(mptzPosition.pan.Value(), presetPan);
    ASSERT_EQ(mptzPosition.tilt.Value(), presetTilt);
    ASSERT_EQ(mptzPosition.zoom.Value(), presetZoom);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZRemovePresetCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPathRemove{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZRemovePreset::Id };
    Commands::MPTZRemovePreset::DecodableType removePresetCommandData;
    ConcreteCommandPath kCommandPathMPTZSave{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZSavePreset::Id };
    Commands::MPTZSavePreset::DecodableType savePresetCommandData;

    // Presets attribute should be empty
    Attributes::MPTZPresets::TypeInfo::DecodableType mptzPresets;
    size_t presetsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(0));

    // Try to remove a preset, this should fail with NOT FOUND
    uint8_t presetIDAsInt = 2;

    removePresetCommandData.presetID = presetIDAsInt;
    auto removeResponse = mServer.GetLogic().HandleMPTZRemovePreset(commandHandler, kCommandPathRemove, removePresetCommandData);

    // The response should contain an ActionReturnStatus
    if (removeResponse.has_value())
    {
        ASSERT_EQ(removeResponse.value().GetStatusCode().GetStatus(), Status::NotFound);
    }
    else
    {
        FAIL();
    }

    // Save the current values of MPTZ as a preset
    chip::CharSpan presetName("DefaultPreset"_span);
    savePresetCommandData.name = presetName;
    savePresetCommandData.presetID.Emplace(presetIDAsInt);
    auto saveResponse = mServer.GetLogic().HandleMPTZSavePreset(commandHandler, kCommandPathMPTZSave, savePresetCommandData);

    // The response should contain an ActionReturnStatus
    if (saveResponse.has_value())
    {
        ASSERT_TRUE(saveResponse.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Verify that there is a single saved preset. The values match those of the current MPTZ Position
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(1));

    // Try to remove again, verify success
    removePresetCommandData.presetID = presetIDAsInt;
    removeResponse = mServer.GetLogic().HandleMPTZRemovePreset(commandHandler, kCommandPathRemove, removePresetCommandData);

    // The response should contain an ActionReturnStatus
    if (removeResponse.has_value())
    {
        ASSERT_TRUE(removeResponse.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Verify that there are no saved presets. The values match those of the current MPTZ Position
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(0));
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteDPTZSetViewportCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::DPTZSetViewport::Id };
    Commands::DPTZSetViewport::DecodableType commandData;

    // DPTZStreams attribute starts empty
    Attributes::DPTZStreams::TypeInfo::DecodableType dptzStreams;
    size_t streamsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED dptzStreams.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(0));

    // Try to set the viewport when no streams exist, this should fail with NOT FOUND
    uint8_t videoStreamID                           = 1;
    Globals::Structs::ViewportStruct::Type viewPort = { 0, 0, 1920, 1080 };
    commandData.videoStreamID                       = videoStreamID;
    commandData.viewport                            = viewPort;
    auto response = mServer.GetLogic().HandleDPTZSetViewport(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_EQ(response.value().GetStatusCode().GetStatus(), Status::NotFound);
    }
    else
    {
        FAIL();
    }

    // Allocate a video stream
    mServer.GetLogic().AddMoveCapableVideoStream(videoStreamID, viewPort);

    // Verify that DPTZStreams is now populated correctly
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED dptzStreams.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(1));

    auto it = dptzStreams.begin();
    while (it.Next())
    {
        ASSERT_EQ(it.GetValue().videoStreamID, videoStreamID);
        ASSERT_EQ(it.GetValue().viewport.x1, viewPort.x1);
        ASSERT_EQ(it.GetValue().viewport.x2, viewPort.x2);
        ASSERT_EQ(it.GetValue().viewport.y1, viewPort.y1);
        ASSERT_EQ(it.GetValue().viewport.y2, viewPort.y2);
    }

    // Try to set the viewport
    Globals::Structs::ViewportStruct::Type newViewPort = { 0, 0, 1280, 720 };
    commandData.viewport                               = newViewPort;

    response = mServer.GetLogic().HandleDPTZSetViewport(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_TRUE(response.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Verify this new viewport is in DPTZStreams
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);

    it = dptzStreams.begin();
    while (it.Next())
    {
        ASSERT_EQ(it.GetValue().videoStreamID, videoStreamID);
        ASSERT_EQ(it.GetValue().viewport.x1, newViewPort.x1);
        ASSERT_EQ(it.GetValue().viewport.x2, newViewPort.x2);
        ASSERT_EQ(it.GetValue().viewport.y1, newViewPort.y1);
        ASSERT_EQ(it.GetValue().viewport.y2, newViewPort.y2);
    }
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteDPTZRelativeMoveCommandTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::DPTZRelativeMove::Id };
    Commands::DPTZRelativeMove::DecodableType commandData;

    // DPTZStreams attribute starts empty
    Attributes::DPTZStreams::TypeInfo::DecodableType dptzStreams;
    size_t streamsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED dptzStreams.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(0));

    // Try to move the viewport when no streams exist, this should fail with NOT FOUND
    uint8_t videoStreamID = 1;
    int16_t deltaX        = 100;
    int16_t deltaY        = 100;
    int8_t zoomDelta      = -50;
    int8_t zoomDeltaFail  = 120;

    commandData.videoStreamID = videoStreamID;
    commandData.deltaX.Emplace(deltaX);
    commandData.deltaY.Emplace(deltaY);
    commandData.zoomDelta.Emplace(zoomDelta);

    auto response = mServer.GetLogic().HandleDPTZRelativeMove(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_EQ(response.value().GetStatusCode().GetStatus(), Status::NotFound);
    }
    else
    {
        FAIL();
    }

    // Allocate a video stream
    Globals::Structs::ViewportStruct::Type viewPort = { 0, 0, 1920, 1080 };
    mServer.GetLogic().AddMoveCapableVideoStream(videoStreamID, viewPort);

    // Try to move the viewport
    response = mServer.GetLogic().HandleDPTZRelativeMove(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_TRUE(response.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // The mock delegate has no means to verify the proposed change as the values needed are part of CameraAVStreams,
    // as such, the command above should just be successful as long as the delta is in range.

    // Try to move the viewport with an out of range zoomDelta
    commandData.zoomDelta.Emplace(zoomDeltaFail);
    response = mServer.GetLogic().HandleDPTZRelativeMove(commandHandler, kCommandPath, commandData);

    if (response.has_value())
    {
        ASSERT_EQ(response.value().GetStatusCode().GetStatus(), Status::ConstraintError);
    }
    else
    {
        FAIL();
    }
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, DPTZRelativeMoveRejectsMissingDeltaFields)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::DPTZRelativeMove::Id };

    uint16_t videoStreamID                          = 1;
    Globals::Structs::ViewportStruct::Type viewPort = { 0, 0, 1920, 1080 };
    mServer.GetLogic().AddMoveCapableVideoStream(videoStreamID, viewPort);

    // At least one of DeltaX, DeltaY, or ZoomDelta (O.d+) must be present.
    Commands::DPTZRelativeMove::DecodableType emptyMoveData;
    emptyMoveData.videoStreamID = videoStreamID;

    auto response = mServer.GetLogic().HandleDPTZRelativeMove(commandHandler, kCommandPath, emptyMoveData);
    ASSERT_TRUE(response.has_value());
    EXPECT_EQ(response.value().GetStatusCode().GetStatus(), Status::InvalidCommand);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZPositionPersistenceTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);

    // Set new values of pan, tilt, zoom to be the mid-point of their allowed ranges
    int16_t testPan  = (kPanMaxMaxValue - kPanMinMinValue) / 2;
    int16_t testTilt = (kTiltMaxMaxValue - kTiltMinMinValue) / 2;
    uint8_t testZoom = (kZoomMaxMaxValue - kZoomMinValue) / 2;

    mServer.GetLogic().SetPan(Optional<int16_t>(testPan));
    mServer.GetLogic().SetTilt(Optional<int16_t>(testTilt));
    mServer.GetLogic().SetZoom(Optional<uint8_t>(testZoom));

    // Verify that the values in the attribute are the values set
    Structs::MPTZStruct::DecodableType mptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, mptzPosition), CHIP_NO_ERROR);
    ASSERT_EQ(mptzPosition.pan.Value(), testPan);
    ASSERT_EQ(mptzPosition.tilt.Value(), testTilt);
    ASSERT_EQ(mptzPosition.zoom.Value(), testZoom);

    // Shutdown the Server
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    // Start the Server back up
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Make sure the attribute value has persisted
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, mptzPosition), CHIP_NO_ERROR);
    ASSERT_EQ(mptzPosition.pan.Value(), testPan);
    ASSERT_EQ(mptzPosition.tilt.Value(), testTilt);
    ASSERT_EQ(mptzPosition.zoom.Value(), testZoom);
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteMPTZPresetsPersistenceTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);
    ConcreteCommandPath kCommandPath{ 1, Clusters::CameraAvSettingsUserLevelManagement::Id, Commands::MPTZSavePreset::Id };
    Commands::MPTZSavePreset::DecodableType commandData;

    // Presets attribute should be empty
    Attributes::MPTZPresets::TypeInfo::DecodableType mptzPresets;
    size_t presetsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(0));

    // Get the current values of MPTZ, these should be the server defaults (0,0,1)
    Structs::MPTZStruct::DecodableType currentMptzPosition;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, currentMptzPosition), CHIP_NO_ERROR);

    // Save the current values as a preset
    chip::CharSpan presetName("DefaultPreset"_span);
    uint8_t presetIDAsInt = 2;

    commandData.name = presetName;
    commandData.presetID.Emplace(presetIDAsInt);
    auto response = mServer.GetLogic().HandleMPTZSavePreset(commandHandler, kCommandPath, commandData);

    // The response should contain an ActionReturnStatus
    if (response.has_value())
    {
        ASSERT_TRUE(response.value().IsSuccess());
    }
    else
    {
        FAIL();
    }

    // Verify that there is a single saved preset. The values match those of the current MPTZ Position
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(1));

    auto it = mptzPresets.begin();
    while (it.Next())
    {
        ASSERT_EQ(*it.GetValue().name.data(), *presetName.data());
        ASSERT_EQ(it.GetValue().presetID, presetIDAsInt);
    }

    // Shutdown the Server
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    // Start the Server back up
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Read the save presets, should be a single persisted value
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, mptzPresets), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED mptzPresets.ComputeSize(&presetsSize);
    ASSERT_EQ(presetsSize, static_cast<size_t>(1));

    it = mptzPresets.begin();
    while (it.Next())
    {
        ASSERT_EQ(*it.GetValue().name.data(), *presetName.data());
        ASSERT_EQ(it.GetValue().presetID, presetIDAsInt);
        ASSERT_EQ(it.GetValue().settings.pan.Value(), kDefaultPan);
        ASSERT_EQ(it.GetValue().settings.tilt.Value(), kDefaultTilt);
        ASSERT_EQ(it.GetValue().settings.zoom.Value(), kDefaultZoom);
    }
}

TEST_F(TestCameraAvSettingsUserLevelManagementCluster, ExecuteDPTZStreamsPersistenceTest)
{
    Testing::MockCommandHandler commandHandler;
    commandHandler.SetFabricIndex(1);

    // DPTZStreams attribute starts empty
    Attributes::DPTZStreams::TypeInfo::DecodableType dptzStreams;
    size_t streamsSize;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED dptzStreams.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(0));

    // Try to set the viewport when no streams exist, this should fail with NOT FOUND
    uint8_t videoStreamID                           = 1;
    Globals::Structs::ViewportStruct::Type viewPort = { 0, 0, 1920, 1080 };

    // Allocate a video stream
    mServer.GetLogic().AddMoveCapableVideoStream(videoStreamID, viewPort);

    // Verify that DPTZStreams is now populated correctly
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED dptzStreams.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(1));

    auto it = dptzStreams.begin();
    while (it.Next())
    {
        ASSERT_EQ(it.GetValue().videoStreamID, videoStreamID);
        ASSERT_EQ(it.GetValue().viewport.x1, viewPort.x1);
        ASSERT_EQ(it.GetValue().viewport.x2, viewPort.x2);
        ASSERT_EQ(it.GetValue().viewport.y1, viewPort.y1);
        ASSERT_EQ(it.GetValue().viewport.y2, viewPort.y2);
    }

    // Shutdown the Server
    mServer.Shutdown(ClusterShutdownType::kClusterShutdown);

    // Start the Server back up
    EXPECT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Verify that DPTZStreams has the persisted entry
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, dptzStreams), CHIP_NO_ERROR);
    TEMPORARY_RETURN_IGNORED dptzStreams.ComputeSize(&streamsSize);
    ASSERT_EQ(streamsSize, static_cast<size_t>(1));

    it = dptzStreams.begin();
    while (it.Next())
    {
        ASSERT_EQ(it.GetValue().videoStreamID, videoStreamID);
        ASSERT_EQ(it.GetValue().viewport.x1, viewPort.x1);
        ASSERT_EQ(it.GetValue().viewport.x2, viewPort.x2);
        ASSERT_EQ(it.GetValue().viewport.y1, viewPort.y1);
        ASSERT_EQ(it.GetValue().viewport.y2, viewPort.y2);
    }
}

// ---------------------------------------------------------------------------
// Migration tests for MigrateCameraAvSettingsUserLevelManagementCluster
// ---------------------------------------------------------------------------

struct TestMigrateCameraAvSettingsUserLevelManagementMigration : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestMigrateCameraAvSettingsUserLevelManagementMigration() :
        mServer(kTestEndpointId,
                chip::BitFlags<Feature>(Feature::kDigitalPTZ, Feature::kMechanicalPan, Feature::kMechanicalTilt,
                                        Feature::kMechanicalZoom, Feature::kMechanicalPresets),
                testMaxPresets),
        mClusterTester(mServer)
    {}

    void SetUp() override
    {
        mOldSafePersistence = app::GetSafeAttributePersistenceProvider();
        ASSERT_EQ(mSafePersistence.Init(&mClusterTester.GetTestContext().StorageDelegate()), CHIP_NO_ERROR);
        app::SetSafeAttributePersistenceProvider(&mSafePersistence);
    }

    void TearDown() override
    {
        app::SetSafeAttributePersistenceProvider(mOldSafePersistence);
        if (mServerStarted)
        {
            mServer.Shutdown(ClusterShutdownType::kClusterShutdown);
        }
    }

    void StartServer()
    {
        mServer.SetDelegate(&mMockDelegate);
        ASSERT_EQ(mServer.Startup(mClusterTester.GetServerClusterContext()), CHIP_NO_ERROR);
        mServerStarted = true;
    }

    void WriteSafeTlv(AttributeId attrId, const ByteSpan & tlvBytes)
    {
        ASSERT_EQ(mSafePersistence.SafeWriteValue(
                      ConcreteAttributePath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, attrId), tlvBytes),
                  CHIP_NO_ERROR);
    }

    MockCameraAvSettingsUserLevelManagementDelegate mMockDelegate;
    MigrateCameraAvSettingsUserLevelManagementCluster mServer;
    ClusterTester mClusterTester;
    app::DefaultSafeAttributePersistenceProvider mSafePersistence;
    app::SafeAttributePersistenceProvider * mOldSafePersistence = nullptr;
    bool mServerStarted                                         = false;
};

TEST_F(TestMigrateCameraAvSettingsUserLevelManagementMigration, MigratesMPTZPositionTlv)
{
    Structs::MPTZStruct::Type position;
    position.pan.SetValue(10);
    position.tilt.SetValue(20);
    position.zoom.SetValue(30);

    uint8_t buffer[CameraAvSettingsUserLevelManagement::kMptzPositionStructMaxSerializedSize];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    ASSERT_EQ(position.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    WriteSafeTlv(Attributes::MPTZPosition::Id, ByteSpan(buffer, writer.GetLengthWritten()));
    StartServer();

    Structs::MPTZStruct::DecodableType readPosition;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPosition::Id, readPosition), CHIP_NO_ERROR);
    EXPECT_EQ(readPosition.pan.Value(), 10);
    EXPECT_EQ(readPosition.tilt.Value(), 20);
    EXPECT_EQ(readPosition.zoom.Value(), 30);
}

TEST_F(TestMigrateCameraAvSettingsUserLevelManagementMigration, MigratesMPTZPresetsTlv)
{
    Structs::MPTZStruct::Type settings;
    settings.pan.SetValue(5);
    settings.tilt.SetValue(6);
    settings.zoom.SetValue(7);

    Structs::MPTZPresetStruct::Type preset;
    preset.presetID = 2;
    preset.name     = "TestPreset"_span;
    preset.settings = settings;

    uint8_t buffer[kMaxMPTZPresetStructSerializedSize + kArrayTlvOverhead];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType arrayType;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType), CHIP_NO_ERROR);
    ASSERT_EQ(preset.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(arrayType), CHIP_NO_ERROR);
    WriteSafeTlv(Attributes::MPTZPresets::Id, ByteSpan(buffer, writer.GetLengthWritten()));
    StartServer();

    Attributes::MPTZPresets::TypeInfo::DecodableType presets;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
    auto it = presets.begin();
    EXPECT_TRUE(it.Next());
    EXPECT_EQ(it.GetValue().presetID, static_cast<uint8_t>(2));
    EXPECT_TRUE(it.GetValue().name.data_equal("TestPreset"_span));
    EXPECT_EQ(it.GetValue().settings.pan.Value(), 5);
    EXPECT_FALSE(it.Next());
}

TEST_F(TestMigrateCameraAvSettingsUserLevelManagementMigration, SkipsMigratedOverlengthPresetName)
{
    const std::string boundaryName(33, 'b');
    const std::string reportName(132, 'a');
    Structs::MPTZPresetStruct::Type preset;
    preset.presetID = 1;
    preset.name     = "ValidPreset"_span;
    preset.settings.pan.SetValue(kDefaultPan);
    preset.settings.tilt.SetValue(kDefaultTilt);
    preset.settings.zoom.SetValue(kDefaultZoom);
    uint8_t buffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType arrayType;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType), CHIP_NO_ERROR);
    ASSERT_EQ(preset.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    preset.presetID = 2;
    preset.name     = CharSpan(boundaryName.data(), boundaryName.size());
    ASSERT_EQ(preset.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    preset.presetID = 3;
    preset.name     = CharSpan(reportName.data(), reportName.size());
    ASSERT_EQ(preset.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(arrayType), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);
    const ByteSpan encoded(buffer, writer.GetLengthWritten());
    WriteSafeTlv(Attributes::MPTZPresets::Id, encoded);
    ASSERT_FALSE(HasFailure());
    StartServer();
    ASSERT_FALSE(HasFailure());

    uint8_t migratedBuffer[kMaxMPTZPresetStructSerializedSize * testMaxPresets];
    MutableByteSpan migrated(migratedBuffer);
    const ConcreteAttributePath presetsPath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, Attributes::MPTZPresets::Id);
    ASSERT_EQ(mClusterTester.GetTestContext().AttributePersistenceProvider().ReadValue(presetsPath, migrated), CHIP_NO_ERROR);
    EXPECT_TRUE(encoded.data_equal(migrated));

    Attributes::MPTZPresets::TypeInfo::DecodableType presets;
    ASSERT_EQ(mClusterTester.ReadAttribute(Attributes::MPTZPresets::Id, presets), CHIP_NO_ERROR);
    size_t count = 0;
    ASSERT_EQ(presets.ComputeSize(&count), CHIP_NO_ERROR);
    EXPECT_EQ(count, 1u);
    ASSERT_EQ(mServer.GetLogic().mMptzPresetHelpers.size(), 1u);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[0].GetPresetID(), 1);
    EXPECT_EQ(mServer.GetLogic().mMptzPresetHelpers[0].GetName(), "ValidPreset");
    EXPECT_EQ(mMockDelegate.mSavePresetCalls, 0u);
}

TEST_F(TestMigrateCameraAvSettingsUserLevelManagementMigration, MigratesDPTZStreamsTlv)
{
    Globals::Structs::ViewportStruct::Type viewPort{ 1, 2, 100, 200 };
    Structs::DPTZStruct::Type stream;
    stream.videoStreamID = 42;
    stream.viewport      = viewPort;

    uint8_t buffer[kMaxDPTZStructSerializedSize + kArrayTlvOverhead];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType arrayType;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType), CHIP_NO_ERROR);
    ASSERT_EQ(stream.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(arrayType), CHIP_NO_ERROR);
    WriteSafeTlv(Attributes::DPTZStreams::Id, ByteSpan(buffer, writer.GetLengthWritten()));
    StartServer();

    Attributes::DPTZStreams::TypeInfo::DecodableType streams;
    EXPECT_EQ(mClusterTester.ReadAttribute(Attributes::DPTZStreams::Id, streams), CHIP_NO_ERROR);
    auto it = streams.begin();
    EXPECT_TRUE(it.Next());
    EXPECT_EQ(it.GetValue().videoStreamID, static_cast<uint16_t>(42));
    EXPECT_EQ(it.GetValue().viewport.x1, viewPort.x1);
    EXPECT_FALSE(it.Next());
}

TEST_F(TestMigrateCameraAvSettingsUserLevelManagementMigration, OldDataDeletedAfterMigration)
{
    Structs::MPTZStruct::Type position;
    position.pan.SetValue(1);
    position.tilt.SetValue(2);
    position.zoom.SetValue(3);

    uint8_t buffer[CameraAvSettingsUserLevelManagement::kMptzPositionStructMaxSerializedSize];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    ASSERT_EQ(position.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    WriteSafeTlv(Attributes::MPTZPosition::Id, ByteSpan(buffer, writer.GetLengthWritten()));
    StartServer();

    uint8_t readBuf[CameraAvSettingsUserLevelManagement::kMptzPositionStructMaxSerializedSize];
    MutableByteSpan readSpan(readBuf);
    EXPECT_EQ(mSafePersistence.SafeReadValue(
                  ConcreteAttributePath(kTestEndpointId, CameraAvSettingsUserLevelManagement::Id, Attributes::MPTZPosition::Id),
                  readSpan),
              CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
}

} // namespace
