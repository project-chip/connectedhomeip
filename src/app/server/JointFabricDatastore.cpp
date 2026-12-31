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

#include <app/server/JointFabricDatastore.h>

#include <lib/core/CASEAuthTag.h>
#include <lib/core/TLV.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/Iterators.h>
#include <lib/support/PersistentData.h>
#include <lib/support/TimeUtils.h>
#include <protocols/interaction_model/StatusCode.h>
#include <system/SystemClock.h>

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace chip {
namespace app {

namespace {
/**
 * True if `key` is null or exactly as long as an epoch key. Nodes reject any other length with CONSTRAINT_ERROR, which
 * RefreshNode handles by dropping the node's entry for the key set.
 */
bool IsValidEpochKey(const DataModel::Nullable<ByteSpan> & key)
{
    using EpochKeyStorage = Crypto::SensitiveDataBuffer<Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES>;
    return key.IsNull() || key.Value().size() == EpochKeyStorage::Capacity();
}

bool HasValidEpochKeys(const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet)
{
    return IsValidEpochKey(groupKeySet.epochKey0) && IsValidEpochKey(groupKeySet.epochKey1) &&
        IsValidEpochKey(groupKeySet.epochKey2);
}

CHIP_ERROR
CopyAccessControlEntry(const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::DecodableType & source,
                       datastore::AccessControlEntryStruct & destination)
{
    destination.privilege = source.privilege;
    destination.authMode  = source.authMode;
    destination.subjects.clear();
    destination.targets.clear();

    if (!source.subjects.IsNull())
    {
        auto iter = source.subjects.Value().begin();
        while (iter.Next())
        {
            destination.subjects.push_back(iter.GetValue());
        }
        ReturnErrorOnFailure(iter.GetStatus());
    }

    if (!source.targets.IsNull())
    {
        auto iter = source.targets.Value().begin();
        while (iter.Next())
        {
            destination.targets.push_back(iter.GetValue());
        }
        ReturnErrorOnFailure(iter.GetStatus());
    }
    return CHIP_NO_ERROR;
}

/**
 * True for a CommitFailed entry whose failure RefreshNode handles by removing the entry: its FailureCode, an IM
 * Status Code, is CONSTRAINT_ERROR or RESOURCE_EXHAUSTED.
 */
bool IsUnrecoverableCommitFailure(const Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type & statusEntry)
{
    if (statusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed)
    {
        return false;
    }
    const auto failureStatus = static_cast<Protocols::InteractionModel::Status>(statusEntry.failureCode);
    return failureStatus == Protocols::InteractionModel::Status::ConstraintError ||
        failureStatus == Protocols::InteractionModel::Status::ResourceExhausted;
}

/**
 * True if a command may give a group `groupCat`: null, or 1 to 65534 other than the Administrator and Anchor CATs, which
 * AddGroup and UpdateGroup reject with CONSTRAINT_ERROR (Matter Core R1.4.2 11.24.7.4, 11.24.7.5).
 */
bool IsAssignableGroupCat(const DataModel::Nullable<uint16_t> & groupCat)
{
    return groupCat.IsNull() ||
        (groupCat.Value() != 0 && groupCat.Value() != kAdminCATIdentifier && groupCat.Value() != kAnchorCATIdentifier);
}

template <typename T>
void PushTombstone(std::vector<T> & tombstones, T tombstone, size_t capacity)
{
    if (tombstones.size() >= capacity)
    {
        ChipLogError(AppServer, "Removal tombstone list full; discarding the oldest tombstone");
        tombstones.erase(tombstones.begin());
    }
    tombstones.push_back(std::move(tombstone));
}

/**
 * Returns a view of `value` in the cluster's type. The view is valid only while `value` is unchanged.
 */
Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type
EncodeAccessControlEntry(const datastore::AccessControlEntryStruct & value)
{
    Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type encoded;
    encoded.authMode  = value.authMode;
    encoded.privilege = value.privilege;
    encoded.subjects  = DataModel::List<const uint64_t>(value.subjects.data(), value.subjects.size());
    encoded.targets   = DataModel::List<const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlTargetStruct::Type>(
        value.targets.data(), value.targets.size());
    return encoded;
}

uint64_t StoredValueHash(ByteSpan value)
{
    // FNV-1a. 0 is reserved for a value that isn't stored.
    uint64_t hash = 14695981039346656037ull;
    for (uint8_t byte : value)
    {
        hash = (hash ^ byte) * 1099511628211ull;
    }
    return hash == 0 ? 1 : hash;
}

CHIP_ERROR DecodeStoredAccessControlEntry(TLV::TLVReader & reader, datastore::AccessControlEntryStruct & value)
{
    Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::DecodableType decoded;
    ReturnErrorOnFailure(decoded.Decode(reader));
    return CopyAccessControlEntry(decoded, value);
}

namespace StoredAclTag {
constexpr TLV::Tag kNodeId         = TLV::ContextTag(1);
constexpr TLV::Tag kListId         = TLV::ContextTag(2);
constexpr TLV::Tag kValue          = TLV::ContextTag(3);
constexpr TLV::Tag kStatus         = TLV::ContextTag(4);
constexpr TLV::Tag kSuperseded     = TLV::ContextTag(5);
constexpr TLV::Tag kPendingRemoval = TLV::ContextTag(6);
} // namespace StoredAclTag

CHIP_ERROR EncodeStoredAcl(TLV::TLVWriter & writer, const datastore::ACLEntryStruct & entry)
{
    TLV::TLVType container;
    ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, container));
    ReturnErrorOnFailure(writer.Put(StoredAclTag::kNodeId, entry.nodeID));
    ReturnErrorOnFailure(writer.Put(StoredAclTag::kListId, entry.listID));
    ReturnErrorOnFailure(EncodeAccessControlEntry(entry.ACLEntry).Encode(writer, StoredAclTag::kValue));
    ReturnErrorOnFailure(entry.statusEntry.Encode(writer, StoredAclTag::kStatus));
    if (entry.supersededValue.has_value())
    {
        ReturnErrorOnFailure(EncodeAccessControlEntry(*entry.supersededValue).Encode(writer, StoredAclTag::kSuperseded));
    }
    ReturnErrorOnFailure(writer.PutBoolean(StoredAclTag::kPendingRemoval, entry.pendingRemoval));
    return writer.EndContainer(container);
}

CHIP_ERROR DecodeStoredAcl(TLV::TLVReader & reader, datastore::ACLEntryStruct & entry)
{
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
    TLV::TLVType container;
    ReturnErrorOnFailure(reader.EnterContainer(container));
    ReturnErrorOnFailure(reader.Next(StoredAclTag::kNodeId));
    ReturnErrorOnFailure(reader.Get(entry.nodeID));
    ReturnErrorOnFailure(reader.Next(StoredAclTag::kListId));
    ReturnErrorOnFailure(reader.Get(entry.listID));
    ReturnErrorOnFailure(reader.Next(StoredAclTag::kValue));
    ReturnErrorOnFailure(DecodeStoredAccessControlEntry(reader, entry.ACLEntry));
    ReturnErrorOnFailure(reader.Next(StoredAclTag::kStatus));
    ReturnErrorOnFailure(entry.statusEntry.Decode(reader));
    ReturnErrorOnFailure(reader.Next());
    if (reader.GetTag() == StoredAclTag::kSuperseded)
    {
        datastore::AccessControlEntryStruct superseded;
        ReturnErrorOnFailure(DecodeStoredAccessControlEntry(reader, superseded));
        entry.supersededValue = std::move(superseded);
        ReturnErrorOnFailure(reader.Next());
    }
    VerifyOrReturnError(reader.GetTag() == StoredAclTag::kPendingRemoval, CHIP_ERROR_INVALID_TLV_TAG);
    ReturnErrorOnFailure(reader.Get(entry.pendingRemoval));
    return reader.ExitContainer(container);
}

namespace StoredAclTombstoneTag {
constexpr TLV::Tag kNodeId     = TLV::ContextTag(1);
constexpr TLV::Tag kValue      = TLV::ContextTag(2);
constexpr TLV::Tag kSuperseded = TLV::ContextTag(3);
} // namespace StoredAclTombstoneTag

namespace StoredBindingTag {
constexpr TLV::Tag kEntry          = TLV::ContextTag(1);
constexpr TLV::Tag kPendingRemoval = TLV::ContextTag(2);
} // namespace StoredBindingTag

using BindingEntryType = Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type;

CHIP_ERROR EncodeStoredBinding(TLV::TLVWriter & writer, const datastore::EndpointBindingEntryStruct & entry)
{
    TLV::TLVType container;
    ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, container));
    ReturnErrorOnFailure(static_cast<const BindingEntryType &>(entry).Encode(writer, StoredBindingTag::kEntry));
    ReturnErrorOnFailure(writer.PutBoolean(StoredBindingTag::kPendingRemoval, entry.pendingRemoval));
    return writer.EndContainer(container);
}

CHIP_ERROR DecodeStoredBinding(TLV::TLVReader & reader, datastore::EndpointBindingEntryStruct & entry)
{
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
    TLV::TLVType container;
    ReturnErrorOnFailure(reader.EnterContainer(container));
    ReturnErrorOnFailure(reader.Next(StoredBindingTag::kEntry));
    ReturnErrorOnFailure(static_cast<BindingEntryType &>(entry).Decode(reader));
    ReturnErrorOnFailure(reader.Next(StoredBindingTag::kPendingRemoval));
    ReturnErrorOnFailure(reader.Get(entry.pendingRemoval));
    return reader.ExitContainer(container);
}

// Stores an entry of a generated struct type in the cluster's encoding.
template <typename Entry>
CHIP_ERROR EncodeStoredStruct(TLV::TLVWriter & writer, const Entry & entry)
{
    return entry.Encode(writer, TLV::AnonymousTag());
}

template <typename Entry>
CHIP_ERROR DecodeStoredStruct(TLV::TLVReader & reader, Entry & entry)
{
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
    return entry.Decode(reader);
}

} // namespace

namespace {

using AdminEntryType  = Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type;
using GroupKeySetType = Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type;

/**
 * IDs of the entries of a list, in list order. The entries are stored under their own keys, because the whole list
 * doesn't fit in one storage value.
 */
template <typename Id, size_t kMaxIds>
struct IdListRecord : public DataAccessor
{
    static constexpr TLV::Tag TagIds() { return TLV::ContextTag(1); }
    static constexpr size_t kMaxSerializedSize =
        TLV::EstimateStructOverhead(TLV::EstimateStructOverhead() + kMaxIds * (1 + sizeof(Id)));

    std::array<Id, kMaxIds> ids{};
    size_t count = 0;

    template <typename Entries, typename GetId>
    CHIP_ERROR Assign(const Entries & entries, GetId getId)
    {
        count = 0;
        for (const auto & entry : entries)
        {
            ReturnErrorOnFailure(Append(getId(entry)));
        }
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR Append(Id id)
    {
        VerifyOrReturnError(count < kMaxIds, CHIP_ERROR_NO_MEMORY);
        ids[count++] = id;
        return CHIP_NO_ERROR;
    }

    void Remove(Id id) { count = static_cast<size_t>(std::remove(ids.data(), ids.data() + count, id) - ids.data()); }

    void Clear() override { count = 0; }

    CHIP_ERROR Serialize(TLV::TLVWriter & writer) const override
    {
        TLV::TLVType outer;
        ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outer));
        TLV::TLVType array;
        ReturnErrorOnFailure(writer.StartContainer(TagIds(), TLV::kTLVType_Array, array));
        for (size_t i = 0; i < count; ++i)
        {
            ReturnErrorOnFailure(writer.Put(TLV::AnonymousTag(), ids[i]));
        }
        ReturnErrorOnFailure(writer.EndContainer(array));
        return writer.EndContainer(outer);
    }

    CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
    {
        ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
        TLV::TLVType outer;
        ReturnErrorOnFailure(reader.EnterContainer(outer));
        ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Array, TagIds()));
        TLV::TLVType array;
        ReturnErrorOnFailure(reader.EnterContainer(array));
        CHIP_ERROR err;
        while ((err = reader.Next()) == CHIP_NO_ERROR)
        {
            Id id;
            ReturnErrorOnFailure(reader.Get(id));
            VerifyOrReturnError(Append(id) == CHIP_NO_ERROR, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        }
        VerifyOrReturnError(err == CHIP_END_OF_TLV, err);
        ReturnErrorOnFailure(reader.ExitContainer(array));
        return reader.ExitContainer(outer);
    }
};

/**
 * One list entry, stored with the cluster's encoding of the entry struct. After Load, the spans of `entry` point into
 * this record, so they are valid only while the record exists.
 */
template <typename Entry, size_t kMaxSerializedSize>
struct EntryRecord : public DataAccessor, protected PersistenceBuffer<kMaxSerializedSize>
{
    Entry entry;

    CHIP_ERROR Save(PersistentStorageDelegate * storage) const
    {
        // Save only writes into the buffer, which holds no state between calls.
        return DataAccessor::Save(storage, const_cast<EntryRecord *>(this)->BufferSpan());
    }
    CHIP_ERROR Load(PersistentStorageDelegate * storage) { return DataAccessor::Load(storage, this->BufferSpan()); }

    CHIP_ERROR Serialize(TLV::TLVWriter & writer) const override { return entry.Encode(writer, TLV::AnonymousTag()); }

    CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
    {
        ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
        return entry.Decode(reader);
    }
};

} // namespace

struct JointFabricDatastore::AdminListRecord : public IdListRecord<NodeId, kMaxAdminNodes>
{
    CHIP_ERROR UpdateKey(StorageKeyName & key) const override
    {
        key = DefaultStorageKeyAllocator::JointFabricDatastoreAdminList();
        return CHIP_NO_ERROR;
    }
};

struct JointFabricDatastore::KeySetListRecord : public IdListRecord<uint16_t, kMaxGroupKeySet>
{
    CHIP_ERROR UpdateKey(StorageKeyName & key) const override
    {
        key = DefaultStorageKeyAllocator::JointFabricDatastoreKeySetList();
        return CHIP_NO_ERROR;
    }
};

struct JointFabricDatastore::AdminEntryRecord
    : public EntryRecord<AdminEntryType,
                         TLV::EstimateStructOverhead(sizeof(NodeId), kMaxFriendlyNameSize, sizeof(uint16_t),
                                                     Credentials::kMaxDERCertLength)>
{
    explicit AdminEntryRecord(NodeId nodeId) : mNodeId(nodeId) {}

    CHIP_ERROR UpdateKey(StorageKeyName & key) const override
    {
        key = DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(mNodeId);
        return CHIP_NO_ERROR;
    }

    void Clear() override { entry = AdminEntryType{}; }

    CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
    {
        ReturnErrorOnFailure(EntryRecord::Deserialize(reader));
        VerifyOrReturnError(entry.nodeID == mNodeId, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        return CHIP_NO_ERROR;
    }

private:
    NodeId mNodeId;
};

struct JointFabricDatastore::KeySetEntryRecord
    : public EntryRecord<GroupKeySetType,
                         TLV::EstimateStructOverhead(sizeof(uint16_t), sizeof(uint8_t),
                                                     Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES, sizeof(uint64_t),
                                                     Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES, sizeof(uint64_t),
                                                     Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES, sizeof(uint64_t))>
{
    explicit KeySetEntryRecord(uint16_t groupKeySetId) : mGroupKeySetId(groupKeySetId) {}

    ~KeySetEntryRecord() override
    {
        // The buffer holds epoch keys after Save or Load.
        Crypto::ClearSecretData(this->mBuffer, sizeof(this->mBuffer));
    }

    CHIP_ERROR UpdateKey(StorageKeyName & key) const override
    {
        key = DefaultStorageKeyAllocator::JointFabricDatastoreKeySetEntry(mGroupKeySetId);
        return CHIP_NO_ERROR;
    }

    void Clear() override { entry = GroupKeySetType{}; }

    CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
    {
        ReturnErrorOnFailure(EntryRecord::Deserialize(reader));
        VerifyOrReturnError(entry.groupKeySetID == mGroupKeySetId, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        return CHIP_NO_ERROR;
    }

private:
    uint16_t mGroupKeySetId;
};

/**
 * The anchor information, Status and next ListID. The spans point into the datastore when saving and into the buffer
 * after Load.
 */
struct JointFabricDatastore::AnchorRecord : public DataAccessor
{
    static constexpr TLV::Tag TagRootCA() { return TLV::ContextTag(1); }
    static constexpr TLV::Tag TagNodeId() { return TLV::ContextTag(2); }
    static constexpr TLV::Tag TagVendorId() { return TLV::ContextTag(3); }
    static constexpr TLV::Tag TagFriendlyName() { return TLV::ContextTag(4); }
    static constexpr TLV::Tag TagStatus() { return TLV::ContextTag(5); }
    static constexpr TLV::Tag TagNextListId() { return TLV::ContextTag(6); }

    static constexpr size_t kMaxSerializedSize = TLV::EstimateStructOverhead(
        Credentials::kMaxDERCertLength, sizeof(NodeId), sizeof(uint16_t), kMaxFriendlyNameSize,
        TLV::EstimateStructOverhead(sizeof(uint8_t), sizeof(uint32_t), sizeof(uint8_t)), sizeof(uint16_t));

    ByteSpan rootCA;
    NodeId nodeId     = kUndefinedNodeId;
    VendorId vendorId = VendorId::NotSpecified;
    CharSpan friendlyName;
    Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type status;
    uint16_t nextListId = kFirstListId;

    CHIP_ERROR UpdateKey(StorageKeyName & key) const override
    {
        key = DefaultStorageKeyAllocator::JointFabricDatastoreAnchor();
        return CHIP_NO_ERROR;
    }

    void Clear() override { *this = AnchorRecord{}; }

    CHIP_ERROR Serialize(TLV::TLVWriter & writer) const override
    {
        TLV::TLVType container;
        ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, container));
        ReturnErrorOnFailure(writer.Put(TagRootCA(), rootCA));
        ReturnErrorOnFailure(writer.Put(TagNodeId(), nodeId));
        ReturnErrorOnFailure(writer.Put(TagVendorId(), to_underlying(vendorId)));
        ReturnErrorOnFailure(writer.PutString(TagFriendlyName(), friendlyName));
        ReturnErrorOnFailure(status.Encode(writer, TagStatus()));
        ReturnErrorOnFailure(writer.Put(TagNextListId(), nextListId));
        return writer.EndContainer(container);
    }

    CHIP_ERROR Deserialize(TLV::TLVReader & reader) override
    {
        ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
        TLV::TLVType container;
        ReturnErrorOnFailure(reader.EnterContainer(container));
        ReturnErrorOnFailure(reader.Next(TagRootCA()));
        ReturnErrorOnFailure(reader.Get(rootCA));
        ReturnErrorOnFailure(reader.Next(TagNodeId()));
        ReturnErrorOnFailure(reader.Get(nodeId));
        uint16_t vendor;
        ReturnErrorOnFailure(reader.Next(TagVendorId()));
        ReturnErrorOnFailure(reader.Get(vendor));
        vendorId = static_cast<VendorId>(vendor);
        ReturnErrorOnFailure(reader.Next(TagFriendlyName()));
        ReturnErrorOnFailure(reader.Get(friendlyName));
        ReturnErrorOnFailure(reader.Next(TagStatus()));
        ReturnErrorOnFailure(status.Decode(reader));
        ReturnErrorOnFailure(reader.Next(TagNextListId()));
        ReturnErrorOnFailure(reader.Get(nextListId));
        return reader.ExitContainer(container);
    }
};

namespace {

template <typename Record>
CHIP_ERROR SaveListRecord(PersistentStorageDelegate * storage, const Record & record)
{
    VerifyOrReturnError(storage != nullptr, CHIP_ERROR_INCORRECT_STATE);
    PersistenceBuffer<Record::kMaxSerializedSize> buffer;
    return record.Save(storage, buffer.BufferSpan());
}

} // namespace

JointFabricDatastore::AnchorRecord JointFabricDatastore::CurrentAnchorRecord() const
{
    AnchorRecord record;
    record.rootCA       = GetAnchorRootCA();
    record.nodeId       = mAnchorNodeId;
    record.vendorId     = mAnchorVendorId;
    record.friendlyName = GetFriendlyName();
    record.status       = mDatastoreStatusEntry;
    record.nextListId   = mNextListId;
    return record;
}

