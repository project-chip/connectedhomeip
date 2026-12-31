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

#import "MTRUserInvokeToken_Internal.h"

#import <os/lock.h>

@implementation MTRUserInvokeToken {
    os_unfair_lock _lock;
    NSNumber * _Nullable _timeoutMs;
    BOOL _claimed;
    BOOL _cancelled;
    BOOL _completed;
    dispatch_block_t _Nullable _cancelAction;
}

- (instancetype)initWithTimeout:(NSNumber * _Nullable)timeoutMs
{
    if (self = [super init]) {
        _lock = OS_UNFAIR_LOCK_INIT;
        _timeoutMs = [timeoutMs copy];
    }
    return self;
}

- (NSNumber * _Nullable)timeoutMs
{
    return _timeoutMs;
}

- (void)cancel
{
    dispatch_block_t cancelAction;
    os_unfair_lock_lock(&_lock);
    if (_cancelled) {
        os_unfair_lock_unlock(&_lock);
        return;
    }
    _cancelled = YES;
    cancelAction = _cancelAction;
    _cancelAction = nil;
    os_unfair_lock_unlock(&_lock);

    if (cancelAction) {
        cancelAction();
    }
}

- (BOOL)claimForInvoke
{
    os_unfair_lock_lock(&_lock);
    BOOL claimed = !_claimed;
    _claimed = YES;
    os_unfair_lock_unlock(&_lock);
    return claimed;
}

- (BOOL)isCancelled
{
    os_unfair_lock_lock(&_lock);
    BOOL cancelled = _cancelled;
    os_unfair_lock_unlock(&_lock);
    return cancelled;
}

- (void)setCancelAction:(dispatch_block_t)cancelAction
{
    os_unfair_lock_lock(&_lock);
    if (_completed) {
        os_unfair_lock_unlock(&_lock);
        return;
    }
    if (!_cancelled) {
        _cancelAction = cancelAction;
        os_unfair_lock_unlock(&_lock);
        return;
    }
    os_unfair_lock_unlock(&_lock);
    cancelAction();
}

- (void)invokeCompleted
{
    os_unfair_lock_lock(&_lock);
    _completed = YES;
    _cancelAction = nil;
    os_unfair_lock_unlock(&_lock);
}

@end
