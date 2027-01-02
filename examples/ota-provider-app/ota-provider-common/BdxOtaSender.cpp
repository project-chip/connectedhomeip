/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

#include <ota-provider-common/BdxOtaSender.h>

#include <lib/core/CHIPError.h>
#include <lib/support/BitFlags.h>
#include <lib/support/CHIPMemString.h>
#include <messaging/ExchangeContext.h>
#include <messaging/Flags.h>
#include <protocols/bdx/BdxTransferSession.h>
#include <transport/Session.h>

#include <fstream>

using chip::bdx::StatusCode;
using chip::bdx::TransferControlFlags;
using chip::bdx::TransferSession;

BdxOtaSender::BdxOtaSender()
{
    memset(mFileDesignator, 0, chip::bdx::kMaxFileDesignatorLen);
}

CHIP_ERROR BdxOtaSender::InitializeTransfer(chip::FabricIndex fabricIndex, chip::NodeId nodeId)
{
    if (mInitialized && mWaitingForRestart)
    {
        // Nothing has used the transfer prepared for a requestor restarting its download, so it is stale.
        Reset();
    }
    if (mInitialized)
    {
        // Reset stale connection from the Same Node if exists
        if ((mFabricIndex.HasValue() && mFabricIndex.Value() == fabricIndex) && (mNodeId.HasValue() && mNodeId.Value() == nodeId))
        {
            Reset();
        }
        // Prevent a new node connection since another is active
        else if ((mFabricIndex.HasValue() && mFabricIndex.Value() != fabricIndex) ||
                 (mNodeId.HasValue() && mNodeId.Value() != nodeId))
        {
            return CHIP_ERROR_BUSY;
        }
        else
        {
            return CHIP_ERROR_INTERNAL;
        }
    }
    mRequestedMaxBlockSize.reset();
    mFabricIndex.SetValue(fabricIndex);
    mNodeId.SetValue(nodeId);
    mInitialized = true;
    return CHIP_NO_ERROR;
}

CHIP_ERROR BdxOtaSender::PrepareForTransfer(chip::System::Layer * layer, chip::bdx::TransferRole role,
                                            chip::BitFlags<chip::bdx::TransferControlFlags> xferControlOpts, uint16_t maxBlockSize,
                                            chip::System::Clock::Timeout timeout, chip::System::Clock::Timeout pollFreq)
{
    mParams = { layer, role, xferControlOpts, maxBlockSize, timeout, pollFreq };
    return Responder::PrepareForTransfer(layer, role, xferControlOpts, maxBlockSize, timeout, pollFreq);
}

std::streamoff BdxOtaSender::ImageSize(const std::string & path)
{
    std::ifstream otaFile(path.c_str(), std::ifstream::in | std::ios::binary | std::ios::ate);
    VerifyOrReturnValue(otaFile.good(), -1);
    return otaFile.tellg();
}

CHIP_ERROR BdxOtaSender::OnMessageReceived(chip::Messaging::ExchangeContext * ec, const chip::PayloadHeader & payloadHeader,
                                           chip::System::PacketBufferHandle && payload)
{
    VerifyOrReturnError(ec != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mInitialized && mFabricIndex.HasValue() && mNodeId.HasValue(), CHIP_ERROR_INCORRECT_STATE);

    // Only a unicast CASE/PASE session carries an authenticated peer identity. Reject group and
    // unauthenticated sessions, whose GetPeer() is the unauthenticated packet-header source node id.
    const auto & session = ec->GetSessionHandle();
    VerifyOrReturnError(session->IsSecureSession(), CHIP_ERROR_INVALID_DESTINATION_NODE_ID);

    // Serve only the requester the transfer was prepared for by its QueryImage. The exchange already
    // driving the transfer passes this by construction, so it is never rejected here.
    VerifyOrReturnError(session->GetFabricIndex() == mFabricIndex.Value() && session->GetPeer().GetNodeId() == mNodeId.Value(),
                        CHIP_ERROR_INVALID_DESTINATION_NODE_ID);

    mWaitingForRestart   = false;
    const CHIP_ERROR err = chip::bdx::TransferFacilitator::OnMessageReceived(ec, payloadHeader, std::move(payload));
    if (payloadHeader.HasMessageType(chip::Protocols::SecureChannel::MsgType::StatusReport))
    {
        // Handle the requestor's StatusReport now, so that the transfer is prepared again before a restarted download arrives.
        ScheduleImmediatePoll();
    }
    return err;
}

