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

#import <dns_sd.h>
#import <os/lock.h>

#import "MTRDefines_Internal.h"
#import "MTRDeviceClusterData.h"
#import "MTRDeviceControllerLocalTestStorage.h"
#import "MTRDeviceStorageBehaviorConfiguration.h"
#import "MTRDeviceTestDelegate.h"
#import "MTRDevice_Internal.h"
#import "MTRErrorTestUtils.h"
#import "MTRError_Test.h"
#import "MTRFabricInfoChecker.h"
#import "MTRTestCase+ServerAppRunner.h"
#import "MTRTestCase.h"
#import "MTRTestControllerDelegate.h"
#import "MTRTestDeclarations.h"
#import "MTRTestKeys.h"
#import "MTRTestPerControllerStorage.h"
#import "MTRTestResetCommissioneeHelper.h"

static const uint16_t kPairingTimeoutInSeconds = 30;
static const uint16_t kTimeoutInSeconds = 3;
static const uint16_t kSubscriptionTimeoutInSeconds = 60;
static NSString * kOnboardingPayload = @"MT:-24J0AFN00KA0648G00";
static const uint16_t kTestVendorId = 0xFFF1u;
static const uint16_t kSubscriptionPoolBaseTimeoutInSeconds = 30;

static NSData * CSACertificationDeclarationSigningKey001(void)
{
    return [[NSData alloc]
        initWithBase64EncodedString:@"MIICBzCCAa2gAwIBAgIHY3NhY2RrMTAKBggqhkjOPQQDAjBSMQwwCgYDVQQKDANDU0ExLDAqBgNV"
                                     "BAMMI01hdHRlciBDZXJ0aWZpY2F0aW9uIGFuZCBUZXN0aW5nIENBMRQwEgYKKwYBBAGConwCAQwE"
                                     "QzVBMDAgFw0yMjEwMDMxOTI4NTVaGA8yMDcyMDkyMDE5Mjg1NVowWDEMMAoGA1UECgwDQ1NBMTIw"
                                     "MAYDVQQDDClDZXJ0aWZpY2F0aW9uIERlY2xhcmF0aW9uIFNpZ25pbmcgS2V5IDAwMTEUMBIGCisG"
                                     "AQQBgqJ8AgEMBEM1QTAwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAATN7uk+RPi3K+PRqcB+IZaL"
                                     "mv/ztAPwXhZp17Hlyu5vx3FLQufiNpXpLNdjVHOigK5ojze7lInhFim5uU/3sJkpo2YwZDASBgNV"
                                     "HRMBAf8ECDAGAQH/AgEAMA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQU/jQ/lZlHdjth7kU5ExM4"
                                     "SU/mfY4wHwYDVR0jBBgwFoAUl+Rp0MUEFMJvxwH3fpR3OQmN9qUwCgYIKoZIzj0EAwIDSAAwRQIg"
                                     "EDWOcdKsVGtUh3evHbBd1lq4aS7yQtOp6GrOQ3/zXBsCIQDxorh2RXSaI8m2RCcoWaiWa0nLzQep"
                                     "Nm3C2jrQVJmC2Q=="
                            options:0];
}

static NSData * NonCSACertificationDeclarationCertificate(void)
{
    return [MTRCertificates createRootCertificate:[[MTRTestKeys alloc] init] issuerID:nil fabricID:nil error:nil];
}

@interface MTRPerControllerStorageTestsSuspensionDelegate : NSObject <MTRDeviceControllerDelegate>
@property (nonatomic, strong) XCTestExpectation * expectation;
@property (nonatomic, assign) BOOL expectedSuspensionState;
@end

@implementation MTRPerControllerStorageTestsSuspensionDelegate
- (id)initWithExpectation:(XCTestExpectation *)expectation expectedSuspensionState:(BOOL)expectedSuspensionState
{
    self = [super init];
    if (self) {
        _expectation = expectation;
        _expectedSuspensionState = expectedSuspensionState;
    }
    return self;
}

- (void)controller:(MTRDeviceController *)controller
    suspendedChangedTo:(BOOL)suspended
{
    XCTAssertEqual(suspended, self.expectedSuspensionState);
    [self.expectation fulfill];
}
@end

@interface MTRPerControllerStorageTestsDeallocDelegate : NSObject <MTRDeviceControllerDelegate>
@property (nonatomic, nullable) dispatch_block_t onDevicesChanged;
@end

@implementation MTRPerControllerStorageTestsDeallocDelegate
- (void)devicesChangedForController:(MTRDeviceController *)controller
{
    if (self.onDevicesChanged) {
        self.onDevicesChanged();
    }
}
@end

@interface MTRPerControllerStorageTestsCertificateIssuer : NSObject <MTROperationalCertificateIssuer>
- (instancetype)initWithRootCertificate:(MTRCertificateDERBytes)rootCertificate
                intermediateCertificate:(MTRCertificateDERBytes _Nullable)intermediateCertificate
                             signingKey:(id<MTRKeypair>)signingKey
                               fabricID:(NSNumber *)fabricID;

@property (nonatomic, readonly) MTRCertificateDERBytes rootCertificate;
@property (nonatomic, readonly, nullable) MTRCertificateDERBytes intermediateCertificate;
@property (nonatomic, readonly) id<MTRKeypair> signingKey;
@property (nonatomic, readonly) NSNumber * fabricID;

// The node ID to use for the next operational certificate we issue.  This will
// be set to null after every certificate issuance.
@property (nonatomic, nullable) NSNumber * nextNodeID;

@property (nonatomic, readonly) BOOL shouldSkipAttestationCertificateValidation;

@end

@implementation MTRPerControllerStorageTestsCertificateIssuer

- (instancetype)initWithRootCertificate:(MTRCertificateDERBytes)rootCertificate
                intermediateCertificate:(MTRCertificateDERBytes _Nullable)intermediateCertificate
                             signingKey:(id<MTRKeypair>)signingKey
                               fabricID:(NSNumber *)fabricID
{
    if (!(self = [super init])) {
        return nil;
    }

    _rootCertificate = rootCertificate;
    _intermediateCertificate = intermediateCertificate;
    _signingKey = signingKey;
    _fabricID = fabricID;
    _nextNodeID = nil;
    _shouldSkipAttestationCertificateValidation = NO;

    return self;
}

- (void)issueOperationalCertificateForRequest:(MTROperationalCSRInfo *)csrInfo
                              attestationInfo:(MTRDeviceAttestationInfo *)attestationInfo
                                   controller:(MTRDeviceController *)controller
                                   completion:(void (^)(MTROperationalCertificateChain * _Nullable info,
                                                  NSError * _Nullable error))completion
{
    if (self.nextNodeID == nil) {
        completion(nil, [NSError errorWithDomain:@"TestError" code:0 userInfo:@{ @"reason" : @"nextNodeID is nil" }]);
        return;
    }

    MTRCertificateDERBytes signingCertificate;
    if (self.intermediateCertificate != nil) {
        signingCertificate = self.intermediateCertificate;
    } else {
        signingCertificate = self.rootCertificate;
    }

    __auto_type * csr = csrInfo.csr;
    XCTAssertNotNil(csr);

    NSError * error;
    __auto_type * rawPublicKey = [MTRCertificates publicKeyFromCSR:csr error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(rawPublicKey);

    if (error != nil) {
        completion(nil, error);
        return;
    }

    NSDictionary * attributes = @{
        (__bridge NSString *) kSecAttrKeyType : (__bridge NSString *) kSecAttrKeyTypeECSECPrimeRandom,
        (__bridge NSString *) kSecAttrKeyClass : (__bridge NSString *) kSecAttrKeyClassPublic
    };
    CFErrorRef keyCreationError = NULL;
    SecKeyRef publicKey
        = SecKeyCreateWithData((__bridge CFDataRef) rawPublicKey, (__bridge CFDictionaryRef) attributes, &keyCreationError);
    XCTAssertNil((__bridge id) keyCreationError);
    XCTAssertNotNil((__bridge id) publicKey);

    __auto_type * operationalCert = [MTRCertificates createOperationalCertificate:self.signingKey
                                                               signingCertificate:signingCertificate
                                                             operationalPublicKey:publicKey
                                                                         fabricID:self.fabricID
                                                                           nodeID:self.nextNodeID
                                                            caseAuthenticatedTags:nil
                                                                            error:&error];
    // Release no-longer-needed key before we do anything else.
    CFRelease(publicKey);
    XCTAssertNil(error);
    XCTAssertNotNil(operationalCert);

    if (error != nil) {
        completion(nil, error);
        return;
    }

    __auto_type * certChain = [[MTROperationalCertificateChain alloc] initWithOperationalCertificate:operationalCert
                                                                             intermediateCertificate:self.intermediateCertificate
                                                                                     rootCertificate:self.rootCertificate
                                                                                        adminSubject:nil];
    completion(certChain, nil);
}

@end

@interface MTRPerControllerStorageTestsOperationalBrowser : NSObject

// expectedNodeID should be a 16-char uppercase hex string encoding the 64-bit
// node ID.
- (instancetype)initWithNodeID:(NSString *)expectedNodeID;
- (void)shutdown;

@property (nonatomic, readwrite) NSString * expectedNodeID;
@property (nonatomic, readwrite, nullable) XCTestExpectation * addedExpectation;
@property (nonatomic, readwrite, nullable) XCTestExpectation * removedExpectation;

- (void)onBrowse:(DNSServiceFlags)flags error:(DNSServiceErrorType)error instanceName:(const char *)instanceName;

@end

static void OnBrowse(DNSServiceRef serviceRef, DNSServiceFlags flags, uint32_t interfaceId,
    DNSServiceErrorType error, const char * name, const char * type, const char * domain, void * context)
{
    __auto_type * self = (__bridge MTRPerControllerStorageTestsOperationalBrowser *) context;
    [self onBrowse:flags error:error instanceName:name];
}

@implementation MTRPerControllerStorageTestsOperationalBrowser {
    DNSServiceRef _browseRef;
}

- (instancetype)initWithNodeID:(NSString *)expectedNodeID
{
    if (!(self = [super init])) {
        return nil;
    }

    _expectedNodeID = expectedNodeID;

    __auto_type queue = dispatch_get_main_queue();

    __auto_type err = DNSServiceBrowse(&_browseRef, /* DNSServiceFlags = */ 0, kDNSServiceInterfaceIndexAny, "_matter._tcp", "local.", OnBrowse, (__bridge void *) self);
    XCTAssertEqual(err, kDNSServiceErr_NoError);
    if (err != kDNSServiceErr_NoError) {
        return nil;
    }

    err = DNSServiceSetDispatchQueue(_browseRef, queue);
    XCTAssertEqual(err, kDNSServiceErr_NoError);
    if (err != kDNSServiceErr_NoError) {
        DNSServiceRefDeallocate(_browseRef);
        _browseRef = nil;
        return nil;
    }

    return self;
}

- (void)shutdown
{
    if (_browseRef) {
        DNSServiceRefDeallocate(_browseRef);
        _browseRef = nil;
    }
}

- (void)onBrowse:(DNSServiceFlags)flags error:(DNSServiceErrorType)error instanceName:(const char *)instanceName
{
    XCTAssertEqual(error, kDNSServiceErr_NoError);
    if (error != kDNSServiceErr_NoError) {
        DNSServiceRefDeallocate(_browseRef);
        _browseRef = nil;
        return;
    }

    __auto_type len = strlen(instanceName);
    XCTAssertEqual(len, 33); // Matter instance names are 33 chars.

    if (len != 33) {
        return;
    }

    // Skip over compressed fabric id and dash.
    // TODO: Consider checking the compressed fabric ID?  That's a bit hard to
    // do, in general, since it depends on our keys.
    const char * nodeID = &instanceName[17];
    NSString * browsedNode = [NSString stringWithUTF8String:nodeID];
    if (![browsedNode isEqual:self.expectedNodeID]) {
        return;
    }

    if (flags & kDNSServiceFlagsAdd) {
        if (self.addedExpectation) {
            XCTestExpectation * expectation = self.addedExpectation;
            self.addedExpectation = nil;
            [expectation fulfill];
        }
    } else {
        if (self.removedExpectation) {
            XCTestExpectation * expectation = self.removedExpectation;
            self.removedExpectation = nil;
            [expectation fulfill];
        }
    }
}

@end

// A storage delegate that records every storage-delegate write call that
// carries MTRDevice persistence keys (deviceData:<node> or attrCacheXXX), so
// tests can count writes at the delegate boundary.
@interface MTRPerControllerStorageTestsRecordingStorage : MTRTestPerControllerStorageWithBulkReadWrite
// Each entry is @{ @"kind" : @"storeValue" or @"storeValues", @"keys" : NSSet<NSString *> * }.
@property (nonatomic, readonly) NSArray<NSDictionary<NSString *, id> *> * persistenceWriteCalls;
- (void)resetRecordedCalls;
@end

@implementation MTRPerControllerStorageTestsRecordingStorage {
    NSMutableArray<NSDictionary<NSString *, id> *> * _calls;
    // Only correct because storeValues: below holds @synchronized(self) for the
    // whole call, so no other thread's storeValue: can see this flag set.
    BOOL _insideBulkStore;
}

- (instancetype)initWithControllerID:(NSUUID *)controllerID
{
    if (!(self = [super initWithControllerID:controllerID])) {
        return nil;
    }
    _calls = [[NSMutableArray alloc] init];
    return self;
}

- (NSArray<NSDictionary<NSString *, id> *> *)persistenceWriteCalls
{
    @synchronized(self) {
        return [_calls copy];
    }
}

- (void)resetRecordedCalls
{
    @synchronized(self) {
        [super resetRecordedCalls];
        [_calls removeAllObjects];
    }
}

- (void)recordKind:(NSString *)kind keys:(NSSet<NSString *> *)keys
{
    for (NSString * key in keys) {
        if ([key hasPrefix:@"deviceData"] || [key hasPrefix:@"attrCache"]) {
            [_calls addObject:@{ @"kind" : kind, @"keys" : keys }];
            return;
        }
    }
}

- (BOOL)controller:(MTRDeviceController *)controller
        storeValue:(id<NSSecureCoding>)value
            forKey:(NSString *)key
     securityLevel:(MTRStorageSecurityLevel)securityLevel
       sharingType:(MTRStorageSharingType)sharingType
{
    @synchronized(self) {
        // The base class implements bulk stores as a loop over storeValue; do not count those.
        if (!_insideBulkStore) {
            [self recordKind:@"storeValue" keys:[NSSet setWithObject:key]];
        }
        return [super controller:controller storeValue:value forKey:key securityLevel:securityLevel sharingType:sharingType];
    }
}

- (BOOL)controller:(MTRDeviceController *)controller
       storeValues:(NSDictionary<NSString *, id<NSSecureCoding>> *)values
     securityLevel:(MTRStorageSecurityLevel)securityLevel
       sharingType:(MTRStorageSharingType)sharingType
{
    @synchronized(self) {
        [self recordKind:@"storeValues" keys:[NSSet setWithArray:values.allKeys]];
        _insideBulkStore = YES;
        BOOL result = [super controller:controller storeValues:values securityLevel:securityLevel sharingType:sharingType];
        _insideBulkStore = NO;
        return result;
    }
}

@end

// Declared here because MTRTestDeclarations.h does not declare it.
@protocol MTRPerControllerStorageTestsDeviceDataStoreMethods <NSObject>
- (void)storeClusterData:(NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> *)clusterData deviceData:(NSDictionary<NSString *, id> * _Nullable)deviceData forNodeID:(NSNumber *)nodeID;
@end

@interface MTRPerControllerStorageTests : MTRTestCase
@end

@implementation MTRPerControllerStorageTests {
    dispatch_queue_t _storageQueue;
    BOOL _localTestStorageEnabledBeforeUnitTest;

    // State for the persistence-coalescing tests.
    MTRDeviceController * _coalesceController;
    MTRTestKeys * _coalesceRootKeys;
    MTRTestKeys * _coalesceOperationalKeys;
    MTRPerControllerStorageTestsRecordingStorage * _coalesceStorage;
    MTRDeviceTestDelegateWithSubscriptionSetupOverride * _coalesceDelegate;
    MTRDevice * _coalesceDevice;
    uint64_t _coalesceCounter;
}

+ (void)setUp
{
    // Start one instance of all-clusters-app that the various tests below can
    // then use, so we're not doing quite as much startup logging.  Though it's
    // not clear that the ResetCommissionee logging is really shorter, so maybe
    // we should start these on a per-test basis, e.g. in
    // commissionWithController:newNodeID:onboardingPayload:
    [super setUp];

    BOOL started = [self startAppWithName:@"all-clusters"
                                arguments:@[]
                                  payload:kOnboardingPayload];
    XCTAssertTrue(started);
}

- (void)setUp
{
    // Set detectLeaks true first, in case our superclass wants to do something
    // in setUp when it's set.
    self.detectLeaks = YES;

    // Per-test setup, runs before each test.
    [super setUp];
    [self setContinueAfterFailure:NO];

    // Make sure local test storage is off, because we assume that the storage
    // delegate we provide is in fact used for local storage as part of our
    // tests.
    _localTestStorageEnabledBeforeUnitTest = MTRDeviceControllerLocalTestStorage.localTestStorageEnabled;
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = NO;

    _storageQueue = dispatch_queue_create("test.storage.queue", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
}

- (void)tearDown
{
    // Per-test teardown, runs after each test.
    [self stopFactory];
    _storageQueue = nil;

    // Restore local test storage setting to previous state.
    MTRDeviceControllerLocalTestStorage.localTestStorageEnabled = _localTestStorageEnabledBeforeUnitTest;

    // A failed persistence-coalescing test may not reach finishCoalesceTest.
    _coalesceController = nil;
    _coalesceRootKeys = nil;
    _coalesceOperationalKeys = nil;
    _coalesceStorage = nil;
    _coalesceDelegate = nil;
    _coalesceDevice = nil;
    _coalesceCounter = 0;

    [super tearDown];
}

- (void)stopFactory
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    [factory stopControllerFactory];
    XCTAssertFalse(factory.isRunning);
}

// Test helpers

- (void)commissionWithController:(MTRDeviceController *)controller newNodeID:(NSNumber *)newNodeID
{
    [self commissionWithController:controller newNodeID:newNodeID onboardingPayload:kOnboardingPayload];
}

- (void)commissionWithController:(MTRDeviceController *)controller newNodeID:(NSNumber *)newNodeID onboardingPayload:(NSString *)onboardingPayload
{
    XCTestExpectation * expectation = [self expectationWithDescription:@"Pairing Complete"];

    __auto_type * deviceControllerDelegate = [[MTRTestControllerDelegate alloc] initWithExpectation:expectation
                                                                                          newNodeID:newNodeID];
    dispatch_queue_t callbackQueue = dispatch_queue_create("com.chip.device_controller_delegate", DISPATCH_QUEUE_SERIAL);

    [controller setDeviceControllerDelegate:deviceControllerDelegate queue:callbackQueue];

    NSError * error;
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:onboardingPayload error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(payload);

    [controller setupCommissioningSessionWithPayload:payload newNodeID:newNodeID error:&error];
    XCTAssertNil(error);

    [self waitForExpectations:@[ expectation ] timeout:kPairingTimeoutInSeconds];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                        caseAuthenticatedTags:(NSSet * _Nullable)caseAuthenticatedTags
                                               paramsModifier:(void (^_Nullable)(MTRDeviceControllerExternalCertificateParameters *))paramsModifier
                                                        error:(NSError * __autoreleasing *)error
{
    XCTAssertTrue(error != NULL);

    // Specify a fixed issuerID, so we get the same cert if we use the same keys.
    __auto_type * root = [MTRCertificates createRootCertificate:rootKeys issuerID:@(1) fabricID:nil error:error];
    XCTAssertNil(*error);
    XCTAssertNotNil(root);

    __auto_type * operationalPublicKey = [operationalKeys copyPublicKey];
    XCTAssert(operationalPublicKey != NULL);

    __auto_type * operational = [MTRCertificates createOperationalCertificate:rootKeys
                                                           signingCertificate:root
                                                         operationalPublicKey:operationalPublicKey
                                                                     fabricID:fabricID
                                                                       nodeID:nodeID
                                                        caseAuthenticatedTags:caseAuthenticatedTags
                                                                        error:error];
    CFRelease(operationalPublicKey);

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

    if (paramsModifier) {
        paramsModifier(params);
    }

    return [[MTRDeviceController alloc] initWithParameters:params error:error];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                        caseAuthenticatedTags:(NSSet * _Nullable)caseAuthenticatedTags
                                                        error:(NSError * __autoreleasing *)error
                                            certificateIssuer:
                                                (MTRPerControllerStorageTestsCertificateIssuer * __autoreleasing *)certificateIssuer
                               concurrentSubscriptionPoolSize:(NSUInteger)concurrentSubscriptionPoolSize
                                 storageBehaviorConfiguration:(MTRDeviceStorageBehaviorConfiguration * _Nullable)storageBehaviorConfiguration
{
    return [self startControllerWithRootKeys:rootKeys
                             operationalKeys:operationalKeys
                                    fabricID:fabricID
                                      nodeID:nodeID
                                     storage:storage
                       caseAuthenticatedTags:caseAuthenticatedTags
                              paramsModifier:^(MTRDeviceControllerExternalCertificateParameters * params) {
                                  // TODO: This is only used by testControllerServer.  If that moves
                                  // elsewhere, take this back out again.
                                  params.shouldAdvertiseOperational = YES;

                                  __auto_type * ourCertificateIssuer = [[MTRPerControllerStorageTestsCertificateIssuer alloc] initWithRootCertificate:params.rootCertificate
                                                                                                                              intermediateCertificate:nil
                                                                                                                                           signingKey:rootKeys
                                                                                                                                             fabricID:fabricID];
                                  XCTAssertNotNil(ourCertificateIssuer);

                                  if (certificateIssuer) {
                                      *certificateIssuer = ourCertificateIssuer;
                                  }

                                  [params setOperationalCertificateIssuer:ourCertificateIssuer queue:dispatch_get_main_queue()];

                                  if (concurrentSubscriptionPoolSize > 0) {
                                      params.concurrentSubscriptionEstablishmentsAllowedOnThread = concurrentSubscriptionPoolSize;
                                  }

                                  if (storageBehaviorConfiguration) {
                                      params.storageBehaviorConfiguration = storageBehaviorConfiguration;
                                  }
                              }
                                       error:error];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                        caseAuthenticatedTags:(nullable NSSet *)caseAuthenticatedTags
                                                        error:(NSError * __autoreleasing *)error
                                            certificateIssuer:
                                                (MTRPerControllerStorageTestsCertificateIssuer * __autoreleasing *)certificateIssuer
{
    return [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys fabricID:fabricID nodeID:nodeID storage:storage caseAuthenticatedTags:caseAuthenticatedTags error:error certificateIssuer:certificateIssuer concurrentSubscriptionPoolSize:0 storageBehaviorConfiguration:nil];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                                        error:(NSError * __autoreleasing *)error
                                            certificateIssuer:
                                                (MTRPerControllerStorageTestsCertificateIssuer * __autoreleasing *)certificateIssuer
                               concurrentSubscriptionPoolSize:(NSUInteger)concurrentSubscriptionPoolSize
{
    return [self startControllerWithRootKeys:rootKeys
                             operationalKeys:operationalKeys
                                    fabricID:fabricID
                                      nodeID:nodeID
                                     storage:storage
                       caseAuthenticatedTags:nil
                                       error:error
                           certificateIssuer:certificateIssuer
              concurrentSubscriptionPoolSize:concurrentSubscriptionPoolSize
                storageBehaviorConfiguration:nil];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                                        error:(NSError * __autoreleasing *)error
                                            certificateIssuer:
                                                (MTRPerControllerStorageTestsCertificateIssuer * __autoreleasing *)certificateIssuer
                                 storageBehaviorConfiguration:(MTRDeviceStorageBehaviorConfiguration * _Nullable)storageBehaviorConfiguration
{
    return [self startControllerWithRootKeys:rootKeys
                             operationalKeys:operationalKeys
                                    fabricID:fabricID
                                      nodeID:nodeID
                                     storage:storage
                       caseAuthenticatedTags:nil
                                       error:error
                           certificateIssuer:certificateIssuer
              concurrentSubscriptionPoolSize:0
                storageBehaviorConfiguration:storageBehaviorConfiguration];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                                        error:(NSError * __autoreleasing *)error
                                            certificateIssuer:
                                                (MTRPerControllerStorageTestsCertificateIssuer * __autoreleasing *)certificateIssuer
{
    return [self startControllerWithRootKeys:rootKeys
                             operationalKeys:operationalKeys
                                    fabricID:fabricID
                                      nodeID:nodeID
                                     storage:storage
                       caseAuthenticatedTags:nil
                                       error:error
                           certificateIssuer:certificateIssuer
              concurrentSubscriptionPoolSize:0
                storageBehaviorConfiguration:nil];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                        caseAuthenticatedTags:(nullable NSSet *)caseAuthenticatedTags
                                                        error:(NSError * __autoreleasing *)error
{
    return [self startControllerWithRootKeys:rootKeys
                             operationalKeys:operationalKeys
                                    fabricID:fabricID
                                      nodeID:nodeID
                                     storage:storage
                       caseAuthenticatedTags:caseAuthenticatedTags
                                       error:error
                           certificateIssuer:nil
              concurrentSubscriptionPoolSize:0
                storageBehaviorConfiguration:nil];
}

- (nullable MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys
                                              operationalKeys:(MTRTestKeys *)operationalKeys
                                                     fabricID:(NSNumber *)fabricID
                                                       nodeID:(NSNumber *)nodeID
                                                      storage:(MTRTestPerControllerStorage *)storage
                                                        error:(NSError * __autoreleasing *)error
{
    return [self startControllerWithRootKeys:rootKeys
                             operationalKeys:operationalKeys
                                    fabricID:fabricID
                                      nodeID:nodeID
                                     storage:storage
                                       error:error
                           certificateIssuer:nil];
}

- (void)test001_BasicControllerStartup
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);
    XCTAssertFalse(controller.suspended);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // This was the first controller we brought up, so it should have come up
    // with fabric index 1.
    __auto_type * fabricInfoList = factory.knownFabrics;
    CheckFabricInfo(fabricInfoList, [NSMutableSet setWithArray:@[
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID,
            @"nodeID" : nodeID,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(1),
        },
    ]]);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

// Make sure that we don't deadlock due to different orderings of controllers taking
// their own lock and the factory's lock during startup and shutdown.
//
// This runs a start and a shutdown on two threads, but the factory is still not safe to use
// concurrently: this covers only this one lock ordering. The second controller uses the same
// identity so that its start also depends on the first shutdown finishing.
- (void)testShutdownWhileStartingControllerDoesNotDeadlock
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    // The shutdown flushes storage synchronously on the storage queue before it tells the factory, so suspending that
    // queue holds the shutdown there with the controller's lock held.
    dispatch_queue_t storageQueue = _storageQueue;
    dispatch_suspend(storageQueue);
    __block BOOL storageQueueSuspended = YES;
    [self addTeardownBlock:^{
        if (storageQueueSuspended) {
            dispatch_resume(storageQueue);
        }
    }];

    XCTestExpectation * shutdownReturned = [self expectationWithDescription:@"shutdown returned"];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        [controller shutdown];
        [shutdownReturned fulfill];
    });
    // Nothing reports that the shutdown has reached the flush, so allow it time to get there.
    [NSThread sleepForTimeInterval:1];

    XCTestExpectation * startReturned = [self expectationWithDescription:@"start returned"];
    __block MTRDeviceController * secondController;
    __block NSError * startError;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        NSError * error;
        secondController = [self startControllerWithRootKeys:rootKeys
                                             operationalKeys:operationalKeys
                                                    fabricID:fabricID
                                                      nodeID:nodeID
                                                     storage:storageDelegate
                                                       error:&error];
        startError = error;
        [startReturned fulfill];
    });
    // Allow the start time to look for a controller pending shutdown while the shutdown is still held.
    [NSThread sleepForTimeInterval:1];

    storageQueueSuspended = NO;
    dispatch_resume(storageQueue);

    [self waitForExpectations:@[ shutdownReturned, startReturned ] timeout:10];
    XCTAssertFalse([controller isRunning]);
    XCTAssertNil(startError);
    XCTAssertNotNil(secondController);
    XCTAssertTrue([secondController isRunning]);
    [secondController shutdown];
}

// A controller whose shutdown is pending because of a run assertion is reused by a start with the same identity.
// Two concurrent starts should not both be able to claim it.
- (void)testPendingShutdownControllerIsClaimedOnce
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);

    [controller addRunAssertion];
    // If the test stops early, drop the assertion so the pending shutdown completes before the factory stops.
    [self addTeardownBlock:^{
        [controller removeRunAssertion];
    }];
    [controller shutdown];
    XCTAssertTrue([controller isRunning]);

    MTRDeviceController * reused = [self startControllerWithRootKeys:rootKeys
                                                     operationalKeys:operationalKeys
                                                            fabricID:fabricID
                                                              nodeID:nodeID
                                                             storage:storageDelegate
                                                               error:&error];
    XCTAssertNil(error);
    XCTAssertEqual(reused, controller);

    // The pending shutdown was claimed, so this fails as in test002_TryStartingTwoControllersWithSameNodeID.
    MTRDeviceController * other = [self startControllerWithRootKeys:rootKeys
                                                    operationalKeys:operationalKeys
                                                           fabricID:fabricID
                                                             nodeID:nodeID
                                                            storage:storageDelegate
                                                              error:&error];
    XCTAssertNil(other);
    XCTAssertNotNil(error);

    [controller removeRunAssertion];
    XCTAssertTrue([controller isRunning]);
    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test002_TryStartingTwoControllersWithSameNodeID
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Try to bring up another controller with the same identity.  This should
    // fail, since our controller is still running
    MTRDeviceController * otherController = [self startControllerWithRootKeys:rootKeys
                                                              operationalKeys:operationalKeys
                                                                     fabricID:fabricID
                                                                       nodeID:nodeID
                                                                      storage:storageDelegate
                                                                        error:&error];
    XCTAssertNil(otherController);
    XCTAssertNotNil(error);

    // Our controller should still be running.
    XCTAssertTrue([controller isRunning]);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test003_TestTwoControllersSameUUID
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);
    XCTAssertEqual(operationalKeys.signatureCount, 0);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * fabricID = @(456);

    NSNumber * nodeID1 = @(123);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID1
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID1);

    // Try to bring up another controller with the same uniqueIdentifier (but a different
    // node identity).  This should fail, since our controller is still running.
    NSNumber * nodeID2 = @(789);
    MTRDeviceController * otherController = [self startControllerWithRootKeys:rootKeys
                                                              operationalKeys:operationalKeys
                                                                     fabricID:fabricID
                                                                       nodeID:nodeID2
                                                                      storage:storageDelegate
                                                                        error:&error];
    XCTAssertNil(otherController);
    XCTAssertNotNil(error);

    // Our controller should still be running.
    XCTAssertTrue([controller isRunning]);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test004_TestBasicSessionResumption
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);
    XCTAssertEqual(operationalKeys.signatureCount, 0);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now commission the device, to test that that works.
    NSNumber * deviceID = @(17);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);

    // Start the controller again using the same identity.  This should work,
    // because we cleared out the fabric info when the controller shut down.
    controller = [self startControllerWithRootKeys:rootKeys
                                   operationalKeys:operationalKeys
                                          fabricID:fabricID
                                            nodeID:nodeID
                                           storage:storageDelegate
                                             error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now we should have come up with fabric index 2.
    __auto_type * fabricInfoList = factory.knownFabrics;
    CheckFabricInfo(fabricInfoList, [NSMutableSet setWithArray:@[
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID,
            @"nodeID" : nodeID,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(2),
        },
    ]]);

    // Try sending an attribute read and make sure it works.
    __auto_type * device = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * onOffCluster = [[MTRBaseClusterOnOff alloc] initWithDevice:device endpointID:@(1) queue:queue];
    __auto_type * readExpectation = [self expectationWithDescription:@"Read OnOff attribute"];
    [onOffCluster readAttributeOnOffWithCompletion:^(NSNumber * value, NSError * _Nullable error) {
        XCTAssertNil(error);
        // We expect the device to be off.
        XCTAssertEqualObjects(value, @(0));
        [readExpectation fulfill];
    }];

    [self waitForExpectations:@[ readExpectation ] timeout:kTimeoutInSeconds];

    // We should have done CASE resumption, so not done any new signing using
    // our keys.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    // Reset our commissionee.
    ResetCommissionee(device, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test005_TestSessionResumptionDataClearingNodeIDChanged
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);
    XCTAssertEqual(operationalKeys.signatureCount, 0);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID1 = @(123);
    NSNumber * nodeID2 = @(246);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID1
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID1);

    NSNumber * deviceID = @(17);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    __auto_type * device1 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];

    // Now change ACLs so that nodeID2 has access and nodeID1 does not.
    __auto_type * admin = [[MTRAccessControlClusterAccessControlEntryStruct alloc] init];
    admin.privilege = @(MTRAccessControlEntryPrivilegeAdminister);
    admin.authMode = @(MTRAccessControlEntryAuthModeCASE);
    admin.subjects = @[ nodeID2 ];

    __auto_type * aclCluster = [[MTRBaseClusterAccessControl alloc] initWithDevice:device1 endpointID:@(0) queue:queue];

    XCTestExpectation * aclWriteExpectation = [self expectationWithDescription:@"ACLs changed so new node ID can administer"];
    [aclCluster writeAttributeACLWithValue:@[ admin ]
                                completion:^(NSError * _Nullable err) {
                                    XCTAssertNil(err);
                                    [aclWriteExpectation fulfill];
                                }];

    [self waitForExpectations:@[ aclWriteExpectation ] timeout:kTimeoutInSeconds];

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);

    // There should have been no more CASE establishment going on.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    // Bring up a controller with the same storage and keys and so on but nodeID2.
    controller = [self startControllerWithRootKeys:rootKeys
                                   operationalKeys:operationalKeys
                                          fabricID:fabricID
                                            nodeID:nodeID2
                                           storage:storageDelegate
                                             error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID2);

    // Try sending an attribute read and make sure it works.
    __auto_type * device2 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * onOffCluster = [[MTRBaseClusterOnOff alloc] initWithDevice:device2 endpointID:@(1) queue:queue];
    __auto_type * readExpectation = [self expectationWithDescription:@"Read OnOff attribute"];
    [onOffCluster readAttributeOnOffWithCompletion:^(NSNumber * value, NSError * _Nullable error) {
        XCTAssertNil(error);
        // We expect the device to be off.
        XCTAssertEqualObjects(value, @(0));
        [readExpectation fulfill];
    }];

    [self waitForExpectations:@[ readExpectation ] timeout:kTimeoutInSeconds];

    // We should note have done CASE resumption, since our identity changed.
    XCTAssertEqual(operationalKeys.signatureCount, 2);

    // Reset our commissionee.
    ResetCommissionee(device2, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test006_TestSessionResumptionDataClearingCATsChanged
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);
    XCTAssertEqual(operationalKeys.signatureCount, 0);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    NSNumber * deviceID = @(17);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    __auto_type * device1 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];

    // Now change ACLs so that CAT 0x12340001 has access and nodeID does not.
    uint32_t cat = 0x12340001;
    NSNumber * catSubject = @(0xFFFFFFFD00000000 | cat);
    __auto_type * admin = [[MTRAccessControlClusterAccessControlEntryStruct alloc] init];
    admin.privilege = @(MTRAccessControlEntryPrivilegeAdminister);
    admin.authMode = @(MTRAccessControlEntryAuthModeCASE);
    admin.subjects = @[ catSubject ];

    __auto_type * aclCluster = [[MTRBaseClusterAccessControl alloc] initWithDevice:device1 endpointID:@(0) queue:queue];

    XCTestExpectation * aclWriteExpectation = [self expectationWithDescription:@"ACLs changed so new node ID can administer"];
    [aclCluster writeAttributeACLWithValue:@[ admin ]
                                completion:^(NSError * _Nullable err) {
                                    XCTAssertNil(err);
                                    [aclWriteExpectation fulfill];
                                }];

    [self waitForExpectations:@[ aclWriteExpectation ] timeout:kTimeoutInSeconds];

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);

    // There should have been no more CASE establishment going on.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    // Bring up a controller with the same storage and keys and so on but using
    // our new CAT
    controller = [self startControllerWithRootKeys:rootKeys
                                   operationalKeys:operationalKeys
                                          fabricID:fabricID
                                            nodeID:nodeID
                                           storage:storageDelegate
                             caseAuthenticatedTags:[NSSet setWithArray:@[ @(cat) ]]
                                             error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Try sending an attribute read and make sure it works.
    __auto_type * device2 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * onOffCluster = [[MTRBaseClusterOnOff alloc] initWithDevice:device2 endpointID:@(1) queue:queue];
    __auto_type * readExpectation = [self expectationWithDescription:@"Read OnOff attribute"];
    [onOffCluster readAttributeOnOffWithCompletion:^(NSNumber * value, NSError * _Nullable error) {
        XCTAssertNil(error);
        // We expect the device to be off.
        XCTAssertEqualObjects(value, @(0));
        [readExpectation fulfill];
    }];

    [self waitForExpectations:@[ readExpectation ] timeout:kTimeoutInSeconds];

    // We should note have done CASE resumption, since our CATs changed.
    XCTAssertEqual(operationalKeys.signatureCount, 2);

    // Reset our commissionee.
    ResetCommissionee(device2, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test007_TestMultipleControllers
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);
    XCTAssertEqual(operationalKeys.signatureCount, 0);

    NSNumber * nodeID1 = @(123);
    NSNumber * nodeID2 = @(456);
    NSNumber * fabricID1 = @(1);
    NSNumber * fabricID2 = @(2);

    __auto_type * storageDelegate1 = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    // Start several controllers that have distinct identities but share some
    // node/fabric IDs.
    NSError * error;
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller1 = [self startControllerWithRootKeys:rootKeys
                                                          operationalKeys:operationalKeys
                                                                 fabricID:fabricID1
                                                                   nodeID:nodeID1
                                                                  storage:storageDelegate1
                                                                    error:&error
                                                        certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller1);
    XCTAssertTrue([controller1 isRunning]);

    __auto_type * storageDelegate2 = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller2 = [self startControllerWithRootKeys:rootKeys
                                                          operationalKeys:operationalKeys
                                                                 fabricID:fabricID1
                                                                   nodeID:nodeID2
                                                                  storage:storageDelegate2
                                                                    error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller2);
    XCTAssertTrue([controller2 isRunning]);

    __auto_type * storageDelegate3 = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller3 = [self startControllerWithRootKeys:rootKeys
                                                          operationalKeys:operationalKeys
                                                                 fabricID:fabricID2
                                                                   nodeID:nodeID1
                                                                  storage:storageDelegate3
                                                                    error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller3);
    XCTAssertTrue([controller3 isRunning]);

    // Now check our fabric table
    __auto_type * fabricInfoList = factory.knownFabrics;
    CheckFabricInfo(fabricInfoList, [NSMutableSet setWithArray:@[
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID1,
            @"nodeID" : nodeID1,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(1),
        },
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID1,
            @"nodeID" : nodeID2,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(2),
        },
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID2,
            @"nodeID" : nodeID1,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(3),
        },
    ]]);

    // Restart controller2
    [controller2 shutdown];
    XCTAssertFalse([controller2 isRunning]);
    controller2 = [self startControllerWithRootKeys:rootKeys
                                    operationalKeys:operationalKeys
                                           fabricID:fabricID1
                                             nodeID:nodeID2
                                            storage:storageDelegate2
                                              error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller2);
    XCTAssertTrue([controller2 isRunning]);

    // Now check our fabric table again.
    fabricInfoList = factory.knownFabrics;
    CheckFabricInfo(fabricInfoList, [NSMutableSet setWithArray:@[
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID1,
            @"nodeID" : nodeID1,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(1),
        },
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID1,
            @"nodeID" : nodeID2,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(4),
        },
        @{
            @"rootPublicKey" : rootKeys.publicKeyData,
            @"vendorID" : @(kTestVendorId),
            @"fabricID" : fabricID2,
            @"nodeID" : nodeID1,
            @"label" : @"",
            @"hasIntermediateCertificate" : @(NO),
            @"fabricIndex" : @(3),
        },
    ]]);

    // Now commission the device from controller1
    NSNumber * deviceID = @(17);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller1 newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    // Ensure that controller2 does not have the same node ID as controller1.
    XCTAssertNotEqualObjects(controller1.controllerNodeID, controller2.controllerNodeID);

    __auto_type * device1 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller1];
    __auto_type * device2 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller2];

    dispatch_queue_t queue = dispatch_get_main_queue();
    __auto_type * onOff1 = [[MTRBaseClusterOnOff alloc] initWithDevice:device1 endpointID:@(1) queue:queue];
    __auto_type * onOff2 = [[MTRBaseClusterOnOff alloc] initWithDevice:device2 endpointID:@(1) queue:queue];

    // Check that device1 can read the On/Off attribute
    XCTestExpectation * canReadExpectation1 = [self expectationWithDescription:@"Initial commissioner can read on/off"];
    [onOff1 readAttributeOnOffWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable err) {
        XCTAssertNil(err);
        XCTAssertEqualObjects(value, @(0));
        [canReadExpectation1 fulfill];
    }];

    [self waitForExpectations:@[ canReadExpectation1 ] timeout:kTimeoutInSeconds];

    // Check that device2 cannot read the On/Off attribute due to missing ACLs.
    XCTestExpectation * cantReadExpectation1 = [self expectationWithDescription:@"New node can't read on/off yet"];
    [onOff2 readAttributeOnOffWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable err) {
        XCTAssertNil(value);
        XCTAssertNotNil(err);
        XCTAssertTrue([MTRErrorTestUtils error:err isInteractionModelError:MTRInteractionErrorCodeUnsupportedAccess]);
        [cantReadExpectation1 fulfill];
    }];

    [self waitForExpectations:@[ cantReadExpectation1 ] timeout:kTimeoutInSeconds];

    // Now change ACLs so that device2 can read.
    __auto_type * admin1 = [[MTRAccessControlClusterAccessControlEntryStruct alloc] init];
    admin1.privilege = @(MTRAccessControlEntryPrivilegeAdminister);
    admin1.authMode = @(MTRAccessControlEntryAuthModeCASE);
    admin1.subjects = @[ controller1.controllerNodeID ];

    __auto_type * admin2 = [[MTRAccessControlClusterAccessControlEntryStruct alloc] init];
    admin2.privilege = @(MTRAccessControlEntryPrivilegeAdminister);
    admin2.authMode = @(MTRAccessControlEntryAuthModeCASE);
    admin2.subjects = @[ controller2.controllerNodeID ];

    __auto_type * acl1 = [[MTRBaseClusterAccessControl alloc] initWithDevice:device1 endpointID:@(0) queue:queue];

    XCTestExpectation * let2ReadExpectation = [self expectationWithDescription:@"ACLs changed so new node can read"];
    [acl1 writeAttributeACLWithValue:@[ admin1, admin2 ]
                          completion:^(NSError * _Nullable err) {
                              XCTAssertNil(err);
                              [let2ReadExpectation fulfill];
                          }];

    [self waitForExpectations:@[ let2ReadExpectation ] timeout:kTimeoutInSeconds];

    // Check that device2 can read the On/Off attribute
    XCTestExpectation * canReadExpectation2 = [self expectationWithDescription:@"New node can read on/off"];
    [onOff2 readAttributeOnOffWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable err) {
        XCTAssertNil(err);
        XCTAssertEqualObjects(value, @(0));
        [canReadExpectation2 fulfill];
    }];

    [self waitForExpectations:@[ canReadExpectation2 ] timeout:kTimeoutInSeconds];

    // Check that device1 can still read the On/Off attribute
    XCTestExpectation * canReadExpectation3 = [self expectationWithDescription:@"Initial commissioner can still read on/off"];
    [onOff1 readAttributeOnOffWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable err) {
        XCTAssertNil(err);
        XCTAssertEqualObjects(value, @(0));
        [canReadExpectation3 fulfill];
    }];

    [self waitForExpectations:@[ canReadExpectation3 ] timeout:kTimeoutInSeconds];

    // Check that the two devices are running on the same fabric.
    __auto_type * opCreds1 = [[MTRBaseClusterOperationalCredentials alloc] initWithDevice:device1 endpoint:0 queue:queue];
    __auto_type * opCreds2 = [[MTRBaseClusterOperationalCredentials alloc] initWithDevice:device2 endpoint:0 queue:queue];

    __block NSNumber * fabricIndex;
    XCTestExpectation * readFabricIndexExpectation1 =
        [self expectationWithDescription:@"Fabric index read by initial commissioner"];
    [opCreds1 readAttributeCurrentFabricIndexWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable readError) {
        XCTAssertNil(readError);
        XCTAssertNotNil(value);
        fabricIndex = value;
        [readFabricIndexExpectation1 fulfill];
    }];

    [self waitForExpectations:@[ readFabricIndexExpectation1 ] timeout:kTimeoutInSeconds];

    XCTestExpectation * readFabricIndexExpectation2 = [self expectationWithDescription:@"Fabric index read by new node"];
    [opCreds2 readAttributeCurrentFabricIndexWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable readError) {
        XCTAssertNil(readError);
        XCTAssertNotNil(value);
        XCTAssertEqualObjects(value, fabricIndex);
        [readFabricIndexExpectation2 fulfill];
    }];

    [self waitForExpectations:@[ readFabricIndexExpectation2 ] timeout:kTimeoutInSeconds];

    // Reset our commissionee.
    ResetCommissionee(device1, queue, self, kTimeoutInSeconds);

    [controller1 shutdown];
    XCTAssertFalse([controller1 isRunning]);
    [controller2 shutdown];
    XCTAssertFalse([controller2 isRunning]);
    [controller3 shutdown];
    XCTAssertFalse([controller3 isRunning]);
}

