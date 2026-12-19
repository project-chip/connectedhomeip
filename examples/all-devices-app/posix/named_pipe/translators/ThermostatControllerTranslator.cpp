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

#include <posix/named_pipe/translators/ThermostatControllerTranslator.h>

#include <lib/support/BytesToHex.h>
#include <lib/support/CodeUtils.h>

#include <string>

namespace chip::app::NamedPipe {

namespace {

constexpr size_t kMaxFieldsSize = 1024;

enum class Type : uint8_t
{
    kUInt,
    kInt,
    kString,
    kHexBytes,
    kUIntList,
    kStructList,
};

/// One command or struct field: its JSON key, its Matter field ID, and how its value is encoded.
struct Field
{
    const char * key;
    uint8_t id;
    Type type;
    const Field * structFields = nullptr;
    size_t structFieldCount    = 0;
};

template <size_t N>
constexpr Field StructList(const char * key, uint8_t id, const Field (&structFields)[N])
{
    return { key, id, Type::kStructList, structFields, N };
}

constexpr Field kTransitionFields[] = {
    { "TransitionTime", 0, Type::kUInt },
    { "HeatSetpoint", 1, Type::kInt },
    { "CoolSetpoint", 2, Type::kInt },
};

constexpr Field kAttributeValuePairFields[] = {
    { "AttributeID", 0, Type::kUInt },     { "ValueUnsigned8", 1, Type::kUInt },  { "ValueSigned8", 2, Type::kInt },
    { "ValueUnsigned16", 3, Type::kUInt }, { "ValueSigned16", 4, Type::kInt },    { "ValueUnsigned32", 5, Type::kUInt },
    { "ValueSigned32", 6, Type::kInt },    { "ValueUnsigned64", 7, Type::kUInt }, { "ValueSigned64", 8, Type::kInt },
};

constexpr Field kExtensionFieldSetFields[] = {
    { "ClusterID", 0, Type::kUInt },
    StructList("AttributeValueList", 1, kAttributeValuePairFields),
};

constexpr Field kSetpointRaiseLower[] = { { "Mode", 0, Type::kUInt }, { "Amount", 1, Type::kInt } };
constexpr Field kSetWeeklySchedule[]  = {
    { "NumberOfTransitionsForSequence", 0, Type::kUInt },
    { "DayOfWeekForSequence", 1, Type::kUInt },
    { "ModeForSequence", 2, Type::kUInt },
    StructList("Transitions", 3, kTransitionFields),
};
constexpr Field kGetWeeklySchedule[]        = { { "DaysToReturn", 0, Type::kUInt }, { "ModeToReturn", 1, Type::kUInt } };
constexpr Field kSetActiveScheduleRequest[] = { { "ScheduleHandle", 0, Type::kHexBytes } };
constexpr Field kSetActivePresetRequest[]   = { { "PresetHandle", 0, Type::kHexBytes } };
constexpr Field kAddThermostatSuggestion[]  = {
    { "PresetHandle", 0, Type::kHexBytes },
    { "EffectiveTime", 1, Type::kUInt },
    { "ExpirationInMinutes", 2, Type::kUInt },
};
constexpr Field kRemoveThermostatSuggestion[] = { { "UniqueID", 0, Type::kUInt } };
constexpr Field kAtomicRequest[]              = {
    { "RequestType", 0, Type::kUInt },
    { "AttributeRequests", 1, Type::kUIntList },
    { "Timeout", 2, Type::kUInt },
};
constexpr Field kIdentify[]      = { { "IdentifyTime", 0, Type::kUInt } };
constexpr Field kTriggerEffect[] = { { "EffectIdentifier", 0, Type::kUInt }, { "EffectVariant", 1, Type::kUInt } };
constexpr Field kGroup[]         = { { "GroupID", 0, Type::kUInt } };
constexpr Field kNamedGroup[]    = { { "GroupID", 0, Type::kUInt }, { "GroupName", 1, Type::kString } };
constexpr Field kGroupList[]     = { { "GroupList", 0, Type::kUIntList } };
constexpr Field kScene[]         = { { "GroupID", 0, Type::kUInt }, { "SceneID", 1, Type::kUInt } };
constexpr Field kAddScene[]      = {
    { "GroupID", 0, Type::kUInt },
    { "SceneID", 1, Type::kUInt },
    { "TransitionTime", 2, Type::kUInt },
    { "SceneName", 3, Type::kString },
    StructList("ExtensionFieldSetStructs", 4, kExtensionFieldSetFields),
};
constexpr Field kRecallScene[] = { { "GroupID", 0, Type::kUInt },
                                   { "SceneID", 1, Type::kUInt },
                                   { "TransitionTime", 2, Type::kUInt } };
constexpr Field kCopyScene[]   = {
    { "Mode", 0, Type::kUInt },
    { "GroupIdentifierFrom", 1, Type::kUInt },
    { "SceneIdentifierFrom", 2, Type::kUInt },
    { "GroupIdentifierTo", 3, Type::kUInt },
    { "SceneIdentifierTo", 4, Type::kUInt },
};

struct Action
{
    CharSpan name;
    Span<const Field> fields;
};

constexpr Action kActions[] = {
    { "ThermostatSetpointRaiseLower"_span, Span(kSetpointRaiseLower) },
    { "ThermostatSetWeeklySchedule"_span, Span(kSetWeeklySchedule) },
    { "ThermostatGetWeeklySchedule"_span, Span(kGetWeeklySchedule) },
    { "ThermostatClearWeeklySchedule"_span, {} },
    { "ThermostatSetActiveScheduleRequest"_span, Span(kSetActiveScheduleRequest) },
    { "ThermostatSetActivePresetRequest"_span, Span(kSetActivePresetRequest) },
    { "ThermostatAddThermostatSuggestion"_span, Span(kAddThermostatSuggestion) },
    { "ThermostatRemoveThermostatSuggestion"_span, Span(kRemoveThermostatSuggestion) },
    { "ThermostatAtomicRequest"_span, Span(kAtomicRequest) },
    { "ThermostatIdentify"_span, Span(kIdentify) },
    { "ThermostatTriggerEffect"_span, Span(kTriggerEffect) },
    { "ThermostatAddGroup"_span, Span(kNamedGroup) },
    { "ThermostatViewGroup"_span, Span(kGroup) },
    { "ThermostatGetGroupMembership"_span, Span(kGroupList) },
    { "ThermostatRemoveGroup"_span, Span(kGroup) },
    { "ThermostatRemoveAllGroups"_span, {} },
    { "ThermostatAddGroupIfIdentifying"_span, Span(kNamedGroup) },
    { "ThermostatAddScene"_span, Span(kAddScene) },
    { "ThermostatViewScene"_span, Span(kScene) },
    { "ThermostatRemoveScene"_span, Span(kScene) },
    { "ThermostatRemoveAllScenes"_span, Span(kGroup) },
    { "ThermostatStoreScene"_span, Span(kScene) },
    { "ThermostatRecallScene"_span, Span(kRecallScene) },
    { "ThermostatGetSceneMembership"_span, Span(kGroup) },
    { "ThermostatCopyScene"_span, Span(kCopyScene) },
};

CHIP_ERROR WriteStruct(TLV::TLVWriter & writer, TLV::Tag tag, const Json::Value & json, Span<const Field> fields);

CHIP_ERROR WriteValue(TLV::TLVWriter & writer, TLV::Tag tag, const Json::Value & value, const Field & field)
{
    if (value.isNull())
    {
        return writer.PutNull(tag);
    }

    switch (field.type)
    {
    case Type::kUInt:
        VerifyOrReturnError(value.isUInt64(), CHIP_ERROR_INVALID_ARGUMENT);
        return writer.Put(tag, value.asUInt64());
    case Type::kInt:
        VerifyOrReturnError(value.isInt64(), CHIP_ERROR_INVALID_ARGUMENT);
        return writer.Put(tag, value.asInt64());
    case Type::kString: {
        VerifyOrReturnError(value.isString(), CHIP_ERROR_INVALID_ARGUMENT);
        std::string str = value.asString();
        return writer.PutString(tag, CharSpan(str.data(), str.size()));
    }
    case Type::kHexBytes: {
        VerifyOrReturnError(value.isString(), CHIP_ERROR_INVALID_ARGUMENT);
        std::string hex = value.asString();
        uint8_t bytes[64];
        size_t length = Encoding::HexToBytes(hex.data(), hex.size(), bytes, sizeof(bytes));
        VerifyOrReturnError(length * 2 == hex.size(), CHIP_ERROR_INVALID_ARGUMENT);
        return writer.Put(tag, ByteSpan(bytes, length));
    }
    case Type::kUIntList:
    case Type::kStructList: {
        VerifyOrReturnError(value.isArray(), CHIP_ERROR_INVALID_ARGUMENT);
        TLV::TLVType outerType;
        ReturnErrorOnFailure(writer.StartContainer(tag, TLV::kTLVType_Array, outerType));
        for (const Json::Value & item : value)
        {
            if (field.type == Type::kUIntList)
            {
                VerifyOrReturnError(item.isUInt64(), CHIP_ERROR_INVALID_ARGUMENT);
                ReturnErrorOnFailure(writer.Put(TLV::AnonymousTag(), item.asUInt64()));
            }
            else
            {
                ReturnErrorOnFailure(
                    WriteStruct(writer, TLV::AnonymousTag(), item, Span<const Field>(field.structFields, field.structFieldCount)));
            }
        }
        return writer.EndContainer(outerType);
    }
    }
    return CHIP_ERROR_INTERNAL;
}

/// Writes the fields present in `json` as a TLV structure. Keys not in `fields` are ignored.
CHIP_ERROR WriteStruct(TLV::TLVWriter & writer, TLV::Tag tag, const Json::Value & json, Span<const Field> fields)
{
    VerifyOrReturnError(json.isObject(), CHIP_ERROR_INVALID_ARGUMENT);
    TLV::TLVType outerType;
    ReturnErrorOnFailure(writer.StartContainer(tag, TLV::kTLVType_Structure, outerType));
    for (const Field & field : fields)
    {
        if (json.isMember(field.key))
        {
            ReturnErrorOnFailure(WriteValue(writer, TLV::ContextTag(field.id), json[field.key], field));
        }
    }
    return writer.EndContainer(outerType);
}

} // namespace

CHIP_ERROR ThermostatControllerTranslator::TranslateAndExecute(EndpointId endpointId, const Json::Value & json,
                                                               OOBAccessorRegistry & registry) const
{
    VerifyOrReturnError(json.isObject() && json.isMember("Name") && json["Name"].isString(), CHIP_ERROR_INVALID_ARGUMENT);
    std::string name = json["Name"].asString();
    CharSpan actionName(name.data(), name.size());

    for (const Action & action : kActions)
    {
        if (!action.name.data_equal(actionName))
        {
            continue;
        }

        TlvMessageBuffer message(kMaxFieldsSize);
        TLV::TLVWriter & writer = message.Writer();
        TLV::TLVType outerType;
        ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType));
        ReturnErrorOnFailure(writer.Put(TLV::ContextTag(1), endpointId));
        ReturnErrorOnFailure(WriteStruct(writer, TLV::ContextTag(2), json, action.fields));
        ReturnErrorOnFailure(writer.EndContainer(outerType));

        ByteSpan payload;
        ReturnErrorOnFailure(message.Finalize(payload));
        return registry.HandleAction(actionName, payload);
    }
    return CHIP_ERROR_NOT_FOUND;
}

} // namespace chip::app::NamedPipe
