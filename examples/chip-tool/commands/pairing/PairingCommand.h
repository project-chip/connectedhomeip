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

#pragma once

#include "../common/CHIPCommand.h"
#include <controller/CommissioningDelegate.h>
#include <controller/CurrentFabricRemover.h>
#include <controller/NetworkIdentityManagementRegistrar.h>

#include <commands/common/CredentialIssuerCommands.h>
#include <lib/support/Span.h>
#include <lib/support/ThreadOperationalDataset.h>

#include <app/CommandSender.h>
#include <clusters/CommissioningProxy/Enums.h>
#include <controller/CHIPDeviceControllerSystemState.h>
#include <lib/support/BitMask.h>
#include <transport/Session.h>
#include <transport/raw/ProxyTransport.h>

#include <optional>
#include <thread>
#include <vector>

enum class PairingMode
{
    None,
    Code,
    CodePaseOnly,
    Ble,
    SoftAP,
#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
    WiFiPAF,
#endif
    AlreadyDiscovered,
    AlreadyDiscoveredByIndex,
    AlreadyDiscoveredByIndexWithCode,
    OnNetwork,
    Nfc,
    Proxy, ///< Commission via a Commissioning Proxy (ProxyMessageRequest/Response tunnel)
#if CHIP_SUPPORT_THREAD_MESHCOP
    ThreadMeshcop,
#endif
};

enum class PairingNetworkType
{
    None,
    WiFi,
    Thread,
    WiFiOrThread,
};

