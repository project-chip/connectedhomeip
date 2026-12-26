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

#include <app/CommandSender.h>
#include <lib/support/IntrusiveList.h>
#include <lib/support/logging/CHIPLogging.h>

#include <optional>

namespace chip {
namespace app {
namespace {

// Command values that each unicast target needs, read once before the binding table is iterated.
struct UnicastRequestParams
{
    ClusterId clusterId;
    CommandId commandId;
    BindingResponseDecoder responseDecoder;
    bool timedInvoke;
    System::Clock::Timeout responseTimeout;
};

} // namespace

/**
 * Marks a stack frame that runs code which may cancel or move the handle (command hooks and delegate
 * callbacks). The handle keeps a chain of active scopes: Cancel marks them cancelled and a move points them
 * at the new handle, so the frame can tell whether it may still use the handle after the call returns.
 */
class BindingDispatchHandle::CallbackScope
{
public:
    explicit CallbackScope(BindingDispatchHandle & handle) : mHandle(&handle), mPrevious(handle.mCallbackScopes)
    {
        handle.mCallbackScopes = this;
    }

    ~CallbackScope()
    {
        if (mHandle != nullptr)
        {
            VerifyOrDie(mHandle->mCallbackScopes == this);
            mHandle->mCallbackScopes = mPrevious;
        }
    }

