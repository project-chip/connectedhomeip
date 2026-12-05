/*
 *
 *    Copyright (c) 2025-2026 Project CHIP Authors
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

#include "ClosureControlCluster.h"

#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/ClosureControl/Attributes.h>
#include <clusters/ClosureControl/Commands.h>
#include <clusters/ClosureControl/Metadata.h>
#include <lib/support/logging/CHIPLogging.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ClosureControl;
using namespace chip::app::Clusters::ClosureControl::Attributes;
using chip::Protocols::InteractionModel::Status;

namespace chip {
namespace app {
namespace Clusters {
namespace ClosureControl {

ClosureControlCluster::ClosureControlCluster(const Config & config) :
    DefaultServerCluster({ config.mEndpointId, ClosureControl::Id }), mDelegate(config.mDelegate),
    mTimerDelegate(config.mTimerDelegate), mFeatureMap(config.mFeatureMap), mOptionalAttributes(config.mOptionalAttributes),
    mCountdownTime(config.mInitialCountdownTime), mLatchControlModes(config.mLatchControlModes)
{
    // CountdownTime quieter reporting: changes to/from zero and increments are reportable.
    mCountdownTime.policy()
        .Set(QuieterReportingPolicyEnum::kMarkDirtyOnChangeToFromZero)
        .Set(QuieterReportingPolicyEnum::kMarkDirtyOnIncrement);

    // Positioning or MotionLatching must be enabled.
    VerifyOrDieWithMsg(mFeatureMap.Has(Feature::kPositioning) || mFeatureMap.Has(Feature::kMotionLatching), AppServer,
                       "Validation failed: Neither Positioning nor MotionLatching is enabled.");

    // If Speed is enabled, Positioning shall be enabled and Instantaneous shall be disabled.
    if (mFeatureMap.Has(Feature::kSpeed))
    {
        VerifyOrDieWithMsg(mFeatureMap.Has(Feature::kPositioning) && !mFeatureMap.Has(Feature::kInstantaneous), AppServer,
                           "Validation failed: Speed requires Positioning enabled and Instantaneous disabled.");
    }

    // Ventilation, Pedestrian or Calibration require Positioning.
    if (mFeatureMap.Has(Feature::kVentilation) || mFeatureMap.Has(Feature::kPedestrian) || mFeatureMap.Has(Feature::kCalibration))
    {
        VerifyOrDieWithMsg(mFeatureMap.Has(Feature::kPositioning), AppServer,
                           "Validation failed: Ventilation, Pedestrian, or Calibration requires Positioning enabled.");
    }

    if (mOptionalAttributes.IsSet(Attributes::CountdownTime::Id))
    {
        VerifyOrDieWithMsg(mFeatureMap.Has(Feature::kPositioning) && !mFeatureMap.Has(Feature::kInstantaneous), AppServer,
                           "Validation failed: CountdownTime requires Positioning enabled and Instantaneous disabled.");
    }

    VerifyOrDieWithMsg(SetMainState(config.mInitialMainState) == CHIP_NO_ERROR, AppServer, "Failed to set main state");
    VerifyOrDieWithMsg(SetOverallCurrentState(config.mInitialOverallCurrentState) == CHIP_NO_ERROR, AppServer,
                       "Failed to set overall current state");
}

ClosureControlCluster::~ClosureControlCluster() {}

CHIP_ERROR ClosureControlCluster::Attributes(const ConcreteClusterPath & path,
                                             ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    using OptionalEntry                = AttributeListBuilder::OptionalAttributeEntry;
    OptionalEntry optionalAttributes[] = {
        { mOptionalAttributes.IsSet(Attributes::CountdownTime::Id), Attributes::CountdownTime::kMetadataEntry },
        { mFeatureMap.Has(Feature::kMotionLatching), Attributes::LatchControlModes::kMetadataEntry },
    };

    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(ClosureControl::Attributes::kMandatoryMetadata), Span(optionalAttributes));
}

CHIP_ERROR ClosureControlCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                                   ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    static constexpr DataModel::AcceptedCommandEntry kMandatoryCommands[] = {
        ClosureControl::Commands::MoveTo::kMetadataEntry,
    };

    static constexpr DataModel::AcceptedCommandEntry kStopCommand[] = {
        ClosureControl::Commands::Stop::kMetadataEntry,
    };

    static constexpr DataModel::AcceptedCommandEntry kCalibrateCommand[] = {
        ClosureControl::Commands::Calibrate::kMetadataEntry,
    };

    static constexpr DataModel::AcceptedCommandEntry kGroupedMoveToCommand[] = {
        ClosureControl::Commands::GroupedMoveTo::kMetadataEntry,
    };

    if (!mFeatureMap.Has(Feature::kInstantaneous))
    {
        ReturnErrorOnFailure(builder.ReferenceExisting(kStopCommand));
    }

    ReturnErrorOnFailure(builder.ReferenceExisting(kMandatoryCommands));

    if (mFeatureMap.Has(Feature::kCalibration))
    {
        ReturnErrorOnFailure(builder.ReferenceExisting(kCalibrateCommand));
    }

    if (!mFeatureMap.Has(Feature::kAccess))
    {
        ReturnErrorOnFailure(builder.ReferenceExisting(kGroupedMoveToCommand));
    }

    return CHIP_NO_ERROR;
}

DataModel::ActionReturnStatus ClosureControlCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                   AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case ClusterRevision::Id:
        return encoder.Encode(ClosureControl::kRevision);
    case FeatureMap::Id:
        return encoder.Encode(GetFeatureMap());
    case MainState::Id:
        return encoder.Encode(GetMainState());
    case CountdownTime::Id:
        return encoder.Encode(GetCountdownTime());
    case CurrentErrorList::Id:
        return encoder.EncodeList(
            [this](const auto & subEncoder) -> CHIP_ERROR { return ReadCurrentErrorListAttribute(subEncoder); });
    case OverallCurrentState::Id:
        return encoder.Encode(GetOverallCurrentState());
    case OverallTargetState::Id:
        return encoder.Encode(GetOverallTargetState());
    case LatchControlModes::Id:
        return encoder.Encode(GetLatchControlModes());
    default:
        return Status::UnsupportedAttribute;
    }
}

std::optional<DataModel::ActionReturnStatus> ClosureControlCluster::InvokeCommand(const DataModel::InvokeRequest & request,
                                                                                  chip::TLV::TLVReader & input_arguments,
                                                                                  CommandHandler * handler)
{
    VerifyOrReturnValue(handler != nullptr, Status::Failure);

    switch (request.path.mCommandId)
    {
    case Commands::Stop::Id:
        return HandleStop();
    case Commands::MoveTo::Id: {
        Commands::MoveTo::DecodableType commandData;
        ReturnErrorOnFailure(commandData.Decode(input_arguments));
        return HandleMoveTo(commandData.position, commandData.latch, commandData.speed);
    }
    case Commands::Calibrate::Id:
        return HandleCalibrate();
    case Commands::GroupedMoveTo::Id: {
        Commands::GroupedMoveTo::DecodableType commandData;
        ReturnErrorOnFailure(commandData.Decode(input_arguments));
        return HandleMoveTo(commandData.position, commandData.latch, commandData.speed);
    }
    default:
        return Status::UnsupportedCommand;
    }
}

bool ClosureControlCluster::IsSupportedMainState(MainStateEnum mainState) const
{
    switch (mainState)
    {
    case MainStateEnum::kStopped:
    case MainStateEnum::kMoving:
    case MainStateEnum::kWaitingForMotion:
    case MainStateEnum::kError:
    case MainStateEnum::kSetupRequired:
        // Mandatory states are always supported
        return true;
    case MainStateEnum::kCalibrating:
        return mFeatureMap.Has(Feature::kCalibration);
    case MainStateEnum::kProtected:
        return mFeatureMap.Has(Feature::kProtection);
    case MainStateEnum::kDisengaged:
        return mFeatureMap.Has(Feature::kManuallyOperable);
    default:
        return false;
    }
}

bool ClosureControlCluster::IsSupportedOverallCurrentStatePositioning(CurrentPositionEnum positioning) const
{
    switch (positioning)
    {
    case CurrentPositionEnum::kFullyClosed:
    case CurrentPositionEnum::kFullyOpened:
    case CurrentPositionEnum::kPartiallyOpened:
    case CurrentPositionEnum::kOpenedAtSignature:
        // Mandatory positions are always supported
        return true;
    case CurrentPositionEnum::kOpenedForPedestrian:
        return mFeatureMap.Has(Feature::kPedestrian);
    case CurrentPositionEnum::kOpenedForVentilation:
        return mFeatureMap.Has(Feature::kVentilation);
    default:
        return false;
    }
}

bool ClosureControlCluster::IsSupportedOverallTargetStatePositioning(TargetPositionEnum positioning) const
{
    switch (positioning)
    {
    case TargetPositionEnum::kMoveToFullyClosed:
    case TargetPositionEnum::kMoveToFullyOpen:
    case TargetPositionEnum::kMoveToSignaturePosition:
        // Mandatory positions are always supported
        return true;
    case TargetPositionEnum::kMoveToPedestrianPosition:
        return mFeatureMap.Has(Feature::kPedestrian);
    case TargetPositionEnum::kMoveToVentilationPosition:
        return mFeatureMap.Has(Feature::kVentilation);
    default:
        return false;
    }
}

CHIP_ERROR ClosureControlCluster::SetCountdownTime(const DataModel::Nullable<ElapsedS> & countdownTime, bool fromDelegate)
{
    assertChipStackLockedByCurrentThread();

    VerifyOrReturnError(mFeatureMap.Has(Feature::kPositioning) && !mFeatureMap.Has(Feature::kInstantaneous),
                        CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);

    VerifyOrReturnError(mDelegate.OnCountdownTimeChanged(countdownTime), CHIP_ERROR_INCORRECT_STATE);

    // When fromDelegate=true (delegate updates), we rely on the QuieterReportingAttribute policies
    // to determine if reporting is needed (increment, change to/from zero, null changes).
    // When fromDelegate=false (MainState change), we force reporting since the tracked operation changed.
    auto now       = mTimerDelegate.GetCurrentMonotonicTimestamp();
    auto predicate = [fromDelegate](const decltype(mCountdownTime)::SufficientChangePredicateCandidate &) -> bool {
        // Force reporting when the tracked operation changes due to MainState change
        return !fromDelegate;
    };

    auto previousValue = mCountdownTime.value();
    auto markDirty     = (mCountdownTime.SetValue(countdownTime, now, predicate) == AttributeDirtyState::kMustReport);

    // The reporting decision is made only after evaluation. This means there is a difference between
    // one call to 'SetCountdownTime(x)' and repeated calls to 'SetCountdownTime(x)'
    // (as repeated calls may eventually report).
    //
    // Here we report only if reportable or value actually changed.
    if (markDirty || (previousValue != countdownTime))
    {
        NotifyAttributeChanged(Attributes::CountdownTime::Id,
                               markDirty ? DataModel::AttributeChangeType::kReportable : DataModel::AttributeChangeType::kQuiet);
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::SetMainState(MainStateEnum mainState)
{
    assertChipStackLockedByCurrentThread();

    VerifyOrReturnError(IsSupportedMainState(mainState), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
    VerifyOrReturnError(mainState != mMainState, CHIP_NO_ERROR);

    // EngageStateChanged event SHALL be generated when the MainStateEnum attribute changes state to and from disengaged state
    if (mMainState == MainStateEnum::kDisengaged)
    {
        ReturnErrorOnFailure(GenerateEngageStateChangedEvent(true));
    }

    if (mainState == MainStateEnum::kDisengaged)
    {
        ReturnErrorOnFailure(GenerateEngageStateChangedEvent(false));
    }

    VerifyOrReturnError(mDelegate.OnMainStateChanged(mainState), CHIP_ERROR_INCORRECT_STATE);
    SetAttributeValue(mMainState, mainState, Attributes::MainState::Id);

    if (!mFeatureMap.Has(Feature::kInstantaneous))
    {
        switch (mainState)
        {
        case MainStateEnum::kCalibrating:
            return SetCountdownTimeFromCluster(mDelegate.GetCalibrationCountdownTime());
        case MainStateEnum::kMoving:
            return SetCountdownTimeFromCluster(mDelegate.GetMovingCountdownTime());
        case MainStateEnum::kWaitingForMotion:
            return SetCountdownTimeFromCluster(mDelegate.GetWaitingForMotionCountdownTime());
        default:
            // Reset the countdown time to 0 when the main state is not in motion or calibration.
            return SetCountdownTimeFromCluster(DataModel::Nullable<ElapsedS>(0));
        }
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR
ClosureControlCluster::SetOverallCurrentState(const DataModel::Nullable<GenericOverallCurrentState> & overallCurrentState)
{
    assertChipStackLockedByCurrentThread();

    VerifyOrReturnError(mOverallCurrentState != overallCurrentState, CHIP_NO_ERROR);

    if (!overallCurrentState.IsNull())
    {
        const GenericOverallCurrentState & incomingOverallCurrentState = overallCurrentState.Value();

        // Validate the incoming Positioning value and FeatureMap conformance.
        if (incomingOverallCurrentState.position.HasValue())
        {
            // If the positioning member is present in the incoming OverallCurrentState, we need to check if the Positioning
            // feature is supported by the closure. If the Positioning feature is not supported, return an error.
            VerifyOrReturnError(mFeatureMap.Has(Feature::kPositioning), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);

            if (!incomingOverallCurrentState.position.Value().IsNull())
            {
                VerifyOrReturnError(EnsureKnownEnumValue(incomingOverallCurrentState.position.Value().Value()) !=
                                        CurrentPositionEnum::kUnknownEnumValue,
                                    CHIP_ERROR_INVALID_ARGUMENT);
                VerifyOrReturnError(IsSupportedOverallCurrentStatePositioning(incomingOverallCurrentState.position.Value().Value()),
                                    CHIP_ERROR_INVALID_ARGUMENT);
            }
        }

        // Validate the incoming Latch FeatureMap conformance.
        if (incomingOverallCurrentState.latch.HasValue())
        {
            // If the latch member is present in the incoming OverallCurrentState, we need to check if the MotionLatching
            // feature is supported by the closure. If the MotionLatching feature is not supported, return an error.
            VerifyOrReturnError(mFeatureMap.Has(Feature::kMotionLatching), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
        }

        // Validate the incoming Speed value and FeatureMap conformance.
        if (incomingOverallCurrentState.speed.HasValue())
        {
            // If the speed member is present in the incoming OverallCurrentState, we need to check if the Speed feature is
            // supported by the closure. If the Speed feature is not supported, return an error.
            VerifyOrReturnError(mFeatureMap.Has(Feature::kSpeed), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);

            VerifyOrReturnError(EnsureKnownEnumValue(incomingOverallCurrentState.speed.Value()) !=
                                    Globals::ThreeLevelAutoEnum::kUnknownEnumValue,
                                CHIP_ERROR_INVALID_ARGUMENT);
        }

        // SecureState can only be true if the closure meets the required conditions for a secure state, preventing unauthorized or
        // undetectable access.
        if (!incomingOverallCurrentState.secureState.IsNull() && incomingOverallCurrentState.secureState.Value())
        {
            // secure state requires the closure to meet all of the following conditions based on feature support:
            // If the Positioning feature is supported, then the Position field of OverallCurrentState is FullyClosed.
            // If the MotionLatching feature is supported, then the Latch field of OverallCurrentState is True.

            if (mFeatureMap.Has(Feature::kPositioning))
            {
                VerifyOrReturnError(incomingOverallCurrentState.position.HasValue() &&
                                        !incomingOverallCurrentState.position.Value().IsNull(),
                                    CHIP_ERROR_INVALID_ARGUMENT);
                VerifyOrReturnError(incomingOverallCurrentState.position.Value().Value() == CurrentPositionEnum::kFullyClosed,
                                    CHIP_ERROR_INVALID_ARGUMENT);
            }

            if (mFeatureMap.Has(Feature::kMotionLatching))
            {
                VerifyOrReturnError(incomingOverallCurrentState.latch.HasValue() &&
                                        !incomingOverallCurrentState.latch.Value().IsNull(),
                                    CHIP_ERROR_INVALID_ARGUMENT);
                VerifyOrReturnError(incomingOverallCurrentState.latch.Value().Value() == true, CHIP_ERROR_INVALID_ARGUMENT);
            }
        }

        // SecureStateChanged event SHALL be generated when the SecureState field in the OverallCurrentState attribute changes
        if (!incomingOverallCurrentState.secureState.IsNull())
        {
            if (mOverallCurrentState.IsNull() || mOverallCurrentState.Value().secureState.IsNull())
            {
                // As secureState field is not set in present current state and incoming current state has value, we generate the
                // event
                ReturnErrorOnFailure(GenerateSecureStateChangedEvent(incomingOverallCurrentState.secureState.Value()));
            }
            else
            {
                // If the secureState field is set in both present and incoming current state, we generate the event only if the
                // value has changed.
                if (mOverallCurrentState.Value().secureState.Value() != incomingOverallCurrentState.secureState.Value())
                {
                    ReturnErrorOnFailure(GenerateSecureStateChangedEvent(incomingOverallCurrentState.secureState.Value()));
                }
            }
        }
    }

    VerifyOrReturnError(mDelegate.OnOverallCurrentStateChanged(overallCurrentState), CHIP_ERROR_INCORRECT_STATE);
    SetAttributeValue(mOverallCurrentState, overallCurrentState, Attributes::OverallCurrentState::Id);
    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::SetOverallTargetState(const DataModel::Nullable<GenericOverallTargetState> & overallTarget)
{
    assertChipStackLockedByCurrentThread();

    VerifyOrReturnError(mOverallTargetState != overallTarget, CHIP_NO_ERROR);

    if (!overallTarget.IsNull())
    {
        const GenericOverallTargetState & incomingOverallTargetState = overallTarget.Value();

        // Validate the incoming Position value and FeatureMap conformance.
        if (incomingOverallTargetState.position.HasValue())
        {
            // If the position member is present in the incoming OverallTargetState, we need to check if the Position
            // feature is supported by the closure. If the Position feature is not supported, return an error.
            VerifyOrReturnError(mFeatureMap.Has(Feature::kPositioning), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);

            if (!incomingOverallTargetState.position.Value().IsNull())
            {
                VerifyOrReturnError(EnsureKnownEnumValue(incomingOverallTargetState.position.Value().Value()) !=
                                        TargetPositionEnum::kUnknownEnumValue,
                                    CHIP_ERROR_INVALID_ARGUMENT);
                VerifyOrReturnError(IsSupportedOverallTargetStatePositioning(incomingOverallTargetState.position.Value().Value()),
                                    CHIP_ERROR_INVALID_ARGUMENT);
            }
        }

        // Validate the incoming Latch FeatureMap conformance.
        if (incomingOverallTargetState.latch.HasValue())
        {
            // If the latch member is present in the incoming OverallTargetState, we need to check if the MotionLatching
            // feature is supported by the closure. If the MotionLatching feature is not supported, return an error.
            VerifyOrReturnError(mFeatureMap.Has(Feature::kMotionLatching), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
        }

        // Validate the incoming Speed value and FeatureMap conformance.
        if (incomingOverallTargetState.speed.HasValue())
        {
            // If the speed member is present in the incoming OverallTargetState, we need to check if the Speed feature is
            // supported by the closure. If the Speed feature is not supported, return an error.
            VerifyOrReturnError(mFeatureMap.Has(Feature::kSpeed), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);

            VerifyOrReturnError(EnsureKnownEnumValue(incomingOverallTargetState.speed.Value()) !=
                                    Globals::ThreeLevelAutoEnum::kUnknownEnumValue,
                                CHIP_ERROR_INVALID_ARGUMENT);
        }
    }

    VerifyOrReturnError(mDelegate.OnOverallTargetStateChanged(overallTarget), CHIP_ERROR_INCORRECT_STATE);
    SetAttributeValue(mOverallTargetState, overallTarget, Attributes::OverallTargetState::Id);

    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::AddErrorToCurrentErrorList(ClosureErrorEnum error)
{
    assertChipStackLockedByCurrentThread();

    VerifyOrReturnError(EnsureKnownEnumValue(error) != ClosureErrorEnum::kUnknownEnumValue, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(mCurrentErrorCount < kCurrentErrorListMaxSize, CHIP_ERROR_PROVIDER_LIST_EXHAUSTED,
                        ChipLogError(AppServer, "Error list is full"));
    // Check for duplicates
    for (size_t i = 0; i < mCurrentErrorCount; ++i)
    {
        VerifyOrReturnError(mCurrentErrorList[i] != error, CHIP_ERROR_DUPLICATE_MESSAGE_RECEIVED,
                            ChipLogError(AppServer, "Error already exists in the list"));
    }
    VerifyOrReturnError(
        mDelegate.OnCurrentErrorListChanged(DataModel::List<const ClosureErrorEnum>(mCurrentErrorList, mCurrentErrorCount)),
        CHIP_ERROR_INCORRECT_STATE);
    mCurrentErrorList[mCurrentErrorCount++] = error;
    DataModel::List<const ClosureErrorEnum> currentErrorList(mCurrentErrorList, mCurrentErrorCount);
    NotifyAttributeChanged(Attributes::CurrentErrorList::Id);
    return GenerateOperationalErrorEvent(currentErrorList);
}

void ClosureControlCluster::ClearCurrentErrorList()
{
    assertChipStackLockedByCurrentThread();
    VerifyOrReturn(
        mDelegate.OnCurrentErrorListChanged(DataModel::List<const ClosureErrorEnum>(mCurrentErrorList, mCurrentErrorCount)));
    // Clearing the error list array by setting all elements to kUnknownEnumValue
    for (size_t i = 0; i < mCurrentErrorCount; ++i)
    {
        mCurrentErrorList[i] = ClosureErrorEnum::kUnknownEnumValue;
    }
    // Reset the current error count to 0
    SetAttributeValue(mCurrentErrorCount, size_t(0), Attributes::CurrentErrorList::Id);
}

CHIP_ERROR ClosureControlCluster::GetCurrentErrorList(Span<ClosureErrorEnum> & outputSpan)
{
    assertChipStackLockedByCurrentThread();

    VerifyOrReturnError(outputSpan.size() == kCurrentErrorListMaxSize, CHIP_ERROR_BUFFER_TOO_SMALL,
                        ChipLogError(AppServer, "Output buffer size is not equal to kCurrentErrorListMaxSize"));
    for (size_t i = 0; i < mCurrentErrorCount; ++i)
    {
        outputSpan[i] = mCurrentErrorList[i];
    }
    outputSpan.reduce_size(mCurrentErrorCount);
    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::ReadCurrentErrorListAttribute(const AttributeValueEncoder::ListEncodeHelper & encoder)
{
    assertChipStackLockedByCurrentThread();

    for (size_t i = 0; i < mCurrentErrorCount; i++)
    {
        ClosureErrorEnum error = mCurrentErrorList[i];
        // Encode the error
        ReturnErrorOnFailure(encoder.Encode(error));
    }
    return CHIP_NO_ERROR;
}

Protocols::InteractionModel::Status ClosureControlCluster::HandleStop()
{

    // Stop command can only be supported if closure doesnt support instantaneous features
    VerifyOrReturnError(!mFeatureMap.Has(Feature::kInstantaneous), Status::UnsupportedCommand);

    MainStateEnum state = GetMainState();

    // Stop action is supported only if the closure is in one of the following states Moving, WaitingForMotion or Calibrating.
    // A status code of SUCCESS SHALL always be returned, regardless if it is in above states or not.
    if ((state == MainStateEnum::kCalibrating) || (state == MainStateEnum::kMoving) || (state == MainStateEnum::kWaitingForMotion))
    {
        // Set the MainState to 'Stopped' only if the delegate call to HandleStopCommand is successful.
        Status status = mDelegate.HandleStopCommand();
        VerifyOrReturnValue(status == Status::Success, status);

        VerifyOrReturnError(SetMainState(MainStateEnum::kStopped) == CHIP_NO_ERROR, Status::Failure,
                            ChipLogError(AppServer, "Stop Command: Failed to set MainState to Stopped"));
    }

    return Status::Success;
}

bool ClosureControlCluster::TargetPositionMatchesCurrent(TargetPositionEnum target, CurrentPositionEnum current)
{
    switch (target)
    {
    case TargetPositionEnum::kMoveToFullyClosed:
        return current == CurrentPositionEnum::kFullyClosed;
    case TargetPositionEnum::kMoveToFullyOpen:
        return current == CurrentPositionEnum::kFullyOpened;
    case TargetPositionEnum::kMoveToPedestrianPosition:
        return current == CurrentPositionEnum::kOpenedForPedestrian;
    case TargetPositionEnum::kMoveToVentilationPosition:
        return current == CurrentPositionEnum::kOpenedForVentilation;
    case TargetPositionEnum::kMoveToSignaturePosition:
        return current == CurrentPositionEnum::kOpenedAtSignature;
    default:
        return false;
    }
}

bool ClosureControlCluster::MoveToFieldsMatchCurrentState(const Optional<TargetPositionEnum> & position,
                                                          const Optional<bool> & latch,
                                                          const Optional<Globals::ThreeLevelAutoEnum> & speed,
                                                          const GenericOverallCurrentState & currentState)
{
    if (position.HasValue())
    {
        VerifyOrReturnValue(currentState.position.HasValue() && !currentState.position.Value().IsNull(), false);
        VerifyOrReturnValue(TargetPositionMatchesCurrent(position.Value(), currentState.position.Value().Value()), false);
    }

    if (latch.HasValue())
    {
        VerifyOrReturnValue(currentState.latch.HasValue() && !currentState.latch.Value().IsNull(), false);
        VerifyOrReturnValue(latch.Value() == currentState.latch.Value().Value(), false);
    }

    if (speed.HasValue())
    {
        VerifyOrReturnValue(currentState.speed.HasValue(), false);
        VerifyOrReturnValue(speed.Value() == currentState.speed.Value(), false);
    }

    return true;
}

Protocols::InteractionModel::Status ClosureControlCluster::HandleMoveTo(Optional<TargetPositionEnum> position, Optional<bool> latch,
                                                                        Optional<Globals::ThreeLevelAutoEnum> speed)
{

    VerifyOrReturnError(position.HasValue() || latch.HasValue() || speed.HasValue(), Status::InvalidCommand);

    DataModel::Nullable<GenericOverallCurrentState> overallCurrentState = GetOverallCurrentState();
    VerifyOrReturnError(!overallCurrentState.IsNull(), Status::InvalidInState,
                        ChipLogError(AppServer, "OverallCurrentState is null on endpoint : %d", GetEndpointId()));
    DataModel::Nullable<GenericOverallTargetState> overallTargetState = GetOverallTargetState();

    if (overallTargetState.IsNull())
    {
        // If overallTargetState is null, we need to initialize to default value.
        // This is to ensure that we can set the position, latch, and speed values in the overallTargetState.
        overallTargetState.SetNonNull(GenericOverallTargetState{});
    }

    // Optional fields that will be applied after feature / constraint checks. Only these are compared for the
    // already-at-target rule, so omitted or feature-unsupported fields do not force a motion.
    Optional<TargetPositionEnum> appliedPosition       = NullOptional;
    Optional<bool> appliedLatch                        = NullOptional;
    Optional<Globals::ThreeLevelAutoEnum> appliedSpeed = NullOptional;

    if (position.HasValue() && mFeatureMap.Has(Feature::kPositioning))
    {
        VerifyOrReturnError(position.Value() != TargetPositionEnum::kUnknownEnumValue, Status::ConstraintError);
        // Feature-gated target positions (Pedestrian / Ventilation) must be rejected before commanding motion.
        VerifyOrReturnError(IsSupportedOverallTargetStatePositioning(position.Value()), Status::ConstraintError);

        appliedPosition = position;
        overallTargetState.Value().position.SetValue(DataModel::MakeNullable(position.Value()));
    }

    if (latch.HasValue() && mFeatureMap.Has(Feature::kMotionLatching))
    {
        // If latch value is true and the Remote Latching feature is not supported, or
        // if latch value is false and the Remote Unlatching feature is not supported, return InvalidInState.
        if ((latch.Value() && !mLatchControlModes.Has(LatchControlModesBitmap::kRemoteLatching)) ||
            (!latch.Value() && !mLatchControlModes.Has(LatchControlModesBitmap::kRemoteUnlatching)))
        {
            return Status::InvalidInState;
        }

        appliedLatch = latch;
        overallTargetState.Value().latch.SetValue(DataModel::MakeNullable(latch.Value()));
    }

    if (speed.HasValue() && mFeatureMap.Has(Feature::kSpeed))
    {
        VerifyOrReturnError(speed.Value() != Globals::ThreeLevelAutoEnum::kUnknownEnumValue, Status::ConstraintError);

        appliedSpeed = speed;
        overallTargetState.Value().speed.SetValue(speed.Value());
    }

    MainStateEnum state = GetMainState();

    // If the MoveTo command is received in any state other than 'Moving', 'WaitingForMotion', or 'Stopped', an error code
    // INVALID_IN_STATE shall be returned.
    VerifyOrReturnError(state == MainStateEnum::kMoving || state == MainStateEnum::kWaitingForMotion ||
                            state == MainStateEnum::kStopped,
                        Status::InvalidInState);

    if (mFeatureMap.Has(Feature::kMotionLatching))
    {
        // If this command requests a position change while the Latch field of the OverallCurrentState is True (Latched), and the
        // Latch field of this command is not set to False (Unlatched), a status code of INVALID_IN_STATE SHALL be returned.
        if (appliedPosition.HasValue() && overallCurrentState.Value().latch.HasValue() &&
            !overallCurrentState.Value().latch.Value().IsNull() && overallCurrentState.Value().latch.Value().Value())
        {
            VerifyOrReturnError(appliedLatch.HasValue() && !appliedLatch.Value(), Status::InvalidInState,
                                ChipLogError(AppServer,
                                             "Latch is True in OverallCurrentState, but MoveTo command does not set latch to False "
                                             "when position change is requested on endpoint : %d",
                                             GetEndpointId()));
        }
    }

    // If all applied field values already match OverallCurrentState, set MainState to Stopped and take no further action.
    // Require at least one applied field so feature-unsupported-only commands are not treated as already-at-target.
    if ((appliedPosition.HasValue() || appliedLatch.HasValue() || appliedSpeed.HasValue()) &&
        MoveToFieldsMatchCurrentState(appliedPosition, appliedLatch, appliedSpeed, overallCurrentState.Value()))
    {
        // MainState Stopped means no motion is in progress, so an ongoing movement must be stopped through the delegate.
        if (state == MainStateEnum::kMoving || state == MainStateEnum::kWaitingForMotion)
        {
            Status stopStatus = mDelegate.HandleStopCommand();
            VerifyOrReturnValue(stopStatus == Status::Success, stopStatus);
        }

        VerifyOrReturnError(SetOverallTargetState(overallTargetState) == CHIP_NO_ERROR, Status::Failure);
        VerifyOrReturnError(SetMainState(MainStateEnum::kStopped) == CHIP_NO_ERROR, Status::Failure,
                            ChipLogError(AppServer, "MoveTo Command: Failed to set MainState to Stopped for already-at-target"));
        return Status::Success;
    }

    // Set MainState and OverallTargetState only if the delegate call to HandleMoveToCommand is successful
    Status status = mDelegate.HandleMoveToCommand(position, latch, speed);
    VerifyOrReturnValue(status == Status::Success, status);

    if (mDelegate.IsReadyToMove())
    {
        VerifyOrReturnError(SetMainState(MainStateEnum::kMoving) == CHIP_NO_ERROR, Status::Failure,
                            ChipLogError(AppServer, "MoveTo Command: Failed to set MainState to Moving"));
    }
    else
    {
        VerifyOrReturnError(SetMainState(MainStateEnum::kWaitingForMotion) == CHIP_NO_ERROR, Status::Failure,
                            ChipLogError(AppServer, "MoveTo Command: Failed to set MainState to kWaitingForMotion"));
    }

    VerifyOrReturnError(SetOverallTargetState(overallTargetState) == CHIP_NO_ERROR, Status::Failure);

    return Status::Success;
}

Protocols::InteractionModel::Status ClosureControlCluster::HandleCalibrate()
{
    VerifyOrReturnError(mFeatureMap.Has(Feature::kCalibration), Status::UnsupportedCommand);

    MainStateEnum state = GetMainState();

    // If Calibrate command is received when already in the Calibrating state,
    // the server SHALL respond with a status code of SUCCESS.
    VerifyOrReturnValue(state != MainStateEnum::kCalibrating, Status::Success);

    // If the Calibrate command is invoked in any state other than Stopped or SetupRequired,
    // the server SHALL respond with INVALID_IN_STATE and there SHALL be no other effect.
    // This check excludes the 'Calibrating' MainState as it is already validated above
    VerifyOrReturnError(state == MainStateEnum::kStopped || state == MainStateEnum::kSetupRequired, Status::InvalidInState);

    // Set the MainState to 'Calibrating' only if the delegate call to HandleCalibrateCommand is successful
    Status status = mDelegate.HandleCalibrateCommand();
    VerifyOrReturnValue(status == Status::Success, status);

    VerifyOrReturnError(SetMainState(MainStateEnum::kCalibrating) == CHIP_NO_ERROR, Status::Failure,
                        ChipLogError(AppServer, "Calibrate Command: Failed to set MainState to Calibrating"));

    return Status::Success;
}

CHIP_ERROR ClosureControlCluster::GenerateOperationalErrorEvent(const DataModel::List<const ClosureErrorEnum> & errorState)
{
    ReturnErrorOnFailure(SetMainState(MainStateEnum::kError));
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::OperationalError::Type event{ .errorState = errorState };
    mContext->interactionContext.eventsGenerator.GenerateEvent(event, GetEndpointId());

    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::GenerateMovementCompletedEvent()
{
    VerifyOrReturnError(!mFeatureMap.Has(Feature::kInstantaneous), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::MovementCompleted::Type event{};
    mContext->interactionContext.eventsGenerator.GenerateEvent(event, GetEndpointId());

    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::GenerateEngageStateChangedEvent(const bool engageValue)
{
    VerifyOrReturnError(mFeatureMap.Has(Feature::kManuallyOperable), CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::EngageStateChanged::Type event{ .engageValue = engageValue };
    mContext->interactionContext.eventsGenerator.GenerateEvent(event, GetEndpointId());

    return CHIP_NO_ERROR;
}

CHIP_ERROR ClosureControlCluster::GenerateSecureStateChangedEvent(const bool secureValue)
{
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    Events::SecureStateChanged::Type event{ .secureValue = secureValue };
    mContext->interactionContext.eventsGenerator.GenerateEvent(event, GetEndpointId());

    return CHIP_NO_ERROR;
}

} // namespace ClosureControl
} // namespace Clusters
} // namespace app
} // namespace chip
