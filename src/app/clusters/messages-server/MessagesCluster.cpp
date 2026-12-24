/**
 *
 *    Copyright (c) 2024 Project CHIP Authors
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

#include <app/clusters/messages-server/MessagesCluster.h>

#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/Messages/Attributes.h>
#include <clusters/Messages/Commands.h>
#include <clusters/Messages/Events.h>
#include <clusters/Messages/Metadata.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app::Clusters {

using namespace Messages;
using Protocols::InteractionModel::Status;

MessagesCluster::MessagesCluster(EndpointId endpointId, Delegate & delegate) :
    DefaultServerCluster({ endpointId, Messages::Id }), mDelegate(delegate)
{}

DataModel::ActionReturnStatus MessagesCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                             AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case Messages::Attributes::ClusterRevision::Id:
        return encoder.Encode(kRevision);
    case Messages::Attributes::FeatureMap::Id:
        return encoder.Encode(mDelegate.GetFeatureMap(mPath.mEndpointId));
    case Messages::Attributes::Messages::Id:
        return mDelegate.HandleGetMessages(encoder);
    case Messages::Attributes::ActiveMessageIDs::Id:
        return mDelegate.HandleGetActiveMessageIds(encoder);
    case Messages::Attributes::SupportedLanguageCodes::Id:
        return mDelegate.HandleGetSupportedLanguageCodes(encoder);
    case Messages::Attributes::SupportedMimeTypes::Id:
        return mDelegate.HandleGetSupportedMimeTypes(encoder);
    default:
        return Status::UnsupportedAttribute;
    }
}

CHIP_ERROR MessagesCluster::Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    const BitMask<Feature> features(mDelegate.GetFeatureMap(mPath.mEndpointId));

    const AttributeListBuilder::OptionalAttributeEntry optionalAttributes[] = {
        { features.Has(Feature::kSpokenMessages), Messages::Attributes::SupportedLanguageCodes::kMetadataEntry },
        { features.Has(Feature::kAudioMessages), Messages::Attributes::SupportedMimeTypes::kMetadataEntry },
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(Messages::Attributes::kMandatoryMetadata), Span(optionalAttributes));
}

CHIP_ERROR MessagesCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                             ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    static constexpr DataModel::AcceptedCommandEntry kAcceptedCommands[] = {
        Commands::PresentMessagesRequest::kMetadataEntry,
        Commands::CancelMessagesRequest::kMetadataEntry,
    };
    return builder.ReferenceExisting(kAcceptedCommands);
}

std::optional<DataModel::ActionReturnStatus>
MessagesCluster::InvokeCommand(const DataModel::InvokeRequest & request, TLV::TLVReader & input_arguments, CommandHandler * handler)
{
    switch (request.path.mCommandId)
    {
    case Commands::PresentMessagesRequest::Id: {
        Commands::PresentMessagesRequest::DecodableType commandData;
        if (CHIP_ERROR err = commandData.Decode(input_arguments, request.GetAccessingFabricIndex()); err != CHIP_NO_ERROR)
        {
            if (err.IsIMStatus())
            {
                return err;
            }
            return Status::InvalidCommand;
        }
        return HandlePresentMessagesRequest(commandData, request.GetAccessingFabricIndex());
    }
    case Commands::CancelMessagesRequest::Id: {
        Commands::CancelMessagesRequest::DecodableType commandData;
        if (CHIP_ERROR err = commandData.Decode(input_arguments, request.GetAccessingFabricIndex()); err != CHIP_NO_ERROR)
        {
            if (err.IsIMStatus())
            {
                return err;
            }
            return Status::InvalidCommand;
        }
        return HandleCancelMessagesRequest(commandData);
    }
    default:
        return Status::UnsupportedCommand;
    }
}

DataModel::ActionReturnStatus
MessagesCluster::HandlePresentMessagesRequest(const Commands::PresentMessagesRequest::DecodableType & commandData,
                                              FabricIndex fabricIndex)
{
    const BitMask<Feature> features(mDelegate.GetFeatureMap(mPath.mEndpointId));

    const auto & languageCode = commandData.languageCode;
    const auto & messageUri   = commandData.messageURI;
    const auto & responses    = commandData.responses;
    const bool spoken         = commandData.messageControl.Has(MessageControlBitmap::kSpokenMessage);
    const bool audio          = commandData.messageControl.Has(MessageControlBitmap::kAudioMessage);

    VerifyOrReturnValue(commandData.messageID.size() == kMessageIdLength, Status::ConstraintError,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: invalid message id length"));

    VerifyOrReturnValue(commandData.messageText.size() <= kMessageTextLengthMax, Status::ConstraintError,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: invalid message text length"));

    VerifyOrReturnValue(!spoken || features.Has(Feature::kSpokenMessages), Status::InvalidCommand,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: SpokenMessage bit set but feature not supported"));

    VerifyOrReturnValue(!audio || features.Has(Feature::kAudioMessages), Status::InvalidCommand,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: AudioMessage bit set but feature not supported"));

    VerifyOrReturnValue(!(spoken && audio) || features.Has(Feature::kMultiModalMessages), Status::InvalidCommand,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: both bits set but MultiModalMessages not supported"));

    VerifyOrReturnValue(!spoken || languageCode.HasValue(), Status::ConstraintError,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: SpokenMessage bit set but LanguageCode missing"));

    VerifyOrReturnValue(!audio || messageUri.HasValue(), Status::ConstraintError,
                        ChipLogProgress(Zcl, "PresentMessagesRequest: AudioMessage bit set but MessageURI missing"));

    if (languageCode.HasValue())
    {
        VerifyOrReturnValue(features.Has(Feature::kSpokenMessages), Status::InvalidCommand,
                            ChipLogProgress(Zcl, "PresentMessagesRequest: LanguageCode sent but feature not supported"));

        VerifyOrReturnValue(languageCode.Value().size() > 0 && languageCode.Value().size() <= kLanguageCodeLengthMax,
                            Status::ConstraintError, ChipLogProgress(Zcl, "PresentMessagesRequest: invalid LanguageCode length"));
    }

    if (messageUri.HasValue())
    {
        VerifyOrReturnValue(features.Has(Feature::kAudioMessages), Status::InvalidCommand,
                            ChipLogProgress(Zcl, "PresentMessagesRequest: MessageURI sent but feature not supported"));

        VerifyOrReturnValue(messageUri.Value().size() > 0 && messageUri.Value().size() <= kMessageUriLengthMax,
                            Status::ConstraintError, ChipLogProgress(Zcl, "PresentMessagesRequest: invalid MessageURI length"));
    }

    if (responses.HasValue())
    {
        size_t size = 0;
        VerifyOrReturnValue(responses.Value().ComputeSize(&size) == CHIP_NO_ERROR, Status::ConstraintError,
                            ChipLogProgress(Zcl, "PresentMessagesRequest: size check failed"));

        VerifyOrReturnValue(features.Has(Feature::kConfirmationResponse), Status::InvalidCommand,
                            ChipLogProgress(Zcl, "PresentMessagesRequest: responses sent but feature not supported"));

        VerifyOrReturnValue(size <= kMessageMaxOptionCount, Status::ConstraintError,
                            ChipLogProgress(Zcl, "PresentMessagesRequest: too many options"));

        auto iter = responses.Value().begin();
        while (iter.Next())
        {
            auto & response = iter.GetValue();

            VerifyOrReturnValue(response.messageResponseID.HasValue() && response.label.HasValue(), Status::InvalidCommand,
                                ChipLogProgress(Zcl, "PresentMessagesRequest: missing response id or label"));

            VerifyOrReturnValue(response.messageResponseID.Value() >= kMessageResponseIdMin, Status::ConstraintError,
                                ChipLogProgress(Zcl, "PresentMessagesRequest: responseID value check failed"));

            VerifyOrReturnValue(response.label.Value().size() <= kMessageResponseLabelMaxLength, Status::ConstraintError,
                                ChipLogProgress(Zcl, "PresentMessagesRequest: label length check failed"));
        }
        VerifyOrReturnValue(iter.GetStatus() == CHIP_NO_ERROR, Status::InvalidAction,
                            ChipLogProgress(Zcl, "PresentMessagesRequest: TLV parsing error"));
    }

    return mDelegate.HandlePresentMessagesRequest(commandData.messageID, commandData.priority, commandData.messageControl,
                                                  commandData.startTime, commandData.duration, commandData.messageText, responses,
                                                  languageCode, messageUri, fabricIndex);
}

DataModel::ActionReturnStatus
MessagesCluster::HandleCancelMessagesRequest(const Commands::CancelMessagesRequest::DecodableType & commandData)
{
    auto iter = commandData.messageIDs.begin();
    while (iter.Next())
    {
        VerifyOrReturnValue(iter.GetValue().size() == kMessageIdLength, Status::ConstraintError,
                            ChipLogProgress(Zcl, "CancelMessagesRequest: message id size check failed"));
    }
    VerifyOrReturnValue(iter.GetStatus() == CHIP_NO_ERROR, Status::InvalidAction,
                        ChipLogProgress(Zcl, "CancelMessagesRequest: TLV parsing error"));

    return mDelegate.HandleCancelMessagesRequest(commandData.messageIDs);
}

CHIP_ERROR MessagesCluster::GenerateMessageQueuedEvent(ByteSpan messageId)
{
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::MessageQueued::Type event;
    event.messageID = messageId;
    VerifyOrReturnError(mContext->interactionContext.eventsGenerator.GenerateEvent(event, mPath.mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL);
    return CHIP_NO_ERROR;
}

CHIP_ERROR MessagesCluster::GenerateMessagePresentedEvent(ByteSpan messageId)
{
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::MessagePresented::Type event;
    event.messageID = messageId;
    VerifyOrReturnError(mContext->interactionContext.eventsGenerator.GenerateEvent(event, mPath.mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL);
    return CHIP_NO_ERROR;
}

CHIP_ERROR MessagesCluster::GenerateMessageNotPresentedEvent(ByteSpan messageId, bool removedFromQueue, FabricIndex fabricIndex)
{
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::MessageNotPresented::Type event;
    event.messageID        = messageId;
    event.removedFromQueue = removedFromQueue;
    event.fabricIndex      = fabricIndex;
    VerifyOrReturnError(mContext->interactionContext.eventsGenerator.GenerateEvent(event, mPath.mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL);
    return CHIP_NO_ERROR;
}

CHIP_ERROR
MessagesCluster::GenerateMessageCompleteEvent(ByteSpan messageId, const Optional<DataModel::Nullable<uint32_t>> & responseId,
                                              const Optional<DataModel::Nullable<CharSpan>> & reply,
                                              const DataModel::Nullable<FutureMessagePreferenceEnum> & futureMessagesPreference)
{
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::MessageComplete::Type event;
    event.messageID                = messageId;
    event.responseID               = responseId;
    event.reply                    = reply;
    event.futureMessagesPreference = futureMessagesPreference;
    VerifyOrReturnError(mContext->interactionContext.eventsGenerator.GenerateEvent(event, mPath.mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL);
    return CHIP_NO_ERROR;
}

} // namespace chip::app::Clusters