    bool WasCancelled() const { return mWasCancelled; }
    BindingDispatchHandle & GetHandle() const
    {
        VerifyOrDie(mHandle != nullptr);
        return *mHandle;
    }
    CallbackScope * GetPrevious() const { return mPrevious; }
    void SetHandle(BindingDispatchHandle & handle) { mHandle = &handle; }
    void MarkCancelled()
    {
        mWasCancelled = true;
        mHandle       = nullptr;
    }

private:
    BindingDispatchHandle * mHandle;
    CallbackScope * mPrevious;
    bool mWasCancelled = false;
};

/**
 * One tracked unicast target: encodes the Invoke before any target is sent, requests a CASE session for the
 * binding, sends the Invoke and reports one result to the owning handle. Deletes itself when it finishes,
 * or when it is cancelled and the CommandSender has no request in flight.
 */
class BindingDispatchHandle::TargetOp : public IntrusiveListNodeBase<>,
                                        public Clusters::Binding::SessionRequest::Delegate,
                                        public CommandSender::ExtendableCallback
{
public:
    TargetOp(BindingDispatchHandle & handle, const Clusters::Binding::TableEntry & binding, uint8_t bindingEntryId,
             Messaging::ExchangeManager & exchangeManager, const UnicastRequestParams & params) :
        mOwner(&handle),
        mBinding(binding), mBindingEntryId(bindingEntryId), mSessionRequest(*this),
        mCommandSender(this, &exchangeManager, OptionalSessionHandleRef{}, params.timedInvoke), mCommandClusterId(params.clusterId),
        mCommandId(params.commandId), mResponseDecoder(params.responseDecoder), mResponseTimeout(params.responseTimeout)
    {}

    ~TargetOp() override { mSessionRequest.Cancel(); }

    void SetOwner(BindingDispatchHandle & owner) { mOwner = &owner; }
    bool IsRequestEncoded() const { return mPhase != Phase::kPendingEncode; }
    bool IsConnectionStarted() const { return mPhase == Phase::kConnecting; }

    CHIP_ERROR AddRequestData(const BindingCommand & command)
    {
        mPhase = Phase::kEncoded;
        ReturnErrorOnFailure(command.AddUnicastRequestData(mCommandSender, mBinding.remote));
        return mCommandSender.FinalizeCommandRequest();
    }

    CHIP_ERROR Connect(Clusters::Binding::Manager & manager)
    {
        mPhase              = Phase::kConnecting;
        auto & bindingTable = manager.GetBindingTable();
        for (auto iter = bindingTable.begin(); iter != bindingTable.end(); ++iter)
        {
            if (iter.GetIndex() == mBindingEntryId)
            {
                VerifyOrReturnError(*iter == mBinding, CHIP_ERROR_NOT_FOUND);
                return manager.ConnectBinding(mBindingEntryId, mSessionRequest);
            }
        }
        return CHIP_ERROR_NOT_FOUND;
    }

    void Cancel()
    {
        mOwner = nullptr;
        mSessionRequest.Cancel();
        if (!mCommandSender.Cancel())
        {
            Platform::Delete(this);
        }
    }

    void Fail(CHIP_ERROR error) { Finish(BindingTargetResult(error)); }

    void OnSessionReady(const Clusters::Binding::TableEntry & binding, Messaging::ExchangeManager &,
                        const SessionHandle & sessionHandle) override
    {
        mBinding         = binding;
        CHIP_ERROR error = mCommandSender.SendCommandRequest(sessionHandle, MakeOptional(mResponseTimeout));
        if (error != CHIP_NO_ERROR)
        {
            Finish(BindingTargetResult(error));
        }
    }

    void OnSessionFailure(const Clusters::Binding::TableEntry & binding, CHIP_ERROR error) override
    {
        mBinding = binding;
        Finish(BindingTargetResult(error));
    }

    void OnResponse(CommandSender *, const CommandSender::ResponseData & response) override
    {
        if (mResult.has_value())
        {
            mResult = BindingTargetResult(CHIP_ERROR_INVALID_TLV_ELEMENT);
            return;
        }

        const BindingTargetResult result = DecodeResponse(response);
        if (mOwner != nullptr)
        {
            mResult = result;
        }
    }

    void OnNoResponse(CommandSender *, const CommandSender::NoResponseData &) override
    {
        mResult = BindingTargetResult(CHIP_ERROR_TIMEOUT);
    }

    void OnError(const CommandSender *, const CommandSender::ErrorData & error) override
    {
        if (error.error.IsIMStatus())
        {
            mResult = BindingTargetResult(StatusIB(error.error));
        }
        else
        {
            mResult = BindingTargetResult(error.error);
        }
    }

    void OnDone(CommandSender *) override { Finish(mResult.value_or(BindingTargetResult(CHIP_ERROR_TIMEOUT))); }

private:
    enum class Phase : uint8_t
    {
        kPendingEncode,
        kEncoded,
        kConnecting,
    };

    // The response decoder may cancel the handle; OnResponse checks mOwner after this returns.
    BindingTargetResult DecodeResponse(const CommandSender::ResponseData & response)
    {
        VerifyOrReturnValue(response.path.mEndpointId == mBinding.remote && response.path.mClusterId == mCommandClusterId,
                            BindingTargetResult(CHIP_ERROR_SCHEMA_MISMATCH));
        VerifyOrReturnValue(response.data != nullptr || response.path.mCommandId == mCommandId,
                            BindingTargetResult(CHIP_ERROR_SCHEMA_MISMATCH));

        CHIP_ERROR error = mResponseDecoder(response.path, response.statusIB, response.data);
        VerifyOrReturnValue(error == CHIP_NO_ERROR, BindingTargetResult(error));
        return BindingTargetResult(response.statusIB);
    }

    // Takes the result by value because it deletes this object before reporting the result.
    void Finish(BindingTargetResult result)
    {
        BindingDispatchHandle * owner = mOwner;
        if (owner == nullptr)
        {
            Platform::Delete(this);
            return;
        }

        const Clusters::Binding::TableEntry binding              = mBinding;
        const BindingDispatchHandle::TargetCompletion completion = owner->DetachTarget(this);
        mOwner                                                   = nullptr;
        Platform::Delete(this);
        owner->NotifyTargetCompletion(completion, binding, result);
    }

    BindingDispatchHandle * mOwner;
    Clusters::Binding::TableEntry mBinding;
    uint8_t mBindingEntryId;
    Clusters::Binding::SessionRequest mSessionRequest;
    CommandSender mCommandSender;
    ClusterId mCommandClusterId;
    CommandId mCommandId;
    BindingResponseDecoder mResponseDecoder;
    System::Clock::Timeout mResponseTimeout;
    Phase mPhase = Phase::kPendingEncode;
    std::optional<BindingTargetResult> mResult;
};

class BindingDispatchHandle::GroupOp : public IntrusiveListNodeBase<>
{
public:
    GroupOp(const Clusters::Binding::TableEntry & binding, uint8_t bindingEntryId) :
        mBinding(binding), mBindingEntryId(bindingEntryId)
    {}

