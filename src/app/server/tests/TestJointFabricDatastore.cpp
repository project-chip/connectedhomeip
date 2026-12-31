#include "app/server/JointFabricDatastore.h"

#include <lib/core/CASEAuthTag.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <protocols/interaction_model/StatusCode.h>
#include <pw_unit_test/framework.h>
#include <set>

#include <array>
#include <map>
#include <optional>

using namespace chip;
using namespace chip::app;

namespace {

// The datastore stores node records through Platform::MemoryAlloc, so these suites initialize Platform memory.
class PlatformMemoryTest : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }
};
class JointFabricDatastoreTest : public PlatformMemoryTest
{
};
class JointFabricDatastorePersistenceTest : public PlatformMemoryTest
{
};

namespace JointFabricCluster   = chip::app::Clusters::JointFabricDatastore;
using GroupKeySetType          = JointFabricCluster::Structs::DatastoreGroupKeySetStruct::Type;
using AdminEntryType           = JointFabricCluster::Structs::DatastoreAdministratorInformationEntryStruct::Type;
using EndpointEntryType        = JointFabricCluster::Structs::DatastoreEndpointEntryStruct::Type;
using EndpointGroupIdEntryType = JointFabricCluster::Structs::DatastoreEndpointGroupIDEntryStruct::Type;
using NodeKeySetEntryType      = JointFabricCluster::Structs::DatastoreNodeKeySetEntryStruct::Type;
using GroupInfoEntryType       = JointFabricCluster::Structs::DatastoreGroupInformationEntryStruct::Type;
using BindingEntryType         = JointFabricCluster::Structs::DatastoreEndpointBindingEntryStruct::Type;
using ACLEntryType             = JointFabricCluster::Structs::DatastoreACLEntryStruct::Type;
using AclType                  = JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::Type;
using TargetType               = JointFabricCluster::Structs::DatastoreAccessControlTargetStruct::Type;
using Privilege                = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum;
using AuthMode                 = JointFabricCluster::DatastoreAccessControlEntryAuthModeEnum;
using State                    = JointFabricCluster::DatastoreStateEnum;

// Nodes accept only epoch keys of exactly 16 bytes.
using EpochKey                = std::array<uint8_t, 16>;
constexpr EpochKey kEpochKeyA = { 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF };
constexpr EpochKey kEpochKeyB = { 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF };
constexpr EpochKey kEpochKeyC = { 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF };

void SeedAcl(JointFabricDatastore & store, NodeId nodeId, uint16_t listId, Privilege privilege, AuthMode authMode,
             std::vector<uint64_t> subjects, State state)
{
    datastore::ACLEntryStruct entry;
    entry.nodeID             = nodeId;
    entry.listID             = listId;
    entry.ACLEntry.privilege = privilege;
    entry.ACLEntry.authMode  = authMode;
    entry.ACLEntry.subjects  = std::move(subjects);
    entry.statusEntry.state  = state;
    store.GetNodeACLList().push_back(std::move(entry));
}

void SeedNodeKeySet(JointFabricDatastore & store, NodeId nodeId, uint16_t groupKeySetId, State state, uint8_t failureCode = 0)
{
    datastore::NodeKeySetEntryStruct entry;
    entry.nodeID                  = nodeId;
    entry.groupKeySetID           = groupKeySetId;
    entry.statusEntry.state       = state;
    entry.statusEntry.failureCode = failureCode;
    store.GetNodeKeySetList().push_back(entry);
}

const datastore::ACLEntryStruct * FindAcl(JointFabricDatastore & store, NodeId nodeId, uint16_t listId)
{
    for (const auto & entry : store.GetNodeACLList())
    {
        if (entry.nodeID == nodeId && entry.listID == listId)
        {
            return &entry;
        }
    }
    return nullptr;
}

const datastore::NodeKeySetEntryStruct * FindNodeKeySet(JointFabricDatastore & store, NodeId nodeId, uint16_t groupKeySetId)
{
    for (const auto & entry : store.GetNodeKeySetList())
    {
        if (entry.nodeID == nodeId && entry.groupKeySetID == groupKeySetId)
        {
            return &entry;
        }
    }
    return nullptr;
}

// Deep copy, so a recorded payload stays valid after the datastore mutates.
datastore::AccessControlEntryStruct ToOwned(const JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::Type & source)
{
    datastore::AccessControlEntryStruct owned;
    owned.privilege = source.privilege;
    owned.authMode  = source.authMode;
    if (!source.subjects.IsNull())
    {
        owned.subjects.assign(source.subjects.Value().begin(), source.subjects.Value().end());
    }
    if (!source.targets.IsNull())
    {
        owned.targets.assign(source.targets.Value().begin(), source.targets.Value().end());
    }
    return owned;
}

// A key set sent to a node. Its keys are copied: the sent spans view the datastore's storage.
struct SentKeySet
{
    NodeId nodeId          = kUndefinedNodeId;
    uint16_t groupKeySetID = 0;
    std::array<DataModel::Nullable<std::vector<uint8_t>>, 3> epochKeys;
    std::array<DataModel::Nullable<uint64_t>, 3> epochStartTimes;
};

SentKeySet ToOwned(NodeId nodeId, const GroupKeySetType & source)
{
    SentKeySet owned;
    owned.nodeId          = nodeId;
    owned.groupKeySetID   = source.groupKeySetID;
    owned.epochStartTimes = { source.epochStartTime0, source.epochStartTime1, source.epochStartTime2 };

    const DataModel::Nullable<ByteSpan> * keys[] = { &source.epochKey0, &source.epochKey1, &source.epochKey2 };
    for (size_t epoch = 0; epoch < owned.epochKeys.size(); ++epoch)
    {
        if (!keys[epoch]->IsNull())
        {
            owned.epochKeys[epoch].SetNonNull(keys[epoch]->Value().begin(), keys[epoch]->Value().end());
        }
    }
    return owned;
}

std::vector<uint8_t> KeyBytes(const EpochKey & key)
{
    return std::vector<uint8_t>(key.begin(), key.end());
}

void ExpectCharSpanEquals(const CharSpan & actual, const char * expected)
{
    EXPECT_TRUE(actual.data_equal(CharSpan::fromCharString(expected)));
}

void ExpectByteSpanEquals(const ByteSpan & actual, const ByteSpan & expected)
{
    EXPECT_TRUE(actual.data_equal(expected));
}

void ExpectNullableByteSpanEquals(const DataModel::Nullable<ByteSpan> & actual, const ByteSpan & expected)
{
    ASSERT_FALSE(actual.IsNull());
    ExpectByteSpanEquals(actual.Value(), expected);
}

class DummyListener : public JointFabricDatastore::Listener
{
public:
    void MarkNodeListChanged() override { mNotified = true; }
    void OnStorageLimitReached(JointFabricDatastore::DatastoreList list) override { mFullLists.push_back(list); }
    void Reset() { mNotified = false; }

    bool mNotified = false;
    std::vector<JointFabricDatastore::DatastoreList> mFullLists;
};

// The node list is kept only in storage, so node APIs need Init first.
class StoredDatastore : public JointFabricDatastore
{
public:
    StoredDatastore() { VerifyOrDie(Init(&mStorage) == CHIP_NO_ERROR); }

    chip::TestPersistentStorageDelegate mStorage;
};

std::vector<GenericDatastoreNodeInformationEntry> NodeEntries(JointFabricDatastore & store)
{
    std::vector<GenericDatastoreNodeInformationEntry> entries;
    EXPECT_EQ(store.ForEachNodeEntry([&entries](const GenericDatastoreNodeInformationEntry & entry) {
        entries.push_back(entry);
        return CHIP_NO_ERROR;
    }),
              CHIP_NO_ERROR);
    return entries;
}

std::vector<NodeId> NodeIds(JointFabricDatastore & store)
{
    std::vector<NodeId> ids;
    for (const auto & entry : NodeEntries(store))
    {
        ids.push_back(entry.nodeID);
    }
    return ids;
}

size_t NodeCount(JointFabricDatastore & store)
{
    size_t count = 0;
    EXPECT_EQ(store.GetNodeCount(count), CHIP_NO_ERROR);
    return count;
}

// kUnknownEnumValue if the node is not in the list.
State NodeState(JointFabricDatastore & store, NodeId nodeId)
{
    GenericDatastoreNodeInformationEntry entry;
    if (store.GetNodeEntry(nodeId, entry) != CHIP_NO_ERROR)
    {
        return State::kUnknownEnumValue;
    }
    return entry.commissioningStatusEntry.state;
}

std::string NodeEntryKey(NodeId nodeId)
{
    return DefaultStorageKeyAllocator::JointFabricDatastoreNodeEntry(nodeId).KeyName();
}

std::string NodeListKey()
{
    return DefaultStorageKeyAllocator::JointFabricDatastoreNodeList().KeyName();
}

enum class SyncKind : uint8_t
{
    kEndpointGroup,
    kNodeKeySet,
    kBinding,
    kBindingList,
    kAcl,
    kAclList,
    kGroupKeySet,
};

class TrackingDelegate : public JointFabricDatastore::Delegate
{
public:
    CHIP_ERROR SyncNode(NodeId nodeId, const EndpointGroupIdEntryType & endpointGroupIDEntry,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        lastEndpointGroupSync    = endpointGroupIDEntry;
        hasLastEndpointGroupSync = true;
        return Dispatch(nodeId, SyncKind::kEndpointGroup, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, const NodeKeySetEntryType & nodeKeySetEntry,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        lastNodeKeySetSync    = nodeKeySetEntry;
        hasLastNodeKeySetSync = true;
        nodeKeySetSyncs.push_back(nodeKeySetEntry);
        return Dispatch(nodeId, SyncKind::kNodeKeySet, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, const BindingEntryType & bindingEntry, std::function<void(CHIP_ERROR)> onSuccess) override
    {
        lastBindingSync    = bindingEntry;
        hasLastBindingSync = true;
        return Dispatch(nodeId, SyncKind::kBinding, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, EndpointId endpointId, std::vector<BindingEntryType> & bindingEntries,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        bindingListSyncs.emplace_back(nodeId, bindingEntries);
        return Dispatch(nodeId, SyncKind::kBindingList, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, std::vector<BindingEntryType> & bindingEntries,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        bindingListSyncs.emplace_back(nodeId, bindingEntries);
        return Dispatch(nodeId, SyncKind::kBindingList, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, const ACLEntryType & aclEntry, const std::optional<AclType> & superseded,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        lastAclSync      = aclEntry;
        hasLastAclSync   = true;
        lastAclSyncOwned = ToOwned(aclEntry.ACLEntry);
        lastAclSyncState = aclEntry.statusEntry.state;
        lastAclSuperseded.reset();
        if (superseded.has_value())
        {
            lastAclSuperseded = ToOwned(*superseded);
        }
        return Dispatch(nodeId, SyncKind::kAcl, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, const std::vector<ACLEntryType> & aclEntries,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        auto & written = aclListSyncs.emplace_back(nodeId, std::vector<datastore::AccessControlEntryStruct>()).second;
        for (const auto & aclEntry : aclEntries)
        {
            written.push_back(ToOwned(aclEntry.ACLEntry));
        }
        return Dispatch(nodeId, SyncKind::kAclList, std::move(onSuccess));
    }

    CHIP_ERROR SyncNode(NodeId nodeId, const GroupKeySetType & groupKeySet, std::function<void(CHIP_ERROR)> onSuccess) override
    {
        groupKeySetSyncs.push_back(ToOwned(nodeId, groupKeySet));
        return Dispatch(nodeId, SyncKind::kGroupKeySet, std::move(onSuccess));
    }

    // Completes synchronously unless the kind is deferred or set up to fail to start.
    CHIP_ERROR Dispatch(NodeId nodeId, SyncKind kind, std::function<void(CHIP_ERROR)> onCompletion)
    {
        syncCalls.emplace_back(nodeId, kind);
        if (onSync)
        {
            onSync(nodeId, kind);
        }
        if (auto it = failStartWith.find(kind); it != failStartWith.end())
        {
            CHIP_ERROR err = it->second;
            failStartWith.erase(it);
            return err;
        }
        if (deferKind == kind)
        {
            deferred.push_back(std::move(onCompletion));
            return CHIP_NO_ERROR;
        }
        CHIP_ERROR result = CHIP_NO_ERROR;
        if (auto it = completeWith.find(kind); it != completeWith.end())
        {
            result = it->second;
            completeWith.erase(it);
        }
        if (onCompletion)
        {
            onCompletion(result);
        }
        return CHIP_NO_ERROR;
    }

    void RunDeferred(size_t index = 0, CHIP_ERROR result = CHIP_NO_ERROR)
    {
        ASSERT_LT(index, deferred.size());
        auto callback = std::move(deferred[index]);
        deferred.erase(deferred.begin() + static_cast<std::ptrdiff_t>(index));
        callback(result);
    }

    CHIP_ERROR FetchEndpointList(NodeId nodeId,
                                 std::function<void(CHIP_ERROR, const std::vector<EndpointEntryType> &)> onSuccess) override
    {
        ++fetchEndpointListCalls;
        onSuccess(fetchEndpointListResult, endpointsToFetch);
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR FetchEndpointGroupList(NodeId nodeId, EndpointId endpointId,
                                      std::function<void(CHIP_ERROR, const std::vector<GroupInfoEntryType> &)> onSuccess) override
    {
        std::vector<GroupInfoEntryType> groups;
        if (auto it = groupsToFetch.find(endpointId); it != groupsToFetch.end())
        {
            for (const auto groupId : it->second)
            {
                GroupInfoEntryType group;
                group.groupID = groupId;
                groups.push_back(group);
            }
        }
        onSuccess(fetchGroupListResult, fetchGroupListResult == CHIP_NO_ERROR ? groups : std::vector<GroupInfoEntryType>());
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR FetchEndpointBindingList(NodeId nodeId, EndpointId endpointId,
                                        std::function<void(CHIP_ERROR, const std::vector<BindingEntryType> &)> onSuccess) override
    {
        std::vector<BindingEntryType> bindings;
        for (const auto & binding : bindingsToFetch)
        {
            if (binding.endpointID == endpointId)
            {
                bindings.push_back(binding);
            }
        }
        onSuccess(fetchBindingListResult, bindings);
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR FetchGroupKeySetList(NodeId nodeId,
                                    std::function<void(CHIP_ERROR, const std::vector<uint16_t> &)> onSuccess) override
    {
        ++fetchGroupKeySetListCalls;
        onSuccess(fetchGroupKeySetListResult, fetchedGroupKeySetIDs);
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR FetchACLList(NodeId nodeId, std::function<void(CHIP_ERROR, const std::vector<ACLEntryType> &)> onSuccess) override
    {
        ++fetchAclListCalls;
        // Views over aclListToFetch. nodeID and listID stay 0: a node's ACL entries carry neither.
        std::vector<ACLEntryType> acls;
        for (const auto & held : aclListToFetch)
        {
            ACLEntryType acl;
            acl.ACLEntry.privilege = held.ACLEntry.privilege;
            acl.ACLEntry.authMode  = held.ACLEntry.authMode;
            acl.ACLEntry.subjects.SetNonNull(held.ACLEntry.subjects.data(), held.ACLEntry.subjects.size());
            if (held.ACLEntry.targets.empty())
            {
                acl.ACLEntry.targets.SetNull();
            }
            else
            {
                acl.ACLEntry.targets.SetNonNull(held.ACLEntry.targets.data(), held.ACLEntry.targets.size());
            }
            acls.push_back(acl);
        }
        onSuccess(fetchAclListResult, fetchAclListResult == CHIP_NO_ERROR ? acls : std::vector<ACLEntryType>());
        return CHIP_NO_ERROR;
    }

    // The recorded values of the last single-entry ACL sync, or an empty value if none was recorded. Tests check
    // has_value() first where it matters; reading through value_or keeps every access checked.
    datastore::AccessControlEntryStruct LastAclSync() const
    {
        return lastAclSyncOwned.value_or(datastore::AccessControlEntryStruct{});
    }
    datastore::AccessControlEntryStruct LastAclSuperseded() const
    {
        return lastAclSuperseded.value_or(datastore::AccessControlEntryStruct{});
    }

    void ResetCapturedSyncs()
    {
        hasLastEndpointGroupSync = false;
        hasLastNodeKeySetSync    = false;
        hasLastBindingSync       = false;
        hasLastAclSync           = false;
    }

    std::map<SyncKind, CHIP_ERROR> completeWith;  // result for the next completion of that kind (consumed)
    std::map<SyncKind, CHIP_ERROR> failStartWith; // SyncNode returns this synchronously (consumed)
    std::optional<SyncKind> deferKind;            // completions of this kind are captured, not run
    std::function<void(NodeId, SyncKind)> onSync; // runs as each sync is issued, before it completes
    std::vector<std::function<void(CHIP_ERROR)>> deferred;
    std::vector<std::pair<NodeId, SyncKind>> syncCalls;
    std::vector<NodeKeySetEntryType> nodeKeySetSyncs;
    std::vector<std::pair<NodeId, std::vector<datastore::AccessControlEntryStruct>>> aclListSyncs;
    std::vector<std::pair<NodeId, std::vector<BindingEntryType>>> bindingListSyncs;
    std::vector<SentKeySet> groupKeySetSyncs;
    std::vector<BindingEntryType> bindingsToFetch;
    CHIP_ERROR fetchAclListResult   = CHIP_NO_ERROR;
    CHIP_ERROR fetchGroupListResult = CHIP_NO_ERROR;
    // Failed fetches still hand over the entries decoded so far, as a delegate does when decoding fails partway.
    CHIP_ERROR fetchEndpointListResult    = CHIP_NO_ERROR;
    CHIP_ERROR fetchBindingListResult     = CHIP_NO_ERROR;
    CHIP_ERROR fetchGroupKeySetListResult = CHIP_NO_ERROR;
    std::vector<datastore::ACLEntryStruct> aclListToFetch;
    std::map<EndpointId, std::vector<GroupId>> groupsToFetch;
    std::vector<EndpointEntryType> endpointsToFetch;
    std::vector<uint16_t> fetchedGroupKeySetIDs;
    int fetchEndpointListCalls    = 0;
    int fetchGroupKeySetListCalls = 0;
    int fetchAclListCalls         = 0;
    EndpointGroupIdEntryType lastEndpointGroupSync;
    NodeKeySetEntryType lastNodeKeySetSync;
    BindingEntryType lastBindingSync;
    ACLEntryType lastAclSync; // views the datastore's storage; valid only until the datastore changes
    std::optional<datastore::AccessControlEntryStruct> lastAclSyncOwned;
    std::optional<datastore::AccessControlEntryStruct> lastAclSuperseded;
    State lastAclSyncState        = State::kUnknownEnumValue;
    bool hasLastEndpointGroupSync = false;
    bool hasLastNodeKeySetSync    = false;
    bool hasLastBindingSync       = false;
    bool hasLastAclSync           = false;
};

TEST_F(JointFabricDatastoreTest, AddPendingNodeNotifiesListener)
{
    StoredDatastore store;
    DummyListener listener;

    store.AddListener(listener);

    CHIP_ERROR err = store.AddPendingNode(123, "controller-a"_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_TRUE(listener.mNotified);
}

TEST_F(JointFabricDatastoreTest, RemoveListenerPreventsNotification)
{
    StoredDatastore store;
    DummyListener listener;

    store.AddListener(listener);
    store.RemoveListener(listener);
    listener.Reset();

    CHIP_ERROR err = store.AddPendingNode(456, "controller-b"_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_FALSE(listener.mNotified);
}

TEST_F(JointFabricDatastoreTest, RefreshNonExistentNodeFails)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    CHIP_ERROR err = store.RefreshNode(999);
    EXPECT_NE(err, CHIP_NO_ERROR);
}

TEST_F(JointFabricDatastoreTest, UpdateNodeChangesFriendlyNameAndNotifiesListener)
{
    StoredDatastore store;
    DummyListener listener;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    store.AddListener(listener);

    ASSERT_EQ(store.AddPendingNode(123, "original-name"_span), CHIP_NO_ERROR);
    listener.Reset();

    ASSERT_EQ(store.UpdateNode(123, "updated-name"_span), CHIP_NO_ERROR);
    EXPECT_TRUE(listener.mNotified);

    const auto nodes = NodeEntries(store);
    ASSERT_EQ(nodes.size(), 1u);
    ExpectCharSpanEquals(nodes[0].friendlyName, "updated-name");
}

TEST_F(JointFabricDatastoreTest, AddGroupKeySetEntryOwnsSpanData)
{
    StoredDatastore store;

    EpochKey originalEpochKey0 = kEpochKeyA;
    EpochKey originalEpochKey1 = kEpochKeyB;

    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochKey0.SetNonNull(ByteSpan(originalEpochKey0));
    keySet.epochKey1.SetNonNull(ByteSpan(originalEpochKey1));
    keySet.epochKey2.SetNull();

    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);

    originalEpochKey0[0] = 0xEE;
    originalEpochKey1[1] = 0xFF;

    ASSERT_EQ(store.GetGroupKeySetList().size(), 1u);
    const auto & stored = store.GetGroupKeySetList()[0];
    ExpectNullableByteSpanEquals(stored.epochKey0, ByteSpan(kEpochKeyA));
    ExpectNullableByteSpanEquals(stored.epochKey1, ByteSpan(kEpochKeyB));
    EXPECT_TRUE(stored.epochKey2.IsNull());
}

// UpdateKeySet: the stored key set is updated, then each node entry for it is marked Pending and synced, and
// Committed once the node has it.
TEST_F(JointFabricDatastoreTest, UpdateKeySetStoresKeySetThenSyncsNodeEntries)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    keySet.epochKey1.SetNull();
    keySet.epochKey2.SetNull();
    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.ForceAddNodeKeySetEntry(11, 123), CHIP_NO_ERROR);

    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    delegate.deferKind = SyncKind::kNodeKeySet;
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);

    ExpectNullableByteSpanEquals(store.GetGroupKeySetList()[0].epochKey0, ByteSpan(kEpochKeyB));
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kPending);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 11u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kPending);

    delegate.RunDeferred();
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
}

// Nodes reject an epoch key that is not exactly 16 bytes with CONSTRAINT_ERROR, a failure RefreshNode handles by
// dropping the node's entry for the key set. AddKeySet and UpdateKeySet reject such a key set before anything is stored.
TEST_F(JointFabricDatastoreTest, AddKeySetRejectsEpochKeyOfWrongLength)
{
    StoredDatastore store;

    const uint8_t shortEpochKey[15] = { 0 };
    const uint8_t longEpochKey[17]  = { 0 };
    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochStartTime0.SetNonNull(static_cast<uint64_t>(1));

    keySet.epochKey0.SetNonNull(ByteSpan(shortEpochKey));
    EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    keySet.epochKey0.SetNonNull(ByteSpan(longEpochKey));
    EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    keySet.epochKey0.SetNonNull(ByteSpan(shortEpochKey, 0));
    EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_TRUE(store.GetGroupKeySetList().empty());

    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetGroupKeySetList().size(), 1u);
    ExpectNullableByteSpanEquals(store.GetGroupKeySetList()[0].epochKey0, ByteSpan(kEpochKeyA));
    EXPECT_TRUE(store.GetGroupKeySetList()[0].epochKey1.IsNull());
}

// Nodes answer a KeySetWrite with a security policy they do not know with CONSTRAINT_ERROR, which RefreshNode handles by
// dropping the node's entry for the key set. AddKeySet rejects such a key set before it is stored, as UpdateKeySet does.
TEST_F(JointFabricDatastoreTest, AddKeySetRejectsUnknownSecurityPolicy)
{
    StoredDatastore store;

    GroupKeySetType keySet;
    keySet.groupKeySetID          = 11;
    keySet.groupKeySecurityPolicy = JointFabricCluster::DatastoreGroupKeySecurityPolicyEnum::kUnknownEnumValue;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    keySet.epochStartTime0.SetNonNull(static_cast<uint64_t>(1));
    EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_TRUE(store.GetGroupKeySetList().empty());

    keySet.groupKeySecurityPolicy = JointFabricCluster::DatastoreGroupKeySecurityPolicyEnum::kTrustFirst;
    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetGroupKeySetList().size(), 1u);
    EXPECT_EQ(store.GetGroupKeySetList()[0].groupKeySecurityPolicy,
              JointFabricCluster::DatastoreGroupKeySecurityPolicyEnum::kTrustFirst);

    // As JFAManager adds a placeholder for the IPK: key set 0, with the default policy and no epoch keys.
    GroupKeySetType ipkPlaceholder{ 0 };
    EXPECT_EQ(store.AddGroupKeySetEntry(ipkPlaceholder), CHIP_NO_ERROR);
    EXPECT_EQ(store.GetGroupKeySetList().size(), 2u);
}

TEST_F(JointFabricDatastoreTest, UpdateKeySetRejectsEpochKeyOfWrongLength)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    keySet.epochStartTime0.SetNonNull(static_cast<uint64_t>(1));
    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.ForceAddNodeKeySetEntry(11, 123), CHIP_NO_ERROR);

    const uint8_t shortEpochKey[15] = { 0 };
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    keySet.epochKey1.SetNonNull(ByteSpan(shortEpochKey));
    keySet.epochStartTime1.SetNonNull(static_cast<uint64_t>(2));
    EXPECT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));

    ASSERT_EQ(store.GetGroupKeySetList().size(), 1u);
    ExpectNullableByteSpanEquals(store.GetGroupKeySetList()[0].epochKey0, ByteSpan(kEpochKeyA));
    EXPECT_TRUE(store.GetGroupKeySetList()[0].epochKey1.IsNull());
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
    EXPECT_TRUE(delegate.syncCalls.empty());

    keySet.epochKey1.SetNonNull(ByteSpan(kEpochKeyC));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ExpectNullableByteSpanEquals(store.GetGroupKeySetList()[0].epochKey1, ByteSpan(kEpochKeyC));
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
}

