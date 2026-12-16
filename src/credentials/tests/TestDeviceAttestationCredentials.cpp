/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

#include <pw_unit_test/framework.h>

#include <crypto/CHIPCryptoPAL.h>

#include <app/tests/suites/credentials/TestHarnessDACProvider.h>
#include <credentials/CHIPCert.h>
#include <credentials/CertificationDeclaration.h>
#include <credentials/DeviceAttestationCredsProvider.h>
#include <credentials/attestation_verifier/DefaultDeviceAttestationVerifier.h>
#include <credentials/attestation_verifier/DeviceAttestationVerifier.h>
#include <credentials/attestation_verifier/TestDACRevocationDelegateImpl.h>
#include <credentials/attestation_verifier/TestPAAStore.h>
#include <credentials/examples/DeviceAttestationCredsExample.h>
#include <credentials/examples/ExampleDACs.h>
#include <credentials/examples/ExamplePAI.h>

#include <lib/core/CHIPError.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/Span.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include "CHIPAttCert_test_vectors.h"

#include <crypto/tests/DacValidationExplicitVectors.h>

#include <sstream>

using namespace chip;
using namespace chip::Crypto;
using namespace chip::Credentials;

namespace {

// Example Credentials impl uses development certs.
static const ByteSpan kExpectedDacPublicKey = DevelopmentCerts::kDacPublicKey;
static const ByteSpan kExpectedPaiPublicKey = DevelopmentCerts::kPaiPublicKey;

} // namespace

struct TestDeviceAttestationCredentials : public ::testing::Test
{
    static void SetUpTestSuite() { ASSERT_EQ(chip::Platform::MemoryInit(), CHIP_NO_ERROR); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }
};

