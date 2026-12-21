/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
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

#include "push-av-stream-transport-delegate.h"
#include <app/clusters/push-av-stream-transport-server/PushAVStreamTransportCluster.h>
#include <app/clusters/tls-certificate-management-server/TLSCertificateManagementCluster.h>
#include <app/clusters/tls-client-management-server/TLSClientManagementCluster.h>

namespace chip {
namespace app {
namespace Clusters {
namespace PushAvStreamTransport {

/**
 * A PushAvStreamTransportServer that moves data stored by older firmware
 * into the context attribute storage during Startup().
 */
class CodegenPushAvStreamTransportServer : public PushAvStreamTransportServer
{
public:
    using PushAvStreamTransportServer::PushAvStreamTransportServer;

    CHIP_ERROR Startup(ServerClusterContext & context) override;
};

/// Finds the PushAvStreamTransportServer instance registered on `endpointId`, or nullptr if none exists.
PushAvStreamTransportServer * FindClusterOnEndpoint(chip::EndpointId endpointId);

/// Sets the given delegate on an endpoint configured via code-generation.
/// If the cluster has started, it has already loaded the persisted transports and this calls
/// PersistentAttributesLoadedCallback(). Set the TLS delegates below first if the delegate needs the TLS
/// certificates of persisted transports there.
void SetDelegate(chip::EndpointId endpointId, PushAvStreamTransportDelegate * delegate);

/// Sets the given TLS Client Management delegate on an endpoint configured via code-generation
void SetTLSClientManagementDelegate(chip::EndpointId endpointId, TLSClientManagementDelegate * delegate);

/// Sets the given TLS Certificate Management delegate on an endpoint configured via code-generation
void SetTLSCertificateManagementDelegate(chip::EndpointId endpointId, TLSCertificateManagementDelegate * delegate);

} // namespace PushAvStreamTransport
} // namespace Clusters
} // namespace app
} // namespace chip
