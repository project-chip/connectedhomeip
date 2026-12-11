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

#include "pushav-clip-recorder.h"
#include <app/clusters/push-av-stream-transport-server/CodegenIntegration.h>
#include <climits>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/StringBuilder.h>
#include <lib/support/logging/CHIPLogging.h>
#include <limits>
#include <platform/PlatformManager.h>
#include <regex>
#include <sys/stat.h>

constexpr int kMPDDefaultStartNumber = 1001;
constexpr int kInitialSegmentId      = 1;

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libavutil/timestamp.h>
#include <unistd.h>
}

#ifndef LIBAVCODEC_VERSION_INT
#error "LIBAVCODEC_VERSION_INT not defined. Please use a version of FFmpeg/libavcodec that defines this macro."
#endif

#define IS_H264_FRAME_NALU_HEAD(frame)                                                                                             \
    (((frame)[0] == 0x00) && ((frame)[1] == 0x00) && (((frame)[2] == 0x01) || (((frame)[2] == 0x00) && ((frame)[3] == 0x01))))

PushAVClipRecorder::PushAVClipRecorder(ClipInfoStruct & aClipInfo, AudioInfoStruct & aAudioInfo, VideoInfoStruct & aVideoInfo,
                                       PushAVUploader * aUploader) :
    mClipInfo(aClipInfo),
    mAudioInfo(aAudioInfo), mVideoInfo(aVideoInfo), mUploader(aUploader)
{
    mFormatContext          = nullptr;
    mInputFormatContext     = nullptr;
    mVideoStream            = nullptr;
    mAudioStream            = nullptr;
    mAudioEncoderContext    = nullptr;
    int streamIndex         = 0;
    mLastVideoPts           = 0;
    mLastAudioPts           = 0;
    mClipInfo.mClipStartPTS = 0;
    mMetadataSet            = false;
    mHeaderWritten          = false;
    mDeinitializeRecorder   = false;
    mUploadMPD              = mClipInfo.mUploadManifest;
    mCurrentClipStartPts    = AV_NOPTS_VALUE;
    currentPts              = AV_NOPTS_VALUE;

    mVideoInfo.mVideoOutputStreamId = -1;
    mAudioInfo.mAudioOutputStreamId = -1;
    mMotionDetectedDurationS.store(mClipInfo.mMotionDetectedDurationS);

    if (mClipInfo.mHasVideo)
    {
        mUploadSegmentID.push_back(kInitialSegmentId);
        mUploadedInitSegment.push_back(false);
        mStreamIdNameMap.push_back(mVideoInfo.mVideoStreamName);
        mVideoInfo.mVideoOutputStreamId = streamIndex++;
    }
    if (mClipInfo.mHasAudio)
    {
        mUploadSegmentID.push_back(kInitialSegmentId);
        mUploadedInitSegment.push_back(false);
        mStreamIdNameMap.push_back(mAudioInfo.mAudioStreamName);
        mAudioInfo.mAudioOutputStreamId = streamIndex++;
    }
    SetRecorderStatus(false); // Start off as not running
    if (mUploader != nullptr)
    {
        mUploader->setStreamIdNameMap(mStreamIdNameMap);
    }
    ChipLogProgress(Camera, "PushAVClipRecorder initialized for Track name: %s, output path: %s", mClipInfo.mTrackName.c_str(),
                    mClipInfo.mOutputPath.c_str());
}

PushAVClipRecorder::~PushAVClipRecorder()
{
    ChipLogDetail(Camera, "PushAVClipRecorder destructor called for sessionID: %" PRIu64 " Track name: %s",
                  mClipInfo.mSessionNumber, mClipInfo.mTrackName.c_str());

    // Ensure recording is properly stopped to send PushTransportEnd event
    if (GetRecorderStatus())
    {
        Stop();
    }

    // Wait for the worker thread to finish if it's still running
    if (mWorkerThread.joinable())
    {
        ChipLogProgress(Camera, "Waiting for worker thread to complete for connection %u", mConnectionID);
        mWorkerThread.join();
        ChipLogProgress(Camera, "Worker thread completed for connection %u", mConnectionID);
    }

    // Drain any queued packets that may remain after the worker exits.
    {
        std::lock_guard<std::mutex> lock(mQueueMutex);
        while (!mVideoQueue.empty())
        {
            AVPacket * packet = mVideoQueue.front();
            mVideoQueue.pop();
            av_packet_free(&packet);
        }
        while (!mAudioQueue.empty())
        {
            AVPacket * packet = mAudioQueue.front();
            mAudioQueue.pop();
            av_packet_free(&packet);
        }
    }

    std::filesystem::path mpdPath = mUploadFileBasePath / "index.mpd";
    if (mClipInfo.mUploadManifest && IsFileReadyForUpload(mpdPath))
    {
        const std::optional<std::string> finalMpdPath = UpdateMPDParams(mpdPath.string());
        // Add SegmentTimeline to the MPD per spec
        if (finalMpdPath.has_value() && FinalizeMPD(*finalMpdPath))
        {
            ChipLogProgress(Camera, "Uploading final MPD: %s for track: %s, sessionID: %" PRIu64 ", connectionID: %u",
                            finalMpdPath->c_str(), mClipInfo.mTrackName.c_str(), mClipInfo.mSessionNumber, mConnectionID);
            CheckAndUploadFile(*finalMpdPath);
        }
    }
}

bool PushAVClipRecorder::EnsureDirectoryExists(const std::string & path)
{
    // Base output path
    std::filesystem::path basePath(path);
    std::filesystem::path uploadFileBasePath = basePath / ("session_" + std::to_string(mClipInfo.mSessionNumber));

    // Helper lambda to ensure a directory exists and is writable, creating it with mode 0755
    auto ensure = [&](const std::filesystem::path & p) -> bool {
        std::error_code ec;
        if (!std::filesystem::exists(p, ec))
        {
            if (!std::filesystem::create_directories(p, ec))
            {
                ChipLogError(Camera, "Failed to create directory: %s, error code: %d (%s), category: %s", p.c_str(), ec.value(),
                             ec.message().c_str(), ec.category().name());
                return false;
            }
            // Set permissions to file: (owner rwx, group rx)
            std::filesystem::permissions(
                p, std::filesystem::perms::owner_all | std::filesystem::perms::group_read | std::filesystem::perms::group_exec,
                std::filesystem::perm_options::replace, ec);
            ChipLogProgress(Camera, "Created directory: %s", p.c_str());
        }
        else if (!std::filesystem::is_directory(p, ec))
        {
            ChipLogError(Camera, "Path is not a directory: %s, error code: %d (%s), category: %s", p.c_str(), ec.value(),
                         ec.message().c_str(), ec.category().name());
            return false;
        }

        auto perms = std::filesystem::status(p, ec).permissions();
        if ((perms & std::filesystem::perms::owner_write) == std::filesystem::perms::none)
        {
            ChipLogError(Camera, "Directory is not writable: %s (permissions: %o)", p.c_str(), static_cast<unsigned int>(perms));
            return false;
        }

        return true;
    };

    // Ensure base directory exists
    if (!ensure(basePath))
    {
        ChipLogError(Camera, "Failed to ensure base directory exists: %s", basePath.c_str());
        return false;
    }

    // Clean up previous session directory if it exists
    std::filesystem::remove_all(uploadFileBasePath);

    // Create session and track directories
    if (!ensure(uploadFileBasePath))
    {
        ChipLogError(Camera, "Failed to ensure session directory exists: %s", uploadFileBasePath.c_str());
        return false;
    }

    // Only update the member variable after all operations succeed
    mUploadFileBasePath = uploadFileBasePath;
    return true;
}

