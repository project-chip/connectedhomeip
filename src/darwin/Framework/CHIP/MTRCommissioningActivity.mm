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

#import "MTRCommissioningActivity.h"

#import "MTRCommissioningParameters_Internal.h"
#import "MTRLogging_Internal.h"

#import <os/lock.h>

static os_unfair_lock sTestObserverLock = OS_UNFAIR_LOCK_INIT;
static id<MTRCommissioningActivityObserver> sTestObserver;

void MTRSetCommissioningActivityObserverForTesting(id<MTRCommissioningActivityObserver> _Nullable observer)
{
    os_unfair_lock_lock(&sTestObserverLock);
    sTestObserver = observer;
    os_unfair_lock_unlock(&sTestObserverLock);
}

static id<MTRCommissioningActivityObserver> _Nullable CurrentObserver(void)
{
    os_unfair_lock_lock(&sTestObserverLock);
    id<MTRCommissioningActivityObserver> observer = sTestObserver;
    os_unfair_lock_unlock(&sTestObserverLock);
    return observer ?: MTRCommissioningActivityPlatformObserver();
}

static MTRCommissioningActivityNetworkHint NetworkHintForParameters(MTRCommissioningParameters * _Nullable parameters)
{
    if (parameters.threadOperationalDataset != nil || (parameters.forceThreadScan && !parameters.preventNetworkScans)) {
        return MTRCommissioningActivityNetworkHintThread;
    }
    return MTRCommissioningActivityNetworkHintUnknown;
}

static const char * OutcomeName(MTRCommissioningActivityOutcome outcome)
{
    switch (outcome) {
    case MTRCommissioningActivityOutcomeCompleted:
        return "completed";
    case MTRCommissioningActivityOutcomeFailed:
        return "failed";
    case MTRCommissioningActivityOutcomeCancelled:
        return "cancelled";
    }
    return "unknown";
}

static void ReportEnd(NSUUID * sessionID, MTRCommissioningActivityOutcome outcome)
{
    MTR_LOG("Commissioning activity %@ ended: %s", sessionID, OutcomeName(outcome));
    [CurrentObserver() commissioningActivityEnded:sessionID timestamp:[NSDate date] outcome:outcome];
}

@implementation MTRCommissioningActivityTracker {
    NSMutableDictionary<NSNumber *, NSUUID *> * _sessions;
    NSNumber * _Nullable _pendingNodeID;
    BOOL _pendingEnded;
}

- (instancetype)init
{
    if (!(self = [super init])) {
        return nil;
    }
    _sessions = [NSMutableDictionary dictionary];
    return self;
}

- (void)willEstablishPASEForNodeID:(uint64_t)nodeID
{
    _pendingNodeID = @(nodeID);
    _pendingEnded = NO;
}

- (void)didEstablishPASEForNodeID:(uint64_t)nodeID succeeded:(BOOL)succeeded parameters:(MTRCommissioningParameters * _Nullable)parameters
{
    BOOL shouldBegin = succeeded && !_pendingEnded;
    _pendingNodeID = nil;
    if (!shouldBegin) {
        return;
    }

    [self endForNodeID:nodeID outcome:MTRCommissioningActivityOutcomeCancelled];

    NSUUID * sessionID = [NSUUID UUID];
    _sessions[@(nodeID)] = sessionID;
    MTRCommissioningActivityNetworkHint networkHint = NetworkHintForParameters(parameters);
    MTR_LOG("Commissioning activity %@ began, network hint %u", sessionID, static_cast<unsigned>(networkHint));
    [CurrentObserver() commissioningActivityBegan:sessionID timestamp:[NSDate date] networkHint:networkHint];
}

- (void)endForNodeID:(uint64_t)nodeID outcome:(MTRCommissioningActivityOutcome)outcome
{
    // An end reported during an EstablishPASEConnection call is for the node that call is for.
    if (_pendingNodeID != nil) {
        nodeID = _pendingNodeID.unsignedLongLongValue;
        _pendingEnded = YES;
    }

    NSUUID * sessionID = _sessions[@(nodeID)];
    if (sessionID == nil) {
        return;
    }
    [_sessions removeObjectForKey:@(nodeID)];
    ReportEnd(sessionID, outcome);
}

- (void)endAllWithOutcome:(MTRCommissioningActivityOutcome)outcome
{
    NSArray<NSUUID *> * sessionIDs = _sessions.allValues;
    [_sessions removeAllObjects];
    for (NSUUID * sessionID in sessionIDs) {
        ReportEnd(sessionID, outcome);
    }
}

@end
