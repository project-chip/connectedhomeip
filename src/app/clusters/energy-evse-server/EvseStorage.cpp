/*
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

#include <app/clusters/energy-evse-server/EvseStorage.h>
#include <clusters/EnergyEvse/ClusterId.h>

namespace chip::app::Clusters::EnergyEvse {

CHIP_ERROR DefaultEvseStorage::ReadValue(AttributeId attributeId, MutableByteSpan & value)
{
    VerifyOrReturnError(mProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
    return mProvider->ReadValue({ mEndpointId, Id, attributeId }, value);
}

CHIP_ERROR DefaultEvseStorage::WriteValue(AttributeId attributeId, ByteSpan value)
{
    VerifyOrReturnError(mProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
    return mProvider->WriteValue({ mEndpointId, Id, attributeId }, value);
}

} // namespace chip::app::Clusters::EnergyEvse
