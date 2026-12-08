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
#import "MTRSecureCodingTestHelpers.h"
#import "MTRTestCase+ServerAppRunner.h"
#import "MTRTestCase.h"
#import "MTRTestDeclarations.h"
#import "MTRTestKeys.h"
#import "MTRTestStorage.h"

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
// The error of the last failure, if any.
@property (nullable) NSError * failureError;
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
    self.failureError = error;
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
@property (atomic) NSUInteger commissioningCompleteCount;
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
    self.commissioningCompleteCount += 1;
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

// Also takes the nodeID-carrying commissioningComplete callback and records the node ID of the last completion.
@interface MTRPairingNodeIDControllerDelegate : MTRPairingTestControllerDelegate
@property (nullable) NSNumber * commissioningCompleteNodeID;
// Called on the delegate queue after each completion is recorded.
@property (nonatomic, nullable) void (^afterCommissioningComplete)(void);
@end

@implementation MTRPairingNodeIDControllerDelegate
- (void)controller:(MTRDeviceController *)controller
    commissioningComplete:(NSError * _Nullable)error
                   nodeID:(NSNumber * _Nullable)nodeID
{
    self.commissioningCompleteNodeID = nodeID;
    // Keep the base class bookkeeping (error, count, expectation).
    [self controller:controller commissioningComplete:error];
    if (self.afterCommissioningComplete) {
        self.afterCommissioningComplete();
    }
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
    [self doPairingTestWithAttestationDelegate:attestationDelegate failSafeExtension:failSafeExtension startServerApp:startServerApp payload:kOnboardingPayload];
}

- (void)doPairingTestWithAttestationDelegate:(id<MTRDeviceAttestationDelegate>)attestationDelegate failSafeExtension:(NSNumber *)failSafeExtension startServerApp:(BOOL)startServerApp payload:(NSString *)payloadString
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
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:payloadString error:&error];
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
    [self doPairingTestAfterCancellationAtProgress:trigger attestationDelegate:attestationDelegate pairAgainWithPayload:kOnboardingPayload];
}

// pairAgainPayload is the accessory paired after the cancellation; its server app must already be running unless it is
// kOnboardingPayload, which this starts.
- (void)doPairingTestAfterCancellationAtProgress:(NSString *)trigger attestationDelegate:(nullable id<MTRDeviceAttestationDelegate>)attestationDelegate pairAgainWithPayload:(NSString *)pairAgainPayload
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
    [self doPairingTestWithAttestationDelegate:nil failSafeExtension:nil startServerApp:NO payload:pairAgainPayload];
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

- (void)test028_pairingAfterCancellation_SendComplete
{
    // SendComplete goes over the operational session, so the commissionee is not the device being commissioned; cancelling
    // here must still end the commissioning as cancelled. CommissioningComplete may already have reached the first accessory,
    // closing its commissioning window, so pair a second accessory afterwards.
    [self startServerAppWithPayload:kOnboardingPayload2];
    [self doPairingTestAfterCancellationAtProgress:@"Performing next commissioning step 'SendComplete'" attestationDelegate:nil pairAgainWithPayload:kOnboardingPayload2];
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

- (MTRPairingTestControllerDelegate *)_pausedCommissioningForPayload:(NSString *)payloadString nodeID:(uint64_t)nodeID expectation:(XCTestExpectation *)expectation queue:(dispatch_queue_t)callbackQueue
{
    return [self _pausedCommissioningForPayload:payloadString nodeID:nodeID expectation:expectation queue:callbackQueue delegateClass:[MTRPairingTestControllerDelegate class]];
}

- (MTRPairingNodeIDControllerDelegate *)_pausedNodeIDCommissioningForPayload:(NSString *)payloadString nodeID:(uint64_t)nodeID expectation:(XCTestExpectation *)expectation queue:(dispatch_queue_t)callbackQueue
{
    return (MTRPairingNodeIDControllerDelegate *) [self _pausedCommissioningForPayload:payloadString nodeID:nodeID expectation:expectation queue:callbackQueue delegateClass:[MTRPairingNodeIDControllerDelegate class]];
}

- (MTRPairingTestControllerDelegate *)_pausedCommissioningForPayload:(NSString *)payloadString nodeID:(uint64_t)nodeID expectation:(XCTestExpectation *)expectation queue:(dispatch_queue_t)callbackQueue delegateClass:(Class)delegateClass
{
    MTRPairingTestControllerDelegate * controllerDelegate = [[delegateClass alloc] initWithExpectation:expectation
                                                                                   attestationDelegate:nil
                                                                                     failSafeExtension:nil];
    XCTestExpectation * pausedExpectation = [self expectationWithDescription:@"Commissioning paused"];
    controllerDelegate.commissioningSessionHandler = ^BOOL(NSError * _Nullable error) {
        [pausedExpectation fulfill];
        return NO;
    };
    [sController setDeviceControllerDelegate:controllerDelegate queue:callbackQueue];
    self.controllerDelegate = controllerDelegate;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:payloadString error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(nodeID) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ pausedExpectation ] timeout:kPairingTimeoutInSeconds];
    return controllerDelegate;
}

