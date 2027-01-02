/*
 *    Copyright (c) 2021 Project CHIP Authors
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
#pragma once

#include <app/clusters/content-launch-server/content-launch-server.h>

#include <list>
#include <string>
#include <vector>

using chip::CharSpan;
using chip::EndpointId;
using chip::app::AttributeValueEncoder;
using chip::app::CommandResponseHelper;
using ContentLauncherDelegate        = chip::app::Clusters::ContentLauncher::Delegate;
using LaunchResponseType             = chip::app::Clusters::ContentLauncher::Commands::LauncherResponse::Type;
using ContentReplicationResponseType = chip::app::Clusters::ContentLauncher::Commands::ContentReplicationResponse::Type;
using LaunchUrlInfoType              = chip::app::Clusters::ContentLauncher::Structs::LaunchURLInfoStruct::Type;
using ReplicationInfoType            = chip::app::Clusters::ContentLauncher::Structs::ReplicationInfoStruct::Type;
using ParameterType                  = chip::app::Clusters::ContentLauncher::Structs::ParameterStruct::DecodableType;
using BrandingInformationType        = chip::app::Clusters::ContentLauncher::Structs::BrandingInformationStruct::Type;
using PlaybackPreferencesType        = chip::app::Clusters::ContentLauncher::Structs::PlaybackPreferencesStruct::DecodableType;
using LaunchUrlRequestType           = chip::app::Clusters::ContentLauncher::Commands::LaunchURL::DecodableType;
using ContentPresetStructType        = chip::app::Clusters::ContentLauncher::Structs::ContentPresetStruct::Type;

class ContentEntry
{
public:
    std::string mName;
    std::vector<ParameterType> mSearchFields;
};

class ContentLauncherManager : public ContentLauncherDelegate
{
public:
    ContentLauncherManager() : ContentLauncherManager({ "example", "example" }, 0){};
    ContentLauncherManager(std::list<std::string> acceptHeaderList, uint32_t supportedStreamingProtocols);

    void HandleLaunchContent(CommandResponseHelper<LaunchResponseType> & helper,
                             const chip::app::DataModel::DecodableList<ParameterType> & parameterList, bool autoplay,
                             const CharSpan & data, const chip::Optional<PlaybackPreferencesType> playbackPreferences,
                             bool useCurrentContext) override;
    void HandleLaunchUrl(CommandResponseHelper<LaunchResponseType> & helper, const CharSpan & contentUrl,
                         const CharSpan & displayString, const BrandingInformationType & brandingInformation) override;
    void HandleLaunchUrlRequest(CommandResponseHelper<LaunchResponseType> & helper, const LaunchUrlRequestType & request) override;
    void HandleContentReplicationRequest(CommandResponseHelper<ContentReplicationResponseType> & helper) override;
    void HandlePlayPreset(chip::app::CommandHandler * commandObj, const chip::app::ConcreteCommandPath & commandPath,
                          uint16_t presetID) override;

    CHIP_ERROR HandleGetAcceptHeaderList(AttributeValueEncoder & aEncoder) override;
    uint32_t HandleGetSupportedStreamingProtocols() override;
    bool HandleGetMovable() override;

    /// Whether the content that is playing may be handed to another device. The tv-app has no
    /// real playback engine to derive this from, so it is operator-controlled through the
    /// `contentlauncher movable` shell command.
    static void SetMovable(chip::EndpointId endpoint, bool movable);
    static bool IsMovable();
    CHIP_ERROR HandleGetPresets(chip::app::AttributeValueEncoder & aEncoder) override;

    uint32_t GetFeatureMap(chip::EndpointId endpoint) override;
    uint16_t GetClusterRevision(chip::EndpointId endpoint) override;

protected:
    std::list<std::string> mAcceptHeaderList;
    uint32_t mSupportedStreamingProtocols;
    std::vector<ContentEntry> mContentList;

private:
    // TODO: set this based upon meta data from app
    static constexpr uint32_t kEndpointFeatureMap =
        chip::BitFlags<chip::app::Clusters::ContentLauncher::Feature>(
            chip::app::Clusters::ContentLauncher::Feature::kContentSearch,
            chip::app::Clusters::ContentLauncher::Feature::kURLPlayback,
            chip::app::Clusters::ContentLauncher::Feature::kAdvancedSeek,
            chip::app::Clusters::ContentLauncher::Feature::kTextTracks, chip::app::Clusters::ContentLauncher::Feature::kAudioTracks,
            chip::app::Clusters::ContentLauncher::Feature::kContentReplication,
            chip::app::Clusters::ContentLauncher::Feature::kContentQueueing,
            chip::app::Clusters::ContentLauncher::Feature::kPresets)
            .Raw();
};
