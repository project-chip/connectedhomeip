# OpenWrt integration tests for network-manager-app

These tests run the OpenWrt build of `matter-network-manager-app`, as packaged
by the `matter-netman` package in
[`matter-openwrt`](https://github.com/project-chip/matter-openwrt), against fake
ubus services. They cover the app's ubus integration, which the Linux build of
the app doesn't contain.

The tests need an unpacked OpenWrt rootfs with the `matter-netman` package
(built from this tree) installed, for the architecture of the host the tests run
on. The app runs in a chroot of that rootfs, sharing the host's network
namespace and `/tmp`. Everything else comes from the rootfs: `ubusd`, `ucode`
for the fixtures, and the package's ubus ACL.

| File                            | Purpose                                                                                           |
| ------------------------------- | ------------------------------------------------------------------------------------------------- |
| `run-in-rootfs`                 | Runs a command in a chroot of the rootfs, in a private mount namespace                            |
| `netman-openwrt-app`            | The test runner's `app`: runs the app as the `matter` user and relays its syslog output to stdout |
| `environment.py`                | `UbusEnvironment`, the test runner `environment` that runs `ubusd` for the whole run              |
| `fixtures/*.uc`                 | Fake ubus objects, controlled by the tests with JSON lines on stdin                               |
| `TestThreadBROpenThreadUbus.py` | Thread Border Router Management cluster against a fake `otbr` object                              |

The app keeps its state in `/tmp/chip-netman-openwrt`, so that the test runner's
factory reset removes it.

CI runs the tests in `.github/workflows/network-manager-openwrt.yaml`, with an
`x86-generic` rootfs built by the `netman-ci-rootfs` action from
`matter-openwrt`. Its README describes how to run the action's script locally to
build a rootfs.

## Running the tests

The tests need root (or unprivileged user namespaces, in which case the app runs
as the mapped root user rather than `matter`). With the rootfs unpacked as root
in `$ROOTFS` and the Python environment built by `scripts/build_python.sh`:

```
echo "OPENWRT_ROOTFS: $ROOTFS" > /tmp/test_env.yaml
scripts/run_in_python_env.sh out/venv \
    './scripts/tests/run_python_test.py --load-from-env /tmp/test_env.yaml --script examples/network-manager-app/linux/tests/TestThreadBROpenThreadUbus.py'
```

Note: The rootfs must be unpacked as root on a file system that supports
ownership and Unix sockets: `ubusd` ignores ACL files that aren't owned by root,
and `netman-openwrt-app` creates a `/dev/log` socket in the rootfs. A folder
shared from the host into a VM generally isn't suitable, and neither is a bind
mount into a container on macOS, which goes through such a VM.
