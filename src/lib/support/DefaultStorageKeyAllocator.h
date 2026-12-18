/*
 *
 *    Copyright (c) 2021-2024 Project CHIP Authors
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

#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/Base85.h>
#include <lib/support/CHIPMemString.h>

#include <stdio.h>

namespace chip {

/**
 * Represents a key used for addressing a specific storage element.
 *
 * May contain generic fixed keys (e.g. "g/fidx") or formatted fabric-specific
 * keys ("f/%x/..." where %x is the fabric index).
 */
class StorageKeyName
{
public:
    StorageKeyName(const StorageKeyName & other)             = default;
    StorageKeyName & operator=(const StorageKeyName & other) = default;

    ~StorageKeyName() { memset(mKeyNameBuffer, 0, sizeof(mKeyNameBuffer)); }

    const char * KeyName() const { return mKeyNameBuffer; }

    bool IsInitialized() const { return mKeyNameBuffer[0] != 0; }
    bool IsUninitialized() const { return mKeyNameBuffer[0] == 0; }
    bool operator!() const { return IsUninitialized(); }

    static StorageKeyName FromConst(const char * value)
    {
        StorageKeyName result;
        Platform::CopyString(result.mKeyNameBuffer, value);
        return result;
    }

    static StorageKeyName ENFORCE_FORMAT(1, 2) Formatted(const char * format, ...)
    {
        StorageKeyName result;

        va_list args;
        va_start(args, format);
        vsnprintf(result.mKeyNameBuffer, sizeof(result.mKeyNameBuffer), format, args);
        va_end(args);

        return result;
    }

    // Explicit 0-filled key. MUST be initialized later
    static StorageKeyName Uninitialized()
    {
        StorageKeyName result;
        return result;
    }

private:
    // May only be created by the underlying constructor methods
    StorageKeyName() {}

    // Contains the storage for the key name because some strings may be formatted.
    char mKeyNameBuffer[PersistentStorageDelegate::kKeyLengthMax + 1] = { 0 };
};

/**
 * This is the common key allocation policy for all classes using
 * PersistentStorageDelegate storage.
 *
 * Keys should have the following formats:
 *
 * * Keys that are not tied to a specific fabric: "g/....".
 * * Keys that are tied to a specific fabric: "f/%x/...." where the %x gets
 *   replaced by the fabric index.
 */
