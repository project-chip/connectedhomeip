/*
 *
 *    Copyright (c) 2022-2025 Project CHIP Authors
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

#include <app/CASESessionManager.h>
#include <app/clusters/bindings/PendingNotificationMap.h>
#include <app/clusters/bindings/binding-table.h>
#include <app/server/Server.h>
#include <credentials/FabricTable.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/IntrusiveList.h>

#include <optional>

namespace chip {
namespace app {
namespace Clusters {
namespace Binding {

/**
 * Application callback function when a cluster associated with a binding changes.
 *
 * The connection is managed by the stack and peer_device is guaranteed to be available.
 * The application shall decide the content to be sent to the peer.
 *
 * For unicast bindings peer_device will be a connected peer and group will be empty.
 * For multicast bindings peer_device will be nullptr.
 *
 * E.g. The application will send on/off commands to peer for the OnOff cluster.
 *
 * The handler is not allowed to hold onto the pointer to the SessionHandler that is passed in.
 */
using BoundDeviceChangedHandler = void (*)(const TableEntry & binding, OperationalDeviceProxy * peer_device, void * context);

/**
 * Application callback function when a context used in NotifyBoundClusterChanged will not be needed and should be
 * released.
 */
using BoundDeviceContextReleaseHandler = PendingNotificationContextReleaseHandler;

struct ManagerInitParams
{
    FabricTable * mFabricTable               = nullptr;
    CASESessionManager * mCASESessionManager = nullptr;
    PersistentStorageDelegate * mStorage     = nullptr;
    bool mEstablishConnectionOnInit          = true;
};

/**
 *
 * The BindingManager class manages the connections for unicast bindings and notifies the application
 * when a binding is ready to be communicated with.
 *
 * A CASE connection will be triggered when:
 *  - During init of the BindingManager, unless the application actively disables this using mEstablishConnectionOnInit
 *  - The binding cluster adds a unicast entry to the binding table.
 *  - A watched cluster changes with a unicast binding but we cannot find an active connection to the peer.
 *
 * All operations require the Matter event loop or the Matter stack lock, except destruction after Shutdown.
 * Owners must call Shutdown before destroying callback state or shutting down the fabric table, CASE session
 * manager, or platform memory. Destruction calls Shutdown as a fallback and requires the same dependencies
 * if Shutdown has not already been called.
 *
 * The class uses an LRU mechanism to choose the connection to eliminate when there is no space for a new connection.
 * The BindingManager class will not actively re-establish connection and will connect on-demand (when binding cluster
 * or watched cluster is changed).
 *
 */
class Manager : public chip::FabricTable::Delegate
{
public:
    Manager() {}
    ~Manager() override;

    void RegisterBoundDeviceChangedHandler(BoundDeviceChangedHandler handler) { mBoundDeviceChangedHandler = handler; }

    /*
     * Registers handler that will be called when context used in NotifyBoundClusterChanged will not be needed and could be
     * released.
     *
     */
    void RegisterBoundDeviceContextReleaseHandler(BoundDeviceContextReleaseHandler handler)
    {
        mPendingNotificationMap.RegisterPendingNotificationContextReleaseHandler(handler);
    }

    CHIP_ERROR Init(const ManagerInitParams & params);

    /**
     * Cancels this manager's CASE callbacks, fails pending commands with CHIP_ERROR_CANCELLED, releases pending
     * notification contexts, and unregisters the fabric delegate. Shared CASE setups may continue for other owners.
     * Call on the Matter event loop or with the stack lock held, while callback state and dependencies are alive.
     * Shutdown is final and safe to call repeatedly, including before Init. Callbacks cannot submit new work.
     */
    void Shutdown();

    /*
     * Notifies the BindingManager that a new unicast binding is created.
     *
     */
    CHIP_ERROR UnicastBindingCreated(uint8_t fabricIndex, NodeId nodeId);

    /*
     * Notifies the BindingManager that a unicast binding is about to be removed from the given index.
     *
     */
    CHIP_ERROR UnicastBindingRemoved(uint8_t bindingEntryId);

    /*
     * Notifies the BindingManager that a fabric is removed from the device
     *
     */
    void FabricRemoved(FabricIndex fabricIndex);

