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

// OS-agnostic Joint Fabric Administrator manager base class.
//
// JFAManagerBase holds the shared logic, and each platform derives
// a concrete subclass (for example JFAManagerLinux) that provides
// its own singleton and overrides the virtual hooks when needed.
//
// Platform-specific commissioner-mode bring-up is reached through
// JFAPlatform.h hooks, not through CommissionerMain.h directly, so this file
// has no Linux dependency.

#pragma once

#include <app/server/JointFabricAdministrator.h>
#include <app/server/Server.h>
#include <credentials/CHIPCert.h>
#include <crypto/CHIPCryptoPAL.h>

#include <functional>
#include <stdbool.h>
#include <stdint.h>

#include <app/data-model/DecodableList.h>
#include <lib/core/CHIPError.h>
#include <lib/core/TLV.h>

#include "JFARpc.h"

namespace chip {

// Raw-TLV decodable mirror of JointFabricDatastore::DatastoreGroupInformationEntryStruct used only
// to read the peer JFA-A GroupList attribute. The ZAP-generated struct declares groupCAT and
// groupCATVersion as Nullable<uint16_t>, whose maximum encodable value is 0xFFFE because 0xFFFF is
// the reserved null sentinel. The Administrator CAT identifier is exactly 0xFFFF, so decoding a
// group whose GroupCAT is the Administrator CAT with the generated type fails with CONSTRAINT_ERROR.
// This struct reads those two fields as plain uint16_t (and ignores all other fields) so the full
// 0xFFFF Administrator CAT identifier can be recovered.
struct JFAGroupInfoRaw
{
    uint16_t groupCAT          = 0;
    bool groupCATIsNull        = true;
    uint16_t groupCATVersion   = 0;
    bool groupCATVersionIsNull = true;

    static constexpr bool kIsFabricScoped = false;

    CHIP_ERROR Decode(TLV::TLVReader & reader)
    {
        // Field tags per DatastoreGroupInformationEntryStruct: 3 = GroupCAT, 4 = GroupCATVersion.
        constexpr uint8_t kGroupCATTag        = 3;
        constexpr uint8_t kGroupCATVersionTag = 4;

        TLV::TLVType outer;
        ReturnErrorOnFailure(reader.EnterContainer(outer));

        CHIP_ERROR err;
        while ((err = reader.Next()) == CHIP_NO_ERROR)
        {
            if (!TLV::IsContextTag(reader.GetTag()))
            {
                continue;
            }

            const uint8_t tagNum = static_cast<uint8_t>(TLV::TagNumFromTag(reader.GetTag()));
            if (tagNum == kGroupCATTag)
            {
                if (reader.GetType() == TLV::kTLVType_Null)
                {
                    groupCATIsNull = true;
                }
                else
                {
                    ReturnErrorOnFailure(reader.Get(groupCAT));
                    groupCATIsNull = false;
                }
            }
            else if (tagNum == kGroupCATVersionTag)
            {
                if (reader.GetType() == TLV::kTLVType_Null)
                {
                    groupCATVersionIsNull = true;
                }
                else
                {
                    ReturnErrorOnFailure(reader.Get(groupCATVersion));
                    groupCATVersionIsNull = false;
                }
            }
        }

        VerifyOrReturnError(err == CHIP_END_OF_TLV, err);
        return reader.ExitContainer(outer);
    }
};

class JFAManagerBase : public app::JointFabricAdministrator::Delegate
{
public:
    JFAManagerBase() : mOnConnectedCallback(OnConnected, this), mOnConnectionFailureCallback(OnConnectionFailure, this) {}
    ~JFAManagerBase() override = default;

    virtual CHIP_ERROR Init(Server & server);

    // Map a compressed fabric id reported by JFC to the matching local fabric index, or
    // kUndefinedFabricIndex when no local fabric matches. Must be called with the CHIP stack
    // lock held.
    FabricIndex FindFabricIndexByCompressedFabricId(CompressedFabricId compressedFabricId) const;

