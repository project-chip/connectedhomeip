/*
 *   Copyright (c) 2023 Project CHIP Authors
 *   All rights reserved.
 *
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 *
 */

#pragma once

#include "WebSocketServerDelegate.h"

#include <lib/core/Optional.h>
#include <lib/support/CHIPMem.h>

#include <string>

/// WebSocket server that supports one client at a time.
///
/// A new connection replaces the current client, even if the earlier one stays connected.
class WebSocketServer : public WebSocketServerDelegate
{
public:
    CHIP_ERROR Run(chip::Optional<uint16_t> port, WebSocketServerDelegate * delegate);
    void Send(const char * msg);
    void Stop();

    bool OnWebSocketMessageReceived(char * msg) override;

private:
    bool mRunning;
    struct lws_context * mContext       = nullptr;
    WebSocketServerDelegate * mDelegate = nullptr;
};
