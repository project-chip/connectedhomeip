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

#include <app/clusters/av-analysis-server/AvAnalysisLogic.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <lib/core/ScopedNodeId.h>
#include <protocols/interaction_model/StatusCode.h>
#include <string>
#include <vector>

namespace chip {
namespace app {
namespace Clusters {

class AvAnalysisCluster;

/** @brief
 *  Defines interfaces for implementing application-specific logic for various aspects of the AvAnalysis
 * Cluster.
 */
class AvAnalysisDelegate
{
public:
    AvAnalysisDelegate()          = default;
    virtual ~AvAnalysisDelegate() = default;

    /**
     * Allows the delegate to perform any specific functions such as timer cancellation on a shutdown, this is invoked prior to
     * the destructor, it shall not be invoked as part of the destructor.
     */
    virtual void ShutdownApp() = 0;

    /**
     * Delegate command helpers
     */

    /**
     * @param  aZoneIDs  the set of ZoneIDs to be validated against what is defined in the Zone Management Cluster instance
     */
    virtual CHIP_ERROR VerifyZoneIDsAreValid(const std::vector<uint16_t> & aZoneIDs) = 0;

    /**
     * Allows the delegate to determine whether or not resources exist to add additional context triggers.
     */
    virtual bool CanAddContextTriggers() = 0;

    /**
     * Informs the delegate that the set of active Context Triggers has been updated.  The delegate is required to request
     * the updated set from its server instance, it is not provided in this method.
     */
    virtual void ActiveAmbientContextTriggersUpdated() = 0;

    /**
     *  @brief Callback into the delegate once persistent attributes managed by
     *  the Cluster have been loaded from Storage.
     */
    virtual CHIP_ERROR PersistentAttributesLoadedCallback() = 0;

private:
    friend class AvAnalysisCluster;

    AvAnalysisCluster * mServer = nullptr;

    // Sets the Server pointer
    void SetServer(AvAnalysisCluster * aServer) { mServer = aServer; }

protected:
    AvAnalysisCluster * GetServer() const { return mServer; }
};

class AvAnalysisCluster : public DefaultServerCluster, private FabricTable::Delegate
{
public:
    /**
     * Creates a server instance. The Init() function needs to be called for this instance to be registered and
     * called by the interaction model at the appropriate times.
     * @param aEndpointId               The endpoint on which this cluster exists. This must match the zap configuration.
     * @param aFeatures                 The bitflags value that identifies which features are supported by this instance.
     * @param aFabricTable              Used to remove the analysis streams of a removed fabric. Must outlive this instance.
     * @param aSupportedAmbientContexts The set of Ambient Contexts that this server is capable of detecting
     * @param aMaxZones                 The maximum number of zones present on the server. Shall be Null if PerZoneSensitivity is
     * not set.
     * @param aMaxAnalysisStreamCount   The fixed value of the MaxAnalysisStreamCount attribute. Shall be non-zero if
     * RemoteContextDetection is set, and 0 otherwise.
     *
     * Note: the caller must ensure that the delegate lives throughout the instance's lifetime.
     */
    AvAnalysisCluster(EndpointId aEndpointId, BitFlags<AvAnalysis::Feature> aFeatures, FabricTable & aFabricTable,
                      const std::vector<Descriptor::Structs::SemanticTagStruct::Type> & aSupportedAmbientContexts,
                      DataModel::Nullable<uint8_t> aMaxZones, uint8_t aMaxAnalysisStreamCount = 0) :
        DefaultServerCluster({ aEndpointId, AvAnalysis::Id }), mFabricTable(aFabricTable),
        mLogic(aEndpointId, aFeatures, aSupportedAmbientContexts, aMaxZones, aMaxAnalysisStreamCount)
    {}

    ~AvAnalysisCluster() override { mFabricTable.RemoveFabricDelegate(this); }

    AvAnalysisServerLogic & GetLogic() { return mLogic; }

    void MarkAttributeDirty(AttributeId attributeId) { NotifyAttributeChanged(attributeId); }

    /**
     * Sets the app delegate on the cluster logic; and ensures that the delegate itself has a link to the server
     * The app must set the delegate prior to registering the cluster instance.
     */
    void SetDelegate(AvAnalysisDelegate * delegate)
    {
        mLogic.SetDelegate(delegate);
        if (delegate != nullptr)
        {
            delegate->SetServer(this);
        }
    }

    void SetCameraClient(AvAnalysisCameraClient * aCameraClient) { mLogic.SetCameraClient(aCameraClient); }

    void SetWebRTCClient(AvAnalysisWebRTCClient * aWebRTCClient) { mLogic.SetWebRTCClient(aWebRTCClient); }

    CHIP_ERROR Init() { return mLogic.Init(); }

    CHIP_ERROR Startup(ServerClusterContext & context) override;

    // Handle any dynamic cleanup required prior to the destructor being called on an app shutdown.  To be invoked by
    // an app as part of its own shutdown sequence and prior to the destruction of the app/delegate.
    void Shutdown(ClusterShutdownType shutdownType) override
    {
        mFabricTable.RemoveFabricDelegate(this);
        DefaultServerCluster::Shutdown(shutdownType);
        mLogic.Shutdown();
    }

    DataModel::ActionReturnStatus ReadAttribute(const DataModel::ReadAttributeRequest & request,
                                                AttributeValueEncoder & encoder) override;