TEST_F(TestDeviceAttestationCredentials, TestDACProvidersExample_Providers)
{
    uint8_t der_cert_buf[kMaxDERCertLength];
    MutableByteSpan der_cert_span(der_cert_buf);

    // Make sure default provider exists and is not implemented on at least one method
    DeviceAttestationCredentialsProvider * default_provider = GetDeviceAttestationCredentialsProvider();
    ASSERT_NE(default_provider, nullptr);

    CHIP_ERROR err = default_provider->GetDeviceAttestationCert(der_cert_span);
    EXPECT_EQ(err, CHIP_ERROR_NOT_IMPLEMENTED);

    // Replace default provider with example provider
    DeviceAttestationCredentialsProvider * example_dac_provider = Examples::GetExampleDACProvider();
    ASSERT_NE(example_dac_provider, nullptr);
    EXPECT_NE(default_provider, example_dac_provider);

    SetDeviceAttestationCredentialsProvider(example_dac_provider);
    default_provider = GetDeviceAttestationCredentialsProvider();
    EXPECT_EQ(default_provider, example_dac_provider);

    // Make sure DAC is what we expect, by validating public key
    memset(der_cert_span.data(), 0, der_cert_span.size());
    err = example_dac_provider->GetDeviceAttestationCert(der_cert_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    P256PublicKey dac_public_key;
    err = ExtractPubkeyFromX509Cert(der_cert_span, dac_public_key);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(dac_public_key.Length(), kExpectedDacPublicKey.size());
    EXPECT_EQ(0, memcmp(dac_public_key.ConstBytes(), kExpectedDacPublicKey.data(), kExpectedDacPublicKey.size()));

    // Make sure PAI is what we expect, by validating public key
    der_cert_span = MutableByteSpan{ der_cert_span };
    memset(der_cert_span.data(), 0, der_cert_span.size());
    err = example_dac_provider->GetProductAttestationIntermediateCert(der_cert_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    P256PublicKey pai_public_key;
    err = ExtractPubkeyFromX509Cert(der_cert_span, pai_public_key);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(pai_public_key.Length(), kExpectedPaiPublicKey.size());
    EXPECT_EQ(0, memcmp(pai_public_key.ConstBytes(), kExpectedPaiPublicKey.data(), kExpectedPaiPublicKey.size()));

    // Check for CD presence
    uint8_t other_data_buf[kMaxCMSSignedCDMessage];
    MutableByteSpan other_data_span(other_data_buf);
    memset(other_data_span.data(), 0, other_data_span.size());

    err = example_dac_provider->GetCertificationDeclaration(other_data_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_GT(other_data_span.size(), 0u);
    EXPECT_NE(other_data_span.data()[0], 0);

    // Check for firmware information presence
    other_data_span = MutableByteSpan{ other_data_buf };
    memset(other_data_span.data(), 0, other_data_span.size());

    err = example_dac_provider->GetFirmwareInformation(other_data_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(other_data_span.size(), 0u);
    EXPECT_FALSE(example_dac_provider->HasRequiredPqcCredentials());
    auto profileSupport = example_dac_provider->GetDeviceAttestationProfileSupport();
    EXPECT_EQ(profileSupport.PAASupportedProfiles.Raw(),
              BitMask<DeviceAttestationCertProfileBitmap>(DeviceAttestationCertProfileBitmap::kSupportsEcdsaMatterLegacy).Raw());
    EXPECT_EQ(profileSupport.PAISupportedProfiles.Raw(), profileSupport.PAASupportedProfiles.Raw());
    EXPECT_EQ(profileSupport.DACSupportedProfiles.Raw(), profileSupport.PAASupportedProfiles.Raw());
}

TEST_F(TestDeviceAttestationCredentials, TestDACProvidersExample_Signature)
{
    constexpr uint8_t kExampleMessage[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x12,
                                            0x13, 0x14, 0x15, 0x16, 0x17, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25,
                                            0x26, 0x27, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37 };

    DeviceAttestationCredentialsProvider * example_dac_provider = Examples::GetExampleDACProvider();
    ASSERT_NE(example_dac_provider, nullptr);

    // Sign using the example attestation private key
    P256ECDSASignature da_signature;
    MutableByteSpan out_sig_span(da_signature.Bytes(), da_signature.Capacity());
    CHIP_ERROR err = example_dac_provider->SignWithDeviceAttestationKey(ByteSpan{ kExampleMessage }, out_sig_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    EXPECT_EQ(out_sig_span.size(), kP256_ECDSA_Signature_Length_Raw);
    EXPECT_SUCCESS(da_signature.SetLength(out_sig_span.size()));

    // Get DAC from the provider
    uint8_t dac_cert_buf[kMaxDERCertLength];
    MutableByteSpan dac_cert_span(dac_cert_buf);

    memset(dac_cert_span.data(), 0, dac_cert_span.size());
    err = example_dac_provider->GetDeviceAttestationCert(dac_cert_span);
    EXPECT_EQ(err, CHIP_NO_ERROR);

    // Extract public key from DAC, prior to signature verification
    P256PublicKey dac_public_key;
    err = ExtractPubkeyFromX509Cert(dac_cert_span, dac_public_key);
    EXPECT_EQ(err, CHIP_NO_ERROR);
    EXPECT_EQ(dac_public_key.Length(), kExpectedDacPublicKey.size());
    EXPECT_EQ(memcmp(dac_public_key.ConstBytes(), kExpectedDacPublicKey.data(), kExpectedDacPublicKey.size()), 0);

    // Verify round trip signature
    err = dac_public_key.ECDSA_validate_msg_signature(&kExampleMessage[0], sizeof(kExampleMessage), da_signature);
    EXPECT_EQ(err, CHIP_NO_ERROR);
}

TEST_F(TestDeviceAttestationCredentials, TestHarnessDACProviderDetectsProfileSpecificDocuments)
{
    using chip::Credentials::DeviceAttestationCertProfile;
    using chip::Credentials::DeviceAttestationDocumentType;
    using chip::Credentials::Examples::TestHarnessDACProvider;
    using chip::Credentials::Examples::TestHarnessDACProviderData;

    constexpr uint8_t kLegacyDac[] = { 0x01, 0x02, 0x03 };
    constexpr uint8_t kPqcDac44[]  = { 0x11, 0x12, 0x13, 0x14 };
    constexpr uint8_t kPqcDac65[]  = { 0x21, 0x22, 0x23, 0x24, 0x25 };
    constexpr uint8_t kLegacyPai[] = { 0x31, 0x32 };
    constexpr uint8_t kPqcPai44[]  = { 0x41, 0x42, 0x43 };
    constexpr uint8_t kPqcPai65[]  = { 0x51, 0x52, 0x53, 0x54 };
    constexpr uint8_t kLegacyCd[]  = { 0x61 };

    TestHarnessDACProviderData data;
    data.dacCert.SetValue(ByteSpan(kLegacyDac, sizeof(kLegacyDac)));
    data.pqcDacCertMlDsa44.SetValue(ByteSpan(kPqcDac44, sizeof(kPqcDac44)));
    data.pqcDacCertMlDsa65.SetValue(ByteSpan(kPqcDac65, sizeof(kPqcDac65)));
    data.paiCert.SetValue(ByteSpan(kLegacyPai, sizeof(kLegacyPai)));
    data.pqcPaiCertMlDsa44.SetValue(ByteSpan(kPqcPai44, sizeof(kPqcPai44)));
    data.pqcPaiCertMlDsa65.SetValue(ByteSpan(kPqcPai65, sizeof(kPqcPai65)));
    data.certificationDeclaration.SetValue(ByteSpan(kLegacyCd, sizeof(kLegacyCd)));

    TestHarnessDACProvider nonPqcProvider;
    EXPECT_FALSE(nonPqcProvider.HasRequiredPqcCredentials());

    auto nonPqcSupport = nonPqcProvider.GetDeviceAttestationProfileSupport();
    EXPECT_EQ(nonPqcSupport.DACSupportedProfiles.Raw(),
              BitMask<Credentials::DeviceAttestationCertProfileBitmap>(
                  Credentials::DeviceAttestationCertProfileBitmap::kSupportsEcdsaMatterLegacy)
                  .Raw());
    EXPECT_EQ(nonPqcSupport.PAISupportedProfiles.Raw(), nonPqcSupport.DACSupportedProfiles.Raw());

    uint8_t buffer[32];
    MutableByteSpan span(buffer);
    EXPECT_EQ(nonPqcProvider.GetDeviceAttestationCertForProfile(DeviceAttestationCertProfile::kMlDsa44, span),
              CHIP_ERROR_NOT_IMPLEMENTED);
    EXPECT_EQ(nonPqcProvider.GetProductAttestationIntermediateCertForProfile(DeviceAttestationCertProfile::kMlDsa65, span),
              CHIP_ERROR_NOT_IMPLEMENTED);
    TestHarnessDACProvider pqcProvider;
    // The default credentials remain legacy-only until PQC issuer documents are loaded.
    EXPECT_FALSE(pqcProvider.HasRequiredPqcCredentials());
    pqcProvider.Init(data);
    EXPECT_TRUE(pqcProvider.HasRequiredPqcCredentials());

    auto pqcSupport = pqcProvider.GetDeviceAttestationProfileSupport();
    EXPECT_EQ(pqcSupport.PAASupportedProfiles.Raw(),
              BitMask<Credentials::DeviceAttestationCertProfileBitmap>(
                  Credentials::DeviceAttestationCertProfileBitmap::kSupportsEcdsaMatterLegacy,
                  Credentials::DeviceAttestationCertProfileBitmap::kSupportsMlDsa44,
                  Credentials::DeviceAttestationCertProfileBitmap::kSupportsMlDsa65)
                  .Raw());
    EXPECT_EQ(pqcSupport.PAISupportedProfiles.Raw(), pqcSupport.PAASupportedProfiles.Raw());
    EXPECT_EQ(pqcSupport.DACSupportedProfiles.Raw(), nonPqcSupport.DACSupportedProfiles.Raw());
    EXPECT_EQ(pqcProvider.GetPreferredDeviceAttestationChainProfile(), DeviceAttestationCertProfile::kMlDsa65);

    span = MutableByteSpan(buffer);
    ASSERT_EQ(pqcProvider.GetDeviceAttestationCertForProfile(DeviceAttestationCertProfile::kMlDsa44, span), CHIP_NO_ERROR);
    EXPECT_EQ(span.size(), sizeof(kPqcDac44));
    EXPECT_EQ(0, memcmp(span.data(), kPqcDac44, sizeof(kPqcDac44)));

    span = MutableByteSpan(buffer);
    ASSERT_EQ(pqcProvider.GetProductAttestationIntermediateCertForProfile(DeviceAttestationCertProfile::kMlDsa65, span),
              CHIP_NO_ERROR);
    EXPECT_EQ(span.size(), sizeof(kPqcPai65));
    EXPECT_EQ(0, memcmp(span.data(), kPqcPai65, sizeof(kPqcPai65)));

    span = MutableByteSpan(buffer);
    ASSERT_EQ(pqcProvider.GetCertificationDeclaration(span), CHIP_NO_ERROR);
    EXPECT_EQ(span.size(), sizeof(kLegacyCd));
    EXPECT_EQ(0, memcmp(span.data(), kLegacyCd, sizeof(kLegacyCd)));

    uint8_t segmentBuffer[2];
    MutableByteSpan segmentSpan(segmentBuffer);
    size_t documentSize = 0;
    ASSERT_EQ(pqcProvider.GetDeviceAttestationDocumentSegment(DeviceAttestationDocumentType::kDACCertificate,
                                                              DeviceAttestationCertProfile::kMlDsa44, 1, segmentSpan, documentSize),
              CHIP_NO_ERROR);
    EXPECT_EQ(documentSize, sizeof(kPqcDac44));
    EXPECT_EQ(segmentSpan.size(), sizeof(segmentBuffer));
    EXPECT_EQ(0, memcmp(segmentSpan.data(), kPqcDac44 + 1, sizeof(segmentBuffer)));

    constexpr uint8_t kMessageToSign[] = { 0x01, 0x02, 0x03 };
    uint8_t signatureBuffer[Crypto::kP256_ECDSA_Signature_Length_Raw];
    MutableByteSpan signatureSpan(signatureBuffer);

    // Retrieving a profile-specific DAC must not change the key used by the legacy signing API.
    span = MutableByteSpan(buffer);
    ASSERT_EQ(pqcProvider.GetDeviceAttestationCertForProfile(DeviceAttestationCertProfile::kMlDsa44, span), CHIP_NO_ERROR);
    EXPECT_EQ(pqcProvider.SignWithDeviceAttestationKey(ByteSpan(kMessageToSign), signatureSpan), CHIP_NO_ERROR);
}

TEST_F(TestDeviceAttestationCredentials, TestHarnessDACProviderRejectsUnknownEnums)
{
    using namespace chip::Credentials;
    Examples::TestHarnessDACProvider provider;
    uint8_t buffer[32];
    MutableByteSpan span(buffer);
    size_t documentSize = 0;

    // Generated unknown sentinels do not identify a stored chain or a certificate document.
    EXPECT_EQ(provider.GetDeviceAttestationCertForProfile(DeviceAttestationCertProfile::kUnknownEnumValue, span),
              CHIP_ERROR_NOT_IMPLEMENTED);
    EXPECT_EQ(provider.GetProductAttestationIntermediateCertForProfile(DeviceAttestationCertProfile::kUnknownEnumValue, span),
              CHIP_ERROR_NOT_IMPLEMENTED);
    EXPECT_EQ(provider.GetDeviceAttestationDocumentSegment(DeviceAttestationDocumentType::kUnknownEnumValue,
                                                           DeviceAttestationCertProfile::kEcdsaMatterLegacy, 0, span, documentSize),
              CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(provider.GetDeviceAttestationDocumentSegment(DeviceAttestationDocumentType::kDACCertificate,
                                                           DeviceAttestationCertProfile::kUnknownEnumValue, 0, span, documentSize),
              CHIP_ERROR_NOT_IMPLEMENTED);
}

TEST_F(TestDeviceAttestationCredentials, ExactChainSegmentSelection)
{
    using namespace chip::Credentials::Examples;
    using Profile             = DeviceAttestationCertProfile;
    constexpr uint8_t dac44[] = { 0x11, 0x12 };
    constexpr uint8_t pai44[] = { 0x21, 0x22 };
    constexpr uint8_t dac65[] = { 0x31, 0x32 };
    constexpr uint8_t pai65[] = { 0x41, 0x42 };
    for (auto paiProfile : { Profile::kEcdsaMatterLegacy, Profile::kMlDsa44, Profile::kMlDsa65 })
    {
        TestHarnessDACProviderData data;
        data.pqcDacCertMlDsa44.SetValue(ByteSpan(dac44));
        data.pqcPaiCertMlDsa44.SetValue(ByteSpan(pai44));
        data.pqcDacCertMlDsa65.SetValue(ByteSpan(dac65));
        data.pqcPaiCertMlDsa65.SetValue(ByteSpan(pai65));
        data.paiProfileMlDsa44 = paiProfile == Profile::kMlDsa65 ? Profile::kMlDsa44 : paiProfile;
        data.paiProfileMlDsa65 = paiProfile;
        TestHarnessDACProvider provider;
        provider.Init(data);
        for (auto paa : { Profile::kMlDsa65, Profile::kMlDsa44, Profile::kMlDsa65 })
        {
            DeviceAttestationChainProfile chain;
            chain.PAACrypto = paa;
            chain.PAICrypto = paa == Profile::kMlDsa65 ? paiProfile : data.paiProfileMlDsa44;
            for (auto type : { DeviceAttestationDocumentType::kDACCertificate, DeviceAttestationDocumentType::kPAICertificate })
            {
                uint8_t buffer[1];
                MutableByteSpan segment(buffer);
                size_t totalSize = 0;
                ASSERT_EQ(provider.GetDeviceAttestationDocumentSegmentForChain(type, chain, 1, segment, totalSize), CHIP_NO_ERROR);
                EXPECT_EQ(totalSize, 2u);
                const uint8_t expected = type == DeviceAttestationDocumentType::kDACCertificate
                    ? (paa == Profile::kMlDsa65 ? dac65[1] : dac44[1])
                    : (paa == Profile::kMlDsa65 ? pai65[1] : pai44[1]);
                EXPECT_EQ(segment[0], expected);
            }
        }
        // A different PAI algorithm must not select a chain solely by its PAA.
        DeviceAttestationChainProfile absent;
        absent.PAACrypto = Profile::kMlDsa65;
        absent.PAICrypto = paiProfile == Profile::kMlDsa44 ? Profile::kEcdsaMatterLegacy : Profile::kMlDsa44;
        uint8_t buffer[600];
        MutableByteSpan segment(buffer);
        size_t totalSize = 0;
        EXPECT_EQ(provider.GetDeviceAttestationDocumentSegmentForChain(DeviceAttestationDocumentType::kDACCertificate, absent, 0,
                                                                       segment, totalSize),
                  CHIP_ERROR_NOT_FOUND);
        DeviceAttestationChainProfile legacy;
        ASSERT_EQ(provider.DeviceAttestationCredentialsProvider::GetDeviceAttestationDocumentSegmentForChain(
                      DeviceAttestationDocumentType::kDACCertificate, legacy, 0, segment, totalSize),
                  CHIP_NO_ERROR);
        EXPECT_TRUE(segment.data_equal(DevelopmentCerts::kDacCert));
        EXPECT_EQ(provider.DeviceAttestationCredentialsProvider::GetDeviceAttestationDocumentSegmentForChain(
                      DeviceAttestationDocumentType::kDACCertificate, absent, 0, segment, totalSize),
                  CHIP_ERROR_NOT_FOUND);

        data.pqcDacCertMlDsa65.ClearValue();
        provider.Init(data);
        DeviceAttestationChainProfile incomplete;
        incomplete.PAACrypto = Profile::kMlDsa65;
        incomplete.PAICrypto = paiProfile;
        EXPECT_EQ(provider.GetDeviceAttestationDocumentSegmentForChain(DeviceAttestationDocumentType::kPAICertificate, incomplete,
                                                                       0, segment, totalSize),
                  CHIP_ERROR_NOT_FOUND);
    }
}

TEST_F(TestDeviceAttestationCredentials, TestMixedChainSelection)
{
    using namespace chip::Credentials::Examples;
    using Profile              = DeviceAttestationCertProfile;
    constexpr uint8_t kDac44[] = { 0x11, 0x12, 0x13 };
    constexpr uint8_t kPai44[] = { 0x21, 0x22, 0x23 };
    constexpr uint8_t kDac65[] = { 0x31, 0x32, 0x33 };
    constexpr uint8_t kPai65[] = { 0x41, 0x42, 0x43 };
    TestHarnessDACProviderData data;
    data.paiProfileMlDsa44 = Profile::kEcdsaMatterLegacy;
    data.paiProfileMlDsa65 = Profile::kEcdsaMatterLegacy;
    data.pqcDacCertMlDsa44.SetValue(ByteSpan(kDac44));
    data.pqcPaiCertMlDsa44.SetValue(ByteSpan(kPai44));
    data.pqcDacCertMlDsa65.SetValue(ByteSpan(kDac65));
    TestHarnessDACProvider provider;
    provider.Init(data);

    // An incomplete stronger chain must not displace a complete pair.
    EXPECT_EQ(provider.GetPreferredDeviceAttestationChainProfile(), Profile::kMlDsa44);
    EXPECT_FALSE(provider.GetDeviceAttestationProfileSupport().PAASupportedProfiles.HasAll(
        DeviceAttestationCertProfileBitmap::kSupportsMlDsa65));
    data.pqcPaiCertMlDsa65.SetValue(ByteSpan(kPai65));
    provider.Init(data);
    const auto selected = provider.GetPreferredDeviceAttestationChainProfile();
    EXPECT_EQ(selected, Profile::kMlDsa65);
    const auto profiles = provider.GetDeviceAttestationProfileSupport();
    EXPECT_EQ(profiles.PAISupportedProfiles.Raw(),
              BitMask<DeviceAttestationCertProfileBitmap>(DeviceAttestationCertProfileBitmap::kSupportsEcdsaMatterLegacy).Raw());
    EXPECT_EQ(profiles.DACSupportedProfiles.Raw(), profiles.PAISupportedProfiles.Raw());
    EXPECT_TRUE(provider.HasRequiredPqcCredentials());

    for (auto type : { DeviceAttestationDocumentType::kDACCertificate, DeviceAttestationDocumentType::kPAICertificate })
    {
        const ByteSpan expected = type == DeviceAttestationDocumentType::kDACCertificate ? ByteSpan(kDac65) : ByteSpan(kPai65);
        for (size_t offset = 0; offset < expected.size(); ++offset)
        {
            uint8_t buffer[1];
            MutableByteSpan segment(buffer);
            size_t documentSize = 0;
            ASSERT_EQ(provider.GetDeviceAttestationDocumentSegment(type, selected, offset, segment, documentSize), CHIP_NO_ERROR);
            EXPECT_EQ(documentSize, expected.size());
            ASSERT_EQ(segment.size(), 1u);
            EXPECT_EQ(segment[0], expected[offset]);
        }
    }

    constexpr uint8_t kMessage[] = { 1, 2, 3 };
    P256ECDSASignature signature;
    MutableByteSpan signatureSpan(signature.Bytes(), signature.Capacity());
    ASSERT_EQ(provider.SignWithDeviceAttestationKey(ByteSpan(kMessage), signatureSpan), CHIP_NO_ERROR);
    ASSERT_EQ(signatureSpan.size(), kP256_ECDSA_Signature_Length_Raw);
    ASSERT_EQ(signature.SetLength(signatureSpan.size()), CHIP_NO_ERROR);
    P256PublicKey publicKey;
    ASSERT_EQ(ExtractPubkeyFromX509Cert(DevelopmentCerts::kDacCert, publicKey), CHIP_NO_ERROR);
    EXPECT_EQ(publicKey.ECDSA_validate_msg_signature(kMessage, sizeof(kMessage), signature), CHIP_NO_ERROR);

    data.pqcDacCertMlDsa44.ClearValue();
    data.pqcDacCertMlDsa65.ClearValue();
    provider.Init(data);
    EXPECT_EQ(provider.GetPreferredDeviceAttestationChainProfile(), Profile::kEcdsaMatterLegacy);
    EXPECT_FALSE(provider.HasRequiredPqcCredentials());
}

TEST_F(TestDeviceAttestationCredentials, TestJsonIssuerProfilesAreIndependent)
{
    using namespace chip::Credentials::Examples;
    struct IssuerProfiles
    {
        const char * suffix;
        unsigned paiProfile;
        uint8_t expectedPaaMask;
        uint8_t expectedPaiMask;
        DeviceAttestationCertProfile chain;
    };
    // Expected masks include the separate legacy chain supplied by default.
    const IssuerProfiles cases[] = {
        { "44", 0, 0x3, 0x1, DeviceAttestationCertProfile::kMlDsa44 },
        { "44", 1, 0x3, 0x3, DeviceAttestationCertProfile::kMlDsa44 },
        { "44", 2, 0x3, 0x5, DeviceAttestationCertProfile::kMlDsa44 },
        { "65", 0, 0x5, 0x1, DeviceAttestationCertProfile::kMlDsa65 },
        { "65", 1, 0x5, 0x3, DeviceAttestationCertProfile::kMlDsa65 },
        { "65", 2, 0x5, 0x5, DeviceAttestationCertProfile::kMlDsa65 },
    };
    for (const auto & testCase : cases)
    {
        std::stringstream json;
        // Opaque document bytes exercise JSON provisioning and metadata, not certificate validation.
        json << "{\"pai_cert_ml_dsa_" << testCase.suffix << "\":\"010203\","
             << "\"dac_cert_ml_dsa_" << testCase.suffix << "\":\"040506\","
             << "\"pai_profile_ml_dsa_" << testCase.suffix << "\":" << testCase.paiProfile << "}";
        ASSERT_TRUE(json.good());

        TestHarnessDACProvider provider;
        ASSERT_EQ(provider.Init(json), CHIP_NO_ERROR);
        const auto profiles = provider.GetDeviceAttestationProfileSupport();
        EXPECT_EQ(profiles.PAASupportedProfiles.Raw(), testCase.expectedPaaMask);
        EXPECT_EQ(profiles.PAISupportedProfiles.Raw(), testCase.expectedPaiMask);
        EXPECT_EQ(profiles.DACSupportedProfiles.Raw(), 0x1);
        EXPECT_TRUE(provider.HasRequiredPqcCredentials());
        EXPECT_EQ(provider.GetPreferredDeviceAttestationChainProfile(), testCase.chain);

        // Replacing the inventory with legacy credentials must clear PQC capability and selection.
        std::istringstream legacyJson("{}");
        ASSERT_EQ(provider.Init(legacyJson), CHIP_NO_ERROR);
        const auto legacyProfiles = provider.GetDeviceAttestationProfileSupport();
        EXPECT_EQ(legacyProfiles.PAASupportedProfiles.Raw(), 0x1);
        EXPECT_EQ(legacyProfiles.PAISupportedProfiles.Raw(), 0x1);
        EXPECT_EQ(legacyProfiles.DACSupportedProfiles.Raw(), 0x1);
        EXPECT_FALSE(provider.HasRequiredPqcCredentials());
        EXPECT_EQ(provider.GetPreferredDeviceAttestationChainProfile(), DeviceAttestationCertProfile::kEcdsaMatterLegacy);
    }
}

TEST_F(TestDeviceAttestationCredentials, TestJsonRejectsInvalidIssuerProfiles)
{
    using namespace chip::Credentials::Examples;
    for (const char * suffix : { "44", "65" })
    {
        // Only integer enumerators 0, 1 and 2 are valid. In particular, 258 must
        // not truncate to ML-DSA-65, and the generated unknown sentinel (3) is invalid.
        for (const char * invalidValue : { "3", "7", "255", "258", "4294967296", "-1", "1.5", "true", "null", "\"2\"", "[]", "{}" })
        {
            TestHarnessDACProvider provider;
            std::istringstream validJson(R"({"pai_cert_ml_dsa_65":"010203", "dac_cert_ml_dsa_65":"040506",
                                              "pai_profile_ml_dsa_65":0})");
            ASSERT_EQ(provider.Init(validJson), CHIP_NO_ERROR);
            const auto originalProfiles = provider.GetDeviceAttestationProfileSupport();

            std::stringstream invalidJson;
            invalidJson << R"({"pai_cert_ml_dsa_65":"aabbcc", "dac_cert_ml_dsa_65":"ddeeff", "pai_profile_ml_dsa_)" << suffix
                        << "\":" << invalidValue << "}";
            EXPECT_EQ(provider.Init(invalidJson), CHIP_ERROR_INVALID_ARGUMENT);
            const auto profiles = provider.GetDeviceAttestationProfileSupport();
            EXPECT_EQ(profiles.PAASupportedProfiles, originalProfiles.PAASupportedProfiles);
            EXPECT_EQ(profiles.PAISupportedProfiles, originalProfiles.PAISupportedProfiles);
            EXPECT_EQ(profiles.DACSupportedProfiles, originalProfiles.DACSupportedProfiles);
            EXPECT_EQ(provider.GetPreferredDeviceAttestationChainProfile(), DeviceAttestationCertProfile::kMlDsa65);

            uint8_t buffer[3];
            MutableByteSpan document(buffer);
            ASSERT_EQ(provider.GetDeviceAttestationCertForProfile(DeviceAttestationCertProfile::kMlDsa65, document), CHIP_NO_ERROR);
            constexpr uint8_t kExpectedDac[] = { 4, 5, 6 };
            EXPECT_TRUE(document.data_equal(ByteSpan(kExpectedDac)));
            document = MutableByteSpan(buffer);
            ASSERT_EQ(provider.GetProductAttestationIntermediateCertForProfile(DeviceAttestationCertProfile::kMlDsa65, document),
                      CHIP_NO_ERROR);
            constexpr uint8_t kExpectedPai[] = { 1, 2, 3 };
            EXPECT_TRUE(document.data_equal(ByteSpan(kExpectedPai)));
        }
    }
}

TEST_F(TestDeviceAttestationCredentials, TestJsonStorageIsOwnedByEachProvider)
{
    using namespace chip::Credentials::Examples;
    auto hex = [](ByteSpan bytes) {
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (uint8_t byte : bytes)
        {
            result.push_back(digits[byte >> 4]);
            result.push_back(digits[byte & 0xf]);
        }
        return result;
    };
    TestHarnessDACProvider first;
    {
        std::stringstream json;
        json << R"({"dac_cert":"010203", "pai_cert":"010203",
                     "dac_cert_ml_dsa_44":"010203", "pai_cert_ml_dsa_44":"010203",
                     "dac_cert_ml_dsa_65":"010203", "pai_cert_ml_dsa_65":"010203",
                     "certification_declaration":"010203", "firmware_information":"010203",
                     "description":"first", "is_success_case":true, "basic_info_pid":123,
                     "dac_private_key":")"
             << hex(DevelopmentCerts::kDacPrivateKey) << R"(", "dac_public_key":")" << hex(DevelopmentCerts::kDacPublicKey)
             << R"("})";
        ASSERT_EQ(first.Init(json), CHIP_NO_ERROR);
    }
    auto checkFirst = [&]() {
        constexpr uint8_t expected[] = { 1, 2, 3 };
        uint8_t buffer[32];
        for (auto profile : { DeviceAttestationCertProfile::kEcdsaMatterLegacy, DeviceAttestationCertProfile::kMlDsa44,
                              DeviceAttestationCertProfile::kMlDsa65 })
        {
            MutableByteSpan document(buffer);
            ASSERT_EQ(first.GetDeviceAttestationCertForProfile(profile, document), CHIP_NO_ERROR);
            EXPECT_TRUE(document.data_equal(ByteSpan(expected)));
            document = MutableByteSpan(buffer);
            ASSERT_EQ(first.GetProductAttestationIntermediateCertForProfile(profile, document), CHIP_NO_ERROR);
            EXPECT_TRUE(document.data_equal(ByteSpan(expected)));
        }
        MutableByteSpan document(buffer);
        ASSERT_EQ(first.GetCertificationDeclaration(document), CHIP_NO_ERROR);
        EXPECT_TRUE(document.data_equal(ByteSpan(expected)));
        document = MutableByteSpan(buffer);
        ASSERT_EQ(first.GetFirmwareInformation(document), CHIP_NO_ERROR);
        EXPECT_TRUE(document.data_equal(ByteSpan(expected)));
        EXPECT_TRUE(first.GetDescription().data_equal("first"_span));
        EXPECT_TRUE(first.IsSuccessCase());
        EXPECT_EQ(first.GetPid(), 123);
        EXPECT_EQ(first.GetDeviceAttestationProfileSupport().PAASupportedProfiles.Raw(), 0x7);

        Crypto::P256ECDSASignature signature;
        MutableByteSpan signatureSpan(signature.Bytes(), signature.Capacity());
        ASSERT_EQ(first.SignWithDeviceAttestationKey(ByteSpan(expected), signatureSpan), CHIP_NO_ERROR);
        ASSERT_EQ(signature.SetLength(signatureSpan.size()), CHIP_NO_ERROR);
        Crypto::P256PublicKey publicKey;
        memcpy(publicKey.Bytes(), DevelopmentCerts::kDacPublicKey.data(), publicKey.Length());
        EXPECT_EQ(publicKey.ECDSA_validate_msg_signature(expected, sizeof(expected), signature), CHIP_NO_ERROR);
    };
    {
        TestHarnessDACProvider second;
        std::istringstream json(R"({"dac_cert":"aabb", "pai_cert":"aabb",
                                    "dac_cert_ml_dsa_44":"aabb", "pai_cert_ml_dsa_44":"aabb",
                                    "dac_cert_ml_dsa_65":"aabb", "pai_cert_ml_dsa_65":"aabb",
                                    "dac_private_key":"00", "dac_public_key":"00",
                                    "certification_declaration":"aabb", "firmware_information":"aabb",
                                    "description":"second", "is_success_case":false, "basic_info_pid":456})");
        ASSERT_EQ(second.Init(json), CHIP_NO_ERROR);
        checkFirst();
        std::istringstream replacement(R"({"dac_cert":"ff", "description":"replacement"})");
        ASSERT_EQ(second.Init(replacement), CHIP_NO_ERROR);
        checkFirst();
    }
    checkFirst();

    // Reinitializing from borrowed data drops the JSON fixture and preserves the allocation-free API.
    constexpr uint8_t borrowed[] = { 9, 8 };
    TestHarnessDACProviderData data;
    data.dacCert.SetValue(ByteSpan(borrowed));
    first.Init(data);
    uint8_t buffer[3];
    MutableByteSpan document(buffer);
    ASSERT_EQ(first.GetDeviceAttestationCert(document), CHIP_NO_ERROR);
    EXPECT_TRUE(document.data_equal(ByteSpan(borrowed)));
    EXPECT_FALSE(first.HasRequiredPqcCredentials());
    EXPECT_TRUE(first.GetDescription().empty());
}

TEST_F(TestDeviceAttestationCredentials, TestJsonStorageBoundsAndValidation)
{
    using namespace chip::Credentials::Examples;
    struct FieldLimit
    {
        const char * key;
        size_t maxSize;
    };
    const FieldLimit fields[] = {
        { "dac_cert", kMaxDERCertLength },
        { "pai_cert", kMaxDERCertLength },
        { "dac_private_key", Crypto::kP256_PrivateKey_Length },
        { "dac_public_key", Crypto::kP256_PublicKey_Length },
        { "dac_cert_ml_dsa_44", kMaxDERCertLengthMlDsa44 },
        { "pai_cert_ml_dsa_44", kMaxDERCertLengthMlDsa44 },
        { "dac_cert_ml_dsa_65", kMaxDERCertLengthMlDsa65 },
        { "pai_cert_ml_dsa_65", kMaxDERCertLengthMlDsa65 },
        { "certification_declaration", kMaxCMSSignedCDMessage },
        { "firmware_information", UINT8_MAX },
    };
    for (const auto & field : fields)
    {
        TestHarnessDACProvider provider;
        std::istringstream atLimit("{\"" + std::string(field.key) + "\":\"" + std::string(field.maxSize * 2, 'a') + "\"}");
        ASSERT_EQ(provider.Init(atLimit), CHIP_NO_ERROR);
        std::istringstream baseline(R"({"dac_cert":"010203", "description":"unchanged"})");
        ASSERT_EQ(provider.Init(baseline), CHIP_NO_ERROR);
        // Oversized, odd-length, non-hex and non-string inputs must be rejected without replacing the old fixture.
        for (const auto & value : { "\"" + std::string((field.maxSize + 1) * 2, 'a') + "\"", std::string("\"0\""),
                                    std::string("\"0g\""), std::string("null"), std::string("123") })
        {
            std::istringstream invalid("{\"" + std::string(field.key) + "\":" + value + "}");
            EXPECT_EQ(provider.Init(invalid), CHIP_ERROR_INVALID_ARGUMENT);
            uint8_t buffer[3];
            MutableByteSpan document(buffer);
            ASSERT_EQ(provider.GetDeviceAttestationCert(document), CHIP_NO_ERROR);
            constexpr uint8_t expected[] = { 1, 2, 3 };
            EXPECT_TRUE(document.data_equal(ByteSpan(expected)));
            EXPECT_TRUE(provider.GetDescription().data_equal("unchanged"_span));
        }
    }

    TestHarnessDACProvider provider;
    std::istringstream descriptionAtLimit("{\"description\":\"" + std::string(255, 'x') + "\"}");
    ASSERT_EQ(provider.Init(descriptionAtLimit), CHIP_NO_ERROR);
    std::istringstream descriptionTooLong("{\"description\":\"" + std::string(256, 'y') + "\"}");
    EXPECT_EQ(provider.Init(descriptionTooLong), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(provider.GetDescription().size(), 255u);
    EXPECT_EQ(provider.GetDescription()[0], 'x');

    // An explicitly empty field overrides defaults; an absent field uses them.
    std::istringstream empty(R"({"dac_cert":"", "description":""})");
    ASSERT_EQ(provider.Init(empty), CHIP_NO_ERROR);
    uint8_t buffer[kMaxDERCertLength];
    MutableByteSpan document(buffer);
    ASSERT_EQ(provider.GetDeviceAttestationCert(document), CHIP_NO_ERROR);
    EXPECT_TRUE(document.empty());
    EXPECT_TRUE(provider.GetDescription().empty());
    std::istringstream defaults("{}");
    ASSERT_EQ(provider.Init(defaults), CHIP_NO_ERROR);
    document = MutableByteSpan(buffer);
    ASSERT_EQ(provider.GetDeviceAttestationCert(document), CHIP_NO_ERROR);
    EXPECT_TRUE(document.data_equal(DevelopmentCerts::kDacCert));
}

TEST_F(TestDeviceAttestationCredentials, TestMalformedJsonPreservesCredentials)
{
    using namespace chip::Credentials::Examples;
    TestHarnessDACProvider provider;
    std::istringstream validJson(R"({"pai_cert_ml_dsa_65":"010203", "dac_cert_ml_dsa_65":"040506",
                                  "pai_profile_ml_dsa_65":0})");
    ASSERT_EQ(provider.Init(validJson), CHIP_NO_ERROR);
    std::istringstream malformedJson("{");
    // A truncated JSON object cannot be parsed and must not replace the loaded credentials.
    EXPECT_EQ(provider.Init(malformedJson), CHIP_ERROR_INVALID_ARGUMENT);
    EXPECT_EQ(provider.GetPreferredDeviceAttestationChainProfile(), DeviceAttestationCertProfile::kMlDsa65);
    uint8_t buffer[3];
    MutableByteSpan dac(buffer);
    ASSERT_EQ(provider.GetDeviceAttestationCertForProfile(DeviceAttestationCertProfile::kMlDsa65, dac), CHIP_NO_ERROR);
    constexpr uint8_t kExpectedDac[] = { 4, 5, 6 };
    EXPECT_TRUE(dac.data_equal(ByteSpan(kExpectedDac)));
}

static void OnAttestationInformationVerificationCallback(void * context, const DeviceAttestationVerifier::AttestationInfo & info,
                                                         AttestationVerificationResult result)
{
    AttestationVerificationResult * pResult = reinterpret_cast<AttestationVerificationResult *>(context);
    *pResult                                = result;
}

TEST_F(TestDeviceAttestationCredentials, TestDACVerifierExample_AttestationInfoVerification)
{
    uint8_t attestationElementsTestVector[] = {
        0x15, 0x30, 0x01, 0xeb, 0x30, 0x81, 0xe8, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02, 0xa0, 0x81,
        0xda, 0x30, 0x81, 0xd7, 0x02, 0x01, 0x03, 0x31, 0x0d, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04,
        0x02, 0x01, 0x30, 0x45, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x01, 0xa0, 0x38, 0x04, 0x36, 0x15,
        0x24, 0x00, 0x01, 0x25, 0x01, 0xf1, 0xff, 0x36, 0x02, 0x05, 0x00, 0x80, 0x18, 0x25, 0x03, 0x34, 0x12, 0x2c, 0x04, 0x13,
        0x5a, 0x49, 0x47, 0x32, 0x30, 0x31, 0x34, 0x31, 0x5a, 0x42, 0x33, 0x33, 0x30, 0x30, 0x30, 0x31, 0x2d, 0x32, 0x34, 0x24,
        0x05, 0x00, 0x24, 0x06, 0x00, 0x25, 0x07, 0x94, 0x26, 0x24, 0x08, 0x00, 0x18, 0x31, 0x7c, 0x30, 0x7a, 0x02, 0x01, 0x03,
        0x80, 0x14, 0x62, 0xfa, 0x82, 0x33, 0x59, 0xac, 0xfa, 0xa9, 0x96, 0x3e, 0x1c, 0xfa, 0x14, 0x0a, 0xdd, 0xf5, 0x04, 0xf3,
        0x71, 0x60, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x30, 0x0a, 0x06, 0x08, 0x2a,
        0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x04, 0x46, 0x30, 0x44, 0x02, 0x20, 0x43, 0xa6, 0x3f, 0x2b, 0x94, 0x3d, 0xf3,
        0x3c, 0x38, 0xb3, 0xe0, 0x2f, 0xca, 0xa7, 0x5f, 0xe3, 0x53, 0x2a, 0xeb, 0xbf, 0x5e, 0x63, 0xf5, 0xbb, 0xdb, 0xc0, 0xb1,
        0xf0, 0x1d, 0x3c, 0x4f, 0x60, 0x02, 0x20, 0x4c, 0x1a, 0xbf, 0x5f, 0x18, 0x07, 0xb8, 0x18, 0x94, 0xb1, 0x57, 0x6c, 0x47,
        0xe4, 0x72, 0x4e, 0x4d, 0x96, 0x6c, 0x61, 0x2e, 0xd3, 0xfa, 0x25, 0xc1, 0x18, 0xc3, 0xf2, 0xb3, 0xf9, 0x03, 0x69, 0x30,
        0x02, 0x20, 0xe0, 0x42, 0x1b, 0x91, 0xc6, 0xfd, 0xcd, 0xb4, 0x0e, 0x2a, 0x4d, 0x2c, 0xf3, 0x1d, 0xb2, 0xb4, 0xe1, 0x8b,
        0x41, 0x1b, 0x1d, 0x3a, 0xd4, 0xd1, 0x2a, 0x9d, 0x90, 0xaa, 0x8e, 0x52, 0xfa, 0xe2, 0x26, 0x03, 0xfd, 0xc6, 0x5b, 0x28,
        0xd0, 0xf1, 0xff, 0x3e, 0x00, 0x01, 0x00, 0x17, 0x73, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x5f, 0x76, 0x65, 0x6e, 0x64, 0x6f,
        0x72, 0x5f, 0x72, 0x65, 0x73, 0x65, 0x72, 0x76, 0x65, 0x64, 0x31, 0xd0, 0xf1, 0xff, 0x3e, 0x00, 0x03, 0x00, 0x18, 0x76,
        0x65, 0x6e, 0x64, 0x6f, 0x72, 0x5f, 0x72, 0x65, 0x73, 0x65, 0x72, 0x76, 0x65, 0x64, 0x33, 0x5f, 0x65, 0x78, 0x61, 0x6d,
        0x70, 0x6c, 0x65, 0x18
    };
    uint8_t attestationChallengeTestVector[] = { 0x7a, 0x49, 0x53, 0x05, 0xd0, 0x77, 0x79, 0xa4,
                                                 0x94, 0xdd, 0x39, 0xa0, 0x85, 0x1b, 0x66, 0x0d };
    uint8_t attestationSignatureTestVector[] = { 0x79, 0x82, 0x53, 0x5d, 0x24, 0xcf, 0xe1, 0x4a, 0x71, 0xab, 0x04, 0x24, 0xcf,
                                                 0x0b, 0xac, 0xf1, 0xe3, 0x45, 0x48, 0x7e, 0xd5, 0x0f, 0x1a, 0xc0, 0xbc, 0x25,
                                                 0x9e, 0xcc, 0xfb, 0x39, 0x08, 0x1e, 0x61, 0xa9, 0x26, 0x7e, 0x74, 0xf8, 0x55,
                                                 0xda, 0x53, 0x63, 0x83, 0x74, 0xa0, 0x16, 0x71, 0xcf, 0x3d, 0x7d, 0xb8, 0xcc,
                                                 0x17, 0x0b, 0x38, 0x03, 0x45, 0xe6, 0x0b, 0xc8, 0x6f, 0xdf, 0x45, 0x9e };
    uint8_t attestationNonceTestVector[]     = { 0xe0, 0x42, 0x1b, 0x91, 0xc6, 0xfd, 0xcd, 0xb4, 0x0e, 0x2a, 0x4d,
                                                 0x2c, 0xf3, 0x1d, 0xb2, 0xb4, 0xe1, 0x8b, 0x41, 0x1b, 0x1d, 0x3a,
                                                 0xd4, 0xd1, 0x2a, 0x9d, 0x90, 0xaa, 0x8e, 0x52, 0xfa, 0xe2 };

    // Make sure default verifier exists and is not implemented on at least one method
    DeviceAttestationVerifier * default_verifier = GetDeviceAttestationVerifier();
    ASSERT_NE(default_verifier, nullptr);

    AttestationVerificationResult attestationResult = AttestationVerificationResult::kSuccess;
    ByteSpan emptyByteSpan;
    attestationResult = default_verifier->ValidateCertificationDeclarationSignature(ByteSpan(), emptyByteSpan);
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kNotImplemented);

    DeviceAttestationRevocationDelegate * kDeviceAttestationRevocationNotChecked = nullptr;
    DeviceAttestationVerifier * example_dac_verifier =
        GetDefaultDACVerifier(GetTestAttestationTrustStore(), kDeviceAttestationRevocationNotChecked);
    ASSERT_NE(example_dac_verifier, nullptr);
    EXPECT_NE(default_verifier, example_dac_verifier);

    example_dac_verifier->EnableCdTestKeySupport(false);
    EXPECT_FALSE(example_dac_verifier->AreVerboseLogsEnabled());
    EXPECT_FALSE(example_dac_verifier->IsCdTestKeySupported());

    example_dac_verifier->EnableCdTestKeySupport(true);
    EXPECT_TRUE(example_dac_verifier->IsCdTestKeySupported());

    example_dac_verifier->EnableVerboseLogs(true);
    EXPECT_TRUE(example_dac_verifier->AreVerboseLogsEnabled());

    SetDeviceAttestationVerifier(example_dac_verifier);
    default_verifier = GetDeviceAttestationVerifier();
    EXPECT_EQ(default_verifier, example_dac_verifier);

    attestationResult = AttestationVerificationResult::kNotImplemented;
    Callback::Callback<DeviceAttestationVerifier::OnAttestationInformationVerification> attestationInformationVerificationCallback(
        OnAttestationInformationVerificationCallback, &attestationResult);

    Credentials::DeviceAttestationVerifier::AttestationInfo info(
        ByteSpan(attestationElementsTestVector), ByteSpan(attestationChallengeTestVector), ByteSpan(attestationSignatureTestVector),
        TestCerts::sTestCert_PAI_FFF1_8000_Cert, TestCerts::sTestCert_DAC_FFF1_8000_0004_Cert, ByteSpan(attestationNonceTestVector),
        static_cast<VendorId>(0xFFF1), 0x8000);
    default_verifier->VerifyAttestationInformation(info, &attestationInformationVerificationCallback);

    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);
}

