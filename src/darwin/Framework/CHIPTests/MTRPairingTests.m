/**
 *    Copyright (c) 2022-2024 Project CHIP Authors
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
#import <Matter/Matter.h>

#import "MTRDefines_Internal.h"
#import "MTRErrorTestUtils.h"
#import "MTRMockCB.h"
#import "MTRSecureCodingTestHelpers.h"
#import "MTRTestCase+ServerAppRunner.h"
#import "MTRTestCase.h"
#import "MTRTestDeclarations.h"
#import "MTRTestKeys.h"
#import "MTRTestStorage.h"

#include <stdatomic.h>

static const uint16_t kPairingTimeoutInSeconds = 30;
static const uint16_t kTimeoutInSeconds = 3;
static uint64_t sDeviceId = 100000000;
#define PAYLOAD1 "Y.K90SO527JA0648G00"
#define PAYLOAD2 "Y.K90KCZ16FQ1648G00"
static NSString * const kOnboardingPayload = @"MT:" PAYLOAD1;
static NSString * const kOnboardingPayload1 = kOnboardingPayload;
static NSString * const kOnboardingPayload2 = @"MT:" PAYLOAD2;
static NSString * const kConcatenatedPayload = @"MT:" PAYLOAD1 "*" PAYLOAD2;
static const uint16_t kLocalPort = 5541;
static const uint16_t kTestVendorId = 0xFFF1u;

// Singleton controller we use.
static MTRDeviceController * sController = nil;

// Keys we can use to restart the controller.
static MTRTestKeys * sTestKeys = nil;

// A no-op MTRDeviceAttestationDelegate which lets us test (by default, in CI)
// commissioning flows that have such a delegate.
@interface NoOpAttestationDelegate : NSObject <MTRDeviceAttestationDelegate>

// The expectation will be fulfilled from deviceAttestationCompletedForController:...
- (instancetype)initWithExpectation:(nullable XCTestExpectation *)expectation;

// If blockCommissioning is YES, this delegate will never proceed from
// its attestation verification callback.
- (instancetype)initWithExpectation:(nullable XCTestExpectation *)expectation blockCommissioning:(BOOL)blockCommissioning;

// The callback will be called from deviceAttestationCompletedForController:...
- (instancetype)initWithCallback:(void (^_Nullable)(void))callback blockCommissioning:(BOOL)blockCommissioning;

@end

@implementation NoOpAttestationDelegate {
    void (^_Nullable _callback)(void);
    BOOL _blockCommissioning;
}

- (instancetype)initWithExpectation:(XCTestExpectation *)expectation
{
    return [self initWithExpectation:expectation blockCommissioning:NO];
}

- (instancetype)initWithExpectation:(XCTestExpectation *)expectation blockCommissioning:(BOOL)blockCommissioning;
{
    return [self initWithCallback:^{ [expectation fulfill]; } blockCommissioning:blockCommissioning];
}

- (instancetype)initWithCallback:(void (^)(void))callback blockCommissioning:(BOOL)blockCommissioning
{
    if (!(self = [super init])) {
        return nil;
    }

    _callback = callback;
    _blockCommissioning = blockCommissioning;
    return self;
}

- (void)deviceAttestationCompletedForController:(MTRDeviceController *)controller
                             opaqueDeviceHandle:(void *)opaqueDeviceHandle
                          attestationDeviceInfo:(MTRDeviceAttestationDeviceInfo *)attestationDeviceInfo
                                          error:(NSError * _Nullable)error
{
    // Hard-coded to what our example server app uses for now.
    XCTAssertEqualObjects(attestationDeviceInfo.vendorID, @(0xFFF2));
    XCTAssertEqualObjects(attestationDeviceInfo.productID, @(0x8001));
    XCTAssertEqualObjects(attestationDeviceInfo.basicInformationVendorID, @(0xFFF1));
    XCTAssertEqualObjects(attestationDeviceInfo.basicInformationProductID, @(0x8000));
    XCTAssertEqualObjects(attestationDeviceInfo.certificateDeclaration,
        attestationDeviceInfo.certificationDeclaration);
    XCTAssertNotNil(attestationDeviceInfo.certificationDeclaration);

    if (_callback) {
        _callback();
    }

    if (!_blockCommissioning) {
        [controller continueCommissioningDevice:opaqueDeviceHandle ignoreAttestationFailure:NO error:nil];
    }
}

@end

@interface FailedAttestationDelegate : NSObject <MTRDeviceAttestationDelegate>
@property (nonatomic, strong) XCTestExpectation * expectation;
@property (nonatomic, strong, nullable) NSError * attestationError;
@end

@implementation FailedAttestationDelegate
- (void)deviceAttestationCompletedForController:(MTRDeviceController *)controller
                             opaqueDeviceHandle:(void *)opaqueDeviceHandle
                          attestationDeviceInfo:(MTRDeviceAttestationDeviceInfo *)attestationDeviceInfo
                                          error:(NSError * _Nullable)error
{
    self.attestationError = error;
    [self.expectation fulfill];
    [controller continueCommissioningDevice:opaqueDeviceHandle ignoreAttestationFailure:NO error:nil];
}
@end

@interface FailedOnlyAttestationDelegate : NSObject <MTRDeviceAttestationDelegate>
@property (nonatomic, strong) XCTestExpectation * expectation;
@property (nonatomic, strong, nullable) NSError * attestationError;
@end

@implementation FailedOnlyAttestationDelegate
- (void)deviceAttestationFailedForController:(MTRDeviceController *)controller
                          opaqueDeviceHandle:(void *)opaqueDeviceHandle
                                       error:(NSError *)error
{
    self.attestationError = error;
    [self.expectation fulfill];
    [controller continueCommissioningDevice:opaqueDeviceHandle ignoreAttestationFailure:NO error:nil];
}
@end

@interface MTRPairingTestMetricsControllerDelegate : NSObject <MTRDeviceControllerDelegate>
@property (nonatomic, strong) XCTestExpectation * expectation;
@property (nonatomic, strong, nullable) NSError * commissioningCompleteError;
@end

@implementation MTRPairingTestMetricsControllerDelegate
- (void)controller:(MTRDeviceController *)controller
    commissioningComplete:(NSError * _Nullable)error
                   nodeID:(NSNumber * _Nullable)nodeID
                  metrics:(MTRMetrics *)metrics
{
    self.commissioningCompleteError = error;
    [self.expectation fulfill];
}
@end

typedef void (^AttestationHandler)(dispatch_block_t);

@interface MTRPairingTestsCommissioningDelegate : NSObject <MTRCommissioningDelegate>
- (instancetype)initWithExpectation:(XCTestExpectation *)expectation;

@property (nonatomic, readwrite) BOOL expectFailure;
@property (nonatomic, readwrite) AttestationHandler attestationHandler;
@end

@implementation MTRPairingTestsCommissioningDelegate {
    XCTestExpectation * _expectation;
}

- (instancetype)initWithExpectation:(XCTestExpectation *)expectation
{
    if (!(self = [super init])) {
        return nil;
    }

    _expectation = expectation;
    _attestationHandler = ^(dispatch_block_t completion) {
        completion();
    };
    return self;
}

- (void)commissioning:(MTRCommissioningOperation *)commissioning
    completedDeviceAttestation:(MTRDeviceAttestationDeviceInfo *)attestationDeviceInfo
                         error:(nullable NSError *)error
                    completion:(dispatch_block_t)completion
{
    XCTAssertNil(error);

    // Hard-coded to what our example server app uses for now.
    XCTAssertEqualObjects(attestationDeviceInfo.vendorID, @(0xFFF2));
    XCTAssertEqualObjects(attestationDeviceInfo.productID, @(0x8001));
    XCTAssertEqualObjects(attestationDeviceInfo.basicInformationVendorID, @(0xFFF1));
    XCTAssertEqualObjects(attestationDeviceInfo.basicInformationProductID, @(0x8000));

    _attestationHandler(completion);
}

- (void)commissioning:(MTRCommissioningOperation *)commissioning
      failedWithError:(NSError *)error
              metrics:(MTRMetrics *)metrics
{
    if (self.expectFailure) {
        [_expectation fulfill];
    } else {
        XCTFail("Did not expect commissioning to fail");
    }
}

- (void)commissioning:(MTRCommissioningOperation *)commissioning
    succeededForNodeID:(NSNumber *)nodeID
               metrics:(MTRMetrics *)metrics
{
    if (self.expectFailure) {
        XCTFail("Did not expect commissioning to succeed");
    } else {
        [_expectation fulfill];
    }
}

@end

typedef void (^PASEEstablishedHandler)(MTRCommissioningOperation * commissioning, NSError * _Nullable error);

@interface MTRPairingTestsCommissioningDelegateWithPASEHandler : MTRPairingTestsCommissioningDelegate
- (instancetype)initWithExpectation:(XCTestExpectation *)expectation
                            handler:(PASEEstablishedHandler)handler;
@property (nonatomic, readonly) PASEEstablishedHandler paseEstablishedHandler;
@end

@implementation MTRPairingTestsCommissioningDelegateWithPASEHandler
- (instancetype)initWithExpectation:(XCTestExpectation *)expectation
                            handler:(PASEEstablishedHandler)handler
{
    if (!(self = [super initWithExpectation:expectation])) {
        return nil;
    }

    _paseEstablishedHandler = handler;
    return self;
}

- (void)commissioning:(MTRCommissioningOperation *)commissioning
    paseSessionEstablishmentComplete:(NSError * _Nullable)error
{
    _paseEstablishedHandler(commissioning, error);
}
@end

typedef BOOL (^CommissioningSessionHandler)(NSError * _Nullable error);

@interface MTRPairingTestControllerDelegate : NSObject <MTRDeviceControllerDelegate>
@property (nonatomic, strong) XCTestExpectation * expectation;
@property (nonatomic, nullable) id<MTRDeviceAttestationDelegate> attestationDelegate;
@property (nonatomic, nullable) NSNumber * failSafeExtension;
@property (nonatomic) BOOL shouldReadEndpointInformation;
@property (nullable) NSArray<MTRAttributeRequestPath *> * extraAttributesToRead;
@property (nullable) NSError * commissioningCompleteError;
@property (nonatomic) BOOL failAllCallbacks;

// If commissioningSessionHandler is not nil and returns NO, don't commission
// after setting up the commissioning session.
@property (nonatomic, readwrite, nullable) CommissioningSessionHandler commissioningSessionHandler;
@end

@implementation MTRPairingTestControllerDelegate
- (id)initWithExpectation:(XCTestExpectation *)expectation
      attestationDelegate:(id<MTRDeviceAttestationDelegate>)attestationDelegate
        failSafeExtension:(NSNumber *)failSafeExtension
{
    self = [super init];
    if (self) {
        _expectation = expectation;
        _attestationDelegate = attestationDelegate;
        _failSafeExtension = failSafeExtension;
        _failAllCallbacks = NO;
    }
    return self;
}

- (void)controller:(MTRDeviceController *)controller commissioningSessionEstablishmentDone:(NSError * _Nullable)error
{
    if (self.failAllCallbacks) {
        XCTFail("Should not be getting callbacks");
    }

    XCTAssertNil(error);

    if (self.commissioningSessionHandler && !self.commissioningSessionHandler(error)) {
        return;
    }

    __auto_type * params = [[MTRCommissioningParameters alloc] init];
    params.deviceAttestationDelegate = self.attestationDelegate;
    params.failSafeTimeout = self.failSafeExtension;
    params.readEndpointInformation = self.shouldReadEndpointInformation;
    params.extraAttributesToRead = self.extraAttributesToRead;

    NSError * commissionError = nil;
    XCTAssertTrue([controller commissionNodeWithID:@(sDeviceId) commissioningParams:params error:&commissionError],
        @"Failed to start commissioning for node ID %" PRIu64 ": %@", sDeviceId, commissionError);

    // Keep waiting for onCommissioningComplete
}

- (void)controller:(MTRDeviceController *)controller readCommissioneeInfo:(MTRCommissioneeInfo *)info
{
    if (self.failAllCallbacks) {
        XCTFail("Should not be getting callbacks");
    }

    XCTAssertNotNil(info.productIdentity);
    XCTAssertEqualObjects(info.productIdentity.vendorID, /* Test Vendor 1 */ @0xFFF1);

    NSError * decodeError;
    id roundTrippedInfo = RoundTripEncodable(info, &decodeError);
    XCTAssertNil(decodeError);
    XCTAssertEqualObjects(info, roundTrippedInfo);

    if (self.shouldReadEndpointInformation) {
        XCTAssertNotNil(info.endpointsById);
        XCTAssertNotNil(info.rootEndpoint);
        XCTAssertGreaterThanOrEqual(info.rootEndpoint.children.count, 1); // at least one application endpoint
        for (MTREndpointInfo * endpoint in info.endpointsById.allValues) {
            XCTAssertGreaterThanOrEqual(endpoint.deviceTypes.count, 1);
            XCTAssertNotNil(endpoint.children);
            XCTAssertNotNil(endpoint.partsList);
            XCTAssertGreaterThanOrEqual(endpoint.partsList.count, endpoint.children.count);
            for (MTREndpointInfo * child in endpoint.children) {
                XCTAssertTrue([endpoint.partsList containsObject:child.endpointID]);
            }
        }

        // There is currently no convenient way to initialize an MTRCommissioneeInfo
        // object from basic ObjC data types, so we do some unit testing here.
        NSError * err;
        NSData * data = [NSKeyedArchiver archivedDataWithRootObject:info requiringSecureCoding:YES error:&err];
        XCTAssertNil(err);
        MTRCommissioneeInfo * decoded = [NSKeyedUnarchiver unarchivedObjectOfClass:MTRCommissioneeInfo.class fromData:data error:&err];
        XCTAssertNil(err);
        XCTAssertNotNil(decoded);
        XCTAssertTrue([decoded isEqual:info]);
        XCTAssertEqualObjects(decoded.productIdentity, info.productIdentity);
        XCTAssertEqualObjects(decoded.endpointsById, info.endpointsById);
        XCTAssertEqualObjects(decoded.rootEndpoint.children, info.rootEndpoint.children);
        XCTAssertEqualObjects(decoded.attributes, info.attributes);
        XCTAssertEqualObjects(decoded.networkInterfaces, info.networkInterfaces);
    } else {
        XCTAssertNil(info.endpointsById);
        XCTAssertNil(info.rootEndpoint);
    }

    // In all cases, we should have the network commissioning feature maps in
    // the list.
    __auto_type isNetworkCommissioningFeatureMap = ^(MTRAttributePath * path) {
        return [path.cluster isEqual:@(MTRClusterIDTypeNetworkCommissioningID)] &&
            [path.attribute isEqual:@(MTRAttributeIDTypeGlobalAttributeFeatureMapID)];
    };
    __auto_type endpointInList = ^(NSNumber * endpoint, NSArray<MTRNetworkInterfaceInfo *> * list) {
        for (MTRNetworkInterfaceInfo * info in list) {
            if ([info.endpointID isEqual:endpoint]) {
                return YES;
            }
        }

        return NO;
    };
    NSUInteger networkCommissioningFeatureMapCount = 0;
    for (MTRAttributePath * path in info.attributes) {
        if (isNetworkCommissioningFeatureMap(path)) {
            ++networkCommissioningFeatureMapCount;
            XCTAssertTrue(endpointInList(path.endpoint, info.networkInterfaces));
        }
    }
    XCTAssertGreaterThan(networkCommissioningFeatureMapCount, 0);

    XCTAssertEqual(networkCommissioningFeatureMapCount, info.networkInterfaces.count);

    if (self.extraAttributesToRead) {
        // The attributes we tried to read should really have worked.
        XCTAssertNotNil(info.attributes);
        XCTAssertEqual(info.attributes.count, 2 + networkCommissioningFeatureMapCount);
        for (MTRAttributePath * path in info.attributes) {
            if (isNetworkCommissioningFeatureMap(path)) {
                // We checked for these already.
                continue;
            }

            XCTAssertEqualObjects(path.endpoint, @(0));
            if ([path.cluster isEqual:@(MTRClusterIDTypeDescriptorID)]) {
                XCTAssertEqualObjects(path.attribute, @(MTRAttributeIDTypeGlobalAttributeAttributeListID));
            } else if ([path.cluster isEqual:@(MTRClusterIDTypeBasicInformationID)]) {
                XCTAssertEqualObjects(path.attribute, @(MTRAttributeIDTypeClusterBasicInformationAttributeVendorNameID));
            } else {
                XCTFail("Unexpected cluster id %@", path.cluster);
            }
        }
    }
}

