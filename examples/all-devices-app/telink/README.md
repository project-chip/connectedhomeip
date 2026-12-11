# All Devices App for Telink

The Telink All Devices App demonstrates the code-driven Matter data model on
Telink development boards. The device type can be selected at runtime or at
build time. Only one device type is selected per node.

The application uses the common device implementations and adds support for
Telink buttons, LEDs, PWM and sensors. Device types without Telink-specific
hardware support use the common implementations, which may simulate device
behavior.

See the [All Devices App](../README.md) and the
[supported device types](../docs/supported_device_types.md) for more
information.

## Supported boards

| SoC    | Board                                                          | Transport |
| ------ | -------------------------------------------------------------- | --------- |
| B91    | `tlsr9518adk80d`                                               | Thread    |
| B92    | `tlsr9528a`, `tlsr9528a_retention`                             | Thread    |
| W91    | `tlsr9118bdk40d`                                               | Wi-Fi     |
| TL322x | `tl3228x`, `tl3228x_retention`                                 | Thread    |
| TL323x | `tl3238x`, `tl3238x_retention`                                 | Thread    |
| TL521x | `tl5218x`, `tl5218x_retention`                                 | Thread    |
| TL721x | `tl7218x`, `tl7218x_retention`, `tl7218x_ml7g`, `tl7218x_ml7m` | Thread    |

The table lists board targets, not tested device and board combinations. The
available flash, RAM and peripherals depend on the board. Use a device-specific
build if the full application does not fit.

## Build and flash

Run the following commands from the Matter SDK root in the Telink build
environment.

```bash
source ./scripts/activate.sh -p all,telink
```

Build for W91 (Wi-Fi) or TL721x (Thread):

```bash
./scripts/build/build_examples.py --target telink-tlsr9118bdk40d-all-devices build
./scripts/build/build_examples.py --target telink-tl7218x-all-devices build
```

### Device-specific builds

Use a device-specific target to reduce the size of the application:

```bash
./scripts/build/build_examples.py --target telink-tl7218x-all-devices-window-covering build
```

A single-device build uses its device key as the default type. A different
registered variant or a subset of device types can be selected when building
with `west`:

```bash
west build -b tl7218x -d out/all-devices-custom examples/all-devices-app/telink -- \
    '-DALL_DEVICES_ENABLED_DEVICES=window-covering;extended-color-light' \
    -DALL_DEVICES_DEFAULT_DEVICE=window-covering-curtain
```

`ALL_DEVICES_ENABLED_DEVICES` controls which device implementations are
included. `ALL_DEVICES_DEFAULT_DEVICE` selects the type to start when there is
no stored selection. The default must be a registered type in the resulting
firmware. An invalid default requires shell selection or a corrected build if
the shell is disabled.

### Flashing

The firmware is generated in `out/<target>/zephyr/merged.bin`. Use the Telink
flashing tool to program this file at address `0x000000`. For boards with `west`
flashing support, use:

```bash
west flash -d out/telink-tl7218x-all-devices --erase
```

Erase flash when changing the device configuration to avoid using persistent
data from a different device type. This also removes commissioning information.

## Device selection

Open the serial console (115200 baud):

```bash
screen /dev/ttyUSB0 115200
```

For a multi-device build without a default type, list and select a device before
commissioning:

```text
devtype list
devtype set window-covering
```

The application saves the selection and starts the Matter server. On subsequent
boots, the stored device type takes precedence over the build-time default.

The device type cannot be changed while the Matter server is running. To select
another type, perform a factory reset:

```text
matter device factoryreset
```

Alternatively, press the factory reset button three times within three seconds.
After reset, a build with a default type starts that type again. A build without
a default waits for a new `devtype set` command.

If a stored type is not included in the firmware, erase persistent storage.

## Commissioning

Use [CHIP Tool](../../chip-tool/README.md) to commission the device. The
examples below use node ID `1234` and the default test PIN and discriminator.
Use the onboarding information printed by your device if the credentials differ.

For Wi-Fi, set `SSID` and `PASSWORD` to your network credentials:

```bash
./chip-tool pairing ble-wifi 1234 "$SSID" "$PASSWORD" 20202021 3840
```

For Thread, use a Thread Border Router and set `DATASET` to its operational
dataset in hexadecimal (without the `hex:` prefix):

```bash
./chip-tool pairing ble-thread 1234 "hex:${DATASET}" 20202021 3840
```

The root node is on endpoint 0. The examples below use the application endpoint

1. Use the Descriptor cluster to inspect the endpoints and device types:

```bash
./chip-tool descriptor read parts-list 1234 0
./chip-tool descriptor read device-type-list 1234 1
```

## Device examples

The table lists device types with Telink-specific demo behavior. Use
`devtype list` to check which types are included in a shell-enabled build.

| Device type                                     | Demo behavior                                                                       |
| ----------------------------------------------- | ----------------------------------------------------------------------------------- |
| `on-off-light`                                  | LED on/off                                                                          |
| `dimmable-light`                                | LED on/off and brightness                                                           |
| `color-temperature-light`                       | Brightness and color temperature                                                    |
| `extended-color-light`                          | Brightness and color control                                                        |
| `window-covering`                               | Simulated lift and tilt with LED indication                                         |
| `contact-sensor`                                | Button-controlled contact state and LED indication                                  |
| `temperature-sensor`                            | Periodic temperature measurements                                                   |
| `air-quality-sensor`, `air-quality-sensor-full` | Temperature and humidity measurements, example air quality and concentration values |
| `on-off-light-switch`                           | Sends Toggle commands to bound lights                                               |
| `thermostat`                                    | Periodic local temperature updates                                                  |
| `smoke-co-alarm`                                | Manual and remote self-test                                                         |

