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

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/ConcreteAttributePath.h>
#include <app/server/Server.h>

#include "JFACaseSessionProvider.h"

#if CHIP_CONFIG_JFA_HAS_COMMISSIONER_ROLE
#include "JFAPlatform.h"
#endif

#include <controller/CHIPCluster.h>
#include <lib/support/StringBuilder.h>
#include <lib/support/logging/CHIPLogging.h>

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

    if (!datastore.IsAdminEntryPresent(nodeId))
    {
        AddDefaultDatastoreEntries(fabricInfo);
    }
}

void JFAManagerBase::RemovePendingNodeOnFailure(OnConnectedAction action, NodeId nodeId)
{
    // Only the standard commissioning flow adds a Pending node in FinalizeCommissioning.
    if (action == kStandardCommissioningComplete)
    {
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
                                                 uint16_t endpointId)
{
    if (jfFabricIndex == kUndefinedFabricId)
    {
        return CHIP_ERROR_INCORRECT_STATE;
    }

    ChipLogProgress(JointFabric, "FinalizeCommissioning for NodeID: 0x" ChipLogFormatX64 ", isJCM = %d, peerEndpointId = %d",
                    ChipLogValueX64(nodeId), isJCM, endpointId);

    peerAdminJFAdminClusterEndpointId = endpointId;
    peerAdminICACPubKey               = trustedIcacPublicKeyB;
    ScopedNodeId scopedNodeId         = ScopedNodeId(nodeId, jfFabricIndex);

    // The node is added to the Datastore as Pending before commissioning completes.
    // OnCommissioningCompleteResponse refreshes it, and each failure path removes it.
    if (!isJCM)
    {
        auto & datastore = Server::GetInstance().GetJointFabricDatastore();

        StringBuilder<32> friendlyName;
        friendlyName.AddFormat("node-0x" ChipLogFormatX64, ChipLogValueX64(nodeId));

        // A previous aborted attempt can leave a Pending entry, which would make AddPendingNode fail.
        // Entries in any other state hold committed data and must not be replaced.
        GenericDatastoreNodeInformationEntry existing;
        CHIP_ERROR err = datastore.GetNodeEntry(nodeId, existing);
        if (err == CHIP_NO_ERROR)
        {
            if (existing.commissioningStatusEntry.state != Clusters::JointFabricDatastore::DatastoreStateEnum::kPending)
            {
                ChipLogError(JointFabric, "Node 0x" ChipLogFormatX64 " is already in the Datastore with state %u",
                             ChipLogValueX64(nodeId), to_underlying(existing.commissioningStatusEntry.state));
                return CHIP_ERROR_INCORRECT_STATE;
            }
            ReturnErrorOnFailure(datastore.RemoveNode(nodeId));
            ChipLogProgress(JointFabric, "Removed stale pending node 0x" ChipLogFormatX64, ChipLogValueX64(nodeId));
        }
        else if (err != CHIP_ERROR_NOT_FOUND)
        {
            return err;
        }
        ReturnErrorOnFailure(datastore.AddPendingNode(nodeId, CharSpan::fromCharString(friendlyName.c_str())));
    }

    ConnectToNode(scopedNodeId, isJCM ? kJCMCommissioning : kStandardCommissioningComplete);

    return CHIP_NO_ERROR;
}

void JFAManagerBase::SetJFARpc(JFARpc & aJFARpc)
{
    mJFARpc = &aJFARpc;
}

JFARpc * JFAManagerBase::GetJFARpc()
{
    return mJFARpc;
}

void JFAManagerBase::HandleCommissioningCompleteEvent()
{
    VerifyOrReturn(jfFabricIndex == kUndefinedFabricIndex);

    const FabricInfo * jointFabric = GetJointFabric();
    VerifyOrReturn(jointFabric != nullptr);

    RestoreJointFabricState(*jointFabric);

    ChipLogProgress(JointFabric, "Joint Fabric Administrator commissioned on fabric index %u",
                    static_cast<unsigned>(jointFabric->GetFabricIndex()));
}

void JFAManagerBase::AddDefaultDatastoreEntries(const FabricInfo & fabricInfo)
{
    auto & datastore  = Server::GetInstance().GetJointFabricDatastore();
    NodeId nodeId     = fabricInfo.GetNodeId();
    VendorId vendorId = fabricInfo.GetVendorId();

    datastore.SetStatus(Clusters::JointFabricDatastore::DatastoreStateEnum::kPending,
                        static_cast<uint32_t>(System::SystemClock().GetMonotonicTimestamp().count()), 0);

    Clusters::JointFabricDatastore::Structs::DatastoreGroupKeySetStruct::Type defaultGroupKeySetEntry{ 0 };
    LogErrorOnFailure(datastore.AddGroupKeySetEntry(defaultGroupKeySetEntry));
    LogErrorOnFailure(datastore.ForceAddNodeKeySetEntry(0, nodeId));

    // ForceAddGroup bypasses the CAT restrictions, because the JFA default groups use the Admin and Anchor CATs.
    Clusters::JointFabricDatastore::Commands::AddGroup::DecodableType addGroupCommandData;
    addGroupCommandData.groupID       = 0;
    addGroupCommandData.friendlyName  = "Default JFA Group"_span;
    addGroupCommandData.groupKeySetID = 0;
    addGroupCommandData.groupCAT      = kAdminCATIdentifier;
    addGroupCommandData.groupCATVersion.SetNonNull(1);
    addGroupCommandData.groupPermission = Clusters::JointFabricDatastore::DatastoreAccessControlEntryPrivilegeEnum::kAdminister;
    LogErrorOnFailure(datastore.ForceAddGroup(addGroupCommandData));
    addGroupCommandData.groupID  = 1;
    addGroupCommandData.groupCAT = kAnchorCATIdentifier;
    LogErrorOnFailure(datastore.ForceAddGroup(addGroupCommandData));

    Clusters::JointFabricDatastore::Structs::DatastoreAdministratorInformationEntryStruct::Type newAdmin;
    newAdmin.nodeID       = nodeId;
    newAdmin.friendlyName = "Default JFA Admin"_span;
    newAdmin.vendorID     = vendorId;
    newAdmin.icac         = ByteSpan(mICACBuffer, mICACBufferLen);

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
            jfaManager->ReleaseSession();
        }
        break;
    }
    case kJCMCommissioning: {
        TEMPORARY_RETURN_IGNORED jfaManager->AnnounceJointFabricAdministrator();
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

    RemovePendingNodeOnFailure(jfaManager->mOnConnectedAction, peerId.GetNodeId());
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
    TEMPORARY_RETURN_IGNORED jfaManagerCore->SendICACSRRequest();
}

