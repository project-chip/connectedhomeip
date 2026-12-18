#
#    Copyright (c) 2025 Project CHIP Authors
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

# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.20)

set(PROJECT_VER "v1.0")
set(PROJECT_VER_NUMBER 1)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/third_party/connectedhomeip/examples/common/cmake/idf_flashing.cmake)

# ESP-IDF scans EXTRA_COMPONENT_DIRS for valid components (subdirectories with
# CMakeLists.txt containing idf_component_register). Components are discovered
# but only linked if required by the dependency graph.
#
# - config/esp32/components: Provides the 'chip' component (GN build wrapper)
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/third_party/connectedhomeip/config/esp32/components"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/connectedhomeip/examples/common"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/connectedhomeip/examples/platform/esp32/led_widget"
)

# The ESP-Mosaico BSP comes from the checkout ESP_MOSAICO_BSP_PATH points at;
# main/CMakeLists.txt insists on it for the Mosaico.
if(${IDF_TARGET} STREQUAL "esp32s31")
    set(ESP_MOSAICO_BSP_ROOT "$ENV{ESP_MOSAICO_BSP_PATH}")
    if(EXISTS "${ESP_MOSAICO_BSP_ROOT}/components/esp-mosaico-bsp/CMakeLists.txt")
        list(APPEND EXTRA_COMPONENT_DIRS
            "${ESP_MOSAICO_BSP_ROOT}/components/esp-mosaico-bsp"
            "${ESP_MOSAICO_BSP_ROOT}/components/mosaico_boot_splash"
        )
    endif()
endif()

# The Core2 shares the ESP32 chip with the Basic/Gray but, like the CoreS3 and
# the Mosaico, uses the LVGL renderer instead of the vendored TFT library.
# Kconfig has not run yet at this point, so the device type is read from the
# existing sdkconfig, or else from the contents of the SDKCONFIG_DEFAULTS files
# (a -D variable or the environment, possibly a list) that will seed a fresh one.
# File names cannot be used: build_examples.py copies the selected defaults to a
# generic sdkconfig.defaults.
set(_is_m5stack_core2 FALSE)
if(${IDF_TARGET} STREQUAL "esp32")
    set(_core2_config_files "")
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
        set(_core2_config_files "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
    elseif(SDKCONFIG_DEFAULTS)
        set(_core2_config_files "${SDKCONFIG_DEFAULTS}")
    elseif(DEFINED ENV{SDKCONFIG_DEFAULTS})
        set(_core2_config_files "$ENV{SDKCONFIG_DEFAULTS}")
    endif()

    foreach(_sdkcfg IN LISTS _core2_config_files)
        if(NOT IS_ABSOLUTE "${_sdkcfg}")
            set(_sdkcfg "${CMAKE_CURRENT_LIST_DIR}/${_sdkcfg}")
        endif()
        if(EXISTS "${_sdkcfg}")
            file(STRINGS "${_sdkcfg}" _core2_sdkconfig_match REGEX "^CONFIG_DEVICE_TYPE_M5STACK_CORE2=y$")
            if(_core2_sdkconfig_match)
                set(_is_m5stack_core2 TRUE)
                break()
            endif()
        endif()
    endforeach()
endif()

if(${IDF_TARGET} STREQUAL "esp32" AND NOT _is_m5stack_core2)
    list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/third_party/connectedhomeip/examples/common/m5stack-tft/repo/components")
else()
    # screen-framework draws through the vendored TFT library, which only builds
    # for the ESP32 Basic/Gray.  "main" implicitly requires every discovered
    # component, so the framework has to be excluded rather than just left
    # unused: its headers pull in tft.h as soon as CONFIG_HAVE_DISPLAY is set,
    # whichever renderer that display happens to use.
    list(APPEND EXCLUDE_COMPONENTS screen-framework)
endif()

if(_is_m5stack_core2)
    # The espressif/m5stack_core_2 BSP is declared in main/board/core2/idf_component.yml
    # rather than main/idf_component.yml: the component manager's rules can only
    # gate a dependency on the chip target, not on the device type, so declaring
    # it there would fetch and build it for every ESP32 target, colliding with
    # the vendored TFT library's own "spiffs" component on the Basic/Gray.
    # EXTRA_COMPONENT_DIRS makes the manifest itself conditional: the component
    # manager never sees the dependency unless this directory is scanned.
    list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/main/board/core2")
endif()

# Compute project (output binary) name from the device selection.
# ALL_DEVICES_ENABLED_DEVICES and ALL_DEVICES_APP_NAME may be passed as -D flags;
# this mirrors the three-way logic in enabled_devices.cmake / enabled_devices.gni.
if(ALL_DEVICES_APP_NAME)
    set(_all_devices_project_name "${ALL_DEVICES_APP_NAME}")
elseif(ALL_DEVICES_ENABLED_DEVICES)
    set(_all_devices_project_name "example-device-app")
else()
    set(_all_devices_project_name "all-devices-app")
endif()

# NOTE: esp_example.sh build wants to find the output name and generally uses
#       the result of parsing `project(<NAME>)`. This does NOT work here, so we
#       provide the comments below for choices to use.
#
# esp_example:project_name_choice: all-devices-app
# esp_example:project_name_choice: example-device-app
project(${_all_devices_project_name})

# C++17 is required for the code-driven data model.
idf_build_set_property(CXX_COMPILE_OPTIONS "-std=gnu++17;-Os;-DCHIP_HAVE_CONFIG_H" APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Os" APPEND)
# For the C3, project_include.cmake sets -Wno-format, but does not clear various
# flags that depend on -Wformat
idf_build_set_property(COMPILE_OPTIONS "-Wno-format-nonliteral;-Wno-format-security" APPEND)

# -Wmaybe-uninitialized has too many false positives, including on std::optional
# and chip::Optional.  Make it nonfatal.
#
# See https://gcc.gnu.org/bugzilla/show_bug.cgi?id=80635
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=maybe-uninitialized" APPEND)

# -Werror=uninitialized will cause an error in "src/lib/support/LambdaBridge.h"
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=uninitialized" APPEND)

# Designated initializers that leave trailing members to their defaults are used
# throughout the code-driven data model. GCC 16 (ESP-IDF 6.2) warns on them under
# -Wextra; the GN build of the CHIP library already passes this flag.
idf_build_set_property(COMPILE_OPTIONS "-Wno-missing-field-initializers" APPEND)

flashing_script()
