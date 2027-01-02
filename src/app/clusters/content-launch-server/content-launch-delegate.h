/*
 *
 *    Copyright (c) 2021-2026 Project CHIP Authors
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

#include <app/AttributeValueEncoder.h>
#include <app/CommandHandler.h>
#include <app/CommandResponseHelper.h>
#include <app/ConcreteCommandPath.h>
#include <app/data-model/DecodableList.h>
#include <app/data-model/Nullable.h>
#include <clusters/ContentLauncher/Commands.h>
#include <clusters/ContentLauncher/Enums.h>
#include <clusters/ContentLauncher/Structs.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/Optional.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <lib/support/TypeTraits.h>

namespace chip {
namespace app {
namespace Clusters {
namespace ContentLauncher {

using BrandingInformation = chip::app::Clusters::ContentLauncher::Structs::BrandingInformationStruct::Type;
using PlaybackPreferences = chip::app::Clusters::ContentLauncher::Structs::PlaybackPreferencesStruct::DecodableType;
using Parameter           = chip::app::Clusters::ContentLauncher::Structs::ParameterStruct::DecodableType;

/** @brief
 *    Defines methods for implementing application-specific logic for the Content Launcher Cluster.
 *
 *    The cluster server has no attribute storage. Attribute values and the FeatureMap are read from the
 *    delegate on every request, and the FeatureMap decides which attributes and commands the cluster exposes.
 */
class Delegate
{
public:
    /// Handles a LaunchContent command.
    ///
    /// The delegate is expected to answer through `helper` (either with a LauncherResponse via
    /// `helper.Success(response)` or with a status via `helper.Failure(...)`) before returning.
    /// If no answer is sent, the cluster replies with a `Failure` status.
    virtual void HandleLaunchContent(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                                     const DataModel::DecodableList<Parameter> & parameterList, bool autoplay,
                                     const CharSpan & data, const Optional<PlaybackPreferences> playbackPreferences,
                                     bool useCurrentContext) = 0;

    /// Handles a LaunchURL command. Called by the default HandleLaunchUrlRequest with the ContentURL,
    /// DisplayString and BrandingInformation fields. The same answer contract as HandleLaunchContent applies.
    virtual void HandleLaunchUrl(CommandResponseHelper<Commands::LauncherResponse::Type> & helper, const CharSpan & contentUrl,
                                 const CharSpan & displayString, const BrandingInformation & brandingInformation) = 0;

    /**
     * Handle a LaunchURL command with all of its fields, including PlaybackPreferences and the
     * ContentQueueing fields (ContentType, ContentHeaders, OffsetMillisecs, QueueType, NextURL).
     *
     * The cluster server calls this method for every LaunchURL command. The default forwards
     * ContentURL, DisplayString and BrandingInformation to the HandleLaunchUrl above and ignores
     * the other fields. Delegates that support ContentQueueing must override this method.
     * The same answer contract as HandleLaunchContent applies.
     */
    virtual void HandleLaunchUrlRequest(CommandResponseHelper<Commands::LauncherResponse::Type> & helper,
                                        const Commands::LaunchURL::DecodableType & request)
    {
        HandleLaunchUrl(helper, request.contentURL, request.displayString.ValueOr(CharSpan()),
                        request.brandingInformation.ValueOr(BrandingInformation()));
    }

    /// Handles a ContentReplicationRequest command. The same answer contract as HandleLaunchContent applies.
    /// The default answers ReplicationNotSupported with a null ReplicationInfo.
    virtual void HandleContentReplicationRequest(CommandResponseHelper<Commands::ContentReplicationResponse::Type> & helper)
    {
        Commands::ContentReplicationResponse::Type response;
        response.status          = StatusEnum::kReplicationNotSupported;
        response.replicationInfo = MakeOptional(DataModel::NullNullable);
        LogErrorOnFailure(helper.Success(response));
    }

    /// Handles a PlayPreset command. The delegate must add exactly one status to `commandObj` for
    /// `commandPath` before returning; the cluster does not add one on its behalf.
    /// The default answers the cluster-specific PresetNotFound status.
    virtual void HandlePlayPreset(CommandHandler * commandObj, const ConcreteCommandPath & commandPath, uint16_t presetID)
    {
        // The default Presets attribute is empty, so no PresetID can match.
        LogErrorOnFailure(commandObj->AddClusterSpecificFailure(commandPath, to_underlying(StatusEnum::kPresetNotFound)));
    }

    /// Encodes the AcceptHeader list attribute. Called on every read of the attribute.
    /// Call ContentLaunchCluster::NotifyAcceptHeaderChanged() when the list changes.
    virtual CHIP_ERROR HandleGetAcceptHeaderList(app::AttributeValueEncoder & aEncoder) = 0;

    /// Returns the SupportedStreamingProtocols attribute value. Called on every read of the attribute.
    /// Call ContentLaunchCluster::NotifySupportedStreamingProtocolsChanged() when the value changes.
    virtual uint32_t HandleGetSupportedStreamingProtocols() = 0;

    /// Returns the Movable attribute value. Called on every read of the attribute.
    /// Call ContentLaunchCluster::NotifyMovableChanged() when the value changes.
    virtual bool HandleGetMovable() { return false; }

    /// Encodes the Presets list attribute. Called on every read of the attribute.
    /// Call ContentLaunchCluster::NotifyPresetsChanged() when the list changes.
    ///
    /// The default encodes an empty list, which is only valid while the Presets feature is not set.
    /// A delegate that sets the Presets feature must override this method and encode 1 to 255 entries
    /// with unique PresetID and unique PresetName values.
    virtual CHIP_ERROR HandleGetPresets(app::AttributeValueEncoder & aEncoder) { return aEncoder.EncodeEmptyList(); }

    bool HasFeature(chip::EndpointId endpoint, Feature feature)
    {
        return (GetFeatureMap(endpoint) & chip::to_underlying(feature)) != 0;
    }

    /// Returns the value reported by the FeatureMap attribute of the cluster on `endpoint`.
    ///
    /// The value is read on every FeatureMap read and on every attribute-list and command-list query,
    /// so it must stay constant while the cluster exists. Changes are not reported to subscribers.
    /// Implementations must not read the FeatureMap attribute of the Content Launcher cluster through
    /// the data model, as that read calls back into this method.
    virtual uint32_t GetFeatureMap(chip::EndpointId endpoint)      = 0;
    virtual uint16_t GetClusterRevision(chip::EndpointId endpoint) = 0;

    virtual ~Delegate() = default;
};

} // namespace ContentLauncher
} // namespace Clusters
} // namespace app
} // namespace chip
