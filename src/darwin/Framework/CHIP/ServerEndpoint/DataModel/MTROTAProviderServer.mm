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

#import "MTROTAProviderServer.h"

#include <lib/core/DataModelTypes.h>
#include <lib/core/Global.h>
#include <lib/support/logging/CHIPLogging.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

// Code assumes there is only a single OTA provider and it lives on EP0
constexpr EndpointId kOtaProviderEndpointId = 0;

/**
 * A OTAProviderServer with a fixed endpoint id, so that it
 * can be used as a Global<> (i.e. supports a constructor without arguments)
 */
class FixedOtaProviderServer : public OtaProviderServer {
public:
    FixedOtaProviderServer()
        : OtaProviderServer(kOtaProviderEndpointId)
    {
    }
};

Global<FixedOtaProviderServer> gOtaProviderServer;

} // anonymous namespace

OtaProviderServer & MTROTAProviderServer()
{
    return gOtaProviderServer.get();
}

namespace chip::app::Clusters::OTAProvider {

void SetDelegate(EndpointId endpointId, OTAProviderDelegate * delegate)
{
    if (endpointId != kOtaProviderEndpointId) {
        ChipLogError(AppServer, "Cannot set OTA provider for endpoint %d: not a valid OTA provider endpoint.", endpointId);
        return;
    }
    gOtaProviderServer->SetDelegate(delegate);
}

} // namespace chip::app::Clusters::OTAProvider
