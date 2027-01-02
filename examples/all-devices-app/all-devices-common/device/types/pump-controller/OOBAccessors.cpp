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

#include "OOBAccessors.h"
#include <binding-handler/BindingCommand.h>
#include <binding-handler/SimpleBindingCommand.h>
#include <clusters/Groups/Commands.h>
#include <clusters/Identify/Commands.h>
#include <clusters/LevelControl/Commands.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/ScenesManagement/Commands.h>
#include <device/types/pump-controller/PumpController.h>
#include <lib/core/TLV.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/ScopedMemoryBuffer.h>
#include <lib/support/Span.h>
#include <oob-accessors/OOBAccessor.h>

#include <memory>
#include <optional>
#include <utility>

namespace chip::app {

namespace {

using namespace Clusters;

constexpr uint8_t kEndpointIdTag    = 1;
constexpr uint8_t kCommandFieldsTag = 2;

/// Request object for Controller::InvokeCommandRequest and InvokeGroupCommandRequest that writes the
/// already-encoded fields of `CommandType` instead of a generated command struct.
template <typename CommandType>
struct EncodedCommand
{
    using ResponseType = typename CommandType::ResponseType;

    static constexpr CommandId GetCommandId() { return CommandType::GetCommandId(); }
    static constexpr ClusterId GetClusterId() { return CommandType::GetClusterId(); }
    static constexpr bool MustUseTimedInvoke() { return CommandType::MustUseTimedInvoke(); }

    /// One anonymous TLV structure holding the command fields. Empty for a command without fields.
    ByteSpan fields;

    CHIP_ERROR Encode(TLV::TLVWriter & writer, TLV::Tag tag) const
    {
        if (fields.empty())
        {
            TLV::TLVType outerType;
            ReturnErrorOnFailure(writer.StartContainer(tag, TLV::kTLVType_Structure, outerType));
            return writer.EndContainer(outerType);
        }
        TLV::TLVReader reader;
        reader.Init(fields);
        ReturnErrorOnFailure(reader.Next());
        return writer.CopyElement(tag, reader);
    }
};

/// Owns a copy of the encoded command fields: a unicast send waits for the CASE session to the peer,
/// so it can run after the OOB action's TLV buffer is gone.
template <typename CommandType>
class EncodedBindingCommand : public BindingCommand
{
public:
    EncodedBindingCommand(Platform::ScopedMemoryBuffer<uint8_t> && fields, size_t length) :
        mFields(std::move(fields)), mLength(length)
    {}

    ClusterId GetClusterId() const override { return CommandType::GetClusterId(); }
    CommandId GetCommandId() const override { return CommandType::GetCommandId(); }

