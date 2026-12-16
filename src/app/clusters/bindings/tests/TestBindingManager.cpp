/*
 *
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

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/clusters/bindings/BindingCluster.h>
#include <app/clusters/bindings/BindingManager.h>
#include <app/server-cluster/testing/ClusterTester.h>
#include <credentials/GroupDataProviderImpl.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/Resolver.h>
#include <lib/support/Defer.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <pw_unit_test/framework.h>

#include <optional>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

constexpr EndpointId kLocalEndpoint  = 1;
constexpr ClusterId kTestClusterId   = 0x0006;
constexpr FabricIndex kUnknownFabric = 200;

// The handlers are plain function pointers, so the observations are kept in file-scope state.
struct HandlerRecord
{
    int changedCount        = 0;
    int releaseCount        = 0;
    void * lastContext      = nullptr;
    void * lastReleased     = nullptr;
    bool lastPeerWasNullptr = false;
};

HandlerRecord gRecord;

void TestBoundDeviceChangedHandler(const Binding::TableEntry &, OperationalDeviceProxy * peer_device, void * context)
{
    gRecord.changedCount++;
    gRecord.lastContext        = context;
    gRecord.lastPeerWasNullptr = (peer_device == nullptr);
}

void TestContextReleaseHandler(void * context)
{
    gRecord.releaseCount++;
    gRecord.lastReleased = context;
}

/**
 * Fixture with a Binding::Manager initialized against a loopback messaging stack and a real
 * CASESessionManager. No peer is reachable, so unicast session setup never completes in these tests.
 */
class TestBindingManager : public chip::Testing::LoopbackMessagingContext
{
public:
    void SetUp() override
    {
        LoopbackMessagingContext::SetUp();
        VerifyOrReturn(!HasFailure());

        gRecord = HandlerRecord{};

        CASESessionManagerConfig config;
        config.sessionInitParams.sessionManager    = &GetSecureSessionManager();
        config.sessionInitParams.exchangeMgr       = &GetExchangeManager();
        config.sessionInitParams.fabricTable       = &GetFabricTable();
        config.sessionInitParams.groupDataProvider = &mGroupDataProvider;
        config.clientPool                          = &mCASEClientPool;
        config.sessionSetupPool                    = &mSessionSetupPool;
        ASSERT_EQ(mCASESessionManager.Init(&GetSystemLayer(), config), CHIP_NO_ERROR);

        mManager.RegisterBoundDeviceChangedHandler(TestBoundDeviceChangedHandler);
        mManager.RegisterBoundDeviceContextReleaseHandler(TestContextReleaseHandler);
        ASSERT_EQ(mManager.Init({ &GetFabricTable(), &mCASESessionManager, &mStorage, false /* establishConnectionOnInit */ }),
                  CHIP_NO_ERROR);
    }

    void TearDown() override
    {
        mManager.Shutdown();
        mCASESessionManager.Shutdown();
        LoopbackMessagingContext::TearDown();
    }

protected:
    TestPersistentStorageDelegate mStorage;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<2> mCASEClientPool;
    OperationalSessionSetupPool<2> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
    Binding::Manager mManager;
    int mContext = 0;
};

class PendingResolver : public Dnssd::Resolver
{
public:
    PendingResolver() : mPrevious(Dnssd::Resolver::Instance()) { Dnssd::Resolver::SetInstance(*this); }
    ~PendingResolver() override { Dnssd::Resolver::SetInstance(mPrevious); }
    CHIP_ERROR Init(Inet::EndPointManager<Inet::UDPEndPoint> *) override { return CHIP_NO_ERROR; }
    bool IsInitialized() override { return true; }
    void Shutdown() override {}
    void SetOperationalDelegate(Dnssd::OperationalResolveDelegate *) override {}
    CHIP_ERROR ResolveNodeId(const PeerId &) override
    {
        ++lookups;
        return CHIP_NO_ERROR;
    }
    void NodeIdResolutionNoLongerNeeded(const PeerId &) override {}
    CHIP_ERROR StartDiscovery(Dnssd::DiscoveryType, Dnssd::DiscoveryFilter, Dnssd::DiscoveryContext &) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
    CHIP_ERROR StopDiscovery(Dnssd::DiscoveryContext &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR ReconfirmRecord(const char *, Inet::IPAddress, Inet::InterfaceId) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    int lookups = 0;

private:
    Dnssd::Resolver & mPrevious;
};

struct ConnectionRecord
{
    int connected    = 0;
    int failed       = 0;
    CHIP_ERROR error = CHIP_NO_ERROR;
    static void Connected(void * context, Messaging::ExchangeManager &, const SessionHandle &)
    {
        ++static_cast<ConnectionRecord *>(context)->connected;
    }
    static void Failed(void * context, const ScopedNodeId &, CHIP_ERROR error)
    {
        auto & record = *static_cast<ConnectionRecord *>(context);
        ++record.failed;
        record.error = error;
    }
};

class TestSessionRequestDelegate : public Binding::SessionRequest::Delegate
{
public:
    using ReadyHandler   = void (*)(void *);
    using FailureHandler = void (*)(void *);

    void OnSessionReady(const Binding::TableEntry & binding, Messaging::ExchangeManager &, const SessionHandle &) override
    {
        ++readyCount;
        lastBinding     = binding;
        peerWasProvided = true;
        if (readyHandler != nullptr)
        {
            readyHandler(readyContext);
        }
    }

    void OnSessionFailure(const Binding::TableEntry & binding, CHIP_ERROR error) override
    {
        ++failureCount;
        lastBinding = binding;
        lastError   = error;
        if (failureHandler != nullptr)
        {
            failureHandler(failureContext);
        }
    }

