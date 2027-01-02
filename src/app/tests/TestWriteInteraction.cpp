/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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
#include <optional>
#include <utility>

#include <app-common/zap-generated/cluster-objects.h>
#include <app/InteractionModelEngine.h>
#include <app/MessageDef/StatusResponseMessage.h>
#include <app/SpecificationDefinedRevisions.h>
#include <app/reporting/tests/MockReportScheduler.h>
#include <app/tests/AppTestContext.h>
#include <app/tests/test-interaction-model-api.h>
#include <app/util/mock/MockNodeConfig.h>
#include <credentials/GroupDataProviderImpl.h>
#include <crypto/CHIPCryptoPAL.h>
#include <crypto/DefaultSessionKeystore.h>
#include <functional>
#include <lib/core/CHIPCore.h>
#include <lib/core/ErrorStr.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/core/TLV.h>
#include <lib/core/TLVDebug.h>
#include <lib/core/TLVUtilities.h>
#include <lib/support/Defer.h>
#include <lib/support/TestGroupData.h>
#include <lib/support/TestPersistentStorageDelegate.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <messaging/Flags.h>
#include <pw_unit_test/framework.h>
#include <transport/GroupSession.h>

namespace {

constexpr chip::DataVersion kAcceptedDataVersion = 5;
constexpr uint16_t kMaxGroupsPerFabric           = 5;
constexpr uint16_t kMaxGroupKeysPerFabric        = 8;

chip::TestPersistentStorageDelegate gTestStorage;
chip::Crypto::DefaultSessionKeystore gSessionKeystore;
chip::Credentials::GroupDataProviderImpl gGroupsProvider(kMaxGroupsPerFabric, kMaxGroupKeysPerFabric);

} // namespace

namespace chip {
namespace app {

using namespace chip::Testing;

const MockNodeConfig & TestMockNodeConfig()
{
    using namespace Clusters::Globals::Attributes;

    // clang-format off
    static const MockNodeConfig config({
        MockEndpointConfig(kRootEndpointId, {
            MockClusterConfig(Clusters::IcdManagement::Id, {
                ClusterRevision::Id, FeatureMap::Id,
                Clusters::IcdManagement::Attributes::OperatingMode::Id,
            }),
        }),
        MockEndpointConfig(kTestEndpointId, {
            MockClusterConfig(Clusters::UnitTesting::Id, {
                ClusterRevision::Id, FeatureMap::Id,
                Clusters::UnitTesting::Attributes::Boolean::Id,
                Clusters::UnitTesting::Attributes::Int16u::Id,
                Clusters::UnitTesting::Attributes::ListFabricScoped::Id,
                MockAttributeConfig(Clusters::UnitTesting::Attributes::ListStructOctetString::Id, ZCL_ARRAY_ATTRIBUTE_TYPE),
            }),
        }),
        MockEndpointConfig(kMockEndpoint1, {
            MockClusterConfig(MockClusterId(1), {
                ClusterRevision::Id, FeatureMap::Id,
            }, {
                MockEventId(1), MockEventId(2),
            }),
            MockClusterConfig(MockClusterId(2), {
                ClusterRevision::Id, FeatureMap::Id, MockAttributeId(1),
            }),
        }),
        MockEndpointConfig(kMockEndpoint2, {
            MockClusterConfig(MockClusterId(1), {
                ClusterRevision::Id, FeatureMap::Id,
            }),
            MockClusterConfig(MockClusterId(2), {
                ClusterRevision::Id, FeatureMap::Id, MockAttributeId(1), MockAttributeId(2),
            }),
            MockClusterConfig(MockClusterId(3), {
                ClusterRevision::Id, FeatureMap::Id, MockAttributeId(1), MockAttributeId(2), MockAttributeId(3),
            }),
        }),
        MockEndpointConfig(kMockEndpoint3, {
            MockClusterConfig(MockClusterId(1), {
                ClusterRevision::Id, FeatureMap::Id, MockAttributeId(1),
            }),
            MockClusterConfig(MockClusterId(2), {
                ClusterRevision::Id, FeatureMap::Id, MockAttributeId(1), MockAttributeId(2), MockAttributeId(3), MockAttributeId(4),
            }),
            MockClusterConfig(MockClusterId(3), {
                ClusterRevision::Id, FeatureMap::Id,
            }),
            MockClusterConfig(MockClusterId(4), {
                ClusterRevision::Id, FeatureMap::Id,
            }),
        }),
        /// For `TestWriteRoundtripWithClusterObjects` where path 2/3/4 is used
        MockEndpointConfig(2, {
            MockClusterConfig(3, {4}),
        })
    });
    // clang-format on
    return config;
}

class TestWriteInteraction : public chip::Testing::AppContext
{
public:
    void SetUp() override
    {
        AppContext::SetUp();

        gTestStorage.ClearStorage();
        gGroupsProvider.SetStorageDelegate(&gTestStorage);
        gGroupsProvider.SetSessionKeystore(&gSessionKeystore);
        ASSERT_EQ(gGroupsProvider.Init(), CHIP_NO_ERROR);
        chip::Credentials::SetGroupDataProvider(&gGroupsProvider);

        uint8_t buf[sizeof(chip::CompressedFabricId)];
        chip::MutableByteSpan span(buf);
        ASSERT_EQ(GetBobFabric()->GetCompressedFabricIdBytes(span), CHIP_NO_ERROR);
        ASSERT_EQ(chip::GroupTesting::InitData(&gGroupsProvider, GetBobFabricIndex(), span), CHIP_NO_ERROR);

        mOldProvider = InteractionModelEngine::GetInstance()->SetDataModelProvider(&TestImCustomDataModel::Instance());
        chip::Testing::SetMockNodeConfig(TestMockNodeConfig());
    }
    void TearDown() override
    {
        chip::Testing::ResetMockNodeConfig();
        InteractionModelEngine::GetInstance()->SetDataModelProvider(mOldProvider);
        chip::Credentials::GroupDataProvider * provider = chip::Credentials::GetGroupDataProvider();
        if (provider != nullptr)
        {
            provider->Finish();
        }
        AppContext::TearDown();
    }

    enum class EncodingMethod
    {
        Standard,      // Encoding using WriteClient::EncodeAttribute()
        PreencodedTLV, // Encoding using WriteClient::PutPreencodedAttribute()
    };

    enum class ListWriteTermination
    {
        kSessionReleased,
        kUnexpectedStatusResponse,
        kMalformedNextChunk,
        kFinalChunk,
    };

    void TestListWriteTermination(ListWriteTermination termination);

    void TestWriteClient();
    void TestWriteClientGroup();
    void TestWriteHandlerReceiveInvalidMessage();
    void TestWriteOptionalFlagsAfterReuse();
    void TestWriteOptionalFlagsInFinalChunk();
    void TestWriteSuppressResponseDefaults();
    void TestWriteHandlerListWriteEndAfterExchangeRelease();
    void TestWriteHandlerReceiveEmptyWriteRequest();
    void TestWriteInvalidMessage1();
    void TestWriteInvalidMessage2();
    void TestWriteInvalidMessage3();
    void TestWriteInvalidMessage4();
    void TestWriteInvalidMessage5();
    void TestWriteClientSuppressResponseFlowWithInvalidAttribute();
    void TestWriteClientTimedSuppressResponseNoAck();
    void TestWriteClientSuppressResponseRetransmitSendFailure();
    void TestWriteClientSuppressResponseStandaloneAckWhileAwaitingAck();
    void TestWriteClientSuppressResponseDestroyedWhileAwaitingAck();
    void TestWriteClientSuppressResponseWriteResponseThenSessionReleased();
    void TestWriteClientSuppressResponseDoneAtSendWithoutMRP();
    void TestSuppressedChunkedWriteDoesNotLeakHandler();
    void TestWriteClientRejectsSuppressedChunkedWrite();

    static void AddAttributeDataIB(WriteClient & aWriteClient, EncodingMethod encoding);
    static void AddInvalidAttributeDataIB(WriteClient & aWriteClient, EncodingMethod encoding);
    static void AddAttributeStatus(WriteHandler & aWriteHandler);
    static void GenerateWriteRequest(bool aIsTimedWrite, System::PacketBufferHandle & aPayload, bool aIncludeTimedRequest = true);
    static CHIP_ERROR GenerateOptionalFlagWriteRequest(System::PacketBufferHandle & payload, std::optional<bool> suppressResponse,
                                                       std::optional<bool> moreChunks, bool listWrite);
    void TestWriteHandlerOptionalRequestFlags();
    void TestWriteClientUnicastOmitsFalseRequestFlags();
    void TestWriteClientConstructionSessionIsEnforced();
    void TestWriteClientConstructionSessionDoesNotShift();
    void TestWriteClientReleasedConstructionSessionIsRejected();
    void TestWriteClientInactiveConstructionSessionIsRejected();
    void TestWriteClientRecreatedGroupSession();
    void TestWriteClientCompletionReleasesConstructionSession();
    void TestWriteClientRevision14ChunkedRequestFlags();
    static void GenerateSuppressResponseChunkedWriteRequest(System::PacketBufferHandle & aPayload);
    static void GenerateWriteResponse(System::PacketBufferHandle & aPayload);

private:
    chip::app::DataModel::Provider * mOldProvider = nullptr;
};

namespace {

class TestExchangeDelegate : public Messaging::ExchangeDelegate
{
public:
    Protocols::InteractionModel::Status mLastStatus = Protocols::InteractionModel::Status::Success;
    bool mLastStatusParsedSuccessfully              = false;

private:
    CHIP_ERROR UpdateLastStatus(System::PacketBufferHandle && payload)
    {
        StatusResponseMessage::Parser response;
        System::PacketBufferTLVReader reader;
        reader.Init(std::move(payload));
        ReturnErrorOnFailure(response.Init(reader));
        ReturnErrorOnFailure(response.GetStatus(mLastStatus));
        return CHIP_NO_ERROR;
    }

    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        if (payloadHeader.HasMessageType(Protocols::InteractionModel::MsgType::StatusResponse))
        {
            CHIP_ERROR err                = UpdateLastStatus(std::move(payload));
            mLastStatusParsedSuccessfully = (err == CHIP_NO_ERROR);
        }
        return CHIP_NO_ERROR;
    }

    void OnResponseTimeout(Messaging::ExchangeContext * ec) override {}
};

} // namespace

class TestWriteClientCallback : public chip::app::WriteClient::Callback
{
public:
    void ResetCounter() { mOnSuccessCalled = mOnErrorCalled = mOnDoneCalled = 0; }
    void OnResponse(const WriteClient * apWriteClient, const chip::app::ConcreteDataAttributePath & path, StatusIB status) override
    {
        mStatus = status;
        mOnSuccessCalled++;
    }
    void OnError(const WriteClient * apWriteClient, CHIP_ERROR chipError) override
    {
        mOnErrorCalled++;
        mLastErrorReason = app::StatusIB(chipError);
        mError           = chipError;
    }
    void OnDone(WriteClient * apWriteClient) override
    {
        mOnErrorCalledAtDone = mOnErrorCalled;
        mOnDoneCalled++;
    }

    int mOnSuccessCalled     = 0;
    int mOnErrorCalled       = 0;
    int mOnDoneCalled        = 0;
    int mOnErrorCalledAtDone = -1;
    StatusIB mStatus;
    StatusIB mLastErrorReason;
    CHIP_ERROR mError = CHIP_NO_ERROR;
};

namespace {

enum class ListWriteEndState
{
    kNotObserved,
    kNoExchange,
    kExchangeWithoutSession,
    kExchangeWithSession,
};

// Records list-write notifications and the exchange state visible during teardown.
class ListWriteNotificationProvider : public TestImCustomDataModel
{
public:
    void ListAttributeWriteNotification(const ConcreteAttributePath & path, DataModel::ListWriteOperation operation,
                                        FabricIndex accessingFabric) override
    {
        mNotificationCount++;
        mLastPath      = path;
        mLastOperation = operation;
        mLastFabric    = accessingFabric;

        if (operation != DataModel::ListWriteOperation::kListWriteBegin && mExchangeHolder != nullptr)
        {
            const auto * exchange = mExchangeHolder->Get();
            if (exchange == nullptr)
            {
                mListWriteEndState = ListWriteEndState::kNoExchange;
            }
            else
            {
                mListWriteEndState = exchange->HasSessionHandle() ? ListWriteEndState::kExchangeWithSession
                                                                  : ListWriteEndState::kExchangeWithoutSession;
            }
        }
    }

