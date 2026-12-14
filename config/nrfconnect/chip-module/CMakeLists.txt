#
#   Copyright (c) 2020-2023 Project CHIP Authors
#
#   Licensed under the Apache License, Version 2.0 (the "License");
#   you may not use this file except in compliance with the License.
#   You may obtain a copy of the License at
#
#       http://www.apache.org/licenses/LICENSE-2.0
#
#   Unless required by applicable law or agreed to in writing, software
#   distributed under the License is distributed on an "AS IS" BASIS,
#   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#   See the License for the specific language governing permissions and
#   limitations under the License.
#

#
#   @file
#     CMake sub-project defining 'chip' target which represents CHIP library
#     and other optional libraries like unit tests, built with 'nrfconnect'
#     platform.
#     Since CHIP doesn't provide native CMake support, ExternalProject
#     module is used to build the required artifacts with GN meta-build
#     system. It is assumed that find_package(Zephyr) has been called before
#     including this file.
#

if (CONFIG_CHIP)

include(ExternalProject)
include(../../zephyr/zephyr-util.cmake)
include(generate_factory_data.cmake)

# ==============================================================================
# Prepare CHIP configuration based on the project Kconfig configuration
# ==============================================================================

# Set paths

if (NOT CHIP_ROOT)
    get_filename_component(CHIP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../.. REALPATH)
endif()

if (CONFIG_CHIP_APP_ZAP_DIR)
    string(CONFIGURE "${CONFIG_CHIP_APP_ZAP_DIR}" app_zap_dir)
    get_filename_component(CHIP_APP_ZAP_DIR ${app_zap_dir} REALPATH)
elseif (NOT CHIP_APP_ZAP_DIR)
    get_filename_component(CHIP_APP_ZAP_DIR ${CHIP_ROOT}/zzz_generated/app-common REALPATH)
endif()

get_filename_component(GN_ROOT_TARGET ${CHIP_ROOT}/config/nrfconnect/chip-gn REALPATH)
get_filename_component(COMMON_CMAKE_SOURCE_DIR ${CHIP_ROOT}/config/common/cmake REALPATH)

# Get common Cmake sources

include(${COMMON_CMAKE_SOURCE_DIR}/chip_gn_args.cmake)
include(${COMMON_CMAKE_SOURCE_DIR}/chip_gn.cmake)

# Prepare compiler flags
if (CHIP_CFLAGS)
    matter_add_flags("${CHIP_CFLAGS}")
endif()

if (CONFIG_NRF_SECURITY)
    zephyr_include_directories($<TARGET_PROPERTY:mbedtls_external,INTERFACE_INCLUDE_DIRECTORIES>)

    if(CONFIG_BUILD_WITH_TFM)
        zephyr_include_directories($<TARGET_PROPERTY:psa_crypto_config,INTERFACE_INCLUDE_DIRECTORIES>)
    else()
        zephyr_include_directories($<TARGET_PROPERTY:psa_crypto_library_config,INTERFACE_INCLUDE_DIRECTORIES>)
        matter_add_flags(-DTF_PSA_CRYPTO_USER_CONFIG_FILE=<nrf-psa-crypto-user-config.h>)
    endif()

    zephyr_include_directories($<TARGET_PROPERTY:psa_interface,INTERFACE_INCLUDE_DIRECTORIES>)
    if(TARGET platform_cc3xx)
        zephyr_include_directories($<TARGET_PROPERTY:platform_cc3xx,INTERFACE_INCLUDE_DIRECTORIES>)
    endif()
    matter_add_flags(-DMBEDTLS_CONFIG_FILE=<nrf-config.h>)
    matter_add_flags(-DTF_PSA_CRYPTO_CONFIG_FILE=<nrf-psa-crypto-config.h>)
elseif(CONFIG_MBEDTLS)
    zephyr_include_directories($<TARGET_PROPERTY:mbedTLS,INTERFACE_INCLUDE_DIRECTORIES>)
    zephyr_compile_definitions($<TARGET_PROPERTY:mbedTLS,INTERFACE_COMPILE_DEFINITIONS>)