- (BOOL)_array:(NSArray *)one containsSameElementsAsArray:(NSArray *)other
{
    for (id object in one) {
        if (![other containsObject:object]) {
            return NO;
        }
    }

    for (id object in other) {
        if (![one containsObject:object]) {
            return NO;
        }
    }

    return YES;
}

- (void)test008_TestDataStoreDirect
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    MTRDeviceClusterData * testClusterData1 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(1) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(111) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(112) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(113) },
    }];
    MTRDeviceClusterData * testClusterData2 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(2) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(121) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(122) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(123) },
    }];
    MTRDeviceClusterData * testClusterData3 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(3) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(211) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(212) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(213) },
    }];
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * testClusterData = @{
        [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(1)] : testClusterData1,
        [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(2)] : testClusterData2,
        [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(3)] : testClusterData3,
    };
    [controller.controllerDataStore storeClusterData:testClusterData forNodeID:@(1001)];
    [controller.controllerDataStore storeClusterData:testClusterData forNodeID:@(1002)];
    [controller.controllerDataStore storeClusterData:testClusterData forNodeID:@(1003)];

    for (NSNumber * nodeID in @[ @(1001), @(1002), @(1003) ]) {
        NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * dataStoreClusterData = [controller.controllerDataStore getStoredClusterDataForNodeID:nodeID];
        for (MTRClusterPath * path in testClusterData) {
            XCTAssertEqualObjects(testClusterData[path], dataStoreClusterData[path]);
        }
    }

    [controller.controllerDataStore clearStoredClusterDataForNodeID:@(1001)];
    XCTAssertNil([controller.controllerDataStore getStoredClusterDataForNodeID:@(1001)]);
    for (NSNumber * nodeID in @[ @(1002), @(1003) ]) {
        NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * dataStoreClusterData = [controller.controllerDataStore getStoredClusterDataForNodeID:nodeID];
        for (MTRClusterPath * path in testClusterData) {
            XCTAssertEqualObjects(testClusterData[path], dataStoreClusterData[path]);
        }
    }

    [controller.controllerDataStore clearAllStoredClusterData];
    for (NSNumber * nodeID in @[ @(1001), @(1002), @(1003) ]) {
        XCTAssertNil([controller.controllerDataStore getStoredClusterDataForNodeID:nodeID]);
    }

    // Test MTRDeviceControllerDataStore _pruneEmptyStoredAttributesBranches
    //  - Clear cache
    //  - Store some cluster data
    //  - Manually delete parts of the data from the test storage delegate
    //  - Call _pruneEmptyStoredAttributesBranches
    [controller.controllerDataStore storeClusterData:testClusterData forNodeID:@(2001)];
    [controller.controllerDataStore storeClusterData:testClusterData forNodeID:@(2002)];

    NSString * testClusterIndexKey1 = [controller.controllerDataStore _clusterIndexKeyForNodeID:@(2001) endpointID:@(1)];
    NSString * testClusterIndexKey2 = [controller.controllerDataStore _clusterIndexKeyForNodeID:@(2001) endpointID:@(2)];
    NSString * testClusterIndexKey3 = [controller.controllerDataStore _clusterIndexKeyForNodeID:@(2002) endpointID:@(1)];
    NSString * testClusterIndexKey4 = [controller.controllerDataStore _clusterIndexKeyForNodeID:@(2002) endpointID:@(2)];
    NSString * testEndpointIndexKey1 = [controller.controllerDataStore _endpointIndexKeyForNodeID:@(2001)];
    NSString * testEndpointIndexKey2 = [controller.controllerDataStore _endpointIndexKeyForNodeID:@(2002)];
    NSString * testNodeIndexKey = @"attrCacheNodeIndex";

    // store is async, so remove on the same queue to ensure order
    dispatch_sync(_storageQueue, ^{
        // Ensure that the indices we expect are populated.
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testClusterIndexKey1 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testClusterIndexKey2 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testClusterIndexKey3 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testClusterIndexKey4 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testEndpointIndexKey1 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testEndpointIndexKey2 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);
        XCTAssertNotNil([storageDelegate controller:controller valueForKey:testNodeIndexKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared]);

        // Remove all three MTRDeviceClusterData for node 2001
        NSString * testClusterDataKey = [controller.controllerDataStore _clusterDataKeyForNodeID:@(2001) endpointID:@(1) clusterID:@(1)];
        [storageDelegate controller:controller removeValueForKey:testClusterDataKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
        testClusterDataKey = [controller.controllerDataStore _clusterDataKeyForNodeID:@(2001) endpointID:@(1) clusterID:@(2)];
        [storageDelegate controller:controller removeValueForKey:testClusterDataKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
        testClusterDataKey = [controller.controllerDataStore _clusterDataKeyForNodeID:@(2001) endpointID:@(2) clusterID:@(3)];
        [storageDelegate controller:controller removeValueForKey:testClusterDataKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];

        // Remove the two MTRDeviceClusterData under endpoint 1 for node 2002
        testClusterDataKey = [controller.controllerDataStore _clusterDataKeyForNodeID:@(2002) endpointID:@(1) clusterID:@(1)];
        [storageDelegate controller:controller removeValueForKey:testClusterDataKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
        testClusterDataKey = [controller.controllerDataStore _clusterDataKeyForNodeID:@(2002) endpointID:@(1) clusterID:@(2)];
        [storageDelegate controller:controller removeValueForKey:testClusterDataKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });

    [controller.controllerDataStore unitTestPruneEmptyStoredClusterDataBranches];

    // Now check the indexes are pruned.  There should be no more cluster
    // indices or endpoint indices for node 2001.
    id testClusterIndex1 = [storageDelegate controller:controller valueForKey:testClusterIndexKey1 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testClusterIndex1);
    id testClusterIndex2 = [storageDelegate controller:controller valueForKey:testClusterIndexKey2 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testClusterIndex2);
    id testEndpointIndex1 = [storageDelegate controller:controller valueForKey:testEndpointIndexKey1 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testEndpointIndex1);

    // There should be no more cluster index for endpoint 1 for node 2, but
    // we should still have a cluster index for endpoint 2, and an endpoint index.
    id testClusterIndex3 = [storageDelegate controller:controller valueForKey:testClusterIndexKey3 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testClusterIndex3);
    id testClusterIndex4 = [storageDelegate controller:controller valueForKey:testClusterIndexKey4 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNotNil(testClusterIndex4);
    id testEndpointIndex2 = [storageDelegate controller:controller valueForKey:testEndpointIndexKey2 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNotNil(testClusterIndex4);

    // We should still have a node index.
    id testNodeIndex = [storageDelegate controller:controller valueForKey:testNodeIndexKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNotNil(testNodeIndex);

    // Again, remove on the storage queue to ensure order.
    dispatch_sync(_storageQueue, ^{
        NSString * testClusterDataKey = [controller.controllerDataStore _clusterDataKeyForNodeID:@(2002) endpointID:@(2) clusterID:@(3)];
        [storageDelegate controller:controller removeValueForKey:testClusterDataKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });

    [controller.controllerDataStore unitTestPruneEmptyStoredClusterDataBranches];

    // All the indices should be pruned now.
    testClusterIndex4 = [storageDelegate controller:controller valueForKey:testClusterIndexKey4 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testClusterIndex4);
    testEndpointIndex2 = [storageDelegate controller:controller valueForKey:testEndpointIndexKey2 securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testClusterIndex4);
    testNodeIndex = [storageDelegate controller:controller valueForKey:testNodeIndexKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    XCTAssertNil(testNodeIndex);

    // Now test bulk write
    MTRClusterPath * bulkTestClusterPath11 = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(1)];
    MTRDeviceClusterData * bulkTestClusterData11 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(11) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(111) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(112) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(113) },
    }];
    MTRClusterPath * bulkTestClusterPath12 = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(2)];
    MTRDeviceClusterData * bulkTestClusterData12 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(12) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(121) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(122) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(123) },
    }];
    MTRClusterPath * bulkTestClusterPath13 = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(3)];
    MTRDeviceClusterData * bulkTestClusterData13 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(13) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(131) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(132) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(133) },
    }];
    MTRClusterPath * bulkTestClusterPath21 = [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(1)];
    MTRDeviceClusterData * bulkTestClusterData21 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(21) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(211) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(212) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(213) },
    }];
    MTRClusterPath * bulkTestClusterPath22 = [MTRClusterPath clusterPathWithEndpointID:@(2) clusterID:@(2)];
    MTRDeviceClusterData * bulkTestClusterData22 = [[MTRDeviceClusterData alloc] initWithDataVersion:@(22) attributes:@{
        @(1) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(221) },
        @(2) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(222) },
        @(3) : @ { MTRTypeKey : MTRUnsignedIntegerValueType, MTRValueKey : @(223) },
    }];
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * bulkTestClusterDataDictionary = @{
        bulkTestClusterPath11 : bulkTestClusterData11,
        bulkTestClusterPath12 : bulkTestClusterData12,
        bulkTestClusterPath13 : bulkTestClusterData13,
        bulkTestClusterPath21 : bulkTestClusterData21,
        bulkTestClusterPath22 : bulkTestClusterData22,
    };

    // Manually construct what the total dictionary should look like
    NSDictionary<NSString *, id<NSSecureCoding>> * testBulkValues = @{
        @"attrCacheNodeIndex" : @[ @(3001) ],
        [controller.controllerDataStore _endpointIndexKeyForNodeID:@(3001)] : @[ @(1), @(2) ],
        [controller.controllerDataStore _clusterIndexKeyForNodeID:@(3001) endpointID:@(1)] : @[ @(1), @(2), @(3) ],
        [controller.controllerDataStore _clusterIndexKeyForNodeID:@(3001) endpointID:@(2)] : @[ @(1), @(2) ],
        [controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(1) clusterID:@(1)] : bulkTestClusterData11,
        [controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(1) clusterID:@(2)] : bulkTestClusterData12,
        [controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(1) clusterID:@(3)] : bulkTestClusterData13,
        [controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(2) clusterID:@(1)] : bulkTestClusterData21,
        [controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(2) clusterID:@(2)] : bulkTestClusterData22,
    };
    // Bulk store with delegate
    dispatch_sync(_storageQueue, ^{
        [storageDelegate controller:controller storeValues:testBulkValues securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });
    // Since we messed with the node index, tell the data store to re-sync it's cache.
    [controller.controllerDataStore unitTestRereadNodeIndex];
    // Verify that the store resulted in the correct values
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * dataStoreClusterData = [controller.controllerDataStore getStoredClusterDataForNodeID:@(3001)];
    XCTAssertEqualObjects(dataStoreClusterData, bulkTestClusterDataDictionary);

    // clear information before the next test
    [controller.controllerDataStore clearStoredClusterDataForNodeID:@(3001)];

    // Now test bulk store through data store
    [controller.controllerDataStore storeClusterData:bulkTestClusterDataDictionary forNodeID:@(3001)];
    dataStoreClusterData = [controller.controllerDataStore getStoredClusterDataForNodeID:@(3001)];
    XCTAssertEqualObjects(dataStoreClusterData, bulkTestClusterDataDictionary);

    // Now test bulk read directly from storage delegate
    NSDictionary<NSString *, id<NSSecureCoding>> * dataStoreBulkValues = [storageDelegate valuesForController:controller securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    // Due to dictionary enumeration in storeClusterData:forNodeID:, the elements could be stored in a different order, but still be valid and equivalent
    XCTAssertTrue(([self _array:(NSArray *) dataStoreBulkValues[[controller.controllerDataStore _endpointIndexKeyForNodeID:@(3001)]] containsSameElementsAsArray:@[ @(1), @(2) ]]));
    XCTAssertTrue(([self _array:(NSArray *) dataStoreBulkValues[[controller.controllerDataStore _clusterIndexKeyForNodeID:@(3001) endpointID:@(1)]] containsSameElementsAsArray:@[ @(1), @(2), @(3) ]]));
    XCTAssertTrue(([self _array:(NSArray *) dataStoreBulkValues[[controller.controllerDataStore _clusterIndexKeyForNodeID:@(3001) endpointID:@(2)]] containsSameElementsAsArray:@[ @(1), @(2) ]]));
    XCTAssertEqualObjects(dataStoreBulkValues[[controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(1) clusterID:@(1)]], bulkTestClusterData11);
    XCTAssertEqualObjects(dataStoreBulkValues[[controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(1) clusterID:@(2)]], bulkTestClusterData12);
    XCTAssertEqualObjects(dataStoreBulkValues[[controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(1) clusterID:@(3)]], bulkTestClusterData13);
    XCTAssertEqualObjects(dataStoreBulkValues[[controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(2) clusterID:@(1)]], bulkTestClusterData21);
    XCTAssertEqualObjects(dataStoreBulkValues[[controller.controllerDataStore _clusterDataKeyForNodeID:@(3001) endpointID:@(2) clusterID:@(2)]], bulkTestClusterData22);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)doDataStoreMTRDeviceTestWithStorageDelegate:(id<MTRDeviceControllerStorageDelegate>)storageDelegate disableStorageBehaviorOptimization:(BOOL)disableStorageBehaviorOptimization
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceStorageBehaviorConfiguration * storageBehaviorConfiguration = nil;
    if (disableStorageBehaviorOptimization) {
        storageBehaviorConfiguration = [MTRDeviceStorageBehaviorConfiguration configurationWithStorageBehaviorOptimizationDisabled];
    }
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer
                                            storageBehaviorConfiguration:storageBehaviorConfiguration];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now commission the device, to test that that works.
    NSNumber * deviceID = @(17);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    delegate.onReportEnd = ^{
        [subscriptionExpectation fulfill];
    };

    __block BOOL onDeviceCachePrimedCalled = NO;
    delegate.onDeviceCachePrimed = ^{
        onDeviceCachePrimedCalled = YES;
    };

    // Verify that initially (before we have ever subscribed while using this
    // datastore) the device has no estimate for subscription latency.
    XCTAssertNil(device.estimatedSubscriptionLatency);

    // And that the device cache is not primed.
    XCTAssertFalse(device.deviceCachePrimed);

    // And that there is no highest observed event number so far and we have
    // seen no events.
    XCTAssertNil(device.highestObservedEventNumber);
    XCTAssertEqual(device.unitTestEventsReportedSinceLastCheck, 0);

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    XCTAssertTrue(device.deviceCachePrimed);
    XCTAssertTrue(onDeviceCachePrimedCalled);

    NSUInteger dataStoreValuesCount = 0;
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * dataStoreClusterData = [controller.controllerDataStore getStoredClusterDataForNodeID:deviceID];
    for (MTRClusterPath * path in dataStoreClusterData) {
        MTRDeviceClusterData * data = dataStoreClusterData[path];
        for (NSNumber * attributeID in data.attributes) {
            dataStoreValuesCount++;
            NSDictionary * dataValue = data.attributes[attributeID];
            NSDictionary * dataValueFromMTRDevice = [device readAttributeWithEndpointID:path.endpoint clusterID:path.cluster attributeID:attributeID params:nil];
            XCTAssertTrue([device _attributeDataValue:dataValue isEqualToDataValue:dataValueFromMTRDevice]);
        }
    }

    // Must have seen at least one event.
    XCTAssertNotNil(device.highestObservedEventNumber);
    XCTAssertGreaterThan(device.unitTestEventsReportedSinceLastCheck, 0);

    // Now force the removal of the object from controller to test reloading read cache from storage
    [controller removeDevice:device];

    // Verify the new device is initialized with the same values
    __auto_type * newDevice = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    NSUInteger storedAttributeDifferFromMTRDeviceCount = 0;
    for (MTRClusterPath * path in dataStoreClusterData) {
        MTRDeviceClusterData * data = dataStoreClusterData[path];
        for (NSNumber * attributeID in data.attributes) {
            NSDictionary * dataValue = data.attributes[attributeID];
            NSDictionary * dataValueFromMTRDevice = [newDevice readAttributeWithEndpointID:path.endpoint clusterID:path.cluster attributeID:attributeID params:nil];
            if (![newDevice _attributeDataValue:dataValue isEqualToDataValue:dataValueFromMTRDevice]) {
                storedAttributeDifferFromMTRDeviceCount++;
            }
        }
    }

    // Only test that 90% of attributes are the same because there are some changing attributes each time (UTC time, for example)
    //   * With all-clusters-app as of 2024-02-10, about 1.476% of attributes change.
    double storedAttributeDifferFromMTRDevicePercentage = (double) storedAttributeDifferFromMTRDeviceCount * 100.0 / (double) dataStoreValuesCount;
    XCTAssertTrue(storedAttributeDifferFromMTRDevicePercentage < 10.0);

    // Check that the new device is already primed.
    XCTAssertTrue(newDevice.deviceCachePrimed);

    // Check that the new device has an estimated subscription latency.
    XCTAssertNotNil(newDevice.estimatedSubscriptionLatency);

    // Check that this estimate is positive, since subscribing must have taken
    // some time.
    XCTAssertGreaterThan(newDevice.estimatedSubscriptionLatency.doubleValue, 0);

    // Check that the highest observed event number is also not nil.  This value
    // might be zero if there was an event but it was the first one the server ever
    // generated.
    NSNumber * oldHighestObservedEventNumber = newDevice.highestObservedEventNumber;
    XCTAssertNotNil(oldHighestObservedEventNumber);

    // Check that we have had no events reported so far: this is a new device.
    XCTAssertEqual(newDevice.unitTestEventsReportedSinceLastCheck, 0);

    // Now set up new delegate for the new device and verify that once subscription reestablishes, the data version filter loaded from storage will work
    __auto_type * newDelegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * newDeviceSubscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up for new device"];
    XCTestExpectation * newDeviceGotClusterDataPersisted = nil;
    if (!disableStorageBehaviorOptimization) {
        newDeviceGotClusterDataPersisted = [self expectationWithDescription:@"Cluster data persisted on new device"];
    }

    newDelegate.onReportEnd = ^{
        [newDeviceSubscriptionExpectation fulfill];
    };
    newDelegate.onClusterDataPersisted = ^{
        [newDeviceGotClusterDataPersisted fulfill];
    };

    __block BOOL newOnDeviceCachePrimedCalled = NO;
    newDelegate.onDeviceCachePrimed = ^{
        newOnDeviceCachePrimedCalled = YES;
    };

    [newDevice setDelegate:newDelegate queue:queue];

    [self waitForExpectations:@[ newDeviceSubscriptionExpectation ] timeout:60];
    if (!disableStorageBehaviorOptimization) {
        [self waitForExpectations:@[ newDeviceGotClusterDataPersisted ] timeout:60];
        newDelegate.onClusterDataPersisted = nil;
    }
    newDelegate.onReportEnd = nil;

    XCTAssertFalse(newOnDeviceCachePrimedCalled);

    // 1) MTRDevice actually gets some attributes reported more than once
    // 2) Some attributes do change on resubscribe
    //   * With all-clusters-app as of 2024-02-10, out of 1287 persisted attributes, still 450 attributes were reported with filter
    // And so conservatively, assert that data version filters save at least 300 entries.
    NSUInteger storedAttributeCountDifferenceFromMTRDeviceReport = dataStoreValuesCount - [newDevice unitTestAttributesReportedSinceLastCheck];
    XCTAssertTrue(storedAttributeCountDifferenceFromMTRDeviceReport > 300);

    NSNumber * newHighestObservedEventNumber = newDevice.highestObservedEventNumber;
    XCTAssertNotNil(newHighestObservedEventNumber);

    // In theory we could have missed some events, but in practice that's not
    // likely to happen in this context.
    XCTAssertEqual(newHighestObservedEventNumber.unsignedIntValue - oldHighestObservedEventNumber.unsignedIntValue,
        newDevice.unitTestEventsReportedSinceLastCheck);

    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test009_TestDataStoreMTRDevice
{
    [self doDataStoreMTRDeviceTestWithStorageDelegate:[[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]] disableStorageBehaviorOptimization:NO];
}

