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

#include <app/clusters/messages-server/MessagesCluster.h>
#include <app/clusters/messages-server/messages-delegate.h>
#include <lib/core/DataModelTypes.h>

namespace chip {
namespace app {
namespace Clusters {
namespace Messages {

/// Sets the delegate for the Messages cluster on `endpoint`.
///
/// The endpoint must be enabled, otherwise the call is ignored. Calling this from
/// `emberAfMessagesClusterInitCallback` works. The delegate is kept when the endpoint is disabled
/// and enabled again, and must stay valid until it is replaced or the endpoint is removed.
/// nullptr clears it.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate);

/// Returns the Messages cluster instance on `endpoint`, or nullptr if there is none.
MessagesCluster * FindClusterOnEndpoint(EndpointId endpoint);

/// The functions below return CHIP_ERROR_NOT_FOUND and generate no event when `endpoint` is
/// disabled or has no Messages cluster.

// Logs a MessageNotPresented event for the given endpoint.
CHIP_ERROR LogMessageNotPresentedEvent(chip::EndpointId endpoint, const ByteSpan & messageId, bool removedFromQueue,
                                       chip::FabricIndex fabricIndex);

// Logs a MessageQueued event for the given endpoint.
CHIP_ERROR LogMessageQueuedEvent(chip::EndpointId endpoint, const ByteSpan & messageId);

// Logs a MessagePresented event for the given endpoint.
CHIP_ERROR LogMessagePresentedEvent(chip::EndpointId endpoint, const ByteSpan & messageId);

// Logs a MessageComplete event for the given endpoint. responseId/reply/futureMessagesPreference
// are null when the message was auto-dismissed rather than answered by a real user response.
CHIP_ERROR LogMessageCompleteEvent(chip::EndpointId endpoint, const ByteSpan & messageId,
                                   const chip::Optional<DataModel::Nullable<uint32_t>> & responseId,
                                   const chip::Optional<DataModel::Nullable<CharSpan>> & reply,
                                   const DataModel::Nullable<FutureMessagePreferenceEnum> & futureMessagesPreference);

} // namespace Messages
} // namespace Clusters
} // namespace app
} // namespace chip