- (void)controller:(MTRDeviceController *)controller commissioningComplete:(NSError * _Nullable)error
{
    if (self.failAllCallbacks) {
        XCTFail("Should not be getting callbacks");
    }

    self.commissioningCompleteError = error;
    [_expectation fulfill];
    _expectation = nil;
}

@end

@interface MTRPairingTestMonitoringControllerDelegate : NSObject <MTRDeviceControllerDelegate>
@property (atomic, readwrite) BOOL statusUpdateCalled;
@property (atomic, readwrite) BOOL commissioningSessionEstablishmentDoneCalled;
@property (atomic, readwrite) BOOL commissioningCompleteCalled;
@property (atomic, readwrite) BOOL readCommissioneeInfoCalled;
@property (atomic, readwrite, strong) XCTestExpectation * allCallbacksCalledExpectation;
@end

@implementation MTRPairingTestMonitoringControllerDelegate
- (NSString *)description
{
    return [NSString stringWithFormat:@"<MTRPairingTestMonitoringControllerDelegate: %p statusUpdateCalled %@ commissioningSessionEstablishmentDoneCalled %@ commissioningCompleteCalled %@ readCommissioneeInfoCalled %@>", self, MTR_YES_NO(_statusUpdateCalled), MTR_YES_NO(_commissioningSessionEstablishmentDoneCalled), MTR_YES_NO(_commissioningCompleteCalled), MTR_YES_NO(_readCommissioneeInfoCalled)];
}

- (void)_checkIfAllCallbacksCalled
{
    if (self.allCallbacksCalledExpectation) {
        if (self.statusUpdateCalled && self.commissioningSessionEstablishmentDoneCalled && self.commissioningCompleteCalled && self.readCommissioneeInfoCalled) {
            [self.allCallbacksCalledExpectation fulfill];
            self.allCallbacksCalledExpectation = nil;
        }
    }
}

- (void)controller:(MTRDeviceController *)controller statusUpdate:(MTRCommissioningStatus)status
{
    self.statusUpdateCalled = YES;
    [self _checkIfAllCallbacksCalled];
}

- (void)controller:(MTRDeviceController *)controller commissioningSessionEstablishmentDone:(NSError * _Nullable)error
{
    self.commissioningSessionEstablishmentDoneCalled = YES;
    [self _checkIfAllCallbacksCalled];
}

- (void)controller:(MTRDeviceController *)controller
    commissioningComplete:(NSError * _Nullable)error
                   nodeID:(NSNumber * _Nullable)nodeID
                  metrics:(MTRMetrics *)metrics
{
    self.commissioningCompleteCalled = YES;
    [self _checkIfAllCallbacksCalled];
}

- (void)controller:(MTRDeviceController *)controller readCommissioneeInfo:(MTRCommissioneeInfo *)info
{
    self.readCommissioneeInfoCalled = YES;
    [self _checkIfAllCallbacksCalled];
}

@end

static const NSTimeInterval kActivitySettleSeconds = 3;

// No server app in these tests uses this discriminator, so discovery never finishes.
static MTRSetupPayload * UndiscoverablePayload(void)
{
    return [[MTRSetupPayload alloc] initWithSetupPasscode:@(20202021) discriminator:@(3822)];
}

// The port MTRTestCase+ServerAppRunner gives an app started with this discriminator.
static uint16_t ServerAppPortForDiscriminator(NSNumber * discriminator)
{
    return (uint16_t) (5542 - 1111 + discriminator.unsignedShortValue);
}

