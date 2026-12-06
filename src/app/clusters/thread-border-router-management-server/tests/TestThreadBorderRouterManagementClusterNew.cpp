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

// Tests of the cluster against a ThreadBorderRouterDriver. TestThreadBorderRouterManagementCluster.cpp
// covers the cluster together with a legacy delegate through its driver adapter.

#include <app/clusters/thread-border-router-management-server/ThreadBorderRouterManagementCluster.h>
#include <pw_unit_test/framework.h>

#include <app/FailSafeContext.h>
#include <app/clusters/general-commissioning-server/BreadCrumbTracker.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/ThreadBorderRouterManagement/Metadata.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/ThreadBorderRouterDriver.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ThreadBorderRouterManagement;
using chip::Protocols::InteractionModel::ClusterStatusCode;
using chip::Protocols::InteractionModel::Status;
using chip::Testing::ClusterTester;

namespace {

using Driver      = DeviceLayer::ThreadBorderRouterDriver;
using DatasetType = Driver::DatasetType;

constexpr EndpointId kEndpointId        = 1;
constexpr FabricIndex kFabricIndex      = 1;
constexpr uint16_t kThreadVersion       = 4;
constexpr uint64_t kActiveTimestamp     = 1000;
constexpr uint64_t kPendingTimestamp    = 7;
constexpr uint16_t kFailSafeTimeoutSecs = 60;

constexpr uint8_t kBorderAgentId[Driver::kBorderAgentIdLength] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                                                   0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };

std::vector<uint8_t> MakeDataset(uint64_t activeTimestamp, std::optional<uint64_t> pendingTimestamp = std::nullopt,
                                 std::optional<uint32_t> delayTimer = std::nullopt)
{
    static constexpr uint8_t kExtendedPanId[Thread::kSizeExtendedPanId]     = { 0xde, 0xaa, 0x00, 0xbe, 0xef, 0x00, 0xca, 0xef };
    static constexpr uint8_t kMeshLocalPrefix[Thread::kSizeMeshLocalPrefix] = { 0xfd, 0xde, 0xad, 0x00, 0xbe, 0xef, 0x00, 0x00 };
    static constexpr uint8_t kNetworkKey[Thread::kSizeMasterKey]            = { 0xb7, 0x28, 0x08, 0x04, 0x85, 0xcf, 0xc5, 0x25,
                                                                                0x7f, 0x68, 0x4c, 0x54, 0x9d, 0x6a, 0x57, 0x5e };
    static constexpr uint8_t kPSKc[Thread::kSizePSKc]                       = { 0xcb, 0x13, 0x47, 0xeb, 0x0c, 0xd4, 0xb3, 0x5c,
                                                                                0xd1, 0x42, 0xda, 0x5e, 0x6d, 0xf1, 0x8b, 0x88 };
    static constexpr uint8_t kChannelMask[]                                 = { 0x00, 0x04, 0x00, 0x1f, 0xff, 0xe0 };

    Thread::OperationalDataset dataset;
    EXPECT_SUCCESS(dataset.SetActiveTimestamp(activeTimestamp));
    EXPECT_SUCCESS(dataset.SetChannel(11));
    EXPECT_SUCCESS(dataset.SetChannelMask(ByteSpan(kChannelMask)));
    EXPECT_SUCCESS(dataset.SetExtendedPanId(kExtendedPanId));
    EXPECT_SUCCESS(dataset.SetMeshLocalPrefix(kMeshLocalPrefix));
    EXPECT_SUCCESS(dataset.SetMasterKey(kNetworkKey));
    EXPECT_SUCCESS(dataset.SetNetworkName("OpenThread"));
    EXPECT_SUCCESS(dataset.SetPanId(0xc115));
    EXPECT_SUCCESS(dataset.SetPSKc(kPSKc));
    EXPECT_SUCCESS(dataset.SetSecurityPolicy(0x02a0f7f8));
    if (pendingTimestamp.has_value())
    {
        EXPECT_SUCCESS(dataset.SetPendingTimestamp(*pendingTimestamp));
    }
    if (delayTimer.has_value())
    {
        EXPECT_SUCCESS(dataset.SetDelayTimer(*delayTimer));
    }
    return std::vector<uint8_t>(dataset.AsByteSpan().begin(), dataset.AsByteSpan().end());
}

// Returns the dataset without the TLV of the given type.
std::vector<uint8_t> WithoutTlv(const std::vector<uint8_t> & tlvs, uint8_t type)
{
    std::vector<uint8_t> result;
    for (size_t i = 0; i + 1 < tlvs.size(); i += 2u + tlvs[i + 1])
    {
        if (tlvs[i] != type)
        {
            result.insert(result.end(), tlvs.begin() + static_cast<std::ptrdiff_t>(i),
                          tlvs.begin() + static_cast<std::ptrdiff_t>(i + 2u + tlvs[i + 1]));
        }
    }
    return result;
}

constexpr uint8_t kActiveTimestampTlv = 0x0e;
constexpr uint8_t kMeshLocalPrefixTlv = 0x07;

