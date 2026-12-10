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

#include <EnergyEvseDelegateImpl.h>
#include <EnergyEvseManager.h>
#include <app/ConcreteAttributePath.h>
#include <app/DefaultSafeAttributePersistenceProvider.h>
#include <app/SafeAttributePersistenceProvider.h>
#include <app/clusters/energy-evse-server/EvseStorage.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <gtest/gtest.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <system/RAIIMockClock.h>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::EnergyEvse;
using chip::Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kEndpointId              = 1;
constexpr int64_t kCircuitCapacity_mA         = 32000;
constexpr int64_t kMinimumCurrent_mA          = 6000;
constexpr int64_t kMaximumChargeCurrent_mA    = 20000;
constexpr int64_t kMaximumDischargeCurrent_mA = 16000;

// Records every State reported to the application, to check for transient states
void RecordStateChange(const EVSECbInfo * cb, intptr_t arg)
{
    if (cb->type == EVSECallbackType::StateChanged)
    {
        reinterpret_cast<std::vector<StateEnum> *>(arg)->push_back(cb->StateChange.state);
    }
}

struct MeterReadings
{
    int64_t imported = 0;
    int64_t exported = 0;
};

void ProvideMeterReadings(const EVSECbInfo * cb, intptr_t arg)
{
    if (cb->type == EVSECallbackType::EnergyMeterReadingRequested)
    {
        const auto * readings = reinterpret_cast<const MeterReadings *>(arg);
        *cb->EnergyMeterReadingRequest.energyMeterValuePtr =
            (cb->EnergyMeterReadingRequest.meterType == ChargingDischargingType::kCharging) ? readings->imported
                                                                                            : readings->exported;
    }
}

constexpr EventId kStarted = Events::EnergyTransferStarted::Id;
constexpr EventId kStopped = Events::EnergyTransferStopped::Id;

class ControllableRealTimeClock : public System::Clock::Internal::RAIIMockClock
{
public:
    struct ReadStep
    {
        CHIP_ERROR error                                = CHIP_NO_ERROR;
        System::Clock::Milliseconds64 advanceBeforeRead = System::Clock::kZero;
    };

    CHIP_ERROR readError = CHIP_NO_ERROR;
    std::vector<ReadStep> scriptedReads;
    size_t readIndex = 0;
    size_t readCount = 0;

    CHIP_ERROR GetClock_RealTime(System::Clock::Microseconds64 & value) override
    {
        ReturnErrorOnFailure(ApplyReadStep());
        return RAIIMockClock::GetClock_RealTime(value);
    }

    CHIP_ERROR GetClock_RealTimeMS(System::Clock::Milliseconds64 & value) override
    {
        ReturnErrorOnFailure(ApplyReadStep());
        return RAIIMockClock::GetClock_RealTimeMS(value);
    }

private:
    CHIP_ERROR ApplyReadStep()
    {
        ++readCount;
        if (readIndex < scriptedReads.size())
        {
            const ReadStep step = scriptedReads[readIndex++];
            if (step.advanceBeforeRead != System::Clock::kZero)
            {
                AdvanceRealTime(step.advanceBeforeRead);
            }
            return step.error;
        }
        return readError;
    }
};

class PendingTimerDelegate : public TimerDelegateMock
{
public:
    CHIP_ERROR startError              = CHIP_NO_ERROR;
    System::Clock::Timeout lastTimeout = System::Clock::kZero;

    CriticalFailure StartTimer(TimerContext * context, System::Clock::Timeout timeout) override
    {
        if (startError != CHIP_NO_ERROR)
        {
            mPendingContext = nullptr;
            return startError;
        }
        mPendingContext = context;
        lastTimeout     = timeout;
        return TimerDelegateMock::StartTimer(context, timeout);
    }

    void CancelTimer(TimerContext * context) override
    {
        mPendingContext = nullptr;
        TimerDelegateMock::CancelTimer(context);
    }

    bool HasPendingTimer() const { return mPendingContext != nullptr; }

private:
    TimerContext * mPendingContext = nullptr;
};

class TestEnergyEvseDelegate : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestEnergyEvseDelegate() :
        mDelegate(mTargetsDelegate, mTimerDelegate),
        mInstance(kEndpointId, mDelegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                  BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                  EnergyEvseCluster::OptionalCommandSet())
    {}

    void SetUp() override
    {
        ASSERT_SUCCESS(mClusterContext.AttributePersistenceProvider().Init(&mStorage));
        mProvider.Init(mClusterContext.AttributePersistenceProvider(), kEndpointId);

        mDelegate.SetInstance(&mInstance);
        ASSERT_SUCCESS(mInstance.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_EQ(mDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    }

    void TearDown() override
    {
        mDelegate.CancelActiveTimers();
        mInstance.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        mDelegate.SetInstance(nullptr);
    }

protected:
    // The EnergyTransferStarted/Stopped events logged so far, in order
    std::vector<EventId> TransferEvents()
    {
        while (auto event = mClusterContext.EventsGenerator().GetNextEvent())
        {
            const EventId id = event->eventOptions.mPath.mEventId;
            if (id == kStarted || id == kStopped)
            {
                mTransferEvents.push_back(id);
            }
        }
        return mTransferEvents;
    }

    ConcreteAttributePath Path(AttributeId id) { return ConcreteAttributePath(kEndpointId, EnergyEvse::Id, id); }

    std::string PoisonKey(AttributeId id)
    {
        return DefaultStorageKeyAllocator::AttributeValue(kEndpointId, EnergyEvse::Id, id).KeyName();
    }

    template <typename T>
    CHIP_ERROR ReadPersisted(AttributeId id, T & value)
    {
        return mProvider.ReadScalarValue(id, value);
    }

    template <typename T>
    void WritePersisted(AttributeId id, T value)
    {
        ASSERT_EQ(mProvider.WriteScalarValue(id, value), CHIP_NO_ERROR);
    }

    // Plugs in an EV with demand and enables charging indefinitely, leaving the EVSE in kPluggedInCharging
    void StartCharging()
    {
        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
        ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);
        ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    }

    void ExpectHardwareLimitClockRecovery(bool charging, bool expires)
    {
        ControllableRealTimeClock clock;
        ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
        uint32_t now;
        ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
        mMeterReadings = { 1000, 2000 };
        ASSERT_EQ(mDelegate.HwRegisterEvseCallbackHandler(ProvideMeterReadings, reinterpret_cast<intptr_t>(&mMeterReadings)),
                  Status::Success);
        ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
        const auto deadline = DataModel::MakeNullable(now + 3600);
        ASSERT_EQ(charging ? mDelegate.EnableCharging(deadline, kMinimumCurrent_mA, kMaximumChargeCurrent_mA)
                           : mDelegate.EnableDischarging(deadline, kMaximumDischargeCurrent_mA),
                  Status::Success);
        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
        ASSERT_EQ(mInstance.GetState(), charging ? StateEnum::kPluggedInCharging : StateEnum::kPluggedInDischarging);
        ASSERT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
        ASSERT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(),
                  charging ? kMaximumChargeCurrent_mA : kMaximumDischargeCurrent_mA);

        clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
        ASSERT_EQ(charging ? mDelegate.HwSetMaxHardwareChargeCurrentLimit(12000)
                           : mDelegate.HwSetMaxHardwareDischargeCurrentLimit(12000),
                  Status::Success);
        EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), 0);
        mTimerDelegate.AdvanceClock(System::Clock::Seconds32(20));
        ASSERT_EQ(charging ? mDelegate.HwSetMaxHardwareChargeCurrentLimit(8000)
                           : mDelegate.HwSetMaxHardwareDischargeCurrentLimit(8000),
                  Status::Success);
        EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), 0);

        clock.AdvanceRealTime(System::Clock::Seconds32(expires ? 3601 : 30));
        clock.readError = CHIP_NO_ERROR;
        mTimerDelegate.AdvanceClock(System::Clock::Seconds32(10));
        EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), expires ? 0 : 8000);
        EXPECT_EQ(mInstance.GetSupplyState(),
                  expires ? SupplyStateEnum::kDisabled
                          : (charging ? SupplyStateEnum::kChargingEnabled : SupplyStateEnum::kDischargingEnabled));
        EXPECT_EQ(TransferEvents(), expires ? (std::vector<EventId>{ kStarted, kStopped }) : (std::vector<EventId>{ kStarted }));
    }

    void ExpectSingleClockObservationInTimeout(bool charging, bool firstReadFails)
    {
        ControllableRealTimeClock clock;
        ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
        uint32_t now;
        ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
        ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));

        const auto deadline = DataModel::MakeNullable(now + 3600);
        ASSERT_EQ(charging ? mDelegate.EnableCharging(deadline, kMinimumCurrent_mA, kMaximumChargeCurrent_mA)
                           : mDelegate.EnableDischarging(deadline, kMaximumDischargeCurrent_mA),
                  Status::Success);

        clock.readCount = 0;
        if (firstReadFails)
        {
            clock.scriptedReads = { { CHIP_ERROR_REAL_TIME_NOT_SYNCED }, { CHIP_NO_ERROR } };
        }
        else
        {
            clock.scriptedReads = { { CHIP_NO_ERROR }, { CHIP_ERROR_REAL_TIME_NOT_SYNCED } };
        }

        EXPECT_EQ(mDelegate.ScheduleCheckOnEnabledTimeout(), Status::Success);
        EXPECT_EQ(clock.readCount, 1u);
        EXPECT_TRUE(mTimerDelegate.HasPendingTimer());

        const int64_t expectedLimit = charging ? kMaximumChargeCurrent_mA : kMaximumDischargeCurrent_mA;
        if (firstReadFails)
        {
            EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), 0);
            EXPECT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(30));

            mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
            EXPECT_EQ(clock.readCount, 2u);
            EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), expectedLimit);
            EXPECT_TRUE(mTimerDelegate.HasPendingTimer());
            EXPECT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(3600));
        }
        else
        {
            EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), expectedLimit);
            EXPECT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(3600));
        }
    }

    void ExpectDemandClockFailureRecoversWithoutPostponingTimer(bool charging, bool shortenExistingTimer)
    {
        ControllableRealTimeClock clock;
        ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
        uint32_t now;
        ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
        ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);

        const auto deadline = DataModel::MakeNullable(now + 3600);
        ASSERT_EQ(charging ? mDelegate.EnableCharging(deadline, kMinimumCurrent_mA, kMaximumChargeCurrent_mA)
                           : mDelegate.EnableDischarging(deadline, kMaximumDischargeCurrent_mA),
                  Status::Success);

        clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
        if (shortenExistingTimer)
        {
            ASSERT_EQ(mDelegate.ScheduleCheckOnEnabledTimeout(), Status::Success);
            ASSERT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(30));
            mTimerDelegate.AdvanceClock(System::Clock::Seconds32(20));
        }

        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
        EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
        EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), 0);
        EXPECT_TRUE(TransferEvents().empty());
        ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

        clock.readError = CHIP_NO_ERROR;
        mTimerDelegate.AdvanceClock(System::Clock::Seconds32(shortenExistingTimer ? 10 : 30));
        EXPECT_EQ(mInstance.GetState(), charging ? StateEnum::kPluggedInCharging : StateEnum::kPluggedInDischarging);
        EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(),
                  charging ? kMaximumChargeCurrent_mA : kMaximumDischargeCurrent_mA);
        EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
    }

    void ExpectExpiredDemandRaceDoesNotStartTransfer(bool charging)
    {
        ControllableRealTimeClock clock;
        ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
        uint32_t now;
        ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
        ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);

        const auto deadline = DataModel::MakeNullable(now + 5);
        ASSERT_EQ(charging ? mDelegate.EnableCharging(deadline, kMinimumCurrent_mA, kMaximumChargeCurrent_mA)
                           : mDelegate.EnableDischarging(deadline, kMaximumDischargeCurrent_mA),
                  Status::Success);
        clock.AdvanceRealTime(System::Clock::Seconds32(5));

        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
        EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
        EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
        EXPECT_EQ(charging ? mInstance.GetMaximumChargeCurrent() : mInstance.GetMaximumDischargeCurrent(), 0);
        EXPECT_TRUE(TransferEvents().empty());
    }

    void ExpectSessionStartWriteFailure(StateEnum hardwareState)
    {
        const auto previousSessionId = mInstance.GetSessionID();
        const auto nextSessionId     = previousSessionId.IsNull() ? 0u : previousSessionId.Value() + 1;
        ASSERT_SUCCESS(mInstance.SetSessionDuration(DataModel::MakeNullable(uint32_t(123))));
        ASSERT_SUCCESS(mInstance.SetSessionEnergyCharged(DataModel::MakeNullable(int64_t(456))));
        ASSERT_SUCCESS(mInstance.SetSessionEnergyDischarged(DataModel::MakeNullable(int64_t(789))));
        mStorage.AddPoisonKey(PoisonKey(Attributes::SessionID::Id), -1, 0);

        for (unsigned attempt = 0; attempt < 2; ++attempt)
        {
            EXPECT_EQ(mDelegate.HwSetState(hardwareState), Status::Failure);
            EXPECT_EQ(mInstance.GetState(), StateEnum::kNotPluggedIn);
            EXPECT_EQ(mInstance.GetSessionID(), previousSessionId);
            EXPECT_EQ(mInstance.GetSessionDuration(), DataModel::MakeNullable(uint32_t(123)));
            EXPECT_EQ(mInstance.GetSessionEnergyCharged(), DataModel::MakeNullable(int64_t(456)));
            EXPECT_EQ(mInstance.GetSessionEnergyDischarged(), DataModel::MakeNullable(int64_t(789)));
            EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
            if (attempt == 0)
            {
                EXPECT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
                EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
            }
        }

        mStorage.ClearPoisonKeys();
        ASSERT_EQ(mDelegate.HwSetState(hardwareState), Status::Success);
        EXPECT_EQ(mInstance.GetSessionID(), DataModel::MakeNullable(nextSessionId));
        EXPECT_EQ(mInstance.GetSessionDuration(), DataModel::MakeNullable(uint32_t(0)));
        EXPECT_EQ(mInstance.GetSessionEnergyCharged(), DataModel::MakeNullable(int64_t(0)));
        EXPECT_EQ(mInstance.GetSessionEnergyDischarged(), DataModel::MakeNullable(int64_t(0)));
        auto connected = mClusterContext.EventsGenerator().GetNextEvent();
        ASSERT_TRUE(connected.has_value());
        ASSERT_EQ(connected->eventOptions.mPath.mEventId, Events::EVConnected::Id);
        Events::EVConnected::DecodableType connectedData;
        ASSERT_SUCCESS(connected->GetEventData(connectedData));
        EXPECT_EQ(connectedData.sessionID, nextSessionId);
        EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());

        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
        auto disconnected = mClusterContext.EventsGenerator().GetNextEvent();
        ASSERT_TRUE(disconnected.has_value());
        ASSERT_EQ(disconnected->eventOptions.mPath.mEventId, Events::EVNotDetected::Id);
        Events::EVNotDetected::DecodableType disconnectedData;
        ASSERT_SUCCESS(disconnected->GetEventData(disconnectedData));
        EXPECT_EQ(disconnectedData.sessionID, nextSessionId);
        EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    }

    TestPersistentStorageDelegate mStorage;
    DefaultEvseStorage mProvider;
    Testing::TestServerClusterContext mClusterContext;
    std::vector<EventId> mTransferEvents;
    std::vector<StateEnum> mStateChanges; // declared before mDelegate so it outlives the registered callback
    MeterReadings mMeterReadings;
    PendingTimerDelegate mTimerDelegate;
    EvseTargetsDelegate mTargetsDelegate;
    EnergyEvseDelegate mDelegate;
    Instance mInstance;
};

