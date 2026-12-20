/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
 *    All rights reserved.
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

#include "JFAManagerBase.h"
#include "JFAFabricSelection.h"

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/ConcreteAttributePath.h>
#include <app/server/Server.h>
#include <credentials/CHIPCert.h>
#include <credentials/DeviceAttestationConstructor.h>
#include <credentials/GroupDataProvider.h>

#include "JFACaseSessionProvider.h"

#if CHIP_CONFIG_JFA_HAS_COMMISSIONER_ROLE
#include "JFAPlatform.h"
#endif

#include <controller/CHIPCluster.h>
#include <controller/OperationalCredentialsDelegate.h>
#include <lib/support/StringBuilder.h>
#include <lib/support/logging/CHIPLogging.h>

#include <algorithm>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::Controller;
using namespace chip::Crypto;
using namespace chip::app::Clusters::JointFabricAdministrator;

constexpr uint8_t kJFAvailableShift = 0;
constexpr uint8_t kJFAdminShift     = 1;
constexpr uint8_t kJFAnchorShift    = 2;
constexpr uint8_t kJFDatastoreShift = 3;

// GroupIDs of the default Administrator and Anchor CAT groups. These groups only carry CATs, so the IDs are taken from
// the top of the application range to stay clear of groups that admins add.
constexpr GroupId kAdminCATGroupId  = 0xFEFF;
constexpr GroupId kAnchorCATGroupId = 0xFEFE;

constexpr chip::EndpointId kJointFabricAdminEndpointId = 1;

CHIP_ERROR JFAManagerBase::Init(Server & server)
{
    mServer             = &server;
    mCASESessionManager = server.GetCASESessionManager();

    const FabricInfo * jointFabric = GetJointFabric();
    if (jointFabric != nullptr)
    {
        RestoreJointFabricState(*jointFabric);
        ChipLogProgress(JointFabric, "Restored JF state for fabric index %u from persisted fabric table",
                        static_cast<unsigned>(jointFabric->GetFabricIndex()));
    }

    return CHIP_NO_ERROR;
}

const FabricInfo * JFAManagerBase::GetJointFabric()
{
    for (const auto & fabricInfo : mServer->GetFabricTable())
    {
        CATValues cats;
        if (mServer->GetFabricTable().FetchCATs(fabricInfo.GetFabricIndex(), cats) != CHIP_NO_ERROR)
        {
            continue;
        }
        if (cats.ContainsIdentifier(kAdminCATIdentifier) && cats.ContainsIdentifier(kAnchorCATIdentifier))
        {
            return &fabricInfo;
        }
    }
    return nullptr;
}

void JFAManagerBase::RestoreJointFabricState(const FabricInfo & fabricInfo)
{
    auto & datastore        = Server::GetInstance().GetJointFabricDatastore();
    FabricIndex fabricIndex = fabricInfo.GetFabricIndex();

    (void) app::Clusters::JointFabricAdministrator::Attributes::AdministratorFabricIndex::Set(kJointFabricAdminEndpointId,
                                                                                              fabricIndex);

    jfFabricIndex = fabricIndex;

    // Record the joint fabric index so the datastore can be purged if this fabric is ever removed.
    datastore.SetAnchorFabricIndex(fabricIndex);

    // Set AnchorRootCA
    uint8_t rootCertBuffer[Credentials::kMaxDERCertLength];
    MutableByteSpan rootCertSpan(rootCertBuffer);
    if (mServer->GetFabricTable().FetchRootCert(fabricIndex, rootCertSpan) == CHIP_NO_ERROR)
    {
        if (datastore.SetAnchorRootCA(rootCertSpan) == CHIP_NO_ERROR)
        {
            ChipLogProgress(JointFabric, "Set AnchorRootCA (%u bytes)", static_cast<unsigned>(rootCertSpan.size()));
        }
        else
        {
            ChipLogError(JointFabric, "Failed to set AnchorRootCA");
        }
    }

    // obtain nodeid and use it to set anchornodeid
    NodeId nodeId = fabricInfo.GetNodeId();
    if (nodeId != kUndefinedNodeId)
    {
        if (datastore.SetAnchorNodeId(nodeId) == CHIP_NO_ERROR)
        {
            ChipLogProgress(JointFabric, "Set AnchorNodeId to 0x" ChipLogFormatX64, ChipLogValueX64(nodeId));
        }
        else
        {
            ChipLogError(JointFabric, "Failed to set AnchorNodeId to 0x" ChipLogFormatX64, ChipLogValueX64(nodeId));
        }
    }

    // obtain vendorid and use it to set anchorvendorid
    VendorId vendorId = fabricInfo.GetVendorId();
    if (vendorId != VendorId::NotSpecified)
    {
        if (datastore.SetAnchorVendorId(vendorId) == CHIP_NO_ERROR)
        {
            ChipLogProgress(JointFabric, "Set AnchorVendorId to %d", vendorId);
        }
        else
        {
            ChipLogError(JointFabric, "Failed to set AnchorVendorId to %d", vendorId);
        }
    }

    if (vendorId != VendorId::NotSpecified && nodeId != kUndefinedNodeId)
    {
        StringBuilder<32> friendlyNameBuilder;
        friendlyNameBuilder.AddFormat("jfa-0x%04X-0x" ChipLogFormatX64, to_underlying(vendorId), ChipLogValueX64(nodeId));
        CharSpan friendlyName = CharSpan::fromCharString(friendlyNameBuilder.c_str());

        if (datastore.SetFriendlyName(friendlyName) == CHIP_NO_ERROR)
        {
            ChipLogProgress(JointFabric, "Set FriendlyName to %.*s", static_cast<int>(friendlyName.size()), friendlyName.data());
        }
        else
        {
            ChipLogError(JointFabric, "Failed to set FriendlyName to %.*s", static_cast<int>(friendlyName.size()),
                         friendlyName.data());
        }
    }

#if CHIP_CONFIG_JFA_HAS_COMMISSIONER_ROLE
    if (!mCommissionerInitialized)
    {
        CHIP_ERROR err = JFAInitCommissioner(fabricInfo.GetFabricId(), fabricIndex);
        if (err == CHIP_NO_ERROR)
        {
            mCommissionerInitialized = true;
            ChipLogProgress(JointFabric, "Commissioner mode initialized on commissioned fabric index %u",
                            static_cast<unsigned>(fabricIndex));
        }
        else
        {
            ChipLogError(JointFabric, "Failed to initialize commissioner mode: %" CHIP_ERROR_FORMAT, err.Format());
        }
    }
#endif // CHIP_CONFIG_JFA_HAS_COMMISSIONER_ROLE

    // GroupList and NodeKeySetList aren't persisted, so their default entries are added again after a reboot.
    AddDefaultDatastoreEntries(fabricInfo);
}

void JFAManagerBase::RemovePendingNodeOnFailure(OnConnectedAction action, NodeId nodeId)
{
    // Only the standard commissioning flow adds a Pending node in FinalizeCommissioning, and only
    // for a device on the local fabric.
    if (action == kStandardCommissioningComplete && mNewNodeAddedLocally)
    {
        mNewNodeAddedLocally = false;
        LogErrorOnFailure(Server::GetInstance().GetJointFabricDatastore().RemoveNode(nodeId));
    }
}

CHIP_ERROR JFAManagerBase::GetJointFabricMode(uint8_t & jointFabricMode)
{
    jointFabricMode = ((IsDeviceCommissioned() ? 0 : 1) << kJFAvailableShift) |
        (IsDeviceCommissioned() ? (IsDeviceJFAdmin() ? (1 << kJFAdminShift) : 0) : 0) |
        (IsDeviceCommissioned() ? (IsDeviceJFAnchor() ? (1 << kJFAnchorShift) : 0) : 0) |
        (IsDeviceCommissioned() ? (1 << kJFDatastoreShift) : 0);
    return CHIP_NO_ERROR;
}

CHIP_ERROR JFAManagerBase::FinalizeCommissioning(NodeId nodeId, bool isJCM, P256PublicKey & trustedIcacPublicKeyB,
                                                 uint16_t endpointId, CompressedFabricId commissionedCompressedFabricId)
{
    if (jfFabricIndex == kUndefinedFabricId)
    {
        return CHIP_ERROR_INCORRECT_STATE;
    }
    // ConnectToNode returns without calling back for an undefined node, which would never end the
    // finalization flow. Reject it here so the caller releases the reservation.
    VerifyOrReturnError(nodeId != kUndefinedNodeId, CHIP_ERROR_INVALID_ARGUMENT);

    ChipLogProgress(JointFabric, "FinalizeCommissioning for NodeID: 0x" ChipLogFormatX64 ", isJCM = %d, peerEndpointId = %d",
                    ChipLogValueX64(nodeId), isJCM, endpointId);

    peerAdminJFAdminClusterEndpointId = endpointId;
    peerAdminICACPubKey               = trustedIcacPublicKeyB;

    // Select the fabric index on which to reach the just-commissioned device.
    //
    // Before node migration, JFA-B anchors its own fabric and devices are commissioned into it,
    // so the local jfFabricIndex is correct.
    //
    // After JFA-B/JFC-B have been onboarded into the Joint Fabric and node migration has finished,
    // JFC-B commissions new devices into Fabric A (the joint fabric) using the JF materials. The
    // device's operational identity then lives on Fabric A, so JFA-B must finalize over its own
    // Fabric-A fabric index (mPeerJFAFabricIndex, the fabric on which JFA-A invoked
    // AnnounceJointFabricAdministrator), not its locally-anchored jfFabricIndex. Using the wrong
    // fabric index derives the wrong compressed fabric id and mDNS resolution of the device times out.
    //
    // mPeerJFAFabricIndex alone is not sufficient: it is recorded when JFA-A invokes
    // AnnounceJointFabricAdministrator, which happens before the ICAC exchange installs the Fabric-A
    // JF materials on JFC-B. A device commissioned in that window still lives on the local fabric,
    // so only switch to Fabric A once the JF materials are actually active.
    //
    // The only authoritative source is the fabric JFC reports in the ownership transfer: it is
    // recorded when the device's NOC is issued, so it stays correct even if the JF materials became
    // active (or were cleared) between the device's NOC issuance and this finalization. No JFA-B
    // state is used to guess the fabric (it does not survive a JFA-B restart and can disagree with
    // JFC-B if the JF materials acknowledgment is lost), so a transfer that omits it is rejected.
    JointFabric::FinalizeFabricSelectionInput selection;
    selection.reportedCompressedFabricId = commissionedCompressedFabricId;
    selection.reportedFabricIndex        = (commissionedCompressedFabricId != kUndefinedCompressedFabricId)
               ? FindFabricIndexByCompressedFabricId(commissionedCompressedFabricId)
               : kUndefinedFabricIndex;

    FabricIndex finalizeFabricIndex = kUndefinedFabricIndex;
    CHIP_ERROR selectErr            = JointFabric::SelectFinalizeFabricIndex(selection, finalizeFabricIndex);
    if (selectErr != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric,
                     "FinalizeCommissioning: cannot determine fabric of node 0x" ChipLogFormatX64
                     " (reported cfid 0x" ChipLogFormatX64 "): %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(nodeId), ChipLogValueX64(commissionedCompressedFabricId), selectErr.Format());
        return selectErr;
    }
    ChipLogProgress(JointFabric, "FinalizeCommissioning: finalizing node on fabric index %u",
                    static_cast<unsigned>(finalizeFabricIndex));

    ScopedNodeId scopedNodeId = ScopedNodeId(nodeId, finalizeFabricIndex);

    // Remember the node just commissioned so that, once CommissioningComplete succeeds, it can be
    // registered in the anchor JFA-A's authoritative JointFabricDatastore NodeList when this JFA-B
    // is operating inside the Joint Fabric (post node-migration).
    mNewNodeId          = nodeId;
    mNewNodeFabricIndex = finalizeFabricIndex;

    // Devices on the local fabric are added to the local Datastore as Pending before commissioning
    // completes. OnCommissioningCompleteResponse refreshes them, and each failure path removes them.
    // A device commissioned into Fabric A (the joint fabric) is registered in the anchor JFA-A
    // datastore instead, and its node id may also be used by a local Fabric-B node.
    mNewNodeAddedLocally = false;
    if (!isJCM && finalizeFabricIndex == jfFabricIndex)
    {
        auto & datastore = Server::GetInstance().GetJointFabricDatastore();

        StringBuilder<32> friendlyName;
        friendlyName.AddFormat("node-0x" ChipLogFormatX64, ChipLogValueX64(nodeId));

        GenericDatastoreNodeInformationEntry existing;
        CHIP_ERROR err = datastore.GetNodeEntry(nodeId, existing);
        if (err == CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "Node 0x" ChipLogFormatX64 " is already in the Datastore with state %u",
                         ChipLogValueX64(nodeId), to_underlying(existing.commissioningStatusEntry.state));
            return CHIP_ERROR_INCORRECT_STATE;
        }
        VerifyOrReturnError(err == CHIP_ERROR_NOT_FOUND, err);
        ReturnErrorOnFailure(datastore.AddPendingNode(nodeId, CharSpan::fromCharString(friendlyName.c_str())));
        mNewNodeAddedLocally = true;
    }

    ConnectToNode(scopedNodeId, isJCM ? kJCMCommissioning : kStandardCommissioningComplete);

    return CHIP_NO_ERROR;
}

