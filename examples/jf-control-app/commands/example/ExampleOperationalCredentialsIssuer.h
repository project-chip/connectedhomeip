/*
 *
 *    Copyright (c) 2021-2022 Project CHIP Authors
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

/**
 *  @file
 *    This file contains class definition of an example operational certificate
 *    issuer for CHIP devices. The class can be used as a guideline on how to
 *    construct your own certificate issuer. It can also be used in tests and tools
 *    if a specific signing authority is not required.
 *
 *    NOTE: This class stores the encryption key in clear storage. This is not suited
 *          for production use. This should only be used in test tools.
 */

#pragma once

#include "IssuedFabricRecord.h"
#include <controller/OperationalCredentialsDelegate.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/core/CASEAuthTag.h>
#include <lib/core/CHIPError.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>

namespace chip {
namespace CustomCredentialsIssuer {

class DLL_EXPORT ExampleOperationalCredentialsIssuer : public chip::Controller::OperationalCredentialsDelegate
{
public:
    //
    // Constructor to create an instance of this object that vends out operational credentials for a given fabric.
    //
    // An index should be provided to numerically identify this instance relative to others in a multi-fabric deployment. This is
    // needed given the interactions of this object with persistent storage. Consequently, the index is used to scope the entries
    // read/written to/from storage.
    //
    // It is recommended that this index track the fabric index within which this issuer is operating.
    //
    ExampleOperationalCredentialsIssuer(uint32_t index = 0) { mIndex = index; }
    ~ExampleOperationalCredentialsIssuer() override {}

    CHIP_ERROR GenerateNOCChain(const ByteSpan & csrElements, const ByteSpan & csrNonce, const ByteSpan & attestationSignature,
                                const ByteSpan & attestationChallenge, const ByteSpan & DAC, const ByteSpan & PAI,
                                Callback::Callback<chip::Controller::OnNOCChainGeneration> * onCompletion) override;

    CHIP_ERROR SignICAC(const ByteSpan & icaCsr, FabricId anchorFabricId, MutableByteSpan & icac);

    CHIP_ERROR SignNOC(const ByteSpan & icac, const ByteSpan & nocCsr, MutableByteSpan & noc);

    // Issue a Fabric-A NOC for a device being migrated from Fabric B into Fabric A (JCM device
    // onboarding / AddNOC step). The NOC is signed with the anchor intermediate key whose public key
    // is embedded in the cross-signed JF-materials ICAC, embeds the given deviceNodeId, carries no
    // CATs (it does not inherit the CATs of the last pairing), and is returned in CHIP TLV form.
    CHIP_ERROR SignDeviceNOC(const ByteSpan & nocCsr, FabricId anchorFabricId, NodeId deviceNodeId, MutableByteSpan & noc);

    CHIP_ERROR ObtainICACSR(MutableByteSpan & icaCsr);

    // Store the cross-signed anchor ICAC and Fabric-A RCAC received from JFA-A.
    // After this call, the next GenerateNOCChain invocation will produce a NOC
    // signed by the anchor ICAC key (mAnchorIntermediateIssuer) and return the
    // Fabric-A RCAC, enabling devices originally on Fabric B to join Fabric A.
    // The tuple is persisted as one storage record before it is installed in memory. Returns
    // CHIP_NO_ERROR only once both succeeded; on a persistence failure the error is returned and the
    // previous tuple (in memory and in storage) is kept. The result is reported back to JFA-B as
    // the JF_MATERIALS installation acknowledgment.
    CHIP_ERROR SetJFMaterials(chip::ByteSpan icac, chip::ByteSpan rcac, chip::ByteSpan ipk);
    bool HasJFMaterials() const { return mHasJFMaterials; }
    // Discard the JF materials in memory and delete the persisted record. Returns CHIP_NO_ERROR
    // when the record is gone (including when there was none); otherwise the storage error, in
    // which case the record may be restored on the next start. The result is reported back to
    // JFA-B as the CLEAR_JF_MATERIALS acknowledgment.
    CHIP_ERROR ClearJFMaterials();

    // Accessors for the JF materials, so the RPC layer can return them to JFA-B alongside the
    // device NOC during Fabric-B device migration (DEVICE_NOC transaction).
    chip::ByteSpan GetJFMaterialsICAC() const { return chip::ByteSpan(mJFMaterialsICAC, mJFMaterialsICACLen); }
    chip::ByteSpan GetJFMaterialsRCAC() const { return chip::ByteSpan(mJFMaterialsRCAC, mJFMaterialsRCACLen); }
    chip::ByteSpan GetJFMaterialsIPK() const { return chip::ByteSpan(mJFMaterialsIPK, mJFMaterialsIPKLen); }

    // Copies the raw epoch IPK that GenerateNOCChain gives to nodes as the AddNOC IPKValue into `ipk`.
    CHIP_ERROR GetIpkEpochKey(chip::MutableByteSpan & ipk) const;

    // Compressed fabric id of the fabric under which GenerateNOCChain issued the NOC for nodeId
    // (Fabric A when JF materials were in use at issue time, otherwise the local fabric). Returns
    // kUndefinedCompressedFabricId if no NOC was issued for that node by this issuer instance.
    // This captures the fabric decision at NOC issue time, which is what determines where the
    // device's operational identity actually lives.
    CompressedFabricId GetIssuedCompressedFabricId(NodeId nodeId) const { return mIssuedFabric.Get(nodeId); }
    const JointFabric::IssuedFabricRecord & GetIssuedFabricRecord() const { return mIssuedFabric; }

