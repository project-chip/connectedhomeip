/**
 *    Copyright (c) 2024 Project CHIP Authors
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

#import "MTRDeviceController_XPC.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * Whether the server on the current connection supports user invoke tokens.  It is unknown from when a connection
 * is set up until the server sends a controller context.
 */
typedef NS_ENUM(NSUInteger, MTRUserInvokeTokenSupport) {
    MTRUserInvokeTokenSupportUnknown,
    MTRUserInvokeTokenSupportYes,
    MTRUserInvokeTokenSupportNo,
};

@interface MTRDeviceController_XPC (Internal)

- (id)initWithMachServiceName:(NSString *)machServiceName options:(NSXPCConnectionOptions)options;
- (void)_updateRegistrationInfo;

@property (nonatomic, readonly) MTRUserInvokeTokenSupport userInvokeTokenSupport;

/**
 * Calls the block once userInvokeTokenSupport is not MTRUserInvokeTokenSupportUnknown, right away if it already is not.
 */
- (void)whenUserInvokeTokenSupportKnown:(dispatch_block_t)block;

@end

NS_ASSUME_NONNULL_END
