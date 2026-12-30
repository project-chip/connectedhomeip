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

#pragma once

#include <AppConfig.h>
#include <app/clusters/door-lock-server/door-lock-delegate.h>
#include <app/clusters/door-lock-server/door-lock-server.h>

class AliroDelegate : public chip::app::Clusters::DoorLock::Delegate
{
public:
    static AliroDelegate & GetInstance() { return sInstance; }

    AliroDelegate(const AliroDelegate &)             = delete;
    AliroDelegate & operator=(const AliroDelegate &) = delete;

    // DoorLock::Delegate interface
    CHIP_ERROR GetAliroReaderVerificationKey(chip::MutableByteSpan & verificationKey) override;
    CHIP_ERROR GetAliroReaderGroupIdentifier(chip::MutableByteSpan & groupIdentifier) override;
    CHIP_ERROR GetAliroReaderGroupSubIdentifier(chip::MutableByteSpan & groupSubIdentifier) override;
    CHIP_ERROR GetAliroExpeditedTransactionSupportedProtocolVersionAtIndex(size_t index,
                                                                           chip::MutableByteSpan & protocolVersion) override;
    CHIP_ERROR GetAliroGroupResolvingKey(chip::MutableByteSpan & groupResolvingKey) override;
    CHIP_ERROR GetAliroSupportedBLEUWBProtocolVersionAtIndex(size_t index, chip::MutableByteSpan & protocolVersion) override;
    uint8_t GetAliroBLEAdvertisingVersion() override;
    uint16_t GetNumberOfAliroCredentialIssuerKeysSupported() override;
    uint16_t GetNumberOfAliroEndpointKeysSupported() override;
    CHIP_ERROR SetAliroReaderConfig(const chip::ByteSpan & signingKey, const chip::ByteSpan & verificationKey,
                                    const chip::ByteSpan & groupIdentifier,
                                    const chip::Optional<chip::ByteSpan> & groupResolvingKey) override;
    CHIP_ERROR ClearAliroReaderConfig() override;

    CHIP_ERROR SetOtaActive(bool active);
    CHIP_ERROR RestoreAliroState();
    CHIP_ERROR StartAliroTransports();

    // Aliro credential storage - called from LockManager
    static bool IsAliroCredentialType(CredentialTypeEnum type);
    bool GetCredential(uint16_t index, CredentialTypeEnum type, EmberAfPluginDoorLockCredentialInfo & out);
    bool SetCredential(uint16_t index, chip::FabricIndex creator, chip::FabricIndex modifier, DlCredentialStatus status,
                       CredentialTypeEnum type, const chip::ByteSpan & data);
    bool FindEndpointKey(const chip::ByteSpan & key, CredentialTypeEnum & type, uint16_t & index) const;
    bool HasEndpointKey(CredentialTypeEnum type, uint16_t index) const;

private:
    AliroDelegate() = default;

    CHIP_ERROR CopyProtocolVersionIntoSpan(uint16_t protocolVersionValue, chip::MutableByteSpan & protocolVersion);

    // Aliro provisioning state
    uint8_t mAliroReaderVerificationKey[chip::app::Clusters::DoorLock::kAliroReaderVerificationKeySize];
    uint8_t mAliroReaderGroupIdentifier[chip::app::Clusters::DoorLock::kAliroReaderGroupIdentifierSize];
    uint8_t mAliroGroupResolvingKey[chip::app::Clusters::DoorLock::kAliroGroupResolvingKeySize];
    bool mAliroStateInitialized     = false;
    bool mAliroHasGroupResolvingKey = false;
    bool mAliroStorageRestored      = false;
    bool mAliroNfcStarted           = false;
    bool mAliroBleStarted           = false;
    bool mOtaActive                 = false;

    // Aliro credential cache, backed by persistent storage
    static constexpr size_t kAliroCredentialMaxSize = 65;

    struct CredentialSlot
    {
        DlCredentialStatus status             = DlCredentialStatus::kAvailable;
        CredentialTypeEnum type               = CredentialTypeEnum::kUnknownEnumValue;
        uint16_t index                        = 0;
        chip::FabricIndex createdBy           = 0;
        chip::FabricIndex lastModifiedBy      = 0;
        size_t dataSize                       = 0;
        uint8_t data[kAliroCredentialMaxSize] = { 0 };
    };

    static bool IsEndpointCredentialType(CredentialTypeEnum type);
    CredentialSlot * FindSlot(uint16_t index, CredentialTypeEnum type);
    const CredentialSlot * FindSlot(uint16_t index, CredentialTypeEnum type) const;
    CredentialSlot * FindAvailableEndpointSlot();
    size_t SlotCountForType(CredentialTypeEnum type) const;

    CredentialSlot mIssuerKeys[APP_MAX_ALIRO_ISSUER_KEYS];
    CredentialSlot mEndpointKeys[APP_MAX_ALIRO_ENDPOINT_KEYS];

    static AliroDelegate sInstance;
};