namespace {

// SegmentTimeline <S> element format strings
// Single segment: <S t="0" d="360000" />
static constexpr char kSingleSegmentFmt[] = "%s    <S t=\"0\" d=\"%lld\" />";
// Repeated segments: <S t="0" d="360000" r="2" />
static constexpr char kRepeatedSegmentFmt[] = "%s    <S t=\"0\" d=\"%lld\" r=\"%lld\" />";

int ReadPacket(void * opaque, uint8_t * buf, int bufSize)
{
    struct BufferData * bd = (struct BufferData *) opaque;
    if (static_cast<size_t>(bufSize) > bd->mSize)
    {
        bufSize = static_cast<int>(bd->mSize);
    }

    if (!bufSize)
    {
        return AVERROR_EOF;
    }

    /* copy internal buffer data to buf */
    memcpy(buf, bd->mPtr, static_cast<size_t>(bufSize));
    bd->mPtr += bufSize;
    bd->mSize -= static_cast<size_t>(bufSize);

    return bufSize;
}

/**
 * @brief Writes a vector of lines to a file, preserving the original newline convention.
 *
 * Each line is written as-is, with '\n' inserted between lines (not after the last one).
 *
 * @param filePath  Path to the output file
 * @param lines     Lines to write
 * @return true if writing succeeded, false on failure
 */
bool WriteLinesToFile(const std::string & filePath, const std::vector<std::string> & lines)
{
    std::ofstream outFile(filePath);
    if (!outFile)
    {
        return false;
    }
    for (size_t i = 0; i < lines.size(); ++i)
    {
        outFile << lines[i];
        if (i < lines.size() - 1)
        {
            outFile << "\n";
        }
    }
    outFile.close();
    return outFile.good();
}

/**
 * @brief Parses a quoted XML attribute value as a long integer.
 *
 * Searches for `attrName="` in `haystack` starting from `searchStart`,
 * extracts the value between the quotes, and parses it with strtol.
 *
 * @param haystack      The string to search in
 * @param attrName      The attribute name (e.g. "timescale" or "duration")
 * @param searchStart   Position in haystack to start searching from
 * @param outValue      Output: the parsed value (only valid on success)
 * @return true if the attribute was found and successfully parsed as a non-negative long
 */
bool ParseXmlAttributeLong(const std::string & haystack, const char * attrName, size_t searchStart, long & outValue)
{
    std::string searchStr = std::string(attrName) + "=\"";
    size_t attrPos        = haystack.find(searchStr, searchStart);
    if (attrPos == std::string::npos)
    {
        return false;
    }
    size_t valStart = attrPos + searchStr.length();
    size_t valEnd   = haystack.find("\"", valStart);
    if (valEnd == std::string::npos)
    {
        return false;
    }
    std::string valStr = haystack.substr(valStart, valEnd - valStart);
    char * endPtr      = nullptr;
    long val           = std::strtol(valStr.c_str(), &endPtr, 10);
    if (endPtr != valStr.c_str() && *endPtr == '\0' && val >= 0)
    {
        outValue = val;
        return true;
    }
    return false;
}

/**
 * @brief Appends SegmentTimeline <S> elements to the output line vector.
 *
 * Generates the DASH SegmentTimeline entries for a given stream.
 * For a single segment, emits: <S t="0" d="duration" />
 * For multiple segments, emits: <S t="0" d="duration" r="repeatCount" />
 *
 * Example output (3 segments, timescale=90000, 4s each):
 *   <SegmentTimeline>
 *       <S t="0" d="360000" r="2" />
 *   </SegmentTimeline>
 *
 * @param outputLines     Vector to append lines to
 * @param indent          Whitespace indent for the current SegmentTemplate
 * @param segDurationTs   Segment duration in timescale units
 * @param segCount        Number of segments in the timeline
 */
void AppendSegmentTimeline(std::vector<std::string> & outputLines, const std::string & indent, int64_t segDurationTs, int segCount)
{
    outputLines.push_back(indent + "<SegmentTimeline>");
    chip::StringBuilder<128> sb;
    if (segCount == 1)
    {
        sb.AddFormat(kSingleSegmentFmt, indent.c_str(), static_cast<long long>(segDurationTs));
    }
    else
    {
        sb.AddFormat(kRepeatedSegmentFmt, indent.c_str(), static_cast<long long>(segDurationTs),
                     static_cast<long long>(segCount - 1));
    }
    outputLines.push_back(sb.c_str());
    outputLines.push_back(indent + "</SegmentTimeline>");
}

struct TransportStoppedEvent
{
    chip::EndpointId endpointId;
    uint16_t connectionID;
    chip::app::Clusters::PushAvStreamTransport::TransportTriggerTypeEnum triggerType;
    uint64_t sessionNumber;
};

// Runs on the CHIP thread through PlatformMgr().ScheduleWork(); takes ownership of the TransportStoppedEvent.
void NotifyTransportStoppedOnChipThread(intptr_t arg)
{
    auto * event = reinterpret_cast<TransportStoppedEvent *>(arg);
    if (auto * server = chip::app::Clusters::PushAvStreamTransport::FindClusterOnEndpoint(event->endpointId); server != nullptr)
    {
        server->NotifyTransportStopped(event->connectionID, event->triggerType, chip::MakeOptional(event->sessionNumber));
    }
    chip::Platform::Delete(event);
}

} // namespace

bool PushAVClipRecorder::IsH264IFrame(const uint8_t * data, unsigned int length)
{
    unsigned int idx = 0;
    int frameType    = 0;
    int foundIdr     = 0;
    bool ret         = false;

    if (data == nullptr || (length < 5))
    {
        return ret;
    }

    do
    {
        if (IS_H264_FRAME_NALU_HEAD(data + idx))
        {
            if (data[idx + 2] == 0x01)
                frameType = data[idx + 3] & 0x1f;
            else if ((data[idx + 2] == 0x00) && (data[idx + 3] == 0x01))
                frameType = data[idx + 4] & 0x1f;

            if (frameType == 5)
            {
                foundIdr = 1;
                break;
            }
            if ((data[idx + 2] == 0x00) && (data[idx + 3] == 0x01))
                idx++;

            idx += 4;
        }
        else
        {
            idx++;
        }
    } while (idx < (length - 4));

    // If we found an IDR frame, it's an I-frame regardless of SPS/PPS presence
    // SPS/PPS may have been sent in previous packets or out-of-band
    if (foundIdr == 1)
    {
        ret = true;
    }

    return ret;
}