    const Messaging::ExchangeHolder * mExchangeHolder = nullptr;
    ListWriteEndState mListWriteEndState              = ListWriteEndState::kNotObserved;
    uint32_t mNotificationCount                       = 0;
    std::optional<ConcreteAttributePath> mLastPath;
    DataModel::ListWriteOperation mLastOperation = DataModel::ListWriteOperation::kListWriteBegin;
    FabricIndex mLastFabric                      = kUndefinedFabricIndex;
};

// Decodes the written value as a character string, as a cluster would.
class CharStringWriteProvider : public TestImCustomDataModel
{
public:
    DataModel::ActionReturnStatus WriteAttribute(const DataModel::WriteAttributeRequest &, AttributeValueDecoder & decoder) override
    {
        CharSpan value;
        return decoder.Decode(value);
    }
};

} // namespace

void TestWriteInteraction::AddAttributeDataIB(WriteClient & aWriteClient, EncodingMethod encoding = EncodingMethod::Standard)
{
    AttributePathParams attributePathParams;
    bool attributeValue              = true;
    attributePathParams.mEndpointId  = kTestEndpointId;
    attributePathParams.mClusterId   = Clusters::UnitTesting::Id;
    attributePathParams.mAttributeId = Clusters::UnitTesting::Attributes::Boolean::Id;

    switch (encoding)
    {
    case EncodingMethod::Standard:

        EXPECT_EQ(aWriteClient.EncodeAttribute(attributePathParams, attributeValue), CHIP_NO_ERROR);
        break;

    case EncodingMethod::PreencodedTLV:

        // Encode AttributeData into TLV
        uint8_t buffer[5];
        TLV::TLVWriter writer;
        writer.Init(buffer, sizeof(buffer));
        TLV::TLVType outerContainer;

        EXPECT_EQ(CHIP_NO_ERROR, writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerContainer));
        EXPECT_EQ(CHIP_NO_ERROR, writer.PutBoolean(TLV::ContextTag(1), attributeValue));
        EXPECT_EQ(CHIP_NO_ERROR, writer.EndContainer(outerContainer));

        // Put Preencoded Data into AttributeDataIB
        TLV::TLVReader reader;
        reader.Init(buffer, writer.GetLengthWritten());
        EXPECT_SUCCESS(reader.Next());
        EXPECT_EQ(aWriteClient.PutPreencodedAttribute(ConcreteDataAttributePath(attributePathParams.mEndpointId,
                                                                                attributePathParams.mClusterId,
                                                                                attributePathParams.mAttributeId),
                                                      reader),
                  CHIP_NO_ERROR);
    }
}

void TestWriteInteraction::AddInvalidAttributeDataIB(WriteClient & aWriteClient, EncodingMethod encoding)
{
    AttributePathParams attributePathParams;
    bool attributeValue              = true;
    attributePathParams.mEndpointId  = kTestEndpointId;
    attributePathParams.mClusterId   = Clusters::UnitTesting::Id;
    attributePathParams.mAttributeId = 9999; // Invalid attribute ID

    switch (encoding)
    {
    case EncodingMethod::Standard:

        EXPECT_EQ(aWriteClient.EncodeAttribute(attributePathParams, attributeValue), CHIP_NO_ERROR);
        break;

    case EncodingMethod::PreencodedTLV:

        // Encode AttributeData into TLV
        uint8_t buffer[5];
        TLV::TLVWriter writer;
        writer.Init(buffer, sizeof(buffer));
        TLV::TLVType outerContainer;

        EXPECT_EQ(CHIP_NO_ERROR, writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerContainer));
        EXPECT_EQ(CHIP_NO_ERROR, writer.PutBoolean(TLV::ContextTag(1), attributeValue));
        EXPECT_EQ(CHIP_NO_ERROR, writer.EndContainer(outerContainer));

        // Put Preencoded Data into AttributeDataIB
        TLV::TLVReader reader;
        reader.Init(buffer, writer.GetLengthWritten());
        EXPECT_SUCCESS(reader.Next());
        EXPECT_EQ(aWriteClient.PutPreencodedAttribute(ConcreteDataAttributePath(attributePathParams.mEndpointId,
                                                                                attributePathParams.mClusterId,
                                                                                attributePathParams.mAttributeId),
                                                      reader),
                  CHIP_NO_ERROR);
    }
}

void TestWriteInteraction::AddAttributeStatus(WriteHandler & aWriteHandler)
{
    ConcreteAttributePath attributePath(2, 3, 4);

    EXPECT_EQ(aWriteHandler.AddStatus(attributePath, Protocols::InteractionModel::Status::Success), CHIP_NO_ERROR);
}

void TestWriteInteraction::GenerateWriteRequest(bool aIsTimedWrite, System::PacketBufferHandle & aPayload,
                                                bool aIncludeTimedRequest)
{
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(aPayload));

    WriteRequestMessage::Builder writeRequestBuilder;
    EXPECT_EQ(writeRequestBuilder.Init(&writer), CHIP_NO_ERROR);
    if (aIncludeTimedRequest)
    {
        writeRequestBuilder.TimedRequest(aIsTimedWrite);
        EXPECT_EQ(writeRequestBuilder.GetError(), CHIP_NO_ERROR);
    }
    AttributeDataIBs::Builder & attributeDataIBsBuilder = writeRequestBuilder.CreateWriteRequests();
    EXPECT_EQ(writeRequestBuilder.GetError(), CHIP_NO_ERROR);
    AttributeDataIB::Builder & attributeDataIBBuilder = attributeDataIBsBuilder.CreateAttributeDataIBBuilder();
    EXPECT_EQ(attributeDataIBsBuilder.GetError(), CHIP_NO_ERROR);

    attributeDataIBBuilder.DataVersion(0);
    EXPECT_EQ(attributeDataIBBuilder.GetError(), CHIP_NO_ERROR);
    AttributePathIB::Builder & attributePathBuilder = attributeDataIBBuilder.CreatePath();
    EXPECT_EQ(attributePathBuilder.GetError(), CHIP_NO_ERROR);
    EXPECT_EQ(attributePathBuilder.Node(1)
                  .Endpoint(2)
                  .Cluster(3)
                  .Attribute(4)
                  .ListIndex(DataModel::Nullable<ListIndex>())
                  .EndOfAttributePathIB(),
              CHIP_NO_ERROR);

    // Construct attribute data
    {
        chip::TLV::TLVWriter * pWriter = attributeDataIBBuilder.GetWriter();
        chip::TLV::TLVType dummyType   = chip::TLV::kTLVType_NotSpecified;
        EXPECT_EQ(
            pWriter->StartContainer(chip::TLV::ContextTag(AttributeDataIB::Tag::kData), chip::TLV::kTLVType_Structure, dummyType),
            CHIP_NO_ERROR);

        EXPECT_EQ(pWriter->PutBoolean(chip::TLV::ContextTag(1), true), CHIP_NO_ERROR);

        EXPECT_EQ(pWriter->EndContainer(dummyType), CHIP_NO_ERROR);
    }

    EXPECT_SUCCESS(attributeDataIBBuilder.EndOfAttributeDataIB());
    EXPECT_EQ(attributeDataIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(attributeDataIBsBuilder.EndOfAttributeDataIBs());
    EXPECT_EQ(attributeDataIBsBuilder.GetError(), CHIP_NO_ERROR);
    EXPECT_SUCCESS(writeRequestBuilder.EndOfWriteRequestMessage());
    EXPECT_EQ(writeRequestBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_EQ(writer.Finalize(&aPayload), CHIP_NO_ERROR);
}

// Builds a single WriteRequest that combines SuppressResponse=true with MoreChunkedMessages=true on one valid
// AttributeDataIB. A conformant WriteClient never emits this combination; it is constructed directly here to
// exercise the first-chunk handler lifecycle on the receive path.
void TestWriteInteraction::GenerateSuppressResponseChunkedWriteRequest(System::PacketBufferHandle & aPayload)
{
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(aPayload));

    WriteRequestMessage::Builder writeRequestBuilder;
    EXPECT_SUCCESS(writeRequestBuilder.Init(&writer));
    writeRequestBuilder.SuppressResponse(true);
    writeRequestBuilder.TimedRequest(false);
    EXPECT_SUCCESS(writeRequestBuilder.GetError());
    AttributeDataIBs::Builder & attributeDataIBsBuilder = writeRequestBuilder.CreateWriteRequests();
    EXPECT_SUCCESS(writeRequestBuilder.GetError());
    AttributeDataIB::Builder & attributeDataIBBuilder = attributeDataIBsBuilder.CreateAttributeDataIBBuilder();
    EXPECT_SUCCESS(attributeDataIBsBuilder.GetError());

    attributeDataIBBuilder.DataVersion(0);
    EXPECT_SUCCESS(attributeDataIBBuilder.GetError());
    AttributePathIB::Builder & attributePathBuilder = attributeDataIBBuilder.CreatePath();
    EXPECT_SUCCESS(attributePathBuilder.GetError());
    EXPECT_SUCCESS(attributePathBuilder.Node(1)
                       .Endpoint(2)
                       .Cluster(3)
                       .Attribute(4)
                       .ListIndex(DataModel::Nullable<ListIndex>())
                       .EndOfAttributePathIB());

    {
        chip::TLV::TLVWriter * pWriter = attributeDataIBBuilder.GetWriter();
        chip::TLV::TLVType dummyType   = chip::TLV::kTLVType_NotSpecified;
        EXPECT_SUCCESS(
            pWriter->StartContainer(chip::TLV::ContextTag(AttributeDataIB::Tag::kData), chip::TLV::kTLVType_Structure, dummyType));
        EXPECT_SUCCESS(pWriter->PutBoolean(chip::TLV::ContextTag(1), true));
        EXPECT_SUCCESS(pWriter->EndContainer(dummyType));
    }

    EXPECT_SUCCESS(attributeDataIBBuilder.EndOfAttributeDataIB());
    EXPECT_SUCCESS(attributeDataIBBuilder.GetError());

    EXPECT_SUCCESS(attributeDataIBsBuilder.EndOfAttributeDataIBs());
    EXPECT_SUCCESS(attributeDataIBsBuilder.GetError());
    // MoreChunkedMessages is emitted after the AttributeDataIBs, mirroring WriteClient::FinishMessage.
    EXPECT_SUCCESS(writeRequestBuilder.MoreChunkedMessages(true).EndOfWriteRequestMessage());
    EXPECT_SUCCESS(writeRequestBuilder.GetError());

    EXPECT_SUCCESS(writer.Finalize(&aPayload));
}

CHIP_ERROR TestWriteInteraction::GenerateOptionalFlagWriteRequest(System::PacketBufferHandle & payload,
                                                                  std::optional<bool> suppressResponse,
                                                                  std::optional<bool> moreChunks, bool listWrite)
{
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(payload));
    WriteRequestMessage::Builder request;
    ReturnErrorOnFailure(request.Init(&writer));
    if (suppressResponse.has_value())
    {
        request.SuppressResponse(suppressResponse.value());
    }
    request.TimedRequest(false);
    ReturnErrorOnFailure(request.GetError());
    auto & requests = request.CreateWriteRequests();
    ReturnErrorOnFailure(request.GetError());
    auto & attribute = requests.CreateAttributeDataIBBuilder();
    ReturnErrorOnFailure(requests.GetError());
    auto & path = attribute.CreatePath();
    ReturnErrorOnFailure(attribute.GetError());
    path.Endpoint(kTestEndpointId).Cluster(Clusters::UnitTesting::Id);
    if (listWrite)
    {
        path.Attribute(Clusters::UnitTesting::Attributes::ListStructOctetString::Id);
    }
    else
    {
        path.Attribute(Clusters::UnitTesting::Attributes::Boolean::Id);
    }
    ReturnErrorOnFailure(path.EndOfAttributePathIB());
    if (listWrite)
    {
        TLV::TLVType container;
        ReturnErrorOnFailure(writer.StartContainer(TLV::ContextTag(AttributeDataIB::Tag::kData), TLV::kTLVType_Array, container));
        ReturnErrorOnFailure(writer.EndContainer(container));
    }
    else
    {
        ReturnErrorOnFailure(writer.PutBoolean(TLV::ContextTag(AttributeDataIB::Tag::kData), true));
    }
    ReturnErrorOnFailure(attribute.EndOfAttributeDataIB());
    ReturnErrorOnFailure(requests.EndOfAttributeDataIBs());
    if (moreChunks.has_value())
    {
        request.MoreChunkedMessages(moreChunks.value());
    }
    ReturnErrorOnFailure(request.EndOfWriteRequestMessage());
    return writer.Finalize(&payload);
}

