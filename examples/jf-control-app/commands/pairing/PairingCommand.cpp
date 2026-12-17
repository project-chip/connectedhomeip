/*
 *   Copyright (c) 2020-2024 Project CHIP Authors
 *   All rights reserved.
 *
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 *
 */

#include "PairingCommand.h"
#include "platform/PlatformManager.h"

#include "../example/ExampleCredentialIssuerCommands.h"
#include "RpcClientProcessor.h"
#include "joint_fabric_service/joint_fabric_service.rpc.pb.h"

#include <app/CommandSender.h>
#include <commands/common/DeviceScanner.h>
#include <controller/CHIPCluster.h>
#include <controller/ExampleOperationalCredentialsIssuer.h>
#include <controller/InvokeInteraction.h>
#include <credentials/CHIPCert.h>
#include <credentials/FabricTable.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/dnssd/Advertiser.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <protocols/secure_channel/PASESession.h>

#include <setup_payload/ManualSetupPayloadParser.h>
#include <setup_payload/QRCodeSetupPayloadParser.h>

#include <string>

using namespace ::chip;
using namespace ::chip::Controller;
using namespace chip::Credentials;

using JCMDeviceCommissioner            = chip::Controller::JCM::DeviceCommissioner;
using JCMTrustVerificationStateMachine = chip::Credentials::JCM::TrustVerificationStateMachine;
using JCMTrustVerificationStage        = chip::Credentials::JCM::TrustVerificationStage;
using JCMTrustVerificationError        = chip::Credentials::JCM::TrustVerificationError;
using JCMTrustVerificationInfo         = chip::Credentials::JCM::TrustVerificationInfo;

NodeId PairingCommand::GetAnchorNodeId()
{
    CHIP_ERROR err = CHIP_NO_ERROR;

    uint64_t nodeId;
    uint16_t size = static_cast<uint16_t>(sizeof(nodeId));
    err           = mCommissionerStorage.SyncGetKeyValue(kAnchorNodeIdKey, &nodeId, size);
    if (err == CHIP_NO_ERROR)
    {
        return static_cast<NodeId>(Encoding::LittleEndian::HostSwap64(nodeId));
    }

    return chip::kUndefinedNodeId;
}

CHIP_ERROR PairingCommand::SetAnchorNodeId(NodeId value)
{
    uint64_t nodeId = Encoding::LittleEndian::HostSwap64(value);
    return mCommissionerStorage.SyncSetKeyValue(kAnchorNodeIdKey, &nodeId, sizeof(nodeId));
}

CHIP_ERROR PairingCommand::RunCommand()
{
    JCMDeviceCommissioner & commissioner = static_cast<JCMDeviceCommissioner &>(CurrentCommissioner());
    commissioner.RegisterPairingDelegate(this);
    commissioner.RegisterTrustVerificationDelegate(this);

    /* TODO: if JFA is onboarded get the administrator CAT initial version from JF_DS@GroupList (through RPC)
     * https://github.com/project-chip/connectedhomeip/issues/39443
     */
    chip::CASEAuthTag administratorCAT   = GetAdminCATWithVersion(CHIP_CONFIG_ADMINISTRATOR_CAT_INITIAL_VERSION);
    NodeId administratorCaseAdminSubject = NodeIdFromCASEAuthTag(administratorCAT);

    /* TODO: if JFA is onboarded get the Anchor CAT initial version from JF_DS@GroupList (through RPC)
     * https://github.com/project-chip/connectedhomeip/issues/39443
     */
    chip::CASEAuthTag anchorCAT   = GetAnchorCATWithVersion(CHIP_CONFIG_ANCHOR_CAT_INITIAL_VERSION);
    NodeId anchorCaseAdminSubject = NodeIdFromCASEAuthTag(anchorCAT);

    // This check is to ensure that the --anchor and --jcm options are not used together.  If they are return an immediate error.
    if (mJCM.ValueOr(false) && mAnchor.ValueOr(false))
    {
        ChipLogError(JointFabric, "--anchor and --jcm options are not allowed simultaneously!");
        return CHIP_ERROR_BAD_REQUEST;
    }

    NodeId anchorNodeId = GetAnchorNodeId();

    // After JCM, commands run on the jf-fabric-a identity, whose storage has no AnchorNodeId: the
    // stored value is a node of the original fabric. Installed JF materials mean this controller
    // has joined an anchored Fabric A, so the anchor counts as commissioned.
    const bool jfMaterialsPresent = static_cast<ExampleCredentialIssuerCommands *>(mCredIssuerCmds)->HasJFMaterials();
    const bool anchorCommissioned = (anchorNodeId != chip::kUndefinedNodeId) || jfMaterialsPresent;

    // Check if the Anchor Administrator is not already commissioned.
    if (!anchorCommissioned)
    {
        // The Anchor Administrator is not already commissioned, check if the mAnchor option is set.
        // If the --anchor option is not set, we cannot proceed unless we commission the Anchor Administrator first.
        if (!mAnchor.ValueOr(false))
        {
            // Since the Anchor Administrator is not commissioned and we are not attempting to commission the Anchor Administrator
            // this is an error so we cannot proceed with the JFA commissioning.
            ChipLogError(JointFabric, "Please first commission the Anchor Administrator: add `--anchor true` parameter");
            return CHIP_ERROR_NOT_CONNECTED;
        }

        // JFA will be issued a NOC with Anchor CAT and Administrator CAT
        mCASEAuthTags = MakeOptional(std::vector<uint32_t>{ administratorCAT, anchorCAT });
    }
    else if (mAnchor.ValueOr(false))
    {
        // The Anchor Administrator is already commissioned, but the --anchor option is set.  This is an error, as we cannot
        // proceed with commissioning another Anchor Administrator.
        if (anchorNodeId != chip::kUndefinedNodeId)
        {
            ChipLogError(JointFabric, "Anchor Administrator already commissioned as Node ID: " ChipLogFormatX64,
                         ChipLogValueX64(anchorNodeId));
        }
        else
        {
            ChipLogError(JointFabric, "Anchor Administrator already present: this controller has joined the Joint Fabric");
        }
        return CHIP_ERROR_BAD_REQUEST;
    }
    else if (!mRegularDevice.ValueOr(false))
    {
        // Skip commissioning complete for JCM and other device commissioning methods but not Anchor Administrator commissioning.
        mSkipCommissioningComplete = MakeOptional(true);
    }

    mDeviceIsICD = false;

    // Clear the CATs in OperationalCredentialsIssuer
    mCredIssuerCmds->SetCredentialIssuerCATValues(kUndefinedCATs);

    if (mJCM.ValueOr(false))
    {
        // JFA-B will be issued a NOC with Administrator CAT
        mCASEAuthTags = MakeOptional(std::vector<uint32_t>{ administratorCAT });

        (static_cast<ExampleCredentialIssuerCommands *>(mCredIssuerCmds))
            ->SetCredentialIssuerCaseAdminSubject(anchorCaseAdminSubject);
    }
    else
    {
        (static_cast<ExampleCredentialIssuerCommands *>(mCredIssuerCmds))
            ->SetCredentialIssuerCaseAdminSubject(administratorCaseAdminSubject);
    }

    if (mCASEAuthTags.HasValue() && mCASEAuthTags.Value().size() <= kMaxSubjectCATAttributeCount)
    {
        CATValues cats = kUndefinedCATs;
        for (size_t index = 0; index < mCASEAuthTags.Value().size(); ++index)
        {
            cats.values[index] = mCASEAuthTags.Value()[index];
        }
        if (cats.AreValid())
        {
            mCredIssuerCmds->SetCredentialIssuerCATValues(cats);
        }
    }
    return RunInternal(mNodeId);
}

