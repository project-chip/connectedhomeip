/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <lib/core/CHIPError.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <platform/NetworkCommissioning.h>
#include <platform/internal/DeviceNetworkInfo.h>

#include <cstdint>
#include <cstring>

namespace chip {
namespace DeviceLayer {
namespace NetworkCommissioning {

/**
 * The Wi-Fi join the station is running, and the ConnectNetwork command waiting on its outcome.
 *
 * The station can already be joining a network when ConnectNetwork arrives, for instance when the
 * credentials reached the device out of band before commissioning got to the network commissioning
 * stage. This class decides what such a request does and delivers the join's outcome to the
 * command. It holds no platform state, so the decisions can be tested off target.
 */
class InFlightWiFiJoin
{
public:
    using ConnectCallback = Internal::WirelessDriver::ConnectCallback;

    /**
     * Records that the station started joining @a ssid with @a credentials. A network too long to
     * record is never matched.
     */
    void OnJoinStarted(ByteSpan ssid, ByteSpan credentials)
    {
        mJoinRecorded = (ssid.size() <= sizeof(mSsid)) && (credentials.size() <= sizeof(mCredentials));
        VerifyOrReturn(mJoinRecorded);
        memcpy(mSsid, ssid.data(), ssid.size());
        mSsidLen = static_cast<uint8_t>(ssid.size());
        memcpy(mCredentials, credentials.data(), credentials.size());
        mCredentialsLen = static_cast<uint8_t>(credentials.size());
    }

    /**
     * Whether a request to join @a ssid with @a credentials can go ahead.
     *
     * @param stationJoining whether the station is joining a network now.
     *
     * @retval CHIP_NO_ERROR          no join is in flight; the caller starts one.
     * @retval CHIP_ERROR_IN_PROGRESS the join in flight is for this network and these credentials;
     *                                the request waits for its outcome.
     * @retval CHIP_ERROR_BUSY        another join is in flight, or the one in flight is not known.
     */
    CHIP_ERROR CheckJoinRequest(ByteSpan ssid, ByteSpan credentials, bool stationJoining) const
    {
        VerifyOrReturnError(stationJoining, CHIP_NO_ERROR);
        VerifyOrReturnError(mJoinRecorded, CHIP_ERROR_BUSY);
        VerifyOrReturnError(ssid.data_equal(ByteSpan(mSsid, mSsidLen)), CHIP_ERROR_BUSY);
        VerifyOrReturnError(credentials.data_equal(ByteSpan(mCredentials, mCredentialsLen)), CHIP_ERROR_BUSY);
        return CHIP_ERROR_IN_PROGRESS;
    }

    /**
     * Records how starting the join for a ConnectNetwork went and answers @a callback, unless it
     * waits for the join in flight.
     *
     * @param startError what the join request returned: CHIP_NO_ERROR when a join started,
     *                   CHIP_ERROR_IN_PROGRESS when the request waits for the join in flight, an
     *                   error otherwise.
     */
    void OnConnectRequested(ConnectCallback * callback, CHIP_ERROR startError)
    {
        if (startError == CHIP_ERROR_IN_PROGRESS)
        {
            // OnJoinFinished answers with the outcome of the join in flight.
            mpConnectCallback = callback;
            return;
        }

        Status status = Status::kSuccess;
        if (startError == CHIP_NO_ERROR)
        {
            mpConnectCallback = callback;
        }
        else
        {
            status            = Status::kUnknownError;
            mpConnectCallback = nullptr;
        }

        /* Always inform the cluster of the network status so that in case of success,
         * we have time send the response to the controller before switching to a new network.
         */
        if (callback != nullptr)
        {
            callback->OnResult(status, CharSpan(), 0);
        }
    }

    /**
     * The join reached an outcome. Answers the ConnectNetwork waiting on it, if any, and forgets
     * the join.
     */
    void OnJoinFinished(Status status, CharSpan debugText, int32_t connectStatus)
    {
        mJoinRecorded = false;
        if (mpConnectCallback != nullptr)
        {
            ConnectCallback * callback = mpConnectCallback;
            mpConnectCallback          = nullptr;
            callback->OnResult(status, debugText, connectStatus);
        }
    }

    /** Whether a ConnectNetwork is waiting on a join's outcome. */
    bool HasPendingConnect() const { return mpConnectCallback != nullptr; }

    /** Drops the ConnectNetwork waiting on a join's outcome, without answering it. */
    void CancelPendingConnect() { mpConnectCallback = nullptr; }

private:
    bool mJoinRecorded = false;
    uint8_t mSsid[DeviceLayer::Internal::kMaxWiFiSSIDLength];
    uint8_t mSsidLen = 0;
    uint8_t mCredentials[DeviceLayer::Internal::kMaxWiFiKeyLength];
    uint8_t mCredentialsLen             = 0;
    ConnectCallback * mpConnectCallback = nullptr;
};

} // namespace NetworkCommissioning
} // namespace DeviceLayer
} // namespace chip
