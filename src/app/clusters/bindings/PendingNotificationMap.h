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

#pragma once

#include <app/MessageDef/StatusIB.h>
#include <app/clusters/bindings/binding-table.h>
#include <credentials/FabricTable.h>
#include <lib/core/DataModelTypes.h>

#include <optional>

namespace chip {
namespace app {
namespace Clusters {
namespace Binding {

/**
 * Application callback function when a context used in PendingNotificationEntry will not be needed and should be
 * released.
 */
using PendingNotificationContextReleaseHandler = void (*)(void * context);

struct CommandResult
{
    CHIP_ERROR error = CHIP_NO_ERROR;
    std::optional<StatusIB> status;
};

using PendingCommandCompletionHandler = void (*)(uint8_t bindingEntryId, const TableEntry & binding, const CommandResult & result,
                                                 bool cancelSender, void * context);

class PendingNotificationContext
{
public:
    PendingNotificationContext(void * context, PendingNotificationContextReleaseHandler contextReleaseHandler,
                               PendingCommandCompletionHandler commandCompletionHandler = nullptr) :
        mContext(context), mPendingNotificationContextReleaseHandler(contextReleaseHandler),
        mCommandCompletionHandler(commandCompletionHandler)
    {}
    void * GetContext() { return mContext; };
    uint32_t GetConsumersNumber() { return mConsumersNumber; }
    void SetContextReleaseHandler(PendingNotificationContextReleaseHandler handler)
    {
        mPendingNotificationContextReleaseHandler = handler;
    }
    void CompleteCommand(uint8_t bindingEntryId, const TableEntry & binding, const CommandResult & result, bool cancelSender)
    {
        if (mCommandCompletionHandler != nullptr)
        {
            mCommandCompletionHandler(bindingEntryId, binding, result, cancelSender, mContext);
        }
    }
    void IncrementConsumersNumber() { mConsumersNumber++; }
    void DecrementConsumersNumber()
    {
        VerifyOrDie(mConsumersNumber > 0);
        if (--mConsumersNumber == 0)
        {
            // Release the context only if there is no pending notification pointing to us.
            if (mPendingNotificationContextReleaseHandler != nullptr)
            {
                mPendingNotificationContextReleaseHandler(mContext);
            }
            Platform::Delete(this);
        }
    }

private:
    void * mContext;
    uint32_t mConsumersNumber                                                          = 0;
    PendingNotificationContextReleaseHandler mPendingNotificationContextReleaseHandler = nullptr;
    PendingCommandCompletionHandler mCommandCompletionHandler                          = nullptr;
};

enum class PendingBindingOperation : uint8_t
{
    Notification,
    Command,
};

enum class PendingCommandState : uint8_t
{
    Connecting,
    Invoking,
};

struct PendingNotificationEntry
{
public:
    uint8_t mBindingEntryId;
    PendingNotificationContext * mContext;
    PendingBindingOperation mOperation;
    PendingCommandState mCommandState;
};

// Each binding can have one coalesced notification and one in-flight command.
class PendingNotificationMap
{
public:
    static constexpr uint8_t kMaxPendingNotifications = Table::kMaxBindingEntries;
    static constexpr uint8_t kMaxPendingEntries       = 2 * Table::kMaxBindingEntries;

    PendingNotificationMap(Table & bindingTable) : mBindingTable(bindingTable) {}
    ~PendingNotificationMap() { Shutdown(); }
    PendingNotificationMap(const PendingNotificationMap &)             = delete;
    PendingNotificationMap & operator=(const PendingNotificationMap &) = delete;

    void Shutdown();

    friend class Iterator;

    class Iterator
    {
    public:
        Iterator(PendingNotificationMap * map, int16_t index) : mMap(map), mIndex(index) {}

