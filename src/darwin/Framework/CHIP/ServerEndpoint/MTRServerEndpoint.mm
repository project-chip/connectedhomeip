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

#import "MTRDefines_Internal.h"
#import "MTRDeviceController_Internal.h"
#import "MTRLogging_Internal.h"
#import "MTRRegisteredServerEndpoint.h"
#import "MTRServerCluster_Internal.h"
#import "MTRServerEndpoint_Internal.h"
#import "MTRUnfairLock.h"

#import <Matter/MTRClusterConstants.h>
#import <Matter/MTRServerEndpoint.h>

#include <app/server-cluster/ServerClusterInterface.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <lib/core/CHIPError.h>
#include <lib/core/DataModelTypes.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/SafeInt.h>
#include <platform/LockTracker.h>

#include <memory>
#include <vector>

using namespace chip;

namespace {

// A built-in cluster hosted on an endpoint, with the access grants that apply
// to it. None of these change after the endpoint is associated.
struct MTRBuiltInServerCluster {
    ClusterId clusterId;
    MTRBuiltInServerClusterCreator creator;
    NSSet<MTRAccessGrant *> * accessGrants;
};

} // anonymous namespace

MTR_DIRECT_MEMBERS
@implementation MTRServerEndpoint {
    /**
     * The access grants our API consumer can manipulate directly.  Never
     * touched on the Matter queue.
     */
    NSMutableSet<MTRAccessGrant *> * _accessGrants;
    NSMutableArray<MTRServerCluster *> * _serverClusters;
    std::vector<MTRBuiltInServerCluster> _builtInClusters;
    MTRDeviceController * __weak _deviceController;

    // Created during association and destroyed in invalidate, both under
    // _lock.  In between, only dereferenced on the Matter queue.
    std::unique_ptr<MTRRegisteredServerEndpoint> _registeredEndpoint;

    NSSet<MTRAccessGrant *> * _matterAccessGrants;

    /**
     * _lock always protects access to all our mutable ivars (the ones that are
     * modified after init), except when we are on the Matter queue.  The
     * interaction with the Matter queue is handled by ensuring that mutation of
     * members can only happen on the matter queue (when we are associated with
     * a controller) or not on the matter queue (when we are not associated with
     * a controller).  And controller association changes happen under the lock.
     */
    os_unfair_lock _lock;
}

- (nullable instancetype)initWithEndpointID:(NSNumber *)endpointID deviceTypes:(NSArray<MTRDeviceTypeRevision *> *)deviceTypes
{
    auto endpointIDValue = endpointID.unsignedLongLongValue;
    if (!CanCastTo<EndpointId>(endpointIDValue)) {
        MTR_LOG_ERROR("MTRServerEndpoint provided too-large endpoint ID: 0x%llx", endpointIDValue);
        return nil;
    }

    auto id = static_cast<EndpointId>(endpointIDValue);
    if (!IsValidEndpointId(id)) {
        MTR_LOG_ERROR("MTRServerEndpoint provided invalid endpoint ID: 0x%x", id);
        return nil;
    }

    if (id == kRootEndpointId) {
        // We don't allow this; we use that endpoint for our own purposes in
        // Matter.framework.
        MTR_LOG_ERROR("MTRServerEndpoint provided invalid endpoint ID: 0x%x", id);
        return nil;
    }

    if (deviceTypes.count == 0) {
        MTR_LOG_ERROR("MTRServerEndpoint needs a non-empty list of device types");
        return nil;
    }

    return [self initInternalWithEndpointID:endpointID deviceTypes:deviceTypes accessGrants:[NSSet set] clusters:@[]];
}

+ (MTRServerEndpoint *)rootNodeEndpoint
{
    return [[MTRServerEndpoint alloc] initInternalWithEndpointID:@(kRootEndpointId) deviceTypes:@[] accessGrants:[NSSet set] clusters:@[]];
}

- (instancetype)initInternalWithEndpointID:(NSNumber *)endpointID deviceTypes:(NSArray<MTRDeviceTypeRevision *> *)deviceTypes accessGrants:(NSSet *)accessGrants clusters:(NSArray *)clusters
{
    if (!(self = [super init])) {
        return nil;
    }

    _lock = OS_UNFAIR_LOCK_INIT;
    _endpointID = [endpointID copy];
    _deviceTypes = [deviceTypes copy];
    _accessGrants = [[NSMutableSet alloc] init];
    _serverClusters = [[NSMutableArray alloc] init];
    _matterAccessGrants = [NSSet set];

    for (MTRAccessGrant * grant in accessGrants) {
        // Since our state is MTRServerEndpointStateInitializing, we know this
        // will succeed.
        [self addAccessGrant:[grant copy]];
    }

    for (MTRServerCluster * cluster in clusters) {
        // Since our state is MTRServerEndpointStateInitializing and the initial
        // cluster array was valid, we know this will succeed.
        [self addServerCluster:[cluster copy]];
    }

    return self;
}

