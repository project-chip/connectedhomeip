/*
 *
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

#include <inet/RouteLookup.h>

namespace chip {
namespace Inet {

/**
 * Returns what an errno value from a failed socket() or connect() in a route lookup says about the route: NoRoute for
 * EAFNOSUPPORT, ENETUNREACH and EHOSTUNREACH, and UnknownRoute for any other value.
 */
RouteLookupResult RouteLookupResultForError(int error);

} // namespace Inet
} // namespace chip
