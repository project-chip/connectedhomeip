/*
 *
 *    Copyright (c) 2020 Project CHIP Authors
 *    Copyright (c) 2019 Nest Labs, Inc.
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

/**
 *    @file
 *          Utility functions for working with OpenThread.
 */

#pragma once

#include <string.h>

#include <openthread/error.h>
#include <openthread/instance.h>
#include <openthread/ip6.h>
#include <openthread/thread.h>

#if OPENTHREAD_API_VERSION >= 630 && defined(__ZEPHYR__)
#include <zephyr/net/openthread.h>
#endif

#include <inet/IPAddress.h>
#include <inet/IPPrefix.h>
#include <lib/core/CHIPError.h>

namespace chip {
namespace DeviceLayer {
namespace Internal {

/**
 *  @def CHIP_CONFIG_OPENTHREAD_ERROR_MIN
 *
 *  @brief
 *      The base value for OpenThread errors when mapped into the CHIP error space.
 */
#ifndef CHIP_CONFIG_OPENTHREAD_ERROR_MIN
#define CHIP_CONFIG_OPENTHREAD_ERROR_MIN 9000000
#endif // CHIP_CONFIG_OPENTHREAD_ERROR_MIN

/**
 *  @def CHIP_CONFIG_OPENTHREAD_ERROR_MAX
 *
 *  @brief
 *      The max value for OpenThread errors when mapped into the CHIP error space.
 */
#ifndef CHIP_CONFIG_OPENTHREAD_ERROR_MAX
#define CHIP_CONFIG_OPENTHREAD_ERROR_MAX 9000999
#endif // CHIP_CONFIG_OPENTHREAD_ERROR_MAX

#if OPENTHREAD_API_VERSION >= 630
/**
 * Returns the single OpenThread instance, creating it on the first call.
 *
 * Starting with OPENTHREAD_API_VERSION 630, otInstanceInitSingle() is no longer
 * guarded against repeated calls and otInstanceIsInitialized() was removed: a
 * second call re-constructs the live instance in place.
 *
 * On Zephyr the instance is owned and created by the Zephyr OpenThread module,
 * so it is never created here.
 *
 * Not thread-safe: call only from the platform/application init context.
 */
inline otInstance * GetOrInitOpenThreadSingleInstance()
{
#if defined(__ZEPHYR__)
    return openthread_get_default_instance();
#else
    static otInstance * sInstance = nullptr;

    if (sInstance == nullptr)
    {
        sInstance = otInstanceInitSingle();
    }

    return sInstance;
#endif
}
#endif // OPENTHREAD_API_VERSION >= 630

extern CHIP_ERROR MapOpenThreadError(otError otErr);
extern void RegisterOpenThreadErrorFormatter();

/**
 * Log information related to a state change in the OpenThread stack.
 *
 * NB: This function *must* be called with the Thread stack lock held.
 */
extern void LogOpenThreadStateChange(otInstance * otInst, uint32_t flags);

/**
 * @brief Get the Thread PAN ID.
 *        Returns 0xFFFF (invalid PAN ID) if the Thread instance is unavailable,
 *        Thread is not enabled, or there is no active dataset with a PAN ID present.
 */
extern uint16_t GetOpenThreadPanId(otInstance * otInst);
extern void LogOpenThreadPacket(const char * titleStr, otMessage * pkt);
extern bool IsOpenThreadMeshLocalAddress(otInstance * otInst, const Inet::IPAddress & addr);
extern const char * OpenThreadRoleToStr(otDeviceRole role);

inline otIp6Address ToOpenThreadIP6Address(const Inet::IPAddress & addr)
{
    otIp6Address otAddr;
    memcpy(otAddr.mFields.m32, addr.Addr, sizeof(otAddr.mFields.m32));
    return otAddr;
}

inline Inet::IPAddress ToIPAddress(const otIp6Address & otAddr)
{
    Inet::IPAddress addr;
    memcpy(addr.Addr, otAddr.mFields.m32, sizeof(addr.Addr));
    return addr;
}

inline Inet::IPPrefix ToIPPrefix(const otIp6Prefix & otPrefix)
{
    Inet::IPPrefix prefix;
    prefix.IPAddr = ToIPAddress(otPrefix.mPrefix);
    prefix.Length = otPrefix.mLength;
    return prefix;
}

} // namespace Internal
} // namespace DeviceLayer
} // namespace chip