void JFAManagerBase::OnAnnounceJointFabricAdministratorFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    jfaManagerCore->ReleaseSession();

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

    if (icaccsr.icaccsr.HasValue() &&
        (CHIP_NO_ERROR ==
         VerifyCertificateSigningRequest(icaccsr.icaccsr.Value().data(), icaccsr.icaccsr.Value().size(), pubKey)) &&
        jfaManagerCore->peerAdminICACPubKey.Matches(pubKey))
    {
        ChipLogProgress(JointFabric, "OnSendICACSRRequestResponse: validated ICAC CSR");
        TEMPORARY_RETURN_IGNORED jfaManagerCore->SendCommissioningComplete();
    }
}

void JFAManagerBase::OnSendICACSRRequestFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    jfaManagerCore->ReleaseSession();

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
        RemovePendingNodeOnFailure(jfaManager->mOnConnectedAction, jfaManager->mNodeId);
    }
    else
    {
        switch (jfaManager->mOnConnectedAction)
        {
        case kStandardCommissioningComplete: {
            ChipLogProgress(JointFabric, "Standard Commissioning (nodeId=%ld) success", jfaManager->mNodeId);
            // Let subclasses react to a successfully onboarded commissionee; default implementation is a no-op.
            jfaManager->OnCommissioneeOnboarded(ScopedNodeId(jfaManager->mNodeId, jfaManager->jfFabricIndex));

            // Release the commissioning session before RefreshNode, which opens its own sessions to the node.
            jfaManager->ReleaseSession();
            // Reads the node's state into its Pending entry and marks it Committed.
            LogErrorOnFailure(Server::GetInstance().GetJointFabricDatastore().RefreshNode(jfaManager->mNodeId));
            return;
        }
        case kJCMCommissioning: {
            ChipLogProgress(JointFabric, "Joint Commissioning Method (nodeId=%ld) success", jfaManager->mNodeId);
            break;
        }
        default:
            break;
        }
    }

    jfaManager->ReleaseSession();
}

void JFAManagerBase::OnCommissioningCompleteFailure(void * context, CHIP_ERROR error)
{
    JFAManagerBase * jfaManagerCore = static_cast<JFAManagerBase *>(context);
    VerifyOrDie(jfaManagerCore != nullptr);
    RemovePendingNodeOnFailure(jfaManagerCore->mOnConnectedAction, jfaManagerCore->mNodeId);
    jfaManagerCore->ReleaseSession();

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
