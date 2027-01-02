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

#include <pw_unit_test/framework.h>

#include <app/clusters/door-lock-server/ExpiringUserTracker.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace {

using chip::app::Clusters::DoorLock::ExpiringUserTracker;
using namespace chip::System::Clock::Literals;

constexpr chip::System::Clock::Timestamp kFirstUse = 1000_ms64;
constexpr uint16_t kUser                           = 1;
constexpr uint16_t kOtherUser                      = 2;

TEST(TestExpiringUserTracker, UntrackedUserHasNotExpired)
{
    ExpiringUserTracker tracker;
    EXPECT_FALSE(tracker.IsTracked(kUser));
    EXPECT_FALSE(tracker.CheckExpired(kUser, kFirstUse, 1));
}

TEST(TestExpiringUserTracker, ExpiresWhenTimeoutHasElapsedSinceFirstUse)
{
    ExpiringUserTracker tracker;
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse));

    EXPECT_FALSE(tracker.CheckExpired(kUser, kFirstUse, 1));
    EXPECT_FALSE(tracker.CheckExpired(kUser, kFirstUse + 59999_ms64, 1));
    EXPECT_TRUE(tracker.CheckExpired(kUser, kFirstUse + 60000_ms64, 1));
}

TEST(TestExpiringUserTracker, MaximumTimeoutDoesNotOverflow)
{
    constexpr uint16_t kMaxTimeoutMinutes = 2880;

    ExpiringUserTracker tracker;
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse));

    EXPECT_FALSE(tracker.CheckExpired(kUser, kFirstUse + 172799_s, kMaxTimeoutMinutes));
    EXPECT_TRUE(tracker.CheckExpired(kUser, kFirstUse + 172800_s, kMaxTimeoutMinutes));
}

// A user that expired must stay denied until the lock application has stored the disabled status.
TEST(TestExpiringUserTracker, ExpiredUserStaysExpiredUntilCleared)
{
    ExpiringUserTracker tracker;
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse));

    EXPECT_TRUE(tracker.CheckExpired(kUser, kFirstUse + 60_s, 1));
    EXPECT_TRUE(tracker.CheckExpired(kUser, kFirstUse + 120_s, 1));
    EXPECT_TRUE(tracker.IsTracked(kUser));
}

TEST(TestExpiringUserTracker, ExpiredUserStaysExpiredWhenTimeoutIncreases)
{
    ExpiringUserTracker tracker;
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse));
    ASSERT_TRUE(tracker.CheckExpired(kUser, kFirstUse + 61_s, 1));

    EXPECT_TRUE(tracker.CheckExpired(kUser, kFirstUse + 62_s, 2));

    tracker.Clear(kUser);
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse + 63_s));
    EXPECT_FALSE(tracker.CheckExpired(kUser, kFirstUse + 63_s, 1));
}

TEST(TestExpiringUserTracker, ClearOnlyAffectsTheGivenUser)
{
    ExpiringUserTracker tracker;
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse));
    ASSERT_TRUE(tracker.Track(kOtherUser, kFirstUse));

    tracker.Clear(kUser);
    EXPECT_FALSE(tracker.IsTracked(kUser));
    EXPECT_TRUE(tracker.CheckExpired(kOtherUser, kFirstUse + 60_s, 1));

    // The next use of the cleared user starts a new timeout.
    ASSERT_TRUE(tracker.Track(kUser, kFirstUse + 60_s));
    EXPECT_FALSE(tracker.CheckExpired(kUser, kFirstUse + 60_s, 1));
}

TEST(TestExpiringUserTracker, ExpiredUserCanBeReplacedWhenTableIsFull)
{
    constexpr uint16_t kMaxUsers  = static_cast<uint16_t>(ExpiringUserTracker::kMaxTrackedUsers);
    constexpr uint16_t kExtraUser = kMaxUsers + 1;

    ExpiringUserTracker tracker;
    EXPECT_EQ(tracker.GetTrackedUser(0), std::nullopt);

    // Only the last user has expired 60 seconds after kFirstUse.
    for (uint16_t userIndex = 1; userIndex < kMaxUsers; userIndex++)
    {
        ASSERT_TRUE(tracker.Track(userIndex, kFirstUse + 30_s));
    }
    ASSERT_TRUE(tracker.Track(kMaxUsers, kFirstUse));
    ASSERT_FALSE(tracker.Track(kExtraUser, kFirstUse + 60_s));

    size_t expiredCount = 0;
    for (size_t slot = 0; slot < ExpiringUserTracker::kMaxTrackedUsers; slot++)
    {
        auto userIndex = tracker.GetTrackedUser(slot);
        ASSERT_TRUE(userIndex.has_value());
        if (tracker.CheckExpired(*userIndex, kFirstUse + 60_s, 1))
        {
            expiredCount++;
            EXPECT_EQ(*userIndex, kMaxUsers);
            tracker.Clear(*userIndex);
            EXPECT_EQ(tracker.GetTrackedUser(slot), std::nullopt);
        }
    }
    EXPECT_EQ(expiredCount, 1u);
    EXPECT_TRUE(tracker.Track(kExtraUser, kFirstUse + 60_s));
}

TEST(TestExpiringUserTracker, FullTableRejectsNewUserWithoutEviction)
{
    ExpiringUserTracker tracker;
    constexpr uint16_t kMaxUsers = static_cast<uint16_t>(ExpiringUserTracker::kMaxTrackedUsers);
    for (uint16_t userIndex = 1; userIndex <= kMaxUsers; userIndex++)
    {
        ASSERT_TRUE(tracker.Track(userIndex, kFirstUse));
    }

    constexpr uint16_t kExtraUser = kMaxUsers + 1;
    EXPECT_FALSE(tracker.Track(kExtraUser, kFirstUse));
    EXPECT_FALSE(tracker.IsTracked(kExtraUser));
    for (uint16_t userIndex = 1; userIndex <= kMaxUsers; userIndex++)
    {
        EXPECT_TRUE(tracker.CheckExpired(userIndex, kFirstUse + 60_s, 1));
    }

    tracker.Clear(kUser);
    EXPECT_TRUE(tracker.Track(kExtraUser, kFirstUse));
}

} // namespace