    // FinalizeCommissioning handles one device at a time: its state (mNewNodeId, the session and
    // the connected action) is shared by every step of the flow. TryBeginFinalization reserves the
    // flow for one ownership transfer and returns false if another one is still running.
    // EndFinalization releases it and is called wherever the flow ends. There is no timeout: every
    // step is bounded (CASE and IM timeouts, bounded RefreshNode retries and commit polls), so a
    // callback always ends the flow, and the reservation is never released while old work is still
    // pending. Both must be called with the CHIP stack lock held.
    bool TryBeginFinalization();
    void EndFinalization();
    // fabricIndex is the fabric on which CommissioningComplete was received.
    virtual void HandleCommissioningCompleteEvent(FabricIndex fabricIndex);

    // Called when the system transitions to "network ready" (DNS-SD up).
    // Default: no-op. Platforms that need to restore state after a reboot
    // override this hook. The reference Linux example never arms it.
    virtual void OnNetworkReady() {}

    // commissionedCompressedFabricId identifies the fabric JFC actually commissioned nodeId into (as
    // reported in the ownership transfer). When provided it is authoritative for selecting the local
    // fabric index; kUndefinedCompressedFabricId falls back to inferring it from the JCM state.
    CHIP_ERROR FinalizeCommissioning(NodeId nodeId, bool isJCM, chip::Crypto::P256PublicKey & trustedIcacPublicKeyB,
                                     uint16_t peerAdminJFAdminClusterEndpointId,
                                     CompressedFabricId commissionedCompressedFabricId = kUndefinedCompressedFabricId);

    void SetJFARpc(JFARpc & aJFARpc);
    JFARpc * GetJFARpc();

    /* app::JointFabricAdministrator::Delegate */
    CHIP_ERROR GetIcacCsr(MutableByteSpan & icacCsr) override;
    CHIP_ERROR StoreCrossSignedICAC(ByteSpan icac) override;
    CHIP_ERROR PushJFMaterials(ByteSpan icac, ByteSpan rcac, ByteSpan ipk) override;
    // Discard locally cached cross-signed ICAC and tell JFC-B to clear its copy.
    CHIP_ERROR ClearJFMaterials() override;
    // Record / clear the NodeId of the peer JFA (JFA-A) that initiated JCM on this device.
    void SetPeerJFANodeId(NodeId nodeId, FabricIndex fabricIndex) override;
    void ClearPeerJFANodeId() override;

    // Returns the NodeId of the peer JFA-A that is currently running JCM against
    // this device, or kUndefinedNodeId when no JCM is in progress.
    NodeId GetPeerJFANodeId() const { return mPeerJFANodeId; }

    CHIP_ERROR GetJointFabricMode(uint8_t & jointFabricMode);

    bool IsDeviceCommissioned() { return jfFabricIndex != kUndefinedFabricId; }
    bool IsDeviceJFAdmin();
    bool IsDeviceJFAnchor();

protected:
    // Actions dispatched by OnConnected once CASE is established. The base
    // handles the two values it knows about. Subclasses that need extra
    // actions assign them numeric values starting at kFirstPlatformAction and
    // override DispatchExtendedConnectedAction() to handle them.
    enum OnConnectedAction : uint8_t
    {
        kStandardCommissioningComplete = 0,
        kJCMCommissioning              = 1,
        kDeviceMigration               = 2,
        // Connected to the peer JFA-A to register the device as pending in JFA-A's datastore
        // (JointFabricDatastore::AddPendingNode) before migrating it.
        kDatastoreAddPendingNode = 3,
        // Reconnected to the migrated device over a CASE session on the newly installed Fabric A
        // (after AddNOC) to send GeneralCommissioning::CommissioningComplete on that fabric.
        kMigrationCommissioningComplete = 4,
        // Connected to the peer JFA-A once at the start of migration to read the fabric-wide
        // Administrator CAT from JFA-A's JointFabricDatastore GroupList, before any device is
        // added as pending or migrated.
        kReadAdminCAT = 5,
        // Post-migration standard commissioning: after a new device has been commissioned into
        // Fabric A (the joint fabric) by this JFA-B and CommissioningComplete succeeded, connect to
        // the peer JFA-A (the anchor) and register the new node in JFA-A's authoritative
        // JointFabricDatastore NodeList (AddPendingNode followed by RefreshNode).
        kRegisterNewNodeInJFADatastore = 6,
        // Device migration: after the migrated device accepted CommissioningComplete on Fabric A,
        // connect to the peer JFA-A (the anchor) and commit the node that was added as pending in
        // JFA-A's JointFabricDatastore NodeList (JointFabricDatastore::RefreshNode).
        kMigrationRefreshNode = 7,
        // Device migration: connect to the peer JFA-A to read its JointFabricDatastore NodeList and
        // check whether the migrated node reached Committed after RefreshNode was accepted.
        kMigrationVerifyCommit = 8,
        // Device migration failed before the device accepted CommissioningComplete on Fabric A:
        // connect to the peer JFA-A to remove the Pending entry added by AddPendingNode
        // (JointFabricDatastore::RemoveNode), so a later migration of the same node is not
        // rejected as a duplicate.
        kMigrationRemovePendingNode = 9,

