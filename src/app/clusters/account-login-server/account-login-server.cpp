/**
 *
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
/****************************************************************************
 * @file
 * @brief Routines for the Application Launcher plugin, the
 *server implementation of the Application Launcher cluster.
 *******************************************************************************
 ******************************************************************************/

#include <app/clusters/account-login-server/account-login-delegate.h>
#include <app/clusters/account-login-server/account-login-server.h>

#include <app-common/zap-generated/cluster-objects.h>
#include <app/AttributeAccessInterface.h>
#include <app/AttributeAccessInterfaceRegistry.h>
#include <app/CommandHandler.h>
#include <app/ConcreteCommandPath.h>
#include <app/EventLogging.h>
#include <app/data-model/Encode.h>
#include <app/util/attribute-storage.h>
#include <app/util/config.h>
#include <crypto/CHIPCryptoPAL.h>
#include <platform/CHIPDeviceConfig.h>
#include <protocols/interaction_model/StatusCode.h>
#include <system/SystemClock.h>

#include <algorithm>
#include <cstring>

#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
#include <app/app-platform/ContentAppPlatform.h>
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED

using namespace chip;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::AccountLogin;
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
using namespace chip::AppPlatform;
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
using chip::NodeId;
using chip::app::LogEvent;
using chip::app::Clusters::AccountLogin::Delegate;
using chip::Protocols::InteractionModel::Status;
using LoggedOutEvent = chip::app::Clusters::AccountLogin::Events::LoggedOut::Type;

// Spec constraint on the Login command's SetupPIN field: a string of at least 8 characters.
// This is a length check only; the PIN is never interpreted as a number, so leading zeros are fine.
constexpr size_t kMinSetupPinLength = 8;

static constexpr size_t kAccountLoginDeletageTableSize =
    MATTER_DM_ACCOUNT_LOGIN_CLUSTER_SERVER_ENDPOINT_COUNT + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;
static_assert(kAccountLoginDeletageTableSize <= kEmberInvalidEndpointIndex, "AccountLogin Delegate table size error");

// -----------------------------------------------------------------------------
// Delegate Implementation

namespace {

Delegate * gDelegateTable[kAccountLoginDeletageTableSize] = { nullptr };

// The spec requires a limit for GetSetupPIN and Login, to prevent brute force attacks: no more than 10 unique requests in a
// 10 minute period. A request that repeats an earlier one is allowed and does not count again.
class RequestLimiter
{
public:
    // Returns false if the request exceeds the limit.
    bool Allow(const CharSpan & tempAccountIdentifier, const CharSpan & setupPin)
    {
        uint64_t digest;
        VerifyOrReturnValue(ComputeDigest(tempAccountIdentifier, setupPin, digest) == CHIP_NO_ERROR, false);

        System::Clock::Timestamp now = System::SystemClock().GetMonotonicTimestamp();
        Entry * begin                = mEntries;
        Entry * end = std::remove_if(begin, begin + mCount, [now](const Entry & entry) { return now - entry.time >= kPeriod; });
        mCount      = static_cast<size_t>(end - begin);

        VerifyOrReturnValue(std::none_of(begin, end, [digest](const Entry & entry) { return entry.digest == digest; }), true);
        VerifyOrReturnValue(mCount < kMaxRequests, false);
        mEntries[mCount++] = { now, digest };
        return true;
    }

    void Reset() { mCount = 0; }

private:
    static constexpr size_t kMaxRequests = 10;
    static constexpr System::Clock::Seconds16 kPeriod{ 10 * 60 };

    struct Entry
    {
        System::Clock::Timestamp time;
        uint64_t digest; // Start of the SHA-256 of the identifier and the PIN.
    };