    void SetNodeIdForNextNOCRequest(NodeId nodeId) override
    {
        mNextRequestedNodeId = nodeId;
        mNodeIdRequested     = true;
    }

    void SetMaximallyLargeCertsUsed(bool areMaximallyLargeCertsUsed) { mUseMaximallySizedCerts = areMaximallyLargeCertsUsed; }

    void SetFabricIdForNextNOCRequest(FabricId fabricId) override { mNextFabricId = fabricId; }

    void SetCATValuesForNextNOCRequest(CATValues cats) { mNextCATs = cats; }

    void SetCaseAdminSubjectForNextNOCRequest(NodeId caseAdminSubject) { mNextCaseAdminSubject = caseAdminSubject; }

    /**
     * @brief Initialize the issuer with the keypair in the storage.
     *        If the storage doesn't have one, it'll create one, and it to the storage.
     *
     * @param[in] storage  A reference to the storage, where the keypair is stored.
     *                     The object of ExampleOperationalCredentialsIssuer doesn't hold
     *                     on the reference of storage.
     *
     * @return Returns a CHIP_ERROR on error, CHIP_NO_ERROR otherwise
     **/
    [[deprecated("This class stores the encryption key in clear storage. Don't use it for production code.")]] CHIP_ERROR
    Initialize(PersistentStorageDelegate & storage);

    void SetIssuerId(uint32_t id) { mIssuerId = id; }

    void SetCurrentEpoch(uint32_t epoch) { mNow = epoch; }

    void SetCertificateValidityPeriod(uint32_t validity) { mValidity = validity; }

    /**
     * Generate a random operational node id.
     *
     * @param[out] aNodeId where to place the generated id.
     *
     * On error no guarantees are made about the state of aNodeId.
     */
    static CHIP_ERROR GetRandomOperationalNodeId(NodeId * aNodeId);

    /**
     * This is a utility method that generates a operational certificate chain for the given public key.
     * This method is expected to be called once all the checks (e.g. device attestation, CSR verification etc)
     * have been completed, or not required (e.g. for self trusted devices such as commissioner apps).
     */
    CHIP_ERROR GenerateNOCChainAfterValidation(NodeId nodeId, FabricId fabricId, const CATValues & cats,
                                               const Crypto::P256PublicKey & pubkey, MutableByteSpan & rcac, MutableByteSpan & icac,
                                               MutableByteSpan & noc);

private:
    Crypto::P256Keypair mIssuer;
    Crypto::P256Keypair mIntermediateIssuer;
    Crypto::P256Keypair mAnchorIntermediateIssuer;
    bool mInitialized = false;
    // Set once the three issuer keypairs (mIssuer / mIntermediateIssuer / mAnchorIntermediateIssuer)
    // have been loaded or generated at least once in this process. Used so that a subsequent
    // Initialize() under a different per-identity storage namespace reuses the already-loaded keys
    // (and writes them through to that storage) instead of regenerating fresh keys. This keeps the
    // anchor intermediate key stable across identities, which is required post-JCM because the
    // cross-signed ICAC embeds that key and the Fabric-A controller NOC must be signed with it.
    bool mKeypairsInitialized = false;
    uint32_t mIssuerId        = 1;

    uint32_t mIntermediateIssuerId       = 2;
    uint32_t mAnchorIntermediateIssuerId = 3;
    uint32_t mNow                        = 0;

    // By default, let's set validity to 10 years
    uint32_t mValidity = 365 * 24 * 60 * 60 * 10;

    NodeId mNextAvailableNodeId          = 1;
    PersistentStorageDelegate * mStorage = nullptr;
    bool mUseMaximallySizedCerts         = false;

    NodeId mNextRequestedNodeId  = 1;
    FabricId mNextFabricId       = 1;
    CATValues mNextCATs          = kUndefinedCATs;
    NodeId mNextCaseAdminSubject = kUndefinedNodeId;
    bool mNodeIdRequested        = false;
    uint64_t mIndex              = 0;

    // JF materials received from JFA-A for Fabric-B device migration.
    bool mHasJFMaterials = false;
    uint8_t mJFMaterialsICAC[Credentials::kMaxDERCertLength];
    size_t mJFMaterialsICACLen = 0;
    uint8_t mJFMaterialsRCAC[Credentials::kMaxDERCertLength];
    size_t mJFMaterialsRCACLen = 0;
    uint8_t mJFMaterialsIPK[chip::Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES];
    size_t mJFMaterialsIPKLen = 0;

    // Single-record (TLV) persistence of the JF materials tuple.
    CHIP_ERROR EncodeJFMaterialsRecord(chip::ByteSpan icac, chip::ByteSpan rcac, chip::ByteSpan ipk, chip::MutableByteSpan & out);
    CHIP_ERROR DecodeJFMaterialsRecord(chip::ByteSpan record, chip::ByteSpan & icac, chip::ByteSpan & rcac, chip::ByteSpan & ipk);
    void DeleteLegacyJFMaterialsKeys();

    // Fabric recorded for the most recent NOC issued by GenerateNOCChain (one commissioning at a time).
    JointFabric::IssuedFabricRecord mIssuedFabric;
};

} // namespace CustomCredentialsIssuer
} // namespace chip
