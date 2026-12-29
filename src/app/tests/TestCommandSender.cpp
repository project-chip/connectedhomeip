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

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <app/CommandPathParams.h>
#include <app/CommandSender.h>
#include <app/ConcreteCommandPath.h>
#include <app/MessageDef/CommandDataIB.h>
#include <app/MessageDef/CommandPathIB.h>
#include <app/MessageDef/InvokeRequestMessage.h>
#include <app/MessageDef/InvokeRequests.h>
#include <app/PendingResponseTrackerImpl.h>
#include <app/data-model/EncodableToTLV.h>
#include <app/data-model/Encode.h>
#include <clusters/OnOff/Commands.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/core/TLV.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeDelegate.h>
#include <messaging/ExchangeMgr.h>
#include <messaging/tests/MessagingContext.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/PlatformManager.h>
#include <protocols/interaction_model/Constants.h>
#include <pw_unit_test/framework.h>
#include <system/SystemPacketBuffer.h>
#include <system/TLVPacketBufferBackingStore.h>
#include <transport/tests/LoopbackTransportManager.h>

namespace chip {
namespace app {
namespace {

struct CommandSpec
{
    EndpointId endpoint = kInvalidEndpointId;
    std::optional<size_t> paddingBytes;
};

class PaddedPayload : public DataModel::EncodableToTLV
{
public:
    explicit PaddedPayload(size_t aLength) : mBytes(aLength) {}

    CHIP_ERROR EncodeTo(TLV::TLVWriter & aWriter, TLV::Tag aTag) const override
    {
        // Arbitrary context tag for the single dummy octet-string field; the
        // receiver only validates that CommandFields is a struct.
        constexpr uint8_t kPaddingFieldTag = 1;
        TLV::TLVType outer                 = TLV::kTLVType_NotSpecified;
        ReturnErrorOnFailure(aWriter.StartContainer(aTag, TLV::kTLVType_Structure, outer));
        ReturnErrorOnFailure(DataModel::Encode(aWriter, TLV::ContextTag(kPaddingFieldTag), ByteSpan(mBytes.data(), mBytes.size())));
        return aWriter.EndContainer(outer);
    }

private:
    std::vector<uint8_t> mBytes;
};

class NoOpCallback : public CommandSender::ExtendableCallback
{
public:
    void OnDone(CommandSender *) override {}
};

// Validates an encoded InvokeRequestMessage and extracts the target endpoint of
// each CommandDataIB. Decoding immediately on receipt keeps PacketBuffer usage
// bounded on fixed-size pool builds.
CHIP_ERROR DecodeInvokeRequest(System::PacketBufferHandle && aPayload, std::vector<EndpointId> & aEndpoints)
{
    System::PacketBufferTLVReader reader;
    reader.Init(std::move(aPayload));

    InvokeRequestMessage::Parser message;
    ReturnErrorOnFailure(message.Init(reader));

    InvokeRequests::Parser requests;
    ReturnErrorOnFailure(message.GetInvokeRequests(&requests));

    TLV::TLVReader requestsReader;
    requests.GetReader(&requestsReader);

    CHIP_ERROR err = CHIP_NO_ERROR;
    while ((err = requestsReader.Next()) == CHIP_NO_ERROR)
    {
        VerifyOrReturnError(requestsReader.GetTag() == TLV::AnonymousTag(), CHIP_ERROR_INVALID_TLV_TAG);

        CommandDataIB::Parser commandData;
        ReturnErrorOnFailure(commandData.Init(requestsReader));

        CommandPathIB::Parser commandPath;
        ReturnErrorOnFailure(commandData.GetPath(&commandPath));

        ConcreteCommandPath concretePath(0, 0, 0);
        ReturnErrorOnFailure(commandPath.GetConcreteCommandPath(concretePath));
        VerifyOrReturnError(concretePath.mClusterId == Clusters::OnOff::Id, CHIP_ERROR_INVALID_ARGUMENT);
        VerifyOrReturnError(concretePath.mCommandId == Clusters::OnOff::Commands::On::Id, CHIP_ERROR_INVALID_ARGUMENT);

        TLV::TLVReader fieldsReader;
        ReturnErrorOnFailure(commandData.GetFields(&fieldsReader));
        VerifyOrReturnError(fieldsReader.GetType() == TLV::kTLVType_Structure, CHIP_ERROR_WRONG_TLV_TYPE);

        uint16_t ref = 0;
        ReturnErrorOnFailure(commandData.GetRef(&ref));
        VerifyOrReturnError(ref == concretePath.mEndpointId, CHIP_ERROR_INVALID_ARGUMENT);

        aEndpoints.push_back(concretePath.mEndpointId);
    }

    VerifyOrReturnError(err == CHIP_END_OF_TLV, err);
    VerifyOrReturnError(!aEndpoints.empty(), CHIP_ERROR_INCORRECT_STATE);
    return message.ExitContainer();
}

class InvokeRequestCollector : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader &, ExchangeDelegate *& aNewDelegate) override
    {
        aNewDelegate = this;
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext *, const PayloadHeader &,
                                 System::PacketBufferHandle && aPayload) override
    {
        std::vector<EndpointId> endpoints;
        CHIP_ERROR err = DecodeInvokeRequest(std::move(aPayload), endpoints);
        EXPECT_SUCCESS(err);
        if (err == CHIP_NO_ERROR)
        {
            mBatches.push_back(std::move(endpoints));
        }
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(Messaging::ExchangeContext *) override {}

    std::vector<std::vector<EndpointId>> TakeBatches() { return std::exchange(mBatches, {}); }

private:
    std::vector<std::vector<EndpointId>> mBatches;
};

class LoopbackSession
{
public:
    ~LoopbackSession()
    {
        if (mHandlerRegistered)
        {
            EXPECT_SUCCESS(mMessaging.GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(
                Protocols::InteractionModel::MsgType::InvokeCommandRequest));
        }
        if (mMessagingInitialized)
        {
            mMessaging.Shutdown();
        }
        if (mPlatformInitialized)
        {
            mTransport.DrainAndServiceIO();
            DeviceLayer::PlatformMgr().Shutdown();
        }
        if (mTransportInitialized)
        {
            mTransport.Shutdown();
        }
    }

