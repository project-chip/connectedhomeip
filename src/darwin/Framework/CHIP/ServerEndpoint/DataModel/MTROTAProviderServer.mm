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

#import "MTROTAProviderDelegateBridge.h"

#include <app/clusters/ota-provider/OTAProviderCluster.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {

class MTROTAProviderCluster : public OtaProviderServer {
public:
    explicit MTROTAProviderCluster(EndpointId endpointId)
        : OtaProviderServer(endpointId)
    {
        SetDelegate(&mDelegateBridge);
    }

private:
    MTROTAProviderDelegateBridge mDelegateBridge;
};

} // anonymous namespace

std::unique_ptr<ServerClusterInterface> MTRCreateOTAProviderServer(EndpointId endpointId)
{
    return std::make_unique<MTROTAProviderCluster>(endpointId);
}
