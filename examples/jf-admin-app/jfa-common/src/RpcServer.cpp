#include "pigweed/rpc_services/JointFabric.h"

#include <app/server/CommissioningWindowManager.h>
#include <app/server/Server.h>
#include <lib/support/logging/CHIPLogging.h>

#include <chrono>
#include <thread>

using namespace chip;

namespace joint_fabric_service {

constexpr uint32_t kRpcTimeoutMs                = 1000;
constexpr uint32_t kCrossSignedICACRpcTimeoutMs = 10000;

std::mutex icacCSRMutex;
std::condition_variable icacCSRCv;
bool icacCSRReceived = false;
// Result of copying the last ICAC_CSR reply into icacCSRBuf. Guarded by icacCSRMutex.
CHIP_ERROR icacCSRCopyStatus = CHIP_NO_ERROR;
// Sized to the Response.response_bytes limit (joint_fabric_service.options) so that every
// schema-valid ICAC_CSR reply fits.
uint8_t icacCSRBuf[sizeof(Response_response_bytes_t::bytes)] = { 0 };
MutableByteSpan icacCSRSpan{ icacCSRBuf };
// Id of the ICAC_CSR request GetICACCSRForJF is waiting for (0 = none). Only the reply echoing it
// is accepted, so a late reply to an earlier, timed-out request cannot complete a later one.
// Guarded by icacCSRMutex.
uint32_t icacCSRExpectedRequestId = 0;
uint32_t icacCSRLastRequestId     = 0;

std::mutex crossSignedICACMutex;
std::condition_variable crossSignedICACCv;
bool crossSignedICACReceived = false;
// Id of the CROSS_SIGNED_ICAC request GetCrossSignedICAC is waiting for (0 = none), and the result
// reported by JFC-B for it. Guarded by crossSignedICACMutex.
uint32_t crossSignedICACExpectedRequestId                  = 0;
uint32_t crossSignedICACLastRequestId                      = 0;
CHIP_ERROR crossSignedICACStatus                           = CHIP_NO_ERROR;
uint8_t crossSignedICACBuf[Credentials::kMaxDERCertLength] = { 0 };
MutableByteSpan crossSignedICACSpan{ crossSignedICACBuf };

std::mutex deviceNOCMutex;
std::condition_variable deviceNOCCv;
bool deviceNOCReceived = false;
// Id of the DEVICE_NOC request GetNOCForDevice is currently waiting for (0 = none). A response is
// accepted only if it carries this id, so a late reply to an earlier, timed-out request can never
// be returned for a different device. Guarded by deviceNOCMutex.
uint32_t deviceNOCExpectedRequestId = 0;
uint32_t deviceNOCLastRequestId     = 0;
// Result reported by JFC-B for the DEVICE_NOC request being waited for. Guarded by deviceNOCMutex.
CHIP_ERROR deviceNOCStatus                           = CHIP_NO_ERROR;
uint8_t deviceNOCBuf[Credentials::kMaxDERCertLength] = { 0 };
MutableByteSpan deviceNOCSpan{ deviceNOCBuf };
// JF materials returned by JFC-B alongside the device NOC (DEVICE_NOC transaction).
uint8_t deviceICACBuf[Credentials::kMaxDERCertLength] = { 0 };
MutableByteSpan deviceICACSpan{ deviceICACBuf };
uint8_t deviceRCACBuf[Credentials::kMaxDERCertLength] = { 0 };
MutableByteSpan deviceRCACSpan{ deviceRCACBuf };
uint8_t deviceIPKBuf[Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES] = { 0 };
MutableByteSpan deviceIPKSpan{ deviceIPKBuf };

// JF_MATERIALS installation acknowledgment from JFC-B.
std::mutex jfMaterialsAckMutex;
std::condition_variable jfMaterialsAckCv;
bool jfMaterialsAckReceived = false;
bool jfMaterialsInstalled   = false;
// Request id of the push being waited for (0 = none). Only the ack echoing it is accepted, so a late
// ack from an earlier, timed-out push cannot complete a later one. Guarded by jfMaterialsAckMutex.
uint32_t jfMaterialsExpectedRequestId = 0;
uint32_t jfMaterialsLastRequestId     = 0;

// CLEAR_JF_MATERIALS completion from JFC-B. A clear only counts once JFC-B confirms it, and only
// for the request id ClearJFMaterials is currently waiting for (0 = none), so a late ack of an
// earlier, timed-out clear is never taken for the current one. Guarded by jfMaterialsClearMutex.
std::mutex jfMaterialsClearMutex;
std::condition_variable jfMaterialsClearCv;
bool jfMaterialsClearAckReceived           = false;
bool jfMaterialsCleared                    = false;
uint32_t jfMaterialsClearExpectedRequestId = 0;
uint32_t jfMaterialsClearLastRequestId     = 0;

namespace {

// Bounded wait for the Matter stack lock in TransferOwnership, well below the 1 s JFC waits for the
// reply. The Matter thread can hold the lock while it waits for an RPC reply from JFC, and that
// reply is dispatched by the RPC thread that runs TransferOwnership: blocking here would hold the
// reply back until the Matter thread's wait times out.
constexpr uint32_t kStackLockAttempts = 20;
constexpr std::chrono::milliseconds kStackLockRetryDelay{ 10 };

// Holds the Matter stack lock if it could be taken within the bounded wait.
class BoundedStackLock
{
public:
    BoundedStackLock()
    {
        for (uint32_t attempt = 0; attempt < kStackLockAttempts; ++attempt)
        {
            if (DeviceLayer::PlatformMgr().TryLockChipStack())
            {
                mLocked = true;
                return;
            }
            std::this_thread::sleep_for(kStackLockRetryDelay);
        }
    }
    ~BoundedStackLock()
    {
        if (mLocked)
        {
            DeviceLayer::PlatformMgr().UnlockChipStack();
        }
    }
    BoundedStackLock(const BoundedStackLock &)             = delete;
    BoundedStackLock & operator=(const BoundedStackLock &) = delete;

