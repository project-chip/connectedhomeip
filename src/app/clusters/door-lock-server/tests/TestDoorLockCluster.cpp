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

#include <app/clusters/door-lock-server/DoorLockCluster.h>

#include <app/server-cluster/ServerClusterInterfaceRegistry.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/DoorLock/Events.h>
#include <clusters/DoorLock/Metadata.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

#include <lib/support/CHIPMem.h>

#include <array>
#include <cstring>
#include <iterator>
#include <optional>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::DoorLock;
using chip::Testing::ClusterTester;

namespace {

constexpr EndpointId kTestEndpointId = 1;

/// Base for test delegates: neutral implementations of the Aliro virtuals
/// (the tests in this file do not exercise Aliro provisioning).
class TestDelegateBase : public Delegate
{
public:
    CHIP_ERROR GetAliroReaderVerificationKey(MutableByteSpan & verificationKey) override { return CHIP_ERROR_NOT_FOUND; }
    CHIP_ERROR GetAliroReaderGroupIdentifier(MutableByteSpan & groupIdentifier) override { return CHIP_ERROR_NOT_FOUND; }
    CHIP_ERROR GetAliroReaderGroupSubIdentifier(MutableByteSpan & groupSubIdentifier) override { return CHIP_ERROR_NOT_FOUND; }
    CHIP_ERROR GetAliroExpeditedTransactionSupportedProtocolVersionAtIndex(size_t index, MutableByteSpan & protocolVersion) override
    {
        return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
    }
    CHIP_ERROR GetAliroGroupResolvingKey(MutableByteSpan & groupResolvingKey) override { return CHIP_ERROR_NOT_FOUND; }
    CHIP_ERROR GetAliroSupportedBLEUWBProtocolVersionAtIndex(size_t index, MutableByteSpan & protocolVersion) override
    {
        return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
    }
    uint8_t GetAliroBLEAdvertisingVersion() override { return 0; }
    uint16_t GetNumberOfAliroCredentialIssuerKeysSupported() override { return 0; }
    uint16_t GetNumberOfAliroEndpointKeysSupported() override { return 0; }
    CHIP_ERROR SetAliroReaderConfig(const ByteSpan & signingKey, const ByteSpan & verificationKey, const ByteSpan & groupIdentifier,
                                    const Optional<ByteSpan> & groupResolvingKey) override
    {
        return CHIP_ERROR_NOT_FOUND;
    }
    CHIP_ERROR ClearAliroReaderConfig() override { return CHIP_ERROR_NOT_FOUND; }
};

/// Delegate that accepts every hardware actuation request, so command tests
/// exercise the success paths.
class AcceptingDelegate : public TestDelegateBase
{
public:
    std::optional<OperationErrorEnum> HandleDoorLockCommand(const LockOperationRequest & request) override { return std::nullopt; }
    std::optional<OperationErrorEnum> HandleDoorUnlockCommand(const LockOperationRequest & request) override
    {
        return std::nullopt;
    }
    std::optional<OperationErrorEnum> HandleDoorUnboltCommand(const LockOperationRequest & request) override
    {
        return std::nullopt;
    }
};

/// Delegate with an unconfigured Aliro reader: the nullable key getters
/// succeed with an empty span (the cluster reports null for those).
class UnconfiguredAliroDelegate : public TestDelegateBase
{
public:
    CHIP_ERROR GetAliroReaderGroupSubIdentifier(MutableByteSpan & groupSubIdentifier) override
    {
        uint8_t subIdentifier[kAliroReaderGroupSubIdentifierSize] = { 0 };
        std::memcpy(groupSubIdentifier.data(), subIdentifier, sizeof(subIdentifier));
        groupSubIdentifier.reduce_size(sizeof(subIdentifier));
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetAliroReaderVerificationKey(MutableByteSpan & verificationKey) override
    {
        verificationKey.reduce_size(0);
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetAliroReaderGroupIdentifier(MutableByteSpan & groupIdentifier) override
    {
        groupIdentifier.reduce_size(0);
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetAliroGroupResolvingKey(MutableByteSpan & groupResolvingKey) override
    {
        groupResolvingKey.reduce_size(0);
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SetAliroReaderConfig(const ByteSpan & signingKey, const ByteSpan & verificationKey, const ByteSpan & groupIdentifier,
                                    const Optional<ByteSpan> & groupResolvingKey) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR ClearAliroReaderConfig() override { return CHIP_NO_ERROR; }
};

/// A stored Aliro reader configuration: Set records it (a non-empty,
/// readable verification key), Clear removes it.
class StoredAliroReaderDelegate : public UnconfiguredAliroDelegate
{
public:
    CHIP_ERROR GetAliroReaderVerificationKey(MutableByteSpan & verificationKey) override
    {
        if (!mConfigured)
        {
            if (mGetFails)
            {
                return CHIP_ERROR_INCORRECT_STATE;
            }
            verificationKey.reduce_size(0);
            return CHIP_NO_ERROR;
        }
        VerifyOrReturnError(verificationKey.size() >= mStoredVerificationKey.size(), CHIP_ERROR_BUFFER_TOO_SMALL);
        std::memcpy(verificationKey.data(), mStoredVerificationKey.data(), mStoredVerificationKey.size());
        verificationKey.reduce_size(mStoredVerificationKey.size());
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR SetAliroReaderConfig(const ByteSpan & signingKey, const ByteSpan & verificationKey, const ByteSpan & groupIdentifier,
                                    const Optional<ByteSpan> & groupResolvingKey) override
    {
        mConfigured = true;
        mGetFails   = false;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR ClearAliroReaderConfig() override
    {
        mConfigured = false;
        return CHIP_NO_ERROR;
    }

    bool mConfigured                                                            = false;
    bool mGetFails                                                              = false;
    std::array<uint8_t, kAliroReaderVerificationKeySize> mStoredVerificationKey = { 0 };
};

/// Delegate that rejects every hardware actuation request (default behavior of
/// a delegate without a hardware integration).
class RejectingDelegate : public TestDelegateBase
{
public:
    int mLockAttempts = 0;
    std::optional<OperationErrorEnum> HandleDoorLockCommand(const LockOperationRequest & request) override
    {
        mLockAttempts++;
        return OperationErrorEnum::kUnspecified;
    }
};

Config BasicConfig(TimerDelegate & timerDelegate, FabricTable & fabricTable)
{
    Config config(timerDelegate, fabricTable);
    return config;
}

/// TimerDelegateMock recording CancelTimer/StartTimer calls, so tests can
/// verify the TimerDelegate contract (cancel before re-scheduling).
class TrackingTimerDelegate : public TimerDelegateMock
{
public:
    void CancelTimer(TimerContext * context) override
    {
        mCancelCount++;
        TimerDelegateMock::CancelTimer(context);
    }
    CriticalFailure StartTimer(TimerContext * context, chip::System::Clock::Timeout aTimeout) override
    {
        mStartCount++;
        return TimerDelegateMock::StartTimer(context, aTimeout);
    }

    int mCancelCount = 0;
    int mStartCount  = 0;
};

Config FeaturedConfig(TimerDelegate & timerDelegate, FabricTable & fabricTable)
{
    Config config(timerDelegate, fabricTable);
    config.features.Set(Feature::kPinCredential).Set(Feature::kUser).Set(Feature::kDoorPositionSensor).Set(Feature::kUnbolt);
    config.optionalAttributes.language                     = true;
    config.optionalAttributes.ledSettings                  = true;
    config.optionalAttributes.autoRelockTime               = true;
    config.optionalAttributes.soundVolume                  = true;
    config.optionalAttributes.defaultConfigurationRegister = true;
    config.optionalAttributes.doorOpenEvents               = true;
    config.optionalAttributes.doorClosedEvents             = true;
    config.optionalAttributes.openPeriod                   = true;
    config.optionalAttributes.expiringUserTimeout          = true;
    config.numberOfPINUsersSupported                       = 10;
    config.maxPINCodeLength                                = 8;
    config.minPINCodeLength                                = 4;
    config.wrongCodeEntryLimit                             = 5;
    config.userCodeTemporaryDisableTime                    = 10;
    return config;
}

/// PIN-only config without the USR feature, so SendPINOverTheAir exists
/// (it is only present when the User feature is NOT supported and PIN is,
/// and its optional attribute flag is set).
Config PinWithoutUserConfig(TimerDelegate & timerDelegate, FabricTable & fabricTable)
{
    Config config(timerDelegate, fabricTable);
    config.features.Set(Feature::kPinCredential);
    config.optionalAttributes.sendPINOverTheAir = true;
    config.numberOfPINUsersSupported            = 10;
    config.maxPINCodeLength                     = 8;
    config.minPINCodeLength                     = 4;
    config.wrongCodeEntryLimit                  = 5;
    config.userCodeTemporaryDisableTime         = 10;
    return config;
}

/// Aliro config: ALIRO provisioning with BLE UWB.
Config AliroConfig(TimerDelegate & timerDelegate, FabricTable & fabricTable)
{
    Config config(timerDelegate, fabricTable);
    config.features.Set(Feature::kAliroProvisioning).Set(Feature::kAliroBLEUWB);
    return config;
}

/// Fixture with a feature-less cluster (mandatory attributes + lock commands only).
class TestDoorLockClusterBasic : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestDoorLockClusterBasic() : mCluster(kTestEndpointId, mDelegate, BasicConfig(mTimerDelegate, fabricFixture.GetFabricTable()))
    {
        EXPECT_EQ(fabricFixture.SetUpTestFabric(testFabricIndex), CHIP_NO_ERROR);
    }

    void SetUp() override { ASSERT_EQ(mCluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR); }

    AcceptingDelegate mDelegate;
    TimerDelegateMock mTimerDelegate;
    chip::TestPersistentStorageDelegate fabricStorage;
    chip::Testing::FabricTestFixture fabricFixture{ &fabricStorage };
    chip::FabricIndex testFabricIndex = 1;
    DoorLockCluster mCluster;
    ClusterTester tester{ mCluster };
};

/// Fixture with PIN + USR + DPS + UBOLT features and some optional attributes enabled.
class TestDoorLockClusterFeatured : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestDoorLockClusterFeatured() :
        mCluster(kTestEndpointId, mDelegate, FeaturedConfig(mTimerDelegate, fabricFixture.GetFabricTable()))
    {}

    void SetUp() override { ASSERT_EQ(mCluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR); }

    AcceptingDelegate mDelegate;
    TimerDelegateMock mTimerDelegate;
    chip::TestPersistentStorageDelegate fabricStorage;
    chip::Testing::FabricTestFixture fabricFixture{ &fabricStorage };
    DoorLockCluster mCluster;
    ClusterTester tester{ mCluster };
};

TEST_F(TestDoorLockClusterBasic, StartupReadsMandatoryAttributes)
{
    // TC-DRLK 2.1: ClusterRevision is 10 for this cluster revision.
    uint16_t revision = 0;
    ASSERT_EQ(tester.ReadAttribute(Attributes::ClusterRevision::Id, revision), CHIP_NO_ERROR);
    EXPECT_EQ(revision, 10);

    uint32_t featureMap = 0xFFFF;
    ASSERT_EQ(tester.ReadAttribute(Attributes::FeatureMap::Id, featureMap), CHIP_NO_ERROR);
    EXPECT_EQ(featureMap, 0u);

    DataModel::Nullable<DlLockState> lockState;
    ASSERT_EQ(tester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    EXPECT_TRUE(lockState.IsNull());

    DlLockType lockType = DlLockType::kDeadBolt;
    ASSERT_EQ(tester.ReadAttribute(Attributes::LockType::Id, lockType), CHIP_NO_ERROR);
    EXPECT_EQ(lockType, DlLockType::kDeadBolt);

    bool actuatorEnabled = false;
    ASSERT_EQ(tester.ReadAttribute(Attributes::ActuatorEnabled::Id, actuatorEnabled), CHIP_NO_ERROR);
    EXPECT_TRUE(actuatorEnabled);

    OperatingModeEnum mode = OperatingModeEnum::kNormal;
    ASSERT_EQ(tester.ReadAttribute(Attributes::OperatingMode::Id, mode), CHIP_NO_ERROR);
    EXPECT_EQ(mode, OperatingModeEnum::kNormal);
}

TEST_F(TestDoorLockClusterBasic, FeatureGatedAttributesAreAbsent)
{
    // DPS attributes must be absent without the DPS feature.
    DataModel::Nullable<DoorStateEnum> doorState;
    EXPECT_EQ(tester.ReadAttribute(Attributes::DoorState::Id, doorState),
              Protocols::InteractionModel::Status::UnsupportedAttribute);

    // USR attributes must be absent without the USR feature.
    uint16_t users = 0;
    EXPECT_EQ(tester.ReadAttribute(Attributes::NumberOfTotalUsersSupported::Id, users),
              Protocols::InteractionModel::Status::UnsupportedAttribute);

    // Plain optional attributes must be absent when not configured.
    uint32_t autoRelock = 0;
    EXPECT_EQ(tester.ReadAttribute(Attributes::AutoRelockTime::Id, autoRelock),
              Protocols::InteractionModel::Status::UnsupportedAttribute);
}

TEST_F(TestDoorLockClusterBasic, FeatureGatedCommandsAreAbsent)
{
    // UnboltDoor requires the UBOLT feature.
    Commands::UnboltDoor::Type unboltRequest;
    auto result = tester.Invoke(Commands::UnboltDoor::Id, unboltRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status.value().GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::UnsupportedCommand);
    }

    // No command implemented by this stage produces a response without USR.
    EXPECT_TRUE(Testing::IsGeneratedCommandsListEqualTo(mCluster, {}));
}

TEST_F(TestDoorLockClusterBasic, LockDoorWithoutHardwareSupportFails)
{
    // A delegate without a hardware integration rejects the actuation, so the
    // command reports Failure and a LockOperationError event is emitted.
    RejectingDelegate rejectingDelegate;
    TimerDelegateMock timerDelegate;
    DoorLockCluster cluster(kTestEndpointId, rejectingDelegate, BasicConfig(timerDelegate, fabricFixture.GetFabricTable()));
    ClusterTester rejectingTester(cluster);
    ASSERT_EQ(cluster.Startup(rejectingTester.GetServerClusterContext()), CHIP_NO_ERROR);

    Commands::LockDoor::Type request;
    auto result = rejectingTester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status.value().GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }
    EXPECT_EQ(rejectingDelegate.mLockAttempts, 1);

    auto event = rejectingTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        Events::LockOperationError::DecodableType errorData;
        EXPECT_EQ(event.value().GetEventData(errorData), CHIP_NO_ERROR);
        EXPECT_EQ(errorData.lockOperationType, LockOperationTypeEnum::kLock);
        EXPECT_EQ(errorData.operationSource, OperationSourceEnum::kRemote);
    }
}

TEST_F(TestDoorLockClusterFeatured, UnboltDoorAvailableWithFeature)
{
    Commands::UnboltDoor::Type unboltRequest;
    auto result = tester.Invoke(Commands::UnboltDoor::Id, unboltRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status.value().GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }
}

TEST_F(TestDoorLockClusterFeatured, AutoRelockTimeIsWritableWhenEnabled)
{
    uint32_t autoRelock = 0;
    ASSERT_EQ(tester.WriteAttribute(Attributes::AutoRelockTime::Id, static_cast<uint32_t>(10)), CHIP_NO_ERROR);
    ASSERT_EQ(tester.ReadAttribute(Attributes::AutoRelockTime::Id, autoRelock), CHIP_NO_ERROR);
    EXPECT_EQ(autoRelock, 10u);
}

TEST_F(TestDoorLockClusterFeatured, ExpiringUserTimeoutConstraints)
{
    // Spec: ExpiringUserTimeout range is 1-2880 seconds.
    EXPECT_EQ(tester.WriteAttribute(Attributes::ExpiringUserTimeout::Id, static_cast<uint16_t>(0)),
              Protocols::InteractionModel::Status::ConstraintError);
    EXPECT_EQ(tester.WriteAttribute(Attributes::ExpiringUserTimeout::Id, static_cast<uint16_t>(2881)),
              Protocols::InteractionModel::Status::ConstraintError);
    EXPECT_EQ(tester.WriteAttribute(Attributes::ExpiringUserTimeout::Id, static_cast<uint16_t>(1)), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(Attributes::ExpiringUserTimeout::Id, static_cast<uint16_t>(2880)), CHIP_NO_ERROR);
}

TEST_F(TestDoorLockClusterFeatured, OperatingModeMustBeSupported)
{
    // Spec: OperatingModesBitmap uses inverted polarity (a `0` bit marks a
    // supported mode); the 0xFFF6 default supports Normal and NoRemoteLockUnlock.
    uint16_t supportedModes = 0;
    ASSERT_EQ(tester.ReadAttribute(Attributes::SupportedOperatingModes::Id, supportedModes), CHIP_NO_ERROR);
    EXPECT_EQ(supportedModes, 0xFFF6u);

    // Privacy mode is not supported -> rejected.
    EXPECT_EQ(tester.WriteAttribute(Attributes::OperatingMode::Id, OperatingModeEnum::kPrivacy),
              Protocols::InteractionModel::Status::ConstraintError);

    // Unknown enum values are rejected.
    EXPECT_EQ(tester.WriteAttribute(Attributes::OperatingMode::Id, OperatingModeEnum::kUnknownEnumValue),
              Protocols::InteractionModel::Status::ConstraintError);

    // kNoRemoteLockUnlock is supported -> accepted.
    EXPECT_EQ(tester.WriteAttribute(Attributes::OperatingMode::Id, OperatingModeEnum::kNoRemoteLockUnlock), CHIP_NO_ERROR);

    OperatingModeEnum mode = OperatingModeEnum::kNormal;
    ASSERT_EQ(tester.ReadAttribute(Attributes::OperatingMode::Id, mode), CHIP_NO_ERROR);
    EXPECT_EQ(mode, OperatingModeEnum::kNoRemoteLockUnlock);
}

TEST_F(TestDoorLockClusterFeatured, LanguageWriteIsSuppressedWhenUnchanged)
{
    ASSERT_EQ(tester.WriteAttribute(Attributes::Language::Id, CharSpan::fromCharString("en")), CHIP_NO_ERROR);
    const size_t dirtyAfterSet = tester.GetDirtyList().size();

    // Writing the current value again does not mark the attribute dirty.
    EXPECT_EQ(tester.WriteAttribute(Attributes::Language::Id, CharSpan::fromCharString("en")), CHIP_NO_ERROR);
    EXPECT_EQ(tester.GetDirtyList().size(), dirtyAfterSet);

    // A different value marks it dirty again.
    ASSERT_EQ(tester.WriteAttribute(Attributes::Language::Id, CharSpan::fromCharString("fr")), CHIP_NO_ERROR);
    EXPECT_EQ(tester.GetDirtyList().size(), dirtyAfterSet + 1);
}

TEST_F(TestDoorLockClusterFeatured, LEDSettingsAndSoundVolumeBounds)
{
    // Spec: LEDSettings is 0-2 and SoundVolume is 0-3.
    EXPECT_EQ(tester.WriteAttribute(Attributes::LEDSettings::Id, static_cast<uint8_t>(3)),
              Protocols::InteractionModel::Status::ConstraintError);
    EXPECT_EQ(tester.WriteAttribute(Attributes::LEDSettings::Id, static_cast<uint8_t>(2)), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(Attributes::SoundVolume::Id, static_cast<uint8_t>(4)),
              Protocols::InteractionModel::Status::ConstraintError);
    EXPECT_EQ(tester.WriteAttribute(Attributes::SoundVolume::Id, static_cast<uint8_t>(3)), CHIP_NO_ERROR);
}

TEST_F(TestDoorLockClusterFeatured, LanguageLengthConstraint)
{
    // Spec: Language is a char string with max length 3.
    EXPECT_EQ(tester.WriteAttribute(Attributes::Language::Id, CharSpan::fromCharString("ende")),
              Protocols::InteractionModel::Status::ConstraintError);
    EXPECT_EQ(tester.WriteAttribute(Attributes::Language::Id, CharSpan::fromCharString("en")), CHIP_NO_ERROR);
}

TEST_F(TestDoorLockClusterFeatured, LockoutEngagesAfterWrongCodeLimit)
{
    // Wrong-code entries count up to WrongCodeEntryLimit, then the lockout
    // window (UserCodeTemporaryDisableTime) engages and an alarm is emitted.
    for (int i = 0; i < 4; i++)
    {
        ASSERT_EQ(mCluster.HandleWrongCodeEntry(), CHIP_NO_ERROR);
        EXPECT_FALSE(mCluster.IsLockoutEngaged());
    }

    // Fifth wrong entry (limit is 5) engages the lockout.
    ASSERT_EQ(mCluster.HandleWrongCodeEntry(), CHIP_NO_ERROR);
    EXPECT_TRUE(mCluster.IsLockoutEngaged());

    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        Events::DoorLockAlarm::DecodableType alarmData;
        EXPECT_EQ(event.value().GetEventData(alarmData), CHIP_NO_ERROR);
        EXPECT_EQ(alarmData.alarmCode, AlarmCodeEnum::kWrongCodeEntryLimit);
    }
}

TEST_F(TestDoorLockClusterFeatured, RemoteOperationsIgnoredDuringLockout)
{
    // Engage the lockout.
    for (int i = 0; i < 5; i++)
    {
        ASSERT_EQ(mCluster.HandleWrongCodeEntry(), CHIP_NO_ERROR);
    }
    EXPECT_TRUE(mCluster.IsLockoutEngaged());

    // Consume the DoorLockAlarm event emitted by the lockout engagement.
    ASSERT_TRUE(tester.GetNextGeneratedEvent().has_value());

    // While locked out, remote lock/unlock attempts are ignored (no event).
    Commands::LockDoor::Type request;
    auto result = tester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status.value().GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());
}

TEST_F(TestDoorLockClusterFeatured, AutoRelockAfterUnlock)
{
    // Configure AutoRelockTime = 10 seconds.
    ASSERT_EQ(tester.WriteAttribute(Attributes::AutoRelockTime::Id, static_cast<uint32_t>(10)), CHIP_NO_ERROR);

    // Unlock: the lock state changes and the auto-relock timer is scheduled.
    DataModel::Nullable<uint16_t> noUser;
    ASSERT_EQ(mCluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                    DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);

    // Advance past the timeout: the lock relocks itself with an auto source.
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(11));
    DataModel::Nullable<DlLockState> lockState;
    ASSERT_EQ(tester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kLocked);
}

