/*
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

#pragma once

#include <app/data-model/Nullable.h>
#include <app/persistence/AttributePersistenceProvider.h>
#include <app/util/attribute-metadata.h>
#include <lib/support/CodeUtils.h>
#include <cstdint>
#include <type_traits>

namespace chip::app::Clusters::EnergyEvse {

/// Replaceable, endpoint-scoped persistence for EVSE scalars. Calls require stack synchronization.
/// Scalars use native endianness and NumericAttributeTraits null sentinels, matching AttributePersistence.
/// Reads return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND for missing values.
/// ReadScalarValue leaves the output unchanged on failure.
class EvseStorage
{
public:
    virtual ~EvseStorage()                                                         = default;
    virtual CHIP_ERROR ReadValue(AttributeId attributeId, MutableByteSpan & value) = 0;
    virtual CHIP_ERROR WriteValue(AttributeId attributeId, ByteSpan value)         = 0;

    template <typename T, std::enable_if_t<std::is_integral_v<T>, bool> = true>
    CHIP_ERROR ReadScalarValue(AttributeId attributeId, T & value)
    {
        T storedValue;
        MutableByteSpan bytes(reinterpret_cast<uint8_t *>(&storedValue), sizeof(storedValue));
        ReturnErrorOnFailure(ReadValue(attributeId, bytes));
        VerifyOrReturnError(bytes.size() == sizeof(storedValue), CHIP_ERROR_INCORRECT_STATE);
        value = storedValue;
        return CHIP_NO_ERROR;
    }

    template <typename T, std::enable_if_t<std::is_integral_v<T>, bool> = true>
    CHIP_ERROR WriteScalarValue(AttributeId attributeId, T value)
    {
        return WriteValue(attributeId, ByteSpan(reinterpret_cast<const uint8_t *>(&value), sizeof(value)));
    }

    template <typename T>
    CHIP_ERROR ReadScalarValue(AttributeId attributeId, DataModel::Nullable<T> & value)
    {
        typename NumericAttributeTraits<T>::StorageType storedValue;
        ReturnErrorOnFailure(ReadScalarValue(attributeId, storedValue));
        if (NumericAttributeTraits<T>::IsNullValue(storedValue))
        {
            value.SetNull();
        }
        else
        {
            value.SetNonNull(NumericAttributeTraits<T>::StorageToWorking(storedValue));
        }
        return CHIP_NO_ERROR;
    }

    template <typename T>
    CHIP_ERROR WriteScalarValue(AttributeId attributeId, const DataModel::Nullable<T> & value)
    {
        typename NumericAttributeTraits<T>::StorageType storedValue;
        if (value.IsNull())
        {
            NumericAttributeTraits<T>::SetNull(storedValue);
        }
        else
        {
            NumericAttributeTraits<T>::WorkingToStorage(value.Value(), storedValue);
        }
        return WriteScalarValue(attributeId, storedValue);
    }
};

/// Uses the cluster context's attribute provider. Init must precede reads and writes.
class DefaultEvseStorage : public EvseStorage
{
public:
    void Init(AttributePersistenceProvider & provider, EndpointId endpointId)
    {
        mProvider   = &provider;
        mEndpointId = endpointId;
    }
    CHIP_ERROR ReadValue(AttributeId attributeId, MutableByteSpan & value) override;
    CHIP_ERROR WriteValue(AttributeId attributeId, ByteSpan value) override;

private:
    AttributePersistenceProvider * mProvider = nullptr;
    EndpointId mEndpointId                   = kInvalidEndpointId;
};

} // namespace chip::app::Clusters::EnergyEvse
