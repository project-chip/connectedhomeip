/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#include <algorithm>
#include <app-common/zap-generated/cluster-objects.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <array>
#include <credentials/CHIPCert.h>
#include <crypto/CHIPCryptoPAL.h>
#include <deque>
#include <functional>
#include <lib/core/CHIPConfig.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <lib/core/CHIPVendorIdentifiers.hpp>
#include <lib/core/DataModelTypes.h>
#include <lib/core/NodeId.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/PersistentData.h>
#include <lib/support/ReadOnlyBuffer.h>
#include <lib/support/TypeTraits.h>
#include <map>
#include <optional>
#include <protocols/interaction_model/StatusCode.h>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace chip {

// Forward declaration for friend class
class JFAManagerBase;

namespace app {

namespace datastore {

struct AccessControlEntryStruct
{
    Clusters::JointFabricDatastore::DatastoreAccessControlEntryPrivilegeEnum privilege =
        static_cast<Clusters::JointFabricDatastore::DatastoreAccessControlEntryPrivilegeEnum>(0);
    Clusters::JointFabricDatastore::DatastoreAccessControlEntryAuthModeEnum authMode =
        static_cast<Clusters::JointFabricDatastore::DatastoreAccessControlEntryAuthModeEnum>(0);
    std::vector<uint64_t> subjects;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreAccessControlTargetStruct::Type> targets;
};

struct ACLEntryStruct
{
    chip::NodeId nodeID = static_cast<chip::NodeId>(0);
    uint16_t listID     = static_cast<uint16_t>(0);
    AccessControlEntryStruct ACLEntry;
    Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type statusEntry;

    // Value the node is believed to hold while an update is Pending. Refresh must not re-adopt it, and
    // the delegate must replace it. Kept at the last committed value across back-to-back updates.
    std::optional<AccessControlEntryStruct> supersededValue;

    // Set while this entry is being removed from the node. Survives a failure recorded as CommitFailed,
    // which the cluster reports identically for adds and removals.
    bool pendingRemoval = false;
};

// The stored forms of the cluster's entry types. The base is what the cluster reports; the added state is
// the datastore's own and is not on the wire.
struct EndpointGroupIDEntryStruct : Clusters::JointFabricDatastore::Structs::DatastoreEndpointGroupIDEntryStruct::Type
{
    // As ACLEntryStruct::pendingRemoval.
    bool pendingRemoval = false;

    // Changed when the entry is marked for a sync of a new value while an earlier sync may be in flight. A sync that
    // adds the entry commits it only if this is unchanged since the sync started; otherwise the node holds an older
    // value, which a later sync replaces.
    uint32_t syncRevision = 0;
};

struct EndpointBindingEntryStruct : Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type
{
    // As ACLEntryStruct::pendingRemoval.
    bool pendingRemoval = false;

    // As EndpointGroupIDEntryStruct::syncRevision.
    uint32_t syncRevision = 0;
};

struct NodeKeySetEntryStruct : Clusters::JointFabricDatastore::Structs::DatastoreNodeKeySetEntryStruct::Type
{
    // As ACLEntryStruct::pendingRemoval.
    bool pendingRemoval = false;

    // As EndpointGroupIDEntryStruct::syncRevision. Changed when the key set is updated, and by CancelRemoval.
    uint32_t syncRevision = 0;
};

} // namespace datastore

namespace detail {

/**
 * Searches `vec` for the first entry that returns true when passed to `pred`, then marks that entry as committed.
 *
 * @param [in,out] vec   The vector to search; the matching entry is mutated in place to mark it committed.
 * @param [in] pred      Predicate invoked as `bool(const T &)`; the first entry for which it returns true is marked.
 */
template <typename T, typename Pred>
void MarkEntryCommittedIfFound(std::vector<T> & vec, Pred pred)
{
    static_assert(std::is_invocable_r_v<bool, Pred, const T &>,
                  "MarkEntryCommittedIfFound predicate must accept a const T & and return bool");
    auto it = std::find_if(vec.begin(), vec.end(), pred);
    if (it != vec.end())
    {
        it->statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
    }
}

/**
 * The FailureCode, an IM status, recorded for a sync that failed with `err`. A transport timeout and a busy CASE session
 * carry no IM status, and are recorded as TIMEOUT and BUSY instead of FAILURE.
 */
inline uint8_t SyncFailureCode(CHIP_ERROR err)
{
    if (err == CHIP_ERROR_TIMEOUT)
    {
        return to_underlying(Protocols::InteractionModel::Status::Timeout);
    }
    if (err == CHIP_ERROR_BUSY)
    {
        return to_underlying(Protocols::InteractionModel::Status::Busy);
    }
    return to_underlying(Protocols::InteractionModel::ClusterStatusCode(err).GetStatus());
}

/**
 * Records a failed sync on `entry`, as CommitFailed with the IM status of `err` (see SyncFailureCode).
 */
template <typename T>
void MarkEntrySyncFailed(T & entry, CHIP_ERROR err)
{
    entry.statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed;
    entry.statusEntry.failureCode = SyncFailureCode(err);
}

/**
 * Records a failed sync on the first entry matching `pred`, as CommitFailed with the IM status of `err`.
 * Adds and removals are recorded identically, as the specification requires; whether the entry is
 * being removed is tracked separately (JointFabricDatastore::HasRemovalIntent).
 */
template <typename T, typename Pred>
void MarkEntrySyncFailedIfFound(std::vector<T> & vec, Pred pred, CHIP_ERROR err)
{
    auto it = std::find_if(vec.begin(), vec.end(), pred);
    if (it == vec.end())
    {
        return;
    }
    MarkEntrySyncFailed(*it, err);
}

/**
 * The Acl and Binding attributes carry no per-entry identity on the wire, so entries on a node are
 * matched by value. A null list and an empty list compare equal: nodes report an empty subject or
 * target list as null, while the datastore sends an empty non-null list.
 */
bool AclTargetValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlTargetStruct::Type & target1,
                          const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlTargetStruct::Type & target2);

/**
 * Compares privilege, authMode, subjects and targets. Subjects and targets are compared as multisets.
 */
bool AclEntryValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type & a,
                         const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type & b);

/**
 * Returns the ACL list that results from applying `entry` to `current`, a node's fetched ACL list.
 *
 * - If `entry` is DeletePending, erases every entry equal to `entry`, or to `superseded` if given.
 * - Otherwise, erases every entry equal to `superseded` if given, then appends `entry` unless an equal
 *   entry is already present.
 *
 * The returned entries view the subject and target storage of `current` and `entry`.
 */
std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type>
ApplyAclEdit(const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type> & current,
             const Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type & entry,
             const std::optional<Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type> & superseded);

