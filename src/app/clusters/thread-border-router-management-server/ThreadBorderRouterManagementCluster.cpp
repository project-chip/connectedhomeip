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

#include <app/clusters/thread-border-router-management-server/ThreadBorderRouterManagementCluster.h>

#include <app/CommandHandler.h>
#include <app/server-cluster/AttributeListBuilder.h>
#include <clusters/ThreadBorderRouterManagement/Attributes.h>
#include <clusters/ThreadBorderRouterManagement/Commands.h>
#include <clusters/ThreadBorderRouterManagement/Metadata.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <lib/support/logging/CHIPLogging.h>

#include <cstring>

namespace chip::app::Clusters {

using namespace ThreadBorderRouterManagement;
using Protocols::InteractionModel::Status;

namespace {

Status StatusForDriverError(CHIP_ERROR error)
{
    if (error == CHIP_NO_ERROR)
    {
        return Status::Success;
    }
    if (error == CHIP_ERROR_INVALID_ARGUMENT)
    {
        return Status::InvalidCommand;
    }
    if (error == CHIP_ERROR_INCORRECT_STATE)
    {
        return Status::InvalidInState;
    }
    if (error == CHIP_ERROR_BUSY)
    {
        return Status::Busy;
    }
    return Status::Failure;
}

// By the driver contract, these errors mean that the driver did not change anything.
bool IsRejection(CHIP_ERROR error)
{
    return error == CHIP_ERROR_INVALID_ARGUMENT || error == CHIP_ERROR_INCORRECT_STATE || error == CHIP_ERROR_BUSY;
}

} // namespace

DataModel::ActionReturnStatus ThreadBorderRouterManagementCluster::ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                                                 AttributeValueEncoder & encoder)
{
    switch (request.path.mAttributeId)
    {
    case Globals::Attributes::ClusterRevision::Id:
        return encoder.Encode(ThreadBorderRouterManagement::kRevision);
    case Globals::Attributes::FeatureMap::Id:
        return encoder.Encode(BitFlags<Feature>().Set(Feature::kPANChange, mSupportsSetPendingDataset));
    case ThreadBorderRouterManagement::Attributes::BorderRouterName::Id: {
        VerifyOrReturnError(mBorderRouterNameLength > 0, Status::Failure);
        return encoder.Encode(CharSpan(mBorderRouterName, mBorderRouterNameLength));
    }
    case ThreadBorderRouterManagement::Attributes::BorderAgentID::Id: {
        VerifyOrReturnError(mHasBorderAgentId, Status::Failure);
        return encoder.Encode(ByteSpan(mBorderAgentId));
    }
    case ThreadBorderRouterManagement::Attributes::ThreadVersion::Id:
        return encoder.Encode(mThreadVersion);
    case ThreadBorderRouterManagement::Attributes::InterfaceEnabled::Id:
        return encoder.Encode(mInterfaceEnabled);
    case ThreadBorderRouterManagement::Attributes::ActiveDatasetTimestamp::Id: {
        return encoder.Encode(ReadableTimestamps().active);
    }
    case ThreadBorderRouterManagement::Attributes::PendingDatasetTimestamp::Id: {
        return encoder.Encode(ReadableTimestamps().pending);
    }
    default:
        return Protocols::InteractionModel::Status::UnsupportedAttribute;
    }
}

CHIP_ERROR ThreadBorderRouterManagementCluster::Attributes(const ConcreteClusterPath & path,
                                                           ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder)
{
    AttributeListBuilder listBuilder(builder);
    return listBuilder.Append(Span(ThreadBorderRouterManagement::Attributes::kMandatoryMetadata), {});
}

