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

#include <system/SystemClock.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace chip {
namespace app {
namespace Clusters {
namespace DoorLock {

/**
 * Records when each user of type ExpiringUser was first used, to determine when their access expires.
 *
 * The first-use times are only kept in RAM. At most kMaxTrackedUsers users can be tracked at once.
 */
class ExpiringUserTracker
{
public:
    static constexpr size_t kMaxTrackedUsers = 16;

    bool IsTracked(uint16_t userIndex) const
    {
        for (const auto & entry : mEntries)
        {
            if (entry.valid && entry.userIndex == userIndex)
            {
                return true;
            }
        }
        return false;
    }

    /**
     * Records firstUse for a user that is not tracked yet.
     *
     * @return false if the maximum number of users is already tracked. No tracked user is evicted, because an evicted user
     *         would get a new timeout on their next use.
     */
    bool Track(uint16_t userIndex, System::Clock::Timestamp firstUse)
    {
        for (auto & entry : mEntries)
        {
            if (!entry.valid)
            {
                entry = { true, false, userIndex, firstUse };
                return true;
            }
        }
        return false;
    }

    /** Returns the user tracked in the given slot, or std::nullopt if the slot is free. slot must be less than kMaxTrackedUsers. */
    std::optional<uint16_t> GetTrackedUser(size_t slot) const
    {
        return mEntries[slot].valid ? std::make_optional(mEntries[slot].userIndex) : std::nullopt;
    }

    /**
     * Returns true if the user is tracked and at least timeoutMinutes have elapsed since their first use.
     *
     * Once a user has expired, they stay expired until Clear() is called, even if timeoutMinutes increases.
     */
    bool CheckExpired(uint16_t userIndex, System::Clock::Timestamp now, uint16_t timeoutMinutes)
    {
        for (auto & entry : mEntries)
        {
            if (entry.valid && entry.userIndex == userIndex)
            {
                const auto timeout = System::Clock::Seconds32(static_cast<uint32_t>(timeoutMinutes) * 60);
                entry.expired      = entry.expired || now >= entry.firstUse + timeout;
                return entry.expired;
            }
        }
        return false;
    }

    /** Stops tracking the user, so that their next use counts as a first use. */
    void Clear(uint16_t userIndex)
    {
        for (auto & entry : mEntries)
        {
            if (entry.valid && entry.userIndex == userIndex)
            {
                entry.valid = false;
                return;
            }
        }
    }

private:
    struct Entry
    {
        bool valid         = false;
        bool expired       = false;
        uint16_t userIndex = 0;
        System::Clock::Timestamp firstUse{};
    };

    std::array<Entry, kMaxTrackedUsers> mEntries;
};

} // namespace DoorLock
} // namespace Clusters
} // namespace app
} // namespace chip
