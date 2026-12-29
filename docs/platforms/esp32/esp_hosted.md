# ESP-Hosted Instruction

For SoCs that do not include a built-in Wi-Fi radio (such as the ESP32-P4), it
is still possible to run Matter-over-Wi-Fi by using the
[esp-hosted](https://github.com/espressif/esp-hosted) component together with a
slave Wi-Fi and Bluetooth co-processor.

The following guide describes how to setup esp-hosted and configure the slave
co-processor for
[ESP32-P4 Function_EV_Board](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32p4/esp32-p4-function-ev-board/index.html).

## Add ESP-Hosted to the application

The Matter SDK does not depend on a version of ESP-Hosted itself; it uses the
headers of ESP-Hosted when the application includes the component. ESP-Hosted 3.x
is required (ESP-IDF v5.5 or later). Add ESP-Hosted and `esp_wifi_remote` to the
application, in its project directory:

```
idf.py add-dependency "espressif/esp_hosted^3.1.0"
idf.py add-dependency "espressif/esp_wifi_remote^1.6.5"
```

This adds both to `main/idf_component.yml` for every target. An application that
also builds for SoCs with built-in Wi-Fi limits them to the ESP32-P4 with a rule
there, as the all-clusters-app, all-devices-app and lighting-app examples do.

## Setup the slave co-processor

Please refer to the
[Configure and flash the co-processor](https://github.com/espressif/esp-hosted-mcu/blob/main/docs/getting-started-mcu.md#12-configure-and-flash-the-co-processor)
section (SDIO) for detailed instructions on flashing the slave co-processor
firmware to the ESP32-C6 on the ESP32-P4 Function_EV_Board.

An ESP-Hosted 3.x host also works with co-processor firmware 1.x and 2.x, but
upgrading the co-processor to 3.x is recommended. See the
[ESP-Hosted migration guide](https://github.com/espressif/esp-hosted-mcu/blob/main/docs/migration.md).

## Bluetooth over ESP-Hosted

On the host, Bluetooth over ESP-Hosted is enabled with
`CONFIG_ESP_HOSTED_HOST_FEAT_BT=y`, together with NimBLE
(`CONFIG_BT_NIMBLE_ENABLED=y`, `CONFIG_BT_NIMBLE_TRANSPORT_UART=n`). The Matter
SDK then brings up the Bluetooth controller on the co-processor and binds NimBLE
to the HCI transport of ESP-Hosted before BLE starts.

The co-processor firmware must have Bluetooth enabled as well: it is off by
default in ESP-Hosted 3.x co-processor builds. Start from the
[Wi-Fi and Bluetooth co-processor example](https://github.com/espressif/esp-hosted-mcu/tree/main/examples/bluetooth/esp_hosted_nimble/bleprph_wifi_coex/cp),
or set these options in the co-processor project:

```
CONFIG_ESP_HOSTED_CP_FEAT_BT=y
CONFIG_ESP_HOSTED_CP_BT_ENABLED=y
CONFIG_ESP_HOSTED_CP_FEAT_BT_HCI_VHCI=y
CONFIG_BT_ENABLED=y
CONFIG_BT_CONTROLLER_ONLY=y
```

An application moving from ESP-Hosted 2.x replaces
`CONFIG_ESP_HOSTED_ENABLE_BT_NIMBLE=y` and `CONFIG_ESP_HOSTED_NIMBLE_HCI_VHCI=y`
with `CONFIG_ESP_HOSTED_HOST_FEAT_BT=y`: the 2.x options were removed in 3.0,
and the build stops with an error if one is still set.

## Build Matter firmware for Host MCU

The [all-clusters-app](../../../examples/all-clusters-app/esp32/README.md)
example can be used as the Matter firmware for ESP32-P4. After flashing the
slave co-processor, set the target, build and flash the firmware as shown below:

```
idf.py set-target esp32p4
idf.py build
idf.py -p <port> erase-flash flash monitor
```

Once flashed, the device can be commissioned by a Matter commissioner.
