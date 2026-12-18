# Copyright (c) 2021-2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

from builders.ameba import AmebaApp, AmebaBoard, AmebaBuilder
from builders.android import AndroidApp, AndroidBoard, AndroidBuilder
from builders.asr import ASRApp, ASRBoard, ASRBuilder
from builders.bouffalolab import BouffalolabApp, BouffalolabBoard, BouffalolabBuilder, BouffalolabThreadType
from builders.cc32xx import cc32xxApp, cc32xxBuilder
from builders.cyw30739 import Cyw30739App, Cyw30739Board, Cyw30739Builder
from builders.efr32 import Efr32App, Efr32Board, Efr32Builder
from builders.esp32 import Esp32App, Esp32Board, Esp32Builder
from builders.esp32_zephyr import Esp32ZephyrApp, Esp32ZephyrBoard, Esp32ZephyrBuilder
from builders.genio import GenioApp, GenioBuilder
from builders.host import HostApp, HostBoard, HostBuilder, HostCryptoLibrary, HostFuzzingType
from builders.imx import IMXApp, IMXBuilder
from builders.infineon import InfineonApp, InfineonBoard, InfineonBuilder
from builders.nrf import NrfApp, NrfBoard, NrfConnectBuilder
from builders.nuttx import NuttXApp, NuttXBoard, NuttXBuilder
from builders.nxp import NxpApp, NxpBoard, NxpBoardVariant, NxpBuilder, NxpBuildSystem, NxpLogLevel, NxpOsUsed
from builders.qpg import QpgApp, QpgBoard, QpgBuilder
from builders.realtek import RealtekApp, RealtekBoard, RealtekBuilder
from builders.stm32 import stm32App, stm32Board, stm32Builder
from builders.telink import TelinkApp, TelinkBoard, TelinkBuilder, TelinkLogLevel
from builders.ti import TIApp, TIBoard, TIBuilder
from builders.tizen import TizenApp, TizenBoard, TizenBuilder

from .target import BuildTarget, TargetPart

# IMPORTANT: Keep list in sync with:
#   - enabled_devices.cmake
#   - enabled_devices.gni
#   - enabled_devices_config.h.in
# in all-devices: examples/all-devices-app/all-devices-common/devices
_ALL_DEVICES_APP_DEVICES = [
    # keep-sorted: start
    'aggregator',
    'air-purifier',
    'air-quality-sensor',
    'ambient-context-sensor',
    'basic-video-player',
    'battery-storage',
    'bridged-node',
    'chime',
    'closure',
    'closure-controller',
    'color-dimmer-switch',
    'color-temperature-light',
    'contact-sensor',
    'cooktop',
    'device-energy-management',
    'dimmable-light',
    'dimmable-plug-in-unit',
    'dimmer-switch',
    'dishwasher',
    'doorbell',
    'electrical-energy-tariff',
    'electrical-sensor',
    'electrical-surge-protector',
    'extended-color-light',
    'extractor-hood',
    'fan',
    'flow-sensor',
    'generic-switch',
    'heat-pump',
    'humidity-conditioner',
    'humidity-sensor',
    'irrigation-system',
    'laundry-dryer',
    'laundry-washer',
    'light-sensor',
    'microwave-oven',
    'mode-select',
    'mounted-dimmable-load-control',
    'mounted-on-off-control',
    'occupancy-sensor',
    'on-off-light',
    'on-off-light-switch',
    'on-off-plug-in-unit',
    'on-off-sensor',
    'oven',
    'power-source',
    'pressure-sensor',
    'proximity-ranger',
    'rain-sensor',
    'refrigerator',
    'robotic-vacuum-cleaner',
    'room-air-conditioner',
    'smoke-co-alarm',
    'soil-sensor',
    'solar-power',
    'speaker',
    'temperature-sensor',
    'thermostat',
    'thermostat-controller',
    'thread-border-router',
    'water-freeze-detector',
    'water-heater',
    'water-leak-detector',
    'water-valve',
    'window-covering',
    'window-covering-controller',
    # keep-sorted: end
]


def BuildHostTestRunnerTarget():
    target = BuildTarget(HostBoard.NATIVE.PlatformName(), HostBuilder)

    target.AppendFixedTargets([
        TargetPart(HostBoard.NATIVE.BoardName(), board=HostBoard.NATIVE),
    ])

    target.AppendFixedTargets([
        TargetPart('efr32-test-runner', app=HostApp.EFR32_TEST_RUNNER)
    ])

    target.AppendModifier('clang', use_clang=True)

    return target


def BuildHostFakeTarget():
    target = BuildTarget(HostBoard.NATIVE.PlatformName(), HostBuilder)

    target.AppendFixedTargets([
        TargetPart('fake', board=HostBoard.FAKE),
    ])

    target.AppendFixedTargets([
        TargetPart('tests', app=HostApp.TESTS),
    ])

    target.AppendModifier(
        "mbedtls", crypto_library=HostCryptoLibrary.MBEDTLS).ExceptIfRe('-(boringssl|psa)')
    target.AppendModifier(
        "boringssl", crypto_library=HostCryptoLibrary.BORINGSSL).ExceptIfRe('-(mbedtls|psa)')
    target.AppendModifier(
        "psa", crypto_library=HostCryptoLibrary.PSA).ExceptIfRe('-(boringssl|mbedtls)')
    target.AppendModifier("asan", use_asan=True).ExceptIfRe("-tsan")
    target.AppendModifier("tsan", use_tsan=True).ExceptIfRe("-asan")
    target.AppendModifier("ubsan", use_ubsan=True)
    target.AppendModifier("libfuzzer", fuzzing_type=HostFuzzingType.LIB_FUZZER).OnlyIfRe(
        "-clang").ExceptIfRe('-ossfuzz')
    target.AppendModifier("ossfuzz", pw_fuzz_libfuzzer_compat=True).OnlyIfRe("-pw-fuzztest")
    target.AppendModifier("pw-fuzztest", fuzzing_type=HostFuzzingType.PW_FUZZTEST).OnlyIfRe(
        "-clang").ExceptIfRe('-(libfuzzer|asan)')
    target.AppendModifier('coverage', use_coverage=True)
    target.AppendModifier('dmalloc', use_dmalloc=True)
    target.AppendModifier('clang', use_clang=True)

    return target