void TestWriteInteraction::GenerateWriteResponse(System::PacketBufferHandle & aPayload)
{
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(aPayload));

    WriteResponseMessage::Builder writeResponseBuilder;
    EXPECT_EQ(writeResponseBuilder.Init(&writer), CHIP_NO_ERROR);
    AttributeStatusIBs::Builder & attributeStatusesBuilder = writeResponseBuilder.CreateWriteResponses();
    EXPECT_EQ(attributeStatusesBuilder.GetError(), CHIP_NO_ERROR);
    AttributeStatusIB::Builder & attributeStatusIBBuilder = attributeStatusesBuilder.CreateAttributeStatus();
    EXPECT_EQ(attributeStatusIBBuilder.GetError(), CHIP_NO_ERROR);

    AttributePathIB::Builder & attributePathBuilder = attributeStatusIBBuilder.CreatePath();
    EXPECT_EQ(attributePathBuilder.GetError(), CHIP_NO_ERROR);
    EXPECT_EQ(attributePathBuilder.Node(1)
                  .Endpoint(2)
                  .Cluster(3)
                  .Attribute(4)
                  .ListIndex(DataModel::Nullable<ListIndex>())
                  .EndOfAttributePathIB(),
              CHIP_NO_ERROR);

    StatusIB::Builder & statusIBBuilder = attributeStatusIBBuilder.CreateErrorStatus();
    StatusIB statusIB;
    statusIB.mStatus = chip::Protocols::InteractionModel::Status::InvalidSubscription;
    EXPECT_EQ(statusIBBuilder.GetError(), CHIP_NO_ERROR);
    statusIBBuilder.EncodeStatusIB(statusIB);
    EXPECT_EQ(statusIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(attributeStatusIBBuilder.EndOfAttributeStatusIB());
    EXPECT_EQ(attributeStatusIBBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_SUCCESS(attributeStatusesBuilder.EndOfAttributeStatuses());
    EXPECT_EQ(attributeStatusesBuilder.GetError(), CHIP_NO_ERROR);
    EXPECT_SUCCESS(writeResponseBuilder.EndOfWriteResponseMessage());
    EXPECT_EQ(writeResponseBuilder.GetError(), CHIP_NO_ERROR);

    EXPECT_EQ(writer.Finalize(&aPayload), CHIP_NO_ERROR);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClient)
{

    for (EncodingMethod encoding : { EncodingMethod::Standard, EncodingMethod::PreencodedTLV })
    {
        TestWriteClientCallback callback;
        app::WriteClient writeClient(&GetExchangeManager(), &callback, std::nullopt, /* aTimedWriteTimeoutMs = */ NullOptional);

        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        AddAttributeDataIB(writeClient, encoding);

        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

        DrainAndServiceIO();

        GenerateWriteResponse(buf);

        EXPECT_EQ(writeClient.ProcessWriteResponseMessage(std::move(buf)), CHIP_NO_ERROR);

        writeClient.Close();

        Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);
    }
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientGroup)
{
    using chip::Revision::kFirstRevisionWithOptionalRequestFlags;

    for (EncodingMethod encodingMethod : { EncodingMethod::Standard, EncodingMethod::PreencodedTLV })
    {
        for (bool passSessionAtConstruction : { false, true })
        {
            for (std::optional<uint16_t> fallbackRevision :
                 { std::optional<uint16_t>(), std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags - 1),
                   std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags) })
            {
                TestWriteClientCallback callback;
                SessionHandle groupSession = GetSessionBobToFriends();
                app::WriteClient writeClient(&GetExchangeManager(), &callback,
                                             passSessionAtConstruction ? OptionalSessionHandleRef(groupSession) : std::nullopt,
                                             /* aTimedWriteTimeoutMs = */ NullOptional);
                const bool expectOmitted =
                    fallbackRevision.has_value() && *fallbackRevision >= kFirstRevisionWithOptionalRequestFlags;
                if (fallbackRevision.has_value())
                {
                    ASSERT_SUCCESS(writeClient.SetFallbackPeerInteractionModelRevision(fallbackRevision));
                }

                AddAttributeDataIB(writeClient, encodingMethod);

                // The fallback revision cannot change once encoding started; the rejected call must not change the
                // encoding checked below.
                ASSERT_EQ(writeClient.mState, WriteClient::State::AddAttribute);
                const std::optional<uint16_t> otherRevision =
                    expectOmitted ? std::optional<uint16_t>() : std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags);
                EXPECT_EQ(writeClient.SetFallbackPeerInteractionModelRevision(otherRevision), CHIP_ERROR_INCORRECT_STATE);

                chip::Testing::MessageCapturer messageLog(*this);
                ASSERT_SUCCESS(writeClient.SendWriteRequest(groupSession));

                DrainAndServiceIO();

                ASSERT_EQ(messageLog.MessageCount(), 1u);
                ASSERT_TRUE(messageLog.IsMessageType(0, chip::Protocols::InteractionModel::MsgType::WriteRequest));
                System::PacketBufferTLVReader reader;
                reader.Init(messageLog.MessagePayload(0).Retain());
                WriteRequestMessage::Parser parser;
                ASSERT_SUCCESS(parser.Init(reader));
                bool flag = true;
                // Groupcast has no peer revision, so the fields are omitted only if the caller provided a fallback revision
                // that allows it.
                if (expectOmitted)
                {
                    EXPECT_EQ(parser.GetSuppressResponse(&flag), CHIP_END_OF_TLV);
                    EXPECT_EQ(parser.GetTimedRequest(&flag), CHIP_END_OF_TLV);
                }
                else
                {
                    ASSERT_SUCCESS(parser.GetSuppressResponse(&flag));
                    EXPECT_FALSE(flag);
                    flag = true;
                    ASSERT_SUCCESS(parser.GetTimedRequest(&flag));
                    EXPECT_FALSE(flag);
                }

                EXPECT_EQ(writeClient.mState, WriteClient::State::AwaitingDestruction);
                EXPECT_EQ(callback.mOnDoneCalled, 1);
                EXPECT_EQ(callback.mOnSuccessCalled, 0);
                EXPECT_EQ(callback.mOnErrorCalled, 0);
                EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
            }
        }
    }
}

