/**
 *    Copyright (c) 2024 Project CHIP Authors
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

#import <Foundation/Foundation.h>

#import <Matter/MTRDeviceController.h>
#import <Matter/MTRServerCluster.h>

#include <lib/core/DataModelTypes.h>

class MTRServerClusterInterface;

NS_ASSUME_NONNULL_BEGIN

@interface MTRServerCluster ()

/**
 * Freeze the cluster's attribute list: from now until invalidate, addAttribute:
 * fails.  Called while associating the cluster's endpoint, before the
 * endpoint's Matter-side state is built from the attribute list.  Returns NO
 * if the attribute list is already frozen.
 */
- (BOOL)freezeAttributesForAssociation;

/**
 * Mark this cluster as associated with a particular controller.  Fails unless
 * freezeAttributesForAssociation has succeeded.  The controller can be nil to
 * indicate that the endpoint is not associated with a specific controller but
 * rather with the controller factory.  This method does NOT perform any
 * cleanup on failure; it's the caller's responsibility to call invalidate if
 * it fails.
 *
 * clusterInterface is the Matter-side cluster that serves this cluster.
 * clusterInterface is told, on the Matter queue, about changes to the
 * attributes' values until invalidate is called.
 *
 * The caller must keep clusterInterface alive until the MTRServerCluster is
 * invalidated.
 */
- (BOOL)associateWithController:(nullable MTRDeviceController *)controller clusterInterface:(MTRServerClusterInterface *)clusterInterface;

/**
 * Mark this cluster as part of an endpoint that is no longer being used.  Can
 * run on any thread, but will either be called before the endpoint is
 * registered or after it is unregistered.  This undoes anything
 * associateWithController did.
 */
- (void)invalidate;

/**
 * Add the cluster to an endpoint with the given endpoint ID.  Will return NO
 * if the cluster is already added to an endpoint.
 */
- (BOOL)addToEndpoint:(chip::EndpointId)endpoint;

/**
 * The access grants the Matter stack can observe.  Only modified while
 * associating with a controller or on the Matter queue.
 */
@property (atomic, copy, readonly) NSArray<MTRAccessGrant *> * matterAccessGrants;

/**
 * parentEndpoint will be kInvalidEndpointId until the cluster is added to an endpoint.
 */
@property (atomic, assign, readonly) chip::EndpointId parentEndpoint;

@end

NS_ASSUME_NONNULL_END
