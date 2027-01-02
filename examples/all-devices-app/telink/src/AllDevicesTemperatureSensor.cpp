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

#include "AllDevicesTemperatureSensor.h"
#include "SensorManagerCommon.h"

#include <device/types/temperature-sensor/TemperatureSensor.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {
namespace all_devices {

namespace {

class TelinkTemperatureSensor : public TimerContext, public TemperatureSensor
{
public:
    explicit TelinkTemperatureSensor(TimerDelegate & timerDelegate) :
        TemperatureSensor(timerDelegate,
                          Clusters::TemperatureMeasurementCluster::StartupConfiguration{
                              .minMeasuredValue = DataModel::MakeNullable<int16_t>(SensorMgr().GetMinMeasuredTempValue() * 100),
                              .maxMeasuredValue = DataModel::MakeNullable<int16_t>(SensorMgr().GetMaxMeasuredTempValue() * 100),
                          })
    {}
    ~TelinkTemperatureSensor() override { mTimerDelegate.CancelTimer(this); }

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(SensorMgr().Init());
        ReturnErrorOnFailure(TemperatureSensor::Register(endpoint, provider, composition));
        CHIP_ERROR err = mTimerDelegate.StartTimer(this, kTemperatureMeasurementUpdateTimerPeriod);
        if (err != CHIP_NO_ERROR)
        {
            TemperatureSensor::Unregister(provider);
        }
        return err;
    }
    void Unregister(CodeDrivenDataModelProvider & provider) override
    {
        mTimerDelegate.CancelTimer(this);
        TemperatureSensor::Unregister(provider);
    }

    void TimerFired() override
    {
        int16_t temperature;
        CHIP_ERROR err = SensorMgr().GetTempAndHumMeasurValue(&temperature, nullptr);
        if (err != CHIP_NO_ERROR)
        {
            ChipLogError(AppServer, "Update of the Temperature clusters failed");
        }
        else
        {
            ChipLogProgress(AppServer, "Current temperature is (%d*0.01)°C", temperature);
            LogErrorOnFailure(TemperatureMeasurementCluster().SetMeasuredValue(DataModel::MakeNullable(temperature)));
        }
        LogErrorOnFailure(mTimerDelegate.StartTimer(this, kTemperatureMeasurementUpdateTimerPeriod));
    }

private:
    static constexpr System::Clock::Seconds16 kTemperatureMeasurementUpdateTimerPeriod = System::Clock::Seconds16(5);
};

} // namespace

void RegisterTemperatureSensor(NoHooksDeviceFactory & deviceFactory, TimerDelegate & timerDelegate)
{
    deviceFactory.RegisterCreator("temperature-sensor", [&timerDelegate]() {
        return NoHooksDeviceFactory::MakeDevice<TelinkTemperatureSensor>(timerDelegate);
    });
}

} // namespace all_devices
} // namespace app
} // namespace chip
