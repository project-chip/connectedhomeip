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

#include <lib/core/CHIPConfig.h>
#include <system/SystemClock.h>

#include <algorithm>
#include <cstdint>

namespace chip {

// Maximum expected time for the provider to produce a BDX block.
inline constexpr System::Clock::Timeout kBdxExpectedProviderProcessingTime =
    System::Clock::Milliseconds32(CHIP_CONFIG_OTA_REQUESTOR_BDX_PROVIDER_PROCESSING_TIME_MS);

// Minimum time without any BDX progress before a download is aborted. The Matter specification requires an OTA BDX idle
// time-out of no less than 5 minutes.
inline constexpr System::Clock::Timeout kBdxMinDownloadTimeout = System::Clock::Seconds32(5 * 60);

/**
 * Computes the time without any BDX progress after which a download is treated as stalled.
 *
 * The OTA image processor must request the next block (FetchNextData()) within this time after it received the previous one.
 * The result is kBdxMinDownloadTimeout, or the round trip timeout if that is longer, so the retransmissions of a lost message
 * to or from a node with a long idle interval can always complete. It saturates at the largest Timeout.
 *
 * @param roundTripTimeout The session round trip timeout, including kBdxExpectedProviderProcessingTime. It is 64-bit, so
 *                         callers can add up round trip components without wrapping around.
 */
inline System::Clock::Timeout ComputeBdxDownloadTimeout(System::Clock::Milliseconds64 roundTripTimeout)
{
    const System::Clock::Milliseconds64 timeout =
        std::clamp(roundTripTimeout, System::Clock::Milliseconds64(kBdxMinDownloadTimeout),
                   System::Clock::Milliseconds64(System::Clock::Timeout::max()));
    return System::Clock::Timeout(static_cast<System::Clock::Timeout::rep>(timeout.count()));
}

} // namespace chip
