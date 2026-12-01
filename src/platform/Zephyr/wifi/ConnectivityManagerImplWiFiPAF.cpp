/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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
#include <platform/ConnectivityManager.h>

#include <lib/support/CHIPMemString.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/CommissionableDataProvider.h>
#include <platform/DeviceInstanceInfoProvider.h>
#include <platform/Zephyr/InetUtils.h>
#include <platform/Zephyr/wifi/WiFiManager.h>

#include <zephyr/kernel.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include "ConnectivityManagerImplWiFiPAF.h"

using namespace ::chip;
using namespace ::chip::Inet;
using namespace ::chip::System;

namespace chip {
namespace DeviceLayer {

namespace {
// RAII guard for mNanMutex.
class NanMutexLock
{
public:
    explicit NanMutexLock(struct k_mutex & m) : mMutex(m) { k_mutex_lock(&mMutex, K_FOREVER); }
    ~NanMutexLock() { k_mutex_unlock(&mMutex); }
    NanMutexLock(const NanMutexLock &)             = delete;
    NanMutexLock & operator=(const NanMutexLock &) = delete;

private:
    struct k_mutex & mMutex;
};
} // namespace

// Service name for Matter NAN-USD
static constexpr char kMatterNanServiceName[] = "_matterc._udp";
// NAN Service Protocol Type for Matter (CSA Matter = 3)
static constexpr uint8_t kNanServiceProtocolTypeMatter = 3;
// Default TTL for NAN publish (seconds)
static constexpr uint32_t kDefaultPublishTtl = CHIP_DEVICE_CONFIG_WIFIPAF_MAX_ADVERTISING_TIMEOUT_SECS;
// Default frequency for 2.4GHz
static constexpr uint16_t kDefault24GHzFreq = CHIP_DEVICE_CONFIG_WIFIPAF_24G_DEFAUTL_CHNL;

// PAF Publish SSI structure
struct PAFPublishSSI
{
    uint8_t DevOpCode;
    uint16_t DevInfo; // Discriminator
    uint16_t ProductId;
    uint16_t VendorId;
} __packed;

CHIP_ERROR ConnectivityManagerImplWiFiPAF::InitWiFiPAF()
{
    ChipLogProgress(DeviceLayer, "WiFi-PAF: Initializing NAN transport");

    k_mutex_init(&mNanMutex);

    // Get and cache the WiFi interface
    mWiFiIface = InetUtils::GetWiFiInterface();
    if (mWiFiIface == nullptr)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Failed to get WiFi interface");
        return CHIP_ERROR_INTERNAL;
    }

    // Initialize state
    mApFreq           = 0;
    mCurrentPublishId = 0;
    mPublishActive    = false;
    mPeerRegistered   = false;
    mPafChannelState.store(PafChannelState::kAvailable);
    mNanRecoveryId.store(0);
    mArmedNanRecoveryId.store(0);

    // Register NAN event callbacks
    net_mgmt_init_event_callback(&mNanMgmtClbk, NanMgmtEventHandler, kNanManagementEvents);
    net_mgmt_add_event_callback(&mNanMgmtClbk);

    // Register WiFi STA event callbacks to track AP connection state
    net_mgmt_init_event_callback(&mWifiStaMgmtClbk, WifiStaMgmtEventHandler, kWifiStaManagementEvents);
    net_mgmt_add_event_callback(&mWifiStaMgmtClbk);

    // Learn when a station join starts so PAF frames can be held during the join.
    WiFiManager::Instance().SetOnConnectStartedCallback([]() { GetInstance().OnWiFiConnectStarted(); });
    WiFiManager::Instance().SetOnConnectFailedCallback([]() { GetInstance().OnWiFiConnectFailed(); });

    ChipLogProgress(DeviceLayer, "WiFi-PAF: NAN and WiFi STA event callbacks registered");

    // Initialize PAF layer
    CHIP_ERROR err = WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().Init(&DeviceLayer::SystemLayer());

    return err;
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFPublish(ConnectivityManager::WiFiPAFAdvertiseParam & args)
{
    ChipLogProgress(DeviceLayer, "WiFi-PAF: Starting NAN publish");

    // Prevent double publish
    {
        NanMutexLock lock(mNanMutex);
        if (mPublishActive)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: Publish already active");
            return CHIP_ERROR_INCORRECT_STATE;
        }
    }

    // _WiFiPAFShutdown removes these when a session closes. Removed first so that neither is added twice.
    net_mgmt_del_event_callback(&mNanMgmtClbk);
    net_mgmt_del_event_callback(&mWifiStaMgmtClbk);
    net_mgmt_add_event_callback(&mNanMgmtClbk);
    net_mgmt_add_event_callback(&mWifiStaMgmtClbk);

