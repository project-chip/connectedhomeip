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

// Number of round trips without any BDX progress that is treated as a stalled download.
inline constexpr uint32_t kBdxDownloadTimeoutRoundTrips = 2;

// Lower bound on the download timeout.
inline constexpr System::Clock::Timeout kBdxMinDownloadTimeout = System::Clock::Seconds16(10);

// Upper bound on the stall allowance, i.e. on the timeout derived from the round trip by kBdxDownloadTimeoutRoundTrips.
// It never shortens the round trip timeout itself.
inline constexpr System::Clock::Timeout kBdxMaxDownloadTimeout = System::Clock::Seconds32(5 * 60);

/**
 * Computes the time without any BDX progress after which a download is treated as stalled.
 *
 * The OTA image processor must request the next block (FetchNextData()) within this time after it received the previous one.
 * The result is never shorter than the round trip timeout, so the retransmissions of a lost message can always complete.
 *
 * @param roundTripTimeout The session round trip timeout, including kBdxExpectedProviderProcessingTime.
 */
inline System::Clock::Timeout ComputeBdxDownloadTimeout(System::Clock::Timeout roundTripTimeout)
{
    // Multiply in 64 bits, so a large round trip timeout saturates at the upper bound instead of wrapping around.
    const System::Clock::Milliseconds64 roundTrip = System::Clock::Milliseconds64(roundTripTimeout);
    const System::Clock::Milliseconds64 timeout =
        std::clamp(roundTrip * kBdxDownloadTimeoutRoundTrips, System::Clock::Milliseconds64(kBdxMinDownloadTimeout),
                   System::Clock::Milliseconds64(kBdxMaxDownloadTimeout));
    return System::Clock::Timeout(static_cast<uint32_t>(std::max(timeout, roundTrip).count()));
}

} // namespace chip
