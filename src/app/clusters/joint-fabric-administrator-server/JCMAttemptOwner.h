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

#pragma once

#include <lib/core/DataModelTypes.h>

#include <optional>

namespace chip {
namespace app {
namespace Clusters {
namespace JointFabricAdministrator {

/**
 * Tracks which fabric owns the in-progress Joint Commissioning Method (JCM) attempt.
 *
 * The owner is the accessing fabric on which JFA-A invoked AnnounceJointFabricAdministrator. The
 * fail-safe used for the JCM exchange (ICACCSRRequest / AddICAC) is armed on that same fabric.
 *
 * Lifecycle:
 * - Begin() records the owner when a JCM attempt starts.
 * - OnCommissioningComplete() releases the owner when the attempt completes successfully on the
 *   owning fabric. The JF materials and peer identity are kept, since the attempt succeeded.
 * - Abort() releases the owner when the attempt fails before a fail-safe is armed for it (for
 *   example when trust verification of the Announce fails).
 * - OnVerificationFailed() releases the owner on a failed Announce verification only when no
 *   fail-safe is armed on the owning fabric; otherwise the armed fail-safe keeps the rollback.
 * - While an owner is active, an attempt from another fabric must be rejected (see
 *   CanBeginFor()), so it cannot take over the owner of an attempt that is still in progress.
 * - An owner with no armed fail-safe and no Announce verification running is stale (see
 *   IsStale()): the owning fabric never armed a fail-safe, so no JF materials can have been
 *   installed and nothing would ever release it. ReleaseIfStale() lets the next Announce take over,
 *   so a peer that disappears after Announce cannot block other fabrics indefinitely.
 * - ConsumeFailSafeExpiry() returns true (and releases the owner) only when the expired fail-safe
 *   belongs to the owning fabric of an attempt that is still in progress. Expiries on other fabrics,
 *   or after the attempt has completed, are unrelated and must not clear the JCM state.
 */
class JCMAttemptOwner
{
public:
    void Begin(FabricIndex fabricIndex) { mOwner = fabricIndex; }

    // True if a new attempt from fabricIndex may start: no attempt is in progress, or the attempt
    // in progress is owned by the same fabric.
    bool CanBeginFor(FabricIndex fabricIndex) const { return !mOwner.has_value() || mOwner.value() == fabricIndex; }

    // Releases the owner of an attempt that ended without a fail-safe expiry or a completion.
    void Abort() { mOwner.reset(); }

    // Called when the trust verification of an Announce from fabricIndex fails. A fail-safe armed
    // on that fabric means an attempt is already under way (for example a repeat Announce after
    // JF materials were installed); its expiry or CommissioningComplete releases the owner and
    // cleans up, so the owner is kept. Without an armed fail-safe nothing else would release it.
    // Returns true if the owner was released.
    bool OnVerificationFailed(FabricIndex fabricIndex, bool failSafeArmedOnFabric)
    {
        if (!IsOwnedBy(fabricIndex) || failSafeArmedOnFabric)
        {
            return false;
        }
        mOwner.reset();
        return true;
    }

    // Returns true if the owner was released.
    bool OnCommissioningComplete(FabricIndex fabricIndex)
    {
        if (!IsOwnedBy(fabricIndex))
        {
            return false;
        }
        mOwner.reset();
        return true;
    }

    // Returns true if the caller must abort the JCM attempt and clean up its state.
    bool ConsumeFailSafeExpiry(FabricIndex fabricIndex)
    {
        if (!IsOwnedBy(fabricIndex))
        {
            return false;
        }
        mOwner.reset();
        return true;
    }

    // True if the active owner can be replaced: no fail-safe is armed on the owning fabric and no
    // Announce verification is running for it. Both are observed by the caller.
    bool IsStale(bool failSafeArmedOnOwner, bool verificationActive) const
    {
        return mOwner.has_value() && !failSafeArmedOnOwner && !verificationActive;
    }

    // Releases a stale owner so that an attempt from another fabric can start. Returns true if the
    // owner was released.
    bool ReleaseIfStale(bool failSafeArmedOnOwner, bool verificationActive)
    {
        if (!IsStale(failSafeArmedOnOwner, verificationActive))
        {
            return false;
        }
        mOwner.reset();
        return true;
    }

    std::optional<FabricIndex> GetOwner() const { return mOwner; }
    bool IsActive() const { return mOwner.has_value(); }
    bool IsOwnedBy(FabricIndex fabricIndex) const { return mOwner.has_value() && mOwner.value() == fabricIndex; }

private:
    std::optional<FabricIndex> mOwner;
};

} // namespace JointFabricAdministrator
} // namespace Clusters
} // namespace app
} // namespace chip
