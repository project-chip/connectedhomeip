/*
 *
 *    Copyright (c) 2022 Project CHIP Authors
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
#include <credentials/CHIPCert.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/support/Base64.h>
#include <lib/support/BytesToHex.h>
#include <lib/support/Span.h>

#include <platform/CHIPDeviceConfig.h>

#include "FactoryDataProvider.h"

#if CHIP_ENABLE_ADDITIONAL_DATA_ADVERTISING
/* for debug */
#include <setup_payload/AdditionalDataPayloadGenerator.h>
#endif

#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
#include <platform/ConfigurationManager.h>
#include <scm_flash.h>
#include <stddef.h>
#else
#include <setup_payload/SetupPayload.h>
#include "ConfigurationManagerImpl.h"

#define SCM_HASH_LEN            32  /* HMAC SHA256 output length */
/* we can use our own values, but now use default */
#define SCM_SPAKE2P_ITERATIONS  1000
#define SCM_SPAKE2P_SALT        "U1BBS0UyUCBLZXkgU2FsdA=="

#define SCM_HASH_PASSCODE_LEN   4 /* 32 bits mod'd to 8 decimal digits */
#define SCM_HASH_PASSCODE_OFF   0
#define SCM_HASH_DISCR_OFF      (SCM_HASH_PASSCODE_OFF + SCM_HASH_PASSCODE_LEN)

/* Control the CommissionableData source */
bool gCommissionableDataFsConfigValid = false;
bool gCommissionableDataUseDefault = false;

using SCMDemoConfig = chip::DeviceLayer::Internal::SCM1612SConfig;
#endif

using namespace chip::app::Clusters::BasicInformation;

namespace chip {
namespace DeviceLayer {

CHIP_ERROR LoadKeypairFromRaw(ByteSpan privateKey, ByteSpan publicKey, Crypto::P256Keypair & keypair)
{
    Crypto::P256SerializedKeypair serializedKeypair;
    ReturnErrorOnFailure(serializedKeypair.SetLength(privateKey.size() + publicKey.size()));
    memcpy(serializedKeypair.Bytes(), publicKey.data(), publicKey.size());
    memcpy(serializedKeypair.Bytes() + publicKey.size(), privateKey.data(), privateKey.size());
    return keypair.Deserialize(serializedKeypair);
}

#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
#define SCM_FACTORY_DATA_OFFSET_HDR             (0x0400)
#define DAC_PRIVATE_KEY_USEAGE_SZIE             (32)

/* Left 161 Bytes */
struct factoryDataMatterLayout
{
    uint32_t magic;
    uint8_t version;
    uint8_t oemType;
    uint16_t cdLen;
    uint16_t dacLen;
    uint16_t paiLen;
    uint8_t discLen;
    uint8_t iterCntLen;
    uint8_t saltLen;
    uint8_t verifierLen;
    uint8_t passcodeLen;
    uint8_t uniqueIdLen;
    uint8_t snLen;
    uint8_t reserved[45];

    uint8_t cd[Credentials::kMaxCHIPCertLength];
    uint8_t dac[Credentials::kMaxDERCertLength];
    uint8_t pai[Credentials::kMaxDERCertLength];
    uint8_t dacPrivKey[DAC_PRIVATE_KEY_USEAGE_SZIE];
    uint8_t dacPrivKeyReserved[64 - DAC_PRIVATE_KEY_USEAGE_SZIE];