        // First numeric value available for subclass-defined actions. Values
        // below this are reserved by the base.
        kFirstPlatformAction = 32,
    };

    // Called immediately after a commissionee has been fully onboarded onto
    // the joint fabric (CommissioningComplete succeeded). Default: no-op.
    virtual void OnCommissioneeOnboarded(ScopedNodeId commissionee) { (void) commissionee; }

    // Escape hatch for subclass-defined OnConnectedAction values. Default
    // does nothing; subclasses override to handle their own extended actions.
    virtual void DispatchExtendedConnectedAction(OnConnectedAction action) { (void) action; }

    // (No default Administrator CAT: the full, versioned Administrator CAT must be resolved from the
    // peer JFA-A JointFabricDatastore GroupList before AddNOC. If it cannot be resolved to a valid
    // CAT the migration is aborted rather than falling back to a guessed value, because the AddNOC
    // caseAdminSubject must exactly match the Administrator CAT embedded in the device NOC or the
    // device will deny CommissioningComplete with UNSUPPORTED_ACCESS.)

    static void OnConnected(void * context, Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle);
    static void OnConnectionFailure(void * context, const ScopedNodeId & peerId, CHIP_ERROR error);

    Server * mServer                          = nullptr;
    CASESessionManager * mCASESessionManager  = nullptr;
    Messaging::ExchangeManager * mExchangeMgr = nullptr;
    JFARpc * mJFARpc                          = nullptr;
    SessionHolder mSessionHolder;
    Callback::Callback<OnDeviceConnected> mOnConnectedCallback;
    Callback::Callback<OnDeviceConnectionFailure> mOnConnectionFailureCallback;
    NodeId mNodeId                               = kUndefinedNodeId;
    OnConnectedAction mOnConnectedAction         = kStandardCommissioningComplete;
    FabricId jfFabricIndex                       = kUndefinedFabricId;
    EndpointId peerAdminJFAdminClusterEndpointId = kInvalidEndpointId;
    Crypto::P256PublicKey peerAdminICACPubKey;
    uint8_t mICACBuffer[Credentials::kMaxDERCertLength];
    size_t mICACBufferLen         = 0;
    bool mCommissionerInitialized = false;

    // Fabric-A IPK (epoch key 0) fetched after commissioning; pushed to JFC-B.
    uint8_t mIPKBuf[chip::Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES];
    size_t mIPKLen = 0;

    // Pending commissionee CSR received during ICACCSRResponse; used to request cross-signing.
    uint8_t mPendingICACSRBuf[Crypto::kMIN_CSR_Buffer_Size];
    size_t mPendingICACSRLen = 0;

    // Cross-signed ICAC received from the JFC via RPC; sent to the commissionee via AddICAC.
    uint8_t mCrossSignedICACBuf[Credentials::kMaxDERCertLength];
    size_t mCrossSignedICACLen = 0;

    // NodeId of the peer JFA (JFA-A) that initiated JCM against this device.
    // Set when AnnounceJointFabricAdministrator succeeds; cleared on fail-safe expiry.
    NodeId mPeerJFANodeId = kUndefinedNodeId;

