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

#include <pw_unit_test/framework.h>

#include <cstring>

#include <controller/python/matter/crypto/p256keypair.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

namespace {

using namespace chip;
using namespace chip::Crypto;

constexpr uint8_t kSignatureFill = 0x5A;

bool FakeSign(void * context, const uint8_t * msg, size_t msgLength, uint8_t * outSignature, size_t * signatureLength)
{
    memset(outSignature, kSignatureFill, kP256_ECDSA_Signature_Length_Raw);
    *signatureLength = kP256_ECDSA_Signature_Length_Raw;
    return true;
}

TEST(TestPythonP256Keypair, SignsWithCallbackAndDeletesAfterPublicKeyUpdate)
{
    python::pychip_P256Keypair * keypair = pychip_NewP256Keypair(nullptr, FakeSign, nullptr);
    ASSERT_NE(keypair, nullptr);

    uint8_t publicKey[kP256_PublicKey_Length] = { 0x04, 0x11, 0x22 };
    EXPECT_EQ(pychip_P256Keypair_UpdatePubkey(keypair, publicKey, sizeof(publicKey)).mCode, CHIP_NO_ERROR.AsInteger());
    EXPECT_EQ(memcmp(keypair->Pubkey().ConstBytes(), publicKey, sizeof(publicKey)), 0);

    const uint8_t message[] = { 1, 2, 3 };
    P256ECDSASignature signature;
    EXPECT_SUCCESS(keypair->ECDSA_sign_msg(message, sizeof(message), signature));
    EXPECT_EQ(signature.Length(), kP256_ECDSA_Signature_Length_Raw);
    EXPECT_EQ(signature.ConstBytes()[0], kSignatureFill);

    // No platform key was ever created, so deleting the keypair must not try to free one.
    pychip_DeleteP256Keypair(keypair);
}

} // namespace
