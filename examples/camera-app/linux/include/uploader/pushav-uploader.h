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

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <curl/curl.h>
#include <filesystem>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <thread>
#include <unordered_map>

typedef struct UploadDataInfo
{
    char * mData;
    long mSize;
    long mBytesRead;
} PushAvUploadInfo;

class PushAVUploader
{
public:
    typedef struct CertificatesPathInfo
    {
        std::string mRootCert;
        std::string mDevCert;
        std::string mDevKey;
    } PushAVCertPath;

    typedef struct CertificatesInfo
    {
        std::vector<uint8_t> mRootCertBuffer;
        std::vector<uint8_t> mClientCertBuffer;
        std::vector<uint8_t> mClientKeyBuffer;
        std::vector<std::vector<uint8_t>> mIntermediateCertBuffer;
    } PushAVCertBuffer;

    PushAVUploader();
    ~PushAVUploader();

    void Start();
    void Stop();
    void AddUploadData(const std::string & filename, const std::string & url);
    /// True while uploads are queued or one is being sent. Callers that change the certificates must wait for false, so each
    /// upload uses the certificates of the endpoint it was queued for.
    bool HasPendingUploads()
    {
        std::lock_guard<std::mutex> lock(mQueueMutex);
        return !mAvData.empty() || mUploadInProgress;
    }

    /// Safe to call while the uploader thread is running; uploads already in progress keep the previous certificates.
    void setCertificateBuffer(const PushAVCertBuffer & certBuffer)
    {
        std::lock_guard<std::mutex> lock(mCertMutex);
        mCertBuffer = certBuffer;
    }
    void setCertificatePath(const PushAVCertPath & certPath) { mCertPath = certPath; }
    /// Safe to call while the uploader thread is running; a path being built keeps the previous names.
    void setStreamIdNameMap(const std::vector<std::string> & streamIdNameMap)
    {
        std::lock_guard<std::mutex> lock(mStreamIdNameMapMutex);
        mStreamIdNameMap = streamIdNameMap;
    }

private:
    /// Time the destructor allows, counted from the start of the destructor, for the worker thread's transfer in progress and
    /// then for uploading the files still queued.
    static constexpr std::chrono::seconds kDrainTimeout{ 5 };
    /// Lower bound for the time the drain gives one file, so that a long queue still leaves each file time to connect and send.
    /// The drain never runs past kDrainTimeout.
    static constexpr std::chrono::steady_clock::duration kMinDrainTransferTime{ std::chrono::seconds(1) };

    void ProcessQueue();

    /// Uploads one file. If deadline is set, each transfer attempt is limited to the time left until the deadline, and a failed
    /// attempt is not retried once the deadline has passed. Independently of deadline, a transfer stops once mShutdownDeadline
    /// has passed and is then not retried.
    void UploadData(std::pair<std::string, std::string> data,
                    std::optional<std::chrono::steady_clock::time_point> deadline = std::nullopt);
    CURLcode PerformUpload(CURL * curl, std::optional<std::chrono::steady_clock::time_point> deadline);
    bool IsPastShutdownDeadline() const { return std::chrono::steady_clock::now() >= mShutdownDeadline.load(); }

    PushAVCertPath mCertPath;
    PushAVCertBuffer mCertBuffer; // Guarded by mCertMutex.
    std::mutex mCertMutex;
    std::queue<std::pair<std::string, std::string>> mAvData;
    std::mutex mQueueMutex;
    bool mUploadInProgress = false; // Guarded by mQueueMutex.
    std::atomic<bool> mIsRunning;
    /// Set by the destructor before it joins the worker thread. Read by the curl progress callback of every transfer, on the
    /// worker thread and on the destructor's thread. time_point::max() means no shutdown is in progress.
    std::atomic<std::chrono::steady_clock::time_point> mShutdownDeadline{ std::chrono::steady_clock::time_point::max() };
    bool mAcceptingData = true; ///< Protected by mQueueMutex
    std::thread mUploaderThread;
    std::vector<std::string> mStreamIdNameMap; // Guarded by mStreamIdNameMapMutex.
    std::mutex mStreamIdNameMapMutex;

    std::vector<std::string> GetStreamIdNameMap()
    {
        std::lock_guard<std::mutex> lock(mStreamIdNameMapMutex);
        return mStreamIdNameMap;
    }
};