def BuildHostTarget():
    native_board_name = HostBoard.NATIVE.BoardName()
    cross_compile = (HostBoard.NATIVE.PlatformName() == 'linux') and (
        native_board_name != HostBoard.ARM64.BoardName())

    target = BuildTarget(HostBoard.NATIVE.PlatformName(), HostBuilder)

    board_parts = [
        TargetPart(native_board_name, board=HostBoard.NATIVE),
    ]

    if cross_compile:
        board_parts.append(TargetPart(
            'arm64', board=HostBoard.ARM64).OnlyIfRe('-(clang|nodeps)'))
        board_parts.append(TargetPart(
            'arm', board=HostBoard.ARM).OnlyIfRe('-(clang|nodeps)'))

    target.AppendFixedTargets(board_parts)

    # Add all the applications
    app_parts = [
        TargetPart('rpc-console',
                   app=HostApp.RPC_CONSOLE).OnlyIfRe(f'{native_board_name}-'),
        TargetPart('all-clusters', app=HostApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal', app=HostApp.ALL_CLUSTERS_MINIMAL),
        TargetPart('all-devices', app=HostApp.ALL_DEVICES_APP),
        TargetPart('chip-tool', app=HostApp.CHIP_TOOL),
        TargetPart('thermostat', app=HostApp.THERMOSTAT),
        # TODO: controllers depending on a datamodel is odd. For now fix compile dependencies on ember.
        TargetPart('java-matter-controller', app=HostApp.JAVA_MATTER_CONTROLLER),
        TargetPart('kotlin-matter-controller', app=HostApp.KOTLIN_MATTER_CONTROLLER),
        TargetPart('minmdns', app=HostApp.MIN_MDNS),
        TargetPart('light', app=HostApp.LIGHT),
        TargetPart('light-data-model-no-unique-id', app=HostApp.LIGHT_DATA_MODEL_NO_UNIQUE_ID),
        TargetPart('lock', app=HostApp.LOCK),
        TargetPart('shell', app=HostApp.SHELL),
        TargetPart('ota-provider', app=HostApp.OTA_PROVIDER, enable_ble=False),
        TargetPart('ota-requestor', app=HostApp.OTA_REQUESTOR,
                   enable_ble=False, enable_wifipaf=False),
        TargetPart('simulated-app1', app=HostApp.SIMULATED_APP1,
                   enable_ble=False, enable_wifipaf=False),
        TargetPart('simulated-app2', app=HostApp.SIMULATED_APP2,
                   enable_ble=False, enable_wifipaf=False),
        TargetPart('python-bindings', app=HostApp.PYTHON_BINDINGS),
        TargetPart('tv-app', app=HostApp.TV_APP),
        TargetPart('tv-casting-app', app=HostApp.TV_CASTING),
        TargetPart('bridge', app=HostApp.BRIDGE),
        TargetPart('fabric-admin', app=HostApp.FABRIC_ADMIN).OnlyIfRe("-rpc"),
        TargetPart('fabric-bridge', app=HostApp.FABRIC_BRIDGE).OnlyIfRe("-rpc"),
        TargetPart('fabric-sync', app=HostApp.FABRIC_SYNC),
        TargetPart('tests', app=HostApp.TESTS),
        TargetPart('chip-cert', app=HostApp.CERT_TOOL),
        TargetPart('address-resolve-tool', app=HostApp.ADDRESS_RESOLVE),
        TargetPart('contact-sensor', app=HostApp.CONTACT_SENSOR),
        TargetPart('electrical-protection', app=HostApp.ELECTRICAL_PROTECTION),
        TargetPart('microwave-oven', app=HostApp.MICROWAVE_OVEN),
        TargetPart('refrigerator', app=HostApp.REFRIGERATOR),
        TargetPart('lit-icd', app=HostApp.LIT_ICD),
        TargetPart('network-manager', app=HostApp.NETWORK_MANAGER),
        TargetPart('energy-gateway', app=HostApp.ENERGY_GATEWAY),
        TargetPart('water-heater', app=HostApp.WATER_HEATER),
        TargetPart('evse', app=HostApp.EVSE),
        TargetPart('water-leak-detector', app=HostApp.WATER_LEAK_DETECTOR),
        TargetPart('terms-and-conditions', app=HostApp.TERMS_AND_CONDITIONS),
        TargetPart('camera', app=HostApp.CAMERA),
        TargetPart('camera-controller', app=HostApp.CAMERA_CONTROLLER),
        TargetPart('jf-control-app', app=HostApp.JF_CONTROL),
        TargetPart('jf-admin-app', app=HostApp.JF_ADMIN),
        TargetPart('closure', app=HostApp.CLOSURE),
    ]

    # Single-device subset builds for all-devices-app.
    # Each modifier selects exactly one device; the binary is named example-device-app.
    # Multi-device subsets can be built directly with gn gen --args.
    for _device in _ALL_DEVICES_APP_DEVICES:
        app_parts.append(TargetPart(f'all-devices-{_device}', app=HostApp.ALL_DEVICES_APP, all_devices_enabled_devices=[_device]))

    if (HostBoard.NATIVE.PlatformName() == 'darwin'):
        app_parts.append(TargetPart('darwin-framework-tool',
                         app=HostApp.CHIP_TOOL_DARWIN))

    target.AppendFixedTargets(app_parts)

    target.AppendModifier('nodeps', enable_ble=False, enable_wifi=False, enable_thread=False,
                          crypto_library=HostCryptoLibrary.MBEDTLS, use_clang=True).ExceptIfRe('-(clang|noble|boringssl|mbedtls)')

    target.AppendModifier('nlfaultinject', use_nl_fault_injection=True)
    target.AppendModifier('platform-mdns', use_platform_mdns=True)
    target.AppendModifier('minmdns-verbose', minmdns_high_verbosity=True)
    target.AppendModifier('libnl', minmdns_address_policy="libnl")
    target.AppendModifier(
        'same-event-loop', separate_event_loop=False).OnlyIfRe('-(chip-tool|darwin-framework-tool)')
    target.AppendModifier(
        'no-interactive', interactive_mode=False).OnlyIfRe('-chip-tool')
    target.AppendModifier("ipv6only", enable_ipv4=False)
    target.AppendModifier("no-groupcast", enable_groupcast=False)
    target.AppendModifier("no-ble", enable_ble=False)
    target.AppendModifier("no-wifipaf", enable_wifipaf=False)
    target.AppendModifier("no-wifi", enable_wifi=False)
    target.AppendModifier("no-thread", enable_thread=False)
    target.AppendModifier("openthread-endpoint", openthread_endpoint=True)
    target.AppendModifier("otns", enable_otns=True).OnlyIfRe('-openthread-endpoint')
    target.AppendModifier('nfc-commission', chip_enable_nfc_based_commissioning=True)
    target.AppendModifier('no-shell', disable_shell=True)
    target.AppendModifier(
        "mbedtls", crypto_library=HostCryptoLibrary.MBEDTLS).ExceptIfRe('-(boringssl|psa)')
    target.AppendModifier(
        "boringssl", crypto_library=HostCryptoLibrary.BORINGSSL).ExceptIfRe('-(mbedtls|psa)')
    target.AppendModifier(
        "psa", crypto_library=HostCryptoLibrary.PSA).ExceptIfRe('-(boringssl|mbedtls)')
    target.AppendModifier("asan", use_asan=True).ExceptIfRe("-tsan")
    target.AppendModifier("tsan", use_tsan=True).ExceptIfRe("-asan")
    target.AppendModifier("ubsan", use_ubsan=True)
    target.AppendModifier("msan", use_msan=True).OnlyIfRe("-clang").OnlyIfRe("-x64").ExceptIfRe(
        "-(asan|tsan|ubsan|ossfuzz)")
    target.AppendModifier("libfuzzer", fuzzing_type=HostFuzzingType.LIB_FUZZER).OnlyIfRe(
        "-clang").ExceptIfRe('-ossfuzz')
    target.AppendModifier("ossfuzz", pw_fuzz_libfuzzer_compat=True).OnlyIfRe("-pw-fuzztest")
    target.AppendModifier("pw-fuzztest", fuzzing_type=HostFuzzingType.PW_FUZZTEST).OnlyIfRe(
        "-clang").ExceptIfRe('-(libfuzzer|asan)')
    target.AppendModifier('coverage', use_coverage=True)
    target.AppendModifier('dmalloc', use_dmalloc=True)
    target.AppendModifier('clang', use_clang=True)
    target.AppendModifier('test', extra_tests=True)
    target.AppendModifier('rpc', enable_rpcs=True)
    target.AppendModifier('with-ui', imgui_ui=True)
    target.AppendModifier('evse-test-event', enable_test_event_triggers=['EVSE']).OnlyIfRe('-evse')
    target.AppendModifier('enable-dnssd-tests', enable_dnssd_tests=True).OnlyIfRe('-tests')
    target.AppendModifier('disable-dnssd-tests', enable_dnssd_tests=False).OnlyIfRe('-tests')
    target.AppendModifier('chip-casting-simplified', chip_casting_simplified=True).OnlyIfRe('-tv-casting-app')
    target.AppendModifier('googletest', use_googletest=True).OnlyIfRe('-tests')
    target.AppendModifier('no-tcp', enable_tcp=False).OnlyIfRe('-tests')
    target.AppendModifier('packetbuffer-pool', packetbuffer_pool=True).OnlyIfRe('-tests')
    target.AppendModifier('terms-and-conditions', terms_and_conditions_required=True)
    target.AppendModifier('webrtc', enable_webrtc=True)
    target.AppendModifier('endpoint-unique-id', chip_enable_endpoint_unique_id=True)

    target.AppendModifier('unified', unified=True).OnlyIfRe(
        "-(" + "|".join([
            # keep-sorted start
            'bridge',
            'closure',
            'light',
            'lock',
            'microwave-oven',
            'ota-provider',
            'thermostat',
            'tv-app',
            'water-leak-detector',
            # keep-sorted end
        ]) + ")-")

    return target


def BuildEsp32Target():
    target = BuildTarget('esp32', Esp32Builder)

    # boards
    # CompletionStrings uses the first board whose name prefixes the input, so
    # boards whose name extends another board's name must come first.
    target.AppendFixedTargets([
        TargetPart('m5stack-core2', board=Esp32Board.M5StackCore2),
        TargetPart('m5stack-cores3', board=Esp32Board.M5StackCoreS3),
        TargetPart('m5stack', board=Esp32Board.M5Stack),
        TargetPart('c3devkit', board=Esp32Board.C3DevKit),
        TargetPart('devkitc', board=Esp32Board.DevKitC),
        TargetPart('p4functionev', board=Esp32Board.P4FunctionEV),
        TargetPart('qemu', board=Esp32Board.QEMU).OnlyIfRe('-tests'),
    ])

    # applications
    app_parts = [
        TargetPart('all-clusters', app=Esp32App.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal', app=Esp32App.ALL_CLUSTERS_MINIMAL),
        TargetPart('all-devices', app=Esp32App.ALL_DEVICES),
        TargetPart('energy-gateway', app=Esp32App.ENERGY_GATEWAY),
        TargetPart('evse', app=Esp32App.EVSE),
        TargetPart('water-heater', app=Esp32App.WATER_HEATER),
        TargetPart('ota-provider', app=Esp32App.OTA_PROVIDER),
        TargetPart('ota-requestor', app=Esp32App.OTA_REQUESTOR),
        TargetPart('shell', app=Esp32App.SHELL),
        TargetPart('light', app=Esp32App.LIGHT),
        TargetPart('lock', app=Esp32App.LOCK),
        TargetPart('bridge', app=Esp32App.BRIDGE),
        TargetPart('temperature-measurement',
                   app=Esp32App.TEMPERATURE_MEASUREMENT),
        TargetPart('tests', app=Esp32App.TESTS).OnlyIfRe('-qemu-'),
    ]
    # Single-device subset builds for all-devices-app.
    # Each modifier selects exactly one device; the binary is named example-device-app.
    # Multi-device subsets can be built directly with gn gen --args.
    for _device in _ALL_DEVICES_APP_DEVICES:
        app_parts.append(TargetPart(f'all-devices-{_device}', app=Esp32App.ALL_DEVICES, all_devices_enabled_devices=[_device]))

    target.AppendFixedTargets(app_parts)

    # The Core2 and CoreS3 defaults files have no RPC variant.
    target.AppendModifier('rpc', enable_rpcs=True).ExceptIfRe('-m5stack-core(2|s3)-')
    target.AppendModifier('ipv6only', enable_ipv4=False)
    target.AppendModifier('tracing', enable_insights_trace=True).OnlyIfRe("light")

    return target


def BuildEsp32ZephyrTarget() -> BuildTarget:
    """Create the ESP32 Zephyr build target."""
    target = BuildTarget('esp32', Esp32ZephyrBuilder)

    target.AppendFixedTargets([
        TargetPart('zephyr'),
    ])

    # boards
    target.AppendFixedTargets([
        TargetPart('c6devkitc', board=Esp32ZephyrBoard.C6_DEVKITC),
        TargetPart('c3devkitm', board=Esp32ZephyrBoard.C3_DEVKITM),
    ])

    # applications
    target.AppendFixedTargets([
        TargetPart('light', app=Esp32ZephyrApp.LIGHT),
    ])

    return target


def BuildEfr32Target():
    target = BuildTarget('efr32', Efr32Builder)

    # board
    target.AppendFixedTargets([
        TargetPart('brd2704b', board=Efr32Board.BRD2704B),
        TargetPart('brd4316a', board=Efr32Board.BRD4316A),
        TargetPart('brd4317a', board=Efr32Board.BRD4317A),
        TargetPart('brd4318a', board=Efr32Board.BRD4318A),
        TargetPart('brd4319a', board=Efr32Board.BRD4319A),
        TargetPart('brd4118a', board=Efr32Board.BRD4118A),
        TargetPart('brd4187c', board=Efr32Board.BRD4187C),
        TargetPart('brd4186c', board=Efr32Board.BRD4186C),
        TargetPart('brd2703a', board=Efr32Board.BRD2703A),
        TargetPart('brd4338a', board=Efr32Board.BRD4338A, enable_wifi=True, enable_917_soc=True),
        TargetPart('brd2605a', board=Efr32Board.BRD2605A, enable_wifi=True, enable_917_soc=True),
        TargetPart('brd4343a', board=Efr32Board.BRD4343A, enable_wifi=True, enable_917_soc=True),
        TargetPart('brd4343c', board=Efr32Board.BRD4343C, enable_wifi=True, enable_917_soc=True),
        TargetPart('brd4342a', board=Efr32Board.BRD4342A, enable_wifi=True, enable_917_soc=True),
        TargetPart('brd2708a', board=Efr32Board.BRD2708A, enable_wifi=True, enable_917_soc=True),
        TargetPart('brd2911a', board=Efr32Board.BRD2911A, enable_wifi=True, enable_917_soc=True),
    ])

    # apps
    app_parts = [
        TargetPart('all-devices', app=Efr32App.ALL_DEVICES).ExceptIfRe('-(wifi|brd4338a|brd2605a|brd4343a|brd4343c|brd4342a|brd2708a|brd2911a)'),
        TargetPart('closure', app=Efr32App.CLOSURE),
        TargetPart('evse', app=Efr32App.EVSE),
        TargetPart('water-heater', app=Efr32App.WATER_HEATER),
        TargetPart('light', app=Efr32App.LIGHT),
        TargetPart('lock', app=Efr32App.LOCK),
        TargetPart('pump', app=Efr32App.PUMP),
        TargetPart('smoke-co-alarm', app=Efr32App.SMOKE_CO_ALARM),
        TargetPart('switch', app=Efr32App.SWITCH),
        TargetPart('thermostat', app=Efr32App.THERMOSTAT),
        TargetPart('unit-test', app=Efr32App.UNIT_TEST),
    ]

    # Single-device subset builds for all-devices-app.
    for _device in _ALL_DEVICES_APP_DEVICES:
        app_parts.append(TargetPart(f'all-devices-{_device}', app=Efr32App.ALL_DEVICES, all_devices_enabled_devices=[
                         _device]).ExceptIfRe('-(wifi|brd4338a|brd2605a|brd4343a|brd4343c|brd4342a|brd2708a|brd2911a)'))

    target.AppendFixedTargets(app_parts)

    target.AppendModifier('rpc', enable_rpcs=True)
    target.AppendModifier('with-ota-requestor', enable_ota_requestor=True)
    target.AppendModifier('icd', enable_icd=True)
    target.AppendModifier('low-power', enable_low_power=True).OnlyIfRe('-icd')
    target.AppendModifier('shell', chip_build_libshell=True)
    target.AppendModifier('no-logging', chip_logging=False)
    target.AppendModifier('openthread-mtd', chip_openthread_ftd=False)
    target.AppendModifier('heap-monitoring',
                          enable_heap_monitoring=True)
    target.AppendModifier('no-openthread-cli', enable_openthread_cli=False)
    target.AppendModifier(
        'show-qr-code', show_qr_code=True).ExceptIfRe('-low-power')
    target.AppendModifier('wifi', enable_wifi=True)
    target.AppendModifier('siwx917', enable_917_ncp=True).OnlyIfRe('-wifi')
    target.AppendModifier('ipv4', enable_wifi_ipv4=True).OnlyIfRe('-wifi')
    target.AppendModifier('additional-data-advertising',
                          enable_additional_data_advertising=True)
    target.AppendModifier('use-ot-lib', enable_ot_lib=True).ExceptIfRe(
        '-(wifi|use-ot-coap-lib)')
    target.AppendModifier('use-ot-coap-lib', enable_ot_coap_lib=True).ExceptIfRe(
        '-(wifi|use-ot-lib)')
    target.AppendModifier('skip-rps-generation', use_rps_extension=False)
    target.AppendModifier('uart-log', uart_log=True)

    return target


def BuildNrfNativeTarget():
    target = BuildTarget('nrf', NrfConnectBuilder)

    target.AppendFixedTargets([
        TargetPart('native-sim-tests',
                   board=NrfBoard.NATIVE_SIM, app=NrfApp.UNIT_TESTS),
    ])

    return target


def BuildNrfTarget():
    target = BuildTarget('nrf', NrfConnectBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('nrf5340dk', board=NrfBoard.NRF5340DK),
        TargetPart('nrf52840dk', board=NrfBoard.NRF52840DK),
        TargetPart('nrf52840dongle').OnlyIfRe('-(all-clusters|light)'),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('all-clusters', app=NrfApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal', app=NrfApp.ALL_CLUSTERS_MINIMAL),
        TargetPart('lock', app=NrfApp.LOCK),
        TargetPart('light', app=NrfApp.LIGHT),
        TargetPart('light-switch', app=NrfApp.SWITCH),
        TargetPart('shell', app=NrfApp.SHELL),
        TargetPart('pump', app=NrfApp.PUMP),
        TargetPart('pump-controller', app=NrfApp.PUMP_CONTROLLER),
    ])

    target.AppendModifier('rpc', enable_rpcs=True)

    return target


def BuildNuttXTarget():
    target = BuildTarget('nuttx', NuttXBuilder)

    # Boards
    target.AppendFixedTargets([
        TargetPart('x64', board=NuttXBoard.SIM),
    ])

    # Apps
    target.AppendFixedTargets([
        TargetPart('light', app=NuttXApp.LIGHT),
    ])

    return target


def BuildAndroidTarget():
    target = BuildTarget('android', AndroidBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('arm', board=AndroidBoard.ARM),
        TargetPart('arm64', board=AndroidBoard.ARM64),
        TargetPart('x86', board=AndroidBoard.X86),
        TargetPart('x64', board=AndroidBoard.X64),
        TargetPart('androidstudio-arm',
                   board=AndroidBoard.AndroidStudio_ARM).OnlyIfRe('chip-tool'),
        TargetPart('androidstudio-arm64',
                   board=AndroidBoard.AndroidStudio_ARM64).OnlyIfRe('chip-tool'),
        TargetPart('androidstudio-x86',
                   board=AndroidBoard.AndroidStudio_X86).OnlyIfRe('chip-tool'),
        TargetPart('androidstudio-x64',
                   board=AndroidBoard.AndroidStudio_X64).OnlyIfRe('chip-tool'),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('chip-tool', app=AndroidApp.CHIP_TOOL),
        TargetPart('chip-test', app=AndroidApp.CHIP_TEST),
        TargetPart('tv-server', app=AndroidApp.TV_SERVER),
        TargetPart('tv-casting-app', app=AndroidApp.TV_CASTING_APP),
        TargetPart('virtual-device-app',
                   app=AndroidApp.VIRTUAL_DEVICE_APP),
    ])

    # Modifiers
    target.AppendModifier('size-optimized', optimize_size=True)

    return target


def BuildInfineonTarget():
    target = BuildTarget('infineon', InfineonBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('psoc6', board=InfineonBoard.PSOC6BOARD)
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('lock', app=InfineonApp.LOCK),
        TargetPart('light', app=InfineonApp.LIGHT),
        TargetPart('all-clusters', app=InfineonApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal',
                   app=InfineonApp.ALL_CLUSTERS_MINIMAL),
    ])

    # modifiers
    target.AppendModifier('ota', enable_ota_requestor=True)
    target.AppendModifier('updateimage', update_image=True)
    target.AppendModifier('trustm', enable_trustm=True)

    return target