TEST_F(TestDeviceAttestationCredentials, TestDACVerifierExample_CertDeclarationVerification)
{
    // -> format_version = 1
    // -> vendor_id = 0xFFF1
    // -> product_id_array = [ 0x8000 ]
    // -> device_type_id = 0x1234
    // -> certificate_id = "ZIG20141ZB330001-24"
    // -> security_level = 0
    // -> security_information = 0
    // -> version_number = 0x2694
    // -> certification_type = 0
    // -> dac_origin_vendor_id is not present
    // -> dac_origin_product_id is not present
    static constexpr CertificationElements sTestCMS_CertElements = { 1,    0xFFF1, { 0x8000 }, 1, 0x1234, "ZIG20141ZB330001-24",
                                                                     0,    0,      0x2694,     0, 0,      0,
                                                                     false };
    static constexpr uint8_t sTestCMS_CDContent[] = { 0x15, 0x24, 0x00, 0x01, 0x25, 0x01, 0xf1, 0xff, 0x36, 0x02, 0x05,
                                                      0x00, 0x80, 0x18, 0x25, 0x03, 0x34, 0x12, 0x2c, 0x04, 0x13, 0x5a,
                                                      0x49, 0x47, 0x32, 0x30, 0x31, 0x34, 0x31, 0x5a, 0x42, 0x33, 0x33,
                                                      0x30, 0x30, 0x30, 0x31, 0x2d, 0x32, 0x34, 0x24, 0x05, 0x00, 0x24,
                                                      0x06, 0x00, 0x25, 0x07, 0x94, 0x26, 0x24, 0x08, 0x00, 0x18 };

    static constexpr uint8_t sTest_CD[] = {
        0x30, 0x81, 0xe8, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02, 0xa0, 0x81, 0xda, 0x30, 0x81, 0xd7,
        0x02, 0x01, 0x03, 0x31, 0x0d, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x30, 0x45,
        0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x01, 0xa0, 0x38, 0x04, 0x36, 0x15, 0x24, 0x00, 0x01, 0x25,
        0x01, 0xf1, 0xff, 0x36, 0x02, 0x05, 0x00, 0x80, 0x18, 0x25, 0x03, 0x34, 0x12, 0x2c, 0x04, 0x13, 0x5a, 0x49, 0x47, 0x32,
        0x30, 0x31, 0x34, 0x31, 0x5a, 0x42, 0x33, 0x33, 0x30, 0x30, 0x30, 0x31, 0x2d, 0x32, 0x34, 0x24, 0x05, 0x00, 0x24, 0x06,
        0x00, 0x25, 0x07, 0x94, 0x26, 0x24, 0x08, 0x00, 0x18, 0x31, 0x7c, 0x30, 0x7a, 0x02, 0x01, 0x03, 0x80, 0x14, 0x62, 0xfa,
        0x82, 0x33, 0x59, 0xac, 0xfa, 0xa9, 0x96, 0x3e, 0x1c, 0xfa, 0x14, 0x0a, 0xdd, 0xf5, 0x04, 0xf3, 0x71, 0x60, 0x30, 0x0b,
        0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d,
        0x04, 0x03, 0x02, 0x04, 0x46, 0x30, 0x44, 0x02, 0x20, 0x43, 0xa6, 0x3f, 0x2b, 0x94, 0x3d, 0xf3, 0x3c, 0x38, 0xb3, 0xe0,
        0x2f, 0xca, 0xa7, 0x5f, 0xe3, 0x53, 0x2a, 0xeb, 0xbf, 0x5e, 0x63, 0xf5, 0xbb, 0xdb, 0xc0, 0xb1, 0xf0, 0x1d, 0x3c, 0x4f,
        0x60, 0x02, 0x20, 0x4c, 0x1a, 0xbf, 0x5f, 0x18, 0x07, 0xb8, 0x18, 0x94, 0xb1, 0x57, 0x6c, 0x47, 0xe4, 0x72, 0x4e, 0x4d,
        0x96, 0x6c, 0x61, 0x2e, 0xd3, 0xfa, 0x25, 0xc1, 0x18, 0xc3, 0xf2, 0xb3, 0xf9, 0x03, 0x69
    };

    // Replace default verifier with example verifier
    DeviceAttestationRevocationDelegate * kDeviceAttestationRevocationNotChecked = nullptr;
    DeviceAttestationVerifier * example_dac_verifier =
        GetDefaultDACVerifier(GetTestAttestationTrustStore(), kDeviceAttestationRevocationNotChecked);
    ASSERT_NE(example_dac_verifier, nullptr);

    SetDeviceAttestationVerifier(example_dac_verifier);
    DeviceAttestationVerifier * default_verifier = GetDeviceAttestationVerifier();
    EXPECT_EQ(default_verifier, example_dac_verifier);

    // Check for CD presence
    uint8_t cd_data_buf[kMaxCMSSignedCDMessage] = { 0 };
    MutableByteSpan cd_data_span(cd_data_buf);

    ByteSpan cd_payload;
    AttestationVerificationResult attestation_result =
        default_verifier->ValidateCertificationDeclarationSignature(ByteSpan(sTest_CD), cd_payload);
    EXPECT_EQ(attestation_result, AttestationVerificationResult::kSuccess);

    EXPECT_TRUE(cd_payload.data_equal(ByteSpan(sTestCMS_CDContent)));

    DeviceInfoForAttestation deviceInfo{
        .vendorId     = sTestCMS_CertElements.VendorId,
        .productId    = sTestCMS_CertElements.ProductIds[0],
        .dacVendorId  = sTestCMS_CertElements.VendorId,
        .dacProductId = sTestCMS_CertElements.ProductIds[0],
        .paiVendorId  = sTestCMS_CertElements.VendorId,
        .paiProductId = sTestCMS_CertElements.ProductIds[0],
        .paaVendorId  = sTestCMS_CertElements.VendorId,
    };
    attestation_result = default_verifier->ValidateCertificateDeclarationPayload(cd_payload, ByteSpan(), deviceInfo);
    EXPECT_EQ(attestation_result, AttestationVerificationResult::kSuccess);
}

