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

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/CommandSender.h>
#include <app/MessageDef/InvokeResponseMessage.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/StatusResponse.h>
#include <binding-handler/BindingCommand.h>
#include <binding-handler/BindingHandler.h>
#include <binding-handler/SimpleBindingCommand.h>
#include <clusters/Chime/Commands.h>
#include <clusters/Chime/Ids.h>
#include <clusters/ClosureControl/Commands.h>
#include <clusters/Identify/Commands.h>
#include <clusters/Identify/Ids.h>
#include <clusters/OnOff/Commands.h>
#include <clusters/OnOff/Ids.h>
#include <clusters/UnitTesting/Commands.h>
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/DefaultSessionKeystore.h>
#include <lib/dnssd/Resolver.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/Defer.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TypeTraits.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/interaction_model/Constants.h>
#include <pw_unit_test/framework.h>
#include <system/RAIIMockClock.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

using namespace chip;
using namespace chip::app;

namespace {

class TestBindingHandler : public ::testing::Test
{
protected:
    void SetUp() override { EXPECT_EQ(Platform::MemoryInit(), CHIP_NO_ERROR); }
    void TearDown() override { Platform::MemoryShutdown(); }
};

struct DispatchRecord
{
    int count                                    = 0;
    bool lastWasGroup                            = false;
    FabricIndex fabricIndex                      = kUndefinedFabricIndex;
    GroupId groupId                              = 0;
    Messaging::ExchangeManager * exchangeManager = nullptr;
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
    CHIP_ERROR ResolveNodeId(const PeerId &) override { return CHIP_NO_ERROR; }
    void NodeIdResolutionNoLongerNeeded(const PeerId &) override {}
    CHIP_ERROR StartDiscovery(Dnssd::DiscoveryType, Dnssd::DiscoveryFilter, Dnssd::DiscoveryContext &) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
    CHIP_ERROR StopDiscovery(Dnssd::DiscoveryContext &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR ReconfirmRecord(const char *, Inet::IPAddress, Inet::InterfaceId) override { return CHIP_ERROR_NOT_IMPLEMENTED; }

private:
    Dnssd::Resolver & mPrevious;
};

class TestCustomCommand : public BindingCommand
{
public:
    explicit TestCustomCommand(int & destructorCount, DispatchRecord * record = nullptr) :
        mDestructorCount(destructorCount), mRecord(record)
    {}

    ~TestCustomCommand() override { mDestructorCount++; }

    ClusterId GetClusterId() const override { return 0xFFFF; }
    CommandId GetCommandId() const override { return 0x0000; }

    CHIP_ERROR Dispatch(const BindingTarget & target) override
    {
        VerifyOrReturnError(mRecord != nullptr, CHIP_NO_ERROR);
        mRecord->count++;
        if (const auto * group = std::get_if<GroupBindingTarget>(&target))
        {
            mRecord->lastWasGroup    = true;
            mRecord->fabricIndex     = group->fabricIndex;
            mRecord->groupId         = group->groupId;
            mRecord->exchangeManager = &group->exchangeManager;
        }
        else if (const auto * unicast = std::get_if<UnicastBindingTarget>(&target))
        {
            mRecord->lastWasGroup    = false;
            mRecord->exchangeManager = &unicast->exchangeManager;
        }
        return CHIP_NO_ERROR;
    }

private:
    int & mDestructorCount;
    DispatchRecord * mRecord = nullptr;
};

CHIP_ERROR AddToggleRequest(CommandSender & sender, EndpointId endpoint)
{
    const CommandPathParams path = { endpoint, 0, Clusters::OnOff::Id, Clusters::OnOff::Commands::Toggle::Type::GetCommandId(),
                                     CommandPathFlags::kEndpointIdValid };
    return sender.AddRequestData(path, Clusters::OnOff::Commands::Toggle::Type{});
}

// Returns success from AddUnicastRequestData without adding a command to the sender.
class UnencodedRequestCommand : public TestCustomCommand
{
public:
    using TestCustomCommand::TestCustomCommand;

    CHIP_ERROR AddUnicastRequestData(CommandSender &, EndpointId) const override { return CHIP_NO_ERROR; }
};

// OnOff Toggle command for tracked unicast tests that do not send group targets.
class ToggleTestCommand : public BindingCommand
{
public:
    ClusterId GetClusterId() const override { return Clusters::OnOff::Id; }
    CommandId GetCommandId() const override { return Clusters::OnOff::Commands::Toggle::Type::GetCommandId(); }
    CHIP_ERROR Dispatch(const BindingTarget &) override { return CHIP_NO_ERROR; }
    CHIP_ERROR AddUnicastRequestData(CommandSender & sender, EndpointId endpoint) const override
    {
        return AddToggleRequest(sender, endpoint);
    }
};

class MovingTrackedHandleCommand : public ToggleTestCommand
{
public:
    MovingTrackedHandleCommand(BindingDispatchHandle & source, BindingDispatchHandle & destination) :
        mSource(source), mDestination(destination)
    {}

    CHIP_ERROR AddUnicastRequestData(CommandSender & sender, EndpointId endpoint) const override
    {
        mDestination = std::move(mSource);
        return AddToggleRequest(sender, endpoint);
    }

private:
    BindingDispatchHandle & mSource;
    BindingDispatchHandle & mDestination;
};

class PreflightHookCommand : public ToggleTestCommand
{
public:
    explicit PreflightHookCommand(std::function<void()> hook) : mHook(std::move(hook)) {}

    CHIP_ERROR AddUnicastRequestData(CommandSender & sender, EndpointId endpoint) const override
    {
        mHook();
        return AddToggleRequest(sender, endpoint);
    }

private:
    std::function<void()> mHook;
};

class ResponseDecoderGetterHookCommand : public ToggleTestCommand
{
public:
    explicit ResponseDecoderGetterHookCommand(std::function<void()> hook) : mHook(std::move(hook)) {}

    BindingResponseDecoder GetResponseDecoder() const override
    {
        mHook();
        return BindingCommand::GetResponseDecoder();
    }

private:
    std::function<void()> mHook;
};

class NullResponseDecoderCommand : public ToggleTestCommand
{
public:
    BindingResponseDecoder GetResponseDecoder() const override { return nullptr; }
};

class TestBindingDispatchDelegate : public BindingDispatchDelegate
{
public:
    void OnTargetResult(const Clusters::Binding::TableEntry & binding, const BindingTargetResult & result) override
    {
        nodeIds.push_back(binding.nodeId);
        results.push_back(result);
        if (onTargetResult)
        {
            onTargetResult();
        }
    }

    void OnAllComplete() override { allCompleteCount++; }

