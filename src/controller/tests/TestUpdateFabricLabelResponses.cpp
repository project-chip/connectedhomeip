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

// The fabric label only helps the user tell administrators apart, so the device rejecting it
// (LabelConflict, or any failure) must not fail commissioning.

#include <pw_unit_test/framework.h>

#include <app/DeviceProxy.h>
#include <controller/CHIPDeviceController.h>
#include <controller/CommissioningDelegate.h>
#include <controller/DevicePairingDelegate.h>
#include <controller/tests/DeviceCommissionerTestAccess.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <transport/GroupSession.h>

#include <clusters/OperationalCredentials/Commands.h>

using namespace chip;
using namespace chip::app::Clusters;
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

// Hands out a group session, which InvokeCommandRequest refuses before sending anything.
class UnsendableDeviceProxy : public FakeDeviceProxy
{
public:
    chip::Optional<SessionHandle> GetSecureSession() const override { return MakeOptional<SessionHandle>(mGroupSession); }

private:
    mutable Transport::IncomingGroupSession mGroupSession{ 1, 1, kTestNodeId };
};

// The commissioning delegate is left unset, so the flow stops after the pairing delegate sees the stage outcome.
class MockPairingDelegate : public DevicePairingDelegate
{
public:
    void OnCommissioningStatusUpdate(PeerId peerId, CommissioningStage stageCompleted, CHIP_ERROR error) override
    {
        mStatusUpdateCount++;
        mLastStageCompleted = stageCompleted;
        mLastError          = error;
    }

    int mStatusUpdateCount                 = 0;
    CommissioningStage mLastStageCompleted = CommissioningStage::kError;
    CHIP_ERROR mLastError                  = CHIP_ERROR_INTERNAL;
};

class TestUpdateFabricLabelResponses : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(chip::Platform::MemoryInit()); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

protected:
    void SetUp() override
    {
        mCommissioner.RegisterPairingDelegate(&mDelegate);
        mAccess.SetCommissioningStage(CommissioningStage::kUpdateFabricLabel);
        mAccess.SetDeviceBeingCommissioned(&mDevice);
    }

    void ExpectStageSucceeded()
    {
        ASSERT_EQ(mDelegate.mStatusUpdateCount, 1);
        EXPECT_EQ(mDelegate.mLastStageCompleted, CommissioningStage::kUpdateFabricLabel);
        EXPECT_SUCCESS(mDelegate.mLastError);
    }

    FakeDeviceProxy mDevice;
    UnsendableDeviceProxy mUnsendableDevice;
    MockPairingDelegate mDelegate;
    DeviceCommissioner mCommissioner{};
    DeviceCommissionerTestAccess mAccess{ &mCommissioner };
};

TEST_F(TestUpdateFabricLabelResponses, OkCompletesTheStage)
{
    OperationalCredentials::Commands::NOCResponse::DecodableType data;
    data.statusCode = OperationalCredentials::NodeOperationalCertStatusEnum::kOk;
    DeviceCommissionerTestAccess::OnUpdateFabricLabelResponse(&mCommissioner, data);
    ExpectStageSucceeded();
}

TEST_F(TestUpdateFabricLabelResponses, LabelConflictDoesNotFailCommissioning)
{
    OperationalCredentials::Commands::NOCResponse::DecodableType data;
    data.statusCode = OperationalCredentials::NodeOperationalCertStatusEnum::kLabelConflict;
    DeviceCommissionerTestAccess::OnUpdateFabricLabelResponse(&mCommissioner, data);
    ExpectStageSucceeded();
}

TEST_F(TestUpdateFabricLabelResponses, FailureDoesNotFailCommissioning)
{
    DeviceCommissionerTestAccess::OnUpdateFabricLabelFailure(&mCommissioner, CHIP_IM_GLOBAL_STATUS(InvalidCommand));
    ExpectStageSucceeded();
}

TEST_F(TestUpdateFabricLabelResponses, SendFailureDoesNotFailCommissioning)
{
    CommissioningParameters params;
    params.SetFabricLabel("label"_span);
    mCommissioner.PerformCommissioningStep(&mUnsendableDevice, CommissioningStage::kUpdateFabricLabel, params, nullptr,
                                           kRootEndpointId, NullOptional);
    ExpectStageSucceeded();
}

} // namespace