- (void)test010_TestDataStoreMTRDeviceWithBulkReadWrite
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    // First do the same test as the above
    [self doDataStoreMTRDeviceTestWithStorageDelegate:storageDelegate disableStorageBehaviorOptimization:NO];

    // Then restart controller with same storage and see that bulk read through MTRDevice initialization works

    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // No need to commission device - just look at device count
    NSDictionary<NSNumber *, NSNumber *> * deviceAttributeCounts = [controller unitTestGetDeviceAttributeCounts];
    XCTAssertTrue(deviceAttributeCounts.count > 0);
    NSUInteger totalAttributes = 0;
    for (NSNumber * nodeID in deviceAttributeCounts) {
        totalAttributes += deviceAttributeCounts[nodeID].unsignedIntegerValue;
    }
    XCTAssertTrue(totalAttributes > 300);

    // Now try forgetting this device and make sure all the info we had for it
    // goes away.
    NSNumber * deviceID = @(17);
    __auto_type * dataStore = controller.controllerDataStore;
    XCTAssertNotNil(deviceAttributeCounts[deviceID]);
    XCTAssertNotNil([dataStore findResumptionInfoByNodeID:deviceID]);
    XCTAssertNotNil([dataStore getStoredDeviceDataForNodeID:deviceID]);
    XCTAssertNotNil([dataStore getStoredClusterDataForNodeID:deviceID]);
    __auto_type * nodesWithStoredData = controller.nodesWithStoredData;
    XCTAssertTrue([nodesWithStoredData containsObject:deviceID]);
    XCTAssertEqualObjects(nodesWithStoredData, dataStore.nodesWithStoredData);
    XCTAssertEqualObjects(nodesWithStoredData, deviceAttributeCounts.allKeys);

    [controller forgetDeviceWithNodeID:deviceID];
    deviceAttributeCounts = [controller unitTestGetDeviceAttributeCounts];
    XCTAssertNil(deviceAttributeCounts[deviceID]);
    XCTAssertNil([dataStore findResumptionInfoByNodeID:deviceID]);
    XCTAssertNil([dataStore getStoredDeviceDataForNodeID:deviceID]);
    XCTAssertNil([dataStore getStoredClusterDataForNodeID:deviceID]);
    nodesWithStoredData = controller.nodesWithStoredData;
    XCTAssertFalse([nodesWithStoredData containsObject:deviceID]);
    XCTAssertEqualObjects(nodesWithStoredData, dataStore.nodesWithStoredData);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)test011_TestDataStoreMTRDeviceWithStorageBehaviorOptimizationDisabled
{
    [self doDataStoreMTRDeviceTestWithStorageDelegate:[[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]] disableStorageBehaviorOptimization:YES];
}

// TODO: Factor out startControllerWithRootKeys into a test helper, move these
// suspension tests to a different file.
- (void)test012_startSuspended
{
    // Needs to match the 888 == 0x378 for the node ID below.
    __auto_type * operationalBrowser = [[MTRPerControllerStorageTestsOperationalBrowser alloc] initWithNodeID:@"0000000000000378"];
    XCTestExpectation * initialAdvertisingExpectation = [self expectationWithDescription:@"Controller advertising initially"];
    operationalBrowser.addedExpectation = initialAdvertisingExpectation;
    initialAdvertisingExpectation.inverted = YES; // We should not in fact advertise, since we are suspended.

    NSError * error;
    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    __auto_type * controller = [self startControllerWithRootKeys:[[MTRTestKeys alloc] init]
                                                 operationalKeys:[[MTRTestKeys alloc] init]
                                                        fabricID:@555
                                                          nodeID:@888
                                                         storage:storageDelegate
                                           caseAuthenticatedTags:nil
                                                  paramsModifier:^(MTRDeviceControllerExternalCertificateParameters * params) {
                                                      params.startSuspended = YES;
                                                      params.shouldAdvertiseOperational = YES;
                                                  }
                                                           error:&error];

    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue(controller.running);
    XCTAssertTrue(controller.suspended);

    // Test that a suspended controller can't set up a commissioning session.
    __auto_type * payload = [MTRSetupPayload setupPayloadWithOnboardingPayload:kOnboardingPayload error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(payload);

    [controller setupCommissioningSessionWithPayload:payload newNodeID:@(17) error:&error];
    XCTAssertNotNil(error);

    [self waitForExpectations:@[ initialAdvertisingExpectation ] timeout:kTimeoutInSeconds];

    [controller shutdown];

    [operationalBrowser shutdown];
}

- (void)test013_suspendDevices
{
    // getMTRDevice uses "123" for the node ID of the controller, which is hex 0x7B
    __auto_type * operationalBrowser = [[MTRPerControllerStorageTestsOperationalBrowser alloc] initWithNodeID:@"000000000000007B"];
    XCTestExpectation * initialAdvertisingExpectation = [self expectationWithDescription:@"Controller advertising initially"];
    operationalBrowser.addedExpectation = initialAdvertisingExpectation;

    NSNumber * deviceID = @(17);
    __auto_type * device = [self getMTRDevice:deviceID];
    __auto_type * controller = device.deviceController;

    XCTAssertFalse(controller.suspended);

    [self waitForExpectations:@[ initialAdvertisingExpectation ] timeout:kTimeoutInSeconds];

    __auto_type queue = dispatch_get_main_queue();
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * initialSubscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];
    XCTestExpectation * initialReachableExpectation = [self expectationWithDescription:@"Device initially became reachable"];
    XCTestExpectation * initialUnreachableExpectation = [self expectationWithDescription:@"Device initially became unreachable"];
    initialUnreachableExpectation.inverted = YES;

    delegate.onReachable = ^{
        [initialReachableExpectation fulfill];
    };

    delegate.onNotReachable = ^{
        // We do not expect to land here.
        [initialUnreachableExpectation fulfill];
    };

    delegate.onReportEnd = ^{
        [initialSubscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];
    [self waitForExpectations:@[ initialReachableExpectation, initialSubscriptionExpectation ] timeout:kSubscriptionTimeoutInSeconds];
    // Separately wait for the unreachable bit, so we don't end up waiting kSubscriptionTimeoutInSeconds
    // seconds for it.
    [self waitForExpectations:@[ initialUnreachableExpectation ] timeout:0];

    // Test that sending a command works.  Clear the delegate's onReportEnd
    // first, so reports from the command don't trigger it.
    delegate.onReportEnd = nil;
    XCTestExpectation * toggle1Expectation = [self expectationWithDescription:@"toggle 1"];
    __auto_type * cluster = [[MTRClusterOnOff alloc] initWithDevice:device endpointID:@(1) queue:queue];
    [cluster toggleWithExpectedValues:nil expectedValueInterval:nil completion:^(NSError * _Nullable error) {
        XCTAssertNil(error);
        [toggle1Expectation fulfill];
    }];

    [self waitForExpectations:@[ toggle1Expectation ] timeout:kTimeoutInSeconds];

    XCTestExpectation * becameUnreachableExpectation = [self expectationWithDescription:@"Device became unreachable"];
    delegate.onNotReachable = ^{
        [becameUnreachableExpectation fulfill];
    };

    XCTestExpectation * suspendedExpectation = [self expectationWithDescription:@"Controller has been suspended"];
    __auto_type * suspensionDelegate = [[MTRPerControllerStorageTestsSuspensionDelegate alloc] initWithExpectation:suspendedExpectation expectedSuspensionState:YES];
    [controller addDeviceControllerDelegate:suspensionDelegate queue:queue];

    XCTestExpectation * browseStoppedExpectation = [self expectationWithDescription:@"Operational browse has stopped"];
    MTRSetLogCallback(MTRLogTypeProgress, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:@"stopping persistent operational browse"]) {
            [browseStoppedExpectation fulfill];
        }
    });

    XCTestExpectation * advertisingStoppedExpectation = [self expectationWithDescription:@"Controller stopped advertising"];
    operationalBrowser.removedExpectation = advertisingStoppedExpectation;

    [controller suspend];
    XCTAssertTrue(controller.suspended);

    // Test that sending a command no longer works.
    XCTestExpectation * toggle2Expectation = [self expectationWithDescription:@"toggle 2"];
    [cluster toggleWithExpectedValues:nil expectedValueInterval:nil completion:^(NSError * _Nullable error) {
        XCTAssertNotNil(error);
        [toggle2Expectation fulfill];
    }];

    [self waitForExpectations:@[ becameUnreachableExpectation, toggle2Expectation, suspendedExpectation, browseStoppedExpectation, advertisingStoppedExpectation ] timeout:kTimeoutInSeconds];

    XCTestExpectation * newSubscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up again"];
    XCTestExpectation * newReachableExpectation = [self expectationWithDescription:@"Device became reachable again"];
    delegate.onReachable = ^{
        [newReachableExpectation fulfill];
    };

    delegate.onReportEnd = ^{
        [newSubscriptionExpectation fulfill];
    };

    XCTestExpectation * resumedExpectation = [self expectationWithDescription:@"Controller has been resumed"];
    suspensionDelegate.expectation = resumedExpectation;
    suspensionDelegate.expectedSuspensionState = NO;

    XCTestExpectation * browseRestartedExpectation = [self expectationWithDescription:@"Operational browse has re-started"];
    MTRSetLogCallback(MTRLogTypeProgress, ^(MTRLogType type, NSString * moduleName, NSString * message) {
        if ([message containsString:@"trying to start persistent operational browse"]) {
            [browseRestartedExpectation fulfill];
        }
    });

    XCTestExpectation * advertisingResumedExpectation = [self expectationWithDescription:@"Controller resumed advertising"];
    operationalBrowser.addedExpectation = advertisingResumedExpectation;

    [controller resume];
    XCTAssertFalse(controller.suspended);

    [self waitForExpectations:@[ newSubscriptionExpectation, newReachableExpectation, resumedExpectation, browseRestartedExpectation, advertisingResumedExpectation ] timeout:kSubscriptionTimeoutInSeconds];

    MTRSetLogCallback(MTRLogTypeProgress, nil);

    // Test that sending a command works again.  Clear the delegate's onReportEnd
    // first, so reports from the command don't trigger it.
    delegate.onReportEnd = nil;
    XCTestExpectation * toggle3Expectation = [self expectationWithDescription:@"toggle 3"];
    [cluster toggleWithExpectedValues:nil expectedValueInterval:nil completion:^(NSError * _Nullable error) {
        XCTAssertNil(error);
        [toggle3Expectation fulfill];
    }];

    [self waitForExpectations:@[ toggle3Expectation ] timeout:kTimeoutInSeconds];

    [controller removeDevice:device];
    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];

    [operationalBrowser shutdown];
}

- (void)test014_TestDataStoreMTRDeviceInvalidateFlush
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;

    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceStorageBehaviorConfiguration * storageBehaviorConfiguration = [MTRDeviceStorageBehaviorConfiguration configurationWithDefaultStorageBehavior];
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer
                                            storageBehaviorConfiguration:storageBehaviorConfiguration];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now commission the device, to test that that works.
    NSNumber * deviceID = @(17);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];

    delegate.skipSetupSubscription = YES;

    // Read the base storage key count (case session resumption etc.)
    NSUInteger baseStorageKeyCount = storageDelegate.count;

    [device setDelegate:delegate queue:queue];

    NSArray<NSDictionary<NSString *, id> *> * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(1) attributeID:@(1)],
        MTRDataKey : @ {
            MTRDataVersionKey : @(1),
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(1),
        }
    } ];

    // Inject first report as priming report, which gets persisted immediately
    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    sleep(1);

    // Verify priming report persisted before hitting storage delay
    XCTAssertGreaterThan(storageDelegate.count, baseStorageKeyCount);
    // Now set the base count to the after-priming number
    baseStorageKeyCount = storageDelegate.count;

    NSArray<NSDictionary<NSString *, id> *> * attributeReport2 = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(0) clusterID:@(2) attributeID:@(2)],
        MTRDataKey : @ {
            MTRDataVersionKey : @(2),
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(2),
        }
    } ];

    // Inject second report with different cluster
    [device unitTestInjectAttributeReport:attributeReport2 fromSubscription:YES];

    sleep(1);

    // No additional entries a second after report - under storage delay
    XCTAssertEqual(storageDelegate.count, baseStorageKeyCount);

    // Immediately shut down controller and force flush to storage
    [controller shutdown];
    XCTAssertFalse([controller isRunning]);

    // Make sure there are more than base count entries
    XCTAssertGreaterThan(storageDelegate.count, baseStorageKeyCount);

    // Now restart controller to decommission the device
    controller = [self startControllerWithRootKeys:rootKeys
                                   operationalKeys:operationalKeys
                                          fabricID:fabricID
                                            nodeID:nodeID
                                           storage:storageDelegate
                                             error:&error
                                 certificateIssuer:&certificateIssuer
                      storageBehaviorConfiguration:storageBehaviorConfiguration];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
}

- (MTRDeviceController *)startControllerForDelegateCallCountingWithStorage:(MTRTestPerControllerStorage *)storageDelegate
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSError * error;
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(456)
                                                                  nodeID:@(123)
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer
                                            storageBehaviorConfiguration:[MTRDeviceStorageBehaviorConfiguration configurationWithStorageBehaviorOptimizationDisabled]];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);
    return controller;
}

- (void)injectReportAndWaitForPersistence:(NSArray<NSDictionary<NSString *, id> *> *)attributeReport device:(MTRDevice *)device delegate:(MTRDeviceTestDelegate *)delegate
{
    XCTestExpectation * persisted = [self expectationWithDescription:@"Cluster data persisted"];
    delegate.onClusterDataPersisted = ^{
        [persisted fulfill];
    };
    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];
    [self waitForExpectations:@[ persisted ] timeout:kTimeoutInSeconds];
    delegate.onClusterDataPersisted = nil;

    dispatch_sync(_storageQueue, ^ {});
}

- (NSNumber *)persistEventAndAttributeChangeWithController:(MTRDeviceController *)controller storage:(MTRTestPerControllerStorage *)storageDelegate
{
    NSNumber * deviceID = @(17);
    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * delegate = [self delegateForDeviceWithoutSubscription:device];

    [self injectReportAndWaitForPersistence:[self onOffReportWithDataVersion:@(1)] device:device delegate:delegate];
    XCTAssertTrue(device.deviceCachePrimed);
    [storageDelegate resetRecordedCalls];

    [self injectEventNumber:@(42) device:device];
    XCTAssertEqualObjects(device.highestObservedEventNumber, @(42));

    [self injectReportAndWaitForPersistence:[self onOffReportWithDataVersion:@(2)] device:device delegate:delegate];

    __auto_type * dataStore = controller.controllerDataStore;
    XCTAssertEqualObjects([dataStore getStoredDeviceDataForNodeID:deviceID][@"highestObservedEventNumber"], @(42));
    MTRClusterPath * clusterPath = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(6)];
    XCTAssertEqualObjects([dataStore getStoredClusterDataForNodeID:deviceID][clusterPath].dataVersion, @(2));

    return deviceID;
}

- (void)testPersistWithoutBulkStoreWritesDeviceDataAndClusterDataPerKey
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];

    NSNumber * deviceID = [self persistEventAndAttributeChangeWithController:controller storage:storageDelegate];

    __auto_type * dataStore = controller.controllerDataStore;
    XCTAssertEqual(storageDelegate.bulkStoreKeys.count, 0);
    __auto_type * expectedKeys = [NSSet setWithArray:@[ [dataStore _deviceDataKeyForNodeID:deviceID], [dataStore _clusterDataKeyForNodeID:deviceID endpointID:@(1) clusterID:@(6)] ]];
    XCTAssertEqualObjects([NSSet setWithArray:storageDelegate.singleStoreKeys], expectedKeys);
    XCTAssertEqual(storageDelegate.singleStoreKeys.count, expectedKeys.count);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (id)resumptionInfoForNodeID:(NSNumber *)nodeID resumptionIDByte:(uint8_t)resumptionIDByte
{
    uint8_t resumptionIDBytes[16];
    memset(resumptionIDBytes, resumptionIDByte, sizeof(resumptionIDBytes));
    uint64_t nodeIDValue = nodeID.unsignedLongLongValue;
    memcpy(resumptionIDBytes, &nodeIDValue, sizeof(nodeIDValue));
    uint8_t sharedSecretBytes[32];
    memset(sharedSecretBytes, resumptionIDByte ^ 0xFF, sizeof(sharedSecretBytes));

    // MTRCASESessionResumptionInfo is not exported from the framework.
    id info = [[NSClassFromString(@"MTRCASESessionResumptionInfo") alloc] init];
    XCTAssertNotNil(info);
    [info setValue:nodeID forKey:@"nodeID"];
    [info setValue:[NSData dataWithBytes:resumptionIDBytes length:sizeof(resumptionIDBytes)] forKey:@"resumptionID"];
    [info setValue:[NSData dataWithBytes:sharedSecretBytes length:sizeof(sharedSecretBytes)] forKey:@"sharedSecret"];
    [info setValue:[NSSet set] forKey:@"caseAuthenticatedTags"];
    return info;
}

static NSString * ResumptionByNodeIDTestKey(NSNumber * nodeID)
{
    return [NSString stringWithFormat:@"caseResumptionByNodeID/%llx", nodeID.unsignedLongLongValue];
}

static NSString * ResumptionByResumptionIDTestKey(NSData * resumptionID)
{
    return [NSString stringWithFormat:@"caseResumptionByResumptionID/%@", [resumptionID base64EncodedStringWithOptions:0]];
}

static NSString * const kResumptionNodeListTestKey = @"caseResumptionNodeList";

- (void)checkStoredResumptionInfo:(id)info replacedResumptionID:(nullable NSData *)replacedResumptionID controller:(MTRDeviceController *)controller
{
    __auto_type * dataStore = controller.controllerDataStore;
    NSNumber * nodeID = [info valueForKey:@"nodeID"];
    NSData * resumptionID = [info valueForKey:@"resumptionID"];
    id byNodeID = [dataStore findResumptionInfoByNodeID:nodeID];
    XCTAssertEqualObjects([byNodeID valueForKey:@"resumptionID"], resumptionID);
    XCTAssertEqualObjects([byNodeID valueForKey:@"sharedSecret"], [info valueForKey:@"sharedSecret"]);
    id byResumptionID = [dataStore findResumptionInfoByResumptionID:resumptionID];
    XCTAssertEqualObjects([byResumptionID valueForKey:@"nodeID"], nodeID);
    if (replacedResumptionID) {
        XCTAssertNil([dataStore findResumptionInfoByResumptionID:replacedResumptionID]);
    }
    XCTAssertTrue([dataStore.nodesWithStoredData containsObject:nodeID]);
}

- (void)doStoreResumptionInfoTestWithStorage:(MTRTestPerControllerStorage *)storageDelegate checkCalls:(void (^)(NSSet<NSString *> * storedKeys))checkCalls
{
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;

    NSNumber * nodeID = @(0x55);
    NSNumber * otherNodeID = @(0x66);
    id first = [self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01];
    id second = [self resumptionInfoForNodeID:nodeID resumptionIDByte:0x02];
    id otherNode = [self resumptionInfoForNodeID:otherNodeID resumptionIDByte:0x03];
    NSData * firstResumptionID = [first valueForKey:@"resumptionID"];
    NSData * secondResumptionID = [second valueForKey:@"resumptionID"];
    NSData * otherNodeResumptionID = [otherNode valueForKey:@"resumptionID"];

    [storageDelegate resetRecordedCalls];
    [dataStore storeResumptionInfo:first];
    checkCalls([NSSet setWithArray:@[ ResumptionByNodeIDTestKey(nodeID), ResumptionByResumptionIDTestKey(firstResumptionID), kResumptionNodeListTestKey ]]);
    XCTAssertEqualObjects(storageDelegate.removedKeys, @[]);
    [self checkStoredResumptionInfo:first replacedResumptionID:nil controller:controller];

    [storageDelegate resetRecordedCalls];
    [dataStore storeResumptionInfo:second];
    checkCalls([NSSet setWithArray:@[ ResumptionByNodeIDTestKey(nodeID), ResumptionByResumptionIDTestKey(secondResumptionID) ]]);
    XCTAssertEqualObjects(storageDelegate.removedKeys, @[ ResumptionByResumptionIDTestKey(firstResumptionID) ]);
    [self checkStoredResumptionInfo:second replacedResumptionID:firstResumptionID controller:controller];

    [storageDelegate resetRecordedCalls];
    [dataStore storeResumptionInfo:otherNode];
    checkCalls([NSSet setWithArray:@[ ResumptionByNodeIDTestKey(otherNodeID), ResumptionByResumptionIDTestKey(otherNodeResumptionID), kResumptionNodeListTestKey ]]);
    [self checkStoredResumptionInfo:otherNode replacedResumptionID:nil controller:controller];
    [self checkStoredResumptionInfo:second replacedResumptionID:firstResumptionID controller:controller];

    __block id storedNodeList;
    dispatch_sync(_storageQueue, ^{
        storedNodeList = [storageDelegate controller:controller valueForKey:kResumptionNodeListTestKey securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });
    XCTAssertEqualObjects([NSSet setWithArray:storedNodeList], ([NSSet setWithArray:@[ nodeID, otherNodeID ]]));
    XCTAssertEqual([storedNodeList count], 2);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testStoreResumptionInfoUsesOneBulkStore
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    [self doStoreResumptionInfoTestWithStorage:storageDelegate checkCalls:^(NSSet<NSString *> * storedKeys) {
        XCTAssertEqualObjects(storageDelegate.singleStoreKeys, @[]);
        XCTAssertEqual(storageDelegate.bulkStoreKeys.count, 1);
        XCTAssertEqualObjects(storageDelegate.bulkStoreKeys.firstObject, storedKeys);
    }];
}

- (void)testStoreResumptionInfoWithoutBulkStoreWritesPerKey
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    [self doStoreResumptionInfoTestWithStorage:storageDelegate checkCalls:^(NSSet<NSString *> * storedKeys) {
        XCTAssertEqual(storageDelegate.bulkStoreKeys.count, 0);
        XCTAssertEqualObjects([NSSet setWithArray:storageDelegate.singleStoreKeys], storedKeys);
        XCTAssertEqual(storageDelegate.singleStoreKeys.count, storedKeys.count);
    }];
}

