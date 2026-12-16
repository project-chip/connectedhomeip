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

#include "AllDevicesDeviceSupport.h"

#if ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR
#include "AllDevicesAirQualitySensor.h"
#endif
#if ALL_DEVICES_ENABLE_CONTACT_SENSOR
#include "AllDevicesContactSensor.h"
#endif
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT || ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT ||          \
    ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include "AllDevicesLighting.h"
#endif
#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT
#include <device/types/dimmable-light/DimmableLight.h>
#endif
#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT
#include <device/types/color-temperature-light/ColorTemperatureLight.h>
#endif
#if ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include <device/types/extended-color-light/ExtendedColorLight.h>
#endif
#if ALL_DEVICES_ENABLE_TEMPERATURE_SENSOR
#include "AllDevicesTemperatureSensor.h"
#endif
#if ALL_DEVICES_ENABLE_THERMOSTAT
#include "AllDevicesThermostat.h"
#endif
#if ALL_DEVICES_ENABLE_WINDOW_COVERING
#include "AllDevicesWindowCovering.h"
#endif
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT_SWITCH
#include <device/types/on-off-light-switch/OnOffLightSwitch.h>
#endif
#if ALL_DEVICES_ENABLE_SMOKE_CO_ALARM
#include <device/types/smoke-co-alarm/SmokeCoAlarm.h>
#endif
#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include <app/clusters/level-control/LevelControlCluster.h>
#endif
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {
namespace all_devices {

#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
namespace {

void InitLightLevel(Clusters::LevelControlCluster & levelControl)
{
    // Initialize an undefined level after cluster startup, without overriding a restored level.
    if (levelControl.GetCurrentLevel().IsNull())
    {
        const BitMask<Clusters::LevelControl::OptionsBitmap> executeIfOff(Clusters::LevelControl::OptionsBitmap::kExecuteIfOff);
        LogErrorOnFailure(
            levelControl.MoveToLevel(levelControl.GetMaxLevel(), DataModel::Nullable<uint16_t>(0), executeIfOff, executeIfOff)
                .GetUnderlyingError());
    }
}

} // namespace
#endif

void RegisterTelinkDevices([[maybe_unused]] NoHooksDeviceFactory & deviceFactory,
                           [[maybe_unused]] Credentials::GroupDataProvider & groupDataProvider,
                           [[maybe_unused]] FabricTable & fabricTable, [[maybe_unused]] TimerDelegate & timerDelegate,
                           [[maybe_unused]] Clusters::IdentifyDelegate & identifyDelegate)
{
#if ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR
    RegisterAirQualitySensors(deviceFactory, timerDelegate, identifyDelegate);
#endif
#if ALL_DEVICES_ENABLE_THERMOSTAT
    RegisterThermostat(deviceFactory, fabricTable, groupDataProvider, timerDelegate);
#endif
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT || ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT ||          \
    ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    RegisterLightingDevices(deviceFactory, groupDataProvider, fabricTable, timerDelegate, identifyDelegate);
#endif
#if ALL_DEVICES_ENABLE_TEMPERATURE_SENSOR
    RegisterTemperatureSensor(deviceFactory, timerDelegate);
#endif
#if ALL_DEVICES_ENABLE_WINDOW_COVERING
    RegisterWindowCoveringDevices(deviceFactory, groupDataProvider, timerDelegate);
#endif
}

void InitTelinkDeviceHardware([[maybe_unused]] const std::string & deviceType, [[maybe_unused]] DeviceInterface & device)
{
#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT
    if (deviceType == "dimmable-light")
    {
        InitLightLevel(static_cast<DimmableLight &>(device).LevelControlCluster());
    }
#endif
#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT
    if (deviceType == "color-temperature-light")
    {
        InitLightLevel(static_cast<ColorTemperatureLight &>(device).GetLevelControlCluster());
    }
#endif
#if ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    if (deviceType == "extended-color-light")
    {
        InitLightLevel(static_cast<ExtendedColorLight &>(device).GetLevelControlCluster());
    }
#endif
#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    InitLightingColor();
#endif
#if ALL_DEVICES_ENABLE_WINDOW_COVERING
    UpdateWindowCoveringIndicators();
#endif
#if ALL_DEVICES_ENABLE_CONTACT_SENSOR
    if (deviceType == "contact-sensor")
    {
        UpdateContactSensorIndicator(device);
    }
#endif
}

void HandleTelinkDeviceAction([[maybe_unused]] const std::string & deviceType, [[maybe_unused]] DeviceInterface & device)
{
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT_SWITCH
    if (deviceType == "on-off-light-switch")
    {
        auto & lightSwitch = static_cast<OnOffLightSwitch &>(device);
        LogErrorOnFailure(lightSwitch.SendToggle());
        return;
    }
#endif
#if ALL_DEVICES_ENABLE_SMOKE_CO_ALARM
    if (deviceType == "smoke-co-alarm")
    {
        auto & smokeCoAlarm = static_cast<SmokeCoAlarm &>(device);
        if (!smokeCoAlarm.GetSmokeCoAlarmCluster().RequestSelfTest())
        {
            ChipLogError(AppServer, "Manual self-test failed");
        }
        return;
    }
#endif
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT || ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT ||          \
    ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    HandleLightingAction();
#endif
#if ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR
    HandleAirQualitySensorAction();
#endif
#if ALL_DEVICES_ENABLE_CONTACT_SENSOR
    if (deviceType == "contact-sensor")
    {
        HandleContactSensorAction(device);
    }
#endif
}

} // namespace all_devices
} // namespace app
} // namespace chip