TEST_F(TestDoorLockClusterFeatured, NoAutoRelockWhenDisabled)
{
    // AutoRelockTime is 0 by default: unlocking does not schedule a relock.
    DataModel::Nullable<uint16_t> noUser;
    ASSERT_EQ(mCluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                    DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);

    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(1000));
    DataModel::Nullable<DlLockState> lockState;
    ASSERT_EQ(tester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kUnlocked);
}

TEST_F(TestDoorLockClusterFeatured, RescheduledAutoRelockCancelsPendingTimer)
{
    // TimerDelegate::StartTimer requires cancelling a pending timer for the
    // same context first: a re-schedule must replace the previous auto-relock.
    TrackingTimerDelegate timerDelegate;
    DoorLockCluster cluster(kTestEndpointId, mDelegate, FeaturedConfig(timerDelegate, fabricFixture.GetFabricTable()));
    ClusterTester relockTester(cluster);
    ASSERT_EQ(cluster.Startup(relockTester.GetServerClusterContext()), CHIP_NO_ERROR);

    ASSERT_EQ(relockTester.WriteAttribute(Attributes::AutoRelockTime::Id, static_cast<uint32_t>(10)), CHIP_NO_ERROR);

    DataModel::Nullable<uint16_t> noUser;
    ASSERT_EQ(cluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                   DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);
    // Snapshot after the first schedule (which itself cancelled the previous
    // relock timer, if any, under the cancel-before-start contract).
    const int cancelAfterFirstSchedule = timerDelegate.mCancelCount;

    // A second unlock re-schedules: the pending timer is cancelled first.
    ASSERT_EQ(cluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                   DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);
    EXPECT_EQ(timerDelegate.mCancelCount, cancelAfterFirstSchedule + 1);

    // The re-scheduled relock still fires once.
    timerDelegate.AdvanceClock(System::Clock::Seconds32(10));
    DataModel::Nullable<DlLockState> lockState;
    ASSERT_EQ(relockTester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kLocked);
}

TEST_F(TestDoorLockClusterFeatured, AutoRelockAfterUnlockCommand)
{
    // A successful UnlockDoor command starts the auto-relock countdown using
    // AutoRelockTime, even when the lock operation reports Unlatch (UBOLT).
    ASSERT_EQ(tester.WriteAttribute(Attributes::AutoRelockTime::Id, static_cast<uint32_t>(10)), CHIP_NO_ERROR);

    Commands::UnlockDoor::Type request;
    auto result = tester.Invoke(Commands::UnlockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status.value().GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }

    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(11));
    DataModel::Nullable<DlLockState> lockState;
    ASSERT_EQ(tester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kLocked);
}

TEST_F(TestDoorLockClusterFeatured, LockCancelsPendingAutoRelockTimer)
{
    // A lock operation while an auto-relock timer is pending makes the timer
    // obsolete: the stale timer must not relock a door that is later unlocked
    // again with AutoRelockTime == 0.
    ASSERT_EQ(tester.WriteAttribute(Attributes::AutoRelockTime::Id, static_cast<uint32_t>(10)), CHIP_NO_ERROR);

    DataModel::Nullable<uint16_t> noUser;
    ASSERT_EQ(mCluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                    DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);
    ASSERT_EQ(mCluster.SetLockState(DlLockState::kLocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                    DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);

    // Unlock again with AutoRelockTime == 0: nothing re-schedules the relock.
    ASSERT_EQ(tester.WriteAttribute(Attributes::AutoRelockTime::Id, static_cast<uint32_t>(0)), CHIP_NO_ERROR);
    ASSERT_EQ(mCluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kManual, noUser, Span<const CredentialStruct>(),
                                    DataModel::Nullable<FabricIndex>(), DataModel::Nullable<NodeId>()),
              CHIP_NO_ERROR);

    // The stale timer from the first unlock must not fire.
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(11));
    DataModel::Nullable<DlLockState> lockState;
    ASSERT_EQ(tester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kUnlocked);
}

/// Fixture with the Aliro provisioning + BLE UWB features.
class TestDoorLockClusterAliro : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestDoorLockClusterAliro() : mCluster(kTestEndpointId, mDelegate, AliroConfig(mTimerDelegate, fabricFixture.GetFabricTable()))
    {}

    void SetUp() override { ASSERT_EQ(mCluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR); }

    StoredAliroReaderDelegate mDelegate;
    TimerDelegateMock mTimerDelegate;
    chip::TestPersistentStorageDelegate fabricStorage;
    chip::Testing::FabricTestFixture fabricFixture{ &fabricStorage };
    DoorLockCluster mCluster;
    ClusterTester tester{ mCluster };
};

TEST_F(TestDoorLockClusterFeatured, SendPINOverTheAirAbsentWithUserFeature)
{
    // Spec conformance: SendPINOverTheAir exists only when USR is NOT
    // supported (with USR the credentials belong to user records).
    bool sendPin = false;
    EXPECT_EQ(tester.ReadAttribute(Attributes::SendPINOverTheAir::Id, sendPin),
              Protocols::InteractionModel::Status::UnsupportedAttribute);
}

TEST_F(TestDoorLockClusterFeatured, SendPINOverTheAirPresentWithoutUserFeature)
{
    // With PIN but without USR, SendPINOverTheAir is present and writable.
    TrackingTimerDelegate timerDelegate;
    DoorLockCluster cluster(kTestEndpointId, mDelegate, PinWithoutUserConfig(timerDelegate, fabricFixture.GetFabricTable()));
    ClusterTester pinTester(cluster);
    ASSERT_EQ(cluster.Startup(pinTester.GetServerClusterContext()), CHIP_NO_ERROR);

    bool sendPin = true;
    ASSERT_EQ(pinTester.ReadAttribute(Attributes::SendPINOverTheAir::Id, sendPin), CHIP_NO_ERROR);
    EXPECT_FALSE(sendPin);

    ASSERT_EQ(pinTester.WriteAttribute(Attributes::SendPINOverTheAir::Id, true), CHIP_NO_ERROR);
    ASSERT_EQ(pinTester.ReadAttribute(Attributes::SendPINOverTheAir::Id, sendPin), CHIP_NO_ERROR);
    EXPECT_TRUE(sendPin);
}

TEST_F(TestDoorLockClusterFeatured, DoorPositionCountersAreWritable)
{
    // Spec 9.2.3.5-9.2.3.7: DoorOpenEvents, DoorClosedEvents and OpenPeriod
    // are RW VM attributes.
    ASSERT_EQ(tester.WriteAttribute(Attributes::DoorOpenEvents::Id, static_cast<uint32_t>(10)), CHIP_NO_ERROR);
    ASSERT_EQ(tester.WriteAttribute(Attributes::DoorClosedEvents::Id, static_cast<uint32_t>(11)), CHIP_NO_ERROR);
    ASSERT_EQ(tester.WriteAttribute(Attributes::OpenPeriod::Id, static_cast<uint16_t>(2)), CHIP_NO_ERROR);

    uint32_t openEvents = 0;
    ASSERT_EQ(tester.ReadAttribute(Attributes::DoorOpenEvents::Id, openEvents), CHIP_NO_ERROR);
    EXPECT_EQ(openEvents, 10u);
    uint32_t closedEvents = 0;
    ASSERT_EQ(tester.ReadAttribute(Attributes::DoorClosedEvents::Id, closedEvents), CHIP_NO_ERROR);
    EXPECT_EQ(closedEvents, 11u);
    uint16_t openPeriod = 0;
    ASSERT_EQ(tester.ReadAttribute(Attributes::OpenPeriod::Id, openPeriod), CHIP_NO_ERROR);
    EXPECT_EQ(openPeriod, 2u);
}

TEST_F(TestDoorLockClusterFeatured, DefaultConfigurationRegisterIsReadOnly)
{
    // Spec 9.2.9.28: DefaultConfigurationRegister is read-only (R V): the
    // attribute is readable, but any write to it fails.
    BitMask<DlDefaultConfigurationRegister> value;
    ASSERT_EQ(tester.ReadAttribute(Attributes::DefaultConfigurationRegister::Id, value), CHIP_NO_ERROR);
    EXPECT_EQ(tester.WriteAttribute(Attributes::DefaultConfigurationRegister::Id, value), CHIP_IM_GLOBAL_STATUS(UnsupportedWrite));
}

TEST_F(TestDoorLockClusterAliro, UnconfiguredAliroKeysReadAsNull)
{
    // Spec 9.2.9.x: the Aliro reader attributes SHALL be null when no reader
    // configuration is provisioned.
    DataModel::Nullable<ByteSpan> verificationKey;
    ASSERT_EQ(tester.ReadAttribute(Attributes::AliroReaderVerificationKey::Id, verificationKey), CHIP_NO_ERROR);
    EXPECT_TRUE(verificationKey.IsNull());

    DataModel::Nullable<ByteSpan> groupIdentifier;
    ASSERT_EQ(tester.ReadAttribute(Attributes::AliroReaderGroupIdentifier::Id, groupIdentifier), CHIP_NO_ERROR);
    EXPECT_TRUE(groupIdentifier.IsNull());

    DataModel::Nullable<ByteSpan> groupResolvingKey;
    ASSERT_EQ(tester.ReadAttribute(Attributes::AliroGroupResolvingKey::Id, groupResolvingKey), CHIP_NO_ERROR);
    EXPECT_TRUE(groupResolvingKey.IsNull());
}

TEST_F(TestDoorLockClusterAliro, ReaderGroupSubIdentifierIsNotNullable)
{
    // The group subidentifier is mandatory and NOT nullable: reading it with
    // a plain (non-nullable) type must succeed.
    ByteSpan groupSubIdentifier;
    ASSERT_EQ(tester.ReadAttribute(Attributes::AliroReaderGroupSubIdentifier::Id, groupSubIdentifier), CHIP_NO_ERROR);
}

} // namespace

// =============================================================================
// Storage delegate: an in-RAM user / credential / schedule database, mirroring
// the application data model. Used for the user/credential/schedule/aliro
// command tests.
// =============================================================================

namespace {

constexpr size_t kStorageUsers        = 10;
constexpr size_t kStorageCredentials  = 10;
constexpr uint16_t kClearAllUserIndex = 0xFFFE;
// The schedule clear-all wildcard: 0xFE on the wire (0xFFFE in the event).
constexpr uint8_t kDoorLockAllSchedulesIndex = 0xFE;
// Seed slot lists carry the uint16_t type of the userIndex field: ranged-for
// literal lists would otherwise deduce unsigned int and trip -Wconversion.
constexpr uint16_t kSeedUserSlots12[] = { 1, 2 };
constexpr uint16_t kSeedUserSlots13[] = { 1, 3 };
// Rows are keyed by the credential type: 0 = programming PIN, 1 = PIN,
// 2 = RFID, 3 = fingerprint, 4 = finger vein, and the Aliro key types follow
// (the to_underlying values of CredentialTypeEnum).
constexpr size_t kStorageCredentialTypes     = 9;
constexpr size_t kStorageSchedules           = 10;
constexpr uint8_t kStorageCredentialsPerUser = 5;

class StorageDelegate : public TestDelegateBase
{
public:
    uint16_t GetNumberOfAliroCredentialIssuerKeysSupported() override { return mAliroIssuerKeys; }
    uint16_t GetNumberOfAliroEndpointKeysSupported() override { return mAliroEndpointKeys; }

