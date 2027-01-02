/**
 *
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
#import "MTRDefines_Internal.h"
#import "MTRMetrics.h"
#include <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface MTRMetrics ()

- (instancetype)initWithCapacity:(NSUInteger)numItems;

- (void)setMetricData:(MTRMetricData * _Nullable)value forKey:(NSString *)key;

- (void)removeMetricDataForKey:(NSString *)key;

@end

/**
 * The error code that ends the setup PASE session metric for a pairing that ended with pairingErrorCode: the
 * commissioner's PASE session error when the pairing failed and the commissioner recorded one, else pairingErrorCode.
 */
MTR_EXTERN MTR_TESTABLE NSNumber * MTRSetupPASESessionEndErrorCode(NSNumber * pairingErrorCode, NSNumber * _Nullable commissionerPASEErrorCode);

NS_ASSUME_NONNULL_END
