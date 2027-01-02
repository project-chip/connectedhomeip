/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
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
 *    @file
 *      FuzzTest harness for the X.509 helper surface of the crypto PAL
 *      (`CHIPCryptoPAL.h`): key-identifier, distinguished-name, VID/PID and
 *      CRL-distribution-point extraction, issuance-time comparison, resigned
 *      certificate matching, and CSR verification.
 *
 *      These helpers each parse a DER certificate independently of the chain
 *      validators. `FuzzChipCertPW.cpp` drives
 *      `Crypto::ValidateCertificateChain` and
 *      `Crypto::VerifyAttestationCertificateFormat` with P-256 certificates;
 *      the ML-DSA tests at the end of this file drive the same two functions
 *      with ML-DSA certificates.
 *
 *      Seeds come from the compiled attestation-certificate test vectors, not
 *      from a directory read, so they travel with the binary. They are attached
 *      to the individual domains, because only domain-level seeds are injected
 *      when the suite runs under the libFuzzer compatibility engine. Each pool
 *      leads with the coherent FFF1 chain (PAA_FFF1 -> PAI_FFF1_8000 ->
 *      DAC_FFF1_8000_0000): FuzzTest builds its pristine seed tuple from the
 *      first seed of each domain, so a mismatched lead would fail the parse and
 *      leave the helpers unreached.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <fuzztest/fuzztest_core.h>
#include <gtest/gtest.h>

#include <credentials/tests/CHIPAttCert_test_vectors.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>

#if CHIP_CRYPTO_OPENSSL && !CHIP_CRYPTO_BORINGSSL
#include <openssl/evp.h>
#endif

#if CHIP_CRYPTO_OPENSSL && !CHIP_CRYPTO_BORINGSSL && defined(EVP_PKEY_ML_DSA_44) && defined(EVP_PKEY_ML_DSA_65)
#include <algorithm>
#include <tuple>

#include <credentials/attestation_verifier/TestPAAStore.h>
#include <crypto/tests/MlDsaAttestationChain_test_vectors.h>
#include <lib/support/Base64.h>
#endif

#if CHIP_CRYPTO_PSA
#include <psa/crypto.h>
#endif

