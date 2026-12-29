/*
 *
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

#include <app/AttributeValueEncoder.h>
#include <app/CommandResponseHelper.h>
#include <clusters/Channel/Commands.h>
#include <clusters/Channel/Enums.h>
#include <clusters/Channel/Structs.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/Optional.h>
#include <lib/support/Span.h>

namespace chip {
namespace app {
namespace Clusters {
namespace Channel {

using ChannelInfo    = chip::app::Clusters::Channel::Structs::ChannelInfoStruct::DecodableType;
using AdditionalInfo = chip::app::Clusters::Channel::Structs::AdditionalInfoStruct::DecodableType;
using PageToken      = chip::app::Clusters::Channel::Structs::PageTokenStruct::Type;

/** @brief
 *    Defines methods for implementing application-specific logic for the Channel Cluster.
 *
 * Each attribute read calls the matching `HandleGet*` method, which must encode a value, or null for
 * nullable attributes. The cluster does not report value changes.
 * `HandleChangeChannel` and `HandleGetProgramGuide` must answer through `helper`; if they don't, the
 * cluster returns `Failure`. The other command handlers return false to get a `Failure` status.
 */
class Delegate
{
public:
    virtual CHIP_ERROR HandleGetChannelList(app::AttributeValueEncoder & aEncoder)    = 0;
    virtual CHIP_ERROR HandleGetLineup(app::AttributeValueEncoder & aEncoder)         = 0;
    virtual CHIP_ERROR HandleGetCurrentChannel(app::AttributeValueEncoder & aEncoder) = 0;

    virtual void HandleChangeChannel(CommandResponseHelper<Commands::ChangeChannelResponse::Type> & helper,
                                     const chip::CharSpan & match)                                       = 0;
    virtual bool HandleChangeChannelByNumber(const uint16_t & majorNumber, const uint16_t & minorNumber) = 0;
    virtual bool HandleSkipChannel(const int16_t & count)                                                = 0;
    virtual void HandleGetProgramGuide(CommandResponseHelper<Commands::ProgramGuideResponse::Type> & helper,
                                       const chip::Optional<uint32_t> & startTime, const chip::Optional<uint32_t> & endTime,
                                       const chip::Optional<DataModel::DecodableList<ChannelInfo>> & channelList,
                                       const chip::Optional<PageToken> & pageToken,
                                       const chip::Optional<chip::BitMask<RecordingFlagBitmap>> & recordingFlag,
                                       const chip::Optional<DataModel::DecodableList<AdditionalInfo>> & externalIdList,
                                       const chip::Optional<chip::ByteSpan> & data)                      = 0;

    virtual bool HandleRecordProgram(const chip::CharSpan & programIdentifier, bool shouldRecordSeries,
                                     const DataModel::DecodableList<AdditionalInfo> & externalIdList,
                                     const chip::ByteSpan & data) = 0;

    virtual bool HandleCancelRecordProgram(const chip::CharSpan & programIdentifier, bool shouldRecordSeries,
                                           const DataModel::DecodableList<AdditionalInfo> & externalIdList,
                                           const chip::ByteSpan & data) = 0;

    bool HasFeature(chip::EndpointId endpoint, Feature feature);

    /// Returns the FeatureMap for `endpoint`. Do not read this cluster's FeatureMap through the data
    /// model here: that read calls this method again.
    virtual uint32_t GetFeatureMap(chip::EndpointId endpoint) = 0;

    virtual ~Delegate() = default;
};

} // namespace Channel
} // namespace Clusters
} // namespace app
} // namespace chip
