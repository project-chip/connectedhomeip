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

// What the commissioner does when an automatic CASE retry is about to run during the
// kFindOperational* stages, depending on whether the commissionee's fail-safe can still be
// extended over its PASE session.

#include <pw_unit_test/framework.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/DeviceProxy.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/reporting/ReportSchedulerImpl.h>
#include <app/tests/AppTestContext.h>
#include <controller/CHIPDeviceController.h>
#include <controller/CHIPDeviceControllerSystemState.h>
#include <controller/CommissioneeDeviceProxy.h>
#include <controller/CommissioningDelegate.h>
#include <controller/tests/DeviceCommissionerTestAccess.h>
#include <credentials/GroupDataProviderImpl.h>
#include <lib/core/CHIPCallback.h>
#include <lib/core/StringBuilderAdapters.h>
#include <platform/DefaultTimerDelegate.h>
#include <protocols/bdx/BdxTransferServer.h>
#include <protocols/secure_channel/SimpleSessionResumptionStorage.h>
#include <protocols/secure_channel/UnsolicitedStatusHandler.h>

#include <new>

using namespace chip;
using namespace chip::Controller;
using namespace chip::Testing;

namespace {

constexpr NodeId kTestNodeId  = 0x12344321;
constexpr NodeId kOtherNodeId = 0x43211234;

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
        mLastStage = report.stageCompleted;
        mLastError = err;
        return CHIP_NO_ERROR;
    }

    CommissioningParameters mParams;
    int mStepsFinished            = 0;
    CommissioningStage mLastStage = CommissioningStage::kError;
    CHIP_ERROR mLastError         = CHIP_NO_ERROR;
};

// The session setup pool of the CASESessionManager under test: a real pool that also records
// which session setups were released.
class RecordingSessionSetupPool : public OperationalSessionSetupPoolDelegate
{
public:
    explicit RecordingSessionSetupPool(OperationalSessionSetupPoolDelegate & pool) : mPool(pool) {}

    OperationalSessionSetup * Allocate(const CASEClientInitParams & params, CASEClientPoolDelegate * clientPool,
                                       ScopedNodeId peerId, OperationalSessionReleaseDelegate * releaseDelegate) override
    {
        return mPool.Allocate(params, clientPool, peerId, releaseDelegate);
    }
    void Release(OperationalSessionSetup * setup) override
    {
        mReleaseCount++;
        mLastReleasedPeer = setup->GetPeerId();
        mPool.Release(setup);
    }
    OperationalSessionSetup * FindSessionSetup(ScopedNodeId peerId, bool forAddressUpdate) override
    {
        return mPool.FindSessionSetup(peerId, forAddressUpdate);
    }
    void ReleaseAllSessionSetupsForFabric(FabricIndex fabricIndex) override { mPool.ReleaseAllSessionSetupsForFabric(fabricIndex); }
    void ReleaseAllSessionSetup() override { mPool.ReleaseAllSessionSetup(); }

    int mReleaseCount = 0;
    ScopedNodeId mLastReleasedPeer;

private:
    OperationalSessionSetupPoolDelegate & mPool;
};

// A controller system state over the messaging context's stack, with a real CASESessionManager.
// The tests use only its system layer and CASESessionManager; the other members exist because
// DeviceControllerSystemState requires them.
//
// The DeviceControllerSystemState is never destroyed: its destructor shuts down the whole stack and
// deletes its members as though it owned them. It holds nothing that needs destroying.
class ControllerSystemStateForTest
{
public:
    ControllerSystemStateForTest() : mReportScheduler(&mTimerDelegate), mRecordingPool(mSessionSetupPool) {}