class ConnectedEventFailure : public Testing::LogOnlyEvents
{
public:
    bool storeBeforeFailure    = true;
    unsigned connectedAttempts = 0;

    CHIP_ERROR GenerateEvent(EventLoggingDelegate * writer, const EventOptions & options, EventNumber & eventNumber) override
    {
        if (options.mPath.mEventId == Events::EVConnected::Id)
        {
            ++connectedAttempts;
            if (!storeBeforeFailure)
            {
                return CHIP_ERROR_NO_MEMORY;
            }
            ReturnErrorOnFailure(Testing::LogOnlyEvents::GenerateEvent(writer, options, eventNumber));
            return CHIP_ERROR_INTERNAL;
        }
        return Testing::LogOnlyEvents::GenerateEvent(writer, options, eventNumber);
    }
};

class TestEnergyEvseConnectedEventFailure : public TestEnergyEvseDelegate
{
public:
    void SetUp() override
    {
        TestEnergyEvseDelegate::SetUp();
        VerifyOrReturn(!HasFailure());
        mInstance.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        ASSERT_SUCCESS(mInstance.GetCluster().Startup(mEventContext));
    }

protected:
    void ExpectConnectionRetained(StateEnum hardwareState, bool eventStored)
    {
        mEvents.storeBeforeFailure = eventStored;
        ASSERT_EQ(mDelegate.HwSetState(hardwareState), Status::Success);
        EXPECT_EQ(mInstance.GetState(), hardwareState);
        const auto sessionId = mInstance.GetSessionID();
        ASSERT_FALSE(sessionId.IsNull());
        DataModel::Nullable<uint32_t> storedSessionId;
        ASSERT_SUCCESS(ReadPersisted(Attributes::SessionID::Id, storedSessionId));
        EXPECT_EQ(storedSessionId, sessionId);

        auto connected = mEvents.GetNextEvent();
        if (eventStored)
        {
            ASSERT_TRUE(connected.has_value());
            ASSERT_EQ(connected->eventOptions.mPath.mEventId, Events::EVConnected::Id);
            Events::EVConnected::DecodableType data;
            ASSERT_SUCCESS(connected->GetEventData(data));
            EXPECT_EQ(data.sessionID, sessionId.Value());
        }
        else
        {
            EXPECT_FALSE(connected.has_value());
        }

        ASSERT_EQ(mDelegate.HwSetState(hardwareState), Status::Success);
        EXPECT_EQ(mInstance.GetSessionID(), sessionId);
        EXPECT_EQ(mEvents.connectedAttempts, 1u);
        EXPECT_FALSE(mEvents.GetNextEvent().has_value());

        ASSERT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
        EXPECT_EQ(mInstance.GetState(), StateEnum::kNotPluggedIn);
        auto disconnected = mEvents.GetNextEvent();
        ASSERT_TRUE(disconnected.has_value());
        ASSERT_EQ(disconnected->eventOptions.mPath.mEventId, Events::EVNotDetected::Id);
        Events::EVNotDetected::DecodableType data;
        ASSERT_SUCCESS(disconnected->GetEventData(data));
        EXPECT_EQ(data.sessionID, sessionId.Value());
        EXPECT_FALSE(mEvents.GetNextEvent().has_value());
    }

    ConnectedEventFailure mEvents;
    DataModel::InteractionModelContext mInteractionContext{ mEvents, mClusterContext.ImContext().actionContext };
    ServerClusterContext mEventContext{ mClusterContext.Get().provider, mStorage, mClusterContext.AttributePersistenceProvider(),
                                        mInteractionContext };
};

TEST_F(TestEnergyEvseConnectedEventFailure, StoredConnectedEventErrorPreservesSessionWithoutDemand)
{
    ExpectConnectionRetained(StateEnum::kPluggedInNoDemand, true);
}

TEST_F(TestEnergyEvseConnectedEventFailure, StoredConnectedEventErrorPreservesSessionWithDemand)
{
    ExpectConnectionRetained(StateEnum::kPluggedInDemand, true);
}

TEST_F(TestEnergyEvseConnectedEventFailure, EventBufferFailurePreservesStartedSession)
{
    ExpectConnectionRetained(StateEnum::kPluggedInDemand, false);
}

TEST_F(TestEnergyEvseDelegate, FiniteChargingEnableWaitsForClockReadRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    clock.readError = CHIP_ERROR_INTERNAL;
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 120), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_TRUE(TransferEvents().empty());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, UserCurrentUpdateRevalidatesFiniteChargingAfterClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    StartCharging();
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::MakeNullable(now + 3600), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);

    clock.readError = CHIP_ERROR_INTERNAL;
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(10000));
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 10000);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, ChargingHardwareUpdateRevalidatesWithoutPostponingEarlierRetry)
{
    ExpectHardwareLimitClockRecovery(true, false);
}

TEST_F(TestEnergyEvseDelegate, DischargingHardwareUpdateRevalidatesWithoutPostponingEarlierRetry)
{
    ExpectHardwareLimitClockRecovery(false, false);
}

TEST_F(TestEnergyEvseDelegate, ChargingHardwareUpdateDoesNotRestoreExpiredCommand)
{
    ExpectHardwareLimitClockRecovery(true, true);
}

TEST_F(TestEnergyEvseDelegate, DischargingHardwareUpdateDoesNotRestoreExpiredCommand)
{
    ExpectHardwareLimitClockRecovery(false, true);
}

TEST_F(TestEnergyEvseDelegate, FirstConnectionWithoutDemandRetriesFailedSessionWrite)
{
    ExpectSessionStartWriteFailure(StateEnum::kPluggedInNoDemand);
}

