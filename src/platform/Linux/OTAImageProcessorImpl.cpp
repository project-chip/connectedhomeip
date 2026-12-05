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

#include <app/clusters/ota-requestor/OTADownloader.h>
#include <app/clusters/ota-requestor/OTARequestorInterface.h>

#include "OTAImageProcessorImpl.h"

#include <lib/core/CHIPSafeCasts.h>

#include <sys/stat.h>

namespace chip {
namespace {

size_t Sha256DigestLength(OTAImageDigestType type)
{
    switch (type)
    {
    case OTAImageDigestType::kSha256:
        return 32;
    case OTAImageDigestType::kSha256_128:
        return 16;
    case OTAImageDigestType::kSha256_120:
        return 15;
    case OTAImageDigestType::kSha256_96:
        return 12;
    case OTAImageDigestType::kSha256_64:
        return 8;
    case OTAImageDigestType::kSha256_32:
        return 4;
    default:
        return 0;
    }
}

// Bytes of a resumed partial image hashed per scheduled work item, so the event loop is not held for the whole partial image.
constexpr size_t kPartialImageHashChunk = 4096;

} // namespace

CHIP_ERROR OTAImageProcessorImpl::PrepareDownload()
{
    return PrepareDownloadFrom(0);
}

CHIP_ERROR OTAImageProcessorImpl::PrepareDownloadFrom(uint64_t offset)
{
    if (mImageFile == nullptr)
    {
        ChipLogError(SoftwareUpdate, "Invalid output image file supplied");
        return CHIP_ERROR_INTERNAL;
    }

    mPrepareOffset = offset;
    return DeviceLayer::PlatformMgr().ScheduleWork(HandlePrepareDownload, reinterpret_cast<intptr_t>(this));
}

CHIP_ERROR OTAImageProcessorImpl::Finalize()
{
    return DeviceLayer::PlatformMgr().ScheduleWork(HandleFinalize, reinterpret_cast<intptr_t>(this));
}

CHIP_ERROR OTAImageProcessorImpl::Apply()
{
    if (!mPayloadVerified)
    {
        // Finalize() reports a failed check to the downloader, which ends the download before the image is applied. This is the
        // fallback for an Apply() without a successful Finalize(). Discard the image so it cannot be applied or resumed.
        ChipLogError(SoftwareUpdate, "Image does not match the payload size or digest in its header, discarding it");
        LogErrorOnFailure(Abort());
        return CHIP_ERROR_INTEGRITY_CHECK_FAILED;
    }

    return DeviceLayer::PlatformMgr().ScheduleWork(HandleApply, reinterpret_cast<intptr_t>(this));
}

CHIP_ERROR OTAImageProcessorImpl::Abort()
{
    if (mImageFile == nullptr)
    {
        ChipLogError(SoftwareUpdate, "Invalid output image file supplied");
        return CHIP_ERROR_INTERNAL;
    }

    return DeviceLayer::PlatformMgr().ScheduleWork(HandleAbort, reinterpret_cast<intptr_t>(this));
}

uint64_t OTAImageProcessorImpl::GetResumeOffset()
{
    return (mSuspended && PartialImageIsIntact()) ? mImageBytesReceived : 0;
}

CHIP_ERROR OTAImageProcessorImpl::SuspendDownload()
{
    return DeviceLayer::PlatformMgr().ScheduleWork(HandleSuspend, reinterpret_cast<intptr_t>(this));
}

CHIP_ERROR OTAImageProcessorImpl::ProcessBlock(ByteSpan & block)
{
    if (!mOfs.is_open() || !mOfs.good())
    {
        return CHIP_ERROR_INTERNAL;
    }

    // Store block data for HandleProcessBlock to access
    CHIP_ERROR err = SetBlock(block);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(SoftwareUpdate, "Cannot set block data: %" CHIP_ERROR_FORMAT, err.Format());
    }

    return DeviceLayer::PlatformMgr().ScheduleWork(HandleProcessBlock, reinterpret_cast<intptr_t>(this));
}

bool OTAImageProcessorImpl::IsFirstImageRun()
{
    OTARequestorInterface * requestor = chip::GetRequestorInstance();
    if (requestor == nullptr)
    {
        return false;
    }

    return requestor->GetCurrentUpdateState() == OTARequestorInterface::OTAUpdateStateEnum::kApplying;
}