    std::optional<OperationErrorEnum> HandleDoorLockCommand(const LockOperationRequest & request) override
    {
        return acceptHardware ? std::nullopt : TestDelegateBase::HandleDoorLockCommand(request);
    }
    std::optional<OperationErrorEnum> HandleDoorUnlockCommand(const LockOperationRequest & request) override
    {
        return acceptHardware ? std::nullopt : TestDelegateBase::HandleDoorUnlockCommand(request);
    }
    std::optional<OperationErrorEnum> HandleDoorUnboltCommand(const LockOperationRequest & request) override
    {
        return acceptHardware ? std::nullopt : TestDelegateBase::HandleDoorUnboltCommand(request);
    }

    // Off by default: the storage tests do not actuate hardware.
    bool acceptHardware = false;

    uint16_t mAliroIssuerKeys   = 4;
    uint16_t mAliroEndpointKeys = 4;

public:
    bool GetUser(UserIndex userIndex, UserInfo & user) const override
    {
        VerifyOrReturnValue(userIndex.IsWithin(static_cast<uint16_t>(kStorageUsers)), false);
        // Test hook: lookups at and after this slot fail, to exercise the
        // next-occupied-user scan's error path.
        if (failGetUserFromSlot.HasValue() && userIndex.OneBased() >= failGetUserFromSlot.Value().OneBased())
        {
            return false;
        }
        user = mUsers[userIndex.ZeroBased()];
        return true;
    }

    bool SetUser(UserIndex userIndex, FabricIndex creator, FabricIndex modifier, const CharSpan & userName, uint32_t uniqueId,
                 UserStatusEnum userStatus, UserTypeEnum userType, CredentialRuleEnum credentialRule,
                 const CredentialStruct * credentials, size_t totalCredentials) override
    {
        VerifyOrReturnValue(userIndex.IsWithin(static_cast<uint16_t>(kStorageUsers)), false);
        // Test hook: SetUser rejects this slot, to exercise the command
        // handlers' error rollback (the slot's credentials stay untouched).
        if (failSetUserSlot.HasValue() && failSetUserSlot.Value().OneBased() - 1 == userIndex.ZeroBased())
        {
            return false;
        }
        // Copy the credentials into owned storage: callers pass buffers that
        // may go out of scope (or get modified) right after this call.
        VerifyOrReturnValue(totalCredentials == 0 || (credentials != nullptr && totalCredentials <= kStorageCredentialsPerUser),
                            false);
        auto & user     = mUsers[userIndex.ZeroBased()];
        const auto zero = userIndex.ZeroBased();
        VerifyOrReturnValue(userName.size() <= kDoorLockMaxUsernameSize, false);
        MutableCharSpan storedName(mUserNames[zero]);
        LogErrorOnFailure(CopyCharSpanToMutableCharSpan(userName, storedName));
        user.userName           = CharSpan(mUserNames[zero], userName.size());
        user.userUniqueId       = uniqueId;
        user.userStatus         = userStatus;
        user.userType           = userType;
        user.credentialRule     = credentialRule;
        user.creationSource     = DlAssetSource::kMatterIM;
        user.createdBy          = creator;
        user.modificationSource = DlAssetSource::kMatterIM;
        user.lastModifiedBy     = modifier;
        for (size_t i = 0; i < totalCredentials; i++)
        {
            mUserCredentialsBacking[zero][i] = credentials[i];
        }
        user.credentials = Span<const CredentialStruct>(mUserCredentialsBacking[zero], totalCredentials);
        return true;
    }

    bool ClearUser(UserIndex userIndex) override
    {
        VerifyOrReturnValue(userIndex.IsWithin(static_cast<uint16_t>(kStorageUsers)), false);
        const auto index = userIndex.ZeroBased();

        // Clearing an available slot is a no-op per the delegate contract, so
        // the failure hook only applies to occupied rows.
        const auto savedCredentials = mUsers[index].credentials;
        if (failClearUserSlot.HasValue() && failClearUserSlot.Value().OneBased() - 1 == index &&
            UserStatusEnum::kAvailable != mUsers[index].userStatus)
        {
            return false;
        }

        // The saved span points into the backing storage: clear the
        // referenced credential rows first, then wipe the backing.
        for (const auto & credential : savedCredentials)
        {
            mCredentials[to_underlying(credential.credentialType)][credential.credentialIndex] = StorageCredentialInfo{};
        }
        mUsers[index] = UserInfo{};
        for (auto & credential : mUserCredentialsBacking[index])
        {
            credential = CredentialStruct{};
        }
        for (auto & schedule : mWeekDaySchedules[index])
        {
            schedule = WeekDaySlot{};
        }
        for (auto & schedule : mYearDaySchedules[index])
        {
            schedule = YearDaySlot{};
        }
        return true;
    }

    bool GetCredential(CredentialIndex credentialIndex, CredentialTypeEnum credentialType,
                       CredentialInfo & credential) const override
    {
        VerifyOrReturnValue(
            to_underlying(credentialType) < kStorageCredentialTypes && IsValidCredentialIndex(credentialIndex.OneBased()), false);
        credential = mCredentials[to_underlying(credentialType)][credentialIndex.OneBased()];
        return true;
    }

    bool SetCredential(CredentialIndex credentialIndex, FabricIndex creator, FabricIndex modifier,
                       DlCredentialStatus credentialStatus, CredentialTypeEnum credentialType,
                       const ByteSpan & credentialData) override
    {
        // Test hook: credential writes of this type fail, to exercise the
        // command handlers' error cleanup.
        if (failSetCredentialType.HasValue() && failSetCredentialType.Value() == credentialType)
        {
            return false;
        }
        VerifyOrReturnValue(
            to_underlying(credentialType) < kStorageCredentialTypes && IsValidCredentialIndex(credentialIndex.OneBased()), false);

        auto & slot = mCredentials[to_underlying(credentialType)][credentialIndex.OneBased()];
        if (credentialStatus == DlCredentialStatus::kAvailable)
        {
            slot = StorageCredentialInfo{};
            return true;
        }

        VerifyOrReturnValue(credentialData.size() <= sizeof(slot.mCredentialDataBuffer), false);
        slot.status             = DlCredentialStatus::kOccupied;
        slot.credentialType     = credentialType;
        slot.creationSource     = credentialData.empty() ? DlAssetSource::kUnspecified : DlAssetSource::kMatterIM;
        slot.createdBy          = creator;
        slot.modificationSource = DlAssetSource::kMatterIM;
        slot.lastModifiedBy     = modifier;
        if (!credentialData.empty())
        {
            memmove(slot.mCredentialDataBuffer, credentialData.data(), credentialData.size());
        }
        slot.credentialData = ByteSpan(reinterpret_cast<uint8_t *>(slot.mCredentialDataBuffer), credentialData.size());
        return true;
    }

    DlStatus GetSchedule(ScheduleIndex weekDayIndex, UserIndex userIndex, WeekDaySchedule & schedule) const override
    {
        VerifyOrReturnValue(IsValidScheduleIndex(weekDayIndex.OneBased(), userIndex.OneBased()), DlStatus::kFailure);
        auto & slot = mWeekDaySchedules[userIndex.ZeroBased()][weekDayIndex.ZeroBased()];
        if (slot.status != DlScheduleStatus::kOccupied)
        {
            return DlStatus::kNotFound;
        }
        schedule = slot.schedule;
        return DlStatus::kSuccess;
    }

    DlStatus SetSchedule(ScheduleIndex weekDayIndex, UserIndex userIndex, DlScheduleStatus status, DaysMaskMap daysMask,
                         uint8_t startHour, uint8_t startMinute, uint8_t endHour, uint8_t endMinute) override
    {
        // Test hook: a clear write to this slot fails, for the bulk-clear
        // partial-failure path.
        if (status == DlScheduleStatus::kAvailable && failScheduleClearSlot.HasValue() &&
            failScheduleClearSlot.Value() == weekDayIndex.OneBased())
        {
            return DlStatus::kFailure;
        }
        VerifyOrReturnValue(IsValidScheduleIndex(weekDayIndex.OneBased(), userIndex.OneBased()), DlStatus::kFailure);
        auto & slot = mWeekDaySchedules[userIndex.ZeroBased()][weekDayIndex.ZeroBased()];
        if (status == DlScheduleStatus::kAvailable && slot.status == DlScheduleStatus::kAvailable)
        {
            return DlStatus::kNotFound;
        }
        slot.status   = status;
        slot.schedule = WeekDaySchedule{ daysMask, startHour, startMinute, endHour, endMinute };
        return DlStatus::kSuccess;
    }

    DlStatus GetSchedule(ScheduleIndex yearDayIndex, UserIndex userIndex, YearDaySchedule & schedule) const override
    {
        VerifyOrReturnValue(IsValidScheduleIndex(yearDayIndex.OneBased(), userIndex.OneBased()), DlStatus::kFailure);
        auto & slot = mYearDaySchedules[userIndex.ZeroBased()][yearDayIndex.ZeroBased()];
        if (slot.status != DlScheduleStatus::kOccupied)
        {
            return DlStatus::kNotFound;
        }
        schedule = slot.schedule;
        return DlStatus::kSuccess;
    }

    DlStatus SetSchedule(ScheduleIndex yearDayIndex, UserIndex userIndex, DlScheduleStatus status, uint32_t localStartTime,
                         uint32_t localEndTime) override
    {
        if (status == DlScheduleStatus::kAvailable && failScheduleClearSlot.HasValue() &&
            failScheduleClearSlot.Value() == yearDayIndex.OneBased() + 100)
        {
            return DlStatus::kFailure;
        }
        VerifyOrReturnValue(IsValidScheduleIndex(yearDayIndex.OneBased(), userIndex.OneBased()), DlStatus::kFailure);
        auto & slot = mYearDaySchedules[userIndex.ZeroBased()][yearDayIndex.ZeroBased()];
        if (status == DlScheduleStatus::kAvailable && slot.status == DlScheduleStatus::kAvailable)
        {
            return DlStatus::kNotFound;
        }
        slot.status   = status;
        slot.schedule = YearDaySchedule{ localStartTime, localEndTime };
        return DlStatus::kSuccess;
    }

    DlStatus GetSchedule(ScheduleIndex holidayIndex, HolidaySchedule & schedule) const override
    {
        VerifyOrReturnValue(holidayIndex.IsWithin(static_cast<uint8_t>(kStorageSchedules)), DlStatus::kFailure);
        auto & slot = mHolidaySchedules[holidayIndex.ZeroBased()];
        if (slot.status != DlScheduleStatus::kOccupied)
        {
            return DlStatus::kNotFound;
        }
        schedule = slot.schedule;
        return DlStatus::kSuccess;
    }

    DlStatus SetSchedule(ScheduleIndex holidayIndex, DlScheduleStatus status, uint32_t localStartTime, uint32_t localEndTime,
                         OperatingModeEnum operatingMode) override
    {
        VerifyOrReturnValue(holidayIndex.IsWithin(static_cast<uint8_t>(kStorageSchedules)), DlStatus::kFailure);
        auto & slot = mHolidaySchedules[holidayIndex.ZeroBased()];
        if (status == DlScheduleStatus::kAvailable && slot.status == DlScheduleStatus::kAvailable)
        {
            return DlStatus::kNotFound;
        }
        slot.status   = status;
        slot.schedule = HolidaySchedule{ localStartTime, localEndTime, operatingMode };
        return DlStatus::kSuccess;
    }

    /// Test hook: lookups at and after this slot fail.
    chip::Optional<UserIndex> failGetUserFromSlot;
    /// Test hook: ClearUser rejects this slot (leaving storage untouched for
    /// the whole batch).
    chip::Optional<UserIndex> failClearUserSlot;
    /// Test hook: SetCredential rejects writes of this credential type.
    chip::Optional<CredentialTypeEnum> failSetCredentialType;
    /// Test hook: SetUser rejects (leaving storage untouched) writes to this slot.
    chip::Optional<UserIndex> failSetUserSlot;
    /// Test hook: a schedule clear write to this weekday slot (or year-day
    /// slot + 100) fails, to exercise the bulk-clear partial-failure path.
    chip::Optional<uint8_t> failScheduleClearSlot;

    size_t fabricRemovedCalls = 0;

    void OnFabricRemoved(chip::FabricIndex fabricIndex) override { fabricRemovedCalls++; }

    UserStatusEnum StoredUserStatus(UserIndex userIndex) const { return mUsers[userIndex.ZeroBased()].userStatus; }

    CharSpan StoredUserName(UserIndex userIndex) const { return mUsers[userIndex.ZeroBased()].userName; }

    bool IsWeekDayScheduleOccupied(UserIndex userIndex, ScheduleIndex weekDayIndex) const
    {
        return mWeekDaySchedules[userIndex.ZeroBased()][weekDayIndex.ZeroBased()].status == DlScheduleStatus::kOccupied;
    }

    bool IsYearDayScheduleOccupied(UserIndex userIndex, ScheduleIndex yearDayIndex) const
    {
        return mYearDaySchedules[userIndex.ZeroBased()][yearDayIndex.ZeroBased()].status == DlScheduleStatus::kOccupied;
    }

    /// Returns the number of currently occupied user slots.
    size_t OccupiedUsers() const
    {
        size_t occupied = 0;
        for (auto & user : mUsers)
        {
            if (user.userStatus != UserStatusEnum::kAvailable)
            {
                occupied++;
            }
        }
        return occupied;
    }

private:
    // The delegate database holds slots 0..kStorageCredentials: 0 is the
    // programming-PIN slot, 1..kStorageCredentials the regular ones.
    static bool IsValidCredentialIndex(uint16_t credentialIndex) { return credentialIndex <= kStorageCredentials; }
    static bool IsValidScheduleIndex(uint8_t scheduleIndex, uint16_t userIndex)
    {
        return scheduleIndex >= 1 && scheduleIndex <= kStorageSchedules && userIndex >= 1 && userIndex <= kStorageUsers;
    }

    struct StorageCredentialInfo : public CredentialInfo
    {
        char mCredentialDataBuffer[65];
    };

    struct WeekDaySlot
    {
        DlScheduleStatus status = DlScheduleStatus::kAvailable;
        WeekDaySchedule schedule{ DaysMaskMap(0) };
    };
    struct YearDaySlot
    {
        DlScheduleStatus status = DlScheduleStatus::kAvailable;
        YearDaySchedule schedule{};
    };
    struct HolidaySlot
    {
        DlScheduleStatus status = DlScheduleStatus::kAvailable;
        HolidaySchedule schedule{};
    };

    UserInfo mUsers[kStorageUsers]{};
    char mUserNames[kStorageUsers][kDoorLockUsernameBufferSize];
    CredentialStruct mUserCredentialsBacking[kStorageUsers][kStorageCredentialsPerUser];
    StorageCredentialInfo mCredentials[kStorageCredentialTypes][kStorageCredentials + 1]{};
    WeekDaySlot mWeekDaySchedules[kStorageUsers][kStorageSchedules];
    YearDaySlot mYearDaySchedules[kStorageUsers][kStorageSchedules];
    HolidaySlot mHolidaySchedules[kStorageSchedules];
};
} // namespace

/// Storage config: PIN + RFID + user management + all schedules, capacities
/// matching the storage delegate database.
Config StorageConfig(TimerDelegate & timerDelegate, FabricTable & fabricTable)
{
    Config config(timerDelegate, fabricTable);
    config.features.Set(Feature::kPinCredential)
        .Set(Feature::kRfidCredential)
        .Set(Feature::kUser)
        .Set(Feature::kWeekDayAccessSchedules)
        .Set(Feature::kYearDayAccessSchedules)
        .Set(Feature::kHolidaySchedules);
    config.numberOfTotalUsersSupported         = kStorageUsers;
    config.numberOfPINUsersSupported           = kStorageCredentials;
    config.numberOfRFIDUsersSupported          = kStorageCredentials;
    config.numberOfWeekDaySchedulesPerUser     = kStorageSchedules;
    config.numberOfYearDaySchedulesPerUser     = kStorageSchedules;
    config.numberOfHolidaySchedulesSupported   = kStorageSchedules;
    config.numberOfCredentialsSupportedPerUser = kStorageCredentialsPerUser;
    config.maxPINCodeLength                    = 8;
    config.minPINCodeLength                    = 4;
    config.maxRFIDCodeLength                   = 20;
    config.minRFIDCodeLength                   = 10;
    config.wrongCodeEntryLimit                 = 5;
    config.userCodeTemporaryDisableTime        = 10;
    // EnableAutoRelock = false (no relock in the storage tests).
    return config;
}