def BuildAmebaTarget():
    target = BuildTarget('ameba', AmebaBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('amebad', board=AmebaBoard.AMEBAD),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('all-clusters', app=AmebaApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal', app=AmebaApp.ALL_CLUSTERS_MINIMAL),
        TargetPart('light', app=AmebaApp.LIGHT),
        TargetPart('light-switch', app=AmebaApp.LIGHT_SWITCH),
    ])

    return target


def BuildASRTarget():
    target = BuildTarget('asr', ASRBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('asr582x', board=ASRBoard.ASR582X),
        TargetPart('asr595x', board=ASRBoard.ASR595X),
        TargetPart('asr550x', board=ASRBoard.ASR550X),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('all-clusters', app=ASRApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal', app=ASRApp.ALL_CLUSTERS_MINIMAL),
        TargetPart('lighting', app=ASRApp.LIGHT),
        TargetPart('light-switch', app=ASRApp.LIGHT_SWITCH),
        TargetPart('lock', app=ASRApp.LOCK),
        TargetPart('bridge', app=ASRApp.BRIDGE),
        TargetPart('temperature-measurement', app=ASRApp.TEMPERATURE_MEASUREMENT),
        TargetPart('thermostat', app=ASRApp.THERMOSTAT),
        TargetPart('ota-requestor', app=ASRApp.OTA_REQUESTOR),
        TargetPart('refrigerator', app=ASRApp.REFRIGERATOR),
    ])

    # modifiers
    target.AppendModifier('ota', enable_ota_requestor=True)
    target.AppendModifier('shell', chip_build_libshell=True)
    target.AppendModifier('no_logging', chip_logging=False)
    target.AppendModifier('factory', enable_factory=True)
    target.AppendModifier('rotating_id', enable_rotating_device_id=True)
    target.AppendModifier('rio', enable_lwip_ip6_hook=True)

    return target


