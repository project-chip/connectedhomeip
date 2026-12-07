/*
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

#include <app/clusters/thread-border-router-management-server/ThreadBorderRouterManagementDelegate.h>
#include <pw_unit_test/framework.h>

#include <clusters/ThreadBorderRouterManagement/AttributeIds.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/ThreadBorderRouterDriver.h>

#include <optional>
#include <string>
#include <vector>

using namespace chip;
using namespace chip::app::Clusters;

namespace {

using Driver      = DeviceLayer::ThreadBorderRouterDriver;
using DatasetType = Driver::DatasetType;

constexpr uint8_t kBorderAgentId[Driver::kBorderAgentIdLength] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                                                   0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
constexpr uint8_t kDataset[]                                   = { 0x0e, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2a };

class FakeLegacyDelegate : public ThreadBorderRouterManagementDelegate
{
public:
    CHIP_ERROR Init(AttributeChangeCallback * callback) override
    {
        mInitCalls++;
        mAttributeChangeCallback = callback;
        return (callback != nullptr) ? mInitResult : CHIP_NO_ERROR;
    }
    bool GetPanChangeSupported() override { return mPanChangeSupported; }
    void GetBorderRouterName(MutableCharSpan & borderRouterName) override
    {
        EXPECT_SUCCESS(CopyCharSpanToMutableCharSpan(CharSpan(mName.data(), mName.size()), borderRouterName));
    }
    CHIP_ERROR GetBorderAgentId(MutableByteSpan & borderAgentId) override
    {
        ReturnErrorOnFailure(mBorderAgentIdError);
        ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(kBorderAgentId), borderAgentId));
        borderAgentId.reduce_size(mBorderAgentIdLength);
        return CHIP_NO_ERROR;
    }
    uint16_t GetThreadVersion() override { return 5; }
    bool GetInterfaceEnabled() override { return mInterfaceEnabled; }
    CHIP_ERROR GetDataset(Thread::OperationalDataset & dataset, DatasetType type) override
    {
        mLastGetDatasetType = type;
        VerifyOrReturnError(!mReturnEmptyDataset, CHIP_NO_ERROR);
        return (type == DatasetType::kActive) ? dataset.Init(ByteSpan(kDataset)) : CHIP_ERROR_NOT_FOUND;
    }
    void SetActiveDataset(const Thread::OperationalDataset & activeDataset, uint32_t sequenceNum,
                          ActivateDatasetCallback * callback) override
    {
        mActiveDataset.assign(activeDataset.AsByteSpan().begin(), activeDataset.AsByteSpan().end());
        mActivateSequence = sequenceNum;
        mActivateCallback = callback;
        if (mCompleteActivationWith.has_value())
        {
            callback->OnActivateDatasetComplete(sequenceNum, *mCompleteActivationWith);
        }
    }
    CHIP_ERROR CommitActiveDataset() override
    {
        mCommitCalls++;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR RevertActiveDataset() override
    {
        mRevertCalls++;
        return mRevertResult;
    }
    CHIP_ERROR SetPendingDataset(const Thread::OperationalDataset & pendingDataset) override
    {
        mPendingDataset.assign(pendingDataset.AsByteSpan().begin(), pendingDataset.AsByteSpan().end());
        return mSetPendingResult;
    }

    CHIP_ERROR mInitResult                            = CHIP_NO_ERROR;
    bool mPanChangeSupported                          = true;
    bool mReturnEmptyDataset                          = false;
    std::string mName                                 = "FakeBR";
    CHIP_ERROR mBorderAgentIdError                    = CHIP_NO_ERROR;
    size_t mBorderAgentIdLength                       = Driver::kBorderAgentIdLength;
    bool mInterfaceEnabled                            = true;
    CHIP_ERROR mRevertResult                          = CHIP_NO_ERROR;
    CHIP_ERROR mSetPendingResult                      = CHIP_NO_ERROR;
    std::optional<CHIP_ERROR> mCompleteActivationWith = std::nullopt;

    int mInitCalls                                     = 0;
    AttributeChangeCallback * mAttributeChangeCallback = nullptr;
    std::optional<DatasetType> mLastGetDatasetType;
    std::vector<uint8_t> mActiveDataset;
    uint32_t mActivateSequence                  = 0;
    ActivateDatasetCallback * mActivateCallback = nullptr;
    int mCommitCalls                            = 0;
    int mRevertCalls                            = 0;
    std::vector<uint8_t> mPendingDataset;
};

class FakeListener final : public Driver::Listener
{
public:
    void OnInterfaceEnabledChanged(bool enabled) override { mInterfaceEnabled.push_back(enabled); }
    void OnBorderRouterNameChanged(CharSpan name) override { mNames.emplace_back(name.data(), name.size()); }
    void OnBorderAgentIdChanged(Driver::BorderAgentId borderAgentId) override
    {
        mBorderAgentIds.emplace_back(borderAgentId.begin(), borderAgentId.end());
    }
    void OnDatasetChanged(DatasetType type) override { mDatasetChanges.push_back(type); }

    void Clear()
    {
        mInterfaceEnabled.clear();
        mNames.clear();
        mBorderAgentIds.clear();
        mDatasetChanges.clear();
    }

    std::vector<int> mInterfaceEnabled;
    std::vector<std::string> mNames;
    std::vector<std::vector<uint8_t>> mBorderAgentIds;
    std::vector<DatasetType> mDatasetChanges;
};

struct CompletionRecorder
{
    CompletionRecorder() : mCallback(OnComplete, this) {}

    static void OnComplete(void * context, CHIP_ERROR error)
    {
        static_cast<CompletionRecorder *>(context)->mResults.push_back(error);
    }

    Driver::CompletionCallback mCallback;
    std::vector<CHIP_ERROR> mResults;
};

void DeliverPlatformEvent(uint16_t type)
{
    DeviceLayer::ChipDeviceEvent event{ .Type = type };
    ASSERT_SUCCESS(DeviceLayer::PlatformMgr().PostEvent(&event));
    ASSERT_SUCCESS(
        DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) { EXPECT_SUCCESS(DeviceLayer::PlatformMgr().StopEventLoopTask()); }));
    DeviceLayer::PlatformMgr().RunEventLoop();
}

class TestLegacyDelegateDriver : public ::testing::Test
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
    void Start() { driver.OnStartup(listener); }
    void TearDown() override { driver.OnShutdown(listener); }

    FakeLegacyDelegate delegate;
    Driver & driver = delegate.AsDriver();
    FakeListener listener;
};

TEST_F(TestLegacyDelegateDriver, StartupInitsDelegateAndPushesScalars)
{
    Start();

    EXPECT_EQ(delegate.mInitCalls, 1);
    EXPECT_NE(delegate.mAttributeChangeCallback, nullptr);
    EXPECT_EQ(listener.mNames, std::vector<std::string>{ "FakeBR" });
    ASSERT_EQ(listener.mBorderAgentIds.size(), 1u);
    EXPECT_EQ(listener.mBorderAgentIds[0], std::vector<uint8_t>(std::begin(kBorderAgentId), std::end(kBorderAgentId)));
    EXPECT_EQ(listener.mInterfaceEnabled, std::vector<int>{ true });
}

TEST_F(TestLegacyDelegateDriver, StartupPushesOnlyValuesTheDelegateHas)
{
    delegate.mName               = "";
    delegate.mBorderAgentIdError = CHIP_ERROR_INCORRECT_STATE;
    Start();

    EXPECT_TRUE(listener.mNames.empty());
    EXPECT_TRUE(listener.mBorderAgentIds.empty());
    EXPECT_EQ(listener.mInterfaceEnabled, std::vector<int>{ true });
}

TEST_F(TestLegacyDelegateDriver, BorderAgentIdOfWrongLengthIsNotPushed)
{
    delegate.mBorderAgentIdLength = 10;
    Start();

    EXPECT_TRUE(listener.mBorderAgentIds.empty());
}

TEST_F(TestLegacyDelegateDriver, AnyReportReReadsAllScalars)
{
    Start();
    listener.Clear();

    delegate.mName             = "Renamed";
    delegate.mInterfaceEnabled = false;
    delegate.mAttributeChangeCallback->ReportAttributeChanged(ThreadBorderRouterManagement::Attributes::InterfaceEnabled::Id);

    EXPECT_EQ(listener.mNames, std::vector<std::string>{ "Renamed" });
    EXPECT_EQ(listener.mBorderAgentIds.size(), 1u);
    EXPECT_EQ(listener.mInterfaceEnabled, std::vector<int>{ false });
    EXPECT_TRUE(listener.mDatasetChanges.empty());
}

TEST_F(TestLegacyDelegateDriver, DatasetReportsBecomeDatasetChanges)
{
    Start();
    listener.Clear();

    delegate.mAttributeChangeCallback->ReportAttributeChanged(ThreadBorderRouterManagement::Attributes::ActiveDatasetTimestamp::Id);
    delegate.mAttributeChangeCallback->ReportAttributeChanged(
        ThreadBorderRouterManagement::Attributes::PendingDatasetTimestamp::Id);

    EXPECT_EQ(listener.mDatasetChanges, (std::vector<DatasetType>{ DatasetType::kActive, DatasetType::kPending }));
}

TEST_F(TestLegacyDelegateDriver, ShutdownClearsTheDelegateCallback)
{
    Start();
    driver.OnShutdown(listener);

    EXPECT_EQ(delegate.mInitCalls, 2);
    EXPECT_EQ(delegate.mAttributeChangeCallback, nullptr);
}

TEST_F(TestLegacyDelegateDriver, CopiedDelegateGetsItsOwnAdapter)
{
    FakeLegacyDelegate copy(delegate);
    FakeLegacyDelegate assigned;
    assigned       = delegate;
    copy.mName     = "CopyBR";
    assigned.mName = "AssignedBR";
    EXPECT_NE(&copy.AsDriver(), &driver);
    EXPECT_NE(&assigned.AsDriver(), &driver);

    FakeListener copyListener;
    copy.AsDriver().OnStartup(copyListener);
    FakeListener assignedListener;
    assigned.AsDriver().OnStartup(assignedListener);

    EXPECT_EQ(delegate.mInitCalls, 0);
    EXPECT_EQ(copy.mInitCalls, 1);
    EXPECT_EQ(assigned.mInitCalls, 1);
    EXPECT_EQ(copyListener.mNames, std::vector<std::string>{ "CopyBR" });
    EXPECT_EQ(assignedListener.mNames, std::vector<std::string>{ "AssignedBR" });

    copy.AsDriver().OnShutdown(copyListener);
    assigned.AsDriver().OnShutdown(assignedListener);
}

TEST_F(TestLegacyDelegateDriver, CapabilitiesComeFromTheDelegateWithoutStartup)
{
    EXPECT_EQ(driver.GetThreadVersion(), 5u);
    EXPECT_TRUE(driver.SupportsSetPendingDataset());
    delegate.mPanChangeSupported = false;
    EXPECT_FALSE(driver.SupportsSetPendingDataset());
    EXPECT_EQ(delegate.mInitCalls, 0);
}

TEST_F(TestLegacyDelegateDriver, GetDatasetPassesTheType)
{
    Start();
    Thread::OperationalDataset dataset;

    EXPECT_SUCCESS(driver.GetDataset(dataset, DatasetType::kActive));
    EXPECT_EQ(delegate.mLastGetDatasetType, ThreadBorderRouterManagementDelegate::DatasetType::kActive);
    EXPECT_TRUE(dataset.AsByteSpan().data_equal(ByteSpan(kDataset)));

    EXPECT_EQ(driver.GetDataset(dataset, DatasetType::kPending), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(delegate.mLastGetDatasetType, ThreadBorderRouterManagementDelegate::DatasetType::kPending);
}

TEST_F(TestLegacyDelegateDriver, EmptyDatasetIsNotFound)
{
    Start();
    delegate.mReturnEmptyDataset = true;
    Thread::OperationalDataset dataset;
    ASSERT_SUCCESS(dataset.Init(ByteSpan(kDataset)));

    EXPECT_EQ(driver.GetDataset(dataset, DatasetType::kActive), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(driver.GetDataset(dataset, DatasetType::kPending), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestLegacyDelegateDriver, SetActiveDatasetCompletesWhenTheDelegateReports)
{
    Start();
    Thread::OperationalDatasetView dataset;
    ASSERT_SUCCESS(dataset.Init(ByteSpan(kDataset)));
    CompletionRecorder recorder;

    EXPECT_SUCCESS(driver.SetActiveDataset(dataset, recorder.mCallback));
    EXPECT_EQ(delegate.mActiveDataset, std::vector<uint8_t>(std::begin(kDataset), std::end(kDataset)));
    ASSERT_NE(delegate.mActivateCallback, nullptr);
    EXPECT_TRUE(recorder.mResults.empty());

    delegate.mActivateCallback->OnActivateDatasetComplete(delegate.mActivateSequence, CHIP_ERROR_INTERNAL);
    EXPECT_EQ(recorder.mResults, std::vector<CHIP_ERROR>{ CHIP_ERROR_INTERNAL });
    EXPECT_FALSE(recorder.mCallback.IsRegistered());

    // A second completion for the same activation is dropped.
    delegate.mActivateCallback->OnActivateDatasetComplete(delegate.mActivateSequence, CHIP_NO_ERROR);
    EXPECT_EQ(recorder.mResults.size(), 1u);
}

TEST_F(TestLegacyDelegateDriver, SetActiveDatasetCanCompleteSynchronously)
{
    Start();
    delegate.mCompleteActivationWith = CHIP_NO_ERROR;
    CompletionRecorder recorder;

    EXPECT_SUCCESS(driver.SetActiveDataset(Thread::OperationalDatasetView(), recorder.mCallback));
    EXPECT_EQ(recorder.mResults, std::vector<CHIP_ERROR>{ CHIP_NO_ERROR });
}

TEST_F(TestLegacyDelegateDriver, CancelledAndStaleActivationsAreDropped)
{
    Start();
    CompletionRecorder first;
    EXPECT_SUCCESS(driver.SetActiveDataset(Thread::OperationalDatasetView(), first.mCallback));
    uint32_t firstSequence = delegate.mActivateSequence;
    first.mCallback.Cancel();

    delegate.mActivateCallback->OnActivateDatasetComplete(firstSequence, CHIP_NO_ERROR);
    EXPECT_TRUE(first.mResults.empty());

    CompletionRecorder second;
    EXPECT_SUCCESS(driver.SetActiveDataset(Thread::OperationalDatasetView(), second.mCallback));
    EXPECT_NE(delegate.mActivateSequence, firstSequence);

    delegate.mActivateCallback->OnActivateDatasetComplete(firstSequence, CHIP_ERROR_CANCELLED);
    EXPECT_TRUE(second.mResults.empty());

    delegate.mActivateCallback->OnActivateDatasetComplete(delegate.mActivateSequence, CHIP_NO_ERROR);
    EXPECT_EQ(second.mResults, std::vector<CHIP_ERROR>{ CHIP_NO_ERROR });
}

TEST_F(TestLegacyDelegateDriver, ClearRevertsAndReturnsTheError)
{
    Start();
    CompletionRecorder recorder;

    EXPECT_SUCCESS(driver.ClearActiveDataset(recorder.mCallback));
    EXPECT_EQ(delegate.mRevertCalls, 1);
    EXPECT_EQ(recorder.mResults, std::vector<CHIP_ERROR>{ CHIP_NO_ERROR });

    delegate.mRevertResult = CHIP_ERROR_NOT_IMPLEMENTED;
    listener.Clear();
    EXPECT_EQ(driver.ClearActiveDataset(recorder.mCallback), CHIP_ERROR_NOT_IMPLEMENTED);
    EXPECT_EQ(delegate.mRevertCalls, 2);
    EXPECT_EQ(recorder.mResults.size(), 1u);
    EXPECT_EQ(listener.mDatasetChanges, std::vector<DatasetType>{ DatasetType::kActive });
}

TEST_F(TestLegacyDelegateDriver, FailedInitFailsTheSetOperationsUntilTheNextStartup)
{
    delegate.mInitResult = CHIP_ERROR_NO_MEMORY;
    Start();
    Thread::OperationalDatasetView dataset;
    ASSERT_SUCCESS(dataset.Init(ByteSpan(kDataset)));
    CompletionRecorder recorder;

    EXPECT_EQ(listener.mNames, std::vector<std::string>{ "FakeBR" });
    EXPECT_EQ(driver.SetActiveDataset(dataset, recorder.mCallback), CHIP_ERROR_INTERNAL);
    EXPECT_EQ(driver.SetPendingDataset(dataset, recorder.mCallback), CHIP_ERROR_INTERNAL);
    EXPECT_TRUE(delegate.mActiveDataset.empty());
    EXPECT_TRUE(delegate.mPendingDataset.empty());
    EXPECT_TRUE(recorder.mResults.empty());

    EXPECT_SUCCESS(driver.ClearActiveDataset(recorder.mCallback));
    EXPECT_EQ(delegate.mRevertCalls, 1);

    driver.OnShutdown(listener);
    delegate.mInitResult = CHIP_NO_ERROR;
    Start();
    EXPECT_SUCCESS(driver.SetPendingDataset(dataset, recorder.mCallback));
}

TEST_F(TestLegacyDelegateDriver, SetPendingDatasetCompletesImmediately)
{
    Start();
    Thread::OperationalDatasetView dataset;
    ASSERT_SUCCESS(dataset.Init(ByteSpan(kDataset)));
    CompletionRecorder recorder;

    EXPECT_SUCCESS(driver.SetPendingDataset(dataset, recorder.mCallback));
    EXPECT_EQ(delegate.mPendingDataset, std::vector<uint8_t>(std::begin(kDataset), std::end(kDataset)));
    EXPECT_EQ(recorder.mResults, std::vector<CHIP_ERROR>{ CHIP_NO_ERROR });

    delegate.mSetPendingResult = CHIP_ERROR_INVALID_ARGUMENT;
    listener.Clear();
    CompletionRecorder failed;
    EXPECT_EQ(driver.SetPendingDataset(dataset, failed.mCallback), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_TRUE(failed.mResults.empty());
    // A legacy delegate may have changed state before failing.
    EXPECT_EQ(listener.mDatasetChanges, std::vector<DatasetType>{ DatasetType::kPending });
}

TEST_F(TestLegacyDelegateDriver, CompletedOperationsReReadTheDelegateState)
{
    Start();
    Thread::OperationalDatasetView dataset;
    ASSERT_SUCCESS(dataset.Init(ByteSpan(kDataset)));

    CompletionRecorder activation;
    EXPECT_SUCCESS(driver.SetActiveDataset(dataset, activation.mCallback));
    listener.Clear();
    delegate.mInterfaceEnabled = false;
    delegate.mActivateCallback->OnActivateDatasetComplete(delegate.mActivateSequence, CHIP_NO_ERROR);
    EXPECT_EQ(listener.mInterfaceEnabled, std::vector<int>{ false });
    EXPECT_EQ(listener.mDatasetChanges, std::vector<DatasetType>{ DatasetType::kActive });

    listener.Clear();
    CompletionRecorder pending;
    EXPECT_SUCCESS(driver.SetPendingDataset(dataset, pending.mCallback));
    EXPECT_EQ(listener.mInterfaceEnabled.size(), 1u);
    EXPECT_EQ(listener.mDatasetChanges, std::vector<DatasetType>{ DatasetType::kPending });

    listener.Clear();
    CompletionRecorder clear;
    EXPECT_SUCCESS(driver.ClearActiveDataset(clear.mCallback));
    EXPECT_EQ(listener.mInterfaceEnabled.size(), 1u);
    EXPECT_EQ(listener.mDatasetChanges, std::vector<DatasetType>{ DatasetType::kActive });
}

TEST_F(TestLegacyDelegateDriver, DriverCommitDoesNotCallTheLegacyCommit)
{
    Start();
    EXPECT_SUCCESS(driver.CommitActiveDataset());
    EXPECT_EQ(delegate.mCommitCalls, 0);
}

TEST_F(TestLegacyDelegateDriver, CommissioningCompleteCommitsWhileStarted)
{
    Start();
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(delegate.mCommitCalls, 1);
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(delegate.mCommitCalls, 2);

    driver.OnShutdown(listener);
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(delegate.mCommitCalls, 2);
}

} // namespace
