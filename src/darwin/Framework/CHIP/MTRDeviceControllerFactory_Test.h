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

#import <Foundation/Foundation.h>
#import <Matter/Matter.h>

#import "MTRDefines_Internal.h"

NS_ASSUME_NONNULL_BEGIN

// Imported by MTRDeviceControllerFactory.mm, so the compiler checks it against the implementation.
MTR_TESTABLE_DIRECT_MEMBERS
@interface MTRDeviceControllerFactory ()
+ (uint16_t)publisherSelectedMaxIntervalForMinInterval:(uint16_t)requestedMinInterval
                                    maxIntervalCeiling:(uint16_t)requestedMaxInterval;
@end

#ifdef DEBUG
// Not direct members like the class extension above, so tests can call them through this category.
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

NS_ASSUME_NONNULL_END
