/*
 *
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

#include "DisplayBoard.h"

#include <bsp/esp-bsp.h>

namespace DisplayBoard {
namespace {

// bsp_display_lock() treats 0 as "wait indefinitely".
constexpr uint32_t kWaitForever = 0;

} // namespace

lv_display_t * Start()
{
    // The BSP default (two 50-row buffers, 64kB) exhausts internal DMA RAM and
    // the NimBLE HCI buffer allocation then fails. One 20-row buffer (12.8kB)
    // leaves that memory to the BLE, WiFi and Matter stacks.
    bsp_display_cfg_t cfg = {
        .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size   = BSP_LCD_H_RES * 20,
        .double_buffer = false,
        .flags = {
            .buff_dma    = true,
            .buff_spiram = false,
        },
    };
    return bsp_display_start_with_config(&cfg);
}

bool Lock()
{
    return bsp_display_lock(kWaitForever);
}

void Unlock()
{
    bsp_display_unlock();
}

int32_t EdgeInset()
{
    return 0;
}

void SetBrightness(int percent)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_display_brightness_set(percent));
}

const char * BoardName()
{
    return "M5Stack Core2";
}

} // namespace DisplayBoard
