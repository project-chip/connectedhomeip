#
#    Copyright (c) 2026 Project CHIP Authors
#    All rights reserved.
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#        http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.
#

# Authoritative device configuration for the CMake (ESP32) build.
# Parallel to all-devices-common/device-factory/enabled_devices.gni for the GN build.
#
# Callers must define ALL_DEVICES_COMMON_DIR before including this file.
#
# Exports:
#   ALL_DEVICES_DEVICE_SOURCES  — list of device module source files
#   ALL_DEVICES_EXTRA_INCLUDE_DIRS — shared include directories for enabled devices
#
# After including this file, callers must append ${CMAKE_CURRENT_BINARY_DIR}
# to their include-directory list so that the generated
# app_config/enabled_devices.h is reachable as <app_config/enabled_devices.h>.

# ---------------------------------------------------------------------------
# Source files for devices and common interfaces (for non-component CMake builds).
# Excludes root-node specialization files (Thread/WiFi) which require platform
# specific selection.
# ---------------------------------------------------------------------------
set(ALL_DEVICES_DEVICE_SOURCES
    # keep-sorted: start
    "${ALL_DEVICES_COMMON_DIR}/device/types/aggregator/Aggregator.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/air-purifier/AirPurifier.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/air-purifier/impl/LoggingAirPurifier.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/air-quality-sensor/AirQualitySensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/ambient-context-sensor/AmbientContextSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/ambient-context-sensor/impl/LoggingAmbientContextSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/basic-video-player/BasicVideoPlayer.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/basic-video-player/impl/SimulatedBasicVideoPlayer.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/battery-storage/BatteryStorage.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/battery-storage/impl/SimulatedBatteryStorage.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/boolean-state-sensor/BooleanStateSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/bridged-node/BridgedNode.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/chime/Chime.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/chime/impl/LoggingChime.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/closure/Closure.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/closure/impl/ClosureVariants.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/closure/impl/SimulatedClosure.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/closure-controller/ClosureController.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/closure-panel/ClosurePanel.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/closure-panel/impl/SimulatedClosurePanel.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/color-dimmer-switch/ColorDimmerSwitch.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/color-temperature-light/ColorTemperatureLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/color-temperature-light/impl/LoggingColorTemperatureLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/cooktop/Cooktop.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/cooktop/impl/LoggingCooktop.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/device-energy-management/EnergyManagement.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dimmable-light/DimmableLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dimmable-light/impl/LoggingDimmableLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dimmable-plug-in-unit/DimmablePlugInUnit.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dimmable-plug-in-unit/impl/LoggingDimmablePlugInUnit.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dimmer-switch/DimmerSwitch.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dishwasher/Dishwasher.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/dishwasher/impl/EmulatedDishwasher.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/door-lock-controller/DoorLockController.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/doorbell/Doorbell.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-energy-tariff/ElectricalEnergyTariff.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-energy-tariff/impl/SimulatedElectricalEnergyTariff.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-sensor/ElectricalSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-sensor/impl/SimulatedElectricalSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-sensor/impl/FakeReadings.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-surge-protector/ElectricalSurgeProtector.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/electrical-surge-protector/impl/SimulatedElectricalSurgeProtector.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/extended-color-light/ExtendedColorLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/extended-color-light/impl/LoggingExtendedColorLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/extractor-hood/ExtractorHood.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/extractor-hood/impl/LoggingExtractorHood.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/fan/Fan.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/fan/impl/LoggingFan.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/flow-sensor/FlowSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/flow-sensor/impl/IncreasingFlowSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/generic-switch/GenericSwitch.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/heat-pump/HeatPump.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/heat-pump/impl/SimulatedHeatPump.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/humidity-conditioner/HumidityConditioner.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/humidity-conditioner/impl/LoggingHumidityConditioner.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/humidity-sensor/HumiditySensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/humidity-sensor/impl/IncreasingHumiditySensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/irrigation-system/IrrigationSystem.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/irrigation-system/impl/LoggingIrrigationSystem.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/irrigation-system/impl/ValveConfigurations.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/laundry-dryer/LaundryDryer.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/laundry-dryer/impl/EmulatedLaundryDryer.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/laundry-washer/LaundryWasher.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/laundry-washer/impl/EmulatedLaundryWasher.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/light-sensor/LightSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/light-sensor/impl/IncreasingLightSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/microwave-oven/MicrowaveOven.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/microwave-oven/impl/EmulatedMicrowaveOven.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/mode-select/ModeSelect.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/mode-select/impl/SimulatedModeSelect.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/mounted-dimmable-load-control/MountedDimmableLoadControl.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/mounted-dimmable-load-control/impl/LoggingMountedDimmableLoadControl.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/mounted-on-off-control/MountedOnOffControl.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/mounted-on-off-control/impl/LoggingMountedOnOffControl.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/network-infrastructure-manager/NetworkInfrastructureManager.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/network-infrastructure-manager/impl/SimulatedNetworkInfrastructureManager.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/occupancy-sensor/OccupancySensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/occupancy-sensor/impl/LoggingOccupancySensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-light/OnOffLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-light/impl/LoggingOnOffLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-light-switch/OnOffLightSwitch.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-plug-in-unit/OnOffPlugInUnit.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-plug-in-unit/impl/LoggingOnOffPlugInUnit.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-plug-in-unit/impl/OnOffPlugWithSensors.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/on-off-sensor/OnOffSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/oven/Oven.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/oven/impl/LoggingOven.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/power-source/BatteryPowerSource.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/power-source/WiredPowerSource.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/power-source/impl/DecreasingBatteryPowerSource.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/pressure-sensor/PressureSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/pressure-sensor/impl/IncreasingPressureSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/proximity-ranger/ProximityRanger.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/refrigerator/Refrigerator.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/refrigerator/impl/LoggingRefrigerator.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/residual-current-circuit-breaker/ResidualCurrentCircuitBreaker.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/residual-current-circuit-breaker/impl/SimulatedResidualCurrentCircuitBreaker.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/robotic-vacuum-cleaner/RoboticVacuumCleaner.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/robotic-vacuum-cleaner/impl/SimulatedRoboticVacuumCleaner.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/proximity-ranger/impl/LoggingProximityRanger.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/proximity-ranger/impl/LoggingRangingAdapter.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/room-air-conditioner/RoomAirConditioner.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/room-air-conditioner/impl/LoggingRoomAirConditioner.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/room-air-conditioner/impl/LoggingRoomAirConditionerWithSensors.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/root-node/RootNode.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/smoke-co-alarm/impl/LoggingOnlySmokeCoAlarm.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/smoke-co-alarm/SmokeCoAlarm.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/soil-sensor/SoilSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/soil-sensor/impl/IncreasingMoistureSoilSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/solar-power/SolarPower.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/solar-power/SolarPowerTags.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/solar-power/impl/PanelElectricalSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/solar-power/impl/SimulatedSolarPower.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/solar-power/impl/SolarPowerVariants.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/speaker/Speaker.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/speaker/impl/LoggingSpeaker.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/temperature-controlled-cabinet/TemperatureControlledCabinetPart.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/temperature-controlled-cabinet/impl/LoggingTemperatureControlledCabinetPart.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/temperature-sensor/TemperatureSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/temperature-sensor/impl/IncreasingTemperatureSensor.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/thermostat/Thermostat.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/thermostat/impl/LoggingThermostat.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/thermostat-controller/ThermostatController.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/thread-border-router/ThreadBorderRouter.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/thread-border-router/impl/SimulatedThreadBorderRouter.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/water-heater/WaterHeater.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/water-heater/impl/SimulatedWaterHeater.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/water-valve/WaterValve.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/water-valve/impl/LoggingWaterValve.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/window-covering/WindowCovering.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/window-covering/WindowCoveringVariants.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/window-covering/impl/SimulatedWindowCovering.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/types/window-covering-controller/WindowCoveringController.cpp"
    # keep-sorted: end

    # Baseline for devices (not real device types)
    # keep-sorted: start
    "${ALL_DEVICES_COMMON_DIR}/binding-handler/BindingHandler.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/color-light/ColorLight.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/color-light/impl/LoggingLightDriver.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/color-light/impl/ColorConverter.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/dimmable-load/DimmableLoad.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/dimmable-load/impl/LoggingDimmableDelegate.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/fan-load/FanLoad.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/fan-load/impl/LoggingFanDelegate.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/identify/LoggingIdentifyDelegate.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/on-off-load/OnOffLoad.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/on-off-load/impl/LoggingOnOffDelegate.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/capabilities/service-area/impl/LoggingServiceAreaStorageDelegate.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/api/allocator/DynamicEndpointIdAllocator.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/api/Interface.cpp"
    "${ALL_DEVICES_COMMON_DIR}/device/api/SingleEndpoint.cpp"
    # keep-sorted: end
)