CHIP_ERROR OTAImageProcessorImpl::ConfirmCurrentImage()
{
    OTARequestorInterface * requestor = chip::GetRequestorInstance();
    if (requestor == nullptr)
    {
        return CHIP_ERROR_INTERNAL;
    }

    uint32_t currentVersion;
    uint32_t targetVersion = requestor->GetTargetVersion();
    ReturnErrorOnFailure(DeviceLayer::ConfigurationMgr().GetSoftwareVersion(currentVersion));
    if (currentVersion != targetVersion)
    {
        ChipLogError(SoftwareUpdate, "Current software version = %" PRIu32 ", expected software version = %" PRIu32, currentVersion,
                     targetVersion);
        return CHIP_ERROR_INCORRECT_STATE;
    }

    return CHIP_NO_ERROR;
}

void OTAImageProcessorImpl::HandlePrepareDownload(intptr_t context)
{
    auto * imageProcessor = reinterpret_cast<OTAImageProcessorImpl *>(context);
    if (imageProcessor == nullptr)
    {
        ChipLogError(SoftwareUpdate, "ImageProcessor context is null");
        return;
    }
    if (imageProcessor->mDownloader == nullptr)
    {
        ChipLogError(SoftwareUpdate, "mDownloader is null");
        return;
    }

    // Work queued before this, such as a suspend or an abort, has completed by now, so the partial image is checked against the
    // offset the downloader requested from the provider. The image is kept only to continue it from exactly that offset.
    const uint64_t offset = imageProcessor->mPrepareOffset;
    const bool resume     = offset > 0 && imageProcessor->mSuspended && imageProcessor->mImageBytesReceived == offset &&
        imageProcessor->PartialImageIsIntact();
    if (!resume)
    {
        unlink(imageProcessor->mImageFile);
        imageProcessor->mParams.downloadedBytes = 0;
        imageProcessor->mParams.totalFileBytes  = 0;
        imageProcessor->mImageBytesReceived     = 0;
        imageProcessor->mPayloadDigestLength    = 0;
        imageProcessor->mHeaderParser.Init();
    }
    imageProcessor->mSuspended       = false;
    imageProcessor->mPayloadVerified = false;
    imageProcessor->StopHashingPartialImage();
    if (offset > 0 && !resume)
    {
        ChipLogError(SoftwareUpdate, "No partial image to continue from offset 0x" ChipLogFormatX64, ChipLogValueX64(offset));
        TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_INCORRECT_STATE);
        return;
    }
    // Begin() starts a new hash context without releasing one from an earlier download, so release it first.
    imageProcessor->mPayloadHash.Clear();
    if (imageProcessor->mPayloadHash.Begin() != CHIP_NO_ERROR)
    {
        TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_INTERNAL);
        return;
    }
    if (resume)
    {
        // The digest covers the whole payload, so the payload already in the partial image is hashed from the file before more is
        // appended. Reading it from disk, rather than keeping the hash from before the suspend, catches a partial image that
        // changed while the download was suspended. It is hashed in chunks so a large partial image does not hold the event loop.
        imageProcessor->mPartialImage.open(imageProcessor->mImageFile, std::ifstream::in | std::ifstream::binary);
        if (!imageProcessor->mPartialImage.good())
        {
            TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_OPEN_FAILED);
            return;
        }
        imageProcessor->mPartialImageBytesHashed = 0;
        imageProcessor->mHashingPartialImage     = true;
        // Each chunk is scheduled on the system layer, not as platform work: the POSIX event loop runs platform work, including
        // work queued meanwhile, until none is left, so chunks queued there would hold off network and timer events until the
        // whole partial image is hashed.
        if (DeviceLayer::SystemLayer().ScheduleWork(HandleHashPartialImage, imageProcessor) != CHIP_NO_ERROR)
        {
            imageProcessor->StopHashingPartialImage();
            TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_INTERNAL);
        }
        return;
    }

    imageProcessor->FinishPrepare();
}

