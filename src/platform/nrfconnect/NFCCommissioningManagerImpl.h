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

/**
 *    @file
 *          Provides an implementation of the NFCCommissioningManager singleton object for
 *          nRF Connect SDK platforms.
 *
 *          nRF Connect SDK devices are Matter accessories: this implementation therefore only
 *          supports the Commissionee (NFC Tag) role of the NFC Transport Layer (NTL).
 */

#pragma once

#if defined(CONFIG_CHIP_NFC_BASED_COMMISSIONING_IMPL_CUSTOM) && !defined(EXTERNAL_NFC_COMMISSIONING_MANAGER_IMPL_HEADER)
#error "CHIP_NFC_BASED_COMMISSIONING_IMPL_CUSTOM is enabled but EXTERNAL_NFC_COMMISSIONING_MANAGER_IMPL_HEADER is not defined. "     \
    "Define it in chip_project_config.h."
#endif // CONFIG_CHIP_NFC_BASED_COMMISSIONING_IMPL_CUSTOM && !defined(EXTERNAL_NFC_COMMISSIONING_MANAGER_IMPL_HEADER)

#include <platform/internal/NFCCommissioningManager.h>

#include <transport/raw/NfcApplicationDelegate.h>

#include <lib/core/Global.h>
#include <system/SystemPacketBuffer.h>

#include <nfc_t4t_lib.h>

#include <atomic>
#include <cstdint>

namespace chip {
namespace DeviceLayer {

struct ChipDeviceEvent;

namespace Internal {

/**
 * Concrete implementation of the NFCCommissioningManagerImpl singleton object for nRF Connect SDK platform.
 */
class NFCCommissioningManagerImpl final : public NFCCommissioningManager, private Nfc::NfcApplicationDelegate
{
    // Allow the NFCCommissioningManager interface class to delegate method calls to
    // the implementation methods provided by this class.
    friend NFCCommissioningManager;

public:
    NFCCommissioningManagerImpl() {}

    // ===== Members that implement virtual methods on NfcApplicationDelegate.

    bool CanSendToPeer(const Transport::PeerAddress & address) override;
    CHIP_ERROR SendToNfcTag(const Transport::PeerAddress & address, System::PacketBufferHandle && msgBuf) override;
    void SetNFCBase(Transport::NFCBase * nfcBase) override;

    bool IsServingOnboardingPayload() const
    {
        return mHasOnboardingPayload && mRawIsoDepStarted && !mBlockMatterAidSelection && !mNfcEmulationPausedForFailSafe;
    }

    /**
     * Generates the device's onboarding payload and schedules the start of NFC tag emulation
     * on the Matter thread, so it takes place once the fabric table is loaded.
     */
    CHIP_ERROR ConfigureOnboardingPayload();

    // Maximum size of the NDEF message (URI record) served by the NDEF Tag Application's NDEF
    // file, size of the file's NLEN length header, and total size of the file.
    static constexpr size_t kNdefMessageCapacity = 128;
    static constexpr size_t kNdefFileHeaderSize  = 2;
    static constexpr size_t kNdefFileBufferSize  = kNdefMessageCapacity + kNdefFileHeaderSize;

private:
    // ===== Members that implement the NFCCommissioningManager internal interface.

    CHIP_ERROR _Init();
    void _Shutdown();
    Nfc::NFCReaderTransport * _GetNFCReaderTransport() const { return nullptr; }
    void _SetNFCReaderTransport(Nfc::NFCReaderTransport *) {}

    CHIP_ERROR SetOnboardingPayload(const char * payload, size_t payloadLength);
    void ClearOnboardingPayload();

    /**
     * Platform event handler used to detect when commissioning has completed, so that
     * the NFC tag emulation can be stopped since it is no longer needed.
     */
    static void OnPlatformEvent(const ChipDeviceEvent * event, intptr_t arg);

    /** Stops NFC tag emulation once the device has been successfully commissioned. */
    void HandleCommissioningComplete();

    /** Starts NFC tag emulation if the device has no fabrics yet. Must run after the fabric table is loaded. */
    void StartNfcCommissioning();

    /** Schedules StartNfcCommissioning() on the Matter thread. */
    CHIP_ERROR ScheduleStartNfcCommissioning();

