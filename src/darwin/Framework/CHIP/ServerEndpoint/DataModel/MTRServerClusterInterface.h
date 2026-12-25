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

#pragma once

#import <Foundation/Foundation.h>

#include <lib/core/DataModelTypes.h>

/**
 * The interface Matter.framework uses to talk to the Matter-queue cluster that
 * serves an MTRServerCluster.  Implemented only by the clusters
 * MTRRegisteredServerEndpoint creates for MTRServerCluster objects; built-in
 * clusters (SDK cluster implementations such as OTA Provider) do not
 * implement it.
 *
 * Every call happens on the Matter queue.
 */
class MTRServerClusterInterface
{
public:
    virtual ~MTRServerClusterInterface() = default;

    /**
     * The value the Matter stack serves for one of the cluster's
     * MTRServerAttributes (its matterSerializedValue) has changed.
     */
    virtual void AttributeValueChanged(chip::AttributeId attributeId) = 0;
};