    std::vector<NodeId> nodeIds;
    std::vector<BindingTargetResult> results;
    std::function<void()> onTargetResult;
    int allCompleteCount = 0;
};

template <typename... Args>
Platform::UniquePtr<BindingCommand> MakeTestCommand(Args &&... args)
{
    return Platform::UniquePtr<BindingCommand>(Platform::New<TestCustomCommand>(std::forward<Args>(args)...));
}

TEST_F(TestBindingHandler, DispatchBeforeInitFailsAndDestroysCommand)
{
    BindingHandler handler;
    EXPECT_FALSE(handler.IsInitialized());

    EXPECT_EQ(handler.Dispatch(1, Platform::UniquePtr<BindingCommand>(nullptr)), CHIP_ERROR_INVALID_ARGUMENT);

    int destructorCount = 0;
    auto command        = MakeTestCommand(destructorCount);
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(handler.Dispatch(1, std::move(command)), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(destructorCount, 1);

    EXPECT_EQ(handler.DispatchSimple(1, Clusters::OnOff::Commands::Toggle::Type{}), CHIP_ERROR_INCORRECT_STATE);
}

TEST_F(TestBindingHandler, ShutdownWithoutInitIsSafe)
{
    BindingHandler handler;
    handler.Shutdown();
    EXPECT_FALSE(handler.IsInitialized());
}

/**
 * Fixture with a real Binding::Manager initialized through BindingHandler::Init, backed by a
 * loopback messaging stack and a real CASESessionManager.
 */
class TestBindingHandlerWithManager : public chip::Testing::LoopbackMessagingContext
{
public:
    static constexpr EndpointId kLocalEndpoint = 1;
    static constexpr ClusterId kTestClusterId  = 0xFFFF; // Matches TestCustomCommand::GetClusterId()

    void SetUp() override
    {
        LoopbackMessagingContext::SetUp();
        VerifyOrReturn(!HasFailure());

        CASESessionManagerConfig config;
        config.sessionInitParams.sessionManager = &GetSecureSessionManager();
        config.sessionInitParams.exchangeMgr    = &GetExchangeManager();
        config.sessionInitParams.fabricTable    = &GetFabricTable();
        // Only validated for non-null: session establishment never gets far enough to use it in these tests.
        config.sessionInitParams.groupDataProvider = &mGroupDataProvider;
        config.clientPool                          = &mCASEClientPool;
        config.sessionSetupPool                    = &mSessionSetupPool;
        ASSERT_EQ(mCASESessionManager.Init(&GetSystemLayer(), config), CHIP_NO_ERROR);

        ASSERT_EQ(InitHandler(mHandler), CHIP_NO_ERROR);
    }

    void TearDown() override
    {
        mHandler.Shutdown();
        mBindingManager.Shutdown();
        mCASESessionManager.Shutdown();
        LoopbackMessagingContext::TearDown();
    }

protected:
    CHIP_ERROR InitHandler(BindingHandler & handler)
    {
        return handler.Init(mBindingManager, { &GetFabricTable(), &mCASESessionManager, &mStorage }, GetExchangeManager());
    }

    CHIP_ERROR AddUnicastBinding(ClusterId clusterId)
    {
        return mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
            GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kLocalEndpoint, 2 /* remote */, clusterId));
    }

    CHIP_ERROR CompleteCaseSessionSetupForBoundPeer()
    {
        const ScopedNodeId peer(GetAliceFabric()->GetNodeId(), GetBobFabricIndex());
        auto * setup = mSessionSetupPool.FindSessionSetup(peer, false);
        VerifyOrReturnError(setup != nullptr, CHIP_ERROR_NOT_FOUND);

        ExpireSessionBobToAlice();
        ExpireSessionAliceToBob();
        ReturnErrorOnFailure(CreateCASESessionBobToAlice());
        ReturnErrorOnFailure(CreateCASESessionAliceToBob());
        setup->Connect(nullptr, static_cast<Callback::Callback<OnDeviceConnectionFailure> *>(nullptr));
        return CHIP_NO_ERROR;
    }

    TestPersistentStorageDelegate mStorage;
    Credentials::GroupDataProviderImpl mGroupDataProvider;
    CASEClientPool<2> mCASEClientPool;
    OperationalSessionSetupPool<2> mSessionSetupPool;
    CASESessionManager mCASESessionManager;
    Clusters::Binding::Manager mBindingManager;
    BindingHandler mHandler;
};

TEST_F(TestBindingHandlerWithManager, InitTwiceFails)
{
    EXPECT_TRUE(mHandler.IsInitialized());
    EXPECT_EQ(InitHandler(mHandler), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_TRUE(mHandler.IsInitialized());
}

TEST_F(TestBindingHandlerWithManager, InitAfterShutdownFails)
{
    mHandler.Shutdown();
    EXPECT_FALSE(mHandler.IsInitialized());

    EXPECT_EQ(InitHandler(mHandler), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_FALSE(mHandler.IsInitialized());
}

TEST_F(TestBindingHandlerWithManager, HandlersOnSeparateManagersAreIndependent)
{
    constexpr GroupId kGroupId = 0x0103;

    TestPersistentStorageDelegate otherStorage;
    Clusters::Binding::Manager otherManager;
    BindingHandler otherHandler;
    auto removeOtherManagerDelegate = MakeDefer([&] { GetFabricTable().RemoveFabricDelegate(&otherManager); });
    ASSERT_EQ(otherHandler.Init(otherManager, { &GetFabricTable(), &mCASESessionManager, &otherStorage }, GetExchangeManager()),
              CHIP_NO_ERROR);

    for (auto * manager : { &mBindingManager, &otherManager })
    {
        ASSERT_EQ(manager->GetBindingTable().Add(
                      Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), kGroupId, kLocalEndpoint, kTestClusterId)),
                  CHIP_NO_ERROR);
    }

    int destructorCount = 0;
    DispatchRecord record;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_NO_ERROR);
    EXPECT_EQ(otherHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 2);
    EXPECT_EQ(destructorCount, 2);

    // Shutting down one handler does not affect the other.
    otherHandler.Shutdown();
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 3);
    EXPECT_EQ(destructorCount, 3);
}

