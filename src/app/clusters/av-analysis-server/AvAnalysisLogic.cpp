/**
 *
 *    Copyright (c) 2025 Project CHIP Authors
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
 *
 */

#include <cstdint>

#include <app/AttributeAccessInterfaceRegistry.h>
#include <app/CommandHandlerInterfaceRegistry.h>
#include <app/EventLogging.h>
#include <app/InteractionModelEngine.h>
#include <app/clusters/av-analysis-server/AvAnalysisCluster.h>
#include <app/reporting/reporting.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <app/util/util.h>
#include <clusters/AvAnalysis/Metadata.h>
#include <lib/core/CHIPSafeCasts.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <protocols/interaction_model/StatusCode.h>

#include <algorithm>

using namespace chip::app::Clusters::AvAnalysis;
using namespace chip::app::Clusters::AvAnalysis::Structs;
using namespace chip::app::Clusters::AvAnalysis::Attributes;
using namespace chip::Protocols::InteractionModel;

namespace chip {
namespace app {
namespace Clusters {

namespace {

// The two fields a context is identified by throughout this cluster
bool SameContext(const Globals::Structs::SemanticTagStruct::Type & aLhs, const Globals::Structs::SemanticTagStruct::Type & aRhs)
{
    return aLhs.namespaceID == aRhs.namespaceID && aLhs.tag == aRhs.tag;
}

// Copies a decoded ZoneIDs list into aZoneIDs
CHIP_ERROR DecodeZoneIDs(const DataModel::DecodableList<uint16_t> & aList, std::vector<uint16_t> & aZoneIDs)
{
    size_t size = 0;
    ReturnErrorOnFailure(aList.ComputeSize(&size));
    aZoneIDs.reserve(size);
    auto iter = aList.begin();
    while (iter.Next())
    {
        aZoneIDs.push_back(iter.GetValue());
    }
    return CHIP_NO_ERROR;
}

} // namespace

AvAnalysisServerLogic::AvAnalysisServerLogic(
    EndpointId aEndpointId, BitFlags<Feature> aFeatures,
    const std::vector<Descriptor::Structs::SemanticTagStruct::Type> & aSupportedAmbientContexts,
    DataModel::Nullable<uint8_t> aMaxZones, uint8_t aMaxAnalysisStreamCount) :
    mEndpointId(aEndpointId),
    mFeatures(aFeatures), mSupportedAmbientContexts(aSupportedAmbientContexts), mMaxAnalysisStreamCount(aMaxAnalysisStreamCount),
    mMaxZones(aMaxZones)
{}

AvAnalysisServerLogic::~AvAnalysisServerLogic()
{
    CancelCameraInteraction();
    // Cancelling means no completion will arrive, so a parked command must be answered here too:
    // a Handle released without a status leaves the invoking client waiting for a response.
    FailParkedCommand();
}

void AvAnalysisServerLogic::FailParkedCommand()
{
    // A command still waiting on a camera interaction can no longer be completed.
    ConcreteCommandPath commandPath(kInvalidEndpointId, kInvalidClusterId, kInvalidCommandId);
    auto handleRef = mCameraInteraction.Complete(commandPath);
    if (auto * handler = handleRef.Get(); handler != nullptr)
    {
        handler->AddStatus(commandPath, Status::Failure);
    }
}

CHIP_ERROR AvAnalysisServerLogic::Startup(AttributePersistenceProvider & aAttributePersistenceProvider,
                                          const FabricTable & aFabricTable)
{
    VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
    mAttributePersistenceProvider = &aAttributePersistenceProvider;

    // Make sure mandated Features are set, one and only one of Local or Remote has to be set
    //
    VerifyOrReturnError(HasFeature(Feature::kLocalContextDetection) ^ HasFeature(Feature::kRemoteContextDetection),
                        CHIP_ERROR_INVALID_ARGUMENT,
                        ChipLogError(Zcl,
                                     "AvAnalysis: Feature configuration error. One and only one of "
                                     "Local or Remote Context Detection must be supported"));

    // The attribute is constrained to 50 entries, and the persisted size of the active triggers, which
    // may be every supported context, is computed from that
    VerifyOrReturnError(mSupportedAmbientContexts.size() <= kMaxSupportedAmbientContexts, CHIP_ERROR_INVALID_ARGUMENT,
                        ChipLogError(Zcl, "AvAnalysis: more than %u SupportedAmbientContexts",
                                     static_cast<unsigned>(kMaxSupportedAmbientContexts)));

    // If we don't have PerZoneSensivity then mMaxZones has to be Null
    VerifyOrReturnError(!(HasFeature(Feature::kPerZoneContextDetection) ^ !mMaxZones.IsNull()), CHIP_ERROR_INVALID_ARGUMENT,
                        ChipLogError(Zcl, "AvAnalysis: If Per Zone Sensitivity is set, Zones must be present, and vice versa"));

    // With Remote Context Detection the MaxAnalysisStreamCount fixed attribute has to be non-zero, and backing
    // storage for the AnalysisStreams attribute is needed.
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        VerifyOrReturnError(mMaxAnalysisStreamCount > 0, CHIP_ERROR_INVALID_ARGUMENT,
                            ChipLogError(Zcl, "AvAnalysis: MaxAnalysisStreamCount must be non-zero with Remote Detection"));

        VerifyOrReturnError(mCameraClient != nullptr, CHIP_ERROR_INCORRECT_STATE,
                            ChipLogError(Zcl, "AvAnalysis: a camera client is required with Remote Detection"));
        VerifyOrReturnError(mWebRTCClient != nullptr, CHIP_ERROR_INCORRECT_STATE,
                            ChipLogError(Zcl, "AvAnalysis: a WebRTC client is required with Remote Detection"));
        if (mStreamTable.Capacity() == 0)
        {
            ReturnErrorOnFailure(mStreamTable.Init(mMaxAnalysisStreamCount));
        }
    }

    LoadPersistentAttributes(aFabricTable);

