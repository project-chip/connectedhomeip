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

## Device selection

Open the serial shell, for example:

```bash
screen /dev/ttyUSB0 115200
```

On the first boot, the application waits for a device type to be selected.
List the device types included in the running firmware:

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

After the device reboots, select the new type. If it does not reboot
automatically, use `telink reboot`.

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

For more examples and testing instructions, see the
[common testing guide](../docs/testing.md).