bool BindingTargetValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding1,
                              const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding2);

/**
 * Compares endpointID and the binding target.
 */
bool BindingEntryValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & a,
                             const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & b);

/**
 * Returns the binding list that results from applying `entry` to `current`, a node's fetched binding
 * list. If `entry` is DeletePending, erases every entry equal to it; otherwise appends `entry` unless
 * an equal entry is already present.
 */
std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type>
ApplyBindingEdit(const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> & current,
                 const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & entry);

/// The ListID after `id`. ListIDs wrap from UINT16_MAX to `first`.
inline uint16_t NextListId(uint16_t id, uint16_t first)
{
    return id == UINT16_MAX ? first : static_cast<uint16_t>(id + 1);
}

/// Sets `id` to the first ListID from `start` on, wrapping, for which `inUse` returns false. Returns false if every ListID
/// is in use. A ListID is therefore reused only after all the others have been given out.
template <typename InUse>
bool FindFreeListId(uint16_t start, uint16_t first, InUse && inUse, uint16_t & id)
{
    id = start < first ? first : start;
    for (uint32_t remaining = static_cast<uint32_t>(UINT16_MAX - first) + 1; remaining > 0; --remaining)
    {
        if (!inUse(id))
        {
            return true;
        }
        id = NextListId(id, first);
    }
    return false;
}

} // namespace detail

enum RefreshState
{
    kIdle,
    kRefreshingEndpoints,
    kRefreshingGroups,
    kRefreshingBindings,
    kFetchingGroupKeySetList,
    kRefreshingGroupKeySets,
    kRefreshingACLs,
};

/**
 * A struct which extends the DatastoreNodeInformationEntry type with FriendlyName buffer reservation.
 */
struct GenericDatastoreNodeInformationEntry
    : public Clusters::JointFabricDatastore::Structs::DatastoreNodeInformationEntryStruct::Type
{
    GenericDatastoreNodeInformationEntry(NodeId nodeId = 0,
                                         Clusters::JointFabricDatastore::DatastoreStateEnum state =
                                             Clusters::JointFabricDatastore::DatastoreStateEnum::kUnknownEnumValue,
                                         Optional<CharSpan> label = NullOptional)
    {
        Set(nodeId, state, label);
    }

    GenericDatastoreNodeInformationEntry(const GenericDatastoreNodeInformationEntry & op) { *this = op; }

    GenericDatastoreNodeInformationEntry & operator=(const GenericDatastoreNodeInformationEntry & op)
    {
        Set(op.nodeID, op.commissioningStatusEntry.state, MakeOptional(op.friendlyName));
        commissioningStatusEntry = op.commissioningStatusEntry;
        return *this;
    }

    void Set(NodeId nodeId, Clusters::JointFabricDatastore::DatastoreStateEnum state, Optional<CharSpan> label = NullOptional)
    {
        this->nodeID                         = nodeId;
        this->commissioningStatusEntry.state = state;
        Set(label);
    }

    void Set(Optional<CharSpan> label = NullOptional)
    {
        if (label.HasValue())
        {
            memset(mFriendlyNameBuffer, 0, sizeof(mFriendlyNameBuffer));
            if (label.Value().size() > sizeof(mFriendlyNameBuffer))
            {
                memcpy(mFriendlyNameBuffer, label.Value().data(), sizeof(mFriendlyNameBuffer));
                this->friendlyName = CharSpan(mFriendlyNameBuffer, sizeof(mFriendlyNameBuffer));
            }
            else
            {
                memcpy(mFriendlyNameBuffer, label.Value().data(), label.Value().size());
                this->friendlyName = CharSpan(mFriendlyNameBuffer, label.Value().size());
            }
        }
        else
        {
            this->friendlyName = CharSpan();
        }
    }

private:
    static constexpr size_t kFriendlyNameMaxSize = 32u;

    char mFriendlyNameBuffer[kFriendlyNameMaxSize];
};

class JointFabricDatastore
{
public:
    static constexpr size_t kMaxNodes                  = CHIP_CONFIG_JFDS_MAX_NODES;
    static constexpr size_t kMaxAdminNodes             = CHIP_CONFIG_JFDS_MAX_ADMINS;
    static constexpr size_t kMaxGroupKeySet            = CHIP_CONFIG_JFDS_MAX_GROUP_KEY_SETS;
    static constexpr size_t kMaxNodeKeySetEntries      = CHIP_CONFIG_JFDS_MAX_NODE_KEY_SET_ENTRIES;
    static constexpr size_t kMaxEndpointEntries        = CHIP_CONFIG_JFDS_MAX_ENDPOINT_ENTRIES;
    static constexpr size_t kMaxEndpointGroupIDEntries = CHIP_CONFIG_JFDS_MAX_ENDPOINT_GROUP_ID_ENTRIES;
    static constexpr size_t kMaxEndpointBindingEntries = CHIP_CONFIG_JFDS_MAX_ENDPOINT_BINDING_ENTRIES;
    static constexpr size_t kMaxACLEntries             = CHIP_CONFIG_JFDS_MAX_ACL_ENTRIES;
    // Bounds a walk of the stored node list. It does not depend on kMaxNodes, so that a node list stored by a build
    // with a higher limit still loads.
    static constexpr size_t kMaxStoredNodeListLength = UINT16_MAX;
    static_assert(kMaxNodes <= kMaxStoredNodeListLength, "CHIP_CONFIG_JFDS_MAX_NODES must be at most 65535");

    // The lists that have a limit, as reported to Listener::OnStorageLimitReached.
    enum class DatastoreList : uint8_t
    {
        kNodes,
        kAdmins,
        kGroupKeySets,
        kNodeKeySets,
        kEndpoints,
        kEndpointGroupIDs,
        kEndpointBindings,
        kACLs,
    };

    static JointFabricDatastore & GetInstance()
    {
        static JointFabricDatastore sInstance;
        return sInstance;
    }

    // Single-entry syncs that may wait per node while another runs. Commands that would exceed it fail with BUSY.
    static constexpr size_t kMaxQueuedNodeSyncs = 64;

    /**
     * Pushes datastore changes to nodes and reads their current state.
     *
     * - If a SyncNode or Fetch* call returns CHIP_NO_ERROR, its callback is invoked exactly once, with
     *   the result of the operation. If the call returns an error, the callback is never invoked.
     * - Span-backed data in the arguments is valid only until the call returns; copy what is kept.
     * - Vectors passed to a Fetch* callback are valid only during the callback.
     * - Delegates do not modify the vectors they are given.
     */
    class Delegate
    {
    public:
        Delegate() {}
        virtual ~Delegate() {}