TEST_F(TestEnergyEvseDelegate, FirstConnectionWithDemandRetriesFailedSessionWrite)
{
    ExpectSessionStartWriteFailure(StateEnum::kPluggedInDemand);
}

TEST_F(TestEnergyEvseDelegate, LaterConnectionWithoutDemandDoesNotReuseSessionId)
{
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
    ASSERT_TRUE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    ASSERT_TRUE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    ExpectSessionStartWriteFailure(StateEnum::kPluggedInNoDemand);
}

TEST_F(TestEnergyEvseDelegate, LaterConnectionWithDemandDoesNotReuseSessionId)
{
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
    ASSERT_TRUE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    ASSERT_TRUE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    ExpectSessionStartWriteFailure(StateEnum::kPluggedInDemand);
}

TEST_F(TestEnergyEvseDelegate, DirectClusterBindingClearsPreviousInstance)
{
    ASSERT_EQ(mDelegate.GetInstance(), &mInstance);
    ASSERT_EQ(mDelegate.GetCluster(), &mInstance.GetCluster());
    EnergyEvseCluster cluster(
        EnergyEvseCluster::Config(kEndpointId, mDelegate, BitMask<Feature>(Feature::kChargingPreferences), {}, {}));

    mDelegate.SetCluster(&cluster);

    EXPECT_EQ(mDelegate.GetInstance(), nullptr);
    EXPECT_EQ(mDelegate.GetCluster(), &cluster);

    mDelegate.SetInstance(&mInstance);
    EXPECT_EQ(mDelegate.GetInstance(), &mInstance);
    EXPECT_EQ(mDelegate.GetCluster(), &mInstance.GetCluster());
}

TEST_F(TestEnergyEvseDelegate, NullClusterBindingClearsPreviousInstance)
{
    ASSERT_EQ(mDelegate.GetInstance(), &mInstance);
    ASSERT_EQ(mDelegate.GetCluster(), &mInstance.GetCluster());

    mDelegate.SetCluster(nullptr);

    EXPECT_EQ(mDelegate.GetInstance(), nullptr);
    EXPECT_EQ(mDelegate.GetCluster(), nullptr);
}

TEST_F(TestEnergyEvseDelegate, ClusterEventsReachFixtureRecorder)
{
    constexpr uint8_t uid[] = { 1, 2, 3, 4 };

    EXPECT_EQ(mDelegate.HwSetRFID(ByteSpan(uid)), Status::Success);
    auto event = mClusterContext.EventsGenerator().GetNextEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->eventOptions.mPath.mEventId, Events::Rfid::Id);
    EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
}

TEST_F(TestEnergyEvseDelegate, EventSendersWithOnlyClusterBound)
{
    for (bool v2x : { false, true })
    {
        Testing::TestServerClusterContext context;
        EvseTargetsDelegate targets;
        EnergyEvseDelegate delegate(targets, mTimerDelegate);
        BitMask<Feature> features(Feature::kChargingPreferences);
        features.Set(Feature::kV2x, v2x);
        EnergyEvseCluster cluster(EnergyEvseCluster::Config(kEndpointId, delegate, features, {}, {}));
        delegate.SetCluster(&cluster);
        ASSERT_EQ(delegate.GetInstance(), nullptr);
        ASSERT_SUCCESS(cluster.Startup(context.Get()));
        ASSERT_SUCCESS(cluster.SetSessionID(DataModel::Nullable<uint32_t>(1u)));
        ASSERT_EQ(delegate.HwRegisterEvseCallbackHandler(
                      [](const EVSECbInfo * cb, intptr_t) {
                          if (cb->type == EVSECallbackType::EnergyMeterReadingRequested)
                          {
                              *cb->EnergyMeterReadingRequest.energyMeterValuePtr = 0;
                          }
                      },
                      0),
                  Status::Success);

        ASSERT_EQ(delegate.SendEnergyTransferStartedEvent(), Status::Success);
        auto started = context.EventsGenerator().GetNextEvent();
        ASSERT_TRUE(started.has_value());
        EXPECT_EQ(started->eventOptions.mPath.mEventId, kStarted);
        Events::EnergyTransferStarted::DecodableType startedData;
        ASSERT_SUCCESS(started->GetEventData(startedData));
        EXPECT_EQ(startedData.sessionID, 1u);
        EXPECT_EQ(startedData.maximumDischargeCurrent.HasValue(), v2x);

        ASSERT_EQ(delegate.SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped), Status::Success);
        auto stopped = context.EventsGenerator().GetNextEvent();
        ASSERT_TRUE(stopped.has_value());
        EXPECT_EQ(stopped->eventOptions.mPath.mEventId, kStopped);
        Events::EnergyTransferStopped::DecodableType stoppedData;
        ASSERT_SUCCESS(stopped->GetEventData(stoppedData));
        EXPECT_EQ(stoppedData.sessionID, 1u);
        EXPECT_EQ(stoppedData.energyDischarged.HasValue(), v2x);

        constexpr uint8_t uid[] = { 1, 2, 3, 4 };
        ASSERT_SUCCESS(cluster.SetSessionDuration(DataModel::Nullable<uint32_t>(0u)));
        ASSERT_SUCCESS(cluster.SetSessionEnergyCharged(DataModel::Nullable<int64_t>(0)));
        ASSERT_SUCCESS(cluster.SetSessionEnergyDischarged(DataModel::Nullable<int64_t>(0)));
        EXPECT_EQ(delegate.HwSetRFID(ByteSpan(uid)), Status::Success);
        EXPECT_EQ(delegate.SendEVConnectedEvent(), Status::Success);
        EXPECT_EQ(delegate.SendEVNotDetectedEvent(), Status::Success);
        EXPECT_EQ(delegate.SendFaultEvent(FaultStateEnum::kOther), Status::Success);
        for (EventId id : { Events::Rfid::Id, Events::EVConnected::Id, Events::EVNotDetected::Id, Events::Fault::Id })
        {
            auto event = context.EventsGenerator().GetNextEvent();
            ASSERT_TRUE(event.has_value());
            EXPECT_EQ(event->eventOptions.mPath.mEventId, id);
        }

        // A cluster without a runtime context rejects event logging.
        cluster.Shutdown(ClusterShutdownType::kClusterShutdown);
        EXPECT_EQ(delegate.HwSetRFID(ByteSpan(uid)), Status::Failure);
        EXPECT_EQ(delegate.SendEVConnectedEvent(), Status::Failure);
        EXPECT_EQ(delegate.SendEVNotDetectedEvent(), Status::Failure);
        EXPECT_EQ(delegate.SendEnergyTransferStartedEvent(), Status::Failure);
        EXPECT_EQ(delegate.SendEnergyTransferStoppedEvent(EnergyTransferStoppedReasonEnum::kEVSEStopped), Status::Failure);
        EXPECT_EQ(delegate.SendFaultEvent(FaultStateEnum::kOther), Status::Failure);
        EXPECT_FALSE(context.EventsGenerator().GetNextEvent().has_value());
        delegate.SetCluster(nullptr);
    }
}

TEST_F(TestEnergyEvseDelegate, EnableDischargingIndefinitelyPersistsEnabledUntil)
{
    DataModel::Nullable<uint32_t> enabledUntil(123u);
    // Nothing has been persisted yet
    EXPECT_NE(ReadPersisted(Attributes::DischargingEnabledUntil::Id, enabledUntil), CHIP_NO_ERROR);

    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);

    // The attribute is already null, so only an explicit write stores the indefinite enable
    enabledUntil = DataModel::Nullable<uint32_t>(123u);
    ASSERT_EQ(ReadPersisted(Attributes::DischargingEnabledUntil::Id, enabledUntil), CHIP_NO_ERROR);
    EXPECT_TRUE(enabledUntil.IsNull());

    int64_t limit = 0;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumDischargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, kMaximumDischargeCurrent_mA);
}

TEST_F(TestEnergyEvseDelegate, DisableClearsPersistedValues)
{
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);

    ASSERT_EQ(mDelegate.Disable(), Status::Success);

    int64_t limit = -1;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumChargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, 0);
    limit = -1;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumDischargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, 0);

    DataModel::Nullable<uint32_t> enabledUntil;
    ASSERT_EQ(ReadPersisted(Attributes::ChargingEnabledUntil::Id, enabledUntil), CHIP_NO_ERROR);
    ASSERT_FALSE(enabledUntil.IsNull());
    EXPECT_EQ(enabledUntil.Value(), 0u);
    enabledUntil.SetNull();
    ASSERT_EQ(ReadPersisted(Attributes::DischargingEnabledUntil::Id, enabledUntil), CHIP_NO_ERROR);
    ASSERT_FALSE(enabledUntil.IsNull());
    EXPECT_EQ(enabledUntil.Value(), 0u);
}

TEST_F(TestEnergyEvseDelegate, DisableWhenAlreadyDisabledStillClearsRestoredValues)
{
    ASSERT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);

    // Mimic values restored from storage after a reboot past the enabled deadline
    WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);

    ASSERT_EQ(mDelegate.Disable(), Status::Success);

    int64_t limit = -1;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumChargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, 0);
    limit = -1;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumDischargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, 0);
}

TEST_F(TestEnergyEvseDelegate, DisableDuringFaultCompletesAndRecoversDisabled)
{
    StartCharging();
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kFault);

    ASSERT_EQ(mDelegate.Disable(), Status::Success);

    // The disable ends the transfer the fault paused
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));

    // The disable takes effect once the fault clears
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryResumesCharging)
{
    StartCharging();

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kFault);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabledError);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kChargingEnabled);

    // The fault paused the transfer, which resumes without new events
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryDoesNotResumeChargingAfterDeadlineExpiredDuringFault)
{
    StartCharging();
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);

    // The deadline passes while the fault is active (no check is scheduled during a fault)
    ASSERT_EQ(mInstance.SetChargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)), CHIP_NO_ERROR);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);

    // The paused transfer does not resume, so it is reported as stopped
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));
}

TEST_F(TestEnergyEvseDelegate, EVUnpluggedDuringFaultEndsPausedTransfer)
{
    StartCharging();
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);

    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));

    // Nothing is left to stop when the fault clears
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kNotPluggedIn);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryDoesNotStartDischargeThatWasNeverRequested)
{
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    // Discharging is enabled, but no transfer has been requested so the EVSE stays at demand
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryForNewSessionStartsNewTransfer)
{
    StartCharging();
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);

    // The EV leaves and another one connects and asks for demand while the fault is still active
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
}