- (void)_assertConnectionClosedFailure:(MTRPairingTestControllerDelegate *)controllerDelegate
{
    NSError * failure = controllerDelegate.commissioningCompleteError;
    XCTAssertEqualObjects(failure.domain, MTRErrorDomain);
    XCTAssertEqual(failure.code, MTRErrorCodeGeneralError);
    XCTAssertEqualObjects(failure.userInfo[@"errorCode"], @(0x3C)); // CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 1);
}

- (void)test019_PASESessionReleasedWhileWaitingAfterPASE
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 failed"];
    __auto_type nodeID1 = ++sDeviceId;
    __auto_type * controllerDelegate1 = [self _pausedNodeIDCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID1 expectation:expectation1 queue:callbackQueue];

    // The commissionee is already released when its session is lost, so ending the commissioning must not go through
    // StopPairing: no StopPairing call and no StopPairing failure may be logged.
    NSString * stopPairingMessage = [NSString stringWithFormat:@"StopPairing called for node ID 0x%016llX", nodeID1];
    NSString * stopPairingFailure = @"Failure while trying to stop the pairing process";
    __block NSUInteger stopPairingLogCount = 0;
    [self addTeardownBlock:^{
        MTRSetLogCallback(0, nil);
    }];
    MTRSetLogCallback(MTRLogTypeProgress, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:stopPairingMessage] || [message containsString:stopPairingFailure]) {
            @synchronized(stopPairingMessage) {
                ++stopPairingLogCount;
            }
        }
    });

    [sController unitTestExpirePASESessions];

    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    MTRSetLogCallback(0, nil);
    [self _assertConnectionClosedFailure:controllerDelegate1];
    // No node was commissioned: exactly one of error and nodeID is nil.
    XCTAssertNil(controllerDelegate1.commissioningCompleteNodeID);
    @synchronized(stopPairingMessage) {
        XCTAssertEqual(stopPairingLogCount, 0);
    }

    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * controllerDelegate2 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation2
                                                                                  attestationDelegate:nil
                                                                                    failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate2 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate2;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate2.commissioningCompleteError);
}

// A cancelled commissioning stays current until its completion is delivered, so a new commissioning started from that
// completion succeeds, and the completion is never delivered while a later commissioning is in progress.
- (void)test020_CommissionFromCompletionOfCancelWhileWaitingAfterPASE
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 canceled"];
    __auto_type nodeIDForFirstCommissioning = ++sDeviceId;
    __auto_type * controllerDelegate = [self _pausedNodeIDCommissioningForPayload:kOnboardingPayload1 nodeID:nodeIDForFirstCommissioning expectation:expectation1 queue:callbackQueue];

    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation2];
    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                           setupPayload:kOnboardingPayload2
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];
    __block NSUInteger completionsBeforeSecondStart = 0;
    __weak MTRPairingNodeIDControllerDelegate * weakControllerDelegate = controllerDelegate;
    dispatch_sync(callbackQueue, ^{
        controllerDelegate.afterCommissioningComplete = ^{
            completionsBeforeSecondStart = weakControllerDelegate.commissioningCompleteCount;
            weakControllerDelegate.afterCommissioningComplete = nil;
            [commissioning startWithController:sController];
        };
    });

    NSError * error;
    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeIDForFirstCommissioning) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation1, expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertEqual(controllerDelegate.commissioningCompleteError.code, MTRErrorCodeCancelled);
    XCTAssertEqual(completionsBeforeSecondStart, 1);
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 1);
}

