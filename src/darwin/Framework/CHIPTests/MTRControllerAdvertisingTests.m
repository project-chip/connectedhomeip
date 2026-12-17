/*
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

#import <Matter/Matter.h>

// system dependencies
#import <XCTest/XCTest.h>
#import <dns_sd.h>

#import "MTRFabricInfoChecker.h"
#import "MTRTestDeclarations.h"
#import "MTRTestKeys.h"
#import "MTRTestPerControllerStorage.h"

static const uint16_t kTestVendorId = 0xFFF1u;
static const uint16_t kTimeoutInSeconds = 3;

static NSString * NodeIDAsString(NSNumber * nodeID) { return [NSString stringWithFormat:@"%016llX", nodeID.unsignedLongLongValue]; }

// Whether the name has the operational instance name form: 16 uppercase hex
// digits of compressed fabric id, a dash, and 16 uppercase hex digits of node id.
static BOOL IsOperationalInstanceName(const char * name)
{
    if (strlen(name) != 33) {
        return NO;
    }
    for (size_t i = 0; i < 33; ++i) {
        char c = name[i];
        BOOL valid = (i == 16) ? (c == '-') : ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'));
        if (!valid) {
            return NO;
        }
    }
    return YES;
}

@interface MTRControllerAdvertisingTestsOperationalBrowser : NSObject
@property NSSet<NSString *> * discoveredNodes;

- (instancetype)initWithExpectation:(XCTestExpectation *)expectation nodeIDToExpect:(NSNumber *)nodeIDToExpect;
- (void)discoveredNodeID:(NSString *)nodeID onCompressedFabricID:(NSString *)compressedFabricID;
- (void)stop;
@end

static void OnBrowse(DNSServiceRef aServiceRef, DNSServiceFlags aFlags, uint32_t aInterfaceId, DNSServiceErrorType aError,
    const char * aName, const char * aType, const char * aDomain, void * aContext)
{
    XCTAssertTrue(aError == kDNSServiceErr_NoError);

    if (!(aFlags & kDNSServiceFlagsAdd)) {
        return;
    }

    // Other nodes on the network can advertise _matter._tcp instances too; skip
    // any name that is not in the operational form instead of failing the test.
    if (!IsOperationalInstanceName(aName)) {
        return;
    }

    NSString * compressedFabricID = [[NSString alloc] initWithBytes:aName length:16 encoding:NSUTF8StringEncoding];
    NSString * nodeID = [[NSString alloc] initWithBytes:aName + 17 length:16 encoding:NSUTF8StringEncoding];

    __auto_type * self = (__bridge MTRControllerAdvertisingTestsOperationalBrowser *) aContext;
    [self discoveredNodeID:nodeID onCompressedFabricID:compressedFabricID];
}

static const char kLocalDot[] = "local.";
static const char kOperationalType[] = "_matter._tcp";
static const DNSServiceFlags kBrowseFlags = 0;

@implementation MTRControllerAdvertisingTestsOperationalBrowser {
    DNSServiceRef _browseRef;
    // Key is compressed fabric id, value is the set of discovered node IDs.
    NSMutableDictionary<NSString *, NSMutableSet<NSString *> *> * _allDiscoveredNodes;

    XCTestExpectation * _expectation;
    NSString * _nodeIDToExpect;
}

- (instancetype)initWithExpectation:(XCTestExpectation *)expectation nodeIDToExpect:(NSNumber *)nodeIDToExpect
{
    XCTAssertNotNil([super init]);

    _allDiscoveredNodes = [[NSMutableDictionary alloc] init];
    _expectation = expectation;
    _nodeIDToExpect = NodeIDAsString(nodeIDToExpect);

    __auto_type err = DNSServiceBrowse(
        &_browseRef, kBrowseFlags, kDNSServiceInterfaceIndexAny, kOperationalType, kLocalDot, OnBrowse, (__bridge void *) self);
    XCTAssertTrue(err == kDNSServiceErr_NoError);

    err = DNSServiceSetDispatchQueue(_browseRef, dispatch_get_main_queue());
    XCTAssertTrue(err == kDNSServiceErr_NoError);

    return self;
}

- (void)discoveredNodeID:(NSString *)nodeID onCompressedFabricID:(NSString *)compressedFabricID
{
    if (_allDiscoveredNodes[compressedFabricID] == nil) {
        _allDiscoveredNodes[compressedFabricID] = [[NSMutableSet alloc] init];
    }
    [_allDiscoveredNodes[compressedFabricID] addObject:nodeID];

    // It would be nice to check the compressedFabricID, but computing the right
    // expected value for it is a pain.
    if ([nodeID isEqualToString:_nodeIDToExpect]) {
        _discoveredNodes = [NSSet setWithSet:_allDiscoveredNodes[compressedFabricID]];
        // Stop our browse so we get no more notifications.
        [self stop];
        [_expectation fulfill];
    }
}

- (void)stop
{
    if (_browseRef) {
        DNSServiceRefDeallocate(_browseRef);
        _browseRef = NULL;
    }
}

- (void)dealloc
{
    [self stop];
}

@end

@interface MTRControllerAdvertisingTests : XCTestCase
@end

@implementation MTRControllerAdvertisingTests {
    dispatch_queue_t _storageQueue;
    MTRControllerAdvertisingTestsOperationalBrowser * _operationalBrowser;
}

+ (void)tearDown
{
}

- (void)setUp
{
    // Per-test setup, runs before each test.
    [super setUp];
    [self setContinueAfterFailure:NO];

    _storageQueue = dispatch_queue_create("test.storage.queue", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
}

- (void)tearDown
{
    // Per-test teardown, runs after each test.
    [_operationalBrowser stop];
    _operationalBrowser = nil;
    [self stopFactory];
    _storageQueue = nil;
    [super tearDown];
}

- (void)stopFactory
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    [factory stopControllerFactory];
    XCTAssertFalse(factory.isRunning);
}

// Test helpers

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                         advertiseOperational:(BOOL)advertiseOperational
                                                        error:(NSError * __autoreleasing *)error
{
    XCTAssertTrue(error != NULL);

    // Specify a fixed issuerID, so we get the same cert if we use the same keys.
    __auto_type * root = [MTRCertificates createRootCertificate:rootKeys issuerID:@(1) fabricID:nil error:error];
    XCTAssertNil(*error);
    XCTAssertNotNil(root);
    __auto_type * publicKey = operationalKeys.copyPublicKey;
    XCTAssert(publicKey != NULL);
    CFAutorelease(publicKey);

    __auto_type * operational = [MTRCertificates createOperationalCertificate:rootKeys
                                                           signingCertificate:root
                                                         operationalPublicKey:publicKey
                                                                     fabricID:fabricID
                                                                       nodeID:nodeID
                                                        caseAuthenticatedTags:nil
                                                                        error:error];
    XCTAssertNil(*error);
    XCTAssertNotNil(operational);

    __auto_type * params = [[MTRDeviceControllerExternalCertificateParameters alloc] initWithStorageDelegate:storage
                                                                                        storageDelegateQueue:_storageQueue
                                                                                            uniqueIdentifier:storage.controllerID
                                                                                                         ipk:rootKeys.ipk
                                                                                                    vendorID:@(kTestVendorId)
                                                                                          operationalKeypair:operationalKeys
                                                                                      operationalCertificate:operational
                                                                                     intermediateCertificate:nil
                                                                                             rootCertificate:root];
    XCTAssertNotNil(params);

    params.shouldAdvertiseOperational = advertiseOperational;

    return [[MTRDeviceController alloc] initWithParameters:params error:error];
}

- (void)test001_CheckAdvertisingAsExpected
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    // Pick some ids that no other test will be using.
    NSNumber * nodeID1 = @(0x1827364554637281);
    NSNumber * nodeID2 = @(0x8172635445362718);
    NSNumber * nodeID3 = @(0x8811772266335544);
    NSNumber * fabricID = @(0x1122334455667788);

    __auto_type * browseExpectation = [self expectationWithDescription:@"Discovered our last controller"];
    // Assume that since we start the controller with nodeID3 last, by the
    // time we see its advertisements we will have seen the ones for the one
    // with nodeID1 too, if it had any.
    _operationalBrowser =
        [[MTRControllerAdvertisingTestsOperationalBrowser alloc] initWithExpectation:browseExpectation nodeIDToExpect:nodeID3];
    XCTAssertNotNil(_operationalBrowser);

    __auto_type * storageDelegate1 = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSError * error;
    MTRDeviceController * controller1 = [self startControllerWithRootKeys:rootKeys
                                                          operationalKeys:operationalKeys
                                                                 fabricID:fabricID
                                                                   nodeID:nodeID1
                                                                  storage:storageDelegate1
                                                     advertiseOperational:NO
                                                                    error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller1);
    XCTAssertTrue([controller1 isRunning]);
    XCTAssertEqualObjects(controller1.controllerNodeID, nodeID1);

    __auto_type * storageDelegate2 = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    MTRDeviceController * controller2 = [self startControllerWithRootKeys:rootKeys
                                                          operationalKeys:operationalKeys
                                                                 fabricID:fabricID
                                                                   nodeID:nodeID2
                                                                  storage:storageDelegate2
                                                     advertiseOperational:YES
                                                                    error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller2);
    XCTAssertTrue([controller2 isRunning]);
    XCTAssertEqualObjects(controller2.controllerNodeID, nodeID2);

    __auto_type * storageDelegate3 = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    MTRDeviceController * controller3 = [self startControllerWithRootKeys:rootKeys
                                                          operationalKeys:operationalKeys
                                                                 fabricID:fabricID
                                                                   nodeID:nodeID3
                                                                  storage:storageDelegate3
                                                     advertiseOperational:YES
                                                                    error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller3);
    XCTAssertTrue([controller3 isRunning]);
    XCTAssertEqualObjects(controller3.controllerNodeID, nodeID3);

    [self waitForExpectations:@[ browseExpectation ] timeout:kTimeoutInSeconds];

    __auto_type * expectedDiscoveredNodes = [NSSet setWithArray:@[ NodeIDAsString(nodeID2), NodeIDAsString(nodeID3) ]];
    XCTAssertEqualObjects(_operationalBrowser.discoveredNodes, expectedDiscoveredNodes);

    [controller1 shutdown];
    XCTAssertFalse([controller1 isRunning]);
    [controller2 shutdown];
    XCTAssertFalse([controller2 isRunning]);
    [controller3 shutdown];
    XCTAssertFalse([controller3 isRunning]);
}

#ifdef DEBUG
// An instance name no real node uses, and the node ID it carries.
static NSString * const kInjectedInstanceName = @"1111222233334444-5566778899AABBCC";
static NSString * const kOtherInjectedInstanceName = @"1111222233334444-0102030405060708";
static const uint64_t kInjectedNodeID = 0x5566778899AABBCCULL;

- (MTRDeviceController *)_startControllerForBrowseInjection
{
    // The operational browser only runs while a controller is active.
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    __auto_type * storage = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(0x2233445566778899)
                                                                  nodeID:@(0x1928374655647382)
                                                                 storage:storage
                                                    advertiseOperational:NO
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    return controller;
}

- (void)_injectFlags:(DNSServiceFlags)flags interface:(uint32_t)interfaceIndex instance:(NSString *)instanceName domain:(NSString *)domain
{
    [[MTRDeviceControllerFactory sharedInstance] unitTestInjectOperationalBrowseResultWithFlags:flags interfaceIndex:interfaceIndex instanceName:instanceName domain:domain];
}

- (void)_injectBatch:(NSArray<NSArray *> *)results
{
    NSMutableArray * batch = [NSMutableArray array];
    for (NSArray * r in results) {
        [batch addObject:@{ @"flags" : r[0], @"interface" : r[1], @"instance" : r[2], @"domain" : r[3] }];
    }
    [[MTRDeviceControllerFactory sharedInstance] unitTestInjectOperationalBrowseResults:batch];
}

- (NSUInteger)_notificationCount
{
    return [[MTRDeviceControllerFactory sharedInstance] unitTestOperationalInstanceAddedCountForNodeID:@(kInjectedNodeID)];
}

- (NSUInteger)_newLocationNotificationCount
{
    return [[MTRDeviceControllerFactory sharedInstance] unitTestOperationalInstanceNewLocationCountForNodeID:@(kInjectedNodeID)];
}

- (void)test002_RepeatedAddsForOneAdvertisementNotifyOnce
{
    // One advertisement is reported once per interface and per domain, in separate batches.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"default.service.arpa."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);

    [controller shutdown];
}

- (void)test003_AddsWithinOneBatchNotifyOnceAtItsEnd
{
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectBatch:@[
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @1, kInjectedInstanceName, @"local." ],
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @2, kInjectedInstanceName, @"local." ],
        @[ @(kDNSServiceFlagsAdd), @1, kInjectedInstanceName, @"default.service.arpa." ],
    ]];
    XCTAssertEqual([self _notificationCount], baseline + 1);

    [controller shutdown];
}

- (void)test004_InstanceRemovedEverywhereNotifiesAgainWhenReadvertised
{
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:0 interface:1 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:0 interface:2 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 2, @"a re-advertised instance was not reported");

    [controller shutdown];
}

- (void)test005_AddAfterRemovalNotifiesAgainWhileListedElsewhere
{
    // An Add after a removal means the node may be back, even while another interface still lists it.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    [self _injectFlags:0 interface:1 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 2, @"an Add after a removal was not reported");
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 2);

    [controller shutdown];
}

- (void)test006_InstanceAddedAndRemovedWithinOneBatchDoesNotNotify
{
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectBatch:@[
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @1, kInjectedInstanceName, @"local." ],
        @[ @0, @1, kInjectedInstanceName, @"local." ],
    ]];
    XCTAssertEqual([self _notificationCount], baseline);

    [controller shutdown];
}

- (void)test007_BatchEndingInARemovalStillNotifies
{
    // A batch that ends with a removal still reports the Add before it.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectBatch:@[
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @1, kInjectedInstanceName, @"local." ],
        @[ @0, @1, kOtherInjectedInstanceName, @"local." ],
    ]];
    XCTAssertEqual([self _notificationCount], baseline + 1, @"the Add was not reported at the end of its batch");

    [controller shutdown];
}

- (void)test008_RemovalBeforeANotificationDoesNotCauseALaterOne
{
    // The batch reports the instance, so the removal inside it is already accounted for.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectBatch:@[
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @1, kInjectedInstanceName, @"local." ],
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @2, kInjectedInstanceName, @"local." ],
        @[ @0, @2, kInjectedInstanceName, @"local." ],
    ]];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1, @"an Add with no removal since the last notification was reported");

    [controller shutdown];
}

- (void)test009_RemovalOfAnUnknownLocationDoesNotCauseANotification
{
    // A removal for an interface the instance was never advertised on leaves the instance as it was.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    [self _injectFlags:0 interface:2 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1, @"a removal for an unknown location caused a notification");

    [controller shutdown];
}

- (void)test010_InvalidInstanceNameIsIgnoredButEndsTheBatch
{
    // A name that is not <fabric>-<node> is not tracked, and a batch ending with one still delivers its adds.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];

    [self _injectBatch:@[
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @1, kInjectedInstanceName, @"local." ],
        @[ @(kDNSServiceFlagsAdd), @1, @"not-a-matter-instance", @"local." ],
    ]];
    XCTAssertEqual([self _notificationCount], baseline + 1, @"the add was not reported at the end of a batch ending in an invalid name");

    [controller shutdown];
}

- (void)test011_AddAtANewLocationOfAnAdvertisedInstanceIsReportedSeparately
{
    // An instance advertised on interface 1 is advertised on interface 2 as well, e.g. because the record on 1 is stale.
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];
    NSUInteger newLocationBaseline = [self _newLocationNotificationCount];

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    XCTAssertEqual([self _newLocationNotificationCount], newLocationBaseline);

    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    XCTAssertEqual([self _newLocationNotificationCount], newLocationBaseline + 1, @"an add at a new location was not reported");

    // The same location again, and the stale location going away, are not new locations.
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:0 interface:1 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    XCTAssertEqual([self _newLocationNotificationCount], newLocationBaseline + 1);

    [controller shutdown];
}

- (void)test012_NewInstanceAtSeveralLocationsInOneBatchIsReportedOnlyAsNew
{
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];
    NSUInteger newLocationBaseline = [self _newLocationNotificationCount];

    [self _injectBatch:@[
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @1, kInjectedInstanceName, @"local." ],
        @[ @(kDNSServiceFlagsAdd | kDNSServiceFlagsMoreComing), @2, kInjectedInstanceName, @"local." ],
        @[ @(kDNSServiceFlagsAdd), @1, kInjectedInstanceName, @"default.service.arpa." ],
    ]];
    XCTAssertEqual([self _notificationCount], baseline + 1);
    XCTAssertEqual([self _newLocationNotificationCount], newLocationBaseline);

    [controller shutdown];
}

- (void)test013_AddAfterARemovalIsReportedAsBackNotAsANewLocation
{
    MTRDeviceController * controller = [self _startControllerForBrowseInjection];
    NSUInteger baseline = [self _notificationCount];
    NSUInteger newLocationBaseline = [self _newLocationNotificationCount];

    [self _injectFlags:kDNSServiceFlagsAdd interface:1 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:2 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:0 interface:1 instance:kInjectedInstanceName domain:@"local."];
    [self _injectFlags:kDNSServiceFlagsAdd interface:3 instance:kInjectedInstanceName domain:@"local."];
    XCTAssertEqual([self _notificationCount], baseline + 2);
    XCTAssertEqual([self _newLocationNotificationCount], newLocationBaseline + 1, @"only the add on interface 2 is a new location");

    [controller shutdown];
}
#endif

@end
