/*
 *
 *    Copyright (c) 2022-2025 Project CHIP Authors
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

#include <assert.h>

#include <app/clusters/bindings/PendingNotificationMap.h>
#include <app/clusters/bindings/binding-table.h>

namespace chip {
namespace app {
namespace Clusters {
namespace Binding {

void PendingNotificationMap::Shutdown()
{
    if (mIsShuttingDown)
    {
        return;
    }
    mIsShuttingDown = true;
    RemoveMatchingEntries([](uint8_t, PendingBindingOperation, PendingCommandState) { return true; }, CHIP_ERROR_CANCELLED, true);
}

CHIP_ERROR PendingNotificationMap::FindLRUConnectPeer(ScopedNodeId & nodeId)
{
    // When entries are added to PendingNotificationMap, they are appended to the end.
    // To find the LRU peer, we need to find the peer whose last entry in the map is closer
    // to the start of the list than the last entry of any other peer.

    // First, set up a way to easily track which entries correspond to the same peer.
    uint8_t bindingWithSamePeer[Table::kMaxBindingEntries];

    for (auto iter = mBindingTable.begin(); iter != mBindingTable.end(); ++iter)
    {
        if (iter->type != MATTER_UNICAST_BINDING)
        {
            continue;
        }
        for (auto checkIter = mBindingTable.begin(); checkIter != mBindingTable.end(); ++checkIter)
        {
            if (checkIter->type == MATTER_UNICAST_BINDING && checkIter->fabricIndex == iter->fabricIndex &&
                checkIter->nodeId == iter->nodeId)
            {
                bindingWithSamePeer[iter.GetIndex()] = checkIter.GetIndex();
                break;
            }
        }
    }

    uint16_t lastAppear[Table::kMaxBindingEntries];
    bool peerHasInvoke[Table::kMaxBindingEntries] = {};
    for (uint16_t & value : lastAppear)
    {
        value = UINT16_MAX;
    }
    uint16_t appearIndex = 0;
    for (PendingNotificationEntry pendingNotification : *this)
    {
        const uint8_t peerIndex = bindingWithSamePeer[pendingNotification.mBindingEntryId];
        if (pendingNotification.mOperation == PendingBindingOperation::Command &&
            pendingNotification.mCommandState == PendingCommandState::Invoking)
        {
            peerHasInvoke[peerIndex] = true;
        }
        else
        {
            lastAppear[peerIndex] = appearIndex++;
        }
    }
    uint8_t lruBindingEntryIndex;
    uint16_t minLastAppearValue = UINT16_MAX;
    for (uint8_t i = 0; i < Table::kMaxBindingEntries; i++)
    {
        if (!peerHasInvoke[i] && lastAppear[i] < minLastAppearValue)
        {
            lruBindingEntryIndex = i;
            minLastAppearValue   = lastAppear[i];
        }
    }
    if (minLastAppearValue < UINT16_MAX)
    {
        TableEntry entry = mBindingTable.GetAt(static_cast<uint8_t>(lruBindingEntryIndex));
        nodeId           = ScopedNodeId(entry.nodeId, entry.fabricIndex);
        return CHIP_NO_ERROR;
    }
    return CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR PendingNotificationMap::AddPendingNotification(uint8_t bindingEntryId, PendingNotificationContext * context)
{
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    RemovePendingNotification(bindingEntryId);
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        VerifyOrReturnError(mPendingBindingEntries[i] != bindingEntryId ||
                                mPendingOperations[i] != PendingBindingOperation::Notification,
                            CHIP_ERROR_INCORRECT_STATE);
    }
    uint8_t notificationCount = 0;
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingOperations[i] == PendingBindingOperation::Notification)
        {
            ++notificationCount;
        }
    }
    VerifyOrReturnError(notificationCount < kMaxPendingNotifications, CHIP_ERROR_NO_MEMORY);
    return AddEntry(bindingEntryId, context, PendingBindingOperation::Notification);
}

CHIP_ERROR PendingNotificationMap::AddPendingCommand(uint8_t bindingEntryId, PendingNotificationContext * context)
{
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(context != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(!HasPendingCommand(bindingEntryId), CHIP_ERROR_BUSY);
    uint8_t commandCount = 0;
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingOperations[i] == PendingBindingOperation::Command)
        {
            ++commandCount;
        }
    }
    VerifyOrReturnError(commandCount < kMaxPendingNotifications, CHIP_ERROR_NO_MEMORY);
    return AddEntry(bindingEntryId, context, PendingBindingOperation::Command);
}

CHIP_ERROR PendingNotificationMap::AddEntry(uint8_t bindingEntryId, PendingNotificationContext * context,
                                            PendingBindingOperation operation)
{
    VerifyOrReturnError(mNumEntries < kMaxPendingEntries, CHIP_ERROR_NO_MEMORY);
    mPendingBindingEntries[mNumEntries] = bindingEntryId;
    mPendingContexts[mNumEntries]       = context;
    mPendingOperations[mNumEntries]     = operation;
    mCommandStates[mNumEntries]         = PendingCommandState::Connecting;
    if (context)
    {
        context->IncrementConsumersNumber();
    }
    mNumEntries++;
    return CHIP_NO_ERROR;
}

bool PendingNotificationMap::HasPendingCommand(uint8_t bindingEntryId) const
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId && mPendingOperations[i] == PendingBindingOperation::Command)
        {
            return true;
        }
    }
    return false;
}

bool PendingNotificationMap::IsCommandInFlight(uint8_t bindingEntryId) const
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId && mPendingOperations[i] == PendingBindingOperation::Command)
        {
            return mCommandStates[i] == PendingCommandState::Invoking;
        }
    }
    return false;
}

CHIP_ERROR PendingNotificationMap::MarkCommandInFlight(uint8_t bindingEntryId, PendingNotificationContext * context)
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId && mPendingOperations[i] == PendingBindingOperation::Command &&
            mPendingContexts[i] == context)
        {
            VerifyOrReturnError(mCommandStates[i] == PendingCommandState::Connecting, CHIP_ERROR_INCORRECT_STATE);
            mCommandStates[i] = PendingCommandState::Invoking;
            return CHIP_NO_ERROR;
        }
    }
    return CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR PendingNotificationMap::CompleteCommand(uint8_t bindingEntryId, void * context, const CommandResult & result)
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId && mPendingOperations[i] == PendingBindingOperation::Command &&
            mPendingContexts[i] != nullptr && mPendingContexts[i]->GetContext() == context)
        {
            RemoveEntryAt(i, result.error, false, true);
            return CHIP_NO_ERROR;
        }
    }
    return CHIP_ERROR_NOT_FOUND;
}

void PendingNotificationMap::CompleteConnectingCommandsForNode(const ScopedNodeId & nodeId, const CommandResult & result)
{
    RemoveMatchingEntries(
        [this, &nodeId](uint8_t bindingEntryId, PendingBindingOperation operation, PendingCommandState state) {
            if (operation != PendingBindingOperation::Command || state != PendingCommandState::Connecting)
            {
                return false;
            }
            const auto binding = mBindingTable.GetAt(bindingEntryId);
            return ScopedNodeId(binding.nodeId, binding.fabricIndex) == nodeId;
        },
        result.error, false);
}

void PendingNotificationMap::DiscardCommand(uint8_t bindingEntryId, PendingNotificationContext * context)
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId && mPendingOperations[i] == PendingBindingOperation::Command &&
            mPendingContexts[i] == context)
        {
            RemoveEntryAt(i, CHIP_NO_ERROR, false, false);
            return;
        }
    }
}

void PendingNotificationMap::RemoveEntry(uint8_t bindingEntryId, CHIP_ERROR error, bool cancelSender)
{
    RemoveMatchingEntries(
        [bindingEntryId](uint8_t entry, PendingBindingOperation, PendingCommandState) { return entry == bindingEntryId; }, error,
        cancelSender);
}

void PendingNotificationMap::RemovePendingNotification(uint8_t bindingEntryId)
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId && mPendingOperations[i] == PendingBindingOperation::Notification)
        {
            RemoveEntryAt(i, CHIP_NO_ERROR, false, false);
            return;
        }
    }
}

void PendingNotificationMap::RemoveEntryAt(uint8_t index, CHIP_ERROR error, bool cancelSender, bool notifyCommand)
{
    const uint8_t bindingEntryId = mPendingBindingEntries[index];
    auto * context               = mPendingContexts[index];
    const auto operation         = mPendingOperations[index];
    std::optional<TableEntry> binding;
    if (operation == PendingBindingOperation::Command && notifyCommand)
    {
        binding = mBindingTable.GetAt(bindingEntryId);
    }

    --mNumEntries;
    for (uint8_t j = index; j < mNumEntries; ++j)
    {
        mPendingBindingEntries[j] = mPendingBindingEntries[j + 1];
        mPendingContexts[j]       = mPendingContexts[j + 1];
        mPendingOperations[j]     = mPendingOperations[j + 1];
        mCommandStates[j]         = mCommandStates[j + 1];
    }

    if (context != nullptr)
    {
        if (binding.has_value())
        {
            context->CompleteCommand(bindingEntryId, *binding, CommandResult{ error }, cancelSender);
        }
        context->DecrementConsumersNumber();
    }
}

template <typename Predicate>
void PendingNotificationMap::RemoveMatchingEntries(Predicate matches, CHIP_ERROR error, bool cancelSender)
{
    struct RemovedEntry
    {
        uint8_t bindingEntryId;
        PendingNotificationContext * context;
        PendingBindingOperation operation;
        std::optional<TableEntry> binding;
    };

    RemovedEntry removed[kMaxPendingEntries];
    uint8_t removedCount  = 0;
    uint8_t retainedCount = 0;
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        const uint8_t bindingEntryId = mPendingBindingEntries[i];
        if (matches(bindingEntryId, mPendingOperations[i], mCommandStates[i]))
        {
            removed[removedCount++] = {
                bindingEntryId,
                mPendingContexts[i],
                mPendingOperations[i],
                mPendingOperations[i] == PendingBindingOperation::Command
                    ? std::optional<TableEntry>(mBindingTable.GetAt(bindingEntryId))
                    : std::nullopt,
            };
        }
        else
        {
            mPendingBindingEntries[retainedCount] = mPendingBindingEntries[i];
            mPendingContexts[retainedCount]       = mPendingContexts[i];
            mPendingOperations[retainedCount]     = mPendingOperations[i];
            mCommandStates[retainedCount]         = mCommandStates[i];
            ++retainedCount;
        }
    }
    // Release callbacks may mutate the map, so detach all matching entries before invoking them.
    mNumEntries = retainedCount;
    for (uint8_t i = 0; i < removedCount; ++i)
    {
        if (removed[i].context == nullptr)
        {
            continue;
        }
        if (removed[i].operation == PendingBindingOperation::Command && removed[i].binding.has_value())
        {
            removed[i].context->CompleteCommand(removed[i].bindingEntryId, *removed[i].binding, CommandResult{ error },
                                                cancelSender);
        }
        removed[i].context->DecrementConsumersNumber();
    }
}

void PendingNotificationMap::RemoveAllEntriesForNode(const ScopedNodeId & nodeId, CHIP_ERROR error, bool cancelSender)
{
    RemoveMatchingEntries(
        [this, &nodeId](uint8_t binding, PendingBindingOperation, PendingCommandState) {
            const auto entry = mBindingTable.GetAt(binding);
            return ScopedNodeId(entry.nodeId, entry.fabricIndex) == nodeId;
        },
        error, cancelSender);
}

void PendingNotificationMap::RemoveAllEntriesForFabric(FabricIndex fabric, CHIP_ERROR error, bool cancelSender)
{
    RemoveMatchingEntries([this, fabric](uint8_t binding, PendingBindingOperation,
                                         PendingCommandState) { return mBindingTable.GetAt(binding).fabricIndex == fabric; },
                          error, cancelSender);
}

} // namespace Binding
} // namespace Clusters
} // namespace app
} // namespace chip
