# Matter Telink Lock Example Application

The Telink Lock Example shows the functionality of a remote control door-lock
device with one basic bolt. It uses button to test changing the lock and device
states and LEDs to show the state of these changes. You can use this example as
a reference for creating your own application.

Aliro support is disabled by default. To enable it, see
[Aliro support](#aliro-support).

![Telink B91 EVK](http://wiki.telink-semi.cn/wiki/assets/Hardware/B91_Generic_Starter_Kit_Hardware_Guide/connection_chart.png)

## Supported devices

The example supports building and running on the following devices:

| Board/SoC                                                                                                                                                              | Build target                                                  | Zephyr Board Info                                                                                                 |
| ---------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------- |
| [B91](https://wiki.telink-semi.cn/wiki/Hardware/B91_Generic_Starter_Kit_Hardware_Guide) [TLSR9518ADK80D](https://wiki.telink-semi.cn/wiki/chip-series/TLSR951x-Series) | `tlsr9518adk80d`, `tlsr9518adk80d-mars`, `tlsr9518adk80d-usb` | [TLSR9518ADK80D](https://github.com/telink-semi/tl_zephyr/blob/develop/boards/riscv/tlsr9518adk80d/doc/index.rst) |
| [B92](https://wiki.telink-semi.cn/wiki/Hardware/B92_Generic_Starter_Kit_Hardware_Guide) [TLSR9528A](https://wiki.telink-semi.cn/wiki/chip-series/TLSR952x-Series)      | `tlsr9528a`, `tlsr9528a_retention`                            | [TLSR9528A](https://github.com/telink-semi/tl_zephyr/blob/develop/boards/riscv/tlsr9528a/doc/index.rst)           |
| [W91](https://wiki.telink-semi.cn/wiki/Hardware/W91_Generic_Starter_Kit_Hardware_Guide) [TLSR9118BDK40D](https://wiki.telink-semi.cn/wiki/chip-series/TLSR911x-Series) | `tlsr9118bdk40d`                                              | [TLSR9118BDK40D](https://github.com/telink-semi/tl_zephyr/blob/develop/boards/riscv/tlsr9118bdk40d/doc/index.rst) |

## Build and flash

1. Run the Docker container:

    ```bash
    $ docker run -it --rm -v $PWD:/host -w /host ghcr.io/project-chip/chip-build-telink:$(wget -q -O - https://raw.githubusercontent.com/project-chip/connectedhomeip/master/.github/workflows/examples-telink.yaml 2> /dev/null | grep chip-build-telink | awk -F: '{print $NF}' | head -n1)
    ```

    The default Docker container includes the recommended Zephyr version, as
    specified in:

    ```bash
    $ integrations/docker/images/stage-2/chip-build-telink/Dockerfile
    ```

    You can check the compatible Docker image version in:

    ```bash
    $ .github/workflows/examples-telink.yaml
    ```

2. Activate the build environment:

    ```bash
    $ source ./scripts/activate.sh -p all,telink
    ```

3. Build the example (replace _<build_target>_ with your board name, see
   [Supported devices](#supported-devices)):

    ```bash
    $ west build -b <build_target>
    ```

    Also use key `-DFLASH_SIZE`, if your board has memory size different from 2
    MB, for example, `-DFLASH_SIZE=1m` or `-DFLASH_SIZE=4m`:

    ```bash
    $ west build -b <build_target> -- -DFLASH_SIZE=4m
    ```

    You can find the target built file called **_zephyr.bin_** under the
    **_build/zephyr_** directory.

4. Flash binary:

    ```
    $ west flash --erase
    ```

## Usage

### UART

To get output from device, connect UART to following pins:

| Name | Pin                           |
| :--: | :---------------------------- |
|  RX  | PB3 (pin 17 of J34 connector) |
|  TX  | PB2 (pin 16 of J34 connector) |
| GND  | GND                           |

Baud rate: 115200 bits/s

### Buttons

The following buttons are available on **tlsr9518adk80d** board:

| Name     | Function               | Description                                                                                                                                       |
| :------- | :--------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------ |
| Button 1 | Factory reset          | Perform factory reset to forget currently commissioned Thread network and return to a decommissioned state (to activate, push the button 3 times) |
| Button 2 | Lock control           | Manually triggers the bolt lock state                                                                                                             |
| Button 3 | Thread start           | Commission thread with static credentials and enables the Thread on device                                                                        |
| Button 4 | Open commission window | The button is opening commissioning window to perform commissioning over BLE                                                                      |

### LEDs

#### Indicate current state of Thread network

**Red** LED indicates current state of Thread network. It is able to be in
following states:

| State                       | Description                                                                  |
| :-------------------------- | :--------------------------------------------------------------------------- |
| Blinks with short pulses    | Device is not commissioned to Thread, Thread is disabled                     |
| Blinks with frequent pulses | Device is commissioned, Thread enabled. Device trying to JOIN thread network |
| Blinks with wide pulses     | Device commissioned and joined to thread network as CHILD                    |

#### Indicate identify of device

**Green** LED used to identify the device. The LED starts blinking when the
Identify command of the Identify cluster is received. The command's argument can
be used to specify the the effect. It is able to be in following effects:

| Effect                          | Description                                                                  |
| :------------------------------ | :--------------------------------------------------------------------------- |
| Blinks (200 ms on/200 ms off)   | Blink (`Clusters::Identify::EffectIdentifierEnum::kBlink`)                   |
| Breathe (during 1000 ms)        | Breathe (`Clusters::Identify::EffectIdentifierEnum::kBreathe`)               |
| Blinks (50 ms on/950 ms off)    | Okay (`Clusters::Identify::EffectIdentifierEnum::kOkay`)                     |
| Blinks (1000 ms on/1000 ms off) | Channel Change ( `Clusters::Identify::EffectIdentifierEnum::kChannelChange`) |
| Blinks (950 ms on/50 ms off)    | Finish ( `Clusters::Identify::EffectIdentifierEnum::kFinishEffect`)          |
| LED off                         | Stop (`Clusters::Identify::EffectIdentifierEnum::kStopEffect`)               |

#### Indicate current Lock state

**White** LED shows current state of Lock

### CHIP tool commands

1. Build
   [chip-tool cli](https://github.com/project-chip/connectedhomeip/blob/master/examples/chip-tool/README.md)

2. Pair with device

    ```
    ${CHIP_TOOL_DIR}/chip-tool pairing ble-thread ${NODE_ID} hex:${DATASET} ${PIN_CODE} ${DISCRIMINATOR}
    ```

    Example:

    ```
    ./chip-tool pairing ble-thread 1234 hex:0e080000000000010000000300000f35060004001fffe0020811111111222222220708fd61f77bd3df233e051000112233445566778899aabbccddeeff030e4f70656e54687265616444656d6f010212340410445f2b5ca6f2a93a55ce570a70efeecb0c0402a0fff8 20202021 3840
    ```

### OTA with Linux OTA Provider

OTA feature enabled by default only for ota-requestor-app example. To enable OTA
feature for another Telink example:

-   set CONFIG_CHIP_OTA_REQUESTOR=y in corresponding "prj.conf" configuration
    file.

After build application with enabled OTA feature, use next binary files:

-   merged.bin - main binary to flash PCB (Use at least 2MB PCB).
-   matter.ota - binary for OTA Provider

All binaries has the same SW version. To test OTA “matter.ota” should have
higher SW version than base SW. Set CONFIG_CHIP_DEVICE_SOFTWARE_VERSION=2 in
corresponding “prj.conf” conﬁguration file.

Usage of OTA:

-   Build the [Linux OTA Provider](../../ota-provider-app/linux)

    ```
    ./scripts/examples/gn_build_example.sh examples/ota-provider-app/linux out/ota-provider-app chip_config_network_layer_ble=false
    ```

-   Run the Linux OTA Provider with OTA image.

    ```
    ./chip-ota-provider-app -f matter.ota
    ```

-   Provision the Linux OTA Provider using chip-tool

    ```
    ./chip-tool pairing onnetwork ${OTA_PROVIDER_NODE_ID} 20202021
    ```

    here:

    -   \${OTA_PROVIDER_NODE_ID} is the node id of Linux OTA Provider

-   Configure the ACL of the ota-provider-app to allow access

    ```
    ./chip-tool accesscontrol write acl '[{"fabricIndex": 1, "privilege": 5, "authMode": 2, "subjects": [112233], "targets": null}, {"fabricIndex": 1, "privilege": 3, "authMode": 2, "subjects": null, "targets": null}]' ${OTA_PROVIDER_NODE_ID} 0
    ```

    here:

    -   \${OTA_PROVIDER_NODE_ID} is the node id of Linux OTA Provider

-   Use the chip-tool to announce the ota-provider-app to start the OTA process

    ```
    ./chip-tool otasoftwareupdaterequestor announce-otaprovider ${OTA_PROVIDER_NODE_ID} 0 0 0 ${DEVICE_NODE_ID} 0
    ```

    here:

    -   \${OTA_PROVIDER_NODE_ID} is the node id of Linux OTA Provider
    -   \${DEVICE_NODE_ID} is the node id of paired device

Once the transfer is complete, OTA requestor sends ApplyUpdateRequest command to
OTA provider for applying the image. Device will restart on successful
application of OTA image.

## Aliro support

With Aliro enabled, the example demonstrates Matter door lock credential
provisioning and Aliro NFC access on `tl3238x`. The application is commissioned
over Matter BLE, operates on a Thread network, and uses a `CLRC663` NFC reader
for Aliro standard transactions.

Enable Aliro with `-DTELINK_ENABLE_ALIRO=y`. The application uses
`prj_aliro.conf` for both supported boards, with board-specific transport
defaults in `Kconfig.aliro`. On `tl7218x`, BLE and BLE + UWB flows are enabled
by default. The default BLE + UWB configuration requires the external SR150
module. The BLE configuration previously completed an authenticated RKE
transaction with the CSA Aliro Test Tool while Matter remained operational over
Thread.

Matter owns the device lifecycle, BLE commissioning, Thread networking, and
Matter persistence. The Aliro SDK is linked as a library and uses the same
Zephyr Bluetooth host as Matter; it does not initialize or own a second BLE
stack.

### TL7218X flash layout

Aliro uses application-specific flash overlays for 2 MiB and 4 MiB flash, with a
dedicated read-only `uwb-fw` partition for the SR150 firmware. The firmware is
extracted from the SDK during the build, verified before loading into the SR150,
and included in `merged.bin` rather than the Matter OTA image.

Partition offsets and sizes (in bytes, hexadecimal):

| Partition       | 2 MiB (no OTA)       | 2 MiB (LZMA OTA)     | 4 MiB (no OTA)       | 4 MiB (LZMA OTA)      |
| --------------- | -------------------- | -------------------- | -------------------- | --------------------- |
| MCUboot         | —                    | `0x0 / 0x16000`      | —                    | `0x0 / 0x16000`       |
| Application     | `0x0 / 0x1B9000`     | `0x16000 / 0x10A000` | `0x0 / 0x3B9000`     | `0x16000 / 0x1C3000`  |
| UWB firmware    | `0x1B9000 / 0x38000` | `0x120000 / 0x38000` | `0x3B9000 / 0x38000` | `0x1D9000 / 0x38000`  |
| Factory data    | `0x1F1000 / 0x1000`  | `0x158000 / 0x1000`  | `0x3F1000 / 0x1000`  | `0x211000 / 0x1000`   |
| Matter settings | `0x1F2000 / 0xC000`  | `0x159000 / 0xC000`  | `0x3F2000 / 0xC000`  | `0x212000 / 0xC000`   |
| OTA secondary   | —                    | `0x165000 / 0x99000` | —                    | `0x21E000 / 0x1E0000` |
| Vendor data     | `0x1FE000 / 0x2000`  | `0x1FE000 / 0x2000`  | `0x3FE000 / 0x2000`  | `0x3FE000 / 0x2000`   |

Matter OTA with LZMA is supported by both flash layouts. The 2 MiB layout has
limited space for future application growth. OTA and LZMA compression remain
disabled by default. TL3238X and standard Matter lock flash layouts are
unchanged.

When switching from an older layout, or between flash layouts, use a clean flash
with `merged.bin` and commission the accessory again. Settings and factory data
are not migrated. Regenerate factory data if used and preserve vendor data when
erasing flash.

Matter OTA does not update the `uwb-fw` partition. OTA images must use the same
flash layout and SR150 firmware as the installed image. If the SR150 firmware
changes, flash a new `merged.bin`.

### Supported devices

| Board/SoC | Build target | NFC reader                | Zephyr Board Info                                                                                         |
| :-------- | :----------- | :------------------------ | :-------------------------------------------------------------------------------------------------------- |
| TL3238X   | `tl3238x`    | `CLRC663`                 | [TL3238X](https://github.com/telink-semi/zephyr/tree/telink_aliro_baza_zephyr_4.1.0/boards/telink/tl323x) |
| TL7218X   | `tl7218x`    | Not used by BLE transport | [TL7218X](https://github.com/telink-semi/zephyr/tree/pre_release-v1.2-v4.1-branch/boards/telink/tl721x)   |

The original Aliro NFC configuration was tested with Telink Zephyr revision
`69f4e4ebf0f607c1808e6f5ff7e91c6f6c531a29`, Telink HAL revision
`ce77c8f74d7e99a75d755dd4c3b43c859cb00b1b`, and Zephyr SDK 0.17.0. These
revisions describe the validated TL3238X NFC configuration. The TL7218X BLE
configuration requires the Telink concurrent BLE/Thread Zephyr branch and its
matching HAL revision.

### Implemented functionality

-   Matter commissioning over BLE and normal operation over Thread.
-   Two Matter fabrics with four access-control entries per fabric.
-   A Door Lock endpoint with User, Aliro Provisioning, and Aliro BLE/UWB
    features.
-   Six users, two PIN credentials, three Aliro issuer keys, and six combined
    Aliro endpoint keys of both eviction types.
-   `CLRC663` low-power card detection using a GPIO interrupt, followed by an
    Aliro standard NFC transaction.
-   Authorization of the authenticated Aliro endpoint key against an occupied
    Matter lock user before accepting the requested lock action.
-   A simulated lock actuator controlled by Matter, NFC, or a button.

Apple Home has been used to commission the device, provision a Home Key in Apple
Wallet, and unlock the simulated Matter lock through the `CLRC663` reader.

### Apple Home commissioning and NFC unlock flow

The following sequence is intended to document the tested Apple Home flow from
initial Matter commissioning through an Aliro NFC unlock.

#### 1. Add the Matter accessory

Open the Apple Home accessory setup flow and scan the Matter QR code, or enter
the manual setup code. At this stage the lock is discovered through Matter BLE
commissioning.

|                               |                                |
| :---------------------------: | :----------------------------: |
| ![Left](./images/photo_1.jpg) | ![Right](./images/photo_2.jpg) |

#### 2. Commission the lock, finish accessory and Home Key setup

Apple Home establishes the commissioning session, provisions the Thread
operational credentials, and adds the lock to the selected home.

|                               |                                 |                                |
| :---------------------------: | :-----------------------------: | :----------------------------: |
| ![Left](./images/photo_3.jpg) | ![Center](./images/photo_4.jpg) | ![Right](./images/photo_5.jpg) |

Complete the accessory name and room selection. Apple Home then provisions the
Aliro reader configuration, issuer credentials, endpoint credentials, and lock
users required for Home Key operation. | | | | :---: | :---: | |
![Left](./images/photo_6.jpg) | ![Right](./images/photo_7.jpg) |

#### 3. Confirm the commissioned lock

Confirm that the lock appears in Apple Home and is reachable on the network. | |
| | :---: | :---: | | ![Left](./images/photo_8.jpg) |
![Right](./images/photo_9.jpg) |

#### 4. Unlock with the Home Key in Apple Wallet over NFC

Present the iPhone containing the Home Key to the `CLRC663` NFC reader. This is
an Aliro NFC transaction; Matter BLE is not used. The application authenticates
the endpoint key, verifies that it belongs to an occupied Matter lock user,
performs the requested unlock action, and reports the updated Door Lock state
over Thread. Apple Wallet confirms the transaction, and Apple Home displays the
lock as unlocked.

|                                |                                 |
| :----------------------------: | :-----------------------------: |
| ![Left](./images/photo_10.jpg) | ![Right](./images/photo_11.jpg) |

### Build and flash with Aliro

Build flow of this application doesn't change much from any other Telink example
apps. Initial Matter/Zephyr environment setup is mostly the same as in
[Telink Developer's Guide](https://doc.telink-semi.cn/doc/en/software/res/sdk/matter/telink_matter_developer_guide_en/).
You just need to checkout specific branch of Zephyr using current Matter
revision.

1. Prepare the connectedhomeip and Telink Zephyr build environment. The Zephyr
   workspace must include the `tl3238x` board and the Telink HAL revisions noted
   above.

2. Activate the Matter build environment from the connectedhomeip root:

    ```bash
    source scripts/activate.sh -p all,telink
    ```

3. Build the application from the connectedhomeip root.

    Aliro NFC transport on TL3238X:

    ```bash
    west build -p always -b tl3238x -d build-tl3238x-nfc examples/lock-app/telink -- -DTELINK_ENABLE_ALIRO=y
    ```

    Aliro BLE/BLE + UWB on TL7218X requires the matching Telink concurrent
    BLE/Thread Zephyr, HAL, and controller revisions:

    ```bash
    west build -p always -b tl7218x -d build-tl7218x-ble examples/lock-app/telink -- -DTELINK_ENABLE_ALIRO=y
    ```

    To enable Matter OTA, LZMA compression, and factory data on TL7218X with 2
    MiB flash (use `-DFLASH_SIZE=4m` for 4 MiB):

    ```bash
    west build -p always -b tl7218x -d build-tl7218x-aliro-ota \
        examples/lock-app/telink -- \
        -DTELINK_ENABLE_ALIRO=y \
        -DFLASH_SIZE=2m \
        -DCONFIG_CHIP_OTA_REQUESTOR=y \
        -DCONFIG_COMPRESS_LZMA=y \
        -DCONFIG_CHIP_FACTORY_DATA=y \
        -DCONFIG_CHIP_FACTORY_DATA_BUILD=y \
        -DCONFIG_CHIP_FACTORY_DATA_MERGE_WITH_FIRMWARE=y \
        -DCONFIG_CHIP_DEVICE_SOFTWARE_VERSION=1
    ```

    For the OTA target image, repeat the build with a separate build directory
    and `-DCONFIG_CHIP_DEVICE_SOFTWARE_VERSION=2`. Keep the same flash layout,
    signing configuration, product identifiers and SR150 firmware.

    The build downloads the latest released Aliro SDK by default.

    Select another SDK using a CMake argument:

    | Argument                                                | SDK source                    |
    | ------------------------------------------------------- | ----------------------------- |
    | `-DTELINK_ALIRO_SDK_VERSION=latest`                     | Latest release (default)      |
    | `-DTELINK_ALIRO_SDK_VERSION=master`                     | Latest published master build |
    | `-DTELINK_ALIRO_SDK_VERSION=v1.4.0`                     | Specific release              |
    | `-DTELINK_ALIRO_SDK_VERSION=<commit-sha>`               | Specific commit (full SHA)    |
    | `-DTELINK_ALIRO_SDK_URL=<archive-url>`                  | Custom SDK archive            |
    | `-DFETCHCONTENT_SOURCE_DIR_TELINK_ALIRO=/path/to/aliro` | Local sources                 |

    Local sources take precedence over a custom URL and SDK version. Use a
    pristine build when changing the SDK or refreshing `latest` or `master`.

    To set a persistent SDK preference for west and the Matter build script:

    ```bash
    west config build.cmake-args -- "-DTELINK_ALIRO_SDK_VERSION=master"
    ```

    Preserve any other required CMake arguments when updating this setting.
    Remove the local source override to use a published SDK.

    The actual SDK revision is reported during CMake configuration. CSA Test
    Tool credentials are disabled by default.

4. Flash the generated `<build-directory>/zephyr/merged.bin` using the normal
   procedure for the selected Telink board. The current board definitions do not
   enable a `west flash` runner.

    TL7218X builds using the `uwb-fw` partition generate `uwb_fw.bin`, which is
    already included in `merged.bin`. Use `merged.bin` for initial flashing, not
    `zephyr.bin` or `zephyr.signed.bin` alone. For OTA-enabled builds, use
    `matter.ota` with the [Linux OTA Provider](#ota-with-linux-ota-provider). To
    test OTA, flash the lower software version and provide the higher version's
    `matter.ota` using the same layout and SR150 firmware.

    If OTA fails due to repeated BDX message retries, try reducing the provider
    block size without changing the requestor firmware:

    ```bash
    ./chip-ota-provider-app -f matter.ota --maxBDXBlockSize 512
    ```

    The default BDX block size remains unchanged.

#### Build using the Matter build script

From the connectedhomeip root, use the `aliro` target modifier to enable Aliro
support. The standard lock target remains unchanged when the modifier is
omitted.

TL3238X (NFC):

```bash
./scripts/run_in_build_env.sh \
    "./scripts/build/build_examples.py --target telink-tl3238x-lock-aliro build"
```

TL7218X (BLE and BLE + UWB):

```bash
./scripts/run_in_build_env.sh \
    "./scripts/build/build_examples.py --target telink-tl7218x-lock-aliro build"
```

TL7218X with Matter OTA, LZMA compression, factory data, and 2 MiB flash:

```bash
./scripts/run_in_build_env.sh \
    "./scripts/build/build_examples.py --target telink-tl7218x-lock-aliro-ota-compress-lzma-factory-data build"
```

For 4 MiB flash, append the `-4mb` target modifier to either TL7218X target.

These targets require a compatible published Aliro SDK. To build with a local
SDK checkout or a different SDK archive, use the direct `west build` commands
above with the appropriate SDK override.

### Hardware connections

The application devicetree overlay configures the `CLRC663` as follows:

| `CLRC663` signal | TL3238X pin |
| :--------------- | :---------- |
| SPI chip select  | PE4         |
| SPI clock        | PE5         |
| SPI MISO         | PE6         |
| SPI MOSI         | PE7         |
| IRQ              | PA5         |
| Reset            | PA6         |

Power and ground must match the `CLRC663` board being used.

### Usage

#### UART

The Zephyr console uses UART0 at 115200 baud, 8 data bits, no parity, and one
stop bit.

| Signal | TL3238X pin |
| :----- | :---------- |
| TX     | PB2         |
| RX     | PB0         |
| GND    | GND         |

#### Buttons

| Name      | Function      | Description                                                                    |
| :-------- | :------------ | :----------------------------------------------------------------------------- |
| User KEY1 | Factory reset | Press three times within three seconds to erase the commissioned Matter state. |
| User KEY2 | Lock control  | Toggle the simulated lock between locked and unlocked.                         |

#### LEDs

| LED   | Function              | Description                                                                                          |
| :---- | :-------------------- | :--------------------------------------------------------------------------------------------------- |
| White | Matter network status | Short pulse while uncommissioned, fast blink while joining, and long pulse while attached to Thread. |
| Green | Lock state            | On when locked, off when unlocked, and fast blink while the actuator is moving.                      |

#### Commission with CHIP Tool

Build the [CHIP Tool](../../chip-tool/README.md), then commission the device
over BLE with a Thread operational dataset:

```bash
${CHIP_TOOL_DIR}/chip-tool pairing ble-thread \
  ${NODE_ID} hex:${THREAD_DATASET} ${PIN_CODE} ${DISCRIMINATOR}
```

Lock, unlock, or read the lock state on endpoint 1:

```bash
${CHIP_TOOL_DIR}/chip-tool doorlock lock-door ${NODE_ID} 1
${CHIP_TOOL_DIR}/chip-tool doorlock unlock-door ${NODE_ID} 1
${CHIP_TOOL_DIR}/chip-tool doorlock read lock-state ${NODE_ID} 1
```

#### Aliro NFC access

An ecosystem must first commission the Matter device and provision the Aliro
reader configuration, issuer key, endpoint key, and corresponding lock user.
Until the reader configuration is received, NFC transactions are rejected.

After provisioning, present the matching NFC credential to the `CLRC663` reader.
The application accepts the requested lock action only when the transaction is
authenticated and its endpoint key belongs to an occupied Matter user.

Enable ECP using `CONFIG_ALIRO_NFC_ECP_ENABLE=y`.

ECP (Enhanced Contactless Polling) support enables Apple Wallet Express Mode
access with a compatible, provisioned Aliro Home Key. With Express Mode enabled,
the user can lock or unlock the door without waking the iPhone, opening Apple
Wallet, or manually authenticating with Face ID or a passcode.

1. Bring a locked iPhone with a provisioned Home Key and Express Mode enabled
   close to the `CLRC663` NFC reader. Verify that the requested lock/unlock
   action completes without manual interaction.
2. After a successful transaction, the red LED indicates that the phone must be
   removed. Removal detection prevents repeated transactions while the phone
   remains in the field during the removal wait.
3. Move the phone at least 5 cm away from the reader and keep it there for at
   least 2 seconds. Once removal is confirmed, the red LED turns off and the
   reader is ready for another tap.
4. If removal is not confirmed within 5 seconds after the removal wait starts,
   the reader exits the wait, turns off the red LED, and resumes low-power card
   detection (LPCD). Remove the phone before the next tap and verify that a
   subsequent transaction succeeds.

The 5-second recovery timeout prevents an indefinite wait for removal; it is not
a guarantee against repeated transactions if a phone is left continuously in the
field. The 5 cm separation is a reference test position, not a calibrated
detection threshold.

#### Aliro BLE transaction

The following steps describe the previously validated BLE-only transaction with
the CSA Aliro Test Tool. The current default TL7218X build also enables BLE +
UWB and requires the external SR150 module. The steps are retained as a
reference for BLE-only testing; that configuration has not been tested again
with the current application.

With a BLE-only test configuration flashed:

1. Commission the lock with CHIP Tool and wait for the Matter commissioning
   window to close.
2. Confirm that the lock advertises the Aliro service UUID `FFF2`.
3. In the CSA Aliro Test Tool, run `BLERKE_RDR_UNSECURE`.
4. Confirm GATT negotiation, L2CAP connection, initiation ID `6`, AUTH0/AUTH1,
   AP completion, the encrypted RKE request, and the final Reader Status Changed
   message in the device log.

If `CONFIG_ALIRO_CSA_BLE_TEST_CREDENTIALS=y` is explicitly enabled, the
application loads the public test credentials at startup. Use this only for
controlled interoperability testing.

After Matter commissioning, Aliro advertises on Bluetooth identity 1 while
Matter continues over Thread. The BLE transaction performs one authenticated
lock action and then disconnects; repeated actions from a looping test harness
create repeated connections.

The previously tested concurrent platform revisions are Zephyr
`ccc4b4178e4a4e3e7f473715e65bfe2f60c44116`, HAL
`bdf0d7927d31809340610b5e1575667e2d862110`, and controller SDK
`53eb98b32ea79ed7ab38f5daabde0a78a7880cd9`.

### Matter OTA test with Apple Home and chip-tool

This Release 5 test uses an iPhone and Apple Home to commission the `Tercel`
lock, followed by Matter Multi-Admin commissioning into `chip-tool`. The lock
remains on its existing Thread network. The Linux OTA Provider must be reachable
over IPv6 from that network. This scenario is the preferred validation path for
Aliro. Direct `chip-tool` commissioning through a lab OpenThread Border Router
has shown intermittent OTA transfer failures; the root cause has not been
confirmed.

#### Prerequisites

-   Flash the OTA-enabled Release 5 `Tercel` image (`merged.bin`) with software
    version 1. Use the same flash layout, signing configuration, product
    identifiers and SR150 firmware for the target image, with software
    version 2. The supplied test image `matter-aliro-r5-v11.ota` is an example
    version-2 OTA artifact; replace it with the appropriate release artifact if
    needed.
-   Commission the lock in Apple Home and complete Home Key provisioning. Verify
    NFC and BLE + UWB operation before starting OTA.
-   Build `chip-tool` and the Linux OTA Provider from the matching Matter
    checkout. The commands below assume `~/connectedhomeip` as the repository
    root and the following output paths. Follow the Telink Matter Developer's
    Guide for host and network setup.

```bash
cd ~/connectedhomeip
source scripts/activate.sh -p all,telink
./scripts/examples/gn_build_example.sh examples/ota-provider-app/linux \
  out/ota-provider-app chip_config_network_layer_ble=false
```

If `chip-tool` has not been built yet:

```bash
cd ~/connectedhomeip/examples/chip-tool
gn gen out
ninja -C out
```

#### Step 1 — Terminal 1: Commission the lock into chip-tool

For a clean, dedicated lab test only, stop any previous OTA Provider before
clearing old local Matter test state. This deletes saved `chip-tool`/provider
data under `/tmp/chip_*`; it does not remove fabrics from the lock. Use a clean
test device or remove stale test fabrics as necessary, without deleting the
Apple Home fabric. Do not clear state when reusing an existing test fabric.

```bash
cd ~/connectedhomeip
pkill -f chip-ota-provider-app
pgrep -af chip-ota-provider-app
```

Confirm that no provider process remains before clearing the test state:

```bash
sudo rm -rf /tmp/chip_*
```

On the iPhone:

1. Open the Home app and select the lock.
2. Open Accessory Settings (gear icon).
3. Scroll down and tap **Turn On Pairing Mode**.
4. In the **Accessory Ready to Connect** dialog, tap **Copy Code**.
5. Immediately commission the lock using the newly generated code as
   `NEW_PAIRING_CODE`:

```bash
./examples/chip-tool/out/chip-tool pairing code 1 NEW_PAIRING_CODE
```

#### Step 2 — Terminal 2: Start the OTA Provider

Copy the version-2 OTA file into the Matter repository root. Start the provider
with a 512-byte BDX block size, recommended for the current reference test
because larger blocks have exhibited transfer retries.

```bash
cd ~/connectedhomeip
./out/ota-provider-app/chip-ota-provider-app \
  -f matter-aliro-r5-v11.ota --maxBDXBlockSize 512
```

Keep the provider running. A block size of 1024 bytes can also be tested; if
transfer issues occur, retry with 512 bytes. Stop the provider before restarting
it with another block size.

#### Step 3 — Terminal 1: Commission and configure the OTA Provider

The example uses lock node ID 1, provider node ID 100, and the default
`chip-tool` controller node ID 112233. The default provider setup PIN
is 20202021. Both nodes must be commissioned into the same `chip-tool` fabric.

```bash
./examples/chip-tool/out/chip-tool pairing onnetwork 100 20202021
```

Configure the provider ACL to preserve controller administration (privilege 5)
and allow the lock to operate against the provider (privilege 3). The example
assumes provider-local fabric index 1 and endpoint 0. Adjust the controller/node
IDs and fabric index if your setup differs; do not overwrite unrelated ACL
entries on a shared provider.

```bash
./examples/chip-tool/out/chip-tool accesscontrol write acl \
  '[{"fabricIndex":1,"privilege":5,"authMode":2,"subjects":[112233],"targets":null},{"fabricIndex":1,"privilege":3,"authMode":2,"subjects":[1],"targets":null}]' \
  100 0
```

#### Step 4 — Terminal 1: Trigger OTA

```bash
./examples/chip-tool/out/chip-tool otasoftwareupdaterequestor \
  announce-otaprovider 100 0 0 0 1 0
```

Monitor the provider and device UART logs. Aliro NFC and BLE + UWB remain
enabled during the download; verify lock/unlock operations while the image is
being transferred. The device reboots when applying the update, so access is
temporarily unavailable during reboot.

#### Step 5 — Verify the update

After the device reboots, confirm the target software version in UART and via
`chip-tool`:

```bash
./examples/chip-tool/out/chip-tool basicinformation read software-version 1 0
```

Expected UART output: `I: SW Version: 2, prerelease`.

Verify that Apple Home and chip-tool access, provisioned Home Key credentials,
NFC and BLE + UWB lock/unlock operations still work after reboot. See the
Release 5 Aliro SDK technical guide for the full UART example and additional
validation details.

### Current limitations

-   Aliro NFC standard transactions are validated on TL3238X. On TL7218X, the
    BLE transport configuration has completed authenticated RKE with the CSA
    Test Tool while Matter remained operational over Thread.
-   BLE advertising uses the Aliro no-UTC expiry value `0xFFFFFFFF` and the
    controller-reported transmit power. A provisioned group resolving key is
    forwarded to dynamic-tag generation; without one, the development zero-key
    tag is used and cannot match a client using another key.
-   The BLE configuration depends on the matching Telink concurrent BLE/Thread
    Zephyr, HAL, and controller revisions.
-   Expedited transactions and key slot credentials are disabled.
-   Aliro transaction-control persistence is disabled because the standalone SDK
    NVS backend targets the same flash storage used by Matter. A Matter-owned
    storage adapter is still required.
-   Power management is disabled.
-   Matter OTA Requestor and LZMA compression are disabled by default and can be
    enabled at build time.
-   The lock actuator is simulated; no physical bolt or door-position sensor is
    controlled by this application.
-   Factory data is disabled by default and can be enabled at build time. The
    default configuration uses development commissioning credentials and is not
    a certification or production configuration.

The TL3238X application uses the default board RAM layout. The Aliro NFC thread
currently uses a provisional 4096-byte stack; runtime stack and heap high-water
measurements are still required.

The default SDK URL uses a rolling `latest` archive. For a reproducible build,
select an immutable versioned SDK URL using `TELINK_ALIRO_SDK_URL`.
