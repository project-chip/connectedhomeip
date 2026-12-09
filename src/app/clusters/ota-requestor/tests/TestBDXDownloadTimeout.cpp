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

TEST(TestBDXDownloadTimeout, ScalesWithRoundTripTime)
{
    // 6 s round trip is allowed to take kBdxDownloadTimeoutRoundTrips times without any progress.
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Seconds16(6)), System::Clock::Seconds16(12));
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Milliseconds32(7500)), System::Clock::Seconds16(15));
}

TEST(TestBDXDownloadTimeout, ClampsToMinimum)
{
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::kZero), kBdxMinDownloadTimeout);
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Milliseconds32(100)), kBdxMinDownloadTimeout);
    EXPECT_EQ(ComputeBdxDownloadTimeout(kBdxMinDownloadTimeout / kBdxDownloadTimeoutRoundTrips), kBdxMinDownloadTimeout);
}

TEST(TestBDXDownloadTimeout, CapsOnlyTheStallAllowance)
{
    EXPECT_EQ(ComputeBdxDownloadTimeout(kBdxMaxDownloadTimeout / kBdxDownloadTimeoutRoundTrips), kBdxMaxDownloadTimeout);
    EXPECT_EQ(ComputeBdxDownloadTimeout(kBdxMaxDownloadTimeout - System::Clock::Seconds32(1)), kBdxMaxDownloadTimeout);
}

TEST(TestBDXDownloadTimeout, NeverShorterThanTheRoundTripTimeout)
{
    // A long idle peer (e.g. 360 s idle interval) needs more than the cap for its retransmissions.
    const System::Clock::Timeout longRoundTrip = System::Clock::Seconds32(407);
    EXPECT_EQ(ComputeBdxDownloadTimeout(longRoundTrip), longRoundTrip);
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Seconds32(1000)), System::Clock::Seconds32(1000));
}

TEST(TestBDXDownloadTimeout, LargeRoundTripDoesNotWrapAround)
{
    // Doubling these would overflow 32 bits, and must not wrap to a small value.
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Milliseconds32(0x80000000u)), System::Clock::Milliseconds32(0x80000000u));
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Milliseconds32(0x80000005u)), System::Clock::Milliseconds32(0x80000005u));
    EXPECT_EQ(ComputeBdxDownloadTimeout(System::Clock::Milliseconds32(UINT32_MAX)), System::Clock::Milliseconds32(UINT32_MAX));
}

TEST(TestBDXDownloadTimeout, DefaultSessionRoundTripGivesBoundedTimeout)
{
    // The expected provider processing time alone must already produce a timeout within the allowed range.
    const System::Clock::Timeout timeout = ComputeBdxDownloadTimeout(kBdxExpectedProviderProcessingTime);
    EXPECT_GE(timeout, kBdxMinDownloadTimeout);
    EXPECT_LE(timeout, kBdxMaxDownloadTimeout);
}

} // namespace
