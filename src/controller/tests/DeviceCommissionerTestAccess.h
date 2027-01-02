/*
 *
 *    Copyright (c) 2020-2025 Project CHIP Authors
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
#pragma once

#include <app/DeviceProxy.h>
#include <app/InteractionModelEngine.h>
#include <app/ReadClient.h>
#include <clusters/IcdManagement/Commands.h>
#include <clusters/NetworkCommissioning/Commands.h>
#include <controller/CHIPDeviceController.h>

#include <limits>

namespace chip {

namespace Testing {

class DeviceCommissionerTestAccess
{
public:
    DeviceCommissionerTestAccess() = delete;
    DeviceCommissionerTestAccess(Controller::DeviceCommissioner * commissioner) : mCommissioner(commissioner) {}

    CHIP_ERROR ParseICDInfo(Controller::ReadCommissioningInfo & info) { return mCommissioner->ParseICDInfo(info); }
    CHIP_ERROR ParseOperationalCredentialsInfo(Controller::ReadCommissioningInfo & info)
    {
        return mCommissioner->ParseOperationalCredentialsInfo(info);
    }

    CHIP_ERROR
    PrepareCertificateChainRequest(Credentials::CertificateType type,
                                   std::optional<Credentials::DeviceAttestationChainProfile> chain, Optional<uint16_t> segment,
                                   app::Clusters::OperationalCredentials::Commands::CertificateChainRequest::Type & request)
    {
        return mCommissioner->PrepareCertificateChainRequest(type, chain, segment, request);
    }

    auto & CertificateRequestTracker() { return mCommissioner->mCertificateChainRequestState.requestTracker; }

    void OnCertificateChainFailureResponse(CHIP_ERROR error)
    {
        Controller::DeviceCommissioner::OnCertificateChainFailureResponse(mCommissioner, error);
    }

    void OnCertificateChainResponse(
        const app::Clusters::OperationalCredentials::Commands::CertificateChainResponse::DecodableType & response)
    {
        Controller::DeviceCommissioner::OnCertificateChainResponse(mCommissioner, response);
    }

    void SetAttributeCache(Platform::UniquePtr<app::ClusterStateCache> cache) { mCommissioner->mAttributeCache = std::move(cache); }

#if CHIP_CONFIG_ENABLE_READ_CLIENT
    // Puts a read in flight as SendCommissioningReadRequest does, without sending it, and returns it.
    app::ReadClient * StartReadClient(Messaging::ExchangeManager * exchangeManager)
    {
        mCommissioner->mReadClient = Platform::MakeUnique<app::ReadClient>(
            app::InteractionModelEngine::GetInstance(), exchangeManager, *mCommissioner, app::ReadClient::InteractionType::Read);
        return mCommissioner->mReadClient.get();
    }

    // Marks the read in flight as the last one of kReadCommissioningInfo.
    void SetNoFurtherCommissioningInfoToRead()
    {
        mCommissioner->mReadCommissioningInfoProgress =
            std::numeric_limits<decltype(mCommissioner->mReadCommissioningInfoProgress)>::max();
    }
#endif // CHIP_CONFIG_ENABLE_READ_CLIENT

    void SetCommissioningStage(Controller::CommissioningStage stage) { mCommissioner->mCommissioningStage = stage; }

    void SetCommissioningDelegate(Controller::CommissioningDelegate * delegate)
    {
        mCommissioner->mCommissioningDelegate = delegate;
    }

    void SetDeviceBeingCommissioned(DeviceProxy * device) { mCommissioner->mDeviceBeingCommissioned = device; }

    Controller::SetUpCodePairer & GetSetUpCodePairer() { return mCommissioner->mSetUpCodePairer; }

    void FailPASE(CHIP_ERROR error) { mCommissioner->OnSessionEstablishmentError(error); }

    bool HasPASERendezvousParameters() const { return mCommissioner->mRendezvousParametersForPASEEstablishment.has_value(); }

#if CONFIG_NETWORK_LAYER_BLE
    BLE_CONNECTION_OBJECT GetPASEConnectionObject() const
    {
        const auto & parameters = mCommissioner->mRendezvousParametersForPASEEstablishment;
        return parameters.has_value() ? parameters->GetConnectionObject() : BLE_CONNECTION_UNINITIALIZED;
    }

    bool HasBleDiscoveryRendezvousParameters() const
    {
        return mCommissioner->mRendezvousParametersForDeviceDiscoveredOverBle.HasSetupPINCode();
    }

    bool HasBleCommissionee() const { return GetBleCommissionee() != nullptr; }

    CommissioneeDeviceProxy * GetBleCommissionee() const
    {
        return mCommissioner->FindCommissioneeDevice(Transport::PeerAddress::BLE());
    }
#endif

#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
    // Puts a Wi-Fi PAF discovery attempt in flight without calling wpa_supplicant over D-Bus.
    CHIP_ERROR BeginWiFiPAFDiscoveryForTest(NodeId nodeId, const RendezvousParameters & params)
    {
        VerifyOrReturnError(mCommissioner->mDeviceInPASEEstablishment == nullptr, CHIP_ERROR_INCORRECT_STATE);
        auto * device = mCommissioner->mCommissioneeDevicePool.CreateObject();
        VerifyOrReturnError(device != nullptr, CHIP_ERROR_NO_MEMORY);
        mCommissioner->mDeviceInPASEEstablishment = device;
        device->Init(mCommissioner->GetControllerDeviceInitParams(), nodeId, Transport::PeerAddress::WiFiPAF(nodeId));
        device->UpdateDeviceData(params.GetPeerAddress(), params.GetMRPConfig());
        mCommissioner->mRendezvousParametersForDeviceDiscoveredOverWiFiPAF = params;
        return CHIP_NO_ERROR;
    }

    void FailWiFiPAFSubscribe(CHIP_ERROR error) { Controller::DeviceCommissioner::OnWiFiPAFSubscribeError(mCommissioner, error); }

    void CompleteWiFiPAFSubscribe() { Controller::DeviceCommissioner::OnWiFiPAFSubscribeComplete(mCommissioner); }
#endif

    CHIP_ERROR CompletePASEForTest(uint16_t localSessionId = 1, uint16_t peerSessionId = 1)
    {
        auto * device = mCommissioner->mDeviceInPASEEstablishment;
        VerifyOrReturnError(device != nullptr, CHIP_ERROR_INCORRECT_STATE);
        SessionHolder holder;
        ReturnErrorOnFailure(mCommissioner->mSystemState->SessionMgr()->InjectPaseSessionWithTestKey(
            holder, localSessionId, device->GetDeviceId(), peerSessionId, mCommissioner->GetFabricIndex(), device->GetPeerAddress(),
            CryptoContext::SessionRole::kInitiator));
        mCommissioner->OnSessionEstablished(holder.Get().Value());
        return CHIP_NO_ERROR;
    }

    static CHIP_ERROR VerifyNetworkClientIdentity(ByteSpan clientIdentity, ByteSpan possessionSignature, ByteSpan nonce,
                                                  Credentials::MutableCertificateKeyId outClientIdentifier)
    {
        return Controller::DeviceCommissioner::VerifyNetworkClientIdentity(clientIdentity, possessionSignature, nonce,
                                                                           outClientIdentifier);
    }

    void SetNetworkClientRegistration(Controller::NetworkIdentityRegistrar * registrar, ByteSpan clientIdentifier)
    {
        mCommissioner->mNetworkClientRegistration.registrar = registrar;
        VerifyOrDie(clientIdentifier.size() == mCommissioner->mNetworkClientRegistration.clientIdentifier.size());
        memcpy(mCommissioner->mNetworkClientRegistration.clientIdentifier.data(), clientIdentifier.data(), clientIdentifier.size());
    }

    Controller::NetworkIdentityRegistrar * GetNetworkClientRegistrar() const
    {
        return mCommissioner->mNetworkClientRegistration.registrar;
    }

    // Returns true if the revocation is in flight, i.e. a continuation could be installed for it.
    bool RollBackNetworkClientIdentity() { return mCommissioner->RollBackNetworkClientIdentity(); }

    void CancelCommissioningInteractions() { mCommissioner->CancelCommissioningInteractions(); }

    static void OnICDManagementRegisterClientResponse(
        Controller::DeviceCommissioner * commissioner,
        const app::Clusters::IcdManagement::Commands::RegisterClientResponse::DecodableType & data)
    {
        Controller::DeviceCommissioner::OnICDManagementRegisterClientResponse(commissioner, data);
    }

    static void
    OnICDManagementStayActiveResponse(Controller::DeviceCommissioner * commissioner,
                                      const app::Clusters::IcdManagement::Commands::StayActiveResponse::DecodableType & data)
    {
        Controller::DeviceCommissioner::OnICDManagementStayActiveResponse(commissioner, data);
    }

    static void
    OnNetworkConfigResponse(Controller::DeviceCommissioner * commissioner,
                            const app::Clusters::NetworkCommissioning::Commands::NetworkConfigResponse::DecodableType & data)
    {
        Controller::DeviceCommissioner::OnNetworkConfigResponse(commissioner, data);
    }

private:
    Controller::DeviceCommissioner * mCommissioner = nullptr;
};

} // namespace Testing
} // namespace chip