TEST_F(TestBindingHandlerWithManager, DispatchFailsAfterShutdown)
{
    mHandler.Shutdown();

    int destructorCount = 0;
    auto command        = MakeTestCommand(destructorCount);
    ASSERT_NE(command, nullptr);

    // The manager is still initialized, but the handler is not: the command must be destroyed by
    // Dispatch without being handed to the manager.
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, std::move(command)), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, DispatchWithoutMatchingBindingReleasesCommandOnce)
{
    int destructorCount = 0;
    DispatchRecord record;
    auto command = MakeTestCommand(destructorCount, &record);
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, std::move(command)), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, DispatchToGroupBindingPassesGroupTargetAndReleasesCommand)
{
    constexpr GroupId kGroupId = 0x0101;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), kGroupId, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);

    int destructorCount = 0;
    DispatchRecord record;
    auto command = MakeTestCommand(destructorCount, &record);
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, std::move(command)), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 1);
    EXPECT_TRUE(record.lastWasGroup);
    EXPECT_EQ(record.fabricIndex, GetAliceFabricIndex());
    EXPECT_EQ(record.groupId, kGroupId);
    EXPECT_EQ(record.exchangeManager, &GetExchangeManager());
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchCompletesForNoTargets)
{
    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    int destructorCount = 0;

    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, MakeTestCommand(destructorCount), delegate), CHIP_NO_ERROR);
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchIgnoresUnsupportedBindingTypes)
{
    auto unsupported = Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0107, kLocalEndpoint, Clusters::OnOff::Id);
    unsupported.type = static_cast<Clusters::Binding::EntryType>(2);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(unsupported), CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedGroupDispatchReportsLocalResult)
{
    constexpr GroupId kGroupId = 0x0107;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), kGroupId, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    int destructorCount = 0;
    DispatchRecord record;

    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, MakeTestCommand(destructorCount, &record), delegate), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
    EXPECT_EQ(record.count, 1);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedGroupBindingRemovedByEarlierResultIsNotSent)
{
    auto & bindingTable = mBindingManager.GetBindingTable();
    ASSERT_EQ(
        bindingTable.Add(Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0108, kLocalEndpoint, kTestClusterId)),
        CHIP_NO_ERROR);
    const Clusters::Binding::TableEntry removedBinding =
        Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0109, kLocalEndpoint, kTestClusterId);
    ASSERT_EQ(bindingTable.Add(removedBinding), CHIP_NO_ERROR);

    uint8_t removedBindingId = UINT8_MAX;
    for (auto iter = bindingTable.begin(); iter != bindingTable.end(); ++iter)
    {
        if (*iter == removedBinding)
        {
            removedBindingId = iter.GetIndex();
            break;
        }
    }
    ASSERT_NE(removedBindingId, UINT8_MAX);

    TestBindingDispatchDelegate delegate;
    delegate.onTargetResult = [&] {
        if (delegate.results.size() != 1)
        {
            return;
        }
        for (auto iter = bindingTable.begin(); iter != bindingTable.end(); ++iter)
        {
            if (iter.GetIndex() == removedBindingId)
            {
                EXPECT_EQ(bindingTable.RemoveAt(iter), CHIP_NO_ERROR);
                return;
            }
        }
        ADD_FAILURE() << "Queued group binding was not found";
    };

    DispatchRecord record;
    int destructorCount = 0;
    BindingDispatchHandle handle;
    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, MakeTestCommand(destructorCount, &record), delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 2u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_NO_ERROR);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[1]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[1]), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_EQ(record.count, 1);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchCanMoveHandleDuringUnicastPreflight)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    BindingDispatchHandle source;
    BindingDispatchHandle destination;
    TestBindingDispatchDelegate delegate;
    Platform::UniquePtr<BindingCommand> command(Platform::New<MovingTrackedHandleCommand>(source, destination));
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(mHandler.Dispatch(source, kLocalEndpoint, std::move(command), delegate), CHIP_NO_ERROR);
    EXPECT_FALSE(source.IsInProgress());
    ASSERT_TRUE(destination.IsInProgress());
    EXPECT_NE(mSessionSetupPool.FindSessionSetup(ScopedNodeId(GetAliceFabric()->GetNodeId(), GetBobFabricIndex()), false), nullptr);

    destination.Cancel();
    EXPECT_FALSE(destination.IsInProgress());
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
}

TEST_F(TestBindingHandlerWithManager, TrackedSimpleGroupDispatchReportsSendFailure)
{
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x010C, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_NE(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchPreflightsUnicastBeforeSendingGroups)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0108, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  kUnknownFabricIndex, 0x1234, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    int destructorCount = 0;
    DispatchRecord record;

    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, MakeTestCommand(destructorCount, &record), delegate),
              CHIP_ERROR_NOT_IMPLEMENTED);
    EXPECT_EQ(record.count, 0);
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, ResponseDecoderGetterRemovingBindingDoesNotSkipLaterTarget)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    constexpr NodeId kFirstPeerNodeId         = 0x1234;
    constexpr NodeId kSecondPeerNodeId        = 0x1235;
    auto & bindingTable                       = mBindingManager.GetBindingTable();
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, kFirstPeerNodeId, kLocalEndpoint,
                                                                      1 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, kSecondPeerNodeId, kLocalEndpoint,
                                                                      1 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    bool removed = false;
    Platform::UniquePtr<BindingCommand> command(Platform::New<ResponseDecoderGetterHookCommand>([&] {
        VerifyOrReturn(!removed);
        removed   = true;
        auto iter = bindingTable.begin();
        EXPECT_EQ(bindingTable.RemoveAt(iter), CHIP_NO_ERROR);
    }));
    ASSERT_NE(command, nullptr);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.nodeIds.size(), 1u);
    EXPECT_EQ(delegate.nodeIds[0], kSecondPeerNodeId);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, DispatchFromResponseDecoderGetterCancelsOuterDispatch)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate outerDelegate;
    TestBindingDispatchDelegate nestedDelegate;
    bool nestedDispatched = false;
    Platform::UniquePtr<BindingCommand> command(Platform::New<ResponseDecoderGetterHookCommand>([&] {
        VerifyOrReturn(!nestedDispatched);
        nestedDispatched = true;
        EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, nestedDelegate),
                  CHIP_NO_ERROR);
    }));
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), outerDelegate), CHIP_NO_ERROR);
    ASSERT_TRUE(nestedDispatched);
    EXPECT_EQ(handle.PendingCount(), 1u);

    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);

    EXPECT_TRUE(outerDelegate.results.empty());
    EXPECT_EQ(outerDelegate.allCompleteCount, 0);
    ASSERT_EQ(nestedDelegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(nestedDelegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(nestedDelegate.results[0]), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(nestedDelegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchRejectsNullResponseDecoder)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    Platform::UniquePtr<BindingCommand> command(Platform::New<NullResponseDecoderCommand>());
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), delegate), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, UnencodedUnicastRequestFailsWhenSessionIsReady)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(0xFFFF), CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    int destructorCount = 0;
    Platform::UniquePtr<BindingCommand> command(Platform::New<UnencodedRequestCommand>(destructorCount));
    ASSERT_NE(command, nullptr);

    ASSERT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchDoesNotConnectToBindingReplacedByGroupCallback)
{
    PendingResolver resolver;
    auto & bindingTable = mBindingManager.GetBindingTable();
    ASSERT_EQ(bindingTable.Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x010D, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    const Clusters::Binding::TableEntry original = Clusters::Binding::TableEntry::ForNode(
        GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kLocalEndpoint, 2, Clusters::OnOff::Id);
    ASSERT_EQ(bindingTable.Add(original), CHIP_NO_ERROR);

    uint8_t originalEntryId = 0;
    bool foundOriginal      = false;
    for (auto iter = bindingTable.begin(); iter != bindingTable.end(); ++iter)
    {
        if (*iter == original)
        {
            originalEntryId = iter.GetIndex();
            foundOriginal   = true;
            break;
        }
    }
    ASSERT_TRUE(foundOriginal);

    TestBindingDispatchDelegate delegate;
    delegate.onTargetResult = [&] {
        if (delegate.results.size() != 1)
        {
            return;
        }

        auto iter = bindingTable.begin();
        while (iter != bindingTable.end() && iter.GetIndex() != originalEntryId)
        {
            ++iter;
        }
        EXPECT_NE(iter, bindingTable.end());
        if (iter == bindingTable.end())
        {
            return;
        }
        if (bindingTable.RemoveAt(iter) != CHIP_NO_ERROR)
        {
            ADD_FAILURE() << "Failed to remove the preflight binding";
            return;
        }

        const Clusters::Binding::TableEntry replacement =
            Clusters::Binding::TableEntry::ForNode(GetBobFabricIndex(), 0x1234, kLocalEndpoint, 3, Clusters::OnOff::Id);
        EXPECT_EQ(bindingTable.Add(replacement), CHIP_NO_ERROR);

        bool replacementReusedEntry = false;
        for (auto current = bindingTable.begin(); current != bindingTable.end(); ++current)
        {
            if (*current == replacement && current.GetIndex() == originalEntryId)
            {
                replacementReusedEntry = true;
                break;
            }
        }
        EXPECT_TRUE(replacementReusedEntry);
    };

    BindingDispatchHandle handle;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.results.size(), 2u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[1]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[1]), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, DispatchToWildcardGroupBinding)
{
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0104, kLocalEndpoint, std::nullopt)),
              CHIP_NO_ERROR);

    int destructorCount = 0;
    DispatchRecord record;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 1);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, BindingOnOtherClusterIsNotServed)
{
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0105, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    int destructorCount = 0;
    DispatchRecord record;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, DispatchSimpleCommandToGroupBinding)
{
    // Exercises the real SimpleBindingCommand multicast path with the injected (loopback) exchange manager.
    // No group keys are provisioned, so the send itself fails and is logged; the dispatch must still
    // complete and release the command without touching any global Server state.
    constexpr GroupId kGroupId = 0x0102;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), kGroupId, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    EXPECT_EQ(mHandler.DispatchSimple(kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}), CHIP_NO_ERROR);
}

