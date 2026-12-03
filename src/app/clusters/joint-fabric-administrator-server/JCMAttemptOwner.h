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
 * - While an owner is active, an attempt from another fabric must be rejected (see
 *   CanBeginFor()), so it cannot take over the owner of an attempt that is still in progress.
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

    bool IsActive() const { return mOwner.has_value(); }
    bool IsOwnedBy(FabricIndex fabricIndex) const { return mOwner.has_value() && mOwner.value() == fabricIndex; }

private:
    std::optional<FabricIndex> mOwner;
};

} // namespace JointFabricAdministrator
} // namespace Clusters
} // namespace app
} // namespace chip