def BuildNxpTarget():
    target = BuildTarget('nxp', NxpBuilder)

    # boards
    target.AppendFixedTargets([
        TargetPart('rt1060', board=NxpBoard.RT1060),
        TargetPart('rt1170', board=NxpBoard.RT1170),
        TargetPart('rw61x', board=NxpBoard.RW61X),
        TargetPart('mcxw72', board=NxpBoard.MCXW72)
    ])

    # OS
    target.AppendFixedTargets([
        TargetPart('zephyr', os_env=NxpOsUsed.ZEPHYR).OnlyIfRe('rw61x'),
        TargetPart('freertos', os_env=NxpOsUsed.FREERTOS),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('lighting', app=NxpApp.LIGHTING).OnlyIfRe('mcxw72'),
        TargetPart('contact-sensor', app=NxpApp.CONTACT).OnlyIfRe('mcxw72'),
        TargetPart('lock-app', app=NxpApp.LOCK_APP).OnlyIfRe('mcxw72'),
        TargetPart('all-clusters', app=NxpApp.ALLCLUSTERS).OnlyIfRe('rt1060|rt1170|rw61x'),
        TargetPart('all-devices', app=NxpApp.ALLDEVICES).OnlyIfRe('rw61x').ExceptIfRe('zephyr'),
        TargetPart('laundry-washer', app=NxpApp.LAUNDRYWASHER).OnlyIfRe('rt1060|rt1170|rw61x'),
        TargetPart('thermostat', app=NxpApp.THERMOSTAT).OnlyIfRe('rt1060|rt1170|rw61x'),
        TargetPart('unit-test', app=NxpApp.UNIT_TEST)
    ])

    target.AppendModifier(name="factory", enable_factory_data=True)
    target.AppendModifier(name="low-power", low_power=True).OnlyIfRe('contact-sensor|lock-app')
    target.AppendModifier(name="lit", enable_lit=True).OnlyIfRe('contact-sensor')
    target.AppendModifier(name="dac-conversion", convert_dac_pk=True).OnlyIfRe('factory').ExceptIfRe('rw61x')
    target.AppendModifier(name="rotating-id", enable_rotating_id=True).ExceptIfRe('rw61x')
    target.AppendModifier(name="sw-v2", has_sw_version_2=True)
    target.AppendModifier(name="ota", enable_ota=True)
    target.AppendModifier(name="wifi", enable_wifi=True).OnlyIfRe('rt1060|rt1170|rw61x')
    target.AppendModifier(name="ethernet", enable_ethernet=True).OnlyIfRe('rw61x')
    target.AppendModifier(name="thread", enable_thread=True)
    target.AppendModifier(name="matter-shell", enable_shell=True)
    target.AppendModifier(name="factory-build", enable_factory_data_build=True).OnlyIfRe('rt1060|rt1170|rw61x')
    target.AppendModifier(name="frdm", board_variant=NxpBoardVariant.FRDM).OnlyIfRe('rw61x|mcxw72')
    target.AppendModifier(name="gn", build_system=NxpBuildSystem.GN).OnlyIfRe(
        'thermostat|contact-sensor').OnlyIfRe('rw61x|mcxw72').OnlyIfRe('freertos')
    target.AppendModifier(name="evkc", board_variant=NxpBoardVariant.EVKC).OnlyIfRe('rt1060')
    target.AppendModifier(name="iw416", iw416_transceiver=True).OnlyIfRe('rt1060')
    target.AppendModifier(name="w8801", w8801_transceiver=True).OnlyIfRe('rt1060')
    target.AppendModifier(name="iwx12", iwx12_transceiver=True).OnlyIfRe('rt1060|rt1170')
    target.AppendModifier(name="log-all", log_level=NxpLogLevel.ALL).ExceptIfRe("-log-(progress|error|none)")
    target.AppendModifier(name="log-progress", log_level=NxpLogLevel.PROGRESS).ExceptIfRe("-log-(all|error|none)")
    target.AppendModifier(name="log-error", log_level=NxpLogLevel.ERROR).ExceptIfRe("-log-(progress|all|none)")
    target.AppendModifier(name="log-none", log_level=NxpLogLevel.NONE).ExceptIfRe("-log-(progress|error|all)")
    target.AppendModifier(name="mtd", enable_mtd=True).OnlyIfRe("thread").OnlyIfRe("mcxw72")
    target.AppendModifier(name="no-ble", disable_ble=True)
    target.AppendModifier(name="build-only-no-blobs", build_only_no_blobs=True).OnlyIfRe('zephyr')
    target.AppendModifier(name="se05x", se05x_enable=True).OnlyIfRe('cmake').OnlyIfRe('rw61x')
    target.AppendModifier(name="iw610", iw610_transceiver=True).OnlyIfRe('rt1060').OnlyIfRe('evkc').OnlyIfRe('cmake')

    return target


