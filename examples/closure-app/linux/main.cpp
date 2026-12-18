/*
 *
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
#include "ClosureControlEndpoint.h"
#include "ClosureDimensionEndpoint.h"
#include "ClosureManager.h"
#include <AppMain.h>
#include <app/clusters/identify-server/IdentifyCluster.h>
#include <data-model-providers/codegen/CodegenDataModelProvider.h>
#include <platform/DefaultTimerDelegate.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters::ClosureControl;
using namespace chip::app::Clusters::ClosureDimension;

namespace {

DefaultTimerDelegate gIdentifyTimerDelegate;
RegisteredServerCluster<Clusters::IdentifyCluster> gIdentifyCluster(Clusters::IdentifyCluster::Config(EndpointId(1),
                                                                                                      gIdentifyTimerDelegate));

} // namespace

void ApplicationInit()
{
    DeviceLayer::PlatformMgr().LockChipStack();

    ChipLogDetail(NotSpecified, "ApplicationInit Start()");
    VerifyOrDie(CodegenDataModelProvider::Instance().Registry().Register(gIdentifyCluster.Registration()) == CHIP_NO_ERROR);
    ClosureManager::GetInstance().Init();
    ChipLogDetail(NotSpecified, "ApplicationInit Complete()");
    DeviceLayer::PlatformMgr().UnlockChipStack();
}

void ApplicationShutdown()
{
    ChipLogDetail(NotSpecified, "ApplicationShutdown()");
    DeviceLayer::PlatformMgr().LockChipStack();
    ClosureManager::GetInstance().Shutdown();
    LogErrorOnFailure(CodegenDataModelProvider::Instance().Registry().Unregister(&gIdentifyCluster.Cluster()));
    DeviceLayer::PlatformMgr().UnlockChipStack();
}

int main(int argc, char * argv[])
{
    if (ChipLinuxAppInit(argc, argv) != 0)
    {
        return -1;
    }

    ChipLinuxAppMainLoop();
    return 0;
}
