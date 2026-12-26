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

#import <Matter/Matter.h>
#import <XCTest/XCTest.h>

#import "MTRMetrics_Internal.h"

@interface MTRDeviceControllerDelegateBridgeTests : XCTestCase
@end

@implementation MTRDeviceControllerDelegateBridgeTests

// A failed pairing ends the setup PASE metric with the commissioner's PASE error, the same error the failed status update
// ends it with, so the metric does not depend on which of the two ends it last.
- (void)testSetupPASESessionEndErrorCode_commissionerError
{
    XCTAssertEqualObjects(MTRSetupPASESessionEndErrorCode(@(0xAC), @(0x39)), @(0x39));
}

- (void)testSetupPASESessionEndErrorCode_noCommissionerError
{
    XCTAssertEqualObjects(MTRSetupPASESessionEndErrorCode(@(0xAC), nil), @(0xAC));
}

- (void)testSetupPASESessionEndErrorCode_success
{
    XCTAssertEqualObjects(MTRSetupPASESessionEndErrorCode(@(0), @(0x39)), @(0));
}

@end
