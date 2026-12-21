/**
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

#pragma once

#include <app/clusters/messages-server/messages-delegate.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <clusters/Messages/Commands.h>
#include <clusters/Messages/Enums.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/Optional.h>
#include <lib/support/Span.h>

#include <optional>

namespace chip::app::Clusters {

class MessagesCluster : public DefaultServerCluster
{
public:
    /// The delegate must outlive this cluster instance.
    MessagesCluster(EndpointId endpointId, Messages::Delegate & delegate);

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               TLV::TLVReader & input_arguments, CommandHandler * handler) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;

    /// The delegate owns the attribute values, so the delegate (or the application) calls this when a value changes.
    using DefaultServerCluster::NotifyAttributeChanged;

    /// The application decides when a message is queued, presented, completed or not presented, so the
    /// application calls these. Each returns CHIP_ERROR_INCORRECT_STATE if the cluster is not started.
    CHIP_ERROR GenerateMessageQueuedEvent(ByteSpan messageId);
    CHIP_ERROR GenerateMessagePresentedEvent(ByteSpan messageId);
    CHIP_ERROR GenerateMessageNotPresentedEvent(ByteSpan messageId, bool removedFromQueue, FabricIndex fabricIndex);

    /// responseId, reply and futureMessagesPreference are null when the message was dismissed
    /// automatically instead of answered by the user.
    CHIP_ERROR GenerateMessageCompleteEvent(ByteSpan messageId, const Optional<DataModel::Nullable<uint32_t>> & responseId,
                                            const Optional<DataModel::Nullable<CharSpan>> & reply,
                                            const DataModel::Nullable<Messages::FutureMessagePreferenceEnum> & futureMessagesPreference);

private:
    DataModel::ActionReturnStatus
    HandlePresentMessagesRequest(const Messages::Commands::PresentMessagesRequest::DecodableType & commandData,
                                 FabricIndex fabricIndex);
    DataModel::ActionReturnStatus
    HandleCancelMessagesRequest(const Messages::Commands::CancelMessagesRequest::DecodableType & commandData);

    Messages::Delegate & mDelegate;
};

} // namespace chip::app::Clusters
