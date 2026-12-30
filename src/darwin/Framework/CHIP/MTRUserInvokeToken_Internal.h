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

#import <Matter/MTRUserInvokeToken.h>

NS_ASSUME_NONNULL_BEGIN

@interface MTRUserInvokeToken ()

/**
 * Marks the token as used by an invoke.  Returns NO if an invoke already used
 * it.
 */
- (BOOL)claimForInvoke;

@property (nonatomic, readonly, getter=isCancelled) BOOL cancelled;

/**
 * Sets the block that cancel calls.  If the token is already cancelled, calls
 * the block now instead.  Does nothing once invokeCompleted has been called.
 */
- (void)setCancelAction:(dispatch_block_t)cancelAction;

/**
 * Drops the cancel action, so that a token the caller keeps does not keep the
 * invoke's device or completion alive.
 */
- (void)invokeCompleted;

@end

NS_ASSUME_NONNULL_END