CHIP_ERROR JointFabricDatastore::SaveAnchorRecord(const AnchorRecord & record)
{
    VerifyOrReturnError(mStorageDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    PersistenceBuffer<AnchorRecord::kMaxSerializedSize> buffer;
    return record.Save(mStorageDelegate, buffer.BufferSpan());
}

CHIP_ERROR JointFabricDatastore::LoadAnchorRecord()
{
    AnchorRecord record;
    PersistenceBuffer<AnchorRecord::kMaxSerializedSize> buffer;
    CHIP_ERROR err = record.Load(mStorageDelegate, buffer.BufferSpan());
    VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_NO_ERROR);
    ReturnErrorOnFailure(err);

    VerifyOrReturnError(record.rootCA.size() < sizeof(mAnchorRootCA) && record.friendlyName.size() < sizeof(mFriendlyNameBuffer),
                        CHIP_ERROR_INTEGRITY_CHECK_FAILED);
    std::copy(record.rootCA.begin(), record.rootCA.end(), mAnchorRootCA);
    mAnchorRootCALength = record.rootCA.size();
    std::copy(record.friendlyName.begin(), record.friendlyName.end(), mFriendlyNameBuffer);
    mFriendlyNameBufferLength                      = record.friendlyName.size();
    mFriendlyNameBuffer[mFriendlyNameBufferLength] = '\0';
    mAnchorNodeId                                  = record.nodeId;
    mAnchorVendorId                                = record.vendorId;
    mDatastoreStatusEntry                          = record.status;
    mNextListId                                    = record.nextListId;
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::LoadAdminEntries()
{
    AdminListRecord list;
    PersistenceBuffer<AdminListRecord::kMaxSerializedSize> buffer;
    CHIP_ERROR err = list.Load(mStorageDelegate, buffer.BufferSpan());
    VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_NO_ERROR);
    ReturnErrorOnFailure(err);

    for (size_t i = 0; i < list.count; ++i)
    {
        AdminEntryRecord record(list.ids[i]);
        err = record.Load(mStorageDelegate);
        VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        ReturnErrorOnFailure(err);
        VerifyOrReturnError(!IsAdminEntryPresent(record.entry.nodeID), CHIP_ERROR_INTEGRITY_CHECK_FAILED);

        AdminEntryType entry;
        entry.nodeID   = record.entry.nodeID;
        entry.vendorID = record.entry.vendorID;
        ReturnErrorOnFailure(SetAdminEntryWithOwnedStorage(entry.nodeID, record.entry.friendlyName, record.entry.icac, entry));
        mAdminEntries.push_back(entry);
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::LoadGroupKeySets()
{
    KeySetListRecord list;
    PersistenceBuffer<KeySetListRecord::kMaxSerializedSize> buffer;
    CHIP_ERROR err = list.Load(mStorageDelegate, buffer.BufferSpan());
    VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_NO_ERROR);
    ReturnErrorOnFailure(err);

    for (size_t i = 0; i < list.count; ++i)
    {
        KeySetEntryRecord record(list.ids[i]);
        err = record.Load(mStorageDelegate);
        VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        ReturnErrorOnFailure(err);
        VerifyOrReturnError(!IsGroupKeySetEntryPresent(record.entry.groupKeySetID), CHIP_ERROR_INTEGRITY_CHECK_FAILED);

        GroupKeySetType entry;
        ReturnErrorOnFailure(CopyGroupKeySetWithOwnedSpans(record.entry, entry));
        mGroupKeySetList.push_back(entry);
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::SaveAdminEntry(const AdminEntryType & entry)
{
    VerifyOrReturnError(mStorageDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    AdminEntryRecord record(entry.nodeID);
    record.entry = entry;
    return record.Save(mStorageDelegate);
}

CHIP_ERROR JointFabricDatastore::SaveGroupKeySet(const GroupKeySetType & groupKeySet)
{
    VerifyOrReturnError(mStorageDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    KeySetEntryRecord record(groupKeySet.groupKeySetID);
    record.entry = groupKeySet;
    return record.Save(mStorageDelegate);
}

CHIP_ERROR JointFabricDatastore::SetAnchorRootCA(const ByteSpan & anchorRootCA)
{
    VerifyOrReturnError(anchorRootCA.size() < sizeof(mAnchorRootCA), CHIP_ERROR_INVALID_ARGUMENT);
    AnchorRecord record = CurrentAnchorRecord();
    record.rootCA       = anchorRootCA;
    ReturnErrorOnFailure(SaveAnchorRecord(record));

    std::copy(anchorRootCA.begin(), anchorRootCA.end(), mAnchorRootCA);
    mAnchorRootCALength = anchorRootCA.size();
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::SetAnchorNodeId(NodeId anchorNodeId)
{
    AnchorRecord record = CurrentAnchorRecord();
    record.nodeId       = anchorNodeId;
    ReturnErrorOnFailure(SaveAnchorRecord(record));
    mAnchorNodeId = anchorNodeId;
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::SetAnchorVendorId(VendorId anchorVendorId)
{
    AnchorRecord record = CurrentAnchorRecord();
    record.vendorId     = anchorVendorId;
    ReturnErrorOnFailure(SaveAnchorRecord(record));
    mAnchorVendorId = anchorVendorId;
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::SetFriendlyName(const CharSpan & friendlyName)
{
    VerifyOrReturnError(friendlyName.size() < sizeof(mFriendlyNameBuffer), CHIP_ERROR_INVALID_ARGUMENT);
    AnchorRecord record = CurrentAnchorRecord();
    record.friendlyName = friendlyName;
    ReturnErrorOnFailure(SaveAnchorRecord(record));

    std::copy(friendlyName.begin(), friendlyName.end(), mFriendlyNameBuffer);
    mFriendlyNameBufferLength                      = friendlyName.size();
    mFriendlyNameBuffer[mFriendlyNameBufferLength] = '\0';
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::SetStatus(Clusters::JointFabricDatastore::DatastoreStateEnum state, uint32_t updateTimestamp,
                                           uint8_t failureCode)
{
    AnchorRecord record           = CurrentAnchorRecord();
    record.status.state           = state;
    record.status.updateTimestamp = updateTimestamp;
    record.status.failureCode     = failureCode;
    ReturnErrorOnFailure(SaveAnchorRecord(record));
    mDatastoreStatusEntry = record.status;
    return CHIP_NO_ERROR;
}

namespace {

// A node's stored record: a structure with the node's entries and, for lists that have them, its tombstones.
enum class StoredNodeRecordTag : uint8_t
{
    kEntries    = 1,
    kTombstones = 2,
};

template <typename Item, typename Encode>
CHIP_ERROR EncodeStoredArray(TLV::TLVWriter & writer, StoredNodeRecordTag tag, const std::vector<Item> & items,
                             const std::vector<size_t> & indices, Encode && encode)
{
    TLV::TLVType array;
    ReturnErrorOnFailure(writer.StartContainer(TLV::ContextTag(tag), TLV::kTLVType_Array, array));
    for (const size_t index : indices)
    {
        ReturnErrorOnFailure(encode(writer, items[index]));
    }
    return writer.EndContainer(array);
}

template <typename Item, typename Decode>
CHIP_ERROR DecodeStoredArray(TLV::TLVReader & reader, std::vector<Item> & items, Decode && decode)
{
    TLV::TLVType array;
    ReturnErrorOnFailure(reader.EnterContainer(array));
    while (true)
    {
        Item item;
        CHIP_ERROR err = decode(reader, item);
        if (err == CHIP_END_OF_TLV)
        {
            // The end of an item's own fields is a truncated item, not the end of the array.
            VerifyOrReturnError(reader.GetContainerType() == TLV::kTLVType_Array, CHIP_ERROR_INVALID_TLV_ELEMENT);
            break;
        }
        ReturnErrorOnFailure(err);
        items.push_back(std::move(item));
    }
    return reader.ExitContainer(array);
}

} // namespace

template <typename Entry, typename Tombstone, typename EncodeEntry, typename EncodeTombstone>
CHIP_ERROR JointFabricDatastore::FlushList(StoredList list, const std::vector<Entry> & entries,
                                           const std::vector<Tombstone> * tombstones, EncodeEntry && encodeEntry,
                                           EncodeTombstone && encodeTombstone)
{
    auto & state      = mStoredLists[to_underlying(list)];
    const char * name = kStoredListNames[to_underlying(list)];

    struct NodeContents
    {
        std::vector<size_t> entries;
        std::vector<size_t> tombstones;
    };
    std::map<NodeId, NodeContents> byNode;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        byNode[entries[i].nodeID].entries.push_back(i);
    }
    if (tombstones != nullptr)
    {
        for (size_t i = 0; i < tombstones->size(); ++i)
        {
            byNode[(*tombstones)[i].nodeID].tombstones.push_back(i);
        }
    }

    Platform::ScopedMemoryBuffer<uint8_t> buffer;
    VerifyOrReturnError(buffer.Alloc(kMaxStoredRecordSize), CHIP_ERROR_NO_MEMORY);

    CHIP_ERROR firstErr = CHIP_NO_ERROR;
    auto recordError    = [&firstErr](CHIP_ERROR err) {
        if (firstErr == CHIP_NO_ERROR)
        {
            firstErr = err;
        }
    };

    for (const auto & [nodeId, contents] : byNode)
    {
        const StorageKeyName key = DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord(name, nodeId);
        TLV::TLVWriter writer;
        writer.Init(buffer.Get(), kMaxStoredRecordSize);
        TLV::TLVType record;
        CHIP_ERROR err = writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, record);
        if (err == CHIP_NO_ERROR)
        {
            err = EncodeStoredArray(writer, StoredNodeRecordTag::kEntries, entries, contents.entries, encodeEntry);
        }
        if (err == CHIP_NO_ERROR && tombstones != nullptr && !contents.tombstones.empty())
        {
            err = EncodeStoredArray(writer, StoredNodeRecordTag::kTombstones, *tombstones, contents.tombstones, encodeTombstone);
        }
        if (err == CHIP_NO_ERROR)
        {
            err = writer.EndContainer(record);
        }
        if (err != CHIP_NO_ERROR)
        {
            // The stored record is left as it was: it holds an earlier state of the node's entries.
            recordError(err);
            continue;
        }

        const uint64_t hash = StoredValueHash(ByteSpan(buffer.Get(), writer.GetLengthWritten()));
        auto stored         = state.hashes.find(nodeId);
        if (stored != state.hashes.end() && stored->second == hash)
        {
            continue;
        }
        err = mStorageDelegate->SyncSetKeyValue(key.KeyName(), buffer.Get(), static_cast<uint16_t>(writer.GetLengthWritten()));
        if (err == CHIP_NO_ERROR)
        {
            state.hashes[nodeId] = hash;
        }
        else
        {
            // Rewritten by the next call: a failed write may have left any value.
            state.hashes[nodeId] = 0;
            recordError(err);
        }
    }

    // Nodes left with no entries.
    for (auto it = state.hashes.begin(); it != state.hashes.end();)
    {
        if (byNode.count(it->first) != 0)
        {
            ++it;
            continue;
        }
        if (DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord(name, it->first)))
        {
            it = state.hashes.erase(it);
        }
        else
        {
            recordError(CHIP_ERROR_PERSISTED_STORAGE_FAILED);
            ++it;
        }
    }
    return firstErr;
}

template <typename Entry, typename Tombstone, typename DecodeEntry, typename DecodeTombstone>
CHIP_ERROR JointFabricDatastore::LoadList(StoredList list, NodeId nodeId, std::vector<Entry> & entries,
                                          std::vector<Tombstone> * tombstones, DecodeEntry && decodeEntry,
                                          DecodeTombstone && decodeTombstone)
{
    auto & state      = mStoredLists[to_underlying(list)];
    const char * name = kStoredListNames[to_underlying(list)];

    Platform::ScopedMemoryBuffer<uint8_t> buffer;
    VerifyOrReturnError(buffer.Alloc(kMaxStoredRecordSize), CHIP_ERROR_NO_MEMORY);
    uint16_t length = kMaxStoredRecordSize;
    CHIP_ERROR err  = mStorageDelegate->SyncGetKeyValue(
        DefaultStorageKeyAllocator::JointFabricDatastoreNodeRecord(name, nodeId).KeyName(), buffer.Get(), length);
    VerifyOrReturnError(err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND, CHIP_NO_ERROR);
    // A storage error fails the load, so that a record that is still stored is not dropped and later deleted.
    ReturnErrorOnFailure(err);

    std::vector<Entry> loadedEntries;
    std::vector<Tombstone> loadedTombstones;
    TLV::TLVReader reader;
    reader.Init(buffer.Get(), length);
    TLV::TLVType record = TLV::kTLVType_NotSpecified;
    err                 = reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag());
    if (err == CHIP_NO_ERROR)
    {
        err = reader.EnterContainer(record);
    }
    while (err == CHIP_NO_ERROR && (err = reader.Next()) == CHIP_NO_ERROR)
    {
        if (reader.GetTag() == TLV::ContextTag(StoredNodeRecordTag::kEntries))
        {
            err = DecodeStoredArray(reader, loadedEntries, decodeEntry);
        }
        else if (reader.GetTag() == TLV::ContextTag(StoredNodeRecordTag::kTombstones) && tombstones != nullptr)
        {
            err = DecodeStoredArray(reader, loadedTombstones, decodeTombstone);
        }
    }
    if (err == CHIP_END_OF_TLV)
    {
        err = reader.ExitContainer(record);
    }
    const bool belongsToNode =
        std::all_of(loadedEntries.begin(), loadedEntries.end(), [nodeId](const auto & e) { return e.nodeID == nodeId; }) &&
        std::all_of(loadedTombstones.begin(), loadedTombstones.end(), [nodeId](const auto & t) { return t.nodeID == nodeId; });
    if (err != CHIP_NO_ERROR || !belongsToNode)
    {
        // An unreadable record is dropped. It stays known as stored, so the next PersistLists replaces or deletes it.
        ChipLogError(JointFabric, "Dropped the stored %s record of node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT, name,
                     ChipLogValueX64(nodeId), err.Format());
        state.hashes[nodeId] = 0;
        return CHIP_NO_ERROR;
    }

    state.hashes[nodeId] = StoredValueHash(ByteSpan(buffer.Get(), length));
    std::move(loadedEntries.begin(), loadedEntries.end(), std::back_inserter(entries));
    if (tombstones != nullptr)
    {
        std::move(loadedTombstones.begin(), loadedTombstones.end(), std::back_inserter(*tombstones));
    }
    return CHIP_NO_ERROR;
}

namespace {

CHIP_ERROR EncodeStoredAclTombstone(TLV::TLVWriter & writer, NodeId nodeId, const datastore::AccessControlEntryStruct & value,
                                    const std::optional<datastore::AccessControlEntryStruct> & superseded)
{
    TLV::TLVType container;
    ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, container));
    ReturnErrorOnFailure(writer.Put(StoredAclTombstoneTag::kNodeId, nodeId));
    ReturnErrorOnFailure(EncodeAccessControlEntry(value).Encode(writer, StoredAclTombstoneTag::kValue));
    if (superseded.has_value())
    {
        ReturnErrorOnFailure(EncodeAccessControlEntry(*superseded).Encode(writer, StoredAclTombstoneTag::kSuperseded));
    }
    return writer.EndContainer(container);
}

CHIP_ERROR DecodeStoredAclTombstone(TLV::TLVReader & reader, NodeId & nodeId, datastore::AccessControlEntryStruct & value,
                                    std::optional<datastore::AccessControlEntryStruct> & superseded)
{
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
    TLV::TLVType container;
    ReturnErrorOnFailure(reader.EnterContainer(container));
    ReturnErrorOnFailure(reader.Next(StoredAclTombstoneTag::kNodeId));
    ReturnErrorOnFailure(reader.Get(nodeId));
    ReturnErrorOnFailure(reader.Next(StoredAclTombstoneTag::kValue));
    ReturnErrorOnFailure(DecodeStoredAccessControlEntry(reader, value));
    CHIP_ERROR err = reader.Next();
    if (err == CHIP_NO_ERROR)
    {
        VerifyOrReturnError(reader.GetTag() == StoredAclTombstoneTag::kSuperseded, CHIP_ERROR_INVALID_TLV_TAG);
        datastore::AccessControlEntryStruct supersededValue;
        ReturnErrorOnFailure(DecodeStoredAccessControlEntry(reader, supersededValue));
        superseded = std::move(supersededValue);
    }
    else
    {
        VerifyOrReturnError(err == CHIP_END_OF_TLV, err);
    }
    return reader.ExitContainer(container);
}

} // namespace

CHIP_ERROR JointFabricDatastore::PersistLists()
{
    VerifyOrReturnError(mStorageDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    auto encodeAclTombstone = [](TLV::TLVWriter & writer, const AclTombstone & tombstone) {
        return EncodeStoredAclTombstone(writer, tombstone.nodeID, tombstone.value, tombstone.supersededValue);
    };
    auto encodeStruct = [](TLV::TLVWriter & writer, const auto & entry) { return EncodeStoredStruct(writer, entry); };

    const CHIP_ERROR errors[] = {
        FlushList(StoredList::kAcl, mACLEntries, &mAclTombstones, EncodeStoredAcl, encodeAclTombstone),
        FlushList(StoredList::kBinding, mEndpointBindingEntries, &mBindingTombstones, EncodeStoredBinding, encodeStruct),
        FlushList(StoredList::kEndpoint, mEndpointEntries, static_cast<const std::vector<BindingEntryType> *>(nullptr),
                  encodeStruct, encodeStruct),
    };
    CHIP_ERROR firstErr = CHIP_NO_ERROR;
    for (size_t list = 0; list < MATTER_ARRAY_SIZE(errors); ++list)
    {
        if (errors[list] != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "Failed to store the %s list: %" CHIP_ERROR_FORMAT, kStoredListNames[list],
                         errors[list].Format());
            firstErr = (firstErr == CHIP_NO_ERROR) ? errors[list] : firstErr;
        }
    }
    return firstErr;
}

CHIP_ERROR JointFabricDatastore::LoadLists()
{
    std::vector<NodeId> nodeIds;
    NodeListRecord list;
    ReturnErrorOnFailure(LoadNodeList(list));
    NodeEntryRecord record;
    ReturnErrorOnFailure(WalkNodeList(list.firstEntry, record, [&nodeIds](const NodeEntryRecord & current) {
        nodeIds.push_back(current.entry.nodeID);
        return Loop::Continue;
    }));

    auto decodeAclTombstone = [](TLV::TLVReader & reader, AclTombstone & tombstone) {
        return DecodeStoredAclTombstone(reader, tombstone.nodeID, tombstone.value, tombstone.supersededValue);
    };
    auto decodeBindingTombstone = [](TLV::TLVReader & reader, BindingEntryType & entry) {
        return DecodeStoredStruct(reader, entry);
    };
    for (const NodeId nodeId : nodeIds)
    {
        // Each endpoint has one name storage, so an entry of another node, or a second entry of the same endpoint, is
        // rejected before its name is stored.
        std::vector<EndpointId> loadedEndpoints;
        auto decodeEndpoint =
            [this, nodeId, &loadedEndpoints](TLV::TLVReader & reader,
                                             Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type & entry) {
                ReturnErrorOnFailure(DecodeStoredStruct(reader, entry));
                VerifyOrReturnError(entry.nodeID == nodeId, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
                VerifyOrReturnError(std::find(loadedEndpoints.begin(), loadedEndpoints.end(), entry.endpointID) ==
                                        loadedEndpoints.end(),
                                    CHIP_ERROR_INTEGRITY_CHECK_FAILED);
                loadedEndpoints.push_back(entry.endpointID);
                SetEndpointFriendlyNameWithOwnedStorage(entry.nodeID, entry.endpointID, entry.friendlyName, entry);
                return CHIP_NO_ERROR;
            };
        ReturnErrorOnFailure(LoadList(StoredList::kAcl, nodeId, mACLEntries, &mAclTombstones, DecodeStoredAcl, decodeAclTombstone));
        ReturnErrorOnFailure(LoadList(StoredList::kBinding, nodeId, mEndpointBindingEntries, &mBindingTombstones,
                                      DecodeStoredBinding, decodeBindingTombstone));
        ReturnErrorOnFailure(LoadList(StoredList::kEndpoint, nodeId, mEndpointEntries,
                                      static_cast<std::vector<BindingEntryType> *>(nullptr), decodeEndpoint,
                                      decodeBindingTombstone));
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::CopyGroupKeySetWithOwnedSpans(
    const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & source,
    Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & destination)
{
    // Validate before mutating any storage so a non-conformant input leaves existing entries untouched.
    VerifyOrReturnError(HasValidEpochKeys(source), CHIP_IM_GLOBAL_STATUS(ConstraintError));

    auto & storage = mGroupKeySetStorage[source.groupKeySetID];

    destination.groupKeySetID          = source.groupKeySetID;
    destination.groupKeySecurityPolicy = source.groupKeySecurityPolicy;

    CopyByteSpanWithOwnedStorage(source.epochKey0, storage.epochKey0, destination.epochKey0);
    CopyByteSpanWithOwnedStorage(source.epochKey1, storage.epochKey1, destination.epochKey1);
    CopyByteSpanWithOwnedStorage(source.epochKey2, storage.epochKey2, destination.epochKey2);

    destination.epochStartTime0 = source.epochStartTime0;
    destination.epochStartTime1 = source.epochStartTime1;
    destination.epochStartTime2 = source.epochStartTime2;

    return CHIP_NO_ERROR;
}

void JointFabricDatastore::RemoveGroupKeySetStorage(uint16_t groupKeySetId)
{
    // The epoch-key buffers self-zeroize in their destructors when the entry is erased.
    mGroupKeySetStorage.erase(groupKeySetId);
}

void JointFabricDatastore::SetGroupInformationFriendlyNameWithOwnedStorage(
    GroupId groupId, const CharSpan & friendlyName,
    Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type & destination)
{
    auto & storage = mGroupInformationStorage[groupId];
    storage.friendlyName.assign(friendlyName.data(), friendlyName.data() + friendlyName.size());
    destination.friendlyName = CharSpan(storage.friendlyName.data(), storage.friendlyName.size());
}

void JointFabricDatastore::RemoveGroupInformationStorage(GroupId groupId)
{
    mGroupInformationStorage.erase(groupId);
}

CHIP_ERROR JointFabricDatastore::SetAdminEntryWithOwnedStorage(
    NodeId nodeId, const CharSpan & friendlyName, const ByteSpan & icac,
    Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type & destination)
{
    auto & storage = mAdminEntryStorage[nodeId];

    storage.friendlyName.assign(friendlyName.data(), friendlyName.data() + friendlyName.size());
    destination.friendlyName = CharSpan(storage.friendlyName.data(), storage.friendlyName.size());

    ReturnErrorOnFailure(storage.icac.SetLength(icac.size()));
    if (!icac.empty())
    {
        memcpy(storage.icac.Bytes(), icac.data(), icac.size());
    }
    destination.icac = storage.icac.Span();

    return CHIP_NO_ERROR;
}

void JointFabricDatastore::RemoveAdminEntryStorage(NodeId nodeId)
{
    // The ICAC buffer self-zeroizes in its destructor when the entry is erased.
    mAdminEntryStorage.erase(nodeId);
}

void JointFabricDatastore::SetEndpointFriendlyNameWithOwnedStorage(
    NodeId nodeId, EndpointId endpointId, const CharSpan & friendlyName,
    Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type & destination)
{
    auto & storage = mEndpointFriendlyNameStorage[{ nodeId, endpointId }];
    storage.assign(friendlyName.data(), friendlyName.data() + friendlyName.size());
    destination.friendlyName = CharSpan(storage.data(), storage.size());
}

void JointFabricDatastore::RemoveEndpointFriendlyNameStorage(NodeId nodeId, EndpointId endpointId)
{
    mEndpointFriendlyNameStorage.erase({ nodeId, endpointId });
}

void JointFabricDatastore::CopyByteSpanWithOwnedStorage(const DataModel::Nullable<ByteSpan> & source, EpochKeyStorage & storage,
                                                        DataModel::Nullable<ByteSpan> & destination)
{
    // Epoch keys of the wrong length are rejected by CopyGroupKeySetWithOwnedSpans before reaching here, so the
    // SetLength below is expected to succeed; the failure branch remains as a defensive fallback only.
    if (!source.IsNull() && storage.SetLength(source.Value().size()) == CHIP_NO_ERROR)
    {
        memcpy(storage.Bytes(), source.Value().data(), source.Value().size());
        destination = storage.Span();
    }
    else
    {
        storage.Clear();
        destination.SetNull();
    }
}

CHIP_ERROR JointFabricDatastore::Init(PersistentStorageDelegate * storageDelegate)
{
    VerifyOrReturnError(storageDelegate != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(mStorageDelegate == nullptr, CHIP_ERROR_INCORRECT_STATE);

    mStorageDelegate = storageDelegate;

    size_t count   = 0;
    CHIP_ERROR err = GetNodeCount(count);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "Failed to read the node list: %" CHIP_ERROR_FORMAT, err.Format());
        mStorageDelegate = nullptr;
        return err;
    }

    ChipLogProgress(JointFabric, "Node list has %u entries", static_cast<unsigned>(count));

    err = LoadAnchorRecord();
    if (err == CHIP_NO_ERROR)
    {
        err = LoadAdminEntries();
    }
    if (err == CHIP_NO_ERROR)
    {
        err = LoadGroupKeySets();
    }
    if (err == CHIP_NO_ERROR)
    {
        err = LoadLists();
    }
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "Failed to load the datastore: %" CHIP_ERROR_FORMAT, err.Format());
        ClearMemory();
        mStorageDelegate = nullptr;
    }
    return err;
}

CHIP_ERROR JointFabricDatastore::LoadNodeList(NodeListRecord & list)
{
    VerifyOrReturnError(mStorageDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    CHIP_ERROR err = list.Load(mStorageDelegate);
    if (err == CHIP_ERROR_NOT_FOUND)
    {
        list.Clear();
        return CHIP_NO_ERROR;
    }
    return err;
}

template <typename Entries>
bool JointFabricDatastore::DropUnrecoverableEntry(Entries & entries)
{
    auto it = std::find_if(entries.begin(), entries.end(), [this](const auto & entry) {
        return entry.nodeID == mRefreshingNodeId && IsUnrecoverableCommitFailure(entry.statusEntry);
    });
    if (it == entries.end())
    {
        return false;
    }
    RecordTombstoneIfRemoving(*it);
    entries.erase(it);
    return true;
}

template <typename F>
CHIP_ERROR JointFabricDatastore::WalkNodeList(NodeId firstEntry, NodeEntryRecord & record, F && fn)
{
    NodeId nodeId = firstEntry;
    for (size_t count = 0; nodeId != kUndefinedNodeId; ++count)
    {
        VerifyOrReturnError(count < kMaxStoredNodeListLength, CHIP_ERROR_INTEGRITY_CHECK_FAILED);

        record.entry.nodeID = nodeId;
        CHIP_ERROR err      = record.Load(mStorageDelegate);
        VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        ReturnErrorOnFailure(err);

        if (fn(static_cast<const NodeEntryRecord &>(record)) == Loop::Break)
        {
            return CHIP_NO_ERROR;
        }
        nodeId = record.next;
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::FindNodeEntry(const NodeListRecord & list, NodeId nodeId, NodeEntryRecord & record,
                                               NodeId & prevId)
{
    VerifyOrReturnError(nodeId != kUndefinedNodeId, CHIP_ERROR_NOT_FOUND);

    bool found = false;
    prevId     = kUndefinedNodeId;
    ReturnErrorOnFailure(WalkNodeList(list.firstEntry, record, [&](const NodeEntryRecord & current) {
        if (current.entry.nodeID == nodeId)
        {
            found = true;
            return Loop::Break;
        }
        prevId = current.entry.nodeID;
        return Loop::Continue;
    }));
    return found ? CHIP_NO_ERROR : CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR JointFabricDatastore::FindNodeEntry(NodeId nodeId, NodeEntryRecord & record)
{
    NodeListRecord list;
    ReturnErrorOnFailure(LoadNodeList(list));

    NodeId prevId = kUndefinedNodeId;
    return FindNodeEntry(list, nodeId, record, prevId);
}

CHIP_ERROR
JointFabricDatastore::ForEachNodeEntry(const std::function<CHIP_ERROR(const GenericDatastoreNodeInformationEntry &)> & fn)
{
    NodeListRecord list;
    ReturnErrorOnFailure(LoadNodeList(list));

    CHIP_ERROR fnErr = CHIP_NO_ERROR;
    NodeEntryRecord record;
    ReturnErrorOnFailure(WalkNodeList(list.firstEntry, record, [&](const NodeEntryRecord & current) {
        fnErr = fn(current.entry);
        return (fnErr == CHIP_NO_ERROR) ? Loop::Continue : Loop::Break;
    }));
    return fnErr;
}

CHIP_ERROR JointFabricDatastore::GetNodeEntry(NodeId nodeId, GenericDatastoreNodeInformationEntry & entry)
{
    NodeEntryRecord record;
    ReturnErrorOnFailure(FindNodeEntry(nodeId, record));
    entry = record.entry;
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::GetNodeCount(size_t & count)
{
    count = 0;
    return ForEachNodeEntry([&count](const GenericDatastoreNodeInformationEntry &) {
        ++count;
        return CHIP_NO_ERROR;
    });
}

void JointFabricDatastore::NotifyNodeListChanged()
{
    for (Listener * listener = mListeners; listener != nullptr; listener = listener->mNext)
    {
        listener->MarkNodeListChanged();
    }
}

void JointFabricDatastore::AddListener(Listener & listener)
{
    if (mListeners == nullptr)
    {
        mListeners     = &listener;
        listener.mNext = nullptr;
        return;
    }

    for (Listener * l = mListeners; /**/; l = l->mNext)
    {
        if (l == &listener)
        {
            return;
        }

        if (l->mNext == nullptr)
        {
            l->mNext       = &listener;
            listener.mNext = nullptr;
            return;
        }
    }
}

void JointFabricDatastore::RemoveListener(Listener & listener)
{
    if (mListeners == &listener)
    {
        mListeners     = listener.mNext;
        listener.mNext = nullptr;
        return;
    }

    for (Listener * l = mListeners; l != nullptr; l = l->mNext)
    {
        if (l->mNext == &listener)
        {
            l->mNext       = listener.mNext;
            listener.mNext = nullptr;
            return;
        }
    }
}

void JointFabricDatastore::NotifyStorageLimitReached(DatastoreList list)
{
    ChipLogError(AppServer, "Joint Fabric Datastore list %u is full", to_underlying(list));
    for (Listener * listener = mListeners; listener != nullptr; listener = listener->mNext)
    {
        listener->OnStorageLimitReached(list);
    }
}

CHIP_ERROR JointFabricDatastore::StorageLimitReached(DatastoreList list)
{
    NotifyStorageLimitReached(list);
    return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
}

CHIP_ERROR JointFabricDatastore::AddPendingNode(NodeId nodeId, const CharSpan & friendlyName)
{
    VerifyOrReturnError(nodeId != kUndefinedNodeId, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    NodeListRecord list;
    ReturnErrorOnFailure(LoadNodeList(list));

    size_t count   = 0;
    bool duplicate = false;
    NodeEntryRecord last;
    ReturnErrorOnFailure(WalkNodeList(list.firstEntry, last, [&](const NodeEntryRecord & current) {
        ++count;
        duplicate = (current.entry.nodeID == nodeId);
        return duplicate ? Loop::Break : Loop::Continue;
    }));
    VerifyOrReturnError(!duplicate, CHIP_IM_GLOBAL_STATUS(ConstraintError));
    VerifyOrReturnError(count < kMaxNodes, StorageLimitReached(DatastoreList::kNodes));

    NodeEntryRecord record(nodeId);
    record.entry.Set(nodeId, Clusters::JointFabricDatastore::DatastoreStateEnum::kPending, MakeOptional(friendlyName));
    ReturnErrorOnFailure(record.Save(mStorageDelegate));

    if (count == 0)
    {
        list.firstEntry = nodeId;
        ReturnErrorOnFailure(list.Save(mStorageDelegate));
    }
    else
    {
        last.next = nodeId;
        ReturnErrorOnFailure(last.Save(mStorageDelegate));
    }

    NotifyNodeListChanged();
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::UpdateNode(NodeId nodeId, const CharSpan & friendlyName)
{
    NodeEntryRecord record;
    CHIP_ERROR err = FindNodeEntry(nodeId, record);
    VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_IM_GLOBAL_STATUS(NotFound));
    ReturnErrorOnFailure(err);

    record.entry.Set(MakeOptional(friendlyName));
    ReturnErrorOnFailure(record.Save(mStorageDelegate));

    NotifyNodeListChanged();
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::RemoveNode(NodeId nodeId)
{
    PersistListsOnExit persistLists(*this);
    NodeListRecord list;
    ReturnErrorOnFailure(LoadNodeList(list));

    NodeEntryRecord record;
    NodeId prevId  = kUndefinedNodeId;
    CHIP_ERROR err = FindNodeEntry(list, nodeId, record, prevId);
    VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_IM_GLOBAL_STATUS(NotFound));
    ReturnErrorOnFailure(err);
    VerifyOrReturnError(mRefreshingNodeId != nodeId, CHIP_IM_GLOBAL_STATUS(Busy));

    if (prevId == kUndefinedNodeId)
    {
        list.firstEntry = record.next;
        ReturnErrorOnFailure(list.Save(mStorageDelegate));
    }
    else
    {
        NodeEntryRecord prev(prevId);
        ReturnErrorOnFailure(prev.Load(mStorageDelegate));
        prev.next = record.next;
        ReturnErrorOnFailure(prev.Save(mStorageDelegate));
    }

    RemoveNodeEntries(nodeId);
    NotifyNodeListChanged();

    // The node is no longer linked, so a failed delete leaves only an unreachable entry.
    err = record.Delete(mStorageDelegate);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "Failed to delete node entry 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(nodeId), err.Format());
    }
    return CHIP_NO_ERROR;
}

void JointFabricDatastore::RemoveNodeEntries(NodeId nodeId)
{
    auto ofNode = [nodeId](const auto & entry) { return entry.nodeID == nodeId; };
    for (const auto & endpoint : mEndpointEntries)
    {
        if (ofNode(endpoint))
        {
            RemoveEndpointFriendlyNameStorage(nodeId, endpoint.endpointID);
        }
    }
    mEndpointEntries.erase(std::remove_if(mEndpointEntries.begin(), mEndpointEntries.end(), ofNode), mEndpointEntries.end());
    mEndpointBindingEntries.erase(std::remove_if(mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(), ofNode),
                                  mEndpointBindingEntries.end());
    mACLEntries.erase(std::remove_if(mACLEntries.begin(), mACLEntries.end(), ofNode), mACLEntries.end());
    mBindingTombstones.erase(std::remove_if(mBindingTombstones.begin(), mBindingTombstones.end(), ofNode),
                             mBindingTombstones.end());
    mAclTombstones.erase(std::remove_if(mAclTombstones.begin(), mAclTombstones.end(),
                                        [nodeId](const AclTombstone & tombstone) { return tombstone.nodeID == nodeId; }),
                         mAclTombstones.end());

    // A sync in flight completes, finds no entry, and ends the queue. The queued ones never start.
    auto queue = mNodeSyncQueues.find(nodeId);
    if (queue != mNodeSyncQueues.end())
    {
        queue->second.waiting.clear();
    }
}

bool JointFabricDatastore::AclTombstoneMatches(
    const AclTombstone & tombstone, NodeId nodeId,
    const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type & value)
{
    return tombstone.nodeID == nodeId &&
        (detail::AclEntryValueEquals(value, EncodeAccessControlEntry(tombstone.value)) ||
         (tombstone.supersededValue.has_value() &&
          detail::AclEntryValueEquals(value, EncodeAccessControlEntry(*tombstone.supersededValue))));
}

bool JointFabricDatastore::InRefreshWrite(const datastore::ACLEntryStruct & entry) const
{
    return std::any_of(mRefreshingACLEntries.begin(), mRefreshingACLEntries.end(),
                       [&entry](const auto & written) { return written.listID == entry.listID; });
}

bool JointFabricDatastore::InRefreshWrite(const datastore::EndpointBindingEntryStruct & entry) const
{
    return std::any_of(mRefreshingBindingEntries.begin(), mRefreshingBindingEntries.end(), [&entry](const auto & written) {
        return written.endpointID == entry.endpointID && written.listID == entry.listID;
    });
}

std::function<CHIP_ERROR()> JointFabricDatastore::EntrySyncStart(const datastore::ACLEntryStruct & entry)
{
    return [this, nodeId = entry.nodeID, listId = entry.listID]() { return StartAclEntrySync(nodeId, listId); };
}

std::function<CHIP_ERROR()> JointFabricDatastore::EntrySyncStart(const datastore::EndpointBindingEntryStruct & entry)
{
    return [this, nodeId = entry.nodeID, endpointId = entry.endpointID, listId = entry.listID]() {
        return StartBindingEntrySync(nodeId, endpointId, listId);
    };
}

template <typename Entry>
void JointFabricDatastore::MarkRefreshWriteFailed(std::vector<Entry> & entries, NodeId nodeId, CHIP_ERROR err)
{
    // The node reports one status for the whole list, and only an entry it did not hold yet can have caused the
    // failure. An unrecoverable status, on which RefreshNode drops the entry, is recorded only when the write held a
    // single such entry: recorded on several, it would drop all of them for the fault of one. They record FAILURE
    // instead and are synced on their own to get their own status. Entries being removed, which the write leaves
    // out, record FAILURE instead of an unrecoverable status too.
    Clusters::JointFabricDatastore::Structs::DatastoreStatusEntryStruct::Type writeStatus;
    writeStatus.state                = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed;
    writeStatus.failureCode          = detail::SyncFailureCode(err);
    const bool unrecoverable         = IsUnrecoverableCommitFailure(writeStatus);
    const CHIP_ERROR unattributedErr = unrecoverable ? CHIP_IM_GLOBAL_STATUS(Failure) : err;

    auto uncommittedInWrite = [this, nodeId](const Entry & entry) {
        return entry.nodeID == nodeId && InRefreshWrite(entry) &&
            entry.statusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
    };
    const bool attributable = std::count_if(entries.begin(), entries.end(), uncommittedInWrite) == 1;

    std::vector<std::function<CHIP_ERROR()>> entrySyncs;
    for (auto & entry : entries)
    {
        if (entry.nodeID != nodeId)
        {
            continue;
        }
        if (HasRemovalIntent(entry))
        {
            // Record the intent before the state stops saying DeletePending.
            MarkRemovalRequested(entry);
            detail::MarkEntrySyncFailed(entry, unattributedErr);
            continue;
        }
        if (!uncommittedInWrite(entry))
        {
            continue;
        }
        if (attributable || !unrecoverable)
        {
            detail::MarkEntrySyncFailed(entry, err);
            continue;
        }
        detail::MarkEntrySyncFailed(entry, unattributedErr);
        entrySyncs.push_back(EntrySyncStart(entry));
    }

    // The refresh holds the node's slot, so these syncs start once it ends.
    for (auto & start : entrySyncs)
    {
        if (!HasNodeSyncCapacity(nodeId))
        {
            ChipLogError(AppServer, "Sync queue of node 0x" ChipLogFormatX64 " full; its next refresh retries the entries",
                         ChipLogValueX64(nodeId));
            return;
        }
        LogErrorOnFailure(RunOrQueueNodeSync(nodeId, std::move(start)));
    }
}

CHIP_ERROR JointFabricDatastore::RefreshNode(NodeId nodeId)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(IsNodeIdInNodeInformationEntries(nodeId));
    // One refresh runs at a time; the caller retries a BUSY refresh later.
    VerifyOrReturnError(mRefreshingNodeId == kUndefinedNodeId && mRefreshState == kIdle, CHIP_IM_GLOBAL_STATUS(Busy));
    VerifyOrReturnError(IsNodeSyncIdle(nodeId), CHIP_IM_GLOBAL_STATUS(Busy));

    mNodeSyncQueues[nodeId].inFlight = true;
    mRefreshingNodeId                = nodeId;

    CHIP_ERROR err = ContinueRefresh();
    if (err != CHIP_NO_ERROR)
    {
        FinishRefresh(err);
    }
    return err;
}

CHIP_ERROR JointFabricDatastore::ContinueRefresh()
{
    PersistListsOnExit persistLists(*this);

    switch (mRefreshState)
    {
    case kIdle: {
        // 1. Confirm that a Node Information Entry exists for the given NodeID, and if not, return NOT_FOUND.
        // 2. Set the Node Information Entry's state to Pending.
        ReturnErrorOnFailure(SetNode(mRefreshingNodeId, Clusters::JointFabricDatastore::DatastoreStateEnum::kPending));
        NotifyNodeListChanged();

        // Request endpoints from the device's Descriptor cluster and transition to the
        // kRefreshingEndpoints state. The delegate call is asynchronous and will invoke
        // the provided callback when complete; the callback stores the received list
        // and calls ContinueRefresh() to advance the state machine.

        ReturnErrorOnFailure(mDelegate->FetchEndpointList(
            mRefreshingNodeId,
            [this, generation = mSyncGeneration](
                CHIP_ERROR err,
                const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type> & endpoints) {
                VerifyOrReturn(generation == mSyncGeneration);
                if (err == CHIP_NO_ERROR)
                {
                    // Store the fetched endpoints for processing in the next state.
                    mRefreshingEndpointsList = endpoints;

                    // Advance the state machine to process the endpoints.
                    mRefreshState = kRefreshingEndpoints;
                }
                else
                {
                    // Leave node as pending but tear down the refresh state.
                    FinishRefresh(err);
                    return;
                }

                // Continue the state machine (will enter kRefreshingEndpoints branch
                // when successful and process mRefreshingEndpointsList).
                CHIP_ERROR continueErr = ContinueRefresh();
                if (continueErr != CHIP_NO_ERROR)
                {
                    FinishRefresh(continueErr);
                }
            }));
    }
    break;
    case kRefreshingEndpoints: {
        // TODO: sync friendly name between datastore entry and basic cluster

        // Entries are removed before others are added, so that a replaced entry frees its room in a full list.
        // Remove EndpointEntries that are not in the mRefreshingEndpointsList
        mEndpointEntries.erase(
            std::remove_if(mEndpointEntries.begin(), mEndpointEntries.end(),
                           [&](const auto & entry) {
                               if (entry.nodeID != mRefreshingNodeId)
                               {
                                   return false;
                               }
                               const bool shouldRemove =
                                   std::none_of(mRefreshingEndpointsList.begin(), mRefreshingEndpointsList.end(),
                                                [&](const auto & endpoint) { return entry.endpointID == endpoint.endpointID; });
                               if (shouldRemove)
                               {
                                   RemoveEndpointFriendlyNameStorage(entry.nodeID, entry.endpointID);
                               }
                               return shouldRemove;
                           }),
            mEndpointEntries.end());

        // 3. cycle through mRefreshingEndpointsList and add them to the endpoint entries
        for (const auto & endpoint : mRefreshingEndpointsList)
        {
            auto it = std::find_if(
                mEndpointEntries.begin(), mEndpointEntries.end(),
                [this, &endpoint](const Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type & entry) {
                    return entry.nodeID == mRefreshingNodeId && entry.endpointID == endpoint.endpointID;
                });
            if (it == mEndpointEntries.end())
            {
                VerifyOrReturnError(mEndpointEntries.size() < kMaxEndpointEntries, StorageLimitReached(DatastoreList::kEndpoints));
                Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type newEntry;
                newEntry.endpointID = endpoint.endpointID;
                newEntry.nodeID     = mRefreshingNodeId;
                mEndpointEntries.push_back(newEntry);
            }
        }

        if (std::none_of(mRefreshingEndpointsList.begin(), mRefreshingEndpointsList.end(),
                         [](const auto & endpoint) { return endpoint.endpointID == kRootEndpointId; }))
        {
            Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type rootEndpoint;
            rootEndpoint.nodeID     = mRefreshingNodeId;
            rootEndpoint.endpointID = kRootEndpointId;
            mRefreshingEndpointsList.push_back(rootEndpoint);
        }

        // Start fetching groups from the first endpoint
        mRefreshingEndpointIndex = 0;
        mRefreshState            = kRefreshingGroups;

        // Fall through to kRefreshingGroups to start fetching
        return ContinueRefresh();
    }
    break;

    case kRefreshingGroups: {
        // Check if we still have endpoints to process for group fetching
        if (mRefreshingEndpointIndex < mRefreshingEndpointsList.size())
        {
            // Fetch group list for the current endpoint
            EndpointId currentEndpointId = mRefreshingEndpointsList[mRefreshingEndpointIndex].endpointID;

            ReturnErrorOnFailure(mDelegate->FetchEndpointGroupList(
                mRefreshingNodeId, currentEndpointId,
                [this, currentEndpointId, generation = mSyncGeneration](
                    CHIP_ERROR err,
                    const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type> &
                        endpointGroups) {
                    VerifyOrReturn(generation == mSyncGeneration);
                    if (err == CHIP_NO_ERROR)
                    {
                        // Remove entries not in endpointGroups for this specific endpoint
                        mEndpointGroupIDEntries.erase(
                            std::remove_if(mEndpointGroupIDEntries.begin(), mEndpointGroupIDEntries.end(),
                                           [&, currentEndpointId](const auto & entry) {
                                               if (entry.nodeID != mRefreshingNodeId || entry.endpointID != currentEndpointId)
                                               {
                                                   return false;
                                               }
                                               if (entry.statusEntry.state !=
                                                       Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted &&
                                                   !HasRemovalIntent(entry))
                                               {
                                                   return false;
                                               }
                                               return std::none_of(endpointGroups.begin(), endpointGroups.end(),
                                                                   [&](const auto & eg) { return entry.groupID == eg.groupID; });
                                           }),
                            mEndpointGroupIDEntries.end());

                        // Convert endpointGroups to mEndpointGroupIDEntries for this specific endpoint
                        for (const auto & endpointGroup : endpointGroups)
                        {
                            auto it = std::find_if(
                                mEndpointGroupIDEntries.begin(), mEndpointGroupIDEntries.end(),
                                [this, currentEndpointId, &endpointGroup](
                                    const Clusters::JointFabricDatastore::Structs::DatastoreEndpointGroupIDEntryStruct::Type &
                                        entry) {
                                    return entry.nodeID == mRefreshingNodeId && entry.endpointID == currentEndpointId &&
                                        entry.groupID == endpointGroup.groupID;
                                });

                            if (it == mEndpointGroupIDEntries.end())
                            {
                                if (mEndpointGroupIDEntries.size() >= kMaxEndpointGroupIDEntries &&
                                    !DropUnrecoverableEntry(mEndpointGroupIDEntries))
                                {
                                    FinishRefresh(StorageLimitReached(DatastoreList::kEndpointGroupIDs));
                                    return;
                                }
                                datastore::EndpointGroupIDEntryStruct newEntry;
                                newEntry.nodeID            = mRefreshingNodeId;
                                newEntry.endpointID        = currentEndpointId;
                                newEntry.groupID           = static_cast<GroupId>(endpointGroup.groupID);
                                newEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;

                                // A value whose removal failed unrecoverably is added back to be removed.
                                auto tombstone = std::find_if(
                                    mEndpointGroupTombstones.begin(), mEndpointGroupTombstones.end(), [&newEntry](const auto & t) {
                                        return t.nodeID == newEntry.nodeID && t.endpointID == newEntry.endpointID &&
                                            t.groupID == newEntry.groupID;
                                    });
                                if (tombstone != mEndpointGroupTombstones.end())
                                {
                                    mEndpointGroupTombstones.erase(tombstone);
                                    MarkRemovalRequested(newEntry);
                                }
                                mEndpointGroupIDEntries.push_back(newEntry);
                            }
                        }

                        // Tombstones are dropped once the node no longer holds their values. A tombstone recorded
                        // during the merge to make room can name a value the node still holds.
                        mEndpointGroupTombstones.erase(
                            std::remove_if(mEndpointGroupTombstones.begin(), mEndpointGroupTombstones.end(),
                                           [this, currentEndpointId, &endpointGroups](const auto & t) {
                                               return t.nodeID == mRefreshingNodeId && t.endpointID == currentEndpointId &&
                                                   std::none_of(endpointGroups.begin(), endpointGroups.end(),
                                                                [&t](const auto & eg) { return eg.groupID == t.groupID; });
                                           }),
                            mEndpointGroupTombstones.end());
                    }

                    else
                    {
                        // Endpoints without the Groups cluster also fail here; the merge is skipped.
                        ChipLogProgress(AppServer, "Skipping groups of endpoint %u during refresh: %" CHIP_ERROR_FORMAT,
                                        currentEndpointId, err.Format());
                    }

                    // Move to the next endpoint
                    mRefreshingEndpointIndex++;

                    // Continue to process next endpoint or move to syncing phase
                    CHIP_ERROR continueErr = ContinueRefresh();
                    if (continueErr != CHIP_NO_ERROR)
                    {
                        FinishRefresh(continueErr);
                    }
                }));

            // Return here - the callback will call ContinueRefresh() again
            return CHIP_NO_ERROR;
        }

        // All endpoints processed. Collect this node's work before issuing any SyncNode: a completion that
        // runs synchronously can erase entries.
        std::vector<datastore::EndpointGroupIDEntryStruct> groupEntriesToSync;
        for (auto it = mEndpointGroupIDEntries.begin(); it != mEndpointGroupIDEntries.end();)
        {
            if (it->nodeID != mRefreshingNodeId)
            {
                ++it;
                continue;
            }

            if (IsUnrecoverableCommitFailure(it->statusEntry))
            {
                // remove entry from the list
                RecordTombstoneIfRemoving(*it);
                it = mEndpointGroupIDEntries.erase(it);
                continue;
            }

            if (HasRemovalIntent(*it))
            {
                // Retry the removal, including one that failed earlier.
                MarkRemovalRequested(*it);
                groupEntriesToSync.push_back(*it);
            }
            else if (it->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kPending)
            {
                groupEntriesToSync.push_back(*it);
            }
            else if (it->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed)
            {
                // Retry the failed add.
                auto entryToSync              = *it;
                entryToSync.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
                groupEntriesToSync.push_back(entryToSync);
            }

            ++it;
        }

        for (const auto & entryToSync : groupEntriesToSync)
        {
            const bool removal =
                entryToSync.statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending;
            auto match = [nodeId = entryToSync.nodeID, endpointId = entryToSync.endpointID, groupId = entryToSync.groupID](
                             const auto & e) { return e.nodeID == nodeId && e.endpointID == endpointId && e.groupID == groupId; };
            // The refresh does not wait for its group syncs, so an entry can be marked for another sync before this one
            // completes. The result applies only if the entry is still being added or removed as when the sync started, and
            // its revision is unchanged.
            auto sameSync = [match, removal, revision = entryToSync.syncRevision](const auto & e) {
                return match(e) && HasRemovalIntent(e) == removal && e.syncRevision == revision;
            };
            CHIP_ERROR syncErr = mDelegate->SyncNode(
                mRefreshingNodeId, entryToSync,
                [this, entryToSync, removal, sameSync, generation = mSyncGeneration](CHIP_ERROR innerErr) {
                    VerifyOrReturn(generation == mSyncGeneration);
                    if (innerErr != CHIP_NO_ERROR)
                    {
                        detail::MarkEntrySyncFailedIfFound(mEndpointGroupIDEntries, sameSync, innerErr);
                        MarkRefreshFailed(entryToSync.nodeID, innerErr);
                        return;
                    }
                    if (removal)
                    {
                        auto erased = std::find_if(mEndpointGroupIDEntries.begin(), mEndpointGroupIDEntries.end(), sameSync);
                        if (erased != mEndpointGroupIDEntries.end())
                        {
                            mEndpointGroupIDEntries.erase(erased);
                        }
                        return;
                    }
                    detail::MarkEntryCommittedIfFound(mEndpointGroupIDEntries, sameSync);
                });
            if (syncErr != CHIP_NO_ERROR)
            {
                ChipLogError(AppServer,
                             "Failed syncing group entry during refresh for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                             ChipLogValueX64(mRefreshingNodeId), syncErr.Format());
                detail::MarkEntrySyncFailedIfFound(mEndpointGroupIDEntries, match, syncErr);
                mRefreshHadFailure = true;
            }
        }

        // Start fetching groups from the first endpoint
        mRefreshingEndpointIndex = 0;
        mRefreshState            = kRefreshingBindings;

        // Fall through to kRefreshingGroups to start fetching
        return ContinueRefresh();
    }
    break;

    case kRefreshingBindings: {
        mRefreshingBindingEntries.clear();

        // Check if we still have endpoints to process for group fetching
        if (mRefreshingEndpointIndex < mRefreshingEndpointsList.size())
        {
            // Fetch group list for the current endpoint
            EndpointId currentEndpointId = mRefreshingEndpointsList[mRefreshingEndpointIndex].endpointID;

            ReturnErrorOnFailure(mDelegate->FetchEndpointBindingList(
                mRefreshingNodeId, currentEndpointId,
                [this, currentEndpointId, generation = mSyncGeneration](
                    CHIP_ERROR err,
                    const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> &
                        endpointBindings) {
                    VerifyOrReturn(generation == mSyncGeneration);
                    if (err == CHIP_NO_ERROR)
                    {
                        // Remove entries not in endpointBindings, but only if they are Committed or being removed
                        mEndpointBindingEntries.erase(
                            std::remove_if(
                                mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(),
                                [&](const auto & entry) {
                                    if (entry.nodeID != mRefreshingNodeId || entry.endpointID != currentEndpointId)
                                    {
                                        return false;
                                    }
                                    if (entry.statusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted &&
                                        !HasRemovalIntent(entry))
                                    {
                                        return false;
                                    }
                                    return std::none_of(endpointBindings.begin(), endpointBindings.end(), [&](const auto & eb) {
                                        return entry.endpointID == eb.endpointID && BindingMatches(entry.binding, eb.binding);
                                    });
                                }),
                            mEndpointBindingEntries.end());

                        // Convert endpointBindings to mEndpointBindingEntries
                        for (const auto & endpointBinding : endpointBindings)
                        {
                            auto it = std::find_if(
                                mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(),
                                [this, &endpointBinding](
                                    const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type &
                                        entry) {
                                    return entry.nodeID == mRefreshingNodeId && entry.endpointID == endpointBinding.endpointID &&
                                        BindingMatches(entry.binding, endpointBinding.binding);
                                });

                            if (it == mEndpointBindingEntries.end())
                            {
                                if (mEndpointBindingEntries.size() >= kMaxEndpointBindingEntries &&
                                    !DropUnrecoverableEntry(mEndpointBindingEntries))
                                {
                                    FinishRefresh(StorageLimitReached(DatastoreList::kEndpointBindings));
                                    return;
                                }
                                datastore::EndpointBindingEntryStruct newEntry;
                                newEntry.nodeID     = mRefreshingNodeId;
                                newEntry.endpointID = endpointBinding.endpointID;
                                newEntry.binding    = endpointBinding.binding;
                                // The Binding write replaces the node's whole list, so an entry left out would be removed.
                                if (CHIP_ERROR idErr = GenerateAndAssignAUniqueListID(newEntry.listID); idErr != CHIP_NO_ERROR)
                                {
                                    FinishRefresh(idErr);
                                    return;
                                }
                                newEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;

                                // A value whose removal failed unrecoverably is added back to be removed.
                                auto tombstone =
                                    std::find_if(mBindingTombstones.begin(), mBindingTombstones.end(), [&newEntry](const auto & t) {
                                        return t.nodeID == newEntry.nodeID && detail::BindingEntryValueEquals(t, newEntry);
                                    });
                                if (tombstone != mBindingTombstones.end())
                                {
                                    mBindingTombstones.erase(tombstone);
                                    MarkRemovalRequested(newEntry);
                                }
                                mEndpointBindingEntries.push_back(newEntry);
                            }
                        }

                        // Tombstones are dropped once the node no longer holds their values. A tombstone recorded
                        // during the merge to make room can name a value the node still holds.
                        mBindingTombstones.erase(
                            std::remove_if(mBindingTombstones.begin(), mBindingTombstones.end(),
                                           [this, currentEndpointId, &endpointBindings](const auto & t) {
                                               return t.nodeID == mRefreshingNodeId && t.endpointID == currentEndpointId &&
                                                   std::none_of(
                                                          endpointBindings.begin(), endpointBindings.end(),
                                                          [&t](const auto & eb) { return detail::BindingEntryValueEquals(t, eb); });
                                           }),
                            mBindingTombstones.end());
                    }

                    else if (err == CHIP_IM_GLOBAL_STATUS(UnsupportedCluster) || err == CHIP_IM_GLOBAL_STATUS(UnsupportedEndpoint))
                    {
                        ChipLogProgress(AppServer, "Endpoint %u has no Binding cluster; skipping its bindings during refresh",
                                        currentEndpointId);
                    }
                    else
                    {
                        ChipLogError(AppServer, "Failed fetching bindings of endpoint %u during refresh: %" CHIP_ERROR_FORMAT,
                                     currentEndpointId, err.Format());
                        mRefreshHadFailure      = true;
                        mRefreshBindingsUnknown = true;
                    }

                    // Move to the next endpoint
                    mRefreshingEndpointIndex++;

                    // Continue the state machine to let the kRefreshingBindings branch process mEndpointBindingList.
                    CHIP_ERROR continueErr = ContinueRefresh();
                    if (continueErr != CHIP_NO_ERROR)
                    {
                        FinishRefresh(continueErr);
                    }
                }));

            // Return here - the callback will call ContinueRefresh() again
            return CHIP_NO_ERROR;
        }

        if (mRefreshBindingsUnknown)
        {
            mRefreshState = kFetchingGroupKeySetList;
            return ContinueRefresh();
        }

        for (auto it = mEndpointBindingEntries.begin(); it != mEndpointBindingEntries.end();)
        {
            if (it->nodeID != mRefreshingNodeId)
            {
                ++it;
                continue;
            }

            if (IsUnrecoverableCommitFailure(it->statusEntry))
            {
                // remove entry from the list
                RecordTombstoneIfRemoving(*it);
                it = mEndpointBindingEntries.erase(it);
                continue;
            }

            // Entries being removed are left out of the write, and erased once it succeeds. Recoverable
            // CommitFailed entries are retried.
            if (!HasRemovalIntent(*it))
            {
                mRefreshingBindingEntries.push_back(*it);
            }

            ++it;
        }

        const NodeId refreshingNodeId = mRefreshingNodeId;

        // Nothing to add and nothing to remove: skip the Binding write. The node may not even
        // implement the Binding cluster, and an unneeded write would leave the node Pending.
        const bool hasBindingRemovals =
            std::any_of(mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(), [refreshingNodeId](const auto & entry) {
                return entry.nodeID == refreshingNodeId && HasRemovalIntent(entry);
            });
        if (mRefreshingBindingEntries.empty() && !hasBindingRemovals)
        {
            mRefreshState = kFetchingGroupKeySetList;
            return ContinueRefresh();
        }

        CHIP_ERROR bindingSyncErr = mDelegate->SyncNode(
            mRefreshingNodeId, mRefreshingBindingEntries,
            [this, refreshingNodeId, generation = mSyncGeneration](CHIP_ERROR syncErr) {
                VerifyOrReturn(generation == mSyncGeneration);
                if (syncErr != CHIP_NO_ERROR)
                {
                    ChipLogError(AppServer,
                                 "Failed syncing bindings during refresh for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                                 ChipLogValueX64(refreshingNodeId), syncErr.Format());
                    MarkRefreshWriteFailed(mEndpointBindingEntries, refreshingNodeId, syncErr);
                    MarkRefreshFailed(refreshingNodeId, syncErr);
                }
                else
                {
                    for (auto & entry : mEndpointBindingEntries)
                    {
                        if (entry.nodeID != refreshingNodeId ||
                            (entry.statusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kPending &&
                             entry.statusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed))
                        {
                            continue;
                        }
                        if (InRefreshWrite(entry))
                        {
                            entry.statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
                            entry.statusEntry.failureCode = 0;
                        }
                    }

                    // The node no longer holds the entries being removed that the write left out. A removal
                    // requested while the write was in flight is still queued and runs after the refresh.
                    mEndpointBindingEntries.erase(std::remove_if(mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(),
                                                                 [this, refreshingNodeId](const auto & entry) {
                                                                     return entry.nodeID == refreshingNodeId &&
                                                                         HasRemovalIntent(entry) && !InRefreshWrite(entry);
                                                                 }),
                                                  mEndpointBindingEntries.end());
                }

                if (mRefreshingNodeId != refreshingNodeId)
                {
                    return;
                }

                // A failed binding write does not end the refresh: the remaining stages still run.
                mRefreshState          = kFetchingGroupKeySetList;
                CHIP_ERROR continueErr = ContinueRefresh();
                if (continueErr != CHIP_NO_ERROR)
                {
                    FinishRefresh(continueErr);
                }
            });
        if (bindingSyncErr != CHIP_NO_ERROR)
        {
            ChipLogError(AppServer, "Failed syncing bindings during refresh for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                         ChipLogValueX64(refreshingNodeId), bindingSyncErr.Format());
            MarkRefreshWriteFailed(mEndpointBindingEntries, refreshingNodeId, bindingSyncErr);
            mRefreshHadFailure = true;
            mRefreshState      = kFetchingGroupKeySetList;
            return ContinueRefresh();
        }
    }
    break;
    case kFetchingGroupKeySetList: {
        ReturnErrorOnFailure(mDelegate->FetchGroupKeySetList(
            mRefreshingNodeId, [this, generation = mSyncGeneration](CHIP_ERROR err, const std::vector<uint16_t> & groupKeySets) {
                VerifyOrReturn(generation == mSyncGeneration);
                if (err == CHIP_NO_ERROR)
                {
                    // Store the fetched group key sets for processing in the next state.
                    mRefreshingGroupKeySetIDs = groupKeySets;

                    // Key sets whose removal failed unrecoverably and that the node still holds are added back to
                    // be removed. The node no longer holds the others, so their tombstones are dropped.
                    for (auto tombstone = mNodeKeySetTombstones.begin(); tombstone != mNodeKeySetTombstones.end();)
                    {
                        if (tombstone->nodeID != mRefreshingNodeId)
                        {
                            ++tombstone;
                            continue;
                        }
                        const bool nodeHoldsKeySet =
                            std::find(groupKeySets.begin(), groupKeySets.end(), tombstone->groupKeySetID) != groupKeySets.end();
                        const bool tracked =
                            std::any_of(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), [&tombstone](const auto & entry) {
                                return entry.nodeID == tombstone->nodeID && entry.groupKeySetID == tombstone->groupKeySetID;
                            });
                        if (nodeHoldsKeySet && !tracked)
                        {
                            if (mNodeKeySetEntries.size() >= kMaxNodeKeySetEntries)
                            {
                                // The tombstone is kept so a later refresh can retry once there is room.
                                NotifyStorageLimitReached(DatastoreList::kNodeKeySets);
                                mRefreshHadFailure = true;
                                ++tombstone;
                                continue;
                            }
                            datastore::NodeKeySetEntryStruct entry{ *tombstone };
                            entry.statusEntry.failureCode = 0;
                            MarkRemovalRequested(entry);
                            mNodeKeySetEntries.push_back(entry);
                        }
                        tombstone = mNodeKeySetTombstones.erase(tombstone);
                    }

                    mRefreshState = kRefreshingGroupKeySets;
                }
                else
                {
                    // Leave node as pending but tear down the refresh state.
                    FinishRefresh(err);
                    return;
                }

                CHIP_ERROR continueErr = ContinueRefresh();
                if (continueErr != CHIP_NO_ERROR)
                {
                    FinishRefresh(continueErr);
                }
            }));
    }
    break;
    case kRefreshingGroupKeySets: {
        // 4. Ensure the node's key-set entries are synced to it. Other nodes' entries are synced by their own refreshes
        // and through their sync queues, which keep a node's key-set writes and removals in order.
        if (mRefreshingNodeKeySetDeletions.empty())
        {
            for (auto nkIt = mNodeKeySetEntries.begin(); nkIt != mNodeKeySetEntries.end();)
            {
                if (nkIt->nodeID != mRefreshingNodeId || !HasRemovalIntent(*nkIt))
                {
                    ++nkIt;
                    continue;
                }

                // The node answers a KeySetRemove of a key set it does not hold with NOT_FOUND, a recoverable failure, so
                // the removal would be retried by every refresh. The node's key sets have not changed since they were
                // fetched: the refresh holds the node's sync slot, and it writes key sets only after this.
                if (std::find(mRefreshingGroupKeySetIDs.begin(), mRefreshingGroupKeySetIDs.end(), nkIt->groupKeySetID) ==
                    mRefreshingGroupKeySetIDs.end())
                {
                    nkIt = mNodeKeySetEntries.erase(nkIt);
                    continue;
                }

                if (IsUnrecoverableCommitFailure(nkIt->statusEntry))
                {
                    // remove entry from the list
                    RecordTombstoneIfRemoving(*nkIt);
                    nkIt = mNodeKeySetEntries.erase(nkIt);
                    continue;
                }

                // Retry the removal, including one that failed earlier.
                MarkRemovalRequested(*nkIt);
                mRefreshingNodeKeySetDeletions.emplace_back(nkIt->nodeID, nkIt->groupKeySetID);
                ++nkIt;
            }
        }

        if (mRefreshingNodeKeySetDeletionIndex < mRefreshingNodeKeySetDeletions.size())
        {
            // Structured bindings cannot be captured by lambdas prior to C++20.
            const auto & nodeKeySetDeletion = mRefreshingNodeKeySetDeletions[mRefreshingNodeKeySetDeletionIndex];
            NodeId nodeIdToErase            = nodeKeySetDeletion.first;
            uint16_t groupKeySetIdToErase   = nodeKeySetDeletion.second;

            auto stillRemoving = [nodeIdToErase, groupKeySetIdToErase](const auto & entry) {
                return entry.nodeID == nodeIdToErase && entry.groupKeySetID == groupKeySetIdToErase && HasRemovalIntent(entry);
            };
            // An add can cancel a collected removal while an earlier one is in flight. The add is queued behind the
            // refresh, and sending the removal would undo it on the node.
            if (std::none_of(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), stillRemoving))
            {
                ++mRefreshingNodeKeySetDeletionIndex;
                return ContinueRefresh();
            }

            Clusters::JointFabricDatastore::Structs::DatastoreNodeKeySetEntryStruct::Type entryToRemove;
            entryToRemove.nodeID            = nodeIdToErase;
            entryToRemove.groupKeySetID     = groupKeySetIdToErase;
            entryToRemove.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending;
            CHIP_ERROR syncErr =
                mDelegate->SyncNode(nodeIdToErase, entryToRemove,
                                    [this, nodeIdToErase, stillRemoving, generation = mSyncGeneration](CHIP_ERROR innerErr) {
                                        VerifyOrReturn(generation == mSyncGeneration);
                                        // An add that cancelled the removal while it was in flight owns the entry now.
                                        if (innerErr == CHIP_NO_ERROR)
                                        {
                                            auto erased =
                                                std::find_if(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), stillRemoving);
                                            if (erased != mNodeKeySetEntries.end())
                                            {
                                                mNodeKeySetEntries.erase(erased);
                                            }
                                        }
                                        else
                                        {
                                            detail::MarkEntrySyncFailedIfFound(mNodeKeySetEntries, stillRemoving, innerErr);
                                            MarkRefreshFailed(nodeIdToErase, innerErr);
                                        }

                                        ++mRefreshingNodeKeySetDeletionIndex;
                                        CHIP_ERROR continueErr = ContinueRefresh();
                                        if (continueErr != CHIP_NO_ERROR)
                                        {
                                            FinishRefresh(continueErr);
                                        }
                                    });
            if (syncErr != CHIP_NO_ERROR)
            {
                ChipLogError(AppServer,
                             "Failed deleting group key set during refresh for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                             ChipLogValueX64(mRefreshingNodeId), syncErr.Format());
                detail::MarkEntrySyncFailedIfFound(
                    mNodeKeySetEntries,
                    [&](const auto & e) { return e.nodeID == nodeIdToErase && e.groupKeySetID == groupKeySetIdToErase; }, syncErr);
                mRefreshHadFailure = true;
                ++mRefreshingNodeKeySetDeletionIndex;
                return ContinueRefresh();
            }

            return CHIP_NO_ERROR;
        }

        // The refresh does not wait for its key set writes, so an entry can be marked for another sync before its write
        // completes. The write's result applies only if the entry is still being added with the value written.
        auto keySetWriteCompletion = [this](NodeId entryNodeId, uint16_t groupKeySetId, uint32_t revision) {
            return [this, entryNodeId, groupKeySetId, revision, generation = mSyncGeneration](CHIP_ERROR innerErr) {
                VerifyOrReturn(generation == mSyncGeneration);
                auto sameWrite = [&](const auto & e) {
                    return e.nodeID == entryNodeId && e.groupKeySetID == groupKeySetId && !HasRemovalIntent(e) &&
                        e.syncRevision == revision;
                };
                if (innerErr != CHIP_NO_ERROR)
                {
                    detail::MarkEntrySyncFailedIfFound(mNodeKeySetEntries, sameWrite, innerErr);
                    MarkRefreshFailed(entryNodeId, innerErr);
                    return;
                }
                detail::MarkEntryCommittedIfFound(mNodeKeySetEntries, sameWrite);
            };
        };

        for (auto gksIt = mGroupKeySetList.begin(); gksIt != mGroupKeySetList.end(); ++gksIt)
        {
            const uint16_t groupKeySetId = gksIt->groupKeySetID;

            for (auto nkIt = mNodeKeySetEntries.begin(); nkIt != mNodeKeySetEntries.end();)
            {
                if (nkIt->nodeID != mRefreshingNodeId || nkIt->groupKeySetID != groupKeySetId)
                {
                    ++nkIt;
                    continue;
                }

                // nkIt references the current groupKeySetId
                if (nkIt->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kPending)
                {
                    // Make a copy of the group key set to send to the node.
                    auto groupKeySet   = *gksIt;
                    CHIP_ERROR syncErr = mDelegate->SyncNode(
                        nkIt->nodeID, groupKeySet, keySetWriteCompletion(nkIt->nodeID, groupKeySetId, nkIt->syncRevision));
                    if (syncErr != CHIP_NO_ERROR)
                    {
                        detail::MarkEntrySyncFailed(*nkIt, syncErr);
                        ChipLogError(AppServer,
                                     "Failed syncing group key set during refresh for node 0x" ChipLogFormatX64
                                     ": %" CHIP_ERROR_FORMAT,
                                     ChipLogValueX64(mRefreshingNodeId), syncErr.Format());
                        mRefreshHadFailure = true;
                    }
                    ++nkIt;
                }
                else if (nkIt->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed)
                {
                    if (IsUnrecoverableCommitFailure(nkIt->statusEntry))
                    {
                        // remove entry from the list
                        RecordTombstoneIfRemoving(*nkIt);
                        nkIt = mNodeKeySetEntries.erase(nkIt);
                    }
                    else if (HasRemovalIntent(*nkIt))
                    {
                        // A failed removal is not re-written to the node.
                        ++nkIt;
                    }
                    else
                    {
                        // Retry the failed commit by attempting to SyncNode again.
                        auto groupKeySet   = *gksIt;
                        CHIP_ERROR syncErr = mDelegate->SyncNode(
                            nkIt->nodeID, groupKeySet, keySetWriteCompletion(nkIt->nodeID, groupKeySetId, nkIt->syncRevision));
                        if (syncErr != CHIP_NO_ERROR)
                        {
                            detail::MarkEntrySyncFailed(*nkIt, syncErr);
                            ChipLogError(AppServer,
                                         "Failed retrying group key set during refresh for node 0x" ChipLogFormatX64
                                         ": %" CHIP_ERROR_FORMAT,
                                         ChipLogValueX64(mRefreshingNodeId), syncErr.Format());
                            mRefreshHadFailure = true;
                        }
                        ++nkIt;
                    }
                }
                else
                {
                    ++nkIt;
                }
            }
        }

        mRefreshingNodeKeySetDeletions.clear();
        mRefreshingNodeKeySetDeletionIndex = 0;

        // Request ACL List from the device and transition to kRefreshingACLs.
        ReturnErrorOnFailure(mDelegate->FetchACLList(
            mRefreshingNodeId,
            [this, generation = mSyncGeneration](
                CHIP_ERROR err, const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type> & acls) {
                VerifyOrReturn(generation == mSyncGeneration);
                if (err == CHIP_NO_ERROR)
                {
                    // The merge counts as free the room of the entries the node does not hold, which are erased after
                    // the merge: otherwise a full ACL list would end every refresh of the node before they are erased.
                    size_t droppedEntries = 0;
                    for (const auto & entry : mACLEntries)
                    {
                        if (entry.nodeID != mRefreshingNodeId || IsUnrecoverableCommitFailure(entry.statusEntry))
                        {
                            continue;
                        }
                        const bool held = std::any_of(acls.begin(), acls.end(), [this, &entry](const auto & acl) {
                            return detail::AclEntryValueEquals(acl.ACLEntry, EncodeAclEntryForSync(entry).ACLEntry) ||
                                (entry.supersededValue.has_value() &&
                                 detail::AclEntryValueEquals(acl.ACLEntry, EncodeAccessControlEntry(*entry.supersededValue)));
                        });
                        const bool erasedIfNotHeld =
                            entry.statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted ||
                            HasRemovalIntent(entry);
                        if (!held && erasedIfNotHeld)
                        {
                            ++droppedEntries;
                        }
                    }
                    // When the list is full, an entry of the node whose sync failed for good is dropped to make room. The
                    // kRefreshingACLs triage drops these anyway, other than updates whose old value the node still holds,
                    // which the merge restores.
                    auto hasRoom = [this, droppedEntries, &acls]() {
                        if (mACLEntries.size() - droppedEntries < kMaxACLEntries)
                        {
                            return true;
                        }
                        auto it = std::find_if(mACLEntries.begin(), mACLEntries.end(), [this, &acls](const auto & entry) {
                            if (entry.nodeID != mRefreshingNodeId || !IsUnrecoverableCommitFailure(entry.statusEntry))
                            {
                                return false;
                            }
                            const bool restored = !HasRemovalIntent(entry) && entry.supersededValue.has_value() &&
                                std::any_of(acls.begin(), acls.end(), [&entry](const auto & acl) {
                                    return detail::AclEntryValueEquals(acl.ACLEntry,
                                                                       EncodeAccessControlEntry(*entry.supersededValue));
                                });
                            return !restored;
                        });
                        if (it == mACLEntries.end())
                        {
                            return false;
                        }
                        RecordTombstoneIfRemoving(*it);
                        mACLEntries.erase(it);
                        return true;
                    };

                    // A node's ACL entries carry no listID, so fetched entries are matched to datastore
                    // entries by value.
                    std::vector<uint16_t> seenListIds;
                    size_t notAdoptedCount = 0;
                    for (const auto & acl : acls)
                    {
                        bool matched = false;
                        for (const auto & entry : mACLEntries)
                        {
                            if (entry.nodeID == mRefreshingNodeId &&
                                detail::AclEntryValueEquals(acl.ACLEntry, EncodeAclEntryForSync(entry).ACLEntry))
                            {
                                seenListIds.push_back(entry.listID);
                                matched = true;
                            }
                        }
                        if (matched)
                        {
                            continue;
                        }

                        // A value whose removal failed unrecoverably: added back to be removed.
                        const auto findTombstone = [this, &acl]() {
                            return std::find_if(mAclTombstones.begin(), mAclTombstones.end(), [this, &acl](const auto & t) {
                                return AclTombstoneMatches(t, mRefreshingNodeId, acl.ACLEntry);
                            });
                        };
                        if (findTombstone() != mAclTombstones.end())
                        {
                            if (!hasRoom())
                            {
                                // The ACL write replaces the node's whole list, so leaving the value out of it removes
                                // the value too. The tombstone is kept until the node no longer holds the value.
                                continue;
                            }
                            datastore::ACLEntryStruct readded;
                            if (CHIP_ERROR idErr = GenerateAndAssignAUniqueListID(readded.listID); idErr != CHIP_NO_ERROR)
                            {
                                FinishRefresh(idErr);
                                return;
                            }
                            readded.nodeID             = mRefreshingNodeId;
                            readded.ACLEntry.authMode  = acl.ACLEntry.authMode;
                            readded.ACLEntry.privilege = acl.ACLEntry.privilege;
                            if (!acl.ACLEntry.subjects.IsNull())
                            {
                                readded.ACLEntry.subjects.assign(acl.ACLEntry.subjects.Value().begin(),
                                                                 acl.ACLEntry.subjects.Value().end());
                            }
                            if (!acl.ACLEntry.targets.IsNull())
                            {
                                readded.ACLEntry.targets.assign(acl.ACLEntry.targets.Value().begin(),
                                                                acl.ACLEntry.targets.Value().end());
                            }
                            MarkRemovalRequested(readded);
                            // hasRoom() can record a tombstone, which moves the others.
                            auto tombstone = findTombstone();
                            if (tombstone != mAclTombstones.end())
                            {
                                mAclTombstones.erase(tombstone);
                            }
                            seenListIds.push_back(readded.listID);
                            mACLEntries.push_back(std::move(readded));
                            continue;
                        }

                        // The value an entry had before its update: the node has not applied the update. Not
                        // adopted, so the write replaces it. The entry is seen: if it is being removed, the
                        // removal has not taken effect.
                        bool superseded = false;
                        for (auto & entry : mACLEntries)
                        {
                            if (entry.nodeID != mRefreshingNodeId || !entry.supersededValue.has_value() ||
                                !detail::AclEntryValueEquals(acl.ACLEntry, EncodeAccessControlEntry(*entry.supersededValue)))
                            {
                                continue;
                            }
                            superseded = true;
                            seenListIds.push_back(entry.listID);
                            if (IsUnrecoverableCommitFailure(entry.statusEntry) && !HasRemovalIntent(entry))
                            {
                                // The node rejected the update for good. Dropping the entry would make the write
                                // delete the old value too, so the entry goes back to it.
                                entry.ACLEntry = std::move(*entry.supersededValue);
                                entry.supersededValue.reset();
                                entry.statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
                                entry.statusEntry.failureCode = 0;
                            }
                        }
                        if (superseded)
                        {
                            continue;
                        }

                        // Added to the node outside the datastore: adopted as Committed, as RefreshNode specifies.
                        if (!hasRoom())
                        {
                            ++notAdoptedCount;
                            continue;
                        }

                        datastore::ACLEntryStruct newEntry;
                        // The ACL write replaces the node's whole list, so an entry left out would be removed.
                        if (CHIP_ERROR idErr = GenerateAndAssignAUniqueListID(newEntry.listID); idErr != CHIP_NO_ERROR)
                        {
                            FinishRefresh(idErr);
                            return;
                        }
                        newEntry.nodeID             = mRefreshingNodeId;
                        newEntry.ACLEntry.authMode  = acl.ACLEntry.authMode;
                        newEntry.ACLEntry.privilege = acl.ACLEntry.privilege;
                        if (!acl.ACLEntry.subjects.IsNull())
                        {
                            newEntry.ACLEntry.subjects.assign(acl.ACLEntry.subjects.Value().begin(),
                                                              acl.ACLEntry.subjects.Value().end());
                        }
                        if (!acl.ACLEntry.targets.IsNull())
                        {
                            newEntry.ACLEntry.targets.assign(acl.ACLEntry.targets.Value().begin(),
                                                             acl.ACLEntry.targets.Value().end());
                        }
                        newEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
                        seenListIds.push_back(newEntry.listID);
                        mACLEntries.push_back(std::move(newEntry));
                    }

                    // Entries the node does not hold: Committed ones were removed outside the datastore, and
                    // removals have taken effect.
                    mACLEntries.erase(std::remove_if(mACLEntries.begin(), mACLEntries.end(),
                                                     [&](const auto & entry) {
                                                         if (entry.nodeID != mRefreshingNodeId ||
                                                             std::find(seenListIds.begin(), seenListIds.end(), entry.listID) !=
                                                                 seenListIds.end())
                                                         {
                                                             return false;
                                                         }
                                                         return entry.statusEntry.state ==
                                                             Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted ||
                                                             HasRemovalIntent(entry);
                                                     }),
                                      mACLEntries.end());

                    if (notAdoptedCount > 0)
                    {
                        // The ACL write replaces the node's whole list, so it would delete the entries that were not
                        // adopted.
                        ChipLogError(AppServer, "ACL list full; %u ACL entries of node 0x" ChipLogFormatX64 " not adopted",
                                     static_cast<unsigned>(notAdoptedCount), ChipLogValueX64(mRefreshingNodeId));
                        FinishRefresh(StorageLimitReached(DatastoreList::kACLs));
                        return;
                    }

                    // Tombstones are dropped once the node no longer holds their values. The node still holds the
                    // values left out of the write for lack of room, and those of tombstones that hasRoom() recorded.
                    mAclTombstones.erase(
                        std::remove_if(mAclTombstones.begin(), mAclTombstones.end(),
                                       [this, &acls](const auto & t) {
                                           return t.nodeID == mRefreshingNodeId &&
                                               std::none_of(acls.begin(), acls.end(), [this, &t](const auto & acl) {
                                                      return AclTombstoneMatches(t, mRefreshingNodeId, acl.ACLEntry);
                                                  });
                                       }),
                        mAclTombstones.end());

                    // Advance the state machine to process the ACLs.
                    mRefreshState = kRefreshingACLs;
                }
                else
                {
                    // Leave node as pending but tear down the refresh state.
                    FinishRefresh(err);
                    return;
                }

                // Continue the state machine to let the kRefreshingACLs branch process mACLList.
                CHIP_ERROR continueErr = ContinueRefresh();
                if (continueErr != CHIP_NO_ERROR)
                {
                    FinishRefresh(continueErr);
                }
            }));
    }
    break;
    case kRefreshingACLs: {
        mRefreshingACLEntries.clear();

        // 5.
        // Owned copies of the written values: an entry can be updated again while the write is in flight.
        std::vector<std::pair<uint16_t, datastore::AccessControlEntryStruct>> writtenValues;
        for (auto it = mACLEntries.begin(); it != mACLEntries.end();)
        {
            if (it->nodeID != mRefreshingNodeId)
            {
                ++it;
                continue;
            }

            if (IsUnrecoverableCommitFailure(it->statusEntry))
            {
                // remove entry from the list
                RecordTombstoneIfRemoving(*it);
                it = mACLEntries.erase(it);
                continue;
            }

            // Entries being removed are left out of the write, and erased once it succeeds. Recoverable
            // CommitFailed entries are retried.
            if (!HasRemovalIntent(*it))
            {
                mRefreshingACLEntries.push_back(EncodeAclEntryForSync(*it));
                writtenValues.emplace_back(it->listID, it->ACLEntry);
            }

            ++it;
        }

        const NodeId refreshingNodeId = mRefreshingNodeId;
        CHIP_ERROR syncErr            = mDelegate->SyncNode(
            mRefreshingNodeId, mRefreshingACLEntries,
            [this, refreshingNodeId, writtenValues = std::move(writtenValues), generation = mSyncGeneration](CHIP_ERROR innerErr) {
                VerifyOrReturn(generation == mSyncGeneration);
                if (innerErr != CHIP_NO_ERROR)
                {
                    ChipLogError(AppServer,
                                            "Failed syncing ACLs during refresh for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                                            ChipLogValueX64(refreshingNodeId), innerErr.Format());

                    // Keep entries for retry. The node stays Pending.
                    MarkRefreshWriteFailed(mACLEntries, refreshingNodeId, innerErr);
                    FinishRefresh(innerErr);
                    return;
                }

                // The node now holds the written values, also those of entries updated or marked for removal while the
                // write was in flight. The queued sync of such an entry must replace or remove the written value, not
                // the value the write replaced, so the written value becomes its superseded value.
                for (auto & entry : mACLEntries)
                {
                    if (entry.nodeID != refreshingNodeId)
                    {
                        continue;
                    }
                    auto written = std::find_if(writtenValues.begin(), writtenValues.end(),
                                                           [&entry](const auto & value) { return value.first == entry.listID; });
                    if (written == writtenValues.end())
                    {
                        continue;
                    }
                    if (detail::AclEntryValueEquals(EncodeAccessControlEntry(entry.ACLEntry),
                                                               EncodeAccessControlEntry(written->second)))
                    {
                        entry.supersededValue.reset();
                        if (!HasRemovalIntent(entry))
                        {
                            entry.statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
                            entry.statusEntry.failureCode = 0;
                        }
                    }
                    else
                    {
                        entry.supersededValue = written->second;
                    }
                }

                // The node no longer holds the entries being removed that the write left out. A removal requested
                // while the write was in flight is still queued and runs after the refresh.
                mACLEntries.erase(std::remove_if(mACLEntries.begin(), mACLEntries.end(),
                                                            [this, refreshingNodeId](const auto & entry) {
                                                     return entry.nodeID == refreshingNodeId && HasRemovalIntent(entry) &&
                                                         !InRefreshWrite(entry);
                                                 }),
                                             mACLEntries.end());

                if (mRefreshingNodeId != refreshingNodeId)
                {
                    return;
                }

                if (mRefreshHadFailure)
                {
                    ChipLogError(AppServer,
                                            "Finished refreshing node (ID: 0x" ChipLogFormatX64 ") with failures. Node is left Pending.",
                                            ChipLogValueX64(refreshingNodeId));
                    FinishRefresh(CHIP_NO_ERROR);
                    return;
                }

                // 6. The lists are stored first, so that a stored Committed node never has stored entries from before
                // the refresh.
                CHIP_ERROR setErr = PersistLists();
                if (setErr == CHIP_NO_ERROR)
                {
                    setErr = SetNode(refreshingNodeId, Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted);
                }
                if (setErr != CHIP_NO_ERROR)
                {
                    FinishRefresh(setErr);
                    return;
                }

                ChipLogDetail(AppServer, "Finished refreshing node (ID: 0x" ChipLogFormatX64 "). Node is now marked as Committed.",
                                         ChipLogValueX64(refreshingNodeId));

                for (Listener * listener = mListeners; listener != nullptr; listener = listener->mNext)
                {
                    listener->MarkNodeListChanged();
                }

                FinishRefresh(CHIP_NO_ERROR);
            });
        if (syncErr != CHIP_NO_ERROR)
        {
            MarkRefreshWriteFailed(mACLEntries, refreshingNodeId, syncErr);
            return syncErr;
        }
    }
    break;
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::SetNode(NodeId nodeId, Clusters::JointFabricDatastore::DatastoreStateEnum state)
{
    NodeEntryRecord record;
    ReturnErrorOnFailure(FindNodeEntry(nodeId, record));
    auto & status = record.entry.commissioningStatusEntry;
    status.state  = state;
    if (state != Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed)
    {
        status.failureCode = 0;
    }

    // UpdateTimestamp is epoch_s. Without real time, the previous timestamp is kept.
    System::Clock::Microseconds64 utcTime;
    uint32_t chipEpochSeconds = 0;
    if (System::SystemClock().GetClock_RealTime(utcTime) == CHIP_NO_ERROR &&
        UnixEpochToChipEpochTime(static_cast<uint32_t>(std::chrono::duration_cast<System::Clock::Seconds32>(utcTime).count()),
                                 chipEpochSeconds))
    {
        status.updateTimestamp = chipEpochSeconds;
    }
    return record.Save(mStorageDelegate);
}

CHIP_ERROR
JointFabricDatastore::AddGroupKeySetEntry(
    const Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet)
{
    VerifyOrReturnError(IsGroupKeySetEntryPresent(groupKeySet.groupKeySetID) == false, CHIP_IM_GLOBAL_STATUS(ConstraintError));
    VerifyOrReturnError(groupKeySet.groupKeySecurityPolicy <
                            Clusters::JointFabricDatastore::DatastoreGroupKeySecurityPolicyEnum::kUnknownEnumValue,
                        CHIP_IM_GLOBAL_STATUS(ConstraintError));
    VerifyOrReturnError(mGroupKeySetList.size() < kMaxGroupKeySet, StorageLimitReached(DatastoreList::kGroupKeySets));
    VerifyOrReturnError(HasValidEpochKeys(groupKeySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));

    KeySetListRecord list;
    ReturnErrorOnFailure(list.Assign(mGroupKeySetList, [](const auto & entry) { return entry.groupKeySetID; }));
    ReturnErrorOnFailure(list.Append(groupKeySet.groupKeySetID));
    ReturnErrorOnFailure(SaveGroupKeySet(groupKeySet));
    CHIP_ERROR err = SaveListRecord(mStorageDelegate, list);
    if (err != CHIP_NO_ERROR)
    {
        DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreKeySetEntry(groupKeySet.groupKeySetID));
        return err;
    }

    Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type copiedKeySet;
    ReturnErrorOnFailure(CopyGroupKeySetWithOwnedSpans(groupKeySet, copiedKeySet));

    mGroupKeySetList.push_back(copiedKeySet);

    return CHIP_NO_ERROR;
}

bool JointFabricDatastore::IsGroupKeySetEntryPresent(uint16_t groupKeySetId)
{
    for (auto & entry : mGroupKeySetList)
    {
        if (entry.groupKeySetID == groupKeySetId)
        {
            return true;
        }
    }

    return false;
}

CHIP_ERROR JointFabricDatastore::RemoveGroupKeySetEntry(uint16_t groupKeySetId)
{
    VerifyOrReturnValue(groupKeySetId != 0, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    for (auto it = mGroupKeySetList.begin(); it != mGroupKeySetList.end(); ++it)
    {
        if (it->groupKeySetID == groupKeySetId)
        {
            KeySetListRecord list;
            ReturnErrorOnFailure(list.Assign(mGroupKeySetList, [](const auto & entry) { return entry.groupKeySetID; }));
            list.Remove(groupKeySetId);
            ReturnErrorOnFailure(SaveListRecord(mStorageDelegate, list));
            DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreKeySetEntry(groupKeySetId));

            RemoveGroupKeySetStorage(groupKeySetId);
            mGroupKeySetList.erase(it);
            return CHIP_NO_ERROR;
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR
JointFabricDatastore::UpdateGroupKeySetEntry(
    Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type & groupKeySet)
{
    for (auto & entry : mGroupKeySetList)
    {
        if (entry.groupKeySetID == groupKeySet.groupKeySetID)
        {
            VerifyOrReturnValue(groupKeySet.groupKeySecurityPolicy <
                                    Clusters::JointFabricDatastore::DatastoreGroupKeySecurityPolicyEnum::kUnknownEnumValue,
                                CHIP_IM_GLOBAL_STATUS(ConstraintError));

            // Checked before any change, so that a BUSY rejection leaves the datastore as it was.
            std::map<NodeId, size_t> syncsPerNode;
            for (const auto & nodeKeySet : mNodeKeySetEntries)
            {
                if (nodeKeySet.groupKeySetID == groupKeySet.groupKeySetID && !HasRemovalIntent(nodeKeySet))
                {
                    ++syncsPerNode[nodeKeySet.nodeID];
                }
            }
            VerifyOrReturnError(HasNodeSyncCapacity(syncsPerNode), CHIP_IM_GLOBAL_STATUS(Busy));
            VerifyOrReturnError(HasValidEpochKeys(groupKeySet), CHIP_IM_GLOBAL_STATUS(ConstraintError));
            ReturnErrorOnFailure(SaveGroupKeySet(groupKeySet));

            ReturnErrorOnFailure(CopyGroupKeySetWithOwnedSpans(groupKeySet, entry));

            // The nodes are sent the stored key set, so it is updated first.
            LogErrorOnFailure(UpdateNodeKeySetList(groupKeySet.groupKeySetID));

            return CHIP_NO_ERROR;
        }
    }

    return CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR
JointFabricDatastore::AddAdmin(
    const Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type & adminId)
{
    VerifyOrReturnError(IsAdminEntryPresent(adminId.nodeID) == false, CHIP_IM_GLOBAL_STATUS(ConstraintError));
    VerifyOrReturnError(mAdminEntries.size() < kMaxAdminNodes, StorageLimitReached(DatastoreList::kAdmins));
    VerifyOrReturnError(adminId.icac.size() <= Credentials::kMaxDERCertLength, CHIP_ERROR_INVALID_ARGUMENT);

    AdminListRecord list;
    ReturnErrorOnFailure(list.Assign(mAdminEntries, [](const auto & entry) { return entry.nodeID; }));
    ReturnErrorOnFailure(list.Append(adminId.nodeID));
    ReturnErrorOnFailure(SaveAdminEntry(adminId));
    CHIP_ERROR err = SaveListRecord(mStorageDelegate, list);
    if (err != CHIP_NO_ERROR)
    {
        DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(adminId.nodeID));
        return err;
    }

    Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type entryToStore;
    entryToStore.nodeID   = adminId.nodeID;
    entryToStore.vendorID = adminId.vendorID;

    ReturnErrorOnFailure(SetAdminEntryWithOwnedStorage(adminId.nodeID, adminId.friendlyName, adminId.icac, entryToStore));

    mAdminEntries.push_back(entryToStore);

    return CHIP_NO_ERROR;
}

bool JointFabricDatastore::IsAdminEntryPresent(NodeId nodeId)
{
    for (auto & entry : mAdminEntries)
    {
        if (entry.nodeID == nodeId)
        {
            return true;
        }
    }

    return false;
}

CHIP_ERROR JointFabricDatastore::UpdateAdmin(NodeId nodeId, Optional<CharSpan> friendlyName, Optional<ByteSpan> icac)
{
    for (auto & entry : mAdminEntries)
    {
        if (entry.nodeID == nodeId)
        {
            VerifyOrReturnError(!icac.HasValue() || icac.Value().size() <= Credentials::kMaxDERCertLength,
                                CHIP_ERROR_INVALID_ARGUMENT);
            auto updated = entry;
            if (friendlyName.HasValue())
            {
                updated.friendlyName = friendlyName.Value();
            }
            if (icac.HasValue())
            {
                updated.icac = icac.Value();
            }
            ReturnErrorOnFailure(SaveAdminEntry(updated));

            auto & storage = mAdminEntryStorage[nodeId];
            if (friendlyName.HasValue())
            {
                const auto & name = friendlyName.Value();
                storage.friendlyName.assign(name.data(), name.data() + name.size());
                entry.friendlyName = CharSpan(storage.friendlyName.data(), storage.friendlyName.size());
            }
            if (icac.HasValue())
            {
                const auto & icacVal = icac.Value();
                ReturnErrorOnFailure(storage.icac.SetLength(icacVal.size()));
                if (!icacVal.empty())
                {
                    memcpy(storage.icac.Bytes(), icacVal.data(), icacVal.size());
                }
                entry.icac = storage.icac.Span();
            }
            return CHIP_NO_ERROR;
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR JointFabricDatastore::RemoveAdmin(NodeId nodeId)
{
    // AdminList entry 0 SHALL be the anchor.
    VerifyOrReturnError(nodeId != mAnchorNodeId, CHIP_IM_GLOBAL_STATUS(ConstraintError));
    for (auto it = mAdminEntries.begin(); it != mAdminEntries.end(); ++it)
    {
        if (it->nodeID == nodeId)
        {
            AdminListRecord list;
            ReturnErrorOnFailure(list.Assign(mAdminEntries, [](const auto & entry) { return entry.nodeID; }));
            list.Remove(nodeId);
            ReturnErrorOnFailure(SaveListRecord(mStorageDelegate, list));
            DeleteStoredKey(DefaultStorageKeyAllocator::JointFabricDatastoreAdminEntry(nodeId));

            mAdminEntries.erase(it);
            RemoveAdminEntryStorage(nodeId);
            return CHIP_NO_ERROR;
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR JointFabricDatastore::UpdateNodeKeySetList(uint16_t groupKeySetId)
{
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    bool entryFound = false;
    std::vector<NodeId> nodesToSync;
    for (auto & entry : mNodeKeySetEntries)
    {
        if (entry.groupKeySetID != groupKeySetId)
        {
            continue;
        }
        entryFound = true;
        // A key set being removed from the node is not written back to it.
        if (HasRemovalIntent(entry))
        {
            continue;
        }
        entry.statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
        entry.statusEntry.failureCode = 0;
        ++entry.syncRevision;
        nodesToSync.push_back(entry.nodeID);
    }

    return entryFound ? QueueNodeKeySetSyncs(nodesToSync, groupKeySetId) : CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR JointFabricDatastore::RemoveKeySet(uint16_t groupKeySetId)
{
    for (auto it = mNodeKeySetEntries.begin(); it != mNodeKeySetEntries.end(); ++it)
    {
        if (it->groupKeySetID == groupKeySetId)
        {
            if (it->statusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending)
            {
                return CHIP_IM_GLOBAL_STATUS(ConstraintError); // Cannot remove a key set that is not pending
            }

            ReturnErrorOnFailure(RemoveGroupKeySetEntry(groupKeySetId));

            return CHIP_NO_ERROR;
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR JointFabricDatastore::AddGroup(const Clusters::JointFabricDatastore::Commands::AddGroup::DecodableType & commandData)
{
    size_t index = 0;
    // Check if the group ID already exists in the datastore
    VerifyOrReturnError(IsGroupIDInDatastore(commandData.groupID, index) == CHIP_ERROR_NOT_FOUND,
                        CHIP_IM_GLOBAL_STATUS(ConstraintError));

    VerifyOrReturnError(IsAssignableGroupCat(commandData.groupCAT), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    // A CAT version of 0 is not a valid CASE Authenticated Tag, and AddGroup takes versions up to 65534.
    VerifyOrReturnError(commandData.groupCATVersion.IsNull() ||
                            (commandData.groupCATVersion.Value() >= 1 && commandData.groupCATVersion.Value() <= 65534),
                        CHIP_IM_GLOBAL_STATUS(ConstraintError));

    Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type groupEntry;
    groupEntry.groupID         = commandData.groupID;
    groupEntry.groupKeySetID   = commandData.groupKeySetID;
    groupEntry.groupCAT        = commandData.groupCAT;
    groupEntry.groupCATVersion = commandData.groupCATVersion;
    groupEntry.groupPermission = commandData.groupPermission;
    SetGroupInformationFriendlyNameWithOwnedStorage(commandData.groupID, commandData.friendlyName, groupEntry);

    // Add the group entry to the datastore
    mGroupInformationEntries.push_back(groupEntry);

    return CHIP_NO_ERROR;
}

CHIP_ERROR
JointFabricDatastore::ForceAddGroup(const Clusters::JointFabricDatastore::Commands::AddGroup::DecodableType & commandData)
{
    size_t index = 0;
    // Check if the group ID already exists in the datastore
    VerifyOrReturnError(IsGroupIDInDatastore(commandData.groupID, index) == CHIP_ERROR_NOT_FOUND,
                        CHIP_IM_GLOBAL_STATUS(ConstraintError));

    Clusters::JointFabricDatastore::Structs::DatastoreGroupInformationEntryStruct::Type groupEntry;
    groupEntry.groupID         = commandData.groupID;
    groupEntry.groupKeySetID   = commandData.groupKeySetID;
    groupEntry.groupCAT        = commandData.groupCAT;
    groupEntry.groupCATVersion = commandData.groupCATVersion;
    groupEntry.groupPermission = commandData.groupPermission;
    SetGroupInformationFriendlyNameWithOwnedStorage(commandData.groupID, commandData.friendlyName, groupEntry);

    // Add the group entry to the datastore
    mGroupInformationEntries.push_back(groupEntry);

    return CHIP_NO_ERROR;
}

CHIP_ERROR
JointFabricDatastore::UpdateGroup(const Clusters::JointFabricDatastore::Commands::UpdateGroup::DecodableType & commandData)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t index = 0;
    VerifyOrReturnError(IsGroupIDInDatastore(commandData.groupID, index) == CHIP_NO_ERROR, CHIP_IM_GLOBAL_STATUS(NotFound));

    auto & group = mGroupInformationEntries[index];
    if (group.groupCAT.ValueOr(0) == kAdminCATIdentifier || group.groupCAT.ValueOr(0) == kAnchorCATIdentifier)
    {
        // Administrator revocation raises the GroupCATVersion of these groups. Their GroupCAT can't change, and their
        // Administer permission and null key set are required for the Administrator and Anchor CAT ACL entries.
        VerifyOrReturnError(commandData.groupCAT.IsNull() || commandData.groupCAT == group.groupCAT,
                            CHIP_IM_GLOBAL_STATUS(ConstraintError));
        VerifyOrReturnError(commandData.groupKeySetID.IsNull() || commandData.groupKeySetID == group.groupKeySetID,
                            CHIP_IM_GLOBAL_STATUS(ConstraintError));
        VerifyOrReturnError(commandData.groupPermission.IsNull() || commandData.groupPermission.Value() == group.groupPermission,
                            CHIP_IM_GLOBAL_STATUS(ConstraintError));
        // A NOC CAT matches an ACL CAT of the same or a lower version, so lowering the version would undo a revocation.
        VerifyOrReturnError(commandData.groupCATVersion.IsNull() || group.groupCATVersion.IsNull() ||
                                commandData.groupCATVersion.Value() >= group.groupCATVersion.Value(),
                            CHIP_IM_GLOBAL_STATUS(ConstraintError));
    }
    else
    {
        VerifyOrReturnError(IsAssignableGroupCat(commandData.groupCAT), CHIP_IM_GLOBAL_STATUS(ConstraintError));
    }

    // A CAT version of 0 is not a valid CASE Authenticated Tag.
    VerifyOrReturnError(commandData.groupCATVersion.IsNull() || commandData.groupCATVersion.Value() != 0,
                        CHIP_IM_GLOBAL_STATUS(ConstraintError));

    const GroupId updatedGroupId = commandData.groupID;
    const bool friendlyNameChanged =
        !commandData.friendlyName.IsNull() && !group.friendlyName.data_equal(commandData.friendlyName.Value());
    const bool keySetChanged = !commandData.groupKeySetID.IsNull() &&
        (group.groupKeySetID.IsNull() || group.groupKeySetID.Value() != commandData.groupKeySetID.Value());
    const bool permissionSet = !commandData.groupPermission.IsNull() &&
        commandData.groupPermission.Value() !=
            Clusters::JointFabricDatastore::DatastoreAccessControlEntryPrivilegeEnum::kUnknownEnumValue;
    const bool permissionChanged = permissionSet && commandData.groupPermission.Value() != group.groupPermission;
    const bool anyGroupCATFieldUpdated =
        (!commandData.groupCAT.IsNull() && (group.groupCAT.IsNull() || group.groupCAT.Value() != commandData.groupCAT.Value())) ||
        (!commandData.groupCATVersion.IsNull() &&
         (group.groupCATVersion.IsNull() || group.groupCATVersion.Value() != commandData.groupCATVersion.Value())) ||
        permissionChanged;

    // The group's CAT and version before and after the update, and its new permission.
    const auto previousCat     = group.groupCAT;
    const auto previousVersion = group.groupCATVersion;
    const auto newCat          = commandData.groupCAT.IsNull() ? previousCat : commandData.groupCAT;
    const auto newVersion      = commandData.groupCATVersion.IsNull() ? previousVersion : commandData.groupCATVersion;
    const bool catChanged =
        !newCat.IsNull() && !newVersion.IsNull() && (!(previousCat == newCat) || !(previousVersion == newVersion));
    // A command without a version keeps the stored one, which can be 0: ForceAddGroup does not check it.
    VerifyOrReturnError(!catChanged || newVersion.Value() != 0, CHIP_IM_GLOBAL_STATUS(ConstraintError));
    const NodeId newCatSubject = catChanged
        ? NodeIdFromCASEAuthTag((static_cast<CASEAuthTag>(newCat.Value()) << kTagIdentifierShift) | newVersion.Value())
        : kUndefinedNodeId;
    const auto newPermission   = permissionSet ? commandData.groupPermission.Value() : group.groupPermission;

    // Indices of the subjects in `acl` that name this group: its GroupID in a Group-auth entry, or its CAT, at any
    // version, in a CASE entry.
    auto groupSubjectIndices = [&](const datastore::ACLEntryStruct & acl) {
        std::vector<size_t> indices;
        for (size_t i = 0; i < acl.ACLEntry.subjects.size(); ++i)
        {
            const NodeId subject = acl.ACLEntry.subjects[i];
            if (acl.ACLEntry.authMode == Clusters::JointFabricDatastore::DatastoreAccessControlEntryAuthModeEnum::kGroup &&
                subject == static_cast<NodeId>(updatedGroupId))
            {
                indices.push_back(i);
            }
            else if (acl.ACLEntry.authMode == Clusters::JointFabricDatastore::DatastoreAccessControlEntryAuthModeEnum::kCase &&
                     !previousCat.IsNull() && IsCASEAuthTag(subject) &&
                     GetCASEAuthTagIdentifier(CASEAuthTagFromNodeId(subject)) == previousCat.Value())
            {
                indices.push_back(i);
            }
        }
        return indices;
    };

    // What updating `acl` for this command involves.
    struct AclChange
    {
        std::vector<size_t> groupSubjects;
        bool rewrite         = false; // CAT subjects are rewritten to the new CAT and version
        bool changePrivilege = false; // the group's subjects get the new permission
        bool Needed() const { return rewrite || changePrivilege; }
        // Other subjects keep their privilege, so the group's subjects move to a new entry.
        bool Splits(const datastore::ACLEntryStruct & acl) const
        {
            return changePrivilege && groupSubjects.size() < acl.ACLEntry.subjects.size();
        }
    };
    auto aclChangeFor = [&](const datastore::ACLEntryStruct & acl) {
        AclChange change;
        // An entry being removed keeps the value its removal is sent with. Splitting it would add the group's subjects
        // back to the node in a new entry.
        if (HasRemovalIntent(acl))
        {
            return change;
        }
        change.groupSubjects = groupSubjectIndices(acl);
        if (!change.groupSubjects.empty())
        {
            change.rewrite = catChanged &&
                acl.ACLEntry.authMode == Clusters::JointFabricDatastore::DatastoreAccessControlEntryAuthModeEnum::kCase;
            change.changePrivilege = permissionChanged && acl.ACLEntry.privilege != newPermission;
        }
        return change;
    };

    // Checked before any change. A split adds an ACL entry, so the list must have room for every split.
    size_t splits = 0;
    for (const auto & acl : mACLEntries)
    {
        if (aclChangeFor(acl).Splits(acl))
        {
            ++splits;
        }
    }
    VerifyOrReturnError(splits == 0 || mACLEntries.size() + splits <= kMaxACLEntries, StorageLimitReached(DatastoreList::kACLs));
    VerifyOrReturnError(!keySetChanged || commandData.groupKeySetID.IsNull() ||
                            HasNodeKeySetRoom(updatedGroupId, commandData.groupKeySetID.Value()),
                        StorageLimitReached(DatastoreList::kNodeKeySets));

    // Checked before any change, so that a BUSY rejection leaves the datastore as it was. Key set changes are counted
    // as an add and a removal on every node in the group, which is at least what they queue. A split entry is synced
    // twice: the original, then the new entry.
    std::map<NodeId, size_t> syncsPerNode;
    for (const auto & epGroupEntry : mEndpointGroupIDEntries)
    {
        if (friendlyNameChanged && epGroupEntry.groupID == updatedGroupId)
        {
            ++syncsPerNode[epGroupEntry.nodeID];
        }
    }
    if (keySetChanged)
    {
        for (const NodeId nodeId : NodesInGroup(updatedGroupId))
        {
            syncsPerNode[nodeId] += 2;
        }
    }
    for (const auto & acl : mACLEntries)
    {
        const auto change = aclChangeFor(acl);
        if (anyGroupCATFieldUpdated && change.Needed())
        {
            syncsPerNode[acl.nodeID] += change.Splits(acl) ? 2 : 1;
        }
    }
    VerifyOrReturnError(HasNodeSyncCapacity(syncsPerNode), CHIP_IM_GLOBAL_STATUS(Busy));

    // Allocated before any change, so that a failure leaves the datastore as it was and the command can be retried.
    std::vector<uint16_t> splitListIds(splits);
    for (size_t i = 0; i < splitListIds.size(); ++i)
    {
        ReturnErrorOnFailure(GenerateAndAssignAUniqueListID(splitListIds[i], Span<const uint16_t>(splitListIds.data(), i)));
    }
    auto nextSplitListId = splitListIds.begin();

    CHIP_ERROR firstErr = CHIP_NO_ERROR;
    auto recordFirst    = [&firstErr](CHIP_ERROR err) {
        if (firstErr == CHIP_NO_ERROR)
        {
            firstErr = err;
        }
    };

    if (friendlyNameChanged)
    {
        // Friendly name changed. For every endpoint that references this group, mark the endpoint's
        // GroupIDList entry as pending and push the change to the node. If the push fails, the entry
        // records CommitFailed so a subsequent Refresh can apply it.
        std::vector<std::pair<NodeId, EndpointId>> updatedEndpoints;
        for (auto & epGroupEntry : mEndpointGroupIDEntries)
        {
            if (epGroupEntry.groupID == updatedGroupId)
            {
                epGroupEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
                ++epGroupEntry.syncRevision;
                updatedEndpoints.emplace_back(epGroupEntry.nodeID, epGroupEntry.endpointID);
            }
        }

        // Update the friendly name in the datastore
        SetGroupInformationFriendlyNameWithOwnedStorage(static_cast<GroupId>(group.groupID), commandData.friendlyName.Value(),
                                                        group);

        for (const auto & [epNodeId, epEndpointId] : updatedEndpoints)
        {
            recordFirst(RunOrQueueNodeSync(epNodeId, [this, nodeId = epNodeId, endpointId = epEndpointId, updatedGroupId]() {
                return StartEndpointGroupEntrySync(nodeId, endpointId, updatedGroupId, std::nullopt);
            }));
        }
    }

    if (!commandData.groupKeySetID.IsNull())
    {
        if (keySetChanged)
        {
            // The new key set is added to the group's nodes before the old one is removed.
            recordFirst(AddNodeKeySetEntry(updatedGroupId, commandData.groupKeySetID.Value()));
            if (!group.groupKeySetID.IsNull())
            {
                LogErrorOnFailure(RemoveNodeKeySetEntry(updatedGroupId, group.groupKeySetID.Value()));
            }
        }
        group.groupKeySetID = commandData.groupKeySetID;
    }

    if (!commandData.groupCAT.IsNull())
    {
        group.groupCAT = commandData.groupCAT;
    }
    if (!commandData.groupCATVersion.IsNull())
    {
        group.groupCATVersion = commandData.groupCATVersion;
    }
    if (permissionSet)
    {
        group.groupPermission = commandData.groupPermission.Value();
    }

    if (anyGroupCATFieldUpdated)
    {
        // Removes repeated subjects, keeping the first of each. Rewriting several versions of one CAT yields repeats.
        auto removeRepeatedSubjects = [](std::vector<uint64_t> & subjects) {
            std::vector<uint64_t> unique;
            for (const auto subject : subjects)
            {
                if (std::find(unique.begin(), unique.end(), subject) == unique.end())
                {
                    unique.push_back(subject);
                }
            }
            subjects = std::move(unique);
        };

        std::vector<std::pair<NodeId, uint16_t>> updatedAcls;

        // Iterate by index over the entries present before the loop: a split appends to mACLEntries. Subjects are
        // selected by the CAT the group had before this update.
        const size_t aclCount = mACLEntries.size();
        for (size_t i = 0; i < aclCount; ++i)
        {
            const auto change = aclChangeFor(mACLEntries[i]);
            if (!change.Needed())
            {
                continue;
            }

            auto & acl = mACLEntries[i];
            // The node holds the last committed value until the update reaches it; keep that value so the update
            // replaces it.
            if (!acl.supersededValue.has_value())
            {
                acl.supersededValue = acl.ACLEntry;
            }

            if (change.rewrite)
            {
                for (const auto subjectIndex : change.groupSubjects)
                {
                    acl.ACLEntry.subjects[subjectIndex] = newCatSubject;
                }
            }

            std::optional<datastore::ACLEntryStruct> groupEntry;
            if (change.Splits(acl))
            {
                // The entry also names other subjects, which keep their privilege. The group's subjects move to a new
                // entry with the new privilege.
                groupEntry.emplace();
                groupEntry->nodeID             = acl.nodeID;
                groupEntry->ACLEntry.authMode  = acl.ACLEntry.authMode;
                groupEntry->ACLEntry.privilege = newPermission;
                groupEntry->ACLEntry.targets   = acl.ACLEntry.targets;
                groupEntry->statusEntry.state  = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;

                std::vector<uint64_t> otherSubjects;
                for (size_t subjectIndex = 0; subjectIndex < acl.ACLEntry.subjects.size(); ++subjectIndex)
                {
                    const auto & groupSubjects = change.groupSubjects;
                    if (std::find(groupSubjects.begin(), groupSubjects.end(), subjectIndex) != groupSubjects.end())
                    {
                        groupEntry->ACLEntry.subjects.push_back(acl.ACLEntry.subjects[subjectIndex]);
                    }
                    else
                    {
                        otherSubjects.push_back(acl.ACLEntry.subjects[subjectIndex]);
                    }
                }
                acl.ACLEntry.subjects = std::move(otherSubjects);
                removeRepeatedSubjects(groupEntry->ACLEntry.subjects);
            }
            else if (change.changePrivilege)
            {
                acl.ACLEntry.privilege = newPermission;
            }
            removeRepeatedSubjects(acl.ACLEntry.subjects);
            acl.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;

            // The original entry is replaced before the new one is added, so the node never grants more than before.
            updatedAcls.emplace_back(acl.nodeID, acl.listID);
            if (groupEntry.has_value())
            {
                groupEntry->listID = *nextSplitListId++;
                updatedAcls.emplace_back(groupEntry->nodeID, groupEntry->listID);
                mACLEntries.push_back(std::move(*groupEntry));
            }
        }

        // Sync after the loop: a sync that completes synchronously can erase entries.
        for (const auto & [aclNodeId, aclListId] : updatedAcls)
        {
            recordFirst(RunOrQueueNodeSync(
                aclNodeId, [this, nodeId = aclNodeId, listId = aclListId]() { return StartAclEntrySync(nodeId, listId); }));
        }
    }

    return firstErr;
}

CHIP_ERROR
JointFabricDatastore::RemoveGroup(const Clusters::JointFabricDatastore::Commands::RemoveGroup::DecodableType & commandData)
{
    PersistListsOnExit persistLists(*this);
    size_t index = 0;
    VerifyOrReturnError(IsGroupIDInDatastore(commandData.groupID, index) == CHIP_NO_ERROR, CHIP_IM_GLOBAL_STATUS(NotFound));

    // Remove the group entry from the datastore
    auto it = mGroupInformationEntries.begin();
    std::advance(it, index);

    if (it->groupCAT.ValueOr(0) == kAdminCATIdentifier || it->groupCAT.ValueOr(0) == kAnchorCATIdentifier)
    {
        // If the group is an AdminCAT or AnchorCAT, we cannot remove it
        return CHIP_IM_GLOBAL_STATUS(ConstraintError);
    }

    const GroupId removedGroupId = static_cast<GroupId>(it->groupID);
    mGroupInformationEntries.erase(it);
    RemoveGroupInformationStorage(removedGroupId);

    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::IsGroupIDInDatastore(chip::GroupId groupId, size_t & index)
{
    for (auto & entry : mGroupInformationEntries)
    {
        if (entry.groupID == groupId)
        {
            index = static_cast<size_t>(&entry - &mGroupInformationEntries[0]);
            return CHIP_NO_ERROR;
        }
    }

    return CHIP_ERROR_NOT_FOUND;
}

CHIP_ERROR JointFabricDatastore::IsNodeIdInNodeInformationEntries(NodeId nodeId)
{
    NodeEntryRecord record;
    CHIP_ERROR err = FindNodeEntry(nodeId, record);
    VerifyOrReturnError(err != CHIP_ERROR_NOT_FOUND, CHIP_IM_GLOBAL_STATUS(NotFound));
    return err;
}

CHIP_ERROR JointFabricDatastore::UpdateEndpointForNode(NodeId nodeId, chip::EndpointId endpointId, CharSpan friendlyName)
{
    PersistListsOnExit persistLists(*this);
    for (auto & entry : mEndpointEntries)
    {
        if (entry.nodeID == nodeId && entry.endpointID == endpointId)
        {
            SetEndpointFriendlyNameWithOwnedStorage(nodeId, endpointId, friendlyName, entry);
            return CHIP_NO_ERROR;
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR JointFabricDatastore::IsNodeIdAndEndpointInEndpointInformationEntries(NodeId nodeId, EndpointId endpointId,
                                                                                 size_t & index)
{
    for (auto & entry : mEndpointEntries)
    {
        if (entry.nodeID == nodeId && entry.endpointID == endpointId)
        {
            index = static_cast<size_t>(&entry - &mEndpointEntries[0]);
            return CHIP_NO_ERROR;
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR JointFabricDatastore::AddGroupIDToEndpointForNode(NodeId nodeId, chip::EndpointId endpointId, chip::GroupId groupId)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t index = 0;
    ReturnErrorOnFailure(IsNodeIdAndEndpointInEndpointInformationEntries(nodeId, endpointId, index));

    VerifyOrReturnError(IsGroupIDInDatastore(groupId, index) == CHIP_NO_ERROR, CHIP_IM_GLOBAL_STATUS(ConstraintError));

    auto groupMatch = [nodeId, endpointId, groupId](const auto & entry) {
        return entry.nodeID == nodeId && entry.endpointID == endpointId && entry.groupID == groupId;
    };
    auto existing = std::find_if(mEndpointGroupIDEntries.begin(), mEndpointGroupIDEntries.end(), groupMatch);
    if (existing != mEndpointGroupIDEntries.end() && !HasRemovalIntent(*existing))
    {
        return CHIP_NO_ERROR;
    }
    VerifyOrReturnError(existing != mEndpointGroupIDEntries.end() || mEndpointGroupIDEntries.size() < kMaxEndpointGroupIDEntries,
                        StorageLimitReached(DatastoreList::kEndpointGroupIDs));

    // The node needs the group's key set before the group can be added.
    std::optional<uint16_t> groupKeySetId;
    if (!mGroupInformationEntries[index].groupKeySetID.IsNull())
    {
        groupKeySetId = mGroupInformationEntries[index].groupKeySetID.Value();
    }
    auto keySetMatch = [nodeId, groupKeySetId](const auto & entry) {
        return entry.nodeID == nodeId && entry.groupKeySetID == groupKeySetId.value_or(0);
    };
    auto existingKeySet = std::find_if(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), keySetMatch);
    const bool keySetNeeded =
        groupKeySetId.has_value() && (existingKeySet == mNodeKeySetEntries.end() || HasRemovalIntent(*existingKeySet));
    VerifyOrReturnError(existingKeySet != mNodeKeySetEntries.end() || !keySetNeeded ||
                            mNodeKeySetEntries.size() < kMaxNodeKeySetEntries,
                        StorageLimitReached(DatastoreList::kNodeKeySets));

    // Checked before any change, so that a BUSY rejection leaves the datastore as it was.
    VerifyOrReturnError(HasNodeSyncCapacity(nodeId, keySetNeeded ? 2 : 1), CHIP_IM_GLOBAL_STATUS(Busy));

    if (existing != mEndpointGroupIDEntries.end())
    {
        // Adding an entry that is being removed cancels the removal.
        CancelRemoval(*existing);
    }
    else
    {
        datastore::EndpointGroupIDEntryStruct newGroupEntry;
        newGroupEntry.nodeID            = nodeId;
        newGroupEntry.endpointID        = endpointId;
        newGroupEntry.groupID           = groupId;
        newGroupEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
        mEndpointGroupIDEntries.push_back(newGroupEntry);
    }
    mEndpointGroupTombstones.erase(std::remove_if(mEndpointGroupTombstones.begin(), mEndpointGroupTombstones.end(), groupMatch),
                                   mEndpointGroupTombstones.end());

    CHIP_ERROR firstErr = CHIP_NO_ERROR;
    if (keySetNeeded)
    {
        if (existingKeySet != mNodeKeySetEntries.end())
        {
            // Adding an entry that is being removed cancels the removal.
            CancelRemoval(*existingKeySet);
        }
        else
        {
            datastore::NodeKeySetEntryStruct newNodeKeySet;
            newNodeKeySet.nodeID            = nodeId;
            newNodeKeySet.groupKeySetID     = *groupKeySetId;
            newNodeKeySet.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
            mNodeKeySetEntries.push_back(newNodeKeySet);
        }
        mNodeKeySetTombstones.erase(std::remove_if(mNodeKeySetTombstones.begin(), mNodeKeySetTombstones.end(), keySetMatch),
                                    mNodeKeySetTombstones.end());

        firstErr = RunOrQueueNodeSync(
            nodeId, [this, nodeId, keySetId = *groupKeySetId]() { return StartNodeKeySetEntrySync(nodeId, keySetId); });
    }

    // Queued after the key set, so that it starts once the key set sync has finished.
    const std::optional<uint16_t> requiredKeySetId = keySetNeeded ? groupKeySetId : std::nullopt;
    CHIP_ERROR groupErr = RunOrQueueNodeSync(nodeId, [this, nodeId, endpointId, groupId, requiredKeySetId]() {
        return StartEndpointGroupEntrySync(nodeId, endpointId, groupId, requiredKeySetId);
    });
    return firstErr != CHIP_NO_ERROR ? firstErr : groupErr;
}

CHIP_ERROR JointFabricDatastore::RemoveGroupIDFromEndpointForNode(NodeId nodeId, chip::EndpointId endpointId, chip::GroupId groupId)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t index = 0;
    ReturnErrorOnFailure(IsNodeIdAndEndpointInEndpointInformationEntries(nodeId, endpointId, index));

    auto group = std::find_if(mEndpointGroupIDEntries.begin(), mEndpointGroupIDEntries.end(), [&](const auto & entry) {
        return entry.nodeID == nodeId && entry.endpointID == endpointId && entry.groupID == groupId;
    });
    VerifyOrReturnError(group != mEndpointGroupIDEntries.end(), CHIP_IM_GLOBAL_STATUS(NotFound));

    auto keySet = mNodeKeySetEntries.end();
    if (IsGroupIDInDatastore(groupId, index) == CHIP_NO_ERROR && !mGroupInformationEntries[index].groupKeySetID.IsNull())
    {
        const uint16_t groupKeySetId = mGroupInformationEntries[index].groupKeySetID.Value();
        keySet                       = std::find_if(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(),
                                                    [&](const auto & entry) { return entry.nodeID == nodeId && entry.groupKeySetID == groupKeySetId; });
    }

    // Checked before any change, so that a BUSY rejection leaves the datastore as it was.
    VerifyOrReturnError(HasNodeSyncCapacity(nodeId, keySet != mNodeKeySetEntries.end() ? 2 : 1), CHIP_IM_GLOBAL_STATUS(Busy));

    MarkRemovalRequested(*group);
    std::optional<uint16_t> keySetIdToRemove;
    if (keySet != mNodeKeySetEntries.end())
    {
        MarkRemovalRequested(*keySet);
        keySetIdToRemove = keySet->groupKeySetID;
    }

    // Syncs start only after every change: one that completes synchronously can erase entries. The group is removed
    // before its key set.
    CHIP_ERROR firstErr = RunOrQueueNodeSync(nodeId, [this, nodeId, endpointId, groupId]() {
        return StartEndpointGroupEntrySync(nodeId, endpointId, groupId, std::nullopt);
    });
    if (keySetIdToRemove.has_value())
    {
        CHIP_ERROR keySetErr = RunOrQueueNodeSync(
            nodeId, [this, nodeId, keySetId = *keySetIdToRemove]() { return StartNodeKeySetEntrySync(nodeId, keySetId); });
        if (firstErr == CHIP_NO_ERROR)
        {
            firstErr = keySetErr;
        }
    }

    return firstErr;
}

// A removed entry's ListID is not given again until the IDs wrap, so a stale remove from another Administrator can't
// remove a different entry.
CHIP_ERROR JointFabricDatastore::GenerateAndAssignAUniqueListID(uint16_t & listId, Span<const uint16_t> reserved)
{
    auto inUse = [this, reserved](uint16_t id) {
        auto matches = [id](const auto & entry) { return entry.listID == id; };
        return std::find(reserved.begin(), reserved.end(), id) != reserved.end() ||
            std::any_of(mACLEntries.begin(), mACLEntries.end(), matches) ||
            std::any_of(mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(), matches) ||
            std::any_of(mBindingTombstones.begin(), mBindingTombstones.end(), matches);
    };
    uint16_t id;
    VerifyOrReturnError(detail::FindFreeListId(mNextListId, kFirstListId, inUse, id), CHIP_IM_GLOBAL_STATUS(ResourceExhausted));

    AnchorRecord record = CurrentAnchorRecord();
    record.nextListId   = detail::NextListId(id, kFirstListId);
    ReturnErrorOnFailure(SaveAnchorRecord(record));

    listId      = id;
    mNextListId = record.nextListId;
    return CHIP_NO_ERROR;
}

namespace detail {

bool BindingTargetValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding1,
                              const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding2)
{
    if (binding1.node.HasValue() && binding2.node.HasValue())
    {
        if (binding1.node.Value() != binding2.node.Value())
        {
            return false;
        }
    }
    else if (binding1.node.HasValue() || binding2.node.HasValue())
    {
        return false;
    }

    if (binding1.group.HasValue() && binding2.group.HasValue())
    {
        if (binding1.group.Value() != binding2.group.Value())
        {
            return false;
        }
    }
    else if (binding1.group.HasValue() || binding2.group.HasValue())
    {
        return false;
    }

    if (binding1.endpoint.HasValue() && binding2.endpoint.HasValue())
    {
        if (binding1.endpoint.Value() != binding2.endpoint.Value())
        {
            return false;
        }
    }
    else if (binding1.endpoint.HasValue() || binding2.endpoint.HasValue())
    {
        return false;
    }

    if (binding1.cluster.HasValue() && binding2.cluster.HasValue())
    {
        if (binding1.cluster.Value() != binding2.cluster.Value())
        {
            return false;
        }
    }
    else if (binding1.cluster.HasValue() || binding2.cluster.HasValue())
    {
        return false;
    }

    return true;
}

bool BindingEntryValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & a,
                             const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & b)
{
    return a.endpointID == b.endpointID && BindingTargetValueEquals(a.binding, b.binding);
}

std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type>
ApplyBindingEdit(const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type> & current,
                 const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type & entry)
{
    auto result        = current;
    const auto matches = [&entry](const auto & candidate) { return BindingEntryValueEquals(candidate, entry); };

    if (entry.statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending)
    {
        result.erase(std::remove_if(result.begin(), result.end(), matches), result.end());
        return result;
    }

    if (std::none_of(result.begin(), result.end(), matches))
    {
        result.push_back(entry);
    }
    return result;
}

} // namespace detail

bool JointFabricDatastore::BindingMatches(
    const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding1,
    const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding2)
{
    return detail::BindingTargetValueEquals(binding1, binding2);
}

CHIP_ERROR
JointFabricDatastore::AddBindingToEndpointForNode(
    NodeId nodeId, chip::EndpointId endpointId,
    const Clusters::JointFabricDatastore::Structs::DatastoreBindingTargetStruct::Type & binding)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t index = 0;
    ReturnErrorOnFailure(IsNodeIdAndEndpointInEndpointInformationEntries(nodeId, endpointId, index));

    datastore::EndpointBindingEntryStruct newBindingEntry;
    auto existing = std::find_if(mEndpointBindingEntries.begin(), mEndpointBindingEntries.end(), [&](const auto & entry) {
        return entry.nodeID == nodeId && entry.endpointID == endpointId && BindingMatches(entry.binding, binding);
    });
    if (existing != mEndpointBindingEntries.end() && !HasRemovalIntent(*existing))
    {
        return CHIP_NO_ERROR;
    }

    // Checked before any change, so that a BUSY rejection leaves the datastore as it was.
    VerifyOrReturnError(HasNodeSyncCapacity(nodeId), CHIP_IM_GLOBAL_STATUS(Busy));

    if (existing != mEndpointBindingEntries.end())
    {
        // Adding an entry that is being removed cancels the removal.
        CancelRemoval(*existing);
        newBindingEntry = *existing;
    }
    else
    {
        VerifyOrReturnError(mEndpointBindingEntries.size() < kMaxEndpointBindingEntries,
                            StorageLimitReached(DatastoreList::kEndpointBindings));

        // Create a new binding entry
        newBindingEntry.nodeID     = nodeId;
        newBindingEntry.endpointID = endpointId;
        newBindingEntry.binding    = binding;
        ReturnErrorOnFailure(GenerateAndAssignAUniqueListID(newBindingEntry.listID));
        newBindingEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;

        // Add the new binding entry to the datastore
        mEndpointBindingEntries.push_back(newBindingEntry);
    }
    mBindingTombstones.erase(std::remove_if(mBindingTombstones.begin(), mBindingTombstones.end(),
                                            [&newBindingEntry](const auto & t) {
                                                return t.nodeID == newBindingEntry.nodeID &&
                                                    detail::BindingEntryValueEquals(t, newBindingEntry);
                                            }),
                             mBindingTombstones.end());

    const uint16_t listId = newBindingEntry.listID;
    return RunOrQueueNodeSync(nodeId,
                              [this, nodeId, endpointId, listId]() { return StartBindingEntrySync(nodeId, endpointId, listId); });
}

CHIP_ERROR
JointFabricDatastore::RemoveBindingFromEndpointForNode(uint16_t listId, NodeId nodeId, chip::EndpointId endpointId)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t index = 0;
    ReturnErrorOnFailure(IsNodeIdAndEndpointInEndpointInformationEntries(nodeId, endpointId, index));

    for (auto it = mEndpointBindingEntries.begin(); it != mEndpointBindingEntries.end(); ++it)
    {
        if (it->nodeID == nodeId && it->listID == listId && it->endpointID == endpointId)
        {
            VerifyOrReturnError(HasNodeSyncCapacity(nodeId), CHIP_IM_GLOBAL_STATUS(Busy));
            MarkRemovalRequested(*it);
            return RunOrQueueNodeSync(
                nodeId, [this, nodeId, endpointId, listId]() { return StartBindingEntrySync(nodeId, endpointId, listId); });
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

namespace detail {

bool AclTargetValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlTargetStruct::Type & target1,
                          const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlTargetStruct::Type & target2)
{
    if (!target1.cluster.IsNull() && !target2.cluster.IsNull())
    {
        if (target1.cluster.Value() != target2.cluster.Value())
        {
            return false;
        }
    }
    else if (!target1.cluster.IsNull() || !target2.cluster.IsNull())
    {
        return false;
    }

    if (!target1.endpoint.IsNull() && !target2.endpoint.IsNull())
    {
        if (target1.endpoint.Value() != target2.endpoint.Value())
        {
            return false;
        }
    }
    else if (!target1.endpoint.IsNull() || !target2.endpoint.IsNull())
    {
        return false;
    }

    if (!target1.deviceType.IsNull() && !target2.deviceType.IsNull())
    {
        if (target1.deviceType.Value() != target2.deviceType.Value())
        {
            return false;
        }
    }
    else if (!target1.deviceType.IsNull() || !target2.deviceType.IsNull())
    {
        return false;
    }

    return true;
}

namespace {

template <typename T>
Span<const T> ListOrEmpty(const DataModel::Nullable<DataModel::List<const T>> & list)
{
    return list.IsNull() ? Span<const T>() : Span<const T>(list.Value().data(), list.Value().size());
}

} // namespace

bool AclEntryValueEquals(const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type & a,
                         const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type & b)
{
    if (a.privilege != b.privilege || a.authMode != b.authMode)
    {
        return false;
    }

    const auto subjectsA = ListOrEmpty(a.subjects);
    const auto subjectsB = ListOrEmpty(b.subjects);
    if (!std::is_permutation(subjectsA.begin(), subjectsA.end(), subjectsB.begin(), subjectsB.end()))
    {
        return false;
    }

    const auto targetsA = ListOrEmpty(a.targets);
    const auto targetsB = ListOrEmpty(b.targets);
    return std::is_permutation(targetsA.begin(), targetsA.end(), targetsB.begin(), targetsB.end(), AclTargetValueEquals);
}

std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type>
ApplyAclEdit(const std::vector<Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type> & current,
             const Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type & entry,
             const std::optional<Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type> & superseded)
{
    using AccessControlEntryType = Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type;

    auto result = current;

    const auto eraseEqual = [&result](const AccessControlEntryType & value) {
        result.erase(std::remove_if(result.begin(), result.end(),
                                    [&value](const auto & candidate) { return AclEntryValueEquals(candidate.ACLEntry, value); }),
                     result.end());
    };

    if (superseded.has_value())
    {
        eraseEqual(superseded.value());
    }

    if (entry.statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending)
    {
        eraseEqual(entry.ACLEntry);
        return result;
    }

    if (std::none_of(result.begin(), result.end(),
                     [&entry](const auto & candidate) { return AclEntryValueEquals(candidate.ACLEntry, entry.ACLEntry); }))
    {
        result.push_back(entry);
    }
    return result;
}

} // namespace detail

Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type
JointFabricDatastore::EncodeAclEntryForSync(const datastore::ACLEntryStruct & entry) const
{
    Clusters::JointFabricDatastore::Structs::DatastoreACLEntryStruct::Type encoded;
    encoded.nodeID      = entry.nodeID;
    encoded.listID      = entry.listID;
    encoded.ACLEntry    = EncodeAccessControlEntry(entry.ACLEntry);
    encoded.statusEntry = entry.statusEntry;
    return encoded;
}

void JointFabricDatastore::RecordTombstoneIfRemoving(const datastore::ACLEntryStruct & entry)
{
    if (HasRemovalIntent(entry))
    {
        PushTombstone(mAclTombstones, AclTombstone{ entry.nodeID, entry.ACLEntry, entry.supersededValue }, kMaxACLEntries);
    }
}

void JointFabricDatastore::RecordTombstoneIfRemoving(const datastore::EndpointBindingEntryStruct & entry)
{
    if (HasRemovalIntent(entry))
    {
        PushTombstone(
            mBindingTombstones,
            static_cast<const Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type &>(entry),
            kMaxEndpointBindingEntries);
    }
}

void JointFabricDatastore::RecordTombstoneIfRemoving(const datastore::EndpointGroupIDEntryStruct & entry)
{
    if (HasRemovalIntent(entry))
    {
        PushTombstone(
            mEndpointGroupTombstones,
            static_cast<const Clusters::JointFabricDatastore::Structs::DatastoreEndpointGroupIDEntryStruct::Type &>(entry),
            kMaxEndpointGroupIDEntries);
    }
}

void JointFabricDatastore::RecordTombstoneIfRemoving(const datastore::NodeKeySetEntryStruct & entry)
{
    if (HasRemovalIntent(entry))
    {
        PushTombstone(mNodeKeySetTombstones,
                      static_cast<const Clusters::JointFabricDatastore::Structs::DatastoreNodeKeySetEntryStruct::Type &>(entry),
                      kMaxNodeKeySetEntries);
    }
}

CHIP_ERROR JointFabricDatastore::RunOrQueueNodeSync(NodeId nodeId, std::function<CHIP_ERROR()> start)
{
    auto & queue = mNodeSyncQueues[nodeId];
    if (queue.inFlight)
    {
        VerifyOrReturnError(queue.waiting.size() < kMaxQueuedNodeSyncs, CHIP_IM_GLOBAL_STATUS(Busy));
        queue.waiting.push_back(std::move(start));
        return CHIP_NO_ERROR;
    }
    queue.inFlight = true;
    return start();
}

void JointFabricDatastore::FinishNodeSync(NodeId nodeId)
{
    PersistListsOnExit persistLists(*this);
    auto it = mNodeSyncQueues.find(nodeId);
    if (it == mNodeSyncQueues.end())
    {
        return;
    }
    if (it->second.waiting.empty())
    {
        mNodeSyncQueues.erase(it);
        return;
    }
    auto next = std::move(it->second.waiting.front());
    it->second.waiting.pop_front();
    // A failure to start is recorded on the entry by the operation itself.
    LogErrorOnFailure(next());
}

bool JointFabricDatastore::IsNodeSyncIdle(NodeId nodeId) const
{
    return mNodeSyncQueues.find(nodeId) == mNodeSyncQueues.end();
}

bool JointFabricDatastore::HasNodeSyncCapacity(NodeId nodeId, size_t count) const
{
    auto it = mNodeSyncQueues.find(nodeId);
    if (it == mNodeSyncQueues.end())
    {
        // The first operation starts at once.
        return count <= kMaxQueuedNodeSyncs + 1;
    }
    return it->second.waiting.size() + count <= kMaxQueuedNodeSyncs;
}

bool JointFabricDatastore::HasNodeSyncCapacity(const std::map<NodeId, size_t> & countsPerNode) const
{
    return std::all_of(countsPerNode.begin(), countsPerNode.end(),
                       [this](const auto & nodeCount) { return HasNodeSyncCapacity(nodeCount.first, nodeCount.second); });
}

CHIP_ERROR JointFabricDatastore::StartAclEntrySync(NodeId nodeId, uint16_t listId)
{
    auto match = [nodeId, listId](const auto & entry) { return entry.nodeID == nodeId && entry.listID == listId; };
    auto it    = std::find_if(mACLEntries.begin(), mACLEntries.end(), match);
    if (it == mACLEntries.end() ||
        (!HasRemovalIntent(*it) && it->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted))
    {
        FinishNodeSync(nodeId);
        return CHIP_NO_ERROR;
    }

    const bool removal        = HasRemovalIntent(*it);
    auto payload              = EncodeAclEntryForSync(*it);
    payload.statusEntry.state = removal ? Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending
                                        : Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
    std::optional<Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::Type> superseded;
    if (it->supersededValue.has_value())
    {
        superseded = EncodeAccessControlEntry(*it->supersededValue);
    }

    // The result applies only if the entry is still being added or removed as when the sync started.
    auto sameOperation  = [match, removal](const auto & entry) { return match(entry) && HasRemovalIntent(entry) == removal; };
    CHIP_ERROR startErr = mDelegate->SyncNode(
        nodeId, payload, superseded,
        [this, nodeId, match, sameOperation, removal, sentValue = it->ACLEntry, generation = mSyncGeneration](CHIP_ERROR syncErr) {
            VerifyOrReturn(generation == mSyncGeneration);
            if (syncErr != CHIP_NO_ERROR)
            {
                detail::MarkEntrySyncFailedIfFound(mACLEntries, sameOperation, syncErr);
            }
            else if (removal)
            {
                mACLEntries.erase(std::remove_if(mACLEntries.begin(), mACLEntries.end(), sameOperation), mACLEntries.end());
            }
            else
            {
                // The node now holds the value sent here, also if the entry was marked for removal meanwhile: its
                // removal must remove that value, not the one this sync replaced.
                auto entry = std::find_if(mACLEntries.begin(), mACLEntries.end(), match);
                if (entry != mACLEntries.end())
                {
                    if (detail::AclEntryValueEquals(EncodeAccessControlEntry(entry->ACLEntry), EncodeAccessControlEntry(sentValue)))
                    {
                        entry->supersededValue.reset();
                        if (!HasRemovalIntent(*entry))
                        {
                            entry->statusEntry.state       = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;
                            entry->statusEntry.failureCode = 0;
                        }
                    }
                    else
                    {
                        // Changed while this sync was in flight: the queued sync replaces or removes the value sent here.
                        entry->supersededValue = sentValue;
                    }
                }
            }
            FinishNodeSync(nodeId);
        });
    if (startErr != CHIP_NO_ERROR)
    {
        detail::MarkEntrySyncFailedIfFound(mACLEntries, sameOperation, startErr);
        FinishNodeSync(nodeId);
    }
    return startErr;
}

template <typename Wire, typename Entry, typename Match>
CHIP_ERROR JointFabricDatastore::StartEntrySync(std::vector<Entry> & entries, NodeId nodeId, Match match)
{
    auto it = std::find_if(entries.begin(), entries.end(), match);
    if (it == entries.end() ||
        (!HasRemovalIntent(*it) && it->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted))
    {
        FinishNodeSync(nodeId);
        return CHIP_NO_ERROR;
    }

    const bool removal        = HasRemovalIntent(*it);
    const uint32_t revision   = it->syncRevision;
    Wire payload              = *it;
    payload.statusEntry.state = removal ? Clusters::JointFabricDatastore::DatastoreStateEnum::kDeletePending
                                        : Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;

    // The result applies only if the entry is still being added or removed as when the sync started.
    auto sameOperation  = [match, removal](const auto & entry) { return match(entry) && HasRemovalIntent(entry) == removal; };
    CHIP_ERROR startErr = mDelegate->SyncNode(
        nodeId, payload,
        [this, &entries, nodeId, sameOperation, removal, revision, generation = mSyncGeneration](CHIP_ERROR syncErr) {
            VerifyOrReturn(generation == mSyncGeneration);
            if (syncErr != CHIP_NO_ERROR)
            {
                // Recorded even if the entry has been marked for another sync since, which still runs: the node holds
                // neither value, and StartEndpointGroupEntrySync holds back a group add while its key set has failed.
                detail::MarkEntrySyncFailedIfFound(entries, sameOperation, syncErr);
            }
            else if (removal)
            {
                auto entry = std::find_if(entries.begin(), entries.end(), sameOperation);
                if (entry != entries.end())
                {
                    entries.erase(entry);
                }
            }
            else
            {
                // An entry marked for another sync since has a newer value than the one the node now holds, which the
                // queued sync sends.
                detail::MarkEntryCommittedIfFound(entries, [&sameOperation, revision](const auto & entry) {
                    return sameOperation(entry) && entry.syncRevision == revision;
                });
            }
            FinishNodeSync(nodeId);
        });
    if (startErr != CHIP_NO_ERROR)
    {
        detail::MarkEntrySyncFailedIfFound(entries, sameOperation, startErr);
        FinishNodeSync(nodeId);
    }
    return startErr;
}

CHIP_ERROR JointFabricDatastore::StartBindingEntrySync(NodeId nodeId, EndpointId endpointId, uint16_t listId)
{
    return StartEntrySync<Clusters::JointFabricDatastore::Structs::DatastoreEndpointBindingEntryStruct::Type>(
        mEndpointBindingEntries, nodeId, [nodeId, endpointId, listId](const auto & entry) {
            return entry.nodeID == nodeId && entry.endpointID == endpointId && entry.listID == listId;
        });
}

CHIP_ERROR JointFabricDatastore::StartEndpointGroupEntrySync(NodeId nodeId, EndpointId endpointId, GroupId groupId,
                                                             std::optional<uint16_t> requiredKeySetId)
{
    auto match = [nodeId, endpointId, groupId](const auto & entry) {
        return entry.nodeID == nodeId && entry.endpointID == endpointId && entry.groupID == groupId;
    };

    if (requiredKeySetId.has_value())
    {
        // Adding the group maps it to its key set on the node, which fails with an unrecoverable CONSTRAINT_ERROR
        // while the node lacks the key set. RefreshNode would then drop the group entry, so it is left Pending for
        // RefreshNode to sync once the key set is in place.
        auto group  = std::find_if(mEndpointGroupIDEntries.begin(), mEndpointGroupIDEntries.end(), match);
        auto keySet = std::find_if(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), [&](const auto & entry) {
            return entry.nodeID == nodeId && entry.groupKeySetID == *requiredKeySetId;
        });
        if (group != mEndpointGroupIDEntries.end() && !HasRemovalIntent(*group) && keySet != mNodeKeySetEntries.end() &&
            keySet->statusEntry.state == Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitFailed)
        {
            ChipLogError(AppServer, "Not adding group 0x%04x to node 0x" ChipLogFormatX64 ": its key set %u failed to sync",
                         groupId, ChipLogValueX64(nodeId), *requiredKeySetId);
            FinishNodeSync(nodeId);
            return CHIP_NO_ERROR;
        }
    }

    return StartEntrySync<Clusters::JointFabricDatastore::Structs::DatastoreEndpointGroupIDEntryStruct::Type>(
        mEndpointGroupIDEntries, nodeId, match);
}

CHIP_ERROR JointFabricDatastore::StartNodeKeySetEntrySync(NodeId nodeId, uint16_t groupKeySetId)
{
    return StartEntrySync<Clusters::JointFabricDatastore::Structs::DatastoreNodeKeySetEntryStruct::Type>(
        mNodeKeySetEntries, nodeId,
        [nodeId, groupKeySetId](const auto & entry) { return entry.nodeID == nodeId && entry.groupKeySetID == groupKeySetId; });
}

void JointFabricDatastore::MarkRefreshFailed(NodeId nodeId, CHIP_ERROR err)
{
    if (mRefreshingNodeId == nodeId)
    {
        ChipLogError(AppServer, "Sync during refresh of node 0x" ChipLogFormatX64 " failed: %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(nodeId), err.Format());
        mRefreshHadFailure = true;
    }
}

void JointFabricDatastore::FinishRefresh(CHIP_ERROR err)
{
    PersistListsOnExit persistLists(*this);
    if (mRefreshingNodeId == kUndefinedNodeId)
    {
        return;
    }

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Refresh of node 0x" ChipLogFormatX64 " ended: %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(mRefreshingNodeId), err.Format());
    }

    const NodeId finishedNodeId = mRefreshingNodeId;
    ResetRefreshState();

    // Operations queued behind the refresh start now.
    FinishNodeSync(finishedNodeId);
}

CHIP_ERROR
JointFabricDatastore::AddACLToNode(
    NodeId nodeId, const Clusters::JointFabricDatastore::Structs::DatastoreAccessControlEntryStruct::DecodableType & aclEntry)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    ReturnErrorOnFailure(IsNodeIdInNodeInformationEntries(nodeId));

    datastore::AccessControlEntryStruct value;
    ReturnErrorOnFailure(CopyAccessControlEntry(aclEntry, value));

    // Matched as the node matches it (see detail::ApplyAclEdit): two entries that differ only in subject or target
    // order are one entry on the node, and removing either would remove both.
    const auto encodedValue                 = EncodeAccessControlEntry(value);
    datastore::ACLEntryStruct * storedEntry = nullptr;
    for (auto & entry : mACLEntries)
    {
        if (entry.nodeID == nodeId && detail::AclEntryValueEquals(EncodeAccessControlEntry(entry.ACLEntry), encodedValue))
        {
            if (!HasRemovalIntent(entry))
            {
                return CHIP_NO_ERROR;
            }
            storedEntry = &entry;
            break;
        }
    }

    // Checked before any change, so that a BUSY rejection leaves the datastore as it was.
    VerifyOrReturnError(HasNodeSyncCapacity(nodeId), CHIP_IM_GLOBAL_STATUS(Busy));

    if (storedEntry != nullptr)
    {
        // Adding an entry that is being removed cancels the removal.
        CancelRemoval(*storedEntry);
    }
    else
    {
        VerifyOrReturnError(mACLEntries.size() < kMaxACLEntries, StorageLimitReached(DatastoreList::kACLs));
        // Create a new ACL entry
        datastore::ACLEntryStruct newACLEntry;
        newACLEntry.nodeID            = nodeId;
        newACLEntry.ACLEntry          = std::move(value);
        newACLEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;

        ReturnErrorOnFailure(GenerateAndAssignAUniqueListID(newACLEntry.listID));

        // Add the new ACL entry to the datastore
        mACLEntries.push_back(newACLEntry);
        storedEntry = &mACLEntries.back();
    }

    const auto addedValue = EncodeAccessControlEntry(storedEntry->ACLEntry);
    mAclTombstones.erase(
        std::remove_if(mAclTombstones.begin(), mAclTombstones.end(),
                       [nodeId, &addedValue](const auto & t) { return AclTombstoneMatches(t, nodeId, addedValue); }),
        mAclTombstones.end());

    const uint16_t listId = storedEntry->listID;
    return RunOrQueueNodeSync(nodeId, [this, nodeId, listId]() { return StartAclEntrySync(nodeId, listId); });
}

CHIP_ERROR JointFabricDatastore::RemoveACLFromNode(uint16_t listId, NodeId nodeId)
{
    PersistListsOnExit persistLists(*this);
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);

    ReturnErrorOnFailure(IsNodeIdInNodeInformationEntries(nodeId));

    for (auto it = mACLEntries.begin(); it != mACLEntries.end(); ++it)
    {
        if (it->nodeID == nodeId && it->listID == listId)
        {
            VerifyOrReturnError(HasNodeSyncCapacity(nodeId), CHIP_IM_GLOBAL_STATUS(Busy));
            MarkRemovalRequested(*it);
            return RunOrQueueNodeSync(nodeId, [this, nodeId, listId]() { return StartAclEntrySync(nodeId, listId); });
        }
    }

    return CHIP_IM_GLOBAL_STATUS(NotFound);
}

CHIP_ERROR JointFabricDatastore::QueueNodeKeySetSyncs(const std::vector<NodeId> & nodeIds, uint16_t groupKeySetId)
{
    CHIP_ERROR firstErr = CHIP_NO_ERROR;
    for (const NodeId nodeId : nodeIds)
    {
        CHIP_ERROR err =
            RunOrQueueNodeSync(nodeId, [this, nodeId, groupKeySetId]() { return StartNodeKeySetEntrySync(nodeId, groupKeySetId); });
        if (firstErr == CHIP_NO_ERROR)
        {
            firstErr = err;
        }
    }
    return firstErr;
}

std::unordered_set<NodeId> JointFabricDatastore::NodesInGroup(GroupId groupId) const
{
    std::unordered_set<NodeId> nodes;
    for (const auto & entry : mEndpointGroupIDEntries)
    {
        if (entry.groupID == groupId)
        {
            nodes.insert(entry.nodeID);
        }
    }
    return nodes;
}

bool JointFabricDatastore::HasNodeKeySetRoom(GroupId groupId, uint16_t groupKeySetId) const
{
    size_t added = 0;
    for (const auto nodeId : NodesInGroup(groupId))
    {
        added += std::none_of(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), [nodeId, groupKeySetId](const auto & e) {
            return e.nodeID == nodeId && e.groupKeySetID == groupKeySetId;
        });
    }
    return mNodeKeySetEntries.size() + added <= kMaxNodeKeySetEntries;
}

CHIP_ERROR JointFabricDatastore::AddNodeKeySetEntry(GroupId groupId, uint16_t groupKeySetId)
{
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(HasNodeKeySetRoom(groupId, groupKeySetId), StorageLimitReached(DatastoreList::kNodeKeySets));

    std::vector<NodeId> nodesToSync;
    for (const auto nodeId : NodesInGroup(groupId))
    {
        auto match = [nodeId, groupKeySetId](const auto & e) { return e.nodeID == nodeId && e.groupKeySetID == groupKeySetId; };

        // Skip if a matching NodeKeySet entry already exists for this node, unless it is being removed:
        // adding an entry that is being removed cancels the removal.
        auto existing = std::find_if(mNodeKeySetEntries.begin(), mNodeKeySetEntries.end(), match);
        if (existing != mNodeKeySetEntries.end())
        {
            if (!HasRemovalIntent(*existing))
            {
                continue;
            }
            CancelRemoval(*existing);
        }
        else
        {
            datastore::NodeKeySetEntryStruct newEntry;
            newEntry.nodeID            = nodeId;
            newEntry.groupKeySetID     = groupKeySetId;
            newEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
            mNodeKeySetEntries.push_back(newEntry);
        }
        mNodeKeySetTombstones.erase(std::remove_if(mNodeKeySetTombstones.begin(), mNodeKeySetTombstones.end(), match),
                                    mNodeKeySetTombstones.end());
        nodesToSync.push_back(nodeId);
    }

    return QueueNodeKeySetSyncs(nodesToSync, groupKeySetId);
}

CHIP_ERROR JointFabricDatastore::RemoveNodeKeySetEntry(GroupId groupId, uint16_t groupKeySetId)
{
    // NOTE: this method assumes its ok to remove the keyset from each node (its not in use by any group)
    const auto nodesInGroup = NodesInGroup(groupId);

    std::vector<NodeId> nodesToSync;
    for (auto & entry : mNodeKeySetEntries)
    {
        if (entry.groupKeySetID == groupKeySetId && nodesInGroup.count(entry.nodeID) != 0)
        {
            MarkRemovalRequested(entry);
            nodesToSync.push_back(entry.nodeID);
        }
    }
    VerifyOrReturnError(!nodesToSync.empty(), CHIP_ERROR_NOT_FOUND);

    return QueueNodeKeySetSyncs(nodesToSync, groupKeySetId);
}

CHIP_ERROR JointFabricDatastore::TestAddNodeKeySetEntry(GroupId groupId, uint16_t groupKeySetId, NodeId nodeId)
{
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mNodeKeySetEntries.size() < kMaxNodeKeySetEntries, StorageLimitReached(DatastoreList::kNodeKeySets));

    datastore::NodeKeySetEntryStruct newEntry;
    newEntry.nodeID            = nodeId;
    newEntry.groupKeySetID     = groupKeySetId;
    newEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kPending;
    mNodeKeySetEntries.push_back(newEntry);

    auto match = [nodeId, groupKeySetId](const auto & e) { return e.nodeID == nodeId && e.groupKeySetID == groupKeySetId; };
    mNodeKeySetTombstones.erase(std::remove_if(mNodeKeySetTombstones.begin(), mNodeKeySetTombstones.end(), match),
                                mNodeKeySetTombstones.end());
    return RunOrQueueNodeSync(nodeId, [this, nodeId, groupKeySetId]() { return StartNodeKeySetEntrySync(nodeId, groupKeySetId); });
}

CHIP_ERROR JointFabricDatastore::TestAddEndpointEntry(EndpointId endpointId, NodeId nodeId, CharSpan friendlyName)
{
    VerifyOrReturnError(mEndpointEntries.size() < kMaxEndpointEntries, StorageLimitReached(DatastoreList::kEndpoints));
    PersistListsOnExit persistLists(*this);
    Clusters::JointFabricDatastore::Structs::DatastoreEndpointEntryStruct::Type newEntry;
    newEntry.nodeID     = nodeId;
    newEntry.endpointID = endpointId;
    SetEndpointFriendlyNameWithOwnedStorage(nodeId, endpointId, friendlyName, newEntry);

    mEndpointEntries.push_back(newEntry);

    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabricDatastore::ForceAddNodeKeySetEntry(uint16_t groupKeySetId, NodeId nodeId)
{
    VerifyOrReturnError(mNodeKeySetEntries.size() < kMaxNodeKeySetEntries, StorageLimitReached(DatastoreList::kNodeKeySets));
    datastore::NodeKeySetEntryStruct newEntry;
    newEntry.nodeID            = nodeId;
    newEntry.groupKeySetID     = groupKeySetId;
    newEntry.statusEntry.state = Clusters::JointFabricDatastore::DatastoreStateEnum::kCommitted;

    mNodeKeySetEntries.push_back(newEntry);
    return CHIP_NO_ERROR;
}

} // namespace app
} // namespace chip