For each example, select the corresponding device type and commission it as
described above. Factory reset before switching to another type.

### Lighting

Press the example action button (SW2 on boards with this button layout) to
toggle the light. On boards with PWM or WS2812 support, dimmable lights use the
available LED channels. Boards without PWM or WS2812 indicate only the on/off
state. Physical color output requires RGB hardware.

```bash
./chip-tool onoff on 1234 1
./chip-tool onoff off 1234 1
```

For a dimmable or color light:

```bash
./chip-tool levelcontrol move-to-level-with-on-off 127 0 0 0 1234 1
```

For a color temperature or extended color light:

```bash
./chip-tool colorcontrol move-to-color-temperature 250 0 0 0 1234 1
```

For an extended color light:

```bash
./chip-tool colorcontrol move-to-hue-and-saturation 85 254 0 0 0 1234 1
```

### Window covering

The `window-covering` type simulates lift and tilt movement. Other variants are
available through `devtype list`.

```bash
./chip-tool windowcovering go-to-lift-percentage 5000 1234 1
./chip-tool windowcovering read current-position-lift-percent100ths 1234 1
./chip-tool windowcovering go-to-tilt-percentage 7500 1234 1
./chip-tool windowcovering read current-position-tilt-percent100ths 1234 1
```

Read the position after movement completes. The expected values are 5000 and
7500 (50% lift and 75% tilt).

```bash
./chip-tool windowcovering up-or-open 1234 1
./chip-tool windowcovering down-or-close 1234 1
./chip-tool windowcovering stop-motion 1234 1
```

Send `stop-motion` while the covering is moving. The position should stop
changing. Where available, the red and green LED channels indicate lift and tilt
positions, respectively. Without PWM or WS2812, the application LED indicates
movement. These outputs are indicators, not motor control signals.

### Contact sensor

Press SW2 to simulate opening or closing the contact. The application LED
indicates the contact state.

```bash
./chip-tool booleanstate read state-value 1234 1
./chip-tool booleanstate subscribe state-value 0 60 1234 1
```

### Temperature sensor

The sensor manager updates the Temperature Measurement cluster every five
seconds. The Mars configuration uses the SHT3XD sensor; other configurations use
simulated readings.

```bash
./chip-tool temperaturemeasurement read measured-value 1234 1
./chip-tool temperaturemeasurement subscribe measured-value 0 10 1234 1
```

To build for the B91 Mars board with OTA support:

```bash
./scripts/build/build_examples.py --target telink-tlsr9518adk80d-all-devices-temperature-sensor-mars-ota build
```

### Air quality sensor

Temperature and humidity are updated every ten seconds or when SW2 is pressed.
The `air-quality-sensor-full` variant includes additional concentration
clusters. Air quality and concentration values are for demonstration only; no
gas or particulate sensor is used.

```bash
./chip-tool airquality read air-quality 1234 1
./chip-tool temperaturemeasurement read measured-value 1234 1
./chip-tool relativehumiditymeasurement read measured-value 1234 1
```

### Thermostat

The Thermostat cluster receives local temperature updates from the sensor
manager. The example does not control heating or cooling equipment.

```bash
./chip-tool thermostat read local-temperature 1234 1
./chip-tool thermostat read system-mode 1234 1
```

### Light switch

Commission the `on-off-light-switch` and a separate light on the same fabric.
Configure the light's access control and the switch's Binding cluster for the
On/Off cluster (ID 6), as described in the
[Light Switch example](../../light-switch-app/telink/README.md).

Press SW2 to send a Toggle command to the bound light. This example does not
implement the dimming button actions of the standalone light switch.

### Smoke CO alarm

Press SW2 or send a SelfTestRequest command to run a self-test:

```bash
./chip-tool smokecoalarm read expressed-state 1234 1
./chip-tool smokecoalarm self-test-request 1234 1
./chip-tool smokecoalarm subscribe test-in-progress 0 60 1234 1
```

This is a demo of the Smoke CO Alarm cluster, not a smoke or CO detection
device.

## Retention builds

Retention board targets enable power management and disable the Matter shell by
default. Use a single-device target or specify `ALL_DEVICES_DEFAULT_DEVICE` for
a custom multi-device build. The application starts the selected type without
shell input.

```bash
./scripts/build/build_examples.py --target telink-tl7218x_retention-all-devices-smoke-co-alarm build
```

Single-device retention builds use the following device-specific ICD defaults:

| Device type                             | Configuration                                          |
| --------------------------------------- | ------------------------------------------------------ |
| `smoke-co-alarm`                        | `CONFIG_CHIP_ICD_LIT_SUPPORT=y`                        |
| `contact-sensor`, `on-off-light-switch` | Slow poll interval: 7500 ms; idle mode duration: 900 s |

Use the factory reset button to clear commissioning data when the shell is not
available. The configured default type starts again after reset.

## OTA

Use the `ota` build option to enable the Matter OTA Requestor. For example:

```bash
./scripts/build/build_examples.py --target telink-tl7218x-all-devices-window-covering-ota-compress-lzma-factory-data build
```

The OTA Requestor is on endpoint 0. The build generates `merged.bin` for initial
flashing and `matter.ota` for the OTA Provider. Use an update image with a
higher software version and the same device configuration.

See
[OTA with Linux OTA Provider](../../lighting-app/telink/README.md#ota-with-linux-ota-provider)
for the provider setup and update procedure.
