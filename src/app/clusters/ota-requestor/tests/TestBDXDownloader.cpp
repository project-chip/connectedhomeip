/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <app/clusters/ota-requestor/BDXDownloader.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/Span.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/OTAImageProcessor.h>
#include <protocols/Protocols.h>
#include <protocols/bdx/BdxMessages.h>
#include <protocols/bdx/BdxTransferSession.h>
#include <protocols/secure_channel/Constants.h>
#include <pw_unit_test/framework.h>

#include <optional>
#include <utility>
#include <vector>

using namespace chip;
using namespace chip::bdx;
using chip::app::Clusters::OtaSoftwareUpdateRequestor::OTAChangeReasonEnum;
using chip::app::DataModel::Nullable;

namespace chip {
// Defined in BDXDownloader.cpp, used here to inspect the stall watchdog timer.
void TransferTimeoutCheckHandler(System::Layer * systemLayer, void * appState);
} // namespace chip

namespace {

constexpr uint16_t kMaxBlockSize                  = 64;
constexpr System::Clock::Timeout kTransferTimeout = System::Clock::Seconds16(30);
constexpr System::Clock::Timestamp kNoAdvanceTime = System::Clock::kZero;
constexpr char kFileDesignator[]                  = "test.ota";
constexpr uint8_t kSampleBlockData[]              = { 0x01, 0x02, 0x03, 0x04 };
constexpr Protocols::Id kBdxProtocolId            = Protocols::BDX::Id;
constexpr Protocols::Id kSecureChannelProtocolId  = Protocols::SecureChannel::Id;
constexpr uint8_t kStatusReportMsgType            = static_cast<uint8_t>(Protocols::SecureChannel::MsgType::StatusReport);
constexpr uint8_t kBlockAckEofMsgType             = static_cast<uint8_t>(MessageType::BlockAckEOF);
constexpr uint8_t kBlockQueryMsgType              = static_cast<uint8_t>(MessageType::BlockQuery);
constexpr uint8_t kReceiveInitMsgType             = static_cast<uint8_t>(MessageType::ReceiveInit);

struct RecordedMessage
{
    TransferSession::MessageTypeData typeData;
    System::PacketBufferHandle payload;
};

class RecordingMessagingDelegate : public BDXDownloader::MessagingDelegate
{
public:
    CHIP_ERROR SendMessage(const TransferSession::OutputEvent & msgEvent) override
    {
        ReturnErrorOnFailure(sendResult);
        RecordedMessage msg;
        msg.typeData = msgEvent.msgTypeData;
        if (!msgEvent.MsgData.IsNull())
        {
            msg.payload = msgEvent.MsgData.CloneData();
            VerifyOrReturnError(!msg.payload.IsNull(), CHIP_ERROR_NO_MEMORY);
        }
        messages.push_back(std::move(msg));
        return CHIP_NO_ERROR;
    }

    size_t CountMessageType(Protocols::Id protocolId, uint8_t msgType) const
    {
        size_t count = 0;
        for (const auto & msg : messages)
        {
            if (msg.typeData.ProtocolId == protocolId && msg.typeData.MessageType == msgType)
            {
                count++;
            }
        }
        return count;
    }

    bool HasMessageType(Protocols::Id protocolId, uint8_t msgType) const { return CountMessageType(protocolId, msgType) > 0; }

    CHIP_ERROR sendResult = CHIP_NO_ERROR;
    std::vector<RecordedMessage> messages;
};

class RecordingStateDelegate : public BDXDownloader::StateDelegate
{
public:
    struct Transition
    {
        OTADownloader::State state;
        OTAChangeReasonEnum reason;
    };

    void OnDownloadStateChanged(OTADownloader::State state, OTAChangeReasonEnum reason) override
    {
        transitions.push_back({ state, reason });
    }

    void OnUpdateProgressChanged(Nullable<uint8_t> percent) override { progressUpdates.push_back(percent); }