TEST_F(TestWriteInteraction, TestWriteClientGroupcastEncodingIsEnforced)
{
    const AttributePathParams path(Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);

    // A WriteClient constructed for a group session does not encode the fields a unicast peer may require,
    // so it cannot send unicast.
    {
        TestWriteClientCallback callback;
        SessionHandle groupSession = GetSessionBobToFriends();
        app::WriteClient writeClient(&GetExchangeManager(), &callback, groupSession, /* aTimedWriteTimeoutMs = */ NullOptional);
        EXPECT_SUCCESS(writeClient.EncodeAttribute(path, true));
        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // A WriteClient constructed for a unicast session cannot send groupcast.
    {
        TestWriteClientCallback callback;
        SessionHandle unicastSession = GetSessionBobToAlice();
        app::WriteClient writeClient(&GetExchangeManager(), &callback, unicastSession, /* aTimedWriteTimeoutMs = */ NullOptional);
        EXPECT_SUCCESS(writeClient.EncodeAttribute(path, true));
        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToFriends()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // Groupcast cannot be timed: the first attribute is rejected when the group session is passed at construction,
    // and the send is rejected otherwise.
    {
        TestWriteClientCallback callback;
        SessionHandle groupSession = GetSessionBobToFriends();
        app::WriteClient timedClient(&GetExchangeManager(), &callback, groupSession, MakeOptional(static_cast<uint16_t>(1000)));
        EXPECT_EQ(timedClient.EncodeAttribute(path, true), CHIP_ERROR_INVALID_ARGUMENT);
    }
    {
        TestWriteClientCallback callback;
        app::WriteClient timedClient(&GetExchangeManager(), &callback, std::nullopt, MakeOptional(static_cast<uint16_t>(1000)));
        ASSERT_SUCCESS(timedClient.EncodeAttribute(path, true));
        EXPECT_EQ(timedClient.SendWriteRequest(GetSessionBobToFriends()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // The test-only flag override cannot make a timed group request valid.
    {
        TestWriteClientCallback callback;
        SessionHandle groupSession = GetSessionBobToFriends();
        app::WriteClient writeClient(&GetExchangeManager(), &callback, groupSession, NullOptional,
                                     /* aTimedRequestFieldValue = */ true, WriteClient::TestOnlyOverrideTimedRequestFieldTag{});
        EXPECT_EQ(writeClient.EncodeAttribute(path, true), CHIP_ERROR_INVALID_ARGUMENT);
    }
    {
        TestWriteClientCallback callback;
        app::WriteClient writeClient(&GetExchangeManager(), &callback, std::nullopt, NullOptional,
                                     /* aTimedRequestFieldValue = */ true, WriteClient::TestOnlyOverrideTimedRequestFieldTag{});
        ASSERT_SUCCESS(writeClient.EncodeAttribute(path, true));
        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToFriends()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientUnicastOmitsFalseRequestFlags)
{
    struct EncodedFlags
    {
        CHIP_ERROR suppressResponseError;
        bool suppressResponse;
        CHIP_ERROR timedRequestError;
        bool timedRequest;
    };

    auto encodeUnicastWrite = [this](std::optional<uint16_t> aPeerRevision, bool aIsTimedWrite, bool aSuppressResponse,
                                     std::optional<uint16_t> aFallbackRevision = std::nullopt) {
        SessionParameters peerParameters;
        peerParameters.SetMRPConfig(GetDefaultMRPConfig());
        if (aPeerRevision.has_value())
        {
            peerParameters.SetInteractionModelRevision(*aPeerRevision);
        }
        SessionHandle session = GetSessionBobToAlice();
        session->AsSecureSession()->SetRemoteSessionParameters(peerParameters);

        TestWriteClientCallback callback;
        app::WriteClient writeClient(&GetExchangeManager(), &callback, session,
                                     aIsTimedWrite ? MakeOptional(static_cast<uint16_t>(1000)) : NullOptional, aSuppressResponse);
        if (aFallbackRevision.has_value())
        {
            EXPECT_SUCCESS(writeClient.SetFallbackPeerInteractionModelRevision(aFallbackRevision));
        }
        EXPECT_SUCCESS(writeClient.EncodeAttribute(
            AttributePathParams(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id), true));
        EXPECT_SUCCESS(writeClient.FinalizeMessage(/* aHasMoreChunks = */ false));

        System::PacketBufferHandle encoded = writeClient.mChunks.PopHead();
        EXPECT_FALSE(encoded.IsNull());

        System::PacketBufferTLVReader reader;
        reader.Init(encoded.CloneData());
        WriteRequestMessage::Parser parser;
        EXPECT_SUCCESS(parser.Init(reader));

        EncodedFlags flags{ CHIP_NO_ERROR, true, CHIP_NO_ERROR, true };
        flags.suppressResponseError = parser.GetSuppressResponse(&flags.suppressResponse);
        flags.timedRequestError     = parser.GetTimedRequest(&flags.timedRequest);
        return flags;
    };

    using chip::Revision::kFirstRevisionWithOptionalRequestFlags;

    // The peer accepts omission: only a TRUE value is encoded.
    EncodedFlags flags =
        encodeUnicastWrite(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedWrite = */ false, /* aSuppressResponse = */ false);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);

    flags = encodeUnicastWrite(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedWrite = */ true, /* aSuppressResponse = */ false);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_SUCCESS(flags.timedRequestError);
    EXPECT_TRUE(flags.timedRequest);

    flags = encodeUnicastWrite(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedWrite = */ false, /* aSuppressResponse = */ true);
    EXPECT_SUCCESS(flags.suppressResponseError);
    EXPECT_TRUE(flags.suppressResponse);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);

    // An older or unknown peer revision requires both fields.
    for (std::optional<uint16_t> peerRevision :
         { std::optional<uint16_t>(kFirstRevisionWithOptionalRequestFlags - 1), std::optional<uint16_t>() })
    {
        flags = encodeUnicastWrite(peerRevision, /* aIsTimedWrite = */ false, /* aSuppressResponse = */ false);
        EXPECT_SUCCESS(flags.suppressResponseError);
        EXPECT_FALSE(flags.suppressResponse);
        EXPECT_SUCCESS(flags.timedRequestError);
        EXPECT_FALSE(flags.timedRequest);
    }

    // The assumed revision is used only when the session does not report a revision.
    flags = encodeUnicastWrite(std::nullopt, /* aIsTimedWrite = */ false, /* aSuppressResponse = */ false,
                               kFirstRevisionWithOptionalRequestFlags);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);

    flags = encodeUnicastWrite(std::nullopt, /* aIsTimedWrite = */ true, /* aSuppressResponse = */ false,
                               kFirstRevisionWithOptionalRequestFlags);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_SUCCESS(flags.timedRequestError);
    EXPECT_TRUE(flags.timedRequest);

    // A revision reported by the session always wins over the assumed revision.
    flags = encodeUnicastWrite(kFirstRevisionWithOptionalRequestFlags - 1, /* aIsTimedWrite = */ false,
                               /* aSuppressResponse = */ false, kFirstRevisionWithOptionalRequestFlags);
    EXPECT_SUCCESS(flags.suppressResponseError);
    EXPECT_SUCCESS(flags.timedRequestError);

    flags = encodeUnicastWrite(kFirstRevisionWithOptionalRequestFlags, /* aIsTimedWrite = */ false,
                               /* aSuppressResponse = */ false, kFirstRevisionWithOptionalRequestFlags - 1);
    EXPECT_EQ(flags.suppressResponseError, CHIP_END_OF_TLV);
    EXPECT_EQ(flags.timedRequestError, CHIP_END_OF_TLV);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientConstructionSessionIsEnforced)
{
    const AttributePathParams path(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);

    auto setPeerRevision = [this](std::optional<uint16_t> aPeerRevision) {
        SessionParameters peerParameters;
        peerParameters.SetMRPConfig(GetDefaultMRPConfig());
        if (aPeerRevision.has_value())
        {
            peerParameters.SetInteractionModelRevision(*aPeerRevision);
        }
        GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(peerParameters);
    };

    using chip::Revision::kFirstRevisionWithOptionalRequestFlags;

    // A send session that is not the construction session is rejected, even when both are unicast.
    {
        TestWriteClientCallback callback;
        SessionHandle session = GetSessionBobToAlice();
        app::WriteClient writeClient(&GetExchangeManager(), &callback, session, /* aTimedWriteTimeoutMs = */ NullOptional);
        EXPECT_SUCCESS(writeClient.EncodeAttribute(path, true));
        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionAliceToBob()), CHIP_ERROR_INVALID_ARGUMENT);
    }

    // Without a session at construction, the request can be sent on any session.
    {
        setPeerRevision(kFirstRevisionWithOptionalRequestFlags);
        TestWriteClientCallback callback;
        app::WriteClient writeClient(&GetExchangeManager(), &callback, std::nullopt, /* aTimedWriteTimeoutMs = */ NullOptional);
        EXPECT_SUCCESS(writeClient.EncodeAttribute(path, true));
        ASSERT_SUCCESS(writeClient.SendWriteRequest(GetSessionBobToAlice()));
        DrainAndServiceIO();
        EXPECT_EQ(callback.mOnSuccessCalled, 1);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 1);
    }

    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientConstructionSessionDoesNotShift)
{
    ExpireSessionBobToAlice();
    ExpireSessionAliceToBob();
    ASSERT_SUCCESS(CreateCASESessionBobToAlice());
    ASSERT_SUCCESS(CreateCASESessionAliceToBob());

    const AttributePathParams path(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);
    SessionHandle originalSession = GetSessionBobToAlice();
    TestWriteClientCallback callback;
    app::WriteClient originalClient(&GetExchangeManager(), &callback, originalSession, NullOptional);
    app::WriteClient replacementClient(&GetExchangeManager(), &callback, originalSession, NullOptional);
    ASSERT_SUCCESS(originalClient.EncodeAttribute(path, true));
    ASSERT_SUCCESS(replacementClient.EncodeAttribute(path, true));

    SessionHolder replacement;
    ASSERT_SUCCESS(GetSecureSessionManager().InjectCaseSessionWithTestKey(
        replacement, 0x1234, 0x2345, GetBobFabric()->GetNodeId(), GetAliceFabric()->GetNodeId(), GetBobFabricIndex(),
        GetAliceAddress(), CryptoContext::SessionRole::kInitiator));
    auto replacementSession = replacement.Get();
    ASSERT_TRUE(replacementSession.HasValue());
    EXPECT_EQ(originalSession->GetPeer(), replacementSession.Value()->GetPeer());
    EXPECT_FALSE(originalSession == replacementSession.Value());
    GetSecureSessionManager().GetSecureSessions().NewerSessionAvailable(replacementSession.Value()->AsSecureSession());

    EXPECT_EQ(replacementClient.SendWriteRequest(replacementSession.Value()), CHIP_ERROR_INVALID_ARGUMENT);
    ASSERT_SUCCESS(originalClient.SendWriteRequest(originalSession));
    DrainAndServiceIO();
    EXPECT_EQ(callback.mOnSuccessCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientReleasedConstructionSessionIsRejected)
{
    const AttributePathParams path(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);
    SessionHandle session = GetSessionBobToAlice();
    TestWriteClientCallback callback;
    app::WriteClient writeClient(&GetExchangeManager(), &callback, session, NullOptional);
    ASSERT_SUCCESS(writeClient.EncodeAttribute(path, true));
    ExpireSessionBobToAlice();

    EXPECT_EQ(writeClient.EncodeAttribute(path, false), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(writeClient.SendWriteRequest(session), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(callback.mOnDoneCalled, 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientInactiveConstructionSessionIsRejected)
{
    const AttributePathParams path(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);
    SessionHandle session = GetSessionBobToAlice();
    ExpireSessionBobToAlice();
    ASSERT_FALSE(session->IsActiveSession());

    TestWriteClientCallback callback;
    app::WriteClient writeClient(&GetExchangeManager(), &callback, session, NullOptional);
    EXPECT_EQ(writeClient.EncodeAttribute(path, true), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(writeClient.SendWriteRequest(session), CHIP_ERROR_INCORRECT_STATE);
    EXPECT_EQ(callback.mOnDoneCalled, 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientRecreatedGroupSession)
{
    const AttributePathParams path(Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);
    TestWriteClientCallback callback;
    std::unique_ptr<app::WriteClient> writeClient;
    {
        Transport::OutgoingGroupSession constructionSession(GetFriendsGroupId(), GetBobFabricIndex());
        SessionHandle session(constructionSession);
        writeClient = std::make_unique<app::WriteClient>(&GetExchangeManager(), &callback, session, NullOptional);
    }
    ASSERT_SUCCESS(writeClient->EncodeAttribute(path, true));

    Transport::OutgoingGroupSession differentGroup(static_cast<GroupId>(GetFriendsGroupId() + 1), GetBobFabricIndex());
    EXPECT_EQ(writeClient->SendWriteRequest(SessionHandle(differentGroup)), CHIP_ERROR_INVALID_ARGUMENT);
    Transport::OutgoingGroupSession differentFabric(GetFriendsGroupId(), GetAliceFabricIndex());
    EXPECT_EQ(writeClient->SendWriteRequest(SessionHandle(differentFabric)), CHIP_ERROR_INVALID_ARGUMENT);

    Transport::OutgoingGroupSession equivalentSession(GetFriendsGroupId(), GetBobFabricIndex());
    ASSERT_SUCCESS(writeClient->SendWriteRequest(SessionHandle(equivalentSession)));
    DrainAndServiceIO();
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientCompletionReleasesConstructionSession)
{
    const AttributePathParams path(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);
    SessionHandle session     = GetSessionBobToAlice();
    auto * secureSession      = session->AsSecureSession();
    const auto referenceCount = secureSession->GetReferenceCount();
    TestWriteClientCallback callback;
    app::WriteClient writeClient(&GetExchangeManager(), &callback, session, NullOptional);
    EXPECT_EQ(secureSession->GetReferenceCount(), referenceCount + 1);
    ASSERT_SUCCESS(writeClient.EncodeAttribute(path, true));
    ASSERT_SUCCESS(writeClient.SendWriteRequest(session));
    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(secureSession->GetReferenceCount(), referenceCount);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientRevision14ChunkedRequestFlags)
{
    SessionHandle session = GetSessionBobToAlice();
    SessionParameters parameters;
    parameters.SetMRPConfig(GetDefaultMRPConfig());
    parameters.SetInteractionModelRevision(Revision::kFirstRevisionWithOptionalRequestFlags);
    session->AsSecureSession()->SetRemoteSessionParameters(parameters);

    TestWriteClientCallback callback;
    app::WriteClient writeClient(&GetExchangeManager(), &callback, session, NullOptional,
                                 static_cast<uint16_t>(kMaxSecureSduLengthBytes - 128));
    const AttributePathParams path(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id);
    constexpr int kAttributeCount = 12;
    for (int index = 0; index < kAttributeCount; ++index)
    {
        ASSERT_SUCCESS(writeClient.EncodeAttribute(path, true));
    }
    ASSERT_TRUE(writeClient.IsWriteRequestChunked());

    chip::Testing::MessageCapturer messages(*this);
    ASSERT_SUCCESS(writeClient.SendWriteRequest(session));
    DrainAndServiceIO();
    EXPECT_EQ(callback.mOnSuccessCalled, kAttributeCount);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_TRUE(callback.mStatus.IsSuccess());

    size_t requestCount        = 0;
    bool previousHasMoreChunks = true;
    for (size_t index = 0; index < messages.MessageCount(); ++index)
    {
        if (!messages.IsMessageType(index, Protocols::InteractionModel::MsgType::WriteRequest))
        {
            continue;
        }
        EXPECT_TRUE(previousHasMoreChunks);
        System::PacketBufferTLVReader reader;
        reader.Init(messages.MessagePayload(index).Retain());
        WriteRequestMessage::Parser parser;
        ASSERT_SUCCESS(parser.Init(reader));
        bool flag = true;
        EXPECT_EQ(parser.GetSuppressResponse(&flag), CHIP_END_OF_TLV);
        EXPECT_EQ(parser.GetTimedRequest(&flag), CHIP_END_OF_TLV);
        ASSERT_SUCCESS(parser.GetMoreChunkedMessages(&previousHasMoreChunks));
        ++requestCount;
    }
    EXPECT_GT(requestCount, 1u);
    EXPECT_FALSE(previousHasMoreChunks);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
}

TEST_F(TestWriteInteraction, TestWriteHandler)
{
    using namespace Protocols::InteractionModel;

    constexpr bool allBooleans[] = { true, false };
    for (auto messageIsTimed : allBooleans)
    {
        for (auto transactionIsTimed : allBooleans)
        {

            app::WriteHandler writeHandler;

            System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

            EXPECT_SUCCESS(writeHandler.Init(chip::app::InteractionModelEngine::GetInstance()->GetDataModelProvider(),
                                             chip::app::InteractionModelEngine::GetInstance()));

            GenerateWriteRequest(messageIsTimed, buf);

            TestExchangeDelegate delegate;
            Messaging::ExchangeContext * exchange = NewExchangeToBob(&delegate);

            Status status = writeHandler.OnWriteRequest(exchange, std::move(buf), transactionIsTimed);
            if (messageIsTimed == transactionIsTimed)
            {
                EXPECT_EQ(status, Status::Success);
            }
            else
            {
                EXPECT_EQ(status, Status::TimedRequestMismatch);
            }

            DrainAndServiceIO();

            Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
            EXPECT_EQ(rm->TestGetCountRetransTable(), 0);
        }
    }
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteOptionalFlagsAfterReuse)
{
    using namespace Protocols::InteractionModel;
    const std::optional<bool> encodings[] = { std::nullopt, false };
    for (const bool toBob : { true, false })
    {
        for (const auto moreChunks : encodings)
        {
            for (const bool reuse : { false, true })
            {
                WriteHandler handler;
                TestExchangeDelegate delegate;
                auto cleanup = MakeDefer([&] {
                    handler.Close();
                    DrainAndServiceIO();
                });
                if (reuse)
                {
                    ASSERT_SUCCESS(handler.Init(&TestImCustomDataModel::Instance(), InteractionModelEngine::GetInstance()));
                    auto payload = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
                    ASSERT_FALSE(payload.IsNull());
                    ASSERT_SUCCESS(GenerateOptionalFlagWriteRequest(payload, false, true, false));
                    auto * exchange = toBob ? NewExchangeToBob(&delegate) : NewExchangeToAlice(&delegate);
                    ASSERT_NE(exchange, nullptr);
                    ASSERT_EQ(handler.OnWriteRequest(exchange, std::move(payload), false), Status::Success);
                    ASSERT_FALSE(handler.IsFree());
                    ASSERT_TRUE(handler.mStateFlags.Has(WriteHandler::StateBits::kHasMoreChunks));
                    handler.mStateFlags.Set(WriteHandler::StateBits::kIsTimedRequest);
                    handler.mStateFlags.Set(WriteHandler::StateBits::kSuppressResponse);
                    handler.mStateFlags.Set(WriteHandler::StateBits::kProcessingAttributeIsList);
                    handler.mStateFlags.Set(WriteHandler::StateBits::kAttributeWriteSuccessful);
                    handler.Close();
                    EXPECT_FALSE(handler.mStateFlags.HasAny());
                    DrainAndServiceIO();
                }

                ASSERT_SUCCESS(handler.Init(&TestImCustomDataModel::Instance(), InteractionModelEngine::GetInstance()));
                auto payload = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
                ASSERT_FALSE(payload.IsNull());
                ASSERT_SUCCESS(GenerateOptionalFlagWriteRequest(payload, std::nullopt, moreChunks, false));
                auto * exchange = toBob ? NewExchangeToBob(&delegate) : NewExchangeToAlice(&delegate);
                ASSERT_NE(exchange, nullptr);
                const auto sentBefore = GetLoopback().mSentMessageCount;
                ASSERT_EQ(handler.OnWriteRequest(exchange, std::move(payload), false), Status::Success);
                EXPECT_TRUE(handler.IsFree());
                EXPECT_FALSE(handler.mStateFlags.Has(WriteHandler::StateBits::kHasMoreChunks));
                EXPECT_EQ(GetLoopback().mSentMessageCount, sentBefore + 1);
                handler.Close();
                DrainAndServiceIO();
                EXPECT_EQ(GetExchangeManager().GetReliableMessageMgr()->TestGetCountRetransTable(), 0);
            }
        }
    }
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteOptionalFlagsInFinalChunk)
{
    using namespace Protocols::InteractionModel;
    const std::optional<bool> encodings[] = { std::nullopt, false };
    for (const bool toBob : { true, false })
    {
        for (const auto moreChunks : encodings)
        {
            ListWriteNotificationProvider provider;
            WriteHandler handler;
            TestExchangeDelegate delegate;
            auto cleanup = MakeDefer([&] {
                handler.Close();
                DrainAndServiceIO();
            });
            ASSERT_SUCCESS(handler.Init(&provider, InteractionModelEngine::GetInstance()));
            auto payload = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
            ASSERT_FALSE(payload.IsNull());
            ASSERT_SUCCESS(GenerateOptionalFlagWriteRequest(payload, false, true, true));
            auto * exchange = toBob ? NewExchangeToBob(&delegate) : NewExchangeToAlice(&delegate);
            ASSERT_NE(exchange, nullptr);
            const FabricIndex fabric = exchange->GetSessionHandle()->GetFabricIndex();
            ASSERT_EQ(handler.OnWriteRequest(exchange, std::move(payload), false), Status::Success);
            ASSERT_FALSE(handler.IsFree());
            ASSERT_TRUE(exchange->IsResponseExpected());
            ASSERT_EQ(provider.mNotificationCount, 1u);
            EXPECT_EQ(provider.mLastOperation, DataModel::ListWriteOperation::kListWriteBegin);
            EXPECT_EQ(provider.mLastFabric, fabric);

            payload = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
            ASSERT_FALSE(payload.IsNull());
            ASSERT_SUCCESS(GenerateOptionalFlagWriteRequest(payload, std::nullopt, moreChunks, true));
            GetExchangeManager().GetReliableMessageMgr()->ClearRetransTable(exchange);
            const auto sentBefore = GetLoopback().mSentMessageCount;
            PayloadHeader header;
            header.SetMessageType(MsgType::WriteRequest);
            EXPECT_EQ(exchange->HandleMessage(0, header, {}, std::move(payload)), CHIP_NO_ERROR);
            EXPECT_TRUE(handler.IsFree());
            EXPECT_FALSE(handler.mStateFlags.Has(WriteHandler::StateBits::kHasMoreChunks));
            EXPECT_EQ(GetLoopback().mSentMessageCount, sentBefore + 1);
            EXPECT_EQ(provider.mNotificationCount, 2u);
            EXPECT_EQ(provider.mLastOperation, DataModel::ListWriteOperation::kListWriteSuccess);
            EXPECT_EQ(provider.mLastFabric, fabric);
            handler.Close();
            DrainAndServiceIO();
            EXPECT_EQ(GetExchangeManager().GetReliableMessageMgr()->TestGetCountRetransTable(), 0);
        }
    }
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteSuppressResponseDefaults)
{
    using namespace Protocols::InteractionModel;
    const std::optional<bool> encodings[] = { std::nullopt, false, true };
    for (const bool toBob : { true, false })
    {
        for (const auto suppressResponse : encodings)
        {
            WriteHandler handler;
            TestExchangeDelegate delegate;
            auto cleanup = MakeDefer([&] {
                handler.Close();
                DrainAndServiceIO();
            });
            ASSERT_SUCCESS(handler.Init(&TestImCustomDataModel::Instance(), InteractionModelEngine::GetInstance()));
            handler.mStateFlags.Set(WriteHandler::StateBits::kSuppressResponse);
            auto payload = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
            ASSERT_FALSE(payload.IsNull());
            ASSERT_SUCCESS(GenerateOptionalFlagWriteRequest(payload, suppressResponse, false, false));
            auto * exchange = toBob ? NewExchangeToBob(&delegate) : NewExchangeToAlice(&delegate);
            ASSERT_NE(exchange, nullptr);
            const auto sentBefore = GetLoopback().mSentMessageCount;
            EXPECT_EQ(handler.OnWriteRequest(exchange, std::move(payload), false), Status::Success);
            EXPECT_TRUE(handler.IsFree());
            EXPECT_EQ(GetLoopback().mSentMessageCount, sentBefore + (suppressResponse.value_or(false) ? 0u : 1u));
            handler.Close();
            DrainAndServiceIO();
            EXPECT_EQ(GetExchangeManager().GetReliableMessageMgr()->TestGetCountRetransTable(), 0);
        }
    }
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteHandlerListWriteEndAfterExchangeRelease)
{
    using namespace Protocols::InteractionModel;

    ListWriteNotificationProvider provider;
    WriteHandler writeHandler;
    auto cleanup = MakeDefer([&] {
        writeHandler.Close();
        DrainAndServiceIO();
    });
    const AttributePathParams attributePath(kTestEndpointId, Clusters::UnitTesting::Id,
                                            Clusters::UnitTesting::Attributes::ListStructOctetString::Id);
    const ConcreteAttributePath concretePath(attributePath.mEndpointId, attributePath.mClusterId, attributePath.mAttributeId);

    for (const bool toBob : { true, false })
    {
        ASSERT_SUCCESS(writeHandler.Init(&provider, InteractionModelEngine::GetInstance()));
        TestWriteClientCallback writeCallback;
        WriteClient writeClient(&GetExchangeManager(), &writeCallback, std::nullopt, NullOptional);
        ASSERT_SUCCESS(writeClient.EncodeAttribute(attributePath, DataModel::List<uint8_t>()));
        ASSERT_SUCCESS(writeClient.FinalizeMessage(true /* aHasMoreChunks */));
        ASSERT_FALSE(writeClient.mChunks.IsNull());

        TestExchangeDelegate delegate;
        Messaging::ExchangeContext * exchange = toBob ? NewExchangeToBob(&delegate) : NewExchangeToAlice(&delegate);
        ASSERT_NE(exchange, nullptr);
        const FabricIndex fabricIndex = exchange->GetSessionHandle()->GetFabricIndex();
        ASSERT_NE(fabricIndex, kUndefinedFabricIndex);
        ASSERT_EQ(fabricIndex, toBob ? GetAliceFabricIndex() : GetBobFabricIndex());
        const uint32_t notificationCount = provider.mNotificationCount;

        ASSERT_EQ(writeHandler.OnWriteRequest(exchange, writeClient.mChunks.PopHead(), false /* aIsTimedWrite */), Status::Success);
        ASSERT_FALSE(writeHandler.IsFree());
        ASSERT_TRUE(writeHandler.mProcessingAttributePath.HasValue());
        ASSERT_TRUE(writeHandler.mStateFlags.Has(WriteHandler::StateBits::kProcessingAttributeIsList));
        EXPECT_EQ(writeHandler.GetAccessingFabricIndex(), fabricIndex);
        EXPECT_EQ(provider.mNotificationCount, notificationCount + 1);
        EXPECT_EQ(provider.mLastPath, concretePath);
        EXPECT_EQ(provider.mLastOperation, DataModel::ListWriteOperation::kListWriteBegin);
        EXPECT_EQ(provider.mLastFabric, fabricIndex);

        writeHandler.mExchangeCtx.Release();
        ASSERT_EQ(writeHandler.mExchangeCtx.Get(), nullptr);
        writeHandler.Close();

        EXPECT_EQ(provider.mNotificationCount, notificationCount + 2);
        EXPECT_EQ(provider.mLastPath, concretePath);
        EXPECT_EQ(provider.mLastOperation, DataModel::ListWriteOperation::kListWriteFailure);
        EXPECT_EQ(provider.mLastFabric, fabricIndex);
        EXPECT_FALSE(writeHandler.mProcessingAttributePath.HasValue());
        EXPECT_TRUE(writeHandler.IsFree());
        EXPECT_EQ(writeHandler.GetAccessingFabricIndex(), kUndefinedFabricIndex);

        writeHandler.Close();
        EXPECT_EQ(provider.mNotificationCount, notificationCount + 2);
        DrainAndServiceIO();
        EXPECT_EQ(GetExchangeManager().GetReliableMessageMgr()->TestGetCountRetransTable(), 0);
    }
}

void TestWriteInteraction::TestListWriteTermination(ListWriteTermination termination)
{
    using namespace Protocols::InteractionModel;

    ListWriteNotificationProvider provider;
    WriteHandler writeHandler;
    provider.mExchangeHolder          = &writeHandler.mExchangeCtx;
    const auto initialMessagesToDrop  = GetLoopback().mNumMessagesToDrop;
    const auto initialMessagesToAllow = GetLoopback().mNumMessagesToAllowBeforeDropping;
    const auto initialDroppedMessages = GetLoopback().mDroppedMessageCount;
    auto restoreLoopback              = MakeDefer([&] {
        GetLoopback().mNumMessagesToDrop                = initialMessagesToDrop;
        GetLoopback().mNumMessagesToAllowBeforeDropping = initialMessagesToAllow;
        GetLoopback().mDroppedMessageCount              = initialDroppedMessages;
    });
    auto cleanup                      = MakeDefer([&] {
        provider.mExchangeHolder = &writeHandler.mExchangeCtx;
        writeHandler.Close();
        DrainAndServiceIO();
    });
    const AttributePathParams attributePath(kTestEndpointId, Clusters::UnitTesting::Id,
                                            Clusters::UnitTesting::Attributes::ListStructOctetString::Id);
    const ConcreteAttributePath concretePath(attributePath.mEndpointId, attributePath.mClusterId, attributePath.mAttributeId);

    for (const bool toBob : { true, false })
    {
        ASSERT_SUCCESS(writeHandler.Init(&provider, InteractionModelEngine::GetInstance()));
        if (termination == ListWriteTermination::kSessionReleased)
        {
            // Drop the response so queued traffic cannot enter a recreated test session with the fixture's reused keys.
            GetLoopback().mNumMessagesToDrop                = 1;
            GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
        }
        TestWriteClientCallback writeCallback;
        WriteClient writeClient(&GetExchangeManager(), &writeCallback, std::nullopt, NullOptional);
        ASSERT_SUCCESS(writeClient.EncodeAttribute(attributePath, DataModel::List<uint8_t>()));
        ASSERT_SUCCESS(writeClient.FinalizeMessage(true /* aHasMoreChunks */));
        ASSERT_FALSE(writeClient.mChunks.IsNull());

        TestExchangeDelegate delegate;
        Messaging::ExchangeContext * exchange = toBob ? NewExchangeToBob(&delegate) : NewExchangeToAlice(&delegate);
        ASSERT_NE(exchange, nullptr);
        const FabricIndex fabricIndex = exchange->GetSessionHandle()->GetFabricIndex();
        ASSERT_EQ(fabricIndex, toBob ? GetAliceFabricIndex() : GetBobFabricIndex());
        const uint32_t notificationCount = provider.mNotificationCount;

        ASSERT_EQ(writeHandler.OnWriteRequest(exchange, writeClient.mChunks.PopHead(), false /* aIsTimedWrite */), Status::Success);
        ASSERT_FALSE(writeHandler.IsFree());
        ASSERT_TRUE(writeHandler.mProcessingAttributePath.HasValue());
        ASSERT_TRUE(writeHandler.mStateFlags.Has(WriteHandler::StateBits::kProcessingAttributeIsList));
        ASSERT_TRUE(exchange->IsResponseExpected());
        ASSERT_FALSE(exchange->IsSendExpected());
        ASSERT_EQ(writeHandler.mExchangeCtx.Get(), exchange);
        EXPECT_EQ(provider.mNotificationCount, notificationCount + 1);
        EXPECT_EQ(provider.mLastPath, concretePath);
        EXPECT_EQ(provider.mLastOperation, DataModel::ListWriteOperation::kListWriteBegin);
        EXPECT_EQ(provider.mLastFabric, fabricIndex);

        if (termination == ListWriteTermination::kSessionReleased)
        {
            if (toBob)
            {
                ExpireSessionAliceToBob();
            }
            else
            {
                ExpireSessionBobToAlice();
            }
        }
        else
        {
            PayloadHeader payloadHeader;
            System::PacketBufferHandle payload;
            if (termination == ListWriteTermination::kFinalChunk)
            {
                WriteClient finalWriteClient(&GetExchangeManager(), &writeCallback, std::nullopt, NullOptional);
                ASSERT_SUCCESS(finalWriteClient.EncodeAttribute(attributePath, DataModel::List<uint8_t>()));
                ASSERT_SUCCESS(finalWriteClient.FinalizeMessage(false /* aHasMoreChunks */));
                ASSERT_FALSE(finalWriteClient.mChunks.IsNull());
                payload = finalWriteClient.mChunks.PopHead();
                payloadHeader.SetMessageType(MsgType::WriteRequest);
            }
            else
            {
                payload = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
                ASSERT_FALSE(payload.IsNull());
                if (termination == ListWriteTermination::kUnexpectedStatusResponse)
                {
                    System::PacketBufferTLVWriter writer;
                    writer.Init(std::move(payload));
                    StatusResponseMessage::Builder response;
                    ASSERT_SUCCESS(response.Init(&writer));
                    response.Status(Status::Success);
                    ASSERT_SUCCESS(response.GetError());
                    ASSERT_SUCCESS(writer.Finalize(&payload));
                    payloadHeader.SetMessageType(MsgType::StatusResponse);
                }
                else
                {
                    payloadHeader.SetMessageType(MsgType::WriteRequest);
                }
            }

            const auto session = exchange->GetSessionHandle();
            PacketHeader packetHeader;
            packetHeader.SetSessionId(session->AsSecureSession()->GetLocalSessionId())
                .SetSessionType(Header::SessionType::kUnicastSession);
            payloadHeader.SetExchangeID(exchange->GetExchangeId()).SetInitiator(!exchange->IsInitiator());

            GetExchangeManager().GetReliableMessageMgr()->ClearRetransTable(exchange);
            static_cast<SessionMessageDelegate &>(GetExchangeManager())
                .OnMessageReceived(packetHeader, payloadHeader, session, SessionMessageDelegate::DuplicateMessage::No,
                                   std::move(payload));
        }

        const bool completed = termination == ListWriteTermination::kFinalChunk;
        EXPECT_EQ(provider.mNotificationCount, notificationCount + 2);
        EXPECT_EQ(provider.mLastPath, concretePath);
        EXPECT_EQ(provider.mLastOperation,
                  completed ? DataModel::ListWriteOperation::kListWriteSuccess : DataModel::ListWriteOperation::kListWriteFailure);
        EXPECT_EQ(provider.mLastFabric, fabricIndex);
        ListWriteEndState expectedState = ListWriteEndState::kNoExchange;
        if (completed)
        {
            expectedState = ListWriteEndState::kExchangeWithSession;
        }
        else if (termination == ListWriteTermination::kSessionReleased)
        {
            expectedState = ListWriteEndState::kExchangeWithoutSession;
        }
        EXPECT_EQ(provider.mListWriteEndState, expectedState);
        EXPECT_FALSE(writeHandler.mProcessingAttributePath.HasValue());
        EXPECT_TRUE(writeHandler.IsFree());
        EXPECT_EQ(writeHandler.GetAccessingFabricIndex(), kUndefinedFabricIndex);

        writeHandler.Close();
        EXPECT_EQ(provider.mNotificationCount, notificationCount + 2);
        DrainAndServiceIO();
        EXPECT_EQ(GetExchangeManager().GetReliableMessageMgr()->TestGetCountRetransTable(), 0);
        if (termination == ListWriteTermination::kSessionReleased)
        {
            ASSERT_SUCCESS(toBob ? CreateSessionAliceToBob() : CreateSessionBobToAlice());
        }
    }
}

TEST_F(TestWriteInteraction, ListWriteFailureAfterSessionRelease)
{
    TestListWriteTermination(ListWriteTermination::kSessionReleased);
}

TEST_F(TestWriteInteraction, ListWriteFailureAfterUnexpectedStatusResponse)
{
    TestListWriteTermination(ListWriteTermination::kUnexpectedStatusResponse);
}

TEST_F(TestWriteInteraction, ListWriteFailureAfterMalformedNextChunk)
{
    TestListWriteTermination(ListWriteTermination::kMalformedNextChunk);
}

TEST_F(TestWriteInteraction, ListWriteSuccessAfterFinalChunk)
{
    TestListWriteTermination(ListWriteTermination::kFinalChunk);
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteHandlerOptionalRequestFlags)
{
    using namespace Protocols::InteractionModel;

    // A missing TimedRequest is FALSE on unicast too, which mismatches a Timed Write transaction.
    for (bool isTimedWrite : { false, true })
    {
        app::WriteHandler writeHandler;
        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        EXPECT_SUCCESS(writeHandler.Init(chip::app::InteractionModelEngine::GetInstance()->GetDataModelProvider(),
                                         chip::app::InteractionModelEngine::GetInstance()));
        GenerateWriteRequest(/* aIsTimedWrite = */ false, buf, /* aIncludeTimedRequest = */ false);

        TestExchangeDelegate delegate;
        Messaging::ExchangeContext * exchange = NewExchangeToBob(&delegate);
        Status status                         = writeHandler.OnWriteRequest(exchange, std::move(buf), isTimedWrite);
        EXPECT_EQ(status, isTimedWrite ? Status::TimedRequestMismatch : Status::Success);
        DrainAndServiceIO();
    }

    auto deliverGroupWrite = [this](System::PacketBufferHandle && payload) {
        app::WriteHandler writeHandler;
        EXPECT_SUCCESS(writeHandler.Init(chip::app::InteractionModelEngine::GetInstance()->GetDataModelProvider(),
                                         chip::app::InteractionModelEngine::GetInstance()));

        TestExchangeDelegate delegate;
        Transport::IncomingGroupSession incomingSession(0x0101, GetBobFabricIndex(), GetBobFabric()->GetNodeId());
        SessionHandle sessionHandle(incomingSession);
        Messaging::ExchangeContext * exchange = GetExchangeManager().NewContext(sessionHandle, &delegate);
        EXPECT_NE(exchange, nullptr);
        if (exchange == nullptr)
        {
            return Status::Failure;
        }
        return writeHandler.OnWriteRequest(exchange, std::move(payload), /* aIsTimedWrite = */ false);
    };

    {
        TestWriteClientCallback callback;
        SessionHandle groupSession = GetSessionBobToFriends();
        app::WriteClient writeClient(&GetExchangeManager(), &callback, groupSession, /* aTimedWriteTimeoutMs = */ NullOptional);
        EXPECT_SUCCESS(writeClient.SetFallbackPeerInteractionModelRevision(chip::Revision::kFirstRevisionWithOptionalRequestFlags));
        EXPECT_SUCCESS(writeClient.EncodeAttribute(
            AttributePathParams(Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id), true));
        EXPECT_SUCCESS(writeClient.FinalizeMessage(/* aHasMoreChunks = */ false));

        System::PacketBufferHandle encoded = writeClient.mChunks.PopHead();
        ASSERT_FALSE(encoded.IsNull());

        {
            System::PacketBufferTLVReader reader;
            reader.Init(encoded.CloneData());
            WriteRequestMessage::Parser parser;
            EXPECT_SUCCESS(parser.Init(reader));
            bool flag = true;
            EXPECT_EQ(parser.GetSuppressResponse(&flag), CHIP_END_OF_TLV);
            EXPECT_EQ(parser.GetTimedRequest(&flag), CHIP_END_OF_TLV);
        }

        EXPECT_EQ(deliverGroupWrite(std::move(encoded)), Status::Success);
        DrainAndServiceIO();
    }

    {
        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        GenerateWriteRequest(/* aIsTimedWrite = */ false, buf);
        // Older senders include TimedRequest set to false; its presence is not an error.
        EXPECT_EQ(deliverGroupWrite(std::move(buf)), Status::Success);
        DrainAndServiceIO();
    }

    {
        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        GenerateWriteRequest(/* aIsTimedWrite = */ true, buf);
        // A groupcast write is never part of a timed transaction, so TimedRequest set to true is a mismatch.
        EXPECT_EQ(deliverGroupWrite(std::move(buf)), Status::TimedRequestMismatch);
        DrainAndServiceIO();
    }
}

TEST_F(TestWriteInteraction, TestWriteRoundtripWithClusterObjects)
{

    for (EncodingMethod encoding : { EncodingMethod::Standard, EncodingMethod::PreencodedTLV })
    {
        Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
        // Shouldn't have anything in the retransmit table when starting the test.
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        TestWriteClientCallback callback;
        auto * engine = chip::app::InteractionModelEngine::GetInstance();
        EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()),
                  CHIP_NO_ERROR);

        app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

        AttributePathParams attributePathParams;
        attributePathParams.mEndpointId  = kTestEndpointId;
        attributePathParams.mClusterId   = Clusters::UnitTesting::Id;
        attributePathParams.mAttributeId = Clusters::UnitTesting::Attributes::Boolean::Id;

        const uint8_t byteSpanData[] = { 0xde, 0xad, 0xbe, 0xef };

        app::Clusters::UnitTesting::Structs::SimpleStruct::Type dataTx;
        dataTx.a = 12;
        dataTx.b = true;
        dataTx.d = chip::ByteSpan(byteSpanData);
        // Spec A.11.2 strings SHALL NOT include a terminating null character to mark the end of a string.
        dataTx.e = "a simple test string"_span;

        if (encoding == EncodingMethod::Standard)
        {
            EXPECT_EQ(writeClient.EncodeAttribute(attributePathParams, dataTx), CHIP_NO_ERROR);
        }
        else if (encoding == EncodingMethod::PreencodedTLV)
        {
            // Encode AttributeData into TLV
            uint8_t buffer[50];
            TLV::TLVWriter writer;
            writer.Init(buffer, sizeof(buffer));
            TLV::TLVType outerContainer;

            EXPECT_EQ(CHIP_NO_ERROR, writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Structure, outerContainer));
            EXPECT_EQ(CHIP_NO_ERROR, writer.Put(TLV::ContextTag(0), dataTx.a));
            EXPECT_EQ(CHIP_NO_ERROR, writer.PutBoolean(TLV::ContextTag(1), dataTx.b));
            EXPECT_EQ(CHIP_NO_ERROR, writer.Put(TLV::ContextTag(3), dataTx.d));
            EXPECT_EQ(CHIP_NO_ERROR, writer.PutString(TLV::ContextTag(4), dataTx.e));
            EXPECT_EQ(CHIP_NO_ERROR, writer.EndContainer(outerContainer));

            // Put Preencoded Data into AttributeDataIB
            TLV::TLVReader dataTxTLV;
            dataTxTLV.Init(buffer, writer.GetLengthWritten());
            EXPECT_SUCCESS(dataTxTLV.Next());
            ConcreteDataAttributePath path = ConcreteDataAttributePath(
                attributePathParams.mEndpointId, attributePathParams.mClusterId, attributePathParams.mAttributeId);
            EXPECT_EQ(writeClient.PutPreencodedAttribute(path, dataTxTLV), CHIP_NO_ERROR);
        }

        EXPECT_EQ(callback.mOnSuccessCalled, 0);

        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

        DrainAndServiceIO();

        EXPECT_EQ(callback.mOnSuccessCalled, 1);

        {
            app::Clusters::UnitTesting::Structs::SimpleStruct::Type dataRx;
            TLV::TLVReader reader;
            reader.Init(chip::Testing::attributeDataTLV, chip::Testing::attributeDataTLVLen);
            EXPECT_SUCCESS(reader.Next());
            EXPECT_EQ(CHIP_NO_ERROR, DataModel::Decode(reader, dataRx));
            EXPECT_EQ(dataRx.a, dataTx.a);
            EXPECT_EQ(dataRx.b, dataTx.b);
            EXPECT_TRUE(dataRx.d.data_equal(dataTx.d));
            // Equals to dataRx.e.size() == dataTx.e.size() && memncmp(dataRx.e.data(), dataTx.e.data(), dataTx.e.size()) == 0
            EXPECT_TRUE(dataRx.e.data_equal(dataTx.e));
        }

        EXPECT_EQ(callback.mOnSuccessCalled, 1);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 1);

        // By now we should have closed all exchanges and sent all pending acks, so
        // there should be no queued-up things in the retransmit table.
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        engine->Shutdown();
    }
}

TEST_F(TestWriteInteraction, TestWriteRoundtripWithClusterObjectsVersionMatch)
{

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

    AttributePathParams attributePathParams;
    attributePathParams.mEndpointId  = kTestEndpointId;
    attributePathParams.mClusterId   = Clusters::UnitTesting::Id;
    attributePathParams.mAttributeId = Clusters::UnitTesting::Attributes::Boolean::Id;

    DataModel::Nullable<app::Clusters::UnitTesting::Structs::SimpleStruct::Type> dataTx;

    Optional<DataVersion> version(kAcceptedDataVersion);
    chip::Testing::SetVersionTo(kAcceptedDataVersion);

    EXPECT_EQ(writeClient.EncodeAttribute(attributePathParams, dataTx, version), CHIP_NO_ERROR);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mStatus.mStatus, Protocols::InteractionModel::Status::Success);

    // By now we should have closed all exchanges and sent all pending acks, so
    // there should be no queued-up things in the retransmit table.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    engine->Shutdown();
}

TEST_F(TestWriteInteraction, TestWriteRoundtripWithClusterObjectsVersionMismatch)
{

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);

    AttributePathParams attributePathParams;
    attributePathParams.mEndpointId  = kTestEndpointId;
    attributePathParams.mClusterId   = Clusters::UnitTesting::Id;
    attributePathParams.mAttributeId = Clusters::UnitTesting::Attributes::Boolean::Id;

    app::Clusters::UnitTesting::Structs::SimpleStruct::Type dataTxValue;
    dataTxValue.a = 12;
    dataTxValue.b = true;
    DataModel::Nullable<app::Clusters::UnitTesting::Structs::SimpleStruct::Type> dataTx;
    dataTx.SetNonNull(dataTxValue);
    Optional<DataVersion> version(chip::Testing::kRejectedDataVersion);
    chip::Testing::SetVersionTo(kAcceptedDataVersion);
    static_assert(kAcceptedDataVersion != kRejectedDataVersion);

    EXPECT_EQ(writeClient.EncodeAttribute(attributePathParams, dataTx, version), CHIP_NO_ERROR);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mStatus.mStatus, Protocols::InteractionModel::Status::DataVersionMismatch);

    // By now we should have closed all exchanges and sent all pending acks, so
    // there should be no queued-up things in the retransmit table.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    engine->Shutdown();
}