FabricIndex JFAManagerBase::FindFabricIndexByCompressedFabricId(CompressedFabricId compressedFabricId) const
{
    VerifyOrReturnValue(mServer != nullptr, kUndefinedFabricIndex);
    for (const auto & fb : mServer->GetFabricTable())
    {
        if (fb.GetCompressedFabricId() == compressedFabricId)
        {
            return fb.GetFabricIndex();
        }
    }
    return kUndefinedFabricIndex;
}

void JFAManagerBase::SetJFARpc(JFARpc & aJFARpc)
{
    mJFARpc = &aJFARpc;
}

bool JFAManagerBase::TryBeginFinalization()
{
    if (mFinalizationInProgress)
    {
        return false;
    }
    mFinalizationInProgress = true;
    return true;
}

void JFAManagerBase::EndFinalization()
{
    mFinalizationInProgress = false;
    if (mMigrationPending)
    {
        // Start it from the event loop, not from inside the callback that ended the old flow. The
        // pending flag is cleared only when the deferred start runs, so a scheduling failure does
        // not lose the request.
        CHIP_ERROR err = DeviceLayer::SystemLayer().ScheduleLambda([this] { RunPendingMigration(); });
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric,
                         "EndFinalization: cannot schedule the pending migration: %" CHIP_ERROR_FORMAT ", retrying in %u s",
                         err.Format(), static_cast<unsigned>(kMigrationPendingRetryInterval.count()));
            err = DeviceLayer::SystemLayer().StartTimer(kMigrationPendingRetryInterval, OnMigrationPendingRetryTimer, this);
            if (err != CHIP_NO_ERROR)
            {
                // The flag stays set, so the next EndFinalization tries again.
                ChipLogError(JointFabric, "EndFinalization: cannot start the migration retry timer: %" CHIP_ERROR_FORMAT,
                             err.Format());
            }
        }
    }
}

void JFAManagerBase::RunPendingMigration()
{
    // Several deferred starts may have been queued for one request; only the first one runs it.
    VerifyOrReturn(mMigrationPending);
    mMigrationPending = false;
    StartDeviceMigration();
}

void JFAManagerBase::OnMigrationPendingRetryTimer(System::Layer * layer, void * appState)
{
    auto * self = static_cast<JFAManagerBase *>(appState);
    VerifyOrReturn(self != nullptr);
    self->RunPendingMigration();
}

void JFAManagerBase::AbortFinalization()
{
    ReleaseSession();
    EndFinalization();
}

JFARpc * JFAManagerBase::GetJFARpc()
{
    return mJFARpc;
}

void JFAManagerBase::HandleCommissioningCompleteEvent(FabricIndex fabricIndex)
{
    // Migrate every Fabric-B device from the local datastore NodeList into Fabric A only when this
    // device (JFA-B) just completed JCM: CommissioningComplete came from the peer JFA-A on the
    // joint fabric after AddICAC installed the JF materials. Commissioning onto any other fabric,
    // or a later CommissioningComplete for the same JCM, does not start it again.
    if (GetPeerJFANodeId() != kUndefinedNodeId && fabricIndex == mPeerJFAFabricIndex && mJFMaterialsActive &&
        !mMigrationStartedForJCM)
    {
        ChipLogProgress(JointFabric, "HandleCommissioningCompleteEvent: JCM done, starting device migration to Fabric A");
        mMigrationStartedForJCM = true;
        StartDeviceMigration();
    }

    VerifyOrReturn(jfFabricIndex == kUndefinedFabricIndex);

    const FabricInfo * jointFabric = GetJointFabric();
    VerifyOrReturn(jointFabric != nullptr);

    RestoreJointFabricState(*jointFabric);

    ChipLogProgress(JointFabric, "Joint Fabric Administrator commissioned on fabric index %u",
                    static_cast<unsigned>(jointFabric->GetFabricIndex()));
}

void JFAManagerBase::AddDefaultDatastoreEntries(const FabricInfo & fabricInfo)
{
    auto & datastore        = Server::GetInstance().GetJointFabricDatastore();
    NodeId nodeId           = fabricInfo.GetNodeId();
    VendorId vendorId       = fabricInfo.GetVendorId();
    FabricIndex fabricIndex = fabricInfo.GetFabricIndex();

    // The anchor's AdminList entry is added only once the initial Status is saved: the restore sets the Status only while
    // that entry is missing.
    bool statusSaved = true;
    if (!datastore.IsAdminEntryPresent(nodeId))
    {
        CHIP_ERROR statusErr = datastore.SetStatus(Clusters::JointFabricDatastore::DatastoreStateEnum::kPending,
                                                   static_cast<uint32_t>(System::SystemClock().GetMonotonicTimestamp().count()), 0);
        LogErrorOnFailure(statusErr);
        statusSaved = (statusErr == CHIP_NO_ERROR);
    }

    // Add the GroupKeySet entry (GroupKeySetID=0 is the IPK per spec 11.24.6.5).
    Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type defaultGroupKeySetEntry{ 0 };

    // Fetch the real Fabric-A IPK from the GroupDataProvider and store it in epochKey0 so the
    // datastore entry carries the actual key material.
    Credentials::GroupDataProvider * gdp = Server::GetInstance().GetGroupDataProvider();
    if (gdp != nullptr && !datastore.IsGroupKeySetEntryPresent(0))
    {
        Credentials::GroupDataProvider::KeySet ipkKeyset;
        CHIP_ERROR ipkErr = gdp->GetIpkKeySet(fabricIndex, ipkKeyset);
        if (ipkErr == CHIP_NO_ERROR && ipkKeyset.num_keys_used > 0)
        {
            static_assert(sizeof(ipkKeyset.epoch_keys[0].key) == CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES,
                          "IPK epoch key size mismatch");
            memcpy(mIPKBuf, ipkKeyset.epoch_keys[0].key, CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES);
            mIPKLen = CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES;

            defaultGroupKeySetEntry.epochKey0.SetNonNull(ByteSpan(mIPKBuf, mIPKLen));
            defaultGroupKeySetEntry.epochStartTime0.SetNonNull(ipkKeyset.epoch_keys[0].start_time);

            ChipLogProgress(JointFabric, "AddDefaultDatastoreEntries: fetched IPK (%u bytes) for GroupKeySet 0",
                            static_cast<unsigned>(mIPKLen));
        }
        else
        {
            ChipLogError(JointFabric, "AddDefaultDatastoreEntries: GetIpkKeySet failed: %" CHIP_ERROR_FORMAT, ipkErr.Format());
        }
    }

    // Without the IPK, key set 0 is left out, so that a later start adds it instead of keeping a null key.
    if (!datastore.IsGroupKeySetEntryPresent(0) && !defaultGroupKeySetEntry.epochKey0.IsNull())
    {
        LogErrorOnFailure(datastore.AddGroupKeySetEntry(defaultGroupKeySetEntry));
    }

    const auto & nodeKeySets = datastore.GetNodeKeySetList();
    if (std::none_of(nodeKeySets.begin(), nodeKeySets.end(),
                     [nodeId](const auto & entry) { return entry.nodeID == nodeId && entry.groupKeySetID == 0; }))
    {
        LogErrorOnFailure(datastore.ForceAddNodeKeySetEntry(0, nodeId));
    }

    // JCM issues NOCs with the CAT versions in GroupList, so the groups take the versions in the anchor's own NOC.
    // ForceAddGroup bypasses the CAT restrictions, because the JFA default groups use the Admin and Anchor CATs.
    // Each default entry is added only if it is missing, so that a restart adds back the ones that aren't stored.
    CATValues nocCats;
    if (CHIP_ERROR catsErr = mServer->GetFabricTable().FetchCATs(fabricInfo.GetFabricIndex(), nocCats); catsErr != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "AddDefaultDatastoreEntries: FetchCATs failed: %" CHIP_ERROR_FORMAT, catsErr.Format());
        return;
    }
    const auto & groups = datastore.GetGroupEntries();
    auto addCatGroup    = [&](GroupId groupId, CharSpan friendlyName, uint16_t catIdentifier) {
        if (std::any_of(groups.begin(), groups.end(), [groupId](const auto & group) { return group.groupID == groupId; }))
        {
            return;
        }
        for (CASEAuthTag cat : nocCats.values)
        {
            if (cat != kUndefinedCAT && GetCASEAuthTagIdentifier(cat) == catIdentifier)
            {
                Clusters::JointFabricDatastore::Commands::AddGroup::DecodableType group;
                group.groupID      = groupId;
                group.friendlyName = friendlyName;
                group.groupKeySetID.SetNull();
                group.groupCAT.SetNonNull(catIdentifier);
                group.groupCATVersion.SetNonNull(GetCASEAuthTagVersion(cat));
                group.groupPermission = Clusters::JointFabricDatastore::DatastoreAccessControlEntryPrivilegeEnum::kAdminister;
                LogErrorOnFailure(datastore.ForceAddGroup(group));
                return;
            }
        }
        ChipLogError(JointFabric, "AddDefaultDatastoreEntries: NOC has no CAT 0x%04X", catIdentifier);
    };
    addCatGroup(kAdminCATGroupId, "Default JFA Group Admin"_span, kAdminCATIdentifier);
    addCatGroup(kAnchorCATGroupId, "Default JFA Group Anchor"_span, kAnchorCATIdentifier);

    VerifyOrReturn(statusSaved && !datastore.IsAdminEntryPresent(nodeId));

    // Other administrators need the anchor's ICAC to cross-sign theirs.
    uint8_t icacBuffer[Credentials::kMaxDERCertLength];
    MutableByteSpan icac(icacBuffer);
    if (CHIP_ERROR icacErr = mServer->GetFabricTable().FetchICACert(fabricInfo.GetFabricIndex(), icac); icacErr != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "AddDefaultDatastoreEntries: FetchICACert failed: %" CHIP_ERROR_FORMAT, icacErr.Format());
        return;
    }

    Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type newAdmin;
    newAdmin.nodeID       = nodeId;
    newAdmin.friendlyName = "Default JFA Admin"_span;
    newAdmin.vendorID     = vendorId;
    newAdmin.icac         = icac;

    LogErrorOnFailure(datastore.AddAdmin(newAdmin));
}

bool JFAManagerBase::IsDeviceJFAdmin()
{
    if (jfFabricIndex == kUndefinedFabricId)
    {
        return false;
    }

    CATValues cats;

    if (mServer->GetFabricTable().FetchCATs(jfFabricIndex, cats) == CHIP_NO_ERROR)
    {
        if (cats.ContainsIdentifier(kAdminCATIdentifier))
        {
            return true;
        }
    }

    return false;
}

bool JFAManagerBase::IsDeviceJFAnchor()
{
    if (jfFabricIndex == kUndefinedFabricId)
    {
        return false;
    }

    CATValues cats;

    if (mServer->GetFabricTable().FetchCATs(jfFabricIndex, cats) == CHIP_NO_ERROR)
    {
        if (cats.ContainsIdentifier(kAnchorCATIdentifier))
        {
            return true;
        }
    }

    return false;
}

void JFAManagerBase::ReleaseSession()
{
    auto optionalSessionHandle = mSessionHolder.Get();

    if (optionalSessionHandle.HasValue())
    {
        if (optionalSessionHandle.Value()->IsActiveSession())
        {
            optionalSessionHandle.Value()->AsSecureSession()->MarkAsDefunct();
        }
    }
    mSessionHolder.Release();
}

void JFAManagerBase::ConnectToNode(ScopedNodeId scopedNodeId, OnConnectedAction onConnectedAction)
{
    VerifyOrDie(mServer != nullptr);

    if ((scopedNodeId.GetFabricIndex() == kUndefinedFabricIndex) || (scopedNodeId.GetNodeId() == kUndefinedNodeId))
    {
        ChipLogError(JointFabric, "Invalid node location!");
        return;
    }

    // Set the action to take once connection is successfully established
    mNodeId            = scopedNodeId.GetNodeId();
    mOnConnectedAction = onConnectedAction;

    ChipLogDetail(JointFabric, "Establishing session to node ID 0x" ChipLogFormatX64 " on fabric index %d",
                  ChipLogValueX64(scopedNodeId.GetNodeId()), scopedNodeId.GetFabricIndex());

    mCASESessionManager->FindOrEstablishSession(scopedNodeId, &mOnConnectedCallback, &mOnConnectionFailureCallback);
}