    bool Locked() const { return mLocked; }

private:
    bool mLocked = false;
};

} // namespace

::pw::Status JointFabric::TransferOwnership(const ::OwnershipContext & request, ::pw_protobuf_Empty & response)
{
    ChipLogProgress(JointFabric, "RPC Ownership Transfer for NodeId: 0x" ChipLogFormatX64 ", jcm=%d",
                    ChipLogValueX64(request.node_id), request.jcm);

    if (request.jcm && (Crypto::kP256_PublicKey_Length != request.trustedIcacPublicKeyB.size))
    {
        ChipLogError(JointFabric, "Invalid ICAC Public Key Size");
        return pw::Status::OutOfRange();
    }

    if (request.jcm && request.peerAdminJFAdminClusterEndpointId == kInvalidEndpointId)
    {
        ChipLogError(JointFabric, "Invalid Peer Admin Endpoint ID for the JF Administrator Cluster");
        return pw::Status::OutOfRange();
    }

    // The fabric the node's NOC was issued under is required; JFA never guesses it (see
    // JointFabric::SelectFinalizeFabricIndex). Reject here so JFC gets the error synchronously.
    if (request.compressed_fabric_id == kUndefinedCompressedFabricId)
    {
        ChipLogError(JointFabric, "OwnershipTransfer rejected: compressed_fabric_id not provided");
        return pw::Status::InvalidArgument();
    }

    // Do not block the RPC thread on the stack lock (see BoundedStackLock). If the lock stays busy,
    // nothing is reserved and JFC reports the transfer as busy, as for a running finalization.
    BoundedStackLock lock;
    if (!lock.Locked())
    {
        ChipLogError(JointFabric, "OwnershipTransfer rejected: Matter stack busy, retry the pairing later");
        return pw::Status::Unavailable();
    }

    // The reported fabric must exist locally. Check it here, while the RPC is still open, so JFC
    // gets NotFound instead of a success for a transfer that finalization would reject.
    if (JFAMgr().FindFabricIndexByCompressedFabricId(static_cast<CompressedFabricId>(request.compressed_fabric_id)) ==
        kUndefinedFabricIndex)
    {
        ChipLogError(JointFabric, "OwnershipTransfer rejected: no local fabric matches cfid 0x" ChipLogFormatX64,
                     ChipLogValueX64(request.compressed_fabric_id));
        return pw::Status::NotFound();
    }

    // Finalization handles one device at a time. A second transfer would overwrite the state of
    // the running one, so reject it with Unavailable. JFC reports it as busy and the user re-runs
    // the pairing; the device's fail-safe rolls back the unfinalized commissioning.
    if (!JFAMgr().TryBeginFinalization())
    {
        ChipLogError(JointFabric, "OwnershipTransfer rejected: another finalization or device migration is in progress");
        return pw::Status::Unavailable();
    }

    OwnershipTransferContext * data = Platform::New<OwnershipTransferContext>(
        request.node_id, request.jcm, ByteSpan(request.trustedIcacPublicKeyB.bytes, request.trustedIcacPublicKeyB.size),
        request.peerAdminJFAdminClusterEndpointId, static_cast<CompressedFabricId>(request.compressed_fabric_id));
    if (data == nullptr)
    {
        JFAMgr().EndFinalization();
        return pw::Status::Internal();
    }
    CHIP_ERROR scheduleErr = DeviceLayer::PlatformMgr().ScheduleWork(FinalizeCommissioningWork, reinterpret_cast<intptr_t>(data));
    if (scheduleErr != CHIP_NO_ERROR)
    {
        ChipLogError(JointFabric, "OwnershipTransfer: ScheduleWork failed: %" CHIP_ERROR_FORMAT, scheduleErr.Format());
        Platform::Delete(data);
        JFAMgr().EndFinalization();
        return pw::Status::Internal();
    }

    return pw::OkStatus();
}

void JointFabric::GetStream(const ::pw_protobuf_Empty & request, ServerWriter<::RequestOptions> & writer)
{
    ChipLogProgress(JointFabric, "GetStream Opened");
    rpcGetStream = std::move(writer);

    return;
}

::pw::Status JointFabric::ResponseStream(const ::Response & responseBytes, ::pw_protobuf_Empty & response)
{
    ChipLogProgress(JointFabric, "RPC ResponseStream, transaction_type=%d", responseBytes.transaction_type);

    switch (responseBytes.transaction_type)
    {
    case TransactionType::TransactionType_CROSS_SIGNED_ICAC: {
        std::lock_guard<std::mutex> lock(crossSignedICACMutex);
        if (responseBytes.request_id == 0 || responseBytes.request_id != crossSignedICACExpectedRequestId)
        {
            ChipLogError(JointFabric, "ResponseStream: discarding CROSS_SIGNED_ICAC response for request %u (waiting for %u)",
                         static_cast<unsigned>(responseBytes.request_id), static_cast<unsigned>(crossSignedICACExpectedRequestId));
            break;
        }
        // Reset the span to full buffer capacity before copying.
        crossSignedICACSpan = MutableByteSpan(crossSignedICACBuf, sizeof(crossSignedICACBuf));
        if (responseBytes.status != 0)
        {
            crossSignedICACStatus = ChipError(static_cast<ChipError::StorageType>(responseBytes.status));
            ChipLogError(JointFabric, "ResponseStream: JFC-B failed to cross-sign the ICAC: %" CHIP_ERROR_FORMAT,
                         crossSignedICACStatus.Format());
        }
        else
        {
            crossSignedICACStatus = CopySpanToMutableSpan(
                ByteSpan(responseBytes.response_bytes.bytes, responseBytes.response_bytes.size), crossSignedICACSpan);
        }
        crossSignedICACReceived = true;
        crossSignedICACCv.notify_one();
        break;
    }
    case TransactionType::TransactionType_DEVICE_NOC: {
        std::lock_guard<std::mutex> lock(deviceNOCMutex);
        if (responseBytes.request_id == 0 || responseBytes.request_id != deviceNOCExpectedRequestId)
        {
            ChipLogError(JointFabric, "ResponseStream: discarding DEVICE_NOC response for request %u (waiting for %u)",
                         static_cast<unsigned>(responseBytes.request_id), static_cast<unsigned>(deviceNOCExpectedRequestId));
            break;
        }
        if (responseBytes.status != 0)
        {
            deviceNOCStatus = ChipError(static_cast<ChipError::StorageType>(responseBytes.status));
            ChipLogError(JointFabric, "ResponseStream: JFC-B failed to sign the device NOC: %" CHIP_ERROR_FORMAT,
                         deviceNOCStatus.Format());
            deviceNOCReceived = true;
            deviceNOCCv.notify_one();
            break;
        }
        // Reset the spans to full buffer capacity before copying.
        deviceNOCSpan  = MutableByteSpan(deviceNOCBuf, sizeof(deviceNOCBuf));
        deviceICACSpan = MutableByteSpan(deviceICACBuf, sizeof(deviceICACBuf));
        deviceRCACSpan = MutableByteSpan(deviceRCACBuf, sizeof(deviceRCACBuf));
        deviceIPKSpan  = MutableByteSpan(deviceIPKBuf, sizeof(deviceIPKBuf));
        // JFC-B also returns the JF materials it holds (cross-signed ICAC, Fabric-A RCAC, IPK)
        // so JFA-B can populate the AddTrustedRootCertificate / AddNOC commands. A copy that
        // fails is reported to GetNOCForDevice so the migration stops before any device write.
        deviceNOCStatus = CopySpanToMutableSpan(
            ByteSpan(responseBytes.response_bytes.bytes, responseBytes.response_bytes.size), deviceNOCSpan);
        if (deviceNOCStatus == CHIP_NO_ERROR)
        {
            deviceNOCStatus = CopySpanToMutableSpan(ByteSpan(responseBytes.icac_bytes.bytes, responseBytes.icac_bytes.size),
                                                    deviceICACSpan);
        }
        if (deviceNOCStatus == CHIP_NO_ERROR)
        {
            deviceNOCStatus = CopySpanToMutableSpan(ByteSpan(responseBytes.rcac_bytes.bytes, responseBytes.rcac_bytes.size),
                                                    deviceRCACSpan);
        }
        if (deviceNOCStatus == CHIP_NO_ERROR)
        {
            deviceNOCStatus = CopySpanToMutableSpan(ByteSpan(responseBytes.ipk_bytes.bytes, responseBytes.ipk_bytes.size),
                                                    deviceIPKSpan);
        }
        if (deviceNOCStatus != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "ResponseStream: DEVICE_NOC reply does not fit: %" CHIP_ERROR_FORMAT,
                         deviceNOCStatus.Format());
        }
        deviceNOCReceived = true;
        deviceNOCCv.notify_one();
        break;
    }
    case TransactionType::TransactionType_JF_MATERIALS: {
        // Installation acknowledgment: 1-byte status, 0 = installed.
        std::lock_guard<std::mutex> lock(jfMaterialsAckMutex);
        if (responseBytes.request_id == 0 || responseBytes.request_id != jfMaterialsExpectedRequestId)
        {
            ChipLogError(JointFabric, "ResponseStream: discarding JF_MATERIALS ack for request %u (waiting for %u)",
                         static_cast<unsigned>(responseBytes.request_id), static_cast<unsigned>(jfMaterialsExpectedRequestId));
            break;
        }
        jfMaterialsInstalled   = (responseBytes.response_bytes.size == 1) && (responseBytes.response_bytes.bytes[0] == 0);
        jfMaterialsAckReceived = true;
        jfMaterialsAckCv.notify_one();
        break;
    }
    case TransactionType::TransactionType_CLEAR_JF_MATERIALS: {
        std::lock_guard<std::mutex> lock(jfMaterialsClearMutex);
        if (responseBytes.request_id == 0 || responseBytes.request_id != jfMaterialsClearExpectedRequestId)
        {
            ChipLogError(JointFabric, "ResponseStream: discarding CLEAR_JF_MATERIALS ack for request %u (waiting for %u)",
                         static_cast<unsigned>(responseBytes.request_id), static_cast<unsigned>(jfMaterialsClearExpectedRequestId));
            break;
        }
        jfMaterialsCleared          = (responseBytes.response_bytes.size == 1) && (responseBytes.response_bytes.bytes[0] == 0);
        jfMaterialsClearAckReceived = true;
        jfMaterialsClearCv.notify_one();
        break;
    }
    case TransactionType::TransactionType_ICAC_CSR:
    default: {
        std::lock_guard<std::mutex> lock(icacCSRMutex);
        if (responseBytes.request_id == 0 || responseBytes.request_id != icacCSRExpectedRequestId)
        {
            ChipLogError(JointFabric, "ResponseStream: discarding ICAC_CSR reply for request %u (waiting for %u)",
                         static_cast<unsigned>(responseBytes.request_id), static_cast<unsigned>(icacCSRExpectedRequestId));
            break;
        }
        // Reset the span to full buffer capacity before copying.
        icacCSRSpan = MutableByteSpan(icacCSRBuf, sizeof(icacCSRBuf));
        icacCSRCopyStatus =
            CopySpanToMutableSpan(ByteSpan(responseBytes.response_bytes.bytes, responseBytes.response_bytes.size), icacCSRSpan);
        if (icacCSRCopyStatus != CHIP_NO_ERROR)
        {
            ChipLogError(JointFabric, "ResponseStream: ICAC CSR of %u bytes does not fit: %" CHIP_ERROR_FORMAT,
                         static_cast<unsigned>(responseBytes.response_bytes.size), icacCSRCopyStatus.Format());
            icacCSRSpan.reduce_size(0);
        }
        icacCSRReceived = true;
        icacCSRCv.notify_one();
        break;
    }
    }

