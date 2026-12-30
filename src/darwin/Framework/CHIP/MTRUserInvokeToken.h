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
#import <Matter/MTRDefines.h>

NS_ASSUME_NONNULL_BEGIN

/**
 * Lets the caller of an MTRDevice command invoke limit how long the invoke may
 * wait for its turn in the device's work queue, and cancel it while it is still
 * waiting.
 *
 * The caller creates the token, passes it to
 * invokeCommandWithEndpointID:clusterID:commandID:commandFields:expectedValues:expectedValueInterval:timedInvokeTimeout:userInvokeToken:queue:completion:,
 * and keeps it to cancel the invoke later.  A token is for one invoke only.
 *
 * The token bounds the wait before the command's turn, not session setup: once
 * the command's turn has come, it runs as an invoke without a token does, and
 * neither the timeout nor cancel affects it.
 */
MTR_PROVISIONALLY_AVAILABLE
@interface MTRUserInvokeToken : NSObject

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

/**
 * @param timeoutMs  how long, in milliseconds, the invoke may wait for its turn.
 *                   An invoke whose turn has not come when this elapses
 *                   completes with MTRErrorCodeTimeout and is never sent.  If
 *                   nil, the wait is not limited.
 *
 *                   A value less than 1, or one that is not a finite number,
 *                   makes the invoke complete with MTRErrorCodeInvalidArgument
 *                   without being sent.  A value greater than UINT32_MAX is
 *                   clamped to UINT32_MAX.
 *
 *                   The time counts from the invoke call.  On a device reached
 *                   over XPC, time the invoke spends held on this side counts
 *                   against it, and the server gets what is left.
 *
 *                   On a device reached over XPC, an invoke is held until the
 *                   server says whether it supports tokens, for at most the
 *                   lesser of timeoutMs and 10 seconds.  If the server has not
 *                   said so by then, or says it does not, the invoke completes
 *                   with MTRErrorCodeInvalidState and is never sent.
 */
- (instancetype)initWithTimeout:(NSNumber * _Nullable)timeoutMs;

@property (nonatomic, readonly, copy, nullable) NSNumber * timeoutMs;

/**
 * Cancels the invoke if its turn has not come yet.  A cancelled invoke
 * completes with MTRErrorCodeCancelled and is never sent.
 *
 * Cancelling a token before passing it to an invoke makes that invoke complete
 * with MTRErrorCodeCancelled without being sent.  Cancelling after the
 * command's turn has come, or after the invoke has completed, does nothing,
 * and the invoke's completion reports its outcome.
 */
- (void)cancel;

@end

NS_ASSUME_NONNULL_END
