/**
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

#pragma once

#include <app/CommandHandler.h>
#include <app/ConcreteCommandPath.h>
#include <app/clusters/door-lock-server/door-lock-delegate.h>
#include <app/clusters/door-lock-server/door-lock-types.h>
#include <app/data-model/Nullable.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <clusters/DoorLock/Attributes.h>
#include <clusters/DoorLock/Commands.h>
#include <clusters/DoorLock/Enums.h>
#include <clusters/DoorLock/Events.h>
#include <clusters/DoorLock/Metadata.h>
#include <clusters/DoorLock/Structs.h>
#include <credentials/FabricTable.h>
#include <lib/support/BitFlags.h>
#include <lib/support/BitMask.h>
#include <lib/support/Span.h>
#include <lib/support/TimerDelegate.h>
#include <protocols/interaction_model/StatusCode.h>

#include <array>
#include <cstdint>

namespace chip {
namespace app {
namespace Clusters {
namespace DoorLock {

namespace Internal {
// Spec: Language attribute is constrained to a maximum of 3 characters.
inline constexpr size_t kMaxLanguageLength = 3;
} // namespace Internal

using CredentialStruct = Structs::CredentialStruct::Type;

/// Optional attribute enablement of the cluster.
///
/// A struct of flags is used instead of `OptionalAttributeSet` because Door Lock
/// attribute ids exceed the 32-bit mask range supported by `OptionalAttributeSet`.
struct OptionalAttributes
{
    bool language                     = false;
    bool ledSettings                  = false;
    bool autoRelockTime               = false;
    bool soundVolume                  = false;
    bool defaultConfigurationRegister = false;
    bool enableLocalProgramming       = false;
    bool enableOneTouchLocking        = false;
    bool enableInsideStatusLED        = false;
    bool enablePrivacyModeButton      = false;
    bool localProgrammingFeatures     = false;
    // Feature-gated optional attributes ([DPS], [!USR & PIN] and [USR]
    // conformance): present only when the flag is set AND the feature condition
    // is satisfied.
    bool doorOpenEvents      = false;
    bool doorClosedEvents    = false;
    bool openPeriod          = false;
    bool sendPINOverTheAir   = false;
    bool expiringUserTimeout = false;
};

/// Values that configure a single DoorLock cluster instance.
///
/// This is a passive configuration bundle: all fields have spec-compliant
/// defaults and are fixed after construction. Fields describing "F" (fixed)
/// attributes describe the physical lock and must match the actual hardware.
struct Config
{
    explicit Config(TimerDelegate & timerDelegateIn, FabricTable & fabricTableIn) :
        timerDelegate(timerDelegateIn), fabricTable(fabricTableIn)
    {}

    // ---- Feature configuration ----------------------------------------------
    BitFlags<Feature> features;
    OptionalAttributes optionalAttributes;

    // ---- Fixed attributes ----------------------------------------------------
    DlLockType lockType = DlLockType::kDeadBolt;
    // The OperatingModesBitmap uses inverted polarity: a `0` bit marks a
    // supported mode and undefined bits are `1`. The 0xFFF6 default supports
    // Normal and NoRemoteLockUnlock only.
    BitMask<DlSupportedOperatingModes> supportedOperatingModes = BitMask<DlSupportedOperatingModes>(0xFFF6);

    // Capacities, only used when the corresponding feature is enabled.
    uint16_t numberOfTotalUsersSupported             = 0;
    uint16_t numberOfPINUsersSupported               = 0;
    uint16_t numberOfRFIDUsersSupported              = 0;
    uint8_t numberOfWeekDaySchedulesPerUser          = 0;
    uint8_t numberOfYearDaySchedulesPerUser          = 0;
    uint8_t numberOfHolidaySchedulesSupported        = 0;
    uint8_t numberOfCredentialsSupportedPerUser      = 0;
    uint16_t numberOfFingerprintCredentialsSupported = 0;
    uint16_t numberOfFingerVeinCredentialsSupported  = 0;
    uint16_t numberOfFaceCredentialsSupported        = 0;
    uint8_t minFingerprintCredentialLength           = 0;
    uint8_t maxFingerprintCredentialLength           = 0;
    uint8_t minFingerVeinCredentialLength            = 0;
    uint8_t maxFingerVeinCredentialLength            = 0;
    uint8_t minFaceCredentialLength                  = 0;
    uint8_t maxFaceCredentialLength                  = 0;
    // Credential rules the cluster accepts for SetUser. The default rule
    // (kSingle) is always accepted; dual and tri only when added here, so an
    // unconfigured cluster keeps the single-user behavior.
    BitMask<DlCredentialRuleMask> credentialRulesSupport{ DlCredentialRuleMask::kSingle };

    uint8_t maxPINCodeLength  = 0;
    uint8_t minPINCodeLength  = 0;
    uint8_t maxRFIDCodeLength = 0;
    uint8_t minRFIDCodeLength = 0;

    // ---- Initial values for mutable attributes --------------------------------
    DataModel::Nullable<DlLockState> lockState;
    DataModel::Nullable<DoorStateEnum> doorState;
    uint32_t doorOpenEvents         = 0;
    uint32_t doorClosedEvents       = 0;
    uint16_t openPeriod             = 0;
    bool actuatorEnabled            = true;
    OperatingModeEnum operatingMode = OperatingModeEnum::kNormal;
    CharSpan language;
    uint8_t ledSettings     = 0;
    uint32_t autoRelockTime = 0;
    uint8_t soundVolume     = 0;
    BitMask<DlDefaultConfigurationRegister> defaultConfigurationRegister;
    bool enableLocalProgramming  = true;
    bool enableOneTouchLocking   = false;
    bool enableInsideStatusLED   = false;
    bool enablePrivacyModeButton = false;
    BitMask<DlLocalProgrammingFeatures> localProgrammingFeatures;
    uint8_t wrongCodeEntryLimit          = 3;
    uint8_t userCodeTemporaryDisableTime = 10;
    bool sendPINOverTheAir               = false;
    bool requirePINforRemoteOperation    = false;
    uint16_t expiringUserTimeout         = 10;

    /// Timer delegate used for auto-relock scheduling and monotonic timestamps.
    TimerDelegate & timerDelegate;

    /// Fabric table the cluster registers its fabric-removal observer with
    /// ([USR] feature).
    FabricTable & fabricTable;
};

/**
 * @brief Code-driven implementation of the Matter Door Lock cluster (0x0101).
 *
 * One instance per endpoint. All attribute state is stored in class members
 * (or provided by the delegate for Aliro attributes); the ember attribute
 * store is not used.
 *
 * Hardware actuation is performed by the DoorLock::Delegate; user/credential
 * and schedule storage integration is layered on top of the same delegate.
 */
