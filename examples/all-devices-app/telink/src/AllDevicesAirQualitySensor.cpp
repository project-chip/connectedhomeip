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
#include "AllDevicesAirQualitySensor.h"
#include "SensorManagerCommon.h"

#include <device/types/air-quality-sensor/AirQualitySensor.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {
namespace all_devices {
namespace {

using namespace Clusters;

template <ClusterId... ConcentrationClusters>
class TelinkAirQualitySensor : public AirQualitySensor<TemperatureMeasurement::Id, RelativeHumidityMeasurement::Id,
                                                       ConcentrationClusters...>, public TimerContext
{
    using Base = AirQualitySensor<TemperatureMeasurement::Id, RelativeHumidityMeasurement::Id, ConcentrationClusters...>;

public:
    TelinkAirQualitySensor(TimerDelegate & timerDelegate, Clusters::IdentifyDelegate & identifyDelegate,
                           EndpointComposition::SemanticTag tag) :
        Base(timerDelegate, identifyDelegate, MakeConfig(), tag)
    {}

    ~TelinkAirQualitySensor() override
    {
        this->mTimerDelegate.CancelTimer(this);
        if (sInstance == this)
        {
            sInstance = nullptr;
        }
    }

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(SensorMgr().Init());
        ReturnErrorOnFailure(Base::Register(endpoint, provider, composition));

        SetAirQuality(AirQuality::AirQualityEnum::kGood);
        (InitConcentration(*this->template GetCluster<ConcentrationClusters>()), ...);

        CHIP_ERROR err = this->mTimerDelegate.StartTimer(this, kAirQualitySensorUpdateTimerPeriod);
        if (err != CHIP_NO_ERROR)
        {
            Base::Unregister(provider);
            return err;
        }
        sInstance = this;
        return CHIP_NO_ERROR;
    }

    void Unregister(CodeDrivenDataModelProvider & provider) override
    {
        this->mTimerDelegate.CancelTimer(this);
        if (sInstance == this)
        {
            sInstance = nullptr;
        }
        Base::Unregister(provider);
    }

    void TimerFired() override
    {
        UpdateClusterState();
        LogErrorOnFailure(this->mTimerDelegate.StartTimer(this, kAirQualitySensorUpdateTimerPeriod));
    }

    static void HandleExampleAction()
    {
        if (sInstance != nullptr)
        {
            sInstance->UpdateClusterState();
        }
    }

private:
    static typename Base::Config MakeConfig()
    {
        typename Base::Config config;
        auto & temperature = config.template Get<TemperatureMeasurement::Id>();
        temperature.minMeasuredValue = DataModel::MakeNullable<int16_t>(SensorMgr().GetMinMeasuredTempValue() * 100);
        temperature.maxMeasuredValue = DataModel::MakeNullable<int16_t>(SensorMgr().GetMaxMeasuredTempValue() * 100);
        ((config.template Get<ConcentrationClusters>().maxMeasured = DataModel::MakeNullable(1000.0f)), ...);
        return config;
    }

    static void InitConcentration(ConcentrationMeasurement::ConcentrationMeasurementCluster & cluster)
    {
        LogErrorOnFailure(cluster.SetMeasuredValue(DataModel::MakeNullable(2.0f)));
        LogErrorOnFailure(cluster.SetPeakMeasuredValue(DataModel::MakeNullable(1.0f)));
        LogErrorOnFailure(cluster.SetPeakMeasuredValueWindow(320));
        LogErrorOnFailure(cluster.SetAverageMeasuredValue(DataModel::MakeNullable(1.0f)));
        LogErrorOnFailure(cluster.SetAverageMeasuredValueWindow(320));
        LogErrorOnFailure(cluster.SetLevelValue(ConcentrationMeasurement::LevelValueEnum::kLow));
    }

    void SetAirQuality(AirQuality::AirQualityEnum value)
    {
        auto status = this->AirQualityCluster().SetAirQuality(value);
        if (status != Protocols::InteractionModel::Status::Success)
        {
            ChipLogError(AppServer, "Failed to set air quality: %u", to_underlying(status));
        }
    }