        PendingNotificationEntry operator*()
        {
            return PendingNotificationEntry{ mMap->mPendingBindingEntries[mIndex], mMap->mPendingContexts[mIndex],
                                             mMap->mPendingOperations[mIndex], mMap->mCommandStates[mIndex] };
        }

        Iterator operator++()
        {
            mIndex++;
            return *this;
        }

        bool operator!=(const Iterator & rhs) const { return mIndex != rhs.mIndex; }

        bool operator==(const Iterator & rhs) const { return mIndex == rhs.mIndex; }

    private:
        PendingNotificationMap * mMap;
        int16_t mIndex;
    };

    Iterator begin() { return Iterator(this, 0); }

    Iterator end() { return Iterator(this, mNumEntries); }

    CHIP_ERROR FindLRUConnectPeer(ScopedNodeId & nodeId);

    /**
     * Replaces the notification for a binding, retaining context only on success.
     * Returns CHIP_ERROR_INCORRECT_STATE if shutdown or a re-entrant insertion of the same binding occurs
     * during release.
     */
    CHIP_ERROR AddPendingNotification(uint8_t bindingEntryId, PendingNotificationContext * context);

    CHIP_ERROR AddPendingCommand(uint8_t bindingEntryId, PendingNotificationContext * context);
    CHIP_ERROR MarkCommandInFlight(uint8_t bindingEntryId, PendingNotificationContext * context);
    bool HasPendingCommand(uint8_t bindingEntryId) const;
    bool IsCommandInFlight(uint8_t bindingEntryId) const;
    CHIP_ERROR CompleteCommand(uint8_t bindingEntryId, void * context, const CommandResult & result);
    void CompleteConnectingCommandsForNode(const ScopedNodeId & nodeId, const CommandResult & result);
    void DiscardCommand(uint8_t bindingEntryId, PendingNotificationContext * context);

    void RemoveEntry(uint8_t bindingEntryId, CHIP_ERROR error = CHIP_ERROR_CANCELLED, bool cancelSender = true);
    void RemovePendingNotification(uint8_t bindingEntryId);

    void RemoveAllEntriesForNode(const ScopedNodeId & nodeId, CHIP_ERROR error = CHIP_ERROR_CANCELLED, bool cancelSender = true);

    void RemoveAllEntriesForFabric(FabricIndex fabric, CHIP_ERROR error = CHIP_ERROR_CANCELLED, bool cancelSender = true);

    void RegisterPendingNotificationContextReleaseHandler(PendingNotificationContextReleaseHandler handler)
    {
        mPendingNotificationContextReleaseHandler = handler;
    }

    PendingNotificationContext * NewPendingNotificationContext(void * context,
                                                               PendingCommandCompletionHandler commandCompletionHandler = nullptr,
                                                               bool deferContextReleaseHandler                          = false)
    {
        return Platform::New<PendingNotificationContext>(
            context, deferContextReleaseHandler ? nullptr : mPendingNotificationContextReleaseHandler, commandCompletionHandler);
    };

private:
    template <typename Predicate>
    void RemoveMatchingEntries(Predicate matches, CHIP_ERROR error, bool cancelSender);
    void RemoveEntryAt(uint8_t index, CHIP_ERROR error, bool cancelSender, bool notifyCommand);
    CHIP_ERROR AddEntry(uint8_t bindingEntryId, PendingNotificationContext * context, PendingBindingOperation operation);

    uint8_t mPendingBindingEntries[kMaxPendingEntries];
    PendingNotificationContext * mPendingContexts[kMaxPendingEntries];
    PendingBindingOperation mPendingOperations[kMaxPendingEntries];
    PendingCommandState mCommandStates[kMaxPendingEntries];
    PendingNotificationContextReleaseHandler mPendingNotificationContextReleaseHandler = nullptr;

    Table & mBindingTable;

    uint8_t mNumEntries  = 0;
    bool mIsShuttingDown = false;
};

} // namespace Binding
} // namespace Clusters
} // namespace app
} // namespace chip