AVPacket * PushAVClipRecorder::CreatePacket(const uint8_t * data, int size, int64_t timestampMs, bool isVideo)
{
    if (size < 0 || (size > 0 && data == nullptr))
    {
        ChipLogError(Camera, "ERROR: Invalid packet buffer or size (%d)!", size);
        return nullptr;
    }

    AVPacket * packet = av_packet_alloc();
    if (!packet)
    {
        ChipLogError(Camera, "ERROR: AVPacket allocation failed!");
        return nullptr;
    }
    if (av_new_packet(packet, size) < 0)
    {
        ChipLogError(Camera, "ERROR: AVPacket data allocation failed!");
        av_packet_free(&packet);
        return nullptr;
    }
    if (size > 0)
    {
        memcpy(packet->data, data, static_cast<size_t>(size));
    }

    if (isVideo)
    {
        if (IsH264IFrame(data, static_cast<unsigned int>(size)))
        {
            if (mClipInfo.mClipStartPTS == 0)
                mClipInfo.mClipStartPTS = timestampMs;
            packet->flags = AV_PKT_FLAG_KEY;

            ChipLogProgress(Camera, "Found I-frame at timestamp: %" PRId64 " ms", timestampMs);
        }

        if (mClipInfo.mHasVideo && mClipInfo.mClipStartPTS == 0)
        {
            ChipLogError(Camera, "ERROR: First frame is not an I-frame. Dropping packet.");
            av_packet_free(&packet);
            return nullptr;
        }

        if (mVideoInfo.mVideoTimeBase.num != 0)
        {
            mLastVideoPts = timestampMs;

            // Normalize timestamp relative to clip start
            int64_t normalizedTimestampMs = timestampMs - mClipInfo.mClipStartPTS;
            packet->pts                   = av_rescale_q(normalizedTimestampMs, (AVRational){ 1, 1000 }, mVideoInfo.mVideoTimeBase);
            packet->dts                   = packet->pts;
        }
        else
        {
            ChipLogError(Camera, "ERROR: Invalid video timebase (num=0)");
            av_packet_free(&packet);
            return nullptr;
        }

        packet->stream_index = mVideoInfo.mVideoOutputStreamId;
    }
    else
    {
        if (mClipInfo.mHasVideo && mClipInfo.mClipStartPTS == 0)
        {
            av_packet_free(&packet);
            return nullptr;
        }

        if (!mClipInfo.mHasVideo && mClipInfo.mClipStartPTS == 0)
        {
            mClipInfo.mClipStartPTS = timestampMs;
        }
        if (mAudioInfo.mAudioTimeBase.num != 0)
        {
            mLastAudioPts = timestampMs;

            // Normalize timestamp relative to clip start
            int64_t normalizedTimestampMs = timestampMs - mClipInfo.mClipStartPTS;
            packet->pts                   = av_rescale_q(normalizedTimestampMs, (AVRational){ 1, 1000 }, mAudioInfo.mAudioTimeBase);
            packet->dts                   = packet->pts;
        }
        else
        {
            ChipLogError(Camera, "ERROR: Invalid audio timebase (num=0)");
            av_packet_free(&packet);
            return nullptr;
        }

        packet->stream_index = mAudioInfo.mAudioOutputStreamId;
    }

    if (packet->pts < 0)
    {
        av_packet_free(&packet);
        return nullptr;
    }

    return packet;
}

void PushAVClipRecorder::Start()
{
    if (GetRecorderStatus())
    {
        ChipLogError(Camera, "ERROR: Recording is already running. Stop before starting again");
        return;
    }

    if (!EnsureDirectoryExists(mClipInfo.mOutputPath))
    {
        ChipLogError(Camera, "ERROR: Invalid output directory");
        mDeinitializeRecorder = true;
    }

    WaitForWorkerExit();
    mMotionDetectedDurationS.store(mClipInfo.mMotionDetectedDurationS);

    SetRecorderStatus(true);
    mWorkerThread = std::thread(&PushAVClipRecorder::StartClipRecording, this);
    ChipLogProgress(Camera, "Recording started for sessionID: %llu Track name: %s",
                    static_cast<unsigned long long>(mClipInfo.mSessionNumber), mClipInfo.mTrackName.c_str());
}

void PushAVClipRecorder::WaitForWorkerExit()
{
    if (mWorkerThread.joinable())
    {
        mWorkerThread.join();
    }
}

void PushAVClipRecorder::Stop()
{
    uint64_t sessionNumber = 0;
    bool wasRunning        = false;
    {
        std::lock_guard<std::mutex> lock(mQueueMutex);
        mDeinitializeRecorder = true;
        // Read before clearing the status: once the recorder is not running, a new trigger can set the next session number.
        sessionNumber = mClipInfo.mSessionNumber;
        if (GetRecorderStatus())
        {
            wasRunning = true;
            SetRecorderStatus(false);

            while (!mVideoQueue.empty())
            {
                AVPacket * packet = mVideoQueue.front();
                mVideoQueue.pop();
                av_packet_free(&packet);
            }
            while (!mAudioQueue.empty())
            {
                AVPacket * packet = mAudioQueue.front();
                mAudioQueue.pop();
                av_packet_free(&packet);
            }
        }
    }

    if (wasRunning)
    {
        // The event is posted to the CHIP event queue, which runs work in order, so this End is reported before the Begin of
        // any session started after it.
        const chip::EndpointId endpointId = mEndpointId.load();
        if (endpointId != chip::kInvalidEndpointId)
        {
            auto * event = chip::Platform::New<TransportStoppedEvent>(
                TransportStoppedEvent{ endpointId, mConnectionID, mTriggerType, sessionNumber });

            CHIP_ERROR err = CHIP_ERROR_NO_MEMORY;
            if (event != nullptr)
            {
                err = chip::DeviceLayer::PlatformMgr().ScheduleWork(NotifyTransportStoppedOnChipThread,
                                                                    reinterpret_cast<intptr_t>(event));
            }
            if (err != CHIP_NO_ERROR)
            {
                chip::Platform::Delete(event);
                ChipLogError(
                    Camera, "PushAVClipRecorder::Stop - Failed to schedule PushTransportEnd for connection %u: %" CHIP_ERROR_FORMAT,
                    mConnectionID, err.Format());
            }
        }
        else
        {
            ChipLogDetail(Camera, "PushAVClipRecorder::Stop - Cluster server detached for connection %u", mConnectionID);
        }
    }
    else
    {
        ChipLogError(Camera, "Error recording is not running");
    }
    mCondition.notify_all();

    ChipLogProgress(Camera, "Recording stopped for sessionID: %llu Track name: %s", static_cast<unsigned long long>(sessionNumber),
                    mClipInfo.mTrackName.c_str());
}

