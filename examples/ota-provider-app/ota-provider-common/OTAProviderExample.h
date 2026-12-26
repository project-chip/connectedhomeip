/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

#include <app-common/zap-generated/cluster-objects.h>
#include <app/CommandHandler.h>
#include <app/clusters/ota-provider/OTAProviderUserConsentDelegate.h>
#include <app/clusters/ota-provider/ota-provider-delegate.h>
#include <lib/core/OTAImageHeader.h>
#include <optional>
#include <ota-provider-common/BdxOtaSender.h>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * A reference implementation for an OTA Provider. Includes a method for providing a path to a local OTA file to serve.
 */
class OTAProviderExample : public chip::app::Clusters::OTAProviderDelegate
{
public:
    OTAProviderExample();

    using OTAQueryStatus       = chip::app::Clusters::OtaSoftwareUpdateProvider::OTAQueryStatus;
    using OTAApplyUpdateAction = chip::app::Clusters::OtaSoftwareUpdateProvider::OTAApplyUpdateAction;
    using DownloadProtocolEnum = chip::app::Clusters::OtaSoftwareUpdateProvider::DownloadProtocolEnum;

    static constexpr uint16_t kSwVersionStringMaxLen = 64;
    static constexpr uint16_t kOtaUrlMaxLen          = 512;
    static constexpr size_t kFilepathBufLen          = 256;
    static constexpr size_t kUriMaxLen               = 256;
    static constexpr size_t kMaxLocation             = 3;
    static constexpr size_t kMaxProtocolsSupported   = 4;
    // Update token is up to 32 bytes; hex-encoded string needs 2 chars per byte + null terminator.
    static constexpr size_t kUpdateTokenStrLen = 65;

    size_t kProtocolsSupportedCount = 0;

    struct DeviceSoftwareVersionModel
    {
        chip::VendorId vendorId;
        uint16_t productId;
        uint32_t softwareVersion;
        char softwareVersionString[kSwVersionStringMaxLen];
        uint16_t cDVersionNumber;
        bool softwareVersionValid;
        uint32_t minApplicableSoftwareVersion;
        uint32_t maxApplicableSoftwareVersion;
        char otaURL[kOtaUrlMaxLen];
        std::string otaFileDesignator;
    };

    //////////// OTAProviderDelegate Implementation ///////////////
    void HandleQueryImage(
        chip::app::CommandHandler * commandObj, const chip::app::ConcreteCommandPath & commandPath,
        const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::QueryImage::DecodableType & commandData) override;
    void HandleApplyUpdateRequest(
        chip::app::CommandHandler * commandObj, const chip::app::ConcreteCommandPath & commandPath,
        const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::ApplyUpdateRequest::DecodableType & commandData) override;
    void HandleNotifyUpdateApplied(
        chip::app::CommandHandler * commandObj, const chip::app::ConcreteCommandPath & commandPath,
        const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::NotifyUpdateApplied::DecodableType & commandData) override;

    //////////// OTAProviderExample public APIs ///////////////
    void SetOTAFilePath(const char * path);
    void SetImageUri(const char * imageUri);
    BdxOtaSender * GetBdxOtaSender() { return &mBdxOtaSender; }

    void SetOTACandidates(std::vector<OTAProviderExample::DeviceSoftwareVersionModel> candidates);
    void SetIgnoreQueryImageCount(uint32_t count) { mIgnoreQueryImageCount = count; }
    void SetIgnoreApplyUpdateCount(uint32_t count) { mIgnoreApplyUpdateCount = count; }
    void SetQueryImageStatus(OTAQueryStatus status) { mQueryImageStatus = status; }
    // When enabled, the configured QueryImageStatus (and its DelayedActionTime) is kept for
    // every QueryImageResponse instead of reverting to UpdateAvailable after the first one.
    void SetPersistQueryImageStatus(bool persist) { mPersistQueryImageStatus = persist; }
    OTAQueryStatus GetQueryImageStatus() const { return mQueryImageStatus; }
    uint32_t GetDelayedQueryActionTimeSec() const { return mDelayedQueryActionTimeSec; }

    // Applies the post-response transition of the QueryImage state: unless persistence is
    // enabled, revert QueryImageStatus to UpdateAvailable and DelayedActionTime to 0 so that
    // subsequent queries default to UpdateAvailable. Called at the end of HandleQueryImage;
    // exposed so the persistence behaviour can be unit tested without a full server/BDX stack.
    void ApplyQueryImageStatusAfterResponse();
    void SetApplyUpdateAction(chip::app::Clusters::OtaSoftwareUpdateProvider::OTAApplyUpdateAction action)
    {
        mUpdateAction = action;
    }
    void SetDelayedQueryActionTimeSec(uint32_t time) { mDelayedQueryActionTimeSec = time; }
    void SetDelayedApplyActionTimeSec(uint32_t time) { mDelayedApplyActionTimeSec = time; }
    void SetUserConsentDelegate(chip::ota::OTAProviderUserConsentDelegate * delegate) { mUserConsentDelegate = delegate; }
    void SetUserConsentNeeded(bool needed) { mUserConsentNeeded = needed; }
    void SetPollInterval(uint32_t interval)
    {
        if (interval != 0)
            mPollInterval = interval;
    }

    void SetMaxBDXBlockSize(uint16_t blockSize) { mMaxBDXBlockSize = blockSize; }