@interface MTRPairingTestActivityEvent : NSObject
@property (nonatomic) BOOL isBegin;
@property (nonatomic, strong) NSUUID * sessionID;
@property (nonatomic, strong) NSDate * timestamp;
@property (nonatomic) MTRCommissioningActivityNetworkHint networkHint;
@property (nonatomic) MTRCommissioningActivityOutcome outcome;
@end

@implementation MTRPairingTestActivityEvent
- (NSString *)description
{
    if (self.isBegin) {
        return [NSString stringWithFormat:@"<begin %@ hint %u>", self.sessionID, self.networkHint];
    }
    return [NSString stringWithFormat:@"<end %@ outcome %u>", self.sessionID, self.outcome];
}
@end

@interface MTRPairingTestActivityObserver : NSObject <MTRCommissioningActivityObserver>
@property (readonly) NSArray<MTRPairingTestActivityEvent *> * events;
@property (readonly) NSArray<MTRPairingTestActivityEvent *> * begins;
@property (readonly) NSArray<MTRPairingTestActivityEvent *> * ends;
@end

@implementation MTRPairingTestActivityObserver {
    NSMutableArray<MTRPairingTestActivityEvent *> * _events;
}

- (instancetype)init
{
    if (!(self = [super init])) {
        return nil;
    }
    _events = [NSMutableArray array];
    return self;
}

- (void)commissioningActivityBegan:(NSUUID *)sessionID timestamp:(NSDate *)timestamp networkHint:(MTRCommissioningActivityNetworkHint)networkHint
{
    __auto_type * event = [[MTRPairingTestActivityEvent alloc] init];
    event.isBegin = YES;
    event.sessionID = sessionID;
    event.timestamp = timestamp;
    event.networkHint = networkHint;
    @synchronized(self) {
        [_events addObject:event];
    }
}

- (void)commissioningActivityEnded:(NSUUID *)sessionID timestamp:(NSDate *)timestamp outcome:(MTRCommissioningActivityOutcome)outcome
{
    __auto_type * event = [[MTRPairingTestActivityEvent alloc] init];
    event.sessionID = sessionID;
    event.timestamp = timestamp;
    event.outcome = outcome;
    @synchronized(self) {
        [_events addObject:event];
    }
}

- (NSArray<MTRPairingTestActivityEvent *> *)events
{
    @synchronized(self) {
        return [_events copy];
    }
}

- (NSArray<MTRPairingTestActivityEvent *> *)eventsWithIsBegin:(BOOL)isBegin
{
    return [self.events filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(MTRPairingTestActivityEvent * event, NSDictionary * bindings) {
        return event.isBegin == isBegin;
    }]];
}

- (NSArray<MTRPairingTestActivityEvent *> *)begins
{
    return [self eventsWithIsBegin:YES];
}

- (NSArray<MTRPairingTestActivityEvent *> *)ends
{
    return [self eventsWithIsBegin:NO];
}
@end

typedef void (^ActivityPASEHandler)(MTRDeviceController * controller, NSError * _Nullable error);
typedef void (^ActivityCompletionHandler)(NSError * _Nullable error, NSNumber * _Nullable nodeID);

@interface MTRPairingTestActivityControllerDelegate : NSObject <MTRDeviceControllerDelegate>
@property (atomic, copy, nullable) ActivityPASEHandler paseHandler;
@property (atomic, copy, nullable) ActivityCompletionHandler completionHandler;
@end

@implementation MTRPairingTestActivityControllerDelegate
- (void)controller:(MTRDeviceController *)controller commissioningSessionEstablishmentDone:(NSError * _Nullable)error
{
    __auto_type handler = self.paseHandler;
    if (handler) {
        handler(controller, error);
    }
}

- (void)controller:(MTRDeviceController *)controller
    commissioningComplete:(NSError * _Nullable)error
                   nodeID:(NSNumber * _Nullable)nodeID
                  metrics:(MTRMetrics *)metrics
{
    __auto_type handler = self.completionHandler;
    if (handler) {
        handler(error, nodeID);
    }
}
@end

@interface MTRPairingTestBrowserDelegate : NSObject <MTRCommissionableBrowserDelegate>
@property (atomic, copy, nullable) void (^onFound)(MTRCommissionableBrowserResult * result);
@end

@implementation MTRPairingTestBrowserDelegate
- (void)controller:(MTRDeviceController *)controller didFindCommissionableDevice:(MTRCommissionableBrowserResult *)device
{
    __auto_type handler = self.onFound;
    if (handler) {
        handler(device);
    }
}

- (void)controller:(MTRDeviceController *)controller didRemoveCommissionableDevice:(MTRCommissionableBrowserResult *)device
{
}
@end

@interface MTRPairingTests : MTRTestCase
@property (nullable) MTRPairingTestControllerDelegate * controllerDelegate;
@end

@implementation MTRPairingTests

+ (void)setUp
{
    [super setUp];

    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * storage = [[MTRTestStorage alloc] init];
    __auto_type * factoryParams = [[MTRDeviceControllerFactoryParams alloc] initWithStorage:storage];
    factoryParams.port = @(kLocalPort);
    XCTAssertTrue([factory startControllerFactory:factoryParams error:nil]);

    XCTAssertNotNil(sTestKeys = [[MTRTestKeys alloc] init]);

    // Needs to match what startControllerOnExistingFabric calls elsewhere in
    // this file do.
    __auto_type * params = [[MTRDeviceControllerStartupParams alloc] initWithIPK:sTestKeys.ipk fabricID:@(1) nocSigner:sTestKeys];
    params.vendorID = @(kTestVendorId);
    XCTAssertNotNil(sController = [factory createControllerOnNewFabric:params error:nil]);
}

+ (void)tearDown
{
    [sController shutdown];
    XCTAssertFalse([sController isRunning]);
    sController = nil;

    [[MTRDeviceControllerFactory sharedInstance] stopControllerFactory];

    [super tearDown];
}

- (void)setUp
{
    [super setUp];
    [self setContinueAfterFailure:NO];
}

- (void)tearDown
{
    [sController setDeviceControllerDelegate:(id _Nonnull) nil queue:dispatch_get_main_queue()]; // TODO: do we need a clearDeviceControllerDelegate API?
    self.controllerDelegate = nil;
    MTRSetCommissioningActivityObserverForTesting(nil);

    [super tearDown];
}

- (void)startServerApp
{
    [self startServerAppWithPayload:kOnboardingPayload];
}

- (void)startServerAppWithPayload:(NSString *)payload
{
    // For manual testing, CASE retry code paths can be tested by adding --faults chip_CASEServerBusy_f1 (or similar)
    BOOL started = [self startAppWithName:@"all-clusters"
                                arguments:@[
                                    @"--dac_provider",
                                    [self absolutePathFor:@"credentials/development/commissioner_dut/struct_cd_origin_pid_vid_correct/test_case_vector.json"],
                                ]
                                  payload:payload];
    XCTAssertTrue(started);
}

// attestationDelegate and failSafeExtension can both be nil
- (void)doPairingTestWithAttestationDelegate:(id<MTRDeviceAttestationDelegate>)attestationDelegate failSafeExtension:(NSNumber *)failSafeExtension
{
    [self doPairingTestWithAttestationDelegate:attestationDelegate failSafeExtension:failSafeExtension startServerApp:YES];
}

- (void)doPairingTestWithAttestationDelegate:(id<MTRDeviceAttestationDelegate>)attestationDelegate failSafeExtension:(NSNumber *)failSafeExtension startServerApp:(BOOL)startServerApp
{
    if (startServerApp) {
        [self startServerApp];
    }

    // Don't reuse node ids, because that will confuse us.
    ++sDeviceId;
    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning Complete"];

    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation
                                                                                 attestationDelegate:attestationDelegate
                                                                                   failSafeExtension:failSafeExtension];
    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    [sController setDeviceControllerDelegate:controllerDelegate queue:callbackQueue];
    self.controllerDelegate = controllerDelegate;

    // Test that a monitoring delegate works
    __auto_type * monitoringControllerDelegate = [[MTRPairingTestMonitoringControllerDelegate alloc] init];
    XCTestExpectation * allCallbacksCalledExpectation = [self expectationWithDescription:@"All callbacks called on monitoring delegate"];
    monitoringControllerDelegate.allCallbacksCalledExpectation = allCallbacksCalledExpectation;
    [sController addDeviceControllerDelegate:monitoringControllerDelegate queue:callbackQueue];
    XCTAssertEqual([sController unitTestDelegateCount], 2);

    // Test that the addDeviceControllerDelegate delegate is held weakly by the controller
    @autoreleasepool {
        __auto_type * monitoringControllerDelegate = [[MTRPairingTestMonitoringControllerDelegate alloc] init];
        [sController addDeviceControllerDelegate:monitoringControllerDelegate queue:callbackQueue];
        XCTAssertEqual([sController unitTestDelegateCount], 3);
    }
    XCTAssertEqual([sController unitTestDelegateCount], 2);

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertNotNil(payload);
    XCTAssertNil(error);

    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(sDeviceId) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation, allCallbacksCalledExpectation ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate.commissioningCompleteError);

    // Test that the monitoring delegate got all the callbacks
    XCTAssertTrue(monitoringControllerDelegate.statusUpdateCalled);
    XCTAssertTrue(monitoringControllerDelegate.commissioningSessionEstablishmentDoneCalled);
    XCTAssertTrue(monitoringControllerDelegate.commissioningCompleteCalled);
    XCTAssertTrue(monitoringControllerDelegate.readCommissioneeInfoCalled);
    [sController removeDeviceControllerDelegate:monitoringControllerDelegate];
}

- (void)test001_PairWithoutAttestationDelegate
{
    [self doPairingTestWithAttestationDelegate:nil failSafeExtension:nil];
}

