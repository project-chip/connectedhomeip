/*
 *    Copyright (c) 2021 Project CHIP Authors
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

#include <pw_unit_test/framework.h>

#include <lib/address_resolve/AddressResolve_DefaultImpl.h>
#include <lib/core/StringBuilderAdapters.h>
#include <lib/dnssd/IPAddressSorter.h>
#include <lib/support/StringBuilder.h>
#include <lib/support/TypeTraits.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <system/RAIIMockClock.h>
#include <system/SystemLayerImpl.h>
#include <transport/raw/PeerAddress.h>

#include <functional>
#include <optional>

using namespace chip;
using namespace chip::AddressResolve;
using namespace chip::System::Clock::Literals;
using chip::Dnssd::DiscoveryContext;
using chip::Dnssd::DiscoveryFilter;
using chip::Dnssd::DiscoveryType;
using chip::Dnssd::OperationalResolveDelegate;

namespace pw {

template <>
StatusWithSize ToString<Transport::PeerAddress>(const Transport::PeerAddress & addr, pw::span<char> buffer)
{
    char buff[Transport::PeerAddress::kMaxToStringSize];
    addr.ToString(buff);
    return pw::string::Format(buffer, "IP<%s>", buff);
}

} // namespace pw

namespace {

using chip::Dnssd::IPAddressSorter::IpScore;
using chip::Dnssd::IPAddressSorter::ScoreIPAddress;

constexpr uint8_t kNumberOfAvailableSlots = CHIP_CONFIG_MDNS_RESOLVE_LOOKUP_RESULTS;

/// Get an address that should have `kUniqueLocal` (one of the lowest) priority.
///
/// Since for various tests we check filling the cache with values, we allow
/// unique address generation by varying the `idx` parameter
///
/// @param idx - a value to generate a unique IP address (in case we do not want dedups to happen)
/// @param port - port in case some tests would like to vary it. Required for PeerAddress
/// @param interfaceId - interface required for PeerAddress
Transport::PeerAddress GetAddressWithLowScore(uint16_t idx = 4, uint16_t port = CHIP_PORT,
                                              Inet::InterfaceId interfaceId = Inet::InterfaceId::Null())
{
    // Unique Local - expect score "3"
    Inet::IPAddress ipAddress;

    auto high = static_cast<uint8_t>(idx >> 8);
    auto low  = static_cast<uint8_t>(idx & 0xFF);

    StringBuilder<64> address;
    address.Add("fdff:aabb:ccdd:1::");
    if (high != 0)
    {
        address.AddFormat("%x:", high);
    }
    address.AddFormat("%x", low);

    if (!Inet::IPAddress::FromString(address.c_str(), ipAddress))
    {
        ChipLogError(NotSpecified, "!!!!!!!! IP Parse failure for %s", address.c_str());
    }
    return Transport::PeerAddress::UDP(ipAddress, port, interfaceId);
}

Transport::PeerAddress GetAddressWithMediumScore(uint16_t port                 = CHIP_PORT,
                                                 Inet::InterfaceId interfaceId = Inet::InterfaceId::Null())
{

    // Global Unicast - expect score '4'
    Inet::IPAddress ipAddress;
    if (!Inet::IPAddress::FromString("2001::aabb:ccdd:2233:4455", ipAddress))
    {
        ChipLogError(NotSpecified, "!!!!!!!! IP Parse failure");
    }
    return Transport::PeerAddress::UDP(ipAddress, port, interfaceId);
}

Transport::PeerAddress GetAddressWithHighScore(uint16_t port = CHIP_PORT, Inet::InterfaceId interfaceId = Inet::InterfaceId::Null())
{
    // LinkLocal - expect score '7'
    // Likely that the interfaceId is wrong (link local needs it),
    // however we do not expect sorter to care
    Inet::IPAddress ipAddress;
    if (!Inet::IPAddress::FromString("fe80::aabb:ccdd:2233:4455", ipAddress))
    {
        ChipLogError(NotSpecified, "!!!!!!!! IP Parse failure");
    }
    return Transport::PeerAddress::UDP(ipAddress, port, interfaceId);
}

// Keeps the default scores but never reports an address as unroutable, so that scores don't depend on the routes of
// the machine running the test.
class IgnoreRoutesScorer : public Dnssd::IPAddressSorter::IPAddressScorer
{
public:
    Inet::RouteLookupResult LookUpRouteTo(const Inet::IPAddress & address, Inet::InterfaceId interfaceId) override
    {
        return Inet::UnknownRoute{};
    }
};

class ScopedScorer
{
public:
    explicit ScopedScorer(Dnssd::IPAddressSorter::IPAddressScorer & scorer) :
        mPreviousScorer(Dnssd::IPAddressSorter::SetIPAddressScorer(&scorer))
    {}
    ~ScopedScorer() { Dnssd::IPAddressSorter::SetIPAddressScorer(mPreviousScorer); }

private:
    Dnssd::IPAddressSorter::IPAddressScorer * mPreviousScorer;
};

#if CHIP_CONFIG_MDNS_RESOLVE_LOOKUP_RESULTS >= 3

// test requires at least 3 slots: for high, medium and low
TEST(TestAddressResolveDefaultImpl, UpdateResultsDoesNotAddDuplicatesWhenFull)
{
    Impl::NodeLookupResults results;
    ASSERT_EQ(results.count, 0);

    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        ResolveResult result;
        result.address = GetAddressWithLowScore(static_cast<uint16_t>(i + 10));
        ASSERT_TRUE(results.UpdateResults(result, to_underlying(Dnssd::IPAddressSorter::IpScore::kUniqueLocal)));
    }
    ASSERT_EQ(results.count, kNumberOfAvailableSlots);

    // Adding another one should fail as there is no more room
    ResolveResult result;
    result.address = GetAddressWithLowScore(static_cast<uint16_t>(5));
    ASSERT_FALSE(results.UpdateResults(result, to_underlying(Dnssd::IPAddressSorter::IpScore::kUniqueLocal)));
    ASSERT_EQ(results.count, kNumberOfAvailableSlots);

    // however one with higher priority should work
    result.address = GetAddressWithHighScore();
    ASSERT_TRUE(results.UpdateResults(result, to_underlying(Dnssd::IPAddressSorter::IpScore::kGlobalUnicast)));
    ASSERT_EQ(results.count, kNumberOfAvailableSlots);

    // however not duplicate
    ASSERT_FALSE(results.UpdateResults(result, to_underlying(Dnssd::IPAddressSorter::IpScore::kGlobalUnicast)));
    ASSERT_EQ(results.count, kNumberOfAvailableSlots);

    // another higher priority one
    result.address = GetAddressWithMediumScore();
    ASSERT_TRUE(results.UpdateResults(result, to_underlying(Dnssd::IPAddressSorter::IpScore::kLinkLocal)));
    ASSERT_EQ(results.count, kNumberOfAvailableSlots);

    // however not duplicate
    ASSERT_FALSE(results.UpdateResults(result, to_underlying(Dnssd::IPAddressSorter::IpScore::kLinkLocal)));
    ASSERT_EQ(results.count, kNumberOfAvailableSlots);
}

// test requires at least 3 slots: for high, medium and low
TEST(TestAddressResolveDefaultImpl, UpdateResultsDoesNotAddDuplicates)
{
    static_assert(Impl::kNodeLookupResultsLen >= 3, "Test uses 3 address slots");

    Impl::NodeLookupResults results;
    ASSERT_EQ(results.count, 0);

    // The order below is VERY explicit to test both before and after inserts
    //   - low first
    //   - high (to be before low)
    //   - medium (to be after high, even though before low)

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore();

    ResolveResult mediumResult;
    mediumResult.address = GetAddressWithMediumScore();

    ResolveResult highResult;
    highResult.address = GetAddressWithHighScore();

    results.UpdateResults(lowResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kUniqueLocal));
    ASSERT_EQ(results.count, 1);

    // same address again. we should not actually insert it!
    results.UpdateResults(lowResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kUniqueLocal));
    ASSERT_EQ(results.count, 1);

    // we CAN insert a different one
    results.UpdateResults(highResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kGlobalUnicast));
    ASSERT_EQ(results.count, 2);

    // extra insertions of the same address should NOT make a difference
    results.UpdateResults(lowResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kUniqueLocal));
    ASSERT_EQ(results.count, 2);
    results.UpdateResults(highResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kGlobalUnicast));
    ASSERT_EQ(results.count, 2);

    // we CAN insert a different one
    results.UpdateResults(mediumResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kLinkLocal));
    ASSERT_EQ(results.count, 3);

    // re-insertin any of these should not make a difference
    results.UpdateResults(lowResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kUniqueLocal));
    ASSERT_EQ(results.count, 3);
    results.UpdateResults(highResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kGlobalUnicast));
    ASSERT_EQ(results.count, 3);
    results.UpdateResults(mediumResult, to_underlying(Dnssd::IPAddressSorter::IpScore::kLinkLocal));
    ASSERT_EQ(results.count, 3);
}

// test requires at least 2 slots
TEST(TestAddressResolveDefaultImpl, UpdateResultsOrdersByTheScoresItWasGiven)
{
    Impl::NodeLookupResults results;

    // ScoreIPAddress() would give this link-local address kLinkLocal, the highest score.
    ResolveResult linkLocalResult;
    linkLocalResult.address = GetAddressWithHighScore();
    ASSERT_TRUE(results.UpdateResults(linkLocalResult, to_underlying(IpScore::kUniqueLocal)));

    ResolveResult uniqueLocalResult;
    uniqueLocalResult.address = GetAddressWithLowScore();
    ASSERT_TRUE(results.UpdateResults(uniqueLocalResult, to_underlying(IpScore::kGlobalUnicast)));

    // kGlobalUnicast is higher than kUniqueLocal, so the second entry comes first.
    EXPECT_EQ(results.ConsumeResult().address, uniqueLocalResult.address);
    EXPECT_EQ(results.ConsumeResult().address, linkLocalResult.address);
}

// test requires at least 3 slots
TEST(TestAddressResolveDefaultImpl, UpdateResultsMovesUpADuplicateWithAHigherScore)
{
    Impl::NodeLookupResults results;

    ResolveResult movedResult;
    movedResult.address = GetAddressWithLowScore(1);
    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore(2);
    ResolveResult mediumResult;
    mediumResult.address = GetAddressWithMediumScore();

    ASSERT_TRUE(results.UpdateResults(movedResult, to_underlying(IpScore::kUniqueLocal)));
    ASSERT_TRUE(results.UpdateResults(lowResult, to_underlying(IpScore::kUniqueLocal)));
    ASSERT_TRUE(results.UpdateResults(mediumResult, to_underlying(IpScore::kGlobalUnicast)));

    // The address scores higher when it arrives again, e.g. because the host gained an address with its prefix.
    ASSERT_TRUE(results.UpdateResults(movedResult, to_underlying(IpScore::kUniqueLocalWithSharedPrefix)));

    ASSERT_EQ(results.count, 3);
    EXPECT_EQ(results.ConsumeResult().address, movedResult.address);
    EXPECT_EQ(results.ConsumeResult().address, mediumResult.address);
    EXPECT_EQ(results.ConsumeResult().address, lowResult.address);
}

// test requires at least 3 slots
TEST(TestAddressResolveDefaultImpl, UpdateResultsKeepsEveryOtherResultWhenADuplicateMovesUp)
{
    Impl::NodeLookupResults results;

    ResolveResult result;
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        result.address = GetAddressWithLowScore(static_cast<uint16_t>(i + 10));
        ASSERT_TRUE(results.UpdateResults(result, to_underlying(IpScore::kUniqueLocal)));
    }

    // Not the last entry, which inserting into a full list drops.
    constexpr uint16_t kMovedIndex = kNumberOfAvailableSlots - 2;
    result.address                 = GetAddressWithLowScore(kMovedIndex + 10);
    ASSERT_TRUE(results.UpdateResults(result, to_underlying(IpScore::kGlobalUnicast)));

    ASSERT_EQ(results.count, kNumberOfAvailableSlots);
    EXPECT_EQ(results.ConsumeResult().address, result.address);
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        if (i != kMovedIndex)
        {
            EXPECT_EQ(results.ConsumeResult().address, GetAddressWithLowScore(static_cast<uint16_t>(i + 10)));
        }
    }
}

// test requires at least 2 slots
TEST(TestAddressResolveDefaultImpl, UpdateResultsKeepsTheHigherScoreOfADuplicate)
{
    Impl::NodeLookupResults results;

    ResolveResult mediumResult;
    mediumResult.address = GetAddressWithMediumScore();
    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore();

    ASSERT_TRUE(results.UpdateResults(mediumResult, to_underlying(IpScore::kGlobalUnicast)));
    ASSERT_TRUE(results.UpdateResults(lowResult, to_underlying(IpScore::kUniqueLocal)));
    EXPECT_FALSE(results.UpdateResults(mediumResult, to_underlying(IpScore::kIpv4)));

    ASSERT_EQ(results.count, 2);
    EXPECT_EQ(results.ConsumeResult().address, mediumResult.address);
    EXPECT_EQ(results.ConsumeResult().address, lowResult.address);
}

// test requires at least 2 slots
TEST(TestAddressResolveDefaultImpl, LookupResultOrdersResultsByTheInstalledScorer)
{
    // The default scoring puts link-local addresses first.
    class UniqueLocalFirstScorer : public Dnssd::IPAddressSorter::IPAddressScorer
    {
    public:
        Dnssd::IPAddressSorter::Score ScoreIPAddress(const Inet::IPAddress & address, Inet::InterfaceId interfaceId) override
        {
            return address.IsIPv6ULA() ? 2 : 1;
        }
    };
    UniqueLocalFirstScorer scorer;

    ResolveResult linkLocalResult;
    linkLocalResult.address = GetAddressWithHighScore();
    ResolveResult uniqueLocalResult;
    uniqueLocalResult.address = GetAddressWithLowScore();

    AddressResolve::NodeLookupHandle handle;
    handle.ResetForLookup(System::SystemClock().GetMonotonicTimestamp(), NodeLookupRequest(chip::PeerId(1, 2)));

    Dnssd::IPAddressSorter::IPAddressScorer * previousScorer = Dnssd::IPAddressSorter::SetIPAddressScorer(&scorer);
    handle.LookupResult(linkLocalResult);
    handle.LookupResult(uniqueLocalResult);
    Dnssd::IPAddressSorter::SetIPAddressScorer(previousScorer);

    EXPECT_EQ(handle.TakeLookupResult().address, uniqueLocalResult.address);
    EXPECT_EQ(handle.TakeLookupResult().address, linkLocalResult.address);
}

#endif

TEST(TestAddressResolveDefaultImpl, TestLookupResult)
{
    IgnoreRoutesScorer scorer;
    ScopedScorer scopedScorer(scorer);

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(1));

    ResolveResult mediumResult;
    mediumResult.address = GetAddressWithMediumScore();

    ResolveResult highResult;
    highResult.address = GetAddressWithHighScore();

    // Ensure test expectations regarding ordering is matched

    Dnssd::IPAddressSorter::Score lowScore    = ScoreIPAddress(lowResult.address.GetIPAddress(), Inet::InterfaceId::Null());
    Dnssd::IPAddressSorter::Score mediumScore = ScoreIPAddress(mediumResult.address.GetIPAddress(), Inet::InterfaceId::Null());
    Dnssd::IPAddressSorter::Score highScore   = ScoreIPAddress(highResult.address.GetIPAddress(), Inet::InterfaceId::Null());

    EXPECT_LT(lowScore, mediumScore);
    EXPECT_LT(mediumScore, highScore);

    ResolveResult outResult;

    AddressResolve::NodeLookupHandle handle;

    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));
    handle.ResetForLookup(now, request);

    // Check that no result exists.
    EXPECT_FALSE(handle.HasLookupResult());

    // Fill a single slot.
    handle.LookupResult(lowResult);

    // Check that a result exists.
    EXPECT_TRUE(handle.HasLookupResult());

    // Check that the result match what has been inserted.
    outResult = handle.TakeLookupResult();
    EXPECT_EQ(lowResult.address, outResult.address);

    // Check that the result has been consumed properly
    EXPECT_FALSE(handle.HasLookupResult());

    handle.ResetForLookup(now, request);

    // Fill all the possible slots.
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        // Set up UNIQUE addresses to not apply dedup here
        lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(i + 10));
        handle.LookupResult(lowResult);
    }

    // Read back all results and validate that they match the input.
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        EXPECT_TRUE(handle.HasLookupResult());
        outResult = handle.TakeLookupResult();
        EXPECT_EQ(GetAddressWithLowScore(static_cast<uint16_t>(i + 10)), outResult.address);
    }

    // Check that the results has been consumed properly.
    EXPECT_FALSE(handle.HasLookupResult());

    handle.ResetForLookup(now, request);

    // Fill all the possible slots by giving it 2 times more results than the available slots.
    for (auto i = 0; i < kNumberOfAvailableSlots * 2; i++)
    {
        lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(i + 1000));
        handle.LookupResult(lowResult);
    }

    // Read back all results and validate that they match the input.
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        EXPECT_TRUE(handle.HasLookupResult());
        outResult = handle.TakeLookupResult();
        EXPECT_EQ(GetAddressWithLowScore(static_cast<uint16_t>(i + 1000)), outResult.address);
    }

    // Check that the results has been consumed properly.
    EXPECT_FALSE(handle.HasLookupResult());

    handle.ResetForLookup(now, request);

    // Fill all the possible slots.
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        handle.LookupResult(lowResult);
    }

    // Add a result with a medium score and ensure it sits at the top.
    handle.LookupResult(mediumResult);
    EXPECT_TRUE(handle.HasLookupResult());
    outResult = handle.TakeLookupResult();
    EXPECT_EQ(mediumResult.address, outResult.address);

    handle.ResetForLookup(now, request);

    // Fill all the possible slots.
    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(i + 10));
        handle.LookupResult(lowResult);
    }

    // Add a result with a medium score and a result with a high score and ensure the result with the high score comes first.
    handle.LookupResult(mediumResult);
    handle.LookupResult(highResult);
    EXPECT_TRUE(handle.HasLookupResult());
    outResult = handle.TakeLookupResult();
    EXPECT_EQ(highResult.address, outResult.address);

    if (kNumberOfAvailableSlots > 1)
    {
        // Ensure the second result is the medium result.
        EXPECT_TRUE(handle.HasLookupResult());
        outResult = handle.TakeLookupResult();
        EXPECT_EQ(mediumResult.address, outResult.address);
    }

    if (kNumberOfAvailableSlots > 2)
    {
        // Ensure that all the other results are low results.
        for (auto i = 2; i < kNumberOfAvailableSlots; i++)
        {
            EXPECT_TRUE(handle.HasLookupResult());
            outResult = handle.TakeLookupResult();
            // - 2 because we start from 2 at the top for the high and medium slots
            EXPECT_EQ(GetAddressWithLowScore(static_cast<uint16_t>(i + 10 - 2)), outResult.address);
        }
    }

    // Check that the results has been consumed properly.
    EXPECT_FALSE(handle.HasLookupResult());
}

TEST(TestAddressResolveDefaultImpl, TestNextActionKeepSearchingByReturingRemainingTimeouts)
{
    AddressResolve::NodeLookupHandle handle;

    System::Clock::Internal::RAIIMockClock clock;

    /// now = 0
    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    // let's wait 50ms to ensure that the min lookup time is not yet reached
    clock.AdvanceMonotonic(50_ms64);

    // now = 50ms
    now = clock.GetMonotonicTimestamp();

    // timeout should be 50ms, as we are still waiting for the min lookup time
    EXPECT_EQ(handle.NextEventTimeout(now), request.GetMinLookupTime() - 50_ms64);

    // advancing time by another 60ms we reach 110ms after request start
    clock.AdvanceMonotonic(60_ms64);

    // still no results, then timeout should be 90ms, since 110ms have gone by and max lookup time is 200ms
    now = clock.GetMonotonicTimestamp();

    EXPECT_EQ(handle.NextEventTimeout(now), request.GetMaxLookupTime() - 110_ms64);
}

TEST(TestAddressResolveDefaultImpl, TestNextActionConsumesTimeoutWhenResultsAreFound)
{
    AddressResolve::NodeLookupHandle handle;

    System::Clock::Internal::RAIIMockClock clock;

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(1));

    /// now = 0
    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    // fill in single result
    handle.LookupResult(lowResult);

    // let's move time to the middle of the range [minlookuptime, maxlookuptime]
    clock.AdvanceMonotonic(150_ms64);

    // now = 150ms
    now = clock.GetMonotonicTimestamp();

    // timeout should be consumed now, as we have a result
    EXPECT_EQ(handle.NextEventTimeout(now), 0_ms64);
}

TEST(TestAddressResolveDefaultImpl, TestTimeoutGetsClearedWhenResultsAreNotFoundAndMaxLookupTimeIsSurpassed)
{
    AddressResolve::NodeLookupHandle handle;

    System::Clock::Internal::RAIIMockClock clock;

    /// now = 0
    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    // let's move time passed the end of the range [minlookuptime, maxlookuptime]
    clock.AdvanceMonotonic(250_ms64);

    // now = 250ms
    now = clock.GetMonotonicTimestamp();

    // timeout should be cleared
    EXPECT_EQ(handle.NextEventTimeout(now), 0_ms64);
}

TEST(TestAddressResolveDefaultImpl, TestKeepsSearchingWhenConsumedTImeIsLessThanMinLookupTime)
{
    AddressResolve::NodeLookupHandle handle;

    System::Clock::Internal::RAIIMockClock clock;

    /// now = 0
    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    // let's move time to a point before the min lookup time
    clock.AdvanceMonotonic(50_ms64);

    // now = 50ms
    now = clock.GetMonotonicTimestamp();

    // should keep searching
    EXPECT_EQ(handle.NextAction(now).Type(), chip::AddressResolve::Impl::NodeLookupResult::kKeepSearching);
}

TEST(TestAddressResolveDefaultImpl, TestReturnsFoundResultAfterMinLookupTimeIsReached)
{
    AddressResolve::NodeLookupHandle handle;

    System::Clock::Internal::RAIIMockClock clock;

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(1));

    /// now = 0
    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    handle.LookupResult(lowResult);

    // let's move time to a point after the min lookup time
    clock.AdvanceMonotonic(150_ms64);

    // now = 150ms
    now = clock.GetMonotonicTimestamp();

    auto action = handle.NextAction(now);
    // should inform success in searching
    EXPECT_EQ(action.Type(), chip::AddressResolve::Impl::NodeLookupResult::kLookupSuccess);
    // and return the result
    EXPECT_EQ(action.ResolveResult().address, lowResult.address);
}

TEST(TestAddressResolveDefaultImpl, TestGivesUpAfterMaxLookupTimeIsReachedWithoutResults)
{
    AddressResolve::NodeLookupHandle handle;

    System::Clock::Internal::RAIIMockClock clock;

    /// now = 0
    auto now     = System::SystemClock().GetMonotonicTimestamp();
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    // let's move time to a point after the max lookup time
    clock.AdvanceMonotonic(250_ms64);

    // now = 250ms
    now = clock.GetMonotonicTimestamp();

    auto action = handle.NextAction(now);
    // should inform error in searching
    EXPECT_EQ(action.Type(), chip::AddressResolve::Impl::NodeLookupResult::kLookupError);
    // and report timeout error
    EXPECT_EQ(action.ErrorResult(), CHIP_ERROR_TIMEOUT);
}

class MockResolver : public chip::Dnssd::Resolver
{
public:
    CHIP_ERROR Init(chip::Inet::EndPointManager<chip::Inet::UDPEndPoint> * udpEndPointManager) override { return InitStatus; }
    bool IsInitialized() override { return true; }
    void Shutdown() override {}
    void SetOperationalDelegate(OperationalResolveDelegate * delegate) override {}
    CHIP_ERROR ResolveNodeId(const PeerId & peerId) override
    {
        ResolveNodeIdCalls++;
        if (ResolveNodeIdCalls == FailResolveNodeIdOnCall)
        {
            return CHIP_ERROR_NO_MEMORY;
        }
        if (ResolveNodeIdStatus == CHIP_NO_ERROR)
        {
            SuccessfulResolveNodeIdCalls++;
        }
        return ResolveNodeIdStatus;
    }
    void NodeIdResolutionNoLongerNeeded(const PeerId & peerId) override { NoLongerNeededCalls++; }
    CHIP_ERROR StartDiscovery(DiscoveryType type, DiscoveryFilter filter, DiscoveryContext &) override
    {
        if (DiscoveryType::kCommissionerNode == type)
            return DiscoverCommissionersStatus;
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }
    CHIP_ERROR StopDiscovery(DiscoveryContext &) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR ReconfirmRecord(const char * hostname, Inet::IPAddress address, Inet::InterfaceId interfaceId) override
    {
        return CHIP_ERROR_NOT_IMPLEMENTED;
    }

    CHIP_ERROR InitStatus                  = CHIP_NO_ERROR;
    CHIP_ERROR ResolveNodeIdStatus         = CHIP_NO_ERROR;
    CHIP_ERROR DiscoverCommissionersStatus = CHIP_NO_ERROR;
    int ResolveNodeIdCalls                 = 0;
    int NoLongerNeededCalls                = 0;
    int SuccessfulResolveNodeIdCalls       = 0;
    int FailResolveNodeIdOnCall            = 0; // 1-based call number that fails; 0 never fails
};

class TestAddressResolveDefaultImplWithSystemLayer : public ::testing::Test
{
public:
    void SetUp()
    {
        EXPECT_SUCCESS(mSystemLayer.Init());
        mPreviousResolver = &chip::Dnssd::Resolver::Instance();
        chip::Dnssd::Resolver::SetInstance(mockResolver);
    }

    void TearDown()
    {
        chip::Dnssd::Resolver::SetInstance(*mPreviousResolver);
        mSystemLayer.Shutdown();
    }

    class MockSystemLayer : public chip::System::LayerImpl
    {
    public:
        // NOLINTNEXTLINE(bugprone-derived-method-shadowing-base-method)
        CriticalFailure StartTimer(System::Clock::Timeout aDelay, System::TimerCompleteCallback aComplete,
                                   void * aAppState) override
        {
            return mStartTimerCallback ? mStartTimerCallback.value()(aDelay, aComplete, aAppState) : CHIP_NO_ERROR;
        }
        // NOLINTNEXTLINE(bugprone-derived-method-shadowing-base-method)
        CriticalFailure ScheduleWork(System::TimerCompleteCallback aComplete, void * aAppState) override
        {
            return mScheduleWorkCallback ? mScheduleWorkCallback.value()(aComplete, aAppState) : CHIP_NO_ERROR;
        }

        std::optional<std::function<CHIP_ERROR(System::Clock::Timeout, System::TimerCompleteCallback, void *)>> mStartTimerCallback;
        std::optional<std::function<CHIP_ERROR(System::TimerCompleteCallback, void *)>> mScheduleWorkCallback;
    };

    MockSystemLayer mSystemLayer;
    MockResolver mockResolver;
    chip::Dnssd::Resolver * mPreviousResolver = nullptr;
};

class TestAddressResolveDefaultImplWithSystemLayerAndNodeListener : public TestAddressResolveDefaultImplWithSystemLayer
{
public:
    void SetUp() override { TestAddressResolveDefaultImplWithSystemLayer::SetUp(); }

    void TearDown() override { TestAddressResolveDefaultImplWithSystemLayer::TearDown(); }
    /// @brief TestNodeListener is an inner class for fixture and also a mock implementation of the NodeListener interface
    /// that allows for testing the address resolution process by providing
    /// customizable callbacks for when a node address is resolved or when resolution fails.
    class TestNodeListener : public chip::AddressResolve::NodeListener
    {
    public:
        using OnNodeAddressResolvedCallback =
            std::function<void(const chip::PeerId &, const chip::AddressResolve::ResolveResult &)>;
        using OnNodeAddressResolutionFailedCallback = std::function<void(const chip::PeerId &, CHIP_ERROR)>;

        /// @brief  Sets the callback to be called when a node address is resolved. Acts as a customization point for tests.
        /// @param callback OnNodeAddressResolvedCallback
        void SetOnNodeAddressResolved(OnNodeAddressResolvedCallback callback) { mOnNodeAddressResolved = std::move(callback); }

        /// @brief Sets the callback to be called when a node address resolution fails. Acts as a customization point for tests.
        /// @param callback OnNodeAddressResolutionFailedCallback
        void SetOnNodeAddressResolutionFailed(OnNodeAddressResolutionFailedCallback callback)
        {
            mOnNodeAddressResolutionFailed = std::move(callback);
        }

        /// @brief  Called when a node address is resolved. Dispatches handling to the injected callback if set.
        void OnNodeAddressResolved(const PeerId & peerId, const ResolveResult & result) override
        {
            if (mOnNodeAddressResolved)
            {
                mOnNodeAddressResolved.value()(peerId, result);
            }
        };

        /// @brief Called when a node address resolution fails. Dispatches handling to the injected callback if set.
        void OnNodeAddressResolutionFailed(const PeerId & peerId, CHIP_ERROR reason) override
        {
            if (mOnNodeAddressResolutionFailed)
            {
                mOnNodeAddressResolutionFailed.value()(peerId, reason);
            }
        };

    private:
        std::optional<OnNodeAddressResolvedCallback> mOnNodeAddressResolved{ std::nullopt };
        std::optional<OnNodeAddressResolutionFailedCallback> mOnNodeAddressResolutionFailed{ std::nullopt };
    };

    TestNodeListener mNodeListener;
    MockResolver mMockResolver;
};

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, TriesNextResultAndCallsResolvedAddressListener)
{
    chip::AddressResolve::Impl::Resolver resolver;
    auto r = resolver.Init(&mSystemLayer);

    ASSERT_EQ(r, CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    AddressResolve::NodeLookupHandle handle;
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(1));

    /// now = 0
    auto now = System::SystemClock().GetMonotonicTimestamp();

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    // fill in single result
    handle.LookupResult(lowResult);

    // move time to a point after the min lookup time
    clock.AdvanceMonotonic(150_ms64);

    chip::PeerId expectedPeerId;
    chip::AddressResolve::ResolveResult expectedResult;

    // set up a success lookup listener
    mNodeListener.SetOnNodeAddressResolved(
        [&expectedPeerId, &expectedResult](const chip::PeerId & peerId, const chip::AddressResolve::ResolveResult & result) {
            expectedPeerId = peerId;
            expectedResult = result;
        });

    handle.SetListener(&mNodeListener);

    r = resolver.TryNextResult(handle);

    ASSERT_EQ(r, CHIP_NO_ERROR);
    ASSERT_EQ(expectedPeerId.GetNodeId(), NodeId{ 2 });
    ASSERT_EQ(expectedResult.address, GetAddressWithLowScore(static_cast<uint16_t>(1)));
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, CancellingLookupCallsOnNodeAddressResolutionFailed)
{
    chip::AddressResolve::Impl::Resolver resolver;
    auto r = resolver.Init(&mSystemLayer);

    ASSERT_EQ(r, CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    AddressResolve::NodeLookupHandle handle;
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(1));

    /// now = 0
    auto now = System::SystemClock().GetMonotonicTimestamp();

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    handle.ResetForLookup(now, request);

    for (auto i = 0; i < kNumberOfAvailableSlots; i++)
    {
        // Set up UNIQUE addresses
        lowResult.address = GetAddressWithLowScore(static_cast<uint16_t>(i + 10));
        handle.LookupResult(lowResult);
    }

    // push some NodeLookup handle into Resolver's internal list
    EXPECT_SUCCESS(resolver.LookupNode(request, handle));

    // set up a failure listener
    CHIP_ERROR expectedError = CHIP_NO_ERROR;
    mNodeListener.SetOnNodeAddressResolutionFailed(
        [&expectedError](const chip::PeerId & peerId, CHIP_ERROR reason) { expectedError = reason; });

    handle.SetListener(&mNodeListener);

    // cancel the lookup
    r = resolver.CancelLookup(handle, Resolver::FailureCallback::Call);

    EXPECT_EQ(r, CHIP_NO_ERROR);
    EXPECT_EQ(expectedError, CHIP_ERROR_CANCELLED);
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, LooksUpFailsAndCallsFailureListenerWhenSystemStartTimerFails)
{
    chip::AddressResolve::Impl::Resolver resolver;
    auto r = resolver.Init(&mSystemLayer);

    ASSERT_EQ(r, CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    AddressResolve::NodeLookupHandle handle;
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    CHIP_ERROR expectedError = CHIP_NO_ERROR;
    mNodeListener.SetOnNodeAddressResolutionFailed(
        [&expectedError](const chip::PeerId & peerId, CHIP_ERROR reason) { expectedError = reason; });

    handle.SetListener(&mNodeListener);

    CHIP_ERROR expectedTimerError    = CHIP_NO_ERROR;
    mSystemLayer.mStartTimerCallback = [&expectedTimerError](auto, auto, auto *) {
        // Simulate failure in starting the timer
        expectedTimerError = CHIP_ERROR_CANCELLED;
        return expectedTimerError;
    };

    r = resolver.LookupNode(request, handle);

    EXPECT_EQ(r, CHIP_NO_ERROR);
    EXPECT_EQ(expectedError, CHIP_ERROR_CANCELLED);
    EXPECT_EQ(expectedTimerError, CHIP_ERROR_CANCELLED);
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener,
       CallsSuccessAndFailureListenersWhenAppropriateLookupResultsAreFound)
{
    chip::AddressResolve::Impl::Resolver resolver;
    auto r = resolver.Init(&mSystemLayer);

    ASSERT_EQ(r, CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    AddressResolve::NodeLookupHandle successfulHandle;
    auto successfulRequest = NodeLookupRequest(chip::PeerId(1, 2));

    successfulRequest.SetMinLookupTime(100_ms32);
    successfulRequest.SetMaxLookupTime(200_ms32);

    AddressResolve::NodeLookupHandle failedHandle;
    auto failedRequest = NodeLookupRequest(chip::PeerId(1, 3));

    failedRequest.SetMinLookupTime(50_ms32);
    failedRequest.SetMaxLookupTime(100_ms32);

    r = resolver.LookupNode(successfulRequest, successfulHandle);
    EXPECT_EQ(r, CHIP_NO_ERROR);

    r = resolver.LookupNode(failedRequest, failedHandle);
    EXPECT_EQ(r, CHIP_NO_ERROR);

    clock.AdvanceMonotonic(150_ms64);

    chip::PeerId expectedPeerId;
    chip::AddressResolve::ResolveResult expectedResult;
    // set up a success lookup listener
    mNodeListener.SetOnNodeAddressResolved(
        [&expectedPeerId, &expectedResult](const chip::PeerId & peerId, const chip::AddressResolve::ResolveResult & result) {
            expectedPeerId = peerId;
            expectedResult = result;
        });

    CHIP_ERROR expectedError = CHIP_NO_ERROR;
    chip::PeerId expectedFailedPeerId;
    // set up a failed lookup listener
    mNodeListener.SetOnNodeAddressResolutionFailed(
        [&expectedFailedPeerId, &expectedError](const chip::PeerId & peerId, CHIP_ERROR reason) {
            expectedFailedPeerId = peerId;
            expectedError        = reason;
        });

    successfulHandle.SetListener(&mNodeListener);
    failedHandle.SetListener(&mNodeListener);

    ResolveResult lowResult;
    lowResult.address = GetAddressWithLowScore();

    Dnssd::ResolvedNodeData resolvedData;
    resolvedData.resolutionData.numIPs       = 1;
    resolvedData.resolutionData.ipAddress[0] = lowResult.address.GetIPAddress();
    resolvedData.resolutionData.interfaceId  = lowResult.address.GetInterface();
    resolvedData.resolutionData.port         = lowResult.address.GetPort();
    resolvedData.operationalData.peerId      = successfulRequest.GetPeerId();

    resolver.OnOperationalNodeResolved(resolvedData);                                          // successful resolution
    resolver.OnOperationalNodeResolutionFailed(failedRequest.GetPeerId(), CHIP_ERROR_TIMEOUT); // failed resolution

    EXPECT_EQ(expectedPeerId.GetNodeId(), NodeId{ 2 });
    EXPECT_EQ(expectedResult.address, GetAddressWithLowScore());
    EXPECT_EQ(expectedFailedPeerId.GetNodeId(), NodeId{ 3 });
    EXPECT_EQ(expectedError, CHIP_ERROR_TIMEOUT);
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, ResolverShutsDownAndClearsAllPendingLookups)
{
    chip::AddressResolve::Impl::Resolver resolver;
    auto r = resolver.Init(&mSystemLayer);

    ASSERT_EQ(r, CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    AddressResolve::NodeLookupHandle handle;
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    request.SetMinLookupTime(100_ms32);
    request.SetMaxLookupTime(200_ms32);

    r = resolver.LookupNode(request, handle);
    EXPECT_EQ(r, CHIP_NO_ERROR);

    CHIP_ERROR expectedError = CHIP_NO_ERROR;
    mNodeListener.SetOnNodeAddressResolutionFailed(
        [&expectedError](const chip::PeerId & peerId, CHIP_ERROR reason) { expectedError = reason; });

    handle.SetListener(&mNodeListener);

    // Shutdown the resolver
    resolver.Shutdown();

    EXPECT_EQ(expectedError, CHIP_ERROR_SHUT_DOWN);
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, RestartsTheDnssdResolveOnceWhenNoAddressHasArrived)
{
    chip::AddressResolve::Impl::Resolver resolver;
    ASSERT_EQ(resolver.Init(&mSystemLayer), CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    System::TimerCompleteCallback timerCallback = nullptr;
    void * timerContext                         = nullptr;
    mSystemLayer.mStartTimerCallback            = [&timerCallback, &timerContext](auto, System::TimerCompleteCallback complete,
                                                                       void * context) {
        timerCallback = complete;
        timerContext  = context;
        return CHIP_NO_ERROR;
    };

    CHIP_ERROR failure = CHIP_NO_ERROR;
    mNodeListener.SetOnNodeAddressResolutionFailed([&failure](const chip::PeerId &, CHIP_ERROR reason) { failure = reason; });

    AddressResolve::NodeLookupHandle handle;
    handle.SetListener(&mNodeListener);
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    ASSERT_EQ(resolver.LookupNode(request, handle), CHIP_NO_ERROR);
    ASSERT_TRUE(timerCallback != nullptr);
    EXPECT_EQ(mockResolver.ResolveNodeIdCalls, 1);

    // Halfway to the maximum lookup time, with no address reported, the resolve is started again.
    clock.AdvanceMonotonic(System::Clock::Milliseconds64(request.GetMaxLookupTime().count() / 2));
    timerCallback(&mSystemLayer, timerContext);

    EXPECT_EQ(mockResolver.NoLongerNeededCalls, 1);
    EXPECT_EQ(mockResolver.ResolveNodeIdCalls, 2);
    EXPECT_EQ(failure, CHIP_NO_ERROR);

    // It is restarted only once.
    clock.AdvanceMonotonic(System::Clock::Milliseconds64(request.GetMaxLookupTime().count() / 4));
    timerCallback(&mSystemLayer, timerContext);

    EXPECT_EQ(mockResolver.ResolveNodeIdCalls, 2);
    EXPECT_EQ(failure, CHIP_NO_ERROR);

    // The lookup still ends with a timeout at the maximum lookup time.
    clock.AdvanceMonotonic(System::Clock::Milliseconds64(request.GetMaxLookupTime().count() / 4));
    timerCallback(&mSystemLayer, timerContext);

    EXPECT_EQ(failure, CHIP_ERROR_TIMEOUT);
    EXPECT_EQ(mockResolver.ResolveNodeIdCalls, 2);
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, ArmsTheTimerForTheResolveRestartBeforeTheMaximumLookupTime)
{
    chip::AddressResolve::Impl::Resolver resolver;
    ASSERT_EQ(resolver.Init(&mSystemLayer), CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    System::Clock::Timeout lastDelay            = System::Clock::Timeout::zero();
    System::TimerCompleteCallback timerCallback = nullptr;
    void * timerContext                         = nullptr;
    mSystemLayer.mStartTimerCallback            = [&lastDelay, &timerCallback, &timerContext](
                                           System::Clock::Timeout delay, System::TimerCompleteCallback complete, void * context) {
        lastDelay     = delay;
        timerCallback = complete;
        timerContext  = context;
        return CHIP_NO_ERROR;
    };

    AddressResolve::NodeLookupHandle handle;
    handle.SetListener(&mNodeListener);
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    ASSERT_EQ(resolver.LookupNode(request, handle), CHIP_NO_ERROR);

    // Once the minimum lookup time passes with no address, the next timer is for the restart, not the maximum lookup time.
    clock.AdvanceMonotonic(System::Clock::Milliseconds64(request.GetMinLookupTime().count()));
    timerCallback(&mSystemLayer, timerContext);

    const auto remainingToMax = request.GetMaxLookupTime() - request.GetMinLookupTime();
    EXPECT_GT(lastDelay, System::Clock::Timeout::zero());
    EXPECT_LT(lastDelay, remainingToMax);

    resolver.Shutdown();
}

TEST_F(TestAddressResolveDefaultImplWithSystemLayerAndNodeListener, AFailedResolveRestartDoesNotReleaseAnotherLookupsResolve)
{
    chip::AddressResolve::Impl::Resolver resolver;
    ASSERT_EQ(resolver.Init(&mSystemLayer), CHIP_NO_ERROR);

    System::Clock::Internal::RAIIMockClock clock;

    System::TimerCompleteCallback timerCallback = nullptr;
    void * timerContext                         = nullptr;
    mSystemLayer.mStartTimerCallback            = [&timerCallback, &timerContext](auto, System::TimerCompleteCallback complete,
                                                                                  void * context) {
        timerCallback = complete;
        timerContext  = context;
        return CHIP_NO_ERROR;
    };

    // Two lookups for the same peer share its DNSSD resolve.
    AddressResolve::NodeLookupHandle first;
    AddressResolve::NodeLookupHandle second;
    first.SetListener(&mNodeListener);
    second.SetListener(&mNodeListener);
    auto request = NodeLookupRequest(chip::PeerId(1, 2));

    ASSERT_EQ(resolver.LookupNode(request, first), CHIP_NO_ERROR);
    ASSERT_EQ(resolver.LookupNode(request, second), CHIP_NO_ERROR);
    ASSERT_TRUE(timerCallback != nullptr);

    // The first lookup's restart fails to start a new resolve; the second lookup's restart succeeds.
    mockResolver.FailResolveNodeIdOnCall = 3;
    clock.AdvanceMonotonic(System::Clock::Milliseconds64(request.GetMaxLookupTime().count() / 2));
    timerCallback(&mSystemLayer, timerContext);
    ASSERT_EQ(mockResolver.ResolveNodeIdCalls, 4);

    // Both lookups end. Every resolve that was started is released exactly once, so the first lookup, which holds no
    // resolve after its failed restart, does not release one held for the second.
    EXPECT_EQ(resolver.CancelLookup(first, Resolver::FailureCallback::Skip), CHIP_NO_ERROR);
    EXPECT_EQ(mockResolver.NoLongerNeededCalls, 2);
    EXPECT_EQ(resolver.CancelLookup(second, Resolver::FailureCallback::Skip), CHIP_NO_ERROR);
    EXPECT_EQ(mockResolver.NoLongerNeededCalls, mockResolver.SuccessfulResolveNodeIdCalls);
}

} // namespace