// A partially complete dataset, as NetworkCommissioning or a CLI can configure it.
std::vector<uint8_t> MakeDatasetWithoutTimestamps()
{
    Thread::OperationalDataset dataset;
    EXPECT_SUCCESS(dataset.SetChannel(15));
    EXPECT_SUCCESS(dataset.SetPanId(0x1234));
    return std::vector<uint8_t>(dataset.AsByteSpan().begin(), dataset.AsByteSpan().end());
}

bool IsRejection(CHIP_ERROR error)
{
    return error == CHIP_ERROR_INVALID_ARGUMENT || error == CHIP_ERROR_INCORRECT_STATE || error == CHIP_ERROR_BUSY;
}

// Holds an operation's completion callback until the test completes it.
class HeldCompletion
{
public:
    void Hold(Driver::CompletionCallback::Owned onComplete)
    {
        mCancelable            = onComplete.Take();
        mCancelable->mContextA = this;
        mCancelable->mCancel   = [](Callback::Cancelable * cancelable) {
            static_cast<HeldCompletion *>(cancelable->mContextA)->mCancelable = nullptr;
        };
    }

    bool IsHeld() const { return mCancelable != nullptr; }

    void Complete(CHIP_ERROR error)
    {
        ASSERT_TRUE(IsHeld());
        Callback::Cancelable * cancelable = std::exchange(mCancelable, nullptr);
        cancelable->mCancel               = nullptr;
        cancelable->Invalidate();
        Driver::CompletionCallback::FromCancelable(cancelable)->Invoke(error);
    }

private:
    Callback::Cancelable * mCancelable = nullptr;
};

// Completes operations synchronously with mResult unless mHold is set, or returns mReturn if it is an error.
struct OperationBehaviour
{
    CHIP_ERROR mReturn = CHIP_NO_ERROR;
    CHIP_ERROR mResult = CHIP_NO_ERROR;
    bool mHold         = false;
    int mCalls         = 0;
    HeldCompletion mHeld;

    CHIP_ERROR Run(Driver::CompletionCallback::Owned onComplete)
    {
        mCalls++;
        ReturnErrorOnFailure(mReturn);
        if (mHold)
        {
            mHeld.Hold(std::move(onComplete));
        }
        else
        {
            onComplete.Invoke(mResult);
        }
        return CHIP_NO_ERROR;
    }
};

class FakeDriver : public Driver
{
public:
    void OnStartup(Listener & listener) override
    {
        mListener = &listener;
        if (mPushOnStartup)
        {
            listener.OnBorderRouterNameChanged("FakeBR"_span);
            listener.OnBorderAgentIdChanged(BorderAgentId(kBorderAgentId));
            listener.OnInterfaceEnabledChanged(true);
        }
    }

    void OnShutdown(Listener & listener) override
    {
        if (mPushOnShutdown)
        {
            listener.OnBorderRouterNameChanged("Final"_span);
        }
        mListener = nullptr;
    }

    uint16_t GetThreadVersion() override { return mThreadVersion; }
    bool SupportsSetPendingDataset() override { return mSupportsSetPendingDataset; }

    CHIP_ERROR GetDataset(Thread::OperationalDataset & dataset, DatasetType type) override
    {
        ReturnErrorOnFailure((type == DatasetType::kActive) ? mActiveError : mPendingError);
        const std::vector<uint8_t> & tlvs = (type == DatasetType::kActive) ? mActive : mPending;
        VerifyOrReturnError(!tlvs.empty(), CHIP_ERROR_NOT_FOUND);
        return dataset.Init(ByteSpan(tlvs.data(), tlvs.size()));
    }

    CHIP_ERROR SetActiveDataset(Thread::OperationalDatasetView dataset, CompletionCallback::Owned onComplete) override
    {
        mMarkerPresentAtSetActive = (mStorage != nullptr) && mStorage->HasKey(mMarkerKey);
        if (mSetActive.mReturn == CHIP_NO_ERROR && !IsRejection(mSetActive.mResult))
        {
            mActive.assign(dataset.AsByteSpan().begin(), dataset.AsByteSpan().end());
        }
        return mSetActive.Run(std::move(onComplete));
    }

    CHIP_ERROR ClearActiveDataset(CompletionCallback::Owned onComplete) override
    {
        if (mClear.mReturn == CHIP_NO_ERROR && mClear.mResult == CHIP_NO_ERROR)
        {
            mActive.clear();
        }
        return mClear.Run(std::move(onComplete));
    }

    CHIP_ERROR SetPendingDataset(Thread::OperationalDatasetView dataset, CompletionCallback::Owned onComplete) override
    {
        if (mSetPending.mReturn == CHIP_NO_ERROR)
        {
            mPending.assign(dataset.AsByteSpan().begin(), dataset.AsByteSpan().end());
        }
        return mSetPending.Run(std::move(onComplete));
    }

    CHIP_ERROR CommitActiveDataset() override
    {
        mCommitCalls++;
        return mCommitResult;
    }