    std::vector<Transition> transitions;
    std::vector<Nullable<uint8_t>> progressUpdates;
};

class StubOTAImageProcessor : public OTAImageProcessorInterface
{
public:
    CHIP_ERROR PrepareDownload() override
    {
        prepareCount++;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR Finalize() override
    {
        finalizeCount++;
        if (downloader != nullptr && syncOnFinalizedStatus.has_value())
        {
            syncOnFinalizedResult = downloader->OnFinalized(*syncOnFinalizedStatus);
        }
        return finalizeResult;
    }

    bool IsFinalizeAsync() const override { return asyncFinalize; }

    CHIP_ERROR Apply() override { return CHIP_NO_ERROR; }

    CHIP_ERROR Abort() override
    {
        abortCount++;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR ProcessBlock(ByteSpan & block) override
    {
        processBlockCount++;
        if (updateProgressInProcessBlock)
        {
            mParams.downloadedBytes += block.size();
        }
        return CHIP_NO_ERROR;
    }

    bool IsFirstImageRun() override { return false; }

    CHIP_ERROR ConfirmCurrentImage() override { return CHIP_NO_ERROR; }

    void SetProgress(uint64_t downloaded, uint64_t total)
    {
        mParams.downloadedBytes = downloaded;
        mParams.totalFileBytes  = total;
    }

    OTADownloader * downloader        = nullptr;
    bool asyncFinalize                = false;
    bool updateProgressInProcessBlock = true;
    CHIP_ERROR finalizeResult         = CHIP_NO_ERROR;
    std::optional<CHIP_ERROR> syncOnFinalizedStatus;
    CHIP_ERROR syncOnFinalizedResult = CHIP_NO_ERROR;
    int prepareCount                 = 0;
    int processBlockCount            = 0;
    int finalizeCount                = 0;
    int abortCount                   = 0;
};

class TestBDXDownloader : public ::testing::Test
{
public:
    static void SetUpTestSuite()
    {
        ASSERT_SUCCESS(Platform::MemoryInit());
        ASSERT_SUCCESS(DeviceLayer::PlatformMgr().InitChipStack());
    }

    static void TearDownTestSuite()
    {
        DeviceLayer::PlatformMgr().Shutdown();
        Platform::MemoryShutdown();
    }

protected:
    void SetUp() override
    {
        mDownloader.SetMessageDelegate(&mMsgDelegate);
        mDownloader.SetStateDelegate(&mStateDelegate);
        mDownloader.SetImageProcessorDelegate(&mImageProcessor);
        mImageProcessor.downloader = &mDownloader;
    }

    void TearDown() override
    {
        if (mDownloader.GetState() == OTADownloader::State::kInProgress ||
            mDownloader.GetState() == OTADownloader::State::kPreparing)
        {
            mDownloader.OnDownloadTimeout();
        }
    }

    void DeliverToSender(const RecordedMessage & msg)
    {
        PayloadHeader header;
        header.SetMessageType(msg.typeData.ProtocolId, msg.typeData.MessageType);
        System::PacketBufferHandle buf = msg.payload.CloneData();
        ASSERT_FALSE(buf.IsNull());
        ASSERT_SUCCESS(mSender.HandleMessageReceived(header, std::move(buf), kNoAdvanceTime));
    }

    void DeliverToDownloader(const TransferSession::OutputEvent & outEvent)
    {
        PayloadHeader header;
        header.SetMessageType(outEvent.msgTypeData.ProtocolId, outEvent.msgTypeData.MessageType);
        System::PacketBufferHandle buf = outEvent.MsgData.CloneData();
        ASSERT_FALSE(buf.IsNull());
        mDownloader.OnMessageReceived(header, std::move(buf));
    }

    // Drives ReceiveInit -> ReceiveAccept -> first BlockQuery (sender receives kQueryReceived).
    void DriveTransferToFirstBlockQuery()
    {
        ASSERT_SUCCESS(
            mSender.WaitForTransfer(TransferRole::kSender, TransferControlFlags::kReceiverDrive, kMaxBlockSize, kTransferTimeout));

        TransferSession::TransferInitData initData;
        initData.TransferCtlFlags = TransferControlFlags::kReceiverDrive;
        initData.MaxBlockSize     = kMaxBlockSize;
        initData.FileDesLength    = static_cast<uint16_t>(sizeof(kFileDesignator) - 1);
        initData.FileDesignator   = reinterpret_cast<const uint8_t *>(kFileDesignator);

        ASSERT_SUCCESS(mDownloader.SetBDXParams(initData, kTransferTimeout));
        ASSERT_SUCCESS(mDownloader.BeginPrepareDownload());
        ASSERT_EQ(mImageProcessor.prepareCount, 1);
        ASSERT_SUCCESS(mDownloader.OnPreparedForDownload(CHIP_NO_ERROR));
        ASSERT_EQ(mDownloader.GetState(), OTADownloader::State::kInProgress);

        // Deliver ReceiveInit to sender and reply with ReceiveAccept.
        ASSERT_EQ(mMsgDelegate.messages.size(), 1u);
        ASSERT_TRUE(mMsgDelegate.HasMessageType(kBdxProtocolId, kReceiveInitMsgType));
        DeliverToSender(mMsgDelegate.messages.back());

        TransferSession::OutputEvent senderEvent;
        mSender.PollOutput(senderEvent, kNoAdvanceTime);
        ASSERT_EQ(senderEvent.EventType, TransferSession::OutputEventType::kInitReceived);

        TransferSession::TransferAcceptData acceptData;
        acceptData.ControlMode  = TransferControlFlags::kReceiverDrive;
        acceptData.MaxBlockSize = kMaxBlockSize;
        ASSERT_SUCCESS(mSender.AcceptTransfer(acceptData));

        mSender.PollOutput(senderEvent, kNoAdvanceTime);
        ASSERT_EQ(senderEvent.EventType, TransferSession::OutputEventType::kMsgToSend);
        DeliverToDownloader(senderEvent);

        // Deliver first BlockQuery to sender.
        ASSERT_EQ(mMsgDelegate.messages.size(), 2u);
        ASSERT_EQ(mMsgDelegate.messages.back().typeData.ProtocolId, kBdxProtocolId);
        ASSERT_EQ(mMsgDelegate.messages.back().typeData.MessageType, kBlockQueryMsgType);
        DeliverToSender(mMsgDelegate.messages.back());

        mSender.PollOutput(senderEvent, kNoAdvanceTime);
        ASSERT_EQ(senderEvent.EventType, TransferSession::OutputEventType::kQueryReceived);
    }

    // Answers the last BlockQuery with a Block, or with a BlockEOF if isEof is true.
    void DeliverBlockToDownloader(bool isEof)
    {
        TransferSession::BlockData blockData;
        blockData.Data   = kSampleBlockData;
        blockData.Length = sizeof(kSampleBlockData);
        blockData.IsEof  = isEof;
        ASSERT_SUCCESS(mSender.PrepareBlock(blockData));

        TransferSession::OutputEvent senderEvent;
        mSender.PollOutput(senderEvent, kNoAdvanceTime);
        ASSERT_EQ(senderEvent.EventType, TransferSession::OutputEventType::kMsgToSend);
        DeliverToDownloader(senderEvent);
    }

    // Drives ReceiveInit -> ReceiveAccept -> BlockQuery -> BlockEOF.
    void DriveTransferToBlockEof()
    {
        DriveTransferToFirstBlockQuery();
        DeliverBlockToDownloader(/* isEof = */ true);
    }

    BDXDownloader mDownloader;
    TransferSession mSender;
    RecordingMessagingDelegate mMsgDelegate;
    RecordingStateDelegate mStateDelegate;
    StubOTAImageProcessor mImageProcessor;
};

TEST_F(TestBDXDownloader, SyncFinalizeCompletesImmediatelyOnBlockEof)
{
    mImageProcessor.asyncFinalize = false;
    DriveTransferToBlockEof();

    EXPECT_EQ(mImageProcessor.processBlockCount, 1);
    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mImageProcessor.abortCount, 0);
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kComplete);
    ASSERT_FALSE(mStateDelegate.transitions.empty());
    EXPECT_EQ(mStateDelegate.transitions.back().state, OTADownloader::State::kComplete);
    EXPECT_EQ(mStateDelegate.transitions.back().reason, OTAChangeReasonEnum::kSuccess);
}

TEST_F(TestBDXDownloader, SyncFinalizeErrorAbortsWithoutSendingBlockAckEof)
{
    mImageProcessor.asyncFinalize  = false;
    mImageProcessor.finalizeResult = CHIP_ERROR_WRITE_FAILED;
    DriveTransferToBlockEof();

    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mImageProcessor.abortCount, 1);
    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kSecureChannelProtocolId, kStatusReportMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);
    ASSERT_FALSE(mStateDelegate.transitions.empty());
    EXPECT_EQ(mStateDelegate.transitions.back().state, OTADownloader::State::kIdle);
    EXPECT_EQ(mStateDelegate.transitions.back().reason, OTAChangeReasonEnum::kFailure);
}