    // Fabric index on which the peer JFA-A invoked AnnounceJointFabricAdministrator
    // (the joint fabric). The session to JFA-A must be established on this fabric
    // index, not on this device's own locally-commissioned fabric index.
    FabricIndex mPeerJFAFabricIndex = kUndefinedFabricIndex;

    // True only once the Fabric-A JF materials (cross-signed ICAC, anchor RCAC, IPK) have been
    // successfully installed on the local commissioner (JFC-B) via PushJFMaterials. From that
    // point on JFC-B commissions new devices into Fabric A, so FinalizeCommissioning must reach
    // them over mPeerJFAFabricIndex. Before that (including the window between
    // AnnounceJointFabricAdministrator and the ICAC exchange) devices are still commissioned into
    // the local fabric and must be finalized over jfFabricIndex.
    bool mJFMaterialsActive = false;

    // Set once device migration has been started for the current JCM attempt. Reset by
    // SetPeerJFANodeId when a new attempt is announced, so migration starts at most once per JCM.
    bool mMigrationStartedForJCM = false;

    // True while a CLEAR_JF_MATERIALS request for an aborted JCM attempt has not been handed to
    // JFC-B yet (JFARpc missing or the stream write failed). While set, the clear is retried every
    // kJFMaterialsClearRetryInterval until it is delivered, or until a newer PushJFMaterials
    // replaces the materials on JFC-B. This keeps JFC-B from signing with an aborted attempt's set.
    // Each attempt that times out blocks the Matter thread for the RPC ack timeout, so the delay
    // doubles after every attempt (up to kJFMaterialsClearMaxRetryInterval) and retrying stops
    // after kJFMaterialsClearMaxTimeouts timed-out attempts. The clear then stays pending.
    bool mJFMaterialsClearPending = false;
    static constexpr System::Clock::Seconds32 kJFMaterialsClearRetryInterval{ 2 };
    static constexpr System::Clock::Seconds32 kJFMaterialsClearMaxRetryInterval{ 60 };
    static constexpr uint8_t kJFMaterialsClearMaxTimeouts = 5;
    System::Clock::Seconds32 mJFMaterialsClearRetryDelay  = kJFMaterialsClearRetryInterval;
    uint8_t mJFMaterialsClearTimeouts                     = 0;
    CHIP_ERROR SendClearJFMaterials();
    void ScheduleClearJFMaterialsRetry();
    void CancelClearJFMaterialsRetry();
    static void OnClearJFMaterialsRetryTimer(System::Layer * layer, void * appState);

    // Returns true when new commissionees live on Fabric A (the joint fabric): a peer JFA-A is
    // known and the Fabric-A JF materials are installed on JFC-B.
    bool IsJointFabricCommissioningActive() const
    {
        return mJFMaterialsActive && mPeerJFAFabricIndex != kUndefinedFabricIndex && mPeerJFANodeId != kUndefinedNodeId;
    }

    // --- Device migration (Fabric B -> Fabric A via AddNOC) state ---
    // After JCM succeeds, this JFA (acting as JFA-B commissioner) iterates all the Fabric-B
    // devices from the local datastore NodeList and onboards each of them into Fabric A.
    std::vector<NodeId> mMigrationNodeList;
    size_t mMigrationIndex   = 0;
    FabricId mAnchorFabricId = kUndefinedFabricId;
    NodeId mMigratingNodeId  = kUndefinedNodeId;

    // Fabric-A NOC obtained for the current device from JFC-B (DER); sent via AddNOC.
    uint8_t mDeviceNOCBuf[Credentials::kMaxDERCertLength];
    size_t mDeviceNOCLen = 0;

    // Fabric-A root CA (RCAC) returned by JFC-B alongside the device NOC; sent via
    // AddTrustedRootCertificate. CHIP TLV format.
    uint8_t mDeviceRCACBuf[Credentials::kMaxDERCertLength];
    size_t mDeviceRCACLen = 0;

    // Administrator CAT (caseAdminSubject) resolved from the peer JFA-A JointFabricDatastore
    // GroupList before the device migration. Starts as kUndefinedCAT and is only set to a valid,
    // versioned Administrator CAT once the GroupList read succeeds. If it cannot be resolved the
    // migration is aborted, so AddNOC is never sent with an undefined/invalid caseAdminSubject.
    CASEAuthTag mAdminCAT = kUndefinedCAT;

