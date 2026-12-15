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
#include <lib/support/IntrusiveList.h>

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

using BoundDeviceCommandChangedHandler    = CHIP_ERROR (*)(uint8_t bindingEntryId, const TableEntry & binding,
                                                        OperationalDeviceProxy * peer_device, void * context);
using BoundDeviceCommandCompletionHandler = PendingCommandCompletionHandler;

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
 * Call Shutdown on the Matter event loop or with the stack lock held before destroying callback state or
 * shutting down the fabric table, CASE session manager, storage, or platform memory. Locally owned instances
 * call Shutdown during destruction and require live dependencies unless explicitly shut down first.
 * The GetInstance singleton is never destroyed; process exit does not invoke its cleanup callbacks.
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
        mBoundDeviceContextReleaseHandler = handler;
    }

    void RegisterBoundDeviceCommandChangedHandler(BoundDeviceCommandChangedHandler handler)
    {
        mBoundDeviceCommandChangedHandler = handler;
    }

    void RegisterBoundDeviceCommandCompletionHandler(BoundDeviceCommandCompletionHandler handler)
    {
        mBoundDeviceCommandCompletionHandler = handler;
    }

    CHIP_ERROR Init(const ManagerInitParams & params);

    /**
     * Cancels this manager's CASE callbacks, releases queued notification contexts, and unregisters the fabric delegate.
     * Shared CASE setups may continue for other owners. Requires the Matter event loop or the stack lock and live dependencies.
     * Shutdown is final and safe to call repeatedly, including before Init. Release callbacks cannot submit new work.
     */
    void Shutdown();

    /*
     * Notifies the BindingManager that a new unicast binding is created.
     *
     */
    CHIP_ERROR UnicastBindingCreated(uint8_t fabricIndex, NodeId nodeId);

    /*
     * Notifies the BindingManager that a unicast binding is about to be removed from the given index.
     * Returns CHIP_ERROR_INCORRECT_STATE if shutdown has started, including from a context-release callback.
     * Callers must stop table mutation on failure.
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
     */
    CHIP_ERROR NotifyBoundClusterChanged(EndpointId endpoint, ClusterId cluster, void * context);

    /**
     * Dispatches a command to every matching binding without replacing an accepted command.
     * The context is not taken when an error is returned. Accepted unicast targets remain busy
     * until their Invoke completes or the target is cancelled.
     */
    CHIP_ERROR DispatchBoundClusterCommand(EndpointId endpoint, ClusterId cluster, void * context);

    /**
     * Completes one accepted unicast command. The context pointer prevents a late response from
     * completing a newer command submitted for the same binding entry.
     */
    CHIP_ERROR CompleteBoundClusterCommand(uint8_t bindingEntryId, void * context, const CommandResult & result);

    /**
     * @brief appends a binding to the list of bindings
     *        This function is to be used when a device wants to add a binding to its own table
     *        If entry is a unicast binding, BindingManager will be notified and will establish a case session with the peer device
     *        Entry will be added to the binding table and persisted into storage
     *        BindingManager will be notified and the binding added callback will be called if it has been set
     *
     * @param entry binding to add
     * @retval CHIP_ERROR_INCORRECT_STATE during binding or fabric removal, or after Shutdown.
     */
    CHIP_ERROR AddBindingEntry(const Binding::TableEntry & entry);

    Table & GetBindingTable() { return mBindingTable; }

    static Manager & GetInstance();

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
        ConnectionCallback(Manager & bindingManager) :
            mBindingManager(bindingManager), mOnConnectedCallback(HandleDeviceConnected, this),
            mOnConnectionFailureCallback(HandleDeviceConnectionFailure, this)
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

    private:
        static void HandleDeviceConnected(void * context, Messaging::ExchangeManager & exchangeMgr,
                                          const SessionHandle & sessionHandle)
        {
            Platform::UniquePtr<ConnectionCallback> self(static_cast<ConnectionCallback *>(context));
            auto & manager = self->mBindingManager;
            manager.mConnectionCallbacks.Remove(self.get());
            manager.HandleDeviceConnected(exchangeMgr, sessionHandle);
        }
        static void HandleDeviceConnectionFailure(void * context, const ScopedNodeId & peerId, CHIP_ERROR error)
        {
            Platform::UniquePtr<ConnectionCallback> self(static_cast<ConnectionCallback *>(context));
            auto & manager = self->mBindingManager;
            manager.mConnectionCallbacks.Remove(self.get());
            manager.HandleDeviceConnectionFailure(peerId, error);
        }

        Manager & mBindingManager;
        Callback::Callback<OnDeviceConnected> mOnConnectedCallback;
        Callback::Callback<OnDeviceConnectionFailure> mOnConnectionFailureCallback;
    };

    void OnFabricRemoved(const chip::FabricTable & fabricTable, chip::FabricIndex fabricIndex) override;

    CHIP_ERROR EstablishConnection(const ScopedNodeId & nodeId);

    IntrusiveList<ConnectionCallback> mConnectionCallbacks;
    Table mBindingTable;
    PendingNotificationMap mPendingNotificationMap{ mBindingTable };
    BoundDeviceChangedHandler mBoundDeviceChangedHandler                     = nullptr;
    BoundDeviceCommandChangedHandler mBoundDeviceCommandChangedHandler       = nullptr;
    BoundDeviceCommandCompletionHandler mBoundDeviceCommandCompletionHandler = nullptr;
    BoundDeviceContextReleaseHandler mBoundDeviceContextReleaseHandler       = nullptr;
    ManagerInitParams mInitParams;
    bool mIsShuttingDown   = false;
    bool mRemovingBindings = false;

    void HandleDeviceConnected(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle);
    void HandleDeviceConnectionFailure(const ScopedNodeId & peerId, CHIP_ERROR error);

    // Used to keep track of synchronous failures from FindOrEstablishSession.
    CHIP_ERROR mLastSessionEstablishmentError;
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