CHIP_ERROR PairingCommand::RunInternal(NodeId remoteId)
{
    CHIP_ERROR err = CHIP_NO_ERROR;

    switch (mPairingMode)
    {
    case PairingMode::None:
        err = Unpair(remoteId);
        break;
    case PairingMode::Code:
#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
        chip::DeviceLayer::ConnectivityMgr().WiFiPafSetApFreq(
            mApFreqStr.HasValue() ? static_cast<uint16_t>(std::stol(mApFreqStr.Value())) : 0);
#endif
        err = PairWithCode(remoteId);
        break;
    case PairingMode::CodePaseOnly:
        err = PaseWithCode(remoteId);
        break;
    case PairingMode::Ble:
        err = Pair(remoteId, PeerAddress::BLE());
        break;
    case PairingMode::Nfc:
        if (mDiscriminator.has_value())
        {
            err = Pair(remoteId, PeerAddress::NFC(mDiscriminator.value()));
        }
        else
        {
            // Discriminator is mandatory
            err = CHIP_ERROR_MESSAGE_INCOMPLETE;
        }
        break;
    case PairingMode::OnNetwork:
        err = PairWithMdns(remoteId);
        break;
    case PairingMode::SoftAP:
        err = Pair(remoteId, PeerAddress::UDP(mRemoteAddr.address, mRemotePort, mRemoteAddr.interfaceId));
        break;
#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
    case PairingMode::WiFiPAF:
        chip::DeviceLayer::ConnectivityMgr().WiFiPafSetApFreq(
            mApFreqStr.HasValue() ? static_cast<uint16_t>(std::stol(mApFreqStr.Value())) : 0);
        err = Pair(remoteId, PeerAddress::WiFiPAF(remoteId));
        break;
#endif
    case PairingMode::AlreadyDiscovered:
        err = Pair(remoteId, PeerAddress::UDP(mRemoteAddr.address, mRemotePort, mRemoteAddr.interfaceId));
        break;
    case PairingMode::AlreadyDiscoveredByIndex:
        err = PairWithMdnsOrBleByIndex(remoteId, mIndex);
        break;
    case PairingMode::AlreadyDiscoveredByIndexWithCode:
        err = PairWithMdnsOrBleByIndexWithCode(remoteId, mIndex);
        break;
    case PairingMode::Proxy:
        err = CHIP_ERROR_NOT_IMPLEMENTED;
        break;
    }

    return err;
}

CommissioningParameters PairingCommand::GetCommissioningParameters()
{
    auto params = CommissioningParameters();
    params.SetSkipCommissioningComplete(mSkipCommissioningComplete.ValueOr(false));
    params.SetUseJCM(mJCM.ValueOr(false));
    if (mBypassAttestationVerifier.ValueOr(false))
    {
        params.SetDeviceAttestationDelegate(this);
    }

    switch (mNetworkType)
    {
    case PairingNetworkType::WiFi:
        params.SetWiFiCredentials(Controller::WiFiCredentials(mSSID, mPassword));
        break;
    case PairingNetworkType::Thread:
        params.SetThreadOperationalDataset(mOperationalDataset);
        break;
    case PairingNetworkType::WiFiOrThread:
        params.SetWiFiCredentials(Controller::WiFiCredentials(mSSID, mPassword));
        params.SetThreadOperationalDataset(mOperationalDataset);
        break;
    case PairingNetworkType::None:
        break;
    }

    if (mCountryCode.HasValue())
    {
        params.SetCountryCode(CharSpan::fromCharString(mCountryCode.Value()));
    }

    // mTCAcknowledgements and mTCAcknowledgementVersion are optional, but related. When one is missing, default the value to 0, to
    // increase the test tools ability to test the applications.
    if (mTCAcknowledgements.HasValue() || mTCAcknowledgementVersion.HasValue())
    {
        TermsAndConditionsAcknowledgement termsAndConditionsAcknowledgement = {
            .acceptedTermsAndConditions        = mTCAcknowledgements.ValueOr(0),
            .acceptedTermsAndConditionsVersion = mTCAcknowledgementVersion.ValueOr(0),
        };
        params.SetTermsAndConditionsAcknowledgement(termsAndConditionsAcknowledgement);
    }

    // mTimeZoneList is an optional argument managed by TypedComplexArgument mComplex_TimeZones.
    // Since optional Complex arguments are not currently supported via the <chip::Optional> class,
    // we will use mTimeZoneList.data() value to determine if the argument was provided.
    if (mTimeZoneList.data())
    {
        params.SetTimeZone(mTimeZoneList);
    }

    // miDSTOffsetList is an optional argument managed by TypedComplexArgument mComplex_DSTOffsets.
    // Since optional Complex arguments are not currently supported via the <chip::Optional> class,
    // we will use mTimeZoneList.data() value to determine if the argument was provided.
    if (mDSTOffsetList.data())
    {
        params.SetDSTOffsets(mDSTOffsetList);
    }

    if (mICDRegistration.ValueOr(false))
    {
        params.SetICDRegistrationStrategy(ICDRegistrationStrategy::kBeforeComplete);

        if (!mICDSymmetricKey.HasValue())
        {
            VerifyOrDieWithMsg(Crypto::DRBG_get_bytes(mRandomGeneratedICDSymmetricKey, sizeof(mRandomGeneratedICDSymmetricKey)) ==
                                   CHIP_NO_ERROR,
                               NotSpecified, "Failed to generate ICD symmetric key (DRBG failure)");
            mICDSymmetricKey.SetValue(ByteSpan(mRandomGeneratedICDSymmetricKey));
        }
        if (!mICDCheckInNodeId.HasValue())
        {
            mICDCheckInNodeId.SetValue(CurrentCommissioner().GetNodeId());
        }
        if (!mICDMonitoredSubject.HasValue())
        {
            mICDMonitoredSubject.SetValue(mICDCheckInNodeId.Value());
        }
        if (!mICDClientType.HasValue())
        {
            mICDClientType.SetValue(app::Clusters::IcdManagement::ClientTypeEnum::kPermanent);
        }
        // These Optionals must have values now.
        // The commissioner will verify these values.
        params.SetICDSymmetricKey(mICDSymmetricKey.Value());
        if (mICDStayActiveDurationMsec.HasValue())
        {
            params.SetICDStayActiveDurationMsec(mICDStayActiveDurationMsec.Value());
        }
        params.SetICDCheckInNodeId(mICDCheckInNodeId.Value());
        params.SetICDMonitoredSubject(mICDMonitoredSubject.Value());
        params.SetICDClientType(mICDClientType.Value());
    }

    return params;
}

CHIP_ERROR PairingCommand::PaseWithCode(NodeId remoteId)
{
    auto discoveryType = DiscoveryType::kAll;
    if (mUseOnlyOnNetworkDiscovery.ValueOr(false))
    {
        discoveryType = DiscoveryType::kDiscoveryNetworkOnly;
    }

    if (mDiscoverOnce.ValueOr(false))
    {
        discoveryType = DiscoveryType::kDiscoveryNetworkOnlyWithoutPASEAutoRetry;
    }

    return CurrentCommissioner().EstablishPASEConnection(remoteId, mOnboardingPayload, discoveryType);
}

CHIP_ERROR PairingCommand::PairWithCode(NodeId remoteId)
{
    CommissioningParameters commissioningParams = GetCommissioningParameters();

    // If no network discovery behavior and no network credentials are provided, assume that the pairing command is trying to pair
    // with an on-network device.
    if (!mUseOnlyOnNetworkDiscovery.HasValue())
    {
        auto threadCredentials = commissioningParams.GetThreadOperationalDataset();
        auto wiFiCredentials   = commissioningParams.GetWiFiCredentials();
        mUseOnlyOnNetworkDiscovery.SetValue(!threadCredentials.HasValue() && !wiFiCredentials.HasValue());
    }

    auto discoveryType = DiscoveryType::kAll;
    if (mUseOnlyOnNetworkDiscovery.ValueOr(false))
    {
        discoveryType = DiscoveryType::kDiscoveryNetworkOnly;
    }

    if (mDiscoverOnce.ValueOr(false))
    {
        discoveryType = DiscoveryType::kDiscoveryNetworkOnlyWithoutPASEAutoRetry;
    }

    return CurrentCommissioner().PairDevice(remoteId, mOnboardingPayload, commissioningParams, discoveryType);
}