namespace {

using namespace chip;
using namespace chip::Crypto;
using namespace chip::TestCerts;
using namespace fuzztest;

using Bytes = std::vector<uint8_t>;

// The mbedTLS and PSA certificate backends import keys through PSA, which
// rejects every operation until the driver is initialized -- without this the
// CSR case would pass without verifying anything.
void EnsureInitialized()
{
    static const bool sInitialized = [] {
        VerifyOrDie(Platform::MemoryInit() == CHIP_NO_ERROR);
#if CHIP_CRYPTO_PSA
        VerifyOrDie(psa_crypto_init() == PSA_SUCCESS);
#endif
        return true;
    }();
    (void) sInitialized;
}

Bytes ToBytes(const ByteSpan & span)
{
    return Bytes(span.begin(), span.end());
}

// Matches the DER cap used by the other certificate harnesses.
constexpr size_t kMaxDerCertLen = 8192;

// Distinguished-name attributes are bounded by kMaxCertificateDistinguishedNameLength;
// allow twice that so over-long values are still exercised.
constexpr size_t kMaxAttributeStringLen = 2 * kMaxCertificateDistinguishedNameLength;

std::vector<Bytes> ToSeeds(const std::vector<ByteSpan> & spans)
{
    std::vector<Bytes> seeds;
    seeds.reserve(spans.size());
    for (const ByteSpan & span : spans)
    {
        seeds.push_back(ToBytes(span));
    }
    return seeds;
}

// Device attestation certificates, leading with the FFF1 chain leaf and
// followed by variants covering other vendor/product ids and every validity
// edge case the test corpus provides.
auto AnyDacCert()
{
    return Arbitrary<Bytes>()
        .WithMaxSize(kMaxDerCertLen)
        .WithSeeds(ToSeeds({
            sTestCert_DAC_FFF1_8000_0000_Cert,
            sTestCert_DAC_FFF1_8000_0004_Cert,
            sTestCert_DAC_FFF2_8001_0008_Cert,
            sTestCert_DAC_FFF2_8002_0017_Cert,
            sTestCert_DAC_FFF2_8003_0018_FB_Cert,
            sTestCert_DAC_FFF2_8004_001C_FB_Cert,
            sTestCert_DAC_FFF2_8004_0020_ValInPast_Cert,
            sTestCert_DAC_FFF2_8004_0021_ValInFuture_Cert,
            sTestCert_DAC_FFF2_8004_0030_Val1SecBefore_Cert,
            sTestCert_DAC_FFF2_8006_0034_ValInFuture_Cert,
        }));
}

// Product attestation intermediates, leading with the FFF1 chain issuer.
auto AnyPaiCert()
{
    return Arbitrary<Bytes>()
        .WithMaxSize(kMaxDerCertLen)
        .WithSeeds(ToSeeds({
            sTestCert_PAI_FFF1_8000_Cert,
            sTestCert_PAI_FFF2_8001_Cert,
            sTestCert_PAI_FFF2_8001_Resigned_Cert,
            sTestCert_PAI_FFF2_8001_ResignedSKIDDiff_Cert,
            sTestCert_PAI_FFF2_8001_ResignedSubjectDiff_Cert,
            sTestCert_PAI_FFF2_8004_FB_Cert,
            sTestCert_PAI_FFF2_8005_ValInPast_Cert,
            sTestCert_PAI_FFF2_8006_ValInFuture_Cert,
            sTestCert_PAI_FFF2_NoPID_Cert,
        }));
}

// Certificates that actually carry a CRL distribution point, in every shape the
// corpus provides: single/multiple DPs, multiple URIs, an HTTPS scheme, an
// over-long URI, a wrong URI prefix, and one/two CRL issuers.
auto AnyCdpCert()
{
    return Arbitrary<Bytes>()
        .WithMaxSize(kMaxDerCertLen)
        .WithSeeds(ToSeeds({
            sTestCert_DAC_FFF1_8000_0000_CDP_Issuer_PAA_FFF1_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_2DPs_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_2URIs_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_HTTPS_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_Long_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_Wrong_Prefix_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_2CRLIssuers_PAA_FFF1_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_CRL_Issuer_PAA_FFF1_2DPs_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_Issuer_PAA_NoVID_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_Issuer_PAI_FFF2_8004_Cert,
            sTestCert_DAC_FFF1_8000_0000_CDP_Issuer_PAI_FFF2_8004_Long_Cert,
            sTestCert_DAC_FFF1_8000_0000_2CDPs_Cert,
            sTestCert_DAC_FFF1_8000_0000_2CDPs_Issuer_PAA_FFF1_Cert,
            sTestCert_DAC_FFF1_8000_0000_2CDPs_Issuer_PAI_FFF2_8004_Cert,
        }));
}

// IsCertificateValidAtCurrentTime reads the wall clock, so its result is not
// reproducible across runs; only the absence of a crash is checked here.
void IssuanceTimeComparison(const Bytes & candidate, const Bytes & issuer)
{
    EnsureInitialized();

    const ByteSpan candidateSpan(candidate.data(), candidate.size());

    RETURN_SAFELY_IGNORED IsCertificateValidAtIssuance(candidateSpan, ByteSpan(issuer.data(), issuer.size()));
    RETURN_SAFELY_IGNORED IsCertificateValidAtCurrentTime(candidateSpan);
}

FUZZ_TEST(ChipCryptoPal, IssuanceTimeComparison).WithDomains(AnyDacCert(), AnyPaiCert());

void SerialNumberExtraction(const Bytes & cert)
{
    EnsureInitialized();

    uint8_t serialNumberBuf[kMaxCertificateSerialNumberLength] = { 0 };
    MutableByteSpan serialNumber(serialNumberBuf);
    RETURN_SAFELY_IGNORED ExtractSerialNumberFromX509Cert(ByteSpan(cert.data(), cert.size()), serialNumber);
}

FUZZ_TEST(ChipCryptoPal, SerialNumberExtraction).WithDomains(AnyDacCert());

void KeyIdentifierExtraction(const Bytes & cert)
{
    EnsureInitialized();

    const ByteSpan certSpan(cert.data(), cert.size());

    uint8_t skidBuf[kSubjectKeyIdentifierLength];
    MutableByteSpan skid(skidBuf);
    RETURN_SAFELY_IGNORED ExtractSKIDFromX509Cert(certSpan, skid);

    uint8_t akidBuf[kAuthorityKeyIdentifierLength];
    MutableByteSpan akid(akidBuf);
    RETURN_SAFELY_IGNORED ExtractAKIDFromX509Cert(certSpan, akid);
}

FUZZ_TEST(ChipCryptoPal, KeyIdentifierExtraction).WithDomains(AnyDacCert());

void CrlDistributionPointUriExtraction(const Bytes & cert)
{
    EnsureInitialized();

    char cdpBuf[kMaxCRLDistributionPointURLLength] = { '\0' };
    MutableCharSpan cdpUrl(cdpBuf);
    RETURN_SAFELY_IGNORED ExtractCRLDistributionPointURIFromX509Cert(ByteSpan(cert.data(), cert.size()), cdpUrl);
}

FUZZ_TEST(ChipCryptoPal, CrlDistributionPointUriExtraction).WithDomains(AnyCdpCert());

void CrlIssuerExtraction(const Bytes & cert)
{
    EnsureInitialized();

    uint8_t crlIssuerBuf[kMaxCertificateDistinguishedNameLength] = { 0 };
    MutableByteSpan crlIssuer(crlIssuerBuf);
    RETURN_SAFELY_IGNORED ExtractCDPExtensionCRLIssuerFromX509Cert(ByteSpan(cert.data(), cert.size()), crlIssuer);
}

FUZZ_TEST(ChipCryptoPal, CrlIssuerExtraction).WithDomains(AnyCdpCert());

void VidPidExtractionFromCert(const Bytes & cert)
{
    EnsureInitialized();

    AttestationCertVidPid vidPid;
    RETURN_SAFELY_IGNORED ExtractVIDPIDFromX509Cert(ByteSpan(cert.data(), cert.size()), vidPid);
}

FUZZ_TEST(ChipCryptoPal, VidPidExtractionFromCert).WithDomains(AnyDacCert());

auto AnyDNAttrType()
{
    return ElementOf({ DNAttrType::kUnspecified, DNAttrType::kCommonName, DNAttrType::kMatterVID, DNAttrType::kMatterPID });
}

// The attribute string is parsed as text (including the "Mvid:"/"Mpid:" prefixes
// embedded in a common name), so it is fuzzed as a free-form string rather than
// seeded from certificates.
void VidPidExtractionFromAttributeString(DNAttrType attrType, const std::string & attrString)
{
    EnsureInitialized();

    AttestationCertVidPid vidPid;
    AttestationCertVidPid vidPidFromCN;

    const ByteSpan attrSpan(reinterpret_cast<const uint8_t *>(attrString.data()), attrString.size());
    RETURN_SAFELY_IGNORED ExtractVIDPIDFromAttributeString(attrType, attrSpan, vidPid, vidPidFromCN);
}

FUZZ_TEST(ChipCryptoPal, VidPidExtractionFromAttributeString)
    .WithDomains(AnyDNAttrType(),
                 Arbitrary<std::string>()
                     .WithMaxSize(kMaxAttributeStringLen)
                     .WithSeeds({ "Mvid:FFF1", "Mpid:8000", "Mvid:FFF1 Mpid:8000", "Matter Test DAC 0000",
                                  "Mvid:", "Mvid:FFFF Mpid:FFFF" }));

void SubjectAndIssuerExtraction(const Bytes & cert)
{
    EnsureInitialized();

    const ByteSpan certSpan(cert.data(), cert.size());

    uint8_t subjectBuf[kMaxCertificateDistinguishedNameLength] = { 0 };
    MutableByteSpan subject(subjectBuf);
    RETURN_SAFELY_IGNORED ExtractSubjectFromX509Cert(certSpan, subject);

    uint8_t issuerBuf[kMaxCertificateDistinguishedNameLength] = { 0 };
    MutableByteSpan issuer(issuerBuf);
    RETURN_SAFELY_IGNORED ExtractIssuerFromX509Cert(certSpan, issuer);
}

FUZZ_TEST(ChipCryptoPal, SubjectAndIssuerExtraction).WithDomains(AnyDacCert());

// The resigned-certificate lookup walks a caller-supplied candidate list, so the
// list length is fuzzed alongside the reference certificate. The candidates are
// the resigned PAI variants, which are what the helper exists to match.
const ByteSpan kResignedCandidates[] = {
    sTestCert_PAI_FFF2_8001_Resigned_Cert,
    sTestCert_PAI_FFF2_8001_ResignedSKIDDiff_Cert,
    sTestCert_PAI_FFF2_8001_ResignedSubjectDiff_Cert,
    sTestCert_PAI_FFF2_NoPID_Resigned_Cert,
};

void ResignedCertificateLookup(const Bytes & cert, size_t candidateCount)
{
    EnsureInitialized();

    ByteSpan replacement;
    RETURN_SAFELY_IGNORED ReplaceCertIfResignedCertFound(ByteSpan(cert.data(), cert.size()), kResignedCandidates, candidateCount,
                                                         replacement);
}

FUZZ_TEST(ChipCryptoPal, ResignedCertificateLookup)
    .WithDomains(AnyPaiCert(), InRange<size_t>(0, MATTER_ARRAY_SIZE(kResignedCandidates)));

// A well-formed CSR, used as the lead seed so that mutations start from a
// structurally valid request.
const uint8_t kGoodCsr[] = {
    0x30, 0x81, 0xca, 0x30, 0x70, 0x02, 0x01, 0x00, 0x30, 0x0e, 0x31, 0x0c, 0x30, 0x0a, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x03,
    0x43, 0x53, 0x52, 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48,
    0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04, 0xa3, 0xbe, 0xa1, 0xf5, 0x42, 0x01, 0x07, 0x3c, 0x4b, 0x75, 0x85, 0xd8,
    0xe2, 0x98, 0xac, 0x2f, 0xf6, 0x98, 0xdb, 0xd9, 0x5b, 0xe0, 0x7e, 0xc1, 0x04, 0xd5, 0x73, 0xc5, 0xb0, 0x90, 0x77, 0x27, 0x00,
    0x1e, 0x22, 0xc7, 0x89, 0x5e, 0x4d, 0x75, 0x07, 0x89, 0x82, 0x0f, 0x49, 0xb6, 0x59, 0xd5, 0xc5, 0x15, 0x7d, 0x93, 0xe6, 0x80,
    0x5c, 0x70, 0x89, 0x0a, 0x43, 0x10, 0x3d, 0xeb, 0x3d, 0x4a, 0xa0, 0x00, 0x30, 0x0c, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d,
    0x04, 0x03, 0x02, 0x05, 0x00, 0x03, 0x48, 0x00, 0x30, 0x45, 0x02, 0x20, 0x1d, 0x86, 0x21, 0xb4, 0xc2, 0xe1, 0xa9, 0xf3, 0xbc,
    0xc8, 0x7c, 0xda, 0xb4, 0xb9, 0xc6, 0x8c, 0xd0, 0xe4, 0x9a, 0x9c, 0xef, 0x02, 0x93, 0x98, 0x27, 0x7e, 0x81, 0x21, 0x5d, 0x20,
    0x9d, 0x32, 0x02, 0x21, 0x00, 0x8b, 0x6b, 0x49, 0xb6, 0x7d, 0x3e, 0x67, 0x9e, 0xb1, 0x22, 0xd3, 0x63, 0x82, 0x40, 0x4f, 0x49,
    0xa4, 0xdc, 0x17, 0x35, 0xac, 0x4b, 0x7a, 0xbf, 0x52, 0x05, 0x58, 0x68, 0xe0, 0xaa, 0xd2, 0x8e,
};

void CertificateSigningRequestVerification(const Bytes & csr)
{
    EnsureInitialized();

    // The key is an output: on success it is filled in from the CSR.
    P256PublicKey csrPublicKey;
    RETURN_SAFELY_IGNORED VerifyCertificateSigningRequest(csr.data(), csr.size(), csrPublicKey);
}

FUZZ_TEST(ChipCryptoPal, CertificateSigningRequestVerification)
    .WithDomains(Arbitrary<Bytes>().WithMaxSize(kMaxDerCertLen).WithSeeds({ Bytes(kGoodCsr, kGoodCsr + sizeof(kGoodCsr)) }));

// Other backends reject ML-DSA certificates before the code these tests target.
#if CHIP_CRYPTO_OPENSSL && !CHIP_CRYPTO_BORINGSSL && defined(EVP_PKEY_ML_DSA_44) && defined(EVP_PKEY_ML_DSA_65)

// The ML-DSA vectors are PEM; decode the base64 body to DER.
Bytes PemToDer(const char * pem)
{
    const std::string text(pem);
    const size_t start = text.find('\n') + 1;
    const size_t end   = text.find("-----END CERTIFICATE-----", start);
    std::string base64;
    for (size_t i = start; i < end; ++i)
    {
        if (text[i] != '\n' && text[i] != '\r')
        {
            base64.push_back(text[i]);
        }
    }
    Bytes der(base64.size());
    const uint32_t size = Base64Decode32(base64.data(), static_cast<uint32_t>(base64.size()), der.data());
    VerifyOrDie(size != UINT32_MAX);
    der.resize(size);
    return der;
}

// PAIs signed with ecdsa-with-SHA256 that the attestation checks treat as edge
// cases: a 256-bit EC key on a curve other than P-256, a P-384 key, and a P-256
// key with an extension that the format check does not examine.
constexpr char kSecp256k1PaiPem[]                = R"(-----BEGIN CERTIFICATE-----
MIIBjjCCATSgAwIBAgIIMqmA7APjot0wCgYIKoZIzj0EAwIwGDEWMBQGA1UEAwwN
VGVzdCBQQUEgUDI1NjAeFw0yNjEyMDkxMjMyMzVaFw0zNjEyMDYxMjMyMzVaMB0x
GzAZBgNVBAMMElRlc3QgUEFJIHNlY3AyNTZrMTBWMBAGByqGSM49AgEGBSuBBAAK
A0IABEnz+Tss6PkIi7DKr2251amMmfv1zp2DWoH7MpbU/RIVOfDUnA58kCTAWys6
hDNhtusYOpVEhOGTfwAOShoOXlqjZjBkMBIGA1UdEwEB/wQIMAYBAf8CAQAwDgYD
VR0PAQH/BAQDAgEGMB0GA1UdDgQWBBRfUOd4mfN3dE/zquNrUOKJoXQ1TDAfBgNV
HSMEGDAWgBQRjPubJzCgyYYEqqpvlayrWUqusDAKBggqhkjOPQQDAgNIADBFAiAp
lAXRHylBHSkvR1qDGsQcSllL3Ml+6xWsDg/e0dW9JAIhAOT8pEiFrII4B5gzq9gW
e53emP/CGNllYwX+/CDg1J9z
-----END CERTIFICATE-----
)";
constexpr char kP384PaiPem[]                     = R"(-----BEGIN CERTIFICATE-----
MIIBqzCCAVCgAwIBAgIJAO5jOIO5iDN3MAoGCCqGSM49BAMCMBgxFjAUBgNVBAMM
DVRlc3QgUEFBIFAyNTYwHhcNMjYxMjA5MTIzMjM1WhcNMzYxMjA2MTIzMjM1WjAY
MRYwFAYDVQQDDA1UZXN0IFBBSSBwMzg0MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAE
5OBCzKQUlEBYHbgtNqf4jlptX21iymQFb/RoEyg4Dro47LFHc1B+0CRj/tGd8zwL
Qs4w9O+iFT6aKLPTzMtSUW6NXlCgY7irp0MHuq4m/e8MRHvh9TD+bbt3xRLbYcos
o2YwZDASBgNVHRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4E
FgQUmi8GDZ6VcRVpJi63DozmVlp3KFEwHwYDVR0jBBgwFoAUEYz7mycwoMmGBKqq
b5Wsq1lKrrAwCgYIKoZIzj0EAwIDSQAwRgIhAJLJdxdnoGdrxNhCSgGnKEZeKNRP
01OxOjzFyHhgZ9cgAiEA99Uj8PeOeGe5OOTMEOHb25aiTfnNBYYlp/QcHTqecTw=
-----END CERTIFICATE-----
)";
constexpr char kP256PaiWithExtendedKeyUsagePem[] = R"(-----BEGIN CERTIFICATE-----
MIIBozCCAUqgAwIBAgIIX/jMin5x9dcwCgYIKoZIzj0EAwIwGDEWMBQGA1UEAwwN
VGVzdCBQQUEgUDI1NjAeFw0yNjEyMDkxMjMyMzVaFw0zNjEyMDYxMjMyMzVaMBsx
GTAXBgNVBAMMEFRlc3QgUEFJIHAyNTZla3UwWTATBgcqhkjOPQIBBggqhkjOPQMB
BwNCAATm950jP7ywcpPSCgjbTF9Kx4aDwG3rkEwDmUG7iJ6OIQd2GkYMdmUJgDcl
Cq29LDyVn4k4OxnwxOvzV73XnGZuo3sweTASBgNVHRMBAf8ECDAGAQH/AgEAMA4G
A1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQU2UgP9xRzB04JGp0W3vSMVhExpIMwHwYD
VR0jBBgwFoAUEYz7mycwoMmGBKqqb5Wsq1lKrrAwEwYDVR0lBAwwCgYIKwYBBQUH
AwIwCgYIKoZIzj0EAwIDRwAwRAIgHNGfjbBLzvTtKDWQpW8XHysM4SqVo+6N407I
VHqdVZ8CIAr4LN17YktkGp4gs40f7LZT1LYDyG/bQJIsGbODWdZ3
-----END CERTIFICATE-----
)";