void PushAVClipRecorder::PushPacket(const uint8_t * data, size_t size, int64_t timestampMs, bool isVideo)
{
    if (!GetRecorderStatus())
    {
        ChipLogError(Camera, "ERROR: Push packet dropped as recorder is not active");
        return;
    }

    if (size > static_cast<size_t>(std::numeric_limits<int>::max()))
    {
        ChipLogError(Camera, "ERROR: Packet size exceeds supported limit");
        return;
    }

    AVPacket * packet = CreatePacket(data, static_cast<int>(size), timestampMs, isVideo);
    if (!packet)
    {
        ChipLogError(Camera, "ERROR: PACKET DROPPED!");
        return;
    }

    std::lock_guard<std::mutex> lock(mQueueMutex);
    if (!GetRecorderStatus())
    {
        av_packet_free(&packet);
        return;
    }
    std::queue<AVPacket *> & queue = isVideo ? mVideoQueue : mAudioQueue;
    if (queue.size() >= kMaxQueueSize)
    {
        AVPacket * oldPacket = queue.front();
        queue.pop();
        av_packet_free(&oldPacket);
        ChipLogProgress(Camera, "Queue full. Dropped old packet");
    }
    queue.push(packet);
    mCondition.notify_one();
}

RecorderStatus PushAVClipRecorder::SetupOutput(const std::string & outputPrefix, const std::string & initSegPattern,
                                               const std::string & mediaSegPattern)
{
    const std::string mpdFilename = outputPrefix + "/index.mpd";
    if (avformat_alloc_output_context2(&mFormatContext, nullptr, nullptr, mpdFilename.c_str()) < 0)
    {
        ChipLogError(Camera, "ERROR: Failed to allocate output context");
        return RecorderStatus::kFail;
    }
    if (!mFormatContext)
    {
        ChipLogError(Camera, "ERROR: Output context is null");
        return RecorderStatus::kFail;
    }
    double segSeconds = static_cast<double>(mClipInfo.mSegmentDurationMs) / 1000.0;
    // Set DASH/CMAF options
    av_opt_set(mFormatContext->priv_data, "increment_tc", "1", 0);
    av_opt_set(mFormatContext->priv_data, "use_timeline", "0", 0);

    if (mClipInfo.mChunkDurationMs == 0)
    {
        av_opt_set(mFormatContext->priv_data, "movflags", "+cmaf+dash+delay_moov+skip_sidx+skip_trailer", 0);
    }
    else
    {
        av_opt_set(mFormatContext->priv_data, "movflags", "+cmaf+dash+delay_moov+skip_sidx+skip_trailer+frag_custom", 0);
        av_opt_set(mFormatContext->priv_data, "frag_duration", std::to_string(mClipInfo.mChunkDurationMs).c_str(), 0);
    }

    av_opt_set(mFormatContext->priv_data, "seg_duration", std::to_string(segSeconds).c_str(), 0);
    av_opt_set(mFormatContext->priv_data, "init_seg_name", initSegPattern.c_str(), 0);
    av_opt_set(mFormatContext->priv_data, "media_seg_name", mediaSegPattern.c_str(), 0);
    av_opt_set_int(mFormatContext->priv_data, "use_template", 1, 0);
    if (mClipInfo.mHasVideo && (AddStreamToOutput(AVMEDIA_TYPE_VIDEO) == RecorderStatus::kFail))
    {
        ChipLogError(Camera, "ERROR: adding video stream to output");
        return RecorderStatus::kFail;
    }
    if (mClipInfo.mHasAudio && (AddStreamToOutput(AVMEDIA_TYPE_AUDIO) == RecorderStatus::kFail))
    {
        ChipLogError(Camera, "ERROR: adding video stream to output");
        return RecorderStatus::kFail;
    }

    if (!(mFormatContext->oformat->flags & AVFMT_NOFILE))
    {
        if (avio_open(&mFormatContext->pb, mpdFilename.c_str(), AVIO_FLAG_WRITE) < 0)
        {
            ChipLogError(Camera, "ERROR: Failed to open output file: %s", mpdFilename.c_str());
            return RecorderStatus::kFail;
        }
    }

    AVDictionary * options = nullptr;
    av_dict_set_int(&options, "dash_segment_type", 1, 0);
    av_dict_set_int(&options, "use_timeline", 0, 0);
    av_dict_set(&options, "strict", "experimental", 0);
    int writeHeaderResult = avformat_write_header(mFormatContext, &options);
    av_dict_free(&options);
    if (writeHeaderResult < 0)
    {
        ChipLogError(Camera, "Error: writing output header");
        return RecorderStatus::kFail;
    }
    mHeaderWritten = true;
    return RecorderStatus::kSuccess;
}

RecorderStatus PushAVClipRecorder::StartClipRecording()
{
    if (!mClipInfo.mHasVideo && !mClipInfo.mHasAudio)
    {
        ChipLogError(Camera, "ERROR: No video or audio stream available. Not starting recording");
        return RecorderStatus::kFail;
    }

    RecorderStatus result = RecorderStatus::kSuccess;

    while (GetRecorderStatus())
    {
        std::unique_lock<std::mutex> lock(mQueueMutex);
        mCondition.wait(
            lock, [this] { return !mVideoQueue.empty() || !mAudioQueue.empty() || !GetRecorderStatus() || mDeinitializeRecorder; });
        if (!GetRecorderStatus() || mDeinitializeRecorder)
        {
            ChipLogProgress(Camera, "Recorder thread received stop signal for sessionID: %" PRIu64 " Track name: %s",
                            mClipInfo.mSessionNumber, mClipInfo.mTrackName.c_str());
            break; // Exit loop
        }
        RecorderStatus status = ProcessBuffersAndWrite();
        if (status == RecorderStatus::kFail)
        {
            ChipLogError(Camera, "Error processing buffers and writing");
            result = RecorderStatus::kFail;
            lock.unlock(); // Unlock before calling Stop() to avoid deadlock
            Stop();
            break;
        }
        else if (status == RecorderStatus::kWarning)
        {
            ChipLogProgress(Camera, "Warning occurred while processing buffers and writing");
        }
    }
    CleanupOutput();
    ChipLogProgress(Camera, "Recorder thread closing");
    return result;
}