- (void)test002_PairWithAttestationDelegateNoFailsafeExtension
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"Attestation delegate called"];

    [self doPairingTestWithAttestationDelegate:[[NoOpAttestationDelegate alloc] initWithExpectation:expectation]
                             failSafeExtension:nil];

    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)test003_PairWithAttestationDelegateFailsafeExtensionShort
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"Attestation delegate called"];

    // Extend by a time that is going to be smaller than the 60s default we
    // already have set via CHIP_DEVICE_CONFIG_FAILSAFE_EXPIRY_LENGTH_SEC on the
    // server side, minus whatever time that has likely passed.
    [self doPairingTestWithAttestationDelegate:[[NoOpAttestationDelegate alloc] initWithExpectation:expectation]
                             failSafeExtension:@(30)];

    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)test004_PairWithAttestationDelegateFailsafeExtensionLong
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"Attestation delegate called"];

    // Extend by a time that is going to be larger than the 60s default we
    // already have set via CHIP_DEVICE_CONFIG_FAILSAFE_EXPIRY_LENGTH_SEC on the
    // server side.
    [self doPairingTestWithAttestationDelegate:[[NoOpAttestationDelegate alloc] initWithExpectation:expectation]
                             failSafeExtension:@(90)];

    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];
}

- (void)doPairingAndWaitForProgress:(NSString *)trigger attestationDelegate:(nullable id<MTRDeviceAttestationDelegate>)attestationDelegate
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"Trigger message seen"];
    expectation.assertForOverFulfill = NO;
    MTRSetLogCallback(MTRLogTypeDetail, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:trigger]) {
            [expectation fulfill];
            [NSThread sleepForTimeInterval:0.5]; // yield and give the test thread a head start
        }
    });

    // If there is an attestation delegate, make sure sure our fail-safe extension is long
    // enough that we actually trigger a fail-safe extension (so longer than the 1-minute default).
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:nil
                                                                                 attestationDelegate:attestationDelegate
                                                                                   failSafeExtension:@(90)];
    [sController setDeviceControllerDelegate:controllerDelegate queue:dispatch_get_main_queue()];
    self.controllerDelegate = controllerDelegate;

    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:NULL];
    XCTAssertNotNil(payload);
    NSError * error;
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);

    // Wait for the trigger message and then return to the caller
    // Don't wait for anything else here, since the pairing process is going to
    // continue asynchronously, and the caller may want to cancel it in a specific state.
    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    MTRSetLogCallback(0, nil);
}

- (void)doPairingTestAfterCancellationAtProgress:(NSString *)trigger attestationDelegate:(nullable id<MTRDeviceAttestationDelegate>)attestationDelegate
{
    [self startServerApp];

    // Run pairing up and wait for the trigger
    [self doPairingAndWaitForProgress:trigger attestationDelegate:attestationDelegate];

    // Call StopPairing and wait for the commissioningComplete callback
    XCTestExpectation * expectation = [self expectationWithDescription:@"commissioningComplete delegate method called"];
    self.controllerDelegate.expectation = expectation;

    NSError * error;
    XCTAssertTrue([sController stopDevicePairing:sDeviceId error:&error], @"stopDevicePairing failed: %@", error);
    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];

    // Validate that the completion correctly indicated cancellation
    error = self.controllerDelegate.commissioningCompleteError;
    XCTAssertEqualObjects(error.domain, MTRErrorDomain);
    XCTAssertEqual(error.code, MTRErrorCodeCancelled);

    // Now pair again. If the previous attempt was cancelled correctly this should work fine.
    [self doPairingTestWithAttestationDelegate:nil failSafeExtension:nil startServerApp:NO];
}

- (void)doPairingTestAfterCancellationAtProgress:(NSString *)trigger
{
    [self doPairingTestAfterCancellationAtProgress:trigger attestationDelegate:nil];
}

- (void)test005_pairingAfterCancellation_ReadCommissioningInfo
{
    // @"Sending read request for commissioning information"
    [self doPairingTestAfterCancellationAtProgress:@"Performing next commissioning step 'ReadCommissioningInfo'"];
}

- (void)test006_pairingAfterCancellation_ConfigRegulatoryCommand
{
    [self doPairingTestAfterCancellationAtProgress:@"Performing next commissioning step 'ConfigRegulatory'"];
}

- (void)test007_pairingAfterCancellation_FindOperational
{
    // Ensure CASE establishment has started by waiting for 'FindOrEstablishSession'
    [self doPairingTestAfterCancellationAtProgress:@"FindOrEstablishSession:"];
}

- (void)test008_pairingAfterCancellation_DeviceAttestationVerification
{
    // Cancel pairing while we are waiting for our client to decide what to do
    // with the attestation information we got.  Note that the delegate is
    // called on some arbitrary queue, so we need to make sure we wait for it to
    // actually be called; we can't just have it set a boolean that we then
    // check, because that can race.
    XCTestExpectation * expectation = [self expectationWithDescription:@"Attestation delegate called"];
    __auto_type * attestationDelegate = [[NoOpAttestationDelegate alloc] initWithExpectation:expectation blockCommissioning:YES];

    [self doPairingTestAfterCancellationAtProgress:@"Successfully extended fail-safe timer to handle DA failure" attestationDelegate:attestationDelegate];
    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test009_PairWithReadingEndpointInformation
{
    [self startServerApp];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning Complete"];
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation
                                                                                 attestationDelegate:nil
                                                                                   failSafeExtension:nil];

    // Endpoint info is validated by MTRPairingTestControllerDelegate
    controllerDelegate.shouldReadEndpointInformation = YES;

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    [sController setDeviceControllerDelegate:controllerDelegate queue:callbackQueue];
    self.controllerDelegate = controllerDelegate;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate.commissioningCompleteError);
}

- (void)test010_PairWithReadingExtraAttributes
{
    [self startServerApp];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning Complete"];
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation
                                                                                 attestationDelegate:nil
                                                                                   failSafeExtension:nil];

    controllerDelegate.extraAttributesToRead = @[
        [MTRAttributeRequestPath requestPathWithEndpointID:@(0)
                                                 clusterID:@(MTRClusterIDTypeDescriptorID)
                                               attributeID:@(MTRAttributeIDTypeGlobalAttributeAttributeListID)],
        [MTRAttributeRequestPath requestPathWithEndpointID:@(0)
                                                 clusterID:@(MTRClusterIDTypeBasicInformationID)
                                               attributeID:@(MTRAttributeIDTypeClusterBasicInformationAttributeVendorNameID)],
    ];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    [sController setDeviceControllerDelegate:controllerDelegate queue:callbackQueue];
    self.controllerDelegate = controllerDelegate;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate.commissioningCompleteError);
}

- (void)test011_BasicCommissioningOperation
{
    [self startServerApp];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    // Check that "legacy" delegates are not notified about this commissioning.
    __auto_type * notCalledAttestationDelegate =
        [[NoOpAttestationDelegate alloc] initWithCallback:^{
            XCTFail("Should not be calling attestation delegate");
        }
                                       blockCommissioning:YES];

    __auto_type * params = [[MTRCommissioningParameters alloc] init];
    params.deviceAttestationDelegate = notCalledAttestationDelegate;

    __auto_type * notCalledControllerDelegate = [[MTRPairingTestControllerDelegate alloc] init];
    notCalledControllerDelegate.failAllCallbacks = YES;

    [sController setDeviceControllerDelegate:notCalledControllerDelegate queue:callbackQueue];

    // Now go ahead and do our commissioning.
    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation];

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test012_CommissioningOperationStop
{
    [self startServerApp];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * params = [[MTRCommissioningParameters alloc] init];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning stopped"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation];
    commissioningDelegate.expectFailure = YES;

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    [commissioning startWithController:sController];
    [commissioning stop];

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test013_CommissioningOperationConcatenatedPayload
{
    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * params = [[MTRCommissioningParameters alloc] init];

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation1];

    [self startServerAppWithPayload:kOnboardingPayload1];

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kConcatenatedPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNotNil(commissioning.matchedPayload);
    XCTAssertEqualObjects(commissioning.matchedPayload,
        [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload1 error:nil]);

    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation2];

    [self startServerAppWithPayload:kOnboardingPayload2];

    commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                             setupPayload:kConcatenatedPayload
                                                                 delegate:commissioningDelegate
                                                                    queue:callbackQueue];

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNotNil(commissioning.matchedPayload);
    XCTAssertEqualObjects(commissioning.matchedPayload,
        [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:nil]);
}