    uint16_t pid;
    uint16_t vid;
    uint16_t disc;
    uint32_t iterCnt;
    uint8_t salt[32];
    uint8_t verifier[97];
    uint32_t passcode;
    /* Use Default UniqueID Len */
    uint8_t uniqueID[16];
    uint8_t serialNum[20];
} __packed;
#else
CHIP_ERROR GenerateMacHash(const uint8_t mac[6], uint8_t hash[SCM_HASH_LEN])
{
    ReturnErrorOnFailure(chip::Crypto::Hash_SHA256(mac, 6, hash));
    return CHIP_NO_ERROR;
}

static int scm_demo_spake2p_config_check()
{
    int rc = 1;

    if (!SCMDemoConfig::ConfigValueExists(SCMDemoConfig::kConfigKey_SetupDiscriminator) || 
        !SCMDemoConfig::ConfigValueExists(SCMDemoConfig::kConfigKey_SetupPinCode)|| 
        !SCMDemoConfig::ConfigValueExists(SCMDemoConfig::kConfigKey_Spake2pIterationCount) ||
        !SCMDemoConfig::ConfigValueExists(SCMDemoConfig::kConfigKey_Spake2pSalt) || 
        !SCMDemoConfig::ConfigValueExists(SCMDemoConfig::kConfigKey_Spake2pVerifier)) {
        rc = 0;
    }

    return rc;
}

static uint32_t scm_passcode_from_hash(const uint8_t *hash)
{
    uint32_t passcode = (((uint32_t)(hash[SCM_HASH_PASSCODE_OFF] << 24) |
                        (hash[SCM_HASH_PASSCODE_OFF+1] << 16) |
                        (hash[SCM_HASH_PASSCODE_OFF+2] << 8) |
                        hash[SCM_HASH_PASSCODE_OFF+3])) % kSetupPINCodeMaximumValue + 1;

    while (!chip::PayloadContents::IsValidSetupPIN(passcode)) {
        passcode = (passcode + 1) % kSetupPINCodeMaximumValue;
    }

    return passcode;
}

static int scm_matter_config_u32_update(SCMDemoConfig::Key key, uint32_t value, uint8_t overwrite)
{
    CHIP_ERROR chip_err;
    uint32_t curr_value;

    if (!overwrite && SCMDemoConfig::ConfigValueExists(key)) {
        return 0;
    }

    chip_err = SCMDemoConfig::ReadConfigValue(key, curr_value);
    if (chip_err == CHIP_NO_ERROR && value == curr_value) {
        return 0;
    }

    if (SCMDemoConfig::WriteConfigValue(key, value) != CHIP_NO_ERROR) {
        return 1;
    }

    return 0;
}

static int scm_matter_config_str_update(SCMDemoConfig::Key key, const char *str, uint8_t overwrite)
{
    CHIP_ERROR chip_err;
    char buf[100];
    size_t len = sizeof(buf) - 1;

    if (!overwrite && SCMDemoConfig::ConfigValueExists(key)) {
        return 0;
    }

    buf[len] = '\0';

    chip_err = SCMDemoConfig::ReadConfigValueStr(key, buf, len, len);
    if (chip_err == CHIP_NO_ERROR && !strcmp(str, buf)) {
        return 0;
    }

    if (SCMDemoConfig::WriteConfigValueStr(key, str) != CHIP_NO_ERROR) {
        return -1;
    }

    return 0;
}

uint8_t scm_onboard_autogen_internal()
{
    uint8_t err;
    CHIP_ERROR chip_err;

    uint8_t hash[SCM_HASH_LEN];
    uint16_t discr;
    uint32_t passcode;

    uint8_t salt[chip::Crypto::kSpake2p_Max_PBKDF_Salt_Length];
    uint8_t salt_len = 0;
    uint32_t iteration_cnt = SCM_SPAKE2P_ITERATIONS;

    salt_len = static_cast<uint8_t>(chip::Base64Decode32(SCM_SPAKE2P_SALT, static_cast<uint32_t>(strlen(SCM_SPAKE2P_SALT)), salt));

    chip::Crypto::Spake2pVerifier verifier;
    chip::Crypto::Spake2pVerifierSerialized serialized_verifier;
    chip::MutableByteSpan verifier_span(serialized_verifier);

    char verifier_b64[BASE64_ENCODED_LEN(chip::Crypto::kSpake2p_VerifierSerialized_Length) + 1];
    uint32_t verifier_b64_len = 0;

    uint8_t wlan_mac[6];
    chip::DeviceLayer::ConfigurationMgrImpl().GetPrimaryWiFiMACAddress(wlan_mac);
    GenerateMacHash(wlan_mac, hash);

    /* 2bytes - 12-bit value for discr */
    discr = (((uint16_t)hash[SCM_HASH_DISCR_OFF] << 8) | hash[SCM_HASH_DISCR_OFF + 1]) & 0xfff;
    scm_matter_config_u32_update(SCMDemoConfig::kConfigKey_SetupDiscriminator, static_cast<uint32_t>(discr), 1);

    /* 4 bytes for passcode */
    passcode = scm_passcode_from_hash(hash);
    scm_matter_config_u32_update(SCMDemoConfig::kConfigKey_SetupPinCode, passcode, 1);

    /* use default iteration & salt value */
    verifier.Generate(iteration_cnt, ByteSpan(salt, salt_len), passcode);

    chip_err = verifier.Serialize(verifier_span);
    if (chip_err != CHIP_NO_ERROR) {
        return 1;
    }

    verifier_b64_len = chip::Base64Encode32(serialized_verifier, chip::Crypto::kSpake2p_VerifierSerialized_Length, verifier_b64);
    verifier_b64[verifier_b64_len] = '\0';

    scm_matter_config_u32_update(SCMDemoConfig::kConfigKey_Spake2pIterationCount, iteration_cnt, 1);
    scm_matter_config_str_update(SCMDemoConfig::kConfigKey_Spake2pSalt,SCM_SPAKE2P_SALT, 1);
    scm_matter_config_str_update(SCMDemoConfig::kConfigKey_Spake2pVerifier,verifier_b64, 1);

    return 0;
}
#endif

CHIP_ERROR LoadUniqueIdFromFactoryData(MutableByteSpan & uniqueIdSpan)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;
    uint8_t uniqueId[16] = {0};
    uint8_t uniqueIDLen;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, uniqueIdLen);
    ret    = scm_partition_read(FLASH_PARTITION_FACTORY, offset, &uniqueIDLen, sizeof(uniqueIDLen));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    if (uniqueIDLen == 0 || uniqueIDLen == 0xFF) {
#ifdef CHIP_DEVICE_CONFIG_ROTATING_DEVICE_ID_UNIQUE_ID
        constexpr uint8_t uniqueIdDeault[] = CHIP_DEVICE_CONFIG_ROTATING_DEVICE_ID_UNIQUE_ID;
#else
        constexpr uint8_t uniqueIdDeault[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff}
#endif
        memcpy(uniqueId, uniqueIdDeault, sizeof(uniqueId));
    } else {
        offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, uniqueID);
        ret    = scm_partition_read(FLASH_PARTITION_FACTORY, offset, reinterpret_cast<uint8_t *>(&uniqueId), sizeof(uniqueId));
        VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    }

    VerifyOrReturnValue(uniqueIdSpan.size() >= sizeof(uniqueId), CHIP_ERROR_INVALID_ARGUMENT);
    memcpy(uniqueIdSpan.data(), uniqueId, sizeof(uniqueId));
    uniqueIdSpan.reduce_size(sizeof(uniqueId));
    return CHIP_NO_ERROR;
#else
    return CHIP_ERROR_NOT_IMPLEMENTED;
#endif
}

CHIP_ERROR FactoryDataProvider::Init()
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;
    uint8_t magic[4];

    offset = SCM_FACTORY_DATA_OFFSET_HDR;
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, magic, sizeof(magic));

    ChipLogProgress(DeviceLayer, "Factory Data Magic Value %c%c%c%c", magic[3], magic[2], magic[1], magic[0]);
#else
    scm_onboard_autogen_internal();
    gCommissionableDataFsConfigValid = scm_demo_spake2p_config_check();
#endif
    return CHIP_NO_ERROR;
}