    CHIP_ERROR Init(MessagingContext & context, Inet::EndPointManager<Inet::UDPEndPoint> * udpEndPointManager)
    {
        mCASEInitParams.sessionManager           = &context.GetSecureSessionManager();
        mCASEInitParams.sessionResumptionStorage = &mSessionResumptionStorage;
        mCASEInitParams.exchangeMgr              = &context.GetExchangeManager();
        mCASEInitParams.fabricTable              = &context.GetFabricTable();
        mCASEInitParams.groupDataProvider        = &mGroupDataProvider;

        CASESessionManagerConfig config;
        config.sessionInitParams = mCASEInitParams;
        config.clientPool        = &mCASEClientPool;
        config.sessionSetupPool  = &mRecordingPool;
        ReturnErrorOnFailure(mCASESessionManager.Init(&context.GetSystemLayer(), config));

        DeviceControllerSystemStateParams params;
        params.systemLayer                      = &context.GetSystemLayer();
        params.udpEndPointManager               = udpEndPointManager;
        params.fabricTable                      = &context.GetFabricTable();
        params.groupDataProvider                = &mGroupDataProvider;
        params.sessionKeystore                  = &context.GetSessionKeystore();
        params.externalSessionResumptionStorage = &mSessionResumptionStorage;
        params.transportMgr                     = &mTransportMgr;
        params.sessionMgr                       = &context.GetSecureSessionManager();
        params.unsolicitedStatusHandler         = &mUnsolicitedStatusHandler;
        params.exchangeMgr                      = &context.GetExchangeManager();
        params.messageCounterManager            = &context.GetMessageCounterManager();
        params.bdxTransferServer                = &mBDXTransferServer;
        params.caseSessionManager               = &mCASESessionManager;
        params.sessionSetupPool                 = &mSessionSetupPool;
        params.caseClientPool                   = &mCASEClientPool;
        params.timerDelegate                    = &mTimerDelegate;
        params.reportScheduler                  = &mReportScheduler;
        mSystemState                            = new (&mSystemStateStorage) DeviceControllerSystemState(std::move(params));
        mExchangeMgr                            = &context.GetExchangeManager();
        return CHIP_NO_ERROR;
    }

    void Shutdown()
    {
        mSessionSetupPool.ReleaseAllSessionSetup();
        mCASESessionManager.Shutdown();
        mExchangeMgr->GetReliableMessageMgr()->RegisterSessionUpdateDelegate(nullptr);
        mSystemState = nullptr;
    }

    // Starts a CASE session setup for the peer, as FindOrEstablishSession does, without connecting.
    OperationalSessionSetup * AddSessionSetup(const ScopedNodeId & peer)
    {
        return mRecordingPool.Allocate(mCASEInitParams, &mCASEClientPool, peer, &mCASESessionManager);
    }

    OperationalSessionSetup * FindSessionSetup(const ScopedNodeId & peer)
    {
        return mSessionSetupPool.FindSessionSetup(peer, false);
    }

    DeviceControllerSystemState * Get() { return mSystemState; }
    RecordingSessionSetupPool & Releases() { return mRecordingPool; }

private:
    app::DefaultTimerDelegate mTimerDelegate;
    app::reporting::ReportSchedulerImpl mReportScheduler;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    SimpleSessionResumptionStorage mSessionResumptionStorage;
    DeviceTransportMgr mTransportMgr;
    Protocols::SecureChannel::UnsolicitedStatusHandler mUnsolicitedStatusHandler;
    bdx::BDXTransferServer mBDXTransferServer;
    DeviceControllerSystemStateParams::SessionSetupPool mSessionSetupPool;
    DeviceControllerSystemStateParams::CASEClientPool mCASEClientPool;
    RecordingSessionSetupPool mRecordingPool;
    CASEClientInitParams mCASEInitParams;
    CASESessionManager mCASESessionManager;
    Messaging::ExchangeManager * mExchangeMgr = nullptr;
    alignas(DeviceControllerSystemState) unsigned char mSystemStateStorage[sizeof(DeviceControllerSystemState)];
    DeviceControllerSystemState * mSystemState = nullptr;
};

#if CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

class TestCASERetryFailSafe : public AppContext
{
protected:
    void SetUp() override
    {
        AppContext::SetUp();
        ASSERT_EQ(mSystemState.Init(*this, GetIOContext().GetUDPEndPointManager()), CHIP_NO_ERROR);
        mAccess.SetSystemState(mSystemState.Get());
        mAccess.SetCommissioningDelegate(&mDelegate);
        mAccess.SetCommissioningStage(CommissioningStage::kFindOperationalForStayActive);

        // Registered as FindOrEstablishSession registers them. The session setup keeps
        // notifying its retry handler, and so keeps retrying for it, for as long as the
        // handler stays registered and the setup is not released.
        mConnectedHandlers.Enqueue(mAccess.CASEConnectedCallback());
        mFailureHandlers.Enqueue(mAccess.CASEFailureCallback());
        auto * setup = mSystemState.AddSessionSetup(kPeer);
        ASSERT_NE(setup, nullptr);
        setup->AddRetryHandler(&mAccess.CASERetryCallback());
    }