    /*
     * Notify a cluster change to **all** bound devices associated with the (endpoint, cluster) tuple.
     *
     * For unicast bindings with an active session and multicast bindings, the BoundDeviceChangedHandler
     * will be called before the function returns.
     *
     * For unicast bindings without an active session, the notification will be queued and a new session will
     * be initiated. The BoundDeviceChangedHandler will be called once the session is established.
     *
     * Ownership of @p context:
     *  - If an error is returned, the BindingManager did not take @p context. The BoundDeviceContextReleaseHandler
     *    will not be called for it, and the caller remains responsible for releasing it.
     *  - If CHIP_NO_ERROR is returned, the BindingManager owns @p context and calls the BoundDeviceContextReleaseHandler
     *    exactly once when the context is no longer needed. The release can happen before this function returns
     *    (e.g. when no binding matches or only multicast bindings match), so the caller must not access @p context
     *    after a successful call.
     *
     * Failures for a single unicast binding (e.g. a session cannot be started) are logged, do not change the
     * return value, and do not stop the notification of the remaining bindings. A queued unicast notification
     * is still delivered if a session to the peer is established later.
     *
     * @retval CHIP_ERROR_INCORRECT_STATE if the BindingManager is not initialized.
     * @retval CHIP_ERROR_HANDLER_NOT_SET if no BoundDeviceChangedHandler is registered.
     * @retval CHIP_ERROR_NO_MEMORY if the internal notification context cannot be allocated.
     * @retval CHIP_ERROR_BUSY if a matching unicast binding has an accepted individual command pending.
     *         No notifications are sent or replaced on this rejection.
     */
    CHIP_ERROR NotifyBoundClusterChanged(EndpointId endpoint, ClusterId cluster, void * context);

    /**
     * @brief appends a binding to the list of bindings
     *        This function is to be used when a device wants to add a binding to its own table
     *        If entry is a unicast binding, BindingManager will be notified and will establish a case session with the peer device
     *        Entry will be added to the binding table and persisted into storage
     *        BindingManager will be notified and the binding added callback will be called if it has been set
     *
     * @param entry binding to add
     */
    CHIP_ERROR AddBindingEntry(const Binding::TableEntry & entry);

    /**
     * Accepts an individual command without coalescing. Rejects with CHIP_ERROR_BUSY if any matching
     * unicast binding is pending; rejection has no side effects and leaves context owned by the caller.
     * On error, no target is dispatched or queued and no callbacks run for context.
     * On success, each target calls the registered changed handler or failureHandler exactly once.
     * failureHandler must be non-null. The release handler releases context after all targets finish.
     * Session establishment failures, including CASE timeouts, are reported through failureHandler.
     * Invoke response lifetime and completion belong to the changed handler.
     * All callbacks may run before this call returns.
     * Existing state notifications retain their coalescing behavior and cannot replace commands.
     * Callbacks may submit commands, but must not modify the binding table during dispatch.
     * Submissions during binding or fabric removal are rejected with CHIP_ERROR_INCORRECT_STATE.
     */
    CHIP_ERROR DispatchCommand(EndpointId endpoint, ClusterId cluster, void * context, PendingCommandFailureHandler failureHandler);

    Table & GetBindingTable() { return mBindingTable; }

    static Manager & GetInstance() { return sBindingManager; }

private:
    /*
     * Used when providing OnConnection/Failure callbacks to CASESessionManager when establishing session.
     *
     * Since the BindingManager calls EstablishConnection inside of a loop, and it is possible that the
     * callback is called some time after the loop is completed, we need a separate callbacks for each
     * connection we are trying to establish. Failure to provide different instances of the callback
     * to CASESessionManager may result in the callback only be called for that last EstablishConnection
     * that was called when it establishes the connections asynchronously.
     *
     */
    class ConnectionCallback : public IntrusiveListNodeBase<>
    {
    public:
        ConnectionCallback(Manager & bindingManager, const ScopedNodeId & peer, std::optional<CHIP_ERROR> & synchronousResult) :
            mBindingManager(bindingManager), mPeer(peer), mOnConnectedCallback(HandleDeviceConnected, this),
            mOnConnectionFailureCallback(HandleDeviceConnectionFailure, this), mSynchronousResult(&synchronousResult)
        {
            mBindingManager.mConnectionCallbacks.PushBack(this);
        }