    // --- Post-migration new-node registration state ---
    // NodeId of the device that was just commissioned into Fabric A (the joint fabric) by this
    // JFA-B, which must be registered in the anchor JFA-A's authoritative JointFabricDatastore
    // NodeList. Set in FinalizeCommissioning and used by the register-in-JFA-A flow.
    NodeId mNewNodeId = kUndefinedNodeId;
    // Local fabric index the device was finalized on (the fabric it was actually commissioned into).
    // Registration in the anchor JFA-A datastore only applies when this is the joint fabric.
    FabricIndex mNewNodeFabricIndex = kUndefinedFabricIndex;
    // Set when FinalizeCommissioning added mNewNodeId as Pending in the local datastore (standard
    // commissioning on the local fabric). Only then is the local entry refreshed or removed.
    bool mNewNodeAddedLocally = false;

    // Returns the fabric whose NOC carries both the Administrator and Anchor CATs, or nullptr if there is none.
    const FabricInfo * GetJointFabric();

    // Sets the manager and datastore anchor state, starts commissioner mode for the joint fabric (if enabled), and
    // adds the default datastore entries if they are missing.
    void RestoreJointFabricState(const FabricInfo & fabricInfo);

    // Adds each datastore entry for the local JFA that is missing.
    void AddDefaultDatastoreEntries(const FabricInfo & fabricInfo);

    void ConnectToNode(ScopedNodeId scopedNodeId, OnConnectedAction onConnectedAction);
    CHIP_ERROR SendCommissioningComplete();
    CHIP_ERROR AnnounceJointFabricAdministrator();
    CHIP_ERROR SendICACSRRequest();
    CHIP_ERROR CrossSignICAC();
    CHIP_ERROR SendAddICAC();

    // Device migration helpers.
    void StartDeviceMigration();
    void MigrateNextNode();
    // Register the current device as pending in the peer JFA-A datastore via a
    // JointFabricDatastore::AddPendingNode cluster command, then connect to the device.
    CHIP_ERROR SendDatastoreAddPendingNode();
    // Read the peer JFA-A JointFabricDatastore GroupList and extract the Administrator CAT
    // (the group whose GroupCAT equals the Administrator CAT identifier, combined with its
    // GroupCATVersion) into mAdminCAT. If no valid, versioned Administrator CAT group is found
    // the migration is aborted (no fallback value is used).
    CHIP_ERROR ReadPeerGroupList();

    CHIP_ERROR SendArmFailSafe();

    CHIP_ERROR SendCSRRequest();
    CHIP_ERROR SendAddTrustedRootCertificate();
    CHIP_ERROR SendAddNOC();
    // Invoke GeneralCommissioning::CommissioningComplete over the active CASE session, which (after
    // the kMigrationCommissioningComplete reconnect) is established on the newly installed Fabric A.
    CHIP_ERROR SendMigrationCommissioningComplete();
    // Ends the migration of the current device. On failure, if JFA-A accepted AddPendingNode and
    // the device never accepted CommissioningComplete on Fabric A, the Pending entry is first
    // removed from JFA-A (best effort); CompleteCurrentMigration then runs with the original error.
    void FinishCurrentMigration(CHIP_ERROR err);
    void CompleteCurrentMigration(CHIP_ERROR err);
    CHIP_ERROR SendMigrationRemovePendingNode();
    static void OnMigrationRemovePendingNodeResponse(void * context, const chip::app::DataModel::NullObjectType &);
    static void OnMigrationRemovePendingNodeFailure(void * context, CHIP_ERROR error);
    // Set when JFA-A accepted AddPendingNode for mMigratingNodeId.
    bool mMigrationPendingAddedInJFAA = false;
    // Set when the migrating device accepted CommissioningComplete on Fabric A. From then on the
    // device really is on Fabric A, so its JFA-A entry is never removed.
    bool mMigrationDeviceOnFabricA = false;
    // Migration error saved while the Pending entry is being removed from JFA-A.
    CHIP_ERROR mMigrationRemoveErr = CHIP_NO_ERROR;