using AttestationChain = std::tuple<Bytes, Bytes, Bytes>;

// Each tuple is (PAA, PAI, DAC). The first five are the valid PQC Phase 1
// combinations. The next two use the PAIs that are stronger than their issuer;
// the vectors hold no DAC issued by either PAI and no PAA for the second, so
// the certificates of these two tuples do not chain. The last two are a chain
// whose DAC carries an ML-DSA key and a chain with no PAI.
std::vector<AttestationChain> MlDsaChainSeeds()
{
    return {
        { PemToDer(kMlDsa65PaaPem), PemToDer(kMlDsa65PaiPem), PemToDer(kMlDsa65PaiDacPem) },
        { PemToDer(kMlDsa65PaaPem), PemToDer(kMlDsa44PaiUnderMlDsa65PaaPem), PemToDer(kMlDsa44PaiUnderMlDsa65PaaDacPem) },
        { PemToDer(kMlDsa65PaaPem), PemToDer(kP256PaiUnderMlDsa65PaaPem), PemToDer(kP256PaiUnderMlDsa65PaaDacPem) },
        { PemToDer(kMlDsa44PaaPem), PemToDer(kMlDsa44PaiPem), PemToDer(kMlDsa44PaiDacPem) },
        { PemToDer(kMlDsa44PaaPem), PemToDer(kP256PaiUnderMlDsa44PaaPem), PemToDer(kP256PaiUnderMlDsa44PaaDacPem) },
        { PemToDer(kMlDsa44PaaPem), PemToDer(kMlDsa65PaiUnderMlDsa44PaaPem), PemToDer(kMlDsa44PaiDacPem) },
        { ToBytes(sTestCert_PAA_FFF1_Cert), PemToDer(kMlDsa65PaiUnderP256PaaPem), PemToDer(kMlDsa65PaiDacPem) },
        { PemToDer(kMlDsa44PaaPem), PemToDer(kMlDsa44PaiPem), PemToDer(kMlDsa44KeyedDacPem) },
        { PemToDer(kMlDsa44PaaPem), Bytes(), PemToDer(kMlDsa44PaiDacPem) },
    };
}