// NotifyBoundClusterChanged queues the context for the unicast binding *before* establishing the
// session. When session establishment then fails synchronously (here: the binding refers to a fabric
// the device does not know, so the address lookup cannot start), the manager keeps the queued command
// and reports success, so Dispatch must not destroy the command.
TEST_F(TestBindingHandlerWithManager, CommandStaysQueuedWhenSessionSetupFails)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    constexpr NodeId kPeerNodeId              = 0x1234;
    ASSERT_EQ(GetFabricTable().FindFabricWithIndex(kUnknownFabricIndex), nullptr);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  kUnknownFabricIndex, kPeerNodeId, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();

    int destructorCount = 0;
    DispatchRecord record;
    auto command = MakeTestCommand(destructorCount, &record);
    ASSERT_NE(command, nullptr);

    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, std::move(command)), CHIP_NO_ERROR);

    // The pending notification still owns the command: it must not have been destroyed.
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 0);

    // Removing the binding drops the last reference; the release handler destroys the command exactly once.
    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, CommandIsDestroyedOnceWhenManagerRejectsIt)
{
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0106, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);

    // Without a BoundDeviceChangedHandler the manager rejects the notification and does not take the context.
    mBindingManager.RegisterBoundDeviceChangedHandler(nullptr);

    int destructorCount = 0;
    DispatchRecord record;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_ERROR_HANDLER_NOT_SET);
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, PendingCommandIsReleasedAfterShutdown)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  kUnknownFabricIndex, 0x1234 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();

    int destructorCount = 0;
    DispatchRecord record;
    auto command = MakeTestCommand(destructorCount, &record);
    ASSERT_NE(command, nullptr);
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, std::move(command)), CHIP_NO_ERROR);
    EXPECT_EQ(destructorCount, 0);

    mHandler.Shutdown();

    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchCanMoveHandleDuringGroupCompletion)
{
    PendingResolver resolver;
    constexpr NodeId kPeerNodeId = 0x1234;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), kPeerNodeId, kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0109, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    BindingDispatchHandle source;
    BindingDispatchHandle destination;
    TestBindingDispatchDelegate delegate;
    bool didMove            = false;
    delegate.onTargetResult = [&] {
        if (!didMove)
        {
            destination = std::move(source);
            didMove     = true;
        }
    };
    EXPECT_EQ(mHandler.DispatchSimple(source, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    EXPECT_FALSE(source.IsInProgress());
    ASSERT_TRUE(destination.IsInProgress());
    ASSERT_EQ(delegate.results.size(), 1u);
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.results.size(), 2u);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(destination.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, MovingTrackedHandleTransfersPendingCaseRequest)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();

    BindingDispatchHandle source;
    BindingDispatchHandle destination;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(source, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_TRUE(source.IsInProgress());

    destination = std::move(source);
    EXPECT_FALSE(source.IsInProgress()); // NOLINT(bugprone-use-after-move)
    ASSERT_TRUE(destination.IsInProgress());

    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.results.size(), 1u);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(destination.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchCancelFromResultCallbackSuppressesRemainingResults)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), 0x1234, kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), 0x5678, kLocalEndpoint, 3 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();
    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    delegate.onTargetResult = [&] { handle.Cancel(); };
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);

    ASSERT_TRUE(handle.IsInProgress());
    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.results.size(), 1u);
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedHandleCancellationSuppressesCaseFailure)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    const uint8_t bindingIndex = mBindingManager.GetBindingTable().begin().GetIndex();

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_TRUE(handle.IsInProgress());

    handle.Cancel();
    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(bindingIndex), CHIP_NO_ERROR);
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, DestroyingTrackedHandleCancelsCaseRequestWithoutCallback)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), GetAliceFabric()->GetNodeId(), kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    TestBindingDispatchDelegate delegate;
    auto handle = std::make_unique<BindingDispatchHandle>();
    EXPECT_EQ(mHandler.DispatchSimple(*handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_TRUE(handle->IsInProgress());

    handle.reset();
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
}

TEST_F(TestBindingHandlerWithManager, BindingRemovalCompletesOnlyMatchingTrackedTarget)
{
    PendingResolver resolver;
    constexpr NodeId kFirstPeerNodeId  = 0x1234;
    constexpr NodeId kSecondPeerNodeId = 0x5678;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), kFirstPeerNodeId, kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), kSecondPeerNodeId, kLocalEndpoint, 3 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    uint8_t firstBindingIndex  = UINT8_MAX;
    uint8_t secondBindingIndex = UINT8_MAX;
    for (auto iter = mBindingManager.GetBindingTable().begin(); iter != mBindingManager.GetBindingTable().end(); ++iter)
    {
        if (iter->nodeId == kFirstPeerNodeId)
        {
            firstBindingIndex = iter.GetIndex();
        }
        else if (iter->nodeId == kSecondPeerNodeId)
        {
            secondBindingIndex = iter.GetIndex();
        }
    }
    ASSERT_NE(firstBindingIndex, UINT8_MAX);
    ASSERT_NE(secondBindingIndex, UINT8_MAX);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_TRUE(handle.IsInProgress());

    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(firstBindingIndex), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_TRUE(handle.IsInProgress());

    EXPECT_EQ(mBindingManager.UnicastBindingRemoved(secondBindingIndex), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.results.size(), 2u);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, DestroyingTrackedHandleInCallbackCancelsRemainingTargets)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x010A, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetBobFabricIndex(), 0x1234, kLocalEndpoint, 2 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    TestBindingDispatchDelegate delegate;
    auto handle             = std::make_unique<BindingDispatchHandle>();
    delegate.onTargetResult = [&] { handle.reset(); };
    EXPECT_EQ(mHandler.DispatchSimple(*handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(delegate.results.size(), 1u);
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_EQ(handle, nullptr);
}

TEST_F(TestBindingHandlerWithManager, SimpleCommandSendsToGroupTarget)
{
    // No group keys are provisioned, so each send fails.
    const GroupBindingTarget target{
        .exchangeManager = GetExchangeManager(),
        .fabricIndex     = GetAliceFabricIndex(),
        .groupId         = 0x0101,
    };

    SimpleBindingCommand<Clusters::OnOff::Commands::Toggle::Type> onOffCmd(Clusters::OnOff::Commands::Toggle::Type{});
    EXPECT_EQ(onOffCmd.GetClusterId(), Clusters::OnOff::Id);
    EXPECT_NE(onOffCmd.Dispatch(target), CHIP_NO_ERROR);

    Clusters::Identify::Commands::Identify::Type identifyCmd;
    identifyCmd.identifyTime = 5;
    SimpleBindingCommand<Clusters::Identify::Commands::Identify::Type> identifyBindingCmd(std::move(identifyCmd));
    EXPECT_EQ(identifyBindingCmd.GetClusterId(), Clusters::Identify::Id);
    EXPECT_NE(identifyBindingCmd.Dispatch(target), CHIP_NO_ERROR);

    Clusters::Chime::Commands::PlayChimeSound::Type chimeCmd;
    chimeCmd.chimeID.SetValue(1);
    SimpleBindingCommand<Clusters::Chime::Commands::PlayChimeSound::Type> chimeBindingCmd(chimeCmd);
    EXPECT_EQ(chimeBindingCmd.GetClusterId(), Clusters::Chime::Id);
    EXPECT_NE(chimeBindingCmd.Dispatch(target), CHIP_NO_ERROR);
}

/** Records Invoke requests and sends the configured Invoke response. */
class InteractionModelMessageRecorder : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    enum class Response
    {
        kStatusSuccess,
        kStatusFailure,
        kWrongStatusEndpoint,
        kWrongStatusCluster,
        kWrongStatusCommand,
        kConflictingStatus,
        kEmptyInvokeResponses,
        kData,
        kWrongDataPath,
        kWrongDataEndpoint,
        kWrongDataCluster,
        kChunkedData,
        kNoResponse,
        kTimedInvokeSuccess,
        kTimedInvokeFailure,
    };

    explicit InteractionModelMessageRecorder(
        Response response, EndpointId endpointId = 2, ClusterId clusterId = Clusters::OnOff::Id,
        CommandId requestCommandId  = Clusters::OnOff::Commands::Toggle::Type::GetCommandId(),
        CommandId responseCommandId = Clusters::OnOff::Commands::Toggle::Type::GetCommandId()) :
        mResponse(response),
        mEndpointId(endpointId), mClusterId(clusterId), mRequestCommandId(requestCommandId), mResponseCommandId(responseCommandId)
    {}

    ~InteractionModelMessageRecorder() override
    {
        if (mExchangeContext != nullptr)
        {
            mExchangeContext->Close();
        }
    }

    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & payloadHeader, ExchangeDelegate *& newDelegate) override
    {
        newDelegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        mExchangeContext = ec;
        if (!firstMessageType.has_value())
        {
            firstMessageType = payloadHeader.GetMessageType();
        }

        if (payloadHeader.HasMessageType(Protocols::InteractionModel::MsgType::TimedRequest))
        {
            const auto status = mResponse == Response::kTimedInvokeSuccess ? Protocols::InteractionModel::Status::Success
                                                                           : Protocols::InteractionModel::Status::Failure;
            return StatusResponse::Send(status, ec, mResponse == Response::kTimedInvokeSuccess);
        }

        if (payloadHeader.HasMessageType(Protocols::InteractionModel::MsgType::StatusResponse))
        {
            if (onStatusResponse)
            {
                onStatusResponse();
            }
            return CHIP_NO_ERROR;
        }

        if (!payloadHeader.HasMessageType(Protocols::InteractionModel::MsgType::InvokeCommandRequest))
        {
            return CHIP_NO_ERROR;
        }

        invokeRequestCount++;
        if (mResponse == Response::kNoResponse || mResponse == Response::kTimedInvokeFailure)
        {
            return CHIP_NO_ERROR;
        }

        if (mResponse == Response::kStatusFailure)
        {
            return StatusResponse::Send(Protocols::InteractionModel::Status::Failure, ec, false /* aExpectResponse */);
        }

        if (mResponse == Response::kConflictingStatus)
        {
            return SendConflictingStatusResponses(ec);
        }

        if (mResponse == Response::kEmptyInvokeResponses)
        {
            return SendEmptyInvokeResponses(ec);
        }

        if (mResponse == Response::kTimedInvokeSuccess || mResponse == Response::kStatusSuccess)
        {
            return SendStatusResponse(ec, Protocols::InteractionModel::Status::Success);
        }

        if (mResponse == Response::kWrongStatusEndpoint)
        {
            return SendStatusResponse(ec, Protocols::InteractionModel::Status::Success, mEndpointId + 1, mClusterId,
                                      mRequestCommandId);
        }

        if (mResponse == Response::kWrongStatusCluster)
        {
            return SendStatusResponse(ec, Protocols::InteractionModel::Status::Success, mEndpointId, mClusterId + 1,
                                      mRequestCommandId);
        }

        if (mResponse == Response::kWrongStatusCommand)
        {
            return SendStatusResponse(ec, Protocols::InteractionModel::Status::Success, mEndpointId, mClusterId,
                                      mRequestCommandId + 1);
        }

        const CommandId responseCommandId = mResponse == Response::kWrongDataPath ? mRequestCommandId : mResponseCommandId;
        const EndpointId responseEndpoint = mResponse == Response::kWrongDataEndpoint ? mEndpointId + 1 : mEndpointId;
        const ClusterId responseCluster   = mResponse == Response::kWrongDataCluster ? mClusterId + 1 : mClusterId;
        return SendDataResponse(ec, responseCommandId, mResponse == Response::kChunkedData, responseEndpoint, responseCluster);
    }

    void OnResponseTimeout(Messaging::ExchangeContext * ec) override {}

    void OnExchangeClosing(Messaging::ExchangeContext * ec) override
    {
        if (mExchangeContext == ec)
        {
            mExchangeContext = nullptr;
        }
    }

    std::optional<uint8_t> firstMessageType;
    size_t invokeRequestCount = 0;
    std::function<void()> onStatusResponse;