CHIP_ERROR PairingCommand::Pair(NodeId remoteId, PeerAddress address)
{
    VerifyOrDieWithMsg(mSetupPINCode.has_value(), chipTool, "Using mSetupPINCode in a mode when we have not gotten one");
    auto params = RendezvousParameters().SetSetupPINCode(mSetupPINCode.value()).SetPeerAddress(address);
    if (mDiscriminator.has_value())
    {
        params.SetDiscriminator(mDiscriminator.value());
    }

    CHIP_ERROR err = CHIP_NO_ERROR;
    if (mPaseOnly.ValueOr(false))
    {
        err = CurrentCommissioner().EstablishPASEConnection(remoteId, params);
    }
    else
    {
        auto commissioningParams = GetCommissioningParameters();
        err                      = CurrentCommissioner().PairDevice(remoteId, params, commissioningParams);
    }
    return err;
}

CHIP_ERROR PairingCommand::PairWithMdnsOrBleByIndex(NodeId remoteId, uint16_t index)
{
#if CHIP_DEVICE_LAYER_TARGET_DARWIN
    VerifyOrReturnError(IsInteractive(), CHIP_ERROR_INCORRECT_STATE);

    VerifyOrDieWithMsg(mSetupPINCode.has_value(), chipTool, "Using mSetupPINCode in a mode when we have not gotten one");

    RendezvousParameters params;
    ReturnErrorOnFailure(GetDeviceScanner().Get(index, params));
    params.SetSetupPINCode(mSetupPINCode.value());

    CHIP_ERROR err = CHIP_NO_ERROR;
    if (mPaseOnly.ValueOr(false))
    {
        err = CurrentCommissioner().EstablishPASEConnection(remoteId, params);
    }
    else
    {
        auto commissioningParams = GetCommissioningParameters();
        err                      = CurrentCommissioner().PairDevice(remoteId, params, commissioningParams);
    }
    return err;
#else
    return CHIP_ERROR_NOT_IMPLEMENTED;
#endif // CHIP_DEVICE_LAYER_TARGET_DARWIN
}

CHIP_ERROR PairingCommand::PairWithMdnsOrBleByIndexWithCode(NodeId remoteId, uint16_t index)
{
    // We might or might not have a setup code.  We don't know yet, but if we
    // do, we'll emplace it at that point.
    mSetupPINCode.reset();

#if CHIP_DEVICE_LAYER_TARGET_DARWIN
    VerifyOrReturnError(IsInteractive(), CHIP_ERROR_INCORRECT_STATE);

    Dnssd::CommonResolutionData resolutionData;
    auto err = GetDeviceScanner().Get(index, resolutionData);
    if (CHIP_ERROR_NOT_FOUND == err)
    {
        // There is no device with this index that has some resolution data. This could simply
        // be because the device is a ble device. In this case let's fall back to looking for
        // a device with this index and some RendezvousParameters.
        SetupPayload payload;
        bool isQRCode = strncmp(mOnboardingPayload, kQRCodePrefix, strlen(kQRCodePrefix)) == 0;
        if (isQRCode)
        {
            ReturnErrorOnFailure(QRCodeSetupPayloadParser(mOnboardingPayload).populatePayload(payload));
            VerifyOrReturnError(payload.isValidQRCodePayload(), CHIP_ERROR_INVALID_ARGUMENT);
        }
        else
        {
            ReturnErrorOnFailure(ManualSetupPayloadParser(mOnboardingPayload).populatePayload(payload));
            VerifyOrReturnError(payload.isValidManualCode(), CHIP_ERROR_INVALID_ARGUMENT);
        }

        mSetupPINCode.emplace(payload.setUpPINCode);
        return PairWithMdnsOrBleByIndex(remoteId, index);
    }

    err = CHIP_NO_ERROR;
    if (mPaseOnly.ValueOr(false))
    {
        err = CurrentCommissioner().EstablishPASEConnection(remoteId, mOnboardingPayload, DiscoveryType::kDiscoveryNetworkOnly,
                                                            MakeOptional(resolutionData));
    }
    else
    {
        auto commissioningParams = GetCommissioningParameters();
        err                      = CurrentCommissioner().PairDevice(remoteId, mOnboardingPayload, commissioningParams,
                                                                    DiscoveryType::kDiscoveryNetworkOnly, MakeOptional(resolutionData));
    }
    return err;
#else
    return CHIP_ERROR_NOT_IMPLEMENTED;
#endif // CHIP_DEVICE_LAYER_TARGET_DARWIN
}

CHIP_ERROR PairingCommand::PairWithMdns(NodeId remoteId)
{
    Dnssd::DiscoveryFilter filter(mFilterType);
    switch (mFilterType)
    {
    case Dnssd::DiscoveryFilterType::kNone:
        break;
    case Dnssd::DiscoveryFilterType::kShortDiscriminator:
    case Dnssd::DiscoveryFilterType::kLongDiscriminator:
    case Dnssd::DiscoveryFilterType::kCompressedFabricId:
    case Dnssd::DiscoveryFilterType::kVendorId:
    case Dnssd::DiscoveryFilterType::kDeviceType:
        filter.code = mDiscoveryFilterCode;
        break;
    case Dnssd::DiscoveryFilterType::kCommissioningMode:
        break;
    case Dnssd::DiscoveryFilterType::kCommissioner:
        filter.code = 1;
        break;
    case Dnssd::DiscoveryFilterType::kInstanceName:
        filter.code         = 0;
        filter.instanceName = mDiscoveryFilterInstanceName;
        break;
    }

    CurrentCommissioner().RegisterDeviceDiscoveryDelegate(this);
    return CurrentCommissioner().DiscoverCommissionableNodes(filter);
}

CHIP_ERROR PairingCommand::Unpair(NodeId remoteId)
{
    mCurrentFabricRemover = Platform::MakeUnique<Controller::CurrentFabricRemover>(&CurrentCommissioner());
    return mCurrentFabricRemover->RemoveCurrentFabric(remoteId, &mCurrentFabricRemoveCallback);
}

void PairingCommand::OnStatusUpdate(DevicePairingDelegate::Status status)
{
    switch (status)
    {
    case DevicePairingDelegate::Status::SecurePairingSuccess:
        ChipLogProgress(chipTool, "Secure Pairing Success");
        ChipLogProgress(chipTool, "CASE establishment successful");
        break;
    case DevicePairingDelegate::Status::SecurePairingFailed:
        ChipLogError(chipTool, "Secure Pairing Failed");
        SetCommandExitStatus(CHIP_ERROR_INCORRECT_STATE);
        break;
    }
}

void PairingCommand::OnPairingComplete(CHIP_ERROR err)
{
    if (err == CHIP_NO_ERROR)
    {
        ChipLogProgress(chipTool, "Pairing Success");
        ChipLogProgress(chipTool, "PASE establishment successful");
        if (mPairingMode == PairingMode::CodePaseOnly || mPaseOnly.ValueOr(false))
        {
            SetCommandExitStatus(err);
        }
    }
    else
    {
        ChipLogProgress(chipTool, "Pairing Failure: %s", ErrorStr(err));
    }

    if (err != CHIP_NO_ERROR)
    {
        SetCommandExitStatus(err);
    }
}

void PairingCommand::OnPairingDeleted(CHIP_ERROR err)
{
    if (err == CHIP_NO_ERROR)
    {
        ChipLogProgress(chipTool, "Pairing Deleted Success");
    }
    else
    {
        ChipLogProgress(chipTool, "Pairing Deleted Failure: %s", ErrorStr(err));
    }

    SetCommandExitStatus(err);
}

namespace {

// Constants
constexpr uint32_t kRpcTimeoutMs     = 1000;
constexpr uint32_t kDefaultChannelId = 1;

struct RequestOptionsContext
{
    RequestOptionsContext(uint64_t fabricId, TransactionType transactionType) :
        mAnchorFabricId(fabricId), mTransactionType(transactionType), mNodeId(chip::kUndefinedNodeId), mCsrLen(0)
    {
        memset(mCsrBytes, 0, sizeof(mCsrBytes));
    }

