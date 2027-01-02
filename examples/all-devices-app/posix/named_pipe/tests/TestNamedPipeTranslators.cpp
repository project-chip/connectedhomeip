/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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

#include <oob-accessors/InMemoryOOBAccessorRegistry.h>
#include <oob-accessors/OOBAccessor.h>
#include <posix/named_pipe/CommandTranslator.h>
#include <posix/named_pipe/Dispatcher.h>
#include <posix/named_pipe/translators/AmbientContextTranslator.h>
#include <posix/named_pipe/translators/BasicInformationTranslator.h>
#include <posix/named_pipe/translators/BooleanStateTranslator.h>
#include <posix/named_pipe/translators/BridgedDeviceTranslator.h>
#include <posix/named_pipe/translators/ClosureControllerTranslator.h>
#include <posix/named_pipe/translators/ControlBridgeTranslator.h>
#include <posix/named_pipe/translators/DoorLockControllerTranslator.h>
#include <posix/named_pipe/translators/DoorbellTranslator.h>
#include <posix/named_pipe/translators/ElectricalEnergyMeasurementTranslator.h>
#include <posix/named_pipe/translators/HeatPumpTranslator.h>
#include <posix/named_pipe/translators/ModeSelectTranslator.h>
#include <posix/named_pipe/translators/OccupancyTranslator.h>
#include <posix/named_pipe/translators/OnOffLightSwitchTranslator.h>
#include <posix/named_pipe/translators/OnOffSensorTranslator.h>
#include <posix/named_pipe/translators/OnOffTranslator.h>
#include <posix/named_pipe/translators/ProximityRangingTranslator.h>
#include <posix/named_pipe/translators/PumpControllerTranslator.h>
#include <posix/named_pipe/translators/RvcTranslator.h>
#include <posix/named_pipe/translators/ThermostatControllerTranslator.h>
#include <posix/named_pipe/translators/WindowCoveringControllerTranslator.h>

#include <clusters/ColorControl/Commands.h>
#include <clusters/ColorControl/Ids.h>
#include <clusters/DoorLock/Commands.h>
#include <clusters/Groups/Commands.h>
#include <clusters/LevelControl/Commands.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/ScenesManagement/Commands.h>
#include <clusters/Thermostat/Commands.h>
#include <lib/core/CHIPError.h>
#include <lib/core/TLV.h>
#include <lib/support/Span.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <pw_unit_test/framework.h>

#include <json/json.h>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::NamedPipe;

namespace {

class MockOOBAccessor : public OOBAccessor
{
public:
    std::optional<CHIP_ERROR> HandleAction(CharSpan action, ByteSpan tlvData) override
    {
        mLastAction = std::string(action.data(), action.size());
        mLastData.assign(tlvData.begin(), tlvData.end());
        return mResultToReturn;
    }

    std::string mLastAction;
    std::vector<uint8_t> mLastData;
    std::optional<CHIP_ERROR> mResultToReturn = CHIP_NO_ERROR;
};

Json::Value ParseJson(const std::string & jsonStr)
{
    Json::Value root;
    Json::CharReaderBuilder builder;
    std::string errs;
    std::istringstream stream(jsonStr);
    EXPECT_TRUE(Json::parseFromStream(builder, stream, &root, &errs));
    return root;
}

} // namespace

class TestNamedPipeTranslators : public ::testing::Test
{
protected:
    void SetUp() override
    {
        mRegistry.Clear();
        auto mock     = std::make_unique<MockOOBAccessor>();
        mMockAccessor = mock.get();
        EXPECT_EQ(mRegistry.Register(std::move(mock)), CHIP_NO_ERROR);
    }

    void TearDown() override
    {
        mRegistry.Clear();
        mMockAccessor = nullptr;
    }

    InMemoryOOBAccessorRegistry mRegistry;
    MockOOBAccessor * mMockAccessor = nullptr;
};

TEST_F(TestNamedPipeTranslators, CommandTranslator_ExtractBool)
{
    Json::Value json;
    json["bool_true"]  = true;
    json["bool_false"] = false;
    json["int_1"]      = 1;
    json["int_0"]      = 0;
    json["int_neg"]    = -1;
    json["int_2"]      = 2;
    json["str_val"]    = "true";

    EXPECT_EQ(CommandTranslator::ExtractBool(json, "bool_true"), std::make_optional(true));
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "bool_false"), std::make_optional(false));
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "int_1"), std::make_optional(true));
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "int_0"), std::make_optional(false));
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "int_neg"), std::make_optional(true));
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "int_2"), std::make_optional(true));
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "str_val"), std::nullopt);
    EXPECT_EQ(CommandTranslator::ExtractBool(json, "missing"), std::nullopt);
}

TEST_F(TestNamedPipeTranslators, CommandTranslator_ExtractUInt)
{
    Json::Value json;
    json["uint8_ok"]    = 200;
    json["uint8_max"]   = 255;
    json["uint8_over"]  = 256;
    json["uint8_neg"]   = -5;
    json["uint16_ok"]   = 50000;
    json["uint16_over"] = 70000;
    json["uint32_ok"]   = Json::UInt64(3000000000ULL);
    json["str_val"]     = "123";

    EXPECT_EQ(CommandTranslator::ExtractUInt<uint8_t>(json, "uint8_ok"), std::make_optional<uint8_t>(200));
    EXPECT_EQ(CommandTranslator::ExtractUInt<uint8_t>(json, "uint8_max"), std::make_optional<uint8_t>(255));
    EXPECT_EQ(CommandTranslator::ExtractUInt<uint8_t>(json, "uint8_over"), std::nullopt);
    EXPECT_EQ(CommandTranslator::ExtractUInt<uint8_t>(json, "uint8_neg"), std::nullopt);

    EXPECT_EQ(CommandTranslator::ExtractUInt<uint16_t>(json, "uint16_ok"), std::make_optional<uint16_t>(50000));
    EXPECT_EQ(CommandTranslator::ExtractUInt<uint16_t>(json, "uint16_over"), std::nullopt);

    EXPECT_EQ(CommandTranslator::ExtractUInt<uint32_t>(json, "uint32_ok"), std::make_optional<uint32_t>(3000000000U));
    EXPECT_EQ(CommandTranslator::ExtractUInt<uint32_t>(json, "str_val"), std::nullopt);
    EXPECT_EQ(CommandTranslator::ExtractUInt<uint32_t>(json, "missing"), std::nullopt);
}