void JFAManagerBase::OnConnected(void * context, Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);

    VerifyOrDie(jfaManager != nullptr);
    jfaManager->mSessionHolder.Grab(sessionHandle);
    jfaManager->mExchangeMgr = &exchangeMgr;

    ChipLogProgress(JointFabric, "Established CASE");

    switch (jfaManager->mOnConnectedAction)
    {
    case kStandardCommissioningComplete: {
        CHIP_ERROR err = jfaManager->SendCommissioningComplete();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "Failed to send CommissioningComplete: %" CHIP_ERROR_FORMAT, err.Format());
            jfaManager->RemovePendingNodeOnFailure(kStandardCommissioningComplete, jfaManager->mNodeId);
            jfaManager->AbortFinalization();
        }
        break;
    }
    case kJCMCommissioning: {
        if (jfaManager->AnnounceJointFabricAdministrator() != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "AnnounceJointFabricAdministrator could not be sent");
            jfaManager->AbortFinalization();
        }
        break;
    }
    case kDeviceMigration: {
        // Session established to a Fabric-B device; begin the AddNOC migration flow by arming
        // the fail-safe on the device.
        jfaManager->HandleMigrationStepResult(jfaManager->SendArmFailSafe(), "SendArmFailSafe");
        break;
    }
    case kDatastoreAddPendingNode: {
        // Session established to the peer JFA-A; register the migrating device as pending in
        // JFA-A's datastore before connecting to the device itself.
        jfaManager->HandleMigrationStepResult(jfaManager->SendDatastoreAddPendingNode(), "SendDatastoreAddPendingNode");
        break;
    }
    case kMigrationCommissioningComplete: {
        // Reconnected to the migrated device on the newly installed Fabric A; send
        // CommissioningComplete over this Fabric-A CASE session to finalize the migration.
        jfaManager->HandleMigrationStepResult(jfaManager->SendMigrationCommissioningComplete(),
                                              "SendMigrationCommissioningComplete");
        break;
    }
    case kReadAdminCAT: {
        // Connected to the peer JFA-A at the start of migration; read the fabric-wide
        // Administrator CAT from JFA-A's GroupList once, before migrating any device.
        CHIP_ERROR err = jfaManager->ReadPeerGroupList();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "kReadAdminCAT: ReadPeerGroupList failed: %" CHIP_ERROR_FORMAT, err.Format());
            jfaManager->AbortFinalization();
        }
        break;
    }
    case kMigrationRefreshNode: {
        // Session established to the peer JFA-A after the migrated device accepted
        // CommissioningComplete on Fabric A; commit the pending node in JFA-A's datastore.
        CHIP_ERROR err = jfaManager->SendMigrationRefreshNode();
        if (err != CHIP_NO_ERROR)
        {
            jfaManager->HandleMigrationRefreshNodeFailure(err);
        }
        break;
    }
    case kMigrationVerifyCommit: {
        // Session established to the peer JFA-A to check whether the migrated node is Committed.
        CHIP_ERROR err = jfaManager->ReadMigrationNodeList();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "kMigrationVerifyCommit: NodeList read failed: %" CHIP_ERROR_FORMAT, err.Format());
            jfaManager->ScheduleMigrationCommitPoll();
        }
        break;
    }
    case kMigrationRemovePendingNode: {
        // Session established to the peer JFA-A to remove the Pending entry of a failed migration.
        CHIP_ERROR err = jfaManager->SendMigrationRemovePendingNode();
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "SendMigrationRemovePendingNode failed: %" CHIP_ERROR_FORMAT, err.Format());
            jfaManager->CompleteCurrentMigration(jfaManager->mMigrationRemoveErr);
        }
        break;
    }
    case kRegisterNewNodeInJFADatastore: {
        // Session established to the peer JFA-A (the anchor) after this JFA-B commissioned a new
        // device into Fabric A. Register the new node in JFA-A's authoritative datastore NodeList
        // via AddPendingNode, then RefreshNode to commit it.
        CHIP_ERROR err = jfaManager->SendRegisterNewNodeAddPendingNode();
        if (err != CHIP_NO_ERROR)
        {
            // InvokeCommand did not send the request, so no response or failure callback will
            // run. Release the session here so the next flow can connect.
            ChipLogError(JointFabric,
                         "SendRegisterNewNodeAddPendingNode failed for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                         ChipLogValueX64(jfaManager->mNewNodeId), err.Format());
            jfaManager->AbortFinalization();
        }
        break;
    }

    default:
        // Subclass-defined action; let the platform-specific manager handle it.
        jfaManager->DispatchExtendedConnectedAction(jfaManager->mOnConnectedAction);
        break;
    }
}

void JFAManagerBase::OnConnectionFailure(void * context, const ScopedNodeId & peerId, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "Failed to establish connection to 0x" ChipLogFormatX64 " on fabric index %d",
                 ChipLogValueX64(peerId.GetNodeId()), peerId.GetFabricIndex());

    // Only removes the local Pending entry added for a standard commissioning.
    jfaManager->RemovePendingNodeOnFailure(jfaManager->mOnConnectedAction, peerId.GetNodeId());

    // A failed connection during device migration (the initial AddNOC connection or the
    // CommissioningComplete reconnect on Fabric A) must not stall the migration on the unreachable
    // device. FinishCurrentMigration releases the session and advances to the next device. Other
    // actions keep the release-only behavior.
    if (jfaManager->mOnConnectedAction == kMigrationVerifyCommit)
    {
        // JFA-A temporarily unreachable while checking the commit; poll again (bounded).
        jfaManager->ScheduleMigrationCommitPoll();
        return;
    }
    if (jfaManager->mOnConnectedAction == kMigrationRefreshNode)
    {
        // The device already holds its Fabric-A credentials; retry only the JFA-A datastore commit.
        jfaManager->HandleMigrationRefreshNodeFailure(error);
        return;
    }
    if (jfaManager->mOnConnectedAction == kMigrationRemovePendingNode)
    {
        // Best effort: JFA-A unreachable, the Pending entry stays. Finish with the original error.
        jfaManager->CompleteCurrentMigration(jfaManager->mMigrationRemoveErr);
        return;
    }
    if (jfaManager->mOnConnectedAction == kDeviceMigration || jfaManager->mOnConnectedAction == kMigrationCommissioningComplete ||
        jfaManager->mOnConnectedAction == kDatastoreAddPendingNode)
    {
        jfaManager->FinishCurrentMigration(error);
        return;
    }
    if (jfaManager->mOnConnectedAction == kStandardCommissioningComplete || jfaManager->mOnConnectedAction == kJCMCommissioning ||
        jfaManager->mOnConnectedAction == kRegisterNewNodeInJFADatastore || jfaManager->mOnConnectedAction == kReadAdminCAT)
    {
        jfaManager->AbortFinalization();
        return;
    }

    jfaManager->ReleaseSession();
}

CHIP_ERROR JFAManagerBase::AnnounceJointFabricAdministrator()
{
    Commands::AnnounceJointFabricAdministrator::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    ChipLogProgress(JointFabric, "AnnounceJointFabricAdministrator: invoke cluster command.");
    request.endpointID = kJointFabricAdminEndpointId;

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), peerAdminJFAdminClusterEndpointId);
    return cluster.InvokeCommand(request, this, OnAnnounceJointFabricAdministratorResponse,
                                 OnAnnounceJointFabricAdministratorFailure);
}

void JFAManagerBase::OnAnnounceJointFabricAdministratorResponse(void * context, const chip::app::DataModel::NullObjectType & data)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);

    ChipLogProgress(JointFabric, "OnAnnounceJointFabricAdministratorResponse");

    /* TODO: https://github.com/project-chip/connectedhomeip/issues/38202 */
    if (jfaManagerCore->SendICACSRRequest() != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnAnnounceJointFabricAdministratorResponse: ICACCSRRequest could not be sent");
        jfaManagerCore->AbortFinalization();
    }
}

void JFAManagerBase::OnAnnounceJointFabricAdministratorFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    jfaManagerCore->AbortFinalization();

    ChipLogError(JointFabric, "OnAnnounceJointFabricAdministratorFailure: %s\n", chip::ErrorStr(error));
}

CHIP_ERROR JFAManagerBase::SendICACSRRequest()
{
    Commands::ICACCSRRequest::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    ChipLogProgress(JointFabric, "SendICACSRRequest: invoke cluster command.");

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), peerAdminJFAdminClusterEndpointId);
    return cluster.InvokeCommand(request, this, OnSendICACSRRequestResponse, OnSendICACSRRequestFailure);
}

void JFAManagerBase::OnSendICACSRRequestResponse(void * context, const Commands::ICACCSRResponse::DecodableType & icaccsr)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    P256PublicKey pubKey;

    ChipLogProgress(JointFabric, "OnSendICACSRRequestResponse");

    // Every early exit below ends this JCM attempt: no AddICAC is sent, so no AddICAC callback
    // will ever run to release the session. Release it here so the attempt does not stall.
    if (!icaccsr.icaccsr.HasValue())
    {
        ChipLogError(JointFabric, "OnSendICACSRRequestResponse: missing ICAC CSR");
        jfaManagerCore->AbortFinalization();
        return;
    }

    ByteSpan csrSpan = icaccsr.icaccsr.Value();

    if (CHIP_NO_ERROR != VerifyCertificateSigningRequest(csrSpan.data(), csrSpan.size(), pubKey))
    {
        ChipLogError(JointFabric, "OnSendICACSRRequestResponse: CSR verification failed");
        jfaManagerCore->AbortFinalization();
        return;
    }

    if (!jfaManagerCore->peerAdminICACPubKey.Matches(pubKey))
    {
        ChipLogError(JointFabric, "OnSendICACSRRequestResponse: CSR public key mismatch");
        jfaManagerCore->AbortFinalization();
        return;
    }

    // Save the commissionee CSR for cross-signing.
    if (csrSpan.size() > sizeof(jfaManagerCore->mPendingICACSRBuf))
    {
        ChipLogError(JointFabric, "OnSendICACSRRequestResponse: CSR too large (%u bytes)", static_cast<unsigned>(csrSpan.size()));
        jfaManagerCore->AbortFinalization();
        return;
    }
    memcpy(jfaManagerCore->mPendingICACSRBuf, csrSpan.data(), csrSpan.size());
    jfaManagerCore->mPendingICACSRLen = csrSpan.size();

    ChipLogProgress(JointFabric, "OnSendICACSRRequestResponse: validated ICAC CSR, requesting cross-signing");

    // On success CrossSignICAC has issued AddICAC, and OnSendAddICACResponse / OnSendAddICACFailure
    // continue or terminate the flow. On failure (e.g. JFARpc unavailable, cross-signing RPC timeout,
    // or AddICAC could not be sent) no AddICAC callback will run, so terminate the attempt here.
    CHIP_ERROR err = jfaManagerCore->CrossSignICAC();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnSendICACSRRequestResponse: cross-signing failed, aborting JCM: %" CHIP_ERROR_FORMAT,
                     err.Format());
        jfaManagerCore->mPendingICACSRLen   = 0;
        jfaManagerCore->mCrossSignedICACLen = 0;
        jfaManagerCore->AbortFinalization();
    }
}

CHIP_ERROR JFAManagerBase::CrossSignICAC()
{
    JFARpc * jfaRpc = GetJFARpc();
    VerifyOrReturnError(jfaRpc != nullptr, CHIP_ERROR_UNINITIALIZED);
    VerifyOrReturnError(mPendingICACSRLen > 0, CHIP_ERROR_INCORRECT_STATE);

    // Obtain the anchor fabric ID from the fabric table so the JFC can bind
    // the ICAC to the correct anchor fabric.
    FabricId anchorFabricId = kUndefinedFabricId;
    for (const auto & fb : mServer->GetFabricTable())
    {
        if (fb.GetFabricIndex() == jfFabricIndex)
        {
            anchorFabricId = fb.GetFabricId();
            break;
        }
    }
    VerifyOrReturnError(anchorFabricId != kUndefinedFabricId, CHIP_ERROR_INCORRECT_STATE);

    MutableByteSpan icacSpan(mCrossSignedICACBuf, sizeof(mCrossSignedICACBuf));
    ByteSpan csrSpan(mPendingICACSRBuf, mPendingICACSRLen);

    CHIP_ERROR err = jfaRpc->GetCrossSignedICAC(anchorFabricId, csrSpan, icacSpan);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "CrossSignICAC: GetCrossSignedICAC failed: %s", chip::ErrorStr(err));
        return err;
    }

    mCrossSignedICACLen = icacSpan.size();
    ChipLogProgress(JointFabric, "CrossSignICAC: received cross-signed ICAC (%u bytes)",
                    static_cast<unsigned>(mCrossSignedICACLen));

    return SendAddICAC();
}

CHIP_ERROR JFAManagerBase::SendAddICAC()
{
    Commands::AddICAC::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    VerifyOrReturnError(mCrossSignedICACLen > 0, CHIP_ERROR_INCORRECT_STATE);

    request.ICACValue = ByteSpan(mCrossSignedICACBuf, mCrossSignedICACLen);

    ChipLogProgress(JointFabric, "SendAddICAC: invoke cluster command (%u bytes)", static_cast<unsigned>(mCrossSignedICACLen));

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), peerAdminJFAdminClusterEndpointId);
    return cluster.InvokeCommand(request, this, OnSendAddICACResponse, OnSendAddICACFailure);
}