    // Handles the immediate result of starting a device-migration step (a Send* call). When the
    // command could not be sent, no response or failure callback will ever run, so the migration of
    // the current device is finished here (exactly once) and the batch advances to the next device.
    // The migration Send* functions themselves never call FinishCurrentMigration.
    void HandleMigrationStepResult(CHIP_ERROR err, const char * step);

    static void OnDatastoreAddPendingNodeResponse(void * context, const chip::app::DataModel::NullObjectType &);
    static void OnDatastoreAddPendingNodeFailure(void * context, CHIP_ERROR error);

    // --- Post-migration new-node registration in the anchor JFA-A datastore ---
    // Invoke JointFabricDatastore::AddPendingNode on the peer JFA-A to register the newly
    // commissioned Fabric-A node (mNewNodeId) in JFA-A's authoritative NodeList.
    CHIP_ERROR SendRegisterNewNodeAddPendingNode();
    static void OnRegisterNewNodeAddPendingResponse(void * context, const chip::app::DataModel::NullObjectType &);
    static void OnRegisterNewNodeAddPendingFailure(void * context, CHIP_ERROR error);

    // Device migration: commit the migrated node (mMigratingNodeId) in the peer JFA-A's datastore.
    CHIP_ERROR SendMigrationRefreshNode();
    static void OnMigrationRefreshNodeResponse(void * context, const chip::app::DataModel::NullObjectType &);
    static void OnMigrationRefreshNodeFailure(void * context, CHIP_ERROR error);

    // Bounded retry of the migration RefreshNode commit on JFA-A. Only the RefreshNode step is
    // repeated (reconnect to JFA-A, resend RefreshNode); AddNOC and CommissioningComplete are not.
    // Typical cause: JFA-A still refreshing the previous node (Busy / INCORRECT_STATE).
    //
    // The RefreshNode retry and the Committed check below are shared by both flows that register a
    // node in JFA-A's datastore: device migration (mMigratingNodeId) and a new device commissioned
    // into Fabric A after JCM (mNewNodeId). mCommitNodeId is the node being committed and
    // mCommitIsMigration selects how the flow ends (FinishDatastoreCommit). Only one commit runs
    // at a time.
    NodeId mCommitNodeId    = kUndefinedNodeId;
    bool mCommitIsMigration = false;
    // Set when a migrated device finished CommissioningComplete while a new-node commit owned the
    // commit slot. The migration commit for mMigratingNodeId is started by FinishDatastoreCommit
    // as soon as that new-node commit ends, so the active commit is never overwritten.
    bool mMigrationCommitDeferred = false;

    // Set while one ownership transfer is being finalized or a device migration is running (see
    // TryBeginFinalization). Both flows share the session, the connected action and the CASE
    // callbacks, so only one of them may run at a time.
    bool mFinalizationInProgress = false;
    // Set when a migration was requested while a finalization held the reservation. It starts as
    // soon as that finalization ends.
    bool mMigrationPending = false;
    // Starts the pending migration, if any, and clears the pending flag. Used by the deferred start
    // scheduled in EndFinalization and by its retry timer.
    void RunPendingMigration();
    static constexpr System::Clock::Seconds32 kMigrationPendingRetryInterval{ 1 };
    static void OnMigrationPendingRetryTimer(System::Layer * layer, void * appState);
    // Release the session and end the finalization flow.
    void AbortFinalization();
    void BeginDatastoreCommit(NodeId nodeId, bool isMigration);
    void FinishDatastoreCommit(CHIP_ERROR err);
    static constexpr uint8_t kMigrationRefreshMaxAttempts = 5;
    static constexpr System::Clock::Seconds32 kMigrationRefreshRetryInterval{ 2 };
    uint8_t mMigrationRefreshAttempts = 0;
    void StartMigrationRefreshNode();
    void HandleMigrationRefreshNodeFailure(CHIP_ERROR err);
    static void OnMigrationRefreshRetryTimer(System::Layer * layer, void * appState);