    void TearDown() override
    {
        if (mCommissionee != nullptr)
        {
            mAccess.ReleaseCommissionee(mCommissionee);
            mCommissionee = nullptr;
        }
        if (mOtherCommissionee != nullptr)
        {
            mAccess.ReleaseCommissionee(mOtherCommissionee);
            mOtherCommissionee = nullptr;
        }
        mConnectedHandlers.Clear();
        mFailureHandlers.Clear();
        GetLoopback().Reset();
        mAccess.SetSystemState(nullptr);
        mSystemState.Shutdown();
        AppContext::TearDown();
    }

    // Puts a commissionee in the pool whose PASE session is still held but can no longer carry
    // messages, as after the PASE transport (e.g. BLE) has gone away.
    void AddCommissioneeWithInactivePASESession()
    {
        AddCommissioneeWithInactivePASESession(kTestNodeId, GetSessionBobToAlice(), mCommissionee);
    }

    // Puts a commissionee in the pool whose PASE session is active.
    void AddCommissioneeWithActivePASESession()
    {
        SessionHandle pase = GetSessionBobToAlice();
        ASSERT_TRUE(pase->AsSecureSession()->IsPASESession());
        mCommissionee = mAccess.AddCommissionee(kTestNodeId, &GetSecureSessionManager(), &GetExchangeManager(), pase);
        ASSERT_NE(mCommissionee, nullptr);
        ASSERT_TRUE(pase->IsActiveSession());
    }

    // Ends the commissionee's PASE session, as when its transport goes away, failing any exchange on it.
    void LosePASESession()
    {
        auto pase = mCommissionee->GetSecureSession();
        ASSERT_TRUE(pase.HasValue());
        pase.Value()->AsSecureSession()->MarkForEviction();
    }

    void AddCommissioneeWithInactivePASESession(NodeId nodeId, SessionHandle pase, CommissioneeDeviceProxy *& commissionee)
    {
        ASSERT_TRUE(pase->AsSecureSession()->IsPASESession());
        commissionee = mAccess.AddCommissionee(nodeId, &GetSecureSessionManager(), &GetExchangeManager(), pase);
        ASSERT_NE(commissionee, nullptr);
        pase->AsSecureSession()->MarkAsDefunct();
        ASSERT_FALSE(pase->IsActiveSession());
        ASSERT_TRUE(commissionee->GetSecureSession().HasValue());
    }

    // Delivers the notification the session setup sends before each retry, as its notification
    // loop does: the call returns before the loop does.
    void NotifyRetry() { NotifyRetry(kPeer); }
    void NotifyRetry(const ScopedNodeId & peer, CHIP_ERROR caseError = CHIP_ERROR_TIMEOUT)
    {
        mAccess.NotifyCASERetry(peer, caseError, System::Clock::Seconds16(30));
    }

    bool RetriesAreWaitedFor() { return mAccess.CASERetryCallback().IsRegistered(); }

    void ExpectStageFailedAndRetriesReleased(CHIP_ERROR caseError = CHIP_ERROR_TIMEOUT)
    {
        EXPECT_EQ(mDelegate.mStepsFinished, 1);
        EXPECT_EQ(mDelegate.mLastStage, CommissioningStage::kFindOperationalForStayActive);
        EXPECT_EQ(mDelegate.mLastError, caseError);
        EXPECT_FALSE(RetriesAreWaitedFor());
        EXPECT_TRUE(mConnectedHandlers.IsEmpty());
        EXPECT_TRUE(mFailureHandlers.IsEmpty());

        // Not released while the session setup is still notifying...
        EXPECT_EQ(mSystemState.Releases().mReleaseCount, 0);
        EXPECT_NE(mSystemState.FindSessionSetup(kPeer), nullptr);

        // ...but once it is done.
        DrainAndServiceIO();
        EXPECT_EQ(mSystemState.Releases().mReleaseCount, 1);
        EXPECT_TRUE(mSystemState.Releases().mLastReleasedPeer == kPeer);
        EXPECT_EQ(mSystemState.FindSessionSetup(kPeer), nullptr);
    }

    void ExpectStageOpenAndRetriesScheduled()
    {
        EXPECT_EQ(mDelegate.mStepsFinished, 0);
        EXPECT_TRUE(RetriesAreWaitedFor());
        DrainAndServiceIO();
        EXPECT_EQ(mSystemState.Releases().mReleaseCount, 0);
        EXPECT_NE(mSystemState.FindSessionSetup(kPeer), nullptr);
    }