    const Clusters::Binding::TableEntry & GetBinding() const { return mBinding; }
    uint8_t GetBindingEntryId() const { return mBindingEntryId; }

private:
    Clusters::Binding::TableEntry mBinding;
    uint8_t mBindingEntryId;
};

BindingDispatchHandle::~BindingDispatchHandle()
{
    Cancel();
}

BindingDispatchHandle::BindingDispatchHandle(BindingDispatchHandle && other) noexcept
{
    MoveFrom(other);
}

BindingDispatchHandle & BindingDispatchHandle::operator=(BindingDispatchHandle && other) noexcept
{
    if (this != &other)
    {
        Cancel();
        MoveFrom(other);
    }
    return *this;
}

void BindingDispatchHandle::CancelCallbackScopes()
{
    CallbackScope * scope = mCallbackScopes;
    mCallbackScopes       = nullptr;
    while (scope != nullptr)
    {
        CallbackScope * previous = scope->GetPrevious();
        scope->MarkCancelled();
        scope = previous;
    }
}

void BindingDispatchHandle::Cancel()
{
    CancelCallbackScopes();
    mDelegate     = nullptr;
    mPendingCount = 0;
    while (!mActiveOps.Empty())
    {
        TargetOp * operation = static_cast<TargetOp *>(&*mActiveOps.begin());
        mActiveOps.Remove(operation);
        operation->Cancel();
    }
    while (!mGroupOps.Empty())
    {
        GroupOp * operation = static_cast<GroupOp *>(&*mGroupOps.begin());
        mGroupOps.Remove(operation);
        Platform::Delete(operation);
    }
}

void BindingDispatchHandle::Begin(BindingDispatchDelegate & delegate, size_t pendingCount)
{
    mDelegate     = &delegate;
    mPendingCount = pendingCount;
}

void BindingDispatchHandle::MoveFrom(BindingDispatchHandle & other)
{
    mDelegate             = other.mDelegate;
    mPendingCount         = other.mPendingCount;
    mActiveOps            = std::move(other.mActiveOps);
    mGroupOps             = std::move(other.mGroupOps);
    mCallbackScopes       = other.mCallbackScopes;
    other.mDelegate       = nullptr;
    other.mPendingCount   = 0;
    other.mCallbackScopes = nullptr;
    for (CallbackScope * scope = mCallbackScopes; scope != nullptr; scope = scope->GetPrevious())
    {
        scope->SetHandle(*this);
    }
    for (IntrusiveListNodeBase<> & node : mActiveOps)
    {
        static_cast<TargetOp &>(node).SetOwner(*this);
    }
}

BindingDispatchHandle::TargetCompletion BindingDispatchHandle::DetachTarget(TargetOp * operation)
{
    VerifyOrDie(mDelegate != nullptr && mPendingCount > 0);
    if (operation != nullptr)
    {
        VerifyOrDie(mActiveOps.Contains(operation));
        mActiveOps.Remove(operation);
    }
    --mPendingCount;

    TargetCompletion completion{ mDelegate, mPendingCount == 0 };
    if (completion.allComplete)
    {
        mDelegate = nullptr;
    }
    return completion;
}

void BindingDispatchHandle::NotifyTargetCompletion(const TargetCompletion & completion,
                                                   const Clusters::Binding::TableEntry & binding,
                                                   const BindingTargetResult & result)
{
    CallbackScope callbackScope(*this);
    completion.delegate->OnTargetResult(binding, result);
    if (completion.allComplete && !callbackScope.WasCancelled())
    {
        completion.delegate->OnAllComplete();
    }
}

void BindingDispatchHandle::CompleteSynchronousTarget(const Clusters::Binding::TableEntry & binding,
                                                      const BindingTargetResult & result)
{
    NotifyTargetCompletion(DetachTarget(nullptr), binding, result);
}

void BindingDispatchHandle::CompleteEmptyDispatch()
{
    VerifyOrDie(mDelegate != nullptr && mPendingCount == 0);
    BindingDispatchDelegate * delegate = mDelegate;
    mDelegate                          = nullptr;

    CallbackScope callbackScope(*this);
    delegate->OnAllComplete();
}

// Binding::Manager callbacks carry no handler state, so the context carries the group exchange manager
// along with the command.
struct BindingHandler::BindingContext
{
    BindingContext(Messaging::ExchangeManager & exchangeManager, Platform::UniquePtr<BindingCommand> && bindingCommand) :
        groupExchangeManager(exchangeManager), command(std::move(bindingCommand))
    {}

