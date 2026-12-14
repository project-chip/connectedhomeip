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

#include <app/server/CommissioningWindowManager.h>
#include <platform/CHIPDeviceConfig.h>

namespace chip {
namespace Testing {
/**
 * @brief Class acts as an accessor to private members of the CommissioningWindowManager class without needing to give friend
 *        access to each individual test.
 */
class CommissioningWindowManagerTestAccess
{
public:
    CommissioningWindowManagerTestAccess() = delete;
    CommissioningWindowManagerTestAccess(CommissioningWindowManager * manager) : mManager(manager) {}

#if CHIP_DEVICE_CONFIG_ENABLE_WIFIPAF
    bool IsWiFiPAF() const { return mManager->mIsWiFiPAF; }
    uint32_t GetPublishId() const { return mManager->mPublishId; }
    void SetPublishId(uint32_t publishId) { mManager->mPublishId = publishId; }
    void OnWiFiPAFPublisherSessionClosed(uint32_t publishId)
    {
        CommissioningWindowManager::OnWiFiPAFPublisherSessionClosed(mManager, publishId);
    }
#endif

private:
    [[maybe_unused]] CommissioningWindowManager * mManager = nullptr;
};
} // namespace Testing
} // namespace chip
