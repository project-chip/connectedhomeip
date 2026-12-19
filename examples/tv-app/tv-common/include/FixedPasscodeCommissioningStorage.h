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

#pragma once

#include <controller/CommissionerDiscoveryController.h>

#if CHIP_DEVICE_CONFIG_ENABLE_COMMISSIONER_DISCOVERY

class KvsFixedPasscodeCommissioningStorage : public FixedPasscodeCommissioningStorageDelegate
{
public:
    CHIP_ERROR GetPasscode(uint32_t & passcode) override;
    CHIP_ERROR SetPasscode(uint32_t passcode) override;
    CHIP_ERROR GetEnabled(bool & enabled) override;
    CHIP_ERROR SetEnabled(bool enabled) override;
    CHIP_ERROR GetAuthenticationFailureCount(uint8_t & failureCount) override;
    CHIP_ERROR SetAuthenticationFailureCount(uint8_t failureCount) override;
};

#endif // CHIP_DEVICE_CONFIG_ENABLE_COMMISSIONER_DISCOVERY