- (void)test021_PASESessionReleasedAfterCancelForDifferentNodeIDWhileWaitingAfterPASE
{
    [self startServerAppWithPayload:kOnboardingPayload1];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning failed"];
    __auto_type nodeID = ++sDeviceId;
    __auto_type * controllerDelegate = [self _pausedCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID expectation:expectation queue:callbackQueue];

    NSError * error;

    XCTAssertFalse([sController cancelCommissioningForNodeID:@(nodeID + 1) error:&error]);
    XCTAssertNotNil(error);

    [sController unitTestExpirePASESessions];

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    [self _assertConnectionClosedFailure:controllerDelegate];
}

- (void)test022_CancelWhileWaitingAfterPASECompletesOnce
{
    [self startServerAppWithPayload:kOnboardingPayload1];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning canceled"];
    __auto_type nodeID = ++sDeviceId;
    __auto_type * controllerDelegate = [self _pausedNodeIDCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID expectation:expectation queue:callbackQueue];

    NSError * error;

    NSString * stopPairingMessage = [NSString stringWithFormat:@"StopPairing called for node ID 0x%016llX", nodeID];
    __block NSUInteger stopPairingCount = 0;
    [self addTeardownBlock:^{
        MTRSetLogCallback(0, nil);
    }];
    MTRSetLogCallback(MTRLogTypeProgress, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:stopPairingMessage]) {
            @synchronized(stopPairingMessage) {
                ++stopPairingCount;
            }
        }
    });

    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeID) error:&error]);
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    MTRSetLogCallback(0, nil);
    @synchronized(stopPairingMessage) {
        XCTAssertEqual(stopPairingCount, 1);
    }
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 1);
    XCTAssertEqual(controllerDelegate.commissioningCompleteError.code, MTRErrorCodeCancelled);
    // No node was commissioned: exactly one of error and nodeID is nil.
    XCTAssertNil(controllerDelegate.commissioningCompleteNodeID);
}

- (void)test023_CancelRacingPASESessionReleaseWhileWaitingAfterPASECompletesOnce
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 ended"];
    __auto_type nodeID = ++sDeviceId;
    __auto_type * controllerDelegate1 = [self _pausedCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID expectation:expectation1 queue:callbackQueue];

    [sController unitTestExpirePASESessions];
    [sController cancelCommissioningForNodeID:@(nodeID) error:nil];

    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    // The session loss released the commissionee first, so the first attempt ends with that loss, not a cancellation.
    [self _assertConnectionClosedFailure:controllerDelegate1];

    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * controllerDelegate2 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation2
                                                                                  attestationDelegate:nil
                                                                                    failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate2 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate2;

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate2.commissioningCompleteError);
    XCTAssertEqual(controllerDelegate1.commissioningCompleteCount, 1);
    XCTAssertEqual(controllerDelegate2.commissioningCompleteCount, 1);
}

- (void)test023b_CancelBeforePASESessionReleaseWhileWaitingAfterPASECompletesOnce
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    dispatch_semaphore_t holdQueue = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(holdQueue);
    }];

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 ended"];
    __auto_type nodeID = ++sDeviceId;
    __auto_type * controllerDelegate1 = [self _pausedCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID expectation:expectation1 queue:callbackQueue];

    // Cancel first, then lose the session before the cancellation's completion is delivered: the release StopPairing
    // reports waits on the commissioning queue behind the hold, so the expiry lands in between.
    [sController unitTestHoldCommissioningQueueUntil:holdQueue];
    NSError * error;
    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeID) error:&error]);
    XCTAssertNil(error);
    [sController unitTestExpirePASESessions];
    dispatch_semaphore_signal(holdQueue);

    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertEqualObjects(controllerDelegate1.commissioningCompleteError.domain, MTRErrorDomain);
    XCTAssertEqual(controllerDelegate1.commissioningCompleteError.code, MTRErrorCodeCancelled);

    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * controllerDelegate2 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation2
                                                                                  attestationDelegate:nil
                                                                                    failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate2 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate2;

    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate2.commissioningCompleteError);
    XCTAssertEqual(controllerDelegate1.commissioningCompleteCount, 1);
    XCTAssertEqual(controllerDelegate2.commissioningCompleteCount, 1);
}

