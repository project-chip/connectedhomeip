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

#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/NodeId.h>
#include <lib/support/CodeUtils.h>

namespace chip {
namespace JointFabric {

/**
 * Inputs used by JFA-B to select the local fabric index on which a just-commissioned device must be
 * finalized. The device lives on the fabric its NOC was issued under, which is only known reliably
 * from the compressed fabric id reported by JFC-B in the ownership transfer.
 */
struct FinalizeFabricSelectionInput
{
    // Compressed fabric id reported by JFC-B (kUndefinedCompressedFabricId if omitted).
    CompressedFabricId reportedCompressedFabricId = kUndefinedCompressedFabricId;
    // Local fabric index matching reportedCompressedFabricId (kUndefinedFabricIndex if none).
    FabricIndex reportedFabricIndex = kUndefinedFabricIndex;
    // JFA-B's own locally-anchored fabric index.
    FabricIndex localFabricIndex = kUndefinedFabricIndex;
    // True if the Fabric-A JF materials have ever been installed on JFC-B since this JFA-B started.
    // Once that has happened, JFC-B may have issued NOCs on either fabric, so the current JCM state
    // cannot establish which fabric a given device belongs to.
    bool jfMaterialsEverActivated = false;
};

/**
 * Selects the fabric index on which to finalize a newly commissioned device.
 *
 * - If JFC-B reported the NOC's fabric, it is authoritative. It must match a local fabric, otherwise
 *   CHIP_ERROR_NOT_FOUND is returned.
 * - If JFC-B omitted it, the local fabric is only unambiguous when JF materials have never been
 *   activated: every NOC was then issued on the local fabric. Otherwise the transfer is rejected
 *   with CHIP_ERROR_INCORRECT_STATE instead of guessing from the current (possibly changed) JCM
 *   state.
 */
inline CHIP_ERROR SelectFinalizeFabricIndex(const FinalizeFabricSelectionInput & in, FabricIndex & outFabricIndex)
{
    outFabricIndex = kUndefinedFabricIndex;

    if (in.reportedCompressedFabricId != kUndefinedCompressedFabricId)
    {
        VerifyOrReturnError(in.reportedFabricIndex != kUndefinedFabricIndex, CHIP_ERROR_NOT_FOUND);
        outFabricIndex = in.reportedFabricIndex;
        return CHIP_NO_ERROR;
    }

    VerifyOrReturnError(!in.jfMaterialsEverActivated, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(in.localFabricIndex != kUndefinedFabricIndex, CHIP_ERROR_INCORRECT_STATE);
    outFabricIndex = in.localFabricIndex;
    return CHIP_NO_ERROR;
}

} // namespace JointFabric
} // namespace chip
