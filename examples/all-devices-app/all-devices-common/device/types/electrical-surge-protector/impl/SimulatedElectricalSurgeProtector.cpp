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
#include <device/types/electrical-surge-protector/impl/SimulatedElectricalSurgeProtector.h>

#include <lib/support/logging/CHIPLogging.h>

namespace chip::app {

using namespace Clusters::ElectricalProtectionAlarm;

namespace {

// Electrical Protection Alarm test event trigger codes, as used by the TC-EPALM tests.
constexpr uint64_t kTriggerClearAll               = 0x00a3'0000'0000'0000;
constexpr uint64_t kTriggerSetOverVoltageFault    = 0x00a3'0000'0000'0003;
constexpr uint64_t kTriggerSetVoltageSurgeFault   = 0x00a3'0000'0000'0004;
constexpr uint64_t kTriggerClearOverVoltageFault  = 0x00a3'0000'0000'0013;
constexpr uint64_t kTriggerClearVoltageSurgeFault = 0x00a3'0000'0000'0014;

// The event trigger carries the target endpoint in bits 32-47.
constexpr uint64_t kTriggerEndpointMask = 0x0000'FFFF'0000'0000;

// Nameplate values of a 230 V, 16 A plug-in surge protector (IEC class III / type 3).
constexpr int64_t kMaxContinuousCurrentMilliamps      = 16'000;
constexpr int64_t kMaxVoltageMillivolts               = 250'000;
constexpr uint16_t kNumberOfPoles                     = 2;
constexpr int64_t kOverVoltageTripMillivolts          = 275'000;
constexpr int64_t kMaxContinuousOperatingMillivolts   = 255'000;
constexpr int64_t kMaxVoltageProtectionMillivolts     = 1'500'000;
constexpr int64_t kMaxTemporaryVoltageMillivolts      = 335'000;
constexpr int64_t kNominalDischargeCurrentMilliamps   = 3'000'000;
constexpr int64_t kMaximumDischargeCurrentMilliamps   = 6'000'000;
constexpr uint64_t kEnergyAbsorptionCapabilityJoules  = 1'200;
constexpr uint64_t kVaristorResponseTimeNanoseconds   = 25;

BitMask<AlarmBitmap> SupportedAlarms()
{
    return BitMask<AlarmBitmap>(AlarmBitmap::kOverVoltageFault, AlarmBitmap::kVoltageSurgeFault);
}

ElectricalProtectionAlarmCluster::StartupConfiguration ProtectionAlarmConfiguration()
{
    const BitMask<VoltageTripMechanismBitmap> varistor(VoltageTripMechanismBitmap::kMov);

    Structs::OverVoltageRatingsStruct::Type overVoltageRating;
    overVoltageRating.tripMechanism                 = MakeOptional(varistor);
    overVoltageRating.tripVoltage                   = MakeOptional(kOverVoltageTripMillivolts);
    overVoltageRating.maxContinuousOperatingVoltage = MakeOptional(kMaxContinuousOperatingMillivolts);
    overVoltageRating.responseTime                  = MakeOptional(kVaristorResponseTimeNanoseconds);

    Structs::SurgeProtectionRatingsStruct::Type surgeProtectionRating;
    surgeProtectionRating.tripMechanism   = MakeOptional(varistor);
    surgeProtectionRating.protectionClass = MakeOptional(BitMask<SurgeProtectionClassBitmap>(SurgeProtectionClassBitmap::kClassIII));
    surgeProtectionRating.protectionType  = MakeOptional(BitMask<SurgeProtectionTypeBitmap>(SurgeProtectionTypeBitmap::kType3));
    surgeProtectionRating.maxContinuousOperatingVoltage = MakeOptional(kMaxContinuousOperatingMillivolts);
    surgeProtectionRating.maxVoltageProtection          = MakeOptional(kMaxVoltageProtectionMillivolts);
    surgeProtectionRating.maxTemporaryVoltage           = MakeOptional(kMaxTemporaryVoltageMillivolts);
    surgeProtectionRating.nominalDischargeCurrent       = MakeOptional(kNominalDischargeCurrentMilliamps);
    surgeProtectionRating.maximumDischargeCurrent       = MakeOptional(kMaximumDischargeCurrentMilliamps);
    surgeProtectionRating.energyAbsorptionCapability    = MakeOptional(kEnergyAbsorptionCapabilityJoules);
    surgeProtectionRating.responseTime                  = MakeOptional(kVaristorResponseTimeNanoseconds);

    ElectricalProtectionAlarmCluster::StartupConfiguration config;
    config.featureMap            = BitMask<Feature>(Feature::kOverVoltage, Feature::kSurgeProtection);
    config.supported             = SupportedAlarms();
    config.mask                  = SupportedAlarms();
    config.overVoltageRating     = DataModel::MakeNullable(overVoltageRating);
    config.surgeProtectionRating = DataModel::MakeNullable(surgeProtectionRating);
    return config;
}

} // namespace

SimulatedElectricalSurgeProtector::SimulatedElectricalSurgeProtector(const Context & context) :
    ElectricalSurgeProtector(
        ElectricalSurgeProtector::Context{
            .fabricTable        = context.fabricTable,
            .deviceInfoProvider = context.deviceInfoProvider,
            .circuitNodeStorage = *this,
        },
        ElectricalSurgeProtector::Delegates{ .powerTopology = *this }, ElectricalSurgeProtector::Config{}),
    mContext(context)
{}

CHIP_ERROR SimulatedElectricalSurgeProtector::RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider)
{
    mIdentifyCluster.Create(Clusters::IdentifyCluster::Config(endpoint, mContext.timerDelegate).WithDelegate(&mContext.identifyDelegate));
    ReturnErrorOnFailure(provider.AddCluster(mIdentifyCluster.Registration()));

    mOnOffCluster.Create(endpoint,
                         Clusters::OnOffCluster::Context{
                             .timerDelegate = mContext.timerDelegate,
                             .featureMap    = BitMask<Clusters::OnOff::Feature>(Clusters::OnOff::Feature::kOffOnly),
                             .defaults      = { .onOff = true },
                         });
    mOnOffCluster.Cluster().AddDelegate(this);
    ReturnErrorOnFailure(provider.AddCluster(mOnOffCluster.Registration()));

    mElectricalDistributionCluster.Create(endpoint,
                                          ElectricalDistributionClusterT::StartupConfiguration{
                                              .maxContinuousCurrent = DataModel::MakeNullable(kMaxContinuousCurrentMilliamps),
                                              .maxVoltage           = DataModel::MakeNullable(kMaxVoltageMillivolts),
                                              .numberOfPoles        = DataModel::MakeNullable(kNumberOfPoles),
                                              .endOfLife =
                                                  DataModel::MakeNullable(Clusters::ElectricalDistribution::EndOfLifeEnum::kNone),
                                              .serviceEntranceRated = DataModel::MakeNullable(false),
                                          });
    ReturnErrorOnFailure(provider.AddCluster(mElectricalDistributionCluster.Registration()));

    mElectricalProtectionAlarmCluster.Create(endpoint, ProtectionAlarmConfiguration());
    ReturnErrorOnFailure(provider.AddCluster(mElectricalProtectionAlarmCluster.Registration()));

    return mContext.testEventTriggerDelegate.AddHandler(this);
}