// AdminList entry 0 is the anchor, which other administrators rely on for ICA cross-signing, so it can't be removed.
TEST_F(JointFabricDatastoreTest, RemoveAdminRejectsAnchor)
{
    StoredDatastore store;
    ASSERT_EQ(store.SetAnchorNodeId(0xABCD), CHIP_NO_ERROR);
    for (NodeId nodeId : { NodeId(0xABCD), NodeId(0x1234) })
    {
        AdminEntryType admin;
        admin.nodeID       = nodeId;
        admin.friendlyName = "admin"_span;
        admin.vendorID     = VendorId::TestVendor1;
        ASSERT_EQ(store.AddAdmin(admin), CHIP_NO_ERROR);
    }

    EXPECT_EQ(store.RemoveAdmin(0xABCD), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(store.RemoveAdmin(0x1234), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetAdminEntries().size(), 1u);
    EXPECT_EQ(store.GetAdminEntries()[0].nodeID, 0xABCDu);
}

TEST_F(JointFabricDatastoreTest, AddAndUpdateAdminOwnsFriendlyNameAndIcac)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    char initialFriendlyName[]    = "admin-one";
    uint8_t initialIcac[]         = { 0x01, 0x02, 0x03 };
    uint8_t expectedInitialIcac[] = { 0x01, 0x02, 0x03 };

    AdminEntryType admin;
    admin.nodeID       = 100;
    admin.vendorID     = static_cast<VendorId>(55);
    admin.friendlyName = CharSpan(initialFriendlyName, sizeof(initialFriendlyName) - 1);
    admin.icac         = ByteSpan(initialIcac);

    ASSERT_EQ(store.AddAdmin(admin), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetAdminEntries().size(), 1u);

    initialFriendlyName[0] = 'x';
    initialIcac[0]         = 0xAA;

    const auto & storedAdmin = store.GetAdminEntries()[0];
    ExpectCharSpanEquals(storedAdmin.friendlyName, "admin-one");
    ExpectByteSpanEquals(storedAdmin.icac, ByteSpan(expectedInitialIcac));

    char updatedFriendlyName[]    = "admin-two";
    uint8_t updatedIcac[]         = { 0x0A, 0x0B };
    uint8_t expectedUpdatedIcac[] = { 0x0A, 0x0B };

    ASSERT_EQ(store.UpdateAdmin(100, MakeOptional(CharSpan(updatedFriendlyName, sizeof(updatedFriendlyName) - 1)),
                                MakeOptional(ByteSpan(updatedIcac))),
              CHIP_NO_ERROR);

    updatedFriendlyName[0] = 'y';
    updatedIcac[0]         = 0xCC;

    ExpectCharSpanEquals(store.GetAdminEntries()[0].friendlyName, "admin-two");
    ExpectByteSpanEquals(store.GetAdminEntries()[0].icac, ByteSpan(expectedUpdatedIcac));
}

TEST_F(JointFabricDatastoreTest, AddGroupAndUpdateEndpointOwnBufferBackedFriendlyNames)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    char groupName[] = "living-room";
    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = CharSpan(groupName, sizeof(groupName) - 1);
    addGroup.groupKeySetID.SetNonNull(99);
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;

    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetGroupEntries().size(), 1u);

    groupName[0] = 'x';
    ExpectCharSpanEquals(store.GetGroupEntries()[0].friendlyName, "living-room");

    char endpointName[] = "switch-1";
    ASSERT_EQ(store.TestAddEndpointEntry(2, 123, CharSpan(endpointName, sizeof(endpointName) - 1)), CHIP_NO_ERROR);

    endpointName[0] = 'y';
    ASSERT_EQ(store.GetNodeEndpointList().size(), 1u);
    ExpectCharSpanEquals(store.GetNodeEndpointList()[0].friendlyName, "switch-1");

    char updatedEndpointName[] = "switch-main";
    ASSERT_EQ(store.UpdateEndpointForNode(123, 2, CharSpan(updatedEndpointName, sizeof(updatedEndpointName) - 1)), CHIP_NO_ERROR);

    updatedEndpointName[0] = 'z';
    ExpectCharSpanEquals(store.GetNodeEndpointList()[0].friendlyName, "switch-main");
}

// Regression for UpdateGroup dereferencing a stored null Nullable.
//
// AddGroup copies the request's groupKeySetID / groupCAT / groupCATVersion into the stored entry
// verbatim, with no non-null requirement, so any of them can be persisted as a null Nullable. When a
// later UpdateGroup supplies a non-null value for that same field, it enters the "value changed"
// branch and reads the stored Nullable with .Value() without first checking IsNull(), which throws
// std::bad_optional_access (or std::terminate under -fno-exceptions). The fix guards each stored read
// with an IsNull() || prefix so a null stored field is treated as changed.
//
// friendlyName is left null in these tests so UpdateGroup does not enter the delegate SyncNode path;
// a minimal delegate (the group is referenced by no endpoints) is sufficient.
TEST_F(JointFabricDatastoreTest, UpdateGroupWithNullStoredGroupKeySetIDSucceeds)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = "group-a"_span;
    // groupKeySetID left default-constructed == null.
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    ASSERT_TRUE(store.GetGroupEntries()[0].groupKeySetID.IsNull());

    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 10;
    updateGroup.groupKeySetID.SetNonNull(static_cast<uint16_t>(5));
    EXPECT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    ASSERT_FALSE(store.GetGroupEntries()[0].groupKeySetID.IsNull());
    EXPECT_EQ(store.GetGroupEntries()[0].groupKeySetID.Value(), 5u);
}

TEST_F(JointFabricDatastoreTest, UpdateGroupWithNullStoredGroupCATSucceeds)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 11;
    addGroup.friendlyName = "group-b"_span;
    // groupCAT left default-constructed == null.
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    ASSERT_TRUE(store.GetGroupEntries()[0].groupCAT.IsNull());

    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 11;
    updateGroup.groupCAT.SetNonNull(static_cast<uint16_t>(0x1234));
    EXPECT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    ASSERT_FALSE(store.GetGroupEntries()[0].groupCAT.IsNull());
    EXPECT_EQ(store.GetGroupEntries()[0].groupCAT.Value(), 0x1234u);
}

TEST_F(JointFabricDatastoreTest, UpdateGroupWithNullStoredGroupCATVersionSucceeds)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 12;
    addGroup.friendlyName = "group-c"_span;
    // groupCATVersion left default-constructed == null.
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    ASSERT_TRUE(store.GetGroupEntries()[0].groupCATVersion.IsNull());

    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 12;
    updateGroup.groupCATVersion.SetNonNull(static_cast<uint16_t>(7));
    EXPECT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    ASSERT_FALSE(store.GetGroupEntries()[0].groupCATVersion.IsNull());
    EXPECT_EQ(store.GetGroupEntries()[0].groupCATVersion.Value(), 7u);
}

// Group Key Management never returns epoch keys, so a refresh compares key set IDs only. It must not change the
// stored key sets, including the IPK (key set 0), or add key sets that only the node knows.
TEST_F(JointFabricDatastoreTest, RefreshNodeKeepsStoredKeySets)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    for (uint16_t keySetID : { uint16_t(0), uint16_t(77) })
    {
        GroupKeySetType keySet;
        keySet.groupKeySetID = keySetID;
        keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyC));
        keySet.epochKey1.SetNull();
        keySet.epochKey2.SetNull();
        ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    }
    delegate.fetchedGroupKeySetIDs = { 0, 77, 88 };

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.fetchGroupKeySetListCalls, 1);

    const auto & keySets = store.GetGroupKeySetList();
    ASSERT_EQ(keySets.size(), 2u);
    for (const auto & keySet : keySets)
    {
        ExpectNullableByteSpanEquals(keySet.epochKey0, ByteSpan(kEpochKeyC));
    }
    EXPECT_EQ(NodeState(store, 123), JointFabricCluster::DatastoreStateEnum::kCommitted);
}

TEST_F(JointFabricDatastoreTest, AddGroupIDToEndpointForNodeAddsMissingNodeKeySet)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = "group-a"_span;
    addGroup.groupKeySetID.SetNonNull(55);
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;

    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);

    const auto & nodeKeySet = store.GetNodeKeySetList()[0];
    EXPECT_EQ(nodeKeySet.nodeID, 123u);
    EXPECT_EQ(nodeKeySet.groupKeySetID, 55u);
    // AddGroupIDToEndpointForNode: "If this succeeds, update the new KeySet entry in the Datastore to Committed."
    EXPECT_EQ(nodeKeySet.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);

    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(delegate.lastNodeKeySetSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 55u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);

    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.endpointID, 1u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);
}

TEST_F(JointFabricDatastoreTest, AddGroupIDToEndpointForNodeIsIdempotentForDuplicateAssignments)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = "group-a"_span;
    addGroup.groupKeySetID.SetNonNull(55);
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;

    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);

    delegate.ResetCapturedSyncs();

    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    EXPECT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    EXPECT_FALSE(delegate.hasLastNodeKeySetSync);
}

TEST_F(JointFabricDatastoreTest, RemoveGroupIdFromEndpointSyncsDeletePendingEntries)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = "group-a"_span;
    addGroup.groupKeySetID.SetNonNull(55);
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;

    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);

    delegate.ResetCapturedSyncs();

    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);

    EXPECT_EQ(delegate.lastEndpointGroupSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.endpointID, 1u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kDeletePending);

    EXPECT_EQ(delegate.lastNodeKeySetSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 55u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kDeletePending);

    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());
    EXPECT_TRUE(store.GetNodeKeySetList().empty());
}

TEST_F(JointFabricDatastoreTest, AddBindingAssignsListIdAndStoresCommittedEntry)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.node.SetValue(0x1111);
    binding.endpoint.SetValue(2);

    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastBindingSync);

    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    const auto & storedBinding = store.GetEndpointBindingList()[0];
    EXPECT_EQ(storedBinding.nodeID, 123u);
    EXPECT_EQ(storedBinding.endpointID, 1u);
    EXPECT_TRUE(storedBinding.binding.node.HasValue());
    EXPECT_EQ(storedBinding.binding.node.Value(), 0x1111u);
    EXPECT_EQ(storedBinding.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);
}

TEST_F(JointFabricDatastoreTest, RemoveBindingSyncsDeletePendingPayload)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);

    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);

    const uint16_t listId = store.GetEndpointBindingList()[0].listID;
    delegate.ResetCapturedSyncs();

    ASSERT_EQ(store.RemoveBindingFromEndpointForNode(listId, 123, 1), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastBindingSync);
    EXPECT_EQ(delegate.lastBindingSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastBindingSync.endpointID, 1u);
    EXPECT_EQ(delegate.lastBindingSync.listID, listId);
    EXPECT_EQ(delegate.lastBindingSync.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kDeletePending);
    EXPECT_TRUE(store.GetEndpointBindingList().empty());
}

TEST_F(JointFabricDatastoreTest, AddAclDeduplicatesAndRemoveAclSyncsDeletePayload)
{
    StoredDatastore store;
    TrackingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    aclEntry.authMode  = JointFabricCluster::DatastoreAccessControlEntryAuthModeEnum::kCase;

    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);

    const uint16_t listId = store.GetNodeACLList()[0].listID;
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);

    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);
    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_FALSE(delegate.hasLastAclSync);

    ASSERT_EQ(store.RemoveACLFromNode(listId, 123), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastAclSync);
    EXPECT_EQ(delegate.lastAclSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastAclSync.listID, listId);
    EXPECT_EQ(delegate.lastAclSync.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kDeletePending);
    EXPECT_TRUE(store.GetNodeACLList().empty());
}
// Round-trips `value` through TLV, as the cluster receives it. The decoded lists read from `buffer`.
CHIP_ERROR DecodeAcl(const AclType & value, uint8_t * buffer, size_t bufferSize,
                     JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType & decoded)
{
    TLV::TLVWriter writer;
    writer.Init(buffer, bufferSize);
    ReturnErrorOnFailure(DataModel::Encode(writer, TLV::AnonymousTag(), value));
    ReturnErrorOnFailure(writer.Finalize());

    TLV::TLVReader reader;
    reader.Init(buffer, writer.GetLengthWritten());
    ReturnErrorOnFailure(reader.Next());
    return DataModel::Decode(reader, decoded);
}

// The node matches ACL entries with subjects in any order, so the datastore does too: two such entries
// would be one on the node, and removing either would remove both.
TEST_F(JointFabricDatastoreTest, AddAclDeduplicatesRegardlessOfSubjectOrder)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    const uint64_t subjectsAB[] = { 0x1111, 0x2222 };
    const uint64_t subjectsBA[] = { 0x2222, 0x1111 };
    AclType value;
    value.privilege = Privilege::kView;
    value.authMode  = AuthMode::kCase;
    value.targets.SetNull();

    uint8_t bufferAB[64];
    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclAB;
    value.subjects.SetNonNull(Span<const uint64_t>(subjectsAB));
    ASSERT_EQ(DecodeAcl(value, bufferAB, sizeof(bufferAB), aclAB), CHIP_NO_ERROR);

    uint8_t bufferBA[64];
    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclBA;
    value.subjects.SetNonNull(Span<const uint64_t>(subjectsBA));
    ASSERT_EQ(DecodeAcl(value, bufferBA, sizeof(bufferBA), aclBA), CHIP_NO_ERROR);

    ASSERT_EQ(store.AddACLToNode(123, aclAB), CHIP_NO_ERROR);
    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.AddACLToNode(123, aclBA), CHIP_NO_ERROR);

    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_FALSE(delegate.hasLastAclSync);
}

// Regression for the JointFabricDatastore async-callback iterator use-after-free. Run under ASan
// (the existing out/asan unit-test config) to catch the heap-use-after-free in the unpatched code.

// Repro: RemoveBindingFromEndpointForNode captures a raw iterator into the async SyncNode
// completion. SyncNode is an async CASE round-trip; the completion fires later. If a second
// Invoke (AddBindingToEndpointForNode) grows mEndpointBindingEntries and the std::vector
// reallocates in the meantime, the captured iterator dangles and erase(it) is a heap UAF.
// The delegate below defers the completion (modelling the round-trip); the test forces a
// reallocation and then replays it.
class DeferringBindingDelegate : public TrackingDelegate
{
public:
    bool deferNext   = false;
    bool hasDeferred = false;
    std::function<void(CHIP_ERROR)> deferred;

    CHIP_ERROR SyncNode(NodeId nodeId, const BindingEntryType & bindingEntry, std::function<void(CHIP_ERROR)> onSuccess) override
    {
        if (deferNext)
        {
            deferNext   = false;
            hasDeferred = true;
            deferred    = std::move(onSuccess);
            return CHIP_NO_ERROR;
        }
        if (onSuccess)
        {
            onSuccess(CHIP_NO_ERROR);
        }
        return CHIP_NO_ERROR;
    }

    void RunDeferred()
    {
        if (hasDeferred && deferred)
        {
            deferred(CHIP_NO_ERROR);
        }
    }
};

TEST_F(JointFabricDatastoreTest, RemoveBindingIteratorUseAfterFree)
{
    StoredDatastore store;
    DeferringBindingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    // Binding that will be removed (entry 0).
    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type b0;
    b0.node.SetValue(0x1000);
    b0.endpoint.SetValue(2);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, b0), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    const uint16_t listId0 = store.GetEndpointBindingList()[0].listID;

    // Remove it, but defer the erase callback (models the async SyncNode round-trip).
    delegate.deferNext = true;
    ASSERT_EQ(store.RemoveBindingFromEndpointForNode(listId0, 123, 1), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasDeferred);

    // A second admin Invoke arrives during the round-trip: add more bindings, forcing
    // mEndpointBindingEntries to reallocate. The captured iterator now dangles.
    for (uint16_t i = 1; i <= 12; ++i)
    {
        JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type bi;
        bi.node.SetValue(static_cast<NodeId>(0x2000 + i));
        bi.endpoint.SetValue(2);
        ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, bi), CHIP_NO_ERROR);
    }

    // The SyncNode response finally arrives: erase(it) on the dangling iterator.
    // RED  -> ASan heap-use-after-free at the erase(it) site in RemoveBindingFromEndpointForNode.
    // GREEN (stable-key re-resolution fix) -> entry listId0 erased correctly, no UAF.
    delegate.RunDeferred();

    for (const auto & e : store.GetEndpointBindingList())
    {
        EXPECT_NE(e.listID, listId0);
    }
}

// Regression for the CRITICAL site: RemoveACLFromNode captured a raw iterator
// [this, it] into the async SyncNode completion and called mACLEntries.erase(it). An interleaved
// Invoke that reallocates mACLEntries leaves that iterator dangling -> heap use-after-free in
// erase(). The fix re-resolves the entry by stable key (nodeID + listID) inside the completion.
class DeferringAclDelegate : public TrackingDelegate
{
public:
    bool deferNext   = false;
    bool hasDeferred = false;
    std::function<void(CHIP_ERROR)> deferred;

    CHIP_ERROR SyncNode(NodeId nodeId, const ACLEntryType & aclEntry, const std::optional<AclType> & superseded,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        if (deferNext)
        {
            deferNext   = false;
            hasDeferred = true;
            deferred    = std::move(onSuccess);
            return CHIP_NO_ERROR;
        }
        if (onSuccess)
        {
            onSuccess(CHIP_NO_ERROR);
        }
        return CHIP_NO_ERROR;
    }

    void RunDeferred()
    {
        if (hasDeferred && deferred)
        {
            deferred(CHIP_NO_ERROR);
        }
    }
};

TEST_F(JointFabricDatastoreTest, RemoveAclIteratorUseAfterFree)
{
    StoredDatastore store;
    DeferringAclDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    aclEntry.authMode  = JointFabricCluster::DatastoreAccessControlEntryAuthModeEnum::kCase;

    // ACL that will be removed (entry 0, on node 123).
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    const uint16_t listId0 = store.GetNodeACLList()[0].listID;

    // Remove it, but defer the erase callback (models the async SyncNode round-trip).
    delegate.deferNext = true;
    ASSERT_EQ(store.RemoveACLFromNode(listId0, 123), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasDeferred);

    // A second admin Invoke arrives during the round-trip: register more nodes and add ACLs,
    // forcing mACLEntries to reallocate. The captured iterator now dangles.
    for (uint16_t i = 1; i <= 12; ++i)
    {
        const NodeId extraNode = static_cast<NodeId>(200 + i);
        ASSERT_EQ(store.AddPendingNode(extraNode, "controller-b"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(extraNode, aclEntry), CHIP_NO_ERROR);
    }

    // The SyncNode response finally arrives: erase(it) on the dangling iterator.
    // RED  -> ASan heap-use-after-free at the erase(it) site in RemoveACLFromNode.
    // GREEN (stable-key re-resolution fix) -> entry listId0 erased correctly, no UAF.
    delegate.RunDeferred();

    for (const auto & e : store.GetNodeACLList())
    {
        EXPECT_FALSE(e.nodeID == 123u && e.listID == listId0);
    }
}

// Regression for a back() site: AddBindingToEndpointForNode marked
// mEndpointBindingEntries.back() as kCommitted in its async completion. If an interleaved Invoke
// appends more bindings before the completion fires, back() now refers to the wrong (newest) entry
// and the binding that was actually synced is left stuck Pending. The fix re-resolves by stable key
// (nodeID + endpointID + listID). This site is in-bounds (logic corruption), so the assertion checks
// the correct entry is committed rather than relying on ASan.
TEST_F(JointFabricDatastoreTest, AddBindingBackReferenceMarksWrongEntry)
{
    StoredDatastore store;
    DeferringBindingDelegate delegate;

    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "controller-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    // Add the binding whose commit we defer (models the async SyncNode round-trip).
    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type b1;
    b1.node.SetValue(0x1000);
    b1.endpoint.SetValue(2);
    delegate.deferNext = true;
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, b1), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasDeferred);
    const uint16_t listId1 = store.GetEndpointBindingList().back().listID;

    // A second admin Invoke appends more bindings, reallocating the vector and moving back().
    for (uint16_t i = 2; i <= 13; ++i)
    {
        JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type bi;
        bi.node.SetValue(static_cast<NodeId>(0x2000 + i));
        bi.endpoint.SetValue(2);
        ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, bi), CHIP_NO_ERROR);
    }

    // The deferred commit arrives. RED (back()) would commit the newest entry, leaving listId1 Pending.
    // GREEN (stable-key) commits listId1 correctly.
    delegate.RunDeferred();

    bool found = false;
    for (const auto & e : store.GetEndpointBindingList())
    {
        if (e.listID == listId1)
        {
            found = true;
            EXPECT_EQ(e.statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);
        }
    }
    EXPECT_TRUE(found);
}

// statusEntry.failureCode holds an IM status code, so the triage compares it as one. ConstraintError
// is unrecoverable: the entry is dropped.
TEST_F(JointFabricDatastoreTest, RefreshDropsUnrecoverableCommitFailedAcl)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitFailed);
    store.GetNodeACLList().back().statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::ConstraintError);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
}

// TIMEOUT is recoverable: the entry survives the refresh and is retried.
TEST_F(JointFabricDatastoreTest, RefreshRetriesRecoverableCommitFailedAcl)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitFailed);
    store.GetNodeACLList().back().statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::Timeout);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
}

// ResourceExhausted is unrecoverable: the binding entry is dropped.
TEST_F(JointFabricDatastoreTest, RefreshDropsUnrecoverableCommitFailedBinding)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    EndpointEntryType endpoint;
    endpoint.endpointID = 1;
    endpoint.nodeID     = 123;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType bindingEntry;
    bindingEntry.nodeID     = 123;
    bindingEntry.endpointID = 1;
    bindingEntry.listID     = 9;
    bindingEntry.binding.group.SetValue(10);
    bindingEntry.statusEntry.state       = State::kCommitFailed;
    bindingEntry.statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::ResourceExhausted);
    store.GetEndpointBindingList().push_back({ bindingEntry });

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_TRUE(store.GetEndpointBindingList().empty());
}

// A failed ACL removal records CommitFailed and the failure code, and the entry stays marked for
// removal.
TEST_F(JointFabricDatastoreTest, FailedAclRemovalRecordsCommitFailedAndKeepsRemovalIntent)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    EXPECT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    const auto * entry = FindAcl(store, 123, 7);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(entry->statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Timeout));
    EXPECT_TRUE(entry->pendingRemoval);
}

// RefreshNode retries a failed removal as a removal: the entry is left out of the ACL write and
// erased once the write succeeds.
TEST_F(JointFabricDatastoreTest, FailedAclRemovalIsRemovedByNextRefresh)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_FALSE(delegate.aclListSyncs.empty());
    for (const auto & written : delegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
}

// A failed add records CommitFailed with the code, as the specification requires.
TEST_F(JointFabricDatastoreTest, FailedAclAddRecordsCommitFailed)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Busy);
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Busy));
}

// A transport timeout and a busy CASE session record TIMEOUT and BUSY, for a single-entry sync and for a refresh's list
// write, and RefreshNode retries the entry.
TEST_F(JointFabricDatastoreTest, SyncTimeoutAndBusyRecordMatchingFailureCode)
{
    const std::pair<CHIP_ERROR, Protocols::InteractionModel::Status> cases[] = {
        { CHIP_ERROR_TIMEOUT, Protocols::InteractionModel::Status::Timeout },
        { CHIP_ERROR_BUSY, Protocols::InteractionModel::Status::Busy },
    };
    for (const auto & [syncErr, expectedStatus] : cases)
    {
        StoredDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

        JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
        aclEntry.privilege = Privilege::kView;
        aclEntry.authMode  = AuthMode::kCase;

        delegate.completeWith[SyncKind::kAcl] = syncErr;
        ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);

        ASSERT_EQ(store.GetNodeACLList().size(), 1u);
        EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitFailed);
        EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.failureCode, to_underlying(expectedStatus));

        delegate.completeWith[SyncKind::kAclList] = syncErr;
        ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
        ASSERT_EQ(store.GetNodeACLList().size(), 1u);
        EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitFailed);
        EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.failureCode, to_underlying(expectedStatus));

        ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
        ASSERT_EQ(store.GetNodeACLList().size(), 1u);
        EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitted);
    }
}

TEST_F(JointFabricDatastoreTest, SuccessfulAclRemovalStillErasesEntry)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
}

// When SyncNode fails to start, the entry records CommitFailed and the call returns the start error.
TEST_F(JointFabricDatastoreTest, AclSyncStartFailureIsRecorded)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;

    delegate.failStartWith[SyncKind::kAcl] = CHIP_ERROR_CONNECTION_ABORTED;
    EXPECT_EQ(store.AddACLToNode(123, aclEntry), CHIP_ERROR_CONNECTION_ABORTED);

    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Failure));
}

TEST_F(JointFabricDatastoreTest, FailedBindingRemovalRecordsCommitFailed)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    const uint16_t listId = store.GetEndpointBindingList()[0].listID;

    delegate.completeWith[SyncKind::kBinding] = CHIP_IM_GLOBAL_STATUS(Timeout);
    EXPECT_EQ(store.RemoveBindingFromEndpointForNode(listId, 123, 1), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.failureCode,
              to_underlying(Protocols::InteractionModel::Status::Timeout));
}

// The node still holds the binding after the failed removal. RefreshNode leaves it out of the binding
// write and erases it once the write succeeds.
TEST_F(JointFabricDatastoreTest, FailedBindingRemovalIsRemovedByNextRefresh)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    const auto heldBinding = store.GetEndpointBindingList()[0];

    delegate.completeWith[SyncKind::kBinding] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveBindingFromEndpointForNode(heldBinding.listID, 123, 1), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);
    delegate.bindingsToFetch.push_back(heldBinding);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_FALSE(delegate.bindingListSyncs.empty());
    for (const auto & written : delegate.bindingListSyncs.back().second)
    {
        EXPECT_FALSE(chip::app::detail::BindingEntryValueEquals(written, heldBinding));
    }
    EXPECT_TRUE(store.GetEndpointBindingList().empty());
}

TEST_F(JointFabricDatastoreTest, FailedGroupIdRemovalRecordsCommitFailed)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID         = 10;
    addGroup.friendlyName    = "group-a"_span;
    addGroup.groupPermission = Privilege::kView;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);

    delegate.completeWith[SyncKind::kEndpointGroup] = CHIP_IM_GLOBAL_STATUS(Timeout);
    EXPECT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.failureCode,
              to_underlying(Protocols::InteractionModel::Status::Timeout));
}

