#pragma once

#include <app-common/zap-generated/cluster-objects.h>
#include <app/AttributeAccessInterface.h>
#include <app/CommandHandlerInterface.h>
#include <app/clusters/push-av-stream-transport-server/constants.h>
#include <app/clusters/push-av-stream-transport-server/push-av-stream-transport-delegate.h>
#include <app/clusters/push-av-stream-transport-server/push-av-stream-transport-storage.h>
#include <app/clusters/tls-certificate-management-server/TLSCertificateManagementCluster.h>
#include <app/clusters/tls-client-management-server/TLSClientManagementCluster.h>
#include <app/persistence/AttributePersistenceProvider.h>
#include <app/server-cluster/DefaultServerCluster.h>
#include <credentials/FabricTable.h>
#include <functional>
#include <protocols/interaction_model/StatusCode.h>
#include <string>
#include <uriparser/Uri.h>
#include <vector>

namespace chip {
namespace app {
namespace Clusters {

class PushAvStreamTransportServer;

// Internal namespace for helper functions
namespace Internal {

std::string extractTextRange(const UriTextRangeA & range);
std::string extractPath(const UriPathSegmentA * pathHead);

} // namespace Internal

class PushAvStreamTransportServerLogic
{
public:
    PushAvStreamTransportServerLogic(EndpointId aEndpoint, BitFlags<PushAvStreamTransport::Feature> aFeatures);
    ~PushAvStreamTransportServerLogic();

    void SetDelegate(PushAvStreamTransportDelegate * delegate)
    {
        mDelegate = delegate;
        if (mDelegate == nullptr)
        {
            ChipLogError(Zcl, "Push AV Stream Transport : Trying to set delegate to null");
            return;
        }
    }

    PushAvStreamTransportDelegate * GetDelegate() const { return mDelegate; }

    void SetTLSClientManagementDelegate(TLSClientManagementDelegate * delegate)
    {
        mTLSClientManagementDelegate = delegate;
        if (mTLSClientManagementDelegate == nullptr)
        {
            ChipLogError(Zcl, "Push AV Stream Transport : Trying to set TLS Client Management delegate to null");
            return;
        }
        RaiseTLSEndpointReferenceCounts();
    }

    void SetTLSCertificateManagementDelegate(TLSCertificateManagementDelegate * delegate)
    {
        mTLSCertificateManagementDelegate = delegate;
        if (mTLSCertificateManagementDelegate == nullptr)
        {
            ChipLogError(Zcl, "Push AV Stream Transport: Trying to set TLS Certificate Management delegate to null");
            return;
        }
    }

    void SetCluster(PushAvStreamTransportServer * cluster) { mCluster = cluster; }

    Protocols::InteractionModel::Status
    NotifyTransportStarted(uint16_t connectionID, PushAvStreamTransport::TransportTriggerTypeEnum triggerType,
                           Optional<PushAvStreamTransport::TriggerActivationReasonEnum> activationReason =
                               Optional<PushAvStreamTransport::TriggerActivationReasonEnum>(),
                           Optional<uint64_t> cmafSessionNumber = Optional<uint64_t>());

    Protocols::InteractionModel::Status NotifyTransportStopped(uint16_t connectionID,
                                                               PushAvStreamTransport::TransportTriggerTypeEnum triggerType,
                                                               Optional<uint64_t> cmafSessionNumber = Optional<uint64_t>());

    enum class UpsertResultEnum : uint8_t
    {
        kInserted = 0x00,
        kUpdated  = 0x01,
        kFailed   = 0x02,
    };

    struct PushAVStreamTransportDeallocateCallbackContext
    {
        PushAvStreamTransportServerLogic * instance;
        uint16_t connectionID;
        /// When the ExpiryTime elapses.
        System::Clock::Timestamp expiry = System::Clock::kZero;
    };

    /**
     * Timer callback that deallocates the transport in the PushAVStreamTransportDeallocateCallbackContext when its
     * ExpiryTime elapses. Starts the timer again if the ExpiryTime has not elapsed yet, or if the delegate could not
     * deallocate the transport. Public so tests can run it without waiting for the timer.
     */
    static void PushAVStreamTransportDeallocateCallback(chip::System::Layer *, void * callbackContext);

    EndpointId mEndpointId = kInvalidEndpointId;

    std::vector<std::shared_ptr<PushAVStreamTransportDeallocateCallbackContext>> mTimerContexts;

    BitFlags<PushAvStreamTransport::Feature> mFeatures;

    std::vector<PushAvStreamTransport::SupportedFormatStruct> mSupportedFormats;

    std::vector<PushAvStreamTransport::TransportConfigurationStorage> mCurrentConnections;

