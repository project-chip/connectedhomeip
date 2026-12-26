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

#import <Foundation/Foundation.h>
#import <Matter/Matter.h>

#import "MTRDefines_Internal.h"
#import "MTRDeviceClusterData.h"
#import "MTRDevice_Internal.h"

NS_ASSUME_NONNULL_BEGIN

#pragma mark - Declarations for internal methods

@class MTRCASESessionResumptionInfo;

// MTRDeviceControllerDataStore.h includes C++ header, and so we need to declare the methods separately
@protocol MTRDeviceControllerDataStoreAttributeStoreMethods
- (nullable MTRCASESessionResumptionInfo *)findResumptionInfoByNodeID:(NSNumber *)nodeID;
- (nullable NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> *)getStoredClusterDataForNodeID:(NSNumber *)nodeID;
- (void)storeClusterData:(NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> *)clusterData forNodeID:(NSNumber *)nodeID;
- (void)clearStoredClusterDataForNodeID:(NSNumber *)nodeID;
- (void)clearAllStoredClusterData;
- (void)unitTestPruneEmptyStoredClusterDataBranches;
- (void)unitTestRereadNodeIndex;
- (NSString *)_endpointIndexKeyForNodeID:(NSNumber *)nodeID;
- (NSString *)_clusterIndexKeyForNodeID:(NSNumber *)nodeID endpointID:(NSNumber *)endpointID;
- (NSString *)_clusterDataKeyForNodeID:(NSNumber *)nodeID endpointID:(NSNumber *)endpointID clusterID:(NSNumber *)clusterID;
- (nullable NSArray<NSNumber *> *)_fetchEndpointIndexForNodeID:(NSNumber *)nodeID;
- (nullable NSArray<NSNumber *> *)_fetchClusterIndexForNodeID:(NSNumber *)nodeID endpointID:(NSNumber *)endpointID;
- (nullable MTRDeviceClusterData *)_fetchClusterDataForNodeID:(NSNumber *)nodeID endpointID:(NSNumber *)endpointID clusterID:(NSNumber *)clusterID;
- (nullable NSDictionary<NSString *, id> *)getStoredDeviceDataForNodeID:(NSNumber *)nodeID;
- (void)storeDeviceData:(NSDictionary<NSString *, id> *)data forNodeID:(NSNumber *)nodeID;
- (void)clearDeviceDataForNodeID:(NSNumber *)nodeID;

@property (readonly, nonatomic) NSArray<NSNumber *> * nodesWithStoredData;
@end

// Declare internal methods for testing
@interface MTRDeviceController (Test)
+ (void)forceLocalhostAdvertisingOnly;
- (void)removeDevice:(MTRDevice *)device;
- (void)syncRunOnWorkQueue:(void (^)(void))block error:(NSError * __autoreleasing *)error;
- (void)asyncDispatchToMatterQueue:(dispatch_block_t)block errorHandler:(nullable MTRDeviceErrorHandler)errorHandler;
- (nullable MTRDevice *)_existingDeviceForNodeID:(NSNumber *)nodeID;
@property (nonatomic, readonly, nullable) id<MTRDeviceControllerDataStoreAttributeStoreMethods> controllerDataStore;
@property (nonatomic, readonly) MTRAsyncWorkQueue<MTRDeviceController *> * concurrentSubscriptionPool;
@property (nonatomic, readonly) MTRAsyncWorkQueue<MTRDeviceController *> * concurrentWiFiSubscriptionPool;
@property (nonatomic, readonly, nullable) NSNumber * compressedFabricID;
- (void)addRunAssertion;
- (void)removeRunAssertion;
@end

MTR_TESTABLE_DIRECT_MEMBERS
@interface MTRDeviceControllerFactory (Test)
+ (uint16_t)publisherSelectedMaxIntervalForMinInterval:(uint16_t)requestedMinInterval
                                    maxIntervalCeiling:(uint16_t)requestedMaxInterval;
@end

#ifdef DEBUG
@interface MTRDeviceControllerFactory (TestDebug)
// Delivers a result to the operational browser as if mDNSResponder had reported it.  Call off the
// Matter queue, while a controller is running.  flags are DNSServiceFlags.
- (void)unitTestInjectOperationalBrowseResultWithFlags:(uint32_t)flags interfaceIndex:(uint32_t)interfaceIndex instanceName:(NSString *)instanceName domain:(NSString *)domain;
// How many times the operational browser has reported an instance for nodeID.  Call off the Matter queue.
- (NSUInteger)unitTestOperationalInstanceAddedCountForNodeID:(NSNumber *)nodeID;
// Like the single-result call, but delivers every result in one Matter-queue turn, so no real browse
// result can land in the middle. Each result has "flags", "interface", "instance" and "domain".
- (void)unitTestInjectOperationalBrowseResults:(NSArray<NSDictionary<NSString *, id> *> *)results;
@end
#endif

@interface MTRDevice (Test)
- (BOOL)_attributeReadNeedsReadThroughForPath:(MTRAttributePath *)attributePath params:(MTRReadParams * _Nullable)params;
- (NSMutableArray<NSNumber *> *)arrayOfNumbersFromAttributeValue:(MTRDeviceDataValueDictionary)dataDictionary;
- (void)setStorageBehaviorConfiguration:(MTRDeviceStorageBehaviorConfiguration *)storageBehaviorConfiguration;
- (void)_deviceMayBeReachable;
// Must be called on the Matter queue.
- (void)_handleResubscriptionNeededWithDelay:(NSNumber *)resubscriptionDelayMs;
// Must be called on the Matter queue.
- (void)nodeMayBeAdvertisingOperational;
- (void)_handleReportBegin;
- (void)_handleAttributeReport:(NSArray<NSDictionary<NSString *, id> *> *)attributeReport fromSubscription:(BOOL)isFromSubscription;
- (void)_handleReportEnd;
- (void)setExpectedValues:(NSArray<NSDictionary<NSString *, id> *> *)values
    expectedValueInterval:(NSNumber *)expectedValueInterval
          expectedValueID:(uint64_t *)expectedValueID;