std::vector<Bytes> MlDsaCertSeeds()
{
    std::vector<Bytes> seeds;
    for (const char * pem :
         { kMlDsa65PaaPem, kMlDsa65PaiPem, kMlDsa65PaiDacPem, kMlDsa44PaiUnderMlDsa65PaaPem, kMlDsa44PaiUnderMlDsa65PaaDacPem,
           kP256PaiUnderMlDsa65PaaPem, kMlDsa44PaaPem, kMlDsa44PaiPem, kMlDsa44PaiDacPem, kP256PaiUnderMlDsa44PaaPem,
           kMlDsa65PaiUnderMlDsa44PaaPem, kMlDsa65PaiUnderP256PaaPem, kMlDsa44KeyedDacPem, kSecp256k1PaiPem, kP384PaiPem,
           kP256PaiWithExtendedKeyUsagePem })
    {
        seeds.push_back(PemToDer(pem));
    }
    return seeds;
}

// DER encodings of the id-ml-dsa-44 and id-ml-dsa-65 OIDs (NIST CSOR 2.16.840.1.101.3.4.3.17 and .18).
constexpr uint8_t kMlDsa44Oid[] = { 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x03, 0x11 };
constexpr uint8_t kMlDsa65Oid[] = { 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x03, 0x12 };

