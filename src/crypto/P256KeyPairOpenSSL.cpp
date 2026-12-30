/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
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
 *      openSSL based implementation of CHIP crypto primitives
 */

#include "CHIPCryptoPAL.h"
#include "CHIPCryptoPALOpenSSL.h"

#include <limits>
#include <type_traits>
#include <utility>

#if !CHIP_CRYPTO_BORINGSSL && defined(OPENSSL_VERSION_NUMBER) && OPENSSL_VERSION_NUMBER >= 0x30000000L
#include <openssl/core_names.h>
#include <openssl/params.h>
#elif CHIP_CRYPTO_BORINGSSL
#include <openssl/aead.h>
#endif

#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>

#include <lib/core/CHIPSafeCasts.h>
#include <lib/support/BufferWriter.h>
#include <lib/support/BytesToHex.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/SafeInt.h>

namespace chip {
namespace Crypto {

// Stores evp_pkey in context, which takes its own reference.
static CHIP_ERROR store_EVP_PKEY(const ScopedEvpPkey & evp_pkey, P256KeypairContext * context)
{
    VerifyOrReturnError(EVP_PKEY_up_ref(evp_pkey.get()) == 1, CHIP_ERROR_INTERNAL);
    *SafePointerCast<EVP_PKEY **>(context) = evp_pkey.get();
    return CHIP_NO_ERROR;
}

// Builds an EVP_PKEY from the private scalar and public point, and stores it in context.
static CHIP_ERROR create_EVP_PKEY(int nid, const BIGNUM * private_key, const P256PublicKey & public_key,
                                  P256KeypairContext * context)
{
    // BoringSSL has no EVP_PKEY_fromdata, and OpenSSL 3.0 deprecates the EC_KEY functions.
#if CHIP_CRYPTO_BORINGSSL || OPENSSL_VERSION_NUMBER < 0x30000000L
    ScopedEcKey ec_key(EC_KEY_new_by_curve_name(nid));
    VerifyOrReturnError(ec_key, CHIP_ERROR_INTERNAL);

    const EC_GROUP * group = EC_KEY_get0_group(ec_key.get());
    ScopedEcPoint point(EC_POINT_new(group));
    VerifyOrReturnError(point, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(EC_POINT_oct2point(group, point.get(), Uint8::to_const_uchar(public_key), public_key.Length(), nullptr) ==
                            1,
                        CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(EC_KEY_set_public_key(ec_key.get(), point.get()) == 1, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(EC_KEY_set_private_key(ec_key.get(), private_key) == 1, CHIP_ERROR_INTERNAL);

    ScopedEvpPkey evp_pkey(EVP_PKEY_new());
    VerifyOrReturnError(evp_pkey, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(EVP_PKEY_set1_EC_KEY(evp_pkey.get(), ec_key.get()) == 1, CHIP_ERROR_INTERNAL);
#else
    ScopedEvpPkeyCtx import_ctx(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
    VerifyOrReturnError(import_ctx, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(EVP_PKEY_fromdata_init(import_ctx.get()) == 1, CHIP_ERROR_INTERNAL);

    // OSSL_PARAM integers are in native byte order.
    uint8_t native_private_key[kP256_PrivateKey_Length];
    auto wipePrivateKey = ScopeExit([&] { ClearSecretData(native_private_key); });
    VerifyOrReturnError(BN_bn2nativepad(private_key, native_private_key, sizeof(native_private_key)) ==
                            static_cast<int>(sizeof(native_private_key)),
                        CHIP_ERROR_INTERNAL);

    // OSSL_PARAM_construct_* take non-const pointers, but EVP_PKEY_fromdata only reads through them.
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME, const_cast<char *>(OBJ_nid2sn(nid)), 0),
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, const_cast<uint8_t *>(public_key.ConstBytes()),
                                          public_key.Length()),
        OSSL_PARAM_construct_BN(OSSL_PKEY_PARAM_PRIV_KEY, native_private_key, sizeof(native_private_key)),
        OSSL_PARAM_construct_end(),
    };

    // OpenSSL before 3.0.2 leaves an allocated key in raw_pkey when the import fails.
    EVP_PKEY * raw_pkey = nullptr;
    const int result    = EVP_PKEY_fromdata(import_ctx.get(), &raw_pkey, EVP_PKEY_KEYPAIR, params);
    ScopedEvpPkey evp_pkey(raw_pkey);
    VerifyOrReturnError(result == 1, CHIP_ERROR_INTERNAL);
#endif

    return store_EVP_PKEY(evp_pkey, context);
}

// The context keeps ownership of the returned key.
static inline EVP_PKEY * to_EVP_PKEY(const P256KeypairContext * context)
{
    return *SafePointerCast<EVP_PKEY * const *>(context);
}

// Reads the private key as big-endian bytes. The caller has to wipe out_private_key, also on failure.
static CHIP_ERROR get_private_key(const EVP_PKEY * evp_pkey, uint8_t (&out_private_key)[kP256_PrivateKey_Length])
{
#if CHIP_CRYPTO_BORINGSSL || OPENSSL_VERSION_NUMBER < 0x30000000L
    const EC_KEY * ec_key = EVP_PKEY_get0_EC_KEY(evp_pkey);
    VerifyOrReturnError(ec_key != nullptr, CHIP_ERROR_INTERNAL);

    const BIGNUM * private_key = EC_KEY_get0_private_key(ec_key);
    VerifyOrReturnError(private_key != nullptr, CHIP_ERROR_INTERNAL);

    const int size = BN_bn2binpad(private_key, out_private_key, sizeof(out_private_key));
#else
    // EVP_PKEY_get_bn_param does not wipe its temporary buffer before OpenSSL 3.0.9 and 3.1.1.
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_BN(OSSL_PKEY_PARAM_PRIV_KEY, out_private_key, sizeof(out_private_key)),
        OSSL_PARAM_construct_end(),
    };
    VerifyOrReturnError(EVP_PKEY_get_params(evp_pkey, params) == 1, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(OSSL_PARAM_modified(&params[0]) == 1, CHIP_ERROR_INTERNAL);

    // OSSL_PARAM integers are in native byte order; convert to big-endian.
    BIGNUM * private_key = nullptr;
    VerifyOrReturnError(OSSL_PARAM_get_BN(&params[0], &private_key) == 1, CHIP_ERROR_INTERNAL);
    const int size = BN_bn2binpad(private_key, out_private_key, sizeof(out_private_key));
    BN_clear_free(private_key);
#endif
    VerifyOrReturnError(size == static_cast<int>(sizeof(out_private_key)), CHIP_ERROR_INTERNAL);
    return CHIP_NO_ERROR;
}

// Encode an ECDSA_SIG (r, s) pair as a raw P256ECDSASignature (r || s, each zero-padded to kP256_FE_Length).
static CHIP_ERROR encode_signature(const ECDSA_SIG * sig, P256ECDSASignature & out_signature)
{
    const BIGNUM * r = nullptr;
    const BIGNUM * s = nullptr;
    ECDSA_SIG_get0(sig, &r, &s); // sig keeps ownership of r and s
    VerifyOrReturnError((r != nullptr) && (s != nullptr), CHIP_ERROR_INTERNAL);

    VerifyOrReturnError(BN_bn2binpad(r, out_signature.Bytes(), kP256_FE_Length) == kP256_FE_Length, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(BN_bn2binpad(s, out_signature.Bytes() + kP256_FE_Length, kP256_FE_Length) == kP256_FE_Length,
                        CHIP_ERROR_INTERNAL);
    return out_signature.SetLength(kP256_ECDSA_Signature_Length_Raw);
}

CHIP_ERROR P256Keypair::ECDSA_sign_msg(const uint8_t * msg, const size_t msg_length, P256ECDSASignature & out_signature) const
{
    CHIP_ERROR error = CHIP_NO_ERROR;
    int nid          = NID_undef;
    ECDSA_SIG * sig  = nullptr;
    ScopedEvpMdCtx md_ctx;

    VerifyOrReturnError((msg != nullptr) && (msg_length > 0), CHIP_ERROR_INVALID_ARGUMENT);

    ERR_clear_error();

    static_assert(P256ECDSASignature::Capacity() >= kP256_ECDSA_Signature_Length_Raw, "P256ECDSASignature must be large enough");
    VerifyOrExit(mInitialized, error = CHIP_ERROR_UNINITIALIZED);
    nid = GetNidForCurve(MapECName(mPublicKey.Type()));
    VerifyOrExit(nid != NID_undef, error = CHIP_ERROR_INVALID_ARGUMENT);

    md_ctx.reset(EVP_MD_CTX_new());
    VerifyOrExit(md_ctx, error = CHIP_ERROR_INTERNAL);
    VerifyOrExit(EVP_DigestSignInit(md_ctx.get(), nullptr, EVP_sha256(), nullptr, to_EVP_PKEY(&mKeypair)) == 1,
                 error = CHIP_ERROR_INTERNAL);

    // EVP_DigestSign produces a DER-encoded ECDSA signature; decode it to raw (r || s).
    {
        uint8_t der_sig[kMax_ECDSA_Signature_Length_Der];
        size_t der_sig_len = sizeof(der_sig);
        VerifyOrExit(EVP_DigestSign(md_ctx.get(), der_sig, &der_sig_len, msg, msg_length) == 1, error = CHIP_ERROR_INTERNAL);
        // OpenSSL can report success with an out-of-range length if encoding the signature fails.
        VerifyOrExit(der_sig_len <= sizeof(der_sig), error = CHIP_ERROR_INTERNAL);

        const uint8_t * p = der_sig;
        sig               = d2i_ECDSA_SIG(nullptr, &p, static_cast<long>(der_sig_len));
        VerifyOrExit(sig != nullptr, error = CHIP_ERROR_INTERNAL);
        error = encode_signature(sig, out_signature);
    }

exit:
    if (sig != nullptr)
    {
        ECDSA_SIG_free(sig);
    }

    if (error != CHIP_NO_ERROR)
    {
        SSLErrorLog();
    }

    return error;
}

#if !CHIP_CRYPTO_BORINGSSL && defined(OPENSSL_VERSION_NUMBER) && OPENSSL_VERSION_NUMBER >= 0x30200000L

// OpenSSL 3.2+ natively supports deterministic ECDSA (RFC 6979) via the EVP signing API.
CHIP_ERROR P256Keypair::ECDSA_sign_msg_det(const uint8_t * msg, size_t msg_length, P256ECDSASignature & out_signature) const
{
    VerifyOrReturnError((msg != nullptr) && (msg_length > 0), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(mInitialized, CHIP_ERROR_UNINITIALIZED);

    ERR_clear_error();

    CHIP_ERROR error = CHIP_NO_ERROR;
    ScopedEvpMdCtx md_ctx;

    md_ctx.reset(EVP_MD_CTX_new());
    VerifyOrExit(md_ctx, error = CHIP_ERROR_INTERNAL);

    {
        // EVP_DigestSignInit sets pkey_ctx; it is owned by md_ctx and must not be freed separately.
        EVP_PKEY_CTX * pkey_ctx = nullptr;
        VerifyOrExit(EVP_DigestSignInit(md_ctx.get(), &pkey_ctx, EVP_sha256(), nullptr, to_EVP_PKEY(&mKeypair)) == 1,
                     error = CHIP_ERROR_INTERNAL);

        // Request deterministic nonce generation (RFC 6979).
        // Ensure OSSL_SIGNATURE_PARAM_NONCE_TYPE is understood by the signature provider,
        // otherwise we could end up silently creating a non-deterministic signature,
        // because EVP_PKEY_CTX_set_params() silently ignores parameters it doesn't understand.
        const OSSL_PARAM * settable = EVP_PKEY_CTX_settable_params(pkey_ctx);
        VerifyOrExit(settable != nullptr && OSSL_PARAM_locate_const(settable, OSSL_SIGNATURE_PARAM_NONCE_TYPE) != nullptr,
                     ChipLogError(Crypto, "OSSL_SIGNATURE_PARAM_NONCE_TYPE not supported by provider context");
                     error = CHIP_ERROR_UNSUPPORTED_CHIP_FEATURE);
        unsigned int nonce_type = 1;
        OSSL_PARAM params[]     = {
            OSSL_PARAM_construct_uint(OSSL_SIGNATURE_PARAM_NONCE_TYPE, &nonce_type),
            OSSL_PARAM_END,
        };
        VerifyOrExit(EVP_PKEY_CTX_set_params(pkey_ctx, params) == 1, error = CHIP_ERROR_INTERNAL);
    }

    // EVP_DigestSign produces a DER-encoded ECDSA signature; decode it to raw (r || s).
    {
        uint8_t der_sig[kP256_ECDSA_Signature_Length_Raw + 16]; // DER overhead is at most ~8 bytes for P-256
        size_t der_sig_len = sizeof(der_sig);
        VerifyOrExit(EVP_DigestSign(md_ctx.get(), der_sig, &der_sig_len, msg, msg_length) == 1, error = CHIP_ERROR_INTERNAL);
        // OpenSSL can report success with an out-of-range length if encoding the signature fails.
        VerifyOrExit(der_sig_len <= sizeof(der_sig), error = CHIP_ERROR_INTERNAL);

        const uint8_t * p = der_sig;
        ECDSA_SIG * sig   = d2i_ECDSA_SIG(nullptr, &p, static_cast<long>(der_sig_len));
        VerifyOrExit(sig != nullptr, error = CHIP_ERROR_INTERNAL);
        error = encode_signature(sig, out_signature);
        ECDSA_SIG_free(sig);
    }

exit:
    if (error != CHIP_NO_ERROR)
    {
        SSLErrorLog();
    }
    return error;
}

#elif CHIP_CRYPTO_BORINGSSL

// BoringSSL removed RFC 6979 support, so we implement it manually:
// derive k per RFC 6979 section 3.2, then sign with an explicit nonce.

// Constant-time helper: returns (v != 0) ? ~0 : 0
static inline unsigned int ct_nonzero_mask(unsigned int v)
{
    return -((v | -v) >> (std::numeric_limits<decltype(v)>::digits - 1));
}

// Constant-time buffer comparison: returns (a >= b) ? ~0 : 0
// where a and b are interpreted as big-endian unsigned integers.
static unsigned int ct_buffer_gte(const volatile uint8_t * a, const volatile uint8_t * b, size_t n)
{
    // Loosely based on mbedtls_ct_memcmp() from third_party/mbedtls/repo/library/constant_time.c
    unsigned int diff = 0;
    for (size_t i = 0; i < n; i++)
    {
        unsigned int x = a[i], y = b[i];
        diff |= ~ct_nonzero_mask(diff) & (x - y);
    }

    // If a < b, the first byte difference will be negative, i.e. have MSB == 1,
    // so extract the MSB, spread it to all bits via unary minus, and invert.
    return ~-(diff >> (std::numeric_limits<decltype(diff)>::digits - 1));
}

// HMAC_K(V || sep || x || h1_reduced) -> K, used in RFC 6979 steps d and f.
static bool rfc6979_hmac_update_kv(uint8_t K[kSHA256_Hash_Length], const uint8_t V[kSHA256_Hash_Length], uint8_t sep,
                                   const uint8_t x[kP256_FE_Length], const uint8_t h1_reduced[kP256_FE_Length])
{
    HMAC_CTX * ctx = HMAC_CTX_new();
    VerifyOrReturnValue(ctx != nullptr, false);
    unsigned int len = kSHA256_Hash_Length;
    bool ok          = HMAC_Init_ex(ctx, K, kSHA256_Hash_Length, EVP_sha256(), nullptr) && //
        HMAC_Update(ctx, V, kSHA256_Hash_Length) &&                                        //
        HMAC_Update(ctx, &sep, 1) &&                                                       //
        HMAC_Update(ctx, x, kP256_FE_Length) &&                                            //
        HMAC_Update(ctx, h1_reduced, kP256_FE_Length) &&                                   //
        HMAC_Final(ctx, K, &len);
    HMAC_CTX_free(ctx);
    return ok;
}

// RFC 6979 section 3.2 - Deterministic k generation for ECDSA with HMAC-SHA256.
// For P-256 with SHA-256, qlen == hlen == 256 bits, so int2octets is the identity
// on 32-byte values. bits2octets requires reducing the hash modulo the group order.
//
// Derives a valid nonce k in [1, order) and writes it as 32 big-endian bytes to out_k.
// The private key x and hash h1 must each be exactly kP256_FE_Length bytes.
static CHIP_ERROR rfc6979_derive_k(const EC_KEY * ec_key, const uint8_t x[kP256_FE_Length], const uint8_t h1[kSHA256_Hash_Length],
                                   uint8_t out_k[kP256_FE_Length])
{
    unsigned int success = 0;
    CHIP_ERROR error     = CHIP_NO_ERROR;
    memset(out_k, 0x00, kP256_FE_Length);

    // Serialize the group order for constant-time comparison in the candidate loop below.
    uint8_t order[kP256_FE_Length];
    const EC_GROUP * group  = EC_KEY_get0_group(ec_key);
    const BIGNUM * order_bn = EC_GROUP_get0_order(group);
    VerifyOrReturnError(group != nullptr && order_bn != nullptr, CHIP_ERROR_INTERNAL);
    VerifyOrReturnError(BN_bn2binpad(order_bn, order, sizeof(order)) == sizeof(order), CHIP_ERROR_INTERNAL);

    BN_CTX * bn_ctx = BN_CTX_new();
    VerifyOrReturnError(bn_ctx != nullptr, CHIP_ERROR_INTERNAL);
    BN_CTX_start(bn_ctx);

    // bits2octets(h1): reduce hash modulo the group order
    uint8_t h1_reduced[kP256_FE_Length];
    {
        BIGNUM * h1_bn = BN_CTX_get(bn_ctx);
        VerifyOrExit(h1_bn != nullptr, error = CHIP_ERROR_INTERNAL);
        VerifyOrExit(BN_bin2bn(h1, kSHA256_Hash_Length, h1_bn) != nullptr, error = CHIP_ERROR_INTERNAL);
        VerifyOrExit(BN_nnmod(h1_bn, h1_bn, order_bn, bn_ctx) == 1, error = CHIP_ERROR_INTERNAL);
        VerifyOrExit(BN_bn2binpad(h1_bn, h1_reduced, sizeof(h1_reduced)) == sizeof(h1_reduced), error = CHIP_ERROR_INTERNAL);
    }

    // Steps b-c: initialize V and K
    uint8_t V[kSHA256_Hash_Length];
    memset(V, 0x01, sizeof(V));

    uint8_t K[kSHA256_Hash_Length];
    memset(K, 0x00, sizeof(K));

    // Step d: K = HMAC_K(V || 0x00 || int2octets(x) || bits2octets(h1))
    VerifyOrExit(rfc6979_hmac_update_kv(K, V, 0x00, x, h1_reduced), error = CHIP_ERROR_INTERNAL);

    // Step e: V = HMAC_K(V)
    VerifyOrExit(HMAC(EVP_sha256(), K, sizeof(K), V, sizeof(V), V, nullptr) != nullptr, error = CHIP_ERROR_INTERNAL);

    // Step f: K = HMAC_K(V || 0x01 || int2octets(x) || bits2octets(h1))
    VerifyOrExit(rfc6979_hmac_update_kv(K, V, 0x01, x, h1_reduced), error = CHIP_ERROR_INTERNAL);

    // Step g: V = HMAC_K(V)
    VerifyOrExit(HMAC(EVP_sha256(), K, sizeof(K), V, sizeof(V), V, nullptr) != nullptr, error = CHIP_ERROR_INTERNAL);

    // Step h: Generate candidate k, retrying if k is not in [1, order).
    // For P-256/SHA-256, one HMAC output (256 bits) == qlen, so one iteration
    // of the inner loop suffices to produce a candidate. bits2int is the identity
    // since qlen == hlen.
    // This logic needs to be constant-time to avoid leaking information about k
    // from either the numeric comparison operation to the order, or via the
    // number of candidates that had to be tested. The probability of rejection is
    // about 1 in 2^32 per round, so with our limit of 8 rounds, the chance of
    // failure is approximately 1 in 2^256 (10^77).
    for (int attempt = 0; attempt < 8; attempt++)
    {
        // Generate candidate: V = HMAC_K(V)
        VerifyOrExit(HMAC(EVP_sha256(), K, sizeof(K), V, sizeof(V), V, nullptr) != nullptr, error = CHIP_ERROR_INTERNAL);

        // V is our result if it's in range [1, order) and we weren't already successful.
        // This is equivalent to !success && !(0 >= V) && !(V >= order)
        // Instead of a conditional memcpy(out_k, V) bitwise or everything together with the result mask.
        constexpr auto zero = FixedByteSpan<kP256_FE_Length>().data(); // shared buffer of zeroes
        unsigned int result = ~success & ~ct_buffer_gte(zero, V, kP256_FE_Length) & ~ct_buffer_gte(V, order, kP256_FE_Length);
        for (size_t b = 0; b < kP256_FE_Length; b++)
        {
            out_k[b] |= V[b] & result;
        }
        success |= result;

        // RFC 6979 step h.3: K = HMAC_K(V || 0x00), V = HMAC_K(V)
        {
            HMAC_CTX * ctx = HMAC_CTX_new();
            VerifyOrExit(ctx != nullptr, error = CHIP_ERROR_INTERNAL);
            unsigned int len = sizeof(K);
            uint8_t sep      = 0x00;
            bool ok          = HMAC_Init_ex(ctx, K, sizeof(K), EVP_sha256(), nullptr) && //
                HMAC_Update(ctx, V, sizeof(V)) &&                                        //
                HMAC_Update(ctx, &sep, 1) &&                                             //
                HMAC_Final(ctx, K, &len);
            HMAC_CTX_free(ctx);
            VerifyOrExit(ok, error = CHIP_ERROR_INTERNAL);
        }
        VerifyOrExit(HMAC(EVP_sha256(), K, sizeof(K), V, sizeof(V), V, nullptr) != nullptr, error = CHIP_ERROR_INTERNAL);
    }

    VerifyOrExit(success, error = CHIP_ERROR_INTERNAL);

exit:
    ClearSecretData(V);
    ClearSecretData(K);
    ClearSecretData(h1_reduced);
    BN_CTX_end(bn_ctx);
    BN_CTX_free(bn_ctx);
    return error;
}

CHIP_ERROR P256Keypair::ECDSA_sign_msg_det(const uint8_t * msg, size_t msg_length, P256ECDSASignature & out_signature) const
{
    VerifyOrReturnError((msg != nullptr) && (msg_length > 0), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(mInitialized, CHIP_ERROR_UNINITIALIZED);

    ERR_clear_error();

    CHIP_ERROR error = CHIP_NO_ERROR;
    ECDSA_SIG * sig  = nullptr;

    // Step a: h1 = Hash(msg)
    uint8_t h1[kSHA256_Hash_Length];
    SHA256(msg, msg_length, h1);

    const EC_KEY * ec_key = EVP_PKEY_get0_EC_KEY(to_EVP_PKEY(&mKeypair));
    VerifyOrExit(ec_key != nullptr, error = CHIP_ERROR_INTERNAL);

    // Extract private key as big-endian bytes: int2octets(x)
    uint8_t x[kP256_FE_Length];
    {
        const BIGNUM * privkey_bn = EC_KEY_get0_private_key(ec_key);
        VerifyOrExit(privkey_bn != nullptr, error = CHIP_ERROR_INTERNAL);
        VerifyOrExit(BN_bn2binpad(privkey_bn, x, sizeof(x)) == sizeof(x), error = CHIP_ERROR_INTERNAL);
    }

    // Derive deterministic nonce k via RFC 6979
    uint8_t k[kP256_FE_Length];
    SuccessOrExit((error = rfc6979_derive_k(ec_key, x, h1, k)));

    // Sign using the deterministic nonce k derived above.
    // Despite its alarming name, ECDSA_sign_with_nonce_and_leak_private_key_for_testing is just a
    // standard ECDSA sign that accepts a caller-supplied nonce instead of generating one internally.
    // This testing hook is the only way to supply a pre-computed nonce. The "leak_private_key" risk
    // it guards against are scenarios where a caller reuses a nonce; here we provide a nonce that is
    // securely derived from the private key and message as per RFC 6979.
    sig = ECDSA_sign_with_nonce_and_leak_private_key_for_testing(h1, sizeof(h1), ec_key, k, sizeof(k));
    VerifyOrExit(sig != nullptr, error = CHIP_ERROR_INTERNAL);
    error = encode_signature(sig, out_signature);

exit:
    ClearSecretData(x);
    ClearSecretData(k);
    if (sig != nullptr)
    {
        ECDSA_SIG_free(sig);
    }
    if (error != CHIP_NO_ERROR)
    {
        SSLErrorLog();
    }
    return error;
}
#endif // CHIP_CRYPTO_BORINGSSL || OPENSSL_VERSION_NUMBER >= 0x30200000L

CHIP_ERROR P256Keypair::ECDH_derive_secret(const P256PublicKey & remote_public_key, P256ECDHDerivedSecret & out_secret) const
{
    ERR_clear_error();
    CHIP_ERROR error      = CHIP_NO_ERROR;
    int result            = -1;
    size_t out_buf_length = 0;

    ScopedEvpPkey remote_key;
    ScopedEvpPkeyCtx context;

    VerifyOrExit(mInitialized, error = CHIP_ERROR_UNINITIALIZED);

    error = CreateEvpPkeyFromP256PublicKey(remote_public_key, remote_key);
    SuccessOrExit(error);

    context.reset(EVP_PKEY_CTX_new(to_EVP_PKEY(&mKeypair), nullptr));
    VerifyOrExit(context, error = CHIP_ERROR_INTERNAL);

    result = EVP_PKEY_derive_init(context.get());
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    result = EVP_PKEY_derive_set_peer(context.get(), remote_key.get());
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    out_buf_length = (out_secret.Length() == 0) ? out_secret.Capacity() : out_secret.Length();
    result         = EVP_PKEY_derive(context.get(), out_secret.Bytes(), &out_buf_length);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);
    SuccessOrExit(error = out_secret.SetLength(out_buf_length));

exit:
    SSLErrorLog();
    return error;
}

CHIP_ERROR P256Keypair::Initialize(ECPKeyTarget key_target)
{
    ERR_clear_error();

    Clear();

    CHIP_ERROR error    = CHIP_NO_ERROR;
    int result          = 0;
    EVP_PKEY * raw_pkey = nullptr;
    ScopedEvpPkey evp_pkey;
    ScopedEvpPkeyCtx keygen_ctx;

    int nid = GetNidForCurve(MapECName(mPublicKey.Type()));
    VerifyOrExit(nid != NID_undef, error = CHIP_ERROR_INVALID_ARGUMENT);

    keygen_ctx.reset(EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr));
    VerifyOrExit(keygen_ctx, error = CHIP_ERROR_INTERNAL);

    result = EVP_PKEY_keygen_init(keygen_ctx.get());
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    result = EVP_PKEY_CTX_set_ec_paramgen_curve_nid(keygen_ctx.get(), nid);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    result = EVP_PKEY_keygen(keygen_ctx.get(), &raw_pkey);
    evp_pkey.reset(raw_pkey);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

#if CHIP_CRYPTO_BORINGSSL || OPENSSL_VERSION_NUMBER < 0x30000000L
    SuccessOrExit(error = P256PublicKeyFromECKey(EVP_PKEY_get0_EC_KEY(evp_pkey.get()), mPublicKey));
#else
    {
        size_t pubkey_size = 0;
        result             = EVP_PKEY_get_octet_string_param(evp_pkey.get(), OSSL_PKEY_PARAM_PUB_KEY, Uint8::to_uchar(mPublicKey),
                                                             mPublicKey.Length(), &pubkey_size);
        VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);
        VerifyOrExit(pubkey_size == mPublicKey.Length(), error = CHIP_ERROR_INTERNAL);
    }
#endif

    SuccessOrExit(error = store_EVP_PKEY(evp_pkey, &mKeypair));
    mInitialized = true;

exit:
    SSLErrorLog();
    return error;
}

CHIP_ERROR P256Keypair::Serialize(P256SerializedKeypair & output) const
{
    CHIP_ERROR error = CHIP_NO_ERROR;

    VerifyOrReturnError(mInitialized, CHIP_ERROR_UNINITIALIZED);
    uint8_t privkey[kP256_PrivateKey_Length];

    SuccessOrExit(error = get_private_key(to_EVP_PKEY(&mKeypair), privkey));

    {
        size_t len = output.Length() == 0 ? output.Capacity() : output.Length();
        Encoding::BufferWriter bbuf(output.Bytes(), len);
        bbuf.Put(mPublicKey, mPublicKey.Length());
        bbuf.Put(privkey, sizeof(privkey));
        VerifyOrExit(bbuf.Fit(), error = CHIP_ERROR_NO_MEMORY);
        SuccessOrExit(error = output.SetLength(bbuf.Needed()));
    }

exit:
    ClearSecretData(privkey, sizeof(privkey));
    SSLErrorLog();
    return error;
}

CHIP_ERROR P256Keypair::Deserialize(P256SerializedKeypair & input)
{
    Encoding::BufferWriter bbuf(mPublicKey, mPublicKey.Length());

    Clear();

    BIGNUM * pvt_key = nullptr;

    ERR_clear_error();
    CHIP_ERROR error = CHIP_NO_ERROR;
    int nid          = NID_undef;

    const uint8_t * privkey = input.ConstBytes() + mPublicKey.Length();

    VerifyOrExit(input.Length() == mPublicKey.Length() + kP256_PrivateKey_Length, error = CHIP_ERROR_INVALID_ARGUMENT);
    bbuf.Put(input.ConstBytes(), mPublicKey.Length());
    VerifyOrExit(bbuf.Fit(), error = CHIP_ERROR_NO_MEMORY);

    nid = GetNidForCurve(MapECName(mPublicKey.Type()));
    VerifyOrExit(nid != NID_undef, error = CHIP_ERROR_INVALID_ARGUMENT);

    pvt_key = BN_bin2bn(privkey, kP256_PrivateKey_Length, nullptr);
    VerifyOrExit(pvt_key != nullptr, error = CHIP_ERROR_INTERNAL);

    SuccessOrExit(error = create_EVP_PKEY(nid, pvt_key, mPublicKey, &mKeypair));
    mInitialized = true;

exit:
    BN_clear_free(pvt_key); // wipe!
    SSLErrorLog();
    return error;
}

CHIP_ERROR P256Keypair::InitializeFromBitsOrReject(FixedByteSpan<kP256_PrivateKey_Length> privateKeyBits)
{
    ERR_clear_error();
    Clear();

    BIGNUM * pvt_key = nullptr;
    ScopedEcGroup group;
    ScopedEcPoint pub_point;

    CHIP_ERROR error = CHIP_NO_ERROR;
    int result       = 0;
    size_t pub_size  = 0;

    int nid = GetNidForCurve(MapECName(mPublicKey.Type()));
    VerifyOrExit(nid != NID_undef, error = CHIP_ERROR_INTERNAL);

    group.reset(EC_GROUP_new_by_curve_name(nid));
    VerifyOrExit(group, error = CHIP_ERROR_INTERNAL);

    // Convert private key bits to BIGNUM x, then compute d = x + 1.
    // Checking that d < order ensures that x was in [0, order - 2].
    pvt_key = BN_bin2bn(privateKeyBits.data(), privateKeyBits.size(), nullptr);
    VerifyOrExit(pvt_key != nullptr, error = CHIP_ERROR_INTERNAL);
    result = BN_add(pvt_key, pvt_key, BN_value_one());
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);
    VerifyOrExit(BN_cmp(pvt_key, EC_GROUP_get0_order(group.get())) < 0, error = CHIP_ERROR_INVALID_ARGUMENT);

    // Compute public key: Q = d * G
    pub_point.reset(EC_POINT_new(group.get()));
    VerifyOrExit(pub_point, error = CHIP_ERROR_INTERNAL);

    result = EC_POINT_mul(group.get(), pub_point.get(), pvt_key, nullptr, nullptr, nullptr);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    pub_size = EC_POINT_point2oct(group.get(), pub_point.get(), POINT_CONVERSION_UNCOMPRESSED, Uint8::to_uchar(mPublicKey),
                                  mPublicKey.Length(), nullptr);
    VerifyOrExit(pub_size == mPublicKey.Length(), error = CHIP_ERROR_INTERNAL);

    SuccessOrExit(error = create_EVP_PKEY(nid, pvt_key, mPublicKey, &mKeypair));
    mInitialized = true;

exit:
    BN_clear_free(pvt_key); // wipe!
    SSLErrorLog();
    return error;
}

void P256Keypair::Clear()
{
    if (mInitialized)
    {
        EVP_PKEY_free(to_EVP_PKEY(&mKeypair));
        mInitialized = false;
    }
}

P256Keypair::~P256Keypair()
{
    Clear();
}

CHIP_ERROR P256Keypair::NewCertificateSigningRequest(uint8_t * out_csr, size_t & csr_length) const
{
    ERR_clear_error();
    CHIP_ERROR error     = CHIP_NO_ERROR;
    int result           = 0;
    int csr_length_local = 0;

    X509_REQ * x509_req = X509_REQ_new();
    EVP_PKEY * evp_pkey = nullptr;

    X509_NAME * subject = X509_NAME_new();
    VerifyOrExit(subject != nullptr, error = CHIP_ERROR_INTERNAL);

    VerifyOrExit(mInitialized, error = CHIP_ERROR_UNINITIALIZED);

    result = X509_REQ_set_version(x509_req, 0);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    evp_pkey = to_EVP_PKEY(&mKeypair);

#if CHIP_CRYPTO_BORINGSSL || OPENSSL_VERSION_NUMBER < 0x30000000L
    result = EC_KEY_check_key(EVP_PKEY_get0_EC_KEY(evp_pkey));
#else
    {
        ScopedEvpPkeyCtx check_ctx(EVP_PKEY_CTX_new_from_pkey(nullptr, evp_pkey, nullptr));
        VerifyOrExit(check_ctx, error = CHIP_ERROR_INTERNAL);
        result = EVP_PKEY_check(check_ctx.get());
    }
#endif
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    result = X509_REQ_set_pubkey(x509_req, evp_pkey);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    // TODO: mbedTLS CSR parser fails if the subject name is not set (or if empty).
    //       CHIP Spec doesn't specify the subject name that can be used.
    //       Figure out the correct value and update this code.
    result = X509_NAME_add_entry_by_txt(subject, "O", MBSTRING_ASC, Uint8::from_const_char("CSR"), -1, -1, 0);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    result = X509_REQ_set_subject_name(x509_req, subject);
    VerifyOrExit(result == 1, error = CHIP_ERROR_INTERNAL);

    result = X509_REQ_sign(x509_req, evp_pkey, EVP_sha256());
    VerifyOrExit(result > 0, error = CHIP_ERROR_INTERNAL);

    csr_length_local = i2d_X509_REQ(x509_req, nullptr);
    VerifyOrExit(csr_length_local >= 0, error = CHIP_ERROR_INTERNAL);
    VerifyOrExit(CanCastTo<size_t>(csr_length_local), error = CHIP_ERROR_BUFFER_TOO_SMALL);
    VerifyOrExit(static_cast<size_t>(csr_length_local) <= csr_length, error = CHIP_ERROR_BUFFER_TOO_SMALL);
    csr_length = static_cast<size_t>(i2d_X509_REQ(x509_req, &out_csr));

exit:
    X509_NAME_free(subject);
    subject = nullptr;

    X509_REQ_free(x509_req);

    SSLErrorLog();
    return error;
}

} // namespace Crypto
} // namespace chip
