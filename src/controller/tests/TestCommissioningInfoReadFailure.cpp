/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

// How the commissioner ends the kReadCommissioningInfo stage when one of its reads fails as a whole,
// for example because the commissionee went away and the read timed out.

#include <pw_unit_test/framework.h>

#include <app/ClusterStateCache.h>
#include <app/DeviceProxy.h>
#include <app/ReadClient.h>
#include <app/tests/AppTestContext.h>
#include <controller/CHIPDeviceController.h>
#include <controller/CommissioningDelegate.h>
#include <controller/tests/DeviceCommissionerTestAccess.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

using namespace chip;
using namespace chip::app;
using namespace chip::Controller;
using namespace chip::Testing;

namespace {

constexpr NodeId kTestNodeId = 0x12344321;

class FakeDeviceProxy : public DeviceProxy
{
public:
    void Disconnect() override {}
    NodeId GetDeviceId() const override { return kTestNodeId; }
    Messaging::ExchangeManager * GetExchangeManager() const override { return nullptr; }
    chip::Optional<SessionHandle> GetSecureSession() const override { return NullOptional; }

protected:
    bool IsSecureConnected() const override { return false; }
};

// Records how the commissioner completed each stage.
class RecordingCommissioningDelegate : public CommissioningDelegate
{
public:
    CHIP_ERROR SetCommissioningParameters(const CommissioningParameters & params) override
    {
        mParams = params;
        return CHIP_NO_ERROR;
    }
    const CommissioningParameters & GetCommissioningParameters() const override { return mParams; }
    void SetOperationalCredentialsDelegate(OperationalCredentialsDelegate * operationalCredentialsDelegate) override {}
    CHIP_ERROR StartCommissioning(DeviceCommissioner * commissioner, CommissioneeDeviceProxy * proxy) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR CommissioningStepFinished(CHIP_ERROR err, CommissioningReport report) override
    {
        mStepsFinished++;
        mLastStage          = report.stageCompleted;
        mLastError          = err;
        mLastReportReadInfo = report.Is<ReadCommissioningInfo>();
        return CHIP_NO_ERROR;
    }

    CommissioningParameters mParams;
    int mStepsFinished            = 0;
    CommissioningStage mLastStage = CommissioningStage::kError;
    CHIP_ERROR mLastError         = CHIP_NO_ERROR;
    bool mLastReportReadInfo      = false;
};

class TestCommissioningInfoReadFailure : public AppContext
{
protected:
    void SetUp() override
    {
        AppContext::SetUp();
        mAccess.SetCommissioningDelegate(&mDelegate);
        StartLastRead();
    }

    // Puts the last read of kReadCommissioningInfo in flight, so that once it is done the commissioner
    // would go on to parse what it read.
    void StartLastRead()
    {
        mAccess.SetDeviceBeingCommissioned(&mDevice);
        mAccess.SetCommissioningStage(CommissioningStage::kReadCommissioningInfo);
        mAccess.SetAttributeCache(Platform::MakeUnique<ClusterStateCache>(mCommissioner));
        mAccess.SetNoFurtherCommissioningInfoToRead();
        mReadClient = mAccess.StartReadClient(&GetExchangeManager());
    }

    ReadClient::Callback & ReadCallback() { return mCommissioner; }

    FakeDeviceProxy mDevice;
    RecordingCommissioningDelegate mDelegate;
    DeviceCommissioner mCommissioner{};
    DeviceCommissionerTestAccess mAccess{ &mCommissioner };
    ReadClient * mReadClient = nullptr;
};

TEST_F(TestCommissioningInfoReadFailure, FailedReadFailsTheStageWithItsError)
{
    ReadCallback().OnError(CHIP_ERROR_TIMEOUT);
    ReadCallback().OnDone(mReadClient);

    EXPECT_EQ(mDelegate.mStepsFinished, 1);
    EXPECT_EQ(mDelegate.mLastStage, CommissioningStage::kReadCommissioningInfo);
    EXPECT_EQ(mDelegate.mLastError, CHIP_ERROR_TIMEOUT);
    EXPECT_FALSE(mDelegate.mLastReportReadInfo);
}

TEST_F(TestCommissioningInfoReadFailure, CompletedReadIsParsed)
{
    ReadCallback().OnDone(mReadClient);

    EXPECT_EQ(mDelegate.mStepsFinished, 1);
    EXPECT_EQ(mDelegate.mLastStage, CommissioningStage::kReadCommissioningInfo);
    EXPECT_TRUE(mDelegate.mLastReportReadInfo);
}

TEST_F(TestCommissioningInfoReadFailure, FailedReadDoesNotFailTheNextAttempt)
{
    ReadCallback().OnError(CHIP_ERROR_TIMEOUT);
    ReadCallback().OnDone(mReadClient);

    StartLastRead();
    ReadCallback().OnDone(mReadClient);

    EXPECT_EQ(mDelegate.mStepsFinished, 2);
    EXPECT_TRUE(mDelegate.mLastReportReadInfo);
}

} // namespace
