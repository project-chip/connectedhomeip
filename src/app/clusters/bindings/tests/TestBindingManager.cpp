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

class GatedSessionSetupPool : public OperationalSessionSetupPool<2>
{
public:
    int allocationsToFail = 0;
    int allocations       = 0;

    OperationalSessionSetup * Allocate(const CASEClientInitParams & params, CASEClientPoolDelegate * clients, ScopedNodeId peer,
                                       OperationalSessionReleaseDelegate * delegate) override
    {
        ++allocations;
        if (allocationsToFail > 0)
        {
            --allocationsToFail;
            return nullptr;
        }
        return OperationalSessionSetupPool<2>::Allocate(params, clients, peer, delegate);
    }
};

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
    GatedSessionSetupPool mSessionSetupPool;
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

TEST_F(TestBindingManager, ShutdownCancelsPendingWorkOnceAndRejectsReentrantSubmissions)
{
    PendingResolver resolver;
    const ScopedNodeId peer(0x1234, GetBobFabricIndex());
    struct Record
    {
        Binding::Manager & manager;
        ScopedNodeId peer;
        int failures = 0;
        int releases = 0;

        static void Failed(const Binding::TableEntry & binding, void * context, CHIP_ERROR error)
        {
            auto & record = *static_cast<Record *>(context);
            ++record.failures;
            EXPECT_EQ(error, CHIP_ERROR_CANCELLED);
            EXPECT_EQ(binding.nodeId, record.peer.GetNodeId());
            record.manager.Shutdown();
            EXPECT_EQ(record.manager.DispatchCommand(kLocalEndpoint, kTestClusterId, context, Failed), CHIP_ERROR_INCORRECT_STATE);
            EXPECT_EQ(record.manager.NotifyBoundClusterChanged(kLocalEndpoint, kTestClusterId, context),
                      CHIP_ERROR_INCORRECT_STATE);
            EXPECT_EQ(record.manager.UnicastBindingCreated(record.peer.GetFabricIndex(), record.peer.GetNodeId()),
                      CHIP_ERROR_INCORRECT_STATE);
            EXPECT_EQ(record.manager.AddBindingEntry(binding), CHIP_ERROR_INCORRECT_STATE);
        }

        static void Released(void * context)
        {
            auto & record = *static_cast<Record *>(context);
            ++record.releases;
            record.manager.Shutdown();
        }
    } record{ mManager, peer };
    auto cleanup = MakeDefer([&] { mManager.Shutdown(); });
    mManager.RegisterBoundDeviceContextReleaseHandler(Record::Released);
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(
        table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(
        table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 3, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), 2, 4, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(2, kTestClusterId, &record));
    ASSERT_SUCCESS(mManager.DispatchCommand(kLocalEndpoint, kTestClusterId, &record, Record::Failed));
    EXPECT_EQ(record.failures, 0);
    EXPECT_EQ(record.releases, 0);

    ConnectionRecord otherOwner;
    Callback::Callback<OnDeviceConnected> connected(ConnectionRecord::Connected, &otherOwner);
    Callback::Callback<OnDeviceConnectionFailure> failed(ConnectionRecord::Failed, &otherOwner);
    mCASESessionManager.FindOrEstablishSession(peer, &connected, &failed);
    ASSERT_NE(mSessionSetupPool.FindSessionSetup(peer, false), nullptr);
    mManager.Shutdown();
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(record.releases, 2);
    EXPECT_EQ(otherOwner.failed, 0);
    EXPECT_NE(mSessionSetupPool.FindSessionSetup(peer, false), nullptr);
    mManager.Shutdown();
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(record.releases, 2);
    EXPECT_EQ(mManager.Init({ &GetFabricTable(), &mCASESessionManager, &mStorage, false }), CHIP_ERROR_INCORRECT_STATE);
    mSessionSetupPool.ReleaseAllSessionSetup();
    EXPECT_EQ(otherOwner.failed, 1);
    EXPECT_EQ(otherOwner.error, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(record.releases, 2);
}

TEST_F(TestBindingManager, ShutdownBeforeInitIsFinal)
{
    Binding::Manager manager;
    manager.Shutdown();
    manager.Shutdown();
    EXPECT_EQ(manager.Init({ &GetFabricTable(), &mCASESessionManager, &mStorage, false }), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBindingManager, ShutdownUnregistersFabricDelegateAndAllowsDependenciesToBeDestroyed)
{
    auto manager = Platform::MakeUnique<Binding::Manager>();
    ASSERT_NE(manager, nullptr);
    {
        FabricTable fabrics;
        ASSERT_SUCCESS(manager->Init({ &fabrics, &mCASESessionManager, &mStorage, false }));
        FabricTable::Delegate observer;
        ASSERT_SUCCESS(fabrics.AddFabricDelegate(&observer));
        ASSERT_EQ(observer.next, manager.get());
        manager->Shutdown();
        EXPECT_EQ(observer.next, nullptr);
        fabrics.RemoveFabricDelegate(&observer);
    }
    manager->Shutdown();
    manager.reset();
}

TEST_F(TestBindingManager, SharedCaseSetupCanCompleteAfterLocalManagerDestruction)
{
    for (bool succeed : { false, true })
    {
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

TEST_F(TestBindingManager, SynchronousSessionFailureCompletesEachCommandTarget)
{
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(kUnknownFabric, 0x1234, kLocalEndpoint, 3, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForGroup(kUnknownFabric, 1, kLocalEndpoint, kTestClusterId)));
    struct Record
    {
        int failures = 0;
    } record;
    auto failed = +[](const Binding::TableEntry &, void * context, CHIP_ERROR error) {
        EXPECT_EQ(error, CHIP_ERROR_INVALID_FABRIC_INDEX);
        ++static_cast<Record *>(context)->failures;
    };
    ASSERT_SUCCESS(mManager.DispatchCommand(kLocalEndpoint, kTestClusterId, &record, failed));
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(gRecord.changedCount, 1);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &record);
    EXPECT_SUCCESS(mManager.UnicastBindingRemoved(table.begin().GetIndex()));
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(gRecord.releaseCount, 1);
}

TEST_F(TestBindingManager, AsynchronousSessionFailureOnlyCompletesCommandsForFailedPeer)
{
    PendingResolver resolver;
    const ScopedNodeId peer(0x1234, GetBobFabricIndex());
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(
        table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(
        table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 3, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), 0x5678, kLocalEndpoint, 4, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), 2, 5, kTestClusterId)));
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(2, kTestClusterId, &mContext));
    struct Record
    {
        int failures = 0;
    } record;
    auto cleanup = MakeDefer([&] { mManager.FabricRemoved(peer.GetFabricIndex()); });
    auto failed  = +[](const Binding::TableEntry & binding, void * context, CHIP_ERROR error) {
        auto & result = *static_cast<Record *>(context);
        ++result.failures;
        if (binding.nodeId == 0x1234)
        {
            EXPECT_EQ(error, CHIP_ERROR_TIMEOUT);
        }
        else
        {
            EXPECT_EQ(error, CHIP_ERROR_CANCELLED);
        }
    };
    ASSERT_SUCCESS(mManager.DispatchCommand(kLocalEndpoint, kTestClusterId, &record, failed));
    EXPECT_EQ(record.failures, 0);
    auto * setup = mSessionSetupPool.FindSessionSetup(peer, false);
    ASSERT_NE(setup, nullptr);
    setup->OnNodeAddressResolutionFailed(PeerId(), CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(gRecord.releaseCount, 0);
    mManager.FabricRemoved(peer.GetFabricIndex());
    EXPECT_EQ(record.failures, 3);
    EXPECT_EQ(gRecord.releaseCount, 2);
    EXPECT_EQ(gRecord.lastReleased, &record);
}