- (void)removeExpectedValuesForAttributePaths:(NSArray<MTRAttributePath *> *)attributePaths expectedValueID:(uint64_t)expectedValueID;
// Link-layer classification used to decide subscription-pool throttling. Declared here so tests can
// exercise the real classification path (rather than the DEBUG-only unitTestPretendThreadEnabled
// short-circuit) against a cold cluster-data cache.
- (BOOL)deviceUsesThread;
// Load persisted per-device metadata (the same dictionary the data store hands back at device init).
- (void)setPersistedDeviceData:(NSDictionary<NSString *, id> *)data;
- (void)_handleSubscriptionReset:(NSNumber * _Nullable)retryDelay;

@property (nonatomic) BOOL reattemptingSubscription;

@property (nonatomic, readonly, nullable) NSNumber * highestObservedEventNumber;
@property (nonatomic, readonly) MTRAsyncWorkQueue<MTRDevice *> * asyncWorkQueue;
@end

#pragma mark - Declarations for items compiled only for DEBUG configuration

#ifdef DEBUG
@interface MTRDeviceController (TestDebug)
- (NSDictionary<NSNumber *, NSNumber *> *)unitTestGetDeviceAttributeCounts;
- (NSUInteger)unitTestDelegateCount;
- (void)unitTestSetConnectivityMonitorWaitSeconds:(NSTimeInterval)seconds;
// Syncs onto the Matter queue: call off that queue, while the controller is running.
- (NSUInteger)unitTestSessionRequestsWaitingOnConnectivityMonitorCount;
- (void)unitTestReportCommissioningFailureForNodeID:(NSNumber *)nodeID
                         networkCommissioningStatus:(nullable NSNumber *)networkCommissioningStatus
                           connectNetworkErrorValue:(nullable NSNumber *)connectNetworkErrorValue
                                          debugText:(nullable NSString *)debugText;
@end

@interface MTRBaseDevice (TestDebug)
// Test function for whitebox testing
+ (id)CHIPEncodeAndDecodeNSObject:(id)object;

+ (void)unitTestResetInvokeRequestMessageCount;
+ (NSUInteger)unitTestInvokeRequestMessageCount;

// Forces the MaxPathsPerInvoke reported for batched invokes; 0 restores reading it from the session.
+ (void)unitTestSetMaxPathsPerInvokeOverride:(uint16_t)maxPathsPerInvoke;
@end

@interface MTRDevice (TestDebug)
- (void)_handleResubscriptionNeededWithDelayOnDeviceQueue:(NSNumber *)resubscriptionDelayMs;
- (void)unitTestInjectEventReport:(NSArray<NSDictionary<NSString *, id> *> *)eventReport;
- (void)unitTestInjectAttributeReport:(NSArray<NSDictionary<NSString *, id> *> *)attributeReport fromSubscription:(BOOL)isFromSubscription;
- (void)unitTestNoteTimeSynchronizationRepairScheduledAt:(NSDate *)date;
- (BOOL)unitTestShouldDetectTimeSynchronizationLoss;
- (NSUInteger)unitTestInterestedPathsChangedCount;
- (NSUInteger)unitTestAttributesReportedSinceLastCheck;
- (NSUInteger)unitTestEventsReportedSinceLastCheck;
- (void)unitTestClearClusterData;
- (MTRInternalDeviceState)_getInternalState;
- (void)unitTestSetReportToPersistenceDelayTime:(NSTimeInterval)reportToPersistenceDelayTime
                reportToPersistenceDelayTimeMax:(NSTimeInterval)reportToPersistenceDelayTimeMax
                      recentReportTimesMaxCount:(NSUInteger)recentReportTimesMaxCount
            timeBetweenReportsTooShortThreshold:(NSTimeInterval)timeBetweenReportsTooShortThreshold
         timeBetweenReportsTooShortMinThreshold:(NSTimeInterval)timeBetweenReportsTooShortMinThreshold
          reportToPersistenceDelayMaxMultiplier:(double)reportToPersistenceDelayMaxMultiplier
    deviceReportingExcessivelyIntervalThreshold:(NSTimeInterval)deviceReportingExcessivelyIntervalThreshold;
- (void)unitTestSetMostRecentReportTimes:(NSMutableArray<NSDate *> *)mostRecentReportTimes;
- (NSUInteger)unitTestNonnullDelegateCount;
- (void)unitTestResetSubscription;
// Must be called on the Matter queue, with a subscription set up.
- (void)unitTestEndSubscriptionAsReadClientGivingUp;
- (MTRDeviceClusterData *)unitTestGetClusterDataForPath:(MTRClusterPath *)path;
- (NSSet<MTRClusterPath *> *)unitTestGetPersistedClusters;
- (BOOL)unitTestClusterHasBeenPersisted:(MTRClusterPath *)path;
// The last-known root-endpoint NetworkCommissioning FeatureMap that gets persisted for the cold-cache
// link-layer-classification fallback (see -_deviceUsesThread). Root-endpoint only, matching the live read.
- (NSNumber * _Nullable)unitTestGetLastKnownNetworkFeatures;
- (NSUInteger)unitTestAttributeCount;
- (void)unitTestSyncRunOnDeviceQueue:(dispatch_block_t)block;
@end
#endif

NS_ASSUME_NONNULL_END