include("${ALL_DEVICES_COMMON_DIR}/oob-accessors/all_devices_config.cmake")

# ---------------------------------------------------------------------------
# Device selection.
# ALL_DEVICES_ENABLED_DEVICES: semicolon-separated list of device keys to
# enable.  Empty (the default) means all devices are enabled.
# ---------------------------------------------------------------------------
if(NOT DEFINED ALL_DEVICES_ENABLED_DEVICES)
    set(ALL_DEVICES_ENABLED_DEVICES "")
endif()

# Determine whether every device is enabled.
if(ALL_DEVICES_ENABLED_DEVICES)
    set(_all_devices_all OFF)
else()
    set(_all_devices_all ON)
endif()

# Initialise all per-device variables to 0, then set the enabled ones to 1.
# The macro name is derived from the registry key: "foo-bar" → ALL_DEVICES_ENABLE_FOO_BAR.
#
# IMPORTANT:
#   - Keep list in sync with enabled_devices.gni
#   - ensure enabled_devices_config.h.in contains required ALL_DEVICES_ENABLE* defines
#   - Update scripts/build/build/targets.py to include the new device
#   - Update examples/all-devices-app/zephyr/Kconfig.devices
foreach(_key
        # keep-sorted: start
        aggregator
        air-purifier
        air-quality-sensor
        ambient-context-sensor
        basic-video-player
        battery-storage
        bridged-node
        chime
        closure
        closure-controller
        color-dimmer-switch
        color-temperature-light
        commissioning-proxy
        contact-sensor
        cooktop
        device-energy-management
        dimmable-light
        dimmable-plug-in-unit
        dimmer-switch
        dishwasher
        door-lock-controller
        doorbell
        electrical-energy-tariff
        electrical-sensor
        electrical-surge-protector
        extended-color-light
        extractor-hood
        fan
        flow-sensor
        generic-switch
        heat-pump
        humidity-conditioner
        humidity-sensor
        irrigation-system
        laundry-dryer
        laundry-washer
        light-sensor
        microwave-oven
        mode-select
        mounted-dimmable-load-control
        mounted-on-off-control
        network-infrastructure-manager
        occupancy-sensor
        on-off-light
        on-off-light-switch
        on-off-plug-in-unit
        on-off-sensor
        oven
        power-source
        pressure-sensor
        proximity-ranger
        rain-sensor
        refrigerator
        residual-current-circuit-breaker
        robotic-vacuum-cleaner
        room-air-conditioner
        smoke-co-alarm
        soil-sensor
        solar-power
        speaker
        temperature-sensor
        thermostat
        thermostat-controller
        thread-border-router
        water-freeze-detector
        water-heater
        water-leak-detector
        water-valve
        window-covering
        window-covering-controller
        # keep-sorted: end
    )
    string(REPLACE "-" "_" _suffix "${_key}")
    string(TOUPPER "${_suffix}" _suffix)
    if(_all_devices_all)
        set("ALL_DEVICES_ENABLE_${_suffix}" 1)
    else()
        set("ALL_DEVICES_ENABLE_${_suffix}" 0)
    endif()