class TestDoorLockClusterStorage : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    TestDoorLockClusterStorage() :
        mDelegate(chip::Platform::MakeUnique<StorageDelegate>()),
        mCluster(kTestEndpointId, *mDelegate, StorageConfig(mTimerDelegate, fabricFixture.GetFabricTable()))
    {}

    void SetUp() override { ASSERT_EQ(mCluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR); }

    // The delegate's database exceeds the pw unit-test memory pool when the
    // fixture instance itself grows: keep it on the heap so every test
    // fixture stays inside the pool (the Android test build fails otherwise).
    chip::Platform::UniquePtr<StorageDelegate> mDelegate;
    TimerDelegateMock mTimerDelegate;
    chip::TestPersistentStorageDelegate fabricStorage;
    chip::Testing::FabricTestFixture fabricFixture{ &fabricStorage };
    DoorLockCluster mCluster;
    ClusterTester tester{ mCluster };
};

namespace {

void ExpectLockUserChangeEvent(ClusterTester & tester, DataOperationTypeEnum operation, uint16_t userIndex)
{
    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (!event.has_value())
    {
        return;
    }

    Events::LockUserChange::DecodableType data;
    ASSERT_EQ(event->GetEventData(data), CHIP_NO_ERROR);
    EXPECT_EQ(data.lockDataType, LockDataTypeEnum::kUserIndex);
    EXPECT_EQ(data.dataOperationType, operation);
    ASSERT_FALSE(data.userIndex.IsNull());
    EXPECT_EQ(data.userIndex.Value(), userIndex);
}

} // namespace

// =============================================================================
// User / credential / schedule / aliro command tests
// =============================================================================

TEST_F(TestDoorLockClusterBasic, StartupRejectsUserCapacityCollidingWithClearAll)
{
    // 0xFFFE is the ClearUser clear-all index: a user capacity reaching it
    // cannot be addressed by a valid user index and would collide with the
    // wildcard.
    Config config(mTimerDelegate, fabricFixture.GetFabricTable());
    config.features.Set(Feature::kUser);
    config.numberOfTotalUsersSupported = 0xFFFE;

    // Records user-storage accesses: with the broken capacity, the command
    // handlers must reject before touching the user store.
    class AccessCountingDelegate : public TestDelegateBase
    {
    public:
        bool GetUser(UserIndex, UserInfo &) const override { return ++userStorageAccesses, false; }
        bool SetUser(UserIndex, FabricIndex, FabricIndex, const CharSpan &, uint32_t, UserStatusEnum, UserTypeEnum,
                     CredentialRuleEnum, const CredentialStruct *, size_t) override
        {
            return ++userStorageAccesses, false;
        }
        bool ClearUser(UserIndex) override { return ++userStorageAccesses, false; }

        mutable size_t userStorageAccesses = 0;
    };
    AccessCountingDelegate countingDelegate;
    DoorLockCluster collidingCluster(kTestEndpointId + 1, countingDelegate, config);

    // The registry keeps the cluster reachable even though its Startup failed,
    // so only the user command handlers keep the broken capacity from
    // affecting the user commands. The registry performs the startup attempt:
    // a second startup on the same cluster would short-circuit in the base.
    {
        // The registration must outlive the registry for its cleanup, and is
        // unregistered explicitly before the scope ends.
        ServerClusterRegistration registration(collidingCluster);
        ServerClusterInterfaceRegistry registry;
        EXPECT_EQ(registry.Register(registration), CHIP_NO_ERROR);

        ServerClusterContext context(tester.GetServerClusterContext());
        EXPECT_EQ(registry.SetContext(std::move(context)), CHIP_ERROR_HAD_FAILURES);
        EXPECT_NE(registry.Get(ConcreteClusterPath(kTestEndpointId + 1, DoorLock::Id)), nullptr);

        ClusterTester collidingTester{ collidingCluster };
        EXPECT_EQ(countingDelegate.userStorageAccesses, 0u);

        Commands::ClearUser::Type clearRequest;
        clearRequest.userIndex = kClearAllUserIndex; // the clear-all wildcard
        auto clearAll          = collidingTester.Invoke(Commands::ClearUser::Id, clearRequest);
        ASSERT_TRUE(clearAll.status.has_value());
        EXPECT_EQ(clearAll.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
        EXPECT_EQ(countingDelegate.userStorageAccesses, 0u);

        Commands::SetUser::Type setUserRequest;
        setUserRequest.userIndex      = 1;
        setUserRequest.operationType  = DataOperationTypeEnum::kAdd;
        setUserRequest.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
        setUserRequest.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
        setUserRequest.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
        auto setUser                  = collidingTester.Invoke(Commands::SetUser::Id, setUserRequest);
        ASSERT_TRUE(setUser.status.has_value());
        EXPECT_EQ(setUser.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
        EXPECT_EQ(countingDelegate.userStorageAccesses, 0u);

        Commands::GetUser::Type getUserRequest;
        getUserRequest.userIndex = 1;
        auto getUser             = collidingTester.Invoke(Commands::GetUser::Id, getUserRequest);
        ASSERT_TRUE(getUser.status.has_value());
        EXPECT_EQ(getUser.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
        EXPECT_EQ(countingDelegate.userStorageAccesses, 0u);

        registry.ClearContext();
        EXPECT_EQ(registry.Unregister(&collidingCluster), CHIP_NO_ERROR);
    }
}

TEST_F(TestDoorLockClusterBasic, UserManagementUnsupportedWithoutFeature)
{
    // USR feature is required for the user commands.
    Commands::SetUser::Type request;
    request.userIndex      = 1;
    request.operationType  = DataOperationTypeEnum::kAdd;
    request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("alice"));
    request.userUniqueID   = DataModel::Nullable<uint32_t>(1);
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);

    auto result = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(result.status.has_value());
    EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::UnsupportedCommand);

    Commands::GetUser::Type getUserRequest;
    getUserRequest.userIndex = 1;
    auto getUser             = tester.Invoke(Commands::GetUser::Id, getUserRequest);
    ASSERT_TRUE(getUser.status.has_value());
    EXPECT_EQ(getUser.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::UnsupportedCommand);
}

TEST_F(TestDoorLockClusterStorage, GeneratedCommandListContainsGetUserResponse)
{
    // The schedule-feature responses come first (feature-gated), then the
    // USR-gated responses of the earlier stages.
    EXPECT_TRUE(Testing::IsGeneratedCommandsListEqualTo(
        mCluster,
        { Commands::GetWeekDayScheduleResponse::Id, Commands::GetYearDayScheduleResponse::Id,
          Commands::GetHolidayScheduleResponse::Id, Commands::GetUserResponse::Id, Commands::SetCredentialResponse::Id,
          Commands::GetCredentialStatusResponse::Id }));
}

TEST_F(TestDoorLockClusterFeatured, GeneratedCommandListEmptyWithoutTheUserFeature)
{
    // The credential commands require USR: a PIN-only endpoint without it
    // accepts neither user nor credential commands (and has no responses).
    Config config(mTimerDelegate, fabricFixture.GetFabricTable());
    config.features.Set(Feature::kPinCredential);
    config.optionalAttributes.autoRelockTime = true;
    config.numberOfPINUsersSupported         = 10;
    config.maxPINCodeLength                  = 8;
    config.minPINCodeLength                  = 4;
    config.wrongCodeEntryLimit               = 5;
    config.userCodeTemporaryDisableTime      = 10;

    // The delegate's database is too large for the test stack on embedded
    // targets (-Werror=stack-usage), so it lives in heap storage.
    auto localDelegate = chip::Platform::MakeUnique<StorageDelegate>();
    DoorLockCluster localCluster(kTestEndpointId, *localDelegate, config);
    ClusterTester localTester{ localCluster };
    ASSERT_EQ(localCluster.Startup(localTester.GetServerClusterContext()), CHIP_NO_ERROR);

    EXPECT_TRUE(Testing::IsGeneratedCommandsListEqualTo(localCluster, {}));

    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kPin;
    request.credential.credentialIndex = 1;
    static uint8_t pinData[]           = { '1', '2', '3', '4' };
    request.credentialData             = ByteSpan(pinData);
    auto invokeResult                  = localTester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(invokeResult.status.has_value());
    if (invokeResult.status.has_value())
    {
        EXPECT_EQ(invokeResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::UnsupportedCommand);
    }
}

TEST_F(TestDoorLockClusterStorage, SetUserCreateModifyClearEmitsUserChangeEvents)
{
    // Create user 1 with a name.
    Commands::SetUser::Type request;
    request.userIndex      = 1;
    request.operationType  = DataOperationTypeEnum::kAdd;
    request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("alice"));
    request.userUniqueID   = DataModel::Nullable<uint32_t>(); // null => default 0xFFFFFFFF
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    auto createResult      = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(createResult.status.has_value());
    if (createResult.status.has_value())
    {
        EXPECT_EQ(createResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
    ExpectLockUserChangeEvent(tester, DataOperationTypeEnum::kAdd, 1);

    // Creating on the same slot again reports the cluster-specific OCCUPIED (3).
    auto occupiedResult = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(occupiedResult.status.has_value());
    if (occupiedResult.status.has_value())
    {
        auto clusterCode = occupiedResult.status->GetStatusCode().GetClusterSpecificCode();
        ASSERT_TRUE(clusterCode.has_value());
        if (clusterCode.has_value())
        {
            EXPECT_EQ(clusterCode.value(), to_underlying(DlStatus::kOccupied));
        }
    }

    // Modify user 1: keeps a single occupied user.
    request.operationType = DataOperationTypeEnum::kModify;
    request.userName      = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("alicia"));
    auto modifyUser       = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(modifyUser.status.has_value());
    if (modifyUser.status.has_value())
    {
        EXPECT_EQ(modifyUser.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
    ExpectLockUserChangeEvent(tester, DataOperationTypeEnum::kModify, 1);

    // The modify stored the new name.
    {
        Commands::GetUser::Type readRequest;
        readRequest.userIndex = 1;
        auto read             = tester.Invoke(Commands::GetUser::Id, readRequest);
        ASSERT_TRUE(read.IsSuccess());
        ASSERT_TRUE(read.response.has_value());
        if (read.response.has_value())
        {
            ASSERT_FALSE(read.response->userName.IsNull());
            EXPECT_TRUE(read.response->userName.Value().data_equal("alicia"_span));
        }
    }

    // Clear: the user goes away.
    Commands::ClearUser::Type clearRequest;
    clearRequest.userIndex = 1;
    auto clearResult       = tester.Invoke(Commands::ClearUser::Id, clearRequest);
    ASSERT_TRUE(clearResult.status.has_value());
    if (clearResult.status.has_value())
    {
        EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);
    ExpectLockUserChangeEvent(tester, DataOperationTypeEnum::kClear, 1);
}

TEST_F(TestDoorLockClusterStorage, ClearUserFailsAtomicallyWhenDelegateRejectsTheBatch)
{
    Commands::SetUser::Type request;
    request.userIndex      = 1;
    request.operationType  = DataOperationTypeEnum::kAdd;
    request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("alice"));
    request.userUniqueID   = DataModel::Nullable<uint32_t>(7);
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    {
        auto create = tester.Invoke(Commands::SetUser::Id, request);
        ASSERT_TRUE(create.IsSuccess());
    }
    ExpectLockUserChangeEvent(tester, DataOperationTypeEnum::kAdd, 1);

    // Seed a referenced credential and both schedule kinds so the batch check
    // covers every record the user owns.
    CredentialStruct pinCredential{ CredentialTypeEnum::kPin, 1 };
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(1), 2, 2, CharSpan::fromCharString("alice"), 0,
                                   UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                   &pinCredential, 1));
    uint8_t pinData[] = { 0x11, 0x22, 0x33, 0x44 };
    EXPECT_TRUE(mDelegate->SetCredential(CredentialIndex::FromOneBased(1), 2, 2, DlCredentialStatus::kOccupied,
                                         CredentialTypeEnum::kPin, ByteSpan(pinData)));
    EXPECT_EQ(mDelegate->SetSchedule(ScheduleIndex::FromOneBased(1), UserIndex::FromOneBased(1), DlScheduleStatus::kOccupied,
                                     DaysMaskMap(0x01), 6, 0, 8, 0),
              DlStatus::kSuccess);
    EXPECT_EQ(
        mDelegate->SetSchedule(ScheduleIndex::FromOneBased(1), UserIndex::FromOneBased(1), DlScheduleStatus::kOccupied, 100, 200),
        DlStatus::kSuccess);

    // A rejected batch leaves every record untouched: the command reports
    // FAILURE while the user, its credential and both schedules stay.
    mDelegate->failClearUserSlot = chip::Optional<UserIndex>(UserIndex::FromOneBased(1));
    Commands::ClearUser::Type clearRequest;
    clearRequest.userIndex = 1;
    auto failedClear       = tester.Invoke(Commands::ClearUser::Id, clearRequest);
    ASSERT_TRUE(failedClear.status.has_value());
    EXPECT_EQ(failedClear.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);

    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kOccupied);
    EXPECT_EQ(mDelegate->StoredUserStatus(UserIndex::FromOneBased(1)), UserStatusEnum::kOccupiedEnabled);
    EXPECT_TRUE(mDelegate->StoredUserName(UserIndex::FromOneBased(1)).data_equal("alice"_span));
    EXPECT_TRUE(mDelegate->IsWeekDayScheduleOccupied(UserIndex::FromOneBased(1), ScheduleIndex::FromOneBased(1)));
    EXPECT_TRUE(mDelegate->IsYearDayScheduleOccupied(UserIndex::FromOneBased(1), ScheduleIndex::FromOneBased(1)));
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);

    mDelegate->failClearUserSlot = chip::Optional<UserIndex>();
    auto clear                   = tester.Invoke(Commands::ClearUser::Id, clearRequest);
    ASSERT_TRUE(clear.IsSuccess());

    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kAvailable);
    EXPECT_EQ(mDelegate->StoredUserStatus(UserIndex::FromOneBased(1)), UserStatusEnum::kAvailable);
    EXPECT_FALSE(mDelegate->IsWeekDayScheduleOccupied(UserIndex::FromOneBased(1), ScheduleIndex::FromOneBased(1)));
    EXPECT_FALSE(mDelegate->IsYearDayScheduleOccupied(UserIndex::FromOneBased(1), ScheduleIndex::FromOneBased(1)));
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);
    ExpectLockUserChangeEvent(tester, DataOperationTypeEnum::kClear, 1);
}

TEST_F(TestDoorLockClusterStorage, LockStateIsPersistedAndRestoredWithAStartupRelock)
{
    // Unlock the first cluster with auto-relock disabled so the persisted
    // state stays unlocked (the StorageConfig sets AutoRelockTime to 0 and
    // the fixture's mock timer is advanced freely afterwards).
    DataModel::Nullable<chip::FabricIndex> noFabric;
    DataModel::Nullable<chip::NodeId> noNode;
    Span<const CredentialStruct> noCredentials;
    EXPECT_EQ(mCluster.SetLockState(DlLockState::kUnlocked, OperationSourceEnum::kUnspecified, DataModel::Nullable<uint16_t>(),
                                    noCredentials, noFabric, noNode),
              CHIP_NO_ERROR);
    tester.GetNextGeneratedEvent();

    // The reload keeps the persisted state and schedules an auto-relock for
    // the restored unlocked state.
    Config reloadedConfig         = StorageConfig(mTimerDelegate, fabricFixture.GetFabricTable());
    reloadedConfig.autoRelockTime = 30;
    DoorLockCluster reloadedCluster(kTestEndpointId, *mDelegate, reloadedConfig);
    ClusterTester reloadedTester{ reloadedCluster };
    EXPECT_EQ(reloadedCluster.Startup(tester.GetServerClusterContext()), CHIP_NO_ERROR);

    DataModel::Nullable<DlLockState> lockState;
    EXPECT_EQ(reloadedTester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kUnlocked);

    // Relock scheduling on a restored unlocked door: the mock timer fires
    // and the reloaded cluster locks the door again.
    mTimerDelegate.AdvanceClock(System::Clock::Seconds32(30));
    EXPECT_EQ(reloadedTester.ReadAttribute(Attributes::LockState::Id, lockState), CHIP_NO_ERROR);
    ASSERT_FALSE(lockState.IsNull());
    EXPECT_EQ(lockState.Value(), DlLockState::kLocked);

    reloadedCluster.Shutdown(ClusterShutdownType::kClusterShutdown);
}