- (void)test014_CommissioningOperationStopDuringAttestation
{
    [self startServerApp];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * params = [[MTRCommissioningParameters alloc] init];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning stopped"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation];
    commissioningDelegate.expectFailure = YES;

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    commissioningDelegate.attestationHandler = ^(dispatch_block_t completion) {
        [commissioning stop];
        completion();
    };

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test015_CommissioningOperationStopAfterPASE
{
    [self startServerApp];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * params = [[MTRCommissioningParameters alloc] init];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning stopped"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegateWithPASEHandler alloc] initWithExpectation:expectation
                                                                                                                   handler:^(MTRCommissioningOperation * commissioning, NSError * _Nullable error) {
                                                                                                                       [commissioning stop];
                                                                                                                   }];
    commissioningDelegate.expectFailure = YES;

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test016_CommissioningWhileCommissioningOperationInProgress
{
    // Make sure there are two separate apps, so we don't get errors just
    // because discovery/PASE fails.
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * params = [[MTRCommissioningParameters alloc] init];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation];

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload1
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    commissioningDelegate.attestationHandler = ^(dispatch_block_t completion) {
        dispatch_queue_t innerQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

        // Trying to setupCommissioningSessionWithPayload: should fail, since we
        // are in the middle of another commissioning.
        XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 failed"];
        __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation1
                                                                                     attestationDelegate:nil
                                                                                       failSafeExtension:nil];
        [sController setDeviceControllerDelegate:controllerDelegate queue:innerQueue];

        NSError * error;
        __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
        XCTAssertNil(error);
        XCTAssertNotNil(payload);

        BOOL ok = [sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error];
        // The error is delivered async.
        XCTAssertNil(error);
        XCTAssertTrue(ok);

        [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
        XCTAssertNotNil(controllerDelegate.commissioningCompleteError);

        // Trying to kick off another MTRCommissioningOperation should fail as well.
        XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 failed"];
        __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation2];
        commissioningDelegate.expectFailure = YES;

        __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                               setupPayload:kOnboardingPayload2
                                                                                   delegate:commissioningDelegate
                                                                                      queue:innerQueue];
        [commissioning startWithController:sController];
        [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];

        completion();
    };

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test017_CommissioningWhileSetupCommissioningSessionInProgress
{
    // Make sure there are two separate apps, so we don't get errors just
    // because discovery/PASE fails.
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type attestationCallback = ^{
        dispatch_queue_t innerQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

        // Trying to kick off an MTRCommissioningOperation should fail.
        XCTestExpectation * failExpectation = [self expectationWithDescription:@"Commissioning failed"];
        __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:failExpectation];
        commissioningDelegate.expectFailure = YES;

        __auto_type * params = [[MTRCommissioningParameters alloc] init];
        __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                               setupPayload:kOnboardingPayload2
                                                                                   delegate:commissioningDelegate
                                                                                      queue:innerQueue];
        [commissioning startWithController:sController];
        [self waitForExpectations:@[ failExpectation ] timeout:kPairingTimeoutInSeconds];
    };
    __auto_type * attestationDelegate = [[NoOpAttestationDelegate alloc] initWithCallback:attestationCallback
                                                                       blockCommissioning:NO];

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning 1 complete"];
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation
                                                                                 attestationDelegate:attestationDelegate
                                                                                   failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate queue:callbackQueue];
    self.controllerDelegate = controllerDelegate;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload1 error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(payload);

    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate.commissioningCompleteError);

    // And now MTRCommissioningOperation should work, since our first
    // commissioning is done.
    expectation = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation];

    __auto_type * params = [[MTRCommissioningParameters alloc] init];
    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload2
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];
    [commissioning startWithController:sController];
    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (void)test018_CommissionAfterStopWhenCommissioningSessionSetUp
{
    // Make sure there are two separate apps, so we don't get errors just
    // because discovery/PASE fails.
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * attestationDelegate = [[NoOpAttestationDelegate alloc] initWithExpectation:nil
                                                                          blockCommissioning:NO];

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 completed"];
    __auto_type * controllerDelegate1 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation1
                                                                                  attestationDelegate:attestationDelegate
                                                                                    failSafeExtension:nil];
    __auto_type nodeIDForFirstCommissioning = ++sDeviceId;
    XCTestExpectation * pausedExpectation = [self expectationWithDescription:@"Commissioning 1 paused"];
    controllerDelegate1.commissioningSessionHandler = ^BOOL(NSError * _Nullable error) {
        XCTAssertNil(error);
        [pausedExpectation fulfill];
        return NO;
    };
    [sController setDeviceControllerDelegate:controllerDelegate1 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate1;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload1 error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(payload);

    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(nodeIDForFirstCommissioning) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ pausedExpectation ] timeout:kPairingTimeoutInSeconds];

    // An attempt to start another commissioning now should fail, since we are
    // in the middle of a commissioning already.
    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * controllerDelegate2 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation2
                                                                                  attestationDelegate:attestationDelegate
                                                                                    failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate2 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate2;

    payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(payload);

    BOOL ok = [sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error];
    // The error is delivered async.
    XCTAssertNil(error);
    XCTAssertTrue(ok);

    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNotNil(controllerDelegate2.commissioningCompleteError);

    // Stopping the old commissioning and starting a new one should work,
    // though.  We have to reset the original controller delegate to get
    // notified about it, though.
    [sController setDeviceControllerDelegate:controllerDelegate1 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate1;
    ok = [sController cancelCommissioningForNodeID:@(nodeIDForFirstCommissioning) error:&error];
    XCTAssertNil(error);
    XCTAssertTrue(ok);

    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    // Should have failed first commissioning (we canceled it).
    XCTAssertNotNil(controllerDelegate1.commissioningCompleteError);

    XCTestExpectation * expectation3 = [self expectationWithDescription:@"Commissioning 3 complete"];
    __auto_type * controllerDelegate3 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation3
                                                                                  attestationDelegate:attestationDelegate
                                                                                    failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate3 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate3;

    ok = [sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error];
    XCTAssertNil(error);
    XCTAssertTrue(ok);

    [self waitForExpectations:@[ expectation3 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate3.commissioningCompleteError);
}

- (void)test019_CommissioningFailureReportsNetworkCommissioningInfo
{
    __auto_type * expectation = [self expectationWithDescription:@"Commissioning complete"];
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation attestationDelegate:nil failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate queue:dispatch_get_main_queue()];

    [sController unitTestReportCommissioningFailureForNodeID:@(sDeviceId)
                                  networkCommissioningStatus:@(MTRNetworkCommissioningStatusAuthFailure)
                                    connectNetworkErrorValue:@(-5)
                                                   debugText:@"Wrong password"];
    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];

    NSError * error = controllerDelegate.commissioningCompleteError;
    XCTAssertEqualObjects(error.userInfo[MTRNetworkCommissioningStatusKey], @(MTRNetworkCommissioningStatusAuthFailure));
    XCTAssertEqualObjects(error.userInfo[MTRNetworkCommissioningConnectErrorValueKey], @(-5));
    XCTAssertEqualObjects(error.userInfo[MTRNetworkCommissioningDebugTextKey], @"Wrong password");

    expectation = [self expectationWithDescription:@"Commissioning complete without network commissioning info"];
    controllerDelegate.expectation = expectation;
    [sController unitTestReportCommissioningFailureForNodeID:@(sDeviceId) networkCommissioningStatus:nil connectNetworkErrorValue:nil debugText:nil];
    [self waitForExpectations:@[ expectation ] timeout:kTimeoutInSeconds];

    error = controllerDelegate.commissioningCompleteError;
    XCTAssertNotNil(error);
    XCTAssertNil(error.userInfo[MTRNetworkCommissioningStatusKey]);
    XCTAssertNil(error.userInfo[MTRNetworkCommissioningConnectErrorValueKey]);
    XCTAssertNil(error.userInfo[MTRNetworkCommissioningDebugTextKey]);

    __auto_type * metricsDelegate = [[MTRPairingTestMetricsControllerDelegate alloc] init];
    metricsDelegate.expectation = [self expectationWithDescription:@"Commissioning complete with metrics"];
    [sController setDeviceControllerDelegate:metricsDelegate queue:dispatch_get_main_queue()];
    [sController unitTestReportCommissioningFailureForNodeID:@(sDeviceId)
                                  networkCommissioningStatus:@(MTRNetworkCommissioningStatusNetworkNotFound)
                                    connectNetworkErrorValue:nil
                                                   debugText:@"No such network"];
    [self waitForExpectations:@[ metricsDelegate.expectation ] timeout:kTimeoutInSeconds];

    error = metricsDelegate.commissioningCompleteError;
    XCTAssertEqualObjects(error.userInfo[MTRNetworkCommissioningStatusKey], @(MTRNetworkCommissioningStatusNetworkNotFound));
    XCTAssertNil(error.userInfo[MTRNetworkCommissioningConnectErrorValueKey]);
    XCTAssertEqualObjects(error.userInfo[MTRNetworkCommissioningDebugTextKey], @"No such network");
}

- (void)test020_PairDeviceWithBadChecksumReportsIntegrityCheckFailed
{
    NSError * error;
    XCTAssertFalse([sController pairDevice:sDeviceId onboardingPayload:@"641286075300001000017" error:&error]);
    XCTAssertEqualObjects(error.domain, MTRErrorDomain);
    XCTAssertEqual(error.code, MTRErrorCodeIntegrityCheckFailed);

    error = nil;
    XCTAssertFalse([sController pairDevice:sDeviceId onboardingPayload:@"MT:M5L90MP500K64J0000?" error:&error]);
    XCTAssertEqualObjects(error.domain, MTRErrorDomain);
    XCTAssertEqual(error.code, MTRErrorCodeInvalidIntegerValue);
}

- (void)doAttestationFailureTestWithDelegate:(id<MTRDeviceAttestationDelegate>)attestationDelegate
                                 expectation:(XCTestExpectation *)attestationExpectation
                            attestationError:(NSError * (^)(void) )attestationError
{
    BOOL started = [self startAppWithName:@"all-clusters"
                                arguments:@[
                                    @"--dac_provider",
                                    [self absolutePathFor:@"credentials/development/commissioner_dut/invalid_paa/test_case_vector.json"],
                                ]
                                  payload:kOnboardingPayload];
    XCTAssertTrue(started);

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning complete"];
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation
                                                                                 attestationDelegate:attestationDelegate
                                                                                   failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL)];
    self.controllerDelegate = controllerDelegate;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ attestationExpectation, expectation ] timeout:kPairingTimeoutInSeconds];

    // 101 is AttestationVerificationResult::kPaaNotFound.
    NSError * attestationFailure = attestationError();
    XCTAssertEqualObjects(attestationFailure.domain, MTRErrorDomain);
    XCTAssertEqual(attestationFailure.code, MTRErrorCodeIntegrityCheckFailed);
    XCTAssertEqualObjects(attestationFailure.userInfo[MTRAttestationVerificationResultKey], @(101));
    XCTAssertEqualObjects(attestationFailure.userInfo[MTRDeviceBasicInformationVendorIDKey], @(0xFFF1));
    XCTAssertEqualObjects(attestationFailure.userInfo[MTRDeviceBasicInformationProductIDKey], @(0x8000));

    NSError * commissioningError = controllerDelegate.commissioningCompleteError;
    XCTAssertEqualObjects(commissioningError.domain, MTRErrorDomain);
    XCTAssertEqualObjects(commissioningError.userInfo[MTRAttestationVerificationResultKey], @(101));
}

- (void)test021_AttestationFailureReportsVerificationResult
{
    __auto_type * attestationDelegate = [[FailedAttestationDelegate alloc] init];
    attestationDelegate.expectation = [self expectationWithDescription:@"Attestation delegate called"];
    [self doAttestationFailureTestWithDelegate:attestationDelegate
                                   expectation:attestationDelegate.expectation
                              attestationError:^{
                                  return attestationDelegate.attestationError;
                              }];
}

- (void)test022_AttestationFailedCallbackReportsVerificationResult
{
    __auto_type * attestationDelegate = [[FailedOnlyAttestationDelegate alloc] init];
    attestationDelegate.expectation = [self expectationWithDescription:@"Attestation failed delegate called"];
    [self doAttestationFailureTestWithDelegate:attestationDelegate
                                   expectation:attestationDelegate.expectation
                              attestationError:^{
                                  return attestationDelegate.attestationError;
                              }];
}

