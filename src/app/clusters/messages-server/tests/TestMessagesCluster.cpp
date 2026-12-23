/*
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

#include <app/clusters/messages-server/MessagesCluster.h>
#include <pw_unit_test/framework.h>

#include <app/server-cluster/testing/ClusterTester.h>
#include <app/server-cluster/testing/TestServerClusterContext.h>
#include <app/server-cluster/testing/ValidateGlobalAttributes.h>
#include <clusters/Messages/Attributes.h>
#include <clusters/Messages/Commands.h>
#include <clusters/Messages/Events.h>
#include <clusters/Messages/Metadata.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::Messages;
using namespace chip::Testing;

using Protocols::InteractionModel::Status;

namespace {

constexpr EndpointId kTestEndpointId       = 1;
const uint8_t kMessageId[kMessageIdLength] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };

class FakeMessagesDelegate : public Delegate
{
public:
    CHIP_ERROR HandlePresentMessagesRequest(const ByteSpan &, const MessagePriorityEnum &, const BitMask<MessageControlBitmap> &,
                                            const DataModel::Nullable<uint32_t> &, const DataModel::Nullable<uint64_t> &,
                                            const CharSpan &,
                                            const Optional<DataModel::DecodableList<Structs::MessageResponseOptionStruct::Type>> &,
                                            const Optional<CharSpan> &, const Optional<CharSpan> &,
                                            FabricIndex fabricIndex) override
    {
        presentCount++;
        lastFabricIndex = fabricIndex;
        return commandResult;
    }

    CHIP_ERROR HandleCancelMessagesRequest(const DataModel::DecodableList<ByteSpan> &) override
    {
        cancelCount++;
        return commandResult;
    }

    CHIP_ERROR HandleGetMessages(AttributeValueEncoder & encoder) override
    {
        getMessagesCount++;
        return encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetActiveMessageIds(AttributeValueEncoder & encoder) override
    {
        getActiveMessageIdsCount++;
        return encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetSupportedLanguageCodes(AttributeValueEncoder & encoder) override
    {
        getSupportedLanguageCodesCount++;
        return encoder.EncodeEmptyList();
    }

    CHIP_ERROR HandleGetSupportedMimeTypes(AttributeValueEncoder & encoder) override
    {
        getSupportedMimeTypesCount++;
        return encoder.EncodeEmptyList();
    }

    uint32_t GetFeatureMap(EndpointId) override { return featureMap; }

    uint32_t featureMap                   = 0;
    CHIP_ERROR commandResult              = CHIP_NO_ERROR;
    size_t presentCount                   = 0;
    size_t cancelCount                    = 0;
    size_t getMessagesCount               = 0;
    size_t getActiveMessageIdsCount       = 0;
    size_t getSupportedLanguageCodesCount = 0;
    size_t getSupportedMimeTypesCount     = 0;
    FabricIndex lastFabricIndex           = kUndefinedFabricIndex;
};

struct TestMessagesCluster : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_SUCCESS(Platform::MemoryInit()); }
    static void TearDownTestSuite() { Platform::MemoryShutdown(); }

    void SetUp() override { ASSERT_SUCCESS(mCluster.Startup(mClusterTester.GetServerClusterContext())); }
    void TearDown() override { mCluster.Shutdown(ClusterShutdownType::kClusterShutdown); }

    template <typename RequestType>
    Status Invoke(const RequestType & request)
    {
        auto result = mClusterTester.Invoke(request);
        VerifyOrReturnValue(result.status.has_value(), Status::Failure);
        return result.status->GetStatusCode().GetStatus();
    }

    FakeMessagesDelegate mDelegate;
    MessagesCluster mCluster{ kTestEndpointId, mDelegate };
    ClusterTester mClusterTester{ mCluster };
};

Commands::PresentMessagesRequest::Type MakeValidRequest()
{
    Commands::PresentMessagesRequest::Type request;
    request.messageID   = ByteSpan(kMessageId);
    request.priority    = MessagePriorityEnum::kLow;
    request.messageText = "Hello"_span;
    return request;
}

} // namespace

TEST_F(TestMessagesCluster, AttributeListFollowsFeatureMap)
{
    EXPECT_TRUE(
        IsAttributesListEqualTo(mCluster, { Attributes::Messages::kMetadataEntry, Attributes::ActiveMessageIDs::kMetadataEntry }));

    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        { Attributes::Messages::kMetadataEntry, Attributes::ActiveMessageIDs::kMetadataEntry,
                                          Attributes::SupportedLanguageCodes::kMetadataEntry }));

    mDelegate.featureMap = to_underlying(Feature::kAudioMessages);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        { Attributes::Messages::kMetadataEntry, Attributes::ActiveMessageIDs::kMetadataEntry,
                                          Attributes::SupportedMimeTypes::kMetadataEntry }));

    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages) | to_underlying(Feature::kAudioMessages);
    EXPECT_TRUE(IsAttributesListEqualTo(mCluster,
                                        { Attributes::Messages::kMetadataEntry, Attributes::ActiveMessageIDs::kMetadataEntry,
                                          Attributes::SupportedLanguageCodes::kMetadataEntry,
                                          Attributes::SupportedMimeTypes::kMetadataEntry }));
}

TEST_F(TestMessagesCluster, AcceptedCommands)
{
    EXPECT_TRUE(IsAcceptedCommandsListEqualTo(
        mCluster, { Commands::PresentMessagesRequest::kMetadataEntry, Commands::CancelMessagesRequest::kMetadataEntry }));
}

TEST_F(TestMessagesCluster, ReadClusterRevision)
{
    uint16_t clusterRevision = 0;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ClusterRevision::Id, clusterRevision));
    EXPECT_EQ(clusterRevision, Messages::kRevision);
}

TEST_F(TestMessagesCluster, ReadFeatureMapFromDelegate)
{
    const uint32_t kExpectedFeatureMaps[] = {
        0,
        to_underlying(Feature::kReceivedConfirmation),
        to_underlying(Feature::kSpokenMessages) | to_underlying(Feature::kAudioMessages),
    };

    for (uint32_t expected : kExpectedFeatureMaps)
    {
        mDelegate.featureMap = expected;

        uint32_t featureMap = 0xFFFFFFFF;
        ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::FeatureMap::Id, featureMap));
        EXPECT_EQ(featureMap, expected);
    }
}

TEST_F(TestMessagesCluster, ListAttributeReadsAreForwardedToDelegate)
{
    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages) | to_underlying(Feature::kAudioMessages);

    Attributes::Messages::TypeInfo::DecodableType messages;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::Messages::Id, messages));
    EXPECT_EQ(mDelegate.getMessagesCount, 1u);

    Attributes::ActiveMessageIDs::TypeInfo::DecodableType activeMessageIds;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::ActiveMessageIDs::Id, activeMessageIds));
    EXPECT_EQ(mDelegate.getActiveMessageIdsCount, 1u);

    Attributes::SupportedLanguageCodes::TypeInfo::DecodableType languageCodes;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::SupportedLanguageCodes::Id, languageCodes));
    EXPECT_EQ(mDelegate.getSupportedLanguageCodesCount, 1u);

    Attributes::SupportedMimeTypes::TypeInfo::DecodableType mimeTypes;
    ASSERT_SUCCESS(mClusterTester.ReadAttribute(Attributes::SupportedMimeTypes::Id, mimeTypes));
    EXPECT_EQ(mDelegate.getSupportedMimeTypesCount, 1u);
}

TEST_F(TestMessagesCluster, ValidRequestSucceeds)
{
    EXPECT_EQ(Invoke(MakeValidRequest()), Status::Success);
    EXPECT_EQ(mDelegate.presentCount, 1u);
}

TEST_F(TestMessagesCluster, InvalidMessageIdLengthRejected)
{
    static const uint8_t kShortId[4] = { 0, 1, 2, 3 };
    auto request                     = MakeValidRequest();
    request.messageID                = ByteSpan(kShortId);
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, MessageTextTooLongRejected)
{
    static char longText[300];
    memset(longText, 'a', sizeof(longText) - 1);
    longText[sizeof(longText) - 1] = '\0';

    auto request        = MakeValidRequest();
    request.messageText = CharSpan::fromCharString(longText);
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, SpokenMessageBitWithoutFeatureRejected)
{
    auto request = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    request.languageCode = MakeOptional("en-US"_span);
    // The delegate's feature map defaults to 0 (no SpokenMessages feature).
    EXPECT_EQ(Invoke(request), Status::InvalidCommand);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, SpokenMessageBitWithoutLanguageCodeRejected)
{
    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    // languageCode intentionally omitted.
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, SpokenMessageWithLanguageCodeSucceeds)
{
    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    request.languageCode = MakeOptional("en-US"_span);
    EXPECT_EQ(Invoke(request), Status::Success);
    EXPECT_EQ(mDelegate.presentCount, 1u);
}

TEST_F(TestMessagesCluster, EmptyLanguageCodeRejected)
{
    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    request.languageCode = MakeOptional(CharSpan());
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, LanguageCodeTooLongRejected)
{
    static char longCode[64];
    memset(longCode, 'a', sizeof(longCode) - 1);
    longCode[sizeof(longCode) - 1] = '\0';

    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    request.languageCode = MakeOptional(CharSpan::fromCharString(longCode));
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, AudioMessageBitWithoutFeatureRejected)
{
    auto request = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    request.messageURI = MakeOptional("https://example.com/msg.mp3"_span);
    EXPECT_EQ(Invoke(request), Status::InvalidCommand);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, AudioMessageBitWithoutMessageUriRejected)
{
    mDelegate.featureMap = to_underlying(Feature::kAudioMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    // messageURI intentionally omitted.
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, AudioMessageWithMessageUriSucceeds)
{
    mDelegate.featureMap = to_underlying(Feature::kAudioMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    request.messageURI = MakeOptional("https://example.com/msg.mp3"_span);
    EXPECT_EQ(Invoke(request), Status::Success);
    EXPECT_EQ(mDelegate.presentCount, 1u);
}

TEST_F(TestMessagesCluster, EmptyMessageUriRejected)
{
    mDelegate.featureMap = to_underlying(Feature::kAudioMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    request.messageURI = MakeOptional(CharSpan());
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, MessageUriTooLongRejected)
{
    static char longUri[300];
    memset(longUri, 'a', sizeof(longUri) - 1);
    longUri[sizeof(longUri) - 1] = '\0';

    mDelegate.featureMap = to_underlying(Feature::kAudioMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    request.messageURI = MakeOptional(CharSpan::fromCharString(longUri));
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, BothBitsWithoutMultiModalFeatureRejected)
{
    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages) | to_underlying(Feature::kAudioMessages);
    auto request         = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    request.languageCode = MakeOptional("en-US"_span);
    request.messageURI   = MakeOptional("https://example.com/msg.mp3"_span);
    EXPECT_EQ(Invoke(request), Status::InvalidCommand);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, BothBitsWithMultiModalFeatureSucceeds)
{
    mDelegate.featureMap = to_underlying(Feature::kSpokenMessages) | to_underlying(Feature::kAudioMessages) |
        to_underlying(Feature::kMultiModalMessages);
    auto request = MakeValidRequest();
    request.messageControl.Set(MessageControlBitmap::kSpokenMessage);
    request.messageControl.Set(MessageControlBitmap::kAudioMessage);
    request.languageCode = MakeOptional("en-US"_span);
    request.messageURI   = MakeOptional("https://example.com/msg.mp3"_span);
    EXPECT_EQ(Invoke(request), Status::Success);
    EXPECT_EQ(mDelegate.presentCount, 1u);
}

TEST_F(TestMessagesCluster, ResponsesWithoutConfirmationResponseFeatureRejected)
{
    Structs::MessageResponseOptionStruct::Type option;
    option.messageResponseID = MakeOptional(static_cast<uint32_t>(1));
    option.label             = MakeOptional("Yes"_span);

    auto request = MakeValidRequest();
    // The delegate's feature map defaults to 0 (no ConfirmationResponse feature).
    request.responses = MakeOptional(DataModel::List<const Structs::MessageResponseOptionStruct::Type>(&option, 1));
    EXPECT_EQ(Invoke(request), Status::InvalidCommand);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, ResponsesWithConfirmationResponseFeatureSucceeds)
{
    Structs::MessageResponseOptionStruct::Type option;
    option.messageResponseID = MakeOptional(static_cast<uint32_t>(1));
    option.label             = MakeOptional("Yes"_span);

    mDelegate.featureMap = to_underlying(Feature::kConfirmationResponse);
    auto request         = MakeValidRequest();
    request.responses    = MakeOptional(DataModel::List<const Structs::MessageResponseOptionStruct::Type>(&option, 1));
    EXPECT_EQ(Invoke(request), Status::Success);
    EXPECT_EQ(mDelegate.presentCount, 1u);
}

TEST_F(TestMessagesCluster, TooManyResponseOptionsRejected)
{
    Structs::MessageResponseOptionStruct::Type options[5];
    for (size_t i = 0; i < 5; ++i)
    {
        options[i].messageResponseID = MakeOptional(static_cast<uint32_t>(i + 1));
        options[i].label             = MakeOptional("Option"_span);
    }

    mDelegate.featureMap = to_underlying(Feature::kConfirmationResponse);
    auto request         = MakeValidRequest();
    request.responses    = MakeOptional(DataModel::List<const Structs::MessageResponseOptionStruct::Type>(options, 5));
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, ResponseOptionMissingIdRejected)
{
    Structs::MessageResponseOptionStruct::Type option;
    option.label = MakeOptional("Yes"_span);
    // messageResponseID intentionally omitted.

    mDelegate.featureMap = to_underlying(Feature::kConfirmationResponse);
    auto request         = MakeValidRequest();
    request.responses    = MakeOptional(DataModel::List<const Structs::MessageResponseOptionStruct::Type>(&option, 1));
    EXPECT_EQ(Invoke(request), Status::InvalidCommand);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, ResponseOptionLabelTooLongRejected)
{
    static char longLabel[64];
    memset(longLabel, 'a', sizeof(longLabel) - 1);
    longLabel[sizeof(longLabel) - 1] = '\0';

    Structs::MessageResponseOptionStruct::Type option;
    option.messageResponseID = MakeOptional(static_cast<uint32_t>(1));
    option.label             = MakeOptional(CharSpan::fromCharString(longLabel));

    mDelegate.featureMap = to_underlying(Feature::kConfirmationResponse);
    auto request         = MakeValidRequest();
    request.responses    = MakeOptional(DataModel::List<const Structs::MessageResponseOptionStruct::Type>(&option, 1));
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, NullSentinelStartTimeRejectedWithConstraintError)
{
    // 0xFFFFFFFF is the reserved null encoding of a nullable uint32, so it is not a valid StartTime.
    auto request = MakeValidRequest();
    request.startTime.SetNonNull(0xFFFFFFFFu);
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, NullSentinelDurationRejectedWithConstraintError)
{
    // 0xFFFFFFFFFFFFFFFF is the reserved null encoding of a nullable uint64, so it is not a valid Duration.
    auto request = MakeValidRequest();
    request.duration.SetNonNull(0xFFFFFFFFFFFFFFFFu);
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, MalformedPresentRequestRejectedWithInvalidCommand)
{
    // The fields of CancelMessagesRequest do not decode as PresentMessagesRequest: field 0 is a list
    // where PresentMessagesRequest expects an octet string.
    const ByteSpan messageIds[] = { ByteSpan(kMessageId) };
    Commands::CancelMessagesRequest::Type payload;
    payload.messageIDs = DataModel::List<const ByteSpan>(messageIds);

    auto result = mClusterTester.Invoke(Commands::PresentMessagesRequest::Id, payload);
    ASSERT_TRUE(result.status.has_value());
    EXPECT_EQ(result.status->GetStatusCode().GetStatus(), Status::InvalidCommand);
    EXPECT_EQ(mDelegate.presentCount, 0u);
}

TEST_F(TestMessagesCluster, PresentPassesAccessingFabricIndexToDelegate)
{
    constexpr FabricIndex kFabricIndex = 2;
    mClusterTester.SetFabricIndex(kFabricIndex);

    EXPECT_EQ(Invoke(MakeValidRequest()), Status::Success);
    EXPECT_EQ(mDelegate.lastFabricIndex, kFabricIndex);
}

TEST_F(TestMessagesCluster, DelegateErrorIsReportedAsFailure)
{
    mDelegate.commandResult = CHIP_ERROR_INTERNAL;
    EXPECT_EQ(Invoke(MakeValidRequest()), Status::Failure);
}

TEST_F(TestMessagesCluster, DelegateStatusErrorIsReturnedAsThatStatus)
{
    mDelegate.commandResult = CHIP_IM_GLOBAL_STATUS(NotFound);
    EXPECT_EQ(Invoke(MakeValidRequest()), Status::NotFound);
}

TEST_F(TestMessagesCluster, CancelValidRequestSucceeds)
{
    const ByteSpan messageIds[] = { ByteSpan(kMessageId) };

    Commands::CancelMessagesRequest::Type request;
    request.messageIDs = DataModel::List<const ByteSpan>(messageIds);
    EXPECT_EQ(Invoke(request), Status::Success);
    EXPECT_EQ(mDelegate.cancelCount, 1u);
}

TEST_F(TestMessagesCluster, CancelInvalidMessageIdLengthRejected)
{
    static const uint8_t kShortId[4] = { 0, 1, 2, 3 };
    const ByteSpan messageIds[]      = { ByteSpan(kMessageId), ByteSpan(kShortId) };

    Commands::CancelMessagesRequest::Type request;
    request.messageIDs = DataModel::List<const ByteSpan>(messageIds);
    EXPECT_EQ(Invoke(request), Status::ConstraintError);
    EXPECT_EQ(mDelegate.cancelCount, 0u);
}

TEST_F(TestMessagesCluster, MessageQueuedEventCarriesMessageId)
{
    ASSERT_SUCCESS(mCluster.GenerateMessageQueuedEvent(ByteSpan(kMessageId)));

    auto event = mClusterTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->eventOptions.mPath.mEndpointId, kTestEndpointId);
    EXPECT_EQ(event->eventOptions.mPath.mClusterId, Messages::Id);
    EXPECT_EQ(event->eventOptions.mPath.mEventId, Events::MessageQueued::Id);

    Events::MessageQueued::DecodableType decoded;
    ASSERT_SUCCESS(event->GetEventData(decoded));
    EXPECT_TRUE(decoded.messageID.data_equal(ByteSpan(kMessageId)));
}

TEST_F(TestMessagesCluster, MessagePresentedEventCarriesMessageId)
{
    ASSERT_SUCCESS(mCluster.GenerateMessagePresentedEvent(ByteSpan(kMessageId)));

    auto event = mClusterTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->eventOptions.mPath.mEventId, Events::MessagePresented::Id);

    Events::MessagePresented::DecodableType decoded;
    ASSERT_SUCCESS(event->GetEventData(decoded));
    EXPECT_TRUE(decoded.messageID.data_equal(ByteSpan(kMessageId)));
}

TEST_F(TestMessagesCluster, MessageNotPresentedEventCarriesFields)
{
    constexpr FabricIndex kFabricIndex = 2;
    ASSERT_SUCCESS(mCluster.GenerateMessageNotPresentedEvent(ByteSpan(kMessageId), true, kFabricIndex));

    auto event = mClusterTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->eventOptions.mPath.mEventId, Events::MessageNotPresented::Id);

    Events::MessageNotPresented::DecodableType decoded;
    ASSERT_SUCCESS(event->GetEventData(decoded));
    EXPECT_TRUE(decoded.messageID.data_equal(ByteSpan(kMessageId)));
    EXPECT_TRUE(decoded.removedFromQueue);
    EXPECT_EQ(decoded.fabricIndex, kFabricIndex);
}

TEST_F(TestMessagesCluster, MessageCompleteEventWithNullResponse)
{
    ASSERT_SUCCESS(mCluster.GenerateMessageCompleteEvent(ByteSpan(kMessageId), Optional<DataModel::Nullable<uint32_t>>(),
                                                         Optional<DataModel::Nullable<CharSpan>>(),
                                                         DataModel::Nullable<FutureMessagePreferenceEnum>()));

    auto event = mClusterTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->eventOptions.mPath.mEventId, Events::MessageComplete::Id);

    Events::MessageComplete::DecodableType decoded;
    ASSERT_SUCCESS(event->GetEventData(decoded));
    EXPECT_TRUE(decoded.messageID.data_equal(ByteSpan(kMessageId)));
    EXPECT_FALSE(decoded.responseID.HasValue());
    EXPECT_FALSE(decoded.reply.HasValue());
    EXPECT_TRUE(decoded.futureMessagesPreference.IsNull());
}

TEST_F(TestMessagesCluster, MessageCompleteEventWithRealResponse)
{
    ASSERT_SUCCESS(mCluster.GenerateMessageCompleteEvent(
        ByteSpan(kMessageId), MakeOptional(DataModel::Nullable<uint32_t>(static_cast<uint32_t>(1))),
        MakeOptional(DataModel::Nullable<CharSpan>("Yes"_span)),
        DataModel::Nullable<FutureMessagePreferenceEnum>(FutureMessagePreferenceEnum::kAllowed)));

    auto event = mClusterTester.GetNextGeneratedEvent();
    ASSERT_TRUE(event.has_value());

    Events::MessageComplete::DecodableType decoded;
    ASSERT_SUCCESS(event->GetEventData(decoded));
    ASSERT_TRUE(decoded.responseID.HasValue());
    ASSERT_FALSE(decoded.responseID.Value().IsNull());
    EXPECT_EQ(decoded.responseID.Value().Value(), 1u);
    ASSERT_TRUE(decoded.reply.HasValue());
    ASSERT_FALSE(decoded.reply.Value().IsNull());
    EXPECT_TRUE(decoded.reply.Value().Value().data_equal("Yes"_span));
    ASSERT_FALSE(decoded.futureMessagesPreference.IsNull());
    EXPECT_EQ(decoded.futureMessagesPreference.Value(), FutureMessagePreferenceEnum::kAllowed);
}

TEST_F(TestMessagesCluster, EventBeforeStartupFails)
{
    FakeMessagesDelegate delegate;
    MessagesCluster cluster(kTestEndpointId, delegate);

    EXPECT_EQ(cluster.GenerateMessageQueuedEvent(ByteSpan(kMessageId)), CHIP_ERROR_INCORRECT_STATE);
}