CHIP_ERROR FactoryDataProvider::GetCertificationDeclaration(MutableByteSpan & outBuffer)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    uint16_t cdRealLen;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, cdLen);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)(&cdRealLen), sizeof(cdRealLen));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    VerifyOrReturnError(!(outBuffer.size() < cdRealLen), CHIP_ERROR_BUFFER_TOO_SMALL);

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, cd);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, outBuffer.data(), outBuffer.size());
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    outBuffer.reduce_size(cdRealLen);
    return CHIP_NO_ERROR;
#else
    static const unsigned char kCdForAllExamples[] = {
        0x30, 0x81, 0xea, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01,
        0x07, 0x02, 0xa0, 0x81, 0xdc, 0x30, 0x81, 0xd9, 0x02, 0x01, 0x03, 0x31,
        0x0d, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04,
        0x02, 0x01, 0x30, 0x45, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d,
        0x01, 0x07, 0x01, 0xa0, 0x38, 0x04, 0x36, 0x15, 0x24, 0x00, 0x01, 0x25,
        0x01, 0xfe, 0x15, 0x36, 0x02, 0x05, 0x12, 0x16, 0x18, 0x25, 0x03, 0x00,
        0x01, 0x2c, 0x04, 0x13, 0x63, 0x73, 0x61, 0x32, 0x30, 0x32, 0x35, 0x31,
        0x5a, 0x42, 0x33, 0x33, 0x30, 0x30, 0x30, 0x31, 0x2d, 0x32, 0x34, 0x24,
        0x05, 0x00, 0x24, 0x06, 0x00, 0x25, 0x07, 0x76, 0x98, 0x24, 0x08, 0x01,
        0x18, 0x31, 0x7e, 0x30, 0x7c, 0x02, 0x01, 0x03, 0x80, 0x14, 0x62, 0xfa,
        0x82, 0x33, 0x59, 0xac, 0xfa, 0xa9, 0x96, 0x3e, 0x1c, 0xfa, 0x14, 0x0a,
        0xdd, 0xf5, 0x04, 0xf3, 0x71, 0x60, 0x30, 0x0b, 0x06, 0x09, 0x60, 0x86,
        0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x30, 0x0a, 0x06, 0x08, 0x2a,
        0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x04, 0x48, 0x30, 0x46, 0x02,
        0x21, 0x00, 0x8a, 0x5a, 0x25, 0x6c, 0xc0, 0xd3, 0xcc, 0x56, 0x3f, 0xde,
        0x3c, 0x53, 0x5e, 0xaf, 0xf7, 0x96, 0x54, 0xed, 0x85, 0xa5, 0xec, 0xee,
        0x4f, 0x6e, 0x91, 0x95, 0x0a, 0x4d, 0xa5, 0x32, 0x37, 0xcf, 0x02, 0x21,
        0x00, 0xe2, 0x30, 0x45, 0xd7, 0x26, 0x15, 0x59, 0x4f, 0x05, 0x63, 0x52,
        0x31, 0xfc, 0x57, 0xa3, 0x2c, 0x4b, 0xff, 0x16, 0x40, 0xc9, 0x1d, 0x14,
        0xdf, 0x5b, 0x6b, 0x5c, 0x28, 0x03, 0x7f, 0x4e, 0xef
    };

    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(kCdForAllExamples), outBuffer));

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetFirmwareInformation(MutableByteSpan & out_firmware_info_buffer)
{
    out_firmware_info_buffer.reduce_size(0);

    return CHIP_NO_ERROR;
}

CHIP_ERROR FactoryDataProvider::GetDeviceAttestationCert(MutableByteSpan & outBuffer)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    uint16_t dacRealLen;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, dacLen);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)(&dacRealLen), sizeof(dacRealLen));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    VerifyOrReturnError(!(outBuffer.size() < dacRealLen), CHIP_ERROR_BUFFER_TOO_SMALL);

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, dac);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, outBuffer.data(), outBuffer.size());
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    outBuffer.reduce_size(dacRealLen);
    return CHIP_NO_ERROR;