    // Prepare commissioning data
    struct PAFPublishSSI ssi;
    ssi.DevOpCode = 0;

    // Get discriminator
    uint16_t discriminator;
    CHIP_ERROR err = DeviceLayer::GetCommissionableDataProvider()->GetSetupDiscriminator(discriminator);
    VerifyOrReturnError(err == CHIP_NO_ERROR, err, ChipLogError(DeviceLayer, "WiFi-PAF: Failed to get discriminator"));
    ssi.DevInfo = discriminator & 0x0FFF; // b15:b12 = advertisement version (0x0), b11:b0 = discriminator

    // Get Product ID (optional)
    uint16_t pid = 0;
    TEMPORARY_RETURN_IGNORED DeviceLayer::GetDeviceInstanceInfoProvider()->GetProductId(pid);
    ssi.ProductId = pid;

    // Get Vendor ID (optional)
    uint16_t vid = 0;
    TEMPORARY_RETURN_IGNORED DeviceLayer::GetDeviceInstanceInfoProvider()->GetVendorId(vid);
    ssi.VendorId = vid;

    ChipLogProgress(DeviceLayer, "WiFi-PAF: Publishing with discriminator=%u, VID=0x%04X, PID=0x%04X", ssi.DevInfo, ssi.VendorId,
                    ssi.ProductId);

    // Prepare NAN publish parameters
    wifi_nan_params params = {};
    params.op              = WIFI_NAN_OP_PUBLISH;

    // Service name
    static_assert(sizeof(kMatterNanServiceName) <= sizeof(params.publish.service_name), "Service name too long");
    Platform::CopyString(params.publish.service_name, kMatterNanServiceName);
    params.publish.service_name[sizeof(params.publish.service_name) - 1] = '\0';

    // Service protocol type
    params.publish.srv_proto_type = static_cast<wifi_nan_service_protocol_type>(kNanServiceProtocolTypeMatter);

    // TTL
    params.publish.ttl = kDefaultPublishTtl;

    // Frequency (use configured or default)
    params.publish.freq = (mApFreq != 0) ? mApFreq : kDefault24GHzFreq;

    // Frequency list (if provided)
    params.publish.freq_list[0] = '\0';
    if (args.freq_list_len > 0 && args.freq_list != nullptr)
    {
        constexpr size_t kMaxFreqEntries = 10;
        size_t copyLen                   = std::min(static_cast<size_t>(args.freq_list_len), kMaxFreqEntries);

        char * dst       = params.publish.freq_list;
        size_t remaining = sizeof(params.publish.freq_list);
        for (size_t i = 0; i < copyLen && remaining > 1; i++)
        {
            int written = snprintf(dst, remaining, "%u%s", args.freq_list[i], (i < copyLen - 1) ? "," : "");
            if (written < 0 || static_cast<size_t>(written) >= remaining)
            {
                break;
            }
            dst += written;
            remaining -= static_cast<size_t>(written);
        }
    }

    // Service Specific Information (SSI) - copy into inline array
    static_assert(sizeof(ssi) <= sizeof(params.publish.ssi), "SSI too large for NAN publish buffer");
    memcpy(params.publish.ssi, &ssi, sizeof(ssi));
    params.publish.ssi_len = sizeof(ssi);

    // Publish flags
    params.publish.unsolicited = true;
    params.publish.solicited   = true;
    params.publish.fsd         = true;

    // Call Zephyr NAN API
    int ret = net_mgmt(NET_REQUEST_WIFI_NAN, mWiFiIface, &params, sizeof(params));
    if (ret != 0)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: NAN publish failed: %d", ret);
        return CHIP_ERROR_INTERNAL;
    }

    // Parse publish ID from response
    params.resp[sizeof(params.resp) - 1] = '\0';
    uint32_t publishId                   = 0;
    if (sscanf(params.resp, "%u", &publishId) == 1)
    {
        {
            NanMutexLock lock(mNanMutex);
            mCurrentPublishId = publishId;
            mPublishActive    = true;
            mPeerRegistered   = false; // Reset for new publish
        }

        args.publish_id = publishId;

        ChipLogProgress(DeviceLayer, "WiFi-PAF: Publish started successfully, ID=%u", publishId);

        // Register session with PAF layer
        WiFiPAF::WiFiPAFSession sessionInfo = {};
        sessionInfo.role                    = WiFiPAF::WiFiPafRole::kWiFiPafRole_Publisher;
        sessionInfo.id                      = publishId;

        WiFiPAF::WiFiPAFLayer & pafLayer = WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer();
        err                              = pafLayer.AddPafSession(WiFiPAF::PafInfoAccess::kAccSessionId, sessionInfo);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: Failed to register PAF session: %" CHIP_ERROR_FORMAT, err.Format());
            TEMPORARY_RETURN_IGNORED _WiFiPAFCancelPublish(publishId);
            return err;
        }