- (MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys operationalKeys:(MTRTestKeys *)operationalKeys nodeID:(NSNumber *)nodeID storage:(MTRTestPerControllerStorage *)storageDelegate
{
    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(456)
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);
    return controller;
}

- (void)testForgottenNodeStaysForgottenAcrossControllerRestart
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    NSNumber * forgottenNodeID = @(0x55);
    NSNumber * keptNodeID = @(0x66);

    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:forgottenNodeID resumptionIDByte:0x01]];
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:keptNodeID resumptionIDByte:0x02]];

    [controller forgetDeviceWithNodeID:forgottenNodeID];
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:keptNodeID resumptionIDByte:0x03]];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[ keptNodeID ]);
    [controller shutdown];

    controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[ keptNodeID ]);
    XCTAssertNil([controller.controllerDataStore findResumptionInfoByNodeID:forgottenNodeID]);
    XCTAssertNotNil([controller.controllerDataStore findResumptionInfoByNodeID:keptNodeID]);
    [controller shutdown];
}

- (void)testClearedResumptionInfoStaysClearedAcrossControllerRestart
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    [controller.controllerDataStore storeResumptionInfo:[self resumptionInfoForNodeID:@(0x55) resumptionIDByte:0x01]];
    [controller.controllerDataStore storeResumptionInfo:[self resumptionInfoForNodeID:@(0x66) resumptionIDByte:0x02]];
    [controller shutdown];

    // A new controller node ID clears all resumption info at startup.
    controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(124) storage:storageDelegate];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);
    [controller shutdown];

    controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(124) storage:storageDelegate];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);
    [controller shutdown];
}

- (id)storedValueForKey:(NSString *)key storage:(MTRTestPerControllerStorage *)storageDelegate controller:(MTRDeviceController *)controller
{
    __block id value;
    dispatch_sync(_storageQueue, ^{
        value = [storageDelegate controller:controller valueForKey:key securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });
    return value;
}

- (void)testResumptionNodeListStoreIsRetriedAfterFailure
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;
    NSNumber * nodeID = @(0x55);
    NSNumber * otherNodeID = @(0x66);

    __block BOOL failNodeListStore = YES;
    storageDelegate.shouldFailStore = ^BOOL(NSSet<NSString *> * keys) {
        return failNodeListStore && [keys containsObject:kResumptionNodeListTestKey];
    };

    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01]];
    XCTAssertNil([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller]);
    failNodeListStore = NO;
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x02]];
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], @[ nodeID ]);

    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:otherNodeID resumptionIDByte:0x03]];
    failNodeListStore = YES;
    [controller forgetDeviceWithNodeID:nodeID];
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], (@[ nodeID, otherNodeID ]));
    failNodeListStore = NO;
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:otherNodeID resumptionIDByte:0x04]];
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], @[ otherNodeID ]);

    [controller shutdown];
}

- (void)checkResumptionNodeListMatchesStoredKeys:(MTRTestPerControllerStorage *)storageDelegate controller:(MTRDeviceController *)controller
{
    __block NSDictionary<NSString *, id> * values;
    dispatch_sync(_storageQueue, ^{
        values = [storageDelegate valuesForController:controller securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });

    NSCountedSet<NSNumber *> * nodesWithNodeIDKey = [NSCountedSet set];
    NSCountedSet<NSNumber *> * nodesWithResumptionIDKey = [NSCountedSet set];
    for (NSString * key in values) {
        if ([key hasPrefix:@"caseResumptionByNodeID/"]) {
            [nodesWithNodeIDKey addObject:[values[key] valueForKey:@"nodeID"]];
        } else if ([key hasPrefix:@"caseResumptionByResumptionID/"]) {
            [nodesWithResumptionIDKey addObject:[values[key] valueForKey:@"nodeID"]];
        }
    }
    NSArray<NSNumber *> * nodeList = values[kResumptionNodeListTestKey] ?: @[];
    XCTAssertEqual(nodeList.count, [NSSet setWithArray:nodeList].count);
    XCTAssertEqualObjects([NSSet setWithArray:nodeList], [NSSet setWithArray:nodesWithNodeIDKey.allObjects]);
    XCTAssertEqualObjects([NSSet setWithArray:nodeList], [NSSet setWithArray:nodesWithResumptionIDKey.allObjects]);
    for (NSNumber * nodeID in nodeList) {
        XCTAssertEqual([nodesWithNodeIDKey countForObject:nodeID], 1);
        XCTAssertEqual([nodesWithResumptionIDKey countForObject:nodeID], 1);
    }
}

// A store that stops partway can leave a node with its node ID record but not its resumption ID record, so after a
// termination only the node ID records have to match the node list.
- (void)checkResumptionNodeListMatchesNodeIDKeys:(MTRTestPerControllerStorage *)storageDelegate controller:(MTRDeviceController *)controller
{
    __block NSDictionary<NSString *, id> * values;
    dispatch_sync(_storageQueue, ^{
        values = [storageDelegate valuesForController:controller securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
    });

    NSMutableSet<NSNumber *> * nodesWithNodeIDKey = [NSMutableSet set];
    for (NSString * key in values) {
        if ([key hasPrefix:@"caseResumptionByNodeID/"]) {
            [nodesWithNodeIDKey addObject:[values[key] valueForKey:@"nodeID"]];
        }
    }
    NSArray<NSNumber *> * nodeList = values[kResumptionNodeListTestKey] ?: @[];
    XCTAssertEqual(nodeList.count, [NSSet setWithArray:nodeList].count);
    XCTAssertEqualObjects([NSSet setWithArray:nodeList], nodesWithNodeIDKey);
}

- (void)testResumptionNodeListMatchesStoredKeysAfterStoreAndClear
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;
    NSNumber * nodeID = @(0x55);
    NSNumber * otherNodeID = @(0x66);

    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:otherNodeID resumptionIDByte:0x01]];
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x02]];
    [dataStore clearResumptionInfoForNodeID:nodeID];
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x03]];
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];
    [dataStore clearAllResumptionInfo];
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x04]];
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];

    dispatch_queue_t storeQueue = dispatch_queue_create("test.resumption.store", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_t clearQueue = dispatch_queue_create("test.resumption.clear", DISPATCH_QUEUE_SERIAL);
    dispatch_group_t group = dispatch_group_create();
    for (int i = 0; i < 1000; ++i) {
        id info = [self resumptionInfoForNodeID:nodeID resumptionIDByte:(uint8_t) (0x10 + i % 0xE0)];
        dispatch_group_async(group, storeQueue, ^{
            [dataStore storeResumptionInfo:info];
        });
        dispatch_group_async(group, clearQueue, ^{
            [dataStore clearResumptionInfoForNodeID:nodeID];
        });
    }
    XCTAssertEqual(dispatch_group_wait(group, dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC)), 0);
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];

    [controller shutdown];
}

- (void)failNextResumptionNodeListStore:(MTRTestPerControllerStorage *)storageDelegate
{
    __block BOOL failNodeListStore = YES;
    storageDelegate.shouldFailStore = ^BOOL(NSSet<NSString *> * keys) {
        BOOL fail = failNodeListStore && [keys containsObject:kResumptionNodeListTestKey];
        if (fail) {
            failNodeListStore = NO;
        }
        return fail;
    };
}

- (void)testClearOfAbsentNodeRetriesFailedResumptionNodeListStore
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;
    NSNumber * nodeID = @(0x55);

    storageDelegate.shouldFailStore = ^BOOL(NSSet<NSString *> * keys) {
        return [keys containsObject:kResumptionNodeListTestKey];
    };
    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01]];
    XCTAssertNil([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller]);

    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);

    storageDelegate.shouldFailStore = nil;
    [dataStore clearResumptionInfoForNodeID:@(0x77)];
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], @[]);
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];

    [controller shutdown];
}

- (void)testFailedResumptionStoreWithoutBulkStoreLeavesNoNodeOrKeys
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    NSNumber * nodeID = @(0x55);
    storageDelegate.shouldFailStore = ^BOOL(NSSet<NSString *> * keys) {
        return [keys containsObject:ResumptionByNodeIDTestKey(nodeID)];
    };

    NSUInteger keyCount = storageDelegate.count;
    [controller.controllerDataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01]];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);
    XCTAssertEqual(storageDelegate.count, keyCount);

    [controller shutdown];
}

- (void)testClearAllRetriesFailedResumptionNodeListStore
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;
    NSNumber * nodeID = @(0x55);

    [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01]];
    [self failNextResumptionNodeListStore:storageDelegate];
    [dataStore clearResumptionInfoForNodeID:nodeID];
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], @[ nodeID ]);

    [dataStore clearAllResumptionInfo];
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], @[]);

    [controller shutdown];
}

- (void)testPartlyStoredFailedResumptionStoreLeavesNoNodeListedAcrossControllerRestart
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    NSNumber * nodeID = @(0x55);

    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    storageDelegate.shouldFailStore = ^BOOL(NSSet<NSString *> * keys) {
        return [keys containsObject:ResumptionByNodeIDTestKey(nodeID)];
    };
    storageDelegate.keysStoredByFailedBulkStore = ^(NSSet<NSString *> * keys) {
        return [NSSet setWithObject:kResumptionNodeListTestKey];
    };
    [controller.controllerDataStore storeResumptionInfo:[self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01]];
    storageDelegate.shouldFailStore = nil;
    storageDelegate.keysStoredByFailedBulkStore = nil;
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];
    [controller shutdown];

    controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    XCTAssertEqualObjects(controller.nodesWithStoredData, @[]);
    [controller shutdown];
}

- (void)doFailedResumptionRemovalTestWithFailingKey:(NSString * (^)(NSNumber * nodeID, NSData * resumptionID))failingKey
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    NSNumber * nodeID = @(0x55);
    id resumptionInfo = [self resumptionInfoForNodeID:nodeID resumptionIDByte:0x01];
    NSString * keyToFail = failingKey(nodeID, [resumptionInfo valueForKey:@"resumptionID"]);

    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    [controller.controllerDataStore storeResumptionInfo:resumptionInfo];
    storageDelegate.shouldFailRemove = ^BOOL(NSString * key) {
        return [key isEqualToString:keyToFail];
    };
    [controller.controllerDataStore clearResumptionInfoForNodeID:nodeID];
    storageDelegate.shouldFailRemove = nil;
    XCTAssertEqualObjects([self storedValueForKey:kResumptionNodeListTestKey storage:storageDelegate controller:controller], @[ nodeID ]);
    [controller shutdown];

    controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
    [controller.controllerDataStore clearAllResumptionInfo];
    XCTAssertNil([self storedValueForKey:ResumptionByNodeIDTestKey(nodeID) storage:storageDelegate controller:controller]);
    XCTAssertNil([self storedValueForKey:keyToFail storage:storageDelegate controller:controller]);
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];
    [controller shutdown];
}

- (void)testFailedNodeIDRemovalLeavesResumptionInfoClearableAcrossControllerRestart
{
    [self doFailedResumptionRemovalTestWithFailingKey:^NSString *(NSNumber * nodeID, NSData * resumptionID) {
        return ResumptionByNodeIDTestKey(nodeID);
    }];
}

- (void)testFailedResumptionIDRemovalLeavesResumptionInfoClearableAcrossControllerRestart
{
    [self doFailedResumptionRemovalTestWithFailingKey:^NSString *(NSNumber * nodeID, NSData * resumptionID) {
        return ResumptionByResumptionIDTestKey(resumptionID);
    }];
}

- (MTRDeviceController *)startControllerWithRootKeys:(MTRTestKeys *)rootKeys operationalKeys:(MTRTestKeys *)operationalKeys persistingImmediatelyToStorage:(MTRTestPerControllerStorage *)storageDelegate
{
    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(456)
                                                                  nodeID:@(123)
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:nil
                                            storageBehaviorConfiguration:[MTRDeviceStorageBehaviorConfiguration configurationWithStorageBehaviorOptimizationDisabled]];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);
    return controller;
}

- (NSArray<NSDictionary<NSString *, id> *> *)onOffReportWithDataVersion:(NSNumber *)dataVersion
{
    return @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:@(1) clusterID:@(6) attributeID:@(0)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersion,
            MTRTypeKey : MTRBooleanValueType,
            MTRValueKey : @(dataVersion.unsignedIntValue % 2),
        }
    } ];
}

- (void)injectEventNumber:(NSNumber *)eventNumber device:(MTRDevice *)device
{
    [device unitTestInjectEventReport:@[ @{
        MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(6) eventID:@(0)],
        MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
        MTREventTimestampDateKey : [NSDate date],
        MTREventPriorityKey : @(MTREventPriorityInfo),
        MTREventNumberKey : eventNumber,
        MTRDataKey : @ {
            MTRTypeKey : MTRStructureValueType,
            MTRValueKey : @[],
        },
    } ]];
    [device unitTestSyncRunOnDeviceQueue:^ {}];
}

- (void)persistEventNumber:(NSNumber *)eventNumber dataVersion:(NSNumber *)dataVersion device:(MTRDevice *)device delegate:(MTRDeviceTestDelegate *)delegate
{
    [self injectEventNumber:eventNumber device:device];
    [self injectReportAndWaitForPersistence:[self onOffReportWithDataVersion:dataVersion] device:device delegate:delegate];
}

- (MTRDeviceTestDelegate *)delegateForDeviceWithoutSubscription:(MTRDevice *)device
{
    __auto_type * delegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    delegate.skipSetupSubscription = YES;
    [device setDelegate:delegate queue:dispatch_get_main_queue()];
    return delegate;
}

- (void)testStorageDelegateWritesForManyDevices
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerForDelegateCallCountingWithStorage:storageDelegate];
    __auto_type * dataStore = controller.controllerDataStore;
    const NSUInteger deviceCount = 64;
    const NSUInteger roundCount = 4;
    MTRClusterPath * clusterPath = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(6)];

    NSMutableArray<MTRDevice *> * devices = [NSMutableArray array];
    NSMutableArray<MTRDeviceTestDelegate *> * delegates = [NSMutableArray array];
    for (NSUInteger i = 0; i < deviceCount; ++i) {
        __auto_type * device = [MTRDevice deviceWithNodeID:@(0x1000 + i) controller:controller];
        __auto_type * delegate = [self delegateForDeviceWithoutSubscription:device];
        [self persistEventNumber:@(100) dataVersion:@(1) device:device delegate:delegate];
        [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:device.nodeID resumptionIDByte:0]];
        [devices addObject:device];
        [delegates addObject:delegate];
    }
    [storageDelegate resetRecordedCalls];

    for (NSUInteger round = 1; round <= roundCount; ++round) {
        for (NSUInteger i = 0; i < deviceCount; ++i) {
            [self persistEventNumber:@(100 + round) dataVersion:@(1 + round) device:devices[i] delegate:delegates[i]];
            [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:devices[i].nodeID resumptionIDByte:(uint8_t) round]];
        }
    }

    NSUInteger persistCount = deviceCount * roundCount;
    NSUInteger resumptionCount = deviceCount * roundCount;
    NSLog(@"%lu devices, %lu persists, %lu resumptions: %lu storeValue, %lu storeValues, %lu removeValue calls",
        (unsigned long) deviceCount, (unsigned long) persistCount, (unsigned long) resumptionCount,
        (unsigned long) storageDelegate.singleStoreKeys.count, (unsigned long) storageDelegate.bulkStoreKeys.count,
        (unsigned long) storageDelegate.removedKeys.count);
    XCTAssertEqual(storageDelegate.singleStoreKeys.count, 0);
    XCTAssertEqual(storageDelegate.bulkStoreKeys.count, persistCount + resumptionCount);
    XCTAssertEqual(storageDelegate.removedKeys.count, resumptionCount);

    for (MTRDevice * device in devices) {
        XCTAssertEqualObjects([dataStore getStoredDeviceDataForNodeID:device.nodeID][@"highestObservedEventNumber"], @(100 + roundCount));
        XCTAssertEqualObjects([dataStore getStoredClusterDataForNodeID:device.nodeID][clusterPath].dataVersion, @(1 + roundCount));
        id expected = [self resumptionInfoForNodeID:device.nodeID resumptionIDByte:(uint8_t) roundCount];
        [self checkStoredResumptionInfo:expected replacedResumptionID:[[self resumptionInfoForNodeID:device.nodeID resumptionIDByte:(uint8_t) (roundCount - 1)] valueForKey:@"resumptionID"] controller:controller];
    }
    [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];

    [controller shutdown];
}

- (void)testTerminationDuringPersistKeepsDeviceDataAndClusterDataTogether
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    NSNumber * deviceID = @(17);
    MTRClusterPath * clusterPath = [MTRClusterPath clusterPathWithEndpointID:@(1) clusterID:@(6)];

    for (NSUInteger writeCount = 0; writeCount <= 3; ++writeCount) {
        __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
        MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys persistingImmediatelyToStorage:storageDelegate];
        __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
        __auto_type * delegate = [self delegateForDeviceWithoutSubscription:device];
        [self persistEventNumber:@(41) dataVersion:@(1) device:device delegate:delegate];

        [storageDelegate terminateAfterWrites:writeCount];
        [self persistEventNumber:@(42) dataVersion:@(2) device:device delegate:delegate];
        [controller shutdown];
        [storageDelegate resumeAfterTermination];

        controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys persistingImmediatelyToStorage:storageDelegate];
        __auto_type * dataStore = controller.controllerDataStore;
        NSNumber * eventNumber = [dataStore getStoredDeviceDataForNodeID:deviceID][@"highestObservedEventNumber"];
        NSNumber * dataVersion = [dataStore getStoredClusterDataForNodeID:deviceID][clusterPath].dataVersion;
        BOOL beforePersist = [eventNumber isEqual:@(41)] && [dataVersion isEqual:@(1)];
        BOOL afterPersist = [eventNumber isEqual:@(42)] && [dataVersion isEqual:@(2)];
        XCTAssertTrue(writeCount == 0 ? beforePersist : afterPersist, @"terminated after %lu writes: event number %@, data version %@", (unsigned long) writeCount, eventNumber, dataVersion);
        [controller shutdown];
    }
}

- (void)testTerminationDuringResumptionStoreKeepsResumptionInfoReachable
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    NSNumber * storedNodeID = @(0x55);
    NSNumber * newNodeID = @(0x66);

    for (NSUInteger writeCount = 0; writeCount <= 7; ++writeCount) {
        __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
        MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
        __auto_type * dataStore = controller.controllerDataStore;
        [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:storedNodeID resumptionIDByte:0x01]];

        [storageDelegate terminateAfterWrites:writeCount];
        [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:newNodeID resumptionIDByte:0x02]];
        [dataStore storeResumptionInfo:[self resumptionInfoForNodeID:storedNodeID resumptionIDByte:0x03]];
        [controller shutdown];
        [storageDelegate resumeAfterTermination];

        controller = [self startControllerWithRootKeys:rootKeys operationalKeys:operationalKeys nodeID:@(123) storage:storageDelegate];
        dataStore = controller.controllerDataStore;
        [self checkResumptionNodeListMatchesNodeIDKeys:storageDelegate controller:controller];
        XCTAssertNotNil([dataStore findResumptionInfoByNodeID:storedNodeID], @"terminated after %lu writes", (unsigned long) writeCount);

        [dataStore clearAllResumptionInfo];
        [self checkResumptionNodeListMatchesStoredKeys:storageDelegate controller:controller];
        XCTAssertNil([dataStore findResumptionInfoByNodeID:newNodeID]);
        XCTAssertNil([dataStore findResumptionInfoByNodeID:storedNodeID]);
        [controller shutdown];
    }
}

// TODO: This might want to go in a separate test file, with some shared setup
// across multiple tests, maybe.  Would need to factor out
// startControllerWithRootKeys into a test helper.
- (void)doTestControllerStartupWithCDCertificates:(NSArray<NSData *> *)cdCertificates
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(456)
                                                                  nodeID:@(123)
                                                                 storage:storageDelegate
                                                   caseAuthenticatedTags:nil
                                                          paramsModifier:^(MTRDeviceControllerExternalCertificateParameters * params) {
                                                              params.certificationDeclarationCertificates = cdCertificates;
                                                          }
                                                                   error:&error];
    XCTAssertNotNil(controller);
    XCTAssertNil(error);
    XCTAssertTrue([controller isRunning]);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testControllerStartupSkipsNonCSACDCertificate
{
    __auto_type * notCDSigningCert = NonCSACertificationDeclarationCertificate();
    XCTAssertNotNil(notCDSigningCert);

    [self doTestControllerStartupWithCDCertificates:@[ notCDSigningCert ]];
}

- (void)testControllerStartupSkipsNonCSACDCertificateAfterValidCertificate
{
    __auto_type * cdSigningCert = CSACertificationDeclarationSigningKey001();
    XCTAssertNotNil(cdSigningCert);
    __auto_type * notCDSigningCert = NonCSACertificationDeclarationCertificate();
    XCTAssertNotNil(notCDSigningCert);

    [self doTestControllerStartupWithCDCertificates:@[ cdSigningCert, notCDSigningCert ]];
}