    uint16_t GetVendorId() const { return mVendorId; }
    uint16_t GetProductId() const { return mProductId; }
    uint16_t GetHardwareVersion() const { return mHardwareVersion; }
    uint32_t GetSoftwareVersion() const { return mRequestorSoftwareVersion; }
    // Variables used for named pipes
    bool GetApplyRequestSentStatus() const { return mApplyUpdateRequestSent; }
    chip::app::Clusters::OtaSoftwareUpdateProvider::OTAApplyUpdateAction GetApplyRequestActionStatus() const
    {
        return mApplyUpdateRequestActionSent;
    }
    uint32_t GetApplyRequestDelayStatus() const { return mApplyUpdateRequestDelaySent; }
    uint16_t GetApplyRequestCount() const { return mApplyUpdateRequestCount; }
    uint32_t GetQueryImageRequestCount() const { return mQueryImageRequestCount; }
    // Update token that was generated and sent in the most recent QueryImageResponse.
    // Empty string if no UpdateAvailable response has been sent yet.
    const char * GetUpdateToken() const { return mUpdateToken; }
    // Update token received in the most recent ApplyUpdateRequest from the requestor.
    // Empty string if no ApplyUpdateRequest has been received yet.
    const char * GetApplyUpdateRequestToken() const { return mApplyUpdateRequestUpdateToken; }
    // NewVersion field received in the most recent ApplyUpdateRequest from the requestor.
    uint32_t GetApplyUpdateRequestNewVersion() const { return mApplyUpdateRequestNewVersion; }
    const char * GetNotifyUpdateAppliedToken() const { return mNotifyUpdateAppliedToken; }
    uint32_t GetNotifyUpdateAppliedSoftwareVersion() const { return mNotifyUpdateAppliedSoftwareVersion; }
    // End of variables used for named pipes
    chip::Span<const DownloadProtocolEnum> GetProtocolsSupported() const
    {
        return chip::Span<const DownloadProtocolEnum>(mProtocolsSupported);
    }
    bool GetRequestorCanConsent() const { return mRequestorCanConsent; }
    const char * GetLocation() const { return mLocation; }
    bool GetUserConsentNeeded() const { return mUserConsentNeeded; }
    uint16_t GetMaxBlockSize() const { return mMaxBDXBlockSize; }
    std::optional<uint16_t> GetRequestedMaxBlockSize() const { return mBdxOtaSender.GetRequestedMaxBlockSize(); }

    const char * GetFilePathForDesignator(const char * designator) const;

private:
    bool SelectOTACandidate(const uint16_t requestorVendorID, const uint16_t requestorProductID,
                            const uint32_t requestorSoftwareVersion,
                            OTAProviderExample::DeviceSoftwareVersionModel & finalCandidate);

    chip::ota::UserConsentSubject
    GetUserConsentSubject(const chip::app::CommandHandler * commandObj, const chip::app::ConcreteCommandPath & commandPath,
                          const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::QueryImage::DecodableType & commandData,
                          uint32_t targetVersion);

    bool ParseOTAHeader(chip::OTAImageHeaderParser & parser, const char * otaFilePath, chip::OTAImageHeader & header);

    /**
     * Called to send the response for a QueryImage command. If an error is encountered, an error status will be sent.
     */
    void
    SendQueryImageResponse(chip::app::CommandHandler * commandObj, const chip::app::ConcreteCommandPath & commandPath,
                           const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::QueryImage::DecodableType & commandData);
    void
    SaveCommandSnapshot(const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::QueryImage::DecodableType & commandData);
    void SaveNotifyUpdateAppliedSnapshot(
        const chip::app::Clusters::OtaSoftwareUpdateProvider::Commands::NotifyUpdateApplied::DecodableType & commandData);

    std::string MapFileToDesignator(const std::string & filePath);

    BdxOtaSender mBdxOtaSender;
    std::vector<DeviceSoftwareVersionModel> mCandidates;
    std::unordered_map<std::string, std::string> mFileDesignatorMap;
    std::string mSelectedFileDesignator;
    char mImageUri[kUriMaxLen];
    bool mImageUriIsSupplied = false;
    OTAQueryStatus mQueryImageStatus;
    bool mPersistQueryImageStatus = false;
    OTAApplyUpdateAction mUpdateAction;
    uint32_t mIgnoreQueryImageCount;
    uint32_t mIgnoreApplyUpdateCount;
    uint32_t mDelayedQueryActionTimeSec;
    uint32_t mDelayedApplyActionTimeSec;
    chip::ota::OTAProviderUserConsentDelegate * mUserConsentDelegate;
    bool mUserConsentNeeded;
    uint32_t mSoftwareVersion;
    char mSoftwareVersionString[kSwVersionStringMaxLen];
    uint32_t mPollInterval;
    uint16_t mMaxBDXBlockSize;
    uint16_t mVendorId;
    uint16_t mProductId;
    uint16_t mHardwareVersion;
    uint32_t mRequestorSoftwareVersion;
    DownloadProtocolEnum mProtocolsSupported[kMaxProtocolsSupported];
    bool mRequestorCanConsent;
    char mLocation[kMaxLocation] = { 0, 0, 0 };
    bool mApplyUpdateRequestSent = false;
    OTAApplyUpdateAction mApplyUpdateRequestActionSent;
    uint32_t mApplyUpdateRequestDelaySent;
    u_int16_t mApplyUpdateRequestCount = 0;
    uint32_t mQueryImageRequestCount   = 0;
    // Hex-encoded update token issued in the most recent QueryImageResponse.
    char mUpdateToken[kUpdateTokenStrLen] = { 0 };
    // Hex-encoded update token received in the most recent ApplyUpdateRequest.
    char mApplyUpdateRequestUpdateToken[kUpdateTokenStrLen] = { 0 };
    // NewVersion field received in the most recent ApplyUpdateRequest.
    std::optional<uint16_t> mRequestedMaxBlockSize;
    uint32_t mApplyUpdateRequestNewVersion             = 0;
    char mNotifyUpdateAppliedToken[kUpdateTokenStrLen] = { 0 };
    uint32_t mNotifyUpdateAppliedSoftwareVersion       = 0;
};
