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
 * Records, on JFC-B, the compressed fabric id of the fabric under which the most recent NOC was
 * issued (Fabric A when JF materials were in use at issue time, otherwise the local fabric).
 *
 * The ownership transfer reports this value to JFA-B, which uses it as the only source for the
 * fabric on which to finalize the device. There is deliberately no fallback to the commissioner's
 * current fabric: that can change after issuance (JF materials installed or cleared).
 */
class IssuedFabricRecord
{
public:
    // Called at the start of every NOC issuance, so a failed issuance never leaves a stale record.
    void Clear()
    {
        mNodeId             = kUndefinedNodeId;
        mCompressedFabricId = kUndefinedCompressedFabricId;
    }

    // Records the fabric of a NOC issued for nodeId. An undefined node or fabric id is rejected so
    // the caller fails the issuance instead of issuing a NOC with no record.
    CHIP_ERROR Record(NodeId nodeId, CompressedFabricId compressedFabricId)
    {
        Clear();
        VerifyOrReturnError(nodeId != kUndefinedNodeId, CHIP_ERROR_INVALID_ARGUMENT);
        VerifyOrReturnError(compressedFabricId != kUndefinedCompressedFabricId, CHIP_ERROR_INVALID_ARGUMENT);
        mNodeId             = nodeId;
        mCompressedFabricId = compressedFabricId;
        return CHIP_NO_ERROR;
    }

    // Returns kUndefinedCompressedFabricId if no NOC was recorded for nodeId.
    CompressedFabricId Get(NodeId nodeId) const
    {
        return (nodeId != kUndefinedNodeId && mNodeId == nodeId) ? mCompressedFabricId : kUndefinedCompressedFabricId;
    }

    // Resolves the compressed fabric id to report in the ownership transfer for nodeId. Fails with
    // CHIP_ERROR_INCORRECT_STATE when there is no record, so the transfer is aborted rather than
    // reporting a guess.
    CHIP_ERROR ResolveForOwnershipTransfer(NodeId nodeId, CompressedFabricId & outCompressedFabricId) const
    {
        outCompressedFabricId = Get(nodeId);
        VerifyOrReturnError(outCompressedFabricId != kUndefinedCompressedFabricId, CHIP_ERROR_INCORRECT_STATE);
        return CHIP_NO_ERROR;
    }

private:
    NodeId mNodeId                         = kUndefinedNodeId;
    CompressedFabricId mCompressedFabricId = kUndefinedCompressedFabricId;
};

} // namespace JointFabric
} // namespace chip