TEST_F(TestBDXDownloader, AsyncFinalizeDefersBlockAckEofAndCompletionUntilOnFinalized)
{
    mImageProcessor.asyncFinalize                = true;
    mImageProcessor.updateProgressInProcessBlock = false;
    mImageProcessor.SetProgress(0, sizeof(kSampleBlockData));

    DriveTransferToBlockEof();

    EXPECT_EQ(mImageProcessor.processBlockCount, 1);
    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mImageProcessor.abortCount, 0);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kInProgress);
    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));

    // FetchNextData and SkipData called from an async EOF block handler must be no-ops while awaiting OnFinalized.
    const size_t msgCountBefore = mMsgDelegate.messages.size();
    EXPECT_SUCCESS(mDownloader.FetchNextData());
    EXPECT_SUCCESS(mDownloader.SkipData(16));
    EXPECT_EQ(mMsgDelegate.messages.size(), msgCountBefore);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kInProgress);

    // Simulate async ProcessBlock(EOF) + Finalize completing and updating downloaded bytes.
    mImageProcessor.SetProgress(sizeof(kSampleBlockData), sizeof(kSampleBlockData));
    ASSERT_SUCCESS(mDownloader.OnFinalized(CHIP_NO_ERROR));

    EXPECT_TRUE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kComplete);
    ASSERT_FALSE(mStateDelegate.transitions.empty());
    EXPECT_EQ(mStateDelegate.transitions.back().state, OTADownloader::State::kComplete);
    EXPECT_EQ(mStateDelegate.transitions.back().reason, OTAChangeReasonEnum::kSuccess);
    ASSERT_FALSE(mStateDelegate.progressUpdates.empty());
    EXPECT_EQ(mStateDelegate.progressUpdates.back(), Nullable<uint8_t>(100));

    // Duplicate OnFinalized is rejected.
    EXPECT_EQ(mDownloader.OnFinalized(CHIP_NO_ERROR), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBDXDownloader, AsyncFinalizeErrorSendsStatusReportAndAborts)
{
    mImageProcessor.asyncFinalize = true;
    DriveTransferToBlockEof();

    ASSERT_EQ(mDownloader.GetState(), OTADownloader::State::kInProgress);
    ASSERT_SUCCESS(mDownloader.OnFinalized(CHIP_ERROR_WRITE_FAILED));

    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kSecureChannelProtocolId, kStatusReportMsgType));
    EXPECT_EQ(mImageProcessor.abortCount, 1);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);
    ASSERT_FALSE(mStateDelegate.transitions.empty());
    EXPECT_EQ(mStateDelegate.transitions.back().state, OTADownloader::State::kIdle);
    EXPECT_EQ(mStateDelegate.transitions.back().reason, OTAChangeReasonEnum::kFailure);
}

