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
 * finalized.
 *
 * The device lives on the fabric its NOC was issued under. Only JFC-B knows that, so the compressed
 * fabric id it reports in the ownership transfer is the sole input. No JFA-B state (current JCM
 * state, whether JF materials were pushed or acknowledged) is used: that state is volatile across a
 * JFA-B restart (JFC-B may restore JF materials from storage) and can disagree with JFC-B when an
 * installation acknowledgment is lost or delayed.
 */
struct FinalizeFabricSelectionInput
{
    // Compressed fabric id reported by JFC-B (kUndefinedCompressedFabricId if omitted).
    CompressedFabricId reportedCompressedFabricId = kUndefinedCompressedFabricId;
    // Local fabric index matching reportedCompressedFabricId (kUndefinedFabricIndex if none).
    FabricIndex reportedFabricIndex = kUndefinedFabricIndex;
};

/**
 * Selects the fabric index on which to finalize a newly commissioned device.
 *
 * - The reported compressed fabric id is required. If it is omitted the transfer is ambiguous and is
 *   rejected with CHIP_ERROR_INVALID_ARGUMENT; the fabric is never guessed.
 * - It must match a local fabric, otherwise CHIP_ERROR_NOT_FOUND is returned.
 */
inline CHIP_ERROR SelectFinalizeFabricIndex(const FinalizeFabricSelectionInput & in, FabricIndex & outFabricIndex)
{
    outFabricIndex = kUndefinedFabricIndex;
    VerifyOrReturnError(in.reportedCompressedFabricId != kUndefinedCompressedFabricId, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(in.reportedFabricIndex != kUndefinedFabricIndex, CHIP_ERROR_NOT_FOUND);
    outFabricIndex = in.reportedFabricIndex;
    return CHIP_NO_ERROR;
}

} // namespace JointFabric
} // namespace chip
