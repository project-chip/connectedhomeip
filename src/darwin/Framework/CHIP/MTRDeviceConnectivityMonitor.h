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

#import "MTRDefines_Internal.h"

NS_ASSUME_NONNULL_BEGIN

typedef void (^MTRDeviceConnectivityMonitorHandler)(void);
typedef void (^MTRDeviceConnectivityMonitorAddressesHandler)(NSArray<NSString *> * addresses);

/**
 * Class that a matter dns-sd instance name, and monitors connectivity to the device.
 */
MTR_TESTABLE
@interface MTRDeviceConnectivityMonitor : NSObject
- (instancetype)initWithCompressedFabricID:(NSNumber *)compressedFabricID nodeID:(NSNumber *)nodeID;

/**
 * Any time a path becomes satisfied or route becomes viable, the registered handler will be called.
 *
 * Note: If called while already monitoring, this will update the handler and queue without
 * restarting the monitoring - existing callbacks will use the new handler.
 *
 * @return YES if monitoring started or is already running, NO if monitoring failed to start.
 */
- (BOOL)startMonitoringWithHandler:(MTRDeviceConnectivityMonitorHandler)handler queue:(dispatch_queue_t)queue;

/**
 * Watches the addresses the instance name resolves to, instead of connectivity to them. After each change the
 * handler receives every current address, as "[address%interface]:port" for IPv6 (the interface only for
 * link-local addresses) or "address:port" for IPv4. The list can be empty while records expire or the
 * service moves to another host. Resolve errors are not reported.
 *
 * If the connection to the dns-sd daemon is lost, the watch stops and stoppedHandler is called once, so the
 * caller can start a new one.
 *
 * A monitor either monitors connectivity or watches addresses; stopMonitoring stops either.
 *
 * @return YES if watching started or is already running, NO if it failed to start.
 */
- (BOOL)startWatchingAddressesWithHandler:(MTRDeviceConnectivityMonitorAddressesHandler)handler stoppedHandler:(dispatch_block_t)stoppedHandler queue:(dispatch_queue_t)queue;

/**
 * Stops the monitoring. After this method returns no more calls to the handler are queued; a call that was
 * already queued on the handler queue can still run, so a caller that replaces a monitor should ignore calls
 * from one it no longer holds.
 */
- (void)stopMonitoring;
@end

NS_ASSUME_NONNULL_END
