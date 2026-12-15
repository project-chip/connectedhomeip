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
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/DefaultSessionKeystore.h>
#include <lib/dnssd/Resolver.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/Defer.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/TypeTraits.h>
#include <messaging/tests/MessagingContext.h>
#include <protocols/interaction_model/Constants.h>
#include <pw_unit_test/framework.h>

#include <optional>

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

struct CompletionRecord
{
    int count        = 0;
    CHIP_ERROR error = CHIP_NO_ERROR;

    static void Completed(const Clusters::Binding::TableEntry &, const Clusters::Binding::CommandResult & result, void * context)
    {
        auto & record = *static_cast<CompletionRecord *>(context);
        ++record.count;
        record.error = result.error;
    }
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

    CHIP_ERROR Dispatch(const BindingTarget & target, const BindingCommandOptions &, uint8_t, BindingCommandInvokeCompletionHandler,
                        void *) override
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

// A command cannot be retried after CASE setup fails, so the manager reports the terminal error and
// releases its context instead of leaving the endpoint busy indefinitely.
TEST_F(TestBindingHandlerWithManager, CommandCompletesWhenSessionSetupFails)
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

    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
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
    mBindingManager.RegisterBoundDeviceCommandChangedHandler(nullptr);

    int destructorCount = 0;
    DispatchRecord record;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(destructorCount, &record)), CHIP_ERROR_HANDLER_NOT_SET);
    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, PendingCommandIsCancelledOnManagerShutdown)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetAliceFabricIndex(), 0x1234 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);

    int destructorCount = 0;
    DispatchRecord record;
    CompletionRecord completion;
    auto command = MakeTestCommand(destructorCount, &record);
    ASSERT_NE(command, nullptr);
    BindingCommandOptions options{ .completionHandler = CompletionRecord::Completed, .context = &completion };
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, std::move(command), options), CHIP_NO_ERROR);
    EXPECT_EQ(completion.count, 0);
    EXPECT_EQ(destructorCount, 0);

    mBindingManager.Shutdown();

    EXPECT_EQ(record.count, 0);
    EXPECT_EQ(destructorCount, 1);
    EXPECT_EQ(completion.count, 1);
    EXPECT_EQ(completion.error, CHIP_ERROR_CANCELLED);
}

TEST_F(TestBindingHandlerWithManager, BusyCommandDoesNotDispatchAnyMatchingTarget)
{
    PendingResolver resolver;
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(
                  Clusters::Binding::TableEntry::ForGroup(GetAliceFabricIndex(), 0x0107, kLocalEndpoint, kTestClusterId)),
              CHIP_NO_ERROR);
    ASSERT_EQ(mBindingManager.GetBindingTable().Add(Clusters::Binding::TableEntry::ForNode(
                  GetAliceFabricIndex(), 0x1234 /* node */, kLocalEndpoint, 2 /* remote */, kTestClusterId)),
              CHIP_NO_ERROR);

    int firstDestructorCount = 0;
    DispatchRecord firstRecord;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(firstDestructorCount, &firstRecord)), CHIP_NO_ERROR);
    EXPECT_EQ(firstRecord.count, 1);
    EXPECT_EQ(firstDestructorCount, 0);

    int secondDestructorCount = 0;
    DispatchRecord secondRecord;
    EXPECT_EQ(mHandler.Dispatch(kLocalEndpoint, MakeTestCommand(secondDestructorCount, &secondRecord)), CHIP_ERROR_BUSY);
    EXPECT_EQ(secondRecord.count, 0);
    EXPECT_EQ(secondDestructorCount, 1);

    mBindingManager.Shutdown();
    EXPECT_EQ(firstDestructorCount, 1);
}

TEST_F(TestBindingHandlerWithManager, SimpleCommandSendsToGroupTarget)
{
    // No group keys are provisioned, so each send fails and is logged; the calls must still return normally.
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

/** Records the first Interaction Model message type the peer receives and rejects it with a failure status. */
class InteractionModelMessageRecorder : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & payloadHeader, ExchangeDelegate *& newDelegate) override
    {
        newDelegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        if (!firstMessageType.has_value())
        {
            firstMessageType = payloadHeader.GetMessageType();
        }
        return StatusResponse::Send(Protocols::InteractionModel::Status::Failure, ec, false /* aExpectResponse */);
    }

    void OnResponseTimeout(Messaging::ExchangeContext * ec) override {}

    std::optional<uint8_t> firstMessageType;
};

TEST_F(TestBindingHandlerWithManager, TimedSimpleCommandSendsTimedRequestToUnicastTarget)
{
    InteractionModelMessageRecorder recorder;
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
    EXPECT_EQ(command.Dispatch(target), CHIP_NO_ERROR);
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
    EXPECT_EQ(untimedCommand.Dispatch(target), CHIP_NO_ERROR);
    ASSERT_GT(loopback.mSentMessageCount, sentBeforeUntimed);

    SimpleBindingCommand<Clusters::ClosureControl::Commands::Calibrate::Type> timedCommand(
        Clusters::ClosureControl::Commands::Calibrate::Type{});
    const uint32_t sentBeforeTimed = loopback.mSentMessageCount;
    EXPECT_EQ(timedCommand.Dispatch(target), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(loopback.mSentMessageCount, sentBeforeTimed);

    DrainAndServiceIO();
}

} // namespace