#pragma mark - Commissioning activity

- (MTRPairingTestActivityObserver *)installActivityObserver
{
    __auto_type * observer = [[MTRPairingTestActivityObserver alloc] init];
    MTRSetCommissioningActivityObserverForTesting(observer);
    return observer;
}

// Waits long enough for a late duplicate begin or end to arrive before the caller counts.
- (void)settleActivityWithInvertedExpectations:(NSArray<XCTestExpectation *> *)expectations
{
    XCTestExpectation * settled = [self expectationWithDescription:@"Activity settled"];
    settled.inverted = YES;
    [self waitForExpectations:[expectations arrayByAddingObject:settled] timeout:kActivitySettleSeconds];
}

- (void)settleActivity
{
    [self settleActivityWithInvertedExpectations:@[]];
}

- (void)waitForActivityEndCount:(NSUInteger)count observer:(MTRPairingTestActivityObserver *)observer timeout:(NSTimeInterval)timeout
{
    __auto_type * predicate = [NSPredicate predicateWithBlock:^BOOL(id object, NSDictionary * bindings) {
        return observer.ends.count >= count;
    }];
    XCTestExpectation * expectation = [[XCTNSPredicateExpectation alloc] initWithPredicate:predicate object:nil];
    [self waitForExpectations:@[ expectation ] timeout:timeout];
}

- (MTRPairingTestActivityEvent *)assertOneActivitySessionIn:(MTRPairingTestActivityObserver *)observer outcome:(MTRCommissioningActivityOutcome)outcome
{
    __auto_type * events = observer.events;
    __auto_type * begins = observer.begins;
    __auto_type * ends = observer.ends;
    XCTAssertEqual(begins.count, 1, @"events: %@", events);
    XCTAssertEqual(ends.count, 1, @"events: %@", events);
    XCTAssertEqualObjects(ends[0].sessionID, begins[0].sessionID);
    XCTAssertLessThan([events indexOfObject:begins[0]], [events indexOfObject:ends[0]]);
    XCTAssertNotEqual([begins[0].timestamp compare:ends[0].timestamp], NSOrderedDescending);
    XCTAssertEqual(ends[0].outcome, outcome, @"events: %@", events);
    return begins[0];
}

- (MTRDeviceController *)createActivityTestController
{
    __auto_type * keys = [[MTRTestKeys alloc] init];
    __auto_type * params = [[MTRDeviceControllerStartupParams alloc] initWithIPK:keys.ipk fabricID:@(1) nocSigner:keys];
    params.vendorID = @(kTestVendorId);
    MTRDeviceController * controller = [[MTRDeviceControllerFactory sharedInstance] createControllerOnNewFabric:params error:nil];
    XCTAssertNotNil(controller);
    return controller;
}

- (void)test023_CommissioningActivityCompletedForPayloadPairing
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];

    __auto_type * nodeID = @(++sDeviceId);
    XCTestExpectation * completed = [self expectationWithDescription:@"Commissioning complete"];
    __block NSError * completionError;
    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
        XCTAssertNil(error);
        // The legacy API turns network scans off, so this must not make the hint Thread.
        __auto_type * params = [[MTRCommissioningParameters alloc] init];
        params.forceThreadScan = YES;
        XCTAssertTrue([controller commissionNodeWithID:nodeID commissioningParams:params error:nil]);
    };
    delegate.completionHandler = ^(NSError * _Nullable error, NSNumber * _Nullable completedNodeID) {
        completionError = error;
        [completed fulfill];
    };
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:nodeID error:&error]);

    [self waitForExpectations:@[ completed ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(completionError);
    [self settleActivity];

    __auto_type * begin = [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCompleted];
    XCTAssertEqual(begin.networkHint, MTRCommissioningActivityNetworkHintUnknown);
}

- (void)test024_CommissioningActivityFailedForWrongPasscode
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];

    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:nil];
    XCTestExpectation * paseDone = [self expectationWithDescription:@"PASE done"];
    __block NSError * paseError;
    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
        paseError = error;
        [paseDone fulfill];
    };
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    NSError * error;
    XCTAssertTrue([sController pairDevice:++sDeviceId
                                  address:@"::1"
                                     port:ServerAppPortForDiscriminator(payload.discriminator)
                             setupPINCode:payload.setupPasscode.unsignedIntValue + 1
                                    error:&error],
        @"%@", error);

    [self waitForExpectations:@[ paseDone ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNotNil(paseError);
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeFailed];
}

- (void)test025_CommissioningActivityCancelledDuringDiscovery
{
    __auto_type * observer = [self installActivityObserver];

    __auto_type * delegate = [[MTRPairingTestMetricsControllerDelegate alloc] init];
    delegate.expectation = [self expectationWithDescription:@"Commissioning complete"];
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    __auto_type * nodeID = @(++sDeviceId);
    NSError * error;
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:UndiscoverablePayload() newNodeID:nodeID error:&error], @"%@", error);
    XCTAssertTrue([sController cancelCommissioningForNodeID:nodeID error:&error], @"%@", error);

    [self waitForExpectations:@[ delegate.expectation ] timeout:kTimeoutInSeconds];
    // The client sees the bridge's assumed timeout for a cancel during discovery.
    XCTAssertEqualObjects(delegate.commissioningCompleteError.domain, MTRErrorDomain);
    XCTAssertEqual(delegate.commissioningCompleteError.code, MTRErrorCodeTimeout);
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test026_CommissioningActivityCancelledAfterPASE
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];

    XCTestExpectation * stopped = [self expectationWithDescription:@"Commissioning stopped"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegateWithPASEHandler alloc] initWithExpectation:stopped
                                                                                                                   handler:^(MTRCommissioningOperation * commissioning, NSError * _Nullable error) {
                                                                                                                       [commissioning stop];
                                                                                                                   }];
    commissioningDelegate.expectFailure = YES;

    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                           setupPayload:kOnboardingPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];
    [commissioning startWithController:sController];

    [self waitForExpectations:@[ stopped ] timeout:kPairingTimeoutInSeconds];
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test027_CommissioningActivityCancelledByShutdownDuringDiscovery
{
    __auto_type * observer = [self installActivityObserver];
    __auto_type * controller = [self createActivityTestController];

    NSError * error;
    XCTAssertTrue([controller setupCommissioningSessionWithPayload:UndiscoverablePayload() newNodeID:@(++sDeviceId) error:&error], @"%@", error);
    [controller shutdown];
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test028_CommissioningActivityCancelledByShutdownDuringPASE
{
    __auto_type * observer = [self installActivityObserver];
    __auto_type * controller = [self createActivityTestController];

    // Nothing listens on this port, so PASE stays in progress until shutdown aborts it.
    __block atomic_bool sawPASEAbort = false;
    MTRSetLogCallback(MTRLogTypeDetail, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:@"Setup in progress, stopping setup before shutting down"]) {
            atomic_store(&sawPASEAbort, true);
        }
    });

    NSError * error;
    XCTAssertTrue([controller pairDevice:++sDeviceId
                                 address:@"::1"
                                    port:ServerAppPortForDiscriminator(UndiscoverablePayload().discriminator)
                            setupPINCode:20202021
                                   error:&error],
        @"%@", error);
    [controller shutdown];
    MTRSetLogCallback(0, nil);
    XCTAssertTrue(atomic_load(&sawPASEAbort));
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test029_CommissioningActivityFailedWhenOperationCommissionStepFails
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];

    XCTestExpectation * failed = [self expectationWithDescription:@"Commissioning failed"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:failed];
    commissioningDelegate.expectFailure = YES;

    __auto_type * params = [[MTRCommissioningParameters alloc] init];
    params.acceptedTermsAndConditions = @(UINT16_MAX + 1);
    params.acceptedTermsAndConditionsVersion = @(1);
    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload
                                                                               delegate:commissioningDelegate
                                                                                  queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];
    [commissioning startWithController:sController];

    [self waitForExpectations:@[ failed ] timeout:kPairingTimeoutInSeconds];
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeFailed];
}

- (void)test030_CommissioningActivityNoBeginWhenSuspended
{
    __auto_type * observer = [self installActivityObserver];
    __auto_type * controller = [self createActivityTestController];
    [controller suspend];

    NSError * error;
    XCTAssertFalse([controller setupCommissioningSessionWithPayload:UndiscoverablePayload() newNodeID:@(++sDeviceId) error:&error]);

    XCTestExpectation * failed = [self expectationWithDescription:@"Commissioning failed"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:failed];
    commissioningDelegate.expectFailure = YES;
    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                           setupPayload:[UndiscoverablePayload() manualEntryCode]
                                                                               delegate:commissioningDelegate
                                                                                  queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];
    [commissioning startWithController:controller];
    [self waitForExpectations:@[ failed ] timeout:kTimeoutInSeconds];

    [controller shutdown];
    [self settleActivity];
    XCTAssertEqualObjects(observer.events, @[]);
}

- (void)test031_CommissioningActivityNoBeginWhileBusy
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];
    __auto_type * observer = [self installActivityObserver];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL);
    __auto_type * params = [[MTRCommissioningParameters alloc] init];

    XCTestExpectation * completed = [self expectationWithDescription:@"Commissioning complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:completed];
    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                           setupPayload:kOnboardingPayload1
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];

    commissioningDelegate.attestationHandler = ^(dispatch_block_t completion) {
        dispatch_queue_t innerQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL);

        XCTestExpectation * legacyFailed = [self expectationWithDescription:@"Legacy commissioning failed"];
        __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:legacyFailed
                                                                                     attestationDelegate:nil
                                                                                       failSafeExtension:nil];
        [sController setDeviceControllerDelegate:controllerDelegate queue:innerQueue];
        __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:nil];
        XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:nil]);
        [self waitForExpectations:@[ legacyFailed ] timeout:kPairingTimeoutInSeconds];

        XCTestExpectation * operationFailed = [self expectationWithDescription:@"Second operation failed"];
        __auto_type * busyDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:operationFailed];
        busyDelegate.expectFailure = YES;
        __auto_type * busyCommissioning = [[MTRCommissioningOperation alloc] initWithParameters:params
                                                                                   setupPayload:kOnboardingPayload2
                                                                                       delegate:busyDelegate
                                                                                          queue:innerQueue];
        [busyCommissioning startWithController:sController];
        [self waitForExpectations:@[ operationFailed ] timeout:kPairingTimeoutInSeconds];

        completion();
    };

    [commissioning startWithController:sController];

    [self waitForExpectations:@[ completed ] timeout:kPairingTimeoutInSeconds];
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCompleted];
}