void JFAManagerBase::OnSendAddICACResponse(void * context, const Commands::ICACResponse::DecodableType & response)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);

    ChipLogProgress(JointFabric, "OnSendAddICACResponse: statusCode=%u", to_underlying(response.statusCode));

    if (response.statusCode != chip::app::Clusters::JointFabricAdministrator::ICACResponseStatusEnum::kOk)
    {
        ChipLogError(JointFabric, "OnSendAddICACResponse: commissionee rejected ICAC (statusCode=%u)",
                     to_underlying(response.statusCode));
        jfaManagerCore->AbortFinalization();
        return;
    }

    ChipLogProgress(JointFabric, "OnSendAddICACResponse: ICAC accepted, proceeding to CommissioningComplete");

    if (jfaManagerCore->SendCommissioningComplete() != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnSendAddICACResponse: CommissioningComplete could not be sent");
        jfaManagerCore->AbortFinalization();
    }
}

void JFAManagerBase::OnSendAddICACFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    jfaManagerCore->AbortFinalization();

    ChipLogError(JointFabric, "OnSendAddICACFailure: %s\n", chip::ErrorStr(error));
}

void JFAManagerBase::OnSendICACSRRequestFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    jfaManagerCore->AbortFinalization();

    ChipLogError(JointFabric, "OnSendICACSRRequestFailure: %s\n", chip::ErrorStr(error));
}

CHIP_ERROR JFAManagerBase::SendCommissioningComplete()
{
    GeneralCommissioning::Commands::CommissioningComplete::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    ChipLogProgress(JointFabric, "SendCommissioningComplete: invoke cluster command.");
    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kRootEndpointId);
    return cluster.InvokeCommand(request, this, OnCommissioningCompleteResponse, OnCommissioningCompleteFailure);
}

void JFAManagerBase::OnCommissioningCompleteResponse(
    void * context, const GeneralCommissioning::Commands::CommissioningCompleteResponse::DecodableType & data)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnCommissioningCompleteResponse, Code=%u", to_underlying(data.errorCode));

    if (data.errorCode != GeneralCommissioning::CommissioningErrorEnum::kOk)
    {
        ChipLogProgress(JointFabric, "Commssioning Failed (nodeId=%ld, isJCM = %d), Code=%u", jfaManager->mNodeId,
                        jfaManager->mOnConnectedAction == kJCMCommissioning, to_underlying(data.errorCode));
        jfaManager->RemovePendingNodeOnFailure(jfaManager->mOnConnectedAction, jfaManager->mNodeId);
    }
    else
    {
        switch (jfaManager->mOnConnectedAction)
        {
        case kStandardCommissioningComplete: {
            ChipLogProgress(JointFabric, "Standard Commissioning (nodeId=%ld) success", jfaManager->mNodeId);
            // Let subclasses react to a successfully onboarded commissionee; default implementation is a no-op.
            jfaManager->OnCommissioneeOnboarded(ScopedNodeId(jfaManager->mNodeId, jfaManager->mNewNodeFabricIndex));

            // Release the commissioning session before RefreshNode, which opens its own sessions to the node.
            jfaManager->ReleaseSession();
            if (jfaManager->mNewNodeAddedLocally)
            {
                jfaManager->mNewNodeAddedLocally = false;
                CHIP_ERROR refreshErr            = Server::GetInstance().GetJointFabricDatastore().RefreshNode(jfaManager->mNodeId);
                if (refreshErr == CHIP_NO_ERROR)
                {
                    ChipLogProgress(JointFabric,
                                    "OnCommissioningCompleteResponse: node 0x" ChipLogFormatX64 " committed in NodeList",
                                    ChipLogValueX64(jfaManager->mNodeId));
                }
                else
                {
                    ChipLogError(JointFabric, "OnCommissioningCompleteResponse: RefreshNode failed: %" CHIP_ERROR_FORMAT,
                                 refreshErr.Format());
                }
            }
            // If this JFA-B is operating inside the Joint Fabric (post node-migration), the device
            // was commissioned into Fabric A, so it must also be registered in the anchor JFA-A's
            // authoritative datastore NodeList, not only in this JFA-B's local datastore. Release
            // the device session and connect to the peer JFA-A to run the AddPendingNode/RefreshNode
            // registration flow. Return early so the trailing generic ReleaseSession() below does
            // not tear down the session we are about to establish.
            // Decide from the fabric this device was actually finalized on, not from the current JCM
            // state, so a device commissioned on the local fabric is never registered in JFA-A.
            if (jfaManager->mPeerJFANodeId != kUndefinedNodeId && jfaManager->mPeerJFAFabricIndex != kUndefinedFabricIndex &&
                jfaManager->mNewNodeFabricIndex == jfaManager->mPeerJFAFabricIndex)
            {
                ChipLogProgress(JointFabric,
                                "OnCommissioningCompleteResponse: registering new node 0x" ChipLogFormatX64
                                " in anchor JFA-A datastore (peer 0x" ChipLogFormatX64 ")",
                                ChipLogValueX64(jfaManager->mNewNodeId), ChipLogValueX64(jfaManager->mPeerJFANodeId));
                jfaManager->ReleaseSession();
                ScopedNodeId peerJFA(jfaManager->mPeerJFANodeId, jfaManager->mPeerJFAFabricIndex);
                jfaManager->ConnectToNode(peerJFA, kRegisterNewNodeInJFADatastore);
                return;
            }
            break;
        }

        case kJCMCommissioning: {
            ChipLogProgress(JointFabric, "Joint Commissioning Method (nodeId=%ld) success", jfaManager->mNodeId);

            // Add commissionee to the datastore AdminList now that CommissioningComplete succeeded.
            {
                Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type newAdmin;
                newAdmin.nodeID   = jfaManager->mNodeId;
                newAdmin.vendorID = VendorId::NotSpecified;
                newAdmin.icac     = ByteSpan(jfaManager->mCrossSignedICACBuf, jfaManager->mCrossSignedICACLen);

                char friendlyNameBuf[32];
                int written           = snprintf(friendlyNameBuf, sizeof(friendlyNameBuf), "JFA-B-0x" ChipLogFormatX64,
                                                 ChipLogValueX64(jfaManager->mNodeId));
                newAdmin.friendlyName = CharSpan(friendlyNameBuf, static_cast<size_t>(written));

                CHIP_ERROR addErr = Server::GetInstance().GetJointFabricDatastore().AddAdmin(newAdmin);
                if (addErr == CHIP_NO_ERROR)
                {
                    ChipLogProgress(JointFabric,
                                    "OnCommissioningCompleteResponse: added commissionee 0x" ChipLogFormatX64 " to AdminList",
                                    ChipLogValueX64(jfaManager->mNodeId));
                }
                else
                {
                    ChipLogError(JointFabric, "OnCommissioningCompleteResponse: AddAdmin failed: %" CHIP_ERROR_FORMAT,
                                 addErr.Format());
                }
            }
            break;
        }
        case kDeviceMigration: {
            // Device migration finalizes through OnMigrationCommissioningCompleteResponse, so this
            // path is not expected here. Handled explicitly to satisfy -Werror=switch.
            break;
        }
        case kDatastoreAddPendingNode: {
            // AddPendingNode to JFA-A's datastore finalizes through OnDatastoreAddPendingNodeResponse,
            // not through CommissioningComplete. Handled explicitly to satisfy -Werror=switch.
            break;
        }
        case kMigrationCommissioningComplete: {
            // Device migration finalizes through OnMigrationCommissioningCompleteResponse, not this
            // standard-commissioning path. Handled explicitly to satisfy -Werror=switch.
            break;
        }
        case kReadAdminCAT: {
            // The Admin CAT read does not send CommissioningComplete, so this path is not reached.
            // Handled explicitly to satisfy -Werror=switch.
            break;
        }
        case kMigrationRefreshNode: {
            // The migration RefreshNode on JFA-A finalizes through OnMigrationRefreshNodeResponse,
            // not through CommissioningComplete. Handled explicitly to satisfy -Werror=switch.
            break;
        }
        case kMigrationRemovePendingNode: {
            // The Pending entry removal finalizes through OnMigrationRemovePendingNodeResponse,
            // not through CommissioningComplete. Handled explicitly to satisfy -Werror=switch.
            break;
        }
        case kRegisterNewNodeInJFADatastore: {
            // Registering the new node in JFA-A's datastore finalizes through
            // OnRegisterNewNodeAddPendingResponse/FinishDatastoreCommit, not through
            // CommissioningComplete. Handled explicitly to satisfy -Werror=switch.
            break;
        }
        default:
            break;
        }
    }

    jfaManager->AbortFinalization();
}

void JFAManagerBase::OnCommissioningCompleteFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    jfaManagerCore->RemovePendingNodeOnFailure(jfaManagerCore->mOnConnectedAction, jfaManagerCore->mNodeId);
    jfaManagerCore->AbortFinalization();

    ChipLogError(JointFabric, "Received failure response %s\n", chip::ErrorStr(error));
}

CHIP_ERROR JFAManagerBase::GetIcacCsr(MutableByteSpan & icacCsr)
{
    JFARpc * jfaRpc = GetJFARpc();

    if (jfaRpc)
    {
        return jfaRpc->GetICACCSRForJF(icacCsr);
    }

    return CHIP_ERROR_UNINITIALIZED;
}

CHIP_ERROR JFAManagerBase::StoreCrossSignedICAC(ByteSpan icac)
{
    // Called by HandleAddICAC after the commissionee accepts the cross-signed ICAC.
    // Nothing extra to persist at this layer; the cluster handler already validated it.
    ChipLogProgress(JointFabric, "StoreCrossSignedICAC: ICAC stored (%u bytes)", static_cast<unsigned>(icac.size()));
    return CHIP_NO_ERROR;
}

CHIP_ERROR JFAManagerBase::ClearJFMaterials()
{
    // Discard the locally cached cross-signed ICAC. New commissionees are no longer issued
    // Fabric-A credentials, so stop finalizing them over the Fabric-A index.
    mJFMaterialsActive  = false;
    mCrossSignedICACLen = 0;
    memset(mCrossSignedICACBuf, 0, sizeof(mCrossSignedICACBuf));

    // Tell JFC-B to discard its copy. If the request cannot be delivered now, keep it pending and
    // retry, so JFC-B never keeps signing with the materials of an aborted attempt.
    mJFMaterialsClearPending    = true;
    mJFMaterialsClearRetryDelay = kJFMaterialsClearRetryInterval;
    mJFMaterialsClearTimeouts   = 0;
    CancelClearJFMaterialsRetry();
    CHIP_ERROR err = SendClearJFMaterials();
    if (err != CHIP_NO_ERROR)
    {
        ScheduleClearJFMaterialsRetry();
    }
    return err;
}

CHIP_ERROR JFAManagerBase::SendClearJFMaterials()
{
    JFARpc * jfaRpc = GetJFARpc();
    if (jfaRpc == nullptr)
    {
        ChipLogError(JointFabric, "ClearJFMaterials: JFARpc not available, will retry");
        return CHIP_ERROR_UNINITIALIZED;
    }

    CHIP_ERROR err = jfaRpc->ClearJFMaterials();
    if (err == CHIP_NO_ERROR)
    {
        mJFMaterialsClearPending = false;
        CancelClearJFMaterialsRetry();
        // JFARpc::ClearJFMaterials only succeeds once JFC-B acknowledged the clear.
        ChipLogProgress(JointFabric, "ClearJFMaterials: JFC-B confirmed the JF materials are cleared");
    }
    else
    {
        // Write failure, no ack (for example the stream dropped) or a failed clear: stay pending.
        // Only a timeout blocked the Matter thread, so only timeouts count toward the limit.
        if (err == CHIP_ERROR_TIMEOUT && mJFMaterialsClearTimeouts < UINT8_MAX)
        {
            ++mJFMaterialsClearTimeouts;
        }
        ChipLogError(JointFabric, "ClearJFMaterials: not confirmed by JFC-B: %" CHIP_ERROR_FORMAT, err.Format());
    }
    return err;
}

void JFAManagerBase::ScheduleClearJFMaterialsRetry()
{
    if (mJFMaterialsClearTimeouts >= kJFMaterialsClearMaxTimeouts)
    {
        ChipLogError(JointFabric,
                     "ClearJFMaterials: JFC-B did not ack %u attempts, giving up; the clear stays pending until the next "
                     "JF materials push or clear",
                     static_cast<unsigned>(mJFMaterialsClearTimeouts));
        return;
    }

    ChipLogProgress(JointFabric, "ClearJFMaterials: retrying in %u s", static_cast<unsigned>(mJFMaterialsClearRetryDelay.count()));
    CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(mJFMaterialsClearRetryDelay, OnClearJFMaterialsRetryTimer, this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "ClearJFMaterials: failed to schedule retry: %" CHIP_ERROR_FORMAT, err.Format());
        return;
    }

    // Exponential backoff, capped.
    mJFMaterialsClearRetryDelay = (mJFMaterialsClearRetryDelay.count() >= kJFMaterialsClearMaxRetryInterval.count() / 2)
        ? kJFMaterialsClearMaxRetryInterval
        : System::Clock::Seconds32(mJFMaterialsClearRetryDelay.count() * 2);
}

