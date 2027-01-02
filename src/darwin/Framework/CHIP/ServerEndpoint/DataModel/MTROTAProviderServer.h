/**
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

#include <app/server-cluster/ServerClusterInterface.h>
#include <lib/core/DataModelTypes.h>

#include <memory>

/**
 * Creates an OTA Provider cluster on the given endpoint. Its commands go to the
 * MTROTAProviderDelegate of the controller on the fabric each command arrives
 * on.
 */
std::unique_ptr<chip::app::ServerClusterInterface> MTRCreateOTAProviderServer(chip::EndpointId endpointId);