- (void)test032_CommissioningActivityIndependentSessionsPerNode
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];
    __auto_type * observer = [self installActivityObserver];

    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    NSArray<NSString *> * onboardingPayloads = @[ kOnboardingPayload1, kOnboardingPayload2 ];
    NSMutableArray<NSNumber *> * nodeIDs = [NSMutableArray array];
    for (NSString * onboardingPayload in onboardingPayloads) {
        __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:onboardingPayload error:nil];
        __auto_type * nodeID = @(++sDeviceId);
        [nodeIDs addObject:nodeID];

        XCTestExpectation * paseDone = [self expectationWithDescription:@"PASE done"];
        delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
            XCTAssertNil(error);
            [paseDone fulfill];
        };
        NSError * error;
        XCTAssertTrue([sController pairDevice:nodeID.unsignedLongLongValue
                                      address:@"::1"
                                         port:ServerAppPortForDiscriminator(payload.discriminator)
                                 setupPINCode:payload.setupPasscode.unsignedIntValue
                                        error:&error],
            @"%@", error);
        [self waitForExpectations:@[ paseDone ] timeout:kPairingTimeoutInSeconds];
    }
    delegate.paseHandler = nil;

    for (NSNumber * nodeID in nodeIDs) {
        XCTestExpectation * completed = [self expectationWithDescription:@"Commissioning complete"];
        __block NSError * completionError;
        delegate.completionHandler = ^(NSError * _Nullable error, NSNumber * _Nullable completedNodeID) {
            completionError = error;
            [completed fulfill];
        };
        NSError * error;
        XCTAssertTrue([sController commissionNodeWithID:nodeID commissioningParams:[[MTRCommissioningParameters alloc] init] error:&error], @"%@", error);
        [self waitForExpectations:@[ completed ] timeout:kPairingTimeoutInSeconds];
        XCTAssertNil(completionError);
    }
    [self settleActivity];

    __auto_type * events = observer.events;
    __auto_type * begins = observer.begins;
    __auto_type * ends = observer.ends;
    XCTAssertEqual(begins.count, 2, @"events: %@", events);
    XCTAssertEqual(ends.count, 2, @"events: %@", events);
    XCTAssertNotEqualObjects(begins[0].sessionID, begins[1].sessionID);
    for (NSUInteger i = 0; i < 2; ++i) {
        XCTAssertEqualObjects(ends[i].sessionID, begins[i].sessionID, @"events: %@", events);
        XCTAssertEqual(ends[i].outcome, MTRCommissioningActivityOutcomeCompleted);
    }
}

- (void)test033_CommissioningActivityNewBeginForLiveNodeCancelsOldSession
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];

    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:nil];
    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    XCTestExpectation * paseDone = [self expectationWithDescription:@"PASE done"];
    delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
        XCTAssertNil(error);
        [paseDone fulfill];
    };
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    __auto_type nodeID = ++sDeviceId;
    uint16_t port = ServerAppPortForDiscriminator(payload.discriminator);
    NSError * error;
    XCTAssertTrue([sController pairDevice:nodeID address:@"::1" port:port setupPINCode:payload.setupPasscode.unsignedIntValue error:&error], @"%@", error);
    [self waitForExpectations:@[ paseDone ] timeout:kPairingTimeoutInSeconds];

    delegate.paseHandler = nil;
    XCTAssertTrue([sController pairDevice:nodeID address:@"::1" port:port setupPINCode:payload.setupPasscode.unsignedIntValue error:&error], @"%@", error);
    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeID) error:&error], @"%@", error);
    [self settleActivity];

    __auto_type * events = observer.events;
    __auto_type * begins = observer.begins;
    __auto_type * ends = observer.ends;
    XCTAssertEqual(begins.count, 2, @"events: %@", events);
    XCTAssertEqual(ends.count, 2, @"events: %@", events);
    XCTAssertNotEqualObjects(begins[0].sessionID, begins[1].sessionID);
    XCTAssertEqualObjects(ends[0].sessionID, begins[0].sessionID);
    XCTAssertLessThan([events indexOfObject:ends[0]], [events indexOfObject:begins[1]]);
    XCTAssertEqualObjects(ends[1].sessionID, begins[1].sessionID);
    XCTAssertEqual(ends[0].outcome, MTRCommissioningActivityOutcomeCancelled);
    XCTAssertEqual(ends[1].outcome, MTRCommissioningActivityOutcomeCancelled);
}

- (void)test035_CommissioningActivityDiscoveredBleDeviceCancelled
{
    [self.class.mockCoreBluetooth reset];
    __auto_type * observer = [self installActivityObserver];

    XCTestExpectation * found = [self expectationWithDescription:@"Found BLE device"];
    found.assertForOverFulfill = NO;
    __block MTRCommissionableBrowserResult * discoveredDevice;
    __auto_type * browserDelegate = [[MTRPairingTestBrowserDelegate alloc] init];
    browserDelegate.onFound = ^(MTRCommissionableBrowserResult * result) {
        if (discoveredDevice == nil && [result.instanceName isEqualToString:@"BLE"]) {
            discoveredDevice = result;
            [found fulfill];
        }
    };
    [self addTeardownBlock:^{
        [sController stopBrowseForCommissionables];
    }];
    XCTAssertTrue([sController startBrowseForCommissionables:browserDelegate queue:dispatch_get_main_queue()]);
    [self.class.mockCoreBluetooth addMockCommissionableMatterDeviceWithIdentifier:[NSUUID UUID] vendorID:@0xfff1 productID:@0x1234 discriminator:@0x444];
    [self waitForExpectations:@[ found ] timeout:kTimeoutInSeconds];

    __auto_type * nodeID = @(++sDeviceId);
    __auto_type * payload = [[MTRSetupPayload alloc] initWithSetupPasscode:@54321 discriminator:@0x444];
    NSError * error;
    XCTAssertTrue([sController setupCommissioningSessionWithDiscoveredDevice:discoveredDevice payload:payload newNodeID:nodeID error:&error], @"%@", error);
    XCTAssertTrue([sController cancelCommissioningForNodeID:nodeID error:&error], @"%@", error);
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test036_CommissioningActivityLegacyCommissionFailureStaysLiveUntilCancel
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];

    __auto_type * nodeID = @(++sDeviceId);
    XCTestExpectation * paseDone = [self expectationWithDescription:@"PASE done"];
    __block BOOL commissionStarted = YES;
    XCTestExpectation * completed = [self expectationWithDescription:@"Commissioning complete"];
    __block NSError * completionError;
    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
        XCTAssertNil(error);
        __auto_type * params = [[MTRCommissioningParameters alloc] init];
        params.acceptedTermsAndConditions = @(UINT16_MAX + 1);
        params.acceptedTermsAndConditionsVersion = @(1);
        commissionStarted = [controller commissionNodeWithID:nodeID commissioningParams:params error:nil];
        [paseDone fulfill];
    };
    delegate.completionHandler = ^(NSError * _Nullable error, NSNumber * _Nullable completedNodeID) {
        completionError = error;
        [completed fulfill];
    };
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:nodeID error:&error]);
    [self waitForExpectations:@[ paseDone ] timeout:kPairingTimeoutInSeconds];
    [self settleActivity];
    __auto_type * eventsBeforeCancel = observer.events;

    XCTAssertTrue([sController cancelCommissioningForNodeID:nodeID error:&error], @"%@", error);
    [self waitForExpectations:@[ completed ] timeout:kTimeoutInSeconds];
    XCTAssertFalse(commissionStarted);
    XCTAssertEqual(eventsBeforeCancel.count, 1, @"events: %@", eventsBeforeCancel);
    XCTAssertTrue(eventsBeforeCancel[0].isBegin);
    XCTAssertEqual(completionError.code, MTRErrorCodeCancelled);
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test037_CommissioningActivityHintFromStartParameters
{
    __auto_type * observer = [self installActivityObserver];
    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL);

    __auto_type * withDataset = [[MTRCommissioningParameters alloc] init];
    withDataset.threadOperationalDataset = [NSMutableData dataWithLength:16];
    __auto_type * withThreadScan = [[MTRCommissioningParameters alloc] init];
    withThreadScan.forceThreadScan = YES;

    NSArray * cases = @[
        @[ withDataset, @(MTRCommissioningActivityNetworkHintThread) ],
        @[ withThreadScan, @(MTRCommissioningActivityNetworkHintThread) ],
        @[ [[MTRCommissioningParameters alloc] init], @(MTRCommissioningActivityNetworkHintUnknown) ],
    ];
    NSUInteger index = 0;
    for (NSArray * testCase in cases) {
        XCTestExpectation * stopped = [self expectationWithDescription:@"Commissioning stopped"];
        __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:stopped];
        commissioningDelegate.expectFailure = YES;
        __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:testCase[0]
                                                                               setupPayload:[UndiscoverablePayload() manualEntryCode]
                                                                                   delegate:commissioningDelegate
                                                                                      queue:callbackQueue];
        [commissioning startWithController:sController];
        [commissioning stop];
        [self waitForExpectations:@[ stopped ] timeout:kTimeoutInSeconds];

        __auto_type * begins = observer.begins;
        XCTAssertEqual(begins.count, index + 1, @"events: %@", observer.events);
        XCTAssertEqual(begins[index].networkHint, [testCase[1] unsignedCharValue], @"case %lu", (unsigned long) index);
        ++index;
    }
}