// Refreshing node A and then node B sends B only B's ACL entries.
TEST_F(JointFabricDatastoreTest, RefreshDoesNotLeakAclEntriesAcrossNodes)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0xA, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0xB, "node-b"_span), CHIP_NO_ERROR);
    SeedAcl(store, 0xA, 1, Privilege::kAdminister, AuthMode::kCase, { 0xAAAA }, State::kPending);
    SeedAcl(store, 0xB, 2, Privilege::kView, AuthMode::kCase, { 0xBBBB }, State::kPending);

    ASSERT_EQ(store.RefreshNode(0xA), CHIP_NO_ERROR);
    ASSERT_EQ(store.RefreshNode(0xB), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.aclListSyncs.size(), 2u);
    const auto & [nodeId, entries] = delegate.aclListSyncs[1];
    EXPECT_EQ(nodeId, 0xBu);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_TRUE(entries[0].subjects == std::vector<uint64_t>{ 0xBBBB });
}

// The node stays Pending until the final ACL write completes, and that completion commits the
// entries.
TEST_F(JointFabricDatastoreTest, RefreshCommitsNodeOnlyAfterFinalAclSync)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kPending);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred();

    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, FailedFinalAclSyncLeavesNodePendingAndReleasesGuard)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kPending);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(Timeout));

    EXPECT_EQ(NodeState(store, 123), State::kPending);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Timeout));

    delegate.deferKind.reset();
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
}

// A removal that fails, then fails again in a refresh, keeps its removal intent and is removed by a
// later successful refresh.
TEST_F(JointFabricDatastoreTest, FailedRemovalWhoseRefreshWriteFailsIsRetriedLater)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // the node keeps the entry until a write removes it

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    delegate.completeWith[SyncKind::kAclList] = CHIP_IM_GLOBAL_STATUS(Busy);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    const auto * entry = FindAcl(store, 123, 7);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(entry->statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Busy));
    EXPECT_TRUE(entry->pendingRemoval);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_FALSE(delegate.aclListSyncs.empty());
    for (const auto & written : delegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
}

// A failed refresh write has one status for the whole list, which does not say which of several new entries caused
// it. An unrecoverable status, on which RefreshNode drops an entry, is not recorded on each of them: each entry is
// synced on its own once the refresh ends, and gets its own status.
TEST_F(JointFabricDatastoreTest, FailedRefreshAclWriteSyncsEachNewEntryOnItsOwn)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kPending);
    SeedAcl(store, 123, 6, Privilege::kView, AuthMode::kCase, { 0x2222 }, State::kPending);

    delegate.completeWith[SyncKind::kAclList] = CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    delegate.deferKind                        = SyncKind::kAcl;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    for (const uint16_t listId : { uint16_t(5), uint16_t(6) })
    {
        const auto * entry = FindAcl(store, 123, listId);
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->statusEntry.state, State::kCommitFailed);
        EXPECT_EQ(entry->statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Failure));
    }

    // Entry 5 does not fit on the node, and entry 6 does.
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ 0x1111 });
    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ 0x2222 });
    delegate.RunDeferred();

    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.failureCode,
              to_underlying(Protocols::InteractionModel::Status::ResourceExhausted));
    ASSERT_NE(FindAcl(store, 123, 6), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 6)->statusEntry.state, State::kCommitted);

    delegate.deferKind.reset();
    delegate.aclListToFetch.push_back(*FindAcl(store, 123, 6));
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(FindAcl(store, 123, 5), nullptr);
    ASSERT_NE(FindAcl(store, 123, 6), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 6)->statusEntry.state, State::kCommitted);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// With a single new entry in the failed write, the write's status is that entry's. An entry being removed was left
// out of the write and did not cause it: it records a recoverable failure and keeps its removal intent.
TEST_F(JointFabricDatastoreTest, FailedRefreshAclWriteRecordsStatusOnOnlyNewEntry)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x3333 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList();
    SeedAcl(store, 123, 6, Privilege::kView, AuthMode::kCase, { 0x2222 }, State::kPending);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    auto aclSyncCount = [&delegate]() {
        return std::count_if(delegate.syncCalls.begin(), delegate.syncCalls.end(),
                             [](const auto & call) { return call.second == SyncKind::kAcl; });
    };
    const auto aclSyncsBefore = aclSyncCount();

    delegate.completeWith[SyncKind::kAclList] = CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_NE(FindAcl(store, 123, 6), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 6)->statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(FindAcl(store, 123, 6)->statusEntry.failureCode,
              to_underlying(Protocols::InteractionModel::Status::ResourceExhausted));
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitFailed);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Failure));
    EXPECT_TRUE(FindAcl(store, 123, 7)->pendingRemoval);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitted);
    EXPECT_EQ(aclSyncCount(), aclSyncsBefore);
}

// As for ACLs: several new bindings in a failed binding write are each synced on their own.
TEST_F(JointFabricDatastoreTest, FailedRefreshBindingWriteSyncsEachNewEntryOnItsOwn)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    for (const GroupId groupId : { GroupId(10), GroupId(11) })
    {
        BindingEntryType bindingEntry;
        bindingEntry.nodeID     = 123;
        bindingEntry.endpointID = kRootEndpointId;
        bindingEntry.listID     = groupId;
        bindingEntry.binding.group.SetValue(groupId);
        bindingEntry.statusEntry.state = State::kPending;
        store.GetEndpointBindingList().push_back({ bindingEntry });
    }

    delegate.completeWith[SyncKind::kBindingList] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    delegate.deferKind                            = SyncKind::kBinding;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetEndpointBindingList().size(), 2u);
    for (const auto & entry : store.GetEndpointBindingList())
    {
        EXPECT_EQ(entry.statusEntry.state, State::kCommitFailed);
        EXPECT_EQ(entry.statusEntry.failureCode, to_underlying(Protocols::InteractionModel::Status::Failure));
    }

    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastBindingSync.listID, 10u);
    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(ConstraintError));
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastBindingSync.listID, 11u);
    delegate.RunDeferred();

    ASSERT_EQ(store.GetEndpointBindingList().size(), 2u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.failureCode,
              to_underlying(Protocols::InteractionModel::Status::ConstraintError));
    EXPECT_EQ(store.GetEndpointBindingList()[1].statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, RefreshReleasesGuardOnFetchFailure)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    delegate.fetchAclListResult = CHIP_IM_GLOBAL_STATUS(Timeout);
    static_cast<void>(store.RefreshNode(123));
    EXPECT_EQ(NodeState(store, 123), State::kPending);

    delegate.fetchAclListResult = CHIP_NO_ERROR;
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// A failed fetch leaves the node Pending and doesn't apply the partial list, so entries the node may still hold
// are kept.
TEST_F(JointFabricDatastoreTest, RefreshKeepsEndpointsOnEndpointFetchFailure)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(2, 123, "endpoint-b"_span), CHIP_NO_ERROR);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);
    delegate.fetchEndpointListResult = CHIP_ERROR_WRONG_TLV_TYPE;

    static_cast<void>(store.RefreshNode(123));
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    EXPECT_EQ(store.GetNodeEndpointList().size(), 2u);
}

TEST_F(JointFabricDatastoreTest, RefreshKeepsBindingsOnBindingFetchFailure)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.node.SetValue(0x1111);
    binding.endpoint.SetValue(2);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);
    delegate.fetchBindingListResult = CHIP_ERROR_WRONG_TLV_TYPE;

    delegate.syncCalls.clear();

    static_cast<void>(store.RefreshNode(123));
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kCommitted);
    // The Binding write replaces the node's whole list, so it would remove bindings the failed fetch didn't return.
    EXPECT_TRUE(std::none_of(delegate.syncCalls.begin(), delegate.syncCalls.end(),
                             [](const auto & call) { return call.second == SyncKind::kBindingList; }));
}

// A refresh that leaves a Committed node Pending reports the NodeList change.
TEST_F(JointFabricDatastoreTest, RefreshThatFailsReportsTheNodeAsPending)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    DummyListener listener;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(NodeState(store, 123), State::kCommitted);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);
    delegate.fetchBindingListResult = CHIP_ERROR_WRONG_TLV_TYPE;

    store.AddListener(listener);
    static_cast<void>(store.RefreshNode(123));
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    EXPECT_TRUE(listener.mNotified);
    store.RemoveListener(listener);
}

// An endpoint without a Binding cluster has no bindings to merge, so the node is still committed.
TEST_F(JointFabricDatastoreTest, RefreshCommitsNodeWhenEndpointHasNoBindingCluster)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);
    delegate.fetchBindingListResult = CHIP_IM_GLOBAL_STATUS(UnsupportedCluster);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, RefreshKeepsNodeKeySetsOnKeySetListFetchFailure)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    keySet.epochKey1.SetNull();
    keySet.epochKey2.SetNull();
    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.ForceAddNodeKeySetEntry(11, 123), CHIP_NO_ERROR);

    delegate.fetchGroupKeySetListResult = CHIP_ERROR_WRONG_TLV_TYPE;

    static_cast<void>(store.RefreshNode(123));
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].groupKeySetID, 11u);
}

TEST_F(JointFabricDatastoreTest, RefreshReleasesGuardOnSyncStartFailure)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kPending);

    delegate.failStartWith[SyncKind::kAclList] = CHIP_ERROR_CONNECTION_ABORTED;
    static_cast<void>(store.RefreshNode(123));
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitFailed);

    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, RefreshOfUnknownNodeReleasesGuard)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    EXPECT_NE(store.RefreshNode(999), CHIP_NO_ERROR);
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
}

// A failed binding write is recorded, and the refresh still writes the ACLs. The node stays Pending.
TEST_F(JointFabricDatastoreTest, BindingStageFailureStillRunsAclStage)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kPending);

    // A pending binding is needed, otherwise RefreshNode skips the Binding write.
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);
    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType bindingEntry;
    bindingEntry.nodeID     = 123;
    bindingEntry.endpointID = 1;
    bindingEntry.listID     = 9;
    bindingEntry.binding.group.SetValue(10);
    bindingEntry.statusEntry.state = State::kPending;
    store.GetEndpointBindingList().push_back({ bindingEntry });
    delegate.bindingsToFetch.push_back(bindingEntry);

    delegate.completeWith[SyncKind::kBindingList] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_EQ(delegate.aclListSyncs.size(), 1u);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
}

// A binding whose earlier write failed is retried by RefreshNode and committed when the write succeeds.
TEST_F(JointFabricDatastoreTest, RefreshCommitsSuccessfullyRetriedBinding)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType bindingEntry;
    bindingEntry.nodeID     = 123;
    bindingEntry.endpointID = 1;
    bindingEntry.listID     = 9;
    bindingEntry.binding.group.SetValue(10);
    bindingEntry.statusEntry.state       = State::kCommitFailed;
    bindingEntry.statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::Timeout);
    store.GetEndpointBindingList().push_back({ bindingEntry });
    delegate.bindingsToFetch.push_back(bindingEntry);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kCommitted);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.failureCode, 0u);
}

// TIMEOUT is recoverable: the binding survives the refresh and is retried.
TEST_F(JointFabricDatastoreTest, RefreshRetriesRecoverableCommitFailedBinding)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType bindingEntry;
    bindingEntry.nodeID     = 123;
    bindingEntry.endpointID = 1;
    bindingEntry.listID     = 9;
    bindingEntry.binding.group.SetValue(10);
    bindingEntry.statusEntry.state       = State::kCommitFailed;
    bindingEntry.statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::Timeout);
    store.GetEndpointBindingList().push_back({ bindingEntry });

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_FALSE(delegate.bindingListSyncs.empty());
    ASSERT_EQ(delegate.bindingListSyncs.back().second.size(), 1u);
    EXPECT_EQ(delegate.bindingListSyncs.back().second[0].listID, 9u);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kCommitted);
}

// ACL entries read from a node carry no listID, so the refresh matches them to datastore entries by
// value.
TEST_F(JointFabricDatastoreTest, RefreshMatchesFetchedAclsByValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kAdminister, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    SeedAcl(store, 123, 6, Privilege::kView, AuthMode::kCase, { 0x2222 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // node holds exactly what the datastore holds

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetNodeACLList().size(), 2u);
    EXPECT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_NE(FindAcl(store, 123, 6), nullptr);
    EXPECT_EQ(delegate.aclListSyncs.back().second.size(), 2u);
}

// An entry on the node that the datastore does not hold is adopted as Committed, with a new listID.
TEST_F(JointFabricDatastoreTest, RefreshAdoptsOutOfBandAclWithFreshListId)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kAdminister, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList();

    datastore::ACLEntryStruct extra;
    extra.ACLEntry.privilege = Privilege::kView;
    extra.ACLEntry.authMode  = AuthMode::kCase;
    extra.ACLEntry.subjects  = { 0x3333 };
    delegate.aclListToFetch.push_back(extra);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetNodeACLList().size(), 2u);
    const auto & adopted = store.GetNodeACLList()[1];
    EXPECT_TRUE(adopted.ACLEntry.subjects == std::vector<uint64_t>{ 0x3333 });
    EXPECT_NE(adopted.listID, 0u);
    EXPECT_NE(adopted.listID, 5u);
    EXPECT_EQ(adopted.statusEntry.state, State::kCommitted);
    EXPECT_EQ(delegate.aclListSyncs.back().second.size(), 2u);
}

// The node still holds the value an entry had before its Pending update. It is not adopted, so the
// write replaces it.
TEST_F(JointFabricDatastoreTest, RefreshDoesNotReadoptSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList();

    auto & entry             = store.GetNodeACLList()[0];
    entry.supersededValue    = entry.ACLEntry;
    entry.ACLEntry.privilege = Privilege::kView;
    entry.statusEntry.state  = State::kPending;

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    for (const auto & held : store.GetNodeACLList())
    {
        EXPECT_NE(held.ACLEntry.privilege, Privilege::kManage);
    }
    ASSERT_EQ(delegate.aclListSyncs.back().second.size(), 1u);
    EXPECT_EQ(delegate.aclListSyncs.back().second[0].privilege, Privilege::kView);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitted);
    EXPECT_FALSE(FindAcl(store, 123, 5)->supersededValue.has_value());
}

TEST_F(JointFabricDatastoreTest, RefreshTreatsNullTargetsAsEmptyWhenMatching)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // no targets: the mock reports them as null

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_EQ(delegate.aclListSyncs.back().second.size(), 1u);
}

// The node no longer holds an entry whose removal failed earlier: the removal has taken effect.
TEST_F(JointFabricDatastoreTest, RefreshErasesRemovalTheNodeAlreadyCompleted)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    ASSERT_TRUE(FindAcl(store, 123, 5)->pendingRemoval);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(FindAcl(store, 123, 5), nullptr);
    delegate.RunDeferred();
}

// The node still holds an entry whose removal failed earlier. It is matched, left out of the write,
// and erased once the write succeeds.
TEST_F(JointFabricDatastoreTest, RefreshKeepsRemovalTheNodeStillHolds)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList();

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_TRUE(delegate.aclListSyncs.back().second.empty());

    delegate.RunDeferred();
    EXPECT_TRUE(store.GetNodeACLList().empty());
}

void AddEndpointOneToRefresh(JointFabricDatastore & store, TrackingDelegate & delegate)
{
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);
    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);
}

void AddGroupTen(JointFabricDatastore & store, std::optional<uint16_t> groupKeySetId)
{
    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = "group-a"_span;
    if (groupKeySetId.has_value())
    {
        addGroup.groupKeySetID.SetNonNull(*groupKeySetId);
    }
    addGroup.groupPermission = Privilege::kView;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
}

datastore::EndpointGroupIDEntryStruct MakeEndpointGroupEntry(State state, uint8_t failureCode = 0)
{
    datastore::EndpointGroupIDEntryStruct entry;
    entry.nodeID                  = 123;
    entry.endpointID              = 1;
    entry.groupID                 = 10;
    entry.statusEntry.state       = state;
    entry.statusEntry.failureCode = failureCode;
    return entry;
}

// A failed group removal is retried by RefreshNode as a removal of the real entry.
TEST_F(JointFabricDatastoreTest, RefreshRetriesFailedEndpointGroupRemovalAsRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    delegate.completeWith[SyncKind::kEndpointGroup] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitFailed);

    delegate.groupsToFetch[1] = { 10 };
    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.endpointID, 1u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());
}

TEST_F(JointFabricDatastoreTest, RefreshRetriesRecoverableEndpointGroupAdd)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    store.GetEndpointGroupIDList().push_back(
        MakeEndpointGroupEntry(State::kCommitFailed, to_underlying(Protocols::InteractionModel::Status::Timeout)));

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kPending);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, RefreshDropsUnrecoverableEndpointGroupFailure)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    store.GetEndpointGroupIDList().push_back(
        MakeEndpointGroupEntry(State::kCommitFailed, to_underlying(Protocols::InteractionModel::Status::ConstraintError)));

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());
}

// A DeletePending group entry the node still holds is sent as a removal of that entry.
TEST_F(JointFabricDatastoreTest, RefreshRetriesEndpointGroupRemovalAsRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    store.GetEndpointGroupIDList().push_back(MakeEndpointGroupEntry(State::kDeletePending));
    delegate.groupsToFetch[1] = { 10 };

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());
}

// A failed key set removal is retried by RefreshNode as a removal of the real entry.
TEST_F(JointFabricDatastoreTest, RefreshRetriesFailedKeySetRemovalAsRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, 55);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);

    delegate.completeWith[SyncKind::kNodeKeySet] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    ASSERT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitFailed);

    delegate.fetchedGroupKeySetIDs = { 55 };
    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 55u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(store.GetNodeKeySetList().empty());
}

TEST_F(JointFabricDatastoreTest, RefreshRetriesKeySetRemovalAsRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    NodeKeySetEntryType keySetEntry;
    keySetEntry.nodeID            = 123;
    keySetEntry.groupKeySetID     = 55;
    keySetEntry.statusEntry.state = State::kDeletePending;
    store.GetNodeKeySetList().push_back({ keySetEntry });
    delegate.fetchedGroupKeySetIDs = { 55 };

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(delegate.lastNodeKeySetSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 55u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(store.GetNodeKeySetList().empty());
}

// Changing a group's key set removes the old key set from the group's nodes.
TEST_F(JointFabricDatastoreTest, UpdateGroupKeySetChangeSendsRemovalOfOldKeySet)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    AddGroupTen(store, 5);
    store.GetEndpointGroupIDList().push_back(MakeEndpointGroupEntry(State::kCommitted));
    ASSERT_EQ(store.TestAddNodeKeySetEntry(10, 5, 123), CHIP_NO_ERROR);

    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 10;
    updateGroup.groupKeySetID.SetNonNull(static_cast<uint16_t>(6));
    ASSERT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(delegate.lastNodeKeySetSync.nodeID, 123u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 5u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kDeletePending);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].groupKeySetID, 6u);
}

// An unrecoverable CommitFailure is dropped, as the specification requires. If the entry was being
// removed and the node still holds it, a later refresh removes it instead of adopting it.
TEST_F(JointFabricDatastoreTest, UnrecoverableAclRemovalFailureIsRemovedAtNextRefresh)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // the node keeps the entry throughout

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    // First refresh: triage drops the entry, as specified.
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);

    // Second refresh: the node still reports the value, so it is removed.
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    for (const auto & written : delegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
    for (const auto & entry : store.GetNodeACLList())
    {
        EXPECT_FALSE(entry.ACLEntry.subjects == std::vector<uint64_t>{ 0x1111 });
    }
}

// Once the node no longer holds a tombstoned value, the tombstone is dropped: the value is adopted if
// it is later added to the node outside the datastore.
TEST_F(JointFabricDatastoreTest, UnrecoverableAclRemovalTombstoneDroppedWhenNodeIsClean)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    const auto heldAcls     = store.GetNodeACLList();
    delegate.aclListToFetch = heldAcls;

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    delegate.aclListToFetch.clear();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    delegate.aclListToFetch = heldAcls;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_TRUE(store.GetNodeACLList()[0].ACLEntry.subjects == std::vector<uint64_t>{ 0x1111 });
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitted);
}

constexpr size_t kMaxAclEntries = JointFabricDatastore::kMaxACLEntries;

// Fills the datastore's ACL list with Committed entries of other nodes, 64 per node so that each node's stored record
// fits in kMaxStoredRecordSize.
void FillAclList(JointFabricDatastore & store)
{
    ASSERT_EQ(store.AddPendingNode(0xB, "node-b"_span), CHIP_NO_ERROR);
    for (uint16_t listId = 100; store.GetNodeACLList().size() < kMaxAclEntries; ++listId)
    {
        SeedAcl(store, 0x1000 + listId / 64, listId, Privilege::kView, AuthMode::kCase, { listId }, State::kCommitted);
    }

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kManage;
    aclEntry.authMode  = AuthMode::kCase;
    ASSERT_EQ(store.AddACLToNode(0xB, aclEntry), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
}

// An entry the node holds that the full ACL list cannot adopt: the ACL write replaces the node's whole list and would
// delete it, so the refresh fails without writing.
TEST_F(JointFabricDatastoreTest, RefreshWithFullAclListDoesNotWriteNodeAcls)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    FillAclList(store);
    const auto aclsBefore = store.GetNodeACLList();

    datastore::ACLEntryStruct held;
    held.ACLEntry.privilege = Privilege::kAdminister;
    held.ACLEntry.authMode  = AuthMode::kCase;
    held.ACLEntry.subjects  = { 0x1111 };
    delegate.aclListToFetch.push_back(held);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_TRUE(delegate.aclListSyncs.empty());
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    ASSERT_EQ(store.GetNodeACLList().size(), aclsBefore.size());
    for (size_t i = 0; i < aclsBefore.size(); ++i)
    {
        EXPECT_EQ(store.GetNodeACLList()[i].nodeID, aclsBefore[i].nodeID);
        EXPECT_EQ(store.GetNodeACLList()[i].listID, aclsBefore[i].listID);
        EXPECT_EQ(store.GetNodeACLList()[i].statusEntry.state, State::kCommitted);
    }
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
}

// The node's entries whose add failed for good are dropped before the ACL write, which frees their room. With the ACL
// list full, an entry the node holds that the datastore does not is adopted into that room, and the refresh writes.
TEST_F(JointFabricDatastoreTest, RefreshWithFullAclListAdoptsIntoRoomOfDroppedEntry)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitFailed);
    store.GetNodeACLList().back().statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::ConstraintError);
    FillAclList(store);

    datastore::ACLEntryStruct held;
    held.ACLEntry.privilege = Privilege::kAdminister;
    held.ACLEntry.authMode  = AuthMode::kCase;
    held.ACLEntry.subjects  = { 0x2222 };
    delegate.aclListToFetch.push_back(held);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.aclListSyncs.size(), 1u);
    const auto & written = delegate.aclListSyncs[0].second;
    ASSERT_EQ(written.size(), 1u);
    EXPECT_EQ(written[0].privilege, Privilege::kAdminister);
    EXPECT_TRUE(written[0].subjects == std::vector<uint64_t>{ 0x2222 });

    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(store.GetNodeACLList().size(), kMaxAclEntries);
    const auto adopted = std::find_if(store.GetNodeACLList().begin(), store.GetNodeACLList().end(),
                                      [](const auto & entry) { return entry.nodeID == 123; });
    ASSERT_NE(adopted, store.GetNodeACLList().end());
    EXPECT_TRUE(adopted->ACLEntry.subjects == std::vector<uint64_t>{ 0x2222 });
    EXPECT_EQ(adopted->statusEntry.state, State::kCommitted);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// A Committed entry the node no longer holds is erased by the same refresh, so its room is free for the node's new entry.
TEST_F(JointFabricDatastoreTest, RefreshWithFullAclListReplacesAnEntryTheNodeDropped)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    FillAclList(store);

    datastore::ACLEntryStruct held;
    held.ACLEntry.privilege = Privilege::kAdminister;
    held.ACLEntry.authMode  = AuthMode::kCase;
    held.ACLEntry.subjects  = { 0x2222 };
    delegate.aclListToFetch.push_back(held);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(store.GetNodeACLList().size(), kMaxAclEntries);
    const auto adopted = std::find_if(store.GetNodeACLList().begin(), store.GetNodeACLList().end(),
                                      [](const auto & entry) { return entry.nodeID == 123; });
    ASSERT_NE(adopted, store.GetNodeACLList().end());
    EXPECT_TRUE(adopted->ACLEntry.subjects == std::vector<uint64_t>{ 0x2222 });
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// A refresh that runs out of ACL room after dropping a failed add leaves the list within its limit, and doesn't write.
TEST_F(JointFabricDatastoreTest, RefreshThatRunsOutOfAclRoomKeepsTheLimit)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitFailed);
    store.GetNodeACLList().back().statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::ConstraintError);
    FillAclList(store);

    for (uint64_t subject : { 0x2222u, 0x3333u })
    {
        datastore::ACLEntryStruct held;
        held.ACLEntry.privilege = Privilege::kAdminister;
        held.ACLEntry.authMode  = AuthMode::kCase;
        held.ACLEntry.subjects  = { subject };
        delegate.aclListToFetch.push_back(held);
    }

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_TRUE(delegate.aclListSyncs.empty());
    EXPECT_EQ(store.GetNodeACLList().size(), kMaxAclEntries);
    EXPECT_EQ(NodeState(store, 123), State::kPending);
}

// A tombstoned value the node still holds is added back to be removed if the ACL list has room. Otherwise the ACL
// write leaves the value out, which removes it as well, and the tombstone stays until the node no longer holds the
// value: if the node still holds it at a later refresh, the value is removed again instead of being adopted.
TEST_F(JointFabricDatastoreTest, RefreshWithFullAclListRemovesTombstonedValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // the node keeps the entry throughout

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(FindAcl(store, 123, 7), nullptr);

    FillAclList(store);
    const size_t aclListWrites = delegate.aclListSyncs.size();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.aclListSyncs.size(), aclListWrites + 1);
    for (const auto & written : delegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
    EXPECT_EQ(store.GetNodeACLList().size(), kMaxAclEntries);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);

    store.GetNodeACLList().pop_back();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.aclListSyncs.size(), aclListWrites + 2);
    for (const auto & written : delegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
    EXPECT_EQ(store.GetNodeACLList().size(), kMaxAclEntries - 1);
}