    int readyCount       = 0;
    int failureCount     = 0;
    bool peerWasProvided = false;
    CHIP_ERROR lastError = CHIP_NO_ERROR;
    Binding::TableEntry lastBinding;
    ReadyHandler readyHandler     = nullptr;
    void * readyContext           = nullptr;
    FailureHandler failureHandler = nullptr;
    void * failureContext         = nullptr;
};

void DestroySessionRequest(void * context)
{
    static_cast<std::optional<Binding::SessionRequest> *>(context)->reset();
}

struct SessionRequestReuse
{
    Binding::Manager & manager;
    Binding::SessionRequest & request;
    uint8_t bindingEntryId;
    int calls                = 0;
    CHIP_ERROR connectResult = CHIP_NO_ERROR;
};

void ReuseSessionRequest(void * context)
{
    auto & reuse = *static_cast<SessionRequestReuse *>(context);
    if (reuse.calls++ == 0)
    {
        reuse.connectResult = reuse.manager.ConnectBinding(reuse.bindingEntryId, reuse.request);
    }
}

struct SessionRequestRetry
{
    Binding::Manager & manager;
    Binding::SessionRequest & request;
    uint8_t bindingEntryId;
    int failures             = 0;
    CHIP_ERROR connectResult = CHIP_NO_ERROR;
};

void RetrySessionRequest(void * context)
{
    auto & retry = *static_cast<SessionRequestRetry *>(context);
    if (retry.failures++ == 0)
    {
        retry.connectResult = retry.manager.ConnectBinding(retry.bindingEntryId, retry.request);
    }
}

struct FabricRemovalObservation
{
    Binding::Manager & manager;
    TestPersistentStorageDelegate & storage;
    size_t bindingTableSize       = 0;
    size_t storedTableSize        = 0;
    FabricIndex storedFabricIndex = 0;
    CHIP_ERROR storageReadError   = CHIP_NO_ERROR;
};

void ObserveFabricRemoval(void * context)
{
    auto & observation           = *static_cast<FabricRemovalObservation *>(context);
    observation.bindingTableSize = observation.manager.GetBindingTable().Size();

    Binding::Table stored;
    stored.SetPersistentStorage(&observation.storage);
    observation.storageReadError = stored.LoadFromStorage();
    if (observation.storageReadError == CHIP_NO_ERROR)
    {
        observation.storedTableSize = stored.Size();
        if (stored.Size() != 0)
        {
            observation.storedFabricIndex = stored.begin()->fabricIndex;
        }
    }
}

TEST_F(TestBindingManager, ShutdownBeforeInitIsFinal)
{
    Binding::Manager manager;
    manager.Shutdown();
    manager.Shutdown();
    EXPECT_EQ(manager.Init({ &GetFabricTable(), &mCASESessionManager, &mStorage, false }), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBindingManager, ConnectBindingCoexistsWithStateNotification)
{
    ExpireSessionBobToAlice();
    ExpireSessionAliceToBob();
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t bindingEntryId = mManager.GetBindingTable().begin().GetIndex();

    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext));
    TestSessionRequestDelegate delegate;
    Binding::SessionRequest request(delegate);
    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, request));
    ASSERT_TRUE(request.IsPending());

    auto * setup = mSessionSetupPool.FindSessionSetup(peer, false);
    ASSERT_NE(setup, nullptr);
    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(CreateCASESessionAliceToBob());
    setup->Connect(nullptr, static_cast<Callback::Callback<OnDeviceConnectionFailure> *>(nullptr));

    EXPECT_EQ(gRecord.changedCount, 1);
    EXPECT_EQ(delegate.readyCount, 1);
    EXPECT_EQ(delegate.failureCount, 0);
    EXPECT_TRUE(delegate.peerWasProvided);
    EXPECT_EQ(delegate.lastBinding.nodeId, peer.GetNodeId());
    EXPECT_FALSE(request.IsPending());
}

TEST_F(TestBindingManager, ConnectBindingCanBeReusedFromSynchronousReadyCallback)
{
    ExpireSessionBobToAlice();
    ExpireSessionAliceToBob();
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t bindingEntryId = mManager.GetBindingTable().begin().GetIndex();
    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(CreateCASESessionAliceToBob());

    TestSessionRequestDelegate delegate;
    Binding::SessionRequest request(delegate);
    SessionRequestReuse reuse{ mManager, request, bindingEntryId };
    delegate.readyHandler = ReuseSessionRequest;
    delegate.readyContext = &reuse;

    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, request));

    EXPECT_EQ(delegate.readyCount, 2);
    EXPECT_EQ(reuse.calls, 2);
    EXPECT_EQ(reuse.connectResult, CHIP_NO_ERROR);
    EXPECT_FALSE(request.IsPending());
}

TEST_F(TestBindingManager, SynchronousSessionFailureCanDestroyRequestFromCallback)
{
    ASSERT_SUCCESS(
        mManager.GetBindingTable().Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t bindingEntryId = mManager.GetBindingTable().begin().GetIndex();
    TestSessionRequestDelegate delegate;
    std::optional<Binding::SessionRequest> request;
    request.emplace(delegate);
    delegate.failureHandler = DestroySessionRequest;
    delegate.failureContext = &request;

    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, *request));

    EXPECT_FALSE(request.has_value());
    EXPECT_EQ(delegate.readyCount, 0);
    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_NE(delegate.lastError, CHIP_NO_ERROR);
}

TEST_F(TestBindingManager, SessionRequestRetryDuringSetupReleaseGetsNewSetup)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t bindingEntryId = mManager.GetBindingTable().begin().GetIndex();

    TestSessionRequestDelegate delegate;
    Binding::SessionRequest request(delegate);
    SessionRequestRetry retry{ mManager, request, bindingEntryId };
    delegate.failureHandler = RetrySessionRequest;
    delegate.failureContext = &retry;
    auto cleanup            = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, request));
    auto * releasingSetup = mSessionSetupPool.FindSessionSetup(peer, false);
    ASSERT_NE(releasingSetup, nullptr);
    ASSERT_EQ(resolver.lookups, 1);

    mCASESessionManager.ReleaseSession(peer);

    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(retry.connectResult, CHIP_NO_ERROR);
    ASSERT_TRUE(request.IsPending());
    auto * retriedSetup = mSessionSetupPool.FindSessionSetup(peer, false);
    ASSERT_NE(retriedSetup, nullptr);
    EXPECT_NE(retriedSetup, releasingSetup);
    EXPECT_EQ(resolver.lookups, 2);

    mSessionSetupPool.ReleaseAllSessionSetup();
    EXPECT_EQ(delegate.failureCount, 2);
    EXPECT_FALSE(request.IsPending());
}