- (void)testControllerStartupAcceptsRepeatedCSACertificate
{
    __auto_type * cdSigningCert = CSACertificationDeclarationSigningKey001();
    XCTAssertNotNil(cdSigningCert);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];

    // More copies than the CD trust store's CHIP_CONFIG_NUM_CD_KEY_SLOTS; a compiled-in key takes no slot.
    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(456)
                                                                  nodeID:@(123)
                                                                 storage:storageDelegate
                                                   caseAuthenticatedTags:nil
                                                          paramsModifier:^(MTRDeviceControllerExternalCertificateParameters * params) {
                                                              params.certificationDeclarationCertificates = @[ cdSigningCert, cdSigningCert, cdSigningCert, cdSigningCert, cdSigningCert, cdSigningCert ];
                                                          }
                                                                   error:&error];
    XCTAssertNotNil(controller);
    XCTAssertNil(error);
    XCTAssertTrue([controller isRunning]);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testControllerServer
{
    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    NSNumber * fabricID = @(456);

    __auto_type * operationalKeysServer = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeysServer);

    __auto_type * storageDelegateServer = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    XCTAssertNotNil(storageDelegateServer);

    NSNumber * nodeIDServer = @(123);

    NSError * error;
    MTRDeviceController * controllerServer = [self startControllerWithRootKeys:rootKeys
                                                               operationalKeys:operationalKeysServer
                                                                      fabricID:fabricID
                                                                        nodeID:nodeIDServer
                                                                       storage:storageDelegateServer
                                                                         error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controllerServer);
    XCTAssertTrue([controllerServer isRunning]);
    XCTAssertEqualObjects(controllerServer.controllerNodeID, nodeIDServer);

    __auto_type * endpointId1 = @(10);
    __auto_type * endpointId2 = @(20);
    __auto_type * endpointId3 = @(30);
    __auto_type * endpointId4 = @(40);
    __auto_type * clusterId1 = @(0xFFF1FC02);
    __auto_type * clusterId2 = @(0xFFF1FC10);
    __auto_type * clusterRevision1 = @(3);
    __auto_type * clusterRevision2 = @(4);
    __auto_type * attributeId1 = @(0);
    __auto_type * attributeId2 = @(0xFFF10002);

    __auto_type * unsignedIntValue1 = @{
        MTRTypeKey : MTRUnsignedIntegerValueType,
        MTRValueKey : @(5),
    };

    __auto_type * unsignedIntValue2 = @{
        MTRTypeKey : MTRUnsignedIntegerValueType,
        MTRValueKey : @(7),
    };

    __auto_type * structValue1 = @{
        MTRTypeKey : MTRStructureValueType,
        MTRValueKey : @[
            @{
                MTRContextTagKey : @(1),
                MTRDataKey : @ {
                    MTRTypeKey : MTRUnsignedIntegerValueType,
                    MTRValueKey : @(1),
                },
            },
            @{
                MTRContextTagKey : @(2),
                MTRDataKey : @ {
                    MTRTypeKey : MTRUTF8StringValueType,
                    MTRValueKey : @"struct1",
                },
            },
        ],
    };

    __auto_type * structValue2 = @{
        MTRTypeKey : MTRStructureValueType,
        MTRValueKey : @[
            @{
                MTRContextTagKey : @(1),
                MTRDataKey : @ {
                    MTRTypeKey : MTRUnsignedIntegerValueType,
                    MTRValueKey : @(2),
                },
            },
            @{
                MTRContextTagKey : @(2),
                MTRDataKey : @ {
                    MTRTypeKey : MTRUTF8StringValueType,
                    MTRValueKey : @"struct2",
                },
            },
        ],
    };

    __auto_type * listOfStructsValue1 = @{
        MTRTypeKey : MTRArrayValueType,
        MTRValueKey : @[
            @{
                MTRDataKey : structValue1,
            },
            @{
                MTRDataKey : structValue2,
            },
        ],
    };

    __auto_type responsePathFromRequestPath = ^(MTRAttributeRequestPath * path) {
        return [MTRAttributePath attributePathWithEndpointID:path.endpoint clusterID:path.cluster attributeID:path.attribute];
    };

    // Set up an endpoint on the server.
    __auto_type * deviceType1 = [[MTRDeviceTypeRevision alloc] initWithDeviceTypeID:@(0xFFF10001) revision:@(1)];
    XCTAssertNotNil(deviceType1);

    __auto_type * endpoint1 = [[MTRServerEndpoint alloc] initWithEndpointID:endpointId1 deviceTypes:@[ deviceType1 ]];
    XCTAssertNotNil(endpoint1);

    __auto_type * cluster1 = [[MTRServerCluster alloc] initWithClusterID:clusterId1 revision:clusterRevision1];
    XCTAssertNotNil(cluster1);

    __auto_type * cluster2 = [[MTRServerCluster alloc] initWithClusterID:clusterId2 revision:clusterRevision2];
    XCTAssertNotNil(cluster1);

    __auto_type * attribute1 = [[MTRServerAttribute alloc] initReadonlyAttributeWithID:attributeId1 initialValue:unsignedIntValue1 requiredPrivilege:MTRAccessControlEntryPrivilegeView];
    XCTAssertNotNil(attribute1);
    __auto_type * attribute1RequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:endpointId1
                                                                                   clusterID:clusterId1
                                                                                 attributeID:attributeId1];
    XCTAssertNotNil(attribute1RequestPath);
    __auto_type * attribute1ResponsePath = responsePathFromRequestPath(attribute1RequestPath);
    XCTAssertNotNil(attribute1ResponsePath);

    __auto_type * attribute2 = [[MTRServerAttribute alloc] initReadonlyAttributeWithID:attributeId2 initialValue:listOfStructsValue1 requiredPrivilege:MTRAccessControlEntryPrivilegeManage];
    XCTAssertNotNil(attribute2);
    __auto_type * attribute2RequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:endpointId1
                                                                                   clusterID:clusterId2
                                                                                 attributeID:attributeId2];
    XCTAssertNotNil(attribute2RequestPath);
    __auto_type * attribute2ResponsePath = responsePathFromRequestPath(attribute2RequestPath);
    XCTAssertNotNil(attribute2ResponsePath);

    __auto_type * attribute3 = [[MTRServerAttribute alloc] initReadonlyAttributeWithID:attributeId2 initialValue:unsignedIntValue1 requiredPrivilege:MTRAccessControlEntryPrivilegeOperate];
    XCTAssertNotNil(attribute3);
    __auto_type * attribute3RequestPath = [MTRAttributeRequestPath requestPathWithEndpointID:endpointId1
                                                                                   clusterID:clusterId1
                                                                                 attributeID:attributeId2];
    XCTAssertNotNil(attribute3RequestPath);
    __auto_type * attribute3ResponsePath = responsePathFromRequestPath(attribute3RequestPath);
    XCTAssertNotNil(attribute3ResponsePath);

    XCTAssertTrue([cluster1 addAttribute:attribute1]);
    XCTAssertTrue([cluster1 addAttribute:attribute3]);

    XCTAssertTrue([cluster2 addAttribute:attribute2]);

    XCTAssertTrue([endpoint1 addServerCluster:cluster1]);
    XCTAssertTrue([endpoint1 addServerCluster:cluster2]);

    [endpoint1 addAccessGrant:[MTRAccessGrant accessGrantForAllNodesWithPrivilege:MTRAccessControlEntryPrivilegeView]];

    XCTAssertTrue([controllerServer addServerEndpoint:endpoint1]);

    __auto_type * endpoint2 = [[MTRServerEndpoint alloc] initWithEndpointID:endpointId2 deviceTypes:@[ deviceType1 ]];
    XCTAssertNotNil(endpoint2);
    // Should be able to add this endpoint as well.
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint2]);

    __auto_type * endpoint3 = [[MTRServerEndpoint alloc] initWithEndpointID:endpointId2 deviceTypes:@[ deviceType1 ]];
    XCTAssertNotNil(endpoint3);
    // Should not be able to add this endpoint, since it's got a duplicate
    // endpoint id.
    XCTAssertFalse([controllerServer addServerEndpoint:endpoint3]);

    __auto_type * operationalKeysClient = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeysClient);

    __auto_type * storageDelegateClient = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    XCTAssertNotNil(storageDelegateClient);

    NSNumber * nodeIDClient = @(789);

    MTRDeviceController * controllerClient = [self startControllerWithRootKeys:rootKeys
                                                               operationalKeys:operationalKeysClient
                                                                      fabricID:fabricID
                                                                        nodeID:nodeIDClient
                                                                       storage:storageDelegateClient
                                                                         error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controllerClient);
    XCTAssertTrue([controllerClient isRunning]);
    XCTAssertEqualObjects(controllerClient.controllerNodeID, nodeIDClient);

    __auto_type * endpoint4 = [[MTRServerEndpoint alloc] initWithEndpointID:endpointId2 deviceTypes:@[ deviceType1 ]];
    XCTAssertNotNil(endpoint4);
    // Should not be able to add this endpoint, since it's got a duplicate
    // endpoint id, even though we are adding on a different controller.
    XCTAssertFalse([controllerClient addServerEndpoint:endpoint4]);

    __auto_type * endpoint5 = [[MTRServerEndpoint alloc] initWithEndpointID:endpointId3 deviceTypes:@[ deviceType1 ]];
    XCTAssertNotNil(endpoint5);
    // Should be able to add this one, though; it's unrelated to any existing endpoints.
    XCTAssertTrue([controllerClient addServerEndpoint:endpoint5]);

    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:nodeIDServer controller:controllerClient];

    __auto_type * requestPath = attribute1RequestPath;
    __block __auto_type * responsePath = attribute1ResponsePath;

    __auto_type checkSingleValue = ^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error, NSDictionary<NSString *, id> * expectedValue) {
        // The overall interaction should succeed.
        XCTAssertNil(error);
        XCTAssertNotNil(values);

        // And we should get a value for our attribute.
        XCTAssertEqual(values.count, 1);

        NSDictionary<NSString *, id> * value = values[0];
        XCTAssertEqualObjects(value[MTRAttributePathKey], responsePath);

        XCTAssertNil(value[MTRErrorKey]);
        XCTAssertNotNil(value[MTRDataKey]);

        XCTAssertEqualObjects(value[MTRDataKey], expectedValue);
    };

    __auto_type checkSinglePathError = ^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error, MTRInteractionErrorCode expectedError) {
        // The overall interaction should succeed.
        XCTAssertNil(error);
        XCTAssertNotNil(values);

        // And we should get a value for our attribute.
        XCTAssertEqual(values.count, 1);

        NSDictionary<NSString *, id> * value = values[0];
        XCTAssertEqualObjects(value[MTRAttributePathKey], responsePath);

        XCTAssertNil(value[MTRDataKey]);
        XCTAssertNotNil(value[MTRErrorKey]);

        NSError * pathError = value[MTRErrorKey];
        XCTAssertEqualObjects(pathError.domain, MTRInteractionErrorDomain);
        XCTAssertEqual(pathError.code, expectedError);
    };

    // First try a basic read.
    XCTestExpectation * readExpectation1 = [self expectationWithDescription:@"Read 1 of attribute complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSingleValue(values, error, unsignedIntValue1);
                            [readExpectation1 fulfill];
                        }];
    [self waitForExpectations:@[ readExpectation1 ] timeout:kTimeoutInSeconds];

    // Now try a basic subscribe.
    __block void (^reportHandler)(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error);

    XCTestExpectation * initialValueExpectation = [self expectationWithDescription:@"Got initial value"];
    reportHandler = ^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        checkSingleValue(values, error, unsignedIntValue1);
        [initialValueExpectation fulfill];
    };

    XCTestExpectation * subscriptionEstablishedExpectation = [self expectationWithDescription:@"Basic subscription established"];
    __auto_type * subscribeParams = [[MTRSubscribeParams alloc] initWithMinInterval:@(0) maxInterval:@(10)];
    [baseDevice subscribeToAttributesWithEndpointID:requestPath.endpoint clusterID:requestPath.cluster attributeID:requestPath.attribute
        params:subscribeParams
        queue:queue
        reportHandler:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
            reportHandler(values, error);
        }
        subscriptionEstablished:^() {
            [subscriptionEstablishedExpectation fulfill];
        }];
    [self waitForExpectations:@[ subscriptionEstablishedExpectation, initialValueExpectation ] timeout:kTimeoutInSeconds];

    // Now change the value and expect to see it on our subscription.
    XCTestExpectation * valueUpdateExpectation = [self expectationWithDescription:@"We see the new value"];
    reportHandler = ^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
        checkSingleValue(values, error, unsignedIntValue2);
        [valueUpdateExpectation fulfill];
    };

    [attribute1 setValue:unsignedIntValue2];

    [self waitForExpectations:@[ valueUpdateExpectation ] timeout:kTimeoutInSeconds];

    // Now try a read of an attribute we do not have permissions for.
    requestPath = attribute2RequestPath;
    responsePath = attribute2ResponsePath;
    XCTestExpectation * readNoPermissionsExpectation1 = [self expectationWithDescription:@"Read 1 of attribute with no permissions complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSinglePathError(values, error, MTRInteractionErrorCodeUnsupportedAccess);
                            [readNoPermissionsExpectation1 fulfill];
                        }];
    [self waitForExpectations:@[ readNoPermissionsExpectation1 ] timeout:kTimeoutInSeconds];

    // Change the permissions to give Manage access on the cluster to some
    // random node ID and try again.  Should still have no permissions.
    __auto_type * unrelatedGrant = [MTRAccessGrant accessGrantForNodeID:@(0xabc) privilege:MTRAccessControlEntryPrivilegeManage];
    XCTAssertNotNil(unrelatedGrant);
    [cluster2 addAccessGrant:unrelatedGrant];

    XCTestExpectation * readNoPermissionsExpectation2 = [self expectationWithDescription:@"Read 2 of attribute with no permissions complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSinglePathError(values, error, MTRInteractionErrorCodeUnsupportedAccess);
                            [readNoPermissionsExpectation2 fulfill];
                        }];
    [self waitForExpectations:@[ readNoPermissionsExpectation2 ] timeout:kTimeoutInSeconds];

    // Change the permissions to give Manage access on the cluster to our client
    // node ID and try again.  Should be able to read the attribute now.
    __auto_type * clientManageGrant = [MTRAccessGrant accessGrantForNodeID:nodeIDClient privilege:MTRAccessControlEntryPrivilegeManage];
    XCTAssertNotNil(clientManageGrant);
    [cluster2 addAccessGrant:clientManageGrant];

    XCTestExpectation * readExpectation2 = [self expectationWithDescription:@"Read 2 of attribute complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSingleValue(values, error, listOfStructsValue1);
                            [readExpectation2 fulfill];
                        }];
    [self waitForExpectations:@[ readExpectation2 ] timeout:kTimeoutInSeconds];

    // Adding Manage permissions to one cluster should not affect another one.
    requestPath = attribute3RequestPath;
    responsePath = attribute3ResponsePath;

    XCTestExpectation * readNoPermissionsExpectation3 = [self expectationWithDescription:@"Read 3 of attribute with no permissions complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSinglePathError(values, error, MTRInteractionErrorCodeUnsupportedAccess);
                            [readNoPermissionsExpectation3 fulfill];
                        }];
    [self waitForExpectations:@[ readNoPermissionsExpectation3 ] timeout:kTimeoutInSeconds];

    // But adding Manage permissions on the endpoint should grant Operate on
    // the cluster.
    [endpoint1 addAccessGrant:clientManageGrant];

    XCTestExpectation * readExpectation3 = [self expectationWithDescription:@"Read 3 of attribute complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSingleValue(values, error, unsignedIntValue1);
                            [readExpectation3 fulfill];
                        }];
    [self waitForExpectations:@[ readExpectation3 ] timeout:kTimeoutInSeconds];

    // And removing that grant should remove the permissions again.
    [endpoint1 removeAccessGrant:clientManageGrant];

    XCTestExpectation * readNoPermissionsExpectation4 = [self expectationWithDescription:@"Read 4 of attribute with no permissions complete"];
    [baseDevice readAttributePaths:@[ requestPath ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            checkSinglePathError(values, error, MTRInteractionErrorCodeUnsupportedAccess);
                            [readNoPermissionsExpectation4 fulfill];
                        }];
    [self waitForExpectations:@[ readNoPermissionsExpectation4 ] timeout:kTimeoutInSeconds];

    // Now do a wildcard read on the endpoint and check that this does the right
    // thing (gets the right things from descriptor, gets both clusters, etc).
    __auto_type globalAttributePath = ^(NSNumber * clusterID, MTRAttributeIDType attributeID) {
        return [MTRAttributePath attributePathWithEndpointID:endpointId1 clusterID:clusterID attributeID:@(attributeID)];
    };
    __auto_type descriptorAttributePath = ^(MTRAttributeIDType attributeID) {
        return [MTRAttributePath attributePathWithEndpointID:endpointId1 clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(attributeID)];
    };
    __auto_type unsignedIntValue = ^(NSUInteger value) {
        return @{
            MTRTypeKey : MTRUnsignedIntegerValueType,
            MTRValueKey : @(value),
        };
    };
    __auto_type arrayOfUnsignedIntegersValue = ^(NSArray<NSNumber *> * values) {
        __auto_type * mutableArray = [[NSMutableArray alloc] init];
        for (NSNumber * value in values) {
            [mutableArray addObject:@{
                MTRDataKey : @ {
                    MTRTypeKey : MTRUnsignedIntegerValueType,
                    MTRValueKey : value,
                },
            }];
        }
        return @{
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : [mutableArray copy],
        };
    };
    __auto_type endpoint1DeviceTypeValue = @{
        MTRTypeKey : MTRArrayValueType,
        MTRValueKey : @[
            @{
                MTRDataKey : @ {
                    MTRTypeKey : MTRStructureValueType,
                    MTRValueKey : @[
                        @{
                            MTRContextTagKey : @(0),
                            MTRDataKey : @ {
                                MTRTypeKey : MTRUnsignedIntegerValueType,
                                MTRValueKey : deviceType1.deviceTypeID,
                            },
                        },
                        @{
                            MTRContextTagKey : @(1),
                            MTRDataKey : @ {
                                MTRTypeKey : MTRUnsignedIntegerValueType,
                                MTRValueKey : deviceType1.deviceTypeRevision,
                            },
                        },
                    ],
                }
            },
        ],
    };

    XCTestExpectation * wildcardReadExpectation = [self expectationWithDescription:@"Wildcard read of our endpoint"];
    [baseDevice readAttributePaths:@[ [MTRAttributeRequestPath requestPathWithEndpointID:endpointId1 clusterID:nil attributeID:nil] ]
                        eventPaths:nil
                            params:nil
                             queue:queue
                        completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                            XCTAssertNil(error);
                            XCTAssertNotNil(values);

                            for (NSDictionary<NSString *, id> * value in values) {
                                XCTAssertNotNil(value[MTRAttributePathKey]);
                                XCTAssertNil(value[MTRErrorKey]);
                                XCTAssertNotNil(value[MTRDataKey]);
                            }

                            NSSet<NSDictionary<NSString *, id> *> * receivedValues = [NSSet setWithArray:values];
                            NSSet<NSDictionary<NSString *, id> *> * expectedValues = [NSSet setWithArray:@[
                                // cluster1
                                @ {
                                    MTRAttributePathKey : attribute1ResponsePath,
                                    MTRDataKey : unsignedIntValue2,
                                },
                                // attribute3 requires Operate privileges to read, which we do not have
                                // for this cluster, so it will not be present here.
                                @ {
                                    MTRAttributePathKey : globalAttributePath(clusterId1, MTRAttributeIDTypeGlobalAttributeFeatureMapID),
                                    MTRDataKey : unsignedIntValue(0),
                                },
                                @ {
                                    MTRAttributePathKey : globalAttributePath(clusterId1, MTRAttributeIDTypeGlobalAttributeClusterRevisionID),
                                    MTRDataKey : unsignedIntValue(clusterRevision1.unsignedIntegerValue),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(clusterId1, MTRAttributeIDTypeGlobalAttributeGeneratedCommandListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(clusterId1, MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(clusterId1, MTRAttributeIDTypeGlobalAttributeAttributeListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[
                                        attributeId1, attributeId2, @(0xFFFC), @(0xFFFD), @(0xFFF8), @(0xFFF9), @(0xFFFB)
                                    ]),
                                },

                                // cluster2
                                @ {
                                    MTRAttributePathKey : attribute2ResponsePath,
                                    MTRDataKey : listOfStructsValue1,
                                },
                                @ {
                                    MTRAttributePathKey : globalAttributePath(clusterId2, MTRAttributeIDTypeGlobalAttributeFeatureMapID),
                                    MTRDataKey : unsignedIntValue(0),
                                },
                                @ {
                                    MTRAttributePathKey : globalAttributePath(clusterId2, MTRAttributeIDTypeGlobalAttributeClusterRevisionID),
                                    MTRDataKey : unsignedIntValue(clusterRevision2.unsignedIntegerValue),
                                },
                                @{MTRAttributePathKey : globalAttributePath(clusterId2, MTRAttributeIDTypeGlobalAttributeGeneratedCommandListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(clusterId2, MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(clusterId2, MTRAttributeIDTypeGlobalAttributeAttributeListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[
                                        attributeId2, @(0xFFFC), @(0xFFFD), @(0xFFF8), @(0xFFF9), @(0xFFFB)
                                    ]),
                                },

                                // descriptor
                                @ {
                                    MTRAttributePathKey : descriptorAttributePath(MTRAttributeIDTypeClusterDescriptorAttributeDeviceTypeListID),
                                    MTRDataKey : endpoint1DeviceTypeValue,
                                },
                                @{
                                    MTRAttributePathKey : descriptorAttributePath(MTRAttributeIDTypeClusterDescriptorAttributeServerListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[ @(MTRClusterIDTypeDescriptorID), clusterId1, clusterId2 ]),
                                },
                                @{
                                    MTRAttributePathKey : descriptorAttributePath(MTRAttributeIDTypeClusterDescriptorAttributeClientListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : descriptorAttributePath(MTRAttributeIDTypeClusterDescriptorAttributePartsListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                // No TagList attribute on this descriptor.
                                @ {
                                    MTRAttributePathKey : descriptorAttributePath(MTRAttributeIDTypeGlobalAttributeFeatureMapID),
                                    MTRDataKey : unsignedIntValue(0),
                                },
                                @ {
                                    MTRAttributePathKey : descriptorAttributePath(MTRAttributeIDTypeGlobalAttributeClusterRevisionID),
                                    // Would be nice if we could get the Descriptor cluster revision
                                    // from somewhere intead of hardcoding it...
                                    MTRDataKey : unsignedIntValue(3),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(@(MTRClusterIDTypeDescriptorID), MTRAttributeIDTypeGlobalAttributeGeneratedCommandListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(@(MTRClusterIDTypeDescriptorID), MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[]),
                                },
                                @{
                                    MTRAttributePathKey : globalAttributePath(@(MTRClusterIDTypeDescriptorID), MTRAttributeIDTypeGlobalAttributeAttributeListID),
                                    MTRDataKey : arrayOfUnsignedIntegersValue(@[
                                        @(0), @(1), @(2), @(3), @(0xFFFC), @(0xFFFD), @(0xFFF8), @(0xFFF9), @(0xFFFB)
                                    ]),
                                },

                            ]];

                            XCTAssertEqualObjects(receivedValues, expectedValues);

                            [wildcardReadExpectation fulfill];
                        }];
    [self waitForExpectations:@[ wildcardReadExpectation ] timeout:kTimeoutInSeconds];

    // Do some MTRDevice testing against this convenient server we have that has
    // vendor-specific attributes.
    __auto_type * device = [MTRDevice deviceWithNodeID:nodeIDServer controller:controllerClient];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    delegate.forceAttributeReportsIfMatchingCache = YES;

    XCTestExpectation * gotReportsExpectation = [self expectationWithDescription:@"MTRDevice subscription established"];
    delegate.onReportEnd = ^() {
        [gotReportsExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ gotReportsExpectation ] timeout:kTimeoutInSeconds];

    delegate.onReportEnd = nil;

    // Now that we have a wildcard subscription to our server, try to add another
    // endpoint to test what happens when an endpoint is added while a
    // ReadHandler that cares about it is live.  We should not end up with any
    // crashes or anything like that.
    __auto_type * endpoint6 = [[MTRServerEndpoint alloc] initWithEndpointID:endpointId4 deviceTypes:@[ deviceType1 ]];
    XCTAssertNotNil(endpoint6);
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint6]);

    // Test read-through behavior of non-standard (as in, not present in Matter XML) attributes.
    XCTestExpectation * nonStandardReadThroughExpectation = [self expectationWithDescription:@"Read-throughs of non-standard attributes complete"];

    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReports) {
        XCTAssertNotNil(attributeReports);

        for (NSDictionary<NSString *, id> * report in attributeReports) {
            XCTAssertNil(report[MTRErrorKey]);

            XCTAssertNotNil(report[MTRDataKey]);
            XCTAssertNotNil(report[MTRAttributePathKey]);

            // We only expect to get a report for the read that opted in to be
            // treated as "C"
            XCTAssertEqualObjects(report[MTRAttributePathKey], attribute2ResponsePath);

            // Strip out the DataVersion before comparing values, since our
            // local value does not have that.
            __auto_type * reportValue = [NSMutableDictionary dictionaryWithDictionary:report[MTRDataKey]];
            reportValue[MTRDataVersionKey] = nil;
            XCTAssertEqualObjects(reportValue, listOfStructsValue1);

            [nonStandardReadThroughExpectation fulfill];
        }
    };

    __auto_type * attrValue = [device readAttributeWithEndpointID:attribute1ResponsePath.endpoint
                                                        clusterID:attribute1ResponsePath.cluster
                                                      attributeID:attribute1ResponsePath.attribute
                                                           params:nil];
    XCTAssertNotNil(attrValue);
    XCTAssertEqualObjects(attrValue, unsignedIntValue2);

    __auto_type * params = [[MTRReadParams alloc] init];
    params.assumeUnknownAttributesReportable = NO;
    attrValue = [device readAttributeWithEndpointID:attribute2ResponsePath.endpoint
                                          clusterID:attribute2ResponsePath.cluster
                                        attributeID:attribute2ResponsePath.attribute
                                             params:params];
    XCTAssertNotNil(attrValue);
    XCTAssertEqualObjects(attrValue, listOfStructsValue1);

    [self waitForExpectations:@[ nonStandardReadThroughExpectation ] timeout:kTimeoutInSeconds];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (MTRDeviceController *)startServerTestControllerWithRootKeys:(MTRTestKeys *)rootKeys fabricID:(NSNumber *)fabricID nodeID:(NSNumber *)nodeID
{
    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storage = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    XCTAssertNotNil(storage);

    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storage
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);
    return controller;
}

- (NSArray<NSDictionary<NSString *, id> *> *)readServerTestPaths:(NSArray<MTRAttributeRequestPath *> *)paths
                                                      fromNodeID:(NSNumber *)nodeID
                                                      controller:(MTRDeviceController *)controller
{
    __auto_type * device = [MTRBaseDevice deviceWithNodeID:nodeID controller:controller];
    XCTestExpectation * readExpectation = [self expectationWithDescription:@"Read complete"];
    __block NSArray<NSDictionary<NSString *, id> *> * result;
    [device readAttributePaths:paths
                    eventPaths:nil
                        params:nil
                         queue:dispatch_get_main_queue()
                    completion:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable values, NSError * _Nullable error) {
                        XCTAssertNil(error);
                        XCTAssertNotNil(values);
                        result = values;
                        [readExpectation fulfill];
                    }];
    [self waitForExpectations:@[ readExpectation ] timeout:kTimeoutInSeconds];
    return result;
}

- (void)checkServerTestReadOf:(MTRAttributeRequestPath *)path
                   fromNodeID:(NSNumber *)nodeID
                   controller:(MTRDeviceController *)controller
                   givesValue:(NSDictionary<NSString *, id> *)expectedValue
{
    __auto_type * values = [self readServerTestPaths:@[ path ] fromNodeID:nodeID controller:controller];
    XCTAssertEqual(values.count, 1);
    XCTAssertNil(values[0][MTRErrorKey]);
    XCTAssertEqualObjects(values[0][MTRDataKey], expectedValue);
}

- (void)checkServerTestReadOf:(MTRAttributeRequestPath *)path
                   fromNodeID:(NSNumber *)nodeID
                   controller:(MTRDeviceController *)controller
                   givesError:(MTRInteractionErrorCode)expectedError
{
    __auto_type * values = [self readServerTestPaths:@[ path ] fromNodeID:nodeID controller:controller];
    XCTAssertEqual(values.count, 1);
    XCTAssertNil(values[0][MTRDataKey]);
    NSError * pathError = values[0][MTRErrorKey];
    XCTAssertEqualObjects(pathError.domain, MTRInteractionErrorDomain);
    XCTAssertEqual(pathError.code, expectedError);
}

// Whatever queuedChange dispatches to the Matter queue runs after endpoint is
// removed and added back; detachedChange runs while endpoint is removed.
- (void)reAddServerEndpoint:(MTRServerEndpoint *)endpoint
               toController:(MTRDeviceController *)controller
           withQueuedChange:(dispatch_block_t)queuedChange
             detachedChange:(dispatch_block_t)detachedChange
{
    dispatch_semaphore_t releaseRemoval = dispatch_semaphore_create(0);
    dispatch_semaphore_t releaseQueuedChange = dispatch_semaphore_create(0);

    XCTestExpectation * removalReleased = [self expectationWithDescription:@"Removal released before its hold expired"];
    [controller asyncDispatchToMatterQueue:^{
        if (dispatch_semaphore_wait(releaseRemoval, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (kTimeoutInSeconds * NSEC_PER_SEC))) == 0) {
            [removalReleased fulfill];
        }
    }
                              errorHandler:nil];

    XCTestExpectation * removed = [self expectationWithDescription:@"Endpoint removed"];
    [controller removeServerEndpoint:endpoint
                               queue:dispatch_get_main_queue()
                          completion:^{
                              [removed fulfill];
                          }];

    XCTestExpectation * removalRan = [self expectationWithDescription:@"Removal ran on the Matter queue"];
    XCTestExpectation * queuedChangeReleased = [self expectationWithDescription:@"Queued change released before its hold expired"];
    [controller asyncDispatchToMatterQueue:^{
        [removalRan fulfill];
        if (dispatch_semaphore_wait(releaseQueuedChange, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (kTimeoutInSeconds * NSEC_PER_SEC))) == 0) {
            [queuedChangeReleased fulfill];
        }
    }
                              errorHandler:nil];

    queuedChange();
    dispatch_semaphore_signal(releaseRemoval);
    [self waitForExpectations:@[ removalReleased, removalRan, removed ] timeout:kTimeoutInSeconds];

    detachedChange();
    XCTAssertTrue([controller addServerEndpoint:endpoint]);
    dispatch_semaphore_signal(releaseQueuedChange);
    [self waitForExpectations:@[ queuedChangeReleased ] timeout:kTimeoutInSeconds];
}

static NSDictionary<NSString *, id> * ServerTestUnsignedValue(NSUInteger value)
{
    return @{
        MTRTypeKey : MTRUnsignedIntegerValueType,
        MTRValueKey : @(value),
    };
}

static NSDictionary<NSString *, id> * ServerTestUnsignedListValue(NSArray<NSNumber *> * values)
{
    __auto_type * items = [[NSMutableArray alloc] init];
    for (NSNumber * value in values) {
        [items addObject:@ { MTRDataKey : ServerTestUnsignedValue(value.unsignedIntegerValue) }];
    }
    return @ {
        MTRTypeKey : MTRArrayValueType,
        MTRValueKey : [items copy],
    };
}

// A TagList value: a list of SemanticTagStruct {0: MfgCode (null), 1: NamespaceID, 2: Tag}.
static NSDictionary<NSString *, id> * ServerTestTagListValue(NSArray<NSNumber *> * tags)
{
    __auto_type * items = [[NSMutableArray alloc] init];
    for (NSNumber * tag in tags) {
        [items addObject:@{
            MTRDataKey : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{MTRContextTagKey : @(0),
                        MTRDataKey : @ { MTRTypeKey : MTRNullValueType }},
                    @{MTRContextTagKey : @(1),
                        MTRDataKey : ServerTestUnsignedValue(7)},
                    @{MTRContextTagKey : @(2),
                        MTRDataKey : ServerTestUnsignedValue(tag.unsignedIntegerValue)},
                ],
            },
        }];
    }
    return @ {
        MTRTypeKey : MTRArrayValueType,
        MTRValueKey : [items copy],
    };
}

// Returns an endpoint with one vendor cluster holding one unsigned attribute
// with the given read privilege.  The endpoint grants View to all nodes.
static MTRServerEndpoint * ServerTestEndpoint(NSNumber * endpointID, NSNumber * attributeID, NSUInteger value,
    MTRAccessControlEntryPrivilege privilege, MTRServerAttribute * __autoreleasing * attributeOut)
{
    __auto_type * deviceType = [[MTRDeviceTypeRevision alloc] initWithDeviceTypeID:@(0xFFF10001) revision:@(1)];
    __auto_type * endpoint = [[MTRServerEndpoint alloc] initWithEndpointID:endpointID deviceTypes:@[ deviceType ]];
    __auto_type * cluster = [[MTRServerCluster alloc] initWithClusterID:@(0xFFF1FC02) revision:@(1)];
    __auto_type * attribute = [[MTRServerAttribute alloc] initReadonlyAttributeWithID:attributeID
                                                                         initialValue:ServerTestUnsignedValue(value)
                                                                    requiredPrivilege:privilege];
    if (![cluster addAttribute:attribute] || ![endpoint addServerCluster:cluster]) {
        return nil;
    }
    [endpoint addAccessGrant:[MTRAccessGrant accessGrantForAllNodesWithPrivilege:MTRAccessControlEntryPrivilegeView]];
    if (attributeOut) {
        *attributeOut = attribute;
    }
    return endpoint;
}