#else
    static const uint8_t Dac_Cert_Array[] = {
        0x30, 0x82, 0x02, 0x16, 0x30, 0x82, 0x01, 0xbb, 0xa0, 0x03, 0x02, 0x01,
        0x02, 0x02, 0x14, 0x5f, 0x47, 0x9d, 0x16, 0x75, 0x80, 0x19, 0xd8, 0x6a,
        0xa2, 0x87, 0x7e, 0xe1, 0xcd, 0xe1, 0xf2, 0x7d, 0x5a, 0x5f, 0x3a, 0x30,
        0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30,
        0x62, 0x31, 0x21, 0x30, 0x1f, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x18,
        0x53, 0x65, 0x6e, 0x73, 0x63, 0x6f, 0x6d, 0x6d, 0x20, 0x4d, 0x61, 0x74,
        0x74, 0x65, 0x72, 0x20, 0x54, 0x65, 0x73, 0x74, 0x20, 0x50, 0x41, 0x49,
        0x31, 0x27, 0x30, 0x25, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x1e, 0x53,
        0x65, 0x6e, 0x73, 0x63, 0x6f, 0x6d, 0x6d, 0x20, 0x53, 0x65, 0x6d, 0x69,
        0x63, 0x6f, 0x6e, 0x64, 0x75, 0x63, 0x74, 0x6f, 0x72, 0x20, 0x43, 0x6f,
        0x2e, 0x2c, 0x4c, 0x54, 0x44, 0x31, 0x14, 0x30, 0x12, 0x06, 0x0a, 0x2b,
        0x06, 0x01, 0x04, 0x01, 0x82, 0xa2, 0x7c, 0x02, 0x01, 0x0c, 0x04, 0x31,
        0x35, 0x46, 0x45, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x35, 0x30, 0x38, 0x32,
        0x38, 0x30, 0x39, 0x35, 0x39, 0x34, 0x34, 0x5a, 0x17, 0x0d, 0x34, 0x30,
        0x30, 0x38, 0x32, 0x34, 0x30, 0x39, 0x35, 0x39, 0x34, 0x34, 0x5a, 0x30,
        0x51, 0x31, 0x23, 0x30, 0x21, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x1a,
        0x53, 0x43, 0x4d, 0x31, 0x36, 0x31, 0x32, 0x20, 0x4d, 0x61, 0x74, 0x74,
        0x65, 0x72, 0x20, 0x43, 0x65, 0x72, 0x74, 0x69, 0x66, 0x69, 0x63, 0x61,
        0x74, 0x65, 0x31, 0x14, 0x30, 0x12, 0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04,
        0x01, 0x82, 0xa2, 0x7c, 0x02, 0x02, 0x0c, 0x04, 0x31, 0x36, 0x31, 0x32,
        0x31, 0x14, 0x30, 0x12, 0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82,
        0xa2, 0x7c, 0x02, 0x01, 0x0c, 0x04, 0x31, 0x35, 0x46, 0x45, 0x30, 0x59,
        0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06,
        0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00,
        0x04, 0x92, 0xa5, 0xbd, 0xc8, 0xf4, 0x30, 0x73, 0x5e, 0x68, 0x83, 0x18,
        0x2b, 0xe4, 0x27, 0x70, 0x71, 0x39, 0x80, 0xa5, 0xc2, 0x65, 0x39, 0xaf,
        0x92, 0xe8, 0x69, 0x08, 0x42, 0xd9, 0xde, 0x05, 0x6c, 0x4b, 0x87, 0x52,
        0x23, 0x32, 0x89, 0x5c, 0xd9, 0xa5, 0x4a, 0xb9, 0xae, 0xdd, 0x65, 0x85,
        0x05, 0xa3, 0x33, 0x5a, 0xd1, 0xc0, 0xb8, 0x63, 0x93, 0x25, 0x9d, 0x25,
        0x10, 0x4f, 0xaf, 0x8b, 0x25, 0xa3, 0x60, 0x30, 0x5e, 0x30, 0x0c, 0x06,
        0x03, 0x55, 0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x02, 0x30, 0x00, 0x30,
        0x0e, 0x06, 0x03, 0x55, 0x1d, 0x0f, 0x01, 0x01, 0xff, 0x04, 0x04, 0x03,
        0x02, 0x07, 0x80, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16,
        0x04, 0x14, 0x77, 0xd5, 0xb7, 0xe9, 0xaf, 0x8d, 0x27, 0x50, 0xd4, 0x39,
        0x69, 0x1b, 0x83, 0x41, 0x4a, 0xa7, 0x40, 0x64, 0x0b, 0x16, 0x30, 0x1f,
        0x06, 0x03, 0x55, 0x1d, 0x23, 0x04, 0x18, 0x30, 0x16, 0x80, 0x14, 0x3d,
        0xdf, 0x69, 0xee, 0x65, 0x11, 0xd2, 0x0f, 0x7d, 0x55, 0x23, 0xb9, 0x9d,
        0xf8, 0xb2, 0x29, 0x19, 0x50, 0xa8, 0x14, 0x30, 0x0a, 0x06, 0x08, 0x2a,
        0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x49, 0x00, 0x30, 0x46,
        0x02, 0x21, 0x00, 0xe7, 0x1b, 0x44, 0x09, 0x19, 0x6d, 0xe4, 0xab, 0x53,
        0xc8, 0xf0, 0x40, 0x29, 0xe3, 0x45, 0x2e, 0xeb, 0x6e, 0xb5, 0xf9, 0x60,
        0x97, 0xc2, 0x8f, 0xfb, 0xcc, 0xcb, 0xca, 0x17, 0x78, 0x46, 0xfd, 0x02,
        0x21, 0x00, 0xa8, 0x3e, 0xd2, 0xcd, 0xee, 0x78, 0xa6, 0x19, 0xd0, 0xe9,
        0x52, 0x96, 0x76, 0xca, 0x42, 0x68, 0x43, 0x57, 0x89, 0x9e, 0x07, 0xae,
        0x80, 0x75, 0x89, 0x8e, 0xcd, 0x8d, 0x52, 0x5e, 0x1f, 0x4e
    };

    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(Dac_Cert_Array), outBuffer));

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetProductAttestationIntermediateCert(MutableByteSpan & outBuffer)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    uint16_t paiRealLen;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, paiLen);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)(&paiRealLen), sizeof(paiRealLen));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    VerifyOrReturnError(!(outBuffer.size() < paiRealLen), CHIP_ERROR_BUFFER_TOO_SMALL);

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, pai);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, outBuffer.data(), outBuffer.size());
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    outBuffer.reduce_size(paiRealLen);
    return CHIP_NO_ERROR;
