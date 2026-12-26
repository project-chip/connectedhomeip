/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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

#pragma once

#include <app/clusters/push-av-stream-transport-server/PushAVStreamTransportLogic.h>
#include <app/clusters/push-av-stream-transport-server/constants.h>
#include <app/clusters/push-av-stream-transport-server/push-av-stream-transport-delegate.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <credentials/FabricTable.h>

namespace chip {
namespace app {
namespace Clusters {

/// Integration of Push AV Stream Transport logic within the matter data model
///
/// Translates between matter calls and Push AV Stream Transport logic
class PushAvStreamTransportServer : public DefaultServerCluster, private FabricTable::Delegate
{
public:
    /**
     * @brief Creates a Push AV Stream Transport server instance
     *
     * Persisted CurrentConnections are loaded in Startup().
     *
     * @param aEndpointId The endpoint on which this cluster exists (must match zap configuration)
     * @param aFeatures   BitFlags indicating which features are supported by this instance
     * @param aFabricTable Fabric table used to tear down connections when a fabric is removed;
     *                     must outlive this instance
     *
     * @note The caller must ensure the delegate lives throughout the instance's lifetime
     */
    PushAvStreamTransportServer(EndpointId aEndpointId, BitFlags<PushAvStreamTransport::Feature> aFeatures,
                                FabricTable & aFabricTable) :
        DefaultServerCluster({ aEndpointId, PushAvStreamTransport::Id }),
        mFabricTable(aFabricTable), mLogic(aEndpointId, aFeatures)
    {
        mLogic.SetCluster(this);
    }

    PushAvStreamTransportServerLogic & GetLogic() { return mLogic; }

    /**
     * Attaches the delegate to this cluster.
     *
     * If the cluster is already started and the delegate changed, PersistentAttributesLoadedCallback() runs
     * immediately because Startup() already loaded persisted state; otherwise Startup() calls it after loading.
     */
    void SetDelegate(PushAvStreamTransportDelegate * delegate)
    {
        const bool delegateChanged = (delegate != mLogic.GetDelegate());
        mLogic.SetDelegate(delegate);
        if (delegate != nullptr)
        {
            delegate->SetPushAvStreamTransportServer(this);
            if (IsStarted() && delegateChanged)
            {
                LogErrorOnFailure(delegate->PersistentAttributesLoadedCallback());
            }
        }
    }

    void SetTLSClientManagementDelegate(TLSClientManagementDelegate * delegate) { mLogic.SetTLSClientManagementDelegate(delegate); }

    void SetTLSCertificateManagementDelegate(TLSCertificateManagementDelegate * delegate)
    {
        mLogic.SetTLSCertificateManagementDelegate(delegate);
    }

    void ReportAttributeChange(AttributeId attributeId) { NotifyAttributeChanged(attributeId); }

    /**
     * @brief API for application layer to notify when transport has started
     *
     * This should be called by the application layer when a transport begins streaming.
     * It will generate the appropriate PushTransportBegin event. If the connection was already removed from
     * CurrentConnections (e.g., on DeallocatePushTransport or ExpiryTime) before a queued start notification runs,
     * cmafSessionNumber must be supplied; PushTransportBegin is then emitted with ContainerType CMAF and that session
     * number. When triggerType is Command, activationReason must be supplied (otherwise Status::ConstraintError is
     * returned); for all other trigger types, activationReason is omitted from the event.
     *
     * @param connectionID The connection ID of the transport that started
     * @param triggerType The type of trigger that started the transport
     * @param activationReason Optional reason for the activation
     * @param cmafSessionNumber For CMAF transports, the CMAF session number of the recording that started. If absent,
     *                          the delegate's GetCMAFSessionNumber() is used, which is only correct if the delegate's
     *                          current session cannot change before the event is generated.
     * @return Status::Success if event was generated successfully, failure otherwise
     */
    Protocols::InteractionModel::Status
    NotifyTransportStarted(uint16_t connectionID, PushAvStreamTransport::TransportTriggerTypeEnum triggerType,
                           Optional<PushAvStreamTransport::TriggerActivationReasonEnum> activationReason =
                               Optional<PushAvStreamTransport::TriggerActivationReasonEnum>(),
                           Optional<uint64_t> cmafSessionNumber = Optional<uint64_t>())
    {
        return mLogic.NotifyTransportStarted(connectionID, triggerType, activationReason, cmafSessionNumber);
    }

