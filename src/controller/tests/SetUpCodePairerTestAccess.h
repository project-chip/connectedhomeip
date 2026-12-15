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
#pragma once

#include <controller/SetUpCodePairer.h>

namespace chip {
namespace Testing {

// Provides access to private members of SetUpCodePairer for testing.
class SetUpCodePairerTestAccess
{
public:
    SetUpCodePairerTestAccess() = delete;
    explicit SetUpCodePairerTestAccess(Controller::SetUpCodePairer * pairer) : mPairer(pairer) {}

    // Re-export private transport type indices for use in tests.
    static constexpr int kBLETransport     = Controller::SetUpCodePairer::kBLETransport;
    static constexpr int kIPTransport      = Controller::SetUpCodePairer::kIPTransport;
    static constexpr int kWiFiPAFTransport = Controller::SetUpCodePairer::kWiFiPAFTransport;

    bool GetWaitingForDiscovery(int transport) const { return mPairer->mWaitingForDiscovery[transport]; }
    void SetWaitingForDiscovery(int transport, bool val) { mPairer->mWaitingForDiscovery[transport] = val; }

    bool GetWaitingForPASE() const { return mPairer->mWaitingForPASE; }
    void SetWaitingForPASE(bool val) { mPairer->mWaitingForPASE = val; }

    NodeId GetRemoteId() const { return mPairer->mRemoteId; }
    void SetRemoteId(NodeId id) { mPairer->mRemoteId = id; }

#if CHIP_SUPPORT_THREAD_MESHCOP
    bool HasThreadMeshcopCommissionParams() const { return mPairer->mThreadMeshcopCommissionParams.HasValue(); }
#endif

    CHIP_ERROR GetLastPASEError() const { return mPairer->mLastPASEError; }

    size_t GetDiscoveredParametersCount() const { return mPairer->mDiscoveredParameters.size(); }
    const Controller::SetUpCodePairerParameters & FrontDiscoveredParameters() const
    {
        return mPairer->mDiscoveredParameters.front();
    }

    bool HasCurrentPASEParameters() const { return mPairer->mCurrentPASEParameters.HasValue(); }
    void SetCurrentPASEParameters(const Controller::SetUpCodePairerParameters & params)
    {
        mPairer->mCurrentPASEParameters.SetValue(params);
    }

    void SetConnectionType(Controller::SetupCodePairerBehaviour type) { mPairer->mConnectionType = type; }

    void ExpectPASEEstablishment() { mPairer->ExpectPASEEstablishment(); }

    void SetSetupPayload(const SetupPayload & payload) { mPairer->mSetupPayloads = { payload }; }

#if CONFIG_NETWORK_LAYER_BLE
    void CallOnDiscoveredDeviceOverBle(BLE_CONNECTION_OBJECT connObj, std::optional<uint16_t> longDiscriminator)
    {
        mPairer->OnDiscoveredDeviceOverBle(connObj, longDiscriminator);
    }
#endif

    void NotifyCommissionableDeviceDiscovered(const Dnssd::CommonResolutionData & resolutionData,
                                              std::optional<uint16_t> matchedLongDiscriminator)
    {
        mPairer->NotifyCommissionableDeviceDiscovered(resolutionData, matchedLongDiscriminator);
    }

    void CallOnPairingComplete(CHIP_ERROR error) { mPairer->OnPairingComplete(error, std::nullopt, std::nullopt); }
    void CallOnStatusUpdate(Controller::DevicePairingDelegate::Status status) { mPairer->OnStatusUpdate(status); }

    void PushSetupPayload(const SetupPayload & payload) { mPairer->mSetupPayloads.push_back(payload); }
    size_t GetSetupPayloadsCount() const { return mPairer->mSetupPayloads.size(); }
    void PushDiscoveredParameters(const Controller::SetUpCodePairerParameters & params)
    {
        mPairer->mDiscoveredParameters.push_back(params);
    }
    bool CallConnectToDiscoveredDevice() { return mPairer->ConnectToDiscoveredDevice(); }

    void FireTimeoutCallback() { Controller::SetUpCodePairer::OnDeviceDiscoveredTimeoutCallback(nullptr, mPairer); }

    CHIP_ERROR ArmDiscoveryTimer()
    {
        return mPairer->mSystemLayer->StartTimer(System::Clock::Milliseconds32(60000),
                                                 Controller::SetUpCodePairer::OnDeviceDiscoveredTimeoutCallback, mPairer);
    }
    bool IsDiscoveryTimerActive()
    {
        return mPairer->mSystemLayer->IsTimerActive(Controller::SetUpCodePairer::OnDeviceDiscoveredTimeoutCallback, mPairer);
    }

    // Set only when ConnectToDiscoveredDevice starts a PASE attempt, so it shows a candidate was attempted.
    bool GetLastPASEAttemptWasOverNFC() const { return mPairer->mLastPASEAttemptWasOverNFC; }

private:
    Controller::SetUpCodePairer * mPairer = nullptr;
};

} // namespace Testing
} // namespace chip
