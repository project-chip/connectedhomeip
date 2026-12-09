/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
 *    All rights reserved.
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

#include "BDXDownloader.h"

#include <app/data-model/Nullable.h>
#include <lib/core/CHIPError.h>
#include <lib/support/BufferReader.h>
#include <lib/support/BytesToHex.h>
#include <lib/support/CodeUtils.h>
#include <platform/CHIPDeviceLayer.h>
#include <protocols/bdx/BdxMessages.h>
#include <protocols/secure_channel/Constants.h>
#include <system/SystemClock.h> /* TODO:(#12520) remove */
#include <system/SystemPacketBuffer.h>
#include <transport/raw/MessageHeader.h>

using chip::OTADownloader;
using chip::app::Clusters::OtaSoftwareUpdateRequestor::OTAChangeReasonEnum;
using chip::app::DataModel::Nullable;
using chip::bdx::TransferSession;

namespace chip {

namespace {

bdx::StatusCode ErrorToBdxStatusCode(CHIP_ERROR reason)
{
    if (reason == CHIP_ERROR_INVALID_FILE_IDENTIFIER)
    {
        return bdx::StatusCode::kBadMessageContents;
    }
    if (reason == CHIP_ERROR_WRITE_FAILED)
    {
        return bdx::StatusCode::kTransferFailedUnknownError;
    }
    return bdx::StatusCode::kUnknown;
}

} // namespace

void TransferTimeoutCheckHandler(System::Layer * systemLayer, void * appState)
{
    VerifyOrReturn(appState != nullptr);
    BDXDownloader * bdxDownloader = static_cast<BDXDownloader *>(appState);

    if (bdxDownloader->HasTransferTimedOut())
    {
        // End download if transfer timeout has been detected
        bdxDownloader->OnDownloadTimeout();
    }
    else
    {
        // Else restart the timer
        TEMPORARY_RETURN_IGNORED systemLayer->StartTimer(bdxDownloader->GetTimeout(), TransferTimeoutCheckHandler, appState);
    }
}

System::Clock::Timeout BDXDownloader::GetTimeout()
{
    return mTimeout;
}

void BDXDownloader::Reset()
{
    mPrevBlockCounter = 0;
    mFinalizeState    = FinalizeState::kNone;
    DeviceLayer::SystemLayer().CancelTimer(TransferTimeoutCheckHandler, this);
}

bool BDXDownloader::HasTransferTimedOut()
{
    // While the image processor finalizes the image asynchronously, there is no BDX traffic by design, and the finalization
    // duration is not bounded by the transfer timeout.
    if (mFinalizeState != FinalizeState::kNone)
    {
        return false;
    }

    uint32_t curBlockCounter = mBdxTransfer.GetNextQueryNum();

    if (curBlockCounter > mPrevBlockCounter)
    {
        mPrevBlockCounter = curBlockCounter;
        return false;
    }

    ChipLogError(BDX, "BDX transfer timeout");
    return true;
}

void BDXDownloader::OnMessageReceived(const chip::PayloadHeader & payloadHeader, chip::System::PacketBufferHandle msg)
{
    VerifyOrReturn(mState == State::kInProgress, ChipLogError(BDX, "Can't accept messages, no transfer in progress"));
    CHIP_ERROR err =
        mBdxTransfer.HandleMessageReceived(payloadHeader, std::move(msg), /* TODO:(#12520) */ chip::System::Clock::Seconds16(0));
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(BDX, "unable to handle message: %" CHIP_ERROR_FORMAT, err.Format());
    }

    // HandleMessageReceived() will only decode/parse the message. Need to Poll() in order to do the message handling work in
    // HandleBdxEvent().
    PollTransferSession();
}

CHIP_ERROR BDXDownloader::SetBDXParams(const chip::bdx::TransferSession::TransferInitData & bdxInitData,
                                       System::Clock::Timeout timeout)
{
    mTimeout       = timeout;
    mState         = State::kIdle;
    mFinalizeState = FinalizeState::kNone;
    mBdxTransfer.Reset();

    VerifyOrReturnError(mState == State::kIdle, CHIP_ERROR_INCORRECT_STATE);

    // Must call StartTransfer() here to store the the pointer data contained in bdxInitData in the TransferSession object.
    // Otherwise it could be freed before we can use it.
    ReturnErrorOnFailure(mBdxTransfer.StartTransfer(chip::bdx::TransferRole::kReceiver, bdxInitData,
                                                    /* TODO:(#12520) */ chip::System::Clock::Seconds16(30)));

    return CHIP_NO_ERROR;
}

CHIP_ERROR BDXDownloader::BeginPrepareDownload()
{
    VerifyOrReturnError(mState == State::kIdle, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mImageProcessor != nullptr, CHIP_ERROR_INCORRECT_STATE);

    mPrevBlockCounter = 0;

    ReturnErrorOnFailure(mImageProcessor->PrepareDownload());

    SetState(State::kPreparing, OTAChangeReasonEnum::kSuccess);

    return CHIP_NO_ERROR;
}