def BuildCC13x4Target():
    target = BuildTarget('ti', TIBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('cc13x4_26x4', board=TIBoard.LP_EM_CC1354P10_6)
    ])

    target.AppendFixedTargets([
        TargetPart('lighting', app=TIApp.LIGHTING),
        TargetPart('lock', app=TIApp.LOCK, openthread_ftd=True),
        TargetPart('pump', app=TIApp.PUMP, openthread_ftd=False),
        TargetPart('pump-controller', app=TIApp.PUMP_CONTROLLER,
                   openthread_ftd=False),
    ])

    target.AppendModifier(name="mtd", openthread_ftd=False)
    target.AppendModifier(name="ftd", openthread_ftd=True)

    return target


def Buildcc32xxTarget():
    target = BuildTarget('cc32xx', cc32xxBuilder)

    # apps
    target.AppendFixedTargets([
        TargetPart('lock', app=cc32xxApp.LOCK),
    ])

    return target


def BuildCyw30739Target():
    target = BuildTarget('cyw30739', Cyw30739Builder)
    # board
    target.AppendFixedTargets([
        TargetPart('cyw30739b2_p5_evk_01', board=Cyw30739Board.CYW30739B2_P5_EVK_01),
        TargetPart('cyw30739b2_p5_evk_02', board=Cyw30739Board.CYW30739B2_P5_EVK_02),
        TargetPart('cyw30739b2_p5_evk_03', board=Cyw30739Board.CYW30739B2_P5_EVK_03),
        TargetPart('cyw930739m2evb_01', board=Cyw30739Board.CYW930739M2EVB_01),
        TargetPart('cyw930739m2evb_02', board=Cyw30739Board.CYW930739M2EVB_02),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('light', app=Cyw30739App.LIGHT),
        TargetPart('light-switch', app=Cyw30739App.LIGHT_SWITCH),
        TargetPart('lock', app=Cyw30739App.LOCK),
        TargetPart('thermostat', app=Cyw30739App.THERMOSTAT),
    ])

    return target