TEST_F(JointFabricDatastoreTest, UnrecoverableBindingRemovalFailureIsReaddedAsDeletePending)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    const auto heldBinding = store.GetEndpointBindingList()[0];
    delegate.bindingsToFetch.push_back(heldBinding);

    delegate.completeWith[SyncKind::kBinding] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveBindingFromEndpointForNode(heldBinding.listID, 123, 1), CHIP_NO_ERROR);

    // First refresh: triage drops the entry, as specified.
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_TRUE(store.GetEndpointBindingList().empty());

    // Second refresh: the node still holds the binding, so it is added back as DeletePending.
    delegate.deferKind = SyncKind::kBindingList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kDeletePending);
    for (const auto & written : delegate.bindingListSyncs.back().second)
    {
        EXPECT_FALSE(chip::app::detail::BindingEntryValueEquals(written, heldBinding));
    }

    delegate.RunDeferred();
    EXPECT_TRUE(store.GetEndpointBindingList().empty());
}

TEST_F(JointFabricDatastoreTest, UnrecoverableEndpointGroupRemovalFailureIsReaddedAsDeletePending)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    delegate.groupsToFetch[1] = { 10 };

    delegate.completeWith[SyncKind::kEndpointGroup] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());

    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());
}

TEST_F(JointFabricDatastoreTest, UnrecoverableKeySetRemovalFailureIsRemovedAtNextRefresh)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, 55);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    delegate.fetchedGroupKeySetIDs = { 55 };

    delegate.completeWith[SyncKind::kNodeKeySet] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_TRUE(store.GetNodeKeySetList().empty());

    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 55u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(store.GetNodeKeySetList().empty());
}

// Adding an entry whose removal failed cancels the removal and syncs the entry as an add.
TEST_F(JointFabricDatastoreTest, AddCancelsPendingAclRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, {}, State::kCommitted);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    ASSERT_TRUE(FindAcl(store, 123, 7)->pendingRemoval);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;
    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastAclSync);
    EXPECT_EQ(delegate.lastAclSync.listID, 7u);
    EXPECT_EQ(delegate.lastAclSync.statusEntry.state, State::kPending);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_FALSE(FindAcl(store, 123, 7)->pendingRemoval);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, AddOfTombstonedAclValueDropsTombstone)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, {}, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList();

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_TRUE(store.GetNodeACLList().empty());

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);

    // The added entry is removed, and another administrator then writes its value to the node again. With no
    // tombstone left, the refresh adopts the value as it adopts any value it did not write, instead of removing it.
    ASSERT_EQ(store.RemoveACLFromNode(store.GetNodeACLList()[0].listID, 123), CHIP_NO_ERROR);
    ASSERT_TRUE(store.GetNodeACLList().empty());

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitted);
    EXPECT_FALSE(store.GetNodeACLList()[0].pendingRemoval);
    ASSERT_FALSE(delegate.aclListSyncs.empty());
    EXPECT_EQ(delegate.aclListSyncs.back().second.size(), 1u);
}

TEST_F(JointFabricDatastoreTest, AddCancelsPendingBindingRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    const auto heldBinding = store.GetEndpointBindingList()[0];
    delegate.bindingsToFetch.push_back(heldBinding);

    delegate.completeWith[SyncKind::kBinding] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveBindingFromEndpointForNode(heldBinding.listID, 123, 1), CHIP_NO_ERROR);

    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastBindingSync);
    EXPECT_EQ(delegate.lastBindingSync.statusEntry.state, State::kPending);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kCommitted);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.bindingListSyncs.back().second.size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList().size(), 1u);
}

TEST_F(JointFabricDatastoreTest, AddCancelsPendingEndpointGroupRemoval)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    delegate.groupsToFetch[1] = { 10 };

    delegate.completeWith[SyncKind::kEndpointGroup] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kPending);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);

    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(store.GetEndpointGroupIDList().size(), 1u);
}

// An add that cancels an in-flight removal waits for it, and the removal's result no longer applies to the entry.
TEST_F(JointFabricDatastoreTest, ReAddDuringEndpointGroupRemovalRunsAfterIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kEndpointGroup;
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the removal
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kPending);

    delegate.RunDeferred(); // the add
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, FailedRemovalCancelledByReAddDoesNotMarkEndpointGroup)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kEndpointGroup;
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(Timeout)); // the removal
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);

    delegate.RunDeferred(); // the add
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, ReAddDuringNodeKeySetRemovalRunsAfterIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, 55);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);

    delegate.deferKind = SyncKind::kNodeKeySet;
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the key set removal
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kPending);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the key set add, after which the group is added
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// Group and key set syncs share the node's queue with ACL and binding syncs.
TEST_F(JointFabricDatastoreTest, GroupSyncWaitsForAclSyncOnSameNode)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);

    delegate.RunDeferred();
    EXPECT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// A group whose key set failed to reach the node is not added: the node would reject the group's key map.
TEST_F(JointFabricDatastoreTest, GroupAddWaitsForFailedKeySet)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, 55);

    delegate.completeWith[SyncKind::kNodeKeySet] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitFailed);
    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);
}

// Adds key set 11, with epoch key A, and returns it.
GroupKeySetType AddKeySetEleven(JointFabricDatastore & store)
{
    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    keySet.epochStartTime0.SetNonNull(static_cast<uint64_t>(1));
    EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    return keySet;
}

// Node 123's entry for key set 11, Pending: the next refresh of the node writes the key set.
void AddPendingKeySetElevenEntry(JointFabricDatastore & store)
{
    NodeKeySetEntryType keySetEntry;
    keySetEntry.nodeID            = 123;
    keySetEntry.groupKeySetID     = 11;
    keySetEntry.statusEntry.state = State::kPending;
    store.GetNodeKeySetList().push_back({ keySetEntry });
}

// A key set updated while the node's write of its previous value is in flight is written again once that write
// completes. The earlier write's success does not commit the entry.
TEST_F(JointFabricDatastoreTest, KeySetUpdatedDuringItsWriteIsWrittenAgain)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    GroupKeySetType keySet = AddKeySetEleven(store);
    ASSERT_EQ(store.ForceAddNodeKeySetEntry(11, 123), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kNodeKeySet;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyC));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the write of key B
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kPending);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kPending);

    delegate.RunDeferred(); // the write of key C
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
}

// UpdateKeySet does not write a key set to a node it is being removed from. If the removal is then cancelled by a
// re-add while a write from before the removal is in flight, that write's success does not commit the entry: the
// node holds the old key, and the queued sync writes the updated one.
TEST_F(JointFabricDatastoreTest, KeySetUpdatedWhileBeingRemovedIsWrittenOnReAdd)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    GroupKeySetType keySet = AddKeySetEleven(store);
    AddGroupTen(store, 11);

    // The delegate sends the key set stored when it writes a node's key set entry.
    std::vector<std::vector<uint8_t>> keysWritten;
    delegate.onSync = [&store, &delegate, &keysWritten](NodeId, SyncKind kind) {
        if (kind != SyncKind::kNodeKeySet || delegate.lastNodeKeySetSync.statusEntry.state != State::kPending)
        {
            return;
        }
        for (const auto & stored : store.GetGroupKeySetList())
        {
            if (stored.groupKeySetID == 11 && !stored.epochKey0.IsNull())
            {
                keysWritten.emplace_back(stored.epochKey0.Value().begin(), stored.epochKey0.Value().end());
            }
        }
    };

    delegate.deferKind = SyncKind::kNodeKeySet;
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the write of key A

    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_TRUE(keysWritten == (std::vector<std::vector<uint8_t>>{ KeyBytes(kEpochKeyA), KeyBytes(kEpochKeyB) }));
    ASSERT_NE(FindNodeKeySet(store, 123, 11), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 123, 11)->statusEntry.state, State::kPending);

    delegate.RunDeferred(); // the write of key B
    ASSERT_NE(FindNodeKeySet(store, 123, 11), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 123, 11)->statusEntry.state, State::kCommitted);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// A failed key set write still holds back the group add queued after it, although an update of the key set waits
// behind the group add: the node holds neither value.
TEST_F(JointFabricDatastoreTest, FailedKeySetWriteHoldsBackGroupAddDespiteQueuedUpdate)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    GroupKeySetType keySet = AddKeySetEleven(store);
    AddGroupTen(store, 11);

    delegate.deferKind = SyncKind::kNodeKeySet;
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(Timeout)); // the write of key A
    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the write of key B
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);
}

// Holds RefreshNode's key set writes, which the refresh does not wait for.
class KeySetWriteHoldingDelegate : public TrackingDelegate
{
public:
    CHIP_ERROR SyncNode(NodeId nodeId, const GroupKeySetType & groupKeySet, std::function<void(CHIP_ERROR)> onSuccess) override
    {
        heldKeySetWrites.push_back(std::move(onSuccess));
        return CHIP_NO_ERROR;
    }

    std::vector<std::function<void(CHIP_ERROR)>> heldKeySetWrites;
};

// A refresh's key set write that succeeds after the key set was updated does not commit the entry: the update's write,
// queued behind the refresh, still runs.
TEST_F(JointFabricDatastoreTest, RefreshKeySetWriteDoesNotCommitUpdateMadeDuringIt)
{
    StoredDatastore store;
    KeySetWriteHoldingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    GroupKeySetType keySet = AddKeySetEleven(store);
    AddPendingKeySetElevenEntry(store);

    // The refresh holds the node's sync queue until its ACL write completes.
    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.heldKeySetWrites.size(), 1u);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    EXPECT_FALSE(delegate.hasLastNodeKeySetSync);

    auto writeOfKeyA = std::move(delegate.heldKeySetWrites[0]);
    writeOfKeyA(CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kPending);

    delegate.RunDeferred(); // the ACL write, which ends the refresh
    EXPECT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
}

// A refresh's key set write that fails after a later write of the entry succeeded does not mark the entry.
TEST_F(JointFabricDatastoreTest, LateFailedRefreshKeySetWriteDoesNotMarkUpdatedEntry)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    GroupKeySetType keySet = AddKeySetEleven(store);
    AddPendingKeySetElevenEntry(store);

    delegate.deferKind = SyncKind::kGroupKeySet;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyB));
    ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetNodeKeySetList().size(), 1u);
    ASSERT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);

    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(Timeout)); // the refresh's write of key A
    EXPECT_EQ(store.GetNodeKeySetList()[0].statusEntry.state, State::kCommitted);
}

// A group renamed while its add is in flight is synced again once the add completes.
TEST_F(JointFabricDatastoreTest, GroupRenamedDuringItsAddIsSyncedAgain)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);

    delegate.deferKind = SyncKind::kEndpointGroup;
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 10;
    updateGroup.friendlyName.SetNonNull("group-b"_span);
    ASSERT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the add
    ASSERT_EQ(delegate.deferred.size(), 1u);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);

    delegate.RunDeferred(); // the sync of the new name
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// The kinds of the syncs issued to `nodeId`, in order.
std::vector<SyncKind> SyncKindsSentTo(const TrackingDelegate & delegate, NodeId nodeId)
{
    std::vector<SyncKind> kinds;
    for (const auto & call : delegate.syncCalls)
    {
        if (call.first == nodeId)
        {
            kinds.push_back(call.second);
        }
    }
    return kinds;
}

using SyncKinds = std::vector<SyncKind>;

// Holds the endpoint group syncs issued while holdEndpointGroupSyncs is set.
class EndpointGroupSyncHoldingDelegate : public TrackingDelegate
{
public:
    CHIP_ERROR SyncNode(NodeId nodeId, const EndpointGroupIdEntryType & endpointGroupIDEntry,
                        std::function<void(CHIP_ERROR)> onSuccess) override
    {
        if (holdEndpointGroupSyncs)
        {
            heldEndpointGroupSyncs.push_back(std::move(onSuccess));
            return CHIP_NO_ERROR;
        }
        return TrackingDelegate::SyncNode(nodeId, endpointGroupIDEntry, std::move(onSuccess));
    }

    bool holdEndpointGroupSyncs = false;
    std::vector<std::function<void(CHIP_ERROR)>> heldEndpointGroupSyncs;
};

// Starts a refresh of node 123 that retries the add of group 10, with key set 5, to endpoint 1, which failed while the
// node was offline. The delegate holds the refresh's sync of the group, which the refresh does not wait for, and defers
// the refresh's ACL write: the refresh holds the node's sync queue until that write completes.
void StartRefreshWithGroupSyncInFlight(JointFabricDatastore & store, EndpointGroupSyncHoldingDelegate & delegate)
{
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, 5);
    delegate.completeWith[SyncKind::kEndpointGroup] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    ASSERT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitFailed);

    delegate.holdEndpointGroupSyncs = true;
    delegate.deferKind              = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    delegate.holdEndpointGroupSyncs = false;
}

// A refresh's group sync that succeeds after the group was renamed does not commit the entry: the sync of the new name,
// queued behind the refresh, still runs.
TEST_F(JointFabricDatastoreTest, RefreshGroupSyncDoesNotCommitRenameMadeDuringIt)
{
    StoredDatastore store;
    EndpointGroupSyncHoldingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    StartRefreshWithGroupSyncInFlight(store, delegate);
    ASSERT_EQ(delegate.heldEndpointGroupSyncs.size(), 1u);
    ASSERT_EQ(delegate.deferred.size(), 1u); // the ACL write

    delegate.syncCalls.clear();
    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 10;
    updateGroup.friendlyName.SetNonNull("group-b"_span);
    ASSERT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);

    auto refreshGroupSync = std::move(delegate.heldEndpointGroupSyncs[0]);
    refreshGroupSync(CHIP_NO_ERROR); // the add, with the old name
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kPending);

    delegate.deferKind.reset();
    delegate.RunDeferred(); // the ACL write, which ends the refresh
    EXPECT_TRUE(SyncKindsSentTo(delegate, 123) == (SyncKinds{ SyncKind::kEndpointGroup }));
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// A refresh's group sync that fails after a later sync of the entry succeeded does not mark the entry.
TEST_F(JointFabricDatastoreTest, LateFailedRefreshGroupSyncDoesNotMarkUpdatedEntry)
{
    StoredDatastore store;
    EndpointGroupSyncHoldingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    StartRefreshWithGroupSyncInFlight(store, delegate);
    ASSERT_EQ(delegate.heldEndpointGroupSyncs.size(), 1u);
    ASSERT_EQ(delegate.deferred.size(), 1u); // the ACL write

    delegate.deferKind.reset();
    delegate.RunDeferred(); // the ACL write, which ends the refresh

    // The node's sync queue is free, so the sync of the new name runs at once and succeeds.
    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 10;
    updateGroup.friendlyName.SetNonNull("group-b"_span);
    ASSERT_EQ(store.UpdateGroup(updateGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    ASSERT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);

    auto refreshGroupSync = std::move(delegate.heldEndpointGroupSyncs[0]);
    refreshGroupSync(CHIP_IM_GLOBAL_STATUS(Timeout)); // the add, with the old name
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// Adds key sets with the given IDs and no epoch keys.
void AddKeySets(JointFabricDatastore & store, std::initializer_list<uint16_t> groupKeySetIds)
{
    for (const uint16_t groupKeySetId : groupKeySetIds)
    {
        GroupKeySetType keySet;
        keySet.groupKeySetID = groupKeySetId;
        EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    }
}

// RefreshNode syncs only the refreshing node's key set entries. Another node's entries are left to that node's own
// refreshes and queued syncs, which keep its writes and removals in order.
TEST_F(JointFabricDatastoreTest, RefreshSyncsOnlyTheRefreshingNodesKeySets)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0xB, "node-b"_span), CHIP_NO_ERROR);
    AddKeySets(store, { 55, 56, 57 });
    SeedNodeKeySet(store, 123, 55, State::kPending);
    SeedNodeKeySet(store, 0xB, 55, State::kPending);
    SeedNodeKeySet(store, 0xB, 56, State::kDeletePending);
    SeedNodeKeySet(store, 0xB, 57, State::kCommitFailed, to_underlying(Protocols::InteractionModel::Status::ConstraintError));

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    for (const auto & [nodeId, kind] : delegate.syncCalls)
    {
        EXPECT_NE(nodeId, 0xBu);
    }
    ASSERT_EQ(delegate.groupKeySetSyncs.size(), 1u);
    EXPECT_EQ(delegate.groupKeySetSyncs[0].nodeId, 123u);
    ASSERT_NE(FindNodeKeySet(store, 123, 55), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 123, 55)->statusEntry.state, State::kCommitted);

    ASSERT_NE(FindNodeKeySet(store, 0xB, 55), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 0xB, 55)->statusEntry.state, State::kPending);
    ASSERT_NE(FindNodeKeySet(store, 0xB, 56), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 0xB, 56)->statusEntry.state, State::kDeletePending);
    ASSERT_NE(FindNodeKeySet(store, 0xB, 57), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 0xB, 57)->statusEntry.state, State::kCommitFailed);
}

// RefreshNode collects the key set removals it sends before sending the first one. A removal cancelled by an add while
// an earlier removal is in flight is not sent: the add, queued behind the refresh, would otherwise be undone.
TEST_F(JointFabricDatastoreTest, RefreshDoesNotSendKeySetRemovalCancelledDuringIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddKeySets(store, { 55, 56 });
    AddGroupTen(store, 56);
    SeedNodeKeySet(store, 123, 55, State::kDeletePending);
    SeedNodeKeySet(store, 123, 56, State::kDeletePending);
    delegate.fetchedGroupKeySetIDs = { 55, 56 };

    delegate.deferKind = SyncKind::kNodeKeySet;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u); // the removal of key set 55

    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    delegate.RunDeferred();

    for (const auto & sent : delegate.nodeKeySetSyncs)
    {
        EXPECT_FALSE(sent.groupKeySetID == 56 && sent.statusEntry.state == State::kDeletePending);
    }
    EXPECT_EQ(FindNodeKeySet(store, 123, 55), nullptr);
    ASSERT_NE(FindNodeKeySet(store, 123, 56), nullptr);
    EXPECT_EQ(FindNodeKeySet(store, 123, 56)->statusEntry.state, State::kCommitted);
    ASSERT_EQ(store.GetEndpointGroupIDList().size(), 1u);
    EXPECT_EQ(store.GetEndpointGroupIDList()[0].statusEntry.state, State::kCommitted);
}

// Node 123's entry for key set 55 records a failed removal: the key set's write failed, then its group was removed
// from the node's endpoint, and KeySetRemove failed with `removalErr`.
void SetUpFailedKeySetRemoval(JointFabricDatastore & store, TrackingDelegate & delegate, CHIP_ERROR removalErr)
{
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddKeySets(store, { 55 });
    AddGroupTen(store, 55);

    delegate.completeWith[SyncKind::kNodeKeySet] = CHIP_ERROR_TIMEOUT;
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    delegate.completeWith[SyncKind::kNodeKeySet] = removalErr;
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);

    const auto * entry = FindNodeKeySet(store, 123, 55);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->statusEntry.state, State::kCommitFailed);
    EXPECT_TRUE(entry->pendingRemoval);
}

// A node answers KeySetRemove of a key set it does not hold with NOT_FOUND. RefreshNode erases a removal of a key set
// missing from the node's key-set list without sending KeySetRemove, and the node is Committed.
TEST_F(JointFabricDatastoreTest, RefreshErasesKeySetRemovalTheNodeDoesNotNeed)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpFailedKeySetRemoval(store, delegate, CHIP_IM_GLOBAL_STATUS(NotFound));

    delegate.fetchedGroupKeySetIDs.clear();
    delegate.completeWith[SyncKind::kNodeKeySet] = CHIP_IM_GLOBAL_STATUS(NotFound);
    const size_t keySetSyncsBefore               = delegate.nodeKeySetSyncs.size();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_EQ(delegate.nodeKeySetSyncs.size(), keySetSyncsBefore);
    EXPECT_EQ(FindNodeKeySet(store, 123, 55), nullptr);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// A removal of a key set the node still holds is sent.
TEST_F(JointFabricDatastoreTest, RefreshSendsKeySetRemovalTheNodeHolds)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpFailedKeySetRemoval(store, delegate, CHIP_IM_GLOBAL_STATUS(Timeout));

    delegate.fetchedGroupKeySetIDs = { 55 };
    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(delegate.lastNodeKeySetSync.groupKeySetID, 55u);
    EXPECT_EQ(delegate.lastNodeKeySetSync.statusEntry.state, State::kDeletePending);
    EXPECT_EQ(FindNodeKeySet(store, 123, 55), nullptr);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// As above when the key set is no longer in the datastore: a removal of a key set neither the datastore nor the node
// holds is erased.
TEST_F(JointFabricDatastoreTest, RefreshErasesRemovalOfKeySetNoLongerStored)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedNodeKeySet(store, 123, 55, State::kCommitFailed, to_underlying(Protocols::InteractionModel::Status::NotFound));
    store.GetNodeKeySetList().back().pendingRemoval = true;

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_TRUE(delegate.nodeKeySetSyncs.empty());
    EXPECT_EQ(FindNodeKeySet(store, 123, 55), nullptr);
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// Seeds `count` Committed ACL entries on node 123, with list IDs from 1.
void SeedAcls(JointFabricDatastore & store, uint16_t count)
{
    for (uint16_t listId = 1; listId <= count; ++listId)
    {
        SeedAcl(store, 123, listId, Privilege::kView, AuthMode::kCase, { listId }, State::kCommitted);
    }
}

// Fills node 123's sync queue: one removal in flight and the rest waiting.
void FillSyncQueue(JointFabricDatastore & store, TrackingDelegate & delegate)
{
    delegate.deferKind = SyncKind::kAcl;
    for (uint16_t listId = 1; listId <= JointFabricDatastore::kMaxQueuedNodeSyncs + 1; ++listId)
    {
        ASSERT_EQ(store.RemoveACLFromNode(listId, 123), CHIP_NO_ERROR);
    }
    ASSERT_EQ(delegate.deferred.size(), 1u);
}

// BUSY is a temporary condition that commissioners retry. The rejected command changes nothing, so the retry
// repeats it in full.
TEST_F(JointFabricDatastoreTest, RemovalWhenSyncQueueFullIsBusyAndChangesNothing)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    const uint16_t lastListId = JointFabricDatastore::kMaxQueuedNodeSyncs + 2;
    SeedAcls(store, lastListId);
    FillSyncQueue(store, delegate);

    EXPECT_EQ(store.RemoveACLFromNode(lastListId, 123), CHIP_IM_GLOBAL_STATUS(Busy));
    ASSERT_NE(FindAcl(store, 123, lastListId), nullptr);
    EXPECT_EQ(FindAcl(store, 123, lastListId)->statusEntry.state, State::kCommitted);
    EXPECT_FALSE(FindAcl(store, 123, lastListId)->pendingRemoval);

    delegate.RunDeferred();
    EXPECT_EQ(store.RemoveACLFromNode(lastListId, 123), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, lastListId), nullptr);
    EXPECT_EQ(FindAcl(store, 123, lastListId)->statusEntry.state, State::kDeletePending);
}

TEST_F(JointFabricDatastoreTest, AddWhenSyncQueueFullIsBusyAndChangesNothing)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    SeedAcls(store, JointFabricDatastore::kMaxQueuedNodeSyncs + 1);
    FillSyncQueue(store, delegate);
    const size_t aclCount = store.GetNodeACLList().size();

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kManage;
    aclEntry.authMode  = AuthMode::kCase;
    EXPECT_EQ(store.AddACLToNode(123, aclEntry), CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_EQ(store.GetNodeACLList().size(), aclCount);

    EXPECT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    EXPECT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_TRUE(store.GetEndpointBindingList().empty());

    delegate.RunDeferred();
    EXPECT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    ASSERT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kPending);
}

// Each endpoint's fetched binding list only replaces that endpoint's bindings.
TEST_F(JointFabricDatastoreTest, RefreshKeepsBindingsOnOtherEndpoints)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    for (EndpointId endpointId : { EndpointId(1), EndpointId(2) })
    {
        ASSERT_EQ(store.TestAddEndpointEntry(endpointId, 123, "ep"_span), CHIP_NO_ERROR);
        EndpointEntryType endpoint;
        endpoint.nodeID     = 123;
        endpoint.endpointID = endpointId;
        delegate.endpointsToFetch.push_back(endpoint);

        JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
        binding.group.SetValue(static_cast<GroupId>(10 + endpointId));
        ASSERT_EQ(store.AddBindingToEndpointForNode(123, endpointId, binding), CHIP_NO_ERROR);
    }
    ASSERT_EQ(store.GetEndpointBindingList().size(), 2u);
    const uint16_t listId1 = store.GetEndpointBindingList()[0].listID;
    const uint16_t listId2 = store.GetEndpointBindingList()[1].listID;
    delegate.bindingsToFetch.assign(store.GetEndpointBindingList().begin(), store.GetEndpointBindingList().end());

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetEndpointBindingList().size(), 2u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].listID, listId1);
    EXPECT_EQ(store.GetEndpointBindingList()[1].listID, listId2);
    EXPECT_EQ(delegate.bindingListSyncs.back().second.size(), 2u);
}

// Single-entry syncs rewrite the whole attribute on the node, so the datastore issues them one at a
// time per node.
TEST_F(JointFabricDatastoreTest, SecondAclSyncOnSameNodeWaitsForFirst)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    SeedAcl(store, 123, 6, Privilege::kView, AuthMode::kCase, { 0x2222 }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(6, 123), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred();
    EXPECT_EQ(delegate.deferred.size(), 1u); // the second one has now started

    delegate.RunDeferred();
    EXPECT_TRUE(store.GetNodeACLList().empty());
}

TEST_F(JointFabricDatastoreTest, AclSyncsOnDifferentNodesRunConcurrently)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0xA, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0xB, "node-b"_span), CHIP_NO_ERROR);
    SeedAcl(store, 0xA, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    SeedAcl(store, 0xB, 6, Privilege::kView, AuthMode::kCase, { 0x2222 }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 0xA), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(6, 0xB), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.deferred.size(), 2u);

    delegate.RunDeferred();
    delegate.RunDeferred();
    EXPECT_TRUE(store.GetNodeACLList().empty());
}