    RequestOptionsContext(uint64_t fabricId, TransactionType transactionType, const uint8_t * csrData, size_t csrLen,
                          uint64_t nodeId = chip::kUndefinedNodeId) :
        mAnchorFabricId(fabricId),
        mTransactionType(transactionType), mNodeId(nodeId), mCsrLen(csrLen)
    {
        memset(mCsrBytes, 0, sizeof(mCsrBytes));
        if (csrData && csrLen > 0 && csrLen <= sizeof(mCsrBytes))
        {
            memcpy(mCsrBytes, csrData, csrLen);
        }
        else
        {
            // Keep the length consistent with the bytes actually stored, so the signing paths never
            // build a ByteSpan longer than mCsrBytes.
            mCsrLen = 0;
        }
    }

    uint64_t mAnchorFabricId;
    TransactionType mTransactionType;
    uint64_t mNodeId;
    // CROSS_SIGNED_ICAC / DEVICE_NOC: RequestOptions.request_id, echoed in Response.request_id so
    // JFA-B can match the reply to its request.
    uint32_t mRequestId = 0;
    // Sized from the generated nanopb field, so it always matches the csr_bytes max_size declared in
    // joint_fabric_service.options (600 bytes) and accepts every CSR the RPC can carry.
    uint8_t mCsrBytes[sizeof(RequestOptions{}.csr_bytes.bytes)];
    size_t mCsrLen;
};

::pw_rpc::nanopb::JointFabric::Client rpcClient(chip::rpc::client::GetDefaultRpcClient(), kDefaultChannelId);

std::mutex responseMutex;
std::condition_variable responseCv;
bool responseReceived = false;
// Id of the RPC call the current wait belongs to. Each send gets a new id and its completion
// callback carries that id, so a late completion of an earlier (timed-out) call is ignored.
uint32_t responseCallId                                = 0;
CHIP_ERROR responseError                               = CHIP_NO_ERROR;
CredentialIssuerCommands * pkiProviderCredentialIssuer = nullptr;

// Clear the completion state before an RPC is sent. This must happen before the call is started:
// the completion can arrive on the RPC client thread before WaitForResponse() takes the lock, and
// clearing the state there would discard it and cause a false timeout.
// Returns the id of the new call; pass it to MakeTransferDoneCallback() for that call.
static uint32_t ResetResponseState()
{
    std::lock_guard<std::mutex> lock(responseMutex);
    responseReceived = false;
    responseError    = CHIP_NO_ERROR;
    return ++responseCallId;
}

// By passing the `call` parameter into WaitForResponse we are explicitly trying to insure the caller takes into consideration that
// the lifetime of the `call` object when calling WaitForResponse
// The caller must call ResetResponseState() before starting the call.
template <typename CallType>
CHIP_ERROR WaitForResponse(CallType & call)
{
    std::unique_lock<std::mutex> lock(responseMutex);

    if (responseCv.wait_for(lock, std::chrono::milliseconds(kRpcTimeoutMs), [] { return responseReceived; }))
    {
        return responseError;
    }
    else
    {
        return CHIP_ERROR_TIMEOUT;
    }
}

// Callback function to be called when the RPC response is received
void OnRPCTransferDone(uint32_t callId, ::pw::Status status)
{
    std::lock_guard<std::mutex> lock(responseMutex);
    if (callId != responseCallId)
    {
        // Completion of an earlier call whose wait already timed out: it must not satisfy the
        // wait of the call that is in flight now.
        ChipLogError(JointFabric, "OnRPCTransferDone: ignoring late completion of call %u (current %u), status %d",
                     static_cast<unsigned>(callId), static_cast<unsigned>(responseCallId), status.code());
        return;
    }
    responseReceived = true;
    // Keep Unavailable distinct: JFA-B returns it for an ownership transfer while another
    // finalization or a device migration holds its reservation, and the caller reports it as busy.
    if (status.ok())
    {
        responseError = CHIP_NO_ERROR;
    }
    else if (status.IsUnavailable())
    {
        responseError = CHIP_ERROR_BUSY;
    }
    else
    {
        responseError = CHIP_ERROR_INTERNAL;
    }
    responseCv.notify_one();

    if (status.ok())
    {
        ChipLogProgress(JointFabric, "OnRPCTransferDone RPC call succeeded!");
    }
    else
    {
        ChipLogProgress(JointFabric, "OnRPCTransferDone RPC call failed with status: %d\n", status.code());
    }
}

// Completion callback bound to one call id (see ResetResponseState()).
static auto MakeTransferDoneCallback(uint32_t callId)
{
    return [callId](const _pw_protobuf_Empty &, ::pw::Status status) { OnRPCTransferDone(callId, status); };
}

static void GenerateReplyWork(intptr_t arg)
{
    CHIP_ERROR err = CHIP_ERROR_INTERNAL;
    uint8_t buf[kMaxDERCertLength];
    MutableByteSpan generatedCertificate(buf, kMaxDERCertLength);
    Response rsp = Response_init_zero;

    // The pigweed client call object must outlive its completion callback. If it is a stack local,
    // it is destroyed at scope exit right after WaitForResponse() returns; because OnRPCTransferDone
    // signals the condition variable from inside the pw_rpc callback (while pw_rpc still counts the
    // callback as executing), WaitForResponse() wakes and the local is torn down while its own
    // callback is still in flight. That trips the pw_rpc "a callback attempted to destroy its own
    // call object" deadlock guard (pw_rpc/call.cc:136) -> chipDie -> abort.
    //
    // Give the call static storage so it is never destroyed at scope exit; the next transaction
    // reassigns it via MoveFrom instead of destroying it mid-callback. A call whose wait timed out
    // may still complete later: its callback carries its own call id, so it cannot satisfy the
    // wait of a later call (see ResetResponseState()).
    static ::pw::rpc::NanopbUnaryReceiver<::pw_protobuf_Empty> call;

    RequestOptionsContext * request = reinterpret_cast<RequestOptionsContext *>(arg);
    VerifyOrExit(request, ChipLogError(JointFabric, "GenerateReplyWork: invalid request"));
    VerifyOrExit(pkiProviderCredentialIssuer, ChipLogError(JointFabric, "GenerateReplyWork: no PKI provider"));

    switch (request->mTransactionType)
    {
    case TransactionType::TransactionType_ICAC_CSR: {
        err = (static_cast<ExampleCredentialIssuerCommands *>(pkiProviderCredentialIssuer))->GenerateIcacCsr(generatedCertificate);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "GenerateIcacCsr failed");
        }
        break;
    }
    case TransactionType::TransactionType_CROSS_SIGNED_ICAC: {
        chip::ByteSpan csrSpan(request->mCsrBytes, request->mCsrLen);
        err = (static_cast<ExampleCredentialIssuerCommands *>(pkiProviderCredentialIssuer))
                  ->SignICAC(csrSpan, request->mAnchorFabricId, generatedCertificate);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "SignICAC failed");
        }
        break;
    }
    case TransactionType::TransactionType_DEVICE_NOC: {
        chip::ByteSpan csrSpan(request->mCsrBytes, request->mCsrLen);
        ChipLogProgress(JointFabric,
                        "GenerateReplyWork: DEVICE_NOC anchorFabricId=0x%016" PRIx64 " nodeId=0x%016" PRIx64 " csrLen=%u",
                        request->mAnchorFabricId, request->mNodeId, static_cast<unsigned>(request->mCsrLen));
        err = (static_cast<ExampleCredentialIssuerCommands *>(pkiProviderCredentialIssuer))
                  ->SignDeviceNOC(csrSpan, request->mAnchorFabricId, request->mNodeId, generatedCertificate);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "SignDeviceNOC failed: %" CHIP_ERROR_FORMAT, err.Format());
        }
        break;
    }

    default: {

        err = CHIP_ERROR_INVALID_ARGUMENT;
        break;
    }
    }
    rsp.transaction_type = request->mTransactionType;
    rsp.request_id       = request->mRequestId;
    if (err != CHIP_NO_ERROR)
    {
        // A signing request has a JFA-B caller waiting for this id: send it the error so it ends the
        // wait now instead of timing out. Other requests keep the no-reply behavior.
        VerifyOrExit(request->mTransactionType == TransactionType::TransactionType_CROSS_SIGNED_ICAC ||
                         request->mTransactionType == TransactionType::TransactionType_DEVICE_NOC,
                     ChipLogError(JointFabric, "GenerateReplyWork: invalid request"));
        rsp.status = err.AsInteger();
        ChipLogError(JointFabric, "GenerateReplyWork: sending failure reply for request %u: %" CHIP_ERROR_FORMAT,
                     static_cast<unsigned>(request->mRequestId), err.Format());
    }
    else
    {
        memcpy(rsp.response_bytes.bytes, generatedCertificate.data(), generatedCertificate.size());
        rsp.response_bytes.size = (short unsigned int) generatedCertificate.size();
    }

    // For DEVICE_NOC, also return the cross-signed ICAC, Fabric-A RCAC and Fabric-A IPK that were
    // saved when the JF materials were pushed. JFA-B uses these to populate AddNOC/AddTrustedRoot.
    if (err == CHIP_NO_ERROR && request->mTransactionType == TransactionType::TransactionType_DEVICE_NOC)
    {
        ExampleCredentialIssuerCommands * issuer = static_cast<ExampleCredentialIssuerCommands *>(pkiProviderCredentialIssuer);
        if (issuer->HasJFMaterials())
        {
            chip::ByteSpan icac = issuer->GetJFMaterialsICAC();
            chip::ByteSpan rcac = issuer->GetJFMaterialsRCAC();
            chip::ByteSpan ipk  = issuer->GetJFMaterialsIPK();

            if (icac.size() <= sizeof(rsp.icac_bytes.bytes))
            {
                memcpy(rsp.icac_bytes.bytes, icac.data(), icac.size());
                rsp.icac_bytes.size = (short unsigned int) icac.size();
            }
            if (rcac.size() <= sizeof(rsp.rcac_bytes.bytes))
            {
                memcpy(rsp.rcac_bytes.bytes, rcac.data(), rcac.size());
                rsp.rcac_bytes.size = (short unsigned int) rcac.size();
            }
            if (ipk.size() <= sizeof(rsp.ipk_bytes.bytes))
            {
                memcpy(rsp.ipk_bytes.bytes, ipk.data(), ipk.size());
                rsp.ipk_bytes.size = (short unsigned int) ipk.size();
            }
            ChipLogProgress(JointFabric, "GenerateReplyWork: DEVICE_NOC returning ICAC=%u, RCAC=%u, IPK=%u bytes",
                            static_cast<unsigned>(icac.size()), static_cast<unsigned>(rcac.size()),
                            static_cast<unsigned>(ipk.size()));
        }
        else
        {
            ChipLogError(JointFabric, "GenerateReplyWork: DEVICE_NOC but no JF materials available");
        }
    }

    {
        const uint32_t callId = ResetResponseState();
        call                  = rpcClient.ResponseStream(rsp, MakeTransferDoneCallback(callId));
    }

    VerifyOrExit(call.active(), ChipLogError(JointFabric, "GenerateReplyWork: stream error"));
    VerifyOrExit(CHIP_NO_ERROR == WaitForResponse(call), ChipLogError(JointFabric, "GenerateReplyWork: stream error"));