        virtual CHIP_ERROR
        SyncNode(NodeId nodeId,
                 const Clusters::JointFabricDatastore::Structs::DatastoreEndpointGroupIDEntryStruct::Type & endpointGroupIDEntry,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR
        SyncNode(NodeId nodeId,
                 const Clusters::JointFabricDatastore::Structs::DatastoreNodeKeySetEntryStruct::Type & nodeKeySetEntry,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR
        SyncNode(NodeId nodeId,
                 const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & bindingEntry,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR
        SyncNode(NodeId nodeId, EndpointId endpointId,
                 std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> & bindingEntries,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR
        SyncNode(NodeId nodeId,
                 std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> & bindingEntries,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        /**
         * Edits one entry of the node's ACL. The node's entries carry no nodeID or listID, so the edit matches them by value
         * (see detail::ApplyAclEdit):
         *
         * - If `aclEntry` is DeletePending, every entry equal to it, or to `superseded` if set, is removed.
         * - Otherwise every entry equal to `superseded`, if set, is removed, and `aclEntry` is added unless an equal entry
         *   is present. `superseded` is the value the entry had before an update.
         *
         * Removing a value the node does not hold succeeds.
         */
        virtual CHIP_ERROR
        SyncNode(NodeId nodeId, const Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type & aclEntry,
                 const std::optional<Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type> & superseded,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR
        SyncNode(NodeId nodeId,
                 const std::vector<app::Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type> & aclEntries,
                 std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR SyncNode(NodeId nodeId,
                                    const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet,
                                    std::function<void(CHIP_ERROR)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR FetchEndpointList(
            NodeId nodeId,
            std::function<void(CHIP_ERROR,
                               const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type> &)>
                onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR FetchEndpointGroupList(
            NodeId nodeId, EndpointId endpointId,
            std::function<
                void(CHIP_ERROR,
                     const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type> &)>
                onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR FetchEndpointBindingList(
            NodeId nodeId, EndpointId endpointId,
            std::function<
                void(CHIP_ERROR,
                     const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> &)>
                onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR FetchGroupKeySetList(NodeId nodeId,
                                                std::function<void(CHIP_ERROR, const std::vector<uint16_t> &)> onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }

        virtual CHIP_ERROR FetchACLList(
            NodeId nodeId,
            std::function<void(CHIP_ERROR,
                               const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type> &)>
                onSuccess)
        {
            return CHIP_ERROR_NOT_IMPLEMENTED;
        }
    };

    /**
     * Binds the datastore to persistent storage and loads the stored anchor information, Status, AdminList and
     * GroupKeySetList. The node list is kept only in storage. APIs that change persisted state return
     * CHIP_ERROR_INCORRECT_STATE until Init succeeds.
     */
    CHIP_ERROR Init(PersistentStorageDelegate * storageDelegate);

    CHIP_ERROR SetAnchorRootCA(const ByteSpan & anchorRootCA);
    ByteSpan GetAnchorRootCA() const { return ByteSpan(mAnchorRootCA, mAnchorRootCALength); }

    CHIP_ERROR SetAnchorNodeId(NodeId anchorNodeId);
    NodeId GetAnchorNodeId() { return mAnchorNodeId; }

    CHIP_ERROR SetAnchorVendorId(VendorId anchorVendorId);
    VendorId GetAnchorVendorId() { return mAnchorVendorId; }

    /**
     * We track the FabricIndex of the Joint Fabric so that the datastore can be wiped if the Joint Fabric is removed.
     */
    void SetAnchorFabricIndex(FabricIndex anchorFabricIndex) { mAnchorFabricIndex = anchorFabricIndex; }
    FabricIndex GetAnchorFabricIndex() const { return mAnchorFabricIndex; }

    /**
     * Runs when a fabric is removed from the node's FabricTable. If the removed fabric is the anchor fabric, the entire datastore
     * should be cleared. A no-op for any other fabric.
     */
    void OnFabricRemoved(FabricIndex fabricIndex)
    {
        // The datastore is the anchor's registry for a single joint fabric. Only act when that fabric is
        // removed; records for any other fabric are not stored here.
        if (mAnchorFabricIndex == kUndefinedFabricIndex || fabricIndex != mAnchorFabricIndex)
        {
            return;
        }

        ClearAllRecords();

        for (Listener * listener = mListeners; listener != nullptr; listener = listener->mNext)
        {
            listener->MarkNodeListChanged();
        }
    }

    CHIP_ERROR SetFriendlyName(const CharSpan & friendlyName);
    CharSpan GetFriendlyName() const { return CharSpan(mFriendlyNameBuffer, mFriendlyNameBufferLength); }

    const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type> & GetGroupEntries()
    {
        return mGroupInformationEntries;
    }

    CHIP_ERROR SetStatus(Clusters::JointFabricDatastore::DatastoreStateEnum state, uint32_t updateTimestamp, uint8_t failureCode);
    const Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type & GetStatus() const
    {
        return mDatastoreStatusEntry;
    }

    std::vector<datastore::EndpointGroupIDEntryStruct> & GetEndpointGroupIDList() { return mEndpointGroupIDEntries; }

    std::vector<datastore::EndpointBindingEntryStruct> & GetEndpointBindingList() { return mEndpointBindingEntries; }

    std::vector<datastore::NodeKeySetEntryStruct> & GetNodeKeySetList() { return mNodeKeySetEntries; }

    std::vector<datastore::ACLEntryStruct> & GetNodeACLList() { return mACLEntries; }

    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type> & GetNodeEndpointList()
    {
        return mEndpointEntries;
    }

    CHIP_ERROR AddPendingNode(NodeId nodeId, const CharSpan & friendlyName);
    CHIP_ERROR UpdateNode(NodeId nodeId, const CharSpan & friendlyName);
    /**
     * Removes `nodeId` and its endpoint, binding and ACL entries, without writing to the node. Returns BUSY while the node
     * is being refreshed.
     */
    CHIP_ERROR RemoveNode(NodeId nodeId);
    CHIP_ERROR RefreshNode(NodeId nodeId);
    CHIP_ERROR ContinueRefresh();

    CHIP_ERROR SetNode(NodeId nodeId, Clusters::JointFabricDatastore::DatastoreStateEnum state);

    CHIP_ERROR AddGroupKeySetEntry(const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet);
    bool IsGroupKeySetEntryPresent(uint16_t groupKeySetId);
    CHIP_ERROR RemoveGroupKeySetEntry(uint16_t groupKeySetId);
    CHIP_ERROR UpdateGroupKeySetEntry(Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet);

    CHIP_ERROR
    AddAdmin(const Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type & adminId);
    bool IsAdminEntryPresent(NodeId nodeId);
    CHIP_ERROR UpdateAdmin(NodeId nodeId, Optional<CharSpan> friendlyName, Optional<ByteSpan> icac);
    CHIP_ERROR RemoveAdmin(NodeId nodeId);

    CHIP_ERROR AddGroup(const Clusters::JointFabricDatastore::Commands::AddGroup::DecodableType & commandData);
    CHIP_ERROR UpdateGroup(const Clusters::JointFabricDatastore::Commands::UpdateGroup::DecodableType & commandData);
    CHIP_ERROR RemoveGroup(const Clusters::JointFabricDatastore::Commands::RemoveGroup::DecodableType & commandData);

    CHIP_ERROR UpdateEndpointForNode(NodeId nodeId, EndpointId endpointId, CharSpan friendlyName);

    CHIP_ERROR AddGroupIDToEndpointForNode(NodeId nodeId, EndpointId endpointId, GroupId groupId);
    CHIP_ERROR RemoveGroupIDFromEndpointForNode(NodeId nodeId, EndpointId endpointId, GroupId groupId);

    CHIP_ERROR
    AddBindingToEndpointForNode(NodeId nodeId, EndpointId endpointId,
                                const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding);
    CHIP_ERROR
    RemoveBindingFromEndpointForNode(uint16_t listId, NodeId nodeId, EndpointId endpointId);

    CHIP_ERROR
    AddACLToNode(NodeId nodeId,
                 const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::DecodableType & aclEntry);
    CHIP_ERROR RemoveACLFromNode(uint16_t listId, NodeId nodeId);

    CHIP_ERROR TestAddNodeKeySetEntry(GroupId groupId, uint16_t groupKeySetId, NodeId nodeId);
    CHIP_ERROR TestAddEndpointEntry(EndpointId endpointId, NodeId nodeId, CharSpan friendlyName);

    CHIP_ERROR ForceAddNodeKeySetEntry(uint16_t groupKeySetId, NodeId nodeId);

    const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type> & GetGroupKeySetList()
    {
        return mGroupKeySetList;
    }

    /**
     * Calls `fn` for each entry of the node list. The entry passed to `fn` is valid only
     * during the call. Iteration stops at the first error returned by `fn`, and that error is returned.
     *
     * `fn` must not modify the node list during the call (remove or add nodes).
     */
    CHIP_ERROR ForEachNodeEntry(const std::function<CHIP_ERROR(const GenericDatastoreNodeInformationEntry &)> & fn);

    /**
     * Copies the node list entry of `nodeId` into `entry`.
     */
    CHIP_ERROR GetNodeEntry(NodeId nodeId, GenericDatastoreNodeInformationEntry & entry);

    CHIP_ERROR GetNodeCount(size_t & count);

    const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type> &
    GetAdminEntries()
    {
        return mAdminEntries;
    }

    /**
     * Used to notify of changes in the node list and more TODO.
     */
    /**
     * Callbacks must not add or remove listeners: the datastore follows the list while it notifies.
     */
    class Listener
    {
    public:
        virtual ~Listener() = default;

        /**
         * Notifies of a change in the node list.
         */
        virtual void MarkNodeListChanged() = 0;

        /**
         * Notifies that `list` is at its limit, so a command failed with RESOURCE_EXHAUSTED or RefreshNode could not add an
         * entry. The cluster requires the user to be told, so that entries can be freed.
         */
        virtual void OnStorageLimitReached(DatastoreList list) {}

    private:
        Listener * mNext = nullptr;

        friend class JointFabricDatastore;
    };

    /**
     * Add a listener to be notified of changes in the Joint Fabric Datastore.
     *
     * @param [in] listener  The listener to add.
     */
    void AddListener(Listener & listener);

    /**
     * Remove a listener from being notified of changes in the Joint Fabric Datastore.
     *
     * @param [in] listener  The listener to remove.
     */
    void RemoveListener(Listener & listener);

    CHIP_ERROR SetDelegate(Delegate * delegate)
    {
        VerifyOrReturnError(delegate != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
        mDelegate = delegate;

        return CHIP_NO_ERROR;
    }

private:
    // Epoch keys are raw group-key secret material. Hold them in a self-zeroizing buffer so they are
    // wiped on every deallocation path (per-record erase, overwrite, and whole-map/object destruction),
    // not just the explicit removal helpers.
    using EpochKeyStorage = Crypto::SensitiveDataBuffer<Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES>;

    struct GroupKeySetStorage
    {
        EpochKeyStorage epochKey0;
        EpochKeyStorage epochKey1;
        EpochKeyStorage epochKey2;
    };

    struct GroupInformationStorage
    {
        // Friendly names are surfaced as CharSpan and may come from non-null-terminated buffers.
        // Keep raw owned bytes in vector<char> to preserve exact length semantics for Span use.
        std::vector<char> friendlyName;
    };

    struct AdminEntryStorage
    {
        // Friendly names are stored as owned raw bytes for CharSpan (not C-string) semantics.
        std::vector<char> friendlyName;
        // ICAC DER is sensitive credential material; hold it in a self-zeroizing buffer (see EpochKeyStorage).
        Crypto::SensitiveDataBuffer<Credentials::kMaxDERCertLength> icac;
    };

    static constexpr size_t kMaxFriendlyNameSize = 32;

    uint8_t mAnchorRootCA[Credentials::kMaxDERCertLength] = { 0 };
    size_t mAnchorRootCALength                            = 0;
    char mFriendlyNameBuffer[kMaxFriendlyNameSize]        = { 0 };
    size_t mFriendlyNameBufferLength                      = 0;
    NodeId mAnchorNodeId                                  = kUndefinedNodeId;
    VendorId mAnchorVendorId                              = VendorId::NotSpecified;
    FabricIndex mAnchorFabricIndex                        = kUndefinedFabricIndex;
    Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type mDatastoreStatusEntry;
    PersistentStorageDelegate * mStorageDelegate = nullptr;
    // The ListID given to the next ACL or binding entry. It is persisted so that a removed entry's ListID is not given again
    // until the IDs wrap (see FindFreeListId). It starts at 1, so that no assigned ListID matches an entry whose ListID was
    // left at its default of 0.
    static constexpr uint16_t kFirstListId = 1;
    uint16_t mNextListId                   = kFirstListId;

    // Records for the persisted state other than the node list, defined in JointFabricDatastore.cpp. Each change is
    // saved before it is applied in memory, so a storage failure leaves both unchanged.
    struct AnchorRecord;
    struct AdminListRecord;
    struct KeySetListRecord;
    struct AdminEntryRecord;
    struct KeySetEntryRecord;

    AnchorRecord CurrentAnchorRecord() const;
    CHIP_ERROR SaveAnchorRecord(const AnchorRecord & record);
    CHIP_ERROR LoadAnchorRecord();
    CHIP_ERROR LoadAdminEntries();
    CHIP_ERROR LoadGroupKeySets();
    CHIP_ERROR
    SaveAdminEntry(const Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type & entry);
    CHIP_ERROR SaveGroupKeySet(const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet);

    /**
     * The lists that PersistLists stores. Each list is stored as one record per node, which holds the node's entries of the
     * list and, for ACLs and bindings, the node's tombstones. A change to a node's entries rewrites only that node's record,
     * in one write, so moving an entry to or from a tombstone is never half done.
     *
     * The entries change in many places, including sync completions, so instead of saving each change, PersistLists writes
     * every record whose encoding differs from the stored one. Public methods that change these lists, sync completions and
     * refresh completions call it. A failed write is logged and retried by the next call.
     */
    enum class StoredList : uint8_t
    {
        kAcl,
        kBinding,
        kEndpoint,
        kCount,
    };
    static constexpr const char * kStoredListNames[] = { "ac", "bd", "ep" };
    static_assert(sizeof(kStoredListNames) / sizeof(kStoredListNames[0]) == static_cast<size_t>(StoredList::kCount));
    // Largest stored record of one node. A record that doesn't fit isn't stored.
    static constexpr size_t kMaxStoredRecordSize = 16384;

    struct StoredListState
    {
        // A hash of each stored record, by node. 0 means the record may be stored but its contents are unknown.
        std::unordered_map<NodeId, uint64_t> hashes;
    };
    std::array<StoredListState, static_cast<size_t>(StoredList::kCount)> mStoredLists;

    // Calls PersistLists when the outermost instance is destroyed.
    class PersistListsOnExit
    {
    public:
        explicit PersistListsOnExit(JointFabricDatastore & datastore) : mDatastore(datastore) { ++mDatastore.mPersistListsDepth; }
        ~PersistListsOnExit()
        {
            if (--mDatastore.mPersistListsDepth == 0)
            {
                // PersistLists logs its failures, and a later change stores the records again.
                RETURN_SAFELY_IGNORED mDatastore.PersistLists();
            }
        }

    private:
        JointFabricDatastore & mDatastore;
    };
    unsigned mPersistListsDepth = 0;

    // Stores the changed node records. Each failure is logged, and the first one is returned.
    CHIP_ERROR PersistLists();
    CHIP_ERROR LoadLists();
    template <typename Entry, typename Tombstone, typename EncodeEntry, typename EncodeTombstone>
    CHIP_ERROR FlushList(StoredList list, const std::vector<Entry> & entries, const std::vector<Tombstone> * tombstones,
                         EncodeEntry && encodeEntry, EncodeTombstone && encodeTombstone);
    template <typename Entry, typename Tombstone, typename DecodeEntry, typename DecodeTombstone>
    CHIP_ERROR LoadList(StoredList list, NodeId nodeId, std::vector<Entry> & entries, std::vector<Tombstone> * tombstones,
                        DecodeEntry && decodeEntry, DecodeTombstone && decodeTombstone);

    static constexpr size_t kNodeListTlvSize = TLV::EstimateStructOverhead(sizeof(NodeId));

    static constexpr size_t kMaxNodeEntryTlvSize = TLV::EstimateStructOverhead(
        TLV::EstimateStructOverhead(sizeof(NodeId), kMaxFriendlyNameSize,
                                    TLV::EstimateStructOverhead(sizeof(uint8_t) /*state*/, sizeof(uint32_t) /*updateTimestamp*/,
                                                                sizeof(uint8_t) /*failureCode*/)),
        sizeof(NodeId) /*next*/);

    static_assert(kMaxNodeEntryTlvSize <= UINT16_MAX, "Node entry TLV does not fit in a single storage value");

    /**
     * The node list is a linked list in storage. The NodeListRecord holds the ID of the first node. Each NodeEntryRecord,
     * stored under its node ID, holds the node's entry and the ID of the next node. Nodes are appended at the end.
     */
    struct NodeListRecord : public PersistableData<kNodeListTlvSize>
    {
        static constexpr TLV::Tag TagFirstEntry() { return TLV::ContextTag(1); }

        NodeId firstEntry = kUndefinedNodeId;

        CHIP_ERROR UpdateKey(StorageKeyName & key) const override
        {
            key = DefaultStorageKeyAllocator::JointFabricDatastoreNodeList();
            return CHIP_NO_ERROR;
        }

        void Clear() override { firstEntry = kUndefinedNodeId; }

        CHIP_ERROR Serialize(TLV::TLVWriter & writer) const override
        {
            TLV::TLVType container;
            ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, container));
            ReturnErrorOnFailure(writer.Put(TagFirstEntry(), firstEntry));
            return writer.EndContainer(container);
        }

        CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
        {
            ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
            TLV::TLVType container;
            ReturnErrorOnFailure(reader.EnterContainer(container));
            ReturnErrorOnFailure(reader.Next(TagFirstEntry()));
            ReturnErrorOnFailure(reader.Get(firstEntry));
            return reader.ExitContainer(container);
        }
    };

    struct NodeEntryRecord : public PersistableData<kMaxNodeEntryTlvSize>
    {
        static constexpr TLV::Tag TagEntry() { return TLV::ContextTag(1); }
        static constexpr TLV::Tag TagNext() { return TLV::ContextTag(2); }

        explicit NodeEntryRecord(NodeId nodeId = kUndefinedNodeId) { entry.nodeID = nodeId; }

        GenericDatastoreNodeInformationEntry entry;
        NodeId next = kUndefinedNodeId;

        CHIP_ERROR UpdateKey(StorageKeyName & key) const override
        {
            VerifyOrReturnError(entry.nodeID != kUndefinedNodeId, CHIP_ERROR_INVALID_ARGUMENT);
            key = DefaultStorageKeyAllocator::JointFabricDatastoreNodeEntry(entry.nodeID);
            return CHIP_NO_ERROR;
        }

        void Clear() override
        {
            entry.commissioningStatusEntry = {};
            entry.Set(NullOptional);
            next = kUndefinedNodeId;
        }

        CHIP_ERROR Serialize(TLV::TLVWriter & writer) const override
        {
            TLV::TLVType container;
            ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, container));
            ReturnErrorOnFailure(entry.Encode(writer, TagEntry()));
            ReturnErrorOnFailure(writer.Put(TagNext(), next));
            return writer.EndContainer(container);
        }

        CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
        {
            ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
            TLV::TLVType container;
            ReturnErrorOnFailure(reader.EnterContainer(container));

            ReturnErrorOnFailure(reader.Next(TagEntry()));
            Clusters::JointFabricDatastore::Structs::DatastoreNodeInformationEntryStruct::Type decoded;
            ReturnErrorOnFailure(decoded.Decode(reader));
            VerifyOrReturnError(decoded.nodeID == entry.nodeID, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
            entry.Set(MakeOptional(decoded.friendlyName));
            entry.commissioningStatusEntry = decoded.commissioningStatusEntry;

            ReturnErrorOnFailure(reader.Next(TagNext()));
            ReturnErrorOnFailure(reader.Get(next));
            return reader.ExitContainer(container);
        }
    };

    CHIP_ERROR LoadNodeList(NodeListRecord & list);

    // Loads each entry of the list starting at `firstEntry` into `record` and calls `fn(record)`, which returns a Loop.
    template <typename F>
    CHIP_ERROR WalkNodeList(NodeId firstEntry, NodeEntryRecord & record, F && fn);

    CHIP_ERROR FindNodeEntry(const NodeListRecord & list, NodeId nodeId, NodeEntryRecord & record, NodeId & prevId);
    CHIP_ERROR FindNodeEntry(NodeId nodeId, NodeEntryRecord & record);

    void NotifyNodeListChanged();

    // Removes the endpoint, binding and ACL entries and tombstones of `nodeId`, and its queued syncs.
    void RemoveNodeEntries(NodeId nodeId);

    // Defined here because ClearAllRecords calls it: Server.h reaches ClearAllRecords through OnFabricRemoved in builds
    // that define CHIP_DEVICE_CONFIG_ENABLE_JOINT_FABRIC but don't link JointFabricDatastore.cpp.
    void DeleteStoredNodeList()
    {
        VerifyOrReturn(mStorageDelegate != nullptr);

        NodeListRecord list;
        VerifyOrReturn(list.Load(mStorageDelegate) == CHIP_NO_ERROR);
        // The list is deleted first, so that an interrupted clear leaves unreachable entries and no dangling link.
        CHIP_ERROR err = list.Delete(mStorageDelegate);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "Failed to delete the node list: %" CHIP_ERROR_FORMAT, err.Format());
            return;
        }

        NodeEntryRecord record(list.firstEntry);
        for (size_t i = 0; i < kMaxStoredNodeListLength && record.entry.nodeID != kUndefinedNodeId; ++i)
        {
            VerifyOrReturn(record.Load(mStorageDelegate) == CHIP_NO_ERROR);
            err = record.Delete(mStorageDelegate);
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(JointFabric, "Failed to delete node entry 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                             ChipLogValueX64(record.entry.nodeID), err.Format());
            }
            record.entry.nodeID = record.next;
        }
    }

    // Uses the in-memory lists, which match storage after Init, to find the keys. Defined here for the same reason as
    // DeleteStoredNodeList.
    void DeleteStoredRecords()
    {
        VerifyOrReturn(mStorageDelegate != nullptr);

        // A list is deleted before its entries, and its entries only once it is gone, so that no stored list names a
        // missing entry.
        DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreAnchor());
        if (DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreAdminList()))
        {
            for (const auto & entry : mAdminEntries)
            {
                DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(entry.nodeID));
            }
        }
        if (DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreKeySetList()))
        {
            for (const auto & entry : mGroupKeySetList)
            {
                DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreKeySetEntry(entry.groupKeySetID));
            }
        }
        for (size_t list = 0; list < mStoredLists.size(); ++list)
        {
            for (const auto & [nodeId, hash] : mStoredLists[list].hashes)
            {
                DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord(kStoredListNames[list], nodeId));
            }
            mStoredLists[list] = StoredListState{};
        }
    }