// Commands that name a node, endpoint, group, admin or list entry the Datastore doesn't have fail with NOT_FOUND.
TEST_F(JointFabricDatastoreTest, CommandsOnMissingEntriesReturnNotFound)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint-a"_span), CHIP_NO_ERROR);
    const CHIP_ERROR notFound = CHIP_IM_GLOBAL_STATUS(NotFound);

    EXPECT_EQ(store.RefreshNode(0x99), notFound);
    EXPECT_EQ(store.UpdateEndpointForNode(0x99, 1, "x"_span), notFound);
    EXPECT_EQ(store.UpdateEndpointForNode(123, 7, "x"_span), notFound);

    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 0x0042;
    EXPECT_EQ(store.UpdateGroup(updateGroup), notFound);
    JointFabricCluster::Commands::RemoveGroup::DecodableType removeGroup;
    removeGroup.groupID = 0x0042;
    EXPECT_EQ(store.RemoveGroup(removeGroup), notFound);

    EXPECT_EQ(store.UpdateAdmin(0x99, MakeOptional("x"_span), NullOptional), notFound);
    EXPECT_EQ(store.RemoveAdmin(0x99), notFound);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.node.SetValue(0x1111);
    binding.endpoint.SetValue(2);
    EXPECT_EQ(store.AddBindingToEndpointForNode(0x99, 1, binding), notFound);
    EXPECT_EQ(store.AddBindingToEndpointForNode(123, 7, binding), notFound);
    EXPECT_EQ(store.RemoveBindingFromEndpointForNode(1, 0x99, 1), notFound);
    EXPECT_EQ(store.RemoveBindingFromEndpointForNode(1, 123, 7), notFound);
    EXPECT_EQ(store.RemoveBindingFromEndpointForNode(1, 123, 1), notFound);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    EXPECT_EQ(store.AddACLToNode(0x99, aclEntry), notFound);
    EXPECT_EQ(store.RemoveACLFromNode(1, 0x99), notFound);
    EXPECT_EQ(store.RemoveACLFromNode(1, 123), notFound);
}

// Only one refresh runs at a time. A refresh requested while another is running gets BUSY, so the caller retries.
TEST_F(JointFabricDatastoreTest, RefreshNodeIsBusyWhileAnotherRefreshRuns)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(456, "node-b"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kPending);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(store.RefreshNode(456), CHIP_IM_GLOBAL_STATUS(Busy));

    delegate.RunDeferred();
    EXPECT_EQ(store.RefreshNode(456), CHIP_NO_ERROR);
}

TEST_F(JointFabricDatastoreTest, RefreshNodeIsBusyWhileSyncQueued)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    EXPECT_EQ(store.RefreshNode(123), CHIP_IM_GLOBAL_STATUS(Busy));

    delegate.RunDeferred();
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
}

TEST_F(JointFabricDatastoreTest, SyncQueuedDuringRefreshRunsAfterIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList();

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);

    auto aclSyncCount = [&delegate]() {
        return std::count_if(delegate.syncCalls.begin(), delegate.syncCalls.end(),
                             [](const auto & call) { return call.second == SyncKind::kAcl; });
    };
    EXPECT_EQ(aclSyncCount(), 0);

    delegate.RunDeferred();
    EXPECT_EQ(aclSyncCount(), 1);
    EXPECT_TRUE(store.GetNodeACLList().empty());
}

TEST_F(JointFabricDatastoreTest, QueuedSyncForErasedEntryFinishesQuietly)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    SeedAcl(store, 123, 6, Privilege::kView, AuthMode::kCase, { 0x2222 }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(6, 123), CHIP_NO_ERROR);
    auto & acls = store.GetNodeACLList();
    acls.erase(std::remove_if(acls.begin(), acls.end(), [](const auto & entry) { return entry.listID == 6; }), acls.end());

    delegate.RunDeferred();
    EXPECT_TRUE(delegate.deferred.empty());
    EXPECT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
}

TEST_F(JointFabricDatastoreTest, BindingSyncsSerializedPerNode)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type first;
    first.group.SetValue(10);
    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type second;
    second.group.SetValue(11);

    delegate.deferKind = SyncKind::kBinding;
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, first), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, second), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred();
    EXPECT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred();
    ASSERT_EQ(store.GetEndpointBindingList().size(), 2u);
    EXPECT_EQ(store.GetEndpointBindingList()[0].statusEntry.state, State::kCommitted);
    EXPECT_EQ(store.GetEndpointBindingList()[1].statusEntry.state, State::kCommitted);
}

// An add of an entry whose removal is in flight cancels the removal: the removal's completion does not
// erase it, and the add runs next.
TEST_F(JointFabricDatastoreTest, AddDuringInFlightAclRemovalKeepsEntry)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, {}, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);

    delegate.RunDeferred(); // the removal
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    delegate.RunDeferred(); // the add
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitted);
}

// A removal sends the full stored value: entries read from the node carry no nodeID or listID to
// match on.
TEST_F(JointFabricDatastoreTest, AclRemovalSendsFullEntryValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kOperate, AuthMode::kCase, { 0x1111 }, State::kCommitted);

    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.lastAclSyncOwned.has_value());
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kOperate);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ 0x1111 });
    EXPECT_EQ(delegate.lastAclSyncState, State::kDeletePending);
    EXPECT_FALSE(delegate.lastAclSuperseded.has_value());
}

TEST_F(JointFabricDatastoreTest, AclAddSendsNoSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.lastAclSyncOwned.has_value());
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kView);
    EXPECT_EQ(delegate.lastAclSyncState, State::kPending);
    EXPECT_FALSE(delegate.lastAclSuperseded.has_value());
}

// Group 10 with View permission, and a Group-auth ACL entry on node 123 for it.
void SetUpGroupAcl(JointFabricDatastore & store, TrackingDelegate & delegate)
{
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddGroupTen(store, std::nullopt);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kGroup, { 10 }, State::kCommitted);
}

CHIP_ERROR SetGroupTenPermission(JointFabricDatastore & store, Privilege privilege)
{
    JointFabricCluster::Commands::UpdateGroup::DecodableType updateGroup;
    updateGroup.groupID = 10;
    updateGroup.groupPermission.SetNonNull(privilege);
    return store.UpdateGroup(updateGroup);
}

// A permission change replaces the value the node holds: the sync carries the old value as superseded.
TEST_F(JointFabricDatastoreTest, AclUpdateSendsSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);

    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.lastAclSyncOwned.has_value());
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kManage);
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_EQ(delegate.LastAclSuperseded().privilege, Privilege::kView);
    EXPECT_TRUE(delegate.LastAclSuperseded().subjects == std::vector<uint64_t>{ 10 });
}

// The first of two permission changes fails: the node still holds the original value, so the second
// change replaces that one.
TEST_F(JointFabricDatastoreTest, BackToBackUpdatesKeepOldestSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kAdminister), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(0, CHIP_IM_GLOBAL_STATUS(Timeout));

    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kAdminister);
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_EQ(delegate.LastAclSuperseded().privilege, Privilege::kView);
}

// The first of two permission changes succeeds: the node now holds the intermediate value, so the second
// change replaces that one.
TEST_F(JointFabricDatastoreTest, BackToBackUpdatesReplaceTheValueTheNodeHolds)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kAdminister), CHIP_NO_ERROR);

    delegate.RunDeferred();

    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kAdminister);
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_EQ(delegate.LastAclSuperseded().privilege, Privilege::kManage);

    delegate.RunDeferred();
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
    EXPECT_EQ(FindAcl(store, 123, 7)->ACLEntry.privilege, Privilege::kAdminister);
}

TEST_F(JointFabricDatastoreTest, CommitClearsSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);

    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);

    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
    EXPECT_FALSE(FindAcl(store, 123, 7)->supersededValue.has_value());
}

// A permission change made while RefreshNode's ACL write is in flight: the write carried the old value,
// so the entry is not Committed by it, and the queued sync replaces the value the write left on the node.
TEST_F(JointFabricDatastoreTest, RefreshAclWriteDoesNotCommitUpdateMadeDuringIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);
    delegate.aclListToFetch = store.GetNodeACLList();

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);

    delegate.ResetCapturedSyncs();
    delegate.RunDeferred();

    ASSERT_TRUE(delegate.hasLastAclSync);
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kManage);
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_EQ(delegate.LastAclSuperseded().privilege, Privilege::kView);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitted);
    EXPECT_EQ(FindAcl(store, 123, 7)->ACLEntry.privilege, Privilege::kManage);
}

// UpdateGroup changes entries on every node in the group: it is rejected whole if any node's queue is full.
TEST_F(JointFabricDatastoreTest, UpdateGroupWhenSyncQueueFullIsBusyAndChangesNothing)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddGroupTen(store, std::nullopt);
    SeedAcls(store, JointFabricDatastore::kMaxQueuedNodeSyncs + 1);
    SeedAcl(store, 123, 100, Privilege::kView, AuthMode::kGroup, { 10 }, State::kCommitted);
    FillSyncQueue(store, delegate);

    EXPECT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_EQ(store.GetGroupEntries()[0].groupPermission, Privilege::kView);
    ASSERT_NE(FindAcl(store, 123, 100), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 100)->ACLEntry.privilege, Privilege::kView);
    EXPECT_EQ(FindAcl(store, 123, 100)->statusEntry.state, State::kCommitted);
}

// An entry removed while its update has not reached the node: the removal removes the old value too.
TEST_F(JointFabricDatastoreTest, RemovingEntryWithPendingUpdateSendsSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    ASSERT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitFailed);

    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    EXPECT_EQ(delegate.lastAclSyncState, State::kDeletePending);
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kManage);
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_EQ(delegate.LastAclSuperseded().privilege, Privilege::kView);
    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
}

// The node rejected an update for good and still holds the value from before it. The refresh restores the entry to
// that value instead of dropping it, so the ACL write keeps the node's grant.
TEST_F(JointFabricDatastoreTest, RefreshRestoresAclWhoseUpdateFailedForGood)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);
    delegate.aclListToFetch = store.GetNodeACLList();

    // A Group-auth entry cannot grant Administer, so the node rejects the update.
    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kAdminister), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 7), nullptr);
    ASSERT_EQ(FindAcl(store, 123, 7)->statusEntry.state, State::kCommitFailed);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    const auto * entry = FindAcl(store, 123, 7);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->statusEntry.state, State::kCommitted);
    EXPECT_EQ(entry->statusEntry.failureCode, 0u);
    EXPECT_EQ(entry->ACLEntry.privilege, Privilege::kView);
    EXPECT_FALSE(entry->supersededValue.has_value());
    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
    ASSERT_FALSE(delegate.aclListSyncs.empty());
    const auto & written = delegate.aclListSyncs.back().second;
    ASSERT_EQ(written.size(), 1u);
    EXPECT_EQ(written[0].privilege, Privilege::kView);
    EXPECT_TRUE(written[0].subjects == std::vector<uint64_t>{ 10 });
}

// The update and then the removal of an entry failed, so the node still holds the value from before the update. The
// refresh does not take the removal as done: after a failed write the entry is still being removed, and a later
// refresh removes the value instead of adopting it.
TEST_F(JointFabricDatastoreTest, RefreshKeepsRemovalWhileNodeHoldsSupersededValue)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    SetUpGroupAcl(store, delegate);
    delegate.aclListToFetch = store.GetNodeACLList(); // the node keeps the View entry until a write removes it

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(SetGroupTenPermission(store, Privilege::kManage), CHIP_NO_ERROR);
    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);

    delegate.completeWith[SyncKind::kAclList] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    const auto * entry = FindAcl(store, 123, 7);
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->pendingRemoval);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_FALSE(delegate.aclListSyncs.empty());
    EXPECT_TRUE(delegate.aclListSyncs.back().second.empty());
    EXPECT_TRUE(store.GetNodeACLList().empty());
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// Endpoints without a Groups cluster fail the group fetch. The merge for that endpoint is skipped, and
// the refresh still commits the node.
TEST_F(JointFabricDatastoreTest, RefreshCommitsNodeWhenGroupFetchFails)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    store.GetEndpointGroupIDList().push_back(MakeEndpointGroupEntry(State::kCommitted));

    delegate.fetchGroupListResult = CHIP_IM_GLOBAL_STATUS(UnsupportedCluster);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
    EXPECT_EQ(store.GetEndpointGroupIDList().size(), 1u);
}

// AddGroup 0x000A with CAT 0x2345 v1 and permission Operate; node 123 exists.
void SetUpCatGroup(JointFabricDatastore & store)
{
    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 0x000A;
    addGroup.friendlyName = "cat-group"_span;
    addGroup.groupCAT.SetNonNull(static_cast<uint16_t>(0x2345));
    addGroup.groupCATVersion.SetNonNull(static_cast<uint16_t>(1));
    addGroup.groupPermission = Privilege::kOperate;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
}

CHIP_ERROR UpdateCatGroup(JointFabricDatastore & store, std::optional<uint16_t> cat, std::optional<uint16_t> version,
                          std::optional<Privilege> permission)
{
    JointFabricCluster::Commands::UpdateGroup::DecodableType update;
    update.groupID = 0x000A;
    if (cat.has_value())
    {
        update.groupCAT.SetNonNull(*cat);
    }
    if (version.has_value())
    {
        update.groupCATVersion.SetNonNull(*version);
    }
    if (permission.has_value())
    {
        update.groupPermission.SetNonNull(*permission);
    }
    return store.UpdateGroup(update);
}

// A CAT subject is kMinCASEAuthTag | (cat << 16) | version. UpdateGroup selects it by CAT identifier
// and rewrites it to the new version.
TEST_F(JointFabricDatastoreTest, UpdateGroupRewritesCatSubjectToNewVersion)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId oldSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    const NodeId newSubject = NodeIdFromCASEAuthTag(0x2345'0002);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { oldSubject }, State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);

    ASSERT_TRUE(delegate.lastAclSyncOwned.has_value());
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ newSubject });
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_TRUE(delegate.LastAclSuperseded().subjects == std::vector<uint64_t>{ oldSubject });
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kOperate); // version-only bump
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitted);
}

// A CASE subject 0x000A is node ID 10, not group 0x000A.
TEST_F(JointFabricDatastoreTest, UpdateGroupIgnoresCaseSubjectEqualToGroupId)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x000A }, State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kAdminister), CHIP_NO_ERROR);

    EXPECT_FALSE(delegate.hasLastAclSync);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->ACLEntry.privilege, Privilege::kView);
}

TEST_F(JointFabricDatastoreTest, UpdateGroupRewritesOnCatIdentifierChange)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { NodeIdFromCASEAuthTag(0x2345'0001) }, State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, 0x3456, std::nullopt, std::nullopt), CHIP_NO_ERROR);

    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_TRUE(FindAcl(store, 123, 5)->ACLEntry.subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x3456'0001) });
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_TRUE(delegate.LastAclSuperseded().subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x2345'0001) });
}

// Matching by CAT identifier also catches an entry left at an older version.
TEST_F(JointFabricDatastoreTest, UpdateGroupRewritesEntryLeftAtOlderVersion)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { NodeIdFromCASEAuthTag(0x2345'0001) }, State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 3, std::nullopt), CHIP_NO_ERROR);

    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_TRUE(FindAcl(store, 123, 5)->ACLEntry.subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x2345'0003) });
}

TEST_F(JointFabricDatastoreTest, UpdateGroupLeavesUnrelatedSubjectsOnVersionBump)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { NodeIdFromCASEAuthTag(0x2345'0001), 0xDEADBEEF },
            State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);

    const auto * entry = FindAcl(store, 123, 5);
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->ACLEntry.subjects == (std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x2345'0002), 0xDEADBEEF }));
    EXPECT_EQ(entry->ACLEntry.privilege, Privilege::kView);
    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
}

// A permission change applies only to the group's subjects: an entry that also grants other subjects is split.
TEST_F(JointFabricDatastoreTest, UpdateGroupSplitsMixedEntryOnPermissionChange)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject, 0xDEADBEEF }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kManage), CHIP_NO_ERROR);

    // The replace of the original entry is issued first.
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ 0xDEADBEEF });
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kOperate);
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_TRUE(delegate.LastAclSuperseded().subjects == (std::vector<uint64_t>{ catSubject, 0xDEADBEEF }));

    delegate.RunDeferred();
    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ catSubject });
    EXPECT_EQ(delegate.LastAclSync().privilege, Privilege::kManage);
    EXPECT_FALSE(delegate.lastAclSuperseded.has_value());
    delegate.RunDeferred();

    ASSERT_EQ(store.GetNodeACLList().size(), 2u);
    const auto & added = store.GetNodeACLList()[1];
    EXPECT_NE(added.listID, 0u);
    EXPECT_NE(added.listID, 5u);
    EXPECT_EQ(added.statusEntry.state, State::kCommitted);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitted);
}

// The split's ListID is allocated before any change, so a failed allocation leaves the group and its ACL entries as they were.
TEST_F(JointFabricDatastoreTest, UpdateGroupSplitThatCannotGetAListIdChangesNothing)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject, 0xDEADBEEF }, State::kCommitted);

    store.mStorage.AddPoisonKey(DefaultStorageKeyAllocator::JointFabricDatastoreAnchor().KeyName());
    EXPECT_NE(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kManage), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_EQ(store.GetNodeACLList()[0].ACLEntry.privilege, Privilege::kOperate);
    EXPECT_TRUE(store.GetNodeACLList()[0].ACLEntry.subjects == (std::vector<uint64_t>{ catSubject, 0xDEADBEEF }));
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitted);
    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    EXPECT_EQ(store.GetGroupEntries()[0].groupPermission, Privilege::kOperate);
    EXPECT_TRUE(delegate.syncCalls.empty());
}

// Each split gets its own ListID: with one ListID free, two splits fail the command.
TEST_F(JointFabricDatastoreTest, UpdateGroupSplitsDoNotShareAListId)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject, 0xDEADBEEF }, State::kCommitted);
    SeedAcl(store, 123, 6, Privilege::kOperate, AuthMode::kCase, { catSubject, 0xFEEDFACE }, State::kCommitted);
    for (uint32_t id = 8; id <= UINT16_MAX; ++id)
    {
        datastore::EndpointBindingEntryStruct entry;
        entry.nodeID = 0xB;
        entry.listID = static_cast<uint16_t>(id);
        store.GetEndpointBindingList().push_back(entry);
    }
    for (uint16_t id = 1; id < 5; ++id)
    {
        datastore::EndpointBindingEntryStruct entry;
        entry.nodeID = 0xB;
        entry.listID = id;
        store.GetEndpointBindingList().push_back(entry);
    }

    EXPECT_EQ(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kManage), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_EQ(store.GetNodeACLList().size(), 2u);
    EXPECT_TRUE(delegate.syncCalls.empty());
}

// The ACL write replaces the node's whole list, so an entry that cannot be adopted for lack of a ListID ends the refresh.
TEST_F(JointFabricDatastoreTest, RefreshEndsWhenAnAdoptedAclCannotGetAListId)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    datastore::ACLEntryStruct held;
    held.ACLEntry.privilege = Privilege::kAdminister;
    held.ACLEntry.authMode  = AuthMode::kCase;
    held.ACLEntry.subjects  = { 0x2222 };
    delegate.aclListToFetch.push_back(held);

    store.mStorage.AddPoisonKey(DefaultStorageKeyAllocator::JointFabricDatastoreAnchor().KeyName());
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_TRUE(delegate.aclListSyncs.empty());
    EXPECT_TRUE(store.GetNodeACLList().empty());
    EXPECT_EQ(NodeState(store, 123), State::kPending);
}

// An entry being removed is left as it is. Splitting it would add the group's subjects back to the node in a new entry
// that the removal does not cover.
TEST_F(JointFabricDatastoreTest, UpdateGroupDoesNotSplitEntryBeingRemoved)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject, 0xDEADBEEF }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kManage), CHIP_NO_ERROR);

    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    const auto * entry = FindAcl(store, 123, 5);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->statusEntry.state, State::kDeletePending);
    EXPECT_TRUE(entry->pendingRemoval);
    EXPECT_EQ(entry->ACLEntry.privilege, Privilege::kOperate);
    EXPECT_TRUE(entry->ACLEntry.subjects == (std::vector<uint64_t>{ catSubject, 0xDEADBEEF }));
    EXPECT_FALSE(entry->supersededValue.has_value());

    delegate.RunDeferred(); // the removal
    EXPECT_TRUE(store.GetNodeACLList().empty());
    EXPECT_TRUE(delegate.deferred.empty());
}

// A removal that failed while the node was offline is still pending, and a version bump leaves the entry as it is: the
// removal is retried with the value the node holds.
TEST_F(JointFabricDatastoreTest, UpdateGroupDoesNotRewriteEntryBeingRemoved)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject }, State::kCommitted);

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    ASSERT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitFailed);
    delegate.ResetCapturedSyncs();

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);

    EXPECT_FALSE(delegate.hasLastAclSync);
    EXPECT_TRUE(delegate.deferred.empty());
    const auto * entry = FindAcl(store, 123, 5);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->statusEntry.state, State::kCommitFailed);
    EXPECT_TRUE(entry->pendingRemoval);
    EXPECT_TRUE(entry->ACLEntry.subjects == std::vector<uint64_t>{ catSubject });
    EXPECT_FALSE(entry->supersededValue.has_value());
    EXPECT_EQ(store.GetGroupEntries()[0].groupCATVersion.Value(), 2u);
}

TEST_F(JointFabricDatastoreTest, UpdateGroupStillUpdatesGroupAuthPrivilege)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kGroup, { 0x000A }, State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kManage), CHIP_NO_ERROR);

    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->ACLEntry.privilege, Privilege::kManage);
    EXPECT_TRUE(FindAcl(store, 123, 5)->ACLEntry.subjects == std::vector<uint64_t>{ 0x000A });
}

TEST_F(JointFabricDatastoreTest, UpdateGroupVersionBumpLeavesGroupAuthEntryAlone)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kGroup, { 0x000A }, State::kCommitted);

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);

    EXPECT_FALSE(delegate.hasLastAclSync);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->ACLEntry.privilege, Privilege::kView);
}

TEST_F(JointFabricDatastoreTest, UpdateGroupRejectsCatVersionZero)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);

    EXPECT_EQ(UpdateCatGroup(store, 0x3456, 0, Privilege::kManage), CHIP_IM_GLOBAL_STATUS(ConstraintError));

    const auto & group = store.GetGroupEntries()[0];
    EXPECT_EQ(group.groupCAT.Value(), 0x2345u);
    EXPECT_EQ(group.groupCATVersion.Value(), 1u);
    EXPECT_EQ(group.groupPermission, Privilege::kOperate);
}

// GroupCAT values are 1 to 65534, and a group can't take the Administrator or Anchor CAT, which the specification
// reserves.
TEST_F(JointFabricDatastoreTest, UpdateGroupRejectsReservedCatAndChangesNothing)
{
    for (const uint16_t cat : { kAdminCATIdentifier, kAnchorCATIdentifier, static_cast<uint16_t>(0) })
    {
        StoredDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        SetUpCatGroup(store);
        const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
        SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject }, State::kCommitted);

        EXPECT_EQ(UpdateCatGroup(store, cat, 2, Privilege::kManage), CHIP_IM_GLOBAL_STATUS(ConstraintError));

        ASSERT_EQ(store.GetGroupEntries().size(), 1u);
        const auto & group = store.GetGroupEntries()[0];
        EXPECT_EQ(group.groupCAT.Value(), 0x2345u);
        EXPECT_EQ(group.groupCATVersion.Value(), 1u);
        EXPECT_EQ(group.groupPermission, Privilege::kOperate);
        ASSERT_EQ(store.GetNodeACLList().size(), 1u);
        const auto * entry = FindAcl(store, 123, 5);
        ASSERT_NE(entry, nullptr);
        EXPECT_TRUE(entry->ACLEntry.subjects == std::vector<uint64_t>{ catSubject });
        EXPECT_EQ(entry->ACLEntry.privilege, Privilege::kOperate);
        EXPECT_EQ(entry->statusEntry.state, State::kCommitted);
        EXPECT_TRUE(delegate.syncCalls.empty());
    }
}

// Administrator revocation raises the GroupCATVersion of the Administrator and Anchor CAT groups, which rewrites the
// CAT subject of their ACL entries. Their GroupCAT, permission and key set can't change, and their version can't go
// down: a NOC CAT matches an ACL CAT of the same or a lower version, so a lower version would undo the revocation.
TEST_F(JointFabricDatastoreTest, UpdateGroupChangesOnlyVersionOfAdminAndAnchorCatGroups)
{
    for (const uint16_t cat : { kAdminCATIdentifier, kAnchorCATIdentifier })
    {
        StoredDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        SetUpCatGroup(store);
        auto & group = const_cast<GroupInfoEntryType &>(store.GetGroupEntries()[0]);
        group.groupCAT.SetNonNull(cat);
        group.groupPermission = Privilege::kAdminister;
        const uint32_t catV1  = (static_cast<uint32_t>(cat) << 16) | 1;
        SeedAcl(store, 123, 5, Privilege::kAdminister, AuthMode::kCase, { NodeIdFromCASEAuthTag(catV1) }, State::kCommitted);

        EXPECT_EQ(UpdateCatGroup(store, 0x3456, std::nullopt, std::nullopt), CHIP_IM_GLOBAL_STATUS(ConstraintError));
        EXPECT_EQ(UpdateCatGroup(store, std::nullopt, std::nullopt, Privilege::kManage), CHIP_IM_GLOBAL_STATUS(ConstraintError));
        JointFabricCluster::Commands::UpdateGroup::DecodableType keySetUpdate;
        keySetUpdate.groupID = 0x000A;
        keySetUpdate.groupKeySetID.SetNonNull(static_cast<uint16_t>(5));
        EXPECT_EQ(store.UpdateGroup(keySetUpdate), CHIP_IM_GLOBAL_STATUS(ConstraintError));
        EXPECT_TRUE(store.GetGroupEntries()[0].groupCATVersion == static_cast<uint16_t>(1));
        EXPECT_TRUE(delegate.syncCalls.empty());

        // A command that repeats the group's CAT and permission is a version-only update.
        EXPECT_EQ(UpdateCatGroup(store, cat, 2, Privilege::kAdminister), CHIP_NO_ERROR);

        EXPECT_TRUE(store.GetGroupEntries()[0].groupCAT == cat);
        EXPECT_TRUE(store.GetGroupEntries()[0].groupCATVersion == static_cast<uint16_t>(2));
        const auto * entry = FindAcl(store, 123, 5);
        ASSERT_NE(entry, nullptr);
        const uint32_t catV2 = (static_cast<uint32_t>(cat) << 16) | 2;
        EXPECT_TRUE(entry->ACLEntry.subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(catV2) });
        EXPECT_EQ(entry->ACLEntry.privilege, Privilege::kAdminister);

        delegate.syncCalls.clear();
        EXPECT_EQ(UpdateCatGroup(store, std::nullopt, 1, std::nullopt), CHIP_IM_GLOBAL_STATUS(ConstraintError));
        EXPECT_TRUE(store.GetGroupEntries()[0].groupCATVersion == static_cast<uint16_t>(2));
        entry = FindAcl(store, 123, 5);
        ASSERT_NE(entry, nullptr);
        EXPECT_TRUE(entry->ACLEntry.subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(catV2) });
        EXPECT_TRUE(delegate.syncCalls.empty());
    }
}

