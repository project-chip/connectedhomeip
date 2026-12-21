# ESP-Hosted Instruction

For SoCs that do not include a built-in Wi-Fi radio (such as the ESP32-P4), it
is still possible to run Matter-over-Wi-Fi by using the
[esp-hosted](https://github.com/espressif/esp-hosted) component together with a
slave Wi-Fi and Bluetooth co-processor.

The following guide describes how to setup esp-hosted and configure the slave
co-processor for
[ESP32-P4 Function_EV_Board](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32p4/esp32-p4-function-ev-board/index.html).

## Add ESP-Hosted to the application

The application declares ESP-Hosted and esp_wifi_remote in its
`main/idf_component.yml`. The Matter SDK does not depend on a version itself; it
uses ESP-Hosted's headers when the application includes the component.
ESP-Hosted 3.x is required (ESP-IDF v5.5 or later). As in the all-clusters-app
and lighting-app examples:

```yaml
dependencies:
    espressif/esp_hosted:
        version: "3.1.0"
        rules:
            - if: "target in [esp32p4]"

    espressif/esp_wifi_remote:
        version: "1.6.5"
        rules:
            - if: "target in [esp32p4]"
```

## Setup the slave co-processor

Please refer to the
[Configure and flash the co-processor](https://github.com/espressif/esp-hosted-mcu/blob/main/docs/getting-started-mcu.md#12-configure-and-flash-the-co-processor)
section (SDIO) for detailed instructions on flashing the slave co-processor
firmware to the ESP32-C6 on the ESP32-P4 Function_EV_Board.

An ESP-Hosted 3.x host also works with co-processor firmware 1.x and 2.x, but
upgrading the co-processor to 3.x is recommended. See the
[ESP-Hosted migration guide](https://github.com/espressif/esp-hosted-mcu/blob/main/docs/migration.md).

## Bluetooth over ESP-Hosted

Bluetooth on the co-processor is enabled with
`CONFIG_ESP_HOSTED_HOST_FEAT_BT=y`, together with NimBLE on the host
(`CONFIG_BT_NIMBLE_ENABLED=y`, `CONFIG_BT_NIMBLE_TRANSPORT_UART=n`). The Matter
SDK then brings up the co-processor's Bluetooth controller and binds NimBLE to
ESP-Hosted's HCI transport before BLE starts.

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