    /**
     * Loads the persisted CurrentConnections from `attributeStorage` and notifies the delegate
     * if one is set.
     *
     * Connections whose fabric no longer exists in `fabricTable` are dropped before the
     * delegate is notified, so the delegate does not re-allocate transports for removed
     * fabrics. `attributeStorage` is used for all later CurrentConnections writes and must
     * stay valid until Shutdown().
     */
    CHIP_ERROR Init(AttributePersistenceProvider & attributeStorage, const FabricTable & fabricTable);

    void Shutdown();

    /// Tears down every connection created by the removed fabric: notifies the delegate and
    /// removes the connection entries. Skips busy-status and accessing-fabric validation since
    /// fabric removal is mandatory.
    void OnFabricRemoved(FabricIndex fabricIndex);

    bool HasFeature(PushAvStreamTransport::Feature feature) const;

    Protocols::InteractionModel::Status ValidateIncomingTransportOptions(
        const PushAvStreamTransport::Structs::TransportOptionsStruct::DecodableType & transportOptions);

    std::optional<DataModel::ActionReturnStatus>
    ValidateStreamParameters(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                             const PushAvStreamTransport::Structs::TransportOptionsStruct::DecodableType & transportOptions,
                             const std::shared_ptr<PushAvStreamTransport::TransportOptionsStorage> transportOptionsPtr);

    /**
     * Checks that TLS endpoint `tlsEndpointID` on `fabricIndex` can be used by a push transport, and passes its client
     * certificate, key and root certificate to PushAvStreamTransportDelegate::SetTLSCerts().
     *
     * The delegate keeps one set of certificates, so call this immediately before the delegate allocates or modifies the
     * transport that uses the endpoint. Delegates that re-allocate persisted transports from
     * PersistentAttributesLoadedCallback() must call this for each of them, because certificates passed to the
     * delegate by an earlier AllocatePushTransport command are not available after a restart.
     *
     * Requires the delegate and the TLS Client Management delegate to be set. Without a TLS Certificate Management
     * delegate the certificates passed on are empty.
     *
     * @return CHIP_ERROR_INCORRECT_STATE if a delegate is missing, CHIP_ERROR_INVALID_ARGUMENT if the endpoint has no
     *         client certificate, otherwise the error from looking up the endpoint or certificates. Command handlers
     *         report any error as InvalidTLSEndpoint.
     */
    CHIP_ERROR LoadTLSEndpointCertificates(FabricIndex fabricIndex, uint16_t tlsEndpointID);

    std::optional<DataModel::ActionReturnStatus>
    HandleAllocatePushTransport(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                const PushAvStreamTransport::Commands::AllocatePushTransport::DecodableType & commandData);

    std::optional<DataModel::ActionReturnStatus>
    HandleDeallocatePushTransport(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                  const PushAvStreamTransport::Commands::DeallocatePushTransport::DecodableType & commandData);

    std::optional<DataModel::ActionReturnStatus>
    HandleModifyPushTransport(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                              const PushAvStreamTransport::Commands::ModifyPushTransport::DecodableType & commandData);

    std::optional<DataModel::ActionReturnStatus>
    HandleSetTransportStatus(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                             const PushAvStreamTransport::Commands::SetTransportStatus::DecodableType & commandData);

    std::optional<DataModel::ActionReturnStatus>
    HandleManuallyTriggerTransport(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                   const PushAvStreamTransport::Commands::ManuallyTriggerTransport::DecodableType & commandData);

    std::optional<DataModel::ActionReturnStatus>
    HandleFindTransport(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                        const PushAvStreamTransport::Commands::FindTransport::DecodableType & commandData);

    std::optional<DataModel::ActionReturnStatus>
    HandleUpdateMotionZoneOptions(CommandHandler & handler, const ConcreteCommandPath & commandPath,
                                  const PushAvStreamTransport::Commands::UpdateMotionZoneOptions::DecodableType & commandData);

    // Send Push AV Stream Transport events
    Protocols::InteractionModel::Status
    GeneratePushTransportBeginEvent(const uint16_t connectionID, const PushAvStreamTransport::TransportTriggerTypeEnum triggerType,
                                    const Optional<PushAvStreamTransport::TriggerActivationReasonEnum> activationReason,
                                    const PushAvStreamTransport::ContainerFormatEnum containerType,
                                    const Optional<uint64_t> cmafSessionNumber = Optional<uint64_t>());
    Protocols::InteractionModel::Status
    GeneratePushTransportEndEvent(const uint16_t connectionID, const Optional<uint64_t> cmafSessionNumber = Optional<uint64_t>());

private:
    /**
     * @brief Returns the CMAFSessionNumber to report in a PushTransportBegin or PushTransportEnd event.
     *
     * @param cmafSessionNumber The session number supplied by the application, used if present.
     * @return cmafSessionNumber if present, otherwise the delegate's GetCMAFSessionNumber() for connectionID, or an empty
     *         Optional if the delegate cannot provide one.
     */
    Optional<uint64_t> ResolveCMAFSessionNumber(uint16_t connectionID, const Optional<uint64_t> & cmafSessionNumber);
    PushAvStreamTransportDelegate * mDelegate                            = nullptr;
    TLSClientManagementDelegate * mTLSClientManagementDelegate           = nullptr;
    TLSCertificateManagementDelegate * mTLSCertificateManagementDelegate = nullptr;
    PushAvStreamTransportServer * mCluster                               = nullptr;
    AttributePersistenceProvider * mAttributeStorage                     = nullptr;