    Messaging::ExchangeManager & groupExchangeManager;
    Platform::UniquePtr<BindingCommand> command;
};

CHIP_ERROR BindingHandler::Init(Clusters::Binding::Manager & bindingManager, const Clusters::Binding::ManagerInitParams & params,
                                Messaging::ExchangeManager & exchangeManager)
{
    VerifyOrReturnError(!IsInitialized() && !mIsShutDown, CHIP_ERROR_INCORRECT_STATE,
                        ChipLogError(AppServer, "BindingHandler: Already initialized or shut down"));

    ReturnErrorOnFailure(bindingManager.Init(params));
    bindingManager.RegisterBoundDeviceChangedHandler(HandleBoundDeviceChanged);
    bindingManager.RegisterBoundDeviceContextReleaseHandler(ReleaseContext);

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

CHIP_ERROR BindingHandler::Dispatch(EndpointId localEndpointId, Platform::UniquePtr<BindingCommand> command)
{
    VerifyOrReturnError(command != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(IsInitialized(), CHIP_ERROR_INCORRECT_STATE,
                        ChipLogError(AppServer, "BindingHandler: Dispatch called before Init"));

    ClusterId clusterId = command->GetClusterId();

    // On allocation failure the constructor does not run, so `command` still owns the command and frees it.
    auto * context = Platform::New<BindingContext>(*mExchangeManager, std::move(command));
    VerifyOrReturnError(context != nullptr, CHIP_ERROR_NO_MEMORY);

    // On success the Binding::Manager owns the context and calls ReleaseContext once it no longer needs it.
    // On failure the context was not taken and must be released here.
    CHIP_ERROR err = mBindingManager->NotifyBoundClusterChanged(localEndpointId, clusterId, context);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "NotifyBoundClusterChanged failed: %" CHIP_ERROR_FORMAT, err.Format());
        ReleaseContext(context);
    }
    return err;
}

CHIP_ERROR BindingHandler::Dispatch(BindingDispatchHandle & handle, EndpointId localEndpointId,
                                    Platform::UniquePtr<BindingCommand> command, BindingDispatchDelegate & delegate,
                                    const BindingDispatchOptions & options)
{
    handle.Cancel();
    VerifyOrReturnError(command != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(IsInitialized(), CHIP_ERROR_INCORRECT_STATE,
                        ChipLogError(AppServer, "BindingHandler: Dispatch called before Init"));
    VerifyOrReturnError(options.invokeResponseTimeout > System::Clock::kZero, CHIP_ERROR_INVALID_ARGUMENT,
                        ChipLogError(AppServer, "BindingHandler: Invoke response timeout must be positive"));

    // Command hooks and result callbacks may call Shutdown, which clears the member pointers.
    Clusters::Binding::Manager & bindingManager  = *mBindingManager;
    Messaging::ExchangeManager & exchangeManager = *mExchangeManager;

    const UnicastRequestParams requestParams{ .clusterId       = command->GetClusterId(),
                                              .commandId       = command->GetCommandId(),
                                              .responseDecoder = command->GetResponseDecoder(),
                                              .timedInvoke     = command->IsTimedInvoke(),
                                              .responseTimeout = options.invokeResponseTimeout };
    const ClusterId clusterId = requestParams.clusterId;
    auto & bindingTable       = bindingManager.GetBindingTable();
    auto matches              = [=](const Clusters::Binding::TableEntry & binding) {
        return binding.local == localEndpointId && binding.clusterId.value_or(clusterId) == clusterId;
    };

    // Build every target without calling the command, so a command method that changes the binding table
    // cannot change the number of targets that report a result.
    BindingDispatchHandle::CallbackScope dispatchScope(handle);
    size_t targetCount = 0;
    for (auto iter = bindingTable.begin(); iter != bindingTable.end(); ++iter)
    {
        if (!matches(*iter))
        {
            continue;
        }

        if (iter->type == Clusters::Binding::MATTER_UNICAST_BINDING)
        {
            auto * operation =
                Platform::New<BindingDispatchHandle::TargetOp>(handle, *iter, iter.GetIndex(), exchangeManager, requestParams);
            VerifyOrReturnError(operation != nullptr, CHIP_ERROR_NO_MEMORY, handle.Cancel());
            handle.mActiveOps.PushBack(operation);
        }
        else if (iter->type == Clusters::Binding::MATTER_MULTICAST_BINDING)
        {
            auto * operation = Platform::New<BindingDispatchHandle::GroupOp>(*iter, iter.GetIndex());
            VerifyOrReturnError(operation != nullptr, CHIP_ERROR_NO_MEMORY, handle.Cancel());
            handle.mGroupOps.PushBack(operation);
        }
        else
        {
            continue;
        }
        ++targetCount;
    }

    handle.Begin(delegate, targetCount);
    if (targetCount == 0)
    {
        handle.CompleteEmptyDispatch();
        return CHIP_NO_ERROR;
    }

    // The operation is unlinked while its hook runs: the hook may cancel or move the handle.
    while (!dispatchScope.WasCancelled())
    {
        BindingDispatchHandle & activeHandle        = dispatchScope.GetHandle();
        BindingDispatchHandle::TargetOp * operation = nullptr;
        for (IntrusiveListNodeBase<> & node : activeHandle.mActiveOps)
        {
            auto & candidate = static_cast<BindingDispatchHandle::TargetOp &>(node);
            if (!candidate.IsRequestEncoded())
            {
                operation = &candidate;
                break;
            }
        }
        if (operation == nullptr)
        {
            break;
        }

        activeHandle.mActiveOps.Remove(operation);
        CHIP_ERROR error = operation->AddRequestData(*command);
        if (dispatchScope.WasCancelled())
        {
            Platform::Delete(operation);
            return CHIP_NO_ERROR;
        }
        if (error != CHIP_NO_ERROR)
        {
            Platform::Delete(operation);
            dispatchScope.GetHandle().Cancel();
            return error;
        }
        BindingDispatchHandle & currentHandle = dispatchScope.GetHandle();
        operation->SetOwner(currentHandle);
        currentHandle.mActiveOps.PushBack(operation);
    }

    while (!dispatchScope.WasCancelled())
    {
        BindingDispatchHandle & activeHandle = dispatchScope.GetHandle();
        if (activeHandle.mGroupOps.Empty())
        {
            break;
        }

        auto * operation = static_cast<BindingDispatchHandle::GroupOp *>(&*activeHandle.mGroupOps.begin());
        activeHandle.mGroupOps.Remove(operation);
        const Clusters::Binding::TableEntry binding = operation->GetBinding();
        CHIP_ERROR error                            = CHIP_ERROR_INCORRECT_STATE;
        if (IsInitialized())
        {
            error = CHIP_ERROR_NOT_FOUND;
            for (auto iter = bindingTable.begin(); iter != bindingTable.end(); ++iter)
            {
                if (iter.GetIndex() == operation->GetBindingEntryId() && *iter == binding)
                {
                    const GroupBindingTarget target{ .exchangeManager = exchangeManager,
                                                     .fabricIndex     = binding.fabricIndex,
                                                     .groupId         = binding.groupId };
                    error = command->Dispatch(target);
                    break;
                }
            }
        }
        Platform::Delete(operation);
        if (dispatchScope.WasCancelled())
        {
            return CHIP_NO_ERROR;
        }
        dispatchScope.GetHandle().CompleteSynchronousTarget(binding, BindingTargetResult(error));
    }

    while (!dispatchScope.WasCancelled())
    {
        BindingDispatchHandle & activeHandle        = dispatchScope.GetHandle();
        BindingDispatchHandle::TargetOp * operation = nullptr;
        for (IntrusiveListNodeBase<> & node : activeHandle.mActiveOps)
        {
            auto & candidate = static_cast<BindingDispatchHandle::TargetOp &>(node);
            if (!candidate.IsConnectionStarted())
            {
                operation = &candidate;
                break;
            }
        }
        if (operation == nullptr)
        {
            break;
        }

        CHIP_ERROR error = IsInitialized() ? operation->Connect(bindingManager) : CHIP_ERROR_INCORRECT_STATE;
        if (error != CHIP_NO_ERROR)
        {
            operation->Fail(error);
        }
    }
    return CHIP_NO_ERROR;
}

void BindingHandler::HandleBoundDeviceChanged(const Clusters::Binding::TableEntry & binding, OperationalDeviceProxy * peer_device,
                                              void * context)
{
    VerifyOrReturn(context != nullptr, ChipLogDetail(AppServer, "BindingHandler: Null binding context, skipping dispatch"));
    auto & bindingContext = *static_cast<BindingContext *>(context);

    CHIP_ERROR err = CHIP_NO_ERROR;
    switch (binding.type)
    {
    case Clusters::Binding::MATTER_UNICAST_BINDING: {
        VerifyOrReturn(peer_device != nullptr && peer_device->ConnectionReady() && peer_device->GetExchangeManager() != nullptr,
                       ChipLogError(AppServer, "BindingHandler: Peer device connection not ready"));
        auto session = peer_device->GetSecureSession();
        VerifyOrReturn(session.HasValue(), ChipLogError(AppServer, "BindingHandler: Peer device has no secure session"));

        err = bindingContext.command->Dispatch(UnicastBindingTarget{
            .exchangeManager = *peer_device->GetExchangeManager(),
            .session         = session.Value(),
            .endpoint        = binding.remote,
        });
        break;
    }
    case Clusters::Binding::MATTER_MULTICAST_BINDING:
        err = bindingContext.command->Dispatch(GroupBindingTarget{
            .exchangeManager = bindingContext.groupExchangeManager,
            .fabricIndex     = binding.fabricIndex,
            .groupId         = binding.groupId,
        });
        break;
    default:
        ChipLogError(AppServer, "BindingHandler: Unsupported binding type %u", static_cast<unsigned>(binding.type));
        break;
    }

    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(AppServer, "BindingHandler: Binding command (cluster 0x%" PRIx32 ") send failed: %" CHIP_ERROR_FORMAT,
                     bindingContext.command->GetClusterId(), err.Format());
    }
}

void BindingHandler::ReleaseContext(void * context)
{
    VerifyOrReturn(context != nullptr);
    Platform::Delete(static_cast<BindingContext *>(context));
}

} // namespace app
} // namespace chip
