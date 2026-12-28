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

#include <posix/named_pipe/translators/ControlBridgeTranslator.h>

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
    bool optional              = false;
};

constexpr Field Optional(const char * key, uint8_t id, Type type)
{
    return { key, id, type, nullptr, 0, true };
}

template <size_t N>
constexpr Field StructList(const char * key, uint8_t id, const Field (&structFields)[N])
{
    return { key, id, Type::kStructList, structFields, N };
}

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

// Identify
constexpr Field kIdentify[]      = { { "IdentifyTime", 0, Type::kUInt } };
constexpr Field kTriggerEffect[] = { { "EffectIdentifier", 0, Type::kUInt }, { "EffectVariant", 1, Type::kUInt } };

// Groups
constexpr Field kGroup[]      = { { "GroupID", 0, Type::kUInt } };
constexpr Field kNamedGroup[] = { { "GroupID", 0, Type::kUInt }, { "GroupName", 1, Type::kString } };
constexpr Field kGroupList[]  = { { "GroupList", 0, Type::kUIntList } };

// On/Off
constexpr Field kOffWithEffect[]  = { { "EffectIdentifier", 0, Type::kUInt }, { "EffectVariant", 1, Type::kUInt } };
constexpr Field kOnWithTimedOff[] = {
    { "OnOffControl", 0, Type::kUInt },
    { "OnTime", 1, Type::kUInt },
    { "OffWaitTime", 2, Type::kUInt },
};