bool ContainsOid(const Bytes & cert, ByteSpan oid)
{
    return std::search(cert.begin(), cert.end(), oid.begin(), oid.end()) != cert.end();
}

// The seed sets keep loading and every FUZZ_TEST keeps passing if the vectors
// are replaced by P-256 certificates, so check their content and not only their count.
TEST(ChipCryptoPal, MlDsaSeedsCoverBothParameterSets)
{
    const std::vector<AttestationChain> chains = MlDsaChainSeeds();
    const std::vector<Bytes> certs             = MlDsaCertSeeds();

    for (ByteSpan oid : { ByteSpan(kMlDsa44Oid), ByteSpan(kMlDsa65Oid) })
    {
        EXPECT_TRUE(std::any_of(chains.begin(), chains.end(), [oid](const AttestationChain & chain) {
            return ContainsOid(std::get<0>(chain), oid) && ContainsOid(std::get<1>(chain), oid);
        }));
        EXPECT_TRUE(std::any_of(certs.begin(), certs.end(), [oid](const Bytes & cert) { return ContainsOid(cert, oid); }));
    }
}

auto AnyMlDsaCert()
{
    return Arbitrary<Bytes>().WithMaxSize(kMaxDerCertLen).WithSeeds(MlDsaCertSeeds());
}