TEST_F(TestBDXDownloader, AsyncFinalizeErrorCleansUpWhenStatusReportSendFails)
{
    mImageProcessor.asyncFinalize = true;
    DriveTransferToBlockEof();

    mMsgDelegate.sendResult = CHIP_ERROR_SENDING_BLOCKED;
    ASSERT_SUCCESS(mDownloader.OnFinalized(CHIP_ERROR_WRITE_FAILED));

    EXPECT_FALSE(mMsgDelegate.HasMessageType(kSecureChannelProtocolId, kStatusReportMsgType));
    EXPECT_EQ(mImageProcessor.abortCount, 1);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);
    ASSERT_FALSE(mStateDelegate.transitions.empty());
    EXPECT_EQ(mStateDelegate.transitions.back().state, OTADownloader::State::kIdle);
    EXPECT_EQ(mStateDelegate.transitions.back().reason, OTAChangeReasonEnum::kFailure);
}

TEST_F(TestBDXDownloader, EndDownloadDuringAsyncFinalizeAbortsAndRejectsStaleOnFinalized)
{
    mImageProcessor.asyncFinalize = true;
    DriveTransferToBlockEof();

    // Simulate async ProcessBlock(EOF) encountering a write failure before HandleFinalize runs.
    mDownloader.EndDownload(CHIP_ERROR_WRITE_FAILED);

    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kSecureChannelProtocolId, kStatusReportMsgType));
    EXPECT_GE(mImageProcessor.abortCount, 1);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);

    // Late HandleFinalize callback must be ignored.
    EXPECT_EQ(mDownloader.OnFinalized(CHIP_NO_ERROR), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);
}