CHIP_ERROR BDXDownloader::OnPreparedForDownload(CHIP_ERROR status)
{
    VerifyOrReturnError(mState == State::kPreparing, CHIP_ERROR_INCORRECT_STATE);

    if (status == CHIP_NO_ERROR)
    {
        TEMPORARY_RETURN_IGNORED DeviceLayer::SystemLayer().StartTimer(mTimeout, TransferTimeoutCheckHandler, this);

        SetState(State::kInProgress, OTAChangeReasonEnum::kSuccess);

        // Must call here because StartTransfer() should have prepared a ReceiveInit message, and now we should send it.
        PollTransferSession();
    }
    else
    {
        ChipLogError(BDX, "failed to prepare download: %" CHIP_ERROR_FORMAT, status.Format());
        Reset();
        mBdxTransfer.Reset();
        SetState(State::kIdle, OTAChangeReasonEnum::kFailure);
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR BDXDownloader::OnFinalized(CHIP_ERROR status)
{
    VerifyOrReturnError(mState == State::kInProgress && mFinalizeState != FinalizeState::kNone, CHIP_ERROR_INCORRECT_STATE);
    const bool calledFromFinalize = (mFinalizeState == FinalizeState::kInFinalizeCall);
    mFinalizeState                = FinalizeState::kNone;

    if (status != CHIP_NO_ERROR)
    {
        ChipLogError(BDX, "OTA finalize failed: %" CHIP_ERROR_FORMAT, status.Format());
        if (PrepareAbortTransfer(status) && !calledFromFinalize)
        {
            PollTransferSession();
        }
        return CHIP_NO_ERROR;
    }

    if (mStateDelegate != nullptr && mImageProcessor != nullptr)
    {
        mStateDelegate->OnUpdateProgressChanged(mImageProcessor->GetPercentComplete());
    }

    ReturnErrorOnFailure(PrepareBlockAckEof());
    if (!calledFromFinalize)
    {
        PollTransferSession();
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR BDXDownloader::FetchNextData()
{
    VerifyOrReturnError(mState == State::kInProgress, CHIP_ERROR_INCORRECT_STATE);
    if (mFinalizeState != FinalizeState::kNone)
    {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(mBdxTransfer.PrepareBlockQuery());
    PollTransferSession();

    return CHIP_NO_ERROR;
}

CHIP_ERROR BDXDownloader::SkipData(uint32_t numBytes)
{
    VerifyOrReturnError(mState == State::kInProgress, CHIP_ERROR_INCORRECT_STATE);
    if (mFinalizeState != FinalizeState::kNone)
    {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(mBdxTransfer.PrepareBlockQueryWithSkip(numBytes));
    PollTransferSession();

    return CHIP_NO_ERROR;
}

void BDXDownloader::OnDownloadTimeout()
{
    Reset();

    if (mState == State::kInProgress)
    {
        ChipLogDetail(BDX, "aborting due to timeout");
        mBdxTransfer.Reset();
        if (mImageProcessor != nullptr)
        {
            TEMPORARY_RETURN_IGNORED mImageProcessor->Abort();
        }
        SetState(State::kIdle, OTAChangeReasonEnum::kTimeOut);
    }
    else
    {
        ChipLogError(BDX, "No download in progress");
    }
}

void BDXDownloader::EndDownload(CHIP_ERROR reason)
{
    Reset();

    if (mState == State::kInProgress)
    {
        bdx::StatusCode status = ErrorToBdxStatusCode(reason);

        // There is no method for a BDX receiving driver to cleanly end a transfer
        TEMPORARY_RETURN_IGNORED mBdxTransfer.AbortTransfer(status);
        if (mImageProcessor != nullptr)
        {
            TEMPORARY_RETURN_IGNORED mImageProcessor->Abort();
        }
        // Because AbortTransfer() will generate a StatusReport to send.
        PollTransferSession();

        // Now that we've sent our report, we're idle.
        SetState(State::kIdle, OTAChangeReasonEnum::kSuccess);
    }
    else
    {
        ChipLogError(BDX, "No download in progress");
    }
}

void BDXDownloader::PollTransferSession()
{
    TransferSession::OutputEvent outEvent;

    // WARNING: Is this dangerous? What happens if the loop encounters two messages that need to be sent? Does the ExchangeContext
    // allow that?
    do
    {
        mBdxTransfer.PollOutput(outEvent, /* TODO:(#12520) */ chip::System::Clock::Seconds16(0));
        CHIP_ERROR err = HandleBdxEvent(outEvent);
        VerifyOrReturn(err == CHIP_NO_ERROR, ChipLogError(BDX, "HandleBDXEvent: %" CHIP_ERROR_FORMAT, err.Format()));
    } while (outEvent.EventType != TransferSession::OutputEventType::kNone);
}

void BDXDownloader::CleanupOnError(OTAChangeReasonEnum reason)
{
    Reset();
    mBdxTransfer.Reset();
    SetState(State::kIdle, reason);
    if (mImageProcessor)
    {
        TEMPORARY_RETURN_IGNORED mImageProcessor->Abort();
    }
}

bool BDXDownloader::PrepareAbortTransfer(CHIP_ERROR status)
{
    CHIP_ERROR err = mBdxTransfer.AbortTransfer(ErrorToBdxStatusCode(status));
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(BDX, "Failed to abort BDX transfer: %" CHIP_ERROR_FORMAT, err.Format());
        CleanupOnError(OTAChangeReasonEnum::kFailure);
        return false;
    }
    return true;
}

CHIP_ERROR BDXDownloader::PrepareBlockAckEof()
{
    CHIP_ERROR err = mBdxTransfer.PrepareBlockAck();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(BDX, "Failed to prepare BlockAckEOF: %" CHIP_ERROR_FORMAT, err.Format());
        CleanupOnError(OTAChangeReasonEnum::kFailure);
        return err;
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR BDXDownloader::HandleBdxEvent(const chip::bdx::TransferSession::OutputEvent & outEvent)
{
    VerifyOrReturnError(mImageProcessor != nullptr, CHIP_ERROR_INCORRECT_STATE);

    switch (outEvent.EventType)
    {
    case TransferSession::OutputEventType::kNone:
        break;
    case TransferSession::OutputEventType::kAcceptReceived:
        ReturnErrorOnFailure(mBdxTransfer.PrepareBlockQuery());
        // TODO: need to check ReceiveAccept parameters
        break;
    case TransferSession::OutputEventType::kMsgToSend: {
        CHIP_ERROR err = (mMsgDelegate != nullptr) ? mMsgDelegate->SendMessage(outEvent) : CHIP_ERROR_INCORRECT_STATE;
        if (err != CHIP_NO_ERROR)
        {
            if (outEvent.msgTypeData.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport))
            {
                CleanupOnError(OTAChangeReasonEnum::kFailure);
            }
            return err;
        }
        if (outEvent.msgTypeData.HasMessageType(chip::bdx::MessageType::BlockAckEOF))
        {
            Reset();

            // BDX transfer is not complete until BlockAckEOF has been sent
            SetState(State::kComplete, OTAChangeReasonEnum::kSuccess);
        }
        break;
    }
    case TransferSession::OutputEventType::kBlockReceived: {
        chip::ByteSpan blockData(outEvent.blockdata.Data, outEvent.blockdata.Length);
        ReturnErrorOnFailure(mImageProcessor->ProcessBlock(blockData));
        if (mStateDelegate != nullptr)
        {
            mStateDelegate->OnUpdateProgressChanged(mImageProcessor->GetPercentComplete());
        }

        // TODO: this will cause problems if Finalize() is not guaranteed to do its work after ProcessBlock().
        if (outEvent.blockdata.IsEof)
        {
            const bool isFinalizeAsync = mImageProcessor->IsFinalizeAsync();
            if (isFinalizeAsync)
            {
                mFinalizeState = FinalizeState::kInFinalizeCall;
            }

            CHIP_ERROR err = mImageProcessor->Finalize();
            if (err != CHIP_NO_ERROR)
            {
                ChipLogError(BDX, "Failed to finalize OTA image: %" CHIP_ERROR_FORMAT, err.Format());
                // Skip if Finalize() already handled completion synchronously via OnFinalized() or EndDownload().
                if (!isFinalizeAsync || mFinalizeState == FinalizeState::kInFinalizeCall)
                {
                    mFinalizeState = FinalizeState::kNone;
                    PrepareAbortTransfer(err);
                }
                return CHIP_NO_ERROR;
            }

            if (!isFinalizeAsync)
            {
                ReturnErrorOnFailure(PrepareBlockAckEof());
            }
            else if (mFinalizeState == FinalizeState::kInFinalizeCall)
            {
                mFinalizeState = FinalizeState::kWaitingForCallback;
            }
        }

        break;
    }
    case TransferSession::OutputEventType::kStatusReceived:
        ChipLogError(BDX, "BDX StatusReport %x", static_cast<uint16_t>(outEvent.statusData.statusCode));
        CleanupOnError(OTAChangeReasonEnum::kFailure);
        break;
    case TransferSession::OutputEventType::kInternalError:
        ChipLogError(BDX, "TransferSession error");
        CleanupOnError(OTAChangeReasonEnum::kFailure);
        break;
    case TransferSession::OutputEventType::kTransferTimeout:
        ChipLogError(BDX, "Transfer timed out");
        CleanupOnError(OTAChangeReasonEnum::kTimeOut);
        break;
    case TransferSession::OutputEventType::kInitReceived:
    case TransferSession::OutputEventType::kAckReceived:
    case TransferSession::OutputEventType::kQueryReceived:
    case TransferSession::OutputEventType::kAckEOFReceived:
    default:
        ChipLogError(BDX, "Unexpected BDX event: %u", static_cast<uint16_t>(outEvent.EventType));
        break;
    }

    return CHIP_NO_ERROR;
}

void BDXDownloader::SetState(State state, OTAChangeReasonEnum reason)
{
    mState = state;

    if (mStateDelegate)
    {
        mStateDelegate->OnDownloadStateChanged(state, reason);
    }
}

} // namespace chip
