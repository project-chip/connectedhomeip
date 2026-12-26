/*
 *    Copyright (c) 2024 Project CHIP Authors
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

#include <access/SubjectDescriptor.h>
#include <app/AttributeEncodeState.h>
#include <app/AttributeValueEncoder.h>
#include <app/ConcreteAttributePath.h>
#include <app/data-model-provider/OperationTypes.h>
#include <app/data-model-provider/tests/TestConstants.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/BitFlags.h>

#include <vector>

namespace chip {
namespace Testing {

/// Contains information about a single parsed item inside an attribute data IB
struct DecodedAttributeData
{
    chip::DataVersion dataVersion;
    chip::app::ConcreteDataAttributePath attributePath;
    chip::TLV::TLVReader dataReader;

    CHIP_ERROR DecodeFrom(const chip::app::AttributeDataIB::Parser & parser);
};

/// Maintains an internal TLV buffer for data encoding and
/// decoding for ReportIBs.
///
/// Main use case is that explicit TLV layouts (structure and container starting) need to be
/// prepared to have a proper AttributeReportIBs::Builder/parser to exist.
class EncodedReportIBs
{
public:
    /// Initialize the report structures required to encode a
    ///
    /// The encoded report takes at most `maxReportSize` bytes, which must not exceed kMaxTLVBufferSize.
    CHIP_ERROR StartEncoding(app::AttributeReportIBs::Builder & builder, uint32_t maxReportSize = kMaxTLVBufferSize);
    CHIP_ERROR FinishEncoding(app::AttributeReportIBs::Builder & builder);

    /// Decode the embedded attribute report IBs.
    /// The TLVReaders inside data have a lifetime tied to the current object (its readers point
    /// inside the current object)
    CHIP_ERROR Decode(std::vector<DecodedAttributeData> & decoded_items) const;

    /// Size of the encoded report. Only valid after FinishEncoding.
    size_t GetEncodedSize() const { return mDecodeSpan.size(); }

    constexpr static uint32_t kMaxTLVBufferSize = 1024;

private:
    uint8_t mTlvDataBuffer[kMaxTLVBufferSize];
    TLV::TLVType mOuterStructureType;
    TLV::TLVWriter mEncodeWriter;
    uint32_t mReservedSize = 0;
    ByteSpan mDecodeSpan;
};

/// Contains a `ReadAttributeRequest` as well as classes to convert this into a AttributeReportIBs
/// and later decode it
///
/// It wraps boilerplate code to obtain a `AttributeValueEncoder` as well as later decoding
/// the underlying encoded data for verification.
///
/// Usage:
///
///    ReadOperation operation(1 /* endpoint */, 2 /* cluster */, 3 /* attribute */);
///
///    auto encoder = operation.StartEncoding(/* ... */);
///    ASSERT_NE(encoder.get(), nullptr);
///
///    // use encoder, like pass in to a WriteAttribute() call
///
///    ASSERT_EQ(operation.FinishEncoding(), CHIP_NO_ERROR);
///
///    // extract the written data
///    std::vector<DecodedAttributeData> items;
///    ASSERT_EQ(read_request.GetEncodedIBs().Decode(items), CHIP_NO_ERROR);
///
///    // can use items::dataReader for a chip::TLV::TLVReader access to the underlying data
///    // for example
///    uint32_t value = 0;
///    chip::TLV::TLVReader reader(items[0].dataReader);
///    ASSERT_EQ(reader.Get(value), CHIP_NO_ERROR);
///    ASSERT_EQ(value, 123u);
///
///
class ReadOperation
{
public:
    /// Represents parameters for StartEncoding
    class EncodingParams
    {
    public:
        EncodingParams() {}

        EncodingParams & SetDataVersion(chip::DataVersion v)
        {
            mDataVersion = v;
            return *this;
        }

        EncodingParams & SetIsFabricFiltered(bool filtered)
        {
            mIsFabricFiltered = filtered;
            return *this;
        }

        EncodingParams & SetEncodingState(const app::AttributeEncodeState & state)
        {
            mAttributeEncodeState = state;
            return *this;
        }

        /// Limits the size of the whole encoded report, to test attributes that do not fit in it.
        EncodingParams & SetMaxReportSize(uint32_t size)
        {
            mMaxReportSize = size;
            return *this;
        }

        chip::DataVersion GetDataVersion() const { return mDataVersion; }
        bool GetIsFabricFiltered() const { return mIsFabricFiltered; }
        const app::AttributeEncodeState & GetAttributeEncodeState() const { return mAttributeEncodeState; }
        uint32_t GetMaxReportSize() const { return mMaxReportSize; }

    private:
        chip::DataVersion mDataVersion = 0x1234;
        bool mIsFabricFiltered         = false;
        app::AttributeEncodeState mAttributeEncodeState;
        uint32_t mMaxReportSize = EncodedReportIBs::kMaxTLVBufferSize;
    };

    ReadOperation(const app::ConcreteAttributePath & path)
    {
        mRequest.emplace(app::DataModel::ReadAttributeRequest(path, kDenySubjectDescriptor));
    }

    ReadOperation(EndpointId endpoint, ClusterId cluster, AttributeId attribute) :
        ReadOperation(app::ConcreteAttributePath(endpoint, cluster, attribute))
    {}

    ReadOperation & SetSubjectDescriptor(const chip::Access::SubjectDescriptor & descriptor)
    {
        VerifyOrDie(mState == State::kInitializing);
        auto path  = mRequest->path;
        auto flags = mRequest->readFlags;
        mRequest.emplace(app::DataModel::ReadAttributeRequest(path, descriptor));
        mRequest->readFlags = flags;
        return *this;
    }

    ReadOperation & SetReadFlags(const BitFlags<app::DataModel::ReadFlags> & flags)
    {
        VerifyOrDie(mState == State::kInitializing);
        mRequest->readFlags = flags;
        return *this;
    }

    ReadOperation & SetPathExpanded(bool value)
    {
        VerifyOrDie(mState == State::kInitializing);
        mRequest->path.mExpanded = value;
        return *this;
    }

    /// Start the encoding of a new element with the given data version associated to it.
    ///
    /// The input attribute encoding state will be attached to the returned value encoded (so that
    /// encoding for list elements is possible)
    ///
    std::unique_ptr<app::AttributeValueEncoder> StartEncoding(const EncodingParams & params = EncodingParams());

    /// Completes the encoding and finalizes the undelying AttributeReport.
    ///
    /// Call this to finish a set of `StartEncoding` values and have access to
    /// the underlying `GetEncodedIBs`
    CHIP_ERROR FinishEncoding();

    const app::DataModel::ReadAttributeRequest & GetRequest() const { return *mRequest; }

    /// Once encoding has finished, you can get access to the underlying
    /// written data via GetEncodedIBs.
    const EncodedReportIBs & GetEncodedIBs() const
    {
        VerifyOrDie(mState == State::kFinished);
        return mEncodedIBs;
    }

private:
    enum class State
    {
        kInitializing, // Setting up initial values (i.e. setting up mRequest)
        kEncoding,     // Encoding values via StartEncoding
        kFinished,     // FinishEncoding has been called

    };
    State mState = State::kInitializing;

    std::optional<app::DataModel::ReadAttributeRequest> mRequest;

    // encoded-used classes
    EncodedReportIBs mEncodedIBs;
    app::AttributeReportIBs::Builder mAttributeReportIBsBuilder;
};

} // namespace Testing
} // namespace chip