    static CHIP_ERROR ComputeDigest(const CharSpan & tempAccountIdentifier, const CharSpan & setupPin, uint64_t & digest)
    {
        const uint64_t identifierLength = tempAccountIdentifier.size();
        uint8_t hash[Crypto::kSHA256_Hash_Length];
        MutableByteSpan hashSpan(hash);

        Crypto::Hash_SHA256_stream stream;
        ReturnErrorOnFailure(stream.Begin());
        ReturnErrorOnFailure(
            stream.AddData(ByteSpan(reinterpret_cast<const uint8_t *>(&identifierLength), sizeof(identifierLength))));
        ReturnErrorOnFailure(
            stream.AddData(ByteSpan(Uint8::from_const_char(tempAccountIdentifier.data()), tempAccountIdentifier.size())));
        ReturnErrorOnFailure(stream.AddData(ByteSpan(Uint8::from_const_char(setupPin.data()), setupPin.size())));
        ReturnErrorOnFailure(stream.Finish(hashSpan));
        memcpy(&digest, hash, sizeof(digest));
        return CHIP_NO_ERROR;
    }

    Entry mEntries[kMaxRequests];
    size_t mCount = 0;
};

RequestLimiter gGetSetupPinLimiters[kAccountLoginDeletageTableSize];
RequestLimiter gLoginLimiters[kAccountLoginDeletageTableSize];

bool IsRequestAllowed(RequestLimiter (&limiters)[kAccountLoginDeletageTableSize], EndpointId endpoint,
                      const CharSpan & tempAccountIdentifier, const CharSpan & setupPin = CharSpan())
{
    uint16_t ep =
        emberAfGetClusterServerEndpointIndex(endpoint, AccountLogin::Id, MATTER_DM_ACCOUNT_LOGIN_CLUSTER_SERVER_ENDPOINT_COUNT);
    return ep < kAccountLoginDeletageTableSize && limiters[ep].Allow(tempAccountIdentifier, setupPin);
}

Delegate * GetDelegate(EndpointId endpoint)
{
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
    ContentApp * app = ContentAppPlatform::GetInstance().GetContentApp(endpoint);
    if (app != nullptr)
    {
        ChipLogProgress(Zcl, "AccountLogin returning ContentApp delegate for endpoint:%u", endpoint);
        return app->GetAccountLoginDelegate();
    }
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
    ChipLogProgress(Zcl, "AccountLogin NOT returning ContentApp delegate for endpoint:%u", endpoint);

    uint16_t ep =
        emberAfGetClusterServerEndpointIndex(endpoint, AccountLogin::Id, MATTER_DM_ACCOUNT_LOGIN_CLUSTER_SERVER_ENDPOINT_COUNT);
    return (ep >= kAccountLoginDeletageTableSize ? nullptr : gDelegateTable[ep]);
}

bool isDelegateNull(Delegate * delegate, EndpointId endpoint)
{
    if (delegate == nullptr)
    {
        ChipLogProgress(Zcl, "Account Login has no delegate set for endpoint:%u", endpoint);
        return true;
    }
    return false;
}
} // namespace

namespace chip {
namespace app {
namespace Clusters {
namespace AccountLogin {

void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t ep =
        emberAfGetClusterServerEndpointIndex(endpoint, AccountLogin::Id, MATTER_DM_ACCOUNT_LOGIN_CLUSTER_SERVER_ENDPOINT_COUNT);
    // if endpoint is found
    if (ep < kAccountLoginDeletageTableSize)
    {
        gDelegateTable[ep] = delegate;
        gGetSetupPinLimiters[ep].Reset();
        gLoginLimiters[ep].Reset();
    }
    else
    {
    }
}

} // namespace AccountLogin
} // namespace Clusters
} // namespace app
} // namespace chip

// -----------------------------------------------------------------------------
// Attribute Accessor Implementation

namespace {

class AccountLoginAttrAccess : public app::AttributeAccessInterface
{
public:
    AccountLoginAttrAccess() : app::AttributeAccessInterface(Optional<EndpointId>::Missing(), AccountLogin::Id) {}