TEST_F(TestDoorLockClusterStorage, ModifyUserAppliesTheCrossFabricRules)
{
    // Seed user 1 created by a different fabric than the tester's.
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(1), 2, 2, CharSpan::fromCharString("alice"), 7,
                                   UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                   nullptr, 0));

    // The name and the unique id only change with the creator fabric.
    Commands::SetUser::Type request;
    request.userIndex      = 1;
    request.operationType  = DataOperationTypeEnum::kModify;
    request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("alicia"));
    request.userUniqueID   = DataModel::Nullable<uint32_t>(9);
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    auto modifyNamed       = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(modifyNamed.status.has_value());
    EXPECT_EQ(modifyNamed.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    EXPECT_TRUE(mDelegate->StoredUserName(UserIndex::FromOneBased(1)).data_equal("alice"_span));

    // A status-only modify (name and id null) is allowed for other fabrics.
    request.userName     = DataModel::Nullable<CharSpan>();
    request.userUniqueID = DataModel::Nullable<uint32_t>();
    auto modifyStatus    = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(modifyStatus.status.has_value());
    EXPECT_EQ(modifyStatus.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    EXPECT_EQ(mDelegate->StoredUserStatus(UserIndex::FromOneBased(1)), UserStatusEnum::kOccupiedEnabled);

    // Modifying an empty slot is rejected.
    request.userIndex = 4;
    request.userName  = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("someone"));
    auto emptyModify  = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(emptyModify.status.has_value());
    EXPECT_EQ(emptyModify.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
}

TEST_F(TestDoorLockClusterStorage, GetUserReportsFailureWhenALaterSlotLookupFails)
{
    // Seed user 1 so the next-occupied-user scan runs over later slots.
    Commands::SetUser::Type request;
    request.userIndex      = 1;
    request.operationType  = DataOperationTypeEnum::kAdd;
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    auto create            = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(create.IsSuccess());
    ExpectLockUserChangeEvent(tester, DataOperationTypeEnum::kAdd, 1);

    // The next-occupied-user lookup hits slot 2; a failing delegate lookup
    // there reports FAILURE and no response is sent.
    mDelegate->failGetUserFromSlot = chip::Optional<UserIndex>(UserIndex::FromOneBased(2));
    Commands::GetUser::Type getUserRequest;
    getUserRequest.userIndex = 1;
    auto result              = tester.Invoke(Commands::GetUser::Id, getUserRequest);
    ASSERT_TRUE(result.status.has_value());
    EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    EXPECT_FALSE(result.response.has_value());
}

TEST_F(TestDoorLockClusterStorage, ClearAllRemovesEveryUserAndEmitsOneWildcardEvent)
{
    for (auto slot : kSeedUserSlots12)
    {
        Commands::SetUser::Type request;
        request.userIndex      = slot;
        request.operationType  = DataOperationTypeEnum::kAdd;
        request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
        request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
        request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
        auto create            = tester.Invoke(Commands::SetUser::Id, request);
        ASSERT_TRUE(create.IsSuccess());
    }
    tester.GetNextGeneratedEvent();
    tester.GetNextGeneratedEvent();

    Commands::ClearUser::Type clearRequest;
    clearRequest.userIndex = kClearAllUserIndex;
    auto clear             = tester.Invoke(Commands::ClearUser::Id, clearRequest);
    ASSERT_TRUE(clear.IsSuccess());
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);

    // One wildcard event represents the whole clear-all command.
    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        Events::LockUserChange::DecodableType data;
        ASSERT_EQ(event->GetEventData(data), CHIP_NO_ERROR);
        ASSERT_FALSE(data.userIndex.IsNull());
        EXPECT_EQ(to_underlying(data.dataOperationType), to_underlying(DataOperationTypeEnum::kClear));
        EXPECT_EQ(data.userIndex.Value(), static_cast<uint16_t>(0xFFFEu));
        EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());
    }
}

TEST_F(TestDoorLockClusterStorage, ClearAllFailsWithoutAnyEventWhenABatchFails)
{
    for (auto slot : kSeedUserSlots13)
    {
        Commands::SetUser::Type request;
        request.userIndex      = slot;
        request.operationType  = DataOperationTypeEnum::kAdd;
        request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
        request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
        request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
        auto create            = tester.Invoke(Commands::SetUser::Id, request);
        ASSERT_TRUE(create.IsSuccess());
    }
    tester.GetNextGeneratedEvent();
    tester.GetNextGeneratedEvent();

    // Failing the slot-3 batch aborts the clear-all: slot 1 is already
    // removed and no wildcard event is emitted, while slot 3 stays occupied.
    mDelegate->failClearUserSlot = chip::Optional<UserIndex>(UserIndex::FromOneBased(3));
    Commands::ClearUser::Type clearRequest;
    clearRequest.userIndex = kClearAllUserIndex;
    auto clear             = tester.Invoke(Commands::ClearUser::Id, clearRequest);
    ASSERT_TRUE(clear.status.has_value());
    EXPECT_EQ(clear.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    EXPECT_EQ(mDelegate->StoredUserStatus(UserIndex::FromOneBased(1)), UserStatusEnum::kAvailable);
    EXPECT_EQ(mDelegate->StoredUserStatus(UserIndex::FromOneBased(3)), UserStatusEnum::kOccupiedEnabled);
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());
}

TEST_F(TestDoorLockClusterStorage, FabricRemovalReclaimsUserRecordsAndNotifiesTheDelegate)
{
    // Seed a user created by fabric 2 (outside the tester fabric setup), and
    // a PIN credential owned by that fabric, linked to another user.
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(1), 2, 2, CharSpan::fromCharString("alice"), 0,
                                   UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                   nullptr, 0));
    static uint8_t pinData[]       = { '6', '7', '8', '9' };
    CredentialStruct pinCredential = { CredentialTypeEnum::kPin, 1 };
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(2), 2, 2, CharSpan::fromCharString("carol"), 0,
                                   UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                   &pinCredential, 1));
    EXPECT_TRUE(mDelegate->SetCredential(CredentialIndex::FromOneBased(1), 2, 2, DlCredentialStatus::kOccupied,
                                         CredentialTypeEnum::kPin, ByteSpan(pinData)));

    mCluster.OnFabricRemoved(2);
    EXPECT_EQ(mDelegate->fabricRemovedCalls, 1u);
    EXPECT_EQ(mDelegate->StoredUserStatus(UserIndex::FromOneBased(1)), UserStatusEnum::kOccupiedEnabled);

    // The credential record survives, but the removed fabric's indices are
    // gone: a newly commissioned fabric would otherwise match them.
    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kOccupied);
    EXPECT_EQ(storedCredential.createdBy, static_cast<FabricIndex>(0));
    EXPECT_EQ(storedCredential.lastModifiedBy, static_cast<FabricIndex>(0));

    Commands::GetUser::Type request;
    request.userIndex = 1;
    auto result       = tester.Invoke(Commands::GetUser::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        // The record keeps its user fields, but the removed fabric identity
        // is gone.
        EXPECT_TRUE(result.response->creatorFabricIndex.IsNull());
        EXPECT_TRUE(result.response->lastModifiedFabricIndex.IsNull());
    }
}

TEST_F(TestDoorLockClusterStorage, SetUserIndexBoundsAndInvalidStatus)
{
    Commands::SetUser::Type request;
    request.userIndex      = 0; // out of bounds
    request.operationType  = DataOperationTypeEnum::kAdd;
    request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString(""));
    request.userUniqueID   = DataModel::Nullable<uint32_t>(5);
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);

    auto result = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    // Status 0x00 is reserved / not settable.
    request.userIndex  = 1;
    request.userStatus = DataModel::Nullable<UserStatusEnum>(static_cast<UserStatusEnum>(0));
    result             = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    // Clear is not an allowed SetUser operation.
    request.userStatus    = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userIndex     = 1;
    request.operationType = DataOperationTypeEnum::kClear;
    result                = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);
}

TEST_F(TestDoorLockClusterStorage, SetUserRejectsUnadvertisedCredentialRule)
{
    // CredentialRulesSupport defaults to the single rule only.
    Commands::SetUser::Type request;
    request.userIndex      = 1;
    request.operationType  = DataOperationTypeEnum::kAdd;
    request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("alice"));
    request.userUniqueID   = DataModel::Nullable<uint32_t>(1);
    request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kDual);
    auto result            = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(result.status.has_value());
    EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);

    // The advertised rule is accepted.
    request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    auto accepted          = tester.Invoke(Commands::SetUser::Id, request);
    ASSERT_TRUE(accepted.IsSuccess());
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
}

TEST_F(TestDoorLockClusterStorage, GetUserReportsNextUserIndex)
{
    // Seed occupied users 1 and 3; reading user 1 reports 3 as next.
    for (auto slot : kSeedUserSlots13)
    {
        Commands::SetUser::Type request;
        request.userIndex      = static_cast<uint16_t>(slot);
        request.operationType  = DataOperationTypeEnum::kAdd;
        request.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("u"));
        request.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
        request.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
        request.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
        auto create            = tester.Invoke(Commands::SetUser::Id, request);
        ASSERT_TRUE(create.IsSuccess());
    }
    tester.GetNextGeneratedEvent();
    tester.GetNextGeneratedEvent();

    Commands::GetUser::Type request;
    request.userIndex = 1;
    auto result       = tester.Invoke(Commands::GetUser::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        ASSERT_FALSE(result.response->nextUserIndex.IsNull());
        EXPECT_EQ(result.response->nextUserIndex.Value(), 3u);
    }

    // Reading the last occupied slot reports no next user.
    request.userIndex = 3;
    result            = tester.Invoke(Commands::GetUser::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_TRUE(result.response->nextUserIndex.IsNull());
    }
}

TEST_F(TestDoorLockClusterStorage, GetUserResponseOnOccupiedAndEmptySlots)
{
    // Create user 2 via SetUser then read back through GetUser.
    Commands::SetUser::Type setUserRequest;
    setUserRequest.userIndex      = 2;
    setUserRequest.operationType  = DataOperationTypeEnum::kAdd;
    setUserRequest.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString("bob"));
    setUserRequest.userUniqueID   = DataModel::Nullable<uint32_t>(42);
    setUserRequest.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    setUserRequest.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    setUserRequest.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    {
        auto setStatus = tester.Invoke(Commands::SetUser::Id, setUserRequest);
        ASSERT_TRUE(setStatus.status.has_value());
        if (setStatus.status.has_value())
        {
            ASSERT_TRUE(setStatus.status->IsSuccess());
        }
    }
    tester.GetNextGeneratedEvent();

    Commands::GetUser::Type request;
    request.userIndex = 2;
    auto result       = tester.Invoke(Commands::GetUser::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->userIndex, 2u);
        EXPECT_TRUE(result.response->nextUserIndex.IsNull());
        ASSERT_FALSE(result.response->userName.IsNull());
        EXPECT_TRUE(result.response->userName.Value().data_equal("bob"_span));
        ASSERT_FALSE(result.response->userUniqueID.IsNull());
        EXPECT_EQ(result.response->userUniqueID.Value(), 42u);
        // SetUser records Matter as the creation and modification source.
        EXPECT_FALSE(result.response->creatorFabricIndex.IsNull());
        EXPECT_FALSE(result.response->lastModifiedFabricIndex.IsNull());
    }

    // Empty slot: fields stay null, only userIndex is set.
    request.userIndex = 3;
    result            = tester.Invoke(Commands::GetUser::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->userIndex, 3u);
        EXPECT_TRUE(result.response->userName.IsNull());
        EXPECT_TRUE(result.response->userUniqueID.IsNull());
        EXPECT_TRUE(result.response->nextUserIndex.IsNull());
    }
}

TEST_F(TestDoorLockClusterStorage, SetCredentialCreateReadDuplicate)
{
    // Create a user and then a PIN credential assigned to it.
    Commands::SetUser::Type setUserRequest;
    setUserRequest.userIndex      = 1;
    setUserRequest.operationType  = DataOperationTypeEnum::kAdd;
    setUserRequest.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString(""));
    setUserRequest.userUniqueID   = DataModel::Nullable<uint32_t>(0);
    setUserRequest.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    setUserRequest.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    setUserRequest.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    {
        auto setStatus = tester.Invoke(Commands::SetUser::Id, setUserRequest);
        ASSERT_TRUE(setStatus.status.has_value());
        if (setStatus.status.has_value())
        {
            ASSERT_TRUE(setStatus.status->IsSuccess());
        }
    }
    tester.GetNextGeneratedEvent();

    Commands::SetCredential::Type credentialRequest;
    credentialRequest.credential.credentialType  = CredentialTypeEnum::kPin;
    credentialRequest.credential.credentialIndex = 1;
    static uint8_t pinData[]                     = { '4', '2', '4', '2' };
    credentialRequest.credentialData             = ByteSpan(pinData);
    credentialRequest.userIndex                  = DataModel::Nullable<uint16_t>(1);
    credentialRequest.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    credentialRequest.userType                   = DataModel::Nullable<UserTypeEnum>();

    auto createResult = tester.Invoke(Commands::SetCredential::Id, credentialRequest);
    ASSERT_TRUE(createResult.IsSuccess());
    ASSERT_TRUE(createResult.response.has_value());
    if (createResult.response.has_value())
    {
        EXPECT_EQ(createResult.response->status, DlStatus::kSuccess);
    }
    ASSERT_TRUE(tester.GetNextGeneratedEvent().has_value()); // LockUserChange (pin add)

    // Setting the SAME data at a different slot is a duplicate.
    credentialRequest.credential.credentialIndex = 2;
    auto duplicateResult                         = tester.Invoke(Commands::SetCredential::Id, credentialRequest);
    ASSERT_TRUE(duplicateResult.IsSuccess());
    ASSERT_TRUE(duplicateResult.response.has_value());
    if (duplicateResult.response.has_value())
    {
        EXPECT_EQ(duplicateResult.response->status, DlStatus::kDuplicate);
    }

    // Out-of-range credential data length -> INVALID_FIELD in the response.
    uint8_t longPin[]                            = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    credentialRequest.credential.credentialIndex = 2;
    credentialRequest.credentialData             = ByteSpan(longPin);
    auto tooLongResult                           = tester.Invoke(Commands::SetCredential::Id, credentialRequest);
    ASSERT_TRUE(tooLongResult.IsSuccess());
    ASSERT_TRUE(tooLongResult.response.has_value());
    if (tooLongResult.response.has_value())
    {
        EXPECT_EQ(tooLongResult.response->status, DlStatus::kInvalidField);
    }

    // Occupied slot -> OCCUPIED in the response.
    credentialRequest.credential.credentialIndex = 1;
    credentialRequest.credentialData             = ByteSpan(pinData);
    auto occupiedResult                          = tester.Invoke(Commands::SetCredential::Id, credentialRequest);
    ASSERT_TRUE(occupiedResult.IsSuccess());
    ASSERT_TRUE(occupiedResult.response.has_value());
    if (occupiedResult.response.has_value())
    {
        EXPECT_EQ(occupiedResult.response->status, DlStatus::kOccupied);
    }

    // GetCredentialStatus for the occupied PIN.
    Commands::GetCredentialStatus::Type statusRequest;
    statusRequest.credential.credentialType  = CredentialTypeEnum::kPin;
    statusRequest.credential.credentialIndex = 1;
    auto statusResult                        = tester.Invoke(Commands::GetCredentialStatus::Id, statusRequest);
    ASSERT_TRUE(statusResult.IsSuccess());
    ASSERT_TRUE(statusResult.response.has_value());
    if (statusResult.response.has_value())
    {
        EXPECT_TRUE(statusResult.response->credentialExists);
        ASSERT_FALSE(statusResult.response->userIndex.IsNull());
        EXPECT_EQ(statusResult.response->userIndex.Value(), 1u);
    }

    // Clear the credential: user loses its last credential and is gone too.
    Commands::ClearCredential::Type clearRequest;
    clearRequest.credential.SetNonNull(CredentialStruct{ CredentialTypeEnum::kPin, 1 });
    {
        auto clearResult = tester.Invoke(Commands::ClearCredential::Id, clearRequest);
        ASSERT_TRUE(clearResult.status.has_value());
        if (clearResult.status.has_value())
        {
            EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);
}

