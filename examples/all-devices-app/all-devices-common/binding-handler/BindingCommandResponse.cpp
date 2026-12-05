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

#include <binding-handler/BindingCommandResponse.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {

BindingCommandResponse::BindingCommandResponse(const UnicastBindingTarget & target, BindingCommandCallback callback,
                                               ResponseDecoder decoder, bool timedInvoke) :
    mBinding(target.binding),
    mCallback(callback), mDecoder(decoder), mSender(this, &target.exchangeManager, target.session, timedInvoke)
{}

void BindingCommandResponse::Complete(CHIP_ERROR error)
{
    VerifyOrReturn(!mCompleted);
    mCompleted = true;
    if (error != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Binding command failed: %" CHIP_ERROR_FORMAT, error.Format());
    }
    mCallback(mBinding, error);
}

void BindingCommandResponse::OnResponse(CommandSender *, const CommandSender::ResponseData & response)
{
    VerifyOrReturn(!mCompleted);
    CHIP_ERROR error = response.statusIB.ToChipError();
    if (error == CHIP_NO_ERROR)
    {
        error = mDecoder(response.path, response.data);
    }
    Complete(error);
}

void BindingCommandResponse::OnNoResponse(CommandSender *, const CommandSender::NoResponseData &)
{
    Complete(CHIP_END_OF_TLV);
}

void BindingCommandResponse::OnError(const CommandSender *, const CommandSender::ErrorData & error)
{
    Complete(error.error);
}

void BindingCommandResponse::OnDone(CommandSender *)
{
    Complete(CHIP_END_OF_TLV);
    Platform::Delete(this);
}

} // namespace app
} // namespace chip
