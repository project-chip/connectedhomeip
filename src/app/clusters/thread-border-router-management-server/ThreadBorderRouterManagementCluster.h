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

#pragma once

#include <app/CommandHandler.h>
#include <app/FailSafeContext.h>
#include <app/clusters/general-commissioning-server/BreadCrumbTracker.h>
#include <app/clusters/thread-border-router-management-server/ThreadBorderRouterManagementDelegate.h>
#include <app/data-model/Nullable.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <clusters/ThreadBorderRouterManagement/Enums.h>
#include <clusters/ThreadBorderRouterManagement/Ids.h>
#include <lib/support/BitFlags.h>
#include <platform/PlatformManager.h>
#include <platform/ThreadBorderRouterDriver.h>

#include <optional>
#include <variant>

namespace chip::app::Clusters {

/**
 * Thread Border Router Management cluster, implemented on top of a DeviceLayer::ThreadBorderRouterDriver.
 *
 * The cluster keeps a persisted marker while an active dataset set via SetActiveDatasetRequest is not
 * committed. It reverts that dataset (via ClearActiveDataset()) when the fail-safe expires, or at Startup()
 * if the marker is still present, and commits it when commissioning completes.
 *
 * While a SetActiveDatasetRequest is in flight, and while a revert runs, the active dataset reads as
 * absent: ActiveDatasetTimestamp is null and GetActiveDatasetRequest returns an empty dataset. The
 * spec only updates ActiveDatasetTimestamp once the activation succeeded, and requires BUSY for a
 * SetActiveDatasetRequest during the activation.
 *
 * Shutting the cluster down (e.g. unregistering it) while a fail-safe is armed withdraws the cluster
 * from that fail-safe: Shutdown() cancels any operation in flight, and the uncommitted dataset stays
 * marked for revert, which the next Startup() does. A kPermanentRemove instead deletes the marker
 * without reverting, and leaves the dataset to the application.
 */
class ThreadBorderRouterManagementCluster : public DefaultServerCluster, private DeviceLayer::ThreadBorderRouterDriver::Listener
{
public:
    static constexpr size_t kBorderRouterNameMaxLength = DeviceLayer::ThreadBorderRouterDriver::kBorderRouterNameMaxLength;

    struct Context
    {
        FailSafeContext & failSafeContext;
        BreadCrumbTracker & breadcrumbTracker;
        DeviceLayer::PlatformManager & platformManager;
    };

    /**
     * Constructs the cluster. Reads the driver's GetThreadVersion() and SupportsSetPendingDataset()
     * once, for the ThreadVersion attribute and the PANChange feature.
     */
    ThreadBorderRouterManagementCluster(EndpointId endpoint, DeviceLayer::ThreadBorderRouterDriver & driver,
                                        const Context & context);

    /**
     * Configuration for the legacy constructor below.
     *
     * Deprecated: implement DeviceLayer::ThreadBorderRouterDriver and use the constructor that takes it.
     */
    class Config
    {
    public:
        Config(ThreadBorderRouterManagementDelegate & delegate, FailSafeContext & failSafeContext,
               BreadCrumbTracker & breadcrumbTracker, DeviceLayer::PlatformManager & platformManager) :
            mDelegate(delegate),
            mFailSafeContext(failSafeContext), mBreadcrumbTracker(breadcrumbTracker), mPlatformManager(platformManager)
        {}

    private:
        friend class ThreadBorderRouterManagementCluster;
        ThreadBorderRouterManagementDelegate & mDelegate;
        FailSafeContext & mFailSafeContext;
        BreadCrumbTracker & mBreadcrumbTracker;
        DeviceLayer::PlatformManager & mPlatformManager;
    };

    /**
     * Uses a legacy delegate via its driver adapter.
     *
     * Deprecated: implement DeviceLayer::ThreadBorderRouterDriver and use the constructor that takes it.
     */
    ThreadBorderRouterManagementCluster(EndpointId endpoint, const Config & config);

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;
    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;
    CHIP_ERROR GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder) override;

    CHIP_ERROR Startup(ServerClusterContext & context) override;
    void Shutdown(ClusterShutdownType reason) override;

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request, TLV::TLVReader & payload,
                                                               CommandHandler * ctx) override;

    // Platform event handler
    static void OnPlatformEventHandler(const DeviceLayer::ChipDeviceEvent * event, intptr_t arg);

