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

#include "LoggingCooktop.h"

namespace chip::app {

// LoggingCookSurfacePart

LoggingCookSurfacePart::LoggingCookSurfacePart(TimerDelegate & timerDelegate, const char * name) :
    CookSurfacePart(timerDelegate, *this, *this), mName(name)
{}

void LoggingCookSurfacePart::OnOnOffChanged(bool on)
{
    ChipLogProgress(DeviceLayer, "CookSurface (%s): OnOnOffChanged -> %s", mName, on ? "ON" : "OFF");
}

void LoggingCookSurfacePart::OnOffStartup(bool on)
{
    ChipLogProgress(DeviceLayer, "CookSurface (%s): OnOffStartup -> %s", mName, on ? "ON" : "OFF");
}

void LoggingCookSurfacePart::OnIdentifyStart(Clusters::IdentifyCluster & cluster)
{
    ChipLogProgress(DeviceLayer, "CookSurface (%s): OnIdentifyStart", mName);
}

void LoggingCookSurfacePart::OnIdentifyStop(Clusters::IdentifyCluster & cluster)
{
    ChipLogProgress(DeviceLayer, "CookSurface (%s): OnIdentifyStop", mName);
}

void LoggingCookSurfacePart::OnTriggerEffect(Clusters::IdentifyCluster & cluster)
{
    ChipLogProgress(DeviceLayer, "CookSurface (%s): OnTriggerEffect", mName);
}

namespace {

const Clusters::Globals::Structs::SemanticTagStruct::Type kSurface1Tag = {
    .mfgCode     = DataModel::NullNullable,
    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kLeft),
};

const Clusters::Globals::Structs::SemanticTagStruct::Type kSurface2Tag = {
    .mfgCode     = DataModel::NullNullable,
    .namespaceID = to_underlying(Clusters::Globals::SemanticTagNamespaceID::kPosition),
    .tag         = static_cast<uint8_t>(Clusters::Globals::PositionTag::kRight),
};

} // namespace

// LoggingCooktop

LoggingCooktop::LoggingCooktop(TimerDelegate & timerDelegate) :
    Cooktop(timerDelegate, *this), mSurface1(timerDelegate, "Left"), mSurface2(timerDelegate, "Right")
{}

void LoggingCooktop::OnOnOffChanged(bool on)
{
    ChipLogProgress(DeviceLayer, "Cooktop: OnOnOffChanged -> %s", on ? "ON" : "OFF");
}

void LoggingCooktop::OnOffStartup(bool on)
{
    ChipLogProgress(DeviceLayer, "Cooktop: OnOffStartup -> %s", on ? "ON" : "OFF");
}

CHIP_ERROR LoggingCooktop::RegisterParts(EndpointIdAllocator & allocator, CodeDrivenDataModelProvider & provider)
{
    ReturnErrorOnFailure(mSurface1.Register(
        allocator.Allocate(), provider,
        EndpointComposition(GetEndpointId(), DataModel::EndpointCompositionPattern::kFullFamily, Span(&kSurface1Tag, 1))));
    ReturnErrorOnFailure(mSurface2.Register(
        allocator.Allocate(), provider,
        EndpointComposition(GetEndpointId(), DataModel::EndpointCompositionPattern::kFullFamily, Span(&kSurface2Tag, 1))));
    return CHIP_NO_ERROR;
}

void LoggingCooktop::UnregisterParts(CodeDrivenDataModelProvider & provider)
{
    // A surface whose registration was rolled back has no endpoint to remove: unregistering it
    // again would fail in RemoveEndpoint().
    if (mSurface2.GetEndpointId() != kInvalidEndpointId)
    {
        mSurface2.Unregister(provider);
    }
    if (mSurface1.GetEndpointId() != kInvalidEndpointId)
    {
        mSurface1.Unregister(provider);
    }
}

} // namespace chip::app