def BuildQorvoTarget():
    target = BuildTarget('qpg', QpgBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('qpg6200', board=QpgBoard.QPG6200),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('lock', app=QpgApp.LOCK),
        TargetPart('light', app=QpgApp.LIGHT),
        TargetPart('shell', app=QpgApp.SHELL),
        TargetPart('persistent-storage', app=QpgApp.PERSISTENT_STORAGE),
        TargetPart('light-switch', app=QpgApp.LIGHT_SWITCH),
        TargetPart('thermostat', app=QpgApp.THERMOSTAT),
    ])

    target.AppendModifier('updateimage', update_image=True)

    return target


def BuildStm32Target():
    target = BuildTarget('stm32', stm32Builder)

    # board
    target.AppendFixedTargets([
        TargetPart('STM32WBA65I-DK1', board=stm32Board.STM32WBA6XX),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('light', app=stm32App.LIGHT),
    ])

    return target


def BuildTizenTarget():
    target = BuildTarget('tizen', TizenBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('arm', board=TizenBoard.ARM),
        TargetPart('arm64', board=TizenBoard.ARM64),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('all-clusters', app=TizenApp.ALL_CLUSTERS),
        TargetPart('chip-tool', app=TizenApp.CHIP_TOOL),
        TargetPart('light', app=TizenApp.LIGHT),
        TargetPart('tests', app=TizenApp.TESTS),
    ])

    target.AppendModifier("no-ble", enable_ble=False)
    target.AppendModifier("no-thread", enable_thread=False)
    target.AppendModifier("no-wifi", enable_wifi=False)
    target.AppendModifier("asan", use_asan=True)
    target.AppendModifier("ubsan", use_ubsan=True)
    target.AppendModifier('coverage', use_coverage=True).OnlyIfRe(
        '-tests')
    target.AppendModifier('with-ui', with_ui=True)

    return target


