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

#include "transport.h"
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
struct BufferSink
{
    int64_t requestedPreBufferLengthMs; // 0 means live only
    int64_t minKeyframeIntervalMs;
    Transport * transport;
    int64_t registrationTimeMs;            // Time when sink was registered, used for first frame delivery
    bool hasDeliveredFirstFrame;           // Track if we've successfully delivered at least one frame
    uint64_t firstDeliverableSequence = 0; // Frames buffered with a lower PreRollFrame::sequence are never delivered
};

struct PreRollFrame
{
    std::string streamKey;                        // e.g., "a123" or "v456"
    std::unique_ptr<uint8_t[]> data;              // raw frame data
    size_t size;                                  // bytes size
    int64_t ptsMs;                                // receive time
    uint64_t sequence;                            // order in which the frame was buffered, across all streams
    std::unordered_set<BufferSink *> deliveredTo; // to prevent duplicate sends
};

class PreRollBuffer
{
public:
    PreRollBuffer();
    void PushFrameToBuffer(const std::string & streamKey, const uint8_t * data, size_t size, int64_t timestampMs);
    void RegisterTransportToBuffer(BufferSink * sink, const std::unordered_set<std::string> & streamKeys);
    void DeregisterTransportFromBuffer(BufferSink * sink);
    void SetSinkPreBufferLength(BufferSink * sink, int64_t preBufferLengthMs);
    int64_t ResetSinkState(BufferSink * sink);
    // Frames buffered before this call are never delivered to the sink, including after ResetSinkState().
    void DropBufferedFrames(BufferSink * sink);
    // Frames buffered before this call are never delivered to a sink registered after it.
    void DropBufferedFramesForNewSinks();
    void ClearVideoBuffers()
    {
        std::lock_guard<std::mutex> lock(mBufferMutex);
        for (auto & [streamKey, queue] : mBuffers)
        {
            if (!streamKey.empty() && streamKey[0] == 'v')
            {
                for (const auto & frame : queue)
                {
                    if (mContentBufferSize >= frame->size)
                    {
                        mContentBufferSize -= frame->size;
                    }
                    else
                    {
                        mContentBufferSize = 0;
                    }
                }
                queue.clear();
            }
        }
    }
    void SetMaxTotalBytes(size_t size);
    int64_t NowMs() const;

private:
    void PushBufferToTransport();
    void TrimBuffer();

    std::mutex mBufferMutex; // Single mutex protecting all shared data

    size_t mMaxTotalBytes;
    size_t mContentBufferSize;
    uint64_t mNextFrameSequence        = 0;
    uint64_t mFirstSequenceForNewSinks = 0;

    std::unordered_map<std::string, std::deque<std::shared_ptr<PreRollFrame>>> mBuffers;
    std::unordered_map<BufferSink *, std::unordered_set<std::string>> mSinkSubscriptions;
};