class DoorLockCluster : public DefaultServerCluster
{
public:
    DoorLockCluster(EndpointId endpointId, Delegate & delegate, const Config & config);

    ~DoorLockCluster() override;

    // ---- ServerClusterInterface implementation --------------------------------

    CHIP_ERROR Startup(ServerClusterContext & context) override;

    void Shutdown(ClusterShutdownType shutdownType) override;

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    DataModel::ActionReturnStatus WriteAttribute(const DataModel::WriteAttributeRequest & request,
                                                 AttributeValueDecoder & decoder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               chip::TLV::TLVReader & input_arguments,
                                                               CommandHandler * handler) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;

    CHIP_ERROR GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder) override;

    // ---- Application-facing API ------------------------------------------------

    /// Reclaims the user records that fabricIndex created or last modified.
    /// Invoked by the fabric table observer on fabric removal.
    void OnFabricRemoved(FabricIndex fabricIndex);

    /// Applies a lock-state change originating from a local operation and emits the
    /// corresponding LockOperation / LockOperationError events.
    CHIP_ERROR SetLockState(DlLockState newState, OperationSourceEnum opSource, const DataModel::Nullable<uint16_t> & userIndex,
                            const Span<const CredentialStruct> & credentials, const DataModel::Nullable<FabricIndex> & fabricIdx,
                            const DataModel::Nullable<NodeId> & nodeId);

    /// Updates the door position state and emits a DoorStateChange event.
    CHIP_ERROR SetDoorState(DataModel::Nullable<DoorStateEnum> doorState);

    /// Sends a DoorLockAlarm event.
    CHIP_ERROR SendLockAlarmEvent(AlarmCodeEnum alarmCode);

    /// Counts a wrong credential entry against WrongCodeEntryLimit, engaging the
    /// temporary lockout when the limit is reached.
    CHIP_ERROR HandleWrongCodeEntry();

    /// Clears the wrong-code entry attempts counter.
    void ResetWrongCodeEntryAttempts();

    /// True while the UserCodeTemporaryDisableTime lockout window is active.
    bool IsLockoutEngaged() const;

    // ---- Feature access (application-facing API) ----------------

    BitFlags<Feature> Features() const { return mFeatures; }

    /// True when the current OperatingMode allows remote lock/unlock operations.
    bool RemoteOperationEnabled() const
    {
        return (mOperatingMode != OperatingModeEnum::kPrivacy) && (mOperatingMode != OperatingModeEnum::kNoRemoteLockUnlock);
    }

    DlLockState GetLockState() const { return mLockState.ValueOr(DlLockState::kNotFullyLocked); }
    const DataModel::Nullable<DlLockState> & GetLockStateNullable() const { return mLockState; }
    uint32_t GetAutoRelockTime() const { return mAutoRelockTime; }
    bool GetRequirePINforRemoteOperation() const { return mRequirePINforRemoteOperation; }

    /// Updates the ActuatorEnabled read-only state (application reported).
    void SetActuatorEnabled(bool actuatorEnabled)
    {
        SetAttributeValue(mActuatorEnabled, actuatorEnabled, Attributes::ActuatorEnabled::Id);
    }

    /// Updates the AutoRelockTime attribute without changing any pending relock.
    void SetAutoRelockTime(uint32_t autoRelockTime)
    {
        SetAttributeValue(mAutoRelockTime, autoRelockTime, Attributes::AutoRelockTime::Id);
    }

