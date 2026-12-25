#pragma once

#include <lib/core/DataModelTypes.h>
#include <adm/adm_ayla_base.h>
#include <adm/adm_local_control.h>

void emberAfAylaBaseClusterShutdownCallback(chip::EndpointId endpoint);
void emberAfAylaLocalControlClusterShutdownCallback(chip::EndpointId endpoint);