    uint16_t mThreadVersion         = kThreadVersion;
    bool mSupportsSetPendingDataset = true;
    bool mPushOnStartup             = true;
    bool mPushOnShutdown            = false;
    std::vector<uint8_t> mActive;
    std::vector<uint8_t> mPending;
    CHIP_ERROR mActiveError  = CHIP_NO_ERROR;
    CHIP_ERROR mPendingError = CHIP_NO_ERROR;
    OperationBehaviour mSetActive;
    OperationBehaviour mClear;
    OperationBehaviour mSetPending;
    CHIP_ERROR mCommitResult = CHIP_NO_ERROR;
    int mCommitCalls         = 0;

    Listener * mListener                     = nullptr;
    TestPersistentStorageDelegate * mStorage = nullptr;
    std::string mMarkerKey;
    bool mMarkerPresentAtSetActive = false;
};

class FakeBreadcrumbTracker : public BreadCrumbTracker
{
public:
    void SetBreadCrumb(uint64_t value) override { mBreadcrumb = value; }
    std::optional<uint64_t> mBreadcrumb;
};

void DeliverPlatformEvent(uint16_t type)
{
    DeviceLayer::ChipDeviceEvent event{ .Type = type };
    ASSERT_SUCCESS(DeviceLayer::PlatformMgr().PostEvent(&event));
    ASSERT_SUCCESS(
        DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) { EXPECT_SUCCESS(DeviceLayer::PlatformMgr().StopEventLoopTask()); }));
    DeviceLayer::PlatformMgr().RunEventLoop();
}

class TestThreadBorderRouterManagementClusterNew : public ::testing::Test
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
    TestThreadBorderRouterManagementClusterNew() :
        cluster(kEndpointId, driver, { failSafeContext, breadcrumbTracker, DeviceLayer::PlatformMgr() }), tester(cluster)
    {
        driver.mStorage   = &Storage();
        driver.mMarkerKey = MarkerKey();
    }

    void TearDown() override
    {
        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        failSafeContext.DisarmFailSafe();
    }

    void Start() { ASSERT_SUCCESS(cluster.Startup(tester.GetServerClusterContext())); }
    void Restart()
    {
        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        Start();
    }

    TestPersistentStorageDelegate & Storage() { return tester.GetTestContext().StorageDelegate(); }
    static std::string MarkerKey()
    {
        return DefaultStorageKeyAllocator::ThreadBorderRouterManagementUncommittedDataset(kEndpointId).KeyName();
    }
    bool HasMarker() { return Storage().HasKey(MarkerKey()); }

    void ArmFailSafe()
    {
        ASSERT_SUCCESS(failSafeContext.ArmFailSafe(kFabricIndex, System::Clock::Seconds16(kFailSafeTimeoutSecs)));
    }

    // Invokes SetActiveDatasetRequest. The returned result has no status if the driver holds the operation.
    ClusterTester::InvokeResult<DataModel::NullObjectType> SetActive(std::vector<uint8_t> tlvs = MakeDataset(kActiveTimestamp),
                                                                     std::optional<uint64_t> breadcrumb = std::nullopt)
    {
        Commands::SetActiveDatasetRequest::Type request;
        request.activeDataset = ByteSpan(tlvs.data(), tlvs.size());
        if (breadcrumb.has_value())
        {
            request.breadcrumb.SetValue(*breadcrumb);
        }
        return tester.Invoke(request);
    }

    ClusterTester::InvokeResult<DataModel::NullObjectType> SetPending(std::vector<uint8_t> tlvs)
    {
        Commands::SetPendingDatasetRequest::Type request;
        request.pendingDataset = ByteSpan(tlvs.data(), tlvs.size());
        return tester.Invoke(request);
    }

    std::vector<uint8_t> GetActive()
    {
        auto result = tester.Invoke(Commands::GetActiveDatasetRequest::Type());
        EXPECT_TRUE(result.IsSuccess());
        if (!result.response.has_value())
        {
            return {};
        }
        return std::vector<uint8_t>(result.response->dataset.begin(), result.response->dataset.end());
    }

    DataModel::Nullable<uint64_t> ReadTimestamp(AttributeId attribute)
    {
        DataModel::Nullable<uint64_t> timestamp;
        EXPECT_TRUE(tester.ReadAttribute(attribute, timestamp).IsSuccess());
        return timestamp;
    }

    // The status of the last response that was sent via a held CommandHandler::Handle, if any.
    std::optional<ClusterStatusCode> LastAsyncStatus()
    {
        const auto & statuses = tester.GetCommandHandler().GetStatuses();
        VerifyOrReturnValue(!statuses.empty(), std::nullopt);
        return statuses.back().status;
    }

    FakeDriver driver;
    FailSafeContext failSafeContext;
    FakeBreadcrumbTracker breadcrumbTracker;
    ThreadBorderRouterManagementCluster cluster;
    ClusterTester tester;
};