TEST_F(TestEnergyEvseDelegate, EnableChargingFailsWhenDeadlineCannotBePersisted)
{
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);

    mStorage.AddPoisonKey(PoisonKey(Attributes::ChargingEnabledUntil::Id));
    EXPECT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(1000u), kMinimumCurrent_mA, kCircuitCapacity_mA),
              Status::Failure);
    mStorage.ClearPoisonKeys();

    // The new limit must not be left paired with the previous (indefinite) deadline
    int64_t limit = 0;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumChargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, kMaximumChargeCurrent_mA);
    EXPECT_TRUE(mInstance.GetChargingEnabledUntil().IsNull());
}

TEST_F(TestEnergyEvseDelegate, EnableDischargingFailsWhenDeadlineCannotBePersisted)
{
    mStorage.AddPoisonKey(PoisonKey(Attributes::DischargingEnabledUntil::Id));
    EXPECT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Failure);
    mStorage.ClearPoisonKeys();

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
}

TEST_F(TestEnergyEvseDelegate, DisableReportsFailureWhenDeadlineCannotBePersisted)
{
    StartCharging();
    uint32_t now = 0;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 60), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    mStorage.AddPoisonKey(PoisonKey(Attributes::ChargingEnabledUntil::Id));
    EXPECT_EQ(mDelegate.Disable(), Status::Failure);
    mStorage.ClearPoisonKeys();

    // The disable still takes effect in memory so the EVSE stops charging
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
}

TEST_F(TestEnergyEvseDelegate, DisableCancelsPendingDeadline)
{
    uint32_t now = 0;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 60), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    ASSERT_EQ(mDelegate.Disable(), Status::Success);

    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(60));
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
}

TEST_F(TestEnergyEvseDelegate, DisableDuringFaultCancelsPendingDeadline)
{
    uint32_t now = 0;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::Nullable<uint32_t>(now + 60), kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    ASSERT_EQ(mDelegate.Disable(), Status::Success);

    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
}

TEST_F(TestEnergyEvseDelegate, ExpiredDeadlineCancelsPendingTimer)
{
    uint32_t now = 0;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 60), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());
    ASSERT_SUCCESS(mInstance.SetChargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)));

    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(60));

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(1));
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
}

TEST_F(TestEnergyEvseDelegate, ExpiryOfOneDeadlineKeepsTheOtherModeEnabled)
{
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kEnabled);

    // The charging deadline is in the past
    ASSERT_EQ(mInstance.SetChargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)), CHIP_NO_ERROR);

    EXPECT_EQ(mDelegate.ScheduleCheckOnEnabledTimeout(), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    ASSERT_FALSE(mInstance.GetChargingEnabledUntil().IsNull());
    EXPECT_EQ(mInstance.GetChargingEnabledUntil().Value(), 0u);
}

TEST_F(TestEnergyEvseDelegate, DisableDuringFaultDoesNotAbortDiagnostics)
{
    ASSERT_EQ(mDelegate.StartDiagnostics(), Status::Success);
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);

    EXPECT_EQ(mDelegate.Disable(), Status::Failure);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabledDiagnostics);
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryAfterDemandRestartedStartsNewTransfer)
{
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    // DEM has requested a discharge transfer
    ASSERT_EQ(mInstance.SetState(StateEnum::kPluggedInDischarging), CHIP_NO_ERROR);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    // The EV stops and then asks for demand again while the fault is active, ending the discharge transfer
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    // The new demand is handled as for any new demand when Enabled: charging starts
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);

    // The EV ended the paused transfer during the fault, and a new transfer starts on recovery
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped, kStarted }));
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryWithExpiredDeadlineHasNoTransientChargingState)
{
    StartCharging();
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    ASSERT_EQ(mInstance.SetChargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)), CHIP_NO_ERROR);

    ASSERT_EQ(mDelegate.HwRegisterEvseCallbackHandler(RecordStateChange, reinterpret_cast<intptr_t>(&mStateChanges)),
              Status::Success);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    for (StateEnum state : mStateChanges)
    {
        EXPECT_NE(state, StateEnum::kPluggedInCharging);
    }
}

TEST_F(TestEnergyEvseDelegate, ChargingExpiryTimerDoesNotStartDischarging)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    StartCharging();
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 5), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);

    clock.AdvanceRealTime(System::Clock::Seconds32(5));
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(5));

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));
}

TEST_F(TestEnergyEvseDelegate, ExpiredPendingChargingDoesNotResumeAsDischargingAfterClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 5), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    ASSERT_TRUE(TransferEvents().empty());

    clock.AdvanceRealTime(System::Clock::Seconds32(30));
    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_TRUE(TransferEvents().empty());
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_TRUE(TransferEvents().empty());
}

TEST_F(TestEnergyEvseDelegate, LaterTimerCannotReuseExpiredChargingDemandForDischarging)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 5), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::Nullable<uint32_t>(now + 60), kMaximumDischargeCurrent_mA), Status::Success);
    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    clock.AdvanceRealTime(System::Clock::Seconds32(30));
    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    ASSERT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());
    ASSERT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(30));

    // Real time advances less than the monotonic clock, so the discharging timer fires before expiry.
    clock.AdvanceRealTime(System::Clock::Seconds32(5));
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_TRUE(TransferEvents().empty());
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());
    ASSERT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(25));

    clock.AdvanceRealTime(System::Clock::Seconds32(25));
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(25));

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    EXPECT_TRUE(TransferEvents().empty());
}

TEST_F(TestEnergyEvseDelegate, DemandAfterChargingExpiryDoesNotSwitchToDischarging)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 5), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    clock.AdvanceRealTime(System::Clock::Seconds32(5));

    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_TRUE(TransferEvents().empty());
}

TEST_F(TestEnergyEvseDelegate, ChargingExpiryStopsActiveChargingTransfer)
{
    StartCharging();
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kEnabled);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);

    // The charging deadline is in the past
    ASSERT_EQ(mInstance.SetChargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)), CHIP_NO_ERROR);

    EXPECT_EQ(mDelegate.ScheduleCheckOnEnabledTimeout(), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped }));
}

TEST_F(TestEnergyEvseDelegate, DischargingExpiryWithDemandStartsCharging)
{
    StartCharging();
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    // DEM has requested a discharge transfer
    ASSERT_EQ(mInstance.SetState(StateEnum::kPluggedInDischarging), CHIP_NO_ERROR);

    // The discharging deadline is in the past
    ASSERT_EQ(mInstance.SetDischargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)), CHIP_NO_ERROR);

    // The EV is still demanding, so charging starts as for any new demand when ChargingEnabled
    EXPECT_EQ(mDelegate.ScheduleCheckOnEnabledTimeout(), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kChargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);

    // The switch to discharging was DEM-controlled (no events); the expiry stops it and starts charging
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped, kStarted }));
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryAfterDischargingExpiredStartsCharging)
{
    StartCharging();
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    // DEM has requested a discharge transfer
    ASSERT_EQ(mInstance.SetState(StateEnum::kPluggedInDischarging), CHIP_NO_ERROR);

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    // The discharging deadline passes while the fault is active
    ASSERT_EQ(mInstance.SetDischargingEnabledUntil(DataModel::Nullable<uint32_t>(1u)), CHIP_NO_ERROR);

    // Matches the expiry outside a fault: the discharge is not resumed and charging starts instead
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kChargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped, kStarted }));
}

TEST_F(TestEnergyEvseDelegate, CableAssemblyLimitAppliesToDischarging)
{
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mInstance.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);

    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(10000), Status::Success);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), 10000);
}

TEST_F(TestEnergyEvseDelegate, InvalidFaultIsRejectedWithoutChangingState)
{
    StartCharging();

    EXPECT_EQ(mDelegate.HwSetFault(static_cast<FaultStateEnum>(0x20)), Status::ConstraintError);
    EXPECT_EQ(mInstance.GetFaultState(), FaultStateEnum::kNoError);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
}

TEST_F(TestEnergyEvseDelegate, UserMaximumChargeCurrentDefaultsImmediatelyWhenCircuitCapacityKnown)
{
    // SetUp already reported the CircuitCapacity, so the default is applied immediately
    ASSERT_EQ(mDelegate.InitializeUserMaximumChargeCurrent(), CHIP_NO_ERROR);
    EXPECT_EQ(mInstance.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);
}

TEST_F(TestEnergyEvseDelegate, UserMaximumChargeCurrentWriteCancelsPendingDefault)
{
    // Use a fresh delegate so CircuitCapacity has not been reported yet
    mDelegate.SetInstance(nullptr);
    EvseTargetsDelegate targets;
    EnergyEvseDelegate delegate(targets, mTimerDelegate);
    Instance instance(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences),
                      BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                      EnergyEvseCluster::OptionalCommandSet());
    delegate.SetInstance(&instance);
    ASSERT_SUCCESS(instance.GetCluster().Startup(mClusterContext.Get()));

    ASSERT_EQ(delegate.InitializeUserMaximumChargeCurrent(), CHIP_NO_ERROR);
    ASSERT_EQ(instance.SetUserMaximumChargeCurrent(16000), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    EXPECT_EQ(instance.GetUserMaximumChargeCurrent(), 16000);

    delegate.CancelActiveTimers();
    delegate.SetInstance(nullptr);
}

TEST_F(TestEnergyEvseDelegate, PendingDefaultAppliedWhenCircuitCapacityArrives)
{
    mDelegate.SetInstance(nullptr);
    EvseTargetsDelegate targets;
    EnergyEvseDelegate delegate(targets, mTimerDelegate);
    Instance instance(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences),
                      BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                      EnergyEvseCluster::OptionalCommandSet());
    delegate.SetInstance(&instance);
    ASSERT_SUCCESS(instance.GetCluster().Startup(mClusterContext.Get()));

    ASSERT_EQ(delegate.InitializeUserMaximumChargeCurrent(), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    EXPECT_EQ(instance.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);

    instance.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
    delegate.CancelActiveTimers();
    delegate.SetInstance(nullptr);
}

TEST_F(TestEnergyEvseDelegate, ScheduleCheckChargingUsesSingleClockObservationWhenFirstReadFails)
{
    ExpectSingleClockObservationInTimeout(true, true);
}

TEST_F(TestEnergyEvseDelegate, ScheduleCheckChargingUsesSingleClockObservationWhenSecondReadFails)
{
    ExpectSingleClockObservationInTimeout(true, false);
}

TEST_F(TestEnergyEvseDelegate, ScheduleCheckDischargingUsesSingleClockObservationWhenFirstReadFails)
{
    ExpectSingleClockObservationInTimeout(false, true);
}

TEST_F(TestEnergyEvseDelegate, ScheduleCheckDischargingUsesSingleClockObservationWhenSecondReadFails)
{
    ExpectSingleClockObservationInTimeout(false, false);
}

