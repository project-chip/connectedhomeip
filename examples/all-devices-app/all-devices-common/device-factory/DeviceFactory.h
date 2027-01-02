/*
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

#pragma once

#include <app/FailSafeContext.h>
#include <app/clusters/bindings/BindingManager.h>
#include <app/clusters/bindings/binding-table.h>
#include <app/clusters/general-commissioning-server/BreadCrumbTracker.h>
#include <app/clusters/identify-server/IdentifyCluster.h>
#include <app_config/enabled_devices.h>
#include <binding-handler/BindingHandler.h>
#include <device-factory/DeviceRegistrationEntry.h>
#include <device/types/aggregator/Aggregator.h>
#include <device/types/air-purifier/impl/LoggingAirPurifier.h>
#include <device/types/air-quality-sensor/AirQualitySensor.h>
#include <device/types/air-quality-sensor/impl/SimulatedAirQualitySensor.h>
#include <device/types/ambient-context-sensor/impl/LoggingAmbientContextSensor.h>
#include <device/types/basic-video-player/impl/SimulatedBasicVideoPlayer.h>
#include <device/types/battery-storage/impl/SimulatedBatteryStorage.h>
#include <device/types/boolean-state-sensor/BooleanStateSensor.h>
#include <device/types/bridged-node/BridgedNode.h>
#include <device/types/chime/impl/LoggingChime.h>
#include <device/types/closure-controller/ClosureController.h>
#include <device/types/closure/impl/ClosureVariants.h>
#include <device/types/closure/impl/SimulatedClosure.h>
#include <device/types/color-dimmer-switch/ColorDimmerSwitch.h>
#include <device/types/color-temperature-light/impl/LoggingColorTemperatureLight.h>
#include <device/types/control-bridge/ControlBridge.h>
#include <device/types/cooktop/impl/LoggingCooktop.h>
#include <device/types/device-energy-management/EnergyManagement.h>
#include <device/types/dimmable-light/impl/LoggingDimmableLight.h>
#include <device/types/dimmable-plug-in-unit/impl/LoggingDimmablePlugInUnit.h>
#include <device/types/dimmer-switch/DimmerSwitch.h>
#include <device/types/dishwasher/impl/EmulatedDishwasher.h>
#include <device/types/door-lock-controller/DoorLockController.h>
#include <device/types/doorbell/Doorbell.h>
#include <device/types/electrical-energy-tariff/impl/SimulatedElectricalEnergyTariff.h>
#include <device/types/electrical-sensor/impl/SimulatedElectricalSensor.h>
#include <device/types/electrical-surge-protector/impl/SimulatedElectricalSurgeProtector.h>
#include <device/types/extended-color-light/impl/LoggingExtendedColorLight.h>
#include <device/types/extractor-hood/impl/LoggingExtractorHood.h>
#include <device/types/fan/impl/LoggingFan.h>
#include <device/types/flow-sensor/FlowSensor.h>
#include <device/types/flow-sensor/impl/IncreasingFlowSensor.h>
#include <device/types/generic-switch/GenericSwitch.h>
#include <device/types/heat-pump/impl/SimulatedHeatPump.h>
#include <device/types/humidity-conditioner/impl/LoggingHumidityConditioner.h>
#include <device/types/humidity-sensor/HumiditySensor.h>
#include <device/types/humidity-sensor/impl/IncreasingHumiditySensor.h>
#include <device/types/irrigation-system/impl/LoggingIrrigationSystem.h>
#include <device/types/laundry-dryer/impl/EmulatedLaundryDryer.h>
#include <device/types/laundry-washer/impl/EmulatedLaundryWasher.h>
#include <device/types/light-sensor/LightSensor.h>
#include <device/types/light-sensor/impl/IncreasingLightSensor.h>
#include <device/types/microwave-oven/impl/EmulatedMicrowaveOven.h>
#include <device/types/mode-select/impl/SimulatedModeSelect.h>
#include <device/types/mounted-dimmable-load-control/impl/LoggingMountedDimmableLoadControl.h>
#include <device/types/mounted-on-off-control/impl/LoggingMountedOnOffControl.h>
#include <device/types/network-infrastructure-manager/impl/SimulatedNetworkInfrastructureManager.h>
#include <device/types/occupancy-sensor/impl/LoggingOccupancySensor.h>
#include <device/types/on-off-light-switch/OnOffLightSwitch.h>
#include <device/types/on-off-light/impl/LoggingOnOffLight.h>
#include <device/types/on-off-plug-in-unit/impl/LoggingOnOffPlugInUnit.h>
#include <device/types/on-off-plug-in-unit/impl/OnOffPlugWithSensors.h>
#include <device/types/on-off-sensor/OnOffSensor.h>
#include <device/types/oven/impl/LoggingOven.h>
#include <device/types/power-source/BatteryPowerSource.h>
#include <device/types/power-source/impl/DecreasingBatteryPowerSource.h>
#include <device/types/pressure-sensor/PressureSensor.h>
#include <device/types/pressure-sensor/impl/IncreasingPressureSensor.h>
#include <device/types/proximity-ranger/ProximityRanger.h>
#include <device/types/proximity-ranger/impl/LoggingProximityRanger.h>
#include <device/types/pump-controller/PumpController.h>
#include <device/types/refrigerator/impl/LoggingRefrigerator.h>
#include <device/types/robotic-vacuum-cleaner/impl/SimulatedRoboticVacuumCleaner.h>
#include <device/types/room-air-conditioner/impl/LoggingRoomAirConditioner.h>
#include <device/types/room-air-conditioner/impl/LoggingRoomAirConditionerWithSensors.h>
#include <device/types/smoke-co-alarm/impl/LoggingOnlySmokeCoAlarm.h>
#include <device/types/soil-sensor/SoilSensor.h>
#include <device/types/soil-sensor/impl/IncreasingMoistureSoilSensor.h>
#include <device/types/solar-power/impl/SolarPowerVariants.h>
#include <device/types/speaker/impl/LoggingSpeaker.h>
#include <device/types/temperature-sensor/TemperatureSensor.h>
#include <device/types/temperature-sensor/impl/IncreasingTemperatureSensor.h>
#include <device/types/thermostat-controller/ThermostatController.h>
#include <device/types/thermostat/impl/LoggingThermostat.h>
#include <device/types/thread-border-router/impl/SimulatedThreadBorderRouter.h>
#include <device/types/water-heater/impl/SimulatedWaterHeater.h>
#include <device/types/water-valve/impl/LoggingWaterValve.h>
#include <device/types/window-covering-controller/WindowCoveringController.h>
#include <device/types/window-covering/WindowCoveringVariants.h>
#include <device/types/window-covering/impl/SimulatedWindowCovering.h>
#include <devices/Types.h>
#include <lib/core/CHIPError.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <lib/core/Optional.h>
#include <platform/DefaultTimerDelegate.h>
#include <platform/DeviceInfoProvider.h>
#include <platform/DiagnosticDataProvider.h>
#include <platform/PlatformManager.h>

#include <clusters/SoilMeasurement/Attributes.h>
#include <clusters/shared/Structs.h>

#include <functional>
#include <map>

namespace chip::app {

/**
 * Centralized factory registry for instantiating Matter devices in all-devices-app.
 *
 * This class abstracts away concrete device construction and wires device types (e.g., "on-off-light",
 * "occupancy-sensor") from command-line arguments or configuration strings to concrete C++ implementations.
 *
 * ### Variadic Hook Architecture (`template <typename... Hooks>`)
 *
 * `DeviceFactory` supports zero or more compile-time static hooks. Hooks allow platforms and transports
 * (e.g. Out-of-Band TLV accessors, POSIX named pipes, UI controllers, Pigweed RPC) to attach device-specific
 * capabilities during post-registration without coupling core device implementations to platform code or
 * introducing runtime overhead.
 *
 * - When no hooks are needed (e.g. resource-constrained embedded targets), use @ref NoHooksDeviceFactory
 *   (`DeviceFactory<>`). In this mode, `MakeAfterDeviceRegistrationCallback` compiles to a no-op returning `nullptr`.
 * - When one or more hooks are supplied (e.g. `DeviceFactory<OOBAccessorHook, NamedPipe::Hook>`), each hook's
 *   static `AfterDeviceRegistration(*device)` method is invoked in order via C++17 fold expressions once the device is created.
 *
 * ### Lifecycle & Data Flow
 *
 * ```
 * +--------------------------------------------------------------------------+
 * | 1. Register Root Node and Initialize Context (Main / Startup)            |
 * |    rootNode.Register(...);                                               |
 * |    AppFactory::Context context{                                          |
 * |        .breadcrumbTracker = rootNode.GeneralCommissioning(), ... };      |
 * |    AppFactory::GetInstance().Init(context);                              |
 * +--------------------------------------------------------------------------+
 *                                    |
 *                                    v
 * +--------------------------------------------------------------------------+
 * | 2. Instantiate Device                                                    |
 * |    auto entry = AppFactory::GetInstance().Create(deviceTypeArg);         |
 * |    // entry.device -> std::unique_ptr<DeviceInterface>                   |
 * |    // entry.afterDeviceRegistration -> static hook fold invoker               |
 * |    // entry.beforeDeviceUnregistration -> static hook fold invoker       |
 * |                                                                          |
 * |    // entry.Register(...) -> registers device in Data Model and invokes  |
 * |    // post-registration hooks                                            |
 * |    // entry.Unregister(...) -> invokes pre-unregistration hooks and      |
 * |    // unregisters device from Data Model                                 |
 * |                                                                          |
 * |    The fields mentioned above are accessible if more granual control     |
 * |    is needed.                                                            |
 * +--------------------------------------------------------------------------+
 *                                    |
 *                                    v
 * +--------------------------------------------------------------------------+
 * | 3. Register in Data Model and invoke post-registration hooks             |
 * |    entry.Register(allocator, dataModelProvider);                         |
 * +--------------------------------------------------------------------------+
 *                                    |
 *                                    |
 *                                    |
 *                                    |
 *                                    v
 * +--------------------------------------------------------------------------+
 * | 4. Invoke Pre-Unregistration Hooks if the device is being unregistered   |
 * |    and unregister from DataModel                                         |
 * |    entry.Unregister(dataModelProvider);                                  |
 * +--------------------------------------------------------------------------+
 * ```
 *
 * ### Example Usage
 *
 * The root node must be registered before initialization because Context contains the
 * BreadCrumbTracker owned by its General Commissioning cluster.
 *
 * Standard (Embedded / No-Hooks):
 * @code
 * using Factory = chip::app::NoHooksDeviceFactory;
 * Factory::GetInstance().Init(context);
 * auto entry = Factory::GetInstance().Create("on-off-light");
 * entry.device->Register(allocator, dataModelProvider);
 * @endcode
 *
 * POSIX (With OOB Accessors and Named Pipes):
 * @code
 * using PosixFactory = chip::app::DeviceFactory<OOBAccessorHook, NamedPipe::Hook>;
 * PosixFactory::GetInstance().Init(context);
 * auto entry = PosixFactory::GetInstance().Create("ambient-context-sensor");
 * entry.Register(allocator, dataModelProvider);
 *
 * // If Unregistration is needed:
 * entry.Unregister(dataModelProvider);
 * @endcode
 *
 * ### Implementing a Custom Hook
 *
 * A hook class must provide a static `AfterDeviceRegistration` and `BeforeDeviceUnregistration` template function:
 * @code
 * struct CustomUIHook
 * {
 *     template <typename TDevice>
 *     static void AfterDeviceRegistration(TDevice & device)
 *     {
 *         if constexpr (detail::HasCustomUI<TDevice>::value)
 *         {
 *             RegisterDeviceUI(device);
 *         }
 *     }
 *
 *     template <typename TDevice>
 *     static void BeforeDeviceUnregistration(TDevice & device)
 *     {
 *         if constexpr (detail::HasCustomUI<TDevice>::value)
 *         {
 *             UnregisterDeviceUI(device);
 *         }
 *     }
 * };
 * @endcode
 */