TEST_F(TestThreadBorderRouterManagementClusterNew, FeaturesAndThreadVersionComeFromTheDriver)
{
    FakeDriver plainDriver;
    plainDriver.mSupportsSetPendingDataset = false;
    plainDriver.mThreadVersion             = 3;
    ThreadBorderRouterManagementCluster plainCluster(kEndpointId, plainDriver,
                                                     { failSafeContext, breadcrumbTracker, DeviceLayer::PlatformMgr() });
    ClusterTester plainTester(plainCluster);
    ASSERT_SUCCESS(plainCluster.Startup(plainTester.GetServerClusterContext()));

    uint32_t featureMap = 1;
    EXPECT_TRUE(plainTester.ReadAttribute(Globals::Attributes::FeatureMap::Id, featureMap).IsSuccess());
    EXPECT_EQ(featureMap, 0u);
    uint16_t threadVersion = 0;
    EXPECT_TRUE(plainTester.ReadAttribute(Attributes::ThreadVersion::Id, threadVersion).IsSuccess());
    EXPECT_EQ(threadVersion, 3u);
    EXPECT_TRUE(chip::Testing::IsAcceptedCommandsListEqualTo(plainCluster,
                                                             { Commands::GetActiveDatasetRequest::kMetadataEntry,
                                                               Commands::GetPendingDatasetRequest::kMetadataEntry,
                                                               Commands::SetActiveDatasetRequest::kMetadataEntry }));

    plainCluster.Shutdown(ClusterShutdownType::kClusterShutdown);

    Start();
    EXPECT_TRUE(tester.ReadAttribute(Globals::Attributes::FeatureMap::Id, featureMap).IsSuccess());
    EXPECT_EQ(featureMap, static_cast<uint32_t>(Feature::kPANChange));
    EXPECT_TRUE(tester.ReadAttribute(Attributes::ThreadVersion::Id, threadVersion).IsSuccess());
    EXPECT_EQ(threadVersion, kThreadVersion);
    EXPECT_TRUE(chip::Testing::IsAcceptedCommandsListEqualTo(
        cluster,
        { Commands::GetActiveDatasetRequest::kMetadataEntry, Commands::GetPendingDatasetRequest::kMetadataEntry,
          Commands::SetActiveDatasetRequest::kMetadataEntry, Commands::SetPendingDatasetRequest::kMetadataEntry }));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, FeaturesAndThreadVersionAreReadOnceAtConstruction)
{
    driver.mSupportsSetPendingDataset = false;
    driver.mThreadVersion             = 3;
    Start();

    uint32_t featureMap = 0;
    EXPECT_TRUE(tester.ReadAttribute(Globals::Attributes::FeatureMap::Id, featureMap).IsSuccess());
    EXPECT_EQ(featureMap, static_cast<uint32_t>(Feature::kPANChange));
    uint16_t threadVersion = 0;
    EXPECT_TRUE(tester.ReadAttribute(Attributes::ThreadVersion::Id, threadVersion).IsSuccess());
    EXPECT_EQ(threadVersion, kThreadVersion);
    EXPECT_TRUE(chip::Testing::IsAcceptedCommandsListEqualTo(
        cluster,
        { Commands::GetActiveDatasetRequest::kMetadataEntry, Commands::GetPendingDatasetRequest::kMetadataEntry,
          Commands::SetActiveDatasetRequest::kMetadataEntry, Commands::SetPendingDatasetRequest::kMetadataEntry }));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, ValuesBeforeTheFirstPush)
{
    driver.mPushOnStartup = false;
    Start();

    CharSpan name;
    EXPECT_FALSE(tester.ReadAttribute(Attributes::BorderRouterName::Id, name).IsSuccess());
    ByteSpan borderAgentId;
    EXPECT_FALSE(tester.ReadAttribute(Attributes::BorderAgentID::Id, borderAgentId).IsSuccess());
    bool enabled = true;
    EXPECT_TRUE(tester.ReadAttribute(Attributes::InterfaceEnabled::Id, enabled).IsSuccess());
    EXPECT_FALSE(enabled);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, PushedValuesAreReportedOnlyWhenTheyChange)
{
    Start();
    EXPECT_TRUE(tester.GetDirtyList().empty()); // pushed from OnStartup, before the cluster started

    CharSpan name;
    EXPECT_TRUE(tester.ReadAttribute(Attributes::BorderRouterName::Id, name).IsSuccess());
    EXPECT_TRUE(name.data_equal("FakeBR"_span));
    ByteSpan borderAgentId;
    EXPECT_TRUE(tester.ReadAttribute(Attributes::BorderAgentID::Id, borderAgentId).IsSuccess());
    EXPECT_TRUE(borderAgentId.data_equal(ByteSpan(kBorderAgentId)));

    driver.mListener->OnBorderRouterNameChanged("FakeBR"_span);
    driver.mListener->OnBorderAgentIdChanged(Driver::BorderAgentId(kBorderAgentId));
    driver.mListener->OnInterfaceEnabledChanged(true);
    EXPECT_TRUE(tester.GetDirtyList().empty());

    uint8_t otherBorderAgentId[Driver::kBorderAgentIdLength] = {};
    driver.mListener->OnBorderRouterNameChanged("Renamed"_span);
    driver.mListener->OnBorderAgentIdChanged(Driver::BorderAgentId(otherBorderAgentId));
    driver.mListener->OnInterfaceEnabledChanged(false);
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::BorderRouterName::Id));
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::BorderAgentID::Id));
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::InterfaceEnabled::Id));
    EXPECT_TRUE(tester.ReadAttribute(Attributes::BorderRouterName::Id, name).IsSuccess());
    EXPECT_TRUE(name.data_equal("Renamed"_span));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, PushedNamesOfInvalidLengthAreIgnored)
{
    Start();

    const std::string tooLong(ThreadBorderRouterManagementCluster::kBorderRouterNameMaxLength + 1, 'x');
    driver.mListener->OnBorderRouterNameChanged(""_span);
    driver.mListener->OnBorderRouterNameChanged(CharSpan(tooLong.data(), tooLong.size()));
    EXPECT_TRUE(tester.GetDirtyList().empty());
    CharSpan name;
    EXPECT_TRUE(tester.ReadAttribute(Attributes::BorderRouterName::Id, name).IsSuccess());
    EXPECT_TRUE(name.data_equal("FakeBR"_span));

    const std::string longest(ThreadBorderRouterManagementCluster::kBorderRouterNameMaxLength, 'y');
    driver.mListener->OnBorderRouterNameChanged(CharSpan(longest.data(), longest.size()));
    EXPECT_TRUE(tester.ReadAttribute(Attributes::BorderRouterName::Id, name).IsSuccess());
    EXPECT_TRUE(name.data_equal(CharSpan(longest.data(), longest.size())));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, PushesDuringShutdownAreNotReported)
{
    Start();
    driver.mPushOnShutdown = true;
    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_TRUE(tester.GetDirtyList().empty());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, DatasetChangesAreReportedOnlyWhenTheTimestampChanges)
{
    Start();
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());

    driver.mActive = MakeDataset(kActiveTimestamp);
    driver.mListener->OnDatasetChanged(DatasetType::kActive);
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));

    tester.GetDirtyList().clear();
    driver.mListener->OnDatasetChanged(DatasetType::kActive);
    EXPECT_TRUE(tester.GetDirtyList().empty());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, StartupDoesNotReportTheInitialDatasets)
{
    driver.mActive  = MakeDataset(kActiveTimestamp);
    driver.mPending = MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000);
    Start();

    EXPECT_TRUE(tester.GetDirtyList().empty());
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, GetDatasetReturnsTheDriverDataset)
{
    driver.mActive = MakeDataset(kActiveTimestamp);
    Start();

    EXPECT_EQ(GetActive(), driver.mActive);
    auto pending = tester.Invoke(Commands::GetPendingDatasetRequest::Type());
    ASSERT_TRUE(pending.IsSuccess());
    ASSERT_TRUE(pending.response.has_value());
    EXPECT_TRUE(pending.response->dataset.empty());

    driver.mPending = MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000);
    pending         = tester.Invoke(Commands::GetPendingDatasetRequest::Type());
    ASSERT_TRUE(pending.IsSuccess());
    ASSERT_TRUE(pending.response.has_value());
    EXPECT_TRUE(pending.response->dataset.data_equal(ByteSpan(driver.mPending.data(), driver.mPending.size())));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, GetDatasetFailsIfTheDriverCannotReadIt)
{
    driver.mActive = MakeDataset(kActiveTimestamp);
    Start();
    driver.mActiveError  = CHIP_ERROR_INCORRECT_STATE;
    driver.mPendingError = CHIP_ERROR_INCORRECT_STATE;

    EXPECT_EQ(tester.Invoke(Commands::GetActiveDatasetRequest::Type()).GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_EQ(tester.Invoke(Commands::GetPendingDatasetRequest::Type()).GetStatusCode(), ClusterStatusCode(Status::Failure));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, PendingDatasetTimestampIsThePendingTimestamp)
{
    driver.mActive  = MakeDataset(kActiveTimestamp);
    driver.mPending = MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000);
    Start();

    EXPECT_EQ(ReadTimestamp(Attributes::PendingDatasetTimestamp::Id), DataModel::MakeNullable(kPendingTimestamp));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, UnreadableActiveDatasetIsNullAndMakesSetActiveBusy)
{
    driver.mActive      = MakeDataset(kActiveTimestamp);
    driver.mActiveError = CHIP_ERROR_INCORRECT_STATE;
    Start();
    ArmFailSafe();

    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Busy));
    EXPECT_EQ(driver.mSetActive.mCalls, 0);

    driver.mActiveError = CHIP_NO_ERROR;
    driver.mListener->OnDatasetChanged(DatasetType::kActive);
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetActiveReReadsAnUnreadableActiveDataset)
{
    driver.mActive      = MakeDataset(kActiveTimestamp);
    driver.mActiveError = CHIP_ERROR_INCORRECT_STATE;
    Start();
    ArmFailSafe();

    // Readable again, but the driver does not report it.
    driver.mActiveError = CHIP_NO_ERROR;
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
    EXPECT_EQ(driver.mSetActive.mCalls, 0);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetPendingReReadsAnUnreadableActiveDataset)
{
    driver.mActive      = MakeDataset(kActiveTimestamp);
    driver.mActiveError = CHIP_ERROR_INCORRECT_STATE;
    Start();
    ArmFailSafe();

    EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).GetStatusCode(),
              ClusterStatusCode(Status::Busy));
    driver.mActiveError = CHIP_NO_ERROR;
    EXPECT_TRUE(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).IsSuccess());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, UnreadablePendingDatasetDoesNotBlockCommands)
{
    driver.mPending      = MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000);
    driver.mPendingError = CHIP_ERROR_INCORRECT_STATE;
    Start();
    ArmFailSafe();

    EXPECT_TRUE(ReadTimestamp(Attributes::PendingDatasetTimestamp::Id).IsNull());
    EXPECT_TRUE(SetActive().IsSuccess());
    EXPECT_TRUE(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).IsSuccess());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetActiveWritesTheMarkerBeforeCallingTheDriver)
{
    Start();
    ArmFailSafe();

    EXPECT_TRUE(SetActive(MakeDataset(kActiveTimestamp), 42).IsSuccess());
    EXPECT_TRUE(driver.mMarkerPresentAtSetActive);
    EXPECT_TRUE(HasMarker());
    EXPECT_EQ(breadcrumbTracker.mBreadcrumb, std::make_optional<uint64_t>(42));
    // Read back after completion, without relying on a push from the driver.
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetActiveFailsWithoutCallingTheDriverIfTheMarkerCannotBeWritten)
{
    Start();
    ArmFailSafe();
    Storage().AddPoisonKey(MarkerKey());

    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_EQ(driver.mSetActive.mCalls, 0);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetActiveChecks)
{
    Start();
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::FailsafeRequired));

    ArmFailSafe();
    EXPECT_EQ(SetActive({ 0x0e, 0x08 }).GetStatusCode(), ClusterStatusCode(Status::InvalidCommand));

    driver.mSetActive.mHold = true;
    (void) SetActive();
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Busy));
    EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).GetStatusCode(),
              ClusterStatusCode(Status::Busy));
    EXPECT_EQ(driver.mSetActive.mCalls, 1);

    driver.mSetActive.mHeld.Complete(CHIP_NO_ERROR);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::Success));
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetActiveRejectsIncompleteDatasets)
{
    Start();
    ArmFailSafe();
    EXPECT_EQ(SetActive(WithoutTlv(MakeDataset(kActiveTimestamp), kActiveTimestampTlv)).GetStatusCode(),
              ClusterStatusCode(Status::InvalidCommand));
    EXPECT_EQ(SetActive(WithoutTlv(MakeDataset(kActiveTimestamp), kMeshLocalPrefixTlv)).GetStatusCode(),
              ClusterStatusCode(Status::InvalidCommand));
    EXPECT_EQ(driver.mSetActive.mCalls, 0);
    EXPECT_FALSE(HasMarker());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetPendingRejectsIncompleteDatasets)
{
    driver.mActive = MakeDataset(kActiveTimestamp);
    Start();
    EXPECT_EQ(
        SetPending(WithoutTlv(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000), kMeshLocalPrefixTlv)).GetStatusCode(),
        ClusterStatusCode(Status::InvalidCommand));
    EXPECT_EQ(driver.mSetPending.mCalls, 0);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, DatasetsWithoutTimestampReadAsZero)
{
    driver.mActive  = MakeDatasetWithoutTimestamps();
    driver.mPending = MakeDataset(kActiveTimestamp + 1);
    Start();

    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable<uint64_t>(0));
    EXPECT_EQ(ReadTimestamp(Attributes::PendingDatasetTimestamp::Id), DataModel::MakeNullable<uint64_t>(0));

    ArmFailSafe();
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    EXPECT_EQ(driver.mSetActive.mCalls, 0);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, DriverErrorsMapToStatusCodes)
{
    const std::pair<CHIP_ERROR, Status> kMappings[] = {
        { CHIP_ERROR_INVALID_ARGUMENT, Status::InvalidCommand },
        { CHIP_ERROR_INCORRECT_STATE, Status::InvalidInState },
        { CHIP_ERROR_BUSY, Status::Busy },
        { CHIP_ERROR_NOT_IMPLEMENTED, Status::Failure },
    };

    Start();
    ArmFailSafe();
    for (const auto & [error, status] : kMappings)
    {
        driver.mSetActive.mReturn = error;
        EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(status));

        driver.mSetActive.mReturn = CHIP_NO_ERROR;
        driver.mSetActive.mResult = error;
        EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(status));
        driver.mActive.clear();
        driver.mListener->OnDatasetChanged(DatasetType::kActive);
    }

    driver.mActive = MakeDataset(kActiveTimestamp);
    driver.mListener->OnDatasetChanged(DatasetType::kActive);
    for (const auto & [error, status] : kMappings)
    {
        driver.mSetPending.mReturn = error;
        EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).GetStatusCode(),
                  ClusterStatusCode(status));

        driver.mSetPending.mReturn = CHIP_NO_ERROR;
        driver.mSetPending.mResult = error;
        EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).GetStatusCode(),
                  ClusterStatusCode(status));
    }
}

