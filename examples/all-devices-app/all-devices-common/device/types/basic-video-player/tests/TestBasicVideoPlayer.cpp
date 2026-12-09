/*
 *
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
#include <device/types/basic-video-player/BasicVideoPlayer.h>
#include <device/types/basic-video-player/impl/SimulatedBasicVideoPlayer.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <clusters/KeypadInput/Commands.h>
#include <clusters/KeypadInput/Ids.h>
#include <clusters/MediaFileManagement/Attributes.h>
#include <clusters/MediaFileManagement/Commands.h>
#include <clusters/MediaFileManagement/Ids.h>
#include <clusters/MediaPlayback/Attributes.h>
#include <clusters/MediaPlayback/Commands.h>
#include <clusters/MediaPlayback/Ids.h>
#include <clusters/OnOff/Ids.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <devices/Types.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>

#include <optional>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using chip::Testing::ClusterTester;

using KeypadInput::CECKeyCodeEnum;
using MediaFileManagement::FileStatusEnum;
using MediaPlayback::PlaybackStateEnum;
using Protocols::InteractionModel::ClusterStatusCode;
using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kEndpoint = 1;

class MockOnOffDelegate : public OnOffDelegate
{
public:
    void OnOffStartup(bool on) override {}
    void OnOnOffChanged(bool on) override { changeCount++; }

    size_t changeCount = 0;
};

class MockMediaPlaybackDelegate : public MediaPlayback::Delegate
{
public:
    using ResponseHelper = CommandResponseHelper<MediaPlayback::Commands::PlaybackResponse::Type>;

    PlaybackStateEnum HandleGetCurrentState() override { return PlaybackStateEnum::kNotPlaying; }
    uint64_t HandleGetStartTime() override { return 0; }
    uint64_t HandleGetDuration() override { return 0; }
    CHIP_ERROR HandleGetSampledPosition(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    float HandleGetPlaybackSpeed() override { return 0; }
    uint64_t HandleGetSeekRangeStart() override { return 0; }
    uint64_t HandleGetSeekRangeEnd() override { return 0; }
    CHIP_ERROR HandleGetActiveAudioTrack(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetAvailableAudioTracks(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetActiveTextTrack(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }
    CHIP_ERROR HandleGetAvailableTextTracks(AttributeValueEncoder & encoder) override { return encoder.EncodeNull(); }

    void HandlePlay(ResponseHelper & helper) override
    {
        playCount++;
        Respond(helper);
    }
    void HandlePause(ResponseHelper & helper) override { Respond(helper); }
    void HandleStop(ResponseHelper & helper) override { Respond(helper); }
    void HandleFastForward(ResponseHelper & helper, const Optional<bool> &) override { Respond(helper); }
    void HandlePrevious(ResponseHelper & helper) override { Respond(helper); }
    void HandleRewind(ResponseHelper & helper, const Optional<bool> &) override { Respond(helper); }
    void HandleSkipBackward(ResponseHelper & helper, const uint64_t &) override { Respond(helper); }
    void HandleSkipForward(ResponseHelper & helper, const uint64_t &) override { Respond(helper); }
    void HandleSeek(ResponseHelper & helper, const uint64_t &) override { Respond(helper); }
    void HandleNext(ResponseHelper & helper) override { Respond(helper); }
    void HandleStartOver(ResponseHelper & helper) override { Respond(helper); }
    bool HandleActivateAudioTrack(const CharSpan &, const uint8_t &) override { return false; }
    bool HandleActivateTextTrack(const CharSpan &) override { return false; }
    bool HandleDeactivateTextTrack() override { return false; }
    uint32_t GetFeatureMap(EndpointId) override { return 0; }

    size_t playCount = 0;

private:
    void Respond(ResponseHelper & helper)
    {
        MediaPlayback::Commands::PlaybackResponse::Type response;
        response.status = MediaPlayback::StatusEnum::kSuccess;
        EXPECT_SUCCESS(helper.Success(response));
    }
};

class MockKeypadInputDelegate : public KeypadInput::Delegate
{
public:
    void HandleSendKey(CommandResponseHelper<KeypadInput::Commands::SendKeyResponse::Type> & helper,
                       const CECKeyCodeEnum & keyCode) override
    {
        lastKeyCode = keyCode;
        KeypadInput::Commands::SendKeyResponse::Type response;
        response.status = KeypadInput::StatusEnum::kSuccess;
        EXPECT_SUCCESS(helper.Success(response));
    }
    uint32_t GetFeatureMap(EndpointId) override { return 0; }

    CECKeyCodeEnum lastKeyCode = CECKeyCodeEnum::kUnknownEnumValue;
};

bool HasServerCluster(CodeDrivenDataModelProvider & provider, EndpointId endpoint, ClusterId cluster)
{
    ReadOnlyBufferBuilder<DataModel::ServerClusterEntry> builder;
    VerifyOrReturnValue(provider.ServerClusters(endpoint, builder) == CHIP_NO_ERROR, false);
    for (const auto & entry : builder.TakeBuffer())
    {
        if (entry.clusterId == cluster)
        {
            return true;
        }
    }
    return false;
}

std::optional<MediaPlayback::StatusEnum>
PlaybackStatus(const ClusterTester::InvokeResult<MediaPlayback::Commands::PlaybackResponse::DecodableType> & result)
{
    VerifyOrReturnValue(result.IsSuccess() && result.response.has_value(), std::nullopt);
    return result.response->status;
}

class TestBasicVideoPlayer : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

protected:
    Testing::TestServerClusterContext mContext;
    CodeDrivenDataModelProvider mProvider{ mContext.StorageDelegate(), mContext.AttributePersistenceProvider() };
    TimerDelegateMock mTimerDelegate;
};

TEST_F(TestBasicVideoPlayer, RegistersMandatoryClusters)
{
    MockOnOffDelegate onOffDelegate;
    MockMediaPlaybackDelegate mediaPlaybackDelegate;
    MockKeypadInputDelegate keypadInputDelegate;
    BasicVideoPlayer player({ mTimerDelegate }, { onOffDelegate, mediaPlaybackDelegate, keypadInputDelegate }, {});

    ASSERT_SUCCESS(player.Register(kEndpoint, mProvider));
    ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext()));
    EXPECT_EQ(player.GetEndpointId(), kEndpoint);

    ReadOnlyBufferBuilder<DataModel::DeviceTypeEntry> deviceTypesBuilder;
    EXPECT_SUCCESS(player.DeviceTypes(deviceTypesBuilder));
    auto deviceTypes = deviceTypesBuilder.TakeBuffer();
    ASSERT_EQ(deviceTypes.size(), 1U);
    EXPECT_EQ(deviceTypes[0], Device::Type::kBasicVideoPlayer);

    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, OnOff::Id));
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, MediaPlayback::Id));
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, KeypadInput::Id));
    // Media File Management is optional, so the generic device type does not add it.
    EXPECT_FALSE(HasServerCluster(mProvider, kEndpoint, MediaFileManagement::Id));

    // AvailableCommands and ContentInfo are mandatory, so they are present without being configured.
    {
        ClusterTester tester(player.MediaPlaybackCluster());
        MediaPlayback::Attributes::AvailableCommands::TypeInfo::DecodableType commands;
        EXPECT_SUCCESS(tester.ReadAttribute(MediaPlayback::Attributes::AvailableCommands::Id, commands));
        MediaPlayback::Attributes::ContentInfo::TypeInfo::DecodableType contentInfo;
        EXPECT_SUCCESS(tester.ReadAttribute(MediaPlayback::Attributes::ContentInfo::Id, contentInfo));
    }

    EXPECT_FALSE(player.OnOffCluster().GetOnOff());
    EXPECT_SUCCESS(player.OnOffCluster().SetOnOff(true));
    EXPECT_EQ(onOffDelegate.changeCount, 1U);

    {
        ClusterTester tester(player.MediaPlaybackCluster());
        EXPECT_EQ(PlaybackStatus(tester.Invoke(MediaPlayback::Commands::Play::Type())), MediaPlayback::StatusEnum::kSuccess);
        EXPECT_EQ(mediaPlaybackDelegate.playCount, 1U);
    }
    {
        ClusterTester tester(player.KeypadInputCluster());
        KeypadInput::Commands::SendKey::Type request;
        request.keyCode = CECKeyCodeEnum::kUp;
        EXPECT_TRUE(tester.Invoke(request).IsSuccess());
        EXPECT_EQ(keypadInputDelegate.lastKeyCode, CECKeyCodeEnum::kUp);
    }

    player.Unregister(mProvider);
    EXPECT_EQ(player.GetEndpointId(), kInvalidEndpointId);
    EXPECT_FALSE(HasServerCluster(mProvider, kEndpoint, MediaPlayback::Id));

    // The delegate was removed from the On/Off cluster, so registering again must not add it twice.
    ASSERT_SUCCESS(player.Register(kEndpoint, mProvider));
    EXPECT_SUCCESS(player.OnOffCluster().SetOnOff(false));
    EXPECT_EQ(onOffDelegate.changeCount, 2U);
    player.Unregister(mProvider);

    EXPECT_SUCCESS(mProvider.Shutdown());
}

TEST_F(TestBasicVideoPlayer, RegisterTwiceFails)
{
    MockOnOffDelegate onOffDelegate;
    MockMediaPlaybackDelegate mediaPlaybackDelegate;
    MockKeypadInputDelegate keypadInputDelegate;
    BasicVideoPlayer player({ mTimerDelegate }, { onOffDelegate, mediaPlaybackDelegate, keypadInputDelegate }, {});

    ASSERT_SUCCESS(player.Register(kEndpoint, mProvider));
    EXPECT_EQ(player.Register(kEndpoint, mProvider), CHIP_ERROR_INCORRECT_STATE);
    player.Unregister(mProvider);
}

/// Registers a SimulatedBasicVideoPlayer on a started provider and sends commands to its clusters.
class TestSimulatedBasicVideoPlayer : public TestBasicVideoPlayer
{
protected:
    void SetUp() override
    {
        ASSERT_SUCCESS(mPlayer.Register(kEndpoint, mProvider));
        ASSERT_SUCCESS(mProvider.Startup(mContext.ImContext()));
    }

    void TearDown() override
    {
        mPlayer.Unregister(mProvider);
        EXPECT_SUCCESS(mProvider.Shutdown());
    }

    template <typename CommandType>
    std::optional<MediaPlayback::StatusEnum> Playback()
    {
        ClusterTester tester(mPlayer.MediaPlaybackCluster());
        return PlaybackStatus(tester.Invoke(CommandType()));
    }

    std::optional<KeypadInput::StatusEnum> SendKey(CECKeyCodeEnum keyCode)
    {
        ClusterTester tester(mPlayer.KeypadInputCluster());
        KeypadInput::Commands::SendKey::Type request;
        request.keyCode = keyCode;
        auto result     = tester.Invoke(request);
        VerifyOrReturnValue(result.IsSuccess() && result.response.has_value(), std::nullopt);
        return result.response->status;
    }

    using AddFileResult = ClusterTester::InvokeResult<MediaFileManagement::Commands::AddFileResponse::DecodableType>;

    AddFileResult AddFile(CharSpan name, uint64_t size, CharSpan mimeType = "video/mp4"_span)
    {
        ClusterTester tester(mPlayer.MediaFileManagementCluster());
        MediaFileManagement::Commands::AddFile::Type request;
        request.name     = name;
        request.size     = size;
        request.mimeType = mimeType;
        request.imageURI = "bdx://thumbnail.jpg"_span;
        return tester.Invoke(request);
    }

    /// Returns the status of an AddFile request that the device answered with an AddFileResponse without a FileID.
    std::optional<FileStatusEnum> AddFileRejection(CharSpan name, uint64_t size, CharSpan mimeType = "video/mp4"_span)
    {
        auto result = AddFile(name, size, mimeType);
        VerifyOrReturnValue(result.IsSuccess() && result.response.has_value(), std::nullopt);
        VerifyOrReturnValue(result.response->fileID.IsNull(), std::nullopt);
        return result.response->status;
    }

    /// Returns the FileID of a file that the device accepted.
    std::optional<uint64_t> AddFileExpectSuccess(CharSpan name, uint64_t size)
    {
        auto result = AddFile(name, size);
        VerifyOrReturnValue(result.IsSuccess() && result.response.has_value(), std::nullopt);
        VerifyOrReturnValue(result.response->status == FileStatusEnum::kSuccess, std::nullopt);
        VerifyOrReturnValue(!result.response->fileID.IsNull(), std::nullopt);
        return result.response->fileID.Value();
    }

    std::optional<ClusterStatusCode> DeleteFile(uint64_t fileId)
    {
        ClusterTester tester(mPlayer.MediaFileManagementCluster());
        MediaFileManagement::Commands::DeleteFile::Type request;
        request.fileID = fileId;
        return tester.Invoke(request).GetStatusCode();
    }

    uint64_t AvailableStorage()
    {
        ClusterTester tester(mPlayer.MediaFileManagementCluster());
        uint64_t value = 0;
        EXPECT_SUCCESS(tester.ReadAttribute(MediaFileManagement::Attributes::AvailableStorage::Id, value));
        return value;
    }

    /// Returns the FileIDs in AvailableFiles, in list order.
    std::vector<uint64_t> AvailableFileIds()
    {
        ClusterTester tester(mPlayer.MediaFileManagementCluster());
        MediaFileManagement::Attributes::AvailableFiles::TypeInfo::DecodableType files;
        std::vector<uint64_t> ids;
        EXPECT_SUCCESS(tester.ReadAttribute(MediaFileManagement::Attributes::AvailableFiles::Id, files));
        auto it = files.begin();
        while (it.Next())
        {
            ids.push_back(it.GetValue().fileID);
        }
        EXPECT_SUCCESS(it.GetStatus());
        return ids;
    }

    std::vector<uint32_t> AvailableCommands()
    {
        ClusterTester tester(mPlayer.MediaPlaybackCluster());
        MediaPlayback::Attributes::AvailableCommands::TypeInfo::DecodableType commands;
        std::vector<uint32_t> ids;
        EXPECT_SUCCESS(tester.ReadAttribute(MediaPlayback::Attributes::AvailableCommands::Id, commands));
        VerifyOrReturnValue(!commands.IsNull(), ids);
        auto it = commands.Value().begin();
        while (it.Next())
        {
            ids.push_back(it.GetValue());
        }
        EXPECT_SUCCESS(it.GetStatus());
        return ids;
    }

    PlaybackStateEnum CurrentState()
    {
        ClusterTester tester(mPlayer.MediaPlaybackCluster());
        PlaybackStateEnum state = PlaybackStateEnum::kUnknownEnumValue;
        EXPECT_SUCCESS(tester.ReadAttribute(MediaPlayback::Attributes::CurrentState::Id, state));
        return state;
    }

    SimulatedBasicVideoPlayer mPlayer{ { mTimerDelegate } };
};

TEST_F(TestSimulatedBasicVideoPlayer, StartsOnAndNotPlaying)
{
    EXPECT_TRUE(mPlayer.OnOffCluster().GetOnOff());
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);
}

TEST_F(TestSimulatedBasicVideoPlayer, PlaybackCommandsChangeCurrentState)
{
    using namespace MediaPlayback::Commands;
    using MediaPlayback::StatusEnum;

    // TC-MEDIAPLAYBACK-6.1 starts by sending Pause to get content that is paused at its beginning.
    EXPECT_EQ(Playback<Pause::Type>(), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPaused);

    EXPECT_EQ(Playback<Play::Type>(), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPlaying);

    EXPECT_EQ(Playback<Pause::Type>(), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPaused);

    EXPECT_EQ(Playback<Play::Type>(), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPlaying);

    EXPECT_EQ(Playback<Stop::Type>(), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);
}

TEST_F(TestSimulatedBasicVideoPlayer, TurningOffStopsPlaybackAndRejectsRequests)
{
    using namespace MediaPlayback::Commands;
    using MediaPlayback::StatusEnum;

    EXPECT_EQ(Playback<Play::Type>(), StatusEnum::kSuccess);
    EXPECT_SUCCESS(mPlayer.OnOffCluster().SetOnOff(false));
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);

    // A player that is off cannot play: the commands are answered with InvalidStateForCommand
    // and the keys with InvalidKeyInCurrentState.
    EXPECT_EQ(Playback<Play::Type>(), StatusEnum::kInvalidStateForCommand);
    EXPECT_EQ(Playback<Pause::Type>(), StatusEnum::kInvalidStateForCommand);
    EXPECT_EQ(SendKey(CECKeyCodeEnum::kPlay), KeypadInput::StatusEnum::kInvalidKeyInCurrentState);
    EXPECT_EQ(SendKey(CECKeyCodeEnum::kUp), KeypadInput::StatusEnum::kInvalidKeyInCurrentState);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);

    EXPECT_SUCCESS(mPlayer.OnOffCluster().SetOnOff(true));
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);
    EXPECT_EQ(Playback<Play::Type>(), StatusEnum::kSuccess);
}

TEST_F(TestSimulatedBasicVideoPlayer, RegisteringWithStoredOffStopsPlayback)
{
    using namespace MediaPlayback::Commands;

    EXPECT_EQ(Playback<Play::Type>(), MediaPlayback::StatusEnum::kSuccess);
    mPlayer.Unregister(mProvider);

    // Store OnOff = false for the endpoint without mPlayer seeing the change.
    {
        SimulatedBasicVideoPlayer other({ mTimerDelegate });
        ASSERT_SUCCESS(other.Register(kEndpoint, mProvider));
        EXPECT_SUCCESS(other.OnOffCluster().SetOnOff(false));
        other.Unregister(mProvider);
    }

    // mPlayer still remembers Playing, but a player that starts off must not be playing.
    ASSERT_SUCCESS(mPlayer.Register(kEndpoint, mProvider));
    EXPECT_FALSE(mPlayer.OnOffCluster().GetOnOff());
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);
}

TEST_F(TestSimulatedBasicVideoPlayer, AvailableCommandsFollowOnOff)
{
    using namespace MediaPlayback::Commands;

    EXPECT_EQ(AvailableCommands(), (std::vector<uint32_t>{ Play::Id, Pause::Id, Stop::Id }));

    // No playback command is accepted while the player is off.
    EXPECT_SUCCESS(mPlayer.OnOffCluster().SetOnOff(false));
    EXPECT_TRUE(AvailableCommands().empty());

    EXPECT_SUCCESS(mPlayer.OnOffCluster().SetOnOff(true));
    EXPECT_EQ(AvailableCommands().size(), 3U);
}

TEST_F(TestSimulatedBasicVideoPlayer, ContentInfoIsNull)
{
    ClusterTester tester(mPlayer.MediaPlaybackCluster());
    MediaPlayback::Attributes::ContentInfo::TypeInfo::DecodableType contentInfo;
    ASSERT_SUCCESS(tester.ReadAttribute(MediaPlayback::Attributes::ContentInfo::Id, contentInfo));
    EXPECT_TRUE(contentInfo.IsNull());
}

TEST_F(TestSimulatedBasicVideoPlayer, KeysControlPlayback)
{
    using KeypadInput::StatusEnum;

    EXPECT_EQ(SendKey(CECKeyCodeEnum::kPause), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPaused);

    EXPECT_EQ(SendKey(CECKeyCodeEnum::kPlay), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPlaying);

    EXPECT_EQ(SendKey(CECKeyCodeEnum::kPause), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPaused);

    EXPECT_EQ(SendKey(CECKeyCodeEnum::kStop), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kNotPlaying);
}

TEST_F(TestSimulatedBasicVideoPlayer, NavigationAndNumberKeysLeavePlaybackUnchanged)
{
    using KeypadInput::StatusEnum;

    EXPECT_EQ(SendKey(CECKeyCodeEnum::kPlay), StatusEnum::kSuccess);

    EXPECT_EQ(SendKey(CECKeyCodeEnum::kUp), StatusEnum::kSuccess);
    EXPECT_EQ(SendKey(CECKeyCodeEnum::kSelect), StatusEnum::kSuccess);
    EXPECT_EQ(SendKey(CECKeyCodeEnum::kRootMenu), StatusEnum::kSuccess);
    EXPECT_EQ(SendKey(CECKeyCodeEnum::kNumbers7), StatusEnum::kSuccess);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPlaying);

    // The simulated player has no recording function.
    EXPECT_EQ(SendKey(CECKeyCodeEnum::kRecord), StatusEnum::kUnsupportedKey);
    EXPECT_EQ(CurrentState(), PlaybackStateEnum::kPlaying);
}

TEST_F(TestSimulatedBasicVideoPlayer, KeypadFeatureMapMatchesAcceptedKeys)
{
    using KeypadInput::Feature;

    ClusterTester tester(mPlayer.KeypadInputCluster());
    uint32_t featureMap = 0;
    ASSERT_SUCCESS(tester.ReadAttribute(KeypadInput::Attributes::FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap,
              to_underlying(Feature::kNavigationKeyCodes) | to_underlying(Feature::kLocationKeys) |
                  to_underlying(Feature::kNumberKeys));
}

TEST_F(TestSimulatedBasicVideoPlayer, AddsMediaFileManagementWithoutMediaSharing)
{
    EXPECT_TRUE(HasServerCluster(mProvider, kEndpoint, MediaFileManagement::Id));

    ClusterTester tester(mPlayer.MediaFileManagementCluster());
    uint32_t featureMap = 0xFFFFFFFF;
    ASSERT_SUCCESS(tester.ReadAttribute(MediaFileManagement::Attributes::FeatureMap::Id, featureMap));
    EXPECT_EQ(featureMap, 0U);

    uint64_t totalStorage = 0;
    ASSERT_SUCCESS(tester.ReadAttribute(MediaFileManagement::Attributes::TotalStorage::Id, totalStorage));
    EXPECT_EQ(totalStorage, SimulatedBasicVideoPlayer::kTotalStorageBytes);
    EXPECT_EQ(AvailableStorage(), totalStorage);
    EXPECT_TRUE(AvailableFileIds().empty());
}

TEST_F(TestSimulatedBasicVideoPlayer, AddFileStoresDescriptionAndUsesStorage)
{
    constexpr uint64_t kSize = 1024;

    auto fileId = AddFileExpectSuccess("movie"_span, kSize);
    ASSERT_TRUE(fileId.has_value());
    EXPECT_EQ(AvailableStorage(), SimulatedBasicVideoPlayer::kTotalStorageBytes - kSize);

    ClusterTester tester(mPlayer.MediaFileManagementCluster());
    MediaFileManagement::Attributes::AvailableFiles::TypeInfo::DecodableType files;
    ASSERT_SUCCESS(tester.ReadAttribute(MediaFileManagement::Attributes::AvailableFiles::Id, files));
    auto it = files.begin();
    ASSERT_TRUE(it.Next());
    EXPECT_EQ(it.GetValue().fileID, *fileId);
    EXPECT_TRUE(it.GetValue().name.data_equal("movie"_span));
    EXPECT_EQ(it.GetValue().size, kSize);
    EXPECT_TRUE(it.GetValue().mimeType.data_equal("video/mp4"_span));
    EXPECT_TRUE(it.GetValue().imageURI.data_equal("bdx://thumbnail.jpg"_span));
    EXPECT_FALSE(it.Next());
}

TEST_F(TestSimulatedBasicVideoPlayer, AddFileRejectsRequestsItCannotStore)
{
    // A file without a name or without content does not describe anything to store.
    EXPECT_EQ(AddFileRejection(""_span, 1024), FileStatusEnum::kInvalidRequest);
    EXPECT_EQ(AddFileRejection("movie"_span, 0), FileStatusEnum::kInvalidRequest);

    // Only the types listed in SupportedMimeTypes can be stored.
    EXPECT_EQ(AddFileRejection("movie"_span, 1024, "application/zip"_span), FileStatusEnum::kUnsupportedMimeType);

    EXPECT_EQ(AddFileRejection("movie"_span, SimulatedBasicVideoPlayer::kTotalStorageBytes + 1),
              FileStatusEnum::kInsufficientStorage);

    EXPECT_TRUE(AvailableFileIds().empty());
    EXPECT_EQ(AvailableStorage(), SimulatedBasicVideoPlayer::kTotalStorageBytes);
}

TEST_F(TestSimulatedBasicVideoPlayer, AddFileFailsWhenFileTableIsFull)
{
    for (size_t i = 0; i < SimulatedBasicVideoPlayer::kMaxStoredFiles; i++)
    {
        EXPECT_TRUE(AddFileExpectSuccess("movie"_span, 1).has_value());
    }

    // The bytes would fit, but there is no free entry left to describe the file.
    EXPECT_EQ(AddFileRejection("movie"_span, 1), FileStatusEnum::kInsufficientStorage);
    EXPECT_EQ(AvailableFileIds().size(), SimulatedBasicVideoPlayer::kMaxStoredFiles);
}

TEST_F(TestSimulatedBasicVideoPlayer, DeleteFileFreesStorageAndKeepsOtherFiles)
{
    auto first  = AddFileExpectSuccess("first"_span, 100);
    auto second = AddFileExpectSuccess("second"_span, 200);
    auto third  = AddFileExpectSuccess("third"_span, 300);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    ASSERT_TRUE(third.has_value());

    EXPECT_EQ(DeleteFile(*second), ClusterStatusCode(Status::Success));
    EXPECT_EQ(AvailableFileIds(), (std::vector<uint64_t>{ *first, *third }));
    EXPECT_EQ(AvailableStorage(), SimulatedBasicVideoPlayer::kTotalStorageBytes - 400);

    // The file is gone, so its FileID no longer names anything.
    EXPECT_EQ(DeleteFile(*second), ClusterStatusCode(Status::NotFound));

    // A FileID is not reused for a later file.
    auto fourth = AddFileExpectSuccess("fourth"_span, 1);
    ASSERT_TRUE(fourth.has_value());
    EXPECT_NE(*fourth, *second);
}

} // namespace