TEST_F(TestWriteInteraction, TestWriteRoundtrip)
{
    for (EncodingMethod encodingMethod : { EncodingMethod::Standard, EncodingMethod::PreencodedTLV })
    {
        Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
        // Shouldn't have anything in the retransmit table when starting the test.
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        TestWriteClientCallback callback;
        auto * engine = chip::app::InteractionModelEngine::GetInstance();
        EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()),
                  CHIP_NO_ERROR);

        app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        AddAttributeDataIB(writeClient, encodingMethod);

        EXPECT_EQ(callback.mOnSuccessCalled, 0);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 0);

        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

        DrainAndServiceIO();

        EXPECT_EQ(callback.mOnSuccessCalled, 1);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 1);
        // By now we should have closed all exchanges and sent all pending acks, so
        // there should be no queued-up things in the retransmit table.
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        engine->Shutdown();
    }
}

TEST_F(TestWriteInteraction, TestWriteRejectsInvalidCharString)
{
    // Anonymous TLV UTF-8 strings of length 1: control byte 0x0C, length, value.
    const uint8_t kInvalidUtf8[] = { 0x0C, 0x01, 0xFF };
    const uint8_t kNul[]         = { 0x0C, 0x01, 0x00 };

    for (ByteSpan encoded : { ByteSpan(kInvalidUtf8), ByteSpan(kNul) })
    {
        TLV::TLVReader value;
        value.Init(encoded);
        ASSERT_SUCCESS(value.Next());

        TestWriteClientCallback callback;
        CharStringWriteProvider provider;
        auto * engine = InteractionModelEngine::GetInstance();
        ASSERT_SUCCESS(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()));
        engine->SetDataModelProvider(&provider);
        auto cleanup = MakeDefer([&] {
            engine->SetDataModelProvider(&TestImCustomDataModel::Instance());
            engine->Shutdown();
        });

        WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());
        ASSERT_SUCCESS(writeClient.PutPreencodedAttribute(
            ConcreteDataAttributePath(kTestEndpointId, Clusters::UnitTesting::Id, Clusters::UnitTesting::Attributes::Boolean::Id),
            value));
        ASSERT_SUCCESS(writeClient.SendWriteRequest(GetSessionBobToAlice()));
        DrainAndServiceIO();

        EXPECT_EQ(callback.mStatus.mStatus, Protocols::InteractionModel::Status::ConstraintError);
        EXPECT_EQ(callback.mOnDoneCalled, 1);
    }
}

