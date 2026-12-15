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

#include <binding-handler/BindingHandler.h>

#include <lib/support/logging/CHIPLogging.h>

namespace chip {
namespace app {

// Binding::Manager callbacks carry no handler state, so the context carries the group exchange manager
// along with the command.
struct BindingHandler::BindingContext
{
    BindingContext(Clusters::Binding::Manager & manager, Messaging::ExchangeManager & exchangeManager,
                   Platform::UniquePtr<BindingCommand> && bindingCommand, BindingCommandOptions commandOptions) :
        bindingManager(manager), groupExchangeManager(exchangeManager), command(std::move(bindingCommand)),
        options(std::move(commandOptions))
    {}

    Clusters::Binding::Manager & bindingManager;
    Messaging::ExchangeManager & groupExchangeManager;
    Platform::UniquePtr<BindingCommand> command;
    BindingCommandOptions options;
};

CHIP_ERROR BindingHandler::Init(Clusters::Binding::Manager & bindingManager, const Clusters::Binding::ManagerInitParams & params,
                                Messaging::ExchangeManager & exchangeManager)
{
    VerifyOrReturnError(!IsInitialized() && !mIsShutDown, CHIP_ERROR_INCORRECT_STATE,
                        ChipLogError(AppServer, "BindingHandler: Already initialized or shut down"));

    ReturnErrorOnFailure(bindingManager.Init(params));
    bindingManager.RegisterBoundDeviceChangedHandler(HandleBoundDeviceChanged);
    bindingManager.RegisterBoundDeviceContextReleaseHandler(ReleaseContext);
    bindingManager.RegisterBoundDeviceCommandChangedHandler(HandleBoundDeviceCommand);
    bindingManager.RegisterBoundDeviceCommandCompletionHandler(HandleBoundDeviceCommandCompleted);

    mBindingManager  = &bindingManager;
    mExchangeManager = &exchangeManager;
    return CHIP_NO_ERROR;
}

void BindingHandler::Shutdown()
{
    mBindingManager  = nullptr;
    mExchangeManager = nullptr;
    mIsShutDown      = true;
}

CHIP_ERROR BindingHandler::Dispatch(EndpointId localEndpointId, Platform::UniquePtr<BindingCommand> command,
                                    BindingCommandOptions options)
{
    VerifyOrReturnError(command != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(IsInitialized(), CHIP_ERROR_INCORRECT_STATE,
                        ChipLogError(AppServer, "BindingHandler: Dispatch called before Init"));

    ClusterId clusterId = command->GetClusterId();

    // On allocation failure the constructor does not run, so `command` still owns the command and frees it.
    auto * context = Platform::New<BindingContext>(*mBindingManager, *mExchangeManager, std::move(command), std::move(options));
    VerifyOrReturnError(context != nullptr, CHIP_ERROR_NO_MEMORY);

    // On success the Binding::Manager owns the context and calls ReleaseContext once it no longer needs it.
    // On failure the context was not taken and must be released here.
    CHIP_ERROR err = mBindingManager->DispatchBoundClusterCommand(localEndpointId, clusterId, context);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "NotifyBoundClusterChanged failed: %" CHIP_ERROR_FORMAT, err.Format());
        ReleaseContext(context);
    }
    return err;
}

CHIP_ERROR BindingHandler::HandleBoundDeviceCommand(uint8_t bindingEntryId, const Clusters::Binding::TableEntry & binding,
                                                    OperationalDeviceProxy * peer_device, void * context)
{
    VerifyOrReturnError(context != nullptr, CHIP_ERROR_INCORRECT_STATE);
    auto & bindingContext = *static_cast<BindingContext *>(context);

    switch (binding.type)
    {
    case Clusters::Binding::MATTER_UNICAST_BINDING: {
        VerifyOrReturnError(peer_device != nullptr && peer_device->ConnectionReady() &&
                                peer_device->GetExchangeManager() != nullptr,
                            CHIP_ERROR_INCORRECT_STATE);
        auto session = peer_device->GetSecureSession();
        VerifyOrReturnError(session.HasValue(), CHIP_ERROR_INCORRECT_STATE);

        return bindingContext.command->Dispatch(
            UnicastBindingTarget{
                .exchangeManager = *peer_device->GetExchangeManager(),
                .session         = session.Value(),
                .endpoint        = binding.remote,
            },
            bindingContext.options, bindingEntryId, HandleInvokeCompleted, context);
    }
    case Clusters::Binding::MATTER_MULTICAST_BINDING:
        return bindingContext.command->Dispatch(
            GroupBindingTarget{
                .exchangeManager = bindingContext.groupExchangeManager,
                .fabricIndex     = binding.fabricIndex,
                .groupId         = binding.groupId,
            },
            bindingContext.options, bindingEntryId, nullptr, nullptr);
    default:
        return CHIP_ERROR_INVALID_ARGUMENT;
    }
}

void BindingHandler::HandleBoundDeviceCommandCompleted(uint8_t bindingEntryId, const Clusters::Binding::TableEntry & binding,
                                                       const Clusters::Binding::CommandResult & result, bool cancelSender,
                                                       void * context)
{
    VerifyOrReturn(context != nullptr);
    auto & bindingContext = *static_cast<BindingContext *>(context);
    if (cancelSender)
    {
        bindingContext.command->Cancel(bindingEntryId);
    }

    if (bindingContext.options.completionHandler != nullptr)
    {
        bindingContext.options.completionHandler(binding, result, bindingContext.options.context);
    }
    else if (result.error != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "Binding command failed for entry %u: %" CHIP_ERROR_FORMAT, bindingEntryId, result.error.Format());
    }
}