TEST_F(TestEnergyEvseDelegate, ScheduleCheckOnEnabledTimeoutNullDeadlineSkipsClockRead)
{
    ControllableRealTimeClock clock;
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);

    clock.readCount = 0;
    EXPECT_EQ(mDelegate.ScheduleCheckOnEnabledTimeout(), Status::Success);
    EXPECT_EQ(clock.readCount, 0u);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
}

TEST_F(TestEnergyEvseDelegate, ScheduleDeadlineCheckOrDisableFailsSafeOnTimerStartFailure)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::MakeNullable(now + 3600), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);

    mTimerDelegate.startError = CHIP_ERROR_NO_MEMORY;
    EXPECT_EQ(mDelegate.ScheduleDeadlineCheckOrDisable(), Status::Failure);
    mTimerDelegate.startError = CHIP_NO_ERROR;
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
}

TEST_F(TestEnergyEvseDelegate, ChargingDemandRetriesAfterClockFailureAndResumesOnRecovery)
{
    ExpectDemandClockFailureRecoversWithoutPostponingTimer(true, false);
}

TEST_F(TestEnergyEvseDelegate, DischargingDemandRetriesAfterClockFailureAndResumesOnRecovery)
{
    ExpectDemandClockFailureRecoversWithoutPostponingTimer(false, false);
}

TEST_F(TestEnergyEvseDelegate, ChargingDemandClockFailureDoesNotPostponeEarlierRetryTimer)
{
    ExpectDemandClockFailureRecoversWithoutPostponingTimer(true, true);
}

TEST_F(TestEnergyEvseDelegate, DischargingDemandClockFailureDoesNotPostponeEarlierRetryTimer)
{
    ExpectDemandClockFailureRecoversWithoutPostponingTimer(false, true);
}

TEST_F(TestEnergyEvseDelegate, DemandTimerStartFailureDuringClockLossDisablesSupply)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::MakeNullable(now + 3600), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);

    // Read 1 succeeds for StartSession; read 2 fails when HandleEVDemandEvent validates the deadline.
    clock.scriptedReads       = { { CHIP_NO_ERROR }, { CHIP_ERROR_REAL_TIME_NOT_SYNCED } };
    mTimerDelegate.startError = CHIP_ERROR_NO_MEMORY;
    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Failure);
    mTimerDelegate.startError = CHIP_NO_ERROR;
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    EXPECT_TRUE(TransferEvents().empty());
}

TEST_F(TestEnergyEvseDelegate, ChargingDemandAtExactExpiryDoesNotStartTransfer)
{
    ExpectExpiredDemandRaceDoesNotStartTransfer(true);
}

TEST_F(TestEnergyEvseDelegate, DischargingDemandAtExactExpiryDoesNotStartTransfer)
{
    ExpectExpiredDemandRaceDoesNotStartTransfer(false);
}

TEST_F(TestEnergyEvseDelegate, EnableChargingWithExpiredDeadlineWhileDemandingDoesNotStartTransfer)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_TRUE(TransferEvents().empty());
}

TEST_F(TestEnergyEvseDelegate, EnableChargingWhileDemandingWaitsForClockRecoveryAndStarts)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now + 120), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kChargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_TRUE(TransferEvents().empty());
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, EnableChargingWithExpiredDeadlineWhileDischargingEnabledDoesNotStartTransfer)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);

    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_TRUE(TransferEvents().empty());
}

TEST_F(TestEnergyEvseDelegate, EnableChargingIndefinitelyWhileDemandingStartsWithoutClock)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    clock.readCount = 0;
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);
    EXPECT_EQ(clock.readCount, 0u);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryReportsPendingDischargeStartAndSamplesMeterBaseline)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    mMeterReadings = { 1000, 5000 };
    ASSERT_EQ(mDelegate.HwRegisterEvseCallbackHandler(ProvideMeterReadings, reinterpret_cast<intptr_t>(&mMeterReadings)),
              Status::Success);
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 3600), kMaximumDischargeCurrent_mA), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    ASSERT_TRUE(TransferEvents().empty());

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    clock.readError         = CHIP_NO_ERROR;
    mMeterReadings.exported = 4200;

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));

    mMeterReadings.exported = 3900;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    bool foundStopped = false;
    while (auto event = mClusterContext.EventsGenerator().GetNextEvent())
    {
        if (event->eventOptions.mPath.mEventId == kStopped)
        {
            Events::EnergyTransferStopped::DecodableType data;
            ASSERT_SUCCESS(event->GetEventData(data));
            ASSERT_TRUE(data.energyDischarged.HasValue());
            EXPECT_EQ(data.energyDischarged.Value(), 300);
            foundStopped = true;
        }
    }
    EXPECT_TRUE(foundStopped);
}

TEST_F(TestEnergyEvseDelegate, FaultRecoveryResumesPausedDischargeWithoutNewStartEvent)
{
    mMeterReadings = { 1000, 5000 };
    ASSERT_EQ(mDelegate.HwRegisterEvseCallbackHandler(ProvideMeterReadings, reinterpret_cast<intptr_t>(&mMeterReadings)),
              Status::Success);
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    ASSERT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));

    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
    ASSERT_EQ(mDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);

    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, UserLimitUpdateFailsSafeWhenClockRevalidationTimerFails)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::MakeNullable(now + 3600), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    ASSERT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError           = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    mTimerDelegate.startError = CHIP_ERROR_NO_MEMORY;
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(10000));
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());

    clock.readError           = CHIP_NO_ERROR;
    mTimerDelegate.startError = CHIP_NO_ERROR;
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(12000));
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), 0);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
}

TEST_F(TestEnergyEvseDelegate, DischargeHardwareLimitUpdateFailsSafeWhenClockRevalidationTimerFails)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 3600), kMaximumDischargeCurrent_mA), Status::Success);
    ASSERT_EQ(mInstance.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError           = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    mTimerDelegate.startError = CHIP_ERROR_NO_MEMORY;
    EXPECT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(10000), Status::Failure);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), 0);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());

    clock.readError           = CHIP_NO_ERROR;
    mTimerDelegate.startError = CHIP_NO_ERROR;
    EXPECT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(12000), Status::Success);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), 0);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDisabled);
}

TEST_F(TestEnergyEvseDelegate, DeferredConnectionWithoutDemandRetriesAfterClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    ASSERT_SUCCESS(mInstance.SetSessionDuration(DataModel::MakeNullable(uint32_t(123))));
    ASSERT_SUCCESS(mInstance.SetSessionEnergyCharged(DataModel::MakeNullable(int64_t(456))));
    ASSERT_SUCCESS(mInstance.SetSessionEnergyDischarged(DataModel::MakeNullable(int64_t(789))));

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Failure);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kNotPluggedIn);
    EXPECT_TRUE(mInstance.GetSessionID().IsNull());
    EXPECT_EQ(mInstance.GetSessionDuration(), DataModel::MakeNullable(uint32_t(123)));
    EXPECT_EQ(mInstance.GetSessionEnergyCharged(), DataModel::MakeNullable(int64_t(456)));
    EXPECT_EQ(mInstance.GetSessionEnergyDischarged(), DataModel::MakeNullable(int64_t(789)));
    EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInNoDemand);
    EXPECT_EQ(mInstance.GetSessionID(), DataModel::MakeNullable(uint32_t(0)));
    EXPECT_EQ(mInstance.GetSessionDuration(), DataModel::MakeNullable(uint32_t(0)));
    EXPECT_EQ(mInstance.GetSessionEnergyCharged(), DataModel::MakeNullable(int64_t(0)));
    EXPECT_EQ(mInstance.GetSessionEnergyDischarged(), DataModel::MakeNullable(int64_t(0)));
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    auto connected = mClusterContext.EventsGenerator().GetNextEvent();
    ASSERT_TRUE(connected.has_value());
    EXPECT_EQ(connected->eventOptions.mPath.mEventId, Events::EVConnected::Id);
    EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
}

TEST_F(TestEnergyEvseDelegate, DeferredConnectionWithDemandRetriesAfterClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::MakeNullable(now + 3600), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Failure);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kNotPluggedIn);
    EXPECT_TRUE(mInstance.GetSessionID().IsNull());
    EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(mInstance.GetSessionID(), DataModel::MakeNullable(uint32_t(0)));
    EXPECT_EQ(mInstance.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
    EXPECT_TRUE(mTimerDelegate.HasPendingTimer());
    auto connected = mClusterContext.EventsGenerator().GetNextEvent();
    ASSERT_TRUE(connected.has_value());
    EXPECT_EQ(connected->eventOptions.mPath.mEventId, Events::EVConnected::Id);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, DeferredConnectionUnplugCancelsRetry)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Failure);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kNotPluggedIn), Status::Success);
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
    EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kNotPluggedIn);
    EXPECT_TRUE(mInstance.GetSessionID().IsNull());
    EXPECT_FALSE(mClusterContext.EventsGenerator().GetNextEvent().has_value());
}

TEST_F(TestEnergyEvseDelegate, DeferredConnectionUpgradesToDemandBeforeClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Failure);
    EXPECT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Failure);
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInCharging);
    EXPECT_EQ(mInstance.GetSessionID(), DataModel::MakeNullable(uint32_t(0)));
    auto connected = mClusterContext.EventsGenerator().GetNextEvent();
    ASSERT_TRUE(connected.has_value());
    EXPECT_EQ(connected->eventOptions.mPath.mEventId, Events::EVConnected::Id);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, ExpiredChargingCommandPreservesPendingDischargeAfterClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 3600), kMaximumDischargeCurrent_mA), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    ASSERT_TRUE(TransferEvents().empty());

    clock.readError = CHIP_NO_ERROR;
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(now), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, ExpiredChargingCommandPreservesPendingDischargeWhileClockUnavailable)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mInstance.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 3600), kMaximumDischargeCurrent_mA), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableCharging(DataModel::Nullable<uint32_t>(0), kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);
    EXPECT_EQ(mInstance.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    EXPECT_TRUE(TransferEvents().empty());
    ASSERT_TRUE(mTimerDelegate.HasPendingTimer());

    clock.readError = CHIP_NO_ERROR;
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
}

TEST_F(TestEnergyEvseDelegate, RenewingDischargingIndefinitelyServicesPendingDischarge)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 3600), kMaximumDischargeCurrent_mA), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);
    ASSERT_TRUE(TransferEvents().empty());

    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
    EXPECT_FALSE(mTimerDelegate.HasPendingTimer());
}

