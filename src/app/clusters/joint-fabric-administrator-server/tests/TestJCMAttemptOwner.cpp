/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#include <app/clusters/joint-fabric-administrator-server/JCMAttemptOwner.h>

#include <pw_unit_test/framework.h>

using chip::FabricIndex;
using chip::app::Clusters::JointFabricAdministrator::JCMAttemptOwner;

namespace {

constexpr FabricIndex kJCMFabric   = 1;
constexpr FabricIndex kOtherFabric = 2;

TEST(TestJCMAttemptOwner, NoAttemptIgnoresExpiry)
{
    JCMAttemptOwner owner;
    EXPECT_FALSE(owner.IsActive());
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kJCMFabric));
}

TEST(TestJCMAttemptOwner, ExpiryOnOwningFabricAbortsAttempt)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    EXPECT_TRUE(owner.ConsumeFailSafeExpiry(kJCMFabric));
    EXPECT_FALSE(owner.IsActive());
    // A second expiry has nothing left to abort.
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kJCMFabric));
}

TEST(TestJCMAttemptOwner, ExpiryOnOtherFabricIsIgnored)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kOtherFabric));
    EXPECT_TRUE(owner.IsOwnedBy(kJCMFabric));
}

TEST(TestJCMAttemptOwner, LaterExpiryAfterSuccessfulCompletionIsIgnored)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);

    // CommissioningComplete on another fabric does not end the JCM attempt.
    EXPECT_FALSE(owner.OnCommissioningComplete(kOtherFabric));
    EXPECT_TRUE(owner.IsOwnedBy(kJCMFabric));

    // Successful completion on the owning fabric releases the owner.
    EXPECT_TRUE(owner.OnCommissioningComplete(kJCMFabric));
    EXPECT_FALSE(owner.IsActive());

    // A later, unrelated fail-safe expiry on the same fabric must not trigger JCM cleanup.
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kJCMFabric));
}

TEST(TestJCMAttemptOwner, NewAttemptAfterCompletionIsTrackedAgain)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    EXPECT_TRUE(owner.OnCommissioningComplete(kJCMFabric));

    owner.Begin(kOtherFabric);
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kJCMFabric));
    EXPECT_TRUE(owner.ConsumeFailSafeExpiry(kOtherFabric));
}

TEST(TestJCMAttemptOwner, OtherFabricCannotTakeOverActiveAttempt)
{
    JCMAttemptOwner owner;
    EXPECT_TRUE(owner.CanBeginFor(kJCMFabric));
    owner.Begin(kJCMFabric);

    // While the attempt is in progress only the owning fabric may start again.
    EXPECT_FALSE(owner.CanBeginFor(kOtherFabric));
    EXPECT_TRUE(owner.CanBeginFor(kJCMFabric));

    // The owner's fail-safe expiry still aborts the attempt.
    EXPECT_TRUE(owner.ConsumeFailSafeExpiry(kJCMFabric));
    EXPECT_TRUE(owner.CanBeginFor(kOtherFabric));
}

TEST(TestJCMAttemptOwner, AbortReleasesOwner)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    owner.Abort();
    EXPECT_FALSE(owner.IsActive());
    EXPECT_TRUE(owner.CanBeginFor(kOtherFabric));
    // Nothing is left for a later expiry to abort.
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kJCMFabric));
}

TEST(TestJCMAttemptOwner, FailedFreshAnnounceReleasesOwner)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    // No fail-safe armed yet: nothing else would release the owner.
    EXPECT_TRUE(owner.OnVerificationFailed(kJCMFabric, false));
    EXPECT_FALSE(owner.IsActive());
    EXPECT_TRUE(owner.CanBeginFor(kOtherFabric));
}

TEST(TestJCMAttemptOwner, FailedRepeatAnnounceKeepsOwnerForExpiryCleanup)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    // The fail-safe is armed and JF materials may be installed. The same fabric repeats Announce
    // and its verification fails.
    EXPECT_TRUE(owner.CanBeginFor(kJCMFabric));
    owner.Begin(kJCMFabric);
    EXPECT_FALSE(owner.OnVerificationFailed(kJCMFabric, true));
    EXPECT_TRUE(owner.IsOwnedBy(kJCMFabric));
    EXPECT_FALSE(owner.CanBeginFor(kOtherFabric));
    // The armed fail-safe's expiry still owns the rollback.
    EXPECT_TRUE(owner.ConsumeFailSafeExpiry(kJCMFabric));
    EXPECT_FALSE(owner.IsActive());
}

TEST(TestJCMAttemptOwner, OwnerWithoutFailSafeIsStaleAndCanBeTakenOver)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    // Announce succeeded, but the owning fabric never armed a fail-safe.
    EXPECT_TRUE(owner.IsStale(false, false));
    EXPECT_FALSE(owner.CanBeginFor(kOtherFabric));
    EXPECT_TRUE(owner.ReleaseIfStale(false, false));
    EXPECT_TRUE(owner.CanBeginFor(kOtherFabric));
    owner.Begin(kOtherFabric);
    EXPECT_TRUE(owner.IsOwnedBy(kOtherFabric));
    // The old owner's later expiry must not clean up the new attempt.
    EXPECT_FALSE(owner.ConsumeFailSafeExpiry(kJCMFabric));
}

TEST(TestJCMAttemptOwner, OwnerWithArmedFailSafeIsNotStale)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    // JF materials may be installed under the armed fail-safe; its expiry owns the rollback.
    EXPECT_FALSE(owner.IsStale(true, false));
    EXPECT_FALSE(owner.ReleaseIfStale(true, false));
    EXPECT_TRUE(owner.IsOwnedBy(kJCMFabric));
    EXPECT_FALSE(owner.CanBeginFor(kOtherFabric));
}

TEST(TestJCMAttemptOwner, OwnerWithVerificationRunningIsNotStale)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    EXPECT_FALSE(owner.IsStale(false, true));
    EXPECT_FALSE(owner.ReleaseIfStale(false, true));
    EXPECT_TRUE(owner.IsOwnedBy(kJCMFabric));
}

TEST(TestJCMAttemptOwner, NoOwnerIsNeverStale)
{
    JCMAttemptOwner owner;
    EXPECT_FALSE(owner.IsStale(false, false));
    EXPECT_FALSE(owner.ReleaseIfStale(false, false));
}

TEST(TestJCMAttemptOwner, FailedVerificationFromNonOwnerIsIgnored)
{
    JCMAttemptOwner owner;
    owner.Begin(kJCMFabric);
    EXPECT_FALSE(owner.OnVerificationFailed(kOtherFabric, false));
    EXPECT_TRUE(owner.IsOwnedBy(kJCMFabric));
}

} // namespace