exit:
    if (request)
    {
        Platform::Delete(request);
    }
}

// JF materials pushed by JFA-B (JF_MATERIALS transaction), copied out of the RPC buffer so they can
// be installed on the Matter platform thread (the same thread that runs GenerateNOCChain).
struct JFMaterialsContext
{
    uint8_t mICAC[sizeof(RequestOptions{}.icac_bytes.bytes)];
    size_t mICACLen = 0;
    uint8_t mRCAC[sizeof(RequestOptions{}.rcac_bytes.bytes)];
    size_t mRCACLen = 0;
    uint8_t mIPK[sizeof(RequestOptions{}.ipk_bytes.bytes)];
    size_t mIPKLen = 0;
    // Echoed in the acknowledgment so JFA-B can match it to its push.
    uint32_t mRequestId = 0;
};

// Install the JF materials and acknowledge the result to JFA-B. JFA-B treats the materials as
// active only after it receives a successful acknowledgment, so JFC-B must not report success
// before the credential issuer actually holds them.
static void InstallJFMaterialsWork(intptr_t arg)
{
    // Static storage for the same pw_rpc call.cc:136 reason documented in GenerateReplyWork.
    static ::pw::rpc::NanopbUnaryReceiver<::pw_protobuf_Empty> call;

    JFMaterialsContext * ctx = reinterpret_cast<JFMaterialsContext *>(arg);
    CHIP_ERROR err           = CHIP_ERROR_INCORRECT_STATE;
    Response rsp             = Response_init_zero;

    VerifyOrExit(ctx != nullptr, ChipLogError(JointFabric, "InstallJFMaterialsWork: invalid context"));

    if (pkiProviderCredentialIssuer != nullptr)
    {
        err = (static_cast<ExampleCredentialIssuerCommands *>(pkiProviderCredentialIssuer))
                  ->SetJFMaterials(ByteSpan(ctx->mICAC, ctx->mICACLen), ByteSpan(ctx->mRCAC, ctx->mRCACLen),
                                   ByteSpan(ctx->mIPK, ctx->mIPKLen));
    }
    else
    {
        ChipLogError(JointFabric, "InstallJFMaterialsWork: no PKI provider");
    }

    if (err == CHIP_NO_ERROR)
    {
        ChipLogProgress(JointFabric, "InstallJFMaterialsWork: JF materials installed, acknowledging to JFA-B");
    }
    else
    {
        ChipLogError(JointFabric, "InstallJFMaterialsWork: installation failed: %" CHIP_ERROR_FORMAT, err.Format());
    }

    // Acknowledge with a 1-byte status: 0 = installed, non-zero = installation failed.
    rsp.transaction_type        = TransactionType::TransactionType_JF_MATERIALS;
    rsp.response_bytes.bytes[0] = (err == CHIP_NO_ERROR) ? 0 : 1;
    rsp.response_bytes.size     = 1;
    rsp.request_id              = (ctx != nullptr) ? ctx->mRequestId : 0;

    {
        const uint32_t callId = ResetResponseState();
        call                  = rpcClient.ResponseStream(rsp, MakeTransferDoneCallback(callId));
    }
    VerifyOrExit(call.active(), ChipLogError(JointFabric, "InstallJFMaterialsWork: stream error"));
    VerifyOrExit(CHIP_NO_ERROR == WaitForResponse(call), ChipLogError(JointFabric, "InstallJFMaterialsWork: stream error"));

exit:
    if (ctx != nullptr)
    {
        Platform::Delete(ctx);
    }
}

// Discard the JF materials and acknowledge to JFA-B, which keeps the clear pending (and retries it)
// until this acknowledgment arrives. Runs on the Matter platform thread, like the installation.
static void ClearJFMaterialsWork(intptr_t arg)
{
    // Static storage for the same pw_rpc call.cc:136 reason documented in GenerateReplyWork.
    static ::pw::rpc::NanopbUnaryReceiver<::pw_protobuf_Empty> call;

    const uint32_t requestId = static_cast<uint32_t>(arg);
    Response rsp             = Response_init_zero;
    bool cleared             = false;

    if (pkiProviderCredentialIssuer != nullptr)
    {
        // Report success only when the persisted record is gone too, so JFA-B retries otherwise.
        CHIP_ERROR err = (static_cast<ExampleCredentialIssuerCommands *>(pkiProviderCredentialIssuer))->ClearJFMaterials();
        cleared        = (err == CHIP_NO_ERROR);
        if (cleared)
        {
            ChipLogProgress(JointFabric, "ClearJFMaterialsWork: JF materials cleared, acknowledging to JFA-B");
        }
        else
        {
            ChipLogError(JointFabric, "ClearJFMaterialsWork: clear failed: %" CHIP_ERROR_FORMAT ", reporting failure to JFA-B",
                         err.Format());
        }
    }
    else
    {
        ChipLogError(JointFabric, "ClearJFMaterialsWork: no PKI provider");
    }

    // Acknowledge with a 1-byte status: 0 = cleared, non-zero = failed.
    rsp.transaction_type        = TransactionType::TransactionType_CLEAR_JF_MATERIALS;
    rsp.response_bytes.bytes[0] = cleared ? 0 : 1;
    rsp.response_bytes.size     = 1;
    rsp.request_id              = requestId;

    {
        const uint32_t callId = ResetResponseState();
        call                  = rpcClient.ResponseStream(rsp, MakeTransferDoneCallback(callId));
    }
    VerifyOrReturn(call.active(), ChipLogError(JointFabric, "ClearJFMaterialsWork: stream error"));
    VerifyOrReturn(CHIP_NO_ERROR == WaitForResponse(call), ChipLogError(JointFabric, "ClearJFMaterialsWork: stream error"));
}