    return pw::OkStatus();
}

CHIP_ERROR JointFabric::GetICACCSRForJF(MutableByteSpan & icacCSR)
{
    std::unique_lock<std::mutex> lock(icacCSRMutex);
    ::pw::Status status;

    icacCSRReceived   = false;
    icacCSRCopyStatus = CHIP_NO_ERROR;

    // Tag this request with a fresh non-zero id; only the reply echoing it is accepted.
    if (++icacCSRLastRequestId == 0)
    {
        ++icacCSRLastRequestId;
    }
    icacCSRExpectedRequestId = icacCSRLastRequestId;

    // JFA requests an ICAC CSR from JFC.
    RequestOptions requestOptions{};
    requestOptions.transaction_type = TransactionType::TransactionType_ICAC_CSR;
    requestOptions.request_id       = icacCSRExpectedRequestId;
    status                          = rpcGetStream.Write(requestOptions);

    if (pw::OkStatus() != status)
    {
        ChipLogError(JointFabric, "GetICACCSRForJF: Writing to GetStream failed");
        icacCSRExpectedRequestId = 0;
        return CHIP_ERROR_SHUT_DOWN;
    }

    // Wait for the ICAC CSR from JFC.
    const bool received      = icacCSRCv.wait_for(lock, std::chrono::milliseconds(kRpcTimeoutMs), [&] { return icacCSRReceived; });
    icacCSRExpectedRequestId = 0;
    if (received)
    {
        icacCSRReceived = false;
        // A reply that could not be stored must not be returned as a valid CSR.
        ReturnErrorOnFailure(icacCSRCopyStatus);
        ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(icacCSRSpan.data(), icacCSRSpan.size()), icacCSR));
        return CHIP_NO_ERROR;
    }

    return CHIP_ERROR_TIMEOUT;
}