    /// Convenience method that returns if the internal delegate is null and will log
    /// an error if the check returns true
    bool IsNullDelegateWithLogging(EndpointId endpointIdForLogging);

    // Helpers to store and load CurrentConnections list
    CHIP_ERROR StoreCurrentConnections();
    CHIP_ERROR LoadCurrentConnections();

    /// Removes connections whose fabric no longer exists in `fabricTable`.
    ///
    /// Fabric removal can leave entries in storage when persisting the removal failed;
    /// called during Init so a restart does not resurrect entries for removed fabrics.
    void RemoveConnectionsForMissingFabrics(const FabricTable & fabricTable);

    // Helper functions
    uint16_t GenerateConnectionID();

    PushAvStreamTransport::TransportConfigurationStorage * FindStreamTransportConnection(const uint16_t connectionID);

    PushAvStreamTransport::TransportConfigurationStorage * FindStreamTransportConnectionWithinFabric(const uint16_t connectionID,
                                                                                                     FabricIndex fabricIndex);

    // Add/Remove Management functions for transport
    UpsertResultEnum
    UpsertStreamTransportConnection(const PushAvStreamTransport::TransportConfigurationStorage & transportConfiguration);

    /// Why a connection is removed from CurrentConnections.
    enum class ConnectionRemovalReason : uint8_t
    {
        /// Deallocated or expired. A failed store restores the connection, and its TLS endpoint reference is released.
        kTransportRemoved,
        /// Its fabric no longer exists. The connection stays removed even if the store fails, and its TLS endpoint
        /// reference is not released: TLS Client Management deletes the fabric's endpoints with the fabric.
        kFabricRemoved,
    };

    CHIP_ERROR RemoveStreamTransportConnection(const uint16_t connectionID,
                                               ConnectionRemovalReason reason = ConnectionRemovalReason::kTransportRemoved);

    /**
     * @brief Adds delta to the ReferenceCount of a TLS endpoint provisioned on the root endpoint.
     *
     * Every transport in CurrentConnections holds one reference on its TLSEndpointID, so that TLS Client Management
     * rejects RemoveEndpoint while a transport still uses the endpoint.
     *
     * @return CHIP_ERROR_INCORRECT_STATE if no TLS Client Management delegate is set, otherwise the delegate's result
     *         (e.g. CHIP_ERROR_NOT_FOUND if the endpoint is not provisioned for the fabric).
     */
    CHIP_ERROR MutateTLSEndpointReferenceCount(FabricIndex fabricIndex, uint16_t tlsEndpointID, int8_t delta);

    /**
     * @brief Raises the ReferenceCount of each TLS endpoint used by CurrentConnections to at least the number of
     *        connections that use it.
     *
     * Connections restored from storage do not take references when they are loaded, and connections stored by firmware
     * that did not count references hold none. Counts are only raised, never lowered, so that references held by other
     * users of the endpoint (for example another Push AV Stream Transport instance) are kept. Running it again has no
     * effect once the counts are high enough.
     */
    void RaiseTLSEndpointReferenceCounts();

    void RemoveTimerAppState(const uint16_t connectionID);

    Protocols::InteractionModel::Status CheckPrivacyModes(Globals::StreamUsageEnum streamUsage);

    /// Stores that the delegate has set the transport inactive, and reports the change of CurrentConnections.
    void StoreInactiveTransportStatus(uint16_t connectionID);

    /**
     * @brief Applies the ExpiryTime of a connection. Counts from this call, and replaces an earlier ExpiryTime.
     *
     * @param connectionID    ID of the connection to deallocate once the ExpiryTime elapses
     * @param expiryTime      ExpiryTime in seconds. Without a value the connection does not expire.
     */
    void UpdateExpiryTimer(uint16_t connectionID, const Optional<uint32_t> & expiryTime);

    void StartExpiryTimer(PushAVStreamTransportDeallocateCallbackContext & context, System::Clock::Timestamp delay);

    /**
     * @brief Validates the provided URL.
     *
     * @param url The URL to validate
     * @return true if URL is valid, false otherwise
     */
    bool ValidateUrl(const std::string & url);
};

} // namespace Clusters

} // namespace app
} // namespace chip