void JFAManagerBase::CancelClearJFMaterialsRetry()
{
    DeviceLayer::SystemLayer().CancelTimer(OnClearJFMaterialsRetryTimer, this);
}

void JFAManagerBase::OnClearJFMaterialsRetryTimer(System::Layer * layer, void * appState)
{
    auto * self = static_cast<JFAManagerBase *>(appState);
    if (self == nullptr || !self->mJFMaterialsClearPending)
    {
        return;
    }
    if (self->SendClearJFMaterials() != CHIP_NO_ERROR)
    {
        self->ScheduleClearJFMaterialsRetry();
    }
}

void JFAManagerBase::SetPeerJFANodeId(NodeId nodeId, FabricIndex fabricIndex)
{
    mPeerJFANodeId          = nodeId;
    mPeerJFAFabricIndex     = fabricIndex;
    mMigrationStartedForJCM = false;
    ChipLogProgress(JointFabric, "SetPeerJFANodeId: peer JFA-A NodeId=0x" ChipLogFormatX64 " on fabric index %u",
                    ChipLogValueX64(nodeId), static_cast<unsigned>(fabricIndex));
}

void JFAManagerBase::ClearPeerJFANodeId()
{
    if (mPeerJFANodeId != kUndefinedNodeId)
    {
        ChipLogProgress(JointFabric, "ClearPeerJFANodeId: clearing peer JFA-A NodeId=0x" ChipLogFormatX64,
                        ChipLogValueX64(mPeerJFANodeId));
    }
    mPeerJFANodeId      = kUndefinedNodeId;
    mPeerJFAFabricIndex = kUndefinedFabricIndex;
    mJFMaterialsActive  = false;
}

CHIP_ERROR JFAManagerBase::PushJFMaterials(ByteSpan icac, ByteSpan rcac, ByteSpan ipk)
{
    // Forward the Fabric-A JF materials to the local commissioner (JFC-B) so it
    // can issue Fabric-A NOCs for Fabric-B devices being migrated to the joint fabric.
    JFARpc * jfaRpc = GetJFARpc();
    if (jfaRpc == nullptr)
    {
        ChipLogError(JointFabric, "PushJFMaterials: JFARpc not available");
        return CHIP_ERROR_UNINITIALIZED;
    }

    CHIP_ERROR err = jfaRpc->PushJFMaterials(icac, rcac, ipk);
    // JFC-B commissions into Fabric A only after it holds the JF materials; record that state so
    // FinalizeCommissioning selects the Fabric-A index from this point on (and not earlier).
    mJFMaterialsActive = (err == CHIP_NO_ERROR);
    if (err == CHIP_NO_ERROR)
    {
        // JFC-B just replaced its materials with the current attempt's set; a clear still pending
        // from an earlier aborted attempt must not wipe them.
        if (mJFMaterialsClearPending)
        {
            mJFMaterialsClearPending = false;
            CancelClearJFMaterialsRetry();
        }
        ChipLogProgress(JointFabric,
                        "PushJFMaterials: JF materials forwarded to local commissioner (%u ICAC, %u RCAC, %u IPK bytes)",
                        static_cast<unsigned>(icac.size()), static_cast<unsigned>(rcac.size()), static_cast<unsigned>(ipk.size()));
    }
    else
    {
        ChipLogError(JointFabric, "PushJFMaterials: PushJFMaterials RPC failed: %" CHIP_ERROR_FORMAT, err.Format());
    }
    return err;
}

// --- Device migration (Fabric B -> Fabric A via AddNOC) ---

void JFAManagerBase::StartDeviceMigration()
{
    // Migration and ownership-transfer finalization share the session and the CASE callbacks, so
    // they never run at the same time. If a finalization is running, start once it ends.
    if (!TryBeginFinalization())
    {
        ChipLogProgress(JointFabric, "StartDeviceMigration: a finalization is running, migration starts when it ends");
        mMigrationPending = true;
        return;
    }

    // Snapshot every node currently in the local (Fabric-B) datastore NodeList so that we can
    // iterate even as we remove entries from the datastore during migration.
    mMigrationNodeList.clear();
    mMigrationIndex = 0;

    CHIP_ERROR listErr = Server::GetInstance().GetJointFabricDatastore().ForEachNodeEntry(
        [this](const GenericDatastoreNodeInformationEntry & entry) -> CHIP_ERROR {
            if (entry.nodeID != kUndefinedNodeId)
            {
                mMigrationNodeList.push_back(entry.nodeID);
            }
            return CHIP_NO_ERROR;
        });
    if (listErr != CHIP_NO_ERROR)
    {
        // Migrate the nodes read so far; the others keep their Fabric-B credentials.
        ChipLogError(JointFabric, "StartDeviceMigration: reading the local NodeList failed: %" CHIP_ERROR_FORMAT, listErr.Format());
    }

    // Resolve the anchor (Fabric A) fabric id so JFC-B can bind issued NOCs to the correct fabric.
    mAnchorFabricId = kUndefinedFabricId;
    for (const auto & fb : mServer->GetFabricTable())
    {
        if (fb.GetFabricIndex() == jfFabricIndex)
        {
            mAnchorFabricId = fb.GetFabricId();
            break;
        }
    }

    ChipLogProgress(JointFabric,
                    "StartDeviceMigration: %u Fabric-B device(s) to migrate into Fabric A (anchorFabricId=0x" ChipLogFormatX64 ")",
                    static_cast<unsigned>(mMigrationNodeList.size()), ChipLogValueX64(mAnchorFabricId));

    if (mAnchorFabricId == kUndefinedFabricId)
    {
        ChipLogError(JointFabric, "StartDeviceMigration: anchor fabric id unknown, aborting migration");
        EndFinalization();
        return;
    }

    // The Administrator CAT is a fabric-wide value held in JFA-A's JointFabricDatastore GroupList;
    // it is identical for every device being migrated. Read it exactly once up front (before any
    // device is added as pending or migrated) by connecting to the peer JFA-A with the kReadAdminCAT
    // action. The migration loop only starts once mAdminCAT has been resolved to a valid value.
    if (mPeerJFANodeId == kUndefinedNodeId)
    {
        ChipLogError(JointFabric, "StartDeviceMigration: peer JFA-A NodeId unknown, cannot read Administrator CAT");
        EndFinalization();
        return;
    }
    if (mPeerJFAFabricIndex == kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "StartDeviceMigration: peer JFA-A fabric index unknown, cannot reach JFA-A");
        EndFinalization();
        return;
    }

    mAdminCAT = kUndefinedCAT;
    ScopedNodeId peerJFA(mPeerJFANodeId, mPeerJFAFabricIndex);
    ConnectToNode(peerJFA, kReadAdminCAT);
}

void JFAManagerBase::MigrateNextNode()
{
    if (mMigrationIndex >= mMigrationNodeList.size())
    {
        ChipLogProgress(JointFabric, "MigrateNextNode: all Fabric-B devices migrated into Fabric A");
        mMigratingNodeId = kUndefinedNodeId;
        EndFinalization();
        return;
    }

    mMigratingNodeId             = mMigrationNodeList[mMigrationIndex];
    mMigrationPendingAddedInJFAA = false;
    mMigrationDeviceOnFabricA    = false;

    ChipLogProgress(JointFabric, "MigrateNextNode: migrating device %u/%u, nodeId=0x" ChipLogFormatX64,
                    static_cast<unsigned>(mMigrationIndex + 1), static_cast<unsigned>(mMigrationNodeList.size()),
                    ChipLogValueX64(mMigratingNodeId));

    // The device must be registered as pending in the anchor (JFA-A) datastore, not in this
    // local JFA-B datastore where it already exists. Connect to the peer JFA-A first and issue
    // a JointFabricDatastore::AddPendingNode cluster command there; the device migration itself
    // continues once that command succeeds.
    if (mPeerJFANodeId == kUndefinedNodeId)
    {
        ChipLogError(JointFabric, "MigrateNextNode: peer JFA-A NodeId unknown, cannot add pending node");
        FinishCurrentMigration(CHIP_ERROR_INCORRECT_STATE);
        return;
    }

    // The session to JFA-A must use the fabric index on which JFA-A invoked
    // AnnounceJointFabricAdministrator (the joint fabric), not this device's own
    // locally-commissioned fabric index (jfFabricIndex). Using the wrong fabric
    // index derives the wrong compressed fabric id and mDNS resolution times out.
    if (mPeerJFAFabricIndex == kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "MigrateNextNode: peer JFA-A fabric index unknown, cannot reach JFA-A");
        FinishCurrentMigration(CHIP_ERROR_INCORRECT_STATE);
        return;
    }

    ScopedNodeId peerJFA(mPeerJFANodeId, mPeerJFAFabricIndex);
    ConnectToNode(peerJFA, kDatastoreAddPendingNode);
}

CHIP_ERROR JFAManagerBase::SendDatastoreAddPendingNode()
{
    Clusters::JointFabricDatastore::Commands::AddPendingNode::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    request.nodeID = mMigratingNodeId;

    char friendlyNameBuf[32];
    int written =
        snprintf(friendlyNameBuf, sizeof(friendlyNameBuf), "Migrated-0x" ChipLogFormatX64, ChipLogValueX64(mMigratingNodeId));
    request.friendlyName = CharSpan(friendlyNameBuf, static_cast<size_t>(written));

    ChipLogProgress(JointFabric,
                    "SendDatastoreAddPendingNode: add node 0x" ChipLogFormatX64
                    " as pending in JFA-A datastore (peer 0x" ChipLogFormatX64 ")",
                    ChipLogValueX64(mMigratingNodeId), ChipLogValueX64(mPeerJFANodeId));

    // The JointFabricDatastore cluster lives on the JFA admin endpoint of the peer JFA-A.
    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kJointFabricAdminEndpointId);
    return cluster.InvokeCommand(request, this, OnDatastoreAddPendingNodeResponse, OnDatastoreAddPendingNodeFailure);
}

void JFAManagerBase::OnDatastoreAddPendingNodeResponse(void * context, const chip::app::DataModel::NullObjectType &)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric,
                    "OnDatastoreAddPendingNodeResponse: node 0x" ChipLogFormatX64 " added as pending in JFA-A datastore",
                    ChipLogValueX64(jfaManager->mMigratingNodeId));
    jfaManager->mMigrationPendingAddedInJFAA = true;

    // The fabric-wide Administrator CAT was already resolved once up front (kReadAdminCAT) before
    // the migration loop started, so mAdminCAT is valid here. Proceed directly to the device
    // migration: release the JFA-A session and connect to the device to run the AddNOC flow.
    jfaManager->ContinueMigrationAfterGroupList();
}

// When a later device step fails before CommissioningComplete on Fabric A, FinishCurrentMigration
// removes the Pending entry from JFA-A, so the next run can add the node again.
// TODO: The Pending entry still stays in JFA-A when that removal fails (JFA-A unreachable) or when
// JFA-B restarts during the migration. On the next run JFA-A then rejects AddPendingNode as a
// duplicate NodeId (ConstraintError) and this callback skips the node without contacting the
// device. Reconcile such Pending entries before retrying, without bypassing the duplicate check
// for an unrelated node.
// See https://github.com/project-chip/connectedhomeip/pull/75572#discussion_r4768712458
void JFAManagerBase::OnDatastoreAddPendingNodeFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnDatastoreAddPendingNodeFailure: %s", chip::ErrorStr(error));
    jfaManager->FinishCurrentMigration(error);
}

// --- Post-migration new-node registration in the anchor JFA-A datastore ---
// Register the newly commissioned Fabric-A node (mNewNodeId) as pending in the peer JFA-A's
// authoritative JointFabricDatastore NodeList.
CHIP_ERROR JFAManagerBase::SendRegisterNewNodeAddPendingNode()
{
    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    Clusters::JointFabricDatastore::Commands::AddPendingNode::Type request;
    request.nodeID = mNewNodeId;

    char friendlyNameBuf[32];
    int written = snprintf(friendlyNameBuf, sizeof(friendlyNameBuf), "node-0x" ChipLogFormatX64, ChipLogValueX64(mNewNodeId));
    request.friendlyName = CharSpan(friendlyNameBuf, static_cast<size_t>(written));

    ChipLogProgress(JointFabric,
                    "SendRegisterNewNodeAddPendingNode: add node 0x" ChipLogFormatX64 " as pending in anchor JFA-A datastore",
                    ChipLogValueX64(mNewNodeId));

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kJointFabricAdminEndpointId);
    return cluster.InvokeCommand(request, this, OnRegisterNewNodeAddPendingResponse, OnRegisterNewNodeAddPendingFailure);
}