TEST_F(TestBDXDownloader, AsyncFinalizeStartupErrorAbortsCleanly)
{
    mImageProcessor.asyncFinalize  = true;
    mImageProcessor.finalizeResult = CHIP_ERROR_NO_MEMORY;
    DriveTransferToBlockEof();

    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mImageProcessor.abortCount, 1);
    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kSecureChannelProtocolId, kStatusReportMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);
    ASSERT_FALSE(mStateDelegate.transitions.empty());
    EXPECT_EQ(mStateDelegate.transitions.back().state, OTADownloader::State::kIdle);
    EXPECT_EQ(mStateDelegate.transitions.back().reason, OTAChangeReasonEnum::kFailure);
    EXPECT_EQ(mDownloader.OnFinalized(CHIP_NO_ERROR), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBDXDownloader, AsyncFinalizeHandlesEmptyBlockEofAfterDataBlock)
{
    mImageProcessor.asyncFinalize = true;
    DriveTransferToFirstBlockQuery();

    TransferSession::BlockData firstBlock;
    firstBlock.Data   = kSampleBlockData;
    firstBlock.Length = sizeof(kSampleBlockData);
    firstBlock.IsEof  = false;
    ASSERT_SUCCESS(mSender.PrepareBlock(firstBlock));

    TransferSession::OutputEvent senderEvent;
    mSender.PollOutput(senderEvent, kNoAdvanceTime);
    DeliverToDownloader(senderEvent);

    ASSERT_EQ(mImageProcessor.processBlockCount, 1);
    ASSERT_EQ(mImageProcessor.finalizeCount, 0);

    // Request next block -> sender replies with 0-byte BlockEOF (e.g. after skip past end).
    ASSERT_SUCCESS(mDownloader.FetchNextData());
    DeliverToSender(mMsgDelegate.messages.back());
    mSender.PollOutput(senderEvent, kNoAdvanceTime);
    ASSERT_EQ(senderEvent.EventType, TransferSession::OutputEventType::kQueryReceived);

    TransferSession::BlockData emptyEof;
    emptyEof.Data   = nullptr;
    emptyEof.Length = 0;
    emptyEof.IsEof  = true;
    ASSERT_SUCCESS(mSender.PrepareBlock(emptyEof));
    mSender.PollOutput(senderEvent, kNoAdvanceTime);
    DeliverToDownloader(senderEvent);

    EXPECT_EQ(mImageProcessor.processBlockCount, 2);
    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kInProgress);
    EXPECT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));

    // FetchNextData from async ProcessBlock(emptyEof) is a no-op; OnFinalized completes the transfer.
    EXPECT_SUCCESS(mDownloader.FetchNextData());
    ASSERT_SUCCESS(mDownloader.OnFinalized(CHIP_NO_ERROR));
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kComplete);
}