void OTAImageProcessorImpl::HandleHashPartialImage(System::Layer * layer, void * context)
{
    auto * imageProcessor = static_cast<OTAImageProcessorImpl *>(context);
    // A suspend, an abort or another prepare queued since the last chunk stopped the hashing.
    VerifyOrReturn(imageProcessor != nullptr && imageProcessor->mHashingPartialImage && imageProcessor->mDownloader != nullptr);

    char buffer[kPartialImageHashChunk];
    imageProcessor->mPartialImage.read(buffer, sizeof(buffer));
    const size_t count = static_cast<size_t>(imageProcessor->mPartialImage.gcount());
    if (count > 0)
    {
        imageProcessor->mPartialImageBytesHashed += count;
        if (imageProcessor->mPayloadHash.AddData(ByteSpan(Uint8::from_char(buffer), count)) != CHIP_NO_ERROR)
        {
            imageProcessor->StopHashingPartialImage();
            TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_INTERNAL);
            return;
        }
    }
    if (imageProcessor->mPartialImage.good())
    {
        if (DeviceLayer::SystemLayer().ScheduleWork(HandleHashPartialImage, imageProcessor) != CHIP_NO_ERROR)
        {
            imageProcessor->StopHashingPartialImage();
            TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_INTERNAL);
        }
        return;
    }

    const bool complete =
        !imageProcessor->mPartialImage.bad() && imageProcessor->mPartialImageBytesHashed == imageProcessor->mParams.downloadedBytes;
    imageProcessor->StopHashingPartialImage();
    if (!complete)
    {
        ChipLogError(SoftwareUpdate, "Partial image could not be read back to continue it");
        TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->OnPreparedForDownload(CHIP_ERROR_READ_FAILED);
        return;
    }
    imageProcessor->FinishPrepare();
}

void OTAImageProcessorImpl::FinishPrepare()
{
    mOfs.open(mImageFile, std::ofstream::out | std::ofstream::ate | std::ofstream::app);
    if (!mOfs.good())
    {
        TEMPORARY_RETURN_IGNORED mDownloader->OnPreparedForDownload(CHIP_ERROR_OPEN_FAILED);
        return;
    }

    TEMPORARY_RETURN_IGNORED mDownloader->OnPreparedForDownload(CHIP_NO_ERROR);
}

void OTAImageProcessorImpl::StopHashingPartialImage()
{
    // A chunk still scheduled would otherwise run for a later prepare and hash its partial image twice over.
    DeviceLayer::SystemLayer().CancelTimer(HandleHashPartialImage, this);
    mHashingPartialImage = false;
    mPartialImage.close();
    mPartialImage.clear();
}

void OTAImageProcessorImpl::HandleFinalize(intptr_t context)
{
    auto * imageProcessor = reinterpret_cast<OTAImageProcessorImpl *>(context);
    if (imageProcessor == nullptr)
    {
        return;
    }

    // Verify once, so a repeated Finalize() keeps the first result. A close() that fails to write buffered data fails the check,
    // and so does data that never reached the file, through the size check in VerifyPayload().
    CHIP_ERROR status = CHIP_NO_ERROR;
    if (imageProcessor->mOfs.is_open())
    {
        imageProcessor->mOfs.close();
        if (imageProcessor->mOfs.fail())
        {
            status                           = CHIP_ERROR_WRITE_FAILED;
            imageProcessor->mPayloadVerified = false;
        }
        else
        {
            imageProcessor->mPayloadVerified = imageProcessor->VerifyPayload();
        }
        imageProcessor->mPayloadHash.Clear();
    }
    LogErrorOnFailure(imageProcessor->ReleaseBlock());
    if (status == CHIP_NO_ERROR && !imageProcessor->mPayloadVerified)
    {
        status = CHIP_ERROR_INTEGRITY_CHECK_FAILED;
    }

    if (status == CHIP_NO_ERROR)
    {
        ChipLogProgress(SoftwareUpdate, "OTA image downloaded to %s", imageProcessor->mImageFile);
    }
    else
    {
        // Reported now, so the download ends as failed before the requestor asks the provider to apply the image. The downloader
        // aborts, which discards the image.
        ChipLogError(SoftwareUpdate, "OTA image %s failed its checks: %" CHIP_ERROR_FORMAT, imageProcessor->mImageFile,
                     status.Format());
    }

    if (imageProcessor->mDownloader != nullptr)
    {
        LogErrorOnFailure(imageProcessor->mDownloader->OnFinalized(status));
    }
}

