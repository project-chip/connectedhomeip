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

#include <app/MessageDef/StatusIB.h>
#include <app/clusters/bindings/BindingManager.h>
#include <binding-handler/BindingCommand.h>
#include <binding-handler/SimpleBindingCommand.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/IntrusiveList.h>
#include <messaging/ExchangeMgr.h>
#include <system/SystemClock.h>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>

namespace chip {
namespace app {

using BindingTargetResult = std::variant<CHIP_ERROR, StatusIB>;

/**
 * Receives one completion per binding target, then one completion for the whole dispatch unless cancelled.
 */
class BindingDispatchDelegate
{
public:
    virtual ~BindingDispatchDelegate() = default;

    /** The result is a local error or a peer's Invoke status. */
    virtual void OnTargetResult(const Clusters::Binding::TableEntry &, const BindingTargetResult &) {}

    /** Called after all targets have reported, including when the dispatch matched no bindings. Cancellation suppresses it. */
    virtual void OnAllComplete() {}
};

/** Invoke response timeout for each unicast target. */
struct BindingDispatchOptions
{
    System::Clock::Timeout invokeResponseTimeout = System::Clock::Seconds32(30);
};

/**
 * RAII owner for a tracked dispatch. Moving the handle transfers pending work. Cancel or destruction suppresses
 * callbacks and cancels outstanding CASE requests and Invokes.
 */
class BindingDispatchHandle
{
public:
    BindingDispatchHandle() = default;
    ~BindingDispatchHandle();

    BindingDispatchHandle(const BindingDispatchHandle &)             = delete;
    BindingDispatchHandle & operator=(const BindingDispatchHandle &) = delete;
    BindingDispatchHandle(BindingDispatchHandle && other) noexcept;
    BindingDispatchHandle & operator=(BindingDispatchHandle && other) noexcept;

    void Cancel();
    bool IsInProgress() const { return mPendingCount > 0; }
    size_t PendingCount() const { return mPendingCount; }

private:
    // Only BindingHandler starts and completes a dispatch. These members are not public because calling
    // them outside a dispatch breaks the pending count that OnAllComplete depends on.
    friend class BindingHandler;

    class TargetOp;
    class GroupOp;
    class CallbackScope;

    struct TargetCompletion
    {
        BindingDispatchDelegate * delegate;
        bool allComplete;
    };

    void Begin(BindingDispatchDelegate & delegate, size_t pendingCount);
    TargetCompletion DetachTarget(TargetOp * operation);
    void NotifyTargetCompletion(const TargetCompletion & completion, const Clusters::Binding::TableEntry & binding,
                                const BindingTargetResult & result);
    void CompleteSynchronousTarget(const Clusters::Binding::TableEntry & binding, const BindingTargetResult & result);
    void CompleteEmptyDispatch();
    void MoveFrom(BindingDispatchHandle & other);
    void CancelCallbackScopes();

    IntrusiveList<IntrusiveListNodeBase<>> mActiveOps;
    IntrusiveList<IntrusiveListNodeBase<>> mGroupOps;
    BindingDispatchDelegate * mDelegate = nullptr;
    CallbackScope * mCallbackScopes     = nullptr;
    size_t mPendingCount                = 0;
};

/**
 * Sends commands to the peers bound to a local endpoint, through a Clusters::Binding::Manager.
 *
 * Devices that act as a client of another cluster (e.g. a Doorbell sending Chime commands) receive a
 * reference to a BindingHandler and call Dispatch/DispatchSimple. The application owns the instance,
 * calls Init once the server is initialized, and calls Shutdown before shutting the server down.
 *
 * All methods must be called from the Matter event loop or with the Matter stack lock held.
 */
class BindingHandler
{
public:
    BindingHandler() = default;

    BindingHandler(const BindingHandler &)             = delete;
    BindingHandler & operator=(const BindingHandler &) = delete;

    /**
     * Initializes @p bindingManager and registers the binding callbacks on it.
     *
     * Must be called after the objects referenced by @p params (fabric table, CASE session manager,
     * storage) are initialized.
     *
     * @param bindingManager  Manager to initialize (usually Clusters::Binding::Manager::GetInstance()).
     *                        Must outlive this handler, or Shutdown must be called first.
     * @param params          Init parameters forwarded to Clusters::Binding::Manager::Init.
     * @param exchangeManager Exchange manager used for group targets (GroupBindingTarget::exchangeManager)
     *                        and for the Invokes of tracked unicast targets. Must be the exchange manager of
     *                        params.mCASESessionManager, because tracked Invokes use the sessions it
     *                        establishes. Must outlive every command dispatched through this handler,
     *                        including commands still pending in @p bindingManager after Shutdown.
     *
     * @retval CHIP_ERROR_INCORRECT_STATE if this handler is already initialized, or if Shutdown was called.
     *         Re-initialization is not supported because Clusters::Binding::Manager::Init is not idempotent.
     */
    CHIP_ERROR Init(Clusters::Binding::Manager & bindingManager, const Clusters::Binding::ManagerInitParams & params,
                    Messaging::ExchangeManager & exchangeManager);