    static inline const ScopedNodeId kPeer{ kTestNodeId, kUndefinedFabricIndex };
    static inline const ScopedNodeId kOtherPeer{ kOtherNodeId, kUndefinedFabricIndex };

    // A CASE error distinct from the CHIP_ERROR_TIMEOUT a lost re-arm fails with.
    static inline const CHIP_ERROR kCASEError = CHIP_ERROR_BUSY;

    struct DeviceBeingCommissioned : public DeviceProxy
    {
        explicit DeviceBeingCommissioned(NodeId nodeId = kTestNodeId) : mNodeId(nodeId) {}
        void Disconnect() override {}
        NodeId GetDeviceId() const override { return mNodeId; }
        NodeId mNodeId;
        Messaging::ExchangeManager * GetExchangeManager() const override { return nullptr; }
        chip::Optional<SessionHandle> GetSecureSession() const override { return NullOptional; }

    protected:
        bool IsSecureConnected() const override { return false; }
    };

    ControllerSystemStateForTest mSystemState;
    DeviceBeingCommissioned mDevice;
    DeviceBeingCommissioned mOtherDevice{ kOtherNodeId };
    RecordingCommissioningDelegate mDelegate;
    DeviceCommissioner mCommissioner{};
    DeviceCommissionerTestAccess mAccess{ &mCommissioner };
    CommissioneeDeviceProxy * mCommissionee      = nullptr;
    CommissioneeDeviceProxy * mOtherCommissionee = nullptr;
    Callback::TypedCallbackDeque<OnDeviceConnected> mConnectedHandlers;
    Callback::TypedCallbackDeque<OnDeviceConnectionFailure> mFailureHandlers;
};

// The fail-safe can only be re-armed over the commissionee's PASE session. Once that session
// cannot carry the ArmFailSafe, the fail-safe will expire before the next retries, so they
// cannot succeed: the commissioner must give up on CASE, failing the stage with the CASE error,
// instead of waiting for the remaining attempts to run out.
TEST_F(TestCASERetryFailSafe, RetryWithInactivePASESessionFailsTheStage)
{
    AddCommissioneeWithInactivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);

    NotifyRetry();

    ExpectStageFailedAndRetriesReleased();
}

// With no commissionee, commissioning has presumably been canceled and already cleaned up the
// stage, so the notification is ignored.
TEST_F(TestCASERetryFailSafe, RetryWithoutCommissioneeLeavesTheStageOpen)
{
    mAccess.SetDeviceBeingCommissioned(&mDevice);

    NotifyRetry();

    ExpectStageOpenAndRetriesScheduled();
}

// Without concurrent connection support the PASE channel is gone by design once we are on the
// operational network, so the fail-safe is not re-armed and retries go on regardless of the
// state of the PASE session.
TEST_F(TestCASERetryFailSafe, RetryWithoutConcurrentConnectionKeepsRetrying)
{
    mDelegate.mParams.SetSupportsConcurrentConnection(false);
    AddCommissioneeWithInactivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);

    NotifyRetry();

    ExpectStageOpenAndRetriesScheduled();
}

// The same when the commissionee no longer holds any PASE session. Kept last: without the fix,
// this path aborts, and the tests after it would not run.
TEST_F(TestCASERetryFailSafe, RetryWithoutPASESessionFailsTheStage)
{
    mCommissionee = mAccess.AddCommissionee(kTestNodeId, &GetSecureSessionManager(), &GetExchangeManager());
    ASSERT_NE(mCommissionee, nullptr);
    ASSERT_FALSE(mCommissionee->GetSecureSession().HasValue());
    mAccess.SetDeviceBeingCommissioned(mCommissionee);

    NotifyRetry();

    ExpectStageFailedAndRetriesReleased();
}

// The fail-safe re-arm can also fail to go out over a PASE session that is still active, as when
// its BLE connection has already closed and sending fails with CHIP_ERROR_INCORRECT_STATE. The
// fail-safe cannot be extended then either, so the commissioner gives up the same way.
TEST_F(TestCASERetryFailSafe, RetryWithFailingPASETransportFailsTheStage)
{
    AddCommissioneeWithActivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);
    GetLoopback().mMessageSendError = CHIP_ERROR_INCORRECT_STATE;

    NotifyRetry();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 0u);
    ExpectStageFailedAndRetriesReleased();
}

