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
#include "AllDevicesThermostat.h"
#include "SensorManagerCommon.h"

#include <device/types/thermostat/impl/LoggingThermostat.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {
namespace all_devices {
namespace {

class TelinkThermostat : public LoggingThermostat, public TimerContext
{
public:
    explicit TelinkThermostat(const LoggingThermostat::Context & context) :
        LoggingThermostat(context), mTimerDelegate(context.timerDelegate)
    {}

    ~TelinkThermostat() override { mTimerDelegate.CancelTimer(this); }

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(SensorMgr().Init());
        ReturnErrorOnFailure(LoggingThermostat::Register(endpoint, provider, composition));

        CHIP_ERROR err = mTimerDelegate.StartTimer(this, kThermostatUpdateTimerPeriod);
        if (err != CHIP_NO_ERROR)
        {
            LoggingThermostat::Unregister(provider);
        }
        return err;
    }

    void Unregister(CodeDrivenDataModelProvider & provider) override
    {
        mTimerDelegate.CancelTimer(this);
        LoggingThermostat::Unregister(provider);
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
            auto status = ThermostatCluster().SetLocalTemperature(DataModel::MakeNullable(temperature));
            if (status != Protocols::InteractionModel::Status::Success)
            {
                ChipLogError(AppServer, "Failed to set local temperature: %u", to_underlying(status));
            }
        }
        LogErrorOnFailure(mTimerDelegate.StartTimer(this, kThermostatUpdateTimerPeriod));
    }

private:
    static constexpr System::Clock::Seconds16 kThermostatUpdateTimerPeriod = System::Clock::Seconds16(30);
    TimerDelegate & mTimerDelegate;
};

} // namespace

void RegisterThermostat(NoHooksDeviceFactory & deviceFactory, FabricTable & fabricTable,
                        Credentials::GroupDataProvider & groupDataProvider, TimerDelegate & timerDelegate)
{
    deviceFactory.RegisterCreator("thermostat", [&fabricTable, &groupDataProvider, &timerDelegate]() {
        return NoHooksDeviceFactory::MakeDevice<TelinkThermostat>(LoggingThermostat::Context{
            .fabricTable       = fabricTable,
            .groupDataProvider = groupDataProvider,
            .timerDelegate     = timerDelegate,
        });
    });
}

} // namespace all_devices
} // namespace app
} // namespace chip