TEST_F(TestDoorLockClusterStorage, SetCredentialCreatesNoUserWhenTheCredentialWriteFails)
{
    // With no userIndex given, the credential write runs before the user
    // record is created: a failed write leaves no user and no user event
    // behind, so a retry cannot create a second user for the same slot.
    static uint8_t pinData[] = { '7', '7', '7', '7' };

    mDelegate->failSetCredentialType = chip::Optional<CredentialTypeEnum>(CredentialTypeEnum::kPin);
    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kPin;
    request.credential.credentialIndex = 1;
    request.credentialData             = ByteSpan(pinData);
    request.userIndex                  = DataModel::Nullable<uint16_t>();
    request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    request.userType                   = DataModel::Nullable<UserTypeEnum>();

    auto result = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->status, DlStatus::kFailure);
    }

    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());

    // With the write succeeding, the retry creates the user: the failure left
    // nothing behind that blocks the retry.
    mDelegate->failSetCredentialType = chip::Optional<CredentialTypeEnum>();
    auto retry                       = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(retry.IsSuccess());
    ASSERT_TRUE(retry.response.has_value());
    if (retry.response.has_value())
    {
        EXPECT_EQ(retry.response->status, DlStatus::kSuccess);
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
}

TEST_F(TestDoorLockClusterStorage, RemoteLockOperationWithBrokenPinStorageIsDeniedButNotCharged)
{
    // A delegate read error during the PIN lookup is a storage failure, not a
    // wrong credential entry: the request is denied, but it does not count
    // towards WrongCodeEntryLimit.
    mDelegate->failGetUserFromSlot = chip::Optional<UserIndex>(UserIndex::FromOneBased(1));

    static uint8_t pinData[] = { '9', '9', '9', '9' };
    Commands::LockDoor::Type request;
    request.PINCode = chip::Optional<ByteSpan>(ByteSpan(pinData));
    auto result     = tester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }

    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        Events::LockOperationError::DecodableType errorData;
        ASSERT_EQ(event->GetEventData(errorData), CHIP_NO_ERROR);
        EXPECT_EQ(errorData.operationError, OperationErrorEnum::kUnspecified);
        EXPECT_EQ(errorData.lockOperationType, LockOperationTypeEnum::kLock);
    }

    // With the storage error not charged, the lockout only engages on the
    // fifth manual wrong entry (the limit); a charged attempt would engage it
    // on the fourth.
    for (int i = 0; i < 4; i++)
    {
        ASSERT_EQ(mCluster.HandleWrongCodeEntry(), CHIP_NO_ERROR);
        EXPECT_FALSE(mCluster.IsLockoutEngaged());
    }
    ASSERT_EQ(mCluster.HandleWrongCodeEntry(), CHIP_NO_ERROR);
    EXPECT_TRUE(mCluster.IsLockoutEngaged());
}

TEST_F(TestDoorLockClusterStorage, ClearAllSkipsCredentialTypesConfiguredWithoutSlots)
{
    // The two finger capacities are independent: with no fingerprint slots and
    // a finger-vein capacity of two, the bulk clear must still reach the
    // finger-vein sweep (it runs after the empty fingerprint type) instead of
    // aborting on the type that has no slots.
    Config config(mTimerDelegate, fabricFixture.GetFabricTable());
    config.features.Set(Feature::kPinCredential).Set(Feature::kUser).Set(Feature::kFingerCredentials);
    config.numberOfTotalUsersSupported             = kStorageUsers;
    config.numberOfPINUsersSupported               = kStorageCredentials;
    config.numberOfCredentialsSupportedPerUser     = kStorageCredentialsPerUser;
    config.numberOfFingerprintCredentialsSupported = 0;
    config.numberOfFingerVeinCredentialsSupported  = 2;
    config.minPINCodeLength                        = 4;
    config.maxPINCodeLength                        = 8;

    // The delegate's database is too large for the test stack on embedded
    // targets (-Werror=stack-usage), so it lives in heap storage.
    auto localDelegate         = chip::Platform::MakeUnique<StorageDelegate>();
    StorageDelegate & delegate = *localDelegate;
    DoorLockCluster localCluster(kTestEndpointId + 1, delegate, config);
    ClusterTester localTester{ localCluster };
    ASSERT_EQ(localCluster.Startup(localTester.GetServerClusterContext()), CHIP_NO_ERROR);

    // Seed an occupied finger-vein credential with its linked user, so the
    // sweep has something to clear past the empty fingerprint type.
    static uint8_t veinData[]       = { '5', '6', '7', '8' };
    CredentialStruct veinCredential = { CredentialTypeEnum::kFingerVein, 1 };
    EXPECT_TRUE(delegate.SetUser(UserIndex::FromOneBased(1), 1, 1, CharSpan::fromCharString("bob"), 0,
                                 UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                 &veinCredential, 1));
    EXPECT_TRUE(delegate.SetCredential(CredentialIndex::FromOneBased(1), 1, 1, DlCredentialStatus::kOccupied,
                                       CredentialTypeEnum::kFingerVein, ByteSpan(veinData)));

    Commands::ClearCredential::Type clearAll;
    auto result = localTester.Invoke(Commands::ClearCredential::Id, clearAll);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }

    CredentialInfo storedCredential;
    EXPECT_TRUE(delegate.GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kFingerVein, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kAvailable);
    EXPECT_EQ(delegate.OccupiedUsers(), 0u);
}

TEST_F(TestDoorLockClusterStorage, SetCredentialRollsBackTheSlotWhenTheUserWriteFails)
{
    // The credential write commits before the user record: a failed user
    // write must roll the slot back to available, so a retry is not blocked
    // by an occupied slot with no user attached to it.
    static uint8_t pinData[] = { '3', '3', '3', '3' };

    mDelegate->failSetUserSlot = chip::Optional<UserIndex>(UserIndex::FromOneBased(1));
    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kPin;
    request.credential.credentialIndex = 1;
    request.credentialData             = ByteSpan(pinData);
    request.userIndex                  = DataModel::Nullable<uint16_t>();
    request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    request.userType                   = DataModel::Nullable<UserTypeEnum>();

    auto result = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->status, DlStatus::kFailure);
    }

    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kAvailable);
    EXPECT_EQ(mDelegate->OccupiedUsers(), 0u);

    // The retry succeeds with the write hook released.
    mDelegate->failSetUserSlot = chip::Optional<UserIndex>();
    auto retry                 = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(retry.IsSuccess());
    ASSERT_TRUE(retry.response.has_value());
    if (retry.response.has_value())
    {
        EXPECT_EQ(retry.response->status, DlStatus::kSuccess);
    }
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
    tester.GetNextGeneratedEvent(); // LockUserChange (pin add)
}

TEST_F(TestDoorLockClusterStorage, StartupRejectsCredentialCapacityCollidingWithClearAll)
{
    // 0xFFFE is the ClearCredential clear-all index: a PIN capacity reaching it
    // would accept the wildcard index as a credential slot.
    Config config(mTimerDelegate, fabricFixture.GetFabricTable());
    config.features.Set(Feature::kPinCredential).Set(Feature::kUser);
    config.numberOfTotalUsersSupported = kStorageUsers;
    config.numberOfPINUsersSupported   = kClearAllUserIndex;

    // Heap-allocate the delegate: its database is too large for the embedded
    // test stack (-Werror=stack-usage).
    auto localDelegate = chip::Platform::MakeUnique<StorageDelegate>();
    DoorLockCluster collidingCluster(kTestEndpointId + 2, *localDelegate, config);
    ClusterTester collidingTester{ collidingCluster };
    EXPECT_EQ(collidingCluster.Startup(collidingTester.GetServerClusterContext()), CHIP_ERROR_INVALID_ARGUMENT);
}

// =============================================================================
// Credential modify / clear / remote-PIN coverage
// =============================================================================

namespace {

constexpr FabricIndex kTestOwnerFabric = 1;
// Mirror of the cluster's Aliro key constants (they are cpp-file local).
constexpr size_t kAliroKeySize                  = 65;
constexpr uint8_t kAliroUncompressedPointPrefix = 0x04;

void SeedUserWithPinCredentials(StorageDelegate & delegate, UserIndex userIndex, FabricIndex fabric, const char * name,
                                const std::initializer_list<uint16_t> & pinSlots)
{
    // The delegate stores up to 5 credential links per user row.
    VerifyOrDie(pinSlots.size() <= 5 && pinSlots.size() != 0);
    uint8_t slotNumber = 0;
    for (auto slot : pinSlots)
    {
        static uint8_t pinData[5][4] = {
            { '1', '1', '1', '1' }, { '2', '2', '2', '2' }, { '3', '3', '3', '3' }, { '4', '4', '4', '4' }, { '5', '5', '5', '5' }
        };
        EXPECT_TRUE(delegate.SetCredential(CredentialIndex::FromOneBased(slot), fabric, fabric, DlCredentialStatus::kOccupied,
                                           CredentialTypeEnum::kPin, ByteSpan(pinData[slotNumber++])));
    }
    CredentialStruct pinCredentials[5];
    size_t count = 0;
    for (auto slot : pinSlots)
    {
        pinCredentials[count++] = CredentialStruct{ CredentialTypeEnum::kPin, slot };
    }
    EXPECT_TRUE(delegate.SetUser(userIndex, fabric, fabric, CharSpan::fromCharString(name), 0, UserStatusEnum::kOccupiedEnabled,
                                 UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle, pinCredentials, count));
}

void ExpectLockUserChangeForCredential(ClusterTester & tester, DataOperationTypeEnum operation, LockDataTypeEnum dataType,
                                       uint16_t userIndex)
{
    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (!event.has_value())
    {
        return;
    }
    Events::LockUserChange::DecodableType data;
    ASSERT_EQ(event->GetEventData(data), CHIP_NO_ERROR);
    EXPECT_EQ(data.dataOperationType, operation);
    EXPECT_EQ(data.lockDataType, dataType);
    ASSERT_FALSE(data.userIndex.IsNull());
    EXPECT_EQ(data.userIndex.Value(), userIndex);
}

} // namespace

TEST_F(TestDoorLockClusterStorage, SetCredentialModifyUpdatesDataAndAttribution)
{
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });

    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kPin;
    request.credential.credentialIndex = 1;
    static uint8_t newData[]           = { '9', '9', '9', '9' };
    request.credentialData             = ByteSpan(newData);
    request.operationType              = DataOperationTypeEnum::kModify;
    request.userIndex                  = DataModel::Nullable<uint16_t>(1);
    request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    request.userType                   = DataModel::Nullable<UserTypeEnum>();

    auto result = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->status, DlStatus::kSuccess);
    }

    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kOccupied);
    EXPECT_EQ(storedCredential.lastModifiedBy, static_cast<FabricIndex>(1));
    EXPECT_TRUE(storedCredential.credentialData.data_equal(ByteSpan(newData)));
    ExpectLockUserChangeForCredential(tester, DataOperationTypeEnum::kModify, LockDataTypeEnum::kPin, 1);
}

TEST_F(TestDoorLockClusterStorage, SetCredentialModifyWithoutOwnershipWritesNothing)
{
    // A same-fabric modify naming a user that does not own the credential
    // must reject before any write.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(2), kTestOwnerFabric, "bob", { 2 });

    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kPin;
    request.credential.credentialIndex = 1;
    static uint8_t newData[]           = { '9', '9', '9', '9' };
    request.credentialData             = ByteSpan(newData);
    request.operationType              = DataOperationTypeEnum::kModify;
    request.userIndex                  = DataModel::Nullable<uint16_t>(2); // not the owner
    request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    request.userType                   = DataModel::Nullable<UserTypeEnum>();

    auto result = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->status, DlStatus::kInvalidField);
    }

    static uint8_t originalData[] = { '1', '1', '1', '1' };
    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_TRUE(storedCredential.credentialData.data_equal(ByteSpan(originalData)));
}

TEST_F(TestDoorLockClusterStorage, SetCredentialModifyRejectsCrossFabricOwner)
{
    // User 1 and its credential were created by fabric 2: the command from
    // fabric 1 must be rejected without touching the data.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), 2, "carol", { 1 });

    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kPin;
    request.credential.credentialIndex = 1;
    static uint8_t newData[]           = { '9', '9', '9', '9' };
    request.credentialData             = ByteSpan(newData);
    request.operationType              = DataOperationTypeEnum::kModify;
    request.userIndex                  = DataModel::Nullable<uint16_t>(1);
    request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    request.userType                   = DataModel::Nullable<UserTypeEnum>();

    auto result = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->status, DlStatus::kInvalidField);
    }

    static uint8_t originalData[] = { '1', '1', '1', '1' };
    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_TRUE(storedCredential.credentialData.data_equal(ByteSpan(originalData)));
}

TEST_F(TestDoorLockClusterStorage, SetCredentialModifyProgrammingPin)
{
    // The programming PIN (type index 0) belongs to the programming user:
    // the modify runs with a null userIndex and the programming user type,
    // and requires the credential to be linked to a user record.
    static uint8_t progPinData[] = { '1', '2', '3', '4' };
    EXPECT_TRUE(mDelegate->SetCredential(CredentialIndex::FromOneBased(0), kTestOwnerFabric, kTestOwnerFabric,
                                         DlCredentialStatus::kOccupied, CredentialTypeEnum::kProgrammingPIN,
                                         ByteSpan(progPinData)));
    CredentialStruct programmingPinCredential{ CredentialTypeEnum::kProgrammingPIN, 0 };
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(1), kTestOwnerFabric, kTestOwnerFabric,
                                   CharSpan::fromCharString("admin"), 0, UserStatusEnum::kOccupiedEnabled,
                                   UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle, &programmingPinCredential, 1));

    Commands::SetCredential::Type request;
    request.credential.credentialType  = CredentialTypeEnum::kProgrammingPIN;
    request.credential.credentialIndex = 0;
    static uint8_t newData[]           = { '9', '9', '9', '9' };
    request.credentialData             = ByteSpan(newData);
    request.operationType              = DataOperationTypeEnum::kModify;
    request.userIndex                  = DataModel::Nullable<uint16_t>();
    request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    request.userType                   = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kProgrammingUser);

    auto result = tester.Invoke(Commands::SetCredential::Id, request);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->status, DlStatus::kSuccess);
    }

    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(0), CredentialTypeEnum::kProgrammingPIN, storedCredential));
    EXPECT_TRUE(storedCredential.credentialData.data_equal(ByteSpan(newData)));
}

TEST_F(TestDoorLockClusterStorage, ClearCredentialKeepsUserWhenOtherCredentialsRemain)
{
    // User 1 owns PIN 1 and PIN 2: clearing one keeps the user and its other
    // credential.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1, 2 });

    Commands::ClearCredential::Type clearRequest;
    clearRequest.credential.SetNonNull(CredentialStruct{ CredentialTypeEnum::kPin, 1 });
    auto result = tester.Invoke(Commands::ClearCredential::Id, clearRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }

    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kAvailable);
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(2), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kOccupied);
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
    ExpectLockUserChangeForCredential(tester, DataOperationTypeEnum::kClear, LockDataTypeEnum::kPin, 1);
}

TEST_F(TestDoorLockClusterStorage, ClearCredentialTypeWildcardSkipsOtherTypes)
{
    // 0xFFFE with a credential type clears all credentials of that type only.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });

    CredentialStruct rfidCredential{ CredentialTypeEnum::kRfid, 1 };
    static uint8_t rfidData[] = { 'A', 'B', 'C', 'D', 'E' };
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(2), kTestOwnerFabric, kTestOwnerFabric, CharSpan::fromCharString("bob"),
                                   0, UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser,
                                   CredentialRuleEnum::kSingle, &rfidCredential, 1));
    EXPECT_TRUE(mDelegate->SetCredential(CredentialIndex::FromOneBased(1), kTestOwnerFabric, kTestOwnerFabric,
                                         DlCredentialStatus::kOccupied, CredentialTypeEnum::kRfid, ByteSpan(rfidData)));

    Commands::ClearCredential::Type clearRequest;
    clearRequest.credential.SetNonNull(CredentialStruct{ CredentialTypeEnum::kPin, kClearAllUserIndex });
    auto result = tester.Invoke(Commands::ClearCredential::Id, clearRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }

    CredentialInfo storedCredential;
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kPin, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kAvailable);
    EXPECT_TRUE(mDelegate->GetCredential(CredentialIndex::FromOneBased(1), CredentialTypeEnum::kRfid, storedCredential));
    EXPECT_EQ(storedCredential.status, DlCredentialStatus::kOccupied);
    EXPECT_EQ(mDelegate->OccupiedUsers(), 1u);
}

TEST_F(TestDoorLockClusterStorage, ClearCredentialRejectsProgrammingPin)
{
    Commands::ClearCredential::Type clearRequest;
    clearRequest.credential.SetNonNull(CredentialStruct{ CredentialTypeEnum::kProgrammingPIN, 0 });
    auto result = tester.Invoke(Commands::ClearCredential::Id, clearRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }
}