void BdxOtaSender::HandleTransferSessionOutput(TransferSession::OutputEvent & event)
{
    CHIP_ERROR err = CHIP_NO_ERROR;

    if (event.EventType != TransferSession::OutputEventType::kNone)
    {
        ChipLogDetail(BDX, "OutputEvent type: %s", event.ToString(event.EventType));
    }

    switch (event.EventType)
    {
    case TransferSession::OutputEventType::kNone:
        break;
    case TransferSession::OutputEventType::kMsgToSend: {
        chip::Messaging::SendFlags sendFlags;
        if (!event.msgTypeData.HasMessageType(chip::Protocols::SecureChannel::MsgType::StatusReport))
        {
            // All messages sent from the Sender expect a response, except for a StatusReport which would indicate an error and the
            // end of the transfer.
            sendFlags.Set(chip::Messaging::SendMessageFlags::kExpectResponse);
        }
        VerifyOrReturn(mExchangeCtx != nullptr);
        err = mExchangeCtx->SendMessage(event.msgTypeData.ProtocolId, event.msgTypeData.MessageType, std::move(event.MsgData),
                                        sendFlags);

        if (err == CHIP_NO_ERROR)
        {
            if (!sendFlags.Has(chip::Messaging::SendMessageFlags::kExpectResponse))
            {
                // After sending the StatusReport, exchange context gets closed so, set mExchangeCtx to null
                mExchangeCtx = nullptr;
                if (mWaitForRestartAfterStatusReport)
                {
                    // The requestor restarts from offset 0 as soon as it has this StatusReport, so prepare again now rather
                    // than on a later poll, which the restarted ReceiveInit could beat.
                    ResetAndWaitForRestart();
                }
            }
        }
        else
        {
            ChipLogError(BDX, "SendMessage failed: %" CHIP_ERROR_FORMAT, err.Format());
            Reset();
        }

        break;
    }
    case TransferSession::OutputEventType::kInitReceived: {
        // TransferSession will automatically reject a transfer if there are no
        // common supported control modes. It will also default to the smaller
        // block size.
        mRequestedMaxBlockSize = event.transferInitData.MaxBlockSize;

        TransferSession::TransferAcceptData acceptData;
        acceptData.ControlMode  = TransferControlFlags::kReceiverDrive; // OTA must use receiver drive
        acceptData.MaxBlockSize = mTransfer.GetTransferBlockSize();
        acceptData.Length       = mTransfer.GetTransferLength();
        VerifyOrReturn(mTransfer.AcceptTransfer(acceptData) == CHIP_NO_ERROR,
                       ChipLogError(BDX, "AcceptTransfer failed: %" CHIP_ERROR_FORMAT, err.Format()));

        // Store the file designator used during block query
        uint16_t fdl       = 0;
        const uint8_t * fd = mTransfer.GetFileDesignator(fdl);
        VerifyOrReturn(fdl < chip::bdx::kMaxFileDesignatorLen,
                       ChipLogError(BDX, "Cannot store file designator with length = %d", fdl));
        memcpy(mFileDesignator, fd, fdl);
        mFileDesignator[fdl] = 0;

        // Validate that the designator exists in the map
        const auto entry = mFileDesignatorMap.find(mFileDesignator);
        if (entry == mFileDesignatorMap.cend())
        {
            VerifyOrReturn(mTransfer.AbortTransfer(StatusCode::kFileDesignatorUnknown) == CHIP_NO_ERROR,
                           ChipLogError(BDX, "AbortTransfer failed"));
            return;
        }

        if (mTransfer.GetStartOffset() > 0)
        {
            // A negative size means the image cannot be opened or sized, which must not become a huge unsigned size.
            const std::streamoff fileSize = ImageSize(entry->second);
            if (fileSize < 0)
            {
                VerifyOrReturn(mTransfer.AbortTransfer(StatusCode::kFileDesignatorUnknown) == CHIP_NO_ERROR,
                               ChipLogError(BDX, "AbortTransfer failed"));
                return;
            }
            if (static_cast<uint64_t>(fileSize) <= mTransfer.GetStartOffset())
            {
                VerifyOrReturn(mTransfer.AbortTransfer(StatusCode::kStartOffsetNotSupported) == CHIP_NO_ERROR,
                               ChipLogError(BDX, "AbortTransfer failed"));
                // The requestor restarts from offset 0 on a new exchange, see kMsgToSend.
                mWaitForRestartAfterStatusReport = true;
                return;
            }
        }

        break;
    }
    case TransferSession::OutputEventType::kQueryReceived:
    case TransferSession::OutputEventType::kQueryWithSkipReceived: {
        TransferSession::BlockData blockData;
        uint16_t blockSize   = mTransfer.GetTransferBlockSize();
        uint16_t bytesToRead = blockSize;
        uint64_t bytesToSkip = 0;

        if (event.EventType == TransferSession::OutputEventType::kQueryWithSkipReceived)
        {
            bytesToSkip = event.bytesToSkip.BytesToSkip;
        }
        uint64_t seekOffset = mNumBytesSent + bytesToSkip;

        // TODO: This should be a utility function in TransferSession
        if ((mTransfer.GetTransferLength() > 0) && ((seekOffset + blockSize) > mTransfer.GetTransferLength()))
        {
            // cast should be safe because of condition above
            bytesToRead = static_cast<uint16_t>(mTransfer.GetTransferLength() - seekOffset);
        }

        chip::System::PacketBufferHandle blockBuf = chip::System::PacketBufferHandle::New(bytesToRead);
        if (blockBuf.IsNull())
        {
            // TODO(#13981): AbortTransfer() needs to support GeneralStatusCode failures as well as BDX specific errors.
            TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kUnknown);
            return;
        }

        const auto entry = mFileDesignatorMap.find(mFileDesignator);
        if (entry == mFileDesignatorMap.cend())
        {
            VerifyOrReturn(mTransfer.AbortTransfer(StatusCode::kFileDesignatorUnknown) == CHIP_NO_ERROR,
                           ChipLogError(BDX, "AbortTransfer failed"));
            return;
        }
        std::ifstream otaFile(entry->second.c_str(), std::ifstream::in | std::ios::binary);
        if (!otaFile.good())
        {
            ChipLogError(BDX, "OTA file open failed");
            TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kFileDesignatorUnknown);
            return;
        }

        const uint64_t startOffset = mTransfer.GetStartOffset();
        const uint64_t maxOffset   = static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max());
        if (startOffset > maxOffset || seekOffset > maxOffset - startOffset)
        {
            ChipLogError(BDX, "Seek offset too large");
            TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kLengthTooLarge);
            return;
        }
        otaFile.seekg(static_cast<std::streamoff>(startOffset + seekOffset));
        otaFile.read(reinterpret_cast<char *>(blockBuf->Start()), bytesToRead);
        if (!(otaFile.good() || otaFile.eof()))
        {
            ChipLogError(BDX, "OTA file read failed");
            TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kFileDesignatorUnknown);
            return;
        }

        blockData.Data   = blockBuf->Start();
        blockData.Length = static_cast<size_t>(otaFile.gcount());
        blockData.IsEof  = (blockData.Length < blockSize) ||
            (seekOffset + static_cast<uint64_t>(blockData.Length) == mTransfer.GetTransferLength() || (otaFile.peek() == EOF));
        // Counted from the start offset of the transfer, not from the start of the file, and limited to 32 bits like before.
        mNumBytesSent = static_cast<uint32_t>(seekOffset + blockData.Length);
        otaFile.close();

        err = mTransfer.PrepareBlock(blockData);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(BDX, "PrepareBlock failed: %" CHIP_ERROR_FORMAT, err.Format());
            TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kUnknown);
        }
        break;
    }
    case TransferSession::OutputEventType::kAckReceived:
        break;
    case TransferSession::OutputEventType::kAckEOFReceived:
        ChipLogDetail(BDX, "Transfer completed, got AckEOF");
        Reset();
        break;
    case TransferSession::OutputEventType::kStatusReceived:
        ChipLogError(BDX, "Got StatusReport %x", static_cast<uint16_t>(event.statusData.statusCode));
        // The requestor ends a transfer with kBadMessageContents when the data does not start at the requested offset, and
        // restarts from 0.
        if (event.statusData.statusCode == StatusCode::kBadMessageContents)
        {
            ResetAndWaitForRestart();
        }
        else
        {
            Reset();
        }
        break;
    case TransferSession::OutputEventType::kInternalError:
        ChipLogError(BDX, "InternalError");
        Reset();
        break;
    case TransferSession::OutputEventType::kTransferTimeout:
        ChipLogError(BDX, "Transfer timed out");
        Reset();
        break;
    case TransferSession::OutputEventType::kAcceptReceived:
    case TransferSession::OutputEventType::kBlockReceived:
    default:
        // TransferSession should prevent this case from happening.
        ChipLogError(BDX, "Unsupported event type");
    }
}