#else
    static const uint8_t Pai_Cert_Array[] = {
        0x30, 0x82, 0x02, 0x0e, 0x30, 0x82, 0x01, 0xb4, 0xa0, 0x03, 0x02, 0x01,
        0x02, 0x02, 0x08, 0x45, 0x9a, 0xf4, 0xcf, 0x2a, 0x66, 0x2a, 0x9d, 0x30,
        0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30,
        0x4e, 0x31, 0x25, 0x30, 0x23, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x1c,
        0x54, 0x72, 0x75, 0x73, 0x74, 0x41, 0x73, 0x69, 0x61, 0x20, 0x4d, 0x61,
        0x74, 0x74, 0x65, 0x72, 0x20, 0x54, 0x65, 0x73, 0x74, 0x20, 0x50, 0x41,
        0x41, 0x20, 0x56, 0x31, 0x31, 0x25, 0x30, 0x23, 0x06, 0x03, 0x55, 0x04,
        0x0a, 0x0c, 0x1c, 0x54, 0x72, 0x75, 0x73, 0x74, 0x41, 0x73, 0x69, 0x61,
        0x20, 0x54, 0x65, 0x63, 0x68, 0x6e, 0x6f, 0x6c, 0x6f, 0x67, 0x69, 0x65,
        0x73, 0x2c, 0x20, 0x49, 0x6e, 0x63, 0x2e, 0x30, 0x20, 0x17, 0x0d, 0x32,
        0x35, 0x30, 0x38, 0x32, 0x38, 0x30, 0x39, 0x31, 0x37, 0x31, 0x35, 0x5a,
        0x18, 0x0f, 0x32, 0x30, 0x35, 0x35, 0x30, 0x38, 0x32, 0x31, 0x30, 0x39,
        0x31, 0x37, 0x31, 0x35, 0x5a, 0x30, 0x62, 0x31, 0x21, 0x30, 0x1f, 0x06,
        0x03, 0x55, 0x04, 0x03, 0x0c, 0x18, 0x53, 0x65, 0x6e, 0x73, 0x63, 0x6f,
        0x6d, 0x6d, 0x20, 0x4d, 0x61, 0x74, 0x74, 0x65, 0x72, 0x20, 0x54, 0x65,
        0x73, 0x74, 0x20, 0x50, 0x41, 0x49, 0x31, 0x27, 0x30, 0x25, 0x06, 0x03,
        0x55, 0x04, 0x0a, 0x0c, 0x1e, 0x53, 0x65, 0x6e, 0x73, 0x63, 0x6f, 0x6d,
        0x6d, 0x20, 0x53, 0x65, 0x6d, 0x69, 0x63, 0x6f, 0x6e, 0x64, 0x75, 0x63,
        0x74, 0x6f, 0x72, 0x20, 0x43, 0x6f, 0x2e, 0x2c, 0x4c, 0x54, 0x44, 0x31,
        0x14, 0x30, 0x12, 0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xa2,
        0x7c, 0x02, 0x01, 0x0c, 0x04, 0x31, 0x35, 0x46, 0x45, 0x30, 0x59, 0x30,
        0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08,
        0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04,
        0x50, 0x48, 0xfb, 0xaa, 0xd8, 0x44, 0xff, 0xf9, 0x6a, 0x1d, 0xb2, 0xf9,
        0xb6, 0x90, 0xaa, 0x08, 0xe5, 0xa0, 0xe9, 0x94, 0x69, 0xe5, 0x9f, 0x9e,
        0xcf, 0xb4, 0x1c, 0xb7, 0xbe, 0xab, 0x91, 0x3e, 0xd2, 0x7e, 0xa5, 0x79,
        0x9c, 0xbe, 0x6f, 0x42, 0x13, 0xec, 0x1d, 0x46, 0x7f, 0x70, 0x9f, 0xd7,
        0xb5, 0x46, 0x97, 0xaf, 0xe9, 0x2d, 0xcc, 0x42, 0xc6, 0x65, 0xf0, 0xa1,
        0x85, 0x2b, 0xcb, 0x18, 0xa3, 0x66, 0x30, 0x64, 0x30, 0x12, 0x06, 0x03,
        0x55, 0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x08, 0x30, 0x06, 0x01, 0x01,
        0xff, 0x02, 0x01, 0x00, 0x30, 0x0e, 0x06, 0x03, 0x55, 0x1d, 0x0f, 0x01,
        0x01, 0xff, 0x04, 0x04, 0x03, 0x02, 0x01, 0x06, 0x30, 0x1d, 0x06, 0x03,
        0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14, 0x3d, 0xdf, 0x69, 0xee, 0x65,
        0x11, 0xd2, 0x0f, 0x7d, 0x55, 0x23, 0xb9, 0x9d, 0xf8, 0xb2, 0x29, 0x19,
        0x50, 0xa8, 0x14, 0x30, 0x1f, 0x06, 0x03, 0x55, 0x1d, 0x23, 0x04, 0x18,
        0x30, 0x16, 0x80, 0x14, 0x32, 0x33, 0xb5, 0x85, 0x54, 0x86, 0xfe, 0x13,
        0x73, 0x6d, 0x24, 0x0c, 0x97, 0x83, 0xba, 0xde, 0xf1, 0x93, 0x14, 0x28,
        0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02,
        0x03, 0x48, 0x00, 0x30, 0x45, 0x02, 0x20, 0x02, 0xf8, 0xd0, 0x6d, 0x14,
        0xdc, 0x97, 0x40, 0x5d, 0xf4, 0x61, 0x28, 0xff, 0x3f, 0x2e, 0x87, 0xca,
        0x8d, 0x5c, 0xf1, 0xb1, 0x09, 0x3c, 0x90, 0xb7, 0xaa, 0x86, 0x0e, 0xc9,
        0xa5, 0x32, 0x2a, 0x02, 0x21, 0x00, 0xce, 0x25, 0xef, 0x37, 0x69, 0x5e,
        0x32, 0x2c, 0x5a, 0xda, 0xda, 0x91, 0x96, 0x7c, 0xa5, 0x96, 0x7f, 0x00,
        0x80, 0xf3, 0xb9, 0x40, 0x2c, 0x56, 0x73, 0xf1, 0x49, 0x24, 0xa4, 0x8d,
        0x80, 0x95
    };

    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(Pai_Cert_Array), outBuffer));

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::SignWithDeviceAttestationKey(const ByteSpan & messageToSign, MutableByteSpan & outSignBuffer)
{
    Crypto::P256ECDSASignature signature;
    Crypto::P256Keypair keypair;
    chip::Crypto::P256PublicKey dacPublicKey;

    if (outSignBuffer.size() < signature.Capacity())
    {
        return CHIP_ERROR_BUFFER_TOO_SMALL;
    }

#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    uint8_t dacCertArray[Credentials::kMaxDERCertLength];
    uint8_t dacCertPrivateKeyArray[DAC_PRIVATE_KEY_USEAGE_SZIE];
    MutableByteSpan dacCert(dacCertArray, Credentials::kMaxDERCertLength);
    MutableByteSpan dacPrivateKey(dacCertPrivateKeyArray, sizeof(dacCertPrivateKeyArray));

    int ret;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, dacPrivKey);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, dacPrivateKey.data(), sizeof(dacCertPrivateKeyArray));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    ReturnErrorOnFailure(GetDeviceAttestationCert(dacCert));
    ReturnErrorOnFailure(chip::Crypto::ExtractPubkeyFromX509Cert(dacCert, dacPublicKey));
    ReturnErrorOnFailure(LoadKeypairFromRaw(dacPrivateKey, ByteSpan(dacPublicKey.Bytes(), dacPublicKey.Length()), keypair));
