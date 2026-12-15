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

#pragma once

#include <app/CommandPathParams.h>
#include <app/CommandSender.h>
#include <app/data-model/Decode.h>
#include <app/data-model/NullObject.h>
#include <binding-handler/BindingCommand.h>
#include <controller/InvokeInteraction.h>
#include <lib/core/CHIPError.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

#include <cstdint>
#include <type_traits>
#include <utility>
#include <variant>

namespace chip {
namespace app {

/**
 * Reusable BindingCommand for standard ZAP-generated cluster commands.
 *
 * Sends unicast targets an InvokeCommandRequest and group targets an InvokeGroupCommandRequest, and
 * logs the result.
 *
 * Commands that require a timed invoke (CommandType::MustUseTimedInvoke()) are sent to unicast targets
 * with a kTimedInvokeTimeoutMs timeout. Group targets are skipped for these commands because group
 * invokes cannot be timed.
 *
 * @tparam CommandType Standard cluster command struct, e.g.:
 *         - Clusters::Chime::Commands::PlayChimeSound::Type
 *         - Clusters::OnOff::Commands::Toggle::Type
 *         - Clusters::LevelControl::Commands::MoveToLevel::Type
 */
template <typename CommandType>
class SimpleBindingCommand : public BindingCommand
{
public:
    static constexpr uint16_t kTimedInvokeTimeoutMs = 10000;

    explicit SimpleBindingCommand(const CommandType & command) : mCommand(command) {}
    explicit SimpleBindingCommand(CommandType && command) : mCommand(std::move(command)) {}
    ~SimpleBindingCommand() override
    {
        for (uint8_t i = 0; i < Clusters::Binding::Table::kMaxBindingEntries; ++i)
        {
            Cancel(i);
        }
    }

    ClusterId GetClusterId() const override { return CommandType::GetClusterId(); }