endforeach()

if(NOT _all_devices_all)
    foreach(_device ${ALL_DEVICES_ENABLED_DEVICES})
        string(REPLACE "-" "_" _suffix "${_device}")
        string(TOUPPER "${_suffix}" _suffix)
        set("ALL_DEVICES_ENABLE_${_suffix}" 1)
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Generate app_config/enabled_devices.h.
# Guarded by CMAKE_BUILD_EARLY_EXPANSION: during the ESP-IDF component
# requirements phase, CMake processes this file in a temporary build tree.
# configure_file() must only run during the real configure pass.
# ---------------------------------------------------------------------------
# ---------------------------------------------------------------------------
# Compute the application output name.
# Mirrors the three-way logic in enabled_devices.gni.
# ALL_DEVICES_APP_NAME may be passed as a -D flag to override the default.
# ---------------------------------------------------------------------------
if(NOT DEFINED ALL_DEVICES_APP_NAME)
    set(ALL_DEVICES_APP_NAME "")
endif()

if(ALL_DEVICES_APP_NAME)
    set(ALL_DEVICES_COMPUTED_NAME "${ALL_DEVICES_APP_NAME}")
elseif(ALL_DEVICES_ENABLED_DEVICES)
    set(ALL_DEVICES_COMPUTED_NAME "example-device-app")
else()
    set(ALL_DEVICES_COMPUTED_NAME "all-devices-app")
endif()

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(
        "${CMAKE_CURRENT_LIST_DIR}/enabled_devices_config.h.in"
        "${CMAKE_CURRENT_BINARY_DIR}/app_config/enabled_devices.h"
    )
endif()

# ---------------------------------------------------------------------------
# Source files for clusters that are not included in the default SDK build
# but are required by enabled devices (e.g. Binding cluster for client switches).
# ---------------------------------------------------------------------------
set(ALL_DEVICES_CLUSTER_SOURCES
    "${CHIP_ROOT}/src/app/clusters/bindings/BindingCluster.cpp"
    "${CHIP_ROOT}/src/app/clusters/bindings/BindingManager.cpp"
    "${CHIP_ROOT}/src/app/clusters/bindings/binding-table.cpp"
    "${CHIP_ROOT}/src/app/clusters/bindings/PendingNotificationMap.cpp"
)

# No extra include directories beyond ALL_DEVICES_COMMON_DIR (for <device/...> paths).
set(ALL_DEVICES_EXTRA_INCLUDE_DIRS)