TEST_F(TestDeviceAttestationCredentials, TestDACVerifierExample_NocsrInformationVerification)
{
    CHIP_ERROR err = CHIP_NO_ERROR;

    constexpr uint8_t nocsrElementsTestVector[] = {
        0x15, 0x30, 0x01, 0xdd, 0x30, 0x81, 0xda, 0x30, 0x81, 0x81, 0x02, 0x01, 0x00, 0x30, 0x0e, 0x31, 0x0c, 0x30, 0x0a, 0x06,
        0x03, 0x55, 0x04, 0x0a, 0x0c, 0x03, 0x43, 0x53, 0x41, 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d,
        0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04, 0x5c, 0xa2, 0x79, 0xe3,
        0x66, 0x82, 0xc2, 0xd4, 0x6c, 0xe7, 0xd4, 0xcf, 0x89, 0x67, 0x84, 0x67, 0x08, 0xb5, 0xb9, 0xf8, 0x5b, 0x9c, 0xda, 0xfd,
        0x8c, 0xa8, 0x85, 0x26, 0x12, 0xcb, 0x0f, 0x0c, 0x7a, 0x71, 0x31, 0x4e, 0xc8, 0xdc, 0x9c, 0x96, 0x34, 0xdd, 0xee, 0xfe,
        0xe9, 0xf6, 0x3f, 0x0e, 0x8b, 0xd7, 0xda, 0xcf, 0xc3, 0xb6, 0xa4, 0x53, 0x2a, 0xad, 0xd8, 0x9a, 0x96, 0x51, 0xcd, 0x6e,
        0xa0, 0x11, 0x30, 0x0f, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x0e, 0x31, 0x02, 0x30, 0x00, 0x30,
        0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x48, 0x00, 0x30, 0x45, 0x02, 0x20, 0x0e, 0x67,
        0x5e, 0xe1, 0xb3, 0xbb, 0xfe, 0x15, 0x2a, 0x17, 0x4a, 0xf5, 0x35, 0xe2, 0x2d, 0x55, 0xce, 0x10, 0xc1, 0x50, 0xca, 0xc0,
        0x1b, 0x31, 0x18, 0xde, 0x05, 0xe8, 0xfd, 0x9f, 0x10, 0x48, 0x02, 0x21, 0x00, 0xd8, 0x8c, 0x57, 0xcc, 0x6e, 0x74, 0xf0,
        0xe5, 0x48, 0x8a, 0x26, 0x16, 0x7a, 0x07, 0xfd, 0x6d, 0xbe, 0xf1, 0xaa, 0xad, 0x72, 0x1c, 0x58, 0x0b, 0x6e, 0xae, 0x21,
        0xbe, 0x5e, 0x6d, 0x0c, 0x72, 0x30, 0x02, 0x20, 0x81, 0x4a, 0x4d, 0x4c, 0x1c, 0x4a, 0x8e, 0xbb, 0xea, 0xdb, 0x0a, 0xe2,
        0x82, 0xf9, 0x91, 0xeb, 0x13, 0xac, 0x5f, 0x9f, 0xce, 0x94, 0x30, 0x93, 0x19, 0xaa, 0x94, 0x09, 0x6c, 0x8c, 0xd4, 0xb8,
        0x30, 0x03, 0x17, 0x73, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x5f, 0x76, 0x65, 0x6e, 0x64, 0x6f, 0x72, 0x5f, 0x72, 0x65, 0x73,
        0x65, 0x72, 0x76, 0x65, 0x64, 0x31, 0x30, 0x05, 0x18, 0x76, 0x65, 0x6e, 0x64, 0x6f, 0x72, 0x5f, 0x72, 0x65, 0x73, 0x65,
        0x72, 0x76, 0x65, 0x64, 0x33, 0x5f, 0x65, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x18,
    };
    constexpr uint8_t attestationChallengeTestVector[]      = { 0x7a, 0x49, 0x53, 0x05, 0xd0, 0x77, 0x79, 0xa4,
                                                                0x94, 0xdd, 0x39, 0xa0, 0x85, 0x1b, 0x66, 0x0d };
    constexpr uint8_t csrNonceTestVector[]                  = { 0x81, 0x4a, 0x4d, 0x4c, 0x1c, 0x4a, 0x8e, 0xbb, 0xea, 0xdb, 0x0a,
                                                                0xe2, 0x82, 0xf9, 0x91, 0xeb, 0x13, 0xac, 0x5f, 0x9f, 0xce, 0x94,
                                                                0x30, 0x93, 0x19, 0xaa, 0x94, 0x09, 0x6c, 0x8c, 0xd4, 0xb8 };
    constexpr uint8_t attestationSignatureTestVector[]      = { 0x87, 0x8e, 0x46, 0xcf, 0xfa, 0x83, 0xc8, 0x32, 0x96, 0xeb, 0x27,
                                                                0x2e, 0xbc, 0x37, 0x1c, 0x1f, 0xef, 0xee, 0x6d, 0x69, 0x54, 0xf3,
                                                                0x78, 0x9f, 0xd3, 0xd2, 0x27, 0xe1, 0x64, 0x13, 0xd3, 0xd4, 0x75,
                                                                0xa6, 0x2f, 0xd0, 0x12, 0xb9, 0x19, 0xd9, 0x95, 0x8b, 0xc7, 0x3d,
                                                                0x7c, 0x63, 0xb3, 0xcc, 0x1e, 0xf2, 0xb6, 0x2c, 0x18, 0xe0, 0xcc,
                                                                0x10, 0x2e, 0xd1, 0xba, 0x4d, 0xac, 0x85, 0xfe, 0xea };
    constexpr uint8_t wrongAttestationSignatureTestVector[] = {
        /* added 1 to first index */
        0x88, 0x8e, 0x46, 0xcf, 0xfa, 0x83, 0xc8, 0x32, 0x96, 0xeb, 0x27, 0x2e, 0xbc, 0x37, 0x1c, 0x1f,
        0xef, 0xee, 0x6d, 0x69, 0x54, 0xf3, 0x78, 0x9f, 0xd3, 0xd2, 0x27, 0xe1, 0x64, 0x13, 0xd3, 0xd4,
        0x75, 0xa6, 0x2f, 0xd0, 0x12, 0xb9, 0x19, 0xd9, 0x95, 0x8b, 0xc7, 0x3d, 0x7c, 0x63, 0xb3, 0xcc,
        0x1e, 0xf2, 0xb6, 0x2c, 0x18, 0xe0, 0xcc, 0x10, 0x2e, 0xd1, 0xba, 0x4d, 0xac, 0x85, 0xfe, 0xea
    };
    constexpr uint8_t attestationPublicKey[] = { 0x04, 0xce, 0x5c, 0xf8, 0xef, 0xb0, 0x5d, 0x4e, 0xee, 0x79, 0x0d, 0x0a, 0x71,
                                                 0xd5, 0xc0, 0x11, 0xbb, 0x74, 0x72, 0x40, 0xdb, 0xa2, 0x14, 0x58, 0x84, 0x5d,
                                                 0x33, 0xe3, 0x4b, 0x0a, 0xf6, 0x65, 0x16, 0x33, 0x06, 0x3a, 0x80, 0x4b, 0x2f,
                                                 0xf8, 0x5d, 0xca, 0xb2, 0x01, 0x9a, 0x0a, 0xb6, 0xf5, 0x59, 0x57, 0x75, 0xfe,
                                                 0x8d, 0x85, 0xfb, 0xd7, 0xa0, 0x7c, 0x8e, 0x83, 0x7d, 0xa4, 0xd5, 0xa8, 0xb9 };

    DeviceAttestationRevocationDelegate * kDeviceAttestationRevocationNotChecked = nullptr;
    DeviceAttestationVerifier * exampleDacVerifier =
        GetDefaultDACVerifier(GetTestAttestationTrustStore(), kDeviceAttestationRevocationNotChecked);
    ASSERT_NE(exampleDacVerifier, nullptr);

    P256PublicKey dacPubkey;
    EXPECT_EQ(sizeof(attestationPublicKey), dacPubkey.Length());
    memcpy(dacPubkey.Bytes(), attestationPublicKey, dacPubkey.Length());

    err = exampleDacVerifier->VerifyNodeOperationalCSRInformation(
        ByteSpan(nocsrElementsTestVector), ByteSpan(attestationChallengeTestVector), ByteSpan(attestationSignatureTestVector),
        dacPubkey, ByteSpan(csrNonceTestVector));
    EXPECT_EQ(err, CHIP_NO_ERROR);

    // now test with invalid signature
    err = exampleDacVerifier->VerifyNodeOperationalCSRInformation(
        ByteSpan(nocsrElementsTestVector), ByteSpan(attestationChallengeTestVector), ByteSpan(wrongAttestationSignatureTestVector),
        dacPubkey, ByteSpan(csrNonceTestVector));
    EXPECT_EQ(err, CHIP_ERROR_INVALID_SIGNATURE);
}