- (void)updateMatterAccessGrants
{
    os_unfair_lock_assert_owner(&self->_lock);

    MTRDeviceController * deviceController = _deviceController;
    if (deviceController == nil) {
        // _matterAccessGrants will be updated when we get bound to a controller.
        return;
    }

    [deviceController asyncDispatchToMatterQueue:^{
        std::lock_guard lock(self->_lock);
        // A block that runs after invalidate finds _registeredEndpoint cleared.
        // One queued before a re-association can run after it, so it reads
        // _accessGrants when it runs.
        if (self->_registeredEndpoint != nullptr) {
            self->_matterAccessGrants = [self->_accessGrants copy];
        }
    }
                                    errorHandler:nil];
}

- (void)addAccessGrant:(MTRAccessGrant *)accessGrant
{
    std::lock_guard lock(self->_lock);

    [_accessGrants addObject:accessGrant];

    [self updateMatterAccessGrants];
}

- (void)removeAccessGrant:(MTRAccessGrant *)accessGrant;
{
    std::lock_guard lock(self->_lock);

    [_accessGrants removeObject:accessGrant];

    [self updateMatterAccessGrants];
}

- (NSArray<MTRAccessGrant *> *)matterAccessGrants
{
    std::lock_guard lock(self->_lock);

    return [_matterAccessGrants allObjects];
}

- (BOOL)addServerCluster:(MTRServerCluster *)serverCluster
{
    std::lock_guard lock(self->_lock);

    if (_deviceController != nil || _registeredEndpoint != nullptr) {
        MTR_LOG_ERROR("Cannot add cluster on endpoint %llu which is already in use", _endpointID.unsignedLongLongValue);
        return NO;
    }

    if ([self _hasClusterWithIDWhileLocked:static_cast<ClusterId>(serverCluster.clusterID.unsignedLongLongValue)]) {
        MTR_LOG_ERROR("Cannot add second cluster with ID " ChipLogFormatMEI " on endpoint %llu", ChipLogValueMEI(serverCluster.clusterID.unsignedLongLongValue), _endpointID.unsignedLongLongValue);
        return NO;
    }

    if (![serverCluster addToEndpoint:static_cast<EndpointId>(_endpointID.unsignedLongLongValue)]) {
        return NO;
    }
    [_serverClusters addObject:serverCluster];

    return YES;
}

- (BOOL)_hasClusterWithIDWhileLocked:(ClusterId)clusterID
{
    os_unfair_lock_assert_owner(&self->_lock);

    for (MTRServerCluster * existingCluster in _serverClusters) {
        if (existingCluster.clusterID.unsignedLongLongValue == clusterID) {
            return YES;
        }
    }

    for (auto & builtIn : _builtInClusters) {
        if (builtIn.clusterId == clusterID) {
            return YES;
        }
    }

    return NO;
}

- (BOOL)addBuiltInServerClusterWithID:(ClusterId)clusterID
                              creator:(MTRBuiltInServerClusterCreator)creator
                         accessGrants:(NSArray<MTRAccessGrant *> *)accessGrants
{
    std::lock_guard lock(self->_lock);

    if (_deviceController != nil || _registeredEndpoint != nullptr) {
        MTR_LOG_ERROR("Cannot add built-in cluster on endpoint %llu which is already in use", _endpointID.unsignedLongLongValue);
        return NO;
    }

    if (clusterID == MTRClusterIDTypeDescriptorID) {
        MTR_LOG_ERROR("Cannot add a built-in Descriptor cluster on endpoint %llu; the endpoint provides its own", _endpointID.unsignedLongLongValue);
        return NO;
    }

    if ([self _hasClusterWithIDWhileLocked:clusterID]) {
        MTR_LOG_ERROR("Cannot add second cluster with ID " ChipLogFormatMEI " on endpoint %llu", ChipLogValueMEI(clusterID), _endpointID.unsignedLongLongValue);
        return NO;
    }

    _builtInClusters.push_back({ clusterID, std::move(creator), [NSSet setWithArray:accessGrants] });
    return YES;
}

- (BOOL)associateWithController:(nullable MTRDeviceController *)controller
{
    std::lock_guard lock(self->_lock);

    MTRDeviceController * existingController = _deviceController;
    if (existingController != nil || _registeredEndpoint != nullptr) {
        MTR_LOG_ERROR("Cannot associate MTRServerEndpoint with controller %@; already associated with controller %@",
            controller.uniqueIdentifier, existingController.uniqueIdentifier);
        return NO;
    }

    // After this point we have to make sure we clean up on any failures.
    if (![self finishAssociationWithController:controller]) {
        [self _invalidateWhileLocked];
        return NO;
    }

    return YES;
}

