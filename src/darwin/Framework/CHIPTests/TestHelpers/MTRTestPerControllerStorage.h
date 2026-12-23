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

NS_ASSUME_NONNULL_BEGIN

@interface MTRTestPerControllerStorage : NSObject <MTRDeviceControllerStorageDelegate>

- (instancetype)initWithControllerID:(NSUUID *)controllerID;

@property (nonatomic, readonly) NSUUID * controllerID;

- (nullable id<NSSecureCoding>)controller:(MTRDeviceController *)controller
                              valueForKey:(NSString *)key
                            securityLevel:(MTRStorageSecurityLevel)securityLevel
                              sharingType:(MTRStorageSharingType)sharingType;
- (BOOL)controller:(MTRDeviceController *)controller
        storeValue:(id<NSSecureCoding>)value
            forKey:(NSString *)key
     securityLevel:(MTRStorageSecurityLevel)securityLevel
       sharingType:(MTRStorageSharingType)sharingType;
- (BOOL)controller:(MTRDeviceController *)controller
    removeValueForKey:(NSString *)key
        securityLevel:(MTRStorageSecurityLevel)securityLevel
          sharingType:(MTRStorageSharingType)sharingType;

// For testing - direct access to the current count of keys in storage
@property (nonatomic, readonly) NSUInteger count;

// Keys passed to each delegate call, in call order, since the last resetRecordedCalls.
@property (nonatomic, readonly) NSArray<NSString *> * singleStoreKeys;
@property (nonatomic, readonly) NSArray<NSSet<NSString *> *> * bulkStoreKeys;
@property (nonatomic, readonly) NSArray<NSString *> * removedKeys;
- (void)resetRecordedCalls;

// Returning YES fails the store or bulk store of those keys without storing anything.
@property (atomic, copy, nullable) BOOL (^shouldFailStore)(NSSet<NSString *> * keys);

// Returning YES fails the remove of that key without removing it.
@property (atomic, copy, nullable) BOOL (^shouldFailRemove)(NSString * key);

// When shouldFailStore fails a bulk store, the keys this returns are stored anyway, as a delegate whose bulk store is not atomic may do.
@property (atomic, copy, nullable) NSSet<NSString *> * (^keysStoredByFailedBulkStore)(NSSet<NSString *> * keys);

// Simulates the process ending after writeCount more stores, bulk stores or removes: later ones change nothing.
- (void)terminateAfterWrites:(NSUInteger)writeCount;
- (void)resumeAfterTermination;
@end

@interface MTRTestPerControllerStorageWithBulkReadWrite : MTRTestPerControllerStorage
- (nullable NSDictionary<NSString *, id<NSSecureCoding>> *)valuesForController:(MTRDeviceController *)controller
                                                                 securityLevel:(MTRStorageSecurityLevel)securityLevel
                                                                   sharingType:(MTRStorageSharingType)sharingType;
- (BOOL)controller:(MTRDeviceController *)controller
       storeValues:(NSDictionary<NSString *, id<NSSecureCoding>> *)values
     securityLevel:(MTRStorageSecurityLevel)securityLevel
       sharingType:(MTRStorageSharingType)sharingType;

@end

NS_ASSUME_NONNULL_END
