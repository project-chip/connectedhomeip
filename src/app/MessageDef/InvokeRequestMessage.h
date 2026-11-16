/**
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

#include <optional>

#include <app/AppConfig.h>
#include <app/util/basic-types.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/TLV.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

#include "InvokeRequests.h"
#include "MessageBuilder.h"
#include "MessageParser.h"

namespace chip {
namespace app {
namespace InvokeRequestMessage {
enum class Tag : uint8_t
{
    kSuppressResponse        = 0,
    kTimedRequest            = 1,
    kInvokeRequests          = 2,
    kDelayReportData         = 3, // Deprecated; see DelayReportData.
    kReportDelayMin          = 4,
    kReportDelayJitterWindow = 5,
};

enum class DelayReportDataTag : uint8_t
{
    kDelayMinMs          = 0,
    kDelayJitterWindowMs = 1,
};

/**
 * The deprecated DelayReportData field of an Invoke Request, with both values in milliseconds. ReportDelay replaces it;
 * receivers still honor it when neither ReportDelay field is present.
 */
struct DelayReportData
{
    uint16_t delayMinMs          = 0;
    uint16_t delayJitterWindowMs = 0;
};

/**
 * The ReportDelayMin and ReportDelayJitterWindow fields of an Invoke Request, each in units of kUnitMs milliseconds. A
 * field that is not present takes the receiver's default for it, which depends on whether the request is unicast or
 * groupcast.
 */
struct ReportDelay
{
    static constexpr uint32_t kUnitMs = 40;

    std::optional<uint16_t> reportDelayMin;
    std::optional<uint16_t> reportDelayJitterWindow;
};

class Parser : public MessageParser
{
public:
#if CHIP_CONFIG_IM_PRETTY_PRINT
    CHIP_ERROR PrettyPrint() const;
#endif // CHIP_CONFIG_IM_PRETTY_PRINT

    /**
     *  @brief Gets SuppressResponse from the TLV structure if present.
     *
     *  @return #CHIP_END_OF_TLV if there is no such element
     */
    CHIP_ERROR GetSuppressResponse(bool * const apSuppressResponse) const;

    /**
     *  @brief Gets TimedRequest from the TLV structure if present.
     *
     *  @return #CHIP_END_OF_TLV if there is no such element
     */
    CHIP_ERROR GetTimedRequest(bool * const apTimedRequest) const;

    /**
     *  @brief Gets the InvokeRequests from the TLV structure if present.
     *
     *  @return #CHIP_END_OF_TLV if there is no such element
     */
    CHIP_ERROR GetInvokeRequests(InvokeRequests::Parser * const apInvokeRequests) const;

    /**
     * @brief Gets ReportDelayMin and ReportDelayJitterWindow, each of which is left empty if it is not present.
     */
    CHIP_ERROR GetReportDelay(ReportDelay & aReportDelay) const;

    /**
     * @brief Gets the deprecated DelayReportData, which is left empty if it is not present.
     */
    CHIP_ERROR GetDelayReportData(std::optional<DelayReportData> & aDelayReportData) const;
};

class Builder : public MessageBuilder
{
public:
    /**
     *  @brief Performs underlying StructBuilder::Init, but reserves memory need in
     *  EndOfInvokeRequestMessage() with underlying TLVWriter.
     */
    CHIP_ERROR InitWithEndBufferReserved(TLV::TLVWriter * const apWriter);

    /**
     *  @brief when sets to true, it means do not send a response to this action
     */
    InvokeRequestMessage::Builder & SuppressResponse(const bool aSuppressResponse);

    /**
     *  @brief This is flag to indication if ths action is part of a timed invoke transaction
     */
    InvokeRequestMessage::Builder & TimedRequest(const bool aTimedRequest);

    /**
     * Encode SuppressResponse and TimedRequest as described by RequestFlagsOptions.
     * Setting TimedRequest to true on a group request sets CHIP_ERROR_INVALID_ARGUMENT.
     */
    InvokeRequestMessage::Builder & RequestFlags(const RequestFlagsOptions & options);

    /**
     *  @brief Encode ReportDelayMin, in units of ReportDelay::kUnitMs milliseconds.
     */
    InvokeRequestMessage::Builder & ReportDelayMin(const uint16_t aReportDelayMin);

    /**
     *  @brief Encode ReportDelayJitterWindow, in units of ReportDelay::kUnitMs milliseconds.
     */
    InvokeRequestMessage::Builder & ReportDelayJitterWindow(const uint16_t aReportDelayJitterWindow);

    /**
     *  @brief Encode the deprecated DelayReportData structure. Combining it with ReportDelayMin or ReportDelayJitterWindow
     *  is discouraged, since it makes the message larger.
     */
    InvokeRequestMessage::Builder & DelayReport(const DelayReportData & aDelayReportData);

    /**
     *  @brief Initialize a InvokeRequests::Builder for writing into the TLV stream
     *
     *  @return A reference to InvokeRequests::Builder
     */
    InvokeRequests::Builder & CreateInvokeRequests(const bool aReserveEndBuffer = false);

    /**
     *  @brief Get reference to InvokeRequests::Builder
     *
     *  @return A reference to InvokeRequests::Builder
     */
    InvokeRequests::Builder & GetInvokeRequests() { return mInvokeRequests; }

    /**
     *  @brief Mark the end of this InvokeRequestMessage
     *
     *  @return The builder's final status.
     */
    CHIP_ERROR EndOfInvokeRequestMessage();

    /**
     *  @brief Get number of bytes required in the buffer by EndOfInvokeRequestMessage()
     *
     *  @return Expected number of bytes required in the buffer by EndOfInvokeRequestMessage()
     */
    uint32_t GetSizeToEndInvokeRequestMessage();

private:
    InvokeRequests::Builder mInvokeRequests;
    bool mIsEndBufferReserved = false;
};
} // namespace InvokeRequestMessage
} // namespace app
} // namespace chip