// A group can be stored with CAT version 0: ForceAddGroup, which JFAManager uses, stores the group as given. A CAT change
// that keeps that version would write an invalid CAT into the group's ACL entries.
TEST_F(JointFabricDatastoreTest, UpdateGroupRejectsCatChangeKeepingStoredVersionZero)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    ASSERT_EQ(store.GetGroupEntries().size(), 1u);
    const_cast<GroupInfoEntryType &>(store.GetGroupEntries()[0]).groupCATVersion.SetNonNull(static_cast<uint16_t>(0));
    const NodeId catSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { catSubject }, State::kCommitted);

    EXPECT_EQ(UpdateCatGroup(store, 0x3456, std::nullopt, std::nullopt), CHIP_IM_GLOBAL_STATUS(ConstraintError));

    EXPECT_EQ(store.GetGroupEntries()[0].groupCAT.Value(), 0x2345u);
    const auto * entry = FindAcl(store, 123, 5);
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->ACLEntry.subjects == std::vector<uint64_t>{ catSubject });
    EXPECT_EQ(entry->statusEntry.state, State::kCommitted);
    EXPECT_TRUE(delegate.syncCalls.empty());

    // The same change with a valid version is applied.
    EXPECT_EQ(UpdateCatGroup(store, 0x3456, 2, std::nullopt), CHIP_NO_ERROR);
    entry = FindAcl(store, 123, 5);
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->ACLEntry.subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x3456'0002) });
}

// AddGroup takes GroupCAT values 1 to 65534 other than the Administrator and Anchor CATs, and GroupCATVersion values
// 1 to 65534.
TEST_F(JointFabricDatastoreTest, AddGroupRejectsCatOrVersionOutOfRange)
{
    StoredDatastore store;
    auto addGroup = [&store](GroupId groupId, uint16_t cat, uint16_t version) {
        JointFabricCluster::Commands::AddGroup::DecodableType command;
        command.groupID      = groupId;
        command.friendlyName = "cat-group"_span;
        command.groupCAT.SetNonNull(cat);
        command.groupCATVersion.SetNonNull(version);
        command.groupPermission = Privilege::kOperate;
        return store.AddGroup(command);
    };

    EXPECT_EQ(addGroup(1, 0, 1), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(addGroup(2, kAdminCATIdentifier, 1), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(addGroup(3, kAnchorCATIdentifier, 1), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(addGroup(4, 0x2345, 0), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_EQ(addGroup(5, 0x2345, 0xFFFF), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    EXPECT_TRUE(store.GetGroupEntries().empty());

    EXPECT_EQ(addGroup(6, 0xFFFD, 0xFFFE), CHIP_NO_ERROR);
    EXPECT_EQ(store.GetGroupEntries().size(), 1u);
}

// A rewrite whose sync failed is retried by RefreshNode as a replace: the node's old subject is not adopted.
TEST_F(JointFabricDatastoreTest, FailedCatRewriteIsRetriedAsReplaceAtRefresh)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId oldSubject = NodeIdFromCASEAuthTag(0x2345'0001);
    const NodeId newSubject = NodeIdFromCASEAuthTag(0x2345'0002);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { oldSubject }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // the node holds v1 throughout

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    ASSERT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitFailed);
    ASSERT_TRUE(FindAcl(store, 123, 5)->supersededValue.has_value());

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    const auto & written = delegate.aclListSyncs.back().second;
    ASSERT_EQ(written.size(), 1u);
    EXPECT_TRUE(written[0].subjects == std::vector<uint64_t>{ newSubject });
    ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    EXPECT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitted);
}

// An update that reaches the node after the entry was updated again and marked for removal: the node now holds the value
// that update sent, and the removal removes it.
TEST_F(JointFabricDatastoreTest, RemovalRemovesValueLeftByInFlightUpdate)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { NodeIdFromCASEAuthTag(0x2345'0001) }, State::kCommitted);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 3, std::nullopt), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    delegate.RunDeferred(); // the node now holds version 2

    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastAclSyncState, State::kDeletePending);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x2345'0003) });
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_TRUE(delegate.LastAclSuperseded().subjects == std::vector<uint64_t>{ NodeIdFromCASEAuthTag(0x2345'0002) });

    delegate.RunDeferred();
    EXPECT_EQ(FindAcl(store, 123, 5), nullptr);
}

// As above, with the update written by RefreshNode: the node holds the value the refresh's ACL write sent, and the
// removal removes it.
TEST_F(JointFabricDatastoreTest, RemovalRemovesValueLeftByRefreshAclWrite)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    SetUpCatGroup(store);
    const NodeId version1 = NodeIdFromCASEAuthTag(0x2345'0001);
    const NodeId version2 = NodeIdFromCASEAuthTag(0x2345'0002);
    const NodeId version3 = NodeIdFromCASEAuthTag(0x2345'0003);
    SeedAcl(store, 123, 5, Privilege::kOperate, AuthMode::kCase, { version1 }, State::kCommitted);
    delegate.aclListToFetch = store.GetNodeACLList(); // the node holds version 1 until the refresh's write

    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 2, std::nullopt), CHIP_NO_ERROR);
    ASSERT_NE(FindAcl(store, 123, 5), nullptr);
    ASSERT_EQ(FindAcl(store, 123, 5)->statusEntry.state, State::kCommitFailed);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    ASSERT_EQ(delegate.aclListSyncs.size(), 1u);
    ASSERT_EQ(delegate.aclListSyncs[0].second.size(), 1u);
    ASSERT_TRUE(delegate.aclListSyncs[0].second[0].subjects == std::vector<uint64_t>{ version2 });

    ASSERT_EQ(UpdateCatGroup(store, std::nullopt, 3, std::nullopt), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kAcl;
    delegate.RunDeferred(); // the refresh's write: the node now holds version 2

    ASSERT_EQ(delegate.deferred.size(), 1u);
    EXPECT_EQ(delegate.lastAclSyncState, State::kDeletePending);
    EXPECT_TRUE(delegate.LastAclSync().subjects == std::vector<uint64_t>{ version3 });
    ASSERT_TRUE(delegate.lastAclSuperseded.has_value());
    EXPECT_TRUE(delegate.LastAclSuperseded().subjects == std::vector<uint64_t>{ version2 });

    delegate.RunDeferred();
    EXPECT_EQ(FindAcl(store, 123, 5), nullptr);
}

// Removing the joint fabric drops queued syncs. A sync in flight still completes, and its completion changes
// nothing: it must not start an operation queued since, which would then run alongside the one in flight.
TEST_F(JointFabricDatastoreTest, FabricRemovalIgnoresSyncCompletingAfterIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    store.SetAnchorFabricIndex(1);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 5, Privilege::kView, AuthMode::kCase, { 0x5 }, State::kCommitted);
    SeedAcl(store, 123, 6, Privilege::kView, AuthMode::kCase, { 0x6 }, State::kCommitted);

    auto aclSyncCount = [&delegate]() {
        return std::count_if(delegate.syncCalls.begin(), delegate.syncCalls.end(),
                             [](const auto & call) { return call.second == SyncKind::kAcl; });
    };

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.RemoveACLFromNode(5, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(6, 123), CHIP_NO_ERROR);
    ASSERT_EQ(aclSyncCount(), 1);

    store.OnFabricRemoved(1);

    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kView, AuthMode::kCase, { 0x7 }, State::kCommitted);
    SeedAcl(store, 123, 8, Privilege::kView, AuthMode::kCase, { 0x8 }, State::kCommitted);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveACLFromNode(8, 123), CHIP_NO_ERROR);
    EXPECT_EQ(aclSyncCount(), 2);

    delegate.RunDeferred(); // the removal of 5, from before the fabric was removed
    EXPECT_EQ(aclSyncCount(), 2);
    EXPECT_NE(FindAcl(store, 123, 7), nullptr);

    delegate.RunDeferred(); // the removal of 7
    EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
    EXPECT_EQ(aclSyncCount(), 3);
}

// A refresh in flight when the joint fabric is removed no longer blocks refreshes, and its completion does not end
// a later one.
TEST_F(JointFabricDatastoreTest, FabricRemovalDuringRefreshReleasesIt)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    store.SetAnchorFabricIndex(1);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);

    store.OnFabricRemoved(1);

    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 2u);

    delegate.RunDeferred(); // the first refresh's ACL write
    EXPECT_EQ(NodeState(store, 123), State::kPending);

    delegate.RunDeferred(); // the second refresh's ACL write
    EXPECT_EQ(NodeState(store, 123), State::kCommitted);
}

// When removing the anchor fabric, every record must be wiped and the anchor identity must be reset.
// When other fabrics are removed, nothing should happen (the datastore holds no records owned by other fabrics.)
TEST_F(JointFabricDatastoreTest, OnFabricRemovedWipesDatastoreOnlyForAnchorFabric)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);

    constexpr FabricIndex kAnchorFabric = 1;
    constexpr FabricIndex kOtherFabric  = 2;
    store.SetAnchorFabricIndex(kAnchorFabric);
    ASSERT_EQ(store.SetAnchorNodeId(0xABCD), CHIP_NO_ERROR);

    // A spread of records, including the secret-bearing group-key-set and admin (ICAC) entries.
    GroupKeySetType keySet;
    keySet.groupKeySetID = 11;
    keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
    keySet.epochKey1.SetNull();
    keySet.epochKey2.SetNull();
    ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);

    char adminName[] = "admin";
    uint8_t icac[]   = { 0x0A, 0x0B };
    AdminEntryType admin;
    admin.nodeID       = 100;
    admin.vendorID     = static_cast<VendorId>(7);
    admin.friendlyName = CharSpan(adminName, sizeof(adminName) - 1);
    admin.icac         = ByteSpan(icac);
    ASSERT_EQ(store.AddAdmin(admin), CHIP_NO_ERROR);

    ASSERT_EQ(store.AddPendingNode(123, "controller"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint"_span), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);

    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    aclEntry.authMode  = JointFabricCluster::DatastoreAccessControlEntryAuthModeEnum::kCase;
    ASSERT_EQ(store.AddACLToNode(123, aclEntry), CHIP_NO_ERROR);

    // Removing a non-anchor fabric leaves everything intact.
    store.OnFabricRemoved(kOtherFabric);
    EXPECT_EQ(store.GetGroupKeySetList().size(), 1u);
    EXPECT_EQ(store.GetAdminEntries().size(), 1u);
    EXPECT_EQ(NodeCount(store), 1u);
    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetNodeEndpointList().size(), 1u);
    EXPECT_EQ(store.GetAnchorFabricIndex(), kAnchorFabric);

    // Removing the joint (anchor) fabric wipes the datastore and resets anchor identity.
    store.OnFabricRemoved(kAnchorFabric);
    EXPECT_TRUE(store.GetGroupKeySetList().empty());
    EXPECT_TRUE(store.GetAdminEntries().empty());
    EXPECT_EQ(NodeCount(store), 0u);
    EXPECT_TRUE(store.GetNodeACLList().empty());
    EXPECT_TRUE(store.GetEndpointBindingList().empty());
    EXPECT_TRUE(store.GetNodeEndpointList().empty());
    EXPECT_EQ(store.GetAnchorFabricIndex(), kUndefinedFabricIndex);
    EXPECT_EQ(store.GetAnchorNodeId(), kUndefinedNodeId);
    for (const auto & key : store.mStorage.GetKeys())
    {
        EXPECT_NE(key.rfind("g/jfds/", 0), 0u) << key;
    }
}

// Direct unit tests for the detail::MarkEntryCommittedIfFound helper. It re-resolves an entry by a
// stable-key predicate (rather than a captured iterator/index) inside an async SyncNode completion
// and marks the matched entry kCommitted. A minimal fake entry mirrors the only field the helper
// touches (statusEntry.state), keeping these tests focused on the generic lookup/mutate contract.
namespace {

struct FakeEntry
{
    int key;
    struct
    {
        JointFabricCluster::DatastoreStateEnum state;
    } statusEntry;
};

FakeEntry MakePendingEntry(int key)
{
    return FakeEntry{ key, { JointFabricCluster::DatastoreStateEnum::kPending } };
}

auto MatchKey(int key)
{
    return [key](const FakeEntry & e) { return e.key == key; };
}

} // namespace

TEST(MarkEntryCommittedIfFoundTest, MarksMatchingEntryCommitted)
{
    std::vector<FakeEntry> entries{ MakePendingEntry(1) };

    chip::app::detail::MarkEntryCommittedIfFound(entries, MatchKey(1));

    EXPECT_EQ(entries[0].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);
}

TEST(MarkEntryCommittedIfFoundTest, LeavesNonMatchingEntriesUntouched)
{
    std::vector<FakeEntry> entries{ MakePendingEntry(1), MakePendingEntry(2), MakePendingEntry(3) };

    chip::app::detail::MarkEntryCommittedIfFound(entries, MatchKey(2));

    EXPECT_EQ(entries[0].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);
    EXPECT_EQ(entries[1].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);
    EXPECT_EQ(entries[2].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);
}

TEST(MarkEntryCommittedIfFoundTest, NoMatchIsNoOp)
{
    std::vector<FakeEntry> entries{ MakePendingEntry(1), MakePendingEntry(2) };

    chip::app::detail::MarkEntryCommittedIfFound(entries, MatchKey(99));

    EXPECT_EQ(entries[0].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);
    EXPECT_EQ(entries[1].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);
}

TEST(MarkEntryCommittedIfFoundTest, EmptyVectorIsNoOp)
{
    std::vector<FakeEntry> entries;

    // Must not dereference end(); simply does nothing on an empty vector.
    chip::app::detail::MarkEntryCommittedIfFound(entries, MatchKey(1));

    EXPECT_TRUE(entries.empty());
}

TEST(MarkEntryCommittedIfFoundTest, MarksOnlyFirstMatch)
{
    // find_if stops at the first match: a duplicate key only commits the earliest entry. Callers are
    // expected to pass predicates that uniquely identify the synced entry.
    std::vector<FakeEntry> entries{ MakePendingEntry(7), MakePendingEntry(7) };

    chip::app::detail::MarkEntryCommittedIfFound(entries, MatchKey(7));

    EXPECT_EQ(entries[0].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kCommitted);
    EXPECT_EQ(entries[1].statusEntry.state, JointFabricCluster::DatastoreStateEnum::kPending);
}

// Nodes report an empty subject or target list as null (AclStorage.cpp); the datastore sends an
// empty non-null list. The two compare equal.
TEST(AclEntryValueEqualsTest, NullListEqualsEmptyList)
{
    AclType a;
    a.privilege = Privilege::kView;
    a.authMode  = AuthMode::kCase;
    a.subjects.SetNull();
    a.targets.SetNull();

    AclType b = a;
    b.subjects.SetNonNull();
    b.targets.SetNonNull();

    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(a, b));
}

TEST(AclEntryValueEqualsTest, SubjectOrderDoesNotMatter)
{
    const uint64_t s1[] = { 0x1111, 0x2222 };
    const uint64_t s2[] = { 0x2222, 0x1111 };
    AclType a;
    a.privilege = Privilege::kView;
    a.authMode  = AuthMode::kCase;
    a.subjects.SetNonNull(s1);
    a.targets.SetNull();
    AclType b = a;
    b.subjects.SetNonNull(s2);

    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(a, b));
}

TEST(AclEntryValueEqualsTest, TargetOrderDoesNotMatter)
{
    TargetType t1[2];
    t1[0].cluster.SetNonNull(6u);
    t1[0].endpoint.SetNull();
    t1[0].deviceType.SetNull();
    t1[1].cluster.SetNull();
    t1[1].endpoint.SetNonNull(1);
    t1[1].deviceType.SetNull();
    const TargetType t2[] = { t1[1], t1[0] };

    AclType a;
    a.privilege = Privilege::kView;
    a.authMode  = AuthMode::kCase;
    a.subjects.SetNull();
    a.targets.SetNonNull(t1);
    AclType b = a;
    b.targets.SetNonNull(t2);

    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(a, b));

    b.targets.SetNonNull(Span<const TargetType>(t2, 1));
    EXPECT_FALSE(chip::app::detail::AclEntryValueEquals(a, b));
}

TEST(AclEntryValueEqualsTest, PrivilegeMatters)
{
    AclType a;
    a.privilege = Privilege::kManage;
    a.authMode  = AuthMode::kCase;
    a.subjects.SetNull();
    a.targets.SetNull();
    AclType b   = a;
    b.privilege = Privilege::kView;

    EXPECT_FALSE(chip::app::detail::AclEntryValueEquals(a, b));
}

TEST(AclEntryValueEqualsTest, SubjectsMatter)
{
    const uint64_t s1[] = { 0x1111 };
    const uint64_t s2[] = { 0x1111, 0x2222 };
    AclType a;
    a.privilege = Privilege::kView;
    a.authMode  = AuthMode::kCase;
    a.subjects.SetNonNull(s1);
    a.targets.SetNull();
    AclType b = a;
    b.subjects.SetNonNull(s2);

    EXPECT_FALSE(chip::app::detail::AclEntryValueEquals(a, b));
}

const uint64_t kSubjectX[] = { 0x1111 };
const uint64_t kSubjectY[] = { 0x2222 };
const Span<const uint64_t> kSubjectsX(kSubjectX);
const Span<const uint64_t> kSubjectsY(kSubjectY);

// Builds an ACL entry as the datastore sends it: an empty target list is non-null.
ACLEntryType MakeAclEntry(Privilege privilege, Span<const uint64_t> subjects, State state = State::kPending)
{
    ACLEntryType entry;
    entry.nodeID             = 123;
    entry.ACLEntry.privilege = privilege;
    entry.ACLEntry.authMode  = AuthMode::kCase;
    entry.ACLEntry.subjects.SetNonNull(subjects);
    entry.ACLEntry.targets.SetNonNull();
    entry.statusEntry.state = state;
    return entry;
}

AclType MakeAcl(Privilege privilege, Span<const uint64_t> subjects)
{
    return MakeAclEntry(privilege, subjects).ACLEntry;
}

TEST(ApplyAclEditTest, AddAppendsWhenAbsent)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kView, kSubjectsX) };

    const auto result = chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kManage, kSubjectsY), std::nullopt);

    ASSERT_EQ(result.size(), 2u);
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[0].ACLEntry, MakeAcl(Privilege::kView, kSubjectsX)));
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[1].ACLEntry, MakeAcl(Privilege::kManage, kSubjectsY)));
}

TEST(ApplyAclEditTest, AddIsIdempotent)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kView, kSubjectsX) };

    const auto result = chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX), std::nullopt);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[0].ACLEntry, MakeAcl(Privilege::kView, kSubjectsX)));
}

TEST(ApplyAclEditTest, ReplaceSwapsSupersededForNew)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kManage, kSubjectsX) };

    const auto result = chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX),
                                                        std::make_optional(MakeAcl(Privilege::kManage, kSubjectsX)));

    ASSERT_EQ(result.size(), 1u);
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[0].ACLEntry, MakeAcl(Privilege::kView, kSubjectsX)));
}

TEST(ApplyAclEditTest, ReplaceWithSupersededAbsentStillEnsuresNew)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kView, kSubjectsY) };

    const auto result = chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX),
                                                        std::make_optional(MakeAcl(Privilege::kManage, kSubjectsX)));

    ASSERT_EQ(result.size(), 2u);
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[0].ACLEntry, MakeAcl(Privilege::kView, kSubjectsY)));
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[1].ACLEntry, MakeAcl(Privilege::kView, kSubjectsX)));
}

TEST(ApplyAclEditTest, RemoveErasesAllEqualEntries)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kView, kSubjectsX),
                                             MakeAclEntry(Privilege::kView, kSubjectsX) };

    const auto result =
        chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX, State::kDeletePending), std::nullopt);

    EXPECT_TRUE(result.empty());
}

TEST(ApplyAclEditTest, RemoveOfAbsentEntryIsNoOp)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kView, kSubjectsY) };

    const auto result =
        chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX, State::kDeletePending), std::nullopt);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[0].ACLEntry, MakeAcl(Privilege::kView, kSubjectsY)));
}

TEST(ApplyAclEditTest, RemoveMatchesNullTargetsAgainstEmpty)
{
    auto fetched = MakeAclEntry(Privilege::kView, kSubjectsX);
    fetched.ACLEntry.targets.SetNull();
    const std::vector<ACLEntryType> current{ fetched };

    const auto result =
        chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX, State::kDeletePending), std::nullopt);

    EXPECT_TRUE(result.empty());
}

TEST(ApplyAclEditTest, RemoveLeavesUnrelatedEntries)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kView, kSubjectsX),
                                             MakeAclEntry(Privilege::kManage, kSubjectsY),
                                             MakeAclEntry(Privilege::kView, kSubjectsY) };

    const auto result =
        chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX, State::kDeletePending), std::nullopt);

    ASSERT_EQ(result.size(), 2u);
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[0].ACLEntry, MakeAcl(Privilege::kManage, kSubjectsY)));
    EXPECT_TRUE(chip::app::detail::AclEntryValueEquals(result[1].ACLEntry, MakeAcl(Privilege::kView, kSubjectsY)));
}

// An entry removed while an update was Pending: the node may still hold the superseded value.
TEST(ApplyAclEditTest, RemoveAlsoErasesSupersededValue)
{
    const std::vector<ACLEntryType> current{ MakeAclEntry(Privilege::kManage, kSubjectsX) };

    const auto result = chip::app::detail::ApplyAclEdit(current, MakeAclEntry(Privilege::kView, kSubjectsX, State::kDeletePending),
                                                        std::make_optional(MakeAcl(Privilege::kManage, kSubjectsX)));

    EXPECT_TRUE(result.empty());
}

BindingEntryType MakeBindingEntry(EndpointId endpointId, GroupId groupId, State state = State::kPending)
{
    BindingEntryType entry;
    entry.nodeID     = 123;
    entry.endpointID = endpointId;
    entry.binding.group.SetValue(groupId);
    entry.statusEntry.state = state;
    return entry;
}

TEST(ApplyBindingEditTest, AddAppendsWhenAbsent)
{
    const std::vector<BindingEntryType> current{ MakeBindingEntry(1, 10) };

    const auto result = chip::app::detail::ApplyBindingEdit(current, MakeBindingEntry(1, 11));

    ASSERT_EQ(result.size(), 2u);
    EXPECT_TRUE(chip::app::detail::BindingEntryValueEquals(result[1], MakeBindingEntry(1, 11)));
}

TEST(ApplyBindingEditTest, AddIsIdempotent)
{
    const std::vector<BindingEntryType> current{ MakeBindingEntry(1, 10) };

    const auto result = chip::app::detail::ApplyBindingEdit(current, MakeBindingEntry(1, 10));

    EXPECT_EQ(result.size(), 1u);
}

// listID does not survive the wire, so removal matches on endpointID and the binding target only.
TEST(ApplyBindingEditTest, RemoveMatchesByValue)
{
    auto fetched   = MakeBindingEntry(1, 10);
    fetched.listID = 5;
    const std::vector<BindingEntryType> current{ fetched, MakeBindingEntry(2, 10), MakeBindingEntry(1, 11) };

    auto removal      = MakeBindingEntry(1, 10, State::kDeletePending);
    removal.listID    = 9;
    const auto result = chip::app::detail::ApplyBindingEdit(current, removal);

    ASSERT_EQ(result.size(), 2u);
    EXPECT_TRUE(chip::app::detail::BindingEntryValueEquals(result[0], MakeBindingEntry(2, 10)));
    EXPECT_TRUE(chip::app::detail::BindingEntryValueEquals(result[1], MakeBindingEntry(1, 11)));
}

TEST(ApplyBindingEditTest, RemoveOfAbsentEntryIsNoOp)
{
    const std::vector<BindingEntryType> current{ MakeBindingEntry(1, 10) };

    const auto result = chip::app::detail::ApplyBindingEdit(current, MakeBindingEntry(1, 11, State::kDeletePending));

    ASSERT_EQ(result.size(), 1u);
    EXPECT_TRUE(chip::app::detail::BindingEntryValueEquals(result[0], MakeBindingEntry(1, 10)));
}

TEST_F(JointFabricDatastorePersistenceTest, NodeListSurvivesReload)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x10, "first"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x20, "second"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.UpdateNode(0x20, "renamed"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetNode(0x10, State::kCommitted), CHIP_NO_ERROR);
    }

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    const auto nodes = NodeEntries(reloaded);
    ASSERT_EQ(nodes.size(), 2u);
    EXPECT_EQ(nodes[0].nodeID, 0x10u);
    EXPECT_EQ(nodes[0].commissioningStatusEntry.state, State::kCommitted);
    ExpectCharSpanEquals(nodes[0].friendlyName, "first");
    EXPECT_EQ(nodes[1].nodeID, 0x20u);
    EXPECT_EQ(nodes[1].commissioningStatusEntry.state, State::kPending);
    ExpectCharSpanEquals(nodes[1].friendlyName, "renamed");
}

TEST_F(JointFabricDatastorePersistenceTest, RemoveNodeDeletesOnlyItsKey)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x30, "c"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.RemoveNode(0x20), CHIP_NO_ERROR);
    }
    EXPECT_TRUE(storage.HasKey(NodeListKey()));
    EXPECT_TRUE(storage.HasKey(NodeEntryKey(0x10)));
    EXPECT_FALSE(storage.HasKey(NodeEntryKey(0x20)));
    EXPECT_TRUE(storage.HasKey(NodeEntryKey(0x30)));

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    EXPECT_EQ(NodeIds(reloaded), (std::vector<NodeId>{ 0x10, 0x30 }));
}