TEST_F(TestWriteInteraction, TestWriteClientSuppressResponseFlow)
{
    for (EncodingMethod encodingMethod : { EncodingMethod::Standard, EncodingMethod::PreencodedTLV })
    {
        Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
        // Shouldn't have anything in the retransmit table when starting the test.
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        TestWriteClientCallback callback;
        auto * engine = chip::app::InteractionModelEngine::GetInstance();
        EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()),
                  CHIP_NO_ERROR);

        app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                     /* aSuppressResponse = */ true);

        AddAttributeDataIB(writeClient, encodingMethod);

        EXPECT_EQ(callback.mOnSuccessCalled, 0);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 0);

        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

        DrainAndServiceIO();

        // Since aSuppressResponse is true, the server will receive the request and suppress the response.
        // Therefore, no response should be sent back to the client.
        EXPECT_EQ(callback.mOnSuccessCalled, 0);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 1);
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        engine->Shutdown();
    }
}

TEST_F(TestWriteInteraction, TestWriteClientSuppressResponseDoneAfterAck)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    EXPECT_EQ(callback.mOnDoneCalled, 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 1u);

    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    engine->Shutdown();
}

TEST_F(TestWriteInteraction, TestWriteClientTimedSuppressResponseDoneAfterAck)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>(500),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);

    GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        System::Clock::Milliseconds32(64),
        System::Clock::Milliseconds32(64),
    }));
    GetSessionAliceToBob()->AsSecureSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        System::Clock::Milliseconds32(64),
        System::Clock::Milliseconds32(64),
    }));

    // Deliver TimedRequest, StatusResponse and the WriteRequest, then drop the first ack of the WriteRequest.
    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 3;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(1000), [&] { return GetLoopback().mDroppedMessageCount > 0; });
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(5000), [&] { return callback.mOnDoneCalled > 0; });

    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    GetLoopback().Reset();
    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientTimedSuppressResponseNoAck)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        System::Clock::Milliseconds32(64),
        System::Clock::Milliseconds32(64),
    }));

    // Deliver the TimedRequest and its StatusResponse, then drop everything from the WriteRequest on.
    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 2;
    GetLoopback().mNumMessagesToDrop                = LoopbackTransport::kUnlimitedMessageCount;
    GetLoopback().mDroppedMessageCount              = 0;

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>(500),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(5000), [&] { return callback.mOnDoneCalled > 0; });

    EXPECT_GE(GetLoopback().mDroppedMessageCount, 1u);
    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mError, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalledAtDone, 1);
    if (callback.mOnDoneCalled == 0 && writeClient.mExchangeCtx)
    {
        writeClient.mExchangeCtx->Abort();
    }

    GetLoopback().mNumMessagesToDrop   = 0;
    GetLoopback().mDroppedMessageCount = 0;
    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientSuppressResponseRetransmitSendFailure)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        System::Clock::Milliseconds32(64),
        System::Clock::Milliseconds32(64),
    }));

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    // The retransmission fails with a non-transient error, which drops it from the retrans table.
    GetLoopback().mMessageSendError = CHIP_ERROR_BAD_REQUEST;

    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(2000), [&] { return callback.mOnDoneCalled > 0; });
    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mError, CHIP_ERROR_BAD_REQUEST);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalledAtDone, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    if (callback.mOnDoneCalled == 0 && writeClient.mExchangeCtx)
    {
        writeClient.mExchangeCtx->Abort();
    }

    GetLoopback().Reset();
    engine->Shutdown();
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientSuppressResponseStandaloneAckWhileAwaitingAck)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        System::Clock::Milliseconds32(64),
        System::Clock::Milliseconds32(64),
    }));

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    ASSERT_TRUE(writeClient.mExchangeCtx);

    // An unrelated standalone ack on the same exchange must not cancel the pending ack notification.
    auto * rc = writeClient.mExchangeCtx->GetReliableMessageContext();
    rc->SetPendingPeerAckMessageCounter(1);
    EXPECT_EQ(rc->SendStandaloneAckMessage(), CHIP_NO_ERROR);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(2000), [&] { return callback.mOnDoneCalled > 0; });
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    if (callback.mOnDoneCalled == 0 && writeClient.mExchangeCtx)
    {
        writeClient.mExchangeCtx->Abort();
    }

    GetLoopback().Reset();
    engine->Shutdown();
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientSuppressResponseDestroyedWhileAwaitingAck)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = LoopbackTransport::kUnlimitedMessageCount;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    {
        app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                     /* aSuppressResponse = */ true);
        AddAttributeDataIB(writeClient, EncodingMethod::Standard);
        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
        EXPECT_EQ(rm->TestGetCountRetransTable(), 1);
    }

    // Destroying the client must stop the retransmissions, as it does for a request awaiting a response.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetLoopback().Reset();
    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