CHIP_ERROR JointFabric::GetCrossSignedICAC(chip::FabricId anchorFabricId, chip::ByteSpan csr, chip::MutableByteSpan & icac)
{
    // The CSR is copied into the fixed-size csr_bytes array of the RPC request; reject anything that
    // does not fit before touching the buffer.
    VerifyOrReturnError(csr.size() <= sizeof(RequestOptions{}.csr_bytes.bytes), CHIP_ERROR_BUFFER_TOO_SMALL);
    // JFC-B ignores the request id of a request without a CSR, so its failure reply could never be
    // matched and this call would time out. Reject an empty CSR here instead.
    VerifyOrReturnError(!csr.empty(), CHIP_ERROR_INVALID_ARGUMENT);

    std::unique_lock<std::mutex> lock(crossSignedICACMutex);
    ::pw::Status status;

    crossSignedICACReceived = false;
    crossSignedICACStatus   = CHIP_NO_ERROR;

    // Tag this request with a fresh non-zero id; only the response echoing it is accepted.
    if (++crossSignedICACLastRequestId == 0)
    {
        crossSignedICACLastRequestId = 1;
    }
    crossSignedICACExpectedRequestId = crossSignedICACLastRequestId;

    // Send the commissionee CSR to the JFC for cross-signing.
    RequestOptions requestOptions{};
    requestOptions.transaction_type = TransactionType::TransactionType_CROSS_SIGNED_ICAC;
    requestOptions.request_id       = crossSignedICACExpectedRequestId;
    requestOptions.anchor_fabric_id = anchorFabricId;
    requestOptions.csr_bytes.size   = static_cast<uint16_t>(csr.size());
    memcpy(requestOptions.csr_bytes.bytes, csr.data(), csr.size());
    status = rpcGetStream.Write(requestOptions);

    if (pw::OkStatus() != status)
    {
        ChipLogError(JointFabric, "GetCrossSignedICAC: Writing to GetStream failed");
        crossSignedICACExpectedRequestId = 0;
        return CHIP_ERROR_SHUT_DOWN;
    }

    // Wait for the cross-signed ICAC (or JFC-B's signing error) from JFC.
    bool received = crossSignedICACCv.wait_for(lock, std::chrono::milliseconds(kCrossSignedICACRpcTimeoutMs),
                                               [&] { return crossSignedICACReceived; });

    // Stop accepting responses for this request on every exit path, so a late reply is discarded.
    crossSignedICACExpectedRequestId = 0;
    crossSignedICACReceived          = false;

    if (!received)
    {
        ChipLogError(JointFabric, "GetCrossSignedICAC: timed out waiting for request %u",
                     static_cast<unsigned>(crossSignedICACLastRequestId));
        return CHIP_ERROR_TIMEOUT;
    }

    ReturnErrorOnFailure(crossSignedICACStatus);
    return CopySpanToMutableSpan(ByteSpan(crossSignedICACSpan.data(), crossSignedICACSpan.size()), icac);
}

