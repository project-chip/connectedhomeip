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

#include <app/clusters/target-navigator-server/TargetNavigatorCluster.h>
#include <app/clusters/target-navigator-server/target-navigator-delegate.h>

namespace chip {
namespace app {
namespace Clusters {
namespace TargetNavigator {

/// Sets the delegate for the Target Navigator cluster on `endpoint`.
///
/// The endpoint must be enabled, otherwise the call is ignored. Calling this from
/// `emberAfTargetNavigatorClusterInitCallback` works. The delegate is kept when the endpoint is
/// disabled and enabled again, and must stay valid until it is replaced or the endpoint is removed.
/// nullptr clears it.
///
/// On ContentApp endpoints, the ContentApp delegate is used instead.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate);

/// Returns the Target Navigator cluster instance on `endpoint`, or nullptr if there is none.
TargetNavigatorCluster * FindClusterOnEndpoint(EndpointId endpoint);

} // namespace TargetNavigator
} // namespace Clusters
} // namespace app
} // namespace chip