def BuildBouffalolabTarget():
    target = BuildTarget('bouffalolab', BouffalolabBuilder)

    # Boards
    target.AppendFixedTargets([
        TargetPart('BL602DK',
                   board=BouffalolabBoard.BL602DK, module_type="BL602"),
        TargetPart('BL616DK', board=BouffalolabBoard.BL616DK, module_type="BL616"),
        TargetPart('BL616CLDK', board=BouffalolabBoard.BL616CLDK, module_type="BL616CL"),
        TargetPart('BL704LDK', board=BouffalolabBoard.BL704LDK, module_type="BL704L"),
        TargetPart('BL706DK',
                   board=BouffalolabBoard.BL706DK, module_type="BL706C-22"),
        TargetPart('BL602-NIGHT-LIGHT',
                   board=BouffalolabBoard.BL602_NIGHT_LIGHT, module_type="BL602"),
        TargetPart('BL706-NIGHT-LIGHT',
                   board=BouffalolabBoard.BL706_NIGHT_LIGHT, module_type="BL706C-22"),
    ])

    target.AppendFixedTargets([
        TargetPart('light', app=BouffalolabApp.LIGHT),
        TargetPart('contact-sensor', app=BouffalolabApp.CONTACT, enable_pds=True),
    ])

    target.AppendFixedTargets([
        TargetPart('ethernet', enable_ethernet=True).OnlyIfRe('-(bl616dk|bl616cldk|bl706dk)'),
        TargetPart('wifi', enable_wifi=True).OnlyIfRe('-(bl602dk|bl706dk|bl616dk|bl616cldk)'),
        TargetPart('thread', enable_thread_type=BouffalolabThreadType.THREAD_FTD).OnlyIfRe('-(bl616dk|bl616cldk|bl704l|bl706dk)'),
        TargetPart('thread-ftd', enable_thread_type=BouffalolabThreadType.THREAD_FTD).OnlyIfRe('-(bl616dk|bl616cldk|bl704l|bl706dk)'),
        TargetPart('thread-mtd', enable_thread_type=BouffalolabThreadType.THREAD_MTD).OnlyIfRe('-(bl616dk|bl616cldk|bl704l|bl706dk)'),
    ])

    target.AppendFixedTargets([
        TargetPart('easyflash', enable_easyflash=True),
        TargetPart('littlefs', enable_littlefs=True),
    ])

    target.AppendModifier('shell', enable_shell=True)
    target.AppendModifier('mfd', enable_mfd=True)
    target.AppendModifier('rotating_device_id', enable_rotating_device_id=True)
    target.AppendModifier('rpc', enable_rpcs=True, baudrate=115200).OnlyIfRe('-(bl602dk|bl704ldk|bl706dk)')
    target.AppendModifier('cdc', enable_cdc=True).OnlyIfRe('-(bl706dk)(?!.*-rpc)')
    target.AppendModifier('memmonitor', enable_heap_monitoring=True)
    target.AppendModifier('coredump', enable_debug_coredump=True)

    return target


def BuildIMXTarget():
    target = BuildTarget('imx', IMXBuilder)

    target.AppendFixedTargets([
        TargetPart('chip-tool', app=IMXApp.CHIP_TOOL),
        TargetPart('lighting-app', app=IMXApp.LIGHT),
        TargetPart('thermostat', app=IMXApp.THERMOSTAT),
        TargetPart('all-clusters-app', app=IMXApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal-app',
                   app=IMXApp.ALL_CLUSTERS_MINIMAL),
        TargetPart('ota-provider-app', app=IMXApp.OTA_PROVIDER),
    ])

    target.AppendModifier('release', release=True)
    target.AppendModifier('trusty', trusty=True)
    target.AppendModifier('ele', ele=True)

    return target


def BuildGenioTarget():
    target = BuildTarget('genio', GenioBuilder)
    target.AppendFixedTargets([TargetPart('lighting-app', app=GenioApp.LIGHT)])
    return target