        return CHIP_NO_ERROR;
    }
    else
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Failed to parse publish ID from response");
        return CHIP_ERROR_INTERNAL;
    }
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFCancelPublish(uint32_t PublishId)
{
    ChipLogProgress(DeviceLayer, "WiFi-PAF: Canceling publish ID=%u", PublishId);

    {
        NanMutexLock lock(mNanMutex);
        if (!mPublishActive)
        {
            ChipLogProgress(DeviceLayer, "WiFi-PAF: No active publish to cancel");
            return CHIP_NO_ERROR;
        }

        // Verify the ID matches the current publish
        if (mCurrentPublishId != PublishId)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: Publish ID mismatch (current=%u, requested=%u)", mCurrentPublishId, PublishId);
            return CHIP_ERROR_INCORRECT_STATE;
        }
    }

    wifi_nan_params params = {};
    params.op              = WIFI_NAN_OP_CANCEL_PUBLISH;
    params.cancel_id       = static_cast<uint8_t>(PublishId);

    int ret = net_mgmt(NET_REQUEST_WIFI_NAN, mWiFiIface, &params, sizeof(params));
    if (ret != 0)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Cancel publish failed: %d", ret);
        return CHIP_ERROR_INTERNAL;
    }

    // Clean up state
    {
        NanMutexLock lock(mNanMutex);
        mPublishActive    = false;
        mCurrentPublishId = 0;
        mPeerRegistered   = false;
    }

    // Remove session from PAF layer
    WiFiPAF::WiFiPAFSession sessionInfo = {};
    sessionInfo.id                      = PublishId;
    WiFiPAF::WiFiPAFLayer & pafLayer    = WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer();
    CHIP_ERROR err                      = pafLayer.RmPafSession(WiFiPAF::PafInfoAccess::kAccSessionId, sessionInfo);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Failed to remove PAF session: %" CHIP_ERROR_FORMAT, err.Format());
    }

    ChipLogProgress(DeviceLayer, "WiFi-PAF: Publish canceled successfully");

    return CHIP_NO_ERROR;
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFSubscribe(const uint16_t & connDiscriminator, void * appState,
                                                             ConnectivityManager::OnConnectionCompleteFunct onSuccess,
                                                             ConnectivityManager::OnConnectionErrorFunct onError)
{
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFCancelSubscribe(uint32_t SubscribeId)
{
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFCancelIncompleteSubscribe()
{
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFSend(const WiFiPAF::WiFiPAFSession & TxInfo,
                                                        System::PacketBufferHandle && msgBuf)
{
    VerifyOrReturnError(!msgBuf.IsNull(), CHIP_ERROR_INVALID_ARGUMENT,
                        ChipLogError(DeviceLayer, "WiFi-PAF: Invalid packet buffer"));
    ChipLogProgress(DeviceLayer, "WiFi-PAF: Sending PAF frame, length=%u", static_cast<unsigned>(msgBuf->DataLength()));

    // Ensure outgoing message fits in a single contiguous packet buffer, as currently required by the
    // message fragmentation and reassembly engine.
    if (msgBuf->HasChainedBuffer())
    {
        msgBuf->CompactHead();
        VerifyOrReturnError(!msgBuf->HasChainedBuffer(), CHIP_ERROR_BUFFER_TOO_SMALL,
                            ChipLogError(DeviceLayer, "WiFi-PAF: Message too large to compact"));
    }

    wifi_nan_params params = {};
    params.op              = WIFI_NAN_OP_TRANSMIT;
    // Set handle (publish/subscribe ID)
    params.transmit.handle = static_cast<uint8_t>(TxInfo.id);
    // Set peer instance ID
    params.transmit.req_instance_id = static_cast<uint8_t>(TxInfo.peer_id);

    // Set peer MAC address
    static_assert(sizeof(params.transmit.peer_addr) >= sizeof(TxInfo.peer_addr), "Peer address buffer too small");
    memcpy(params.transmit.peer_addr, TxInfo.peer_addr, sizeof(TxInfo.peer_addr));

    // Set SSI payload (copy into inline array; net_mgmt is synchronous so lifetime is safe)
    size_t dataLen = msgBuf->DataLength();
    static_assert(sizeof(params.transmit.ssi) >= CHIP_PAF_DEFAULT_MTU, "SSI buffer too small for PAF MTU");
    VerifyOrReturnError(dataLen <= sizeof(params.transmit.ssi), CHIP_ERROR_MESSAGE_TOO_LONG,
                        ChipLogError(DeviceLayer, "WiFi-PAF: Frame too large: %u", static_cast<unsigned>(dataLen)));
    memcpy(params.transmit.ssi, msgBuf->Start(), dataLen);
    params.transmit.ssi_len = static_cast<uint16_t>(dataLen);

    int ret = net_mgmt(NET_REQUEST_WIFI_NAN, mWiFiIface, &params, sizeof(params));
    if (ret != 0)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Transmit failed: %d", ret);
        return CHIP_ERROR_INTERNAL;
    }

    // Post write done event
    ChipDeviceEvent event = {};
    event.Type            = DeviceEventType::kCHIPoWiFiPAFWriteDone;
    memcpy(&event.CHIPoWiFiPAFReceived.SessionInfo, &TxInfo, sizeof(WiFiPAF::WiFiPAFSession));
    event.CHIPoWiFiPAFReceived.result = true; // Indicate success
    PlatformMgr().PostEventOrDie(&event);

    ChipLogProgress(DeviceLayer, "WiFi-PAF: Frame sent successfully");
    return CHIP_NO_ERROR;
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_WiFiPAFShutdown(uint32_t id, WiFiPAF::WiFiPafRole role)
{
    ChipLogProgress(DeviceLayer, "WiFi-PAF: Shutting down, role=%d, id=%u", static_cast<int>(role), id);

    CHIP_ERROR err = CHIP_NO_ERROR;

    switch (role)
    {
    case WiFiPAF::WiFiPafRole::kWiFiPafRole_Publisher:
        err = _WiFiPAFCancelPublish(id);
        break;

    case WiFiPAF::WiFiPafRole::kWiFiPafRole_Subscriber:
        ChipLogProgress(DeviceLayer, "WiFi-PAF: Subscriber role is not supported, no action taken");
        break;

    default:
        ChipLogError(DeviceLayer, "WiFi-PAF: Unknown role: %d", static_cast<int>(role));
        err = CHIP_ERROR_INVALID_ARGUMENT;
        break;
    }

    // Deregister event callbacks to prevent handler from firing after shutdown
    net_mgmt_del_event_callback(&mNanMgmtClbk);
    net_mgmt_del_event_callback(&mWifiStaMgmtClbk);
    ChipLogProgress(DeviceLayer, "WiFi-PAF: Event callbacks deregistered");

    return err;
}

void ConnectivityManagerImplWiFiPAF::OnNanReplied(const wifi_nan_replied_event * event)
{
    VerifyOrReturn(event != nullptr, ChipLogError(DeviceLayer, "WiFi-PAF: OnNanReplied: null event"));

    {
        NanMutexLock lock(mNanMutex);

        // Verify this is for our active publish
        if (event->publish_id != mCurrentPublishId)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: Publish ID mismatch! Expected %u, got %u", mCurrentPublishId, event->publish_id);
            return;
        }

        // Early check for duplicate
        if (mPeerRegistered)
        {
            ChipLogProgress(DeviceLayer, "WiFi-PAF: Peer already registered, skipping duplicate");
            return;
        }
    }

    ChipLogProgress(DeviceLayer, "WiFi-PAF: NAN replied - publish_id=%u, subscribe_id=%u", event->publish_id, event->subscribe_id);

    // Populate session info
    WiFiPAF::WiFiPAFSession sessionInfo = {};
    sessionInfo.role                    = WiFiPAF::WiFiPafRole::kWiFiPafRole_Publisher;
    sessionInfo.id                      = event->publish_id;
    sessionInfo.peer_id                 = event->subscribe_id;
    static_assert(sizeof(sessionInfo.peer_addr) >= sizeof(event->peer_addr), "Peer address buffer mismatch");
    memcpy(sessionInfo.peer_addr, event->peer_addr, sizeof(event->peer_addr));

    auto * sess = chip::Platform::New<WiFiPAF::WiFiPAFSession>(sessionInfo);
    VerifyOrReturn(sess != nullptr, ChipLogError(DeviceLayer, "WiFi-PAF: Failed to allocate session"));

    CHIP_ERROR schedErr = DeviceLayer::SystemLayer().ScheduleLambda([this, sess]() {
        // Update PAF layer's persistent session
        WiFiPAF::WiFiPAFLayer & pafLayer   = WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer();
        WiFiPAF::WiFiPAFSession * pPafInfo = pafLayer.GetPAFInfo(WiFiPAF::PafInfoAccess::kAccSessionId, *sess);

        if (pPafInfo == nullptr)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: Session not found in PAF layer (id=%u)", sess->id);
            Platform::Delete(sess);
            return;
        }

        // Double-check on CHIP thread to avoid race conditions
        {
            NanMutexLock lock(mNanMutex);
            if (mPeerRegistered)
            {
                ChipLogProgress(DeviceLayer, "WiFi-PAF: Race condition detected, peer already registered");
                Platform::Delete(sess);
                return;
            }

            // Update PAF layer session
            pPafInfo->peer_id = sess->peer_id;
            memcpy(pPafInfo->peer_addr, sess->peer_addr, sizeof(sess->peer_addr));

            // Mark as peer registered
            mPeerRegistered = true;
        }

        ChipLogProgress(DeviceLayer, "WiFi-PAF: Updated PAF layer session with peer info");

        CHIP_ERROR initErr = pafLayer.HandleTransportConnectionInitiated(*sess);
        if (initErr != CHIP_NO_ERROR)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: HandleTransportConnectionInitiated failed: %" CHIP_ERROR_FORMAT, initErr.Format());
            // Rollback on failure
            {
                NanMutexLock lock(mNanMutex);
                mPeerRegistered = false;
            }
        }
        else
        {
            ChipLogProgress(DeviceLayer, "WiFi-PAF: Endpoint created, waiting for subscriber to connect");
        }

        // Free after handling
        Platform::Delete(sess);
    });

    if (schedErr != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Failed to schedule Lambda: %" CHIP_ERROR_FORMAT, schedErr.Format());
        Platform::Delete(sess);
        return;
    }
}

