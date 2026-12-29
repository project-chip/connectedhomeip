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
#include <app-common/zap-generated/cluster-enums.h>
#include <app/clusters/push-av-stream-transport-server/PushAVStreamTransportCluster.h>
#include <app/clusters/tls-certificate-management-server/TLSCertificateManagementCluster.h>
#include <camera-device-interface.h>
#include <credentials/CHIPCert.h>
#include <crypto/CHIPCryptoPAL.h>
#include <functional>
#include <iomanip>
#include <media-controller.h>
#include <pushav-transport.h>
#include <unordered_map>
#include <vector>

namespace chip {
namespace app {
namespace Clusters {
namespace PushAvStreamTransport {

struct PushAvStream
{
    uint16_t id;
    TransportOptionsStruct transportOptions;
    TransportStatusEnum transportStatus;
    PushAvStreamTransportStatusEnum connectionStatus;
};

/**
 * The application delegate to define the options & implement commands.
 */
class PushAvStreamTransportManager : public PushAvStreamTransportDelegate
{
public:
    PushAvStreamTransportManager() = default;
    ~PushAvStreamTransportManager();

    void Init();
    void Shutdown();
    void SetMediaController(MediaController * mediaController);
    void SetCameraDevice(CameraDeviceInterface * cameraDevice);
    void SetPushAvStreamTransportServer(PushAvStreamTransportServer * server) override;

    // Add missing override keywords and fix signatures
    Protocols::InteractionModel::Status AllocatePushTransport(const TransportOptionsStruct & transportOptions,
                                                              const uint16_t connectionID,
                                                              FabricIndex accessingFabricIndex) override;

    Protocols::InteractionModel::Status DeallocatePushTransport(const uint16_t connectionID) override;

    Protocols::InteractionModel::Status ModifyPushTransport(const uint16_t connectionID,
                                                            const TransportOptionsStorage transportOptions) override;

    Protocols::InteractionModel::Status UpdateMotionZoneOptions(const uint16_t connectionID,
                                                                const TransportOptionsStorage & transportOptions) override;

    Protocols::InteractionModel::Status SetTransportStatus(const std::vector<uint16_t> connectionIDList,
                                                           TransportStatusEnum transportStatus) override;

    Protocols::InteractionModel::Status ManuallyTriggerTransport(
        const uint16_t connectionID, TriggerActivationReasonEnum activationReason,
        const Optional<Structs::TransportMotionTriggerTimeControlStruct::DecodableType> & timeControl) override;

    void SetTLSCerts(Tls::CertificateTable::BufferedClientCert & clientCertEntry,
                     Tls::CertificateTable::BufferedRootCert & rootCertEntry) override;

    bool ValidateStreamUsage(StreamUsageEnum streamUsage) override;

    bool ValidateSegmentDuration(uint16_t segmentDuration, const Optional<DataModel::Nullable<uint16_t>> & videoStreamId) override;

    bool ValidateMaxPreRollLength(uint16_t maxPreRollLength, const DataModel::Nullable<uint16_t> & videoStreamId) override;

    Protocols::InteractionModel::Status
    ValidateBandwidthLimit(StreamUsageEnum streamUsage, const Optional<DataModel::Nullable<uint16_t>> & videoStreamId,
                           const Optional<DataModel::Nullable<uint16_t>> & audioStreamId) override;

    Protocols::InteractionModel::Status ValidateZoneId(uint16_t zoneId) override;

    bool ValidateMotionZoneListSize(size_t zoneListSize) override;

    Protocols::InteractionModel::Status SelectVideoStream(StreamUsageEnum streamUsage, uint16_t & videoStreamId) override;

    Protocols::InteractionModel::Status SelectAudioStream(StreamUsageEnum streamUsage, uint16_t & audioStreamId) override;

    Protocols::InteractionModel::Status SetVideoStream(uint16_t videoStreamId) override;

    Protocols::InteractionModel::Status SetAudioStream(uint16_t audioStreamId) override;

    PushAvStreamTransportStatusEnum GetTransportBusyStatus(const uint16_t connectionID) override;

    void OnAttributeChanged(AttributeId attributeId) override;

    CHIP_ERROR LoadCurrentConnections(std::vector<TransportConfigurationStorage> & currentConnections) override;

    CHIP_ERROR PersistentAttributesLoadedCallback() override;

    CHIP_ERROR IsHardPrivacyModeActive(bool & isActive) override;

    CHIP_ERROR IsSoftRecordingPrivacyModeActive(bool & isActive) override;

    CHIP_ERROR IsSoftLivestreamPrivacyModeActive(bool & isActive) override;

    bool GetCMAFSessionNumber(const uint16_t connectionID, uint64_t & sessionNumber) override;

