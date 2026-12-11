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

#include "pushav-uploader.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <lib/support/logging/CHIPLogging.h>
#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <sys/stat.h>
#include <vector>

namespace {

bool IsManifestFile(const std::string & path)
{
    const std::filesystem::path extension = std::filesystem::path(path).extension();
    return extension == ".mpd" || extension == ".upload";
}

bool IsPastDeadline(std::optional<std::chrono::steady_clock::time_point> deadline)
{
    return deadline.has_value() && std::chrono::steady_clock::now() >= *deadline;
}

/// curl progress callback. clientp points to the uploader's shutdown deadline. A non-zero return makes curl stop the transfer
/// with CURLE_ABORTED_BY_CALLBACK.
int AbortTransferAfterShutdownDeadline(void * clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    const auto * shutdownDeadline = static_cast<const std::atomic<std::chrono::steady_clock::time_point> *>(clientp);
    return std::chrono::steady_clock::now() >= shutdownDeadline->load() ? 1 : 0;
}

} // namespace

PushAVUploader::PushAVUploader() : mIsRunning(false) {}

PushAVUploader::~PushAVUploader()
{
    const auto deadline = std::chrono::steady_clock::now() + kDrainTimeout;
    // Files upload in queue order, because a manifest describes the segments queued before it. A manifest queued last keeps
    // kMinDrainTransferTime at the end of the drain, so a slow backlog drops segments rather than that manifest.
    auto earlierFilesDeadline = deadline;
    {
        std::lock_guard<std::mutex> lock(mQueueMutex);
        mAcceptingData = false;
        if (!mAvData.empty() && IsManifestFile(mAvData.back().first))
        {
            earlierFilesDeadline = deadline - kMinDrainTransferTime;
        }
    }
    mShutdownDeadline = earlierFilesDeadline;

    // Join the worker first so that no other thread is in UploadData while the queue is drained here.
    Stop();

    std::vector<std::pair<std::string, std::string>> uploadJobs;
    {
        std::lock_guard<std::mutex> lock(mQueueMutex);
        while (!mAvData.empty())
        {
            uploadJobs.push_back(std::move(mAvData.front()));
            mAvData.pop();
        }
    }

    const bool hasTrailingManifest = !uploadJobs.empty() && IsManifestFile(uploadJobs.back().first);
    const size_t earlierFileCount  = hasTrailingManifest ? uploadJobs.size() - 1 : uploadJobs.size();
    for (size_t i = 0; i < earlierFileCount; ++i)
    {
        const auto now = std::chrono::steady_clock::now();
        if (now >= earlierFilesDeadline)
        {
            ChipLogError(Camera, "Uploader drain deadline passed, dropping %zu queued files, first dropped: %s",
                         earlierFileCount - i, uploadJobs[i].first.c_str());
            break;
        }
        if (!uploadJobs[i].first.empty() && !uploadJobs[i].second.empty())
        {
            // Split the time left across the files left, so that one slow transfer cannot use the whole budget.
            const auto filesLeft = static_cast<std::chrono::steady_clock::rep>(earlierFileCount - i);
            const auto share     = std::max((earlierFilesDeadline - now) / filesLeft, kMinDrainTransferTime);
            UploadData(std::move(uploadJobs[i]), std::min(earlierFilesDeadline, now + share));
        }
    }

    if (hasTrailingManifest && !uploadJobs.back().second.empty())
    {
        mShutdownDeadline = deadline;
        UploadData(std::move(uploadJobs.back()), deadline);
    }
}

// Helper function to convert certificate from DER format to PEM format
std::string DerCertToPem(const std::vector<uint8_t> & derData)
{
    const unsigned char * p = derData.data();
    X509 * cert             = d2i_X509(nullptr, &p, derData.size());
    if (!cert)
    {
        ChipLogError(Camera, "Failed to parse DER certificate of size: %zu", derData.size());
        return "";
    }

    BIO * bio = BIO_new(BIO_s_mem());
    if (!bio)
    {
        X509_free(cert);
        ChipLogError(Camera, "Failed to allocate BIO");
        return "";
    }

    if (!PEM_write_bio_X509(bio, cert))
    {
        BIO_free(bio);
        X509_free(cert);
        ChipLogError(Camera, "Failed to write PEM certificate");
        return "";
    }

    BUF_MEM * bptr;
    BIO_get_mem_ptr(bio, &bptr);
    std::string pem(bptr->data, bptr->length);

    BIO_free(bio);
    X509_free(cert);

    return pem;
}

