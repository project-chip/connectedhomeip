/*
 *    Copyright (c) 2026 Project CHIP Authors
 *    All rights reserved.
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
#include "TermHandling.h"

#include <csignal>
#include <lib/support/CodeUtils.h>
#include <lib/support/Span.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/PosixSignalWatcher.h>

namespace chip::app {

namespace {

chip::System::PosixSignalWatcher gTerminateSignalWatcher;
void (*gTerminateHandler)(int) = nullptr;

} // namespace

void SetTerminateHandler(void (*handler)(int))
{
    ClearTerminateHandler();
    if (handler == nullptr)
    {
        return;
    }

    gTerminateHandler    = handler;
    const int kSignals[] = { SIGINT, SIGTERM };
    LogErrorOnFailure(gTerminateSignalWatcher.Start(chip::DeviceLayer::SystemLayerSockets(), chip::Span<const int>(kSignals),
                                                    [](int signum, intptr_t) {
                                                        if (gTerminateHandler != nullptr)
                                                        {
                                                            gTerminateHandler(signum);
                                                        }
                                                    }));
}

void ClearTerminateHandler()
{
    gTerminateSignalWatcher.Stop();
    gTerminateHandler = nullptr;
}

} // namespace chip::app