TEST_F(TestDeviceAttestationCredentials, TestAttestationTrustStore)
{
    // SKID to trigger CHIP_ERROR_INVALID_ARGUMENT
    ByteSpan kPaaFFF1BadSkidSpan1{ TestCerts::sTestCert_PAA_FFF1_Cert.data(), TestCerts::sTestCert_PAA_FFF1_Cert.size() - 1 };

    // SKID to trigger CHIP_ERROR_INVALID_ARGUMENT
    ByteSpan kPaaFFF1BadSkidSpan2;

    // SKID to trigger CHIP_ERROR_CA_CERT_NOT_FOUND
    uint8_t kPaaGoodSkidNotPresent[] = { 0x6A, 0xFD, 0x22, 0x77, 0x1F, 0x51, 0x71, 0x1F, 0xEC, 0xBF,
                                         0x16, 0x41, 0x97, 0x67, 0x10, 0xDC, 0xDC, 0x31, 0xA1, 0x71 };
    ByteSpan kPaaGoodSkidNotPresentSpan{ kPaaGoodSkidNotPresent };

    struct TestCase
    {
        ByteSpan skidSpan;
        ByteSpan expectedCertSpan;
        CHIP_ERROR expectedResult;
    };

    const TestCase kTestCases[] = {
        { TestCerts::sTestCert_PAA_FFF1_SKID, TestCerts::sTestCert_PAA_FFF1_Cert, CHIP_NO_ERROR },
        { TestCerts::sTestCert_PAA_NoVID_SKID, TestCerts::sTestCert_PAA_NoVID_Cert, CHIP_NO_ERROR },
        { TestCerts::sTestCert_PAA_NoVID_SKID, TestCerts::sTestCert_PAA_NoVID_Cert, CHIP_ERROR_BUFFER_TOO_SMALL },
        { kPaaFFF1BadSkidSpan1, TestCerts::sTestCert_PAA_FFF1_Cert, CHIP_ERROR_INVALID_ARGUMENT },
        { kPaaFFF1BadSkidSpan2, TestCerts::sTestCert_PAA_FFF1_Cert, CHIP_ERROR_INVALID_ARGUMENT },
        { kPaaGoodSkidNotPresentSpan, TestCerts::sTestCert_PAA_FFF1_Cert, CHIP_ERROR_CA_CERT_NOT_FOUND },
    };

    const AttestationTrustStore * testAttestationTrustStore = GetTestAttestationTrustStore();
    ASSERT_NE(testAttestationTrustStore, nullptr);

    for (const auto & testCase : kTestCases)
    {
        uint8_t buf[kMaxDERCertLength];
        MutableByteSpan paaCertSpan{ buf };
        if (testCase.expectedResult == CHIP_ERROR_BUFFER_TOO_SMALL)
        {
            // Make the output much too small if checking for size handling
            paaCertSpan = paaCertSpan.SubSpan(0, 16);
        }

        // Try to obtain cert
        CHIP_ERROR result = testAttestationTrustStore->GetProductAttestationAuthorityCert(testCase.skidSpan, paaCertSpan);
        EXPECT_EQ(result, testCase.expectedResult);

        // In success cases, make sure the cert matches expectation.
        if (testCase.expectedResult == CHIP_NO_ERROR)
        {
            EXPECT_TRUE(paaCertSpan.data_equal(testCase.expectedCertSpan));
        }
    }
}

