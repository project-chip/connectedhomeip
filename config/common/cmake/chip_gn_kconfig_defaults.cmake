#
# Copyright (c) 2024-2025 Project CHIP Authors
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
#

#
# @file
# CMake for CHIP library configuration common to all platforms
#

matter_add_gn_arg_bool("chip_logging" CONFIG_LOG)
matter_add_gn_arg_bool("chip_enable_thread" CONFIG_OPENTHREAD)
matter_add_gn_arg_bool("chip_with_lwip" CONFIG_CHIP_WITH_LWIP)
matter_add_gn_arg_bool("chip_config_network_layer_ble" CONFIG_BT)
matter_add_gn_arg_bool("chip_inet_config_enable_ipv4" CONFIG_CHIP_IPV4)
matter_add_gn_arg_bool("chip_persist_subscriptions" CONFIG_CHIP_PERSISTENT_SUBSCRIPTIONS)
matter_add_gn_arg_bool("chip_monolithic_tests" CONFIG_CHIP_BUILD_TESTS)
matter_add_gn_arg_bool("chip_inet_config_enable_tcp_endpoint" CONFIG_CHIP_INET_ENABLE_TCP_ENDPOINT)
matter_add_gn_arg_bool("chip_error_logging" CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 1)
matter_add_gn_arg_bool("chip_progress_logging" CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 3)
matter_add_gn_arg_bool("chip_detail_logging" CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 4)
matter_add_gn_arg_bool("chip_automation_logging" CONFIG_MATTER_LOG_LEVEL GREATER_EQUAL 5)
matter_add_gn_arg_bool("chip_malloc_sys_heap" CONFIG_CHIP_MALLOC_SYS_HEAP)
matter_add_gn_arg_bool("chip_enable_wifi" CONFIG_CHIP_WIFI)
matter_add_gn_arg_bool("chip_enable_ethernet" CONFIG_CHIP_ETHERNET)
matter_add_gn_arg_bool("chip_system_config_provide_statistics" CONFIG_CHIP_STATISTICS)
matter_add_gn_arg_bool("chip_enable_icd_server" CONFIG_CHIP_ENABLE_ICD_SUPPORT)
matter_add_gn_arg_bool("chip_enable_icd_lit" CONFIG_CHIP_ICD_LIT_SUPPORT)
matter_add_gn_arg_bool("chip_enable_icd_dsls" CONFIG_CHIP_ICD_DSLS_SUPPORT)
matter_add_gn_arg_bool("chip_enable_ota_requestor" CONFIG_CHIP_OTA_REQUESTOR)
matter_add_gn_arg_bool("chip_crypto_psa_aead_single_part" CONFIG_CHIP_CRYPTO_PSA_AEAD_SINGLE_PART)
matter_add_gn_arg_bool("chip_crypto_psa_log_error_location" CONFIG_CHIP_CRYPTO_PSA_LOG_ERROR_LOCATION)
matter_add_gn_arg_bool("chip_enable_read_client" CONFIG_CHIP_ENABLE_READ_CLIENT)
matter_add_gn_arg_bool("chip_build_controller" CONFIG_CHIP_BUILD_CONTROLLER)
matter_add_gn_arg_bool("chip_config_enable_groupcast" CONFIG_CHIP_ENABLE_GROUPCAST)
matter_add_gn_arg_bool("chip_device_config_enable_wifipaf" CONFIG_CHIP_WIFI_PAF)

# Allows to set chip_stack_lock_tracking level
# Required in case default value needs to be set to "none" for optimization
matter_add_gn_arg_string("chip_stack_lock_tracking" "${CONFIG_CHIP_STACK_LOCK_TRACKING}")

if(CONFIG_OPENTHREAD)
    matter_add_gn_arg("chip_device_config_thread_network_endpoint_id" ${CONFIG_CHIP_THREAD_NETWORK_ENDPOINT_ID})
    matter_add_gn_arg_bool("chip_openthread_ftd" CONFIG_CHIP_OPENTHREAD_FTD)
    matter_add_gn_arg_bool("chip_system_config_use_openthread_inet_endpoints" CONFIG_CHIP_USE_OT_ENDPOINT)
    matter_add_gn_arg_bool ("chip_system_config_use_sockets" NOT CONFIG_CHIP_USE_OT_ENDPOINT AND NOT CONFIG_CHIP_WITH_LWIP)
    matter_add_gn_arg_bool ("chip_openthread_border_router" CONFIG_OPENTHREAD_BORDER_ROUTER)
endif()

if(CONFIG_DEBUG)
    matter_add_gn_arg_bool("optimize_debug" true)
    matter_add_gn_arg_string("optimize_debug_level" "${CONFIG_CHIP_OPTIMIZE_DEBUG_LEVEL}")
    matter_add_gn_arg_string("symbol_level" "2")
else()
    matter_add_gn_arg_bool("is_debug" false)
    matter_add_gn_arg_bool("optimize_for_size" true)
endif()

if(CONFIG_CHIP_ROTATING_DEVICE_ID)
    matter_add_gn_arg_bool("chip_enable_rotating_device_id" TRUE)
    matter_add_gn_arg_bool("chip_enable_additional_data_advertising" TRUE)
endif()

if(CONFIG_CHIP_CRYPTO_MBEDTLS)
    matter_add_gn_arg_string("chip_crypto" "mbedtls")
elseif(CONFIG_CHIP_CRYPTO_PLATFORM)
    matter_add_gn_arg_string("chip_crypto" "platform")
elseif(CONFIG_CHIP_CRYPTO_PSA)
    matter_add_gn_arg_string("chip_crypto" "psa")
endif()

if(CONFIG_CHIP_CRYPTO_SPAKE2P_MBEDTLS)
    matter_add_gn_arg_string("chip_crypto_spake2p" "mbedtls")
elseif(CONFIG_CHIP_CRYPTO_SPAKE2P_PSA)
    matter_add_gn_arg_string("chip_crypto_spake2p" "psa")
elseif(CONFIG_CHIP_CRYPTO_SPAKE2P_CUSTOM)
    matter_add_gn_arg_string("chip_crypto_spake2p" "custom")
endif()

if(NOT CONFIG_CHIP_DEBUG_SYMBOLS)
    matter_add_gn_arg_string("symbol_level" "0")
endif()

if(CONFIG_CHIP_STRIP_SYMBOLS)
    matter_add_gn_arg_bool("strip_symbols" true)
endif()

if(CONFIG_CHIP_FACTORY_DATA OR CONFIG_CHIP_FACTORY_DATA_CUSTOM_BACKEND)
    matter_add_gn_arg_bool("chip_use_transitional_commissionable_data_provider" FALSE)
    matter_add_gn_arg_bool("chip_use_transitional_device_instance_info_provider" FALSE)
endif()

if (CONFIG_CHIP_BUILD_TESTS)
    matter_add_gn_arg_bool("chip_with_nlfaultinjection" CONFIG_CHIP_BUILD_NL_FAULT_INJECTION)
endif()