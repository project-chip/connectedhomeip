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
#pragma once

#include <app/clusters/keypad-input-server/KeypadInputCluster.h>
#include <app/clusters/media-playback-server/MediaPlaybackCluster.h>
#include <app/clusters/on-off-server/OnOffCluster.h>
#include <data-model-providers/codedriven/CodeDrivenDataModelProvider.h>
#include <device/api/SingleEndpoint.h>
#include <lib/support/TimerDelegate.h>

namespace chip {
namespace app {

/// Basic Video Player device type (0x0028).
///
/// Registers the mandatory On/Off, Media Playback and Keypad Input clusters. Subclasses add
/// optional clusters through RegisterOptionalClusters() / UnregisterOptionalClusters().
class BasicVideoPlayer : public SingleEndpoint
{
public:
    struct Context
    {
        TimerDelegate & timerDelegate;
    };

    /// The delegates must outlive the device.
    struct Delegates
    {
        Clusters::OnOffDelegate & onOff;
        Clusters::MediaPlayback::Delegate & mediaPlayback;
        Clusters::KeypadInput::Delegate & keypadInput;
    };

    struct Config
    {
        /// Value of the OnOff attribute when no value is stored.
        Clusters::OnOffCluster::Defaults onOffDefaults = {};
        /// Optional Media Playback attributes and commands. The Media Playback delegate must
        /// report a FeatureMap that matches what is enabled here. AvailableCommands and
        /// ContentInfo are always enabled.
        Clusters::MediaPlaybackCluster::Config mediaPlayback = {};
    };

    BasicVideoPlayer(const Context & context, const Delegates & delegates, const Config & config);
    ~BasicVideoPlayer() override = default;

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override;
    void Unregister(CodeDrivenDataModelProvider & provider) override;

    /// The cluster getters are valid only while the device is registered.
    Clusters::OnOffCluster & OnOffCluster();
    Clusters::MediaPlaybackCluster & MediaPlaybackCluster();
    Clusters::KeypadInputCluster & KeypadInputCluster();

protected:
    /// Called after the mandatory clusters are added and before the endpoint is added.
    virtual CHIP_ERROR RegisterOptionalClusters(EndpointId endpoint, CodeDrivenDataModelProvider & provider)
    {
        return CHIP_NO_ERROR;
    }

    /// Called after the endpoint is removed. GetEndpointId() is already invalid at this point.
    virtual void UnregisterOptionalClusters(CodeDrivenDataModelProvider & provider) {}

    const Context mContext;

private:
    const Delegates mDelegates;
    const Config mConfig;

    LazyRegisteredServerCluster<Clusters::OnOffCluster> mOnOffCluster;
    LazyRegisteredServerCluster<Clusters::MediaPlaybackCluster> mMediaPlaybackCluster;
    LazyRegisteredServerCluster<Clusters::KeypadInputCluster> mKeypadInputCluster;
};

} // namespace app
} // namespace chip