- (BOOL)finishAssociationWithController:(nullable MTRDeviceController *)controller
{
    os_unfair_lock_assert_owner(&self->_lock);

    // The Matter-side state is built from the clusters and their attribute
    // lists, so neither may change after this point: addServerCluster and
    // addBuiltInServerClusterWithID fail once _registeredEndpoint exists, and
    // addAttribute fails once a cluster's attributes are frozen.
    for (MTRServerCluster * cluster in _serverClusters) {
        if (![cluster freezeAttributesForAssociation]) {
            return NO;
        }
    }

    auto endpointId = static_cast<EndpointId>(_endpointID.unsignedLongLongValue);
    std::vector<std::unique_ptr<app::ServerClusterInterface>> builtInClusters;
    builtInClusters.reserve(_builtInClusters.size());
    for (auto & builtIn : _builtInClusters) {
        auto cluster = builtIn.creator(endpointId);
        auto paths = cluster->GetPaths();
        if (paths.size() != 1 || paths[0] != app::ConcreteClusterPath(endpointId, builtIn.clusterId)) {
            MTR_LOG_ERROR("Built-in cluster " ChipLogFormatMEI " for endpoint %u has the wrong paths", ChipLogValueMEI(builtIn.clusterId), endpointId);
        }
        builtInClusters.push_back(std::move(cluster));
    }
    _registeredEndpoint = std::make_unique<MTRRegisteredServerEndpoint>(endpointId, _deviceTypes, _serverClusters, std::move(builtInClusters));

    for (MTRServerCluster * cluster in _serverClusters) {
        auto * clusterInterface = _registeredEndpoint->InterfaceForCluster(static_cast<ClusterId>(cluster.clusterID.unsignedLongLongValue));
        if (![cluster associateWithController:controller clusterInterface:clusterInterface]) {
            return NO;
        }
    }

    // Snapshot _matterAccessGrants now; after this point it will only be
    // updated on the Matter queue.
    _matterAccessGrants = [_accessGrants copy];

    _deviceController = controller;

    MTR_LOG("Associated %@, cluster count %llu, with controller %@",
        [self _descriptionWhileLocked], static_cast<unsigned long long>(_serverClusters.count + _builtInClusters.size()), controller);

    return YES;
}

- (void)registerMatterEndpointWithProvider:(app::CodeDrivenDataModelProvider &)provider
{
    assertChipStackLockedByCurrentThread();

    if (_registeredEndpoint == nullptr) {
        MTR_LOG_ERROR("%@ cannot be registered; it is not associated with a controller", self);
        return;
    }

    CHIP_ERROR err = _registeredEndpoint->Register(provider);
    if (err != CHIP_NO_ERROR) {
        MTR_LOG_ERROR("Unexpected failure to define our Matter endpoint %llu: %" CHIP_ERROR_FORMAT, _endpointID.unsignedLongLongValue, err.Format());
    }
}

- (void)unregisterMatterEndpoint
{
    assertChipStackLockedByCurrentThread();

    if (_registeredEndpoint != nullptr) {
        _registeredEndpoint->Unregister();
    }
}

- (void)invalidate
{
    std::lock_guard lock(self->_lock);
    [self _invalidateWhileLocked];
}

- (void)_invalidateWhileLocked
{
    os_unfair_lock_assert_owner(&self->_lock);

    // Undo any work associateWithController did.  The clusters stop
    // referencing _registeredEndpoint before it is destroyed.
    for (MTRServerCluster * cluster in _serverClusters) {
        [cluster invalidate];
    }

    // We generally promise to only touch _matterAccessGrants on the Matter
    // queue after associateWithController succeeds, but we are no longer being
    // looked at from that queue, so it's safe to reset it here.
    _matterAccessGrants = [NSSet set];
    _registeredEndpoint.reset();
    _deviceController = nil;
}

- (NSArray<MTRAccessGrant *> *)matterAccessGrantsForCluster:(NSNumber *)clusterID
{
    assertChipStackLockedByCurrentThread();

    NSMutableArray<MTRAccessGrant *> * grants = [[_matterAccessGrants allObjects] mutableCopy];
    for (MTRServerCluster * cluster in _serverClusters) {
        if ([cluster.clusterID isEqual:clusterID]) {
            [grants addObjectsFromArray:cluster.matterAccessGrants];
        }
    }

    for (auto & builtIn : _builtInClusters) {
        if (builtIn.clusterId == clusterID.unsignedLongLongValue) {
            [grants addObjectsFromArray:[builtIn.accessGrants allObjects]];
            break;
        }
    }

    return [grants copy];
}

- (NSArray<MTRAccessGrant *> *)accessGrants
{
    std::lock_guard lock(_lock);

    return [_accessGrants allObjects];
}

- (NSArray<MTRServerCluster *> *)serverClusters
{
    std::lock_guard lock(_lock);

    return [_serverClusters copy];
}

- (NSString *)description
{
    std::lock_guard lock(_lock);
    return [self _descriptionWhileLocked];
}

- (NSString *)_descriptionWhileLocked
{
    os_unfair_lock_assert_owner(&self->_lock);
    return [NSString stringWithFormat:@"<MTRServerEndpoint id %u>", static_cast<EndpointId>(_endpointID.unsignedLongLongValue)];
}

@end