TEST_F(TestBDXDownloader, AsyncFinalizeWithSyncOnFinalizedSuccessSendsSingleBlockAckEof)
{
    mImageProcessor.asyncFinalize         = true;
    mImageProcessor.syncOnFinalizedStatus = CHIP_NO_ERROR;
    DriveTransferToBlockEof();

    EXPECT_SUCCESS(mImageProcessor.syncOnFinalizedResult);
    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mImageProcessor.abortCount, 0);
    EXPECT_EQ(mMsgDelegate.CountMessageType(kBdxProtocolId, kBlockAckEofMsgType), 1u);
    EXPECT_EQ(mMsgDelegate.CountMessageType(kSecureChannelProtocolId, kStatusReportMsgType), 0u);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kComplete);
    ASSERT_EQ(mStateDelegate.transitions.size(), 3u);
    EXPECT_EQ(mStateDelegate.transitions[0].state, OTADownloader::State::kPreparing);
    EXPECT_EQ(mStateDelegate.transitions[1].state, OTADownloader::State::kInProgress);
    EXPECT_EQ(mStateDelegate.transitions[2].state, OTADownloader::State::kComplete);
    EXPECT_EQ(mStateDelegate.transitions[2].reason, OTAChangeReasonEnum::kSuccess);
    EXPECT_EQ(mDownloader.OnFinalized(CHIP_NO_ERROR), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBDXDownloader, AsyncFinalizeWithSyncOnFinalizedErrorSendsSingleStatusReport)
{
    mImageProcessor.asyncFinalize         = true;
    mImageProcessor.syncOnFinalizedStatus = CHIP_ERROR_WRITE_FAILED;
    DriveTransferToBlockEof();

    EXPECT_SUCCESS(mImageProcessor.syncOnFinalizedResult);
    EXPECT_EQ(mImageProcessor.finalizeCount, 1);
    EXPECT_EQ(mImageProcessor.abortCount, 1);
    EXPECT_EQ(mMsgDelegate.CountMessageType(kBdxProtocolId, kBlockAckEofMsgType), 0u);
    EXPECT_EQ(mMsgDelegate.CountMessageType(kSecureChannelProtocolId, kStatusReportMsgType), 1u);
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kIdle);
    ASSERT_EQ(mStateDelegate.transitions.size(), 3u);
    EXPECT_EQ(mStateDelegate.transitions[0].state, OTADownloader::State::kPreparing);
    EXPECT_EQ(mStateDelegate.transitions[1].state, OTADownloader::State::kInProgress);
    EXPECT_EQ(mStateDelegate.transitions[2].state, OTADownloader::State::kIdle);
    EXPECT_EQ(mStateDelegate.transitions[2].reason, OTAChangeReasonEnum::kFailure);
    EXPECT_EQ(mDownloader.OnFinalized(CHIP_NO_ERROR), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBDXDownloader, StallWatchdogStartsOnlyWhenTransferBegins)
{
    TransferSession::TransferInitData initData;
    initData.TransferCtlFlags = TransferControlFlags::kReceiverDrive;
    initData.MaxBlockSize     = kMaxBlockSize;
    initData.FileDesLength    = static_cast<uint16_t>(sizeof(kFileDesignator) - 1);
    initData.FileDesignator   = reinterpret_cast<const uint8_t *>(kFileDesignator);

    ASSERT_SUCCESS(mDownloader.SetBDXParams(initData, kTransferTimeout));
    ASSERT_SUCCESS(mDownloader.BeginPrepareDownload());
    ASSERT_EQ(mDownloader.GetState(), OTADownloader::State::kPreparing);

    // The preparation duration must not consume the transfer timeout.
    EXPECT_FALSE(DeviceLayer::SystemLayer().IsTimerActive(TransferTimeoutCheckHandler, &mDownloader));

    ASSERT_SUCCESS(mDownloader.OnPreparedForDownload(CHIP_NO_ERROR));
    ASSERT_EQ(mDownloader.GetState(), OTADownloader::State::kInProgress);
    EXPECT_TRUE(DeviceLayer::SystemLayer().IsTimerActive(TransferTimeoutCheckHandler, &mDownloader));

    mDownloader.OnDownloadTimeout();
    EXPECT_FALSE(DeviceLayer::SystemLayer().IsTimerActive(TransferTimeoutCheckHandler, &mDownloader));
}

TEST_F(TestBDXDownloader, StalledTransferIsDetectedAsTimedOut)
{
    DriveTransferToFirstBlockQuery();

    // The first check may account for the block query as progress, the next one has none.
    TEMPORARY_RETURN_IGNORED mDownloader.HasTransferTimedOut();
    EXPECT_TRUE(mDownloader.HasTransferTimedOut());
}

TEST_F(TestBDXDownloader, BlockReceivedAfterProgressCheckCountsAsProgress)
{
    DriveTransferToFirstBlockQuery();
    EXPECT_FALSE(mDownloader.HasTransferTimedOut());

    // The block arrives after the check that accounted for its query, and the image processor has not requested the next block
    // by the following check.
    DeliverBlockToDownloader(/* isEof = */ false);
    ASSERT_EQ(mImageProcessor.processBlockCount, 1);
    EXPECT_FALSE(mDownloader.HasTransferTimedOut());

    // No block query follows the block.
    EXPECT_TRUE(mDownloader.HasTransferTimedOut());
}

TEST_F(TestBDXDownloader, TransferDoesNotTimeOutWhileWaitingForAsyncFinalize)
{
    mImageProcessor.asyncFinalize = true;
    DriveTransferToBlockEof();
    ASSERT_EQ(mImageProcessor.finalizeCount, 1);
    ASSERT_FALSE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));

    // No BDX progress is expected until OnFinalized() is called, however long the finalization takes.
    EXPECT_FALSE(mDownloader.HasTransferTimedOut());
    EXPECT_FALSE(mDownloader.HasTransferTimedOut());
    EXPECT_FALSE(mDownloader.HasTransferTimedOut());

    ASSERT_SUCCESS(mDownloader.OnFinalized(CHIP_NO_ERROR));
    EXPECT_TRUE(mMsgDelegate.HasMessageType(kBdxProtocolId, kBlockAckEofMsgType));
    EXPECT_EQ(mDownloader.GetState(), OTADownloader::State::kComplete);
}

} // namespace