void ConnectivityManagerImplWiFiPAF::OnNanReceive(const wifi_nan_receive_event * event)
{
    VerifyOrReturn(event != nullptr, ChipLogError(DeviceLayer, "WiFi-PAF: OnNanReceive: null event"));

    // Verify that the event belongs to our active session
    bool isActiveSession;
    {
        NanMutexLock lock(mNanMutex);
        isActiveSession = (mPublishActive && event->id == mCurrentPublishId);
    }
    VerifyOrReturn(isActiveSession, ChipLogProgress(DeviceLayer, "WiFi-PAF: Ignoring event for inactive session %u", event->id));

    VerifyOrReturn(
        event->ssi_len > 0 && event->ssi_len <= sizeof(event->ssi),
        ChipLogError(DeviceLayer, "WiFi-PAF: OnNanReceive: invalid SSI length %u", static_cast<unsigned>(event->ssi_len)));

    ChipLogProgress(DeviceLayer, "WiFi-PAF: NAN receive - id=%u, peer_id=%u, len=%u", event->id, event->peer_instance_id,
                    static_cast<unsigned>(event->ssi_len));

    // Populate session info
    WiFiPAF::WiFiPAFSession sessionInfo = {};
    sessionInfo.id                      = event->id;
    sessionInfo.peer_id                 = event->peer_instance_id;
    static_assert(sizeof(sessionInfo.peer_addr) >= sizeof(event->peer_addr), "Peer address buffer mismatch");
    memcpy(sessionInfo.peer_addr, event->peer_addr, sizeof(event->peer_addr));

    // Create packet buffer (copies data from inline SSI array)
    System::PacketBufferHandle buf = System::PacketBufferHandle::NewWithData(event->ssi, event->ssi_len);
    VerifyOrReturn(!buf.IsNull(), ChipLogError(DeviceLayer, "WiFi-PAF: Failed to allocate packet buffer"));

    // Post Matter event
    ChipDeviceEvent matterEvent = {};
    matterEvent.Type            = DeviceEventType::kCHIPoWiFiPAFReceived;
    memcpy(&matterEvent.CHIPoWiFiPAFReceived.SessionInfo, &sessionInfo, sizeof(WiFiPAF::WiFiPAFSession));
    matterEvent.CHIPoWiFiPAFReceived.Data = std::move(buf).UnsafeRelease();
    PlatformMgr().PostEventOrDie(&matterEvent);
}