- (void)test024_SessionLossAfterRecommissioningSameNodeEndsOnlyTheNewCommissioning
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 canceled"];
    __auto_type * controllerDelegate = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation1
                                                                                 attestationDelegate:nil
                                                                                   failSafeExtension:nil];
    XCTestExpectation * pausedExpectation1 = [self expectationWithDescription:@"Commissioning 1 paused"];
    controllerDelegate.commissioningSessionHandler = ^BOOL(NSError * _Nullable error) {
        [pausedExpectation1 fulfill];
        return NO;
    };
    [sController setDeviceControllerDelegate:controllerDelegate queue:callbackQueue];
    self.controllerDelegate = controllerDelegate;

    NSError * error;
    __auto_type nodeID = ++sDeviceId;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload1 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(nodeID) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ pausedExpectation1 ] timeout:kPairingTimeoutInSeconds];

    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeID) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertEqual(controllerDelegate.commissioningCompleteError.code, MTRErrorCodeCancelled);

    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 failed"];
    XCTestExpectation * pausedExpectation2 = [self expectationWithDescription:@"Commissioning 2 paused"];
    dispatch_sync(callbackQueue, ^{
        controllerDelegate.expectation = expectation2;
        controllerDelegate.commissioningSessionHandler = ^BOOL(NSError * _Nullable error) {
            [pausedExpectation2 fulfill];
            return NO;
        };
    });

    payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(nodeID) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ pausedExpectation2 ] timeout:kPairingTimeoutInSeconds];

    [sController unitTestExpirePASESessions];

    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    NSError * failure = controllerDelegate.commissioningCompleteError;
    XCTAssertEqual(failure.code, MTRErrorCodeGeneralError);
    XCTAssertEqualObjects(failure.userInfo[@"errorCode"], @(0x3C)); // CHIP_ERROR_CONNECTION_CLOSED_UNEXPECTEDLY
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 2);
}

- (void)test025_SessionReleaseAfterCommissionNodeDoesNotCancel
{
    [self startServerAppWithPayload:kOnboardingPayload1];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    XCTestExpectation * expectation = [self expectationWithDescription:@"Commissioning complete"];
    __auto_type nodeID = ++sDeviceId;
    __auto_type * controllerDelegate = [self _pausedCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID expectation:expectation queue:callbackQueue];

    NSError * error;
    XCTAssertTrue([sController commissionNodeWithID:@(nodeID) commissioningParams:[[MTRCommissioningParameters alloc] init] error:&error]);
    XCTAssertNil(error);
    XCTAssertTrue([sController unitTestNotifyCommissioneePASESessionLost]);

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate.commissioningCompleteError);
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 1);
}