    /**
     * @brief API for application layer to notify when transport has stopped
     *
     * This should be called by the application layer when a transport stops streaming.
     * It will generate the appropriate PushTransportEnd event. If the connection was already removed from
     * CurrentConnections (e.g., on DeallocatePushTransport or ExpiryTime) before a queued stop notification runs,
     * cmafSessionNumber must be supplied so PushTransportEnd can still be emitted for the ended recording.
     *
     * @param connectionID The connection ID of the transport that stopped
     * @param triggerType The type of trigger that started the transport
     * @param cmafSessionNumber For CMAF transports, the CMAF session number of the recording that ended. If absent, the
     *                          delegate's GetCMAFSessionNumber() is used, which reports the wrong session if the delegate
     *                          has already started the next one.
     * @return Status::Success if event was generated successfully, failure otherwise
     */
    Protocols::InteractionModel::Status NotifyTransportStopped(uint16_t connectionID,
                                                               PushAvStreamTransport::TransportTriggerTypeEnum triggerType,
                                                               Optional<uint64_t> cmafSessionNumber = Optional<uint64_t>())
    {
        return mLogic.NotifyTransportStopped(connectionID, triggerType, cmafSessionNumber);
    }

    /**
     * Loads persisted CurrentConnections, drops entries for removed fabrics, reconciles TLS endpoint
     * reference counts (if the TLS client delegate is set), and notifies the delegate (if set).
     *
     * Callers attaching delegates before Startup() must start TLSClientManagement (and any cluster
     * queried by PersistentAttributesLoadedCallback(), such as CameraAVStreamManagement) first.
     */
    CHIP_ERROR Startup(ServerClusterContext & context) override
    {
        ReturnErrorOnFailure(DefaultServerCluster::Startup(context));
        CHIP_ERROR err = mFabricTable.AddFabricDelegate(this);
        if (err != CHIP_NO_ERROR)
        {
            DefaultServerCluster::Shutdown(ClusterShutdownType::kClusterShutdown);
            return err;
        }

        err = mLogic.Init(context.attributeStorage, mFabricTable);
        if (err != CHIP_NO_ERROR)
        {
            mLogic.Shutdown();
            mFabricTable.RemoveFabricDelegate(this);
            DefaultServerCluster::Shutdown(ClusterShutdownType::kClusterShutdown);
            return err;
        }
        return CHIP_NO_ERROR;
    }

    void Shutdown(ClusterShutdownType shutdownType) override
    {
        mFabricTable.RemoveFabricDelegate(this);
        DefaultServerCluster::Shutdown(shutdownType);
        mLogic.Shutdown();
    }

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;
    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;
    CHIP_ERROR GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               chip::TLV::TLVReader & input_arguments,
                                                               CommandHandler * handler) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

private:
    // FabricTable::Delegate: tear down a removed fabric's connections (fabric-scoped data).
    void OnFabricRemoved(const FabricTable & fabricTable, FabricIndex fabricIndex) override;

    FabricTable & mFabricTable;
    PushAvStreamTransportServerLogic mLogic;

    // Helpers to read list items
    CHIP_ERROR ReadAndEncodeCurrentConnections(const AttributeValueEncoder::ListEncodeHelper & encoder, FabricIndex fabricIndex);
    CHIP_ERROR ReadAndEncodeSupportedFormats(const AttributeValueEncoder::ListEncodeHelper & encoder);
};

} // namespace Clusters
} // namespace app
} // namespace chip