class DefaultStorageKeyAllocator
{
private:
    DefaultStorageKeyAllocator() = default;

public:
    // Fabric Table
    static StorageKeyName FabricIndexInfo() { return StorageKeyName::FromConst("g/fidx"); }
    static StorageKeyName FabricNOC(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/n", fabric); }
    static StorageKeyName FabricICAC(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/i", fabric); }
    static StorageKeyName FabricRCAC(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/r", fabric); }
    static StorageKeyName FabricVVSC(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/vvsc", fabric); }
    static StorageKeyName FabricVidVerificationStatement(FabricIndex fabric)
    {
        return StorageKeyName::Formatted("f/%x/vvs", fabric);
    }
    static StorageKeyName FabricMetadata(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/m", fabric); }
    static StorageKeyName FabricOpKey(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/o", fabric); }

    // Fail-safe handling
    static StorageKeyName FabricTableCommitMarkerKey() { return StorageKeyName::FromConst("g/fs/c"); }
    static StorageKeyName FailSafeNetworkConfig() { return StorageKeyName::FromConst("g/fs/n"); }

    // LastKnownGoodTime
    static StorageKeyName LastKnownGoodTimeKey() { return StorageKeyName::FromConst("g/lkgt"); }

    // Session resumption
    static StorageKeyName FabricSession(FabricIndex fabric, NodeId nodeId)
    {
        return StorageKeyName::Formatted("f/%x/s/%08" PRIX32 "%08" PRIX32, fabric, static_cast<uint32_t>(nodeId >> 32),
                                         static_cast<uint32_t>(nodeId));
    }

    static StorageKeyName SessionResumptionIndex() { return StorageKeyName::FromConst("g/sri"); }
    static StorageKeyName SessionResumption(const char * resumptionIdBase64)
    {
        return StorageKeyName::Formatted("g/s/%s", resumptionIdBase64);
    }

    // Access Control
    static StorageKeyName AccessControlAclEntry(FabricIndex fabric, size_t index)
    {
        return StorageKeyName::Formatted("f/%x/ac/0/%x", fabric, static_cast<unsigned>(index));
    }

    static StorageKeyName AccessControlExtensionEntry(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/ac/1", fabric); }

    // Group Message Counters
    static StorageKeyName GroupDataCounter() { return StorageKeyName::FromConst("g/gdc"); }
    static StorageKeyName GroupControlCounter() { return StorageKeyName::FromConst("g/gcc"); }

    // ICD Check-In Counter
    static StorageKeyName ICDCheckInCounter() { return StorageKeyName::FromConst("g/icd/cic"); }

    // Device Information Provider
    static StorageKeyName UserLabelLengthKey(EndpointId endpoint) { return StorageKeyName::Formatted("g/userlbl/%x", endpoint); }
    static StorageKeyName UserLabelIndexKey(EndpointId endpoint, uint32_t index)
    {
        return StorageKeyName::Formatted("g/userlbl/%x/%" PRIx32, endpoint, index);
    }

    // Group Data Provider

    // List of fabric indices that have endpoint-to-group associations defined.
    static StorageKeyName GroupFabricList() { return StorageKeyName::FromConst("g/gfl"); }
    static StorageKeyName FabricGroups(chip::FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/g", fabric); }
    static StorageKeyName FabricGroup(chip::FabricIndex fabric, chip::GroupId group)
    {
        return StorageKeyName::Formatted("f/%x/g/%x", fabric, group);
    }
    static StorageKeyName FabricGroupKey(chip::FabricIndex fabric, uint16_t index)
    {
        return StorageKeyName::Formatted("f/%x/gk/%x", fabric, index);
    }
    static StorageKeyName FabricGroupEndpoint(chip::FabricIndex fabric, chip::GroupId group, chip::EndpointId endpoint)
    {
        return StorageKeyName::Formatted("f/%x/g/%x/e/%x", fabric, group, endpoint);
    }
    static StorageKeyName FabricKeyset(chip::FabricIndex fabric, uint16_t keyset)
    {
        return StorageKeyName::Formatted("f/%x/k/%x", fabric, keyset);
    }

    static StorageKeyName AttributeValue(EndpointId endpointId, ClusterId clusterId, AttributeId attributeId)
    {
        // Needs at most 26 chars: 6 for "g/a///", 4 for the endpoint id, 8 each
        // for the cluster and attribute ids.
        return StorageKeyName::Formatted("g/a/%x/%" PRIx32 "/%" PRIx32, endpointId, clusterId, attributeId);
    }

    // Returns the key for Safely stored attributes.
    static StorageKeyName SafeAttributeValue(EndpointId endpointId, ClusterId clusterId, AttributeId attributeId)
    {
        // Needs at most 26 chars: 6 for "s/a///", 4 for the endpoint id, 8 each
        // for the cluster and attribute ids.
        return StorageKeyName::Formatted("g/sa/%x/%" PRIx32 "/%" PRIx32, endpointId, clusterId, attributeId);
    }

    // TODO: Should store fabric-specific parts of the binding list under keys
    // starting with "f/%x/".
    static StorageKeyName BindingTable() { return StorageKeyName::FromConst("g/bt"); }
    static StorageKeyName BindingTableEntry(uint8_t index) { return StorageKeyName::Formatted("g/bt/%x", index); }

    // ICD Management

    static StorageKeyName ICDManagementTableEntry(chip::FabricIndex fabric, uint16_t index)
    {
        return StorageKeyName::Formatted("f/%x/icd/%x", fabric, index);
    }

    // Thread Network Directory

    static StorageKeyName ThreadNetworkDirectoryIndex() { return StorageKeyName::FromConst("g/tnd/i"); }
    static StorageKeyName ThreadNetworkDirectoryDataset(uint64_t extendedPanId)
    {
        return StorageKeyName::Formatted("g/tnd/n/%08" PRIx32 "%08" PRIx32, // some platforms can't format uint64
                                         static_cast<uint32_t>(extendedPanId >> 32), static_cast<uint32_t>(extendedPanId));
    }

    // Thread Border Router Management

    // Present while the active dataset set via SetActiveDatasetRequest on the endpoint is not committed.
    static StorageKeyName ThreadBorderRouterManagementUncommittedDataset(EndpointId endpoint)
    {
        return StorageKeyName::Formatted("g/tbrm/%x/ud", endpoint);
    }

    // Network Identity Management

    static StorageKeyName NetworkIdentityManagementAdministratorSecret() { return StorageKeyName::FromConst("g/nim/nass"); }

    static StorageKeyName NetworkIdentityManagementNetworkIdentityIndex() { return StorageKeyName::FromConst("g/nim/ni"); }

    static StorageKeyName NetworkIdentityManagementNetworkIdentity(uint16_t niIndex)
    {
        return StorageKeyName::Formatted("g/nim/n/%04x", niIndex);
    }

    static StorageKeyName NetworkIdentityManagementClientIndex() { return StorageKeyName::FromConst("g/nim/ci"); }

    static StorageKeyName NetworkIdentityManagementClient(uint16_t clientIndex)
    {
        return StorageKeyName::Formatted("g/nim/c/%04x", clientIndex);
    }

    // Client identifier mapping: g/nim/@<base85-encoded identifier> = 7 + 25 = 32 chars
    // Uses FixedByteSpan<20> directly to avoid pulling in CHIPCert.h for CertificateKeyId.
    static StorageKeyName NetworkIdentityManagementClientIdentifierMapping(FixedByteSpan<20> identifier)
    {
        char base85[Base85EncodedLength(identifier.size())];
        SuccessOrDie(BytesToBase85(identifier.data(), identifier.size(), base85, sizeof(base85)));
        return StorageKeyName::Formatted("g/nim/@%.*s", static_cast<int>(sizeof(base85)), base85);
    }

    // OTA

    static StorageKeyName OTADefaultProviders() { return StorageKeyName::FromConst("g/o/dp"); }
    static StorageKeyName OTACurrentProvider() { return StorageKeyName::FromConst("g/o/cp"); }
    static StorageKeyName OTAUpdateToken() { return StorageKeyName::FromConst("g/o/ut"); }
    static StorageKeyName OTACurrentUpdateState() { return StorageKeyName::FromConst("g/o/us"); }
    static StorageKeyName OTATargetVersion() { return StorageKeyName::FromConst("g/o/tv"); }

    // Proximity Ranging

    static StorageKeyName ProximityRangingBleDeviceId() { return StorageKeyName::FromConst("g/pr/bledevid"); }

    // Event number counter.
    static StorageKeyName IMEventNumber() { return StorageKeyName::FromConst("g/im/ec"); }

    // Subscription resumption
    static StorageKeyName SubscriptionResumption(size_t index)
    {
        return StorageKeyName::Formatted("g/su/%x", static_cast<unsigned>(index));
    }
    static StorageKeyName SubscriptionResumptionMaxCount() { return StorageKeyName::Formatted("g/sum"); }

    // Number of scenes stored in a given endpoint's scene table, across all fabrics.
    static StorageKeyName EndpointSceneCountKey(EndpointId endpoint) { return StorageKeyName::Formatted("g/scc/e/%x", endpoint); }

    // Stores the scene count for a fabric for the given endpoint and a map between scene storage ids (<sceneId, groupId>) and
    // sceneIndex for a specific Fabric and endpoint.
    static StorageKeyName FabricSceneDataKey(FabricIndex fabric, EndpointId endpoint)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/sc", fabric, endpoint);
    }

    // Stores the actual scene data for a given scene on a given endpoint for a particular fabric.
    // idx corresponds to the indices read from FabricSceneDataKey.
    // SceneIndex
    static StorageKeyName FabricSceneKey(FabricIndex fabric, EndpointId endpoint, uint16_t idx)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/sc/%x", fabric, endpoint, idx);
    }

    // Time synchronization cluster
    static StorageKeyName TSTrustedTimeSource() { return StorageKeyName::FromConst("g/ts/tts"); }
    static StorageKeyName TSDefaultNTP() { return StorageKeyName::FromConst("g/ts/dntp"); }
    static StorageKeyName TSTimeZone() { return StorageKeyName::FromConst("g/ts/tz"); }
    static StorageKeyName TSDSTOffset() { return StorageKeyName::FromConst("g/ts/dsto"); }

    // FabricICDClientInfoCounter is only used by DefaultICDClientStorage
    // Records the number of ClientInfos for a particular fabric
    static StorageKeyName FabricICDClientInfoCounter(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/icdc", fabric); }

    // ICDClientInfoKey is only used by DefaultICDClientStorage
    // Stores/Loads all ICD clientInfos for a particular fabric
    static StorageKeyName ICDClientInfoKey(FabricIndex fabric) { return StorageKeyName::Formatted("f/%x/icdk", fabric); }

    // ICDFabricList is only used by DefaultICDClientStorage
    // when new fabric is created, this list needs to be updated,
    // when client init DefaultICDClientStorage, this table needs to be loaded.
    static StorageKeyName ICDFabricList() { return StorageKeyName::FromConst("g/icdfl"); }

    // JointFabricDatastoreNodeList and JointFabricDatastoreNodeEntry are only used by JointFabricDatastore.
    // The node list holds the ID of the first node. Each node entry holds the ID of the next node.
    static StorageKeyName JointFabricDatastoreNodeList() { return StorageKeyName::FromConst("g/jfds/nl"); }
    static StorageKeyName JointFabricDatastoreNodeEntry(NodeId nodeId)
    {
        return StorageKeyName::Formatted("g/jfds/n/%08" PRIX32 "%08" PRIX32, static_cast<uint32_t>(nodeId >> 32),
                                         static_cast<uint32_t>(nodeId));
    }

    // Anchor information, Status and the next ListID of the JointFabricDatastore.
    static StorageKeyName JointFabricDatastoreAnchor() { return StorageKeyName::FromConst("g/jfds/an"); }
    // The admin list holds the node IDs of the AdminList entries in order. Each entry is stored under its node ID.
    static StorageKeyName JointFabricDatastoreAdminList() { return StorageKeyName::FromConst("g/jfds/al"); }
    static StorageKeyName JointFabricDatastoreAdminEntry(NodeId nodeId)
    {
        return StorageKeyName::Formatted("g/jfds/a/%08" PRIX32 "%08" PRIX32, static_cast<uint32_t>(nodeId >> 32),
                                         static_cast<uint32_t>(nodeId));
    }
    // The key set list holds the GroupKeySetIDs of the GroupKeySetList entries in order. Each entry is stored under its ID.
    static StorageKeyName JointFabricDatastoreKeySetList() { return StorageKeyName::FromConst("g/jfds/kl"); }
    static StorageKeyName JointFabricDatastoreKeySetEntry(uint16_t groupKeySetId)
    {
        return StorageKeyName::Formatted("g/jfds/k/%04" PRIX16, groupKeySetId);
    }

    // Other JointFabricDatastore lists are stored by position: the count record holds the number of entries, and entry i is
    // stored under index i. `list` is a short name for the list, unique within the datastore.
    static StorageKeyName JointFabricDatastoreListCount(const char * list)
    {
        return StorageKeyName::Formatted("g/jfds/%s/n", list);
    }
    static StorageKeyName JointFabricDatastoreListEntry(const char * list, uint16_t index)
    {
        return StorageKeyName::Formatted("g/jfds/%s/%04" PRIX16, list, index);
    }

    // Terms and Conditions Acceptance Key
    // Stores the terms and conditions acceptance including terms and conditions revision, TLV encoded
    static StorageKeyName TermsAndConditionsAcceptance() { return StorageKeyName::FromConst("g/tc"); }

    // TLS Clusters Certs Keys, used by CertificateTableImpl to persist certificates for TLS clusters

    // Number of root certs stored in table for a given endpoint, across all fabrics.
    static StorageKeyName TlsRootCertEndpointCountKey(EndpointId endpoint)
    {
        return StorageKeyName::Formatted("g/tlsr/e/%x", endpoint);
    }

    // Stores information about root certs for the given fabric & endpoint
    static StorageKeyName TlsRootCertFabricDataKey(FabricIndex fabric, EndpointId endpoint)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/tlsr", fabric, endpoint);
    }

    // Stores the root cert payload for the given fabric & endpoint
    static StorageKeyName TlsRootCertEntityKey(FabricIndex fabric, EndpointId endpoint, uint16_t idx)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/tlsr/%x", fabric, endpoint, idx);
    }

    // Number of client certs stored in table for a given endpoint, across all fabrics.
    static StorageKeyName TlsClientCertEndpointCountKey(EndpointId endpoint)
    {
        return StorageKeyName::Formatted("g/tlsc/e/%x", endpoint);
    }

    // Stores information about client certs for the given fabric & endpoint
    static StorageKeyName TlsClientCertFabricDataKey(FabricIndex fabric, EndpointId endpoint)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/tlsc", fabric, endpoint);
    }

    // Stores the client cert payload for the given fabric & endpoint
    static StorageKeyName TlsClientCertEntityKey(FabricIndex fabric, EndpointId endpoint, uint16_t idx)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/tlsc/%x", fabric, endpoint, idx);
    }

    // Stores global data about certificates for the given endpoint, across all fabrics, used by CertificateTableImpl
    // Applications can also create their own implementation extending CertificateTable
    static StorageKeyName TlsEndpointGlobalDataKey(EndpointId endpoint)
    {
        return StorageKeyName::Formatted("g/tlsr/g/%x", endpoint);
    }

    // Number of tls endpoints stored in table for a given endpoint, across all fabrics.
    static StorageKeyName TlsClientEndpointCountKey(EndpointId endpoint)
    {
        return StorageKeyName::Formatted("g/tlse/e/%x", endpoint);
    }

    // Stores information about TLS endpoints for the given fabric & endpoint
    static StorageKeyName TlsClientEndpointFabricDataKey(FabricIndex fabric, EndpointId endpoint)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/tlse", fabric, endpoint);
    }

    // Stores the root cert payload for the given fabric & endpoint
    static StorageKeyName TlsClientEndpointEntityKey(FabricIndex fabric, EndpointId endpoint, uint16_t idx)
    {
        return StorageKeyName::Formatted("f/%x/e/%x/tlse/%x", fabric, endpoint, idx);
    }

    // Stores global data about TLS endpoints, across all fabrics, used by TLS Client Management cluster
    static StorageKeyName TlsClientEndpointGlobalDataKey(EndpointId endpoint)
    {
        return StorageKeyName::Formatted("g/tlse/g/%x", endpoint);
    }
};

} // namespace chip