TEST_F(TestDeviceAttestationCredentials, TestDACRevocationDelegateImpl)
{
    uint8_t attestationElementsTestVector[]  = { 0 };
    uint8_t attestationChallengeTestVector[] = { 0 };
    uint8_t attestationSignatureTestVector[] = { 0 };
    uint8_t attestationNonceTestVector[]     = { 0 };

    // Details for TestCerts::sTestCert_DAC_FFF1_8000_0004_Cert
    //    Issuer: MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw
    //    AKID: AF42B7094DEBD515EC6ECF33B81115225F325288
    //    Serial Number: 0C694F7F866067B2
    //
    // Details for TestCerts::sTestCert_PAI_FFF1_8000_Cert
    //    Issuer: MDAxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBQTEUMBIGCisGAQQBgqJ8AgEMBEZGRjE=
    //    AKID: 6AFD22771F511FECBF1641976710DCDC31A1717E
    //    Serial Number: 3E6CE6509AD840CD1
    Credentials::DeviceAttestationVerifier::AttestationInfo info(
        ByteSpan(attestationElementsTestVector), ByteSpan(attestationChallengeTestVector), ByteSpan(attestationSignatureTestVector),
        TestCerts::sTestCert_PAI_FFF1_8000_Cert, TestCerts::sTestCert_DAC_FFF1_8000_0004_Cert, ByteSpan(attestationNonceTestVector),
        static_cast<VendorId>(0xFFF1), 0x8000);

    AttestationVerificationResult attestationResult = AttestationVerificationResult::kNotImplemented;

    Callback::Callback<DeviceAttestationVerifier::OnAttestationInformationVerification> attestationInformationVerificationCallback(
        OnAttestationInformationVerificationCallback, &attestationResult);

    TestDACRevocationDelegateImpl revocationDelegateImpl;

    // Test without revocation data
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test empty json
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(""));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test DAC is revoked, crl signer is PAI itself
    const char * jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kDacRevoked);

    // Test PAI is revoked, crl signer is PAA itself
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "6AFD22771F511FECBF1641976710DCDC31A1717E",
        "issuer_name": "MDAxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBQTEUMBIGCisGAQQBgqJ8AgEMBEZGRjE=",
        "crl_signer_cert": "MIIBvTCCAWSgAwIBAgIITqjoMYLUHBwwCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABLbLY3KIfyko9brIGqnZOuJDHK2p154kL2UXfvnO2TKijs0Duq9qj8oYShpQNUKWDUU/MD8fGUIddR6Pjxqam3WjZjBkMBIGA1UdEwEB/wQIMAYBAf8CAQEwDgYDVR0PAQH/BAQDAgEGMB0GA1UdDgQWBBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAfBgNVHSMEGDAWgBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAKBggqhkjOPQQDAgNHADBEAiBQqoAC9NkyqaAFOPZTaK0P/8jvu8m+t9pWmDXPmqdRDgIgI7rI/g8j51RFtlM5CBpHmUkpxyqvChVI1A0DTVFLJd4=",
        "revoked_serial_numbers": ["3E6CE6509AD840CD"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kPaiRevoked);

    // Test DAC and PAI both revoked, crl signers are PAI and PAA respectively
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    },
    {
        "type": "revocation_set",
        "issuer_subject_key_id": "6AFD22771F511FECBF1641976710DCDC31A1717E",
        "issuer_name": "MDAxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBQTEUMBIGCisGAQQBgqJ8AgEMBEZGRjE=",
        "crl_signer_cert": "MIIBvTCCAWSgAwIBAgIITqjoMYLUHBwwCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABLbLY3KIfyko9brIGqnZOuJDHK2p154kL2UXfvnO2TKijs0Duq9qj8oYShpQNUKWDUU/MD8fGUIddR6Pjxqam3WjZjBkMBIGA1UdEwEB/wQIMAYBAf8CAQEwDgYDVR0PAQH/BAQDAgEGMB0GA1UdDgQWBBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAfBgNVHSMEGDAWgBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAKBggqhkjOPQQDAgNHADBEAiBQqoAC9NkyqaAFOPZTaK0P/8jvu8m+t9pWmDXPmqdRDgIgI7rI/g8j51RFtlM5CBpHmUkpxyqvChVI1A0DTVFLJd4=",
        "revoked_serial_numbers": ["3E6CE6509AD840CD"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kPaiAndDacRevoked);

    // Test with another test DAC and PAI
    Credentials::DeviceAttestationVerifier::AttestationInfo FFF2_8001_info(
        ByteSpan(attestationElementsTestVector), ByteSpan(attestationChallengeTestVector), ByteSpan(attestationSignatureTestVector),
        TestCerts::sTestCert_PAI_FFF2_8001_Cert, TestCerts::sTestCert_DAC_FFF2_8001_0008_Cert, ByteSpan(attestationNonceTestVector),
        static_cast<VendorId>(0xFFF2), 0x8001);
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(FFF2_8001_info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test issuer does not match
    // crl_signer_cert is not valid and just used for testing
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "BF42B7094DEBD515EC6ECF33B81115225F325289",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIBvTCCAWSgAwIBAgIITqjoMYLUHBwwCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABLbLY3KIfyko9brIGqnZOuJDHK2p154kL2UXfvnO2TKijs0Duq9qj8oYShpQNUKWDUU/MD8fGUIddR6Pjxqam3WjZjBkMBIGA1UdEwEB/wQIMAYBAf8CAQEwDgYDVR0PAQH/BAQDAgEGMB0GA1UdDgQWBBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAfBgNVHSMEGDAWgBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAKBggqhkjOPQQDAgNHADBEAiBQqoAC9NkyqaAFOPZTaK0P/8jvu8m+t9pWmDXPmqdRDgIgI7rI/g8j51RFtlM5CBpHmUkpxyqvChVI1A0DTVFLJd4=",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test subject key ID does not match
    // crl_signer_cert is not valid and just used for testing
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "BF42B7094DEBD515EC6ECF33B81115225F325289",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIBvTCCAWSgAwIBAgIITqjoMYLUHBwwCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABLbLY3KIfyko9brIGqnZOuJDHK2p154kL2UXfvnO2TKijs0Duq9qj8oYShpQNUKWDUU/MD8fGUIddR6Pjxqam3WjZjBkMBIGA1UdEwEB/wQIMAYBAf8CAQEwDgYDVR0PAQH/BAQDAgEGMB0GA1UdDgQWBBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAfBgNVHSMEGDAWgBRq/SJ3H1Ef7L8WQZdnENzcMaFxfjAKBggqhkjOPQQDAgNHADBEAiBQqoAC9NkyqaAFOPZTaK0P/8jvu8m+t9pWmDXPmqdRDgIgI7rI/g8j51RFtlM5CBpHmUkpxyqvChVI1A0DTVFLJd4=",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test serial number does not match
    // crl_signer_cert is not valid and just used for testing
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["3E6CE6509AD840CD1", "BC694F7F866067B1"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test starting serial number bytes match but not all,
    // crl_signer_cert is not valid and just used for testing
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["0C694F7F866067B21234"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // Test DAC is revoked, and crl signer delegator is present
    // crl_signer_cert is not valid and just used for testing
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "crl_signer_delegator": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";
    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kDacRevoked);

    // Test with invalid crl signer cert missing begin and end cert markers
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ=="
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";

    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // test with malformed crl signer certificate
    jsonData = R"(
    [{
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";

    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);

    // test with malformed JSON which is missing the initial brace "["
    // the revocation_set will fail the revokedSet.isObject() check
    jsonData = R"(
   {
        "type": "revocation_set",
        "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
        "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBStEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
        "crl_signer_cert":
"MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
        "revoked_serial_numbers": ["0C694F7F866067B2"]
    }]
    )";

    EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
    revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
    revocationDelegateImpl.ClearDeviceAttestationRevocationData();
    EXPECT_EQ(attestationResult, AttestationVerificationResult::kSuccess);
}

TEST_F(TestDeviceAttestationCredentials, TestDACRevocationDelegateImpl_SerialNumberHighBitSet)
{
    uint8_t attestationElementsTestVector[]  = { 0 };
    uint8_t attestationChallengeTestVector[] = { 0 };
    uint8_t attestationSignatureTestVector[] = { 0 };
    uint8_t attestationNonceTestVector[]     = { 0 };

    struct TestCase
    {
        ByteSpan dac;
        const char * revokedSerialNumber;
    };

    // The DACs are issued by TestCerts::sTestCert_PAI_FFF1_8000_Cert. The revocation set entries use the
    // DCL revocation-set format, where a serial number is the hex encoding of its value.
    const TestCase testCases[] = {
        { ByteSpan(kDacSerialHighBit8Bytes), "8EA1B2C3D4E5F607" },
        { ByteSpan(kDacSerialHighBit20Bytes), "8EA1B2C3D4E5F60718293A4B5C6D7E8F90A1B2C3" },
    };

    for (const auto & testCase : testCases)
    {
        Credentials::DeviceAttestationVerifier::AttestationInfo info(
            ByteSpan(attestationElementsTestVector), ByteSpan(attestationChallengeTestVector),
            ByteSpan(attestationSignatureTestVector), TestCerts::sTestCert_PAI_FFF1_8000_Cert, testCase.dac,
            ByteSpan(attestationNonceTestVector), static_cast<VendorId>(0xFFF1), 0x8000);

        AttestationVerificationResult attestationResult = AttestationVerificationResult::kNotImplemented;
        Callback::Callback<DeviceAttestationVerifier::OnAttestationInformationVerification>
            attestationInformationVerificationCallback(OnAttestationInformationVerificationCallback, &attestationResult);

        std::string jsonData = std::string(R"([{
            "type": "revocation_set",
            "issuer_subject_key_id": "AF42B7094DEBD515EC6ECF33B81115225F325288",
            "issuer_name": "MEYxGDAWBgNVBAMMD01hdHRlciBUZXN0IFBBSTEUMBIGCisGAQQBgqJ8AgEMBEZGRjExFDASBgorBgEEAYKifAICDAQ4MDAw",
            "crl_signer_cert": "MIIB1DCCAXqgAwIBAgIIPmzmUJrYQM0wCgYIKoZIzj0EAwIwMDEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFBMRQwEgYKKwYBBAGConwCAQwERkZGMTAgFw0yMTA2MjgxNDIzNDNaGA85OTk5MTIzMTIzNTk1OVowRjEYMBYGA1UEAwwPTWF0dGVyIFRlc3QgUEFJMRQwEgYKKwYBBAGConwCAQwERkZGMTEUMBIGCisGAQQBgqJ8AgIMBDgwMDAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASA3fEbIo8+MfY7z1eY2hRiOuu96C7zeO6tv7GP4avOMdCO1LIGBLbMxtm1+rZOfeEMt0vgF8nsFRYFbXDyzQsio2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUr0K3CU3r1RXsbs8zuBEVIl8yUogwHwYDVR0jBBgwFoAUav0idx9RH+y/FkGXZxDc3DGhcX4wCgYIKoZIzj0EAwIDSAAwRQIhAJbJyM8uAYhgBdj1vHLAe3X9mldpWsSRETETi+oDPOUDAiAlVJQ75X1T1sR199I+v8/CA2zSm6Y5PsfvrYcUq3GCGQ==",
            "revoked_serial_numbers": [")") +
            testCase.revokedSerialNumber + R"("]
        }])";

        TestDACRevocationDelegateImpl revocationDelegateImpl;
        EXPECT_SUCCESS(revocationDelegateImpl.SetDeviceAttestationRevocationData(jsonData));
        revocationDelegateImpl.CheckForRevokedDACChain(info, &attestationInformationVerificationCallback);
        EXPECT_EQ(attestationResult, AttestationVerificationResult::kDacRevoked);
    }
}