TEST_F(TestThreadBorderRouterManagementClusterNew, FailedSetActiveKeepsTheMarker)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mResult = CHIP_ERROR_INTERNAL;

    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Failure));
    EXPECT_TRUE(HasMarker());

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 1);
    EXPECT_FALSE(HasMarker());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, RejectedSetActiveDeletesTheMarker)
{
    Start();
    ArmFailSafe();
    const std::pair<CHIP_ERROR, Status> kRejections[] = {
        { CHIP_ERROR_INVALID_ARGUMENT, Status::InvalidCommand },
        { CHIP_ERROR_INCORRECT_STATE, Status::InvalidInState },
        { CHIP_ERROR_BUSY, Status::Busy },
    };
    for (const auto & [error, status] : kRejections)
    {
        driver.mSetActive.mReturn = error;
        driver.mSetActive.mResult = CHIP_NO_ERROR;
        EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(status));
        EXPECT_FALSE(HasMarker());

        driver.mSetActive.mReturn = CHIP_NO_ERROR;
        driver.mSetActive.mResult = error;
        EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(status));
        EXPECT_FALSE(HasMarker());
    }
    EXPECT_EQ(driver.mSetActive.mCalls, 6);

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 0);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, IncorrectStateFromTheDriverRefreshesTheActiveDataset)
{
    Start();
    ArmFailSafe();
    driver.mActive            = MakeDataset(kActiveTimestamp); // configured, but not pushed yet
    driver.mSetActive.mReturn = CHIP_ERROR_INCORRECT_STATE;

    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 0);
    EXPECT_FALSE(driver.mActive.empty());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, RejectionKeepsTheMarkerOfAnEarlierFailedSetActive)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mResult = CHIP_ERROR_INTERNAL; // leaves the dataset partly applied, without a push
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Failure));

    driver.mSetActive.mResult = CHIP_NO_ERROR;
    driver.mSetActive.mReturn = CHIP_ERROR_INCORRECT_STATE;
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    EXPECT_EQ(driver.mSetActive.mCalls, 2);
    EXPECT_TRUE(HasMarker());

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 1);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, ActiveDatasetIsHiddenUntilTheActivationCompletes)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mHold = true;
    (void) SetActive(MakeDataset(kActiveTimestamp));

    // The stack has the dataset before attach completes.
    driver.mListener->OnDatasetChanged(DatasetType::kActive);
    EXPECT_FALSE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
    EXPECT_TRUE(GetActive().empty());
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Busy));

    driver.mSetActive.mHeld.Complete(CHIP_NO_ERROR);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::Success));
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
    EXPECT_EQ(GetActive(), driver.mActive);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, RejectedActivationReportsNoActiveDataset)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mHold   = true;
    driver.mSetActive.mResult = CHIP_ERROR_INVALID_ARGUMENT;
    (void) SetActive(MakeDataset(kActiveTimestamp));

    driver.mSetActive.mHeld.Complete(CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::InvalidCommand));
    EXPECT_FALSE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetActiveWithAConfiguredDatasetIsInvalidInStateEvenWhileBusy)
{
    driver.mActive = MakeDataset(kActiveTimestamp);
    Start();
    ArmFailSafe();
    driver.mSetPending.mHold = true;
    (void) SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000));

    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, SetPendingChecks)
{
    Start();
    // No active dataset
    EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).GetStatusCode(),
              ClusterStatusCode(Status::InvalidInState));

    driver.mActive = MakeDataset(kActiveTimestamp);
    driver.mListener->OnDatasetChanged(DatasetType::kActive);
    EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, std::nullopt, 30000)).GetStatusCode(),
              ClusterStatusCode(Status::InvalidCommand));
    EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp)).GetStatusCode(),
              ClusterStatusCode(Status::InvalidCommand));
    EXPECT_EQ(driver.mSetPending.mCalls, 0);

    driver.mSetPending.mHold = true;
    (void) SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000));
    EXPECT_FALSE(LastAsyncStatus().has_value());
    driver.mSetPending.mHeld.Complete(CHIP_NO_ERROR);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::Success));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, FailSafeExpiryWithoutMarkerDoesNothing)
{
    driver.mActive = MakeDataset(kActiveTimestamp);
    Start();
    driver.mSetPending.mHold = true;
    (void) SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000));

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 0);
    EXPECT_TRUE(driver.mSetPending.mHeld.IsHeld());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, FailSafeExpiryTimesOutSetActiveAndReverts)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mHold = true;
    driver.mClear.mHold     = true;
    (void) SetActive(MakeDataset(kActiveTimestamp), 42);
    driver.mListener->OnDatasetChanged(DatasetType::kActive);

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::Timeout));
    EXPECT_FALSE(driver.mSetActive.mHeld.IsHeld());
    EXPECT_FALSE(breadcrumbTracker.mBreadcrumb.has_value());
    EXPECT_EQ(driver.mClear.mCalls, 1);

    // The dataset stays hidden while reverting, and commands are rejected.
    EXPECT_FALSE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
    EXPECT_TRUE(GetActive().empty());
    ArmFailSafe();
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::Busy));
    EXPECT_EQ(SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000)).GetStatusCode(),
              ClusterStatusCode(Status::Busy));
    EXPECT_TRUE(HasMarker());

    // A second expiry while reverting does not start another revert.
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 1);

    driver.mClear.mHeld.Complete(CHIP_NO_ERROR);
    EXPECT_FALSE(HasMarker());
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
    driver.mSetActive.mHold = false;
    EXPECT_TRUE(SetActive().IsSuccess());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, FailSafeExpiryFailsHeldSetPending)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    driver.mSetPending.mHold = true;
    (void) SetPending(MakeDataset(kActiveTimestamp + 1, kPendingTimestamp, 30000));

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::Failure));
    EXPECT_FALSE(driver.mSetPending.mHeld.IsHeld());
    EXPECT_EQ(driver.mClear.mCalls, 1);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, ActivatedDatasetIsReportedAsGoneWhileReverting)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive(MakeDataset(kActiveTimestamp)).IsSuccess());
    driver.mClear.mHold = true;
    tester.GetDirtyList().clear();

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_TRUE(tester.IsAttributeDirty(Attributes::ActiveDatasetTimestamp::Id));
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
    EXPECT_TRUE(GetActive().empty());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, FailedClearIsNotRetried)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    driver.mClear.mResult = CHIP_ERROR_NOT_IMPLEMENTED;

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mClear.mCalls, 1);
    EXPECT_FALSE(HasMarker());

    // The leftover dataset is treated like a committed one.
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
    ArmFailSafe();
    EXPECT_EQ(SetActive().GetStatusCode(), ClusterStatusCode(Status::InvalidInState));
    Restart();
    EXPECT_EQ(driver.mClear.mCalls, 1);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, ReturnedClearErrorEndsTheRevert)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    driver.mClear.mReturn = CHIP_ERROR_INTERNAL;

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_FALSE(HasMarker());
    EXPECT_EQ(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id), DataModel::MakeNullable(kActiveTimestamp));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, StartupRevertsAMarkerFromBefore)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());

    // Also reverted if a fail-safe is armed: nothing ties the marker to that fail-safe.
    Restart();
    EXPECT_EQ(driver.mClear.mCalls, 1);
    EXPECT_FALSE(HasMarker());
    EXPECT_TRUE(ReadTimestamp(Attributes::ActiveDatasetTimestamp::Id).IsNull());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, ShutdownDuringRevertKeepsTheMarker)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    driver.mClear.mHold = true;
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    ASSERT_TRUE(driver.mClear.mHeld.IsHeld());

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_FALSE(driver.mClear.mHeld.IsHeld());
    EXPECT_TRUE(HasMarker());

    driver.mClear.mHold = false;
    Start();
    EXPECT_EQ(driver.mClear.mCalls, 2);
    EXPECT_FALSE(HasMarker());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, PermanentRemoveDeletesTheMarkerWithoutClearing)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());

    cluster.Shutdown(ClusterShutdownType::kPermanentRemove);
    EXPECT_FALSE(HasMarker());
    EXPECT_EQ(driver.mClear.mCalls, 0);
    EXPECT_FALSE(driver.mActive.empty());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, CommissioningCompleteCommitsOnlyAnUncommittedDataset)
{
    Start();
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(driver.mCommitCalls, 0);

    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(driver.mCommitCalls, 1);
    EXPECT_FALSE(HasMarker());

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);
    EXPECT_EQ(driver.mCommitCalls, 1);
    EXPECT_EQ(driver.mClear.mCalls, 0);
}

