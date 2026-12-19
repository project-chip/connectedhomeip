/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <FixedPasscodeCommissioningStorage.h>

#include <platform/CHIPDeviceLayer.h>
#include <platform/KeyValueStoreManager.h>

#if CHIP_DEVICE_CONFIG_ENABLE_COMMISSIONER_DISCOVERY

using namespace chip;

namespace {

constexpr uint32_t kExampleFixedPasscodeCommissioningPasscode = 1234;
constexpr char kFixedPasscodeCommissioningEnabledKey[]        = "fpc-enabled";
constexpr char kFixedPasscodeCommissioningPasscodeKey[]       = "fpc-passcode";
constexpr char kFixedPasscodeCommissioningAuthFailuresKey[]   = "fpc-auth-failures";

} // namespace

CHIP_ERROR KvsFixedPasscodeCommissioningStorage::GetPasscode(uint32_t & passcode)
{
    passcode         = kExampleFixedPasscodeCommissioningPasscode;
    CHIP_ERROR error = DeviceLayer::PersistedStorage::KeyValueStoreMgr().Get(kFixedPasscodeCommissioningPasscodeKey, &passcode);
    return error == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND ? CHIP_NO_ERROR : error;
}

CHIP_ERROR KvsFixedPasscodeCommissioningStorage::SetPasscode(uint32_t passcode)
{
    return DeviceLayer::PersistedStorage::KeyValueStoreMgr().Put(kFixedPasscodeCommissioningPasscodeKey, passcode);
}

CHIP_ERROR KvsFixedPasscodeCommissioningStorage::GetEnabled(bool & enabled)
{
    uint8_t storedValue = 0;
    CHIP_ERROR error = DeviceLayer::PersistedStorage::KeyValueStoreMgr().Get(kFixedPasscodeCommissioningEnabledKey, &storedValue);
    if (error == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        enabled = false;
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(error);

    enabled = storedValue != 0;
    return CHIP_NO_ERROR;
}

CHIP_ERROR KvsFixedPasscodeCommissioningStorage::SetEnabled(bool enabled)
{
    uint8_t storedValue = enabled ? 1 : 0;
    return DeviceLayer::PersistedStorage::KeyValueStoreMgr().Put(kFixedPasscodeCommissioningEnabledKey, storedValue);
}

CHIP_ERROR KvsFixedPasscodeCommissioningStorage::GetAuthenticationFailureCount(uint8_t & failureCount)
{
    failureCount = 0;
    CHIP_ERROR error =
        DeviceLayer::PersistedStorage::KeyValueStoreMgr().Get(kFixedPasscodeCommissioningAuthFailuresKey, &failureCount);
    return error == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND ? CHIP_NO_ERROR : error;
}

CHIP_ERROR KvsFixedPasscodeCommissioningStorage::SetAuthenticationFailureCount(uint8_t failureCount)
{
    return DeviceLayer::PersistedStorage::KeyValueStoreMgr().Put(kFixedPasscodeCommissioningAuthFailuresKey, failureCount);
}

#endif // CHIP_DEVICE_CONFIG_ENABLE_COMMISSIONER_DISCOVERY