TEST(DeviceAttestationVerifier, GetAttestationResultDescriptionWorks)
{
    ASSERT_STREQ(GetAttestationResultDescription(AttestationVerificationResult::kSuccess), "Success");
    ASSERT_STREQ(GetAttestationResultDescription(AttestationVerificationResult::kPaiAndDacRevoked), "Both PAI and DAC are revoked");
    ASSERT_STREQ(GetAttestationResultDescription(static_cast<AttestationVerificationResult>(UINT16_MAX)),
                 "<AttestationVerificationResult does not have a description!>");
}

namespace {

// The CSA Certification Declaration root, "Matter Certification and Testing CA". It signs CD signing certificates;
// it is not a Product Attestation Authority.
static constexpr uint8_t kCsaCdRootCert[] = {
    0x30, 0x82, 0x02, 0x01, 0x30, 0x82, 0x01, 0xa7, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x07, 0x63, 0x73, 0x61, 0x72, 0x6f, 0x6f,
    0x74, 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30, 0x52, 0x31, 0x0c, 0x30, 0x0a, 0x06, 0x03,
    0x55, 0x04, 0x0a, 0x0c, 0x03, 0x43, 0x53, 0x41, 0x31, 0x2c, 0x30, 0x2a, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x23, 0x4d, 0x61,
    0x74, 0x74, 0x65, 0x72, 0x20, 0x43, 0x65, 0x72, 0x74, 0x69, 0x66, 0x69, 0x63, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x20, 0x61, 0x6e,
    0x64, 0x20, 0x54, 0x65, 0x73, 0x74, 0x69, 0x6e, 0x67, 0x20, 0x43, 0x41, 0x31, 0x14, 0x30, 0x12, 0x06, 0x0a, 0x2b, 0x06, 0x01,
    0x04, 0x01, 0x82, 0xa2, 0x7c, 0x02, 0x01, 0x0c, 0x04, 0x43, 0x35, 0x41, 0x30, 0x30, 0x20, 0x17, 0x0d, 0x32, 0x32, 0x30, 0x37,
    0x30, 0x37, 0x31, 0x39, 0x32, 0x38, 0x30, 0x34, 0x5a, 0x18, 0x0f, 0x32, 0x31, 0x32, 0x32, 0x30, 0x36, 0x31, 0x33, 0x31, 0x39,
    0x32, 0x38, 0x30, 0x34, 0x5a, 0x30, 0x52, 0x31, 0x0c, 0x30, 0x0a, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x03, 0x43, 0x53, 0x41,
    0x31, 0x2c, 0x30, 0x2a, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x23, 0x4d, 0x61, 0x74, 0x74, 0x65, 0x72, 0x20, 0x43, 0x65, 0x72,
    0x74, 0x69, 0x66, 0x69, 0x63, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x20, 0x61, 0x6e, 0x64, 0x20, 0x54, 0x65, 0x73, 0x74, 0x69, 0x6e,
    0x67, 0x20, 0x43, 0x41, 0x31, 0x14, 0x30, 0x12, 0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xa2, 0x7c, 0x02, 0x01, 0x0c,
    0x04, 0x43, 0x35, 0x41, 0x30, 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a,
    0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04, 0x38, 0x4a, 0x3a, 0xc3, 0xaa, 0x5d, 0xbe, 0xcb, 0x72, 0x0f,
    0xe6, 0x21, 0x1d, 0x3c, 0xad, 0x48, 0x62, 0x6f, 0xf7, 0x11, 0xa0, 0xa4, 0x92, 0x9f, 0xad, 0xd8, 0x60, 0xf8, 0xe2, 0x77, 0xff,
    0xc0, 0xde, 0x1f, 0x3e, 0xb6, 0x33, 0x7a, 0x34, 0x84, 0x7b, 0x5a, 0x3a, 0x05, 0x6e, 0xa8, 0x71, 0x0e, 0x93, 0x77, 0xee, 0xed,
    0xee, 0x25, 0x17, 0x03, 0xfd, 0xd9, 0x35, 0x01, 0x25, 0xcb, 0x8e, 0x48, 0xa3, 0x66, 0x30, 0x64, 0x30, 0x12, 0x06, 0x03, 0x55,
    0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x08, 0x30, 0x06, 0x01, 0x01, 0xff, 0x02, 0x01, 0x01, 0x30, 0x0e, 0x06, 0x03, 0x55, 0x1d,
    0x0f, 0x01, 0x01, 0xff, 0x04, 0x04, 0x03, 0x02, 0x01, 0x06, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14,
    0x97, 0xe4, 0x69, 0xd0, 0xc5, 0x04, 0x14, 0xc2, 0x6f, 0xc7, 0x01, 0xf7, 0x7e, 0x94, 0x77, 0x39, 0x09, 0x8d, 0xf6, 0xa5, 0x30,
    0x1f, 0x06, 0x03, 0x55, 0x1d, 0x23, 0x04, 0x18, 0x30, 0x16, 0x80, 0x14, 0x97, 0xe4, 0x69, 0xd0, 0xc5, 0x04, 0x14, 0xc2, 0x6f,
    0xc7, 0x01, 0xf7, 0x7e, 0x94, 0x77, 0x39, 0x09, 0x8d, 0xf6, 0xa5, 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04,
    0x03, 0x02, 0x03, 0x48, 0x00, 0x30, 0x45, 0x02, 0x20, 0x79, 0xaa, 0xe5, 0x07, 0x47, 0xc2, 0x27, 0x8f, 0x54, 0xa0, 0x9e, 0xb1,
    0xc0, 0xa3, 0xdd, 0x94, 0xf1, 0x28, 0xa4, 0x23, 0x8b, 0xf6, 0x35, 0x42, 0xbe, 0x23, 0x83, 0x12, 0x57, 0x88, 0xfa, 0x64, 0x02,
    0x21, 0x00, 0xef, 0xbc, 0x30, 0x8a, 0x8b, 0xb9, 0x2f, 0x8f, 0x84, 0x78, 0x06, 0x81, 0x52, 0xe0, 0x15, 0x59, 0x18, 0x29, 0x38,
    0xcc, 0x9f, 0x38, 0x5b, 0x8b, 0x5f, 0x4d, 0x37, 0xee, 0xf3, 0xd9, 0x51, 0x6d,
};

// A PAA store that answers every look-up with the CSA CD root, as a store holding every DCL root would for a chain
// that names it.
class CsaCdRootAsPaaTrustStore : public AttestationTrustStore
{
public:
    CHIP_ERROR GetProductAttestationAuthorityCert(const ByteSpan &, MutableByteSpan & outPaaDerBuffer) const override
    {
        return CopySpanToMutableSpan(ByteSpan(kCsaCdRootCert), outPaaDerBuffer);
    }
};

} // namespace

