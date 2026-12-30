#
#    Copyright (c) 2024-2026 Project CHIP Authors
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

string(REPLACE "_retention" "" BASE_BOARD ${BOARD})
string(REGEX REPLACE "_v[0-9]+" "" BASE_BOARD ${BASE_BOARD})

if(NOT FLASH_SIZE)
  if(${BASE_BOARD} MATCHES "tlsr9118bdk40d")
    set(FLASH_SIZE "4m")
  else()
    set(FLASH_SIZE "2m")
  endif()
endif()
message(STATUS "Flash memory size is set to: " ${FLASH_SIZE} "b")

if(${TLNK_MARS_BOARD} MATCHES y)
  set(MARS_BOOT_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BASE_BOARD}_mars_boot.overlay")
  if(NOT EXISTS "${MARS_BOOT_DTC_OVERLAY_FILE}")
    message(FATAL_ERROR "${MARS_BOOT_DTC_OVERLAY_FILE} doesn't exist")
  endif()
  set(MARS_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}_mars.overlay")
  if(NOT EXISTS "${MARS_DTC_OVERLAY_FILE}")
    message(FATAL_ERROR "${MARS_DTC_OVERLAY_FILE} doesn't exist")
  endif()
  set(MARS_CONF_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}_mars.conf")
  if(NOT EXISTS "${MARS_CONF_OVERLAY_FILE}")
    message(FATAL_ERROR "${MARS_CONF_OVERLAY_FILE} doesn't exist")
  endif()
else()
  unset(MARS_BOOT_DTC_OVERLAY_FILE)
  unset(MARS_DTC_OVERLAY_FILE)
  unset(MARS_CONF_OVERLAY_FILE)
endif()

if("${BOARD}" STREQUAL "tl7218x_ml7g")
  set(ML_CONF_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}.conf")
  if(NOT EXISTS "${ML_CONF_OVERLAY_FILE}")
    message(FATAL_ERROR "${ML_CONF_OVERLAY_FILE} doesn't exist")
  endif()
elseif("${BOARD}" STREQUAL "tl7218x_ml7m")
  set(ML_CONF_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}.conf")
  if(NOT EXISTS "${ML_CONF_OVERLAY_FILE}")
    message(FATAL_ERROR "${ML_CONF_OVERLAY_FILE} doesn't exist")
  endif()
else()
  unset(ML_CONF_OVERLAY_FILE)
endif()

if(${CONFIG_TFLM_FEATURE} MATCHES y)
  set(TFLM_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BASE_BOARD}_tflm.overlay")
  if(NOT EXISTS "${TFLM_OVERLAY_FILE}")
    message(FATAL_ERROR "${TFLM_OVERLAY_FILE} doesn't exist")
  endif()
  set(TFLM_CONF_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BASE_BOARD}_tflm.conf")
  if(NOT EXISTS "${TFLM_CONF_OVERLAY_FILE}")
    message(FATAL_ERROR "${TFLM_CONF_OVERLAY_FILE} doesn't exist")
  endif()
else()
  unset(TFLM_OVERLAY_FILE)
  unset(TFLM_CONF_OVERLAY_FILE)
endif()

