/*
 *
 *    Copyright (c) 2025 Project CHIP Authors
 *    All rights reserved.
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

// Stub for the real implementation in src/platform/LockTracker.cpp, which this test suite
// does not link: CommodityTariffAttrsDataMgmt.cpp and commodity-tariff-server.cpp reference
// it through CHIP's lock-tracking macros, but none of the tests in this suite exercise
// cross-thread locking. Listed in `sources`, not `test_sources`, so it is shared by every
// per-test executable instead of being defined again in each test file.
namespace chip {
namespace Platform {
namespace Internal {
void AssertChipStackLockedByCurrentThread(const char *, int) {}
} // namespace Internal
} // namespace Platform
} // namespace chip