// The re-arm goes out, then fails because the PASE session is lost before its response arrives:
// the commissioner gives up once the failure arrives.
TEST_F(TestCASERetryFailSafe, RearmFailureAfterRetryFailsTheStage)
{
    AddCommissioneeWithActivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);
    GetLoopback().mNumMessagesToDrop = 1;

    NotifyRetry(kPeer, kCASEError);
    ASSERT_EQ(GetLoopback().mDroppedMessageCount, 1u); // the re-arm went out
    ASSERT_EQ(mDelegate.mStepsFinished, 0);

    LosePASESession();

    ExpectStageFailedAndRetriesReleased(kCASEError);
}

// A re-arm failure that arrives once the commissioner has moved past the stage it was sent in is
// about a retry that no longer matters, so it must not fail whatever stage is now current.
TEST_F(TestCASERetryFailSafe, RearmFailureAfterTheStageMovedOnDoesNotGiveUp)
{
    AddCommissioneeWithActivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);
    GetLoopback().mNumMessagesToDrop = 1;

    NotifyRetry(kPeer, kCASEError);
    ASSERT_EQ(GetLoopback().mDroppedMessageCount, 1u);
    mAccess.SetCommissioningStage(CommissioningStage::kSendComplete);

    LosePASESession();

    ExpectStageOpenAndRetriesScheduled();
}

// The same when the commissioner is now commissioning another node in the same stage.
TEST_F(TestCASERetryFailSafe, RearmFailureForAnotherPeerDoesNotGiveUp)
{
    AddCommissioneeWithActivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);
    GetLoopback().mNumMessagesToDrop = 1;

    NotifyRetry(kPeer, kCASEError);
    ASSERT_EQ(GetLoopback().mDroppedMessageCount, 1u);
    mAccess.SetDeviceBeingCommissioned(&mOtherDevice);

    LosePASESession();

    ExpectStageOpenAndRetriesScheduled();
}

// The commissioner keeps one deferred release. Giving up on a second peer before the first
// peer's release has run must not lose the first: it is released right away instead.
TEST_F(TestCASERetryFailSafe, SecondGiveUpReleasesThePendingSessionSetupFirst)
{
    AddCommissioneeWithInactivePASESession();
    mAccess.SetDeviceBeingCommissioned(mCommissionee);
    NotifyRetry(kPeer);
    ASSERT_EQ(mDelegate.mStepsFinished, 1);
    ASSERT_EQ(mSystemState.Releases().mReleaseCount, 0);

    // Before the first release runs, a commissioning of another node gives up on CASE too.
    auto * otherSetup = mSystemState.AddSessionSetup(kOtherPeer);
    ASSERT_NE(otherSetup, nullptr);
    otherSetup->AddRetryHandler(&mAccess.CASERetryCallback());
    AddCommissioneeWithInactivePASESession(kOtherNodeId, GetSessionAliceToBob(), mOtherCommissionee);
    mAccess.SetCommissioningStage(CommissioningStage::kFindOperationalForStayActive);
    mAccess.SetDeviceBeingCommissioned(mOtherCommissionee);
    NotifyRetry(kOtherPeer);

    EXPECT_EQ(mDelegate.mStepsFinished, 2);
    EXPECT_EQ(mDelegate.mLastError, CHIP_ERROR_TIMEOUT);
    EXPECT_FALSE(RetriesAreWaitedFor());

    // The first peer's setup is released now, once...
    EXPECT_EQ(mSystemState.Releases().mReleaseCount, 1);
    EXPECT_TRUE(mSystemState.Releases().mLastReleasedPeer == kPeer);
    EXPECT_EQ(mSystemState.FindSessionSetup(kPeer), nullptr);
    // ...while the second peer's is still notifying.
    EXPECT_NE(mSystemState.FindSessionSetup(kOtherPeer), nullptr);

    // The second peer's setup is released once the notification is done, once.
    DrainAndServiceIO();
    EXPECT_EQ(mSystemState.Releases().mReleaseCount, 2);
    EXPECT_TRUE(mSystemState.Releases().mLastReleasedPeer == kOtherPeer);
    EXPECT_EQ(mSystemState.FindSessionSetup(kOtherPeer), nullptr);
    EXPECT_EQ(mSystemState.FindSessionSetup(kPeer), nullptr);

    DrainAndServiceIO();
    EXPECT_EQ(mSystemState.Releases().mReleaseCount, 2);
}

#endif // CHIP_DEVICE_CONFIG_ENABLE_AUTOMATIC_CASE_RETRIES

} // namespace
