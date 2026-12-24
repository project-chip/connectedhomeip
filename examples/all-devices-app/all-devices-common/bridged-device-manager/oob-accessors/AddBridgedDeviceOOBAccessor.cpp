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

#include "AddBridgedDeviceOOBAccessor.h"

#include <lib/core/TLV.h>
#include <lib/support/logging/CHIPLogging.h>
#include <string>

namespace chip::app {

AddBridgedDeviceOOBAccessor::AddBridgedDeviceOOBAccessor(BridgedDeviceManager & bridgedDeviceManager) :
    mBridgedDeviceManager(bridgedDeviceManager)
{}

std::optional<CHIP_ERROR> AddBridgedDeviceOOBAccessor::HandleAction(CharSpan action, ByteSpan tlvData)
{
    constexpr size_t kEndpointTag          = 1;
    constexpr size_t kDeviceTypeTag        = 2;
    constexpr size_t kDeviceInterfaceIdTag = 3;
    if (!action.data_equal("AddBridgedDevice"_span))
    {
        return std::nullopt;
    }

    TLV::ContiguousBufferTLVReader reader;
    reader.Init(tlvData);
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));

    TLV::TLVType outerType;
    ReturnErrorOnFailure(reader.EnterContainer(outerType));

    EndpointId aggregatorEndpointId = kInvalidEndpointId;
    CharSpan deviceInterfaceId;
    CharSpan deviceType;
    CHIP_ERROR err = CHIP_NO_ERROR;
    while ((err = reader.Next()) == CHIP_NO_ERROR)
    {
        TLV::Tag tag = reader.GetTag();
        if (!TLV::IsContextTag(tag))
        {
            continue;
        }
        switch (TLV::TagNumFromTag(tag))
        {
        case kEndpointTag:
            ReturnErrorOnFailure(reader.Get(aggregatorEndpointId));
            break;
        case kDeviceTypeTag:
            ReturnErrorOnFailure(reader.GetStringView(deviceType));
            break;
        case kDeviceInterfaceIdTag:
            ReturnErrorOnFailure(reader.GetStringView(deviceInterfaceId));
            break;
        default:
            break;
        }
    }
    VerifyOrReturnError(err == CHIP_END_OF_TLV, err);
    ReturnErrorOnFailure(reader.ExitContainer(outerType));
    VerifyOrReturnError(!deviceType.empty(), CHIP_ERROR_INVALID_ARGUMENT);

    std::string deviceInterfaceIdString;
    if (!deviceInterfaceId.empty())
    {
        deviceInterfaceIdString.assign(deviceInterfaceId.data(), deviceInterfaceId.size());
    }
    auto optionalDeviceInterfaceId = mBridgedDeviceManager.AddBridgedDevice(std::string(deviceType.data(), deviceType.size()),
                                                                            deviceInterfaceIdString, {}, aggregatorEndpointId);
    std::string deviceTypeLoggable{ deviceType.data(), deviceType.size() };
    if (!optionalDeviceInterfaceId.has_value())
    {
        ChipLogError(AppServer, "Failed to add bridged device: %s", deviceTypeLoggable.c_str());
        return CHIP_ERROR_INCORRECT_STATE;
    }

    ChipLogProgress(AppServer, "Successfully added bridged device: %s with DeviceInterfaceId: %s", deviceTypeLoggable.c_str(),
                    optionalDeviceInterfaceId->c_str());
    return CHIP_NO_ERROR;
}

} // namespace chip::app