- (void)testControllerServerConsumerDescriptor
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:@(789)];

    __auto_type * endpointID1 = @(50);
    __auto_type * endpointID2 = @(51);
    __auto_type * vendorClusterID = @(0xFFF1FC02);
    __auto_type * vendorAttributeID = @(0xFFF10000);
    __auto_type * tagListValue1 = ServerTestTagListValue(@[ @(2) ]);
    __auto_type * tagListValue2 = ServerTestTagListValue(@[ @(3), @(4) ]);

    __auto_type * endpoint1 = ServerTestEndpoint(endpointID1, @(0), 5, MTRAccessControlEntryPrivilegeView, nil);
    XCTAssertNotNil(endpoint1);
    __auto_type * descriptor1 = [MTRServerCluster newDescriptorCluster];
    __auto_type * tagList1 = [[MTRServerAttribute alloc] initReadonlyAttributeWithID:@(MTRAttributeIDTypeClusterDescriptorAttributeTagListID)
                                                                        initialValue:tagListValue1
                                                                   requiredPrivilege:MTRAccessControlEntryPrivilegeView];
    XCTAssertNotNil(tagList1);
    XCTAssertTrue([descriptor1 addAttribute:tagList1]);
    __auto_type * vendorAttribute = [[MTRServerAttribute alloc] initReadonlyAttributeWithID:vendorAttributeID
                                                                               initialValue:ServerTestUnsignedValue(9)
                                                                          requiredPrivilege:MTRAccessControlEntryPrivilegeView];
    XCTAssertTrue([descriptor1 addAttribute:vendorAttribute]);
    XCTAssertTrue([endpoint1 addServerCluster:descriptor1]);
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint1]);

    __auto_type * endpoint2 = ServerTestEndpoint(endpointID2, @(0), 5, MTRAccessControlEntryPrivilegeView, nil);
    XCTAssertNotNil(endpoint2);
    __auto_type * descriptor2 = [MTRServerCluster newDescriptorCluster];
    XCTAssertTrue([descriptor2 addAttribute:[[MTRServerAttribute alloc] initReadonlyAttributeWithID:@(MTRAttributeIDTypeClusterDescriptorAttributeTagListID)
                                                                                       initialValue:tagListValue1
                                                                                  requiredPrivilege:MTRAccessControlEntryPrivilegeView]]);
    XCTAssertTrue([descriptor2 addAttribute:[MTRServerAttribute newFeatureMapAttributeWithInitialValue:@(0)]]);
    XCTAssertTrue([endpoint2 addServerCluster:descriptor2]);
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint2]);

    __auto_type descriptorPath = ^(NSNumber * endpointID, NSUInteger attributeID) {
        return [MTRAttributePath attributePathWithEndpointID:endpointID clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(attributeID)];
    };

    __auto_type * deviceTypeListValue = @{
        MTRTypeKey : MTRArrayValueType,
        MTRValueKey : @[ @{
            MTRDataKey : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[
                    @{ MTRContextTagKey : @(0), MTRDataKey : ServerTestUnsignedValue(0xFFF10001) },
                    @{ MTRContextTagKey : @(1), MTRDataKey : ServerTestUnsignedValue(1) },
                ],
            },
        } ],
    };

    // Every Descriptor attribute is served, the consumer's attributes sit
    // between the Descriptor-defined ones and the global ones, and the TagList
    // feature bit is set because a TagList was added.
    __auto_type * values = [self readServerTestPaths:@[ [MTRAttributeRequestPath requestPathWithEndpointID:endpointID1 clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:nil] ]
                                          fromNodeID:nodeIDServer
                                          controller:controllerClient];
    NSArray<NSDictionary<NSString *, id> *> * expectedValues = @[
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeClusterDescriptorAttributeDeviceTypeListID), MTRDataKey : deviceTypeListValue },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeClusterDescriptorAttributeServerListID), MTRDataKey : ServerTestUnsignedListValue(@[ @(MTRClusterIDTypeDescriptorID), vendorClusterID ]) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeClusterDescriptorAttributeClientListID), MTRDataKey : ServerTestUnsignedListValue(@[]) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeClusterDescriptorAttributePartsListID), MTRDataKey : ServerTestUnsignedListValue(@[]) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeClusterDescriptorAttributeTagListID), MTRDataKey : tagListValue1 },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, vendorAttributeID.unsignedIntegerValue), MTRDataKey : ServerTestUnsignedValue(9) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeGlobalAttributeFeatureMapID), MTRDataKey : ServerTestUnsignedValue(1) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeGlobalAttributeClusterRevisionID), MTRDataKey : ServerTestUnsignedValue(3) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeGlobalAttributeGeneratedCommandListID), MTRDataKey : ServerTestUnsignedListValue(@[]) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID), MTRDataKey : ServerTestUnsignedListValue(@[]) },
        @{ MTRAttributePathKey : descriptorPath(endpointID1, MTRAttributeIDTypeGlobalAttributeAttributeListID), MTRDataKey : ServerTestUnsignedListValue(@[
              @(0), @(1), @(2), @(3), @(4), vendorAttributeID, @(0xFFFC), @(0xFFFD), @(0xFFF8), @(0xFFF9), @(0xFFFB)
          ]) },
    ];
    XCTAssertEqualObjects(values, expectedValues);

    // An explicit consumer FeatureMap wins over the computed TagList bit.
    [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:endpointID2 clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeGlobalAttributeFeatureMapID)]
                     fromNodeID:nodeIDServer
                     controller:controllerClient
                     givesValue:ServerTestUnsignedValue(0)];

    // setValue: on the TagList reaches a subscriber.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:nodeIDServer controller:controllerClient];
    __block NSDictionary<NSString *, id> * expectedTagList = tagListValue1;
    __block XCTestExpectation * reportExpectation = [self expectationWithDescription:@"Initial TagList report"];
    XCTestExpectation * establishedExpectation = [self expectationWithDescription:@"TagList subscription established"];
    [baseDevice subscribeToAttributesWithEndpointID:endpointID1
        clusterID:@(MTRClusterIDTypeDescriptorID)
        attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributeTagListID)
        params:[[MTRSubscribeParams alloc] initWithMinInterval:@(0) maxInterval:@(10)]
        queue:dispatch_get_main_queue()
        reportHandler:^(NSArray<NSDictionary<NSString *, id> *> * _Nullable reports, NSError * _Nullable error) {
            XCTAssertNil(error);
            XCTAssertEqual(reports.count, 1);
            XCTAssertEqualObjects(reports[0][MTRDataKey], expectedTagList);
            [reportExpectation fulfill];
        }
        subscriptionEstablished:^{
            [establishedExpectation fulfill];
        }];
    [self waitForExpectations:@[ establishedExpectation, reportExpectation ] timeout:kTimeoutInSeconds];

    expectedTagList = tagListValue2;
    reportExpectation = [self expectationWithDescription:@"Updated TagList report"];
    XCTAssertTrue([tagList1 setValue:tagListValue2]);
    [self waitForExpectations:@[ reportExpectation ] timeout:kTimeoutInSeconds];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerPerEndpointReadPrivilege
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:@(789)];

    __auto_type * attributeID = @(0xFFF10003);
    __auto_type * manageEndpoint = ServerTestEndpoint(@(60), attributeID, 1, MTRAccessControlEntryPrivilegeManage, nil);
    __auto_type * viewEndpoint = ServerTestEndpoint(@(61), attributeID, 1, MTRAccessControlEntryPrivilegeView, nil);
    XCTAssertTrue([controllerServer addServerEndpoint:manageEndpoint]);
    XCTAssertTrue([controllerServer addServerEndpoint:viewEndpoint]);

    // Both endpoints have the same cluster and attribute IDs; each must use its
    // own read privilege.
    [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:@(61) clusterID:@(0xFFF1FC02) attributeID:attributeID]
                     fromNodeID:nodeIDServer
                     controller:controllerClient
                     givesValue:ServerTestUnsignedValue(1)];
    [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:@(60) clusterID:@(0xFFF1FC02) attributeID:attributeID]
                     fromNodeID:nodeIDServer
                     controller:controllerClient
                     givesError:MTRInteractionErrorCodeUnsupportedAccess];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerSetValueDuringRemoval
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:@(789)];

    __auto_type * endpointID = @(80);
    __auto_type * setterQueue = dispatch_queue_create("test.setter.queue", DISPATCH_QUEUE_SERIAL);
    for (int iteration = 0; iteration < 20; ++iteration) {
        MTRServerAttribute * attribute;
        __auto_type * endpoint = ServerTestEndpoint(endpointID, @(0), 0, MTRAccessControlEntryPrivilegeView, &attribute);
        XCTAssertTrue([controllerServer addServerEndpoint:endpoint]);

        XCTestExpectation * settersDone = [self expectationWithDescription:@"Setters done"];
        dispatch_async(setterQueue, ^{
            for (NSUInteger value = 1; value <= 50; ++value) {
                [attribute setValue:ServerTestUnsignedValue(value)];
            }
            [settersDone fulfill];
        });

        XCTestExpectation * removed = [self expectationWithDescription:@"Endpoint removed"];
        [controllerServer removeServerEndpoint:endpoint
                                         queue:dispatch_get_main_queue()
                                    completion:^{
                                        [removed fulfill];
                                    }];
        [self waitForExpectations:@[ settersDone, removed ] timeout:kTimeoutInSeconds];
    }

    // The access check runs before the existence check, and a removed endpoint
    // has no grants left.
    [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:endpointID clusterID:@(0xFFF1FC02) attributeID:@(0)]
                     fromNodeID:nodeIDServer
                     controller:controllerClient
                     givesError:MTRInteractionErrorCodeUnsupportedAccess];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerSetValueRightAfterAdd
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:@(789)];

    MTRServerAttribute * attribute;
    __auto_type * endpoint = ServerTestEndpoint(@(81), @(0), 5, MTRAccessControlEntryPrivilegeView, &attribute);
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint]);
    XCTAssertTrue([attribute setValue:ServerTestUnsignedValue(6)]);

    [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:@(81) clusterID:@(0xFFF1FC02) attributeID:@(0)]
                     fromNodeID:nodeIDServer
                     controller:controllerClient
                     givesValue:ServerTestUnsignedValue(6)];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerLateEndpointGrantUpdateAfterReAdd
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    NSNumber * nodeIDClient = @(789);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDClient];

    __auto_type * clientManageGrant = [MTRAccessGrant accessGrantForNodeID:nodeIDClient privilege:MTRAccessControlEntryPrivilegeManage];
    __auto_type * endpoint = ServerTestEndpoint(@(82), @(0), 5, MTRAccessControlEntryPrivilegeManage, nil);
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint]);
    [self reAddServerEndpoint:endpoint
        toController:controllerServer
        withQueuedChange:^{
            [endpoint addAccessGrant:clientManageGrant];
        }
        detachedChange:^{
            [endpoint removeAccessGrant:clientManageGrant];
        }];

    __auto_type * attributePath = [MTRAttributeRequestPath requestPathWithEndpointID:@(82) clusterID:@(0xFFF1FC02) attributeID:@(0)];
    [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer controller:controllerClient givesError:MTRInteractionErrorCodeUnsupportedAccess];

    // A removed endpoint also fails the access check, so show that the
    // endpoint is back and grants still take effect.
    [endpoint addAccessGrant:clientManageGrant];
    [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer controller:controllerClient givesValue:ServerTestUnsignedValue(5)];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerLateClusterGrantUpdateAfterReAdd
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    NSNumber * nodeIDClient = @(789);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDClient];

    __auto_type * clientManageGrant = [MTRAccessGrant accessGrantForNodeID:nodeIDClient privilege:MTRAccessControlEntryPrivilegeManage];
    __auto_type * endpoint = ServerTestEndpoint(@(83), @(0), 5, MTRAccessControlEntryPrivilegeManage, nil);
    MTRServerCluster * cluster = endpoint.serverClusters[0];
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint]);
    [self reAddServerEndpoint:endpoint
        toController:controllerServer
        withQueuedChange:^{
            [cluster addAccessGrant:clientManageGrant];
        }
        detachedChange:^{
            [cluster removeAccessGrant:clientManageGrant];
        }];

    __auto_type * attributePath = [MTRAttributeRequestPath requestPathWithEndpointID:@(83) clusterID:@(0xFFF1FC02) attributeID:@(0)];
    [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer controller:controllerClient givesError:MTRInteractionErrorCodeUnsupportedAccess];

    // A removed endpoint also fails the access check, so show that the
    // endpoint is back and grants still take effect.
    [cluster addAccessGrant:clientManageGrant];
    [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer controller:controllerClient givesValue:ServerTestUnsignedValue(5)];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerLateValueUpdateAfterReAdd
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
    __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:@(789)];

    MTRServerAttribute * attribute;
    __auto_type * endpoint = ServerTestEndpoint(@(84), @(0), 5, MTRAccessControlEntryPrivilegeView, &attribute);
    XCTAssertTrue([controllerServer addServerEndpoint:endpoint]);
    [self reAddServerEndpoint:endpoint
        toController:controllerServer
        withQueuedChange:^{
            XCTAssertTrue([attribute setValue:ServerTestUnsignedValue(6)]);
        }
        detachedChange:^{
            XCTAssertTrue([attribute setValue:ServerTestUnsignedValue(7)]);
        }];

    [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:@(84) clusterID:@(0xFFF1FC02) attributeID:@(0)]
                     fromNodeID:nodeIDServer
                     controller:controllerClient
                     givesValue:ServerTestUnsignedValue(7)];

    [controllerClient shutdown];
    [controllerServer shutdown];
}

- (void)testControllerServerAfterRestart
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * fabricID = @(456);
    NSNumber * nodeIDServer = @(123);
    __auto_type * attributePath = [MTRAttributeRequestPath requestPathWithEndpointID:@(90) clusterID:@(0xFFF1FC02) attributeID:@(0)];

    for (int round = 0; round < 2; ++round) {
        // The second round runs after every controller has shut down, so the
        // stack and endpoint 0 were torn down and brought back up.
        __auto_type * controllerServer = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:nodeIDServer];
        __auto_type * controllerClient = [self startServerTestControllerWithRootKeys:rootKeys fabricID:fabricID nodeID:@(789)];

        __auto_type * endpoint = ServerTestEndpoint(@(90), @(0), 5 + round, MTRAccessControlEntryPrivilegeView, nil);
        XCTAssertTrue([controllerServer addServerEndpoint:endpoint]);

        [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer controller:controllerClient givesValue:ServerTestUnsignedValue(5 + round)];
        [self checkServerTestReadOf:[MTRAttributeRequestPath requestPathWithEndpointID:@(0)
                                                                             clusterID:@(MTRClusterIDTypeOTASoftwareUpdateProviderID)
                                                                           attributeID:@(MTRAttributeIDTypeGlobalAttributeAcceptedCommandListID)]
                         fromNodeID:nodeIDServer
                         controller:controllerClient
                         givesValue:ServerTestUnsignedListValue(@[ @(0), @(2), @(4) ])];

        [controllerClient shutdown];
        [controllerServer shutdown];
    }
}

- (void)testControllerServerGrantsAreFabricScoped
{
    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);
    NSNumber * nodeIDServer1 = @(123);
    NSNumber * nodeIDServer2 = @(124);
    __auto_type * controllerServer1 = [self startServerTestControllerWithRootKeys:rootKeys fabricID:@(456) nodeID:nodeIDServer1];
    __auto_type * controllerServer2 = [self startServerTestControllerWithRootKeys:rootKeys fabricID:@(457) nodeID:nodeIDServer2];
    __auto_type * controllerClient1 = [self startServerTestControllerWithRootKeys:rootKeys fabricID:@(456) nodeID:@(789)];
    __auto_type * controllerClient2 = [self startServerTestControllerWithRootKeys:rootKeys fabricID:@(457) nodeID:@(790)];

    __auto_type * endpoint = ServerTestEndpoint(@(70), @(0), 5, MTRAccessControlEntryPrivilegeView, nil);
    XCTAssertTrue([controllerServer1 addServerEndpoint:endpoint]);

    // The endpoint's all-nodes grant applies only on the fabric of the
    // controller that owns the endpoint.
    __auto_type * attributePath = [MTRAttributeRequestPath requestPathWithEndpointID:@(70) clusterID:@(0xFFF1FC02) attributeID:@(0)];
    [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer1 controller:controllerClient1 givesValue:ServerTestUnsignedValue(5)];
    [self checkServerTestReadOf:attributePath fromNodeID:nodeIDServer2 controller:controllerClient2 givesError:MTRInteractionErrorCodeUnsupportedAccess];

    [controllerClient2 shutdown];
    [controllerClient1 shutdown];
    [controllerServer2 shutdown];
    [controllerServer1 shutdown];
}

- (void)testSetMRPParametersWithRunningController
{
    NSError * error;
    __auto_type * storageDelegate = [[MTRTestPerControllerStorage alloc] initWithControllerID:[NSUUID UUID]];
    MTRDeviceController * controller = [self startControllerWithRootKeys:[[MTRTestKeys alloc] init]
                                                         operationalKeys:[[MTRTestKeys alloc] init]
                                                                fabricID:@555
                                                                  nodeID:@888
                                                                 storage:storageDelegate
                                                                   error:&error];
    XCTAssertNotNil(controller);
    XCTAssertTrue(controller.running);
    MTRSetMessageReliabilityParameters(@2000, @2000, @2000, @2000);
    [controller shutdown];

    // Now reset back to the default state, so timings in other tests are not
    // affected.
    MTRSetMessageReliabilityParameters(nil, nil, nil, nil);
}

// TODO: This might also want to go in a separate test file, with some shared setup for commissioning devices per test
- (void)doTestSubscriptionPoolWithSize:(NSInteger)subscriptionPoolSize deviceOnboardingPayloads:(NSDictionary<NSNumber *, NSString *> *)deviceOnboardingPayloads
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    NSNumber * nodeID = @(555);
    NSNumber * fabricID = @(555);

    NSError * error;

    // Test DeviceController with a Subscription pool
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer
                                          concurrentSubscriptionPoolSize:subscriptionPoolSize];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    NSArray<NSNumber *> * orderedDeviceIDs = [deviceOnboardingPayloads allKeys];

    // Commission 5 devices
    for (NSNumber * deviceID in orderedDeviceIDs) {
        certificateIssuer.nextNodeID = deviceID;
        [self commissionWithController:controller newNodeID:deviceID onboardingPayload:deviceOnboardingPayloads[deviceID]];
    }

    // Shutdown and restart, to reset all existing sessions, so that the subscriptions and base device usage start after
    [controller shutdown];
    XCTAssertFalse([controller isRunning]);

    controller = [self startControllerWithRootKeys:rootKeys
                                   operationalKeys:operationalKeys
                                          fabricID:fabricID
                                            nodeID:nodeID
                                           storage:storageDelegate
                                             error:&error
                                 certificateIssuer:&certificateIssuer
                    concurrentSubscriptionPoolSize:subscriptionPoolSize];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Set up expectations and delegates

    NSMutableDictionary<NSNumber *, XCTestExpectation *> * subscriptionExpectations = [NSMutableDictionary dictionary];
    for (NSNumber * deviceID in orderedDeviceIDs) {
        NSString * expectationDescription = [NSString stringWithFormat:@"Subscription 1 has been set up %@", deviceID];
        subscriptionExpectations[deviceID] = [self expectationWithDescription:expectationDescription];
    }

    NSMutableDictionary<NSNumber *, MTRDeviceTestDelegate *> * deviceDelegates = [NSMutableDictionary dictionary];
    for (NSNumber * deviceID in orderedDeviceIDs) {
        deviceDelegates[deviceID] = [[MTRDeviceTestDelegate alloc] init];
    }

    // Test with counters
    __block os_unfair_lock counterLock = OS_UNFAIR_LOCK_INIT;
    __block NSUInteger subscriptionRunningCount = 0;
    __block NSUInteger subscriptionDequeueCount = 0;
    __block BOOL baseDeviceReadCompleted = NO;

    for (NSNumber * deviceID in orderedDeviceIDs) {
        MTRDeviceTestDelegate * delegate = deviceDelegates[deviceID];
        delegate.pretendThreadEnabled = YES;
        // By default MTRDeviceTestDelegate sets a 2s MaxInterval.  But for this test, we don't
        // really want that.  We don't care about getting incremental updates in this test, nor do
        // we care about detecting subscription drops (and in fact, a subscription drop would mess
        // up the counts in this test).
        //
        // Just use a 1 hour MaxInterval, for simplicity.
        delegate.subscriptionMaxIntervalOverride = @(3600); // seconds

        delegate.onSubscriptionPoolDequeue = ^{
            // Count subscribing when dequeued from the subscription pool
            os_unfair_lock_lock(&counterLock);
            subscriptionRunningCount++;
            subscriptionDequeueCount++;
            // At any given moment, only up to subscriptionPoolSize subcriptions can be going on
            XCTAssertLessThanOrEqual(subscriptionRunningCount, subscriptionPoolSize);
            os_unfair_lock_unlock(&counterLock);
        };
        delegate.onSubscriptionPoolWorkComplete = ^{
            // Stop counting subscribing right before calling work item completion
            os_unfair_lock_lock(&counterLock);
            subscriptionRunningCount--;

            // Given the base device read is happening on the 5th device, at the completion
            // time of the first [pool size] subscriptions, the BaseDevice's request to
            // read can't have completed, as it should be gated on its call to
            // MTRDeviceController_Concrete's getSessionForNode:.
            if (subscriptionDequeueCount <= (orderedDeviceIDs.count - subscriptionPoolSize)) {
                XCTAssertFalse(baseDeviceReadCompleted);
            }
            os_unfair_lock_unlock(&counterLock);
        };
        __weak __auto_type weakDelegate = delegate;
        delegate.onReportEnd = ^{
            [subscriptionExpectations[deviceID] fulfill];
            // reset callback so expectation not fulfilled twice, given the run time of this can be long due to subscription pool
            __strong __auto_type strongDelegate = weakDelegate;
            strongDelegate.onReportEnd = nil;
        };
    }

    if (subscriptionPoolSize == 1) {
        // We have one fake device, which we use an invalid node ID for, that we use
        // to test what happens if a device is deallocated while its subscription
        // work item is queued.  It should not block other things from running.
        //
        // Schedule a job in the controller's pool that will not complete until the
        // fake device is deallocated.
        __auto_type * fakeDeviceDeletedExpectation = [self expectationWithDescription:@"Fake device deleted"];
        MTRAsyncWorkItem * blockingWorkItem = [[MTRAsyncWorkItem alloc] initWithQueue:queue];
        [blockingWorkItem setReadyHandler:^(id _Nonnull context, NSInteger retryCount, MTRAsyncWorkCompletionBlock _Nonnull completion) {
            [self waitForExpectations:@[ fakeDeviceDeletedExpectation ] timeout:kTimeoutInSeconds];
            completion(MTRAsyncWorkComplete);
        }];
        [controller.concurrentSubscriptionPool enqueueWorkItem:blockingWorkItem description:@"Waiting for fake device deletion"];

        // Make sure the delegate for the fake device does not go away before the
        // fake device does, so keep it out of the @autoreleasepool block.
        MTRDeviceTestDelegate * fakeDeviceDelegate = [[MTRDeviceTestDelegate alloc] init];
        fakeDeviceDelegate.pretendThreadEnabled = YES;
        // See comments in the loop that sets up the other delegates above for why we are overriding
        // subscriptionMaxIntervalOverride.
        fakeDeviceDelegate.subscriptionMaxIntervalOverride = @(3600); // seconds

        @autoreleasepool {
            // Create our fake device and have it dealloc before the blocking WorkItem
            // completes and hence before its subscription work item gets a chance
            // to run (in the width-1 case).

            // onSubscriptionCallbackDelete is called from dealloc
            fakeDeviceDelegate.onSubscriptionCallbackDelete = ^{
                [fakeDeviceDeletedExpectation fulfill];
            };

            NSNumber * fakeDeviceID = @(0xFFFFFFFFFFFFFFFF);
            __auto_type * device = [MTRDevice deviceWithNodeID:fakeDeviceID controller:controller];
            [device setDelegate:fakeDeviceDelegate queue:queue];
        }
    }

    for (NSNumber * deviceID in orderedDeviceIDs) {
        __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
        [device setDelegate:deviceDelegates[deviceID] queue:queue];
    }

    // Create the base device to attempt to read from the 5th device
    __auto_type * baseDeviceReadExpectation = [self expectationWithDescription:@"BaseDevice read"];
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:@(105) controller:controller];
    __auto_type * onOffCluster = [[MTRBaseClusterOnOff alloc] initWithDevice:baseDevice endpointID:@(1) queue:queue];
    [onOffCluster readAttributeOnOffWithCompletion:^(NSNumber * value, NSError * _Nullable error) {
        XCTAssertNil(error);
        // We expect the device to be off.
        XCTAssertEqualObjects(value, @(0));
        [baseDeviceReadExpectation fulfill];
        os_unfair_lock_lock(&counterLock);
        baseDeviceReadCompleted = YES;
        os_unfair_lock_unlock(&counterLock);
    }];

    // Make the wait time depend on device count
    NSArray * expectationsToWait = [subscriptionExpectations.allValues arrayByAddingObject:baseDeviceReadExpectation];
    [self waitForExpectations:expectationsToWait timeout:(NSTimeInterval) (kSubscriptionPoolBaseTimeoutInSeconds * orderedDeviceIDs.count)];

    XCTAssertEqual(subscriptionDequeueCount, orderedDeviceIDs.count);

    // Reset our commissionees.
    for (NSNumber * deviceID in orderedDeviceIDs) {
        __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
        ResetCommissioneeWithNodeID(baseDevice, queue, self, kTimeoutInSeconds, deviceID);
    }

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testSubscriptionPool
{
    // QRCodes generated for discriminators 1111~1115 and passcodes 1001~1005
    NSDictionary<NSNumber *, NSString *> * deviceOnboardingPayloads = @{
        @(101) : @"MT:00000UZ427U0D900000",
        @(102) : @"MT:00000CQM00BED900000",
        @(103) : @"MT:00000K0V01TRD900000",
        @(104) : @"MT:00000SC11293E900000",
        @(105) : @"MT:00000-O913RGE900000",
    };

    // Start our helper apps.
    __auto_type * sortedKeys = [[deviceOnboardingPayloads allKeys] sortedArrayUsingSelector:@selector(compare:)];
    for (NSNumber * deviceID in sortedKeys) {
        BOOL started = [self startAppWithName:@"all-clusters"
                                    arguments:@[]
                                      payload:deviceOnboardingPayloads[deviceID]];
        XCTAssertTrue(started);
    }

    [self doTestSubscriptionPoolWithSize:1 deviceOnboardingPayloads:deviceOnboardingPayloads];
    [self doTestSubscriptionPoolWithSize:2 deviceOnboardingPayloads:deviceOnboardingPayloads];
}

- (void)testSubscriptionPoolManyDevices
{
    // QRCodes generated for discriminators 1111~1150 and passcodes 1001~1050
    NSDictionary<NSNumber *, NSString *> * deviceOnboardingPayloads = @{
        @(101) : @"MT:00000I9K17U0D900000",
        @(102) : @"MT:0000000000BED900000",
        @(103) : @"MT:000008C801TRD900000",
        @(104) : @"MT:00000GOG0293E900000",
        @(105) : @"MT:00000O-O03RGE900000",
        @(106) : @"MT:00000WAX047UE900000",
        @(107) : @"MT:000002N315P5F900000",
        @(108) : @"MT:00000AZB165JF900000",
        @(109) : @"MT:00000I9K17NWF900000",
        @(110) : @"MT:000000000048G900000",
        @(111) : @"MT:000008C801MLG900000",
        @(112) : @"MT:00000GOG022ZG900000",
        @(113) : @"MT:00000O-O03KAH900000",
        @(114) : @"MT:00000WAX040OH900000",
        @(115) : @"MT:000002N315I.H900000",
        @(116) : @"MT:00000AZB16-CI900000",
        @(117) : @"MT:00000I9K17GQI900000",
        @(118) : @"MT:0000000000Z1J900000",
        @(119) : @"MT:000008C801FFJ900000",
        @(120) : @"MT:00000GOG02XSJ900000",

        /* Reduce "many devices" to 20 until either a better number or a better testing method is found
        @(121) : @"MT:00000O-O03D4K900000",
        @(122) : @"MT:00000WAX04VHK900000",
        @(123) : @"MT:000002N315BVK900000",
        @(124) : @"MT:00000AZB16T6L900000",
        @(125) : @"MT:00000I9K179KL900000",
        @(126) : @"MT:0000000000SXL900000",
        @(127) : @"MT:000008C80189M900000",
        @(128) : @"MT:00000GOG02QMM900000",
        @(129) : @"MT:00000O-O036-M900000",
        @(130) : @"MT:00000WAX04OBN900000",
        @(131) : @"MT:000002N3154PN900000",
        @(132) : @"MT:00000AZB16M0O900000",
        @(133) : @"MT:00000I9K172EO900000",
        @(134) : @"MT:0000000000LRO900000",
        @(135) : @"MT:000008C80113P900000",
        @(136) : @"MT:00000GOG02JGP900000",
        @(137) : @"MT:00000O-O03.TP900000",
        @(138) : @"MT:00000WAX04H5Q900000",
        @(139) : @"MT:000002N315ZIQ900000",
        @(140) : @"MT:00000AZB16FWQ900000",
        @(141) : @"MT:00000I9K17X7R900000",
        @(142) : @"MT:0000000000ELR900000",
        @(143) : @"MT:000008C801WYR900000",
        @(144) : @"MT:00000GOG02CAS900000",
        @(145) : @"MT:00000O-O03UNS900000",
        @(146) : @"MT:00000WAX04A.S900000",
        @(147) : @"MT:000002N315SCT900000",
        @(148) : @"MT:00000AZB168QT900000",
        @(149) : @"MT:00000I9K17Q1U900000",
        @(150) : @"MT:00000000007FU900000",
         */
    };

    // Start our helper apps.
    __auto_type * sortedKeys = [[deviceOnboardingPayloads allKeys] sortedArrayUsingSelector:@selector(compare:)];
    for (NSNumber * deviceID in sortedKeys) {
        BOOL started = [self startAppWithName:@"all-clusters"
                                    arguments:@[]
                                      payload:deviceOnboardingPayloads[deviceID]];
        XCTAssertTrue(started);
    }

    [self doTestSubscriptionPoolWithSize:3 deviceOnboardingPayloads:deviceOnboardingPayloads];
}

