//
//  MTRDeviceTests.m
//  MTRDeviceTests
/*
 *
 *    Copyright (c) 2022-2023 Project CHIP Authors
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

// module headers
#import <Matter/MTRBaseClusters.h>
#import <Matter/MTRBaseDevice.h>
#import <Matter/MTRClusterStateCacheContainer.h>
#import <Matter/Matter.h>

#import <stdatomic.h>

#import "MTRCommandPayloadExtensions_Internal.h"
#import "MTRDeviceClusterData.h"
#import "MTRDeviceControllerLocalTestStorage.h"
#import "MTRDeviceDataValidation.h"
#import "MTRDeviceStorageBehaviorConfiguration.h"
#import "MTRDeviceTestDelegate.h"
#import "MTRDevice_Internal.h"
#import "MTRErrorTestUtils.h"
#import "MTRSecureCodingTestHelpers.h"
#import "MTRTestCase+ServerAppRunner.h"
#import "MTRTestCase.h"
#import "MTRTestControllerDelegate.h"
#import "MTRTestDeclarations.h"
#import "MTRTestKeys.h"
#import "MTRTestResponseValues.h"
#import "MTRTestStorage.h"
#import "MTRUserInvokeToken_Internal.h"

#import <math.h> // For INFINITY
#import <os/lock.h>

static const uint16_t kPairingTimeoutInSeconds = 30;
static const uint16_t kTimeoutInSeconds = 3;
static const uint64_t kDeviceId1 = 0x12344321;
static const uint64_t kDeviceId2 = 0x12344322;
static NSString * kOnboardingPayload1 = @"MT:-24J0AFN00KA0648G00";
static NSString * kOnboardingPayload2 = @"MT:-24J0AFN00L10648G00";
static const uint16_t kLocalPort = 5541;
static const uint16_t kTestVendorId = 0xFFF1u;

// This test suite reuses a device object to speed up the test process for CI.
// The following global variable holds the reference to the device object.
static MTRBaseDevice * mConnectedDevice;

// Singleton controller we use.
static MTRDeviceController * sController = nil;

// Keys we can use to restart the controller.
static MTRTestKeys * sTestKeys = nil;

static NSDate * MatterEpoch(void)
{
    __auto_type * utcTz = [NSTimeZone timeZoneForSecondsFromGMT:0];
    __auto_type * dateComponents = [[NSDateComponents alloc] init];
    dateComponents.timeZone = utcTz;
    dateComponents.year = 2000;
    dateComponents.month = 1;
    dateComponents.day = 1;
    NSCalendar * gregorianCalendar = [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
    return [gregorianCalendar dateFromComponents:dateComponents];
}

static void WaitForCommissionee(XCTestExpectation * expectation)
{
    MTRDeviceController * controller = sController;
    XCTAssertNotNil(controller);

    // For now keep the async dispatch, but could we just
    // synchronously fulfill the expectation here?
    dispatch_async(dispatch_get_main_queue(), ^{
        [expectation fulfill];
        mConnectedDevice = [MTRBaseDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    });
}

static MTRBaseDevice * GetConnectedDevice(void)
{
    XCTAssertNotNil(mConnectedDevice);
    return mConnectedDevice;
}

@interface MTRDeviceController (DeviceTests)
- (void)asyncDispatchToMatterQueue:(dispatch_block_t)block errorHandler:(nullable MTRDeviceErrorHandler)errorHandler;
@end

@interface MTRDevice (ExpectedValueTests)
// The value a read returns right now: the expected value if one is in effect, else the cached value.
- (nullable NSDictionary<NSString *, id> *)_attributeValueDictionaryForAttributePath:(MTRAttributePath *)attributePath;
@end

// A token whose cancelledBeforeUse always reads NO, as if a -cancel came after an invoke checked it.  Once cancelled,
// it stands for a cancel that lands between that check and the token being tied to the invoke's work item.
@interface MTRUserInvokeTokenCancelledAfterCheck : MTRUserInvokeToken
@end

@implementation MTRUserInvokeTokenCancelledAfterCheck
- (BOOL)cancelledBeforeUse
{
    return NO;
}
@end

// A token cancelled by its caller between being tied to its invoke's work item and that item being enqueued.
@interface MTRUserInvokeTokenCancelledAfterAttach : MTRUserInvokeToken
@property (nonatomic) BOOL cancelResult;
@end

@implementation MTRUserInvokeTokenCancelledAfterAttach
- (MTRUserInvokeTokenUse)attachToWorkItem:(MTRAsyncWorkItem *)workItem queue:(MTRAsyncWorkQueue *)queue
{
    MTRUserInvokeTokenUse use = [super attachToWorkItem:workItem queue:queue];
    self.cancelResult = [self cancel];
    return use;
}
@end

// Enqueues a work item that holds the device's work queue for `seconds`, so that work enqueued after it stays
// queued until then.  The returned array gets one entry, the time the hold ended, just before the queue moves on.
static NSMutableArray<NSDate *> * HoldDeviceWorkQueue(MTRDevice * device, NSTimeInterval seconds)
{
    NSMutableArray<NSDate *> * releaseTimes = [NSMutableArray array];
    MTRAsyncWorkItem * holdItem = [[MTRAsyncWorkItem alloc] initWithQueue:dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0)];
    [holdItem setReadyHandler:^(id context, NSInteger retryCount, MTRAsyncWorkCompletionBlock workCompletion) {
        [NSThread sleepForTimeInterval:seconds];
        @synchronized(releaseTimes) {
            [releaseTimes addObject:[NSDate now]];
        }
        workCompletion(MTRAsyncWorkComplete);
    }];
    [device.asyncWorkQueue enqueueWorkItem:holdItem description:@"Blocking work item"];
    return releaseTimes;
}

@interface MTRDeviceTests : MTRTestCase

@end

@implementation MTRDeviceTests

static BOOL slocalTestStorageEnabledBeforeUnitTest;

+ (void)setUp
{
    [super setUp];

    BOOL started = [self startAppWithName:@"all-clusters"
                                arguments:@[]
                                  payload:kOnboardingPayload1];
    XCTAssertTrue(started);

    XCTestExpectation * pairingExpectation = [[XCTestExpectation alloc] initWithDescription:@"Pairing Complete"];

    slocalTestStorageEnabledBeforeUnitTest = MTRDeviceControllerLocalTestStorage.localTestStorageEnabled;
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = YES;

    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * storage = [[MTRTestStorage alloc] init];
    __auto_type * factoryParams = [[MTRDeviceControllerFactoryParams alloc] initWithStorage:storage];
    factoryParams.port = @(kLocalPort);

    BOOL ok = [factory startControllerFactory:factoryParams error:nil];
    XCTAssertTrue(ok);

    __auto_type * testKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(testKeys);

    sTestKeys = testKeys;

    // Needs to match what startControllerOnExistingFabric calls elsewhere in
    // this file do.
    __auto_type * params = [[MTRDeviceControllerStartupParams alloc] initWithIPK:testKeys.ipk fabricID:@(1) nocSigner:testKeys];
    params.vendorID = @(kTestVendorId);

    MTRDeviceController * controller = [factory createControllerOnNewFabric:params error:nil];
    XCTAssertNotNil(controller);

    sController = controller;
    [self controllerWithSuiteScopeCreatedBySubclass];

    MTRTestControllerDelegate * deviceControllerDelegate =
        [[MTRTestControllerDelegate alloc] initWithExpectation:pairingExpectation newNodeID:@(kDeviceId1)];
    deviceControllerDelegate.countryCode = @("au");
    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.device_controller_delegate", DISPATCH_QUEUE_SERIAL);

    [controller setDeviceControllerDelegate:deviceControllerDelegate queue:callbackQueue];

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload1 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertNil(error);

    XCTAssertTrue([controller setupCommissioningSessionWithPayload:payload newNodeID:@(kDeviceId1) error:&error]);
    XCTAssertNil(error);
    XCTAssertEqual([XCTWaiter waitForExpectations:@[ pairingExpectation ] timeout:kPairingTimeoutInSeconds], XCTWaiterResultCompleted);

    XCTestExpectation * expectation = [[XCTestExpectation alloc] initWithDescription:@"Wait for the commissioned device to be retrieved"];
    WaitForCommissionee(expectation);
    XCTAssertEqual([XCTWaiter waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds], XCTWaiterResultCompleted);
}

+ (void)tearDown
{
    // Restore testing setting to previous state, and remove all persisted attributes
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = slocalTestStorageEnabledBeforeUnitTest;
    [sController.controllerDataStore clearAllStoredClusterData];
    NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    MTRDeviceController * controller = sController;
    XCTAssertNotNil(controller);
    [controller shutdown];
    XCTAssertFalse([controller isRunning]);

    [[MTRDeviceControllerFactory sharedInstance] stopControllerFactory];

    [super tearDown];
}

- (void)setUp
{
    [super setUp];
    [self setContinueAfterFailure:NO];

    // Ensure the test starts with clean slate in terms of stored data.
    if (sController != nil) {
        [sController.controllerDataStore clearAllStoredClusterData];
        NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
        XCTAssertEqual(storedClusterDataAfterClear.count, 0);

        [sController.controllerDataStore clearDeviceDataForNodeID:@(kDeviceId1)];
        XCTAssertNil([sController.controllerDataStore getStoredDeviceDataForNodeID:@(kDeviceId1)]);
    }
}

- (void)tearDown
{
#ifdef DEBUG
    // continueAfterFailure is NO, so a failed assertion skips whatever a test does after it; leaving this
    // set would silently pin every later test to that value.
    [MTRBaseDevice unitTestSetMaxPathsPerInvokeOverride:0];
#endif

    // Make sure our MTRDevice instances, which are stateful, do not keep that
    // state between different tests.
    if (sController != nil) {
        __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
        [sController removeDevice:device];
    }

    // Try to make sure we don't have any outstanding subscriptions from
    // previous tests, by sending a subscribe request that will get rid of
    // existing subscriptions and then fail out due to requesting a subscribe to
    // a nonexistent cluster.
    if (mConnectedDevice != nil) {
        dispatch_queue_t queue = dispatch_get_main_queue();

        MTRSubscribeParams * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(0) maxInterval:@(10)];
        params.resubscribeAutomatically = NO;
        params.replaceExistingSubscriptions = YES;

        XCTestExpectation * errorExpectation = [self expectationWithDescription:@"Canceled all subscriptions"];

        // There should be no Basic Information cluster on random endpoints.
        [mConnectedDevice subscribeToAttributesWithEndpointID:@10000
            clusterID:@(MTRClusterIDTypeBasicInformationID)
            attributeID:@(0)
            params:params
            queue:queue
            reportHandler:^(id _Nullable values, NSError * _Nullable error) {
                XCTAssertNil(values);
                XCTAssertNotNil(error);
                [errorExpectation fulfill];
            }
            subscriptionEstablished:^() {
                XCTFail("Did not expect subscription to Basic Information on random endpoint to succeed");
            }];

        [self waitForExpectations:@[ errorExpectation ] timeout:kTimeoutInSeconds];
    }

    [super tearDown];
}

- (void)test001_ReadAttribute
{
    XCTestExpectation * expectation =
        [self expectationWithDescription:@"read DeviceDescriptor DeviceType attribute for all endpoints"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    [device readAttributesWithEndpointID:nil
                               clusterID:@29
                             attributeID:@0
                                  params:nil
                                   queue:queue
                              completion:^(id _Nullable values, NSError * _Nullable error) {
                                  NSLog(@"read attribute: DeviceType values: %@, error: %@", values, error);

                                  XCTAssertNil(error);

                                  {
                                      XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                      NSArray * resultArray = values;
                                      for (NSDictionary * result in resultArray) {
                                          MTRAttributePath * path = result[@"attributePath"];
                                          XCTAssertEqual([path.cluster unsignedIntegerValue], 29);
                                          XCTAssertEqual([path.attribute unsignedIntegerValue], 0);
                                          XCTAssertNotNil(result[@"data"]);
                                          XCTAssertNil(result[@"error"]);
                                          XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
                                          XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Array"]);

                                          __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:result
                                                                                                             error:nil];
                                          XCTAssertNotNil(report);
                                          XCTAssertEqualObjects(report.path.cluster, @(29));
                                          XCTAssertEqualObjects(report.path.attribute, @(0));
                                          XCTAssertNil(report.error);
                                          XCTAssertNotNil(report.value);
                                          XCTAssertTrue([report.value isKindOfClass:[NSArray class]]);

                                          for (id entry in report.value) {
                                              XCTAssertTrue([entry isKindOfClass:[MTRDescriptorClusterDeviceTypeStruct class]]);
                                          }
                                      }
                                      XCTAssertTrue([resultArray count] > 0);
                                  }

                                  [expectation fulfill];
                              }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test002_WriteAttribute
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"write LevelControl Brightness attribute"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * writeValue = [NSDictionary
        dictionaryWithObjectsAndKeys:@"UnsignedInteger", @"type", [NSNumber numberWithUnsignedInteger:200], @"value", nil];
    [device writeAttributeWithEndpointID:@1
                               clusterID:@8
                             attributeID:@17
                                   value:writeValue
                       timedWriteTimeout:nil
                                   queue:queue
                              completion:^(id _Nullable values, NSError * _Nullable error) {
                                  NSLog(@"write attribute: Brightness values: %@, error: %@", values, error);

                                  XCTAssertNil(error);

                                  {
                                      XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                      NSArray * resultArray = values;
                                      for (NSDictionary * result in resultArray) {
                                          MTRAttributePath * path = result[@"attributePath"];
                                          XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                          XCTAssertEqual([path.cluster unsignedIntegerValue], 8);
                                          XCTAssertEqual([path.attribute unsignedIntegerValue], 17);
                                          XCTAssertNil(result[@"error"]);
                                      }
                                      XCTAssertEqual([resultArray count], 1);
                                  }

                                  [expectation fulfill];
                              }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test003_InvokeCommand
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"invoke MoveToLevelWithOnOff command"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * fields = @{
        @"type" : @"Structure",
        @"value" : @[
            @{ @"contextTag" : @0, @"data" : @ { @"type" : @"UnsignedInteger", @"value" : @0 } },
            @{ @"contextTag" : @1, @"data" : @ { @"type" : @"UnsignedInteger", @"value" : @10 } }
        ]
    };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@8
                              commandID:@4
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: MoveToLevelWithOnOff values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 8);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 4);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }

                                 [expectation fulfill];
                             }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test004_InvokeTimedCommand
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"invoke Off command"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * fields = @{
        @"type" : @"Structure",
        @"value" : @[],
    };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@0
                          commandFields:fields
                     timedInvokeTimeout:@10000
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: Off values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 0);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }

                                 [expectation fulfill];
                             }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

static void (^globalReportHandler)(id _Nullable values, NSError * _Nullable error) = nil;

- (void)test005_Subscribe
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Subscribe
    XCTestExpectation * expectation = [self expectationWithDescription:@"subscribe OnOff attribute"];
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    [device subscribeToAttributesWithEndpointID:@1
        clusterID:@6
        attributeID:@0
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            NSLog(@"report attribute: OnOff values: %@, error: %@", values, error);

            if (globalReportHandler) {
                __auto_type callback = globalReportHandler;
                callback(values, error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe attribute: OnOff established");
            [expectation fulfill];
        }];

    // Wait till establishment
    [self waitForExpectations:[NSArray arrayWithObject:expectation] timeout:kTimeoutInSeconds];

    // Set up expectation for report
    XCTestExpectation * reportExpectation = [self expectationWithDescription:@"report received"];
    globalReportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
        NSDictionary * result = values[0];

        __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:result error:nil];
        XCTAssertNotNil(report);
        XCTAssertEqualObjects(report.path.endpoint, @(1));
        XCTAssertEqualObjects(report.path.cluster, @(6));
        XCTAssertEqualObjects(report.path.attribute, @(0));
        XCTAssertNil(report.error);
        XCTAssertNotNil(report.value);
        XCTAssertEqualObjects(report.value, @(YES));

        MTRAttributePath * path = result[@"attributePath"];
        XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
        XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
        XCTAssertEqual([path.attribute unsignedIntegerValue], 0);
        XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
        XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Boolean"]);
        XCTAssertTrue([result[@"data"][@"value"] boolValue]);
        [reportExpectation fulfill];
        globalReportHandler = nil;
    };

    // Send commands to trigger attribute change
    XCTestExpectation * commandExpectation = [self expectationWithDescription:@"command responded"];
    NSDictionary * fields = @{ @"type" : @"Structure", @"value" : [NSArray array] };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@1
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 1);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                                 [commandExpectation fulfill];
                             }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];

    // Set up expectation for 2nd report
    reportExpectation = [self expectationWithDescription:@"receive OnOff attribute report"];
    globalReportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
        NSDictionary * result = values[0];

        __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:result error:nil];
        XCTAssertNotNil(report);
        XCTAssertEqualObjects(report.path.endpoint, @(1));
        XCTAssertEqualObjects(report.path.cluster, @(6));
        XCTAssertEqualObjects(report.path.attribute, @(0));
        XCTAssertNil(report.error);
        XCTAssertNotNil(report.value);
        XCTAssertEqualObjects(report.value, @(NO));

        MTRAttributePath * path = result[@"attributePath"];
        XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
        XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
        XCTAssertEqual([path.attribute unsignedIntegerValue], 0);
        XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
        XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Boolean"]);
        XCTAssertFalse([result[@"data"][@"value"] boolValue]);
        [reportExpectation fulfill];
        globalReportHandler = nil;
    };

    // Send command to trigger attribute change
    fields = [NSDictionary dictionaryWithObjectsAndKeys:@"Structure", @"type", [NSArray array], @"value", nil];
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@0
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 0);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                             }];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];

    expectation = [self expectationWithDescription:@"Report handler deregistered"];
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       [expectation fulfill];
                                   }];
    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)test006_ReadAttributeFailure
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"read failed"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    [device readAttributesWithEndpointID:@0
                               clusterID:@10000
                             attributeID:@0
                                  params:nil
                                   queue:queue
                              completion:^(id _Nullable values, NSError * _Nullable error) {
                                  NSLog(@"read attribute: DeviceType values: %@, error: %@", values, error);

                                  XCTAssertNil(error);
                                  XCTAssertNotNil(values);

                                  {
                                      XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                      NSArray * resultArray = values;
                                      XCTAssertEqual([resultArray count], 1);
                                      NSDictionary * result = resultArray[0];

                                      __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:result error:nil];
                                      XCTAssertNotNil(report);
                                      XCTAssertEqualObjects(report.path.endpoint, @(0));
                                      XCTAssertEqualObjects(report.path.cluster, @(10000));
                                      XCTAssertEqualObjects(report.path.attribute, @(0));
                                      XCTAssertNotNil(report.error);
                                      XCTAssertNil(report.value);
                                      XCTAssertTrue([MTRErrorTestUtils error:report.error isInteractionModelError:MTRInteractionErrorCodeUnsupportedCluster]);

                                      MTRAttributePath * path = result[@"attributePath"];
                                      XCTAssertEqual(path.endpoint.unsignedIntegerValue, 0);
                                      XCTAssertEqual(path.cluster.unsignedIntegerValue, 10000);
                                      XCTAssertEqual(path.attribute.unsignedIntegerValue, 0);
                                      XCTAssertNotNil(result[@"error"]);
                                      XCTAssertNil(result[@"data"]);
                                      XCTAssertTrue([result[@"error"] isKindOfClass:[NSError class]]);
                                      XCTAssertTrue([MTRErrorTestUtils error:result[@"error"] isInteractionModelError:MTRInteractionErrorCodeUnsupportedCluster]);
                                  }

                                  [expectation fulfill];
                              }];

    [self waitForExpectations:[NSArray arrayWithObject:expectation] timeout:kTimeoutInSeconds];
}

- (void)test007_WriteAttributeFailure
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"write failed"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * writeValue = [NSDictionary
        dictionaryWithObjectsAndKeys:@"UnsignedInteger", @"type", [NSNumber numberWithUnsignedInteger:200], @"value", nil];
    [device
        writeAttributeWithEndpointID:@1
                           clusterID:@8
                         attributeID:@10000
                               value:writeValue
                   timedWriteTimeout:nil
                               queue:queue
                          completion:^(id _Nullable values, NSError * _Nullable error) {
                              NSLog(@"write attribute: Brightness values: %@, error: %@", values, error);

                              XCTAssertNil(values);
                              XCTAssertTrue([MTRErrorTestUtils error:error isInteractionModelError:MTRInteractionErrorCodeUnsupportedAttribute]);

                              [expectation fulfill];
                          }];

    [self waitForExpectations:[NSArray arrayWithObject:expectation] timeout:kTimeoutInSeconds];
}

- (void)test008_InvokeCommandFailure
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"invoke MoveToLevelWithOnOff command"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * fields = @{
        @"type" : @"Structure",
        @"value" : @[
            @{ @"contextTag" : @0, @"data" : @ { @"type" : @"UnsignedInteger", @"value" : @0 } },
            @{ @"contextTag" : @1, @"data" : @ { @"type" : @"UnsignedInteger", @"value" : @10 } }
        ]
    };
    [device
        invokeCommandWithEndpointID:@1
                          clusterID:@8
                          commandID:@(0xff)
                      commandFields:fields
                 timedInvokeTimeout:nil
                              queue:queue
                         completion:^(id _Nullable values, NSError * _Nullable error) {
                             NSLog(@"invoke command: MoveToLevelWithOnOff values: %@, error: %@", values, error);

                             XCTAssertNil(values);
                             XCTAssertTrue([MTRErrorTestUtils error:error isInteractionModelError:MTRInteractionErrorCodeUnsupportedCommand]);

                             [expectation fulfill];
                         }];

    [self waitForExpectations:[NSArray arrayWithObject:expectation] timeout:kTimeoutInSeconds];
}

- (void)test009_SubscribeFailure
{
    __block void (^reportHandler)(id _Nullable values, NSError * _Nullable error) = nil;

    // Set up expectation for report
    XCTestExpectation * errorReportExpectation = [self expectationWithDescription:@"receive subscription error"];
    reportHandler = ^(id _Nullable value, NSError * _Nullable error) {
        // Because our subscription has no existent paths, it gets an
        // InvalidAction response.
        XCTAssertNil(value);
        XCTAssertTrue([MTRErrorTestUtils error:error isInteractionModelError:MTRInteractionErrorCodeInvalidAction]);
        [errorReportExpectation fulfill];
    };

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    XCTestExpectation * cleanSubscriptionExpectation = [self expectationWithDescription:@"Previous subscriptions cleaned"];
    NSLog(@"Deregistering report handlers...");
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       NSLog(@"Report handlers deregistered");
                                       [cleanSubscriptionExpectation fulfill];
                                   }];
    [self waitForExpectations:@[ cleanSubscriptionExpectation ] timeout:kTimeoutInSeconds];

    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(2) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    [device subscribeToAttributesWithEndpointID:@10000
        clusterID:@6
        attributeID:@0
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            NSLog(@"report attribute: OnOff values: %@, error: %@", values, error);

            if (reportHandler) {
                __auto_type callback = reportHandler;
                reportHandler = nil;
                callback(values, error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe attribute: OnOff established");
            XCTFail("Should not get subscriptionEstablished in the error case");
        }];

    // Wait till establishment and error report
    [self waitForExpectations:@[ errorReportExpectation ] timeout:kTimeoutInSeconds];
}

- (void)test010_ReadAllAttribute
{
    XCTestExpectation * expectation =
        [self expectationWithDescription:@"read DeviceDescriptor DeviceType attribute for all endpoints"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    [device readAttributesWithEndpointID:@1
                               clusterID:@29
                             attributeID:nil
                                  params:nil
                                   queue:queue
                              completion:^(id _Nullable values, NSError * _Nullable error) {
                                  NSLog(@"read attribute: DeviceType values: %@, error: %@", values, error);

                                  XCTAssertNil(error);

                                  {
                                      XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                      NSArray * resultArray = values;
                                      for (NSDictionary * result in resultArray) {
                                          MTRAttributePath * path = result[@"attributePath"];
                                          XCTAssertEqual([path.cluster unsignedIntegerValue], 29);
                                          XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                          XCTAssertNotNil(result[@"data"]);
                                          XCTAssertNil(result[@"error"]);
                                          XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
                                      }
                                      XCTAssertTrue([resultArray count] > 0);
                                  }

                                  [expectation fulfill];
                              }];

    [self waitForExpectations:[NSArray arrayWithObject:expectation] timeout:kTimeoutInSeconds];
}

- (void)test011_ReadCachedAttribute
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();
    XCTestExpectation * cleanSubscriptionExpectation = [self expectationWithDescription:@"Previous subscriptions cleaned"];
    NSLog(@"Deregistering report handlers...");
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       NSLog(@"Report handlers deregistered");
                                       [cleanSubscriptionExpectation fulfill];
                                   }];
    [self waitForExpectations:@[ cleanSubscriptionExpectation ] timeout:kTimeoutInSeconds];

    __auto_type clusterStateCacheContainer = [[MTRClusterStateCacheContainer alloc] init];
    MTRDeviceController * controller = sController;
    XCTAssertNotNil(controller);
    XCTestExpectation * subscribeExpectation = [self expectationWithDescription:@"Subscription complete"];

    NSLog(@"Subscribing...");
    // reportHandler returns TRUE if it got the things it was looking for or if there's an error.
    __block BOOL (^reportHandler)(NSArray * _Nullable value, NSError * _Nullable error);
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(0) maxInterval:@(60)];
    params.resubscribeAutomatically = NO;
    [device subscribeWithQueue:queue
        params:params
        clusterStateCacheContainer:clusterStateCacheContainer
        attributeReportHandler:^(NSArray * value) {
            NSLog(@"Received report: %@", value);
            if (reportHandler) {
                __auto_type handler = reportHandler;
                reportHandler = nil;
                BOOL done = handler(value, nil);
                if (done == NO) {
                    // Keep waiting.
                    reportHandler = handler;
                }
            }
        }
        eventReportHandler:nil
        errorHandler:^(NSError * error) {
            NSLog(@"Received report error: %@", error);
            if (reportHandler) {
                __auto_type handler = reportHandler;
                reportHandler = nil;
                handler(nil, error);
            }
        }
        subscriptionEstablished:^() {
            [subscribeExpectation fulfill];
        }
        resubscriptionScheduled:nil];
    [self waitForExpectations:@[ subscribeExpectation ] timeout:60];

    // Invoke command to set the attribute to a known state
    XCTestExpectation * commandExpectation = [self expectationWithDescription:@"Command invoked"];
    MTRBaseClusterOnOff * cluster = [[MTRBaseClusterOnOff alloc] initWithDevice:device endpointID:@(1) queue:queue];
    XCTAssertNotNil(cluster);

    NSLog(@"Invoking command...");
    [cluster onWithCompletion:^(NSError * _Nullable err) {
        NSLog(@"Invoked command with error: %@", err);
        XCTAssertNil(err);
        [commandExpectation fulfill];
    }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait till reports arrive from accessory.
    NSLog(@"Waiting for reports from accessory...");
    sleep(5);

    // Read cache
    NSLog(@"Reading from cache...");
    XCTestExpectation * cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [MTRBaseClusterOnOff readAttributeOnOffWithClusterStateCache:clusterStateCacheContainer
                                                        endpoint:@1
                                                           queue:queue
                                                      completion:^(NSNumber * _Nullable value, NSError * _Nullable err) {
                                                          NSLog(@"Read attribute cache value: %@, error: %@", value, err);
                                                          XCTAssertNil(err);
                                                          XCTAssertTrue([value isEqualToNumber:[NSNumber numberWithBool:YES]]);
                                                          [cacheExpectation fulfill];
                                                      }];
    [self waitForExpectations:[NSArray arrayWithObject:cacheExpectation] timeout:kTimeoutInSeconds];

    // Add another subscriber of the attribute to verify that attribute cache still works when there are other subscribers.
    NSLog(@"New subscription...");
    XCTestExpectation * newSubscriptionEstablished = [self expectationWithDescription:@"New subscription established"];
    MTRSubscribeParams * newParams = [[MTRSubscribeParams alloc] initWithMinInterval:@(0) maxInterval:@(60)];
    newParams.replaceExistingSubscriptions = NO;
    newParams.resubscribeAutomatically = NO;
    [cluster subscribeAttributeOnOffWithParams:newParams
        subscriptionEstablished:^{
            NSLog(@"New subscription was established");
            [newSubscriptionEstablished fulfill];
        }
        reportHandler:^(NSNumber * _Nullable value, NSError * _Nullable error) {
            NSLog(@"New subscriber received a report: %@, error: %@", value, error);
        }];
    [self waitForExpectations:[NSArray arrayWithObject:newSubscriptionEstablished] timeout:kTimeoutInSeconds];

    __auto_type reportExpectation = [self expectationWithDescription:@"Report handler called"];
    reportHandler = ^(NSArray * _Nullable value, NSError * _Nullable error) {
        if (error != nil) {
            return YES;
        }
        NSLog(@"Report received: %@, error: %@", value, error);
        for (MTRAttributeReport * report in value) {
            if ([report.path.endpoint isEqualToNumber:@1] && [report.path.cluster isEqualToNumber:@6] &&
                [report.path.attribute isEqualToNumber:@0]) {
                NSLog(@"Report value for OnOff: %@", report.value);
                XCTAssertNotNil(report.value);
                XCTAssertTrue([report.value isKindOfClass:[NSNumber class]]);
                XCTAssertEqual([report.value boolValue], NO);
                [reportExpectation fulfill];
                return YES;
            }
        }

        return NO;
    };

    NSLog(@"Invoking another command...");
    commandExpectation = [self expectationWithDescription:@"Command invoked"];
    [cluster offWithCompletion:^(NSError * _Nullable err) {
        NSLog(@"Invoked command with error: %@", err);
        XCTAssertNil(err);
        [commandExpectation fulfill];
    }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait till reports arrive from accessory.
    NSLog(@"Waiting for reports from accessory...");
    [self waitForExpectations:@[ reportExpectation ] timeout:kTimeoutInSeconds];

    NSLog(@"Disconnect accessory to test cache...");
    __auto_type idleExpectation = [self expectationWithDescription:@"Must not break out of idle"];
    idleExpectation.inverted = YES;
    [self waitForExpectations:[NSArray arrayWithObject:idleExpectation] timeout:10];

    // Read cache
    NSLog(@"Reading from cache...");
    cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [MTRBaseClusterOnOff readAttributeOnOffWithClusterStateCache:clusterStateCacheContainer
                                                        endpoint:@1
                                                           queue:queue
                                                      completion:^(NSNumber * _Nullable value, NSError * _Nullable err) {
                                                          NSLog(@"Read attribute cache value: %@, error: %@", value, err);
                                                          XCTAssertNil(err);
                                                          XCTAssertTrue([value isEqualToNumber:[NSNumber numberWithBool:NO]]);
                                                          [cacheExpectation fulfill];
                                                      }];
    [self waitForExpectations:[NSArray arrayWithObject:cacheExpectation] timeout:kTimeoutInSeconds];

    // Read from cache using generic path
    NSLog(@"Reading from cache using generic path...");
    cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [clusterStateCacheContainer
        readAttributesWithEndpointID:@1
                           clusterID:@6
                         attributeID:@0
                               queue:queue
                          completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                              NSLog(@"Read attribute cache value: %@, error %@", values, error);
                              XCTAssertNil(error);
                              XCTAssertEqual([values count], 1);

                              __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:values[0] error:nil];
                              XCTAssertNotNil(report);
                              XCTAssertEqualObjects(report.path.endpoint, @(1));
                              XCTAssertEqualObjects(report.path.cluster, @(6));
                              XCTAssertEqualObjects(report.path.attribute, @(0));
                              XCTAssertNil(report.error);
                              XCTAssertNotNil(report.value);
                              XCTAssertEqualObjects(report.value, @(NO));

                              MTRAttributePath * path = values[0][@"attributePath"];
                              XCTAssertEqual([path.endpoint unsignedShortValue], 1);
                              XCTAssertEqual([path.cluster unsignedLongValue], 6);
                              XCTAssertEqual([path.attribute unsignedLongValue], 0);
                              XCTAssertNotNil(values[0][@"data"]);
                              XCTAssertNil(values[0][@"error"]);
                              XCTAssertTrue([values[0][@"data"][@"type"] isEqualToString:@"Boolean"]);
                              XCTAssertEqual([values[0][@"data"][@"value"] boolValue], NO);
                              [cacheExpectation fulfill];
                          }];
    [self waitForExpectations:@[ cacheExpectation ] timeout:kTimeoutInSeconds];

    // Read from cache with wildcard path
    NSLog(@"Reading from cache using wildcard endpoint...");
    cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [clusterStateCacheContainer
        readAttributesWithEndpointID:nil
                           clusterID:@6
                         attributeID:@0
                               queue:queue
                          completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                              NSLog(@"Read attribute cache value: %@, error %@", values, error);
                              XCTAssertNil(error);
                              XCTAssertTrue([values count] > 0);
                              for (NSDictionary<NSString *, id> * value in values) {
                                  __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:value error:nil];
                                  XCTAssertNotNil(report);
                                  XCTAssertEqualObjects(report.path.cluster, @(6));
                                  XCTAssertEqualObjects(report.path.attribute, @(0));
                                  XCTAssertNil(report.error);
                                  XCTAssertNotNil(report.value);
                                  XCTAssertTrue([report.value isKindOfClass:[NSNumber class]]);

                                  MTRAttributePath * path = value[@"attributePath"];
                                  XCTAssertEqual([path.cluster unsignedLongValue], 6);
                                  XCTAssertEqual([path.attribute unsignedLongValue], 0);
                                  XCTAssertNil(value[@"error"]);
                                  XCTAssertNotNil(value[@"data"]);
                              }
                              [cacheExpectation fulfill];
                          }];
    [self waitForExpectations:@[ cacheExpectation ] timeout:kTimeoutInSeconds];

    // Read from cache with wildcard path
    NSLog(@"Reading from cache using wildcard cluster ID...");
    cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [clusterStateCacheContainer
        readAttributesWithEndpointID:@1
                           clusterID:nil
                         attributeID:@0
                               queue:queue
                          completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                              NSLog(@"Read attribute cache value: %@, error %@", values, error);
                              XCTAssertNil(error);
                              XCTAssertTrue([values count] > 0);
                              for (NSDictionary<NSString *, id> * value in values) {
                                  MTRAttributePath * path = value[@"attributePath"];
                                  XCTAssertEqual([path.endpoint unsignedShortValue], 1);
                                  XCTAssertEqual([path.attribute unsignedLongValue], 0);
                                  XCTAssertNil(value[@"error"]);
                                  XCTAssertNotNil(value[@"data"]);
                              }
                              [cacheExpectation fulfill];
                          }];
    [self waitForExpectations:@[ cacheExpectation ] timeout:kTimeoutInSeconds];

    // Read from cache with wildcard path
    NSLog(@"Reading from cache using wildcard attribute ID...");
    cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [clusterStateCacheContainer
        readAttributesWithEndpointID:@1
                           clusterID:@6
                         attributeID:nil
                               queue:queue
                          completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                              NSLog(@"Read attribute cache value: %@, error %@", values, error);
                              XCTAssertNil(error);
                              XCTAssertTrue([values count] > 0);
                              for (NSDictionary<NSString *, id> * value in values) {
                                  MTRAttributePath * path = value[@"attributePath"];
                                  XCTAssertEqual([path.endpoint unsignedShortValue], 1);
                                  XCTAssertEqual([path.cluster unsignedLongValue], 6);
                                  XCTAssertNil(value[@"error"]);
                                  XCTAssertNotNil(value[@"data"]);
                              }
                              [cacheExpectation fulfill];
                          }];
    [self waitForExpectations:@[ cacheExpectation ] timeout:kTimeoutInSeconds];

    // Read from cache with wildcard path
    NSLog(@"Reading from cache using wildcard endpoint ID and cluster ID...");
    cacheExpectation = [self expectationWithDescription:@"Attribute cache read"];
    [clusterStateCacheContainer
        readAttributesWithEndpointID:nil
                           clusterID:nil
                         attributeID:@0
                               queue:queue
                          completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                              NSLog(@"Read attribute cache value: %@, error %@", values, error);
                              XCTAssertNotNil(error);
                              [cacheExpectation fulfill];
                          }];
    [self waitForExpectations:@[ cacheExpectation ] timeout:kTimeoutInSeconds];
}

#ifdef DEBUG
// Test an error to subscription
- (void)test012_SubscriptionError
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();
    XCTestExpectation * deregisterExpectation = [self expectationWithDescription:@"Report handler deregistered"];
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       [deregisterExpectation fulfill];
                                   }];
    [self waitForExpectations:@[ deregisterExpectation ] timeout:kTimeoutInSeconds];

    // Subscribe
    XCTestExpectation * expectation = [self expectationWithDescription:@"subscribe OnOff attribute"];
    MTRSubscribeParams * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    [device subscribeToAttributesWithEndpointID:@1
        clusterID:@6
        attributeID:@0
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            NSLog(@"report attribute: OnOff values: %@, error: %@", values, error);

            if (globalReportHandler) {
                __auto_type callback = globalReportHandler;
                callback(values, error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe attribute: OnOff established");
            [expectation fulfill];
        }];

    // Wait till establishment
    [self waitForExpectations:[NSArray arrayWithObject:expectation] timeout:kTimeoutInSeconds];

    // Set up expectation for report
    XCTestExpectation * reportExpectation = [self expectationWithDescription:@"report received"];
    globalReportHandler = ^(id _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([value isKindOfClass:[NSArray class]]);
        NSDictionary * result = value[0];
        MTRAttributePath * path = result[@"attributePath"];
        XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
        XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
        XCTAssertEqual([path.attribute unsignedIntegerValue], 0);
        XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
        XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Boolean"]);
        if ([result[@"data"][@"value"] boolValue] == YES) {
            globalReportHandler = nil;
            [reportExpectation fulfill];
        }
    };

    // Send commands to trigger attribute change
    XCTestExpectation * commandExpectation = [self expectationWithDescription:@"command responded"];
    NSDictionary * fields = @{ @"type" : @"Structure", @"value" : [NSArray array] };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@1
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 1);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                                 [commandExpectation fulfill];
                             }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];

    XCTestExpectation * errorExpectation1 = [self expectationWithDescription:@"First subscription errored out"];
    XCTestExpectation * errorExpectation2 = [self expectationWithDescription:@"Second subscription errored out"];

    globalReportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(values);
        XCTAssertNotNil(error);
        globalReportHandler = nil;
        [errorExpectation1 fulfill];
    };

    // Try to create a second subscription, which will cancel the first
    // subscription.  We can use a non-existent path here to cut down on the
    // work that gets done.
    params.replaceExistingSubscriptions = YES;
    [device subscribeToAttributesWithEndpointID:@10000
        clusterID:@6
        attributeID:@0
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            XCTAssertNil(values);
            XCTAssertNotNil(error);
            [errorExpectation2 fulfill];
        }
        subscriptionEstablished:^() {
            XCTFail("Did not expect this subscription to succeed");
        }];
    [self waitForExpectations:@[ errorExpectation1, errorExpectation2 ] timeout:60];

    deregisterExpectation = [self expectationWithDescription:@"Report handler deregistered"];
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       [deregisterExpectation fulfill];
                                   }];
    [self waitForExpectations:@[ deregisterExpectation ] timeout:kTimeoutInSeconds];
}
#endif // DEBUG

- (void)test013_ReuseChipClusterObject
{
    MTRDeviceController * controller = sController;
    XCTAssertNotNil(controller);

    MTRBaseDevice * device = [MTRBaseDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    XCTestExpectation * expectation = [self expectationWithDescription:@"ReuseMTRClusterObjectFirstCall"];

    dispatch_queue_t queue = dispatch_get_main_queue();
    MTRBaseClusterUnitTesting * cluster = [[MTRBaseClusterUnitTesting alloc] initWithDevice:device endpointID:@(1) queue:queue];
    XCTAssertNotNil(cluster);

    [cluster testWithCompletion:^(NSError * err) {
        NSLog(@"ReuseMTRClusterObject test Error: %@", err);
        XCTAssertEqual(err.code, 0);
        [expectation fulfill];
    }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];

    expectation = [self expectationWithDescription:@"ReuseMTRClusterObjectSecondCall"];

    // Reuse the MTRCluster Object for multiple times.

    [cluster testWithCompletion:^(NSError * err) {
        NSLog(@"ReuseMTRClusterObject test Error: %@", err);
        XCTAssertEqual(err.code, 0);
        [expectation fulfill];
    }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test014_InvokeCommandWithDifferentIdResponse
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"invoke Off command"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * fields = @{
        @"type" : @"Structure",
        @"value" : @[],
    };
    // KeySetReadAllIndices in the Group Key Management has id 4 and a data response with id 5
    [device
        invokeCommandWithEndpointID:@0
                          clusterID:@(0x003F)
                          commandID:@4
                      commandFields:fields
                 timedInvokeTimeout:nil
                              queue:queue
                         completion:^(id _Nullable values, NSError * _Nullable error) {
                             NSLog(@"invoke command: KeySetReadAllIndices values: %@, error: %@", values, error);

                             XCTAssertNil(error);

                             {
                                 XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                 NSArray * resultArray = values;
                                 for (NSDictionary * result in resultArray) {
                                     MTRCommandPath * path = result[MTRCommandPathKey];
                                     XCTAssertEqual([path.endpoint unsignedIntegerValue], 0);
                                     XCTAssertEqual([path.cluster unsignedIntegerValue], 0x003F);
                                     XCTAssertEqual([path.command unsignedIntegerValue], 5);
                                     // We expect a KeySetReadAllIndicesResponse struct,
                                     // which has context tag 0 pointing to a list with one
                                     // item: 0 (the IPK's keyset id).
                                     NSDictionary * expectedResult = @{
                                         MTRTypeKey : MTRStructureValueType,
                                         MTRValueKey : @[ @{
                                             MTRContextTagKey : @0,
                                             MTRDataKey : @ {
                                                 MTRTypeKey : MTRArrayValueType,
                                                 MTRValueKey : @[ @{
                                                     MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @0 }
                                                 } ]
                                             }
                                         } ],
                                     };
                                     XCTAssertEqualObjects(result[MTRDataKey], expectedResult);
                                     XCTAssertNil(result[MTRErrorKey]);

                                     // Now check our strong-typed parsing bits.
                                     NSError * parseError;
                                     __auto_type * response =
                                         [[MTRGroupKeyManagementClusterKeySetReadAllIndicesResponseParams alloc]
                                             initWithResponseValue:result
                                                             error:&parseError];
                                     XCTAssertNil(parseError);
                                     XCTAssertNotNil(response);
                                     XCTAssertEqual(response.groupKeySetIDs.count, 1);
                                     XCTAssertEqualObjects(response.groupKeySetIDs[0], @(0));
                                 }
                                 XCTAssertEqual([resultArray count], 1);
                             }

                             [expectation fulfill];
                         }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test015_FailedSubscribeWithQueueAcrossShutdown
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = sController;
    XCTAssertNotNil(controller);
    XCTestExpectation * firstSubscribeExpectation = [self expectationWithDescription:@"First subscription complete"];
    XCTestExpectation * errorExpectation = [self expectationWithDescription:@"First subscription errored out"];

    // Create first subscription.  It needs to be using subscribeWithQueue and
    // must have a clusterStateCacheContainer to exercise the onDone case.
    NSLog(@"Subscribing...");
    __auto_type clusterStateCacheContainer = [[MTRAttributeCacheContainer alloc] init];
    __auto_type * params = [[MTRSubscribeParams alloc] init];
    params.resubscribeAutomatically = NO;
    params.replaceExistingSubscriptions = NO; // Not strictly needed, but checking that doing this does not affect this subscription erroring out correctly.
    [device subscribeWithQueue:queue
        minInterval:1
        maxInterval:2
        params:params
        cacheContainer:clusterStateCacheContainer
        attributeReportHandler:nil
        eventReportHandler:nil
        errorHandler:^(NSError * error) {
            NSLog(@"Received report error: %@", error);

            // Restart the controller here, to exercise our various event queue bits.
            [controller shutdown];

            // Wait a bit before restart, to allow whatever async things are going on after this is called to try to happen.
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), queue, ^{
                __auto_type * factory = [MTRControllerFactory sharedInstance];
                XCTAssertNotNil(factory);

                // Needs to match what initStack does.
                __auto_type * params = [[MTRDeviceControllerStartupParams alloc] initWithSigningKeypair:sTestKeys
                                                                                               fabricId:1
                                                                                                    ipk:sTestKeys.ipk];
                __auto_type * newController = [factory startControllerOnExistingFabric:params];
                XCTAssertNotNil(newController);

                sController = newController;

                WaitForCommissionee(errorExpectation);
            });
        }
        subscriptionEstablished:^() {
            [firstSubscribeExpectation fulfill];
        }
        resubscriptionScheduled:nil];
    [self waitForExpectations:@[ firstSubscribeExpectation ] timeout:60];

    // Create second subscription which will cancel the first subscription.  We
    // can use a non-existent path here to cut down on the work that gets done.
    params.replaceExistingSubscriptions = YES;
    [device subscribeAttributeWithEndpointId:@10000
                                   clusterId:@6
                                 attributeId:@0
                                 minInterval:@(1)
                                 maxInterval:@(2)
                                      params:params
                                 clientQueue:queue
                               reportHandler:^(id _Nullable values, NSError * _Nullable error) {
                               }
                     subscriptionEstablished:^() {}];
    [self waitForExpectations:@[ errorExpectation ] timeout:60];
}

- (void)test016_FailedSubscribeWithCacheReadDuringFailure
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = sController;
    XCTAssertNotNil(controller);
    XCTestExpectation * firstSubscribeExpectation = [self expectationWithDescription:@"First subscription complete"];
    XCTestExpectation * errorExpectation = [self expectationWithDescription:@"First subscription errored out"];

    // Create first subscription.  It needs to be using subscribeWithQueue and
    // must have a clusterStateCacheContainer to exercise the onDone case.
    NSLog(@"Subscribing...");
    __auto_type clusterStateCacheContainer = [[MTRClusterStateCacheContainer alloc] init];
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(2)];
    params.resubscribeAutomatically = NO;
    [device subscribeWithQueue:queue
        params:params
        clusterStateCacheContainer:clusterStateCacheContainer
        attributeReportHandler:nil
        eventReportHandler:nil
        errorHandler:^(NSError * error) {
            NSLog(@"Received report error: %@", error);

            [MTRBaseClusterOnOff readAttributeOnOffWithClusterStateCache:clusterStateCacheContainer
                                                                endpoint:@1
                                                                   queue:queue
                                                              completion:^(NSNumber * _Nullable value, NSError * _Nullable error) {
                                                                  [errorExpectation fulfill];
                                                              }];
        }
        subscriptionEstablished:^() {
            [firstSubscribeExpectation fulfill];
        }
        resubscriptionScheduled:nil];
    [self waitForExpectations:@[ firstSubscribeExpectation ] timeout:60];

    // Create second subscription which will cancel the first subscription.  We
    // can use a non-existent path here to cut down on the work that gets done.
    params.replaceExistingSubscriptions = YES;
    [device subscribeAttributeWithEndpointId:@10000
                                   clusterId:@6
                                 attributeId:@0
                                 minInterval:@(1)
                                 maxInterval:@(2)
                                      params:params
                                 clientQueue:queue
                               reportHandler:^(id _Nullable values, NSError * _Nullable error) {
                               }
                     subscriptionEstablished:^() {}];
    [self waitForExpectations:@[ errorExpectation ] timeout:60];
}

- (void)test017_TestMTRDeviceBasics
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Given reachable state becomes true before underlying OnSubscriptionEstablished callback, this expectation is necessary but
    // not sufficient as a mark to the end of reports
    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.onReachable = ^() {
        [subscriptionExpectation fulfill];
    };

    NSMutableSet<NSNumber *> * endpoints = [[NSMutableSet alloc] init];
    NSMutableSet<MTRClusterPath *> * clusters = [[NSMutableSet alloc] init];
    NSMutableSet<NSNumber *> * rootBasicInformationAttributes = [[NSMutableSet alloc] init];
    __block unsigned attributeReportsReceived = 0;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * dataItem in data) {
            MTRAttributePath * path = dataItem[MTRAttributePathKey];
            XCTAssertNotNil(path);
            if (dataItem[MTRDataKey]) {
                [endpoints addObject:path.endpoint];
                [clusters addObject:[MTRClusterPath clusterPathWithEndpointID:path.endpoint clusterID:path.cluster]];
                if (path.endpoint.unsignedLongValue == 0 && path.cluster.unsignedLongValue == MTRClusterIDTypeBasicInformationID) {
                    [rootBasicInformationAttributes addObject:path.attribute];
                }
            }
        }

        attributeReportsReceived += data.count;
    };

    // This is dependent on current implementation that priming reports send attributes and events in that order, and also that
    // events in this test would fit in one report. So receiving events would mean all attributes and events have been received, and
    // can satisfy the test below.
    XCTestExpectation * gotReportsExpectation = [self expectationWithDescription:@"Attribute and Event reports have been received"];
    __block unsigned eventReportsReceived = 0;
    __block BOOL reportEnded = NO;
    __block BOOL gotOneNonPrimingEvent = NO;
    __block NSNumber * lastObservedEventNumber = @(0);
    XCTestExpectation * gotNonPrimingEventExpectation = [self expectationWithDescription:@"Received event outside of priming report"];
    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * eventReport) {
        eventReportsReceived += eventReport.count;

        for (NSDictionary<NSString *, id> * eventDict in eventReport) {
            NSNumber * eventTimeTypeNumber = eventDict[MTREventTimeTypeKey];
            XCTAssertNotNil(eventTimeTypeNumber);
            MTREventTimeType eventTimeType = (MTREventTimeType) eventTimeTypeNumber.unsignedIntegerValue;
            XCTAssert((eventTimeType == MTREventTimeTypeSystemUpTime) || (eventTimeType == MTREventTimeTypeTimestampDate));
            if (eventTimeType == MTREventTimeTypeSystemUpTime) {
                XCTAssertNotNil(eventDict[MTREventSystemUpTimeKey]);
                XCTAssertNotNil(device.estimatedStartTime);
            } else if (eventTimeType == MTREventTimeTypeTimestampDate) {
                XCTAssertNotNil(eventDict[MTREventTimestampDateKey]);
            }

            if (!reportEnded) {
                NSNumber * reportIsHistorical = eventDict[MTREventIsHistoricalKey];
                XCTAssertTrue(reportIsHistorical.boolValue);
                lastObservedEventNumber = eventDict[MTREventNumberKey];
            } else {
                if (!gotOneNonPrimingEvent) {
                    NSNumber * reportIsHistorical = eventDict[MTREventIsHistoricalKey];
                    XCTAssertFalse(reportIsHistorical.boolValue);
                    gotOneNonPrimingEvent = YES;
                    [gotNonPrimingEventExpectation fulfill];
                }
            }
        }
    };
    delegate.onReportEnd = ^() {
        reportEnded = YES;
        [gotReportsExpectation fulfill];
#ifdef DEBUG
        [device unitTestInjectEventReport:@[ @{
            MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(1) eventID:@(1)],
            MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
            MTREventTimestampDateKey : [NSDate date],
            MTREventIsHistoricalKey : @(NO),
            MTREventPriorityKey : @(MTREventPriorityInfo),
            MTREventNumberKey : @(lastObservedEventNumber.unsignedLongLongValue + 1),
            MTRDataKey : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[],
            },
        } ]];
#endif
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation, gotReportsExpectation, gotNonPrimingEventExpectation ] timeout:60];

    delegate.onReportEnd = nil;

    XCTAssertNotEqual(attributeReportsReceived, 0);
    XCTAssertNotEqual(eventReportsReceived, 0);

    // Test readAttributePaths.  First, try DeviceTypeList across all endpoints.
    __auto_type * deviceTypeListPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributeDeviceTypeListID)];
    __auto_type * deviceTypes = [device readAttributePaths:@[ deviceTypeListPath ]];
    XCTAssertEqual(deviceTypes.count, endpoints.count);

    // Now try ClusterRevision across all clusters.
    __auto_type * clusterRevisionsPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:nil attributeID:@(MTRAttributeIDTypeGlobalAttributeClusterRevisionID)];
    __auto_type * clusterRevisions = [device readAttributePaths:@[ clusterRevisionsPath ]];
    XCTAssertEqual(clusterRevisions.count, clusters.count);

    // Now try BasicInformation in a few different ways:
    __auto_type * basicInformationAllAttributesPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@(MTRClusterIDTypeBasicInformationID) attributeID:nil];
    __auto_type * basicInformationAllAttributes = [device readAttributePaths:@[ basicInformationAllAttributesPath ]];

    __auto_type * basicInformationAllRootAttributesPath = [MTRAttributeRequestPath requestPathWithEndpointID:@(0) clusterID:@(MTRClusterIDTypeBasicInformationID) attributeID:nil];
    __auto_type * basicInformationAllRootAttributes = [device readAttributePaths:@[ basicInformationAllRootAttributesPath ]];
    // Should have gotten the same things, because Basic Information only exists
    // on the root endpoint.
    XCTAssertEqualObjects([NSSet setWithArray:basicInformationAllAttributes], [NSSet setWithArray:basicInformationAllRootAttributes]);
    XCTAssertEqual(basicInformationAllAttributes.count, rootBasicInformationAttributes.count);

    // Now try multiple paths.  Should just get the union of all the things for
    // each path.
    __auto_type * variousThings = [device readAttributePaths:@[ deviceTypeListPath, basicInformationAllRootAttributesPath ]];
    XCTAssertEqualObjects([NSSet setWithArray:variousThings],
        [[NSSet setWithArray:deviceTypes] setByAddingObjectsFromSet:[NSSet setWithArray:basicInformationAllRootAttributes]]);

    // And similar if the paths expand to overlapping sets of existent paths
    // (e.g. because Basic Information has a ClusterRevision).
    variousThings = [device readAttributePaths:@[ clusterRevisionsPath, basicInformationAllRootAttributesPath ]];
    XCTAssertEqualObjects([NSSet setWithArray:variousThings],
        [[NSSet setWithArray:clusterRevisions] setByAddingObjectsFromSet:[NSSet setWithArray:basicInformationAllRootAttributes]]);

    // Quick test for descriptorClusters
    __auto_type * descriptorPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:nil];
    __auto_type * descriptorRead = [device descriptorClusters];
    __auto_type * descriptorWildcardRead = [device readAttributePaths:@[ descriptorPath ]];
    XCTAssertEqual(descriptorRead.count, descriptorWildcardRead.count);
    for (MTRAttributePath * path in descriptorRead) {
        __auto_type * expectedObj = @{
            MTRAttributePathKey : path,
            MTRDataKey : descriptorRead[path],
        };
        XCTAssertTrue([descriptorWildcardRead containsObject:expectedObj]);
    }
    for (NSDictionary * item in descriptorWildcardRead) {
        XCTAssertEqualObjects(descriptorRead[item[MTRAttributePathKey]], item[MTRDataKey]);
    }

    // Some quick tests for waitForAttributeValues.  First, values that we know
    // are already there:
    XCTestExpectation * deviceTypesWaitExpectation = [self expectationWithDescription:@"deviceTypes is already the value we expect"];
    __auto_type * deviceTypesToWaitFor = [NSMutableDictionary dictionary];
    for (NSDictionary<NSString *, id> * deviceTypesValue in deviceTypes) {
        deviceTypesToWaitFor[deviceTypesValue[MTRAttributePathKey]] = deviceTypesValue[MTRDataKey];
    }
    __auto_type * waiter1 = [device waitForAttributeValues:deviceTypesToWaitFor timeout:200 queue:queue completion:^(NSError * _Nullable error) {
        XCTAssertNil(error);
        [deviceTypesWaitExpectation fulfill];
    }];
    XCTAssertNotNil(waiter1);
    [self waitForExpectations:@[ deviceTypesWaitExpectation ] timeout:kTimeoutInSeconds];

    // Now values that we know will never be there (the type is wrong).
    __auto_type * bogusDeviceType = @{
        deviceTypes[0][MTRAttributePathKey] : @ {
            MTRTypeKey : MTROctetStringValueType,
            MTRValueKey : [@"abc" dataUsingEncoding:NSUTF8StringEncoding],
        },
    };
    XCTestExpectation * bogusDeviceTypesWaitExpectation = [self expectationWithDescription:@"bogusDeviceTypes wait should time out"];
    __auto_type * waiter2 = [device waitForAttributeValues:bogusDeviceType timeout:0.5 queue:queue completion:^(NSError * _Nullable error) {
        XCTAssertNotNil(error);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeTimeout);
        [bogusDeviceTypesWaitExpectation fulfill];
    }];
    XCTAssertNotNil(waiter2);
    [self waitForExpectations:@[ bogusDeviceTypesWaitExpectation ] timeout:kTimeoutInSeconds];

    // Before resubscribe, first test write failure and expected value effects
    NSNumber * testEndpointID = @(1);
    NSNumber * testClusterID = @(8);
    NSNumber * testAttributeID = @(10000); // choose a nonexistent attribute to cause a failure
    XCTestExpectation * expectedValueReportedExpectation = [self expectationWithDescription:@"Expected value reported"];
    XCTestExpectation * expectedValueRemovedExpectation = [self expectationWithDescription:@"Expected value removed"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath);
            if ([attributePath.endpoint isEqualToNumber:testEndpointID] && [attributePath.cluster isEqualToNumber:testClusterID] &&
                [attributePath.attribute isEqualToNumber:testAttributeID]) {
                id data = attributeDict[MTRDataKey];
                if (data) {
                    [expectedValueReportedExpectation fulfill];
                } else {
                    [expectedValueRemovedExpectation fulfill];
                }
            }
        }
    };

    NSDictionary * writeValue = [NSDictionary
        dictionaryWithObjectsAndKeys:@"UnsignedInteger", @"type", [NSNumber numberWithUnsignedInteger:200], @"value", nil];

    // Also test that waitForAttributeValues does not pick up the transition to
    // the expected value.
    XCTestExpectation * nonexistentAttributeValueWaitExpectation = [self expectationWithDescription:@"waiting for a value for an attribute that does not exist should time out"];
    __auto_type * waiter3 = [device waitForAttributeValues:@{
        [MTRAttributePath attributePathWithEndpointID:testEndpointID clusterID:testClusterID attributeID:testAttributeID] : writeValue,
    }
                                                   timeout:0.5
                                                     queue:queue
                                                completion:^(NSError * _Nullable error) {
                                                    XCTAssertNotNil(error);
                                                    XCTAssertEqualObjects(error.domain, MTRErrorDomain);
                                                    XCTAssertEqual(error.code, MTRErrorCodeTimeout);
                                                    [nonexistentAttributeValueWaitExpectation fulfill];
                                                }];
    XCTAssertNotNil(waiter3);

    [device writeAttributeWithEndpointID:testEndpointID
                               clusterID:testClusterID
                             attributeID:testAttributeID
                                   value:writeValue
                   expectedValueInterval:@(20000)
                       timedWriteTimeout:nil];

    // expected value interval is 20s but expect it get reverted immediately as the write fails because it's writing to a
    // nonexistent attribute
    [self waitForExpectations:@[ expectedValueReportedExpectation, expectedValueRemovedExpectation ] timeout:5 enforceOrder:YES];

    // Don't enforce order between the attribute value waiter and the expected value expectations
    // the expected values are driven off an async process that can race the waiter.
    [self waitForExpectations:@[ nonexistentAttributeValueWaitExpectation ] timeout:kTimeoutInSeconds];

    // Get the current OnTime value, to make sure we are writing a different one.
    __auto_type * currentOnTimeValueDictionary = [device readAttributeWithEndpointID:@(1)
                                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                                         attributeID:@(MTRAttributeIDTypeClusterOnOffAttributeOnTimeID)
                                                                              params:nil];
    XCTAssertNotNil(currentOnTimeValueDictionary);
    XCTAssertEqualObjects(currentOnTimeValueDictionary[MTRTypeKey], MTRUnsignedIntegerValueType);
    uint16_t currentOnTimeValue = [currentOnTimeValueDictionary[MTRValueKey] unsignedShortValue];

    // Test if previous value is reported on a write.  Make sure to write a
    // value different from the current one.
    uint16_t testOnTimeValue = currentOnTimeValue > 10 ? currentOnTimeValue - 1 : currentOnTimeValue + 1;
    XCTestExpectation * onTimeWriteSuccess = [self expectationWithDescription:@"OnTime write success"];
    XCTestExpectation * onTimePreviousValue = [self expectationWithDescription:@"OnTime previous value"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * attributeResponseValue in data) {
            MTRAttributePath * path = attributeResponseValue[MTRAttributePathKey];
            if (path.cluster.unsignedIntValue == MTRClusterIDTypeOnOffID && path.attribute.unsignedLongValue == MTRAttributeIDTypeClusterOnOffAttributeOnTimeID) {
                NSDictionary * dataValue = attributeResponseValue[MTRDataKey];
                NSNumber * onTimeValue = dataValue[MTRValueKey];
                if (onTimeValue && (onTimeValue.unsignedIntValue == testOnTimeValue)) {
                    [onTimeWriteSuccess fulfill];
                }

                NSDictionary * previousDataValue = attributeResponseValue[MTRPreviousDataKey];
                NSNumber * previousOnTimeValue = previousDataValue[MTRValueKey];
                if (previousOnTimeValue) {
                    [onTimePreviousValue fulfill];
                }
            }
        }
    };
    __auto_type * writeOnTimeValue = @{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(testOnTimeValue) };

    // Also set up a few attribute value waits to see what happens.
    __auto_type * onTimeValueToWaitFor = @{
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeOnOffID)
                                          attributeID:@(MTRAttributeIDTypeClusterOnOffAttributeOnTimeID)] : writeOnTimeValue,
    };

    XCTestExpectation * waitingForOnTimeValue1Expectation = [self expectationWithDescription:@"OnTime value is now the expected value"];
    __auto_type * waiter4 = [device waitForAttributeValues:onTimeValueToWaitFor timeout:200 queue:queue completion:^(NSError * _Nullable error) {
        XCTAssertNil(error);
        [waitingForOnTimeValue1Expectation fulfill];
    }];
    XCTAssertNotNil(waiter4);

    XCTestExpectation * waitingForOnTimeValue2Expectation = [self expectationWithDescription:@"OnTime value is now the expected value and first device type is the expected value"];
    __auto_type * onTimeAndDeviceTypeValuesToWaitFor = [NSMutableDictionary dictionaryWithDictionary:onTimeValueToWaitFor];
    onTimeAndDeviceTypeValuesToWaitFor[deviceTypes[0][MTRAttributePathKey]] = deviceTypes[0][MTRDataKey];

    __auto_type * waiter5 = [device waitForAttributeValues:onTimeAndDeviceTypeValuesToWaitFor timeout:200 queue:queue completion:^(NSError * _Nullable error) {
        XCTAssertNil(error);
        [waitingForOnTimeValue2Expectation fulfill];
    }];
    XCTAssertNotNil(waiter5);

    XCTestExpectation * waitingForOnTimeValue3Expectation = [self expectationWithDescription:@"OnTime value is now the expected value and first device type is bogus, or we timed out"];
    __auto_type * onTimeAndBogusDeviceTypeValuesToWaitFor = [NSMutableDictionary dictionaryWithDictionary:onTimeValueToWaitFor];
    [onTimeAndBogusDeviceTypeValuesToWaitFor addEntriesFromDictionary:bogusDeviceType];
    __auto_type * waiter6 = [device waitForAttributeValues:onTimeAndBogusDeviceTypeValuesToWaitFor timeout:0.5 queue:queue completion:^(NSError * _Nullable error) {
        XCTAssertNotNil(error);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeTimeout);
        [waitingForOnTimeValue3Expectation fulfill];
    }];
    XCTAssertNotNil(waiter6);

    XCTestExpectation * waitingForOnTimeValue4Expectation = [self expectationWithDescription:@"Waiter should have been canceled"];
    __auto_type * waiter7 = [device waitForAttributeValues:onTimeValueToWaitFor timeout:200 queue:queue completion:^(NSError * _Nullable error) {
        XCTAssertNotNil(error);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeCancelled);
        [waitingForOnTimeValue4Expectation fulfill];
    }];
    XCTAssertNotNil(waiter7);
    [waiter7 cancel];

    XCTestExpectation * waitingForOnTimeValue5Expectation = [self expectationWithDescription:@"Waiter should have been canceled due to being destroyed"];
    @autoreleasepool {
        // To force the waiter created here to die quickly.
        [device waitForAttributeValues:onTimeValueToWaitFor timeout:200 queue:queue completion:^(NSError * _Nullable error) {
            XCTAssertNotNil(error);
            XCTAssertEqualObjects(error.domain, MTRErrorDomain);
            XCTAssertEqual(error.code, MTRErrorCodeCancelled);
            [waitingForOnTimeValue5Expectation fulfill];
        }];
    }

    [device writeAttributeWithEndpointID:@(1)
                               clusterID:@(MTRClusterIDTypeOnOffID)
                             attributeID:@(MTRAttributeIDTypeClusterOnOffAttributeOnTimeID)
                                   value:writeOnTimeValue
                   expectedValueInterval:@(10000)
                       timedWriteTimeout:nil];

    [self waitForExpectations:@[
        onTimeWriteSuccess,
        onTimePreviousValue,
        waitingForOnTimeValue1Expectation,
        waitingForOnTimeValue2Expectation,
        waitingForOnTimeValue3Expectation,
        waitingForOnTimeValue4Expectation,
        waitingForOnTimeValue5Expectation,
    ]
                      timeout:10];

    __auto_type getOnOffValue = ^{
        return [device readAttributeWithEndpointID:@(1)
                                         clusterID:@(MTRClusterIDTypeOnOffID)
                                       attributeID:@(MTRAttributeIDTypeClusterOnOffAttributeOnOffID)
                                            params:nil];
    };
    __auto_type * onOffValue = getOnOffValue();

    [device unitTestClearClusterData];

    // Test that we can still get the value (will get paged in from storage).
    XCTAssertEqualObjects(getOnOffValue(), onOffValue);

    // Test if errors are properly received
    // TODO: We might stop reporting these altogether from MTRDevice, and then
    // this test will need updating.
    __auto_type * readThroughForUnknownAttributesParams = [[MTRReadParams alloc] init];
    readThroughForUnknownAttributesParams.assumeUnknownAttributesReportable = NO;
    XCTestExpectation * attributeReportErrorExpectation = [self expectationWithDescription:@"Attribute read error"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * attributeResponseValue in data) {
            if (attributeResponseValue[MTRErrorKey]) {
                [attributeReportErrorExpectation fulfill];
            }
        }
    };

    // use the nonexistent attribute and expect read error
    [device readAttributeWithEndpointID:testEndpointID clusterID:testClusterID attributeID:testAttributeID params:readThroughForUnknownAttributesParams];
    [self waitForExpectations:@[ attributeReportErrorExpectation ] timeout:10];

    // Resubscription test setup
    XCTestExpectation * subscriptionDroppedExpectation = [self expectationWithDescription:@"Subscription has dropped"];

    delegate.onNotReachable = ^() {
        [subscriptionDroppedExpectation fulfill];
    };
    XCTestExpectation * resubscriptionReachableExpectation =
        [self expectationWithDescription:@"Resubscription has become reachable"];
    delegate.onReachable = ^() {
        [resubscriptionReachableExpectation fulfill];
    };
    XCTestExpectation * resubscriptionGotReportsExpectation = [self expectationWithDescription:@"Resubscription got reports"];
    delegate.onReportEnd = ^() {
        [resubscriptionGotReportsExpectation fulfill];
    };

    // Make sure there are no device configuration changed notifications during this test.
    // There is nothing changing about the server that would lead to those.
    __block BOOL wasOnDeviceConfigurationChangedCallbackCalled = NO;
    delegate.onDeviceConfigurationChanged = ^() {
        wasOnDeviceConfigurationChangedCallbackCalled = YES;
    };

    // reset the onAttributeDataReceived to validate the following resubscribe test
    attributeReportsReceived = 0;
    eventReportsReceived = 0;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        attributeReportsReceived += data.count;
    };

    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * eventReport) {
        eventReportsReceived += eventReport.count;
    };

    // Now trigger another subscription which will cause ours to drop; we should re-subscribe after that.
    MTRBaseDevice * baseDevice = GetConnectedDevice();
    __auto_type params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    params.replaceExistingSubscriptions = YES;
    // Create second subscription which will cancel the first subscription.  We
    // can use a non-existent path here to cut down on the work that gets done.
    [baseDevice subscribeAttributeWithEndpointId:@10000
                                       clusterId:@6
                                     attributeId:@0
                                     minInterval:@(1)
                                     maxInterval:@(2)
                                          params:params
                                     clientQueue:queue
                                   reportHandler:^(id _Nullable values, NSError * _Nullable error) {
                                   }
                         subscriptionEstablished:^() {}];

    [self waitForExpectations:@[ subscriptionDroppedExpectation ] timeout:60];

    // Check that device resets start time on subscription drop
    XCTAssertNil(device.estimatedStartTime);

    [self waitForExpectations:@[ resubscriptionReachableExpectation, resubscriptionGotReportsExpectation ] timeout:60];

    XCTAssertFalse(wasOnDeviceConfigurationChangedCallbackCalled);

    // Now make sure we ignore later tests.  Ideally we would just unsubscribe
    // or remove the delegate, but there's no good way to do that.
    delegate.onReachable = nil;
    delegate.onNotReachable = nil;
    delegate.onAttributeDataReceived = nil;
    delegate.onEventDataReceived = nil;

    // Make sure we got no updated reports (because we had a cluster state cache
    // with data versions) during the resubscribe.
    XCTAssertEqual(attributeReportsReceived, 0);
    XCTAssertEqual(eventReportsReceived, 0);
}

- (void)test018_SubscriptionErrorWhenNotResubscribing
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    XCTestExpectation * firstSubscribeExpectation = [self expectationWithDescription:@"First subscription complete"];
    XCTestExpectation * errorExpectation = [self expectationWithDescription:@"First subscription errored out"];

    // Subscribe
    MTRSubscribeParams * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    params.replaceExistingSubscriptions = NO; // Not strictly needed, but checking that doing this does not
    // affect this subscription erroring out correctly.
    __block BOOL subscriptionEstablished = NO;
    [device subscribeToAttributesWithEndpointID:@1
        clusterID:@6
        attributeID:@0
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            if (subscriptionEstablished) {
                // We should only get an error here.
                XCTAssertNil(values);
                XCTAssertNotNil(error);
                [errorExpectation fulfill];
            } else {
                XCTAssertNotNil(values);
                XCTAssertNil(error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe attribute: OnOff established");
            XCTAssertFalse(subscriptionEstablished);
            subscriptionEstablished = YES;
            [firstSubscribeExpectation fulfill];
        }];

    // Wait till establishment
    [self waitForExpectations:@[ firstSubscribeExpectation ] timeout:kTimeoutInSeconds];

    // Create second subscription which will cancel the first subscription.  We
    // can use a non-existent path here to cut down on the work that gets done.
    params.replaceExistingSubscriptions = YES;
    [device subscribeAttributeWithEndpointId:@10000
                                   clusterId:@6
                                 attributeId:@0
                                 minInterval:@(1)
                                 maxInterval:@(2)
                                      params:params
                                 clientQueue:queue
                               reportHandler:^(id _Nullable values, NSError * _Nullable error) {
                               }
                     subscriptionEstablished:^() {}];
    [self waitForExpectations:@[ errorExpectation ] timeout:60];
}

- (void)test019_MTRDeviceMultipleCommands
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * opcredsCluster = [[MTRClusterOperationalCredentials alloc] initWithDevice:device endpointID:@(0) queue:queue];
    __auto_type * onOffCluster = [[MTRClusterOnOff alloc] initWithDevice:device endpointID:@(1) queue:queue];
    __auto_type * badOnOffCluster = [[MTRClusterOnOff alloc] initWithDevice:device endpointID:@(0) queue:queue];

    // Ensure our existing fabric label is not "Test".  This uses a "base"
    // cluster to ensure read-through to the other side.
    __auto_type * baseOpCredsCluster = [[MTRBaseClusterOperationalCredentials alloc] initWithDevice:GetConnectedDevice() endpointID:@(0) queue:queue];
    XCTestExpectation * readFabricLabelExpectation = [self expectationWithDescription:@"Read fabric label first time"];
    [baseOpCredsCluster readAttributeFabricsWithParams:nil completion:^(NSArray * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(value);
        XCTAssertEqual(value.count, 1);
        MTROperationalCredentialsClusterFabricDescriptorStruct * entry = value[0];
        XCTAssertNotEqualObjects(entry.label, @"Test");
        [readFabricLabelExpectation fulfill];
    }];

    XCTestExpectation * readFabricIndexExpectation = [self expectationWithDescription:@"Read current fabric index"];
    __block NSNumber * currentFabricIndex;
    [baseOpCredsCluster readAttributeCurrentFabricIndexWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(value);
        currentFabricIndex = value;
        [readFabricIndexExpectation fulfill];
    }];

    [self waitForExpectations:@[ readFabricLabelExpectation, readFabricIndexExpectation ] timeout:kTimeoutInSeconds];

    XCTestExpectation * onExpectation = [self expectationWithDescription:@"On command executed"];
    [onOffCluster onWithParams:nil
                expectedValues:nil
         expectedValueInterval:nil
                    completion:^(NSError * _Nullable error) {
                        XCTAssertNil(error);
                        [onExpectation fulfill];
                    }];

    XCTestExpectation * offFailedExpectation = [self expectationWithDescription:@"Off command failed"];
    [badOnOffCluster offWithParams:nil
                    expectedValues:nil
             expectedValueInterval:nil
                        completion:^(NSError * _Nullable error) {
                            XCTAssertNotNil(error);
                            [offFailedExpectation fulfill];
                        }];

    XCTestExpectation * updateLabelExpectation = [self expectationWithDescription:@"Fabric label updated"];
    __auto_type * params = [[MTROperationalCredentialsClusterUpdateFabricLabelParams alloc] init];
    params.label = @("Test");
    [opcredsCluster updateFabricLabelWithParams:params
                                 expectedValues:nil
                          expectedValueInterval:nil
                                     completion:^(MTROperationalCredentialsClusterNOCResponseParams * _Nullable data,
                                         NSError * _Nullable error) {
                                         XCTAssertNil(error);
                                         XCTAssertNotNil(data);
                                         XCTAssertEqualObjects(data.statusCode, @(0));
                                         XCTAssertNotNil(data.fabricIndex);
                                         XCTAssertEqualObjects(data.fabricIndex, currentFabricIndex);
                                         [updateLabelExpectation fulfill];
                                     }];

    XCTestExpectation * offExpectation = [self expectationWithDescription:@"Off command executed"];
    // Send this one via MTRDevice, to test that codepath.
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeOnOffID)
                              commandID:@(MTRCommandIDTypeClusterOnOffCommandOffID)
                          commandFields:nil
                         expectedValues:nil
                  expectedValueInterval:nil
                                  queue:queue
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 XCTAssertNil(error);
                                 [offExpectation fulfill];
                             }];

    XCTestExpectation * onFailedExpectation = [self expectationWithDescription:@"On command failed"];
    [badOnOffCluster onWithParams:nil
                   expectedValues:nil
            expectedValueInterval:nil
                       completion:^(NSError * _Nullable error) {
                           XCTAssertNotNil(error);
                           [onFailedExpectation fulfill];
                       }];

    XCTestExpectation * updateLabelFailedExpectation = [self expectationWithDescription:@"Fabric label update failed"];
    params.label = @("12345678901234567890123445678901234567890"); // Too long
    [opcredsCluster updateFabricLabelWithParams:params
                                 expectedValues:nil
                          expectedValueInterval:nil
                                     completion:^(MTROperationalCredentialsClusterNOCResponseParams * _Nullable data,
                                         NSError * _Nullable error) {
                                         XCTAssertNotNil(error);
                                         XCTAssertNil(data);
                                         [updateLabelFailedExpectation fulfill];
                                     }];

    [self waitForExpectations:@[
        onExpectation, offFailedExpectation, updateLabelExpectation, offExpectation, onFailedExpectation,
        updateLabelFailedExpectation
    ]
                      timeout:60
                 enforceOrder:YES];

    // Now make sure our fabric label got updated.
    readFabricLabelExpectation = [self expectationWithDescription:@"Read fabric label second time"];
    [baseOpCredsCluster readAttributeFabricsWithParams:nil completion:^(NSArray * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(value);
        XCTAssertEqual(value.count, 1);
        MTROperationalCredentialsClusterFabricDescriptorStruct * entry = value[0];
        XCTAssertEqualObjects(entry.label, @"Test");
        [readFabricLabelExpectation fulfill];
    }];

    [self waitForExpectations:@[ readFabricLabelExpectation ] timeout:kTimeoutInSeconds];

    // Now test doing the UpdateFabricLabel command but directly via the
    // MTRDevice API.
    XCTestExpectation * updateLabelExpectation2 = [self expectationWithDescription:@"Fabric label updated a second time"];
    // IMPORTANT: commandFields here uses hardcoded strings, not MTR* constants
    // for the strings, to check for places that are doing string equality wrong.
    __auto_type * commandFields = @{
        @"type" : @"Structure",
        @"value" : @[
            @{
                @"contextTag" : @0,
                @"data" : @ {
                    @"type" : @"UTF8String",
                    @"value" : @"Test2",
                },
            },
        ],
    };

    [device invokeCommandWithEndpointID:@(0)
                              clusterID:@(MTRClusterIDTypeOperationalCredentialsID)
                              commandID:@(MTRCommandIDTypeClusterOperationalCredentialsCommandUpdateFabricLabelID)
                          commandFields:commandFields
                         expectedValues:nil
                  expectedValueInterval:nil
                                  queue:queue
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 XCTAssertNil(error);
                                 [updateLabelExpectation2 fulfill];
                             }];

    [self waitForExpectations:@[ updateLabelExpectation2 ] timeout:kTimeoutInSeconds];

    // And again, make sure our fabric label got updated.
    readFabricLabelExpectation = [self expectationWithDescription:@"Read fabric label third time"];
    [baseOpCredsCluster readAttributeFabricsWithParams:nil completion:^(NSArray * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(value);
        XCTAssertEqual(value.count, 1);
        MTROperationalCredentialsClusterFabricDescriptorStruct * entry = value[0];
        XCTAssertEqualObjects(entry.label, @"Test2");
        [readFabricLabelExpectation fulfill];
    }];

    [self waitForExpectations:@[ readFabricLabelExpectation ] timeout:kTimeoutInSeconds];
}

// Tests that a failed invoke removes its expected values before it calls its completion, so the completion sees the
// attribute's cached value rather than the failed invoke's expected value.
- (void)test019b_FailedInvokeRemovesExpectedValuesBeforeCompletion
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    // The delegate and the completion share one serial queue, so they run in the order they were dispatched.
    dispatch_queue_t queue = dispatch_queue_create("test019b", DISPATCH_QUEUE_SERIAL);

    // No endpoint 0xFFFE on the device, so the invoke fails.
    NSNumber * endpointID = @(0xFFFE);
    __auto_type * expectedPath = [MTRAttributePath attributePathWithEndpointID:endpointID
                                                                     clusterID:@(MTRClusterIDTypeOnOffID)
                                                                   attributeID:@(MTRAttributeIDTypeClusterOnOffAttributeOnOffID)];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;

    __block BOOL expectedValueRemoved = NO;
    XCTestExpectation * expectedValueReported = [self expectationWithDescription:@"expected value reported"];
    XCTestExpectation * expectedValueRemovedReported = [self expectationWithDescription:@"expected value removal reported"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * item in data) {
            if (![item[MTRAttributePathKey] isEqual:expectedPath]) {
                continue;
            }
            if (item[MTRDataKey]) {
                [expectedValueReported fulfill];
            } else {
                expectedValueRemoved = YES;
                [expectedValueRemovedReported fulfill];
            }
        }
    };
    [device setDelegate:delegate queue:queue];

    XCTestExpectation * invokeCompleted = [self expectationWithDescription:@"invoke completed"];
    [device invokeCommandWithEndpointID:endpointID
                              clusterID:@(MTRClusterIDTypeOnOffID)
                              commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)
                          commandFields:@{ MTRTypeKey : MTRStructureValueType, MTRValueKey : @[] }
                         expectedValues:@[ @{
                             MTRAttributePathKey : expectedPath,
                             MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) },
                         } ]
                  expectedValueInterval:@(60000)
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 XCTAssertNotNil(error);
                                 XCTAssertTrue(expectedValueRemoved, @"completion ran before the expected value was removed");
                                 [invokeCompleted fulfill];
                             }];

    [self waitForExpectations:@[ expectedValueReported, expectedValueRemovedReported, invokeCompleted ]
                      timeout:kTimeoutInSeconds
                 enforceOrder:YES];

    [device removeDelegate:delegate];
}

// Tests that removing an expected value that equals the cached value removes it, so a later report that changes the
// cached value is delivered rather than filtered as "expected value still present".
- (void)test019c_RemovingExpectedValueEqualToCacheStopsFilteringReports
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device setDelegate:delegate queue:queue];

    __auto_type * expectedPath = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) attributeID:@(0)];

    XCTestExpectation * primed = [self expectationWithDescription:@"priming report end"];
    delegate.onReportEnd = ^{
        [primed fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:1 dataVersion:1 changedAttributeIndex:NSNotFound] fromSubscription:YES];
    [self waitForExpectations:@[ primed ] timeout:kTimeoutInSeconds];

    // The expected value equals the cached value, so neither setting nor removing it reports anything.
    uint64_t expectedValueID = 0;
    [device setExpectedValues:@[ @{
        MTRAttributePathKey : expectedPath,
        MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(0) },
    } ]
        expectedValueInterval:@(60000)
              expectedValueID:&expectedValueID];
    [self addTeardownBlock:^{
        [device removeExpectedValuesForAttributePaths:@[ expectedPath ] expectedValueID:expectedValueID];
    }];
    [device removeExpectedValuesForAttributePaths:@[ expectedPath ] expectedValueID:expectedValueID];

    __block id reportedValue = nil;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * item in data) {
            if ([item[MTRAttributePathKey] isEqual:expectedPath]) {
                reportedValue = item[MTRDataKey][MTRValueKey];
            }
        }
    };
    XCTestExpectation * changedEnd = [self expectationWithDescription:@"changed report end"];
    delegate.onReportEnd = ^{
        [changedEnd fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:1 dataVersion:2 changedAttributeIndex:0] fromSubscription:YES];
    [self waitForExpectations:@[ changedEnd ] timeout:kTimeoutInSeconds];

    XCTAssertEqualObjects(reportedValue, @(1000), @"the removed expected value still filtered the report");

    [device removeDelegate:delegate];
}

- (void)test020_ReadMultipleAttributes
{
    XCTestExpectation * expectation =
        [self expectationWithDescription:@"read Multiple Attributes (Descriptor, Basic Information Cluster) for all endpoints"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Get the list of endpoints from the device.  Endpoint 0 we have to add explicitly, since it's
    // not in its own PartsList.
    XCTestExpectation * descriptorReadExpectation = [self expectationWithDescription:@"read PartsList from endpoint 0"];
    __auto_type * descriptorCluster = [[MTRBaseClusterDescriptor alloc] initWithDevice:device endpointID:@(0) queue:queue];
    __block NSMutableArray<NSNumber *> * endpointList = [NSMutableArray arrayWithObject:@0];
    [descriptorCluster readAttributePartsListWithCompletion:^(NSArray<NSNumber *> * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(value);
        [endpointList addObjectsFromArray:value];
        [descriptorReadExpectation fulfill];
    }];

    [self waitForExpectations:@[ descriptorReadExpectation ] timeout:kTimeoutInSeconds];

    NSArray<MTRAttributeRequestPath *> * attributePaths = @[
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@0],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@1],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@2],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@3],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@4],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@5],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@6],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@7]
    ];

    NSArray<MTREventRequestPath *> * eventPaths = @[ [MTREventRequestPath requestPathWithEndpointID:nil clusterID:@40 eventID:@0] ];

    [device readAttributePaths:attributePaths
                    eventPaths:eventPaths
                        params:nil
                         queue:queue
                    completion:^(id _Nullable values, NSError * _Nullable error) {
                        NSLog(@"read attribute: DeviceType values: %@, error: %@", values, error);

                        XCTAssertNil(error);

                        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                        NSArray * resultArray = values;
                        size_t attributeResultCount = 0;
                        size_t eventResultCount = 0;
                        for (NSDictionary * result in resultArray) {
                            if ([result objectForKey:@"eventPath"]) {
                                ++eventResultCount;

                                __auto_type * report = [[MTREventReport alloc] initWithResponseValue:result error:nil];
                                XCTAssertNotNil(report);
                                XCTAssertNotNil(report.path);
                                XCTAssertEqualObjects(report.path.endpoint, @(0));
                                XCTAssertEqualObjects(report.path.cluster, @(40));
                                XCTAssertEqualObjects(report.path.event, @(0));
                                XCTAssertNotNil(report.eventNumber);
                                XCTAssertEqualObjects(report.priority, @(MTREventPriorityCritical));
                                XCTAssertEqual(report.eventTimeType, MTREventTimeTypeTimestampDate);
                                XCTAssertNotNil(report.timestampDate);
                                XCTAssertNotNil(report.value);
                                XCTAssertTrue([report.value isKindOfClass:[MTRBasicInformationClusterStartUpEvent class]]);
                                XCTAssertNil(report.error);

                                MTREventPath * path = result[@"eventPath"];
                                XCTAssertEqualObjects(path.endpoint, @0);
                                XCTAssertEqualObjects(path.cluster, @40);
                                XCTAssertEqualObjects(path.event, @0);
                                XCTAssertNil(result[@"error"]);

                                XCTAssertNotNil(result[@"data"]);
                                XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);

                                XCTAssertNotNil(result[@"eventNumber"]);
                                XCTAssertTrue([result[@"eventNumber"] isKindOfClass:[NSNumber class]]);

                                XCTAssertNotNil(result[@"eventPriority"]);
                                XCTAssertTrue([result[@"eventPriority"] isKindOfClass:[NSNumber class]]);
                                XCTAssertEqualObjects(result[@"eventPriority"], @(MTREventPriorityCritical));

                                XCTAssertNotNil(result[@"eventTimeType"]);
                                XCTAssertTrue([result[@"eventTimeType"] isKindOfClass:[NSNumber class]]);

                                XCTAssertTrue(result[@"eventSystemUpTime"] != nil || result[@"eventTimestampDate"] != nil);
                                if (result[@"eventSystemUpTime"] != nil) {
                                    XCTAssertTrue([result[@"eventSystemUpTime"] isKindOfClass:[NSNumber class]]);
                                } else {
                                    XCTAssertTrue([result[@"eventTimestampDate"] isKindOfClass:[NSDate class]]);
                                }
                            } else if ([result objectForKey:@"attributePath"]) {
                                ++attributeResultCount;

                                __auto_type * report = [[MTRAttributeReport alloc] initWithResponseValue:result error:nil];
                                XCTAssertNotNil(report);
                                XCTAssertNil(report.error);
                                XCTAssertNotNil(report.value);
                                switch ([report.path.attribute unsignedLongValue]) {
                                case 0:
                                    XCTAssertEqualObjects(report.path.cluster, @29);
                                    XCTAssertTrue([report.value isKindOfClass:[NSArray class]]);
                                    for (id entry in report.value) {
                                        XCTAssertTrue([entry isKindOfClass:[MTRDescriptorClusterDeviceTypeStruct class]]);
                                    }
                                    break;
                                case 1:
                                    XCTAssertEqualObjects(report.path.cluster, @29);
                                    XCTAssertTrue([report.value isKindOfClass:[NSArray class]]);
                                    for (id entry in report.value) {
                                        XCTAssertTrue([entry isKindOfClass:[NSNumber class]]);
                                    }
                                    break;
                                case 2:
                                    XCTAssertEqualObjects(report.path.cluster, @29);
                                    XCTAssertTrue([report.value isKindOfClass:[NSArray class]]);
                                    for (id entry in report.value) {
                                        XCTAssertTrue([entry isKindOfClass:[NSNumber class]]);
                                    }
                                    break;
                                case 3:
                                    XCTAssertEqualObjects(report.path.cluster, @29);
                                    XCTAssertTrue([report.value isKindOfClass:[NSArray class]]);
                                    for (id entry in report.value) {
                                        XCTAssertTrue([entry isKindOfClass:[NSNumber class]]);
                                    }
                                    break;
                                case 4:
                                    XCTAssertEqualObjects(report.path.cluster, @40);
                                    XCTAssertEqualObjects(report.path.endpoint, @0);
                                    XCTAssertTrue([report.value isKindOfClass:[NSNumber class]]);
                                    break;
                                case 5:
                                    XCTAssertEqualObjects(report.path.cluster, @40);
                                    XCTAssertEqualObjects(report.path.endpoint, @0);
                                    XCTAssertTrue([report.value isKindOfClass:[NSString class]]);
                                    break;
                                case 6:
                                    XCTAssertEqualObjects(report.path.cluster, @40);
                                    XCTAssertEqualObjects(report.path.endpoint, @0);
                                    XCTAssertTrue([report.value isKindOfClass:[NSString class]]);
                                    break;
                                case 7:
                                    XCTAssertEqualObjects(report.path.cluster, @40);
                                    XCTAssertEqualObjects(report.path.endpoint, @0);
                                    XCTAssertTrue([report.value isKindOfClass:[NSNumber class]]);
                                    break;
                                }

                                MTRAttributePath * path = result[@"attributePath"];
                                if ([path.attribute unsignedIntegerValue] < 4) {
                                    XCTAssertEqualObjects(path.cluster, @29);
                                    XCTAssertTrue([endpointList containsObject:path.endpoint]);
                                } else {
                                    XCTAssertEqualObjects(path.cluster, @40);
                                    XCTAssertEqualObjects(path.endpoint, @0);
                                }
                                XCTAssertNotNil(result[@"data"]);
                                XCTAssertNil(result[@"error"]);
                                XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
                            } else {
                                XCTFail("Unexpected result dictionary %@", result);
                            }
                        }
                        // We have a descriptor on each endpoint, so that's 4 results per endpoint,
                        // and we only have Basic Information on endpoint 0, so that's 4 more
                        // results.
                        XCTAssertEqual(attributeResultCount, endpointList.count * 4 + 4);
                        XCTAssertEqual(eventResultCount, [eventPaths count]);

                        [expectation fulfill];
                    }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test021_ReadMultipleWildcardPathsIncludeUnsupportedAttribute
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Read the PartList of descriptor on endpoint 0 to find out how many endpoints there are.
    XCTestExpectation * descriptorReadExpectation = [self expectationWithDescription:@"read PartsList from endpoint 0"];
    __auto_type * descriptorCluster = [[MTRBaseClusterDescriptor alloc] initWithDevice:device endpointID:@(0) queue:queue];
    __block NSMutableArray<NSNumber *> * endpointList = [NSMutableArray arrayWithObject:@0];
    [descriptorCluster readAttributePartsListWithCompletion:^(NSArray<NSNumber *> * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(value);
        [endpointList addObjectsFromArray:value];
        [descriptorReadExpectation fulfill];
    }];

    [self waitForExpectations:@[ descriptorReadExpectation ] timeout:kTimeoutInSeconds];

    XCTestExpectation * expectation =
        [self expectationWithDescription:@"read Basic Information Cluster's attributes and include 1 unsupported attribute"];

    NSNumber * failAttributeID = @10000;

    NSArray<MTRAttributeRequestPath *> * attributePaths = @[
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@0],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@1],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@2],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:@3],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@29 attributeID:failAttributeID], // Fail Case
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@4],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@5],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@6],
        [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@40 attributeID:@7]
    ];

    [device readAttributePaths:attributePaths
                    eventPaths:nil
                        params:nil
                         queue:queue
                    completion:^(id _Nullable values, NSError * _Nullable error) {
                        NSLog(@"read attribute: DeviceType values: %@, error: %@", values, error);

                        XCTAssertNil(error);

                        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                        NSArray * resultArray = values;
                        // We have a descriptor on each endpoint, so that's 4 results per endpoint,
                        // and we only have Basic Information on endpoint 0, so that's 4 more
                        // results.  Note that there are no results for failAttributeID, because we
                        // used a wildcard path and hence it got ignored.
                        XCTAssertEqual(resultArray.count, endpointList.count * 4 + 4);

                        for (NSDictionary * result in resultArray) {
                            MTRAttributePath * path = result[@"attributePath"];
                            if ([path.attribute unsignedIntegerValue] < 4) {
                                XCTAssertEqualObjects(path.cluster, @29);
                                XCTAssertTrue([endpointList containsObject:path.endpoint]);
                            } else {
                                XCTAssertEqualObjects(path.cluster, @40);
                                XCTAssertEqualObjects(path.endpoint, @0);
                            }

                            XCTAssertNotNil(result[@"data"]);
                            XCTAssertNil(result[@"error"]);
                            XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
                        }

                        [expectation fulfill];
                    }];

    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)test022_ReadMultipleConcretePathsIncludeUnsupportedAttribute
{
    XCTestExpectation * expectation =
        [self expectationWithDescription:@"read Basic Information Cluster's attributes and include 1 unsupported attribute"];

    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSNumber * failAttributeID = @10000;

    NSArray<MTRAttributeRequestPath *> * attributePaths = @[
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@29 attributeID:@0],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@29 attributeID:@1],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@29 attributeID:@2],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@29 attributeID:@3],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@29 attributeID:failAttributeID], // Fail Case
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@40 attributeID:@4],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@40 attributeID:@5],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@40 attributeID:@6],
        [MTRAttributeRequestPath requestPathWithEndpointID:@0 clusterID:@40 attributeID:@7]
    ];

    [device readAttributePaths:attributePaths
                    eventPaths:nil
                        params:nil
                         queue:queue
                    completion:^(id _Nullable values, NSError * _Nullable error) {
                        NSLog(@"read attribute: DeviceType values: %@, error: %@", values, error);

                        XCTAssertNil(error);

                        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                        NSArray * resultArray = values;
                        XCTAssertEqual(resultArray.count, attributePaths.count);

                        for (NSDictionary * result in resultArray) {
                            MTRAttributePath * path = result[@"attributePath"];
                            XCTAssertEqualObjects(path.endpoint, @0);
                            if ([path.attribute unsignedIntegerValue] < 4 || [path.attribute isEqualToNumber:failAttributeID]) {
                                XCTAssertEqualObjects(path.cluster, @29);
                            } else {
                                XCTAssertEqualObjects(path.cluster, @40);
                            }

                            if ([path.attribute isEqualToNumber:failAttributeID]) {
                                XCTAssertNil(result[@"data"]);
                                XCTAssertNotNil(result[@"error"]);
                                XCTAssertTrue([MTRErrorTestUtils error:result[@"error"] isInteractionModelError:MTRInteractionErrorCodeUnsupportedAttribute]);
                            } else {
                                XCTAssertNotNil(result[@"data"]);
                                XCTAssertNil(result[@"error"]);
                                XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
                            }
                        }

                        [expectation fulfill];
                    }];

    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];
}

- (void)test023_SubscribeMultipleAttributes
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Subscribe
    XCTestExpectation * expectation = [self expectationWithDescription:@"subscribe OnOff attribute"];
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;

    NSNumber * failClusterId = @5678;
    NSNumber * failEndpointId = @1000;

    NSArray<MTRAttributeRequestPath *> * attributePaths = @[
        [MTRAttributeRequestPath requestPathWithEndpointID:@1 clusterID:@6 attributeID:@0],
        [MTRAttributeRequestPath requestPathWithEndpointID:@1 clusterID:failClusterId attributeID:@1],
    ];

    NSArray<MTREventRequestPath *> * eventPaths = @[ [MTREventRequestPath requestPathWithEndpointID:failEndpointId
                                                                                          clusterID:@40
                                                                                            eventID:@0] ];

    XCTestExpectation * onOffReportExpectation = [self expectationWithDescription:@"report OnOff attribute"];
    XCTestExpectation * attributeErrorReportExpectation = [self expectationWithDescription:@"report nonexistent attribute"];
    XCTestExpectation * eventErrorReportExpectation = [self expectationWithDescription:@"report nonexistent event"];
    globalReportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);

        for (NSDictionary * result in values) {
            if (result[@"attributePath"] != nil) {
                MTRAttributePath * path = result[@"attributePath"];

                if ([path.attribute isEqualToNumber:@0]) {
                    XCTAssertEqualObjects(path.endpoint, @1);
                    XCTAssertEqualObjects(path.cluster, @6);
                    XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
                    XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Boolean"]);
                    XCTAssertEqualObjects(result[@"data"][@"value"], @NO);
                    [onOffReportExpectation fulfill];
                } else if ([path.attribute isEqualToNumber:@1]) {
                    XCTAssertEqualObjects(path.endpoint, @1);
                    XCTAssertEqualObjects(path.cluster, failClusterId);
                    XCTAssertNil(result[@"data"]);
                    XCTAssertNotNil(result[@"error"]);
                    XCTAssertTrue([MTRErrorTestUtils error:result[@"error"] isInteractionModelError:MTRInteractionErrorCodeUnsupportedCluster]);
                    [attributeErrorReportExpectation fulfill];
                } else {
                    XCTFail("Unexpected attribute value");
                }
            } else if (result[@"eventPath"] != nil) {
                MTREventPath * path = result[@"eventPath"];
                XCTAssertEqualObjects(path.endpoint, failEndpointId);
                XCTAssertEqualObjects(path.cluster, @40);
                XCTAssertEqualObjects(path.event, @0);
                XCTAssertNil(result[@"data"]);
                XCTAssertNotNil(result[@"error"]);
                XCTAssertTrue([MTRErrorTestUtils error:result[@"error"] isInteractionModelError:MTRInteractionErrorCodeUnsupportedEndpoint]);
                [eventErrorReportExpectation fulfill];
            } else {
                XCTFail("Unexpected result dictionary");
            }
        }
    };

    [device subscribeToAttributePaths:attributePaths
        eventPaths:eventPaths
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            NSLog(@"report attributes: values: %@, error: %@", values, error);

            if (globalReportHandler) {
                __auto_type callback = globalReportHandler;
                callback(values, error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe attribute");
            [expectation fulfill];
        }
        resubscriptionScheduled:nil];

    // Wait till establishment
    [self waitForExpectations:@[ onOffReportExpectation, attributeErrorReportExpectation, eventErrorReportExpectation, expectation ]
                      timeout:kTimeoutInSeconds];

    // Set up expectation for report
    XCTestExpectation * reportExpectation = [self expectationWithDescription:@"report received"];
    globalReportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);

        for (NSDictionary * result in values) {
            // Note: we will get updates for our event subscription too, each time
            // with errors.
            if (result[@"eventPath"] != nil) {
                continue;
            }

            MTRAttributePath * path = result[@"attributePath"];
            XCTAssertNotNil(path);

            // We will only be getting incremental attribute reports for the OnOff attribute.
            XCTAssertEqualObjects(path.endpoint, @1);
            XCTAssertEqualObjects(path.cluster, @6);
            XCTAssertEqualObjects(path.attribute, @0);

            XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
            XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Boolean"]);
            if ([result[@"data"][@"value"] boolValue] == YES) {
                [reportExpectation fulfill];
                globalReportHandler = nil;
            }
        }
    };

    // Send commands to trigger attribute change
    XCTestExpectation * commandExpectation = [self expectationWithDescription:@"command responded"];
    NSDictionary * fields = @{ @"type" : @"Structure", @"value" : [NSArray array] };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@1
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     XCTAssertEqual(resultArray.count, 1);
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqualObjects(path.endpoint, @1);
                                         XCTAssertEqualObjects(path.cluster, @6);
                                         XCTAssertEqualObjects(path.command, @1);
                                         XCTAssertNil(result[@"error"]);
                                         // This command just has a status response.
                                         XCTAssertNil(result[@"value"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                                 [commandExpectation fulfill];
                             }];

    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];

    // Set up expectation for 2nd report
    reportExpectation = [self expectationWithDescription:@"receive OnOff attribute report"];
    globalReportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);

        for (NSDictionary * result in values) {
            // Note: we will get updates for our event subscription too, each time
            // with errors.
            if (result[@"eventPath"] != nil) {
                continue;
            }

            MTRAttributePath * path = result[@"attributePath"];
            XCTAssertNotNil(path);

            XCTAssertEqualObjects(path.endpoint, @1);
            XCTAssertEqualObjects(path.cluster, @6);
            XCTAssertEqualObjects(path.attribute, @0);
            XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
            XCTAssertTrue([result[@"data"][@"type"] isEqualToString:@"Boolean"]);
            if ([result[@"data"][@"value"] boolValue] == NO) {
                [reportExpectation fulfill];
                globalReportHandler = nil;
            }
        }
    };

    // Send command to trigger attribute change
    fields = [NSDictionary dictionaryWithObjectsAndKeys:@"Structure", @"type", [NSArray array], @"value", nil];
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@0
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqualObjects(path.endpoint, @1);
                                         XCTAssertEqualObjects(path.cluster, @6);
                                         XCTAssertEqualObjects(path.command, @0);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                             }];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];

    expectation = [self expectationWithDescription:@"Report handler deregistered"];
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       [expectation fulfill];
                                   }];
    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)test024_SubscribeMultipleAttributesAllErrors
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Subscribe
    XCTestExpectation * errorExpectation = [self expectationWithDescription:@"subscribe failure"];
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;

    NSNumber * failClusterId = @5678;
    NSNumber * failEndpointId = @1000;

    // All the paths are invalid, so we will just get an INVALID_ACTION error.
    NSArray<MTRAttributeRequestPath *> * attributePaths = @[
        [MTRAttributeRequestPath requestPathWithEndpointID:failEndpointId clusterID:@6 attributeID:@0],
        [MTRAttributeRequestPath requestPathWithEndpointID:@1 clusterID:failClusterId attributeID:@1],
    ];

    [device subscribeToAttributePaths:attributePaths
        eventPaths:nil
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            XCTAssertNotNil(error);
            XCTAssertTrue([MTRErrorTestUtils error:error isInteractionModelError:MTRInteractionErrorCodeInvalidAction]);
            XCTAssertNil(values);
            [errorExpectation fulfill];
        }
        subscriptionEstablished:^{
            XCTFail("This subscription should never be established");
        }
        resubscriptionScheduled:nil];

    [self waitForExpectations:@[ errorExpectation ] timeout:kTimeoutInSeconds];
}

- (void)test025_SubscribeMultipleEvents
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Subscribe
    XCTestExpectation * expectation = [self expectationWithDescription:@"subscribe multiple events"];
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;

    NSArray<MTREventRequestPath *> * eventPaths = @[
        // Startup event.
        [MTREventRequestPath requestPathWithEndpointID:@0 clusterID:@40 eventID:@0],
        // Shutdown event.
        [MTREventRequestPath requestPathWithEndpointID:@0 clusterID:@40 eventID:@1],
    ];

    XCTestExpectation * startupEventExpectation = [self expectationWithDescription:@"report startup event"];
    __block __auto_type reportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);

        for (NSDictionary * result in values) {
            XCTAssertNotNil(result[@"eventPath"]);

            MTREventPath * path = result[@"eventPath"];
            // We only expect to see a Startup event here.
            XCTAssertEqualObjects(path.endpoint, @0);
            XCTAssertEqualObjects(path.cluster, @40);
            XCTAssertEqualObjects(path.event, @0);

            XCTAssertNil(result[@"error"]);

            XCTAssertNotNil(result[@"data"]);
            XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);

            XCTAssertNotNil(result[@"eventNumber"]);
            XCTAssertTrue([result[@"eventNumber"] isKindOfClass:[NSNumber class]]);

            XCTAssertNotNil(result[@"eventPriority"]);
            XCTAssertTrue([result[@"eventPriority"] isKindOfClass:[NSNumber class]]);
            XCTAssertEqualObjects(result[@"eventPriority"], @(MTREventPriorityCritical));

            XCTAssertNotNil(result[@"eventTimeType"]);
            XCTAssertTrue([result[@"eventTimeType"] isKindOfClass:[NSNumber class]]);

            XCTAssertTrue(result[@"eventSystemUpTime"] != nil || result[@"eventTimestampDate"] != nil);
            if (result[@"eventSystemUpTime"] != nil) {
                XCTAssertTrue([result[@"eventSystemUpTime"] isKindOfClass:[NSNumber class]]);
            } else {
                XCTAssertTrue([result[@"eventTimestampDate"] isKindOfClass:[NSDate class]]);
            }

            [startupEventExpectation fulfill];
        }
    };

    [device subscribeToAttributePaths:nil
        eventPaths:eventPaths
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            if (reportHandler != nil) {
                reportHandler(values, error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe complete");
            [expectation fulfill];
        }
        resubscriptionScheduled:nil];

    // Wait till establishment
    [self waitForExpectations:@[ startupEventExpectation, expectation ] timeout:kTimeoutInSeconds];

    // Null out reportHandler, so we don't notify it when the
    // subscription tears down.
    reportHandler = nil;
}

- (void)test026_LocationAttribute
{
    __auto_type * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();

    XCTestExpectation * expectation = [self expectationWithDescription:@"read Basic Information Location attribute"];

    __auto_type * cluster = [[MTRBaseClusterBasicInformation alloc] initWithDevice:device endpointID:@(0) queue:queue];
    [cluster readAttributeLocationWithCompletion:^(NSString * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);

        // Matches what we passed in during commissioning.
        XCTAssertEqualObjects(value, @"au");
        [expectation fulfill];
    }];

    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)test027_AttestationChallenge
{
    // Check that we have an attestation challenge result in
    // MTROperationalCredentialsClusterAttestationResponseParams.
    dispatch_queue_t queue = dispatch_get_main_queue();

    // We don't care about our nonce being random here, so just all-0 is fine.
    __auto_type * nonce = [[NSMutableData alloc] initWithLength:32];
    __auto_type * params = [[MTROperationalCredentialsClusterAttestationRequestParams alloc] init];
    params.attestationNonce = nonce;

    __auto_type * baseDevice = GetConnectedDevice();
    __auto_type * baseCluster = [[MTRBaseClusterOperationalCredentials alloc] initWithDevice:baseDevice endpointID:@(0) queue:queue];
    XCTestExpectation * attestationRequestedViaBaseCluster = [self expectationWithDescription:@"Invoked AttestationRequest via base cluster"];
    [baseCluster attestationRequestWithParams:params completion:^(MTROperationalCredentialsClusterAttestationResponseParams * _Nullable data, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(data);
        XCTAssertNotNil(data.attestationChallenge);
        [attestationRequestedViaBaseCluster fulfill];
    }];

    [self waitForExpectations:@[ attestationRequestedViaBaseCluster ] timeout:kTimeoutInSeconds];

    __auto_type * requestFields = @{
        MTRTypeKey : MTRStructureValueType,
        MTRValueKey : @[
            @{
                MTRContextTagKey : @(0), // AttestationNonce
                MTRDataKey : @ {
                    MTRTypeKey : MTROctetStringValueType,
                    MTRValueKey : nonce,
                },
            },
        ],
    };

    XCTestExpectation * attestationRequestedViaBaseDevice = [self expectationWithDescription:@"Invoked AttestationRequest via base device"];
    [baseDevice invokeCommandWithEndpointID:@(0) clusterID:@(MTRClusterIDTypeOperationalCredentialsID) commandID:@(MTRCommandIDTypeClusterOperationalCredentialsCommandAttestationRequestID) commandFields:requestFields timedInvokeTimeout:nil queue:queue completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(values);
        XCTAssertEqual(values.count, 1);
        __auto_type * response = [[MTROperationalCredentialsClusterAttestationResponseParams alloc] initWithResponseValue:values[0] error:&error];
        XCTAssertNil(error);
        XCTAssertNotNil(response);
        XCTAssertNotNil(response.attestationChallenge);
        [attestationRequestedViaBaseDevice fulfill];
    }];

    [self waitForExpectations:@[ attestationRequestedViaBaseDevice ] timeout:kTimeoutInSeconds];

    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    __auto_type * cluster = [[MTRClusterOperationalCredentials alloc] initWithDevice:device endpointID:@(0) queue:queue];
    XCTestExpectation * attestationRequestedViaCluster = [self expectationWithDescription:@"Invoked AttestationRequest via cluster"];
    [cluster attestationRequestWithParams:params expectedValues:nil expectedValueInterval:nil completion:^(MTROperationalCredentialsClusterAttestationResponseParams * _Nullable data, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(data);
        XCTAssertNotNil(data.attestationChallenge);
        [attestationRequestedViaCluster fulfill];
    }];

    [self waitForExpectations:@[ attestationRequestedViaCluster ] timeout:kTimeoutInSeconds];

    XCTestExpectation * attestationRequestedViaDevice = [self expectationWithDescription:@"Invoked AttestationRequest via device"];
    [device invokeCommandWithEndpointID:@(0) clusterID:@(MTRClusterIDTypeOperationalCredentialsID) commandID:@(MTRCommandIDTypeClusterOperationalCredentialsCommandAttestationRequestID) commandFields:requestFields expectedValues:nil expectedValueInterval:nil timedInvokeTimeout:nil queue:queue completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertNotNil(values);
        XCTAssertEqual(values.count, 1);
        __auto_type * response = [[MTROperationalCredentialsClusterAttestationResponseParams alloc] initWithResponseValue:values[0] error:&error];
        XCTAssertNil(error);
        XCTAssertNotNil(response);
        XCTAssertNotNil(response.attestationChallenge);
        [attestationRequestedViaDevice fulfill];
    }];

    [self waitForExpectations:@[ attestationRequestedViaDevice ] timeout:kTimeoutInSeconds];

    XCTestExpectation * attestationRequestedViaInvokeCommands = [self expectationWithDescription:@"Invoked AttestationRequest via invokeCommands:"];
    __auto_type * attestationPath = [MTRCommandPath commandPathWithEndpointID:@(0)
                                                                    clusterID:@(MTRClusterIDTypeOperationalCredentialsID)
                                                                    commandID:@(MTRCommandIDTypeClusterOperationalCredentialsCommandAttestationRequestID)];
    __auto_type * onPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                           commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)];
    __auto_type * attestationGroup = @[
        [[MTRCommandWithRequiredResponse alloc] initWithPath:attestationPath commandFields:requestFields requiredResponse:nil],
        [[MTRCommandWithRequiredResponse alloc] initWithPath:onPath commandFields:nil requiredResponse:nil],
    ];
    [device invokeCommands:@[ attestationGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));
                    XCTAssertEqual(values.count, attestationGroup.count);

                    NSError * decodeError;
                    __auto_type * response = [[MTROperationalCredentialsClusterAttestationResponseParams alloc] initWithResponseValue:values[0] error:&decodeError];
                    XCTAssertNil(decodeError);
                    XCTAssertNotNil(response);
                    XCTAssertNotNil(response.attestationChallenge);

                    [attestationRequestedViaInvokeCommands fulfill];
                }];

    [self waitForExpectations:@[ attestationRequestedViaInvokeCommands ] timeout:(2 * kTimeoutInSeconds)];
}

- (void)test028_TimeZoneAndDST
{
    // Time synchronization is marked provisional so far, so we can only test it
    // when MTR_ENABLE_PROVISIONAL is set.
#if MTR_ENABLE_PROVISIONAL
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * device = GetConnectedDevice();
    __auto_type * cluster = [[MTRBaseClusterTimeSynchronization alloc] initWithDevice:device endpointID:@(0) queue:queue];

    XCTestExpectation * readTimeZoneExpectation = [self expectationWithDescription:@"Read TimeZone attribute"];
    __block NSArray<MTRTimeSynchronizationClusterTimeZoneStruct *> * timeZone;
    [cluster readAttributeTimeZoneWithCompletion:^(NSArray * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        timeZone = value;
        [readTimeZoneExpectation fulfill];
    }];

    [self waitForExpectations:@[ readTimeZoneExpectation ] timeout:kTimeoutInSeconds];

    __block NSArray<MTRTimeSynchronizationClusterDSTOffsetStruct *> * dstOffset;
    XCTestExpectation * readDSTOffsetExpectation = [self expectationWithDescription:@"Read DSTOffset attribute"];
    [cluster readAttributeDSTOffsetWithCompletion:^(NSArray * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        dstOffset = value;
        [readDSTOffsetExpectation fulfill];
    }];

    [self waitForExpectations:@[ readDSTOffsetExpectation ] timeout:kTimeoutInSeconds];

    // Check that the first DST offset entry matches what we expect.  If we
    // happened to cross a DST boundary during execution of this function, some
    // of these checks will fail, but that seems pretty low-probability.

    XCTAssertTrue(dstOffset.count > 0);
    MTRTimeSynchronizationClusterDSTOffsetStruct * currentDSTOffset = dstOffset[0];

    NSDate * nextReportedDSTTransition;
    if (currentDSTOffset.validUntil == nil) {
        nextReportedDSTTransition = nil;
    } else {
        double validUntilMicroSeconds = currentDSTOffset.validUntil.doubleValue;
        nextReportedDSTTransition = [NSDate dateWithTimeInterval:validUntilMicroSeconds / 1e6 sinceDate:MatterEpoch()];
    }

    __auto_type * tz = [NSTimeZone localTimeZone];
    NSDate * nextDSTTransition = tz.nextDaylightSavingTimeTransition;
    XCTAssertEqualObjects(nextReportedDSTTransition, nextDSTTransition);

    XCTAssertEqual(currentDSTOffset.offset.intValue, tz.daylightSavingTimeOffset);

    // Now check the timezone info we got.  We always set exactly one timezone.
    XCTAssertEqual(timeZone.count, 1);
    MTRTimeSynchronizationClusterTimeZoneStruct * currentTimeZone = timeZone[0];
    XCTAssertEqual(tz.secondsFromGMT, currentTimeZone.offset.intValue + currentDSTOffset.offset.intValue);
#endif // MTR_ENABLE_PROVISIONAL
}

- (void)test029_MTRDeviceWriteCoalescing
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Given reachable state becomes true before underlying OnSubscriptionEstablished callback, this expectation is necessary but
    // not sufficient as a mark to the end of reports
    XCTestExpectation * gotReportsExpectation = [self expectationWithDescription:@"Attribute and Event reports have been received"];

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.onReportEnd = ^() {
        [gotReportsExpectation fulfill];
    };
    // Skip reports for expected values so we actually have some idea of what
    // the server is reporting.
    delegate.skipExpectedValuesForWrite = YES;

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ gotReportsExpectation ] timeout:60];

    delegate.onReportEnd = nil;

    uint16_t testOnTimeValue = 10;
    XCTestExpectation * onTimeWriteSuccess = [self expectationWithDescription:@"OnTime write success"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * attributeResponseValue in data) {
            MTRAttributePath * path = attributeResponseValue[MTRAttributePathKey];
            if (path.cluster.unsignedIntValue == MTRClusterIDTypeOnOffID && path.attribute.unsignedLongValue == MTRAttributeIDTypeClusterOnOffAttributeOnTimeID) {
                NSDictionary * dataValue = attributeResponseValue[MTRDataKey];
                NSNumber * onTimeValue = dataValue[MTRValueKey];
                // All the writes should have been coalesced
                XCTAssertEqualObjects(onTimeValue, @(testOnTimeValue + 4));
                [onTimeWriteSuccess fulfill];
            }
        }
    };

    __auto_type writeOnTimeValue = ^(uint16_t value) {
        NSDictionary * writeValue = @{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(value) };
        [device writeAttributeWithEndpointID:@(1)
                                   clusterID:@(MTRClusterIDTypeOnOffID)
                                 attributeID:@(MTRAttributeIDTypeClusterOnOffAttributeOnTimeID)
                                       value:writeValue
                       expectedValueInterval:@(0)
                           timedWriteTimeout:nil];
    };

    // Enqueue an item on the device work queue that will block it until we have finished queueing
    // up our writes.  Otherwise we can have random failures due to multiple writes getting
    // dispatched before we have actually queued them all up, if we lose the timeslice for a bit
    // between the writeOnTimeValue calls.
    XCTestExpectation * allWritesQueuedExpectation = [self expectationWithDescription:@"All writes queued expectation"];
    MTRAsyncWorkItem * workItem = [[MTRAsyncWorkItem alloc] initWithQueue:queue];
    [workItem setReadyHandler:^(id device, NSInteger retryCount, MTRAsyncWorkCompletionBlock completion) {
        [self waitForExpectations:@[ allWritesQueuedExpectation ] timeout:kTimeoutInSeconds];
        completion(MTRAsyncWorkComplete);
    }];
    [device.asyncWorkQueue enqueueWorkItem:workItem description:@"Blocking work item"];

    writeOnTimeValue(testOnTimeValue + 1);
    writeOnTimeValue(testOnTimeValue + 2);
    writeOnTimeValue(testOnTimeValue + 3);
    writeOnTimeValue(testOnTimeValue + 4);

    [allWritesQueuedExpectation fulfill];

    [self waitForExpectations:@[ onTimeWriteSuccess ] timeout:10];
}

- (void)test900_SubscribeAllAttributes
{
    MTRBaseDevice * device = GetConnectedDevice();
    dispatch_queue_t queue = dispatch_get_main_queue();
    XCTestExpectation * cleanSubscriptionExpectation = [self expectationWithDescription:@"Previous subscriptions cleaned"];
    NSLog(@"Deregistering report handlers...");
    [device deregisterReportHandlersWithQueue:queue
                                   completion:^{
                                       NSLog(@"Report handlers deregistered");
                                       [cleanSubscriptionExpectation fulfill];
                                   }];
    [self waitForExpectations:@[ cleanSubscriptionExpectation ] timeout:kTimeoutInSeconds];

    XCTestExpectation * expectation = [self expectationWithDescription:@"subscribe OnOff attribute"];
    __block void (^reportHandler)(id _Nullable values, NSError * _Nullable error) = nil;

    MTRSubscribeParams * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(2) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    [device subscribeToAttributesWithEndpointID:@1
        clusterID:@6
        attributeID:nil
        params:params
        queue:queue
        reportHandler:^(id _Nullable values, NSError * _Nullable error) {
            NSLog(@"Subscribe all - report attribute values: %@, error: %@, report handler: %d", values, error,
                (reportHandler != nil));

            if (reportHandler) {
                __auto_type callback = reportHandler;
                callback(values, error);
            }
        }
        subscriptionEstablished:^{
            NSLog(@"subscribe attribute: OnOff established");
            [expectation fulfill];
        }];

    // Wait till establishment
    [self waitForExpectationsWithTimeout:kTimeoutInSeconds handler:nil];

    // Set up expectation for report
    __auto_type reportExpectation = [self expectationWithDescription:@"receive OnOff attribute report"];
    reportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
        NSDictionary * result = values[0];
        MTRAttributePath * path = result[@"attributePath"];
        XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
        XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
        XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);

        if ([path.attribute unsignedIntegerValue] == 0 && [result[@"data"][@"value"] boolValue] == YES) {
            [reportExpectation fulfill];
            reportHandler = nil;
        }
    };

    // Send commands to set attribute state to a known state
    XCTestExpectation * commandExpectation = [self expectationWithDescription:@"command responded"];
    NSDictionary * fields = @{ @"type" : @"Structure", @"value" : @[] };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@0
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 0);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                                 [commandExpectation fulfill];
                             }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Send commands to trigger attribute change
    commandExpectation = [self expectationWithDescription:@"command responded"];
    fields = @{ @"type" : @"Structure", @"value" : @[] };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@1
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 1);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                                 [commandExpectation fulfill];
                             }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];

    // Set up expectation for 2nd report
    reportExpectation = [self expectationWithDescription:@"receive OnOff attribute report"];
    reportHandler = ^(id _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        XCTAssertTrue([values isKindOfClass:[NSArray class]]);
        NSDictionary * result = values[0];
        MTRAttributePath * path = result[@"attributePath"];
        XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
        XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
        XCTAssertTrue([result[@"data"] isKindOfClass:[NSDictionary class]]);
        if ([path.attribute unsignedIntegerValue] == 0 && [result[@"data"][@"value"] boolValue] == NO) {
            [reportExpectation fulfill];
            reportHandler = nil;
        }
    };

    // Send command to trigger attribute change
    commandExpectation = [self expectationWithDescription:@"command responded"];
    fields = @{ @"type" : @"Structure", @"value" : @[] };
    [device invokeCommandWithEndpointID:@1
                              clusterID:@6
                              commandID:@0
                          commandFields:fields
                     timedInvokeTimeout:nil
                                  queue:queue
                             completion:^(id _Nullable values, NSError * _Nullable error) {
                                 NSLog(@"invoke command: On values: %@, error: %@", values, error);

                                 XCTAssertNil(error);

                                 {
                                     XCTAssertTrue([values isKindOfClass:[NSArray class]]);
                                     NSArray * resultArray = values;
                                     for (NSDictionary * result in resultArray) {
                                         MTRCommandPath * path = result[@"commandPath"];
                                         XCTAssertEqual([path.endpoint unsignedIntegerValue], 1);
                                         XCTAssertEqual([path.cluster unsignedIntegerValue], 6);
                                         XCTAssertEqual([path.command unsignedIntegerValue], 0);
                                         XCTAssertNil(result[@"error"]);
                                     }
                                     XCTAssertEqual([resultArray count], 1);
                                 }
                                 [commandExpectation fulfill];
                             }];
    [self waitForExpectations:[NSArray arrayWithObject:commandExpectation] timeout:kTimeoutInSeconds];

    // Wait for report
    [self waitForExpectations:[NSArray arrayWithObject:reportExpectation] timeout:kTimeoutInSeconds];
}

- (void)test029_PathsBehavior
{
    __auto_type * commandPath1 = [MTRCommandPath commandPathWithEndpointID:@(1) clusterID:@(2) commandID:@(3)];
    __auto_type * commandPath2 = [MTRCommandPath commandPathWithEndpointID:@(1) clusterID:@(2) commandID:@(4)];
    __auto_type * commandPath3 = [MTRCommandPath commandPathWithEndpointID:@(2) clusterID:@(2) commandID:@(3)];
    __auto_type * commandPath4 = [MTRCommandPath commandPathWithEndpointID:@(1) clusterID:@(1) commandID:@(3)];
    __auto_type * commandPath5 = [MTRCommandPath commandPathWithEndpointID:@(1) clusterID:@(2) commandID:@(3)];

    __auto_type * eventPath1 = [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(2) eventID:@(3)];
    __auto_type * eventPath2 = [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(2) eventID:@(4)];
    __auto_type * eventPath3 = [MTREventPath eventPathWithEndpointID:@(2) clusterID:@(2) eventID:@(3)];
    __auto_type * eventPath4 = [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(1) eventID:@(3)];
    __auto_type * eventPath5 = [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(2) eventID:@(3)];

    __auto_type * attributePath1 = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(2) attributeID:@(3)];
    __auto_type * attributePath2 = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(2) attributeID:@(4)];
    __auto_type * attributePath3 = [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(2) attributeID:@(3)];
    __auto_type * attributePath4 = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(1) attributeID:@(3)];
    __auto_type * attributePath5 = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(2) attributeID:@(3)];

    __auto_type * clusterPath1 = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(2)];
    __auto_type * clusterPath2 = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(3)];
    __auto_type * clusterPath3 = [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(2)];
    __auto_type * clusterPath4 = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(2)];

    // Command paths
    XCTAssertTrue([commandPath1 isEqual:commandPath5]);
    XCTAssertEqualObjects(commandPath1, commandPath5);

    XCTAssertFalse([commandPath1 isEqual:commandPath2]);
    XCTAssertNotEqualObjects(commandPath1, commandPath2);

    XCTAssertFalse([commandPath1 isEqual:commandPath3]);
    XCTAssertNotEqualObjects(commandPath1, commandPath3);

    XCTAssertFalse([commandPath1 isEqual:commandPath4]);
    XCTAssertNotEqualObjects(commandPath1, commandPath4);

    // Event paths
    XCTAssertTrue([eventPath1 isEqual:eventPath5]);
    XCTAssertEqualObjects(eventPath1, eventPath5);

    XCTAssertFalse([eventPath1 isEqual:eventPath2]);
    XCTAssertNotEqualObjects(eventPath1, eventPath2);

    XCTAssertFalse([eventPath1 isEqual:eventPath3]);
    XCTAssertNotEqualObjects(eventPath1, eventPath3);

    XCTAssertFalse([eventPath1 isEqual:eventPath4]);
    XCTAssertNotEqualObjects(eventPath1, eventPath4);

    // Attribute paths
    XCTAssertTrue([attributePath1 isEqual:attributePath5]);
    XCTAssertEqualObjects(attributePath1, attributePath5);

    XCTAssertFalse([attributePath1 isEqual:attributePath2]);
    XCTAssertNotEqualObjects(attributePath1, attributePath2);

    XCTAssertFalse([attributePath1 isEqual:attributePath3]);
    XCTAssertNotEqualObjects(attributePath1, attributePath3);

    XCTAssertFalse([attributePath1 isEqual:attributePath4]);
    XCTAssertNotEqualObjects(attributePath1, attributePath4);

    // Clusters
    XCTAssertTrue([clusterPath1 isEqual:clusterPath4]);
    XCTAssertEqualObjects(clusterPath1, clusterPath4);

    XCTAssertFalse([clusterPath1 isEqual:clusterPath2]);
    XCTAssertNotEqualObjects(clusterPath1, clusterPath2);

    XCTAssertFalse([clusterPath1 isEqual:clusterPath3]);
    XCTAssertNotEqualObjects(clusterPath1, clusterPath3);

    // Mix
    XCTAssertFalse([commandPath1 isEqual:eventPath1]);
    XCTAssertFalse([eventPath1 isEqual:commandPath1]);

    XCTAssertFalse([commandPath1 isEqual:attributePath1]);
    XCTAssertFalse([attributePath1 isEqual:commandPath1]);

    XCTAssertFalse([attributePath1 isEqual:eventPath1]);
    XCTAssertFalse([eventPath1 isEqual:attributePath1]);
    XCTAssertFalse([clusterPath1 isEqual:attributePath1]);
    XCTAssertFalse([clusterPath1 isEqual:eventPath1]);
}

- (void)test030_DeviceAndClusterProperties
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    XCTAssertEqual(device.deviceController, sController);
    XCTAssertEqualObjects(device.nodeID, @(kDeviceId1));

    __auto_type * cluster = [[MTRClusterOperationalCredentials alloc] initWithDevice:device endpointID:@(0) queue:queue];
    XCTAssertEqual(cluster.device, device);
    XCTAssertEqualObjects(cluster.endpointID, @(0));
}

- (void)test031_MTRDeviceAttributeCacheLocalTestStorage
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Get the subscription primed
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];

    NSTimeInterval baseTestDelayTime = 1;
    MTRDeviceStorageBehaviorConfiguration * config = [MTRDeviceStorageBehaviorConfiguration
        configurationWithReportToPersistenceDelayTime:baseTestDelayTime
                      reportToPersistenceDelayTimeMax:baseTestDelayTime * 2
                            recentReportTimesMaxCount:5
                  timeBetweenReportsTooShortThreshold:baseTestDelayTime * 0.4
               timeBetweenReportsTooShortMinThreshold:baseTestDelayTime * 0.2
                reportToPersistenceDelayMaxMultiplier:baseTestDelayTime * 5
          deviceReportingExcessivelyIntervalThreshold:baseTestDelayTime * 10];
    [device setStorageBehaviorConfiguration:config];

    XCTestExpectation * gotReportsExpectation = [self expectationWithDescription:@"Attribute and Event reports have been received"];
    XCTestExpectation * gotDeviceCachePrimed = [self expectationWithDescription:@"Device cache primed for the first time"];
    XCTestExpectation * gotClusterDataPersisted1 = [self expectationWithDescription:@"Cluster data persisted 1"];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    __weak __auto_type weakDelegate = delegate;
    delegate.onReportEnd = ^{
        [gotReportsExpectation fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };
    delegate.onDeviceCachePrimed = ^{
        [gotDeviceCachePrimed fulfill];
    };
    delegate.onClusterDataPersisted = ^{
        [gotClusterDataPersisted1 fulfill];
    };
    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ gotReportsExpectation, gotDeviceCachePrimed, gotClusterDataPersisted1 ] timeout:60];

    NSUInteger attributesReportedWithFirstSubscription = [device unitTestAttributesReportedSinceLastCheck];

    NSDictionary * dataStoreClusterDataAfterFirstSubscription = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertTrue(dataStoreClusterDataAfterFirstSubscription.count > 0);

    // Now remove device, resubscribe, and see that it succeeds
    [sController removeDevice:device];
    device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];

    XCTestExpectation * resubGotReportsExpectation = [self expectationWithDescription:@"Attribute and Event reports have been received for resubscription"];
    XCTestExpectation * gotClusterDataPersisted2 = [self expectationWithDescription:@"Cluster data persisted 2"];
    delegate.onReportEnd = ^{
        [resubGotReportsExpectation fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };
    __block BOOL onDeviceCachePrimedCalled = NO;
    delegate.onDeviceCachePrimed = ^{
        onDeviceCachePrimedCalled = YES;
    };
    delegate.onClusterDataPersisted = ^{
        [gotClusterDataPersisted2 fulfill];
    };
    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ resubGotReportsExpectation, gotClusterDataPersisted2 ] timeout:60];

    // Make sure that the new callback is only ever called once, the first time subscription was primed
    XCTAssertFalse(onDeviceCachePrimedCalled);

    NSUInteger attributesReportedWithSecondSubscription = [device unitTestAttributesReportedSinceLastCheck];

    XCTAssertTrue(attributesReportedWithSecondSubscription < attributesReportedWithFirstSubscription);

    // 1) MTRDevice actually gets some attributes reported more than once
    // 2) Some attributes do change on resubscribe
    //   * With all-clusts-app as of 2024-02-10, out of 1287 persisted attributes, still 450 attributes were reported with filter
    // And so conservatively, assert that data version filters save at least 300 entries.
    NSDictionary * storedClusterDataAfterSecondSubscription = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    NSUInteger dataStoreAttributeCountAfterSecondSubscription = 0;
    for (NSNumber * clusterID in storedClusterDataAfterSecondSubscription) {
        MTRDeviceClusterData * clusterData = storedClusterDataAfterSecondSubscription[clusterID];
        dataStoreAttributeCountAfterSecondSubscription += clusterData.attributes.count;
    }
    NSUInteger storedAttributeCountDifferenceFromMTRDeviceReport = dataStoreAttributeCountAfterSecondSubscription - attributesReportedWithSecondSubscription;
    XCTAssertTrue(storedAttributeCountDifferenceFromMTRDeviceReport > 300);
}

- (void)doEncodeDecodeRoundTrip:(id<NSSecureCoding>)encodable
{
    // We know all our encodables are in fact NSObject.
    NSObject * obj = (NSObject *) encodable;

    NSError * decodeError;
    id decodedValue = RoundTripEncodable(encodable, &decodeError);
    XCTAssertNil(decodeError, @"Failed to decode %@", NSStringFromClass([obj class]));
    XCTAssertEqualObjects(obj, decodedValue, @"Decoding for %@ did not round-trip correctly", NSStringFromClass([obj class]));
}

- (void)_ensureDecodeFails:(id<NSSecureCoding>)encodable
{
    NSError * decodeError;
    id decodedValue = RoundTripEncodable(encodable, &decodeError);
    XCTAssertNil(decodedValue);
    XCTAssertNotNil(decodeError);
}

- (void)test032_MTRPathClassesEncoding
{
    // Test attribute path encode / decode
    MTRAttributePath * attributePath = [MTRAttributePath attributePathWithEndpointID:@(101) clusterID:@(102) attributeID:@(103)];
    [self doEncodeDecodeRoundTrip:attributePath];

    // Test event path encode / decode
    MTREventPath * eventPath = [MTREventPath eventPathWithEndpointID:@(201) clusterID:@(202) eventID:@(203)];
    [self doEncodeDecodeRoundTrip:eventPath];

    // Test command path encode / decode
    MTRCommandPath * commandPath = [MTRCommandPath commandPathWithEndpointID:@(301) clusterID:@(302) commandID:@(303)];
    [self doEncodeDecodeRoundTrip:commandPath];

    // Test attribute request path encode/decode
    MTRAttributeRequestPath * attributeRequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:nil attributeID:nil];
    [self doEncodeDecodeRoundTrip:attributeRequestPath];

    attributeRequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:@(101) clusterID:@(102) attributeID:@(103)];
    [self doEncodeDecodeRoundTrip:attributeRequestPath];

    attributeRequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@(105) attributeID:@(106)];
    [self doEncodeDecodeRoundTrip:attributeRequestPath];

    attributeRequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:@(107) clusterID:nil attributeID:@(109)];
    [self doEncodeDecodeRoundTrip:attributeRequestPath];
}

// Helper API to test if changes in an attribute with a path specified by endpointId, clusterId and attributeId trigger
// device configuration changed callbacks for a given MTRDevice. This API creates a fake attribute report for the given attribute path
// and injects it into MTRDevice to exercise and test the delegate's device configuration changed callback.
- (void)checkAttributeReportTriggersConfigurationChanged:(MTRAttributeIDType)attributeId
                                               clusterId:(MTRClusterIDType)clusterId
                                              endpointId:(NSNumber *)endpointId
                                                  device:(MTRDevice *)device
                                                delegate:(MTRDeviceTestDelegate *)delegate
                                             dataVersion:(NSNumber *)dataVersion
                                         attributeReport:(NSArray<NSDictionary<NSString *, id> *> *)attributeReport
                                             description:(NSString *)description
                              expectConfigurationChanged:(BOOL)expectConfigurationChanged
{
    XCTAssertNotNil(endpointId, @"%@", description);
    XCTAssertNotNil(device, @"%@", description);
    XCTAssertNotNil(delegate, @"%@", description);
    XCTAssertNotNil(dataVersion, @"%@", description);
    XCTAssertNotNil(attributeReport, @"%@", description);

    XCTestExpectation * gotAttributeReportExpectation = [self expectationWithDescription:[NSString stringWithFormat:@"Attribute report has been received (%@)", description]];
    XCTestExpectation * gotAttributeReportEndExpectation = [self expectationWithDescription:[NSString stringWithFormat:@"Attribute report has ended (%@)", description]];
    XCTestExpectation * deviceConfigurationChangedExpectation = [self expectationWithDescription:[NSString stringWithFormat:@"Device configuration changed was received (%@)", description]];
    deviceConfigurationChangedExpectation.inverted = !expectConfigurationChanged;

    __block unsigned attributeReportsReceived = 0;
    __block id testDataValue = nil;

    for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
        MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
        if (attributePath.attribute.unsignedLongLongValue == attributeId) {
            NSDictionary * data = attributeDict[MTRDataKey];
            XCTAssertNotNil(data, @"%@", description);
            testDataValue = data[MTRValueKey];
        }
    }

    // Check if the received attribute report matches the injected attribute report.
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        NSLog(@"checkAttributeReportTriggersConfigurationChanged: onAttributeDataReceived called");
        attributeReportsReceived += attributeReport.count;
        XCTAssert(attributeReportsReceived > 0, @"%@", description);
        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath, @"%@", description);

            XCTAssertEqualObjects(attributePath.cluster, @(clusterId), @"%@", description);
            XCTAssertEqualObjects(attributePath.attribute, @(attributeId), @"%@", description);

            NSDictionary * data = attributeDict[MTRDataKey];
            XCTAssertNotNil(data, @"%@", description);
            XCTAssertEqualObjects(data[MTRDataVersionKey], dataVersion, @"%@", description);

            // This code assumes that none of the attributes in the report can have null values.
            // Since we are injecting the attribute report for testing this with non-null values,
            // we are fine for now. But if we plan to inject attribute reports with attributes having
            // null values, we need to fix the code accordingly.
            id dataValue = data[MTRValueKey];
            XCTAssertNotNil(dataValue, @"%@", description);
            XCTAssertNotNil(testDataValue, @"%@", description);
            XCTAssertEqualObjects(dataValue, testDataValue, @"%@", description);
            [gotAttributeReportExpectation fulfill];
        }
    };

    delegate.onReportEnd = ^() {
        NSLog(@"checkAttributeReportTriggersConfigurationChanged: onReportEnd called");
        [gotAttributeReportEndExpectation fulfill];
    };

    __block BOOL wasOnDeviceConfigurationChangedCallbackCalled = NO;

    delegate.onDeviceConfigurationChanged = ^() {
        NSLog(@"checkAttributeReportTriggersConfigurationChanged: onDeviceConfigurationChanged called");
        [deviceConfigurationChangedExpectation fulfill];
        wasOnDeviceConfigurationChangedCallbackCalled = YES;
    };

    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    [self waitForExpectations:@[ gotAttributeReportExpectation, gotAttributeReportEndExpectation, deviceConfigurationChangedExpectation ] timeout:kTimeoutInSeconds];
    if (!expectConfigurationChanged) {
        XCTAssertFalse(wasOnDeviceConfigurationChangedCallbackCalled, @"%@", description);
    }
}

- (void)test033_TestMTRDeviceDeviceConfigurationChanged
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    // Check if subscription is set up and initial reports are received.
    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];
    XCTestExpectation * gotInitialReportsExpectation = [self expectationWithDescription:@"Initial Attribute and Event reports have been received"];

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.onReachable = ^() {
        [subscriptionExpectation fulfill];
    };

    __block unsigned attributeReportsReceived = 0;

    // Get the data version for the following clusters that we will use for the tests - Descriptor cluster on endpoint 0,
    // Identify cluster, On/Off cluster, Oven Cavity Operational State cluster and Groups cluster.
    __block NSNumber * dataVersionForDescriptor;
    __block NSMutableArray<NSDictionary<NSString *, id> *> * valueForPartsList;
    const uint32_t kDescriptorEndpoint = 0;

    __block NSNumber * dataVersionForOvenCavityOperationalState;
    __block NSNumber * endpointForOvenCavityOperationalStateAcceptedCommandList;

    __block NSNumber * dataVersionForIdentify;
    __block NSNumber * endpointForIdentifyAttributeList;

    __block NSNumber * dataVersionForOnOff;
    __block NSNumber * endpointForOnOffClusterRevision;

    __block NSNumber * dataVersionForGroups;
    __block NSNumber * endpointForGroupsFeatureMap;

    __block NSNumber * dataVersionForPowerSourceConfiguration;
    __block NSNumber * endpointForPowerSourceConfigurationSources;

    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        NSLog(@"test033_TestMTRDeviceDeviceConfigurationChanged: onAttributeDataReceived called");
        attributeReportsReceived += attributeReport.count;
        XCTAssert(attributeReportsReceived > 0);

        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath);

            if (attributePath.cluster.unsignedLongValue == MTRClusterIDTypeDescriptorID && attributePath.endpoint.unsignedLongValue == kDescriptorEndpoint) {
                NSDictionary * data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                dataVersionForDescriptor = data[MTRDataVersionKey];

                switch (attributePath.attribute.unsignedLongValue) {
                case MTRAttributeIDTypeClusterDescriptorAttributePartsListID: {
                    valueForPartsList = [data[MTRValueKey] mutableCopy];
                    break;
                }
                }
            } else if (attributePath.cluster.unsignedLongValue == MTRClusterIDTypeIdentifyID) {
                NSDictionary * data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                switch (attributePath.attribute.unsignedLongValue) {
                case MTRAttributeIDTypeGlobalAttributeAttributeListID: {
                    dataVersionForIdentify = data[MTRDataVersionKey];
                    endpointForIdentifyAttributeList = attributePath.endpoint;
                    break;
                }
                }
            } else if (attributePath.cluster.unsignedLongValue == MTRClusterIDTypeOnOffID) {
                NSDictionary * data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                switch (attributePath.attribute.unsignedLongValue) {
                case MTRAttributeIDTypeGlobalAttributeClusterRevisionID: {
                    dataVersionForOnOff = data[MTRDataVersionKey];
                    endpointForOnOffClusterRevision = attributePath.endpoint;
                    break;
                }
                }
            } else if (attributePath.cluster.unsignedLongValue == MTRClusterIDTypeOvenCavityOperationalStateID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID) {
                NSDictionary * data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                dataVersionForOvenCavityOperationalState = data[MTRDataVersionKey];
                endpointForOvenCavityOperationalStateAcceptedCommandList = attributePath.endpoint;
            } else if (attributePath.cluster.unsignedLongValue == MTRClusterIDTypeGroupsID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeGlobalAttributeFeatureMapID) {
                NSDictionary * data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                dataVersionForGroups = data[MTRDataVersionKey];
                endpointForGroupsFeatureMap = attributePath.endpoint;
            } else if (attributePath.cluster.unsignedLongValue == MTRClusterIDTypePowerSourceConfigurationID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeClusterPowerSourceConfigurationAttributeSourcesID) {
                NSDictionary * data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                dataVersionForPowerSourceConfiguration = data[MTRDataVersionKey];
                endpointForPowerSourceConfigurationSources = attributePath.endpoint;
            }
        }
    };

    delegate.onReportEnd = ^() {
        NSLog(@"test033_TestMTRDeviceDeviceConfigurationChanged: onReportEnd called");
        XCTAssertNotNil(dataVersionForDescriptor);
        XCTAssertNotNil(dataVersionForOvenCavityOperationalState);
        XCTAssertNotNil(dataVersionForIdentify);
        XCTAssertNotNil(dataVersionForOnOff);
        XCTAssertNotNil(dataVersionForGroups);
        XCTAssertNotNil(dataVersionForPowerSourceConfiguration);
        [gotInitialReportsExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    // Wait for subscription set up and initial reports received.
    [self waitForExpectations:@[
        subscriptionExpectation,
        gotInitialReportsExpectation,
    ]
                      timeout:60];

    // The multiple tests below do the following:
    // 1. Set the test data version to the data version for the attribute path saved from the initial attribute report incremented by 1.
    // 2. Create the fake data for the attribute report for the attribute.
    // 3. Call the helper checkAttributeReportTriggersConfigurationChanged to test if the attribute report affects device configuration changes.

    // Test attribute path - endpointId = 0, clusterId = descriptor, attributeId = parts list.
    dataVersionForDescriptor = @(dataVersionForDescriptor.unsignedLongLongValue + 1);
    // Figure out an endpoint ID (not 0) we can add to PartsList.
    for (unsigned i = 1; true; ++i) {
        __auto_type unsignedIntegerValue = @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(i),
            }
        };

        if (![valueForPartsList containsObject:unsignedIntegerValue]) {
            [valueForPartsList addObject:unsignedIntegerValue];
            break;
        }
    }
    NSArray<NSDictionary<NSString *, id> *> * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(kDescriptorEndpoint) clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributePartsListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForDescriptor,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : valueForPartsList,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeClusterDescriptorAttributePartsListID clusterId:MTRClusterIDTypeDescriptorID endpointId:@(kDescriptorEndpoint) device:device delegate:delegate dataVersion:dataVersionForDescriptor attributeReport:attributeReport description:@"Descriptor PartsList" expectConfigurationChanged:YES];

    // Test attribute path - endpointId = 0, clusterId = descriptor, attributeId = device types list.
    dataVersionForDescriptor = @(dataVersionForDescriptor.unsignedLongLongValue + 1);
    NSArray<NSDictionary<NSString *, id> *> * deviceTypesListValue = @[
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @0,
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @1
                        },
                    },
                    @{
                        MTRContextTagKey : @1,
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @2
                        },
                    },
                ],
            },
        },
    ];

    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(kDescriptorEndpoint) clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributeDeviceTypeListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForDescriptor,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : deviceTypesListValue,
        }
    } ];

    // unsignedIntegerArrayValue is used for a variety of tests below.
    NSArray<NSDictionary<NSString *, id> *> * unsignedIntegerArrayValue = @[
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @1,
            }
        },
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @2,
            }
        },
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @3,
            }
        },
    ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeClusterDescriptorAttributeDeviceTypeListID clusterId:MTRClusterIDTypeDescriptorID endpointId:@(kDescriptorEndpoint) device:device delegate:delegate dataVersion:dataVersionForDescriptor attributeReport:attributeReport description:@"Descriptor DeviceTypeList" expectConfigurationChanged:YES];

    // Test attribute path - endpointId = 0, clusterId = descriptor, attributeId = server list.
    dataVersionForDescriptor = @(dataVersionForDescriptor.unsignedLongLongValue + 1);
    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(kDescriptorEndpoint) clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributeServerListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForDescriptor,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : unsignedIntegerArrayValue,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeClusterDescriptorAttributeServerListID clusterId:MTRClusterIDTypeDescriptorID endpointId:@(kDescriptorEndpoint) device:device delegate:delegate dataVersion:dataVersionForDescriptor attributeReport:attributeReport description:@"Descriptor ServerList" expectConfigurationChanged:YES];

    // Test attribute path - clusterId = ovencavityoperationalstateID, attributeId = accepted command list.
    dataVersionForOvenCavityOperationalState = @(dataVersionForOvenCavityOperationalState.unsignedLongLongValue + 1);
    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForOvenCavityOperationalStateAcceptedCommandList clusterID:@(MTRClusterIDTypeOvenCavityOperationalStateID) attributeID:@(MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForOvenCavityOperationalState,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : unsignedIntegerArrayValue,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID clusterId:MTRClusterIDTypeOvenCavityOperationalStateID endpointId:endpointForOvenCavityOperationalStateAcceptedCommandList device:device delegate:delegate dataVersion:dataVersionForOvenCavityOperationalState attributeReport:attributeReport description:@"OvenCavityOperationalState AcceptedCommandList" expectConfigurationChanged:YES];

    // Test attribute path - clusterId = identify, attributeId = attribute list.
    dataVersionForIdentify = @(dataVersionForIdentify.unsignedLongLongValue + 1);
    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForIdentifyAttributeList clusterID:@(MTRClusterIDTypeIdentifyID) attributeID:@(MTRAttributeIDTypeGlobalAttributeAttributeListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForIdentify,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : unsignedIntegerArrayValue,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeGlobalAttributeAttributeListID clusterId:MTRClusterIDTypeIdentifyID endpointId:endpointForIdentifyAttributeList device:device delegate:delegate dataVersion:dataVersionForIdentify attributeReport:attributeReport description:@"Identify AttributeList" expectConfigurationChanged:YES];

    // Test attribute path - clusterId = OnOff, attributeId = cluster revision.
    dataVersionForOnOff = @(dataVersionForOnOff.unsignedLongLongValue + 1);
    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForOnOffClusterRevision clusterID:@(MTRClusterIDTypeIdentifyID) attributeID:@(MTRAttributeIDTypeGlobalAttributeClusterRevisionID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForOnOff,
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @9999,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeGlobalAttributeClusterRevisionID clusterId:MTRClusterIDTypeIdentifyID endpointId:endpointForOnOffClusterRevision device:device delegate:delegate dataVersion:dataVersionForOnOff attributeReport:attributeReport description:@"OnOff ClusterRevision" expectConfigurationChanged:YES];

    // Test attribute path - clusterId = groupsID, attributeId = feature map.
    dataVersionForGroups = @(dataVersionForGroups.unsignedLongLongValue + 1);
    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForGroupsFeatureMap clusterID:@(MTRClusterIDTypeGroupsID) attributeID:@(MTRAttributeIDTypeGlobalAttributeFeatureMapID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForGroups,
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @2,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeGlobalAttributeFeatureMapID clusterId:MTRClusterIDTypeGroupsID endpointId:endpointForGroupsFeatureMap device:device delegate:delegate dataVersion:dataVersionForGroups attributeReport:attributeReport description:@"Groups FeatureMap" expectConfigurationChanged:YES];

    // Test attribute path that doesn't cause a device configuration clusterId = power source configuration, attributeId = sources.
    dataVersionForPowerSourceConfiguration = @(dataVersionForPowerSourceConfiguration.unsignedLongLongValue + 1);
    attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForPowerSourceConfigurationSources clusterID:@(MTRClusterIDTypePowerSourceConfigurationID) attributeID:@(MTRAttributeIDTypeClusterPowerSourceConfigurationAttributeSourcesID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForPowerSourceConfiguration,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : unsignedIntegerArrayValue,
        }
    } ];

    [self checkAttributeReportTriggersConfigurationChanged:MTRAttributeIDTypeClusterPowerSourceConfigurationAttributeSourcesID clusterId:MTRClusterIDTypePowerSourceConfigurationID endpointId:endpointForPowerSourceConfigurationSources device:device delegate:delegate dataVersion:dataVersionForPowerSourceConfiguration attributeReport:attributeReport description:@"PowerSourceConfiguration Sources" expectConfigurationChanged:NO];

    NSArray<NSDictionary<NSString *, id> *> * newUnsignedIntegerArrayValue = @[
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @1,
            }
        },
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @2,
            }
        }
    ];

    // Test an attribute report with multiple attributes at least one of which triggers device configuration changed.
    dataVersionForIdentify = @(dataVersionForIdentify.unsignedLongLongValue + 1);
    dataVersionForGroups = @(dataVersionForGroups.unsignedLongLongValue + 1);
    dataVersionForPowerSourceConfiguration = @(dataVersionForPowerSourceConfiguration.unsignedLongLongValue + 1);
    attributeReport = @[
        @{
            MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForIdentifyAttributeList clusterID:@(MTRClusterIDTypeIdentifyID) attributeID:@(MTRAttributeIDTypeGlobalAttributeAttributeListID)],
            MTRDataKey : @ {
                MTRDataVersionKey : dataVersionForIdentify,
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : unsignedIntegerArrayValue,
            }
        },
        @{
            MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForGroupsFeatureMap clusterID:@(MTRClusterIDTypeGroupsID) attributeID:@(MTRAttributeIDTypeGlobalAttributeFeatureMapID)],
            MTRDataKey : @ {
                MTRDataVersionKey : dataVersionForGroups,
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @3,
            }
        },
        @{
            MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:endpointForPowerSourceConfigurationSources clusterID:@(MTRClusterIDTypePowerSourceConfigurationID) attributeID:@(MTRAttributeIDTypeClusterPowerSourceConfigurationAttributeSourcesID)],
            MTRDataKey : @ {
                MTRDataVersionKey : dataVersionForPowerSourceConfiguration,
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : newUnsignedIntegerArrayValue,
            }
        }
    ];

    XCTestExpectation * gotAttributeReportWithMultipleAttributesExpectation = [self expectationWithDescription:@"Attribute report with multiple attributes has been received"];
    XCTestExpectation * gotAttributeReportWithMultipleAttributesEndExpectation = [self expectationWithDescription:@"Attribute report with multiple attributes has ended"];
    XCTestExpectation * deviceConfigurationChangedExpectationForAttributeReportWithMultipleAttributes = [self expectationWithDescription:@"Device configuration changed was receieved due to an attribute report with multiple attributes "];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        NSLog(@"test033_TestMTRDeviceDeviceConfigurationChanged: onAttributeDataReceived called with multiple attributes");
        attributeReportsReceived += attributeReport.count;
        XCTAssert(attributeReportsReceived > 0);
        [gotAttributeReportWithMultipleAttributesExpectation fulfill];
    };

    delegate.onReportEnd = ^() {
        NSLog(@"test033_TestMTRDeviceDeviceConfigurationChanged: onReportEnd called with multiple attributes");
        [gotAttributeReportWithMultipleAttributesEndExpectation fulfill];
    };

    delegate.onDeviceConfigurationChanged = ^() {
        NSLog(@"test033_TestMTRDeviceDeviceConfigurationChanged: onDeviceConfigurationChanged called for testing with multiple attributes");
        [deviceConfigurationChangedExpectationForAttributeReportWithMultipleAttributes fulfill];
    };

    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];
    [self waitForExpectations:@[ gotAttributeReportWithMultipleAttributesExpectation, gotAttributeReportWithMultipleAttributesEndExpectation, deviceConfigurationChangedExpectationForAttributeReportWithMultipleAttributes ] timeout:kTimeoutInSeconds];
}

- (void)test034_TestMTRDeviceHistoricalEvents
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    // Set up our MTRDevice and do a subscribe.  Make sure all the events we
    // get are marked "historical".
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    __block unsigned eventReportsReceived = 0;
    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * eventReport) {
        eventReportsReceived += eventReport.count;
        for (NSDictionary<NSString *, id> * eventDict in eventReport) {
            NSNumber * reportIsHistorical = eventDict[MTREventIsHistoricalKey];
            XCTAssertTrue(reportIsHistorical.boolValue);
        }
    };

    XCTestExpectation * firstDeviceDeallocExpectation = [self expectationWithDescription:@"First device deallocated"];
    @autoreleasepool {
        __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
        XCTestExpectation * firstSubscriptionExpectation = [self expectationWithDescription:@"First subscription established"];
        XCTestExpectation * gotFirstReportsExpectation = [self expectationWithDescription:@"First Attribute and Event reports have been received"];

        delegate.onReachable = ^() {
            [firstSubscriptionExpectation fulfill];
        };

        delegate.onReportEnd = ^() {
            [gotFirstReportsExpectation fulfill];
        };

        delegate.onSubscriptionCallbackDelete = ^{
            [firstDeviceDeallocExpectation fulfill];
        };

        [device setDelegate:delegate queue:queue];

        [self waitForExpectations:@[ firstSubscriptionExpectation, gotFirstReportsExpectation ] timeout:60];

        // Must have gotten some events (at least StartUp!)
        XCTAssertTrue(eventReportsReceived > 0);
    }

    // Wait for the device to dealloc before we clear storage, since it might
    // write to storage as it shuts down.
    [self waitForExpectations:@[ firstDeviceDeallocExpectation ] timeout:kTimeoutInSeconds];

    // Clear out our device data, so we don't have a stored max event number
    // that filters everything out.
    [sController.controllerDataStore clearDeviceDataForNodeID:@(kDeviceId1)];

    eventReportsReceived = 0;

    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    XCTestExpectation * secondSubscriptionExpectation = [self expectationWithDescription:@"Second subscription established"];
    XCTestExpectation * gotSecondReportsExpectation = [self expectationWithDescription:@"Second Attribute and Event reports have been received"];

    delegate.onReachable = ^() {
        [secondSubscriptionExpectation fulfill];
    };

    delegate.onReportEnd = ^() {
        [gotSecondReportsExpectation fulfill];
    };

    delegate.onSubscriptionCallbackDelete = nil;

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ secondSubscriptionExpectation, gotSecondReportsExpectation ] timeout:60];

    // Must have gotten some events (at least StartUp!)
    XCTAssertTrue(eventReportsReceived > 0);

    // Now try doing some event injection.
    __block uint64_t eventNumber = 0x1000000; // Should't have that many events on the device yet!
    __block uint64_t firstNewEventNumber = eventNumber;
    __auto_type createEventReport = ^{
        return @{
            MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(1) eventID:@(1)],
            MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
            MTREventTimestampDateKey : [NSDate date],
            MTREventPriorityKey : @(MTREventPriorityInfo),
            MTREventNumberKey : @(eventNumber++),
            MTRDataKey : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[],
            },
        };
    };

    eventReportsReceived = 0;
    const int eventReportsToInject = 5;
    __block XCTestExpectation * eventReportsFinishedExpectation = [self expectationWithDescription:@"Injecting some new event reports"];
    __block int historicalEvents = 0;
    __block int eventReportsToExpect = eventReportsToInject;

    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * eventReport) {
        eventReportsReceived += eventReport.count;
        for (NSDictionary<NSString *, id> * eventDict in eventReport) {
            NSNumber * reportIsHistorical = eventDict[MTREventIsHistoricalKey];
            NSNumber * eventNumber = eventDict[MTREventNumberKey];
            XCTAssertEqual(reportIsHistorical.boolValue, eventNumber.unsignedLongLongValue < firstNewEventNumber,
                @"eventNumber: %@, firstNewEventNumber: %llu", eventNumber, firstNewEventNumber);
            historicalEvents += reportIsHistorical.boolValue;
        }

        if (eventReportsReceived >= eventReportsToExpect) {
            [eventReportsFinishedExpectation fulfill];
        }
    };

    for (int i = 0; i < eventReportsToInject; ++i) {
        [device unitTestInjectEventReport:@[ createEventReport() ]];
    }

    [self waitForExpectations:@[ eventReportsFinishedExpectation ] timeout:kTimeoutInSeconds];
    XCTAssertEqual(historicalEvents, 0);

    // Now inject some mix of historical and non-historical events.  Since this
    // includes events with old event numbers, those should get filtered out
    // from reporting.
    const uint64_t expectedHistoricalEvents = 2;
    firstNewEventNumber = eventNumber;
    eventNumber -= expectedHistoricalEvents;
    eventReportsReceived = 0;
    historicalEvents = 0;
    // Events with already-observed event numbers do not get reported.
    eventReportsToExpect = eventReportsToInject - expectedHistoricalEvents;
    eventReportsFinishedExpectation = [self expectationWithDescription:@"Injecting a mix of old and new reports"];

    for (int i = 0; i < eventReportsToInject; ++i) {
        [device unitTestInjectEventReport:@[ createEventReport() ]];
    }

    [self waitForExpectations:@[ eventReportsFinishedExpectation ] timeout:kTimeoutInSeconds];
    XCTAssertEqual(historicalEvents, 0);
}

- (void)test035_TestMTRDeviceSubscriptionNotEstablishedOverXPC
{
    NSString * const MTRDeviceControllerId = @"MTRController";
    __auto_type remoteController = [MTRDeviceController
        sharedControllerWithID:MTRDeviceControllerId
               xpcConnectBlock:^NSXPCConnection * _Nonnull {
                   return nil;
               }];

    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:remoteController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];
    subscriptionExpectation.inverted = YES;

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);

    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        [subscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];
    [self waitForExpectations:@[ subscriptionExpectation ] timeout:5];

    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);
}

- (NSArray<NSDictionary<NSString *, id> *> *)_testAttributeReportWithValue:(unsigned int)testValue
{
    return [self _testAttributeReportWithValue:testValue dataVersion:testValue];
}

- (NSArray<NSDictionary<NSString *, id> *> *)_testAttributeReportWithValue:(unsigned int)testValue dataVersion:(unsigned int)dataVersion
{
    return @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(MTRClusterIDTypeLevelControlID) attributeID:@(MTRAttributeIDTypeClusterLevelControlAttributeCurrentLevelID)],
        MTRDataKey : @ {
            MTRDataVersionKey : @(dataVersion),
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(testValue),
        }
    } ];
}

- (void)test036_TestStorageBehaviorConfiguration
{
    XCTSkip("Skipping due to flakyness/failing. https://github.com/project-chip/connectedhomeip/issues/38724");

    // Use separate queue for timing sensitive test
    dispatch_queue_t queue = dispatch_queue_create("storage-behavior-queue", DISPATCH_QUEUE_SERIAL);

    NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    __block os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;
    __block NSDate * reportEndTime = nil;
    __block NSDate * dataPersistedTime = nil;

    XCTestExpectation * dataPersistedInitial = [self expectationWithDescription:@"data persisted initial"];
    delegate.onReportEnd = ^() {
        os_unfair_lock_lock(&lock);
        if (!reportEndTime) {
            reportEndTime = [NSDate now];
        }
        os_unfair_lock_unlock(&lock);
    };

    delegate.onClusterDataPersisted = ^{
        os_unfair_lock_lock(&lock);
        if (!dataPersistedTime) {
            dataPersistedTime = [NSDate now];
        }
        os_unfair_lock_unlock(&lock);
        [dataPersistedInitial fulfill];
    };

    // Do not subscribe - only inject sequence of reports to control the timing
    delegate.skipSetupSubscription = YES;

    NSTimeInterval baseTestDelayTime = 3;

    // Set up a config of relatively short timers so this test doesn't take too long
    MTRDeviceStorageBehaviorConfiguration * config = [MTRDeviceStorageBehaviorConfiguration
        configurationWithReportToPersistenceDelayTime:baseTestDelayTime
                      reportToPersistenceDelayTimeMax:baseTestDelayTime * 2
                            recentReportTimesMaxCount:5
                  timeBetweenReportsTooShortThreshold:baseTestDelayTime * 0.4
               timeBetweenReportsTooShortMinThreshold:baseTestDelayTime * 0.2
                reportToPersistenceDelayMaxMultiplier:baseTestDelayTime * 5
          deviceReportingExcessivelyIntervalThreshold:baseTestDelayTime * 7];
    [device setStorageBehaviorConfiguration:config];

    [device setDelegate:delegate queue:queue];

    // Use a counter that will be incremented for each report as the value.
    __block unsigned int currentTestValue = 1;

    // Initial setup: Inject report and see that the attribute persisted.  No delay is
    // expected for the first (priming) report.
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    [self waitForExpectations:@[ dataPersistedInitial ] timeout:60];

    XCTestExpectation * dataPersisted1 = [self expectationWithDescription:@"data persisted 1"];
    delegate.onClusterDataPersisted = ^{
        os_unfair_lock_lock(&lock);
        if (!dataPersistedTime) {
            dataPersistedTime = [NSDate now];
        }
        os_unfair_lock_unlock(&lock);
        [dataPersisted1 fulfill];
    };

    // Test 1: Inject report and see that the attribute persisted, with a delay
    reportEndTime = nil;
    dataPersistedTime = nil;
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    [self waitForExpectations:@[ dataPersisted1 ] timeout:60];

    os_unfair_lock_lock(&lock);
    NSTimeInterval reportToPersistenceDelay = [dataPersistedTime timeIntervalSinceDate:reportEndTime];
    os_unfair_lock_unlock(&lock);
    // Check delay exists
    XCTAssertGreaterThan(reportToPersistenceDelay, baseTestDelayTime / 2);
    // Check delay is expectd - use base delay plus small fudge in case of CPU slowness with dispatch_after
    XCTAssertLessThan(reportToPersistenceDelay, baseTestDelayTime * 1.3);

    XCTestExpectation * dataPersisted2 = [self expectationWithDescription:@"data persisted 2"];

    delegate.onClusterDataPersisted = ^{
        os_unfair_lock_lock(&lock);
        if (!dataPersistedTime) {
            dataPersistedTime = [NSDate now];
        }
        os_unfair_lock_unlock(&lock);
        [dataPersisted2 fulfill];
    };

    // Test 2: Inject multiple reports with delay and see that the attribute persisted eventually
    reportEndTime = nil;
    dataPersistedTime = nil;
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    double frequentReportMultiplier = 0.5;
    usleep((useconds_t) (baseTestDelayTime * frequentReportMultiplier * USEC_PER_SEC));
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    usleep((useconds_t) (baseTestDelayTime * frequentReportMultiplier * USEC_PER_SEC));
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    usleep((useconds_t) (baseTestDelayTime * frequentReportMultiplier * USEC_PER_SEC));
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    usleep((useconds_t) (baseTestDelayTime * frequentReportMultiplier * USEC_PER_SEC));
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    // At this point, the threshold for reportToPersistenceDelayTimeMax should have hit, and persistence
    // should have happened with timer running down to persist again with the 5th report above. Need to
    // wait for expectation and immediately clear the onClusterDataPersisted callback

    [self waitForExpectations:@[ dataPersisted2 ] timeout:60];

    os_unfair_lock_lock(&lock);
    reportToPersistenceDelay = [dataPersistedTime timeIntervalSinceDate:reportEndTime];
    os_unfair_lock_unlock(&lock);
    // Check delay exists and approximately reportToPersistenceDelayTimeMax, which is base delay times 2
    XCTAssertGreaterThan(reportToPersistenceDelay, baseTestDelayTime * 2 * 0.9);
    XCTAssertLessThan(reportToPersistenceDelay, baseTestDelayTime * 2 * 1.3); // larger upper limit in case machine is slow

    delegate.onClusterDataPersisted = nil;

    // sleep the base delay interval to allow the onClusterDataPersisted callback to happen.
    usleep((useconds_t) (baseTestDelayTime * 1.1 * USEC_PER_SEC));

    // Test 3: test reporting frequently, and see that the delay time increased
    reportEndTime = nil;
    dataPersistedTime = nil;
    XCTestExpectation * dataPersisted3 = [self expectationWithDescription:@"data persisted 3"];
    delegate.onClusterDataPersisted = ^{
        os_unfair_lock_lock(&lock);
        if (!dataPersistedTime) {
            dataPersistedTime = [NSDate now];
        }
        os_unfair_lock_unlock(&lock);
        [dataPersisted3 fulfill];
    };

    // Set report times with short delay and check that the multiplier is engaged
    [device unitTestSetMostRecentReportTimes:[NSMutableArray arrayWithArray:@[
        [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.3 * 4)],
        [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.3 * 3)],
        [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.3 * 2)],
        [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.3)],
    ]]];

    // Inject final report that makes MTRDevice recalculate delay with multiplier
    [device unitTestInjectAttributeReport:[self _testAttributeReportWithValue:currentTestValue++] fromSubscription:YES];

    [self waitForExpectations:@[ dataPersisted3 ] timeout:60];

    // 0.3 is between 0.4 and 0.2, which should get us at least 50% of the multiplier.
    // The multiplier is 5, which is +400% of the base delay, and so 50% of the multiplier
    // is +200% of the base delay, meaning 3x the base delay.

    os_unfair_lock_lock(&lock);
    reportToPersistenceDelay = [dataPersistedTime timeIntervalSinceDate:reportEndTime];
    os_unfair_lock_unlock(&lock);
    // Check delay exists and at least base delay times 3
    XCTAssertGreaterThan(reportToPersistenceDelay, baseTestDelayTime * 3 * 0.9);
    // upper limit at most max delay times full multiplier + extra in case machine is slow
    XCTAssertLessThan(reportToPersistenceDelay, baseTestDelayTime * 2 * 5 * 1.3);

    // Test 4: test reporting excessively, and see that persistence does not happen until
    // reporting frequency goes back below the threshold
    __auto_type excessiveReportTest = ^(unsigned int testId, NSArray<NSDictionary<NSString *, id> *> * (^reportGenerator)(void), bool expectPersistence) {
        reportEndTime = nil;
        dataPersistedTime = nil;
        XCTestExpectation * dataPersisted = [self expectationWithDescription:[NSString stringWithFormat:@"data persisted %u", testId]];
        dataPersisted.inverted = !expectPersistence;
        delegate.onClusterDataPersisted = ^{
            os_unfair_lock_lock(&lock);
            if (!dataPersistedTime) {
                dataPersistedTime = [NSDate now];
            }
            os_unfair_lock_unlock(&lock);
            [dataPersisted fulfill];
        };

        // Set report times with short delay and check that the multiplier is engaged
        [device unitTestSetMostRecentReportTimes:[NSMutableArray arrayWithArray:@[
            [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.1 * 4)],
            [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.1 * 3)],
            [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.1 * 2)],
            [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 0.1)],
        ]]];

        // Inject report that makes MTRDevice detect the device is reporting excessively
        [device unitTestInjectAttributeReport:reportGenerator() fromSubscription:YES];

        // Now keep reporting excessively for base delay time max times max multiplier, plus a bit more
        NSDate * excessiveStartTime = [NSDate now];
        for (;;) {
            usleep((useconds_t) (baseTestDelayTime * 0.1 * USEC_PER_SEC));
            [device unitTestInjectAttributeReport:reportGenerator() fromSubscription:YES];
            NSTimeInterval elapsed = -[excessiveStartTime timeIntervalSinceNow];
            if (elapsed > (baseTestDelayTime * 2 * 5 * 1.2)) {
                break;
            }
        }

        // Check that persistence has not happened because it's now turned off
        XCTAssertNil(dataPersistedTime);

        // Now force report times to large number, to simulate time passage
        [device unitTestSetMostRecentReportTimes:[NSMutableArray arrayWithArray:@[
            [NSDate dateWithTimeIntervalSinceNow:-(baseTestDelayTime * 10)],
        ]]];

        // And inject a report to trigger MTRDevice to recalculate that this device is no longer
        // reporting excessively
        [device unitTestInjectAttributeReport:reportGenerator() fromSubscription:YES];

        [self waitForExpectations:@[ dataPersisted ] timeout:60];
    };

    excessiveReportTest(
        4, ^{
            return [self _testAttributeReportWithValue:currentTestValue++];
        }, true);

    // Test 5: test reporting excessively with the same value and different data
    // versions, and see that persistence does not happen until reporting
    // frequency goes back below the threshold.
    __block __auto_type dataVersion = currentTestValue;
    // We incremented currentTestValue after injecting the last report.  Make sure all the new
    // reports use that last-reported value.
    __auto_type lastReportedValue = currentTestValue - 1;
    excessiveReportTest(
        5, ^{
            return [self _testAttributeReportWithValue:lastReportedValue dataVersion:dataVersion++];
        }, true);

    // Test 6: test reporting excessively with the same value and same data
    // version, and see that persistence does not happen at all.
    // We incremented dataVersion after injecting the last report.  Make sure all the new
    // reports use that last-reported value.
    __block __auto_type lastReportedDataVersion = dataVersion - 1;
    excessiveReportTest(
        6, ^{
            return [self _testAttributeReportWithValue:lastReportedValue dataVersion:lastReportedDataVersion];
        }, false);

    delegate.onReportEnd = nil;
    delegate.onClusterDataPersisted = nil;
}

- (void)test037_MTRDeviceMultipleDelegatesGetReports
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    // First start with clean slate by removing the MTRDevice and clearing the persisted cache
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    [sController removeDevice:device];
    [sController.controllerDataStore clearAllStoredClusterData];
    NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    // Now recreate device and get subscription primed
    device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    XCTestExpectation * gotReportEnd1 = [self expectationWithDescription:@"Report end  for delegate 1"];
    __auto_type * delegate1 = [[MTRDeviceTestDelegate alloc] init];
    __weak __auto_type weakDelegate1 = delegate1;
    delegate1.onReportEnd = ^{
        [gotReportEnd1 fulfill];
        __strong __auto_type strongDelegate = weakDelegate1;
        strongDelegate.onReportEnd = nil;
    };

    [device addDelegate:delegate1 queue:queue];

    // Use autoreleasepool to dealloc a second delegate upon exiting the scope
    @autoreleasepool {
        // Test that a second delegate can also receive attribute reports
        XCTestExpectation * gotAReport2 = [self expectationWithDescription:@"Report end  for delegate 2"];
        __auto_type * delegate2 = [[MTRDeviceTestDelegate alloc] init];
        __weak __auto_type weakDelegate2 = delegate2;
        delegate2.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
            [gotAReport2 fulfill];
            __strong __auto_type strongDelegate = weakDelegate2;
            strongDelegate.onAttributeDataReceived = nil;
        };

        [device addDelegate:delegate2 queue:queue];

        // Wait just long enough for 1 report
        [self waitForExpectations:@[ gotAReport2 ] timeout:60];

        // Verify that at this point MTRDevice is still seeing 2 delegates
        XCTAssertEqual([device unitTestNonnullDelegateCount], 2);
    }

    [self waitForExpectations:@[ gotReportEnd1 ] timeout:60];

    // Verify that once the entire report comes in from all-clusters, that delegate2 had been dealloced, and MTRDevice no longer sees it
    XCTAssertEqual([device unitTestNonnullDelegateCount], 1);
}

- (void)test038_MTRDeviceMultipleDelegatesInterestedPaths
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    // First start with clean slate by removing the MTRDevice and clearing the persisted cache
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    [sController removeDevice:device];
    [sController.controllerDataStore clearAllStoredClusterData];
    NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    // Now recreate device and get subscription primed
    device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    XCTestExpectation * gotReportEnd1 = [self expectationWithDescription:@"Report end for delegate 1"];

    __auto_type * delegate1 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate1.skipSetupSubscription = YES;
    __weak __auto_type weakDelegate1 = delegate1;
    __block NSUInteger attributesReceived1 = 0;
    delegate1.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        attributesReceived1 += data.count;
    };
    __block NSUInteger eventsReceived1 = 0;
    delegate1.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        eventsReceived1 += data.count;
    };
    delegate1.onReportEnd = ^{
        [gotReportEnd1 fulfill];
        __strong __auto_type strongDelegate = weakDelegate1;
        strongDelegate.onReportEnd = nil;
    };

    // All 9 attributes from endpoint 1, plus 3 from endpoint 2, plus endpoint 3 = total 21
    NSArray * interestedAttributePaths1 = @[
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(111)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(112)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(113)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(12) attributeID:@(121)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(12) attributeID:@(122)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(12) attributeID:@(123)],
        [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(13)],
        [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(21) attributeID:@(211)],
        [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(21) attributeID:@(212)],
        [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(21)],
        @(3),
    ];
    // All 9 event from endpoint 1, plus 3 from endpoint 2, plus endpoint 3 = total 21
    NSArray * interestedEventPaths1 = @[
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(11) eventID:@(111)],
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(11) eventID:@(112)],
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(11) eventID:@(113)],
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(12) eventID:@(121)],
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(12) eventID:@(122)],
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(12) eventID:@(123)],
        [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(13)],
        [MTREventPath eventPathWithEndpointID:@(2) clusterID:@(21) eventID:@(211)],
        [MTREventPath eventPathWithEndpointID:@(2) clusterID:@(21) eventID:@(212)],
        [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(21)],
        @(3),
    ];
    [device addDelegate:delegate1 queue:queue interestedPathsForAttributes:interestedAttributePaths1 interestedPathsForEvents:interestedEventPaths1];

    // Delegate 2
    XCTestExpectation * gotReportEnd2 = [self expectationWithDescription:@"Report end for delegate 2"];
    __auto_type * delegate2 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate2.skipSetupSubscription = YES;
    __weak __auto_type weakDelegate2 = delegate2;
    __block NSUInteger attributesReceived2 = 0;
    delegate2.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        attributesReceived2 += data.count;
    };
    __block NSUInteger eventsReceived2 = 0;
    delegate2.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        eventsReceived2 += data.count;
    };
    delegate2.onReportEnd = ^{
        [gotReportEnd2 fulfill];
        __strong __auto_type strongDelegate = weakDelegate2;
        strongDelegate.onReportEnd = nil;
    };

    // All 9 attributes from endpoint 3
    NSArray * interestedAttributePaths2 = @[
        [MTRClusterPath clusterPathWithEndpointID:@(3) clusterID:@(31)],
        [MTRClusterPath clusterPathWithEndpointID:@(3) clusterID:@(32)],
        [MTRClusterPath clusterPathWithEndpointID:@(3) clusterID:@(33)],
    ];
    // Test empty events (all filtered)
    [device addDelegate:delegate2 queue:queue interestedPathsForAttributes:interestedAttributePaths2 interestedPathsForEvents:@[]];

    // Delegate 3
    XCTestExpectation * gotReportEnd3 = [self expectationWithDescription:@"Report end for delegate 3"];
    __auto_type * delegate3 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate3.skipSetupSubscription = YES;
    __weak __auto_type weakDelegate3 = delegate3;
    __block NSUInteger attributesReceived3 = 0;
    delegate3.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        attributesReceived3 += data.count;
    };
    __block NSUInteger eventsReceived3 = 0;
    delegate3.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        eventsReceived3 += data.count;
    };
    delegate3.onReportEnd = ^{
        [gotReportEnd3 fulfill];
        __strong __auto_type strongDelegate = weakDelegate3;
        strongDelegate.onReportEnd = nil;
    };

    // All 9 events from endpoint 4
    NSArray * interestedEventPaths3 = @[
        [MTRClusterPath clusterPathWithEndpointID:@(4) clusterID:@(41)],
        [MTRClusterPath clusterPathWithEndpointID:@(4) clusterID:@(42)],
        [MTRClusterPath clusterPathWithEndpointID:@(4) clusterID:@(43)],
    ];
    // Test empty attributes (all filtered)
    [device addDelegate:delegate3 queue:queue interestedPathsForAttributes:@[] interestedPathsForEvents:interestedEventPaths3];

    // Delegate 4
    XCTestExpectation * gotReportEnd4 = [self expectationWithDescription:@"Report end for delegate 4"];
    __auto_type * delegate4 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate4.skipSetupSubscription = YES;
    __weak __auto_type weakDelegate4 = delegate4;
    __block NSUInteger attributesReceived4 = 0;
    delegate4.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        attributesReceived4 += data.count;
    };
    __block NSUInteger eventsReceived4 = 0;
    delegate4.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        eventsReceived4 += data.count;
    };
    delegate4.onReportEnd = ^{
        [gotReportEnd4 fulfill];
        __strong __auto_type strongDelegate = weakDelegate4;
        strongDelegate.onReportEnd = nil;
    };

    // Test a fourth delegate that receives everything will get all the reports
    [device addDelegate:delegate4 queue:queue];

    // Inject events first
    NSMutableArray * eventReport = [NSMutableArray array];
    // Construct 36 events with endpoints 1~4, clusters 11 ~ 33, and events 111~333
    for (int i = 1; i <= 4; i++) {
        for (int j = 1; j <= 3; j++) {
            for (int k = 1; k <= 3; k++) {
                int endpointID = i;
                int clusterID = i * 10 + j;
                int eventID = i * 100 + j * 10 + k;
                [eventReport addObject:TestEventResponseValue(@(endpointID), @(clusterID), @(eventID))];
            }
        }
    }
    [device unitTestInjectEventReport:eventReport];

    // Now inject attributes and check that each delegate gets the right set of attributes
    NSMutableArray * attributeReport = [NSMutableArray array];
    // Construct 36 attributes with endpoints 1~4, clusters 11 ~ 33, and attributes 111~333
    for (int i = 1; i <= 4; i++) {
        for (int j = 1; j <= 3; j++) {
            for (int k = 1; k <= 3; k++) {
                int endpointID = i;
                int clusterID = i * 10 + j;
                int attributeID = i * 100 + j * 10 + k;
                int value = attributeID + 10000;
                [attributeReport addObject:TestAttributeResponseValue(@(endpointID), @(clusterID), @(attributeID), value)];
            }
        }
    }
    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    [self waitForExpectations:@[ gotReportEnd1, gotReportEnd2, gotReportEnd3, gotReportEnd4 ] timeout:60];

    XCTAssertEqual(attributesReceived1, 21);
    XCTAssertEqual(eventsReceived1, 21);
    XCTAssertEqual(attributesReceived2, 9);
    XCTAssertEqual(eventsReceived2, 0);
    XCTAssertEqual(attributesReceived3, 0);
    XCTAssertEqual(eventsReceived3, 9);
    XCTAssertEqual(attributesReceived4, 36);
    XCTAssertEqual(eventsReceived4, 36);

    // Now reset the counts, remove delegate1 and verify that only delegates 2~4 got reports
    attributesReceived1 = 0;
    eventsReceived1 = 0;
    attributesReceived2 = 0;
    eventsReceived2 = 0;
    attributesReceived3 = 0;
    eventsReceived3 = 0;
    attributesReceived4 = 0;
    eventsReceived4 = 0;
    [device removeDelegate:delegate1];

    XCTestExpectation * gotReportEnd2again = [self expectationWithDescription:@"Report end for delegate 2 again"];
    delegate2.onReportEnd = ^{
        [gotReportEnd2again fulfill];
        __strong __auto_type strongDelegate = weakDelegate2;
        strongDelegate.onReportEnd = nil;
    };
    XCTestExpectation * gotReportEnd3again = [self expectationWithDescription:@"Report end for delegate 3 again"];
    delegate3.onReportEnd = ^{
        [gotReportEnd3again fulfill];
        __strong __auto_type strongDelegate = weakDelegate3;
        strongDelegate.onReportEnd = nil;
    };
    XCTestExpectation * gotReportEnd4again = [self expectationWithDescription:@"Report end for delegate 4 again"];
    delegate4.onReportEnd = ^{
        [gotReportEnd4again fulfill];
        __strong __auto_type strongDelegate = weakDelegate4;
        strongDelegate.onReportEnd = nil;
    };

    // Construct 36 new events with new timestamps
    [eventReport removeAllObjects];
    for (int i = 1; i <= 4; i++) {
        for (int j = 1; j <= 3; j++) {
            for (int k = 1; k <= 3; k++) {
                int endpointID = i;
                int clusterID = i * 10 + j;
                int eventID = i * 100 + j * 10 + k;
                [eventReport addObject:TestEventResponseValue(@(endpointID), @(clusterID), @(eventID))];
            }
        }
    }
    [device unitTestInjectEventReport:eventReport];

    // Construct 36 new attributes with new values / data versions
    [attributeReport removeAllObjects];
    for (int i = 1; i <= 4; i++) {
        for (int j = 1; j <= 3; j++) {
            for (int k = 1; k <= 3; k++) {
                int endpointID = i;
                int clusterID = i * 10 + j;
                int attributeID = i * 100 + j * 10 + k;
                int value = attributeID + 20000;
                [attributeReport addObject:TestAttributeResponseValue(@(endpointID), @(clusterID), @(attributeID), value)];
            }
        }
    }
    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];
    [self waitForExpectations:@[ gotReportEnd2again, gotReportEnd3again, gotReportEnd4again ] timeout:60];

    XCTAssertEqual(attributesReceived1, 0);
    XCTAssertEqual(eventsReceived1, 0);
    XCTAssertEqual(attributesReceived2, 9);
    XCTAssertEqual(eventsReceived2, 0);
    XCTAssertEqual(attributesReceived3, 0);
    XCTAssertEqual(eventsReceived3, 9);
    XCTAssertEqual(attributesReceived4, 36);
    XCTAssertEqual(eventsReceived4, 36);
}

- (void)test039_GetAllAttributesReport
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    // First start with clean slate by removing the MTRDevice and clearing the persisted cache
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    [sController removeDevice:device];
    [sController.controllerDataStore clearAllStoredClusterData];
    NSDictionary * storedClusterDataAfterClear = [sController.controllerDataStore getStoredClusterDataForNodeID:@(kDeviceId1)];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    // Now recreate device and get subscription primed
    device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    XCTestExpectation * gotReportEnd = [self expectationWithDescription:@"Report end for delegate"];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    __weak __auto_type weakdelegate = delegate;
    __block NSUInteger attributesReceived = 0;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        attributesReceived += data.count;
    };
    delegate.onReportEnd = ^{
        [gotReportEnd fulfill];
        __strong __auto_type strongDelegate = weakdelegate;
        strongDelegate.onReportEnd = nil;
    };

    [device addDelegate:delegate queue:queue];

    // Now inject attributes and check that each delegate gets the right set of attributes
    NSMutableArray * attributeReport = [NSMutableArray array];
    // Construct 36 attributes with endpoints 1~4, clusters 11 ~ 33, and attributes 111~333
    for (int i = 1; i <= 4; i++) {
        for (int j = 1; j <= 3; j++) {
            for (int k = 1; k <= 3; k++) {
                int endpointID = i;
                int clusterID = i * 10 + j;
                int attributeID = i * 100 + j * 10 + k;
                int value = attributeID + 10000;
                [attributeReport addObject:TestAttributeResponseValue(@(endpointID), @(clusterID), @(attributeID), value)];
            }
        }
    }
    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    [self waitForExpectations:@[ gotReportEnd ] timeout:60];

    NSArray * allAttributesReport = [device getAllAttributesReport];

    XCTAssertEqual(allAttributesReport.count, attributeReport.count);

    for (NSDictionary<NSString *, id> * newResponseValueDict in allAttributesReport) {
        MTRAttributePath * newPath = newResponseValueDict[MTRAttributePathKey];
        NSDictionary<NSString *, id> * newDataValueDict = newResponseValueDict[MTRDataKey];
        NSNumber * newValue = newDataValueDict[MTRValueKey];
        XCTAssertNotNil(newValue);

        for (NSDictionary<NSString *, id> * originalResponseValueDict in attributeReport) {
            MTRAttributePath * originalPath = originalResponseValueDict[MTRAttributePathKey];
            // Find same attribute path and compare value
            if ([newPath isEqual:originalPath]) {
                NSDictionary<NSString *, id> * originalDataValueDict = originalResponseValueDict[MTRDataKey];
                NSNumber * originalValue = originalDataValueDict[MTRValueKey];
                XCTAssertNotNil(originalValue);
                XCTAssertEqualObjects(newValue, originalValue);
                continue;
            }
        }
    }
}

- (void)test040_AttributeValueExpectationSatisfaction
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];

    __auto_type * testData = @[
        @{
            @"expected" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(7),
            },
            @"observed" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(7)
            },
            // Equal unsigned integer should satisfy expectation.
            @"expectedComparison" : @(YES),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(7),
            },
            @"observed" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(9),
            },
            // Unequal unsigned integer should not satisfy expectation
            @"expectedComparison" : @(NO),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(7),
            },
            @"observed" : @ {
                MTRTypeKey : MTRSignedIntegerValueType,
                MTRValueKey : @(7),
            },
            // A signed integer does not satisfy expectation for an unsigned integer.
            @"expectedComparison" : @(NO),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRNullValueType,
            },
            @"observed" : @ {
                MTRTypeKey : MTRNullValueType,
            },
            // Null satisfies expectation for null.
            @"expectedComparison" : @(YES),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(7),
                        }
                    },
                ],
            },
            // A longer list does not satisfy expectation for a shorter array.
            @"expectedComparison" : @(NO),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(7),
                        }
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                ],
            },
            // A shorter list does not satisfy expectation for a longer array.
            @"expectedComparison" : @(NO),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                ],
            },
            // An observed array identical to an expected one satisfies the expectation.
            @"expectedComparison" : @(YES),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        }
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(5),
                        }
                    },
                ],
            },
            // An array with entries in a different order does not satisfy the expectation.
            @"expectedComparison" : @(NO),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        },
                    },
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUTF8StringValueType,
                            MTRValueKey : @("abc"),
                        },
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        },
                    },
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUTF8StringValueType,
                            MTRValueKey : @("abc"),
                        },
                    },
                ],
            },
            // A struct that has the same fields in the same order satisfiess the
            // expectation.
            @"expectedComparison" : @(YES),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        },
                    },
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUTF8StringValueType,
                            MTRValueKey : @("abc"),
                        },
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        },
                    },
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUTF8StringValueType,
                            MTRValueKey : @("abcd"),
                        },
                    },
                ],
            },
            // A struct that has different fields in the same order does not
            // satisfy the expectation.
            @"expectedComparison" : @(NO),
        },
        @{
            @"expected" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        },
                    },
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUTF8StringValueType,
                            MTRValueKey : @("abc"),
                        },
                    },
                ],
            },
            @"observed" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUTF8StringValueType,
                            MTRValueKey : @("abc"),
                        },
                    },
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(6),
                        },
                    },
                ],
            },
            // A struct that has the same fields in a different order satisfies
            // the expectation.
            @"expectedComparison" : @(YES),
        },
    ];

    for (NSDictionary * test in testData) {
        XCTAssertEqual([device _attributeDataValue:test[@"observed"] satisfiesValueExpectation:test[@"expected"]], [test[@"expectedComparison"] boolValue],
            "observed: %@, expected: %@", test[@"observed"], test[@"expected"]);
    }
}

- (void)test041_AttributeDataValueValidation
{
    __auto_type * testData = @[
        @{
            @"input" : @ {
                MTRTypeKey : MTRSignedIntegerValueType,
                MTRValueKey : @(-5),
            },
            // -5 is a valid signed integer.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRSignedIntegerValueType,
                MTRValueKey : @ {},
            },
            // A dictionary is not a valid signed integer.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(7),
            },
            // 7 is a valid unsigned integer.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @("abc"),
            },
            // "abc" is not an unsigned integer.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRBooleanValueType,
                MTRValueKey : @(YES),
            },
            // YES is a boolean.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRBooleanValueType,
                MTRValueKey : [NSData data],
            },
            // NSData is not a boolean integer.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRFloatValueType,
                MTRValueKey : @(8),
            },
            // 8 is a valid float.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRFloatValueType,
                MTRValueKey : @(8.5),
            },
            // 8.5 is a valid float.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRFloatValueType,
                MTRValueKey : @[],
            },
            // An array is not a float.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRDoubleValueType,
                MTRValueKey : @(180),
            },
            // 180 is a valid double.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRDoubleValueType,
                MTRValueKey : @(9.5),
            },
            // 9.5 is a valid double.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRDoubleValueType,
                MTRValueKey : [NSDate date],
            },
            // A date is not a double.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRNullValueType,
            },
            // This is a valid null value.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRUTF8StringValueType,
                MTRValueKey : @("def"),
            },
            // "def" is a valid string.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRUTF8StringValueType,
                MTRValueKey : [NSData data],
            },
            // NSData is not a string.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTROctetStringValueType,
                MTRValueKey : [NSData data],
            },
            // NSData is an octet string.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTROctetStringValueType,
                MTRValueKey : @(7),
            },
            // 7 is not an octet string.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTROctetStringValueType,
                MTRValueKey : @("abc"),
            },
            // "abc" is not an octet string.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[],
            },
            // This is a valid empty structure.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[],
            },
            // This is a valid empty structure.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(7),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRNullValueType
                        },
                    },
                ],
            },
            // This is a valid structure, one null field.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(1),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRNullValueType
                        },
                    },
                    @{
                        MTRContextTagKey : @(2),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(9)
                        },
                    },
                ],
            },
            // This is a valid structure with two fields.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @(19),
            },
            // 19 is not a structure.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRNullValueType
                        },
                    },
                ],
            },
            // Field does not have a context tag.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(7),
                    },
                ],
            },
            // Field does not have a value.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(7),
                        MTRDataKey : @(5),
                    },
                ],
            },
            // Field value is a number, not a data-value
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(7),
                        MTRDataKey : @[],
                    },
                ],
            },
            // Field value is an array, not a data-value
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @(7),
                        MTRDataKey : @ {},
                    },
                ],
            },
            // Field value is an invalid data-value
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{
                        MTRContextTagKey : @("abc"),
                        MTRDataKey : @ {
                            MTRTypeKey : MTRNullValueType
                        },
                    },
                ],
            },
            // Tag is not a number.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[],
            },
            // This is a valid empty array.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRNullValueType
                        },
                    },
                ],
            },
            // This is an array with a single null value in it.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(8),
                        },
                    },
                    @{
                        MTRDataKey : @ {
                            MTRTypeKey : MTRUnsignedIntegerValueType,
                            MTRValueKey : @(10),
                        },
                    },
                ],
            },
            // This is an array with two integers in it.
            @"valid" : @(YES),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[
                    @{
                        MTRTypeKey : MTRUnsignedIntegerValueType,
                        MTRValueKey : @(8),
                    },
                ],
            },
            // This does not have a proper array-value in the array: missing MTRDataKey.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[ @(7) ],
            },
            // This does not have a proper array-value in the array: not a dictionary.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {
                MTRTypeKey : MTRArrayValueType,
                MTRValueKey : @[ @{} ],
            },
            // This does not have a proper array-value in the array: empty
            // dictionary, so no MTRDataKey.
            @"valid" : @(NO),
        },
    ];

    for (NSDictionary * test in testData) {
        XCTAssertEqual(MTRDataValueDictionaryIsWellFormed(test[@"input"]), [test[@"valid"] boolValue],
            "input: %@", test[@"input"]);
    }
}

- (void)test042_AttributeReportWellFormedness
{
    __auto_type * testData = @[
        @{
            @"input" : @[],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(YES),
                    },
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(YES),
                    },
                },
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(1)],
                    MTRErrorKey : [NSError errorWithDomain:MTRErrorDomain code:0 userInfo:nil],
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                },
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(1)],
                    MTRErrorKey : [NSError errorWithDomain:MTRErrorDomain code:0 userInfo:nil],
                },
            ],
            // Missing both error and data
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @("abc"),
                    },
                },
            ],
            // Data dictionary is broken.
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(YES),
                        MTRDataVersionKey : @(5),
                    },
                    MTRPreviousDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(NO),
                        MTRDataVersionKey : @(4),
                    },
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(YES),
                        MTRDataVersionKey : @"5",
                    },
                },
            ],
            // Data version is not a number.
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(6) attributeID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(YES),
                    },
                    MTRPreviousDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @("abc"),
                    },
                },
            ],
            // Previous value is broken.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {},
            // Input is not an array.
            @"valid" : @(NO),
        },
    ];

    for (NSDictionary * test in testData) {
        XCTAssertEqual(MTRAttributeReportIsWellFormed(test[@"input"]), [test[@"valid"] boolValue],
            "input: %@", test[@"input"]);
    }
}

- (void)test043_EventReportWellFormedness
{
    __auto_type * testData = @[
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRErrorKey : [NSError errorWithDomain:MTRErrorDomain code:0 userInfo:nil],
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // No fields
                    },
                    MTREventNumberKey : @(5),
                    MTREventPriorityKey : @(MTREventPriorityInfo),
                    MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
                    MTREventTimestampDateKey : [NSDate now],
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // No fields
                    },
                    MTREventNumberKey : @(5),
                    MTREventPriorityKey : @(MTREventPriorityInfo),
                    MTREventTimeTypeKey : @(MTREventTimeTypeSystemUpTime),
                    MTREventSystemUpTimeKey : @(5),
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // No fields
                    },
                    MTREventNumberKey : @(5),
                    MTREventPriorityKey : @(MTREventPriorityInfo),
                    MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
                    MTREventTimestampDateKey : @(5),
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            // Wrong date type
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // No fields
                    },
                    MTREventNumberKey : @("abc"),
                    MTREventPriorityKey : @(MTREventPriorityInfo),
                    MTREventTimeTypeKey : @(MTREventTimeTypeSystemUpTime),
                    MTREventSystemUpTimeKey : @(5),
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            // Wrong type of EventNumber
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // No fields
                    },
                    MTREventNumberKey : @(5),
                    MTREventPriorityKey : @("abc"),
                    MTREventTimeTypeKey : @(MTREventTimeTypeSystemUpTime),
                    MTREventSystemUpTimeKey : @(5),
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            // Wrong type of EventPriority
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(0) clusterID:@(6) eventID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // No fields
                    },
                    MTREventNumberKey : @(5),
                    MTREventPriorityKey : @(MTREventPriorityInfo),
                    MTREventTimeTypeKey : @("abc"),
                    MTREventSystemUpTimeKey : @(5),
                    MTREventIsHistoricalKey : @(NO),
                },
            ],
            // Wrong type of EventTimeType
            @"valid" : @(NO),
        },
        @{
            @"input" : @[ @(5) ],
            // Wrong type of data entirely.
            @"valid" : @(NO),
        },
        @{
            @"input" : @ {},
            // Not even an array.
            @"valid" : @(NO),
        },
    ];

    for (NSDictionary * test in testData) {
        XCTAssertEqual(MTREventReportIsWellFormed(test[@"input"]), [test[@"valid"] boolValue],
            "input: %@", test[@"input"]);
    }
}

- (void)test044_InvokeResponseWellFormedness
{
    __auto_type * testData = @[
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                },
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                },
            ],
            // Multiple responses
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                    MTRErrorKey : [NSError errorWithDomain:MTRErrorDomain code:0 userInfo:nil],
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // Empty structure, valid
                    },
                },
            ],
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    @"commandPath" : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                    @"data" : @ {
                        @"type" : @"Structure",
                        @"value" : @[], // Empty structure, valid
                    },
                },
            ],
            // Same as the previous test, but not using the SDK string constants
            @"valid" : @(YES),
        },
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRStructureValueType,
                        MTRValueKey : @[], // Empty structure, valid
                    },
                    MTRErrorKey : [NSError errorWithDomain:MTRErrorDomain code:0 userInfo:nil],
                },
            ],
            // Having both data and error not valid.
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                    MTRDataKey : @ {
                        MTRTypeKey : MTRUnsignedIntegerValueType,
                        MTRValueKey : @(5),
                    },
                },
            ],
            // Data is not a struct.
            @"valid" : @(NO),
        },
        @{
            @"input" : @[
                @{
                    MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:@(0) clusterID:@(6) commandID:@(0)],
                    MTRDataKey : @(6),
                },
            ],
            // Data is not a data-value at all..
            @"valid" : @(NO),
        },
    ];

    for (NSDictionary * test in testData) {
        XCTAssertEqual(MTRInvokeResponseIsWellFormed(test[@"input"]), [test[@"valid"] boolValue],
            "input: %@", test[@"input"]);
    }
}

- (void)test045_MTRDeviceInvokeGroups
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    // First test: Do an invoke with a single group with three commands, ensure
    // that we get reasonable responses for them all.

    __auto_type * onPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                           commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)];
    __auto_type * togglePath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                               clusterID:@(MTRClusterIDTypeOnOffID)
                                                               commandID:@(MTRCommandIDTypeClusterOnOffCommandToggleID)];
    __auto_type * offPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                            clusterID:@(MTRClusterIDTypeOnOffID)
                                                            commandID:@(MTRCommandIDTypeClusterOnOffCommandOffID)];

    __auto_type * onCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:onPath commandFields:nil requiredResponse:nil];
    __auto_type * toggleCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:togglePath commandFields:nil requiredResponse:nil];
    __auto_type * offCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:offPath commandFields:nil requiredResponse:nil];

    XCTestExpectation * simpleInvokeDone = [self expectationWithDescription:@"Invoke of a single 3-command group done"];
    [device invokeCommands:@[ @[ onCommand, toggleCommand, offCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    // Successful invoke is represented as a value with the relevant
                    // command path and neither data nor error.
                    __auto_type expectedValues = @[
                        @ { MTRCommandPathKey : onPath },
                        @ { MTRCommandPathKey : togglePath },
                        @ { MTRCommandPathKey : offPath },
                    ];
                    XCTAssertEqualObjects(values, expectedValues);
                    [simpleInvokeDone fulfill];
                }];

    // 3 commands, so use triple the timeout.
    [self waitForExpectations:@[ simpleInvokeDone ] timeout:(3 * kTimeoutInSeconds)];

    // Second test: Do an invoke with three groups.  First command in the first
    // group fails, but we should still run all commands in that group.  We
    // should not run any commands in any other groups.
    __auto_type * failingTogglePath = [MTRCommandPath commandPathWithEndpointID:@(1000) // No such endpoint
                                                                      clusterID:@(MTRClusterIDTypeOnOffID)
                                                                      commandID:@(MTRCommandIDTypeClusterOnOffCommandToggleID)];
    __auto_type * failingToggleCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:failingTogglePath commandFields:nil requiredResponse:nil];

    XCTestExpectation * failingWithStatusInvokeDone = [self expectationWithDescription:@"Invoke of commands where one fails with a status done"];
    [device invokeCommands:@[ @[ failingToggleCommand, offCommand ], @[ onCommand, toggleCommand ], @[ failingToggleCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    // We should not have anything for groups after the first one
                    XCTAssertEqual(values.count, 2);
                    NSDictionary<NSString *, id> * firstValue = values[0];
                    XCTAssertEqualObjects(firstValue[MTRCommandPathKey], failingTogglePath);
                    XCTAssertNil(firstValue[MTRDataKey]);
                    XCTAssertNotNil(firstValue[MTRErrorKey]);
                    XCTAssertTrue([MTRErrorTestUtils error:firstValue[MTRErrorKey] isInteractionModelError:MTRInteractionErrorCodeUnsupportedEndpoint]);

                    XCTAssertEqualObjects(values[1], @ { MTRCommandPathKey : offPath });

                    [failingWithStatusInvokeDone fulfill];
                }];

    // 2 commands actually run, so use double the timeout.
    [self waitForExpectations:@[ failingWithStatusInvokeDone ] timeout:(2 * kTimeoutInSeconds)];

    // Third test: Do an invoke with three groups.  One of the commands in the
    // first group expects a data response but gets a status, which should be
    // treated as a failure.
    __auto_type * onCommandExpectingData = [[MTRCommandWithRequiredResponse alloc] initWithPath:onPath commandFields:nil requiredResponse:@{
        @(0) : @ {
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(0),
        }
    }];

    XCTestExpectation * failingWithMissingDataInvokeDone = [self expectationWithDescription:@"Invoke of commands where one fails with missing data done"];
    [device invokeCommands:@[ @[ toggleCommand, onCommandExpectingData, offCommand ], @[ onCommand, toggleCommand ], @[ failingToggleCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    // We should not have anything for groups after the first one
                    __auto_type * expectedValues = @[
                        @ { MTRCommandPathKey : togglePath },
                        @ { MTRCommandPathKey : onPath },
                        @ { MTRCommandPathKey : offPath },
                    ];
                    XCTAssertEqualObjects(values, expectedValues);

                    [failingWithMissingDataInvokeDone fulfill];
                }];

    // 3 commands actually run, so use triple the timeout.
    [self waitForExpectations:@[ failingWithMissingDataInvokeDone ] timeout:(3 * kTimeoutInSeconds)];

    // Fourth test: do an invoke with two groups.  One of the commands in the
    // first group expects to not get a falure status and gets data, which
    // should be treated as success.
    __auto_type * updateFabricLabelPath = [MTRCommandPath commandPathWithEndpointID:@(0)
                                                                          clusterID:@(MTRClusterIDTypeOperationalCredentialsID)
                                                                          commandID:@(MTRCommandIDTypeClusterOperationalCredentialsCommandUpdateFabricLabelID)];
    __auto_type * nocResponsePath = [MTRCommandPath commandPathWithEndpointID:@(0)
                                                                    clusterID:@(MTRClusterIDTypeOperationalCredentialsID)
                                                                    commandID:@(MTRCommandIDTypeClusterOperationalCredentialsCommandNOCResponseID)];
    __auto_type * updateFabricLabelFields = @{
        MTRTypeKey : MTRStructureValueType,
        MTRValueKey : @[
            @{
                MTRContextTagKey : @(0),
                MTRDataKey : @ {
                    MTRTypeKey : MTRUTF8StringValueType,
                    MTRValueKey : @"newlabel",
                },
            },
        ]
    };
    __auto_type * updateFabricLabelNotExpectingFailureCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:updateFabricLabelPath commandFields:updateFabricLabelFields requiredResponse:nil];

    XCTestExpectation * updateFabricLabelNotExpectingFailureExpectation = [self expectationWithDescription:@"Invoke of commands where no failure is expected and data response is received done"];
    [device invokeCommands:@[ @[ updateFabricLabelNotExpectingFailureCommand, onCommand ], @[ offCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, 3);

                    NSDictionary<NSString *, id> * updateFabricLabelResponse = values[0];
                    XCTAssertEqualObjects(updateFabricLabelResponse[MTRCommandPathKey], nocResponsePath);
                    NSDictionary<NSString *, id> * responseData = updateFabricLabelResponse[MTRDataKey];
                    XCTAssertEqualObjects(responseData[MTRTypeKey], MTRStructureValueType);
                    NSArray<NSDictionary<NSString *, id> *> * responseFields = responseData[MTRValueKey];
                    XCTAssertTrue(responseFields.count > 0);

                    for (NSDictionary<NSString *, id> * field in responseFields) {
                        if ([@(0) isEqual:field[MTRContextTagKey]]) {
                            // Check that this in fact succeeded.
                            NSDictionary<NSString *, id> * fieldValue = field[MTRDataKey];
                            XCTAssertEqualObjects(fieldValue[MTRTypeKey], MTRUnsignedIntegerValueType);
                            XCTAssertEqualObjects(fieldValue[MTRValueKey], @(MTROperationalCredentialsNodeOperationalCertStatusOK));
                        }
                    }

                    XCTAssertEqualObjects(values[1], @ { MTRCommandPathKey : onPath });
                    XCTAssertEqualObjects(values[2], @ { MTRCommandPathKey : offPath });

                    [updateFabricLabelNotExpectingFailureExpectation fulfill];
                }];

    // 3 commands actually run, so use triple the timeout.
    [self waitForExpectations:@[ updateFabricLabelNotExpectingFailureExpectation ] timeout:(3 * kTimeoutInSeconds)];

    // Fifth test: do an invoke with two groups.  One of the commands in the
    // first group expects to get a data response and gets it, which should be
    // treated as success.
    __auto_type * updateFabricLabelExpectingOKCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:updateFabricLabelPath commandFields:updateFabricLabelFields requiredResponse:@{
        @(0) : @ {
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(MTROperationalCredentialsNodeOperationalCertStatusOK),
        },
    }];

    XCTestExpectation * updateFabricLabelExpectingOKExpectation = [self expectationWithDescription:@"Invoke of commands where data response is expected and received done"];
    [device invokeCommands:@[ @[ updateFabricLabelExpectingOKCommand, onCommand ], @[ offCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, 3);

                    NSDictionary<NSString *, id> * updateFabricLabelResponse = values[0];
                    XCTAssertEqualObjects(updateFabricLabelResponse[MTRCommandPathKey], nocResponsePath);
                    NSDictionary<NSString *, id> * responseData = updateFabricLabelResponse[MTRDataKey];
                    XCTAssertEqualObjects(responseData[MTRTypeKey], MTRStructureValueType);
                    NSArray<NSDictionary<NSString *, id> *> * responseFields = responseData[MTRValueKey];
                    XCTAssertTrue(responseFields.count > 0);

                    for (NSDictionary<NSString *, id> * field in responseFields) {
                        if ([@(0) isEqual:field[MTRContextTagKey]]) {
                            // Check that this in fact succeeded.
                            NSDictionary<NSString *, id> * fieldValue = field[MTRDataKey];
                            XCTAssertEqualObjects(fieldValue[MTRTypeKey], MTRUnsignedIntegerValueType);
                            XCTAssertEqualObjects(fieldValue[MTRValueKey], @(MTROperationalCredentialsNodeOperationalCertStatusOK));
                        }
                    }

                    XCTAssertEqualObjects(values[1], @ { MTRCommandPathKey : onPath });
                    XCTAssertEqualObjects(values[2], @ { MTRCommandPathKey : offPath });

                    [updateFabricLabelExpectingOKExpectation fulfill];
                }];

    // 3 commands actually run, so use triple the timeout.
    [self waitForExpectations:@[ updateFabricLabelExpectingOKExpectation ] timeout:(3 * kTimeoutInSeconds)];

    // Sixth test: do an invoke with two groups.  One of the commands in the
    // first group expects to get a data response with a field that it does not get, which should be
    // treated as failure.
    __auto_type * updateFabricLabelExpectingNonexistentFieldCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:updateFabricLabelPath commandFields:updateFabricLabelFields requiredResponse:@{
        @(20) : @ {
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(MTROperationalCredentialsNodeOperationalCertStatusOK),
        },
    }];

    XCTestExpectation * updateFabricLabelExpectingNonexistentFieldExpectation = [self expectationWithDescription:@"Invoke of commands where data response is expected but the received one is missing a field done"];
    [device invokeCommands:@[ @[ updateFabricLabelExpectingNonexistentFieldCommand, onCommand ], @[ offCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, 2);

                    NSDictionary<NSString *, id> * updateFabricLabelResponse = values[0];
                    XCTAssertEqualObjects(updateFabricLabelResponse[MTRCommandPathKey], nocResponsePath);
                    NSDictionary<NSString *, id> * responseData = updateFabricLabelResponse[MTRDataKey];
                    XCTAssertEqualObjects(responseData[MTRTypeKey], MTRStructureValueType);
                    NSArray<NSDictionary<NSString *, id> *> * responseFields = responseData[MTRValueKey];
                    XCTAssertTrue(responseFields.count > 0);

                    for (NSDictionary<NSString *, id> * field in responseFields) {
                        if ([@(0) isEqual:field[MTRContextTagKey]]) {
                            // Check that this in fact succeeded.
                            NSDictionary<NSString *, id> * fieldValue = field[MTRDataKey];
                            XCTAssertEqualObjects(fieldValue[MTRTypeKey], MTRUnsignedIntegerValueType);
                            XCTAssertEqualObjects(fieldValue[MTRValueKey], @(MTROperationalCredentialsNodeOperationalCertStatusOK));
                        }
                    }

                    XCTAssertEqualObjects(values[1], @ { MTRCommandPathKey : onPath });

                    [updateFabricLabelExpectingNonexistentFieldExpectation fulfill];
                }];

    // 2 commands actually run, so use double the timeout.
    [self waitForExpectations:@[ updateFabricLabelExpectingNonexistentFieldExpectation ] timeout:(2 * kTimeoutInSeconds)];

    // Seventh test: do an invoke with two groups.  One of the commands in the    // first group expects to get a data response with a field value that does
    // not match what it gets, which should be treated as a failure.
    __auto_type * updateFabricLabelExpectingWrongValueCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:updateFabricLabelPath commandFields:updateFabricLabelFields requiredResponse:@{
        @(0) : @ {
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(MTROperationalCredentialsNodeOperationalCertStatusFabricConflict),
        },
    }];

    XCTestExpectation * updateFabricLabelExpectingWrongValueExpectation = [self expectationWithDescription:@"Invoke of commands where data response is expected but with the wrong value done"];
    [device invokeCommands:@[ @[ updateFabricLabelExpectingWrongValueCommand, onCommand ], @[ offCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, 2);

                    NSDictionary<NSString *, id> * updateFabricLabelResponse = values[0];
                    XCTAssertEqualObjects(updateFabricLabelResponse[MTRCommandPathKey], nocResponsePath);
                    NSDictionary<NSString *, id> * responseData = updateFabricLabelResponse[MTRDataKey];
                    XCTAssertEqualObjects(responseData[MTRTypeKey], MTRStructureValueType);
                    NSArray<NSDictionary<NSString *, id> *> * responseFields = responseData[MTRValueKey];
                    XCTAssertTrue(responseFields.count > 0);

                    for (NSDictionary<NSString *, id> * field in responseFields) {
                        if ([@(0) isEqual:field[MTRContextTagKey]]) {
                            // Check that this in fact succeeded.
                            NSDictionary<NSString *, id> * fieldValue = field[MTRDataKey];
                            XCTAssertEqualObjects(fieldValue[MTRTypeKey], MTRUnsignedIntegerValueType);
                            XCTAssertEqualObjects(fieldValue[MTRValueKey], @(MTROperationalCredentialsNodeOperationalCertStatusOK));
                        }
                    }

                    XCTAssertEqualObjects(values[1], @ { MTRCommandPathKey : onPath });

                    [updateFabricLabelExpectingWrongValueExpectation fulfill];
                }];

    // 2 commands actually run, so use double the timeout.
    [self waitForExpectations:@[ updateFabricLabelExpectingWrongValueExpectation ] timeout:(2 * kTimeoutInSeconds)];
}

#pragma mark - Helpers shared by the invokeCommands: grouping tests

static MTRDeviceDataValueDictionary MTRTestUnsignedFieldStructure(NSArray<NSNumber *> * values)
{
    NSMutableArray<NSDictionary<NSString *, id> *> * fields = [NSMutableArray arrayWithCapacity:values.count];
    for (NSUInteger i = 0; i < values.count; i++) {
        [fields addObject:@{
            MTRContextTagKey : @(i),
            MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : values[i] },
        }];
    }
    return @ { MTRTypeKey : MTRStructureValueType, MTRValueKey : fields };
}

static MTRCommandWithRequiredResponse * MTRTestCommand(NSNumber * endpointID, NSNumber * clusterID, NSNumber * commandID,
    MTRDeviceDataValueDictionary _Nullable commandFields)
{
    __auto_type * path = [MTRCommandPath commandPathWithEndpointID:endpointID clusterID:clusterID commandID:commandID];
    return [[MTRCommandWithRequiredResponse alloc] initWithPath:path commandFields:commandFields requiredResponse:nil];
}

// all-clusters-app advertises MaxPathsPerInvoke == 5, so these six split 5 + 1; the endpoint 2 command is
// first so the first chunk spans two endpoints.
static NSArray<MTRCommandWithRequiredResponse *> * MTRTestLightingCommandBurst(void)
{
    return @[
        MTRTestCommand(@(2), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOnID), nil),
        MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOnID), nil),
        MTRTestCommand(@(1), @(MTRClusterIDTypeLevelControlID), @(MTRCommandIDTypeClusterLevelControlCommandMoveToLevelID),
            MTRTestUnsignedFieldStructure(@[ @(128), @(0), @(0), @(0) ])),
        MTRTestCommand(@(1), @(MTRClusterIDTypeColorControlID), @(MTRCommandIDTypeClusterColorControlCommandMoveToColorID),
            MTRTestUnsignedFieldStructure(@[ @(0x4000), @(0x4000), @(0), @(0), @(0) ])),
        MTRTestCommand(@(1), @(MTRClusterIDTypeColorControlID),
            @(MTRCommandIDTypeClusterColorControlCommandMoveToColorTemperatureID),
            MTRTestUnsignedFieldStructure(@[ @(250), @(0), @(0), @(0) ])),
        MTRTestCommand(@(1), @(MTRClusterIDTypeLevelControlID),
            @(MTRCommandIDTypeClusterLevelControlCommandMoveToLevelWithOnOffID),
            MTRTestUnsignedFieldStructure(@[ @(200), @(0), @(0), @(0) ])),
    ];
}

static NSArray<MTRCommandPath *> * MTRTestCommandPaths(NSArray<MTRCommandWithRequiredResponse *> * commands)
{
    NSMutableArray<MTRCommandPath *> * paths = [NSMutableArray arrayWithCapacity:commands.count];
    for (MTRCommandWithRequiredResponse * command in commands) {
        [paths addObject:command.path];
    }
    return paths;
}

- (void)test045b_MTRDeviceInvokeGroupExceedingMaxPathsPerInvoke
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * commandGroup = MTRTestLightingCommandBurst();
    __auto_type * expectedPaths = MTRTestCommandPaths(commandGroup);

    XCTestExpectation * chunkedInvokeDone = [self expectationWithDescription:@"Invoke of a group exceeding max paths per invoke done"];
    [device invokeCommands:@[ commandGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, expectedPaths.count);
                    for (NSUInteger i = 0; i < values.count; i++) {
                        XCTAssertEqualObjects(values[i], @ { MTRCommandPathKey : expectedPaths[i] });
                    }

                    [chunkedInvokeDone fulfill];
                }];

    [self waitForExpectations:@[ chunkedInvokeDone ] timeout:(6 * kTimeoutInSeconds)];
}

- (void)test045c_MTRDeviceInvokeGroupWithRepeatedCommandPath
{
    // Packed into one message the server would reject all three; the repeat is non-adjacent on purpose.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * onPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                           commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)];
    __auto_type * togglePath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                               clusterID:@(MTRClusterIDTypeOnOffID)
                                                               commandID:@(MTRCommandIDTypeClusterOnOffCommandToggleID)];
    __auto_type * repeatedGroup = @[
        [[MTRCommandWithRequiredResponse alloc] initWithPath:onPath commandFields:nil requiredResponse:nil],
        [[MTRCommandWithRequiredResponse alloc] initWithPath:togglePath commandFields:nil requiredResponse:nil],
        [[MTRCommandWithRequiredResponse alloc] initWithPath:onPath commandFields:nil requiredResponse:nil],
    ];

    XCTestExpectation * repeatedInvokeDone = [self expectationWithDescription:@"Invoke of a group with a repeated command path done"];
    [device invokeCommands:@[ repeatedGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqualObjects(values, (@[
                        @ { MTRCommandPathKey : onPath },
                        @ { MTRCommandPathKey : togglePath },
                        @ { MTRCommandPathKey : onPath },
                    ]));

                    [repeatedInvokeDone fulfill];
                }];

    [self waitForExpectations:@[ repeatedInvokeDone ] timeout:(4 * kTimeoutInSeconds)];
}

- (void)test045d_MTRDeviceInvokeGroupFailureSpanningChunks
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSMutableArray<MTRCommandWithRequiredResponse *> * firstGroup = [MTRTestLightingCommandBurst() mutableCopy];
    __auto_type * failing = firstGroup[2];
    firstGroup[2] = [[MTRCommandWithRequiredResponse alloc] initWithPath:failing.path
                                                           commandFields:failing.commandFields
                                                        requiredResponse:@{
                                                            @(0) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(0) }
                                                        }];
    __auto_type * secondGroup = @[ MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOffID), nil) ];

    __auto_type * expectedPaths = MTRTestCommandPaths(firstGroup);

    XCTestExpectation * invokeDone = [self expectationWithDescription:@"Invoke of a chunked group containing a failure done"];
    [device invokeCommands:@[ firstGroup, secondGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, expectedPaths.count);
                    for (NSUInteger i = 0; i < values.count; i++) {
                        XCTAssertEqualObjects(values[i], @ { MTRCommandPathKey : expectedPaths[i] });
                    }

                    [invokeDone fulfill];
                }];

    [self waitForExpectations:@[ invokeDone ] timeout:(7 * kTimeoutInSeconds)];
}

#ifdef DEBUG
- (void)test045e_MTRDeviceInvokeGroupSendsOneMessagePerChunk
{
    // Counts messages actually sent; one-command-per-message would give three and six.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * burst = MTRTestLightingCommandBurst();
    __auto_type * singleChunkGroup = [burst subarrayWithRange:NSMakeRange(1, 3)];

    [MTRBaseDevice unitTestResetInvokeRequestMessageCount];
    XCTestExpectation * singleChunkDone = [self expectationWithDescription:@"Invoke of a group fitting in one message done"];
    [device invokeCommands:@[ singleChunkGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertEqual(values.count, singleChunkGroup.count);
                    XCTAssertEqual([MTRBaseDevice unitTestInvokeRequestMessageCount], 1);
                    [singleChunkDone fulfill];
                }];
    [self waitForExpectations:@[ singleChunkDone ] timeout:(4 * kTimeoutInSeconds)];

    __auto_type * twoChunkGroup = burst;

    [MTRBaseDevice unitTestResetInvokeRequestMessageCount];
    XCTestExpectation * twoChunkDone = [self expectationWithDescription:@"Invoke of a group needing two messages done"];
    [device invokeCommands:@[ twoChunkGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertEqual(values.count, twoChunkGroup.count);
                    XCTAssertEqual([MTRBaseDevice unitTestInvokeRequestMessageCount], 2);
                    [twoChunkDone fulfill];
                }];
    [self waitForExpectations:@[ twoChunkDone ] timeout:(7 * kTimeoutInSeconds)];
}

- (void)test045g_MTRDeviceInvokeGroupAgainstPeerWithoutBatching
{
    // all-clusters-app advertises 5, so the path a peer advertising 1 takes — a message per command, with no
    // CommandRef, and responses resolved by request order rather than by ref — is otherwise never exercised.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * commandGroup = [MTRTestLightingCommandBurst() subarrayWithRange:NSMakeRange(1, 3)];
    __auto_type * expectedPaths = MTRTestCommandPaths(commandGroup);

    [MTRBaseDevice unitTestSetMaxPathsPerInvokeOverride:1];
    [MTRBaseDevice unitTestResetInvokeRequestMessageCount];
    XCTestExpectation * invokeDone = [self expectationWithDescription:@"Invoke against a peer without batching done"];
    [device invokeCommands:@[ commandGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    // One message per command, and every response still landed on the right command.
                    XCTAssertEqual([MTRBaseDevice unitTestInvokeRequestMessageCount], commandGroup.count);
                    XCTAssertEqual(values.count, expectedPaths.count);
                    for (NSUInteger i = 0; i < values.count; i++) {
                        XCTAssertEqualObjects(values[i], @ { MTRCommandPathKey : expectedPaths[i] });
                    }
                    [invokeDone fulfill];
                }];

    [self waitForExpectations:@[ invokeDone ] timeout:(6 * kTimeoutInSeconds)];
    [MTRBaseDevice unitTestSetMaxPathsPerInvokeOverride:0];
}
#endif // DEBUG

- (void)test045f_MTRDeviceInvokeGroupSnapshotsCommandFields
{
    // Made unencodable right after the call: if the mutation leaked through to encoding time, this errors.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    NSMutableDictionary<NSString *, id> * mutableFields =
        [MTRTestUnsignedFieldStructure(@[ @(128), @(0), @(0), @(0) ]) mutableCopy];
    __auto_type * movePath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                             clusterID:@(MTRClusterIDTypeLevelControlID)
                                                             commandID:@(MTRCommandIDTypeClusterLevelControlCommandMoveToLevelID)];
    __auto_type * moveCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:movePath
                                                                       commandFields:mutableFields
                                                                    requiredResponse:nil];

    XCTestExpectation * moveDone = [self expectationWithDescription:@"Invoke of a command with mutated fields done"];
    [device invokeCommands:@[ @[ moveCommand ] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));
                    XCTAssertEqualObjects(values, (@[ @ { MTRCommandPathKey : movePath } ]));
                    [moveDone fulfill];
                }];

    mutableFields[MTRValueKey] = @"not a list of fields";

    [self waitForExpectations:@[ moveDone ] timeout:(4 * kTimeoutInSeconds)];
}

- (void)test045h_MTRDeviceInvokeGroupWithUnencodableCommand
{
    // A command whose fields are not a structure-typed data-value cannot be encoded.  It must fail in its own
    // position — the commands around it in its group still run, earlier groups are unaffected, and only the
    // groups after it are skipped — rather than the whole invoke being refused up front.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * onPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                           commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)];
    __auto_type * togglePath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                               clusterID:@(MTRClusterIDTypeOnOffID)
                                                               commandID:@(MTRCommandIDTypeClusterOnOffCommandToggleID)];
    __auto_type * offPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                            clusterID:@(MTRClusterIDTypeOnOffID)
                                                            commandID:@(MTRCommandIDTypeClusterOnOffCommandOffID)];
    __auto_type * badPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                            clusterID:@(MTRClusterIDTypeLevelControlID)
                                                            commandID:@(MTRCommandIDTypeClusterLevelControlCommandMoveToLevelID)];

    // An unsigned-typed data-value where a structure is required.
    __auto_type * unencodable = [[MTRCommandWithRequiredResponse alloc]
            initWithPath:badPath
           commandFields:@{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(1) }
        requiredResponse:nil];

    __auto_type * firstGroup = @[ MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOnID), nil) ];
    __auto_type * secondGroup = @[
        MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandToggleID), nil),
        unencodable,
        MTRTestCommand(@(1), @(MTRClusterIDTypeColorControlID), @(MTRCommandIDTypeClusterColorControlCommandMoveToColorID),
            MTRTestUnsignedFieldStructure(@[ @(0x4000), @(0x4000), @(0), @(0), @(0) ])),
    ];
    __auto_type * thirdGroup = @[ MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOffID), nil) ];

    XCTestExpectation * invokeDone = [self expectationWithDescription:@"Invoke of a group with an unencodable command done"];
    [device invokeCommands:@[ firstGroup, secondGroup, thirdGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, 4);
                    if (values.count == 4) {
                        XCTAssertEqualObjects(values[0], @ { MTRCommandPathKey : onPath });
                        XCTAssertEqualObjects(values[1], @ { MTRCommandPathKey : togglePath });
                        XCTAssertEqualObjects(values[2][MTRCommandPathKey], badPath);
                        NSError * badError = values[2][MTRErrorKey];
                        XCTAssertNotNil(badError);
                        XCTAssertEqualObjects(badError.domain, MTRErrorDomain);
                        XCTAssertEqual(badError.code, MTRErrorCodeInvalidArgument);
                        XCTAssertNil(values[3][MTRErrorKey]);
                    }
                    for (NSDictionary<NSString *, id> * value in values) {
                        XCTAssertNotEqualObjects(value[MTRCommandPathKey], offPath);
                    }
                    [invokeDone fulfill];
                }];

    [self waitForExpectations:@[ invokeDone ] timeout:(6 * kTimeoutInSeconds)];
}

- (void)test045i_MTRDeviceInvokeEmptyCommandList
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    XCTestExpectation * emptyDone = [self expectationWithDescription:@"Invoke of no commands done"];
    [device invokeCommands:@[]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertEqualObjects(values, @[]);
                    [emptyDone fulfill];
                }];
    [self waitForExpectations:@[ emptyDone ] timeout:kTimeoutInSeconds];

    // Groups that are all empty have no command to invoke either.
    XCTestExpectation * emptyGroupsDone = [self expectationWithDescription:@"Invoke of empty groups done"];
    [device invokeCommands:@[ @[], @[] ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertEqualObjects(values, @[]);
                    [emptyGroupsDone fulfill];
                }];
    [self waitForExpectations:@[ emptyGroupsDone ] timeout:kTimeoutInSeconds];
}

- (void)test045j_MTRDeviceInvokeGroupTimedInvokeWaitedTooLong
{
    // Sitting in the work queue past the timed invoke timeout must fail the commands that actually need a
    // timed invoke, in their own position: a group that needs no timed invoke still runs even though the
    // deadline has passed, and only the groups after the stale one are skipped.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * onPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                           commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)];
    // RevokeCommissioning requires a timed invoke; it is never sent here, so its own status does not matter.
    __auto_type * timedPath =
        [MTRCommandPath commandPathWithEndpointID:@(0)
                                        clusterID:@(MTRClusterIDTypeAdministratorCommissioningID)
                                        commandID:@(MTRCommandIDTypeClusterAdministratorCommissioningCommandRevokeCommissioningID)];
    __auto_type * offPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                            clusterID:@(MTRClusterIDTypeOnOffID)
                                                            commandID:@(MTRCommandIDTypeClusterOnOffCommandOffID)];

    __auto_type * firstGroup = @[ MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOnID), nil) ];
    __auto_type * timedGroup = @[ [[MTRCommandWithRequiredResponse alloc] initWithPath:timedPath
                                                                         commandFields:nil
                                                                      requiredResponse:nil] ];
    __auto_type * lastGroup = @[ MTRTestCommand(@(1), @(MTRClusterIDTypeOnOffID), @(MTRCommandIDTypeClusterOnOffCommandOffID), nil) ];

    // Hold the work queue until the timed invoke deadline, which starts when invokeCommands: is called, has
    // certainly passed.
    MTRAsyncWorkItem * blockingItem =
        [[MTRAsyncWorkItem alloc] initWithQueue:dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0)];
    [blockingItem setReadyHandler:^(id blockedDevice, NSInteger retryCount, MTRAsyncWorkCompletionBlock workCompletion) {
        [NSThread sleepForTimeInterval:((MTR_DEFAULT_TIMED_INTERACTION_TIMEOUT_MS / 1000.0) + 1)];
        workCompletion(MTRAsyncWorkComplete);
    }];
    [device.asyncWorkQueue enqueueWorkItem:blockingItem description:@"Blocking work item"];

    XCTestExpectation * invokeDone = [self expectationWithDescription:@"Invoke of a stale timed invoke done"];
    [device invokeCommands:@[ firstGroup, timedGroup, lastGroup ]
                     queue:queue
                completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                    XCTAssertNil(error);
                    XCTAssertNotNil(values);
                    XCTAssertTrue(MTRInvokeResponsesAreWellFormed(values));

                    XCTAssertEqual(values.count, 2);
                    if (values.count == 2) {
                        // The group that needs no timed invoke still ran.
                        XCTAssertEqualObjects(values[0], @ { MTRCommandPathKey : onPath });

                        XCTAssertEqualObjects(values[1][MTRCommandPathKey], timedPath);
                        NSError * timedError = values[1][MTRErrorKey];
                        XCTAssertNotNil(timedError);
                        XCTAssertEqualObjects(timedError.domain, MTRInteractionErrorDomain);
                        XCTAssertEqual(timedError.code, MTRInteractionErrorCodeTimeout);
                    }
                    for (NSDictionary<NSString *, id> * value in values) {
                        XCTAssertNotEqualObjects(value[MTRCommandPathKey], offPath);
                    }
                    [invokeDone fulfill];
                }];

    // The blocking work item alone holds the queue for longer than the timed invoke timeout.
    [self waitForExpectations:@[ invokeDone ] timeout:(10 * kTimeoutInSeconds)];
}

- (void)test046_MTRCommandWithRequiredResponseEncoding
{
    // Basic test with no command fields or required response.
    __auto_type * onPath = [MTRCommandPath commandPathWithEndpointID:@(1)
                                                           clusterID:@(MTRClusterIDTypeOnOffID)
                                                           commandID:@(MTRCommandIDTypeClusterOnOffCommandOnID)];
    __auto_type * onCommand = [[MTRCommandWithRequiredResponse alloc] initWithPath:onPath commandFields:nil requiredResponse:nil];
    [self doEncodeDecodeRoundTrip:onCommand];

    // Test with both command fields and an interesting required response.
    //
    // NSSecureCoding tracks object identity, so we need to create new objects
    // for every instance of a thing we decode/encode with a given coder to make
    // sure all codepaths are exercised. Use a block that returns a new
    // dictionary each time to handle this.
    __auto_type structureWithAllTypes = ^{
        return @{
            MTRTypeKey : MTRStructureValueType,
            MTRValueKey : @[
                @{
                    MTRContextTagKey : @(0),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRSignedIntegerValueType,
                        MTRValueKey : @(5),
                    },
                },
                @{
                    MTRContextTagKey : @(1),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRUnsignedIntegerValueType,
                        MTRValueKey : @(5),
                    },
                },
                @{
                    MTRContextTagKey : @(2),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRBooleanValueType,
                        MTRValueKey : @(YES),
                    },
                },
                @{
                    MTRContextTagKey : @(3),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRUTF8StringValueType,
                        MTRValueKey : @("abc"),
                    },
                },
                @{
                    MTRContextTagKey : @(4),
                    MTRDataKey : @ {
                        MTRTypeKey : MTROctetStringValueType,
                        MTRValueKey : [[NSData alloc] initWithBase64EncodedString:@"APJj" options:0],
                    },
                },
                @{
                    MTRContextTagKey : @(5),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRFloatValueType,
                        MTRValueKey : @(1.0),
                    },
                },
                @{
                    MTRContextTagKey : @(6),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRDoubleValueType,
                        MTRValueKey : @(5.0),
                    },
                },
                @{
                    MTRContextTagKey : @(7),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRNullValueType,
                    },
                },
                @{
                    MTRContextTagKey : @(8),
                    MTRDataKey : @ {
                        MTRTypeKey : MTRArrayValueType,
                        MTRValueKey : @[
                            @{
                                MTRDataKey : @ {
                                    MTRTypeKey : MTRUnsignedIntegerValueType,
                                    MTRValueKey : @(9),
                                },
                            },
                        ],
                    }
                },
            ],
        };
    };

    // Invalid commandFields (not a dictionary)
    onCommand.commandFields = (id) @[];
    [self _ensureDecodeFails:onCommand];

    // Invalid required response (not a dictionary)
    onCommand.commandFields = nil;
    onCommand.requiredResponse = (id) @[];
    [self _ensureDecodeFails:onCommand];

    // Invalid required response (key is not NSNumber)
    onCommand.requiredResponse = @{
        @("abc") : structureWithAllTypes(),
    };
    [self _ensureDecodeFails:onCommand];

    onCommand.commandFields = structureWithAllTypes();
    onCommand.requiredResponse = @{
        @(1) : structureWithAllTypes(),
        @(13) : structureWithAllTypes(),
    };
    [self doEncodeDecodeRoundTrip:onCommand];
}

- (void)test047_DeviceMaybeReachableSetsUnreachable
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    XCTAssertNotNil(controller);

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscribingExpectation = [self expectationWithDescription:@"Subscription attempt started"];

    delegate.onInternalStateChanged = ^{
        if ([device _getInternalState] == MTRInternalDeviceStateSubscribing) {
            [subscribingExpectation fulfill];
        }
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscribingExpectation ] timeout:60];

    delegate.onInternalStateChanged = nil;

    XCTestExpectation * notReachableExpectation = [self expectationWithDescription:@"Device is not reachable"];
    delegate.onNotReachable = ^{
        [notReachableExpectation fulfill];
    };

    // _deviceMayBeReachable should switch the device's state to notReachable.
    [device _deviceMayBeReachable];

    [self waitForExpectations:@[ notReachableExpectation ] timeout:60];

    delegate.onNotReachable = nil;

    XCTestExpectation * reachableExpectation = [self expectationWithDescription:@"Device is reachable"];
    delegate.onReachable = ^{
        [reachableExpectation fulfill];
    };

    [self startCommissionedAppWithName:@"all-clusters"
                             arguments:@[]
                            controller:controller
                               payload:kOnboardingPayload2
                                nodeID:@(kDeviceId2)];

    [self waitForExpectations:@[ reachableExpectation ] timeout:60];

    delegate.onReachable = nil;
}

#ifdef DEBUG
- (void)test047b_DeviceMayBeReachableDuringCASESetupCreatesOneSubscription
{
    // setDelegate: moves the device to Subscribing and starts CASE. Calling _deviceMayBeReachable at that point has to
    // cancel the in-flight CASE setup before the subscription is re-issued, so that only one ReadClient is created.
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    __auto_type * testKeys = [[MTRTestKeys alloc] init];
    __auto_type * params = [[MTRDeviceControllerStartupParams alloc] initWithIPK:testKeys.ipk fabricID:@(1) nocSigner:testKeys];
    params.vendorID = @(kTestVendorId);

    __block MTRDeviceController * controller = [factory createControllerOnNewFabric:params error:nil];
    XCTAssertNotNil(controller);
    [self addTeardownBlock:^{
        [controller shutdown];
    }];

    [self startCommissionedAppWithName:@"all-clusters"
                             arguments:@[]
                            controller:controller
                               payload:kOnboardingPayload2
                                nodeID:@(kDeviceId2)];

    // Restart the controller so that it has no session to the node and setDelegate: has to establish CASE.
    [controller shutdown];
    controller = [factory createControllerOnExistingFabric:params error:nil];
    XCTAssertNotNil(controller);
    MTRDeviceController * restartedController = controller;

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    NSObject * countLock = [[NSObject alloc] init];
    __block NSUInteger readClientCreatedCount = 0;
    delegate.onReadClientCreated = ^{
        @synchronized(countLock) {
            readClientCreatedCount++;
        }
    };

    // onInternalStateTransition is called synchronously on the Matter queue by each internal state change, with the
    // state being entered, so it sees every transition in order no matter when the delegate queue runs.
    //
    // _setupSubscriptionWithReason enters Subscribing and then queues the CASE connect onto the Matter queue. The
    // _deviceMayBeReachable call is queued here, during that transition, so it runs just before the connect, and the
    // reset work it queues runs just after it. A CASE completion needs a reply from the node, which cannot have been
    // queued before the connect ran, so the reset always finds the setup still in flight. The device lock is held
    // here, and _deviceMayBeReachable takes it, so it cannot be called directly.
    //
    // The device goes back through Unsubscribed and Subscribing when the reset re-issues the subscription, so the
    // flag makes sure _deviceMayBeReachable is called only once.
    __block BOOL calledDeviceMayBeReachable = NO;
    XCTestExpectation * deviceMayBeReachableQueued = [self expectationWithDescription:@"_deviceMayBeReachable queued while subscribing"];
    XCTestExpectation * subscriptionEstablished = [self expectationWithDescription:@"Initial subscription established"];
    __weak __auto_type weakDevice = device;
    delegate.onInternalStateTransition = ^(NSUInteger state) {
        if (state == MTRInternalDeviceStateSubscribing && !calledDeviceMayBeReachable) {
            calledDeviceMayBeReachable = YES;
            [restartedController asyncDispatchToMatterQueue:^{
                [weakDevice _deviceMayBeReachable];
            } errorHandler:nil];
            [deviceMayBeReachableQueued fulfill];
        } else if (state == MTRInternalDeviceStateInitialSubscriptionEstablished) {
            [subscriptionEstablished fulfill];
        }
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ deviceMayBeReachableQueued, subscriptionEstablished ] timeout:60 enforceOrder:YES];
    // Both CASE completions, if there are two, are delivered in one Matter queue turn before the subscription can be
    // established, and the ReadClient hook hops to the device queue. Draining that queue is therefore enough.
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];

    delegate.onInternalStateTransition = nil;
    delegate.onReadClientCreated = nil;

    // If the in-flight setup was not cancelled, both CASE completions create a ReadClient.
    @synchronized(countLock) {
        XCTAssertEqual(readClientCreatedCount, 1u);
    }
}
#endif // DEBUG

- (void)test048_MTRDeviceResubscribeOnSubscriptionPool
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    delegate.subscriptionMaxIntervalOverride = @(20); // larger than kTimeoutInSeconds so empty reports do not clear subscription pool sooner

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription work completed"];
    delegate.onReportEnd = ^{
        [subscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    // Wait for subscription report stuff to clear and _handleSubscriptionEstablished asynced to device queue
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    // Wait for _handleSubscriptionEstablished to finish removing subscription work from pool
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];

    // Now we can set up waiting for onSubscriptionPoolWorkComplete from the test.
    // This has to happen on the delegate queue: _clearSubscriptionPoolWork notifies
    // delegates asynchronously, so the notification for the initial subscription is
    // still queued there and would otherwise run the handler we are installing.
    XCTestExpectation * subscriptionPoolWorkCompleteForTriggerTestExpectation = [self expectationWithDescription:@"_triggerResubscribeWithReason work completed"];
    __weak __auto_type weakDelegate = delegate;
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolWorkComplete = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onSubscriptionPoolWorkComplete = nil;
            [subscriptionPoolWorkCompleteForTriggerTestExpectation fulfill];
        };
    });

    // Now that subscription is established and live, ReadClient->mIsResubscriptionScheduled should be false, and _handleResubscriptionNeededWithDelayOnDeviceQueue can simulate the code path that leads to ReadClient->TriggerResubscribeIfScheduled() returning false, and exercise the edge case
    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];

    [self waitForExpectations:@[ subscriptionPoolWorkCompleteForTriggerTestExpectation ] timeout:kTimeoutInSeconds];
}

- (void)test048b_MTRDeviceSubscriptionPoolSlotReleasedAfterDeviceMayBeReachableTearsDownReadClient
{
    // The reachability check tears down the ReadClient while resubscription work waits for a slot.
    // That work must release the slot, or the device never resubscribes.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.subscriptionMaxIntervalOverride = @(20); // longer than the wait below, so a keepalive report doesn't make _deviceMayBeReachable a no-op
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    // _deviceMayBeReachable is ignored if the device was heard from in the
    // last 1.5 seconds.
    [NSThread sleepForTimeInterval:2];

    XCTestExpectation * subscriptionResetExpectation = [self expectationWithDescription:@"Subscription reset by _deviceMayBeReachable"];
    __weak __auto_type weakDelegate = delegate;
    dispatch_sync(queue, ^{
        delegate.onReportEnd = nil;
    });
    delegate.onSubscriptionReset = ^{
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onSubscriptionReset = nil;
        [subscriptionResetExpectation fulfill];
    };

    // The resubscription work takes its slot on the device queue, so hold that queue until the
    // ReadClient has been torn down.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];
    [device _deviceMayBeReachable];

    [self waitForExpectations:@[ subscriptionResetExpectation ] timeout:kTimeoutInSeconds];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    XCTestExpectation * resubscribedExpectation = [self expectationWithDescription:@"Device subscribed again after _deviceMayBeReachable"];
    delegate.onReachable = ^{
        [resubscribedExpectation fulfill];
    };

    dispatch_semaphore_signal(deviceQueueBlocker);

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];
}

- (void)test048c_MTRDeviceSubscriptionPoolSlotReleasedAfterInvalidate
{
    // The device is invalidated while its resubscription work waits for a pool slot.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // The resubscription work takes its slot on the device queue, so hold that queue until after the invalidate.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 1);

    // removeDevice invalidates the device. Our own reference keeps it alive, because deallocating it
    // would also release the slot.
    [sController removeDevice:device];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    dispatch_semaphore_signal(deviceQueueBlocker);

    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048d_MTRDeviceSubscriptionPoolSlotKeptWhenResubscribeTriggerRunsWhileReadClientResubscribes
{
    // The advertisement finds the ReadClient already resubscribing. It must not release the slot,
    // which belongs to the resubscription work.
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    // A short max interval makes the ReadClient notice the drop quickly.
    delegate.subscriptionMaxIntervalOverride = @(2);
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Delegate callbacks arrive in order, so counts taken when the subscription is established
    // show how many slots were released before then.
    __block NSUInteger poolDequeueCount = 0;
    __block NSUInteger poolSlotReleaseCount = 0;
    __block NSUInteger poolDequeueCountWhenSubscribed = 0;
    __block NSUInteger poolSlotReleaseCountWhenSubscribed = 0;
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolDequeue = ^{
            poolDequeueCount++;

            // Once the device queue drains, the work's resubscribe step is queued on the Matter queue.
            // Queue the advertisement right behind it.
            [device unitTestSyncRunOnDeviceQueue:^{
                ;
            }];
            [sController asyncDispatchToMatterQueue:^{
                [device nodeMayBeAdvertisingOperational];
            } errorHandler:nil];
        };
        delegate.onSubscriptionPoolWorkComplete = ^{
            poolSlotReleaseCount++;
        };
    });
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device resubscribed after the subscription dropped" onEstablished:^{
        poolDequeueCountWhenSubscribed = poolDequeueCount;
        poolSlotReleaseCountWhenSubscribed = poolSlotReleaseCount;
    }];

    [self _replaceSubscriptionsOfConnectedDeviceOnQueue:queue];

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    XCTAssertGreaterThanOrEqual(poolDequeueCountWhenSubscribed, 1, @"ReadClient resubscription did not go through the subscription pool");
    XCTAssertEqual(poolDequeueCountWhenSubscribed - poolSlotReleaseCountWhenSubscribed, 1, @"subscription pool slot released before the ReadClient resubscribed");
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateLaterSubscriptionEstablished);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048e_MTRDeviceSubscriptionPoolSlotOfNewerWorkKeptWhenResubscriptionWorkRunsLate
{
    // The reachability check hands the slot to new subscription work before the old work finishes.
    // The old work must not release the new work's slot.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.subscriptionMaxIntervalOverride = @(20); // longer than the wait below, so a keepalive report doesn't make _deviceMayBeReachable a no-op
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    // _deviceMayBeReachable is ignored if the device was heard from in the
    // last 1.5 seconds.
    [NSThread sleepForTimeInterval:2];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Delegate callbacks arrive in order, so the release count seen by the reachable callback
    // is the number of slots given back before the subscription was established.
    XCTestExpectation * resubscriptionDequeuedExpectation = [self expectationWithDescription:@"ReadClient resubscription pool work dequeued"];
    XCTestExpectation * resubscribedExpectation = [self expectationWithDescription:@"Device subscribed again after _deviceMayBeReachable"];
    __block NSUInteger poolSlotReleaseCount = 0;
    __block NSUInteger poolSlotReleaseCountWhenSubscribed = 0;
    __weak __auto_type weakDelegate = delegate;
    dispatch_sync(queue, ^{
        delegate.onReportEnd = nil;
        delegate.onSubscriptionPoolDequeue = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onSubscriptionPoolDequeue = nil;
            [resubscriptionDequeuedExpectation fulfill];
        };
        delegate.onSubscriptionPoolWorkComplete = ^{
            poolSlotReleaseCount++;
        };
        delegate.onReachable = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onReachable = nil;
            poolSlotReleaseCountWhenSubscribed = poolSlotReleaseCount;
            [resubscribedExpectation fulfill];
        };
    });

    // Hold the Matter queue so the check runs before the resubscription work's step there.
    dispatch_semaphore_t matterQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(matterQueueBlocker);
    }];
    [sController asyncDispatchToMatterQueue:^{
        dispatch_semaphore_wait(matterQueueBlocker, DISPATCH_TIME_FOREVER);
    } errorHandler:nil];

    [device _deviceMayBeReachable];

    // Make sure the new subscription work holds the slot before the resubscription work's
    // step runs on the Matter queue.
    [sController asyncDispatchToMatterQueue:^{
        [device unitTestSyncRunOnDeviceQueue:^{
            ;
        }];
    } errorHandler:nil];

    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];

    [self waitForExpectations:@[ resubscriptionDequeuedExpectation ] timeout:kTimeoutInSeconds];

    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 1);

    dispatch_semaphore_signal(matterQueueBlocker);

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    // The only release expected is the check taking the slot from the resubscription work.
    XCTAssertEqual(poolSlotReleaseCountWhenSubscribed, 1, @"subscription pool slot of the new subscription work released before the subscription was established");
}

- (void)test048g_MTRDeviceSubscriptionPoolSlotReleasedAfterSuspendRacesResubscriptionNeeded
{
    // A suspend tears the ReadClient down after it asks to resubscribe but before the resubscription
    // work is scheduled. That work must not take a slot, or the device does not subscribe again on resume.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    XCTestExpectation * resubscriptionDequeuedExpectation = [self expectationWithDescription:@"ReadClient resubscription pool work dequeued"];
    XCTestExpectation * subscriptionResetExpectation = [self expectationWithDescription:@"Subscription reset by controller suspend"];
    __weak __auto_type weakDelegate = delegate;
    dispatch_sync(queue, ^{
        delegate.onReportEnd = nil;
        delegate.onSubscriptionPoolDequeue = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onSubscriptionPoolDequeue = nil;
            [resubscriptionDequeuedExpectation fulfill];
        };
    });
    delegate.onSubscriptionReset = ^{
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onSubscriptionReset = nil;
        [subscriptionResetExpectation fulfill];
    };

    // Hold the device queue so the suspend lands before the resubscription work is scheduled.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [sController asyncDispatchToMatterQueue:^{
        [device _handleResubscriptionNeededWithDelay:@(0)];
    } errorHandler:nil];

    [self addTeardownBlock:^{
        [sController resume];
    }];
    [sController suspend];

    [self waitForExpectations:@[ subscriptionResetExpectation ] timeout:kTimeoutInSeconds];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    dispatch_semaphore_signal(deviceQueueBlocker);

    [self waitForExpectations:@[ resubscriptionDequeuedExpectation ] timeout:kTimeoutInSeconds];

    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);

    XCTestExpectation * resubscribedExpectation = [self expectationWithDescription:@"Device subscribed again after resume"];
    delegate.onReachable = ^{
        [resubscribedExpectation fulfill];
    };

    [sController resume];

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];
}

- (void)test048h_MTRDeviceSubscriptionPoolSlotReleasedAfterInvalidateBeforeReadClientTeardown
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Hold both queues so the resubscription work runs after the invalidate but before the
    // ReadClient teardown.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    dispatch_semaphore_t matterQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
        dispatch_semaphore_signal(matterQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 1);

    [sController asyncDispatchToMatterQueue:^{
        dispatch_semaphore_wait(matterQueueBlocker, DISPATCH_TIME_FOREVER);
    } errorHandler:nil];

    // removeDevice invalidates the device. Our own reference keeps it alive, because deallocating it
    // would also release the slot.
    [sController removeDevice:device];

    dispatch_semaphore_signal(deviceQueueBlocker);
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    // The ReadClient is not torn down yet, so the invalidate alone must make the work skip.
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);

    dispatch_semaphore_signal(matterQueueBlocker);

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048i_MTRDeviceSubscriptionPoolSlotReleasedAfterInvalidateTearsDownReadClientLate
{
    // The ReadClient asks to resubscribe after an invalidate but before it is torn down, and that work
    // takes a slot. Once the ReadClient is torn down, the work must give the slot back.
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Hold the Matter queue so the resubscribe request queued next runs after the invalidate but
    // before the ReadClient teardown.
    dispatch_semaphore_t matterQueueBlocker = dispatch_semaphore_create(0);
    dispatch_semaphore_t resubscriptionDequeued = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(matterQueueBlocker);
    }];
    [sController asyncDispatchToMatterQueue:^{
        dispatch_semaphore_wait(matterQueueBlocker, DISPATCH_TIME_FOREVER);
    } errorHandler:nil];

    // Keep the Matter queue busy until the resubscription work has its slot, so it gets the slot
    // before the ReadClient teardown.
    __block long resubscriptionDequeueWaitResult = -1;
    [sController asyncDispatchToMatterQueue:^{
        [device _handleResubscriptionNeededWithDelay:@(0)];
        resubscriptionDequeueWaitResult = dispatch_semaphore_wait(resubscriptionDequeued, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC));
        [device unitTestSyncRunOnDeviceQueue:^{
            ;
        }];
    } errorHandler:nil];

    // removeDevice invalidates the device. Our own reference keeps it alive, because deallocating it
    // would also release the slot.
    [sController removeDevice:device];

    // invalidate removed our delegate. A real device would still be known to use Thread, so use
    // a delegate that pretends Thread and does not subscribe.
    __auto_type * invalidatedDelegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    invalidatedDelegate.pretendThreadEnabled = YES;
    invalidatedDelegate.skipSetupSubscription = YES;
    invalidatedDelegate.onSubscriptionPoolDequeue = ^{
        dispatch_semaphore_signal(resubscriptionDequeued);
    };
    [device setDelegate:invalidatedDelegate queue:queue];
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);

    dispatch_semaphore_signal(matterQueueBlocker);

    // The work queues its step on the Matter queue after the first sync below is queued, so sync twice.
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];
    XCTAssertEqual(resubscriptionDequeueWaitResult, 0, @"ReadClient resubscription work did not take its slot before the ReadClient teardown");
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (XCTestExpectation *)_expectationForSubscriptionEstablishedOfDevice:(MTRDevice *)device
                                                             delegate:(MTRDeviceTestDelegate *)delegate
                                                                queue:(dispatch_queue_t)queue
                                                          description:(NSString *)description
                                                        onEstablished:(nullable dispatch_block_t)onEstablished
{
    // Not onReachable, which fires when the first report starts, before the subscription is established.
    XCTestExpectation * establishedExpectation = [self expectationWithDescription:description];
    __weak __auto_type weakDelegate = delegate;
    // Set on the delegate queue so only state changes from now on count.
    dispatch_sync(queue, ^{
        delegate.onInternalStateChanged = ^{
            MTRInternalDeviceState state = [device _getInternalState];
            if (state != MTRInternalDeviceStateInitialSubscriptionEstablished && state != MTRInternalDeviceStateLaterSubscriptionEstablished) {
                return;
            }

            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onInternalStateChanged = nil;
            if (onEstablished != nil) {
                onEstablished();
            }
            [establishedExpectation fulfill];
        };
    });
    return establishedExpectation;
}

- (MTRDevice *)_subscribedDeviceWithNodeID:(NSNumber *)nodeID controller:(MTRDeviceController *)controller delegate:(MTRDeviceTestDelegate *)delegate queue:(dispatch_queue_t)queue
{
    __auto_type * device = [MTRDevice deviceWithNodeID:nodeID controller:controller];

    XCTestExpectation * subscriptionExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Initial subscription established" onEstablished:nil];

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:controller];
    dispatch_sync(queue, ^{
        ;
    });
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);

    return device;
}

- (void)test048j_MTRDeviceSubscriptionNotSetUpWithoutPoolSlotWhenSubscriptionEndsBeforeResubscriptionWorkRuns
{
    // The subscription ends (OnDone) after resubscription work took its slot but before its Matter queue step.
    // That step must not set up a subscription, because OnDone released its slot.
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Nothing else uses the pool, so a subscription set up with a slot sees exactly one item.
    __block NSUInteger subscriptionSetupCount = 0;
    __block NSUInteger subscriptionSetupWithoutPoolSlotCount = 0;
    delegate.onSubscriptionSetupStarted = ^{
        subscriptionSetupCount++;
        if (sController.concurrentSubscriptionPool.itemCount != baselinePoolItemCount + 1) {
            subscriptionSetupWithoutPoolSlotCount++;
        }
    };

    dispatch_semaphore_t resubscriptionDequeued = dispatch_semaphore_create(0);
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolDequeue = ^{
            dispatch_semaphore_signal(resubscriptionDequeued);
        };
    });
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device subscribed again after the subscription ended" onEstablished:nil];

    // Hold the Matter queue until the work has its slot, then end the subscription before the work's
    // next step runs.
    __block long resubscriptionDequeueWaitResult = -1;
    [sController asyncDispatchToMatterQueue:^{
        [device _handleResubscriptionNeededWithDelay:@(0)];
        resubscriptionDequeueWaitResult = dispatch_semaphore_wait(resubscriptionDequeued, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC));
        [device unitTestSyncRunOnDeviceQueue:^{
            ;
        }];

        [device unitTestEndSubscriptionAsReadClientGivingUp];
    } errorHandler:nil];

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    XCTAssertEqual(resubscriptionDequeueWaitResult, 0, @"ReadClient resubscription work did not take its slot");
    XCTAssertGreaterThanOrEqual(subscriptionSetupCount, 1);
    XCTAssertEqual(subscriptionSetupWithoutPoolSlotCount, 0, @"subscription set up without a subscription pool slot");
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)_waitForSubscriptionWorkOfDevice:(MTRDevice *)device controller:(MTRDeviceController *)controller
{
    // Pool work hops from the device queue to the Matter queue, and establishment hops back.
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    [controller syncRunOnWorkQueue:^{
        ;
    } error:nil];
    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
}

- (void)_replaceSubscriptionsOfConnectedDeviceOnQueue:(dispatch_queue_t)queue
{
    // The accessory drops the MTRDevice's subscription in favor of this one, so the MTRDevice's ReadClient
    // resubscribes once its liveness timeout fires.
    MTRBaseDevice * baseDevice = GetConnectedDevice();
    __auto_type * params = [[MTRSubscribeParams alloc] initWithMinInterval:@(1) maxInterval:@(10)];
    params.resubscribeAutomatically = NO;
    params.replaceExistingSubscriptions = YES;
    // A non-existent path cuts down on the work that gets done.
    [baseDevice subscribeAttributeWithEndpointId:@10000
                                       clusterId:@6
                                     attributeId:@0
                                     minInterval:@(1)
                                     maxInterval:@(2)
                                          params:params
                                     clientQueue:queue
                                   reportHandler:^(id _Nullable values, NSError * _Nullable error) {
                                   }
                         subscriptionEstablished:^() {}];

    __weak __auto_type weakSelf = self;
    [self addTeardownBlock:^{
        __strong __auto_type strongSelf = weakSelf;
        XCTestExpectation * deregisteredExpectation = [strongSelf expectationWithDescription:@"Replacing subscription torn down"];
        [baseDevice deregisterReportHandlersWithQueue:queue
                                           completion:^{
                                               [deregisteredExpectation fulfill];
                                           }];
        [strongSelf waitForExpectations:@[ deregisteredExpectation ] timeout:kTimeoutInSeconds];
    }];
}

- (void)test048k_MTRDeviceSubscriptionRetriedOnceWhenSubscriptionEndsBeforeResubscriptionWorkGetsSlot
{
    // The subscription ends (OnDone) while resubscription work still waits for its slot.
    // The device must subscribe again exactly once and release every slot.
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Both the resubscription work and the retry go through the pool.
    XCTestExpectation * poolWorkDequeuedExpectation = [self expectationWithDescription:@"Resubscription and retry pool work dequeued"];
    poolWorkDequeuedExpectation.expectedFulfillmentCount = 2;
    __block NSUInteger subscriptionSetupCount = 0;
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolDequeue = ^{
            [poolWorkDequeuedExpectation fulfill];
        };
    });
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device subscribed again after the subscription ended" onEstablished:nil];
    delegate.onSubscriptionSetupStarted = ^{
        subscriptionSetupCount++;
    };

    // Pool work becomes ready on the device queue, so holding it keeps the work waiting
    // until the subscription has ended.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 1);

    [sController asyncDispatchToMatterQueue:^{
        [device unitTestEndSubscriptionAsReadClientGivingUp];
    } errorHandler:nil];
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    dispatch_semaphore_signal(deviceQueueBlocker);

    [self waitForExpectations:@[ resubscribedExpectation, poolWorkDequeuedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    XCTAssertEqual(subscriptionSetupCount, 1);
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048l_MTRDeviceSubscriptionPoolSlotHeldUntilReadClientResubscribes
{
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    // A short max interval makes the ReadClient notice the drop quickly.
    delegate.subscriptionMaxIntervalOverride = @(2);
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    // Delegate callbacks arrive in order, so counts taken when the subscription is established
    // show how many slots were released before then.
    __block NSUInteger poolDequeueCount = 0;
    __block NSUInteger poolSlotReleaseCount = 0;
    __block NSUInteger poolDequeueCountWhenSubscribed = 0;
    __block NSUInteger poolSlotReleaseCountWhenSubscribed = 0;
    __block NSUInteger subscriptionSetupCount = 0;
    __block NSUInteger subscriptionResetCount = 0;
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolDequeue = ^{
            poolDequeueCount++;
        };
        delegate.onSubscriptionPoolWorkComplete = ^{
            poolSlotReleaseCount++;
        };
    });
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device resubscribed after the subscription dropped" onEstablished:^{
        poolDequeueCountWhenSubscribed = poolDequeueCount;
        poolSlotReleaseCountWhenSubscribed = poolSlotReleaseCount;
    }];
    delegate.onSubscriptionSetupStarted = ^{
        subscriptionSetupCount++;
    };
    delegate.onSubscriptionReset = ^{
        subscriptionResetCount++;
    };

    [self _replaceSubscriptionsOfConnectedDeviceOnQueue:queue];

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    XCTAssertGreaterThanOrEqual(poolDequeueCountWhenSubscribed, 1, @"ReadClient resubscription did not go through the subscription pool");
    XCTAssertEqual(poolDequeueCountWhenSubscribed - poolSlotReleaseCountWhenSubscribed, 1, @"ReadClient resubscription did not hold its pool slot until it was established");
    XCTAssertEqual(subscriptionSetupCount, 0, @"new subscription set up instead of resubscribing the existing ReadClient");
    XCTAssertEqual(subscriptionResetCount, 0);
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateLaterSubscriptionEstablished);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048m_MTRDeviceNonThreadReadClientResubscribesWithoutSubscriptionPool
{
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = NO;
    // A short max interval makes the ReadClient notice the drop quickly.
    delegate.subscriptionMaxIntervalOverride = @(2);
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    __block NSUInteger poolDequeueCount = 0;
    __block NSUInteger subscriptionSetupCount = 0;
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolDequeue = ^{
            poolDequeueCount++;
        };
    });
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device resubscribed after the subscription dropped" onEstablished:nil];
    delegate.onSubscriptionSetupStarted = ^{
        subscriptionSetupCount++;
    };

    [self _replaceSubscriptionsOfConnectedDeviceOnQueue:queue];

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    __block NSUInteger finalPoolDequeueCount = 0;
    dispatch_sync(queue, ^{
        finalPoolDequeueCount = poolDequeueCount;
    });
    XCTAssertEqual(finalPoolDequeueCount, 0);
    XCTAssertEqual(subscriptionSetupCount, 0, @"new subscription set up instead of resubscribing the existing ReadClient");
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateLaterSubscriptionEstablished);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048n_MTRDeviceNonThreadStaleResubscriptionTriggerSkippedAfterReset
{
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = NO;
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    XCTestExpectation * subscriptionResetExpectation = [self expectationWithDescription:@"Subscription reset by unit test"];
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device subscribed again after the reset" onEstablished:nil];
    __block NSUInteger subscriptionSetupCount = 0;
    __block NSDate * firstSubscriptionSetupTime = nil;
    __weak __auto_type weakDelegate = delegate;
    delegate.onSubscriptionSetupStarted = ^{
        if (subscriptionSetupCount == 0) {
            firstSubscriptionSetupTime = [NSDate now];
        }
        subscriptionSetupCount++;
    };
    delegate.onSubscriptionReset = ^{
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onSubscriptionReset = nil;
        [subscriptionResetExpectation fulfill];
    };

    // Hold the device queue so the reset happens before the resubscription work is scheduled.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [sController asyncDispatchToMatterQueue:^{
        [device _handleResubscriptionNeededWithDelay:@(0)];
    } errorHandler:nil];

    NSDate * resetRequestedTime = [NSDate now];
    [device unitTestResetSubscription];

    [self waitForExpectations:@[ subscriptionResetExpectation ] timeout:kTimeoutInSeconds];
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    dispatch_semaphore_signal(deviceQueueBlocker);

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    XCTAssertEqual(subscriptionSetupCount, 1);
    // The resubscription work has no delay, but the reset's retry waits at least 1 s.
    XCTAssertNotNil(firstSubscriptionSetupTime);
    XCTAssertGreaterThanOrEqual([firstSubscriptionSetupTime timeIntervalSinceDate:resetRequestedTime], 0.9, @"stale ReadClient resubscription work set up the subscription instead of the reset's retry");
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048o_MTRDeviceSubscriptionPoolSlotNotAccumulatedOverSuspendResumeCycles
{
    // Each suspend makes the pending resubscription work stale.
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    [self addTeardownBlock:^{
        [sController resume];
    }];

    __weak __auto_type weakDelegate = delegate;
    for (int cycle = 0; cycle < 5; cycle++) {
        XCTestExpectation * subscriptionResetExpectation = [self expectationWithDescription:[NSString stringWithFormat:@"Subscription reset by controller suspend, cycle %d", cycle]];
        delegate.onSubscriptionReset = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onSubscriptionReset = nil;
            [subscriptionResetExpectation fulfill];
        };

        // Hold the device queue so the resubscription work is still waiting for its slot at the suspend.
        dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
        [self addTeardownBlock:^{
            dispatch_semaphore_signal(deviceQueueBlocker);
        }];
        dispatch_async(device.queue, ^{
            dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
        });

        [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];
        XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 1, @"cycle %d", cycle);

        [sController suspend];

        [self waitForExpectations:@[ subscriptionResetExpectation ] timeout:kTimeoutInSeconds];
        [sController syncRunOnWorkQueue:^{
            ;
        } error:nil];

        dispatch_semaphore_signal(deviceQueueBlocker);

        [self _waitForSubscriptionWorkOfDevice:device controller:sController];
        XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed, @"cycle %d", cycle);
        XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount, @"cycle %d", cycle);

        XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:[NSString stringWithFormat:@"Device subscribed again after resume, cycle %d", cycle] onEstablished:nil];

        [sController resume];

        [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

        [self _waitForSubscriptionWorkOfDevice:device controller:sController];
        XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished, @"cycle %d", cycle);
        XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount, @"cycle %d", cycle);
    }
}

- (void)test048p_MTRDeviceSubscriptionPoolSlotNotTakenByStaleWorkQueuedAheadOfResume
{
    // After a suspend, the resume's work queues behind stale resubscription work.
    // The stale work must not take the slot; the resume's work must keep it until established.
    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.pretendThreadEnabled = YES;
    MTRDevice * device = [self _subscribedDeviceWithNodeID:@(kDeviceId1) controller:sController delegate:delegate queue:queue];

    NSUInteger baselinePoolItemCount = sController.concurrentSubscriptionPool.itemCount;

    XCTestExpectation * subscriptionResetExpectation = [self expectationWithDescription:@"Subscription reset by controller suspend"];
    __weak __auto_type weakDelegate = delegate;
    delegate.onSubscriptionReset = ^{
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onSubscriptionReset = nil;
        [subscriptionResetExpectation fulfill];
    };

    // Hold the device queue so the stale work is still waiting when the resume queues its work.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(deviceQueueBlocker);
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });

    [device _handleResubscriptionNeededWithDelayOnDeviceQueue:@(0)];

    [self addTeardownBlock:^{
        [sController resume];
    }];
    [sController suspend];

    [self waitForExpectations:@[ subscriptionResetExpectation ] timeout:kTimeoutInSeconds];
    [sController syncRunOnWorkQueue:^{
        ;
    } error:nil];

    // Delegate callbacks arrive in order, so the release count at establishment shows
    // whether a slot was released early.
    __block NSUInteger poolSlotReleaseCount = 0;
    __block NSUInteger poolSlotReleaseCountWhenSubscribed = 0;
    __block NSUInteger subscriptionSetupCount = 0;
    dispatch_sync(queue, ^{
        delegate.onSubscriptionPoolWorkComplete = ^{
            poolSlotReleaseCount++;
        };
    });
    XCTestExpectation * resubscribedExpectation = [self _expectationForSubscriptionEstablishedOfDevice:device delegate:delegate queue:queue description:@"Device subscribed again after resume" onEstablished:^{
        poolSlotReleaseCountWhenSubscribed = poolSlotReleaseCount;
    }];
    delegate.onSubscriptionSetupStarted = ^{
        subscriptionSetupCount++;
    };

    [sController resume];
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 2, @"resume did not queue its subscription work behind the stale work");

    dispatch_semaphore_signal(deviceQueueBlocker);

    [self waitForExpectations:@[ resubscribedExpectation ] timeout:60];

    [self _waitForSubscriptionWorkOfDevice:device controller:sController];
    XCTAssertEqual(poolSlotReleaseCountWhenSubscribed, 0, @"subscription pool slot released before the subscription was established");
    XCTAssertEqual(subscriptionSetupCount, 1);
    XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);
    XCTAssertEqual(sController.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test048q_MTRDeviceSubscriptionPoolStaleWorkDoesNotReduceCapacityForOtherDevices
{
    // The pool has two slots and there are three devices. Stale work for two of them must not keep
    // their slots, so after resume all three subscribe again and the pool empties.
    NSUserDefaults * defaults = [NSUserDefaults standardUserDefaults];
    [self addTeardownBlock:^{
        [defaults removeObjectForKey:@"subscriptionPoolSizeOverride"];
    }];
    [defaults setInteger:2 forKey:@"subscriptionPoolSizeOverride"];
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    [defaults removeObjectForKey:@"subscriptionPoolSizeOverride"];
    XCTAssertNotNil(controller);

    NSArray<NSNumber *> * nodeIDs = @[ @(0x12344330), @(0x12344331), @(0x12344332) ];
    for (NSNumber * nodeID in nodeIDs) {
        XCTAssertNotNil([self startCommissionedAppWithName:@"all-clusters" arguments:@[] controller:controller nodeID:nodeID]);
    }

    dispatch_queue_t queue = dispatch_queue_create("subscription-pool-queue", DISPATCH_QUEUE_SERIAL);
    NSMutableArray<MTRDevice *> * devices = [NSMutableArray array];
    NSMutableArray<MTRDeviceTestDelegate *> * delegates = [NSMutableArray array];
    for (NSNumber * nodeID in nodeIDs) {
        __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
        delegate.pretendThreadEnabled = YES;
        [devices addObject:[self _subscribedDeviceWithNodeID:nodeID controller:controller delegate:delegate queue:queue]];
        [delegates addObject:delegate];
    }

    NSUInteger baselinePoolItemCount = controller.concurrentSubscriptionPool.itemCount;

    NSMutableArray<XCTestExpectation *> * subscriptionResetExpectations = [NSMutableArray array];
    NSMutableArray<XCTestExpectation *> * resubscriptionDequeuedExpectations = [NSMutableArray array];
    for (NSUInteger i = 0; i < devices.count; i++) {
        MTRDeviceTestDelegate * delegate = delegates[i];
        __weak __auto_type weakDelegate = delegate;

        XCTestExpectation * subscriptionResetExpectation = [self expectationWithDescription:[NSString stringWithFormat:@"Subscription of device %lu reset by controller suspend", (unsigned long) i]];
        [subscriptionResetExpectations addObject:subscriptionResetExpectation];
        delegate.onSubscriptionReset = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onSubscriptionReset = nil;
            [subscriptionResetExpectation fulfill];
        };

        if (i == devices.count - 1) {
            continue;
        }

        XCTestExpectation * resubscriptionDequeuedExpectation = [self expectationWithDescription:[NSString stringWithFormat:@"ReadClient resubscription pool work of device %lu dequeued", (unsigned long) i]];
        [resubscriptionDequeuedExpectations addObject:resubscriptionDequeuedExpectation];
        dispatch_sync(queue, ^{
            delegate.onSubscriptionPoolDequeue = ^{
                __strong __auto_type strongDelegate = weakDelegate;
                strongDelegate.onSubscriptionPoolDequeue = nil;
                [resubscriptionDequeuedExpectation fulfill];
            };
        });

        // The delay makes the suspend land before the work gets its slot.
        [devices[i] _handleResubscriptionNeededWithDelayOnDeviceQueue:@(2000)];
    }

    [self addTeardownBlock:^{
        [controller resume];
    }];
    [controller suspend];

    [self waitForExpectations:subscriptionResetExpectations timeout:kTimeoutInSeconds];

    // The resubscription work only dequeues after its 2000 ms delay.
    [self waitForExpectations:resubscriptionDequeuedExpectations timeout:(2 + kTimeoutInSeconds)];

    for (MTRDevice * device in devices) {
        [self _waitForSubscriptionWorkOfDevice:device controller:controller];
        XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateUnsubscribed);
    }
    XCTAssertEqual(controller.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);

    NSMutableArray<XCTestExpectation *> * resubscribedExpectations = [NSMutableArray array];
    for (NSUInteger i = 0; i < devices.count; i++) {
        [resubscribedExpectations addObject:[self _expectationForSubscriptionEstablishedOfDevice:devices[i] delegate:delegates[i] queue:queue description:[NSString stringWithFormat:@"Device %lu subscribed again after resume", (unsigned long) i] onEstablished:nil]];
    }

    [controller resume];

    [self waitForExpectations:resubscribedExpectations timeout:60];

    for (MTRDevice * device in devices) {
        [self _waitForSubscriptionWorkOfDevice:device controller:controller];
        XCTAssertEqual([device _getInternalState], MTRInternalDeviceStateInitialSubscriptionEstablished);
    }
    XCTAssertEqual(controller.concurrentSubscriptionPool.itemCount, baselinePoolItemCount);
}

- (void)test049_CorrectTimeOnDevice
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    XCTAssertNotNil(controller);

    MTRTestCaseServerApp * app = [self startCommissionedAppWithName:@"all-clusters"
                                                          arguments:@[]
                                                         controller:controller
                                                            payload:kOnboardingPayload2
                                                             nodeID:@(kDeviceId2)];

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.forceTimeUpdateShortDelayToZero = YES;

    XCTestExpectation * reachableExpectation = [self expectationWithDescription:@"Device is reachable"];
    delegate.onReachable = ^{
        [reachableExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ reachableExpectation ] timeout:60];

    // We relaunch the app multiple times, to try to trigger time
    // synchronization loss detection. These are the different cases:
    //
    //   1) Relaunch with a bad clock, this should trigger an update.
    //   2) Relaunch with a bad clock again, this should trigger an update too:
    //      a device with no battery-backed RTC loses its clock on every power
    //      cycle, and the budget gives us room to repair several in a row.
    //   3) Same again, still within the budget, so still an update.
    //   4) Relaunch with a slightly bad clock. This should not trigger an
    //      update, because the time is not out of sync enough.
    //
    // test049a covers exhausting the budget, without relaunching the app.
    for (int i = 0; i < 4; ++i) {
        __weak __auto_type weakDelegate = delegate;

        XCTestExpectation * subscriptionDroppedExpectation = [self expectationWithDescription:@"Subscription has dropped"];
        delegate.onNotReachable = ^() {
            [subscriptionDroppedExpectation fulfill];
        };

        XCTestExpectation * resubscriptionReachableExpectation =
            [self expectationWithDescription:@"Resubscription has become reachable"];
        XCTestExpectation * gotReportsExpectation = [self expectationWithDescription:@"Resubscription got reports"];
        XCTestExpectation * correctedTime = [self expectationWithDescription:@"onUTCTimeSet called"];
        delegate.onReachable = ^() {
            __strong __auto_type strongDelegate = weakDelegate;

            strongDelegate.onReportEnd = ^() {
                __strong __auto_type strongDelegate = weakDelegate;
                strongDelegate.onReportEnd = nil;
                [gotReportsExpectation fulfill];
            };

            strongDelegate.onUTCTimeSet = ^(NSError * _Nullable error) {
                XCTAssertNil(error);
                [correctedTime fulfill];
            };
            if (i == 3) {
                correctedTime.inverted = YES;
            }
            [resubscriptionReachableExpectation fulfill];
        };

        double utcTime;
        if (i < 3) {
            utcTime = 0;
        } else {
            // Set an incorrect time that's within the range that we ignore (we
            // offset it by 4 minutes, which is smaller than the 5 minutes that
            // MTR_DEVICE_TIME_DIFFERENCE_TRIGGERING_TIME_SYNC is currently set
            // to.
            utcTime = [[NSDate dateWithTimeIntervalSinceNow:-240] timeIntervalSinceDate:MatterEpoch()];
        }
        // This will add duplicate arguments, but that shouldn't hurt anything. Last one will take precedence.
        BOOL started = [self restartApp:app additionalArguments:@[ @"--use_mock_clock", @(utcTime).stringValue ]];
        XCTAssertTrue(started);

        [self waitForExpectations:@[ subscriptionDroppedExpectation, resubscriptionReachableExpectation, gotReportsExpectation ] timeout:60];

        // correctedTime is sometimes inverted, so wait on it separately with a lower timeout to avoid
        // always waiting for at least a minute every time we don't expect onUTCTimeset to be called.
        [self waitForExpectations:@[ correctedTime ] timeout:10];
    }
}

// Tests that we only repair a device's clock BUDGET times per window, so a device that
// cannot keep its clock does not have us updating it forever.
- (void)test049a_TimeSynchronizationRepairIsRateLimited
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    XCTAssertNotNil(controller);

    // The mock clock is required, not just convenient: without it the app has to set the
    // real system clock, which it cannot do, so every SetUTCTime fails with
    // TimeNotAccepted. Starting at the Matter epoch also means the app's own priming report
    // shows a lost clock, which costs no budget because no update is scheduled yet.
    MTRTestCaseServerApp * app = [self startCommissionedAppWithName:@"all-clusters"
                                                          arguments:@[ @"--use_mock_clock", @"0" ]
                                                         controller:controller
                                                            payload:kOnboardingPayload2
                                                             nodeID:@(kDeviceId2)];
    XCTAssertNotNil(app);

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    // Repairs are scheduled rather than performed inline, so without this every iteration
    // would wait out MTR_DEVICE_TIME_UPDATE_SHORT_WAIT_TIME_SEC.
    delegate.forceTimeUpdateShortDelayToZero = YES;

    // Let the update that subscription establishment schedules finish first. It costs no
    // budget (nothing is spent unless a long-delay update was already pending), and it
    // leaves exactly that long-delay update pending, which is what a repair needs.
    XCTestExpectation * baselineTimeSet = [self expectationWithDescription:@"Baseline SetUTCTime"];
    __weak __auto_type weakDelegateForBaseline = delegate;
    delegate.onUTCTimeSet = ^(NSError * error) {
        __strong __auto_type strongDelegate = weakDelegateForBaseline;
        strongDelegate.onUTCTimeSet = nil;
        XCTAssertNil(error);
        [baselineTimeSet fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ baselineTimeSet ] timeout:60];

    // UTCTime = null means the device has no time, which is a time synchronization loss.
    NSArray * nullTimeSyncReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0)
                                                                  clusterID:@(MTRClusterIDTypeTimeSynchronizationID)
                                                                attributeID:@(MTRAttributeIDTypeClusterTimeSynchronizationAttributeUTCTimeID)],
        MTRDataKey : @ {
            MTRTypeKey : MTRNullValueType,
        }
    } ];

    // Injecting the report is enough to hit the repair path; no need to restart the app
    // with a bad clock the way test049 does.
    __weak __auto_type weakDelegate = delegate;
    __auto_type injectLoss = ^(BOOL expectRepair, NSString * label) {
        XCTestExpectation * repaired = [self expectationWithDescription:[NSString stringWithFormat:@"SetUTCTime for %@", label]];
        repaired.inverted = !expectRepair;
        XCTestExpectation * reportEnded = [self expectationWithDescription:[NSString stringWithFormat:@"Report end for %@", label]];
        // Clear the handlers as they fire, so a later report cannot reach an expectation
        // an earlier iteration is done with.
        delegate.onUTCTimeSet = ^(NSError * error) {
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onUTCTimeSet = nil;
            XCTAssertNil(error);
            [repaired fulfill];
        };
        delegate.onReportEnd = ^{
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onReportEnd = nil;
            [reportEnded fulfill];
        };

        [device unitTestInjectAttributeReport:nullTimeSyncReport fromSubscription:YES];
        [self waitForExpectations:@[ reportEnded ] timeout:kTimeoutInSeconds];
        // Short timeout for the inverted ones, so a passing test does not sit there
        // proving a negative.
        [self waitForExpectations:@[ repaired ] timeout:expectRepair ? 60 : 1];
    };

    // The whole loop runs well inside the window, so losses past the budget must not be
    // repaired.
    const int budget = 5; // MTR_DEVICE_TIME_SYNCHRONIZATION_LOSS_CHECK_BUDGET
    for (int i = 0; i < budget; ++i) {
        injectLoss(YES, [NSString stringWithFormat:@"loss %d", i]);
    }
    injectLoss(NO, @"loss past budget");
    injectLoss(NO, @"another loss past budget");

    // Forcing the window to zero stands in for waiting it out; test049c covers it sliding
    // entry by entry.
    delegate.timeSynchronizationLossDetectionCadenceOverride = @(0);
    injectLoss(YES, @"loss after window");
}

// Tests that time synchronization loss is detected even when the cached CurrentTime
// value has not changed (i.e. when the device power-cycles repeatedly and always
// reports null, matching what we already have in cache from the previous cycle).
- (void)test049b_TimeSyncLossDetectedWhenCacheUnchanged
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    delegate.timeSynchronizationLossDetectionCadenceOverride = @(0);

    [device setDelegate:delegate queue:queue];

    // Build a null CurrentTime report (UTCTime = null means the device has no time).
    NSArray * nullTimeSyncReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0)
                                                                  clusterID:@(MTRClusterIDTypeTimeSynchronizationID)
                                                                attributeID:@(MTRAttributeIDTypeClusterTimeSynchronizationAttributeUTCTimeID)],
        MTRDataKey : @ {
            MTRTypeKey : MTRNullValueType,
        }
    } ];

    // Step 1: First injection primes the cache with null CurrentTime and should
    // detect time sync loss (null UTCTime => device has no time).
    XCTestExpectation * firstLossDetected = [self expectationWithDescription:@"First time sync loss detected"];
    XCTestExpectation * firstReportEnd = [self expectationWithDescription:@"First report end"];
    delegate.onTimeSynchronizationLossDetected = ^{
        [firstLossDetected fulfill];
    };
    delegate.onReportEnd = ^{
        [firstReportEnd fulfill];
    };
    [device unitTestInjectAttributeReport:nullTimeSyncReport fromSubscription:YES];
    [self waitForExpectations:@[ firstLossDetected, firstReportEnd ] timeout:kTimeoutInSeconds];

    // Step 2: Reset the detection callback and inject the same null report again.
    // The cache still holds null from step 1, so readCacheValueChanged == NO.
    // The fix ensures we still detect the time sync loss unconditionally.
    XCTestExpectation * secondLossDetected = [self expectationWithDescription:@"Second time sync loss detected (cache unchanged)"];
    XCTestExpectation * secondReportEnd = [self expectationWithDescription:@"Second report end"];
    delegate.onTimeSynchronizationLossDetected = ^{
        [secondLossDetected fulfill];
    };
    delegate.onReportEnd = ^{
        [secondReportEnd fulfill];
    };
    [device unitTestInjectAttributeReport:nullTimeSyncReport fromSubscription:YES];
    [self waitForExpectations:@[ secondLossDetected, secondReportEnd ] timeout:kTimeoutInSeconds];

    // Step 3: Verify that a non-subscription injection does NOT trigger detection.
    XCTestExpectation * nonSubscriptionReportEnd = [self expectationWithDescription:@"Non-subscription report end"];
    XCTestExpectation * noLossFromRead = [self expectationWithDescription:@"No time sync loss from non-subscription report"];
    noLossFromRead.inverted = YES;
    delegate.onTimeSynchronizationLossDetected = ^{
        [noLossFromRead fulfill];
    };
    delegate.onReportEnd = ^{
        [nonSubscriptionReportEnd fulfill];
    };
    [device unitTestInjectAttributeReport:nullTimeSyncReport fromSubscription:NO];
    [self waitForExpectations:@[ nonSubscriptionReportEnd ] timeout:kTimeoutInSeconds];
    [self waitForExpectations:@[ noLossFromRead ] timeout:2];
}

// Tests that the window slides: budget frees up as individual repairs age out, rather
// than the whole window being discarded at once.
- (void)test049c_TimeSynchronizationRepairBudgetWindowSlides
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    // We never subscribe, so the node does not have to exist, and tearDown removes this
    // device so we start with the whole budget unspent.
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;

    [device setDelegate:delegate queue:queue];

    // Spend the whole budget (5): 3 repairs 50 minutes ago and 2 repairs 10 minutes ago.
    NSDate * fiftyMinutesAgo = [NSDate dateWithTimeIntervalSinceNow:-50 * 60];
    NSDate * tenMinutesAgo = [NSDate dateWithTimeIntervalSinceNow:-10 * 60];
    for (int i = 0; i < 3; ++i) {
        [device unitTestNoteTimeSynchronizationRepairScheduledAt:fiftyMinutesAgo];
    }
    for (int i = 0; i < 2; ++i) {
        [device unitTestNoteTimeSynchronizationRepairScheduledAt:tenMinutesAgo];
    }
    XCTAssertFalse([device unitTestShouldDetectTimeSynchronizationLoss]);

    // With a 30 minute window only the older 3 age out, so exactly 3 slots come back.
    // Expiring the window all at once would give us 5, and dropping one entry per check
    // would give us fewer.
    delegate.timeSynchronizationLossDetectionCadenceOverride = @(30 * 60);
    for (int i = 0; i < 3; ++i) {
        XCTAssertTrue([device unitTestShouldDetectTimeSynchronizationLoss]);
        [device unitTestNoteTimeSynchronizationRepairScheduledAt:[NSDate now]];
    }
    XCTAssertFalse([device unitTestShouldDetectTimeSynchronizationLoss]);
}

- (void)test049d_TimeSynchronizationLossSurvivesOverlappingReport
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    XCTAssertNotNil(controller);

    MTRTestCaseServerApp * app = [self startCommissionedAppWithName:@"all-clusters"
                                                          arguments:@[ @"--use_mock_clock", @"0" ]
                                                         controller:controller
                                                            payload:kOnboardingPayload2
                                                             nodeID:@(kDeviceId2)];
    XCTAssertNotNil(app);

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.forceTimeUpdateShortDelayToZero = YES;

    XCTestExpectation * baselineTimeSet = [self expectationWithDescription:@"Baseline SetUTCTime"];
    __weak __auto_type weakDelegate = delegate;
    delegate.onUTCTimeSet = ^(NSError * error) {
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onUTCTimeSet = nil;
        XCTAssertNil(error);
        [baselineTimeSet fulfill];
    };

    [device setDelegate:delegate queue:dispatch_get_main_queue()];

    [self waitForExpectations:@[ baselineTimeSet ] timeout:60];

    NSArray * nullTimeSyncReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0)
                                                                  clusterID:@(MTRClusterIDTypeTimeSynchronizationID)
                                                                attributeID:@(MTRAttributeIDTypeClusterTimeSynchronizationAttributeUTCTimeID)],
        MTRDataKey : @ {
            MTRTypeKey : MTRNullValueType,
        }
    } ];

    XCTestExpectation * repaired = [self expectationWithDescription:@"SetUTCTime for the loss"];
    delegate.onUTCTimeSet = ^(NSError * error) {
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onUTCTimeSet = nil;
        XCTAssertNil(error);
        [repaired fulfill];
    };

    [controller syncRunOnWorkQueue:^{
        [device unitTestSyncRunOnDeviceQueue:^ {}];
        [device _handleReportBegin];
        [device unitTestSyncRunOnDeviceQueue:^{
            [device _handleAttributeReport:nullTimeSyncReport fromSubscription:YES];
        }];
        [device _handleReportBegin];
        [device unitTestSyncRunOnDeviceQueue:^{
            [device _handleReportEnd];
            [device _handleReportEnd];
        }];
    } error:nil];

    [self waitForExpectations:@[ repaired ] timeout:60];
}

- (NSArray<NSDictionary<NSString *, id> *> *)_unitTestingClusterReportWithAttributeCount:(NSUInteger)count dataVersion:(unsigned int)dataVersion changedAttributeIndex:(NSUInteger)changedIndex
{
    NSMutableArray * report = [NSMutableArray array];
    for (NSUInteger i = 0; i < count; ++i) {
        [report addObject:@{
            MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) attributeID:@(i)],
            MTRDataKey : @ {
                MTRDataVersionKey : @(dataVersion),
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(i == changedIndex ? 1000 + i : i),
            }
        }];
    }
    return report;
}

- (void)test049e_UnchangedAttributeReportLogsOneSummaryLine
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device setDelegate:delegate queue:queue];

    const NSUInteger attributeCount = 20;
    __auto_type * clusterPath = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID)];
    NSString * deviceTag = [NSString stringWithFormat:@"%p", device];
    NSString * nodeTag = [NSString stringWithFormat:@"node 0x%016llX", (unsigned long long) kDeviceId1];

    __block os_unfair_lock linesLock = OS_UNFAIR_LOCK_INIT;
    NSMutableArray<NSString *> * defaultLines = [NSMutableArray array];
    NSMutableArray<NSString *> * detailLines = [NSMutableArray array];
    MTRSetLogCallback(MTRLogTypeDetail, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if (![message containsString:deviceTag] && ![message containsString:nodeTag]) {
            return;
        }
        os_unfair_lock_lock(&linesLock);
        [(type == MTRLogTypeDetail ? detailLines : defaultLines) addObject:message];
        os_unfair_lock_unlock(&linesLock);
    });
    [self addTeardownBlock:^{
        MTRSetLogCallback(MTRLogTypeError, nil);
    }];

    NSMutableArray<NSDictionary<NSString *, id> *> * receivedAttributes = [NSMutableArray array];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        [receivedAttributes addObjectsFromArray:data];
    };

    XCTestExpectation * primed = [self expectationWithDescription:@"priming report end"];
    delegate.onReportEnd = ^{
        [primed fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:1 changedAttributeIndex:NSNotFound] fromSubscription:YES];
    [self waitForExpectations:@[ primed ] timeout:kTimeoutInSeconds];
    XCTAssertEqual(receivedAttributes.count, attributeCount);

    NSArray<NSString *> * (^linesContaining)(NSArray<NSString *> *, NSString *) = ^(NSArray<NSString *> * lines, NSString * text) {
        os_unfair_lock_lock(&linesLock);
        NSArray * matching = [lines filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"SELF CONTAINS %@", text]];
        os_unfair_lock_unlock(&linesLock);
        return matching;
    };
    void (^clearLines)(void) = ^{
        os_unfair_lock_lock(&linesLock);
        [defaultLines removeAllObjects];
        [detailLines removeAllObjects];
        os_unfair_lock_unlock(&linesLock);
        [receivedAttributes removeAllObjects];
    };

    clearLines();
    XCTestExpectation * unchangedEnd = [self expectationWithDescription:@"unchanged report end"];
    delegate.onReportEnd = ^{
        [unchangedEnd fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:2 changedAttributeIndex:NSNotFound] fromSubscription:YES];
    [self waitForExpectations:@[ unchangedEnd ] timeout:kTimeoutInSeconds];

    MTRDeviceClusterData * clusterData = [device unitTestGetClusterDataForPath:clusterPath];
    XCTAssertEqualObjects(clusterData.dataVersion, @(2));
    XCTAssertEqual(clusterData.attributes.count, attributeCount);
    for (NSUInteger i = 0; i < attributeCount; ++i) {
        XCTAssertEqualObjects(clusterData.attributes[@(i)][MTRValueKey], @(i));
    }
    XCTAssertEqual(receivedAttributes.count, 0);
    XCTAssertEqual(linesContaining(defaultLines, @"filtered - same as read cache").count, 0);
    XCTAssertEqual(linesContaining(detailLines, @"filtered - same as read cache").count, attributeCount);
    NSString * summaryPrefix = [NSString stringWithFormat:@"report of %lu attributes", (unsigned long) attributeCount];
    NSArray<NSString *> * summaries = linesContaining(defaultLines, summaryPrefix);
    XCTAssertEqual(summaries.count, 1);
    XCTAssertTrue([summaries.firstObject containsString:@"0 values, 0 errors, 20 same as read cache, 0 expected value still present, 0 no data"]);

    clearLines();
    const NSUInteger changedIndex = 7;
    XCTestExpectation * changedEnd = [self expectationWithDescription:@"changed report end"];
    delegate.onReportEnd = ^{
        [changedEnd fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:3 changedAttributeIndex:changedIndex] fromSubscription:YES];
    [self waitForExpectations:@[ changedEnd ] timeout:kTimeoutInSeconds];

    XCTAssertEqual(receivedAttributes.count, 1);
    MTRAttributePath * receivedPath = receivedAttributes.firstObject[MTRAttributePathKey];
    XCTAssertEqualObjects(receivedPath.attribute, @(changedIndex));
    clusterData = [device unitTestGetClusterDataForPath:clusterPath];
    XCTAssertEqualObjects(clusterData.dataVersion, @(3));
    XCTAssertEqualObjects(clusterData.attributes[@(changedIndex)][MTRValueKey], @(1000 + changedIndex));
    XCTAssertEqual(linesContaining(defaultLines, @"filtered - same as read cache").count, 0);
    summaries = linesContaining(defaultLines, summaryPrefix);
    XCTAssertEqual(summaries.count, 1);
    XCTAssertTrue([summaries.firstObject containsString:@"1 values, 0 errors, 19 same as read cache, 0 expected value still present, 0 no data"]);

    const NSUInteger expectedIndex = 3;
    __auto_type * expectedPath = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) attributeID:@(expectedIndex)];
    uint64_t expectedValueID = 0;
    XCTestExpectation * expectedValueDelivered = [self expectationWithDescription:@"expected value delivered"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        XCTAssertEqualObjects(data.firstObject[MTRAttributePathKey], expectedPath);
        [expectedValueDelivered fulfill];
    };
    [device setExpectedValues:@[ @{
        MTRAttributePathKey : expectedPath,
        MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(500) },
    } ]
        expectedValueInterval:@(60000)
              expectedValueID:&expectedValueID];
    [self addTeardownBlock:^{
        [device removeExpectedValuesForAttributePaths:@[ expectedPath ] expectedValueID:expectedValueID];
    }];
    [self waitForExpectations:@[ expectedValueDelivered ] timeout:kTimeoutInSeconds];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        [receivedAttributes addObjectsFromArray:data];
    };

    clearLines();
    XCTestExpectation * expectedValueEnd = [self expectationWithDescription:@"expected value report end"];
    delegate.onReportEnd = ^{
        [expectedValueEnd fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:4 changedAttributeIndex:changedIndex] fromSubscription:YES];
    [self waitForExpectations:@[ expectedValueEnd ] timeout:kTimeoutInSeconds];

    XCTAssertEqual(receivedAttributes.count, 0);
    clusterData = [device unitTestGetClusterDataForPath:clusterPath];
    XCTAssertEqualObjects(clusterData.dataVersion, @(4));
    XCTAssertEqualObjects(clusterData.attributes[@(expectedIndex)][MTRValueKey], @(expectedIndex));
    XCTAssertEqual(linesContaining(defaultLines, @"filtered - ").count, 0);
    XCTAssertEqual(linesContaining(detailLines, @"filtered - expected value still present").count, 1);
    XCTAssertEqual(linesContaining(detailLines, @"filtered - same as read cache").count, attributeCount - 1);
    summaries = linesContaining(defaultLines, summaryPrefix);
    XCTAssertEqual(summaries.count, 1);
    XCTAssertTrue([summaries.firstObject containsString:@"0 values, 0 errors, 19 same as read cache, 1 expected value still present, 0 no data"]);

    XCTestExpectation * expectedValueRemoved = [self expectationWithDescription:@"expected value removed"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        [expectedValueRemoved fulfill];
    };
    [device removeExpectedValuesForAttributePaths:@[ expectedPath ] expectedValueID:expectedValueID];
    [self waitForExpectations:@[ expectedValueRemoved ] timeout:kTimeoutInSeconds];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        [receivedAttributes addObjectsFromArray:data];
    };

    const NSUInteger replacedIndex = 5;
    __auto_type * replacedPath = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) attributeID:@(replacedIndex)];

    clearLines();
    NSMutableArray * noDataReport = [[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:5 changedAttributeIndex:changedIndex] mutableCopy];
    noDataReport[replacedIndex] = @{ MTRAttributePathKey : replacedPath };
    XCTestExpectation * noDataEnd = [self expectationWithDescription:@"no data report end"];
    delegate.onReportEnd = ^{
        [noDataEnd fulfill];
    };
    [sController syncRunOnWorkQueue:^{
        [device _handleReportBegin];
        [device unitTestSyncRunOnDeviceQueue:^{
            [device _handleAttributeReport:noDataReport fromSubscription:YES];
            [device _handleReportEnd];
        }];
    } error:nil];
    [self waitForExpectations:@[ noDataEnd ] timeout:kTimeoutInSeconds];

    XCTAssertEqual(receivedAttributes.count, 0);
    clusterData = [device unitTestGetClusterDataForPath:clusterPath];
    XCTAssertEqualObjects(clusterData.attributes[@(replacedIndex)][MTRValueKey], @(replacedIndex));
    XCTAssertEqual(linesContaining(defaultLines, @"filtered - ").count, 0);
    summaries = linesContaining(defaultLines, summaryPrefix);
    XCTAssertEqual(summaries.count, 1);
    XCTAssertTrue([summaries.firstObject containsString:@"0 values, 0 errors, 19 same as read cache, 0 expected value still present, 1 no data"]);

    clearLines();
    NSMutableArray * errorReport = [[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:6 changedAttributeIndex:changedIndex] mutableCopy];
    errorReport[replacedIndex] = @{
        MTRAttributePathKey : replacedPath,
        MTRErrorKey : [NSError errorWithDomain:MTRInteractionErrorDomain code:MTRInteractionErrorCodeUnsupportedAttribute userInfo:nil],
    };
    XCTestExpectation * errorEnd = [self expectationWithDescription:@"error report end"];
    delegate.onReportEnd = ^{
        [errorEnd fulfill];
    };
    [device unitTestInjectAttributeReport:errorReport fromSubscription:YES];
    [self waitForExpectations:@[ errorEnd ] timeout:kTimeoutInSeconds];

    XCTAssertEqual(receivedAttributes.count, 1);
    XCTAssertEqualObjects(receivedAttributes.firstObject[MTRAttributePathKey], replacedPath);
    XCTAssertNotNil(receivedAttributes.firstObject[MTRErrorKey]);
    clusterData = [device unitTestGetClusterDataForPath:clusterPath];
    XCTAssertNil(clusterData.attributes[@(replacedIndex)]);
    XCTAssertEqual(linesContaining(defaultLines, @"filtered - ").count, 0);
    summaries = linesContaining(defaultLines, summaryPrefix);
    XCTAssertEqual(summaries.count, 1);
    XCTAssertTrue([summaries.firstObject containsString:@"0 values, 1 errors, 19 same as read cache, 0 expected value still present, 0 no data"]);
    XCTAssertEqual(linesContaining(defaultLines, @"dataVersion = ").count, 0);
    NSString * injectedLine = [NSString stringWithFormat:@"injected attribute report (%p) with %lu attributes", errorReport, (unsigned long) attributeCount];
    XCTAssertEqual(linesContaining(defaultLines, injectedLine).count, 1);
}

- (void)test049g_ReportPathDefaultLogsCarryNodeIDNotDeviceDescription
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device setDelegate:delegate queue:queue];

    NSString * deviceTag = [NSString stringWithFormat:@"%p", device];
    NSString * nodeTag = [NSString stringWithFormat:@"node 0x%016llX", (unsigned long long) kDeviceId1];
    NSString * descriptionMarker = @"<MTRDevice_Concrete: ";
    // The NSString form of MTRClusterPath and MTRAttributePath, which carries the cluster and attribute names.
    NSString * pathObjectMarker = @"<MTRClusterPath endpoint ";
    NSString * attributePathObjectMarker = @"<MTRAttributePath endpoint ";

    __block os_unfair_lock linesLock = OS_UNFAIR_LOCK_INIT;
    NSMutableArray<NSString *> * defaultLines = [NSMutableArray array];
    NSMutableArray<NSString *> * detailLines = [NSMutableArray array];
    MTRSetLogCallback(MTRLogTypeDetail, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if (![message containsString:deviceTag] && ![message containsString:nodeTag]) {
            return;
        }
        os_unfair_lock_lock(&linesLock);
        [(type == MTRLogTypeDetail ? detailLines : defaultLines) addObject:message];
        os_unfair_lock_unlock(&linesLock);
    });
    [self addTeardownBlock:^{
        MTRSetLogCallback(MTRLogTypeError, nil);
    }];
    NSArray<NSString *> * (^linesContaining)(NSArray<NSString *> *, NSString *) = ^(NSArray<NSString *> * lines, NSString * text) {
        os_unfair_lock_lock(&linesLock);
        NSArray * matching = [lines filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"SELF CONTAINS %@", text]];
        os_unfair_lock_unlock(&linesLock);
        return matching;
    };

    const NSUInteger attributeCount = 4;
    const NSUInteger changedIndex = 2;
    XCTestExpectation * primed = [self expectationWithDescription:@"priming report end"];
    delegate.onReportEnd = ^{
        [primed fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:1 changedAttributeIndex:NSNotFound] fromSubscription:YES];
    [self waitForExpectations:@[ primed ] timeout:kTimeoutInSeconds];

    os_unfair_lock_lock(&linesLock);
    [defaultLines removeAllObjects];
    [detailLines removeAllObjects];
    os_unfair_lock_unlock(&linesLock);

    // A new data version and one changed value. DataVersion is noted once per reported attribute (each compares
    // against the committed version), so there is one DataVersion line per attribute, one reported-values line
    // and one summary.
    XCTestExpectation * changedEnd = [self expectationWithDescription:@"changed report end"];
    delegate.onReportEnd = ^{
        [changedEnd fulfill];
    };
    [device unitTestInjectAttributeReport:[self _unitTestingClusterReportWithAttributeCount:attributeCount dataVersion:2 changedAttributeIndex:changedIndex] fromSubscription:YES];
    [self waitForExpectations:@[ changedEnd ] timeout:kTimeoutInSeconds];

    NSArray<NSString *> * dataVersionLines = linesContaining(defaultLines, @"updated DataVersion");
    NSArray<NSString *> * reportedLines = linesContaining(defaultLines, @"report from reported values");
    NSArray<NSString *> * summaryLines = linesContaining(defaultLines, [NSString stringWithFormat:@"report of %lu attributes", (unsigned long) attributeCount]);
    XCTAssertEqual(dataVersionLines.count, attributeCount);
    XCTAssertEqual(reportedLines.count, 1);
    XCTAssertEqual(summaryLines.count, 1);

    for (NSString * line in [[dataVersionLines arrayByAddingObjectsFromArray:reportedLines] arrayByAddingObjectsFromArray:summaryLines]) {
        XCTAssertTrue([line containsString:nodeTag], @"%@", line);
        XCTAssertFalse([line containsString:descriptionMarker], @"%@", line);
    }
    // DataVersion and reported-values lines keep the full path, so the cluster and attribute names stay in the log.
    NSString * clusterName = MTRClusterNameForID(MTRClusterIDTypeUnitTestingID);
    NSString * attributeName = MTRAttributeNameForID(MTRClusterIDTypeUnitTestingID, (MTRAttributeIDType) changedIndex);
    for (NSString * name in @[ clusterName, attributeName ]) {
        XCTAssertGreaterThan(name.length, 0);
        XCTAssertFalse([name hasPrefix:@"<Unknown"], @"%@", name);
    }
    NSString * clusterPair = [NSString stringWithFormat:@"(%llu, %@)", (unsigned long long) MTRClusterIDTypeUnitTestingID, clusterName];
    NSString * attributePair = [NSString stringWithFormat:@"(%llu, %@)", (unsigned long long) changedIndex, attributeName];
    NSString * reportedLine = reportedLines.firstObject;
    NSString * changedAttribute = [NSString stringWithFormat:@"attribute 0x%llx %@", (unsigned long long) changedIndex, attributePair];
    // The tests stop at the first failed assertion, so the name checks run first and together: one failure lists
    // every line that lost a name.
    NSMutableArray<NSString *> * missingNames = [NSMutableArray array];
    for (NSString * line in dataVersionLines) {
        if (![line containsString:clusterPair]) {
            [missingNames addObject:[NSString stringWithFormat:@"DataVersion line lacks %@: %@", clusterPair, line]];
        }
    }
    if (![reportedLine containsString:clusterPair]) {
        [missingNames addObject:[NSString stringWithFormat:@"reported-values line lacks %@: %@", clusterPair, reportedLine]];
    }
    if (![reportedLine containsString:changedAttribute]) {
        [missingNames addObject:[NSString stringWithFormat:@"reported-values line lacks %@: %@", changedAttribute, reportedLine]];
    }
    XCTAssertEqual(missingNames.count, 0, @"%@", [missingNames componentsJoinedByString:@"\n"]);

    NSString * clusterPathPrefix = [NSString stringWithFormat:@"%@1 cluster 0x%llx ", pathObjectMarker, (unsigned long long) MTRClusterIDTypeUnitTestingID];
    for (NSString * line in dataVersionLines) {
        XCTAssertTrue([line containsString:clusterPathPrefix], @"%@", line);
        XCTAssertTrue([line hasSuffix:@"to 2"], @"%@", line);
    }
    NSString * attributePathPrefix = [NSString stringWithFormat:@"%@1 cluster 0x%llx ", attributePathObjectMarker, (unsigned long long) MTRClusterIDTypeUnitTestingID];
    XCTAssertTrue([reportedLine containsString:attributePathPrefix], @"%@", reportedLine);
    NSString * summaryLine = summaryLines.firstObject;
    XCTAssertFalse([summaryLine containsString:pathObjectMarker], @"%@", summaryLine);
    XCTAssertFalse([summaryLine containsString:attributePathObjectMarker], @"%@", summaryLine);
}

- (void)test049f_SubscriptionAndReadReportsLogCountsNotValuesAtDefault
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    __block os_unfair_lock linesLock = OS_UNFAIR_LOCK_INIT;
    NSMutableArray<NSString *> * defaultLines = [NSMutableArray array];
    NSMutableArray<NSString *> * detailLines = [NSMutableArray array];
    MTRSetLogCallback(MTRLogTypeDetail, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        os_unfair_lock_lock(&linesLock);
        [(type == MTRLogTypeDetail ? detailLines : defaultLines) addObject:message];
        os_unfair_lock_unlock(&linesLock);
    });
    [self addTeardownBlock:^{
        MTRSetLogCallback(MTRLogTypeError, nil);
    }];
    NSArray<NSString *> * (^linesMatching)(NSArray<NSString *> *, NSPredicate *) = ^(NSArray<NSString *> * lines, NSPredicate * predicate) {
        os_unfair_lock_lock(&linesLock);
        NSArray * matching = [lines filteredArrayUsingPredicate:predicate];
        os_unfair_lock_unlock(&linesLock);
        return matching;
    };
    NSPredicate * (^containing)(NSString *) = ^(NSString * text) {
        return [NSPredicate predicateWithFormat:@"SELF CONTAINS %@", text];
    };

    __auto_type * charStringPath = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) attributeID:@(MTRAttributeIDTypeClusterUnitTestingAttributeCharStringID)];
    __auto_type * cluster = [[MTRBaseClusterUnitTesting alloc] initWithDevice:GetConnectedDevice() endpointID:@(1) queue:queue];
    XCTestExpectation * originalRead = [self expectationWithDescription:@"original charString read"];
    __block NSString * originalCharString;
    [cluster readAttributeCharStringWithCompletion:^(NSString * _Nullable value, NSError * _Nullable error) {
        XCTAssertNil(error);
        originalCharString = value;
        [originalRead fulfill];
    }];
    [self waitForExpectations:@[ originalRead ] timeout:kTimeoutInSeconds];
    XCTAssertNotNil(originalCharString);
    __auto_type * restoreCluster = [[MTRBaseClusterUnitTesting alloc] initWithDevice:GetConnectedDevice() endpointID:@(1) queue:dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0)];
    [self addTeardownBlock:^{
        dispatch_semaphore_t restored = dispatch_semaphore_create(0);
        __block NSError * restoreError;
        [restoreCluster writeAttributeCharStringWithValue:originalCharString completion:^(NSError * _Nullable error) {
            restoreError = error;
            dispatch_semaphore_signal(restored);
        }];
        XCTAssertEqual(dispatch_semaphore_wait(restored, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC)), 0);
        XCTAssertNil(restoreError);
    }];
    void (^writeToken)(NSString *) = ^(NSString * token) {
        XCTestExpectation * written = [self expectationWithDescription:@"charString written"];
        [cluster writeAttributeCharStringWithValue:token completion:^(NSError * _Nullable error) {
            XCTAssertNil(error);
            [written fulfill];
        }];
        [self waitForExpectations:@[ written ] timeout:kTimeoutInSeconds];
        os_unfair_lock_lock(&linesLock);
        [defaultLines removeAllObjects];
        [detailLines removeAllObjects];
        os_unfair_lock_unlock(&linesLock);
    };
    BOOL (^reportCarriesToken)(NSArray<NSDictionary<NSString *, id> *> *, NSString *) = ^BOOL(NSArray<NSDictionary<NSString *, id> *> * data, NSString * token) {
        for (NSDictionary<NSString *, id> * item in data) {
            if ([item[MTRAttributePathKey] isEqual:charStringPath] && [item[MTRDataKey][MTRValueKey] isEqual:token]) {
                return YES;
            }
        }
        return NO;
    };

    NSString * readToken = [NSString stringWithFormat:@"r%09u", arc4random_uniform(1000000000)];
    writeToken(readToken);
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    __auto_type * readDelegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    readDelegate.skipSetupSubscription = YES;
    XCTestExpectation * readDelivered = [self expectationWithDescription:@"read-through value delivered"];
    readDelegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        if (reportCarriesToken(data, readToken)) {
            [readDelivered fulfill];
        }
    };
    [device setDelegate:readDelegate queue:queue];
    [device readAttributeWithEndpointID:charStringPath.endpoint clusterID:charStringPath.cluster attributeID:charStringPath.attribute params:nil];
    [self waitForExpectations:@[ readDelivered ] timeout:60];

    XCTAssertEqual(linesMatching(defaultLines, containing(readToken)).count, 0);
    XCTAssertGreaterThan(linesMatching(detailLines, containing(readToken)).count, 0);
    NSPredicate * readCountLine = [NSPredicate predicateWithFormat:@"SELF MATCHES %@", @"Read attribute work item \\[[0-9]+\\] result: \\(0x[0-9a-f]+\\) with 1 attributes .*"];
    XCTAssertGreaterThan(linesMatching(defaultLines, readCountLine).count, 0);

    [sController removeDevice:device];
    [sController.controllerDataStore clearAllStoredClusterData];
    [sController.controllerDataStore clearDeviceDataForNodeID:@(kDeviceId1)];

    NSString * subscriptionToken = [NSString stringWithFormat:@"s%09u", arc4random_uniform(1000000000)];
    writeToken(subscriptionToken);
    device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    NSString * deviceTag = [NSString stringWithFormat:@"%p", device];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    __block BOOL tokenDelivered = NO;
    __block NSUInteger eventsReceived = 0;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        tokenDelivered = tokenDelivered || reportCarriesToken(data, subscriptionToken);
    };
    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        eventsReceived += data.count;
    };
    XCTestExpectation * primed = [self expectationWithDescription:@"subscription priming report end"];
    __weak __auto_type weakDelegate = delegate;
    delegate.onReportEnd = ^{
        [primed fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };
    [device setDelegate:delegate queue:queue];
    [self waitForExpectations:@[ primed ] timeout:60];
    XCTAssertTrue(tokenDelivered);
    XCTAssertGreaterThan(eventsReceived, 0);

    XCTAssertEqual(linesMatching(defaultLines, containing(subscriptionToken)).count, 0);
    XCTAssertGreaterThan(linesMatching(detailLines, containing(subscriptionToken)).count, 0);
    NSString * subscribedNodeTag = [NSString stringWithFormat:@"node 0x%016llX", (unsigned long long) kDeviceId1];
    NSArray<NSString *> * attributeLines = linesMatching(defaultLines, [NSPredicate predicateWithFormat:@"(SELF CONTAINS %@ OR SELF CONTAINS %@) AND SELF CONTAINS %@", deviceTag, subscribedNodeTag, @"got attribute report ("]);
    NSArray<NSString *> * attributeCountLines = [attributeLines filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"SELF MATCHES %@", @".* got attribute report \\(0x[0-9a-f]+\\) with [0-9]+ attributes"]];
    XCTAssertGreaterThan(attributeLines.count, 0);
    XCTAssertEqual(attributeCountLines.count, attributeLines.count);
    NSArray<NSString *> * eventLines = linesMatching(defaultLines, [NSPredicate predicateWithFormat:@"(SELF CONTAINS %@ OR SELF CONTAINS %@) AND SELF CONTAINS %@", deviceTag, subscribedNodeTag, @"got event report ("]);
    NSArray<NSString *> * eventCountLines = [eventLines filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"SELF MATCHES %@", @".* got event report \\(0x[0-9a-f]+\\) with [0-9]+ events"]];
    XCTAssertGreaterThan(eventLines.count, 0);
    XCTAssertEqual(eventCountLines.count, eventLines.count);
    XCTAssertEqual(linesMatching(defaultLines, containing(@"eventNumber = ")).count, 0);
    XCTAssertGreaterThan(linesMatching(detailLines, containing(@"eventNumber = ")).count, 0);

    NSString * nodeTag = [NSString stringWithFormat:@"node 0x%016llX", (unsigned long long) kDeviceId1];
    NSArray<NSString *> * nodeAttributeLines = linesMatching(defaultLines, [NSPredicate predicateWithFormat:@"SELF CONTAINS %@ AND SELF CONTAINS %@", nodeTag, @"got attribute report ("]);
    NSArray<NSString *> * nodeEventLines = linesMatching(defaultLines, [NSPredicate predicateWithFormat:@"SELF CONTAINS %@ AND SELF CONTAINS %@", nodeTag, @"got event report ("]);
    XCTAssertGreaterThan(nodeAttributeLines.count, 0);
    XCTAssertGreaterThan(nodeEventLines.count, 0);
    NSPredicate * reportLineWithDescription = [NSPredicate predicateWithFormat:@"(SELF CONTAINS %@ OR SELF CONTAINS %@) AND SELF CONTAINS %@", @"got attribute report (", @"got event report (", @"<MTRDevice_Concrete: "];
    XCTAssertEqual(linesMatching(defaultLines, reportLineWithDescription).count, 0);
}

- (void)test050_readAttributePaths_withWildCardPath
{
    __auto_type * device = [MTRDevice deviceWithNodeID:kDeviceId1 deviceController:sController];
    dispatch_queue_t queue = dispatch_get_main_queue();

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    delegate.onReportEnd = ^{
        [subscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    // read wildcard values
    NSArray * values = [device readAttributePaths:@[ [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:nil attributeID:nil] ]];

    XCTAssertNotNil(values);
    // Conservatively assume all-clusters-app has more than 100 attributes ready by MTRDevice by subscription establishment time (last count 1308)
    XCTAssertGreaterThan(values.count, 100);
}

#pragma mark - Expected value interval starts when the request is sent

// These tests use the Int8u attribute of the Unit Testing cluster on endpoint 1.  The device's cache is given a
// value (kExpectedValueTestCachedValue) that differs from the expected value, so that setting an expected value and
// rolling it back are both reported.  No subscription is set up, so nothing else changes the cached value.
static const unsigned kExpectedValueTestCachedValue = 3;

- (MTRAttributePath *)_expectedValueTestPath
{
    return [MTRAttributePath attributePathWithEndpointID:@(1)
                                               clusterID:@(MTRClusterIDTypeUnitTestingID)
                                             attributeID:@(MTRAttributeIDTypeClusterUnitTestingAttributeInt8uID)];
}

- (NSDictionary<NSString *, id> *)_expectedValueTestDataValue:(unsigned)value
{
    return @{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(value) };
}

// Returns the device for kDeviceId1 with a delegate attached, no subscription, and kExpectedValueTestCachedValue in
// its cache for the test path.
- (MTRDevice *)_expectedValueTestDeviceWithDelegate:(MTRDeviceTestDelegateWithSubscriptionSetupOverride * __autoreleasing *)delegateOut
{
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device setDelegate:delegate queue:dispatch_get_main_queue()];

    XCTestExpectation * cached = [[XCTestExpectation alloc] initWithDescription:@"Cached value injected"];
    delegate.onReportEnd = ^{
        [cached fulfill];
    };
    MTRAttributePath * path = [self _expectedValueTestPath];
    [device unitTestInjectAttributeReport:@[ TestAttributeResponseValue(path.endpoint, path.cluster, path.attribute, kExpectedValueTestCachedValue) ]
                         fromSubscription:YES];
    [self waitForExpectations:@[ cached ] timeout:kTimeoutInSeconds];
    delegate.onReportEnd = nil;

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue));
    *delegateOut = delegate;
    return device;
}

// Records the time of every report for the test path that rolls `expectedValue` back to the cached value, and
// fulfills `rolledBack` (if not nil) on the first one.
- (NSMutableArray<NSDate *> *)_recordRollbacksOfExpectedValue:(unsigned)expectedValue
                                                   onDelegate:(MTRDeviceTestDelegate *)delegate
                                                   rolledBack:(XCTestExpectation * _Nullable)rolledBack
{
    MTRAttributePath * path = [self _expectedValueTestPath];
    NSMutableArray<NSDate *> * rollbackTimes = [NSMutableArray array];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * value in data) {
            if (![value[MTRAttributePathKey] isEqual:path]) {
                continue;
            }
            if ([value[MTRDataKey][MTRValueKey] isEqual:@(kExpectedValueTestCachedValue)] &&
                [value[MTRPreviousDataKey][MTRValueKey] isEqual:@(expectedValue)]) {
                [rollbackTimes addObject:[NSDate now]];
                if (rollbackTimes.count == 1) {
                    [rolledBack fulfill];
                }
            }
        }
    };
    return rollbackTimes;
}

// Returns once everything already dispatched to the device queue has run.
- (void)_waitForDeviceQueue:(MTRDevice *)device
{
    __block BOOL ran = NO;
    [device unitTestSyncRunOnDeviceQueue:^{
        ran = YES;
    }];
    XCTAssertTrue(ran);
}

// Returns once the device's work queue is empty and everything already dispatched to the device queue has run.
- (void)_waitForEmptyWorkQueueOfDevice:(MTRDevice *)device timeout:(NSTimeInterval)timeout
{
    XCTNSPredicateExpectation * drained = [[XCTNSPredicateExpectation alloc]
        initWithPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary<NSString *, id> * _Nullable bindings) {
            return device.asyncWorkQueue.itemCount == 0;
        }]
                   object:nil];
    [self waitForExpectations:@[ drained ] timeout:timeout];
    [self _waitForDeviceQueue:device];
}

// Waits until a hold from HoldDeviceWorkQueue has ended, and returns the time it ended.
- (NSDate *)_waitForHoldRelease:(NSMutableArray<NSDate *> *)releaseTimes
{
    XCTNSPredicateExpectation * released = [[XCTNSPredicateExpectation alloc] initWithPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary<NSString *, id> * _Nullable bindings) {
        @synchronized(releaseTimes) {
            return releaseTimes.count > 0;
        }
    }]
                                                                                         object:nil];
    [self waitForExpectations:@[ released ] timeout:(3 * kTimeoutInSeconds)];
    @synchronized(releaseTimes) {
        return releaseTimes.firstObject;
    }
}

- (void)_invokeUnitTestingCommand:(NSNumber *)commandID
                    expectedValue:(unsigned)expectedValue
            expectedValueInterval:(NSNumber *)expectedValueInterval
               timedInvokeTimeout:(NSNumber * _Nullable)timedInvokeTimeout
                         onDevice:(MTRDevice *)device
                       completion:(MTRDeviceResponseHandler)completion
{
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeUnitTestingID)
                              commandID:commandID
                          commandFields:@{ MTRTypeKey : MTRStructureValueType, MTRValueKey : @[] }
                         expectedValues:@[ @{ MTRAttributePathKey : [self _expectedValueTestPath], MTRDataKey : [self _expectedValueTestDataValue:expectedValue] } ]
                  expectedValueInterval:expectedValueInterval
                     timedInvokeTimeout:timedInvokeTimeout
                                  queue:dispatch_get_main_queue()
                             completion:completion];
}

- (void)test051_InvokeExpectedValueDoesNotExpireWhileQueued
{
    // A command that waits in the work queue for longer than its expected value interval keeps its expected value
    // for the whole wait: nothing is rolled back before the command is sent.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 9;
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:nil];

    HoldDeviceWorkQueue(device, 3);
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                      expectedValue:expectedValue
              expectedValueInterval:@(1000)
                 timedInvokeTimeout:nil
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertNil(error);
                             [invokeDone fulfill];
                         }];

    // Twice the interval, with the command still queued behind the hold.
    XCTestExpectation * stillQueued = [[XCTestExpectation alloc] initWithDescription:@"Command still queued"];
    stillQueued.inverted = YES;
    [self waitForExpectations:@[ stillQueued ] timeout:2];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(expectedValue));
    XCTAssertEqual(rollbackTimes.count, 0);

    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
}

- (void)test052_InvokeExpectedValueIntervalStartsAtSend
{
    // The expected value interval of a queued command runs from the time the command is sent, so the rollback
    // comes no earlier than one interval after the queue reaches the command.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 9;
    const NSTimeInterval interval = 1;
    // Waited on with XCTWaiter, so that a missing rollback fails on the assertion below.
    XCTestExpectation * rolledBack = [[XCTestExpectation alloc] initWithDescription:@"Expected value rolled back"];
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:rolledBack];

    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1.5 * interval);
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                      expectedValue:expectedValue
              expectedValueInterval:@(interval * 1000)
                 timedInvokeTimeout:nil
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertNil(error);
                             [invokeDone fulfill];
                         }];

    XCTAssertEqual([XCTWaiter waitForExpectations:@[ rolledBack ] timeout:(3 * kTimeoutInSeconds)], XCTWaiterResultCompleted);
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];

    NSDate * releaseTime = [self _waitForHoldRelease:releaseTimes];
    XCTAssertNotNil(releaseTime);
    // Allow a little timer slack below the full interval.
    XCTAssertGreaterThanOrEqual([rollbackTimes.firstObject timeIntervalSinceDate:releaseTime], 0.9 * interval);
}

- (void)test053_InvokeFailureAfterSendRollsBackExpectedValue
{
    // A command that fails once sent rolls its expected value back at the failure, long before its interval ends.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 9;
    XCTestExpectation * rolledBack = [[XCTestExpectation alloc] initWithDescription:@"Expected value rolled back"];
    [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:rolledBack];

    HoldDeviceWorkQueue(device, 0.5);
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke failed"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestNotHandledID)
                      expectedValue:expectedValue
              expectedValueInterval:@(60000)
                 timedInvokeTimeout:nil
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertNotNil(error);
                             [invokeDone fulfill];
                         }];
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];

    // The rollback runs on the device queue right after the completion is dispatched.
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
    [self waitForExpectations:@[ rolledBack ] timeout:kTimeoutInSeconds];
}

- (void)test054_InvokeTimedOutBeforeSendLeavesNoExpectedValue
{
    // A timed invoke that waits in the queue past its timeout is never sent, and its expected value goes away with it.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 9;

    HoldDeviceWorkQueue(device, 1.5);
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke timed out in the queue"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                      expectedValue:expectedValue
              expectedValueInterval:@(60000)
                 timedInvokeTimeout:@(500)
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertTrue([MTRErrorTestUtils error:error isInteractionModelError:MTRInteractionErrorCodeTimeout]);
                             [invokeDone fulfill];
                         }];
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];

    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test055_InvokeDroppedByInvalidateLeavesNoExpectedValue
{
    // A command still queued when the device is invalidated is never sent, and its expected value goes away with it.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 9;

    HoldDeviceWorkQueue(device, 2);
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                      expectedValue:expectedValue
              expectedValueInterval:@(60000)
                 timedInvokeTimeout:nil
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             // Not checked: the device is invalidated while the command is queued, and what the
                             // caller of a dropped command hears is outside this test.
                         }];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(expectedValue));

    [sController removeDevice:device];

    // Work item cancel handlers run on the device queue.
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)_writeUnitTestingInt8u:(unsigned)value expectedValueInterval:(NSNumber *)expectedValueInterval onDevice:(MTRDevice *)device
{
    MTRAttributePath * path = [self _expectedValueTestPath];
    // The accessory's own value is 0 and stays 0: the writes here only differ from the value in the device's cache.
    [device writeAttributeWithEndpointID:path.endpoint
                               clusterID:path.cluster
                             attributeID:path.attribute
                                   value:[self _expectedValueTestDataValue:value]
                   expectedValueInterval:expectedValueInterval
                       timedWriteTimeout:nil];
}

- (void)test056_WriteExpectedValueDoesNotExpireWhileQueued
{
    // A write that waits in the work queue for longer than its expected value interval keeps its expected value for
    // the whole wait.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 0;
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:nil];

    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 3);
    [self _writeUnitTestingInt8u:expectedValue expectedValueInterval:@(1000) onDevice:device];

    XCTestExpectation * stillQueued = [[XCTestExpectation alloc] initWithDescription:@"Write still queued"];
    stillQueued.inverted = YES;
    [self waitForExpectations:@[ stillQueued ] timeout:2];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(expectedValue));
    XCTAssertEqual(rollbackTimes.count, 0);

    // Let the hold end before the test does.
    [self _waitForHoldRelease:releaseTimes];
}

- (void)test057_WriteExpectedValueIntervalStartsAtSend
{
    // The expected value interval of a queued write runs from the time the write is sent.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 0;
    const NSTimeInterval interval = 1;
    // Waited on with XCTWaiter, so that a missing rollback fails on the assertion below.
    XCTestExpectation * rolledBack = [[XCTestExpectation alloc] initWithDescription:@"Expected value rolled back"];
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:rolledBack];

    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1.5 * interval);
    [self _writeUnitTestingInt8u:expectedValue expectedValueInterval:@(interval * 1000) onDevice:device];

    XCTAssertEqual([XCTWaiter waitForExpectations:@[ rolledBack ] timeout:(3 * kTimeoutInSeconds)], XCTWaiterResultCompleted);

    NSDate * releaseTime = [self _waitForHoldRelease:releaseTimes];
    XCTAssertNotNil(releaseTime);
    XCTAssertGreaterThanOrEqual([rollbackTimes.firstObject timeIntervalSinceDate:releaseTime], 0.9 * interval);
}

- (void)test058_WriteDroppedByInvalidateLeavesNoExpectedValue
{
    // A write still queued when the device is invalidated is never sent, and its expected value goes away with it.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 0;

    HoldDeviceWorkQueue(device, 2);
    [self _writeUnitTestingInt8u:expectedValue expectedValueInterval:@(60000) onDevice:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(expectedValue));

    [sController removeDevice:device];

    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test059_InvokeTimedOutBeforeSendLeavesNoExpectedValueMatchingCache
{
    // A timed invoke that times out in the queue, whose expected value equals the cached value, does not leave that
    // expected value behind: a later report that changes the cached value is what a read returns.  The interval is
    // shorter than the wait in the queue, so that with no pending state the expected value would expire anyway.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];

    HoldDeviceWorkQueue(device, 1.5);
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke timed out in the queue"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                      expectedValue:kExpectedValueTestCachedValue
              expectedValueInterval:@(500)
                 timedInvokeTimeout:@(500)
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertTrue([MTRErrorTestUtils error:error isInteractionModelError:MTRInteractionErrorCodeTimeout]);
                             [invokeDone fulfill];
                         }];
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
    [self _waitForDeviceQueue:device];

    const unsigned reportedValue = kExpectedValueTestCachedValue + 2;
    XCTestExpectation * reported = [[XCTestExpectation alloc] initWithDescription:@"New value reported"];
    delegate.onReportEnd = ^{
        [reported fulfill];
    };
    MTRAttributePath * path = [self _expectedValueTestPath];
    [device unitTestInjectAttributeReport:@[ TestAttributeResponseValue(path.endpoint, path.cluster, path.attribute, reportedValue) ]
                         fromSubscription:YES];
    [self waitForExpectations:@[ reported ] timeout:kTimeoutInSeconds];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(reportedValue));
}

- (void)test060_MergedWriteExpectedValueIntervalStartsAtSend
{
    // Two writes to the same attribute queued together are sent as one, the later value replacing the earlier.  The
    // later write's expected value interval also runs from the time it is sent.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned firstValue = 1;
    const unsigned expectedValue = 0; // Sent last, so the accessory keeps 0.
    const NSTimeInterval interval = 1;
    // Waited on with XCTWaiter, so that a missing rollback fails on the assertion below.
    XCTestExpectation * rolledBack = [[XCTestExpectation alloc] initWithDescription:@"Expected value rolled back"];
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:rolledBack];

    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1.5 * interval);
    [self _writeUnitTestingInt8u:firstValue expectedValueInterval:@(interval * 1000) onDevice:device];
    [self _writeUnitTestingInt8u:expectedValue expectedValueInterval:@(interval * 1000) onDevice:device];

    XCTAssertEqual([XCTWaiter waitForExpectations:@[ rolledBack ] timeout:(3 * kTimeoutInSeconds)], XCTWaiterResultCompleted);

    NSDate * releaseTime = [self _waitForHoldRelease:releaseTimes];
    XCTAssertNotNil(releaseTime);
    XCTAssertGreaterThanOrEqual([rollbackTimes.firstObject timeIntervalSinceDate:releaseTime], 0.9 * interval);
}

// Holds the Matter queue until the returned block is called.  Getting a session for a node completes on the Matter
// queue, so a request that starts while the hold is in place waits for its session until then.  The hold also ends
// when the test does.
- (dispatch_block_t)_holdMatterQueue
{
    dispatch_semaphore_t matterQueueBlocker = dispatch_semaphore_create(0);
    // The release can run on another queue while teardown runs, so it must signal exactly once from either.
    __block atomic_bool released = false;
    dispatch_block_t release = ^{
        if (!atomic_exchange(&released, true)) {
            dispatch_semaphore_signal(matterQueueBlocker);
        }
    };
    [self addTeardownBlock:release];
    [sController asyncDispatchToMatterQueue:^{
        dispatch_semaphore_wait(matterQueueBlocker, DISPATCH_TIME_FOREVER);
    } errorHandler:nil];
    return release;
}

- (void)test061_InvokeExpectedValueSurvivesSlowSessionSetup
{
    // A command whose session takes longer than its expected value interval to set up keeps its expected value until
    // it is sent, and the interval runs from then.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 9;
    const NSTimeInterval interval = 1;
    XCTestExpectation * rolledBack = [[XCTestExpectation alloc] initWithDescription:@"Expected value rolled back"];
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:rolledBack];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                      expectedValue:expectedValue
              expectedValueInterval:@(interval * 1000)
                 timedInvokeTimeout:nil
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertNil(error);
                             [invokeDone fulfill];
                         }];
    // The work item has started and is waiting for its session.
    [self _waitForDeviceQueue:device];

    // Twice the interval, with the session still not ready.
    XCTestExpectation * sessionPending = [[XCTestExpectation alloc] initWithDescription:@"Session still not ready"];
    sessionPending.inverted = YES;
    [self waitForExpectations:@[ sessionPending ] timeout:(2 * interval)];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(expectedValue));
    XCTAssertEqual(rollbackTimes.count, 0);

    NSDate * releaseTime = [NSDate now];
    releaseSession();
    XCTAssertEqual([XCTWaiter waitForExpectations:@[ rolledBack ] timeout:(3 * kTimeoutInSeconds)], XCTWaiterResultCompleted);
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
    // Allow a little timer slack below the full interval.
    XCTAssertGreaterThanOrEqual([rollbackTimes.firstObject timeIntervalSinceDate:releaseTime], 0.9 * interval);
}

- (void)test062_WriteExpectedValueSurvivesSlowSessionSetup
{
    // A write whose session takes longer than its expected value interval to set up keeps its expected value until it
    // is sent, and the interval runs from then.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    const unsigned expectedValue = 0;
    const NSTimeInterval interval = 1;
    XCTestExpectation * rolledBack = [[XCTestExpectation alloc] initWithDescription:@"Expected value rolled back"];
    NSMutableArray<NSDate *> * rollbackTimes = [self _recordRollbacksOfExpectedValue:expectedValue onDelegate:delegate rolledBack:rolledBack];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _writeUnitTestingInt8u:expectedValue expectedValueInterval:@(interval * 1000) onDevice:device];
    // The work item has started and is waiting for its session.
    [self _waitForDeviceQueue:device];

    XCTestExpectation * sessionPending = [[XCTestExpectation alloc] initWithDescription:@"Session still not ready"];
    sessionPending.inverted = YES;
    [self waitForExpectations:@[ sessionPending ] timeout:(2 * interval)];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(expectedValue));
    XCTAssertEqual(rollbackTimes.count, 0);

    NSDate * releaseTime = [NSDate now];
    releaseSession();
    XCTAssertEqual([XCTWaiter waitForExpectations:@[ rolledBack ] timeout:(3 * kTimeoutInSeconds)], XCTWaiterResultCompleted);
    XCTAssertGreaterThanOrEqual([rollbackTimes.firstObject timeIntervalSinceDate:releaseTime], 0.9 * interval);
}

- (void)test063_FailedRequestRemovesActiveExpectedValueEqualToCache
{
    // A command that fails after it is sent, whose expected value equals the cached value, does not leave that
    // expected value behind until its interval ends: a later report that changes the cached value is what a read
    // returns.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];

    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke failed"];
    [self _invokeUnitTestingCommand:@(MTRCommandIDTypeClusterUnitTestingCommandTestNotHandledID)
                      expectedValue:kExpectedValueTestCachedValue
              expectedValueInterval:@(60000)
                 timedInvokeTimeout:nil
                           onDevice:device
                         completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                             XCTAssertNotNil(error);
                             [invokeDone fulfill];
                         }];
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
    // The removal runs on the device queue right after the completion is dispatched.
    [self _waitForDeviceQueue:device];

    const unsigned reportedValue = kExpectedValueTestCachedValue + 2;
    XCTestExpectation * reported = [[XCTestExpectation alloc] initWithDescription:@"New value reported"];
    delegate.onReportEnd = ^{
        [reported fulfill];
    };
    MTRAttributePath * path = [self _expectedValueTestPath];
    [device unitTestInjectAttributeReport:@[ TestAttributeResponseValue(path.endpoint, path.cluster, path.attribute, reportedValue) ]
                         fromSubscription:YES];
    [self waitForExpectations:@[ reported ] timeout:kTimeoutInSeconds];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(reportedValue));
}

- (void)test064_MergedWriteFailureRemovesExpectedValueWhenFirstSkipped
{
    // A write that sets an expected value and is merged into an earlier queued write that did not set one loses its
    // expected value when the merged write fails.  The accessory rejects both writes: the attribute only accepts
    // values in [20, 100].
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [MTRAttributePath attributePathWithEndpointID:@(1)
                                                                  clusterID:@(MTRClusterIDTypeUnitTestingID)
                                                                attributeID:@(MTRAttributeIDTypeClusterUnitTestingAttributeRangeRestrictedInt8uID)];
    const unsigned cachedValue = 70;
    const unsigned firstValue = 0;
    const unsigned expectedValue = 5;

    XCTestExpectation * cached = [[XCTestExpectation alloc] initWithDescription:@"Cached value injected"];
    delegate.onReportEnd = ^{
        [cached fulfill];
    };
    [device unitTestInjectAttributeReport:@[ TestAttributeResponseValue(path.endpoint, path.cluster, path.attribute, cachedValue) ]
                         fromSubscription:YES];
    [self waitForExpectations:@[ cached ] timeout:kTimeoutInSeconds];
    delegate.onReportEnd = nil;

    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1);
    delegate.skipExpectedValuesForWrite = YES;
    [device writeAttributeWithEndpointID:path.endpoint
                               clusterID:path.cluster
                             attributeID:path.attribute
                                   value:[self _expectedValueTestDataValue:firstValue]
                   expectedValueInterval:@(60000)
                       timedWriteTimeout:nil];
    delegate.skipExpectedValuesForWrite = NO;
    [device writeAttributeWithEndpointID:path.endpoint
                               clusterID:path.cluster
                             attributeID:path.attribute
                                   value:[self _expectedValueTestDataValue:expectedValue]
                   expectedValueInterval:@(60000)
                       timedWriteTimeout:nil];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(expectedValue));

    // The work queue runs one item at a time, so this one runs once the write has completed, failure handling
    // included.
    XCTestExpectation * writeDone = [[XCTestExpectation alloc] initWithDescription:@"Write completed"];
    MTRAsyncWorkItem * afterWrite = [[MTRAsyncWorkItem alloc] initWithQueue:dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0)];
    [afterWrite setReadyHandler:^(id context, NSInteger retryCount, MTRAsyncWorkCompletionBlock workCompletion) {
        [writeDone fulfill];
        workCompletion(MTRAsyncWorkComplete);
    }];
    [device.asyncWorkQueue enqueueWorkItem:afterWrite description:@"After the write"];
    [self waitForExpectations:@[ writeDone ] timeout:(3 * kTimeoutInSeconds)];
    XCTAssertNotNil([self _waitForHoldRelease:releaseTimes]);

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(cachedValue));
}

#pragma mark - User commands ahead of queued reads

// A read of an attribute the device has not cached, so that a read-through is queued (no subscription is set up).
- (MTRAttributePath *)_userInvokeReadPath
{
    return [MTRAttributePath attributePathWithEndpointID:@(1)
                                               clusterID:@(MTRClusterIDTypeUnitTestingID)
                                             attributeID:@(MTRAttributeIDTypeClusterUnitTestingAttributeInt16uID)];
}

// Records "read" in `events` when the read-through for _userInvokeReadPath reports.
- (void)_recordReadOfUserInvokeReadPathOnDelegate:(MTRDeviceTestDelegate *)delegate events:(NSMutableArray<NSString *> *)events
{
    MTRAttributePath * path = [self _userInvokeReadPath];
    delegate.forceAttributeReportsIfMatchingCache = YES;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        for (NSDictionary<NSString *, id> * value in data) {
            // An error report for the path carries no value, so it is not a read.
            if ([value[MTRAttributePathKey] isEqual:path] && value[MTRDataKey] != nil && value[MTRErrorKey] == nil) {
                @synchronized(events) {
                    [events addObject:@"read"];
                }
            }
        }
    };
}

- (void)_queueReadThroughOfUserInvokeReadPathOnDevice:(MTRDevice *)device
{
    MTRAttributePath * path = [self _userInvokeReadPath];
    [device readAttributeWithEndpointID:path.endpoint clusterID:path.cluster attributeID:path.attribute params:nil];
}

- (void)_waitForEvents:(NSMutableArray<NSString *> *)events count:(NSUInteger)count timeout:(NSTimeInterval)timeout
{
    XCTNSPredicateExpectation * done = [[XCTNSPredicateExpectation alloc] initWithPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary * _Nullable bindings) {
        @synchronized(events) {
            return events.count >= count;
        }
    }]
                                                                                     object:nil];
    // The callers check `events` afterwards, so a timeout shows up there as a missing or out-of-order event.
    (void) [XCTWaiter waitForExpectations:@[ done ] timeout:timeout];
}

- (void)_userInvokeUnitTestingTestOnDevice:(MTRDevice *)device
                             expectedValue:(NSNumber * _Nullable)expectedValue
                                     token:(MTRUserInvokeToken * _Nullable)token
                                completion:(MTRDeviceResponseHandler)completion
{
    NSArray * expectedValues = nil;
    if (expectedValue) {
        expectedValues = @[ @{ MTRAttributePathKey : [self _expectedValueTestPath], MTRDataKey : [self _expectedValueTestDataValue:expectedValue.unsignedIntValue] } ];
    }
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeUnitTestingID)
                              commandID:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                          commandFields:@{ MTRTypeKey : MTRStructureValueType, MTRValueKey : @[] }
                         expectedValues:expectedValues
                  expectedValueInterval:expectedValues ? @(60000) : nil
                     timedInvokeTimeout:nil
                        userInvokeToken:token
                                  queue:dispatch_get_main_queue()
                             completion:completion];
}

- (void)test065_UserInvokeSentBeforeQueuedRead
{
    // A user command queued behind a read that has sent nothing is sent first.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSString *> * events = [NSMutableArray array];
    [self _recordReadOfUserInvokeReadPathOnDelegate:delegate events:events];

    HoldDeviceWorkQueue(device, 1);
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:nil] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        @synchronized(events) {
            [events addObject:@"invoke"];
        }
    }];
    [self _waitForEvents:events count:2 timeout:(3 * kTimeoutInSeconds)];
    @synchronized(events) {
        XCTAssertEqualObjects(events, (@[ @"invoke", @"read" ]));
    }
}

- (void)test066_CancelledQueuedInvokeNeverSends
{
    // A user command cancelled while still queued completes once, with a cancelled error, is never sent, and leaves
    // no expected value behind.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];

    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1);
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:@(9) token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        [errors addObject:error ?: (NSError *) NSNull.null];
    }];
    XCTAssertTrue([token cancel]);
    [self _waitForHoldRelease:releaseTimes];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];

    XCTAssertEqual(errors.count, 1);
    XCTAssertEqual(errors.firstObject.code, MTRErrorCodeCancelled);
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test067_CancelAfterSendStillCompletes
{
    // A user command already sent is not cancelled: it completes as usual.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeUnitTestingID)
                              commandID:@(MTRCommandIDTypeClusterUnitTestingCommandTestBatchHelperRequestID)
                          commandFields:@{
                              MTRTypeKey : MTRStructureValueType,
                              MTRValueKey : @[
                                  @{ MTRContextTagKey : @(0), MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(1000) } },
                                  @{ MTRContextTagKey : @(1), MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(1) } },
                                  @{ MTRContextTagKey : @(2), MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @('a') } },
                              ]
                          }
                         expectedValues:nil
                  expectedValueInterval:nil
                     timedInvokeTimeout:nil
                        userInvokeToken:token
                                  queue:dispatch_get_main_queue()
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 XCTAssertNil(error);
                                 [invokeDone fulfill];
                             }];
    // Wait for the send itself, not a fixed time: the count goes up once the invoke request has gone out.  The
    // accessory sleeps 1 s before answering, so the command is in flight here.
    XCTNSPredicateExpectation * sent = [[XCTNSPredicateExpectation alloc] initWithPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary * _Nullable bindings) {
        return [MTRBaseDevice unitTestSingleInvokeSendCount] > 0;
    }]
                                                                                     object:nil];
    [self waitForExpectations:@[ sent ] timeout:(3 * kTimeoutInSeconds)];
    XCTAssertFalse([token cancel]);
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
}

- (void)test068_CancelWhileWaitingForSessionCompletesOnce
{
    // A user command cancelled while it waits for its session is never sent, and its caller hears about it exactly
    // once: the session arriving later does not complete it a second time.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        [errors addObject:error ?: (NSError *) NSNull.null];
    }];
    // The work item has started and is waiting for its session.
    [self _waitForDeviceQueue:device];
    XCTAssertTrue([token cancel]);
    releaseSession();
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:2];

    XCTAssertEqual(errors.count, 1);
    XCTAssertEqual(errors.firstObject.code, MTRErrorCodeCancelled);
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
}

- (void)test068b_CancelWinningOverSessionFailureCompletesCancelled
{
    // A user command whose session fails can still be cancelled until the queue has taken that failure as its
    // outcome.  Here the cancel lands between the session failure and its result on the device queue: the cancel
    // wins, so the caller hears, exactly once, that the command was cancelled.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];

    // A suspended controller fails every session request at once, without sending anything.
    [self addTeardownBlock:^{
        [sController resume];
    }];
    [sController suspend];

    XCTestExpectation * completed = [[XCTestExpectation alloc] initWithDescription:@"Caller completed"];
    __block BOOL cancelled = NO;
    [device unitTestSyncRunOnDeviceQueue:^{
        // The ready handler runs after this block, on the device queue; the session fails inside it and its result
        // is queued behind it.  The cancel below is queued between the ready handler and that result.
        [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
            [errors addObject:error ?: (NSError *) NSNull.null];
            [completed fulfill];
        }];
        dispatch_async(device.queue, ^{
            cancelled = [token cancel];
        });
    }];
    [self waitForExpectations:@[ completed ] timeout:kTimeoutInSeconds];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];

    XCTAssertTrue(cancelled, @"the command had sent nothing, so the cancel must succeed");
    XCTAssertEqual(errors.count, 1);
    XCTAssertEqualObjects(errors.firstObject.domain, MTRErrorDomain);
    XCTAssertEqual(errors.firstObject.code, MTRErrorCodeCancelled, @"the caller got %@ although its cancel succeeded", errors.firstObject);
}

- (void)test068c_CancelledTokenWithUnusableTimeoutReportsCancelled
{
    // A token cancelled before use reports the cancellation, as over XPC, even when its timeout would be refused.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:@(NAN)];
    XCTAssertTrue([token cancel]);

    __block NSError * failure;
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        failure = error;
        [invokeDone fulfill];
    }];
    [self waitForExpectations:@[ invokeDone ] timeout:kTimeoutInSeconds];
    XCTAssertEqualObjects(failure.domain, MTRErrorDomain);
    XCTAssertEqual(failure.code, MTRErrorCodeCancelled, @"the caller got %@ for a cancelled token", failure);
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
}

- (void)test068d_SessionFailureAfterDeadlineReportsTimeout
{
    // A user command whose session fails, with that failure reaching the device queue only after the command's
    // deadline, has still sent nothing: like at the send point, the caller hears that it timed out.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:500];
    [self addTeardownBlock:^{
        [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:0];
    }];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    const NSTimeInterval timeoutSeconds = 1;
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:@(timeoutSeconds * 1000)];

    // A suspended controller fails every session request at once, without sending anything.
    [self addTeardownBlock:^{
        [sController resume];
    }];
    [sController suspend];

    XCTestExpectation * completed = [[XCTestExpectation alloc] initWithDescription:@"Caller completed"];
    [device unitTestSyncRunOnDeviceQueue:^{
        // The ready handler runs after this block, and the session failure's result is queued behind it.  The block
        // below runs between the two and keeps the device queue busy past the deadline, so the failure arrives late
        // and ahead of the timer, which is queued only at the deadline.
        [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
            @synchronized(errors) {
                [errors addObject:error ?: (NSError *) NSNull.null];
            }
            [completed fulfill];
        }];
        dispatch_async(device.queue, ^{
            [NSThread sleepForTimeInterval:(timeoutSeconds + 0.5)];
        });
    }];
    [self waitForExpectations:@[ completed ] timeout:kTimeoutInSeconds];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];

    @synchronized(errors) {
        XCTAssertEqual(errors.count, 1u);
        NSError * error = errors.firstObject;
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeTimeout, @"the caller got %@ for a command still unsent at its deadline", error);
    }
}

- (void)test069_QueuedInvokeFailsAtCallerTimeout
{
    // A user command still queued when its caller's timeout elapses fails then with a timeout error, and is never
    // sent.  The minimum is lowered so the test need not wait for one whole session attempt.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:500];
    [self addTeardownBlock:^{
        [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:0];
    }];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 3);
    __block NSDate * failedAt;
    __block NSError * failure;
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:@(1000)] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        failedAt = [NSDate now];
        failure = error;
        [invokeDone fulfill];
    }];
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
    NSDate * releaseTime = [self _waitForHoldRelease:releaseTimes];
    XCTAssertEqual(failure.code, MTRErrorCodeTimeout);
    XCTAssertLessThan([failedAt timeIntervalSinceDate:releaseTime], 0, @"failed while still queued");
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
}

- (void)test069b_InvokeReachingSendPointAfterItsDeadlineTimesOut
{
    // A user command whose session arrives after its caller's timeout has elapsed, but before the timeout's timer
    // has run on the busy device queue, is not sent: the send point checks the deadline, and the caller hears once
    // that it timed out.  The timer then runs and does not turn that into a cancel.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:500];
    [self addTeardownBlock:^{
        [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:0];
    }];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    const NSTimeInterval timeoutSeconds = 1;

    // The command's session request waits on the Matter queue.
    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:@(timeoutSeconds * 1000)] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        @synchronized(errors) {
            [errors addObject:error ?: (NSError *) NSNull.null];
        }
    }];
    // The work item has run its ready handler, so its session request is queued behind the hold.
    [self _waitForDeviceQueue:device];

    // Keep the device queue busy past the deadline, so the timer cannot run before the session arrives.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    __block BOOL deviceQueueReleased = NO;
    [self addTeardownBlock:^{
        if (!deviceQueueReleased) {
            dispatch_semaphore_signal(deviceQueueBlocker);
        }
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });
    XCTestExpectation * pastDeadline = [[XCTestExpectation alloc] initWithDescription:@"Deadline passed"];
    pastDeadline.inverted = YES;
    [self waitForExpectations:@[ pastDeadline ] timeout:(timeoutSeconds + 0.5)];

    // The session arrives and the command reaches its send point; only then does the timer get to run.
    releaseSession();
    [sController syncRunOnWorkQueue:^{
    } error:nil];
    XCTestExpectation * sendPointReached = [[XCTestExpectation alloc] initWithDescription:@"Send point reached"];
    sendPointReached.inverted = YES;
    [self waitForExpectations:@[ sendPointReached ] timeout:1];
    deviceQueueReleased = YES;
    dispatch_semaphore_signal(deviceQueueBlocker);

    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Caller completed, nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:2];
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0, @"the command was sent after its deadline");
    @synchronized(errors) {
        XCTAssertEqual(errors.count, 1u);
        id result = errors.firstObject;
        XCTAssertTrue([result isKindOfClass:[NSError class]], @"the caller got %@, not a timeout", result);
        if ([result isKindOfClass:[NSError class]]) {
            NSError * error = result;
            XCTAssertEqualObjects(error.domain, MTRErrorDomain);
            XCTAssertEqual(error.code, MTRErrorCodeTimeout, @"the caller got %@", error);
        }
    }
}

- (void)test069c_TimerTimeoutHeldWhenSessionArrivesStillNeverSends
{
    // The queue timeout's timer has decided to cancel a user command but not done it yet when the command's session
    // arrives past its deadline.  The command is not sent either way: the caller hears once that it timed out.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:500];
    [self addTeardownBlock:^{
        [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:0];
    }];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    const NSTimeInterval timeoutSeconds = 1;

    // Only the first timeout cancel attempt, the timer's, is held.
    dispatch_semaphore_t timerHeld = dispatch_semaphore_create(0);
    dispatch_semaphore_t releaseTimer = dispatch_semaphore_create(0);
    __block BOOL timerReleased = NO;
    __block NSUInteger attempts = 0;
    [self addTeardownBlock:^{
        if (!timerReleased) {
            dispatch_semaphore_signal(releaseTimer);
        }
    }];
    delegate.onInvokeWillCancelForQueueTimeout = ^{
        NSUInteger attempt;
        @synchronized(errors) {
            attempt = ++attempts;
        }
        if (attempt == 1) {
            dispatch_semaphore_signal(timerHeld);
            dispatch_semaphore_wait(releaseTimer, DISPATCH_TIME_FOREVER);
        }
    };

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:@(timeoutSeconds * 1000)] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        @synchronized(errors) {
            [errors addObject:error ?: (NSError *) NSNull.null];
        }
    }];
    // The timer reaches its cancel and is held there.
    XCTAssertEqual(dispatch_semaphore_wait(timerHeld, dispatch_time(DISPATCH_TIME_NOW, (int64_t) ((timeoutSeconds + kTimeoutInSeconds) * NSEC_PER_SEC))), 0);
    // The session arrives and the command reaches its send point.
    releaseSession();
    [sController syncRunOnWorkQueue:^{
    } error:nil];
    timerReleased = YES;
    dispatch_semaphore_signal(releaseTimer);

    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Caller completed, nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:2];
    delegate.onInvokeWillCancelForQueueTimeout = nil;
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0, @"the command was sent after its deadline");
    @synchronized(errors) {
        XCTAssertEqual(errors.count, 1u);
        id result = errors.firstObject;
        XCTAssertTrue([result isKindOfClass:[NSError class]], @"the caller got %@, not a timeout", result);
        if ([result isKindOfClass:[NSError class]]) {
            XCTAssertEqual(((NSError *) result).code, MTRErrorCodeTimeout, @"the caller got %@", result);
        }
    }
}

- (void)test069d_TokenCancelWinningOverSendPointTimeoutReportsCancelled
{
    // A user command reaches its send point past its deadline and is about to cancel itself as timed out when its
    // caller cancels it first.  The caller's cancel won, so the caller hears that it was cancelled, not timed out.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:500];
    [self addTeardownBlock:^{
        [MTRDevice unitTestSetUserInvokeMinimumTimeoutOverrideMs:0];
    }];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    const NSTimeInterval timeoutSeconds = 1;
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:@(timeoutSeconds * 1000)];

    dispatch_semaphore_t sendPointHeld = dispatch_semaphore_create(0);
    dispatch_semaphore_t releaseSendPoint = dispatch_semaphore_create(0);
    __block BOOL sendPointReleased = NO;
    [self addTeardownBlock:^{
        if (!sendPointReleased) {
            dispatch_semaphore_signal(releaseSendPoint);
        }
    }];
    // Only the first timeout cancel attempt, the send point's, is held.  The timer reaches its own attempt later,
    // once the device queue is released, and must not be held: the cancel handler waits behind it on that queue.
    __block NSUInteger attempts = 0;
    delegate.onInvokeWillCancelForQueueTimeout = ^{
        NSUInteger attempt;
        @synchronized(errors) {
            attempt = ++attempts;
        }
        if (attempt == 1) {
            dispatch_semaphore_signal(sendPointHeld);
            dispatch_semaphore_wait(releaseSendPoint, DISPATCH_TIME_FOREVER);
        }
    };

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        @synchronized(errors) {
            [errors addObject:error ?: (NSError *) NSNull.null];
        }
    }];
    [self _waitForDeviceQueue:device];

    // Keep the device queue busy past the deadline, so the timer cannot run and the send point is the one that
    // finds the deadline passed.
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    __block BOOL deviceQueueReleased = NO;
    [self addTeardownBlock:^{
        if (!deviceQueueReleased) {
            dispatch_semaphore_signal(deviceQueueBlocker);
        }
    }];
    dispatch_async(device.queue, ^{
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
    });
    XCTestExpectation * pastDeadline = [[XCTestExpectation alloc] initWithDescription:@"Deadline passed"];
    pastDeadline.inverted = YES;
    [self waitForExpectations:@[ pastDeadline ] timeout:(timeoutSeconds + 0.5)];

    // The session arrives on the Matter queue; the send point is held just before its timeout cancel.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        releaseSession();
    });
    XCTAssertEqual(dispatch_semaphore_wait(sendPointHeld, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (kTimeoutInSeconds * NSEC_PER_SEC))), 0);
    XCTAssertTrue([token cancel], @"the command had sent nothing, so its caller's cancel must succeed");
    sendPointReleased = YES;
    dispatch_semaphore_signal(releaseSendPoint);
    deviceQueueReleased = YES;
    dispatch_semaphore_signal(deviceQueueBlocker);

    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Caller completed, nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:2];
    delegate.onInvokeWillCancelForQueueTimeout = nil;
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
    @synchronized(errors) {
        XCTAssertEqual(errors.count, 1u);
        id result = errors.firstObject;
        XCTAssertTrue([result isKindOfClass:[NSError class]], @"the caller got %@", result);
        if ([result isKindOfClass:[NSError class]]) {
            XCTAssertEqual(((NSError *) result).code, MTRErrorCodeCancelled, @"the caller's cancel won but it got %@", result);
        }
    }
}

- (void)test070_TimeoutBelowOneSessionAttemptRefused
{
    // A caller timeout shorter than one session attempt is refused up front instead of being queued to fail.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    XCTAssertGreaterThan([MTRDevice unitTestUserInvokeMinimumTimeoutMs], 1000);
    NSUInteger itemsBefore = device.asyncWorkQueue.itemCount;
    __block NSError * failure;
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:@(1000)] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        failure = error;
        [invokeDone fulfill];
    }];
    XCTAssertEqual(device.asyncWorkQueue.itemCount, itemsBefore);
    [self waitForExpectations:@[ invokeDone ] timeout:kTimeoutInSeconds];
    XCTAssertEqual(failure.code, MTRErrorCodeInvalidArgument);
}

- (void)test070b_UnusableTimeoutRefused
{
    // A caller timeout that is not a finite number of milliseconds that fits a dispatch time is refused up front,
    // like one that is too short, instead of being queued with a deadline it cannot have.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    for (NSNumber * timeoutMs in @[ @(NAN), @(INFINITY), @(1e13) ]) {
        NSUInteger itemsBefore = device.asyncWorkQueue.itemCount;
        __block NSError * failure;
        XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:[NSString stringWithFormat:@"Invoke with timeout %@ done", timeoutMs]];
        [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:timeoutMs] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
            failure = error;
            [invokeDone fulfill];
        }];
        XCTAssertEqual(device.asyncWorkQueue.itemCount, itemsBefore, @"a command with timeout %@ was queued", timeoutMs);
        [self waitForExpectations:@[ invokeDone ] timeout:kTimeoutInSeconds];
        XCTAssertEqual(failure.code, MTRErrorCodeInvalidArgument, @"timeout %@ gave %@", timeoutMs, failure);
    }
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
}

- (void)test071_CopiedParamsShareToken
{
    // A command made with a copy of its params object is cancelled through the original's token: copies share it.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRUnitTestingClusterTestParams * params = [[MTRUnitTestingClusterTestParams alloc] init];
    params.userInvokeToken = [[MTRUserInvokeToken alloc] initWithTimeout:nil];
    MTRUnitTestingClusterTestParams * copied = [params copy];
    XCTAssertIdentical(copied.userInvokeToken, params.userInvokeToken);

    __auto_type * cluster = [[MTRClusterUnitTesting alloc] initWithDevice:device endpointID:@(1) queue:dispatch_get_main_queue()];
    NSMutableArray<NSError *> * errors = [NSMutableArray array];
    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1);
    [cluster testWithParams:copied expectedValues:nil expectedValueInterval:nil completion:^(NSError * _Nullable error) {
        [errors addObject:error ?: (NSError *) NSNull.null];
    }];
    XCTAssertTrue([params.userInvokeToken cancel]);
    [self _waitForHoldRelease:releaseTimes];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];
    XCTAssertEqual(errors.count, 1);
    XCTAssertEqual(errors.firstObject.code, MTRErrorCodeCancelled);
}

- (void)test072_InvokeWithoutTokenStaysInOrder
{
    // A command with no token is queued in order, as before: behind the read queued ahead of it.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSString *> * events = [NSMutableArray array];
    [self _recordReadOfUserInvokeReadPathOnDelegate:delegate events:events];

    HoldDeviceWorkQueue(device, 1);
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:nil completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        @synchronized(events) {
            [events addObject:@"invoke"];
        }
    }];
    [self _waitForEvents:events count:2 timeout:(3 * kTimeoutInSeconds)];
    @synchronized(events) {
        XCTAssertEqualObjects(events, (@[ @"read", @"invoke" ]));
    }
}

- (void)test073_ReadSendsWhenUserInvokeAheadOfItIsCancelled
{
    // A read's send is never cancelled: a cancelled user command ahead of it does not stop the read.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSString *> * events = [NSMutableArray array];
    [self _recordReadOfUserInvokeReadPathOnDelegate:delegate events:events];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];

    HoldDeviceWorkQueue(device, 1);
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        @synchronized(events) {
            [events addObject:@"invoke"];
        }
    }];
    [token cancel];
    [self _waitForEvents:events count:2 timeout:(3 * kTimeoutInSeconds)];
    @synchronized(events) {
        XCTAssertTrue([events containsObject:@"read"]);
    }
}

- (void)test074_ReadNotHeldByUserInvokeSendingAlongsideIt
{
    // A read and a user command that both get their session in the same Matter queue turn both send: the read does
    // not wait for the command's response.  The accessory takes 2 s to answer the command.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSString *> * events = [NSMutableArray array];
    [self _recordReadOfUserInvokeReadPathOnDelegate:delegate events:events];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _waitForDeviceQueue:device];
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeUnitTestingID)
                              commandID:@(MTRCommandIDTypeClusterUnitTestingCommandTestBatchHelperRequestID)
                          commandFields:@{
                              MTRTypeKey : MTRStructureValueType,
                              MTRValueKey : @[
                                  @{ MTRContextTagKey : @(0), MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(2000) } },
                                  @{ MTRContextTagKey : @(1), MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(1) } },
                                  @{ MTRContextTagKey : @(2), MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @('a') } },
                              ]
                          }
                         expectedValues:nil
                  expectedValueInterval:nil
                     timedInvokeTimeout:nil
                        userInvokeToken:[[MTRUserInvokeToken alloc] initWithTimeout:nil]
                                  queue:dispatch_get_main_queue()
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 @synchronized(events) {
                                     [events addObject:error ? [NSString stringWithFormat:@"invoke failed: %@", error] : @"invoke"];
                                 }
                             }];
    [self _waitForDeviceQueue:device];
    NSDate * releaseTime = [NSDate now];
    releaseSession();
    [self _waitForEvents:events count:1 timeout:(3 * kTimeoutInSeconds)];
    NSDate * firstEventTime = [NSDate now];
    @synchronized(events) {
        XCTAssertEqualObjects(events.firstObject, @"read");
    }
    XCTAssertLessThan([firstEventTime timeIntervalSinceDate:releaseTime], 1.5, @"the read did not wait for the command's 2 s response");
    [self _waitForEvents:events count:2 timeout:(3 * kTimeoutInSeconds)];
    @synchronized(events) {
        XCTAssertEqualObjects(events, (@[ @"read", @"invoke" ]), @"the command did not complete successfully after the read");
    }
}

- (void)test075_ReadThroughThatSentFinishesBeforeLaterUserInvoke
{
    // A read-through that has sent its request is running, not queued: a user command queued while it is in flight
    // waits for it.  This exercises the read-through's request-will-be-sent callback, which marks the read as sent.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSString *> * events = [NSMutableArray array];
    [self _recordReadOfUserInvokeReadPathOnDelegate:delegate events:events];

    // Hold the Matter queue so the read-through gets its session and sends in one turn when released, and the
    // user command is queued behind a read that has by then sent.
    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _waitForDeviceQueue:device];
    releaseSession();
    // Let the read's send happen before the user command is queued.
    XCTestExpectation * turned = [[XCTestExpectation alloc] initWithDescription:@"Matter queue turned"];
    [sController asyncDispatchToMatterQueue:^{
        [turned fulfill];
    } errorHandler:nil];
    [self waitForExpectations:@[ turned ] timeout:kTimeoutInSeconds];

    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:nil token:[[MTRUserInvokeToken alloc] initWithTimeout:nil] completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        XCTAssertNil(error);
        @synchronized(events) {
            [events addObject:@"invoke"];
        }
    }];
    [self _waitForEvents:events count:2 timeout:(3 * kTimeoutInSeconds)];
    @synchronized(events) {
        XCTAssertEqualObjects(events, (@[ @"read", @"invoke" ]));
    }
}

// Blocks the controller's Matter queue until the returned block is called.  `reached` is signalled from inside the
// blocking block, so once it is signalled every block queued on the Matter queue before this one has run.
- (dispatch_block_t)_holdMatterQueueSignalling:(dispatch_semaphore_t)reached
{
    dispatch_semaphore_t matterQueueBlocker = dispatch_semaphore_create(0);
    // The release can run on another queue while teardown runs, so it must signal exactly once from either.
    __block atomic_bool released = false;
    dispatch_block_t release = ^{
        if (!atomic_exchange(&released, true)) {
            dispatch_semaphore_signal(matterQueueBlocker);
        }
    };
    [self addTeardownBlock:release];
    [sController asyncDispatchToMatterQueue:^{
        dispatch_semaphore_signal(reached);
        dispatch_semaphore_wait(matterQueueBlocker, DISPATCH_TIME_FOREVER);
    } errorHandler:nil];
    return release;
}

- (void)test076_UserCommandWaitsForReadThroughThatHasSent
{
    // A read-through that has sent its request is running, not queued: while it is in flight a user command does
    // not start beside it, and starts only once the read completes.
    //
    // The read gets its existing session and sends in one Matter queue block.  Two holds on that serial queue keep
    // the read sent but unanswered: hold1, then the read's session block, then hold2.  Releasing hold1 runs the
    // read's block (session, request-will-be-sent, send) and stops at hold2, ahead of the read's response.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    NSMutableArray<NSString *> * events = [NSMutableArray array];
    [self _recordReadOfUserInvokeReadPathOnDelegate:delegate events:events];
    [MTRBaseDevice unitTestResetReadSendCount];

    dispatch_semaphore_t hold1Reached = dispatch_semaphore_create(0);
    dispatch_block_t releaseHold1 = [self _holdMatterQueueSignalling:hold1Reached];
    XCTAssertEqual(dispatch_semaphore_wait(hold1Reached, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (kTimeoutInSeconds * NSEC_PER_SEC))), 0, @"Matter queue held");
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    // The read work item has run its ready handler, so its session block is queued behind hold1.
    [self _waitForDeviceQueue:device];

    dispatch_semaphore_t hold2Reached = dispatch_semaphore_create(0);
    dispatch_block_t releaseHold2 = [self _holdMatterQueueSignalling:hold2Reached];
    releaseHold1();

    // Precondition: the read has sent and is in flight, not completed.
    XCTAssertEqual(dispatch_semaphore_wait(hold2Reached, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (kTimeoutInSeconds * NSEC_PER_SEC))), 0,
        @"the read's session and send block ran ahead of hold2");
    XCTAssertEqual([MTRBaseDevice unitTestReadSendCount], 1u, @"the read was not sent: without a session, its block can start CASE and return");
    XCTAssertEqual(device.asyncWorkQueue.itemCount, 1u, @"the read is still in the work queue");
    @synchronized(events) {
        XCTAssertEqual(events.count, 0u, @"the read has not completed");
    }

    // A user command on the device's own work queue, recording when it starts.
    __block BOOL userCommandStarted = NO;
    // The work queue removes a completed item before it starts the next one, under its lock, so the item count seen
    // from the user command's ready handler is 1 only if the read completed first.
    __block NSUInteger itemCountWhenUserCommandStarted = 0;
    dispatch_semaphore_t userCommandRan = dispatch_semaphore_create(0);
    // On the device queue, so that _waitForDeviceQueue: below also waits for its ready handler if the queue starts it.
    MTRAsyncWorkItem * userCommand = [[MTRAsyncWorkItem alloc] initWithQueue:device.queue];
    userCommand.jumpsUnsentWork = YES;
    userCommand.readyHandler = ^(id context, NSInteger retryCount, MTRAsyncWorkCompletionBlock completion) {
        NSUInteger itemCount = device.asyncWorkQueue.itemCount;
        @synchronized(events) {
            userCommandStarted = YES;
            itemCountWhenUserCommandStarted = itemCount;
        }
        completion(MTRAsyncWorkComplete);
        dispatch_semaphore_signal(userCommandRan);
    };
    [device.asyncWorkQueue enqueueWorkItem:userCommand description:@"user command behind a read-through that has sent"];
    // If the queue started the user command, it dispatched its ready handler onto the device queue during the
    // enqueue above, so that handler has run by the time this returns.
    [self _waitForDeviceQueue:device];

    BOOL startedWhileReadInFlight;
    @synchronized(events) {
        startedWhileReadInFlight = userCommandStarted;
    }
    XCTAssertFalse(startedWhileReadInFlight, @"a user command does not start beside a read-through that has sent");

    releaseHold2();
    XCTAssertEqual(dispatch_semaphore_wait(userCommandRan, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (3 * kTimeoutInSeconds * NSEC_PER_SEC))), 0,
        @"the user command runs once the read completes");
    @synchronized(events) {
        XCTAssertEqual(itemCountWhenUserCommandStarted, 1u, @"the user command starts only after the read completes");
    }
}

- (void)test077_TokenCancelledBeforeItIsTiedToTheInvokeNeverSends
{
    // A token cancelled after the invoke checked it, but before the token is tied to the invoke's work item, still
    // cancels the invoke: its cancel returned YES, so the invoke completes once with a cancelled error, is never
    // sent or queued, and leaves no expected value behind.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    NSUInteger itemsBefore = device.asyncWorkQueue.itemCount;
    MTRUserInvokeToken * token = [[MTRUserInvokeTokenCancelledAfterCheck alloc] initWithTimeout:nil];
    XCTAssertTrue([token cancel]);

    NSMutableArray<NSString *> * results = [NSMutableArray array];
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:@(9) token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        [results addObject:error ? [NSString stringWithFormat:@"%@ %ld", error.domain, (long) error.code] : @"success"];
        [invokeDone fulfill];
    }];
    XCTAssertEqual(device.asyncWorkQueue.itemCount, itemsBefore);
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];

    XCTAssertEqualObjects(results, (@[ [NSString stringWithFormat:@"%@ %ld", MTRErrorDomain, (long) MTRErrorCodeCancelled] ]));
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test078_InvokeWithoutTokenBehindSessionBlockedReadFailsAtQueueBound
{
    // A command with expected values and no token, queued behind a read that is waiting for its session, does not
    // keep its expected value for the whole wait: once it has waited the default bound (10 s) unsent, it fails with
    // a timeout, its expected value is removed, and it is never sent.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    const NSTimeInterval bound = 10;

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _waitForDeviceQueue:device];
    __block NSError * failure;
    __block NSDate * completedAt;
    NSDate * invokedAt = [NSDate now];
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke completed"];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:@(9) token:nil completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        failure = error;
        completedAt = [NSDate now];
        [invokeDone fulfill];
    }];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(9));

    // The completion is posted to the main queue, so wait for it there, with the read still waiting for its session.
    [self waitForExpectations:@[ invokeDone ] timeout:(bound + 2)];
    [self _waitForDeviceQueue:device];

    XCTAssertGreaterThanOrEqual([completedAt timeIntervalSinceDate:invokedAt], bound - 0.5, @"failed before its bound");
    XCTAssertEqual(failure.code, MTRErrorCodeTimeout);
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));

    releaseSession();
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Read finishes; the command is not sent"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:kTimeoutInSeconds];
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
}

- (void)test078b_InvokeWithEmptyExpectedValuesHasNoQueueBound
{
    // A command with no token and an empty expected-values array sets no expected values, so, like one with none,
    // it gets no queue bound: still waiting behind a read past 10 s, it is sent once the session is ready.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    const NSTimeInterval bound = 10;

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    [self _queueReadThroughOfUserInvokeReadPathOnDevice:device];
    [self _waitForDeviceQueue:device];
    __block NSError * failure;
    __block BOOL completed = NO;
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeUnitTestingID)
                              commandID:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                          commandFields:@{ MTRTypeKey : MTRStructureValueType, MTRValueKey : @[] }
                         expectedValues:@[]
                  expectedValueInterval:@(60000)
                     timedInvokeTimeout:nil
                                  queue:dispatch_get_main_queue()
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 failure = error;
                                 completed = YES;
                             }];

    XCTestExpectation * sessionPending = [[XCTestExpectation alloc] initWithDescription:@"Session still not ready"];
    sessionPending.inverted = YES;
    [self waitForExpectations:@[ sessionPending ] timeout:(bound + 2)];
    [self _waitForDeviceQueue:device];
    XCTAssertFalse(completed, @"completed with %@ while still queued", failure);

    releaseSession();
    XCTNSPredicateExpectation * done = [[XCTNSPredicateExpectation alloc]
        initWithPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary<NSString *, id> * _Nullable bindings) {
            return completed;
        }]
                   object:nil];
    [self waitForExpectations:@[ done ] timeout:(3 * kTimeoutInSeconds)];
    XCTAssertNil(failure);
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 1);
}

- (void)test079_TokenCancelledAfterItIsTiedBeforeEnqueueNeverSends
{
    // A token cancelled after it is tied to the invoke's work item, but before that item is enqueued, cancels the
    // invoke: its cancel returns YES, and the invoke completes once with a cancelled error, is never sent, and
    // leaves no expected value behind.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    [MTRBaseDevice unitTestResetSingleInvokeSendCount];
    MTRUserInvokeTokenCancelledAfterAttach * token = [[MTRUserInvokeTokenCancelledAfterAttach alloc] initWithTimeout:nil];

    NSMutableArray<NSString *> * results = [NSMutableArray array];
    XCTestExpectation * invokeDone = [[XCTestExpectation alloc] initWithDescription:@"Invoke done"];
    [self _userInvokeUnitTestingTestOnDevice:device expectedValue:@(9) token:token completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        [results addObject:error ? [NSString stringWithFormat:@"%@ %ld", error.domain, (long) error.code] : @"success"];
        [invokeDone fulfill];
    }];
    XCTAssertTrue(token.cancelResult, @"the invoke had sent nothing when its token was cancelled");
    [self waitForExpectations:@[ invokeDone ] timeout:(3 * kTimeoutInSeconds)];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];

    XCTAssertEqualObjects(results, (@[ [NSString stringWithFormat:@"%@ %ld", MTRErrorDomain, (long) MTRErrorCodeCancelled] ]));
    XCTAssertEqual([MTRBaseDevice unitTestSingleInvokeSendCount], 0);
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:[self _expectedValueTestPath]][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test080_WriteWaitingForSessionLosesExpectedValueAtQueueBound
{
    // A write with an expected value whose session is not ready does not keep its expected value for the whole wait:
    // once it has waited the default bound (10 s) unsent, its expected value is removed.  The write itself is not
    // dropped: when the session becomes ready it is sent, and the expected value does not come back.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [self _expectedValueTestPath];
    const NSTimeInterval bound = 10;
    const unsigned accessoryValue = 4;
    const unsigned expectedValue = 9;

    // Give the accessory a known value, so that a write that went out would show up there.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:@(kDeviceId1) controller:sController];
    XCTestExpectation * known = [[XCTestExpectation alloc] initWithDescription:@"Accessory has a known value"];
    [baseDevice writeAttributeWithEndpointID:path.endpoint
                                   clusterID:path.cluster
                                 attributeID:path.attribute
                                       value:[self _expectedValueTestDataValue:accessoryValue]
                           timedWriteTimeout:nil
                                       queue:dispatch_get_main_queue()
                                  completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                      XCTAssertNil(error);
                                      [known fulfill];
                                  }];
    [self waitForExpectations:@[ known ] timeout:kTimeoutInSeconds];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    NSDate * writtenAt = [NSDate now];
    [device writeAttributeWithEndpointID:path.endpoint
                               clusterID:path.cluster
                             attributeID:path.attribute
                                   value:[self _expectedValueTestDataValue:expectedValue]
                   expectedValueInterval:@(60000)
                       timedWriteTimeout:nil];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(expectedValue));
    // The write's work item has started and is waiting for its session.
    [self _waitForDeviceQueue:device];

    // The bound plus slack, with the write still waiting for its session.
    XCTestExpectation * sessionPending = [[XCTestExpectation alloc] initWithDescription:@"Session still not ready"];
    sessionPending.inverted = YES;
    [self waitForExpectations:@[ sessionPending ] timeout:(bound + 2)];
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue),
        @"expected value still shown %.1f s after the write", [[NSDate now] timeIntervalSinceDate:writtenAt]);

    releaseSession();
    [self _waitForEmptyWorkQueueOfDevice:device timeout:kTimeoutInSeconds];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue),
        @"the expected value came back when the write was sent");

    XCTestExpectation * readBack = [[XCTestExpectation alloc] initWithDescription:@"Accessory value read back"];
    __block id readValue;
    [baseDevice readAttributesWithEndpointID:path.endpoint
                                   clusterID:path.cluster
                                 attributeID:path.attribute
                                      params:nil
                                       queue:dispatch_get_main_queue()
                                  completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                      XCTAssertNil(error);
                                      readValue = values.firstObject[MTRDataKey][MTRValueKey];
                                      [readBack fulfill];
                                  }];
    [self waitForExpectations:@[ readBack ] timeout:kTimeoutInSeconds];
    XCTAssertEqualObjects(readValue, @(expectedValue), @"the write did not reach the accessory");
}

// Writes three values to the test path so that their work items merge into one, with the middle one's expected
// value the one left in the cache: the first write is held after it sets its expected value and before it is
// queued, while the second and third set theirs and are queued.  The queue order is then second, third, first, and
// the third write's expected value, set last, is the one in the cache.  The device's work queue is held until the
// returned block is called, so the three are merged only then.  Returns the value the cache shows.
- (unsigned)_writeThreeMergedValuesToDevice:(MTRDevice *)device
                                   delegate:(MTRDeviceTestDelegate *)delegate
                         releaseDeviceQueue:(dispatch_block_t __autoreleasing *)releaseDeviceQueueOut
{
    MTRAttributePath * path = [self _expectedValueTestPath];
    const unsigned firstValue = 5;
    const unsigned secondValue = 6;
    const unsigned thirdValue = 7;

    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    __block BOOL deviceQueueReleased = NO;
    [self addTeardownBlock:^{
        if (!deviceQueueReleased) {
            dispatch_semaphore_signal(deviceQueueBlocker);
        }
    }];
    MTRAsyncWorkItem * holdItem = [[MTRAsyncWorkItem alloc] initWithQueue:dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0)];
    [holdItem setReadyHandler:^(id context, NSInteger retryCount, MTRAsyncWorkCompletionBlock workCompletion) {
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
        workCompletion(MTRAsyncWorkComplete);
    }];
    [device.asyncWorkQueue enqueueWorkItem:holdItem description:@"Blocking work item"];

    dispatch_semaphore_t firstInstalled = dispatch_semaphore_create(0);
    dispatch_semaphore_t releaseFirst = dispatch_semaphore_create(0);
    __block NSUInteger installs = 0;
    delegate.onWriteDidInstallExpectedValue = ^(MTRAttributePath * attributePath) {
        NSUInteger install;
        @synchronized(self) {
            install = ++installs;
        }
        if (install == 1) {
            dispatch_semaphore_signal(firstInstalled);
            dispatch_semaphore_wait(releaseFirst, DISPATCH_TIME_FOREVER);
        }
    };
    __auto_type writeValue = ^(unsigned value) {
        [device writeAttributeWithEndpointID:path.endpoint
                                   clusterID:path.cluster
                                 attributeID:path.attribute
                                       value:[self _expectedValueTestDataValue:value]
                       expectedValueInterval:@(60000)
                           timedWriteTimeout:nil];
    };

    dispatch_semaphore_t firstQueued = dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        writeValue(firstValue);
        dispatch_semaphore_signal(firstQueued);
    });
    XCTAssertEqual(dispatch_semaphore_wait(firstInstalled, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC)), 0);
    writeValue(secondValue);
    writeValue(thirdValue);
    dispatch_semaphore_signal(releaseFirst);
    XCTAssertEqual(dispatch_semaphore_wait(firstQueued, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC)), 0);
    delegate.onWriteDidInstallExpectedValue = nil;

    // The hold and the three writes.
    XCTAssertEqual(device.asyncWorkQueue.itemCount, 4u);
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(thirdValue));

    *releaseDeviceQueueOut = [^{
        deviceQueueReleased = YES;
        dispatch_semaphore_signal(deviceQueueBlocker);
    } copy];
    return thirdValue;
}

- (void)test081_MergedWritesLeaveNoExpectedValueAfterTheyAreSent
{
    // When writes to one path merge into one work item, the expected value of a write merged out in the middle does
    // not outlive the merged write: once it has been sent and has completed, the cache no longer shows any of their
    // expected values.  Nothing reports the accessory's value here, so the cached value is what remains.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [self _expectedValueTestPath];

    dispatch_block_t releaseDeviceQueue;
    [self _writeThreeMergedValuesToDevice:device delegate:delegate releaseDeviceQueue:&releaseDeviceQueue];
    releaseDeviceQueue();
    [self _waitForEmptyWorkQueueOfDevice:device timeout:kTimeoutInSeconds * 3];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue),
        @"a merged-out write's expected value is still shown after the merged write was sent");
}

- (void)test082_MergedWritesLeaveNoExpectedValueWhenCancelled
{
    // As test081, but the merged write is cancelled unsent while it waits for its session, well before the queue
    // bound (10 s), as when the device goes away: none of the three writes' expected values remains.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [self _expectedValueTestPath];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    dispatch_block_t releaseDeviceQueue;
    [self _writeThreeMergedValuesToDevice:device delegate:delegate releaseDeviceQueue:&releaseDeviceQueue];
    releaseDeviceQueue();
    // The three writes merge into one work item, which starts and waits for its session.
    XCTNSPredicateExpectation * merged = [[XCTNSPredicateExpectation alloc]
        initWithPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary<NSString *, id> * _Nullable bindings) {
            return device.asyncWorkQueue.itemCount == 1;
        }]
                   object:nil];
    [self waitForExpectations:@[ merged ] timeout:kTimeoutInSeconds];
    [self _waitForDeviceQueue:device];
    // The device going away cancels every work item; the cancel handler runs on the device queue.
    [device.asyncWorkQueue invalidate];
    [self _waitForDeviceQueue:device];

    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue),
        @"a merged-out write's expected value is still shown after the merged write was cancelled");
    releaseSession();
}

// Queues two writes to the test path so the one queued first sets its expected value last: the second sets its
// own and is held, the first sets its own and is queued, then the second is queued.  The device queue is held until
// the returned block is called, so they merge only then.  The cache shows the first's value.
- (void)_queueTwoWritesFirstSetLastOnDevice:(MTRDevice *)device
                                   delegate:(MTRDeviceTestDelegate *)delegate
                           queuedFirstValue:(unsigned)queuedFirstValue
                          queuedSecondValue:(unsigned)queuedSecondValue
                         releaseDeviceQueue:(dispatch_block_t __autoreleasing *)releaseDeviceQueueOut
{
    MTRAttributePath * path = [self _expectedValueTestPath];
    dispatch_semaphore_t deviceQueueBlocker = dispatch_semaphore_create(0);
    __block BOOL deviceQueueReleased = NO;
    dispatch_semaphore_t secondInstalled = dispatch_semaphore_create(0);
    dispatch_semaphore_t releaseSecond = dispatch_semaphore_create(0);
    __block BOOL secondReleased = NO;
    [self addTeardownBlock:^{
        if (!deviceQueueReleased) {
            dispatch_semaphore_signal(deviceQueueBlocker);
        }
        if (!secondReleased) {
            dispatch_semaphore_signal(releaseSecond);
        }
    }];
    MTRAsyncWorkItem * holdItem = [[MTRAsyncWorkItem alloc] initWithQueue:dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0)];
    [holdItem setReadyHandler:^(id context, NSInteger retryCount, MTRAsyncWorkCompletionBlock workCompletion) {
        dispatch_semaphore_wait(deviceQueueBlocker, DISPATCH_TIME_FOREVER);
        workCompletion(MTRAsyncWorkComplete);
    }];
    [device.asyncWorkQueue enqueueWorkItem:holdItem description:@"Blocking work item"];

    __auto_type writeValue = ^(unsigned value) {
        [device writeAttributeWithEndpointID:path.endpoint
                                   clusterID:path.cluster
                                 attributeID:path.attribute
                                       value:[self _expectedValueTestDataValue:value]
                       expectedValueInterval:@(60000)
                           timedWriteTimeout:nil];
    };
    __block NSUInteger installs = 0;
    delegate.onWriteDidInstallExpectedValue = ^(MTRAttributePath * attributePath) {
        NSUInteger install;
        @synchronized(self) {
            install = ++installs;
        }
        if (install == 1) {
            dispatch_semaphore_signal(secondInstalled);
            dispatch_semaphore_wait(releaseSecond, DISPATCH_TIME_FOREVER);
        }
    };
    dispatch_semaphore_t secondQueued = dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        writeValue(queuedSecondValue);
        dispatch_semaphore_signal(secondQueued);
    });
    XCTAssertEqual(dispatch_semaphore_wait(secondInstalled, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC)), 0);
    writeValue(queuedFirstValue);
    secondReleased = YES;
    dispatch_semaphore_signal(releaseSecond);
    XCTAssertEqual(dispatch_semaphore_wait(secondQueued, dispatch_time(DISPATCH_TIME_NOW, kTimeoutInSeconds * NSEC_PER_SEC)), 0);
    delegate.onWriteDidInstallExpectedValue = nil;
    // The hold and the two writes, the one set last shown.
    XCTAssertEqual(device.asyncWorkQueue.itemCount, 3u);
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(queuedFirstValue));

    *releaseDeviceQueueOut = [^{
        deviceQueueReleased = YES;
        dispatch_semaphore_signal(deviceQueueBlocker);
    } copy];
}

- (void)test082b_MergedWriteDoesNotShowTheReplacedWritesValue
{
    // Two writes to one path, where the one queued first set its expected value last: it absorbs the second and
    // sends the second's value.  Once sent, its own replaced value is not shown.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [self _expectedValueTestPath];
    const unsigned queuedFirstValue = 5;

    dispatch_block_t releaseDeviceQueue;
    [self _queueTwoWritesFirstSetLastOnDevice:device delegate:delegate queuedFirstValue:queuedFirstValue queuedSecondValue:6 releaseDeviceQueue:&releaseDeviceQueue];
    releaseDeviceQueue();
    [self _waitForEmptyWorkQueueOfDevice:device timeout:kTimeoutInSeconds * 3];

    // The second write's expected value was already replaced when the first set its own, so once the first's is
    // removed the cached value shows.  The replaced value must not.
    XCTAssertNotEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(queuedFirstValue),
        @"the replaced write's value is still shown after the merged write was sent");
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test082c_MergedWriteFailingBeforeItSendsRemovesItsOwnValue
{
    // As test082b, but the merged write fails before it is sent (the controller is suspended, so its session
    // fails): its own expected value is removed then, not left until the queue bound.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [self _expectedValueTestPath];
    const unsigned queuedFirstValue = 5;

    dispatch_block_t releaseDeviceQueue;
    [self _queueTwoWritesFirstSetLastOnDevice:device delegate:delegate queuedFirstValue:queuedFirstValue queuedSecondValue:6 releaseDeviceQueue:&releaseDeviceQueue];
    [self addTeardownBlock:^{
        [sController resume];
    }];
    [sController suspend];
    releaseDeviceQueue();
    [self _waitForEmptyWorkQueueOfDevice:device timeout:kTimeoutInSeconds * 3];

    // Well before the 10 s queue bound.
    XCTAssertNotEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(queuedFirstValue),
        @"the failed write's own expected value is still shown");
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue));
}

- (void)test083_MergedWriteLosesEveryExpectedValueAtQueueBound
{
    // A write waiting for its session absorbs a later write to the same path.  At the default bound (10 s) neither
    // write's expected value is still shown, although the later write's work item is gone; once the session is ready
    // the merged write is sent with the later value.
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * delegate;
    __auto_type * device = [self _expectedValueTestDeviceWithDelegate:&delegate];
    MTRAttributePath * path = [self _expectedValueTestPath];
    const NSTimeInterval bound = 10;
    const unsigned firstValue = 8;
    const unsigned secondValue = 9;
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:@(kDeviceId1) controller:sController];

    dispatch_block_t releaseSession = [self _holdMatterQueue];
    __auto_type writeValue = ^(unsigned value) {
        [device writeAttributeWithEndpointID:path.endpoint
                                   clusterID:path.cluster
                                 attributeID:path.attribute
                                       value:[self _expectedValueTestDataValue:value]
                       expectedValueInterval:@(60000)
                           timedWriteTimeout:nil];
    };
    // Hold the device work queue so that both writes are queued before the first starts and absorbs the second.
    NSMutableArray<NSDate *> * releaseTimes = HoldDeviceWorkQueue(device, 1);
    writeValue(firstValue);
    writeValue(secondValue);
    XCTAssertEqual(device.asyncWorkQueue.itemCount, 3u);
    [self _waitForHoldRelease:releaseTimes];
    [self _waitForDeviceQueue:device];
    XCTAssertEqual(device.asyncWorkQueue.itemCount, 1u, @"the two writes did not merge");
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(secondValue));

    XCTestExpectation * sessionPending = [[XCTestExpectation alloc] initWithDescription:@"Session still not ready"];
    sessionPending.inverted = YES;
    [self waitForExpectations:@[ sessionPending ] timeout:(bound + 2)];
    [self _waitForDeviceQueue:device];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue),
        @"a merged write's expected value is still shown after the bound");

    releaseSession();
    [self _waitForEmptyWorkQueueOfDevice:device timeout:kTimeoutInSeconds];
    XCTAssertEqualObjects([device _attributeValueDictionaryForAttributePath:path][MTRValueKey], @(kExpectedValueTestCachedValue));

    XCTestExpectation * readBack = [[XCTestExpectation alloc] initWithDescription:@"Accessory value read back"];
    __block id readValue;
    [baseDevice readAttributesWithEndpointID:path.endpoint
                                   clusterID:path.cluster
                                 attributeID:path.attribute
                                      params:nil
                                       queue:dispatch_get_main_queue()
                                  completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                      XCTAssertNil(error);
                                      readValue = values.firstObject[MTRDataKey][MTRValueKey];
                                      [readBack fulfill];
                                  }];
    [self waitForExpectations:@[ readBack ] timeout:kTimeoutInSeconds];
    XCTAssertEqualObjects(readValue, @(secondValue), @"the merged write did not reach the accessory");
}

@end

@interface MTRDeviceResubscriptionTimerTests : MTRTestCase
@end

@implementation MTRDeviceResubscriptionTimerTests

- (void)_checkSupersededResubscriptionTimersWithThread:(BOOL)thread
                                 subscriptionPoolWidth:(NSInteger)poolWidth
                                blockingMatterQueueFor:(NSTimeInterval)blockSeconds
                               supersedingWhileBlocked:(BOOL)supersedeWhileBlocked
{
    [[NSUserDefaults standardUserDefaults] setInteger:poolWidth forKey:kDefaultSubscriptionPoolSizeOverrideKey];
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:kDefaultSubscriptionPoolSizeOverrideKey];
    XCTAssertNotNil(controller);
    __auto_type * device = [MTRDevice deviceWithNodeID:@(0x12344399) controller:controller];
    dispatch_queue_t queue = dispatch_queue_create("superseded-resubscription-timer", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    delegate.pretendThreadEnabled = thread;

    XCTestExpectation * subscribingExpectation = [self expectationWithDescription:@"Reattempt started a subscription"];
    // Called synchronously right after the device enters the subscribing state, so the time isn't delayed by delegate delivery.
    __block NSDate * subscribingTime = nil;
    delegate.onSubscriptionSetupStarted = ^{
        if (subscribingTime == nil) {
            subscribingTime = [NSDate now];
            [subscribingExpectation fulfill];
        }
    };

    dispatch_semaphore_t reattemptDispatched = dispatch_semaphore_create(0);
    delegate.onSubscriptionReattemptDispatched = ^{
        dispatch_semaphore_signal(reattemptDispatched);
    };

    [device setDelegate:delegate queue:queue];

    __block NSDate * finalResetTime = nil;
    // When superseding while the Matter queue is blocked, the first reset happens inside the blocking block below, so its
    // timer can't run its Matter-queue block before the queue is blocked.
    for (int i = 0; i < (supersedeWhileBlocked ? 0 : 3); i++) {
        [controller syncRunOnWorkQueue:^{
            device.reattemptingSubscription = NO;
            finalResetTime = [NSDate now];
            [device _handleSubscriptionReset:nil];
        } error:nil];
    }
    if (blockSeconds > 0 || supersedeWhileBlocked) {
        [controller syncRunOnWorkQueue:^{
            if (supersedeWhileBlocked) {
                device.reattemptingSubscription = NO;
                [device _handleSubscriptionReset:nil];
            }
            [NSThread sleepForTimeInterval:blockSeconds];
            if (supersedeWhileBlocked) {
                // Supersede only once the timer has queued its Matter-queue block, so the on-queue check is what rejects it.
                XCTAssertEqual(dispatch_semaphore_wait(reattemptDispatched, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)), 0);
                device.reattemptingSubscription = NO;
                finalResetTime = [NSDate now];
                [device _handleSubscriptionReset:nil];
            }
        } error:nil];
    }

    [self waitForExpectations:@[ subscribingExpectation ] timeout:15];
    NSTimeInterval expectedReattemptSeconds = supersedeWhileBlocked ? 2 : 4;
    XCTAssertGreaterThanOrEqual([subscribingTime timeIntervalSinceDate:finalResetTime], expectedReattemptSeconds - 0.5);

    [device removeDelegate:delegate];
    [controller syncRunOnWorkQueue:^{
    } error:nil];
    [controller removeDevice:device];
}

- (void)test001_SupersededResubscriptionTimerDoesNotFireEarly
{
    [self _checkSupersededResubscriptionTimersWithThread:NO subscriptionPoolWidth:1 blockingMatterQueueFor:0 supersedingWhileBlocked:NO];
}

- (void)test002_SupersededResubscriptionTimerDoesNotFireEarlyInSubscriptionPool
{
    [self _checkSupersededResubscriptionTimersWithThread:YES subscriptionPoolWidth:1 blockingMatterQueueFor:0 supersedingWhileBlocked:NO];
}

- (void)test003_SupersededResubscriptionTimerDoesNotStallSubscriptionPool
{
    [self _checkSupersededResubscriptionTimersWithThread:YES subscriptionPoolWidth:2 blockingMatterQueueFor:5.0 supersedingWhileBlocked:NO];
}

- (void)test004_SupersededResubscriptionTimerAfterDispatchDoesNotFireEarly
{
    [self _checkSupersededResubscriptionTimersWithThread:NO subscriptionPoolWidth:1 blockingMatterQueueFor:0 supersedingWhileBlocked:YES];
}

- (void)test005_SupersededResubscriptionTimerAfterDispatchDoesNotFireEarlyInSubscriptionPool
{
    [self _checkSupersededResubscriptionTimersWithThread:YES subscriptionPoolWidth:1 blockingMatterQueueFor:0 supersedingWhileBlocked:YES];
}

- (void)test006_SupersededResubscriptionTimersReleaseOnlyTheirOwnPoolSlot
{
    // Pins the owner-checked slot release in the superseded branch; no behaviour change.
    // Once the surviving reattempt holds the pool slot, the superseded timers that ran
    // must leave exactly that one item in the pool: none stranded, and the survivor's not released.
    [[NSUserDefaults standardUserDefaults] setInteger:1 forKey:kDefaultSubscriptionPoolSizeOverrideKey];
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:kDefaultSubscriptionPoolSizeOverrideKey];
    XCTAssertNotNil(controller);
    __auto_type * device = [MTRDevice deviceWithNodeID:@(0x12344399) controller:controller];
    dispatch_queue_t queue = dispatch_queue_create("superseded-resubscription-pool-slot", DISPATCH_QUEUE_SERIAL);

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    delegate.pretendThreadEnabled = YES;

    XCTestExpectation * subscribingExpectation = [self expectationWithDescription:@"Surviving reattempt started a subscription"];
    delegate.onInternalStateChanged = ^{
        if ([device _getInternalState] == MTRInternalDeviceStateSubscribing) {
            [subscribingExpectation fulfill];
        }
    };
    subscribingExpectation.assertForOverFulfill = NO;

    [device setDelegate:delegate queue:queue];
    NSUInteger baselinePoolItemCount = controller.concurrentSubscriptionPool.itemCount;

    for (int i = 0; i < 3; i++) {
        [controller syncRunOnWorkQueue:^{
            device.reattemptingSubscription = NO;
            [device _handleSubscriptionReset:nil];
        } error:nil];
    }
    [self waitForExpectations:@[ subscribingExpectation ] timeout:15];

    [device unitTestSyncRunOnDeviceQueue:^{
        ;
    }];
    [controller syncRunOnWorkQueue:^{
    } error:nil];
    // skipSetupSubscription leaves the survivor holding its slot.
    XCTAssertEqual(controller.concurrentSubscriptionPool.itemCount, baselinePoolItemCount + 1);

    [device removeDelegate:delegate];
    [controller syncRunOnWorkQueue:^{
    } error:nil];
    [controller removeDevice:device];
}

@end

@interface MTRDeviceEncoderTests : XCTestCase
@end

@implementation MTRDeviceEncoderTests

- (void)testSignedInteger
{
    NSDictionary * input =
        [NSDictionary dictionaryWithObjectsAndKeys:@"SignedInteger", @"type", [NSNumber numberWithInteger:-713], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testSignedInteger64Bits
{
    NSDictionary * input = [NSDictionary
        dictionaryWithObjectsAndKeys:@"SignedInteger", @"type", [NSNumber numberWithInteger:-0x7000111122223333ll], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testUnsignedInteger
{
    NSDictionary * input =
        [NSDictionary dictionaryWithObjectsAndKeys:@"UnsignedInteger", @"type", [NSNumber numberWithInteger:1025], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testUnsignedInteger64Bits
{
    NSDictionary * input = [NSDictionary dictionaryWithObjectsAndKeys:@"UnsignedInteger", @"type",
                                         [NSNumber numberWithUnsignedLongLong:0xCCCCDDDDEEEEFFFFull], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testBoolean
{
    NSDictionary * input =
        [NSDictionary dictionaryWithObjectsAndKeys:@"Boolean", @"type", [NSNumber numberWithBool:YES], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testUTF8String
{
    NSDictionary * input = [NSDictionary dictionaryWithObjectsAndKeys:@"UTF8String", @"type", @"Hello World", @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testOctetString
{
    const uint8_t data[] = { 0x00, 0xF2, 0x63 };
    NSDictionary * input = [NSDictionary
        dictionaryWithObjectsAndKeys:@"OctetString", @"type", [NSData dataWithBytes:data length:sizeof(data)], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testFloat
{
    NSDictionary * input =
        [NSDictionary dictionaryWithObjectsAndKeys:@"Float", @"type", [NSNumber numberWithFloat:0.1245f], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output[@"type"] isEqualToString:@"Float"]);
    XCTAssertTrue(([output[@"value"] floatValue] - [input[@"value"] floatValue]) < 0.0001);
}

- (void)testDouble
{
    NSDictionary * input =
        [NSDictionary dictionaryWithObjectsAndKeys:@"Double", @"type", [NSNumber numberWithDouble:0.1245], @"value", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output[@"type"] isEqualToString:@"Double"]);
    XCTAssertTrue(([output[@"value"] doubleValue] - [input[@"value"] doubleValue]) < 0.0001);
}

- (void)testNull
{
    NSDictionary * input = [NSDictionary dictionaryWithObjectsAndKeys:@"Null", @"type", nil];
    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:input];
    NSLog(@"Conversion input: %@\nOutput: %@", input, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:input]);
}

- (void)testStructure
{
    NSArray * inputFields = @[
        @{
            @"contextTag" : @1,
            @"data" : @ { @"type" : @"Boolean", @"value" : @NO },
        },
        @{
            @"contextTag" : @2,
            @"data" : @ { @"type" : @"SignedInteger", @"value" : @5 },
        }
    ];
    NSDictionary * inputValue = @{ @"type" : @"Structure", @"value" : inputFields };

    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:inputValue];
    NSLog(@"Conversion input: %@\nOutput: %@", inputValue, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);

    XCTAssertTrue([output isEqual:inputValue]);
}

- (void)testArray
{
    NSArray * inputFields = @[
        @{ @"data" : @ { @"type" : @"Boolean", @"value" : @NO } }, @{ @"data" : @ { @"type" : @"SignedInteger", @"value" : @5 } }
    ];
    NSDictionary * inputValue = @{ @"type" : @"Array", @"value" : inputFields };

    id output = [MTRBaseDevice CHIPEncodeAndDecodeNSObject:inputValue];
    NSLog(@"Conversion input: %@\nOutput: %@", inputValue, output);
    XCTAssertNotNil(output);
    XCTAssertTrue([output isKindOfClass:[NSDictionary class]]);
    XCTAssertTrue([output isEqual:inputValue]);
}

@end

@interface MTRInterestedPathsTestXPCServer : NSObject <NSXPCListenerDelegate>
@property (nonatomic, readonly) NSXPCInterface * exportedInterface;
@property (atomic, copy, nullable) void (^onControllerConfiguration)(NSDictionary * controllerState);
@end

@implementation MTRInterestedPathsTestXPCServer

- (instancetype)init
{
    if (self = [super init]) {
        _exportedInterface = [NSXPCInterface interfaceWithProtocol:@protocol(MTRXPCServerProtocol)];
        SEL readAttributePaths = @selector(deviceController:nodeID:readAttributePaths:withReply:);
        NSSet * readClasses = [[_exportedInterface classesForSelector:readAttributePaths argumentIndex:2 ofReply:NO] setByAddingObject:[MTRAttributeRequestPath class]];
        [_exportedInterface setClasses:readClasses forSelector:readAttributePaths argumentIndex:2 ofReply:NO];
    }
    return self;
}

- (BOOL)listener:(NSXPCListener *)listener shouldAcceptNewConnection:(NSXPCConnection *)newConnection
{
    newConnection.exportedInterface = self.exportedInterface;
    newConnection.exportedObject = self;
    [newConnection activate];
    return YES;
}

- (oneway void)deviceController:(NSUUID *)controller updateControllerConfiguration:(NSDictionary *)controllerState
{
    __auto_type onControllerConfiguration = self.onControllerConfiguration;
    if (onControllerConfiguration) {
        onControllerConfiguration(controllerState);
    }
}

- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID readAttributePaths:(NSArray<MTRAttributeRequestPath *> *)attributePaths withReply:(void (^)(NSArray<NSDictionary<NSString *, id> *> *))reply
{
    reply(@[]);
}

@end

@interface MTRDeviceInterestedPathsTests : MTRTestCase
@end

@implementation MTRDeviceInterestedPathsTests {
    BOOL _localTestStorageEnabledBeforeTest;
}

- (void)setUp
{
    [super setUp];
    _localTestStorageEnabledBeforeTest = MTRDeviceControllerLocalTestStorage.localTestStorageEnabled;
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = NO;
}

- (void)tearDown
{
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = _localTestStorageEnabledBeforeTest;
    [super tearDown];
}

- (MTRDeviceController *)createControllerWithPlainServer:(MTRInterestedPathsTestXPCServer *)server
{
    NSXPCListener * listener = [NSXPCListener anonymousListener];
    listener.delegate = server;
    [listener resume];

    __auto_type * parameters = [[MTRXPCDeviceControllerParameters alloc] initWithXPCConnectionBlock:^NSXPCConnection * {
        return [[NSXPCConnection alloc] initWithListenerEndpoint:listener.endpoint];
    } uniqueIdentifier:[NSUUID UUID]];
    NSError * error;
    __auto_type * controller = [[MTRDeviceController alloc] initWithParameters:parameters error:&error];
    XCTAssertNotNil(controller, @"%@", error);
    return controller;
}

// Tests that the union covers every delegate, dedupes, and is nil while any delegate wants every path.
- (void)test001_UnionAcrossDelegates
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], @[]);
    XCTAssertEqualObjects([device unionOfInterestedPathsForEvents], @[]);

    __auto_type * attributePath1 = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(111)];
    __auto_type * attributePath2 = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(112)];
    __auto_type * eventPath1 = [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(11) eventID:@(111)];

    __auto_type * delegate1 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate1.skipSetupSubscription = YES;
    [device addDelegate:delegate1 queue:queue interestedPathsForAttributes:@[ attributePath1 ] interestedPathsForEvents:@[ eventPath1 ]];

    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], @[ attributePath1 ]);
    XCTAssertEqualObjects([device unionOfInterestedPathsForEvents], @[ eventPath1 ]);

    __auto_type * delegate2 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate2.skipSetupSubscription = YES;
    [device addDelegate:delegate2 queue:queue interestedPathsForAttributes:@[ attributePath1, attributePath2 ] interestedPathsForEvents:nil];

    XCTAssertNil([device unionOfInterestedPathsForEvents]);

    __auto_type * attributeUnion = [device unionOfInterestedPathsForAttributes];
    XCTAssertEqual(attributeUnion.count, 2);
    XCTAssertTrue([attributeUnion containsObject:attributePath1]);
    XCTAssertTrue([attributeUnion containsObject:attributePath2]);

    __auto_type * delegate3 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate3.skipSetupSubscription = YES;
    [device addDelegate:delegate3 queue:queue interestedPathsForAttributes:@[] interestedPathsForEvents:@[]];

    attributeUnion = [device unionOfInterestedPathsForAttributes];
    XCTAssertEqual(attributeUnion.count, 2);

    __auto_type * delegate4 = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate4.skipSetupSubscription = YES;
    [device addDelegate:delegate4 queue:queue];

    XCTAssertNil([device unionOfInterestedPathsForAttributes]);
    XCTAssertNil([device unionOfInterestedPathsForEvents]);

    [device removeDelegate:delegate4];

    attributeUnion = [device unionOfInterestedPathsForAttributes];
    XCTAssertEqual(attributeUnion.count, 2);
    XCTAssertTrue([attributeUnion containsObject:attributePath1]);
    XCTAssertTrue([attributeUnion containsObject:attributePath2]);
    XCTAssertNil([device unionOfInterestedPathsForEvents]);

    [device removeDelegate:delegate1];
    [device removeDelegate:delegate2];
    [device removeDelegate:delegate3];
}

// Tests that the union keeps endpoint IDs and paths of its own kind, narrows other paths to cluster paths, and drops anything else.
- (void)test002_UnionElementTypes
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    __auto_type * clusterPath = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(11)];
    __auto_type * attributePath = [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(22) attributeID:@(222)];
    __auto_type * eventPath = [MTREventPath eventPathWithEndpointID:@(4) clusterID:@(44) eventID:@(444)];
    NSNumber * endpointID = @(3);
    NSObject * unknownObject = [[NSObject alloc] init];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device addDelegate:delegate
                               queue:queue
        interestedPathsForAttributes:@[ clusterPath, attributePath, endpointID, eventPath, unknownObject ]
            interestedPathsForEvents:@[ clusterPath, eventPath, endpointID, attributePath, unknownObject ]];

    NSArray * expectedAttributes = @[
        endpointID,
        clusterPath,
        [MTRClusterPath clusterPathWithEndpointID:@(4) clusterID:@(44)],
        attributePath,
    ];
    NSArray * expectedEvents = @[
        endpointID,
        clusterPath,
        [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(22)],
        eventPath,
    ];
    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], expectedAttributes);
    XCTAssertEqualObjects([device unionOfInterestedPathsForEvents], expectedEvents);

    [device removeDelegate:delegate];
}

// Tests that a pending attribute-value waiter's paths are in the union, and leave it on satisfaction or release.
- (void)test003_UnionIncludesAttributeValueWaiters
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    __auto_type * delegatePath = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(111)];
    __auto_type * waitedPath = [MTRAttributePath attributePathWithEndpointID:@(7) clusterID:@(77) attributeID:@(777)];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device addDelegate:delegate queue:queue interestedPathsForAttributes:@[ delegatePath ] interestedPathsForEvents:@[]];

    XCTAssertFalse([[device unionOfInterestedPathsForAttributes] containsObject:waitedPath]);

    XCTestExpectation * waiterCompleted = [self expectationWithDescription:@"attribute value waiter completed"];
    __auto_type * waiter = [device waitForAttributeValues:@{ waitedPath : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) } }
                                                  timeout:60
                                                    queue:queue
                                               completion:^(NSError * _Nullable waitError) {
                                                   XCTAssertNil(waitError);
                                                   [waiterCompleted fulfill];
                                               }];
    XCTAssertNotNil(waiter);

    NSArray * attributeUnion = [device unionOfInterestedPathsForAttributes];
    XCTAssertTrue([attributeUnion containsObject:waitedPath]);
    XCTAssertTrue([attributeUnion containsObject:delegatePath]);

    NSUInteger changesBeforeSatisfaction = [device unitTestInterestedPathsChangedCount];

    [device unitTestInjectAttributeReport:@[ @{
        MTRAttributePathKey : waitedPath,
        MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) },
    } ]
                         fromSubscription:YES];

    [self waitForExpectations:@[ waiterCompleted ] timeout:kTimeoutInSeconds];

    XCTAssertGreaterThan([device unitTestInterestedPathsChangedCount], changesBeforeSatisfaction);

    attributeUnion = [device unionOfInterestedPathsForAttributes];
    XCTAssertFalse([attributeUnion containsObject:waitedPath]);
    XCTAssertTrue([attributeUnion containsObject:delegatePath]);

    [waiter cancel];
    [waiter cancel];
    attributeUnion = [device unionOfInterestedPathsForAttributes];
    XCTAssertFalse([attributeUnion containsObject:waitedPath]);
    XCTAssertTrue([attributeUnion containsObject:delegatePath]);

    __auto_type * releasedPath = [MTRAttributePath attributePathWithEndpointID:@(8) clusterID:@(88) attributeID:@(888)];
    NSUInteger changesBeforeRelease;
    @autoreleasepool {
        __auto_type * releasedWaiter = [device waitForAttributeValues:@{ releasedPath : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) } }
                                                              timeout:60
                                                                queue:queue
                                                           completion:^(NSError * _Nullable waitError) {}];
        XCTAssertTrue([[device unionOfInterestedPathsForAttributes] containsObject:releasedPath]);
        changesBeforeRelease = [device unitTestInterestedPathsChangedCount];
        releasedWaiter = nil;
    }
    XCTAssertGreaterThan([device unitTestInterestedPathsChangedCount], changesBeforeRelease);
    XCTAssertFalse([[device unionOfInterestedPathsForAttributes] containsObject:releasedPath]);

    [device removeDelegate:delegate];
}

// Tests that the union's order depends only on its contents, not on the order delegates added them.
- (void)test004_UnionOrderIsIndependentOfInsertionOrder
{
    dispatch_queue_t queue = dispatch_get_main_queue();
    MTRDeviceController * controller = [self createControllerOnTestFabric];

    __auto_type * cluster = [MTRClusterPath clusterPathWithEndpointID:@(10) clusterID:@(6)];
    NSArray * expectedAttributes = @[
        @(2),
        cluster,
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(2)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(10)],
        [MTRAttributePath attributePathWithEndpointID:@(10) clusterID:@(6) attributeID:@(0)],
    ];
    NSArray * expectedEvents = @[
        @(2),
        cluster,
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(6) eventID:@(2)],
        [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(6) eventID:@(10)],
    ];

    NSMutableArray * delegates = [NSMutableArray array];
    for (NSNumber * nodeID in @[ @(kDeviceId1), @(kDeviceId2) ]) {
        __auto_type * device = [MTRDevice deviceWithNodeID:nodeID controller:controller];
        BOOL reversed = [nodeID isEqual:@(kDeviceId2)];
        NSArray * attributes = reversed ? expectedAttributes.reverseObjectEnumerator.allObjects : expectedAttributes;
        NSArray * events = reversed ? expectedEvents.reverseObjectEnumerator.allObjects : expectedEvents;
        for (NSUInteger i = 0; i < attributes.count; i++) {
            __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
            delegate.skipSetupSubscription = YES;
            [device addDelegate:delegate
                                       queue:queue
                interestedPathsForAttributes:@[ attributes[i] ]
                    interestedPathsForEvents:i < events.count ? @[ events[i] ] : @[]];
            [delegates addObject:delegate];
        }

        XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], expectedAttributes);
        XCTAssertEqualObjects([device unionOfInterestedPathsForEvents], expectedEvents);

        for (id delegate in delegates) {
            [device removeDelegate:delegate];
        }
        [delegates removeAllObjects];
    }
}

// Tests that the change count moves once per waiter addition and removal, and not for a waiter that was already removed.
- (void)test005_WaiterChangesInterestedPathsOnce
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device addDelegate:delegate queue:queue interestedPathsForAttributes:@[] interestedPathsForEvents:@[]];

    NSDictionary * expectedValue = @{ MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) };

    __auto_type * cancelledPath = [MTRAttributePath attributePathWithEndpointID:@(9) clusterID:@(99) attributeID:@(999)];
    XCTestExpectation * cancelledCompleted = [self expectationWithDescription:@"cancelled waiter completed"];
    NSUInteger changes = [device unitTestInterestedPathsChangedCount];
    __auto_type * cancelledWaiter = [device waitForAttributeValues:@{ cancelledPath : expectedValue }
                                                           timeout:60
                                                             queue:queue
                                                        completion:^(NSError * _Nullable waitError) {
                                                            XCTAssertEqual(waitError.code, MTRErrorCodeCancelled);
                                                            [cancelledCompleted fulfill];
                                                        }];
    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    XCTAssertTrue([[device unionOfInterestedPathsForAttributes] containsObject:cancelledPath]);

    changes = [device unitTestInterestedPathsChangedCount];
    [cancelledWaiter cancel];
    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    XCTAssertFalse([[device unionOfInterestedPathsForAttributes] containsObject:cancelledPath]);
    [cancelledWaiter cancel];
    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    [self waitForExpectations:@[ cancelledCompleted ] timeout:kTimeoutInSeconds];

    __auto_type * satisfiedPath = [MTRAttributePath attributePathWithEndpointID:@(5) clusterID:@(55) attributeID:@(555)];
    XCTestExpectation * satisfiedCompleted = [self expectationWithDescription:@"satisfied waiter completed"];
    @autoreleasepool {
        __auto_type * satisfiedWaiter = [device waitForAttributeValues:@{ satisfiedPath : expectedValue }
                                                               timeout:60
                                                                 queue:queue
                                                            completion:^(NSError * _Nullable waitError) {
                                                                XCTAssertNil(waitError);
                                                                [satisfiedCompleted fulfill];
                                                            }];
        changes = [device unitTestInterestedPathsChangedCount];
        [device unitTestInjectAttributeReport:@[ @{ MTRAttributePathKey : satisfiedPath, MTRDataKey : expectedValue } ] fromSubscription:YES];
        [self waitForExpectations:@[ satisfiedCompleted ] timeout:kTimeoutInSeconds];
        [device unitTestSyncRunOnDeviceQueue:^ {}];
        XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);

        [satisfiedWaiter cancel];
        XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
        satisfiedWaiter = nil;
    }
    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);

    [device removeDelegate:delegate];
}

// Tests that a delegate released without removeDelegate: changes the interested paths once the device next calls its delegates.
- (void)test006_ReleasedDelegateChangesInterestedPaths
{
    dispatch_queue_t queue = dispatch_get_main_queue();

    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    __auto_type * keptPath = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(11) attributeID:@(111)];
    __auto_type * releasedPath = [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(22) attributeID:@(222)];

    __auto_type * keptDelegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    keptDelegate.skipSetupSubscription = YES;
    [device addDelegate:keptDelegate queue:queue interestedPathsForAttributes:@[ keptPath ] interestedPathsForEvents:@[]];

    NSUInteger changes = [device unitTestInterestedPathsChangedCount];
    __weak id weakReleasedDelegate;
    @autoreleasepool {
        __auto_type * releasedDelegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
        releasedDelegate.skipSetupSubscription = YES;
        [device addDelegate:releasedDelegate queue:queue interestedPathsForAttributes:@[ releasedPath ] interestedPathsForEvents:@[]];
        weakReleasedDelegate = releasedDelegate;
    }
    [self waitForExpectations:@[ [self expectationForPredicate:[NSPredicate predicateWithBlock:^BOOL(id _Nullable object, NSDictionary * _Nullable bindings) {
        return weakReleasedDelegate == nil;
    }]
                                           evaluatedWithObject:self
                                                       handler:nil] ]
                      timeout:kTimeoutInSeconds];

    XCTestExpectation * reportReceived = [self expectationWithDescription:@"kept delegate received report"];
    keptDelegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        [reportReceived fulfill];
    };
    [device unitTestInjectAttributeReport:@[ @{
        MTRAttributePathKey : keptPath,
        MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) },
    } ]
                         fromSubscription:YES];
    [self waitForExpectations:@[ reportReceived ] timeout:kTimeoutInSeconds];
    [device unitTestSyncRunOnDeviceQueue:^ {}];

    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], @[ keptPath ]);

    [device removeDelegate:keptDelegate];
}

// Tests that a server exporting the plain MTRXPCServerProtocol interface receives the interested paths, and their updates for a waiter.
- (void)test007_RegistrationDecodesWithPlainServerInterface
{
    __auto_type * server = [[MTRInterestedPathsTestXPCServer alloc] init];
    NSSet * allowedClasses = [server.exportedInterface classesForSelector:@selector(deviceController:updateControllerConfiguration:) argumentIndex:1 ofReply:NO];
    XCTAssertFalse([allowedClasses containsObject:[MTRClusterPath class]]);

    NSDictionary * expectedNode = @{
        MTRDeviceControllerRegistrationNodeIDKey : @(kDeviceId1),
        MTRDeviceControllerRegistrationInterestedPathsForAttributesKey : @[
            @(3),
            @{
                MTRDeviceControllerRegistrationInterestedPathEndpointIDKey : @(1),
                MTRDeviceControllerRegistrationInterestedPathClusterIDKey : @(11),
            },
            @{
                MTRDeviceControllerRegistrationInterestedPathEndpointIDKey : @(2),
                MTRDeviceControllerRegistrationInterestedPathClusterIDKey : @(22),
                MTRDeviceControllerRegistrationInterestedPathAttributeIDKey : @(222),
            },
        ],
        MTRDeviceControllerRegistrationInterestedPathsForEventsKey : @[ @{
            MTRDeviceControllerRegistrationInterestedPathEndpointIDKey : @(4),
            MTRDeviceControllerRegistrationInterestedPathClusterIDKey : @(44),
            MTRDeviceControllerRegistrationInterestedPathEventIDKey : @(444),
        } ],
    };
    XCTestExpectation * registrationReceived = [self expectationWithDescription:@"registration with interested paths received"];
    registrationReceived.assertForOverFulfill = NO;
    server.onControllerConfiguration = ^(NSDictionary * controllerState) {
        if ([controllerState[MTRDeviceControllerRegistrationNodeIDsKey] containsObject:expectedNode]) {
            [registrationReceived fulfill];
        }
    };

    __auto_type * controller = [self createControllerWithPlainServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    [device addDelegate:delegate
                               queue:dispatch_get_main_queue()
        interestedPathsForAttributes:@[ [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(22) attributeID:@(222)], [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(11)], @(3) ]
            interestedPathsForEvents:@[ [MTREventPath eventPathWithEndpointID:@(4) clusterID:@(44) eventID:@(444)] ]];

    [self waitForExpectations:@[ registrationReceived ] timeout:kTimeoutInSeconds];

    NSDictionary * expectedWaiterNode = @{
        MTRDeviceControllerRegistrationNodeIDKey : @(kDeviceId2),
        MTRDeviceControllerRegistrationInterestedPathsForAttributesKey : @[ @{
            MTRDeviceControllerRegistrationInterestedPathEndpointIDKey : @(7),
            MTRDeviceControllerRegistrationInterestedPathClusterIDKey : @(77),
            MTRDeviceControllerRegistrationInterestedPathAttributeIDKey : @(777),
        } ],
        MTRDeviceControllerRegistrationInterestedPathsForEventsKey : @[],
    };
    XCTestExpectation * waiterRegistered = [self expectationWithDescription:@"registration with waiter-only node received"];
    waiterRegistered.assertForOverFulfill = NO;
    server.onControllerConfiguration = ^(NSDictionary * controllerState) {
        if ([controllerState[MTRDeviceControllerRegistrationNodeIDsKey] containsObject:expectedWaiterNode]) {
            [waiterRegistered fulfill];
        }
    };

    __auto_type * waiterDevice = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    __auto_type * waitedPath = [MTRAttributePath attributePathWithEndpointID:@(7) clusterID:@(77) attributeID:@(777)];
    __auto_type * waiter = [waiterDevice waitForAttributeValues:@{ waitedPath : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) } }
                                                        timeout:60
                                                          queue:dispatch_get_main_queue()
                                                     completion:^(NSError * _Nullable waitError) {}];
    [self waitForExpectations:@[ waiterRegistered ] timeout:kTimeoutInSeconds];

    XCTestExpectation * waiterUnregistered = [self expectationWithDescription:@"registration without waiter-only node received"];
    waiterUnregistered.assertForOverFulfill = NO;
    server.onControllerConfiguration = ^(NSDictionary * controllerState) {
        NSArray * nodes = controllerState[MTRDeviceControllerRegistrationNodeIDsKey];
        if (nodes.count == 1 && [nodes containsObject:expectedNode]) {
            [waiterUnregistered fulfill];
        }
    };
    [waiter cancel];
    [self waitForExpectations:@[ waiterUnregistered ] timeout:kTimeoutInSeconds];

    server.onControllerConfiguration = nil;
    [device removeDelegate:delegate];
    [controller shutdown];
}

// Tests that invalidating a device with a pending waiter changes the interested paths once, and without one does not.
- (void)test008_InvalidateWithWaiterChangesInterestedPaths
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * idleDevice = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];

    __auto_type * waitedPath = [MTRAttributePath attributePathWithEndpointID:@(6) clusterID:@(66) attributeID:@(666)];
    XCTestExpectation * waiterCancelled = [self expectationWithDescription:@"waiter cancelled"];
    __auto_type * waiter = [device waitForAttributeValues:@{ waitedPath : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) } }
                                                  timeout:60
                                                    queue:dispatch_get_main_queue()
                                               completion:^(NSError * _Nullable waitError) {
                                                   XCTAssertEqual(waitError.code, MTRErrorCodeCancelled);
                                                   [waiterCancelled fulfill];
                                               }];
    XCTAssertNotNil(waiter);

    NSUInteger changes = [device unitTestInterestedPathsChangedCount];
    NSUInteger idleChanges = [idleDevice unitTestInterestedPathsChangedCount];
    [controller removeDevice:device];
    [controller removeDevice:idleDevice];
    [self waitForExpectations:@[ waiterCancelled ] timeout:kTimeoutInSeconds];

    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    XCTAssertEqual([idleDevice unitTestInterestedPathsChangedCount], idleChanges);
}

// Tests that a registration leaves out the interested-paths key of any kind some delegate wants every path of.
- (void)test009_RegistrationOmitsKeyForEveryPath
{
    __auto_type * server = [[MTRInterestedPathsTestXPCServer alloc] init];
    NSDictionary * expectedAttributesOnlyNode = @{
        MTRDeviceControllerRegistrationNodeIDKey : @(kDeviceId1),
        MTRDeviceControllerRegistrationInterestedPathsForAttributesKey : @[ @(1) ],
    };
    NSDictionary * expectedEveryPathNode = @{
        MTRDeviceControllerRegistrationNodeIDKey : @(kDeviceId2),
    };
    XCTestExpectation * registrationReceived = [self expectationWithDescription:@"registration with both nodes received"];
    registrationReceived.assertForOverFulfill = NO;
    server.onControllerConfiguration = ^(NSDictionary * controllerState) {
        NSArray * nodes = controllerState[MTRDeviceControllerRegistrationNodeIDsKey];
        if ([nodes containsObject:expectedAttributesOnlyNode] && [nodes containsObject:expectedEveryPathNode]) {
            [registrationReceived fulfill];
        }
    };

    __auto_type * controller = [self createControllerWithPlainServer:server];
    __auto_type * attributesOnlyDevice = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * everyPathDevice = [MTRDevice deviceWithNodeID:@(kDeviceId2) controller:controller];
    __auto_type * attributesOnlyDelegate = [[MTRDeviceTestDelegate alloc] init];
    __auto_type * everyPathDelegate = [[MTRDeviceTestDelegate alloc] init];
    [attributesOnlyDevice addDelegate:attributesOnlyDelegate queue:dispatch_get_main_queue() interestedPathsForAttributes:@[ @(1) ] interestedPathsForEvents:nil];
    [everyPathDevice addDelegate:everyPathDelegate queue:dispatch_get_main_queue()];

    [self waitForExpectations:@[ registrationReceived ] timeout:kTimeoutInSeconds];

    server.onControllerConfiguration = nil;
    [attributesOnlyDevice removeDelegate:attributesOnlyDelegate];
    [everyPathDevice removeDelegate:everyPathDelegate];
    [controller shutdown];
}

// Tests that an MTRAttributeRequestPath joins the union as the narrowest equivalent path, stays a request path
// when its wildcard can't be expressed otherwise, and makes the union every path when every field is a wildcard.
- (void)test012_UnionCanonicalizesAttributeRequestPaths
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    __auto_type * wildcardEndpointPath = [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@(6) attributeID:@(0)];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device addDelegate:delegate
                               queue:dispatch_get_main_queue()
        interestedPathsForAttributes:@[
            wildcardEndpointPath,
            [MTRAttributeRequestPath requestPathWithEndpointID:@(1) clusterID:@(8) attributeID:@(0)],
            [MTRAttributeRequestPath requestPathWithEndpointID:@(2) clusterID:@(8) attributeID:nil],
            [MTRAttributeRequestPath requestPathWithEndpointID:@(3) clusterID:nil attributeID:nil],
        ]
            interestedPathsForEvents:@[]];

    NSArray * expectedUnion = @[
        @(3),
        [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(8)],
        [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(8) attributeID:@(0)],
        wildcardEndpointPath,
    ];
    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], expectedUnion);

    __auto_type * everyPathDelegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    everyPathDelegate.skipSetupSubscription = YES;
    [device addDelegate:everyPathDelegate
                               queue:dispatch_get_main_queue()
        interestedPathsForAttributes:@[ [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:nil attributeID:nil] ]
            interestedPathsForEvents:@[]];
    XCTAssertNil([device unionOfInterestedPathsForAttributes]);

    [device removeDelegate:everyPathDelegate];
    [device removeDelegate:delegate];
}

// Tests that an MTRAttributeRequestPath with a wildcard endpoint reaches the server as a dictionary without an endpoint ID.
- (void)test013_RegistrationEncodesAttributeRequestPathWildcards
{
    __auto_type * server = [[MTRInterestedPathsTestXPCServer alloc] init];
    NSDictionary * expectedNode = @{
        MTRDeviceControllerRegistrationNodeIDKey : @(kDeviceId1),
        MTRDeviceControllerRegistrationInterestedPathsForAttributesKey : @[ @{
            MTRDeviceControllerRegistrationInterestedPathClusterIDKey : @(6),
            MTRDeviceControllerRegistrationInterestedPathAttributeIDKey : @(0),
        } ],
        MTRDeviceControllerRegistrationInterestedPathsForEventsKey : @[],
    };
    XCTestExpectation * registrationReceived = [self expectationWithDescription:@"registration with wildcard endpoint received"];
    registrationReceived.assertForOverFulfill = NO;
    server.onControllerConfiguration = ^(NSDictionary * controllerState) {
        if ([controllerState[MTRDeviceControllerRegistrationNodeIDsKey] containsObject:expectedNode]) {
            [registrationReceived fulfill];
        }
    };

    __auto_type * controller = [self createControllerWithPlainServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    [device addDelegate:delegate
                               queue:dispatch_get_main_queue()
        interestedPathsForAttributes:@[ [MTRAttributeRequestPath requestPathWithEndpointID:nil clusterID:@(6) attributeID:@(0)] ]
            interestedPathsForEvents:@[]];

    [self waitForExpectations:@[ registrationReceived ] timeout:kTimeoutInSeconds];

    server.onControllerConfiguration = nil;
    [device removeDelegate:delegate];
    [controller shutdown];
}

// Tests that a subclass of a path class joins the union as that path class, and a path of the other leaf kind as its cluster path.
- (void)test010_UnionCanonicalizesPathSubclasses
{
    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    id clusterPath = MTRInterestedPathsTestPathAsSubclass([MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(11)], [MTRInterestedPathsTestClusterPath class]);
    id attributePath = MTRInterestedPathsTestPathAsSubclass([MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(22) attributeID:@(222)], [MTRInterestedPathsTestAttributePath class]);
    id eventPath = MTRInterestedPathsTestPathAsSubclass([MTREventPath eventPathWithEndpointID:@(4) clusterID:@(44) eventID:@(444)], [MTRInterestedPathsTestEventPath class]);
    XCTAssertTrue([clusterPath isMemberOfClass:[MTRInterestedPathsTestClusterPath class]]);
    XCTAssertTrue([attributePath isMemberOfClass:[MTRInterestedPathsTestAttributePath class]]);
    XCTAssertTrue([eventPath isMemberOfClass:[MTRInterestedPathsTestEventPath class]]);

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device addDelegate:delegate
                               queue:dispatch_get_main_queue()
        interestedPathsForAttributes:@[ attributePath, clusterPath, eventPath ]
            interestedPathsForEvents:@[ eventPath, clusterPath, attributePath ]];

    NSArray * expectedAttributes = @[
        [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(11)],
        [MTRClusterPath clusterPathWithEndpointID:@(4) clusterID:@(44)],
        [MTRAttributePath attributePathWithEndpointID:@(2) clusterID:@(22) attributeID:@(222)],
    ];
    NSArray * expectedEvents = @[
        [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(11)],
        [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(22)],
        [MTREventPath eventPathWithEndpointID:@(4) clusterID:@(44) eventID:@(444)],
    ];
    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], expectedAttributes);
    XCTAssertEqualObjects([device unionOfInterestedPathsForEvents], expectedEvents);

    [device removeDelegate:delegate];
}

// Tests that releasing a pending waiter cancels it and changes the interested paths exactly once, and releasing a cancelled waiter does not.
- (void)test011_ReleasedWaiterChangesInterestedPathsOnce
{
    XCTAssertFalse([MTRAttributeValueWaiter instancesRespondToSelector:NSSelectorFromString(@"setRegisteredWithDevice:")]);

    MTRDeviceController * controller = [self createControllerOnTestFabric];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device addDelegate:delegate queue:dispatch_get_main_queue() interestedPathsForAttributes:@[] interestedPathsForEvents:@[]];

    NSDictionary * expectedValue = @{ MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) };
    __auto_type * releasedPath = [MTRAttributePath attributePathWithEndpointID:@(3) clusterID:@(33) attributeID:@(333)];
    XCTestExpectation * releasedCompleted = [self expectationWithDescription:@"released waiter cancelled"];
    NSUInteger changes;
    @autoreleasepool {
        __auto_type * waiter = [device waitForAttributeValues:@{ releasedPath : expectedValue }
                                                      timeout:60
                                                        queue:dispatch_get_main_queue()
                                                   completion:^(NSError * _Nullable waitError) {
                                                       XCTAssertEqual(waitError.code, MTRErrorCodeCancelled);
                                                       [releasedCompleted fulfill];
                                                   }];
        XCTAssertTrue([[device unionOfInterestedPathsForAttributes] containsObject:releasedPath]);
        changes = [device unitTestInterestedPathsChangedCount];
        waiter = nil;
    }
    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], @[]);
    [self waitForExpectations:@[ releasedCompleted ] timeout:kTimeoutInSeconds];

    __auto_type * cancelledPath = [MTRAttributePath attributePathWithEndpointID:@(6) clusterID:@(66) attributeID:@(666)];
    @autoreleasepool {
        __auto_type * waiter = [device waitForAttributeValues:@{ cancelledPath : expectedValue }
                                                      timeout:60
                                                        queue:dispatch_get_main_queue()
                                                   completion:^(NSError * _Nullable waitError) {}];
        changes = [device unitTestInterestedPathsChangedCount];
        [waiter cancel];
        XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
        waiter = nil;
    }
    XCTAssertEqual([device unitTestInterestedPathsChangedCount], changes + 1);
    XCTAssertEqualObjects([device unionOfInterestedPathsForAttributes], @[]);

    [device removeDelegate:delegate];
}

@end

@interface MTRXPCValidationTestServer : NSObject <NSXPCListenerDelegate>
@property (nonatomic, readonly) NSXPCListener * listener;
@property (atomic, strong, nullable) id readAttributeReply;
@property (atomic, strong, nullable) id readAttributePathsReply;
@property (atomic, strong, nullable) id nodesWithStoredDataReply;
@property (atomic, strong, nullable) NSURL * downloadLogReplyURL;
@property (atomic, strong, nullable) NSError * downloadLogReplyError;
@property (atomic, strong, nullable) NSXPCConnection * clientConnection;
@property (atomic) NSUInteger invokeCount;
@end

@implementation MTRXPCValidationTestServer

- (instancetype)init
{
    if (self = [super init]) {
        _listener = [NSXPCListener anonymousListener];
        _listener.delegate = self;
        [_listener resume];
    }
    return self;
}

- (BOOL)listener:(NSXPCListener *)listener shouldAcceptNewConnection:(NSXPCConnection *)newConnection
{
    NSXPCInterface * exportedInterface = [NSXPCInterface interfaceWithProtocol:@protocol(MTRXPCServerProtocol)];
    SEL readAttributePaths = @selector(deviceController:nodeID:readAttributePaths:withReply:);
    NSSet * readClasses = [[exportedInterface classesForSelector:readAttributePaths argumentIndex:2 ofReply:NO] setByAddingObject:[MTRAttributeRequestPath class]];
    [exportedInterface setClasses:readClasses forSelector:readAttributePaths argumentIndex:2 ofReply:NO];
    SEL invoke = @selector(deviceController:nodeID:invokeCommandWithEndpointID:clusterID:commandID:commandFields:expectedValues:expectedValueInterval:timedInvokeTimeout:serverSideProcessingTimeout:completion:);
    NSSet * commandFieldsClasses = [NSSet setWithObjects:[NSDictionary class], [NSArray class], [NSString class], [NSNumber class], [NSData class], nil];
    [exportedInterface setClasses:commandFieldsClasses forSelector:invoke argumentIndex:5 ofReply:NO];

    newConnection.exportedInterface = exportedInterface;
    newConnection.exportedObject = self;
    newConnection.remoteObjectInterface = [NSXPCInterface interfaceWithProtocol:@protocol(MTRXPCClientProtocol)];
    self.clientConnection = newConnection;
    [newConnection activate];
    return YES;
}

- (id<MTRXPCClientProtocol>)client
{
    return [self.clientConnection remoteObjectProxy];
}

- (oneway void)deviceController:(NSUUID *)controller updateControllerConfiguration:(NSDictionary *)controllerState
{
}

- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID readAttributeWithEndpointID:(NSNumber *)endpointID clusterID:(NSNumber *)clusterID attributeID:(NSNumber *)attributeID params:(MTRReadParams * _Nullable)params withReply:(void (^)(NSDictionary<NSString *, id> * _Nullable))reply
{
    reply(self.readAttributeReply);
}

- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID readAttributePaths:(NSArray<MTRAttributeRequestPath *> *)attributePaths withReply:(void (^)(NSArray<NSDictionary<NSString *, id> *> *))reply
{
    reply(self.readAttributePathsReply);
}

- (oneway void)deviceController:(NSUUID *)controller getNodesWithStoredDataWithReply:(void (^)(NSArray<NSNumber *> *))reply
{
    reply(self.nodesWithStoredDataReply);
}

- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID invokeCommandWithEndpointID:(NSNumber *)endpointID clusterID:(NSNumber *)clusterID commandID:(NSNumber *)commandID commandFields:(id)commandFields expectedValues:(NSArray<NSDictionary<NSString *, id> *> * _Nullable)expectedValues expectedValueInterval:(NSNumber * _Nullable)expectedValueInterval timedInvokeTimeout:(NSNumber * _Nullable)timeout serverSideProcessingTimeout:(NSNumber * _Nullable)serverSideProcessingTimeout completion:(MTRDeviceResponseHandler)completion
{
    @synchronized(self) {
        self.invokeCount += 1;
    }
    completion(@[ @{ MTRCommandPathKey : [MTRCommandPath commandPathWithEndpointID:endpointID clusterID:clusterID commandID:commandID] } ], nil);
}

- (oneway void)deviceController:(NSUUID *)controller nodeID:(NSNumber *)nodeID downloadLogOfType:(MTRDiagnosticLogType)type timeout:(NSTimeInterval)timeout completion:(void (^)(NSURL * _Nullable url, NSError * _Nullable error))completion
{
    completion(self.downloadLogReplyURL, self.downloadLogReplyError);
}

@end

@interface MTRXPCValidationTestControllerDelegate : NSObject <MTRDeviceControllerDelegate>
@property (atomic) NSUInteger devicesChangedCount;
@end

@implementation MTRXPCValidationTestControllerDelegate

- (void)devicesChangedForController:(MTRDeviceController *)controller
{
    self.devicesChangedCount += 1;
}

@end

@interface MTRDeviceXPCValidationTests : MTRTestCase
@end

@implementation MTRDeviceXPCValidationTests {
    BOOL _localTestStorageEnabledBeforeTest;
}

- (void)setUp
{
    [super setUp];
    _localTestStorageEnabledBeforeTest = MTRDeviceControllerLocalTestStorage.localTestStorageEnabled;
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = NO;
}

- (void)tearDown
{
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = _localTestStorageEnabledBeforeTest;
    [super tearDown];
}

- (MTRDeviceController *)createControllerWithServer:(MTRXPCValidationTestServer *)server
{
    NSXPCListenerEndpoint * endpoint = server.listener.endpoint;
    __auto_type * parameters = [[MTRXPCDeviceControllerParameters alloc] initWithXPCConnectionBlock:^NSXPCConnection * {
        return [[NSXPCConnection alloc] initWithListenerEndpoint:endpoint];
    } uniqueIdentifier:[NSUUID UUID]];
    NSError * error;
    __auto_type * controller = [[MTRDeviceController alloc] initWithParameters:parameters error:&error];
    XCTAssertNotNil(controller, @"%@", error);
    return controller;
}

- (void)test001_ReadAttributePathsDropsMalformedReply
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * path = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(0)];
    __auto_type * requestPaths = @[ [MTRAttributeRequestPath requestPathWithEndpointID:@(1) clusterID:@(6) attributeID:@(0)] ];

    NSArray * validReply = @[ @{ MTRAttributePathKey : path, MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES), MTRDataVersionKey : @(5) } } ];
    server.readAttributePathsReply = validReply;
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], validReply);

    server.readAttributePathsReply = nil;
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    server.readAttributePathsReply = @[ @"not a response-value" ];
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : path, MTRDataKey : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @"not a number" } } ];
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : @"not a path", MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) } } ];
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : path, MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES), MTRDataVersionKey : @"not a number" } } ];
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : path, MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) }, MTRPreviousDataKey : @"not a data-value" } ];
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : path, MTRErrorKey : [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeGeneralError userInfo:nil] } ];
    XCTAssertEqualObjects([device readAttributePaths:requestPaths], @[]);

    [controller shutdown];
}

- (void)test002_WaitForAttributeValuesSurvivesMalformedReadReply
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * path = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(0)];
    NSDictionary * expectedValues = @{ path : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) } };

    for (id malformedEntry in @[ @"not a response-value", @{ MTRAttributePathKey : path, MTRDataKey : @"not a data-value" } ]) {
        server.readAttributePathsReply = @[ malformedEntry ];
        XCTestExpectation * cancelled = [self expectationWithDescription:[NSString stringWithFormat:@"waiter for %@ cancelled", malformedEntry]];
        __auto_type * waiter = [device waitForAttributeValues:expectedValues
                                                      timeout:60
                                                        queue:dispatch_get_main_queue()
                                                   completion:^(NSError * _Nullable error) {
                                                       XCTAssertEqual(error.code, MTRErrorCodeCancelled);
                                                       [cancelled fulfill];
                                                   }];
        XCTAssertNotNil(waiter);
        [waiter cancel];
        [self waitForExpectations:@[ cancelled ] timeout:kTimeoutInSeconds];
    }

    [controller shutdown];
}

- (void)test003_DescriptorClustersSurvivesMalformedReadReply
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * path = [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributePartsListID)];
    NSDictionary * validValue = @{ MTRTypeKey : MTRArrayValueType, MTRValueKey : @[] };

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : path, MTRDataKey : validValue } ];
    XCTAssertEqualObjects([device descriptorClusters], @{ path : validValue });

    server.readAttributePathsReply = @[ @{ MTRAttributePathKey : path, MTRDataKey : @ { MTRTypeKey : MTRArrayValueType, MTRValueKey : @"not an array" } } ];
    XCTAssertEqualObjects([device descriptorClusters], @{});

    server.readAttributePathsReply = @[ @"not a response-value", @{ MTRAttributePathKey : path, MTRDataKey : validValue } ];
    XCTAssertEqualObjects([device descriptorClusters], @{});

    [controller shutdown];
}

- (void)test004_ReadAttributeDropsMalformedReply
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];

    NSDictionary * validReply = @{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(5), MTRDataVersionKey : @(7) };
    server.readAttributeReply = validReply;
    XCTAssertEqualObjects([device readAttributeWithEndpointID:@(1) clusterID:@(6) attributeID:@(0) params:nil], validReply);

    server.readAttributeReply = nil;
    XCTAssertNil([device readAttributeWithEndpointID:@(1) clusterID:@(6) attributeID:@(0) params:nil]);

    server.readAttributeReply = @{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @"not a number" };
    XCTAssertNil([device readAttributeWithEndpointID:@(1) clusterID:@(6) attributeID:@(0) params:nil]);

    server.readAttributeReply = @{ MTRValueKey : @(5) };
    XCTAssertNil([device readAttributeWithEndpointID:@(1) clusterID:@(6) attributeID:@(0) params:nil]);

    server.readAttributeReply = @{ MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(5), MTRDataVersionKey : @"not a number" };
    XCTAssertNil([device readAttributeWithEndpointID:@(1) clusterID:@(6) attributeID:@(0) params:nil]);

    [controller shutdown];
}

- (void)test005_NodesWithStoredDataDropsMalformedReply
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];

    server.nodesWithStoredDataReply = @[ @(kDeviceId1), @(kDeviceId2) ];
    XCTAssertEqualObjects(controller.nodesWithStoredData, (@[ @(kDeviceId1), @(kDeviceId2) ]));

    server.nodesWithStoredDataReply = nil;
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);

    server.nodesWithStoredDataReply = @[ @(kDeviceId1), @"not a node ID" ];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);

    [controller shutdown];
}

- (void)_sendEveryDeviceCallbackForNodeID:(NSNumber * _Nullable)nodeID toClientOf:(MTRXPCValidationTestServer *)server
{
    id<MTRXPCClientProtocol> client = [server client];
    [client device:nodeID stateChanged:MTRDeviceStateReachable];
    [client device:nodeID receivedAttributeReport:@[]];
    [client device:nodeID receivedEventReport:@[]];
    [client deviceBecameActive:nodeID];
    [client deviceCachePrimed:nodeID];
    [client deviceConfigurationChanged:nodeID];
    [client device:nodeID internalStateUpdated:@{}];
}

- (void)_waitForConnectionToServer:(MTRXPCValidationTestServer *)server
{
    XCTestExpectation * connected = [self expectationForPredicate:[NSPredicate predicateWithBlock:^BOOL(id evaluatedObject, NSDictionary * bindings) {
        return server.clientConnection != nil;
    }]
                                              evaluatedWithObject:server
                                                          handler:nil];
    [self waitForExpectations:@[ connected ] timeout:kTimeoutInSeconds];
}

- (void)_checkDeviceCallbacksForNodeID:(NSNumber * _Nullable)nodeID
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    [device addDelegate:delegate queue:dispatch_get_main_queue()];
    [self _waitForConnectionToServer:server];

    __auto_type * controllerDelegate = [[MTRXPCValidationTestControllerDelegate alloc] init];
    [controller addDeviceControllerDelegate:controllerDelegate queue:dispatch_get_main_queue()];

    [self _sendEveryDeviceCallbackForNodeID:nodeID toClientOf:server];

    XCTestExpectation * knownDeviceNotified = [self expectationWithDescription:@"callback for known device delivered after the others"];
    delegate.onDeviceConfigurationChanged = ^{
        [knownDeviceNotified fulfill];
    };
    [[server client] deviceConfigurationChanged:@(kDeviceId1)];
    [self waitForExpectations:@[ knownDeviceNotified ] timeout:kTimeoutInSeconds];

    // A device created for any of the callbacks above would have fired devicesChangedForController:.
    XCTAssertEqual(controllerDelegate.devicesChangedCount, 0);

    [device removeDelegate:delegate];
    [controller shutdown];
}

- (void)test006_DeviceCallbacksIgnoreNilNodeID
{
    [self _checkDeviceCallbacksForNodeID:nil];
}

- (void)test007_DeviceCallbacksDoNotCreateDevices
{
    [self _checkDeviceCallbacksForNodeID:@(kDeviceId2)];
}

- (void)test008_DownloadLogValidatesReply
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * fileManager = [NSFileManager defaultManager];
    NSMutableArray<NSString *> * tempPaths = [NSMutableArray array];
    [self addTeardownBlock:^{
        for (NSString * path in tempPaths) {
            [fileManager removeItemAtPath:path error:nil];
        }
    }];

    server.downloadLogReplyURL = nil;
    XCTestExpectation * noURLOrError = [self expectationWithDescription:@"reply with neither URL nor error"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertNil(url);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeGeneralError);
        [noURLOrError fulfill];
    }];
    [self waitForExpectations:@[ noURLOrError ] timeout:kTimeoutInSeconds];

    NSString * nonFilePath = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
    [tempPaths addObject:nonFilePath];
    XCTAssertTrue([fileManager createFileAtPath:nonFilePath contents:[NSData data] attributes:nil]);
    __auto_type * components = [[NSURLComponents alloc] init];
    components.scheme = @"https";
    components.host = @"example.com";
    components.path = nonFilePath;
    NSURL * nonFileURL = components.URL;
    XCTAssertNotNil(nonFileURL);
    XCTAssertFalse(nonFileURL.isFileURL);
    server.downloadLogReplyURL = nonFileURL;
    XCTestExpectation * nonFileURLRejected = [self expectationWithDescription:@"non-file URL rejected"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertNil(url);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeGeneralError);
        [nonFileURLRejected fulfill];
    }];
    [self waitForExpectations:@[ nonFileURLRejected ] timeout:kTimeoutInSeconds];
    // The client deletes a file URL's file right after the completion; a non-file URL's path must be left alone.
    XCTAssertTrue([fileManager fileExistsAtPath:nonFilePath]);

    server.downloadLogReplyError = [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeTimeout userInfo:nil];
    XCTestExpectation * nonFileURLWithErrorRejected = [self expectationWithDescription:@"non-file URL with error rejected"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertNil(url);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeTimeout);
        [nonFileURLWithErrorRejected fulfill];
    }];
    [self waitForExpectations:@[ nonFileURLWithErrorRejected ] timeout:kTimeoutInSeconds];
    XCTAssertTrue([fileManager fileExistsAtPath:nonFilePath]);
    server.downloadLogReplyError = nil;

    NSString * filePath = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
    [tempPaths addObject:filePath];
    XCTAssertTrue([fileManager createFileAtPath:filePath contents:[NSData data] attributes:nil]);
    NSURL * fileURL = [NSURL fileURLWithPath:filePath];
    server.downloadLogReplyURL = fileURL;
    XCTestExpectation * fileURLDelivered = [self expectationWithDescription:@"file URL delivered"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertEqualObjects(url, fileURL);
        XCTAssertNil(error);
        XCTAssertTrue([fileManager fileExistsAtPath:filePath]);
        [fileURLDelivered fulfill];
    }];
    [self waitForExpectations:@[ fileURLDelivered ] timeout:kTimeoutInSeconds];
    XCTAssertFalse([fileManager fileExistsAtPath:filePath]);

    NSString * filePathWithError = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
    [tempPaths addObject:filePathWithError];
    XCTAssertTrue([fileManager createFileAtPath:filePathWithError contents:[NSData data] attributes:nil]);
    NSURL * fileURLWithError = [NSURL fileURLWithPath:filePathWithError];
    server.downloadLogReplyURL = fileURLWithError;
    server.downloadLogReplyError = [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeTimeout userInfo:nil];
    XCTestExpectation * fileURLWithErrorDelivered = [self expectationWithDescription:@"file URL with error delivered"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertEqualObjects(url, fileURLWithError);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeTimeout);
        [fileURLWithErrorDelivered fulfill];
    }];
    [self waitForExpectations:@[ fileURLWithErrorDelivered ] timeout:kTimeoutInSeconds];
    XCTAssertFalse([fileManager fileExistsAtPath:filePathWithError]);
    server.downloadLogReplyError = nil;

    NSString * upperFilePath = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
    [tempPaths addObject:upperFilePath];
    XCTAssertTrue([fileManager createFileAtPath:upperFilePath contents:[NSData data] attributes:nil]);
    __auto_type * upperFileComponents = [[NSURLComponents alloc] init];
    upperFileComponents.scheme = @"FILE";
    upperFileComponents.path = upperFilePath;
    NSURL * upperFileURL = upperFileComponents.URL;
    XCTAssertEqualObjects(upperFileURL.scheme, @"FILE");
    XCTAssertTrue(upperFileURL.isFileURL);
    server.downloadLogReplyURL = upperFileURL;
    XCTestExpectation * upperFileURLDelivered = [self expectationWithDescription:@"FILE URL delivered"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertEqualObjects(url, upperFileURL);
        XCTAssertNil(error);
        [upperFileURLDelivered fulfill];
    }];
    [self waitForExpectations:@[ upperFileURLDelivered ] timeout:kTimeoutInSeconds];
    XCTAssertFalse([fileManager fileExistsAtPath:upperFilePath]);

    NSString * untouchedPath = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
    [tempPaths addObject:untouchedPath];
    XCTAssertTrue([fileManager createFileAtPath:untouchedPath contents:[NSData data] attributes:nil]);
    server.downloadLogReplyURL = nil;
    server.downloadLogReplyError = [NSError errorWithDomain:MTRErrorDomain code:MTRErrorCodeTimeout userInfo:nil];
    XCTestExpectation * errorOnlyDelivered = [self expectationWithDescription:@"error without URL delivered"];
    [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
        XCTAssertNil(url);
        XCTAssertEqualObjects(error.domain, MTRErrorDomain);
        XCTAssertEqual(error.code, MTRErrorCodeTimeout);
        [errorOnlyDelivered fulfill];
    }];
    [self waitForExpectations:@[ errorOnlyDelivered ] timeout:kTimeoutInSeconds];
    XCTAssertTrue([fileManager fileExistsAtPath:untouchedPath]);
    server.downloadLogReplyError = nil;

    for (NSString * scheme in @[ @"http", @"HTTPS", @"data", @"custom-scheme" ]) {
        NSString * otherPath = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
        [tempPaths addObject:otherPath];
        XCTAssertTrue([fileManager createFileAtPath:otherPath contents:[NSData data] attributes:nil]);
        __auto_type * otherComponents = [[NSURLComponents alloc] init];
        otherComponents.scheme = scheme;
        otherComponents.path = otherPath;
        NSURL * otherURL = otherComponents.URL;
        XCTAssertNotNil(otherURL, @"%@", scheme);
        XCTAssertFalse(otherURL.isFileURL, @"%@", scheme);
        server.downloadLogReplyURL = otherURL;
        XCTestExpectation * otherSchemeRejected = [self expectationWithDescription:scheme];
        [device downloadLogOfType:MTRDiagnosticLogTypeEndUserSupport timeout:10 queue:dispatch_get_main_queue() completion:^(NSURL * _Nullable url, NSError * _Nullable error) {
            XCTAssertNil(url, @"%@", scheme);
            XCTAssertEqualObjects(error.domain, MTRErrorDomain, @"%@", scheme);
            XCTAssertEqual(error.code, MTRErrorCodeGeneralError, @"%@", scheme);
            [otherSchemeRejected fulfill];
        }];
        [self waitForExpectations:@[ otherSchemeRejected ] timeout:kTimeoutInSeconds];
        XCTAssertTrue([fileManager fileExistsAtPath:otherPath], @"%@", scheme);
    }

    [controller shutdown];
}

- (void)test009_ControllerConfigurationIgnoresNonDictionary
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    [self _waitForConnectionToServer:server];

    for (id configuration in @[ @[ @"not a dictionary" ], @"not a dictionary", @(1) ]) {
        [[server client] controller:controller.uniqueIdentifier controllerConfigurationUpdated:configuration];
    }
    [[server client] controller:controller.uniqueIdentifier controllerConfigurationUpdated:@{
        MTRDeviceControllerRegistrationControllerContextKey : @ { MTRDeviceControllerRegistrationControllerNodeIDKey : @(kDeviceId2) },
    }];

    XCTestExpectation * configured = [self expectationForPredicate:[NSPredicate predicateWithBlock:^BOOL(id evaluatedObject, NSDictionary * bindings) {
        return [controller.controllerNodeID isEqual:@(kDeviceId2)];
    }]
                                               evaluatedWithObject:controller
                                                           handler:nil];
    [self waitForExpectations:@[ configured ] timeout:kTimeoutInSeconds];

    [controller shutdown];
}

- (void)test010_AttributeReportChecksDataVersionAndPreviousValue
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    [device addDelegate:delegate queue:dispatch_get_main_queue()];
    [self _waitForConnectionToServer:server];

    __auto_type * path = [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(0)];
    NSDictionary * value = @{ MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES), MTRDataVersionKey : @(5) };
    NSDictionary * previousValue = @{ MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(NO), MTRDataVersionKey : @(4) };
    NSArray * validReport = @[ @{ MTRAttributePathKey : path, MTRDataKey : value, MTRPreviousDataKey : previousValue } ];

    NSMutableArray * receivedReports = [NSMutableArray array];
    XCTestExpectation * validReportReceived = [self expectationWithDescription:@"valid report received after the others"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * report) {
        [receivedReports addObject:report];
        if ([report isEqual:validReport]) {
            [validReportReceived fulfill];
        }
    };

    id<MTRXPCClientProtocol> client = [server client];
    [client device:@(kDeviceId1) receivedAttributeReport:@[ @{ MTRAttributePathKey : path, MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES), MTRDataVersionKey : @"5" } } ]];
    [client device:@(kDeviceId1) receivedAttributeReport:@[ @{ MTRAttributePathKey : path, MTRDataKey : value, MTRPreviousDataKey : @"not a data-value" } ]];
    [client device:@(kDeviceId1) receivedAttributeReport:@[ @{ MTRAttributePathKey : path, MTRDataKey : value, MTRPreviousDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(NO), MTRDataVersionKey : @"4" } } ]];
    [client device:@(kDeviceId1) receivedAttributeReport:validReport];
    [self waitForExpectations:@[ validReportReceived ] timeout:kTimeoutInSeconds];

    XCTAssertEqualObjects(receivedReports, @[ validReport ]);

    [device removeDelegate:delegate];
    [controller shutdown];
}

- (void)test011_ObjectIsArrayOfClass
{
    XCTAssertTrue(MTRObjectIsArrayOfClass(@[], NSNumber.class));
    XCTAssertTrue(MTRObjectIsArrayOfClass(@[ @(1), @(YES) ], NSNumber.class));
    XCTAssertFalse(MTRObjectIsArrayOfClass(nil, NSNumber.class));
    XCTAssertFalse(MTRObjectIsArrayOfClass(@(1), NSNumber.class));
    XCTAssertFalse(MTRObjectIsArrayOfClass(@{}, NSNumber.class));
    XCTAssertFalse(MTRObjectIsArrayOfClass(@[ @(1), @"2" ], NSNumber.class));
    XCTAssertFalse(MTRObjectIsArrayOfClass(@[ NSNull.null ], NSNumber.class));
}

- (void)test012_ControllerConfigurationForAnotherControllerIgnored
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    [self _waitForConnectionToServer:server];

    NSDictionary * otherConfiguration = @{
        MTRDeviceControllerRegistrationControllerContextKey : @ {
            MTRDeviceControllerRegistrationControllerNodeIDKey : @(kDeviceId1),
            MTRDeviceControllerRegistrationControllerCompressedFabricIDKey : @(1234),
        },
    };
    NSUUID * noController = nil;
    [[server client] controller:[NSUUID UUID] controllerConfigurationUpdated:otherConfiguration];
    [[server client] controller:noController controllerConfigurationUpdated:otherConfiguration];
    [[server client] controller:controller.uniqueIdentifier controllerConfigurationUpdated:@{
        MTRDeviceControllerRegistrationControllerContextKey : @ { MTRDeviceControllerRegistrationControllerNodeIDKey : @(kDeviceId2) },
    }];

    XCTestExpectation * configured = [self expectationForPredicate:[NSPredicate predicateWithBlock:^BOOL(id evaluatedObject, NSDictionary * bindings) {
        return [controller.controllerNodeID isEqual:@(kDeviceId2)];
    }]
                                               evaluatedWithObject:controller
                                                           handler:nil];
    [self waitForExpectations:@[ configured ] timeout:kTimeoutInSeconds];

    // Messages on one connection are handled in order, so the two configurations for other controllers came first.
    XCTAssertNil(controller.compressedFabricID);

    [controller shutdown];
}

- (void)test013_ReceivedReportsLogCountsNotValuesAtDefault
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    [device addDelegate:delegate queue:dispatch_get_main_queue()];
    [self _waitForConnectionToServer:server];

    __block os_unfair_lock linesLock = OS_UNFAIR_LOCK_INIT;
    NSMutableArray<NSString *> * defaultLines = [NSMutableArray array];
    NSMutableArray<NSString *> * detailLines = [NSMutableArray array];
    MTRSetLogCallback(MTRLogTypeDetail, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        os_unfair_lock_lock(&linesLock);
        [(type == MTRLogTypeDetail ? detailLines : defaultLines) addObject:message];
        os_unfair_lock_unlock(&linesLock);
    });
    [self addTeardownBlock:^{
        MTRSetLogCallback(MTRLogTypeError, nil);
    }];

    NSString * attributeToken = [NSString stringWithFormat:@"xa%09u", arc4random_uniform(1000000000)];
    NSString * eventToken = [NSString stringWithFormat:@"xe%09u", arc4random_uniform(1000000000)];
    NSArray * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) attributeID:@(MTRAttributeIDTypeClusterUnitTestingAttributeCharStringID)],
        MTRDataKey : @ { MTRTypeKey : MTRUTF8StringValueType, MTRValueKey : attributeToken },
    } ];
    NSArray * eventReport = @[ @{
        MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) eventID:@(MTREventIDTypeClusterUnitTestingEventTestEventID)],
        MTRDataKey : @ { MTRTypeKey : MTRUTF8StringValueType, MTRValueKey : eventToken },
        MTREventIsHistoricalKey : @(NO),
        MTREventNumberKey : @(1),
        MTREventPriorityKey : @(MTREventPriorityInfo),
        MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
        MTREventTimestampDateKey : [NSDate date],
    } ];

    XCTestExpectation * attributeReceived = [self expectationWithDescription:@"attribute report delivered"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * report) {
        [attributeReceived fulfill];
    };
    XCTestExpectation * eventReceived = [self expectationWithDescription:@"event report delivered"];
    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * report) {
        [eventReceived fulfill];
    };
    id<MTRXPCClientProtocol> client = [server client];
    [client device:@(kDeviceId1) receivedAttributeReport:attributeReport];
    [client device:@(kDeviceId1) receivedEventReport:eventReport];
    [self waitForExpectations:@[ attributeReceived, eventReceived ] timeout:kTimeoutInSeconds];

    os_unfair_lock_lock(&linesLock);
    NSArray<NSString *> * defaultSnapshot = [defaultLines copy];
    NSArray<NSString *> * detailSnapshot = [detailLines copy];
    os_unfair_lock_unlock(&linesLock);
    NSPredicate * withAttributeToken = [NSPredicate predicateWithFormat:@"SELF CONTAINS %@", attributeToken];
    NSPredicate * withEventToken = [NSPredicate predicateWithFormat:@"SELF CONTAINS %@", eventToken];
    XCTAssertEqual([defaultSnapshot filteredArrayUsingPredicate:withAttributeToken].count, 0);
    XCTAssertEqual([defaultSnapshot filteredArrayUsingPredicate:withEventToken].count, 0);
    // MTRDeviceController_XPC logs only the counts, at any level.  The values are logged by the
    // MTRDevice_Concrete in the process on the other end of the XPC connection, which
    // MTRXPCValidationTestServer stands in for here.
    XCTAssertEqual([detailSnapshot filteredArrayUsingPredicate:withAttributeToken].count, 0);
    XCTAssertEqual([detailSnapshot filteredArrayUsingPredicate:withEventToken].count, 0);
    NSPredicate * attributeCountLine = [NSPredicate predicateWithFormat:@"SELF MATCHES %@", @"Received device: 305414945 receivedAttributeReport: \\(0x[0-9a-f]+\\) with 1 attributes, found device: .*"];
    NSPredicate * eventCountLine = [NSPredicate predicateWithFormat:@"SELF MATCHES %@", @"Received device: 305414945 receivedEventReport: \\(0x[0-9a-f]+\\) with 1 events, found device: .*"];
    XCTAssertEqual([defaultSnapshot filteredArrayUsingPredicate:attributeCountLine].count, 1);
    XCTAssertEqual([defaultSnapshot filteredArrayUsingPredicate:eventCountLine].count, 1);

    [device removeDelegate:delegate];
    [controller shutdown];
}

- (void)test014_ReceivedReportsIgnoreNonArray
{
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    [device addDelegate:delegate queue:dispatch_get_main_queue()];
    [self _waitForConnectionToServer:server];

    NSArray * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(0)],
        MTRDataKey : @ { MTRTypeKey : MTRBooleanValueType, MTRValueKey : @(YES) },
    } ];
    NSArray * eventReport = @[ @{
        MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(MTRClusterIDTypeUnitTestingID) eventID:@(MTREventIDTypeClusterUnitTestingEventTestEventID)],
        MTRDataKey : @ { MTRTypeKey : MTRStructureValueType, MTRValueKey : @[] },
        MTREventIsHistoricalKey : @(NO),
        MTREventNumberKey : @(1),
        MTREventPriorityKey : @(MTREventPriorityInfo),
        MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
        MTREventTimestampDateKey : [NSDate date],
    } ];

    NSMutableArray * receivedAttributeReports = [NSMutableArray array];
    XCTestExpectation * attributeReceived = [self expectationWithDescription:@"valid attribute report delivered after the others"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * report) {
        [receivedAttributeReports addObject:report];
        [attributeReceived fulfill];
    };
    NSMutableArray * receivedEventReports = [NSMutableArray array];
    XCTestExpectation * eventReceived = [self expectationWithDescription:@"valid event report delivered after the others"];
    delegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * report) {
        [receivedEventReports addObject:report];
        [eventReceived fulfill];
    };

    // The class allowlist for these arguments admits these classes, so the process on the other end of the
    // XPC connection, here MTRXPCValidationTestServer, can send them in place of an array.
    id<MTRXPCClientProtocol> client = [server client];
    for (id notAnArray in @[ @(1), @"not an array", [NSData data], @{} ]) {
        [client device:@(kDeviceId1) receivedAttributeReport:notAnArray];
        [client device:@(kDeviceId1) receivedEventReport:notAnArray];
    }
    [client device:@(kDeviceId1) receivedAttributeReport:attributeReport];
    [client device:@(kDeviceId1) receivedEventReport:eventReport];
    [self waitForExpectations:@[ attributeReceived, eventReceived ] timeout:kTimeoutInSeconds];

    // Messages on one connection are handled in order, so the malformed ones were handled first.
    XCTAssertEqualObjects(receivedAttributeReports, @[ attributeReport ]);
    XCTAssertEqualObjects(receivedEventReports, @[ eventReport ]);

    [device removeDelegate:delegate];
    [controller shutdown];
}

- (void)_invokeOnXPCDevice:(MTRDevice *)device token:(MTRUserInvokeToken *)token results:(NSMutableArray<NSString *> *)results done:(XCTestExpectation *)done
{
    [device invokeCommandWithEndpointID:@(1)
                              clusterID:@(MTRClusterIDTypeUnitTestingID)
                              commandID:@(MTRCommandIDTypeClusterUnitTestingCommandTestID)
                          commandFields:@{ MTRTypeKey : MTRStructureValueType, MTRValueKey : @[] }
                         expectedValues:nil
                  expectedValueInterval:nil
                     timedInvokeTimeout:nil
                        userInvokeToken:token
                                  queue:dispatch_get_main_queue()
                             completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                                 [results addObject:error ? [NSString stringWithFormat:@"%@ %ld", error.domain, (long) error.code] : @"success"];
                                 [done fulfill];
                             }];
}

- (void)test015_UserInvokeTokenOnXPCDeviceCannotCancelOnceInvoked
{
    // An XPC device sends a user command with no queue to cancel it from, so once the command is made its token's
    // cancel returns NO, and the command goes ahead.
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];
    NSMutableArray<NSString *> * results = [NSMutableArray array];
    XCTestExpectation * invokeDone = [self expectationWithDescription:@"Invoke done"];

    [self _invokeOnXPCDevice:device token:token results:results done:invokeDone];
    XCTAssertFalse([token cancel], @"an XPC device's user command cannot be cancelled once it is made");
    [self waitForExpectations:@[ invokeDone ] timeout:kTimeoutInSeconds];

    XCTAssertEqualObjects(results, @[ @"success" ]);
    XCTAssertEqual(server.invokeCount, 1u);
    [controller shutdown];
}

- (void)test016_UserInvokeTokenCancelledBeforeXPCInvokeNeverSends
{
    // A token cancelled before its command is made returned YES ("never sent"), so an XPC device does not send the
    // command: it completes once, with a cancelled error.
    __auto_type * server = [[MTRXPCValidationTestServer alloc] init];
    __auto_type * controller = [self createControllerWithServer:server];
    __auto_type * device = [MTRDevice deviceWithNodeID:@(kDeviceId1) controller:controller];
    MTRUserInvokeToken * token = [[MTRUserInvokeToken alloc] initWithTimeout:nil];
    XCTAssertTrue([token cancel]);
    NSMutableArray<NSString *> * results = [NSMutableArray array];
    XCTestExpectation * invokeDone = [self expectationWithDescription:@"Invoke done"];

    [self _invokeOnXPCDevice:device token:token results:results done:invokeDone];
    [self waitForExpectations:@[ invokeDone ] timeout:kTimeoutInSeconds];
    XCTestExpectation * settle = [[XCTestExpectation alloc] initWithDescription:@"Nothing more arrives"];
    settle.inverted = YES;
    [self waitForExpectations:@[ settle ] timeout:1];

    XCTAssertEqualObjects(results, (@[ [NSString stringWithFormat:@"%@ %ld", MTRErrorDomain, (long) MTRErrorCodeCancelled] ]));
    XCTAssertEqual(server.invokeCount, 0u);
    XCTAssertFalse([token cancel]);
    [controller shutdown];
}

@end