CHIP_ERROR ThreadBorderRouterManagementCluster::AcceptedCommands(const ConcreteClusterPath & path,
                                                                 ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder)
{
    ReturnErrorOnFailure(builder.EnsureAppendCapacity(4));
    ReturnErrorOnFailure(builder.Append(ThreadBorderRouterManagement::Commands::GetActiveDatasetRequest::kMetadataEntry));
    ReturnErrorOnFailure(builder.Append(ThreadBorderRouterManagement::Commands::GetPendingDatasetRequest::kMetadataEntry));
    ReturnErrorOnFailure(builder.Append(ThreadBorderRouterManagement::Commands::SetActiveDatasetRequest::kMetadataEntry));

    if (mSupportsSetPendingDataset)
    {
        ReturnErrorOnFailure(builder.Append(ThreadBorderRouterManagement::Commands::SetPendingDatasetRequest::kMetadataEntry));
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR ThreadBorderRouterManagementCluster::GeneratedCommands(const ConcreteClusterPath & path,
                                                                  ReadOnlyBufferBuilder<CommandId> & builder)
{
    ReturnErrorOnFailure(builder.EnsureAppendCapacity(1));
    ReturnErrorOnFailure(builder.Append(ThreadBorderRouterManagement::Commands::DatasetResponse::Id));
    return CHIP_NO_ERROR;
}

ThreadBorderRouterManagementCluster::ThreadBorderRouterManagementCluster(EndpointId endpoint,
                                                                         DeviceLayer::ThreadBorderRouterDriver & driver,
                                                                         const Context & context) :
    DefaultServerCluster({ endpoint, ThreadBorderRouterManagement::Id }),
    mDriver(driver), mFailSafeContext(context.failSafeContext), mBreadcrumbTracker(context.breadcrumbTracker),
    mPlatformManager(context.platformManager), mThreadVersion(driver.GetThreadVersion()),
    mSupportsSetPendingDataset(driver.SupportsSetPendingDataset())
{}

ThreadBorderRouterManagementCluster::ThreadBorderRouterManagementCluster(EndpointId endpoint, const Config & config) :
    ThreadBorderRouterManagementCluster(endpoint, config.mDelegate.AsDriver(config.mPlatformManager),
                                        Context{ config.mFailSafeContext, config.mBreadcrumbTracker, config.mPlatformManager })
{}

CHIP_ERROR ThreadBorderRouterManagementCluster::Startup(ServerClusterContext & context)
{
    mDriver.OnStartup(*this);
    ReturnErrorOnFailure(app::DefaultServerCluster::Startup(context));
    ReturnErrorOnFailure(mPlatformManager.AddEventHandler(OnPlatformEventHandler, reinterpret_cast<intptr_t>(this)));

    UpdateDatasetState(DatasetType::kActive);
    UpdateDatasetState(DatasetType::kPending);

    mUncommittedDataset = context.storage.SyncDoesKeyExist(
        DefaultStorageKeyAllocator::ThreadBorderRouterManagementUncommittedDataset(mPath.mEndpointId).KeyName());
    if (mUncommittedDataset)
    {
        if (mFailSafeContext.IsFailSafeArmed())
        {
            ChipLogError(Zcl, "TBRM: Reverting an uncommitted active dataset from before startup while a fail-safe is armed");
        }
        Revert();
    }
    return CHIP_NO_ERROR;
}

void ThreadBorderRouterManagementCluster::Shutdown(ClusterShutdownType reason)
{
    mOp.emplace<std::monostate>();
    mPlatformManager.RemoveEventHandler(OnPlatformEventHandler, reinterpret_cast<intptr_t>(this));
    if (reason == ClusterShutdownType::kPermanentRemove && mContext != nullptr)
    {
        ClearUncommittedMarker();
    }
    app::DefaultServerCluster::Shutdown(reason);
    mDriver.OnShutdown(*this);
}

std::optional<DataModel::ActionReturnStatus>
ThreadBorderRouterManagementCluster::InvokeCommand(const DataModel::InvokeRequest & request, TLV::TLVReader & payload,
                                                   CommandHandler * ctx)
{
    if (ctx->GetSubjectDescriptor().authMode != Access::AuthMode::kCase)
    {
        return std::make_optional(DataModel::ActionReturnStatus(Protocols::InteractionModel::Status::UnsupportedAccess));
    }

    switch (request.path.mCommandId)
    {
    case ThreadBorderRouterManagement::Commands::GetActiveDatasetRequest::Id: {
        ThreadBorderRouterManagement::Commands::GetActiveDatasetRequest::DecodableType req;
        ReturnErrorOnFailure(DataModel::Decode(payload, req));
        return HandleGetDataset(request.path, ctx, DatasetType::kActive);
    }
    case ThreadBorderRouterManagement::Commands::GetPendingDatasetRequest::Id: {
        ThreadBorderRouterManagement::Commands::GetPendingDatasetRequest::DecodableType req;
        ReturnErrorOnFailure(DataModel::Decode(payload, req));
        return HandleGetDataset(request.path, ctx, DatasetType::kPending);
    }
    case ThreadBorderRouterManagement::Commands::SetActiveDatasetRequest::Id: {
        ThreadBorderRouterManagement::Commands::SetActiveDatasetRequest::DecodableType req;
        ReturnErrorOnFailure(DataModel::Decode(payload, req));
        return HandleSetActiveDataset(req.activeDataset, req.breadcrumb.std_optional(), ctx);
    }
    case ThreadBorderRouterManagement::Commands::SetPendingDatasetRequest::Id: {
        ThreadBorderRouterManagement::Commands::SetPendingDatasetRequest::DecodableType req;
        ReturnErrorOnFailure(DataModel::Decode(payload, req));
        return HandleSetPendingDataset(req.pendingDataset, ctx);
    }
    default:
        return Protocols::InteractionModel::Status::UnsupportedCommand;
    }
}

std::optional<DataModel::ActionReturnStatus>
ThreadBorderRouterManagementCluster::HandleGetDataset(const ConcreteCommandPath & path, CommandHandler * ctx, DatasetType type)
{
    Thread::OperationalDataset dataset;
    if (type != DatasetType::kActive || !HidesActiveDataset())
    {
        CHIP_ERROR err = mDriver.GetDataset(dataset, type);
        if (err == CHIP_ERROR_NOT_FOUND)
        {
            dataset.Clear();
        }
        else if (err != CHIP_NO_ERROR)
        {
            ChipLogFailure(err, Zcl, "TBRM: Failed to read dataset");
            return Status::Failure;
        }
    }

    Commands::DatasetResponse::Type response;
    response.dataset = dataset.AsByteSpan();
    ctx->AddResponse(path, response);
    return std::nullopt;
}

std::optional<DataModel::ActionReturnStatus>
ThreadBorderRouterManagementCluster::HandleSetActiveDataset(ByteSpan datasetTlvs, std::optional<uint64_t> breadcrumb,
                                                            CommandHandler * ctx)
{
    VerifyOrReturnValue(mFailSafeContext.IsFailSafeArmed(ctx->GetAccessingFabricIndex()), Status::FailsafeRequired);
    Thread::OperationalDatasetView dataset;
    VerifyOrReturnValue(dataset.Init(datasetTlvs) == CHIP_NO_ERROR && dataset.IsComplete(), Status::InvalidCommand);
    RetryUnreadableActiveDataset();
    VerifyOrReturnValue(ReadableTimestamps().active.IsNull(), Status::InvalidInState);
    VerifyOrReturnValue(!IsBusy(), Status::Busy);

    // The marker goes first: a reboot between storing the dataset and writing the marker would leave nothing to revert it.
    const bool markerWasSet = mUncommittedDataset;
    CHIP_ERROR err          = SetUncommittedMarker();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogFailure(err, Zcl, "TBRM: Failed to store uncommitted dataset marker");
        return Status::Failure;
    }

    auto & op = mOp.emplace<SetActiveOp>(this, ctx, breadcrumb, !markerWasSet); // Note: destroyed by a synchronous completion
    ctx->FlushAcksRightAwayOnSlowCommand();
    err = mDriver.SetActiveDataset(dataset, op.done);
    if (err != CHIP_NO_ERROR)
    {
        OnSetActiveDone(this, err);
    }
    return std::nullopt;
}

std::optional<DataModel::ActionReturnStatus> ThreadBorderRouterManagementCluster::HandleSetPendingDataset(ByteSpan datasetTlvs,
                                                                                                          CommandHandler * ctx)
{
    Thread::OperationalDatasetView dataset;
    uint64_t timestamp;
    uint32_t delayTimer;
    VerifyOrReturnValue(dataset.Init(datasetTlvs) == CHIP_NO_ERROR && dataset.IsComplete() &&
                            dataset.GetPendingTimestamp(timestamp) == CHIP_NO_ERROR &&
                            dataset.GetDelayTimer(delayTimer) == CHIP_NO_ERROR,
                        Status::InvalidCommand);
    RetryUnreadableActiveDataset();
    VerifyOrReturnValue(!IsBusy(), Status::Busy);
    VerifyOrReturnValue(!ReadableTimestamps().active.IsNull(), Status::InvalidInState);

    auto & op = mOp.emplace<SetPendingOp>(this, ctx); // Note: destroyed by a synchronous completion
    ctx->FlushAcksRightAwayOnSlowCommand();
    CHIP_ERROR err = mDriver.SetPendingDataset(dataset, op.done);
    if (err != CHIP_NO_ERROR)
    {
        OnSetPendingDone(this, err);
    }
    return std::nullopt;
}

void ThreadBorderRouterManagementCluster::OnSetActiveDone(void * context, CHIP_ERROR error)
{
    auto * self = static_cast<ThreadBorderRouterManagementCluster *>(context);
    auto * op   = std::get_if<SetActiveOp>(&self->mOp);
    VerifyOrDie(op != nullptr);
    CommandHandler::Handle invoke      = std::move(op->invoke);
    std::optional<uint64_t> breadcrumb = op->breadcrumb;
    const bool wroteMarker             = op->wroteMarker;
    TimestampAttributes before         = self->ReadableTimestamps(); // before clearing mOp
    self->mOp.emplace<std::monostate>();

    ChipLogFailure(error, Zcl, "TBRM: Failed to set active dataset");
    if (error == CHIP_NO_ERROR)
    {
        self->UpdateDatasetState(DatasetType::kActive);
        if (breadcrumb.has_value())
        {
            self->mBreadcrumbTracker.SetBreadCrumb(*breadcrumb);
        }
    }
    else if (IsRejection(error))
    {
        // Only clear a marker we wrote: a marker from an earlier failed request still has to revert.
        if (wroteMarker)
        {
            self->ClearUncommittedMarker();
        }
        // The rejection may be due to a change the driver has not pushed yet, e.g. INCORRECT_STATE.
        self->UpdateDatasetState(DatasetType::kActive);
    }
    else
    {
        // The marker stays, because the dataset may be partly applied.
    }
    self->ReportChangedTimestamps(before);
    self->Respond(invoke, Commands::SetActiveDatasetRequest::Id, StatusForDriverError(error));
}

void ThreadBorderRouterManagementCluster::OnSetPendingDone(void * context, CHIP_ERROR error)
{
    auto * self = static_cast<ThreadBorderRouterManagementCluster *>(context);
    auto * op   = std::get_if<SetPendingOp>(&self->mOp);
    VerifyOrDie(op != nullptr);
    CommandHandler::Handle invoke = std::move(op->invoke);
    self->mOp.emplace<std::monostate>();

    ChipLogFailure(error, Zcl, "TBRM: Failed to set pending dataset");
    self->Respond(invoke, Commands::SetPendingDatasetRequest::Id, StatusForDriverError(error));
}

void ThreadBorderRouterManagementCluster::Revert()
{
    TimestampAttributes before = ReadableTimestamps();
    auto & op                  = mOp.emplace<RevertOp>(this); // Note: destroyed by a synchronous completion
    ReportChangedTimestamps(before);
    CHIP_ERROR err = mDriver.ClearActiveDataset(op.done);
    if (err != CHIP_NO_ERROR)
    {
        OnRevertDone(this, err);
    }
}

void ThreadBorderRouterManagementCluster::OnRevertDone(void * context, CHIP_ERROR error)
{
    auto * self = static_cast<ThreadBorderRouterManagementCluster *>(context);
    // Not retried: a failed clear leaves the dataset in place like a committed one.
    ChipLogFailure(error, Zcl, "TBRM: Failed to clear uncommitted active dataset");

    TimestampAttributes before = self->ReadableTimestamps();
    self->mOp.emplace<std::monostate>();
    self->ClearUncommittedMarker();
    self->UpdateDatasetState(DatasetType::kActive);
    self->UpdateDatasetState(DatasetType::kPending);
    self->ReportChangedTimestamps(before);
}

void ThreadBorderRouterManagementCluster::OnPlatformEventHandler(const DeviceLayer::ChipDeviceEvent * event, intptr_t arg)
{
    auto * cluster = reinterpret_cast<ThreadBorderRouterManagementCluster *>(arg);
    if (event->Type == DeviceLayer::DeviceEventType::kFailSafeTimerExpired)
    {
        cluster->OnFailSafeExpired();
    }
    else if (event->Type == DeviceLayer::DeviceEventType::kCommissioningComplete)
    {
        cluster->OnCommissioningComplete();
    }
}

void ThreadBorderRouterManagementCluster::OnFailSafeExpired()
{
    // Every fail-safe expiry is reported, also for fail-safes that never touched this cluster.
    VerifyOrReturn(mUncommittedDataset && !IsReverting());

    CommandHandler::Handle invoke;
    CommandId command = 0;
    Status status     = Status::Failure;
    if (auto * setActive = std::get_if<SetActiveOp>(&mOp))
    {
        invoke  = std::move(setActive->invoke);
        command = Commands::SetActiveDatasetRequest::Id;
        status  = Status::Timeout;
    }
    else if (auto * setPending = std::get_if<SetPendingOp>(&mOp))
    {
        invoke  = std::move(setPending->invoke);
        command = Commands::SetPendingDatasetRequest::Id;
    }
    // Don't clear mOp first, so that Revert()'s before snapshot sees the dataset as hidden during a
    // SetActiveDatasetRequest and reports no ActiveDatasetTimestamp change.
    Revert();
    Respond(invoke, command, status);
}

void ThreadBorderRouterManagementCluster::OnCommissioningComplete()
{
    // Commit an active dataset set via SetActiveDatasetRequest. While reverting, the marker belongs to an
    // earlier fail-safe that has expired, and the revert is removing that dataset, so don't commit it.
    VerifyOrReturn(mUncommittedDataset && !IsReverting());
    ClearUncommittedMarker();
    LogErrorOnFailure(mDriver.CommitActiveDataset());
}

void ThreadBorderRouterManagementCluster::OnInterfaceEnabledChanged(bool enabled)
{
    VerifyOrReturn(enabled != mInterfaceEnabled);
    mInterfaceEnabled = enabled;
    NotifyAttributeChanged(Attributes::InterfaceEnabled::Id);
}

void ThreadBorderRouterManagementCluster::OnBorderRouterNameChanged(CharSpan name)
{
    if (name.empty() || name.size() > kBorderRouterNameMaxLength)
    {
        ChipLogError(Zcl, "TBRM: Ignoring Border Router name of invalid length %u", static_cast<unsigned>(name.size()));
        return;
    }
    VerifyOrReturn(!name.data_equal(CharSpan(mBorderRouterName, mBorderRouterNameLength)));
    memcpy(mBorderRouterName, name.data(), name.size());
    mBorderRouterNameLength = static_cast<uint8_t>(name.size());
    NotifyAttributeChanged(Attributes::BorderRouterName::Id);
}

void ThreadBorderRouterManagementCluster::OnBorderAgentIdChanged(DeviceLayer::ThreadBorderRouterDriver::BorderAgentId borderAgentId)
{
    VerifyOrReturn(!mHasBorderAgentId || memcmp(mBorderAgentId, borderAgentId.data(), sizeof(mBorderAgentId)) != 0);
    memcpy(mBorderAgentId, borderAgentId.data(), sizeof(mBorderAgentId));
    mHasBorderAgentId = true;
    NotifyAttributeChanged(Attributes::BorderAgentID::Id);
}

void ThreadBorderRouterManagementCluster::OnDatasetChanged(DatasetType type)
{
    RefreshDataset(type);
}

void ThreadBorderRouterManagementCluster::UpdateDatasetState(DatasetType type)
{
    const bool active    = (type == DatasetType::kActive);
    DatasetState & state = active ? mActiveDataset : mPendingDataset;
    uint64_t & timestamp = active ? mActiveTimestamp : mPendingTimestamp;
    Thread::OperationalDataset dataset;
    CHIP_ERROR err = mDriver.GetDataset(dataset, type);
    if (err == CHIP_ERROR_NOT_FOUND)
    {
        state = DatasetState::kAbsent;
    }
    else if (err != CHIP_NO_ERROR)
    {
        state = DatasetState::kUnknown;
    }
    else
    {
        state = DatasetState::kPresent;
        if ((active ? dataset.GetActiveTimestamp(timestamp) : dataset.GetPendingTimestamp(timestamp)) != CHIP_NO_ERROR)
        {
            timestamp = 0; // e.g. a partially complete active dataset from NetworkCommissioning or a CLI
        }
    }
}

DataModel::Nullable<uint64_t> ThreadBorderRouterManagementCluster::CachedTimestamp(DatasetType type) const
{
    const bool active = (type == DatasetType::kActive);
    VerifyOrReturnValue((active ? mActiveDataset : mPendingDataset) == DatasetState::kPresent, DataModel::NullNullable);
    return DataModel::MakeNullable(active ? mActiveTimestamp : mPendingTimestamp);
}

void ThreadBorderRouterManagementCluster::RefreshDataset(DatasetType type)
{
    TimestampAttributes before = ReadableTimestamps();
    UpdateDatasetState(type);
    ReportChangedTimestamps(before);
}

void ThreadBorderRouterManagementCluster::RetryUnreadableActiveDataset()
{
    // If the active dataset state is unknown and the driver fails to call OnDatasetChanged(),
    // the cluster could stay busy forever. Work around this by trying again from Set*Dataset().
    if (mActiveDataset == DatasetState::kUnknown)
    {
        RefreshDataset(DatasetType::kActive);
    }
}

ThreadBorderRouterManagementCluster::TimestampAttributes ThreadBorderRouterManagementCluster::ReadableTimestamps() const
{
    TimestampAttributes timestamps;
    if (!HidesActiveDataset())
    {
        timestamps.active = CachedTimestamp(DatasetType::kActive);
    }
    timestamps.pending = CachedTimestamp(DatasetType::kPending);
    return timestamps;
}

void ThreadBorderRouterManagementCluster::ReportChangedTimestamps(const TimestampAttributes & before)
{
    TimestampAttributes after = ReadableTimestamps();
    if (after.active != before.active)
    {
        NotifyAttributeChanged(Attributes::ActiveDatasetTimestamp::Id);
    }
    if (after.pending != before.pending)
    {
        NotifyAttributeChanged(Attributes::PendingDatasetTimestamp::Id);
    }
}

CHIP_ERROR ThreadBorderRouterManagementCluster::SetUncommittedMarker()
{
    VerifyOrReturnError(mContext != nullptr, CHIP_ERROR_INCORRECT_STATE);
    const uint8_t value = 1;
    ReturnErrorOnFailure(mContext->storage.SyncSetKeyValue(
        DefaultStorageKeyAllocator::ThreadBorderRouterManagementUncommittedDataset(mPath.mEndpointId).KeyName(), &value,
        sizeof(value)));
    mUncommittedDataset = true;
    return CHIP_NO_ERROR;
}

void ThreadBorderRouterManagementCluster::ClearUncommittedMarker()
{
    mUncommittedDataset = false;
    VerifyOrReturn(mContext != nullptr);
    CHIP_ERROR err = mContext->storage.SyncDeleteKeyValue(
        DefaultStorageKeyAllocator::ThreadBorderRouterManagementUncommittedDataset(mPath.mEndpointId).KeyName());
    if (err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        ChipLogFailure(err, Zcl, "TBRM: Failed to delete uncommitted dataset marker");
    }
}

void ThreadBorderRouterManagementCluster::Respond(CommandHandler::Handle & invoke, CommandId command, Status status)
{
    CommandHandler * handler = invoke.Get();
    VerifyOrReturn(handler != nullptr);
    handler->AddStatus(ConcreteCommandPath(mPath.mEndpointId, mPath.mClusterId, command), status);
}

} // namespace chip::app::Clusters