    // Returns true if the key is gone.
    bool DeleteStoredKey(const StorageKeyName & key)
    {
        CHIP_ERROR err = mStorageDelegate->SyncDeleteKeyValue(key.KeyName());
        if (err != CHIP_NO_ERROR && err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
        {
            ChipLogError(JointFabric, "Failed to delete %s: %" CHIP_ERROR_FORMAT, key.KeyName(), err.Format());
            return false;
        }
        return true;
    }

    /**
     * Clears all stored records and resets anchor identity. Used by OnFabricRemoved() when the joint fabric is removed.
     * Self-zeroizing buffers wipe their secrets as the containers are cleared.
     */
    void ClearAllRecords()
    {
        DeleteStoredRecords();
        ClearMemory();
        DeleteStoredNodeList();
    }

    // Clears the in-memory state without touching storage.
    void ClearMemory()
    {
        // Erasing the secret-bearing maps destroys the self-zeroizing EpochKeyStorage / ICAC buffers,
        // wiping their contents.
        mGroupKeySetStorage.clear();
        mAdminEntryStorage.clear();
        mGroupInformationStorage.clear();
        mEndpointFriendlyNameStorage.clear();

        mGroupKeySetList.clear();
        mAdminEntries.clear();
        mGroupInformationEntries.clear();
        mEndpointGroupIDEntries.clear();
        mEndpointBindingEntries.clear();
        mNodeKeySetEntries.clear();
        mACLEntries.clear();
        mEndpointEntries.clear();
        mStoredLists = {};
        // Operations in flight complete later; their completions find a new generation and return. Queued ones
        // never start.
        ++mSyncGeneration;
        ResetRefreshState();
        mNodeSyncQueues.clear();
        mAclTombstones.clear();
        mBindingTombstones.clear();
        mEndpointGroupTombstones.clear();
        mNodeKeySetTombstones.clear();

        // Reset anchor identity: with the joint fabric gone, the datastore no longer describes a fabric.
        memset(mAnchorRootCA, 0, sizeof(mAnchorRootCA));
        mAnchorRootCALength       = 0;
        mFriendlyNameBuffer[0]    = '\0';
        mFriendlyNameBufferLength = 0;
        mAnchorNodeId             = kUndefinedNodeId;
        mAnchorVendorId           = VendorId::NotSpecified;
        mAnchorFabricIndex        = kUndefinedFabricIndex;
        mDatastoreStatusEntry     = Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type{};
        mNextListId               = kFirstListId;
    }

    // Not persisted yet: mGroupInformationEntries, mEndpointGroupIDEntries, mNodeKeySetEntries and their tombstones.
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type> mGroupKeySetList;
    std::unordered_map<uint16_t, GroupKeySetStorage> mGroupKeySetStorage;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type> mAdminEntries;
    std::unordered_map<NodeId, AdminEntryStorage> mAdminEntryStorage;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type> mGroupInformationEntries;
    std::unordered_map<GroupId, GroupInformationStorage> mGroupInformationStorage;
    std::vector<datastore::EndpointGroupIDEntryStruct> mEndpointGroupIDEntries;
    std::vector<datastore::EndpointBindingEntryStruct> mEndpointBindingEntries;
    std::vector<datastore::NodeKeySetEntryStruct> mNodeKeySetEntries;
    struct NodeSyncQueue
    {
        bool inFlight = false;
        std::deque<std::function<CHIP_ERROR()>> waiting;
    };
    // Present only for nodes with an operation in flight.
    std::map<NodeId, NodeSyncQueue> mNodeSyncQueues;

    // Values whose removal failed with an unrecoverable status. RefreshNode drops such an entry, as the
    // specification requires, and would then adopt the node's copy as a new entry. A tombstoned value that
    // a later refresh finds on the node is added back as DeletePending and removed instead. A tombstone is
    // dropped when the node no longer holds its value, or when an add for the same value cancels it.
    struct AclTombstone
    {
        NodeId nodeID = kUndefinedNodeId;
        datastore::AccessControlEntryStruct value;
        std::optional<datastore::AccessControlEntryStruct> supersededValue;
    };
    std::vector<AclTombstone> mAclTombstones;
    // Generated types without span members, so they can be stored directly.
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> mBindingTombstones;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointGroupIDEntryStruct::Type> mEndpointGroupTombstones;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreNodeKeySetEntryStruct::Type> mNodeKeySetTombstones;

    std::vector<std::pair<NodeId, uint16_t>> mRefreshingNodeKeySetDeletions;
    size_t mRefreshingNodeKeySetDeletionIndex = 0;
    std::vector<datastore::ACLEntryStruct> mACLEntries;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type> mEndpointEntries;
    std::map<std::pair<NodeId, EndpointId>, std::vector<char>> mEndpointFriendlyNameStorage;

    Listener * mListeners = nullptr;

    friend class chip::JFAManagerBase;

    CHIP_ERROR
    ForceAddGroup(const Clusters::JointFabricDatastore::Commands::AddGroup::DecodableType & commandData);

    // Marks the node entries of `groupKeySetId` Pending and syncs the stored key set to their nodes.
    CHIP_ERROR UpdateNodeKeySetList(uint16_t groupKeySetId);
    CHIP_ERROR RemoveKeySet(uint16_t groupKeySetId);

    CHIP_ERROR IsGroupIDInDatastore(GroupId groupId, size_t & index);
    CHIP_ERROR IsNodeIdInNodeInformationEntries(NodeId nodeId);
    CHIP_ERROR IsNodeIdAndEndpointInEndpointInformationEntries(NodeId nodeId, EndpointId endpointId, size_t & index);

    // `reserved` holds IDs assigned to entries not yet in the lists.
    CHIP_ERROR GenerateAndAssignAUniqueListID(uint16_t & listId, Span<const uint16_t> reserved = {});
    bool BindingMatches(const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding1,
                        const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding2);

    /**
     * Marks `entry` DeletePending and records that it is being removed from its node. A failed sync
     * leaves the entry CommitFailed, which does not say whether an add or a removal failed, and
     * RefreshNode re-writes recoverable CommitFailed entries. The recorded intent makes RefreshNode
     * retry the removal instead. Any add for the same entry clears it.
     */
    template <typename T>
    static void MarkRemovalRequested(T & entry)
    {
        entry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending;
        entry.pendingRemoval    = true;
    }

    // Adding an entry that is being removed cancels the removal: the entry is added again.
    //
    // The sync revision changes, so that an add in flight from before the removal was requested does not commit the
    // entry. Updates made while the entry was being removed were not synced to it (UpdateKeySet and UpdateGroup skip
    // such entries), so the node may hold an older value than the entry. ACL entries have no sync revision: their syncs
    // compare the value sent with the entry's value, which UpdateGroup does not change while the entry is being removed.
    template <typename T>
    static void CancelRemoval(T & entry)
    {
        entry.pendingRemoval          = false;
        entry.statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
        entry.statusEntry.failureCode = 0;
        if constexpr (!std::is_same_v<T, datastore::ACLEntryStruct>)
        {
            ++entry.syncRevision;
        }
    }

    // True if `entry` is DeletePending or has recorded removal intent.
    template <typename T>
    static bool HasRemovalIntent(const T & entry)
    {
        return entry.statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending ||
            entry.pendingRemoval;
    }

    // Called when the refresh triage drops an entry with an unrecoverable failure. If the entry was being
    // removed, records a tombstone for its value.
    void RecordTombstoneIfRemoving(const datastore::ACLEntryStruct & entry);
    void RecordTombstoneIfRemoving(const datastore::EndpointBindingEntryStruct & entry);
    void RecordTombstoneIfRemoving(const datastore::EndpointGroupIDEntryStruct & entry);
    void RecordTombstoneIfRemoving(const datastore::NodeKeySetEntryStruct & entry);

    // True if `tombstone` is for `value` on `nodeId`, as its value or as the value it superseded.
    static bool AclTombstoneMatches(const AclTombstone & tombstone, NodeId nodeId,
                                    const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type & value);

    // True if `entry` was in the active refresh's ACL or binding write.
    bool InRefreshWrite(const datastore::ACLEntryStruct & entry) const;
    bool InRefreshWrite(const datastore::EndpointBindingEntryStruct & entry) const;

    // The sync of `entry` alone, through StartAclEntrySync or StartBindingEntrySync, to start or queue with
    // RunOrQueueNodeSync. It captures only the entry's key, which it looks the entry up by when it starts.
    std::function<CHIP_ERROR()> EntrySyncStart(const datastore::ACLEntryStruct & entry);
    std::function<CHIP_ERROR()> EntrySyncStart(const datastore::EndpointBindingEntryStruct & entry);

    // Records a failed refresh write on `nodeId`'s entries that were in the write and not Committed, and
    // on its entries being removed, which keep their removal intent. An unrecoverable status is recorded only
    // on the write's single entry that was not Committed. Otherwise it is recorded as FAILURE, and each such
    // entry is synced on its own once the refresh ends.
    template <typename Entry>
    void MarkRefreshWriteFailed(std::vector<Entry> & entries, NodeId nodeId, CHIP_ERROR err);

    /**
     * The datastore runs at most one single-entry sync per node at a time. Single-entry ACL and binding syncs read the
     * node's whole list, edit it and write it back, and an add and a removal of the same group or key set must reach
     * the node in order. RefreshNode, whose own syncs do not queue, holds the node's slot until it finishes.
     *
     * Starts `start` now if `nodeId` has nothing in flight and returns its result; otherwise queues it and returns
     * CHIP_NO_ERROR, or BUSY if kMaxQueuedNodeSyncs operations already wait. `start` must end in exactly one
     * FinishNodeSync(nodeId), synchronously or from a completion.
     *
     * Commands check HasNodeSyncCapacity before changing any entry, so that a BUSY rejection leaves the datastore
     * unchanged and the commissioner's retry repeats the whole command.
     */
    CHIP_ERROR RunOrQueueNodeSync(NodeId nodeId, std::function<CHIP_ERROR()> start);
    void FinishNodeSync(NodeId nodeId);
    bool IsNodeSyncIdle(NodeId nodeId) const;
    bool HasNodeSyncCapacity(NodeId nodeId, size_t count = 1) const;
    bool HasNodeSyncCapacity(const std::map<NodeId, size_t> & countsPerNode) const;

    // Queued operations. Each looks its entry up by key when it starts, and syncs a removal if the entry is being
    // removed, or an add of its current value if it is not Committed. Each ends with FinishNodeSync(nodeId).
    CHIP_ERROR StartAclEntrySync(NodeId nodeId, uint16_t listId);
    CHIP_ERROR StartBindingEntrySync(NodeId nodeId, EndpointId endpointId, uint16_t listId);
    // An add is not synced while the entry for `requiredKeySetId` on the node is CommitFailed.
    CHIP_ERROR StartEndpointGroupEntrySync(NodeId nodeId, EndpointId endpointId, GroupId groupId,
                                           std::optional<uint16_t> requiredKeySetId);
    CHIP_ERROR StartNodeKeySetEntrySync(NodeId nodeId, uint16_t groupKeySetId);
    template <typename Wire, typename Entry, typename Match>
    CHIP_ERROR StartEntrySync(std::vector<Entry> & entries, NodeId nodeId, Match match);

    // Records that a stage of `nodeId`'s refresh failed, if that refresh is still active.
    void MarkRefreshFailed(NodeId nodeId, CHIP_ERROR err);

    // Ends the active refresh, if any, and resets all refresh state. The only place a refresh ends.
    void FinishRefresh(CHIP_ERROR err);

    // Defined here because ClearAllRecords calls it: Server.h reaches ClearAllRecords through OnFabricRemoved in builds
    // that define CHIP_DEVICE_CONFIG_ENABLE_JOINT_FABRIC but don't link JointFabricDatastore.cpp.
    void ResetRefreshState()
    {
        mRefreshingNodeId        = kUndefinedNodeId;
        mRefreshState            = kIdle;
        mRefreshingEndpointIndex = 0;
        mRefreshHadFailure       = false;
        mRefreshBindingsUnknown  = false;
        mRefreshingEndpointsList.clear();
        mRefreshingBindingEntries.clear();
        mRefreshingACLEntries.clear();
        mRefreshingGroupKeySetIDs.clear();
        mRefreshingNodeKeySetDeletions.clear();
        mRefreshingNodeKeySetDeletionIndex = 0;
    }

    // The result views the subject and target storage of `entry`, so it is valid only while `entry` is
    // unchanged.
    Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type
    EncodeAclEntryForSync(const datastore::ACLEntryStruct & entry) const;

    // Queues a sync of `groupKeySetId`'s entry on each of `nodeIds`, and returns the first error.
    CHIP_ERROR QueueNodeKeySetSyncs(const std::vector<NodeId> & nodeIds, uint16_t groupKeySetId);
    // Nodes with an endpoint in `groupId`.
    std::unordered_set<NodeId> NodesInGroup(GroupId groupId) const;
    // True if NodeKeySetList has room for an entry of `groupKeySetId` for each node in the group that lacks one.
    bool HasNodeKeySetRoom(GroupId groupId, uint16_t groupKeySetId) const;
    // Erases one of the refreshing node's entries whose sync failed for good, recording a tombstone if it was being
    // removed. Returns false if there is none. The refresh triage drops these entries anyway, so a refresh that needs
    // room in a full list drops one early.
    template <typename Entries>
    bool DropUnrecoverableEntry(Entries & entries);
    // Logs and notifies the listeners that `list` is full.
    void NotifyStorageLimitReached(DatastoreList list);
    // Calls NotifyStorageLimitReached, then returns RESOURCE_EXHAUSTED.
    CHIP_ERROR StorageLimitReached(DatastoreList list);
    CHIP_ERROR AddNodeKeySetEntry(GroupId groupId, uint16_t groupKeySetId);
    CHIP_ERROR RemoveNodeKeySetEntry(GroupId groupId, uint16_t groupKeySetId);

    CHIP_ERROR
    CopyGroupKeySetWithOwnedSpans(const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & source,
                                  Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & destination);
    void RemoveGroupKeySetStorage(uint16_t groupKeySetId);

    void SetGroupInformationFriendlyNameWithOwnedStorage(
        GroupId groupId, const CharSpan & friendlyName,
        Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type & destination);
    void RemoveGroupInformationStorage(GroupId groupId);

    CHIP_ERROR SetAdminEntryWithOwnedStorage(
        NodeId nodeId, const CharSpan & friendlyName, const ByteSpan & icac,
        Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type & destination);
    void RemoveAdminEntryStorage(NodeId nodeId);

    void SetEndpointFriendlyNameWithOwnedStorage(
        NodeId nodeId, EndpointId endpointId, const CharSpan & friendlyName,
        Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type & destination);
    void RemoveEndpointFriendlyNameStorage(NodeId nodeId, EndpointId endpointId);

    // Helper methods for copying optional ByteSpan and simple nullable values
    void CopyByteSpanWithOwnedStorage(const DataModel::Nullable<ByteSpan> & source, EpochKeyStorage & storage,
                                      DataModel::Nullable<ByteSpan> & destination);

    Delegate * mDelegate = nullptr;

    // Changed by ClearAllRecords. Refresh and queued-sync completions capture it when their operation starts, and
    // return without touching the datastore if it has changed since.
    uint32_t mSyncGeneration = 0;

    NodeId mRefreshingNodeId        = kUndefinedNodeId;
    RefreshState mRefreshState      = kIdle;
    size_t mRefreshingEndpointIndex = 0;
    // Set when a stage of the active refresh fails without ending it; the node is then not marked Committed.
    bool mRefreshHadFailure = false;
    // Set when a binding fetch of the active refresh fails. The node's Binding list is then not written, because the
    // write replaces the whole list and would remove bindings the Datastore doesn't know about.
    bool mRefreshBindingsUnknown = false;

    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type> mRefreshingEndpointsList;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> mRefreshingBindingEntries;
    std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type> mRefreshingACLEntries;
    std::vector<uint16_t> mRefreshingGroupKeySetIDs;
};

} // namespace app
} // namespace chip