RecorderStatus PushAVClipRecorder::AddStreamToOutput(AVMediaType type)
{
    if (type == AVMEDIA_TYPE_VIDEO)
    {
        mVideoStream = avformat_new_stream(mFormatContext, nullptr);
        if (avcodec_parameters_copy(mVideoStream->codecpar, mInputFormatContext->streams[0]->codecpar) < 0)
        {
            ChipLogError(Camera, "ERROR: Failed to copy codec parameters for media type: %d", type);
            return RecorderStatus::kFail;
        }
        mVideoStream->codecpar->codec_tag = 0;
        mVideoStream->codecpar->width     = mVideoInfo.mWidth;
        mVideoStream->codecpar->height    = mVideoInfo.mHeight;
        mVideoStream->avg_frame_rate      = (AVRational){ mVideoInfo.mFrameRate, 1 };
    }
    else if (type == AVMEDIA_TYPE_AUDIO)
    {
        mAudioStream = avformat_new_stream(mFormatContext, nullptr);
        if (!mAudioStream)
        {
            ChipLogError(Camera, "ERROR: Failed to add audio stream");
            return RecorderStatus::kFail;
        }
        const AVCodec * audioCodec = avcodec_find_encoder(mAudioInfo.mAudioCodecId);
        if (!audioCodec)
        {
            ChipLogError(Camera, "ERROR: Audio encoder not found");
            return RecorderStatus::kFail;
        }
        mAudioEncoderContext = avcodec_alloc_context3(audioCodec);
        if (!mAudioEncoderContext)
        {
            ChipLogError(Camera, "Error: failed to allocate the encoder context");
            return RecorderStatus::kFail;
        }

        mAudioEncoderContext->sample_rate = mAudioInfo.mSampleRate;

#if LIBAVCODEC_VERSION_INT < AV_VERSION_INT(59, 37, 100)
        ChipLogProgress(Camera, "PushAVClipRecorder using FFMPEG version < 5.1");
        mAudioEncoderContext->channels       = mAudioInfo.mChannels;
        mAudioEncoderContext->channel_layout = static_cast<uint64_t>(av_get_default_channel_layout(mAudioEncoderContext->channels));
#else
        ChipLogProgress(Camera, "PushAVClipRecorder using FFMPEG version >= 5.1");
        av_channel_layout_default(&mAudioEncoderContext->ch_layout, mAudioInfo.mChannels);
#endif

        mAudioEncoderContext->bit_rate              = mAudioInfo.mBitRate;
        mAudioEncoderContext->time_base             = (AVRational){ 1, mAudioInfo.mSampleRate };
        mAudioEncoderContext->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
        const AVSampleFormat * sampleFmts = nullptr;
        int numSampleFmts                 = 0;
        if (avcodec_get_supported_config(mAudioEncoderContext, audioCodec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0,
                                         reinterpret_cast<const void **>(&sampleFmts), &numSampleFmts) < 0)
        {
            ChipLogError(Camera, "Error: Failed to query supported audio sample formats");
            return RecorderStatus::kFail;
        }
        if (sampleFmts == nullptr)
        {
            // FFmpeg sets out_configs to nullptr when all sample formats are supported.
            mAudioEncoderContext->sample_fmt = AV_SAMPLE_FMT_FLTP;
        }
        else if (numSampleFmts > 0)
        {
            mAudioEncoderContext->sample_fmt = sampleFmts[0];
        }
        else
        {
            ChipLogError(Camera, "Error: Audio encoder reports no supported sample formats");
            return RecorderStatus::kFail;
        }
#else
        if (audioCodec->sample_fmts == nullptr || audioCodec->sample_fmts[0] == AV_SAMPLE_FMT_NONE)
        {
            ChipLogError(Camera, "Error: Audio encoder reports no supported sample formats");
            return RecorderStatus::kFail;
        }
        mAudioEncoderContext->sample_fmt = audioCodec->sample_fmts[0];
#endif
        AVDictionary * opts = nullptr;
        av_dict_set(&opts, "strict", "experimental", 0);
        int openCodecResult = avcodec_open2(mAudioEncoderContext, audioCodec, &opts);
        av_dict_free(&opts);
        if (openCodecResult < 0)
        {
            ChipLogError(Camera, "Error: Cannot open audio encoder for audio stream");
            return RecorderStatus::kFail;
        }
        if (avcodec_parameters_from_context(mAudioStream->codecpar, mAudioEncoderContext) < 0)
        {
            ChipLogError(Camera, "Error: Failed to copy encoder parameters to audio output stream");
            return RecorderStatus::kFail;
        }
        if (mFormatContext->oformat->flags & AVFMT_GLOBALHEADER)
        {
            mAudioEncoderContext->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
    }
    return RecorderStatus::kSuccess;
}

RecorderStatus PushAVClipRecorder::ProcessBuffersAndWrite()
{
    if (mVideoQueue.empty() && mAudioQueue.empty())
    {
        return RecorderStatus::kWarning;
    }

    bool useVideo  = false;
    AVPacket * pkt = nullptr;

    if (!mVideoQueue.empty() && !mAudioQueue.empty())
    {
        AVPacket * videoPkt = mVideoQueue.front();
        AVPacket * audioPkt = mAudioQueue.front();

        const bool videoHasValidPts = (videoPkt->pts != AV_NOPTS_VALUE);
        const bool audioHasValidPts = (audioPkt->pts != AV_NOPTS_VALUE);

        if (videoHasValidPts && audioHasValidPts)
        {
            useVideo = (videoPkt->pts <= audioPkt->pts);
        }
        else
        {
            useVideo = videoHasValidPts;
        }
        pkt = useVideo ? videoPkt : audioPkt;
    }
    else if (!mVideoQueue.empty())
    {
        pkt      = mVideoQueue.front();
        useVideo = true;
    }
    else
    {
        pkt      = mAudioQueue.front();
        useVideo = false;
    }

    if (mMetadataSet == false)
    {
        std::string initSegName        = "#__$RepresentationID$__#.init";
        std::string mediaSegName       = "#__$RepresentationID$__#segment_$Number%04d$.m4s";
        struct BufferData data         = {};
        AVIOContext * inputAvioContext = nullptr;
        // Declared after data so the custom AVIOContext is freed before data leaves scope.
        auto cleanupInput = chip::ScopeExit([&] {
            if (mInputFormatContext)
            {
                avformat_close_input(&mInputFormatContext);
            }
            if (inputAvioContext)
            {
                av_freep(&inputAvioContext->buffer);
                avio_context_free(&inputAvioContext);
            }
        });

        if (mClipInfo.mHasVideo)
        {
            int64_t avioCtxBufferSize =
                ((static_cast<int64_t>(mVideoInfo.mBitRate) + mAudioInfo.mBitRate) * mClipInfo.mSegmentDurationMs) / (8 * 1000);
            if (avioCtxBufferSize <= 0 || avioCtxBufferSize > INT_MAX)
            {
                ChipLogError(Camera, "Error: Invalid AVIO context buffer size: %" PRId64, avioCtxBufferSize);
                return RecorderStatus::kFail;
            }
            mInputFormatContext = avformat_alloc_context();
            if (!mInputFormatContext)
            {
                ChipLogError(Camera, "Error: Failed to allocate input format context");
                return RecorderStatus::kFail;
            }
            uint8_t * avioContextBuffer = static_cast<uint8_t *>(av_malloc(static_cast<size_t>(avioCtxBufferSize)));
            if (!avioContextBuffer)
            {
                ChipLogError(Camera, "Error: Failed to allocate AVIO context buffer");
                return RecorderStatus::kFail;
            }
            data.mPtr  = static_cast<uint8_t *>(pkt->data);
            data.mSize = static_cast<size_t>(pkt->size);
            inputAvioContext =
                avio_alloc_context(avioContextBuffer, static_cast<int>(avioCtxBufferSize), 0, &data, &ReadPacket, nullptr, nullptr);
            if (!inputAvioContext)
            {
                ChipLogError(Camera, "Error: Failed to allocate AVIO context");
                av_free(avioContextBuffer);
                return RecorderStatus::kFail;
            }
            mInputFormatContext->pb    = inputAvioContext;
            mInputFormatContext->flags = AVFMT_FLAG_CUSTOM_IO;

            if (avformat_open_input(&mInputFormatContext, "", nullptr, nullptr) < 0)
            {
                ChipLogError(Camera, "Error: Failed to open input format for video");
                return RecorderStatus::kFail;
            }

            if (avformat_find_stream_info(mInputFormatContext, nullptr) < 0)
            {
                ChipLogError(Camera, "Error: Failed to find stream info for video");
                return RecorderStatus::kFail;
            }
        }
        else if (mClipInfo.mHasAudio)
        {
            // For audio-only streams, we don't need to open input format or find stream info
            // We'll set up the audio stream directly in AddStreamToOutput
            ChipLogProgress(Camera, "Setting up audio-only stream, skipping input format initialization");
        }

        if (SetupOutput(mUploadFileBasePath, initSegName, mediaSegName) == RecorderStatus::kFail)
        {
            ChipLogError(Camera, "Error: setting up output");
            return RecorderStatus::kFail;
        }
        if (!mFormatContext)
        {
            ChipLogError(Camera, "Error: Output context not initialized. Skipping packet");
            return RecorderStatus::kFail;
        }
        mMetadataSet = true;
    }

    if (pkt->pts == AV_NOPTS_VALUE && pkt->dts == AV_NOPTS_VALUE)
    {
        ChipLogError(Camera, "Warning packet has no valid timestamps");
        av_packet_free(&pkt);
        if (useVideo)
        {
            mVideoQueue.pop();
        }
        else
        {
            mAudioQueue.pop();
        }
        return RecorderStatus::kSuccess;
    }

    currentPts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : pkt->dts;
    if (mCurrentClipStartPts == AV_NOPTS_VALUE)
    {
        mCurrentClipStartPts = currentPts;
    }

    pkt->pos = -1;

    if (pkt->pts < 0)
    {
        ChipLogError(Camera, "Warning Negative PTS detected: %lld", static_cast<long long>(pkt->pts));
        pkt->pts = (pkt->dts != AV_NOPTS_VALUE) ? pkt->dts : 0;
    }
    if (av_interleaved_write_frame(mFormatContext, pkt) < 0)
    {
        ChipLogError(Camera, "Error writing frame to output file");
        av_packet_free(&pkt);
        if (useVideo)
        {
            mVideoQueue.pop();
        }
        else
        {
            mAudioQueue.pop();
        }
        FinalizeCurrentClip(ClipFinalizationReason::kErrorOccurred);
        return RecorderStatus::kWarning;
    }

    av_packet_free(&pkt);
    if (useVideo)
    {
        mVideoQueue.pop();
    }
    else
    {
        mAudioQueue.pop();
    }
    FinalizeCurrentClip(ClipFinalizationReason::kSegmentUploadCheck);

    return RecorderStatus::kSuccess;
}

void PushAVClipRecorder::CleanupOutput()
{
    if (mFormatContext)
    {
        if (mHeaderWritten)
        {
            av_interleaved_write_frame(mFormatContext, nullptr);
            if (av_write_trailer(mFormatContext) < 0)
            {
                ChipLogError(Camera, "Error writing trailer to output file");
            }
            mHeaderWritten = false;
        }
        if (!(mFormatContext->oformat->flags & AVFMT_NOFILE) && mFormatContext->pb)
        {
            avio_closep(&mFormatContext->pb);
        }
        avformat_free_context(mFormatContext);
        mFormatContext = nullptr;
    }
    if (mInputFormatContext)
    {
        avformat_close_input(&mInputFormatContext);
        mInputFormatContext = nullptr;
    }
    if (mAudioEncoderContext)
    {
        avcodec_free_context(&mAudioEncoderContext);
    }
    FinalizeCurrentClip(ClipFinalizationReason::kCleanupUpload);
    mVideoStream = nullptr;
    mAudioStream = nullptr;
    mMetadataSet = false;
    ChipLogProgress(Camera, "Cleanup completed");
}

std::optional<std::string> PushAVClipRecorder::UpdateMPDParams(const std::string & mpdPath)
{
    std::ifstream inFile(mpdPath);
    if (!inFile)
    {
        ChipLogError(Camera, "ERROR: Failed to open MPD file for reading: %s", mpdPath.c_str());
        return std::nullopt;
    }

    // Define the exact pattern to find
    const std::string searchPattern =
        R"(initialization="#__$RepresentationID$__#.init" media="#__$RepresentationID$__#segment_$Number%04d$.m4s" startNumber=")";

    std::vector<std::string> lines;
    std::string line;
    size_t streamIndex    = 0;
    bool foundAndReplaced = false;

    // Read file line by line
    while (std::getline(inFile, line))
    {
        size_t pos = line.find(searchPattern);
        while (pos != std::string::npos && streamIndex < mStreamIdNameMap.size())
        {
            const std::string & streamName = mStreamIdNameMap[static_cast<int>(streamIndex)];

            // Find the startNumber value
            size_t startNumberStart = line.find("startNumber=\"", pos);
            size_t startNumberEnd   = line.find("\"", startNumberStart + 13);

            std::string replacement;

            if (startNumberStart != std::string::npos && startNumberEnd != std::string::npos)
            {
                // Replace the entire pattern - use $Number$ (no zero-padding) per spec: segment_<SegmentNumber>.m4s
                replacement = "initialization=\"" + streamName + "/" + streamName + ".init\" media=\"" + streamName +
                    "/segment_$Number$.m4s\" startNumber=\"" + std::to_string(kMPDDefaultStartNumber) + "\"";

                line.replace(pos, startNumberEnd - pos + 1, replacement);
                foundAndReplaced = true;
                streamIndex++;
            }

            // Look for next occurrence in the same line
            pos = line.find(searchPattern, pos + replacement.length());
        }
        lines.push_back(line);
    }
    inFile.close();

    if (!foundAndReplaced)
    {
        ChipLogProgress(Camera, "Pattern not found in MPD file, snapshot is unchanged: %s", mpdPath.c_str());
    }

    const std::string snapshotPath = mpdPath + "." + std::to_string(mManifestSnapshotCount++) + ".upload";
    if (!WriteLinesToFile(snapshotPath, lines))
    {
        ChipLogError(Camera, "ERROR: Failed to write upload MPD file: %s", snapshotPath.c_str());
        return std::nullopt;
    }
    ChipLogProgress(Camera, "Wrote upload MPD file: %s", snapshotPath.c_str());
    return snapshotPath;
}

bool PushAVClipRecorder::FinalizeMPD(const std::string & mpdPath)
{
    std::ifstream inFile(mpdPath);
    if (!inFile)
    {
        ChipLogError(Camera, "ERROR: Failed to open MPD file for finalization: %s", mpdPath.c_str());
        return false;
    }

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(inFile, line))
    {
        lines.push_back(line);
    }
    inFile.close();

    // Track segment counts per stream for SegmentTimeline generation.
    // mUploadSegmentID[i] is the next segment number to upload, so count = mUploadSegmentID[i] - kInitialSegmentId.
    std::vector<int> segmentCounts;
    segmentCounts.reserve(mUploadSegmentID.size());
    for (int id : mUploadSegmentID)
    {
        segmentCounts.push_back(id - kInitialSegmentId);
    }

    if (segmentCounts.empty())
    {
        ChipLogProgress(Camera, "FinalizeMPD: No segments to add to timeline for %s", mpdPath.c_str());
        return true;
    }

    // Add SegmentTimeline to each SegmentTemplate.
    //
    // After av_write_trailer, the MPD is already static with type="static",
    // mediaPresentationDuration, and no minimumUpdatePeriod/suggestedPresentationDelay.
    // The only missing piece is the SegmentTimeline inside each SegmentTemplate.
    //
    // Example transformation (self-closing SegmentTemplate with 3 segments):
    //   Before:
    //     <SegmentTemplate timescale="90000" duration="360000" ... />
    //   After:
    //     <SegmentTemplate timescale="90000" duration="360000" ...>
    //       <SegmentTimeline>
    //           <S t="0" d="360000" r="2" />
    //       </SegmentTimeline>
    //     </SegmentTemplate>
    bool modified = false;
    std::vector<std::string> outputLines;
    size_t streamIdx = 0;

    bool inSegmentTemplate = false;
    std::string templateIndent;
    int64_t timescale     = 90000;
    int64_t segDurationTs = 0;

    for (size_t i = 0; i < lines.size(); i++)
    {
        std::string currentLine = lines[i];

        if (!inSegmentTemplate)
        {
            size_t stPos = currentLine.find("<SegmentTemplate");
            if (stPos != std::string::npos)
            {
                inSegmentTemplate = true;
                timescale         = 90000;
                segDurationTs     = 0;
                templateIndent.clear();
                for (char c : currentLine)
                {
                    if (c == ' ' || c == '\t')
                    {
                        templateIndent += c;
                    }
                    else
                    {
                        break;
                    }
                }
            }
        }

        if (inSegmentTemplate)
        {
            // Parse timescale and duration attributes from the current line
            long parsedVal = 0;
            if (ParseXmlAttributeLong(currentLine, "timescale", 0, parsedVal))
            {
                timescale = parsedVal;
            }
            if (ParseXmlAttributeLong(currentLine, "duration", 0, parsedVal))
            {
                segDurationTs = parsedVal;
            }

            size_t selfClosePos = currentLine.find("/>");
            size_t closeTagPos  = currentLine.find("</SegmentTemplate>");

            if (selfClosePos != std::string::npos && (closeTagPos == std::string::npos || selfClosePos < closeTagPos))
            {
                // Self-closing tag: <SegmentTemplate ... />
                // Replace /> with >, insert SegmentTimeline, then close with </SegmentTemplate>
                if (segDurationTs == 0 && streamIdx < segmentCounts.size())
                {
                    segDurationTs = (static_cast<int64_t>(mClipInfo.mSegmentDurationMs) * timescale) / 1000;
                }

                int segCount = (streamIdx < segmentCounts.size()) ? segmentCounts[streamIdx] : 0;
                if (segCount > 0 && segDurationTs > 0)
                {
                    currentLine.replace(selfClosePos, 2, ">");
                    outputLines.push_back(currentLine);
                    AppendSegmentTimeline(outputLines, templateIndent, segDurationTs, segCount);
                    outputLines.push_back(templateIndent + "</SegmentTemplate>");
                    modified = true;
                }
                else
                {
                    outputLines.push_back(currentLine);
                }
                inSegmentTemplate = false;
                streamIdx++;
            }
            else if (closeTagPos != std::string::npos)
            {
                // Explicit close tag: <SegmentTemplate ...>...</SegmentTemplate>
                // Insert SegmentTimeline before the closing tag.
                //
                // Example transformation (3 segments):
                //   Before:
                //     <SegmentTemplate timescale="90000" duration="360000" ...>
                //     </SegmentTemplate>
                //   After:
                //     <SegmentTemplate timescale="90000" duration="360000" ...>
                //       <SegmentTimeline>
                //           <S t="0" d="360000" r="2" />
                //       </SegmentTimeline>
                //     </SegmentTemplate>
                if (segDurationTs == 0 && streamIdx < segmentCounts.size())
                {
                    segDurationTs = (static_cast<int64_t>(mClipInfo.mSegmentDurationMs) * timescale) / 1000;
                }

                int segCount = (streamIdx < segmentCounts.size()) ? segmentCounts[streamIdx] : 0;
                if (segCount > 0 && segDurationTs > 0)
                {
                    AppendSegmentTimeline(outputLines, templateIndent, segDurationTs, segCount);
                    modified = true;
                }
                outputLines.push_back(currentLine);
                inSegmentTemplate = false;
                streamIdx++;
            }
            else
            {
                outputLines.push_back(currentLine);
            }
        }
        else
        {
            outputLines.push_back(currentLine);
        }
    }

    // Write the modified MPD
    if (modified)
    {
        if (!WriteLinesToFile(mpdPath, outputLines))
        {
            ChipLogError(Camera, "ERROR: Failed to write finalized MPD file: %s", mpdPath.c_str());
            return false;
        }
        ChipLogProgress(Camera, "FinalizeMPD: Successfully finalized MPD: %s", mpdPath.c_str());
    }
    else
    {
        ChipLogProgress(Camera, "FinalizeMPD: No modifications needed for %s", mpdPath.c_str());
    }
    return true;
}

