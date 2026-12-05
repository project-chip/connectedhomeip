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

namespace {

class PendingCommandContext : public PendingNotificationContext
{
public:
    PendingCommandContext(void * context, PendingNotificationContextReleaseHandler releaseHandler,
                          PendingCommandFailureHandler failureHandler) :
        PendingNotificationContext(context, releaseHandler),
        mFailureHandler(failureHandler)
    {}

    PendingCommandFailureHandler mFailureHandler;
};

} // namespace

void PendingNotificationContext::Destroy()
{
    if (IsCommand())
    {
        Platform::Delete(static_cast<PendingCommandContext *>(this));
    }
    else
    {
        Platform::Delete(this);
    }
}

void PendingNotificationContext::Failed(const TableEntry & binding, CHIP_ERROR error)
{
    if (IsCommand() && error != CHIP_NO_ERROR)
    {
        static_cast<PendingCommandContext *>(this)->mFailureHandler(binding, mContext, error);
    }
}

PendingNotificationContext * PendingNotificationMap::NewPendingNotificationContext(void * context,
                                                                                   PendingCommandFailureHandler failureHandler)
{
    if (failureHandler == nullptr)
    {
        return Platform::New<PendingNotificationContext>(context, mPendingNotificationContextReleaseHandler);
    }
    auto * command = Platform::New<PendingCommandContext>(context, mPendingNotificationContextReleaseHandler, failureHandler);
    if (command != nullptr)
    {
        command->mIsCommand = 1;
    }
    return command;
}

void PendingNotificationMap::Shutdown()
{
    mIsShuttingDown = true;
    while (mNumEntries != 0)
    {
        RemoveEntry(mPendingBindingEntries[0]);
    }
}

CHIP_ERROR PendingNotificationMap::FindLRUConnectPeer(ScopedNodeId & nodeId)
{
    // Peer recency follows the last pending entry for that peer. Peers with commands cannot be evicted.
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        const auto entry = mBindingTable.GetAt(mPendingBindingEntries[i]);
        bool eligible    = true;
        for (uint8_t j = 0; j < mNumEntries; ++j)
        {
            const auto other = mBindingTable.GetAt(mPendingBindingEntries[j]);
            if (entry.fabricIndex == other.fabricIndex && entry.nodeId == other.nodeId &&
                (j > i || (mPendingContexts[j] != nullptr && mPendingContexts[j]->IsCommand())))
            {
                eligible = false;
                break;
            }
        }
        if (eligible)
        {
            nodeId = ScopedNodeId(entry.nodeId, entry.fabricIndex);
            return CHIP_NO_ERROR;
        }
    }
    return CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR PendingNotificationMap::AddPendingNotification(uint8_t bindingEntryId, PendingNotificationContext * context)
{
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(!HasPendingCommand(bindingEntryId) &&
                            !(context != nullptr && context->IsCommand() && HasPendingNotification(bindingEntryId)),
                        CHIP_ERROR_BUSY);
    RemoveEntry(bindingEntryId);
    // Release callbacks may change admission state.
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(!HasPendingCommand(bindingEntryId) &&
                            !(context != nullptr && context->IsCommand() && HasPendingNotification(bindingEntryId)),
                        CHIP_ERROR_BUSY);
    if (mNumEntries == Table::kMaxBindingEntries)
    {
        return CHIP_ERROR_NO_MEMORY;
    }
    mPendingBindingEntries[mNumEntries] = bindingEntryId;
    mPendingContexts[mNumEntries]       = context;
    if (context)
    {
        context->IncrementConsumersNumber();
    }
    mNumEntries++;
    return CHIP_NO_ERROR;
}

std::optional<uint8_t> PendingNotificationMap::FindPendingIndex(uint8_t bindingEntryId) const
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] == bindingEntryId)
        {
            return i;
        }
    }
    return std::nullopt;
}

bool PendingNotificationMap::HasPendingNotification(uint8_t bindingEntryId) const
{
    return FindPendingIndex(bindingEntryId).has_value();
}

bool PendingNotificationMap::HasPendingCommand(uint8_t bindingEntryId) const
{
    const auto index = FindPendingIndex(bindingEntryId);
    VerifyOrReturnValue(index.has_value(), false);
    auto * context = mPendingContexts[index.value()];
    return context != nullptr && context->IsCommand();
}

void PendingNotificationMap::RemoveEntry(uint8_t bindingEntryId, CHIP_ERROR error)
{
    const auto index = FindPendingIndex(bindingEntryId);
    if (index.has_value())
    {
        RemoveEntryAt(index.value(), error);
    }
}

void PendingNotificationMap::RemoveEntryAt(uint8_t i, CHIP_ERROR error)
{
    auto * context           = mPendingContexts[i];
    const TableEntry binding = mBindingTable.GetAt(mPendingBindingEntries[i]);
    // Entries accepted by callbacks are appended beyond every active removal's boundary.
    for (auto * removal = mActiveRemoval; removal != nullptr; removal = removal->mPrevious)
    {
        if (i < removal->mEnd)
        {
            --removal->mEnd;
        }
    }
    --mNumEntries;
    for (uint8_t j = i; j < mNumEntries; ++j)
    {
        mPendingBindingEntries[j] = mPendingBindingEntries[j + 1];
        mPendingContexts[j]       = mPendingContexts[j + 1];
    }
    if (context != nullptr)
    {
        context->Failed(binding, error);
        context->DecrementConsumersNumber();
    }
}

void PendingNotificationMap::RemoveContext(PendingNotificationContext * context, CHIP_ERROR error)
{
    context->IncrementConsumersNumber();
    RemoveMatchingEntries([context](const TableEntry &, PendingNotificationContext * pending) { return pending == context; },
                          error);
    context->DecrementConsumersNumber();
}

void PendingNotificationMap::RemoveAllEntriesForNode(const ScopedNodeId & nodeId)
{
    RemoveMatchingEntries([&nodeId](const TableEntry & entry, PendingNotificationContext *) {
        return ScopedNodeId(entry.nodeId, entry.fabricIndex) == nodeId;
    });
}

void PendingNotificationMap::FailCommandsForNode(const ScopedNodeId & nodeId, CHIP_ERROR error)
{
    RemoveMatchingEntries(
        [&nodeId](const TableEntry & entry, PendingNotificationContext * context) {
            return context != nullptr && context->IsCommand() && ScopedNodeId(entry.nodeId, entry.fabricIndex) == nodeId;
        },
        error);
}

void PendingNotificationMap::RemoveAllEntriesForFabric(FabricIndex fabric)
{
    RemoveMatchingEntries([fabric](const TableEntry & entry, PendingNotificationContext *) { return entry.fabricIndex == fabric; });
}

} // namespace Binding
} // namespace Clusters
} // namespace app
} // namespace chip