void BindingHandler::HandleInvokeCompleted(uint8_t bindingEntryId, const Clusters::Binding::CommandResult & result, void * context)
{
    VerifyOrReturn(context != nullptr);
    auto & bindingContext = *static_cast<BindingContext *>(context);
    CHIP_ERROR err        = bindingContext.bindingManager.CompleteBoundClusterCommand(bindingEntryId, context, result);
    if (err != CHIP_NO_ERROR && err != CHIP_ERROR_NOT_FOUND)
    {
        ChipLogError(AppServer, "Failed to complete binding command for entry %u: %" CHIP_ERROR_FORMAT, bindingEntryId,
                     err.Format());
    }
}

void BindingHandler::HandleBoundDeviceChanged(const Clusters::Binding::TableEntry & binding, OperationalDeviceProxy * peer_device,
                                              void * context)
{
    VerifyOrReturn(context != nullptr, ChipLogDetail(AppServer, "BindingHandler: Null binding context, skipping dispatch"));
    auto & bindingContext = *static_cast<BindingContext *>(context);

    switch (binding.type)
    {
    case Clusters::Binding::MATTER_UNICAST_BINDING: {
        VerifyOrReturn(peer_device != nullptr && peer_device->ConnectionReady() && peer_device->GetExchangeManager() != nullptr,
                       ChipLogError(AppServer, "BindingHandler: Peer device connection not ready"));
        auto session = peer_device->GetSecureSession();
        VerifyOrReturn(session.HasValue(), ChipLogError(AppServer, "BindingHandler: Peer device has no secure session"));

        LogErrorOnFailure(bindingContext.command->Dispatch(UnicastBindingTarget{
            .exchangeManager = *peer_device->GetExchangeManager(),
            .session         = session.Value(),
            .endpoint        = binding.remote,
        }));
        break;
    }
    case Clusters::Binding::MATTER_MULTICAST_BINDING:
        LogErrorOnFailure(bindingContext.command->Dispatch(GroupBindingTarget{
            .exchangeManager = bindingContext.groupExchangeManager,
            .fabricIndex     = binding.fabricIndex,
            .groupId         = binding.groupId,
        }));
        break;
    default:
        ChipLogError(AppServer, "BindingHandler: Unsupported binding type %u", static_cast<unsigned>(binding.type));
        break;
    }
}

void BindingHandler::ReleaseContext(void * context)
{
    VerifyOrReturn(context != nullptr);
    Platform::Delete(static_cast<BindingContext *>(context));
}

} // namespace app
} // namespace chip