    /** Logs that NFC Matter transport can accept a new session after fail-safe expiry. */
    void HandleFailSafeTimerExpired();

    /** Blocks new Matter AID selection once an NFC PASE session is established. */
    void HandleSecureSessionEstablished(const ChipDeviceEvent * event);

    // Grant header-local singleton accessors access to sInstance.
    friend NFCCommissioningManager & NFCCommissioningMgr();
    friend NFCCommissioningManagerImpl & NFCCommissioningMgrImpl();

    static Global<NFCCommissioningManagerImpl> sInstance;

    static constexpr size_t kMaxApduSize         = 261;
    static constexpr uint8_t kNtlProtocolVersion = 0x01;

    // Applications selectable within our single raw ISO-DEP session (see file header).
    enum class SelectedApplication
    {
        kNone,
        kMatter,
        kNdef,
    };

    // Elementary files selectable under the NDEF Tag Application, once selected.
    enum class SelectedFile
    {
        kNone,
        kCapabilityContainer,
        kNdefFile,
    };

    /** Handle Type 4 Tag (ISO-DEP) event */
    static void OnT4TEvent(void * context, nfc_t4t_event_t event, const uint8_t * data, size_t dataLength, uint32_t flags);

    /**
     * Starts the emulation of a raw ISO-DEP (Type 4 Tag) NFC tag,
     * enabling the device to receive APDU commands from an external NFC reader.
     * Returns CHIP_NO_ERROR if the emulation is already started.
     */
    CHIP_ERROR StartRawIsoDepTagEmulation();

    /** Stops raw ISO-DEP tag emulation without removing the platform event handler. */
    void StopRawIsoDepTagEmulation();

    /** Stops tag emulation while fail-safe rollback is in progress. */
    void PauseNfcTagEmulationForFailSafe();

    /**
     * Returns true when there is no in-flight ISO-DEP/Matter session state.
     * Caller must hold the session mutex.
     */
    bool IsSessionIdle() const;

    /**
     * Handles the event indicating that an NFC polling device (reader) field is present.
     * Typically used to prepare for communication when a reader initiates contact.
     */
    void HandleFieldOn();

    /**
     * Handles the event indicating that the NFC field has been turned off, meaning
     * the polling device (reader) is no longer present or has moved out of range.
     * Used for cleanup or session reset.
     */
    void HandleFieldOff();

    /**
     * Handles an incoming data indication event from the NFC stack.
     * Receives a fragment of APDU data sent from the reader and processes it as part of the command stream.
     *
     * @param data Pointer to the received data buffer.
     * @param dataLength Length of the data buffer in bytes.
     * @param flags Optional NFC stack flags associated with this indication.
     */
    void HandleDataIndication(const uint8_t * data, size_t dataLength, uint32_t flags);

    /**
     * Handles notification from the NFC stack that a previously requested data transmission
     * (to the NFC reader) has been completed.
     */
    void HandleDataTransmitted();

    /**
     * Processes a complete or fragmented APDU command received from the NFC reader,
     * potentially reconstructing multi-part commands and dispatching to appropriate handlers.
     *
     * @param apdu Pointer to the APDU command data.
     * @param apduLength Length of the command data.
     * @param fragmentCount Number of fragments in the current APDU command.
     */
    void ProcessCommandApdu(const uint8_t * apdu, size_t apduLength, size_t fragmentCount);

    /**
     * Handles an APDU SELECT command, determining whether the request is for the Matter AID
     * or the NDEF Tag Application, and updating session state accordingly.
     *
     * @param apdu Pointer to the SELECT command data.
     * @param apduLength Length of the command data.
     */
    void HandleSelectCommand(const uint8_t * apdu, size_t apduLength);

    /**
     * Handles a SELECT command by application identifier (AID), such as selecting
     * the Matter application or NDEF Tag application.
     *
     * @param aid Pointer to the application identifier data.
     * @param aidLength Length of the AID in bytes.
     */
    void HandleSelectByNameCommand(const uint8_t * aid, size_t aidLength);