TEST_F(TestEnergyEvseDelegate, RenewingDischargingWithFiniteDeadlineServicesPendingDischargeAfterClockRecovery)
{
    ControllableRealTimeClock clock;
    ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
    uint32_t now;
    ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
    ASSERT_EQ(mDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 3600), kMaximumDischargeCurrent_mA), Status::Success);

    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_EQ(mDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
    ASSERT_EQ(mInstance.GetState(), StateEnum::kPluggedInDemand);

    clock.readError = CHIP_NO_ERROR;
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::MakeNullable(now + 7200), kMaximumDischargeCurrent_mA), Status::Success);
    EXPECT_EQ(mInstance.GetState(), StateEnum::kPluggedInDischarging);
    EXPECT_EQ(mInstance.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);
    EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
    EXPECT_TRUE(mTimerDelegate.HasPendingTimer());
    EXPECT_EQ(mTimerDelegate.lastTimeout, System::Clock::Seconds32(7200));
}

class TestEnergyEvseManagerLoad : public TestEnergyEvseDelegate
{
public:
    TestEnergyEvseManagerLoad() :
        mManager(kEndpointId, mManagerDelegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                 BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                 EnergyEvseCluster::OptionalCommandSet())
    {}

    void SetUp() override
    {
        TestEnergyEvseDelegate::SetUp();
        mManagerDelegate.SetInstance(&mManager);
        ASSERT_SUCCESS(mManager.GetCluster().Startup(mClusterContext.Get()));
    }

    void TearDown() override
    {
        mManagerDelegate.CancelActiveTimers();
        mManager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        mManagerDelegate.SetInstance(nullptr);
        TestEnergyEvseDelegate::TearDown();
    }

protected:
    // Enables charging indefinitely at one limit, then fails the next EnableCharging at the poisoned write
    // (as a power loss there would) and checks that a reboot restores charging as disabled
    void ExpectInterruptedEnableChargingRestoresDisabled(AttributeId poisonedId, int writePattern)
    {
        ASSERT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, 10000), Status::Success);

        mStorage.AddPoisonKey(PoisonKey(poisonedId), -1, writePattern);
        EXPECT_EQ(mDelegate.EnableCharging(DataModel::NullNullable, kMaximumChargeCurrent_mA, kMaximumChargeCurrent_mA),
                  Status::Failure);
        mStorage.ClearPoisonKeys();

        ASSERT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);
        EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDisabled);
        EXPECT_EQ(mManager.GetMinimumChargeCurrent(), 0);

        int64_t limit = -1;
        ASSERT_EQ(ReadPersisted(Attributes::MaximumChargeCurrent::Id, limit), CHIP_NO_ERROR);
        EXPECT_EQ(limit, 0);
    }

    void ExpectFailedDeadlineRepairPreservesLimits(AttributeId invalidLimit, bool rejectMaximumWrite)
    {
        const bool charging          = invalidLimit == Attributes::MinimumChargeCurrent::Id;
        const AttributeId deadlineId = charging ? Attributes::ChargingEnabledUntil::Id : Attributes::DischargingEnabledUntil::Id;
        const SupplyStateEnum expectedSupply = charging ? SupplyStateEnum::kDischargingEnabled : SupplyStateEnum::kChargingEnabled;
        WritePersisted(Attributes::ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
        WritePersisted(Attributes::DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
        WritePersisted(Attributes::MinimumChargeCurrent::Id, kMinimumCurrent_mA);
        WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
        WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);
        WritePersisted(invalidLimit, int64_t(-1));
        WritePersisted(Attributes::RandomizationDelayWindow::Id, uint32_t(60));
        mStorage.AddPoisonKey(PoisonKey(deadlineId), -1, 0);
        if (rejectMaximumWrite)
        {
            mStorage.AddPoisonKey(PoisonKey(Attributes::MaximumChargeCurrent::Id), -1, 0);
        }

        ASSERT_SUCCESS(mManager.LoadPersistentValues());
        EXPECT_EQ(mManager.GetSupplyState(), expectedSupply);
        EXPECT_EQ(mManager.GetRandomizationDelayWindow(), 60u);
        EXPECT_EQ(charging ? mManager.GetChargingEnabledUntil() : mManager.GetDischargingEnabledUntil(),
                  DataModel::Nullable<uint32_t>(0));
        if (charging)
        {
            EXPECT_EQ(mManager.GetMinimumChargeCurrent(), 0);
            EXPECT_EQ(mManager.GetMaximumChargeCurrent(), 0);
        }
        else
        {
            EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), 0);
        }
        int64_t limit = 0;
        ASSERT_SUCCESS(ReadPersisted(invalidLimit, limit));
        EXPECT_EQ(limit, -1);
        if (charging)
        {
            ASSERT_SUCCESS(ReadPersisted(Attributes::MaximumChargeCurrent::Id, limit));
            EXPECT_EQ(limit, kMaximumChargeCurrent_mA);
        }
        DataModel::Nullable<uint32_t> deadline;
        ASSERT_SUCCESS(ReadPersisted(deadlineId, deadline));
        EXPECT_TRUE(deadline.IsNull());
        mStorage.ClearPoisonKeys();

        EvseTargetsDelegate targets;
        EnergyEvseDelegate delegate(targets, mTimerDelegate);
        EnergyEvseManager manager(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                                  BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                                  EnergyEvseCluster::OptionalCommandSet());
        delegate.SetInstance(&manager);
        ASSERT_SUCCESS(manager.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_SUCCESS(manager.LoadPersistentValues());
        EXPECT_EQ(manager.GetSupplyState(), expectedSupply);
        ASSERT_SUCCESS(ReadPersisted(deadlineId, deadline));
        EXPECT_EQ(deadline, DataModel::Nullable<uint32_t>(0));
        ASSERT_SUCCESS(ReadPersisted(invalidLimit, limit));
        EXPECT_EQ(limit, 0);
        delegate.CancelActiveTimers();
        manager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        delegate.SetInstance(nullptr);
    }

    void StoreFiniteCommand(bool charging, uint32_t deadline)
    {
        WritePersisted(Attributes::ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(charging ? deadline : 0));
        WritePersisted(Attributes::DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(charging ? 0 : deadline));
        WritePersisted(Attributes::MinimumChargeCurrent::Id, kMinimumCurrent_mA);
        WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
        WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);
        WritePersisted(Attributes::UserMaximumChargeCurrent::Id, kCircuitCapacity_mA);
        ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(mManagerDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    }

    void ExpectExpiredCommandCannotResumeAfterClockLoss(bool charging)
    {
        ControllableRealTimeClock clock;
        ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
        uint32_t now;
        ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
        const AttributeId deadlineId = charging ? Attributes::ChargingEnabledUntil::Id : Attributes::DischargingEnabledUntil::Id;
        StoreFiniteCommand(charging, now - 1);
        mStorage.AddPoisonKey(PoisonKey(deadlineId), -1, 0);
        ASSERT_SUCCESS(mManager.LoadPersistentValues());
        EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDisabled);

        clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
        mManagerDelegate.CancelActiveTimers();
        mManager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        ASSERT_SUCCESS(mManager.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_SUCCESS(mManager.LoadPersistentValues());
        EXPECT_EQ(mManager.GetMaximumChargeCurrent(), 0);
        EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), 0);
        DataModel::Nullable<uint32_t> stored;
        ASSERT_SUCCESS(ReadPersisted(deadlineId, stored));
        EXPECT_EQ(stored, DataModel::Nullable<uint32_t>(now - 1));
        ASSERT_EQ(mManagerDelegate.ScheduleDeadlineCheckOrDisable(), Status::Success);

        clock.readError = CHIP_NO_ERROR;
        mStorage.ClearPoisonKeys();
        ASSERT_EQ(mManagerDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
        EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDisabled);
        EXPECT_EQ(mManager.GetState(), StateEnum::kPluggedInDemand);
        EXPECT_EQ(mManager.GetMaximumChargeCurrent(), 0);
        EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), 0);
        EXPECT_TRUE(TransferEvents().empty());
    }

    void ExpectFutureCommandWaitsForClock(bool charging)
    {
        ControllableRealTimeClock clock;
        ASSERT_SUCCESS(clock.SetClock_RealTime(System::Clock::Seconds64(1700000000)));
        uint32_t now;
        ASSERT_SUCCESS(System::Clock::GetClock_MatterEpochS(now));
        const AttributeId deadlineId = charging ? Attributes::ChargingEnabledUntil::Id : Attributes::DischargingEnabledUntil::Id;
        StoreFiniteCommand(charging, now + 120);
        ASSERT_EQ(mManagerDelegate.HwSetState(StateEnum::kPluggedInNoDemand), Status::Success);
        clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
        ASSERT_SUCCESS(mManager.LoadPersistentValues());
        EXPECT_EQ(mManager.GetMaximumChargeCurrent(), 0);
        EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), 0);
        DataModel::Nullable<uint32_t> stored;
        ASSERT_SUCCESS(ReadPersisted(deadlineId, stored));
        EXPECT_EQ(stored, DataModel::Nullable<uint32_t>(now + 120));
        ASSERT_EQ(mManagerDelegate.ScheduleDeadlineCheckOrDisable(), Status::Success);
        ASSERT_EQ(mManagerDelegate.HwSetState(StateEnum::kPluggedInDemand), Status::Success);
        EXPECT_EQ(mManager.GetState(), StateEnum::kPluggedInDemand);
        EXPECT_TRUE(TransferEvents().empty());

        clock.readError = CHIP_NO_ERROR;
        mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
        EXPECT_EQ(mManager.GetState(), charging ? StateEnum::kPluggedInCharging : StateEnum::kPluggedInDischarging);
        EXPECT_EQ(charging ? mManager.GetMaximumChargeCurrent() : mManager.GetMaximumDischargeCurrent(),
                  charging ? kMaximumChargeCurrent_mA : kMaximumDischargeCurrent_mA);
        ASSERT_SUCCESS(ReadPersisted(deadlineId, stored));
        EXPECT_EQ(stored, DataModel::Nullable<uint32_t>(now + 120));
        EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted }));
        ASSERT_EQ(mManagerDelegate.HwSetFault(FaultStateEnum::kOther), Status::Success);
        clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
        ASSERT_EQ(mManagerDelegate.HwSetFault(FaultStateEnum::kNoError), Status::Success);
        EXPECT_EQ(mManager.GetState(), StateEnum::kPluggedInDemand);
        EXPECT_EQ(charging ? mManager.GetMaximumChargeCurrent() : mManager.GetMaximumDischargeCurrent(), 0);
        clock.readError = CHIP_NO_ERROR;
        mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
        EXPECT_EQ(mManager.GetState(), charging ? StateEnum::kPluggedInCharging : StateEnum::kPluggedInDischarging);
        EXPECT_EQ(TransferEvents(), (std::vector<EventId>{ kStarted, kStopped, kStarted }));
    }

    EvseTargetsDelegate mManagerTargets;
    EnergyEvseDelegate mManagerDelegate{ mManagerTargets, mTimerDelegate };
    EnergyEvseManager mManager;
};