endif()

if (CONFIG_NRF_802154_RADIO_DRIVER)
    zephyr_include_directories($<TARGET_PROPERTY:nrf-802154-driver-interface,INTERFACE_INCLUDE_DIRECTORIES>)
endif()

if (CONFIG_CHIP_LOG_FILE_NAME)
    zephyr_compile_definitions(__FILE__=__FILE_NAME__)
    zephyr_compile_options(-Wno-builtin-macro-redefined)
endif()

zephyr_get_compile_flags(ZEPHYR_CFLAGS_C C)

# Zephyr may emit unqualified TARGET_PROPERTY genex (e.g. $<TARGET_PROPERTY:LTO>)
# that cannot be evaluated by file(GENERATE) in matter_generate_args_tmp_file().
set(ZEPHYR_CFLAGS_C "${ZEPHYR_CFLAGS_C}")
string(REPLACE "$<TARGET_PROPERTY:LTO>" "$<TARGET_PROPERTY:zephyr_interface,LTO>" ZEPHYR_CFLAGS_C "${ZEPHYR_CFLAGS_C}")
matter_add_cflags("${ZEPHYR_CFLAGS_C}")
zephyr_get_compile_flags(ZEPHYR_CFLAGS_CC CXX)
set(ZEPHYR_CFLAGS_CC "${ZEPHYR_CFLAGS_CC}")
string(REPLACE "$<TARGET_PROPERTY:LTO>" "$<TARGET_PROPERTY:zephyr_interface,LTO>" ZEPHYR_CFLAGS_CC "${ZEPHYR_CFLAGS_CC}")
matter_add_cxxflags("${ZEPHYR_CFLAGS_CC}")
zephyr_get_gnu_cpp_standard(ZEPHYR_GNU_CPP_STD)
matter_add_cxxflags(${ZEPHYR_GNU_CPP_STD})

# Set up custom OpenThread configuration

if (CONFIG_CHIP_OPENTHREAD_CONFIG)
    get_filename_component(CHIP_OPENTHREAD_CONFIG
        ${CONFIG_CHIP_OPENTHREAD_CONFIG}
        REALPATH
        BASE_DIR ${CMAKE_SOURCE_DIR}
    )
    zephyr_set_openthread_config(${CHIP_OPENTHREAD_CONFIG})
endif()

# Set up Zephyr symbol level

if (NOT CONFIG_CHIP_DEBUG_SYMBOLS)
    set_compiler_property(PROPERTY debug -g0)
endif()

# Determine if ccache should be used

get_property(CHIP_COMPILER_LAUNCHER GLOBAL PROPERTY RULE_LAUNCH_COMPILE)

# ==============================================================================
# Generate configuration for CHIP GN build system
# ==============================================================================