void ConnectivityManagerImplWiFiPAF::OnNanPublishTerminated(const wifi_nan_terminated_event * event)
{
    VerifyOrReturn(event != nullptr, ChipLogError(DeviceLayer, "WiFi-PAF: OnNanPublishTerminated: null event"));
    ChipLogProgress(DeviceLayer, "WiFi-PAF: NAN publish terminated - publish_id=%u, reason=%s", event->id, event->reason);

    // Marshal to CHIP thread to safely access PAF layer and post events
    uint8_t terminatedId = event->id;
    CHIP_ERROR schedErr  = DeviceLayer::SystemLayer().ScheduleLambda([this, terminatedId]() {
        // Clean up state
        if (terminatedId == mCurrentPublishId)
        {
            {
                NanMutexLock lock(mNanMutex);
                mCurrentPublishId = 0;
                mPublishActive    = false;
                mPeerRegistered   = false;
            }
        }

        // Remove session from PAF layer
        WiFiPAF::WiFiPAFSession sessionInfo = {};
        sessionInfo.id                      = terminatedId;
        WiFiPAF::WiFiPAFLayer & pafLayer    = WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer();
        CHIP_ERROR err                      = pafLayer.RmPafSession(WiFiPAF::PafInfoAccess::kAccSessionId, sessionInfo);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(DeviceLayer, "WiFi-PAF: Failed to remove PAF session: %" CHIP_ERROR_FORMAT, err.Format());
        }

        // Post Matter event
        ChipDeviceEvent matterEvent = {};
        matterEvent.Type            = DeviceEventType::kCHIPoWiFiPAFCancelConnect;
        PlatformMgr().PostEventOrDie(&matterEvent);
    });
    if (schedErr != CHIP_NO_ERROR)
    {
        ChipLogError(DeviceLayer, "WiFi-PAF: Failed to schedule OnNanPublishTerminated: %" CHIP_ERROR_FORMAT, schedErr.Format());
    }
}

