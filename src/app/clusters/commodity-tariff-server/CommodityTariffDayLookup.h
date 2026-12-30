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

#include "commodity-tariff-server.h"

#include <cstdint>

namespace chip {
namespace app {
namespace Clusters {
namespace CommodityTariff {
namespace Utils {

/**
 * Returns the tariff day that contains `timestamp` (Matter epoch, seconds, UTC).
 *
 * An IndividualDays entry for that day takes precedence over the active CalendarPeriod.
 * If neither provides a day, DayIsValid() returns false for the result.
 *
 * aCtx.mTariffProvider must not be null. The dayEntryIDs of the result reference memory owned by
 * mTariffProvider and are valid only until its tariff data changes.
 */
Structs::DayStruct::Type FindDay(Instance::CurrentTariffAttrsCtx & aCtx, uint32_t timestamp);

/// Returns whether `aDay`, which must not be null, is a day that FindDay() resolved.
bool DayIsValid(Structs::DayStruct::Type * aDay);

} // namespace Utils
} // namespace CommodityTariff
} // namespace Clusters
} // namespace app
} // namespace chip
