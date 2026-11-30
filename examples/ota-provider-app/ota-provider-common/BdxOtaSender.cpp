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

namespace {

static uint16_t CalculateNegotiatedBlockSize(uint16_t requestorSize, uint16_t providerMaxSize, bool allowsLargePayload)
{
    // OTA Spec constants
    constexpr uint16_t kMaxBlockSizeLargePayload = 8192;
    constexpr uint16_t kMaxBlockSizeStandard     = 1024;
    constexpr uint16_t kPowerOfTwoThreshold      = 128;

    // 1. Set the maximum allowed size based on the OTA Spec for the transport type.
    // Transports allowing large payloads (e.g., TCP) support up to 8192 bytes.
    // Non-TCP transports support up to 1024 bytes.
    const uint16_t specMaxSize = allowsLargePayload ? kMaxBlockSizeLargePayload : kMaxBlockSizeStandard;

    // 2. Cap the Requestor's proposed size to the Spec's maximum allowed size.
    const uint16_t validRequestorSize = std::min(requestorSize, specMaxSize);

    // 3. Choose the smaller value between the valid Requestor size and the Provider's max supported size.
    uint16_t negotiatedSize = std::min(validRequestorSize, providerMaxSize);

    // 4. Spec: If the negotiated size is larger than 128 bytes, it SHALL be a power of two.
    if (negotiatedSize > kPowerOfTwoThreshold)
    {
        uint16_t powerOf2 = 1;
        while ((powerOf2 << 1) <= negotiatedSize)
        {
            powerOf2 <<= 1;
        }
        negotiatedSize = powerOf2;
    }
    // Spec: For values between 16 and 128, the exact requested value SHALL be used (bypasses the loop above).

    return negotiatedSize;
}

} // namespace

BdxOtaSender::BdxOtaSender()
{
    memset(mFileDesignator, 0, chip::bdx::kMaxFileDesignatorLen);
}

CHIP_ERROR BdxOtaSender::InitializeTransfer(chip::FabricIndex fabricIndex, chip::NodeId nodeId)
{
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
    mFabricIndex.SetValue(fabricIndex);
    mNodeId.SetValue(nodeId);
    mInitialized = true;
    return CHIP_NO_ERROR;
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

    // Serve only the requester the transfer was armed for by its QueryImage. The exchange already
    // driving the transfer passes this by construction, so it is never rejected here.
    VerifyOrReturnError(session->GetFabricIndex() == mFabricIndex.Value() && session->GetPeer().GetNodeId() == mNodeId.Value(),
                        CHIP_ERROR_INVALID_DESTINATION_NODE_ID);

    return chip::bdx::TransferFacilitator::OnMessageReceived(ec, payloadHeader, std::move(payload));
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
        // Check if the current session allows large payloads (e.g., TCP transport)
        bool allowsLargePayload = false;
        if (mExchangeCtx != nullptr && mExchangeCtx->HasSessionHandle())
        {
            allowsLargePayload = mExchangeCtx->GetSessionHandle()->AllowsLargePayload();
        }

        uint16_t requestorProposedBlockSize = mTransfer.GetTransferBlockSize();
        uint16_t providerMaxBlockSize       = GetMaxBlockSize();

        // Calculate the final negotiated block size using the helper function
        uint16_t negotiatedBlockSize =
            CalculateNegotiatedBlockSize(requestorProposedBlockSize, providerMaxBlockSize, allowsLargePayload);

        // TransferSession will automatically reject a transfer if there are no
        // common supported control modes. It will also default to the smaller
        // block size.
        TransferSession::TransferAcceptData acceptData;
        acceptData.ControlMode  = TransferControlFlags::kReceiverDrive; // OTA must use receiver drive
        acceptData.MaxBlockSize = negotiatedBlockSize;                  // Apply the negotiated block size
        acceptData.StartOffset  = mTransfer.GetStartOffset();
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

        if (seekOffset > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()))
        {
            ChipLogError(BDX, "Seek offset too large");
            TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kLengthTooLarge);
            return;
        }
        otaFile.seekg(static_cast<std::streamoff>(seekOffset));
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
        Reset();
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

    mInitialized  = false;
    mNumBytesSent = 0;
    memset(mFileDesignator, 0, chip::bdx::kMaxFileDesignatorLen);
}

void BdxOtaSender::AbortTransfer()
{
    if (mInitialized)
    {
        TEMPORARY_RETURN_IGNORED mTransfer.AbortTransfer(StatusCode::kUnknown);
        PollForOutput();
    }
}