TEST_F(TestBindingManager, ConnectBindingReportsSessionFailure)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    TestSessionRequestDelegate delegate;
    Binding::SessionRequest request(delegate);
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    ASSERT_SUCCESS(mManager.ConnectBinding(mManager.GetBindingTable().begin().GetIndex(), request));
    ASSERT_TRUE(request.IsPending());
    EXPECT_EQ(mManager.ConnectBinding(mManager.GetBindingTable().begin().GetIndex(), request), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_TRUE(request.IsPending());
    mSessionSetupPool.ReleaseAllSessionSetup();

    EXPECT_EQ(delegate.readyCount, 0);
    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(delegate.lastError, CHIP_ERROR_CANCELLED);
    EXPECT_FALSE(request.IsPending());
    EXPECT_EQ(delegate.lastBinding.nodeId, peer.GetNodeId());
}

TEST_F(TestBindingManager, CancelOrDestroySessionRequestSuppressesCallbacks)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t bindingEntryId = mManager.GetBindingTable().begin().GetIndex();
    TestSessionRequestDelegate cancelledDelegate;
    TestSessionRequestDelegate destroyedDelegate;
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    {
        Binding::SessionRequest request(cancelledDelegate);
        ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, request));
        ASSERT_TRUE(request.IsPending());
        request.Cancel();
        EXPECT_FALSE(request.IsPending());
    }
    {
        Binding::SessionRequest request(destroyedDelegate);
        ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, request));
        ASSERT_TRUE(request.IsPending());
    }
    mSessionSetupPool.ReleaseAllSessionSetup();

    EXPECT_EQ(cancelledDelegate.readyCount, 0);
    EXPECT_EQ(cancelledDelegate.failureCount, 0);
    EXPECT_EQ(destroyedDelegate.readyCount, 0);
    EXPECT_EQ(destroyedDelegate.failureCount, 0);
}