CHIP_ERROR JointFabric::PushJFMaterials(chip::ByteSpan crossSignedICAC, chip::ByteSpan anchorRCAC, chip::ByteSpan anchorIPK)
{
    VerifyOrReturnError(crossSignedICAC.size() <= sizeof(RequestOptions{}.icac_bytes.bytes), CHIP_ERROR_BUFFER_TOO_SMALL);
    VerifyOrReturnError(anchorRCAC.size() <= sizeof(RequestOptions{}.rcac_bytes.bytes), CHIP_ERROR_BUFFER_TOO_SMALL);
    VerifyOrReturnError(anchorIPK.size() <= sizeof(RequestOptions{}.ipk_bytes.bytes), CHIP_ERROR_BUFFER_TOO_SMALL);

    std::unique_lock<std::mutex> lock(jfMaterialsAckMutex);
    jfMaterialsAckReceived = false;
    jfMaterialsInstalled   = false;

    // Tag this request with a fresh non-zero id; only the ack echoing it is accepted.
    if (++jfMaterialsLastRequestId == 0)
    {
        ++jfMaterialsLastRequestId;
    }
    jfMaterialsExpectedRequestId = jfMaterialsLastRequestId;

    RequestOptions requestOptions{};
    requestOptions.transaction_type = TransactionType::TransactionType_JF_MATERIALS;
    requestOptions.request_id       = jfMaterialsExpectedRequestId;
    requestOptions.icac_bytes.size  = static_cast<uint16_t>(crossSignedICAC.size());
    memcpy(requestOptions.icac_bytes.bytes, crossSignedICAC.data(), crossSignedICAC.size());
    requestOptions.rcac_bytes.size = static_cast<uint16_t>(anchorRCAC.size());
    memcpy(requestOptions.rcac_bytes.bytes, anchorRCAC.data(), anchorRCAC.size());
    requestOptions.ipk_bytes.size = static_cast<uint16_t>(anchorIPK.size());
    memcpy(requestOptions.ipk_bytes.bytes, anchorIPK.data(), anchorIPK.size());

    ::pw::Status status = rpcGetStream.Write(requestOptions);
    if (pw::OkStatus() != status)
    {
        ChipLogError(JointFabric, "PushJFMaterials: Writing to GetStream failed");
        jfMaterialsExpectedRequestId = 0;
        return CHIP_ERROR_SHUT_DOWN;
    }

    ChipLogProgress(JointFabric, "PushJFMaterials: sent ICAC (%u bytes) + RCAC (%u bytes) + IPK (%u bytes) to JFC-B, awaiting ack",
                    static_cast<unsigned>(crossSignedICAC.size()), static_cast<unsigned>(anchorRCAC.size()),
                    static_cast<unsigned>(anchorIPK.size()));

    // Writing the request only queues it; report success only once JFC-B confirms the materials are
    // installed, so callers never treat them as active before JFC-B can actually issue Fabric-A NOCs.
    const bool acked             = jfMaterialsAckCv.wait_for(lock, std::chrono::milliseconds(kCrossSignedICACRpcTimeoutMs),
                                                             [] { return jfMaterialsAckReceived; });
    jfMaterialsExpectedRequestId = 0;
    if (!acked)
    {
        ChipLogError(JointFabric, "PushJFMaterials: timed out waiting for JFC-B installation ack");
        return CHIP_ERROR_TIMEOUT;
    }
    if (!jfMaterialsInstalled)
    {
        ChipLogError(JointFabric, "PushJFMaterials: JFC-B reported JF materials installation failure");
        return CHIP_ERROR_INTERNAL;
    }

    ChipLogProgress(JointFabric, "PushJFMaterials: JFC-B acknowledged JF materials installation");
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabric::ClearJFMaterials()
{
    std::unique_lock<std::mutex> lock(jfMaterialsClearMutex);
    jfMaterialsClearAckReceived = false;
    jfMaterialsCleared          = false;

    // Tag this request with a fresh non-zero id; only the ack echoing it is accepted.
    if (++jfMaterialsClearLastRequestId == 0)
    {
        ++jfMaterialsClearLastRequestId;
    }
    jfMaterialsClearExpectedRequestId = jfMaterialsClearLastRequestId;

    RequestOptions requestOptions{};
    requestOptions.transaction_type = TransactionType::TransactionType_CLEAR_JF_MATERIALS;
    requestOptions.request_id       = jfMaterialsClearExpectedRequestId;
    ::pw::Status status             = rpcGetStream.Write(requestOptions);
    if (pw::OkStatus() != status)
    {
        ChipLogError(JointFabric, "ClearJFMaterials: Writing to GetStream failed");
        jfMaterialsClearExpectedRequestId = 0;
        return CHIP_ERROR_SHUT_DOWN;
    }
    ChipLogProgress(JointFabric, "ClearJFMaterials: sent CLEAR_JF_MATERIALS (request %u) to JFC-B, awaiting ack",
                    static_cast<unsigned>(jfMaterialsClearExpectedRequestId));

    // Writing the request only queues it. Report success only once JFC-B confirms the materials are
    // gone, so the caller keeps the clear pending (and retries) if the stream drops first.
    const bool acked                  = jfMaterialsClearCv.wait_for(lock, std::chrono::milliseconds(kCrossSignedICACRpcTimeoutMs),
                                                                    [] { return jfMaterialsClearAckReceived; });
    jfMaterialsClearExpectedRequestId = 0;
    if (!acked)
    {
        ChipLogError(JointFabric, "ClearJFMaterials: timed out waiting for JFC-B ack");
        return CHIP_ERROR_TIMEOUT;
    }
    if (!jfMaterialsCleared)
    {
        ChipLogError(JointFabric, "ClearJFMaterials: JFC-B reported that clearing the JF materials failed");
        return CHIP_ERROR_INTERNAL;
    }

    ChipLogProgress(JointFabric, "ClearJFMaterials: JFC-B confirmed the JF materials are cleared");
    return CHIP_NO_ERROR;
}

CHIP_ERROR JointFabric::GetNOCForDevice(chip::NodeId deviceNodeId, chip::ByteSpan csr, chip::MutableByteSpan & noc,
                                        chip::MutableByteSpan & icac, chip::MutableByteSpan & rcac, chip::MutableByteSpan & ipk)
{
    // The CSR is copied into the fixed-size csr_bytes array of the RPC request; reject anything that
    // does not fit before touching the buffer.
    VerifyOrReturnError(csr.size() <= sizeof(RequestOptions{}.csr_bytes.bytes), CHIP_ERROR_BUFFER_TOO_SMALL);
    // JFC-B ignores the request id of a request without a CSR, so its failure reply could never be
    // matched and this call would time out. Reject an empty CSR here instead.
    VerifyOrReturnError(!csr.empty(), CHIP_ERROR_INVALID_ARGUMENT);

    std::unique_lock<std::mutex> lock(deviceNOCMutex);
    ::pw::Status status;

    deviceNOCReceived = false;
    deviceNOCStatus   = CHIP_NO_ERROR;

    // Tag this request with a fresh non-zero id; only the response echoing it is accepted.
    if (++deviceNOCLastRequestId == 0)
    {
        deviceNOCLastRequestId = 1;
    }
    deviceNOCExpectedRequestId = deviceNOCLastRequestId;

    // Send the device CSR to JFC-B so it can issue a Fabric-A NOC for migrating the device into Fabric A.
    // No fabric id is transmitted; JFC-B derives it internally from the cross-signed ICAC it holds.
    RequestOptions requestOptions{};
    requestOptions.transaction_type = TransactionType::TransactionType_DEVICE_NOC;
    requestOptions.node_id          = deviceNodeId;
    requestOptions.request_id       = deviceNOCExpectedRequestId;
    requestOptions.csr_bytes.size   = static_cast<uint16_t>(csr.size());
    memcpy(requestOptions.csr_bytes.bytes, csr.data(), csr.size());
    status = rpcGetStream.Write(requestOptions);

    if (pw::OkStatus() != status)
    {
        ChipLogError(JointFabric, "GetNOCForDevice: Writing to GetStream failed");
        deviceNOCExpectedRequestId = 0;
        return CHIP_ERROR_SHUT_DOWN;
    }

    // Wait for the device NOC (plus the JF materials) from JFC-B.
    bool received =
        deviceNOCCv.wait_for(lock, std::chrono::milliseconds(kCrossSignedICACRpcTimeoutMs), [&] { return deviceNOCReceived; });

    // Stop accepting responses for this request on every exit path, so a reply that arrives after a
    // timeout is discarded instead of being returned to the next device's call.
    deviceNOCExpectedRequestId = 0;
    deviceNOCReceived          = false;

    if (!received)
    {
        ChipLogError(JointFabric, "GetNOCForDevice: timed out waiting for DEVICE_NOC request %u",
                     static_cast<unsigned>(deviceNOCLastRequestId));
        return CHIP_ERROR_TIMEOUT;
    }

    // JFC-B answered with a signing error: end the wait with it instead of a timeout.
    ReturnErrorOnFailure(deviceNOCStatus);

    // A success reply must carry the full tuple: the caller writes the RCAC to the device before
    // it uses the ICAC and IPK, so an incomplete reply is rejected before any device write.
    if (deviceNOCSpan.empty() || deviceICACSpan.empty() || deviceRCACSpan.empty() ||
        deviceIPKSpan.size() != Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES)
    {
        ChipLogError(JointFabric, "GetNOCForDevice: incomplete reply (NOC %u, ICAC %u, RCAC %u, IPK %u bytes)",
                     static_cast<unsigned>(deviceNOCSpan.size()), static_cast<unsigned>(deviceICACSpan.size()),
                     static_cast<unsigned>(deviceRCACSpan.size()), static_cast<unsigned>(deviceIPKSpan.size()));
        return CHIP_ERROR_INVALID_MESSAGE_LENGTH;
    }

    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(deviceNOCSpan.data(), deviceNOCSpan.size()), noc));
    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(deviceICACSpan.data(), deviceICACSpan.size()), icac));
    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(deviceRCACSpan.data(), deviceRCACSpan.size()), rcac));
    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(deviceIPKSpan.data(), deviceIPKSpan.size()), ipk));
    return CHIP_NO_ERROR;
}

void JointFabric::CloseStreams()
{
    rpcGetStream.Finish();
}

} // namespace joint_fabric_service