void JFAManagerBase::OnRegisterNewNodeAddPendingResponse(void * context, const chip::app::DataModel::NullObjectType &)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnRegisterNewNodeAddPendingResponse: node added as pending, refreshing node");

    // Commit the pending node with the same bounded RefreshNode retry and Committed check used by
    // the migration flow. AddPendingNode is never repeated: only RefreshNode is retried.
    jfaManager->ReleaseSession();
    if (jfaManager->mCommitNodeId != kUndefinedNodeId)
    {
        ChipLogError(JointFabric,
                     "OnRegisterNewNodeAddPendingResponse: commit of node 0x" ChipLogFormatX64
                     " still in progress, node 0x" ChipLogFormatX64 " stays pending in JFA-A",
                     ChipLogValueX64(jfaManager->mCommitNodeId), ChipLogValueX64(jfaManager->mNewNodeId));
        jfaManager->EndFinalization();
        return;
    }
    jfaManager->BeginDatastoreCommit(jfaManager->mNewNodeId, false);
}

void JFAManagerBase::OnRegisterNewNodeAddPendingFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnRegisterNewNodeAddPendingFailure: %s", chip::ErrorStr(error));
    jfaManager->AbortFinalization();
}

CHIP_ERROR JFAManagerBase::ReadPeerGroupList()
{
    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    ChipLogProgress(JointFabric, "ReadPeerGroupList: reading JFA-A JointFabricDatastore GroupList");

    // The JointFabricDatastore cluster lives on the JFA admin endpoint of the peer JFA-A.
    // Decode the GroupList with the custom raw-TLV JFAGroupInfoRaw instead of the ZAP-generated
    // DecodableType: the generated struct declares groupCAT as Nullable<uint16_t>, which rejects
    // the Administrator CAT value 0xFFFF (reserved null sentinel) with CONSTRAINT_ERROR.
    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kJointFabricAdminEndpointId);
    return cluster
        .ReadAttribute<app::DataModel::DecodableList<JFAGroupInfoRaw>, const app::DataModel::DecodableList<JFAGroupInfoRaw> &>(
            this, Clusters::JointFabricDatastore::Id, Clusters::JointFabricDatastore::Attributes::GroupList::Id,
            OnReadPeerGroupListSuccess, OnReadPeerGroupListFailure, true);
}

void JFAManagerBase::OnReadPeerGroupListSuccess(void * context, const app::DataModel::DecodableList<JFAGroupInfoRaw> & groupList)
{

    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    // Per spec 11.24.6.6, the GroupList contains (at minimum) one group whose GroupCAT equals the
    // Administrator CAT and one whose GroupCAT equals the Anchor CAT. Find the Administrator-CAT
    // group and build the full CAT from its GroupCAT (identifier) and GroupCATVersion (version).
    // The resolved CAT must exactly match the Administrator CAT embedded in the device NOC or the
    // migrated device denies CommissioningComplete with UNSUPPORTED_ACCESS, so this resolution is
    // strict: a matching, versioned (version > 0) Administrator-CAT group must be present.
    jfaManager->mAdminCAT = kUndefinedCAT;

    auto it = groupList.begin();
    while (it.Next())
    {
        const auto & entry = it.GetValue();

        if (entry.groupCATIsNull || entry.groupCAT != kAdminCATIdentifier)
        {
            continue;
        }

        // Build the candidate and keep scanning if it is not a valid CAT (e.g. null or zero version):
        // a later, versioned Administrator-CAT entry in the same GroupList must still be found.
        // mAdminCAT stays kUndefinedCAT if no valid entry exists, so the abort check below applies.
        uint16_t version      = entry.groupCATVersionIsNull ? 0 : entry.groupCATVersion;
        CASEAuthTag candidate = (static_cast<CASEAuthTag>(kAdminCATIdentifier) << 16) | static_cast<CASEAuthTag>(version);
        if (!IsValidCASEAuthTag(candidate))
        {
            ChipLogDetail(JointFabric, "OnReadPeerGroupListSuccess: skipping Administrator-CAT entry with invalid version %u",
                          static_cast<unsigned>(version));
            continue;
        }
        jfaManager->mAdminCAT = candidate;

        ChipLogProgress(JointFabric,
                        "OnReadPeerGroupListSuccess: resolved Admin CAT 0x%08" PRIX32 " (version %u) from JFA-A GroupList",
                        static_cast<uint32_t>(jfaManager->mAdminCAT), static_cast<unsigned>(version));
        break;
    }

    // This GroupList read happens exactly once, up front, before any device is added as pending or
    // migrated. On any failure the whole migration is aborted (no device loop is started); on
    // success the JFA-A session is released and the per-device migration loop begins.
    if (it.GetStatus() != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnReadPeerGroupListSuccess: GroupList decode error: %" CHIP_ERROR_FORMAT "; aborting migration",
                     it.GetStatus().Format());
        jfaManager->AbortFinalization();
        return;
    }

    // A valid Administrator CAT requires a non-zero version. If no Administrator-CAT group with a
    // valid version was found, we cannot build the caseAdminSubject the devices expect:
    // abort the whole migration rather than sending AddNOC with a mismatched subject.
    if (!IsValidCASEAuthTag(jfaManager->mAdminCAT))
    {
        ChipLogError(JointFabric,
                     "OnReadPeerGroupListSuccess: no valid Administrator CAT in JFA-A GroupList (resolved 0x%08" PRIX32
                     "); aborting migration",
                     static_cast<uint32_t>(jfaManager->mAdminCAT));
        jfaManager->AbortFinalization();
        return;
    }

    // Administrator CAT resolved; release the JFA-A session and start migrating the Fabric-B devices.
    jfaManager->ReleaseSession();
    jfaManager->MigrateNextNode();
}

void JFAManagerBase::OnReadPeerGroupListFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    // The Administrator CAT must be read from the JFA-A datastore once before migration starts; if
    // this up-front read fails we cannot determine the caseAdminSubject the devices expect, so abort
    // the whole migration before any device is touched.
    ChipLogError(JointFabric, "OnReadPeerGroupListFailure: %s; aborting migration", chip::ErrorStr(error));
    jfaManager->AbortFinalization();
}

void JFAManagerBase::ContinueMigrationAfterGroupList()
{
    // Done with the JFA-A session; now connect to the device itself and run the AddNOC flow.
    ReleaseSession();
    if (jfFabricIndex == kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "ContinueMigrationAfterGroupList: local fabric index unknown");
        FinishCurrentMigration(CHIP_ERROR_INCORRECT_STATE);
        return;
    }

    ScopedNodeId scopedNodeId(mMigratingNodeId, jfFabricIndex);
    ConnectToNode(scopedNodeId, kDeviceMigration);
}

CHIP_ERROR JFAManagerBase::SendArmFailSafe()
{
    GeneralCommissioning::Commands::ArmFailSafe::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    request.expiryLengthSeconds = 60;
    request.breadcrumb          = 0;

    ChipLogProgress(JointFabric, "SendArmFailSafe: invoke cluster command for nodeId=0x" ChipLogFormatX64,
                    ChipLogValueX64(mMigratingNodeId));

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kRootEndpointId);
    return cluster.InvokeCommand(request, this, OnArmFailSafeResponse, OnArmFailSafeFailure);
}

void JFAManagerBase::OnArmFailSafeResponse(void * context,
                                           const GeneralCommissioning::Commands::ArmFailSafeResponse::DecodableType & data)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnArmFailSafeResponse: errorCode=%u", to_underlying(data.errorCode));

    if (data.errorCode != GeneralCommissioning::CommissioningErrorEnum::kOk)
    {
        ChipLogError(JointFabric, "OnArmFailSafeResponse: ArmFailSafe rejected (errorCode=%u)", to_underlying(data.errorCode));
        jfaManager->FinishCurrentMigration(CHIP_ERROR_INTERNAL);
        return;
    }

    jfaManager->HandleMigrationStepResult(jfaManager->SendCSRRequest(), "SendCSRRequest");
}

void JFAManagerBase::OnArmFailSafeFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnArmFailSafeFailure: %s", chip::ErrorStr(error));
    jfaManager->FinishCurrentMigration(error);
}

CHIP_ERROR JFAManagerBase::SendCSRRequest()
{
    OperationalCredentials::Commands::CSRRequest::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    // A random CSR nonce is required by the server.
    uint8_t csrNonce[Controller::kCSRNonceLength];
    ReturnErrorOnFailure(Crypto::DRBG_get_bytes(csrNonce, sizeof(csrNonce)));
    request.CSRNonce = ByteSpan(csrNonce, sizeof(csrNonce));

    ChipLogProgress(JointFabric, "SendCSRRequest: invoke cluster command for nodeId=0x" ChipLogFormatX64,
                    ChipLogValueX64(mMigratingNodeId));

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kRootEndpointId);
    return cluster.InvokeCommand(request, this, OnCSRResponse, OnCSRFailure);
}

void JFAManagerBase::OnCSRResponse(void * context, const OperationalCredentials::Commands::CSRResponse::DecodableType & data)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnCSRResponse for nodeId=0x" ChipLogFormatX64, ChipLogValueX64(jfaManager->mMigratingNodeId));

    // NOCSRElements is a TLV structure containing the actual CSR; the CSR itself is what JFC-B needs
    // to sign. The ExampleOperationalCredentialsIssuer::SignDeviceNOC path extracts/validates it.
    ByteSpan nocsrElements = data.NOCSRElements;

    ByteSpan csr;
    ByteSpan csrNonce;
    ByteSpan vendorReserved1;
    ByteSpan vendorReserved2;
    ByteSpan vendorReserved3;
    CHIP_ERROR err =
        Credentials::DeconstructNOCSRElements(nocsrElements, csr, csrNonce, vendorReserved1, vendorReserved2, vendorReserved3);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnCSRResponse: DeconstructNOCSRElements failed: %" CHIP_ERROR_FORMAT, err.Format());
        jfaManager->FinishCurrentMigration(err);
        return;
    }

    JFARpc * jfaRpc = jfaManager->GetJFARpc();
    if (jfaRpc == nullptr)
    {
        ChipLogError(JointFabric, "OnCSRResponse: JFARpc not available");
        jfaManager->FinishCurrentMigration(CHIP_ERROR_UNINITIALIZED);
        return;
    }

    // JFC-B returns the device NOC plus the JF materials it already holds: the cross-signed ICAC,
    // the Fabric-A RCAC, and the Fabric-A IPK. No fabric id is transmitted; JFC-B derives it
    // internally from the cross-signed ICAC. JFA-B uses the returned materials to populate the
    // AddTrustedRootCertificate (RCAC) and AddNOC (ICAC + IPK) commands.
    MutableByteSpan nocSpan(jfaManager->mDeviceNOCBuf, sizeof(jfaManager->mDeviceNOCBuf));
    MutableByteSpan icacSpan(jfaManager->mCrossSignedICACBuf, sizeof(jfaManager->mCrossSignedICACBuf));
    MutableByteSpan rcacSpan(jfaManager->mDeviceRCACBuf, sizeof(jfaManager->mDeviceRCACBuf));
    MutableByteSpan ipkSpan(jfaManager->mIPKBuf, sizeof(jfaManager->mIPKBuf));
    err = jfaRpc->GetNOCForDevice(jfaManager->mMigratingNodeId, csr, nocSpan, icacSpan, rcacSpan, ipkSpan);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnCSRResponse: GetNOCForDevice failed: %" CHIP_ERROR_FORMAT, err.Format());
        jfaManager->FinishCurrentMigration(err);
        return;
    }

    jfaManager->mDeviceNOCLen       = nocSpan.size();
    jfaManager->mCrossSignedICACLen = icacSpan.size();
    jfaManager->mDeviceRCACLen      = rcacSpan.size();
    jfaManager->mIPKLen             = ipkSpan.size();
    ChipLogProgress(JointFabric,
                    "OnCSRResponse: obtained Fabric-A NOC (%u bytes), ICAC (%u bytes), RCAC (%u bytes), IPK (%u bytes), "
                    "proceeding to AddTrustedRootCertificate",
                    static_cast<unsigned>(jfaManager->mDeviceNOCLen), static_cast<unsigned>(jfaManager->mCrossSignedICACLen),
                    static_cast<unsigned>(jfaManager->mDeviceRCACLen), static_cast<unsigned>(jfaManager->mIPKLen));

    jfaManager->HandleMigrationStepResult(jfaManager->SendAddTrustedRootCertificate(), "SendAddTrustedRootCertificate");
}

void JFAManagerBase::OnCSRFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnCSRFailure: %s", chip::ErrorStr(error));
    jfaManager->FinishCurrentMigration(error);
}

