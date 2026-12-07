# All Devices App for Telink

This example demonstrates the code-driven Matter data model on Telink platforms.
A device type is selected at runtime using the shell, without rebuilding the
application. The selection is saved in persistent storage and restored on the
next boot.

The example uses the common device implementations, which may simulate device
behavior rather than control physical hardware. See the
[All Devices App](../README.md) for the architecture and common usage.

## Build

From the Matter SDK root, activate the build environment:

```bash
source ./scripts/activate.sh -p all,telink
```

Build for your development board. For example:

```bash
./scripts/build/build_examples.py --target telink-tlsr9518adk80d-all-devices build
```

For TLSR9118 (Wi-Fi):

```bash
./scripts/build/build_examples.py --target telink-tlsr9118bdk40d-all-devices build
```

The build output is located in `out/telink-<board>-all-devices/`. The application
binary is `zephyr/merged.bin` in that directory.

Flash the board using the appropriate Telink flashing procedure. For boards with
west flashing support, run from the build directory:

```bash
west flash --erase
```

Erasing flash removes previously stored device configuration and commissioning
information.

## Build for a specific device type

To build an application with a smaller set of device types, use a device-specific
build target. For example:

```bash
./scripts/build/build_examples.py --target telink-tlsr9118bdk40d-all-devices-window-covering build
./scripts/build/build_examples.py --target telink-tlsr9518adk80d-all-devices-on-off-light build
```

If the build enables a single device key that matches a registered device type,
the application starts with that type on the first boot. Otherwise select a type
using the shell. A stored device type takes precedence on subsequent boots.

When building directly with west, `ALL_DEVICES_ENABLED_DEVICES` selects a
semicolon-separated list of device keys. `ALL_DEVICES_DEFAULT_DEVICE` can be used
to select a particular registered type, including a variant of an enabled device.
For example, from the SDK root in the activated Telink Zephyr environment:

```bash
west build -b tlsr9118bdk40d -d out/window-covering-curtain \
    examples/all-devices-app/telink -- \
    -DALL_DEVICES_ENABLED_DEVICES=window-covering \
    -DALL_DEVICES_DEFAULT_DEVICE=window-covering-curtain
```

An invalid default is reported at startup and the application waits for shell
selection. Erase the application storage before flashing a build with a different
device configuration.

## Device selection

Open the serial shell, for example:

```bash
screen /dev/ttyUSB0 115200
```

Without a build-time default or a stored selection, the application waits for a
device type to be selected. List the device types included in the running firmware:

```text
devtype list
```

Select one of the listed types:

```text
devtype set <device-type>
```

The Matter server starts and prints the onboarding information. The selection
is restored automatically on subsequent boots. `devtype list` is also available
after the server has started and does not change the selected device type.

To change the device type, factory reset the device (this removes commissioning
information):

```text
matter device factoryreset
```

After the device reboots, select the new type if no build-time default is set.
If it does not reboot automatically, use `telink reboot`. To change the default,
rebuild and flash the application.

## Example device types

The following examples use device types provided by the common application.
Use `devtype list` to confirm availability in your build. Select only one type
at a time; factory reset before switching to another type.

| Demo | Shell command |
| --- | --- |
| Window covering (lift and tilt) | `devtype set window-covering` |
| On/off light | `devtype set on-off-light` |
| Dimmable light | `devtype set dimmable-light` |
| Contact sensor | `devtype set contact-sensor` |
| Temperature sensor | `devtype set temperature-sensor` |
| Simulated temperature sensor | `devtype set temperature-sensor-simulated` |
| On/off light switch | `devtype set on-off-light-switch` |

## Commissioning

Use the setup PIN and discriminator printed by the application. The following
commands use the default example credentials and assign node ID 1234.

Wi-Fi:

```bash
./chip-tool pairing ble-wifi 1234 <ssid> <password> 20202021 3840
```

Thread (set `DATASET` to the operational dataset in hexadecimal):

```bash
./chip-tool pairing ble-thread 1234 hex:${DATASET} 20202021 3840
```

## Lighting

The `on-off-light` and `dimmable-light` device types use the board LED. On
boards with PWM or WS2812 support, the red channel is used. On other boards,
the application LED indicates the on/off state without dimming.

After commissioning a light (endpoint 1):

```bash
./chip-tool onoff on 1234 1
./chip-tool onoff off 1234 1
```

For `dimmable-light`, set the level with on/off control:

```bash
./chip-tool levelcontrol move-to-level-with-on-off 127 0 0 0 1234 1
```

## Quick test: Window Covering

Select `window-covering` on a factory-reset device and commission it as above.
For this single-device configuration the window covering is on endpoint 1.

```bash
./chip-tool descriptor read device-type-list 1234 1
./chip-tool windowcovering read feature-map 1234 1
./chip-tool windowcovering go-to-lift-percentage 5000 1234 1
./chip-tool windowcovering read current-position-lift-percent100ths 1234 1
```

The lift command requests 50% of the travel range. Allow the simulated movement
to complete before reading the position. The expected final value is 5000.
This tests the Matter cluster behavior, not a physical motor or position sensor.

On boards with PWM or WS2812 support, the red and green PWM channels indicate
the current lift and tilt positions, respectively, where the channels are
available. On other boards, the application LED indicates movement.

To check opening, closing, tilt and stopping (for the lift-and-tilt variant):

```bash
./chip-tool windowcovering up-or-open 1234 1
./chip-tool windowcovering down-or-close 1234 1
./chip-tool windowcovering stop-motion 1234 1
./chip-tool windowcovering go-to-tilt-percentage 5000 1234 1
./chip-tool windowcovering read current-position-tilt-percent100ths 1234 1
```

Send `stop-motion` before the movement finishes. The current position should
stop changing. The PWM indication remains at the current position, or the
application LED turns off on boards without PWM or WS2812. The LEDs are only
demo indicators, not motor control signals.

## Temperature Measurement

The `temperature-sensor` device type uses the Telink sensor manager to update
its measured value every 5 seconds. On the Mars board it reads the SHT3XD
sensor. On other boards it uses the simulated readings from the sensor manager.

Build for B91 Mars with Matter OTA:

```bash
./scripts/build/build_examples.py --target telink-tlsr9518adk80d-all-devices-temperature-sensor-mars-ota build
```

After commissioning:

```bash
./chip-tool temperaturemeasurement read measured-value 1234 1
./chip-tool temperaturemeasurement subscribe measured-value 0 10 1234 1
```

## OTA

To build the window covering example with Matter OTA, LZMA compression and
factory data:

```bash
./scripts/build/build_examples.py --target telink-tl3228x-all-devices-window-covering-ota-compress-lzma-factory-data build
```

The OTA Requestor is registered on endpoint 0 when OTA is enabled.

For more examples and testing instructions, see the
[common testing guide](../docs/testing.md).
