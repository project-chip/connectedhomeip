/*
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

#include <app/clusters/application-basic-server/CodegenIntegration.h>

#include <app-common/zap-generated/attributes/Accessors.h>
#include <app/static-cluster-config/ApplicationBasic.h>
#include <app/util/attribute-storage.h>
#include <app/util/config.h>
#include <data-model-providers/codegen/ClusterIntegration.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceConfig.h>

#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
#include <app/app-platform/ContentAppPlatform.h> // nogncheck
#endif                                           // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::ApplicationBasic;

namespace {

constexpr size_t kApplicationBasicFixedClusterCount = ApplicationBasic::StaticApplicationConfig::kFixedClusterConfig.size();
constexpr size_t kApplicationBasicMaxClusterCount = kApplicationBasicFixedClusterCount + CHIP_DEVICE_CONFIG_DYNAMIC_ENDPOINT_COUNT;

static_assert(kApplicationBasicFixedClusterCount == MATTER_DM_APPLICATION_BASIC_CLUSTER_SERVER_ENDPOINT_COUNT,
              "ApplicationBasic static cluster config must match ZAP server endpoint count");
static_assert(kApplicationBasicMaxClusterCount < kEmberInvalidEndpointIndex, "ApplicationBasic cluster table size error");

/// Returns the ContentApp delegate on ContentApp endpoints, and `defaultDelegate` otherwise.
ApplicationBasic::Delegate * ResolveDelegate(EndpointId endpoint, ApplicationBasic::Delegate * defaultDelegate)
{
#if CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
    AppPlatform::ContentApp * app = AppPlatform::ContentAppPlatform::GetInstance().GetContentApp(endpoint);
    if (app != nullptr)
    {
        return app->GetApplicationBasicDelegate();
    }
#endif // CHIP_DEVICE_CONFIG_APP_PLATFORM_ENABLED
    return defaultDelegate;
}

/// Forwards each call to the ContentApp delegate on ContentApp endpoints, and to the
/// SetDefaultDelegate value otherwise. Both can be set after the cluster is created,
/// so the delegate is looked up on every call.
///
/// With no delegate, each attribute has the default value configured in ZAP. Without a configured
/// default, the strings are empty, the IDs are 0 and Status is Stopped. Application and
/// AllowedVendorList have no ZAP default and are always empty.
class IntegrationDelegateWrapper final : public ApplicationBasic::Delegate
{
public:
    /// Records `endpointId` so that a later SetCluster for the same endpoint keeps `wrapped`.
    void SetWrapped(EndpointId endpointId, ApplicationBasic::Delegate * wrapped)
    {
        mEndpointId = endpointId;
        mWrapped    = wrapped;
    }

    ApplicationBasic::Delegate * GetWrapped() const { return mWrapped; }

    void SetCluster(EndpointId endpointId)
    {
        // A reused dynamic endpoint slot must not keep the old endpoint's delegate.
        if (endpointId != mEndpointId)
        {
            mWrapped = nullptr;
        }
        mEndpointId = endpointId;
    }

    CHIP_ERROR HandleGetVendorName(AttributeValueEncoder & encoder) override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        if (delegate != nullptr)
        {
            return delegate->HandleGetVendorName(encoder);
        }
        CharSpan vendorName;
        Attributes::VendorName::GetDefaultOr(mEndpointId, vendorName, CharSpan());
        return encoder.Encode(vendorName);
    }

    uint16_t HandleGetVendorId() override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        if (delegate != nullptr)
        {
            return delegate->HandleGetVendorId();
        }
        VendorId vendorId;
        Attributes::VendorID::GetDefaultOr(mEndpointId, vendorId, VendorId::NotSpecified);
        return to_underlying(vendorId);
    }

    CHIP_ERROR HandleGetApplicationName(AttributeValueEncoder & encoder) override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        if (delegate != nullptr)
        {
            return delegate->HandleGetApplicationName(encoder);
        }
        CharSpan applicationName;
        Attributes::ApplicationName::GetDefaultOr(mEndpointId, applicationName, CharSpan());
        return encoder.Encode(applicationName);
    }

    uint16_t HandleGetProductId() override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        if (delegate != nullptr)
        {
            return delegate->HandleGetProductId();
        }
        uint16_t productId;
        Attributes::ProductID::GetDefaultOr(mEndpointId, productId, 0);
        return productId;
    }

    CHIP_ERROR HandleGetApplication(AttributeValueEncoder & encoder) override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        return delegate != nullptr ? delegate->HandleGetApplication(encoder) : encoder.Encode(ApplicationBasicApplicationType());
    }

    ApplicationStatusEnum HandleGetStatus() override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        if (delegate != nullptr)
        {
            return delegate->HandleGetStatus();
        }
        ApplicationStatusEnum status;
        Attributes::Status::GetDefaultOr(mEndpointId, status, ApplicationStatusEnum::kStopped);
        return status;
    }

    CHIP_ERROR HandleGetApplicationVersion(AttributeValueEncoder & encoder) override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        if (delegate != nullptr)
        {
            return delegate->HandleGetApplicationVersion(encoder);
        }
        CharSpan applicationVersion;
        Attributes::ApplicationVersion::GetDefaultOr(mEndpointId, applicationVersion, CharSpan());
        return encoder.Encode(applicationVersion);
    }

    CHIP_ERROR HandleGetAllowedVendorList(AttributeValueEncoder & encoder) override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        return delegate != nullptr ? delegate->HandleGetAllowedVendorList(encoder) : encoder.EncodeEmptyList();
    }

    std::list<uint16_t> GetAllowedVendorList() override
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegateOrLog();
        return delegate != nullptr ? delegate->GetAllowedVendorList() : std::list<uint16_t>();
    }

private:
    ApplicationBasic::Delegate * ResolveDelegateOrLog() const
    {
        ApplicationBasic::Delegate * delegate = ResolveDelegate(mEndpointId, mWrapped);
        if (delegate == nullptr)
        {
            ChipLogProgress(Zcl, "Application Basic has no delegate set for endpoint:%u", static_cast<unsigned>(mEndpointId));
        }
        return delegate;
    }

    ApplicationBasic::Delegate * mWrapped = nullptr;
    EndpointId mEndpointId                = kInvalidEndpointId;
};

struct ClusterWithDelegate
{
    IntegrationDelegateWrapper integrationDelegateWrapper;
    LazyRegisteredServerCluster<ApplicationBasicCluster> server;
};

ClusterWithDelegate gClusters[kApplicationBasicMaxClusterCount];

class IntegrationDelegate : public CodegenClusterIntegration::Delegate
{
public:
    explicit IntegrationDelegate(MatterClusterShutdownType shutdownType = MatterClusterShutdownType::kClusterShutdown) :
        mShutdownType(shutdownType)
    {}

    ServerClusterRegistration & CreateRegistration(EndpointId endpointId, unsigned clusterInstanceIndex,
                                                   uint32_t optionalAttributeBits, uint32_t featureMap) override
    {
        ClusterWithDelegate & entry = gClusters[clusterInstanceIndex];
        entry.integrationDelegateWrapper.SetCluster(endpointId);
        entry.server.Create(endpointId, entry.integrationDelegateWrapper,
                            ApplicationBasicCluster::Config{
                                .optionalAttributes = ApplicationBasicCluster::OptionalAttributeSet(optionalAttributeBits),
                            });
        return entry.server.Registration();
    }

    ServerClusterInterface * FindRegistration(unsigned clusterInstanceIndex) override
    {
        VerifyOrReturnValue(gClusters[clusterInstanceIndex].server.IsConstructed(), nullptr);
        return &gClusters[clusterInstanceIndex].server.Cluster();
    }

    void ReleaseRegistration(unsigned clusterInstanceIndex) override
    {
        gClusters[clusterInstanceIndex].server.Destroy();
        // The slot can now be reused by another dynamic endpoint.
        if (mShutdownType == MatterClusterShutdownType::kPermanentRemove)
        {
            gClusters[clusterInstanceIndex].integrationDelegateWrapper.SetWrapped(kInvalidEndpointId, nullptr);
        }
    }

private:
    const MatterClusterShutdownType mShutdownType;
};

} // namespace

void MatterApplicationBasicClusterInitCallback(EndpointId endpointId)
{
    IntegrationDelegate integrationDelegate;

    CodegenClusterIntegration::RegisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = ApplicationBasic::Id,
            .fixedClusterInstanceCount = kApplicationBasicFixedClusterCount,
            .maxClusterInstanceCount   = kApplicationBasicMaxClusterCount,
            .fetchFeatureMap           = false,
            .fetchOptionalAttributes   = true,
        },
        integrationDelegate);
}

void MatterApplicationBasicClusterShutdownCallback(EndpointId endpointId, MatterClusterShutdownType shutdownType)
{
    IntegrationDelegate integrationDelegate(shutdownType);

    CodegenClusterIntegration::UnregisterServer(
        {
            .endpointId                = endpointId,
            .clusterId                 = ApplicationBasic::Id,
            .fixedClusterInstanceCount = kApplicationBasicFixedClusterCount,
            .maxClusterInstanceCount   = kApplicationBasicMaxClusterCount,
        },
        integrationDelegate, shutdownType);
}

void MatterApplicationBasicPluginServerInitCallback() {}

void MatterApplicationBasicPluginServerShutdownCallback() {}

namespace chip {
namespace app {
namespace Clusters {
namespace ApplicationBasic {

// The delegate is kept in gClusters, not in the cluster, so it survives the cluster being recreated.
void SetDefaultDelegate(EndpointId endpoint, Delegate * delegate)
{
    uint16_t index = emberAfGetClusterServerEndpointIndex(endpoint, ApplicationBasic::Id,
                                                          MATTER_DM_APPLICATION_BASIC_CLUSTER_SERVER_ENDPOINT_COUNT);
    if (index >= kApplicationBasicMaxClusterCount)
    {
        ChipLogError(Zcl, "Application Basic cluster on endpoint %u not found", static_cast<unsigned>(endpoint));
        return;
    }

    gClusters[index].integrationDelegateWrapper.SetWrapped(endpoint, delegate);
}

Delegate * GetDefaultDelegate(EndpointId endpoint)
{
    uint16_t index = emberAfGetClusterServerEndpointIndex(endpoint, ApplicationBasic::Id,
                                                          MATTER_DM_APPLICATION_BASIC_CLUSTER_SERVER_ENDPOINT_COUNT);
    Delegate * defaultDelegate =
        index < kApplicationBasicMaxClusterCount ? gClusters[index].integrationDelegateWrapper.GetWrapped() : nullptr;
    return ResolveDelegate(endpoint, defaultDelegate);
}

ApplicationBasicCluster * FindClusterOnEndpoint(EndpointId endpoint)
{
    IntegrationDelegate integrationDelegate;

    ServerClusterInterface * serverCluster = CodegenClusterIntegration::FindClusterOnEndpoint(
        {
            .endpointId                = endpoint,
            .clusterId                 = ApplicationBasic::Id,
            .fixedClusterInstanceCount = kApplicationBasicFixedClusterCount,
            .maxClusterInstanceCount   = kApplicationBasicMaxClusterCount,
        },
        integrationDelegate);

    return static_cast<ApplicationBasicCluster *>(serverCluster);
}

} // namespace ApplicationBasic
} // namespace Clusters
} // namespace app
} // namespace chip