    CHIP_ERROR Dispatch(const BindingTarget & target) override
    {
        return SimpleBindingCommand<EncodedCommand<CommandType>>(EncodedCommand<CommandType>{ ByteSpan(mFields.Get(), mLength) })
            .Dispatch(target);
    }

private:
    Platform::ScopedMemoryBuffer<uint8_t> mFields;
    size_t mLength;
};

using CommandFactory = Platform::UniquePtr<BindingCommand> (*)(Platform::ScopedMemoryBuffer<uint8_t> && fields, size_t length);

template <typename CommandType>
Platform::UniquePtr<BindingCommand> MakeCommand(Platform::ScopedMemoryBuffer<uint8_t> && fields, size_t length)
{
    return Platform::UniquePtr<BindingCommand>(Platform::New<EncodedBindingCommand<CommandType>>(std::move(fields), length));
}

struct Action
{
    CharSpan name;
    CommandFactory makeCommand;
};

constexpr Action kActions[] = {
    // On/Off
    { "PumpOff"_span, MakeCommand<OnOff::Commands::Off::Type> },
    { "PumpOn"_span, MakeCommand<OnOff::Commands::On::Type> },
    { "PumpToggle"_span, MakeCommand<OnOff::Commands::Toggle::Type> },
    { "PumpOffWithEffect"_span, MakeCommand<OnOff::Commands::OffWithEffect::Type> },
    { "PumpOnWithRecallGlobalScene"_span, MakeCommand<OnOff::Commands::OnWithRecallGlobalScene::Type> },
    { "PumpOnWithTimedOff"_span, MakeCommand<OnOff::Commands::OnWithTimedOff::Type> },
    // Level Control
    { "PumpMoveToLevel"_span, MakeCommand<LevelControl::Commands::MoveToLevel::Type> },
    { "PumpMove"_span, MakeCommand<LevelControl::Commands::Move::Type> },
    { "PumpStep"_span, MakeCommand<LevelControl::Commands::Step::Type> },
    { "PumpStop"_span, MakeCommand<LevelControl::Commands::Stop::Type> },
    { "PumpMoveToLevelWithOnOff"_span, MakeCommand<LevelControl::Commands::MoveToLevelWithOnOff::Type> },
    { "PumpMoveWithOnOff"_span, MakeCommand<LevelControl::Commands::MoveWithOnOff::Type> },
    { "PumpStepWithOnOff"_span, MakeCommand<LevelControl::Commands::StepWithOnOff::Type> },
    { "PumpStopWithOnOff"_span, MakeCommand<LevelControl::Commands::StopWithOnOff::Type> },
    { "PumpMoveToClosestFrequency"_span, MakeCommand<LevelControl::Commands::MoveToClosestFrequency::Type> },
    // Identify
    { "PumpIdentify"_span, MakeCommand<Identify::Commands::Identify::Type> },
    { "PumpTriggerEffect"_span, MakeCommand<Identify::Commands::TriggerEffect::Type> },
    // Groups
    { "PumpAddGroup"_span, MakeCommand<Groups::Commands::AddGroup::Type> },
    { "PumpViewGroup"_span, MakeCommand<Groups::Commands::ViewGroup::Type> },
    { "PumpGetGroupMembership"_span, MakeCommand<Groups::Commands::GetGroupMembership::Type> },
    { "PumpRemoveGroup"_span, MakeCommand<Groups::Commands::RemoveGroup::Type> },
    { "PumpRemoveAllGroups"_span, MakeCommand<Groups::Commands::RemoveAllGroups::Type> },
    { "PumpAddGroupIfIdentifying"_span, MakeCommand<Groups::Commands::AddGroupIfIdentifying::Type> },
    // Scenes Management
    { "PumpAddScene"_span, MakeCommand<ScenesManagement::Commands::AddScene::Type> },
    { "PumpViewScene"_span, MakeCommand<ScenesManagement::Commands::ViewScene::Type> },
    { "PumpRemoveScene"_span, MakeCommand<ScenesManagement::Commands::RemoveScene::Type> },
    { "PumpRemoveAllScenes"_span, MakeCommand<ScenesManagement::Commands::RemoveAllScenes::Type> },
    { "PumpStoreScene"_span, MakeCommand<ScenesManagement::Commands::StoreScene::Type> },
    { "PumpRecallScene"_span, MakeCommand<ScenesManagement::Commands::RecallScene::Type> },
    { "PumpGetSceneMembership"_span, MakeCommand<ScenesManagement::Commands::GetSceneMembership::Type> },
    { "PumpCopyScene"_span, MakeCommand<ScenesManagement::Commands::CopyScene::Type> },
};

const Action * FindAction(CharSpan name)
{
    for (const auto & action : kActions)
    {
        if (action.name.data_equal(name))
        {
            return &action;
        }
    }
    return nullptr;
}

/// Copies the structure at `reader` into `out` as an anonymous-tag element. `capacity` must be at least
/// the size of the element.
CHIP_ERROR CopyFields(TLV::TLVReader & reader, size_t capacity, Platform::ScopedMemoryBuffer<uint8_t> & out, size_t & outLength)
{
    VerifyOrReturnError(reader.GetType() == TLV::kTLVType_Structure, CHIP_ERROR_WRONG_TLV_TYPE);
    VerifyOrReturnError(out.Alloc(capacity), CHIP_ERROR_NO_MEMORY);

    TLV::TLVWriter writer;
    writer.Init(out.Get(), capacity);
    ReturnErrorOnFailure(writer.CopyElement(TLV::AnonymousTag(), reader));
    ReturnErrorOnFailure(writer.Finalize());
    outLength = writer.GetLengthWritten();
    return CHIP_NO_ERROR;
}

class PumpControllerOOBAccessor : public OOBAccessor
{
public:
    PumpControllerOOBAccessor(PumpController & device) : mDevice(device) {}

    std::optional<CHIP_ERROR> HandleAction(CharSpan action, ByteSpan tlvData) override
    {
        const Action * entry = FindAction(action);
        if (entry == nullptr)
        {
            return std::nullopt;
        }

        TLV::TLVReader reader;
        reader.Init(tlvData);
        ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));

        TLV::TLVType outerType;
        ReturnErrorOnFailure(reader.EnterContainer(outerType));

        EndpointId endpointId = kInvalidEndpointId;
        bool hasEndpointId    = false;
        TLV::TLVReader fieldsReader;
        bool hasFields = false;

        CHIP_ERROR err = CHIP_NO_ERROR;
        while ((err = reader.Next()) == CHIP_NO_ERROR)
        {
            TLV::Tag tag = reader.GetTag();
            if (tag == TLV::ContextTag(kEndpointIdTag))
            {
                ReturnErrorOnFailure(reader.Get(endpointId));
                hasEndpointId = true;
            }
            else if (tag == TLV::ContextTag(kCommandFieldsTag))
            {
                fieldsReader.Init(reader);
                hasFields = true;
            }
        }
        VerifyOrReturnError(err == CHIP_END_OF_TLV, err);
        ReturnErrorOnFailure(reader.ExitContainer(outerType));

        VerifyOrReturnError(hasEndpointId, CHIP_ERROR_INVALID_ARGUMENT);
        if (endpointId != mDevice.GetEndpointId())
        {
            return std::nullopt;
        }

        Platform::ScopedMemoryBuffer<uint8_t> fields;
        size_t fieldsLength = 0;
        if (hasFields)
        {
            ReturnErrorOnFailure(CopyFields(fieldsReader, tlvData.size(), fields, fieldsLength));
        }

        Platform::UniquePtr<BindingCommand> command = entry->makeCommand(std::move(fields), fieldsLength);
        VerifyOrReturnError(command != nullptr, CHIP_ERROR_NO_MEMORY);
        return mDevice.Dispatch(std::move(command));
    }

private:
    PumpController & mDevice;
};

} // namespace

void RegisterOOBAccessors(PumpController & device, OOBAccessorRegistry & registry)
{
    LogErrorOnFailure(registry.Register(std::make_unique<PumpControllerOOBAccessor>(device)));
}

} // namespace chip::app