    CHIP_ERROR Dispatch(const BindingTarget & target, const BindingCommandOptions & options, uint8_t bindingEntryId,
                        BindingCommandInvokeCompletionHandler completionHandler, void * completionContext) override
    {
        if (const auto * unicast = std::get_if<UnicastBindingTarget>(&target))
        {
            auto * response =
                Platform::New<InvokeResponse>(*this, bindingEntryId, completionHandler, completionContext, unicast->exchangeManager,
                                              unicast->session, CommandType::MustUseTimedInvoke());
            VerifyOrReturnError(response != nullptr, CHIP_ERROR_NO_MEMORY);
            CHIP_ERROR err = RegisterResponse(bindingEntryId, response);
            if (err != CHIP_NO_ERROR)
            {
                Platform::Delete(response);
                return err;
            }

            err = response->Start(unicast->session, unicast->endpoint, mCommand, options.invokeResponseTimeout);
            if (err != CHIP_NO_ERROR)
            {
                response->Cancel();
                return err;
            }
            return CHIP_NO_ERROR;
        }
        else if (const auto * group = std::get_if<GroupBindingTarget>(&target))
        {
            if constexpr (CommandType::MustUseTimedInvoke())
            {
                ChipLogError(AppServer, "Timed binding command (0x%" PRIx32 ", 0x%" PRIx32 ") cannot be sent to group %u; skipped",
                             CommandType::GetClusterId(), CommandType::GetCommandId(), group->groupId);
                return CHIP_ERROR_INVALID_ARGUMENT;
            }
            else
            {
                CHIP_ERROR err =
                    Controller::InvokeGroupCommandRequest(&group->exchangeManager, group->fabricIndex, group->groupId, mCommand);
                if (err != CHIP_NO_ERROR)
                {
                    ChipLogError(AppServer, "Failed to invoke binding group command: %" CHIP_ERROR_FORMAT, err.Format());
                }
                else
                {
                    ChipLogProgress(AppServer, "Binding group command sent to group %u", group->groupId);
                }
                return err;
            }
        }
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    CHIP_ERROR Dispatch(const BindingTarget & target) { return Dispatch(target, BindingCommandOptions{}, 0, nullptr, nullptr); }

    void Cancel(uint8_t bindingEntryId) override
    {
        if (bindingEntryId < Clusters::Binding::Table::kMaxBindingEntries && mResponses[bindingEntryId] != nullptr)
        {
            mResponses[bindingEntryId]->Cancel();
        }
    }

private:
    class InvokeResponse final : public app::CommandSender::ExtendableCallback
    {
    public:
        InvokeResponse(SimpleBindingCommand & owner, uint8_t bindingEntryId,
                       BindingCommandInvokeCompletionHandler completionHandler, void * completionContext,
                       Messaging::ExchangeManager & exchangeManager, const SessionHandle & session, bool timedInvoke) :
            mOwner(&owner), mBindingEntryId(bindingEntryId), mCompletionHandler(completionHandler),
            mCompletionContext(completionContext),
            mCommandSender(this, &exchangeManager, session, timedInvoke, false /* suppressResponse */)
        {}

        CHIP_ERROR Start(const SessionHandle & session, EndpointId endpoint, const CommandType & command,
                         System::Clock::Timeout responseTimeout)
        {
            const CommandPathParams commandPath = { endpoint, 0, CommandType::GetClusterId(), CommandType::GetCommandId(),
                                                    CommandPathFlags::kEndpointIdValid };
            if constexpr (CommandType::MustUseTimedInvoke())
            {
                ReturnErrorOnFailure(mCommandSender.AddRequestData(commandPath, command, MakeOptional(kTimedInvokeTimeoutMs)));
            }
            else
            {
                ReturnErrorOnFailure(mCommandSender.AddRequestData(commandPath, command));
            }
            return mCommandSender.SendCommandRequest(session, MakeOptional(responseTimeout));
        }

        void Cancel()
        {
            DetachFromOwner();
            mCompletionHandler = nullptr;
            mCompletionContext = nullptr;
            Platform::Delete(this);
        }

        void OnResponse(app::CommandSender *, const app::CommandSender::ResponseData & response) override
        {
            Clusters::Binding::CommandResult result;
            result.status = response.statusIB;
            if (!response.statusIB.IsSuccess())
            {
                result.error = response.statusIB.ToChipError();
                Complete(result);
                return;
            }

            using ResponseType = typename CommandType::ResponseType;
            if constexpr (std::is_same_v<ResponseType, DataModel::NullObjectType>)
            {
                if (response.data != nullptr)
                {
                    result.error = CHIP_ERROR_SCHEMA_MISMATCH;
                }
            }
            else if (response.data == nullptr)
            {
                result.error = CHIP_ERROR_SCHEMA_MISMATCH;
            }
            else
            {
                ResponseType decodedResponse{};
                result.error = DataModel::Decode(*response.data, decodedResponse);
            }
            Complete(result);
        }

        void OnNoResponse(app::CommandSender *, const app::CommandSender::NoResponseData &) override
        {
            Complete(Clusters::Binding::CommandResult{ CHIP_END_OF_TLV });
        }

        void OnError(const app::CommandSender *, const app::CommandSender::ErrorData & error) override
        {
            Complete(Clusters::Binding::CommandResult{ error.error });
        }

        void OnDone(app::CommandSender *) override
        {
            if (!mCompleted)
            {
                Complete(Clusters::Binding::CommandResult{ CHIP_END_OF_TLV });
            }
            Platform::Delete(this);
        }

    private:
        void DetachFromOwner()
        {
            if (mOwner != nullptr)
            {
                mOwner->ForgetResponse(mBindingEntryId, this);
                mOwner = nullptr;
            }
        }

        void Complete(const Clusters::Binding::CommandResult & result)
        {
            if (mCompleted)
            {
                return;
            }
            mCompleted = true;
            DetachFromOwner();
            auto completionHandler   = mCompletionHandler;
            void * completionContext = mCompletionContext;
            mCompletionHandler       = nullptr;
            mCompletionContext       = nullptr;
            if (completionHandler != nullptr)
            {
                completionHandler(mBindingEntryId, result, completionContext);
            }
        }

        SimpleBindingCommand * mOwner;
        uint8_t mBindingEntryId;
        BindingCommandInvokeCompletionHandler mCompletionHandler;
        void * mCompletionContext;
        app::CommandSender mCommandSender;
        bool mCompleted = false;
    };

    CHIP_ERROR RegisterResponse(uint8_t bindingEntryId, InvokeResponse * response)
    {
        VerifyOrReturnError(bindingEntryId < Clusters::Binding::Table::kMaxBindingEntries, CHIP_ERROR_INVALID_ARGUMENT);
        VerifyOrReturnError(mResponses[bindingEntryId] == nullptr, CHIP_ERROR_BUSY);
        mResponses[bindingEntryId] = response;
        return CHIP_NO_ERROR;
    }

    void ForgetResponse(uint8_t bindingEntryId, InvokeResponse * response)
    {
        if (bindingEntryId < Clusters::Binding::Table::kMaxBindingEntries && mResponses[bindingEntryId] == response)
        {
            mResponses[bindingEntryId] = nullptr;
        }
    }

    CommandType mCommand;
    InvokeResponse * mResponses[Clusters::Binding::Table::kMaxBindingEntries]{};
};

} // namespace app
} // namespace chip