// Helper function to convert ECDSA private key from DER format to PEM format
std::string ConvertECDSAPrivateKey_DER_to_PEM(const std::vector<uint8_t> & derData)
{
    const unsigned char * p = derData.data();

    EVP_PKEY * pkey = d2i_AutoPrivateKey(nullptr, &p, derData.size());
    if (!pkey)
    {
        ChipLogError(Camera, "Failed to parse DER ECDSA private key of size: %zu", derData.size());
        return "";
    }

    // Write PEM to memory BIO
    BIO * bio = BIO_new(BIO_s_mem());
    if (!bio)
    {
        EVP_PKEY_free(pkey);
        ChipLogError(Camera, "Failed to allocate BIO");
        return "";
    }

    // Use PEM_write_bio_PrivateKey to write the EVP_PKEY in PEM format.
    // This function handles the key type automatically.
    if (!PEM_write_bio_PrivateKey(bio, pkey, nullptr, nullptr, 0, nullptr, nullptr))
    {
        BIO_free(bio);
        EVP_PKEY_free(pkey);
        ChipLogError(Camera, "Failed to convert ECDSA key to PEM format");
        return "";
    }

    // Extract PEM string
    char * pemData = nullptr;
    long pemLen    = BIO_get_mem_data(bio, &pemData);
    std::string pemStr(pemData, pemLen);

    BIO_free(bio);
    EVP_PKEY_free(pkey);

    return pemStr;
}