// A commissioning cancelled while waiting after PASE stays the controller's current commissioning until its failure is
// delivered. Holding the commissioning queue keeps that delivery pending after the cancel returns: a commissioning started
// then is refused as busy, the cancelled one completes exactly once when the queue runs, and only then can a new one start.
- (void)test026_CancelledCommissioningStaysCurrentUntilItsFailureIsDelivered
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    dispatch_semaphore_t releaseGate = dispatch_semaphore_create(0);
    dispatch_semaphore_t holdQueue = dispatch_semaphore_create(0);
    [self addTeardownBlock:^{
        dispatch_semaphore_signal(releaseGate);
        dispatch_semaphore_signal(holdQueue);
    }];

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 canceled"];
    __auto_type nodeID1 = ++sDeviceId;
    __auto_type * controllerDelegate = [self _pausedNodeIDCommissioningForPayload:kOnboardingPayload1 nodeID:nodeID1 expectation:expectation1 queue:callbackQueue];

    // The release StopPairing reports, and then the failure that release handler dispatches, both run on the
    // commissioning queue. Gate the queue, cancel so the release queues behind the gate, then queue the hold behind the
    // release: opening the gate lets the release handler run while its failure waits behind the hold.
    NSString * releasedMessage = @"was released (cancelled) while waiting for commissionNodeWithID:";
    XCTestExpectation * releaseHandled = [self expectationWithDescription:@"Release handled before the failure is delivered"];
    releaseHandled.assertForOverFulfill = NO;
    [self addTeardownBlock:^{
        MTRSetLogCallback(0, nil);
    }];
    MTRSetLogCallback(MTRLogTypeProgress, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:releasedMessage]) {
            [releaseHandled fulfill];
        }
    });

    [sController unitTestHoldCommissioningQueueUntil:releaseGate];
    NSError * error;
    XCTAssertTrue([sController cancelCommissioningForNodeID:@(nodeID1) error:&error]);
    XCTAssertNil(error);
    // The hold starts only after the release handler has returned (the queue is serial), so the busy probe below cannot
    // overlap it.
    XCTestExpectation * holding = [self expectationWithDescription:@"Commissioning queue held after the release handler"];
    [sController unitTestHoldCommissioningQueueUntil:holdQueue
                                         whenHolding:^{
                                             [holding fulfill];
                                         }];
    dispatch_semaphore_signal(releaseGate);
    [self waitForExpectations:@[ releaseHandled, holding ] timeout:kPairingTimeoutInSeconds enforceOrder:YES];
    MTRSetLogCallback(0, nil);

    // Commissioning 1 is still current, so commissioning 2 is refused as busy.
    XCTestExpectation * refused = [self expectationWithDescription:@"Commissioning 2 refused"];
    __auto_type * refusedDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:refused];
    refusedDelegate.expectFailure = YES;
    __auto_type * refusedCommissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                                  setupPayload:kOnboardingPayload2
                                                                                      delegate:refusedDelegate
                                                                                         queue:callbackQueue];
    [refusedCommissioning startWithController:sController];
    // The refusal is immediate; a commissioning that is allowed to start instead never reports it.
    XCTWaiterResult refusal = [XCTWaiter waitForExpectations:@[ refused ] timeout:5];
    XCTAssertEqual(refusal, XCTWaiterResultCompleted, @"A commissioning started while the cancelled one is still current must be refused");
    XCTAssertEqualObjects(refusedDelegate.failureError.domain, MTRErrorDomain);
    XCTAssertEqual(refusedDelegate.failureError.code, MTRErrorCodeBusy);
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 0);

    // Delivering commissioning 1's failure ends it: cancelled, no node ID, exactly once.
    dispatch_semaphore_signal(holdQueue);
    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertEqual(controllerDelegate.commissioningCompleteError.code, MTRErrorCodeCancelled);
    XCTAssertNil(controllerDelegate.commissioningCompleteNodeID);

    // Now a new commissioning can start and succeed.
    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * commissioningDelegate = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:expectation2];
    __auto_type * commissioning = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                           setupPayload:kOnboardingPayload2
                                                                               delegate:commissioningDelegate
                                                                                  queue:callbackQueue];
    [commissioning startWithController:sController];
    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(commissioningDelegate.failureError);
    XCTAssertEqual(controllerDelegate.commissioningCompleteCount, 1);
}