TEST_F(TestNamedPipeTranslators, OnOffTranslator)
{
    OnOffTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 1U);
    EXPECT_TRUE(names[0].data_equal("SetOnOff"_span));

    // Valid boolean OnOff
    Json::Value validBool = ParseJson(R"({"Name": "SetOnOff", "OnOff": true})");
    EXPECT_EQ(translator.TranslateAndExecute(1, validBool, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetOnOff");

    // Valid integer OnOff
    Json::Value validInt = ParseJson(R"({"Name": "SetOnOff", "OnOff": 0})");
    EXPECT_EQ(translator.TranslateAndExecute(1, validInt, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetOnOff");

    // Missing OnOff field
    Json::Value missing = ParseJson(R"({"Name": "SetOnOff"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, missing, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
}

TEST_F(TestNamedPipeTranslators, OccupancyTranslator)
{
    OccupancyTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 2U);

    // SetOccupancy
    Json::Value occJson = ParseJson(R"({"Name": "SetOccupancy", "Occupancy": true})");
    EXPECT_EQ(translator.TranslateAndExecute(1, occJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetAttribute");

    // SetHoldTime
    Json::Value holdJson = ParseJson(R"({"Name": "SetHoldTime", "HoldTime": 120})");
    EXPECT_EQ(translator.TranslateAndExecute(1, holdJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetAttribute");

    // Invalid HoldTime
    Json::Value invalidHold = ParseJson(R"({"Name": "SetHoldTime", "HoldTime": -1})");
    EXPECT_EQ(translator.TranslateAndExecute(1, invalidHold, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, ProximityRangingTranslator)
{
    ProximityRangingTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 1U);

    // SetRangingConstraints: one disabled entry and one Intervals entry
    Json::Value json = ParseJson(R"({
        "Name": "SetRangingConstraints",
        "Constraints": [
            {"Technology": 3, "Role": 3, "Enabled": false},
            {"Technology": 3, "Role": 2, "MinRangingInterval": 10, "MaxSessionDuration": 60, "MaxRangingInstances": 5}
        ]
    })");
    EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetRangingConstraints");

    // Empty list
    Json::Value empty = ParseJson(R"({"Name": "SetRangingConstraints", "Constraints": []})");
    EXPECT_EQ(translator.TranslateAndExecute(1, empty, mRegistry), CHIP_NO_ERROR);

    // Missing list, missing role, out-of-range technology
    Json::Value missingList = ParseJson(R"({"Name": "SetRangingConstraints"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, missingList, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
    Json::Value missingRole =
        ParseJson(R"({"Name": "SetRangingConstraints", "Constraints": [{"Technology": 3, "Enabled": false}]})");
    EXPECT_EQ(translator.TranslateAndExecute(1, missingRole, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
    Json::Value outofrangeTech =
        ParseJson(R"({"Name": "SetRangingConstraints", "Constraints": [{"Technology": 9, "Role": 3, "Enabled": false}]})");
    EXPECT_EQ(translator.TranslateAndExecute(1, outofrangeTech, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unknownAction = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknownAction, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, BooleanStateTranslator)
{
    BooleanStateTranslator translator;

    // SetBooleanState with StateValue
    Json::Value json1 = ParseJson(R"({"Name": "SetBooleanState", "StateValue": true})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json1, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetAttribute");

    // SetBooleanState with NewState
    Json::Value json2 = ParseJson(R"({"Name": "SetBooleanState", "NewState": false})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json2, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetAttribute");

    // SetStateValue with BooleanState
    Json::Value json3 = ParseJson(R"({"Name": "SetStateValue", "BooleanState": 1})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json3, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetAttribute");

    // Missing state field
    Json::Value invalid = ParseJson(R"({"Name": "SetBooleanState"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, invalid, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
}

TEST_F(TestNamedPipeTranslators, BasicInformationTranslator)
{
    BasicInformationTranslator translator;

    // IncreaseConfigurationVersion
    Json::Value json1 = ParseJson(R"({"Name": "IncreaseConfigurationVersion"})");
    EXPECT_EQ(translator.TranslateAndExecute(0, json1, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "IncreaseConfigurationVersion");

    // SimulateConfigurationVersionChange alias
    Json::Value json2 = ParseJson(R"({"Name": "SimulateConfigurationVersionChange"})");
    EXPECT_EQ(translator.TranslateAndExecute(0, json2, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SimulateConfigurationVersionChange");

    // Unknown
    Json::Value unknown = ParseJson(R"({"Name": "Unknown"})");
    EXPECT_EQ(translator.TranslateAndExecute(0, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, ElectricalEnergyMeasurementTranslator)
{
    ElectricalEnergyMeasurementTranslator translator;

    // GenerateElectricalEnergyMeasurementSnapshots
    Json::Value json = ParseJson(R"({"Name": "GenerateElectricalEnergyMeasurementSnapshots"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "GenerateElectricalEnergyMeasurementSnapshots");
}

TEST_F(TestNamedPipeTranslators, ModeSelectTranslator)
{
    ModeSelectTranslator translator;

    // SetModeSelectCurrentMode with NewMode
    Json::Value json1 = ParseJson(R"({"Name": "SetModeSelectCurrentMode", "NewMode": 1})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json1, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetModeSelectCurrentMode");

    // SetModeSelectCurrentMode with Mode fallback
    Json::Value json2 = ParseJson(R"({"Name": "SetModeSelectCurrentMode", "Mode": 2})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json2, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetModeSelectCurrentMode");

    // Missing mode field
    Json::Value invalid = ParseJson(R"({"Name": "SetModeSelectCurrentMode"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, invalid, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    // Out of range mode field
    Json::Value outOfRange = ParseJson(R"({"Name": "SetModeSelectCurrentMode", "NewMode": 256})");
    EXPECT_EQ(translator.TranslateAndExecute(1, outOfRange, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
}

TEST_F(TestNamedPipeTranslators, AmbientContextTranslator)
{
    AmbientContextTranslator translator;

    // SetAmbientContextSupport
    Json::Value suppJson = ParseJson(R"({"Name": "SetAmbientContextSupport", "AmbientContextType": [{"TypeId": 75, "TagId": 1}]})");
    EXPECT_EQ(translator.TranslateAndExecute(1, suppJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetAmbientContextSupport");

    // AddAmbientContextDetect
    Json::Value detJson = ParseJson(
        R"({"Name": "AddAmbientContextDetect", "AmbientContextType": [{"TypeId": 75, "TagId": 1}], "DetectionConfidence": 85})");
    EXPECT_EQ(translator.TranslateAndExecute(1, detJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "AddAmbientContextDetect");

    // SetSensorFusionSupported
    Json::Value fusionJson =
        ParseJson(R"({"Name": "SetSensorFusionSupported", "AmbientContextType": [{"TypeId": 75, "TagId": 1}]})");
    EXPECT_EQ(translator.TranslateAndExecute(1, fusionJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetSensorFusionSupported");

    // SetObjectCount
    Json::Value countJson = ParseJson(R"({"Name": "SetObjectCount", "ObjectCount": 12})");
    EXPECT_EQ(translator.TranslateAndExecute(1, countJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetObjectCount");

    // SetPredictedActivity
    Json::Value predJson = ParseJson(R"({
        "Name": "SetPredictedActivity",
        "PredAct": [
            {
                "AmbientContextType": [{"TypeId": 75, "TagId": 1}],
                "StartTStamp": 100,
                "EndTStamp": 200,
                "Conf": 90,
                "CrowdDetect": true,
                "CrowdCnt": 5
            }
        ]
    })");
    // SetPredictedActivity with multiple nested semantic tags
    Json::Value predMultiJson = ParseJson(R"({
        "Name": "SetPredictedActivity",
        "PredAct": [
            {
                "AmbientContextType": [
                    {"TypeId": 75, "TagId": 1},
                    {"TypeId": 75, "TagId": 2},
                    {"TypeId": 75, "TagId": 3},
                    {"TypeId": 75, "TagId": 4},
                    {"TypeId": 75, "TagId": 5},
                    {"TypeId": 75, "TagId": 6},
                    {"TypeId": 75, "TagId": 7},
                    {"TypeId": 75, "TagId": 8}
                ],
                "StartTStamp": 100,
                "EndTStamp": 200,
                "Conf": 90,
                "CrowdDetect": true,
                "CrowdCnt": 5
            }
        ]
    })");
    EXPECT_EQ(translator.TranslateAndExecute(1, predMultiJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetPredictedActivity");

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "Unknown"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, RvcTranslator)
{
    RvcTranslator translator;

    // Parameterless actions
    Json::Value resetJson = ParseJson(R"({"Name": "Reset"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, resetJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "Reset");

    Json::Value dockedJson = ParseJson(R"({"Name": "Docked"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, dockedJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "Docked");

    // ErrorEvent
    Json::Value errJson = ParseJson(R"({"Name": "ErrorEvent", "Error": "DustBinFull"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, errJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ErrorEvent");

    // AddMap
    Json::Value addMapJson = ParseJson(R"({"Name": "AddMap", "MapId": 1, "MapName": "LivingRoom"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, addMapJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "AddMap");

    // RemoveMap
    Json::Value remMapJson = ParseJson(R"({"Name": "RemoveMap", "MapId": 1})");
    EXPECT_EQ(translator.TranslateAndExecute(1, remMapJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "RemoveMap");

    // AddArea
    Json::Value addAreaJson = ParseJson(R"({"Name": "AddArea", "AreaId": 10, "MapId": 1, "LocationName": "Couch"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, addAreaJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "AddArea");

    // RemoveArea
    Json::Value remAreaJson = ParseJson(R"({"Name": "RemoveArea", "AreaId": 10})");
    EXPECT_EQ(translator.TranslateAndExecute(1, remAreaJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "RemoveArea");

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, BridgedDeviceTranslator)
{
    BridgedDeviceTranslator translator;

    // Valid AddBridgedDevice action
    Json::Value validAddJson =
        ParseJson(R"({"Name": "AddBridgedDevice", "Device": "electrical-sensor", "DeviceInterfaceId": "sensor-1"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, validAddJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "AddBridgedDevice");

    // With AggregatorEndpointId
    Json::Value parentJson = ParseJson(
        R"({"Name": "AddBridgedDevice", "Device": "electrical-sensor", "DeviceInterfaceId": "sensor-2", "AggregatorEndpointId": 5})");
    EXPECT_EQ(translator.TranslateAndExecute(1, parentJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "AddBridgedDevice");

    // Missing Device field
    Json::Value missingDevice = ParseJson(R"({"Name": "AddBridgedDevice"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, missingDevice, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    Json::Value missingAddId = ParseJson(R"({"Name": "AddBridgedDevice", "Device": "electrical-sensor"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, missingAddId, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "AddBridgedDevice");

    Json::Value mistypedAddId = ParseJson(R"({"Name": "AddBridgedDevice", "Device": "electrical-sensor", "DeviceInterfaceId": 1})");
    EXPECT_EQ(translator.TranslateAndExecute(1, mistypedAddId, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
    Json::Value emptyAddId = ParseJson(R"({"Name": "AddBridgedDevice", "Device": "electrical-sensor", "DeviceInterfaceId": ""})");
    EXPECT_EQ(translator.TranslateAndExecute(1, emptyAddId, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    // Valid RemoveBridgedDevice action
    Json::Value validRemoveJson = ParseJson(R"({"Name": "RemoveBridgedDevice", "DeviceInterfaceId": "sensor-1"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, validRemoveJson, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "RemoveBridgedDevice");

    // Missing DeviceInterfaceId field
    Json::Value missingDeviceInterfaceId = ParseJson(R"({"Name": "RemoveBridgedDevice"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, missingDeviceInterfaceId, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);
    Json::Value mistypedDeviceInterfaceId = ParseJson(R"({"Name": "RemoveBridgedDevice", "DeviceInterfaceId": 10})");
    EXPECT_EQ(translator.TranslateAndExecute(1, mistypedDeviceInterfaceId, mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, DoorbellTranslator)
{
    DoorbellTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 2U);

    // ShortPress
    Json::Value json1 = ParseJson(R"({"Name": "ShortPress"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json1, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ShortPress");

    // Press (alias)
    Json::Value json2 = ParseJson(R"({"Name": "Press"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, json2, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ShortPress");

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, OnOffLightSwitchTranslator)
{
    OnOffLightSwitchTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 5U);

    // Reads the anonymous structure written by the translator and returns its context-tagged unsigned fields.
    auto decode = [this](std::optional<uint64_t>(&fields)[4]) {
        TLV::TLVReader reader;
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        while (reader.Next() == CHIP_NO_ERROR)
        {
            uint64_t value;
            ASSERT_EQ(reader.Get(value), CHIP_NO_ERROR);
            uint32_t tagNum = TLV::TagNumFromTag(reader.GetTag());
            ASSERT_LT(tagNum, 4U);
            fields[tagNum] = value;
        }
        ASSERT_EQ(reader.ExitContainer(outerType), CHIP_NO_ERROR);
    };

    for (const char * action : { "SwitchOn", "SwitchOff", "SwitchToggle" })
    {
        Json::Value json = ParseJson(std::string(R"({"Name": ")") + action + R"("})");
        EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
        std::optional<uint64_t> fields[4];
        decode(fields);
        EXPECT_EQ(fields[1], std::make_optional<uint64_t>(1));
        EXPECT_FALSE(fields[2].has_value());
    }

    // SwitchIdentify
    Json::Value identify = ParseJson(R"({"Name": "SwitchIdentify", "IdentifyTime": 10})");
    EXPECT_EQ(translator.TranslateAndExecute(1, identify, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SwitchIdentify");
    {
        std::optional<uint64_t> fields[4];
        decode(fields);
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(10));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SwitchIdentify"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SwitchIdentify", "IdentifyTime": 70000})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // SwitchTriggerEffect with explicit and default EffectVariant
    Json::Value effect = ParseJson(R"({"Name": "SwitchTriggerEffect", "EffectIdentifier": 2, "EffectVariant": 0})");
    EXPECT_EQ(translator.TranslateAndExecute(1, effect, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SwitchTriggerEffect");
    {
        std::optional<uint64_t> fields[4];
        decode(fields);
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(2));
        EXPECT_EQ(fields[3], std::make_optional<uint64_t>(0));
    }
    Json::Value effectDefaultVariant = ParseJson(R"({"Name": "SwitchTriggerEffect", "EffectIdentifier": 1})");
    EXPECT_EQ(translator.TranslateAndExecute(1, effectDefaultVariant, mRegistry), CHIP_NO_ERROR);
    {
        std::optional<uint64_t> fields[4];
        decode(fields);
        EXPECT_EQ(fields[3], std::make_optional<uint64_t>(0));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SwitchTriggerEffect"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(
                  1, ParseJson(R"({"Name": "SwitchTriggerEffect", "EffectIdentifier": 1, "EffectVariant": 256})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, OnOffSensorTranslator)
{
    OnOffSensorTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 4U);

    auto decode = [this](std::optional<uint64_t>(&fields)[4]) {
        TLV::TLVReader reader;
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        while (reader.Next() == CHIP_NO_ERROR)
        {
            uint64_t value;
            ASSERT_EQ(reader.Get(value), CHIP_NO_ERROR);
            uint32_t tagNum = TLV::TagNumFromTag(reader.GetTag());
            ASSERT_LT(tagNum, 4U);
            fields[tagNum] = value;
        }
        ASSERT_EQ(reader.ExitContainer(outerType), CHIP_NO_ERROR);
    };

    for (const char * action : { "SensorOn", "SensorOff", "SensorToggle" })
    {
        Json::Value json = ParseJson(std::string(R"({"Name": ")") + action + R"("})");
        EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
        std::optional<uint64_t> fields[4];
        decode(fields);
        EXPECT_EQ(fields[1], std::make_optional<uint64_t>(1));
        EXPECT_FALSE(fields[2].has_value());
    }

    Json::Value identify = ParseJson(R"({"Name": "SensorIdentify", "IdentifyTime": 10})");
    EXPECT_EQ(translator.TranslateAndExecute(1, identify, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SensorIdentify");
    {
        std::optional<uint64_t> fields[4];
        decode(fields);
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(10));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SensorIdentify"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SensorIdentify", "IdentifyTime": 70000})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SensorIdentify", "IdentifyTime": -1})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SensorIdentify", "IdentifyTime": "10"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    mMockAccessor->mResultToReturn = CHIP_ERROR_INCORRECT_STATE;
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "SensorOn"})"), mRegistry), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestNamedPipeTranslators, HeatPumpTranslator)
{
    HeatPumpTranslator translator;
    EXPECT_EQ(translator.GetActionNames().size(), 1U);

    Json::Value json = ParseJson(R"({"Name": "HeatPumpSetpointRaiseLower", "Mode": 2, "Amount": -15})");
    EXPECT_EQ(translator.TranslateAndExecute(3, json, mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "HeatPumpSetpointRaiseLower");

    TLV::TLVReader reader;
    reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
    ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
    TLV::TLVType outerType;
    ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
    EndpointId endpointId = kInvalidEndpointId;
    uint8_t mode          = 0;
    int8_t amount         = 0;
    ASSERT_EQ(reader.Next(TLV::ContextTag(1)), CHIP_NO_ERROR);
    ASSERT_EQ(reader.Get(endpointId), CHIP_NO_ERROR);
    ASSERT_EQ(reader.Next(TLV::ContextTag(2)), CHIP_NO_ERROR);
    ASSERT_EQ(reader.Get(mode), CHIP_NO_ERROR);
    ASSERT_EQ(reader.Next(TLV::ContextTag(3)), CHIP_NO_ERROR);
    ASSERT_EQ(reader.Get(amount), CHIP_NO_ERROR);
    EXPECT_EQ(endpointId, 3);
    EXPECT_EQ(mode, 2);
    EXPECT_EQ(amount, -15);

    // Amount is an int8 step and Mode a uint8 enum: out-of-range or missing values are rejected.
    EXPECT_EQ(translator.TranslateAndExecute(3, ParseJson(R"({"Name": "HeatPumpSetpointRaiseLower", "Mode": 0, "Amount": 200})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(
                  3, ParseJson(R"({"Name": "HeatPumpSetpointRaiseLower", "Mode": 0, "Amount": 18446744073709551615})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(3, ParseJson(R"({"Name": "HeatPumpSetpointRaiseLower", "Mode": -1, "Amount": 5})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(3, ParseJson(R"({"Name": "HeatPumpSetpointRaiseLower", "Mode": 0})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(3, ParseJson(R"({"Name": "UnknownAction"})"), mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, ClosureControllerTranslator)
{
    ClosureControllerTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 10U);

    // Reads the anonymous structure written by the translator and returns its context-tagged fields, booleans as 0/1.
    auto decode = [this](std::optional<uint64_t>(&fields)[6]) {
        TLV::TLVReader reader;
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        while (reader.Next() == CHIP_NO_ERROR)
        {
            uint32_t tagNum = TLV::TagNumFromTag(reader.GetTag());
            ASSERT_LT(tagNum, 6U);
            if (reader.GetType() == TLV::kTLVType_Boolean)
            {
                bool value;
                ASSERT_EQ(reader.Get(value), CHIP_NO_ERROR);
                fields[tagNum] = static_cast<uint64_t>(value);
            }
            else
            {
                uint64_t value;
                ASSERT_EQ(reader.Get(value), CHIP_NO_ERROR);
                fields[tagNum] = value;
            }
        }
        ASSERT_EQ(reader.ExitContainer(outerType), CHIP_NO_ERROR);
    };

    // MoveTo: Position -> tag 2, Speed -> tag 3, Latch -> tag 5
    for (const char * action : { "ClosureMoveTo", "ClosureGroupedMoveTo" })
    {
        Json::Value json = ParseJson(std::string(R"({"Name": ")") + action + R"(", "Position": 3, "Latch": true, "Speed": 2})");
        EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
        std::optional<uint64_t> fields[6];
        decode(fields);
        EXPECT_EQ(fields[1], std::make_optional<uint64_t>(1));
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(3));
        EXPECT_EQ(fields[3], std::make_optional<uint64_t>(2));
        EXPECT_FALSE(fields[4].has_value());
        EXPECT_EQ(fields[5], std::make_optional<uint64_t>(1));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureMoveTo"})"), mRegistry), CHIP_NO_ERROR);
    {
        std::optional<uint64_t> fields[6];
        decode(fields);
        EXPECT_FALSE(fields[2].has_value());
        EXPECT_FALSE(fields[3].has_value());
        EXPECT_FALSE(fields[5].has_value());
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureMoveTo", "Position": 256})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureMoveTo", "Latch": "yes"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // SetTarget: Position -> tag 4, Speed -> tag 3, Latch -> tag 5
    for (const char * action : { "ClosureSetTarget", "ClosureGroupedSetTarget" })
    {
        Json::Value json = ParseJson(std::string(R"({"Name": ")") + action + R"(", "Position": 5000, "Latch": false, "Speed": 1})");
        EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
        std::optional<uint64_t> fields[6];
        decode(fields);
        EXPECT_FALSE(fields[2].has_value());
        EXPECT_EQ(fields[3], std::make_optional<uint64_t>(1));
        EXPECT_EQ(fields[4], std::make_optional<uint64_t>(5000));
        EXPECT_EQ(fields[5], std::make_optional<uint64_t>(0));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureSetTarget", "Position": 70000})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // Step: Direction -> tag 2, Speed -> tag 3, NumberOfSteps -> tag 4
    for (const char * action : { "ClosureStep", "ClosureGroupedStep" })
    {
        Json::Value json =
            ParseJson(std::string(R"({"Name": ")") + action + R"(", "Direction": 1, "NumberOfSteps": 2, "Speed": 3})");
        EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
        std::optional<uint64_t> fields[6];
        decode(fields);
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(1));
        EXPECT_EQ(fields[3], std::make_optional<uint64_t>(3));
        EXPECT_EQ(fields[4], std::make_optional<uint64_t>(2));
        EXPECT_FALSE(fields[5].has_value());
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureStep", "Direction": 1})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // Parameterless actions
    for (const char * action : { "ClosureStop", "ClosureCalibrate" })
    {
        Json::Value json = ParseJson(std::string(R"({"Name": ")") + action + R"("})");
        EXPECT_EQ(translator.TranslateAndExecute(1, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
    }

    // Identify: IdentifyTime -> tag 4
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureIdentify", "IdentifyTime": 10})"), mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ClosureIdentify");
    {
        std::optional<uint64_t> fields[6];
        decode(fields);
        EXPECT_EQ(fields[4], std::make_optional<uint64_t>(10));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureIdentify"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // TriggerEffect: EffectIdentifier -> tag 2, EffectVariant -> tag 3 (defaults to 0)
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureTriggerEffect", "EffectIdentifier": 1})"), mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ClosureTriggerEffect");
    {
        std::optional<uint64_t> fields[6];
        decode(fields);
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(1));
        EXPECT_EQ(fields[3], std::make_optional<uint64_t>(0));
    }
    EXPECT_EQ(translator.TranslateAndExecute(1, ParseJson(R"({"Name": "ClosureTriggerEffect"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(
                  1, ParseJson(R"({"Name": "ClosureTriggerEffect", "EffectIdentifier": 1, "EffectVariant": 256})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(1, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, WindowCoveringControllerTranslator)
{
    WindowCoveringControllerTranslator translator;
    auto names = translator.GetActionNames();
    EXPECT_EQ(names.size(), 5U);

    constexpr EndpointId kEndpoint = 7;

    // Reads the anonymous structure written by the translator and returns its context-tagged fields.
    auto decode = [this](std::optional<uint64_t>(&fields)[3]) {
        TLV::TLVReader reader;
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        while (reader.Next() == CHIP_NO_ERROR)
        {
            uint32_t tagNum = TLV::TagNumFromTag(reader.GetTag());
            ASSERT_LT(tagNum, 3U);
            uint64_t value;
            ASSERT_EQ(reader.Get(value), CHIP_NO_ERROR);
            fields[tagNum] = value;
        }
        ASSERT_EQ(reader.ExitContainer(outerType), CHIP_NO_ERROR);
    };

    // Parameterless actions: only the endpoint is sent, as tag 1.
    for (const char * action : { "WindowCoveringUpOrOpen", "WindowCoveringDownOrClose", "WindowCoveringStopMotion" })
    {
        Json::Value json = ParseJson(std::string(R"({"Name": ")") + action + R"("})");
        EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, json, mRegistry), CHIP_NO_ERROR);
        EXPECT_EQ(mMockAccessor->mLastAction, action);
        std::optional<uint64_t> fields[3];
        decode(fields);
        EXPECT_EQ(fields[1], std::make_optional<uint64_t>(kEndpoint));
        EXPECT_FALSE(fields[2].has_value());
    }

    // GoToLiftPercentage: LiftPercent100thsValue -> tag 2
    EXPECT_EQ(
        translator.TranslateAndExecute(
            kEndpoint, ParseJson(R"({"Name": "WindowCoveringGoToLiftPercentage", "LiftPercent100thsValue": 5000})"), mRegistry),
        CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "WindowCoveringGoToLiftPercentage");
    {
        std::optional<uint64_t> fields[3];
        decode(fields);
        EXPECT_EQ(fields[1], std::make_optional<uint64_t>(kEndpoint));
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(5000));
    }

    // GoToTiltPercentage: TiltPercent100thsValue -> tag 2
    EXPECT_EQ(
        translator.TranslateAndExecute(
            kEndpoint, ParseJson(R"({"Name": "WindowCoveringGoToTiltPercentage", "TiltPercent100thsValue": 10000})"), mRegistry),
        CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "WindowCoveringGoToTiltPercentage");
    {
        std::optional<uint64_t> fields[3];
        decode(fields);
        EXPECT_EQ(fields[1], std::make_optional<uint64_t>(kEndpoint));
        EXPECT_EQ(fields[2], std::make_optional<uint64_t>(10000));
    }

    // Missing value, value of the wrong type, out of the uint16_t range, and the other action's key.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "WindowCoveringGoToLiftPercentage"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(
        translator.TranslateAndExecute(
            kEndpoint, ParseJson(R"({"Name": "WindowCoveringGoToLiftPercentage", "LiftPercent100thsValue": "half"})"), mRegistry),
        CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(
        translator.TranslateAndExecute(
            kEndpoint, ParseJson(R"({"Name": "WindowCoveringGoToTiltPercentage", "TiltPercent100thsValue": 65536})"), mRegistry),
        CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(
        translator.TranslateAndExecute(
            kEndpoint, ParseJson(R"({"Name": "WindowCoveringGoToTiltPercentage", "LiftPercent100thsValue": 5000})"), mRegistry),
        CHIP_ERROR_INVALID_ARGUMENT);

    // Missing Name
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({})"), mRegistry), CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unknown = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, unknown, mRegistry), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, ThermostatControllerTranslator)
{
    using namespace chip::app::Clusters;
    static constexpr EndpointId kEndpoint = 3;
    ThermostatControllerTranslator translator;
    EXPECT_EQ(translator.GetActionNames().size(), 25U);

    // Positions `reader` on the command fields (tag 2) of the last action, which the bound server decodes.
    auto readFields = [this](TLV::TLVReader & reader) {
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        ASSERT_EQ(reader.Next(TLV::ContextTag(1)), CHIP_NO_ERROR);
        EndpointId endpointId;
        ASSERT_EQ(reader.Get(endpointId), CHIP_NO_ERROR);
        EXPECT_EQ(endpointId, kEndpoint);
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::ContextTag(2)), CHIP_NO_ERROR);
    };

    // A positive Amount must still be encoded as a signed integer.
    EXPECT_EQ(translator.TranslateAndExecute(
                  kEndpoint, ParseJson(R"({"Name": "ThermostatSetpointRaiseLower", "Mode": 1, "Amount": 10})"), mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ThermostatSetpointRaiseLower");
    {
        TLV::TLVReader reader;
        readFields(reader);
        Thermostat::Commands::SetpointRaiseLower::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_EQ(command.mode, Thermostat::SetpointRaiseLowerModeEnum::kCool);
        EXPECT_EQ(command.amount, 10);
    }

    EXPECT_EQ(translator.TranslateAndExecute(
                  kEndpoint, ParseJson(R"({"Name": "ThermostatAddGroup", "GroupID": 257, "GroupName": "Upstairs"})"), mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        Groups::Commands::AddGroup::DecodableType command;
        ASSERT_EQ(command.Decode(reader, kUndefinedFabricIndex), CHIP_NO_ERROR);
        EXPECT_EQ(command.groupID, 257);
        EXPECT_TRUE(command.groupName.data_equal("Upstairs"_span));
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ThermostatSetWeeklySchedule",
        "NumberOfTransitionsForSequence": 1, "DayOfWeekForSequence": 1, "ModeForSequence": 1,
        "Transitions": [{"TransitionTime": 360, "HeatSetpoint": 2000, "CoolSetpoint": null}]})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        Thermostat::Commands::SetWeeklySchedule::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        auto transitions = command.transitions.begin();
        ASSERT_TRUE(transitions.Next());
        const auto & transition = transitions.GetValue();
        EXPECT_EQ(transition.transitionTime, 360);
        ASSERT_FALSE(transition.heatSetpoint.IsNull());
        EXPECT_EQ(transition.heatSetpoint.Value(), 2000);
        EXPECT_TRUE(transition.coolSetpoint.IsNull());
        EXPECT_FALSE(transitions.Next());
        EXPECT_EQ(transitions.GetStatus(), CHIP_NO_ERROR);
    }

    EXPECT_EQ(translator.TranslateAndExecute(
                  kEndpoint, ParseJson(R"({"Name": "ThermostatSetActivePresetRequest", "PresetHandle": "0a1B"})"), mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        Thermostat::Commands::SetActivePresetRequest::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        ASSERT_FALSE(command.presetHandle.IsNull());
        const uint8_t kExpected[] = { 0x0A, 0x1B };
        EXPECT_TRUE(command.presetHandle.Value().data_equal(ByteSpan(kExpected)));
    }

    // Commands without fields still carry an empty tag 2 structure.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ThermostatRemoveAllGroups"})"), mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ThermostatSetpointRaiseLower", "Amount": "ten"})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(
                  kEndpoint, ParseJson(R"({"Name": "ThermostatSetActivePresetRequest", "PresetHandle": "abc"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "UnknownAction"})"), mRegistry),
              CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, DoorLockControllerTranslator)
{
    using namespace chip::app::Clusters;
    static constexpr EndpointId kEndpoint = 3;
    DoorLockControllerTranslator translator;
    EXPECT_EQ(translator.GetActionNames().size(), 35U);

    // Positions `reader` on the command fields (tag 2) of the last action, which the bound server decodes.
    auto readFields = [this](TLV::TLVReader & reader) {
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        ASSERT_EQ(reader.Next(TLV::ContextTag(1)), CHIP_NO_ERROR);
        EndpointId endpointId;
        ASSERT_EQ(reader.Get(endpointId), CHIP_NO_ERROR);
        EXPECT_EQ(endpointId, kEndpoint);
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::ContextTag(2)), CHIP_NO_ERROR);
    };

    EXPECT_EQ(
        translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockUnlockDoor", "PINCode": "31323334"})"), mRegistry),
        CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "DoorLockUnlockDoor");
    {
        TLV::TLVReader reader;
        readFields(reader);
        DoorLock::Commands::UnlockDoor::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        ASSERT_TRUE(command.PINCode.HasValue());
        EXPECT_TRUE(command.PINCode.Value().data_equal(ByteSpan(reinterpret_cast<const uint8_t *>("1234"), 4)));
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockSetCredential", "OperationType": 0,
        "Credential": {"CredentialType": 1, "CredentialIndex": 2}, "CredentialData": "35363738",
        "UserIndex": null, "UserStatus": null, "UserType": null})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        DoorLock::Commands::SetCredential::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_EQ(command.operationType, DoorLock::DataOperationTypeEnum::kAdd);
        EXPECT_EQ(command.credential.credentialType, DoorLock::CredentialTypeEnum::kPin);
        EXPECT_EQ(command.credential.credentialIndex, 2);
        EXPECT_TRUE(command.credentialData.data_equal(ByteSpan(reinterpret_cast<const uint8_t *>("5678"), 4)));
        EXPECT_TRUE(command.userIndex.IsNull());
        EXPECT_TRUE(command.userStatus.IsNull());
        EXPECT_TRUE(command.userType.IsNull());
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockClearCredential", "Credential": null})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        DoorLock::Commands::ClearCredential::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_TRUE(command.credential.IsNull());
    }

    // Commands without fields still carry an empty tag 2 structure.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockLockDoor"})"), mRegistry), CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        DoorLock::Commands::LockDoor::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_FALSE(command.PINCode.HasValue());
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockLockDoor", "PINCode": "313"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockLockDoor", "PINCode": "zz"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockGetCredentialStatus", "Credential": 1})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(
        translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockUnlockDoor", "PinCode": "31323334"})"), mRegistry),
        CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "DoorLockClearCredential"})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "UnknownAction"})"), mRegistry),
              CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, PumpControllerTranslator)
{
    using namespace chip::app::Clusters;
    static constexpr EndpointId kEndpoint = 3;
    PumpControllerTranslator translator;
    EXPECT_EQ(translator.GetActionNames().size(), 31U);

    // Positions `reader` on the command fields (tag 2) of the last action, which the bound server decodes.
    auto readFields = [this](TLV::TLVReader & reader) {
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        ASSERT_EQ(reader.Next(TLV::ContextTag(1)), CHIP_NO_ERROR);
        EndpointId endpointId;
        ASSERT_EQ(reader.Get(endpointId), CHIP_NO_ERROR);
        EXPECT_EQ(endpointId, kEndpoint);
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::ContextTag(2)), CHIP_NO_ERROR);
    };

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpMoveToLevel", "Level": 128,
        "TransitionTime": null, "OptionsMask": 1, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "PumpMoveToLevel");
    {
        TLV::TLVReader reader;
        readFields(reader);
        LevelControl::Commands::MoveToLevel::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_EQ(command.level, 128);
        EXPECT_TRUE(command.transitionTime.IsNull());
        EXPECT_EQ(command.optionsMask.Raw(), 1);
        EXPECT_EQ(command.optionsOverride.Raw(), 0);
    }

    EXPECT_EQ(translator.TranslateAndExecute(
                  kEndpoint, ParseJson(R"({"Name": "PumpOnWithTimedOff", "OnOffControl": 1, "OnTime": 600, "OffWaitTime": 30})"),
                  mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        OnOff::Commands::OnWithTimedOff::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_EQ(command.onOffControl.Raw(), 1);
        EXPECT_EQ(command.onTime, 600);
        EXPECT_EQ(command.offWaitTime, 30);
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpAddScene", "GroupID": 257, "SceneID": 1,
        "TransitionTime": 0, "SceneName": "Night",
        "ExtensionFieldSetStructs": [{"ClusterID": 6, "AttributeValueList": [{"AttributeID": 0, "ValueUnsigned8": 1}]}]})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        ScenesManagement::Commands::AddScene::DecodableType command;
        ASSERT_EQ(command.Decode(reader, kUndefinedFabricIndex), CHIP_NO_ERROR);
        EXPECT_EQ(command.groupID, 257);
        EXPECT_EQ(command.sceneID, 1);
        EXPECT_EQ(command.transitionTime, 0U);
        EXPECT_TRUE(command.sceneName.data_equal("Night"_span));
        auto fieldSets = command.extensionFieldSetStructs.begin();
        ASSERT_TRUE(fieldSets.Next());
        EXPECT_EQ(fieldSets.GetValue().clusterID, OnOff::Id);
        auto pairs = fieldSets.GetValue().attributeValueList.begin();
        ASSERT_TRUE(pairs.Next());
        EXPECT_EQ(pairs.GetValue().attributeID, 0U);
        ASSERT_TRUE(pairs.GetValue().valueUnsigned8.HasValue());
        EXPECT_EQ(pairs.GetValue().valueUnsigned8.Value(), 1);
        EXPECT_FALSE(pairs.Next());
        EXPECT_EQ(pairs.GetStatus(), CHIP_NO_ERROR);
        EXPECT_FALSE(fieldSets.Next());
        EXPECT_EQ(fieldSets.GetStatus(), CHIP_NO_ERROR);
    }

    // Commands without fields still carry an empty tag 2 structure.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpToggle"})"), mRegistry), CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpMoveToLevel", "Level": "high",
        "TransitionTime": null, "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpMoveToLevel", "Level": -1,
        "TransitionTime": null, "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    // Missing mandatory key, misspelled key, and an optional key left out.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpMoveToLevel", "TransitionTime": null,
        "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpIdentify", "IdentifyTim": 10})"), mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "PumpRecallScene", "GroupID": 1, "SceneID": 2})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "UnknownAction"})"), mRegistry),
              CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, ControlBridgeTranslator)
{
    using namespace chip::app::Clusters;
    static constexpr EndpointId kEndpoint = 3;
    ControlBridgeTranslator translator;
    EXPECT_EQ(translator.GetActionNames().size(), 50U);

    // Positions `reader` on the command fields (tag 2) of the last action, which the bound server decodes.
    auto readFields = [this](TLV::TLVReader & reader) {
        reader.Init(mMockAccessor->mLastData.data(), mMockAccessor->mLastData.size());
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()), CHIP_NO_ERROR);
        TLV::TLVType outerType;
        ASSERT_EQ(reader.EnterContainer(outerType), CHIP_NO_ERROR);
        ASSERT_EQ(reader.Next(TLV::ContextTag(1)), CHIP_NO_ERROR);
        EndpointId endpointId;
        ASSERT_EQ(reader.Get(endpointId), CHIP_NO_ERROR);
        EXPECT_EQ(endpointId, kEndpoint);
        ASSERT_EQ(reader.Next(TLV::kTLVType_Structure, TLV::ContextTag(2)), CHIP_NO_ERROR);
    };

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeMoveToHueAndSaturation", "Hue": 120,
        "Saturation": 254, "TransitionTime": 10, "OptionsMask": 1, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ControlBridgeMoveToHueAndSaturation");
    {
        TLV::TLVReader reader;
        readFields(reader);
        ColorControl::Commands::MoveToHueAndSaturation::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_EQ(command.hue, 120);
        EXPECT_EQ(command.saturation, 254);
        EXPECT_EQ(command.transitionTime, 10);
        EXPECT_EQ(command.optionsMask.Raw(), 1);
        EXPECT_EQ(command.optionsOverride.Raw(), 0);
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeMoveColor", "RateX": -100,
        "RateY": 50, "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        ColorControl::Commands::MoveColor::DecodableType command;
        ASSERT_EQ(command.Decode(reader), CHIP_NO_ERROR);
        EXPECT_EQ(command.rateX, -100);
        EXPECT_EQ(command.rateY, 50);
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeAddScene", "GroupID": 257,
        "SceneID": 1, "TransitionTime": 0, "SceneName": "Evening",
        "ExtensionFieldSetStructs": [{"ClusterID": 768, "AttributeValueList": [{"AttributeID": 3, "ValueUnsigned16": 24939}]}]})"),
                                             mRegistry),
              CHIP_NO_ERROR);
    {
        TLV::TLVReader reader;
        readFields(reader);
        ScenesManagement::Commands::AddScene::DecodableType command;
        ASSERT_EQ(command.Decode(reader, kUndefinedFabricIndex), CHIP_NO_ERROR);
        EXPECT_EQ(command.groupID, 257);
        EXPECT_TRUE(command.sceneName.data_equal("Evening"_span));
        auto fieldSets = command.extensionFieldSetStructs.begin();
        ASSERT_TRUE(fieldSets.Next());
        EXPECT_EQ(fieldSets.GetValue().clusterID, ColorControl::Id);
        auto pairs = fieldSets.GetValue().attributeValueList.begin();
        ASSERT_TRUE(pairs.Next());
        EXPECT_EQ(pairs.GetValue().attributeID, ColorControl::Attributes::CurrentX::Id);
        ASSERT_TRUE(pairs.GetValue().valueUnsigned16.HasValue());
        EXPECT_EQ(pairs.GetValue().valueUnsigned16.Value(), 24939);
        EXPECT_FALSE(pairs.Next());
        EXPECT_EQ(pairs.GetStatus(), CHIP_NO_ERROR);
        EXPECT_FALSE(fieldSets.Next());
        EXPECT_EQ(fieldSets.GetStatus(), CHIP_NO_ERROR);
    }

    // Commands without fields still carry an empty tag 2 structure.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeToggle"})"), mRegistry), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ControlBridgeToggle");
    {
        TLV::TLVReader reader;
        readFields(reader);
    }

    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeMoveToHue", "Hue": "red",
        "Direction": 0, "TransitionTime": 0, "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeMoveToHue", "Hue": -1,
        "Direction": 0, "TransitionTime": 0, "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    // Missing mandatory key, misspelled key, and an optional key left out.
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeMoveToHue", "Direction": 0,
        "TransitionTime": 0, "OptionsMask": 0, "OptionsOverride": 0})"),
                                             mRegistry),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(
        translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "ControlBridgeIdentify", "IdentifyTim": 10})"), mRegistry),
        CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(translator.TranslateAndExecute(
                  kEndpoint, ParseJson(R"({"Name": "ControlBridgeRecallScene", "GroupID": 1, "SceneID": 2})"), mRegistry),
              CHIP_NO_ERROR);
    EXPECT_EQ(translator.TranslateAndExecute(kEndpoint, ParseJson(R"({"Name": "UnknownAction"})"), mRegistry),
              CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, Dispatcher_DispatchJson)
{
    Dispatcher dispatcher(mRegistry);
    EXPECT_EQ(dispatcher.EnsureTranslatorRegistered<OnOffTranslator>(), CHIP_NO_ERROR);
    EXPECT_EQ(dispatcher.EnsureTranslatorRegistered<DoorbellTranslator>(), CHIP_NO_ERROR);

    // Valid action on explicit endpoint
    Json::Value valid = ParseJson(R"({"Name": "SetOnOff", "EndpointId": 1, "OnOff": true})");
    EXPECT_EQ(dispatcher.DispatchJson(valid), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "SetOnOff");

    // Valid action with default endpoint (0)
    Json::Value defEp = ParseJson(R"({"Name": "SetOnOff", "OnOff": false})");
    EXPECT_EQ(dispatcher.DispatchJson(defEp), CHIP_NO_ERROR);

    // Valid DoorbellTranslator action (ShortPress)
    Json::Value doorbellCmd = ParseJson(R"({"Name": "ShortPress", "EndpointId": 1})");
    EXPECT_EQ(dispatcher.DispatchJson(doorbellCmd), CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ShortPress");

    // Invalid JSON structure (not object)
    Json::Value arrayVal(Json::arrayValue);
    EXPECT_EQ(dispatcher.DispatchJson(arrayVal), CHIP_ERROR_INVALID_ARGUMENT);

    // Missing Name
    Json::Value missingName = ParseJson(R"({"OnOff": true})");
    EXPECT_EQ(dispatcher.DispatchJson(missingName), CHIP_ERROR_INVALID_ARGUMENT);

    // Non-string Name
    Json::Value intName = ParseJson(R"({"Name": 123})");
    EXPECT_EQ(dispatcher.DispatchJson(intName), CHIP_ERROR_INVALID_ARGUMENT);

    // Unknown action
    Json::Value unkAction = ParseJson(R"({"Name": "UnknownAction"})");
    EXPECT_EQ(dispatcher.DispatchJson(unkAction), CHIP_ERROR_NOT_FOUND);
}

TEST_F(TestNamedPipeTranslators, TlvMessageBuffer_LifecycleAndSizing)
{
    // Verify default sizing adds envelope overhead
    TlvMessageBuffer buffer0;
    EXPECT_GE(TlvMessageBuffer::kTlvEnvelopeOverhead, 64U);

    // Verify writing and finalize
    TlvMessageBuffer buffer(128);
    TLV::TLVType outerType;
    EXPECT_EQ(buffer.Writer().StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerType), CHIP_NO_ERROR);
    EXPECT_EQ(buffer.Writer().Put(TLV::ContextTag(1), static_cast<uint16_t>(5)), CHIP_NO_ERROR);
    EXPECT_EQ(buffer.Writer().EndContainer(outerType), CHIP_NO_ERROR);

    ByteSpan payload;
    EXPECT_EQ(buffer.Finalize(payload), CHIP_NO_ERROR);
    EXPECT_GT(payload.size(), 0U);
}

TEST_F(TestNamedPipeTranslators, CommandTranslator_DispatchStringAction_LargePayload)
{
    // Large string exceeding previous fixed stack buffers (1024 bytes)
    std::string largeError(1024, 'E');
    EXPECT_EQ(
        CommandTranslator::DispatchStringAction(mRegistry, "ErrorEvent"_span, 1, CharSpan(largeError.data(), largeError.size())),
        CHIP_NO_ERROR);
    EXPECT_EQ(mMockAccessor->mLastAction, "ErrorEvent");
    EXPECT_GT(mMockAccessor->mLastData.size(), 1024U);
}