private:
    CHIP_ERROR SendStatusResponse(Messaging::ExchangeContext * ec, Protocols::InteractionModel::Status status,
                                  EndpointId endpointId = kInvalidEndpointId)
    {
        return SendStatusResponse(ec, status, endpointId == kInvalidEndpointId ? mEndpointId : endpointId, mClusterId,
                                  mRequestCommandId);
    }

    CHIP_ERROR SendStatusResponse(Messaging::ExchangeContext * ec, Protocols::InteractionModel::Status status,
                                  EndpointId endpointId, ClusterId clusterId, CommandId commandId)
    {
        return SendInvokeResponse(
            ec,
            [status, endpointId, clusterId, commandId](InvokeResponseIB::Builder & invokeResponse) {
                CommandStatusIB::Builder & commandStatus = invokeResponse.CreateStatus();
                CommandPathIB::Builder & commandPath     = commandStatus.CreatePath();
                ReturnErrorOnFailure(
                    commandPath.EndpointId(endpointId).ClusterId(clusterId).CommandId(commandId).EndOfCommandPathIB());
                commandStatus.CreateErrorStatus().EncodeStatusIB(StatusIB(status));
                return commandStatus.EndOfCommandStatusIB();
            },
            false);
    }

    CHIP_ERROR SendDataResponse(Messaging::ExchangeContext * ec, CommandId responseCommandId, bool moreChunkedMessages,
                                EndpointId responseEndpoint, ClusterId responseCluster)
    {
        return SendInvokeResponse(
            ec,
            [responseCommandId, responseEndpoint, responseCluster](InvokeResponseIB::Builder & invokeResponse) {
                CommandDataIB::Builder & commandData = invokeResponse.CreateCommand();
                CommandPathIB::Builder & commandPath = commandData.CreatePath();
                ReturnErrorOnFailure(commandPath.EndpointId(responseEndpoint)
                                         .ClusterId(responseCluster)
                                         .CommandId(responseCommandId)
                                         .EndOfCommandPathIB());

                TLV::TLVWriter * writer = commandData.GetWriter();
                TLV::TLVType fields;
                ReturnErrorOnFailure(writer->StartContainer(TLV::ContextTag(to_underlying(CommandDataIB::Tag::kFields)),
                                                            TLV::kTLVType_Structure, fields));
                ReturnErrorOnFailure(writer->Put(TLV::ContextTag(0), static_cast<uint8_t>(42)));
                ReturnErrorOnFailure(writer->EndContainer(fields));
                return commandData.EndOfCommandDataIB();
            },
            moreChunkedMessages);
    }

    CHIP_ERROR SendConflictingStatusResponses(Messaging::ExchangeContext * ec)
    {
        System::PacketBufferHandle payload = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        VerifyOrReturnError(!payload.IsNull(), CHIP_ERROR_NO_MEMORY);
        System::PacketBufferTLVWriter writer;
        writer.Init(std::move(payload));

        InvokeResponseMessage::Builder message;
        ReturnErrorOnFailure(message.Init(&writer));
        message.SuppressResponse(false);
        InvokeResponseIBs::Builder & responses = message.CreateInvokeResponses();
        for (const Protocols::InteractionModel::Status status :
             { Protocols::InteractionModel::Status::Failure, Protocols::InteractionModel::Status::Success })
        {
            InvokeResponseIB::Builder & response     = responses.CreateInvokeResponse();
            CommandStatusIB::Builder & commandStatus = response.CreateStatus();
            CommandPathIB::Builder & commandPath     = commandStatus.CreatePath();
            ReturnErrorOnFailure(
                commandPath.EndpointId(mEndpointId).ClusterId(mClusterId).CommandId(mRequestCommandId).EndOfCommandPathIB());
            commandStatus.CreateErrorStatus().EncodeStatusIB(StatusIB(status));
            ReturnErrorOnFailure(commandStatus.EndOfCommandStatusIB());
            ReturnErrorOnFailure(response.EndOfInvokeResponseIB());
        }
        ReturnErrorOnFailure(responses.EndOfInvokeResponses());
        ReturnErrorOnFailure(message.EndOfInvokeResponseMessage());
        ReturnErrorOnFailure(writer.Finalize(&payload));
        return ec->SendMessage(Protocols::InteractionModel::MsgType::InvokeCommandResponse, std::move(payload));
    }

    CHIP_ERROR SendEmptyInvokeResponses(Messaging::ExchangeContext * ec)
    {
        System::PacketBufferHandle payload = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        VerifyOrReturnError(!payload.IsNull(), CHIP_ERROR_NO_MEMORY);
        System::PacketBufferTLVWriter writer;
        writer.Init(std::move(payload));

        InvokeResponseMessage::Builder message;
        ReturnErrorOnFailure(message.Init(&writer));
        message.SuppressResponse(false);
        ReturnErrorOnFailure(message.CreateInvokeResponses().EndOfInvokeResponses());
        ReturnErrorOnFailure(message.EndOfInvokeResponseMessage());
        ReturnErrorOnFailure(writer.Finalize(&payload));
        return ec->SendMessage(Protocols::InteractionModel::MsgType::InvokeCommandResponse, std::move(payload));
    }

    CHIP_ERROR SendInvokeResponse(Messaging::ExchangeContext * ec,
                                  const std::function<CHIP_ERROR(InvokeResponseIB::Builder &)> & encodeResponse,
                                  bool moreChunkedMessages)
    {
        System::PacketBufferHandle payload = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        VerifyOrReturnError(!payload.IsNull(), CHIP_ERROR_NO_MEMORY);
        System::PacketBufferTLVWriter writer;
        writer.Init(std::move(payload));

        InvokeResponseMessage::Builder message;
        ReturnErrorOnFailure(message.Init(&writer));
        message.SuppressResponse(false);
        InvokeResponseIBs::Builder & responses = message.CreateInvokeResponses();
        InvokeResponseIB::Builder & response   = responses.CreateInvokeResponse();
        ReturnErrorOnFailure(encodeResponse(response));
        ReturnErrorOnFailure(response.EndOfInvokeResponseIB());
        ReturnErrorOnFailure(responses.EndOfInvokeResponses());
        if (moreChunkedMessages)
        {
            message.MoreChunkedMessages(true);
        }
        ReturnErrorOnFailure(message.EndOfInvokeResponseMessage());
        ReturnErrorOnFailure(writer.Finalize(&payload));

        if (moreChunkedMessages)
        {
            return ec->SendMessage(Protocols::InteractionModel::MsgType::InvokeCommandResponse, std::move(payload),
                                   Messaging::SendMessageFlags::kExpectResponse);
        }
        return ec->SendMessage(Protocols::InteractionModel::MsgType::InvokeCommandResponse, std::move(payload));
    }

    Response mResponse;
    EndpointId mEndpointId;
    ClusterId mClusterId;
    CommandId mRequestCommandId;
    CommandId mResponseCommandId;
    Messaging::ExchangeContext * mExchangeContext = nullptr;
};