// Level Control. kMove, kStep and kStop also match the Color Control hue, saturation and StopMoveStep
// commands that have the same field names and IDs.
constexpr Field kMoveToLevel[] = {
    { "Level", 0, Type::kUInt },
    { "TransitionTime", 1, Type::kUInt },
    { "OptionsMask", 2, Type::kUInt },
    { "OptionsOverride", 3, Type::kUInt },
};
constexpr Field kMove[] = {
    { "MoveMode", 0, Type::kUInt },
    { "Rate", 1, Type::kUInt },
    { "OptionsMask", 2, Type::kUInt },
    { "OptionsOverride", 3, Type::kUInt },
};
constexpr Field kStep[] = {
    { "StepMode", 0, Type::kUInt },    { "StepSize", 1, Type::kUInt },        { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kStop[]                   = { { "OptionsMask", 0, Type::kUInt }, { "OptionsOverride", 1, Type::kUInt } };
constexpr Field kMoveToClosestFrequency[] = { { "Frequency", 0, Type::kUInt } };

// Scenes Management
constexpr Field kScene[]    = { { "GroupID", 0, Type::kUInt }, { "SceneID", 1, Type::kUInt } };
constexpr Field kAddScene[] = {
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

// Color Control
constexpr Field kMoveToHue[] = {
    { "Hue", 0, Type::kUInt },         { "Direction", 1, Type::kUInt },       { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kMoveToSaturation[] = {
    { "Saturation", 0, Type::kUInt },
    { "TransitionTime", 1, Type::kUInt },
    { "OptionsMask", 2, Type::kUInt },
    { "OptionsOverride", 3, Type::kUInt },
};
constexpr Field kMoveToHueAndSaturation[] = {
    { "Hue", 0, Type::kUInt },         { "Saturation", 1, Type::kUInt },      { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kMoveToColor[] = {
    { "ColorX", 0, Type::kUInt },      { "ColorY", 1, Type::kUInt },          { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kMoveColor[] = {
    { "RateX", 0, Type::kInt },
    { "RateY", 1, Type::kInt },
    { "OptionsMask", 2, Type::kUInt },
    { "OptionsOverride", 3, Type::kUInt },
};
constexpr Field kStepColor[] = {
    { "StepX", 0, Type::kInt },        { "StepY", 1, Type::kInt },            { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kMoveToColorTemperature[] = {
    { "ColorTemperatureMireds", 0, Type::kUInt },
    { "TransitionTime", 1, Type::kUInt },
    { "OptionsMask", 2, Type::kUInt },
    { "OptionsOverride", 3, Type::kUInt },
};
constexpr Field kEnhancedMoveToHue[] = {
    { "EnhancedHue", 0, Type::kUInt }, { "Direction", 1, Type::kUInt },       { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kEnhancedMoveToHueAndSaturation[] = {
    { "EnhancedHue", 0, Type::kUInt }, { "Saturation", 1, Type::kUInt },      { "TransitionTime", 2, Type::kUInt },
    { "OptionsMask", 3, Type::kUInt }, { "OptionsOverride", 4, Type::kUInt },
};
constexpr Field kColorLoopSet[] = {
    { "UpdateFlags", 0, Type::kUInt }, { "Action", 1, Type::kUInt },      { "Direction", 2, Type::kUInt },
    { "Time", 3, Type::kUInt },        { "StartHue", 4, Type::kUInt },    { "OptionsMask", 5, Type::kUInt },
    { "OptionsOverride", 6, Type::kUInt },
};
constexpr Field kMoveColorTemperature[] = {
    { "MoveMode", 0, Type::kUInt },
    { "Rate", 1, Type::kUInt },
    { "ColorTemperatureMinimumMireds", 2, Type::kUInt },
    { "ColorTemperatureMaximumMireds", 3, Type::kUInt },
    { "OptionsMask", 4, Type::kUInt },
    { "OptionsOverride", 5, Type::kUInt },
};
constexpr Field kStepColorTemperature[] = {
    { "StepMode", 0, Type::kUInt },
    { "StepSize", 1, Type::kUInt },
    { "TransitionTime", 2, Type::kUInt },
    { "ColorTemperatureMinimumMireds", 3, Type::kUInt },
    { "ColorTemperatureMaximumMireds", 4, Type::kUInt },
    { "OptionsMask", 5, Type::kUInt },
    { "OptionsOverride", 6, Type::kUInt },
};

struct Action
{
    CharSpan name;
    Span<const Field> fields;
};

constexpr Action kActions[] = {
    { "ControlBridgeIdentify"_span, Span(kIdentify) },
    { "ControlBridgeTriggerEffect"_span, Span(kTriggerEffect) },
    { "ControlBridgeAddGroup"_span, Span(kNamedGroup) },
    { "ControlBridgeViewGroup"_span, Span(kGroup) },
    { "ControlBridgeGetGroupMembership"_span, Span(kGroupList) },
    { "ControlBridgeRemoveGroup"_span, Span(kGroup) },
    { "ControlBridgeRemoveAllGroups"_span, {} },
    { "ControlBridgeAddGroupIfIdentifying"_span, Span(kNamedGroup) },
    { "ControlBridgeOff"_span, {} },
    { "ControlBridgeOn"_span, {} },
    { "ControlBridgeToggle"_span, {} },
    { "ControlBridgeOffWithEffect"_span, Span(kOffWithEffect) },
    { "ControlBridgeOnWithRecallGlobalScene"_span, {} },
    { "ControlBridgeOnWithTimedOff"_span, Span(kOnWithTimedOff) },
    { "ControlBridgeMoveToLevel"_span, Span(kMoveToLevel) },
    { "ControlBridgeMove"_span, Span(kMove) },
    { "ControlBridgeStep"_span, Span(kStep) },
    { "ControlBridgeStop"_span, Span(kStop) },
    { "ControlBridgeMoveToLevelWithOnOff"_span, Span(kMoveToLevel) },
    { "ControlBridgeMoveWithOnOff"_span, Span(kMove) },
    { "ControlBridgeStepWithOnOff"_span, Span(kStep) },
    { "ControlBridgeStopWithOnOff"_span, Span(kStop) },
    { "ControlBridgeMoveToClosestFrequency"_span, Span(kMoveToClosestFrequency) },
    { "ControlBridgeAddScene"_span, Span(kAddScene) },
    { "ControlBridgeViewScene"_span, Span(kScene) },
    { "ControlBridgeRemoveScene"_span, Span(kScene) },
    { "ControlBridgeRemoveAllScenes"_span, Span(kGroup) },
    { "ControlBridgeStoreScene"_span, Span(kScene) },
    { "ControlBridgeRecallScene"_span, Span(kRecallScene) },
    { "ControlBridgeGetSceneMembership"_span, Span(kGroup) },
    { "ControlBridgeCopyScene"_span, Span(kCopyScene) },
    { "ControlBridgeMoveToHue"_span, Span(kMoveToHue) },
    { "ControlBridgeMoveHue"_span, Span(kMove) },
    { "ControlBridgeStepHue"_span, Span(kStep) },
    { "ControlBridgeMoveToSaturation"_span, Span(kMoveToSaturation) },
    { "ControlBridgeMoveSaturation"_span, Span(kMove) },
    { "ControlBridgeStepSaturation"_span, Span(kStep) },
    { "ControlBridgeMoveToHueAndSaturation"_span, Span(kMoveToHueAndSaturation) },
    { "ControlBridgeMoveToColor"_span, Span(kMoveToColor) },
    { "ControlBridgeMoveColor"_span, Span(kMoveColor) },
    { "ControlBridgeStepColor"_span, Span(kStepColor) },
    { "ControlBridgeMoveToColorTemperature"_span, Span(kMoveToColorTemperature) },
    { "ControlBridgeEnhancedMoveToHue"_span, Span(kEnhancedMoveToHue) },
    { "ControlBridgeEnhancedMoveHue"_span, Span(kMove) },
    { "ControlBridgeEnhancedStepHue"_span, Span(kStep) },
    { "ControlBridgeEnhancedMoveToHueAndSaturation"_span, Span(kEnhancedMoveToHueAndSaturation) },
    { "ControlBridgeColorLoopSet"_span, Span(kColorLoopSet) },
    { "ControlBridgeStopMoveStep"_span, Span(kStop) },
    { "ControlBridgeMoveColorTemperature"_span, Span(kMoveColorTemperature) },
    { "ControlBridgeStepColorTemperature"_span, Span(kStepColorTemperature) },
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

CHIP_ERROR ControlBridgeTranslator::TranslateAndExecute(EndpointId endpointId, const Json::Value & json,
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
