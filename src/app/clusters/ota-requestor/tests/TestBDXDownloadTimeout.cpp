/*
 *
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

#include <app/clusters/ota-requestor/BDXDownloadTimeout.h>
#include <pw_unit_test/framework.h>

using namespace chip;

namespace {

TEST(TestBDXDownloadTimeout, NeverShorterThanTheMinimum)
{
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::kZero), kBdxMinDownloadTimeout);
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Seconds16(6)), kBdxMinDownloadTimeout);
    EXPECT_EQ(ComputeBdxDownloadTimeout(kBdxMinDownloadTimeout - System::Clock::Seconds32(1)), kBdxMinDownloadTimeout);
    EXPECT_EQ(ComputeBdxDownloadTimeout(kBdxMinDownloadTimeout), kBdxMinDownloadTimeout);
}

TEST(TestBDXDownloadTimeout, NeverShorterThanTheRoundTripTimeout)
{
    // A long idle peer (e.g. 30 s idle interval) needs more than the minimum for its retransmissions.
    EXPECT_EQ(ComputeBdxDownloadTimeout(kBdxMinDownloadTimeout + System::Clock::Seconds32(1)),
              kBdxMinDownloadTimeout + System::Clock::Seconds32(1));
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Seconds32(1000)), System::Clock::Seconds32(1000));
}

TEST(TestBDXDownloadTimeout, RoundTripBeyondTimeoutRangeSaturates)
{
    const System::Clock::Milliseconds64 maxTimeout = System::Clock::Milliseconds64(System::Clock::Timeout::max());
    EXPECT_EQ(ComputeBdxDownloadTimeout(maxTimeout), System::Clock::Timeout::max());
    EXPECT_EQ(ComputeBdxDownloadTimeout(maxTimeout + System::Clock::Milliseconds64(1)), System::Clock::Timeout::max());
    EXPECT_EQ(ComputeBdxDownloadTimeout(maxTimeout * 3), System::Clock::Timeout::max());
}

} // namespace