TEST_F(TestDoorLockClusterStorage, RemoteLockWithPinVerifiesTheUserStatus)
{
    // A disabled user is denied with the dedicated error; a missing PIN with
    // RequirePINforRemoteOperation is an INVALID_CREDENTIAL denial.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(2), kTestOwnerFabric, "alice", { 4 });

    static uint8_t matchingPin[] = { '1', '1', '1', '1' };

    // Disable the user, then present its (still matching) PIN.
    UserInfo stored;
    ASSERT_TRUE(mDelegate->GetUser(UserIndex::FromOneBased(2), stored));
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(2), 1, 1, CharSpan::fromCharString("alice"), 0,
                                   UserStatusEnum::kOccupiedDisabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                   stored.credentials.data(), stored.credentials.size()));

    Commands::LockDoor::Type request;
    request.PINCode = chip::Optional<ByteSpan>(ByteSpan(matchingPin));
    auto result     = tester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }
    auto event = tester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        Events::LockOperationError::DecodableType errorData;
        ASSERT_EQ(event->GetEventData(errorData), CHIP_NO_ERROR);
        EXPECT_EQ(errorData.operationError, OperationErrorEnum::kDisabledUserDenied);
    }

    // A matching PIN from an enabled user actuates the hardware.
    EXPECT_TRUE(mDelegate->SetUser(UserIndex::FromOneBased(2), 1, 1, CharSpan::fromCharString("alice"), 0,
                                   UserStatusEnum::kOccupiedEnabled, UserTypeEnum::kUnrestrictedUser, CredentialRuleEnum::kSingle,
                                   stored.credentials.data(), stored.credentials.size()));
    mDelegate->acceptHardware = true;
    auto enabledResult        = tester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(enabledResult.status.has_value());
    if (enabledResult.status.has_value())
    {
        EXPECT_EQ(enabledResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }
    mDelegate->acceptHardware = false;
}

TEST_F(TestDoorLockClusterStorage, RemoteLockWithoutRequiredPinIsRejected)
{
    // RequirePINforRemoteOperation exists when COTA and PIN are both enabled:
    // with it set, a missing PIN is an INVALID_CREDENTIAL denial.
    Config config(mTimerDelegate, fabricFixture.GetFabricTable());
    config.features.Set(Feature::kPinCredential).Set(Feature::kUser).Set(Feature::kCredentialsOverTheAirAccess);
    config.numberOfTotalUsersSupported  = kStorageUsers;
    config.numberOfPINUsersSupported    = kStorageCredentials;
    config.maxPINCodeLength             = 8;
    config.minPINCodeLength             = 4;
    config.wrongCodeEntryLimit          = 5;
    config.userCodeTemporaryDisableTime = 10;
    config.requirePINforRemoteOperation = true;

    auto localDelegate = chip::Platform::MakeUnique<StorageDelegate>();
    DoorLockCluster localCluster(kTestEndpointId + 3, *localDelegate, config);
    ClusterTester localTester{ localCluster };
    ASSERT_EQ(localCluster.Startup(localTester.GetServerClusterContext()), CHIP_NO_ERROR);
    EXPECT_EQ(localTester.WriteAttribute(Attributes::RequirePINforRemoteOperation::Id, true), CHIP_NO_ERROR);

    Commands::LockDoor::Type request;
    auto result = localTester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }
    auto event = localTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    if (event.has_value())
    {
        Events::LockOperationError::DecodableType errorData;
        ASSERT_EQ(event->GetEventData(errorData), CHIP_NO_ERROR);
        EXPECT_EQ(errorData.operationError, OperationErrorEnum::kInvalidCredential);
    }
}

TEST_F(TestDoorLockClusterStorage, RemoteLockWithWrongPinChargesTowardLockout)
{
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(2), kTestOwnerFabric, "alice", { 4 });

    static uint8_t wrongPin[] = { '0', '0', '0', '0' };
    Commands::LockDoor::Type request;
    request.PINCode = chip::Optional<ByteSpan>(ByteSpan(wrongPin));
    auto result     = tester.Invoke(Commands::LockDoor::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }
    ASSERT_TRUE(tester.GetNextGeneratedEvent().has_value()); // LockOperationError (kInvalidCredential)

    // The wrong entry charged one attempt: with the limit of 5, the lockout
    // engages on the fourth manual entry after it.
    for (int i = 0; i < 4; i++)
    {
        ASSERT_EQ(mCluster.HandleWrongCodeEntry(), CHIP_NO_ERROR);
    }
    EXPECT_TRUE(mCluster.IsLockoutEngaged());
}

TEST_F(TestDoorLockClusterStorage, SetCredentialValidatesAliroKeysAndSharesEndpointKeys)
{
    // Aliro credentials must carry the uncompressed EC public key prefix and
    // the exact key length, and evictable + non-evictable endpoint keys share
    // one capacity.
    Config config(mTimerDelegate, fabricFixture.GetFabricTable());
    config.features.Set(Feature::kPinCredential).Set(Feature::kUser).Set(Feature::kAliroProvisioning);
    config.numberOfTotalUsersSupported         = kStorageUsers;
    config.numberOfPINUsersSupported           = kStorageCredentials;
    config.numberOfCredentialsSupportedPerUser = kStorageCredentialsPerUser;

    auto localDelegate = chip::Platform::MakeUnique<StorageDelegate>();
    DoorLockCluster localCluster(kTestEndpointId + 3, *localDelegate, config);
    ClusterTester localTester{ localCluster };
    ASSERT_EQ(localCluster.Startup(localTester.GetServerClusterContext()), CHIP_NO_ERROR);

    static uint8_t notAPrefix[]            = { 0x01 };
    uint8_t shortKey[kAliroKeySize - 1]    = { kAliroUncompressedPointPrefix };
    static uint8_t validKey[kAliroKeySize] = { 0x04 };
    static uint8_t endpointKeys[4][kAliroKeySize];
    for (size_t i2 = 1; i2 < sizeof(validKey); i2++)
    {
        validKey[i2] = static_cast<uint8_t>(i2);
    }
    // Distinct endpoint keys: identical data at a different slot reports
    // DUPLICATE, which the shared-capacity test does not exercise.
    for (size_t key = 0; key < 4; key++)
    {
        endpointKeys[key][0]                 = kAliroUncompressedPointPrefix;
        endpointKeys[key][1]                 = static_cast<uint8_t>(key);
        endpointKeys[key][kAliroKeySize - 1] = 0x42;
    }

    for (const auto & data : { ByteSpan(notAPrefix), ByteSpan(shortKey) })
    {
        Commands::SetCredential::Type request;
        request.credential.credentialType  = CredentialTypeEnum::kAliroCredentialIssuerKey;
        request.credential.credentialIndex = 1;
        request.credentialData             = data;
        request.operationType              = DataOperationTypeEnum::kAdd;
        request.userIndex                  = DataModel::Nullable<uint16_t>();
        request.userStatus                 = DataModel::Nullable<UserStatusEnum>();
        request.userType                   = DataModel::Nullable<UserTypeEnum>();
        auto result                        = localTester.Invoke(Commands::SetCredential::Id, request);
        ASSERT_TRUE(result.IsSuccess());
        ASSERT_TRUE(result.response.has_value());
        if (result.response.has_value())
        {
            EXPECT_EQ(result.response->status, DlStatus::kInvalidField);
        }
    }

    // A valid issuer key is stored and reported back with its data.
    Commands::SetCredential::Type issuerRequest;
    issuerRequest.credential.credentialType  = CredentialTypeEnum::kAliroCredentialIssuerKey;
    issuerRequest.credential.credentialIndex = 1;
    issuerRequest.credentialData             = ByteSpan(validKey);
    issuerRequest.operationType              = DataOperationTypeEnum::kAdd;
    issuerRequest.userIndex                  = DataModel::Nullable<uint16_t>();
    issuerRequest.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    issuerRequest.userType                   = DataModel::Nullable<UserTypeEnum>();
    auto issuerResult                        = localTester.Invoke(Commands::SetCredential::Id, issuerRequest);
    ASSERT_TRUE(issuerResult.IsSuccess());
    ASSERT_TRUE(issuerResult.response.has_value());
    if (issuerResult.response.has_value())
    {
        EXPECT_EQ(issuerResult.response->status, DlStatus::kSuccess);
    }

    // Endpoint keys share the capacity (4 keys here): the 5th key fails with
    // RESOURCE_EXHAUSTED.
    for (uint16_t i = 1; i <= 4; i++)
    {
        Commands::SetCredential::Type endpointRequest;
        endpointRequest.credential.credentialType  = CredentialTypeEnum::kAliroEvictableEndpointKey;
        endpointRequest.credential.credentialIndex = i;
        endpointRequest.credentialData             = ByteSpan(endpointKeys[i - 1]);
        endpointRequest.operationType              = DataOperationTypeEnum::kAdd;
        endpointRequest.userIndex                  = DataModel::Nullable<uint16_t>();
        endpointRequest.userStatus                 = DataModel::Nullable<UserStatusEnum>();
        endpointRequest.userType                   = DataModel::Nullable<UserTypeEnum>();
        auto endpointResult                        = localTester.Invoke(Commands::SetCredential::Id, endpointRequest);
        ASSERT_TRUE(endpointResult.IsSuccess());
        ASSERT_TRUE(endpointResult.response.has_value());
        if (endpointResult.response.has_value())
        {
            EXPECT_EQ(endpointResult.response->status, DlStatus::kSuccess);
        }
    }
    Commands::SetCredential::Type overflowRequest;
    overflowRequest.credential.credentialType  = CredentialTypeEnum::kAliroNonEvictableEndpointKey;
    overflowRequest.credential.credentialIndex = 1;
    overflowRequest.credentialData             = ByteSpan(endpointKeys[3]);
    overflowRequest.operationType              = DataOperationTypeEnum::kAdd;
    overflowRequest.userIndex                  = DataModel::Nullable<uint16_t>();
    overflowRequest.userStatus                 = DataModel::Nullable<UserStatusEnum>();
    overflowRequest.userType                   = DataModel::Nullable<UserTypeEnum>();
    auto overflowResult                        = localTester.Invoke(Commands::SetCredential::Id, overflowRequest);
    ASSERT_TRUE(overflowResult.IsSuccess());
    ASSERT_TRUE(overflowResult.response.has_value());
    if (overflowResult.response.has_value())
    {
        EXPECT_EQ(overflowResult.response->status, DlStatus::kResourceExhausted);
    }

    Commands::GetCredentialStatus::Type statusRequest;
    statusRequest.credential.credentialType  = CredentialTypeEnum::kAliroCredentialIssuerKey;
    statusRequest.credential.credentialIndex = 1;
    auto statusResult                        = localTester.Invoke(Commands::GetCredentialStatus::Id, statusRequest);
    ASSERT_TRUE(statusResult.IsSuccess());
    ASSERT_TRUE(statusResult.response.has_value());
    if (statusResult.response.has_value())
    {
        EXPECT_TRUE(statusResult.response->credentialExists);
        ASSERT_TRUE(statusResult.response->credentialData.HasValue());
        ASSERT_FALSE(statusResult.response->credentialData.Value().IsNull());
        EXPECT_TRUE(statusResult.response->credentialData.Value().Value().data_equal(ByteSpan(validKey)));
    }
}

// =============================================================================
// Schedule + Aliro command tests
// =============================================================================