// Helper function to read and print file content to log
std::string readAndPrintFile(const std::string & filePath)
{
    std::ifstream file(filePath, std::ios::binary);
    if (!file.is_open())
    {
        ChipLogDetail(Camera, "Failed to open file: %s", filePath.c_str());
        return "";
    }

    // Read the entire file content
    std::string fileContent((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    // Print the file content
    ChipLogDetail(Camera, "File:%s", filePath.c_str());
    ChipLogDetail(Camera, "Content:%s", fileContent.c_str());

    file.close();
    return fileContent;
}

void SaveCertToFile(const std::string & certData, const std::string & filePath)
{
    std::ofstream out(filePath, std::ios::binary);
    if (!out)
    {
        ChipLogDetail(Camera, "Failed to open file: %s", filePath.c_str());
        return;
    }
    out.write(certData.data(), certData.size());
    out.close();

    // Set file permissions to read/write for owner only (0600)
    if (chmod(filePath.c_str(), S_IRUSR | S_IWUSR) != 0)
    {
        ChipLogError(Camera, "Failed to set permissions for file: %s", filePath.c_str());
    }
}

void PushAVUploader::ProcessQueue()
{
    while (mIsRunning)
    {
        std::pair<std::string, std::string> uploadJob;
        {
            std::lock_guard<std::mutex> lock(mQueueMutex);
            if (!mAvData.empty())
            {
                uploadJob = std::move(mAvData.front());
                mAvData.pop();
                mUploadInProgress = true;
            }
        }
        if (!uploadJob.first.empty() && !uploadJob.second.empty())
        {
            UploadData(uploadJob);
        }
        else
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        std::lock_guard<std::mutex> lock(mQueueMutex);
        mUploadInProgress = false;
    }
}

void PushAVUploader::Start()
{
    if (!mIsRunning)
    {
        mIsRunning      = true;
        mUploaderThread = std::thread(&PushAVUploader::ProcessQueue, this);
    }
}

void PushAVUploader::Stop()
{
    if (mIsRunning)
    {
        mIsRunning = false;
        if (mUploaderThread.joinable())
        {
            mUploaderThread.join();
        }
    }
}

void PushAVUploader::AddUploadData(const std::string & filename, const std::string & url)
{
    ChipLogProgress(Camera, "Added file name %s to queue", filename.c_str());
    std::lock_guard<std::mutex> lock(mQueueMutex);
    if (!mAcceptingData)
    {
        ChipLogError(Camera, "Uploader is shutting down, not queuing %s", filename.c_str());
        return;
    }
    auto data = std::make_pair(filename, url);
    mAvData.push(data);
}

size_t PushAvUploadCb(void * ptr, size_t size, size_t nmemb, void * stream)
{
    int bufferSize            = (int) (size * nmemb);
    PushAvUploadInfo * upload = (PushAvUploadInfo *) stream;
    if (ptr == NULL)
    {
        ChipLogError(Camera, "Invalid destination pointer");
        return 0;
    }
    if ((size == 0) || (nmemb == 0) || ((size * nmemb) < 1))
    {
        ChipLogError(Camera, "Zero buffer size = %zu nmemb = %zu %zu\n", size, nmemb, size * nmemb);
        return 0;
    }
    long remaining          = upload->mSize - upload->mBytesRead;
    unsigned long copyChunk = (unsigned long) ((remaining < bufferSize) ? remaining : bufferSize);

    if (copyChunk)
    {
        memcpy(ptr, upload->mData + upload->mBytesRead, copyChunk);
        upload->mBytesRead += copyChunk;
    }
    return (size_t) copyChunk;
}

std::string ProcessInitUploadPath(std::string path, const std::vector<std::string> & streamIdNameMap)
{
    auto result = std::move(path);
    // Replace stream ID placeholder #__X__# with stream name
    const auto startPos = result.find("#__");
    const auto endPos   = result.find("__#");
    if (startPos != std::string::npos && endPos != std::string::npos && startPos + 4 == endPos)
    {
        const int streamId = result[startPos + 3] - '0';
        if (streamId >= 0 && streamId < static_cast<int>(streamIdNameMap.size()))
        {
            // Path traversal check - reject if stream name contains dangerous characters
            if (streamIdNameMap[streamId].find("..") != std::string::npos ||
                streamIdNameMap[streamId].find('/') != std::string::npos)
            {
                ChipLogError(Camera, "Invalid stream name '%s' detected, rejecting to prevent path traversal",
                             streamIdNameMap[streamId].c_str());
                return path;
            }
            result.replace(startPos, 7, streamIdNameMap[streamId] + "/" + streamIdNameMap[streamId]);
        }
        else
        {
            ChipLogError(Camera, "Stream ID %d not found in streamIdNameMap", streamId);
            return path;
        }
    }
    ChipLogDetail(Camera, "Processed init upload path to %s", result.c_str());
    return result;
}

std::string ProcessM4SUploadPath(std::string path, const std::vector<std::string> & streamIdNameMap)
{
    auto result = std::move(path);

    // Replace stream ID placeholder #__X__# with stream name
    const auto startPos = result.find("#__");
    const auto endPos   = result.find("__#");

    if (startPos != std::string::npos && endPos != std::string::npos && startPos + 4 == endPos)
    {
        const int streamId = result[startPos + 3] - '0';

        if (streamId >= 0 && streamId < static_cast<int>(streamIdNameMap.size()))
        {
            // Path traversal check - reject if stream name contains dangerous characters
            if (streamIdNameMap[streamId].find("..") != std::string::npos ||
                streamIdNameMap[streamId].find('/') != std::string::npos)
            {
                ChipLogError(Camera, "Invalid stream name '%s' detected, rejecting to prevent path traversal",
                             streamIdNameMap[streamId].c_str());
                return path;
            }
            result.replace(startPos, 7, streamIdNameMap[streamId] + "/");
        }
        else
        {
            return path;
        }
    }

    // FFmpeg names segment files starting from 0001, but the spec requires segment
    // numbering to start from 1001. Add offset of 1000 to convert file segment
    // numbers to spec-compliant segment numbers in the upload path.
    // e.g., segment_0001.m4s on disk -> segment_1001.m4s on server
    const std::string segPrefix = "segment_";
    const auto segPos           = result.find(segPrefix);
    if (segPos != std::string::npos)
    {
        const auto numStart = segPos + segPrefix.length();
        const auto numEnd   = result.find(".m4s", numStart);
        if (numEnd != std::string::npos)
        {
            std::string numStr = result.substr(numStart, numEnd - numStart);
            bool valid         = !numStr.empty();
            for (char c : numStr)
            {
                if (!std::isdigit(static_cast<unsigned char>(c)))
                {
                    valid = false;
                    break;
                }
            }
            if (valid)
            {
                char * endPtr = nullptr;
                long segNum   = std::strtol(numStr.c_str(), &endPtr, 10);
                // Per spec, SegmentNumber is uint16 (range 1001-65535). In practice,
                // SegmentNumber will never exceed 9999 due to session duration limits
                // (5 min max / 500ms min segment duration = ~600 segments max per session).
                // Verify the parsed value is non-negative and that adding the +1000 offset
                // won't exceed the spec's uint16 type limit.
                if (endPtr == numStr.c_str() || segNum < 0 || segNum > UINT16_MAX - 1000)
                {
                    ChipLogError(Camera, "Segment number out of range: %s", numStr.c_str());
                    return path;
                }
                segNum += 1000; // Offset: 1 -> 1001, 2 -> 1002, etc.
                result.replace(numStart, numEnd - numStart, std::to_string(segNum));
            }
            else
            {
                ChipLogError(Camera, "Failed to parse segment number from path: %s", result.c_str());
                return path;
            }
        }
    }

    ChipLogDetail(Camera, "Updated M4S upload path to %s", result.c_str());
    return result;
}

CURLcode PushAVUploader::PerformUpload(CURL * curl, std::optional<std::chrono::steady_clock::time_point> deadline)
{
    if (deadline.has_value())
    {
        const auto remainingMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now()).count();
        if (remainingMs <= 0)
        {
            ChipLogError(Camera, "Uploader drain deadline passed, skipping upload attempt");
            return CURLE_OPERATION_TIMEDOUT;
        }
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(remainingMs));
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(remainingMs));
    }
    return curl_easy_perform(curl);
}