    void HandleZoneTrigger(const std::vector<uint16_t> & zoneIds);

    void HandleAmbientContextTrigger(uint8_t namespaceId, uint8_t tagId, const std::vector<uint16_t> & aZoneIds);

    /**
     * Pauses or resumes each transport to match the current privacy modes. Call after SoftRecordingPrivacyModeEnabled,
     * SoftLivestreamPrivacyModeEnabled or HardPrivacyModeOn changes. HardPrivacyModeOn pauses every transport,
     * SoftRecordingPrivacyModeEnabled pauses Recording and Analysis transports, and SoftLivestreamPrivacyModeEnabled pauses
     * LiveView transports.
     */
    void PrivacyModesChanged();

    // Method to reset transport sink state - called by transports when starting transmission
    void ResetTransportSinkStateForTransport(PushAVTransport * transport);

private:
    /// The audio and video stream IDs that a push transport delivers.
    struct ReferencedStreams
    {
        std::vector<uint16_t> audio;
        std::vector<uint16_t> video;

        bool operator==(const ReferencedStreams & other) const { return audio == other.audio && video == other.video; }
    };

    static ReferencedStreams GetReferencedStreams(const TransportOptionsStruct & transportOptions);

    /**
     * A push transport uses its streams for as long as it is allocated, so it holds a ReferenceCount on each of them from
     * allocation until deallocation, whatever its TransportStatus. VideoStreamDeallocate and AudioStreamDeallocate are then
     * refused while a transport delivers the stream.
     *
     * AcquireStreams acquires `streams` and then releases the streams the transport held before, so a stream in both sets
     * keeps a ReferenceCount above 0. If acquiring fails, the transport keeps its previous streams.
     */
    void AcquireStreams(uint16_t connectionID, ReferencedStreams streams);
    void ReleaseStreams(uint16_t connectionID);

    MediaController * mMediaController                         = nullptr;
    CameraDeviceInterface * mCameraDevice                      = nullptr;
    PushAvStreamTransportServer * mPushAvStreamTransportServer = nullptr;

    AudioStreamStruct mAudioStreamParams;
    VideoStreamStruct mVideoStreamParams;

    std::unordered_map<uint16_t, std::unique_ptr<PushAVTransport>> mTransportMap; // map for the transport objects
    std::unordered_map<uint16_t, TransportOptionsStruct> mTransportOptionsMap;    // map for the transport options
    std::unordered_map<uint16_t, ReferencedStreams> mReferencedStreams;           // streams each transport holds a count on
    uint32_t mTotalUsedBandwidthbps = 0; // Tracks the total bandwidth used by all active transports

    std::vector<uint8_t> mBufferRootCert;
    std::vector<uint8_t> mBufferClientCert;
    std::vector<uint8_t> mBufferClientCertKey;
    std::vector<std::vector<uint8_t>> mBufferIntermediateCerts;

    CHIP_ERROR IsAnyPrivacyModeActive(bool & isActive);

    // True when a current privacy mode forbids delivering media of the given stream usage.
    bool IsStreamUsagePausedByPrivacy(StreamUsageEnum streamUsage);

    Protocols::InteractionModel::Status CreatePushTransport(const TransportOptionsStruct & transportOptions,
                                                            const uint16_t connectionID, FabricIndex accessingFabricIndex,
                                                            bool isRestored);

    void ApplyMotionZoneOptions(PushAVTransport & transport, const TransportOptionsStruct & transportOptions);

    /// Applies new transport options to a runtime transport, without changing its certificates.
    Protocols::InteractionModel::Status ApplyTransportOptions(const uint16_t connectionID,
                                                              const TransportOptionsStorage & transportOptions);

    /// Zeroes the private key and clears all certificate buffers.
    void ClearTLSCertBuffers();

    /**
     * @brief Checks if the specified CMAF interface type is supported.
     * @param cmafInterface The CMAF interface enum to validate.
     * @return true if the interface is supported, false otherwise.
     */
    bool IsCMAFInterfaceSupported(CMAFInterfaceEnum cmafInterface) const;

    /**
     * @brief Calculates the total bandwidth in bps for the given video and audio stream IDs.
     * @param videoStreamId Optional nullable video stream ID.
     * @param audioStreamId Optional nullable audio stream ID.
     * @param outBandwidthbps Output parameter for the calculated bandwidth in bps.
     */
    void GetBandwidthForStreams(const Optional<DataModel::Nullable<uint16_t>> & videoStreamId,
                                const Optional<DataModel::Nullable<uint16_t>> & audioStreamId, uint32_t & outBandwidthbps);
};

} // namespace PushAvStreamTransport
} // namespace Clusters
} // namespace app
} // namespace chip
