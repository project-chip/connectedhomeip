#
#    Copyright (c) 2023-2026 Project CHIP Authors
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

cmake_minimum_required(VERSION 3.20)

option(TELINK_ENABLE_ALIRO "Enable Aliro support" OFF)

get_filename_component(CHIP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/third_party/connectedhomeip REALPATH)
get_filename_component(TELINK_COMMON ${CHIP_ROOT}/examples/platform/telink REALPATH)
get_filename_component(GEN_DIR ${CHIP_ROOT}/zzz_generated/ REALPATH)

if(TELINK_ENABLE_ALIRO)
  if(NOT BOARD STREQUAL "tl3238x" AND NOT BOARD STREQUAL "tl7218x")
    message(FATAL_ERROR "Aliro is supported on tl3238x and tl7218x")
  endif()

  set(KCONFIG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/Kconfig.aliro)
  if(NOT CONF_FILE)
    set(CONF_FILE ${CMAKE_CURRENT_SOURCE_DIR}/prj_aliro.conf)
  endif()
  list(PREPEND EXTRA_DTC_OVERLAY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/aliro/boards/${BOARD}.overlay)

  if(BOARD STREQUAL "tl7218x")
    set(ALIRO_FLASH_OVERLAY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/aliro/boards")
  endif()

  if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
  endif()

  include(FetchContent)

  # latest: latest SDK release (default)
  # master: latest published master build
  # vX.Y.Z: specific SDK release
  # Full commit SHA: specific SDK revision
  set(TELINK_ALIRO_SDK_VERSION "master" CACHE STRING
      "Telink Aliro SDK version: latest, master, release version or commit SHA")
  set(TELINK_ALIRO_SDK_URL "" CACHE STRING
      "Override the Telink Aliro SDK archive URL")

  if(FETCHCONTENT_SOURCE_DIR_TELINK_ALIRO)
    message(STATUS "Aliro SDK source: ${FETCHCONTENT_SOURCE_DIR_TELINK_ALIRO}")
    FetchContent_Declare(telink_aliro
      SOURCE_DIR "${FETCHCONTENT_SOURCE_DIR_TELINK_ALIRO}"
      SOURCE_SUBDIR cmake
    )
  else()
    if(TELINK_ALIRO_SDK_URL)
      set(_aliro_sdk_url "${TELINK_ALIRO_SDK_URL}")
    else()
      string(LENGTH "${TELINK_ALIRO_SDK_VERSION}" _aliro_version_length)

      if(NOT TELINK_ALIRO_SDK_VERSION MATCHES "^(latest|master|v[0-9]+[.][0-9]+[.][0-9]+)$"
         AND NOT (TELINK_ALIRO_SDK_VERSION MATCHES "^[0-9a-f]+$"
                  AND _aliro_version_length EQUAL 40))
        message(FATAL_ERROR "Invalid Aliro SDK version: ${TELINK_ALIRO_SDK_VERSION}")
      endif()

      set(_aliro_sdk_base "https://doc.telink-semi.cn/Zephyr/binaries/public/aliro")
      set(_aliro_sdk_url "${_aliro_sdk_base}/telink-aliro-sdk-${TELINK_ALIRO_SDK_VERSION}.tar.gz")
    endif()

    message(STATUS "Aliro SDK URL: ${_aliro_sdk_url}")

    FetchContent_Declare(telink_aliro
      URL "${_aliro_sdk_url}"
      TLS_VERIFY TRUE
      SOURCE_SUBDIR cmake
    )
  endif()

  # Populate bindings before Zephyr processes the overlay; build the SDK below.
  FetchContent_MakeAvailable(telink_aliro)

  # Report the actual SDK revision rather than the requested alias.
  set(_aliro_sdk_metadata "${telink_aliro_SOURCE_DIR}/SDK_RELEASE.txt")
  set(_aliro_sdk_revision "unknown")

  if(EXISTS "${_aliro_sdk_metadata}")
    file(STRINGS "${_aliro_sdk_metadata}" _aliro_sdk_info
         REGEX "^(SDK_TAG|SDK_REF|SOURCE_GITHUB_SHA)=")
    foreach(_entry IN LISTS _aliro_sdk_info)
      message(STATUS "Aliro SDK: ${_entry}")
      if(_entry MATCHES "^SOURCE_GITHUB_SHA=(.+)$")
        set(_aliro_sdk_revision "${CMAKE_MATCH_1}")
      endif()
    endforeach()
  elseif(EXISTS "${telink_aliro_SOURCE_DIR}/.git")
    execute_process(
      COMMAND git rev-parse HEAD
      WORKING_DIRECTORY "${telink_aliro_SOURCE_DIR}"
      OUTPUT_VARIABLE _aliro_git_revision
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE _aliro_git_result
      ERROR_QUIET
    )
    if(_aliro_git_result STREQUAL "0")
      set(_aliro_sdk_revision "${_aliro_git_revision}")
    endif()
  endif()

  message(STATUS "Aliro SDK revision: ${_aliro_sdk_revision}")

  list(APPEND DTS_ROOT
    "${telink_aliro_SOURCE_DIR}"
    "${telink_aliro_SOURCE_DIR}/src/drivers/st25r/zephyr"
  )

  set(ENV{TELINK_ALIRO_ROOT} "${telink_aliro_SOURCE_DIR}")
elseif(BOARD STREQUAL "tl3238x")
  list(APPEND EXTRA_CONF_FILE ${CMAKE_CURRENT_SOURCE_DIR}/boards/tl3238x.conf)
endif()

include(${TELINK_COMMON}/common.cmake)
include(${CHIP_ROOT}/config/telink/app/enable-gnu-std.cmake)
include(${CHIP_ROOT}/src/app/chip_data_model.cmake)

project(chip-telink-lock-example)

if(TELINK_ENABLE_ALIRO)
  if(NOT CONFIG_ALIRO_TRANSPORT_NFC AND NOT CONFIG_ALIRO_TRANSPORT_BLE)
    message(FATAL_ERROR "Enable at least one Aliro transport")
  endif()

  if(CONFIG_ALIRO_TRANSPORT_BLE AND CONFIG_BT_BONDABLE)
    message(FATAL_ERROR "Aliro reserves Bluetooth identity 1; set CONFIG_BT_BONDABLE=n to keep Matter on identity 0")
  endif()

  if(CONFIG_ALIRO_TRANSPORT_BLE AND CONFIG_SOC_RISCV_TELINK_TLX AND NOT CONFIG_CHIP_ENABLE_CONCURRENT_CONNECTION)
    message(FATAL_ERROR
      "Aliro BLE requires CONFIG_CHIP_ENABLE_CONCURRENT_CONNECTION=y and the matching concurrent controller."
    )
  endif()

  add_subdirectory(
    "${telink_aliro_SOURCE_DIR}/cmake/zephyr"
    "${telink_aliro_BINARY_DIR}"
  )

  target_link_libraries(app PRIVATE Telink::Aliro)

  target_include_directories(app PRIVATE aliro/include)
  target_sources(app PRIVATE
                 aliro/src/AppTask.cpp
                 aliro/src/AliroDelegate.cpp
                 aliro/src/LockManager.cpp)
  set(LOCK_ZAP_FILE ${CMAKE_CURRENT_SOURCE_DIR}/lock-aliro.zap)
else()
  target_sources(app PRIVATE
                 src/AppTask.cpp
                 src/AliroDelegate.cpp
                 src/LockManager.cpp
                 src/LockSettingsStorage.cpp
                 ${CHIP_ROOT}/src/app/persistence/DeferredAttributePersistenceProvider.cpp)
  set(LOCK_ZAP_FILE ${CMAKE_CURRENT_SOURCE_DIR}/../lock-common/lock-app.zap)
endif()

target_include_directories(app PRIVATE
                           include
                           ${GEN_DIR}/app-common
                           ${GEN_DIR}/lock-app
                           ${TELINK_COMMON}/common/include
                           ${TELINK_COMMON}/util/include
                           ${TELINK_COMMON}/app/include
                           ${TELINK_COMMON}/zephyr_ext)

target_sources(app PRIVATE
               src/ZclCallbacks.cpp
               ${TELINK_COMMON}/common/src/mainCommon.cpp
               ${TELINK_COMMON}/common/src/AppTaskCommon.cpp
               ${TELINK_COMMON}/util/src/LEDManager.cpp
               ${TELINK_COMMON}/util/src/ButtonManager.cpp
               ${TELINK_COMMON}/util/src/ThreadUtil.cpp
               ${TELINK_COMMON}/util/src/PWMManager.cpp
               ${TELINK_COMMON}/zephyr_ext/zephyr_key_matrix.c
               ${TELINK_COMMON}/zephyr_ext/zephyr_key_pool.c
               ${TELINK_COMMON}/zephyr_ext/zephyr_led_pool.c
               ${TELINK_COMMON}/zephyr_ext/zephyr_pwm_pool.c
               ${TELINK_COMMON}/zephyr_ext/zephyr_ws2812.c
               ${TELINK_COMMON}/zephyr_ext/zephyr_pm_observer.c)

chip_configure_data_model(app
    ZAP_FILE ${LOCK_ZAP_FILE}
)

if(CONFIG_BOOTLOADER_MCUBOOT)
  target_sources(app PRIVATE ${TELINK_COMMON}/util/src/OTAUtil.cpp)
endif()

if(CONFIG_OPENTHREAD_SNTP_CLIENT)
  target_sources(app PRIVATE
                   ${TELINK_COMMON}/util/src/ThreadTimeSync.cpp)
endif()
