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

#include <pw_unit_test/framework.h>

#include <lib/core/StringBuilderAdapters.h>
#include <platform/nxp/common/InFlightWiFiJoin.h>

#include <vector>

using namespace chip;
using namespace chip::DeviceLayer::NetworkCommissioning;

namespace {

// Records every answer a ConnectNetwork command gets.
class RecordingConnectCallback : public InFlightWiFiJoin::ConnectCallback
{
public:
    void OnResult(Status commissioningError, CharSpan, int32_t) override { mResults.push_back(commissioningError); }

    std::vector<Status> mResults;
};

constexpr char kSsid[]           = "home-network";
constexpr char kOtherSsid[]      = "other-network";
constexpr char kCredentials[]    = "correct-horse";
constexpr char kOldCredentials[] = "stale-password";

ByteSpan Bytes(const char * text)
{
    return ByteSpan(Uint8::from_const_char(text), strlen(text));
}

// Starts a ConnectNetwork for ssid/credentials the way the NXP driver does: asks whether the join
// can go ahead, records the join when it starts one, and hands the outcome to InFlightWiFiJoin.
void RequestConnect(InFlightWiFiJoin & join, InFlightWiFiJoin::ConnectCallback & callback, const char * ssid,
                    const char * credentials, bool stationJoining)
{
    CHIP_ERROR err = join.CheckJoinRequest(Bytes(ssid), Bytes(credentials), stationJoining);
    if (err == CHIP_NO_ERROR)
    {
        join.OnJoinStarted(Bytes(ssid), Bytes(credentials));
    }
    join.OnConnectRequested(&callback, err);
}

// The station is joining the network out of band when ConnectNetwork asks for the same network and
// credentials: the command waits for that join and gets its outcome.
TEST(TestInFlightWiFiJoin, ConnectForTheJoinInFlightGetsItsSuccess)
{
    InFlightWiFiJoin join;
    RecordingConnectCallback callback;
    join.OnJoinStarted(Bytes(kSsid), Bytes(kCredentials));

    RequestConnect(join, callback, kSsid, kCredentials, /* stationJoining = */ true);
    EXPECT_TRUE(callback.mResults.empty()) << "ConnectNetwork was answered before the join it asked for finished";

    join.OnJoinFinished(Status::kSuccess, CharSpan(), 0);
    ASSERT_EQ(callback.mResults.size(), 1u);
    EXPECT_EQ(callback.mResults[0], Status::kSuccess);
    EXPECT_FALSE(join.HasPendingConnect());
}

TEST(TestInFlightWiFiJoin, ConnectForTheJoinInFlightGetsItsFailure)
{
    InFlightWiFiJoin join;
    RecordingConnectCallback callback;
    join.OnJoinStarted(Bytes(kSsid), Bytes(kCredentials));

    RequestConnect(join, callback, kSsid, kCredentials, /* stationJoining = */ true);
    join.OnJoinFinished(Status::kAuthFailure, CharSpan(), 0);

    ASSERT_EQ(callback.mResults.size(), 1u);
    EXPECT_EQ(callback.mResults[0], Status::kAuthFailure);
}

// An open network in flight is matched only by a request for the same open network.
TEST(TestInFlightWiFiJoin, ConnectForTheOpenNetworkInFlightWaitsForIt)
{
    InFlightWiFiJoin join;
    join.OnJoinStarted(Bytes(kSsid), ByteSpan());

    EXPECT_EQ(join.CheckJoinRequest(Bytes(kSsid), ByteSpan(), /* stationJoining = */ true), CHIP_ERROR_IN_PROGRESS);
    EXPECT_EQ(join.CheckJoinRequest(Bytes(kSsid), Bytes(kCredentials), /* stationJoining = */ true), CHIP_ERROR_BUSY);
}

TEST(TestInFlightWiFiJoin, ConnectForAnotherNetworkIsRefused)
{
    InFlightWiFiJoin join;
    RecordingConnectCallback callback;
    join.OnJoinStarted(Bytes(kSsid), Bytes(kCredentials));

    RequestConnect(join, callback, kOtherSsid, kCredentials, /* stationJoining = */ true);
    ASSERT_EQ(callback.mResults.size(), 1u);
    EXPECT_EQ(callback.mResults[0], Status::kUnknownError);
    EXPECT_FALSE(join.HasPendingConnect());

    // The join in flight finishing does not answer the refused command again.
    join.OnJoinFinished(Status::kSuccess, CharSpan(), 0);
    EXPECT_EQ(callback.mResults.size(), 1u);
}

// The same network with other credentials is a different join: adopting it would report the outcome of
// a join started with stale credentials.
TEST(TestInFlightWiFiJoin, ConnectWithOtherCredentialsIsRefused)
{
    InFlightWiFiJoin join;
    RecordingConnectCallback callback;
    join.OnJoinStarted(Bytes(kSsid), Bytes(kOldCredentials));

    RequestConnect(join, callback, kSsid, kCredentials, /* stationJoining = */ true);
    ASSERT_EQ(callback.mResults.size(), 1u);
    EXPECT_EQ(callback.mResults[0], Status::kUnknownError);
}

// A join that already finished is not in flight, even if the station still reads as joining.
TEST(TestInFlightWiFiJoin, ConnectAfterTheJoinFinishedIsNotAdopted)
{
    InFlightWiFiJoin join;
    join.OnJoinStarted(Bytes(kSsid), Bytes(kCredentials));
    join.OnJoinFinished(Status::kNetworkNotFound, CharSpan(), 0);

    EXPECT_EQ(join.CheckJoinRequest(Bytes(kSsid), Bytes(kCredentials), /* stationJoining = */ true), CHIP_ERROR_BUSY);
}

// While the station is joining, a request the in-flight join does not match is refused as busy and
// starts no join.
TEST(TestInFlightWiFiJoin, RequestWhileJoiningAnotherNetworkIsBusy)
{
    InFlightWiFiJoin join;
    join.OnJoinStarted(Bytes(kSsid), Bytes(kCredentials));

    EXPECT_EQ(join.CheckJoinRequest(Bytes(kOtherSsid), Bytes(kCredentials), /* stationJoining = */ true), CHIP_ERROR_BUSY);
    EXPECT_EQ(join.CheckJoinRequest(Bytes(kSsid), Bytes(kOldCredentials), /* stationJoining = */ true), CHIP_ERROR_BUSY);
    EXPECT_FALSE(join.HasPendingConnect());
}

// With no join in flight, ConnectNetwork starts one and is answered when it starts, as before.
TEST(TestInFlightWiFiJoin, ConnectWithNoJoinInFlightStartsOne)
{
    InFlightWiFiJoin join;
    RecordingConnectCallback callback;

    RequestConnect(join, callback, kSsid, kCredentials, /* stationJoining = */ false);
    ASSERT_EQ(callback.mResults.size(), 1u);
    EXPECT_EQ(callback.mResults[0], Status::kSuccess);
    EXPECT_TRUE(join.HasPendingConnect());
}

} // namespace