// The CSA CD root is never used as a PAA, even when the PAA store holds it.
TEST_F(TestDeviceAttestationCredentials, TestDACVerifierRefusesCsaCdRootAsPaa)
{
    uint8_t attestationElementsTestVector[] = {
        0x15, 0x30, 0x01, 0xeb, 0x30, 0x81, 0xe8, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02, 0xa0, 0x81,
        0xda, 0x30, 0x81, 0xd7, 0x02, 0x01, 0x03, 0x31, 0x0d, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04,
        0x02, 0x01, 0x30, 0x45, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x01, 0xa0, 0x38, 0x04, 0x36, 0x15,
        0x24, 0x00, 0x01, 0x25, 0x01, 0xf1, 0xff, 0x36, 0x02, 0x05, 0x00, 0x80, 0x18, 0x25, 0x03, 0x34, 0x12, 0x2c, 0x04, 0x13,
        0x5a, 0x49, 0x47, 0x32, 0x30, 0x31, 0x34, 0x31, 0x5a, 0x42, 0x33, 0x33, 0x30, 0x30, 0x30, 0x31, 0x2d, 0x32, 0x34, 0x24,
        0x05, 0x00, 0x24, 0x06, 0x00, 0x25, 0x07, 0x94, 0x26, 0x24, 0x08, 0x00, 0x18, 0x31, 0x7c, 0x30, 0x7a, 0x02, 0x01, 0x03,
        0x80, 0x14, 0x62, 0xfa, 0x82, 0x33, 0x59, 0xac, 0xfa, 0xa9, 0x96, 0x3e, 0x1c, 0xfa, 0x14, 0x0a, 0xdd, 0xf5, 0x04, 0xf3,
        0x71, 0x60, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x30, 0x0a, 0x06, 0x08, 0x2a,
        0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x04, 0x46, 0x30, 0x44, 0x02, 0x20, 0x43, 0xa6, 0x3f, 0x2b, 0x94, 0x3d, 0xf3,
        0x3c, 0x38, 0xb3, 0xe0, 0x2f, 0xca, 0xa7, 0x5f, 0xe3, 0x53, 0x2a, 0xeb, 0xbf, 0x5e, 0x63, 0xf5, 0xbb, 0xdb, 0xc0, 0xb1,
        0xf0, 0x1d, 0x3c, 0x4f, 0x60, 0x02, 0x20, 0x4c, 0x1a, 0xbf, 0x5f, 0x18, 0x07, 0xb8, 0x18, 0x94, 0xb1, 0x57, 0x6c, 0x47,
        0xe4, 0x72, 0x4e, 0x4d, 0x96, 0x6c, 0x61, 0x2e, 0xd3, 0xfa, 0x25, 0xc1, 0x18, 0xc3, 0xf2, 0xb3, 0xf9, 0x03, 0x69, 0x30,
        0x02, 0x20, 0xe0, 0x42, 0x1b, 0x91, 0xc6, 0xfd, 0xcd, 0xb4, 0x0e, 0x2a, 0x4d, 0x2c, 0xf3, 0x1d, 0xb2, 0xb4, 0xe1, 0x8b,
        0x41, 0x1b, 0x1d, 0x3a, 0xd4, 0xd1, 0x2a, 0x9d, 0x90, 0xaa, 0x8e, 0x52, 0xfa, 0xe2, 0x26, 0x03, 0xfd, 0xc6, 0x5b, 0x28,
        0xd0, 0xf1, 0xff, 0x3e, 0x00, 0x01, 0x00, 0x17, 0x73, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x5f, 0x76, 0x65, 0x6e, 0x64, 0x6f,
        0x72, 0x5f, 0x72, 0x65, 0x73, 0x65, 0x72, 0x76, 0x65, 0x64, 0x31, 0xd0, 0xf1, 0xff, 0x3e, 0x00, 0x03, 0x00, 0x18, 0x76,
        0x65, 0x6e, 0x64, 0x6f, 0x72, 0x5f, 0x72, 0x65, 0x73, 0x65, 0x72, 0x76, 0x65, 0x64, 0x33, 0x5f, 0x65, 0x78, 0x61, 0x6d,
        0x70, 0x6c, 0x65, 0x18
    };
    uint8_t attestationChallengeTestVector[] = { 0x7a, 0x49, 0x53, 0x05, 0xd0, 0x77, 0x79, 0xa4,
                                                 0x94, 0xdd, 0x39, 0xa0, 0x85, 0x1b, 0x66, 0x0d };
    uint8_t attestationSignatureTestVector[] = { 0x79, 0x82, 0x53, 0x5d, 0x24, 0xcf, 0xe1, 0x4a, 0x71, 0xab, 0x04, 0x24, 0xcf,
                                                 0x0b, 0xac, 0xf1, 0xe3, 0x45, 0x48, 0x7e, 0xd5, 0x0f, 0x1a, 0xc0, 0xbc, 0x25,
                                                 0x9e, 0xcc, 0xfb, 0x39, 0x08, 0x1e, 0x61, 0xa9, 0x26, 0x7e, 0x74, 0xf8, 0x55,
                                                 0xda, 0x53, 0x63, 0x83, 0x74, 0xa0, 0x16, 0x71, 0xcf, 0x3d, 0x7d, 0xb8, 0xcc,
                                                 0x17, 0x0b, 0x38, 0x03, 0x45, 0xe6, 0x0b, 0xc8, 0x6f, 0xdf, 0x45, 0x9e };
    uint8_t attestationNonceTestVector[]     = { 0xe0, 0x42, 0x1b, 0x91, 0xc6, 0xfd, 0xcd, 0xb4, 0x0e, 0x2a, 0x4d,
                                                 0x2c, 0xf3, 0x1d, 0xb2, 0xb4, 0xe1, 0x8b, 0x41, 0x1b, 0x1d, 0x3a,
                                                 0xd4, 0xd1, 0x2a, 0x9d, 0x90, 0xaa, 0x8e, 0x52, 0xfa, 0xe2 };

    CsaCdRootAsPaaTrustStore trustStore;
    DefaultDACVerifier verifier(&trustStore);

    AttestationVerificationResult attestationResult = AttestationVerificationResult::kNotImplemented;
    Callback::Callback<DeviceAttestationVerifier::OnAttestationInformationVerification> attestationInformationVerificationCallback(
        OnAttestationInformationVerificationCallback, &attestationResult);

    Credentials::DeviceAttestationVerifier::AttestationInfo info(
        ByteSpan(attestationElementsTestVector), ByteSpan(attestationChallengeTestVector), ByteSpan(attestationSignatureTestVector),
        TestCerts::sTestCert_PAI_FFF1_8000_Cert, TestCerts::sTestCert_DAC_FFF1_8000_0004_Cert, ByteSpan(attestationNonceTestVector),
        static_cast<VendorId>(0xFFF1), 0x8000);
    verifier.VerifyAttestationInformation(info, &attestationInformationVerificationCallback);

    EXPECT_EQ(attestationResult, AttestationVerificationResult::kPaaNotFound);
}