    CHIP_ERROR Read(const app::ConcreteReadAttributePath & aPath, app::AttributeValueEncoder & aEncoder) override;

private:
    CHIP_ERROR ReadRevisionAttribute(EndpointId endpoint, app::AttributeValueEncoder & aEncoder, Delegate * delegate);
    CHIP_ERROR ReadOAuthLoggedInAttribute(EndpointId endpoint, app::AttributeValueEncoder & aEncoder, Delegate * delegate);
    CHIP_ERROR ReadFeatureMapAttribute(EndpointId endpoint, app::AttributeValueEncoder & aEncoder, Delegate * delegate);
};

AccountLoginAttrAccess gAccountLoginAttrAccess;

CHIP_ERROR AccountLoginAttrAccess::Read(const app::ConcreteReadAttributePath & aPath, app::AttributeValueEncoder & aEncoder)
{
    EndpointId endpoint = aPath.mEndpointId;
    Delegate * delegate = GetDelegate(endpoint);
    VerifyOrReturnError(!isDelegateNull(delegate, endpoint), CHIP_NO_ERROR);

    switch (aPath.mAttributeId)
    {
    case app::Clusters::AccountLogin::Attributes::ClusterRevision::Id:
        return ReadRevisionAttribute(endpoint, aEncoder, delegate);
    case app::Clusters::AccountLogin::Attributes::OAuthLoggedIn::Id:
        return ReadOAuthLoggedInAttribute(endpoint, aEncoder, delegate);
    case app::Clusters::AccountLogin::Attributes::FeatureMap::Id:
        return ReadFeatureMapAttribute(endpoint, aEncoder, delegate);
    default:
        break;
    }

    return CHIP_NO_ERROR;
}

CHIP_ERROR AccountLoginAttrAccess::ReadRevisionAttribute(EndpointId endpoint, app::AttributeValueEncoder & aEncoder,
                                                         Delegate * delegate)
{
    uint16_t clusterRevision = delegate->GetClusterRevision(endpoint);
    return aEncoder.Encode(clusterRevision);
}

CHIP_ERROR AccountLoginAttrAccess::ReadOAuthLoggedInAttribute(EndpointId endpoint, app::AttributeValueEncoder & aEncoder,
                                                              Delegate * delegate)
{
    return aEncoder.Encode(delegate->GetOAuthLoggedIn(endpoint));
}

CHIP_ERROR AccountLoginAttrAccess::ReadFeatureMapAttribute(EndpointId endpoint, app::AttributeValueEncoder & aEncoder,
                                                           Delegate * delegate)
{
    uint32_t featureMap = delegate->GetFeatureMap(endpoint);
    return aEncoder.Encode(featureMap);
}

} // anonymous namespace

// -----------------------------------------------------------------------------
// Matter Framework Callbacks Implementation

bool emberAfAccountLoginClusterGetSetupPINCallback(app::CommandHandler * command, const app::ConcreteCommandPath & commandPath,
                                                   const Commands::GetSetupPIN::DecodableType & commandData)
{
    CHIP_ERROR err               = CHIP_NO_ERROR;
    EndpointId endpoint          = commandPath.mEndpointId;
    auto & tempAccountIdentifier = commandData.tempAccountIdentifier;
    app::CommandResponseHelper<Commands::GetSetupPINResponse::Type> responder(command, commandPath);

    Delegate * delegate = GetDelegate(endpoint);
    VerifyOrExit(isDelegateNull(delegate, endpoint) != true, err = CHIP_ERROR_INCORRECT_STATE);
    VerifyOrExit(IsRequestAllowed(gGetSetupPinLimiters, endpoint, tempAccountIdentifier), err = CHIP_ERROR_ACCESS_DENIED);

    {
        delegate->HandleGetSetupPin(responder, tempAccountIdentifier);
    }

exit:
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "emberAfAccountLoginClusterGetSetupPINCallback error: %s", err.AsString());

        command->AddStatus(commandPath, Status::Failure);
    }

    return true;
}