ConnectivityManagerImplWiFiPAF & ConnectivityManagerImplWiFiPAF::GetInstance()
{
    return static_cast<ConnectivityManagerImplWiFiPAF &>(ConnectivityMgrImpl());
}

#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 2, 0)
void ConnectivityManagerImplWiFiPAF::NanMgmtEventHandler(net_mgmt_event_callback * cb, uint64_t mgmtEvent, net_if * iface)
#else
void ConnectivityManagerImplWiFiPAF::NanMgmtEventHandler(net_mgmt_event_callback * cb, uint32_t mgmtEvent, net_if * iface)
#endif
{
    // Get instance reference
    ConnectivityManagerImplWiFiPAF & self = GetInstance();

    // Validate interface
    if (iface != self.mWiFiIface)
    {
        return;
    }

    switch (mgmtEvent)
    {
    case NET_EVENT_WIFI_NAN_REPLIED: {
        const wifi_nan_replied_event * event = static_cast<const wifi_nan_replied_event *>(cb->info);
        if (event != nullptr)
        {
            // NAN traffic observed: release the post-association hold, if any.
            self.PafChannelNoteNanActivity();
            self.OnNanReplied(event);
        }
        break;
    }

    case NET_EVENT_WIFI_NAN_RECEIVE: {
        const wifi_nan_receive_event * event = static_cast<const wifi_nan_receive_event *>(cb->info);
        if (event != nullptr)
        {
            // NAN traffic observed: release the post-association hold, if any.
            self.PafChannelNoteNanActivity();
            self.OnNanReceive(event);
        }
        break;
    }

    case NET_EVENT_WIFI_NAN_PUBLISH_TERMINATED: {
        const wifi_nan_terminated_event * event = static_cast<const wifi_nan_terminated_event *>(cb->info);
        if (event != nullptr)
        {
            self.OnNanPublishTerminated(event);
        }
        break;
    }

    default:
        ChipLogError(DeviceLayer, "WiFi-PAF: Unexpected NAN event: 0x" ChipLogFormatX64, ChipLogValueX64(mgmtEvent));
        break;
    }
}

