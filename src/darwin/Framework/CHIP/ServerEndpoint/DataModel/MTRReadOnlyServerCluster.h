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

#import "MTRServerAttributesMatterState.h"
#import "MTRServerClusterInterface.h"

#include <app/server-cluster/DefaultServerCluster.h>
#include <lib/core/DataModelTypes.h>

@class MTRServerAttribute;

/**
 * A cluster defined through MTRServerCluster: it serves the API consumer's
 * attributes, read-only, plus FeatureMap (0 unless the consumer defined it)
 * and ClusterRevision.  It has no commands and no events.
 */
class MTRReadOnlyServerCluster : public chip::app::DefaultServerCluster, public MTRServerClusterInterface {
public:
    MTRReadOnlyServerCluster(chip::EndpointId endpointId, chip::ClusterId clusterId, uint16_t clusterRevision,
        NSArray<MTRServerAttribute *> * attributes);

    CHIP_ERROR Attributes(const chip::app::ConcreteClusterPath & path,
        chip::ReadOnlyBufferBuilder<chip::app::DataModel::AttributeEntry> & builder) override;
    chip::app::DataModel::ActionReturnStatus ReadAttribute(const chip::app::DataModel::ReadAttributeRequest & request,
        chip::app::AttributeValueEncoder & encoder) override;

    void AttributeValueChanged(chip::AttributeId attributeId) override;

private:
    uint16_t mClusterRevision;
    MTRServerAttributesMatterState mAttributes;
};