TEST_F(TestThreadBorderRouterManagementClusterNew, CommitFailureStillDeletesTheMarker)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    driver.mCommitResult = CHIP_ERROR_INTERNAL;

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(driver.mCommitCalls, 1);
    EXPECT_FALSE(HasMarker());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, CommissioningCompleteDuringRevertIsIgnored)
{
    Start();
    ArmFailSafe();
    EXPECT_TRUE(SetActive().IsSuccess());
    driver.mClear.mHold = true;
    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kFailSafeTimerExpired);

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(driver.mCommitCalls, 0);
    EXPECT_TRUE(HasMarker());

    driver.mClear.mHeld.Complete(CHIP_NO_ERROR);
    EXPECT_FALSE(HasMarker());
}

TEST_F(TestThreadBorderRouterManagementClusterNew, CommissioningCompleteDuringSetActiveRespondsWithTheOutcome)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mHold = true;
    (void) SetActive();

    DeliverPlatformEvent(DeviceLayer::DeviceEventType::kCommissioningComplete);
    EXPECT_EQ(driver.mCommitCalls, 1);
    EXPECT_TRUE(driver.mSetActive.mHeld.IsHeld());
    EXPECT_FALSE(LastAsyncStatus().has_value());

    driver.mSetActive.mHeld.Complete(CHIP_ERROR_INTERNAL);
    EXPECT_EQ(LastAsyncStatus(), ClusterStatusCode(Status::Failure));
}

TEST_F(TestThreadBorderRouterManagementClusterNew, ShutdownCancelsAHeldSetActive)
{
    Start();
    ArmFailSafe();
    driver.mSetActive.mHold = true;
    (void) SetActive();

    cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
    EXPECT_FALSE(driver.mSetActive.mHeld.IsHeld());
    EXPECT_EQ(driver.mListener, nullptr);
}

} // namespace