TEST_F(TestEnergyEvseManagerLoad, ExpiredChargingCannotResumeAfterFailedRepairAndUnsynchronizedBoot)
{
    ExpectExpiredCommandCannotResumeAfterClockLoss(true);
}

TEST_F(TestEnergyEvseManagerLoad, ExpiredDischargingCannotResumeAfterFailedRepairAndUnsynchronizedBoot)
{
    ExpectExpiredCommandCannotResumeAfterClockLoss(false);
}

TEST_F(TestEnergyEvseManagerLoad, FutureChargingCommandWaitsForClockWithoutLosingPersistence)
{
    ExpectFutureCommandWaitsForClock(true);
}

TEST_F(TestEnergyEvseManagerLoad, FutureDischargingCommandWaitsForClockWithoutLosingPersistence)
{
    ExpectFutureCommandWaitsForClock(false);
}

TEST_F(TestEnergyEvseManagerLoad, IndefiniteChargingDoesNotRequireClockValidation)
{
    ControllableRealTimeClock clock;
    StoreFiniteCommand(true, 0);
    WritePersisted(Attributes::ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
    clock.readError = CHIP_ERROR_REAL_TIME_NOT_SYNCED;
    ASSERT_SUCCESS(mManager.LoadPersistentValues());
    EXPECT_EQ(mManager.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
}

TEST_F(TestEnergyEvseManagerLoad, FailedChargingDeadlineRepairPreservesInvalidLimitsAcrossReboot)
{
    ExpectFailedDeadlineRepairPreservesLimits(Attributes::MinimumChargeCurrent::Id, false);
}

TEST_F(TestEnergyEvseManagerLoad, FailedChargingDeadlineAndMaximumRepairCannotRestoreEnabledCharging)
{
    ExpectFailedDeadlineRepairPreservesLimits(Attributes::MinimumChargeCurrent::Id, true);
}

TEST_F(TestEnergyEvseManagerLoad, FailedDischargingDeadlineRepairPreservesInvalidLimitAcrossReboot)
{
    ExpectFailedDeadlineRepairPreservesLimits(Attributes::MaximumDischargeCurrent::Id, false);
}

TEST_F(TestEnergyEvseManagerLoad, LoadsZeroCommandLimitsWrittenByDisable)
{
    // Disable() persists zero for both limits; the next boot must accept them
    WritePersisted(Attributes::MaximumChargeCurrent::Id, int64_t(0));
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, int64_t(0));

    EXPECT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);
}

TEST_F(TestEnergyEvseManagerLoad, LoadsValidCommandLimits)
{
    WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);

    EXPECT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);
}

TEST_F(TestEnergyEvseManagerLoad, RestoredDischargingLimitIsApplied)
{
    // Hardware limits are known before the persisted values are loaded
    ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mManagerDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);

    WritePersisted(Attributes::DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);

    ASSERT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);
    EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);
}

TEST_F(TestEnergyEvseManagerLoad, EnableChargingInterruptedAtMinimumCurrentRestoresDisabled)
{
    ExpectInterruptedEnableChargingRestoresDisabled(Attributes::MinimumChargeCurrent::Id, 0);
}

TEST_F(TestEnergyEvseManagerLoad, EnableChargingInterruptedAtMaximumCurrentRestoresDisabled)
{
    ExpectInterruptedEnableChargingRestoresDisabled(Attributes::MaximumChargeCurrent::Id, 0);
}

TEST_F(TestEnergyEvseManagerLoad, EnableChargingInterruptedAtDeadlineRestoresDisabled)
{
    // The first write (the disabled marker) succeeds and the final deadline write fails
    ExpectInterruptedEnableChargingRestoresDisabled(Attributes::ChargingEnabledUntil::Id, 0b1);
}

TEST_F(TestEnergyEvseManagerLoad, EnableDischargingInterruptedAtDeadlineRestoresDisabled)
{
    ASSERT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, 10000), Status::Success);

    mStorage.AddPoisonKey(PoisonKey(Attributes::DischargingEnabledUntil::Id), -1, 0b1);
    EXPECT_EQ(mDelegate.EnableDischarging(DataModel::NullNullable, kMaximumDischargeCurrent_mA), Status::Failure);
    mStorage.ClearPoisonKeys();

    ASSERT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);
    EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDisabled);

    int64_t limit = -1;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumDischargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, 0);
}

TEST_F(TestEnergyEvseManagerLoad, FactoryResetDefaultsUserMaximumChargeCurrentAndStoresIt)
{
    // Factory reset: nothing stored, and (as in the example app) CircuitCapacity is reported after loading
    ASSERT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), 0);
    int64_t stored = -1;
    EXPECT_NE(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored), CHIP_NO_ERROR);

    // The pending default is applied once CircuitCapacity is known, and written to storage
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);
    ASSERT_EQ(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored), CHIP_NO_ERROR);
    EXPECT_EQ(stored, kCircuitCapacity_mA);

    // A later CircuitCapacity change does not re-apply the default
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(16000), Status::Success);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);
}

TEST_F(TestEnergyEvseManagerLoad, NegativeUserMaximumDefaultsWhenCircuitCapacityIsKnown)
{
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    WritePersisted(Attributes::UserMaximumChargeCurrent::Id, int64_t(-1));

    ASSERT_SUCCESS(mManager.LoadPersistentValues());
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);
    int64_t stored = -1;
    ASSERT_SUCCESS(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored));
    EXPECT_EQ(stored, kCircuitCapacity_mA);
}

TEST_F(TestEnergyEvseManagerLoad, NegativeUserMaximumDefersDefaultUntilCircuitCapacityArrives)
{
    WritePersisted(Attributes::UserMaximumChargeCurrent::Id, int64_t(-1));

    ASSERT_SUCCESS(mManager.LoadPersistentValues());
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), 0);
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);
    int64_t stored = -1;
    ASSERT_SUCCESS(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored));
    EXPECT_EQ(stored, kCircuitCapacity_mA);
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(16000), Status::Success);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), kCircuitCapacity_mA);
}

TEST_F(TestEnergyEvseManagerLoad, ValidUserMaximumRestoreStillPropagatesStorageFailure)
{
    WritePersisted(Attributes::UserMaximumChargeCurrent::Id, int64_t(16000));
    mStorage.AddPoisonKey(PoisonKey(Attributes::UserMaximumChargeCurrent::Id), -1, 0);

    EXPECT_EQ(mManager.LoadPersistentValues(), CHIP_ERROR_PERSISTED_STORAGE_FAILED);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), 0);
    mStorage.ClearPoisonKeys();
}

TEST_F(TestEnergyEvseManagerLoad, ZeroUserMaximumIsRestoredWithoutDefaulting)
{
    WritePersisted(Attributes::UserMaximumChargeCurrent::Id, int64_t(0));

    ASSERT_SUCCESS(mManager.LoadPersistentValues());
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    EXPECT_EQ(mManager.GetUserMaximumChargeCurrent(), 0);
    int64_t stored = -1;
    ASSERT_SUCCESS(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored));
    EXPECT_EQ(stored, 0);
}

TEST_F(TestEnergyEvseManagerLoad, ExpiredChargingDeadlineClearsRestoredChargingValuesOnly)
{
    // Deadline 1 is long past (and 0 is an explicit disable); discharging stays enabled indefinitely
    WritePersisted(Attributes::ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>(1u));
    WritePersisted(Attributes::MinimumChargeCurrent::Id, kMinimumCurrent_mA);
    WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
    WritePersisted(Attributes::DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);

    ASSERT_EQ(mManager.LoadPersistentValues(), CHIP_NO_ERROR);

    EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDischargingEnabled);
    EXPECT_EQ(mManager.GetMinimumChargeCurrent(), 0);

    DataModel::Nullable<uint32_t> enabledUntil;
    ASSERT_EQ(ReadPersisted(Attributes::ChargingEnabledUntil::Id, enabledUntil), CHIP_NO_ERROR);
    ASSERT_FALSE(enabledUntil.IsNull());
    EXPECT_EQ(enabledUntil.Value(), 0u);

    int64_t limit = -1;
    ASSERT_EQ(ReadPersisted(Attributes::MaximumChargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, 0);
    ASSERT_EQ(ReadPersisted(Attributes::MaximumDischargeCurrent::Id, limit), CHIP_NO_ERROR);
    EXPECT_EQ(limit, kMaximumDischargeCurrent_mA);
}

TEST_F(TestEnergyEvseManagerLoad, IndefiniteChargingEnableSurvivesReload)
{
    ASSERT_EQ(mManagerDelegate.EnableCharging(DataModel::NullNullable, kMinimumCurrent_mA, kMaximumChargeCurrent_mA),
              Status::Success);

    // Simulate a reboot with a new delegate and manager reading the same storage
    EvseTargetsDelegate targets;
    EnergyEvseDelegate delegate(targets, mTimerDelegate);
    EnergyEvseManager manager(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                              BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                              EnergyEvseCluster::OptionalCommandSet());
    delegate.SetInstance(&manager);
    ASSERT_SUCCESS(manager.GetCluster().Startup(mClusterContext.Get()));

    ASSERT_EQ(manager.LoadPersistentValues(), CHIP_NO_ERROR);
    EXPECT_EQ(manager.GetSupplyState(), SupplyStateEnum::kChargingEnabled);
    EXPECT_TRUE(manager.GetChargingEnabledUntil().IsNull());

    manager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
    delegate.CancelActiveTimers();
    delegate.SetInstance(nullptr);
}