void OTAImageProcessorImpl::HandleApply(intptr_t context)
{
    auto * imageProcessor = reinterpret_cast<OTAImageProcessorImpl *>(context);
    VerifyOrReturn(imageProcessor != nullptr);

    OTARequestorInterface * requestor = chip::GetRequestorInstance();
    VerifyOrReturn(requestor != nullptr);

    // Move the downloaded image to the location where the new image is to be executed from
    unlink(kImageExecPath);
    rename(imageProcessor->mImageFile, kImageExecPath);
    chmod(kImageExecPath, S_IRUSR | S_IWUSR | S_IXUSR | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH);

    // Shutdown the stack and expect to boot into the new image once the event loop is stopped
    TEMPORARY_RETURN_IGNORED DeviceLayer::PlatformMgr().ScheduleWork(
        [](intptr_t) { DeviceLayer::PlatformMgr().HandleServerShuttingDown(); });
    TEMPORARY_RETURN_IGNORED DeviceLayer::PlatformMgr().ScheduleWork(
        [](intptr_t) { TEMPORARY_RETURN_IGNORED DeviceLayer::PlatformMgr().StopEventLoopTask(); });
}

void OTAImageProcessorImpl::HandleAbort(intptr_t context)
{
    auto * imageProcessor = reinterpret_cast<OTAImageProcessorImpl *>(context);
    if (imageProcessor == nullptr)
    {
        return;
    }

    imageProcessor->StopHashingPartialImage();
    imageProcessor->mPayloadHash.Clear();
    imageProcessor->mOfs.close();
    unlink(imageProcessor->mImageFile);
    imageProcessor->mSuspended          = false;
    imageProcessor->mPayloadVerified    = false;
    imageProcessor->mImageBytesReceived = 0;
    TEMPORARY_RETURN_IGNORED imageProcessor->ReleaseBlock();
}

void OTAImageProcessorImpl::HandleSuspend(intptr_t context)
{
    auto * imageProcessor = reinterpret_cast<OTAImageProcessorImpl *>(context);
    if (imageProcessor == nullptr)
    {
        return;
    }

    // A close() that fails to write buffered data leaves the file shorter than the bytes received, so GetResumeOffset() and the
    // prepare that resumes find it is not intact.
    imageProcessor->StopHashingPartialImage();
    imageProcessor->mPayloadHash.Clear();
    imageProcessor->mOfs.close();
    imageProcessor->mSuspended = imageProcessor->mPayloadDigestLength > 0;
    if (!imageProcessor->mSuspended)
    {
        // Only an image with a SHA-256 digest in its header can be checked after resuming, so any other is downloaded anew.
        ChipLogProgress(SoftwareUpdate, "Discarding the partial image: its header is incomplete or has no SHA-256 digest");
    }
    LogErrorOnFailure(imageProcessor->ReleaseBlock());
}

void OTAImageProcessorImpl::HandleProcessBlock(intptr_t context)
{
    auto * imageProcessor = reinterpret_cast<OTAImageProcessorImpl *>(context);
    if (imageProcessor == nullptr)
    {
        ChipLogError(SoftwareUpdate, "ImageProcessor context is null");
        return;
    }
    if (imageProcessor->mDownloader == nullptr)
    {
        ChipLogError(SoftwareUpdate, "mDownloader is null");
        return;
    }

    ByteSpan block       = imageProcessor->mBlock;
    size_t receivedBytes = block.size();
    CHIP_ERROR error     = imageProcessor->ProcessHeader(block);
    if (error != CHIP_NO_ERROR)
    {
        ChipLogError(SoftwareUpdate, "Image does not contain a valid header");
        imageProcessor->mDownloader->EndDownload(CHIP_ERROR_INVALID_FILE_IDENTIFIER);
        return;
    }

    if (block.size() > imageProcessor->mParams.totalFileBytes - imageProcessor->mParams.downloadedBytes)
    {
        ChipLogError(SoftwareUpdate, "Image is longer than the payload size in its header");
        imageProcessor->mDownloader->EndDownload(CHIP_ERROR_INVALID_FILE_IDENTIFIER);
        return;
    }

    if (!imageProcessor->mOfs.write(reinterpret_cast<const char *>(block.data()), static_cast<std::streamsize>(block.size())) ||
        imageProcessor->mPayloadHash.AddData(block) != CHIP_NO_ERROR)
    {
        imageProcessor->mDownloader->EndDownload(CHIP_ERROR_WRITE_FAILED);
        return;
    }

    imageProcessor->mParams.downloadedBytes += block.size();
    imageProcessor->mImageBytesReceived += receivedBytes;
    TEMPORARY_RETURN_IGNORED imageProcessor->mDownloader->FetchNextData();
}