#else
    static const uint8_t Dac_PrivateKey_Array[] = { 0x03, 0xff, 0x59, 0xb9, 0x11, 0xdf, 0xe6, 0xc9, 0x7b, 0x17, 0x29, 0x71,
                                                    0x17, 0x40, 0xec, 0x00, 0x36, 0x39, 0xd9, 0x06, 0xdd, 0xe5, 0x6b, 0x6e,
                                                    0x59, 0x2c, 0x61, 0xeb, 0x43, 0x87, 0x40, 0x3c};

    uint8_t dac_cert_array[Credentials::kMaxDERCertLength];
    uint8_t dac_cert_private_key_array[sizeof(Dac_PrivateKey_Array)];
    MutableByteSpan dacCert(dac_cert_array, Credentials::kMaxDERCertLength),
        dacPrivateKey(dac_cert_private_key_array, sizeof(dac_cert_private_key_array));

    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(Dac_PrivateKey_Array), dacPrivateKey));
    ReturnErrorOnFailure(GetDeviceAttestationCert(dacCert));

    ReturnErrorOnFailure(chip::Crypto::ExtractPubkeyFromX509Cert(dacCert, dacPublicKey));

    ReturnErrorOnFailure(LoadKeypairFromRaw(dacPrivateKey, ByteSpan(dacPublicKey.Bytes(), dacPublicKey.Length()), keypair));
#endif
    ReturnErrorOnFailure(keypair.ECDSA_sign_msg(messageToSign.data(), messageToSign.size(), signature));

    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(signature.Bytes(), signature.Length()), outSignBuffer));

    return CHIP_NO_ERROR;
}

CHIP_ERROR FactoryDataProvider::GetSetupDiscriminator(uint16_t & setupDiscriminator)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, disc);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)&setupDiscriminator, sizeof(setupDiscriminator));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    setupDiscriminator = 0xfff & setupDiscriminator;
    return CHIP_NO_ERROR;
#else
    uint32_t val;

    if (gCommissionableDataUseDefault || !gCommissionableDataFsConfigValid)
    {
        val = CHIP_DEVICE_CONFIG_USE_TEST_SETUP_DISCRIMINATOR;
    }
    else
    {
        ReturnErrorOnFailure(SCMDemoConfig::ReadConfigValue(SCMDemoConfig::kConfigKey_SetupDiscriminator, val));
    }

    setupDiscriminator = static_cast<uint16_t>(val);
    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::SetSetupDiscriminator(uint16_t setupDiscriminator)
{
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

CHIP_ERROR FactoryDataProvider::GetSpake2pIterationCount(uint32_t & iterationCount)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, iterCnt);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)&iterationCount, sizeof(iterationCount));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    return CHIP_NO_ERROR;
#else
    if (gCommissionableDataUseDefault || !gCommissionableDataFsConfigValid)
    {
        iterationCount = CHIP_DEVICE_CONFIG_USE_TEST_SPAKE2P_ITERATION_COUNT;
    }
    else
    {
        ReturnErrorOnFailure(SCMDemoConfig::ReadConfigValue(SCMDemoConfig::kConfigKey_Spake2pIterationCount, iterationCount));
    }

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetSpake2pSalt(MutableByteSpan & saltBuf)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    uint8_t saltLen;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, saltLen);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)(&saltLen), sizeof(saltLen));
    VerifyOrReturnError(!(saltLen > saltBuf.size()), CHIP_ERROR_BUFFER_TOO_SMALL);

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, salt);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, saltBuf.data(), saltBuf.size());
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    saltBuf.reduce_size(saltLen);
    return CHIP_NO_ERROR;
#else
    static constexpr size_t kSpake2pSalt_MaxBase64Len = BASE64_ENCODED_LEN(chip::Crypto::kSpake2p_Max_PBKDF_Salt_Length) + 1;

    CHIP_ERROR err                          = CHIP_ERROR_NOT_FOUND;
    char saltB64[kSpake2pSalt_MaxBase64Len] = { 0 };
    size_t saltB64Len                       = 0;

    if (gCommissionableDataUseDefault || !gCommissionableDataFsConfigValid) 
    {
        saltB64Len = strlen(CHIP_DEVICE_CONFIG_USE_TEST_SPAKE2P_SALT);
        VerifyOrReturnError(!(saltB64Len > sizeof(saltB64)), CHIP_ERROR_BUFFER_TOO_SMALL);
        memcpy(saltB64, CHIP_DEVICE_CONFIG_USE_TEST_SPAKE2P_SALT, saltB64Len);
    }
    else
    {
        ReturnErrorOnFailure(SCMDemoConfig::ReadConfigValueStr(SCMDemoConfig::kConfigKey_Spake2pSalt, 
            saltB64, sizeof(saltB64), saltB64Len));
	}

    size_t saltLen = chip::Base64Decode32(saltB64, saltB64Len, reinterpret_cast<uint8_t *>(saltB64));

    VerifyOrReturnError(!(saltLen > saltBuf.size()), CHIP_ERROR_BUFFER_TOO_SMALL);
    memcpy(saltBuf.data(), saltB64, saltLen);
    saltBuf.reduce_size(saltLen);

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetSpake2pVerifier(MutableByteSpan & verifierBuf, size_t & verifierLen)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    uint8_t verifierRealLen;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, verifierLen);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)(&verifierRealLen), sizeof(verifierRealLen));
    verifierLen = verifierRealLen;
    VerifyOrReturnError(!(verifierLen > verifierBuf.size()), CHIP_ERROR_BUFFER_TOO_SMALL);

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, verifier);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, verifierBuf.data(), verifierBuf.size());
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    verifierBuf.reduce_size(verifierLen);
    return CHIP_NO_ERROR;