class PairingCommand : public CHIPCommand,
                       public chip::Controller::DevicePairingDelegate,
                       public chip::Controller::DeviceDiscoveryDelegate,
                       public chip::Credentials::DeviceAttestationDelegate,
                       public chip::Transport::ProxyTransportDelegate,
                       public chip::app::CommandSender::Callback
{
public:
    PairingCommand(const char * commandName, PairingMode mode, PairingNetworkType networkType,
                   CredentialIssuerCommands * credIssuerCmds,
                   chip::Dnssd::DiscoveryFilterType filterType = chip::Dnssd::DiscoveryFilterType::kNone) :
        CHIPCommand(commandName, credIssuerCmds),
        mPairingMode(mode), mNetworkType(networkType), mFilterType(filterType),
        mRemoteAddr{ IPAddress::Any, chip::Inet::InterfaceId::Null() }, mComplex_TimeZones(&mTimeZoneList),
        mComplex_DSTOffsets(&mDSTOffsetList), mPDCRegistrarIdleCallback(OnPDCRegistrarIdle, this),
        mCurrentFabricRemoveCallback(OnCurrentFabricRemove, this), mOnProxyConnectedCallback(OnProxyDeviceConnected, this),
        mOnProxyConnectionFailureCallback(OnProxyDeviceConnectionFailed, this)
    {
        AddArgument("node-id", 0, UINT64_MAX, &mNodeId);
        AddArgument("bypass-attestation-verifier", 0, 1, &mBypassAttestationVerifier,
                    "Bypass the attestation verifier. If not provided or false, the attestation verifier is not bypassed."
                    " If true, the commissioning will continue in case of attestation verification failure.");
        AddArgument("case-auth-tags", 1, UINT32_MAX, &mCASEAuthTags, "The CATs to be encoded in the NOC sent to the commissionee");
        AddArgument("icd-registration", 0, 1, &mICDRegistration,
                    "Whether to register for check-ins from ICDs during commissioning. Default: false");
        AddArgument("icd-check-in-nodeid", 0, UINT64_MAX, &mICDCheckInNodeId,
                    "The check-in node id for the ICD, default: node id of the commissioner.");
        AddArgument("icd-monitored-subject", 0, UINT64_MAX, &mICDMonitoredSubject,
                    "The monitored subject of the ICD, default: The node id used for icd-check-in-nodeid.");
        AddArgument("icd-client-type", 0, 1, &mICDClientType,
                    "The ClientType of the client registering, default: Permanent client - 0");
        AddArgument("icd-symmetric-key", &mICDSymmetricKey, "The 16 bytes ICD symmetric key, default: randomly generated.");
        AddArgument("icd-stay-active-duration", 0, UINT32_MAX, &mICDStayActiveDurationMsec,
                    "If set, a LIT ICD that is commissioned will be requested to stay active for this many milliseconds");
        switch (networkType)
        {
        case PairingNetworkType::None:
            break;
        case PairingNetworkType::WiFi:
            AddArgument("ssid", &mSSID);
            AddArgument("password", &mPassword);
            break;
        case PairingNetworkType::Thread:
            AddArgument("operationalDataset", &mOperationalDataset);
            break;
        case PairingNetworkType::WiFiOrThread:
            AddArgument("ssid", &mSSID);
            AddArgument("password", &mPassword);
            AddArgument("operationalDataset", &mOperationalDataset);
            break;
        }

        if (networkType == PairingNetworkType::WiFi || networkType == PairingNetworkType::WiFiOrThread)
        {
            AddArgument(
                "pdc-netim-node-id", 0, UINT64_MAX, &mPDCRegistrarNodeId,
                "Node ID on this fabric hosting a Network Identity Management cluster that can grant the commissionee "
                "access to the Wi-Fi network using Per-Device Credentials (PDC). If given, PDC is used whenever the "
                "commissionee supports it, and 'password' only serves as a fallback for commissionees that do not. "
                "Pass \"-\" as the password to require PDC, as distinct from an empty password, which means an open network.");
            AddArgument("pdc-netim-endpoint-id", 0, UINT16_MAX, &mPDCRegistrarEndpointId,
                        "Endpoint on the Network Infrastructure Manager hosting the Network Identity Management cluster. "
                        "Defaults to 1.");
        }

        switch (mode)
        {
        case PairingMode::None:
            break;
#if CHIP_SUPPORT_THREAD_MESHCOP
        case PairingMode::ThreadMeshcop:
            AddArgument("thread-ba-host", &mThreadBaHost, "Thread Border Agent host");
            AddArgument("thread-ba-port", 0, UINT16_MAX, &mThreadBaPort, "Thread Border Agent port");
            AddArgument("pase-only", 0, 1, &mPaseOnly);
            FALLTHROUGH;
#endif
        case PairingMode::Code:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("dcl-hostname", &mDCLHostName,
                        "Hostname of the DCL server to fetch information from. Defaults to 'on.dcl.csa-iot.org'.");
            AddArgument("dcl-port", 0, UINT16_MAX, &mDCLPort, "Port number for connecting to the DCL server. Defaults to '443'.");
            AddArgument("dcl-disable-https-validation", 0, 1, &mDCLDisableHttpsValidation,
                        "Disable validation of the certificates of the DCL server and of the Terms and Conditions server. "
                        "Defaults to false. "
                        "To trust a private CA instead, set SSL_CERT_FILE.");
            AddArgument("use-dcl", 0, 1, &mUseDCL, "Use DCL to fetch onboarding information");
            FALLTHROUGH;
        case PairingMode::CodePaseOnly:
            AddArgument("payload", &mOnboardingPayload);
            AddArgument("discover-once", 0, 1, &mDiscoverOnce);
            AddArgument("use-only-onnetwork-discovery", 0, 1, &mUseOnlyOnNetworkDiscovery,
                        "Whether to only use DNS-SD for discovery. The default is true if no network credentials are provided, "
                        "false otherwise.");
            break;
        case PairingMode::Ble:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("discriminator", 0, 4096, &mDiscriminator.emplace());
            break;
        case PairingMode::Nfc:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("discriminator", 0, 4096, &mDiscriminator.emplace());
            break;
        case PairingMode::Proxy:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("discriminator", 0, 4096, &mDiscriminator.emplace());
            AddArgument("proxy-node-id", 0, UINT64_MAX, &mProxyNodeId,
                        "Node ID of the commissioning-proxy-app to tunnel packets through");
            AddArgument("proxy-endpoint", 0, UINT16_MAX, &mProxyEndpointId,
                        "Optional endpoint on the proxy hosting the CommissioningProxy cluster. Defaults to 1.");
            AddArgument("proxy-connect-timeout", 0, UINT16_MAX, &mProxyConnectTimeout,
                        "Seconds the proxy may spend establishing the transport connection to the "
                        "commissionee. 0 (the default) means no timeout, so the proxy will keep "
                        "trying until it is cancelled.");
            AddArgument("proxy-transport", &mProxyTransport,
                        "Required: which transport the proxy should use to reach the commissionee. "
                        "One of: ble | wifipaf");
            AddArgument("proxy-wifi-band", &mProxyWiFiBand,
                        "Optional WiFi band hint for proxy-transport=wifipaf. One of: 2g4 | 5g");
            break;
        case PairingMode::OnNetwork:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("pase-only", 0, 1, &mPaseOnly);
            break;
        case PairingMode::SoftAP:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("discriminator", 0, 4096, &mDiscriminator.emplace());
            AddArgument("device-remote-ip", &mRemoteAddr);
            AddArgument("device-remote-port", 0, UINT16_MAX, &mRemotePort);
            AddArgument("pase-only", 0, 1, &mPaseOnly);
            break;
#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
        case PairingMode::WiFiPAF:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("discriminator", 0, 4096, &mDiscriminator.emplace());
            break;
#endif
        case PairingMode::AlreadyDiscovered:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("device-remote-ip", &mRemoteAddr);
            AddArgument("device-remote-port", 0, UINT16_MAX, &mRemotePort);
            AddArgument("pase-only", 0, 1, &mPaseOnly);
            break;
        case PairingMode::AlreadyDiscoveredByIndex:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("setup-pin-code", 0, 134217727, &mSetupPINCode.emplace());
            AddArgument("index", 0, UINT16_MAX, &mIndex);
            AddArgument("pase-only", 0, 1, &mPaseOnly);
            break;
        case PairingMode::AlreadyDiscoveredByIndexWithCode:
            AddArgument("skip-commissioning-complete", 0, 1, &mSkipCommissioningComplete);
            AddArgument("payload", &mOnboardingPayload);
            AddArgument("index", 0, UINT16_MAX, &mIndex);
            AddArgument("pase-only", 0, 1, &mPaseOnly);
            break;
        }

        switch (filterType)
        {
        case chip::Dnssd::DiscoveryFilterType::kNone:
            break;
        case chip::Dnssd::DiscoveryFilterType::kShortDiscriminator:
            AddArgument("discriminator", 0, 15, &mDiscoveryFilterCode);
            break;
        case chip::Dnssd::DiscoveryFilterType::kLongDiscriminator:
            AddArgument("discriminator", 0, 4096, &mDiscoveryFilterCode);
            break;
        case chip::Dnssd::DiscoveryFilterType::kVendorId:
            AddArgument("vendor-id", 0, UINT16_MAX, &mDiscoveryFilterCode);
            break;
        case chip::Dnssd::DiscoveryFilterType::kCompressedFabricId:
            AddArgument("fabric-id", 0, UINT64_MAX, &mDiscoveryFilterCode);
            break;
        case chip::Dnssd::DiscoveryFilterType::kCommissioningMode:
        case chip::Dnssd::DiscoveryFilterType::kCommissioner:
            break;
        case chip::Dnssd::DiscoveryFilterType::kDeviceType:
            AddArgument("device-type", 0, UINT16_MAX, &mDiscoveryFilterCode);
            break;
        case chip::Dnssd::DiscoveryFilterType::kInstanceName:
            AddArgument("name", &mDiscoveryFilterInstanceName);
            break;
        }

        if (mode != PairingMode::None)
        {
            AddArgument("country-code", &mCountryCode,
                        "Country code to use to set the Basic Information cluster's Location attribute");

            AddArgument("fabric-label", &mFabricLabel,
                        "Label (at most 32 characters) to set on the new fabric with UpdateFabricLabel right after AddNOC");

            // mTimeZoneList is an optional argument managed by TypedComplexArgument mComplex_TimeZones.
            // Since optional Complex arguments are not currently supported via the <chip::Optional> class,
            // we explicitly set the kOptional flag.
            AddArgument("time-zone", &mComplex_TimeZones,
                        "TimeZone list to use when setting Time Synchronization cluster's TimeZone attribute", Argument::kOptional);

            // mDSTOffsetList is an optional argument managed by TypedComplexArgument mComplex_DSTOffsets.
            // Since optional Complex arguments are not currently supported via the <chip::Optional> class,
            // we explicitly set the kOptional flag.
            AddArgument("dst-offset", &mComplex_DSTOffsets,
                        "DSTOffset list to use when setting Time Synchronization cluster's DSTOffset attribute",
                        Argument::kOptional);

            AddArgument("tc-acknowledgements", 0, UINT16_MAX, &mTCAcknowledgements,
                        "Bit-field value indicating which Terms and Conditions have been accepted by the user. This value is sent "
                        "to the device during commissioning via the General Commissioning cluster");

            AddArgument("tc-acknowledgements-version", 0, UINT16_MAX, &mTCAcknowledgementVersion,
                        "Version number of the Terms and Conditions that were accepted by the user. This value is sent to the "
                        "device during commissioning to indicate which T&C version was acknowledged");
        }
#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
        if ((mode == PairingMode::WiFiPAF) || (mode == PairingMode::Code))
        {
            AddArgument("freq", &mApFreqStr, "Frequency of the connected AP. It's required if AP is not at chnl#6 of 2.4G");
        }
#endif

        AddArgument("timeout", 0, UINT16_MAX, &mTimeout);
    }

    /////////// CHIPCommand Interface /////////
    CHIP_ERROR RunCommand() override;
    chip::System::Clock::Timeout GetWaitDuration() const override { return chip::System::Clock::Seconds16(mTimeout.ValueOr(120)); }
    void Shutdown() override;

    /////////// DevicePairingDelegate Interface /////////
    void OnStatusUpdate(chip::Controller::DevicePairingDelegate::Status status) override;
    void OnPairingComplete(CHIP_ERROR error) override;
    void OnPairingDeleted(CHIP_ERROR error) override;
    void OnReadCommissioningInfo(const chip::Controller::ReadCommissioningInfo & info) override;
    void OnCommissioningComplete(NodeId deviceId, CHIP_ERROR error) override;
    void OnICDRegistrationComplete(chip::ScopedNodeId deviceId, uint32_t icdCounter) override;
    void OnICDStayActiveComplete(chip::ScopedNodeId deviceId, uint32_t promisedActiveDuration) override;
    void OnCommissioningStageStart(chip::PeerId peerId, chip::Controller::CommissioningStage stageStarting) override;
    CHIP_ERROR WiFiCredentialsNeeded(chip::EndpointId endpoint) override;
    CHIP_ERROR ThreadCredentialsNeeded(chip::EndpointId endpoint) override;

    /////////// DeviceDiscoveryDelegate Interface /////////
    void OnDiscoveredDevice(const chip::Dnssd::CommissionNodeData & nodeData) override;

    /////////// DeviceAttestationDelegate /////////
    chip::Optional<uint16_t> FailSafeExpiryTimeoutSecs() const override;
    void OnDeviceAttestationCompleted(chip::Controller::DeviceCommissioner * deviceCommissioner, chip::DeviceProxy * device,
                                      const chip::Credentials::DeviceAttestationVerifier::AttestationDeviceInfo & info,
                                      chip::Credentials::AttestationVerificationResult attestationResult) override;

private:
    CHIP_ERROR RunInternal(NodeId remoteId);
    CHIP_ERROR Pair(NodeId remoteId, PeerAddress address);
    CHIP_ERROR PairWithMdns(NodeId remoteId);
    CHIP_ERROR PairWithCode(NodeId remoteId);
    CHIP_ERROR PaseWithCode(NodeId remoteId);
    CHIP_ERROR PairWithMdnsOrBleByIndex(NodeId remoteId, uint16_t index);
    CHIP_ERROR PairWithMdnsOrBleByIndexWithCode(NodeId remoteId, uint16_t index);
    CHIP_ERROR Unpair(NodeId remoteId);
    chip::Controller::CommissioningParameters GetCommissioningParameters();
    chip::Controller::WiFiCredentials GetWiFiCredentials();

    /**
     * Finishes the command with the given status, once nothing is left to wind down. Paths that
     * end a pairing run go through here rather than calling SetCommandExitStatus() directly, so
     * that a Network Client Identity revocation still in flight gets to complete first.
     */
    void FinishCommand(CHIP_ERROR aExitErr);

    /**
     * If the PDC registrar still has a Network Client Identity revocation in flight -- which the
     * commissioner issues without waiting for it -- shut it down gracefully and defer exiting with
     * aExitErr until it is done, so the entry does not survive us on the network. Returns true if the
     * exit was deferred, in which case the caller must not set an exit status itself.
     */
    bool DeferExitForPDCRegistrar(CHIP_ERROR aExitErr);
    static void OnPDCRegistrarIdle(void * context);
    CHIP_ERROR MaybeDisplayTermsAndConditions(chip::Controller::CommissioningParameters & params);
    CHIP_ERROR
    GetMeshcopCommissionParams(chip::Controller::SetUpCodePairer::ThreadMeshcopCommissionParameters & meshcopCommissionParams);

    const PairingMode mPairingMode;
    const PairingNetworkType mNetworkType;
    const chip::Dnssd::DiscoveryFilterType mFilterType;
    Command::AddressWithInterface mRemoteAddr;
    NodeId mNodeId = chip::kUndefinedNodeId;
    chip::Optional<uint16_t> mTimeout;
    chip::Optional<bool> mDiscoverOnce;
    chip::Optional<bool> mUseOnlyOnNetworkDiscovery;
    chip::Optional<bool> mPaseOnly;
    chip::Optional<bool> mSkipCommissioningComplete;
    chip::Optional<bool> mBypassAttestationVerifier;
    chip::Optional<std::vector<uint32_t>> mCASEAuthTags;
    chip::Optional<char *> mCountryCode;
    chip::Optional<char *> mFabricLabel;
    chip::Optional<bool> mICDRegistration;
    chip::Optional<NodeId> mICDCheckInNodeId;
    chip::Optional<chip::ByteSpan> mICDSymmetricKey;
    chip::Optional<uint64_t> mICDMonitoredSubject;
    chip::Optional<chip::app::Clusters::IcdManagement::ClientTypeEnum> mICDClientType;
    chip::Optional<uint32_t> mICDStayActiveDurationMsec;
    chip::Optional<uint16_t> mTCAcknowledgements;
    chip::Optional<uint16_t> mTCAcknowledgementVersion;
    chip::Optional<char *> mDCLHostName;
    chip::Optional<uint16_t> mDCLPort;
    chip::Optional<bool> mDCLDisableHttpsValidation;
    chip::Optional<bool> mUseDCL;
    chip::app::DataModel::List<chip::app::Clusters::TimeSynchronization::Structs::TimeZoneStruct::Type> mTimeZoneList;
    TypedComplexArgument<chip::app::DataModel::List<chip::app::Clusters::TimeSynchronization::Structs::TimeZoneStruct::Type>>
        mComplex_TimeZones;
    chip::app::DataModel::List<chip::app::Clusters::TimeSynchronization::Structs::DSTOffsetStruct::Type> mDSTOffsetList;
    TypedComplexArgument<chip::app::DataModel::List<chip::app::Clusters::TimeSynchronization::Structs::DSTOffsetStruct::Type>>
        mComplex_DSTOffsets;
#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
    chip::Optional<char *> mApFreqStr;
#endif
    uint16_t mRemotePort = 0;
    // mDiscriminator is only used for some situations, but in those situations
    // it's mandatory.  Track whether we're actually using it; the cases that do
    // will emplace this optional.
    std::optional<uint16_t> mDiscriminator;
    // mSetupPINCode is only used for some situations, but in those situations
    // it's mandatory.  Track whether we're actually using it; the cases that do
    // will emplace this optional.
    std::optional<uint32_t> mSetupPINCode;
    uint16_t mIndex = 0;
    chip::ByteSpan mOperationalDataset;
    chip::ByteSpan mSSID;
    chip::ByteSpan mPassword;
    // Network Infrastructure Manager to obtain Wi-Fi Per-Device Credentials from, if any.
    chip::Optional<NodeId> mPDCRegistrarNodeId;
    chip::Optional<chip::EndpointId> mPDCRegistrarEndpointId;
    // Built from the two arguments above by RunCommand() and released again by Shutdown(), so that
    // it outlives the commissioning attempt whose CommissioningParameters point at it.
    std::optional<chip::Controller::NetworkIdentityManagementRegistrar> mPDCRegistrar;
    chip::Callback::Callback<chip::Controller::OnNetworkIdentityRegistrarIdleFunct> mPDCRegistrarIdleCallback;
    // Exit status to deliver once the registrar reports itself idle.
    CHIP_ERROR mPDCRegistrarExitErr     = CHIP_NO_ERROR;
    char * mOnboardingPayload           = nullptr;
    uint64_t mDiscoveryFilterCode       = 0;
    char * mDiscoveryFilterInstanceName = nullptr;

    bool mDeviceIsICD = false;
    uint8_t mRandomGeneratedICDSymmetricKey[chip::Crypto::kAES_CCM128_Key_Length];

    // For unpair
    chip::Platform::UniquePtr<chip::Controller::CurrentFabricRemover> mCurrentFabricRemover;
    chip::Callback::Callback<chip::Controller::OnCurrentFabricRemove> mCurrentFabricRemoveCallback;

    static void OnCurrentFabricRemove(void * context, NodeId remoteNodeId, CHIP_ERROR status);
    void PersistIcdInfo();

#if CHIP_SUPPORT_THREAD_MESHCOP
    chip::Optional<char *> mThreadBaHost;
    chip::Optional<uint16_t> mThreadBaPort;
#endif

    std::optional<std::thread> mPrompterThread;

    std::string mPromptedSSID;
    std::string mPromptedPassword;
    std::string mPromptedOperationalDataset;

    // ------------------------------------------------------------------
    // Proxy commissioning support
    // ------------------------------------------------------------------

    /** Kick off the proxy pairing flow. */
    CHIP_ERROR PairViaProxy(NodeId remoteId);

    /**
     * Validate --proxy-transport and --proxy-wifi-band into mProxyTransportBits and
     * mProxyWiFiBandBits.  Called before the CASE session so a bad command line fails
     * without any network work.
     */
    CHIP_ERROR ParseProxyTransportArguments();

    /** Called when CASE session to the proxy is established. */
    static void OnProxyDeviceConnected(void * context, chip::Messaging::ExchangeManager & exchangeMgr,
                                       const chip::SessionHandle & sessionHandle);
    static void OnProxyDeviceConnectionFailed(void * context, const chip::ScopedNodeId & nodeId, CHIP_ERROR error);

    /** Called after ProxyConnectResponse arrives to kick off PairDevice. */
    void OnProxyConnected(uint16_t sessionId);

    // ProxyTransportDelegate — sends ProxyMessageRequest when ProxyTransport needs to forward a packet
    CHIP_ERROR SendProxyMessage(uint16_t sessionId, chip::ByteSpan message) override;

    /**
     * Issue a ProxyMessageRequest whose Message is null.  Per the spec this asks the
     * proxy for a queued message from the commissionee, answered with a message or with
     * null when nothing is available.  Without it, anything the commissionee sends
     * beyond a one-for-one reply sits on the proxy until the commissioner happens to
     * send again -- and this session has no MRP to prompt that.
     */
    CHIP_ERROR PollProxyForQueuedMessage();

    /** Common body of SendProxyMessage and PollProxyForQueuedMessage. */
    CHIP_ERROR SendProxyMessageRequest(uint16_t sessionId, const chip::app::DataModel::Nullable<chip::ByteSpan> & message);

    // CommandSender::Callback — receives ProxyMessageResponse
    void OnResponse(chip::app::CommandSender * client, const chip::app::ConcreteCommandPath & path,
                    const chip::app::StatusIB & status, chip::TLV::TLVReader * data) override;
    void OnError(const chip::app::CommandSender * client, CHIP_ERROR error) override;
    void OnDone(chip::app::CommandSender * client) override;

    NodeId mProxyNodeId      = chip::kUndefinedNodeId;
    uint16_t mProxySessionId = 0;
    // Tracks whether mProxySessionId names a live session.  A separate flag is required
    // because 0 is a valid SessionID: ProxyConnectResponse constrains it to max 65534
    // with no minimum, so it cannot double as a "no session" sentinel.
    bool mProxySessionActive      = false;
    uint16_t mProxyConnectTimeout = 0;
    char * mProxyTransport        = nullptr;
    // Endpoint on the proxy hosting the CommissioningProxy cluster; optional, defaults
    // to kDefaultProxyEndpointId when not given on the command line.
    chip::Optional<chip::EndpointId> mProxyEndpointId;
    chip::Optional<char *> mProxyWiFiBand;

    // --proxy-transport / --proxy-wifi-band after validation by ParseProxyTransportArguments().
    chip::BitMask<chip::app::Clusters::CommissioningProxy::CapabilitiesBitmap> mProxyTransportBits;
    chip::Optional<chip::BitMask<chip::app::Clusters::CommissioningProxy::WiFiBandBitmap>> mProxyWiFiBandBits;

    // Exchange context to the proxy, kept alive for ProxyMessageRequest invokes.
    chip::Messaging::ExchangeManager * mProxyExchangeMgr = nullptr;
    chip::SessionHolder mProxySession;

    // CommandSender for the ProxyConnectRequest.  Kept separate from the
    // ProxyMessageRequest sender below: PASE starts inside this sender's OnResponse,
    // so the first ProxyMessageRequest is issued while this one is still on the stack.
    chip::Platform::UniquePtr<chip::app::CommandSender> mProxyConnectCmdSender;

    // Live ProxyMessageRequest CommandSenders.  A sender stays alive past its own
    // OnResponse -- the reply is injected into the Matter stack from there, PASE answers
    // synchronously, and the next request is therefore issued before OnDone retires the
    // previous sender.  So more than one can exist at a time and none may be destroyed
    // from inside its own callback; OnDone erases the matching entry.
    std::vector<chip::Platform::UniquePtr<chip::app::CommandSender>> mProxyMessageCmdSenders;

    // True between sending a ProxyMessageRequest and receiving its response.  This, not
    // sender lifetime, is what "outstanding" means to the proxy: the spec has it answer a
    // second request for the same session with BUSY until the first has been responded to.
    bool mProxyMessageAwaitingResponse = false;

    // Consecutive null-Message polls that produced a message but no outbound reply.
    // Bounded so a proxy that keeps handing back the same queued message cannot spin
    // the commissioner forever.
    uint8_t mProxyConsecutivePolls = 0;

    /** True if the sender belongs to the ProxyMessageRequest set. */
    bool IsProxyMessageCmdSender(const chip::app::CommandSender * client) const;

    // CommandSender for the teardown ProxyDisconnectRequest.
    chip::Platform::UniquePtr<chip::app::CommandSender> mProxyDisconnectCmdSender;
    // Exit status to deliver once the ProxyDisconnectResponse is received (or times out).
    CHIP_ERROR mProxyDisconnectExitErr = CHIP_NO_ERROR;

    /**
     * Send ProxyDisconnectRequest to the proxy then call SetCommandExitStatus(exitErr).
     * With aCancelPendingConnect the SessionID is sent as null, which the spec defines as
     * "cancel any ongoing ProxyConnectRequest for the invoking fabric" -- the only way to
     * release a proxy left connecting after the commissioner has given up.
     */
    void SendProxyDisconnect(CHIP_ERROR exitErr, bool aCancelPendingConnect = false);

    chip::Callback::Callback<chip::OnDeviceConnected> mOnProxyConnectedCallback;
    chip::Callback::Callback<chip::OnDeviceConnectionFailure> mOnProxyConnectionFailureCallback;
};