    CHIP_ERROR Init()
    {
        ReturnErrorOnFailure(mMemory.Init());
        ReturnErrorOnFailure(mTransport.Init());
        mTransportInitialized = true;
        ReturnErrorOnFailure(DeviceLayer::PlatformMgr().InitChipStack());
        mPlatformInitialized = true;
        ReturnErrorOnFailure(mMessaging.Init(&mTransport.GetTransportMgr(), &mTransport.GetIOContext()));
        mMessagingInitialized = true;
        ReturnErrorOnFailure(mMessaging.GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(
            Protocols::InteractionModel::MsgType::InvokeCommandRequest, &mCollector));
        mHandlerRegistered = true;
        return CHIP_NO_ERROR;
    }

    Messaging::ExchangeManager & ExchangeMgr() { return mMessaging.GetExchangeManager(); }
    SessionHandle Session() { return mMessaging.GetSessionBobToAlice(); }
    void DrainAndServiceIO() { mTransport.DrainAndServiceIO(); }
    std::vector<std::vector<EndpointId>> TakeBatches() { return mCollector.TakeBatches(); }

private:
    Testing::PlatformMemoryUser mMemory;
    Testing::LoopbackTransportManager mTransport;
    Testing::MessagingContext mMessaging;
    InvokeRequestCollector mCollector;
    bool mTransportInitialized = false;
    bool mPlatformInitialized  = false;
    bool mMessagingInitialized = false;
    bool mHandlerRegistered    = false;
};

std::vector<CommandSpec> OnOffRequests(EndpointId aFirst, size_t aCount)
{
    std::vector<CommandSpec> requests;
    requests.reserve(aCount);
    for (size_t i = 0; i < aCount; ++i)
    {
        requests.push_back(CommandSpec{ static_cast<EndpointId>(aFirst + i), std::nullopt });
    }
    return requests;
}

std::vector<EndpointId> EndpointRange(EndpointId aFirst, size_t aCount)
{
    std::vector<EndpointId> endpoints;
    endpoints.reserve(aCount);
    for (size_t i = 0; i < aCount; ++i)
    {
        endpoints.push_back(static_cast<EndpointId>(aFirst + i));
    }
    return endpoints;
}

std::vector<EndpointId> Flatten(const std::vector<std::vector<EndpointId>> & aBatches)
{
    std::vector<EndpointId> endpoints;
    for (const auto & batch : aBatches)
    {
        endpoints.insert(endpoints.end(), batch.begin(), batch.end());
    }
    return endpoints;
}

CHIP_ERROR AddCommand(CommandSender & aSender, const CommandSpec & aSpec)
{
    CommandPathParams path(aSpec.endpoint, /* groupId = */ 0, Clusters::OnOff::Id, Clusters::OnOff::Commands::On::Id,
                           CommandPathFlags::kEndpointIdValid);
    CommandSender::AddRequestDataParameters params;
    params.SetCommandRef(aSpec.endpoint);

    if (aSpec.paddingBytes.has_value())
    {
        PaddedPayload payload(*aSpec.paddingBytes);
        return aSender.AddRequestData(path, payload, params);
    }
    return aSender.AddRequestData(path, Clusters::OnOff::Commands::On::Type{}, params);
}

// Packs as many requests as fit into each CommandSender, flushing and starting
// a new CommandSender whenever AddRequestData returns CHIP_ERROR_NO_MEMORY.
std::vector<std::vector<EndpointId>> SendInBatches(LoopbackSession & aSession, const std::vector<CommandSpec> & aRequests)
{
    NoOpCallback callback;
    CommandSender::ConfigParameters config;
    config.SetRemoteMaxPathsPerInvoke(static_cast<uint16_t>(aRequests.size()));

    size_t next = 0;
    while (next < aRequests.size())
    {
        PendingResponseTrackerImpl tracker;
        // Suppress responses so SendCommandRequest closes the exchange immediately after sending.
        CommandSender sender(CommandSender::TestOnlyMarker{}, &callback, &aSession.ExchangeMgr(), std::nullopt, &tracker,
                             /* aIsTimedRequest = */ false, /* aSuppressResponse = */ true);
        if (sender.SetCommandSenderConfig(config) != CHIP_NO_ERROR)
        {
            ADD_FAILURE();
            break;
        }

        size_t addedInBatch = 0;
        while (next < aRequests.size())
        {
            CHIP_ERROR err = AddCommand(sender, aRequests[next]);
            if (err == CHIP_ERROR_NO_MEMORY)
            {
                break;
            }
            EXPECT_SUCCESS(err);
            if (err != CHIP_NO_ERROR)
            {
                return aSession.TakeBatches();
            }
            ++addedInBatch;
            ++next;
        }

        EXPECT_GT(addedInBatch, 0u);
        if (addedInBatch == 0)
        {
            break;
        }

        CHIP_ERROR sendErr = sender.SendCommandRequest(aSession.Session());
        EXPECT_SUCCESS(sendErr);
        if (sendErr != CHIP_NO_ERROR)
        {
            break;
        }
        aSession.DrainAndServiceIO();
    }

    return aSession.TakeBatches();
}

} // namespace

TEST(TestCommandSender, BatchedOnOffLargerThanOnePacket)
{
    LoopbackSession session;
    ASSERT_SUCCESS(session.Init());

    constexpr EndpointId kFirstEndpoint = 1;
    constexpr size_t kNumLights         = 64;

    const auto batches = SendInBatches(session, OnOffRequests(kFirstEndpoint, kNumLights));

    ASSERT_GT(batches.size(), 1u);
    EXPECT_EQ(Flatten(batches), EndpointRange(kFirstEndpoint, kNumLights));
}

TEST(TestCommandSender, BatchedInvokeOverflowAtEveryAlignment)
{
    LoopbackSession session;
    ASSERT_SUCCESS(session.Init());

    constexpr size_t kNumLights = 64;
    // Exceeds one OnOff::On CommandDataIB (20 bytes) so sweeping by 1 byte hits
    // every remaining-space alignment at the overflow boundary, including 0.
    constexpr size_t kMaxPaddingBytes = 24;
    const auto expected               = EndpointRange(/* aFirst = */ 0, kNumLights + 1);

    for (size_t pad = 0; pad <= kMaxPaddingBytes; ++pad)
    {
        auto requests = OnOffRequests(/* aFirst = */ 1, kNumLights);
        requests.insert(requests.begin(), CommandSpec{ /* endpoint = */ 0, pad });

        const auto batches = SendInBatches(session, requests);

        EXPECT_GT(batches.size(), 1u);
        EXPECT_EQ(Flatten(batches), expected);
    }
}

} // namespace app
} // namespace chip