CHIP_ERROR JFAManagerBase::SendAddTrustedRootCertificate()
{
    OperationalCredentials::Commands::AddTrustedRootCertificate::Type request;

    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    // Use the Fabric-A RCAC that JFC-B returned alongside the device NOC (via GetNOCForDevice),
    // not the locally cached anchor root; JFC-B is the authority for Fabric-A's trust material.
    ByteSpan anchorRCAC = ByteSpan(mDeviceRCACBuf, mDeviceRCACLen);
    VerifyOrReturnError(anchorRCAC.size() > 0, CHIP_ERROR_INCORRECT_STATE);

    request.rootCACertificate = anchorRCAC;

    ChipLogProgress(JointFabric, "SendAddTrustedRootCertificate: invoke cluster command (%u bytes) for nodeId=0x" ChipLogFormatX64,
                    static_cast<unsigned>(anchorRCAC.size()), ChipLogValueX64(mMigratingNodeId));

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kRootEndpointId);
    return cluster.InvokeCommand(request, this, OnAddTrustedRootResponse, OnAddTrustedRootFailure);
}

void JFAManagerBase::OnAddTrustedRootResponse(void * context, const chip::app::DataModel::NullObjectType &)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnAddTrustedRootResponse: Fabric-A root accepted, proceeding to AddNOC");

    jfaManager->HandleMigrationStepResult(jfaManager->SendAddNOC(), "SendAddNOC");
}

void JFAManagerBase::OnAddTrustedRootFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnAddTrustedRootFailure: %s", chip::ErrorStr(error));
    jfaManager->FinishCurrentMigration(error);
}

CHIP_ERROR JFAManagerBase::SendAddNOC()
{
    OperationalCredentials::Commands::AddNOC::Type request;

    if (!mExchangeMgr)
    {
        ChipLogError(JointFabric, "SendAddNOC: no active exchange");
        return CHIP_ERROR_UNINITIALIZED;
    }

    // Log the state of each required input up front so an early return is visible in the trace.
    // The caller (HandleMigrationStepResult) finishes the migration on any error returned here.
    ChipLogProgress(JointFabric, "SendAddNOC: entry (NOC %u, ICAC %u, IPK %u bytes)", static_cast<unsigned>(mDeviceNOCLen),
                    static_cast<unsigned>(mCrossSignedICACLen), static_cast<unsigned>(mIPKLen));

    if (mDeviceNOCLen == 0)
    {
        ChipLogError(JointFabric, "SendAddNOC: device NOC missing");
        return CHIP_ERROR_INCORRECT_STATE;
    }
    if (mCrossSignedICACLen == 0)
    {
        ChipLogError(JointFabric, "SendAddNOC: cross-signed ICAC missing");
        return CHIP_ERROR_INCORRECT_STATE;
    }
    if (mIPKLen == 0)
    {
        ChipLogError(JointFabric, "SendAddNOC: IPK missing");
        return CHIP_ERROR_INCORRECT_STATE;
    }

    request.NOCValue = ByteSpan(mDeviceNOCBuf, mDeviceNOCLen);
    request.ICACValue.SetValue(ByteSpan(mCrossSignedICACBuf, mCrossSignedICACLen));
    request.IPKValue = ByteSpan(mIPKBuf, mIPKLen);

    // CaseAdminSubject is the Administrator CAT; AdminVendorId comes from the local (anchor) fabric.
    request.caseAdminSubject = NodeIdFromCASEAuthTag(mAdminCAT);

    VendorId adminVendorId = VendorId::NotSpecified;
    for (const auto & fb : mServer->GetFabricTable())
    {
        if (fb.GetFabricIndex() == jfFabricIndex)
        {
            adminVendorId = fb.GetVendorId();
            break;
        }
    }
    request.adminVendorId = adminVendorId;

    ChipLogProgress(JointFabric,
                    "SendAddNOC: invoke cluster command for nodeId=0x" ChipLogFormatX64 " (NOC %u, ICAC %u, IPK %u bytes)",
                    ChipLogValueX64(mMigratingNodeId), static_cast<unsigned>(mDeviceNOCLen),
                    static_cast<unsigned>(mCrossSignedICACLen), static_cast<unsigned>(mIPKLen));

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kRootEndpointId);
    return cluster.InvokeCommand(request, this, OnAddNOCResponse, OnAddNOCFailure);
}

void JFAManagerBase::OnAddNOCResponse(void * context, const OperationalCredentials::Commands::NOCResponse::DecodableType & data)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnAddNOCResponse: statusCode=%u", to_underlying(data.statusCode));

    if (data.statusCode != OperationalCredentials::NodeOperationalCertStatusEnum::kOk)
    {
        ChipLogError(JointFabric, "OnAddNOCResponse: device rejected NOC (statusCode=%u)", to_underlying(data.statusCode));
        jfaManager->FinishCurrentMigration(CHIP_ERROR_INTERNAL);
        return;
    }

    // The device now holds a Fabric-A NOC. Per the Matter spec, CommissioningComplete must be
    // invoked over a CASE session established on the newly added fabric (Fabric A), not over the
    // old Fabric-B session that carried AddNOC. Release the Fabric-B session and open a fresh CASE
    // session to the device on the Fabric-A (joint fabric) index before sending CommissioningComplete.
    if (jfaManager->mPeerJFAFabricIndex == kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "OnAddNOCResponse: Fabric-A fabric index unknown, cannot finalize on new fabric");
        jfaManager->FinishCurrentMigration(CHIP_ERROR_INCORRECT_STATE);
        return;
    }

    jfaManager->ReleaseSession();

    ScopedNodeId scopedNodeId(jfaManager->mMigratingNodeId, jfaManager->mPeerJFAFabricIndex);
    ChipLogProgress(JointFabric,
                    "OnAddNOCResponse: reconnecting to device 0x" ChipLogFormatX64
                    " on Fabric A (fabric index %u) to send CommissioningComplete",
                    ChipLogValueX64(jfaManager->mMigratingNodeId), jfaManager->mPeerJFAFabricIndex);
    jfaManager->ConnectToNode(scopedNodeId, kMigrationCommissioningComplete);
}

CHIP_ERROR JFAManagerBase::SendMigrationCommissioningComplete()
{
    if (!mExchangeMgr)
    {
        ChipLogError(JointFabric, "SendMigrationCommissioningComplete: no active exchange");
        return CHIP_ERROR_UNINITIALIZED;
    }

    ChipLogProgress(JointFabric,
                    "SendMigrationCommissioningComplete: invoke CommissioningComplete for nodeId=0x" ChipLogFormatX64
                    " on Fabric A",
                    ChipLogValueX64(mMigratingNodeId));

    GeneralCommissioning::Commands::CommissioningComplete::Type request;
    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kRootEndpointId);
    return cluster.InvokeCommand(request, this, OnMigrationCommissioningCompleteResponse, OnMigrationCommissioningCompleteFailure);
}

void JFAManagerBase::OnAddNOCFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnAddNOCFailure: %s", chip::ErrorStr(error));
    jfaManager->FinishCurrentMigration(error);
}

void JFAManagerBase::OnMigrationCommissioningCompleteResponse(
    void * context, const GeneralCommissioning::Commands::CommissioningCompleteResponse::DecodableType & data)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric, "OnMigrationCommissioningCompleteResponse: errorCode=%u", to_underlying(data.errorCode));

    if (data.errorCode == GeneralCommissioning::CommissioningErrorEnum::kOk)
    {
        // The device is now operational on Fabric A; its JFA-A entry must be kept from here on.
        jfaManager->mMigrationDeviceOnFabricA = true;
        // The node was added as pending in the peer JFA-A's datastore (SendDatastoreAddPendingNode),
        // so it must be committed there too, not in this JFA-B's local datastore. Release the device
        // session and connect to JFA-A to send JointFabricDatastore::RefreshNode, the same way the
        // post-migration new-node path does (BeginDatastoreCommit). The migration of this
        // device finishes in OnMigrationRefreshNodeResponse / OnMigrationRefreshNodeFailure.
        jfaManager->ReleaseSession();
        if (jfaManager->mCommitNodeId != kUndefinedNodeId)
        {
            // A new-node commit owns the commit slot. Do not overwrite it: the device already holds
            // its Fabric-A credentials, so queue this commit and start it when the slot is free.
            ChipLogProgress(JointFabric,
                            "OnMigrationCommissioningCompleteResponse: commit of node 0x" ChipLogFormatX64
                            " in progress, deferring commit of migrated node 0x" ChipLogFormatX64,
                            ChipLogValueX64(jfaManager->mCommitNodeId), ChipLogValueX64(jfaManager->mMigratingNodeId));
            jfaManager->mMigrationCommitDeferred = true;
            return;
        }
        jfaManager->BeginDatastoreCommit(jfaManager->mMigratingNodeId, true);
    }
    else
    {
        ChipLogError(JointFabric, "OnMigrationCommissioningCompleteResponse: CommissioningComplete rejected (errorCode=%u)",
                     to_underlying(data.errorCode));
        jfaManager->FinishCurrentMigration(CHIP_ERROR_INTERNAL);
    }
}

void JFAManagerBase::OnMigrationCommissioningCompleteFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnMigrationCommissioningCompleteFailure: %s", chip::ErrorStr(error));
    jfaManager->FinishCurrentMigration(error);
}

// Start committing nodeId in the peer JFA-A's datastore (RefreshNode, then wait for Committed).
void JFAManagerBase::BeginDatastoreCommit(NodeId nodeId, bool isMigration)
{
    mCommitNodeId             = nodeId;
    mCommitIsMigration        = isMigration;
    mMigrationRefreshAttempts = 0;
    mMigrationCommitPolls     = 0;
    StartMigrationRefreshNode();
}

// End of the shared commit step. Migration finishes the current device (RemoveNode on success,
// then the next device); the new-node flow only logs and tears down the session.
void JFAManagerBase::FinishDatastoreCommit(CHIP_ERROR err)
{
    const NodeId nodeId = mCommitNodeId;
    DeviceLayer::SystemLayer().CancelTimer(OnMigrationRefreshRetryTimer, this);
    DeviceLayer::SystemLayer().CancelTimer(OnMigrationCommitPollTimer, this);
    mMigrationRefreshAttempts = 0;
    mMigrationCommitPolls     = 0;
    mCommitNodeId             = kUndefinedNodeId;

    if (mCommitIsMigration)
    {
        FinishCurrentMigration(err);
        return;
    }

    if (err == CHIP_NO_ERROR)
    {
        ChipLogProgress(JointFabric, "FinishDatastoreCommit: new node 0x" ChipLogFormatX64 " Committed in JFA-A",
                        ChipLogValueX64(nodeId));
    }
    else
    {
        ChipLogError(JointFabric,
                     "FinishDatastoreCommit: new node 0x" ChipLogFormatX64 " not committed in JFA-A: %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(nodeId), err.Format());
    }
    // The new-node commit is the last step of the finalization flow.
    AbortFinalization();

    // A migrated device that finished while this new-node commit held the slot is committed now.
    if (mMigrationCommitDeferred)
    {
        mMigrationCommitDeferred = false;
        if (mMigratingNodeId != kUndefinedNodeId)
        {
            ChipLogProgress(JointFabric, "FinishDatastoreCommit: starting deferred commit of migrated node 0x" ChipLogFormatX64,
                            ChipLogValueX64(mMigratingNodeId));
            BeginDatastoreCommit(mMigratingNodeId, true);
        }
    }
}

// Send RefreshNode for mCommitNodeId to the peer JFA-A.
CHIP_ERROR JFAManagerBase::SendMigrationRefreshNode()
{
    if (!mExchangeMgr)
    {
        return CHIP_ERROR_UNINITIALIZED;
    }

    Clusters::JointFabricDatastore::Commands::RefreshNode::Type request;
    request.nodeID = mCommitNodeId;

    ChipLogProgress(JointFabric, "SendMigrationRefreshNode: refresh node 0x" ChipLogFormatX64 " in JFA-A datastore",
                    ChipLogValueX64(mCommitNodeId));

    // The JointFabricDatastore cluster lives on the JFA admin endpoint of the peer JFA-A.
    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kJointFabricAdminEndpointId);
    return cluster.InvokeCommand(request, this, OnMigrationRefreshNodeResponse, OnMigrationRefreshNodeFailure);
}

void JFAManagerBase::OnMigrationRefreshNodeResponse(void * context, const chip::app::DataModel::NullObjectType &)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    // JFA-A accepted the RefreshNode request. This only means the refresh started: JFA-A runs it
    // asynchronously and may leave the node Pending if it fails. Do not remove the local entry yet;
    // first confirm through JFA-A's NodeList that the node reached Committed.
    ChipLogProgress(JointFabric,
                    "OnMigrationRefreshNodeResponse: JFA-A started RefreshNode for node 0x" ChipLogFormatX64 ", verifying commit",
                    ChipLogValueX64(jfaManager->mCommitNodeId));
    jfaManager->mMigrationCommitPolls = 0;
    jfaManager->ReleaseSession();
    jfaManager->ScheduleMigrationCommitPoll();
}