TEST_F(TestEnergyEvseManagerLoad, IncompleteCommandsDoNotRestoreEnabledSupply)
{
    for (AttributeId missing :
         { Attributes::MinimumChargeCurrent::Id, Attributes::MaximumChargeCurrent::Id, Attributes::MaximumDischargeCurrent::Id })
    {
        WritePersisted(Attributes::ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
        WritePersisted(Attributes::DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
        WritePersisted(Attributes::MinimumChargeCurrent::Id, kMinimumCurrent_mA);
        WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
        WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);
        ASSERT_SUCCESS(mStorage.SyncDeleteKeyValue(PoisonKey(missing).c_str()));

        ASSERT_SUCCESS(mManager.LoadPersistentValues());
        EXPECT_EQ(mManager.GetSupplyState(),
                  missing == Attributes::MaximumDischargeCurrent::Id ? SupplyStateEnum::kChargingEnabled
                                                                     : SupplyStateEnum::kDischargingEnabled);
        DataModel::Nullable<uint32_t> deadline;
        const AttributeId deadlineId = missing == Attributes::MaximumDischargeCurrent::Id ? Attributes::DischargingEnabledUntil::Id
                                                                                          : Attributes::ChargingEnabledUntil::Id;
        ASSERT_SUCCESS(ReadPersisted(deadlineId, deadline));
        EXPECT_EQ(deadline, DataModel::Nullable<uint32_t>(0));
    }
}

TEST_F(TestEnergyEvseManagerLoad, MalformedCommandLimitsKeepSupplyDisabled)
{
    const uint8_t malformed[] = { 1 };
    for (AttributeId damaged :
         { Attributes::MinimumChargeCurrent::Id, Attributes::MaximumChargeCurrent::Id, Attributes::MaximumDischargeCurrent::Id })
    {
        WritePersisted(Attributes::ChargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
        WritePersisted(Attributes::DischargingEnabledUntil::Id, DataModel::Nullable<uint32_t>());
        WritePersisted(Attributes::MinimumChargeCurrent::Id, kMinimumCurrent_mA);
        WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
        WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);
        ASSERT_SUCCESS(mProvider.WriteValue(damaged, ByteSpan(malformed)));

        ASSERT_SUCCESS(mManager.LoadPersistentValues());
        EXPECT_EQ(mManager.GetSupplyState(),
                  damaged == Attributes::MaximumDischargeCurrent::Id ? SupplyStateEnum::kChargingEnabled
                                                                     : SupplyStateEnum::kDischargingEnabled);
    }
}

TEST_F(TestEnergyEvseManagerLoad, NegativeDischargingLimitKeepsSupplyDisabled)
{
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, int64_t(-1));

    ASSERT_SUCCESS(mManager.LoadPersistentValues());
    EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDisabled);
}

TEST_F(TestEnergyEvseManagerLoad, MissingDeadlineClearsRuntimeCommandLimitsAndInMemoryDeadline)
{
    WritePersisted(Attributes::MinimumChargeCurrent::Id, kMinimumCurrent_mA);
    WritePersisted(Attributes::MaximumChargeCurrent::Id, kMaximumChargeCurrent_mA);
    WritePersisted(Attributes::MaximumDischargeCurrent::Id, kMaximumDischargeCurrent_mA);
    ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mManagerDelegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mManagerDelegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_SUCCESS(mManager.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));

    ASSERT_SUCCESS(mManager.LoadPersistentValues());
    EXPECT_EQ(mManager.GetSupplyState(), SupplyStateEnum::kDisabled);
    EXPECT_EQ(mManager.GetChargingEnabledUntil(), DataModel::Nullable<uint32_t>(0));
    EXPECT_EQ(mManager.GetDischargingEnabledUntil(), DataModel::Nullable<uint32_t>(0));
    EXPECT_EQ(mManager.GetMinimumChargeCurrent(), 0);
    EXPECT_EQ(mManager.GetMaximumChargeCurrent(), 0);
    EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), 0);

    ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    ASSERT_EQ(mManagerDelegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
    EXPECT_EQ(mManager.GetMaximumChargeCurrent(), 0);
    EXPECT_EQ(mManager.GetMaximumDischargeCurrent(), 0);

    DataModel::Nullable<uint32_t> storedDeadline;
    EXPECT_EQ(ReadPersisted(Attributes::ChargingEnabledUntil::Id, storedDeadline), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    EXPECT_EQ(ReadPersisted(Attributes::DischargingEnabledUntil::Id, storedDeadline), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
}

TEST_F(TestEnergyEvseManagerLoad, PartialMigrationDefersPersistentRepairAndRecoversAcrossTwoBoots)
{
    DefaultSafeAttributePersistenceProvider legacy;
    ASSERT_SUCCESS(legacy.Init(&mStorage));
    chip::Testing::ScopedSafeAttributePersistenceProvider providerOverride(&legacy);

    ASSERT_SUCCESS(legacy.WriteScalarValue(Path(Attributes::ChargingEnabledUntil::Id), DataModel::Nullable<uint32_t>()));
    ASSERT_SUCCESS(legacy.WriteScalarValue(Path(Attributes::MinimumChargeCurrent::Id), kMinimumCurrent_mA));
    ASSERT_SUCCESS(legacy.WriteScalarValue(Path(Attributes::MaximumChargeCurrent::Id), kMaximumChargeCurrent_mA));
    ASSERT_SUCCESS(legacy.WriteScalarValue(Path(Attributes::DischargingEnabledUntil::Id), DataModel::Nullable<uint32_t>()));
    ASSERT_SUCCESS(legacy.WriteScalarValue(Path(Attributes::MaximumDischargeCurrent::Id), kMaximumDischargeCurrent_mA));

    mStorage.AddPoisonKey(PoisonKey(Attributes::MaximumChargeCurrent::Id), -1, 0);
    mStorage.AddPoisonKey(PoisonKey(Attributes::MaximumDischargeCurrent::Id), -1, 0);

    {
        EvseTargetsDelegate targets;
        EnergyEvseDelegate delegate(targets, mTimerDelegate);
        EnergyEvseManager manager(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                                  BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                                  EnergyEvseCluster::OptionalCommandSet());
        delegate.SetInstance(&manager);
        ASSERT_SUCCESS(manager.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_SUCCESS(manager.LoadPersistentValues());

        EXPECT_EQ(manager.GetSupplyState(), SupplyStateEnum::kDisabled);
        EXPECT_EQ(manager.GetChargingEnabledUntil(), DataModel::Nullable<uint32_t>(0));
        EXPECT_EQ(manager.GetDischargingEnabledUntil(), DataModel::Nullable<uint32_t>(0));
        EXPECT_EQ(manager.GetMinimumChargeCurrent(), 0);
        EXPECT_EQ(manager.GetMaximumChargeCurrent(), 0);
        EXPECT_EQ(manager.GetMaximumDischargeCurrent(), 0);

        DataModel::Nullable<uint32_t> storedDeadline(1u);
        ASSERT_SUCCESS(ReadPersisted(Attributes::ChargingEnabledUntil::Id, storedDeadline));
        EXPECT_TRUE(storedDeadline.IsNull());
        storedDeadline.SetNonNull(1u);
        ASSERT_SUCCESS(ReadPersisted(Attributes::DischargingEnabledUntil::Id, storedDeadline));
        EXPECT_TRUE(storedDeadline.IsNull());

        delegate.CancelActiveTimers();
        manager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        delegate.SetInstance(nullptr);
    }

    mStorage.ClearPoisonKeys();
    {
        EvseTargetsDelegate targets;
        EnergyEvseDelegate delegate(targets, mTimerDelegate);
        EnergyEvseManager manager(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                                  BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                                  EnergyEvseCluster::OptionalCommandSet());
        delegate.SetInstance(&manager);
        ASSERT_EQ(delegate.HwSetMaxHardwareChargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(delegate.HwSetMaxHardwareDischargeCurrentLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_EQ(delegate.HwSetCableAssemblyLimit(kCircuitCapacity_mA), Status::Success);
        ASSERT_SUCCESS(manager.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_EQ(delegate.HwSetCircuitCapacity(kCircuitCapacity_mA), Status::Success);
        ASSERT_SUCCESS(manager.SetUserMaximumChargeCurrent(kCircuitCapacity_mA));
        ASSERT_SUCCESS(manager.LoadPersistentValues());

        EXPECT_EQ(manager.GetSupplyState(), SupplyStateEnum::kEnabled);
        EXPECT_TRUE(manager.GetChargingEnabledUntil().IsNull());
        EXPECT_TRUE(manager.GetDischargingEnabledUntil().IsNull());
        EXPECT_EQ(manager.GetMinimumChargeCurrent(), kMinimumCurrent_mA);
        EXPECT_EQ(manager.GetMaximumChargeCurrent(), kMaximumChargeCurrent_mA);
        EXPECT_EQ(manager.GetMaximumDischargeCurrent(), kMaximumDischargeCurrent_mA);

        delegate.CancelActiveTimers();
        manager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        delegate.SetInstance(nullptr);
    }
}

TEST_F(TestEnergyEvseManagerLoad, PendingUserMaximumMigrationDoesNotCommitFactoryDefault)
{
    DefaultSafeAttributePersistenceProvider legacy;
    ASSERT_SUCCESS(legacy.Init(&mStorage));
    chip::Testing::ScopedSafeAttributePersistenceProvider providerOverride(&legacy);

    ASSERT_SUCCESS(legacy.WriteScalarValue(Path(Attributes::UserMaximumChargeCurrent::Id), int64_t(10000)));
    mStorage.AddPoisonKey(PoisonKey(Attributes::UserMaximumChargeCurrent::Id), -1, 0);

    {
        EvseTargetsDelegate targets;
        EnergyEvseDelegate delegate(targets, mTimerDelegate);
        EnergyEvseManager manager(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                                  BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                                  EnergyEvseCluster::OptionalCommandSet());
        delegate.SetInstance(&manager);
        ASSERT_SUCCESS(manager.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_SUCCESS(manager.LoadPersistentValues());

        mStorage.ClearPoisonKeys();
        ASSERT_EQ(delegate.HwSetCircuitCapacity(20000), Status::Success);
        int64_t stored = -1;
        EXPECT_EQ(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

        delegate.CancelActiveTimers();
        manager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        delegate.SetInstance(nullptr);
    }

    {
        EvseTargetsDelegate targets;
        EnergyEvseDelegate delegate(targets, mTimerDelegate);
        EnergyEvseManager manager(kEndpointId, delegate, BitMask<Feature, uint32_t>(Feature::kChargingPreferences, Feature::kV2x),
                                  BitMask<OptionalAttributes, uint32_t>(OptionalAttributes::kSupportsUserMaximumChargingCurrent),
                                  EnergyEvseCluster::OptionalCommandSet());
        delegate.SetInstance(&manager);
        ASSERT_SUCCESS(manager.GetCluster().Startup(mClusterContext.Get()));
        ASSERT_SUCCESS(manager.LoadPersistentValues());
        ASSERT_EQ(delegate.HwSetCircuitCapacity(20000), Status::Success);

        EXPECT_EQ(manager.GetUserMaximumChargeCurrent(), 10000);
        int64_t stored = -1;
        ASSERT_SUCCESS(ReadPersisted(Attributes::UserMaximumChargeCurrent::Id, stored));
        EXPECT_EQ(stored, 10000);

        delegate.CancelActiveTimers();
        manager.GetCluster().Shutdown(ClusterShutdownType::kClusterShutdown);
        delegate.SetInstance(nullptr);
    }
}

} // namespace