TEST_F(TestBindingManager, CancellingSessionRequestsReleasesSetupOnlyAfterLastRequester)
{
    PendingResolver resolver;
    const NodeId firstNode  = GetAliceFabric()->GetNodeId();
    const ScopedNodeId firstPeer(firstNode, GetBobFabricIndex());
    const ScopedNodeId secondPeer(firstNode + 1, GetBobFabricIndex());
    const ScopedNodeId thirdPeer(firstNode + 2, GetBobFabricIndex());

    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(firstPeer.GetFabricIndex(), firstPeer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t firstBindingId = mManager.GetBindingTable().begin().GetIndex();
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(secondPeer.GetFabricIndex(), secondPeer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t secondBindingId = mManager.GetBindingTable().begin().GetIndex();
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(thirdPeer.GetFabricIndex(), thirdPeer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t thirdBindingId = mManager.GetBindingTable().begin().GetIndex();

    TestSessionRequestDelegate firstDelegate;
    TestSessionRequestDelegate siblingDelegate;
    TestSessionRequestDelegate secondDelegate;
    TestSessionRequestDelegate thirdDelegate;
    Binding::SessionRequest firstRequest(firstDelegate);
    Binding::SessionRequest siblingRequest(siblingDelegate);
    Binding::SessionRequest secondRequest(secondDelegate);
    Binding::SessionRequest thirdRequest(thirdDelegate);

    ASSERT_SUCCESS(mManager.ConnectBinding(firstBindingId, firstRequest));
    ASSERT_SUCCESS(mManager.ConnectBinding(firstBindingId, siblingRequest));
    ASSERT_SUCCESS(mManager.ConnectBinding(secondBindingId, secondRequest));
    ASSERT_NE(mSessionSetupPool.FindSessionSetup(firstPeer, false), nullptr);
    ASSERT_NE(mSessionSetupPool.FindSessionSetup(secondPeer, false), nullptr);

    firstRequest.Cancel();
    EXPECT_NE(mSessionSetupPool.FindSessionSetup(firstPeer, false), nullptr);
    EXPECT_TRUE(siblingRequest.IsPending());

    siblingRequest.Cancel();
    EXPECT_EQ(mSessionSetupPool.FindSessionSetup(firstPeer, false), nullptr);

    EXPECT_EQ(mManager.ConnectBinding(thirdBindingId, thirdRequest), CHIP_NO_ERROR);
    EXPECT_TRUE(thirdRequest.IsPending());
    EXPECT_NE(mSessionSetupPool.FindSessionSetup(thirdPeer, false), nullptr);

    secondRequest.Cancel();
    thirdRequest.Cancel();
    EXPECT_EQ(firstDelegate.failureCount, 0);
    EXPECT_EQ(siblingDelegate.failureCount, 0);
}

TEST_F(TestBindingManager, ConnectBindingRejectsInactiveAndGroupEntries)
{
    ASSERT_SUCCESS(
        mManager.GetBindingTable().Add(Binding::TableEntry::ForGroup(GetBobFabricIndex(), 0x0102, kLocalEndpoint, kTestClusterId)));
    const uint8_t groupBindingId = mManager.GetBindingTable().begin().GetIndex();
    TestSessionRequestDelegate delegate;
    Binding::SessionRequest request(delegate);

    EXPECT_EQ(mManager.ConnectBinding(groupBindingId, request), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(mManager.ConnectBinding(UINT8_MAX, request), CHIP_ERROR_NOT_FOUND);
    EXPECT_FALSE(request.IsPending());
    EXPECT_EQ(delegate.readyCount, 0);
    EXPECT_EQ(delegate.failureCount, 0);
}

TEST_F(TestBindingManager, BindingRemovalCancelsSessionRequests)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    const ScopedNodeId unrelatedPeer(GetBobFabric()->GetNodeId(), GetAliceFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(Binding::TableEntry::ForNode(
        unrelatedPeer.GetFabricIndex(), unrelatedPeer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    auto iter          = mManager.GetBindingTable().begin();
    auto unrelatedIter = iter;
    ++unrelatedIter;
    ASSERT_NE(iter, mManager.GetBindingTable().end());
    ASSERT_NE(unrelatedIter, mManager.GetBindingTable().end());
    const uint8_t bindingEntryId          = iter.GetIndex();
    const uint8_t unrelatedBindingEntryId = unrelatedIter.GetIndex();
    TestSessionRequestDelegate delegate;
    TestSessionRequestDelegate unrelatedDelegate;
    Binding::SessionRequest request(delegate);
    Binding::SessionRequest unrelatedRequest(unrelatedDelegate);
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, request));
    ASSERT_SUCCESS(mManager.ConnectBinding(unrelatedBindingEntryId, unrelatedRequest));
    ASSERT_SUCCESS(mManager.UnicastBindingRemoved(bindingEntryId));
    ASSERT_SUCCESS(mManager.GetBindingTable().RemoveAt(iter));

    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_FALSE(request.IsPending());
    EXPECT_EQ(unrelatedDelegate.failureCount, 0);
    EXPECT_TRUE(unrelatedRequest.IsPending());

    mSessionSetupPool.ReleaseAllSessionSetup();

    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(delegate.lastError, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(unrelatedDelegate.failureCount, 1);
    EXPECT_FALSE(unrelatedRequest.IsPending());
}

TEST_F(TestBindingManager, FabricRemovalCancelsSessionRequests)
{
    const FabricIndex fabricIndex = GetBobFabricIndex();
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), fabricIndex);
    const ScopedNodeId unrelatedPeer(GetBobFabric()->GetNodeId(), GetAliceFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(Binding::TableEntry::ForNode(
        unrelatedPeer.GetFabricIndex(), unrelatedPeer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    FabricRemovalObservation observation{ mManager, mStorage };
    TestSessionRequestDelegate delegate;
    TestSessionRequestDelegate unrelatedDelegate;
    delegate.failureHandler = ObserveFabricRemoval;
    delegate.failureContext = &observation;
    Binding::SessionRequest request(delegate);
    Binding::SessionRequest unrelatedRequest(unrelatedDelegate);
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    auto iter          = mManager.GetBindingTable().begin();
    auto unrelatedIter = iter;
    ++unrelatedIter;
    ASSERT_NE(iter, mManager.GetBindingTable().end());
    ASSERT_NE(unrelatedIter, mManager.GetBindingTable().end());
    ASSERT_SUCCESS(mManager.ConnectBinding(iter.GetIndex(), request));
    ASSERT_SUCCESS(mManager.ConnectBinding(unrelatedIter.GetIndex(), unrelatedRequest));
    static_cast<FabricTable::Delegate &>(mManager).OnFabricRemoved(GetFabricTable(), fabricIndex);

    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(delegate.lastError, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(delegate.lastBinding.nodeId, GetAliceFabric()->GetNodeId());
    EXPECT_FALSE(request.IsPending());
    EXPECT_EQ(observation.bindingTableSize, 1u);
    EXPECT_EQ(observation.storageReadError, CHIP_NO_ERROR);
    EXPECT_EQ(observation.storedTableSize, 1u);
    EXPECT_EQ(observation.storedFabricIndex, GetAliceFabricIndex());
    EXPECT_EQ(mManager.GetBindingTable().Size(), 1u);
    EXPECT_EQ(unrelatedDelegate.failureCount, 0);
    EXPECT_TRUE(unrelatedRequest.IsPending());

    mSessionSetupPool.ReleaseAllSessionSetup();
    EXPECT_EQ(unrelatedDelegate.failureCount, 1);
    EXPECT_FALSE(unrelatedRequest.IsPending());
}

TEST_F(TestBindingManager, FabricRemovedCancelsSessionRequestsWithoutDeletingBindings)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    const ScopedNodeId unrelatedPeer(GetBobFabric()->GetNodeId(), GetAliceFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(Binding::TableEntry::ForNode(
        unrelatedPeer.GetFabricIndex(), unrelatedPeer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    TestSessionRequestDelegate delegate;
    TestSessionRequestDelegate unrelatedDelegate;
    Binding::SessionRequest request(delegate);
    Binding::SessionRequest unrelatedRequest(unrelatedDelegate);
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    auto iter          = mManager.GetBindingTable().begin();
    auto unrelatedIter = iter;
    ++unrelatedIter;
    ASSERT_NE(iter, mManager.GetBindingTable().end());
    ASSERT_NE(unrelatedIter, mManager.GetBindingTable().end());
    ASSERT_SUCCESS(mManager.ConnectBinding(iter.GetIndex(), request));
    ASSERT_SUCCESS(mManager.ConnectBinding(unrelatedIter.GetIndex(), unrelatedRequest));
    mManager.FabricRemoved(peer.GetFabricIndex());

    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(delegate.lastError, CHIP_ERROR_CANCELLED);
    EXPECT_FALSE(request.IsPending());
    EXPECT_EQ(mManager.GetBindingTable().Size(), 2u);
    EXPECT_EQ(unrelatedDelegate.failureCount, 0);
    EXPECT_TRUE(unrelatedRequest.IsPending());
    mSessionSetupPool.ReleaseAllSessionSetup();
    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(unrelatedDelegate.failureCount, 1);
    EXPECT_FALSE(unrelatedRequest.IsPending());
}

TEST_F(TestBindingManager, ShutdownCancelsSessionRequests)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    TestSessionRequestDelegate delegate;
    Binding::SessionRequest request(delegate);
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    ASSERT_SUCCESS(mManager.ConnectBinding(mManager.GetBindingTable().begin().GetIndex(), request));
    ASSERT_TRUE(request.IsPending());
    mManager.Shutdown();

    EXPECT_EQ(delegate.failureCount, 1);
    EXPECT_EQ(delegate.lastError, CHIP_ERROR_CANCELLED);
    EXPECT_FALSE(request.IsPending());
    mSessionSetupPool.ReleaseAllSessionSetup();
    EXPECT_EQ(delegate.failureCount, 1);
}

TEST_F(TestBindingManager, FailureCallbackCanDestroySiblingRequest)
{
    PendingResolver resolver;
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    const uint8_t bindingEntryId = mManager.GetBindingTable().begin().GetIndex();
    TestSessionRequestDelegate firstDelegate;
    TestSessionRequestDelegate siblingDelegate;
    std::optional<Binding::SessionRequest> siblingRequest;
    siblingRequest.emplace(siblingDelegate);
    firstDelegate.failureHandler = DestroySessionRequest;
    firstDelegate.failureContext = &siblingRequest;
    Binding::SessionRequest firstRequest(firstDelegate);
    auto cleanup = MakeDefer([&] { mSessionSetupPool.ReleaseAllSessionSetup(); });

    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, firstRequest));
    ASSERT_SUCCESS(mManager.ConnectBinding(bindingEntryId, *siblingRequest));
    ASSERT_TRUE(firstRequest.IsPending());
    ASSERT_TRUE(siblingRequest->IsPending());

    ASSERT_SUCCESS(mManager.UnicastBindingRemoved(bindingEntryId));

    EXPECT_EQ(firstDelegate.failureCount, 1);
    EXPECT_EQ(firstDelegate.lastError, CHIP_ERROR_CANCELLED);
    EXPECT_FALSE(siblingRequest.has_value());
    EXPECT_EQ(siblingDelegate.failureCount, 0);
    EXPECT_FALSE(firstRequest.IsPending());
    mSessionSetupPool.ReleaseAllSessionSetup();
    EXPECT_EQ(firstDelegate.failureCount, 1);
}

TEST_F(TestBindingManager, ShutdownUnregistersFabricDelegateAndAllowsDependenciesToBeDestroyed)
{
    auto manager = Platform::MakeUnique<Binding::Manager>();
    ASSERT_NE(manager, nullptr);
    {
        FabricTable fabrics;
        FabricTable::Delegate observer;
        auto cleanup = MakeDefer([&] {
            manager->Shutdown();
            fabrics.RemoveFabricDelegate(&observer);
        });
        ASSERT_SUCCESS(manager->Init({ &fabrics, &mCASESessionManager, &mStorage, false }));
        ASSERT_SUCCESS(fabrics.AddFabricDelegate(&observer));
        ASSERT_EQ(observer.next, manager.get());
        manager->Shutdown();
        EXPECT_EQ(observer.next, nullptr);
        fabrics.RemoveFabricDelegate(&observer);
    }
    manager->Shutdown();
    manager.reset();
}

TEST_F(TestBindingManager, SharedCaseSetupCanCompleteAfterShutdownOrDestruction)
{
    for (bool explicitShutdown : { false, true })
    {
        for (bool succeed : { false, true })
        {
            ExpireSessionBobToAlice();
            ExpireSessionAliceToBob();
            PendingResolver resolver;
            TestPersistentStorageDelegate storage;
            const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
            auto manager = Platform::MakeUnique<Binding::Manager>();
            ASSERT_NE(manager, nullptr);
            auto cleanup = MakeDefer([&] {
                if (manager != nullptr)
                {
                    manager.reset();
                }
                mSessionSetupPool.ReleaseAllSessionSetup();
            });
            ASSERT_SUCCESS(manager->Init({ &GetFabricTable(), &mCASESessionManager, &storage, false }));
            manager->RegisterBoundDeviceChangedHandler(TestBoundDeviceChangedHandler);
            manager->RegisterBoundDeviceContextReleaseHandler(TestContextReleaseHandler);
            ASSERT_SUCCESS(manager->GetBindingTable().Add(
                Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
            const int releasedBefore = gRecord.releaseCount;
            ASSERT_SUCCESS(manager->NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext));
            ASSERT_SUCCESS(manager->UnicastBindingCreated(peer.GetFabricIndex(), peer.GetNodeId()));
            ASSERT_SUCCESS(manager->UnicastBindingCreated(peer.GetFabricIndex(), peer.GetNodeId()));
            ASSERT_NE(mSessionSetupPool.FindSessionSetup(peer, false), nullptr);
            EXPECT_EQ(resolver.lookups, 1);

            ConnectionRecord record;
            Callback::Callback<OnDeviceConnected> connected(ConnectionRecord::Connected, &record);
            Callback::Callback<OnDeviceConnectionFailure> failed(ConnectionRecord::Failed, &record);
            mCASESessionManager.FindOrEstablishSession(peer, &connected, &failed);
            EXPECT_EQ(record.connected, 0);
            EXPECT_EQ(record.failed, 0);
            if (explicitShutdown)
            {
                manager->Shutdown();
                manager->Shutdown();
                EXPECT_EQ(gRecord.releaseCount, releasedBefore + 1);
                EXPECT_EQ(manager->NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext),
                          CHIP_ERROR_INCORRECT_STATE);
            }
            manager.reset();
            EXPECT_EQ(gRecord.releaseCount, releasedBefore + 1);
            auto * setup = mSessionSetupPool.FindSessionSetup(peer, false);
            ASSERT_NE(setup, nullptr);
            if (succeed)
            {
                ExpireSessionBobToAlice();
                ExpireSessionAliceToBob();
                ASSERT_SUCCESS(CreateCASESessionBobToAlice());
                ASSERT_SUCCESS(CreateCASESessionAliceToBob());
                setup->Connect(nullptr, static_cast<Callback::Callback<OnDeviceConnectionFailure> *>(nullptr));
                EXPECT_EQ(record.connected, 1);
                EXPECT_EQ(record.failed, 0);
            }
            else
            {
                // Releasing an unfinished setup reports cancellation to its remaining owner.
                mSessionSetupPool.ReleaseAllSessionSetup();
                EXPECT_EQ(record.connected, 0);
                EXPECT_EQ(record.failed, 1);
                EXPECT_EQ(record.error, CHIP_ERROR_CANCELLED);
            }
            EXPECT_EQ(mSessionSetupPool.FindSessionSetup(peer, false), nullptr);
            EXPECT_EQ(gRecord.changedCount, 0);
            EXPECT_EQ(gRecord.releaseCount, releasedBefore + 1);
        }
    }
}

TEST_F(TestBindingManager, TeardownRejectsCaseRequestsFromContextRelease)
{
    PendingResolver resolver;
    TestPersistentStorageDelegate storage;
    struct Record
    {
        Binding::Manager * manager;
        ScopedNodeId peer;
        int releases         = 0;
        CHIP_ERROR admission = CHIP_NO_ERROR;
    } record{ nullptr, ScopedNodeId(GetAliceFabric()->GetNodeId(), GetBobFabricIndex()) };
    auto local = Platform::MakeUnique<Binding::Manager>();
    ASSERT_NE(local, nullptr);
    ASSERT_SUCCESS(local->Init({ &GetFabricTable(), &mCASESessionManager, &storage, false }));
    record.manager = local.get();
    auto cleanup   = MakeDefer([&] {
        if (local != nullptr)
        {
            local.reset();
        }
        mSessionSetupPool.ReleaseAllSessionSetup();
    });
    local->RegisterBoundDeviceChangedHandler(TestBoundDeviceChangedHandler);
    local->RegisterBoundDeviceContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.releases;
        result.admission = result.manager->UnicastBindingCreated(result.peer.GetFabricIndex(), result.peer.GetNodeId());
    });
    ASSERT_SUCCESS(local->GetBindingTable().Add(
        Binding::TableEntry::ForNode(record.peer.GetFabricIndex(), record.peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(local->NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    local.reset();
    EXPECT_EQ(record.releases, 1);
    EXPECT_EQ(record.admission, CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBindingManager, FabricRemovalDiscardsQueuedNotificationsAndRejectsReentrantSubmissions)
{
    struct Record
    {
        Binding::Manager & manager;
        int releases         = 0;
        CHIP_ERROR admission = CHIP_NO_ERROR;
    } record{ mManager };
    auto cleanup = MakeDefer([&] { mManager.Shutdown(); });
    mManager.RegisterBoundDeviceContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.releases;
        result.admission = result.manager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, context);
    });
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x5678, kLocalEndpoint, 3, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    EXPECT_EQ(record.releases, 0);
    static_cast<FabricTable::Delegate &>(mManager).OnFabricRemoved(GetFabricTable(), kUnknownFabric);
    EXPECT_EQ(record.releases, 1);
    EXPECT_EQ(record.admission, CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(table.begin(), table.end());
    mManager.Shutdown();
    EXPECT_EQ(record.releases, 1);
}

TEST_F(TestBindingManager, FabricRemovalPersistsDeletionBeforeReleaseCallbackShutdown)
{
    constexpr FabricIndex kOtherFabric = kUnknownFabric - 1;
    struct Record
    {
        Binding::Manager & manager;
        TestPersistentStorageDelegate & storage;
        int released = 0;
    } record{ mManager, mStorage };
    auto cleanup = MakeDefer([&] { mManager.Shutdown(); });
    mManager.RegisterBoundDeviceContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.released;
        EXPECT_EQ(result.manager.GetBindingTable().Size(), 1u);
        Binding::Table stored;
        stored.SetPersistentStorage(&result.storage);
        EXPECT_SUCCESS(stored.LoadFromStorage());
        EXPECT_EQ(stored.Size(), 1u);
        EXPECT_EQ(result.manager.AddBindingEntry(Binding::TableEntry::ForGroup(kUnknownFabric, 3, kLocalEndpoint, kTestClusterId)),
                  CHIP_ERROR_INCORRECT_STATE);
        result.manager.Shutdown();
    });
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x5678, kLocalEndpoint, 3, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForGroup(kUnknownFabric, 1, kLocalEndpoint, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForGroup(kOtherFabric, 2, kLocalEndpoint, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    EXPECT_EQ(record.released, 0);
    static_cast<FabricTable::Delegate &>(mManager).OnFabricRemoved(GetFabricTable(), kUnknownFabric);
    EXPECT_EQ(record.released, 1);
    ASSERT_EQ(table.Size(), 1u);
    EXPECT_EQ(table.begin()->fabricIndex, kOtherFabric);
    Binding::Table stored;
    stored.SetPersistentStorage(&mStorage);
    ASSERT_SUCCESS(stored.LoadFromStorage());
    ASSERT_EQ(stored.Size(), 1u);
    EXPECT_EQ(stored.begin()->fabricIndex, kOtherFabric);
    EXPECT_EQ(stored.begin()->groupId, 2);
    mManager.Shutdown();
    EXPECT_EQ(record.released, 1);
}

TEST_F(TestBindingManager, FabricRemovalStopsWhenTableListenerShutsDownManager)
{
    for (const auto bindingCount : { 1u, 2u })
    {
        gRecord = HandlerRecord{};
        Binding::Manager manager;
        ASSERT_SUCCESS(manager.Init({ &GetFabricTable(), &mCASESessionManager, &mStorage, false }));
        auto cleanup = MakeDefer([&] { manager.Shutdown(); });
        manager.RegisterBoundDeviceChangedHandler(TestBoundDeviceChangedHandler);
        manager.RegisterBoundDeviceContextReleaseHandler(TestContextReleaseHandler);
        auto & table = manager.GetBindingTable();
        for (auto i = 0u; i < bindingCount; ++i)
        {
            ASSERT_SUCCESS(
                table.Add(Binding::TableEntry::ForNode(kUnknownFabric, NodeId{ 0x1234 } + i, kLocalEndpoint, 2, kTestClusterId)));
        }
        ASSERT_SUCCESS(manager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext));
        EXPECT_EQ(gRecord.releaseCount, 0);

        class ShutdownListener : public Binding::Table::Listener
        {
        public:
            explicit ShutdownListener(Binding::Manager & bindingManager) : mManager(bindingManager) {}
            void OnBindingsChanged(EndpointId) override
            {
                ++calls;
                mManager.Shutdown();
                EXPECT_EQ(gRecord.releaseCount, 0);
            }
            int calls = 0;

        private:
            Binding::Manager & mManager;
        } listener(manager);
        table.AddListener(listener);

        static_cast<FabricTable::Delegate &>(manager).OnFabricRemoved(GetFabricTable(), kUnknownFabric);

        EXPECT_EQ(listener.calls, 1);
        EXPECT_EQ(table.Size(), bindingCount - 1);
        EXPECT_EQ(gRecord.releaseCount, 1);
        Binding::Table stored;
        stored.SetPersistentStorage(&mStorage);
        ASSERT_SUCCESS(stored.LoadFromStorage());
        EXPECT_EQ(stored.Size(), bindingCount - 1);
        manager.Shutdown();
        EXPECT_EQ(gRecord.releaseCount, 1);
    }
}

TEST_F(TestBindingManager, FabricRemovalStopsWhenStorageIsUnavailable)
{
    auto & table       = mManager.GetBindingTable();
    const auto binding = Binding::TableEntry::ForGroup(kUnknownFabric, 1, kLocalEndpoint, kTestClusterId);
    ASSERT_SUCCESS(table.Add(binding));
    table.SetPersistentStorage(nullptr);

    static_cast<FabricTable::Delegate &>(mManager).OnFabricRemoved(GetFabricTable(), kUnknownFabric);

    ASSERT_EQ(table.Size(), 1u);
    EXPECT_EQ(*table.begin(), binding);
    Binding::Table stored;
    stored.SetPersistentStorage(&mStorage);
    ASSERT_SUCCESS(stored.LoadFromStorage());
    ASSERT_EQ(stored.Size(), 1u);
    EXPECT_EQ(*stored.begin(), binding);
}

TEST_F(TestBindingManager, ShutdownRejectsRequestsFromReleaseCallbacks)
{
    struct Record
    {
        Binding::Manager & manager;
        int releases = 0;
    } record{ mManager };
    auto cleanup = MakeDefer([&] { mManager.Shutdown(); });
    mManager.RegisterBoundDeviceContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.releases;
        result.manager.Shutdown();
        EXPECT_EQ(result.manager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, context), CHIP_ERROR_INCORRECT_STATE);
        EXPECT_EQ(result.manager.UnicastBindingCreated(kUnknownFabric, 0x1234), CHIP_ERROR_INCORRECT_STATE);
        EXPECT_EQ(result.manager.AddBindingEntry(Binding::TableEntry::ForGroup(kUnknownFabric, 1, kLocalEndpoint, kTestClusterId)),
                  CHIP_ERROR_INCORRECT_STATE);
    });
    ASSERT_SUCCESS(
        mManager.GetBindingTable().Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    mManager.Shutdown();
    mManager.Shutdown();
    EXPECT_EQ(record.releases, 1);
}

TEST_F(TestBindingManager, ReplaceAllStopsIfNotificationReleaseShutsDownTheManager)
{
    struct Record
    {
        Binding::Manager & manager;
        int released = 0;
    } record{ mManager };
    auto cleanup = MakeDefer([&] { mManager.Shutdown(); });
    mManager.RegisterBoundDeviceContextReleaseHandler([](void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.released;
        result.manager.Shutdown();
    });
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    EXPECT_EQ(record.released, 0);

    BindingCluster cluster(
        BindingCluster::Context{ .bindingTable = table, .bindingManager = mManager, .platformManager = DeviceLayer::PlatformMgr() },
        kLocalEndpoint);
    chip::Testing::ClusterTester tester(cluster);
    tester.GetCommandHandler().SetFabricIndex(kUnknownFabric);
    const app::DataModel::List<const TargetStructType> bindings;
    EXPECT_EQ(tester.WriteAttribute(Binding::Attributes::Binding::Id, bindings, chip::Testing::ListWritingPattern::ReplaceAll)
                  .GetUnderlyingError(),
              CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(record.released, 1);
    ASSERT_EQ(table.Size(), 1u);
    EXPECT_EQ(table.begin()->nodeId, 0x1234u);
    Binding::Table stored;
    stored.SetPersistentStorage(&mStorage);
    ASSERT_SUCCESS(stored.LoadFromStorage());
    ASSERT_EQ(stored.Size(), 1u);
    EXPECT_EQ(stored.begin()->nodeId, 0x1234u);
    mManager.Shutdown();
    EXPECT_EQ(record.released, 1);
}

TEST_F(TestBindingManager, ShutdownDuringDeliveryKeepsTheCurrentContextAlive)
{
    struct Record
    {
        Binding::Manager & manager;
        int changed  = 0;
        int released = 0;
    } record{ mManager };
    auto cleanup = MakeDefer([&] { mManager.Shutdown(); });
    mManager.RegisterBoundDeviceChangedHandler([](const Binding::TableEntry &, OperationalDeviceProxy *, void * context) {
        auto & result = *static_cast<Record *>(context);
        ++result.changed;
        result.manager.Shutdown();
        EXPECT_EQ(result.released, 0);
    });
    mManager.RegisterBoundDeviceContextReleaseHandler([](void * context) { ++static_cast<Record *>(context)->released; });
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(
        mManager.GetBindingTable().Add(Binding::TableEntry::ForGroup(GetBobFabricIndex(), 1, kLocalEndpoint, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    EXPECT_EQ(record.changed, 1);
    EXPECT_EQ(record.released, 1);
}

TEST_F(TestBindingManager, ShutdownDuringAsynchronousDeliveryKeepsTheCurrentContextAlive)
{
    ExpireSessionBobToAlice();
    ExpireSessionAliceToBob();
    PendingResolver resolver;
    struct Record
    {
        Binding::Manager & manager;
        int changed  = 0;
        int released = 0;
    } record{ mManager };
    auto cleanup = MakeDefer([&] {
        mManager.Shutdown();
        mSessionSetupPool.ReleaseAllSessionSetup();
    });
    mManager.RegisterBoundDeviceChangedHandler([](const Binding::TableEntry &, OperationalDeviceProxy * device, void * context) {
        auto & result = *static_cast<Record *>(context);
        ASSERT_NE(device, nullptr);
        ++result.changed;
        EXPECT_EQ(result.released, 0);
        result.manager.Shutdown();
        EXPECT_EQ(result.released, 0);
    });
    mManager.RegisterBoundDeviceContextReleaseHandler([](void * context) { ++static_cast<Record *>(context)->released; });
    const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
    ASSERT_SUCCESS(mManager.GetBindingTable().Add(
        Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &record));
    EXPECT_EQ(record.changed, 0);
    EXPECT_EQ(record.released, 0);
    EXPECT_EQ(resolver.lookups, 1);
    auto * setup = mSessionSetupPool.FindSessionSetup(peer, false);
    ASSERT_NE(setup, nullptr);
    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(CreateCASESessionAliceToBob());
    setup->Connect(nullptr, static_cast<Callback::Callback<OnDeviceConnectionFailure> *>(nullptr));
    EXPECT_EQ(record.changed, 1);
    EXPECT_EQ(record.released, 1);
    mManager.Shutdown();
    EXPECT_EQ(record.released, 1);
}

TEST_F(TestBindingManager, NotInitializedDoesNotTakeContext)
{
    Binding::Manager manager;
    manager.RegisterBoundDeviceChangedHandler(TestBoundDeviceChangedHandler);
    manager.RegisterBoundDeviceContextReleaseHandler(TestContextReleaseHandler);

    EXPECT_EQ(manager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(gRecord.changedCount, 0);
    EXPECT_EQ(gRecord.releaseCount, 0);
}

TEST_F(TestBindingManager, MissingChangedHandlerDoesNotTakeContext)
{
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0101, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);
    mManager.RegisterBoundDeviceChangedHandler(nullptr);

    EXPECT_EQ(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_ERROR_HANDLER_NOT_SET);
    EXPECT_EQ(gRecord.changedCount, 0);
    EXPECT_EQ(gRecord.releaseCount, 0);
}

TEST_F(TestBindingManager, NoMatchingBindingReleasesContextBeforeReturning)
{
    EXPECT_EQ(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.changedCount, 0);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &mContext);
}

TEST_F(TestBindingManager, GroupBindingIsNotifiedAndContextReleasedOnce)
{
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0101, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);

    EXPECT_EQ(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.changedCount, 1);
    EXPECT_EQ(gRecord.lastContext, &mContext);
    EXPECT_TRUE(gRecord.lastPeerWasNullptr);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &mContext);
}

// Session setup to a binding on an unknown fabric fails synchronously after the notification was queued.
// The manager has taken the context at that point, so it must report success and release the context
// exactly once, when the queued notification is dropped.
TEST_F(TestBindingManager, SessionSetupFailureAfterQueueingKeepsContextOwnedByManager)
{
    ASSERT_EQ(GetFabricTable().FindFabricWithIndex(kUnknownFabric), nullptr);
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForNode(kUnknownFabric, 0x1234 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mManager.GetBindingTable().begin().GetIndex();

    EXPECT_EQ(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.changedCount, 0);
    EXPECT_EQ(gRecord.releaseCount, 0);

    EXPECT_EQ(mManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.changedCount, 0);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &mContext);
}

TEST_F(TestBindingManager, MixedBindingsReleaseContextOnceAllConsumersAreDone)
{
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0101, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForNode(kUnknownFabric, 0x1234 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);

    EXPECT_EQ(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.changedCount, 1);
    EXPECT_EQ(gRecord.releaseCount, 0);

    mManager.FabricRemoved(kUnknownFabric);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &mContext);
}

// A unicast binding whose session setup fails synchronously must not stop the notification of the
// bindings that follow it in the table.
TEST_F(TestBindingManager, SessionSetupFailureDoesNotSkipLaterBindings)
{
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForNode(kUnknownFabric, 0x1234 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForNode(kUnknownFabric, 0x5678 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mManager.GetBindingTable().Add(
                  Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0101, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);

    auto iter                        = mManager.GetBindingTable().begin();
    const uint8_t firstUnicastIndex  = iter.GetIndex();
    const uint8_t secondUnicastIndex = (++iter).GetIndex();

    EXPECT_EQ(mManager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, &mContext), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.changedCount, 1);
    EXPECT_TRUE(gRecord.lastPeerWasNullptr);
    EXPECT_EQ(gRecord.releaseCount, 0);

    // Both unicast notifications were queued, so the context is released only after both are removed.
    EXPECT_EQ(mManager.UnicastBindingRemoved(firstUnicastIndex), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.releaseCount, 0);
    EXPECT_EQ(mManager.UnicastBindingRemoved(secondUnicastIndex), CHIP_NO_ERROR);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &mContext);
}

TEST_F(TestBindingManager, OnFabricRemovedNotifiesBindingClustersForAffectedEndpoints)
{
    constexpr EndpointId kOtherEndpoint = 2;
    const ConcreteClusterPath path1(kLocalEndpoint, Binding::Id);
    const ConcreteClusterPath path2(kOtherEndpoint, Binding::Id);

    Binding::Table & table = mManager.GetBindingTable();
    BindingCluster cluster1(
        BindingCluster::Context{ .bindingTable = table, .bindingManager = mManager, .platformManager = DeviceLayer::PlatformMgr() },
        kLocalEndpoint);
    BindingCluster cluster2(
        BindingCluster::Context{ .bindingTable = table, .bindingManager = mManager, .platformManager = DeviceLayer::PlatformMgr() },
        kOtherEndpoint);

    chip::Testing::ClusterTester tester1(cluster1);
    chip::Testing::ClusterTester tester2(cluster2);
    ASSERT_SUCCESS(cluster1.Startup(tester1.GetServerClusterContext()));
    ASSERT_SUCCESS(cluster2.Startup(tester2.GetServerClusterContext()));

    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0101, kLocalEndpoint, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForGroup(GetBobFabricIndex(), 0x0102, kOtherEndpoint, kTestClusterId)));

    FabricTable::Delegate & fabricDelegate = mManager;

    // Removing a fabric with no bindings must not notify any cluster.
    tester1.GetDirtyList().clear();
    tester2.GetDirtyList().clear();
    DataVersion version1Before = cluster1.GetDataVersion(path1);
    DataVersion version2Before = cluster2.GetDataVersion(path2);

    fabricDelegate.OnFabricRemoved(GetFabricTable(), kUnknownFabric);
    EXPECT_TRUE(tester1.GetDirtyList().empty());
    EXPECT_EQ(cluster1.GetDataVersion(path1), version1Before);
    EXPECT_TRUE(tester2.GetDirtyList().empty());
    EXPECT_EQ(cluster2.GetDataVersion(path2), version2Before);
    EXPECT_EQ(table.Size(), 2u);

    // Removing Alice's fabric removes only Alice's entry and notifies only endpoint 1.
    fabricDelegate.OnFabricRemoved(GetFabricTable(), GetAliceFabricIndex());
    EXPECT_TRUE(tester1.IsAttributeDirty(Binding::Attributes::Binding::Id));
    EXPECT_NE(cluster1.GetDataVersion(path1), version1Before);
    EXPECT_TRUE(tester2.GetDirtyList().empty());
    EXPECT_EQ(cluster2.GetDataVersion(path2), version2Before);
    ASSERT_EQ(table.Size(), 1u);
    EXPECT_EQ(table.begin()->fabricIndex, GetBobFabricIndex());

    cluster1.Shutdown(ClusterShutdownType::kClusterShutdown);
    cluster2.Shutdown(ClusterShutdownType::kClusterShutdown);
}

} // namespace