- (void)test038_CommissioningActivitySessionIDIsRandomPerAttempt
{
    __auto_type * observer = [self installActivityObserver];
    __auto_type * delegate = [[MTRPairingTestMetricsControllerDelegate alloc] init];
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    NSMutableArray<NSNumber *> * nodeIDs = [NSMutableArray array];
    for (int i = 0; i < 2; ++i) {
        __auto_type * nodeID = @(++sDeviceId);
        [nodeIDs addObject:nodeID];
        delegate.expectation = [self expectationWithDescription:@"Commissioning complete"];
        NSError * error;
        XCTAssertTrue([sController setupCommissioningSessionWithPayload:UndiscoverablePayload() newNodeID:nodeID error:&error], @"%@", error);
        XCTAssertTrue([sController cancelCommissioningForNodeID:nodeID error:&error], @"%@", error);
        [self waitForExpectations:@[ delegate.expectation ] timeout:kTimeoutInSeconds];
    }
    [self settleActivity];

    __auto_type * begins = observer.begins;
    XCTAssertEqual(begins.count, 2, @"events: %@", observer.events);
    XCTAssertEqual(observer.ends.count, 2, @"events: %@", observer.events);
    XCTAssertNotEqualObjects(begins[0].sessionID, begins[1].sessionID);
    for (MTRPairingTestActivityEvent * begin in begins) {
        uuid_t bytes;
        [begin.sessionID getUUIDBytes:bytes];
        for (NSNumber * nodeID in nodeIDs) {
            uint64_t node = nodeID.unsignedLongLongValue;
            uint64_t swapped = CFSwapInt64(node);
            XCTAssertNotEqual(memcmp(bytes, &node, sizeof(node)), 0);
            XCTAssertNotEqual(memcmp(bytes + 8, &node, sizeof(node)), 0);
            XCTAssertNotEqual(memcmp(bytes, &swapped, sizeof(swapped)), 0);
            XCTAssertNotEqual(memcmp(bytes + 8, &swapped, sizeof(swapped)), 0);
        }
    }
}

- (void)test039_CommissioningActivityEndsAfterOperationReleasedOnPASEFailure
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];
    __auto_type * controller = [self createActivityTestController];

    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:nil];
    payload.setupPasscode = @(payload.setupPasscode.unsignedIntValue + 1);

    XCTestExpectation * notified = [self expectationWithDescription:@"Released operation's delegate notified"];
    notified.inverted = YES;
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:notified];
    commissioningDelegate.expectFailure = YES;
    __weak MTRCommissioningOperation * weakCommissioning;
    @autoreleasepool {
        __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                               setupPayload:[payload qrCodeString:nil]
                                                                                   delegate:commissioningDelegate
                                                                                      queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];
        weakCommissioning = commissioning;
        [commissioning startWithController:controller];
    }

    // Discovery keeps retrying the wrong passcode until its timeout, so allow for that timeout.
    [self waitForActivityEndCount:1 observer:observer timeout:2 * kPairingTimeoutInSeconds];
    [self settleActivityWithInvertedExpectations:@[ notified ]];
    XCTAssertNil(weakCommissioning);

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeFailed];
    [controller shutdown];
}

- (void)test040_CommissioningActivityEndsAfterOperationReleasedOnCompletion
{
    [self startServerApp];
    __auto_type * observer = [self installActivityObserver];
    __auto_type * controller = [self createActivityTestController];

    XCTestExpectation * notified = [self expectationWithDescription:@"Released operation's delegate notified"];
    notified.inverted = YES;
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:notified];
    __block MTRCommissioningOperation * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                                                 setupPayload:kOnboardingPayload
                                                                                                     delegate:commissioningDelegate
                                                                                                        queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];
    __weak MTRCommissioningOperation * weakCommissioning = commissioning;
    commissioningDelegate.attestationHandler = ^(dispatch_block_t completion) {
        completion();
        commissioning = nil;
    };
    [commissioning startWithController:controller];

    [self waitForActivityEndCount:1 observer:observer timeout:kPairingTimeoutInSeconds];
    [self settleActivityWithInvertedExpectations:@[ notified ]];
    XCTAssertNil(weakCommissioning);

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCompleted];
    [controller shutdown];
}

#ifdef DEBUG
// Browses for the server app started with payload and gives the result interfaceCount interfaces that resolve to it.
- (MTRCommissionableBrowserResult *)discoverServerAppWithPayload:(MTRSetupPayload *)payload interfaceCount:(NSUInteger)interfaceCount
{
    XCTestExpectation * found = [self expectationWithDescription:@"Found DNS-SD device"];
    found.assertForOverFulfill = NO;
    __block MTRCommissionableBrowserResult * discoveredDevice;
    __auto_type * browserDelegate = [[MTRPairingTestBrowserDelegate alloc] init];
    browserDelegate.onFound = ^(MTRCommissionableBrowserResult * result) {
        if (discoveredDevice == nil && ![result.instanceName isEqualToString:@"BLE"] && [result.discriminator isEqualToNumber:payload.discriminator]) {
            discoveredDevice = result;
            [found fulfill];
        }
    };
    [self addTeardownBlock:^{
        [sController stopBrowseForCommissionables];
    }];
    XCTAssertTrue([sController startBrowseForCommissionables:browserDelegate queue:dispatch_get_main_queue()]);
    [self waitForExpectations:@[ found ] timeout:kPairingTimeoutInSeconds];

    uint16_t port = ServerAppPortForDiscriminator(payload.discriminator);
    [sController syncRunOnWorkQueue:^{
        MTRCommissionableBrowserResultSetLocalResolutionForTesting(discoveredDevice, port, interfaceCount);
    } error:nil];
    return discoveredDevice;
}

- (void)test041_CommissioningActivityNoBeginForDiscoveredDeviceWhilePASEPending
{
    [self startServerAppWithPayload:kOnboardingPayload2];
    __auto_type * observer = [self installActivityObserver];
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:nil];
    __auto_type * discoveredDevice = [self discoverServerAppWithPayload:payload interfaceCount:1];

    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    // Nothing listens on this port, so node A's PASE stays pending until it is cancelled.
    const uint16_t kUnansweredPort = 9;
    __auto_type nodeA = ++sDeviceId;
    NSError * error;
    XCTAssertTrue([sController pairDevice:nodeA address:@"::1" port:kUnansweredPort setupPINCode:payload.setupPasscode.unsignedIntValue error:&error], @"%@", error);
    [self addTeardownBlock:^{
        [sController cancelCommissioningForNodeID:@(nodeA) error:nil];
    }];

    __auto_type * nodeB = @(++sDeviceId);
    XCTAssertFalse([sController setupCommissioningSessionWithDiscoveredDevice:discoveredDevice payload:payload newNodeID:nodeB error:&error]);
    XCTAssertNotNil(error);

    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeA) error:&error], @"%@", error);
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test042_CommissioningActivityOneSessionForDiscoveredDeviceOnTwoInterfaces
{
    [self startServerAppWithPayload:kOnboardingPayload2];
    __auto_type * observer = [self installActivityObserver];
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:nil];
    // The second interface reaches the pairer while the first one's PASE attempt for the same node is pending.
    __auto_type * discoveredDevice = [self discoverServerAppWithPayload:payload interfaceCount:2];

    XCTestExpectation * paseDone = [self expectationWithDescription:@"PASE done"];
    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
        XCTAssertNil(error);
        [paseDone fulfill];
    };
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    __auto_type * nodeID = @(++sDeviceId);
    NSError * error;
    XCTAssertTrue([sController setupCommissioningSessionWithDiscoveredDevice:discoveredDevice payload:payload newNodeID:nodeID error:&error], @"%@", error);
    [self waitForExpectations:@[ paseDone ] timeout:kPairingTimeoutInSeconds];

    XCTAssertTrue([sController cancelCommissioningForNodeID:nodeID error:&error], @"%@", error);
    [self settleActivity];

    [self assertOneActivitySessionIn:observer outcome:MTRCommissioningActivityOutcomeCancelled];
}

- (void)test043_CommissioningActivityNoBeginForRepeatSetupWhilePASEPending
{
    [self startServerAppWithPayload:kOnboardingPayload2];
    __auto_type * observer = [self installActivityObserver];
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:nil];
    __auto_type * discoveredDevice = [self discoverServerAppWithPayload:payload interfaceCount:1];

    XCTestExpectation * paseDone = [self expectationWithDescription:@"PASE done"];
    __auto_type * delegate = [[MTRPairingTestActivityControllerDelegate alloc] init];
    delegate.paseHandler = ^(MTRDeviceController * controller, NSError * _Nullable error) {
        XCTAssertNil(error);
        [paseDone fulfill];
    };
    [sController setDeviceControllerDelegate:delegate queue:dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL)];

    __auto_type * nodeB = @(++sDeviceId);
    NSError * error;
    XCTAssertTrue([sController setupCommissioningSessionWithDiscoveredDevice:discoveredDevice payload:payload newNodeID:nodeB error:&error], @"%@", error);
    [self addTeardownBlock:^{
        [sController cancelCommissioningForNodeID:nodeB error:nil];
    }];
    [self waitForExpectations:@[ paseDone ] timeout:kPairingTimeoutInSeconds];
    delegate.paseHandler = nil;

    // Nothing listens on this port, so node A's PASE stays pending until it is cancelled.
    const uint16_t kUnansweredPort = 9;
    __auto_type nodeA = ++sDeviceId;
    XCTAssertTrue([sController pairDevice:nodeA address:@"::1" port:kUnansweredPort setupPINCode:payload.setupPasscode.unsignedIntValue error:&error], @"%@", error);
    [self addTeardownBlock:^{
        [sController cancelCommissioningForNodeID:@(nodeA) error:nil];
    }];

    // B's earlier PASE session still exists, so only the pairer can tell that this call started nothing.
    XCTAssertFalse([sController setupCommissioningSessionWithDiscoveredDevice:discoveredDevice payload:payload newNodeID:nodeB error:&error]);
    XCTAssertNotNil(error);

    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeA) error:&error], @"%@", error);
    XCTAssertTrue([sController cancelCommissioningForNodeID:nodeB error:&error], @"%@", error);
    [self settleActivity];

    __auto_type * events = observer.events;
    XCTAssertEqual(observer.begins.count, 2, @"events: %@", events);
    XCTAssertEqual(observer.ends.count, 2, @"events: %@", events);
}

#endif // DEBUG

@end
