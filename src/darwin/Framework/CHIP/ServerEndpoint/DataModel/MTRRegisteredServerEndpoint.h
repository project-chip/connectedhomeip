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

#import <Foundation/Foundation.h>

#import "MTRServerClusterInterface.h"

#include <app/server-cluster/ServerClusterInterface.h>
#include <app/server-cluster/ServerClusterInterfaceRegistry.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <data-model-providers/codedriven/endpoint/EndpointInterface.h>
#include <data-model-providers/codedriven/endpoint/EndpointInterfaceRegistry.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>

#include <memory>
#include <vector>

@class MTRDeviceTypeRevision;
@class MTRServerCluster;

/**
 * The Matter-side structure of an MTRServerEndpoint: the endpoint and its
 * clusters, and their registrations with a CodeDrivenDataModelProvider.
 *
 * Constructed when the MTRServerEndpoint is associated with a controller.
 * Calls may happen on any thread before Register and after Unregister; from
 * Register until Unregister, every call happens on the Matter queue.  It must
 * be unregistered before it is destroyed.
 */
class MTRRegisteredServerEndpoint : public chip::app::EndpointInterface {
public:
    /**
     * Reads cluster IDs, cluster revisions, attribute IDs and read privileges
     * from the clusters, whose attribute lists must already be frozen (see
     * freezeAttributesForAssociation).  Attribute value changes reach the clusters
     * through InterfaceForCluster.
     *
     * builtInClusters are SDK cluster implementations hosted on this endpoint,
     * each with its only path on this endpoint. The caller owns them and keeps
     * them alive while the endpoint is registered.
     */
    MTRRegisteredServerEndpoint(chip::EndpointId endpointId, NSArray<MTRDeviceTypeRevision *> * deviceTypes,
        NSArray<MTRServerCluster *> * clusters, const std::vector<chip::app::ServerClusterInterface *> & builtInClusters);

    /**
     * Returns nullptr for built-in clusters, which have no MTRServerCluster
     * behind them, and for unknown cluster IDs.
     */
    MTRServerClusterInterface * InterfaceForCluster(chip::ClusterId clusterId);

    /**
     * Adds every cluster, then the endpoint, to the provider.  On failure,
     * removes whatever it added.
     */
    CHIP_ERROR Register(chip::app::CodeDrivenDataModelProvider & provider);

    /**
     * Removes the endpoint, then every cluster, from the provider.  Does
     * nothing if not registered.  Registrations the provider already dropped
     * (for example in its Shutdown) are not an error.
     */
    void Unregister();

    // EndpointInterface implementation.
    CHIP_ERROR DeviceTypes(chip::ReadOnlyBufferBuilder<chip::app::DataModel::DeviceTypeEntry> & out) const override;
    CHIP_ERROR ClientClusters(chip::ReadOnlyBufferBuilder<chip::ClusterId> & out) const override;
#if CHIP_CONFIG_USE_ENDPOINT_UNIQUE_ID
    chip::CharSpan EndpointUniqueID() const override
    {
        return {};
    }
#endif

private:
    // TODO: Have this object own built-in clusters too (the OTA Provider cluster
    // would then own its delegate bridge), so every slot owns its cluster.
    struct ClusterSlot {
        chip::ClusterId clusterId;
        std::unique_ptr<chip::app::ServerClusterInterface> ownedCluster;
        chip::app::ServerClusterInterface * cluster;
        MTRServerClusterInterface * clusterInterface; // nullptr for built-in clusters
    };

    chip::EndpointId mEndpointId;
    std::vector<chip::app::DataModel::DeviceTypeEntry> mDeviceTypes;

    // In ServerList order: Descriptor, the MTRServerClusters in the order they
    // were added, then the built-in clusters.
    std::vector<ClusterSlot> mClusters;

    // In reverse ServerList order, because the provider's registry prepends.
    // Never resized after construction: the registry links these together
    // through their `next` members.
    std::vector<chip::app::ServerClusterRegistration> mClusterRegistrations;

    chip::app::EndpointInterfaceRegistration mEndpointRegistration;
    chip::app::CodeDrivenDataModelProvider * mProvider = nullptr;
};