template <typename... Hooks>
class DeviceFactory
{
public:
    using DeviceRegistrationEntry = chip::app::DeviceRegistrationEntry;

    template <typename TDevice>
    static void ExecuteRegistrationHooks(TDevice & device)
    {
        if constexpr (sizeof...(Hooks) > 0)
        {
            (Hooks::AfterDeviceRegistration(device), ...);
        }
    }
    template <typename TDevice>
    static void ExecuteUnregistrationHooks(TDevice & device)
    {
        if constexpr (sizeof...(Hooks) > 0)
        {
            (Hooks::BeforeDeviceUnregistration(device), ...);
        }
    }

    template <typename TDevice>
    static std::function<void()> MakeAfterDeviceRegistrationCallback(TDevice * device)
    {
        if constexpr (sizeof...(Hooks) == 0)
        {
            return nullptr;
        }
        else
        {
            return [device]() {
                if (device != nullptr)
                {
                    ExecuteRegistrationHooks(*device);
                }
            };
        }
    }

    template <typename TDevice>
    static std::function<void()> MakeBeforeDeviceUnregistrationCallback(TDevice * device)
    {
        if constexpr (sizeof...(Hooks) == 0)
        {
            return nullptr;
        }
        else
        {
            return [device]() {
                if (device != nullptr)
                {
                    ExecuteUnregistrationHooks(*device);
                }
            };
        }
    }

    template <typename TDevice, typename EntryType = DeviceRegistrationEntry, typename... Args>
    static EntryType MakeDevice(Args &&... args)
    {
        auto dev   = std::make_unique<TDevice>(std::forward<Args>(args)...);
        auto * raw = dev.get();
        return EntryType{ std::move(dev), MakeAfterDeviceRegistrationCallback(raw), MakeBeforeDeviceUnregistrationCallback(raw) };
    }

    template <typename TDevice, typename EntryType = DeviceRegistrationEntry, typename... Args>
    static EntryType MakeDeviceWithTags(Span<const EndpointComposition::SemanticTag> tags, Args &&... args)
    {
        auto dev   = std::make_unique<TDevice>(std::forward<Args>(args)...);
        auto * raw = dev.get();
        return EntryType{ std::move(dev), MakeAfterDeviceRegistrationCallback(raw), MakeBeforeDeviceUnregistrationCallback(raw),
                          tags };
    }

    using DeviceCreator = std::function<DeviceRegistrationEntry(const std::string & nodeLabel)>;

    struct Context
    {
        Credentials::GroupDataProvider & groupDataProvider;
        FabricTable & fabricTable;
        TimerDelegate & timerDelegate;
        PersistentStorageDelegate & storageDelegate;
        DeviceLayer::DiagnosticDataProvider & diagnosticDataProvider;
        DeviceLayer::PlatformManager & platformManager;
        FailSafeContext & failSafeContext;
        Clusters::BreadCrumbTracker & breadcrumbTracker;
        Clusters::Binding::Table & bindingTable;
        Clusters::Binding::Manager & bindingManager;
        BindingHandler & bindingHandler;
        TestEventTriggerDelegate & testEventTriggerDelegate;
        Clusters::IdentifyDelegate & identifyDelegate;
        DeviceLayer::DeviceInfoProvider & deviceInfoProvider;
    };