private:
    using DatasetType        = DeviceLayer::ThreadBorderRouterDriver::DatasetType;
    using CompletionCallback = DeviceLayer::ThreadBorderRouterDriver::CompletionCallback;

    struct SetActiveOp
    {
        SetActiveOp(ThreadBorderRouterManagementCluster * cluster, CommandHandler * handler, std::optional<uint64_t> aBreadcrumb,
                    bool aWroteMarker) :
            done(OnSetActiveDone, cluster),
            invoke(handler), breadcrumb(aBreadcrumb), wroteMarker(aWroteMarker)
        {}
        CompletionCallback done;
        CommandHandler::Handle invoke;
        std::optional<uint64_t> breadcrumb;
        bool wroteMarker; // false if the marker was already set by an earlier request
    };

    struct SetPendingOp
    {
        SetPendingOp(ThreadBorderRouterManagementCluster * cluster, CommandHandler * handler) :
            done(OnSetPendingDone, cluster), invoke(handler)
        {}
        CompletionCallback done;
        CommandHandler::Handle invoke;
    };

    // Clears an uncommitted active dataset.
    struct RevertOp
    {
        explicit RevertOp(ThreadBorderRouterManagementCluster * cluster) : done(OnRevertDone, cluster) {}
        CompletionCallback done;
    };

    // Result of the last GetDataset(): kUnknown if it failed, kAbsent if it returned CHIP_ERROR_NOT_FOUND.
    enum class DatasetState : uint8_t
    {
        kUnknown,
        kAbsent,
        kPresent,
    };

    // What the two timestamp attributes read; the active one also depends on HidesActiveDataset(). Code that
    // changes the op or dataset state takes a snapshot first and passes it to ReportChangedTimestamps(),
    // to accurately report changes to either attribute.
    struct TimestampAttributes
    {
        DataModel::Nullable<uint64_t> active;
        DataModel::Nullable<uint64_t> pending;
    };

    // DeviceLayer::ThreadBorderRouterDriver::Listener
    void OnInterfaceEnabledChanged(bool enabled) override;
    void OnBorderRouterNameChanged(CharSpan name) override;
    void OnBorderAgentIdChanged(DeviceLayer::ThreadBorderRouterDriver::BorderAgentId borderAgentId) override;
    void OnDatasetChanged(DatasetType type) override;

    std::optional<DataModel::ActionReturnStatus> HandleGetDataset(const ConcreteCommandPath & path, CommandHandler * ctx,
                                                                  DatasetType type);
    std::optional<DataModel::ActionReturnStatus> HandleSetActiveDataset(ByteSpan datasetTlvs, std::optional<uint64_t> breadcrumb,
                                                                        CommandHandler * ctx);
    std::optional<DataModel::ActionReturnStatus> HandleSetPendingDataset(ByteSpan datasetTlvs, CommandHandler * ctx);

    static void OnSetActiveDone(void * context, CHIP_ERROR error);
    static void OnSetPendingDone(void * context, CHIP_ERROR error);
    static void OnRevertDone(void * context, CHIP_ERROR error);

    void OnFailSafeExpired();
    void OnCommissioningComplete();
    void Revert();

    bool IsReverting() const { return std::holds_alternative<RevertOp>(mOp); }
    bool HidesActiveDataset() const { return IsReverting() || std::holds_alternative<SetActiveOp>(mOp); }
    bool IsBusy() const { return !std::holds_alternative<std::monostate>(mOp) || mActiveDataset == DatasetState::kUnknown; }

    void UpdateDatasetState(DatasetType type);
    void RefreshDataset(DatasetType type);
    void RetryUnreadableActiveDataset();
    DataModel::Nullable<uint64_t> CachedTimestamp(DatasetType type) const;
    TimestampAttributes ReadableTimestamps() const;
    void ReportChangedTimestamps(const TimestampAttributes & before);

    CHIP_ERROR SetUncommittedMarker();
    void ClearUncommittedMarker();

    void Respond(CommandHandler::Handle & invoke, CommandId command, Protocols::InteractionModel::Status status);

    DeviceLayer::ThreadBorderRouterDriver & mDriver;
    FailSafeContext & mFailSafeContext;
    BreadCrumbTracker & mBreadcrumbTracker;
    DeviceLayer::PlatformManager & mPlatformManager;

    // Values pushed by the driver, and the dataset state read after OnDatasetChanged().
    // Small members first to avoid padding.
    const uint16_t mThreadVersion;
    const bool mSupportsSetPendingDataset;
    bool mInterfaceEnabled          = false;
    bool mHasBorderAgentId          = false;
    DatasetState mActiveDataset     = DatasetState::kUnknown;
    DatasetState mPendingDataset    = DatasetState::kUnknown;
    uint8_t mBorderRouterNameLength = 0; // 0 until the driver pushes a name
    char mBorderRouterName[kBorderRouterNameMaxLength];
    uint8_t mBorderAgentId[DeviceLayer::ThreadBorderRouterDriver::kBorderAgentIdLength];
    uint64_t mActiveTimestamp  = 0; // valid if mActiveDataset is kPresent
    uint64_t mPendingTimestamp = 0; // valid if mPendingDataset is kPresent

    // RAM copy of the persisted marker (DefaultStorageKeyAllocator::ThreadBorderRouterManagementUncommittedDataset).
    bool mUncommittedDataset = false;

    // The operation in flight, if any; each alternative owns its completion callback, so replacing it cancels the operation.
    std::variant<std::monostate, SetActiveOp, SetPendingOp, RevertOp> mOp;
};

} // namespace chip::app::Clusters