matter_common_gn_args(
    DEBUG           CONFIG_DEBUG
    LIB_SHELL       CONFIG_CHIP_LIB_SHELL
    LIB_TESTS       CONFIG_CHIP_BUILD_TESTS
    PROJECT_CONFIG  ${CONFIG_CHIP_PROJECT_CONFIG}
    DEVICE_INFO_EXAMPLE_PROVIDER CONFIG_CHIP_EXAMPLE_DEVICE_INFO_PROVIDER
)
matter_add_gn_arg_string("zephyr_ar"                              ${CMAKE_AR})
matter_add_gn_arg_string("zephyr_cc"                              ${CMAKE_C_COMPILER})
matter_add_gn_arg_string("zephyr_cxx"                             ${CMAKE_CXX_COMPILER})
matter_add_gn_arg_string("chip_app_zap_dir"                       ${CHIP_APP_ZAP_DIR})
matter_add_gn_arg_bool  ("chip_logging"                           CONFIG_LOG)
matter_add_gn_arg_bool  ("chip_enable_thread"                     CONFIG_OPENTHREAD)
matter_add_gn_arg_bool  ("chip_openthread_ftd"                    CONFIG_OPENTHREAD_FTD)
matter_add_gn_arg_bool  ("chip_config_network_layer_ble"          CONFIG_BT)
matter_add_gn_arg_bool  ("chip_inet_config_enable_ipv4"           CONFIG_CHIP_IPV4)
matter_add_gn_arg_bool  ("chip_enable_nfc_onboarding_payload"     CONFIG_CHIP_NFC_ONBOARDING_PAYLOAD)
matter_add_gn_arg_bool  ("chip_enable_ota_requestor"              CONFIG_CHIP_OTA_REQUESTOR)
matter_add_gn_arg_bool  ("chip_persist_subscriptions"             CONFIG_CHIP_PERSISTENT_SUBSCRIPTIONS)
matter_add_gn_arg_bool  ("chip_monolithic_tests"                  CONFIG_CHIP_BUILD_TESTS)
matter_add_gn_arg_bool  ("chip_inet_config_enable_tcp_endpoint"   FALSE)
matter_add_gn_arg_bool  ("chip_error_logging"                     CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 1)
matter_add_gn_arg_bool  ("chip_progress_logging"                  CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 3)
matter_add_gn_arg_bool  ("chip_detail_logging"                    CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 4)
matter_add_gn_arg_bool  ("chip_automation_logging"                FALSE)
matter_add_gn_arg_bool  ("chip_malloc_sys_heap"                   CONFIG_CHIP_MALLOC_SYS_HEAP)
matter_add_gn_arg_bool  ("chip_enable_wifi"                       CONFIG_WIFI_NRF70)
matter_add_gn_arg_bool  ("chip_system_config_provide_statistics"  CONFIG_CHIP_STATISTICS)
matter_add_gn_arg_bool  ("chip_enable_icd_server"                 CONFIG_CHIP_ENABLE_ICD_SUPPORT)
matter_add_gn_arg_bool  ("chip_enable_factory_data"               CONFIG_CHIP_FACTORY_DATA_NRFCONNECT_BACKEND)
matter_add_gn_arg_bool  ("chip_enable_read_client"                CONFIG_CHIP_ENABLE_READ_CLIENT)
matter_add_gn_arg_bool  ("chip_mdns_minimal"                      CONFIG_WIFI_NRF70)
matter_add_gn_arg_bool  ("chip_config_enable_groupcast"           CONFIG_CHIP_ENABLE_GROUPCAST)
matter_add_gn_arg_bool  ("chip_mdns_platform"                     CONFIG_OPENTHREAD)
matter_add_gn_arg_bool  ("enable_im_pretty_print"                 CONFIG_CHIP_IM_PRETTY_PRINT)

matter_add_gn_arg_bool  ("chip_system_config_use_sockets"                   NOT CONFIG_CHIP_USE_OPENTHREAD_ENDPOINT)
matter_add_gn_arg_bool  ("chip_system_config_use_openthread_inet_endpoints" CONFIG_CHIP_USE_OPENTHREAD_ENDPOINT)

if (CONFIG_CHIP_ENABLE_ICD_SUPPORT)
    matter_add_gn_arg_bool  ("chip_enable_icd_lit"                       CONFIG_CHIP_ICD_LIT_SUPPORT)
    matter_add_gn_arg_bool  ("chip_enable_icd_checkin"                   CONFIG_CHIP_ICD_CHECK_IN_SUPPORT)
    matter_add_gn_arg_bool  ("chip_enable_icd_user_active_mode_trigger"  CONFIG_CHIP_ICD_UAT_SUPPORT)
    matter_add_gn_arg_bool  ("chip_enable_icd_dsls"                      CONFIG_CHIP_ICD_DSLS_SUPPORT)
    matter_add_gn_arg_bool  ("chip_icd_report_on_active_mode"            CONFIG_CHIP_ICD_REPORT_ON_ACTIVE_MODE)
