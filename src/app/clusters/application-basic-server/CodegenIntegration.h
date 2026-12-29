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

#include <app/clusters/application-basic-server/ApplicationBasicCluster.h>
#include <app/clusters/application-basic-server/application-basic-delegate.h>

namespace chip {
namespace app {
namespace Clusters {
namespace ApplicationBasic {

/// Sets the delegate for the Application Basic cluster on `endpoint`.
///
/// The endpoint must be enabled, otherwise the call is ignored. Calling this from
/// `emberAfApplicationBasicClusterInitCallback` works. The delegate is kept when the endpoint is
/// disabled and enabled again, and must stay valid until it is replaced or the endpoint is removed.
/// nullptr clears it.
///
/// On ContentApp endpoints, the ContentApp delegate is used instead.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate);

/// Returns the delegate that serves `endpoint`: the ContentApp delegate on ContentApp endpoints,
/// otherwise the value given to SetDefaultDelegate. Returns nullptr if there is none.
Delegate * GetDefaultDelegate(EndpointId endpoint);

/// Returns the Application Basic cluster instance on `endpoint`, or nullptr if there is none.
ApplicationBasicCluster * FindClusterOnEndpoint(EndpointId endpoint);

} // namespace ApplicationBasic
} // namespace Clusters
} // namespace app
} // namespace chip
