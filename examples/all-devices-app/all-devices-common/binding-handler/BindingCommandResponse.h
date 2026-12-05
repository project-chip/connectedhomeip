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

#include <app/CommandSender.h>
#include <app/data-model/Decode.h>
#include <app/data-model/NullObject.h>
#include <binding-handler/BindingCommand.h>
#include <lib/support/CodeUtils.h>

#include <type_traits>

namespace chip {
namespace app {

/** Owns one unicast Invoke and its completion state after the originating command is released.
 * Before a successful SendCommandRequest, the caller owns this object and reports immediate errors through Complete.
 * After a successful send, OnDone destroys this object and its embedded CommandSender.
 */
class BindingCommandResponse final : public CommandSender::ExtendableCallback
{
public:
    using ResponseDecoder = CHIP_ERROR (*)(const ConcreteCommandPath &, TLV::TLVReader *);

    BindingCommandResponse(const UnicastBindingTarget & target, BindingCommandCallback callback, ResponseDecoder decoder,
                           bool timedInvoke);

    CommandSender & GetCommandSender() { return mSender; }
    void Complete(CHIP_ERROR error);

    template <typename ResponseType>
    static CHIP_ERROR DecodeResponse(const ConcreteCommandPath & path, TLV::TLVReader * reader)
    {
        if constexpr (std::is_same_v<ResponseType, DataModel::NullObjectType>)
        {
            return reader == nullptr ? CHIP_NO_ERROR : CHIP_ERROR_SCHEMA_MISMATCH;
        }
        else
        {
            VerifyOrReturnError(reader != nullptr && path.mClusterId == ResponseType::GetClusterId() &&
                                    path.mCommandId == ResponseType::GetCommandId(),
                                CHIP_ERROR_SCHEMA_MISMATCH);
            ResponseType response;
            return DataModel::Decode(*reader, response);
        }
    }

private:
    void OnResponse(CommandSender * sender, const CommandSender::ResponseData & response) override;
    void OnNoResponse(CommandSender * sender, const CommandSender::NoResponseData & response) override;
    void OnError(const CommandSender * sender, const CommandSender::ErrorData & error) override;
    void OnDone(CommandSender * sender) override;

    Clusters::Binding::TableEntry mBinding;
    BindingCommandCallback mCallback;
    ResponseDecoder mDecoder;
    bool mCompleted = false;
    CommandSender mSender;
};

} // namespace app
} // namespace chip