    DataModel::ActionReturnStatus WriteAttribute(const DataModel::WriteAttributeRequest & request,
                                                 AttributeValueDecoder & decoder) override;

    std::optional<DataModel::ActionReturnStatus> InvokeCommand(const DataModel::InvokeRequest & request,
                                                               chip::TLV::TLVReader & input_arguments,
                                                               CommandHandler * handler) override;

    CHIP_ERROR AcceptedCommands(const ConcreteClusterPath & path,
                                ReadOnlyBufferBuilder<DataModel::AcceptedCommandEntry> & builder) override;

    CHIP_ERROR GeneratedCommands(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<CommandId> & builder) override;

    CHIP_ERROR Attributes(const ConcreteClusterPath & path, ReadOnlyBufferBuilder<DataModel::AttributeEntry> & builder) override;

    // Delegate interaction with server stored attributes
    /**
     * Invoked by the delegate when it needs to ensure that an application detected context has been enabled at the server
     *
     * @param aContext the context that has been detected, rendered as a Semantic Tag
     * @param aZoneIds the zoneIds (one or more) in which context was detected, this can be null or absent.
     *
     * @return bool    true indicates that the context is active, note that a context with Null zones matches all triggering zones
     */
    bool IsTriggeringContextActive(const Globals::Structs::SemanticTagStruct::Type aContext,
                                   Optional<DataModel::Nullable<std::vector<uint16_t>>> aZoneIds);

    // Context detection and event generation
    /**
     * Records an active session without generating an AnalysisSessionStart event, for a delegate reporting
     * contexts of a session it started itself. Source arguments as for AnalysisSessionStart.
     */
    CHIP_ERROR CreateActiveSession(uint16_t & aSessionId, NodeId aSourceNodeId = kUndefinedNodeId,
                                   uint64_t aSourceStartTimestampUs = 0, bool aUseSpecificSessionId = false);

    /**
     * Invoked by the delegate when a new analysis session is initiated based on its own detection metrics. The server will
     * provide the session ID to be used over the lifetime of the session.  The server will generate the AnalysisSessionStart event.
     *
     * @param aSessionId the server will manage all session Ids
     * @param aZoneList  the list of Zones that are relevant for the session, Null is used when this information is not available,
     * or all zones
     * @param aSourceNodeId           With RemoteContextDetection: the camera node the analyzed stream comes from;
     * every event of the session reports it. Not used with LocalContextDetection.
     * @param aSourceStartTimestampUs With RemoteContextDetection: the start timestamp (epoch-us) of the analyzed stream,
     * reported as given by the session's PerceivedContext events, where the field is mandatory. Not used with
     * LocalContextDetection.
     */
    CHIP_ERROR AnalysisSessionStart(uint16_t & aSessionId, DataModel::Nullable<std::vector<uint16_t>> aZoneList,
                                    NodeId aSourceNodeId = kUndefinedNodeId, uint64_t aSourceStartTimestampUs = 0);

    /**
     * Invoked by the delegate to furnish details of the event that triggered the session. The server will generate a
     * PerceivedContext event with the initial context
     *
     * @param aSessionId         the sessionId for the current session, the method will fail if this is not known by the server
     * @param aTriggeringContext the set (could be more than one) of contexts that triggered the session.
     *                           This will be validated against the set of known, enabled contexts by the server.
     */
    CHIP_ERROR
    InitialTriggeringContextDetected(uint16_t aSessionId,
                                     const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aTriggeringContext);

    /**
     * Invoked by the delegate for all newly detected analysis contexts as part of the current session. The server will generate a
     * PerceivedContext event with the new context and the current contexts previously informed.
     *
     * @param aSessionId  the sessionId for the current session, the method will fail if this is not known by the server
     * @param aNewContext the set (could be more than one) of contexts that are newly detected for the session.
     *                    This will be validated against the set of known, enabled contexts by the server.
     */
    CHIP_ERROR NewContextDetected(uint16_t aSessionId,
                                  const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aNewContext);

    /**
     * Invoked by the delegate when a previously detected context is no longer present (e.g. a detected package has been
     * retrieved). The server will generate a PerceivedContext event with the expired context and the current contexts previously
     * informed.
     *
     * @param aSessionId  the sessionId for the current session, the method will fail if this is not known by the server
     * @param aOldContext the set (could be more than one) of contexts that are no longer detected as part of the session.
     *                    This will be validated against the set of known, active contexts that are part of the session by
     * the server.
     */
    CHIP_ERROR ContextNoLongerDetected(uint16_t aSessionId,
                                       const std::vector<AvAnalysis::Structs::TrackedContextStruct::Type> & aOldContext);

    /**
     * Invoked by the delegate to indicate the conclusion of an analysis session that has been triggered. It is up to the
     * delegate to determine the criteria for determining that a session has concluded.
     *
     * @param aSessionId         the sessionId for the current session, the method will fail if this is not known by the server
     */
    CHIP_ERROR AnalysisSessionEnd(uint16_t aSessionId);

private:
    // FabricTable::Delegate
    void OnFabricRemoved(const FabricTable & aFabricTable, FabricIndex aFabricIndex) override;

    FabricTable & mFabricTable;
    AvAnalysisServerLogic mLogic;
};

} // namespace Clusters
} // namespace app
} // namespace chip
