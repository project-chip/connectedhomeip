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

#include <app/clusters/ota-requestor/OTADownloader.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/core/OTAImageHeader.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/OTAImageProcessor.h>

#include <fstream>

namespace chip {

// Full file path to where the new image will be executed from post-download
static constexpr char kImageExecPath[] = "/tmp/ota.update";

class OTAImageProcessorImpl : public OTAImageProcessorInterface
{
public:
    //////////// OTAImageProcessorInterface Implementation ///////////////
    CHIP_ERROR PrepareDownload() override;
    CHIP_ERROR PrepareDownloadFrom(uint64_t offset) override;
    CHIP_ERROR Finalize() override;
    bool IsFinalizeAsync() const override { return true; }
    CHIP_ERROR Apply() override;
    CHIP_ERROR Abort() override;
    CHIP_ERROR SuspendDownload() override;
    uint64_t GetResumeOffset() override;
    CHIP_ERROR ProcessBlock(ByteSpan & block) override;
    bool IsFirstImageRun() override;
    CHIP_ERROR ConfirmCurrentImage() override;

    void SetOTADownloader(OTADownloader * downloader) { mDownloader = downloader; }
    void SetOTAImageFile(const char * imageFile) { mImageFile = imageFile; }

private:
    //////////// Actual handlers for the OTAImageProcessorInterface ///////////////
    static void HandlePrepareDownload(intptr_t context);
    static void HandleFinalize(intptr_t context);
    static void HandleApply(intptr_t context);
    static void HandleAbort(intptr_t context);
    static void HandleSuspend(intptr_t context);
    static void HandleProcessBlock(intptr_t context);
    static void HandleHashPartialImage(System::Layer * layer, void * context);

    // Opens the image file for appending and reports the prepare to the downloader.
    void FinishPrepare();
    // Stops hashing a partial image that a resumed prepare started, e.g. because the download was suspended or aborted meanwhile.
    void StopHashingPartialImage();

    CHIP_ERROR ProcessHeader(ByteSpan & block);
    // Whether the image file holds exactly the payload bytes counted as received, so that a resumed download can append to it.
    bool PartialImageIsIntact() const;
    // Whether the image file holds the payload size of the header and the payload hashed as it was written matches the header's
    // SHA-256 digest. Does not read the file: the blocks are hashed as they are written, and a resumed partial image when the
    // download is prepared.
    bool VerifyPayload();

    /**
     * Called to allocate memory for mBlock if necessary and set it to block
     */
    CHIP_ERROR SetBlock(ByteSpan & block);

    /**
     * Called to release allocated memory for mBlock
     */
    CHIP_ERROR ReleaseBlock();

    std::ofstream mOfs;
    MutableByteSpan mBlock;
    OTADownloader * mDownloader = nullptr;
    OTAImageHeaderParser mHeaderParser;
    const char * mImageFile      = nullptr;
    uint64_t mImageBytesReceived = 0;
    uint64_t mPrepareOffset      = 0;
    bool mSuspended              = false;
    uint8_t mPayloadDigest[Crypto::kSHA256_Hash_Length];
    size_t mPayloadDigestLength = 0;
    bool mPayloadVerified       = false;
    // SHA-256 of the payload bytes in the image file, updated as blocks are written.
    Crypto::Hash_SHA256_stream mPayloadHash;
    // The partial image being hashed in chunks by a resumed prepare, one system layer work item per chunk.
    std::ifstream mPartialImage;
    uint64_t mPartialImageBytesHashed = 0;
    bool mHashingPartialImage         = false;
};

} // namespace chip