void PushAVUploader::UploadData(std::pair<std::string, std::string> data,
                                std::optional<std::chrono::steady_clock::time_point> deadline)
{
    CURL * curl = curl_easy_init();
    if (!curl)
    {
        ChipLogError(Camera, "Failed to initialize CURL");
        return;
    }

    std::ifstream file(data.first.c_str(), std::ios::binary);
    if (!file)
    {
        ChipLogError(Camera, "Failed to open file %s", data.first.c_str());
        curl_easy_cleanup(curl);
        return;
    }
    file.seekg(0, std::ios::end);
    unsigned long size = (unsigned long) file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<char> buffer(size);
    if (!file.read(buffer.data(), static_cast<std::streamsize>(size)))
    {
        ChipLogError(Camera, "Failed to read file into buffer");
        file.close();
        curl_easy_cleanup(curl);
        return;
    }
    file.close();

    PushAvUploadInfo upload;
    upload.mData                = buffer.data();
    upload.mSize                = static_cast<long>(size);
    upload.mBytesRead           = 0;
    struct curl_slist * headers = nullptr;

    // Determine content type based on file extension
    std::string contentType = "application/*"; // Default fallback
    std::string fullPath    = data.first;
    // Extract file extension from full path using std::filesystem
    std::filesystem::path filePath(data.first);
    std::filesystem::path extension = filePath.extension();
    // .upload files are MPD snapshots named <manifest>.<snapshot number>.upload, uploaded as <manifest>
    bool isUploadMpd    = (extension == ".upload");
    bool isMpdExtension = (extension == ".mpd");
    if (isUploadMpd)
    {
        const std::filesystem::path manifestPath = filePath.parent_path() / filePath.stem().stem();
        if (manifestPath.extension() == ".mpd")
        {
            contentType = "application/dash+xml";
            fullPath    = manifestPath.string();
        }
    }
    else if (isMpdExtension)
    {
        contentType = "application/dash+xml"; // Manifest file
    }
    else if (extension == ".m4s")
    {
        contentType = "video/iso.segment"; // Media segment
        fullPath    = ProcessM4SUploadPath(data.first, GetStreamIdNameMap());
    }
    else if (extension == ".init")
    {
        contentType = "video/mp4"; // Initialization segment
        fullPath    = ProcessInitUploadPath(data.first, GetStreamIdNameMap());
    }

    std::string contentTypeHeader = "Content-Type: " + contentType;
    headers                       = curl_slist_append(headers, contentTypeHeader.c_str());

    // Extract the filename from the full path
    std::string filename = "";
    std::string baseUrl  = data.second;
    std::string fullUrl;

    // Declare all variables that are used after goto cleanup
    std::string rootCertPEM;
    std::string clientCertPEM;
    std::string derKeyToPemstr;
    PushAVCertBuffer certBuffer;
    std::error_code ec;
    size_t sessionPos;
    CURLcode res;

    sessionPos = fullPath.find("/session_");
    if (sessionPos != std::string::npos)
    {
        filename = fullPath.substr(sessionPos + 1);
    }
    else
    {
        ChipLogError(Camera,
                     "Invalid file path: %s. Expected to contain "
                     "'session_<SessionNumber>/<TrackName>/segment_<SegmentNumber>.<SegmentExtension>' pattern. Skipping upload.",
                     fullPath.c_str());
        goto cleanup;
    }
    if (baseUrl.back() != '/')
    {
        baseUrl += "/";
    }
    fullUrl = baseUrl + filename;

    ChipLogProgress(Camera, "Uploading file: %s to URL: %s", filename.c_str(), fullUrl.c_str());

    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_URL, fullUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2_0);
    // curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, true);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(size));