TEST_F(JointFabricDatastorePersistenceTest, RemoveHeadMiddleAndTail)
{
    for (const NodeId removed : { NodeId(0x10), NodeId(0x20), NodeId(0x30) })
    {
        StoredDatastore store;
        ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x30, "c"_span), CHIP_NO_ERROR);

        ASSERT_EQ(store.RemoveNode(removed), CHIP_NO_ERROR);

        std::vector<NodeId> expected{ 0x10, 0x20, 0x30 };
        expected.erase(std::find(expected.begin(), expected.end(), removed));
        EXPECT_EQ(NodeIds(store), expected);
        EXPECT_FALSE(store.mStorage.HasKey(NodeEntryKey(removed)));

        // The list must stay appendable after the unlink.
        ASSERT_EQ(store.AddPendingNode(0x40, "d"_span), CHIP_NO_ERROR);
        expected.push_back(0x40);
        EXPECT_EQ(NodeIds(store), expected);
    }
}

TEST_F(JointFabricDatastorePersistenceTest, RemovingAllNodesEmptiesList)
{
    StoredDatastore store;
    ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveNode(0x10), CHIP_NO_ERROR);
    ASSERT_EQ(store.RemoveNode(0x20), CHIP_NO_ERROR);

    EXPECT_EQ(NodeCount(store), 0u);
    ASSERT_EQ(store.AddPendingNode(0x30, "c"_span), CHIP_NO_ERROR);
    EXPECT_EQ(NodeIds(store), (std::vector<NodeId>{ 0x30 }));
}

TEST_F(JointFabricDatastorePersistenceTest, AddRejectsDuplicateAndUndefinedNodeId)
{
    StoredDatastore store;
    ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);

    EXPECT_EQ(store.AddPendingNode(0x10, "again"_span), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    // kUndefinedNodeId ends the stored list, so it cannot be stored as a node.
    EXPECT_EQ(store.AddPendingNode(kUndefinedNodeId, "zero"_span), CHIP_IM_GLOBAL_STATUS(ConstraintError));

    const auto nodes = NodeEntries(store);
    ASSERT_EQ(nodes.size(), 1u);
    ExpectCharSpanEquals(nodes[0].friendlyName, "a");
}

TEST_F(JointFabricDatastorePersistenceTest, UpdateAndRemoveOfUnknownNodeFail)
{
    StoredDatastore store;
    ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);

    EXPECT_EQ(store.UpdateNode(0x99, "x"_span), CHIP_IM_GLOBAL_STATUS(NotFound));
    EXPECT_EQ(store.RemoveNode(0x99), CHIP_IM_GLOBAL_STATUS(NotFound));
    EXPECT_EQ(NodeIds(store), (std::vector<NodeId>{ 0x10 }));

    GenericDatastoreNodeInformationEntry entry;
    EXPECT_EQ(store.GetNodeEntry(0x99, entry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(JointFabricDatastorePersistenceTest, AddStopsAtMaxNodes)
{
    constexpr size_t kMaxNodes = JointFabricDatastore::kMaxNodes;
    StoredDatastore store;
    for (size_t i = 1; i <= kMaxNodes; ++i)
    {
        ASSERT_EQ(store.AddPendingNode(static_cast<NodeId>(i), "n"_span), CHIP_NO_ERROR);
    }
    EXPECT_EQ(store.AddPendingNode(static_cast<NodeId>(kMaxNodes + 1), "n"_span), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_EQ(NodeCount(store), kMaxNodes);
    EXPECT_FALSE(store.mStorage.HasKey(NodeEntryKey(kMaxNodes + 1)));
}

TEST_F(JointFabricDatastorePersistenceTest, FailedWritesLeaveListUnchangedAndDoNotNotify)
{
    StoredDatastore store;
    DummyListener listener;
    store.AddListener(listener);
    ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
    listener.Reset();

    store.mStorage.SetRejectWrites(true);
    EXPECT_NE(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
    EXPECT_NE(store.UpdateNode(0x10, "renamed"_span), CHIP_NO_ERROR);
    EXPECT_NE(store.RemoveNode(0x10), CHIP_NO_ERROR);
    store.mStorage.SetRejectWrites(false);

    EXPECT_FALSE(listener.mNotified);
    const auto nodes = NodeEntries(store);
    ASSERT_EQ(nodes.size(), 1u);
    EXPECT_EQ(nodes[0].nodeID, 0x10u);
    ExpectCharSpanEquals(nodes[0].friendlyName, "a");

    store.RemoveListener(listener);
}

TEST_F(JointFabricDatastorePersistenceTest, FailedLinkLeavesOnlyUnreachableEntry)
{
    StoredDatastore store;

    // The entry write succeeds and the list write that would link it fails.
    store.mStorage.AddPoisonKey(NodeListKey(), -1, 0);
    EXPECT_NE(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
    EXPECT_TRUE(store.mStorage.HasKey(NodeEntryKey(0x10)));
    EXPECT_EQ(NodeCount(store), 0u);
    EXPECT_EQ(NodeState(store, 0x10), State::kUnknownEnumValue);

    store.mStorage.ClearPoisonKeys();
    ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);

    // Same for a link from the current tail entry.
    store.mStorage.AddPoisonKey(NodeEntryKey(0x10), -1, 0);
    EXPECT_NE(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
    EXPECT_TRUE(store.mStorage.HasKey(NodeEntryKey(0x20)));
    EXPECT_EQ(NodeIds(store), (std::vector<NodeId>{ 0x10 }));

    store.mStorage.ClearPoisonKeys();
    ASSERT_EQ(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
    EXPECT_EQ(NodeIds(store), (std::vector<NodeId>{ 0x10, 0x20 }));
}

TEST_F(JointFabricDatastorePersistenceTest, InitRejectsBrokenLink)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);
    }
    ASSERT_EQ(storage.SyncDeleteKeyValue(NodeEntryKey(0x20).c_str()), CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    EXPECT_EQ(reloaded.Init(&storage), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
}

TEST_F(JointFabricDatastorePersistenceTest, NodeApisNeedInit)
{
    JointFabricDatastore store;
    size_t count = 0;
    EXPECT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(store.GetNodeCount(count), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(store.ForEachNodeEntry([](const GenericDatastoreNodeInformationEntry &) { return CHIP_NO_ERROR; }),
              CHIP_ERROR_INCORRECT_STATE);

    EXPECT_EQ(store.Init(nullptr), CHIP_ERROR_INVALID_ARGUMENT);

    StoredDatastore initialized;
    EXPECT_EQ(initialized.Init(&initialized.mStorage), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(JointFabricDatastorePersistenceTest, ForEachNodeEntryStopsOnCallbackError)
{
    StoredDatastore store;
    ASSERT_EQ(store.AddPendingNode(0x10, "a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(0x20, "b"_span), CHIP_NO_ERROR);

    size_t calls = 0;
    EXPECT_EQ(store.ForEachNodeEntry([&calls](const GenericDatastoreNodeInformationEntry &) {
        ++calls;
        return CHIP_ERROR_BUFFER_TOO_SMALL;
    }),
              CHIP_ERROR_BUFFER_TOO_SMALL);
    EXPECT_EQ(calls, 1u);
}

AdminEntryType MakeAdmin(NodeId nodeId, CharSpan friendlyName, ByteSpan icac)
{
    AdminEntryType admin;
    admin.nodeID       = nodeId;
    admin.vendorID     = static_cast<VendorId>(0xFFF1);
    admin.friendlyName = friendlyName;
    admin.icac         = icac;
    return admin;
}

GroupKeySetType MakeKeySet(uint16_t groupKeySetId, const EpochKey & epochKey0, uint64_t startTime0)
{
    GroupKeySetType keySet;
    keySet.groupKeySetID = groupKeySetId;
    keySet.epochKey0.SetNonNull(ByteSpan(epochKey0));
    keySet.epochStartTime0.SetNonNull(startTime0);
    keySet.epochKey1.SetNull();
    keySet.epochKey2.SetNull();
    return keySet;
}

JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType AclWithPrivilege(Privilege privilege)
{
    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = privilege;
    aclEntry.authMode  = AuthMode::kCase;
    return aclEntry;
}

JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType ViewAcl()
{
    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType aclEntry;
    aclEntry.privilege = Privilege::kView;
    aclEntry.authMode  = AuthMode::kCase;
    return aclEntry;
}

// A NodeID added again after RemoveNode doesn't inherit the removed node's entries.
TEST_F(JointFabricDatastoreTest, RemoveNodeRemovesItsEndpointBindingAndAclEntries)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    for (NodeId nodeId : { NodeId(123), NodeId(456) })
    {
        ASSERT_EQ(store.AddPendingNode(nodeId, "node"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.TestAddEndpointEntry(1, nodeId, "endpoint"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddBindingToEndpointForNode(nodeId, 1, binding), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(nodeId, AclWithPrivilege(Privilege::kView)), CHIP_NO_ERROR);
    }

    ASSERT_EQ(store.RemoveNode(123), CHIP_NO_ERROR);

    auto onlyNode456 = [](const auto & entries) {
        return !entries.empty() && std::all_of(entries.begin(), entries.end(), [](const auto & e) { return e.nodeID == 456u; });
    };
    EXPECT_TRUE(onlyNode456(store.GetNodeEndpointList()));
    EXPECT_TRUE(onlyNode456(store.GetEndpointBindingList()));
    EXPECT_TRUE(onlyNode456(store.GetNodeACLList()));

    ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
    EXPECT_EQ(store.GetNodeEndpointList().size(), 1u);
    EXPECT_EQ(store.GetEndpointBindingList().size(), 1u);
    EXPECT_EQ(store.GetNodeACLList().size(), 1u);
}

// The syncs queued for a removed node don't run. The one in flight completes without effect.
TEST_F(JointFabricDatastoreTest, RemoveNodeDropsQueuedSyncs)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kAcl;
    ASSERT_EQ(store.AddACLToNode(123, AclWithPrivilege(Privilege::kView)), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddACLToNode(123, AclWithPrivilege(Privilege::kOperate)), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.deferred.size(), 1u);
    const size_t syncsBefore = delegate.syncCalls.size();

    ASSERT_EQ(store.RemoveNode(123), CHIP_NO_ERROR);
    delegate.RunDeferred();

    EXPECT_EQ(delegate.syncCalls.size(), syncsBefore);
    EXPECT_TRUE(store.GetNodeACLList().empty());

    // The node's queue is free again.
    delegate.deferKind.reset();
    ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddACLToNode(123, AclWithPrivilege(Privilege::kView)), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.syncCalls.size(), syncsBefore + 1);
    EXPECT_EQ(store.GetNodeACLList()[0].statusEntry.state, State::kCommitted);
}

TEST_F(JointFabricDatastoreTest, RemoveNodeIsBusyWhileTheNodeIsRefreshing)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(456, "other"_span), CHIP_NO_ERROR);

    delegate.deferKind = SyncKind::kAclList;
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_EQ(store.RemoveNode(123), CHIP_IM_GLOBAL_STATUS(Busy));
    EXPECT_EQ(store.RemoveNode(456), CHIP_NO_ERROR);

    delegate.RunDeferred();
    EXPECT_EQ(store.RemoveNode(123), CHIP_NO_ERROR);
}

// Fills the binding list with Committed entries of other nodes' endpoint 1, 64 per node so that each node's stored
// record fits in kMaxStoredRecordSize.
void FillBindingList(JointFabricDatastore & store)
{
    for (uint32_t i = 0; store.GetEndpointBindingList().size() < JointFabricDatastore::kMaxEndpointBindingEntries; ++i)
    {
        datastore::EndpointBindingEntryStruct entry;
        entry.nodeID     = 0x1000 + i / 64;
        entry.endpointID = 1;
        entry.listID     = static_cast<uint16_t>(1000 + i);
        entry.binding.node.SetValue(0x10000 + i);
        entry.binding.endpoint.SetValue(1);
        entry.statusEntry.state = State::kCommitted;
        store.GetEndpointBindingList().push_back(entry);
    }
}

TEST_F(JointFabricDatastoreTest, AddsAtListLimitsReturnResourceExhausted)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    DummyListener listener;
    store.AddListener(listener);
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);

    FillBindingList(store);
    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.node.SetValue(0x1000);
    binding.endpoint.SetValue(2);
    EXPECT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_EQ(store.GetEndpointBindingList().size(), JointFabricDatastore::kMaxEndpointBindingEntries);

    JointFabricCluster::Commands::AddGroup::DecodableType addGroup;
    addGroup.groupID      = 10;
    addGroup.friendlyName = "group-a"_span;
    addGroup.groupKeySetID.SetNonNull(55);
    addGroup.groupPermission = JointFabricCluster::DatastoreAccessControlEntryPrivilegeEnum::kView;
    ASSERT_EQ(store.AddGroup(addGroup), CHIP_NO_ERROR);

    // The node lacks the group's key set, so the add needs a NodeKeySetList entry too.
    for (uint32_t i = 0; store.GetNodeKeySetList().size() < JointFabricDatastore::kMaxNodeKeySetEntries; ++i)
    {
        SeedNodeKeySet(store, static_cast<NodeId>(0x10000 + i), 55, State::kCommitted);
    }
    EXPECT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_TRUE(store.GetEndpointGroupIDList().empty());
    store.GetNodeKeySetList().clear();

    for (uint32_t i = 0; store.GetEndpointGroupIDList().size() < JointFabricDatastore::kMaxEndpointGroupIDEntries; ++i)
    {
        datastore::EndpointGroupIDEntryStruct entry;
        entry.nodeID            = static_cast<NodeId>(0x10000 + i);
        entry.endpointID        = 1;
        entry.groupID           = 10;
        entry.statusEntry.state = State::kCommitted;
        store.GetEndpointGroupIDList().push_back(entry);
    }
    EXPECT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_TRUE(store.GetNodeKeySetList().empty());

    EXPECT_FALSE(delegate.hasLastBindingSync);
    EXPECT_FALSE(delegate.hasLastEndpointGroupSync);
    EXPECT_FALSE(delegate.hasLastNodeKeySetSync);
    EXPECT_EQ(listener.mFullLists,
              (std::vector<JointFabricDatastore::DatastoreList>{ JointFabricDatastore::DatastoreList::kEndpointBindings,
                                                                 JointFabricDatastore::DatastoreList::kNodeKeySets,
                                                                 JointFabricDatastore::DatastoreList::kEndpointGroupIDs }));
    store.RemoveListener(listener);
}

TEST_F(JointFabricDatastoreTest, AdminAndGroupKeySetListsStopAtTheirLimits)
{
    StoredDatastore store;
    DummyListener listener;
    store.AddListener(listener);

    AdminEntryType admin;
    admin.vendorID     = static_cast<VendorId>(55);
    admin.friendlyName = "admin"_span;
    for (NodeId nodeId = 1; nodeId <= JointFabricDatastore::kMaxAdminNodes; ++nodeId)
    {
        admin.nodeID = nodeId;
        ASSERT_EQ(store.AddAdmin(admin), CHIP_NO_ERROR);
    }
    admin.nodeID = JointFabricDatastore::kMaxAdminNodes + 1;
    EXPECT_EQ(store.AddAdmin(admin), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_EQ(store.GetAdminEntries().size(), JointFabricDatastore::kMaxAdminNodes);

    EpochKey epochKey = kEpochKeyA;
    GroupKeySetType keySet;
    keySet.epochKey0.SetNonNull(ByteSpan(epochKey));
    for (uint16_t id = 1; id <= JointFabricDatastore::kMaxGroupKeySet; ++id)
    {
        keySet.groupKeySetID = id;
        ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);
    }
    keySet.groupKeySetID = static_cast<uint16_t>(JointFabricDatastore::kMaxGroupKeySet + 1);
    EXPECT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));
    EXPECT_EQ(store.GetGroupKeySetList().size(), JointFabricDatastore::kMaxGroupKeySet);
    EXPECT_EQ(listener.mFullLists,
              (std::vector<JointFabricDatastore::DatastoreList>{ JointFabricDatastore::DatastoreList::kAdmins,
                                                                 JointFabricDatastore::DatastoreList::kGroupKeySets }));
    store.RemoveListener(listener);
}

// The Binding write replaces the node's whole list, so a refresh that cannot adopt the node's bindings must not write.
TEST_F(JointFabricDatastoreTest, RefreshStopsWhenBindingListIsFull)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    DummyListener listener;
    store.AddListener(listener);
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);
    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType pending;
    pending.nodeID     = 123;
    pending.endpointID = 1;
    pending.listID     = 9;
    pending.binding.group.SetValue(10);
    pending.statusEntry.state = State::kPending;
    store.GetEndpointBindingList().push_back({ pending });
    FillBindingList(store);

    BindingEntryType held;
    held.nodeID     = 123;
    held.endpointID = 1;
    held.binding.node.SetValue(0x2000);
    held.binding.endpoint.SetValue(2);
    delegate.bindingsToFetch.push_back(held);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    EXPECT_TRUE(delegate.bindingListSyncs.empty());
    EXPECT_EQ(store.GetEndpointBindingList().size(), JointFabricDatastore::kMaxEndpointBindingEntries);
    EXPECT_EQ(NodeState(store, 123), State::kPending);
    EXPECT_EQ(listener.mFullLists,
              std::vector<JointFabricDatastore::DatastoreList>{ JointFabricDatastore::DatastoreList::kEndpointBindings });
    store.RemoveListener(listener);
}

// The node's binding whose add failed for good is dropped by the refresh triage, so its room is free for the node's binding.
TEST_F(JointFabricDatastoreTest, RefreshAdoptsABindingIntoRoomOfAFailedAdd)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);
    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType failed;
    failed.nodeID     = 123;
    failed.endpointID = 1;
    failed.listID     = 9;
    failed.binding.group.SetValue(10);
    failed.statusEntry.state       = State::kCommitFailed;
    failed.statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::ConstraintError);
    store.GetEndpointBindingList().push_back({ failed });
    FillBindingList(store);

    BindingEntryType held;
    held.nodeID     = 123;
    held.endpointID = 1;
    held.binding.node.SetValue(0x2000);
    held.binding.endpoint.SetValue(2);
    delegate.bindingsToFetch.push_back(held);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    const auto & bindings = store.GetEndpointBindingList();
    EXPECT_EQ(bindings.size(), JointFabricDatastore::kMaxEndpointBindingEntries);
    const auto isNode123 = [](const auto & entry) { return entry.nodeID == 123; };
    ASSERT_EQ(std::count_if(bindings.begin(), bindings.end(), isNode123), 1);
    EXPECT_TRUE(std::find_if(bindings.begin(), bindings.end(), isNode123)->binding.node.HasValue());
}

// A refresh that runs out of room after dropping a failed add leaves the list within its limit.
TEST_F(JointFabricDatastoreTest, RefreshThatRunsOutOfBindingRoomKeepsTheLimit)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);
    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType failed;
    failed.nodeID     = 123;
    failed.endpointID = 1;
    failed.listID     = 9;
    failed.binding.group.SetValue(10);
    failed.statusEntry.state       = State::kCommitFailed;
    failed.statusEntry.failureCode = to_underlying(Protocols::InteractionModel::Status::ConstraintError);
    store.GetEndpointBindingList().push_back({ failed });
    FillBindingList(store);

    for (NodeId target : { 0x2000u, 0x3000u })
    {
        BindingEntryType held;
        held.nodeID     = 123;
        held.endpointID = 1;
        held.binding.node.SetValue(target);
        held.binding.endpoint.SetValue(2);
        delegate.bindingsToFetch.push_back(held);
    }

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_TRUE(delegate.bindingListSyncs.empty());
    EXPECT_EQ(store.GetEndpointBindingList().size(), JointFabricDatastore::kMaxEndpointBindingEntries);
    EXPECT_EQ(NodeState(store, 123), State::kPending);
}

TEST_F(JointFabricDatastoreTest, RefreshReplacesABindingInAFullList)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "ep"_span), CHIP_NO_ERROR);
    EndpointEntryType endpoint;
    endpoint.nodeID     = 123;
    endpoint.endpointID = 1;
    delegate.endpointsToFetch.push_back(endpoint);

    BindingEntryType stale;
    stale.nodeID     = 123;
    stale.endpointID = 1;
    stale.listID     = 9;
    stale.binding.group.SetValue(10);
    stale.statusEntry.state = State::kCommitted;
    store.GetEndpointBindingList().push_back({ stale });
    FillBindingList(store);

    BindingEntryType held;
    held.nodeID     = 123;
    held.endpointID = 1;
    held.binding.node.SetValue(0x2000);
    held.binding.endpoint.SetValue(2);
    delegate.bindingsToFetch.push_back(held);

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    const auto & bindings = store.GetEndpointBindingList();
    EXPECT_EQ(bindings.size(), JointFabricDatastore::kMaxEndpointBindingEntries);
    const auto isNode123 = [](const auto & entry) { return entry.nodeID == 123; };
    ASSERT_EQ(std::count_if(bindings.begin(), bindings.end(), isNode123), 1);
    const auto & adopted = *std::find_if(bindings.begin(), bindings.end(), isNode123);
    EXPECT_TRUE(adopted.binding.node.HasValue());
    EXPECT_FALSE(adopted.binding.group.HasValue());
}

// A full list drops a failed removal of a value the node still holds to make room. Its tombstone outlives the merge,
// so the next refresh removes the value instead of adopting it.
TEST_F(JointFabricDatastoreTest, GroupDroppedForRoomIsRemovedLater)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    AddGroupTen(store, std::nullopt);
    ASSERT_EQ(store.AddGroupIDToEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    delegate.completeWith[SyncKind::kEndpointGroup] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveGroupIDFromEndpointForNode(123, 1, 10), CHIP_NO_ERROR);
    for (uint32_t i = 0; store.GetEndpointGroupIDList().size() < JointFabricDatastore::kMaxEndpointGroupIDEntries; ++i)
    {
        datastore::EndpointGroupIDEntryStruct entry;
        entry.nodeID            = static_cast<NodeId>(0x10000 + i);
        entry.endpointID        = 1;
        entry.groupID           = 10;
        entry.statusEntry.state = State::kCommitted;
        store.GetEndpointGroupIDList().push_back(entry);
    }
    delegate.groupsToFetch[1] = { 10, 11 };

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    auto & groups = store.GetEndpointGroupIDList();
    groups.erase(std::find_if(groups.begin(), groups.end(), [](const auto & entry) { return entry.nodeID != 123; }));
    delegate.ResetCapturedSyncs();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_TRUE(delegate.hasLastEndpointGroupSync);
    EXPECT_EQ(delegate.lastEndpointGroupSync.groupID, 10u);
    EXPECT_EQ(delegate.lastEndpointGroupSync.statusEntry.state, State::kDeletePending);
}

// Same for bindings: the failed binding write leaves the value on the node, and the next write leaves it out.
TEST_F(JointFabricDatastoreTest, BindingDroppedForRoomIsRemovedLater)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    AddEndpointOneToRefresh(store, delegate);
    JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
    binding.group.SetValue(10);
    ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
    const auto removedBinding                 = store.GetEndpointBindingList()[0];
    delegate.completeWith[SyncKind::kBinding] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveBindingFromEndpointForNode(removedBinding.listID, 123, 1), CHIP_NO_ERROR);
    FillBindingList(store);

    BindingEntryType added = removedBinding;
    added.binding.group.ClearValue();
    added.binding.node.SetValue(0x2000);
    added.binding.endpoint.SetValue(2);
    delegate.bindingsToFetch = { removedBinding, added };

    delegate.completeWith[SyncKind::kBindingList] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    auto & bindings = store.GetEndpointBindingList();
    bindings.erase(std::find_if(bindings.begin(), bindings.end(), [](const auto & entry) { return entry.nodeID != 123; }));
    const size_t bindingListWrites = delegate.bindingListSyncs.size();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.bindingListSyncs.size(), bindingListWrites + 1);
    for (const auto & written : delegate.bindingListSyncs.back().second)
    {
        EXPECT_FALSE(chip::app::detail::BindingEntryValueEquals(written, removedBinding));
    }
}

// Same for ACLs.
TEST_F(JointFabricDatastoreTest, AclDroppedForRoomIsRemovedLater)
{
    StoredDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
    delegate.aclListToFetch               = store.GetNodeACLList();
    delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
    ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
    FillAclList(store);

    datastore::ACLEntryStruct added;
    added.ACLEntry.privilege = Privilege::kAdminister;
    added.ACLEntry.authMode  = AuthMode::kCase;
    added.ACLEntry.subjects  = { 0x2222 };
    delegate.aclListToFetch.push_back(added);

    delegate.completeWith[SyncKind::kAclList] = CHIP_IM_GLOBAL_STATUS(Timeout);
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);

    auto & acls = store.GetNodeACLList();
    acls.erase(std::find_if(acls.begin(), acls.end(), [](const auto & entry) { return entry.nodeID != 123; }));
    const size_t aclListWrites = delegate.aclListSyncs.size();
    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.aclListSyncs.size(), aclListWrites + 1);
    for (const auto & written : delegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
}

TEST_F(JointFabricDatastorePersistenceTest, AnchorInfoAndStatusSurviveReload)
{
    chip::TestPersistentStorageDelegate storage;
    const uint8_t rootCA[] = { 0x30, 0x03, 0x01, 0x02, 0x03 };
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetAnchorRootCA(ByteSpan(rootCA)), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetAnchorNodeId(0xABCD), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetAnchorVendorId(static_cast<VendorId>(0xFFF2)), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetFriendlyName("anchor"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetStatus(State::kCommitted, 1234, 0), CHIP_NO_ERROR);
    }

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    EXPECT_TRUE(reloaded.GetAnchorRootCA().data_equal(ByteSpan(rootCA)));
    EXPECT_EQ(reloaded.GetAnchorNodeId(), 0xABCDu);
    EXPECT_EQ(reloaded.GetAnchorVendorId(), static_cast<VendorId>(0xFFF2));
    EXPECT_TRUE(reloaded.GetFriendlyName().data_equal("anchor"_span));
    EXPECT_EQ(reloaded.GetStatus().state, State::kCommitted);
    EXPECT_EQ(reloaded.GetStatus().updateTimestamp, 1234u);
}

