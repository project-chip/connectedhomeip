/**
 *    Copyright (c) 2025 Project CHIP Authors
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

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

/// Instantiating this class will intercept any future calls that
/// allocate `CBCentralManager` objects to return mock objects instead.
/// Only one instance of this class should exist at any one time.
@interface MTRMockCB : NSObject

/// Stops mock `CBCentralManager` allocations and disables existing mocks.
/// Failure to call this method may result in leaks or other issues.
- (void)stopMocking;

/// Resets state, `on*` hooks, and mocked peripherals but does not stop mocking.
- (void)reset;

// Adds a mocked peripheral and causes any mocked `CBCentralManager`
// instances to discover this as a `CBPeripheral`, if they are scanning.
// The provided identifier becomes the `identifier` of the `CBPeripheral`.
// Services and characteristics are provided as CBMutableService with
// CBMutableCharacteristic objects. They should not be modified after
// being passed to this method.
- (void)addMockPeripheralWithIdentifier:(NSUUID *)identifier
                               services:(NSArray<CBMutableService *> *)services
                      advertisementData:(nullable NSDictionary<NSString *, id> *)advertisementData;

// Convenience version of `addMockPeripheralWithIdentifier:...` that
// specifies only services UUIDs but no other service details. Useful
// in scenarios that exercise only discovery but don't connect.
- (void)addMockPeripheralWithIdentifier:(NSUUID *)identifier
                           serviceUUIDs:(NSArray<CBUUID *> *)serviceUUIDs
                      advertisementData:(nullable NSDictionary<NSString *, id> *)advertisementData;

// Convenience version of `addMockPeripheralWithIdentifier:...` that
// advertises the relevant service with advertisement data as defined
// in the "Matter BLE Service Data payload format" section of the spec.
- (void)addMockCommissionableMatterDeviceWithIdentifier:(NSUUID *)identifier
                                               vendorID:(NSNumber *)vendorID
                                              productID:(NSNumber *)productID
                                          discriminator:(NSNumber *)discriminator;

- (void)removeMockPeripheralWithIdentifier:(NSUUID *)identifier;

// Simulates the link to a connected mocked peripheral dropping, for example because
// the device went out of range or lost power: any mocked `CBCentralManager` that is
// connected to this peripheral reports `centralManager:didDisconnectPeripheral:error:`
// with the provided error.
- (void)disconnectMockPeripheralWithIdentifier:(NSUUID *)identifier error:(nullable NSError *)error;

/// Mocked state. Defaults to CBManagerStatePoweredOn.
@property (readwrite, assign) CBManagerState state;

@property (readwrite, strong, nullable) void (^onScanForPeripheralsWithServicesOptions)
    (NSArray<CBUUID *> * _Nullable serviceUUIDs, NSDictionary<NSString *, id> * _Nullable options);

@property (readwrite, strong, nullable) void (^onStopScan)(void);

@property (readwrite, strong, nullable) BOOL (^onConnectPeripheralWithOptions)
    (CBPeripheral * peripheral, NSDictionary<NSString *, id> * _Nullable options);

@property (readwrite, strong, nullable) void (^onWriteValueForCharacteristic)
    (CBPeripheral * peripheral, NSData * value, CBMutableCharacteristic * characteristic, CBCharacteristicWriteType type);

@end

NS_ASSUME_NONNULL_END