TEST_F(TestDoorLockClusterStorage, SetWeekDayScheduleFlow)
{
    // Create a user first (schedule commands require an existing user).
    Commands::SetUser::Type setUserRequest;
    setUserRequest.userIndex      = 1;
    setUserRequest.operationType  = DataOperationTypeEnum::kAdd;
    setUserRequest.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString(""));
    setUserRequest.userUniqueID   = DataModel::Nullable<uint32_t>(0);
    setUserRequest.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    setUserRequest.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    setUserRequest.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    {
        auto setStatus = tester.Invoke(Commands::SetUser::Id, setUserRequest);
        ASSERT_TRUE(setStatus.status.has_value());
        if (setStatus.status.has_value())
        {
            ASSERT_TRUE(setStatus.status->IsSuccess());
        }
    }
    tester.GetNextGeneratedEvent();

    // Set a weekday schedule.
    Commands::SetWeekDaySchedule::Type scheduleRequest;
    scheduleRequest.weekDayIndex = 1;
    scheduleRequest.userIndex    = 1;
    scheduleRequest.daysMask     = DaysMaskMap(1 << 1);
    scheduleRequest.startHour    = 12;
    scheduleRequest.startMinute  = 0;
    scheduleRequest.endHour      = 13;
    scheduleRequest.endMinute    = 30;

    auto setStatus = tester.Invoke(Commands::SetWeekDaySchedule::Id, scheduleRequest);
    ASSERT_TRUE(setStatus.status.has_value());
    if (setStatus.status.has_value())
    {
        EXPECT_EQ(setStatus.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
    }
    ASSERT_TRUE(tester.GetNextGeneratedEvent().has_value()); // LockUserChange (weekday add)

    // Read it back.
    Commands::GetWeekDaySchedule::Type getRequest;
    getRequest.weekDayIndex = 1;
    getRequest.userIndex    = 1;
    auto getResult          = tester.Invoke(Commands::GetWeekDaySchedule::Id, getRequest);
    ASSERT_TRUE(getResult.IsSuccess());
    ASSERT_TRUE(getResult.response.has_value());
    if (getResult.response.has_value())
    {
        EXPECT_EQ(getResult.response->weekDayIndex, 1u);
        EXPECT_EQ(getResult.response->userIndex, 1u);
        EXPECT_EQ(getResult.response->status, DlStatus::kSuccess);
        ASSERT_TRUE(getResult.response->daysMask.HasValue());
        EXPECT_EQ(getResult.response->daysMask.Value().Raw(), (1 << 1));
    }

    // Out-of-range daysMask bit 0x80 -> InvalidCommand.
    scheduleRequest.daysMask = DaysMaskMap(0x80);
    auto invalidDaysMask     = tester.Invoke(Commands::SetWeekDaySchedule::Id, scheduleRequest);
    ASSERT_TRUE(invalidDaysMask.status.has_value());
    if (invalidDaysMask.status.has_value())
    {
        EXPECT_EQ(invalidDaysMask.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    // End time not after start time -> InvalidCommand.
    scheduleRequest.daysMask  = DaysMaskMap(1 << 1);
    scheduleRequest.startHour = 15;
    scheduleRequest.endHour   = 14;
    auto invalidTimes         = tester.Invoke(Commands::SetWeekDaySchedule::Id, scheduleRequest);
    ASSERT_TRUE(invalidTimes.status.has_value());
    if (invalidTimes.status.has_value())
    {
        EXPECT_EQ(invalidTimes.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }

    // Clear a single schedule, then read back NOT_FOUND.
    Commands::ClearWeekDaySchedule::Type clearRequest;
    clearRequest.weekDayIndex = 1;
    clearRequest.userIndex    = 1;
    {
        auto clearResult = tester.Invoke(Commands::ClearWeekDaySchedule::Id, clearRequest);
        ASSERT_TRUE(clearResult.status.has_value());
        if (clearResult.status.has_value())
        {
            EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
    ASSERT_TRUE(tester.GetNextGeneratedEvent().has_value()); // LockUserChange (weekday clear)
    auto notFound = tester.Invoke(Commands::GetWeekDaySchedule::Id, getRequest);
    ASSERT_TRUE(notFound.IsSuccess());
    ASSERT_TRUE(notFound.response.has_value());
    if (notFound.response.has_value())
    {
        EXPECT_EQ(notFound.response->status, DlStatus::kNotFound);
    }
}

TEST_F(TestDoorLockClusterStorage, SetYearDayScheduleValidation)
{
    Commands::SetUser::Type setUserRequest;
    setUserRequest.userIndex      = 1;
    setUserRequest.operationType  = DataOperationTypeEnum::kAdd;
    setUserRequest.userName       = DataModel::Nullable<CharSpan>(CharSpan::fromCharString(""));
    setUserRequest.userUniqueID   = DataModel::Nullable<uint32_t>(0);
    setUserRequest.userStatus     = DataModel::Nullable<UserStatusEnum>(UserStatusEnum::kOccupiedEnabled);
    setUserRequest.userType       = DataModel::Nullable<UserTypeEnum>(UserTypeEnum::kUnrestrictedUser);
    setUserRequest.credentialRule = DataModel::Nullable<CredentialRuleEnum>(CredentialRuleEnum::kSingle);
    {
        auto setStatus = tester.Invoke(Commands::SetUser::Id, setUserRequest);
        ASSERT_TRUE(setStatus.status.has_value());
        if (setStatus.status.has_value())
        {
            ASSERT_TRUE(setStatus.status->IsSuccess());
        }
    }
    tester.GetNextGeneratedEvent();

    Commands::SetYearDaySchedule::Type scheduleRequest;
    scheduleRequest.yearDayIndex   = 1;
    scheduleRequest.userIndex      = 1;
    scheduleRequest.localStartTime = 0;
    scheduleRequest.localEndTime   = 100;

    {
        auto result = tester.Invoke(Commands::SetYearDaySchedule::Id, scheduleRequest);
        ASSERT_TRUE(result.status.has_value());
        if (result.status.has_value())
        {
            EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
    ASSERT_TRUE(tester.GetNextGeneratedEvent().has_value());

    // localEndTime equal to localStartTime -> InvalidCommand.
    scheduleRequest.localStartTime = 100;
    scheduleRequest.localEndTime   = 100;
    {
        auto result = tester.Invoke(Commands::SetYearDaySchedule::Id, scheduleRequest);
        ASSERT_TRUE(result.status.has_value());
        if (result.status.has_value())
        {
            EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
        }
    }

    // Clear the user: the schedule clear-all variant (0xFE) answers Success.
    Commands::ClearYearDaySchedule::Type clearRequest;
    clearRequest.yearDayIndex = kDoorLockAllSchedulesIndex;
    clearRequest.userIndex    = 1;
    {
        auto clearResult = tester.Invoke(Commands::ClearYearDaySchedule::Id, clearRequest);
        ASSERT_TRUE(clearResult.status.has_value());
        if (clearResult.status.has_value())
        {
            EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
}

TEST_F(TestDoorLockClusterStorage, SetHolidayScheduleFlow)
{
    Commands::SetHolidaySchedule::Type request;
    request.holidayIndex   = 1;
    request.localStartTime = 0;
    request.localEndTime   = 1000;
    request.operatingMode  = OperatingModeEnum::kNormal;

    {
        auto result = tester.Invoke(Commands::SetHolidaySchedule::Id, request);
        ASSERT_TRUE(result.status.has_value());
        if (result.status.has_value())
        {
            EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
    // Holiday schedules are not user data: no LockUserChange event.
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());

    // Read it back.
    Commands::GetHolidaySchedule::Type getRequest;
    getRequest.holidayIndex = 1;
    auto result             = tester.Invoke(Commands::GetHolidaySchedule::Id, getRequest);
    ASSERT_TRUE(result.IsSuccess());
    ASSERT_TRUE(result.response.has_value());
    if (result.response.has_value())
    {
        EXPECT_EQ(result.response->holidayIndex, 1u);
        EXPECT_EQ(result.response->status, DlStatus::kSuccess);
        ASSERT_TRUE(result.response->localStartTime.HasValue());
        EXPECT_EQ(result.response->localStartTime.Value(), 0u);
    }

    // Clear it.
    Commands::ClearHolidaySchedule::Type clearRequest;
    clearRequest.holidayIndex = 1;
    {
        auto clearResult = tester.Invoke(Commands::ClearHolidaySchedule::Id, clearRequest);
        ASSERT_TRUE(clearResult.status.has_value());
        if (clearResult.status.has_value())
        {
            EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }

    // The clear answered NOT_FOUND only in the response of a re-read.
    auto emptyRead = tester.Invoke(Commands::GetHolidaySchedule::Id, getRequest);
    ASSERT_TRUE(emptyRead.IsSuccess());
    ASSERT_TRUE(emptyRead.response.has_value());
    if (emptyRead.response.has_value())
    {
        EXPECT_EQ(emptyRead.response->status, DlStatus::kNotFound);
    }
}

// =============================================================================
// Aliro reader provisioning tests
// =============================================================================

namespace {

constexpr size_t kAliroSigningKeySize            = 32;
constexpr size_t kAliroReaderVerificationKeySize = 65;
constexpr size_t kAliroReaderGroupIdentifierSize = 16;
constexpr size_t kAliroGroupResolvingKeySize     = 16;

TEST_F(TestDoorLockClusterAliro, SetAliroReaderConfigStoresConfigAndMarksAttributesDirty)
{
    static uint8_t signingKeyData[kAliroSigningKeySize]               = { 0 };
    static uint8_t groupResolvingKeyData[kAliroGroupResolvingKeySize] = { 0 };
    const Commands::SetAliroReaderConfig::Type request{
        ByteSpan(signingKeyData),
        ByteSpan(mDelegate.mStoredVerificationKey.data(), mDelegate.mStoredVerificationKey.size()),
        ByteSpan(mDelegate.mStoredVerificationKey.data(), kAliroReaderGroupIdentifierSize),
        MakeOptional(ByteSpan(groupResolvingKeyData)),
    };

    auto result = tester.Invoke(Commands::SetAliroReaderConfig::Id, request);
    ASSERT_TRUE(result.IsSuccess());

    const auto & dirty = tester.GetDirtyList();
    EXPECT_TRUE(std::any_of(dirty.begin(), dirty.end(), [](const ConcreteAttributePath & p) {
        return p.mAttributeId == Attributes::AliroReaderVerificationKey::Id;
    }));
    EXPECT_TRUE(std::any_of(dirty.begin(), dirty.end(), [](const ConcreteAttributePath & p) {
        return p.mAttributeId == Attributes::AliroReaderGroupIdentifier::Id;
    }));
    EXPECT_TRUE(std::any_of(dirty.begin(), dirty.end(), [](const ConcreteAttributePath & p) {
        return p.mAttributeId == Attributes::AliroGroupResolvingKey::Id;
    }));

    // A second set on a configured reader is an INVALID_IN_STATE rejection.
    auto again = tester.Invoke(Commands::SetAliroReaderConfig::Id, request);
    ASSERT_TRUE(again.status.has_value());
    if (again.status.has_value())
    {
        EXPECT_EQ(again.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidInState);
    }
    EXPECT_EQ(tester.GetDirtyList().size(), 3u);
}

TEST_F(TestDoorLockClusterAliro, SetAliroReaderConfigRejectsGroupResolvingKeyMismatch)
{
    static uint8_t signingKeyData[kAliroSigningKeySize]                 = { 0 };
    static uint8_t verificationKeyData[kAliroReaderVerificationKeySize] = { 0 };
    static uint8_t groupIdentifierData[kAliroReaderGroupIdentifierSize] = { 0 };

    // BLE UWB is enabled but no group resolving key is sent: INVALID_COMMAND.
    const Commands::SetAliroReaderConfig::Type withoutKey{ ByteSpan(signingKeyData), ByteSpan(verificationKeyData),
                                                           ByteSpan(groupIdentifierData), Optional<ByteSpan>() };
    auto result = tester.Invoke(Commands::SetAliroReaderConfig::Id, withoutKey);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
    }
    EXPECT_TRUE(tester.GetDirtyList().empty());
}

TEST_F(TestDoorLockClusterAliro, SetAliroReaderConfigRejectsInvalidKeySizes)
{
    static uint8_t signingKeyData[kAliroSigningKeySize - 1]             = { 0 };
    static uint8_t verificationKeyData[kAliroReaderVerificationKeySize] = { 0 };
    static uint8_t groupIdentifierData[kAliroReaderGroupIdentifierSize] = { 0 };
    static uint8_t groupResolvingKeyData[kAliroGroupResolvingKeySize]   = { 0 };

    const Commands::SetAliroReaderConfig::Type request{ ByteSpan(signingKeyData), ByteSpan(verificationKeyData),
                                                        ByteSpan(groupIdentifierData),
                                                        MakeOptional(ByteSpan(groupResolvingKeyData)) };
    auto result = tester.Invoke(Commands::SetAliroReaderConfig::Id, request);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::ConstraintError);
    }
    EXPECT_TRUE(tester.GetDirtyList().empty());
}

TEST_F(TestDoorLockClusterAliro, ClearAliroReaderConfigSkipsAnUnconfiguredReader)
{
    // Unconfigured reader: Clear succeeds and marks no attributes dirty.
    auto result = tester.Invoke(Commands::ClearAliroReaderConfig::Id, Commands::ClearAliroReaderConfig::Type());
    ASSERT_TRUE(result.IsSuccess());
    EXPECT_TRUE(tester.GetDirtyList().empty());
}

TEST_F(TestDoorLockClusterAliro, ClearAliroReaderConfigRemovesAStoredConfig)
{
    // Configure the reader (through the command), then clear it: the clear
    // marks the attributes dirty and the reader reads as null afterwards.
    static uint8_t signingKeyData[kAliroSigningKeySize]                 = { 0 };
    static uint8_t groupIdentifierData[kAliroReaderGroupIdentifierSize] = { 0 };
    static uint8_t groupResolvingKeyData[kAliroGroupResolvingKeySize]   = { 0 };
    const Commands::SetAliroReaderConfig::Type request{
        ByteSpan(signingKeyData), ByteSpan(mDelegate.mStoredVerificationKey.data(), mDelegate.mStoredVerificationKey.size()),
        ByteSpan(groupIdentifierData), MakeOptional(ByteSpan(groupResolvingKeyData))
    };

    ASSERT_TRUE(tester.Invoke(Commands::SetAliroReaderConfig::Id, request).IsSuccess());
    tester.GetDirtyList().clear();

    auto clear = tester.Invoke(Commands::ClearAliroReaderConfig::Id, Commands::ClearAliroReaderConfig::Type());
    ASSERT_TRUE(clear.IsSuccess());

    const auto & dirty = tester.GetDirtyList();
    EXPECT_TRUE(std::any_of(dirty.begin(), dirty.end(), [](const ConcreteAttributePath & p) {
        return p.mAttributeId == Attributes::AliroReaderVerificationKey::Id;
    }));
    EXPECT_TRUE(std::any_of(dirty.begin(), dirty.end(), [](const ConcreteAttributePath & p) {
        return p.mAttributeId == Attributes::AliroReaderGroupIdentifier::Id;
    }));

    DataModel::Nullable<ByteSpan> verificationKey;
    ASSERT_EQ(tester.ReadAttribute(Attributes::AliroReaderVerificationKey::Id, verificationKey), CHIP_NO_ERROR);
    EXPECT_TRUE(verificationKey.IsNull());
}

TEST_F(TestDoorLockClusterAliro, ClearAliroReaderConfigReportsUnreadableVerificationKey)
{
    // A failing verification-key read leaves the stored state unknown: the
    // clear must report failure instead of assuming the reader is empty.
    mDelegate.mGetFails = true;
    auto result         = tester.Invoke(Commands::ClearAliroReaderConfig::Id, Commands::ClearAliroReaderConfig::Type());
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }
}

TEST_F(TestDoorLockClusterStorage, ClearWeekDayScheduleTwiceReturnsSuccess)
{
    // Clearing an already-clear schedule is a successful no-op (second call).
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });

    Commands::ClearWeekDaySchedule::Type clearRequest;
    clearRequest.weekDayIndex = 1;
    clearRequest.userIndex    = 1;
    {
        auto clearResult = tester.Invoke(Commands::ClearWeekDaySchedule::Id, clearRequest);
        ASSERT_TRUE(clearResult.status.has_value());
        if (clearResult.status.has_value())
        {
            EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
    {
        auto repeatResult = tester.Invoke(Commands::ClearWeekDaySchedule::Id, clearRequest);
        ASSERT_TRUE(repeatResult.status.has_value());
        if (repeatResult.status.has_value())
        {
            EXPECT_EQ(repeatResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
}

TEST_F(TestDoorLockClusterStorage, ClearYearDayScheduleTwiceReturnsSuccess)
{
    // Year-day duplicate clears behave the same: the second clear is a
    // successful no-op.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });

    Commands::ClearYearDaySchedule::Type clearRequest;
    clearRequest.yearDayIndex = 1;
    clearRequest.userIndex    = 1;
    {
        auto clearResult = tester.Invoke(Commands::ClearYearDaySchedule::Id, clearRequest);
        ASSERT_TRUE(clearResult.status.has_value());
        if (clearResult.status.has_value())
        {
            EXPECT_EQ(clearResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
    {
        auto repeatResult = tester.Invoke(Commands::ClearYearDaySchedule::Id, clearRequest);
        ASSERT_TRUE(repeatResult.status.has_value());
        if (repeatResult.status.has_value())
        {
            EXPECT_EQ(repeatResult.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Success);
        }
    }
}

} // namespace

TEST_F(TestDoorLockClusterStorage, ClearWeekDayScheduleAllReturnsFailureWhenADelegateClearFails)
{
    // The bulk clear stops at the failing slot and reports Failure after
    // earlier slots cleared.
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });
    EXPECT_EQ(mDelegate->SetSchedule(ScheduleIndex::FromOneBased(1), UserIndex::FromOneBased(1), DlScheduleStatus::kOccupied,
                                     DaysMaskMap(0x01), 6, 0, 8, 0),
              DlStatus::kSuccess);
    EXPECT_EQ(mDelegate->SetSchedule(ScheduleIndex::FromOneBased(2), UserIndex::FromOneBased(1), DlScheduleStatus::kOccupied,
                                     DaysMaskMap(0x02), 7, 0, 9, 0),
              DlStatus::kSuccess);
    tester.GetNextGeneratedEvent();

    mDelegate->failScheduleClearSlot = chip::Optional<uint8_t>(2);

    Commands::ClearWeekDaySchedule::Type clearAllRequest;
    clearAllRequest.weekDayIndex = kDoorLockAllSchedulesIndex;
    clearAllRequest.userIndex    = 1;
    auto result                  = tester.Invoke(Commands::ClearWeekDaySchedule::Id, clearAllRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }

    // Slot 1 cleared, slot 2 survived, and no event goes out for the partial run.
    WeekDaySchedule scheduleInfo{ DaysMaskMap(0) };
    EXPECT_EQ(mDelegate->GetSchedule(ScheduleIndex::FromOneBased(1), UserIndex::FromOneBased(1), scheduleInfo),
              DlStatus::kNotFound);
    EXPECT_EQ(mDelegate->GetSchedule(ScheduleIndex::FromOneBased(2), UserIndex::FromOneBased(1), scheduleInfo), DlStatus::kSuccess);
    EXPECT_FALSE(tester.GetNextGeneratedEvent().has_value());
    EXPECT_TRUE(tester.GetNextGeneratedEvent().has_value() == false);
}

TEST_F(TestDoorLockClusterStorage, ClearYearDayScheduleAllReturnsFailureWhenADelegateClearFails)
{
    SeedUserWithPinCredentials(*mDelegate, UserIndex::FromOneBased(1), kTestOwnerFabric, "alice", { 1 });
    EXPECT_EQ(
        mDelegate->SetSchedule(ScheduleIndex::FromOneBased(1), UserIndex::FromOneBased(1), DlScheduleStatus::kOccupied, 100, 200),
        DlStatus::kSuccess);
    EXPECT_EQ(
        mDelegate->SetSchedule(ScheduleIndex::FromOneBased(2), UserIndex::FromOneBased(1), DlScheduleStatus::kOccupied, 300, 400),
        DlStatus::kSuccess);

    mDelegate->failScheduleClearSlot = chip::Optional<uint8_t>(2 + 100);

    Commands::ClearYearDaySchedule::Type clearAllRequest;
    clearAllRequest.yearDayIndex = kDoorLockAllSchedulesIndex;
    clearAllRequest.userIndex    = 1;
    auto result                  = tester.Invoke(Commands::ClearYearDaySchedule::Id, clearAllRequest);
    ASSERT_TRUE(result.status.has_value());
    if (result.status.has_value())
    {
        EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::Failure);
    }

    YearDaySchedule yearInfo{};
    EXPECT_EQ(mDelegate->GetSchedule(ScheduleIndex::FromOneBased(1), UserIndex::FromOneBased(1), yearInfo), DlStatus::kNotFound);
    EXPECT_EQ(mDelegate->GetSchedule(ScheduleIndex::FromOneBased(2), UserIndex::FromOneBased(1), yearInfo), DlStatus::kSuccess);
}

TEST_F(TestDoorLockClusterStorage, ClearHolidayScheduleRejectsInvalidIndices)
{
    // Index 0 and one past the configured capacity are both InvalidCommand.
    Commands::ClearHolidaySchedule::Type clearRequest;
    clearRequest.holidayIndex = 0;
    {
        auto result = tester.Invoke(Commands::ClearHolidaySchedule::Id, clearRequest);
        ASSERT_TRUE(result.status.has_value());
        if (result.status.has_value())
        {
            EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
        }
    }
    clearRequest.holidayIndex = kStorageSchedules + 1;
    {
        auto result = tester.Invoke(Commands::ClearHolidaySchedule::Id, clearRequest);
        ASSERT_TRUE(result.status.has_value());
        if (result.status.has_value())
        {
            EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Protocols::InteractionModel::Status::InvalidCommand);
        }
    }
}