bool PushAVClipRecorder::IsFileReadyForUpload(const std::filesystem::path & path) const
{
    return std::filesystem::exists(path) && !std::filesystem::exists(path.string() + ".tmp");
}

/**
 * @brief Finalizes the current clip and starts a new one.
 *
 * Writes the trailer of the current clip and initializes a new output file.
 */

void PushAVClipRecorder::FinalizeCurrentClip(ClipFinalizationReason reason)
{
    int64_t clipLengthInPTS = currentPts - mCurrentClipStartPts;
    // Final duration has to be (clipDuration + preRollLen) seconds
    const int64_t remainingDuration =
        static_cast<int64_t>(mMotionDetectedDurationS.load()) - mClipInfo.mElapsedTimeS + (mClipInfo.mPreRollLengthMs / 1000);
    int64_t clipDuration = 0;

    if ((mClipInfo.mTriggerType != 2) && remainingDuration <= 0)
    {
        ChipLogError(Camera,
                     "Invalid remaining duration: %" PRId64 " for sessionID: %" PRIu64 " Track name: %s - stopping recording",
                     remainingDuration, mClipInfo.mSessionNumber, mClipInfo.mTrackName.c_str());
        reason = ClipFinalizationReason::kErrorOccurred;
    }
    else
    {
        const auto & timeBase = mClipInfo.mHasVideo ? mVideoInfo.mVideoTimeBase : mAudioInfo.mAudioTimeBase;
        if (timeBase.num == 0)
        {
            ChipLogError(Camera,
                         "Invalid timebase (num=0) for %s stream in sessionID: %" PRIu64 " Track name: %s - stopping recording",
                         mClipInfo.mHasVideo ? "video" : "audio", mClipInfo.mSessionNumber, mClipInfo.mTrackName.c_str());
            reason = ClipFinalizationReason::kErrorOccurred;
        }
        else
        {
            clipDuration = (remainingDuration * timeBase.den) / timeBase.num;
        }
    }

    // Pre-calculate common path components
    std::filesystem::path basePath = std::filesystem::path(mClipInfo.mOutputPath) /
        ("session_" + std::to_string(mClipInfo.mSessionNumber)) / mClipInfo.mTrackName;

    const char * reasonStr = "Unknown";
    switch (reason)
    {
    case ClipFinalizationReason::kErrorOccurred:
        reasonStr = "Error occurred";
        break;
    case ClipFinalizationReason::kSegmentUploadCheck:
        reasonStr = "Segment upload check";
        break;
    case ClipFinalizationReason::kCleanupUpload:
        reasonStr = "Cleanup upload";
        break;
    }

    bool shouldFinalize =
        (reason == ClipFinalizationReason::kErrorOccurred) || ((clipLengthInPTS >= clipDuration) && (mClipInfo.mTriggerType != 2));

    if (shouldFinalize)
    {
        ChipLogDetail(Camera, "Clip record completed, finalizing clip for sessionID: %" PRIu64 " Track name: %s, Reason: %s",
                      mClipInfo.mSessionNumber, mClipInfo.mTrackName.c_str(), reasonStr);
        mDeinitializeRecorder = true;
        mCurrentClipStartPts  = AV_NOPTS_VALUE;
    }

    //  Helper function for safe path formatting using std::filesystem
    auto make_segment_path = [&](int stream, int number) -> std::filesystem::path {
        std::ostringstream oss;
        oss << "#__" << stream << "__#segment_" << std::setw(4) << std::setfill('0') << number << ".m4s";
        return mUploadFileBasePath / oss.str();
    };

    std::filesystem::path mpdPath = mUploadFileBasePath / "index.mpd";

    // Wait for the first segment (segment_0001.m4s) for any stream to be created before starting any uploads
    if (!firstSegmentReady)
    {
        for (size_t i = 0; i < mUploadSegmentID.size(); i++)
        {
            if (mUploadSegmentID[i] == 1 && IsFileReadyForUpload(make_segment_path(i, 1)))
            {
                firstSegmentReady = true;
                break;
            }
        }
    }
    if (!firstSegmentReady)
        return;

    if (mUploadMPD)
    {
        if (IsFileReadyForUpload(mpdPath))
        {
            const std::optional<std::string> snapshotPath = UpdateMPDParams(mpdPath.string());
            if (snapshotPath.has_value())
            {
                CheckAndUploadFile(*snapshotPath);
            }
            mUploadMPD = false;
        }
        else
        {
            return; // Wait for MPD to be ready before proceeding
        }
    }

    for (size_t i = 0; i < mUploadSegmentID.size(); i++)
    {
        if (!mUploadedInitSegment[i])
        {
            const std::filesystem::path init_path = mUploadFileBasePath / ("#__" + std::to_string(i) + "__#" + ".init");
            if (IsFileReadyForUpload(init_path))
            {
                CheckAndUploadFile(init_path.string());
                mUploadedInitSegment[i] = true;
            }
            else
            {
                return; // Wait for init segment to be ready before proceeding
            }
        }
    }
    for (size_t i = 0; i < mUploadSegmentID.size(); i++)
    {
        std::filesystem::path segment_path = make_segment_path(i, mUploadSegmentID[i]);
        while (IsFileReadyForUpload(segment_path))
        {
            CheckAndUploadFile(segment_path.string());
            mUploadSegmentID[i]++;
            // For testing purpose
#ifdef TEST_UPLOAD_MPD_AFTER_EVERY_SEGMENT
            mUploadMPD = mClipInfo.mUploadManifest;
#endif
            segment_path = make_segment_path(i, mUploadSegmentID[i]);
        }
    }

    // For testing purpose
#ifdef TEST_UPLOAD_MPD_AFTER_EVERY_SEGMENT
    if (IsFileReadyForUpload(mpdPath) && mUploadMPD)
    {
        const std::optional<std::string> snapshotPath = UpdateMPDParams(mpdPath.string());
        if (snapshotPath.has_value())
        {
            CheckAndUploadFile(*snapshotPath);
        }
        mUploadMPD = false;
    }
#endif
}

bool PushAVClipRecorder::CheckAndUploadFile(std::string filename)
{
    mUploader->AddUploadData(filename, mClipInfo.mUrl);
    return true;
}

void PushAVClipRecorder::SetRecorderStatus(bool status)
{
    ChipLogProgress(Camera, "Setting Clip Recorder to Status %d", status);
    mRunning = status;
}

bool PushAVClipRecorder::GetRecorderStatus()
{
    return mRunning;
}

bool PushAVClipRecorder::TryUpdateMotionDetectedDurationS(uint16_t durationS)
{
    std::lock_guard<std::mutex> lock(mQueueMutex);
    if (!GetRecorderStatus() || mDeinitializeRecorder.load())
    {
        return false;
    }
    mClipInfo.mMotionDetectedDurationS = durationS;
    mMotionDetectedDurationS.store(durationS);
    return true;
}
