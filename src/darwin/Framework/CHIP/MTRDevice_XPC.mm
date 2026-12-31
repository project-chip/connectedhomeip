//
/**
 *    Copyright (c) 2023 Project CHIP Authors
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

#import "MTRDevice_XPC.h"

// Need to move these to PCHs...
#import <Matter/MTRDefines.h>
#import <Matter/MTRDeviceControllerParameters.h>

#import "MTRDeviceController_Internal.h"
#import "MTRDeviceController_XPC_Internal.h"

#import "MTRAsyncWorkQueue.h"
#import "MTRAttestationTrustStoreBridge.h"
#import "MTRBaseDevice_Internal.h"
#import "MTRCommissionableBrowser.h"
#import "MTRCommissionableBrowserResult_Internal.h"
#import "MTRCommissioningParameters.h"
#import "MTRConversion.h"
#import "MTRDefines_Internal.h"
#import "MTRDeviceAttestationDelegateBridge.h"
#import "MTRDeviceConnectionBridge.h"
#import "MTRDeviceController.h"
#import "MTRDeviceControllerDelegateBridge.h"
#import "MTRDeviceControllerFactory_Internal.h"
#import "MTRDeviceControllerLocalTestStorage.h"
#import "MTRDeviceControllerStartupParams.h"
#import "MTRDeviceControllerStartupParams_Internal.h"
#import "MTRDeviceController_Concrete.h"
#import "MTRDeviceController_XPC.h"
#import "MTRDeviceDataValidation.h"
#import "MTRDevice_Concrete.h"
#import "MTRDevice_Internal.h"
#import "MTRDevice_XPC_Internal.h"
#import "MTRError_Internal.h"
#import "MTRKeypair.h"
#import "MTRLogging_Internal.h"
#import "MTRMetricKeys.h"
#import "MTRMetricsCollector.h"
#import "MTRP256KeypairBridge.h"
#import "MTRPersistentStorageDelegateBridge.h"
#import "MTRServerEndpoint_Internal.h"
#import "MTRSetupPayload.h"
#import "MTRTimeUtils.h"
#import "MTRUnfairLock.h"
#import "MTRUserInvokeToken_Internal.h"
#import "MTRUtilities.h"
#import "NSDataSpanConversion.h"
#import "NSStringSpanConversion.h"

#include <atomic>
#include <dns_sd.h>
#include <mutex>
#include <string>

#import <os/lock.h>

#define MTR_DEVICE_SIMPLE_REMOTE_XPC_GETTER(NAME, TYPE, DEFAULT_VALUE, GETTER_NAME)                                                                            \
    MTR_SIMPLE_REMOTE_XPC_GETTER([(MTRDeviceController_XPC *) [self deviceController] xpcConnection], NAME, TYPE, DEFAULT_VALUE, GETTER_NAME, deviceController \
                                 : [[self deviceController] uniqueIdentifier] nodeID                                                                           \
                                 : [self nodeID])

#define MTR_DEVICE_COMPLEX_REMOTE_XPC_GETTER(SIGNATURE, TYPE, DEFAULT_VALUE, ADDITIONAL_ARGUMENTS)                                                                            \
    MTR_COMPLEX_REMOTE_XPC_GETTER([(MTRDeviceController_XPC *) [self deviceController] xpcConnection], SIGNATURE, TYPE, DEFAULT_VALUE, ADDITIONAL_ARGUMENTS, deviceController \
                                  : [[self deviceController] uniqueIdentifier] nodeID                                                                                         \
                                  : [self nodeID])

#define MTR_DEVICE_SIMPLE_REMOTE_XPC_COMMAND(METHOD_SIGNATURE, ADDITIONAL_ARGUMENTS)                                                                            \
    MTR_SIMPLE_REMOTE_XPC_COMMAND([(MTRDeviceController_XPC *) [self deviceController] xpcConnection], METHOD_SIGNATURE, ADDITIONAL_ARGUMENTS, deviceController \
                                  : [[self deviceController] uniqueIdentifier] nodeID                                                                           \
                                  : [self nodeID])

// One message to the server that waits behind a user invoke held until the server's token support is known.
@interface MTRDeviceXPCHeldWork : NSObject
- (instancetype)initWaitingForTokenSupport:(BOOL)waitsForTokenSupport run:(void (^)(MTRUserInvokeTokenSupport support))run;
@property (nonatomic, readonly) BOOL waitsForTokenSupport;
@property (nonatomic, readonly) void (^run)(MTRUserInvokeTokenSupport support);
@end

@implementation MTRDeviceXPCHeldWork
- (instancetype)initWaitingForTokenSupport:(BOOL)waitsForTokenSupport run:(void (^)(MTRUserInvokeTokenSupport support))run
{
    if (self = [super init]) {
        _waitsForTokenSupport = waitsForTokenSupport;
        _run = [run copy];
    }
    return self;
}
@end

// How long a token invoke with no timeout of its own is held for the server to say whether it supports tokens.
static const int64_t kMTRUserInvokeTokenSupportWaitCapMs = 10000;

@implementation MTRDevice_XPC {
    // Protects _heldWork and _waitingForTokenSupport.
    os_unfair_lock _heldWorkLock;
    NSMutableArray<MTRDeviceXPCHeldWork *> * _heldWork;
    BOOL _waitingForTokenSupport;
    // Held while a message is sent or held, and while held work is sent, so that a later message cannot be sent
    // between a held item leaving _heldWork and its send.
    std::recursive_mutex _sendOrderLock;
}

@synthesize _internalState;
@synthesize queue = _queue;

- (instancetype)initWithNodeID:(NSNumber *)nodeID controller:(MTRDeviceController_XPC *)controller
{
    if (self = [super initForSubclassesWithNodeID:nodeID controller:controller]) {
        _queue = dispatch_queue_create("org.csa-iot.matter.framework.devicexpc.workqueue", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
        _heldWorkLock = OS_UNFAIR_LOCK_INIT;
        _heldWork = [NSMutableArray array];
    }

    return self;
}

- (void)dealloc
{
    [self _setInternalState:nil];
}

- (NSString *)description
{
    NSString * wifi;
    NSString * thread;
    NSNumber * networkFeatures = [self._internalState objectForKey:kMTRDeviceInternalPropertyNetworkFeatures];

    if (networkFeatures == nil) {
        wifi = @"NO";
        thread = @"NO";
    } else {
        wifi = MTR_YES_NO(networkFeatures.unsignedLongLongValue & MTRNetworkCommissioningFeatureWiFiNetworkInterface);
        thread = MTR_YES_NO(networkFeatures.unsignedLongLongValue & MTRNetworkCommissioningFeatureThreadNetworkInterface);
    }

    // TODO: Add these to the description
    // MTR_OPTIONAL_ATTRIBUTE(kMTRDeviceInternalPropertyLastSubscriptionAttemptWait, _lastSubscriptionAttemptWaitForDescription, properties);
    // MTR_OPTIONAL_ATTRIBUTE(kMTRDeviceInternalPropertyMostRecentReportTime, _mostRecentReportTimeForDescription, properties);
    // MTR_OPTIONAL_ATTRIBUTE(kMTRDeviceInternalPropertyLastSubscriptionFailureTime, _lastSubscriptionFailureTimeForDescription, properties);

    return [NSString stringWithFormat:@"<%@: %p, node: %016llX-%016llX (%llu), VID: %@, PID: %@, WiFi: %@, Thread: %@, controller: %@ state: %lu>",
                     NSStringFromClass(self.class), self,
                     _deviceController.compressedFabricID.unsignedLongLongValue,
                     _nodeID.unsignedLongLongValue,
                     _nodeID.unsignedLongLongValue,
                     [self vendorID],
                     [self productID],
                     wifi,
                     thread,
                     _deviceController.uniqueIdentifier,
                     (unsigned long) [MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyDeviceState], NSNumber) unsignedLongValue]];
}

- (nullable NSNumber *)vendorID
{
    return [[self._internalState objectForKey:kMTRDeviceInternalPropertyKeyVendorID] copy];
}

- (nullable NSNumber *)productID
{
    return [[self._internalState objectForKey:kMTRDeviceInternalPropertyKeyProductID] copy];
}

- (MTRNetworkCommissioningFeature)networkCommissioningFeatures
{
    return [[self._internalState objectForKey:kMTRDeviceInternalPropertyNetworkFeatures] unsignedIntValue];
}

#pragma mark - Delegate added/removed callbacks

- (void)_delegateAdded:(id<MTRDeviceDelegate>)delegate
{
    os_unfair_lock_assert_owner(&self->_lock);

    [super _delegateAdded:delegate];
    MTR_LOG("%@ delegate added: %@", self, delegate);

    // dispatch to own queue so we're not holding our lock while calling out to the controller code.
    dispatch_async(self.queue, ^{
        [(MTRDeviceController_XPC *) [self deviceController] _updateRegistrationInfo];
    });
}

- (void)_delegateRemoved:(id<MTRDeviceDelegate>)delegate
{
    os_unfair_lock_assert_owner(&self->_lock);

    [super _delegateRemoved:delegate];
    MTR_LOG("%@ delegate removed: %@", self, delegate);

    // dispatch to own queue so we're not holding our lock while calling out to the controller code.
    dispatch_async(self.queue, ^{
        [(MTRDeviceController_XPC *) [self deviceController] _updateRegistrationInfo];
    });
}

- (void)_interestedPathsChanged
{
    os_unfair_lock_assert_owner(&self->_lock);

    [super _interestedPathsChanged];

    dispatch_async(self.queue, ^{
        [(MTRDeviceController_XPC *) [self deviceController] _updateRegistrationInfo];
    });
}

#pragma mark - Client Callbacks (MTRDeviceDelegate)

// required methods for MTRDeviceDelegates
- (oneway void)device:(NSNumber *)nodeID stateChanged:(MTRDeviceState)state
{
    // Not needed, since internal will get this
}

- (oneway void)device:(NSNumber *)nodeID receivedAttributeReport:(NSArray<MTRDeviceResponseValueDictionary> *)attributeReport
{
    MTR_LOG("%@ %s", self, __PRETTY_FUNCTION__);
    if (!MTR_SAFE_CAST(nodeID, NSNumber)) {
        MTR_LOG_ERROR("%@ invalid device:receivedAttributeReport: nodeID: %@", self, nodeID);
        return;
    }

    if (!MTRAttributeReportIsWellFormed(attributeReport)) {
        MTR_LOG_ERROR("%@ invalid device:receivedAttributeReport: attributeReport: %@", self, attributeReport);
        return;
    }

    [self _lockAndCallDelegatesWithBlock:^(id<MTRDeviceDelegate> delegate) {
        [delegate device:self receivedAttributeReport:attributeReport];
    }];

    std::lock_guard lock(_lock);
    for (NSDictionary<NSString *, id> * report in attributeReport) {
        if (!MTR_SAFE_CAST(report, NSDictionary)) {
            MTR_LOG_ERROR("%@ handed a response-value that is not a dictionary: %@", self, report);
            continue;
        }

        MTRAttributePath * path = MTR_SAFE_CAST(report[MTRAttributePathKey], MTRAttributePath);
        if (!path) {
            MTR_LOG_ERROR("%@ no valid path for attribute report %@", self, report);
            continue;
        }

        MTRDeviceDataValueDictionary value = report[MTRDataKey];
        if (!value) {
            // This is normal; this could be an error report.
            continue;
        }

        if (!MTR_SAFE_CAST(value, NSDictionary)) {
            MTR_LOG_ERROR("%@ invalid data-value reported: %@", self, report);
            continue;
        }

        [self _attributeValue:value reportedForPath:path];
    }
}

- (oneway void)device:(NSNumber *)nodeID receivedEventReport:(NSArray<MTRDeviceResponseValueDictionary> *)eventReport
{
    MTR_LOG("%@ %s", self, __PRETTY_FUNCTION__);
    if (!MTR_SAFE_CAST(nodeID, NSNumber)) {
        MTR_LOG_ERROR("%@ invalid device:receivedEventReport: nodeID: %@", self, nodeID);
        return;
    }

    if (!MTREventReportIsWellFormed(eventReport)) {
        MTR_LOG_ERROR("%@ invalid device:receivedEventReport: eventReport: %@", self, eventReport);
        return;
    }

    [self _lockAndCallDelegatesWithBlock:^(id<MTRDeviceDelegate> delegate) {
        [delegate device:self receivedEventReport:eventReport];
    }];
}

// optional methods for MTRDeviceDelegates - check for implementation before calling
- (oneway void)deviceBecameActive:(NSNumber *)nodeID
{
    MTR_LOG("%@ %s", self, __PRETTY_FUNCTION__);
    if (!MTR_SAFE_CAST(nodeID, NSNumber)) {
        MTR_LOG_ERROR("%@ invalid deviceBecameActive: nodeID: %@", self, nodeID);
        return;
    }

    [self _lockAndCallDelegatesWithBlock:^(id<MTRDeviceDelegate> delegate) {
        if ([delegate respondsToSelector:@selector(deviceBecameActive:)]) {
            [delegate deviceBecameActive:self];
        }
    }];
}

- (oneway void)deviceCachePrimed:(NSNumber *)nodeID
{
    // Not needed since this is a state update now
}

- (BOOL)diagnosticLogTransferInProgress
{
    NSNumber * diagnosticLogTransferInProgressNumber = MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyDiagnosticLogTransferInProgress], NSNumber);
    return diagnosticLogTransferInProgressNumber.boolValue;
}

- (oneway void)deviceConfigurationChanged:(NSNumber *)nodeID
{
    MTR_LOG("%@ %s", self, __PRETTY_FUNCTION__);
    if (!MTR_SAFE_CAST(nodeID, NSNumber)) {
        MTR_LOG_ERROR("%@ invalid deviceConfigurationChanged: nodeID: %@", self, nodeID);
        return;
    }

    [self _lockAndCallDelegatesWithBlock:^(id<MTRDeviceDelegate> delegate) {
        if ([delegate respondsToSelector:@selector(deviceConfigurationChanged:)]) {
            [delegate deviceConfigurationChanged:self];
        }
    }];
}

- (BOOL)_ensureValidValuesForKeys:(const NSDictionary<NSString *, Class> *)keys inInternalState:(NSMutableDictionary *)internalState valueRequired:(BOOL)required
{
    for (NSString * key in keys) {
        id value = internalState[key];
        if (!value) {
            if (required) {
                MTR_LOG_ERROR("%@ device:internalStateUpdated: handed state with no value for \"%@\": %@", self, key, value);
                return NO;
            }

            continue;
        }
        if (![value isKindOfClass:keys[key]]) {
            MTR_LOG_ERROR("%@ device:internalStateUpdated: handed state with invalid value of type %@ for \"%@\": %@", self,
                NSStringFromClass([value class]), key, value);
            if (required) {
                return NO;
            }

            // If an optional value is invalid, just drop it and press on with
            // the other parts of the state, so we don't break those pieces
            // just because something optional has gone awry.
            [internalState removeObjectForKey:key];
        }
    }

    return YES;
}

- (oneway void)device:(NSNumber *)nodeID internalStateUpdated:(NSDictionary *)dictionary
{
    MTR_LOG("%@ %s", self, __PRETTY_FUNCTION__);
    if (!MTR_SAFE_CAST(nodeID, NSNumber)) {
        MTR_LOG_ERROR("%@ invalid device:internalStateUpdated: nodeID: %@", self, nodeID);
        return;
    }

    if (!MTR_SAFE_CAST(dictionary, NSDictionary)) {
        MTR_LOG_ERROR("%@ invalid device:internalStateUpdated dictionary: %@", self, dictionary);
        return;
    }

    [self _updateInternalState:[dictionary mutableCopy]];
}

- (void)_updateInternalState:(NSMutableDictionary *)newState
{
    static const auto * requiredInternalStateKeys = @{
        kMTRDeviceInternalPropertyDeviceState : NSNumber.class,
        kMTRDeviceInternalPropertyLastSubscriptionAttemptWait : NSNumber.class,
    };

    static const auto * optionalInternalStateKeys = @{
        kMTRDeviceInternalPropertyKeyVendorID : NSNumber.class,
        kMTRDeviceInternalPropertyKeyProductID : NSNumber.class,
        kMTRDeviceInternalPropertyNetworkFeatures : NSNumber.class,
        kMTRDeviceInternalPropertyMostRecentReportTime : NSDate.class,
        kMTRDeviceInternalPropertyLastSubscriptionFailureTime : NSDate.class,
        kMTRDeviceInternalPropertyDiagnosticLogTransferInProgress : NSNumber.class
    };

    VerifyOrReturn([self _ensureValidValuesForKeys:requiredInternalStateKeys inInternalState:newState valueRequired:YES]);
    VerifyOrReturn([self _ensureValidValuesForKeys:optionalInternalStateKeys inInternalState:newState valueRequired:NO]);

    NSNumber * oldStateNumber = MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyDeviceState], NSNumber);
    NSNumber * newStateNumber = MTR_SAFE_CAST(newState[kMTRDeviceInternalPropertyDeviceState], NSNumber);

    NSNumber * oldPrimedState = MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyDeviceCachePrimed], NSNumber);
    NSNumber * newPrimedState = MTR_SAFE_CAST(newState[kMTRDeviceInternalPropertyDeviceCachePrimed], NSNumber);

    [self _setInternalState:newState];

    if (!MTREqualObjects(oldStateNumber, newStateNumber)) {
        MTRDeviceState state = self.state;
        [self _lockAndCallDelegatesWithBlock:^(id<MTRDeviceDelegate> delegate) {
            [delegate device:self stateChanged:state];
        }];
    }

    if (!MTREqualObjects(oldPrimedState, newPrimedState)) {
        [self _lockAndCallDelegatesWithBlock:^(id<MTRDeviceDelegate> delegate) {
            if ([delegate respondsToSelector:@selector(deviceCachePrimed:)]) {
                [delegate deviceCachePrimed:self];
            }
        }];
    }
}

- (MTRDeviceState)state
{
    // TEMPORARY WORKAROUND for UNTIL WE HAVE the addDelegate flow fixed
    if (![self delegateExists]) {
        return MTRDeviceStateReachable;
    }

    NSNumber * stateNumber = MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyDeviceState], NSNumber);
    switch (static_cast<MTRDeviceState>(stateNumber.unsignedIntegerValue)) {
    default:
    case MTRDeviceStateUnknown:
        return MTRDeviceStateUnknown;

    case MTRDeviceStateUnreachable:
        return MTRDeviceStateUnreachable;

    case MTRDeviceStateReachable:
        return MTRDeviceStateReachable;
    }

    MTR_LOG_ERROR("stateNumber from internal state is an invalid value: %@", stateNumber);

    return MTRDeviceStateUnknown;
}

- (BOOL)deviceCachePrimed
{
    NSNumber * deviceCachePrimedNumber = MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyDeviceCachePrimed], NSNumber);
    return deviceCachePrimedNumber.boolValue;
}

- (nullable NSDate *)estimatedStartTime
{
    return MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyEstimatedStartTime], NSDate);
}

- (nullable NSNumber *)estimatedSubscriptionLatency
{
    return MTR_SAFE_CAST(self._internalState[kMTRDeviceInternalPropertyEstimatedSubscriptionLatency], NSNumber);
}

#pragma mark - Remote Commands

MTR_DEVICE_COMPLEX_REMOTE_XPC_GETTER(_unvalidatedReadAttributeWithEndpointID
                                     : (NSNumber *) endpointID clusterID
                                     : (NSNumber *) clusterID attributeID
                                     : (NSNumber *) attributeID params
                                     : (MTRReadParams * _Nullable) params,
                                     id,
                                     nil,
                                     readAttributeWithEndpointID
                                     : endpointID clusterID
                                     : clusterID attributeID
                                     : attributeID params
                                     : params withReply)

- (MTRDeviceDataValueDictionary _Nullable)readAttributeWithEndpointID:(NSNumber *)endpointID
                                                            clusterID:(NSNumber *)clusterID
                                                          attributeID:(NSNumber *)attributeID
                                                               params:(MTRReadParams * _Nullable)params
{
    id value = [self _unvalidatedReadAttributeWithEndpointID:endpointID clusterID:clusterID attributeID:attributeID params:params];
    if (value != nil && !MTRAttributeDataValueIsWellFormed(value)) {
        MTR_LOG_ERROR("%@ got invalid data-value for (%@, %@, %@): %@", self, endpointID, clusterID, attributeID, value);
        return nil;
    }

    return value;
}

MTR_DEVICE_SIMPLE_REMOTE_XPC_COMMAND(_sendWriteAttributeWithEndpointID
                                     : (NSNumber *) endpointID clusterID
                                     : (NSNumber *) clusterID attributeID
                                     : (NSNumber *) attributeID value
                                     : (id) value expectedValueInterval
                                     : (NSNumber *) expectedValueInterval timedWriteTimeout
                                     : (NSNumber * _Nullable) timeout, writeAttributeWithEndpointID
                                     : endpointID clusterID
                                     : clusterID attributeID
                                     : attributeID value
                                     : value expectedValueInterval
                                     : expectedValueInterval timedWriteTimeout
                                     : timeout)

MTR_DEVICE_COMPLEX_REMOTE_XPC_GETTER(_unvalidatedReadAttributePaths
                                     : (NSArray<MTRAttributeRequestPath *> *) attributePaths,
                                     id,
                                     [NSArray array], // Default return value
                                     readAttributePaths
                                     : attributePaths withReply)

- (NSArray<MTRDeviceResponseValueDictionary> *)readAttributePaths:(NSArray<MTRAttributeRequestPath *> *)attributePaths
{
    id values = [self _unvalidatedReadAttributePaths:attributePaths];
    // Like a malformed attribute report, a malformed reply is dropped as a whole.
    if (!MTRAttributeReportIsWellFormed(values)) {
        MTR_LOG_ERROR("%@ got invalid response-values for %@: %@", self, attributePaths, values);
        return [NSArray array];
    }

    for (MTRDeviceResponseValueDictionary value in values) {
        if (value[MTRDataKey] == nil) {
            MTR_LOG_ERROR("%@ got response-value without data for %@: %@", self, attributePaths, value);
            return [NSArray array];
        }
    }

    return values;
}

// Validates an invoke reply from the server and passes it to the completion on the caller's queue.
- (MTRDeviceResponseHandler)_invokeReplyHandlerWithEndpointID:(NSNumber *)endpointID
                                                    clusterID:(NSNumber *)clusterID
                                                    commandID:(NSNumber *)commandID
                                                        queue:(dispatch_queue_t)queue
                                                   completion:(MTRDeviceResponseHandler)completion
{
    return ^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        dispatch_async(queue, ^{
            if (values == nil && error == nil) {
                MTR_LOG_ERROR("%@ got invoke response for (%@, %@, %@) without values or error", self, endpointID, clusterID, commandID);
                completion(nil, [MTRError errorForCHIPErrorCode:CHIP_ERROR_INVALID_ARGUMENT]);
                return;
            }

            if (error != nil && !MTR_SAFE_CAST(error, NSError)) {
                MTR_LOG_ERROR("%@ got invoke response for (%@, %@, %@) that has invalid error object: %@", self, endpointID, clusterID, commandID, error);
                completion(nil, [MTRError errorForCHIPErrorCode:CHIP_ERROR_INVALID_ARGUMENT]);
                return;
            }

            if (values != nil && !MTRInvokeResponseIsWellFormed(values)) {
                MTR_LOG_ERROR("%@ got invoke response for (%@, %@, %@) that has invalid data: %@", self, clusterID, commandID, values, values);
                completion(nil, [MTRError errorForCHIPErrorCode:CHIP_ERROR_INVALID_ARGUMENT]);
                return;
            }

            if (values != nil && error != nil) {
                MTR_LOG_ERROR("%@ got invoke response for (%@, %@, %@) with both values and error: %@, %@", self, endpointID, clusterID, commandID, values, error);
                // Just propagate through the error.
                completion(nil, error);
                return;
            }

            completion(values, error);
        });
    };
}

- (void)_sendInvokeCommandWithEndpointID:(NSNumber *)endpointID
                               clusterID:(NSNumber *)clusterID
                               commandID:(NSNumber *)commandID
                           commandFields:(MTRDeviceDataValueDictionary)commandFields
                          expectedValues:(NSArray<NSDictionary<NSString *, id> *> * _Nullable)expectedValues
                   expectedValueInterval:(NSNumber * _Nullable)expectedValueInterval
                      timedInvokeTimeout:(NSNumber * _Nullable)timeout
             serverSideProcessingTimeout:(NSNumber * _Nullable)serverSideProcessingTimeout
                                   queue:(dispatch_queue_t)queue
                              completion:(MTRDeviceResponseHandler)completion
{
    NSXPCConnection * xpcConnection = [(MTRDeviceController_XPC *) [self deviceController] xpcConnection];

    @try {
        [[xpcConnection remoteObjectProxyWithErrorHandler:^(NSError * _Nonnull error) {
            MTR_LOG_ERROR("Invoke error: %@", error);
            dispatch_async(queue, ^{
                completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
            });
        }] deviceController:[[self deviceController] uniqueIdentifier]
                                 nodeID:[self nodeID]
            invokeCommandWithEndpointID:endpointID
                              clusterID:clusterID
                              commandID:commandID
                          commandFields:commandFields
                         expectedValues:expectedValues
                  expectedValueInterval:expectedValueInterval
                     timedInvokeTimeout:timeout
            serverSideProcessingTimeout:serverSideProcessingTimeout
                             completion:[self _invokeReplyHandlerWithEndpointID:endpointID clusterID:clusterID commandID:commandID queue:queue completion:completion]];
    } @catch (NSException * exception) {
        MTR_LOG_ERROR("Exception sending XPC message: %@", exception);
        dispatch_async(queue, ^{
            completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
        });
    }
}

#pragma mark - User invoke tokens

// Sends now, or behind held work so that a held user invoke is never overtaken by later messages to this device.
- (void)_sendOrHold:(dispatch_block_t)send
{
    std::lock_guard sendOrder(_sendOrderLock);
    {
        std::lock_guard lock(_heldWorkLock);
        if (_heldWork.count > 0) {
            [_heldWork addObject:[[MTRDeviceXPCHeldWork alloc] initWaitingForTokenSupport:NO run:^(MTRUserInvokeTokenSupport support) {
                send();
            }]];
            return;
        }
    }
    send();
}

- (BOOL)_removeHeldWork:(MTRDeviceXPCHeldWork * _Nullable)work
{
    std::lock_guard lock(_heldWorkLock);
    if (work == nil || ![_heldWork containsObject:work]) {
        return NO;
    }
    [_heldWork removeObjectIdenticalTo:work];
    return YES;
}

// Runs held work in order until it reaches a user invoke that still waits for token support to be known.
- (void)_drainHeldWork
{
    BOOL registerWaiter = NO;
    {
        std::lock_guard sendOrder(_sendOrderLock);
        MTRUserInvokeTokenSupport support = [(MTRDeviceController_XPC *) [self deviceController] userInvokeTokenSupport];
        while (true) {
            MTRDeviceXPCHeldWork * work;
            {
                std::lock_guard lock(_heldWorkLock);
                work = _heldWork.firstObject;
                if (work == nil) {
                    break;
                }
                if (work.waitsForTokenSupport && support == MTRUserInvokeTokenSupportUnknown) {
                    // Support can be reset after the waiter that called this ran; wait for it again.
                    registerWaiter = !_waitingForTokenSupport;
                    _waitingForTokenSupport = YES;
                    break;
                }
                [_heldWork removeObjectAtIndex:0];
            }
            work.run(support);
        }
    }
    if (registerWaiter) {
        [self _waitForTokenSupport];
    }
}

// Drains the held work once the server says whether it accepts user invoke tokens. The caller sets
// _waitingForTokenSupport first, so one waiter is registered at a time.
- (void)_waitForTokenSupport
{
    mtr_weakify(self);
    [(MTRDeviceController_XPC *) [self deviceController] whenUserInvokeTokenSupportKnown:^{
        mtr_strongify(self);
        VerifyOrReturn(self);
        {
            std::lock_guard lock(self->_heldWorkLock);
            self->_waitingForTokenSupport = NO;
        }
        [self _drainHeldWork];
    }];
}

- (void)_invokeCommandWithEndpointID:(NSNumber *)endpointID
                           clusterID:(NSNumber *)clusterID
                           commandID:(NSNumber *)commandID
                       commandFields:(MTRDeviceDataValueDictionary)commandFields
                      expectedValues:(NSArray<NSDictionary<NSString *, id> *> * _Nullable)expectedValues
               expectedValueInterval:(NSNumber * _Nullable)expectedValueInterval
                  timedInvokeTimeout:(NSNumber * _Nullable)timeout
         serverSideProcessingTimeout:(NSNumber * _Nullable)serverSideProcessingTimeout
                               queue:(dispatch_queue_t)queue
                          completion:(MTRDeviceResponseHandler)completion
{
    // Copied now, so an invoke held behind a user invoke sends what the caller passed.
    commandFields = [commandFields copy];
    expectedValues = [expectedValues copy];
    mtr_weakify(self);
    [self _sendOrHold:^{
        mtr_strongify(self);
        VerifyOrReturn(self);
        [self _sendInvokeCommandWithEndpointID:endpointID
                                     clusterID:clusterID
                                     commandID:commandID
                                 commandFields:commandFields
                                expectedValues:expectedValues
                         expectedValueInterval:expectedValueInterval
                            timedInvokeTimeout:timeout
                   serverSideProcessingTimeout:serverSideProcessingTimeout
                                         queue:queue
                                    completion:completion];
    }];
}

- (void)writeAttributeWithEndpointID:(NSNumber *)endpointID
                           clusterID:(NSNumber *)clusterID
                         attributeID:(NSNumber *)attributeID
                               value:(id)value
               expectedValueInterval:(NSNumber *)expectedValueInterval
                   timedWriteTimeout:(NSNumber * _Nullable)timeout
{
    // Copied now, so a write held behind a user invoke sends what the caller passed.
    value = [value copy];
    mtr_weakify(self);
    [self _sendOrHold:^{
        mtr_strongify(self);
        [self _sendWriteAttributeWithEndpointID:endpointID clusterID:clusterID attributeID:attributeID value:value expectedValueInterval:expectedValueInterval timedWriteTimeout:timeout];
    }];
}

- (void)_invokeCommandWithEndpointID:(NSNumber *)endpointID
                           clusterID:(NSNumber *)clusterID
                           commandID:(NSNumber *)commandID
                       commandFields:(MTRDeviceDataValueDictionary)commandFields
                      expectedValues:(NSArray<NSDictionary<NSString *, id> *> * _Nullable)expectedValues
               expectedValueInterval:(NSNumber * _Nullable)expectedValueInterval
                  timedInvokeTimeout:(NSNumber * _Nullable)timeout
         serverSideProcessingTimeout:(NSNumber * _Nullable)serverSideProcessingTimeout
                     userInvokeToken:(MTRUserInvokeToken * _Nullable)userInvokeToken
                               queue:(dispatch_queue_t)queue
                          completion:(MTRDeviceResponseHandler)completion
{
    if (userInvokeToken == nil) {
        [super _invokeCommandWithEndpointID:endpointID
                                  clusterID:clusterID
                                  commandID:commandID
                              commandFields:commandFields
                             expectedValues:expectedValues
                      expectedValueInterval:expectedValueInterval
                         timedInvokeTimeout:timeout
                serverSideProcessingTimeout:serverSideProcessingTimeout
                            userInvokeToken:nil
                                      queue:queue
                                 completion:completion];
        return;
    }

    // Copied now, so a held invoke sends what the caller passed.
    commandFields = [commandFields copy];
    expectedValues = [expectedValues copy];
    MTRDeviceController_XPC * controller = (MTRDeviceController_XPC *) [self deviceController];
    uint64_t invokeTimeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    auto fail = ^(MTRErrorCode code) {
        [userInvokeToken invokeCompleted];
        dispatch_async(queue, ^{
            completion(nil, [NSError errorWithDomain:MTRErrorDomain code:code userInfo:nil]);
        });
    };
    // The held work, its time limit and the support callback keep this device alive until the invoke is sent or
    // completed, at most the hold limit; removing the work from _heldWork ends the cycle.
    MTRDeviceXPCHeldWork * work = [[MTRDeviceXPCHeldWork alloc] initWaitingForTokenSupport:YES run:^(MTRUserInvokeTokenSupport support) {
        if (userInvokeToken.cancelled) {
            fail(MTRErrorCodeCancelled);
            return;
        }
        if (support != MTRUserInvokeTokenSupportYes) {
            MTR_LOG_ERROR("%@ user invoke for (%@, %@, %@) failed: the server does not accept user invoke tokens", self, endpointID, clusterID, commandID);
            fail(MTRErrorCodeInvalidState);
            return;
        }
        [self _sendUserInvokeWithEndpointID:endpointID
                                  clusterID:clusterID
                                  commandID:commandID
                              commandFields:commandFields
                             expectedValues:expectedValues
                      expectedValueInterval:expectedValueInterval
                         timedInvokeTimeout:timeout
                serverSideProcessingTimeout:serverSideProcessingTimeout
                            userInvokeToken:userInvokeToken
                               invokeTimeNs:invokeTimeNs
                                      queue:queue
                                 completion:completion];
    }];

    __weak MTRDeviceXPCHeldWork * weakWork = work;
    auto failIfHeld = ^(MTRErrorCode code) {
        VerifyOrReturn([self _removeHeldWork:weakWork]);
        fail(code);
        [self _drainHeldWork];
    };
    // Set before the work can be sent, so the cancel action set once it is sent replaces this one, not the reverse.
    [userInvokeToken setCancelAction:^{
        failIfHeld(MTRErrorCodeCancelled);
    }];

    BOOL held;
    BOOL registerWaiter = NO;
    {
        std::lock_guard sendOrder(_sendOrderLock);
        MTRUserInvokeTokenSupport support = controller.userInvokeTokenSupport;
        {
            std::lock_guard lock(_heldWorkLock);
            held = _heldWork.count > 0 || support == MTRUserInvokeTokenSupportUnknown;
            if (held) {
                [_heldWork addObject:work];
                registerWaiter = !_waitingForTokenSupport;
                _waitingForTokenSupport = YES;
            }
        }
        if (!held) {
            work.run(support);
            return;
        }
    }

    MTR_LOG("%@ holding user invoke for (%@, %@, %@) until the server says whether it accepts user invoke tokens", self, endpointID, clusterID, commandID);
    int64_t holdMs = kMTRUserInvokeTokenSupportWaitCapMs;
    if (userInvokeToken.timeoutMs != nil) {
        holdMs = MIN(holdMs, MTRClampedNumber(userInvokeToken.timeoutMs, @(1), @(UINT32_MAX)).longLongValue);
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, holdMs * (int64_t) NSEC_PER_MSEC), self.queue, ^{
        failIfHeld(MTRErrorCodeInvalidState);
    });
    if (registerWaiter) {
        [self _waitForTokenSupport];
    }

    // A cancel between setting the action and publishing the work found nothing to remove; take the work out now.
    if (userInvokeToken.cancelled) {
        failIfHeld(MTRErrorCodeCancelled);
    }
}

- (void)_sendUserInvokeWithEndpointID:(NSNumber *)endpointID
                            clusterID:(NSNumber *)clusterID
                            commandID:(NSNumber *)commandID
                        commandFields:(MTRDeviceDataValueDictionary)commandFields
                       expectedValues:(NSArray<NSDictionary<NSString *, id> *> * _Nullable)expectedValues
                expectedValueInterval:(NSNumber * _Nullable)expectedValueInterval
                   timedInvokeTimeout:(NSNumber * _Nullable)timeout
          serverSideProcessingTimeout:(NSNumber * _Nullable)serverSideProcessingTimeout
                      userInvokeToken:(MTRUserInvokeToken *)userInvokeToken
                         invokeTimeNs:(uint64_t)invokeTimeNs
                                queue:(dispatch_queue_t)queue
                           completion:(MTRDeviceResponseHandler)completion
{
    MTRDeviceController_XPC * controller = (MTRDeviceController_XPC *) [self deviceController];
    NSXPCConnection * xpcConnection = controller.xpcConnection;
    NSUUID * controllerID = [controller uniqueIdentifier];
    NSNumber * nodeID = [self nodeID];
    NSUUID * identifier = [NSUUID UUID];
    auto failLocally = ^(MTRErrorCode code) {
        [userInvokeToken invokeCompleted];
        dispatch_async(queue, ^{
            completion(nil, [NSError errorWithDomain:MTRErrorDomain code:code userInfo:nil]);
        });
    };

    // A token cancelled while the invoke was being taken out of the hold is never sent.
    if (userInvokeToken.cancelled) {
        failLocally(MTRErrorCodeCancelled);
        return;
    }

    // Support is reset when the connection is set up anew, so read it again with the connection the invoke goes on.
    if (xpcConnection == nil || controller.userInvokeTokenSupport != MTRUserInvokeTokenSupportYes) {
        MTR_LOG_ERROR("%@ user invoke for (%@, %@, %@) failed: no connection to a server that accepts user invoke tokens", self, endpointID, clusterID, commandID);
        failLocally(MTRErrorCodeInvalidState);
        return;
    }

    // The time spent held on this side counts against the token's timeout; if none is left, the invoke is not sent.
    // A remainder under 1 ms goes to the server as its 1 ms minimum.
    NSNumber * queueTimeout = nil;
    if (userInvokeToken.timeoutMs != nil) {
        double heldMs = (double) (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - invokeTimeNs) / NSEC_PER_MSEC;
        double remainingMs = MTRClampedNumber(userInvokeToken.timeoutMs, @(1), @(UINT32_MAX)).doubleValue - heldMs;
        if (remainingMs <= 0) {
            MTR_LOG_ERROR("%@ user invoke for (%@, %@, %@) timed out: its token's timeout passed while it was held", self, endpointID, clusterID, commandID);
            failLocally(MTRErrorCodeTimeout);
            return;
        }
        queueTimeout = MTRClampedNumber(@(remainingMs), @(1), @(UINT32_MAX));
    }

    MTRDeviceResponseHandler replyHandler = [self _invokeReplyHandlerWithEndpointID:endpointID
                                                                          clusterID:clusterID
                                                                          commandID:commandID
                                                                              queue:queue
                                                                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                                                             [userInvokeToken invokeCompleted];
                                                                             completion(values, error);
                                                                         }];
    auto failSend = ^{
        [userInvokeToken invokeCompleted];
        dispatch_async(queue, ^{
            completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
        });
    };

    @try {
        [[xpcConnection remoteObjectProxyWithErrorHandler:^(NSError * _Nonnull error) {
            MTR_LOG_ERROR("User invoke error: %@", error);
            failSend();
        }] deviceController:controllerID
                                 nodeID:nodeID
            invokeCommandWithEndpointID:endpointID
                              clusterID:clusterID
                              commandID:commandID
                          commandFields:commandFields
                         expectedValues:expectedValues
                  expectedValueInterval:expectedValueInterval
                     timedInvokeTimeout:timeout
            serverSideProcessingTimeout:serverSideProcessingTimeout
                   userInvokeIdentifier:identifier
                           queueTimeout:queueTimeout
                             completion:replyHandler];
    } @catch (NSException * exception) {
        MTR_LOG_ERROR("Exception sending XPC message: %@", exception);
        failSend();
        return;
    }

    // Set only after the invoke is sent, so the cancel follows it on the same connection.
    __weak NSXPCConnection * weakConnection = xpcConnection;
    [userInvokeToken setCancelAction:^{
        NSXPCConnection * connection = weakConnection;
        VerifyOrReturn(connection);
        @try {
            [[connection remoteObjectProxy] deviceController:controllerID nodeID:nodeID cancelUserInvokeWithIdentifier:identifier];
        } @catch (NSException * exception) {
            MTR_LOG_ERROR("Exception sending XPC message: %@", exception);
        }
    }];
}

- (void)invokeCommands:(NSArray<NSArray<MTRCommandWithRequiredResponse *> *> *)commands
                 queue:(dispatch_queue_t)queue
            completion:(MTRDeviceResponseHandler)completion
{
    // Snapshotted now, as MTRDevice_Concrete does, so a batch held behind a user invoke sends what the caller passed.
    NSMutableArray<NSArray<MTRCommandWithRequiredResponse *> *> * commandsSnapshot = [[NSMutableArray alloc] initWithCapacity:commands.count];
    for (NSArray<MTRCommandWithRequiredResponse *> * commandGroup in commands) {
        NSMutableArray<MTRCommandWithRequiredResponse *> * commandGroupSnapshot = [[NSMutableArray alloc] initWithCapacity:commandGroup.count];
        for (MTRCommandWithRequiredResponse * command in commandGroup) {
            [commandGroupSnapshot addObject:[[MTRCommandWithRequiredResponse alloc] initWithPath:command.path
                                                                                   commandFields:[command.commandFields copy]
                                                                                requiredResponse:command.requiredResponse]];
        }
        [commandsSnapshot addObject:commandGroupSnapshot];
    }
    mtr_weakify(self);
    [self _sendOrHold:^{
        mtr_strongify(self);
        VerifyOrReturn(self);
        [self _sendInvokeCommands:commandsSnapshot queue:queue completion:completion];
    }];
}

- (void)_sendInvokeCommands:(NSArray<NSArray<MTRCommandWithRequiredResponse *> *> *)commands
                      queue:(dispatch_queue_t)queue
                 completion:(MTRDeviceResponseHandler)completion
{
    NSXPCConnection * xpcConnection = [(MTRDeviceController_XPC *) [self deviceController] xpcConnection];

    @try {
        [[xpcConnection remoteObjectProxyWithErrorHandler:^(NSError * _Nonnull error) {
            MTR_LOG_ERROR("%@ Error in %@: %@", self, NSStringFromSelector(_cmd), error);
            dispatch_async(queue, ^{
                completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
            });
        }] deviceController:[[self deviceController] uniqueIdentifier]
                     nodeID:[self nodeID]
             invokeCommands:commands
                 completion:^(NSArray<MTRDeviceResponseValueDictionary> * _Nullable responses, NSError * _Nullable error) {
                     dispatch_async(queue, ^{
                         if (responses == nil && error == nil) {
                             MTR_LOG_ERROR("%@ got invoke responses for %@ without values or error", self, commands);
                             completion(nil, [MTRError errorForCHIPErrorCode:CHIP_ERROR_INVALID_ARGUMENT]);
                             return;
                         }

                         if (error != nil && !MTR_SAFE_CAST(error, NSError)) {
                             MTR_LOG_ERROR("%@ got invoke responses for %@ that has invalid error object: %@", self, commands, error);
                             completion(nil, [MTRError errorForCHIPErrorCode:CHIP_ERROR_INVALID_ARGUMENT]);
                             return;
                         }

                         if (responses != nil && !MTRInvokeResponsesAreWellFormed(responses)) {
                             MTR_LOG_ERROR("%@ got invoke responses for %@ that has invalid data: %@", self, commands, responses);
                             completion(nil, [MTRError errorForCHIPErrorCode:CHIP_ERROR_INVALID_ARGUMENT]);
                             return;
                         }

                         if (responses != nil && error != nil) {
                             MTR_LOG_ERROR("%@ got invoke responses for %@ with both responses and error: %@, %@", self, commands, responses, error);
                             // Just propagate through the error.
                             completion(nil, error);
                             return;
                         }

                         if (error != nil) {
                             MTR_LOG_ERROR("%@ got error trying to invokeCommands: %@", self, error);
                         }

                         completion(responses, error);
                     });
                 }];
    } @catch (NSException * exception) {
        MTR_LOG_ERROR("%@ Exception sending XPC message for %@: %@", self, NSStringFromSelector(_cmd), exception);
        dispatch_async(queue, ^{
            completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
        });
    }
}

- (void)downloadLogOfType:(MTRDiagnosticLogType)type
                  timeout:(NSTimeInterval)timeout
                    queue:(dispatch_queue_t)queue
               completion:(void (^)(NSURL * _Nullable url, NSError * _Nullable error))completion
{
    NSXPCConnection * xpcConnection = [(MTRDeviceController_XPC *) [self deviceController] xpcConnection];

    @try {
        [[xpcConnection remoteObjectProxyWithErrorHandler:^(NSError * _Nonnull error) {
            MTR_LOG_ERROR("%@ Error in %@: %@", self, NSStringFromSelector(_cmd), error);
            dispatch_async(queue, ^{
                completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
            });
        }] deviceController:[[self deviceController] uniqueIdentifier]
                       nodeID:[self nodeID]
            downloadLogOfType:type
                      timeout:timeout
                   completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
                       dispatch_async(queue, ^{
                           if (url == nil && error == nil) {
                               MTR_LOG_ERROR("%@ got log download response without URL or error", self);
                               completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
                               return;
                           }

                           if (url != nil && !url.isFileURL) {
                               MTR_LOG_ERROR("%@ got log download response with non-file URL (scheme %@)", self, url.scheme);
                               completion(nil, error ?: [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
                               return;
                           }

                           completion(url, error);
                           if (url.isFileURL) {
                               [[NSFileManager defaultManager] removeItemAtPath:url.path error:nil];
                           }
                       });
                   }];
    } @catch (NSException * exception) {
        MTR_LOG_ERROR("%@ Exception sending XPC messsage for %@: %@", self, NSStringFromSelector(_cmd), exception);
        dispatch_async(queue, ^{
            completion(nil, [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil]);
        });
    }
}

// Not Supported via XPC
//- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID openCommissioningWindowWithSetupPasscode:(NSNumber *)setupPasscode discriminator:(NSNumber *)discriminator duration:(NSNumber *)duration completion:(MTRDeviceOpenCommissioningWindowHandler)completion;
//- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID openCommissioningWindowWithDiscriminator:(NSNumber *)discriminator duration:(NSNumber *)duration completion:(MTRDeviceOpenCommissioningWindowHandler)completion;

// Not Supported via XPC
// - (oneway void)downloadLogOfType:(MTRDiagnosticLogType)type nodeID:(NSNumber *)nodeID timeout:(NSTimeInterval)timeout completion:(void (^)(NSURL * _Nullable url, NSError * _Nullable error))completion;

@end
