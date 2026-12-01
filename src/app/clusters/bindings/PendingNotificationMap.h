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

#include <app/clusters/bindings/binding-table.h>
#include <credentials/FabricTable.h>
#include <lib/core/DataModelTypes.h>

#include <cstdint>
#include <memory>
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

using PendingCommandFailureHandler = void (*)(const TableEntry & binding, void * context, CHIP_ERROR error);

class PendingNotificationContext
{
public:
    PendingNotificationContext(void * context, PendingNotificationContextReleaseHandler contextReleaseHandler) :
        mContext(context), mConsumersNumber(0), mIsCommand(0), mPendingNotificationContextReleaseHandler(contextReleaseHandler)
    {}
    PendingNotificationContext(const PendingNotificationContext &)             = delete;
    PendingNotificationContext & operator=(const PendingNotificationContext &) = delete;

    /// Releases an unqueued context without calling its release handler. Use instead of Platform::Delete.
    void Destroy();
    struct Deleter
    {
        void operator()(PendingNotificationContext * context) const
        {
            if (context != nullptr)
            {
                context->Destroy();
            }
        }
    };
    using UniquePtr = std::unique_ptr<PendingNotificationContext, Deleter>;

    bool IsCommand() const { return mIsCommand != 0; }
    void Failed(const TableEntry & binding, CHIP_ERROR error);
    void * GetContext() { return mContext; };
    uint32_t GetConsumersNumber() { return mConsumersNumber; }
    void IncrementConsumersNumber()
    {
        VerifyOrDie(mConsumersNumber < kMaxConsumers);
        ++mConsumersNumber;
    }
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
            Destroy();
        }
    }

private:
    friend class PendingNotificationMap;
    static constexpr uint32_t kMaxConsumers = UINT32_MAX >> 1;

    void * mContext;
    uint32_t mConsumersNumber : 31;
    uint32_t mIsCommand : 1;
    PendingNotificationContextReleaseHandler mPendingNotificationContextReleaseHandler;
};

struct PendingNotificationEntry
{
public:
    uint8_t mBindingEntryId;
    PendingNotificationContext * mContext;
};

// Pending state notifications and commands, ordered by acceptance.
class PendingNotificationMap
{
public:
    static constexpr uint8_t kMaxPendingNotifications = Table::kMaxBindingEntries;

    PendingNotificationMap(Table & bindingTable) : mBindingTable(bindingTable) {}
    ~PendingNotificationMap() { Shutdown(); }
    void Shutdown();
    PendingNotificationMap(const PendingNotificationMap &)             = delete;
    PendingNotificationMap & operator=(const PendingNotificationMap &) = delete;
    bool IsShuttingDown() const { return mIsShuttingDown; }

    friend class Iterator;

    class Iterator
    {
    public:
        Iterator(PendingNotificationMap * map, int16_t index) : mMap(map), mIndex(index) {}

        PendingNotificationEntry operator*()
        {
            return PendingNotificationEntry{ mMap->mPendingBindingEntries[mIndex], mMap->mPendingContexts[mIndex] };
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

    /// Coalesces notifications, but returns BUSY without changing either context if either entry is a command.
    CHIP_ERROR AddPendingNotification(uint8_t bindingEntryId, PendingNotificationContext * context);

    bool HasPendingNotification(uint8_t bindingEntryId) const;
    bool HasPendingCommand(uint8_t bindingEntryId) const;
    void RemoveEntry(uint8_t bindingEntryId, CHIP_ERROR error = CHIP_ERROR_CANCELLED);
    /// Bulk removals exclude entries accepted during their callbacks.
    void RemoveContext(PendingNotificationContext * context, CHIP_ERROR error);

    void RemoveAllEntriesForNode(const ScopedNodeId & nodeId);
    /// Retains state notifications and commands accepted during failure callbacks.
    void FailCommandsForNode(const ScopedNodeId & nodeId, CHIP_ERROR error);

    void RemoveAllEntriesForFabric(FabricIndex fabric);

    void RegisterPendingNotificationContextReleaseHandler(PendingNotificationContextReleaseHandler handler)
    {
        mPendingNotificationContextReleaseHandler = handler;
    }

    /// Commands allocate their failure callback separately from the legacy context fields, in the same allocation.
    /// Until queued, the caller owns the result and must use Destroy or UniquePtr to release it.
    PendingNotificationContext * NewPendingNotificationContext(void * context,
                                                               PendingCommandFailureHandler failureHandler = nullptr);

private:
    struct RemovalCursor
    {
        explicit RemovalCursor(PendingNotificationMap & map) : mMap(map), mPrevious(map.mActiveRemoval), mEnd(map.mNumEntries)
        {
            mMap.mActiveRemoval = this;
        }
        ~RemovalCursor() { mMap.mActiveRemoval = mPrevious; }
        RemovalCursor(const RemovalCursor &)             = delete;
        RemovalCursor & operator=(const RemovalCursor &) = delete;

        PendingNotificationMap & mMap;
        RemovalCursor * mPrevious;
        uint8_t mEnd;
    };

    std::optional<uint8_t> FindPendingIndex(uint8_t bindingEntryId) const;
    void RemoveEntryAt(uint8_t index, CHIP_ERROR error);

    template <typename Predicate>
    void RemoveMatchingEntries(Predicate matches, CHIP_ERROR error = CHIP_ERROR_CANCELLED)
    {
        RemovalCursor removal(*this);
        for (uint8_t i = 0; i < removal.mEnd;)
        {
            if (matches(mBindingTable.GetAt(mPendingBindingEntries[i]), mPendingContexts[i]))
            {
                RemoveEntryAt(i, error);
                i = 0;
            }
            else
            {
                ++i;
            }
        }
    }

    uint8_t mPendingBindingEntries[kMaxPendingNotifications];
    PendingNotificationContext * mPendingContexts[kMaxPendingNotifications];
    PendingNotificationContextReleaseHandler mPendingNotificationContextReleaseHandler = nullptr;

    Table & mBindingTable;

    RemovalCursor * mActiveRemoval = nullptr;
    uint8_t mNumEntries            = 0;
    bool mIsShuttingDown           = false;
};

} // namespace Binding
} // namespace Clusters
} // namespace app
} // namespace chip
