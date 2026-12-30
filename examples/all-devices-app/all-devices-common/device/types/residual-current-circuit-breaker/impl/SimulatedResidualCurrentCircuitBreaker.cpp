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
#include <device/types/residual-current-circuit-breaker/impl/SimulatedResidualCurrentCircuitBreaker.h>

#include <app/clusters/electrical-protection-alarm-server/ElectricalProtectionAlarmTestEventTriggerHandler.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip::app {

using namespace Clusters::ElectricalProtectionAlarm;

namespace {

// The event trigger carries the target endpoint in bits 32-47.
constexpr uint64_t kTriggerEndpointMask = 0x0000'FFFF'0000'0000;

// Nameplate values of a 230 V, 40 A, 30 mA type A two-pole breaker with a short trip delay.
constexpr int64_t kMaxContinuousCurrentMilliamps = 40'000;
constexpr int64_t kMaxVoltageMillivolts          = 250'000;
constexpr uint16_t kNumberOfPoles                = 2;
constexpr int64_t kCurrentSensitivityMilliamps   = 30;

ResidualCurrentCircuitBreaker::Config BreakerConfiguration()
{
    Structs::ResidualCurrentFaultRatingsStruct::Type rating;
    rating.currentSensitivity = MakeOptional(kCurrentSensitivityMilliamps);
    rating.tripMechanism      = MakeOptional(BitMask<CurrentTripMechanismBitmap>(CurrentTripMechanismBitmap::kMagnetic));
    rating.voltageDependent   = MakeOptional(false);
    rating.waveform           = MakeOptional(CurrentWaveformEnum::kA);
    rating.trippingCharacteristic =
        MakeOptional(BitMask<TrippingCharacteristicsBitmap>(TrippingCharacteristicsBitmap::kShortDelay));

    ResidualCurrentCircuitBreaker::Config config;
    config.electricalProtectionAlarm.mask                  = BitMask<AlarmBitmap>(AlarmBitmap::kResidualCurrentFault);
    config.electricalProtectionAlarm.residualCurrentRating = DataModel::MakeNullable(rating);
    return config;
}

} // namespace

SimulatedResidualCurrentCircuitBreaker::SimulatedResidualCurrentCircuitBreaker(const Context & context) :
    ResidualCurrentCircuitBreaker(
        ResidualCurrentCircuitBreaker::Context{
            .fabricTable        = context.fabricTable,
            .deviceInfoProvider = context.deviceInfoProvider,
            .circuitNodeStorage = *this,
        },
        ResidualCurrentCircuitBreaker::Delegates{ .powerTopology = *this }, BreakerConfiguration()),
    mContext(context)
{}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::RegisterOptionalClusters(EndpointId endpoint,
                                                                            CodeDrivenDataModelProvider & provider)
{
    mIdentifyCluster.Create(
        Clusters::IdentifyCluster::Config(endpoint, mContext.timerDelegate).WithDelegate(&mContext.identifyDelegate));
    ReturnErrorOnFailure(provider.AddCluster(mIdentifyCluster.Registration()));

    mOnOffCluster.Create(endpoint,
                         Clusters::OnOffCluster::Context{
                             .timerDelegate = mContext.timerDelegate,
                             .featureMap    = BitMask<Clusters::OnOff::Feature>(Clusters::OnOff::Feature::kOffOnly),
                             .defaults      = { .onOff = true },
                         });
    mOnOffCluster.Cluster().AddDelegate(this);
    ReturnErrorOnFailure(provider.AddCluster(mOnOffCluster.Registration()));

    mElectricalDistributionCluster.Create(
        endpoint,
        ElectricalDistributionClusterT::StartupConfiguration{
            .maxContinuousCurrent = DataModel::MakeNullable(kMaxContinuousCurrentMilliamps),
            .maxVoltage           = DataModel::MakeNullable(kMaxVoltageMillivolts),
            .numberOfPoles        = DataModel::MakeNullable(kNumberOfPoles),
            .endOfLife            = DataModel::MakeNullable(Clusters::ElectricalDistribution::EndOfLifeEnum::kNone),
            .serviceEntranceRated = DataModel::MakeNullable(false),
        });
    ReturnErrorOnFailure(provider.AddCluster(mElectricalDistributionCluster.Registration()));

    return mContext.testEventTriggerDelegate.AddHandler(this);
}

void SimulatedResidualCurrentCircuitBreaker::UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider)
{
    mContext.testEventTriggerDelegate.RemoveHandler(this);

    if (mElectricalDistributionCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mElectricalDistributionCluster.Cluster()));
        mElectricalDistributionCluster.Destroy();
    }
    if (mOnOffCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mOnOffCluster.Cluster()));
        mOnOffCluster.Cluster().RemoveDelegate(this);
        mOnOffCluster.Destroy();
    }
    if (mIdentifyCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mIdentifyCluster.Cluster()));
        mIdentifyCluster.Destroy();
    }
}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::ActivateFault()
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(ElectricalProtectionAlarmCluster().ActivateAlarms(AlarmBitmap::kResidualCurrentFault));
    return mOnOffCluster.Cluster().SetOnOff(false);
}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::DeactivateFault()
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    return ElectricalProtectionAlarmCluster().DeactivateAlarms(AlarmBitmap::kResidualCurrentFault);
}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::Reset()
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(ElectricalProtectionAlarmCluster().ClearAllAlarms());
    return mOnOffCluster.Cluster().SetOnOff(true);
}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::HandleEventTrigger(uint64_t eventTrigger)
{
    // Endpoint 0 means the trigger is not addressed to a specific endpoint.
    const EndpointId triggerEndpoint = static_cast<EndpointId>((eventTrigger & kTriggerEndpointMask) >> 32);
    VerifyOrReturnError(triggerEndpoint == 0 || triggerEndpoint == GetEndpointId(), CHIP_ERROR_INVALID_ARGUMENT);

    switch (static_cast<ElectricalProtectionAlarmTrigger>(clearEndpointInEventTrigger(eventTrigger)))
    {
    case ElectricalProtectionAlarmTrigger::kSetResidualCurrentFault:
        return ActivateFault();
    case ElectricalProtectionAlarmTrigger::kClearResidualCurrentFault:
        return DeactivateFault();
    case ElectricalProtectionAlarmTrigger::kClearAll:
        return Reset();
    default:
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::GetAvailableEndpointAtIndex(size_t index, EndpointId & endpointId)
{
    return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
}

CHIP_ERROR SimulatedResidualCurrentCircuitBreaker::GetActiveEndpointAtIndex(size_t index, EndpointId & endpointId)
{
    return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
}

void SimulatedResidualCurrentCircuitBreaker::OnOffStartup(bool on)
{
    ChipLogProgress(AppServer, "ResidualCurrentCircuitBreaker: breaker starts %s", on ? "closed" : "open");
}

void SimulatedResidualCurrentCircuitBreaker::OnOnOffChanged(bool on)
{
    ChipLogProgress(AppServer, "ResidualCurrentCircuitBreaker: breaker %s", on ? "closed" : "open");
}

} // namespace chip::app