    static DeviceFactory & GetInstance()
    {
        static DeviceFactory instance;
        return instance;
    }

    void Init(const Context & context) { mContext.emplace(context); }

    void RegisterCreator(const std::string & deviceTypeArg, DeviceCreator && creator)
    {
        if (mDefaultDevice.empty())
        {
            mDefaultDevice = deviceTypeArg;
        }
        mRegistry[deviceTypeArg] = std::move(creator);
    }

    void RegisterCreator(const std::string & deviceTypeArg, std::function<DeviceRegistrationEntry()> && creator)
    {
        RegisterCreator(deviceTypeArg, [c = std::move(creator)](const std::string &) { return c(); });
    }

    void RegisterAlias(const std::string & alias, const std::string & target)
    {
        VerifyOrDie(mRegistry.find(target) != mRegistry.end());
        mAliases[alias] = target;
    }

    const std::string & GetDefaultDevice() const { return mDefaultDevice; }

    bool IsValidDevice(const std::string & deviceTypeArg) const
    {
        return mRegistry.find(deviceTypeArg) != mRegistry.end() || mAliases.find(deviceTypeArg) != mAliases.end();
    }

    DeviceRegistrationEntryOfConcreteType<BridgedNode> CreateBridgedNode(const std::string & nodeLabel = "")
    {
        VerifyOrDie(mContext.has_value());
        static int sBridgedNodeCount = 0;
        sBridgedNodeCount++;
        std::string label = nodeLabel.empty() ? "Bridged Node " + std::to_string(sBridgedNodeCount) : nodeLabel;
        return MakeDevice<BridgedNode, chip::app::DeviceRegistrationEntryOfConcreteType<BridgedNode>>(
            mContext->timerDelegate, mBridgedNodeDelegate, "bridged-node-unique-id-" + std::to_string(sBridgedNodeCount), label);
    }

    DeviceRegistrationEntryOfConcreteType<Aggregator> CreateAggregator() const
    {
        VerifyOrDie(mContext.has_value());
        return MakeDevice<Aggregator, chip::app::DeviceRegistrationEntryOfConcreteType<Aggregator>>(
            Aggregator::Config{ .timerDelegate = mContext->timerDelegate, .identifyDelegate = mContext->identifyDelegate });
    }

    DeviceRegistrationEntry Create(const std::string & deviceTypeArg, const std::string & nodeLabel = "") const
    {
        auto aliasIt                      = mAliases.find(deviceTypeArg);
        const std::string & effectiveType = (aliasIt != mAliases.end()) ? aliasIt->second : deviceTypeArg;

        auto it = mRegistry.find(effectiveType);
        if (it != mRegistry.end())
        {
            return it->second(nodeLabel);
        }
        ChipLogError(
            AppServer,
            "INTERNAL ERROR: Invalid device type: %s. Run with the --help argument to view the list of valid device types.",
            deviceTypeArg.c_str());
        return DeviceRegistrationEntry{ nullptr, nullptr, nullptr };
    }

    std::vector<std::string> SupportedDeviceTypes() const
    {
        std::vector<std::string> result;
        for (auto & item : mRegistry)
        {
            result.push_back(item.first);
        }
        return result;
    }

private:
    std::map<std::string, DeviceCreator> mRegistry;
    std::map<std::string, std::string> mAliases;
    std::optional<Context> mContext;
    std::string mDefaultDevice;

    // Bridged nodes are created on demand and nothing in the app reacts to their
    // NodeLabel writes, so one default delegate serves all of them.
    Clusters::BridgedDeviceBasicInformationDelegate mBridgedNodeDelegate;