TEST_F(TestWriteInteraction, TestWriteClientSuppressResponseNoAck)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetSessionBobToAlice()->AsSecureSession()->SetRemoteSessionParameters(ReliableMessageProtocolConfig({
        System::Clock::Milliseconds32(64),
        System::Clock::Milliseconds32(64),
    }));

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = CHIP_CONFIG_RMP_DEFAULT_MAX_RETRANS + 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    GetIOContext().DriveIOUntil(System::Clock::Milliseconds32(5000), [&] { return callback.mOnDoneCalled > 0; });
    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mError, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalledAtDone, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    GetLoopback().mNumMessagesToDrop   = 0;
    GetLoopback().mDroppedMessageCount = 0;
    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

TEST_F(TestWriteInteraction, TestWriteClientSuppressResponseSessionReleased)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = CHIP_CONFIG_RMP_DEFAULT_MAX_RETRANS + 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);

    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    ExpireSessionBobToAlice();
    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mError, CHIP_ERROR_CONNECTION_ABORTED);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalledAtDone, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    GetLoopback().mNumMessagesToDrop   = 0;
    GetLoopback().mDroppedMessageCount = 0;
    engine->Shutdown();
    ExpireSessionAliceToBob();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

namespace {
// A peer that ignores SuppressResponse and answers the request with a StatusResponse.
class StatusReplyingPeer : public Messaging::UnsolicitedMessageHandler, public Messaging::ExchangeDelegate
{
public:
    CHIP_ERROR OnUnsolicitedMessageReceived(const PayloadHeader & payloadHeader,
                                            Messaging::ExchangeDelegate *& newDelegate) override
    {
        newDelegate = this;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR OnMessageReceived(Messaging::ExchangeContext * ec, const PayloadHeader & payloadHeader,
                                 System::PacketBufferHandle && payload) override
    {
        if (!mReplyWithWriteResponse)
        {
            return StatusResponse::Send(Protocols::InteractionModel::Status::Failure, ec, /* aExpectResponse = */ false);
        }
        System::PacketBufferHandle response = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        TestWriteInteraction::GenerateWriteResponse(response);
        return ec->SendMessage(Protocols::InteractionModel::MsgType::WriteResponse, std::move(response));
    }
    void OnResponseTimeout(Messaging::ExchangeContext * ec) override {}

    bool mReplyWithWriteResponse = false;
};

class ReleaseSessionOnResponseCallback : public TestWriteClientCallback
{
public:
    void OnResponse(const WriteClient * apWriteClient, const ConcreteDataAttributePath & path, StatusIB status) override
    {
        TestWriteClientCallback::OnResponse(apWriteClient, path, status);
        mReleaseSession();
    }
    std::function<void()> mReleaseSession;
};
} // namespace

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientSuppressResponseWriteResponseThenSessionReleased)
{
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);
    StatusReplyingPeer peer;
    peer.mReplyWithWriteResponse = true;
    EXPECT_SUCCESS(
        GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::InteractionModel::MsgType::WriteRequest, &peer));

    ReleaseSessionOnResponseCallback callback;
    callback.mReleaseSession = [this] { ExpireSessionBobToAlice(); };
    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    // The peer answers anyway, and the application drops the session while handling that answer: OnDone must still come.
    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnSuccessCalled, 1);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_FALSE(writeClient.mExchangeCtx);

    // The peer's WriteResponse is never acked now; drop its exchange with the session.
    EXPECT_SUCCESS(
        GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::InteractionModel::MsgType::WriteRequest));
    ExpireSessionAliceToBob();
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    engine->Shutdown();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientSuppressResponseDoneAtSendWithoutMRP)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    // A session that does not use MRP (here a TCP peer address) gets no ack, so the request completes when it is sent.
    auto session = GetSessionBobToAlice()->AsSecureSession();
    session->SetPeerAddress(Transport::PeerAddress::TCP(GetAliceAddress().GetIPAddress(), GetAliceAddress().GetPort()));
    ASSERT_FALSE(session->AllowsMRP());

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_FALSE(writeClient.mExchangeCtx);

    DrainAndServiceIO();
    session->SetPeerAddress(GetAliceAddress());
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);
    engine->Shutdown();
}

TEST_F(TestWriteInteraction, TestWriteClientSuppressResponseStatusReplyReportsError)
{
    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);
    StatusReplyingPeer peer;
    EXPECT_SUCCESS(
        GetExchangeManager().RegisterUnsolicitedMessageHandlerForType(Protocols::InteractionModel::MsgType::WriteRequest, &peer));

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 /* aSuppressResponse = */ true);
    AddAttributeDataIB(writeClient, EncodingMethod::Standard);
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

    // The reply carries the ack; it must reach the client, not be dropped as the ack completes the exchange.
    DrainAndServiceIO();

    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mError, StatusIB(Protocols::InteractionModel::Status::Failure).ToChipError());
    EXPECT_EQ(callback.mOnDoneCalled, 1);
    EXPECT_EQ(callback.mOnErrorCalledAtDone, 1);
    EXPECT_EQ(GetExchangeManager().GetNumActiveExchanges(), 0u);

    EXPECT_SUCCESS(
        GetExchangeManager().UnregisterUnsolicitedMessageHandlerForType(Protocols::InteractionModel::MsgType::WriteRequest));
    engine->Shutdown();
}

TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientSuppressResponseFlowWithInvalidAttribute)
{
    for (EncodingMethod encodingMethod : { EncodingMethod::Standard, EncodingMethod::PreencodedTLV })
    {
        Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
        // Shouldn't have anything in the retransmit table when starting the test.
        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        TestWriteClientCallback callback;
        auto * engine = chip::app::InteractionModelEngine::GetInstance();
        EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()),
                  CHIP_NO_ERROR);

        app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                     /* aSuppressResponse */ true);

        AddInvalidAttributeDataIB(writeClient, encodingMethod);

        EXPECT_EQ(callback.mOnSuccessCalled, 0);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 0);

        GetLoopback().mSentMessageCount = 0;

        EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);

        DrainAndServiceIO();

        // Since suppressResponse is true, the server will receive the request, process it, find the attribute is invalid,
        // but it will suppress any response, including a StatusResponse.
        // The client's OnDone should be called.
        EXPECT_EQ(callback.mOnSuccessCalled, 0);
        EXPECT_EQ(callback.mOnErrorCalled, 0);
        EXPECT_EQ(callback.mOnDoneCalled, 1);

        // The client sends 1 message (WriteRequest). The server receives it and sends 1 message back (MRP Ack).
        // No StatusResponse should be sent.
        EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);

        EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

        engine->Shutdown();
    }
}