#ifndef TLS_CLUSTER_NOT_ENABLED

    // TODO: The logic to provide DER-formatted certificates and keys in memory (blob) format to curl is currently unstable. As a
    // temporary workaround, PEM-format files are being provided as input to curl.

    {
        std::lock_guard<std::mutex> lock(mCertMutex);
        certBuffer = mCertBuffer;
    }

    rootCertPEM   = DerCertToPem(certBuffer.mRootCertBuffer);
    clientCertPEM = DerCertToPem(certBuffer.mClientCertBuffer);
    if (!certBuffer.mIntermediateCertBuffer.empty())
    {
        clientCertPEM.append("\n"); // Add newline separator between certs in PEM format
    }
    for (size_t i = 0; i < certBuffer.mIntermediateCertBuffer.size(); ++i)
    {
        clientCertPEM.append(DerCertToPem(certBuffer.mIntermediateCertBuffer[i]) + "\n");
    }
    derKeyToPemstr = ConvertECDSAPrivateKey_DER_to_PEM(certBuffer.mClientKeyBuffer);

    SaveCertToFile(rootCertPEM, "/tmp/root.pem");
    SaveCertToFile(clientCertPEM, "/tmp/dev.pem");

    // Logic to save PEM format to file
    SaveCertToFile(derKeyToPemstr, "/tmp/dev.key");

    curl_easy_setopt(curl, CURLOPT_CAINFO, "/tmp/root.pem");
    curl_easy_setopt(curl, CURLOPT_SSLCERT, "/tmp/dev.pem");
    curl_easy_setopt(curl, CURLOPT_SSLKEY, "/tmp/dev.key");

    //  curl_blob rootBlob   = { certBuffer.mRootCertBuffer.data(), certBuffer.mRootCertBuffer.size(), CURL_BLOB_COPY };
    //  curl_blob clientBlob = { certBuffer.mClientCertBuffer.data(), certBuffer.mClientCertBuffer.size(), CURL_BLOB_COPY };
    //  curl_blob keyBlob    = { certBuffer.mClientKeyBuffer.data(), certBuffer.mClientKeyBuffer.size(), CURL_BLOB_COPY };

    // curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &rootBlob);
    // curl_easy_setopt(curl, CURLOPT_SSLCERT_BLOB, &clientBlob);
    // curl_easy_setopt(curl, CURLOPT_SSLKEY_BLOB, &keyBlob);
#else
    // TODO: The else block is for testing purpose. It should be removed once the TLS cluster integration is stable.
    curl_easy_setopt(curl, CURLOPT_CAINFO, mCertPath.mRootCert.c_str());
    curl_easy_setopt(curl, CURLOPT_SSLCERT, mCertPath.mDevCert.c_str());
    curl_easy_setopt(curl, CURLOPT_SSLKEY, mCertPath.mDevKey.c_str());
#endif
    curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, PushAvUploadCb);
    curl_easy_setopt(curl, CURLOPT_READDATA, &upload);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, AbortTransferAfterShutdownDeadline);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, static_cast<void *>(&mShutdownDeadline));
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

    res = PerformUpload(curl, deadline);

    if (res != CURLE_OK && (IsPastDeadline(deadline) || IsPastShutdownDeadline()))
    {
        ChipLogError(Camera, "CURL upload failed [%s] %s, deadline passed, not retrying", data.first.c_str(),
                     curl_easy_strerror(res));
    }
    else if (res != CURLE_OK)
    {
        ChipLogError(Camera, "CURL upload failed [%s] %s, retrying...", data.first.c_str(), curl_easy_strerror(res));
        // The failed attempt may have sent part of the file, so the retry starts again from the beginning.
        upload.mBytesRead = 0;
        res               = PerformUpload(curl, deadline);

        if (res != CURLE_OK)
        {
            ChipLogError(Camera, "CURL upload failed again [%s] %s", data.first.c_str(), curl_easy_strerror(res));
        }
    }

    if (res == CURLE_OK)
    {
        ChipLogDetail(Camera, "CURL uploaded file  %s size: %zu", data.first.c_str(), static_cast<size_t>(size));
    }

    // Delete file after upload, except for .mpd files which are kept (FFmpeg may still be writing).
    // .upload files (modified MPD snapshots) are always deleted after upload.
    if (!isMpdExtension || isUploadMpd)
    {
        if (!std::filesystem::remove(data.first, ec))
        {
            ChipLogError(Camera, "Failed to delete file: %s, error code: %d, error: %s, category: %s. May cause file accumulation.",
                         data.first.c_str(), ec.value(), ec.message().c_str(), ec.category().name());
        }
        else
        {
            ChipLogDetail(Camera, "Successfully deleted file: %s", data.first.c_str());
        }
    }

cleanup:
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
}