CHIP_ERROR OTAImageProcessorImpl::ProcessHeader(ByteSpan & block)
{
    if (mHeaderParser.IsInitialized())
    {
        OTAImageHeader header;
        CHIP_ERROR error = mHeaderParser.AccumulateAndDecode(block, header);

        // Needs more data to decode the header
        VerifyOrReturnError(error != CHIP_ERROR_BUFFER_TOO_SMALL, CHIP_NO_ERROR);
        ReturnErrorOnFailure(error);

        mParams.totalFileBytes    = header.mPayloadSize;
        const size_t digestLength = Sha256DigestLength(header.mImageDigestType);
        if (digestLength > 0)
        {
            VerifyOrReturnError(header.mImageDigest.size() == digestLength, CHIP_ERROR_INVALID_FILE_IDENTIFIER);
            memcpy(mPayloadDigest, header.mImageDigest.data(), digestLength);
        }
        mPayloadDigestLength = digestLength;
        mHeaderParser.Clear();
    }

    return CHIP_NO_ERROR;
}

bool OTAImageProcessorImpl::PartialImageIsIntact() const
{
    // The image file holds the payload received so far. Between a suspend and the resume it may have been truncated, replaced or
    // removed; opening it for appending would then recreate or extend it, and the image would miss data the counters include.
    struct stat st;
    return stat(mImageFile, &st) == 0 && S_ISREG(st.st_mode) && static_cast<uint64_t>(st.st_size) == mParams.downloadedBytes;
}

bool OTAImageProcessorImpl::VerifyPayload()
{
    if (mHeaderParser.IsInitialized() || mParams.downloadedBytes != mParams.totalFileBytes)
    {
        return false;
    }

    // The file Apply() installs must hold every byte counted as received: data that never reached it shows as a size mismatch.
    // Its content is covered by the digest: the blocks were hashed as they were written, and a resumed partial image was hashed
    // from the file when the download was prepared.
    VerifyOrReturnValue(PartialImageIsIntact(), false);
    if (mPayloadDigestLength == 0)
    {
        return true;
    }

    uint8_t digest[Crypto::kSHA256_Hash_Length];
    MutableByteSpan digestSpan(digest);
    VerifyOrReturnValue(mPayloadHash.Finish(digestSpan) == CHIP_NO_ERROR, false);
    return digestSpan.SubSpan(0, mPayloadDigestLength).data_equal(ByteSpan(mPayloadDigest, mPayloadDigestLength));
}

CHIP_ERROR OTAImageProcessorImpl::SetBlock(ByteSpan & block)
{
    if (block.empty())
    {
        TEMPORARY_RETURN_IGNORED ReleaseBlock();
        return CHIP_NO_ERROR;
    }
    if (mBlock.size() < block.size())
    {
        if (!mBlock.empty())
        {
            TEMPORARY_RETURN_IGNORED ReleaseBlock();
        }
        uint8_t * mBlock_ptr = static_cast<uint8_t *>(chip::Platform::MemoryAlloc(block.size()));
        if (mBlock_ptr == nullptr)
        {
            return CHIP_ERROR_NO_MEMORY;
        }
        mBlock = MutableByteSpan(mBlock_ptr, block.size());
    }
    CHIP_ERROR err = CopySpanToMutableSpan(block, mBlock);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(SoftwareUpdate, "Cannot copy block data: %" CHIP_ERROR_FORMAT, err.Format());
        return err;
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR OTAImageProcessorImpl::ReleaseBlock()
{
    if (mBlock.data() != nullptr)
    {
        chip::Platform::MemoryFree(mBlock.data());
    }

    mBlock = MutableByteSpan();
    return CHIP_NO_ERROR;
}

} // namespace chip