void OnGetStreamOnNext(const RequestOptions & requestOptions)
{
    ChipLogProgress(JointFabric, "OnGetStreamOnNext, fabricId: %ld, transaction_type=%d, csr_bytes.size=%u, node_id=0x%016" PRIx64,
                    requestOptions.anchor_fabric_id, requestOptions.transaction_type,
                    static_cast<unsigned>(requestOptions.csr_bytes.size), requestOptions.node_id);

    RequestOptionsContext * options = nullptr;

    if (requestOptions.transaction_type == TransactionType_JF_MATERIALS)
    {
        // Install the JF materials on the platform thread and acknowledge the result to JFA-B,
        // which only starts treating new commissionees as Fabric-A devices after a successful ack.
        JFMaterialsContext * ctx = Platform::New<JFMaterialsContext>();
        if (ctx == nullptr)
        {
            ChipLogError(JointFabric, "OnGetStreamOnNext: no memory for JF materials");
            return;
        }
        ctx->mICACLen = requestOptions.icac_bytes.size;
        memcpy(ctx->mICAC, requestOptions.icac_bytes.bytes, ctx->mICACLen);
        ctx->mRCACLen = requestOptions.rcac_bytes.size;
        memcpy(ctx->mRCAC, requestOptions.rcac_bytes.bytes, ctx->mRCACLen);
        ctx->mIPKLen = requestOptions.ipk_bytes.size;
        memcpy(ctx->mIPK, requestOptions.ipk_bytes.bytes, ctx->mIPKLen);
        ctx->mRequestId = requestOptions.request_id;
        // On success the worker owns ctx. If the work is not scheduled, no acknowledgment is sent and
        // JFA-B ends its wait with a timeout, so only the context has to be freed here.
        CHIP_ERROR scheduleErr = DeviceLayer::PlatformMgr().ScheduleWork(InstallJFMaterialsWork, reinterpret_cast<intptr_t>(ctx));
        if (scheduleErr != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "OnGetStreamOnNext: scheduling JF materials installation failed: %" CHIP_ERROR_FORMAT,
                         scheduleErr.Format());
            Platform::Delete(ctx);
        }
        return;
    }

    if (requestOptions.transaction_type == TransactionType_CLEAR_JF_MATERIALS)
    {
        // Discard any JF materials stored in the credential issuer so stale credentials
        // cannot be used after a commissioning attempt that was aborted or failed its fail-safe,
        // then acknowledge the clear to JFA-B.
        TEMPORARY_RETURN_IGNORED DeviceLayer::PlatformMgr().ScheduleWork(ClearJFMaterialsWork,
                                                                         static_cast<intptr_t>(requestOptions.request_id));
        return;
    }

    if (requestOptions.transaction_type == TransactionType_CROSS_SIGNED_ICAC && requestOptions.csr_bytes.size > 0)
    {
        options = Platform::New<RequestOptionsContext>(requestOptions.anchor_fabric_id, requestOptions.transaction_type,
                                                       requestOptions.csr_bytes.bytes, requestOptions.csr_bytes.size);
        if (options != nullptr)
        {
            options->mRequestId = requestOptions.request_id;
        }
    }
    else if (requestOptions.transaction_type == TransactionType_DEVICE_NOC && requestOptions.csr_bytes.size > 0)
    {
        options = Platform::New<RequestOptionsContext>(requestOptions.anchor_fabric_id, requestOptions.transaction_type,
                                                       requestOptions.csr_bytes.bytes, requestOptions.csr_bytes.size,
                                                       requestOptions.node_id);
        if (options != nullptr)
        {
            options->mRequestId = requestOptions.request_id;
        }
    }
    else
    {
        options = Platform::New<RequestOptionsContext>(requestOptions.anchor_fabric_id, requestOptions.transaction_type);
        if (options != nullptr)
        {
            // Echoed in the reply so JFA-B can match it (for example an ICAC_CSR request).
            options->mRequestId = requestOptions.request_id;
        }
    }

    if (options)
    {
        // On success the worker owns options; otherwise free it here.
        CHIP_ERROR scheduleErr = DeviceLayer::PlatformMgr().ScheduleWork(GenerateReplyWork, reinterpret_cast<intptr_t>(options));
        if (scheduleErr != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "OnGetStreamOnNext: scheduling the reply failed: %" CHIP_ERROR_FORMAT, scheduleErr.Format());
            Platform::Delete(options);
        }
    }
}

void OnGetStreamOnDone(::pw::Status status)
{
    if (status.ok())
    {
        ChipLogProgress(JointFabric, "GetStream RPC successfully closed!");
    }
    else
    {
        ChipLogProgress(JointFabric, "GetStream RPC closed with error: %d\n", status.code());
    }
}

} // namespace