#else
    static constexpr size_t kSpake2pSerializedVerifier_MaxBase64Len =
        BASE64_ENCODED_LEN(chip::Crypto::kSpake2p_VerifierSerialized_Length) + 1;

    CHIP_ERROR err                                            = CHIP_ERROR_NOT_FOUND;
    char verifierB64[kSpake2pSerializedVerifier_MaxBase64Len] = { 0 };
    size_t verifierB64Len                                     = 0;

    if (gCommissionableDataUseDefault || !gCommissionableDataFsConfigValid) 
    {
        verifierB64Len = strlen(CHIP_DEVICE_CONFIG_USE_TEST_SPAKE2P_VERIFIER);
        VerifyOrReturnError(!(verifierB64Len > sizeof(verifierB64)), CHIP_ERROR_BUFFER_TOO_SMALL);
        memcpy(verifierB64, CHIP_DEVICE_CONFIG_USE_TEST_SPAKE2P_VERIFIER, verifierB64Len);
    }
    else
    {
        ReturnErrorOnFailure(SCMDemoConfig::ReadConfigValueStr(
            SCMDemoConfig::kConfigKey_Spake2pVerifier, 
            verifierB64, sizeof(verifierB64), verifierB64Len));
	}

    verifierLen = chip::Base64Decode32(verifierB64, verifierB64Len, reinterpret_cast<uint8_t *>(verifierB64));
    VerifyOrReturnError(!(verifierLen > verifierBuf.size()), CHIP_ERROR_BUFFER_TOO_SMALL);
    memcpy(verifierBuf.data(), verifierB64, verifierLen);
    verifierBuf.reduce_size(verifierLen);

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetSetupPasscode(uint32_t & setupPasscode)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, passcode);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)&setupPasscode, sizeof(setupPasscode));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    return CHIP_NO_ERROR;
#else
    uint32_t val;

    if (gCommissionableDataUseDefault || !gCommissionableDataFsConfigValid)
    {
        val = CHIP_DEVICE_CONFIG_USE_TEST_SETUP_PIN_CODE;
    }
    else
    {
        ReturnErrorOnFailure(SCMDemoConfig::ReadConfigValue(SCMDemoConfig::kConfigKey_SetupPinCode, val));
    }

    setupPasscode = static_cast<uint32_t>(val);

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::SetSetupPasscode(uint32_t setupPasscode)
{
    return CHIP_ERROR_NOT_IMPLEMENTED;
}

CHIP_ERROR FactoryDataProvider::GetVendorName(char * buf, size_t bufSize)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;

    len = mfd_getVendorName(buf, bufSize);
    if (len > 0)
    {
        buf[len] = 0;
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    /* Currently, hardcode in SDK */
    VerifyOrReturnError(!(bufSize < sizeof(CHIP_DEVICE_CONFIG_DEVICE_VENDOR_NAME)), CHIP_ERROR_BUFFER_TOO_SMALL);
    strcpy(buf, CHIP_DEVICE_CONFIG_DEVICE_VENDOR_NAME);
    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetVendorId(uint16_t & vendorId)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, vid);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)&vendorId, sizeof(vendorId));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    return CHIP_NO_ERROR;
#else
    vendorId = 0x15FE;
    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetProductName(char * buf, size_t bufSize)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;

    len = mfd_getProductName(buf, bufSize);
    if (len > 0)
    {
        buf[len] = 0;
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    VerifyOrReturnError(!(bufSize < sizeof(CHIP_DEVICE_CONFIG_DEVICE_PRODUCT_NAME)), CHIP_ERROR_BUFFER_TOO_SMALL);
    strcpy(buf, CHIP_DEVICE_CONFIG_DEVICE_PRODUCT_NAME);

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetProductId(uint16_t & productId)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;

    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, pid);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, (uint8_t *)&productId, sizeof(productId));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);
    return CHIP_NO_ERROR;
