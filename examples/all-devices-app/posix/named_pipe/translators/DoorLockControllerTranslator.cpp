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

#include <posix/named_pipe/translators/DoorLockControllerTranslator.h>

#include <lib/support/BytesToHex.h>
#include <lib/support/CodeUtils.h>

#include <string>

namespace chip::app::NamedPipe {

namespace {

constexpr size_t kMaxFieldsSize = 1024;

// MaxPINCodeLength and MaxRFIDCodeLength are uint8 attributes, so credentials fit in 255 bytes.
constexpr size_t kMaxByteStringLength = 255;

enum class Type : uint8_t
{
    kUInt,
    kInt,
    kString,
    kHexBytes,
    kUIntList,
    kStruct,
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
    bool optional              = false;
};

constexpr Field Optional(const char * key, uint8_t id, Type type)
{
    return { key, id, type, nullptr, 0, true };
}

template <size_t N>
constexpr Field Struct(const char * key, uint8_t id, const Field (&structFields)[N])
{
    return { key, id, Type::kStruct, structFields, N };
}

template <size_t N>
constexpr Field StructList(const char * key, uint8_t id, const Field (&structFields)[N])
{
    return { key, id, Type::kStructList, structFields, N };
}

constexpr Field kCredentialFields[] = {
    { "CredentialType", 0, Type::kUInt },
    { "CredentialIndex", 1, Type::kUInt },
};

constexpr Field kAttributeValuePairFields[] = {
    { "AttributeID", 0, Type::kUInt },        Optional("ValueUnsigned8", 1, Type::kUInt),
    Optional("ValueSigned8", 2, Type::kInt),  Optional("ValueUnsigned16", 3, Type::kUInt),
    Optional("ValueSigned16", 4, Type::kInt), Optional("ValueUnsigned32", 5, Type::kUInt),
    Optional("ValueSigned32", 6, Type::kInt), Optional("ValueUnsigned64", 7, Type::kUInt),
    Optional("ValueSigned64", 8, Type::kInt),
};

constexpr Field kExtensionFieldSetFields[] = {
    { "ClusterID", 0, Type::kUInt },
    StructList("AttributeValueList", 1, kAttributeValuePairFields),
};

constexpr Field kPINCode[]            = { Optional("PINCode", 0, Type::kHexBytes) };
constexpr Field kUnlockWithTimeout[]  = { { "Timeout", 0, Type::kUInt }, Optional("PINCode", 1, Type::kHexBytes) };
constexpr Field kSetWeekDaySchedule[] = {
    { "WeekDayIndex", 0, Type::kUInt }, { "UserIndex", 1, Type::kUInt },   { "DaysMask", 2, Type::kUInt },
    { "StartHour", 3, Type::kUInt },    { "StartMinute", 4, Type::kUInt }, { "EndHour", 5, Type::kUInt },
    { "EndMinute", 6, Type::kUInt },
};
constexpr Field kWeekDaySchedule[]    = { { "WeekDayIndex", 0, Type::kUInt }, { "UserIndex", 1, Type::kUInt } };
constexpr Field kSetYearDaySchedule[] = {
    { "YearDayIndex", 0, Type::kUInt },
    { "UserIndex", 1, Type::kUInt },
    { "LocalStartTime", 2, Type::kUInt },
    { "LocalEndTime", 3, Type::kUInt },
};
constexpr Field kYearDaySchedule[]    = { { "YearDayIndex", 0, Type::kUInt }, { "UserIndex", 1, Type::kUInt } };
constexpr Field kSetHolidaySchedule[] = {
    { "HolidayIndex", 0, Type::kUInt },
    { "LocalStartTime", 1, Type::kUInt },
    { "LocalEndTime", 2, Type::kUInt },
    { "OperatingMode", 3, Type::kUInt },
};
constexpr Field kHolidaySchedule[] = { { "HolidayIndex", 0, Type::kUInt } };
constexpr Field kSetUser[]         = {
    { "OperationType", 0, Type::kUInt },  { "UserIndex", 1, Type::kUInt },  { "UserName", 2, Type::kString },
    { "UserUniqueID", 3, Type::kUInt },   { "UserStatus", 4, Type::kUInt }, { "UserType", 5, Type::kUInt },
    { "CredentialRule", 6, Type::kUInt },
};
constexpr Field kUser[]          = { { "UserIndex", 0, Type::kUInt } };
constexpr Field kSetCredential[] = {
    { "OperationType", 0, Type::kUInt }, Struct("Credential", 1, kCredentialFields), { "CredentialData", 2, Type::kHexBytes },
    { "UserIndex", 3, Type::kUInt },     { "UserStatus", 4, Type::kUInt },           { "UserType", 5, Type::kUInt },
};
constexpr Field kCredential[]           = { Struct("Credential", 0, kCredentialFields) };
constexpr Field kSetAliroReaderConfig[] = {
    { "SigningKey", 0, Type::kHexBytes },
    { "VerificationKey", 1, Type::kHexBytes },
    { "GroupIdentifier", 2, Type::kHexBytes },
    Optional("GroupResolvingKey", 3, Type::kHexBytes),
};
constexpr Field kGroup[]      = { { "GroupID", 0, Type::kUInt } };
constexpr Field kNamedGroup[] = { { "GroupID", 0, Type::kUInt }, { "GroupName", 1, Type::kString } };
constexpr Field kGroupList[]  = { { "GroupList", 0, Type::kUIntList } };
constexpr Field kScene[]      = { { "GroupID", 0, Type::kUInt }, { "SceneID", 1, Type::kUInt } };
constexpr Field kAddScene[]   = {
    { "GroupID", 0, Type::kUInt },
    { "SceneID", 1, Type::kUInt },
    { "TransitionTime", 2, Type::kUInt },
    { "SceneName", 3, Type::kString },
    StructList("ExtensionFieldSetStructs", 4, kExtensionFieldSetFields),
};
constexpr Field kRecallScene[] = { { "GroupID", 0, Type::kUInt },
                                   { "SceneID", 1, Type::kUInt },
                                   Optional("TransitionTime", 2, Type::kUInt) };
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
    { "DoorLockLockDoor"_span, Span(kPINCode) },
    { "DoorLockUnlockDoor"_span, Span(kPINCode) },
    { "DoorLockUnlockWithTimeout"_span, Span(kUnlockWithTimeout) },
    { "DoorLockUnboltDoor"_span, Span(kPINCode) },
    { "DoorLockSetWeekDaySchedule"_span, Span(kSetWeekDaySchedule) },
    { "DoorLockGetWeekDaySchedule"_span, Span(kWeekDaySchedule) },
    { "DoorLockClearWeekDaySchedule"_span, Span(kWeekDaySchedule) },
    { "DoorLockSetYearDaySchedule"_span, Span(kSetYearDaySchedule) },
    { "DoorLockGetYearDaySchedule"_span, Span(kYearDaySchedule) },
    { "DoorLockClearYearDaySchedule"_span, Span(kYearDaySchedule) },
    { "DoorLockSetHolidaySchedule"_span, Span(kSetHolidaySchedule) },
    { "DoorLockGetHolidaySchedule"_span, Span(kHolidaySchedule) },
    { "DoorLockClearHolidaySchedule"_span, Span(kHolidaySchedule) },
    { "DoorLockSetUser"_span, Span(kSetUser) },
    { "DoorLockGetUser"_span, Span(kUser) },
    { "DoorLockClearUser"_span, Span(kUser) },
    { "DoorLockSetCredential"_span, Span(kSetCredential) },
    { "DoorLockGetCredentialStatus"_span, Span(kCredential) },
    { "DoorLockClearCredential"_span, Span(kCredential) },
    { "DoorLockSetAliroReaderConfig"_span, Span(kSetAliroReaderConfig) },
    { "DoorLockClearAliroReaderConfig"_span, {} },
    { "DoorLockAddGroup"_span, Span(kNamedGroup) },
    { "DoorLockViewGroup"_span, Span(kGroup) },
    { "DoorLockGetGroupMembership"_span, Span(kGroupList) },
    { "DoorLockRemoveGroup"_span, Span(kGroup) },
    { "DoorLockRemoveAllGroups"_span, {} },
    { "DoorLockAddGroupIfIdentifying"_span, Span(kNamedGroup) },
    { "DoorLockAddScene"_span, Span(kAddScene) },
    { "DoorLockViewScene"_span, Span(kScene) },
    { "DoorLockRemoveScene"_span, Span(kScene) },
    { "DoorLockRemoveAllScenes"_span, Span(kGroup) },
    { "DoorLockStoreScene"_span, Span(kScene) },
    { "DoorLockRecallScene"_span, Span(kRecallScene) },
    { "DoorLockGetSceneMembership"_span, Span(kGroup) },
    { "DoorLockCopyScene"_span, Span(kCopyScene) },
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
        uint8_t bytes[kMaxByteStringLength];
        size_t length = Encoding::HexToBytes(hex.data(), hex.size(), bytes, sizeof(bytes));
        VerifyOrReturnError(length * 2 == hex.size(), CHIP_ERROR_INVALID_ARGUMENT);
        return writer.Put(tag, ByteSpan(bytes, length));
    }
    case Type::kStruct:
        return WriteStruct(writer, tag, value, Span<const Field>(field.structFields, field.structFieldCount));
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

/// Writes `json` as a TLV structure. Fails on a missing mandatory key or a key not in `fields`.
CHIP_ERROR WriteStruct(TLV::TLVWriter & writer, TLV::Tag tag, const Json::Value & json, Span<const Field> fields)
{
    VerifyOrReturnError(json.isObject(), CHIP_ERROR_INVALID_ARGUMENT);
    TLV::TLVType outerType;
    ReturnErrorOnFailure(writer.StartContainer(tag, TLV::kTLVType_Structure, outerType));
    size_t writtenCount = 0;
    for (const Field & field : fields)
    {
        if (!json.isMember(field.key))
        {
            VerifyOrReturnError(field.optional, CHIP_ERROR_INVALID_ARGUMENT);
            continue;
        }
        ReturnErrorOnFailure(WriteValue(writer, TLV::ContextTag(field.id), json[field.key], field));
        writtenCount++;
    }
    VerifyOrReturnError(writtenCount == json.size(), CHIP_ERROR_INVALID_ARGUMENT);
    return writer.EndContainer(outerType);
}

} // namespace

CHIP_ERROR DoorLockControllerTranslator::TranslateAndExecute(EndpointId endpointId, const Json::Value & json,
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

        Json::Value commandFields = json;
        commandFields.removeMember("Name");
        commandFields.removeMember("EndpointId");

        TlvMessageBuffer message(kMaxFieldsSize);
        TLV::TLVWriter & writer = message.Writer();
        TLV::TLVType outerType;
        ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType));
        ReturnErrorOnFailure(writer.Put(TLV::ContextTag(1), endpointId));
        ReturnErrorOnFailure(WriteStruct(writer, TLV::ContextTag(2), commandFields, action.fields));
        ReturnErrorOnFailure(writer.EndContainer(outerType));

        ByteSpan payload;
        ReturnErrorOnFailure(message.Finalize(payload));
        return registry.HandleAction(actionName, payload);
    }
    return CHIP_ERROR_NOT_FOUND;
}

} // namespace chip::app::NamedPipe
