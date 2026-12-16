/*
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

#if !__has_feature(objc_arc)
#error This file must be compiled with ARC. Use -fobjc-arc flag (or convert project to ARC).
#endif

#include <platform/ScopedSignalHandler.h>

#include <platform/CHIPDeviceLayer.h>
#include <platform/LockTracker.h>
#include <platform/PlatformManager.h>

#include <atomic>
#include <csignal>
#include <cstdint>

namespace chip {
namespace DeviceLayer {

    namespace {

        std::atomic<bool> gHandlerArmed { false };
        std::atomic<uint64_t> gActiveGeneration { 0 };
        uint64_t gNextArmGeneration = 0;
        ScopedSignalHandler * gOwner = nullptr;
        ScopedSignalHandler::Callback gActiveCallback = nullptr;
        int gSignals[ScopedSignalHandler::kMaxSignals] = {};
        size_t gSignalCount = 0;

    } // namespace

    CHIP_ERROR ScopedSignalHandler::Arm(Span<const int> signals, Callback callback)
    {
        assertChipStackLockedByCurrentThread();
        VerifyOrReturnError(!mArmed, CHIP_ERROR_INCORRECT_STATE);
        VerifyOrReturnError(callback != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
        VerifyOrReturnError(!signals.empty() && signals.size() <= kMaxSignals, CHIP_ERROR_INVALID_ARGUMENT);

        for (size_t i = 0; i < signals.size(); ++i) {
            const int sig = signals[i];
            VerifyOrReturnError(sig > 0 && sig < NSIG && sig != SIGKILL && sig != SIGSTOP, CHIP_ERROR_INVALID_ARGUMENT);
            for (size_t j = 0; j < i; ++j) {
                VerifyOrReturnError(signals[j] != sig, CHIP_ERROR_INVALID_ARGUMENT);
            }
        }

        // Atomic because assertChipStackLockedByCurrentThread() passes on any thread while the work queue is suspended.
        VerifyOrReturnError(!gHandlerArmed.exchange(true), CHIP_ERROR_BUSY);

        const uint64_t generation = ++gNextArmGeneration;
        mArmed = true;
        gOwner = this;
        gSignalCount = 0;
        gActiveCallback = callback;

        auto & platformMgr = PlatformMgrImpl();
        for (int sig : signals) {
            if (!platformMgr.RegisterSignalHandler(sig, ^{
                    uint64_t expected = generation;
                    if (gActiveGeneration.compare_exchange_strong(expected, 0)) {
                        Callback cb = gActiveCallback;
                        ScopedSignalHandler * owner = gOwner;
                        if (owner != nullptr) {
                            owner->Disarm();
                        }
                        if (cb != nullptr) {
                            cb(sig);
                        }
                    }
                })) {
                Disarm();
                return CHIP_ERROR_INTERNAL;
            }
            gSignals[gSignalCount++] = sig;
        }

        gActiveGeneration = generation;
        return CHIP_NO_ERROR;
    }

    void ScopedSignalHandler::Disarm()
    {
        if (!mArmed) {
            return;
        }
        assertChipStackLockedByCurrentThread();

        gActiveGeneration = 0;
        gActiveCallback = nullptr;
        gOwner = nullptr;
        for (size_t i = gSignalCount; i > 0; --i) {
            PlatformMgrImpl().UnregisterSignalHandler(gSignals[i - 1]);
        }
        gSignalCount = 0;
        mArmed = false;
        gHandlerArmed = false;
    }

} // namespace DeviceLayer
} // namespace chip
