# SCM1612S Ayla bulb and plug

Both products use the SCM1612S platform and the EasyLink SDK pinned by this
checkout. The build uses the SDK's `scm1612s_matter_defconfig` and links its
object files, together with the Ayla application sources for the selected
product. Ninja compiles the Matter 1.6.1 ADM adaptations from generated copies
in the build directory.

## Build

From the Matter repository root, in the SCM1612S Linux build environment with
the toolchain, ZAP, and Git submodules initialized:

```sh
source scripts/activate.sh
scripts/build/build_examples.py --target senscomm-scm1612s-ayla build
scripts/build/build_examples.py --target senscomm-scm1612s-ayla-plug build
```

The builder uses `SCM1612S-EVB-QFN40` by default. Each target has a separate
output directory beneath `out/`, with
`chip-scm1612s-ayla-app-example.out`, `.out.map`, `.bin`, and `.mcuboot.bin`
for that product. If your board requires signed release images, apply the
product's signing process and verify the image against the target bootloader.

## Product validation

- Both products — boot, factory provisioning, BLE/Wi-Fi commissioning, Basic
  Information and UniqueID, Ayla registration and state reporting, schedules,
  and persistence after reboot.
- Bulb — on/off, dimming, color temperature, Identify, I²C LED output, FTM,
  and power-cycle reset.
- Plug — relay on/off and state reporting, Identify, and Ayla local control.