    ChipLogProgress(Zcl, "AvAnalysis Cluster: Startup completed ");
    return CHIP_NO_ERROR;
}

void AvAnalysisServerLogic::CancelCameraInteraction()
{
    if (mCameraInteraction.InFlight() && mCameraClient != nullptr)
    {
        mCameraClient->Cancel();
    }
    if (mWebRTCClient != nullptr)
    {
        mWebRTCClient->Cancel();
    }
}

void AvAnalysisServerLogic::Shutdown()
{
    CancelCameraInteraction();

    for (auto & entry : mStreamTable)
    {
        entry.webRTCEndpointID.SetNull();
        entry.webRTCSessionID.SetNull();
        SetStreamState(entry, AnalysisStreamStateEnum::kPendingInitiation);
    }

    FailParkedCommand();

    if (mDelegate != nullptr)
    {
        mDelegate->ShutdownApp();
    }
}

void AvAnalysisServerLogic::OnFabricRemoved(FabricIndex aFabricIndex)
{
    RemoveStreamsOfFabrics([aFabricIndex](FabricIndex aStreamFabricIndex) { return aStreamFabricIndex == aFabricIndex; });
}

void AvAnalysisServerLogic::RemoveStreamsOfFabrics(const std::function<bool(FabricIndex)> & aIsRemoved)
{
    const uint8_t previousCount = mStreamTable.Count();

    // From the end, since the table fills the place of a removed entry with its last one
    for (uint8_t i = previousCount; i > 0; i--)
    {
        const AnalysisStreamEntry & entry = mStreamTable[static_cast<uint8_t>(i - 1)];
        if (aIsRemoved(entry.cameraNode.GetFabricIndex()))
        {
            ChipLogProgress(Zcl, "AvAnalysis[ep=%d]: removing stream %u of a removed fabric", mEndpointId, entry.analysisStreamID);
            mStreamTable.Remove(entry.analysisStreamID);
        }
    }

    VerifyOrReturn(mStreamTable.Count() != previousCount);
    MarkDirty(Attributes::CurrentAnalysisStreamCount::Id);
    MarkDirty(Attributes::AnalysisStreams::Id);
    LogErrorOnFailure(StoreAnalysisStreams());
}

bool AvAnalysisServerLogic::HasFeature(Feature aFeature) const
{
    return mFeatures.Has(aFeature);
}

void AvAnalysisServerLogic::SetStreamState(AnalysisStreamEntry & aEntry, AnalysisStreamStateEnum aState)
{
    VerifyOrReturn(aEntry.state != aState);
    aEntry.state = aState;
    MarkDirty(Attributes::AnalysisStreams::Id);
}

void AvAnalysisServerLogic::OnVideoStreamAllocated(Status aStatus, uint16_t aVideoStreamId)
{
    VerifyOrReturn(mCameraInteraction.GetState() == AvAnalysis::CameraInteraction::State::kEstablishing,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: unexpected allocation completion", mEndpointId));

    ScopedNodeId cameraNode = mCameraInteraction.CameraNode();
    ConcreteCommandPath commandPath(kInvalidEndpointId, kInvalidClusterId, kInvalidCommandId);
    // The client exchange may have died while the camera round-trip was in flight; the camera's
    // answer is ground truth and is recorded regardless, only the response needs a live handler.
    auto handleRef = mCameraInteraction.Complete(commandPath);
    auto * handler = handleRef.Get();

    // a non-SUCCESS camera response is propagated as the command status, no side-effects.
    if (aStatus != Status::Success)
    {
        VerifyOrReturn(handler != nullptr);
        handler->AddStatus(commandPath, aStatus);
        return;
    }

    // The camera answers a matching allocate with the existing VideoStreamID, so
    // a camera stream this table already tracks means the analysis stream already exists: respond
    // with its id rather than creating a second entry over the same stream.
    AnalysisStreamEntry * entry = mStreamTable.FindByCameraStream(cameraNode, aVideoStreamId);
    if (entry == nullptr)
    {
        entry = mStreamTable.Add(aVideoStreamId, cameraNode);
        if (entry == nullptr)
        {
            ChipLogError(Zcl, "AvAnalysis[ep=%d]: stream table rejected entry", mEndpointId);
            VerifyOrReturn(handler != nullptr);
            handler->AddStatus(commandPath, Status::ResourceExhausted);
            return;
        }

        MarkDirty(Attributes::CurrentAnalysisStreamCount::Id);
        MarkDirty(Attributes::AnalysisStreams::Id);
        LogErrorOnFailure(StoreAnalysisStreams());
    }

    VerifyOrReturn(handler != nullptr);
    Commands::EstablishAnalysisStreamResponse::Type response;
    response.analysisStreamID = entry->analysisStreamID;
    handler->AddResponse(commandPath, response);
}

void AvAnalysisServerLogic::OnVideoStreamDeallocated(Status aStatus, uint16_t aVideoStreamId)
{
    VerifyOrReturn(mCameraInteraction.GetState() == AvAnalysis::CameraInteraction::State::kRemoving,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: unexpected deallocation completion", mEndpointId));

    // The camera client reports the camera's VideoStreamID; the table entry is keyed by the
    // AnalysisStreamID recorded when the interaction began
    uint16_t analysisStreamId = mCameraInteraction.AnalysisStreamId();
    ConcreteCommandPath commandPath(kInvalidEndpointId, kInvalidClusterId, kInvalidCommandId);
    // The camera has completed the deallocation, so the table is reconciled even if the
    // client exchange died; only the response needs a live handler.
    auto handleRef = mCameraInteraction.Complete(commandPath);
    auto * handler = handleRef.Get();

    // NOT_FOUND means the camera no longer has the stream, so the removal this
    // command asked for is already true on both sides: retaining it would leave
    // an entry occupying capacity that no retry could ever remove.
    if (aStatus != Status::Success && aStatus != Status::NotFound)
    {
        VerifyOrReturn(handler != nullptr);
        handler->AddStatus(commandPath, aStatus);
        return;
    }

    if (mStreamTable.Remove(analysisStreamId))
    {
        MarkDirty(Attributes::CurrentAnalysisStreamCount::Id);
        MarkDirty(Attributes::AnalysisStreams::Id);
        LogErrorOnFailure(StoreAnalysisStreams());
    }

    VerifyOrReturn(handler != nullptr);
    handler->AddStatus(commandPath, aStatus);
}

CHIP_ERROR
AvAnalysisServerLogic::AcceptedCommands(ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    ReturnErrorOnFailure(builder.AppendElements({ Commands::EnableContextTriggers::kMetadataEntry }));
    ReturnErrorOnFailure(builder.AppendElements({ Commands::DisableContextTriggers::kMetadataEntry }));

    if (HasFeature(Feature::kRemoteContextDetection))
    {
        ReturnErrorOnFailure(builder.AppendElements({ Commands::EstablishAnalysisStream::kMetadataEntry }));
        ReturnErrorOnFailure(builder.AppendElements({ Commands::ActivateAnalysisStream::kMetadataEntry }));
        ReturnErrorOnFailure(builder.AppendElements({ Commands::DeactivateAnalysisStream::kMetadataEntry }));
        ReturnErrorOnFailure(builder.AppendElements({ Commands::RemoveAnalysisStream::kMetadataEntry }));
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR AvAnalysisServerLogic::GeneratedCommands(ReadOnlyBufferBuilder<CommandId> & builder)
{
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        ReturnErrorOnFailure(builder.AppendElements({ Commands::EstablishAnalysisStreamResponse::Id }));
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR AvAnalysisServerLogic::Attributes(ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    AttributeListBuilder listBuilder(builder);

    // Attributes that are set dependent on the Feature Flags
    AttributeListBuilder::OptionalAttributeEntry optionalAttributes[] = {
        { HasFeature(Feature::kRemoteContextDetection), MaxAnalysisStreamCount::kMetadataEntry },
        { HasFeature(Feature::kRemoteContextDetection), CurrentAnalysisStreamCount::kMetadataEntry },
        { HasFeature(Feature::kRemoteContextDetection), AnalysisStreams::kMetadataEntry },
    };

    return listBuilder.Append(Span(Attributes::kMandatoryMetadata), Span(optionalAttributes));
}

void AvAnalysisServerLogic::MarkDirty(AttributeId aAttributeId)
{
    if (mMarkDirtyCallback)
    {
        mMarkDirtyCallback(aAttributeId);
    }
}

CHIP_ERROR AvAnalysisServerLogic::ReadAndEncodeSupportedAmbientContexts(AttributeValueEncoder & aEncoder)
{
    return aEncoder.EncodeList([this](const auto & encoder) -> CHIP_ERROR {
        for (const auto & supportedAmbientContext : mSupportedAmbientContexts)
        {
            ReturnErrorOnFailure(encoder.Encode(supportedAmbientContext));
        }

        return CHIP_NO_ERROR;
    });
}

CHIP_ERROR AvAnalysisServerLogic::ReadAndEncodeActiveAmbientContextTriggers(AttributeValueEncoder & aEncoder)
{
    return aEncoder.EncodeList([this](const auto & encoder) -> CHIP_ERROR {
        for (auto & activeContextTrigger : mActiveAmbientContextTriggers)
        {
            AvAnalysis::Structs::ContextTriggerStruct::Type contextTrigger;
            contextTrigger.context = activeContextTrigger.GetContext();
            contextTrigger.zoneIDs = activeContextTrigger.GetZoneIDsForEncode();

            ReturnErrorOnFailure(encoder.Encode(contextTrigger));
        }

        return CHIP_NO_ERROR;
    });
}

CHIP_ERROR AvAnalysisServerLogic::ReadAndEncodeAnalysisStreams(AttributeValueEncoder & aEncoder)
{
    return aEncoder.EncodeList([this](const auto & encoder) -> CHIP_ERROR {
        for (const auto & analysisStream : mStreamTable)
        {
            ReturnErrorOnFailure(encoder.Encode(analysisStream.ToEncodableStruct()));
        }

        return CHIP_NO_ERROR;
    });
}

// Attribute mutators
CHIP_ERROR AvAnalysisServerLogic::SetTrackingEnabled(bool aTrackingEnabled)
{
    VerifyOrReturnValue(mTrackingEnabled != aTrackingEnabled, CHIP_NO_ERROR);

    mTrackingEnabled = aTrackingEnabled;
    CHIP_ERROR err   = StoreTrackingEnabled();
    if (err != CHIP_NO_ERROR)
    {
        mTrackingEnabled = !aTrackingEnabled;
        return err;
    }
    MarkDirty(AvAnalysis::Attributes::TrackingEnabled::Id);
    return CHIP_NO_ERROR;
}

/**
 * Persistence handling helper, stores the current value of the ActiveAmbientContextTriggers attribute in the KVS
 */
CHIP_ERROR AvAnalysisServerLogic::StoreActiveAmbientContextTriggers()
{
    VerifyOrReturnError(mAttributePersistenceProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
    Platform::ScopedMemoryBuffer<uint8_t> contextTriggers;
    MutableByteSpan bufferSpan;

    size_t maxBufferSize =
        ContextTriggerSerializedSize(mMaxZones.ValueOr(static_cast<uint8_t>(0))) * kMaxActiveAmbientContextTriggers +
        kContextTriggerArrayOverhead;

    if (!contextTriggers.Alloc(maxBufferSize))
    {
        return CHIP_ERROR_NO_MEMORY;
    }
    bufferSpan = MutableByteSpan{ contextTriggers.Get(), maxBufferSize };

    TLV::TLVWriter writer;

    writer.Init(bufferSpan);
    TLV::TLVType arrayType;
    ReturnErrorOnFailure(writer.StartContainer(TLV::AnonymousTag(), TLV::kTLVType_Array, arrayType));

    for (auto & contextTrigger : mActiveAmbientContextTriggers)
    {
        // Get the details to encode from the storage
        //
        ContextTriggerStruct::Type triggerStruct;
        triggerStruct.context = contextTrigger.GetContext();
        triggerStruct.zoneIDs = contextTrigger.GetZoneIDsForEncode();

        ReturnErrorOnFailure(triggerStruct.Encode(writer, TLV::AnonymousTag()));
    }

    ReturnErrorOnFailure(writer.EndContainer(arrayType));

    auto path = ConcreteAttributePath(mEndpointId, AvAnalysis::Id, Attributes::ActiveAmbientContextTriggers::Id);
    bufferSpan.reduce_size(writer.GetLengthWritten());
    ReturnErrorOnFailure(mAttributePersistenceProvider->WriteValue(path, bufferSpan));

    return CHIP_NO_ERROR;
}

/**
 * Persistence handling helper, reads the current value of the ActiveAmbientContextTriggers attribute from the KVS
 */
CHIP_ERROR AvAnalysisServerLogic::LoadActiveAmbientContextTriggers()
{
    VerifyOrReturnError(mAttributePersistenceProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);
    Platform::ScopedMemoryBuffer<uint8_t> contextTriggers;
    MutableByteSpan bufferSpan;

    size_t maxBufferSize =
        ContextTriggerSerializedSize(mMaxZones.ValueOr(static_cast<uint8_t>(0))) * kMaxActiveAmbientContextTriggers +
        kContextTriggerArrayOverhead;

    if (!contextTriggers.Alloc(maxBufferSize))
    {
        return CHIP_ERROR_NO_MEMORY;
    }
    bufferSpan = MutableByteSpan{ contextTriggers.Get(), maxBufferSize };

    auto path = ConcreteAttributePath(mEndpointId, AvAnalysis::Id, Attributes::ActiveAmbientContextTriggers::Id);

    CHIP_ERROR err = mAttributePersistenceProvider->ReadValue(path, bufferSpan);

    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogDetail(Zcl, "AvAnalysis[ep=%d]: No persisted ActiveAmbientContextTriggers.", mEndpointId);
        mActiveAmbientContextTriggers.clear();
        return CHIP_NO_ERROR;
    }

    ReturnErrorOnFailure(err);

    TLV::TLVReader reader;
    reader.Init(bufferSpan);

    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_Array, TLV::AnonymousTag()));
    TLV::TLVType arrayType;
    ReturnErrorOnFailure(reader.EnterContainer(arrayType));

    mActiveAmbientContextTriggers.clear();
    while ((err = reader.Next()) == CHIP_NO_ERROR)
    {
        ContextTriggerStruct::DecodableType trigger;
        ReturnErrorOnFailure(DataModel::Decode(reader, trigger));

        AvAnalysis::AmbientContextStorage triggerStorage;
        triggerStorage.SetContext(trigger.context);

        // ZoneIDs conforms to PerZoneContextDetection, so without the feature the field stays unset
        // and goes unencoded, as HandleEnableContextTriggers leaves it. Otherwise convert List to Vector.
        //
        if (!mMaxZones.IsNull())
        {
            std::vector<uint16_t> zoneIDs;

            // An entry stored without ZoneIDs reads as the entire frame
            if (trigger.zoneIDs.HasValue() && !trigger.zoneIDs.Value().IsNull())
            {
                ReturnErrorOnFailure(DecodeZoneIDs(trigger.zoneIDs.Value().Value(), zoneIDs));
                triggerStorage.SetZoneIDs(MakeOptional(DataModel::MakeNullable(zoneIDs)));
            }
            else
            {
                triggerStorage.SetZoneIDs(MakeOptional(DataModel::NullNullable));
            }
        }

        mActiveAmbientContextTriggers.push_back(triggerStorage);
    }

    VerifyOrReturnError(err == CHIP_ERROR_END_OF_TLV, err);

    ReturnErrorOnFailure(reader.ExitContainer(arrayType));

    return reader.VerifyEndOfContainer();
}

/**
 * Persistence handling helper, stores the current contents of the analysis stream table in the KVS
 */
CHIP_ERROR AvAnalysisServerLogic::StoreAnalysisStreams()
{
    VerifyOrReturnError(mAttributePersistenceProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t maxBufferSize =
        AnalysisStreamTable::kEntrySerializedSize * mStreamTable.Capacity() + AnalysisStreamTable::kArraySerializedOverhead;
    Platform::ScopedMemoryBuffer<uint8_t> buffer;
    VerifyOrReturnError(buffer.Alloc(maxBufferSize), CHIP_ERROR_NO_MEMORY);

    TLV::TLVWriter writer;
    writer.Init(buffer.Get(), maxBufferSize);
    ReturnErrorOnFailure(mStreamTable.Encode(writer));

    auto path = ConcreteAttributePath(mEndpointId, AvAnalysis::Id, Attributes::AnalysisStreams::Id);
    return mAttributePersistenceProvider->WriteValue(path, ByteSpan(buffer.Get(), writer.GetLengthWritten()));
}

/**
 * Persistence handling helper, restores the analysis stream table from the KVS. Restored entries restart
 * from PendingInitiation as sessions do not survive a reboot.
 */
CHIP_ERROR AvAnalysisServerLogic::LoadAnalysisStreams()
{
    VerifyOrReturnError(mAttributePersistenceProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);

    size_t maxBufferSize =
        AnalysisStreamTable::kEntrySerializedSize * mStreamTable.Capacity() + AnalysisStreamTable::kArraySerializedOverhead;
    Platform::ScopedMemoryBuffer<uint8_t> buffer;
    VerifyOrReturnError(buffer.Alloc(maxBufferSize), CHIP_ERROR_NO_MEMORY);
    MutableByteSpan bufferSpan(buffer.Get(), maxBufferSize);

    auto path      = ConcreteAttributePath(mEndpointId, AvAnalysis::Id, Attributes::AnalysisStreams::Id);
    CHIP_ERROR err = mAttributePersistenceProvider->ReadValue(path, bufferSpan);
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogDetail(Zcl, "AvAnalysis[ep=%d]: No persisted AnalysisStreams.", mEndpointId);
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(err);

    TLV::TLVReader reader;
    reader.Init(bufferSpan);
    return mStreamTable.Decode(reader);
}

/**
 * Persistence handling helper, stores the TrackingEnabled attribute in the KVS
 */
CHIP_ERROR AvAnalysisServerLogic::StoreTrackingEnabled()
{
    VerifyOrReturnError(mAttributePersistenceProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);

    uint8_t value = mTrackingEnabled ? 1 : 0;
    auto path     = ConcreteAttributePath(mEndpointId, AvAnalysis::Id, Attributes::TrackingEnabled::Id);
    return mAttributePersistenceProvider->WriteValue(path, ByteSpan(&value, sizeof(value)));
}

/**
 * Persistence handling helper, restores the TrackingEnabled attribute from the KVS
 */
CHIP_ERROR AvAnalysisServerLogic::LoadTrackingEnabled()
{
    VerifyOrReturnError(mAttributePersistenceProvider != nullptr, CHIP_ERROR_INCORRECT_STATE);

    uint8_t value = 0;
    MutableByteSpan valueSpan(&value, sizeof(value));
    auto path      = ConcreteAttributePath(mEndpointId, AvAnalysis::Id, Attributes::TrackingEnabled::Id);
    CHIP_ERROR err = mAttributePersistenceProvider->ReadValue(path, valueSpan);
    if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(err);

    VerifyOrReturnError(valueSpan.size() == sizeof(value), CHIP_ERROR_INVALID_TLV_ELEMENT);
    mTrackingEnabled = (value != 0);
    return CHIP_NO_ERROR;
}

/**
 * Persistence handling helper, loads all non-volatile attributes from the KVS
 */
void AvAnalysisServerLogic::LoadPersistentAttributes(const FabricTable & aFabricTable)
{
    CHIP_ERROR err = CHIP_NO_ERROR;
    // Load ActiveAmbientContexts
    err = LoadActiveAmbientContextTriggers();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogDetail(Zcl, "AvAnalysis[ep=%d]: Unable to load the ActiveAmbientContexts from the KVS.", mEndpointId);

        // Clear the local storage
        mActiveAmbientContextTriggers.clear();
    }
    else
    {
        ChipLogDetail(Zcl, "AvAnalysis[ep=%d]: Loaded ActiveAmbientContexts", mEndpointId);
    }

    if (LoadTrackingEnabled() != CHIP_NO_ERROR)
    {
        ChipLogDetail(Zcl, "AvAnalysis[ep=%d]: Unable to load TrackingEnabled from the KVS.", mEndpointId);
        mTrackingEnabled = false;
    }

    if (HasFeature(Feature::kRemoteContextDetection) && LoadAnalysisStreams() != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: Unable to load AnalysisStreams from the KVS.", mEndpointId);
    }

    // The fabric of a camera may have been removed while the cluster was not running
    RemoveStreamsOfFabrics(
        [&aFabricTable](FabricIndex aFabricIndex) { return aFabricTable.FindFabricWithIndex(aFabricIndex) == nullptr; });

    // Signal delegate that all persistent configuration attributes have been loaded.
    if (mDelegate != nullptr)
    {
        TEMPORARY_RETURN_IGNORED mDelegate->PersistentAttributesLoadedCallback();
    }
}

/**
 * Handler for the EnableContextTriggers command.
 */
std::optional<DataModel::ActionReturnStatus>
AvAnalysisServerLogic::HandleEnableContextTriggers(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                                   const AvAnalysis::Commands::EnableContextTriggers::DecodableType & commandData)
{
    ChipLogProgress(Zcl, "AvAnalysis[ep=%d]: Enabling Context Triggers command handler entry.", mEndpointId);

    // RemoteContextDetection requires an established analysis stream:
    if (HasFeature(AvAnalysis::Feature::kRemoteContextDetection))
    {
        VerifyOrReturnError(mStreamTable.Count() > 0, Status::InvalidInState);
    }

    // Verify spec constraints, provided list is 50 entries or less if not null
    //
    size_t triggerCount = 0;
    if (!commandData.contextTriggers.IsNull())
    {
        CHIP_ERROR err = commandData.contextTriggers.Value().ComputeSize(&triggerCount);
        VerifyOrReturnError(err == CHIP_NO_ERROR, Status::Failure);
        VerifyOrReturnError(triggerCount <= AvAnalysis::kMaxContextTriggers, Status::ConstraintError);
    }

    // Server command logic starts here
    //
    if (!commandData.contextTriggers.IsNull())
    {
        // A trigger that survived validation, held until every trigger in the list has been
        // validated: each validation failure ends processing with no other side-effects, so
        // nothing may be applied until the whole list has passed.
        struct ValidatedTrigger
        {
            Globals::Structs::SemanticTagStruct::Type context;
            DataModel::Nullable<std::vector<uint16_t>> zoneIDs;
        };
        std::vector<ValidatedTrigger> validatedTriggers;
        validatedTriggers.reserve(triggerCount);

        // First pass: validate every provided trigger, applying nothing
        //
        auto iter = commandData.contextTriggers.Value().begin();
        while (iter.Next())
        {
            Structs::ContextTriggerStruct::DecodableType contextTrigger = iter.GetValue();

            // Make sure the context is part of our supported set
            //
            auto it = std::find_if(mSupportedAmbientContexts.begin(), mSupportedAmbientContexts.end(),
                                   [&contextTrigger](const Descriptor::Structs::SemanticTagStruct::Type & stt) {
                                       return SameContext(stt, contextTrigger.context);
                                   });

            VerifyOrReturnError(it != mSupportedAmbientContexts.end(), Status::ConstraintError);

            // The trigger context is valid, now check the ZoneIDs, which can only be present if PERZONEDETECT is set, likewise,
            // if we have the feature, then ZoneIDs have to be present
            //
            bool hasZoneIDs = contextTrigger.zoneIDs.HasValue();

            if ((hasZoneIDs && !HasFeature(AvAnalysis::Feature::kPerZoneContextDetection)) ||
                (!hasZoneIDs && HasFeature(AvAnalysis::Feature::kPerZoneContextDetection)))
            {
                return Status::InvalidCommand;
            }

            ValidatedTrigger validated;
            validated.context = *it;

            if (hasZoneIDs)
            {
                // Verify via the delegate that the provided list of ZoneIDs contains values present in ZoneManagement only
                // if the zoneIDs we have are not Null.
                //
                if (!contextTrigger.zoneIDs.Value().IsNull())
                {
                    std::vector<uint16_t> zoneIDs;
                    CHIP_ERROR err = DecodeZoneIDs(contextTrigger.zoneIDs.Value().Value(), zoneIDs);
                    VerifyOrReturnError(err == CHIP_NO_ERROR, Status::Failure);

                    // A repeated id would be stored and reported repeatedly, and could exceed the MaxZones entries the
                    // persisted size is computed from.
                    std::sort(zoneIDs.begin(), zoneIDs.end());
                    zoneIDs.erase(std::unique(zoneIDs.begin(), zoneIDs.end()), zoneIDs.end());

                    if (!zoneIDs.empty())
                    {
                        VerifyOrReturnError(mDelegate != nullptr, Status::Failure);
                        err = mDelegate->VerifyZoneIDsAreValid(zoneIDs);
                        VerifyOrReturnError(err == CHIP_NO_ERROR, Status::NotFound);
                    }
                    validated.zoneIDs.SetNonNull(std::move(zoneIDs));
                }
            }

            validatedTriggers.push_back(std::move(validated));
        }

        // Check with the delegate that additional contexts can be added
        //
        if (mDelegate != nullptr)
        {
            VerifyOrReturnError(mDelegate->CanAddContextTriggers(), Status::ResourceExhausted);
        }

        // Second pass: apply the validated triggers; duplicates in the list are ignored, the first occurrence wins
        //
        for (auto trigger = validatedTriggers.begin(); trigger != validatedTriggers.end(); ++trigger)
        {
            bool isDuplicate = std::any_of(validatedTriggers.begin(), trigger, [&trigger](const ValidatedTrigger & earlier) {
                return SameContext(earlier.context, trigger->context);
            });
            if (isDuplicate)
            {
                continue;
            }

            // Update our active trigger set with this new context.
            // If the context exists, update the zone IDs, otherwise add a new entry
            //
            auto it2 = std::find_if(
                mActiveAmbientContextTriggers.begin(), mActiveAmbientContextTriggers.end(),
                [&trigger](AvAnalysis::AmbientContextStorage & acs) { return SameContext(acs.GetContext(), trigger->context); });

            // Does an entry with this context already exist?
            //
            if (it2 == mActiveAmbientContextTriggers.end())
            {
                // No existing context, so just add this new one to the end
                //
                AvAnalysis::AmbientContextStorage newContextTrigger;
                newContextTrigger.SetContext(trigger->context);

                // if we have Per Zone Sensitivity, then we have ZoneIDs (which could be null), add those, this is empty otherwise
                if (HasFeature(AvAnalysis::Feature::kPerZoneContextDetection))
                {
                    newContextTrigger.SetZoneIDs(chip::MakeOptional(trigger->zoneIDs));
                }
                mActiveAmbientContextTriggers.push_back(newContextTrigger);
            }
            else
            {
                // Existing context, update the ZoneIDs, if Per Zone Sensitivity is set, to be that provided
                //
                if (HasFeature(AvAnalysis::Feature::kPerZoneContextDetection))
                {
                    it2->SetZoneIDs(chip::MakeOptional(trigger->zoneIDs));
                }
            }
        }
    }
    else
    {
        // Provided set is null, meaning all known context triggers should be activated
        // First check with the delegate that additional contexts can be added
        //
        if (mDelegate != nullptr)
        {
            VerifyOrReturnError(mDelegate->CanAddContextTriggers(), Status::ResourceExhausted);
        }

        // Set the active triggers to be the supported triggers
        mActiveAmbientContextTriggers.clear();

        for (const auto & supportedContext : mSupportedAmbientContexts)
        {
            AvAnalysis::AmbientContextStorage contextTrigger;
            contextTrigger.SetContext(supportedContext);

            // Set the ZoneIDs to null meaning all zones only if Per Zone Sensitivity is supported
            if (HasFeature(AvAnalysis::Feature::kPerZoneContextDetection))
            {
                contextTrigger.SetZoneIDs(chip::MakeOptional(DataModel::NullNullable));
            }
            mActiveAmbientContextTriggers.push_back(contextTrigger);
        }
    }

    // Inform the delegate of the new active context set. The delegate will read the updated contents
    // of the attribute
    //
    if (mDelegate != nullptr)
    {
        mDelegate->ActiveAmbientContextTriggersUpdated();
    }
    MarkDirty(AvAnalysis::Attributes::ActiveAmbientContextTriggers::Id);
    LogErrorOnFailure(StoreActiveAmbientContextTriggers());

    return Status::Success;
}

/**
 * Handler for the DisableContextTriggers command.  The functionality is the same for both local and remote
 * cases.
 */
std::optional<DataModel::ActionReturnStatus>
AvAnalysisServerLogic::HandleDisableContextTriggers(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                                    const AvAnalysis::Commands::DisableContextTriggers::DecodableType & commandData)
{
    // Verify spec constraints, provided list is 50 entries or less if not null
    //
    if (!commandData.contextTriggers.IsNull())
    {
        size_t size;
        CHIP_ERROR err = commandData.contextTriggers.Value().ComputeSize(&size);
        VerifyOrReturnError(err == CHIP_NO_ERROR, Status::Failure);
        VerifyOrReturnError(size <= AvAnalysis::kMaxContextTriggers, Status::ConstraintError);
    }

    // Server command logic starts here
    //
    Status outcome = Status::Success;

    if (!commandData.contextTriggers.IsNull())
    {
        // Each failure below ends processing with no other side-effects, so the whole list is worked
        // through on a copy and the result installed only once every trigger has passed.
        std::vector<AvAnalysis::AmbientContextStorage> updated = mActiveAmbientContextTriggers;

        auto iter = commandData.contextTriggers.Value().begin();

        while (iter.Next())
        {
            Structs::ContextTriggerStruct::DecodableType contextTrigger = iter.GetValue();

            // Make sure the context is part of our active set
            //
            auto it = std::find_if(updated.begin(), updated.end(), [&contextTrigger](AmbientContextStorage & acs) {
                return SameContext(acs.GetContext(), contextTrigger.context);
            });

            if (it == updated.end())
            {
                outcome = Status::DynamicConstraintError;
                break;
            }

            // The trigger context is valid, now check the ZoneIDs, which can only be present if PERZONEDETECT is set, likewise,
            // if we have the feature, then ZoneIDs have to be present
            //
            bool hasZoneIDs = contextTrigger.zoneIDs.HasValue();

            if ((hasZoneIDs && !HasFeature(AvAnalysis::Feature::kPerZoneContextDetection)) ||
                (!hasZoneIDs && HasFeature(AvAnalysis::Feature::kPerZoneContextDetection)))
            {
                outcome = Status::InvalidCommand;
                break;
            }

            if (hasZoneIDs)
            {
                // Verify via the delegate that the provided list of ZoneIDs contains values present in ZoneManagement only
                // if the zoneIDs we have are not Null.
                //
                if (!contextTrigger.zoneIDs.Value().IsNull())
                {
                    std::vector<uint16_t> zoneIDs;
                    CHIP_ERROR err = DecodeZoneIDs(contextTrigger.zoneIDs.Value().Value(), zoneIDs);
                    if (err != CHIP_NO_ERROR)
                    {
                        outcome = Status::Failure;
                        break;
                    }
                    if (!zoneIDs.empty())
                    {
                        VerifyOrReturnError(mDelegate != nullptr, Status::Failure);
                        err = mDelegate->VerifyZoneIDsAreValid(zoneIDs);
                        if (err != CHIP_NO_ERROR)
                        {
                            outcome = Status::NotFound;
                            break;
                        }
                    }
                }
            }

            // If Per Zone Sensitivity is not supported, remove the current context
            //
            if (!HasFeature(AvAnalysis::Feature::kPerZoneContextDetection))
            {
                updated.erase(it);
            }
            else
            {
                // Per Zone Sensitivity is supported.
                // If the ZoneIDs are null, remove the current context
                //
                if (contextTrigger.zoneIDs.Value().IsNull())
                {
                    updated.erase(it);
                }
                else
                {
                    // If the current set is null, that means all zones, disable is only valid also for all zones
                    //
                    if (it->GetZoneIDs().Value().IsNull())
                    {
                        outcome = Status::DynamicConstraintError;
                        break;
                    }

                    // Remove the ZoneIds provided from the current set, if this results in an empty list, remove the entry
                    //
                    DataModel::DecodableList<uint16_t> zoneIDsToRemove = contextTrigger.zoneIDs.Value().Value();
                    std::vector<uint16_t> updatedZoneIDList;
                    std::vector<uint16_t> currentZoneIds = it->GetZoneIDs().Value().Value();
                    for (const auto & item : currentZoneIds)
                    {
                        if (!ZoneIDListContains(zoneIDsToRemove, item))
                        {
                            updatedZoneIDList.push_back(item);
                        }
                    }

                    // If the result is an empty list, remove, otherwise update
                    //
                    if (updatedZoneIDList.size() == 0)
                    {
                        updated.erase(it);
                    }
                    else
                    {
                        it->SetZoneIDs(chip::MakeOptional(DataModel::MakeNullable(updatedZoneIDList)));
                    }
                }
            }
        }

        VerifyOrReturnError(outcome == Status::Success, outcome);

        mActiveAmbientContextTriggers = std::move(updated);
    }
    else
    {
        // Provided set is null, meaning the active triggers attribute shall be set to an empty list
        //
        mActiveAmbientContextTriggers.clear();
    }

    // Inform the delegate of the new active context set. The delegate will read the updated contents
    // of the attribute
    //
    if (mDelegate != nullptr)
    {
        mDelegate->ActiveAmbientContextTriggersUpdated();
    }
    MarkDirty(AvAnalysis::Attributes::ActiveAmbientContextTriggers::Id);
    LogErrorOnFailure(StoreActiveAmbientContextTriggers());

    return outcome;
}

std::optional<DataModel::ActionReturnStatus> AvAnalysisServerLogic::HandleEstablishAnalysisStream(
    CommandHandler & handler, const ConcreteCommandPath & commandPath,
    const AvAnalysis::Commands::EstablishAnalysisStream::DecodableType & commandData)
{
    VerifyOrReturnValue(!mStreamTable.IsFull(), Status::ResourceExhausted);

    // One camera-bound command at a time; the response of this one depends on the camera's answer
    VerifyOrReturnValue(!mCameraInteraction.InFlight(), Status::Busy);

    // The camera SHALL be on the same fabric as the Analysis Node: reach it on the invoking client's fabric
    ScopedNodeId cameraNode(commandData.nodeID, handler.GetAccessingFabricIndex());

    mCameraInteraction.Begin(AvAnalysis::CameraInteraction::State::kEstablishing, handler, commandPath, cameraNode);
    CHIP_ERROR err = mCameraClient->RequestVideoStreamAllocation(cameraNode, *this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: failed to start stream allocation: %" CHIP_ERROR_FORMAT, mEndpointId, err.Format());
        mCameraInteraction.Abort();
        return (err == CHIP_ERROR_BUSY) ? Status::Busy : Status::Failure;
    }

    // Response is produced in OnVideoStreamAllocated once the camera answers
    return std::nullopt;
}

/**
 * Handler for the ActivateAnalysisStream command, it initiates a WebRTC session for the
 * stream through the WebRTC client. The PushAV transport path
 * is not supported by this implementation and will answer INVALID_COMMAND.
 * The response follows the offer exchange's outcome, not the sending of ProvideOffer.
 */
std::optional<DataModel::ActionReturnStatus>
AvAnalysisServerLogic::HandleActivateAnalysisStream(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                                    const AvAnalysis::Commands::ActivateAnalysisStream::DecodableType & commandData)
{
    AnalysisStreamEntry * entry = mStreamTable.Find(commandData.analysisStreamID);
    VerifyOrReturnValue(entry != nullptr, Status::NotFound);

    // Any state other than PendingInitiation or Failure is answered SUCCESS with no side-effects (11.9.8.5)
    VerifyOrReturnValue(entry->state == AnalysisStreamStateEnum::kPendingInitiation ||
                            entry->state == AnalysisStreamStateEnum::kFailure,
                        Status::Success);

    // Exactly one of the endpoint fields selects the transport
    VerifyOrReturnValue(commandData.webRTCEndpointID.HasValue() != commandData.pushAVEndpointID.HasValue(), Status::InvalidCommand);

    // The PushAV transport path is not supported by this implementation
    VerifyOrReturnValue(!commandData.pushAVEndpointID.HasValue(), Status::InvalidCommand,
                        ChipLogError(Zcl, "AvAnalysis[ep=%d]: PushAV activation is not supported", mEndpointId));

    VerifyOrReturnValue(commandData.webRTCEndpointID.Value() != kInvalidEndpointId, Status::NotFound,
                        ChipLogError(Zcl, "AvAnalysis[ep=%d]: WebRTCEndpointID is not an endpoint number", mEndpointId));

    // One camera-bound command at a time; the response of this one depends on the offer exchange
    VerifyOrReturnValue(!mCameraInteraction.InFlight(), Status::Busy);

    const EndpointId webrtcEndpoint = commandData.webRTCEndpointID.Value();
    mCameraInteraction.Begin(AvAnalysis::CameraInteraction::State::kActivating, handler, commandPath, entry->cameraNode,
                             entry->analysisStreamID, webrtcEndpoint);
    CHIP_ERROR err = mWebRTCClient->RequestSession(entry->cameraNode, webrtcEndpoint, entry->videoStreamID, *this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: failed to start session initiation: %" CHIP_ERROR_FORMAT, mEndpointId, err.Format());
        mCameraInteraction.Abort();
        return (err == CHIP_ERROR_BUSY) ? Status::Busy : Status::Failure;
    }

    // Response is produced in OnSessionInitiated once the offer exchange concludes
    return std::nullopt;
}

/** Handler for DeactivateAnalysisStream; the response carries the camera's answer to EndSession, not the send */
std::optional<DataModel::ActionReturnStatus> AvAnalysisServerLogic::HandleDeactivateAnalysisStream(
    CommandHandler & handler, const ConcreteCommandPath & commandPath,
    const AvAnalysis::Commands::DeactivateAnalysisStream::DecodableType & commandData)
{
    AnalysisStreamEntry * entry = mStreamTable.Find(commandData.analysisStreamID);
    VerifyOrReturnValue(entry != nullptr, Status::NotFound);

    // Only an active stream can be deactivated
    VerifyOrReturnValue(entry->state == AnalysisStreamStateEnum::kWebRTCActive, Status::InvalidInState);

    // An active stream always carries its session association
    VerifyOrReturnValue(!entry->webRTCSessionID.IsNull() && !entry->webRTCEndpointID.IsNull(), Status::Failure,
                        ChipLogError(Zcl, "AvAnalysis[ep=%d]: active stream lacks its session association", mEndpointId));

    // One camera-bound command at a time; the response of this one depends on the camera's answer
    VerifyOrReturnValue(!mCameraInteraction.InFlight(), Status::Busy);

    mCameraInteraction.Begin(AvAnalysis::CameraInteraction::State::kDeactivating, handler, commandPath, entry->cameraNode,
                             entry->analysisStreamID);
    CHIP_ERROR err =
        mWebRTCClient->EndSession(entry->cameraNode, entry->webRTCEndpointID.Value(), entry->webRTCSessionID.Value(), *this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: failed to end session: %" CHIP_ERROR_FORMAT, mEndpointId, err.Format());
        mCameraInteraction.Abort();
        return (err == CHIP_ERROR_BUSY) ? Status::Busy : Status::Failure;
    }

    if (mCameraInteraction.GetState() == AvAnalysis::CameraInteraction::State::kDeactivating)
    {
        SetStreamState(*entry, AnalysisStreamStateEnum::kWebRTCPendingDeactivation);
    }

    // Response is produced in OnSessionEnded once the camera answers
    return std::nullopt;
}

std::optional<DataModel::ActionReturnStatus>
AvAnalysisServerLogic::HandleRemoveAnalysisStream(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                                  const AvAnalysis::Commands::RemoveAnalysisStream::DecodableType & commandData)
{
    AnalysisStreamEntry * entry = mStreamTable.Find(commandData.analysisStreamID);
    VerifyOrReturnValue(entry != nullptr, Status::NotFound);

    // only a stream in PendingInitiation may be removed
    VerifyOrReturnValue(entry->state == AnalysisStreamStateEnum::kPendingInitiation, Status::InvalidInState);

    // One camera-bound command at a time; the response of this one depends on the camera's answer
    VerifyOrReturnValue(!mCameraInteraction.InFlight(), Status::Busy);

    mCameraInteraction.Begin(AvAnalysis::CameraInteraction::State::kRemoving, handler, commandPath, entry->cameraNode,
                             entry->analysisStreamID);
    CHIP_ERROR err = mCameraClient->RequestVideoStreamDeallocation(entry->cameraNode, entry->videoStreamID, *this);
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: failed to start stream deallocation: %" CHIP_ERROR_FORMAT, mEndpointId, err.Format());
        mCameraInteraction.Abort();
        return (err == CHIP_ERROR_BUSY) ? Status::Busy : Status::Failure;
    }

    // Response is produced in OnVideoStreamDeallocated once the camera answers
    return std::nullopt;
}

/**
 * Local helper method that checks whether a provided zoneID is in a List of known zoneIDs
 *
 * @param list   the list of known zoneIDs
 * @param value  the zoneID we're checking for the presence of in the list
 * @return bool  true if the provided value is in the list
 */
bool AvAnalysisServerLogic::ZoneIDListContains(const DataModel::DecodableList<uint16_t> list, uint16_t value)
{
    auto iter = list.begin();

    while (iter.Next())
    {
        if (iter.GetValue() == value)
        {
            return true;
        }
    }
    return false;
}

bool AvAnalysisServerLogic::AreAllZoneIdsFound(const std::vector<uint16_t> & subset, const std::vector<uint16_t> & target)
{
    return std::all_of(subset.begin(), subset.end(),
                       [&](uint16_t val) { return std::find(target.begin(), target.end(), val) != target.end(); });
}

/**
 *
 */
bool AvAnalysisServerLogic::IsTriggeringContextActive(const Globals::Structs::SemanticTagStruct::Type aContext,
                                                      Optional<DataModel::Nullable<std::vector<uint16_t>>> aZoneIds)
{
    ChipLogProgress(Zcl, "AvAnalysisServer::IsTriggeringContextActive.");

    // If we have per zone detect, but no provided zones (Null counts as provided), then fail
    //
    if (HasFeature(Feature::kPerZoneContextDetection))
    {
        if (!aZoneIds.HasValue())
        {
            ChipLogError(Zcl, "AvAnalysisServer::IsTriggeringContextActive. No zone IDs with PerZoneDetect set.");
            return false;
        }
    }

    // Make sure the context is part of our active set
    //
    auto it = std::find_if(mActiveAmbientContextTriggers.begin(), mActiveAmbientContextTriggers.end(),
                           [&aContext](AmbientContextStorage & acs) { return SameContext(acs.GetContext(), aContext); });

    // If we have a discovered context, do any provided zoneIds also match.
    // If the context has Null zones then any zone ID matches
    //
    if (it != mActiveAmbientContextTriggers.end())
    {
        // If no Per Zone, then no local zones, we have a match
        if (!HasFeature(Feature::kPerZoneContextDetection))
        {
            return true;
        }

        // Get the Zone IDs for the context
        Optional<DataModel::Nullable<std::vector<uint16_t>>> mContextZoneIds = it->GetZoneIDs();

        // We know that we have local ZoneIDs, check anyway to keep compilers happy
        if (mContextZoneIds.HasValue())
        {
            if (mContextZoneIds.Value().IsNull())
            {
                // Null means match on all zones, doesn't matter what was passed in
                //
                return true;
            }

            // Compare the vectors, what was passed in has to be present in our local set.  If no zones passed in, fail. We
            // know that there is a value as we have Per Zone Detect, and we verified presence earlier.
            //
            if (aZoneIds.Value().IsNull())
            {
                return false;
            }

            if (AreAllZoneIdsFound(aZoneIds.Value().Value(), mContextZoneIds.Value().Value()))
            {
                return true;
            }
        }
    }

    return false;
}

void AvAnalysisServerLogic::OnSessionInitiated(Status aStatus, uint16_t aWebRTCSessionId, bool aOfferSent)
{
    VerifyOrReturn(mCameraInteraction.GetState() == AvAnalysis::CameraInteraction::State::kActivating,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: unexpected session initiation completion", mEndpointId));

    uint16_t analysisStreamId       = mCameraInteraction.AnalysisStreamId();
    const EndpointId webrtcEndpoint = mCameraInteraction.WebRTCEndpoint();
    ConcreteCommandPath commandPath(kInvalidEndpointId, kInvalidClusterId, kInvalidCommandId);

    auto handleRef = mCameraInteraction.Complete(commandPath);
    auto * handler = handleRef.Get();

    AnalysisStreamEntry * entry = mStreamTable.Find(analysisStreamId);
    if (entry == nullptr)
    {
        // A Remove would have answered Busy, so the fabric of the camera was removed during the activation
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: stream %u removed while activating", mEndpointId, analysisStreamId);
        VerifyOrReturn(handler != nullptr);
        handler->AddStatus(commandPath, Status::NotFound);
        return;
    }

    if (aStatus != Status::Success)
    {
        // Sending the offer initiates the session, so a failure after that is a failure of the stream,
        // recorded against the endpoint the offer went to
        if (aOfferSent)
        {
            entry->webRTCEndpointID = DataModel::MakeNullable(webrtcEndpoint);
            SetStreamState(*entry, AnalysisStreamStateEnum::kFailure);
        }

        VerifyOrReturn(handler != nullptr);
        handler->AddStatus(commandPath, aStatus);
        return;
    }

    entry->webRTCEndpointID = DataModel::MakeNullable(webrtcEndpoint);
    entry->webRTCSessionID  = DataModel::MakeNullable(aWebRTCSessionId);
    SetStreamState(*entry, AnalysisStreamStateEnum::kWebRTCInitiated);

    VerifyOrReturn(handler != nullptr);
    handler->AddStatus(commandPath, Status::Success);
}

void AvAnalysisServerLogic::OnSessionActive(const ScopedNodeId & aCameraNode, uint16_t aWebRTCSessionId)
{
    AnalysisStreamEntry * entry = FindByWebRTCSession(aCameraNode, aWebRTCSessionId);
    VerifyOrReturn(entry != nullptr,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: unknown session %u active", mEndpointId, aWebRTCSessionId));
    VerifyOrReturn(entry->state == AnalysisStreamStateEnum::kWebRTCInitiated,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: session %u active in an unexpected state", mEndpointId, aWebRTCSessionId));

    SetStreamState(*entry, AnalysisStreamStateEnum::kWebRTCActive);
}

void AvAnalysisServerLogic::OnSessionFailed(const ScopedNodeId & aCameraNode, uint16_t aWebRTCSessionId)
{
    AnalysisStreamEntry * entry = FindByWebRTCSession(aCameraNode, aWebRTCSessionId);
    VerifyOrReturn(entry != nullptr,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: unknown session %u failed", mEndpointId, aWebRTCSessionId));

    // If the flow fails at any point post-initiation
    VerifyOrReturn(entry->state == AnalysisStreamStateEnum::kWebRTCInitiated ||
                       entry->state == AnalysisStreamStateEnum::kWebRTCActive,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: session %u failed in an unexpected state", mEndpointId, aWebRTCSessionId));

    ChipLogError(Zcl, "AvAnalysis[ep=%d]: session %u failed", mEndpointId, aWebRTCSessionId);

    // The session is gone; the endpoint stays populated until a deactivation or re-activation
    entry->webRTCSessionID.SetNull();
    SetStreamState(*entry, AnalysisStreamStateEnum::kFailure);
}

void AvAnalysisServerLogic::OnSessionEnded(Status aStatus, uint16_t aWebRTCSessionId)
{
    VerifyOrReturn(mCameraInteraction.GetState() == AvAnalysis::CameraInteraction::State::kDeactivating,
                   ChipLogError(Zcl, "AvAnalysis[ep=%d]: unexpected session end completion", mEndpointId));

    uint16_t analysisStreamId = mCameraInteraction.AnalysisStreamId();
    ConcreteCommandPath commandPath(kInvalidEndpointId, kInvalidClusterId, kInvalidCommandId);

    auto handleRef = mCameraInteraction.Complete(commandPath);
    auto * handler = handleRef.Get();

    AnalysisStreamEntry * entry = mStreamTable.Find(analysisStreamId);
    if (entry == nullptr)
    {
        ChipLogError(Zcl, "AvAnalysis[ep=%d]: stream %u removed while deactivating", mEndpointId, analysisStreamId);
        VerifyOrReturn(handler != nullptr);
        handler->AddStatus(commandPath, Status::NotFound);
        return;
    }

    if (aStatus == Status::Success)
    {
        // The session is over: back to an activatable stream with no session associations
        entry->webRTCEndpointID.SetNull();
        entry->webRTCSessionID.SetNull();
        SetStreamState(*entry, AnalysisStreamStateEnum::kPendingInitiation);
    }
    else
    {
        // Any other answer, NOT_FOUND included, sets Failure, no reconciliation as in Remove
        // The client no longer tracks a session whose EndSession failed, so the entry refers to
        // none; the endpoint stays populated until a deactivation or re-activation
        entry->webRTCSessionID.SetNull();
        SetStreamState(*entry, AnalysisStreamStateEnum::kFailure);
    }

    VerifyOrReturn(handler != nullptr);
    handler->AddStatus(commandPath, aStatus);
}

AnalysisStreamEntry * AvAnalysisServerLogic::FindByWebRTCSession(const ScopedNodeId & aCameraNode, uint16_t aWebRTCSessionId)
{
    for (auto & entry : mStreamTable)
    {
        if (entry.cameraNode == aCameraNode && !entry.webRTCSessionID.IsNull() && entry.webRTCSessionID.Value() == aWebRTCSessionId)
        {
            return &entry;
        }
    }
    return nullptr;
}

std::vector<AvAnalysis::ActiveAmbientContextSession>::iterator AvAnalysisServerLogic::FindSession(uint16_t aSessionId)
{
    return std::find_if(
        mActiveSessions.begin(), mActiveSessions.end(),
        [aSessionId](const AvAnalysis::ActiveAmbientContextSession & session) { return session.GetSessionId() == aSessionId; });
}

void AvAnalysisServerLogic::SetEventSource(Events::PerceivedContext::Type & aEvent,
                                           const AvAnalysis::ActiveAmbientContextSession & aSession)
{
    // With RemoteContextDetection every PerceivedContext names the session's source stream
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        aEvent.sourceNodeID         = MakeOptional(aSession.GetSourceNodeId());
        aEvent.sourceStartTimestamp = MakeOptional(aSession.GetSourceStartTimestampUs());
    }
}

CHIP_ERROR AvAnalysisServerLogic::AllocateSessionId(uint16_t & aSessionId)
{
    // A session created with an id of the caller's choosing does not move the counter, so ids still
    // in use are skipped rather than assumed free. Scanning the whole id space without finding one
    // means every id is active, so fail rather than loop.
    uint16_t candidatesScanned = 0;
    while (std::any_of(mActiveSessions.begin(), mActiveSessions.end(),
                       [this](const AvAnalysis::ActiveAmbientContextSession & session) {
                           return session.GetSessionId() == mNextAnalysisSessionID;
                       }))
    {
        VerifyOrReturnError(candidatesScanned < UINT16_MAX, CHIP_ERROR_NO_MEMORY);
        mNextAnalysisSessionID++;
        candidatesScanned++;
    }
    aSessionId = mNextAnalysisSessionID++;
    return CHIP_NO_ERROR;
}

CHIP_ERROR AvAnalysisServerLogic::CreateActiveSession(uint16_t & aSessionId, NodeId aSourceNodeId, uint64_t aSourceStartTimestampUs,
                                                      bool aUseSpecificSessionId)
{
    // Every event of a RemoteContextDetection session names the camera the analyzed stream comes
    // from, so it cannot start without one
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        VerifyOrReturnError(aSourceNodeId != kUndefinedNodeId, CHIP_ERROR_INVALID_ARGUMENT);
    }

    if (!aUseSpecificSessionId)
    {
        ReturnErrorOnFailure(AllocateSessionId(aSessionId));
    }

    auto session_it = FindSession(aSessionId);

    if (session_it != mActiveSessions.end())
    {
        session_it->SetSource(aSourceNodeId, aSourceStartTimestampUs);
        return CHIP_NO_ERROR;
    }

    AvAnalysis::ActiveAmbientContextSession newSession;
    newSession.SetSessionId(aSessionId);
    newSession.SetSource(aSourceNodeId, aSourceStartTimestampUs);
    mActiveSessions.push_back(newSession);

    return CHIP_NO_ERROR;
}

CHIP_ERROR AvAnalysisServerLogic::AnalysisSessionStart(uint16_t & aSessionId,
                                                       const DataModel::Nullable<std::vector<uint16_t>> & aZoneList,
                                                       ServerClusterContext * aContext, NodeId aSourceNodeId,
                                                       uint64_t aSourceStartTimestampUs)
{
    VerifyOrReturnError(aContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    // With RemoteContextDetection every event of the session names the camera the analyzed
    // stream comes from, so a session cannot start without one
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        VerifyOrReturnError(aSourceNodeId != kUndefinedNodeId, CHIP_ERROR_INVALID_ARGUMENT);
    }

    // Validate the information received - are the zoneIDs known (if provided)
    if (!aZoneList.IsNull())
    {
        VerifyOrReturnError(mDelegate != nullptr, CHIP_ERROR_INCORRECT_STATE);
        ReturnErrorOnFailure(mDelegate->VerifyZoneIDsAreValid(aZoneList.Value()));
    }

    // Allocated and recorded by CreateActiveSession, the one place a session comes into being
    ReturnErrorOnFailure(
        CreateActiveSession(aSessionId, aSourceNodeId, aSourceStartTimestampUs, /* aUseSpecificSessionId = */ false));

    // Create the Initial Event
    Events::AnalysisSessionStart::Type startEvent;

    startEvent.sessionID = aSessionId;
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        startEvent.sourceNodeID = MakeOptional(aSourceNodeId);
    }

    // The zones could be null, meaning that no zone information is available
    if (aZoneList.IsNull())
    {
        startEvent.triggeredZones = DataModel::NullNullable;
    }
    else
    {
        startEvent.triggeredZones =
            DataModel::MakeNullable(DataModel::List<const uint16_t>(aZoneList.Value().data(), aZoneList.Value().size()));
    }

    VerifyOrReturnError(aContext->interactionContext.eventsGenerator.GenerateEvent(startEvent, mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL, ChipLogError(Zcl, "Unable to generate AnalysisSessionStart event"));

    return CHIP_NO_ERROR;
}

CHIP_ERROR AvAnalysisServerLogic::InitialTriggeringContextDetected(
    uint16_t aSessionId, const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aTriggeringContext,
    ServerClusterContext * aContext)
{
    VerifyOrReturnError(aContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    // Make sure the provided session ID is one we know about
    auto session_it = FindSession(aSessionId);

    // Check if the element was actually found
    if (session_it == mActiveSessions.end())
    {
        return CHIP_ERROR_NOT_FOUND;
    }

    // Are the contexts part of our active set
    if (!IsContextPartOfActiveContextTriggers(aTriggeringContext))
    {
        return CHIP_ERROR_NOT_FOUND;
    }

    session_it->AddTrackedContext(aTriggeringContext);

    // Now create the first Perceived Context Event with the tiggering context
    Events::PerceivedContext::Type perceivedEvent;

    perceivedEvent.sessionID             = aSessionId;
    perceivedEvent.newIdentifiedContexts = chip::MakeOptional(
        DataModel::List<const Structs::TrackedContextStruct::Type>(aTriggeringContext.data(), aTriggeringContext.size()));
    SetEventSource(perceivedEvent, *session_it);

    VerifyOrReturnError(aContext->interactionContext.eventsGenerator.GenerateEvent(perceivedEvent, mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL, ChipLogError(Zcl, "Unable to generate PerceivedContext event"));

    return CHIP_NO_ERROR;
}

CHIP_ERROR
AvAnalysisServerLogic::NewContextDetected(uint16_t aSessionId,
                                          const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aNewContext,
                                          ServerClusterContext * aContext)
{
    VerifyOrReturnError(aContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    // Make sure the provided session ID is one we know about
    auto it = FindSession(aSessionId);

    // Check if the element was actually found
    if (it == mActiveSessions.end())
    {
        return CHIP_ERROR_NOT_FOUND;
    }

    // Are the contexts part of our active set
    if (!IsContextPartOfActiveContextTriggers(aNewContext))
    {
        return CHIP_ERROR_NOT_FOUND;
    }

    // Now create the Perceived Context Event with newly detected context
    Events::PerceivedContext::Type perceivedEvent;

    perceivedEvent.sessionID = aSessionId;
    perceivedEvent.newIdentifiedContexts =
        chip::MakeOptional(DataModel::List<const Structs::TrackedContextStruct::Type>(aNewContext.data(), aNewContext.size()));
    perceivedEvent.currentIdentifiedContexts = chip::MakeOptional(DataModel::List<const Structs::TrackedContextStruct::Type>(
        it->GetTrackedContexts().data(), it->GetTrackedContexts().size()));
    SetEventSource(perceivedEvent, *it);

    VerifyOrReturnError(aContext->interactionContext.eventsGenerator.GenerateEvent(perceivedEvent, mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL, ChipLogError(Zcl, "Unable to generate PerceivedContext event"));

    // Add the new context triggers to our current set for the session
    it->AddTrackedContext(aNewContext);

    return CHIP_NO_ERROR;
}

CHIP_ERROR
AvAnalysisServerLogic::ContextNoLongerDetected(uint16_t aSessionId,
                                               const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aOldContext,
                                               ServerClusterContext * aContext)
{
    VerifyOrReturnError(aContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    // Make sure the provided session ID is one we know about
    auto it = FindSession(aSessionId);

    // Check if the element was actually found
    if (it == mActiveSessions.end())
    {
        return CHIP_ERROR_NOT_FOUND;
    }

    for (const auto & context : aOldContext)
    {
        // Make sure the context actually exists in the session
        auto context_it = std::find_if(it->GetTrackedContexts().begin(), it->GetTrackedContexts().end(),
                                       [context](const Structs::TrackedContextStruct::Type & mContext) {
                                           return SameContext(context.identifiedContext, mContext.identifiedContext);
                                       });

        // Check if the element was actually found
        if (context_it == it->GetTrackedContexts().end())
        {
            return CHIP_ERROR_NOT_FOUND;
        }
    }

    // Remove the old context triggers from our current set for the session
    it->RemoveTrackedContext(aOldContext);

    // Now create the Perceived Context Event with newly removed context
    Events::PerceivedContext::Type perceivedEvent;

    perceivedEvent.sessionID                 = aSessionId;
    perceivedEvent.currentIdentifiedContexts = chip::MakeOptional(DataModel::List<const Structs::TrackedContextStruct::Type>(
        it->GetTrackedContexts().data(), it->GetTrackedContexts().size()));
    perceivedEvent.expiredContexts =
        chip::MakeOptional(DataModel::List<const Structs::TrackedContextStruct::Type>(aOldContext.data(), aOldContext.size()));
    SetEventSource(perceivedEvent, *it);

    VerifyOrReturnError(aContext->interactionContext.eventsGenerator.GenerateEvent(perceivedEvent, mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL, ChipLogError(Zcl, "Unable to generate PerceivedContext event"));

    return CHIP_NO_ERROR;
}

CHIP_ERROR AvAnalysisServerLogic::AnalysisSessionEnd(uint16_t aSessionId, ServerClusterContext * aContext)
{
    VerifyOrReturnError(aContext != nullptr, CHIP_ERROR_INCORRECT_STATE);

    // Make sure the provided session ID is one we know about
    auto it = FindSession(aSessionId);

    // Check if the element was actually found
    if (it == mActiveSessions.end())
    {
        return CHIP_ERROR_NOT_FOUND;
    }

    // Now create the End Session Event
    Events::AnalysisSessionEnd::Type endSessionEvent;
    endSessionEvent.sessionID = aSessionId;
    // The source matches the associated AnalysisSessionStart by construction: it was recorded on
    // the session when it started
    if (HasFeature(Feature::kRemoteContextDetection))
    {
        endSessionEvent.sourceNodeID = MakeOptional(it->GetSourceNodeId());
    }

    VerifyOrReturnError(aContext->interactionContext.eventsGenerator.GenerateEvent(endSessionEvent, mEndpointId).has_value(),
                        CHIP_ERROR_INTERNAL, ChipLogError(Zcl, "Unable to generate EndSession event"));

    // Remove the session from our active contexts
    mActiveSessions.erase(it);

    return CHIP_NO_ERROR;
}

bool AvAnalysisServerLogic::IsContextPartOfActiveContextTriggers(
    const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aContext)
{
    // Are the contexts part of our active set
    for (const auto & contextTrigger : aContext)
    {
        auto trigger_it = std::find_if(mActiveAmbientContextTriggers.begin(), mActiveAmbientContextTriggers.end(),
                                       [&contextTrigger](AmbientContextStorage & acs) {
                                           return SameContext(acs.GetContext(), contextTrigger.identifiedContext);
                                       });

        if (trigger_it == mActiveAmbientContextTriggers.end())
        {
            return false;
        }
    }

    return true;
}

} // namespace Clusters
} // namespace app
} // namespace chip
