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
    mIsShuttingDown = true;
    while (mNumEntries != 0)
    {
        RemoveEntry(mPendingBindingEntries[0]);
    }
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
    for (uint16_t & value : lastAppear)
    {
        value = UINT16_MAX;
    }
    uint16_t appearIndex = 0;
    for (PendingNotificationEntry pendingNotification : *this)
    {
        lastAppear[bindingWithSamePeer[pendingNotification.mBindingEntryId]] = appearIndex;
        appearIndex++;
    }
    uint8_t lruBindingEntryIndex;
    uint16_t minLastAppearValue = UINT16_MAX;
    for (uint8_t i = 0; i < Table::kMaxBindingEntries; i++)
    {
        if (lastAppear[i] < minLastAppearValue)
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
    Table::EntryRemovalTracker binding(mBindingTable, bindingEntryId);
    RemoveEntry(bindingEntryId);
    VerifyOrReturnError(!mIsShuttingDown && !binding.WasRemoved(), CHIP_ERROR_INCORRECT_STATE);
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        VerifyOrReturnError(mPendingBindingEntries[i] != bindingEntryId, CHIP_ERROR_INCORRECT_STATE);
    }
    VerifyOrReturnError(mNumEntries < Table::kMaxBindingEntries, CHIP_ERROR_NO_MEMORY);
    mPendingBindingEntries[mNumEntries] = bindingEntryId;
    mPendingContexts[mNumEntries]       = context;
    if (context)
    {
        context->IncrementConsumersNumber();
    }
    mNumEntries++;
    return CHIP_NO_ERROR;
}

void PendingNotificationMap::RemoveEntry(uint8_t bindingEntryId)
{
    for (uint8_t i = 0; i < mNumEntries; ++i)
    {
        if (mPendingBindingEntries[i] != bindingEntryId)
        {
            continue;
        }
        auto * context = mPendingContexts[i];
        --mNumEntries;
        for (uint8_t j = i; j < mNumEntries; ++j)
        {
            mPendingBindingEntries[j] = mPendingBindingEntries[j + 1];
            mPendingContexts[j]       = mPendingContexts[j + 1];
        }
        if (context != nullptr)
        {
            context->DecrementConsumersNumber();
        }
        return;
    }
}

void PendingNotificationMap::RemoveAllEntriesForNode(const ScopedNodeId & nodeId)
{
    RemoveMatchingEntries([this, &nodeId](uint8_t binding) {
        const auto entry = mBindingTable.GetAt(binding);
        return ScopedNodeId(entry.nodeId, entry.fabricIndex) == nodeId;
    });
}

void PendingNotificationMap::RemoveAllEntriesForFabric(FabricIndex fabric)
{
    RemoveMatchingEntries([this, fabric](uint8_t binding) { return mBindingTable.GetAt(binding).fabricIndex == fabric; });
}

} // namespace Binding
} // namespace Clusters
} // namespace app
} // namespace chip