endif()

if (CONFIG_CHIP_FACTORY_DATA OR CONFIG_CHIP_FACTORY_DATA_CUSTOM_BACKEND)
    matter_add_gn_arg_bool("chip_use_transitional_commissionable_data_provider"  FALSE)
    matter_add_gn_arg_bool("chip_use_transitional_device_instance_info_provider" FALSE)
endif()

if (CONFIG_CHIP_ROTATING_DEVICE_ID)
    matter_add_gn_arg_bool("chip_enable_rotating_device_id"          TRUE)
    matter_add_gn_arg_bool("chip_enable_additional_data_advertising" TRUE)
endif()

if(CONFIG_WIFI_NRF70)
    matter_add_gn_arg_string("chip_mdns" "minimal")
elseif (CONFIG_OPENTHREAD)
    matter_add_gn_arg_string("chip_mdns" "platform")
else()
    matter_add_gn_arg_string("chip_mdns" "none")
endif()

if (CONFIG_CHIP_CRYPTO_PSA)
    matter_add_gn_arg_string("chip_crypto"                      "psa")
    matter_add_gn_arg_bool  ("chip_crypto_psa_aead_single_part" CONFIG_CHIP_CRYPTO_PSA_AEAD_SINGLE_PART)
    matter_add_gn_arg_bool  ("chip_use_cracen_kmu"              CONFIG_CHIP_STORE_KEYS_IN_KMU)
endif()


if(CONFIG_CHIP_CRYPTO_PSA AND CONFIG_PSA_WANT_ALG_SPAKE2P_MATTER)
    matter_add_gn_arg_string("chip_crypto_spake2p" "psa")
endif()

if (BOARD STREQUAL "native_sim")
    matter_add_gn_arg_string("target_cpu" "x86")
elseif (BOARD STREQUAL "native_sim/native/64")
    matter_add_gn_arg_string("target_cpu" "x64")
endif()

if (NOT CONFIG_CHIP_DEBUG_SYMBOLS)
    matter_add_gn_arg_string("symbol_level" "0")
endif()

if (CONFIG_CHIP_LOG_FILE_NAME)
    matter_add_gn_arg_bool("warn_builtin_macro_redefined" FALSE)
endif()

if (CHIP_COMPILER_LAUNCHER)
    matter_add_gn_arg_string("pw_command_launcher" ${CHIP_COMPILER_LAUNCHER})
endif()