    void UpdateClusterState()
    {
        int16_t temperature;
        uint16_t humidity;
        CHIP_ERROR err = SensorMgr().GetTempAndHumMeasurValue(&temperature, &humidity);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(AppServer, "Update of the Air Quality clusters failed");
            return;
        }

        ChipLogProgress(AppServer, "Update Air Quality: temperature is (%d*0.01)°C, humidity is %d", temperature, humidity);
        SetAirQuality(AirQuality::AirQualityEnum::kUnknown);
        LogErrorOnFailure(this->template GetCluster<CarbonDioxideConcentrationMeasurement::Id>()->SetMeasuredValue(
            DataModel::MakeNullable(0.0f)));
        LogErrorOnFailure(this->template GetCluster<TemperatureMeasurement::Id>()->SetMeasuredValue(
            DataModel::MakeNullable(temperature)));
        // SensorManager returns humidity in percent, while Matter uses 0.01 percent units.
        LogErrorOnFailure(this->template GetCluster<RelativeHumidityMeasurement::Id>()->SetMeasuredValue(
            DataModel::MakeNullable<uint16_t>(humidity * 100)));
    }

    static constexpr System::Clock::Seconds16 kAirQualitySensorUpdateTimerPeriod = System::Clock::Seconds16(10);
    inline static TelinkAirQualitySensor * sInstance = nullptr;
};

using TelinkAirQualitySensorCo2 = TelinkAirQualitySensor<CarbonDioxideConcentrationMeasurement::Id>;
using TelinkAirQualitySensorFull = TelinkAirQualitySensor<CarbonDioxideConcentrationMeasurement::Id,
                                                        Pm25ConcentrationMeasurement::Id,
                                                        TotalVolatileOrganicCompoundsConcentrationMeasurement::Id,
                                                        CarbonMonoxideConcentrationMeasurement::Id,
                                                        NitrogenDioxideConcentrationMeasurement::Id,
                                                        OzoneConcentrationMeasurement::Id,
                                                        FormaldehydeConcentrationMeasurement::Id,
                                                        Pm1ConcentrationMeasurement::Id,
                                                        Pm10ConcentrationMeasurement::Id,
                                                        RadonConcentrationMeasurement::Id>;

} // namespace

void RegisterAirQualitySensors(NoHooksDeviceFactory & deviceFactory, TimerDelegate & timerDelegate,
                               Clusters::IdentifyDelegate & identifyDelegate)
{
    deviceFactory.RegisterCreator("air-quality-sensor", [&timerDelegate, &identifyDelegate]() {
        static const Globals::Structs::SemanticTagStruct::Type kAirQualityTag = {
            .mfgCode     = DataModel::NullNullable,
            .namespaceID = to_underlying(Globals::SemanticTagNamespaceId::kPosition),
            .tag         = static_cast<uint8_t>(Globals::PositionTag::kTop),
        };
        return NoHooksDeviceFactory::MakeDevice<TelinkAirQualitySensorCo2>(timerDelegate, identifyDelegate, kAirQualityTag);
    });
    deviceFactory.RegisterCreator("air-quality-sensor-full", [&timerDelegate, &identifyDelegate]() {
        static const Globals::Structs::SemanticTagStruct::Type kAirQualityFullTag = {
            .mfgCode     = DataModel::NullNullable,
            .namespaceID = to_underlying(Globals::SemanticTagNamespaceId::kPosition),
            .tag         = static_cast<uint8_t>(Globals::PositionTag::kBottom),
        };
        return NoHooksDeviceFactory::MakeDevice<TelinkAirQualitySensorFull>(timerDelegate, identifyDelegate, kAirQualityFullTag);
    });
}

void HandleAirQualitySensorAction()
{
    TelinkAirQualitySensorCo2::HandleExampleAction();
    TelinkAirQualitySensorFull::HandleExampleAction();
}

} // namespace all_devices
} // namespace app
} // namespace chip