    // A RefreshNode success response only means JFA-A started the (asynchronous) refresh. The local
    // entry is removed only after JFA-A's NodeList reports the node as Committed. The NodeList is
    // polled up to kMigrationCommitPollMax times, kMigrationCommitPollInterval apart. If the node
    // is still Pending after that, is CommitFailed or missing, the RefreshNode step is retried
    // (within kMigrationRefreshMaxAttempts); AddNOC and CommissioningComplete are never repeated.
    static constexpr uint8_t kMigrationCommitPollMax = 10;
    static constexpr System::Clock::Seconds32 kMigrationCommitPollInterval{ 1 };
    uint8_t mMigrationCommitPolls = 0;
    CHIP_ERROR ReadMigrationNodeList();
    void ScheduleMigrationCommitPoll();
    static void OnMigrationCommitPollTimer(System::Layer * layer, void * appState);
    static void OnMigrationNodeListRead(
        void * context,
        const app::DataModel::DecodableList<
            app::Clusters::JointFabricDatastore::Structs::DatastoreNodeInformationEntryStruct::DecodableType> & nodeList);
    static void OnMigrationNodeListReadFailure(void * context, CHIP_ERROR error);

    static void OnReadPeerGroupListSuccess(void * context, const app::DataModel::DecodableList<JFAGroupInfoRaw> & groupList);
    static void OnReadPeerGroupListFailure(void * context, CHIP_ERROR error);
    // Continue the migration once the Admin CAT lookup finished (success or fallback): release the
    // JFA-A session and connect to the migrating device to run the AddNOC flow.
    void ContinueMigrationAfterGroupList();
    static void
    OnArmFailSafeResponse(void * context,
                          const app::Clusters::GeneralCommissioning::Commands::ArmFailSafeResponse::DecodableType & data);

    static void OnArmFailSafeFailure(void * context, CHIP_ERROR error);
    static void OnCSRResponse(void * context,
                              const app::Clusters::OperationalCredentials::Commands::CSRResponse::DecodableType & data);
    static void OnCSRFailure(void * context, CHIP_ERROR error);
    static void OnAddTrustedRootResponse(void * context, const chip::app::DataModel::NullObjectType &);
    static void OnAddTrustedRootFailure(void * context, CHIP_ERROR error);
    static void OnAddNOCResponse(void * context,
                                 const app::Clusters::OperationalCredentials::Commands::NOCResponse::DecodableType & data);
    static void OnAddNOCFailure(void * context, CHIP_ERROR error);
    static void OnMigrationCommissioningCompleteResponse(
        void * context, const app::Clusters::GeneralCommissioning::Commands::CommissioningCompleteResponse::DecodableType & data);
    static void OnMigrationCommissioningCompleteFailure(void * context, CHIP_ERROR error);

    static void OnCommissioningCompleteResponse(
        void * context, const app::Clusters::GeneralCommissioning::Commands::CommissioningCompleteResponse::DecodableType & data);
    static void OnCommissioningCompleteFailure(void * context, CHIP_ERROR error);
    static void OnAnnounceJointFabricAdministratorResponse(void * context, const chip::app::DataModel::NullObjectType &);
    static void OnAnnounceJointFabricAdministratorFailure(void * context, CHIP_ERROR error);
    static void
    OnSendICACSRRequestResponse(void * context,
                                const app::Clusters::JointFabricAdministrator::Commands::ICACCSRResponse::DecodableType & icaccsr);
    static void OnSendICACSRRequestFailure(void * context, CHIP_ERROR error);
    static void
    OnSendAddICACResponse(void * context,
                          const app::Clusters::JointFabricAdministrator::Commands::ICACResponse::DecodableType & response);
    static void OnSendAddICACFailure(void * context, CHIP_ERROR error);

    // Removes the local Pending entry that FinalizeCommissioning added for a standard commissioning
    // on the local fabric. Does nothing for other flows or when no local entry was added.
    void RemovePendingNodeOnFailure(OnConnectedAction action, NodeId nodeId);

    void ReleaseSession();
};

// Returns the active JFAManager singleton. Defined per platform (see
// JFAManagerLinux.cpp for the Linux example). Shared code and the pigweed
// RPC server both go through this accessor, so neither has to know the
// concrete subclass type.
JFAManagerBase & JFAMgr();

} // namespace chip
