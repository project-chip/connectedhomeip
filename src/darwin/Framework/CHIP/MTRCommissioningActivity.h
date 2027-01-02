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

#import <Foundation/Foundation.h>
#import <Matter/MTRCommissioningParameters.h>
#import <Matter/MTRDefines.h>

#import "MTRDefines_Internal.h"

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(uint8_t, MTRCommissioningActivityNetworkHint) {
    MTRCommissioningActivityNetworkHintUnknown = 0,
    MTRCommissioningActivityNetworkHintThread = 1,
};

typedef NS_ENUM(uint8_t, MTRCommissioningActivityOutcome) {
    MTRCommissioningActivityOutcomeCompleted = 0,
    MTRCommissioningActivityOutcomeFailed = 1,
    MTRCommissioningActivityOutcomeCancelled = 2,
};

/**
 * Lets platform integrations learn when a commissioning attempt starts using
 * the radio and when it stops, without learning anything about the device or
 * the client doing the commissioning.
 *
 * Every began call is followed by exactly one ended call with the same
 * sessionID.  sessionID is random for each attempt.  Both methods are called on
 * the Matter queue and must not block.
 */
@protocol MTRCommissioningActivityObserver <NSObject>
- (void)commissioningActivityBegan:(NSUUID *)sessionID timestamp:(NSDate *)timestamp networkHint:(MTRCommissioningActivityNetworkHint)networkHint;
- (void)commissioningActivityEnded:(NSUUID *)sessionID timestamp:(NSDate *)timestamp outcome:(MTRCommissioningActivityOutcome)outcome;
@end

/**
 * Tracks the commissioning attempts of one controller, one per commissioning
 * node ID, and reports them to the process's observer.  All methods must be
 * called on the Matter queue.
 */
MTR_DIRECT_MEMBERS
@interface MTRCommissioningActivityTracker : NSObject

/**
 * Call before the EstablishPASEConnection calls of one start request, and
 * didEstablishPASEForNodeID after them.  An end reported in between applies to
 * nodeID and suppresses the begin.
 */
- (void)willEstablishPASEForNodeID:(uint64_t)nodeID;

/**
 * Begins a session for nodeID if succeeded is YES, ending any live session for
 * nodeID as cancelled first.  parameters are the start parameters, if the start
 * request had any.
 */
- (void)didEstablishPASEForNodeID:(uint64_t)nodeID succeeded:(BOOL)succeeded parameters:(MTRCommissioningParameters * _Nullable)parameters;

- (void)endForNodeID:(uint64_t)nodeID outcome:(MTRCommissioningActivityOutcome)outcome;

- (void)endAllWithOutcome:(MTRCommissioningActivityOutcome)outcome;

@end

/**
 * The observer the platform provides, or nil.  Implemented in
 * MTRCommissioningActivityPlatform.mm so a platform build can replace it.
 */
id<MTRCommissioningActivityObserver> _Nullable MTRCommissioningActivityPlatformObserver(void);

/**
 * Replaces the platform observer for every controller in the process, until
 * called again with nil.
 */
MTR_EXTERN MTR_TESTABLE void MTRSetCommissioningActivityObserverForTesting(id<MTRCommissioningActivityObserver> _Nullable observer);

NS_ASSUME_NONNULL_END
