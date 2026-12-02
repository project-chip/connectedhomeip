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

#pragma once

#if !defined(__unix__) && !defined(__linux__) && !defined(__APPLE__) && !defined(__NuttX__)
#error "ScopedSignalHandler is only supported on POSIX and Darwin platforms"
#endif

#include <lib/core/CHIPError.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>

#include <cstddef>
#include <initializer_list>

namespace chip {
namespace DeviceLayer {

/**
 * Watches POSIX signals and delivers the first received signal on the Matter
 * event loop thread (one-shot).
 *
 * Only one ScopedSignalHandler may be armed at a time per process. Arm() must
 * be called after PlatformMgr().InitChipStack(), and Disarm() (or destruction)
 * must run before PlatformMgr().Shutdown(). If the event loop is already
 * running on another thread, hold DeviceLayer::StackLock across Arm()/Disarm().
 */
class ScopedSignalHandler
{
public:
    using Callback = void (*)(int signum);

    static constexpr size_t kMaxSignals = 4;

    ScopedSignalHandler() = default;
    ScopedSignalHandler(std::initializer_list<int> signals, Callback callback) { LogErrorOnFailure(Arm(signals, callback)); }
    ~ScopedSignalHandler() { Disarm(); }

    ScopedSignalHandler(const ScopedSignalHandler &)             = delete;
    ScopedSignalHandler & operator=(const ScopedSignalHandler &) = delete;

    /**
     * Installs one-shot handlers for @p signals. Rejects empty, oversized,
     * out-of-range, or duplicate entries.
     */
    CHIP_ERROR Arm(std::initializer_list<int> signals, Callback callback)
    {
        return Arm(Span<const int>(signals.begin(), signals.size()), callback);
    }
    CHIP_ERROR Arm(Span<const int> signals, Callback callback);

    /**
     * Restores previous signal dispositions and stops watching for signals.
     * Safe to call multiple times, when not armed, or from inside the callback.
     */
    void Disarm();

private:
    bool mArmed = false;
};

} // namespace DeviceLayer
} // namespace chip