#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 2, 0)
void ConnectivityManagerImplWiFiPAF::WifiStaMgmtEventHandler(net_mgmt_event_callback * cb, uint64_t mgmtEvent, net_if * iface)
#else
void ConnectivityManagerImplWiFiPAF::WifiStaMgmtEventHandler(net_mgmt_event_callback * cb, uint32_t mgmtEvent, net_if * iface)
#endif
{
    ConnectivityManagerImplWiFiPAF & self = GetInstance();

    if (iface != self.mWiFiIface)
    {
        return;
    }

    switch (mgmtEvent)
    {
    case NET_EVENT_WIFI_CONNECT_RESULT: {
        const wifi_status * status = static_cast<const wifi_status *>(cb->info);
        if (status != nullptr && status->conn_status == WIFI_STATUS_CONN_SUCCESS)
        {
            // Only transition to kAwaitingNan if we were in a PAF-initiated join (kConnecting).
            // Unrelated reconnects (e.g., WiFi recovery) should not block PAF sends.
            PafChannelState prior = self.mPafChannelState.load();
            if (prior != PafChannelState::kConnecting)
            {
                break;
            }

            // Station associated. NAN needs a little longer than the link to resume, so hold PAF
            // frames until NAN traffic is seen or the recovery timer fires. Bump the recovery id
            // first so a timer left over from a previous join cannot release this one.
            self.mNanRecoveryId++;
            self.mPafChannelState.store(PafChannelState::kAwaitingNan);
            ChipLogProgress(DeviceLayer, "WiFi-PAF: station associated, awaiting NAN recovery");
            // StartTimer must run on the CHIP thread; this handler runs on the net_mgmt thread.
            LogErrorOnFailure(DeviceLayer::SystemLayer().ScheduleLambda([]() { GetInstance().ArmNanRecoveryTimer(); }));
        }
        else
        {
            // Association failed. PAF does not need the station link, so release held frames now.
            self.mPafChannelState.store(PafChannelState::kAvailable);
            ChipLogProgress(DeviceLayer, "WiFi-PAF: station association failed, PAF channel available");
            LogErrorOnFailure(
                DeviceLayer::SystemLayer().ScheduleLambda([]() { WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().DrivePendingSends(); }));
        }
        break;
    }

    case NET_EVENT_WIFI_DISCONNECT_RESULT: {
        // Only release if an established link went down (kAwaitingNan). Do not release during a
        // join (kConnecting): WiFiManager disconnects before (re)associating, and that deliberate
        // disconnect also lands here - releasing then would let frames out mid-association.
        PafChannelState expected = PafChannelState::kAwaitingNan;
        if (self.mPafChannelState.compare_exchange_strong(expected, PafChannelState::kAvailable))
        {
            ChipLogProgress(DeviceLayer, "WiFi-PAF: station disconnected, PAF channel available");
            LogErrorOnFailure(
                DeviceLayer::SystemLayer().ScheduleLambda([]() { WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().DrivePendingSends(); }));
        }
        break;
    }

    default:
        break;
    }
}

void ConnectivityManagerImplWiFiPAF::OnWiFiPAFPlatformEvent(const ChipDeviceEvent * event)
{
    WiFiPAF::WiFiPAFLayer & pafLayer = WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer();

    switch (event->Type)
    {
    case DeviceEventType::kCHIPoWiFiPAFReceived: {
        ChipLogProgress(DeviceLayer, "WiFi-PAF: event: kCHIPoWiFiPAFReceived");
        WiFiPAF::WiFiPAFSession rxInfo;
        memcpy(&rxInfo, &event->CHIPoWiFiPAFReceived.SessionInfo, sizeof(WiFiPAF::WiFiPAFSession));
        pafLayer.OnWiFiPAFMessageReceived(rxInfo, System::PacketBufferHandle::Adopt(event->CHIPoWiFiPAFReceived.Data));
        break;
    }

    case DeviceEventType::kCHIPoWiFiPAFWriteDone: {
        ChipLogProgress(DeviceLayer, "WiFi-PAF: event: kCHIPoWiFiPAFWriteDone");
        WiFiPAF::WiFiPAFSession txInfo;
        memcpy(&txInfo, &event->CHIPoWiFiPAFReceived.SessionInfo, sizeof(WiFiPAF::WiFiPAFSession));
        TEMPORARY_RETURN_IGNORED pafLayer.HandleWriteConfirmed(txInfo, event->CHIPoWiFiPAFReceived.result);
        break;
    }

    case DeviceEventType::kCHIPoWiFiPAFCancelConnect: {
        ChipLogProgress(DeviceLayer, "WiFi-PAF: event: kCHIPoWiFiPAFCancelConnect");
        // Connection was canceled or terminated
        // The PAF layer and NAN callbacks will handle cleanup
        break;
    }

    default:
        // Not a WiFi-PAF event, ignore
        break;
    }
}

void ConnectivityManagerImplWiFiPAF::_WiFiPAFSetParam(const ConnectivityManager::WiFiPAFAdvertiseParam & pafAdvParam)
{
    mPafAdvParam.freq_list_len = pafAdvParam.freq_list_len;
    if (mPafAdvParam.freq_list_len > 0)
    {
        mPafAdvParam.freq_list = std::make_unique<uint16_t[]>(mPafAdvParam.freq_list_len);
        for (size_t i = 0; i < mPafAdvParam.freq_list_len; i++)
        {
            mPafAdvParam.freq_list[i] = pafAdvParam.freq_list[i];
        }
    }
    else
    {
        mPafAdvParam.freq_list.reset();
    }
}