TEST_F(TestBindingHandlerWithManager, TrackedInvokeReportsPeerStatusResponses)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kStatusSuccess);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_TRUE(handle.IsInProgress());
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(responder.invokeRequestCount, 1u);
    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<StatusIB>(delegate.results[0]));
    EXPECT_EQ(std::get<StatusIB>(delegate.results[0]), StatusIB(Protocols::InteractionModel::Status::Success));
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsStatusResponseFromDifferentEndpoint)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kWrongStatusEndpoint);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_SCHEMA_MISMATCH);
    EXPECT_EQ(delegate.allCompleteCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsStatusResponseFromDifferentCluster)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kWrongStatusCluster);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_SCHEMA_MISMATCH);
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsStatusResponseWithDifferentCommand)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kWrongStatusCommand);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_SCHEMA_MISMATCH);
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeReportsPeerIMErrorStatus)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kStatusFailure);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<StatusIB>(delegate.results[0]));
    EXPECT_EQ(std::get<StatusIB>(delegate.results[0]), StatusIB(Protocols::InteractionModel::Status::Failure));
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeDecodesDataResponse)
{
    using TestCommand = Clusters::UnitTesting::Commands::TestSpecific::Type;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::UnitTesting::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kData, 2, Clusters::UnitTesting::Id,
                                              TestCommand::GetCommandId(),
                                              Clusters::UnitTesting::Commands::TestSpecificResponse::Type::GetCommandId());
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, TestCommand{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<StatusIB>(delegate.results[0]));
    EXPECT_EQ(std::get<StatusIB>(delegate.results[0]), StatusIB(Protocols::InteractionModel::Status::Success));
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsDataResponseFromDifferentEndpoint)
{
    using TestCommand = Clusters::UnitTesting::Commands::TestSpecific::Type;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::UnitTesting::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kWrongDataEndpoint, 2,
                                              Clusters::UnitTesting::Id, TestCommand::GetCommandId(),
                                              Clusters::UnitTesting::Commands::TestSpecificResponse::Type::GetCommandId());
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, TestCommand{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_SCHEMA_MISMATCH);
    EXPECT_EQ(delegate.allCompleteCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsDataResponseFromDifferentCluster)
{
    using TestCommand = Clusters::UnitTesting::Commands::TestSpecific::Type;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::UnitTesting::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kWrongDataCluster, 2,
                                              Clusters::UnitTesting::Id, TestCommand::GetCommandId(),
                                              Clusters::UnitTesting::Commands::TestSpecificResponse::Type::GetCommandId());
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, TestCommand{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_SCHEMA_MISMATCH);
    EXPECT_EQ(delegate.allCompleteCount, 1);
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsMismatchedDataResponsePath)
{
    using TestCommand = Clusters::UnitTesting::Commands::TestSpecific::Type;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::UnitTesting::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kWrongDataPath, 2,
                                              Clusters::UnitTesting::Id, TestCommand::GetCommandId(),
                                              Clusters::UnitTesting::Commands::TestSpecificResponse::Type::GetCommandId());
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, TestCommand{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_SCHEMA_MISMATCH);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeReportsEndOfTlvForEmptyInvokeResponses)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kEmptyInvokeResponses);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(responder.invokeRequestCount, 1u);
    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_END_OF_TLV);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeRejectsMultipleStatusResponses)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kConflictingStatus);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_INVALID_TLV_ELEMENT);
    EXPECT_EQ(delegate.allCompleteCount, 1);
}

