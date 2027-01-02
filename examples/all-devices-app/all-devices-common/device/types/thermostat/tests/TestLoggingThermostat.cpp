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

#include <device/types/thermostat/impl/LoggingThermostat.h>
#include <pw_unit_test/framework.h>

#include <credentials/FabricTable.h>
#include <credentials/GroupDataProviderImpl.h>
#include <lib/support/TimerDelegateMock.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <vector>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::Thermostat;

namespace {

using PresetHandle = std::vector<uint8_t>;

class TestLoggingThermostat : public ::testing::Test
{
protected:
    void AppendPreset(const PresetStructWithOwnedMembers & preset) { ASSERT_SUCCESS(mPresets.AppendToPendingPresetList(preset)); }

    // Replaces the presets with the two built-in presets, plus a new preset if requested.
    void WritePresets(bool addUserPreset)
    {
        mPresets.ClearPendingPresetList();
        for (size_t index = 0; index < 2; index++)
        {
            PresetStructWithOwnedMembers builtIn;
            ASSERT_SUCCESS(mPresets.GetPresetAtIndex(index, builtIn));
            AppendPreset(builtIn);
        }
        if (addUserPreset)
        {
            PresetStructWithOwnedMembers preset;
            preset.SetPresetScenario(PresetScenarioEnum::kUserDefined);
            AppendPreset(preset);
        }
    }

    PresetHandle GetHandle(size_t index)
    {
        PresetStructWithOwnedMembers preset;
        EXPECT_SUCCESS(mPresets.GetPresetAtIndex(index, preset));
        const auto handle = preset.GetPresetHandle();
        if (handle.IsNull())
        {
            ADD_FAILURE();
            return {};
        }
        return PresetHandle(handle.Value().begin(), handle.Value().end());
    }

    FabricTable mFabricTable;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    TimerDelegateMock mTimerDelegate;
    LoggingThermostat mThermostat{ LoggingThermostat::Context{
        .fabricTable = mFabricTable, .groupDataProvider = mGroupDataProvider, .timerDelegate = mTimerDelegate } };
    ThermostatPresets::Delegate & mPresets = mThermostat;
};

TEST_F(TestLoggingThermostat, PresetHandlesAreUniqueAndNotReused)
{
    WritePresets(true);
    ASSERT_SUCCESS(mPresets.CommitPendingPresets());
    const PresetHandle deletedHandle = GetHandle(2);
    EXPECT_NE(GetHandle(0), GetHandle(1));
    EXPECT_NE(deletedHandle, GetHandle(0));
    EXPECT_NE(deletedHandle, GetHandle(1));

    WritePresets(false);
    ASSERT_SUCCESS(mPresets.CommitPendingPresets());
    PresetStructWithOwnedMembers preset;
    ASSERT_EQ(mPresets.GetPresetAtIndex(2, preset), CHIP_ERROR_PROVIDER_LIST_EXHAUSTED);

    WritePresets(true);
    ASSERT_SUCCESS(mPresets.CommitPendingPresets());
    EXPECT_NE(GetHandle(2), deletedHandle);
    EXPECT_NE(GetHandle(2), GetHandle(0));
    EXPECT_NE(GetHandle(2), GetHandle(1));
}

TEST_F(TestLoggingThermostat, ActivePresetHandleRoundTrip)
{
    WritePresets(true);
    ASSERT_SUCCESS(mPresets.CommitPendingPresets());

    for (size_t index = 0; index < 3; index++)
    {
        const PresetHandle expected = GetHandle(index);
        ASSERT_SUCCESS(mPresets.SetActivePresetHandle(DataModel::MakeNullable(ByteSpan(expected.data(), expected.size()))));

        uint8_t buffer[kPresetHandleSize];
        auto active = DataModel::MakeNullable(MutableByteSpan(buffer));
        ASSERT_SUCCESS(mPresets.GetActivePresetHandle(active));
        ASSERT_FALSE(active.IsNull());
        EXPECT_TRUE(active.Value().data_equal(ByteSpan(expected.data(), expected.size())));
    }

    ASSERT_SUCCESS(mPresets.SetActivePresetHandle(DataModel::NullNullable));
    uint8_t buffer[kPresetHandleSize];
    auto active = DataModel::MakeNullable(MutableByteSpan(buffer));
    ASSERT_SUCCESS(mPresets.GetActivePresetHandle(active));
    EXPECT_TRUE(active.IsNull());
}

} // namespace