    /**
     * Handles a SELECT command targeting a specific elementary file by its 2-byte file identifier
     * within the active NFC application.
     *
     * @param fileId Pointer to the file identifier data (2 bytes).
     */
    void HandleSelectByFileIdCommand(const uint8_t * fileId);

    /**
     * Handles the event when the Matter Application Identifier (AID) has been successfully selected
     * in an NFC session; prepares for APDU communication for commissioning.
     */
    void HandleMatterAidSelected();

    /**
     * Handles the selection of the NDEF Tag Application, which serves the onboarding payload.
     * Caller must hold the session mutex.
     */
    void HandleNdefAidSelected();

    /**
     * Rejects a SELECT command of an unrecognized AID and clears application selection.
     * Caller must hold the session mutex.
     */
    void RejectUnrecognizedAid(size_t aidLength);

    /**
     * Handles a READ BINARY APDU command, returning the requested part of the current file
     * (such as the NDEF message or Capability Container) to the NFC reader.
     *
     * @param apdu Pointer to the READ BINARY command data.
     * @param apduLength Length of the command data.
     */
    void HandleReadBinaryCommand(const uint8_t * apdu, size_t apduLength);

    /**
     * Handles a TRANSPORT APDU command, used to transmit Matter protocol messages
     * over NFC, reassembling or transmitting them as needed.
     *
     * @param apdu Pointer to the TRANSPORT command data.
     * @param apduLength Length of the command data.
     */
    void HandleTransportCommand(const uint8_t * apdu, size_t apduLength);

    /**
     * Handles a GET RESPONSE APDU command, allowing the NFC reader to retrieve
     * additional response data from previous commands, if available.
     *
     * @param apdu Pointer to the GET RESPONSE command data.
     * @param apduLength Length of the command data.
     */
    void HandleGetResponseCommand(const uint8_t * apdu, size_t apduLength);

    /**
     * Sends a status response APDU to the NFC reader, containing only status words (SW1, SW2)
     * and no additional data.
     *
     * @param sw1 The first status word byte.
     * @param sw2 The second status word byte.
     */
    void SendStatusResponse(uint8_t sw1, uint8_t sw2);

    /**
     * Sends an APDU response containing a data payload and status words (SW1, SW2) to the NFC reader.
     *
     * @param data Pointer to the response data buffer.
     * @param dataLength Length of the response data.
     * @param sw1 The first status word byte.
     * @param sw2 The second status word byte.
     * @return 0 if successful, otherwise a negative error code.
     */
    int SendDataResponse(const uint8_t * data, size_t dataLength, uint8_t sw1, uint8_t sw2);

    /**
     * Sends a chunk (up to 'le' bytes) of the currently buffered outgoing Matter message
     * to the NFC reader, used to support large message transfers with response chaining.
     *
     * @param le The maximum number of bytes to send in this chunk.
     * @return 0 if successful, otherwise a negative error code. On failure the message stays buffered.
     */
    int SendOutgoingMessageChunk(size_t le);

    /**
     * Resets all session state and internal buffers for the NFC commissioning manager,
     * preparing for a new reader session or to recover from errors.
     *
     * @param notifyAborted  If true, notify the Matter stack when an active Matter session is aborted.
     */
    void ResetSession(bool notifyAborted = false);

    /**
     * Resets session state. Caller must hold the session mutex.
     *
     * @param notifyAborted  If true, notify the Matter stack when an active Matter session is aborted.
     */
    void ResetSessionState(bool notifyAborted = false);

    /**
     * Schedules a call to NFCBase::OnNfcTagError() on the Matter thread.
     */
    void ScheduleNfcTagError(Transport::NFCBase * nfcBase, const Transport::PeerAddress & peerAddress);

    /**
     * Delivers a fully reassembled incoming Matter message, received via NFC,
     * to the Matter application layer for processing.
     */
    void DeliverIncomingMessage();

    /**
     * Rejects an unsupported SELECT command and clears application/file selection.
     * Caller must hold the session mutex.
     */
    void RejectUnsupportedSelect(uint8_t p1, uint8_t p2);

    // ===== Members for internal use