TEST_F(TestBindingHandlerWithManager, CancellingTrackedInvokeAfterChunkedResponseKeepsTargetOwned)
{
    using TestCommand = Clusters::UnitTesting::Commands::TestSpecific::Type;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::UnitTesting::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kChunkedData, 2, Clusters::UnitTesting::Id,
                                              TestCommand::GetCommandId(),
                                              Clusters::UnitTesting::Commands::TestSpecificResponse::Type::GetCommandId());
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    responder.onStatusResponse = [&] { handle.Cancel(); };
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, TestCommand{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    ASSERT_EQ(responder.invokeRequestCount, 1u);
    ASSERT_FALSE(handle.IsInProgress());
    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
}

TEST_F(TestBindingHandlerWithManager, TrackedInvokeTimesOutWithoutPeerResponse)
{
    System::Clock::Internal::RAIIMockClock clock;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kNoResponse);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchOptions options;
    options.invokeResponseTimeout = System::Clock::Seconds32(1);
    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate, options),
              CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();
    ASSERT_TRUE(handle.IsInProgress());
    ASSERT_EQ(responder.invokeRequestCount, 1u);

    clock.AdvanceMonotonic(System::Clock::Seconds64(1));
    DrainAndServiceIO();

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, CancellingTrackedInvokeWhileAwaitingResponseSuppressesCallbacks)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kNoResponse);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();
    ASSERT_TRUE(handle.IsInProgress());
    ASSERT_EQ(responder.invokeRequestCount, 1u);

    handle.Cancel();
    DrainAndServiceIO();

    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, DestroyingTrackedHandleWhileInvokeAwaitsResponseSuppressesCallbacks)
{
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::OnOff::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kNoResponse);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    TestBindingDispatchDelegate delegate;
    auto handle = std::make_unique<BindingDispatchHandle>();
    ASSERT_EQ(mHandler.DispatchSimple(*handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();
    ASSERT_TRUE(handle->IsInProgress());
    ASSERT_EQ(responder.invokeRequestCount, 1u);

    handle.reset();
    DrainAndServiceIO();

    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
}

TEST_F(TestBindingHandlerWithManager, TrackedTimedInvokeUsesTimedRequestAndCompletes)
{
    using TimedCommand = Clusters::ClosureControl::Commands::Calibrate::Type;
    PendingResolver resolver;
    ASSERT_EQ(AddUnicastBinding(Clusters::ClosureControl::Id), CHIP_NO_ERROR);

    InteractionModelMessageRecorder responder(InteractionModelMessageRecorder::Response::kTimedInvokeSuccess, 2,
                                              Clusters::ClosureControl::Id, TimedCommand::GetCommandId(),
                                              TimedCommand::GetCommandId());
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &responder),
              CHIP_NO_ERROR);
    auto unregisterResponder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    ASSERT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, TimedCommand{}, delegate), CHIP_NO_ERROR);
    ASSERT_EQ(CompleteCaseSessionSetupForBoundPeer(), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(responder.firstMessageType, to_underlying(Protocols::InteractionModel::MsgType::TimedRequest));
    EXPECT_EQ(responder.invokeRequestCount, 1u);
    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<StatusIB>(delegate.results[0]));
    EXPECT_EQ(std::get<StatusIB>(delegate.results[0]), StatusIB(Protocols::InteractionModel::Status::Success));
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedTimedInvokeRejectsGroupBinding)
{
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForGroup(
                  GetAliceFabricIndex(), 0x010C, kLocalEndpoint, Clusters::ClosureControl::Id)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::ClosureControl::Commands::Calibrate::Type{}, delegate),
              CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchRejectsZeroInvokeResponseTimeoutBeforeCallbacks)
{
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x010E, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    BindingDispatchOptions options;
    options.invokeResponseTimeout = System::Clock::kZero;
    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate, options),
              CHIP_ERROR_INVALID_ARGUMENT);

    EXPECT_TRUE(delegate.results.empty());
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedDispatchReportsSynchronousCaseFailure)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  kUnknownFabricIndex, 0x1234, kLocalEndpoint, 1 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[0]));
    EXPECT_NE(std::get<CHIP_ERROR>(delegate.results[0]), CHIP_NO_ERROR);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TrackedHandleCancellationDuringGroupCallbackSuppressesUnicast)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x010B, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  kUnknownFabricIndex, 0x1234, kLocalEndpoint, 1 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    delegate.onTargetResult = [&] { handle.Cancel(); };
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);

    EXPECT_EQ(delegate.results.size(), 1u);
    EXPECT_EQ(delegate.allCompleteCount, 0);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, ShutdownDuringGroupCallbackFailsUnstartedUnicast)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x010B, kLocalEndpoint, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  kUnknownFabricIndex, 0x1234, kLocalEndpoint, 1 /* remote */, Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    delegate.onTargetResult = [&] { mHandler.Shutdown(); };
    EXPECT_EQ(mHandler.DispatchSimple(handle, kLocalEndpoint, Clusters::OnOff::Commands::Toggle::Type{}, delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 2u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[1]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[1]), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, PreflightRemovingLaterBindingReportsItNotFound)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    auto & bindingTable                       = mBindingManager.GetBindingTable();
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1234, kLocalEndpoint, 1 /* remote */,
                                                                      Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1235, kLocalEndpoint, 1 /* remote */,
                                                                      Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    bool removed = false;
    Platform::UniquePtr<BindingCommand> command(Platform::New<PreflightHookCommand>([&] {
        VerifyOrReturn(!removed);
        removed   = true;
        auto iter = bindingTable.begin();
        ++iter;
        EXPECT_EQ(bindingTable.RemoveAt(iter), CHIP_NO_ERROR);
    }));
    ASSERT_NE(command, nullptr);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 2u);
    ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(delegate.results[1]));
    EXPECT_EQ(std::get<CHIP_ERROR>(delegate.results[1]), CHIP_ERROR_NOT_FOUND);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, PreflightAddingBindingDoesNotAddTarget)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    auto & bindingTable                       = mBindingManager.GetBindingTable();
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1234, kLocalEndpoint, 1 /* remote */,
                                                                      Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    bool added = false;
    Platform::UniquePtr<BindingCommand> command(Platform::New<PreflightHookCommand>([&] {
        VerifyOrReturn(!added);
        added = true;
        EXPECT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1235, kLocalEndpoint,
                                                                          1 /* remote */, Clusters::OnOff::Id)),
                  CHIP_NO_ERROR);
    }));
    ASSERT_NE(command, nullptr);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), delegate), CHIP_NO_ERROR);

    EXPECT_EQ(delegate.results.size(), 1u);
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, ShutdownDuringPreflightFailsAllTargets)
{
    constexpr FabricIndex kUnknownFabricIndex = 200;
    auto & bindingTable                       = mBindingManager.GetBindingTable();
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1234, kLocalEndpoint, 1 /* remote */,
                                                                      Clusters::OnOff::Id)),
              CHIP_NO_ERROR);
    ASSERT_EQ(bindingTable.Add(Clusters::Binding::TableEntry::ForNode(kUnknownFabricIndex, 0x1235, kLocalEndpoint, 1 /* remote */,
                                                                      Clusters::OnOff::Id)),
              CHIP_NO_ERROR);

    Platform::UniquePtr<BindingCommand> command(Platform::New<PreflightHookCommand>([this] { mHandler.Shutdown(); }));
    ASSERT_NE(command, nullptr);

    BindingDispatchHandle handle;
    TestBindingDispatchDelegate delegate;
    EXPECT_EQ(mHandler.Dispatch(handle, kLocalEndpoint, std::move(command), delegate), CHIP_NO_ERROR);

    ASSERT_EQ(delegate.results.size(), 2u);
    for (const BindingTargetResult & result : delegate.results)
    {
        ASSERT_TRUE(std::holds_alternative<CHIP_ERROR>(result));
        EXPECT_EQ(std::get<CHIP_ERROR>(result), CHIP_ERROR_INCORRECT_STATE);
    }
    EXPECT_EQ(delegate.allCompleteCount, 1);
    EXPECT_FALSE(handle.IsInProgress());
}

