/*
 *    Copyright (c) 2022-2026 Project CHIP Authors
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

#ifdef CONFIG_CHIP_OTA_REQUESTOR
#include <app/clusters/ota-requestor/BDXDownloader.h>
#include <app/clusters/ota-requestor/CodegenIntegration.h>
#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
#include "AllDevicesOTA.h"
#include <lib/dnssd/Resolver.h>
#endif
#include <app/clusters/ota-requestor/DefaultOTARequestor.h>
#include <app/clusters/ota-requestor/DefaultOTARequestorDriver.h>
#include <app/clusters/ota-requestor/DefaultOTARequestorStorage.h>
#include <platform/telink/OTAImageProcessorImpl.h>

using namespace chip;
using namespace chip::DeviceLayer;
#endif

#include <zephyr/dfu/mcuboot.h>
#include <zephyr/logging/log.h>

#ifdef CONFIG_TELINK_OTA_MULTI_IMAGE_TEST
#include <lib/support/CodeUtils.h>
#include <zephyr/sys/crc.h>
#endif

LOG_MODULE_DECLARE(app, CONFIG_CHIP_APP_LOG_LEVEL);

#ifdef CONFIG_CHIP_OTA_REQUESTOR

namespace {

DefaultOTARequestorStorage sOTARequestorStorage;
DefaultOTARequestorDriver sOTARequestorDriver;
chip::BDXDownloader sBDXDownloader;
chip::DefaultOTARequestor sOTARequestor;
#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
OTARequestorAttributes sOTARequestorAttributes;
bool sNotifyUpdateAppliedPending = false;

void TryNotifyUpdateApplied()
{
    VerifyOrReturn(sNotifyUpdateAppliedPending);
    if (sOTARequestor.GetCurrentUpdateState() != OTARequestorInterface::OTAUpdateStateEnum::kApplying)
    {
        sNotifyUpdateAppliedPending = false;
        return;
    }
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    VerifyOrReturn(ConnectivityMgr().IsThreadAttached());
#elif CHIP_DEVICE_CONFIG_ENABLE_WIFI
    VerifyOrReturn(ConnectivityMgr().IsWiFiStationConnected());
#endif
    VerifyOrReturn(Dnssd::Resolver::Instance().IsInitialized());

    sNotifyUpdateAppliedPending = false;
    sOTARequestor.NotifyUpdateApplied();
}

void HandleOTAConnectivity(const ChipDeviceEvent * event, intptr_t)
{
    switch (event->Type)
    {
    case DeviceEventType::kDnssdInitialized:
    case DeviceEventType::kWiFiConnectivityChange:
    case DeviceEventType::kThreadStateChange:
    case DeviceEventType::kInterfaceIpAddressChanged:
        TryNotifyUpdateApplied();
        break;
    default:
        break;
    }
}

class AllDevicesOTAImageProcessor : public OTAImageProcessorImpl
{
public:
    CHIP_ERROR ConfirmCurrentImage() override
    {
        ReturnErrorOnFailure(OTAImageProcessorImpl::ConfirmCurrentImage());
        sNotifyUpdateAppliedPending = true;
        TryNotifyUpdateApplied();
        return CHIP_NO_ERROR;
    }
};

AllDevicesOTAImageProcessor sOTAImageProcessor;
#else
chip::DeviceLayer::OTAImageProcessorImpl sOTAImageProcessor;
#endif

#ifdef CONFIG_TELINK_OTA_MULTI_IMAGE_TEST
class TestExternalOTAImageHandler : public chip::DeviceLayer::ExternalOTAImageHandler
{
public:
    CHIP_ERROR Begin(uint32_t imageIndex, uint32_t imageSize) override
    {
        mSize  = imageSize;
        mBytes = 0;
        mCrc   = 0;
        LOG_INF("External OTA test: image %u, size %u", static_cast<unsigned>(imageIndex), static_cast<unsigned>(imageSize));
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR Write(chip::ByteSpan data) override
    {
        VerifyOrReturnError(data.size() <= mSize - mBytes, CHIP_ERROR_INVALID_ARGUMENT);
        mCrc = crc32_ieee_update(mCrc, data.data(), data.size());
        mBytes += static_cast<uint32_t>(data.size());
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR End() override
    {
        VerifyOrReturnError(mBytes == mSize, CHIP_ERROR_INVALID_ARGUMENT);
        LOG_INF("External OTA test: received %u bytes, CRC32 0x%08x", static_cast<unsigned>(mBytes), static_cast<unsigned>(mCrc));
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR Apply() override
    {
        LOG_INF("External OTA test: apply");
        return CHIP_NO_ERROR;
    }

    void Abort() override { LOG_INF("External OTA test: abort"); }

private:
    uint32_t mSize  = 0;
    uint32_t mBytes = 0;
    uint32_t mCrc   = 0;
};

TestExternalOTAImageHandler sExternalOTAImageHandler;
#endif
} // namespace

#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
chip::OTARequestorAttributes & chip::GetOTARequestorAttributes()
{
    return sOTARequestorAttributes;
}

chip::app::OtaFeature::Context chip::app::all_devices::GetOTARequestorContext()
{
    return { .otaCommands = sOTARequestor, .attributes = sOTARequestorAttributes };
}

CHIP_ERROR chip::app::all_devices::InitOTARequestor(Clusters::OTARequestorCluster & cluster)
#else
void InitBasicOTARequestor()
#endif
{
#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
    VerifyOrReturnError(GetRequestorInstance() == nullptr, CHIP_NO_ERROR);
#else
    VerifyOrReturn(GetRequestorInstance() == nullptr);
#endif

#ifdef CONFIG_TELINK_OTA_MULTI_IMAGE_TEST
    OTAImageProcessorImpl::SetExternalImageHandler(&sExternalOTAImageHandler);
#endif
    sOTAImageProcessor.SetOTADownloader(&sBDXDownloader);
    sBDXDownloader.SetImageProcessorDelegate(&sOTAImageProcessor);
    sOTARequestorStorage.Init(Server::GetInstance().GetPersistentStorage());
#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
    ReturnErrorOnFailure(sOTARequestor.Init(Server::GetInstance(), sOTARequestorStorage, sOTARequestorDriver, sBDXDownloader,
                                            sOTARequestorAttributes, cluster));
    ReturnErrorOnFailure(PlatformMgr().AddEventHandler(HandleOTAConnectivity, 0));
    // Confirm the image now, but wait for connectivity before notifying the provider.
    sOTARequestorDriver.SetSendNotifyUpdateApplied(false);
#else
    LogErrorOnFailure(sOTARequestor.Init(Server::GetInstance(), sOTARequestorStorage, sOTARequestorDriver, sBDXDownloader,
                                         GetOTARequestorAttributes(), GetDefaultOTARequestorEventGenerator()));
#endif
    chip::SetRequestorInstance(&sOTARequestor);
    sOTARequestorDriver.Init(&sOTARequestor, &sOTAImageProcessor);
#ifdef CONFIG_CHIP_TELINK_ALL_DEVICES_APP
    return CHIP_NO_ERROR;
#endif
}

#endif

void OtaConfirmNewImage()
{
    if (mcuboot_swap_type() == BOOT_SWAP_TYPE_REVERT)
    {
        int img_confirmation = boot_write_img_confirmed();
        if (img_confirmation)
        {
            LOG_ERR("Image not confirmed %d. Will be reverted!", img_confirmation);
        }
        else
        {
            LOG_INF("Image confirmed");
        }
    }
}