    DeviceFactory()
    {
        // NOTE: context is set in `::Init`, so each lambda checks its
        //       existence separately. `Init` must be called before mRegistry
        //       factories are usable.
        if constexpr (ALL_DEVICES_ENABLE_AGGREGATOR)
        {
            RegisterCreator("aggregator", [this]() { return DeviceRegistrationEntry(CreateAggregator()); });
        }
        if constexpr (ALL_DEVICES_ENABLE_AIR_PURIFIER)
        {
            RegisterCreator("air-purifier", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingAirPurifier>(LoggingAirPurifier::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .timerDelegate     = mContext->timerDelegate,
                    .fanControl        = FanLoad::FanControlConfig::Defaults(),
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_AIR_QUALITY_SENSOR)
        {
            using AirQualitySensorCo2 =
                AirQualitySensor<Clusters::TemperatureMeasurement::Id, Clusters::RelativeHumidityMeasurement::Id,
                                 Clusters::CarbonDioxideConcentrationMeasurement::Id>;
            using SimulatedAirQualitySensorCo2 =
                SimulatedAirQualitySensor<Clusters::TemperatureMeasurement::Id, Clusters::RelativeHumidityMeasurement::Id,
                                          Clusters::CarbonDioxideConcentrationMeasurement::Id>;

            using AirQualitySensorFullType =
                AirQualitySensor<Clusters::TemperatureMeasurement::Id,                                //
                                 Clusters::RelativeHumidityMeasurement::Id,                           //
                                 Clusters::CarbonDioxideConcentrationMeasurement::Id,                 //
                                 Clusters::Pm25ConcentrationMeasurement::Id,                          //
                                 Clusters::TotalVolatileOrganicCompoundsConcentrationMeasurement::Id, //
                                 Clusters::CarbonMonoxideConcentrationMeasurement::Id,                //
                                 Clusters::NitrogenDioxideConcentrationMeasurement::Id,               //
                                 Clusters::OzoneConcentrationMeasurement::Id,                         //
                                 Clusters::FormaldehydeConcentrationMeasurement::Id,                  //
                                 Clusters::Pm1ConcentrationMeasurement::Id,                           //
                                 Clusters::Pm10ConcentrationMeasurement::Id,                          //
                                 Clusters::RadonConcentrationMeasurement::Id                          //
                                 >;
            using SimulatedAirQualitySensorFullType =
                SimulatedAirQualitySensor<Clusters::TemperatureMeasurement::Id,                                //
                                          Clusters::RelativeHumidityMeasurement::Id,                           //
                                          Clusters::CarbonDioxideConcentrationMeasurement::Id,                 //
                                          Clusters::Pm25ConcentrationMeasurement::Id,                          //
                                          Clusters::TotalVolatileOrganicCompoundsConcentrationMeasurement::Id, //
                                          Clusters::CarbonMonoxideConcentrationMeasurement::Id,                //
                                          Clusters::NitrogenDioxideConcentrationMeasurement::Id,               //
                                          Clusters::OzoneConcentrationMeasurement::Id,                         //
                                          Clusters::FormaldehydeConcentrationMeasurement::Id,                  //
                                          Clusters::Pm1ConcentrationMeasurement::Id,                           //
                                          Clusters::Pm10ConcentrationMeasurement::Id,                          //
                                          Clusters::RadonConcentrationMeasurement::Id                          //
                                          >;

            RegisterCreator("air-quality-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kAirQualityTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<AirQualitySensorCo2>(mContext->timerDelegate, mContext->identifyDelegate, kAirQualityTag);
            });
            RegisterCreator("air-quality-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kAirQualitySimulatedTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kLeft),
                };
                return MakeDevice<SimulatedAirQualitySensorCo2>(mContext->timerDelegate, mContext->identifyDelegate,
                                                                kAirQualitySimulatedTag);
            });
            RegisterCreator("air-quality-sensor-full", [this]() {
                VerifyOrDie(mContext.has_value());
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kAirQualityFullTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
                };
                return MakeDevice<AirQualitySensorFullType>(mContext->timerDelegate, mContext->identifyDelegate,
                                                            kAirQualityFullTag);
            });
            RegisterCreator("air-quality-sensor-full-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kAirQualityFullSimulatedTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kRight),
                };
                return MakeDevice<SimulatedAirQualitySensorFullType>(mContext->timerDelegate, mContext->identifyDelegate,
                                                                     kAirQualityFullSimulatedTag);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_AMBIENT_CONTEXT_SENSOR)
        {
            RegisterCreator("ambient-context-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<Clusters::AmbientContextSensing::LoggingAmbientContextSensor>(mContext->timerDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_BASIC_VIDEO_PLAYER)
        {
            RegisterCreator("basic-video-player", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedBasicVideoPlayer>(BasicVideoPlayer::Context{ .timerDelegate = mContext->timerDelegate });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_BATTERY_STORAGE)
        {
            RegisterCreator("battery-storage-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedBatteryStorage>(SimulatedBatteryStorage::Context{
                    .timerDelegate            = mContext->timerDelegate,
                    .testEventTriggerDelegate = mContext->testEventTriggerDelegate,
                });
            });
            RegisterAlias("battery-storage", "battery-storage-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_BRIDGED_NODE)
        {
            RegisterCreator("bridged-node", [this](const std::string & nodeLabel) {
                return DeviceRegistrationEntry(CreateBridgedNode(nodeLabel));
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_CHIME)
        {
            RegisterCreator("chime", [this]() {
                VerifyOrDie(mContext.has_value());
                static const LoggingChime::Sound kDefaultSounds[] = {
                    { 0, "Ding Dong"_span },
                    { 1, "Ring Ring"_span },
                };
                return MakeDevice<LoggingChime>(mContext->timerDelegate, Span<const LoggingChime::Sound>(kDefaultSounds));
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_CLOSURE)
        {
            for (const auto & variant : ClosureVariants())
            {
                RegisterCreator(variant.name, [this, makeConfig = variant.makeConfig]() {
                    VerifyOrDie(mContext.has_value());
                    return MakeDevice<SimulatedClosure>(mContext->timerDelegate, mContext->identifyDelegate, makeConfig(),
                                                        mContext->groupDataProvider, mContext->fabricTable,
                                                        mContext->testEventTriggerDelegate);
                });
            }
            RegisterAlias("closure", "closure-simulated");
            RegisterAlias("closure-no-ps-no-sp", "closure-no-ps-no-sp-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_CLOSURE_CONTROLLER)
        {
            RegisterCreator("closure-controller", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<ClosureController>(ClosureController::Config{
                    .bindingTable               = mContext->bindingTable,
                    .bindingManager             = mContext->bindingManager,
                    .platformManager            = mContext->platformManager,
                    .bindingHandler             = mContext->bindingHandler,
                    .withIdentifyClient         = true,
                    .withClosureDimensionClient = true,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_WATER_LEAK_DETECTOR)
        {
            RegisterCreator("water-leak-detector", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<BooleanStateSensor>(mContext->timerDelegate,
                                                      Span<const DataModel::DeviceTypeEntry>(&Device::Type::kWaterLeakDetector, 1));
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_OCCUPANCY_SENSOR)
        {
            RegisterCreator("occupancy-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingOccupancySensor>(mContext->timerDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_COLOR_DIMMER_SWITCH)
        {
            RegisterCreator("color-dimmer-switch", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<ColorDimmerSwitch>(ColorDimmerSwitch::Config{
                    .timerDelegate   = mContext->timerDelegate,
                    .platformManager = mContext->platformManager,
                    .bindingTable    = mContext->bindingTable,
                    .bindingManager  = mContext->bindingManager,
                    .bindingHandler  = mContext->bindingHandler,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT)
        {
            RegisterCreator("color-temperature-light", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingColorTemperatureLight>(LoggingColorTemperatureLight::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .fabricTable       = mContext->fabricTable,
                    .timerDelegate     = mContext->timerDelegate,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_CONTACT_SENSOR)
        {
            RegisterCreator("contact-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<BooleanStateSensor>(mContext->timerDelegate,
                                                      Span<const DataModel::DeviceTypeEntry>(&Device::Type::kContactSensor, 1));
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_CONTROL_BRIDGE)
        {
            RegisterCreator("control-bridge", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<ControlBridge>(ControlBridge::Config{
                    .timerDelegate                    = mContext->timerDelegate,
                    .bindingTable                     = mContext->bindingTable,
                    .bindingManager                   = mContext->bindingManager,
                    .platformManager                  = mContext->platformManager,
                    .bindingHandler                   = mContext->bindingHandler,
                    .withIlluminanceMeasurementClient = true,
                    .withOccupancySensingClient       = true,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_COOKTOP)
        {
            RegisterCreator("cooktop", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingCooktop>(mContext->timerDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DEVICE_ENERGY_MANAGEMENT)
        {
            RegisterCreator("device-energy-management", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<EnergyManagement>(
                    EnergyManagement::Context{
                        .timerDelegate            = mContext->timerDelegate,
                        .testEventTriggerDelegate = mContext->testEventTriggerDelegate,
                    },
                    EnergyManagement::Config{
                        .featureFlags = BitMask<EnergyManagement::Feature>(EnergyManagement::Feature::kPowerAdjustment),
                    });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DIMMABLE_LIGHT)
        {
            RegisterCreator("dimmable-light", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingDimmableLight>(
                    LoggingDimmableLight::Context{
                        .groupDataProvider = mContext->groupDataProvider,
                        .fabricTable       = mContext->fabricTable,
                        .timerDelegate     = mContext->timerDelegate,
                        .identifyDelegate  = mContext->identifyDelegate,

                    },
                    DimmableLoad::Config{ .levelControl = DimmableLoad::LevelControlConfig::CiPicsDefaults() });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DIMMABLE_PLUG_IN_UNIT)
        {
            RegisterCreator("dimmable-plug-in-unit", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingDimmablePlugInUnit>(
                    LoggingDimmablePlugInUnit::Context{
                        .groupDataProvider = mContext->groupDataProvider,
                        .fabricTable       = mContext->fabricTable,
                        .timerDelegate     = mContext->timerDelegate,
                        .identifyDelegate  = mContext->identifyDelegate,
                    },
                    LoggingDimmablePlugInUnit::Config{ .levelControl = DimmableLoad::LevelControlConfig::CiPicsDefaults() });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DIMMER_SWITCH)
        {
            RegisterCreator("dimmer-switch", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<DimmerSwitch>(DimmerSwitch::Config{
                    .timerDelegate   = mContext->timerDelegate,
                    .platformManager = mContext->platformManager,
                    .bindingTable    = mContext->bindingTable,
                    .bindingManager  = mContext->bindingManager,
                    .bindingHandler  = mContext->bindingHandler,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DISHWASHER)
        {
            RegisterCreator("dishwasher-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<EmulatedDishwasher>(EmulatedDishwasher::Context{
                    .timerDelegate          = mContext->timerDelegate,
                    .diagnosticDataProvider = mContext->diagnosticDataProvider,
                });
            });
            RegisterAlias("dishwasher", "dishwasher-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT)
        {
            RegisterCreator("extended-color-light", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingExtendedColorLight>(LoggingExtendedColorLight::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .fabricTable       = mContext->fabricTable,
                    .timerDelegate     = mContext->timerDelegate,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_MOUNTED_DIMMABLE_LOAD_CONTROL)
        {
            RegisterCreator("mounted-dimmable-load-control", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingMountedDimmableLoadControl>(
                    LoggingMountedDimmableLoadControl::Context{
                        .groupDataProvider = mContext->groupDataProvider,
                        .fabricTable       = mContext->fabricTable,
                        .timerDelegate     = mContext->timerDelegate,
                        .identifyDelegate  = mContext->identifyDelegate,
                    },
                    LoggingMountedDimmableLoadControl::Config{ .levelControl =
                                                                   DimmableLoad::LevelControlConfig::CiPicsDefaults() });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DOOR_LOCK_CONTROLLER)
        {
            RegisterCreator("door-lock-controller", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<DoorLockController>(DoorLockController::Config{
                    .bindingTable               = mContext->bindingTable,
                    .bindingManager             = mContext->bindingManager,
                    .platformManager            = mContext->platformManager,
                    .bindingHandler             = mContext->bindingHandler,
                    .withGroupsClient           = true,
                    .withScenesManagementClient = true,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_DOORBELL)
        {
            RegisterCreator("doorbell", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<Doorbell>(Doorbell::Config{
                    .timerDelegate    = mContext->timerDelegate,
                    .platformManager  = mContext->platformManager,
                    .bindingTable     = mContext->bindingTable,
                    .bindingManager   = mContext->bindingManager,
                    .bindingHandler   = mContext->bindingHandler,
                    .identifyDelegate = mContext->identifyDelegate,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_MOUNTED_ON_OFF_CONTROL)
        {
            RegisterCreator("mounted-on-off-control", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingMountedOnOffControl>(LoggingMountedOnOffControl::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .fabricTable       = mContext->fabricTable,
                    .timerDelegate     = mContext->timerDelegate,
                    .identifyDelegate  = mContext->identifyDelegate,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_NETWORK_INFRASTRUCTURE_MANAGER)
        {
            RegisterCreator("network-infrastructure-manager-simulated", [this](const std::string & nodeLabel) {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedNetworkInfrastructureManager>(SimulatedNetworkInfrastructureManager::Context{
                    .timerDelegate     = mContext->timerDelegate,
                    .storage           = mContext->storageDelegate,
                    .platformManager   = mContext->platformManager,
                    .failSafeContext   = mContext->failSafeContext,
                    .breadcrumbTracker = mContext->breadcrumbTracker,
                    .nodeLabel         = nodeLabel,
                });
            });
            RegisterAlias("network-infrastructure-manager", "network-infrastructure-manager-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_ON_OFF_LIGHT)
        {
            RegisterCreator("on-off-light", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingOnOffLight>(LoggingOnOffLight::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .fabricTable       = mContext->fabricTable,
                    .timerDelegate     = mContext->timerDelegate,
                    .identifyDelegate  = mContext->identifyDelegate,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ON_OFF_LIGHT_SWITCH)
        {
            RegisterCreator("on-off-light-switch", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<OnOffLightSwitch>(OnOffLightSwitch::Config{
                    .timerDelegate   = mContext->timerDelegate,
                    .platformManager = mContext->platformManager,
                    .bindingTable    = mContext->bindingTable,
                    .bindingManager  = mContext->bindingManager,
                    .bindingHandler  = mContext->bindingHandler,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ON_OFF_PLUG_IN_UNIT)
        {
            RegisterCreator("on-off-plug-in-unit", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kTop to disambiguate from on-off-plug-with-sensors under wildcard allocation (*).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kPlugTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<LoggingOnOffPlugInUnit>(LoggingOnOffPlugInUnit::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .fabricTable       = mContext->fabricTable,
                    .timerDelegate     = mContext->timerDelegate,
                    .identifyDelegate  = mContext->identifyDelegate,
                    .tagList           = Span(&kPlugTag, 1),
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ON_OFF_PLUG_IN_UNIT && ALL_DEVICES_ENABLE_ELECTRICAL_SENSOR)
        {
            RegisterCreator("on-off-plug-with-sensors", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kBottom to disambiguate from on-off-plug-in-unit and electrical-sensor under wildcard
                // allocation (*).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kPlugWithSensorsTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
                };
                return MakeDevice<OnOffPlugWithSensors>(OnOffPlugWithSensors::Context{
                    .groupDataProvider = mContext->groupDataProvider,
                    .fabricTable       = mContext->fabricTable,
                    .timerDelegate     = mContext->timerDelegate,
                    .identifyDelegate  = mContext->identifyDelegate,
                    .tagList           = Span(&kPlugWithSensorsTag, 1),
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ON_OFF_SENSOR)
        {
            RegisterCreator("on-off-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<OnOffSensor>(
                    OnOffSensor::Context{
                        .timerDelegate   = mContext->timerDelegate,
                        .platformManager = mContext->platformManager,
                        .bindingTable    = mContext->bindingTable,
                        .bindingManager  = mContext->bindingManager,
                        .bindingHandler  = mContext->bindingHandler,
                    },
                    mContext->identifyDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ROOM_AIR_CONDITIONER)
        {
            RegisterCreator("room-air-conditioner", [this]() {
                VerifyOrDie(mContext.has_value());
                // Distinguish the two RAC variants when both are included by --device '*'.
                const EndpointComposition::SemanticTag tag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<LoggingRoomAirConditioner>(mContext->timerDelegate, mContext->fabricTable, tag);
            });
            RegisterCreator("room-air-conditioner-with-sensors", [this]() {
                VerifyOrDie(mContext.has_value());
                const EndpointComposition::SemanticTag tag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
                };
                return MakeDevice<LoggingRoomAirConditionerWithSensors>(mContext->timerDelegate, mContext->fabricTable, tag);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_SPEAKER)
        {
            RegisterCreator("speaker", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingSpeaker>(LoggingSpeaker::Context{ .timerDelegate = mContext->timerDelegate });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_OVEN)
        {
            RegisterCreator("oven", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kTop to disambiguate from oven-2 under wildcard allocation (*).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kOvenTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<LoggingOven>(mContext->timerDelegate,
                                               LoggingOven::Config{
                                                   .cavityCount = 1,
                                                   .tagList     = Span(&kOvenTag, 1),
                                               });
            });
            RegisterCreator("oven-2", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kBottom to disambiguate from oven (see comment above).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kOven2Tag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
                };
                return MakeDevice<LoggingOven>(mContext->timerDelegate,
                                               LoggingOven::Config{
                                                   .cavityCount = 2,
                                                   .tagList     = Span(&kOven2Tag, 1),
                                               });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_REFRIGERATOR)
        {
            RegisterCreator("refrigerator", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kTop to disambiguate from refrigerator-2 under wildcard allocation (*).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kRefrigeratorTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<LoggingRefrigerator>(mContext->timerDelegate,
                                                       LoggingRefrigerator::Config{
                                                           .tagList = Span(&kRefrigeratorTag, 1),
                                                       });
            });
            RegisterCreator("refrigerator-2", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kBottom to disambiguate from refrigerator (see comment above).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kRefrigerator2Tag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
                };
                return MakeDevice<LoggingRefrigerator>(mContext->timerDelegate,
                                                       LoggingRefrigerator::Config{
                                                           .cabinetCount = 2,
                                                           .tagList      = Span(&kRefrigerator2Tag, 1),
                                                       });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_SOIL_SENSOR)
        {
            static const auto GetDefaultSoilMoistureLimits = []() {
                static const Clusters::Globals::Structs::MeasurementAccuracyRangeStruct::Type
                    kDefaultSoilMoistureMeasurementLimitsAccuracyRange[] = {
                        { .rangeMin = 0, .rangeMax = 100, .percentMax = chip::MakeOptional(static_cast<chip::Percent100ths>(10)) }
                    };

                const Clusters::SoilMeasurement::Attributes::SoilMoistureMeasurementLimits::TypeInfo::Type
                    kDefaultSoilMoistureMeasurementLimits = {
                        .measurementType  = Clusters::Globals::MeasurementTypeEnum::kSoilMoisture,
                        .measured         = true,
                        .minMeasuredValue = 0,
                        .maxMeasuredValue = 100,
                        .accuracyRanges   = DataModel::List<const Clusters::Globals::Structs::MeasurementAccuracyRangeStruct::Type>(
                            kDefaultSoilMoistureMeasurementLimitsAccuracyRange),
                    };
                return kDefaultSoilMoistureMeasurementLimits;
            };

            static constexpr Clusters::TemperatureMeasurementCluster::StartupConfiguration kDefaultSoilTemperatureConfig = {
                .minMeasuredValue = DataModel::MakeNullable<int16_t>(-1000), // -10.00 °C
                .maxMeasuredValue = DataModel::MakeNullable<int16_t>(5000),  // +50.00 °C
                .tolerance        = 0,
            };

            static const Clusters::Globals::Structs::SemanticTagStruct::Type kSoilSensorTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kSoilSensorSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("soil-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<SoilSensor>(Span(&kSoilSensorTag, 1), mContext->timerDelegate,
                                                      GetDefaultSoilMoistureLimits(), kDefaultSoilTemperatureConfig);
            });
            RegisterCreator("soil-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<IncreasingMoistureSoilSensor>(Span(&kSoilSensorSimulatedTag, 1), mContext->timerDelegate,
                                                                        GetDefaultSoilMoistureLimits(),
                                                                        kDefaultSoilTemperatureConfig);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_SOLAR_POWER)
        {
            for (const auto & variant : SolarPowerVariants())
            {
                RegisterCreator(variant.name, [this, makeConfig = variant.makeConfig]() {
                    VerifyOrDie(mContext.has_value());
                    return MakeDevice<SimulatedSolarPower>(
                        SimulatedSolarPower::Context{
                            .timerDelegate            = mContext->timerDelegate,
                            .testEventTriggerDelegate = mContext->testEventTriggerDelegate,
                            .fabricTable              = mContext->fabricTable,
                            .deviceInfoProvider       = mContext->deviceInfoProvider,
                        },
                        makeConfig());
                });
            }
        }
        if constexpr (ALL_DEVICES_ENABLE_TEMPERATURE_SENSOR)
        {
            static const Clusters::TemperatureMeasurementCluster::StartupConfiguration kDefaultTemperatureConfig = {
                .minMeasuredValue = DataModel::MakeNullable<int16_t>(-1000), // -10.00 °C
                .maxMeasuredValue = DataModel::MakeNullable<int16_t>(5000),  // +50.00 °C
                .tolerance        = 50,                                      // 0.50 °C
            };
            static const auto kDefaultTemperatureOptionalAttributes = []() {
                Clusters::TemperatureMeasurementCluster::OptionalAttributeSet optionalAttributes;
                optionalAttributes.Set<Clusters::TemperatureMeasurement::Attributes::Tolerance::Id>();
                return optionalAttributes;
            }();

            static const Clusters::Globals::Structs::SemanticTagStruct::Type kTemperatureSensorTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kTemperatureSensorSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("temperature-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<TemperatureSensor>(Span(&kTemperatureSensorTag, 1), mContext->timerDelegate,
                                                             kDefaultTemperatureConfig, kDefaultTemperatureOptionalAttributes);
            });
            RegisterCreator("temperature-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<IncreasingTemperatureSensor>(Span(&kTemperatureSensorSimulatedTag, 1),
                                                                       mContext->timerDelegate, kDefaultTemperatureConfig,
                                                                       kDefaultTemperatureOptionalAttributes);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_THERMOSTAT)
        {
            RegisterCreator("thermostat", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingThermostat>(LoggingThermostat::Context{
                    .fabricTable       = mContext->fabricTable,
                    .groupDataProvider = mContext->groupDataProvider,
                    .timerDelegate     = mContext->timerDelegate,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_THERMOSTAT_CONTROLLER)
        {
            RegisterCreator("thermostat-controller", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<ThermostatController>(ThermostatController::Config{
                    .bindingTable               = mContext->bindingTable,
                    .bindingManager             = mContext->bindingManager,
                    .platformManager            = mContext->platformManager,
                    .bindingHandler             = mContext->bindingHandler,
                    .withIdentifyClient         = true,
                    .withGroupsClient           = true,
                    .withScenesManagementClient = true,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_THREAD_BORDER_ROUTER)
        {
            RegisterCreator("thread-border-router-simulated", [this](const std::string & nodeLabel) {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedThreadBorderRouter>(SimulatedThreadBorderRouter::Context{
                    .timerDelegate     = mContext->timerDelegate,
                    .storage           = mContext->storageDelegate,
                    .platformManager   = mContext->platformManager,
                    .failSafeContext   = mContext->failSafeContext,
                    .breadcrumbTracker = mContext->breadcrumbTracker,
                    .nodeLabel         = nodeLabel,
                });
            });
            RegisterAlias("thread-border-router", "thread-border-router-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_ELECTRICAL_ENERGY_TARIFF)
        {
            RegisterCreator("electrical-energy-tariff", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedElectricalEnergyTariff>();
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ELECTRICAL_SENSOR)
        {
            RegisterCreator("electrical-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kTop to disambiguate from on-off-plug-with-sensors under wildcard allocation (*).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kElectricalSensorTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<SimulatedElectricalSensor>(mContext->timerDelegate, mContext->testEventTriggerDelegate,
                                                             Span(&kElectricalSensorTag, 1));
            });
            RegisterAlias("electrical-sensor", "electrical-sensor-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_ELECTRICAL_SURGE_PROTECTOR)
        {
            RegisterCreator("electrical-surge-protector", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedElectricalSurgeProtector>(SimulatedElectricalSurgeProtector::Context{
                    .timerDelegate            = mContext->timerDelegate,
                    .testEventTriggerDelegate = mContext->testEventTriggerDelegate,
                    .identifyDelegate         = mContext->identifyDelegate,
                    .fabricTable              = mContext->fabricTable,
                    .deviceInfoProvider       = mContext->deviceInfoProvider,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_EXTRACTOR_HOOD)
        {
            RegisterCreator("extractor-hood", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingExtractorHood>(LoggingExtractorHood::Context{
                    .groupDataProvider    = mContext->groupDataProvider,
                    .timerDelegate        = mContext->timerDelegate,
                    .includeOnOffCluster  = false,
                    .includeGroupsCluster = false,
                    .fanControl =
                        FanLoad::FanControlConfig{
                            .fanModeSequence = Clusters::FanControl::FanModeSequenceEnum::kOffLowHigh,
                            .speedMax        = 10,
                            .step            = true,
                        },
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_IRRIGATION_SYSTEM)
        {
            RegisterCreator("irrigation-system", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingIrrigationSystem>(mContext->timerDelegate, LoggingIrrigationSystem::ValveConfiguration());
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_FAN)
        {
            RegisterCreator("fan", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kTop to disambiguate from fan-no-onoff under wildcard allocation (*).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kFanTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
                };
                return MakeDevice<LoggingFan>(FanLoad::Context{
                    .groupDataProvider   = mContext->groupDataProvider,
                    .timerDelegate       = mContext->timerDelegate,
                    .includeOnOffCluster = true,
                    .fanControl          = FanLoad::FanControlConfig::Defaults(),
                    .tagList             = Span(&kFanTag, 1),
                });
            });
            RegisterCreator("fan-no-onoff", [this]() {
                VerifyOrDie(mContext.has_value());
                // Tagged with PositionTag::kBottom to disambiguate from fan (see comments above).
                static const Clusters::Globals::Structs::SemanticTagStruct::Type kFanNoOnOffTag = {
                    .mfgCode     = DataModel::NullNullable,
                    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
                };
                return MakeDevice<LoggingFan>(FanLoad::Context{
                    .groupDataProvider   = mContext->groupDataProvider,
                    .timerDelegate       = mContext->timerDelegate,
                    .includeOnOffCluster = false,
                    .fanControl          = FanLoad::FanControlConfig::Defaults(),
                    .tagList             = Span(&kFanNoOnOffTag, 1),
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_GENERIC_SWITCH)
        {
            RegisterCreator("generic-switch", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<GenericSwitch>(mContext->timerDelegate);
            });
        }

        if constexpr (ALL_DEVICES_ENABLE_PROXIMITY_RANGER)
        {
            RegisterCreator("proximity-ranger", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingProximityRanger>(mContext->timerDelegate, mContext->storageDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_PUMP_CONTROLLER)
        {
            RegisterCreator("pump-controller", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<PumpController>(PumpController::Config{
                    .timerDelegate                    = mContext->timerDelegate,
                    .bindingTable                     = mContext->bindingTable,
                    .bindingManager                   = mContext->bindingManager,
                    .platformManager                  = mContext->platformManager,
                    .bindingHandler                   = mContext->bindingHandler,
                    .withIdentifyClient               = true,
                    .withGroupsClient                 = true,
                    .withLevelControlClient           = true,
                    .withScenesManagementClient       = true,
                    .withTemperatureMeasurementClient = true,
                    .withPressureMeasurementClient    = true,
                    .withFlowMeasurementClient        = true,
                });
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_POWER_SOURCE)
        {
            // Note: PositionTag::kMiddle is reserved below for smoke-co-alarm's sibling BatteryPowerSource
            // so all top-level Power Source endpoints remain distinct under wildcard allocation (*).
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kPowerSourceTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kPowerSourceSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("power-source", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<BatteryPowerSource>(Span(&kPowerSourceTag, 1), mContext->timerDelegate);
            });
            RegisterCreator("power-source-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<DecreasingBatteryPowerSource>(Span(&kPowerSourceSimulatedTag, 1),
                                                                        mContext->timerDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_SMOKE_CO_ALARM)
        {
            // Disambiguates the sibling BatteryPowerSource endpoint from power-source (kTop) and
            // power-source-simulated (kBottom) above under wildcard allocation (*).
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kSmokeCoPowerSourceTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kMiddle),
            };

            RegisterCreator("smoke-co-alarm", [this]() {
                VerifyOrDie(mContext.has_value());
                // Combined smoke + CO alarm exposing every optional attribute and both concentration measurement clusters,
                // to showcase the device type's full surface.
                // 2126-01-01 00:00:00 UTC in Matter epoch seconds (matches smco-stub.cpp and TC_SMOKECO_2_1).
                constexpr uint32_t kExampleExpiryDate = 3976214400;
                SmokeCoAlarm::Config config;
                config.alarmConfig
                    .WithSmokeAlarm({
                        .withContaminationState = true,
                        .sensitivityLevel       = Clusters::SmokeCoAlarm::SensitivityEnum::kStandard,
                    })
                    .WithCOAlarm()
                    .WithDeviceMuted()
                    .WithInterconnectSmokeAlarm()
                    .WithInterconnectCOAlarm()
                    .WithExpiryDate(kExampleExpiryDate)
                    .WithUnmounted();
                config
                    .WithCoConcentration({
                        .features = BitFlags<Clusters::ConcentrationMeasurement::Feature>(
                            Clusters::ConcentrationMeasurement::Feature::kNumericMeasurement,
                            Clusters::ConcentrationMeasurement::Feature::kLevelIndication),
                        .medium = Clusters::ConcentrationMeasurement::MeasurementMediumEnum::kAir,
                        .unit   = Clusters::ConcentrationMeasurement::MeasurementUnitEnum::kPpm,
                    })
                    .WithSmokeConcentration({
                        .features = BitFlags<Clusters::ConcentrationMeasurement::Feature>(
                            Clusters::ConcentrationMeasurement::Feature::kNumericMeasurement,
                            Clusters::ConcentrationMeasurement::Feature::kLevelIndication),
                        .medium = Clusters::ConcentrationMeasurement::MeasurementMediumEnum::kAir,
                        .unit   = Clusters::ConcentrationMeasurement::MeasurementUnitEnum::kPcft,
                    });
                return MakeDevice<LoggingOnlySmokeCoAlarm>(mContext->timerDelegate, config, Span(&kSmokeCoPowerSourceTag, 1));
            });
        }

        if constexpr (ALL_DEVICES_ENABLE_RAIN_SENSOR)
        {
            RegisterCreator("rain-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<BooleanStateSensor>(mContext->timerDelegate,
                                                      Span<const DataModel::DeviceTypeEntry>(&Device::Type::kRainSensor, 1));
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_WATER_FREEZE_DETECTOR)
        {
            RegisterCreator("water-freeze-detector", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<BooleanStateSensor>(
                    mContext->timerDelegate, Span<const DataModel::DeviceTypeEntry>(&Device::Type::kWaterFreezeDetector, 1));
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_WATER_HEATER)
        {
            RegisterCreator("water-heater", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedWaterHeater>(mContext->timerDelegate, mContext->fabricTable,
                                                        mContext->diagnosticDataProvider);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_WATER_VALVE)
        {
            RegisterCreator("water-valve", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingWaterValve>(mContext->timerDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_HEAT_PUMP)
        {
            // Tagged with distinct Position tags to disambiguate the two variants under wildcard allocation (*).
            static const EndpointComposition::SemanticTag kHeatPumpTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const EndpointComposition::SemanticTag kHeatPumpThermostatClientTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };
            auto makeHeatPump = [this](SimulatedHeatPump::ThermostatControl thermostatControl,
                                       const EndpointComposition::SemanticTag & tag) {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<SimulatedHeatPump>(Span(&tag, 1),
                                                             SimulatedHeatPump::Context{
                                                                 .timerDelegate            = mContext->timerDelegate,
                                                                 .testEventTriggerDelegate = mContext->testEventTriggerDelegate,
                                                                 .identifyDelegate         = mContext->identifyDelegate,
                                                                 .fabricTable              = mContext->fabricTable,
                                                                 .deviceInfoProvider       = mContext->deviceInfoProvider,
                                                                 .groupDataProvider        = mContext->groupDataProvider,
                                                                 .platformManager          = mContext->platformManager,
                                                                 .bindingTable             = mContext->bindingTable,
                                                                 .bindingManager           = mContext->bindingManager,
                                                                 .bindingHandler           = mContext->bindingHandler,
                                                             },
                                                             thermostatControl);
            };
            RegisterCreator("heat-pump", [makeHeatPump]() {
                return makeHeatPump(SimulatedHeatPump::ThermostatControl::kThermostatEndpoint, kHeatPumpTag);
            });
            RegisterCreator("heat-pump-thermostat-client", [makeHeatPump]() {
                return makeHeatPump(SimulatedHeatPump::ThermostatControl::kThermostatClient, kHeatPumpThermostatClientTag);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_HUMIDITY_CONDITIONER)
        {
            RegisterCreator("humidity-conditioner", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<LoggingHumidityConditioner>(mContext->timerDelegate, mContext->testEventTriggerDelegate);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_HUMIDITY_SENSOR)
        {
            static const Clusters::RelativeHumidityMeasurementCluster::Config kDefaultHumidityConfig = []() {
                Clusters::RelativeHumidityMeasurementCluster::Config config;
                config.minMeasuredValue = DataModel::MakeNullable<uint16_t>(0);
                config.maxMeasuredValue = DataModel::MakeNullable<uint16_t>(10000);
                config.WithTolerance(100);
                return config;
            }();

            static const Clusters::Globals::Structs::SemanticTagStruct::Type kHumiditySensorTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kHumiditySensorSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("humidity-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<HumiditySensor>(Span(&kHumiditySensorTag, 1), mContext->timerDelegate,
                                                          kDefaultHumidityConfig);
            });
            RegisterCreator("humidity-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<IncreasingHumiditySensor>(Span(&kHumiditySensorSimulatedTag, 1), mContext->timerDelegate,
                                                                    kDefaultHumidityConfig);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_LAUNDRY_DRYER)
        {
            RegisterCreator("laundry-dryer-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<EmulatedLaundryDryer>(mContext->timerDelegate);
            });
            RegisterAlias("laundry-dryer", "laundry-dryer-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_LAUNDRY_WASHER)
        {
            RegisterCreator("laundry-washer-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<EmulatedLaundryWasher>(EmulatedLaundryWasher::Context{
                    .timerDelegate          = mContext->timerDelegate,
                    .diagnosticDataProvider = mContext->diagnosticDataProvider,
                });
            });
            RegisterAlias("laundry-washer", "laundry-washer-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_LIGHT_SENSOR)
        {
            static const Clusters::IlluminanceMeasurementCluster::StartupConfiguration kDefaultLightConfig = {
                .minMeasuredValue = DataModel::MakeNullable<uint16_t>(1),
                .maxMeasuredValue = DataModel::MakeNullable<uint16_t>(10000),
                .tolerance        = 100,
                .lightSensorType  = DataModel::MakeNullable<Clusters::IlluminanceMeasurement::LightSensorTypeEnum>(
                    Clusters::IlluminanceMeasurement::LightSensorTypeEnum::kPhotodiode),
            };
            static const auto kDefaultLightOptionalAttributes = []() {
                Clusters::IlluminanceMeasurementCluster::OptionalAttributeSet optionalAttributes;
                optionalAttributes.Set<Clusters::IlluminanceMeasurement::Attributes::Tolerance::Id>();
                optionalAttributes.Set<Clusters::IlluminanceMeasurement::Attributes::LightSensorType::Id>();
                return optionalAttributes;
            }();

            static const Clusters::Globals::Structs::SemanticTagStruct::Type kLightSensorTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kLightSensorSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("light-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<LightSensor>(Span(&kLightSensorTag, 1), mContext->timerDelegate, kDefaultLightConfig,
                                                       kDefaultLightOptionalAttributes);
            });
            RegisterCreator("light-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<IncreasingLightSensor>(Span(&kLightSensorSimulatedTag, 1), mContext->timerDelegate,
                                                                 kDefaultLightConfig, kDefaultLightOptionalAttributes);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_MICROWAVE_OVEN)
        {
            RegisterCreator("microwave-oven-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<EmulatedMicrowaveOven>(EmulatedMicrowaveOven::Context{
                    .timerDelegate          = mContext->timerDelegate,
                    .diagnosticDataProvider = mContext->diagnosticDataProvider,
                });
            });
            RegisterAlias("microwave-oven", "microwave-oven-simulated");
        }
        if constexpr (ALL_DEVICES_ENABLE_MODE_SELECT)
        {
            RegisterCreator("mode-select", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedModeSelect>(mContext->diagnosticDataProvider);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_PRESSURE_SENSOR)
        {
            static const Clusters::PressureMeasurementCluster::Config kDefaultPressureConfig = []() {
                Clusters::PressureMeasurementCluster::Config config;
                config.minMeasuredValue = DataModel::MakeNullable<int16_t>(0);
                config.maxMeasuredValue = DataModel::MakeNullable<int16_t>(10000);
                config.WithTolerance(10);
                return config;
            }();

            static const Clusters::Globals::Structs::SemanticTagStruct::Type kPressureSensorTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kPressureSensorSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("pressure-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<PressureSensor>(Span(&kPressureSensorTag, 1), mContext->timerDelegate,
                                                          kDefaultPressureConfig);
            });
            RegisterCreator("pressure-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<IncreasingPressureSensor>(Span(&kPressureSensorSimulatedTag, 1), mContext->timerDelegate,
                                                                    kDefaultPressureConfig);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_FLOW_SENSOR)
        {
            static const Clusters::FlowMeasurementCluster::Config kDefaultFlowConfig = []() {
                Clusters::FlowMeasurementCluster::Config config;
                config.minMeasuredValue = DataModel::MakeNullable<uint16_t>(0);
                config.maxMeasuredValue = DataModel::MakeNullable<uint16_t>(10000);
                config.WithTolerance(10);
                return config;
            }();

            static const Clusters::Globals::Structs::SemanticTagStruct::Type kFlowSensorTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kTop),
            };
            static const Clusters::Globals::Structs::SemanticTagStruct::Type kFlowSensorSimulatedTag = {
                .mfgCode     = DataModel::NullNullable,
                .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
                .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kBottom),
            };

            RegisterCreator("flow-sensor", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<FlowSensor>(Span(&kFlowSensorTag, 1), mContext->timerDelegate, kDefaultFlowConfig);
            });
            RegisterCreator("flow-sensor-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDeviceWithTags<IncreasingFlowSensor>(Span(&kFlowSensorSimulatedTag, 1), mContext->timerDelegate,
                                                                kDefaultFlowConfig);
            });
        }
        if constexpr (ALL_DEVICES_ENABLE_ROBOTIC_VACUUM_CLEANER)
        {
            RegisterCreator("robotic-vacuum-cleaner-simulated", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<SimulatedRoboticVacuumCleaner>(SimulatedRoboticVacuumCleaner::Context{
                    .timerDelegate          = mContext->timerDelegate,
                    .identifyDelegate       = mContext->identifyDelegate,
                    .diagnosticDataProvider = mContext->diagnosticDataProvider,
                });
            });
            RegisterAlias("robotic-vacuum-cleaner", "robotic-vacuum-cleaner-simulated");
        }

        if constexpr (ALL_DEVICES_ENABLE_WINDOW_COVERING)
        {
            for (const auto & variant : WindowCoveringVariants())
            {
                RegisterCreator(variant.name, [this, makeConfig = variant.makeConfig]() {
                    VerifyOrDie(mContext.has_value());
                    return MakeDevice<SimulatedWindowCovering>(
                        WindowCovering::Context{ .timerDelegate = mContext->timerDelegate },
                        SimulatedWindowCovering::Context{ .groupDataProvider = mContext->groupDataProvider }, makeConfig());
                });
            }
            RegisterAlias("window-covering-simulated", "window-covering");
        }

        if constexpr (ALL_DEVICES_ENABLE_WINDOW_COVERING_CONTROLLER)
        {
            RegisterCreator("window-covering-controller", [this]() {
                VerifyOrDie(mContext.has_value());
                return MakeDevice<WindowCoveringController>(WindowCoveringController::Config{
                    .bindingTable       = mContext->bindingTable,
                    .bindingManager     = mContext->bindingManager,
                    .platformManager    = mContext->platformManager,
                    .bindingHandler     = mContext->bindingHandler,
                    .timerDelegate      = mContext->timerDelegate,
                    .withIdentifyServer = true,
                    .withIdentifyClient = true,
                });
            });
        }

        // at least one device type MUST be enabled
        VerifyOrDie(!mRegistry.empty());
    }
};

using NoHooksDeviceFactory = DeviceFactory<>;

} // namespace chip::app