TEST_F(TestBindingHandlerWithManager, TimedSimpleCommandSendsTimedRequestToUnicastTarget)
{
    InteractionModelMessageRecorder recorder(InteractionModelMessageRecorder::Response::kTimedInvokeFailure);
    ASSERT_EQ(GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id, &recorder),
              CHIP_NO_ERROR);
    auto unregisterRecorder = MakeDefer([&] {
        EXPECT_EQ(GetExchangeManager().UnregisterUnsolicitedMessageHandlerForProtocol(Protocols::InteractionModel::Id),
                  CHIP_NO_ERROR);
    });

    const SessionHandle session = GetSessionBobToAlice();
    const UnicastBindingTarget target{
        .exchangeManager = GetExchangeManager(),
        .session         = session,
        .endpoint        = 1,
    };

    SimpleBindingCommand<Clusters::ClosureControl::Commands::Calibrate::Type> command(
        Clusters::ClosureControl::Commands::Calibrate::Type{});
    EXPECT_SUCCESS(command.Dispatch(target));
    DrainAndServiceIO();

    EXPECT_EQ(recorder.firstMessageType, to_underlying(Protocols::InteractionModel::MsgType::TimedRequest));
}

TEST_F(TestBindingHandlerWithManager, TimedSimpleCommandSkipsGroupTarget)
{
    // Group keys let an untimed group command reach the transport, so a send count that stays unchanged
    // means the timed command was skipped rather than failing later in the send path.
    TestPersistentStorageDelegate groupStorage;
    Crypto::DefaultSessionKeystore keystore;
    Credentials::GroupDataProviderImpl groupDataProvider;
    groupDataProvider.SetStorageDelegate(&groupStorage);
    groupDataProvider.SetSessionKeystore(&keystore);
    ASSERT_EQ(groupDataProvider.Init(), CHIP_NO_ERROR);
    Credentials::SetGroupDataProvider(&groupDataProvider);
    auto clearGroupDataProvider = MakeDefer([&] {
        Credentials::SetGroupDataProvider(nullptr);
        groupDataProvider.Finish();
    });

    uint8_t compressedFabricIdBuffer[sizeof(CompressedFabricId)];
    MutableByteSpan compressedFabricId(compressedFabricIdBuffer);
    ASSERT_EQ(GetBobFabric()->GetCompressedFabricIdBytes(compressedFabricId), CHIP_NO_ERROR);
    ASSERT_EQ(GroupTesting::InitData(&groupDataProvider, GetBobFabricIndex(), compressedFabricId), CHIP_NO_ERROR);

    const GroupBindingTarget target{
        .exchangeManager = GetExchangeManager(),
        .fabricIndex     = GetBobFabricIndex(),
        .groupId         = GetFriendsGroupId(),
    };
    auto & loopback = GetLoopback();

    SimpleBindingCommand<Clusters::OnOff::Commands::Toggle::Type> untimedCommand(Clusters::OnOff::Commands::Toggle::Type{});
    const uint32_t sentBeforeUntimed = loopback.mSentMessageCount;
    EXPECT_SUCCESS(untimedCommand.Dispatch(target));
    ASSERT_GT(loopback.mSentMessageCount, sentBeforeUntimed);

    SimpleBindingCommand<Clusters::ClosureControl::Commands::Calibrate::Type> timedCommand(
        Clusters::ClosureControl::Commands::Calibrate::Type{});
    const uint32_t sentBeforeTimed = loopback.mSentMessageCount;
    EXPECT_EQ(timedCommand.Dispatch(target), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(loopback.mSentMessageCount, sentBeforeTimed);

    DrainAndServiceIO();
}

} // namespace
