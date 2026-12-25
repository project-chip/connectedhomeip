/*
 *
 *    Copyright (c) 2020 Project CHIP Authors
 *    Copyright (c) 2019 Google LLC.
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

/**
 *    @file
 *          Platform-specific configuration overrides for the CHIP Inet
 *          Layer on scm1612s platforms using the wise-sdk.
 *
 */

#pragma once

#include <stdint.h>

// ==================== Platform Adaptations ====================

#define INET_CONFIG_ERROR_TYPE int32_t
#define INET_CONFIG_NO_ERROR 0
#define INET_CONFIG_ERROR_MIN 1000000
#define INET_CONFIG_ERROR_MAX 1000999

#ifndef INET_CONFIG_ENABLE_IPV4
#ifdef SL_WIFI
#define INET_CONFIG_ENABLE_IPV4 1
#else /* For Thread only devices */
#define INET_CONFIG_ENABLE_IPV4 0
#endif
#endif

// ========== Platform-specific Configuration Overrides =========

#ifndef INET_CONFIG_NUM_TCP_ENDPOINTS
// TC-SC-8.3 / TC-SC-8.4: Leave room for IPv4 and IPv6 listeners and
// their reserved accept endpoints when a TCP CASE session reconnects.
#define INET_CONFIG_NUM_TCP_ENDPOINTS 8
#endif // INET_CONFIG_NUM_TCP_ENDPOINTS

#ifndef INET_CONFIG_NUM_UDP_ENDPOINTS
#define INET_CONFIG_NUM_UDP_ENDPOINTS 10
#endif // INET_CONFIG_NUM_UDP_ENDPOINTS

#define INET_CONFIG_OVERRIDE_SYSTEM_TCP_USER_TIMEOUT 0
#define HAVE_SO_BINDTODEVICE 1
#define HAVE_SYS_SOCKIO_H 1