- (MTRDevice *)getMTRDevice:(NSNumber *)deviceID
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(123);
    NSNumber * fabricID = @(456);

    NSError * error;
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    MTRDevice * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    return device;
}

- (NSMutableArray<NSNumber *> *)getEndpointArrayFromPartsList:(MTRDeviceDataValueDictionary)partsList forDevice:(MTRDevice *)device
{
    // Initialize the endpoint array with endpoint 0.
    NSMutableArray<NSNumber *> * endpoints = [NSMutableArray arrayWithObject:@0];

    [endpoints addObjectsFromArray:[device arrayOfNumbersFromAttributeValue:partsList]];
    return endpoints;
}

- (void)testDataStorageUpdatesWhenRemovingEndpoints
{
    NSNumber * deviceID = @(17);
    __auto_type * device = [self getMTRDevice:deviceID];
    __auto_type queue = dispatch_get_main_queue();
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    __auto_type * controller = device.deviceController;

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    __block NSNumber * dataVersionForPartsList;
    __block NSNumber * rootEndpoint = @0;

    // This test will do the following -
    // 1. Get the data version and attribute value of the parts list for endpoint 0 to inject a fake report.
    //    The injected attribute report will delete endpoint 2.
    //    That should cause the endpoint and its corresponding clusters to be removed from data storage.
    // 2. The data store is populated with cluster index and cluster data for the set of endpoints in our test app initially.
    // 3. After the fake attribute report is injected with deleted endpoint 2, make sure the data store is still populated with cluster index and cluster data
    //    for all the other endpoints.
    __block MTRDeviceDataValueDictionary testDataForPartsList;
    __block id testClusterDataValueForPartsList;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        XCTAssertGreaterThan(attributeReport.count, 0);

        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath);

            if ([attributePath.endpoint isEqualToNumber:rootEndpoint] && attributePath.cluster.unsignedLongValue == MTRClusterIDTypeDescriptorID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeClusterDescriptorAttributePartsListID) {
                testDataForPartsList = attributeDict[MTRDataKey];
                XCTAssertNotNil(testDataForPartsList);
                dataVersionForPartsList = testDataForPartsList[MTRDataVersionKey];
                id dataValue = testDataForPartsList[MTRValueKey];
                XCTAssertNotNil(dataValue);
                testClusterDataValueForPartsList = [dataValue mutableCopy];
            }
        }
    };

    __block NSMutableDictionary<NSNumber *, NSArray<NSNumber *> *> * initialClusterIndex = [[NSMutableDictionary alloc] init];
    // Some of the places we get endpoint lists get them from enumerating dictionary keys, which
    // means order is not guaranteed.  Make sure we compare sets of endpoints, not arrays, to
    // account for that.
    __block NSSet<NSNumber *> * testEndpoints;

    delegate.onReportEnd = ^{
        XCTAssertNotNil(dataVersionForPartsList);
        XCTAssertNotNil(testClusterDataValueForPartsList);
        testEndpoints = [NSSet setWithArray:[self getEndpointArrayFromPartsList:testDataForPartsList forDevice:device]];

        // Make sure that the cluster data in the data storage is populated with cluster index and cluster data for our endpoints.
        // We do not need to check _persistedClusterData here. _persistedClusterData will be paged in from storage when needed so
        // just checking data storage should suffice here.
        dispatch_sync(self->_storageQueue, ^{
            XCTAssertEqualObjects([NSSet setWithArray:[controller.controllerDataStore _fetchEndpointIndexForNodeID:deviceID]], testEndpoints);

            // Populate the initialClusterIndex to use as a reference for all cluster paths later.
            for (NSNumber * endpoint in testEndpoints) {
                [initialClusterIndex setObject:[controller.controllerDataStore _fetchClusterIndexForNodeID:deviceID endpointID:endpoint] forKey:endpoint];
            }

            for (NSNumber * endpoint in testEndpoints) {
                for (NSNumber * cluster in [initialClusterIndex objectForKey:endpoint]) {
                    XCTAssertNotNil([controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:endpoint clusterID:cluster]);
                }
            }
        });
        [subscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    // Inject a fake attribute report deleting endpoint 2 from the parts list at the root endpoint.
    dataVersionForPartsList = [NSNumber numberWithUnsignedLongLong:(dataVersionForPartsList.unsignedLongLongValue + 1)];

    // Delete our to-be-deleted endpoint from the attribute value in parts list.  Make sure it's in the list to start with.
    NSNumber * toBeDeletedEndpoint = @2;
    XCTAssertTrue([testEndpoints containsObject:toBeDeletedEndpoint]);
    id endpointData =
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : toBeDeletedEndpoint,
            }
        };

    XCTAssertTrue([testClusterDataValueForPartsList containsObject:endpointData]);
    [testClusterDataValueForPartsList removeObject:endpointData];

    NSArray<NSDictionary<NSString *, id> *> * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:rootEndpoint clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributePartsListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForPartsList,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : testClusterDataValueForPartsList,
        }
    } ];

    XCTestExpectation * attributeDataReceivedExpectation = [self expectationWithDescription:@"Injected Attribute data received"];
    XCTestExpectation * reportEndExpectation = [self expectationWithDescription:@"Injected Attribute data report ended"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        XCTAssertGreaterThan(attributeReport.count, 0);

        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath);

            // Get the new updated parts list value to get the new test endpoints.
            if ([attributePath.endpoint isEqualToNumber:rootEndpoint] && attributePath.cluster.unsignedLongValue == MTRClusterIDTypeDescriptorID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeClusterDescriptorAttributePartsListID) {
                testDataForPartsList = attributeDict[MTRDataKey];
                XCTAssertNotNil(testDataForPartsList);
                id dataValue = testDataForPartsList[MTRValueKey];
                XCTAssertNotNil(dataValue);
                testClusterDataValueForPartsList = [dataValue mutableCopy];
            }
        }
        [attributeDataReceivedExpectation fulfill];
    };

    delegate.onReportEnd = ^{
        XCTAssertNotNil(testClusterDataValueForPartsList);
        testEndpoints = [NSSet setWithArray:[self getEndpointArrayFromPartsList:testDataForPartsList forDevice:device]];

        // Make sure that the cluster data is removed from the data storage for the endpoint we deleted, but still there for the others.
        // We do not need to check _persistedClusterData here. _persistedClusterData will be paged in from storage when needed so
        // just checking data storage should suffice here.
        dispatch_sync(self->_storageQueue, ^{
            XCTAssertEqualObjects([NSSet setWithArray:[controller.controllerDataStore _fetchEndpointIndexForNodeID:deviceID]], testEndpoints);
            for (NSNumber * endpoint in testEndpoints) {
                XCTAssertNotNil(initialClusterIndex);
                for (NSNumber * cluster in [initialClusterIndex objectForKey:endpoint]) {
                    if ([endpoint isEqualToNumber:toBeDeletedEndpoint]) {
                        XCTAssertNil([controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:endpoint clusterID:cluster]);
                    } else {
                        XCTAssertNotNil([controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:endpoint clusterID:cluster]);
                    }
                }
            }
        });
        [reportEndExpectation fulfill];
    };

    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    [self waitForExpectations:@[ attributeDataReceivedExpectation, reportEndExpectation ] timeout:60];

    [controller.controllerDataStore clearAllStoredClusterData];
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * storedClusterDataAfterClear = [controller.controllerDataStore getStoredClusterDataForNodeID:deviceID];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    [controller removeDevice:device];
    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testDataStorageUpdatesWhenRemovingClusters
{
    NSNumber * deviceID = @(17);
    __auto_type * device = [self getMTRDevice:deviceID];
    __auto_type queue = dispatch_get_main_queue();
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    __auto_type * controller = device.deviceController;

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    __block NSNumber * dataVersionForServerList;
    __block NSNumber * testEndpoint = @1;

    // This test will do the following -
    // 1. Get the data version and attribute value of the server list for endpoint 1 to inject a fake report. The attribute report will delete cluster ID - MTRClusterIDTypeIdentifyID.
    //    That should cause the cluster to be removed from cluster index for endpoint 1 and the cluster data for the removed cluster should be cleared from data storage.
    // 2. The data store is populated with MTRClusterIDTypeIdentifyID in the cluster index and cluster data for endpoint 1 initially.
    // 3. After the fake attribute report is injected with deleted cluster ID - MTRClusterIDTypeIdentifyID, make sure the data store is still populated with cluster index and
    //    cluster data for all other clusters at endpoint 1 but not the deleted cluster.
    __block id testClusterDataValue;
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        XCTAssertGreaterThan(attributeReport.count, 0);

        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath);

            if ([attributePath.endpoint isEqualToNumber:testEndpoint] && attributePath.cluster.unsignedLongValue == MTRClusterIDTypeDescriptorID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeClusterDescriptorAttributeServerListID) {
                MTRDeviceDataValueDictionary data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                dataVersionForServerList = data[MTRDataVersionKey];
                id dataValue = data[MTRValueKey];
                XCTAssertNotNil(dataValue);
                testClusterDataValue = [dataValue mutableCopy];
            }
        }
    };

    __block NSMutableArray<NSNumber *> * initialClusterIndex = [[NSMutableArray alloc] init];
    __block NSNumber * toBeDeletedCluster = @(MTRClusterIDTypeIdentifyID);

    delegate.onReportEnd = ^{
        XCTAssertNotNil(dataVersionForServerList);
        XCTAssertNotNil(testClusterDataValue);

        // Make sure that the cluster data in the data storage has cluster ID - MTRClusterIDTypeIdentifyID in the cluster index for endpoint 1
        // and cluster data for MTRClusterIDTypeIdentifyID exists.
        // We do not need to check _persistedClusterData here. _persistedClusterData will be paged in from storage when needed so
        // just checking data storage should suffice here.
        dispatch_sync(self->_storageQueue, ^{
            initialClusterIndex = [[controller.controllerDataStore _fetchClusterIndexForNodeID:deviceID endpointID:testEndpoint] mutableCopy];
            XCTAssertTrue([initialClusterIndex containsObject:toBeDeletedCluster]);
            for (NSNumber * cluster in initialClusterIndex) {
                XCTAssertNotNil([controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:testEndpoint clusterID:cluster]);
            }
        });
        [subscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    // Inject a fake attribute report after removing cluster ID - MTRClusterIDTypeIdentifyID from endpoint 1 to the server list.
    dataVersionForServerList = [NSNumber numberWithUnsignedLongLong:(dataVersionForServerList.unsignedLongLongValue + 1)];
    id identifyClusterData =
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : toBeDeletedCluster,
            }
        };
    [testClusterDataValue removeObject:identifyClusterData];

    NSArray<NSDictionary<NSString *, id> *> * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:testEndpoint clusterID:@(MTRClusterIDTypeDescriptorID) attributeID:@(MTRAttributeIDTypeClusterDescriptorAttributeServerListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForServerList,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : testClusterDataValue,
        }
    } ];

    XCTestExpectation * attributeDataReceivedExpectation = [self expectationWithDescription:@"Injected Attribute data received"];
    XCTestExpectation * reportEndExpectation = [self expectationWithDescription:@"Injected Attribute data report ended"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        XCTAssertGreaterThan(attributeReport.count, 0);
        [attributeDataReceivedExpectation fulfill];
    };

    delegate.onReportEnd = ^{
        // Make sure that the cluster data does not have cluster ID - MTRClusterIDTypeIdentifyID in the cluster index for endpoint 1
        // and cluster data for MTRClusterIDTypeIdentifyID is nil.
        // We do not need to check _persistedClusterData here. _persistedClusterData will be paged in from storage when needed so
        // just checking data storage should suffice here.
        dispatch_sync(self->_storageQueue, ^{
            XCTAssertFalse([[controller.controllerDataStore _fetchClusterIndexForNodeID:deviceID endpointID:testEndpoint] containsObject:toBeDeletedCluster]);
            for (NSNumber * cluster in initialClusterIndex) {
                if ([cluster isEqualToNumber:toBeDeletedCluster]) {
                    XCTAssertNil([controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:testEndpoint clusterID:cluster]);
                } else {
                    XCTAssertNotNil([controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:testEndpoint clusterID:cluster]);
                }
            }
        });
        [reportEndExpectation fulfill];
    };

    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    [self waitForExpectations:@[ attributeDataReceivedExpectation, reportEndExpectation ] timeout:60];

    [controller.controllerDataStore clearAllStoredClusterData];
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * storedClusterDataAfterClear = [controller.controllerDataStore getStoredClusterDataForNodeID:deviceID];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    [controller removeDevice:device];
    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testDataStorageUpdatesWhenRemovingAttributes
{
    NSNumber * deviceID = @(17);
    __auto_type * device = [self getMTRDevice:deviceID];
    __auto_type queue = dispatch_get_main_queue();
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];
    __auto_type * controller = device.deviceController;

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    __block NSNumber * dataVersionForIdentify;
    __block NSNumber * testEndpoint = @(1);
    __block NSNumber * toBeDeletedAttribute = @(1);
    __block id testClusterDataValue;

    // This test will do the following -
    // 1. Get the data version and attribute value of the attribute list for endpoint 1 to inject a fake report with attribute 1 removed from MTRClusterIDTypeIdentifyID.
    // 2. The data store is populated with cluster data for MTRClusterIDTypeIdentifyID cluster and has all attributes including attribute 1.
    // 3. After the fake attribute report is injected, make sure the data store is populated with cluster data for all attributes in MTRClusterIDTypeIdentifyID
    //    cluster except for attribute 1 which has been deleted.
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        XCTAssertGreaterThan(attributeReport.count, 0);

        for (NSDictionary<NSString *, id> * attributeDict in attributeReport) {
            MTRAttributePath * attributePath = attributeDict[MTRAttributePathKey];
            XCTAssertNotNil(attributePath);

            if ([attributePath.endpoint isEqualToNumber:testEndpoint] && attributePath.cluster.unsignedLongValue == MTRClusterIDTypeIdentifyID && attributePath.attribute.unsignedLongValue == MTRAttributeIDTypeGlobalAttributeAttributeListID) {
                MTRDeviceDataValueDictionary data = attributeDict[MTRDataKey];
                XCTAssertNotNil(data);
                dataVersionForIdentify = data[MTRDataVersionKey];
                id dataValue = data[MTRValueKey];
                XCTAssertNotNil(dataValue);
                testClusterDataValue = [dataValue mutableCopy];
            }
        }
    };

    __block NSMutableArray<NSNumber *> * initialTestAttributes = [[NSMutableArray alloc] init];

    delegate.onReportEnd = ^{
        XCTAssertNotNil(dataVersionForIdentify);
        XCTAssertNotNil(testClusterDataValue);

        // Drop the in-memory cluster data, so the check below pages it in from storage.
        [device unitTestClearClusterData];

        // MTRDevice reads storage synchronously on _storageQueue, so keep all the calls into
        // MTRDevice APIs off that queue.  We do have to call into the data store on that queue,
        // though.
        __block NSArray<NSNumber *> * clusterIndex;
        dispatch_sync(self->_storageQueue, ^{
            clusterIndex = [controller.controllerDataStore _fetchClusterIndexForNodeID:deviceID endpointID:testEndpoint];
        });

        for (NSNumber * cluster in clusterIndex) {

            // Make sure that the cluster data in the data storage is populated with cluster data for MTRClusterIDTypeIdentifyID cluster
            // and has all attributes including attribute 1.
            // We will page in the cluster data from storage to check the above.
            MTRClusterPath * path = [MTRClusterPath clusterPathWithEndpointID:testEndpoint clusterID:cluster];

            if ([cluster isEqualToNumber:@(MTRClusterIDTypeIdentifyID)]) {
                MTRDeviceClusterData * data = [device unitTestGetClusterDataForPath:path];
                XCTAssertNotNil(data);
                XCTAssertNotNil(data.attributes);

                MTRDeviceDataValueDictionary dict = [data.attributes objectForKey:@(MTRAttributeIDTypeGlobalAttributeAttributeListID)];
                XCTAssertNotNil(dict);

                NSMutableArray<NSNumber *> * persistedAttributes = [device arrayOfNumbersFromAttributeValue:dict];
                initialTestAttributes = [device arrayOfNumbersFromAttributeValue:@{ MTRTypeKey : MTRArrayValueType, MTRValueKey : testClusterDataValue }];
                XCTAssertNotNil(persistedAttributes);
                for (NSNumber * attribute in initialTestAttributes) {
                    XCTAssertTrue([persistedAttributes containsObject:attribute]);
                }
            }
        }

        [subscriptionExpectation fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    dataVersionForIdentify = [NSNumber numberWithUnsignedLongLong:(dataVersionForIdentify.unsignedLongLongValue + 1)];
    id attributeData =
        @{
            MTRDataKey : @ {
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : toBeDeletedAttribute,
            }
        };

    [testClusterDataValue removeObject:attributeData];

    NSArray<NSDictionary<NSString *, id> *> * attributeReport = @[ @{
        MTRAttributePathKey : [MTRAttributePath attributePathWithEndpointID:testEndpoint clusterID:@(MTRClusterIDTypeIdentifyID) attributeID:@(MTRAttributeIDTypeGlobalAttributeAttributeListID)],
        MTRDataKey : @ {
            MTRDataVersionKey : dataVersionForIdentify,
            MTRTypeKey : MTRArrayValueType,
            MTRValueKey : testClusterDataValue,
        }
    } ];

    XCTestExpectation * attributeDataReceivedExpectation = [self expectationWithDescription:@"Injected Attribute data received"];
    XCTestExpectation * reportEndExpectation = [self expectationWithDescription:@"Injected Attribute data report ended"];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * attributeReport) {
        XCTAssertGreaterThan(attributeReport.count, 0);

        [attributeDataReceivedExpectation fulfill];
    };

    delegate.onReportEnd = ^{
        // Make sure that the cluster data in the data storage is populated with cluster data for MTRClusterIDTypeIdentifyID cluster
        // and has all attributes except attribute 1 which was deleted.
        // We will page in the cluster data from storage to check the above.
        __block NSArray<NSNumber *> * clusterIndex;
        dispatch_sync(self->_storageQueue, ^{
            clusterIndex = [controller.controllerDataStore _fetchClusterIndexForNodeID:deviceID endpointID:testEndpoint];
            for (NSNumber * cluster in clusterIndex) {
                MTRDeviceClusterData * clusterData = [controller.controllerDataStore _fetchClusterDataForNodeID:deviceID endpointID:testEndpoint clusterID:cluster];
                XCTAssertNotNil(clusterData);
            }
        });

        for (NSNumber * cluster in clusterIndex) {
            MTRClusterPath * path = [MTRClusterPath clusterPathWithEndpointID:testEndpoint clusterID:cluster];

            if ([cluster isEqualToNumber:@(MTRClusterIDTypeIdentifyID)]) {
                MTRDeviceClusterData * data = [device unitTestGetClusterDataForPath:path];
                XCTAssertNotNil(data);
                XCTAssertNotNil(data.attributes);

                MTRDeviceDataValueDictionary attributeListValue = [data.attributes objectForKey:@(MTRAttributeIDTypeGlobalAttributeAttributeListID)];
                XCTAssertNotNil(attributeListValue);

                NSMutableArray<NSNumber *> * persistedAttributes = [device arrayOfNumbersFromAttributeValue:attributeListValue];
                XCTAssertNotNil(persistedAttributes);
                for (NSNumber * attribute in initialTestAttributes) {
                    if ([attribute isEqualToNumber:toBeDeletedAttribute]) {
                        XCTAssertFalse([persistedAttributes containsObject:attribute]);
                    } else {
                        XCTAssertTrue([persistedAttributes containsObject:attribute]);
                    }
                }
            }
        }

        [reportEndExpectation fulfill];
    };

    [device unitTestInjectAttributeReport:attributeReport fromSubscription:YES];

    [self waitForExpectations:@[ attributeDataReceivedExpectation, reportEndExpectation ] timeout:60];

    [controller.controllerDataStore clearAllStoredClusterData];
    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * storedClusterDataAfterClear = [controller.controllerDataStore getStoredClusterDataForNodeID:deviceID];
    XCTAssertEqual(storedClusterDataAfterClear.count, 0);

    [controller removeDevice:device];
    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

// Run the test here since detectLeaks is set, and subscription reset needs to not cause leaks
- (void)testMTRDeviceResetSubscription
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(333);
    NSNumber * fabricID = @(444);

    NSError * error;

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now commission the device, to test that that works.
    NSNumber * deviceID = @(22);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscriptionExpectation1 = [self expectationWithDescription:@"Subscription has been set up 1"];

    delegate.onReportEnd = ^{
        [subscriptionExpectation1 fulfill];
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation1 ] timeout:60];

    // Test 1: test that subscription reset works

    XCTestExpectation * subscriptionExpectation2 = [self expectationWithDescription:@"Subscription has been set up 2"];

    __weak __auto_type weakDelegate = delegate;
    delegate.onReportEnd = ^{
        [subscriptionExpectation2 fulfill];
        // reset callback so expectation not fulfilled twice
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };

    // clear cluster data before reset
    NSUInteger attributeCountBeforeReset = [device unitTestAttributeCount];
    [device unitTestClearClusterData];

    [device unitTestResetSubscription];

    [self waitForExpectations:@[ subscriptionExpectation2 ] timeout:60];

    // check that in-memory cache has recovered
    NSUInteger attributeCountAfterReset = [device unitTestAttributeCount];
    XCTAssertEqual(attributeCountBeforeReset, attributeCountAfterReset);

    // Test 2: simulate a cache purge and loss of storage, to see:
    //  * that subscription reestablishes
    //  * the cache is restored
    [device unitTestClearClusterData];
    [controller.controllerDataStore clearAllStoredClusterData];

    NSDictionary<MTRClusterPath *, MTRDeviceClusterData *> * storedClusterData = [controller.controllerDataStore getStoredClusterDataForNodeID:deviceID];
    XCTAssertEqual(storedClusterData.count, 0);

    XCTestExpectation * subscriptionExpectation3 = [self expectationWithDescription:@"Subscription has been set up 3"];
    delegate.onReportEnd = ^{
        [subscriptionExpectation3 fulfill];
        // reset callback so expectation not fulfilled twice
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };

    // now get list of clusters, and call clusterDataForPath: to trigger the reset
    NSSet<MTRClusterPath *> * persistedClusters = [device unitTestGetPersistedClusters];
    MTRDeviceClusterData * data = [device unitTestGetClusterDataForPath:persistedClusters.anyObject];
    XCTAssertNil(data);

    // Also call clusterDataForPath: repeatedly to verify in logs that subscription is reset only once
    for (MTRClusterPath * path in persistedClusters) {
        MTRDeviceClusterData * data = [device unitTestGetClusterDataForPath:path];
        (void) data; // do not assert nil because subscription may happen during this time and already fill in the cache
    }

    [self waitForExpectations:@[ subscriptionExpectation3 ] timeout:60];

    // Verify that after report ends all the cluster data is back
    for (MTRClusterPath * path in persistedClusters) {
        MTRDeviceClusterData * data = [device unitTestGetClusterDataForPath:path];
        XCTAssertNotNil(data);
    }

    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testMTRDeviceDealloc
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_queue_create("test.queue", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(333);
    NSNumber * fabricID = @(444);

    NSError * error;

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now commission the device, to test that that works.
    NSNumber * deviceID = @(22);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    // Before the test, clear the device controller in-memory MapTable
    [controller forgetDeviceWithNodeID:deviceID];

    __block BOOL subscriptionReportEnd1 = NO;
    XCTestExpectation * subscriptionCallbackDeleted = [self expectationWithDescription:@"Subscription callback deleted"];
    XCTestExpectation * controllerAddedDevice = [self expectationWithDescription:@"Controller added device"];
    XCTestExpectation * controllerRemovedDevice = [self expectationWithDescription:@"Controller removed device"];

    // Make sure all the delegates that we want notified are allocated outside the @autoreleasepool
    // block, so they won't go away before the notifications can happen.  Devices and device
    // controllers do not hold strong references to delegates.
    __auto_type * controllerDelegate = [[MTRPerControllerStorageTestsDeallocDelegate alloc] init];
    __auto_type * deviceDelegate = [[MTRDeviceTestDelegate alloc] init];
    dispatch_semaphore_t deviceReleased = dispatch_semaphore_create(0);
    @autoreleasepool {
        // Expected the test device was added and removed
        __block NSUInteger lastDeviceCount = controller.devices.count;
        controllerDelegate.onDevicesChanged = ^{
            // Use self as lock for lastDeviceCount access, so sanitizer doesn't complain
            @synchronized(self) {
                NSArray<MTRDevice *> * devices = controller.devices;
                if (devices.count > lastDeviceCount) {
                    [controllerAddedDevice fulfill];
                } else if (devices.count < lastDeviceCount) {
                    [controllerRemovedDevice fulfill];
                }
                lastDeviceCount = devices.count;
            }
        };
        [controller addDeviceControllerDelegate:controllerDelegate queue:queue];

        __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];

        XCTestExpectation * subscriptionReportBegin = [self expectationWithDescription:@"Subscription report begin"];

        // Hold the report at its start until the test has dropped every reference to the device, so
        // the device deallocs when report-begin handling returns, before any report data is handled.
        deviceDelegate.onReportBeginOnMatterQueue = ^{
            [subscriptionReportBegin fulfill];
            dispatch_semaphore_wait(deviceReleased, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (kTimeoutInSeconds * NSEC_PER_SEC)));
        };

        deviceDelegate.onReportEnd = ^{
            subscriptionReportEnd1 = YES;
        };

        deviceDelegate.onSubscriptionCallbackDelete = ^{
            [subscriptionCallbackDeleted fulfill];
        };

        [device setDelegate:deviceDelegate queue:queue];

        [self waitForExpectations:@[ subscriptionReportBegin ] timeout:60];

        XCTAssertEqual(controller.devices.count, 1);

        // Blocks on the device queue hold the device while they run.
        [device unitTestSyncRunOnDeviceQueue:^ {}];
    }

    // Delegate callbacks already queued to `queue` hold the device until they run.
    dispatch_sync(queue, ^ {});
    deviceDelegate.onReportBeginOnMatterQueue = nil;
    dispatch_semaphore_signal(deviceReleased);

    // Wait for report-begin handling to return, which releases the last reference to the device.
    [controller syncRunOnWorkQueue:^{
        ;
    } error:nil];

    // report should still be ongoing
    XCTAssertFalse(subscriptionReportEnd1);
    XCTAssertEqual(controller.devices.count, 0);

    // dealloc -> delete should be called soon after the autoreleasepool reaps
    [self waitForExpectations:@[ subscriptionCallbackDeleted, controllerAddedDevice, controllerRemovedDevice ] timeout:60];

    // Make sure to ignore notifications about device changes triggered by ResetCommissionee.
    controllerDelegate.onDevicesChanged = nil;

    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testMTRDeviceMaybeUnreachableIgnoredIfReceivingFromDevice
{
    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_queue_create("test.queue", DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    NSNumber * nodeID = @(333);
    NSNumber * fabricID = @(444);

    NSError * error;

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:fabricID
                                                                  nodeID:nodeID
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    XCTAssertEqualObjects(controller.controllerNodeID, nodeID);

    // Now commission the device, to test that that works.
    NSNumber * deviceID = @(22);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    // We should have established CASE using our operational key.
    XCTAssertEqual(operationalKeys.signatureCount, 1);

    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscriptionReportBegin = [self expectationWithDescription:@"Subscription report begin"];
    XCTestExpectation * subscriptionReportEnd = [self expectationWithDescription:@"Subscription report end"];

    __weak __auto_type weakDelegate = delegate;
    delegate.onReportBegin = ^{
        [subscriptionReportBegin fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportBegin = nil;
    };

    delegate.onReportEnd = ^{
        [subscriptionReportEnd fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };

    delegate.onSubscriptionReset = ^{
        XCTFail("Subscription should not be reset from calling _deviceMayBeReachable");
    };

    [device setDelegate:delegate queue:queue];

    // First wait for report to begin coming in
    [self waitForExpectations:@[ subscriptionReportBegin ] timeout:60];

    // Call _deviceMayBeReachable and expect it to be ignored
    [device _deviceMayBeReachable];

    [self waitForExpectations:@[ subscriptionReportEnd ] timeout:60];

    [device _deviceMayBeReachable];

    // Since subscription reset runs on the matter queue, synchronously run a block on the matter queue here to prove the reset did not happen
    [controller syncRunOnWorkQueue:^{
        ;
    } error:nil];

    // Reset our commissionee.
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

- (void)testMTRDeviceReadsAreNotFabricFiltered
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    NSError * error;

    __auto_type * rootKeys1 = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys1);

    __auto_type * operationalKeys1 = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys1);

    __auto_type * storageDelegate1 = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer1;
    MTRDeviceController * controller1 = [self startControllerWithRootKeys:rootKeys1
                                                          operationalKeys:operationalKeys1
                                                                 fabricID:@(1)
                                                                   nodeID:@(123)
                                                                  storage:storageDelegate1
                                                                    error:&error
                                                        certificateIssuer:&certificateIssuer1];
    XCTAssertNil(error);
    XCTAssertNotNil(controller1);
    XCTAssertTrue([controller1 isRunning]);

    __auto_type * rootKeys2 = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys2);

    __auto_type * operationalKeys2 = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys2);

    __auto_type * storageDelegate2 = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer2;
    MTRDeviceController * controller2 = [self startControllerWithRootKeys:rootKeys2
                                                          operationalKeys:operationalKeys2
                                                                 fabricID:@(2)
                                                                   nodeID:@(456)
                                                                  storage:storageDelegate2
                                                                    error:&error
                                                        certificateIssuer:&certificateIssuer2];
    XCTAssertNil(error);
    XCTAssertNotNil(controller2);
    XCTAssertTrue([controller2 isRunning]);

    NSNumber * deviceID = @(22);
    certificateIssuer1.nextNodeID = deviceID;
    [self commissionWithController:controller1 newNodeID:deviceID];

    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller1];

    // A second fabric on the device makes fabric-filtered and unfiltered reads
    // of NOCs return different values.
    XCTestExpectation * windowOpenedExpectation = [self expectationWithDescription:@"Commissioning window opened"];
    __block MTRSetupPayload * windowPayload;
    [device openCommissioningWindowWithSetupPasscode:[MTRSetupPayload generateRandomSetupPasscode]
                                       discriminator:@(1234)
                                            duration:@(180)
                                               queue:queue
                                          completion:^(MTRSetupPayload * _Nullable payload, NSError * _Nullable openError) {
                                              XCTAssertNil(openError);
                                              windowPayload = payload;
                                              [windowOpenedExpectation fulfill];
                                          }];
    [self waitForExpectations:@[ windowOpenedExpectation ] timeout:kPairingTimeoutInSeconds];
    XCTAssertNotNil(windowPayload);

    certificateIssuer2.nextNodeID = deviceID;
    [self commissionWithController:controller2 newNodeID:deviceID onboardingPayload:windowPayload.manualEntryCode];

    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    __weak __auto_type weakDelegate = delegate;
    delegate.onReportEnd = ^{
        [subscriptionExpectation fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    // NOCs has the C quality, so every MTRDevice read of it also reads it from
    // the device.  Report the result of that read even when it matches the
    // cache, so the test can wait for it.
    delegate.forceAttributeReportsIfMatchingCache = YES;

    __auto_type * nocsPath = [MTRAttributePath attributePathWithEndpointID:@(0)
                                                                 clusterID:@(MTRClusterIDTypeOperationalCredentialsID)
                                                               attributeID:@(MTRAttributeIDTypeClusterOperationalCredentialsAttributeNOCsID)];

    void (^checkNOCsReadIsNotFabricFiltered)(MTRReadParams * _Nullable) = ^(MTRReadParams * _Nullable params) {
        // Ensure that MTRDevice does not coalesce our read with a previous read
        // that's still in its work queue.  The queue runs one item at a time,
        // so once a marker item runs, every earlier work item has completed.
        XCTestExpectation * earlierWorkItemsCompletedExpectation = [self expectationWithDescription:@"Earlier work items completed"];
        MTRAsyncWorkItem * markerWorkItem = [[MTRAsyncWorkItem alloc] initWithQueue:queue];
        [markerWorkItem setReadyHandler:^(id context, NSInteger retryCount, MTRAsyncWorkCompletionBlock completion) {
            completion(MTRAsyncWorkComplete);
            [earlierWorkItemsCompletedExpectation fulfill];
        }];
        [device.asyncWorkQueue enqueueWorkItem:markerWorkItem description:@"Marker before NOCs read"];
        [self waitForExpectations:@[ earlierWorkItemsCompletedExpectation ] timeout:kTimeoutInSeconds];

        XCTestExpectation * readFromDeviceExpectation = [self expectationWithDescription:@"NOCs read from device"];
        __block NSArray * nocsReadFromDevice;
        delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
            for (NSDictionary<NSString *, id> * attributeReport in data) {
                if ([attributeReport[MTRAttributePathKey] isEqual:nocsPath]) {
                    nocsReadFromDevice = attributeReport[MTRDataKey][MTRValueKey];
                    [readFromDeviceExpectation fulfill];
                    __strong __auto_type strongDelegate = weakDelegate;
                    strongDelegate.onAttributeDataReceived = nil;
                    return;
                }
            }
        };

        // One entry per fabric means the value is not fabric-filtered.
        NSArray * nocs = [device readAttributeWithEndpointID:nocsPath.endpoint
                                                   clusterID:nocsPath.cluster
                                                 attributeID:nocsPath.attribute
                                                      params:params][MTRValueKey];
        XCTAssertEqual(nocs.count, 2);

        [self waitForExpectations:@[ readFromDeviceExpectation ] timeout:60];
        XCTAssertEqual(nocsReadFromDevice.count, 2);
    };

    checkNOCsReadIsNotFabricFiltered(nil);

    __auto_type * fabricFilteredParams = [[MTRReadParams alloc] init];
    fabricFilteredParams.filterByFabric = YES;
    checkNOCsReadIsNotFabricFiltered(fabricFilteredParams);

    // ResetCommissionee also opens a commissioning window, and only one can be
    // open at a time, so remove the second fabric without it.
    __auto_type * baseDevice2 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller2];
    __auto_type * opCredsCluster2 = [[MTRBaseClusterOperationalCredentials alloc] initWithDevice:baseDevice2 endpointID:@(0) queue:queue];

    XCTestExpectation * readFabricIndexExpectation = [self expectationWithDescription:@"Second fabric index read"];
    __block NSNumber * fabricIndex2;
    [opCredsCluster2 readAttributeCurrentFabricIndexWithCompletion:^(NSNumber * _Nullable value, NSError * _Nullable readError) {
        XCTAssertNil(readError);
        fabricIndex2 = value;
        [readFabricIndexExpectation fulfill];
    }];
    [self waitForExpectations:@[ readFabricIndexExpectation ] timeout:kTimeoutInSeconds];

    XCTestExpectation * removeFabricExpectation = [self expectationWithDescription:@"Second fabric removed"];
    __auto_type * removeFabricParams = [[MTROperationalCredentialsClusterRemoveFabricParams alloc] init];
    removeFabricParams.fabricIndex = fabricIndex2;
    [opCredsCluster2 removeFabricWithParams:removeFabricParams
                                 completion:^(MTROperationalCredentialsClusterNOCResponseParams * _Nullable data, NSError * _Nullable removeError) {
                                     XCTAssertNil(removeError);
                                     XCTAssertEqualObjects(data.statusCode, @(MTROperationalCredentialsNodeOperationalCertStatusOK));
                                     [removeFabricExpectation fulfill];
                                 }];
    [self waitForExpectations:@[ removeFabricExpectation ] timeout:kTimeoutInSeconds];

    __auto_type * baseDevice1 = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller1];
    ResetCommissionee(baseDevice1, queue, self, kTimeoutInSeconds);

    [controller1 shutdown];
    XCTAssertFalse([controller1 isRunning]);
    [controller2 shutdown];
    XCTAssertFalse([controller2 isRunning]);
}

