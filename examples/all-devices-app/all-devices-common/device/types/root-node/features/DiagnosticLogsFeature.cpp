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
#include <device/types/root-node/features/DiagnosticLogsFeature.h>

#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>

using namespace chip::app::Clusters;

namespace chip {
namespace app {

CHIP_ERROR DiagnosticLogsFeature::RegisterFeatureClusters(EndpointId endpointId, CodeDrivenDataModelProvider & provider,
                                                          RootNode::Context &, Clusters::GeneralCommissioningCluster &)
{
    // Diagnostic logs are node-wide: DiagnosticLogsCluster always serves the root endpoint.
    VerifyOrReturnError(endpointId == kRootEndpointId, CHIP_ERROR_INVALID_ARGUMENT);

    mDiagnosticLogsCluster.Create();
    mDiagnosticLogsCluster.Cluster().SetDelegate(&mContext.logProvider);
    return provider.AddCluster(mDiagnosticLogsCluster.Registration());
}

void DiagnosticLogsFeature::UnregisterFeatureClusters(CodeDrivenDataModelProvider & provider)
{
    if (mDiagnosticLogsCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mDiagnosticLogsCluster.Cluster()));
        mDiagnosticLogsCluster.Destroy();
    }
}

} // namespace app
} // namespace chip
