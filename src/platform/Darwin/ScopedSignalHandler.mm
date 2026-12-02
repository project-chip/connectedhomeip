/*
 *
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

#if CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER

#include <platform/CHIPDeviceLayer.h>
#include <platform/PlatformManager.h>

#include <atomic>
#include <climits>

namespace chip {
namespace DeviceLayer {

    namespace {

        std::atomic<bool> gHandlerArmed { false };
        std::atomic<ScopedSignalHandler::Callback> gActiveCallback { nullptr };

    } // namespace

    CHIP_ERROR ScopedSignalHandler::Arm(Span<const int> signals, Callback callback)
    {
        VerifyOrReturnError(!mArmed, CHIP_ERROR_INCORRECT_STATE);
        VerifyOrReturnError(callback != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
        VerifyOrReturnError(!signals.empty() && signals.size() <= kMaxSignals, CHIP_ERROR_INVALID_ARGUMENT);

        for (size_t i = 0; i < signals.size(); ++i) {
            const int sig = signals[i];
            VerifyOrReturnError(sig > 0 && sig <= UINT8_MAX, CHIP_ERROR_INVALID_ARGUMENT);
            for (size_t j = 0; j < i; ++j) {
                VerifyOrReturnError(signals[j] != sig, CHIP_ERROR_INVALID_ARGUMENT);
            }
        }

        VerifyOrReturnError(!gHandlerArmed.exchange(true), CHIP_ERROR_BUSY);

        mArmed = true;
        mSignalCount = 0;
        gActiveCallback = callback;

        auto & platformMgr = PlatformMgrImpl();
        for (int sig : signals) {
            if (!platformMgr.RegisterSignalHandler(sig, ^{
                    Callback cb = gActiveCallback.exchange(nullptr);
                    if (cb != nullptr) {
                        PlatformMgrImpl().UnregisterAllSignalHandlers();
                        cb(sig);
                    }
                })) {
                Disarm();
                return CHIP_ERROR_INTERNAL;
            }
            mSignals[mSignalCount++] = sig;
        }

        return CHIP_NO_ERROR;
    }

    void ScopedSignalHandler::Disarm()
    {
        if (!mArmed) {
            return;
        }

        gActiveCallback = nullptr;
        for (size_t i = mSignalCount; i > 0; --i) {
            PlatformMgrImpl().UnregisterSignalHandler(mSignals[i - 1]);
        }
        mSignalCount = 0;
        mArmed = false;
        gHandlerArmed = false;
    }

} // namespace DeviceLayer
} // namespace chip

#endif // CHIP_DEVICE_CONFIG_USE_DARWIN_SIGNAL_HANDLER