    /**
     * Shutdown is final: subsequent Dispatch and Init calls fail with CHIP_ERROR_INCORRECT_STATE. Unicast
     * commands already queued in the manager are still sent if the session to the peer is established
     * later, and are released as usual. Safe to call when not initialized.
     *
     * Tracked targets that already started keep running until they complete or their handle is cancelled.
     * When Shutdown is called from a tracked callback, the targets of that dispatch that have not started
     * report CHIP_ERROR_INCORRECT_STATE, and OnAllComplete still runs.
     */
    void Shutdown();

    bool IsInitialized() const { return mBindingManager != nullptr; }

    /**
     * Sends @p command to every binding on @p localEndpointId that matches command->GetClusterId().
     *
     * @p localEndpointId is the local endpoint that hosts the client cluster and the Binding cluster
     * (e.g. the Doorbell endpoint for Chime commands). A binding matches when its local endpoint is
     * @p localEndpointId and its cluster is either unset or equal to command->GetClusterId().
     *
     * If no binding matches, CHIP_NO_ERROR is returned and @p command is released without being sent.
     * Group commands are sent synchronously. Unicast commands are sent when the CASE session to the peer
     * is established; delivery failures are only logged.
     *
     * Custom commands are passed as a base pointer, e.g.
     * `Platform::UniquePtr<BindingCommand>(Platform::New<MyCommand>(...))`.
     *
     * Ownership of @p command is always transferred to this handler:
     *  - If an error is returned, @p command was neither sent nor queued, and it is destroyed before
     *    returning.
     *  - If CHIP_NO_ERROR is returned, @p command is destroyed once the Binding::Manager no longer
     *    needs it (possibly before returning). A unicast command whose CASE session could not be
     *    started stays queued and is sent if a session to the peer is established later.
     */
    CHIP_ERROR Dispatch(EndpointId localEndpointId, Platform::UniquePtr<BindingCommand> command);

    /**
     * Dispatches a command while reporting each target's result through @p delegate.
     * The caller owns @p handle and must keep @p delegate alive until OnAllComplete() returns or the handle is cancelled.
     * Dispatch cancels any work already owned by @p handle before starting. Completion callbacks may run
     * synchronously, including before this method returns.
     *
     * On error, the handle remains inactive and no callbacks run. A unicast request that cannot be encoded
     * fails the dispatch before any target is sent.
     *
     * The targets are the bindings that match once the command's cluster ID and other properties have been
     * read. A target reports CHIP_ERROR_NOT_FOUND if, when it is sent, the table no longer holds an identical
     * entry at that binding's index.
     */
    CHIP_ERROR Dispatch(BindingDispatchHandle & handle, EndpointId localEndpointId, Platform::UniquePtr<BindingCommand> command,
                        BindingDispatchDelegate & delegate, const BindingDispatchOptions & options = {});

    /**
     * Wraps a standard cluster command struct in a SimpleBindingCommand and calls Dispatch.
     * Same contract as Dispatch.
     */
    template <typename CommandType>
    CHIP_ERROR DispatchSimple(EndpointId localEndpointId, const CommandType & commandPayload)
    {
        Platform::UniquePtr<BindingCommand> command(Platform::New<SimpleBindingCommand<CommandType>>(commandPayload));
        VerifyOrReturnError(command != nullptr, CHIP_ERROR_NO_MEMORY);
        return Dispatch(localEndpointId, std::move(command));
    }

    template <typename CommandType>
    CHIP_ERROR DispatchSimple(BindingDispatchHandle & handle, EndpointId localEndpointId, const CommandType & commandPayload,
                              BindingDispatchDelegate & delegate, const BindingDispatchOptions & options = {})
    {
        handle.Cancel();
        Platform::UniquePtr<BindingCommand> command(Platform::New<SimpleBindingCommand<CommandType>>(commandPayload));
        VerifyOrReturnError(command != nullptr, CHIP_ERROR_NO_MEMORY);
        return Dispatch(handle, localEndpointId, std::move(command), delegate, options);
    }

private:
    // The `void * context` handed to Binding::Manager. Defined in BindingHandler.cpp.
    struct BindingContext;

    static void HandleBoundDeviceChanged(const Clusters::Binding::TableEntry & binding, OperationalDeviceProxy * peer_device,
                                         void * context);
    static void ReleaseContext(void * context);

    Clusters::Binding::Manager * mBindingManager  = nullptr;
    Messaging::ExchangeManager * mExchangeManager = nullptr;
    bool mIsShutDown                              = false;
};

} // namespace app
} // namespace chip