CHIP_ERROR ConnectivityManagerImplWiFiPAF::_SetWiFiPAFAdvertisingEnabled(bool enabled, uint32_t & publishId)
{
    if (enabled)
    {
        auto res = _WiFiPAFPublish(mPafAdvParam);
        if ((res == CHIP_NO_ERROR) && (mPafAdvParam.publish_id != WiFiPAF::kUndefinedWiFiPafSessionId))
        {
            publishId = mPafAdvParam.publish_id;
        }
        return res;
    }
    // Cancel publish; publishId must be valid
    VerifyOrReturnError((publishId != 0) && (publishId != WiFiPAF::kUndefinedWiFiPafSessionId), CHIP_ERROR_INCORRECT_STATE,
                        ChipLogError(DeviceLayer, "WiFi-PAF: _SetWiFiPAFAdvertisingEnabled: invalid publishId=%u", publishId));
    CHIP_ERROR err = _WiFiPAFCancelPublish(publishId);
    if (err == CHIP_NO_ERROR)
    {
        publishId = WiFiPAF::kUndefinedWiFiPafSessionId;
    }
    return err;
}

void ConnectivityManagerImplWiFiPAF::OnWiFiConnectStarted()
{
    // Flush any owed ack, then hold PAF frames before the internal scan moves the radio off the
    // NAN channel. Set kConnecting here (not after the scan) so the whole join is covered.
    WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().FlushPendingAcks();
    mPafChannelState.store(PafChannelState::kConnecting);
    ChipLogProgress(DeviceLayer, "WiFi-PAF: station join starting, holding PAF frames");
}

void ConnectivityManagerImplWiFiPAF::OnWiFiConnectFailed()
{
    // The join never reached the driver, so no connect-result event will arrive to release the
    // channel. Release it and wake queued sends rather than waiting on the resource timer.
    mPafChannelState.store(PafChannelState::kAvailable);
    ChipLogProgress(DeviceLayer, "WiFi-PAF: station join did not start, PAF channel available");
    WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().DrivePendingSends();
}

void ConnectivityManagerImplWiFiPAF::ArmNanRecoveryTimer()
{
    // Only meaningful while awaiting NAN after an association.
    VerifyOrReturn(mPafChannelState.load() == PafChannelState::kAwaitingNan);

    // Record which association this timer belongs to, so two joins in quick succession settle on
    // the later one. StartTimer() cancels any timer already registered for this handler+context.
    mArmedNanRecoveryId.store(mNanRecoveryId.load());
    LogErrorOnFailure(DeviceLayer::SystemLayer().StartTimer(
        System::Clock::Milliseconds32(CHIP_DEVICE_CONFIG_WIFIPAF_NAN_RECOVERY_TIMEOUT_MS), HandleNanRecoveryTimeout, this));
}

void ConnectivityManagerImplWiFiPAF::HandleNanRecoveryTimeout(System::Layer * layer, void * context)
{
    auto * self = static_cast<ConnectivityManagerImplWiFiPAF *>(context);

    // Only release the wait this timer was armed for.
    VerifyOrReturn(self->mArmedNanRecoveryId.load() == self->mNanRecoveryId.load());
    VerifyOrReturn(self->TryReleaseNanRecoveryWait());

    ChipLogProgress(DeviceLayer, "WiFi-PAF: no NAN activity after association; releasing PAF frames anyway");
    WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().DrivePendingSends();
}

bool ConnectivityManagerImplWiFiPAF::TryReleaseNanRecoveryWait()
{
    PafChannelState expected = PafChannelState::kAwaitingNan;
    return mPafChannelState.compare_exchange_strong(expected, PafChannelState::kAvailable);
}

void ConnectivityManagerImplWiFiPAF::PafChannelNoteNanActivity()
{
    // False on most frames: only the first NAN activity after an association has a wait to release.
    VerifyOrReturn(TryReleaseNanRecoveryWait());

    ChipLogProgress(DeviceLayer, "WiFi-PAF: NAN active again after association; releasing PAF frames");

    // Runs on the net_mgmt thread, so drive the queued sends on the CHIP thread.
    LogErrorOnFailure(
        DeviceLayer::SystemLayer().ScheduleLambda([]() { WiFiPAF::WiFiPAFLayer::GetWiFiPAFLayer().DrivePendingSends(); }));
}

} // namespace DeviceLayer
} // namespace chip