// The three parameters share one tuple domain so that a seed keeps its
// certificates together; per-parameter seeds would pair certificates from
// different chains.
void MlDsaAttestationChainValidation(const Bytes & paa, const Bytes & pai, const Bytes & dac)
{
    EnsureInitialized();

    CertificateChainValidationResult result = CertificateChainValidationResult::kSuccess;
    RETURN_SAFELY_IGNORED ValidateCertificateChain(paa.data(), paa.size(), pai.data(), pai.size(), dac.data(), dac.size(), result);
}

FUZZ_TEST(ChipCryptoPal, MlDsaAttestationChainValidation)
    .WithDomains(TupleOf(Arbitrary<Bytes>().WithMaxSize(kMaxDerCertLen), Arbitrary<Bytes>().WithMaxSize(kMaxDerCertLen),
                         Arbitrary<Bytes>().WithMaxSize(kMaxDerCertLen))
                     .WithSeeds(MlDsaChainSeeds()));

void MlDsaAttestationCertFormat(const Bytes & cert, AttestationCertType certType)
{
    EnsureInitialized();

    RETURN_SAFELY_IGNORED VerifyAttestationCertificateFormat(ByteSpan(cert.data(), cert.size()), certType);
}

FUZZ_TEST(ChipCryptoPal, MlDsaAttestationCertFormat)
    .WithDomains(AnyMlDsaCert(), ElementOf({ AttestationCertType::kPAA, AttestationCertType::kPAI, AttestationCertType::kDAC }));

