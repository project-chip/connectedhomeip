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

#include <app/clusters/bindings/BindingManager.h>
#include <app/clusters/bindings/binding-table.h>
#include <credentials/FabricTable.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Defer.h>
#include <lib/support/Scoped.h>

#include <new>

namespace chip {
namespace app {
namespace Clusters {
namespace Binding {

SessionRequest::SessionRequest(Delegate & delegate) :
    mDelegate(delegate), mOnConnected(HandleDeviceConnected, this), mOnFailure(HandleDeviceConnectionFailure, this)
{}

SessionRequest::~SessionRequest()
{
    Cancel();
}

void SessionRequest::Cancel()
{
    if (IsInList())
    {
        Remove();
    }
    CancelCallbacks();
}

void SessionRequest::Start(uint8_t bindingEntryId, const TableEntry & binding, CASESessionManager & caseSessionManager)
{
    VerifyOrDie(!IsInList());
    mBindingEntryId     = bindingEntryId;
    mBinding            = binding;
    mCASESessionManager = &caseSessionManager;
}

void SessionRequest::CancelCallbacks()
{
    mOnConnected.Cancel();
    mOnFailure.Cancel();
    if (mCASESessionManager != nullptr)
    {
        CASESessionManager * caseSessionManager = mCASESessionManager;
        mCASESessionManager                     = nullptr;
        caseSessionManager->CancelSessionSetupIfUnused(ScopedNodeId(mBinding.nodeId, mBinding.fabricIndex));
    }
}

void SessionRequest::NotifyReady(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle)
{
    VerifyOrReturn(IsInList());

    const TableEntry binding = mBinding;
    Delegate & delegate      = mDelegate;
    Cancel();
    delegate.OnSessionReady(binding, exchangeMgr, sessionHandle);
}

void SessionRequest::NotifyFailure(CHIP_ERROR error)
{
    VerifyOrReturn(IsInList());

    const TableEntry binding = mBinding;
    Delegate & delegate      = mDelegate;
    Cancel();
    delegate.OnSessionFailure(binding, error);
}

void SessionRequest::HandleDeviceConnected(void * context, Messaging::ExchangeManager & exchangeMgr,
                                           const SessionHandle & sessionHandle)
{
    auto & request = *static_cast<SessionRequest *>(context);
    request.NotifyReady(exchangeMgr, sessionHandle);
}

void SessionRequest::HandleDeviceConnectionFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
{
    auto & request = *static_cast<SessionRequest *>(context);
    request.NotifyFailure(error);
}

Manager & Manager::GetInstance()
{
    // The singleton may outlive its dependencies; cleanup requires an explicit Shutdown before they are destroyed.
    alignas(Manager) static unsigned char storage[sizeof(Manager)];
    static Manager * instance = new (storage) Manager;
    return *instance;
}

Manager::~Manager()
{
    Shutdown();
}

void Manager::Shutdown()
{
    VerifyOrReturn(!mIsShuttingDown);
    mIsShuttingDown = true;
    CancelSessionRequests(std::nullopt, std::nullopt, CHIP_ERROR_CANCELLED);
    if (mInitParams.mFabricTable != nullptr)
    {
        mInitParams.mFabricTable->RemoveFabricDelegate(this);
    }
    while (!mConnectionCallbacks.Empty())
    {
        auto * callback = &*mConnectionCallbacks.begin();
        mConnectionCallbacks.Remove(callback);
        Platform::Delete(callback);
    }
    mPendingNotificationMap.Shutdown();
    mPendingNotificationMap.RegisterPendingNotificationContextReleaseHandler(nullptr);
    mBoundDeviceChangedHandler = nullptr;
    mBindingTable.SetPersistentStorage(nullptr);
    mInitParams = {};
}

CHIP_ERROR Manager::UnicastBindingCreated(uint8_t fabricIndex, NodeId nodeId)
{
    return EstablishConnection(ScopedNodeId(nodeId, fabricIndex));
}

CHIP_ERROR Manager::UnicastBindingRemoved(uint8_t bindingEntryId)
{
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    ScopedChange removing(mRemovingBindings, true);
    CancelSessionRequests(bindingEntryId, std::nullopt, CHIP_ERROR_NOT_FOUND);
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    mPendingNotificationMap.RemoveEntry(bindingEntryId);
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    return CHIP_NO_ERROR;
}

CHIP_ERROR Manager::ConnectBinding(uint8_t bindingEntryId, SessionRequest & request)
{
    VerifyOrReturnError(mInitParams.mFabricTable != nullptr && mInitParams.mCASESessionManager != nullptr && !mIsShuttingDown &&
                            !mRemovingBindings,
                        CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(!request.IsPending(), CHIP_ERROR_INCORRECT_STATE);

    const TableEntry * binding = nullptr;
    for (auto iter = mBindingTable.begin(); iter != mBindingTable.end(); ++iter)
    {
        if (iter.GetIndex() == bindingEntryId)
        {
            binding = &*iter;
            break;
        }
    }
    VerifyOrReturnError(binding != nullptr, CHIP_ERROR_NOT_FOUND);
    VerifyOrReturnError(binding->type == MATTER_UNICAST_BINDING, CHIP_ERROR_INVALID_ARGUMENT);

    request.Start(bindingEntryId, *binding, *mInitParams.mCASESessionManager);
    mSessionRequests.PushBack(&request);

    mInitParams.mCASESessionManager->FindOrEstablishSession(ScopedNodeId(binding->nodeId, binding->fabricIndex),
                                                            &request.mOnConnected, &request.mOnFailure);
    return CHIP_NO_ERROR;
}

void Manager::DetachSessionRequests(SessionRequestList & requests, std::optional<uint8_t> bindingEntryId,
                                    std::optional<FabricIndex> fabricIndex)
{
    VerifyOrDie(requests.Empty());
    for (auto iter = mSessionRequests.begin(); iter != mSessionRequests.end();)
    {
        SessionRequest & request = *iter++;
        if ((bindingEntryId.has_value() && request.GetBindingEntryId() != bindingEntryId.value()) ||
            (fabricIndex.has_value() && request.GetBinding().fabricIndex != fabricIndex.value()))
        {
            continue;
        }

        mSessionRequests.Remove(&request);
        requests.PushBack(&request);
        request.CancelCallbacks();
    }
}

void Manager::FailSessionRequests(SessionRequestList & requests, CHIP_ERROR error)
{
    while (!requests.Empty())
    {
        SessionRequest * request = &*requests.begin();
        request->NotifyFailure(error);
    }
}

void Manager::CancelSessionRequests(std::optional<uint8_t> bindingEntryId, std::optional<FabricIndex> fabricIndex, CHIP_ERROR error)
{
    SessionRequestList requests;
    DetachSessionRequests(requests, bindingEntryId, fabricIndex);
    FailSessionRequests(requests, error);
}

CHIP_ERROR Manager::Init(const ManagerInitParams & params)
{
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(params.mCASESessionManager != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(params.mFabricTable != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(params.mStorage != nullptr, CHIP_ERROR_INVALID_ARGUMENT);
    mInitParams = params;
    mBindingTable.SetPersistentStorage(params.mStorage);
    TEMPORARY_RETURN_IGNORED params.mFabricTable->AddFabricDelegate(this);

    CHIP_ERROR error = mBindingTable.LoadFromStorage();
    if (error != CHIP_NO_ERROR)
    {
        // This can happen during first boot of the device.
        ChipLogProgress(AppServer, "Cannot load binding table: %" CHIP_ERROR_FORMAT, error.Format());
    }
    else
    {
        // In case the application does not want the BindingManager to establish a CASE session
        // to the available bindings, it can be disabled by setting mEstablishConnectionOnInit
        // to false.
        if (params.mEstablishConnectionOnInit)
        {
            for (const TableEntry & entry : mBindingTable)
            {
                if (entry.type == MATTER_UNICAST_BINDING)
                {
                    // The CASE connection can also fail if the unicast peer is offline.
                    // There is recovery mechanism to retry connection on-demand so ignore error.
                    (void) UnicastBindingCreated(entry.fabricIndex, entry.nodeId);
                }
            }
        }
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR Manager::EstablishConnection(const ScopedNodeId & nodeId)
{
    VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mInitParams.mCASESessionManager != nullptr, CHIP_ERROR_INCORRECT_STATE);

    mLastSessionEstablishmentError = CHIP_NO_ERROR;
    auto * connectionCallback      = Platform::New<ConnectionCallback>(*this);
    VerifyOrReturnError(connectionCallback != nullptr, CHIP_ERROR_NO_MEMORY);

    mInitParams.mCASESessionManager->FindOrEstablishSession(nodeId, connectionCallback->GetOnDeviceConnected(),
                                                            connectionCallback->GetOnDeviceConnectionFailure());
    if (mLastSessionEstablishmentError == CHIP_ERROR_NO_MEMORY)
    {
        // Release the least recently used entry
        ScopedNodeId peerToRemove;
        if (mPendingNotificationMap.FindLRUConnectPeer(peerToRemove) == CHIP_NO_ERROR)
        {
            mPendingNotificationMap.RemoveAllEntriesForNode(peerToRemove);
            VerifyOrReturnError(!mIsShuttingDown, CHIP_ERROR_INCORRECT_STATE);

            // Now retry
            mLastSessionEstablishmentError = CHIP_NO_ERROR;
            // At this point connectionCallback is null since it deletes itself when the callback is called.
            connectionCallback = Platform::New<ConnectionCallback>(*this);
            VerifyOrReturnError(connectionCallback != nullptr, CHIP_ERROR_NO_MEMORY);
            mInitParams.mCASESessionManager->FindOrEstablishSession(nodeId, connectionCallback->GetOnDeviceConnected(),
                                                                    connectionCallback->GetOnDeviceConnectionFailure());
        }
    }
    return mLastSessionEstablishmentError;
}

void Manager::HandleDeviceConnected(Messaging::ExchangeManager & exchangeMgr, const SessionHandle & sessionHandle)
{
    for (auto it = mBindingTable.begin(); it != mBindingTable.end(); ++it)
    {
        VerifyOrReturn(!mIsShuttingDown);
        if (it->type != MATTER_UNICAST_BINDING || sessionHandle->GetPeer() != ScopedNodeId(it->nodeId, it->fabricIndex))
        {
            continue;
        }
        for (PendingNotificationEntry pending : mPendingNotificationMap)
        {
            if (pending.mBindingEntryId == it.GetIndex())
            {
                const TableEntry entry = *it;
                auto * context         = pending.mContext;
                context->IncrementConsumersNumber();
                mPendingNotificationMap.RemoveEntry(pending.mBindingEntryId);
                OperationalDeviceProxy device(&exchangeMgr, sessionHandle);
                mBoundDeviceChangedHandler(entry, &device, context->GetContext());
                context->DecrementConsumersNumber();
                break;
            }
        }
    }
}

void Manager::HandleDeviceConnectionFailure(const ScopedNodeId & peerId, CHIP_ERROR error)
{
    // Simply release the entry, the connection will be re-established as needed.
    ChipLogError(AppServer, "Failed to establish connection to node 0x" ChipLogFormatX64, ChipLogValueX64(peerId.GetNodeId()));
    mLastSessionEstablishmentError = error;
    // We don't release the entry when connection fails, because inside
    // BindingManager::EstablishConnection we may try again the connection.
    // TODO(#22173): The logic in there doesn't actually make any sense with how
    // mPendingNotificationMap and CASESessionManager are implemented today.
}

void Manager::OnFabricRemoved(const chip::FabricTable &, chip::FabricIndex fabricIndex)
{
    VerifyOrReturn(!mIsShuttingDown);
    VerifyOrDie(mInitParams.mCASESessionManager != nullptr);
    ScopedChange removing(mRemovingBindings, true);

    SessionRequestList requests;
    DetachSessionRequests(requests, std::nullopt, fabricIndex);
    auto failRequests = MakeDefer([this, &requests] { FailSessionRequests(requests, CHIP_ERROR_NOT_FOUND); });

    // Release callbacks must not interrupt persistent binding deletion.
    PendingNotificationContext * contexts[PendingNotificationMap::kMaxPendingNotifications];
    uint8_t count = 0;
    for (PendingNotificationEntry pending : mPendingNotificationMap)
    {
        if (mBindingTable.GetAt(pending.mBindingEntryId).fabricIndex == fabricIndex && pending.mContext != nullptr)
        {
            pending.mContext->IncrementConsumersNumber();
            contexts[count++] = pending.mContext;
        }
    }
    auto release = MakeDefer([&] {
        for (uint8_t i = 0; i < count; ++i)
        {
            contexts[i]->DecrementConsumersNumber();
        }
    });
    mPendingNotificationMap.RemoveAllEntriesForFabric(fabricIndex);
    auto it = mBindingTable.begin();
    while (it != mBindingTable.end())
    {
        if (it->fabricIndex == fabricIndex)
        {
            CHIP_ERROR err = mBindingTable.RemoveAt(it);
            LogErrorOnFailure(err);
            VerifyOrReturn(!mIsShuttingDown);
            VerifyOrReturn(err != CHIP_ERROR_INCORRECT_STATE && err != CHIP_ERROR_INVALID_ARGUMENT);
        }
        else
        {
            ++it;
        }
    }
    VerifyOrReturn(!mIsShuttingDown);
    mInitParams.mCASESessionManager->ReleaseSessionsForFabric(fabricIndex);
}

void Manager::FabricRemoved(FabricIndex fabricIndex)
{
    VerifyOrReturn(!mIsShuttingDown);
    VerifyOrDie(mInitParams.mCASESessionManager != nullptr);

    ScopedChange removing(mRemovingBindings, true);
    CancelSessionRequests(std::nullopt, fabricIndex, CHIP_ERROR_CANCELLED);
    VerifyOrReturn(!mIsShuttingDown);
    mPendingNotificationMap.RemoveAllEntriesForFabric(fabricIndex);
    VerifyOrReturn(!mIsShuttingDown);

    // TODO(#18436): NOC cluster should handle fabric removal without needing binding manager
    //               to execute such a release. Currently not done because paths were not tested.
    mInitParams.mCASESessionManager->ReleaseSessionsForFabric(fabricIndex);
}

CHIP_ERROR Manager::NotifyBoundClusterChanged(EndpointId endpoint, ClusterId cluster, void * context)
{
    VerifyOrReturnError(mInitParams.mFabricTable != nullptr && !mIsShuttingDown && !mRemovingBindings, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mBoundDeviceChangedHandler != nullptr, CHIP_ERROR_HANDLER_NOT_SET);

    auto * bindingContext = mPendingNotificationMap.NewPendingNotificationContext(context);
    VerifyOrReturnError(bindingContext != nullptr, CHIP_ERROR_NO_MEMORY);

    bindingContext->IncrementConsumersNumber();

    for (auto iter = mBindingTable.begin(); iter != mBindingTable.end() && !mIsShuttingDown; ++iter)
    {
        if (iter->local == endpoint && (iter->clusterId.value_or(cluster) == cluster))
        {
            if (iter->type == MATTER_UNICAST_BINDING)
            {
                CHIP_ERROR error = mPendingNotificationMap.AddPendingNotification(iter.GetIndex(), bindingContext);
                if (error == CHIP_NO_ERROR)
                {
                    error = EstablishConnection(ScopedNodeId(iter->nodeId, iter->fabricIndex));
                }
                // bindingContext owns the context at this point. Returning an error would make the caller
                // release the context a second time, so the failure is only logged.
                if (error != CHIP_NO_ERROR)
                {
                    ChipLogError(AppServer,
                                 "Failed to notify bound cluster change on endpoint %u, cluster " ChipLogFormatMEI
                                 " to node " ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                                 endpoint, ChipLogValueMEI(cluster), ChipLogValueX64(iter->nodeId), error.Format());
                }
            }
            else if (iter->type == MATTER_MULTICAST_BINDING)
            {
                mBoundDeviceChangedHandler(*iter, nullptr, bindingContext->GetContext());
            }
        }
    }

    bindingContext->DecrementConsumersNumber();

    return CHIP_NO_ERROR;
}

CHIP_ERROR Manager::AddBindingEntry(const Binding::TableEntry & entry)
{
    VerifyOrReturnError(!mIsShuttingDown && !mRemovingBindings, CHIP_ERROR_INCORRECT_STATE);
    CHIP_ERROR err = mBindingTable.Add(entry);
    if (err == CHIP_ERROR_NO_MEMORY)
    {
        return CHIP_IM_GLOBAL_STATUS(ResourceExhausted);
    }

    if (err != CHIP_NO_ERROR)
    {
        return err;
    }

    if (entry.type == Binding::MATTER_UNICAST_BINDING)
    {
        err = UnicastBindingCreated(entry.fabricIndex, entry.nodeId);
        if (err != CHIP_NO_ERROR)
        {
            // Unicast connection failure can happen if peer is offline. We'll retry connection on-demand.
            ChipLogError(
                Zcl, "Binding: Failed to create session for unicast binding to device " ChipLogFormatX64 ": %" CHIP_ERROR_FORMAT,
                ChipLogValueX64(entry.nodeId), err.Format());
        }
    }

    return CHIP_NO_ERROR;
}

} // namespace Binding

CHIP_ERROR AddBindingEntry(const Binding::TableEntry & entry)
{
    return Binding::Manager::GetInstance().AddBindingEntry(entry);
}

} // namespace Clusters
} // namespace app
} // namespace chip