TEST_F(TestBindingManager, SynchronousAllocationFailureRetriesBeforeFailingCommand)
{
    PendingResolver resolver;
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(GetBobFabricIndex(), 0x1111, 2, 2, kTestClusterId)));
    ASSERT_SUCCESS(table.Add(Binding::TableEntry::ForNode(GetBobFabricIndex(), 0x2222, kLocalEndpoint, 2, kTestClusterId)));
    auto cleanup = MakeDefer([&] { mManager.FabricRemoved(GetBobFabricIndex()); });
    ASSERT_SUCCESS(mManager.NotifyBoundClusterChanged(2, kTestClusterId, &mContext));
    struct Record
    {
        int failures = 0;
    } record;
    auto failed = +[](const Binding::TableEntry &, void * context, CHIP_ERROR error) {
        EXPECT_EQ(error, CHIP_ERROR_CANCELLED);
        ++static_cast<Record *>(context)->failures;
    };
    mSessionSetupPool.allocationsToFail = 1;
    const int allocationsBefore         = mSessionSetupPool.allocations;
    ASSERT_SUCCESS(mManager.DispatchCommand(kLocalEndpoint, kTestClusterId, &record, failed));
    EXPECT_EQ(mSessionSetupPool.allocations, allocationsBefore + 2);
    EXPECT_EQ(record.failures, 0);
    EXPECT_EQ(gRecord.releaseCount, 1);
    EXPECT_EQ(gRecord.lastReleased, &mContext);
    mManager.FabricRemoved(GetBobFabricIndex());
    EXPECT_EQ(record.failures, 1);
    EXPECT_EQ(gRecord.releaseCount, 2);
    EXPECT_EQ(gRecord.lastReleased, &record);
}