void SimulatedElectricalSurgeProtector::UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider)
{
    mContext.testEventTriggerDelegate.RemoveHandler(this);

    if (mElectricalProtectionAlarmCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mElectricalProtectionAlarmCluster.Cluster()));
        mElectricalProtectionAlarmCluster.Destroy();
    }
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

CHIP_ERROR SimulatedElectricalSurgeProtector::ActivateFault(AlarmBitmap alarm)
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(mElectricalProtectionAlarmCluster.Cluster().ActivateAlarms(alarm));
    VerifyOrReturnError(mElectricalProtectionAlarmCluster.Cluster().GetState().Has(alarm), CHIP_NO_ERROR);
    return mOnOffCluster.Cluster().SetOnOff(false);
}

CHIP_ERROR SimulatedElectricalSurgeProtector::DeactivateFault(AlarmBitmap alarm)
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    return mElectricalProtectionAlarmCluster.Cluster().DeactivateAlarms(alarm);
}

CHIP_ERROR SimulatedElectricalSurgeProtector::Reset()
{
    VerifyOrReturnError(GetEndpointId() != kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    ReturnErrorOnFailure(mElectricalProtectionAlarmCluster.Cluster().ClearAllAlarms());
    return mOnOffCluster.Cluster().SetOnOff(true);
}

CHIP_ERROR SimulatedElectricalSurgeProtector::HandleEventTrigger(uint64_t eventTrigger)
{
    // Endpoint 0 means the trigger is not addressed to a specific endpoint.
    const EndpointId triggerEndpoint = static_cast<EndpointId>((eventTrigger & kTriggerEndpointMask) >> 32);
    VerifyOrReturnError(triggerEndpoint == 0 || triggerEndpoint == GetEndpointId(), CHIP_ERROR_INVALID_ARGUMENT);

    switch (clearEndpointInEventTrigger(eventTrigger))
    {
    case kTriggerSetOverVoltageFault:
        return ActivateFault(AlarmBitmap::kOverVoltageFault);
    case kTriggerSetVoltageSurgeFault:
        return ActivateFault(AlarmBitmap::kVoltageSurgeFault);
    case kTriggerClearOverVoltageFault:
        return DeactivateFault(AlarmBitmap::kOverVoltageFault);
    case kTriggerClearVoltageSurgeFault:
        return DeactivateFault(AlarmBitmap::kVoltageSurgeFault);
    case kTriggerClearAll:
        return Reset();
    default:
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
}

CHIP_ERROR SimulatedElectricalSurgeProtector::GetAvailableEndpointAtIndex(size_t index, EndpointId & endpointId)
{
    return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
}

CHIP_ERROR SimulatedElectricalSurgeProtector::GetActiveEndpointAtIndex(size_t index, EndpointId & endpointId)
{
    return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
}

void SimulatedElectricalSurgeProtector::OnOffStartup(bool on)
{
    ChipLogProgress(AppServer, "ElectricalSurgeProtector: output starts %s", on ? "connected" : "disconnected");
}

void SimulatedElectricalSurgeProtector::OnOnOffChanged(bool on)
{
    ChipLogProgress(AppServer, "ElectricalSurgeProtector: output %s", on ? "connected" : "disconnected");
}

} // namespace chip::app
