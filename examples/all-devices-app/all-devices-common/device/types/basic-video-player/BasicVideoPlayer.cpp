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
#include <device/types/basic-video-player/BasicVideoPlayer.h>
#include <devices/Types.h>
#include <lib/support/CodeUtils.h>

namespace chip {
namespace app {

BasicVideoPlayer::BasicVideoPlayer(const Context & context, const Delegates & delegates, const Config & config) :
    SingleEndpoint(Span<const DataModel::DeviceTypeEntry>(&Device::Type::kBasicVideoPlayer, 1)), mContext(context),
    mDelegates(delegates), mConfig(config)
{}

CHIP_ERROR BasicVideoPlayer::Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition)
{
    VerifyOrReturnError(mEndpointId == kInvalidEndpointId, CHIP_ERROR_INCORRECT_STATE);
    DeviceRegistrationTransaction transaction(*this, provider);

    ReturnErrorOnFailure(RegisterDescriptor(endpoint, provider, composition));

    Clusters::OnOffCluster::Context onOffContext{ mContext.timerDelegate };
    onOffContext.defaults = mConfig.onOffDefaults;
    mOnOffCluster.Create(endpoint, onOffContext);
    mOnOffCluster.Cluster().AddDelegate(&mDelegates.onOff);
    ReturnErrorOnFailure(provider.AddCluster(mOnOffCluster.Registration()));

    // The cluster class treats AvailableCommands and ContentInfo as optional, but the Media Playback
    // cluster specification makes both mandatory since revision 3.
    Clusters::MediaPlaybackCluster::Config mediaPlaybackConfig = mConfig.mediaPlayback;
    mediaPlaybackConfig.optionalAttributes.Set<Clusters::MediaPlayback::Attributes::AvailableCommands::Id>()
        .Set<Clusters::MediaPlayback::Attributes::ContentInfo::Id>();
    mMediaPlaybackCluster.Create(endpoint, mDelegates.mediaPlayback, mediaPlaybackConfig);
    ReturnErrorOnFailure(provider.AddCluster(mMediaPlaybackCluster.Registration()));

    mKeypadInputCluster.Create(endpoint, mDelegates.keypadInput);
    ReturnErrorOnFailure(provider.AddCluster(mKeypadInputCluster.Registration()));

    ReturnErrorOnFailure(RegisterOptionalClusters(endpoint, provider));

    ReturnErrorOnFailure(provider.AddEndpoint(mEndpointRegistration));
    transaction.Commit();
    return CHIP_NO_ERROR;
}

void BasicVideoPlayer::Unregister(CodeDrivenDataModelProvider & provider)
{
    UnregisterDescriptor(provider);

    UnregisterOptionalClusters(provider);

    if (mKeypadInputCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mKeypadInputCluster.Cluster()));
        mKeypadInputCluster.Destroy();
    }
    if (mMediaPlaybackCluster.IsConstructed())
    {
        LogErrorOnFailure(provider.RemoveCluster(&mMediaPlaybackCluster.Cluster()));
        mMediaPlaybackCluster.Destroy();
    }
    if (mOnOffCluster.IsConstructed())
    {
        mOnOffCluster.Cluster().RemoveDelegate(&mDelegates.onOff);
        LogErrorOnFailure(provider.RemoveCluster(&mOnOffCluster.Cluster()));
        mOnOffCluster.Destroy();
    }
}

Clusters::OnOffCluster & BasicVideoPlayer::OnOffCluster()
{
    VerifyOrDie(mOnOffCluster.IsConstructed());
    return mOnOffCluster.Cluster();
}

Clusters::MediaPlaybackCluster & BasicVideoPlayer::MediaPlaybackCluster()
{
    VerifyOrDie(mMediaPlaybackCluster.IsConstructed());
    return mMediaPlaybackCluster.Cluster();
}

Clusters::KeypadInputCluster & BasicVideoPlayer::KeypadInputCluster()
{
    VerifyOrDie(mKeypadInputCluster.IsConstructed());
    return mKeypadInputCluster.Cluster();
}

} // namespace app
} // namespace chip