if(${CONFIG_CHIP_NFC_ONBOARDING_PAYLOAD} MATCHES y)
  set(NFC_ONBOARDING_PAYLOAD_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/st25dvxxkc.overlay")
  if(NOT EXISTS "${NFC_ONBOARDING_PAYLOAD_OVERLAY_FILE}")
    message(FATAL_ERROR "${NFC_ONBOARDING_PAYLOAD_OVERLAY_FILE} doesn't exist")
  endif()
else()
  unset(NFC_ONBOARDING_PAYLOAD_OVERLAY_FILE)
endif()

if(${TLNK_USB_DONGLE} MATCHES y)
  set(USB_BOOT_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BASE_BOARD}_usb_boot.overlay")
  if(NOT EXISTS "${USB_BOOT_DTC_OVERLAY_FILE}")
    message(FATAL_ERROR "${USB_BOOT_DTC_OVERLAY_FILE} doesn't exist")
  endif()
  set(USB_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}_usb.overlay")
  if(NOT EXISTS "${USB_DTC_OVERLAY_FILE}")
    message(FATAL_ERROR "${USB_DTC_OVERLAY_FILE} doesn't exist")
  endif()
  set(USB_CONF_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}_usb.conf")
  if(NOT EXISTS "${USB_CONF_OVERLAY_FILE}")
    message(FATAL_ERROR "${USB_CONF_OVERLAY_FILE} doesn't exist")
  endif()
else()
  unset(USB_BOOT_DTC_OVERLAY_FILE)
  unset(USB_DTC_OVERLAY_FILE)
  unset(USB_CONF_OVERLAY_FILE)
endif()

set(LOCAL_BOARD_CONF_FILE "${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD}.conf")
if(NOT EXISTS "${LOCAL_BOARD_CONF_FILE}")
  message(STATUS "${LOCAL_BOARD_CONF_FILE} doesn't exist")
  unset(LOCAL_BOARD_CONF_FILE)
endif()

# Set the default config files before checking LZMA.
if(NOT CONF_FILE)
  set(CONF_FILE ${USB_CONF_OVERLAY_FILE} ${MARS_CONF_OVERLAY_FILE} ${ZEPHYR_VERSION_OVERLAY_FILE} prj.conf ${TFLM_CONF_OVERLAY_FILE} ${ML_CONF_OVERLAY_FILE} ${LOCAL_BOARD_CONF_FILE})
endif()

# Read flash layout settings before Zephyr loads Kconfig.
set(COMPRESS_LZMA_KCONFIG "")
set(CHIP_OTA_REQUESTOR_KCONFIG "CONFIG_CHIP_OTA_REQUESTOR=y")
set(LZMA_CONF_NAME OFF)
string(REPLACE " " ";" LZMA_CONF_FILES "${CONF_FILE};${EXTRA_CONF_FILE}")
foreach(conf_file IN LISTS LZMA_CONF_FILES)
  if(NOT conf_file)
    continue()
  endif()
  get_filename_component(conf_name "${conf_file}" NAME)
  if(conf_name MATCHES "lzma")
    set(LZMA_CONF_NAME ON)
  endif()
  if(NOT IS_ABSOLUTE "${conf_file}")
    set(conf_file "${CMAKE_CURRENT_SOURCE_DIR}/${conf_file}")
  endif()
  if(EXISTS "${conf_file}")
    foreach(symbol COMPRESS_LZMA CHIP_OTA_REQUESTOR)
      file(STRINGS "${conf_file}" settings REGEX "^(CONFIG_${symbol}=[yn]|# CONFIG_${symbol} is not set)$")
      if(settings)
        list(GET settings -1 ${symbol}_KCONFIG)
      endif()
    endforeach()
  endif()
endforeach()

if(ALIRO_FLASH_OVERLAY_DIR)
  # Command-line Kconfig assignments override configuration files.
  foreach(symbol COMPRESS_LZMA CHIP_OTA_REQUESTOR)
    if(DEFINED CONFIG_${symbol})
      set(${symbol}_KCONFIG "CONFIG_${symbol}=${CONFIG_${symbol}}")
    elseif(DEFINED CLI_CONFIG_${symbol})
      set(${symbol}_KCONFIG "CONFIG_${symbol}=${CLI_CONFIG_${symbol}}")
    endif()
  endforeach()
endif()

if((${CONFIG_COMPRESS_LZMA} MATCHES y) OR (COMPRESS_LZMA_KCONFIG STREQUAL "CONFIG_COMPRESS_LZMA=y") OR
   (LZMA_CONF_NAME AND COMPRESS_LZMA_KCONFIG STREQUAL "" AND NOT CONFIG_COMPRESS_LZMA STREQUAL "n"))
  set(BOOT_CONF_OVERLAY_FILE "${CHIP_ROOT}/config/telink/app/bootloader_compress_lzma.conf")
  set(FLASH_LAYOUT_SUFFIX "_lzma")
else()
  set(BOOT_CONF_OVERLAY_FILE "${CHIP_ROOT}/config/telink/app/bootloader.conf")
  set(FLASH_LAYOUT_SUFFIX "")
endif()
if(NOT EXISTS "${BOOT_CONF_OVERLAY_FILE}")
  message(FATAL_ERROR "${BOOT_CONF_OVERLAY_FILE} doesn't exist")
endif()

if((${CONFIG_USB_TELINK_B9X} MATCHES y) OR (${CONFIG_USB_TELINK_TLX} MATCHES y))
  set(BOOT_USB_CONF_OVERLAY_FILE "${CHIP_ROOT}/config/telink/app/bootloader_usb.conf")
  if(NOT EXISTS "${BOOT_USB_CONF_OVERLAY_FILE}")
    message(FATAL_ERROR "${BOOT_USB_CONF_OVERLAY_FILE} doesn't exist")
  endif()
else()
  unset(BOOT_USB_CONF_OVERLAY_FILE)
endif()

set(GLOBAL_BOOT_CONF_OVERLAY_FILE "${BOOT_CONF_OVERLAY_FILE} ${BOOT_USB_CONF_OVERLAY_FILE}")

set(LOCAL_DTC_OVERLAY_FILE "${CMAKE_CURRENT_SOURCE_DIR}/boards/${BASE_BOARD}.overlay")
if(NOT EXISTS "${LOCAL_DTC_OVERLAY_FILE}")
  message(STATUS "${LOCAL_DTC_OVERLAY_FILE} doesn't exist")
  unset(LOCAL_DTC_OVERLAY_FILE)
endif()

set(GLOBAL_BOOT_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BASE_BOARD}.overlay")
if(NOT EXISTS "${GLOBAL_BOOT_DTC_OVERLAY_FILE}")
  message(STATUS "${GLOBAL_BOOT_DTC_OVERLAY_FILE} doesn't exist")
  unset(GLOBAL_BOOT_DTC_OVERLAY_FILE)
endif()

set(GLOBAL_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BOARD}.overlay")
if(NOT EXISTS "${GLOBAL_DTC_OVERLAY_FILE}")
  message(STATUS "${GLOBAL_DTC_OVERLAY_FILE} doesn't exist")
  unset(GLOBAL_DTC_OVERLAY_FILE)
endif()

if(ALIRO_FLASH_OVERLAY_DIR)
  if((CHIP_OTA_REQUESTOR_KCONFIG STREQUAL "CONFIG_CHIP_OTA_REQUESTOR=y" AND FLASH_LAYOUT_SUFFIX STREQUAL "_lzma") OR
     (NOT CHIP_OTA_REQUESTOR_KCONFIG STREQUAL "CONFIG_CHIP_OTA_REQUESTOR=y" AND NOT FLASH_LAYOUT_SUFFIX))
    set(ALIRO_FLASH_OVERLAY_FILE "${ALIRO_FLASH_OVERLAY_DIR}/${BASE_BOARD}_${FLASH_SIZE}_flash${FLASH_LAYOUT_SUFFIX}.overlay")
    if(EXISTS "${ALIRO_FLASH_OVERLAY_FILE}")
      set(FLASH_DTC_OVERLAY_FILE "${ALIRO_FLASH_OVERLAY_FILE}")
    endif()
  endif()
endif()

if(NOT FLASH_DTC_OVERLAY_FILE)
  set(FLASH_DTC_OVERLAY_FILE "${CHIP_ROOT}/src/platform/telink/${BASE_BOARD}_${FLASH_SIZE}_flash${FLASH_LAYOUT_SUFFIX}.overlay")
endif()
message(STATUS "Telink flash overlay: ${FLASH_DTC_OVERLAY_FILE}")
if(NOT EXISTS "${FLASH_DTC_OVERLAY_FILE}")
  message(STATUS "${FLASH_DTC_OVERLAY_FILE} doesn't exist")
  unset(FLASH_DTC_OVERLAY_FILE)
endif()

if(DTC_OVERLAY_FILE)
  set(DTC_OVERLAY_FILE
    "${DTC_OVERLAY_FILE} ${GLOBAL_DTC_OVERLAY_FILE} ${USB_DTC_OVERLAY_FILE} ${MARS_DTC_OVERLAY_FILE} ${FLASH_DTC_OVERLAY_FILE} ${LOCAL_DTC_OVERLAY_FILE} ${TFLM_OVERLAY_FILE} ${NFC_ONBOARDING_PAYLOAD_OVERLAY_FILE}"
    CACHE STRING "" FORCE
  )
else()
  set(DTC_OVERLAY_FILE ${GLOBAL_DTC_OVERLAY_FILE} ${USB_DTC_OVERLAY_FILE} ${MARS_DTC_OVERLAY_FILE} ${FLASH_DTC_OVERLAY_FILE} ${LOCAL_DTC_OVERLAY_FILE} ${TFLM_OVERLAY_FILE} ${NFC_ONBOARDING_PAYLOAD_OVERLAY_FILE})
endif()

# Load NCS/Zephyr build system
list(APPEND ZEPHYR_EXTRA_MODULES ${CHIP_ROOT}/config/telink/chip-module)
find_package(Zephyr HINTS $ENV{ZEPHYR_BASE})

# deep-sleep platform workaround
if(CONFIG_PM AND (CONFIG_SOC_SERIES_RISCV_TELINK_B9X_RETENTION OR CONFIG_SOC_SERIES_RISCV_TELINK_TLX_RETENTION))
  zephyr_link_libraries(
    -Wl,--wrap,bt_is_ready
  )
endif()

# catch chip::Ble::BleLayer::IndicateBleClosing means NFC commissioning complete
# see void NetworkCommissioningCluster::SendNonConcurrentConnectNetworkResponse()
if(CONFIG_CHIP_NFC_BASED_COMMISSIONING AND NOT CONFIG_CHIP_ENABLE_CONCURRENT_CONNECTION)
  zephyr_link_libraries(
    -Wl,--wrap,_ZN4chip3Ble8BleLayer18IndicateBleClosingEv
  )
endif()