TEST_F(JointFabricDatastorePersistenceTest, AdminListSurvivesReloadInOrder)
{
    chip::TestPersistentStorageDelegate storage;
    const uint8_t icacA[] = { 0x01, 0x02 };
    const uint8_t icacB[] = { 0x03, 0x04, 0x05 };
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddAdmin(MakeAdmin(0x30, "third"_span, ByteSpan(icacA))), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddAdmin(MakeAdmin(0x10, "first"_span, ByteSpan())), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddAdmin(MakeAdmin(0x20, "second"_span, ByteSpan(icacA))), CHIP_NO_ERROR);
        ASSERT_EQ(store.UpdateAdmin(0x10, MakeOptional("renamed"_span), MakeOptional(ByteSpan(icacB))), CHIP_NO_ERROR);
        ASSERT_EQ(store.RemoveAdmin(0x20), CHIP_NO_ERROR);
    }
    EXPECT_FALSE(storage.HasKey(DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(0x20).KeyName()));

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    const auto & admins = reloaded.GetAdminEntries();
    ASSERT_EQ(admins.size(), 2u);
    EXPECT_EQ(admins[0].nodeID, 0x30u);
    EXPECT_TRUE(admins[0].friendlyName.data_equal("third"_span));
    EXPECT_TRUE(admins[0].icac.data_equal(ByteSpan(icacA)));
    EXPECT_EQ(admins[1].nodeID, 0x10u);
    EXPECT_EQ(admins[1].vendorID, static_cast<VendorId>(0xFFF1));
    EXPECT_TRUE(admins[1].friendlyName.data_equal("renamed"_span));
    EXPECT_TRUE(admins[1].icac.data_equal(ByteSpan(icacB)));
}

TEST_F(JointFabricDatastorePersistenceTest, GroupKeySetListSurvivesReload)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddGroupKeySetEntry(MakeKeySet(1, kEpochKeyA, 10)), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddGroupKeySetEntry(MakeKeySet(2, kEpochKeyA, 20)), CHIP_NO_ERROR);
        auto updated = MakeKeySet(1, kEpochKeyB, 30);
        ASSERT_EQ(store.UpdateGroupKeySetEntry(updated), CHIP_NO_ERROR);
        ASSERT_EQ(store.RemoveGroupKeySetEntry(2), CHIP_NO_ERROR);
    }
    EXPECT_FALSE(storage.HasKey(DefaultStorageKeyAllocator::JointFabricDatastoreKeySetEntry(2).KeyName()));

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    const auto & keySets = reloaded.GetGroupKeySetList();
    ASSERT_EQ(keySets.size(), 1u);
    EXPECT_EQ(keySets[0].groupKeySetID, 1u);
    ASSERT_FALSE(keySets[0].epochKey0.IsNull());
    EXPECT_TRUE(keySets[0].epochKey0.Value().data_equal(ByteSpan(kEpochKeyB)));
    EXPECT_EQ(keySets[0].epochStartTime0.ValueOr(0), 30u);
    EXPECT_TRUE(keySets[0].epochKey1.IsNull());
}

// A removed entry's ListID is not given again until the IDs wrap, so a stale remove from another Administrator can't
// remove a newer entry.
TEST_F(JointFabricDatastorePersistenceTest, ListIdsAreNotReusedAfterRemoveOrReload)
{
    chip::TestPersistentStorageDelegate storage;
    uint16_t removedId = 0;
    uint16_t lastId    = 0;
    {
        JointFabricDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(123, ViewAcl()), CHIP_NO_ERROR);
        removedId = store.GetNodeACLList()[0].listID;
        ASSERT_EQ(store.RemoveACLFromNode(removedId, 123), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(123, ViewAcl()), CHIP_NO_ERROR);
        ASSERT_EQ(store.GetNodeACLList().size(), 1u);
        lastId = store.GetNodeACLList()[0].listID;
        EXPECT_NE(lastId, removedId);
    }

    JointFabricDatastore reloaded;
    TrackingDelegate delegate;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetNodeACLList().size(), 1u);
    EXPECT_EQ(reloaded.GetNodeACLList()[0].listID, lastId);

    auto operateAcl      = ViewAcl();
    operateAcl.privilege = Privilege::kOperate;
    ASSERT_EQ(reloaded.AddACLToNode(123, operateAcl), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetNodeACLList().size(), 2u);
    EXPECT_GT(reloaded.GetNodeACLList()[1].listID, lastId);
}

TEST_F(JointFabricDatastorePersistenceTest, FailedSaveLeavesDatastoreUnchanged)
{
    StoredDatastore store;
    ASSERT_EQ(store.SetAnchorNodeId(0xABCD), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddAdmin(MakeAdmin(0x10, "admin"_span, ByteSpan())), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupKeySetEntry(MakeKeySet(1, kEpochKeyA, 10)), CHIP_NO_ERROR);
    store.mStorage.SetRejectWrites(true);

    EXPECT_NE(store.SetAnchorNodeId(0x1234), CHIP_NO_ERROR);
    EXPECT_NE(store.SetStatus(State::kCommitted, 1, 0), CHIP_NO_ERROR);
    EXPECT_NE(store.AddAdmin(MakeAdmin(0x20, "other"_span, ByteSpan())), CHIP_NO_ERROR);
    EXPECT_NE(store.UpdateAdmin(0x10, MakeOptional("renamed"_span), NullOptional), CHIP_NO_ERROR);
    EXPECT_NE(store.RemoveAdmin(0x10), CHIP_NO_ERROR);
    EXPECT_NE(store.AddGroupKeySetEntry(MakeKeySet(2, kEpochKeyA, 10)), CHIP_NO_ERROR);
    EXPECT_NE(store.RemoveGroupKeySetEntry(1), CHIP_NO_ERROR);

    EXPECT_EQ(store.GetAnchorNodeId(), 0xABCDu);
    EXPECT_NE(store.GetStatus().state, State::kCommitted);
    ASSERT_EQ(store.GetAdminEntries().size(), 1u);
    EXPECT_TRUE(store.GetAdminEntries()[0].friendlyName.data_equal("admin"_span));
    ASSERT_EQ(store.GetGroupKeySetList().size(), 1u);
    EXPECT_EQ(store.GetGroupKeySetList()[0].groupKeySetID, 1u);
}

TEST_F(JointFabricDatastorePersistenceTest, AnchorFabricRemovalDeletesStoredRecords)
{
    StoredDatastore store;
    store.SetAnchorFabricIndex(1);
    ASSERT_EQ(store.SetAnchorNodeId(0xABCD), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddAdmin(MakeAdmin(0x10, "admin"_span, ByteSpan())), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddGroupKeySetEntry(MakeKeySet(1, kEpochKeyA, 10)), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint"_span), CHIP_NO_ERROR);
    ASSERT_GT(store.mStorage.GetNumKeys(), 0u);

    store.OnFabricRemoved(1);

    EXPECT_EQ(store.mStorage.GetNumKeys(), 0u);
}

TEST_F(JointFabricDatastorePersistenceTest, InitRejectsMissingAdminEntry)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddAdmin(MakeAdmin(0x10, "admin"_span, ByteSpan())), CHIP_NO_ERROR);
    }
    ASSERT_EQ(storage.SyncDeleteKeyValue(DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(0x10).KeyName()),
              CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    EXPECT_EQ(reloaded.Init(&storage), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
}

// A failed Init keeps nothing it loaded, so Init can be retried once storage is repaired.
TEST_F(JointFabricDatastorePersistenceTest, FailedInitCanBeRetried)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddAdmin(MakeAdmin(0x10, "admin-a"_span, ByteSpan())), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddAdmin(MakeAdmin(0x20, "admin-b"_span, ByteSpan())), CHIP_NO_ERROR);
    }
    const auto secondAdminKey = DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(0x20);
    uint8_t saved[256];
    uint16_t savedSize = sizeof(saved);
    ASSERT_EQ(storage.SyncGetKeyValue(secondAdminKey.KeyName(), saved, savedSize), CHIP_NO_ERROR);
    ASSERT_EQ(storage.SyncDeleteKeyValue(secondAdminKey.KeyName()), CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    EXPECT_EQ(reloaded.Init(&storage), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
    EXPECT_TRUE(reloaded.GetAdminEntries().empty());

    ASSERT_EQ(storage.SyncSetKeyValue(secondAdminKey.KeyName(), saved, savedSize), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    EXPECT_EQ(reloaded.GetAdminEntries().size(), 2u);
}

// UpdateKeySet replaces the whole key set, so a null field clears it in memory and in storage alike.
TEST_F(JointFabricDatastorePersistenceTest, UpdateKeySetClearsNullStartTimes)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        GroupKeySetType keySet;
        keySet.groupKeySetID = 5;
        keySet.epochKey0.SetNonNull(ByteSpan(kEpochKeyA));
        keySet.epochStartTime0.SetNonNull(10u);
        keySet.epochKey1.SetNonNull(ByteSpan(kEpochKeyB));
        keySet.epochStartTime1.SetNonNull(20u);
        keySet.epochKey2.SetNull();
        ASSERT_EQ(store.AddGroupKeySetEntry(keySet), CHIP_NO_ERROR);

        keySet.epochKey1.SetNull();
        keySet.epochStartTime1.SetNull();
        ASSERT_EQ(store.UpdateGroupKeySetEntry(keySet), CHIP_NO_ERROR);
        ASSERT_EQ(store.GetGroupKeySetList().size(), 1u);
        EXPECT_TRUE(store.GetGroupKeySetList()[0].epochStartTime1.IsNull());
    }

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetGroupKeySetList().size(), 1u);
    EXPECT_TRUE(reloaded.GetGroupKeySetList()[0].epochStartTime1.IsNull());
}

TEST_F(JointFabricDatastoreTest, ListIdsWrapAndSkipIdsInUse)
{
    constexpr uint16_t kFirst = 1;
    std::set<uint16_t> used{ UINT16_MAX, kFirst, 2 };
    auto inUse = [&used](uint16_t id) { return used.count(id) != 0; };

    uint16_t id = 0;
    ASSERT_TRUE(chip::app::detail::FindFreeListId(UINT16_MAX - 1, kFirst, inUse, id));
    EXPECT_EQ(id, UINT16_MAX - 1);
    ASSERT_TRUE(chip::app::detail::FindFreeListId(UINT16_MAX, kFirst, inUse, id));
    EXPECT_EQ(id, 3u);
    EXPECT_EQ(chip::app::detail::NextListId(UINT16_MAX, kFirst), kFirst);

    auto allInUse = [](uint16_t) { return true; };
    EXPECT_FALSE(chip::app::detail::FindFreeListId(kFirst, kFirst, allInUse, id));
}

TEST_F(JointFabricDatastorePersistenceTest, EndpointBindingAndAclListsSurviveReload)
{
    chip::TestPersistentStorageDelegate storage;
    uint16_t bindingListId = 0;
    uint16_t aclListId     = 0;
    {
        JointFabricDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint"_span), CHIP_NO_ERROR);
        JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
        binding.group.SetValue(10);
        ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
        const uint64_t subjects[] = { 0x1111, 0x2222 };
        AclType value;
        value.privilege = Privilege::kView;
        value.authMode  = AuthMode::kCase;
        value.subjects.SetNonNull(DataModel::List<const uint64_t>(subjects));
        uint8_t tlv[128];
        JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::DecodableType decoded;
        ASSERT_EQ(DecodeAcl(value, tlv, sizeof(tlv), decoded), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(123, decoded), CHIP_NO_ERROR);
        bindingListId = store.GetEndpointBindingList()[0].listID;
        aclListId     = store.GetNodeACLList()[0].listID;
    }

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);

    const auto & endpoints = reloaded.GetNodeEndpointList();
    ASSERT_EQ(endpoints.size(), 1u);
    EXPECT_EQ(endpoints[0].nodeID, 123u);
    EXPECT_EQ(endpoints[0].endpointID, 1u);
    EXPECT_TRUE(endpoints[0].friendlyName.data_equal("endpoint"_span));

    const auto & bindings = reloaded.GetEndpointBindingList();
    ASSERT_EQ(bindings.size(), 1u);
    EXPECT_EQ(bindings[0].listID, bindingListId);
    EXPECT_EQ(bindings[0].binding.group.ValueOr(0), 10u);
    EXPECT_EQ(bindings[0].statusEntry.state, State::kCommitted);

    const auto & acls = reloaded.GetNodeACLList();
    ASSERT_EQ(acls.size(), 1u);
    EXPECT_EQ(acls[0].listID, aclListId);
    EXPECT_EQ(acls[0].ACLEntry.privilege, Privilege::kView);
    EXPECT_TRUE(acls[0].ACLEntry.subjects == (std::vector<uint64_t>{ 0x1111, 0x2222 }));
    EXPECT_EQ(acls[0].statusEntry.state, State::kCommitted);
    EXPECT_FALSE(acls[0].pendingRemoval);
}

// A removal that is still being synced is resumed after a reboot, not forgotten.
TEST_F(JointFabricDatastorePersistenceTest, PendingRemovalSurvivesReload)
{
    chip::TestPersistentStorageDelegate storage;
    uint16_t aclListId = 0;
    {
        JointFabricDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(123, ViewAcl()), CHIP_NO_ERROR);
        aclListId          = store.GetNodeACLList()[0].listID;
        delegate.deferKind = SyncKind::kAcl;
        ASSERT_EQ(store.RemoveACLFromNode(aclListId, 123), CHIP_NO_ERROR);
        ASSERT_EQ(store.GetNodeACLList().size(), 1u);
    }

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetNodeACLList().size(), 1u);
    EXPECT_EQ(reloaded.GetNodeACLList()[0].listID, aclListId);
    EXPECT_TRUE(reloaded.GetNodeACLList()[0].pendingRemoval);
    EXPECT_EQ(reloaded.GetNodeACLList()[0].statusEntry.state, State::kDeletePending);
}

// The tombstone of a removal that failed for good survives a reboot, so the next refresh still removes the value
// instead of adopting it.
TEST_F(JointFabricDatastorePersistenceTest, AclTombstoneSurvivesReload)
{
    chip::TestPersistentStorageDelegate storage;
    TrackingDelegate delegate;
    std::vector<datastore::ACLEntryStruct> heldAcls;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
        SeedAcl(store, 123, 7, Privilege::kManage, AuthMode::kCase, { 0x1111 }, State::kCommitted);
        heldAcls                = store.GetNodeACLList();
        delegate.aclListToFetch = heldAcls;

        delegate.completeWith[SyncKind::kAcl] = CHIP_IM_GLOBAL_STATUS(ConstraintError);
        ASSERT_EQ(store.RemoveACLFromNode(7, 123), CHIP_NO_ERROR);
        ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
        EXPECT_EQ(FindAcl(store, 123, 7), nullptr);
    }

    JointFabricDatastore reloaded;
    TrackingDelegate reloadedDelegate;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.SetDelegate(&reloadedDelegate), CHIP_NO_ERROR);
    reloadedDelegate.aclListToFetch = heldAcls;
    ASSERT_EQ(reloaded.RefreshNode(123), CHIP_NO_ERROR);
    ASSERT_FALSE(reloadedDelegate.aclListSyncs.empty());
    for (const auto & written : reloadedDelegate.aclListSyncs.back().second)
    {
        EXPECT_FALSE(written.subjects == std::vector<uint64_t>{ 0x1111 });
    }
    for (const auto & entry : reloaded.GetNodeACLList())
    {
        EXPECT_FALSE(entry.ACLEntry.subjects == std::vector<uint64_t>{ 0x1111 });
    }
}

// Stores node 123 with endpoints 1 and 2, and node 456 with endpoint 3.
void StoreTwoNodesWithEndpoints(chip::TestPersistentStorageDelegate & storage)
{
    JointFabricDatastore store;
    ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(456, "node-b"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "first"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(2, 123, "second"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.TestAddEndpointEntry(3, 456, "third"_span), CHIP_NO_ERROR);
}

TEST_F(JointFabricDatastorePersistenceTest, InitDropsUnreadableNodeRecord)
{
    chip::TestPersistentStorageDelegate storage;
    StoreTwoNodesWithEndpoints(storage);
    const uint8_t garbage[] = { 0xFF };
    ASSERT_EQ(storage.SyncSetKeyValue(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ep", 123).KeyName(), garbage,
                                      sizeof(garbage)),
              CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetNodeEndpointList().size(), 1u);
    EXPECT_EQ(reloaded.GetNodeEndpointList()[0].nodeID, 456u);
}

// A record holding another node's endpoint is dropped without changing the name of that node's loaded endpoint.
TEST_F(JointFabricDatastorePersistenceTest, InitKeepsNamesWhenARecordNamesAnotherNode)
{
    chip::TestPersistentStorageDelegate storage;
    StoreTwoNodesWithEndpoints(storage);

    uint8_t buffer[128];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType record, array;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, record), CHIP_NO_ERROR);
    ASSERT_EQ(writer.StartContainer(TLV::ContextTag(1), TLV::kTLVType_Array, array), CHIP_NO_ERROR);
    EndpointEntryType misplaced;
    misplaced.nodeID       = 123;
    misplaced.endpointID   = 1;
    misplaced.friendlyName = "other"_span;
    ASSERT_EQ(misplaced.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(array), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(record), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);
    ASSERT_EQ(storage.SyncSetKeyValue(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ep", 456).KeyName(), buffer,
                                      static_cast<uint16_t>(writer.GetLengthWritten())),
              CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    const auto & endpoints = reloaded.GetNodeEndpointList();
    ASSERT_EQ(endpoints.size(), 2u);
    const auto first = std::find_if(endpoints.begin(), endpoints.end(),
                                    [](const auto & entry) { return entry.nodeID == 123 && entry.endpointID == 1; });
    ASSERT_NE(first, endpoints.end());
    EXPECT_TRUE(first->friendlyName.data_equal("first"_span));
}

// A record that holds the same endpoint twice is dropped: each endpoint has one name storage.
TEST_F(JointFabricDatastorePersistenceTest, InitDropsRecordWithARepeatedEndpoint)
{
    chip::TestPersistentStorageDelegate storage;
    StoreTwoNodesWithEndpoints(storage);

    uint8_t buffer[256];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType record, array;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, record), CHIP_NO_ERROR);
    ASSERT_EQ(writer.StartContainer(TLV::ContextTag(1), TLV::kTLVType_Array, array), CHIP_NO_ERROR);
    EndpointEntryType repeated;
    repeated.nodeID       = 123;
    repeated.endpointID   = 1;
    repeated.friendlyName = "first"_span;
    ASSERT_EQ(repeated.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    repeated.friendlyName = "a longer second name"_span;
    ASSERT_EQ(repeated.Encode(writer, TLV::AnonymousTag()), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(array), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(record), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);
    ASSERT_EQ(storage.SyncSetKeyValue(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ep", 123).KeyName(), buffer,
                                      static_cast<uint16_t>(writer.GetLengthWritten())),
              CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetNodeEndpointList().size(), 1u);
    EXPECT_EQ(reloaded.GetNodeEndpointList()[0].nodeID, 456u);
}

// RemoveNode deletes the node's stored records, so a node added again with the same NodeID starts empty after a reload.
TEST_F(JointFabricDatastorePersistenceTest, RemoveNodeDeletesItsStoredRecords)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        TrackingDelegate delegate;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
        ASSERT_EQ(store.TestAddEndpointEntry(1, 123, "endpoint"_span), CHIP_NO_ERROR);
        JointFabricCluster::Structs::DatastoreBindingTargetStruct::Type binding;
        binding.group.SetValue(10);
        ASSERT_EQ(store.AddBindingToEndpointForNode(123, 1, binding), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddACLToNode(123, ViewAcl()), CHIP_NO_ERROR);
        for (const char * list : { "ac", "bd", "ep" })
        {
            ASSERT_TRUE(storage.HasKey(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord(list, 123).KeyName()));
        }

        ASSERT_EQ(store.RemoveNode(123), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node"_span), CHIP_NO_ERROR);
    }
    for (const char * list : { "ac", "bd", "ep" })
    {
        EXPECT_FALSE(storage.HasKey(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord(list, 123).KeyName()));
    }

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    EXPECT_TRUE(reloaded.GetNodeEndpointList().empty());
    EXPECT_TRUE(reloaded.GetEndpointBindingList().empty());
    EXPECT_TRUE(reloaded.GetNodeACLList().empty());
}

// A truncated item makes the whole record unreadable, so the record is dropped instead of loading only the items before it.
TEST_F(JointFabricDatastorePersistenceTest, InitDropsRecordWithTruncatedItem)
{
    chip::TestPersistentStorageDelegate storage;
    {
        JointFabricDatastore store;
        ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
        ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    }

    uint8_t buffer[256];
    TLV::TLVWriter writer;
    writer.Init(buffer);
    TLV::TLVType record, array, item;
    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, record), CHIP_NO_ERROR);
    ASSERT_EQ(writer.StartContainer(TLV::ContextTag(1), TLV::kTLVType_Array, array), CHIP_NO_ERROR);

    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, item), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Put(TLV::ContextTag(1), static_cast<NodeId>(123)), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Put(TLV::ContextTag(2), static_cast<uint16_t>(7)), CHIP_NO_ERROR);
    JointFabricCluster::Structs::DatastoreAccessControlEntryStruct::Type value;
    value.privilege = Privilege::kView;
    value.authMode  = AuthMode::kCase;
    value.subjects.SetNull();
    value.targets.SetNull();
    ASSERT_EQ(value.Encode(writer, TLV::ContextTag(3)), CHIP_NO_ERROR);
    JointFabricCluster::Structs::DatastoreStatusEntryStruct::Type status;
    status.state = State::kCommitted;
    ASSERT_EQ(status.Encode(writer, TLV::ContextTag(4)), CHIP_NO_ERROR);
    ASSERT_EQ(writer.PutBoolean(TLV::ContextTag(6), false), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(item), CHIP_NO_ERROR);

    ASSERT_EQ(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, item), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Put(TLV::ContextTag(1), static_cast<NodeId>(123)), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(item), CHIP_NO_ERROR);

    ASSERT_EQ(writer.EndContainer(array), CHIP_NO_ERROR);
    ASSERT_EQ(writer.EndContainer(record), CHIP_NO_ERROR);
    ASSERT_EQ(writer.Finalize(), CHIP_NO_ERROR);
    ASSERT_EQ(storage.SyncSetKeyValue(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ac", 123).KeyName(), buffer,
                                      static_cast<uint16_t>(writer.GetLengthWritten())),
              CHIP_NO_ERROR);

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    EXPECT_TRUE(reloaded.GetNodeACLList().empty());
}

// A read error is not treated as a missing record, which the next PersistLists would delete.
TEST_F(JointFabricDatastorePersistenceTest, InitFailsOnStorageReadError)
{
    chip::TestPersistentStorageDelegate storage;
    StoreTwoNodesWithEndpoints(storage);
    storage.AddPoisonKey(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ep", 123).KeyName());

    JointFabricDatastore reloaded;
    EXPECT_NE(reloaded.Init(&storage), CHIP_NO_ERROR);
    EXPECT_TRUE(reloaded.GetNodeEndpointList().empty());
}

class WriteCountingStorage : public chip::TestPersistentStorageDelegate
{
public:
    CHIP_ERROR SyncSetKeyValue(const char * key, const void * value, uint16_t size) override
    {
        ++mWrites[key];
        return TestPersistentStorageDelegate::SyncSetKeyValue(key, value, size);
    }
    std::map<std::string, int> mWrites;
};

// The node is stored as Committed only after the lists the refresh changed are stored.
TEST_F(JointFabricDatastorePersistenceTest, RefreshLeavesNodePendingWhenListsCannotBeStored)
{
    class RejectingStorage : public chip::TestPersistentStorageDelegate
    {
    public:
        CHIP_ERROR SyncSetKeyValue(const char * key, const void * value, uint16_t size) override
        {
            if (mRejectedKey == key)
            {
                return CHIP_ERROR_PERSISTED_STORAGE_FAILED;
            }
            return TestPersistentStorageDelegate::SyncSetKeyValue(key, value, size);
        }
        std::string mRejectedKey;
    };

    RejectingStorage storage;
    JointFabricDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);

    datastore::ACLEntryStruct held;
    held.ACLEntry.privilege = Privilege::kAdminister;
    held.ACLEntry.authMode  = AuthMode::kCase;
    held.ACLEntry.subjects  = { 0x2222 };
    delegate.aclListToFetch.push_back(held);
    storage.mRejectedKey = DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ac", 123).KeyName();

    ASSERT_EQ(store.RefreshNode(123), CHIP_NO_ERROR);
    EXPECT_EQ(NodeState(store, 123), State::kPending);
}

// Each node's entries are stored in their own record, so removing an entry doesn't write the other nodes' records.
TEST_F(JointFabricDatastorePersistenceTest, RemovalRewritesOnlyTheNodesRecord)
{
    WriteCountingStorage storage;
    JointFabricDatastore store;
    TrackingDelegate delegate;
    ASSERT_EQ(store.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(store.SetDelegate(&delegate), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(123, "node-a"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddPendingNode(456, "node-b"_span), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddACLToNode(123, ViewAcl()), CHIP_NO_ERROR);
    ASSERT_EQ(store.AddACLToNode(456, ViewAcl()), CHIP_NO_ERROR);

    const auto & acls = store.GetNodeACLList();
    const auto acl    = std::find_if(acls.begin(), acls.end(), [](const auto & entry) { return entry.nodeID == 123; });
    ASSERT_NE(acl, acls.end());
    const uint16_t listId = acl->listID;

    storage.mWrites.clear();
    ASSERT_EQ(store.RemoveACLFromNode(listId, 123), CHIP_NO_ERROR);

    EXPECT_EQ(storage.mWrites.count(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ac", 456).KeyName()), 0u);
    EXPECT_FALSE(storage.HasKey(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord("ac", 123).KeyName()));

    JointFabricDatastore reloaded;
    ASSERT_EQ(reloaded.Init(&storage), CHIP_NO_ERROR);
    ASSERT_EQ(reloaded.GetNodeACLList().size(), 1u);
    EXPECT_EQ(reloaded.GetNodeACLList()[0].nodeID, 456u);
}

} // namespace