        ~ConnectionCallback()
        {
            mOnConnectedCallback.Cancel();
            mOnConnectionFailureCallback.Cancel();
        }

        Callback::Callback<OnDeviceConnected> * GetOnDeviceConnected() { return &mOnConnectedCallback; }
        Callback::Callback<OnDeviceConnectionFailure> * GetOnDeviceConnectionFailure() { return &mOnConnectionFailureCallback; }

        const ScopedNodeId & GetPeer() const { return mPeer; }

        void SetAsynchronous() { mSynchronousResult = nullptr; }

    private:
        static void HandleDeviceConnected(void * context, Messaging::ExchangeManager & exchangeMgr,
                                          const SessionHandle & sessionHandle)
        {
            Platform::UniquePtr<ConnectionCallback> self(static_cast<ConnectionCallback *>(context));
            auto & manager = self->mBindingManager;
            manager.mConnectionCallbacks.Remove(self.get());
            if (self->mSynchronousResult != nullptr)
            {
                *self->mSynchronousResult = CHIP_NO_ERROR;
            }
            manager.HandleDeviceConnected(exchangeMgr, sessionHandle);
        }
        static void HandleDeviceConnectionFailure(void * context, const ScopedNodeId & peerId, CHIP_ERROR error)
        {
            Platform::UniquePtr<ConnectionCallback> self(static_cast<ConnectionCallback *>(context));
            auto & manager = self->mBindingManager;
            manager.mConnectionCallbacks.Remove(self.get());
            if (self->mSynchronousResult != nullptr)
            {
                *self->mSynchronousResult = error;
            }
            else
            {
                manager.HandleDeviceConnectionFailure(peerId, error);
            }
        }

        Manager & mBindingManager;
        ScopedNodeId mPeer;
        Callback::Callback<OnDeviceConnected> mOnConnectedCallback;
        Callback::Callback<OnDeviceConnectionFailure> mOnConnectionFailureCallback;
        // Synchronous failures are returned to EstablishConnection so its LRU retry runs before commands fail.
        std::optional<CHIP_ERROR> * mSynchronousResult;
    };

    void OnFabricRemoved(const chip::FabricTable & fabricTable, chip::FabricIndex fabricIndex) override
    {
        FabricRemoved(fabricIndex);
        auto & bindingTable = GetBindingTable();
        auto iter           = bindingTable.begin();
        while (iter != bindingTable.end())
        {
            if (iter->fabricIndex == fabricIndex)
            {
                TEMPORARY_RETURN_IGNORED bindingTable.RemoveAt(iter);
            }
            else
            {
                ++iter;
            }
        }
    }

    static Manager sBindingManager;

    CHIP_ERROR EstablishConnection(const ScopedNodeId & nodeId);
    CHIP_ERROR StartSessionEstablishment(const ScopedNodeId & nodeId);

    IntrusiveList<ConnectionCallback> mConnectionCallbacks;
    Table mBindingTable;
    PendingNotificationMap mPendingNotificationMap{ mBindingTable };
    BoundDeviceChangedHandler mBoundDeviceChangedHandler = nullptr;
    ManagerInitParams mInitParams;
    bool mRemovingBindings = false;
    bool mIsShuttingDown   = false;

    void HandleDeviceConnected(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle);
    void HandleDeviceConnectionFailure(const ScopedNodeId & peerId, CHIP_ERROR error);
};

} // namespace Binding

/**
 * @brief appends a binding to the list of bindings
 *        This function is to be used when a device wants to add a binding to its own table
 *        If entry is a unicast binding, BindingManager will be notified and will establish a case session with the peer device
 *        Entry will be added to the binding table and persisted into storage
 *        BindingManager will be notified and the binding added callback will be called if it has been set
 *
 * @param entry binding to add
 */
CHIP_ERROR AddBindingEntry(const Binding::TableEntry & entry);

} // namespace Clusters
} // namespace app
} // namespace chip