// This test creates a chunked write request, we drop the second write chunk message, then write handler receives unknown
// report message and sends out a status report with invalid action.
#if CONFIG_BUILD_FOR_HOST_UNIT_TEST
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteHandlerReceiveInvalidMessage)
{
    auto sessionHandle = GetSessionBobToAlice();

    app::AttributePathParams attributePath(2, 3, 4);

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback writeCallback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    // Reserve all except the last 60 bytes, so that we make sure to chunk. it was empirically determined that with a list of 10
    // ByteSpan items, we will be able to fit 5/6 list items into the initial ReplaceAll list; thus triggering chunking.
    app::WriteClient writeClient(&GetExchangeManager(), &writeCallback, std::nullopt, Optional<uint16_t>::Missing(),
                                 static_cast<uint16_t>(kMaxSecureSduLengthBytes - 60) /* reserved buffer size */);

    constexpr uint8_t kTestListLength = 10;
    ByteSpan list[kTestListLength];

    EXPECT_EQ(writeClient.EncodeAttribute(attributePath, app::DataModel::List<ByteSpan>(list, kTestListLength)), CHIP_NO_ERROR);

    EXPECT_TRUE(writeClient.IsWriteRequestChunked());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 2;
    EXPECT_EQ(writeClient.SendWriteRequest(sessionHandle), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(InteractionModelEngine::GetInstance()->GetNumActiveWriteHandlers(), 1u);
    EXPECT_EQ(GetLoopback().mSentMessageCount, 3u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    EXPECT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));

    ReportDataMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);

    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::ReportData);

    auto * writeHandler = InteractionModelEngine::GetInstance()->ActiveWriteHandlerAt(0);

    rm->ClearRetransTable(writeClient.mExchangeCtx.Get());
    rm->ClearRetransTable(writeHandler->mExchangeCtx.Get());
    GetLoopback().mSentMessageCount  = 0;
    GetLoopback().mNumMessagesToDrop = 0;
    EXPECT_EQ(writeHandler->OnMessageReceived(writeHandler->mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_INVALID_MESSAGE_TYPE);
    DrainAndServiceIO();

    EXPECT_EQ(writeCallback.mLastErrorReason.mStatus, Protocols::InteractionModel::Status::InvalidAction);
    EXPECT_EQ(InteractionModelEngine::GetInstance()->GetNumActiveWriteHandlers(), 0u);
    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// This test is to create Chunked write requests, we drop the message since the 3rd message, then remove fabrics for client and
// handler, the corresponding client and handler would be released as well.
TEST_F(TestWriteInteraction, TestWriteHandlerInvalidateFabric)
{
    auto sessionHandle = GetSessionBobToAlice();

    app::AttributePathParams attributePath(2, 3, 4);

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback writeCallback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    // Reserve all except the last 60 bytes, so that we make sure to chunk. it was empirically determined that with a list of 10
    // ByteSpan items, we will be able to fit 5/6 list items into the initial ReplaceAll list; thus triggering chunking.
    app::WriteClient writeClient(&GetExchangeManager(), &writeCallback, std::nullopt, Optional<uint16_t>::Missing(),
                                 static_cast<uint16_t>(kMaxSecureSduLengthBytes - 60) /* reserved buffer size */);

    constexpr uint8_t kTestListLength = 10;
    ByteSpan list[kTestListLength];

    EXPECT_EQ(writeClient.EncodeAttribute(attributePath, app::DataModel::List<ByteSpan>(list, kTestListLength)), CHIP_NO_ERROR);

    EXPECT_TRUE(writeClient.IsWriteRequestChunked());

    GetLoopback().mDroppedMessageCount              = 0;
    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 2;
    EXPECT_EQ(writeClient.SendWriteRequest(sessionHandle), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(InteractionModelEngine::GetInstance()->GetNumActiveWriteHandlers(), 1u);
    EXPECT_EQ(GetLoopback().mSentMessageCount, 3u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    EXPECT_SUCCESS(GetFabricTable().Delete(GetAliceFabricIndex()));
    EXPECT_EQ(InteractionModelEngine::GetInstance()->GetNumActiveWriteHandlers(), 0u);
    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateAliceFabric());
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// A first WriteRequest chunk that sets SuppressResponse=true together with MoreChunkedMessages=true keeps the
// WriteHandler allocated waiting for the next chunk, yet nothing is sent on the exchange (SuppressResponse skips
// the WriteResponse and WillSendMessage() is never called). The exchange layer then closes the exchange underneath
// the handler, which would be left allocated with no exchange and never reclaimed. Because the handler pool is
// bounded (CHIP_IM_MAX_NUM_WRITE_HANDLER), repeated such requests would exhaust it and further WriteRequests would
// be answered with Busy.
//
// Expected behavior: such a first chunk must not leave a handler allocated once the exchange has been serviced, so
// the active-handler count returns to 0 and the pool never fills.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestSuppressedChunkedWriteDoesNotLeakHandler)
{
    using namespace Protocols::InteractionModel;

    auto * engine = InteractionModelEngine::GetInstance();
    EXPECT_SUCCESS(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()));

    // One delegate outlives every exchange created below (through Shutdown/session teardown), so no exchange
    // can reference a destroyed delegate.
    TestExchangeDelegate delegate;

    // Send more than the pool size to confirm each such request is released rather than accumulating.
    for (uint32_t i = 0; i < CHIP_IM_MAX_NUM_WRITE_HANDLER + 1; ++i)
    {
        System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
        ASSERT_FALSE(buf.IsNull());
        GenerateSuppressResponseChunkedWriteRequest(buf);

        Messaging::ExchangeContext * exchange = NewExchangeToBob(&delegate);
        ASSERT_NE(exchange, nullptr);

        // SuppressResponse => the client does not expect a response back.
        EXPECT_SUCCESS(exchange->SendMessage(MsgType::WriteRequest, std::move(buf), Messaging::SendMessageFlags::kNone));
        DrainAndServiceIO();

        EXPECT_EQ(engine->GetNumActiveWriteHandlers(), 0u);
    }

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// The sending side is guarded symmetrically: a WriteClient must not produce a chunked write that suppresses the
// response (SuppressResponse SHALL be false when MoreChunkedMessages is true). When the payload is large enough to
// require chunking, encoding fails rather than emitting the invalid combination.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteClientRejectsSuppressedChunkedWrite)
{
    TestWriteClientCallback writeCallback;
    auto * engine = InteractionModelEngine::GetInstance();
    EXPECT_SUCCESS(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()));

    // Reserve most of the buffer so the list is forced to chunk (same technique as the chunked-write tests above).
    app::WriteClient writeClient(&GetExchangeManager(), &writeCallback, std::nullopt, Optional<uint16_t>::Missing(),
                                 static_cast<uint16_t>(kMaxSecureSduLengthBytes - 60) /* reserved buffer size */);
    writeClient.mSuppressResponse = true;

    app::AttributePathParams attributePath(2, 3, 4);
    constexpr uint8_t kTestListLength = 10;
    ByteSpan list[kTestListLength];

    // Encoding needs a second chunk, which is rejected because the response is suppressed.
    EXPECT_EQ(writeClient.EncodeAttribute(attributePath, app::DataModel::List<ByteSpan>(list, kTestListLength)),
              CHIP_ERROR_INVALID_MESSAGE_TYPE);

    engine->Shutdown();
}

#endif

// This test sends an invalid (because there is no application payload at all)
// Write Request message and makes sure that a correct Status Response is
// received.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteHandlerReceiveEmptyWriteRequest)
{
    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback writeCallback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    GetLoopback().mDroppedMessageCount = 0;
    GetLoopback().mSentMessageCount    = 0;
    GetLoopback().mNumMessagesToDrop   = 0;

    // Just send an empty message claiming to be a write request.
    System::PacketBufferHandle emptyMessage = System::PacketBufferHandle::New(Crypto::CHIP_CRYPTO_AEAD_MIC_LENGTH_BYTES);

    TestExchangeDelegate delegate;
    delegate.mLastStatusParsedSuccessfully = false;

    auto exchange = NewExchangeToAlice(&delegate);
    EXPECT_NE(exchange, nullptr);

    EXPECT_EQ(exchange->SendMessage(Protocols::InteractionModel::MsgType::WriteRequest, std::move(emptyMessage),
                                    Messaging::SendMessageFlags::kExpectResponse),
              CHIP_NO_ERROR);

    DrainAndServiceIO();

    EXPECT_EQ(InteractionModelEngine::GetInstance()->GetNumActiveWriteHandlers(), 0u);
    EXPECT_EQ(GetLoopback().mSentMessageCount, 3u); // Request, response, ack
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 0u);

    EXPECT_TRUE(delegate.mLastStatusParsedSuccessfully);
    EXPECT_EQ(delegate.mLastStatus, Protocols::InteractionModel::Status::InvalidAction);

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Write Client sends a write request, receives an unexpected message type, sends a status response to that.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteInvalidMessage1)
{

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
    AddAttributeDataIB(writeClient);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    EXPECT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    ReportDataMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);
    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::ReportData);

    // Since we are dropping packets, things are not getting acked.  Set up
    // our MRP state to look like what it would have looked like if the
    // packet had not gotten dropped.
    PretendWeGotReplyFromServer(*this, writeClient.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.OnMessageReceived(writeClient.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_INVALID_MESSAGE_TYPE);
    DrainAndServiceIO();
    EXPECT_EQ(callback.mError, CHIP_ERROR_INVALID_MESSAGE_TYPE);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mOnDoneCalled, 1);

    // TODO: Check that the server gets the right status.
    // Client sents status report with invalid action, server's exchange has been closed, so all it sends is an MRP Ack
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Write Client sends a write request, receives a malformed write response message, sends a Status Report.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteInvalidMessage2)
{

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
    AddAttributeDataIB(writeClient);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    EXPECT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    WriteResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);
    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::WriteResponse);

    // Since we are dropping packets, things are not getting acked.  Set up
    // our MRP state to look like what it would have looked like if the
    // packet had not gotten dropped.
    PretendWeGotReplyFromServer(*this, writeClient.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.OnMessageReceived(writeClient.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_END_OF_TLV);
    DrainAndServiceIO();
    EXPECT_EQ(callback.mError, CHIP_ERROR_END_OF_TLV);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mOnDoneCalled, 1);

    // Client sents status report with invalid action, server's exchange has been closed, so all it sends is an MRP Ack
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Write Client sends a write request, receives a malformed status response message.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteInvalidMessage3)
{

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
    AddAttributeDataIB(writeClient);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    EXPECT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    StatusResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);
    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::StatusResponse);

    // Since we are dropping packets, things are not getting acked.  Set up
    // our MRP state to look like what it would have looked like if the
    // packet had not gotten dropped.
    PretendWeGotReplyFromServer(*this, writeClient.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.OnMessageReceived(writeClient.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_ERROR_END_OF_TLV);
    DrainAndServiceIO();
    EXPECT_EQ(callback.mError, CHIP_ERROR_END_OF_TLV);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mOnDoneCalled, 1);

    // TODO: Check that the server gets the right status
    // Client sents status report with invalid action, server's exchange has been closed, so all it sends is an MRP ack.
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Write Client sends a write request, receives a busy status response message.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteInvalidMessage4)
{

    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing());

    System::PacketBufferHandle buf = System::PacketBufferHandle::New(System::PacketBuffer::kMaxSize);
    AddAttributeDataIB(writeClient);

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    EXPECT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    StatusResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    response.Status(Protocols::InteractionModel::Status::Busy);
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);
    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::StatusResponse);

    // Since we are dropping packets, things are not getting acked.  Set up
    // our MRP state to look like what it would have looked like if the
    // packet had not gotten dropped.
    PretendWeGotReplyFromServer(*this, writeClient.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.OnMessageReceived(writeClient.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_IM_GLOBAL_STATUS(Busy));
    DrainAndServiceIO();
    EXPECT_EQ(callback.mError, CHIP_IM_GLOBAL_STATUS(Busy));

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mOnDoneCalled, 1);

    // TODO: Check that the server gets the right status..
    // Client sents status report with invalid action, server's exchange has been closed, so it just sends an MRP ack.
    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

// Write Client sends a chunked write request, receives an unexpected status response message (Busy) after sending the first chunk.
TEST_F_FROM_FIXTURE(TestWriteInteraction, TestWriteInvalidMessage5)
{
    Messaging::ReliableMessageMgr * rm = GetExchangeManager().GetReliableMessageMgr();
    // Shouldn't have anything in the retransmit table when starting the test.
    EXPECT_EQ(rm->TestGetCountRetransTable(), 0);

    TestWriteClientCallback callback;
    auto * engine = chip::app::InteractionModelEngine::GetInstance();
    EXPECT_EQ(engine->Init(&GetExchangeManager(), &GetFabricTable(), app::reporting::GetDefaultReportScheduler()), CHIP_NO_ERROR);

    // Reserve buffer to trigger chunking
    app::WriteClient writeClient(engine->GetExchangeManager(), &callback, std::nullopt, Optional<uint16_t>::Missing(),
                                 static_cast<uint16_t>(kMaxSecureSduLengthBytes - 60) /* reserved buffer size */);

    app::AttributePathParams attributePath(2, 3, 4);
    constexpr uint8_t kTestListLength = 10;
    ByteSpan list[kTestListLength];

    EXPECT_EQ(writeClient.EncodeAttribute(attributePath, app::DataModel::List<ByteSpan>(list, kTestListLength)), CHIP_NO_ERROR);
    EXPECT_TRUE(writeClient.IsWriteRequestChunked());

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 0);
    EXPECT_EQ(callback.mOnDoneCalled, 0);

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 1;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 1;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.SendWriteRequest(GetSessionBobToAlice()), CHIP_NO_ERROR);
    DrainAndServiceIO();

    EXPECT_EQ(GetLoopback().mSentMessageCount, 2u);
    EXPECT_EQ(GetLoopback().mDroppedMessageCount, 1u);

    System::PacketBufferHandle msgBuf = System::PacketBufferHandle::New(kMaxSecureSduLengthBytes);
    EXPECT_FALSE(msgBuf.IsNull());
    System::PacketBufferTLVWriter writer;
    writer.Init(std::move(msgBuf));
    StatusResponseMessage::Builder response;
    EXPECT_SUCCESS(response.Init(&writer));
    response.Status(Protocols::InteractionModel::Status::Busy);
    EXPECT_EQ(writer.Finalize(&msgBuf), CHIP_NO_ERROR);
    PayloadHeader payloadHeader;
    payloadHeader.SetExchangeID(0);
    payloadHeader.SetMessageType(chip::Protocols::InteractionModel::MsgType::StatusResponse);

    // Since we are dropping packets, things are not getting acked.  Set up
    // our MRP state to look like what it would have looked like if the
    // packet had not gotten dropped.
    PretendWeGotReplyFromServer(*this, writeClient.mExchangeCtx.Get());

    GetLoopback().mSentMessageCount                 = 0;
    GetLoopback().mNumMessagesToDrop                = 0;
    GetLoopback().mNumMessagesToAllowBeforeDropping = 0;
    GetLoopback().mDroppedMessageCount              = 0;
    EXPECT_EQ(writeClient.OnMessageReceived(writeClient.mExchangeCtx.Get(), payloadHeader, std::move(msgBuf)),
              CHIP_IM_GLOBAL_STATUS(Busy));
    DrainAndServiceIO();
    EXPECT_EQ(callback.mError, CHIP_IM_GLOBAL_STATUS(Busy));

    EXPECT_EQ(callback.mOnSuccessCalled, 0);
    EXPECT_EQ(callback.mOnErrorCalled, 1);
    EXPECT_EQ(callback.mOnDoneCalled, 1);

    engine->Shutdown();
    ExpireSessionAliceToBob();
    ExpireSessionBobToAlice();
    EXPECT_SUCCESS(CreateSessionAliceToBob());
    EXPECT_SUCCESS(CreateSessionBobToAlice());
}

} // namespace app
} // namespace chip