- (void)testMTRDeviceBatchesReadsRegardlessOfParams
{
    __auto_type * factory = [MTRDeviceControllerFactory sharedInstance];
    XCTAssertNotNil(factory);

    __auto_type queue = dispatch_get_main_queue();

    __auto_type * rootKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(rootKeys);

    __auto_type * operationalKeys = [[MTRTestKeys alloc] init];
    XCTAssertNotNil(operationalKeys);

    __auto_type * storageDelegate = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];

    NSError * error;

    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    MTRDeviceController * controller = [self startControllerWithRootKeys:rootKeys
                                                         operationalKeys:operationalKeys
                                                                fabricID:@(1)
                                                                  nodeID:@(123)
                                                                 storage:storageDelegate
                                                                   error:&error
                                                       certificateIssuer:&certificateIssuer];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);

    NSNumber * deviceID = @(22);
    certificateIssuer.nextNodeID = deviceID;
    [self commissionWithController:controller newNodeID:deviceID];

    __auto_type * device = [MTRDevice deviceWithNodeID:deviceID controller:controller];
    __auto_type * delegate = [[MTRDeviceTestDelegate alloc] init];

    XCTestExpectation * subscriptionExpectation = [self expectationWithDescription:@"Subscription has been set up"];

    __weak __auto_type weakDelegate = delegate;
    delegate.onReportEnd = ^{
        [subscriptionExpectation fulfill];
        __strong __auto_type strongDelegate = weakDelegate;
        strongDelegate.onReportEnd = nil;
    };

    [device setDelegate:delegate queue:queue];

    [self waitForExpectations:@[ subscriptionExpectation ] timeout:60];

    // Attributes that neither the framework nor the device knows, so every read
    // of them gets an error report.
    NSArray<NSNumber *> * attributeIDs = @[ @(0xFFF10000), @(0xFFF10001), @(0xFFF10002), @(0xFFF10003) ];

    XCTestExpectation * lastReadExpectation = [self expectationWithDescription:@"Last read reported"];
    NSMutableArray<NSSet<NSNumber *> *> * reportedAttributeIDs = [NSMutableArray array];
    delegate.onAttributeDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * data) {
        NSMutableSet<NSNumber *> * attributeIDsInReport = [NSMutableSet set];
        for (NSDictionary<NSString *, id> * attributeReport in data) {
            MTRAttributePath * path = attributeReport[MTRAttributePathKey];
            if ([attributeIDs containsObject:path.attribute]) {
                [attributeIDsInReport addObject:path.attribute];
            }
        }
        if (attributeIDsInReport.count == 0) {
            return;
        }
        [reportedAttributeIDs addObject:attributeIDsInReport];
        if ([attributeIDsInReport containsObject:attributeIDs.lastObject]) {
            [lastReadExpectation fulfill];
        }
    };

    // Callers that set assumeUnknownAttributesReportable create new params for
    // each read, and with it set to NO every read of an unknown attribute goes
    // to the device.
    void (^readAttribute)(NSNumber *) = ^(NSNumber * attributeID) {
        __auto_type * params = [[MTRReadParams alloc] init];
        params.assumeUnknownAttributesReportable = NO;
        [device readAttributeWithEndpointID:@(0) clusterID:@(MTRClusterIDTypeBasicInformationID) attributeID:attributeID params:params];
    };

    // MTRDevice runs its reads on the device queue, so holding that queue keeps
    // the first read from finishing before the others are queued.
    [device unitTestSyncRunOnDeviceQueue:^{
        readAttribute(attributeIDs[0]);
        readAttribute(attributeIDs[1]);
        readAttribute(attributeIDs[2]);
        readAttribute(attributeIDs[1]);
        readAttribute(attributeIDs[3]);
    }];

    [self waitForExpectations:@[ lastReadExpectation ] timeout:60];

    // The reads queued behind the first one went out together, and the repeated
    // read was dropped as a duplicate.
    NSArray<NSSet<NSNumber *> *> * reportsWithSecondAttribute = [reportedAttributeIDs filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(NSSet<NSNumber *> * attributeIDsInReport, NSDictionary * bindings) {
        return [attributeIDsInReport containsObject:attributeIDs[1]];
    }]];
    XCTAssertEqual(reportsWithSecondAttribute.count, 1);
    XCTAssertTrue([reportsWithSecondAttribute.firstObject containsObject:attributeIDs[2]]);
    XCTAssertTrue([reportsWithSecondAttribute.firstObject containsObject:attributeIDs[3]]);

    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:deviceID controller:controller];
    ResetCommissionee(baseDevice, queue, self, kTimeoutInSeconds);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

#pragma mark - One storage-delegate write per MTRDevice persistence round

static NSNumber * const kCoalesceDeviceID = @(17);

- (NSArray<NSDictionary<NSString *, id> *> *)coalesceAttributeReportForPaths:(NSArray<MTRAttributePath *> *)paths value:(uint64_t)value
{
    NSMutableArray * report = [NSMutableArray array];
    for (MTRAttributePath * path in paths) {
        [report addObject:@{
            MTRAttributePathKey : path,
            MTRDataKey : @ {
                MTRDataVersionKey : @(value),
                MTRTypeKey : MTRUnsignedIntegerValueType,
                MTRValueKey : @(value),
            }
        }];
    }
    return report;
}

- (MTRAttributePath *)coalescePathWithEndpoint:(uint16_t)endpoint cluster:(uint32_t)cluster
{
    return [MTRAttributePath attributePathWithEndpointID:@(endpoint) clusterID:@(cluster) attributeID:@(1)];
}

// Starts a controller (storage behavior optimization disabled, so every report
// ends in exactly one synchronous persistence round), commissions the shared
// all-clusters-app on first use, and creates a device that does not subscribe.
// Injected reports are then the only source of persistence rounds.
- (void)startCoalesceControllerWithStorage:(MTRPerControllerStorageTestsRecordingStorage *)storage
{
    __auto_type * storageBehaviorConfiguration = [MTRDeviceStorageBehaviorConfiguration configurationWithStorageBehaviorOptimizationDisabled];
    NSError * error;
    MTRPerControllerStorageTestsCertificateIssuer * certificateIssuer;
    _coalesceController = [self startControllerWithRootKeys:_coalesceRootKeys
                                            operationalKeys:_coalesceOperationalKeys
                                                   fabricID:@(456)
                                                     nodeID:@(123)
                                                    storage:storage
                                                      error:&error
                                          certificateIssuer:&certificateIssuer
                               storageBehaviorConfiguration:storageBehaviorConfiguration];
    XCTAssertNil(error);
    XCTAssertNotNil(_coalesceController);
    XCTAssertTrue([_coalesceController isRunning]);
    _coalesceStorage = storage;

    if (_coalesceDevice == nil) {
        certificateIssuer.nextNodeID = kCoalesceDeviceID;
        [self commissionWithController:_coalesceController newNodeID:kCoalesceDeviceID];
    }

    _coalesceDevice = [MTRDevice deviceWithNodeID:kCoalesceDeviceID controller:_coalesceController];
    _coalesceDelegate = [[MTRDeviceTestDelegateWithSubscriptionSetupOverride alloc] init];
    _coalesceDelegate.skipSetupSubscription = YES;
    [_coalesceDevice setDelegate:_coalesceDelegate queue:dispatch_get_main_queue()];
}

- (void)setUpCoalesceTest
{
    _coalesceRootKeys = [[MTRTestKeys alloc] init];
    _coalesceOperationalKeys = [[MTRTestKeys alloc] init];
    _coalesceDevice = nil;
    _coalesceCounter = 100;
    [self startCoalesceControllerWithStorage:[[MTRPerControllerStorageTestsRecordingStorage alloc] initWithControllerID:[NSUUID UUID]]];
    // Setup is done; from here on keep going after failures, so that the
    // commissionee always gets reset and later tests start from a clean server.
    [self setContinueAfterFailure:YES];
}

- (void)finishCoalesceTest
{
    __auto_type * baseDevice = [MTRBaseDevice deviceWithNodeID:kCoalesceDeviceID controller:_coalesceController];
    ResetCommissionee(baseDevice, dispatch_get_main_queue(), self, kTimeoutInSeconds);
    [_coalesceController shutdown];
    XCTAssertFalse([_coalesceController isRunning]);
    _coalesceDevice = nil;
    _coalesceDelegate = nil;
}

// Runs exactly one persistence round: optionally an event report (which makes
// deviceData change), then an attribute report touching the given paths.
// Returns the event number used, if any.  Waits for the round to complete and
// for the storage delegate queue to drain.
- (NSNumber *)runPersistenceRoundWithEvent:(BOOL)withEvent paths:(NSArray<MTRAttributePath *> *)paths value:(uint64_t)value
{
    NSNumber * eventNumber = nil;
    if (withEvent) {
        eventNumber = @(++_coalesceCounter);
        XCTestExpectation * eventExpectation = [self expectationWithDescription:@"Event delivered"];
        _coalesceDelegate.onEventDataReceived = ^(NSArray<NSDictionary<NSString *, id> *> * eventReport) {
            [eventExpectation fulfill];
        };
        [_coalesceDevice unitTestInjectEventReport:@[ @{
            MTREventPathKey : [MTREventPath eventPathWithEndpointID:@(1) clusterID:@(1) eventID:@(1)],
            MTREventTimeTypeKey : @(MTREventTimeTypeTimestampDate),
            MTREventTimestampDateKey : [NSDate date],
            MTREventIsHistoricalKey : @(NO),
            MTREventPriorityKey : @(MTREventPriorityInfo),
            MTREventNumberKey : eventNumber,
            MTRDataKey : @ {
                MTRTypeKey : MTRStructureValueType,
                MTRValueKey : @[],
            },
        } ]];
        [self waitForExpectations:@[ eventExpectation ] timeout:kTimeoutInSeconds];
        _coalesceDelegate.onEventDataReceived = nil;
    }

    XCTestExpectation * persistedExpectation = [self expectationWithDescription:@"Cluster data persisted"];
    _coalesceDelegate.onClusterDataPersisted = ^{
        [persistedExpectation fulfill];
    };
    [_coalesceDevice unitTestInjectAttributeReport:[self coalesceAttributeReportForPaths:paths value:value] fromSubscription:YES];
    [self waitForExpectations:@[ persistedExpectation ] timeout:kTimeoutInSeconds];
    _coalesceDelegate.onClusterDataPersisted = nil;

    // Storage-delegate writes are async on the storage queue; drain it.
    dispatch_sync(_storageQueue, ^ {});
    return eventNumber;
}

- (NSString *)coalesceDeviceDataKey
{
    return [NSString stringWithFormat:@"deviceData:0x%016llX", kCoalesceDeviceID.unsignedLongLongValue];
}

- (NSString *)coalesceClusterKeyForPath:(MTRAttributePath *)path
{
    return [_coalesceController.controllerDataStore _clusterDataKeyForNodeID:kCoalesceDeviceID endpointID:path.endpoint clusterID:path.cluster];
}

// The recorded persistence writes.  Fails clearly if none were recorded, for
// example because the storage key prefixes the recorder filters on changed.
- (NSArray<NSDictionary<NSString *, id> *> *)recordedPersistenceWriteCalls
{
    NSArray<NSDictionary<NSString *, id> *> * calls = _coalesceStorage.persistenceWriteCalls;
    XCTAssertGreaterThan(calls.count, 0u, @"no persistence writes recorded; did the deviceData/attrCache key prefixes change?");
    return calls;
}

// Brings the device past its first report, so that later rounds are steady state.
- (void)primeCoalesceDevice
{
    [self runPersistenceRoundWithEvent:YES paths:@[ [self coalescePathWithEndpoint:0 cluster:1] ] value:++_coalesceCounter];
    [_coalesceStorage resetRecordedCalls];
}

- (void)testOneReportProducesOneStorageWrite
{
    [self setUpCoalesceTest];
    [self primeCoalesceDevice];

    [self runPersistenceRoundWithEvent:YES paths:@[ [self coalescePathWithEndpoint:0 cluster:1] ] value:++_coalesceCounter];

    NSArray * calls = [self recordedPersistenceWriteCalls];
    XCTAssertEqual(calls.count, 1, @"one persistence round must be one storage-delegate write, got %@", calls);

    [self finishCoalesceTest];
}

- (void)testFiveRoundsProduceFiveStorageWrites
{
    [self setUpCoalesceTest];
    [self primeCoalesceDevice];

    const NSUInteger rounds = 5;
    for (NSUInteger i = 0; i < rounds; ++i) {
        [self runPersistenceRoundWithEvent:YES paths:@[ [self coalescePathWithEndpoint:0 cluster:1] ] value:++_coalesceCounter];
    }

    NSArray * calls = [self recordedPersistenceWriteCalls];
    XCTAssertEqual(calls.count, rounds, @"N rounds must be N storage-delegate writes (not 2N), got %@", calls);

    [self finishCoalesceTest];
}

- (void)testFirstReportForNewNodeWithIndexKeysProducesOneStorageWrite
{
    [self setUpCoalesceTest];
    // No priming: this is the first report ever for this node, so the node,
    // endpoint and cluster index keys are all new.
    [_coalesceStorage resetRecordedCalls];

    MTRAttributePath * path = [self coalescePathWithEndpoint:0 cluster:1];
    [self runPersistenceRoundWithEvent:YES paths:@[ path ] value:++_coalesceCounter];

    NSArray * calls = [self recordedPersistenceWriteCalls];
    XCTAssertEqual(calls.count, 1, @"first report (with index keys) must be one storage-delegate write, got %@", calls);

    // The index keys must have been written by then.
    __auto_type * store = _coalesceController.controllerDataStore;
    dispatch_sync(_storageQueue, ^{
        XCTAssertNotNil([store _fetchEndpointIndexForNodeID:kCoalesceDeviceID]);
        XCTAssertNotNil([store _fetchClusterIndexForNodeID:kCoalesceDeviceID endpointID:@(0)]);
    });

    [self finishCoalesceTest];
}

- (void)testSeveralChangedClustersProduceOneStorageWrite
{
    [self setUpCoalesceTest];
    [self primeCoalesceDevice];

    // Three clusters across two endpoints, two of them new (so index keys change too).
    NSArray<MTRAttributePath *> * paths = @[
        [self coalescePathWithEndpoint:0 cluster:1],
        [self coalescePathWithEndpoint:1 cluster:2],
        [self coalescePathWithEndpoint:1 cluster:3],
    ];
    [self runPersistenceRoundWithEvent:YES paths:paths value:++_coalesceCounter];

    NSArray * calls = [self recordedPersistenceWriteCalls];
    XCTAssertEqual(calls.count, 1, @"several changed clusters must be one storage-delegate write, got %@", calls);

    [self finishCoalesceTest];
}

- (void)testStorageWriteIsBulkStoreValuesWithDeviceDataAndClusterKeys
{
    [self setUpCoalesceTest];
    [self primeCoalesceDevice];

    MTRAttributePath * path = [self coalescePathWithEndpoint:0 cluster:1];
    [self runPersistenceRoundWithEvent:YES paths:@[ path ] value:++_coalesceCounter];

    NSArray<NSDictionary<NSString *, id> *> * calls = [self recordedPersistenceWriteCalls];
    XCTAssertEqual(calls.count, 1, @"got %@", calls);
    NSDictionary<NSString *, id> * call = calls.firstObject;
    XCTAssertEqualObjects(call[@"kind"], @"storeValues", @"the write must be a bulk storeValues:, got %@", calls);
    XCTAssertTrue([call[@"keys"] containsObject:[self coalesceDeviceDataKey]], @"bulk write must contain deviceData, got %@", calls);
    XCTAssertTrue([call[@"keys"] containsObject:[self coalesceClusterKeyForPath:path]], @"bulk write must contain the cluster key, got %@", calls);

    [self finishCoalesceTest];
}

- (void)testUnchangedDeviceDataWithChangedClustersProducesOneStorageWrite
{
    [self setUpCoalesceTest];
    [self primeCoalesceDevice];

    // No event report, so highestObservedEventNumber (deviceData) is unchanged.
    [self runPersistenceRoundWithEvent:NO paths:@[ [self coalescePathWithEndpoint:0 cluster:1], [self coalescePathWithEndpoint:1 cluster:2] ] value:++_coalesceCounter];

    NSArray<NSDictionary<NSString *, id> *> * calls = [self recordedPersistenceWriteCalls];
    XCTAssertEqual(calls.count, 1, @"the changed clusters must still be written, got %@", calls);

    [self finishCoalesceTest];
}

- (void)testEveryKeyReadsBackFromDelegateAfterRound
{
    [self setUpCoalesceTest];

    MTRAttributePath * path1 = [self coalescePathWithEndpoint:0 cluster:1];
    MTRAttributePath * path2 = [self coalescePathWithEndpoint:1 cluster:2];
    uint64_t value = ++_coalesceCounter;
    NSNumber * eventNumber = [self runPersistenceRoundWithEvent:YES paths:@[ path1, path2 ] value:value];

    __auto_type * storage = _coalesceStorage;
    __auto_type * controller = _coalesceController;
    dispatch_sync(_storageQueue, ^{
        id deviceData = [storage controller:controller valueForKey:[self coalesceDeviceDataKey] securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
        XCTAssertTrue([deviceData isKindOfClass:NSDictionary.class]);
        XCTAssertEqualObjects(((NSDictionary *) deviceData)[@"highestObservedEventNumber"], eventNumber);

        for (MTRAttributePath * path in @[ path1, path2 ]) {
            id clusterData = [storage controller:controller valueForKey:[self coalesceClusterKeyForPath:path] securityLevel:MTRStorageSecurityLevelSecure sharingType:MTRStorageSharingTypeNotShared];
            XCTAssertTrue([clusterData isKindOfClass:MTRDeviceClusterData.class]);
            MTRDeviceClusterData * data = clusterData;
            XCTAssertEqualObjects(data.dataVersion, @(value));
            XCTAssertEqualObjects(data.attributes[@(1)][MTRValueKey], @(value));
        }
    });

    [self finishCoalesceTest];
}

- (void)testRestartFromStorageRestoresAttributeCacheAndDeviceData
{
    [self setUpCoalesceTest];

    MTRAttributePath * path1 = [self coalescePathWithEndpoint:0 cluster:1];
    MTRAttributePath * path2 = [self coalescePathWithEndpoint:1 cluster:2];
    [self runPersistenceRoundWithEvent:YES paths:@[ path1 ] value:++_coalesceCounter];
    uint64_t value = ++_coalesceCounter;
    NSNumber * eventNumber = [self runPersistenceRoundWithEvent:YES paths:@[ path1, path2 ] value:value];

    // Restart the controller on the same storage, and get a fresh device that
    // has to load its cache from storage.
    __auto_type * storage = _coalesceStorage;
    [_coalesceController shutdown];
    XCTAssertFalse([_coalesceController isRunning]);
    [self startCoalesceControllerWithStorage:storage];

    for (MTRAttributePath * path in @[ path1, path2 ]) {
        NSDictionary * attribute = [_coalesceDevice readAttributeWithEndpointID:path.endpoint clusterID:path.cluster attributeID:path.attribute params:nil];
        XCTAssertEqualObjects(attribute[MTRValueKey], @(value), @"attribute at %@ not restored", path);
    }
    XCTAssertEqualObjects(_coalesceDevice.highestObservedEventNumber, eventNumber);

    [self finishCoalesceTest];
}

- (void)testStoreClusterDataWithEmptyClusterDataStoresDeviceData
{
    __auto_type * storage = [[MTRTestPerControllerStorageWithBulkReadWrite alloc] initWithControllerID:[NSUUID UUID]];
    NSError * error;
    MTRDeviceController * controller = [self startControllerWithRootKeys:[[MTRTestKeys alloc] init]
                                                         operationalKeys:[[MTRTestKeys alloc] init]
                                                                fabricID:@(456)
                                                                  nodeID:@(123)
                                                                 storage:storage
                                                                   error:&error];
    XCTAssertNil(error);
    XCTAssertNotNil(controller);
    XCTAssertTrue([controller isRunning]);
    // Setup is done; keep going after failures so the controller is shut down.
    [self setContinueAfterFailure:YES];

    NSNumber * nodeID = @(4001);
    NSDictionary<NSString *, id> * deviceData = @{ @"highestObservedEventNumber" : @(42) };
    __auto_type * store = (id<MTRPerControllerStorageTestsDeviceDataStoreMethods>) controller.controllerDataStore;
    if ([store respondsToSelector:@selector(storeClusterData:deviceData:forNodeID:)]) {
        [store storeClusterData:@{} deviceData:deviceData forNodeID:nodeID];
    } else {
        XCTFail(@"storeClusterData:deviceData:forNodeID: is not implemented");
    }

    // getStoredDeviceDataForNodeID runs on the storage queue, after the store.
    XCTAssertEqualObjects([controller.controllerDataStore getStoredDeviceDataForNodeID:nodeID], deviceData);

    [controller shutdown];
    XCTAssertFalse([controller isRunning]);
}

@end