if (CONFIG_CHIP_PW_RPC)
    set(PIGWEED_DIR "//third_party/pigweed/repo")
    matter_add_gn_arg_string("pw_assert_BACKEND" ${PIGWEED_DIR}/pw_assert_log:check_backend)
    matter_add_gn_arg_string("pw_log_BACKEND" ${PIGWEED_DIR}/pw_log_basic)
    matter_add_gn_arg("pw_build_LINK_DEPS" [\"${PIGWEED_DIR}/pw_assert:impl\",\ \"${PIGWEED_DIR}/pw_log:impl\"])
endif()

# Inform users that they use not-optimized settings backend for the nRF54LX series.
if(CONFIG_SOC_SERIES_NRF54L AND CONFIG_SETTINGS_NVS)
    message(WARNING "
    The nRF54L series is not optimized for the NVS settings backend due to RRAM specifications.
    Consider using the CONFIG_SETTINGS_ZMS Kconfig option, which is recommended for this type of non-volatile memory.")
endif()

<<<<<<< HEAD
matter_generate_args_tmp_file()
=======
# ==============================================================================
# Generate configuration for CHIP GN build system
# ==============================================================================

# Generates the GN arguments file for the Matter library build. It must be called
# when all Zephyr modules have been processed, because the arguments include the
# Zephyr include directories, definitions and compile options.
function(nrfconnect_generate_gn_args args_file chip_app_zap_dir)
    set(CHIP_APP_ZAP_DIR ${chip_app_zap_dir})

    # Prepare compiler flags
    if (CHIP_CFLAGS)
        matter_add_flags("${CHIP_CFLAGS}")
    endif()

    if (CONFIG_NRF_SECURITY)
        zephyr_include_directories($<TARGET_PROPERTY:mbedtls_external,INTERFACE_INCLUDE_DIRECTORIES>)

        if(CONFIG_BUILD_WITH_TFM)
            zephyr_include_directories($<TARGET_PROPERTY:psa_crypto_config,INTERFACE_INCLUDE_DIRECTORIES>)
        else()
            zephyr_include_directories($<TARGET_PROPERTY:psa_crypto_library_config,INTERFACE_INCLUDE_DIRECTORIES>)
            matter_add_flags(-DTF_PSA_CRYPTO_USER_CONFIG_FILE=<nrf-psa-crypto-user-config.h>)
        endif()

        zephyr_include_directories($<TARGET_PROPERTY:psa_interface,INTERFACE_INCLUDE_DIRECTORIES>)
        if(TARGET platform_cc3xx)
            zephyr_include_directories($<TARGET_PROPERTY:platform_cc3xx,INTERFACE_INCLUDE_DIRECTORIES>)
        endif()
        if(CONFIG_MBEDTLS AND CONFIG_MBEDTLS_CONFIG_FILE)
            matter_add_flags(-DMBEDTLS_CONFIG_FILE=<${CONFIG_MBEDTLS_CONFIG_FILE}>)
        endif()
        matter_add_flags(-DTF_PSA_CRYPTO_CONFIG_FILE=<nrf-psa-crypto-config.h>)
    elseif(CONFIG_MBEDTLS)
        zephyr_include_directories($<TARGET_PROPERTY:mbedTLS,INTERFACE_INCLUDE_DIRECTORIES>)
        zephyr_compile_definitions($<TARGET_PROPERTY:mbedTLS,INTERFACE_COMPILE_DEFINITIONS>)
    endif()

    if (CONFIG_NRF_802154_RADIO_DRIVER)
        zephyr_include_directories($<TARGET_PROPERTY:nrf-802154-driver-interface,INTERFACE_INCLUDE_DIRECTORIES>)
    endif()

    if (CONFIG_CHIP_LOG_FILE_NAME)
        zephyr_compile_definitions(__FILE__=__FILE_NAME__)
        zephyr_compile_options(-Wno-builtin-macro-redefined)
    endif()

    zephyr_get_compile_flags(ZEPHYR_CFLAGS_C C)

    # Zephyr may emit unqualified TARGET_PROPERTY genex (e.g. $<TARGET_PROPERTY:LTO>)
    # that cannot be evaluated by file(GENERATE) in matter_generate_args_tmp_file().
    set(ZEPHYR_CFLAGS_C "${ZEPHYR_CFLAGS_C}")
    string(REPLACE "$<TARGET_PROPERTY:LTO>" "$<TARGET_PROPERTY:zephyr_interface,LTO>" ZEPHYR_CFLAGS_C "${ZEPHYR_CFLAGS_C}")
    matter_add_cflags("${ZEPHYR_CFLAGS_C}")
    zephyr_get_compile_flags(ZEPHYR_CFLAGS_CC CXX)
    set(ZEPHYR_CFLAGS_CC "${ZEPHYR_CFLAGS_CC}")
    string(REPLACE "$<TARGET_PROPERTY:LTO>" "$<TARGET_PROPERTY:zephyr_interface,LTO>" ZEPHYR_CFLAGS_CC "${ZEPHYR_CFLAGS_CC}")
    matter_add_cxxflags("${ZEPHYR_CFLAGS_CC}")
    zephyr_get_gnu_cpp_standard(ZEPHYR_GNU_CPP_STD)
    matter_add_cxxflags(${ZEPHYR_GNU_CPP_STD})

    # Determine if ccache should be used

    get_property(CHIP_COMPILER_LAUNCHER GLOBAL PROPERTY RULE_LAUNCH_COMPILE)

    matter_common_gn_args(
        DEBUG           CONFIG_DEBUG
        LIB_SHELL       CONFIG_CHIP_LIB_SHELL
        LIB_TESTS       CONFIG_CHIP_BUILD_TESTS
        PROJECT_CONFIG  ${CONFIG_CHIP_PROJECT_CONFIG}
        DEVICE_INFO_EXAMPLE_PROVIDER CONFIG_CHIP_EXAMPLE_DEVICE_INFO_PROVIDER
    )
    matter_add_gn_arg_string("zephyr_ar"                              ${CMAKE_AR})
    matter_add_gn_arg_string("zephyr_cc"                              ${CMAKE_C_COMPILER})
    matter_add_gn_arg_string("zephyr_cxx"                             ${CMAKE_CXX_COMPILER})
    matter_add_gn_arg_string("chip_app_zap_dir"                       ${CHIP_APP_ZAP_DIR})
    matter_add_gn_arg_bool  ("chip_logging"                           CONFIG_LOG)
    matter_add_gn_arg_bool  ("chip_enable_thread"                     CONFIG_OPENTHREAD)
    matter_add_gn_arg_bool  ("chip_openthread_ftd"                    CONFIG_OPENTHREAD_FTD)
    matter_add_gn_arg_bool  ("chip_config_network_layer_ble"          CONFIG_BT)
    matter_add_gn_arg_bool  ("chip_inet_config_enable_ipv4"           CONFIG_CHIP_IPV4)
    matter_add_gn_arg_bool  ("chip_enable_nfc_onboarding_payload"     CONFIG_CHIP_NFC_ONBOARDING_PAYLOAD)
    matter_add_gn_arg_bool  ("chip_enable_nfc_based_commissioning"    CONFIG_CHIP_NFC_BASED_COMMISSIONING)
    matter_add_gn_arg_bool  ("chip_use_nfc_onboarding_nrf"            CONFIG_CHIP_NFC_ONBOARDING_PAYLOAD_IMPL_NRF)
    matter_add_gn_arg_bool  ("chip_use_nfc_commissioning_nrf"         CONFIG_CHIP_NFC_BASED_COMMISSIONING_IMPL_NRF)
    matter_add_gn_arg_bool  ("chip_enable_ota_requestor"              CONFIG_CHIP_OTA_REQUESTOR)
    matter_add_gn_arg_bool  ("chip_persist_subscriptions"             CONFIG_CHIP_PERSISTENT_SUBSCRIPTIONS)
    matter_add_gn_arg_bool  ("chip_monolithic_tests"                  CONFIG_CHIP_BUILD_TESTS)
    matter_add_gn_arg_bool  ("chip_inet_config_enable_tcp_endpoint"   FALSE)
    matter_add_gn_arg_bool  ("chip_error_logging"                     CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 1)
    matter_add_gn_arg_bool  ("chip_progress_logging"                  CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 3)
    matter_add_gn_arg_bool  ("chip_detail_logging"                    CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 4)
    matter_add_gn_arg_bool  ("chip_automation_logging"                FALSE)
    matter_add_gn_arg_bool  ("chip_malloc_sys_heap"                   CONFIG_CHIP_MALLOC_SYS_HEAP)
    matter_add_gn_arg_bool  ("chip_enable_wifi"                       CONFIG_WIFI_NRF70)
    matter_add_gn_arg_bool  ("chip_system_config_provide_statistics"  CONFIG_CHIP_STATISTICS)
    matter_add_gn_arg_bool  ("chip_enable_icd_server"                 CONFIG_CHIP_ENABLE_ICD_SUPPORT)
    matter_add_gn_arg_bool  ("chip_enable_factory_data"               CONFIG_CHIP_FACTORY_DATA_NRFCONNECT_BACKEND)
    matter_add_gn_arg_bool  ("chip_enable_read_client"                CONFIG_CHIP_ENABLE_READ_CLIENT)
    matter_add_gn_arg_bool  ("chip_mdns_minimal"                      CONFIG_WIFI_NRF70)
    matter_add_gn_arg_bool  ("chip_config_enable_groupcast"           CONFIG_CHIP_ENABLE_GROUPCAST)
    matter_add_gn_arg_bool  ("chip_mdns_platform"                     CONFIG_OPENTHREAD)
    matter_add_gn_arg_bool  ("enable_im_pretty_print"                 CONFIG_CHIP_IM_PRETTY_PRINT)

    matter_add_gn_arg_bool  ("chip_system_config_use_sockets"                   NOT CONFIG_CHIP_USE_OPENTHREAD_ENDPOINT)
    matter_add_gn_arg_bool  ("chip_system_config_use_openthread_inet_endpoints" CONFIG_CHIP_USE_OPENTHREAD_ENDPOINT)

    if (CONFIG_CHIP_ENABLE_ICD_SUPPORT)
        matter_add_gn_arg_bool  ("chip_enable_icd_lit"                       CONFIG_CHIP_ICD_LIT_SUPPORT)
        matter_add_gn_arg_bool  ("chip_enable_icd_checkin"                   CONFIG_CHIP_ICD_CHECK_IN_SUPPORT)
        matter_add_gn_arg_bool  ("chip_enable_icd_user_active_mode_trigger"  CONFIG_CHIP_ICD_UAT_SUPPORT)
        matter_add_gn_arg_bool  ("chip_enable_icd_dsls"                      CONFIG_CHIP_ICD_DSLS_SUPPORT)
        matter_add_gn_arg_bool  ("chip_icd_report_on_active_mode"            CONFIG_CHIP_ICD_REPORT_ON_ACTIVE_MODE)
    endif()

    if (CONFIG_CHIP_FACTORY_DATA OR CONFIG_CHIP_FACTORY_DATA_CUSTOM_BACKEND)
        matter_add_gn_arg_bool("chip_use_transitional_commissionable_data_provider"  FALSE)
        matter_add_gn_arg_bool("chip_use_transitional_device_instance_info_provider" FALSE)
    endif()

    if (CONFIG_CHIP_ROTATING_DEVICE_ID)
        matter_add_gn_arg_bool("chip_enable_rotating_device_id"          TRUE)
        matter_add_gn_arg_bool("chip_enable_additional_data_advertising" TRUE)
    endif()

    if(CONFIG_WIFI_NRF70)
        matter_add_gn_arg_string("chip_mdns" "minimal")
    elseif (CONFIG_OPENTHREAD)
        matter_add_gn_arg_string("chip_mdns" "platform")
    else()
        matter_add_gn_arg_string("chip_mdns" "none")
    endif()

    if (CONFIG_CHIP_CRYPTO_PSA)
        matter_add_gn_arg_string("chip_crypto"                      "psa")
        matter_add_gn_arg_bool  ("chip_crypto_psa_aead_single_part" CONFIG_CHIP_CRYPTO_PSA_AEAD_SINGLE_PART)
        matter_add_gn_arg_bool  ("chip_use_cracen_kmu"              CONFIG_CHIP_STORE_KEYS_IN_KMU)
    endif()


    if(CONFIG_CHIP_CRYPTO_PSA AND CONFIG_PSA_WANT_ALG_SPAKE2P_MATTER)
        matter_add_gn_arg_string("chip_crypto_spake2p" "psa")
    endif()

    if (BOARD STREQUAL "native_sim")
        matter_add_gn_arg_string("target_cpu" "x86")
    elseif (BOARD STREQUAL "native_sim/native/64")
        matter_add_gn_arg_string("target_cpu" "x64")
    endif()

    if (NOT CONFIG_CHIP_DEBUG_SYMBOLS)
        matter_add_gn_arg_string("symbol_level" "0")
    endif()

    if (CONFIG_CHIP_LOG_FILE_NAME)
        matter_add_gn_arg_bool("warn_builtin_macro_redefined" FALSE)
    endif()

    if (CHIP_COMPILER_LAUNCHER)
        matter_add_gn_arg_string("pw_command_launcher" ${CHIP_COMPILER_LAUNCHER})
    endif()

    if (CONFIG_CHIP_PW_RPC)
        set(PIGWEED_DIR "//third_party/pigweed/repo")
        matter_add_gn_arg_string("pw_assert_BACKEND" ${PIGWEED_DIR}/pw_assert_log:check_backend)
        matter_add_gn_arg_string("pw_log_BACKEND" ${PIGWEED_DIR}/pw_log_basic)
        matter_add_gn_arg("pw_build_LINK_DEPS" [\"${PIGWEED_DIR}/pw_assert:impl\",\ \"${PIGWEED_DIR}/pw_log:impl\"])
    endif()

    file(GENERATE OUTPUT "${args_file}" CONTENT ${MATTER_GN_ARGS})
endfunction()

# Zephyr modules processed after this one, such as nrfxlib, still add include
# directories and definitions used by the Matter sources, so generate the GN
# arguments at the end of the Zephyr base directory, when all Zephyr modules
# have been processed. The arguments are expanded now, as deferred calls
# evaluate their arguments in the scope of the given directory.
cmake_language(EVAL CODE "
    cmake_language(DEFER DIRECTORY [[${ZEPHYR_BASE}]] CALL nrfconnect_generate_gn_args
        [[${CMAKE_CURRENT_BINARY_DIR}/args.tmp]] [[${CHIP_APP_ZAP_DIR}]])
")
>>>>>>> 72c6309 ([nrfconnect] Implement NFC-based commissioning (#75804))

# ==============================================================================
# Build chip library
# ==============================================================================

# Create Data Model target
add_library(matter-data-model STATIC)

matter_build(chip
    LIB_TESTS   ${CONFIG_CHIP_BUILD_TESTS}
    DEVICE_INFO_EXAMPLE_PROVIDER ${CONFIG_CHIP_EXAMPLE_DEVICE_INFO_PROVIDER}
    GN_DEPENDENCIES kernel
    LINK_TARGETS matter-data-model
)

# Configure Data Model target
target_link_libraries(matter-data-model PUBLIC zephyr_interface chip)
add_dependencies(app matter-data-model)

# Add empty C source to Data Model target to avoid CMake error due to no sources added to target
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/matter-data-model.c)
target_sources(matter-data-model PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/matter-data-model.c)

set_property(GLOBAL APPEND PROPERTY ZEPHYR_INTERFACE_LIBS chip)
# Make sure that kernel symbols that are only referenced by the Matter libraries are resolved.
target_link_libraries(chip INTERFACE $<TARGET_FILE:kernel>)

if (CONFIG_CHIP_MALLOC_SYS_HEAP_OVERRIDE)
    target_link_options(chip INTERFACE
        -Wl,--wrap=malloc
        -Wl,--wrap=calloc
        -Wl,--wrap=realloc
        -Wl,--wrap=free
        -Wl,--wrap=_malloc_r
        -Wl,--wrap=_calloc_r
        -Wl,--wrap=_realloc_r
        -Wl,--wrap=_free_r
    )
endif()

if (CONFIG_CHIP_LIB_SHELL)
    # Force pulling chip::Shell::Engine::RunMainLoop() in the final binary.
    # Without this workaround, the linker script does not process the shell and
    # init objects defined in MainLoopZephyr.cpp unless the Matter library or
    # the Matter shell library is linked using the '--whole-archive' flag.
    target_link_options(chip INTERFACE
        -Wl,-u,_ZN4chip5Shell6Engine11RunMainLoopEv
    )
endif()

endif() # CONFIG_CHIP