// The extractors the attestation verifier runs on a PAI or PAA, fed ML-DSA
// certificates whose SubjectPublicKeyInfo and signature are larger than any
// P-256 certificate.
void MlDsaCertExtraction(const Bytes & cert)
{
    EnsureInitialized();

    const ByteSpan certSpan(cert.data(), cert.size());

    uint8_t kidBuf[kSubjectKeyIdentifierLength];
    MutableByteSpan skid(kidBuf);
    RETURN_SAFELY_IGNORED ExtractSKIDFromX509Cert(certSpan, skid);
    MutableByteSpan akid(kidBuf);
    RETURN_SAFELY_IGNORED ExtractAKIDFromX509Cert(certSpan, akid);

    AttestationCertVidPid vidpid;
    RETURN_SAFELY_IGNORED ExtractVIDPIDFromX509Cert(certSpan, vidpid);

    uint8_t dnBuf[kMaxCertificateDistinguishedNameLength];
    MutableByteSpan subject(dnBuf);
    RETURN_SAFELY_IGNORED ExtractSubjectFromX509Cert(certSpan, subject);

    uint8_t serialBuf[kMaxCertificateSerialNumberLength];
    MutableByteSpan serial(serialBuf);
    RETURN_SAFELY_IGNORED ExtractSerialNumberFromX509Cert(certSpan, serial);

    RETURN_SAFELY_IGNORED IsCertificateValidAtCurrentTime(certSpan);
}

FUZZ_TEST(ChipCryptoPal, MlDsaCertExtraction).WithDomains(AnyMlDsaCert());

#endif // ML-DSA attestation support

} // namespace