bool emberAfAccountLoginClusterGetDeviceAuthURICallback(app::CommandHandler * command, const app::ConcreteCommandPath & commandPath,
                                                        const Commands::GetDeviceAuthURI::DecodableType & /* commandData */)
{
    CHIP_ERROR err      = CHIP_NO_ERROR;
    EndpointId endpoint = commandPath.mEndpointId;
    Delegate * delegate = GetDelegate(endpoint);
    app::CommandResponseHelper<Commands::GetDeviceAuthURIResponse::Type> responder(command, commandPath);

    VerifyOrExit(isDelegateNull(delegate, endpoint) != true, err = CHIP_ERROR_INCORRECT_STATE);

    {
        delegate->HandleGetDeviceAuthURI(responder);
    }

exit:
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "emberAfAccountLoginClusterGetDeviceAuthURICallback error: %s", err.AsString());

        command->AddStatus(commandPath, Status::Failure);
    }

    return true;
}

bool emberAfAccountLoginClusterLoginCallback(app::CommandHandler * command, const app::ConcreteCommandPath & commandPath,
                                             const Commands::Login::DecodableType & commandData)
{
    CHIP_ERROR err               = CHIP_NO_ERROR;
    EndpointId endpoint          = commandPath.mEndpointId;
    Status status                = Status::Success;
    auto & tempAccountIdentifier = commandData.tempAccountIdentifier;
    auto & setupPin              = commandData.setupPIN;
    auto & nodeId                = commandData.node;

    Delegate * delegate = GetDelegate(endpoint);
    VerifyOrExit(isDelegateNull(delegate, endpoint) != true, err = CHIP_ERROR_INCORRECT_STATE);

    if (setupPin.size() < kMinSetupPinLength)
    {
        command->AddStatus(commandPath, Status::ConstraintError);
        return true;
    }

    VerifyOrExit(IsRequestAllowed(gLoginLimiters, endpoint, tempAccountIdentifier, setupPin), err = CHIP_ERROR_ACCESS_DENIED);

    if (!delegate->HandleLogin(tempAccountIdentifier, setupPin, nodeId))
    {
        status = Status::UnsupportedAccess;
    }

exit:
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "emberAfAccountLoginClusterLoginCallback error: %s", err.AsString());
        status = Status::Failure;
    }
    command->AddStatus(commandPath, status);
    return true;
}

bool emberAfAccountLoginClusterLogoutCallback(app::CommandHandler * commandObj, const app::ConcreteCommandPath & commandPath,
                                              const Commands::Logout::DecodableType & commandData)
{
    CHIP_ERROR err      = CHIP_NO_ERROR;
    EndpointId endpoint = commandPath.mEndpointId;
    Status status       = Status::Success;

    auto & nodeId = commandData.node;

    Delegate * delegate = GetDelegate(endpoint);
    VerifyOrExit(isDelegateNull(delegate, endpoint) != true, err = CHIP_ERROR_INCORRECT_STATE);

    if (!delegate->HandleLogout(nodeId))
    {
        status = Status::Failure;
    }

exit:
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(Zcl, "emberAfAccountLoginClusterLogoutCallback error: %s", err.AsString());
        status = Status::Failure;
    }

    if (nodeId.HasValue())
    {
        // NodeId nodeId = getNodeId(commandObj);
        EventNumber eventNumber;
        LoggedOutEvent event{ .node = nodeId };
        event.fabricIndex        = commandObj->GetAccessingFabricIndex();
        CHIP_ERROR logEventError = LogEvent(event, endpoint, eventNumber);

        if (CHIP_NO_ERROR != logEventError)
        {
            ChipLogError(Zcl, "[Notify] Unable to send notify event: %s [endpointId=%d]", logEventError.AsString(), endpoint);
        }
    }

    commandObj->AddStatus(commandPath, status);
    return true;
}

// -----------------------------------------------------------------------------
// Plugin initialization

void MatterAccountLoginPluginServerInitCallback()
{
    app::AttributeAccessInterfaceRegistry::Instance().Register(&gAccountLoginAttrAccess);
}

void MatterAccountLoginPluginServerShutdownCallback()
{
    app::AttributeAccessInterfaceRegistry::Instance().Unregister(&gAccountLoginAttrAccess);
}