TEST_F(TestBindingManager, SessionFailureDoesNotFailCommandsAcceptedByFailureCallbacks)
{
    PendingResolver resolver;
    const ScopedNodeId peer(0x1234, GetBobFabricIndex());
    auto & table = mManager.GetBindingTable();
    ASSERT_SUCCESS(
        table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 2, kTestClusterId)));
    ASSERT_SUCCESS(
        table.Add(Binding::TableEntry::ForNode(peer.GetFabricIndex(), peer.GetNodeId(), kLocalEndpoint, 3, kTestClusterId)));
    struct Record
    {
        Binding::Manager & manager;
        int failures         = 0;
        CHIP_ERROR admission = CHIP_ERROR_INTERNAL;
        static void Failed(const Binding::TableEntry &, void * context, CHIP_ERROR error)
        {
            auto & record = *static_cast<Record *>(context);
            ++record.failures;
            if (record.failures <= 2)
            {
                EXPECT_EQ(error, CHIP_ERROR_TIMEOUT);
            }
            else
            {
                EXPECT_EQ(error, CHIP_ERROR_CANCELLED);
            }
            if (record.failures == 2)
            {
                record.admission = record.manager.DispatchCommand(kLocalEndpoint, kTestClusterId, context, Failed);
            }
        }
    } record{ mManager };
    auto cleanup = MakeDefer([&] { mManager.FabricRemoved(peer.GetFabricIndex()); });
    ASSERT_SUCCESS(mManager.DispatchCommand(kLocalEndpoint, kTestClusterId, &record, Record::Failed));
    auto * setup = mSessionSetupPool.FindSessionSetup(peer, false);
    ASSERT_NE(setup, nullptr);
    setup->OnNodeAddressResolutionFailed(PeerId(), CHIP_ERROR_TIMEOUT);
    EXPECT_SUCCESS(record.admission);
    EXPECT_EQ(record.failures, 2);
    EXPECT_EQ(gRecord.releaseCount, 1);
    mManager.FabricRemoved(peer.GetFabricIndex());
    EXPECT_EQ(record.failures, 4);
    EXPECT_EQ(gRecord.releaseCount, 2);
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
