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
 *          Platform-specific configuration overrides for the CHIP System
 *          Layer on Senscomm scm1612s Platforms.
 *
 */

#pragma once

#include <stdint.h>

namespace chip {
namespace DeviceLayer {
struct ChipDeviceEvent;
} // namespace DeviceLayer
} // namespace chip

// ==================== Platform Adaptations ====================
#define CHIP_SYSTEM_CONFIG_PLATFORM_PROVIDES_TIME 1
#define CHIP_SYSTEM_CONFIG_EVENT_OBJECT_TYPE const struct ::chip::DeviceLayer::ChipDeviceEvent *

// ========== Platform-specific Configuration Overrides =========

#ifndef CHIP_SYSTEM_CONFIG_NUM_TIMERS
#define CHIP_SYSTEM_CONFIG_NUM_TIMERS 20
#endif // CHIP_SYSTEM_CONFIG_NUM_TIMERS

#define CHIP_CONFIG_MDNS_CACHE_SIZE 4

/* #define CHIP_SYSTEM_CONFIG_USE_BSD_IFADDRS 1 */

/*
 * Overrides CHIP_SYSTEM_HEADER_RESERVE_SIZE in SystemConfig.h
 *
 * Note: hard to include header files needed for NIC_TX_HEAD_ROOM (62)
 */
#define CHIP_SYSTEM_HEADER_RESERVE_SIZE (62 + CHIP_SYSTEM_CRYPTO_HEADER_RESERVE_SIZE)

// TC-SC-8.6: Allocate large TCP PacketBuffers on the heap so a wildcard
// read can return all attributes in a single ReportData message.
#define CHIP_SYSTEM_CONFIG_LWIP_HEAP_LARGE_PACKETBUFFER 1