// The release of a commissionee can be queued behind the PASE-complete block that makes the commissioning "waiting after
// PASE". The release must still end the commissioning.
- (void)test027_PASESessionReleasedBeforePASEDoneBlockRunsEndsCommissioning
{
    [self startServerAppWithPayload:kOnboardingPayload1];
    [self startServerAppWithPayload:kOnboardingPayload2];

    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.pairing", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    dispatch_semaphore_t holdQueue = dispatch_semaphore_create(0);
    XCTestExpectation * paseDoneQueued = [self expectationWithDescription:@"PASE success reported, its block queued"];
    [self addTeardownBlock:^{
        MTRSetLogCallback(0, nil);
        dispatch_semaphore_signal(holdQueue);
    }];

    XCTestExpectation * expectation1 = [self expectationWithDescription:@"Commissioning 1 failed"];
    __auto_type * controllerDelegate1 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation1
                                                                                  attestationDelegate:nil
                                                                                    failSafeExtension:nil];
    controllerDelegate1.commissioningSessionHandler = ^BOOL(NSError * _Nullable error) {
        return NO;
    };
    [sController setDeviceControllerDelegate:controllerDelegate1 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate1;

    __block BOOL sawPASESuccess = NO;
    MTRSetLogCallback(MTRLogTypeProgress, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:@"PASE session establishment succeeded"]) {
            @synchronized(paseDoneQueued) {
                if (!sawPASESuccess) {
                    sawPASESuccess = YES;
                    [paseDoneQueued fulfill];
                }
            }
        }
    });

    [sController unitTestHoldCommissioningQueueUntil:holdQueue];

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload1 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ paseDoneQueued ] timeout:kPairingTimeoutInSeconds];
    MTRSetLogCallback(0, nil);

    // The PASE-complete block is queued behind the hold and has not run. The release is queued behind it.
    [sController unitTestExpirePASESessions];
    dispatch_semaphore_signal(holdQueue);

    [self waitForExpectations:@[ expectation1 ] timeout:kPairingTimeoutInSeconds];
    [self _assertConnectionClosedFailure:controllerDelegate1];

    // The controller is free again.
    XCTestExpectation * expectation2 = [self expectationWithDescription:@"Commissioning 2 complete"];
    __auto_type * controllerDelegate2 = [[MTRPairingTestControllerDelegate alloc] initWithExpectation:expectation2
                                                                                  attestationDelegate:nil
                                                                                    failSafeExtension:nil];
    [sController setDeviceControllerDelegate:controllerDelegate2 queue:callbackQueue];
    self.controllerDelegate = controllerDelegate2;
    payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload2 error:&error];
    XCTAssertNotNil(payload);
    XCTAssertTrue([sController setupCommissioningSessionWithPayload:payload newNodeID:@(++sDeviceId) error:&error]);
    XCTAssertNil(error);
    [self waitForExpectations:@[ expectation2 ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNil(controllerDelegate2.commissioningCompleteError);
}

// Tests that a commissioning that installs itself as the controller delegate bridge's delegate after an earlier
// commissioning ended, but before that ending's delegate reset runs, keeps the bridge.
- (void)test_CommissioningDoneKeepsNewerCommissioningAsBridgeDelegate
{
    __auto_type * delegateA = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:[[XCTestExpectation alloc] initWithDescription:@"unused A"]];
    __auto_type * commissioningA = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                            setupPayload:kOnboardingPayload1
                                                                                delegate:delegateA
                                                                                   queue:dispatch_get_main_queue()];
    __auto_type * delegateB = [[MTRPairingTestsCommissioningDelegate alloc] initWithExpectation:[[XCTestExpectation alloc] initWithDescription:@"unused B"]];
    __auto_type * commissioningB = [[MTRCommissioningOperation alloc] initWithParameters:[[MTRCommissioningParameters alloc] init]
                                                                            setupPayload:kOnboardingPayload2
                                                                                delegate:delegateB
                                                                                   queue:dispatch_get_main_queue()];
    XCTAssertNotNil(commissioningA);
    XCTAssertNotNil(commissioningB);

    __auto_type * controller = (id<MTRDeviceControllerCommissioningTestHooks>) sController;
    [controller unitTestSetCurrentCommissioning:commissioningA];
    [controller unitTestInstallCommissioningAsBridgeDelegate:commissioningA];

    // Commissioning B starts in the window between A's end clearing the current commissioning and A's delegate reset.
    __weak id<MTRDeviceControllerCommissioningTestHooks> weakController = controller;
    controller.unitTestCommissioningDoneBeforeDelegateReset = ^{
        [weakController unitTestSetCurrentCommissioning:commissioningB];
        [weakController unitTestInstallCommissioningAsBridgeDelegate:commissioningB];
    };
    [controller commissioningDone:commissioningA];
    controller.unitTestCommissioningDoneBeforeDelegateReset = nil;

    XCTAssertEqual(controller.currentCommissioning, commissioningB);
    XCTAssertEqual([controller unitTestBridgeDelegate], commissioningB);

    [controller commissioningDone:commissioningB];
    XCTAssertEqual([controller unitTestBridgeDelegate], sController);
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

@end