void PairingCommand::OnCommissioningComplete(NodeId nodeId, CHIP_ERROR err)
{
    if (err == CHIP_NO_ERROR)
    {
        if (mRegularDevice.ValueOr(false))
        {
            ChipLogProgress(JointFabric, "Device (nodeId=%ld) commissioned with success", nodeId);
        }
        else if (!mSkipCommissioningComplete.ValueOr(false))
        {
            err =
                CurrentCommissioner().GetConnectedDevice(nodeId, &mOnAnchorConnectedCallback, &mOnAnchorConnectionFailureCallback);
            if (err == CHIP_NO_ERROR)
            {
                // The anchor callbacks set the exit status.
                return;
            }
            ChipLogError(JointFabric, "Failed to connect to the Anchor Administrator: %" CHIP_ERROR_FORMAT, err.Format());
        }
        else
        {
            OwnershipContext request;

            memset(&request, 0, sizeof(request));
            request.node_id = nodeId;
            request.jcm     = mJCM.ValueOr(false);

            if (mJCM.ValueOr(false))
            {
                Credentials::P256PublicKeySpan adminICACPKSpan;

                JCMDeviceCommissioner & commissioner = static_cast<JCMDeviceCommissioner &>(CurrentCommissioner());
                JCMTrustVerificationInfo & info      = commissioner.GetTrustVerificationInfo();
                /* extract and save the public key of the peer Admin ICAC */
                err = Credentials::ExtractPublicKeyFromChipCert(info.adminICAC.Span(), adminICACPKSpan);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(Controller, "Joint Commissioning Method Error parsing adminICAC Public Key");
                    SetCommandExitStatus(err);
                    return;
                }

                memcpy(request.trustedIcacPublicKeyB.bytes, adminICACPKSpan.data(), adminICACPKSpan.size());
                request.trustedIcacPublicKeyB.size = Crypto::kP256_PublicKey_Length;

                request.peerAdminJFAdminClusterEndpointId = info.adminEndpointId;
            }

            // Tell JFA which fabric this node was actually commissioned into, so it does not have to
            // infer it from its own (possibly already changed) JCM state at finalization time. Use the
            // fabric recorded when the node's NOC was issued (Fabric A if JF materials were in use at
            // that moment, else the local fabric). There is no fallback: the commissioner's current
            // fabric may have changed since issuance (JF materials installed or cleared), so if no
            // record exists for this node the transfer is aborted instead of reporting a guess.
            CompressedFabricId commissionedCfid = kUndefinedCompressedFabricId;
            CHIP_ERROR cfidErr                  = CHIP_ERROR_INCORRECT_STATE;
            if (mCredIssuerCmds != nullptr)
            {
                cfidErr = static_cast<ExampleCredentialIssuerCommands *>(mCredIssuerCmds)
                              ->GetIssuedFabricRecord()
                              .ResolveForOwnershipTransfer(nodeId, commissionedCfid);
            }
            if (cfidErr != CHIP_NO_ERROR)
            {
                ChipLogError(JointFabric, "RPC: OwnershipTransfer aborted, no issued-fabric record for node 0x" ChipLogFormatX64,
                             ChipLogValueX64(nodeId));
                SetCommandExitStatus(CHIP_ERROR_INCORRECT_STATE);
                return;
            }
            request.compressed_fabric_id = commissionedCfid;

            // Static storage so the call object is not destroyed at scope exit while its own
            // OnRPCTransferDone callback is still executing (same pw_rpc call.cc:136 deadlock-guard
            // crash as in GenerateReplyWork). The call id binds the completion to this call.
            static ::pw::rpc::NanopbUnaryReceiver<::pw_protobuf_Empty> call;
            const uint32_t callId = ResetResponseState();
            call                  = rpcClient.TransferOwnership(request, MakeTransferDoneCallback(callId));
            if (!call.active())
            {

                // The RPC call was not sent. This could occur due to, for example, an invalid channel ID. Handle as an error.
                ChipLogError(JointFabric, "RPC: OwnershipTransfer Call Error");
                SetCommandExitStatus(CHIP_ERROR_SHUT_DOWN);
                return;
            }

            err = WaitForResponse(call);
            if (err == CHIP_ERROR_BUSY)
            {
                // JFA-B is finalizing another device or migrating devices and did not accept this
                // transfer. JFC-B does not retry it: the device is not finalized and its fail-safe
                // rolls the commissioning back, so the pairing has to be run again later.
                ChipLogError(JointFabric,
                             "Joint Commissioning Method (nodeId=%ld) failed: JFA-B is busy (another transfer or a device "
                             "migration is running), run the pairing again later",
                             nodeId);
            }
            else if (err == CHIP_ERROR_TIMEOUT)
            {
                ChipLogError(JointFabric, "OwnershipTransfer (nodeId=" ChipLogFormatX64 ") failed: %" CHIP_ERROR_FORMAT,
                             ChipLogValueX64(nodeId), err.Format());
            }
            else if (err != CHIP_NO_ERROR)
            {
                ChipLogError(
                    JointFabric,
                    "Joint Commissioning Method (nodeId=%ld) failed: JFA-B rejected the OwnershipTransfer: %" CHIP_ERROR_FORMAT,
                    nodeId, err.Format());
            }
        }
    }
    else
    {
        // When ICD device commissioning fails, the ICDClientInfo stored in OnICDRegistrationComplete needs to be removed.
        if (mDeviceIsICD)
        {
            CHIP_ERROR deleteEntryError =
                CHIPCommand::sICDClientStorage.DeleteEntry(ScopedNodeId(mNodeId, CurrentCommissioner().GetFabricIndex()));
            if (deleteEntryError != CHIP_NO_ERROR)
            {
                ChipLogError(chipTool, "Failed to delete ICD entry: %s", ErrorStr(err));
            }
        }
        ChipLogProgress(chipTool, "Device commissioning Failure: %s", ErrorStr(err));
    }

    SetCommandExitStatus(err);
}

CHIP_ERROR PairingCommand::FinishAnchorCommissioning(NodeId nodeId)
{
    ChipLogProgress(JointFabric, "Anchor Administrator (nodeId=%ld) commissioned with success", nodeId);
    TEMPORARY_RETURN_IGNORED SetAnchorNodeId(nodeId);

    _pw_protobuf_Empty request;

    ::pw::rpc::NanopbClientReader<::RequestOptions> localStream =
        rpcClient.GetStream(request, OnGetStreamOnNext, OnGetStreamOnDone);
    if (!localStream.active())
    {
        ChipLogError(JointFabric, "RPC: Opening GetStream Error");
        return CHIP_ERROR_SHUT_DOWN;
    }
    rpcGetStream                = std::move(localStream);
    pkiProviderCredentialIssuer = mCredIssuerCmds;
    return CHIP_NO_ERROR;
}

void PairingCommand::OnAnchorConnected(void * context, Messaging::ExchangeManager & exchangeMgr,
                                       const SessionHandle & sessionHandle)
{
    // jf-admin-app serves the Joint Fabric Datastore cluster on endpoint 1.
    constexpr EndpointId kAnchorDatastoreEndpointId = 1;

    auto * command = static_cast<PairingCommand *>(context);

    uint8_t ipk[Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES];
    MutableByteSpan ipkSpan(ipk);
    CHIP_ERROR err = static_cast<ExampleCredentialIssuerCommands *>(command->mCredIssuerCmds)->GetIpkEpochKey(ipkSpan);
    if (err == CHIP_NO_ERROR)
    {
        app::Clusters::JointFabricDatastore::Commands::AddKeySet::Type request;
        auto & keySet                 = request.groupKeySet;
        keySet.groupKeySetID          = 0;
        keySet.groupKeySecurityPolicy = app::Clusters::JointFabricDatastore::DatastoreGroupKeySecurityPolicyEnum::kTrustFirst;
        keySet.epochKey0.SetNonNull(ipkSpan);
        keySet.epochStartTime0.SetNonNull(static_cast<uint64_t>(0));
        keySet.epochKey1.SetNull();
        keySet.epochStartTime1.SetNull();
        keySet.epochKey2.SetNull();
        keySet.epochStartTime2.SetNull();

        Controller::ClusterBase cluster(exchangeMgr, sessionHandle, kAnchorDatastoreEndpointId);
        err = cluster.InvokeCommand(request, command, OnAnchorIpkWritten, OnAnchorIpkWriteFailed);
    }
    Crypto::ClearSecretData(ipk, sizeof(ipk));

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "Failed to write the IPK to the Anchor Administrator: %" CHIP_ERROR_FORMAT, err.Format());
        command->SetCommandExitStatus(err);
    }
}

void PairingCommand::OnAnchorConnectionFailure(void * context, const ScopedNodeId & peerId, CHIP_ERROR error)
{
    ChipLogError(JointFabric, "Failed to connect to the Anchor Administrator: %" CHIP_ERROR_FORMAT, error.Format());
    static_cast<PairingCommand *>(context)->SetCommandExitStatus(error);
}

void PairingCommand::OnAnchorIpkWritten(void * context, const app::DataModel::NullObjectType &)
{
    auto * command = static_cast<PairingCommand *>(context);
    command->SetCommandExitStatus(command->FinishAnchorCommissioning(command->mNodeId));
}

void PairingCommand::OnAnchorIpkWriteFailed(void * context, CHIP_ERROR error)
{
    ChipLogError(JointFabric, "The Anchor Administrator rejected the IPK: %" CHIP_ERROR_FORMAT, error.Format());
    static_cast<PairingCommand *>(context)->SetCommandExitStatus(error);
}

void PairingCommand::OnReadCommissioningInfo(const Controller::ReadCommissioningInfo & info)
{
    ChipLogProgress(AppServer, "OnReadCommissioningInfo - vendorId=0x%04X productId=0x%04X", info.basic.vendorId,
                    info.basic.productId);

    // The string in CharSpan received from the device is not null-terminated, we use std::string here for coping and
    // appending a numm-terminator at the end of the string.
    std::string userActiveModeTriggerInstruction;

    // Note: the callback doesn't own the buffer, should make a copy if it will be used it later.
    if (info.icd.userActiveModeTriggerInstruction.size() != 0)
    {
        userActiveModeTriggerInstruction =
            std::string(info.icd.userActiveModeTriggerInstruction.data(), info.icd.userActiveModeTriggerInstruction.size());
    }

    if (info.icd.userActiveModeTriggerHint.HasAny())
    {
        ChipLogProgress(AppServer, "OnReadCommissioningInfo - LIT UserActiveModeTriggerHint=0x%08x",
                        info.icd.userActiveModeTriggerHint.Raw());
        ChipLogProgress(AppServer, "OnReadCommissioningInfo - LIT UserActiveModeTriggerInstruction=%s",
                        userActiveModeTriggerInstruction.c_str());
    }
    ChipLogProgress(AppServer, "OnReadCommissioningInfo ICD - IdleModeDuration=%u activeModeDuration=%u activeModeThreshold=%u",
                    info.icd.idleModeDuration, info.icd.activeModeDuration, info.icd.activeModeThreshold);
}

