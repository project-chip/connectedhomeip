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

#import "MTRRegisteredServerEndpoint.h"

#import "MTRDescriptorCluster.h"
#import "MTRLogging_Internal.h"
#import "MTRReadOnlyServerCluster.h"

#import <Matter/MTRClusterConstants.h>
#import <Matter/MTRDeviceTypeRevision.h>
#import <Matter/MTRServerCluster.h>

#include <clusters/Descriptor/ClusterId.h>
#include <lib/support/CodeUtils.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

MTRRegisteredServerEndpoint::MTRRegisteredServerEndpoint(EndpointId endpointId, NSArray<MTRDeviceTypeRevision *> * deviceTypes,
    NSArray<MTRServerCluster *> * clusters, const std::vector<ServerClusterInterface *> & builtInClusters)
    : mEndpointId(endpointId)
    , mEndpointRegistration(*this,
          DataModel::EndpointEntry {
              .id = endpointId,
              .parentId = kInvalidEndpointId,
              .compositionPattern = DataModel::EndpointCompositionPattern::kTree,
          })
{
    mDeviceTypes.reserve(deviceTypes.count);
    for (MTRDeviceTypeRevision * deviceType in deviceTypes) {
        mDeviceTypes.push_back({
            .deviceTypeId = static_cast<DeviceTypeId>(deviceType.deviceTypeID.unsignedLongLongValue),
            // DeviceTypeEntry only holds 8-bit revisions, though the spec allows 16-bit ones.
            .deviceTypeRevision = static_cast<uint8_t>(deviceType.deviceTypeRevision.unsignedLongLongValue),
        });
    }

    // The + 1 is for the Descriptor cluster every endpoint gets. That is one more
    // than needed when `clusters` already includes a Descriptor cluster.
    mClusters.reserve(clusters.count + builtInClusters.size() + 1);

    MTRServerCluster * providedDescriptor = nil;
    for (MTRServerCluster * cluster in clusters) {
        if ([cluster.clusterID isEqual:@(MTRClusterIDTypeDescriptorID)]) {
            providedDescriptor = cluster;
            break;
        }
    }

    // Every endpoint has a Descriptor cluster.  It serves the attributes of the
    // Descriptor MTRServerCluster, if there is one.
    auto descriptor = std::make_unique<MTRDescriptorCluster>(endpointId, providedDescriptor != nil ? providedDescriptor.attributes : @[]);
    MTRServerClusterInterface * descriptorInterface = descriptor.get();
    ServerClusterInterface * descriptorCluster = descriptor.get();
    mClusters.push_back({ Descriptor::Id, std::move(descriptor), descriptorCluster, descriptorInterface });

    for (MTRServerCluster * serverCluster in clusters) {
        if (serverCluster == providedDescriptor) {
            continue;
        }
        auto clusterId = static_cast<ClusterId>(serverCluster.clusterID.unsignedLongLongValue);
        auto readOnlyCluster = std::make_unique<MTRReadOnlyServerCluster>(endpointId, clusterId,
            static_cast<uint16_t>(serverCluster.clusterRevision.unsignedLongLongValue), serverCluster.attributes);
        MTRServerClusterInterface * clusterInterface = readOnlyCluster.get();
        ServerClusterInterface * cluster = readOnlyCluster.get();
        mClusters.push_back({ clusterId, std::move(readOnlyCluster), cluster, clusterInterface });
    }

    for (auto * builtIn : builtInClusters) {
        mClusters.push_back({ builtIn->GetPaths()[0].mClusterId, nullptr, builtIn, nullptr });
    }

    mClusterRegistrations.reserve(mClusters.size());
    for (auto slot = mClusters.rbegin(); slot != mClusters.rend(); ++slot) {
        mClusterRegistrations.emplace_back(*slot->cluster);
    }
}

MTRServerClusterInterface * MTRRegisteredServerEndpoint::InterfaceForCluster(ClusterId clusterId)
{
    for (auto & slot : mClusters) {
        if (slot.clusterId == clusterId) {
            return slot.clusterInterface;
        }
    }
    return nullptr;
}

CHIP_ERROR MTRRegisteredServerEndpoint::Register(CodeDrivenDataModelProvider & provider)
{
    VerifyOrReturnError(mProvider == nullptr, CHIP_ERROR_INCORRECT_STATE);

    CHIP_ERROR err = CHIP_NO_ERROR;
    size_t addedClusterCount = 0;
    for (auto & registration : mClusterRegistrations) {
        err = provider.AddCluster(registration);
        if (err != CHIP_NO_ERROR) {
            break;
        }
        ++addedClusterCount;
    }

    if (err == CHIP_NO_ERROR) {
        err = provider.AddEndpoint(mEndpointRegistration);
    }

    if (err != CHIP_NO_ERROR) {
        for (size_t index = 0; index < addedClusterCount; ++index) {
            CHIP_ERROR removeErr = provider.RemoveCluster(mClusterRegistrations[index].serverClusterInterface);
            if (removeErr != CHIP_NO_ERROR) {
                MTR_LOG_ERROR("Failed to remove cluster from endpoint %u after registration failure: %" CHIP_ERROR_FORMAT,
                    mEndpointId, removeErr.Format());
            }
        }
        return err;
    }

    mProvider = &provider;
    return CHIP_NO_ERROR;
}

void MTRRegisteredServerEndpoint::Unregister()
{
    VerifyOrReturn(mProvider != nullptr);

    CHIP_ERROR err = mProvider->RemoveEndpoint(mEndpointId).NoErrorIf(CHIP_ERROR_NOT_FOUND);
    if (err != CHIP_NO_ERROR) {
        MTR_LOG_ERROR("Failed to remove endpoint %u: %" CHIP_ERROR_FORMAT, mEndpointId, err.Format());
    }

    for (auto & registration : mClusterRegistrations) {
        err = mProvider->RemoveCluster(registration.serverClusterInterface).NoErrorIf(CHIP_ERROR_NOT_FOUND);
        if (err != CHIP_NO_ERROR) {
            MTR_LOG_ERROR("Failed to remove a cluster from endpoint %u: %" CHIP_ERROR_FORMAT, mEndpointId, err.Format());
        }
    }

    mProvider = nullptr;
}

CHIP_ERROR MTRRegisteredServerEndpoint::DeviceTypes(ReadOnlyBufferBuilder<DataModel::DeviceTypeEntry> & out) const
{
    return out.ReferenceExisting(Span<const DataModel::DeviceTypeEntry>(mDeviceTypes.data(), mDeviceTypes.size()));
}

CHIP_ERROR MTRRegisteredServerEndpoint::ClientClusters(ReadOnlyBufferBuilder<ClusterId> & out) const
{
    return CHIP_NO_ERROR;
}