/* Reset() calls bdx::TransferSession::Reset() which sets the output event type to
 * TransferSession::OutputEventType::kNone. So, bdx::TransferFacilitator::PollForOutput()
 * will call HandleTransferSessionOutput() with event TransferSession::OutputEventType::kNone.
 * Since we are ignoring kNone events so, it is okay HandleTransferSessionOutput() being called with event kNone
 */
void BdxOtaSender::Reset()
{
    mFabricIndex.ClearValue();
    mNodeId.ClearValue();
    ResetTransfer();
    if (mExchangeCtx != nullptr)
    {
        mExchangeCtx->Close();
        mExchangeCtx = nullptr;
    }

    mInitialized                     = false;
    mWaitingForRestart               = false;
    mWaitForRestartAfterStatusReport = false;
    mNumBytesSent                    = 0;
    memset(mFileDesignator, 0, chip::bdx::kMaxFileDesignatorLen);
}

void BdxOtaSender::ResetAndWaitForRestart()
{
    const chip::Optional<chip::FabricIndex> fabricIndex = mFabricIndex;
    const chip::Optional<chip::NodeId> nodeId           = mNodeId;
    const TransferParams params                         = mParams;

    Reset();

    // A requestor that cannot continue a partial image, or that found the data not starting at its offset, downloads again from 0
    // on a new exchange without a new QueryImage. Wait for it alone: OnMessageReceived() still serves only this node.
    VerifyOrReturn(params.layer != nullptr && fabricIndex.HasValue() && nodeId.HasValue());
    VerifyOrReturn(PrepareForTransfer(params.layer, params.role, params.controlOpts, params.maxBlockSize, params.timeout,
                                      params.pollFreq) == CHIP_NO_ERROR);
    mFabricIndex       = fabricIndex;
    mNodeId            = nodeId;
    mInitialized       = true;
    mWaitingForRestart = true;
}

void BdxOtaSender::AbortTransfer()
{
    if (mInitialized)
    {
        TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kUnknown);
        PollForOutput();
    }
}