def BuildTelinkTarget():
    target = BuildTarget('telink', TelinkBuilder)

    target.AppendFixedTargets([
        TargetPart('tlsr9118bdk40d', board=TelinkBoard.TLRS9118BDK40D),
        TargetPart('tlsr9518adk80d', board=TelinkBoard.TLSR9518ADK80D),
        TargetPart('tlsr9528a', board=TelinkBoard.TLSR9528A),
        TargetPart('tlsr9528a_retention', board=TelinkBoard.TLSR9528A_RETENTION),
        TargetPart('tl3228x', board=TelinkBoard.TL3228X),
        TargetPart('tl3228x_retention', board=TelinkBoard.TL3228X_RETENTION),
        TargetPart('tl3238x', board=TelinkBoard.TL3238X),
        TargetPart('tl3238x_retention', board=TelinkBoard.TL3238X_RETENTION),
        TargetPart('tl5218x', board=TelinkBoard.TL5218X),
        TargetPart('tl5218x_retention', board=TelinkBoard.TL5218X_RETENTION),
        TargetPart('tl7218x', board=TelinkBoard.TL7218X),
        TargetPart('tl7218x_ml7g', board=TelinkBoard.TL7218X_ML7G),
        TargetPart('tl7218x_ml7m', board=TelinkBoard.TL7218X_ML7M),
        TargetPart('tl7218x_retention', board=TelinkBoard.TL7218X_RETENTION),
    ])

    app_parts = [
        TargetPart('all-clusters', app=TelinkApp.ALL_CLUSTERS),
        TargetPart('all-clusters-minimal', app=TelinkApp.ALL_CLUSTERS_MINIMAL),
        TargetPart('all-devices', app=TelinkApp.ALL_DEVICES),
        TargetPart('bridge', app=TelinkApp.BRIDGE),
        TargetPart('closure', app=TelinkApp.CLOSURE),
        TargetPart('contact-sensor', app=TelinkApp.CONTACT_SENSOR),
        TargetPart('light', app=TelinkApp.LIGHT),
        TargetPart('light-switch', app=TelinkApp.SWITCH),
        TargetPart('lock', app=TelinkApp.LOCK),
        TargetPart('ota-requestor', app=TelinkApp.OTA_REQUESTOR),
        TargetPart('pump', app=TelinkApp.PUMP),
        TargetPart('pump-controller', app=TelinkApp.PUMP_CONTROLLER),
        TargetPart('shell', app=TelinkApp.SHELL),
        TargetPart('smoke-co-alarm', app=TelinkApp.SMOKE_CO_ALARM),
        TargetPart('temperature-measurement',
                   app=TelinkApp.TEMPERATURE_MEASUREMENT),
        TargetPart('thermostat', app=TelinkApp.THERMOSTAT),
    ]

    # Single-device subset builds for all-devices-app.
    # Each modifier selects exactly one device; the binary is named example-device-app.
    # Multi-device subsets should be built by passing
    # -DALL_DEVICES_ENABLED_DEVICES=<device1;device2;...> through the
    # Zephyr/west+CMake build system (for example via build_examples).
    for _device in _ALL_DEVICES_APP_DEVICES:
        app_parts.append(TargetPart(f'all-devices-{_device}', app=TelinkApp.ALL_DEVICES, all_devices_enabled_devices=[_device]))

    target.AppendFixedTargets(app_parts)

    target.AppendModifier('ota', enable_ota=True)
    target.AppendModifier('dfu-smp', enable_dfu_smp=True)
    target.AppendModifier('shell', enable_shell=True)
    target.AppendModifier('rpc', enable_rpcs=True)
    target.AppendModifier('factory-data', enable_factory_data=True)
    target.AppendModifier('4mb', enable_4mb_flash=True)
    target.AppendModifier('mars', mars_board_config=True)
    target.AppendModifier('usb', usb_board_config=True)
    target.AppendModifier('compress-lzma', compress_lzma_config=True)
    target.AppendModifier('concurrent-connection', enable_concurrent_connection=True)
    target.AppendModifier('thread-analyzer', thread_analyzer_config=True)
    target.AppendModifier('precompiled-ot', precompiled_ot_config=True)
    target.AppendModifier('tflm', tflm_config=True)
    target.AppendModifier('nfc-payload', chip_enable_nfc_onboarding_payload=True)
    target.AppendModifier("log-progress", log_level=TelinkLogLevel.PROGRESS).ExceptIfRe("-log-(all|error|none)")
    target.AppendModifier("log-error", log_level=TelinkLogLevel.ERROR).ExceptIfRe("-log-(progress|all|none)")
    target.AppendModifier("log-none", log_level=TelinkLogLevel.NONE).ExceptIfRe("-log-(progress|error|all)")
    target.AppendModifier("log-all", log_level=TelinkLogLevel.ALL).ExceptIfRe("-log-(progress|error|none)")

    return target


def BuildRealtekTarget():
    target = BuildTarget('realtek', RealtekBuilder)

    # board
    target.AppendFixedTargets([
        TargetPart('rtl8777g', board=RealtekBoard.RTL8777G),
        TargetPart('rtl87x2g', board=RealtekBoard.RTL87X2G),
    ])

    # apps
    target.AppendFixedTargets([
        TargetPart('lighting', app=RealtekApp.LIGHT),
        TargetPart('light-switch', app=RealtekApp.LIGHT_SWITCH),
        TargetPart('lock', app=RealtekApp.LOCK),
        TargetPart('all-clusters', app=RealtekApp.ALL_CLUSTERS),
        TargetPart('ota-requestor', app=RealtekApp.OTA_REQUESTOR),
        TargetPart('thermostat', app=RealtekApp.THERMOSTAT),
    ])

    return target


BUILD_TARGETS = [
    BuildAmebaTarget(),
    BuildASRTarget(),
    BuildAndroidTarget(),
    BuildBouffalolabTarget(),
    Buildcc32xxTarget(),
    BuildCC13x4Target(),
    BuildCyw30739Target(),
    BuildEfr32Target(),
    BuildEsp32Target(),
    BuildEsp32ZephyrTarget(),
    BuildGenioTarget(),
    BuildHostFakeTarget(),
    BuildHostTarget(),
    BuildHostTestRunnerTarget(),
    BuildIMXTarget(),
    BuildInfineonTarget(),
    BuildNxpTarget(),
    BuildNrfTarget(),
    BuildNrfNativeTarget(),
    BuildNuttXTarget(),
    BuildQorvoTarget(),
    BuildRealtekTarget(),
    BuildStm32Target(),
    BuildTizenTarget(),
    BuildTelinkTarget(),
]