    Transport::NFCBase * mNFCBase            = nullptr;
    std::atomic<bool> mRawIsoDepStarted      = false;
    SelectedApplication mSelectedApplication = SelectedApplication::kNone;
    SelectedFile mSelectedFile               = SelectedFile::kNone;
    size_t mPendingResponseLe                = 0;
    Transport::PeerAddress mPeerAddress      = Transport::PeerAddress::NFC();
    // Separate RX and TX buffers so a Matter-thread response cannot overwrite a partially reassembled command APDU.
    uint8_t mRxApduBuffer[kMaxApduSize];
    uint8_t mTxApduBuffer[kMaxApduSize];
    // True while the reader's current C-APDU is waiting for an R-APDU (including deferred poll/GET RESPONSE).
    bool mApduResponsePending = false;

    // Command APDU being reassembled in mRxApduBuffer from ISO-DEP fragments.
    struct CommandApduReassembly
    {
        size_t length        = 0;
        size_t fragmentCount = 0;
        // Set when the command APDU exceeds mRxApduBuffer: its remaining fragments are dropped.
        bool overflow = false;
    };

    // Matter message being received in TRANSPORT commands.
    struct IncomingMessage
    {
        // Holds the received part of the message.
        System::PacketBufferHandle message;
        uint16_t expectedLength = 0;
    };

    // Matter message being sent in TRANSPORT and GET RESPONSE responses.
    struct OutgoingMessage
    {
        // Holds the part of the message that has not been sent yet.
        System::PacketBufferHandle message;
        // Set while the rest of the message waits for GET RESPONSE.
        bool continuationPending = false;
    };

    CommandApduReassembly mRxApdu;
    IncomingMessage mIncoming;
    OutgoingMessage mOutgoing;

    // NDEF Tag Application's NDEF file contents: a 2-byte big-endian NLEN header (mNdefFileBuffer[0..1])
    // followed by the NDEF message itself, kept contiguous to simplify offset-based READ BINARY
    // handling. NLEN == 0 (the power-up default) is a valid empty-file state per the NFC Forum Type
    // 4 Tag specification.
    uint8_t mNdefFileBuffer[kNdefFileBufferSize] = { 0x00, 0x00 };
    size_t mNdefFileLength                       = kNdefFileHeaderSize;
    std::atomic<bool> mHasOnboardingPayload      = false;

    // Incremented whenever the session state is reset, so that incoming messages queued for the Matter
    // thread by an earlier NFC activation can be discarded. Protected by the session mutex.
    uint32_t mSessionGeneration = 0;

    // Session generation of the last message passed to the Matter stack. ISO-DEP is half-duplex, so a reply always
    // answers that message: SendToNfcTag() rejects the reply if the session was reset since. Protected by the session mutex.
    uint32_t mDeliveredGeneration = 0;

    // Set once an incoming message has been fully reassembled and handed off to the Matter stack.
    bool mAwaitingApplicationResponse = false;

    // While set, NDEF reads and new Matter AID selections are rejected, and the
    // onboarding payload is cleared, so a second NFC tap cannot restart commissioning
    // during fail-safe rollback. Atomic, as it is accessed from both the Matter and NFC threads.
    std::atomic<bool> mBlockMatterAidSelection = false;

    // Set when tag emulation is stopped during fail-safe rollback. While set, NFC callbacks
    // queued before the stop neither change the session nor answer the reader, to avoid
    // corrupting the NFC platform ring buffer on re-tap.
    // Atomic, as it is accessed from both the Matter and NFC threads.
    std::atomic<bool> mNfcEmulationPausedForFailSafe = false;
};

/**
 * Returns a reference to the public interface of the NFCCommissioningManager singleton object.
 *
 * Internal components should use this to access features of the NFCCommissioningManager object
 * that are common to all platforms.
 */
inline NFCCommissioningManager & NFCCommissioningMgr()
{
    return NFCCommissioningManagerImpl::sInstance.get();
}

/**
 * Returns the platform-specific implementation of the NFCCommissioningManager singleton object.
 *
 * Internal components can use this to gain access to features of the NFCCommissioningManager
 * that are specific to nRF Connect SDK platforms.
 */
inline NFCCommissioningManagerImpl & NFCCommissioningMgrImpl()
{
    return NFCCommissioningManagerImpl::sInstance.get();
}

} // namespace Internal
} // namespace DeviceLayer
} // namespace chip
