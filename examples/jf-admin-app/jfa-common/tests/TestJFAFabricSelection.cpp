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

// Regression tests for selecting the fabric on which JFA-B finalizes a newly commissioned device.
//
// The device lives on the fabric its NOC was issued under. JFC-B records that fabric at issue time
// (IssuedFabricRecord) and reports it in the ownership transfer; JFA-B uses only that report
// (SelectFinalizeFabricIndex). These tests drive both halves end to end, including the transition
// scenarios where JFA-B state and JFC-B state can disagree.

#include "IssuedFabricRecord.h"
#include "JFAFabricSelection.h"

#include <pw_unit_test/framework.h>

using namespace chip;
using namespace chip::JointFabric;

namespace {

constexpr NodeId kNode                    = 0x1234;
constexpr NodeId kOtherNode               = 0x5678;
constexpr FabricIndex kLocalFabricIndex   = 1;
constexpr FabricIndex kFabricAIndex       = 2;
constexpr CompressedFabricId kLocalCfid   = 0x1111111111111111ULL;
constexpr CompressedFabricId kFabricACfid = 0xAAAAAAAAAAAAAAAAULL;

// Stand-in for JFA-B's fabric table lookup (FindFabricIndexByCompressedFabricId).
FabricIndex LookupLocalFabric(CompressedFabricId cfid)
{
    if (cfid == kLocalCfid)
    {
        return kLocalFabricIndex;
    }
    if (cfid == kFabricACfid)
    {
        return kFabricAIndex;
    }
    return kUndefinedFabricIndex;
}

// Mirrors JFAManagerBase::FinalizeCommissioning: the only input is the cfid reported by JFC-B.
CHIP_ERROR Finalize(CompressedFabricId reportedCfid, FabricIndex & out)
{
    FinalizeFabricSelectionInput in;
    in.reportedCompressedFabricId = reportedCfid;
    in.reportedFabricIndex =
        (reportedCfid != kUndefinedCompressedFabricId) ? LookupLocalFabric(reportedCfid) : kUndefinedFabricIndex;
    return SelectFinalizeFabricIndex(in, out);
}

// Mirrors the JFC-B ownership transfer followed by JFA-B finalization.
CHIP_ERROR TransferAndFinalize(const IssuedFabricRecord & record, NodeId nodeId, FabricIndex & out)
{
    CompressedFabricId cfid = kUndefinedCompressedFabricId;
    ReturnErrorOnFailure(record.ResolveForOwnershipTransfer(nodeId, cfid));
    return Finalize(cfid, out);
}

// --- JFA-B selection ---

TEST(TestJFAFabricSelection, ReportedFabricAIsUsed)
{
    FabricIndex out;
    EXPECT_EQ(Finalize(kFabricACfid, out), CHIP_NO_ERROR);
    EXPECT_EQ(out, kFabricAIndex);
}

TEST(TestJFAFabricSelection, ReportedLocalFabricIsUsed)
{
    FabricIndex out;
    EXPECT_EQ(Finalize(kLocalCfid, out), CHIP_NO_ERROR);
    EXPECT_EQ(out, kLocalFabricIndex);
}

TEST(TestJFAFabricSelection, UnknownReportedFabricIsRejected)
{
    FabricIndex out;
    EXPECT_EQ(Finalize(0x42, out), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(out, kUndefinedFabricIndex);
}

TEST(TestJFAFabricSelection, OmittedFabricIsAlwaysRejected)
{
    FabricIndex out;
    EXPECT_EQ(Finalize(kUndefinedCompressedFabricId, out), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(out, kUndefinedFabricIndex);
}

// --- Transition scenarios from the review ---

// JFA-B restarts (losing all in-memory JCM state) while JFC-B restored JF materials from storage and
// issued a Fabric-A NOC. The device must still be finalized on Fabric A, and a client that omits the
// fabric must be rejected rather than defaulted to the local fabric.
TEST(TestJFAFabricSelection, JfaRestartWithJfcRestoredMaterials)
{
    IssuedFabricRecord jfcRecord;
    ASSERT_EQ(jfcRecord.Record(kNode, kFabricACfid), CHIP_NO_ERROR);

    FabricIndex out;
    EXPECT_EQ(TransferAndFinalize(jfcRecord, kNode, out), CHIP_NO_ERROR);
    EXPECT_EQ(out, kFabricAIndex);

    EXPECT_EQ(Finalize(kUndefinedCompressedFabricId, out), CHIP_ERROR_INVALID_ARGUMENT);
}

// The JF materials installation ack is lost: JFC-B installed them and issued a Fabric-A NOC, while
// JFA-B still believes they are not active. Selection does not consult JFA-B state, so Fabric A wins.
TEST(TestJFAFabricSelection, LostInstallAcknowledgment)
{
    IssuedFabricRecord jfcRecord;
    ASSERT_EQ(jfcRecord.Record(kNode, kFabricACfid), CHIP_NO_ERROR);

    FabricIndex out;
    EXPECT_EQ(TransferAndFinalize(jfcRecord, kNode, out), CHIP_NO_ERROR);
    EXPECT_EQ(out, kFabricAIndex);
}

// The NOC was issued on the local fabric before the JF materials were installed, and finalization
// happens after activation. The device must be finalized on the local fabric, not Fabric A.
TEST(TestJFAFabricSelection, NocIssuedBeforeActivationFinalizedAfter)
{
    IssuedFabricRecord jfcRecord;
    ASSERT_EQ(jfcRecord.Record(kNode, kLocalCfid), CHIP_NO_ERROR);

    FabricIndex out;
    EXPECT_EQ(TransferAndFinalize(jfcRecord, kNode, out), CHIP_NO_ERROR);
    EXPECT_EQ(out, kLocalFabricIndex);
}

// --- JFC-B issued-fabric record ---

// No NOC was recorded for the node (e.g. issuance failed, or JFC-B restarted): the ownership transfer
// must be aborted instead of reporting the commissioner's current fabric.
TEST(TestJFAFabricSelection, MissingIssuedFabricRecordAbortsTransfer)
{
    IssuedFabricRecord jfcRecord;
    FabricIndex out = kLocalFabricIndex;
    EXPECT_EQ(TransferAndFinalize(jfcRecord, kNode, out), CHIP_ERROR_INCORRECT_STATE);
}

TEST(TestJFAFabricSelection, RecordForAnotherNodeAbortsTransfer)
{
    IssuedFabricRecord jfcRecord;
    ASSERT_EQ(jfcRecord.Record(kOtherNode, kFabricACfid), CHIP_NO_ERROR);
    FabricIndex out;
    EXPECT_EQ(TransferAndFinalize(jfcRecord, kNode, out), CHIP_ERROR_INCORRECT_STATE);
}

// A failed cfid computation must fail the issuance and leave no (stale) record behind.
TEST(TestJFAFabricSelection, FailedIssuanceLeavesNoRecord)
{
    IssuedFabricRecord jfcRecord;
    ASSERT_EQ(jfcRecord.Record(kNode, kLocalCfid), CHIP_NO_ERROR);

    // Next issuance for the same node: Clear() at start, then the cfid cannot be computed.
    jfcRecord.Clear();
    EXPECT_EQ(jfcRecord.Record(kNode, kUndefinedCompressedFabricId), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(jfcRecord.Get(kNode), kUndefinedCompressedFabricId);

    FabricIndex out;
    EXPECT_EQ(TransferAndFinalize(jfcRecord, kNode, out), CHIP_ERROR_INCORRECT_STATE);
}

TEST(TestJFAFabricSelection, UndefinedNodeIsNeverResolved)
{
    IssuedFabricRecord jfcRecord;
    EXPECT_EQ(jfcRecord.Record(kUndefinedNodeId, kFabricACfid), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(jfcRecord.Get(kUndefinedNodeId), kUndefinedCompressedFabricId);
}

} // namespace
