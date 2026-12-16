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

#include <posix/named_pipe/translators/BridgedDeviceTranslator.h>

namespace chip::app::NamedPipe {

CHIP_ERROR BridgedDeviceTranslator::TranslateAndExecute(EndpointId endpointId, const Json::Value & json,
                                                        OOBAccessorRegistry & registry) const
{
    std::string action = json["Name"].asString();
    if (action == "AddBridgedDevice")
    {
        if (!json.isMember("Device") || !json["Device"].isString())
        {
            return CHIP_ERROR_INVALID_ARGUMENT;
        }
        if (json.isMember("DeviceInterfaceId") &&
            (!json["DeviceInterfaceId"].isString() || json["DeviceInterfaceId"].asString().empty()))
        {
            return CHIP_ERROR_INVALID_ARGUMENT;
        }

        constexpr size_t kEndpointTag          = 1;
        constexpr size_t kDeviceTypeTag        = 2;
        constexpr size_t kDeviceInterfaceIdTag = 3;

        const std::string device            = json["Device"].asString();
        const std::string deviceInterfaceId = json.isMember("DeviceInterfaceId") ? json["DeviceInterfaceId"].asString() : "";

        // Do not use "EndpointId", just accept "AggregatorEndpointId" for meaning clarity
        if (json.isMember("AggregatorEndpointId"))
        {
            auto aggregatorEndpointId = ExtractUInt<EndpointId>(json, "AggregatorEndpointId");
            VerifyOrReturnError(aggregatorEndpointId.has_value(), CHIP_ERROR_INVALID_ARGUMENT);
            endpointId = aggregatorEndpointId.value();
        }
        else
        {
            endpointId = kInvalidEndpointId;
        }

        TlvMessageBuffer message(device.size() + deviceInterfaceId.size());
        TLV::TLVType outerType;
        ReturnErrorOnFailure(message.Writer().StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType));
        ReturnErrorOnFailure(message.Writer().Put(TLV::ContextTag(kEndpointTag), endpointId));
        ReturnErrorOnFailure(message.Writer().PutString(TLV::ContextTag(kDeviceTypeTag), CharSpan(device.data(), device.size())));
        ReturnErrorOnFailure(message.Writer().PutString(TLV::ContextTag(kDeviceInterfaceIdTag),
                                                        CharSpan(deviceInterfaceId.data(), deviceInterfaceId.size())));
        ReturnErrorOnFailure(message.Writer().EndContainer(outerType));

        ByteSpan payload;
        ReturnErrorOnFailure(message.Finalize(payload));
        return registry.HandleAction("AddBridgedDevice"_span, payload);
    }
    if (action == "RemoveBridgedDevice")
    {
        if (!json.isMember("DeviceInterfaceId") || !json["DeviceInterfaceId"].isString() ||
            json["DeviceInterfaceId"].asString().empty())
        {
            return CHIP_ERROR_INVALID_ARGUMENT;
        }
        const std::string deviceInterfaceId = json["DeviceInterfaceId"].asString();

        TlvMessageBuffer message(deviceInterfaceId.size());

        TLV::TLVType outerType;
        ReturnErrorOnFailure(message.Writer().StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType));
        ReturnErrorOnFailure(
            message.Writer().PutString(TLV::ContextTag(1), CharSpan(deviceInterfaceId.data(), deviceInterfaceId.size())));
        ReturnErrorOnFailure(message.Writer().EndContainer(outerType));

        ByteSpan payload;
        ReturnErrorOnFailure(message.Finalize(payload));
        return registry.HandleAction("RemoveBridgedDevice"_span, payload);
    }
    return CHIP_ERROR_NOT_FOUND;
}

} // namespace chip::app::NamedPipe