// Read the peer JFA-A NodeList over the current session to check the migrated node state.
CHIP_ERROR JFAManagerBase::ReadMigrationNodeList()
{
    VerifyOrReturnError(mExchangeMgr != nullptr, CHIP_ERROR_UNINITIALIZED);
    VerifyOrReturnError(mSessionHolder.Get().HasValue(), CHIP_ERROR_INCORRECT_STATE);

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kJointFabricAdminEndpointId);
    return cluster.ReadAttribute<Clusters::JointFabricDatastore::Attributes::NodeList::TypeInfo>(
        this, OnMigrationNodeListRead, OnMigrationNodeListReadFailure, true);
}

// Schedule the next commit check. Once the poll budget is spent the node is treated as not
// committed and the RefreshNode step is retried (or the device is finished as failed).
void JFAManagerBase::ScheduleMigrationCommitPoll()
{
    ReleaseSession();

    if (mMigrationCommitPolls >= kMigrationCommitPollMax)
    {
        ChipLogError(JointFabric, "Migration: node 0x" ChipLogFormatX64 " not Committed in JFA-A after %u checks",
                     ChipLogValueX64(mCommitNodeId), static_cast<unsigned>(mMigrationCommitPolls));
        mMigrationCommitPolls = 0;
        HandleMigrationRefreshNodeFailure(CHIP_ERROR_TIMEOUT);
        return;
    }

    CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(kMigrationCommitPollInterval, OnMigrationCommitPollTimer, this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "ScheduleMigrationCommitPoll: cannot start timer: %" CHIP_ERROR_FORMAT, err.Format());
        mMigrationCommitPolls = 0;
        HandleMigrationRefreshNodeFailure(err);
    }
}

void JFAManagerBase::OnMigrationCommitPollTimer(System::Layer * layer, void * appState)
{
    auto * self = static_cast<JFAManagerBase *>(appState);
    if (self == nullptr || self->mCommitNodeId == kUndefinedNodeId)
    {
        return;
    }
    if (self->mPeerJFANodeId == kUndefinedNodeId || self->mPeerJFAFabricIndex == kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "OnMigrationCommitPollTimer: peer JFA-A unknown, cannot verify commit");
        self->FinishDatastoreCommit(CHIP_ERROR_INCORRECT_STATE);
        return;
    }
    self->mMigrationCommitPolls++;
    self->ConnectToNode(ScopedNodeId(self->mPeerJFANodeId, self->mPeerJFAFabricIndex), kMigrationVerifyCommit);
}

void JFAManagerBase::OnMigrationNodeListRead(
    void * context,
    const app::DataModel::DecodableList<
        app::Clusters::JointFabricDatastore::Structs::DatastoreNodeInformationEntryStruct::DecodableType> & nodeList)
{
    using Clusters::JointFabricDatastore::DatastoreStateEnum;

    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    bool found               = false;
    DatastoreStateEnum state = DatastoreStateEnum::kPending;
    auto it                  = nodeList.begin();
    while (it.Next())
    {
        const auto & entry = it.GetValue();
        if (entry.nodeID == jfaManager->mCommitNodeId)
        {
            found = true;
            state = entry.commissioningStatusEntry.state;
            break;
        }
    }

    if (it.GetStatus() != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OnMigrationNodeListRead: decode failed: %" CHIP_ERROR_FORMAT, it.GetStatus().Format());
        jfaManager->ScheduleMigrationCommitPoll();
        return;
    }

    if (found && state == DatastoreStateEnum::kCommitted)
    {
        ChipLogProgress(JointFabric, "OnMigrationNodeListRead: node 0x" ChipLogFormatX64 " Committed in JFA-A",
                        ChipLogValueX64(jfaManager->mCommitNodeId));
        jfaManager->FinishDatastoreCommit(CHIP_NO_ERROR);
        return;
    }

    if (found && state == DatastoreStateEnum::kPending)
    {
        // Refresh still running (or it failed and left the node Pending); check again later.
        jfaManager->ScheduleMigrationCommitPoll();
        return;
    }

    // CommitFailed, DeletePending or missing entry: the commit did not happen; retry RefreshNode.
    ChipLogError(JointFabric, "OnMigrationNodeListRead: node 0x" ChipLogFormatX64 " %s in JFA-A, retrying RefreshNode",
                 ChipLogValueX64(jfaManager->mCommitNodeId), found ? "not committed" : "missing");
    jfaManager->mMigrationCommitPolls = 0;
    jfaManager->HandleMigrationRefreshNodeFailure(CHIP_ERROR_INCORRECT_STATE);
}

void JFAManagerBase::OnMigrationNodeListReadFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnMigrationNodeListReadFailure: %" CHIP_ERROR_FORMAT, error.Format());
    jfaManager->ScheduleMigrationCommitPoll();
}

void JFAManagerBase::OnMigrationRefreshNodeFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnMigrationRefreshNodeFailure: %s", chip::ErrorStr(error));
    jfaManager->HandleMigrationRefreshNodeFailure(error);
}

// Connect to the peer JFA-A to send RefreshNode for mCommitNodeId (one attempt).
void JFAManagerBase::StartMigrationRefreshNode()
{
    // ConnectToNode returns without invoking either callback for an undefined node location,
    // which would stall the migration loop; finish this device explicitly instead.
    if (mPeerJFANodeId == kUndefinedNodeId || mPeerJFAFabricIndex == kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "StartMigrationRefreshNode: peer JFA-A unknown, cannot commit node");
        FinishDatastoreCommit(CHIP_ERROR_INCORRECT_STATE);
        return;
    }

    mMigrationRefreshAttempts++;
    ChipLogProgress(JointFabric,
                    "StartMigrationRefreshNode: committing node 0x" ChipLogFormatX64 " in JFA-A datastore (peer 0x" ChipLogFormatX64
                    "), attempt %u/%u",
                    ChipLogValueX64(mCommitNodeId), ChipLogValueX64(mPeerJFANodeId),
                    static_cast<unsigned>(mMigrationRefreshAttempts), static_cast<unsigned>(kMigrationRefreshMaxAttempts));
    ConnectToNode(ScopedNodeId(mPeerJFANodeId, mPeerJFAFabricIndex), kMigrationRefreshNode);
}

// Every failure of the RefreshNode step (send, response or JFA-A connection) ends up here.
void JFAManagerBase::HandleMigrationRefreshNodeFailure(CHIP_ERROR err)
{
    ReleaseSession();

    if (mMigrationRefreshAttempts >= kMigrationRefreshMaxAttempts)
    {
        ChipLogError(JointFabric,
                     "HandleMigrationRefreshNodeFailure: giving up on committing node 0x" ChipLogFormatX64
                     " after %u attempts: %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(mCommitNodeId), static_cast<unsigned>(mMigrationRefreshAttempts), err.Format());
        FinishDatastoreCommit(err);
        return;
    }

    CHIP_ERROR timerErr = DeviceLayer::SystemLayer().StartTimer(kMigrationRefreshRetryInterval, OnMigrationRefreshRetryTimer, this);
    if (timerErr != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "HandleMigrationRefreshNodeFailure: cannot schedule retry: %" CHIP_ERROR_FORMAT,
                     timerErr.Format());
        FinishDatastoreCommit(err);
        return;
    }
    ChipLogProgress(JointFabric, "HandleMigrationRefreshNodeFailure: %" CHIP_ERROR_FORMAT ", retrying RefreshNode in %u s",
                    err.Format(), static_cast<unsigned>(kMigrationRefreshRetryInterval.count()));
}

void JFAManagerBase::OnMigrationRefreshRetryTimer(System::Layer * layer, void * appState)
{
    auto * self = static_cast<JFAManagerBase *>(appState);
    if (self == nullptr || self->mCommitNodeId == kUndefinedNodeId)
    {
        return;
    }
    self->StartMigrationRefreshNode();
}

void JFAManagerBase::HandleMigrationStepResult(CHIP_ERROR err, const char * step)
{
    // On success the command is in flight and its response/failure callback drives the next step.
    VerifyOrReturn(err != CHIP_NO_ERROR);

    // InvokeCommandRequest does not invoke the failure callback when it fails before sending, so
    // this is the only place the error is seen: finish the current device and move on.
    ChipLogError(JointFabric, "%s: could not start migration step for node 0x" ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT, step,
                 ChipLogValueX64(mMigratingNodeId), err.Format());
    FinishCurrentMigration(err);
}

void JFAManagerBase::FinishCurrentMigration(CHIP_ERROR err)
{
    if (err != CHIP_NO_ERROR && mMigrationPendingAddedInJFAA && !mMigrationDeviceOnFabricA && mPeerJFANodeId != kUndefinedNodeId &&
        mPeerJFAFabricIndex != kUndefinedFabricIndex)
    {
        // The device keeps its Fabric-B credentials, so drop the Pending entry that this migration
        // added to JFA-A. Cleared first so the removal runs at most once per device.
        mMigrationPendingAddedInJFAA = false;
        mMigrationRemoveErr          = err;
        ChipLogProgress(JointFabric, "FinishCurrentMigration: removing pending node 0x" ChipLogFormatX64 " from JFA-A datastore",
                        ChipLogValueX64(mMigratingNodeId));
        ReleaseSession();
        ConnectToNode(ScopedNodeId(mPeerJFANodeId, mPeerJFAFabricIndex), kMigrationRemovePendingNode);
        return;
    }
    CompleteCurrentMigration(err);
}

CHIP_ERROR JFAManagerBase::SendMigrationRemovePendingNode()
{
    VerifyOrReturnError(mExchangeMgr != nullptr, CHIP_ERROR_UNINITIALIZED);

    Clusters::JointFabricDatastore::Commands::RemoveNode::Type request;
    request.nodeID = mMigratingNodeId;

    Controller::ClusterBase cluster(*mExchangeMgr, mSessionHolder.Get().Value(), kJointFabricAdminEndpointId);
    return cluster.InvokeCommand(request, this, OnMigrationRemovePendingNodeResponse, OnMigrationRemovePendingNodeFailure);
}

void JFAManagerBase::OnMigrationRemovePendingNodeResponse(void * context, const chip::app::DataModel::NullObjectType &)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogProgress(JointFabric,
                    "OnMigrationRemovePendingNodeResponse: pending node 0x" ChipLogFormatX64 " removed from JFA-A datastore",
                    ChipLogValueX64(jfaManager->mMigratingNodeId));
    jfaManager->CompleteCurrentMigration(jfaManager->mMigrationRemoveErr);
}

void JFAManagerBase::OnMigrationRemovePendingNodeFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManager = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManager != nullptr);

    ChipLogError(JointFabric, "OnMigrationRemovePendingNodeFailure: node 0x" ChipLogFormatX64 " still pending in JFA-A: %s",
                 ChipLogValueX64(jfaManager->mMigratingNodeId), chip::ErrorStr(error));
    jfaManager->CompleteCurrentMigration(jfaManager->mMigrationRemoveErr);
}

void JFAManagerBase::CompleteCurrentMigration(CHIP_ERROR err)
{
    mMigrationPendingAddedInJFAA = false;
    mMigrationDeviceOnFabricA    = false;
    mMigrationRemoveErr          = CHIP_NO_ERROR;

    if (err == CHIP_NO_ERROR)
    {
        ChipLogProgress(JointFabric, "FinishCurrentMigration: node 0x" ChipLogFormatX64 " migrated successfully",
                        ChipLogValueX64(mMigratingNodeId));
    }
    else
    {
        ChipLogError(JointFabric, "FinishCurrentMigration: migration of node 0x" ChipLogFormatX64 " failed: %" CHIP_ERROR_FORMAT,
                     ChipLogValueX64(mMigratingNodeId), err.Format());
    }

    // Drop the device from the local (Fabric-B) datastore NodeList now that it has been migrated.
    if (err == CHIP_NO_ERROR && mMigratingNodeId != kUndefinedNodeId)
    {
        CHIP_ERROR removeErr = Server::GetInstance().GetJointFabricDatastore().RemoveNode(mMigratingNodeId);
        if (removeErr != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "FinishCurrentMigration: RemoveNode failed: %" CHIP_ERROR_FORMAT, removeErr.Format());
        }
    }

    // Clear per-device state and tear down the session. The RefreshNode retry and commit poll timers
    // and counters belong to whichever flow owns the commit slot. Only release them when this
    // migration owns it, so a new-node commit that is still running keeps its continuation. When
    // the slot is released here, mCommitNodeId is cleared too so it can never stay occupied.
    if (mCommitNodeId != kUndefinedNodeId && mCommitIsMigration)
    {
        DeviceLayer::SystemLayer().CancelTimer(OnMigrationRefreshRetryTimer, this);
        DeviceLayer::SystemLayer().CancelTimer(OnMigrationCommitPollTimer, this);
        mMigrationRefreshAttempts = 0;
        mMigrationCommitPolls     = 0;
        mCommitNodeId             = kUndefinedNodeId;
    }
    // A deferred commit belongs to the device being finished; never start it for the next device.
    mMigrationCommitDeferred = false;
    mDeviceNOCLen            = 0;
    memset(mDeviceNOCBuf, 0, sizeof(mDeviceNOCBuf));
    ReleaseSession();

    // Advance to the next device.
    mMigrationIndex++;
    MigrateNextNode();
}