#else
    productId = 0x1612;

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetPartNumber(char * buf, size_t bufSize)
{
    /* use for rotatingID debugs */
#if CHIP_ENABLE_ADDITIONAL_DATA_ADVERTISING
    CHIP_ERROR err;
    char rotatingDeviceIdHexBuffer[RotatingDeviceId::kHexMaxLength];
    size_t rotatingDeviceIdValueOutputSize = 0;
    AdditionalDataPayloadGeneratorParams additionalDataPayloadParams;

    uint8_t rotatingDeviceIdUniqueId[ConfigurationManager::kRotatingDeviceIDUniqueIDLength] = {};
    MutableByteSpan rotatingDeviceIdUniqueIdSpan(rotatingDeviceIdUniqueId);

    err = DeviceLayer::GetDeviceInstanceInfoProvider()->GetRotatingDeviceIdUniqueId(rotatingDeviceIdUniqueIdSpan);
    additionalDataPayloadParams.rotatingDeviceIdUniqueId = rotatingDeviceIdUniqueIdSpan;
    ReturnErrorOnFailure(
        chip::DeviceLayer::ConfigurationMgr().GetLifetimeCounter(additionalDataPayloadParams.rotatingDeviceIdLifetimeCounter));
    err = AdditionalDataPayloadGenerator().generateRotatingDeviceIdAsHexString(additionalDataPayloadParams, 
            rotatingDeviceIdHexBuffer, sizeof(rotatingDeviceIdHexBuffer),rotatingDeviceIdValueOutputSize);
    printf("rotatingDeviceIdLifetimeCounter:%u\n", additionalDataPayloadParams.rotatingDeviceIdLifetimeCounter);
    printf("rotatingDeviceIdHexBuffer:%s\n", rotatingDeviceIdHexBuffer);
    SuccessOrExit(err);
exit:
    return CHIP_NO_ERROR;
#endif
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;

    len = mfd_getPartNumber(buf, bufSize);
    if (len > 0)
    {
        buf[len] = 0;
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
#endif
}

CHIP_ERROR FactoryDataProvider::GetProductURL(char * buf, size_t bufSize)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;

    len = mfd_getProductUrl(buf, bufSize);
    if (len > 0)
    {
        buf[len] = 0;
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
#endif
}

CHIP_ERROR FactoryDataProvider::GetProductLabel(char * buf, size_t bufSize)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;

    len = mfd_getProductLabel(buf, bufSize);
    if (len > 0)
    {
        buf[len] = 0;
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    /* Keep same with DCL */
    strcpy(buf, "Floor Lamp");
    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetSerialNumber(char * buf, size_t bufSize)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    int ret;
    off_t offset;
    uint8_t scmSN[20] = {0};
    uint8_t scmSNLen;
    char snSrc[12] = {0};

    /* 1. Get sn len from flash */
    offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, snLen);
    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, &scmSNLen, sizeof(scmSNLen));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    ChipLogProgress(DeviceLayer, "SerialNumber(SCM) len: %u", scmSNLen);

    if (scmSNLen == 0 || scmSNLen == 0xFF) {
        /* use ayla dsn as scm sn */
        offset = 0x0000 + 0x0;
        strcpy(snSrc, "Ayla DSN");
    } else {
        /* use sn stored in matter section  */
        offset = SCM_FACTORY_DATA_OFFSET_HDR + offsetof(struct factoryDataMatterLayout, serialNum);
        strcpy(snSrc, "SCM SN");
    }

    ret = scm_partition_read(FLASH_PARTITION_FACTORY, offset, scmSN, sizeof(scmSN));
    VerifyOrReturnError(!(ret), CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND);

    if (scmSN[0] == 0xFF && scmSN[1] == 0xFF && scmSN[2] == 0xFF) {
        strncpy(buf, CHIP_DEVICE_CONFIG_TEST_SERIAL_NUMBER, bufSize);
    } else {
        /* bufSize = kMaxSerialNumberLength + 1 is enough. */
        memcpy(buf, scmSN, 20);
    }
    ChipLogProgress(DeviceLayer, "SerialNumber (%s): %s", snSrc, buf);

    return CHIP_NO_ERROR;
#else
    strncpy(buf, CHIP_DEVICE_CONFIG_TEST_SERIAL_NUMBER, bufSize);

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetManufacturingDate(uint16_t & year, uint8_t & month, uint8_t & day)
{
#define OS_YEAR                                                                                                                    \
    ((((int) (__DATE__[7] - '0') * 10 + (int) (__DATE__[8] - '0')) * 10 + (int) (__DATE__[9] - '0')) * 10 +                        \
     (int) (__DATE__[10] - '0'))

#define OS_MONTH                                                                                                                   \
    (__DATE__[2] == 'n'       ? (__DATE__[1] == 'a' ? 1 : 6)                                                                       \
         : __DATE__[2] == 'b' ? 2                                                                                                  \
         : __DATE__[2] == 'r' ? (__DATE__[0] == 'M' ? 3 : 4)                                                                       \
         : __DATE__[2] == 'y' ? 5                                                                                                  \
         : __DATE__[2] == 'l' ? 7                                                                                                  \
         : __DATE__[2] == 'g' ? 8                                                                                                  \
         : __DATE__[2] == 'p' ? 9                                                                                                  \
         : __DATE__[2] == 't' ? 10                                                                                                 \
         : __DATE__[2] == 'v' ? 11                                                                                                 \
                              : 12)

#define OS_DAY ((__DATE__[4] == ' ' ? 0 : __DATE__[4] - '0') * 10 + (__DATE__[5] - '0'))

#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    if (mfd_getManufacturingDate(&year, &month, &day))
    {
        return CHIP_NO_ERROR;
    }
#endif

    year  = (uint16_t) OS_YEAR;
    month = (uint8_t) OS_MONTH;
    day   = (uint8_t) OS_DAY;

    return CHIP_NO_ERROR;
}

CHIP_ERROR FactoryDataProvider::GetHardwareVersion(uint16_t & hardwareVersion)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;

    len = mfd_getHardwareVersion((uint8_t *) &hardwareVersion, sizeof(hardwareVersion));
    if (len > 0)
    {
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    hardwareVersion = CHIP_DEVICE_CONFIG_DEFAULT_DEVICE_HARDWARE_VERSION;

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetHardwareVersionString(char * buf, size_t bufSize)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE && 0
    int len = 0;
    len     = mfd_getHardwareVersionString(buf, bufSize);
    if (len > 0)
    {
        buf[len] = 0;
        return CHIP_NO_ERROR;
    }
    else if (0 == len)
    {
        return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
    }

    return CHIP_ERROR_BUFFER_TOO_SMALL;
#else
    strncpy(buf, CHIP_DEVICE_CONFIG_DEFAULT_DEVICE_HARDWARE_VERSION_STRING, bufSize);

    return CHIP_NO_ERROR;
#endif
}

CHIP_ERROR FactoryDataProvider::GetRotatingDeviceIdUniqueId(MutableByteSpan & uniqueIdSpan)
{
#if CONFIG_SENSCOMM_FACTORY_DATA_ENABLE
    return LoadUniqueIdFromFactoryData(uniqueIdSpan);
#else
#ifdef CHIP_DEVICE_CONFIG_ROTATING_DEVICE_ID_UNIQUE_ID
        constexpr uint8_t uniqueId[] = CHIP_DEVICE_CONFIG_ROTATING_DEVICE_ID_UNIQUE_ID;
#else
        constexpr uint8_t uniqueId[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff}
#endif
    VerifyOrReturnValue(uniqueIdSpan.size() >= sizeof(uniqueId), CHIP_ERROR_INVALID_ARGUMENT);

    memcpy(uniqueIdSpan.data(), uniqueId, sizeof(uniqueId));
    uniqueIdSpan.reduce_size(sizeof(uniqueId));

    return CHIP_NO_ERROR;
#endif
}

} // namespace DeviceLayer
} // namespace chip