private:
    Delegate & mDelegate;
    TimerDelegate & mTimerDelegate;

    // ---- Fixed configuration (const after construction) ------------------------
    const BitFlags<Feature> mFeatures;
    const OptionalAttributes mOptionalAttributes;
    const DlLockType mLockType;
    const BitMask<DlSupportedOperatingModes> mSupportedOperatingModes;
    const uint16_t mNumberOfTotalUsersSupported;
    const uint16_t mNumberOfPINUsersSupported;
    const uint16_t mNumberOfRFIDUsersSupported;
    const uint8_t mNumberOfWeekDaySchedulesPerUser;
    const uint8_t mNumberOfYearDaySchedulesPerUser;
    const uint8_t mNumberOfHolidaySchedulesSupported;
    const uint16_t mNumberOfFingerprintCredentialsSupported;
    const uint16_t mNumberOfFingerVeinCredentialsSupported;
    const uint16_t mNumberOfFaceCredentialsSupported;
    const uint8_t mMinFingerprintCredentialLength;
    const uint8_t mMaxFingerprintCredentialLength;
    const uint8_t mMinFingerVeinCredentialLength;
    const uint8_t mMaxFingerVeinCredentialLength;
    const uint8_t mMinFaceCredentialLength;
    const uint8_t mMaxFaceCredentialLength;
    const uint8_t mNumberOfCredentialsSupportedPerUser;
    const BitMask<DlCredentialRuleMask> mCredentialRulesSupport;
    const uint8_t mMaxPINCodeLength;
    const uint8_t mMinPINCodeLength;
    const uint8_t mMaxRFIDCodeLength;
    const uint8_t mMinRFIDCodeLength;

    // ---- Mutable attribute storage ----------------------------------------------
    DataModel::Nullable<DlLockState> mLockState;
    DataModel::Nullable<DoorStateEnum> mDoorState;
    uint32_t mDoorOpenEvents;
    uint32_t mDoorClosedEvents;
    uint16_t mOpenPeriod;
    bool mActuatorEnabled;
    OperatingModeEnum mOperatingMode;
    std::array<char, Internal::kMaxLanguageLength> mLanguage;
    size_t mLanguageLength = 0;
    uint8_t mLEDSettings;
    uint32_t mAutoRelockTime;
    uint8_t mSoundVolume;
    BitMask<DlDefaultConfigurationRegister> mDefaultConfigurationRegister;
    bool mEnableLocalProgramming;
    bool mEnableOneTouchLocking;
    bool mEnableInsideStatusLED;
    bool mEnablePrivacyModeButton;
    BitMask<DlLocalProgrammingFeatures> mLocalProgrammingFeatures;
    uint8_t mWrongCodeEntryLimit;
    uint8_t mUserCodeTemporaryDisableTime;
    bool mSendPINOverTheAir;
    bool mRequirePINforRemoteOperation;
    uint16_t mExpiringUserTimeout;

    // ---- Wrong-code lockout state -------------------------------------------------
    System::Clock::Timestamp mLockoutEndTimestamp{ 0 };
    uint16_t mWrongCodeEntryAttempts = 0;

    /// TimerContext adapter so the cluster itself receives the auto-relock firing.
    struct AutoRelockTimerContext : public TimerContext
    {
        DoorLockCluster * cluster = nullptr;
        void TimerFired() override;
    };
    AutoRelockTimerContext mAutoRelockTimerContext;

    /// FabricTable observer that reclaims this endpoint's user records when a
    /// fabric used for a user record is removed. Kept as a composed observer
    /// (not a base class): deriving from FabricTable::Delegate would inject
    /// its "Delegate" name into the class scope, shadowing DoorLock::Delegate
    /// for the delegate member declarations.
    class FabricTableObserver : public FabricTable::Delegate
    {
    public:
        explicit FabricTableObserver(DoorLockCluster & clusterIn) : mCluster(clusterIn) {}
        void OnFabricRemoved(const FabricTable & fabricTable, FabricIndex fabricIndex) override
        {
            mCluster.OnFabricRemoved(fabricIndex);
        }

    private:
        DoorLockCluster & mCluster;
    };
    FabricTableObserver mFabricTableObserver;

    FabricTable & mFabricTable;

    // ---- Internal helpers -----------------------------------------------------------

    using DelegateLockOpHandler = std::optional<OperationErrorEnum> (Delegate::*)(const LockOperationRequest &);

    // ---- User / credential / schedule command handlers --------------------------

    /// Returns the command status (including cluster-specific codes like OCCUPIED).
    DataModel::ActionReturnStatus HandleSetUser(const DataModel::InvokeRequest & request,
                                                const Commands::SetUser::DecodableType & commandData);
    /// Sends GetUserResponse via handler and returns nullopt, or returns an error status.
    std::optional<DataModel::ActionReturnStatus> HandleGetUser(const DataModel::InvokeRequest & request, UserIndex userIndex,
                                                               CommandHandler * handler);
    /// Returns the command status; this command never carries a cluster-specific code.
    Protocols::InteractionModel::Status HandleClearUser(const DataModel::InvokeRequest & request, UserIndex userIndex);

    /// Sends the SetCredentialResponse itself and returns nullopt after it (the
    /// in-response status carries the validation outcome); paths that do not
    /// send a response return the interaction-model status, mirroring
    /// HandleGetUser.
    std::optional<DataModel::ActionReturnStatus> HandleSetCredential(const DataModel::InvokeRequest & request,
                                                                     const Commands::SetCredential::DecodableType & commandData,
                                                                     CommandHandler * handler, const ConcreteCommandPath & path);
    /// Sends its response itself and returns nullopt after, mirroring HandleGetUser.
    std::optional<DataModel::ActionReturnStatus> HandleGetCredentialStatus(CredentialTypeEnum credentialType,
                                                                           uint16_t credentialIndex, CommandHandler * handler,
                                                                           const ConcreteCommandPath & path);
    Protocols::InteractionModel::Status HandleClearCredential(const DataModel::InvokeRequest & request,
                                                              const Commands::ClearCredential::DecodableType & commandData);

    /// Schedule command handlers. Schedule slots are 1-based ScheduleIndex;
    /// only the Get* handlers carry a response (returning nullopt after it,
    /// mirroring HandleGetCredentialStatus); the Set/Clear paths return the
    /// interaction-model status. Holiday schedules are node-wide (no user
    /// index and no LockUserChange events).
    Protocols::InteractionModel::Status HandleSetWeekDaySchedule(const DataModel::InvokeRequest & request,
                                                                 ScheduleIndex weekDayIndex, UserIndex userIndex,
                                                                 chip::BitMask<DaysMaskMap> daysMask, uint8_t startHour,
                                                                 uint8_t startMinute, uint8_t endHour, uint8_t endMinute);
    std::optional<DataModel::ActionReturnStatus> HandleGetWeekDaySchedule(ScheduleIndex weekDayIndex, UserIndex userIndex,
                                                                          CommandHandler * handler,
                                                                          const ConcreteCommandPath & path);
    Protocols::InteractionModel::Status HandleClearWeekDaySchedule(const DataModel::InvokeRequest & request,
                                                                   ScheduleIndex weekDayIndex, UserIndex userIndex);

    Protocols::InteractionModel::Status HandleSetYearDaySchedule(const DataModel::InvokeRequest & request,
                                                                 ScheduleIndex yearDayIndex, UserIndex userIndex,
                                                                 uint32_t localStartTime, uint32_t localEndTime);
    std::optional<DataModel::ActionReturnStatus> HandleGetYearDaySchedule(ScheduleIndex yearDayIndex, UserIndex userIndex,
                                                                          CommandHandler * handler,
                                                                          const ConcreteCommandPath & path);
    Protocols::InteractionModel::Status HandleClearYearDaySchedule(const DataModel::InvokeRequest & request,
                                                                   ScheduleIndex yearDayIndex, UserIndex userIndex);

    Protocols::InteractionModel::Status HandleSetHolidaySchedule(ScheduleIndex holidayIndex, uint32_t localStartTime,
                                                                 uint32_t localEndTime, OperatingModeEnum operatingMode);
    std::optional<DataModel::ActionReturnStatus> HandleGetHolidaySchedule(ScheduleIndex holidayIndex, CommandHandler * handler,
                                                                          const ConcreteCommandPath & path);
    Protocols::InteractionModel::Status HandleClearHolidaySchedule(ScheduleIndex holidayIndex);

    /// Aliro reader provisioning (mustUseTimedInvoke per the model). The
    /// handlers report CHIP_ERROR through DataModel::ActionReturnStatus.
    DataModel::ActionReturnStatus HandleSetAliroReaderConfig(const ByteSpan & signingKey, const ByteSpan & verificationKey,
                                                             const ByteSpan & groupIdentifier,
                                                             const Optional<ByteSpan> & groupResolvingKey);
    DataModel::ActionReturnStatus HandleClearAliroReaderConfig();
    // ---- Command helpers (ported from the ember implementation) -----------------

    /// True when the user management feature is enabled (also required for
    /// per-user schedules and user-scoped credentials).
    bool SupportsUSR() const { return mFeatures.Has(Feature::kUser); }
    bool SupportsPIN() const { return mFeatures.Has(Feature::kPinCredential); }
    bool SupportsRFID() const { return mFeatures.Has(Feature::kRfidCredential); }
    bool SupportsFingers() const { return mFeatures.Has(Feature::kFingerCredentials); }
    bool SupportsFace() const { return mFeatures.Has(Feature::kFaceCredentials); }
    bool SupportsAliroProvisioning() const { return mFeatures.Has(Feature::kAliroProvisioning); }
    bool SupportsAliroBLEUWB() const { return mFeatures.Has(Feature::kAliroBLEUWB); }
    bool SupportsWeekDaySchedules() const { return mFeatures.Has(Feature::kWeekDayAccessSchedules); }
    bool SupportsYearDaySchedules() const { return mFeatures.Has(Feature::kYearDayAccessSchedules); }
    bool SupportsHolidaySchedules() const { return mFeatures.Has(Feature::kHolidaySchedules); }

    bool UserIndexValid(UserIndex userIndex) const;
    bool UserIndexValid(UserIndex userIndex, uint16_t & maxNumberOfUsers) const;

    /// ClearUser reserves 0xFFFE as the clear-all wildcard: a user capacity at
    /// or above the sentinel can not address its last slots. A failed Startup
    /// does not unregister the cluster, so the command handlers verify this
    /// again instead of trusting the Startup check.
    bool UserCapacityValid() const;

    /// True when no configured per-type credential capacity (PIN / RFID /
    /// fingerprint / finger-vein / face slot counts) reaches the wire sentinel
    /// for "all users" (0xFFFE). Capacities at the sentinel would let a Set
    /// pick the clear-all credential index and make the inclusive index scans
    /// wrap around. The per-user credential limit is a uint8_t and cannot
    /// reach the sentinel.
    bool CredentialCapacityValid() const;

    /// True when none of the schedule capacities reaches the clear-all
    /// wildcard (0xFE, the wire max is 0xFD): capacities at the sentinel
    /// would make the bulk-clear scans wrap or miss the top slot.
    bool ScheduleCapacityValid() const;

    /// Sets userIndex to the first occupied slot at or after startIndex, or the
    /// invalid index when no occupied slot exists. Returns CHIP_ERROR_INTERNAL
    /// on a delegate lookup failure so callers can distinguish it from "no more
    /// users".
    CHIP_ERROR FindOccupiedUserSlot(UserIndex startIndex, UserIndex & userIndex) const;

    /// Reclaims credentials owned by the removed fabric (unstamps it while
    /// keeping the records), before the index can be reused. Part of the
    /// fabric-removal path; keeps scanning on read/write failures.
    void ClearFabricFromCredentials(CredentialTypeEnum credentialType, chip::FabricIndex fabricToRemove) const;
    void ClearFabricFromCredentials(chip::FabricIndex fabricToRemove) const;
    chip::Protocols::InteractionModel::Status ClearCredential(chip::FabricIndex modifier, NodeId sourceNodeId,
                                                              CredentialTypeEnum credentialType, uint16_t credentialIndex,
                                                              bool sendUserChangeEvent, bool & didClear);
    chip::Protocols::InteractionModel::Status ClearCredentials(chip::FabricIndex modifier, NodeId sourceNodeId);
    chip::Protocols::InteractionModel::Status ClearCredentials(chip::FabricIndex modifier, NodeId sourceNodeId,
                                                               CredentialTypeEnum credentialType);
    CHIP_ERROR FindUnoccupiedUserSlot(uint16_t & userIndex) const;
    CHIP_ERROR FindUnoccupiedUserSlot(uint16_t startIndex, uint16_t & userIndex) const;
    bool CredentialIndexValid(CredentialTypeEnum type, uint16_t credentialIndex, uint16_t & maxNumberOfCredentials) const;

    /// Distinguishes a delegate lookup failure (returned as CHIP_ERROR, with
    /// exists left false) from a nonexistent user (exists=false), unlike a
    /// plain bool read: schedule responses reserve kNotFound for absence.
    CHIP_ERROR UserExists(UserIndex userIndex, bool & exists) const;
    bool WeekDayIndexValid(ScheduleIndex weekDayIndex) const;
    bool YearDayIndexValid(ScheduleIndex yearDayIndex) const;
    bool HolidayIndexValid(ScheduleIndex holidayIndex) const;
    DlStatus ClearWeekDaySchedule(UserIndex userIndex, ScheduleIndex weekDayIndex) const;
    DlStatus ClearWeekDaySchedules(UserIndex userIndex) const;
    DlStatus ClearYearDaySchedule(UserIndex userIndex, ScheduleIndex yearDayIndex) const;
    DlStatus ClearYearDaySchedules(UserIndex userIndex) const;
    DlStatus ClearHolidaySchedule(ScheduleIndex holidayIndex) const;
    DlStatus ClearHolidaySchedules() const;
    chip::app::Clusters::DoorLock::DlStatus CredentialLengthWithinRange(CredentialTypeEnum type,
                                                                        const ByteSpan & credentialData) const;
    chip::app::Clusters::DoorLock::DlStatus AliroCredentialDataValid(CredentialTypeEnum type,
                                                                     const ByteSpan & credentialData) const;
    bool GetMaxNumberOfCredentials(CredentialTypeEnum credentialType, uint16_t & maxNumberOfCredentials) const;
    bool CredentialTypeSupported(CredentialTypeEnum type) const;
    bool CountOccupiedCredentials(CredentialTypeEnum credentialType, size_t & occupiedCount) const;
    chip::app::Clusters::DoorLock::LockDataTypeEnum CredentialTypeToLockDataType(CredentialTypeEnum credentialType) const;

    /// Each slot scan sets the out-index to 0 ("none") when nothing matching
    /// was found at or after startIndex, and reports a delegate lookup failure
    /// with an error so callers can distinguish it from the end of the table.
    CHIP_ERROR FindOccupiedCredentialSlot(CredentialTypeEnum credentialType, uint16_t startIndex, uint16_t & credentialIndex) const;
    CHIP_ERROR FindUnoccupiedCredentialSlot(CredentialTypeEnum credentialType, uint16_t startIndex,
                                            uint16_t & credentialIndex) const;
    CHIP_ERROR FindUserIndexByCredential(CredentialTypeEnum credentialType, uint16_t credentialIndex, uint16_t & userIndex) const;
    /// Looks up the user owning the given credential data. On return without an
    /// error, `matchFound` reports whether the credential data belongs to an
    /// occupied user and the user details are stored in the out parameters. A
    /// returned error marks a delegate lookup failure: unlike "no match" it must
    /// not count as a credential verification failure (e.g. towards
    /// WrongCodeEntryLimit).
    CHIP_ERROR FindUserIndexByCredential(CredentialTypeEnum credentialType, ByteSpan credentialData, uint16_t & userIndex,
                                         uint16_t & credentialIndex, UserInfo & userInfo, bool & matchFound) const;

    chip::Protocols::InteractionModel::ClusterStatusCode
    CreateUser(FabricIndex creatorFabricIdx, NodeId sourceNodeId, UserIndex userIndex,
               const DataModel::Nullable<CharSpan> & userName, const DataModel::Nullable<uint32_t> & userUniqueId,
               const DataModel::Nullable<UserStatusEnum> & userStatus, const DataModel::Nullable<UserTypeEnum> & userType,
               const DataModel::Nullable<CredentialRuleEnum> & credentialRule,
               const DataModel::Nullable<CredentialStruct> & credential = DataModel::Nullable<CredentialStruct>());
    chip::Protocols::InteractionModel::Status ModifyUser(FabricIndex modifierFabricIndex, NodeId sourceNodeId, UserIndex userIndex,
                                                         const DataModel::Nullable<CharSpan> & userName,
                                                         const DataModel::Nullable<uint32_t> & userUniqueId,
                                                         const DataModel::Nullable<UserStatusEnum> & userStatus,
                                                         const DataModel::Nullable<UserTypeEnum> & userType,
                                                         const DataModel::Nullable<CredentialRuleEnum> & credentialRule);
    chip::Protocols::InteractionModel::Status ClearUser(FabricIndex modifierFabricId, NodeId sourceNodeId, UserIndex userIndex,
                                                        bool sendUserChangeEvent);

    void ClearFabricFromUsers(FabricIndex fabricIndex) const;

    void SendRemoteLockUserChange(LockDataTypeEnum dataType, DataOperationTypeEnum operation, NodeId nodeId,
                                  FabricIndex fabricIndex, uint16_t userIndex, uint16_t dataIndex) const;

    /// Loads persistent attribute values from the attribute storage.
    void LoadPersistentAttributes(ServerClusterContext & context);

    /// Stores LockState into the attribute persistence storage.
    CHIP_ERROR StoreLockState() const;

    DlStatus CreateNewCredentialAndUser(FabricIndex creatorFabricIdx, NodeId sourceNodeId,
                                        const DataModel::Nullable<UserStatusEnum> & userStatus,
                                        const DataModel::Nullable<UserTypeEnum> & userType, const CredentialStruct & credential,
                                        const ByteSpan & credentialData, uint16_t & createdUserIndex);
    DlStatus CreateNewCredentialAndAddItToUser(FabricIndex modifierFabricIdx, uint16_t userIndex,
                                               const CredentialStruct & credential, const ByteSpan & credentialData);
    DlStatus AddCredentialToUser(FabricIndex modifierFabricIdx, uint16_t userIndex, const CredentialStruct & credential);
    DlStatus ModifyCredentialForUser(FabricIndex modifierFabricIdx, uint16_t userIndex, const CredentialStruct & credential);
    DlStatus CreateCredential(FabricIndex creatorFabricIdx, NodeId sourceNodeId, uint16_t credentialIndex,
                              CredentialTypeEnum credentialType, const CredentialInfo & existingCredential,
                              const ByteSpan & credentialData, const DataModel::Nullable<uint16_t> & userIndex,
                              const DataModel::Nullable<UserStatusEnum> & userStatus,
                              const DataModel::Nullable<UserTypeEnum> & userType, uint16_t & createdUserIndex);
    DlStatus ModifyProgrammingPIN(FabricIndex modifierFabricIndex, NodeId sourceNodeId, uint16_t credentialIndex,
                                  CredentialTypeEnum credentialType, const CredentialInfo & existingCredential,
                                  const ByteSpan & credentialData);
    DlStatus ModifyCredential(FabricIndex modifierFabricIndex, NodeId sourceNodeId, uint16_t credentialIndex,
                              CredentialTypeEnum credentialType, const CredentialInfo & existingCredential,
                              const ByteSpan & credentialData, uint16_t userIndex,
                              const DataModel::Nullable<UserStatusEnum> & userStatus,
                              const DataModel::Nullable<UserTypeEnum> & userType);

    // ---- Response encoding helpers ------------------------------------------------

    void SendSetCredentialResponse(CommandHandler * handler, const ConcreteCommandPath & path, DlStatus status, uint16_t userIndex,
                                   uint16_t nextCredentialIndex) const;
    void SendGetCredentialResponse(CommandHandler * handler, const ConcreteCommandPath & path, CredentialTypeEnum credentialType,
                                   const DataModel::Nullable<uint16_t> & nextCredentialIndex, uint16_t userIndexWithCredential,
                                   const CredentialInfo * credentialInfo, bool credentialExists) const;
    /// Shared implementation of LockDoor/UnlockDoor/UnlockWithTimeout/UnboltDoor:
    /// operating-mode gate, lockout window, credential checks, hardware actuation,
    /// LockOperation/LockOperationError events and auto-relock scheduling.
    std::optional<DataModel::ActionReturnStatus> HandleRemoteLockOperation(const DataModel::InvokeRequest & request,
                                                                           LockOperationTypeEnum opType,
                                                                           DelegateLockOpHandler handler,
                                                                           const Optional<chip::ByteSpan> & pinCode);
    void SendGetWeekDayScheduleResponse(CommandHandler * handler, const ConcreteCommandPath & path, uint8_t weekDayIndex,
                                        uint16_t userIndex, DlStatus status, chip::BitMask<DaysMaskMap> daysMask, uint8_t startHour,
                                        uint8_t startMinute, uint8_t endHour, uint8_t endMinute) const;
    void SendGetYearDayScheduleResponse(CommandHandler * handler, const ConcreteCommandPath & path, uint8_t yearDayIndex,
                                        uint16_t userIndex, DlStatus status, uint32_t localStartTime, uint32_t localEndTime) const;
    void SendGetHolidayScheduleResponse(CommandHandler * handler, const ConcreteCommandPath & path, uint8_t holidayIndex,
                                        DlStatus status, uint32_t localStartTime, uint32_t localEndTime,
                                        OperatingModeEnum operatingMode) const;

    /// Engages the wrong-code lockout window and emits the corresponding alarm.
    CHIP_ERROR EngageLockout();

    /// Schedules the auto-relock timer (timeout in seconds).
    void ScheduleAutoRelock(uint32_t timeoutSec);

    /// Auto-relock timer callback: relocks the door with an "auto" operation source.
    void OnAutoRelockTimerExpired();

    /// Emits any typed cluster event through the interaction model context.
    /// Nothing actionable can be done on failure: GenerateEvent already logs it.
    template <typename T>
    void SendEvent(const T & event) const
    {
        if (IsStarted())
        {
            mContext->interactionContext.eventsGenerator.GenerateEvent(event, mPath.mEndpointId);
        }
    }

    /// Emits a LockOperation or LockOperationError event.
    void SendLockOperationEvent(LockOperationTypeEnum opType, OperationSourceEnum opSource, OperationErrorEnum opErr,
                                const DataModel::Nullable<uint16_t> & userIndex, const Span<const CredentialStruct> & credentials,
                                const DataModel::Nullable<FabricIndex> & fabricIdx, const DataModel::Nullable<NodeId> & nodeId,
                                bool opSuccess);
};

} // namespace DoorLock
} // namespace Clusters
} // namespace app
} // namespace chip