void PairingCommand::OnICDRegistrationComplete(ScopedNodeId nodeId, uint32_t icdCounter)
{
    char icdSymmetricKeyHex[Crypto::kAES_CCM128_Key_Length * 2 + 1];

    TEMPORARY_RETURN_IGNORED Encoding::BytesToHex(mICDSymmetricKey.Value().data(), mICDSymmetricKey.Value().size(),
                                                  icdSymmetricKeyHex, sizeof(icdSymmetricKeyHex),
                                                  Encoding::HexFlags::kNullTerminate);

    app::ICDClientInfo clientInfo;
    clientInfo.check_in_node     = ScopedNodeId(mICDCheckInNodeId.Value(), nodeId.GetFabricIndex());
    clientInfo.peer_node         = nodeId;
    clientInfo.monitored_subject = mICDMonitoredSubject.Value();
    clientInfo.start_icd_counter = icdCounter;

    CHIP_ERROR err = CHIPCommand::sICDClientStorage.SetKey(clientInfo, mICDSymmetricKey.Value());
    if (err == CHIP_NO_ERROR)
    {
        err = CHIPCommand::sICDClientStorage.StoreEntry(clientInfo);
    }

    if (err != CHIP_NO_ERROR)
    {
        CHIPCommand::sICDClientStorage.RemoveKey(clientInfo);
        ChipLogError(chipTool, "Failed to persist symmetric key for " ChipLogFormatX64 ": %s", ChipLogValueX64(nodeId.GetNodeId()),
                     err.AsString());
        SetCommandExitStatus(err);
        return;
    }

    mDeviceIsICD = true;

    ChipLogProgress(chipTool, "Saved ICD Symmetric key for " ChipLogFormatX64, ChipLogValueX64(nodeId.GetNodeId()));
    ChipLogProgress(chipTool,
                    "ICD Registration Complete for device " ChipLogFormatX64 " / Check-In NodeID: " ChipLogFormatX64
                    " / Monitored Subject: " ChipLogFormatX64 " / Symmetric Key: %s / ICDCounter %u",
                    ChipLogValueX64(nodeId.GetNodeId()), ChipLogValueX64(mICDCheckInNodeId.Value()),
                    ChipLogValueX64(mICDMonitoredSubject.Value()), icdSymmetricKeyHex, icdCounter);
}

void PairingCommand::OnICDStayActiveComplete(ScopedNodeId deviceId, uint32_t promisedActiveDuration)
{
    ChipLogProgress(chipTool, "ICD Stay Active Complete for device " ChipLogFormatX64 " / promisedActiveDuration: %u",
                    ChipLogValueX64(deviceId.GetNodeId()), promisedActiveDuration);
}

void PairingCommand::OnDiscoveredDevice(const Dnssd::CommissionNodeData & nodeData)
{
    // Ignore nodes with closed commissioning window
    VerifyOrReturn(nodeData.commissioningMode != to_underlying(Dnssd::CommissioningMode::kDisabled));

    if (mJCM.ValueOr(false) && nodeData.commissioningMode != to_underlying(Dnssd::CommissioningMode::kEnabledJointFabric))
    {
        ChipLogProgress(chipTool, "Skipping device with commissioning mode %u", nodeData.commissioningMode);
        return; // Skip nodes that do not match the JCM commissioning mode.
    }

    auto & resolutionData = nodeData;

    const uint16_t port = resolutionData.port;
    char buf[Inet::IPAddress::kMaxStringLength];
    resolutionData.ipAddress[0].ToString(buf);
    ChipLogProgress(chipTool, "Discovered Device: %s:%u", buf, port);

    // Stop Mdns discovery.
    auto err = CurrentCommissioner().StopCommissionableDiscovery();

    // Some platforms does not implement a mechanism to stop mdns browse, so
    // we just ignore CHIP_ERROR_NOT_IMPLEMENTED instead of bailing out.
    if (CHIP_NO_ERROR != err && CHIP_ERROR_NOT_IMPLEMENTED != err)
    {
        SetCommandExitStatus(err);
        return;
    }

    CurrentCommissioner().RegisterDeviceDiscoveryDelegate(nullptr);

    auto interfaceId = resolutionData.ipAddress[0].IsIPv6LinkLocal() ? resolutionData.interfaceId : Inet::InterfaceId::Null();
    auto peerAddress = PeerAddress::UDP(resolutionData.ipAddress[0], port, interfaceId);
    err              = Pair(mNodeId, peerAddress);
    if (CHIP_NO_ERROR != err)
    {
        SetCommandExitStatus(err);
    }
}

void PairingCommand::OnCurrentFabricRemove(void * context, NodeId nodeId, CHIP_ERROR err)
{
    PairingCommand * command = reinterpret_cast<PairingCommand *>(context);
    VerifyOrReturn(command != nullptr, ChipLogError(chipTool, "OnCurrentFabricRemove: context is null"));

    if (err == CHIP_NO_ERROR)
    {
        ChipLogProgress(chipTool, "Device unpair completed with success: " ChipLogFormatX64, ChipLogValueX64(nodeId));
    }
    else
    {
        ChipLogProgress(chipTool, "Device unpair Failure: " ChipLogFormatX64 " %s", ChipLogValueX64(nodeId), ErrorStr(err));
    }

    command->SetCommandExitStatus(err);
}

Optional<uint16_t> PairingCommand::FailSafeExpiryTimeoutSecs() const
{
    // We don't need to set additional failsafe timeout as we don't ask the final user if he wants to continue
    return Optional<uint16_t>();
}

void PairingCommand::OnDeviceAttestationCompleted(Controller::DeviceCommissioner * deviceCommissioner, DeviceProxy * device,
                                                  const Credentials::DeviceAttestationVerifier::AttestationDeviceInfo & info,
                                                  Credentials::AttestationVerificationResult attestationResult)
{
    // Bypass attestation verification, continue with success
    auto err = deviceCommissioner->ContinueCommissioningAfterDeviceAttestation(
        device, Credentials::AttestationVerificationResult::kSuccess);
    if (CHIP_NO_ERROR != err)
    {
        SetCommandExitStatus(err);
    }
}

void PairingCommand::OnProgressUpdate(JCMTrustVerificationStateMachine & stateMachine, JCMTrustVerificationStage stage,
                                      JCMTrustVerificationInfo & info, JCMTrustVerificationError error)
{
    mRemoteAdminTrustedRoot = info.adminRCAC.Span();
    ChipLogProgress(Controller, "JCM: Trust Verification progress: %d", static_cast<int>(stage));
}

void PairingCommand::OnAskUserForConsent(JCMTrustVerificationStateMachine & stateMachine, JCMTrustVerificationInfo & info)
{
    ChipLogProgress(Controller, "Asking user for consent for vendor ID: %u", info.adminVendorId);

    stateMachine.ContinueAfterUserConsent(true);
}

// TODO: Complete DCL lookup implementation
CHIP_ERROR PairingCommand::OnLookupOperationalTrustAnchor(VendorId vendorID, CertificateKeyId & subjectKeyId,
                                                          ByteSpan & globallyTrustedRootSpan)
{
    CHIP_ERROR err = CHIP_NO_ERROR;

    // Perform DCL Lookup https://zigbee-alliance.github.io/distributed-compliance-ledger/#/Query/NocCertificatesByVidAndSkid
    // temporarily return the already known remote admin trusted root certificate
    globallyTrustedRootSpan = mRemoteAdminTrustedRoot;

    return err;
}
